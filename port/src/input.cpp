// =============================================================================
// Snake Engine Mobile - controles.
// - Pantalla de abajo = pantalla tactil de la 3DS (como en la consola).
// - Botones en pantalla (cruceta, A/B/X/Y, START/SELECT, L/R) en el espacio libre.
// - En el gameplay: la pantalla de arriba se divide en 4 zonas (una por flecha), con varios dedos.
// - Teclado, control Bluetooth/USB y el boton "atras" de Android tambien funcionan.
// =============================================================================
#include "port_internal.h"

#include <SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" {
void PortGfx_OverlayRect(float x, float y, float w, float h, float r, float g, float b, float a);
void PortGfx_OverlayTex(unsigned tex, float x, float y, float w, float h, float a);
unsigned PortGfx_CreateTexture(const u8* rgba, int w, int h);
// del motor (engine_glue.cpp)
bool PortGlue_InGameplay(void);
u32 PortGlue_LaneKey(int lane);
}

namespace {

u32 g_held = 0, g_prev = 0, g_down = 0, g_up = 0;
u32 g_keyboard = 0, g_pad = 0, g_script = 0;
touchPosition g_touch = {0, 0};
bool g_touching = false;
circlePosition g_circle = {0, 0};
bool g_quit = false;
bool g_background = false;
u64 g_frame = 0;

// ---- botones en pantalla
struct Button {
	const char* label;
	u32 key;
	float cx, cy, r;      // circulo (pixeles de la ventana)
	bool pill;            // boton alargado (START/SELECT/L/R)
	float w, h;
	unsigned tex = 0;     // etiqueta
	int tw = 0, th = 0;
};
std::vector<Button> g_buttons;
struct Lane { float x, y, w, h; int lane; };
std::vector<Lane> g_lanes;
bool g_gameplay = false;
u32 g_touchKeys = 0;   // teclas que tienen apretadas los dedos
int g_layoutW = 0, g_layoutH = 0;
bool g_layoutGameplay = false;
unsigned g_circleTex = 0, g_arrowTex[4] = {0, 0, 0, 0};

struct Finger { float x, y; };
std::map<SDL_FingerID, Finger> g_fingers;
bool g_mouseDown = false;
float g_mouseX = 0, g_mouseY = 0;

// ---- etiquetas con la fuente del port
unsigned makeLabel(const char* text, int px, int& outW, int& outH)
{
	static FT_Library lib = nullptr;
	static FT_Face face = nullptr;
	if (!lib) {
		FT_Init_FreeType(&lib);
		FT_New_Memory_Face(lib, Port_SystemFontData(), (FT_Long)Port_SystemFontSize(), 0, &face);
	}
	if (!face) return 0;
	FT_Set_Pixel_Sizes(face, 0, px);
	int asc = (int)(face->size->metrics.ascender >> 6), desc = (int)(-face->size->metrics.descender >> 6);
	int W = 0;
	for (const char* c = text; *c; c++) {
		if (FT_Load_Char(face, (FT_ULong)(unsigned char)*c, FT_LOAD_DEFAULT) == 0) W += (int)(face->glyph->advance.x >> 6);
	}
	int H = asc + desc;
	if (W <= 0 || H <= 0) return 0;
	std::vector<u8> rgba((size_t)W * H * 4, 0);
	int pen = 0;
	for (const char* c = text; *c; c++) {
		if (FT_Load_Char(face, (FT_ULong)(unsigned char)*c, FT_LOAD_RENDER)) continue;
		FT_GlyphSlot g = face->glyph;
		for (unsigned y = 0; y < g->bitmap.rows; y++)
			for (unsigned x = 0; x < g->bitmap.width; x++) {
				int X = pen + g->bitmap_left + (int)x, Y = asc - g->bitmap_top + (int)y;
				if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
				u8 a = g->bitmap.buffer[y * g->bitmap.pitch + x];
				u8* d = &rgba[((size_t)Y * W + X) * 4];
				d[0] = d[1] = d[2] = 255;
				d[3] = std::max(d[3], a);
			}
		pen += (int)(g->advance.x >> 6);
	}
	outW = W;
	outH = H;
	return PortGfx_CreateTexture(rgba.data(), W, H);
}

void makeShapes()
{
	if (g_circleTex) return;
	const int S = 128;
	std::vector<u8> c((size_t)S * S * 4, 0);
	for (int y = 0; y < S; y++)
		for (int x = 0; x < S; x++) {
			float dx = x + 0.5f - S / 2.0f, dy = y + 0.5f - S / 2.0f;
			float d = std::sqrt(dx * dx + dy * dy) / (S / 2.0f);
			float a = d < 0.92f ? 1.0f : (d < 1.0f ? (1.0f - d) / 0.08f : 0.0f);
			u8* p = &c[((size_t)y * S + x) * 4];
			p[0] = p[1] = p[2] = 255;
			p[3] = (u8)(a * 255);
		}
	g_circleTex = PortGfx_CreateTexture(c.data(), S, S);
	// flechas: izquierda, abajo, arriba, derecha
	for (int k = 0; k < 4; k++) {
		std::vector<u8> t((size_t)S * S * 4, 0);
		for (int y = 0; y < S; y++)
			for (int x = 0; x < S; x++) {
				// triangulo que apunta a la derecha, luego se rota
				float u = (x + 0.5f) / S - 0.5f, v = (y + 0.5f) / S - 0.5f, uu = u, vv = v;
				if (k == 0) { uu = -u; vv = v; }
				if (k == 1) { uu = v; vv = u; }
				if (k == 2) { uu = -v; vv = u; }
				bool in = uu > -0.28f && uu < 0.32f && std::fabs(vv) < (0.32f - uu) * 0.95f;
				u8* p = &t[((size_t)y * S + x) * 4];
				p[0] = p[1] = p[2] = 255;
				p[3] = in ? 255 : 0;
			}
		g_arrowTex[k] = PortGfx_CreateTexture(t.data(), S, S);
	}
}

void addButton(const char* label, u32 key, float cx, float cy, float r, bool pill = false, float w = 0, float h = 0)
{
	Button b{label, key, cx, cy, r, pill, w, h};
	if (label && label[0]) b.tex = makeLabel(label, (int)std::max(12.0f, (pill ? h : r) * 0.62f), b.tw, b.th);
	g_buttons.push_back(b);
}

void layout()
{
	int W = g_portWinW, H = g_portWinH;
	bool gp = g_gameplay;
	if (W == g_layoutW && H == g_layoutH && gp == g_layoutGameplay && !g_buttons.empty()) return;
	g_layoutW = W; g_layoutH = H; g_layoutGameplay = gp;
	makeShapes();
	g_buttons.clear();
	g_lanes.clear();
	PortRect T = g_portTopRect, B = g_portBottomRect;
	// zona libre para los botones
	float ax, ay, aw, ah;
	if (W >= H) {
		ax = T.x + T.w; ay = B.y + B.h; aw = W - ax; ah = H - ay;
		if (ah < H * 0.28f || aw < W * 0.15f) { ax = 0; ay = H * 0.55f; aw = W; ah = H * 0.45f; }   // encima, transparente
	} else {
		ax = 0; ay = B.y + B.h; aw = (float)W; ah = H - ay;
		if (ah < H * 0.2f) { ay = H * 0.6f; ah = H * 0.4f; }
	}
	float u = std::min(aw / 2.0f, ah) ;   // tamano base
	float r = u * 0.17f;
	// cruceta (mitad izquierda) y A/B/X/Y (mitad derecha)
	float dcx = ax + aw * 0.27f, dcy = ay + ah * 0.58f, off = r * 1.45f;
	float bcx = ax + aw * 0.73f, bcy = dcy;
	if (!gp) {
		addButton("", KEY_DLEFT, dcx - off, dcy, r);
		addButton("", KEY_DDOWN, dcx, dcy + off, r);
		addButton("", KEY_DUP, dcx, dcy - off, r);
		addButton("", KEY_DRIGHT, dcx + off, dcy, r);
		addButton("A", KEY_A, bcx + off, bcy, r);
		addButton("B", KEY_B, bcx, bcy + off, r);
		addButton("X", KEY_X, bcx, bcy - off, r);
		addButton("Y", KEY_Y, bcx - off, bcy, r);
	} else {
		// gameplay: 4 botones grandes en fila (izquierda, abajo, arriba, derecha)
		float lw = aw / 4.0f, lr = std::min(lw * 0.42f, ah * 0.3f);
		for (int i = 0; i < 4; i++) addButton("", PortGlue_LaneKey(i), ax + lw * (i + 0.5f), ay + ah * 0.6f, lr);
		// y la pantalla de arriba entera en 4 franjas
		for (int i = 0; i < 4; i++) g_lanes.push_back({T.x + T.w * i / 4.0f, T.y, T.w / 4.0f, T.h, i});
	}
	float ph = std::max(24.0f, r * 0.7f), pw = ph * 3.2f;
	float py = ay + ph * 0.9f;
	addButton("SELECT", KEY_SELECT, ax + aw * 0.5f - pw * 0.6f, py, 0, true, pw, ph);
	addButton("START", KEY_START, ax + aw * 0.5f + pw * 0.6f, py, 0, true, pw, ph);
	if (!gp) {
		addButton("L", KEY_L, ax + pw * 0.45f + 6, py, 0, true, pw * 0.7f, ph);
		addButton("R", KEY_R, ax + aw - pw * 0.45f - 6, py, 0, true, pw * 0.7f, ph);
	}
}

bool hitButton(const Button& b, float x, float y)
{
	if (b.pill) return std::fabs(x - b.cx) <= b.w / 2 + 6 && std::fabs(y - b.cy) <= b.h / 2 + 6;
	float dx = x - b.cx, dy = y - b.cy;
	return dx * dx + dy * dy <= (b.r * 1.25f) * (b.r * 1.25f);
}

bool inRect(const PortRect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// Recalcula las teclas tactiles a partir de todos los dedos
void updateTouches()
{
	g_touchKeys = 0;
	g_touching = false;
	std::vector<Finger> pts;
	for (auto& kv : g_fingers) pts.push_back(kv.second);
	if (g_mouseDown) pts.push_back({g_mouseX, g_mouseY});
	for (const Finger& f : pts) {
		bool used = false;
		for (const Button& b : g_buttons)
			if (hitButton(b, f.x, f.y)) { g_touchKeys |= b.key; used = true; break; }
		if (used) continue;
		for (const Lane& l : g_lanes)
			if (f.x >= l.x && f.x < l.x + l.w && f.y >= l.y && f.y < l.y + l.h) { g_touchKeys |= PortGlue_LaneKey(l.lane); used = true; break; }
		if (used) continue;
		if (!g_touching && inRect(g_portBottomRect, f.x, f.y)) {
			float tx = (f.x - g_portBottomRect.x) / g_portBottomRect.w * 320.0f;
			float ty = (f.y - g_portBottomRect.y) / g_portBottomRect.h * 240.0f;
			g_touch.px = (u16)std::max(0.0f, std::min(319.0f, tx));
			g_touch.py = (u16)std::max(0.0f, std::min(239.0f, ty));
			g_touching = true;
		}
	}
}

u32 keyFromKeyboard(SDL_Keycode k)
{
	switch (k) {
	case SDLK_LEFT: return KEY_DLEFT;
	case SDLK_RIGHT: return KEY_DRIGHT;
	case SDLK_UP: return KEY_DUP;
	case SDLK_DOWN: return KEY_DDOWN;
	case SDLK_d: return KEY_DLEFT;      // D F J K: las 4 flechas (como en FNF)
	case SDLK_f: return KEY_DDOWN;
	case SDLK_j: return KEY_DUP;
	case SDLK_k: return KEY_DRIGHT;
	case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_x: return KEY_A;
	case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_z: case SDLK_AC_BACK: return KEY_B;
	case SDLK_c: return KEY_X;
	case SDLK_v: return KEY_Y;
	case SDLK_q: return KEY_L;
	case SDLK_e: return KEY_R;
	case SDLK_p: case SDLK_SPACE: return KEY_START;
	case SDLK_TAB: return KEY_SELECT;
	default: return 0;
	}
}

SDL_GameController* g_ctrl = nullptr;

u32 padKeys()
{
	if (!g_ctrl) return 0;
	u32 k = 0;
	auto btn = [&](SDL_GameControllerButton b, u32 key) { if (SDL_GameControllerGetButton(g_ctrl, b)) k |= key; };
	// posiciones como en la 3DS: abajo = B, derecha = A, izquierda = Y, arriba = X
	btn(SDL_CONTROLLER_BUTTON_A, KEY_B);
	btn(SDL_CONTROLLER_BUTTON_B, KEY_A);
	btn(SDL_CONTROLLER_BUTTON_X, KEY_Y);
	btn(SDL_CONTROLLER_BUTTON_Y, KEY_X);
	btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT, KEY_DLEFT);
	btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, KEY_DRIGHT);
	btn(SDL_CONTROLLER_BUTTON_DPAD_UP, KEY_DUP);
	btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN, KEY_DDOWN);
	btn(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, KEY_L);
	btn(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, KEY_R);
	btn(SDL_CONTROLLER_BUTTON_START, KEY_START);
	btn(SDL_CONTROLLER_BUTTON_BACK, KEY_SELECT);
	if (SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000) k |= KEY_ZL;
	if (SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000) k |= KEY_ZR;
	int lx = SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_LEFTX), ly = SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_LEFTY);
	g_circle.dx = (s16)(lx * 156 / 32767);
	g_circle.dy = (s16)(-ly * 156 / 32767);
	if (lx < -16000) k |= KEY_CPAD_LEFT;
	if (lx > 16000) k |= KEY_CPAD_RIGHT;
	if (ly < -16000) k |= KEY_CPAD_UP;
	if (ly > 16000) k |= KEY_CPAD_DOWN;
	int rx = SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_RIGHTX), ry = SDL_GameControllerGetAxis(g_ctrl, SDL_CONTROLLER_AXIS_RIGHTY);
	if (rx < -16000) k |= KEY_CSTICK_LEFT;
	if (rx > 16000) k |= KEY_CSTICK_RIGHT;
	if (ry < -16000) k |= KEY_CSTICK_UP;
	if (ry > 16000) k |= KEY_CSTICK_DOWN;
	return k;
}

// ---- guion de prueba (solo PC): PORT_KEYS="120:A,200:DOWN" , PORT_TOUCH="300:160,120"
struct ScriptEv { u64 frame; u32 key; int tx, ty; };
std::vector<ScriptEv> g_scriptEv;
bool g_scriptLoaded = false;

u32 keyByName(const std::string& n)
{
	static const std::map<std::string, u32> m = {
		{"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"L", KEY_L}, {"R", KEY_R},
		{"START", KEY_START}, {"SELECT", KEY_SELECT}, {"UP", KEY_DUP}, {"DOWN", KEY_DDOWN},
		{"LEFT", KEY_DLEFT}, {"RIGHT", KEY_DRIGHT}, {"ZL", KEY_ZL}, {"ZR", KEY_ZR}};
	auto it = m.find(n);
	return it == m.end() ? 0 : it->second;
}

void loadScript()
{
	if (g_scriptLoaded) return;
	g_scriptLoaded = true;
	if (const char* s = getenv("PORT_KEYS")) {
		std::string str = s;
		size_t p = 0;
		while (p < str.size()) {
			size_t c = str.find(',', p);
			if (c == std::string::npos) c = str.size();
			std::string tok = str.substr(p, c - p);
			size_t col = tok.find(':');
			if (col != std::string::npos) g_scriptEv.push_back({(u64)atoll(tok.c_str()), keyByName(tok.substr(col + 1)), -1, -1});
			p = c + 1;
		}
	}
	if (const char* s = getenv("PORT_TOUCH")) {
		std::string str = s;
		size_t p = 0;
		while (p < str.size()) {
			size_t c = str.find(';', p);
			if (c == std::string::npos) c = str.size();
			std::string tok = str.substr(p, c - p);
			int f = 0, x = 0, y = 0;
			if (sscanf(tok.c_str(), "%d:%d,%d", &f, &x, &y) == 3) g_scriptEv.push_back({(u64)f, KEY_TOUCH, x, y});
			p = c + 1;
		}
	}
}

} // namespace

// ----------------------------------------------------------------------------- eventos
extern "C" void Port_PumpEvents(void)
{
	SDL_Event e;
	while (SDL_PollEvent(&e)) {
		switch (e.type) {
		case SDL_QUIT: g_quit = true; break;
		case SDL_APP_TERMINATING: g_quit = true; break;
		case SDL_APP_WILLENTERBACKGROUND:
			if (!g_background) {
				g_background = true;
				Port_RunAptHooks(APTHOOK_ONSUSPEND);
				Port_AudioPause(true);
			}
			break;
		case SDL_APP_DIDENTERFOREGROUND:
			if (g_background) {
				g_background = false;
				Port_AudioPause(false);
				Port_RunAptHooks(APTHOOK_ONRESTORE);
			}
			break;
		case SDL_KEYDOWN: if (!e.key.repeat) g_keyboard |= keyFromKeyboard(e.key.keysym.sym); break;
		case SDL_KEYUP: g_keyboard &= ~keyFromKeyboard(e.key.keysym.sym); break;
		case SDL_CONTROLLERDEVICEADDED: if (!g_ctrl) g_ctrl = SDL_GameControllerOpen(e.cdevice.which); break;
		case SDL_CONTROLLERDEVICEREMOVED:
			if (g_ctrl && SDL_GameControllerGetJoystick(g_ctrl) == SDL_JoystickFromInstanceID(e.cdevice.which)) {
				SDL_GameControllerClose(g_ctrl);
				g_ctrl = nullptr;
			}
			break;
		case SDL_FINGERDOWN: case SDL_FINGERMOTION:
			g_fingers[e.tfinger.fingerId] = {e.tfinger.x * g_portWinW, e.tfinger.y * g_portWinH};
			break;
		case SDL_FINGERUP: g_fingers.erase(e.tfinger.fingerId); break;
		case SDL_MOUSEBUTTONDOWN:
			if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) {
				int ww, wh; SDL_GetWindowSize(SDL_GL_GetCurrentWindow(), &ww, &wh);
				g_mouseDown = true;
				g_mouseX = e.button.x * (float)g_portWinW / ww; g_mouseY = e.button.y * (float)g_portWinH / wh;
			}
			break;
		case SDL_MOUSEMOTION:
			if (g_mouseDown && e.motion.which != SDL_TOUCH_MOUSEID) {
				int ww, wh; SDL_GetWindowSize(SDL_GL_GetCurrentWindow(), &ww, &wh);
				g_mouseX = e.motion.x * (float)g_portWinW / ww; g_mouseY = e.motion.y * (float)g_portWinH / wh;
			}
			break;
		case SDL_MOUSEBUTTONUP: if (e.button.button == SDL_BUTTON_LEFT) g_mouseDown = false; break;
		default: break;
		}
	}
}

extern "C" bool Port_ShouldQuit(void) { return g_quit; }

extern "C" void hidScanInput(void)
{
	Port_PumpEvents();
	g_frame++;
	g_gameplay = PortGlue_InGameplay();
	layout();
	updateTouches();
	// guion de prueba
	loadScript();
	g_script = 0;
	bool scriptTouch = false;
	for (const ScriptEv& ev : g_scriptEv) {
		if (g_frame >= ev.frame && g_frame < ev.frame + 4) {
			if (ev.key == KEY_TOUCH) { g_touch.px = (u16)ev.tx; g_touch.py = (u16)ev.ty; scriptTouch = true; }
			else g_script |= ev.key;
		}
	}
	if (const char* q = getenv("PORT_QUIT_FRAME")) if (g_frame >= (u64)atoll(q)) g_quit = true;
	g_pad = padKeys();
	g_prev = g_held;
	g_held = g_keyboard | g_pad | g_touchKeys | g_script;
	if (g_touching || scriptTouch) g_held |= KEY_TOUCH;
	g_down = g_held & ~g_prev;
	g_up = g_prev & ~g_held;
}

extern "C" u32 hidKeysHeld(void) { return g_held; }
extern "C" u32 hidKeysDown(void) { return g_down; }
extern "C" u32 hidKeysUp(void) { return g_up; }
extern "C" void hidTouchRead(touchPosition* pos) { if (pos) *pos = (g_held & KEY_TOUCH) ? g_touch : touchPosition{0, 0}; }
extern "C" void hidCircleRead(circlePosition* pos) { if (pos) *pos = g_circle; }
extern "C" Result hidInit(void) { return 0; }
extern "C" void hidExit(void) {}

// ----------------------------------------------------------------------------- dibujo de los controles
extern "C" void PortInput_DrawOverlay(void)
{
	layout();
	for (const Lane& l : g_lanes) {
		bool on = (g_held & PortGlue_LaneKey(l.lane)) != 0;
		if (on) PortGfx_OverlayRect(l.x, l.y, l.w, l.h, 1, 1, 1, 0.10f);
		if (l.lane > 0) PortGfx_OverlayRect(l.x - 1, l.y, 2, l.h, 1, 1, 1, 0.06f);
	}
	for (const Button& b : g_buttons) {
		bool on = (g_held & b.key) != 0;
		float a = on ? 0.55f : 0.25f;
		if (b.pill) {
			PortGfx_OverlayRect(b.cx - b.w / 2, b.cy - b.h / 2, b.w, b.h, 1, 1, 1, a * 0.7f);
		} else {
			PortGfx_OverlayTex(g_circleTex, b.cx - b.r, b.cy - b.r, b.r * 2, b.r * 2, a);
		}
		int arrow = -1;
		if (!b.label || !b.label[0]) {
			u32 k = b.key;
			if (k & (KEY_DLEFT)) arrow = 0; else if (k & KEY_DDOWN) arrow = 1; else if (k & KEY_DUP) arrow = 2; else if (k & KEY_DRIGHT) arrow = 3;
			else if (k & KEY_Y) arrow = 0; else if (k & KEY_B) arrow = 1; else if (k & KEY_X) arrow = 2; else if (k & KEY_A) arrow = 3;
		}
		if (arrow >= 0) {
			float s = b.r * 1.1f;
			PortGfx_OverlayTex(g_arrowTex[arrow], b.cx - s / 2, b.cy - s / 2, s, s, on ? 0.95f : 0.7f);
		} else if (b.tex) {
			float scale = 1.0f;
			if (b.pill && b.tw > b.w * 0.85f) scale = b.w * 0.85f / b.tw;
			float tw = b.tw * scale, th = b.th * scale;
			PortGfx_OverlayTex(b.tex, b.cx - tw / 2, b.cy - th / 2, tw, th, on ? 1.0f : 0.8f);
		}
	}
}
