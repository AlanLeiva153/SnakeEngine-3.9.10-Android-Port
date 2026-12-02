// =============================================================================
// Fuentes de citro2d para Snake Engine Mobile.
// En la 3DS las fuentes son .bcfnt hechas con "mkbcfnt -s 24" desde .ttf/.otf. Aqui se hace lo
// mismo al cargar: FreeType a 24 pt / 96 dpi y el mismo acomodo de glifos que mkbcfnt (tex3ds),
// asi que los tamanos y posiciones del texto quedan iguales que en la consola.
// =============================================================================
#include "c2d_internal.h"
#include "../src/port_internal.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <climits>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" {
CFNT_s* g_sharedFont = nullptr;
}

namespace {

const int SHEET_W = 1024, SHEET_H = 1024;

struct GlyphBmp {
	FT_ULong code;
	s8 left;
	u8 glyphWidth, charWidth;
	int top;               // bitmap_top
	int w, h;
	std::vector<u8> pix;   // alfa 8 bits
};

// Toda la memoria de una fuente construida (CFNT_s + tablas + hojas).
struct BuiltFont {
	CFNT_s cfnt;
	TGLP_s tglp;
	std::vector<u8> sheets;    // nSheets * (1024*1024) en formato A8 de la 3DS (en mosaico)
	std::vector<u8> cwdhMem;
	std::vector<u8> cmapMem;
};

FT_Library ftLib() {
	static FT_Library lib = nullptr;
	if (!lib) FT_Init_FreeType(&lib);
	return lib;
}

BuiltFont* buildFont(const std::vector<u8>& file, int ptSize) {
	FT_Face face = nullptr;
	if (FT_New_Memory_Face(ftLib(), file.data(), (FT_Long)file.size(), 0, &face)) return nullptr;
	if (FT_Select_Charmap(face, FT_ENCODING_UNICODE) || FT_Set_Char_Size(face, ptSize * 64, 0, 96, 0)) {
		FT_Done_Face(face);
		return nullptr;
	}
	// --- como BCFNT::addFont (tex3ds/source/bcfnt.cpp) ---
	u8 lineFeed = (u8)(face->size->metrics.height >> 6);
	u8 height = (u8)((face->bbox.yMax - face->bbox.yMin) >> 6);
	u8 width = (u8)((face->bbox.xMax - face->bbox.xMin) >> 6);
	int maxWidth = (u8)(face->size->metrics.max_advance >> 6);
	int ascent = (u8)(face->size->metrics.ascender >> 6);
	int descent = std::min(INT_MAX, (int)(face->size->metrics.descender) >> 6);

	std::map<FT_ULong, GlyphBmp> glyphs;
	FT_UInt idx;
	FT_ULong code = FT_Get_First_Char(face, &idx);
	while (idx != 0) {
		if (code < 0xFFFF && !glyphs.count(code) && FT_Load_Glyph(face, idx, FT_LOAD_RENDER) == 0) {
			FT_GlyphSlot g = face->glyph;
			GlyphBmp gb;
			gb.code = code;
			gb.left = (s8)(g->metrics.horiBearingX >> 6);
			gb.glyphWidth = (u8)(g->metrics.width >> 6);
			gb.charWidth = (u8)(g->metrics.horiAdvance >> 6);
			gb.top = g->bitmap_top;
			gb.w = (int)g->bitmap.width;
			gb.h = (int)g->bitmap.rows;
			if (gb.w > 0 && gb.h > 0) {
				gb.pix.resize((size_t)gb.w * gb.h);
				for (int y = 0; y < gb.h; y++)
					memcpy(&gb.pix[(size_t)y * gb.w], g->bitmap.buffer + (ptrdiff_t)y * g->bitmap.pitch, gb.w);
			}
			ascent = std::max(ascent, gb.top);
			descent = std::min(descent, gb.top - gb.h);
			maxWidth = std::max<int>(maxWidth, (u8)gb.w);
			glyphs.emplace(code, std::move(gb));
		}
		code = FT_Get_Next_Char(face, code, &idx);
	}
	FT_Done_Face(face);
	if (glyphs.empty()) return nullptr;

	ascent = (u8)ascent;
	int cellWidth = (u8)(maxWidth + 1);
	int cellHeight = (u8)std::max(0, ascent - descent);
	int glyphW = cellWidth + 1, glyphH = cellHeight + 1;
	int perRow = SHEET_W / glyphW, perCol = SHEET_H / glyphH;
	int perSheet = std::max(1, perRow * perCol);
	int n = (int)glyphs.size();
	int nSheets = (n + perSheet - 1) / perSheet;

	BuiltFont* bf = new BuiltFont();
	memset(&bf->cfnt, 0, sizeof(bf->cfnt));
	memset(&bf->tglp, 0, sizeof(bf->tglp));
	bf->sheets.assign((size_t)nSheets * SHEET_W * SHEET_H, 0);

	// hojas: glifo i en (x*glyphW+1, y*glyphH+1 + ascent - top)
	int i = 0;
	u16 alt = 0;
	bool haveAlt = false;
	for (auto& kv : glyphs) {
		GlyphBmp& g = kv.second;
		int sheet = i / perSheet, inSheet = i % perSheet;
		int gx = (inSheet % perRow) * glyphW + 1;
		int gy = (inSheet / perRow) * glyphH + 1 + ascent - g.top;
		u8* dst = &bf->sheets[(size_t)sheet * SHEET_W * SHEET_H];
		for (int y = 0; y < g.h; y++) {
			int py = gy + y;
			if (py < 0 || py >= SHEET_H) continue;
			for (int x = 0; x < g.w; x++) {
				int px = gx + x;
				if (px < 0 || px >= SHEET_W) continue;
				u8 a = g.pix[(size_t)y * g.w + x];
				if (a) dst[PortTex_TiledOffset(px, py, SHEET_W)] = a;
			}
		}
		i++;
	}
	// caracter de reemplazo: U+FFFD, luego '?', luego ' '
	{
		const FT_ULong prefs[] = {0xFFFD, '?', ' '};
		for (FT_ULong p : prefs) {
			auto it = glyphs.find(p);
			if (it != glyphs.end()) { alt = (u16)std::distance(glyphs.begin(), it); haveAlt = true; break; }
		}
		if (!haveAlt) alt = 0;
	}

	// CWDH: un bloque con todos los glifos
	bf->cwdhMem.assign(sizeof(CWDH_s) + sizeof(charWidthInfo_s) * n, 0);
	CWDH_s* cwdh = (CWDH_s*)bf->cwdhMem.data();
	cwdh->startIndex = 0;
	cwdh->endIndex = (u16)(n - 1);
	cwdh->next = nullptr;
	i = 0;
	FT_ULong firstCode = glyphs.begin()->first, lastCode = glyphs.rbegin()->first;
	for (auto& kv : glyphs) {
		cwdh->widths[i].left = kv.second.left;
		cwdh->widths[i].glyphWidth = kv.second.glyphWidth;
		cwdh->widths[i].charWidth = kv.second.charWidth;
		i++;
	}
	// CMAP: una tabla directa codigo -> indice (0xFFFF = no existe)
	size_t span = (size_t)(lastCode - firstCode + 1);
	bf->cmapMem.assign(sizeof(CMAP_s) + sizeof(u16) * (span + 1), 0);
	CMAP_s* cmap = (CMAP_s*)bf->cmapMem.data();
	cmap->codeBegin = (u16)firstCode;
	cmap->codeEnd = (u16)lastCode;
	cmap->mappingMethod = CMAP_TYPE_TABLE;
	cmap->next = nullptr;
	for (size_t k = 0; k < span; k++) cmap->indexTable[k] = 0xFFFF;
	i = 0;
	for (auto& kv : glyphs) cmap->indexTable[kv.first - firstCode] = (u16)i++;

	TGLP_s& t = bf->tglp;
	t.cellWidth = (u8)cellWidth;
	t.cellHeight = (u8)cellHeight;
	t.baselinePos = (u8)ascent;
	t.maxCharWidth = (u8)maxWidth;
	t.sheetSize = SHEET_W * SHEET_H;
	t.nSheets = (u16)nSheets;
	t.sheetFmt = GPU_A8;
	t.nRows = (u16)perRow;
	t.nLines = (u16)perCol;
	t.sheetWidth = SHEET_W;
	t.sheetHeight = SHEET_H;
	t.sheetData = bf->sheets.data();

	FINF_s& f = bf->cfnt.finf;
	f.signature = 0x464E4946; // FINF
	f.fontType = 1;
	f.lineFeed = lineFeed;
	f.alterCharIndex = alt;
	f.defaultWidth.left = 0;
	f.defaultWidth.glyphWidth = (u8)(cellWidth);
	f.defaultWidth.charWidth = (u8)(cellWidth);
	f.encoding = 1;
	f.tglp = &bf->tglp;
	f.cwdh = cwdh;
	f.cmap = cmap;
	f.height = height;
	f.width = width;
	f.ascent = (u8)ascent;
	bf->cfnt.signature = 0x544E4643; // CFNT
	bf->cfnt.endianness = 0xFEFF;
	return bf;
}

std::map<CFNT_s*, BuiltFont*> g_built;

C2D_Font makeC2DFont(BuiltFont* bf) {
	C2D_Font font = (C2D_Font)malloc(sizeof(struct C2D_Font_s));
	font->cfnt = &bf->cfnt;
	TGLP_s* gi = bf->cfnt.finf.tglp;
	font->textScale = 30.0f / gi->cellHeight;
	font->glyphSheets = (C3D_Tex*)calloc(gi->nSheets, sizeof(C3D_Tex));
	for (int i = 0; i < gi->nSheets; i++) {
		C3D_Tex* tex = &font->glyphSheets[i];
		tex->data = &gi->sheetData[gi->sheetSize * i];
		tex->fmt = (GPU_TEXCOLOR)gi->sheetFmt;
		tex->size = gi->sheetSize;
		tex->width = gi->sheetWidth;
		tex->height = gi->sheetHeight;
		tex->param = GPU_TEXTURE_MAG_FILTER(GPU_LINEAR) | GPU_TEXTURE_MIN_FILTER(GPU_LINEAR) |
		             GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_BORDER) | GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_BORDER);
		PortTex_Register(tex, false);
	}
	g_built[&bf->cfnt] = bf;
	return font;
}

// Busca la fuente: el .bcfnt pedido se cambia por .ttf / .otf con el mismo nombre.
bool readFontFile(const char* path, std::vector<u8>& out) {
	std::string p = path ? path : "";
	std::string base = p;
	size_t dot = base.find_last_of('.');
	size_t slash = base.find_last_of('/');
	if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) base = base.substr(0, dot);
	const char* exts[] = {".ttf", ".otf", ".TTF", ".OTF"};
	for (const char* e : exts)
		if (Port_ReadFile((base + e).c_str(), out)) return true;
	return Port_ReadFile(p.c_str(), out) && p.find(".bcfnt") == std::string::npos;
}

} // namespace

extern "C" {

Result fontEnsureMapped(void) {
	if (g_sharedFont) return 0;
	// fuente "del sistema": la que trae el port (en lugar de la de Nintendo)
	std::vector<u8> data(Port_SystemFontData(), Port_SystemFontData() + Port_SystemFontSize());
	BuiltFont* bf = buildFont(data, 24);
	if (!bf) return -1;
	g_built[&bf->cfnt] = bf;
	g_sharedFont = &bf->cfnt;   // (text.c crea los C3D_Tex de sus hojas; gfx.cpp los registra al usarlos)
	return 0;
}

void fontFixPointers(CFNT_s* font) { (void)font; }

C2D_Font C2D_FontLoad(const char* filename) {
	std::vector<u8> data;
	if (!readFontFile(filename, data)) {
		Port_Log("Fuente no encontrada: %s (se busco .ttf/.otf con ese nombre)", filename ? filename : "(null)");
		return nullptr;
	}
	BuiltFont* bf = buildFont(data, 24);   // (la cara de FreeType se cierra dentro: ya no hace falta el archivo)
	if (!bf) {
		Port_Log("No se pudo leer la fuente: %s", filename);
		return nullptr;
	}
	Port_Log("Fuente %s: %d hojas, celda %dx%d", filename, bf->tglp.nSheets, bf->tglp.cellWidth, bf->tglp.cellHeight);
	return makeC2DFont(bf);
}

C2D_Font C2D_FontLoadFromMem(const void* data, size_t size) {
	std::vector<u8> v((const u8*)data, (const u8*)data + size);
	BuiltFont* bf = buildFont(v, 24);
	return bf ? makeC2DFont(bf) : nullptr;
}

C2D_Font C2D_FontLoadFromFD(int fd) { (void)fd; return nullptr; }
C2D_Font C2D_FontLoadFromHandle(FILE* handle) {
	std::vector<u8> v;
	u8 buf[65536];
	size_t r;
	while ((r = fread(buf, 1, sizeof(buf), handle)) > 0) v.insert(v.end(), buf, buf + r);
	BuiltFont* bf = buildFont(v, 24);
	return bf ? makeC2DFont(bf) : nullptr;
}

C2D_Font C2D_FontLoadSystem(CFG_Region region) {
	(void)region;
	fontEnsureMapped();
	return nullptr; // NULL = fuente del sistema, igual que citro2d
}

void C2D_FontFree(C2D_Font font) {
	if (!font) return;
	TGLP_s* gi = font->cfnt->finf.tglp;
	for (int i = 0; i < gi->nSheets; i++) PortTex_Unregister(&font->glyphSheets[i]);
	free(font->glyphSheets);
	auto it = g_built.find(font->cfnt);
	if (it != g_built.end()) {
		delete it->second;
		g_built.erase(it);
	}
	free(font);
}

void C2D_FontSetFilter(C2D_Font font, GPU_TEXTURE_FILTER_PARAM magFilter, GPU_TEXTURE_FILTER_PARAM minFilter) {
	if (!font) return;
	TGLP_s* gi = font->cfnt->finf.tglp;
	for (int i = 0; i < gi->nSheets; i++) C3D_TexSetFilter(&font->glyphSheets[i], magFilter, minFilter);
}

int C2D_FontGlyphIndexFromCodePoint(C2D_Font font, u32 codepoint) {
	return fontGlyphIndexFromCodePoint(font ? font->cfnt : fontGetSystemFont(), codepoint);
}

charWidthInfo_s* C2D_FontGetCharWidthInfo(C2D_Font font, int glyphIndex) {
	return fontGetCharWidthInfo(font ? font->cfnt : fontGetSystemFont(), glyphIndex);
}

void C2D_FontCalcGlyphPos(C2D_Font font, fontGlyphPos_s* out, int glyphIndex, u32 flags, float scaleX, float scaleY) {
	fontCalcGlyphPos(out, font ? font->cfnt : fontGetSystemFont(), glyphIndex, flags, scaleX, scaleY);
}

FINF_s* C2D_FontGetInfo(C2D_Font font) {
	return fontGetInfo(font ? font->cfnt : fontGetSystemFont());
}

} // extern "C"
