// =============================================================================
// Snake Engine Mobile - imitacion de citro3d sobre OpenGL ES 2.
// Las matematicas (C3D_Mtx, Mtx_*) son las de citro3d. El resto vive en port/src/gfx.cpp.
// =============================================================================
#pragma once
#include <3ds.h>
#include "c3d/types.h"
#include "c3d/maths.h"
#include "c3d/texture.h"

#define C3D_DEFAULT_CMDBUF_SIZE 0x40000

#ifdef __cplusplus
extern "C" {
#endif

enum { C3D_UNSIGNED_BYTE = 0, C3D_UNSIGNED_SHORT = 1 };
enum { C3D_FRAME_SYNCDRAW = BIT(0), C3D_FRAME_NONBLOCK = BIT(1) };
typedef enum { C3D_CLEAR_COLOR = BIT(0), C3D_CLEAR_DEPTH = BIT(1), C3D_CLEAR_ALL = C3D_CLEAR_COLOR | C3D_CLEAR_DEPTH } C3D_ClearBits;

typedef struct
{
	void* colorBuf;
	void* depthBuf;
	u16 width;
	u16 height;
	GPU_COLORBUF colorFmt;
	GPU_DEPTHBUF depthFmt;
	bool block32;
	u8 colorMask : 4;
	u8 depthMask : 4;
} C3D_FrameBuf;

typedef struct C3D_RenderTarget_tag C3D_RenderTarget;
struct C3D_RenderTarget_tag
{
	C3D_RenderTarget *next, *prev;
	C3D_FrameBuf frameBuf;
	bool used;
	bool ownsColor, ownsDepth;
	bool linked;
	gfxScreen_t screen;
	gfx3dSide_t side;
	u32 transferFlags;
	// --- del port ---
	unsigned int glFbo, glColor, glDepth;
	C3D_Tex* tex;          // si se dibuja en una textura (C3D_RenderTargetCreateFromTex)
	int logicalW, logicalH;  // tamano "de pantalla" (400x240, 320x240) o de la textura
};

bool C3D_Init(size_t cmdBufSize);
void C3D_Fini(void);
float C3D_GetCmdBufUsage(void);
void C3D_FlushAsync(void);
static inline void C3D_Flush(void) { C3D_FlushAsync(); }

bool C3D_FrameBegin(u8 flags);
bool C3D_FrameDrawOn(C3D_RenderTarget* target);
void C3D_FrameSplit(u8 flags);
void C3D_FrameEnd(u8 flags);
void C3D_FrameEndHook(void (*hook)(void*), void* param);
float C3D_FrameRate(float fps);
u32 C3D_FrameCounter(int id);
float C3D_GetDrawingTime(void);
float C3D_GetProcessingTime(void);

#if defined(__GNUC__) && !defined(__cplusplus)
typedef union __attribute__((__transparent_union__)) { int __i; GPU_DEPTHBUF __e; } C3D_DEPTHTYPE;
#else
}
union C3D_DEPTHTYPE
{
	int __i;
	GPU_DEPTHBUF __e;
	C3D_DEPTHTYPE(GPU_DEPTHBUF e) : __e(e) {}
	C3D_DEPTHTYPE(int i) : __i(-1) { (void)i; }
};
extern "C" {
#endif
#define C3D_DEPTHTYPE_OK(_x)  ((_x).__i >= 0)
#define C3D_DEPTHTYPE_VAL(_x) ((_x).__e)

C3D_RenderTarget* C3D_RenderTargetCreate(int width, int height, GPU_COLORBUF colorFmt, C3D_DEPTHTYPE depthFmt);
C3D_RenderTarget* C3D_RenderTargetCreateFromTex(C3D_Tex* tex, GPU_TEXFACE face, int level, C3D_DEPTHTYPE depthFmt);
void C3D_RenderTargetDelete(C3D_RenderTarget* target);
void C3D_RenderTargetSetOutput(C3D_RenderTarget* target, gfxScreen_t screen, gfx3dSide_t side, u32 transferFlags);
void C3D_RenderTargetClear(C3D_RenderTarget* target, C3D_ClearBits clearBits, u32 clearColor, u32 clearDepth);
void C3D_SyncDisplayTransfer(u32* inadr, u32 indim, u32* outadr, u32 outdim, u32 flags);

void C3D_CullFace(GPU_CULLMODE mode);
void C3D_StencilTest(bool enable, GPU_TESTFUNC function, int ref, int inputMask, int writeMask);
void C3D_StencilOp(GPU_STENCILOP sfail, GPU_STENCILOP dfail, GPU_STENCILOP pass);
void C3D_BlendingColor(u32 color);
void C3D_EarlyDepthTest(bool enable, GPU_EARLYDEPTHFUNC function, u32 ref);
void C3D_DepthMap(bool bIsZBuffer, float zScale, float zOffset);
void C3D_DepthTest(bool enable, GPU_TESTFUNC function, GPU_WRITEMASK writemask);
void C3D_AlphaTest(bool enable, GPU_TESTFUNC function, int ref);
void C3D_AlphaBlend(GPU_BLENDEQUATION colorEq, GPU_BLENDEQUATION alphaEq, GPU_BLENDFACTOR srcClr, GPU_BLENDFACTOR dstClr, GPU_BLENDFACTOR srcAlpha, GPU_BLENDFACTOR dstAlpha);
void C3D_ColorLogicOp(GPU_LOGICOP op);
void C3D_FragOpMode(GPU_FRAGOPMODE mode);
void C3D_FragOpShadow(float scale, float bias);
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h);
void C3D_SetScissor(GPU_SCISSORMODE mode, u32 left, u32 top, u32 right, u32 bottom);

#ifdef __cplusplus
}
#endif

#include <tex3ds.h>
