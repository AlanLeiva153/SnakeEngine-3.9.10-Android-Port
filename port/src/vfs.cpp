// =============================================================================
// Sistema de archivos del port.
//   romfs:/x  -> assets del juego
//                PC: carpeta "assets" (o la variable PORT_ASSETS)
//                Android: dentro del APK (AAssetManager). Para listar carpetas se usa
//                _romfs_index.txt, que se genera al compilar el APK.
//   sdmc:/x, /SnakeEngine/x, SnakeEngine/x -> carpeta del usuario (mods, guardado)
//                PC: "userdata" (o PORT_USER); Android: /sdcard/Android/data/<paquete>/files
// =============================================================================
#include "port_internal.h"
#include "port_fs.h"

#include <cerrno>
#include <cstdarg>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>
#ifdef __ANDROID__
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>
#endif

// (este archivo no lleva port_force.h: aqui se usan las funciones reales)

static std::string g_assetsDir;   // PC
static std::string g_userDir;
static std::once_flag g_initOnce;

#ifdef __ANDROID__
static AAssetManager* g_am = nullptr;
static jobject g_amRef = nullptr;
// indice: carpeta -> (nombre, es_carpeta, tamano)
struct IdxEntry { std::string name; bool dir; long size; };
static std::map<std::string, std::vector<IdxEntry>> g_index;
static std::map<std::string, long> g_fileSizes;
static std::set<std::string> g_dirs;
#endif

extern "C" void Port_Log(const char* fmt, ...)
{
	char buf[2048];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
#ifdef __ANDROID__
	__android_log_print(ANDROID_LOG_INFO, "SnakeEngine", "%s", buf);
#endif
	fprintf(stderr, "[port] %s\n", buf);
	// tambien a un archivo, para poder ver errores en el telefono
	static FILE* logf = nullptr;
	static bool tried = false;
	if (!tried && !g_userDir.empty()) {
		tried = true;
		logf = ::fopen((g_userDir + "/port_log.txt").c_str(), "w");
	}
	if (logf) { fprintf(logf, "%s\n", buf); fflush(logf); }
}

static void mkdirs(const std::string& path)
{
	std::string cur;
	for (size_t i = 0; i < path.size(); i++) {
		cur += path[i];
		if (path[i] == '/' && cur.size() > 1) ::mkdir(cur.c_str(), 0777);
	}
	::mkdir(path.c_str(), 0777);
}

#ifdef __ANDROID__
static void loadIndex()
{
	AAsset* a = AAssetManager_open(g_am, "_romfs_index.txt", AASSET_MODE_BUFFER);
	if (!a) { Port_Log("Falta _romfs_index.txt en el APK: no se podran listar carpetas del juego"); return; }
	std::string txt((const char*)AAsset_getBuffer(a), (size_t)AAsset_getLength(a));
	AAsset_close(a);
	size_t pos = 0;
	g_dirs.insert("");
	while (pos < txt.size()) {
		size_t nl = txt.find('\n', pos);
		if (nl == std::string::npos) nl = txt.size();
		std::string line = txt.substr(pos, nl - pos);
		pos = nl + 1;
		if (!line.empty() && line.back() == '\r') line.pop_back();
		size_t tab = line.find('\t');
		if (line.empty() || tab == std::string::npos) continue;
		std::string path = line.substr(0, tab);
		long size = atol(line.c_str() + tab + 1);
		g_fileSizes[path] = size;
		// todas las carpetas padre
		std::string parent = path;
		std::string child;
		bool isDir = false;
		while (true) {
			size_t sl = parent.find_last_of('/');
			std::string dir = sl == std::string::npos ? "" : parent.substr(0, sl);
			std::string name = sl == std::string::npos ? parent : parent.substr(sl + 1);
			auto& v = g_index[dir];
			bool found = false;
			for (auto& e : v) if (e.name == name) { found = true; break; }
			if (!found) v.push_back({name, isDir, isDir ? 0 : size});
			if (g_dirs.count(dir)) break;
			g_dirs.insert(dir);
			if (sl == std::string::npos) break;
			parent = dir;
			isDir = true;
		}
	}
	Port_Log("Indice de assets: %d archivos", (int)g_fileSizes.size());
}
#endif

static void initPaths()
{
	std::call_once(g_initOnce, [] {
#ifdef __ANDROID__
		JNIEnv* env = (JNIEnv*)SDL_AndroidGetJNIEnv();
		jobject activity = (jobject)SDL_AndroidGetActivity();
		jclass cls = env->GetObjectClass(activity);
		jmethodID mid = env->GetMethodID(cls, "getAssets", "()Landroid/content/res/AssetManager;");
		jobject am = env->CallObjectMethod(activity, mid);
		g_amRef = env->NewGlobalRef(am);
		g_am = AAssetManager_fromJava(env, g_amRef);
		env->DeleteLocalRef(am);
		env->DeleteLocalRef(cls);
		env->DeleteLocalRef(activity);
		const char* ext = SDL_AndroidGetExternalStoragePath();
		g_userDir = ext ? ext : SDL_AndroidGetInternalStoragePath();
		mkdirs(g_userDir);
		loadIndex();
#else
		const char* a = getenv("PORT_ASSETS");
		g_assetsDir = a ? a : "assets";
		const char* u = getenv("PORT_USER");
		g_userDir = u ? u : "userdata";
		mkdirs(g_userDir);
#endif
		chdir(g_userDir.c_str());
		Port_Log("Carpeta del usuario: %s", g_userDir.c_str());
	});
}

extern "C" const char* port_user_dir(void)
{
	initPaths();
	return g_userDir.c_str();
}

// Clasifica una ruta: 1 = asset (romfs), 2 = usuario, 0 = ruta normal. 'rel' = ruta dentro.
static std::string resolveAsset(const std::string& rel);
static int classify(const char* path, std::string& rel)
{
	initPaths();
	if (!path) return 0;
	std::string p = path;
	if (p.rfind("romfs:/", 0) == 0) { rel = p.substr(7); }
	else if (p.rfind("romfs:", 0) == 0) { rel = p.substr(6); }
	else if (p.rfind("sdmc:/", 0) == 0) { rel = p.substr(6); return 2; }
	else if (p.rfind("sdmc:", 0) == 0) { rel = p.substr(5); return 2; }
	else if (p.rfind("/SnakeEngine", 0) == 0 || p.rfind("/3ds/", 0) == 0) { rel = p.substr(1); return 2; }
	else return 0;
	// normalizar: sin "//" ni "./"
	std::string out;
	for (size_t i = 0; i < rel.size(); i++) {
		if (rel[i] == '/' && (out.empty() || out.back() == '/')) continue;
		out += rel[i];
	}
	while (out.rfind("./", 0) == 0) out = out.substr(2);
	while (!out.empty() && out.back() == '/') out.pop_back();
	std::string real = resolveAsset(out);
	rel = real.empty() ? out : real;
	return 1;
}

extern "C" const char* port_real_path(const char* path, char* out, size_t outsz)
{
	std::string rel;
	int k = classify(path, rel);
	std::string r;
	if (k == 1) r = g_assetsDir + "/" + rel;
	else if (k == 2) r = g_userDir + "/" + rel;
	else r = path ? path : "";
	snprintf(out, outsz, "%s", r.c_str());
	return out;
}

bool Port_IsAssetPath(const char* path)
{
	std::string rel;
	return classify(path, rel) == 1;
}

// ----------------------------------------------------------------------------- mayusculas / minusculas
// En la 3DS "inst.ogg" encuentra "Inst.ogg". En Android y Linux no: se busca sin distinguirlas.
static std::mutex g_ciMu;
static std::map<std::string, std::string> g_ciCache;   // ruta en minusculas -> ruta real

static std::string lowerStr(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

#ifdef __ANDROID__
static bool assetExists(const std::string& rel) { return g_fileSizes.count(rel) || g_dirs.count(rel); }
static std::vector<std::string> assetList(const std::string& dir)
{
	std::vector<std::string> out;
	auto it = g_index.find(dir);
	if (it != g_index.end()) for (auto& e : it->second) out.push_back(e.name);
	return out;
}
#else
static bool assetExists(const std::string& rel) { struct stat st; return ::stat((g_assetsDir + "/" + rel).c_str(), &st) == 0; }
static std::vector<std::string> assetList(const std::string& dir)
{
	std::vector<std::string> out;
	DIR* d = ::opendir((g_assetsDir + "/" + dir).c_str());
	if (!d) return out;
	while (struct dirent* e = ::readdir(d)) out.push_back(e->d_name);
	::closedir(d);
	return out;
}
#endif

// Devuelve la ruta real dentro de los assets (o "" si no existe)
static std::string resolveAsset(const std::string& rel)
{
	if (rel.empty() || assetExists(rel)) return rel;
	std::string key = lowerStr(rel);
	{
		std::lock_guard<std::mutex> lk(g_ciMu);
		auto it = g_ciCache.find(key);
		if (it != g_ciCache.end()) return it->second;
	}
	std::string cur;
	size_t p = 0;
	bool ok = true;
	while (p <= rel.size()) {
		size_t sl = rel.find('/', p);
		std::string part = rel.substr(p, sl == std::string::npos ? std::string::npos : sl - p);
		std::string want = lowerStr(part), found;
		for (const std::string& n : assetList(cur)) if (lowerStr(n) == want) { found = n; break; }
		if (found.empty()) { ok = false; break; }
		cur = cur.empty() ? found : cur + "/" + found;
		if (sl == std::string::npos) break;
		p = sl + 1;
	}
	std::string res = ok ? cur : "";
	std::lock_guard<std::mutex> lk(g_ciMu);
	g_ciCache[key] = res;
	return res;
}

// ----------------------------------------------------------------------------- archivos
#ifdef __ANDROID__
static int am_read(void* c, char* buf, int n) { return AAsset_read((AAsset*)c, buf, (size_t)n); }
static int am_write(void*, const char*, int) { errno = EACCES; return -1; }
static fpos_t am_seek(void* c, fpos_t off, int whence) { return AAsset_seek((AAsset*)c, off, whence); }
static int am_close(void* c) { AAsset_close((AAsset*)c); return 0; }
#endif

extern "C" FILE* port_fopen(const char* path, const char* mode)
{
	std::string rel;
	int k = classify(path, rel);
	if (k == 1) {
		if (mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+'))) { errno = EACCES; return nullptr; }
#ifdef __ANDROID__
		AAsset* a = AAssetManager_open(g_am, rel.c_str(), AASSET_MODE_RANDOM);
		if (!a) { errno = ENOENT; return nullptr; }
		return funopen(a, am_read, am_write, am_seek, am_close);
#else
		return ::fopen((g_assetsDir + "/" + rel).c_str(), mode);
#endif
	}
	if (k == 2) {
		std::string real = g_userDir + "/" + rel;
		if (mode && (strchr(mode, 'w') || strchr(mode, 'a'))) {
			size_t sl = real.find_last_of('/');
			if (sl != std::string::npos) mkdirs(real.substr(0, sl));
		}
		return ::fopen(real.c_str(), mode);
	}
	return ::fopen(path, mode);
}

bool Port_ReadFile(const char* path, std::vector<u8>& out)
{
	FILE* f = port_fopen(path, "rb");
	if (!f) return false;
	out.clear();
	u8 buf[65536];
	size_t r;
	while ((r = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + r);
	fclose(f);
	return true;
}

extern "C" int port_stat(const char* path, struct stat* st)
{
	std::string rel;
	int k = classify(path, rel);
	if (k == 1) {
#ifdef __ANDROID__
		memset(st, 0, sizeof(*st));
		auto it = g_fileSizes.find(rel);
		if (it != g_fileSizes.end()) { st->st_mode = S_IFREG | 0444; st->st_size = it->second; return 0; }
		if (g_dirs.count(rel)) { st->st_mode = S_IFDIR | 0555; return 0; }
		errno = ENOENT;
		return -1;
#else
		return ::stat((g_assetsDir + "/" + rel).c_str(), st);
#endif
	}
	if (k == 2) return ::stat((g_userDir + "/" + rel).c_str(), st);
	return ::stat(path, st);
}

extern "C" int port_access(const char* path, int mode)
{
	struct stat st;
	if (port_stat(path, &st) != 0) return -1;
	if ((mode & W_OK) && Port_IsAssetPath(path)) { errno = EACCES; return -1; }
	return 0;
}

extern "C" int port_mkdir(const char* path, mode_t mode)
{
	std::string rel;
	int k = classify(path, rel);
	if (k == 1) { errno = EACCES; return -1; }
	if (k == 2) return ::mkdir((g_userDir + "/" + rel).c_str(), mode);
	return ::mkdir(path, mode);
}

static std::string userOrSame(const char* path, int* kind)
{
	std::string rel;
	int k = classify(path, rel);
	if (kind) *kind = k;
	if (k == 2) return g_userDir + "/" + rel;
	return path ? path : "";
}

extern "C" int port_remove(const char* path) { int k; std::string r = userOrSame(path, &k); if (k == 1) return -1; return ::remove(r.c_str()); }
extern "C" int port_unlink(const char* path) { int k; std::string r = userOrSame(path, &k); if (k == 1) return -1; return ::unlink(r.c_str()); }
extern "C" int port_rmdir(const char* path) { int k; std::string r = userOrSame(path, &k); if (k == 1) return -1; return ::rmdir(r.c_str()); }
extern "C" int port_rename(const char* a, const char* b)
{
	int ka, kb;
	std::string ra = userOrSame(a, &ka), rb = userOrSame(b, &kb);
	if (ka == 1 || kb == 1) return -1;
	return ::rename(ra.c_str(), rb.c_str());
}

// ----------------------------------------------------------------------------- carpetas
#ifdef __ANDROID__
struct AssetDir {
	u32 magic;
	std::vector<IdxEntry> entries;
	size_t pos;
	struct dirent ent;
};
static std::mutex g_dirMu;
static std::set<void*> g_assetDirs;
#endif

extern "C" DIR* port_opendir(const char* path)
{
	std::string rel;
	int k = classify(path, rel);
	if (k == 1) {
#ifdef __ANDROID__
		auto it = g_index.find(rel);
		if (it == g_index.end() && !g_dirs.count(rel)) { errno = ENOENT; return nullptr; }
		AssetDir* d = new AssetDir();
		d->magic = 0x41444952;
		if (it != g_index.end()) d->entries = it->second;
		d->pos = 0;
		std::lock_guard<std::mutex> lk(g_dirMu);
		g_assetDirs.insert(d);
		return (DIR*)d;
#else
		return ::opendir((g_assetsDir + "/" + rel).c_str());
#endif
	}
	if (k == 2) return ::opendir((g_userDir + "/" + rel).c_str());
	return ::opendir(path);
}

extern "C" struct dirent* port_readdir(DIR* dir)
{
#ifdef __ANDROID__
	{
		std::lock_guard<std::mutex> lk(g_dirMu);
		if (g_assetDirs.count(dir)) {
			AssetDir* d = (AssetDir*)dir;
			if (d->pos >= d->entries.size()) return nullptr;
			const IdxEntry& e = d->entries[d->pos++];
			memset(&d->ent, 0, sizeof(d->ent));
			snprintf(d->ent.d_name, sizeof(d->ent.d_name), "%s", e.name.c_str());
			d->ent.d_type = e.dir ? DT_DIR : DT_REG;
			return &d->ent;
		}
	}
#endif
	return ::readdir(dir);
}

extern "C" void port_rewinddir(DIR* dir)
{
#ifdef __ANDROID__
	{
		std::lock_guard<std::mutex> lk(g_dirMu);
		if (g_assetDirs.count(dir)) { ((AssetDir*)dir)->pos = 0; return; }
	}
#endif
	::rewinddir(dir);
}

extern "C" int port_closedir(DIR* dir)
{
#ifdef __ANDROID__
	{
		std::lock_guard<std::mutex> lk(g_dirMu);
		if (g_assetDirs.count(dir)) {
			g_assetDirs.erase(dir);
			delete (AssetDir*)dir;
			return 0;
		}
	}
#endif
	return ::closedir(dir);
}

// ----------------------------------------------------------------------------- ifstream / ofstream
namespace {
// streambuf sobre memoria (para leer assets con ifstream)
class MemBuf : public std::streambuf {
public:
	explicit MemBuf(std::vector<char>&& d) : data(std::move(d)) { setg(data.data(), data.data(), data.data() + data.size()); }
protected:
	pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode) override {
		char* p = dir == std::ios_base::beg ? eback() + off : dir == std::ios_base::cur ? gptr() + off : egptr() + off;
		if (p < eback() || p > egptr()) return pos_type(off_type(-1));
		setg(eback(), p, egptr());
		return pos_type(p - eback());
	}
	pos_type seekpos(pos_type pos, std::ios_base::openmode m) override { return seekoff(off_type(pos), std::ios_base::beg, m); }
private:
	std::vector<char> data;
};
}

void std::port_ifstream::open(const char* path, std::ios_base::openmode mode)
{
	(void)mode;
	m_buf.reset();
	m_open = false;
	std::vector<u8> bytes;
	if (Port_ReadFile(path, bytes)) {
		std::vector<char> c(bytes.begin(), bytes.end());
		m_buf.reset(new MemBuf(std::move(c)));
		m_open = true;
		rdbuf(m_buf.get());
		clear();
	} else {
		rdbuf(nullptr);
		setstate(std::ios_base::failbit);
	}
}

void std::port_ofstream::open(const char* path, std::ios_base::openmode mode)
{
	std::string rel;
	int k = classify(path, rel);
	std::string real = path ? path : "";
	if (k == 2) {
		real = g_userDir + "/" + rel;
		size_t sl = real.find_last_of('/');
		if (sl != std::string::npos) mkdirs(real.substr(0, sl));
	} else if (k == 1) {
		setstate(std::ios_base::failbit);
		return;
	}
	std::ofstream::open(real.c_str(), mode);
}
