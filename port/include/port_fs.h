// Declaraciones del sistema de archivos del port (sin macros).
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>

#ifdef __cplusplus
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <vector>
#include <memory>
extern "C" {
#endif

FILE* port_fopen(const char* path, const char* mode);
DIR* port_opendir(const char* path);
struct dirent* port_readdir(DIR* dir);
int port_closedir(DIR* dir);
void port_rewinddir(DIR* dir);
int port_stat(const char* path, struct stat* st);
int port_mkdir(const char* path, mode_t mode);
int port_remove(const char* path);
int port_rename(const char* from, const char* to);
int port_unlink(const char* path);
int port_rmdir(const char* path);
int port_access(const char* path, int mode);

#ifdef __cplusplus
}

namespace std {
// ifstream que entiende romfs:/ (en Android lee del APK) y sdmc:/
class port_ifstream : public std::istream {
public:
	port_ifstream() : std::istream(nullptr) {}
	explicit port_ifstream(const char* path, std::ios_base::openmode mode = std::ios_base::in) : std::istream(nullptr) { open(path, mode); }
	explicit port_ifstream(const std::string& path, std::ios_base::openmode mode = std::ios_base::in) : std::istream(nullptr) { open(path.c_str(), mode); }
	void open(const char* path, std::ios_base::openmode mode = std::ios_base::in);
	void open(const std::string& path, std::ios_base::openmode mode = std::ios_base::in) { open(path.c_str(), mode); }
	bool is_open() const { return m_open; }
	void close() { m_buf.reset(); m_open = false; rdbuf(nullptr); }
private:
	std::unique_ptr<std::streambuf> m_buf;
	bool m_open = false;
};
// ofstream con la ruta traducida
class port_ofstream : public std::ofstream {
public:
	port_ofstream() {}
	explicit port_ofstream(const char* path, std::ios_base::openmode mode = std::ios_base::out) { open(path, mode); }
	explicit port_ofstream(const std::string& path, std::ios_base::openmode mode = std::ios_base::out) { open(path.c_str(), mode); }
	void open(const char* path, std::ios_base::openmode mode = std::ios_base::out);
	void open(const std::string& path, std::ios_base::openmode mode = std::ios_base::out) { open(path.c_str(), mode); }
};
}
namespace std { using ::port_fopen; using ::port_remove; using ::port_rename; }
#endif

