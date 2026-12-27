# NeolegacyVR

> **Work in Progress (Very Early Build)**  
> This project is in a very early stage of development and still has several known graphical and UI bugs, **but it is already playable** on **Meta Quest 3 / 3S** — which is the main milestone right now.

## Project Goal

The goal of **NeolegacyVR** is to build a native **Android / OpenXR VR** port based on [LCE NeoLegacy](https://neolegacy.dev/) and eventually achieve **100% compatibility with NeoLegacy**.

Right now, this repository is based on an **older snapshot of NeoLegacy** that I am actively working on. Once the remaining rendering, UI, and performance bugs are fully fixed, the codebase will be **updated to the latest NeoLegacy version**.

---

## What Works Right Now

- **Native OpenXR VR (Meta Quest 3 / 3S)** — stereoscopic rendering at **100%** of the recommended eye resolution.
- **Android Launcher** — includes a **language selector** (`Polski`, `English`, `Deutsch`, `Español`, `Français`, `Italiano`, `Português`, `Русский`, `日本語`), skin selector, nickname setting, world import/export, and an experimental **Direct Connect (`IP:Port`)** option for LAN/online NeoLegacy VR hosts (Java/Bedrock servers use a different protocol and are not supported).
- **Playable 3D World (GLES 3.2)** — proper block textures, animated **fire, water, and lava** (loaded directly from APK assets via `AAssetManager`), **16× anisotropic filtering** with mipmaps (`GL_NEAREST` magnification for crisp pixel art up close, smooth oblique/distant surfaces), sun, moon, fog-matched sky clear color, and improved depth precision (`zNear = 0.12`, `zFar = 512.0`).
- **VR Performance Optimizations (Meta Quest 3 / 3S)** — OpenXR **Fixed Foveated Rendering (`XR_FB_foveation` HIGH)** for eye buffers (UI remains unfoveated), `glInvalidateFramebuffer` on Adreno TBDR to skip transient depth/stencil writeback, `CBuffCall` GL state caching, clouds disabled by default in VR, throttled headless Ruffle readback, and `FAR` render distance support.
- **VR Controls:**
  - movement follows your **head direction** (HMD gaze),
  - **right controller** independently aims, breaks, and places blocks (hands & held item now react to world light level),
  - **left stick click** crouches / sneaks,
  - **left grip** steps the hotbar forward (1 press = 1 slot), **right stick Y** steps 1 slot per flick (no auto-repeat),
  - right-stick snap turning (disabled while menus are open),
  - authentic **left-wrist hotbar** with a single-line held item name (Creative mode hides hearts, hunger, and XP),
  - right **`B`** button backs out of Settings and other menus.
- **Headless Ruffle UI (Vulkan/wgpu)** — runs the original Legacy Console Edition `.swf` menus using the regular **Mojangles.ttf** font with Android system fallback (`Roboto-Regular`) for Polish and extended diacritics, with Ruffle's auto-drawn yellow focus rectangle suppressed (`set_suppress_auto_highlight(true)`).
- **Inventory / Creative / 3D Player Preview** — fixed disappearing custom-draw regions in Ruffle (`iggy_*` placeholders are temporarily unhidden when querying bounds and re-hidden before rendering), fixed inside-out 3D block icons (`GL_BLEND = false` + `depthMask = true` for solid blocks), and clipped/scaled the 3D player paperdoll inside its preview box.
- **Native Audio (`miniaudio`)** — UI sounds, footsteps, digging, mobs, and world audio loaded directly from APK assets (`assets/sound/`).
- **World Saves** — local saving and the Load World list work.
- **Meta Quest System Keyboard** — hooked up via Android `InputMethodManager` (world name, chat, etc.).

## Known Issues (WIP)

- **Missing / broken item & tool textures** — not all textures (especially certain tools/items) display properly yet.
- **Mob & player lighting / shadows** — mobs and the player model do not react properly to shadows/darkness yet and stay rendered at full brightness.
- **Performance / occasional stuttering** — performance is much better with foveated rendering and TBDR/state-cache optimizations, though occasional frame drops can still happen in heavy areas or menus.
- **Minor UI/rendering issues** — occasional leftover `FJ_Label` / `FJ_Html*` text, minor cursor/focus quirks, and rare graphical glitches during scene transitions.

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
