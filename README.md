# NeolegacyVR

> **Work in Progress (bardzo wczesna wersja rozwojowa)**  
> Projekt jest w bardzo wczesnej fazie, ma jeszcze sporo znanych błędów graficznych i UI, **ale da się już normalnie grać** na goglach **Meta Quest 3 / 3S** — i to jest teraz najważniejsze.

## Cel projektu

Celem **NeolegacyVR** jest stworzenie natywnego portu **Android / OpenXR VR** opartego o [LCE NeoLegacy](https://neolegacy.dev/) i doprowadzenie go docelowo do **100% kompatybilności z NeoLegacy**.

Obecnie kod źródłowy bazuje na **starszej wersji NeoLegacy**, na której prowadzę bieżące prace. Gdy uda się w pełni naprawić obecne błędy renderowania, UI i wydajności, projekt zostanie **zaktualizowany do najnowszej wersji NeoLegacy**.

---

## Co już działa

- **Natywny OpenXR VR (Meta Quest 3 / 3S)** — stereoskopowe renderowanie obu oczu w rozdzielczości **100%** natywnego bufora oka.
- **Launcher Android z wyborem języka** (`Polski`, `English`, `Deutsch`, `Español`, `Français`, `Italiano`, `Português`, `Русский`, `日本語`), wyborem skina i nicku.
- **Grywalny świat 3D (GLES 3.2)** — poprawne kolory bloków i oświetlenia (lightmap RGBA), filtracja anizotropowa **16×** z mipmapami (`GL_NEAREST` dla mag — ostre tekstury z bliska, gładsze pod kątem), słońce, księżyc i niebo dopasowane kolorem mgły.
- **Sterowanie VR:**
  - chodzenie i ruch postaci podążają za **głową** (HMD),
  - **prawa ręka** odpowiada za celowanie, niszczenie i stawianie bloków,
  - obrót skokowy (snap turn) prawą gałką (zablokowany podczas otwartego menu),
  - pasek ekwipunku (hotbar) na lewym nadgarstku z nazwą trzymanego itemu (tryb Creative ukrywa serca, głód i XP),
  - przycisk **`B`** na prawym kontrolerze wychodzi z ustawień i pozostałych menu.
- **UI oparte o headless Ruffle (Vulkan/wgpu)** — uruchamia oryginalne pliki `.swf` z Legacy Console Edition, używa autentycznej czcionki **Mojangles** z fallbackiem systemowym (`Roboto-Regular`) dla polskich znaków (`ą ć ę ń ś ź ż`).
- **Natywne dźwięki (`miniaudio`)** — UI, kroki, kopanie, moby i dźwięki świata ładowane bezpośrednio z assetów APK (`assets/sound/`).
- **Zapisy światów** — lokalne zapisy i ich lista w menu ładowania działają.
- **Klawiatura systemowa Questa** — podpięta przez Android `InputMethodManager` (m.in. nazwa świata / czat).

## Znane błędy i rzeczy do naprawy (WIP)

- **Ogień i animowane tekstury** — ogień nadal nie wyświetla się poprawnie (błędy graficzne); woda miejscami potrafi migać.
- **Ikony itemów w ekwipunku / Creative** — przedmioty w slotach nadal nie renderują się poprawnie (np. brak ikon lub artefakty glintu).
- **Laser i plusik `+` w menu** — wskaźnik plusika nie jest idealnie wycentrowany z laserem prawego kontrolera, nie da się nim pewnie wybierać elementów, a obok potrafi pojawiać się dziwna żółta ramka śledząca plusik.
- **Spadki FPS / lagi** — zdarzają się przycięcia (szczególnie po otwarciu menu Creative / Ruffle).
- **Inne drobne bugi graficzne i UI** — pojedyncze etykiety `FJ_Label` / `FJ_Html*` lub rozjazdy między oczami przy specyficznych przejściach scen.

---

## Zawartość repozytorium

To repozytorium zawiera **wyłącznie czyste pliki źródłowe i konfiguracyjne** potrzebne do skompilowania portu (bez logów, plików tymczasowych, buildów i bez zastrzeżonych assetów gry):

- `android/` — aplikacja Android/OpenXR VR (Gradle, Java launcher & `VRActivity`, natywny kod C++: OpenXR, renderer GLES 3.2, sterowanie VR, audio, mostek Ruffle, Rust crate `ruffle_vr`).
- `neoLegacy/` — minimalny kod źródłowy silnika **LCE NeoLegacy** (starsza wersja bazowa): `Minecraft.Client/`, `Minecraft.World/`, `include/`, skrypty `cmake/` oraz pliki `.xml` lokalizacji wymagane podczas budowania.

> Assety gry (`android/app/src/main/assets/`, m.in. `MediaWindows64.arc`, tekstury, dźwięki, pliki `.swf`) **nie są dołączone** do repozytorium z uwagi na prawa autorskie oraz limit rozmiaru plików na GitHubie.

---

## Jak zbudować (w skrócie)

Wymagania:
- **JDK 17** (`JAVA_HOME` ustawione na JDK 17)
- **Android SDK** (`compileSdk 34`, `minSdk 29`) oraz **NDK `25.1.8937393`** (CMake `3.22.1`)
- **Rust** (`cargo`) z targetem `aarch64-linux-android` i **NDK `26.3.11579264`** do zbudowania biblioteki `libruffle_vr.a` w `android/app/src/main/cpp/ruffle_vr/`
- Własne legalne assety gry umieszczone w `android/app/src/main/assets/`

Budowanie biblioteki Ruffle:
```bash
cd android/app/src/main/cpp/ruffle_vr
cargo build --release --target aarch64-linux-android
```

Budowanie APK (debug):
```bash
cd android
./gradlew assembleDebug --max-workers=3
```

---

## English summary (TL;DR)

**NeolegacyVR** is a very early **work-in-progress** native Android / OpenXR VR port of [LCE NeoLegacy](https://neolegacy.dev/) for **Meta Quest 3 / 3S**. It has known bugs (fire/water rendering glitches, missing item icons in Creative/Inventory, VR laser `+` cursor alignment/selection issues with a stray yellow focus box, occasional FPS drops), **but it is already playable**.

Includes a launcher with language selection, 100% native eye resolution, 16× anisotropic filtering, head-based movement with decoupled right-hand block breaking/placing, native `miniaudio` sound effects, and authentic `Mojangles` UI rendering via headless Ruffle (Vulkan/wgpu).

The long-term goal is **100% compatibility with LCE NeoLegacy**. This repository currently targets an older NeoLegacy codebase; once existing bugs are resolved, it will be updated to the latest NeoLegacy release. Game assets, build artifacts, and logs are intentionally excluded.
