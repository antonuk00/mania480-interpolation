# Mania480 (Beta)

Experimental **60 Hz fixed-logic + 480 FPS sub-frame interpolation** source patch for the [RSDKv5](https://github.com/RSDKModding/RSDKv5-Decompilation) / [Sonic Mania](https://github.com/RSDKModding/Sonic-Mania-Decompilation) decompilation.

It decouples the render loop from the 60 Hz simulation using a QPC-paced frame loop (~2.08 ms budget at 480 FPS) and 16.16 fixed-point interpolation for entities, camera sub-pixel alignment, waterlines, and parallax scanlines.

> **Note:** This is a **source patch** that rebuilds a standalone RSDKv5 executable from the open-source decompilation—it does not modify SEGA's official Steam executable or distribute any game assets.

## Hotkeys

- **F6**: Toggle corner FPS / ms HUD
- **F7**: Toggle sub-frame interpolation (`ON` vs `RAW` 60 Hz presentation for live A/B comparison)
- **F8**: Cycle target frame cap (`480` / `240` / `120` / `60` / `Uncapped`)
- **F9**: Toggle fractional GPU sub-pixel camera glide
- **Alt+Enter**: Toggle fullscreen

## Known Beta Limitations

- **Windows only (for now):** Render pacing uses Win32 `QueryPerformanceCounter` (QPC) and has only been built and tested with MSYS2 UCRT64 on Windows.
- **Frame-time spread under DWM:** Frame-to-frame `Present` deltas can still vary (~0.6–3.5 ms under Windows/DWM) even when rolling averages hold ~480 FPS.
- **Uninterpolated elements:** 60 Hz sprite animations and 3D UFO / Mode-7 stages are not yet sub-frame interpolated.
- **Perceptual limits:** Software-rasterized `424x240` pixel art has diminishing returns at 480 Hz, though high-Hz OLED sample-and-hold motion clarity still benefits noticeably when toggling `F7`.

## How to Apply & Build (Windows / MSYS2 UCRT64)

### 1. Prerequisites
Install [MSYS2](https://www.msys2.org/), open the **MSYS2 UCRT64** terminal, and install the build dependencies:

```bash
pacman -S --needed git \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-SDL2 \
  mingw-w64-ucrt-x86_64-glew \
  mingw-w64-ucrt-x86_64-libvorbis \
  mingw-w64-ucrt-x86_64-libtheora
```

### 2. Clone Upstream Decompilation & This Repo

```bash
mkdir -p /c/Tools/Mania480_build && cd /c/Tools/Mania480_build
git clone --recursive [https://github.com/RSDKModding/Sonic-Mania-Decompilation](https://github.com/RSDKModding/Sonic-Mania-Decompilation) src
git clone [https://github.com/antonuk00/mania480-interpolation](https://github.com/antonuk00/mania480-interpolation) patch
```

### 3. Copy Source Files & Apply Patches

```bash
cp -f patch/Mania480.hpp src/dependencies/RSDKv5/RSDKv5/RSDK/Core/
cp -f patch/Mania480.cpp src/dependencies/RSDKv5/RSDKv5/RSDK/Core/

cd src/dependencies/RSDKv5
git apply --whitespace=nowarn /c/Tools/Mania480_build/patch/rsdkv5-mania480.patch

cd /c/Tools/Mania480_build/src
git apply --whitespace=nowarn --exclude="dependencies/RSDKv5*" /c/Tools/Mania480_build/patch/mania-draw-guards.patch
```

### 4. Configure & Compile

```bash
cd /c/Tools/Mania480_build/src

cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DGAME_STATIC=ON \
  -DRETRO_SUBSYSTEM=SDL2 \
  -DCMAKE_C_FLAGS="-std=gnu11 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion" \
  -DCMAKE_CXX_FLAGS="-include cstdint -fpermissive -DMANIA480_HAS_FULLPALETTE=1 -DMANIA480_HAS_GFXLINEBUFFER=1"

cmake --build build --parallel
```

*(If building a binary intended for public redistribution, add `-DRETRO_DISABLE_PLUS=ON` to the `cmake -B build` command to comply with upstream licensing.)*

## Running the Build

1. Create a runtime folder (e.g. `run/`) and copy `src/build/dependencies/RSDKv5/RSDKv5U.exe` into it (optionally rename it to `Mania480.exe`).
2. Copy or hardlink your legally owned `Data.rsdk` from your Steam *Sonic Mania* installation into `run/`.
3. **Avoid a 60 FPS VSync lock:** After first launch (or by copying `Settings.ini` into `run/`), make sure `Settings.ini` has:
   ```ini
   vsync=false
   refreshRate=480
   ```
4. Launch `./Mania480.exe` from the **MSYS2 UCRT64** shell (which resolves `/ucrt64/bin` DLLs automatically). To run it standalone from File Explorer or as a Non-Steam Game in Steam, copy the required UCRT64 runtime DLLs (`SDL2`, `glew`, `libvorbis`, `libtheora`, `libstdc++`, `libgcc`, `libwinpthread`, etc.) from `C:\msys64\ucrt64\bin` into `run/`.

## Legal Notice & Credits

- **No `Data.rsdk` or copyrighted assets are included.** Bring your own legally owned copy of *Sonic Mania*.
- All upstream credit and license terms belong to [RSDKv5-Decompilation](https://github.com/RSDKModding/RSDKv5-Decompilation) and [Sonic-Mania-Decompilation](https://github.com/RSDKModding/Sonic-Mania-Decompilation) (keep Plus DLC disabled by default in any public pre-built binaries).
- *Development disclosure: Built and debugged with AI assistance (Google Gemini), then compiled and tested locally on Windows at 480 Hz.*
