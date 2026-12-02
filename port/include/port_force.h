// =============================================================================
// Se incluye a la fuerza (-include) en el motor, Lua y jansson.
// Redirige el acceso a archivos al sistema de archivos del port:
//   romfs:/...  -> assets del juego (dentro del APK en Android)
//   sdmc:/...   -> carpeta del usuario (mods, guardado, cache)
// Todos los encabezados del sistema se incluyen ANTES de definir las macros.
// =============================================================================
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>

#include "port_fs.h"

#ifdef __cplusplus
#define ifstream port_ifstream
#define ofstream port_ofstream
#endif

#define fopen(p, m) port_fopen(p, m)
#define opendir(p) port_opendir(p)
#define readdir(d) port_readdir(d)
#define closedir(d) port_closedir(d)
#define rewinddir(d) port_rewinddir(d)
#define stat(p, b) port_stat(p, b)
#define mkdir(p, m) port_mkdir(p, m)
#define rename(a, b) port_rename(a, b)
#define unlink(p) port_unlink(p)
#define rmdir(p) port_rmdir(p)
#define access(p, m) port_access(p, m)
// remove(ruta) -> port_remove ; std::remove(ini, fin, valor) se queda igual
#define PORT_PICK4(_1, _2, _3, NAME, ...) NAME
#define remove(...) PORT_PICK4(__VA_ARGS__, remove, remove, port_remove)(__VA_ARGS__)
