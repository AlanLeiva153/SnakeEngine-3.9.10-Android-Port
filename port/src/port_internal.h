// Piezas internas del port compartidas entre archivos.
#pragma once
#include <3ds.h>
#include <citro3d.h>

#ifdef __cplusplus
#include <string>
#include <vector>
bool Port_ReadFile(const char* path, std::vector<u8>& out);   // romfs:/, sdmc:/ o ruta normal
bool Port_IsAssetPath(const char* path);
extern "C" {
#endif

// ---- registro y mensajes
void Port_Log(const char* fmt, ...);

// ---- texturas
// Posicion (en pixeles) dentro de una textura de la 3DS en mosaicos 8x8 (orden Morton).
static inline u32 PortTex_TiledOffset(u32 x, u32 y, u32 width)
{
	u32 i = (x & 7) | ((y & 7) << 8);
	i = (i ^ (i << 2)) & 0x1313;
	i = (i ^ (i << 1)) & 0x1515;
	u32 local = (i & 0xFF) | (((i >> 8) & 0xFF) << 1);
	return (((y >> 3) * (width >> 3) + (x >> 3)) << 6) + local;
}
void PortTex_Register(C3D_Tex* tex, bool renderTarget);
void PortTex_MarkDirtyRange(const void* addr, u32 size);
void PortTex_Unregister(C3D_Tex* tex);
// Crea una textura de GL a partir de pixeles RGBA normales (fila 0 = arriba). Usado por las hojas de sprites PNG.
bool PortTex_InitFromRGBA(C3D_Tex* tex, const u8* rgba, int w, int h, int potW, int potH);

// ---- fuente del sistema (embebida)
const u8* Port_SystemFontData(void);
size_t Port_SystemFontSize(void);

// ---- ciclo de vida (SDL)
bool Port_InitWindow(void);
void Port_PumpEvents(void);   // eventos de SDL -> controles, pausa, salir
bool Port_ShouldQuit(void);
void Port_PresentFrame(void); // dibuja las dos pantallas en la ventana + controles tactiles
void Port_AudioInit(void);
void Port_AudioShutdown(void);
void Port_AudioPause(bool paused);
void Port_RunAptHooks(APT_HookType type);

// ---- controles tactiles (input.cpp) <-> dibujo (gfx.cpp)
typedef struct { float x, y, w, h; } PortRect;
extern PortRect g_portTopRect, g_portBottomRect;   // donde quedan las pantallas en la ventana (pixeles)
extern int g_portWinW, g_portWinH;
void PortInput_DrawOverlay(void);                    // lo llama gfx al presentar

#ifdef __cplusplus
}
#endif
