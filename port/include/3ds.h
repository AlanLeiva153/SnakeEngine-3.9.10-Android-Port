// =============================================================================
// Snake Engine Mobile - imitacion de libctru (3DS) sobre SDL2.
// Solo lo que usa Snake Engine. Las funciones viven en port/src/*.cpp.
// =============================================================================
#pragma once

#include <3ds/types.h>
#include <3ds/gpu/enums.h>
#include <3ds/font.h>
#include <3ds/util/decompress.h>
#include <3ds/util/utf.h>
#include <3ds/allocator/vram.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// ----------------------------------------------------------------- resultados
#define R_SUCCEEDED(res) ((res) >= 0)
#define R_FAILED(res)    ((res) < 0)
#define RL_SUCCESS 0
#define MAKERESULT(level, summary, module, description) ((Result)-1)

// ----------------------------------------------------------------- pantallas
typedef enum { GFX_TOP = 0, GFX_BOTTOM = 1 } gfxScreen_t;
typedef enum { GFX_LEFT = 0, GFX_RIGHT = 1 } gfx3dSide_t;

#define GSP_SCREEN_TOP           0
#define GSP_SCREEN_BOTTOM        1
#define GSP_SCREEN_WIDTH         240
#define GSP_SCREEN_HEIGHT_TOP    400
#define GSP_SCREEN_HEIGHT_TOP_2X 800
#define GSP_SCREEN_HEIGHT_BOTTOM 320

void gfxInitDefault(void);
void gfxExit(void);
void gfxSet3D(bool enable);
bool gfxIsWide(void);
void gfxSetWide(bool enable);
void gspWaitForVBlank(void);
void gspWaitForPPF(void);
Result GSPGPU_FlushDataCache(const void* adr, u32 size);
Result GSPGPU_InvalidateDataCache(const void* adr, u32 size);

enum { GSPLCD_SCREEN_TOP = 1, GSPLCD_SCREEN_BOTTOM = 2, GSPLCD_SCREEN_BOTH = 3 };
Result gspLcdInit(void);
void gspLcdExit(void);
Result GSPLCD_PowerOnBacklight(u32 screen);
Result GSPLCD_PowerOffBacklight(u32 screen);

// GX (transferencias de imagen; solo se usa para el video)
typedef enum {
	GX_TRANSFER_FMT_RGBA8 = 0, GX_TRANSFER_FMT_RGB8 = 1, GX_TRANSFER_FMT_RGB565 = 2,
	GX_TRANSFER_FMT_RGB5A1 = 3, GX_TRANSFER_FMT_RGBA4 = 4
} GX_TRANSFER_FORMAT;
typedef enum { GX_TRANSFER_SCALE_NO = 0, GX_TRANSFER_SCALE_X = 1, GX_TRANSFER_SCALE_XY = 2 } GX_TRANSFER_SCALE;
#define GX_TRANSFER_FLIP_VERT(x)   ((x)<<0)
#define GX_TRANSFER_OUT_TILED(x)   ((x)<<1)
#define GX_TRANSFER_RAW_COPY(x)    ((x)<<3)
#define GX_TRANSFER_IN_FORMAT(x)   ((x)<<8)
#define GX_TRANSFER_OUT_FORMAT(x)  ((x)<<12)
#define GX_TRANSFER_SCALING(x)     ((x)<<24)
#define GX_BUFFER_DIM(w, h) (((h)<<16)|((w)&0xFFFF))
Result GX_DisplayTransfer(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 flags);
Result GX_TextureCopy(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 size, u32 flags);

// ----------------------------------------------------------------- controles
enum {
	KEY_A = BIT(0), KEY_B = BIT(1), KEY_SELECT = BIT(2), KEY_START = BIT(3),
	KEY_DRIGHT = BIT(4), KEY_DLEFT = BIT(5), KEY_DUP = BIT(6), KEY_DDOWN = BIT(7),
	KEY_R = BIT(8), KEY_L = BIT(9), KEY_X = BIT(10), KEY_Y = BIT(11),
	KEY_ZL = BIT(14), KEY_ZR = BIT(15), KEY_TOUCH = BIT(20),
	KEY_CSTICK_RIGHT = BIT(24), KEY_CSTICK_LEFT = BIT(25), KEY_CSTICK_UP = BIT(26), KEY_CSTICK_DOWN = BIT(27),
	KEY_CPAD_RIGHT = BIT(28), KEY_CPAD_LEFT = BIT(29), KEY_CPAD_UP = BIT(30), KEY_CPAD_DOWN = BIT(31),
	KEY_UP = KEY_DUP | KEY_CPAD_UP, KEY_DOWN = KEY_DDOWN | KEY_CPAD_DOWN,
	KEY_LEFT = KEY_DLEFT | KEY_CPAD_LEFT, KEY_RIGHT = KEY_DRIGHT | KEY_CPAD_RIGHT,
};
typedef struct { u16 px; u16 py; } touchPosition;
typedef struct { s16 dx; s16 dy; } circlePosition;
void hidScanInput(void);
u32 hidKeysHeld(void);
u32 hidKeysDown(void);
u32 hidKeysUp(void);
void hidTouchRead(touchPosition* pos);
void hidCircleRead(circlePosition* pos);
Result hidInit(void);
void hidExit(void);

// ----------------------------------------------------------------- APT (sistema)
typedef enum {
	APTHOOK_ONSUSPEND = 0, APTHOOK_ONRESTORE, APTHOOK_ONSLEEP, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT, APTHOOK_COUNT
} APT_HookType;
typedef void (*aptHookFn)(APT_HookType hook, void* param);
typedef struct tag_aptHookCookie { struct tag_aptHookCookie* next; aptHookFn callback; void* param; } aptHookCookie;
bool aptMainLoop(void);
void aptHook(aptHookCookie* cookie, aptHookFn callback, void* param);
void aptUnhook(aptHookCookie* cookie);
void aptSetHomeAllowed(bool allowed);
bool aptShouldClose(void);
Result APT_CheckNew3DS(bool* out);
Result APT_SetAppCpuTimeLimit(u32 percent);

// ----------------------------------------------------------------- OS / SVC
#define SYSCLOCK_SOC   (16756991)
#define SYSCLOCK_ARM9  (SYSCLOCK_SOC * 8)
#define SYSCLOCK_ARM11 (SYSCLOCK_ARM9 * 2)
#define CUR_PROCESS_HANDLE 0xFFFF8001
#define CUR_THREAD_HANDLE  0xFFFF8000
#define USERBREAK_PANIC 0
#define OS_HEAP_AREA_BEGIN 0x08000000
typedef enum { MEMOP_FREE = 1, MEMOP_RESERVE = 2, MEMOP_ALLOC = 3, MEMOP_MAP = 4, MEMOP_UNMAP = 5, MEMOP_PROT = 6,
               MEMOP_REGION_APP = 0x100, MEMOP_LINEAR_FLAG = 0x10000, MEMOP_ALLOC_LINEAR = MEMOP_LINEAR_FLAG | MEMOP_ALLOC } MemOp;
typedef enum { MEMPERM_READ = 1, MEMPERM_WRITE = 2, MEMPERM_EXECUTE = 4, MEMPERM_DONTCARE = 0x10000000 } MemPerm;
typedef enum { RESLIMIT_PRIORITY = 0, RESLIMIT_COMMIT = 1 } ResourceLimitType;

u64 osGetTime(void);
void osSetSpeedupEnable(bool enable);
float osGet3DSliderState(void);
u64 svcGetSystemTick(void);
void svcSleepThread(s64 ns);
void svcBreak(u32 breakReason);
Result svcOutputDebugString(const char* str, s32 length);
Result svcGetThreadPriority(s32* out, Handle handle);
Result svcCloseHandle(Handle handle);
Result svcGetResourceLimit(Handle* resourceLimit, Handle process);
Result svcGetResourceLimitLimitValues(s64* values, Handle resourceLimit, ResourceLimitType* names, s32 nameCount);
Result svcGetResourceLimitCurrentValues(s64* values, Handle resourceLimit, ResourceLimitType* names, s32 nameCount);
Result svcControlMemory(u32* addr_out, u32 addr0, u32 addr1, u32 size, MemOp op, MemPerm perm);

// ----------------------------------------------------------------- memoria
void* linearAlloc(size_t size);
void* linearMemAlign(size_t size, size_t alignment);
void* linearRealloc(void* mem, size_t size);
void linearFree(void* mem);
u32 linearSpaceFree(void);
u32 osConvertVirtToPhys(const void* vaddr);
extern u32 __ctru_heap_size;
extern u32 __ctru_linear_heap_size;

// ----------------------------------------------------------------- hilos y candados
typedef s32 LightLock;
typedef struct { s32 state; LightLock lock; } LightEvent;
typedef struct { s32 current_count; s16 num_threads_acq; s16 max_count; } LightSemaphore;
typedef struct { LightLock lock; u32 thread_tag; u32 counter; } RecursiveLock;
typedef enum { RESET_ONESHOT = 0, RESET_STICKY = 1, RESET_PULSE = 2 } ResetType;

void LightLock_Init(LightLock* lock);
void LightLock_Lock(LightLock* lock);
int  LightLock_TryLock(LightLock* lock);
void LightLock_Unlock(LightLock* lock);
void LightEvent_Init(LightEvent* event, ResetType reset_type);
void LightEvent_Clear(LightEvent* event);
void LightEvent_Pulse(LightEvent* event);
void LightEvent_Signal(LightEvent* event);
int  LightEvent_TryWait(LightEvent* event);
void LightEvent_Wait(LightEvent* event);
int  LightEvent_WaitTimeout(LightEvent* event, s64 timeout_ns);
void LightSemaphore_Init(LightSemaphore* semaphore, s16 initial_count, s16 max_count);
void LightSemaphore_Acquire(LightSemaphore* semaphore, s32 count);
void LightSemaphore_Release(LightSemaphore* semaphore, s32 count);
void RecursiveLock_Init(RecursiveLock* lock);
void RecursiveLock_Lock(RecursiveLock* lock);
void RecursiveLock_Unlock(RecursiveLock* lock);

typedef struct Thread_tag* Thread;
Thread threadCreate(ThreadFunc entrypoint, void* arg, size_t stack_size, int prio, int core_id, bool detached);
Result threadJoin(Thread thread, u64 timeout_ns);
void threadFree(Thread thread);
void threadExit(int rc);
Thread threadGetCurrent(void);

// ----------------------------------------------------------------- RomFS / archivos
Result romfsInit(void);
Result romfsExit(void);

// ----------------------------------------------------------------- consola de texto
typedef struct PrintConsole PrintConsole;
PrintConsole* consoleInit(gfxScreen_t screen, PrintConsole* console);
void consoleClear(void);

// ----------------------------------------------------------------- configuracion / hardware
typedef enum { CFG_REGION_JPN = 0, CFG_REGION_USA = 1, CFG_REGION_EUR = 2, CFG_REGION_AUS = 3,
               CFG_REGION_CHN = 4, CFG_REGION_KOR = 5, CFG_REGION_TWN = 6 } CFG_Region;
typedef enum { CFG_LANGUAGE_JP = 0, CFG_LANGUAGE_EN = 1, CFG_LANGUAGE_FR = 2, CFG_LANGUAGE_DE = 3,
               CFG_LANGUAGE_IT = 4, CFG_LANGUAGE_ES = 5 } CFG_Language;
Result cfguInit(void);
void cfguExit(void);
Result CFGU_GetConfigInfoBlk2(u32 size, u32 blkID, void* outData);
Result CFGU_GetSystemLanguage(u8* language);
Result mcuHwcInit(void);
void mcuHwcExit(void);
Result MCUHWC_GetBatteryLevel(u8* level);
Result MCUHWC_GetBatteryVoltage(u8* voltage);
typedef struct { u8 delay; u8 smoothing; u8 loopDelay; u8 blinkSpeed; u8 redPattern[32]; u8 greenPattern[32]; u8 bluePattern[32]; } InfoLedPattern;
typedef InfoLedPattern MCU_InfoLedPattern;
Result MCUHWC_SetInfoLedPattern(const InfoLedPattern* pattern);   // el telefono no tiene ese LED
Result MCUHWC_Set3dLedState(bool state);
Result MCUHWC_SetCameraLedState(bool state);
Result ptmuInit(void);
void ptmuExit(void);
Result PTMU_GetBatteryLevel(u8* out);
Result PTMU_GetBatteryChargeState(u8* out);
Result PTMU_GetAdapterState(bool* out);

// ----------------------------------------------------------------- red (no disponible en el port)
typedef struct { Handle servhandle; u32 httphandle; } httpcContext;
typedef enum { HTTPC_METHOD_GET = 0, HTTPC_METHOD_POST, HTTPC_METHOD_HEAD } HTTPC_RequestMethod;
typedef enum { HTTPC_KEEPALIVE_DISABLED = 0, HTTPC_KEEPALIVE_ENABLED = 1 } HTTPC_KeepAlive;
#define SSLCOPT_DisableVerify BIT(9)
#define HTTPC_RESULTCODE_DOWNLOADPENDING 0xd840a02b
#define HTTPC_RESULTCODE_NOTFOUND 0xd840a028
#define HTTPC_RESULTCODE_TIMEDOUT 0xd820a069
Result httpcInit(u32 sharedmem_size);
void httpcExit(void);
Result httpcOpenContext(httpcContext* context, HTTPC_RequestMethod method, const char* url, u32 use_defaultproxy);
Result httpcCloseContext(httpcContext* context);
Result httpcAddRequestHeaderField(httpcContext* context, const char* name, const char* value);
Result httpcSetSSLOpt(httpcContext* context, u32 options);
Result httpcSetKeepAlive(httpcContext* context, HTTPC_KeepAlive option);
Result httpcBeginRequest(httpcContext* context);
Result httpcGetResponseStatusCode(httpcContext* context, u32* out);
Result httpcGetResponseHeader(httpcContext* context, const char* name, char* value, u32 valuebuf_maxsize);
Result httpcGetDownloadSizeState(httpcContext* context, u32* downloadedsize, u32* contentsize);
Result httpcDownloadData(httpcContext* context, u8* buffer, u32 size, u32* downloadedsize);
Result socInit(u32* context_addr, u32 context_size);
Result socExit(void);
Result acInit(void);
void acExit(void);

// ----------------------------------------------------------------- audio (NDSP)
typedef enum { NDSP_OUTPUT_MONO = 0, NDSP_OUTPUT_STEREO = 1, NDSP_OUTPUT_SURROUND = 2 } ndspOutputMode;
enum {
	NDSP_ENCODING_PCM8 = 0, NDSP_ENCODING_PCM16, NDSP_ENCODING_ADPCM,
};
#define NDSP_CHANNELS(n)  ((u32)(n) & 3)
#define NDSP_ENCODING(n) (((u32)(n) & 3) << 2)
enum {
	NDSP_FORMAT_MONO_PCM8    = NDSP_CHANNELS(1) | NDSP_ENCODING(NDSP_ENCODING_PCM8),
	NDSP_FORMAT_MONO_PCM16   = NDSP_CHANNELS(1) | NDSP_ENCODING(NDSP_ENCODING_PCM16),
	NDSP_FORMAT_MONO_ADPCM   = NDSP_CHANNELS(1) | NDSP_ENCODING(NDSP_ENCODING_ADPCM),
	NDSP_FORMAT_STEREO_PCM8  = NDSP_CHANNELS(2) | NDSP_ENCODING(NDSP_ENCODING_PCM8),
	NDSP_FORMAT_STEREO_PCM16 = NDSP_CHANNELS(2) | NDSP_ENCODING(NDSP_ENCODING_PCM16),
	NDSP_FORMAT_PCM8  = NDSP_FORMAT_MONO_PCM8,
	NDSP_FORMAT_PCM16 = NDSP_FORMAT_MONO_PCM16,
	NDSP_FORMAT_ADPCM = NDSP_FORMAT_MONO_ADPCM,
	NDSP_FRONT_BYPASS = BIT(4),
	NDSP_3D_SURROUND_PREPROCESSED = BIT(6),
};
typedef enum { NDSP_INTERP_POLYPHASE = 0, NDSP_INTERP_LINEAR = 1, NDSP_INTERP_NONE = 2 } ndspInterpType;
enum { NDSP_WBUF_FREE = 0, NDSP_WBUF_QUEUED = 1, NDSP_WBUF_PLAYING = 2, NDSP_WBUF_DONE = 3 };
typedef struct { u16 index; s16 history0; s16 history1; } ndspAdpcmData;
typedef struct tag_ndspWaveBuf ndspWaveBuf;
struct tag_ndspWaveBuf {
	union { s8* data_pcm8; s16* data_pcm16; u8* data_adpcm; u32 data_vaddr_u32; const void* data_vaddr; };
	u32 nsamples;
	ndspAdpcmData* adpcm_data;
	u32 offset;
	bool looping;
	u8 status;
	u16 sequence_id;
	ndspWaveBuf* next;
};
typedef void (*ndspCallback)(void* data);

Result ndspInit(void);
void ndspExit(void);
void ndspSetOutputMode(ndspOutputMode mode);
void ndspSetMasterVol(float volume);
void ndspSetCallback(ndspCallback callback, void* data);
void ndspChnReset(int id);
void ndspChnInitParams(int id);
bool ndspChnIsPlaying(int id);
u32 ndspChnGetSamplePos(int id);
u16 ndspChnGetWaveBufSeq(int id);
bool ndspChnIsPaused(int id);
void ndspChnSetPaused(int id, bool paused);
void ndspChnSetFormat(int id, u16 format);
void ndspChnSetInterp(int id, ndspInterpType type);
void ndspChnSetRate(int id, float rate);
void ndspChnSetMix(int id, float mix[12]);
void ndspChnSetAdpcmCoefs(int id, u16 coefs[16]);
void ndspChnWaveBufClear(int id);
void ndspChnWaveBufAdd(int id, ndspWaveBuf* buf);
Result DSP_FlushDataCache(const void* address, u32 size);
Result DSP_InvalidateDataCache(const void* address, u32 size);

// ----------------------------------------------------------------- utilidades del port
// Ruta real de un archivo del juego: "romfs:/x" -> assets, "sdmc:/x" -> almacenamiento del usuario.
const char* port_real_path(const char* path, char* out, size_t outsz);
// Carpeta del usuario (mods, guardado). En Android: /sdcard/Android/data/<paquete>/files/
const char* port_user_dir(void);

#ifdef __cplusplus
}
#endif
