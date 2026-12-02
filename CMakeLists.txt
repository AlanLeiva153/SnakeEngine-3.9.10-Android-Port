# =============================================================================
# Snake Engine Mobile
# Compila el motor de la 3DS (engine/source, sin cambios) con la capa de compatibilidad (port/).
#   PC (Linux):  cmake -B build -G Ninja && cmake --build build   -> build/SnakeEngine
#   Android:     lo usa android/ (Gradle) -> libmain.so
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(SnakeEngineMobile C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR})
set(TP ${ROOT}/third_party)
set(FORCE_H ${ROOT}/port/include/port_force.h)

# ----------------------------------------------------------------------------- SDL2
if(ANDROID)
  # Gradle compila SDL2 desde android/SDL (add_subdirectory en android/app/jni)
  if(NOT TARGET SDL2::SDL2)
    message(FATAL_ERROR "En Android, SDL2 se agrega desde android/app/jni/CMakeLists.txt")
  endif()
  set(SDL_LIBS SDL2::SDL2)
else()
  find_package(SDL2 REQUIRED)
  set(SDL_LIBS SDL2::SDL2)
endif()

# ----------------------------------------------------------------------------- Lua 5.1.5
file(GLOB LUA_SRC ${TP}/lua51/src/*.c)
list(REMOVE_ITEM LUA_SRC ${TP}/lua51/src/lua.c ${TP}/lua51/src/luac.c ${TP}/lua51/src/print.c)
add_library(lua51 STATIC ${LUA_SRC})
target_compile_definitions(lua51 PRIVATE LUA_USE_POSIX)
target_compile_options(lua51 PRIVATE -include ${FORCE_H} -w)
target_include_directories(lua51 PRIVATE ${ROOT}/port/include)

# ----------------------------------------------------------------------------- jansson
file(GLOB JANSSON_SRC ${TP}/jansson/src/*.c)
add_library(jansson STATIC ${JANSSON_SRC})
target_include_directories(jansson PUBLIC ${TP}/jansson/src PRIVATE ${ROOT}/port/include)
target_compile_definitions(jansson PRIVATE HAVE_CONFIG_H HAVE_STDINT_H HAVE_UNISTD_H HAVE_FCNTL_H HAVE_SYS_STAT_H HAVE_SYS_TIME_H
  HAVE_SYS_TYPES_H HAVE_SCHED_H HAVE_GETTIMEOFDAY HAVE_GETPID HAVE_OPEN HAVE_CLOSE HAVE_READ
  HAVE_ATOMIC_BUILTINS HAVE_SYNC_BUILTINS HAVE_SCHED_YIELD INITIAL_HASHTABLE_ORDER=3)
target_compile_options(jansson PRIVATE -include ${FORCE_H} -w)

# ----------------------------------------------------------------------------- ogg + vorbis
file(GLOB OGG_SRC ${TP}/ogg/src/*.c)
add_library(ogg STATIC ${OGG_SRC})
target_include_directories(ogg PUBLIC ${TP}/ogg/include)
target_compile_options(ogg PRIVATE -w)

set(VORBIS_SRC analysis bitrate block codebook envelope floor0 floor1 info lookup lpc lsp mapping0 mdct
  psy registry res0 sharedbook smallft synthesis vorbisfile window)
list(TRANSFORM VORBIS_SRC PREPEND ${TP}/vorbis/lib/)
list(TRANSFORM VORBIS_SRC APPEND .c)
add_library(vorbis STATIC ${VORBIS_SRC})
target_include_directories(vorbis PUBLIC ${TP}/vorbis/include PRIVATE ${TP}/vorbis/lib)
target_link_libraries(vorbis PUBLIC ogg)
target_compile_options(vorbis PRIVATE -w)

# ----------------------------------------------------------------------------- FreeType
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
add_subdirectory(${TP}/freetype ${CMAKE_BINARY_DIR}/freetype EXCLUDE_FROM_ALL)

# ----------------------------------------------------------------------------- capa de compatibilidad
file(GLOB PORT_CITRO_C ${ROOT}/port/citro/*.c)
file(GLOB PORT_CITRO_CPP ${ROOT}/port/citro/*.cpp)
set(PORT_SRC
  ${ROOT}/port/src/gfx.cpp ${ROOT}/port/src/vfs.cpp ${ROOT}/port/src/sys.cpp ${ROOT}/port/src/audio.cpp
  ${ROOT}/port/src/input.cpp ${ROOT}/port/src/sysfont_data.c)
add_library(port3ds STATIC ${PORT_SRC} ${PORT_CITRO_C} ${PORT_CITRO_CPP})
target_include_directories(port3ds PUBLIC ${ROOT}/port/include PRIVATE ${ROOT}/port/src ${ROOT}/port/citro
  ${ROOT}/engine/source/backend ${TP}/stb)
target_compile_definitions(port3ds PUBLIC __3DS__ _3DS CITRO2D_INTERNAL)
target_link_libraries(port3ds PUBLIC ${SDL_LIBS} freetype)
if(ANDROID)
  target_link_libraries(port3ds PUBLIC GLESv2 android log)
else()
  target_link_libraries(port3ds PUBLIC GLESv2)
endif()

# ----------------------------------------------------------------------------- el motor
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  execute_process(COMMAND ${Python3_EXECUTABLE} ${ROOT}/port/patch_engine.py)
endif()
file(GLOB_RECURSE ENGINE_SRC ${ROOT}/engine/source/*.cpp ${ROOT}/engine/source/*.c)
list(FILTER ENGINE_SRC EXCLUDE REGEX ".*/archived/.*")
list(FILTER ENGINE_SRC EXCLUDE REGEX ".*/backend/allocateHeaps\\.c$")
set(ENGINE_SRC ${ENGINE_SRC} ${ROOT}/port/src/engine_glue.cpp ${ROOT}/port/src/main_port.cpp)
set_source_files_properties(${ROOT}/engine/source/Main.cpp PROPERTIES COMPILE_DEFINITIONS "main=SnakeEngine_main")

if(ANDROID)
  add_library(main SHARED ${ENGINE_SRC})
  set(GAME main)
else()
  add_executable(SnakeEngine ${ENGINE_SRC})
  set(GAME SnakeEngine)
endif()
# como el Makefile de la 3DS: todas las carpetas del codigo en la ruta de includes
file(GLOB_RECURSE ENGINE_HDRS LIST_DIRECTORIES true ${ROOT}/engine/source/*)
set(ENGINE_INC ${ROOT}/engine/source)
foreach(d ${ENGINE_HDRS})
  if(IS_DIRECTORY ${d})
    list(APPEND ENGINE_INC ${d})
  endif()
endforeach()
target_include_directories(${GAME} PRIVATE ${ENGINE_INC} ${ROOT}/port/include)
target_compile_options(${GAME} PRIVATE
  "$<$<COMPILE_LANGUAGE:CXX>:-include;${ROOT}/port/include/port_engine_prefix.h>"
  "$<$<COMPILE_LANGUAGE:C>:-include;${FORCE_H}>"
  -w -fno-strict-aliasing)
find_package(ZLIB REQUIRED)
target_link_libraries(${GAME} PRIVATE port3ds lua51 jansson vorbis ogg ZLIB::ZLIB m)
if(NOT ANDROID)
  find_package(Threads REQUIRED)
  target_link_libraries(${GAME} PRIVATE Threads::Threads)
endif()
