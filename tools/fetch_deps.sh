#!/usr/bin/env bash
# Descarga las librerias que usa el port (versiones fijas) y prepara sus archivos de configuracion.
# Lo corre GitHub Actions al compilar; tambien sirve en tu PC (Linux/macOS/WSL).
set -euo pipefail
cd "$(dirname "$0")/.."
TP=third_party
mkdir -p "$TP"

clone() {  # repo carpeta version
  if [ ! -d "$TP/$2" ]; then
    echo ">> $1 ($3)"
    git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "https://github.com/$1" "$TP/$2"
    rm -rf "$TP/$2/.git"
  fi
}

clone akheron/jansson   jansson  v2.14
clone xiph/ogg          ogg      v1.3.5
clone xiph/vorbis       vorbis   v1.3.7
clone freetype/freetype freetype VER-2-13-3

if [ ! -f "$TP/stb/stb_image_write.h" ]; then
  echo ">> stb"
  git clone -q --depth 1 https://github.com/nothings/stb "$TP/stb_tmp"
  mkdir -p "$TP/stb" && cp "$TP/stb_tmp/stb_image_write.h" "$TP/stb_tmp/LICENSE" "$TP/stb/" && rm -rf "$TP/stb_tmp"
fi

# Lua 5.1.5 oficial (viene dentro del paquete fuente de "lupa")
if [ ! -f "$TP/lua51/src/lua.h" ]; then
  echo ">> Lua 5.1.5"
  tmp=$(mktemp -d)
  python3 -m pip download "lupa==2.8" --no-deps --no-binary :all: -q -d "$tmp"
  tar xzf "$tmp"/lupa-2.8.tar.gz -C "$tmp"
  mkdir -p "$TP/lua51" && cp -r "$tmp"/lupa-2.8/third-party/lua51/src "$TP/lua51/" && cp "$tmp"/lupa-2.8/third-party/lua51/COPYRIGHT "$TP/lua51/"
  rm -rf "$tmp"
fi

# SDL2 (para Android: codigo C + clases Java)
if [ ! -d android/app/jni/SDL ]; then
  echo ">> SDL2 (release-2.30.9)"
  git -c advice.detachedHead=false clone -q --depth 1 --branch release-2.30.9 https://github.com/libsdl-org/SDL android/app/jni/SDL
  rm -rf android/app/jni/SDL/.git
fi

# --- archivos de configuracion que normalmente genera su propio sistema de compilacion
sed -e 's/@json_inline@/inline/; s/@json_have_long_long@/1/; s/@json_have_localeconv@/0/; s/@json_have_atomic_builtins@/1/; s/@json_have_sync_builtins@/1/' \
  "$TP/jansson/src/jansson_config.h.in" > "$TP/jansson/src/jansson_config.h"
printf '// configuracion de jansson para el port\n#pragma once\n' > "$TP/jansson/src/jansson_private_config.h"
sed -e 's/@INCLUDE_INTTYPES_H@/1/; s/@INCLUDE_STDINT_H@/1/; s/@INCLUDE_SYS_TYPES_H@/1/; s/@SIZE16@/int16_t/; s/@USIZE16@/uint16_t/; s/@SIZE32@/int32_t/; s/@USIZE32@/uint32_t/; s/@SIZE64@/int64_t/; s/@USIZE64@/uint64_t/' \
  "$TP/ogg/include/ogg/config_types.h.in" > "$TP/ogg/include/ogg/config_types.h"

echo "Dependencias listas."
