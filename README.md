# NeolegacyVR

> **Work in Progress (Very Early Build)**  
> This project is in a very early stage of development and still has several known graphical and UI bugs, **but it is already playable** on **Meta Quest 3 / 3S** — which is the main milestone right now.

## Project Goal

The goal of **NeolegacyVR** is to build a native **Android / OpenXR VR** port based on [LCE NeoLegacy](https://neolegacy.dev/) and eventually achieve **100% compatibility with NeoLegacy**.

Right now, this repository is based on an **older snapshot of NeoLegacy** that I am actively working on. Once the remaining rendering, UI, and performance bugs are fully fixed, the codebase will be **updated to the latest NeoLegacy version**.

---

## What Works Right Now

- **Native OpenXR VR (Meta Quest 3 / 3S)** — stereoscopic rendering at **100%** of the recommended eye resolution.
- **Android Launcher** — includes a **language selector** (`Polski`, `English`, `Deutsch`, `Español`, `Français`, `Italiano`, `Português`, `Русский`, `日本語`), skin selector, and nickname setting.
- **Playable 3D World (GLES 3.2)** — proper block textures and lighting (RGBA lightmap), **16× anisotropic filtering** with mipmaps (`GL_NEAREST` magnification for crisp pixel art up close, smooth oblique/distant surfaces), sun, moon, and fog-matched sky clear color.
- **VR Controls:**
  - movement follows your **head direction** (HMD gaze),
  - **right controller** independently aims, breaks, and places blocks,
  - right-stick snap turning (disabled while menus are open),
  - authentic **left-wrist hotbar** with a single-line held item name (Creative mode hides hearts, hunger, and XP),
  - right **`B`** button backs out of Settings and other menus.
- **Headless Ruffle UI (Vulkan/wgpu)** — runs the original Legacy Console Edition `.swf` menus using the authentic **Mojangles** font with Android system fallback (`Roboto-Regular`) for Polish and extended diacritics.
- **Native Audio (`miniaudio`)** — UI sounds, footsteps, digging, mobs, and world audio loaded directly from APK assets (`assets/sound/`).
- **World Saves** — local saving and the Load World list work.
- **Meta Quest System Keyboard** — hooked up via Android `InputMethodManager` (world name, chat, etc.).

## Known Issues (WIP)

- **Fire & animated textures** — fire currently does not display its texture properly (visual glitches), and water can occasionally flicker.
- **Inventory / Creative item icons** — item icons inside slots still do not display properly (missing icons / glint artifacts).
- **VR laser & `+` menu cursor** — the `+` crosshair is not perfectly centered with the right controller laser, selecting items with the laser is unreliable, and a stray yellow focus box tracks the cursor.
- **FPS drops / stuttering** — occasional frame drops still occur (especially with Ruffle/Creative menus open).
- **Minor UI/rendering issues** — occasional leftover `FJ_Label` / `FJ_Html*` text or rare eye mismatches during specific scene transitions.

---

## Repository Structure

This repository contains **only the clean source and build files** required to compile the project — no logs, temporary files, build outputs, or copyrighted game assets.

- `android/` — Android/OpenXR VR shell (Gradle project, Java launcher & `VRActivity`, native C++ OpenXR layer, GLES 3.2 renderer, VR controls, audio bridge, Ruffle bridge, and Rust crate `ruffle_vr`).
- `neoLegacy/` — minimal **LCE NeoLegacy** engine source tree required by `android/app/src/main/cpp/CMakeLists.txt`: `Minecraft.Client/`, `Minecraft.World/`, `include/`, `cmake/` helper scripts, `Windows64Media/loc/*.xml`, and `PSVitaMedia/strings.h` (unused console platforms such as PS3/Orbis/Durango/Windows64 and Boost 1.53 are excluded).

---

## Building (Quick Overview)

Requirements:
- **JDK 17** (`JAVA_HOME` pointing to JDK 17)
- **Android SDK** (`compileSdk 34`, `minSdk 29`) & **NDK `25.1.8937393`** (CMake `3.22.1`)
- **Rust** (`cargo`) with target `aarch64-linux-android` & **NDK `26.3.11579264`** to build `libruffle_vr.a` inside `android/app/src/main/cpp/ruffle_vr/`
- Your own legally obtained game assets placed in `android/app/src/main/assets/`

Build the headless Ruffle VR library:
```bash
cd android/app/src/main/cpp/ruffle_vr
cargo build --release --target aarch64-linux-android
```

Build the debug APK:
```bash
cd android
./gradlew assembleDebug --max-workers=3
```

---

## Development Note (AI Assistance)

Parts of this project were developed with the help of AI. The Legacy Console Edition / NeoLegacy codebase is quite complex, and AI helped a lot with understanding it and getting things working quickly. Some areas of the code currently look noticeably AI-written, and they will be cleaned up and refactored over time — for now, the main priority was simply getting a playable build up and running.
