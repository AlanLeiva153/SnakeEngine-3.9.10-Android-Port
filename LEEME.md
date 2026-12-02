# Snake Engine Mobile (Android)

Port de **Snake Engine** (3DS) para telefonos. No es una reescritura: compila **el mismo codigo del motor**
(`engine/source`) sobre una capa que imita las librerias de la 3DS (libctru, citro2d, citro3d, NDSP)
usando SDL2 + OpenGL ES. Asi, cuando actualices el motor, solo copias tu carpeta `source` nueva.

## Que hay en esta carpeta

| Carpeta / archivo | Que es |
|---|---|
| `assets/` | **Tus assets** (vacia). Lee `assets/LEEME.txt`. |
| `engine/source/` | El codigo de Snake Engine, tal cual. |
| `port/` | La capa de compatibilidad (graficos, audio, controles, archivos). |
| `android/` | El proyecto de Android (Gradle). |
| `tools/fetch_deps.sh` | Descarga SDL2, FreeType, Lua 5.1, ogg/vorbis y jansson al compilar. |
| `.github/workflows/android.yml` | GitHub compila el APK solo. |

## Como sacar el APK (sin instalar nada en tu PC)

1. Crea un repositorio nuevo en GitHub (**Public** recomendado).
2. Pon tus assets dentro de `assets/` (misma estructura que en el repo de Snake Engine).
3. Sube **todo** el contenido de esta carpeta, incluida la carpeta oculta `.github`.
   - Son muchos archivos: usa **GitHub Desktop** (la pagina web solo deja subir 100 archivos a la vez).
   - Ningun archivo puede pesar mas de 100 MB.
4. En la pestana **Actions**, espera a que termine "Compilar APK (Android)" (la primera vez tarda ~15-25 min).
5. Entra a esa ejecucion y descarga **SnakeEngine-Android-apk** (abajo, en *Artifacts*). Adentro esta `SnakeEngine.apk`.
6. En el telefono abre el APK y permite "instalar apps desconocidas".

Si sale una X roja, abre el paso que fallo y copia las ultimas lineas del error.

## Controles

- **Pantalla de abajo** = la pantalla tactil de la 3DS (se toca igual que en la consola).
- **Menus:** cruceta, A / B / X / Y, START / SELECT, L / R en pantalla.
- **Gameplay:** la pantalla de arriba se divide en 4 franjas (una por flecha, con varios dedos a la vez)
  y abajo a la derecha hay 4 botones grandes. Usa las teclas de flechas que tengas en las opciones del juego.
- **Control Bluetooth/USB:** funciona (abajo = B, derecha = A, como en la 3DS).
- **Teclado:** flechas, D F J K (las 4 flechas), Enter = A, Esc = B, P = START, Tab = SELECT.
- **Boton "atras" de Android** = B.

## Mods y partidas guardadas

Lo que en la 3DS es `sdmc:/SnakeEngine/` en el telefono es:
`Android/data/com.snakeengine.mobile/files/SnakeEngine/` (ahi van `mods/`, el guardado y la cache).
Tambien queda un registro en `Android/data/com.snakeengine.mobile/files/port_log.txt` por si algo falla.

## Que funciona y que falta (etapa 1)

Probado en PC con los assets del repositorio: intro, titulo, menu principal, Story Mode, Freeplay,
Mods, Creditos, gameplay completo con Bopeebo (personajes, escenario, notas, camara, barra de vida,
eventos de Lua), Game Over y Resultados.

- Las pantallas se dibujan a mas resolucion que en la 3DS (x3 o x4): se ven nitidas en el telefono.
- Las imagenes en gris de la 3DS (`-f la44` / `l8` en los .t3s) se respetan, para que el tinte quede igual.
- **Falta:** videos `.mp4` (cutscenes) - siguiente etapa. El efecto 3D y el buscador de actualizaciones no aplican.

## Actualizar el motor

Copia tu carpeta `source` nueva encima de `engine/source/` y vuelve a subir. Al compilar se aplican solos
unos arreglos pequenos para 64 bits (`port/patch_engine.py`).

## Probar en PC (opcional, Linux/WSL)

```
bash tools/fetch_deps.sh
sudo apt install cmake ninja-build libsdl2-dev libgles-dev zlib1g-dev
cmake -B build -G Ninja && cmake --build build
PORT_ASSETS=assets ./build/SnakeEngine
```
