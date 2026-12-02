// =============================================================================
// Snake Engine Mobile - audio: imitacion del DSP de la 3DS (NDSP) con un mezclador sobre SDL.
// El motor decodifica sus .ogg y manda bloques PCM a canales (ndspWaveBuf); aqui se mezclan.
// La posicion de reproduccion (ndspChnGetSamplePos) se interpola con el reloj para que el
// ritmo de las canciones no "salte" entre bloques de audio.
// =============================================================================
#include "port_internal.h"

#include <SDL.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {

const int NCH = 24;
const int OUT_RATE = 48000;

struct Channel {
	u16 format = NDSP_FORMAT_MONO_PCM16;
	float rate = 32728.0f;
	float mix[12] = {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	bool paused = false;
	int interp = NDSP_INTERP_LINEAR;
	ndspWaveBuf* head = nullptr;   // cola de bloques
	double pos = 0.0;              // posicion (en muestras) dentro del bloque actual
	u16 seq = 0;
	u16 curSeq = 0;
	// para interpolar la posicion entre llamadas del mezclador
	double posAtMix = 0.0;
	std::chrono::steady_clock::time_point mixTime;
	ndspWaveBuf* bufAtMix = nullptr;
};

std::mutex g_mu;
Channel g_ch[NCH];
float g_master = 1.0f;
SDL_AudioDeviceID g_dev = 0;
bool g_inited = false;
ndspCallback g_cb = nullptr;
void* g_cbData = nullptr;

inline int channelsOf(u16 fmt) { return (fmt & 3) == 2 ? 2 : 1; }
inline int encodingOf(u16 fmt) { return (fmt >> 2) & 3; }

inline float sampleAt(const ndspWaveBuf* b, u16 fmt, u32 i, int c)
{
	int nc = channelsOf(fmt);
	u32 idx = (b->offset + i) * nc + (nc == 2 ? c : 0);
	if (encodingOf(fmt) == NDSP_ENCODING_PCM8) return b->data_pcm8[idx] / 128.0f;
	return b->data_pcm16[idx] / 32768.0f;
}

void mix(float* out, int frames)
{
	std::lock_guard<std::mutex> lk(g_mu);
	memset(out, 0, sizeof(float) * frames * 2);
	auto now = std::chrono::steady_clock::now();
	for (int ci = 0; ci < NCH; ci++) {
		Channel& ch = g_ch[ci];
		ch.mixTime = now;
		ch.posAtMix = ch.pos;
		ch.bufAtMix = ch.head;
		if (ch.paused || !ch.head) continue;
		double step = ch.rate / OUT_RATE;
		float vl = ch.mix[0], vr = ch.mix[1];
		int nc = channelsOf(ch.format);
		for (int f = 0; f < frames && ch.head; f++) {
			ndspWaveBuf* b = ch.head;
			if (b->status != NDSP_WBUF_PLAYING) { b->status = NDSP_WBUF_PLAYING; ch.curSeq = b->sequence_id; }
			u32 i = (u32)ch.pos;
			if (i >= b->nsamples) {
				// bloque terminado
				if (b->looping) { ch.pos = 0; continue; }
				b->status = NDSP_WBUF_DONE;
				ch.head = b->next;
				b->next = nullptr;
				if (ch.head) { ch.head->status = NDSP_WBUF_PLAYING; ch.curSeq = ch.head->sequence_id; }
				ch.pos -= b->nsamples;
				if (ch.pos < 0) ch.pos = 0;
				f--;
				continue;
			}
			float frac = (float)(ch.pos - i);
			bool lin = ch.interp != NDSP_INTERP_NONE && i + 1 < b->nsamples;
			float l, r;
			if (nc == 2) {
				l = sampleAt(b, ch.format, i, 0);
				r = sampleAt(b, ch.format, i, 1);
				if (lin) { l += (sampleAt(b, ch.format, i + 1, 0) - l) * frac; r += (sampleAt(b, ch.format, i + 1, 1) - r) * frac; }
			} else {
				l = sampleAt(b, ch.format, i, 0);
				if (lin) l += (sampleAt(b, ch.format, i + 1, 0) - l) * frac;
				r = l;
			}
			out[f * 2] += l * vl;
			out[f * 2 + 1] += r * vr;
			ch.pos += step;
		}
	}
	for (int i = 0; i < frames * 2; i++) {
		float v = out[i] * g_master;
		out[i] = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);
	}
}

void SDLCALL audioCallback(void* ud, Uint8* stream, int len)
{
	(void)ud;
	int frames = len / (int)(sizeof(float) * 2);
	mix((float*)stream, frames);
	if (g_cb) g_cb(g_cbData);
}

void resetChannel(Channel& c)
{
	for (ndspWaveBuf* b = c.head; b; ) { ndspWaveBuf* n = b->next; b->status = NDSP_WBUF_DONE; b->next = nullptr; b = n; }
	c = Channel();
}

} // namespace

extern "C" void Port_AudioInit(void)
{
	if (g_inited) return;
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { Port_Log("SDL audio: %s", SDL_GetError()); return; }
	SDL_AudioSpec want, have;
	SDL_zero(want);
	want.freq = OUT_RATE;
	want.format = AUDIO_F32SYS;
	want.channels = 2;
	want.samples = 1024;
	want.callback = audioCallback;
	g_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
	if (!g_dev) {
		Port_Log("No se pudo abrir el audio (%s): se sigue sin sonido", SDL_GetError());
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		if (SDL_AudioInit("dummy") == 0) g_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
		if (!g_dev) return;
	}
	SDL_PauseAudioDevice(g_dev, 0);
	g_inited = true;
	Port_Log("Audio: %d Hz, bloques de %d", have.freq, have.samples);
}

extern "C" void Port_AudioShutdown(void)
{
	if (g_dev) SDL_CloseAudioDevice(g_dev);
	g_dev = 0;
	g_inited = false;
}

extern "C" void Port_AudioPause(bool paused)
{
	if (g_dev) SDL_PauseAudioDevice(g_dev, paused ? 1 : 0);
}

// ----------------------------------------------------------------------------- API de NDSP
extern "C" Result ndspInit(void) { Port_AudioInit(); return 0; }   // (si no hay audio, el juego sigue)
extern "C" void ndspExit(void) { Port_AudioShutdown(); }
extern "C" void ndspSetOutputMode(ndspOutputMode m) { (void)m; }
extern "C" void ndspSetMasterVol(float v) { std::lock_guard<std::mutex> lk(g_mu); g_master = v; }
extern "C" void ndspSetCallback(ndspCallback cb, void* data) { std::lock_guard<std::mutex> lk(g_mu); g_cb = cb; g_cbData = data; }

#define CH(id) if ((id) < 0 || (id) >= NCH) return
extern "C" void ndspChnReset(int id) { CH(id); std::lock_guard<std::mutex> lk(g_mu); resetChannel(g_ch[id]); }
extern "C" void ndspChnInitParams(int id) { CH(id); std::lock_guard<std::mutex> lk(g_mu); Channel& c = g_ch[id]; c.rate = 32728.0f; c.interp = NDSP_INTERP_LINEAR; memset(c.mix, 0, sizeof(c.mix)); c.mix[0] = c.mix[1] = 1; }
extern "C" bool ndspChnIsPlaying(int id) { if (id < 0 || id >= NCH) return false; std::lock_guard<std::mutex> lk(g_mu); return g_ch[id].head != nullptr; }
extern "C" bool ndspChnIsPaused(int id) { if (id < 0 || id >= NCH) return false; std::lock_guard<std::mutex> lk(g_mu); return g_ch[id].paused; }
extern "C" void ndspChnSetPaused(int id, bool p) { CH(id); std::lock_guard<std::mutex> lk(g_mu); g_ch[id].paused = p; }
extern "C" void ndspChnSetFormat(int id, u16 f) { CH(id); std::lock_guard<std::mutex> lk(g_mu); g_ch[id].format = f; }
extern "C" void ndspChnSetInterp(int id, ndspInterpType t) { CH(id); std::lock_guard<std::mutex> lk(g_mu); g_ch[id].interp = t; }
extern "C" void ndspChnSetRate(int id, float r) { CH(id); std::lock_guard<std::mutex> lk(g_mu); g_ch[id].rate = r; }
extern "C" void ndspChnSetMix(int id, float m[12]) { CH(id); std::lock_guard<std::mutex> lk(g_mu); memcpy(g_ch[id].mix, m, sizeof(float) * 12); }
extern "C" void ndspChnSetAdpcmCoefs(int id, u16 coefs[16]) { (void)id; (void)coefs; }

extern "C" u32 ndspChnGetSamplePos(int id)
{
	if (id < 0 || id >= NCH) return 0;
	std::lock_guard<std::mutex> lk(g_mu);
	Channel& c = g_ch[id];
	if (!c.head) return 0;
	if (c.paused || !g_inited || c.bufAtMix != c.head) return (u32)c.pos;
	// posicion del ultimo mezclado + lo que ha pasado desde entonces (como la consola, que va al dia)
	double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - c.mixTime).count();
	double p = c.posAtMix + dt * c.rate;
	if (p > c.pos) p = c.pos;            // no adelantarse a lo ya mezclado
	if (p > c.head->nsamples) p = c.head->nsamples;
	return (u32)p;
}

extern "C" u16 ndspChnGetWaveBufSeq(int id)
{
	if (id < 0 || id >= NCH) return 0;
	std::lock_guard<std::mutex> lk(g_mu);
	return g_ch[id].head ? g_ch[id].head->sequence_id : 0;
}

extern "C" void ndspChnWaveBufClear(int id)
{
	CH(id);
	std::lock_guard<std::mutex> lk(g_mu);
	Channel& c = g_ch[id];
	for (ndspWaveBuf* b = c.head; b; ) { ndspWaveBuf* n = b->next; b->status = NDSP_WBUF_DONE; b->next = nullptr; b = n; }
	c.head = nullptr;
	c.pos = 0;
}

extern "C" void ndspChnWaveBufAdd(int id, ndspWaveBuf* buf)
{
	CH(id);
	if (!buf) return;
	std::lock_guard<std::mutex> lk(g_mu);
	Channel& c = g_ch[id];
	// si ya esta en la cola, no se vuelve a agregar
	for (ndspWaveBuf* b = c.head; b; b = b->next) if (b == buf) return;
	buf->next = nullptr;
	buf->status = NDSP_WBUF_QUEUED;
	buf->sequence_id = ++c.seq;
	if (!c.head) {
		// como el DSP de la 3DS: el primero de la cola empieza a "sonar" de inmediato
		c.head = buf;
		c.pos = 0;
		buf->status = NDSP_WBUF_PLAYING;
		c.curSeq = buf->sequence_id;
		return;
	}
	ndspWaveBuf* t = c.head;
	while (t->next) t = t->next;
	t->next = buf;
}

extern "C" Result DSP_FlushDataCache(const void* a, u32 s) { (void)a; (void)s; return 0; }
extern "C" Result DSP_InvalidateDataCache(const void* a, u32 s) { (void)a; (void)s; return 0; }
