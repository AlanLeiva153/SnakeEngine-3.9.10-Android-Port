// =============================================================================
// Hojas de sprites (C2D_SpriteSheet) para Snake Engine Mobile.
// En la 3DS cada .t3x sale de un .t3s (lista de PNG + formato) con tex3ds. Aqui se hace al cargar:
//   x.t3x pedido -> si existe de verdad, se lee (tex3ds); si no: x.t3s (sus PNG, en orden) o x.png
// Los PNG se ponen en una textura de tamano potencia de 2 (como en la 3DS) para que las
// coordenadas que calcula el motor coincidan. Los formatos en gris de la 3DS (la44, l8...) se
// respetan: esas imagenes se ven en gris y el motor las tine, igual que en la consola.
// =============================================================================
#include "c2d_internal.h"
#include "../src/port_internal.h"

#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#include "stb_image.h"   // (la implementacion la trae el motor)

struct C2D_SpriteSheet_s {
	Tex3DS_Texture t3x = nullptr;   // si vino de un .t3x de verdad
	C3D_Tex t3xTex;
	std::vector<C3D_Tex*> texs;
	std::vector<Tex3DS_SubTexture> subs;
};

namespace {

std::string lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
bool endsWith(const std::string& s, const char* e) { size_t n = strlen(e); return s.size() >= n && lower(s.substr(s.size() - n)) == e; }
std::string stripExt(const std::string& p)
{
	size_t dot = p.find_last_of('.'), sl = p.find_last_of('/');
	if (dot != std::string::npos && (sl == std::string::npos || dot > sl)) return p.substr(0, dot);
	return p;
}
std::string dirOf(const std::string& p) { size_t sl = p.find_last_of('/'); return sl == std::string::npos ? "" : p.substr(0, sl + 1); }
unsigned pot(unsigned v) { unsigned p = 8; while (p < v) p <<= 1; return p; }

// "la44", "l8"... -> como se veria en la 3DS
enum Look { LOOK_COLOR, LOOK_GRAY, LOOK_ALPHA };
Look lookOf(const std::string& fmt)
{
	std::string f = lower(fmt);
	if (f == "la44" || f == "la4" || f == "la8" || f == "la88" || f == "l8" || f == "l4") return LOOK_GRAY;
	if (f == "a8" || f == "a4") return LOOK_ALPHA;
	return LOOK_COLOR;
}

bool addPng(C2D_SpriteSheet s, const std::vector<u8>& file, Look look)
{
	int w = 0, h = 0, n = 0;
	unsigned char* px = stbi_load_from_memory(file.data(), (int)file.size(), &w, &h, &n, 4);
	if (!px || w <= 0 || h <= 0) { if (px) stbi_image_free(px); return false; }
	if (look != LOOK_COLOR) {
		for (int i = 0; i < w * h; i++) {
			u8* p = px + i * 4;
			if (look == LOOK_GRAY) {
				u8 l = (u8)((p[0] * 299 + p[1] * 587 + p[2] * 114 + 500) / 1000);
				p[0] = p[1] = p[2] = l;
			} else {
				p[0] = p[1] = p[2] = 255;
			}
		}
	}
	unsigned pw = pot((unsigned)w), ph = pot((unsigned)h);
	C3D_Tex* tex = new C3D_Tex();
	PortTex_InitFromRGBA(tex, px, w, h, (int)pw, (int)ph);
	stbi_image_free(px);
	tex->border = 0;
	C3D_TexSetWrap(tex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
	Tex3DS_SubTexture sub;
	sub.width = (u16)w;
	sub.height = (u16)h;
	sub.left = 0.0f;
	sub.top = 1.0f;
	sub.right = (float)w / pw;
	sub.bottom = 1.0f - (float)h / ph;
	s->texs.push_back(tex);
	s->subs.push_back(sub);
	return true;
}

bool isPng(const std::vector<u8>& d) { return d.size() > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G'; }

C2D_SpriteSheet fromT3x(const std::vector<u8>& d)
{
	C2D_SpriteSheet s = new C2D_SpriteSheet_s();
	s->t3x = Tex3DS_TextureImport(d.data(), d.size(), &s->t3xTex, nullptr, false);
	if (!s->t3x) { delete s; return nullptr; }
	s->t3xTex.border = 0;
	C3D_TexSetWrap(&s->t3xTex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
	return s;
}

// Lee un .t3s: opciones (-f formato) y la lista de imagenes
C2D_SpriteSheet fromT3s(const std::string& t3sPath, const std::vector<u8>& text)
{
	std::string t(text.begin(), text.end());
	std::string fmt;
	std::vector<std::string> images;
	size_t p = 0;
	while (p <= t.size()) {
		size_t nl = t.find('\n', p);
		if (nl == std::string::npos) nl = t.size();
		std::string line = t.substr(p, nl - p);
		p = nl + 1;
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
		size_t b = line.find_first_not_of(" \t");
		if (b == std::string::npos) continue;
		line = line.substr(b);
		if (line[0] == '#') continue;
		if (line[0] == '-') {
			// opciones: buscar "-f X" / "--format X" / "-f=X"
			size_t q = 0;
			while (q < line.size()) {
				size_t e = line.find_first_of(" \t", q);
				std::string tok = line.substr(q, e == std::string::npos ? std::string::npos : e - q);
				q = e == std::string::npos ? line.size() : line.find_first_not_of(" \t", e);
				if (q == std::string::npos) q = line.size();
				if (tok == "-f" || tok == "--format") {
					size_t e2 = line.find_first_of(" \t", q);
					fmt = line.substr(q, e2 == std::string::npos ? std::string::npos : e2 - q);
				} else if (tok.rfind("-f=", 0) == 0 || tok.rfind("--format=", 0) == 0) {
					fmt = tok.substr(tok.find('=') + 1);
				}
			}
			continue;
		}
		images.push_back(line);
	}
	if (images.empty()) return nullptr;
	Look look = lookOf(fmt);
	C2D_SpriteSheet s = new C2D_SpriteSheet_s();
	std::string dir = dirOf(t3sPath);
	for (const std::string& img : images) {
		std::vector<u8> d;
		if (!Port_ReadFile((dir + img).c_str(), d) || !addPng(s, d, look)) {
			Port_Log("t3s %s: no se pudo cargar %s", t3sPath.c_str(), img.c_str());
			// una imagen vacia para no correr los indices
			std::vector<u8> blank(8 * 8 * 4, 0);
			C3D_Tex* tex = new C3D_Tex();
			PortTex_InitFromRGBA(tex, blank.data(), 8, 8, 8, 8);
			s->texs.push_back(tex);
			s->subs.push_back(Tex3DS_SubTexture{8, 8, 0.0f, 1.0f, 1.0f, 0.0f});
		}
	}
	return s;
}

} // namespace

extern "C" {

C2D_SpriteSheet C2D_SpriteSheetLoadFromMem(const void* data, size_t size)
{
	std::vector<u8> d((const u8*)data, (const u8*)data + size);
	if (isPng(d)) {
		C2D_SpriteSheet s = new C2D_SpriteSheet_s();
		if (!addPng(s, d, LOOK_COLOR)) { delete s; return nullptr; }
		return s;
	}
	return fromT3x(d);
}

C2D_SpriteSheet C2D_SpriteSheetLoad(const char* filename)
{
	if (!filename) return nullptr;
	std::string f = filename;
	std::vector<u8> d;
	// 1) el archivo tal cual (un .t3x real o un .png)
	if (Port_ReadFile(filename, d)) {
		if (isPng(d)) {
			// un PNG: si tiene .t3s al lado, se usa su formato
			std::vector<u8> t3s;
			Look look = LOOK_COLOR;
			if (Port_ReadFile((stripExt(f) + ".t3s").c_str(), t3s)) {
				C2D_SpriteSheet s = fromT3s(stripExt(f) + ".t3s", t3s);
				if (s) return s;
			}
			C2D_SpriteSheet s = new C2D_SpriteSheet_s();
			if (addPng(s, d, look)) return s;
			delete s;
			return nullptr;
		}
		if (C2D_SpriteSheet s = fromT3x(d)) return s;
	}
	// 2) el .t3s con sus PNG, 3) el .png con el mismo nombre
	std::string base = stripExt(f);
	std::vector<u8> t3s;
	if (Port_ReadFile((base + ".t3s").c_str(), t3s)) {
		if (C2D_SpriteSheet s = fromT3s(base + ".t3s", t3s)) return s;
	}
	if (Port_ReadFile((base + ".png").c_str(), d)) {
		C2D_SpriteSheet s = new C2D_SpriteSheet_s();
		if (addPng(s, d, LOOK_COLOR)) return s;
		delete s;
	}
	return nullptr;
}

C2D_SpriteSheet C2D_SpriteSheetLoadFromHandle(FILE* f)
{
	std::vector<u8> d;
	u8 buf[65536];
	size_t r;
	while ((r = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + r);
	return d.empty() ? nullptr : C2D_SpriteSheetLoadFromMem(d.data(), d.size());
}

C2D_SpriteSheet C2D_SpriteSheetFromFD(int fd) { (void)fd; return nullptr; }

void C2D_SpriteSheetFree(C2D_SpriteSheet s)
{
	if (!s) return;
	if (s->t3x) {
		Tex3DS_TextureFree(s->t3x);
		C3D_TexDelete(&s->t3xTex);
	}
	for (C3D_Tex* t : s->texs) { C3D_TexDelete(t); delete t; }
	delete s;
}

size_t C2D_SpriteSheetCount(C2D_SpriteSheet s)
{
	if (!s) return 0;
	return s->t3x ? Tex3DS_GetNumSubTextures(s->t3x) : s->subs.size();
}

C2D_Image C2D_SpriteSheetGetImage(C2D_SpriteSheet s, size_t index)
{
	C2D_Image img = {nullptr, nullptr};
	if (!s) return img;
	if (s->t3x) {
		img.tex = &s->t3xTex;
		img.subtex = Tex3DS_GetSubTexture(s->t3x, index);
		return img;
	}
	if (index >= s->subs.size()) return img;
	img.tex = s->texs[index];
	img.subtex = &s->subs[index];
	return img;
}

} // extern "C"
