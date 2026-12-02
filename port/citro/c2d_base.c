// citro2d base.c adaptado a Snake Engine Mobile (OpenGL ES). Las funciones de dibujo son las originales.
#include "c2d_internal.h"
#include <math.h>
#include <stdlib.h>

C2Di_Context __C2Di_Context;
// estado "aplicado" (el que usa el lote pendiente de dibujar)
static u32 s_appliedMode;
static C3D_Tex* s_appliedTex;
static C3D_Mtx s_appliedMdlv;
static u32 s_appliedW = 400, s_appliedH = 240, s_appliedFade;

static inline bool C2Di_CheckBufSpace(C2Di_Context* ctx, unsigned idx, unsigned vtx)
{
	size_t free_idx = ctx->idxBufSize - ctx->idxBufPos;
	size_t free_vtx = ctx->vtxBufSize - ctx->vtxBufPos;
	if (free_idx >= idx && free_vtx >= vtx)
		return true;
	// lleno: se dibuja lo pendiente y se vuelve a empezar (en la 3DS esos sprites no salian)
	C2Di_FlushVtxBuf();
	ctx->vtxBufPos = 0;
	ctx->idxBufPos = 0;
	ctx->idxBufLastPos = 0;
	return true;
}

static void C2Di_FrameEndHook(void* unused)
{
	C2Di_Context* ctx = C2Di_GetContext();
	C2Di_FlushVtxBuf();
	ctx->vtxBufPos = 0;
	ctx->idxBufPos = 0;
	ctx->idxBufLastPos = 0;
}

bool C2D_Init(size_t maxObjects)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (ctx->flags & C2DiF_Active)
		return false;
	if (maxObjects < 4096) maxObjects = 4096;
	if (maxObjects > 16000) maxObjects = 16000;   // indices de 16 bits   // el telefono tiene memoria de sobra

	ctx->vtxBufSize = 4*maxObjects;
	ctx->vtxBuf = (C2Di_Vertex*)malloc(ctx->vtxBufSize*sizeof(C2Di_Vertex));
	if (!ctx->vtxBuf)
		return false;

	ctx->idxBufSize = 6*maxObjects;
	ctx->idxBuf = (u16*)malloc(ctx->idxBufSize*sizeof(u16));
	if (!ctx->idxBuf)
	{
		free(ctx->vtxBuf);
		return false;
	}

	ctx->flags = C2DiF_Active | (C2DiF_Mode_ImageSolid << (C2DiF_TintMode_Shift-C2DiF_Mode_Shift));
	ctx->vtxBufPos = 0;
	ctx->idxBufPos = 0;
	ctx->idxBufLastPos = 0;
	Mtx_Identity(&ctx->projMtx);
	Mtx_Identity(&ctx->mdlvMtx);
	Mtx_Identity(&s_appliedMdlv);
	ctx->fadeClr = 0;
	ctx->sceneW = 400;
	ctx->sceneH = 240;

	PortGfx_SetFrameEndHook(C2Di_FrameEndHook, NULL);
	return true;
}

void C2Di_EnsureSpace(unsigned idx, unsigned vtx)
{
	C2Di_CheckBufSpace(C2Di_GetContext(), idx, vtx);
}

void C2D_Fini(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	ctx->flags = 0;
	PortGfx_SetFrameEndHook(NULL, NULL);
	free(ctx->idxBuf);
	free(ctx->vtxBuf);
}

void C2D_Prepare(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	ctx->flags  = (ctx->flags &~ (C2DiF_Mode_Mask|C2DiF_ProcTex_Mask)) | C2DiF_DirtyAny;
	ctx->curTex = NULL;

	// Configure depth test to overwrite pixels with the same depth (needed to draw overlapping sprites)
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);

	// Don't cull anything
	C3D_CullFace(GPU_CULL_NONE);
}

void C2D_Flush(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	C2Di_FlushVtxBuf();
}

void C2D_SceneSize(u32 width, u32 height, bool tilt)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	if (tilt)
	{
		u32 temp = width;
		width = height;
		height = temp;
	}

	ctx->flags |= C2DiF_DirtyProj;
	ctx->sceneW = width;
	ctx->sceneH = height;

	// (en el port la proyeccion la arma gfx.cpp con sceneW/sceneH)
	Mtx_Ortho(&ctx->projMtx, 0.0f, width, height, 0.0f, 1.0f, -1.0f, true);
}

void C2D_ViewReset(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	Mtx_Identity(&ctx->mdlvMtx);
	ctx->flags |= C2DiF_DirtyMdlv;
}

void C2D_ViewSave(C3D_Mtx* matrix)
{
	C2Di_Context* ctx = C2Di_GetContext();
	Mtx_Copy(matrix, &ctx->mdlvMtx);
}

void C2D_ViewRestore(const C3D_Mtx* matrix)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	Mtx_Copy(&ctx->mdlvMtx, matrix);
	ctx->flags |= C2DiF_DirtyMdlv;
}

void C2D_ViewTranslate(float x, float y)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	Mtx_Translate(&ctx->mdlvMtx, x, y, 0.0f, true);
	ctx->flags |= C2DiF_DirtyMdlv;
}

void C2D_ViewRotate(float radians)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	Mtx_RotateZ(&ctx->mdlvMtx, radians, true);
	ctx->flags |= C2DiF_DirtyMdlv;
}

void C2D_ViewShear(float x, float y)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	C3D_Mtx mult;
	Mtx_Identity(&mult);
	mult.r[0].y = x;
	mult.r[1].x = y;
	Mtx_Multiply(&ctx->mdlvMtx, &ctx->mdlvMtx, &mult);
	ctx->flags |= C2DiF_DirtyMdlv;
}

void C2D_ViewScale(float x, float y)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return;

	Mtx_Scale(&ctx->mdlvMtx, x, y, 1.0f);
	ctx->flags |= C2DiF_DirtyMdlv;
}

C3D_RenderTarget* C2D_CreateScreenTarget(gfxScreen_t screen, gfx3dSide_t side)
{
	int height;
	switch (screen)
	{
		default:
		case GFX_BOTTOM:
			height = GSP_SCREEN_HEIGHT_BOTTOM;
			break;
		case GFX_TOP:
			height = !gfxIsWide() ? GSP_SCREEN_HEIGHT_TOP : GSP_SCREEN_HEIGHT_TOP_2X;
			break;
	}
	C3D_RenderTarget* target = C3D_RenderTargetCreate(GSP_SCREEN_WIDTH, height, GPU_RB_RGBA8, GPU_RB_DEPTH16);
	if (target)
		C3D_RenderTargetSetOutput(target, screen, side,
			GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
			GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
			GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
	return target;
}

void C2D_TargetClear(C3D_RenderTarget* target, u32 color)
{
	C2Di_FlushVtxBuf();
	C3D_FrameSplit(0);
	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, __builtin_bswap32(color), 0);
}

bool C2D_Fade(u32 color)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;

	ctx->flags |= C2DiF_DirtyFade;
	ctx->fadeClr = color;
	return true;
}

bool C2D_SetTintMode(C2D_TintMode mode)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;

	u32 new_mode;
	switch (mode)
	{
		default:
		case C2D_TintSolid:
			new_mode = C2DiF_Mode_ImageSolid;
			break;
		case C2D_TintMult:
			new_mode = C2DiF_Mode_ImageMult;
			break;
		case C2D_TintLuma:
			new_mode = C2DiF_Mode_ImageLuma;
			break;
		case C2D_TintAdd:
			new_mode = C2DiF_Mode_ImageAdd;
			break;
		case C2D_TintSub:
			new_mode = C2DiF_Mode_ImageSub;
			break;
		case C2D_TintOneMinusAdd:
			new_mode = C2DiF_Mode_ImageOMAdd;
			break;
		case C2D_TintOneMinusSub:
			new_mode = C2DiF_Mode_ImageOMSub;
			break;
	}

	ctx->flags = (ctx->flags &~ C2DiF_TintMode_Mask) | (new_mode << (C2DiF_TintMode_Shift - C2DiF_Mode_Shift));
	return true;
}

static inline void C2Di_RotatePoint(float* point, float rsin, float rcos)
{
	float x = point[0] * rcos - point[1] * rsin;
	float y = point[1] * rcos + point[0] * rsin;
	point[0] = x;
	point[1] = y;
}

static inline void C2Di_SwapUV(float* a, float* b)
{
	float temp[2] = { a[0], a[1] };
	a[0] = b[0];
	a[1] = b[1];
	b[0] = temp[0];
	b[1] = temp[1];
}

void C2Di_CalcQuad(C2Di_Quad* quad, const C2D_DrawParams* params)
{
	const float w = fabs(params->pos.w);
	const float h = fabs(params->pos.h);

	quad->topLeft[0]  = -params->center.x;
	quad->topLeft[1]  = -params->center.y;
	quad->topRight[0] = -params->center.x+w;
	quad->topRight[1] = -params->center.y;
	quad->botLeft[0]  = -params->center.x;
	quad->botLeft[1]  = -params->center.y+h;
	quad->botRight[0] = -params->center.x+w;
	quad->botRight[1] = -params->center.y+h;

	if (params->angle != 0.0f)
	{
		float rsin = sinf(params->angle);
		float rcos = cosf(params->angle);
		C2Di_RotatePoint(quad->topLeft,  rsin, rcos);
		C2Di_RotatePoint(quad->topRight, rsin, rcos);
		C2Di_RotatePoint(quad->botLeft,  rsin, rcos);
		C2Di_RotatePoint(quad->botRight, rsin, rcos);
	}

	quad->topLeft[0]  += params->pos.x;
	quad->topLeft[1]  += params->pos.y;
	quad->topRight[0] += params->pos.x;
	quad->topRight[1] += params->pos.y;
	quad->botLeft[0]  += params->pos.x;
	quad->botLeft[1]  += params->pos.y;
	quad->botRight[0] += params->pos.x;
	quad->botRight[1] += params->pos.y;
}

bool C2D_DrawImage(C2D_Image img, const C2D_DrawParams* params, const C2D_ImageTint* tint)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;
	if (!C2Di_CheckBufSpace(ctx, 6, 4))
		return false;

	C2Di_SetMode((ctx->flags & C2DiF_TintMode_Mask) >> (C2DiF_TintMode_Shift - C2DiF_Mode_Shift));
	C2Di_SetTex(img.tex);
	C2Di_Update();

	// Calculate positions
	C2Di_Quad quad;
	C2Di_CalcQuad(&quad, params);

	// Calculate texcoords
	float tcTopLeft[2], tcTopRight[2], tcBotLeft[2], tcBotRight[2];
	Tex3DS_SubTextureTopLeft    (img.subtex, &tcTopLeft[0],  &tcTopLeft[1]);
	Tex3DS_SubTextureTopRight   (img.subtex, &tcTopRight[0], &tcTopRight[1]);
	Tex3DS_SubTextureBottomLeft (img.subtex, &tcBotLeft[0],  &tcBotLeft[1]);
	Tex3DS_SubTextureBottomRight(img.subtex, &tcBotRight[0], &tcBotRight[1]);

	// Perform flip if needed
	if (params->pos.w < 0)
	{
		C2Di_SwapUV(tcTopLeft, tcTopRight);
		C2Di_SwapUV(tcBotLeft, tcBotRight);
	}
	if (params->pos.h < 0)
	{
		C2Di_SwapUV(tcTopLeft, tcBotLeft);
		C2Di_SwapUV(tcTopRight, tcBotRight);
	}

	// Calculate colors
	static const C2D_Tint s_defaultTint = { 0xFF<<24, 0.0f };
	const C2D_Tint* tintTopLeft  = tint ? &tint->corners[C2D_TopLeft]  : &s_defaultTint;
	const C2D_Tint* tintTopRight = tint ? &tint->corners[C2D_TopRight] : &s_defaultTint;
	const C2D_Tint* tintBotLeft  = tint ? &tint->corners[C2D_BotLeft]  : &s_defaultTint;
	const C2D_Tint* tintBotRight = tint ? &tint->corners[C2D_BotRight] : &s_defaultTint;

	C2Di_AppendQuad();
	C2Di_AppendVtx(quad.topLeft[0],  quad.topLeft[1],  params->depth, tcTopLeft[0],  tcTopLeft[1],  0, tintTopLeft->blend,  tintTopLeft->color);
	C2Di_AppendVtx(quad.topRight[0], quad.topRight[1], params->depth, tcTopRight[0], tcTopRight[1], 0, tintTopRight->blend, tintTopRight->color);
	C2Di_AppendVtx(quad.botLeft[0],  quad.botLeft[1],  params->depth, tcBotLeft[0],  tcBotLeft[1],  0, tintBotLeft->blend,  tintBotLeft->color);
	C2Di_AppendVtx(quad.botRight[0], quad.botRight[1], params->depth, tcBotRight[0], tcBotRight[1], 0, tintBotRight->blend, tintBotRight->color);
	return true;
}

bool C2D_DrawTriangle(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float x2, float y2, u32 clr2, float depth)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;
	if (!C2Di_CheckBufSpace(ctx, 3, 3))
		return false;

	C2Di_SetMode(C2DiF_Mode_Solid);
	C2Di_Update();

	C2Di_AppendTri();
	C2Di_AppendVtx(x0, y0, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr0);
	C2Di_AppendVtx(x1, y1, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr1);
	C2Di_AppendVtx(x2, y2, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr2);
	return true;
}

bool C2D_DrawLine(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float thickness, float depth)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;
	if (!C2Di_CheckBufSpace(ctx, 6, 4))
		return false;

	float dx = x1-x0, dy = y1-y0, len = sqrtf(dx*dx+dy*dy), th = thickness/2;
	float ux = (-dy/len)*th, uy = (dx/len)*th;
	float px0 = x0-ux, py0 = y0-uy, px1 = x0+ux, py1 = y0+uy, px2 = x1+ux, py2 = y1+uy, px3 = x1-ux, py3 = y1-uy;

	C2Di_SetMode(C2DiF_Mode_Solid);
	C2Di_Update();

	C2Di_AppendQuad();
	C2Di_AppendVtx(px0, py0, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr0);
	C2Di_AppendVtx(px3, py3, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr1);
	C2Di_AppendVtx(px1, py1, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr0);
	C2Di_AppendVtx(px2, py2, depth, 0.0f, 0.0f, 0.0f, 0.0f, clr1);
	return true;
}

bool C2D_DrawRectangle(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;
	if (!C2Di_CheckBufSpace(ctx, 6, 4))
		return false;

	C2Di_SetMode(C2DiF_Mode_Solid);
	C2Di_Update();

	C2Di_AppendQuad();
	C2Di_AppendVtx(x,   y,   z, 0.0f, 0.0f, 0.0f, 0.0f, clr0);
	C2Di_AppendVtx(x+w, y,   z, 0.0f, 0.0f, 0.0f, 0.0f, clr1);
	C2Di_AppendVtx(x,   y+h, z, 0.0f, 0.0f, 0.0f, 0.0f, clr2);
	C2Di_AppendVtx(x+w, y+h, z, 0.0f, 0.0f, 0.0f, 0.0f, clr3);
	return true;
}

bool C2D_DrawEllipse(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3)
{
	C2Di_Context* ctx = C2Di_GetContext();
	if (!(ctx->flags & C2DiF_Active))
		return false;
	if (!C2Di_CheckBufSpace(ctx, 6, 4))
		return false;

	C2Di_SetMode(C2DiF_Mode_Circle);
	C2Di_Update();

	C2Di_AppendQuad();
	C2Di_AppendVtx(x,   y,   z, 0.0f, 0.0f, -1.0f, -1.0f, clr0);
	C2Di_AppendVtx(x+w, y,   z, 0.0f, 0.0f,  1.0f, -1.0f, clr1);
	C2Di_AppendVtx(x,   y+h, z, 0.0f, 0.0f, -1.0f,  1.0f, clr2);
	C2Di_AppendVtx(x+w, y+h, z, 0.0f, 0.0f,  1.0f,  1.0f, clr3);
	return true;
}

void C2Di_AppendTri(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	u16* idx = &ctx->idxBuf[ctx->idxBufPos];
	ctx->idxBufPos += 3;

	*idx++ = ctx->vtxBufPos+0;
	*idx++ = ctx->vtxBufPos+1;
	*idx++ = ctx->vtxBufPos+2;
}

void C2Di_AppendQuad(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	u16* idx = &ctx->idxBuf[ctx->idxBufPos];
	ctx->idxBufPos += 6;

	*idx++ = ctx->vtxBufPos+0;
	*idx++ = ctx->vtxBufPos+2;
	*idx++ = ctx->vtxBufPos+1;
	*idx++ = ctx->vtxBufPos+1;
	*idx++ = ctx->vtxBufPos+2;
	*idx++ = ctx->vtxBufPos+3;
}

void C2Di_AppendVtx(float x, float y, float z, float u, float v, float ptx, float pty, u32 color)
{
	C2Di_Context* ctx = C2Di_GetContext();
	C2Di_Vertex* vtx = &ctx->vtxBuf[ctx->vtxBufPos++];
	vtx->pos[0]      = x;
	vtx->pos[1]      = y;
	vtx->pos[2]      = z;
	vtx->texcoord[0] = u;
	vtx->texcoord[1] = v;
	vtx->ptcoord[0]  = ptx;
	vtx->ptcoord[1]  = pty;
	vtx->color       = color;
}

void C2Di_FlushVtxBuf(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	size_t len = ctx->idxBufPos - ctx->idxBufLastPos;
	if (!len) return;
	PortGfx_Draw2D(ctx->vtxBuf, ctx->vtxBufPos, &ctx->idxBuf[ctx->idxBufLastPos], len, s_appliedMode,
	               s_appliedTex, &s_appliedMdlv, s_appliedW, s_appliedH, s_appliedFade);
	ctx->idxBufLastPos = ctx->idxBufPos;
}

void C2Di_Update(void)
{
	C2Di_Context* ctx = C2Di_GetContext();
	u32 flags = ctx->flags & C2DiF_DirtyAny;
	if (!flags) return;

	C2Di_FlushVtxBuf();

	if (flags & C2DiF_DirtyProj) { s_appliedW = ctx->sceneW; s_appliedH = ctx->sceneH; }
	if (flags & C2DiF_DirtyMdlv) Mtx_Copy(&s_appliedMdlv, &ctx->mdlvMtx);
	if (flags & C2DiF_DirtyTex)  s_appliedTex = ctx->curTex;
	if (flags & C2DiF_DirtyFade) s_appliedFade = ctx->fadeClr;
	if (flags & C2DiF_DirtyMode) s_appliedMode = ctx->flags & C2DiF_Mode_Mask;

	ctx->flags &= ~C2DiF_DirtyAny;
}
