<h1 align="center">Snake Engine Mobile</h1>

<h3 align="center">An Android port of <a href="https://github.com/Snakyjoel/SnakeEngine">Snake Engine</a>, the Friday Night Funkin' engine for the Nintendo 3DS</h3>

---

## Credits first

**Snake Engine was created by [Snakyjoel](https://github.com/Snakyjoel).**
All the game logic, menus, gameplay, Lua API, editors and engine design come from the original project:
👉 **https://github.com/Snakyjoel/SnakeEngine**

This repository does **not** rewrite the engine. It compiles Snakyjoel's original C++ source code (`engine/source`)
on top of a compatibility layer that imitates the Nintendo 3DS libraries, so the game runs on phones.
If you enjoy this port, please support and star the original project.

| Who | What |
|---|---|
| [Snakyjoel](https://github.com/Snakyjoel) | Creator of **Snake Engine** (engine code, design, 3DS assets) |
| [The Funkin' Crew Inc.](https://github.com/FunkinCrew) | **Friday Night Funkin'** (original game, characters, music and art) |
| [Psych Engine](https://github.com/ShadowMario/FNF-PsychEngine) | Some assets used by Snake Engine |
| [Codename Engine](https://github.com/CodenameCrew/CodenameEngine) | Some assets used by Snake Engine |
| devkitPro ([libctru](https://github.com/devkitPro/libctru), [citro2d](https://github.com/devkitPro/citro2d), [citro3d](https://github.com/devkitPro/citro3d), [tex3ds](https://github.com/devkitPro/tex3ds)) | Parts of their code (2D drawing, text layout, math, font metrics, decompression) are reused in the compatibility layer |

---

## How it works

```
Snake Engine (original 3DS source, unchanged)
        │  calls libctru / citro2d / citro3d / NDSP
        ▼
port/  ──  compatibility layer
        ├─ graphics:  citro2d/citro3d  →  OpenGL ES 2
        ├─ audio:     NDSP (3DS DSP)   →  SDL2 audio mixer
        ├─ input:     3DS buttons/touch →  touch screen, gamepad, keyboard
        └─ files:     romfs:/ and sdmc:/ →  APK assets and app storage
        ▼
SDL2  →  Android
```

- The engine source is used as-is. A tiny script (`port/patch_engine.py`) applies two automatic 64-bit fixes at build time.
- Both 3DS screens are rendered at 3–4× their original resolution, so everything stays sharp on phone displays.
- Fonts are converted at load time with the same method as `mkbcfnt -s 24`, so text has the same size and layout as on the 3DS.
- Grayscale 3DS texture formats (`-f la44`, `l8` in `.t3s` files) are respected, so tinted sprites look the same.

## Screen layout and controls

The phone is used in landscape: the **top screen** is shown large, the **bottom screen** sits on the side and works as the 3DS touch screen.

- **Menus:** on-screen D-pad, A / B / X / Y, START / SELECT and L / R.
- **Gameplay:** the top screen is split into 4 lanes (one per arrow, multi-touch) plus 4 large arrow buttons.
- **Gamepad (Bluetooth/USB):** supported, with 3DS button positions (bottom = B, right = A).
- **Keyboard:** arrows, D F J K (note lanes), Enter = A, Esc = B, P = START, Tab = SELECT.
- **Android back button** = B.

## Building the APK (no PC setup needed)

1. Create a new GitHub repository and upload everything in this folder (including the hidden `.github` folder).
   It's a lot of files, so **GitHub Desktop** is recommended (the website only allows 100 files per upload).
2. Put the game assets in `assets/` using the same structure as Snake Engine's `assets` folder
   (`fonts/`, `preload/`, `shared/`, `songs/`). See `assets/LEEME.txt`.
3. Open the **Actions** tab and wait for **"Compilar APK (Android)"** to finish (first build: ~15–25 min).
4. Download **SnakeEngine-Android-apk** from the run's *Artifacts* and install `SnakeEngine.apk` on your phone.

> [!IMPORTANT]
> In the original Snake Engine repository the `.ogg` files are stored with **Git LFS**.
> Make sure you copy the real audio files, not the small LFS pointer files (~130 bytes), or the songs won't play.

The workflow downloads SDL2, FreeType, Lua 5.1, libogg/libvorbis and jansson automatically (`tools/fetch_deps.sh`).

## Mods and save data

What is `sdmc:/SnakeEngine/` on the 3DS is this folder on Android:

```
Android/data/com.snakeengine.mobile/files/SnakeEngine/
```

Mods, saves and cache go there. A log file (`port_log.txt`) is also written to `Android/data/com.snakeengine.mobile/files/`.

## Status

Tested on PC (Linux) with the original assets: intro, title screen, main menu, Story Mode, Freeplay, Mods menu,
Credits, full gameplay (characters, stages, notes, camera, health bar, Lua events), Game Over and Results.

**Not done yet:**
- `.mp4` video playback (cutscenes) — planned for the next stage.
- iOS version — planned after Android.
- 3D effect and the online update checker don't apply on phones.

## Updating the engine

Copy the new `source` folder from [Snake Engine](https://github.com/Snakyjoel/SnakeEngine) over `engine/source/` and push.
The 64-bit fixes are re-applied automatically when building.

## Running on PC (optional, Linux/WSL)

```bash
bash tools/fetch_deps.sh
sudo apt install cmake ninja-build libsdl2-dev libgles-dev zlib1g-dev
cmake -B build -G Ninja && cmake --build build
PORT_ASSETS=assets ./build/SnakeEngine
```

## Licenses

- **Snake Engine** — © 2026 Snakyjoel, under the *Snake Engine License (Non-Commercial)*:
  it may **not** be used for commercial purposes, and its content restrictions also apply to this port.
  See [`SNAKE ENGINE LICENSE.md`](SNAKE%20ENGINE%20LICENSE.md).
- **Friday Night Funkin'** — © The Funkin' Crew Inc. Source code under Apache 2.0; "Friday Night Funkin'" is a trademark
  of The Funkin' Crew Inc. See [`FRIDAY NIGHT FUNKIN LICENSE.md`](FRIDAY%20NIGHT%20FUNKIN%20LICENSE.md).
- **Third-party libraries** (downloaded at build time): SDL2 (zlib), FreeType (FTL), Lua 5.1 (MIT),
  libogg / libvorbis (BSD), jansson (MIT), stb (MIT / public domain).
- **Code reused from devkitPro** (libctru, citro2d, citro3d, tex3ds): zlib license.
- **Roboto font** (used as the "system font" and for on-screen button labels): Apache 2.0.

This is a fan project and is not affiliated with Nintendo or The Funkin' Crew.
