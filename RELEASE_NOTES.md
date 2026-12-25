# Mania480 v0.1.0-beta.1

Experimental 60 Hz simulation + 480 FPS sub-frame interpolation patch for the RSDKv5 / Sonic Mania decompilation.

## What's Included
- **QPC-paced render loop** (480 FPS target, ~2.08 ms frame budget) decoupled from a 60 Hz logic accumulator.
- **16.16 fixed-point interpolation** for entities, camera sub-pixel alignment, waterlines, and parallax scanlines.
- **Draw-side-effect guards** for HUD_Draw, Kabasira_Draw, and MenuParam_Draw.
- **Live hotkeys:** F6 (HUD), F7 (Interp ON/RAW), F8 (Cap cycle), F9 (Sub-pixel camera glide), Alt+Enter (Fullscreen).

## Known Beta Limitations
- Frame-to-frame Present deltas can still spread (~0.6–3.5 ms under Windows/DWM) even when rolling averages hold ~480 FPS.
- 60 Hz sprite animations and 3D UFO/Mode-7 stages are not yet sub-frame interpolated.
- Pixel-art/software-rasterized motion (424x240) has diminishing perceptual returns at 480 Hz.

## Legal & BYO Assets
- **No Data.rsdk or copyrighted assets are distributed.** Bring your own legally owned copy of *Sonic Mania*.
- Credit and license terms follow upstream RSDKv5-Decompilation and Sonic-Mania-Decompilation (pre-built binaries must keep DLC disabled by default).