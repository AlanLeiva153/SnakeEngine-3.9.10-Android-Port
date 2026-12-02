// =============================================================================
// Snake Engine Mobile - sistema: tiempo, hilos, candados, memoria y servicios de la 3DS
// que en el telefono no existen (red de Nintendo, bateria, configuracion...).
// =============================================================================
#include "port_internal.h"

#include <SDL.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

extern "C" {
u32 __ctru_heap_size = 256u * 1024 * 1024;
u32 __ctru_linear_heap_size = 64u * 1024 * 1024;
}

// ----------------------------------------------------------------------------- tiempo
static const auto k_start = std::chrono::steady_clock::now();

extern "C" u64 osGetTime(void)
{
	// la 3DS cuenta milisegundos desde 1900; el motor solo usa diferencias
	using namespace std::chrono;
	return (u64)duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count() + 2208988800000ULL;
}

extern "C" u64 svcGetSystemTick(void)
{
	using namespace std::chrono;
	double ns = (double)duration_cast<nanoseconds>(steady_clock::now() - k_start).count();
	return (u64)(ns * (SYSCLOCK_ARM11 / 1e9));
}

extern "C" void svcSleepThread(s64 ns)
{
	if (ns <= 0) { std::this_thread::yield(); return; }
	std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
}

extern "C" void osSetSpeedupEnable(bool enable) { (void)enable; }
extern "C" float osGet3DSliderState(void) { return 0.0f; }
extern "C" void svcBreak(u32 r) { Port_Log("svcBreak(%u)", r); abort(); }
extern "C" Result svcOutputDebugString(const char* str, s32 length) { Port_Log("%.*s", (int)length, str); return 0; }
extern "C" Result svcGetThreadPriority(s32* out, Handle h) { (void)h; if (out) *out = 0x30; return 0; }
extern "C" Result svcCloseHandle(Handle h) { (void)h; return 0; }
extern "C" Result svcGetResourceLimit(Handle* rl, Handle p) { (void)p; if (rl) *rl = 1; return 0; }
extern "C" Result svcGetResourceLimitLimitValues(s64* values, Handle rl, ResourceLimitType* names, s32 n)
{ (void)rl; for (s32 i = 0; i < n; i++) values[i] = names[i] == RESLIMIT_COMMIT ? 256ll << 20 : 0x18; return 0; }
extern "C" Result svcGetResourceLimitCurrentValues(s64* values, Handle rl, ResourceLimitType* names, s32 n)
{ (void)rl; for (s32 i = 0; i < n; i++) values[i] = names[i] == RESLIMIT_COMMIT ? 64ll << 20 : 0; return 0; }
extern "C" Result svcControlMemory(u32* out, u32 a0, u32 a1, u32 size, MemOp op, MemPerm perm)
{ (void)a0; (void)a1; (void)size; (void)op; (void)perm; if (out) *out = 0; return 0; }

// ----------------------------------------------------------------------------- memoria
extern "C" void* linearMemAlign(size_t size, size_t alignment)
{
	if (alignment < sizeof(void*)) alignment = sizeof(void*);
	void* p = nullptr;
	if (posix_memalign(&p, alignment, size ? size : 1) != 0) return nullptr;
	return p;
}
extern "C" void* linearAlloc(size_t size) { return linearMemAlign(size, 0x80); }
extern "C" void* linearRealloc(void* mem, size_t size) { return realloc(mem, size); }
extern "C" void linearFree(void* mem) { free(mem); }
extern "C" u32 linearSpaceFree(void) { return 48u * 1024 * 1024; }
extern "C" u32 osConvertVirtToPhys(const void* v) { return (u32)(uintptr_t)v; }
extern "C" void* vramAlloc(size_t size) { return linearAlloc(size); }
extern "C" void* vramAllocAt(size_t size, int pos) { (void)pos; return linearAlloc(size); }
extern "C" void* vramMemAlign(size_t size, size_t alignment) { return linearMemAlign(size, alignment); }
extern "C" void vramFree(void* mem) { free(mem); }
extern "C" u32 vramSpaceFree(void) { return 4u * 1024 * 1024; }

// ----------------------------------------------------------------------------- candados y eventos
static std::mutex g_syncMu;
static std::condition_variable g_syncCv;

extern "C" void LightLock_Init(LightLock* lock) { __atomic_store_n(lock, 0, __ATOMIC_SEQ_CST); }
extern "C" int LightLock_TryLock(LightLock* lock)
{
	s32 expected = 0;
	return __atomic_compare_exchange_n(lock, &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED) ? 0 : 1;
}
extern "C" void LightLock_Lock(LightLock* lock)
{
	int spins = 0;
	while (LightLock_TryLock(lock) != 0) {
		if (++spins < 64) std::this_thread::yield();
		else std::this_thread::sleep_for(std::chrono::microseconds(100));
	}
}
extern "C" void LightLock_Unlock(LightLock* lock) { __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }

extern "C" void RecursiveLock_Init(RecursiveLock* l) { LightLock_Init(&l->lock); l->thread_tag = 0; l->counter = 0; }
static u32 threadTag()
{
	static thread_local u32 tag = 0;
	static std::atomic<u32> next{1};
	if (!tag) tag = next++;
	return tag;
}
extern "C" void RecursiveLock_Lock(RecursiveLock* l)
{
	u32 me = threadTag();
	if (__atomic_load_n(&l->thread_tag, __ATOMIC_ACQUIRE) == me) { l->counter++; return; }
	LightLock_Lock(&l->lock);
	l->thread_tag = me;
	l->counter = 1;
}
extern "C" void RecursiveLock_Unlock(RecursiveLock* l)
{
	if (--l->counter == 0) { l->thread_tag = 0; LightLock_Unlock(&l->lock); }
}

// LightEvent: state 0 = apagado, 1 = encendido
extern "C" void LightEvent_Init(LightEvent* e, ResetType t)
{
	std::lock_guard<std::mutex> lk(g_syncMu);
	e->state = 0;
	e->lock = (LightLock)t;   // se guarda el tipo de reinicio aqui
}
extern "C" void LightEvent_Clear(LightEvent* e) { std::lock_guard<std::mutex> lk(g_syncMu); e->state = 0; }
extern "C" void LightEvent_Pulse(LightEvent* e)
{
	std::lock_guard<std::mutex> lk(g_syncMu);
	e->state = 2;   // despierta a quien espera pero no queda encendido
	g_syncCv.notify_all();
}
extern "C" void LightEvent_Signal(LightEvent* e)
{
	std::lock_guard<std::mutex> lk(g_syncMu);
	e->state = 1;
	g_syncCv.notify_all();
}
static bool takeEvent(LightEvent* e)
{
	if (e->state == 0) return false;
	if (e->state == 2 || (ResetType)e->lock == RESET_ONESHOT) e->state = 0;
	return true;
}
extern "C" int LightEvent_TryWait(LightEvent* e) { std::lock_guard<std::mutex> lk(g_syncMu); return takeEvent(e) ? 1 : 0; }
extern "C" void LightEvent_Wait(LightEvent* e)
{
	std::unique_lock<std::mutex> lk(g_syncMu);
	while (!takeEvent(e)) g_syncCv.wait_for(lk, std::chrono::milliseconds(20));
}
extern "C" int LightEvent_WaitTimeout(LightEvent* e, s64 timeout_ns)
{
	std::unique_lock<std::mutex> lk(g_syncMu);
	auto end = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout_ns);
	while (!takeEvent(e)) {
		if (std::chrono::steady_clock::now() >= end) return 1;
		g_syncCv.wait_until(lk, end);
	}
	return 0;
}

extern "C" void LightSemaphore_Init(LightSemaphore* s, s16 initial, s16 max)
{ std::lock_guard<std::mutex> lk(g_syncMu); s->current_count = initial; s->num_threads_acq = 0; s->max_count = max; }
extern "C" void LightSemaphore_Acquire(LightSemaphore* s, s32 count)
{
	std::unique_lock<std::mutex> lk(g_syncMu);
	while (s->current_count < count) g_syncCv.wait_for(lk, std::chrono::milliseconds(20));
	s->current_count -= count;
}
extern "C" void LightSemaphore_Release(LightSemaphore* s, s32 count)
{
	std::lock_guard<std::mutex> lk(g_syncMu);
	s->current_count += count;
	g_syncCv.notify_all();
}

// ----------------------------------------------------------------------------- hilos
struct Thread_tag {
	std::thread th;
	ThreadFunc fn;
	void* arg;
	std::atomic<bool> finished{false};
	bool detached = false;
};

extern "C" Thread threadCreate(ThreadFunc entry, void* arg, size_t stack, int prio, int core, bool detached)
{
	(void)stack; (void)prio; (void)core;
	Thread t = new Thread_tag();
	t->fn = entry;
	t->arg = arg;
	t->detached = detached;
	t->th = std::thread([t] {
		t->fn(t->arg);
		t->finished = true;
		{
			std::lock_guard<std::mutex> lk(g_syncMu);
			g_syncCv.notify_all();
		}
	});
	if (detached) t->th.detach();
	return t;
}

extern "C" Result threadJoin(Thread t, u64 timeout_ns)
{
	if (!t) return -1;
	if (timeout_ns != U64_MAX) {
		std::unique_lock<std::mutex> lk(g_syncMu);
		auto end = std::chrono::steady_clock::now() + std::chrono::nanoseconds((s64)std::min<u64>(timeout_ns, 1ull << 62));
		while (!t->finished) {
			if (std::chrono::steady_clock::now() >= end) return -1;
			g_syncCv.wait_until(lk, end);
		}
	}
	if (t->th.joinable()) t->th.join();
	return 0;
}

extern "C" void threadFree(Thread t)
{
	if (!t) return;
	if (t->th.joinable()) {
		if (t->finished) t->th.join();
		else t->th.detach();   // como en la 3DS: liberar un hilo vivo no lo detiene
	}
	if (!t->detached) delete t;
}

extern "C" void threadExit(int rc) { (void)rc; }
extern "C" Thread threadGetCurrent(void) { return nullptr; }

// ----------------------------------------------------------------------------- APT
static aptHookCookie* g_hooks = nullptr;
static bool g_homeAllowed = true;

extern "C" bool aptMainLoop(void) { return !Port_ShouldQuit(); }
extern "C" bool aptShouldClose(void) { return Port_ShouldQuit(); }
extern "C" void aptHook(aptHookCookie* c, aptHookFn cb, void* param)
{
	c->callback = cb;
	c->param = param;
	c->next = g_hooks;
	g_hooks = c;
}
extern "C" void aptUnhook(aptHookCookie* c)
{
	for (aptHookCookie** p = &g_hooks; *p; p = &(*p)->next)
		if (*p == c) { *p = c->next; break; }
}
extern "C" void Port_RunAptHooks(APT_HookType type)
{
	for (aptHookCookie* c = g_hooks; c; c = c->next)
		if (c->callback) c->callback(type, c->param);
}
extern "C" void aptSetHomeAllowed(bool allowed) { g_homeAllowed = allowed; }
extern "C" Result APT_CheckNew3DS(bool* out) { if (out) *out = true; return 0; }   // telefono = "New 3DS"
extern "C" Result APT_SetAppCpuTimeLimit(u32 percent) { (void)percent; return 0; }

// ----------------------------------------------------------------------------- romfs, consola
extern "C" Result romfsInit(void) { port_user_dir(); return 0; }
extern "C" Result romfsExit(void) { return 0; }
extern "C" PrintConsole* consoleInit(gfxScreen_t screen, PrintConsole* console) { (void)screen; return console; }
extern "C" void consoleClear(void) {}

// ----------------------------------------------------------------------------- configuracion y hardware
extern "C" Result cfguInit(void) { return 0; }
extern "C" void cfguExit(void) {}
extern "C" Result CFGU_GetSystemLanguage(u8* lang)
{
	if (!lang) return -1;
	*lang = CFG_LANGUAGE_EN;
	SDL_Locale* loc = SDL_GetPreferredLocales();
	if (loc && loc[0].language) {
		const char* l = loc[0].language;
		if (!strncmp(l, "es", 2)) *lang = CFG_LANGUAGE_ES;
		else if (!strncmp(l, "ja", 2)) *lang = CFG_LANGUAGE_JP;
		else if (!strncmp(l, "fr", 2)) *lang = CFG_LANGUAGE_FR;
		else if (!strncmp(l, "de", 2)) *lang = CFG_LANGUAGE_DE;
		else if (!strncmp(l, "it", 2)) *lang = CFG_LANGUAGE_IT;
	}
	if (loc) SDL_free(loc);
	return 0;
}
extern "C" Result CFGU_GetConfigInfoBlk2(u32 size, u32 blkID, void* out)
{
	if (!out) return -1;
	memset(out, 0, size);
	if (blkID == 0x000A0000 && size >= 2) {
		// nombre del usuario (UTF-16): "Player"
		const char* name = "Player";
		u16* o = (u16*)out;
		for (u32 i = 0; name[i] && (i + 1) * 2 < size; i++) o[i] = (u16)name[i];
		return 0;
	}
	if (blkID == 0x000A0002 && size >= 1) return CFGU_GetSystemLanguage((u8*)out);
	return 0;
}

static int batteryPercent()
{
	int secs = 0, pct = -1;
	SDL_GetPowerInfo(&secs, &pct);
	return pct < 0 ? 100 : pct;
}
extern "C" Result mcuHwcInit(void) { return 0; }
extern "C" void mcuHwcExit(void) {}
extern "C" Result MCUHWC_GetBatteryLevel(u8* level) { if (level) *level = (u8)batteryPercent(); return 0; }
extern "C" Result MCUHWC_GetBatteryVoltage(u8* v) { if (v) *v = 200; return 0; }
extern "C" Result MCUHWC_SetInfoLedPattern(const InfoLedPattern* p) { (void)p; return 0; }
extern "C" Result MCUHWC_Set3dLedState(bool s) { (void)s; return 0; }
extern "C" Result MCUHWC_SetCameraLedState(bool s) { (void)s; return 0; }
extern "C" Result ptmuInit(void) { return 0; }
extern "C" void ptmuExit(void) {}
extern "C" Result PTMU_GetBatteryLevel(u8* out) { if (out) *out = (u8)((batteryPercent() + 19) / 20); return 0; }
extern "C" Result PTMU_GetBatteryChargeState(u8* out)
{
	int s, p;
	SDL_PowerState st = SDL_GetPowerInfo(&s, &p);
	if (out) *out = (st == SDL_POWERSTATE_CHARGING) ? 1 : 0;
	return 0;
}
extern "C" Result PTMU_GetAdapterState(bool* out)
{
	int s, p;
	SDL_PowerState st = SDL_GetPowerInfo(&s, &p);
	if (out) *out = st == SDL_POWERSTATE_CHARGING || st == SDL_POWERSTATE_CHARGED;
	return 0;
}

// ----------------------------------------------------------------------------- red de la 3DS (no disponible)
// El buscador de actualizaciones del motor usa httpc: aqui siempre "sin conexion".
extern "C" Result httpcInit(u32 s) { (void)s; return -1; }
extern "C" void httpcExit(void) {}
extern "C" Result httpcOpenContext(httpcContext* c, HTTPC_RequestMethod m, const char* url, u32 p) { (void)c; (void)m; (void)url; (void)p; return -1; }
extern "C" Result httpcCloseContext(httpcContext* c) { (void)c; return 0; }
extern "C" Result httpcAddRequestHeaderField(httpcContext* c, const char* n, const char* v) { (void)c; (void)n; (void)v; return -1; }
extern "C" Result httpcSetSSLOpt(httpcContext* c, u32 o) { (void)c; (void)o; return -1; }
extern "C" Result httpcSetKeepAlive(httpcContext* c, HTTPC_KeepAlive o) { (void)c; (void)o; return -1; }
extern "C" Result httpcBeginRequest(httpcContext* c) { (void)c; return -1; }
extern "C" Result httpcGetResponseStatusCode(httpcContext* c, u32* out) { (void)c; if (out) *out = 0; return -1; }
extern "C" Result httpcGetResponseHeader(httpcContext* c, const char* n, char* v, u32 m) { (void)c; (void)n; if (v && m) v[0] = 0; return -1; }
extern "C" Result httpcGetDownloadSizeState(httpcContext* c, u32* d, u32* t) { (void)c; if (d) *d = 0; if (t) *t = 0; return -1; }
extern "C" Result httpcDownloadData(httpcContext* c, u8* b, u32 s, u32* d) { (void)c; (void)b; (void)s; if (d) *d = 0; return -1; }
extern "C" Result socInit(u32* a, u32 s) { (void)a; (void)s; return -1; }
extern "C" Result socExit(void) { return 0; }
extern "C" Result acInit(void) { return -1; }
extern "C" void acExit(void) {}
