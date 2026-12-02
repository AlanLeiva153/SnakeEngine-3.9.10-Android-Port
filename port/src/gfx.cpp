// =============================================================================
// Snake Engine Mobile - graficos: citro3d/citro2d sobre OpenGL ES 2 (SDL2).
//
// Ideas clave:
// - Las texturas de la 3DS viven en memoria en mosaicos 8x8 (Morton). El motor escribe ahi
//   (tex->data) como en la consola; aqui se convierten a RGBA al usarlas por primera vez o
//   cuando se marcan como cambiadas (C3D_TexFlush / GSPGPU_FlushDataCache).
// - Convencion de la 3DS: la fila 0 de la memoria es v=1 (arriba). Al subir a GL se invierten
//   las filas, asi las coordenadas que calcula el motor (top=1.0 ...) siguen sirviendo.
// - Cada pantalla es un framebuffer (FBO) de 400x240 / 320x240 multiplicado por una escala
//   (en un telefono 1080p: x4), con las mismas coordenadas de siempre: se ve mas nitido.
// - Profundidad: en la 3DS el valor guardado es 0.5+0.5*z y citro2d usa GEQUAL (gana el z mas
//   alto). Aqui gl_Position.z = z, se limpia a 0 y se usa GL_GEQUAL: mismo resultado.
// =============================================================================
#include "port_internal.h"
#include "../citro/c2d_internal.h"

#include <SDL.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#ifndef GL_DEPTH24_STENCIL8_OES
#define GL_DEPTH24_STENCIL8_OES 0x88F0
#endif

// ----------------------------------------------------------------------------- estado global
static SDL_Window* g_win = nullptr;
static SDL_GLContext g_gl = nullptr;
static std::thread::id g_mainThread;
static int g_scale = 2;                 // escala de los FBO de pantalla
int g_portWinW = 1280, g_portWinH = 720;
PortRect g_portTopRect = {0, 0, 400, 240}, g_portBottomRect = {0, 0, 320, 240};

static void (*s_frameEndHook)(void*) = nullptr;
static void* s_frameEndParam = nullptr;
static u64 s_frameCounter = 0;

extern "C" void PortGfx_SetFrameEndHook(void (*hook)(void*), void* param)
{
	s_frameEndHook = hook;
	s_frameEndParam = param;
}

static bool onMainThread() { return std::this_thread::get_id() == g_mainThread; }

// ----------------------------------------------------------------------------- texturas
struct TexEntry {
	GLuint id = 0;
	int glW = 0, glH = 0;      // tamano real en GL (los destinos de dibujo van escalados)
	int w = 0, h = 0;          // tamano 3DS
	GPU_TEXCOLOR fmt = GPU_RGBA8;
	size_t size = 0;
	bool dirty = true;
	bool rt = false;           // se dibuja en ella (FBO)
	bool smallKey = false;     // tex->data es solo una llave (textura de VRAM sin datos de CPU)
	u32 param = 0xFFFFFFFF;    // filtros/envoltura aplicados
	std::vector<u8> rgba;      // pixeles RGBA pendientes de subir (hojas PNG)
};
static std::mutex g_texMu;
static std::unordered_map<const void*, TexEntry> g_tex;
static std::vector<GLuint> g_deadTex;

static size_t bitsPerPixel(GPU_TEXCOLOR f)
{
	switch (f) {
	case GPU_RGBA8: return 32;
	case GPU_RGB8: return 24;
	case GPU_RGBA5551: case GPU_RGB565: case GPU_RGBA4: case GPU_LA8: case GPU_HILO8: return 16;
	case GPU_L8: case GPU_A8: case GPU_LA4: case GPU_ETC1A4: return 8;
	case GPU_L4: case GPU_A4: case GPU_ETC1: return 4;
	default: return 32;
	}
}

extern "C" void PortTex_Register(C3D_Tex* tex, bool renderTarget)
{
	if (!tex || !tex->data) return;
	std::lock_guard<std::mutex> lk(g_texMu);
	TexEntry& e = g_tex[tex->data];
	e.w = tex->width;
	e.h = tex->height;
	e.fmt = tex->fmt;
	e.size = tex->size;
	e.dirty = true;
	if (renderTarget) e.rt = true;
}

extern "C" void PortTex_MarkDirtyRange(const void* addr, u32 size)
{
	std::lock_guard<std::mutex> lk(g_texMu);
	auto it = g_tex.find(addr);
	if (it != g_tex.end()) { it->second.dirty = true; return; }
	// la direccion puede estar dentro de una textura (se busca la que la contiene)
	const u8* a = (const u8*)addr;
	for (auto& kv : g_tex) {
		const u8* b = (const u8*)kv.first;
		if (!kv.second.smallKey && a >= b && a < b + kv.second.size) { kv.second.dirty = true; return; }
	}
	(void)size;
}

extern "C" bool C3D_TexInitWithParams(C3D_Tex* tex, C3D_TexCube* cube, C3D_TexInitParams p)
{
	(void)cube;
	if (!tex || p.width < 8 || p.height < 8) return false;
	if ((p.width & (p.width - 1)) || (p.height & (p.height - 1))) return false;   // potencias de 2, como la 3DS
	memset(tex, 0, sizeof(*tex));
	tex->width = p.width;
	tex->height = p.height;
	tex->fmt = p.format;
	tex->maxLevel = 0;
	tex->size = (size_t)p.width * p.height * bitsPerPixel(p.format) / 8;
	tex->param = GPU_TEXTURE_MODE(p.type) | GPU_TEXTURE_MAG_FILTER(GPU_LINEAR) | GPU_TEXTURE_MIN_FILTER(GPU_NEAREST);
	bool small = p.onVram;     // VRAM: casi siempre es un destino de dibujo; no hacen falta datos de CPU
	tex->data = small ? calloc(1, 16) : calloc(1, tex->size);
	if (!tex->data) return false;
	{
		std::lock_guard<std::mutex> lk(g_texMu);
		TexEntry& e = g_tex[tex->data];
		e = TexEntry();
		e.w = p.width;
		e.h = p.height;
		e.fmt = p.format;
		e.size = small ? 16 : tex->size;
		e.smallKey = small;
	}
	return true;
}

extern "C" void C3D_TexLoadImage(C3D_Tex* tex, const void* data, GPU_TEXFACE face, int level)
{
	(void)face;
	if (!tex || !data || level != 0) return;
	std::lock_guard<std::mutex> lk(g_texMu);
	auto it = g_tex.find(tex->data);
	if (it != g_tex.end() && it->second.smallKey) {
		// textura de VRAM que si recibe pixeles: necesita memoria de verdad
		TexEntry e = it->second;
		g_tex.erase(it);
		free(tex->data);
		tex->data = calloc(1, tex->size);
		e.smallKey = false;
		e.size = tex->size;
		g_tex[tex->data] = e;
	}
	if (tex->data != data) memcpy(tex->data, data, tex->size);
	TexEntry& e = g_tex[tex->data];
	e.w = tex->width; e.h = tex->height; e.fmt = tex->fmt; e.size = tex->size;
	e.dirty = true;
}

extern "C" void C3D_TexFlush(C3D_Tex* tex)
{
	if (!tex || !tex->data) return;
	std::lock_guard<std::mutex> lk(g_texMu);
	auto it = g_tex.find(tex->data);
	if (it != g_tex.end()) it->second.dirty = true;
}

extern "C" void C3D_TexGenerateMipmap(C3D_Tex* tex, GPU_TEXFACE face) { (void)tex; (void)face; }
extern "C" void C3D_TexShadowParams(bool perspective, float bias) { (void)perspective; (void)bias; }

extern "C" void C3D_TexDelete(C3D_Tex* tex)
{
	if (!tex || !tex->data) return;
	{
		std::lock_guard<std::mutex> lk(g_texMu);
		auto it = g_tex.find(tex->data);
		if (it != g_tex.end()) {
			if (it->second.id) g_deadTex.push_back(it->second.id);   // se borra en el hilo de GL
			g_tex.erase(it);
		}
	}
	free(tex->data);
	tex->data = nullptr;
}

// Quita la textura de GL sin liberar tex->data (memoria que no es de la textura, p. ej. hojas de fuentes)
extern "C" void PortTex_Unregister(C3D_Tex* tex)
{
	if (!tex || !tex->data) return;
	std::lock_guard<std::mutex> lk(g_texMu);
	auto it = g_tex.find(tex->data);
	if (it != g_tex.end()) {
		if (it->second.id) g_deadTex.push_back(it->second.id);
		g_tex.erase(it);
	}
	tex->data = nullptr;
}

extern "C" bool PortTex_InitFromRGBA(C3D_Tex* tex, const u8* rgba, int w, int h, int potW, int potH)
{
	memset(tex, 0, sizeof(*tex));
	tex->width = (u16)potW;
	tex->height = (u16)potH;
	tex->fmt = GPU_RGBA8;
	tex->size = 16;
	tex->param = GPU_TEXTURE_MAG_FILTER(GPU_LINEAR) | GPU_TEXTURE_MIN_FILTER(GPU_LINEAR);
	tex->data = calloc(1, 16);
	std::lock_guard<std::mutex> lk(g_texMu);
	TexEntry& e = g_tex[tex->data];
	e = TexEntry();
	e.w = potW; e.h = potH; e.fmt = GPU_RGBA8; e.size = 16; e.smallKey = true;
	e.rgba.assign((size_t)potW * potH * 4, 0);
	// filas invertidas: fila 0 de la imagen (arriba) -> v=1
	for (int y = 0; y < h; y++)
		memcpy(&e.rgba[(size_t)(potH - 1 - y) * potW * 4], rgba + (size_t)y * w * 4, (size_t)w * 4);
	e.dirty = true;
	return true;
}

static inline u8 x5to8(u32 v) { return (u8)((v << 3) | (v >> 2)); }
static inline u8 x6to8(u32 v) { return (u8)((v << 2) | (v >> 4)); }
static inline u8 x4to8(u32 v) { return (u8)((v << 4) | v); }

// Convierte una textura de la 3DS (mosaicos) a RGBA con las filas invertidas para GL.
static void convertTiled(const u8* src, GPU_TEXCOLOR fmt, int w, int h, std::vector<u8>& out)
{
	out.assign((size_t)w * h * 4, 0);
	size_t bpp = bitsPerPixel(fmt);
	for (int y = 0; y < h; y++) {
		u8* row = &out[(size_t)(h - 1 - y) * w * 4];
		for (int x = 0; x < w; x++) {
			u32 o = PortTex_TiledOffset(x, y, w);
			u8 r = 255, g = 255, b = 255, a = 255;
			switch (fmt) {
			case GPU_RGBA8: { const u8* p = src + o * 4; a = p[0]; b = p[1]; g = p[2]; r = p[3]; break; }
			case GPU_RGB8: { const u8* p = src + o * 3; b = p[0]; g = p[1]; r = p[2]; break; }
			case GPU_RGBA5551: { u16 v = ((const u16*)src)[o]; r = x5to8((v >> 11) & 31); g = x5to8((v >> 6) & 31); b = x5to8((v >> 1) & 31); a = (v & 1) ? 255 : 0; break; }
			case GPU_RGB565: { u16 v = ((const u16*)src)[o]; r = x5to8((v >> 11) & 31); g = x6to8((v >> 5) & 63); b = x5to8(v & 31); break; }
			case GPU_RGBA4: { u16 v = ((const u16*)src)[o]; r = x4to8((v >> 12) & 15); g = x4to8((v >> 8) & 15); b = x4to8((v >> 4) & 15); a = x4to8(v & 15); break; }
			case GPU_LA8: { const u8* p = src + o * 2; a = p[0]; r = g = b = p[1]; break; }
			case GPU_HILO8: { const u8* p = src + o * 2; g = p[0]; r = p[1]; b = 0; break; }
			case GPU_L8: { r = g = b = src[o]; break; }
			case GPU_A8: { a = src[o]; break; }
			case GPU_LA4: { u8 v = src[o]; r = g = b = x4to8(v >> 4); a = x4to8(v & 15); break; }
			case GPU_L4: { u8 v = src[o >> 1]; u8 n = (o & 1) ? (v >> 4) : (v & 15); r = g = b = x4to8(n); break; }
			case GPU_A4: { u8 v = src[o >> 1]; u8 n = (o & 1) ? (v >> 4) : (v & 15); a = x4to8(n); break; }
			default: { r = 255; g = 0; b = 255; break; }   // ETC1: sin soporte (usa PNG)
			}
			(void)bpp;
			u8* d = row + x * 4;
			d[0] = r; d[1] = g; d[2] = b; d[3] = a;
		}
	}
}

static GLint glWrap(u32 v)
{
	switch (v & 3) {
	case GPU_REPEAT: return GL_REPEAT;
	case GPU_MIRRORED_REPEAT: return GL_MIRRORED_REPEAT;
	default: return GL_CLAMP_TO_EDGE;
	}
}

static void applyParams(TexEntry& e, u32 param)
{
	if (e.param == param) return;
	e.param = param;
	bool mag = (param >> 1) & 1, min = (param >> 2) & 1;
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, glWrap(param >> 12));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, glWrap(param >> 8));
}

// Devuelve la textura de GL lista para usar (la sube si hace falta). Solo en el hilo principal.
static GLuint bindTexture(C3D_Tex* tex)
{
	if (!tex || !tex->data) return 0;
	std::lock_guard<std::mutex> lk(g_texMu);
	auto it = g_tex.find(tex->data);
	if (it == g_tex.end()) {
		// C3D_Tex armado a mano (p. ej. las hojas de la fuente del sistema en text.c)
		TexEntry e;
		e.w = tex->width; e.h = tex->height; e.fmt = tex->fmt;
		e.size = tex->size ? tex->size : (size_t)tex->width * tex->height * bitsPerPixel(tex->fmt) / 8;
		it = g_tex.emplace(tex->data, e).first;
	}
	TexEntry& e = it->second;
	if (!e.id) {
		glGenTextures(1, &e.id);
		e.param = 0xFFFFFFFF;
	}
	glBindTexture(GL_TEXTURE_2D, e.id);
	if (e.dirty && !e.rt) {
		if (!e.rgba.empty()) {
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, e.w, e.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, e.rgba.data());
			e.rgba.clear();
			e.rgba.shrink_to_fit();
		} else if (!e.smallKey) {
			std::vector<u8> rgba;
			convertTiled((const u8*)tex->data, (GPU_TEXCOLOR)e.fmt, e.w, e.h, rgba);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, e.w, e.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
		} else if (!e.glW) {
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, e.w, e.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		}
		e.glW = e.w; e.glH = e.h;
		e.dirty = false;
	}
	applyParams(e, tex->param);
	return e.id;
}

static void flushDeadTextures()
{
	std::vector<GLuint> dead;
	{
		std::lock_guard<std::mutex> lk(g_texMu);
		dead.swap(g_deadTex);
	}
	if (!dead.empty()) glDeleteTextures((GLsizei)dead.size(), dead.data());
}

extern "C" Result GSPGPU_FlushDataCache(const void* adr, u32 size) { PortTex_MarkDirtyRange(adr, size); return 0; }
extern "C" Result GSPGPU_InvalidateDataCache(const void* adr, u32 size) { (void)adr; (void)size; return 0; }

// ----------------------------------------------------------------------------- estado de citro3d
struct GState {
	bool alphaTest = false; int alphaFunc = GPU_ALWAYS; int alphaRef = 0;
	int colorEq = GPU_BLEND_ADD, alphaEq = GPU_BLEND_ADD;
	int srcC = GPU_SRC_ALPHA, dstC = GPU_ONE_MINUS_SRC_ALPHA, srcA = GPU_SRC_ALPHA, dstA = GPU_ONE_MINUS_SRC_ALPHA;
	bool depthTest = true; int depthFunc = GPU_GEQUAL; int writeMask = GPU_WRITE_ALL;
	bool stencil = false; int stFunc = GPU_ALWAYS, stRef = 0, stIn = 0xFF, stWrite = 0;
	int stFail = GPU_STENCIL_KEEP, stZFail = GPU_STENCIL_KEEP, stPass = GPU_STENCIL_KEEP;
	int scissorMode = GPU_SCISSOR_DISABLE; u32 sc[4] = {0, 0, 0, 0};
	u32 blendColor = 0;
};
static GState g_st;
static C3D_RenderTarget* g_curTarget = nullptr;
static C3D_RenderTarget* g_targets = nullptr;   // lista para recorrer

extern "C" void C3D_AlphaTest(bool enable, GPU_TESTFUNC function, int ref) { g_st.alphaTest = enable; g_st.alphaFunc = function; g_st.alphaRef = ref; }
extern "C" void C3D_AlphaBlend(GPU_BLENDEQUATION colorEq, GPU_BLENDEQUATION alphaEq, GPU_BLENDFACTOR srcClr, GPU_BLENDFACTOR dstClr, GPU_BLENDFACTOR srcAlpha, GPU_BLENDFACTOR dstAlpha)
{ g_st.colorEq = colorEq; g_st.alphaEq = alphaEq; g_st.srcC = srcClr; g_st.dstC = dstClr; g_st.srcA = srcAlpha; g_st.dstA = dstAlpha; }
extern "C" void C3D_DepthTest(bool enable, GPU_TESTFUNC function, GPU_WRITEMASK writemask) { g_st.depthTest = enable; g_st.depthFunc = function; g_st.writeMask = writemask; }
extern "C" void C3D_StencilTest(bool enable, GPU_TESTFUNC function, int ref, int inputMask, int writeMask)
{ g_st.stencil = enable; g_st.stFunc = function; g_st.stRef = ref; g_st.stIn = inputMask; g_st.stWrite = writeMask; }
extern "C" void C3D_StencilOp(GPU_STENCILOP sfail, GPU_STENCILOP dfail, GPU_STENCILOP pass) { g_st.stFail = sfail; g_st.stZFail = dfail; g_st.stPass = pass; }
extern "C" void C3D_SetScissor(GPU_SCISSORMODE mode, u32 left, u32 top, u32 right, u32 bottom)
{ g_st.scissorMode = mode; g_st.sc[0] = left; g_st.sc[1] = top; g_st.sc[2] = right; g_st.sc[3] = bottom; }
extern "C" void C3D_BlendingColor(u32 color) { g_st.blendColor = color; }
extern "C" void C3D_CullFace(GPU_CULLMODE mode) { (void)mode; }
extern "C" void C3D_EarlyDepthTest(bool enable, GPU_EARLYDEPTHFUNC function, u32 ref) { (void)enable; (void)function; (void)ref; }
extern "C" void C3D_DepthMap(bool bIsZBuffer, float zScale, float zOffset) { (void)bIsZBuffer; (void)zScale; (void)zOffset; }
extern "C" void C3D_ColorLogicOp(GPU_LOGICOP op) { (void)op; }
extern "C" void C3D_FragOpMode(GPU_FRAGOPMODE mode) { (void)mode; }
extern "C" void C3D_FragOpShadow(float scale, float bias) { (void)scale; (void)bias; }
extern "C" void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h) { (void)x; (void)y; (void)w; (void)h; }

static GLenum glFunc(int f)
{
	switch (f) {
	case GPU_NEVER: return GL_NEVER; case GPU_ALWAYS: return GL_ALWAYS; case GPU_EQUAL: return GL_EQUAL;
	case GPU_NOTEQUAL: return GL_NOTEQUAL; case GPU_LESS: return GL_LESS; case GPU_LEQUAL: return GL_LEQUAL;
	case GPU_GREATER: return GL_GREATER; default: return GL_GEQUAL;
	}
}
static GLenum glFactor(int f)
{
	switch (f) {
	case GPU_ZERO: return GL_ZERO; case GPU_ONE: return GL_ONE;
	case GPU_SRC_COLOR: return GL_SRC_COLOR; case GPU_ONE_MINUS_SRC_COLOR: return GL_ONE_MINUS_SRC_COLOR;
	case GPU_DST_COLOR: return GL_DST_COLOR; case GPU_ONE_MINUS_DST_COLOR: return GL_ONE_MINUS_DST_COLOR;
	case GPU_SRC_ALPHA: return GL_SRC_ALPHA; case GPU_ONE_MINUS_SRC_ALPHA: return GL_ONE_MINUS_SRC_ALPHA;
	case GPU_DST_ALPHA: return GL_DST_ALPHA; case GPU_ONE_MINUS_DST_ALPHA: return GL_ONE_MINUS_DST_ALPHA;
	case 10: return GL_CONSTANT_COLOR; case 11: return GL_ONE_MINUS_CONSTANT_COLOR;
	case 12: return GL_CONSTANT_ALPHA; case 13: return GL_ONE_MINUS_CONSTANT_ALPHA;
	case GPU_SRC_ALPHA_SATURATE: return GL_SRC_ALPHA_SATURATE;
	default: return GL_ONE;
	}
}
static GLenum glEq(int e)
{
	switch (e) {
	case GPU_BLEND_SUBTRACT: return GL_FUNC_SUBTRACT;
	case GPU_BLEND_REVERSE_SUBTRACT: return GL_FUNC_REVERSE_SUBTRACT;
	default: return GL_FUNC_ADD;   // MIN/MAX necesitan GLES3; casi no se usan
	}
}
static GLenum glStOp(int o)
{
	switch (o) {
	case GPU_STENCIL_ZERO: return GL_ZERO; case GPU_STENCIL_REPLACE: return GL_REPLACE;
	case GPU_STENCIL_INCR: return GL_INCR; case GPU_STENCIL_DECR: return GL_DECR;
	case GPU_STENCIL_INVERT: return GL_INVERT; case GPU_STENCIL_INCR_WRAP: return GL_INCR_WRAP;
	case GPU_STENCIL_DECR_WRAP: return GL_DECR_WRAP; default: return GL_KEEP;
	}
}

// ----------------------------------------------------------------------------- shaders
static const char* VS2D =
	"attribute vec3 aPos; attribute vec2 aTex; attribute vec2 aPt; attribute vec4 aCol;\n"
	"uniform mat4 uMdlv; uniform vec2 uScene;\n"
	"varying vec2 vTex; varying vec2 vPt; varying vec4 vCol;\n"
	"void main(){ vec4 p = uMdlv * vec4(aPos, 1.0);\n"
	"  gl_Position = vec4(p.x * 2.0 / uScene.x - 1.0, 1.0 - p.y * 2.0 / uScene.y, clamp(p.z, -1.0, 1.0), 1.0);\n"
	"  vTex = aTex; vPt = aPt; vCol = aCol; }\n";

static const char* FS2D =
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
	"varying vec2 vTex; varying vec2 vPt; varying vec4 vCol;\n"
	"uniform sampler2D uTex; uniform int uMode; uniform vec4 uFade;\n"
	"uniform int uAlphaFunc; uniform float uAlphaRef;\n"
	"void main(){\n"
	"  vec4 t = texture2D(uTex, vTex); vec4 c; float b = clamp(vPt.y, 0.0, 1.0);\n"
	"  if (uMode == 0) c = vCol;\n"
	"  else if (uMode == 1) { float d = length(vPt); c = vec4(vCol.rgb, vCol.a * (d < 0.9921875 ? 1.0 : 0.0)); }\n"
	"  else if (uMode == 2) c = vec4(vCol.rgb, vCol.a * t.a);\n"
	"  else if (uMode == 3) c = vec4(mix(t.rgb, vCol.rgb, b), t.a * vCol.a);\n"
	"  else if (uMode == 4) c = vec4(mix(t.rgb, t.rgb * vCol.rgb, b), t.a * vCol.a);\n"
	"  else if (uMode == 5) { float l = dot(t.rgb, vec3(0.302, 0.584, 0.114)); c = vec4(mix(t.rgb, clamp(l, 0.0, 1.0) * vCol.rgb, b), t.a * vCol.a); }\n"
	"  else if (uMode == 6) c = vec4(mix(t.rgb, clamp(t.rgb + vCol.rgb, 0.0, 1.0), b), t.a);\n"
	"  else if (uMode == 7) c = vec4(mix(t.rgb, clamp(t.rgb - vCol.rgb, 0.0, 1.0), b), t.a);\n"
	"  else if (uMode == 8) c = vec4(mix(t.rgb, clamp(1.0 - t.rgb + vCol.rgb, 0.0, 1.0), b), t.a);\n"
	"  else c = vec4(mix(t.rgb, clamp(1.0 - t.rgb - vCol.rgb, 0.0, 1.0), b), t.a);\n"
	"  c.rgb = mix(c.rgb, uFade.rgb, uFade.a);\n"
	"  float a = floor(c.a * 255.0 + 0.5);\n"
	"  if (uAlphaFunc == 0) discard;\n"
	"  else if (uAlphaFunc == 2 && !(a == uAlphaRef)) discard;\n"
	"  else if (uAlphaFunc == 3 && !(a != uAlphaRef)) discard;\n"
	"  else if (uAlphaFunc == 4 && !(a < uAlphaRef)) discard;\n"
	"  else if (uAlphaFunc == 5 && !(a <= uAlphaRef)) discard;\n"
	"  else if (uAlphaFunc == 6 && !(a > uAlphaRef)) discard;\n"
	"  else if (uAlphaFunc == 7 && !(a >= uAlphaRef)) discard;\n"
	"  gl_FragColor = c; }\n";

static const char* VSBLIT =
	"attribute vec2 aPos; attribute vec2 aTex; varying vec2 vTex; uniform vec4 uRect; uniform vec2 uWin;\n"
	"void main(){ vec2 p = uRect.xy + aPos * uRect.zw; gl_Position = vec4(p.x / uWin.x * 2.0 - 1.0, 1.0 - p.y / uWin.y * 2.0, 0.0, 1.0); vTex = aTex; }\n";
static const char* FSBLIT =
	"precision mediump float; varying vec2 vTex; uniform sampler2D uTex; uniform vec4 uColor; uniform int uSolid;\n"
	"void main(){ if (uSolid == 1) gl_FragColor = uColor; else gl_FragColor = texture2D(uTex, vTex) * uColor; }\n";

static GLuint g_prog2d = 0, g_progBlit = 0;
static GLint u_mdlv, u_scene, u_tex, u_mode, u_fade, u_afunc, u_aref;
static GLint ub_rect, ub_win, ub_tex, ub_color, ub_solid;
static GLuint g_whiteTex = 0;
static GLuint g_vbo = 0, g_ibo = 0;

static GLuint compile(GLenum type, const char* src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, nullptr);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetShaderInfoLog(s, sizeof(log), nullptr, log);
		Port_Log("Error de shader: %s", log);
	}
	return s;
}

static GLuint link(const char* vs, const char* fs, const char* const* attrs, int nattrs)
{
	GLuint p = glCreateProgram();
	glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
	glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
	for (int i = 0; i < nattrs; i++) glBindAttribLocation(p, i, attrs[i]);
	glLinkProgram(p);
	GLint ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetProgramInfoLog(p, sizeof(log), nullptr, log);
		Port_Log("Error al enlazar shaders: %s", log);
	}
	return p;
}

static void initShaders()
{
	const char* a2d[] = {"aPos", "aTex", "aPt", "aCol"};
	g_prog2d = link(VS2D, FS2D, a2d, 4);
	u_mdlv = glGetUniformLocation(g_prog2d, "uMdlv");
	u_scene = glGetUniformLocation(g_prog2d, "uScene");
	u_tex = glGetUniformLocation(g_prog2d, "uTex");
	u_mode = glGetUniformLocation(g_prog2d, "uMode");
	u_fade = glGetUniformLocation(g_prog2d, "uFade");
	u_afunc = glGetUniformLocation(g_prog2d, "uAlphaFunc");
	u_aref = glGetUniformLocation(g_prog2d, "uAlphaRef");
	const char* ab[] = {"aPos", "aTex"};
	g_progBlit = link(VSBLIT, FSBLIT, ab, 2);
	ub_rect = glGetUniformLocation(g_progBlit, "uRect");
	ub_win = glGetUniformLocation(g_progBlit, "uWin");
	ub_tex = glGetUniformLocation(g_progBlit, "uTex");
	ub_color = glGetUniformLocation(g_progBlit, "uColor");
	ub_solid = glGetUniformLocation(g_progBlit, "uSolid");
	glGenTextures(1, &g_whiteTex);
	glBindTexture(GL_TEXTURE_2D, g_whiteTex);
	u32 white = 0xFFFFFFFF;
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glGenBuffers(1, &g_vbo);
	glGenBuffers(1, &g_ibo);
}

// ----------------------------------------------------------------------------- destinos de dibujo
static void ensureTarget(C3D_RenderTarget* t)
{
	if (t->glFbo) return;
	int lw, lh, gw, gh;
	GLuint colorTex = 0;
	if (t->tex) {
		lw = t->tex->width;
		lh = t->tex->height;
		gw = lw * g_scale;
		gh = lh * g_scale;
		std::lock_guard<std::mutex> lk(g_texMu);
		TexEntry& e = g_tex[t->tex->data];
		e.rt = true;
		e.dirty = false;
		if (!e.id) glGenTextures(1, &e.id);
		glBindTexture(GL_TEXTURE_2D, e.id);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, gw, gh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		e.glW = gw; e.glH = gh; e.param = 0xFFFFFFFF;
		applyParams(e, t->tex->param);
		colorTex = e.id;
	} else {
		// pantallas: el framebuffer de la 3DS es vertical (240x400); aqui se usa horizontal
		lw = t->linked ? t->frameBuf.height : t->frameBuf.width;
		lh = t->linked ? t->frameBuf.width : t->frameBuf.height;
		gw = lw * g_scale;
		gh = lh * g_scale;
		glGenTextures(1, &colorTex);
		glBindTexture(GL_TEXTURE_2D, colorTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, gw, gh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		t->ownsColor = true;
	}
	t->glColor = colorTex;
	t->logicalW = lw;
	t->logicalH = lh;
	glGenFramebuffers(1, &t->glFbo);
	glBindFramebuffer(GL_FRAMEBUFFER, t->glFbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
	glGenRenderbuffers(1, &t->glDepth);
	glBindRenderbuffer(GL_RENDERBUFFER, t->glDepth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, gw, gh);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->glDepth);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t->glDepth);
	GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (st != GL_FRAMEBUFFER_COMPLETE) {
		// GPU sin profundidad+stencil juntos: se usan por separado
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, gw, gh);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->glDepth);
		GLuint sten = 0;
		glGenRenderbuffers(1, &sten);
		glBindRenderbuffer(GL_RENDERBUFFER, sten);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, gw, gh);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, sten);
		st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (st != GL_FRAMEBUFFER_COMPLETE) {
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
			st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		}
		Port_Log("FBO sin depth24/stencil8 combinado: %s", st == GL_FRAMEBUFFER_COMPLETE ? "usando depth16 (+stencil)" : "incompleto");
	}
	glViewport(0, 0, gw, gh);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0, 0, 0, 0);
	glClearDepthf(0.0f);
	glClearStencil(0);
	glDepthMask(GL_TRUE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glStencilMask(0xFF);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

static void bindTarget(C3D_RenderTarget* t)
{
	ensureTarget(t);
	glBindFramebuffer(GL_FRAMEBUFFER, t->glFbo);
	glViewport(0, 0, t->logicalW * g_scale, t->logicalH * g_scale);
}

extern "C" C3D_RenderTarget* C3D_RenderTargetCreate(int width, int height, GPU_COLORBUF colorFmt, C3D_DEPTHTYPE depthFmt)
{
	C3D_RenderTarget* t = (C3D_RenderTarget*)calloc(1, sizeof(C3D_RenderTarget));
	t->frameBuf.width = (u16)width;
	t->frameBuf.height = (u16)height;
	t->frameBuf.colorFmt = colorFmt;
	t->frameBuf.depthFmt = C3D_DEPTHTYPE_OK(depthFmt) ? C3D_DEPTHTYPE_VAL(depthFmt) : GPU_RB_DEPTH16;
	t->next = g_targets;
	if (g_targets) g_targets->prev = t;
	g_targets = t;
	return t;
}

extern "C" C3D_RenderTarget* C3D_RenderTargetCreateFromTex(C3D_Tex* tex, GPU_TEXFACE face, int level, C3D_DEPTHTYPE depthFmt)
{
	(void)face; (void)level;
	C3D_RenderTarget* t = C3D_RenderTargetCreate(tex->width, tex->height, GPU_RB_RGBA8, depthFmt);
	t->tex = tex;
	PortTex_Register(tex, true);
	return t;
}

extern "C" void C3D_RenderTargetDelete(C3D_RenderTarget* t)
{
	if (!t) return;
	if (g_curTarget == t) g_curTarget = nullptr;
	if (t->glFbo) glDeleteFramebuffers(1, &t->glFbo);
	if (t->glDepth) glDeleteRenderbuffers(1, &t->glDepth);
	if (t->ownsColor && t->glColor) glDeleteTextures(1, &t->glColor);
	if (t->prev) t->prev->next = t->next; else g_targets = t->next;
	if (t->next) t->next->prev = t->prev;
	free(t);
}

extern "C" void C3D_RenderTargetSetOutput(C3D_RenderTarget* target, gfxScreen_t screen, gfx3dSide_t side, u32 transferFlags)
{
	if (!target) return;
	target->linked = true;
	target->screen = screen;
	target->side = side;
	target->transferFlags = transferFlags;
}

extern "C" void C3D_RenderTargetClear(C3D_RenderTarget* target, C3D_ClearBits clearBits, u32 clearColor, u32 clearDepth)
{
	if (!target) return;
	C2D_Flush();
	bindTarget(target);
	glDisable(GL_SCISSOR_TEST);
	GLbitfield bits = 0;
	if (clearBits & C3D_CLEAR_COLOR) {
		// formato 0xRRGGBBAA
		glClearColor(((clearColor >> 24) & 0xFF) / 255.0f, ((clearColor >> 16) & 0xFF) / 255.0f,
		             ((clearColor >> 8) & 0xFF) / 255.0f, (clearColor & 0xFF) / 255.0f);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		bits |= GL_COLOR_BUFFER_BIT;
	}
	if (clearBits & C3D_CLEAR_DEPTH) {
		glClearDepthf((clearDepth & 0xFFFFFF) / 16777215.0f);
		glClearStencil((clearDepth >> 24) & 0xFF);
		glDepthMask(GL_TRUE);
		glStencilMask(0xFF);
		bits |= GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
	}
	glClear(bits);
	if (g_curTarget && g_curTarget != target) bindTarget(g_curTarget);
}

extern "C" bool C3D_FrameDrawOn(C3D_RenderTarget* target)
{
	if (!target) return false;
	g_curTarget = target;
	target->used = true;
	bindTarget(target);
	return true;
}

// ----------------------------------------------------------------------------- dibujo de citro2d
static void applyState(C3D_RenderTarget* t)
{
	// mezcla
	glEnable(GL_BLEND);
	glBlendEquationSeparate(glEq(g_st.colorEq), glEq(g_st.alphaEq));
	glBlendFuncSeparate(glFactor(g_st.srcC), glFactor(g_st.dstC), glFactor(g_st.srcA), glFactor(g_st.dstA));
	glBlendColor(((g_st.blendColor) & 0xFF) / 255.0f, ((g_st.blendColor >> 8) & 0xFF) / 255.0f,
	             ((g_st.blendColor >> 16) & 0xFF) / 255.0f, ((g_st.blendColor >> 24) & 0xFF) / 255.0f);
	// profundidad y mascaras de escritura
	int wm = g_st.writeMask;
	glColorMask((wm & 1) != 0, (wm & 2) != 0, (wm & 4) != 0, (wm & 8) != 0);
	if (g_st.depthTest) {
		glEnable(GL_DEPTH_TEST);
		glDepthFunc(glFunc(g_st.depthFunc));
		glDepthMask((wm & GPU_WRITE_DEPTH) != 0);
	} else {
		glDisable(GL_DEPTH_TEST);
	}
	// stencil
	if (g_st.stencil) {
		glEnable(GL_STENCIL_TEST);
		glStencilFunc(glFunc(g_st.stFunc), g_st.stRef, g_st.stIn);
		glStencilMask(g_st.stWrite);
		glStencilOp(glStOp(g_st.stFail), glStOp(g_st.stZFail), glStOp(g_st.stPass));
	} else {
		glDisable(GL_STENCIL_TEST);
	}
	// tijera: la 3DS la recibe en coordenadas del framebuffer vertical (240 x ancho)
	if (g_st.scissorMode != GPU_SCISSOR_DISABLE && t) {
		int x, y, w, h;
		if (t->linked) {
			int W = t->logicalW;
			int pl = g_st.sc[0], pt = g_st.sc[1], pr = g_st.sc[2], pb = g_st.sc[3];
			y = 240 - pr; h = pr - pl;
			x = W - pb; w = pb - pt;
		} else {
			x = g_st.sc[0]; y = g_st.sc[1]; w = g_st.sc[2] - g_st.sc[0]; h = g_st.sc[3] - g_st.sc[1];
		}
		if (w < 0) w = 0;
		if (h < 0) h = 0;
		glEnable(GL_SCISSOR_TEST);
		glScissor(x * g_scale, (t->logicalH - y - h) * g_scale, w * g_scale, h * g_scale);
	} else {
		glDisable(GL_SCISSOR_TEST);
	}
}

extern "C" void PortGfx_Draw2D(const C2Di_Vertex* vtx, size_t nvtx, const u16* idx, size_t nidx, u32 mode,
                               C3D_Tex* tex, const C3D_Mtx* mdlv, u32 sceneW, u32 sceneH, u32 fadeClr)
{
	if (!g_curTarget || !nidx || !nvtx) return;
	if (!onMainThread()) return;
	bindTarget(g_curTarget);
	applyState(g_curTarget);
	glUseProgram(g_prog2d);

	// matriz de citro3d (filas r[i] con componentes x,y,z,w) -> GL (por columnas)
	float m[16];
	for (int r = 0; r < 4; r++) {
		m[0 * 4 + r] = mdlv->r[r].x;
		m[1 * 4 + r] = mdlv->r[r].y;
		m[2 * 4 + r] = mdlv->r[r].z;
		m[3 * 4 + r] = mdlv->r[r].w;
	}
	glUniformMatrix4fv(u_mdlv, 1, GL_FALSE, m);
	glUniform2f(u_scene, (float)sceneW, (float)sceneH);
	int modeIdx = (int)((mode & C2DiF_Mode_Mask) >> C2DiF_Mode_Shift);
	glUniform1i(u_mode, modeIdx);
	glUniform4f(u_fade, (fadeClr & 0xFF) / 255.0f, ((fadeClr >> 8) & 0xFF) / 255.0f,
	            ((fadeClr >> 16) & 0xFF) / 255.0f, ((fadeClr >> 24) & 0xFF) / 255.0f);
	glUniform1i(u_afunc, g_st.alphaTest ? g_st.alphaFunc : GPU_ALWAYS);
	glUniform1f(u_aref, (float)g_st.alphaRef);
	glActiveTexture(GL_TEXTURE0);
	glUniform1i(u_tex, 0);
	bool textured = modeIdx >= 2;
	GLuint id = textured ? bindTexture(tex) : 0;
	if (!id) glBindTexture(GL_TEXTURE_2D, g_whiteTex);

	glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
	glBufferData(GL_ARRAY_BUFFER, nvtx * sizeof(C2Di_Vertex), vtx, GL_STREAM_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, nidx * sizeof(u16), idx, GL_STREAM_DRAW);
	const GLsizei st = sizeof(C2Di_Vertex);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glEnableVertexAttribArray(2);
	glEnableVertexAttribArray(3);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void*)offsetof(C2Di_Vertex, pos));
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, st, (void*)offsetof(C2Di_Vertex, texcoord));
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, (void*)offsetof(C2Di_Vertex, ptcoord));
	glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, (void*)offsetof(C2Di_Vertex, color));
	glDrawElements(GL_TRIANGLES, (GLsizei)nidx, GL_UNSIGNED_SHORT, nullptr);
}

// ----------------------------------------------------------------------------- cuadro
extern "C" bool C3D_Init(size_t cmdBufSize) { (void)cmdBufSize; return true; }
extern "C" void C3D_Fini(void) {}
extern "C" float C3D_GetCmdBufUsage(void) { return 0.0f; }
extern "C" void C3D_FlushAsync(void) {}
extern "C" float C3D_GetDrawingTime(void) { return 0.0f; }
extern "C" float C3D_GetProcessingTime(void) { return 0.0f; }
extern "C" float C3D_FrameRate(float fps) { return fps > 0 ? fps : 60.0f; }
extern "C" u32 C3D_FrameCounter(int id) { (void)id; return (u32)s_frameCounter; }
extern "C" void C3D_FrameEndHook(void (*hook)(void*), void* param) { PortGfx_SetFrameEndHook(hook, param); }
extern "C" void C3D_SyncDisplayTransfer(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 flags)
{ GX_DisplayTransfer(inadr, indim, outadr, outdim, flags); }

extern "C" bool C3D_FrameBegin(u8 flags)
{
	(void)flags;
	Port_PumpEvents();
	flushDeadTextures();
	return true;
}

extern "C" void C3D_FrameSplit(u8 flags) { (void)flags; }

extern "C" void C3D_FrameEnd(u8 flags)
{
	(void)flags;
	if (s_frameEndHook) s_frameEndHook(s_frameEndParam);
	Port_PresentFrame();
	s_frameCounter++;
}

// ----------------------------------------------------------------------------- composicion en la ventana
static C3D_RenderTarget* findScreen(gfxScreen_t s)
{
	for (C3D_RenderTarget* t = g_targets; t; t = t->next)
		if (t->linked && t->screen == s && t->side == GFX_LEFT && t->glFbo) return t;
	return nullptr;
}

static void blit(GLuint tex, float x, float y, float w, float h, float r = 1, float g = 1, float b = 1, float a = 1, bool flipV = true)
{
	glUseProgram(g_progBlit);
	glUniform4f(ub_rect, x, y, w, h);
	glUniform2f(ub_win, (float)g_portWinW, (float)g_portWinH);
	glUniform4f(ub_color, r, g, b, a);
	glUniform1i(ub_solid, tex ? 0 : 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex ? tex : g_whiteTex);
	glUniform1i(ub_tex, 0);
	float v0 = flipV ? 1.0f : 0.0f, v1 = flipV ? 0.0f : 1.0f;
	const float q[] = {0, 0, 0, v0, 1, 0, 1, v0, 0, 1, 0, v1, 1, 1, 1, v1};
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	for (int i = 2; i < 4; i++) glDisableVertexAttribArray(i);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, q);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, q + 2);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

extern "C" void PortGfx_OverlayRect(float x, float y, float w, float h, float r, float g, float b, float a)
{ blit(0, x, y, w, h, r, g, b, a); }
extern "C" void PortGfx_OverlayTex(unsigned tex, float x, float y, float w, float h, float a)
{ blit(tex, x, y, w, h, 1, 1, 1, a, false); }

// Acomoda las pantallas: horizontal = la de arriba grande a la izquierda y la de abajo a la derecha;
// vertical = una encima de otra (como la consola).
static void layoutScreens()
{
	float W = (float)g_portWinW, H = (float)g_portWinH;
	if (W >= H) {
		float topH = H, topW = topH * 400.0f / 240.0f;
		float rest = W - topW;
		if (rest < W * 0.22f) {   // pantalla casi 16:9: se achica la de arriba para que quepa la de abajo
			topW = W * 0.70f;
			topH = topW * 240.0f / 400.0f;
			rest = W - topW;
		}
		g_portTopRect = {0, (H - topH) * 0.5f, topW, topH};
		float bw = rest, bh = bw * 240.0f / 320.0f;
		if (bh > H * 0.62f) { bh = H * 0.62f; bw = bh * 320.0f / 240.0f; }
		g_portBottomRect = {topW + (rest - bw) * 0.5f, 0, bw, bh};
	} else {
		float topW = W, topH = topW * 240.0f / 400.0f;
		g_portTopRect = {0, 0, topW, topH};
		float bw = W * 0.8f, bh = bw * 240.0f / 320.0f;
		g_portBottomRect = {(W - bw) * 0.5f, topH, bw, bh};
	}
}

extern "C" void Port_PresentFrame(void)
{
	SDL_GL_GetDrawableSize(g_win, &g_portWinW, &g_portWinH);
	layoutScreens();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, g_portWinW, g_portWinH);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.02f, 0.02f, 0.03f, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glEnable(GL_BLEND);
	glBlendEquation(GL_FUNC_ADD);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	C3D_RenderTarget* top = findScreen(GFX_TOP);
	C3D_RenderTarget* bot = findScreen(GFX_BOTTOM);
	// las pantallas son opacas (en la consola no hay transparencia)
	glDisable(GL_BLEND);
	if (top) blit(top->glColor, g_portTopRect.x, g_portTopRect.y, g_portTopRect.w, g_portTopRect.h);
	if (bot) blit(bot->glColor, g_portBottomRect.x, g_portBottomRect.y, g_portBottomRect.w, g_portBottomRect.h);
	glEnable(GL_BLEND);
	PortInput_DrawOverlay();
	extern void Port_MaybeScreenshot(void);
	Port_MaybeScreenshot();
	SDL_GL_SwapWindow(g_win);
	if (g_curTarget) bindTarget(g_curTarget);
}

// ----------------------------------------------------------------------------- ventana
extern "C" bool Port_InitWindow(void)
{
	if (g_win) return true;
	g_mainThread = std::this_thread::get_id();
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "1");
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
		Port_Log("SDL_Init: %s", SDL_GetError());
		return false;
	}
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
	int w = 1280, h = 720;
	Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#ifdef __ANDROID__
	flags |= SDL_WINDOW_FULLSCREEN;
	SDL_DisplayMode dm;
	if (SDL_GetDesktopDisplayMode(0, &dm) == 0) { w = dm.w; h = dm.h; }
#else
	if (const char* s = getenv("PORT_WIN")) sscanf(s, "%dx%d", &w, &h);
#endif
	g_win = SDL_CreateWindow("Snake Engine", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
	if (!g_win) {
		Port_Log("SDL_CreateWindow: %s", SDL_GetError());
		return false;
	}
	g_gl = SDL_GL_CreateContext(g_win);
	if (!g_gl) {
		Port_Log("SDL_GL_CreateContext: %s", SDL_GetError());
		return false;
	}
	SDL_GL_MakeCurrent(g_win, g_gl);
	SDL_GL_SetSwapInterval(1);
	SDL_GL_GetDrawableSize(g_win, &g_portWinW, &g_portWinH);
	int shortSide = std::min(g_portWinW, g_portWinH);
	g_scale = std::max(1, std::min(4, (int)std::lround(shortSide / 240.0)));
	if (const char* s = getenv("PORT_SCALE")) g_scale = std::max(1, atoi(s));
	Port_Log("Ventana %dx%d, GL: %s / %s, escala x%d", g_portWinW, g_portWinH,
	         (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER), g_scale);
	initShaders();
	layoutScreens();
	return true;
}

extern "C" SDL_Window* Port_Window(void) { return g_win; }

// ----------------------------------------------------------------------------- gfx de libctru
extern "C" void gfxInitDefault(void) { Port_InitWindow(); }
extern "C" void gfxExit(void) {}
extern "C" void gfxSet3D(bool enable) { (void)enable; }
extern "C" bool gfxIsWide(void) { return false; }
extern "C" void gfxSetWide(bool enable) { (void)enable; }
extern "C" void gspWaitForVBlank(void) { Port_PumpEvents(); SDL_Delay(16); }
extern "C" void gspWaitForPPF(void) {}
extern "C" Result gspLcdInit(void) { return 0; }
extern "C" void gspLcdExit(void) {}
extern "C" Result GSPLCD_PowerOnBacklight(u32 screen) { (void)screen; return 0; }
extern "C" Result GSPLCD_PowerOffBacklight(u32 screen) { (void)screen; return 0; }

// Transferencias de imagen (video .snaky): lineal -> mosaico. Por ahora solo el caso del video.
extern "C" Result GX_DisplayTransfer(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 flags)
{
	static bool warned = false;
	if (!warned) { Port_Log("GX_DisplayTransfer: aun no implementado (video)"); warned = true; }
	(void)inadr; (void)indim; (void)outadr; (void)outdim; (void)flags;
	return 0;
}
extern "C" Result GX_TextureCopy(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 size, u32 flags)
{
	(void)indim; (void)outdim; (void)flags;
	memcpy(outadr, inadr, size);
	PortTex_MarkDirtyRange(outadr, size);
	return 0;
}

// ----------------------------------------------------------------------------- utilidades para los controles y pruebas
extern "C" unsigned PortGfx_CreateTexture(const u8* rgba, int w, int h)
{
	GLuint id = 0;
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return id;
}

#ifndef __ANDROID__
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#endif

// PC: PORT_SHOT_DIR=carpeta PORT_SHOT_FRAMES=60,200,400 -> capturas de la ventana
void Port_MaybeScreenshot(void)
{
#ifndef __ANDROID__
	static std::vector<long> frames;
	static bool parsed = false;
	const char* dir = getenv("PORT_SHOT_DIR");
	if (!dir) return;
	if (!parsed) {
		parsed = true;
		if (const char* f = getenv("PORT_SHOT_FRAMES")) {
			const char* p = f;
			while (*p) { frames.push_back(strtol(p, (char**)&p, 10)); if (*p == ',') p++; else if (*p) p++; }
		}
	}
	long cur = (long)s_frameCounter;
	if (std::find(frames.begin(), frames.end(), cur) == frames.end()) return;
	std::vector<u8> px((size_t)g_portWinW * g_portWinH * 4);
	glReadPixels(0, 0, g_portWinW, g_portWinH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
	std::vector<u8> flip(px.size());
	for (int y = 0; y < g_portWinH; y++)
		memcpy(&flip[(size_t)y * g_portWinW * 4], &px[(size_t)(g_portWinH - 1 - y) * g_portWinW * 4], (size_t)g_portWinW * 4);
	for (size_t i = 3; i < flip.size(); i += 4) flip[i] = 255;
	char name[512];
	snprintf(name, sizeof(name), "%s/shot_%05ld.png", dir, cur);
	stbi_write_png(name, g_portWinW, g_portWinH, 4, flip.data(), g_portWinW * 4);
	Port_Log("Captura: %s", name);
#endif
}
