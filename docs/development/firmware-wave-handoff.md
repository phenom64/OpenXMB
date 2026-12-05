# Firmware-accurate "Original" wave: handoff note

Branch `beta4-perf` (worktree `oxwt-perf`), based on origin/dev b75826d. Paused on request.
Nothing under `src/`, `shaders/`, `include/` or `tests/` has been changed yet. The only
commit on the branch from this effort is this note. No push has been done.

`<SCRATCH>` below means the session scratch directory (everything outside the repo lives
there; it can be cleared by a reboot, so copy `firmware-wave/` somewhere durable if the work
is going to be resumed later). The scratchpad copy of this note (`handoff-wave.md`) has the
real absolute path in its header.

## 0. Rules that apply to the work (unchanged)

- Work only in the `oxwt-perf` worktree on `beta4-perf`; small verified commits; do not push; do not touch master.
- No Co-Authored-By or other Claude attribution trailers in commits or PRs.
- GPL repo: do NOT copy Sony firmware files, binaries, textures, or decompiled shader source into the repo, and do not read firmware at runtime. Numeric parameters, constants and the mathematical model may be re-implemented with own GLSL/C++ and comments naming the firmware parameter. Extractors and analysis scripts stay in scratch. `docs/development/firmware-wave.md` (short) is allowed.
- Firmware source is read-only: `<RPCS3>/dev_flash/vsh/resource/qgl/lines.qrc` and `dev_flash/vsh/module/custom_render_plugin.sprx`.
- Do not modify the owner's RPCS3 `config.yml` (last written 2026-07-10, still untouched). All capture work uses the private copy at `<SCRATCH>/rpcs3_priv`.
- Keep original/classic/procedural waves, monthly colours, day/night, particles on/off, custom theme colour, overlay/blur integration, 60 fps.

## 1. What was extracted and where

All under `<SCRATCH>/firmware-wave/` (call it `FW`):

| Path | Content |
|---|---|
| `FW/extract_qrc.py` | Extractor for the QRCC/QRCF container `lines.qrc` (already run) |
| `FW/lines_qrc/` | Extracted tree: `LINE1.mnu`, `BACKGROUND.mnu`, `HDR.mnu`, `PARTICLES*.mnu`, `override/<scene>/*.mnu` (black, bright, coldboot1/2, day, gameboot1-5, higure, initial_setting, music_1, night, welcome_1/2, yoake), `lib/moyou`, `lib/glutils`, `lib/particles`, `spurs/moyou`, `spurs/particles`, `textures/TGA` (Noise, freslut0-2), `textures/month_bg/{rgb,night}` (12 months each, 64x32 BGRA DDS) |
| `FW/cgb.py` | Parser for the Cg binary programs (`.vpo`/`.fpo`, rev 6, NV40/RSX ISA) |
| `FW/rsxdis.py` | NV40 vertex/fragment program disassembler (FP exec-condition bug fixed) |
| `FW/spudis.py` | SPU disassembler. Outputs: `FW/spline.dis` (5592 lines, the spline/FFD SPU job), `FW/particles.dis` (7804 lines) |
| `FW/disasm_moyou.txt`, `FW/disasm_other.txt` | Disassembly of all moyou / glutils / particles Cg programs |
| `FW/month_bg_sheet.png` | Contact sheet of the 24 month palettes |
| `FW/rd_*.py`, `FW/run_rd.ps1`, `FW/run_priv.ps1`, `FW/sendkey.ps1` | RenderDoc replay and capture tooling (section 6) |
| `FW/rd_caps/` | RenderDoc captures of the private RPCS3 (`xmb_frame21266.rdc` is the good one) |
| `FW/rd_out/capA`, `capA2` | Everything dumped from capture 21266: per-draw state (`draws.txt`), RT PNGs, texture PNGs, SPIR-V per shader (`capA2/shaders/*.txt`), raw texel data (`capA2/raw/*.bin` + `_meta.json`), ribbon vertex stream `capA/e163_vs_buf0.bin`, `mesh_render.png` |
| `FW/ox_caps/base1/root/root.png` | OpenXMB baseline "Original" capture for comparison |
| `FW/build1.log`, `FW/ctest1.log` | Worktree build and baseline ctest logs |

Container notes: `lines.qrc` is a QRCC/QRCF archive (see `extract_qrc.py` for the exact header handling); programs inside are Cg binary rev 6 (`.vpo` = vertex, `.fpo` = fragment) with an embedded parameter table (names, semantics, embedded-constant offsets, defaults) followed by NV40 microcode. Fragment microcode words are halfword-swapped; embedded constants in the microcode are the program's literal constants (the disassembler prints them as `hw=[...]`; the plain `const=[...]` column is misdecoded float bits and should be ignored). Uniform values such as `_Time` appear as 0 in the microcode and are patched at runtime.

## 2. Parameter tables (numeric, from the firmware .mnu files)

### 2.1 LINE1.mnu (ribbon), default scene and the interesting overrides

| Key | default | day/coldboot2 | night | yoake | higure | bright | black |
|---|---|---|---|---|---|---|---|
| BRIGHTNESS | 0.701917 | 0.701917 | 0.9 | 1.12108 | 1.06 | 1.12128 | 0.506754 |
| FRESNEL | 0.638971 | 0.638971 | 0.52 | 0.463044 | 0.501002 | 0.463044 | 1.05552 |
| SPACING | 407.658 | 407.658 | 408.298 | 407.671 | 408.298 | 407.669 | 402.611 |
| TIMESTEP | 4 | 2 | 2 | 2 | 2 | 4 | 4 |
| PERTURBATION | 0.0998587 | 0.0998587 | 0.1 | 0.1 | 0.1 | 0.1 | 0.1 |
| FFD SCALE1 (x,y,z) | 5.67726, 1.00077, 1 | same | same | same | same | same | 5.67726, 1.01926, 1 |
| FFD SCALE2 (x,y,z) | 2.82755, 1.27579, 2.88782 | 3.2, 1.27579, 2.88782 | 3.2, 1.2, 3 | 3.2, 1.27473, 2.88939 | 3.2, 1.2, 3 | 2.82755, 1.27473, 2.88939 | 2.82755, 1.94378, 1.99926 |
| FFD PARAM 1 | -1.33509 | -1.33509 | -1.83395 | -1.34164 | -1.83395 | -1.34117 | -0.908607 |

Constant across scenes: STATE 1, SHADER 1, DAMPING 0.0001, LENGTH 0.306001, TENSION 0.25, THINNESS 1, MIPMAP BIAS 1.86707, FALLOFF 1.00318, POS (-7.67933, -1.08844, -6.40287), ANG (-0.994157, 0.0867576, 0.065364), ANG ROT 18.1208, END (3, 0.4, 0.2), FFD OFFSET (0, -0.469999, 0), SHOW FFD 0, FFD SHADER 1 (selects `ffd_shader1`). Scenes `gameboot*`, `welcome*`, `music_1`, `initial_setting`, `coldboot1` are not the normal XMB and have their own values in `FW/lines_qrc/override/`.

### 2.2 BACKGROUND.mnu (gradient, camera, time of day)

- Colour multipliers: `1/2 RED/GREEN/BLUE = 1,1,1`; `3 RGB = 0.847347, 0.846155, 0.846448`; `4 RGB = 0.92487, 0.922603, 0.922933` (what indices 1-4 feed is not yet traced). `FOVY = 71.846`. `COLOUR SHADER 0` selects `back_colours0` (music_1 and welcome_* use 1; `back_colours1/2` exist).
- Day/night block (day, night, yoake, higure, coldboot2 are identical): `NIGHT BLEND 0.499947`, `NIGHT2DAY BEGIN 0, END 5.16611`, `DAY2NIGHT BEGIN 18.498, END 20.3312`, `DAYSPREAD 2.68038`, `NIGHT WHIT BIAS 0.486059`. coldboot1: NIGHT BLEND 1, NIGHT2DAY 4..6, DAY2NIGHT 18.498..24, DAYSPREAD 2.73593, WHIT BIAS 0.513834. gameboot3/4: NIGHT BLEND 0, 4..6, 18..20, DAYSPREAD 1, 0.513834. Units are hours of the (console) clock.
- Per-scene FOVY: default 71.846, black/gameboot2-5/initial_setting about 72, welcome_1 158.733, welcome_2 81.2413, music_1 83.2002. 3/4 RGB: black/gameboot2/3/4 = 0, gameboot5/initial = 1, welcome_1 = 0.557667/0.774938, welcome_2 = 0.0594205/0.22837, music_1 = 1.2/0.5.

### 2.3 HDR.mnu (glare and tone mapping)

Default: ENABLED 1, EXPOSURE 1.05, WHITE LEVEL 0.899181, GLARE LEVEL 1.10245, GLARE THRESH 0.738857, GAUSSIAN RAD R/G/B 1.23888 / 1.43176 / 1.55787, GLARE SUM POW 0.557478, TEX SIZE 8, TEX MAX MIP 8, GLARE 1, GLARE_ONLY 0, TONEBEFORE 1, BLUR 0.
Overrides (EXPOSURE / WHITE / GLARE LEVEL / THRESH / SUM POW): day, coldboot2 = default; night, black, gameboot2/4/5, initial_setting = 1.41 / 0.999878 / 1.33 / 0.699812 / 0.5 (GAUSSIAN RAD 1.1, 1.36, 1.5); yoake = 1.1 / 0.999878 / 1.5 / 0.8 / 0.5; higure = 1.2 / 0.999878 / 1.1 / 0.8 / 0.5; bright = 1.35614 / 0.946851 / 1.43379 / 0.646942 / 0.556445; gameboot1 = 1.39206 / 0.972739 / 1.38405 / 0.669912 / 0.532176; coldboot1 = 1.64 / 1.0 / 1.74 / 0.2 / 0.557478; music_1 = 1.51 / 0.999878 / 2.46 / 0.260814 / 0.738001; gameboot3 = all 1.0 (0.5 sum pow).

### 2.4 PARTICLES.mnu (default scene, sparkles)

emit vel min 0.15064, mul 0.19, var 0.282567; cone angle 51.8695; neg prob 0.173899; per frame 16.6539; prob 0.479115; aging speed 0.00285223, variance 0.493003; friction 0.030551; spin time scale 2.74; delta time 0.0088883; gravity -6.8e-05; wind dir (0.340188, 0, 0.35), wind scale 0; brownian 0.225311; spot pos (4.16, 2.63, -7.6), attn (1,0,0); specular power 35.2904, coeff 74.74; lambert coeff 8; exposure 0.0390458; fresnel 1.33319; iridescent exp 1; global alpha 1; sizes middle 0.0536233, near 0.0772033, far 0.874062; near focus 6.12435 (dist 1.3193, pow 2.47206, darkness 6.24028, fuzziness 3.79); far focus 12.8327 (dist 3.54129, pow 1.83324, darkness 13.9); near align 0.722; size align 13.19; glare 0.159705, glare scale 5.44386, glare p1 0.99, p2 4.44. Draw size in a real frame: two particle draws of 12264 indices each. The particle vertex/fragment programs and `particles.elf` (`FW/particles.dis`) are not decoded yet.

### 2.5 FFD lattice generator programs (`ffd_shader0..3`, selected by `FFD SHADER`)

Each is a ~40 instruction fragment program rendered into a 128x1 RGBA32F target; the input texture `_UVW` is the lattice coordinate grid (texel t = w*32 + v*8 + u, with u in {0..0.875 step 0.125}, v and w in {0, 0.25, 0.5, 0.75}). Output .x = lattice x offset, .y = lattice y offset (z,w = 0). Uniforms: `_Time`, `_Param1` (= FFD PARAM 1 presumably). Literal constants (decoded floats):

- `ffd_shader1` (the one used by the normal scene; reads u and w): 0.25, 0.1, -0.000144269 (= -DAMPING * log2 e, an exp decay in time), 2, -0.5, 1.4427 (log2 e), 7.85 (2.5 pi), 2.5, -1.25, 0.2, 1, 0.833333 (1/1.2), 3, 1.3, 0.24, -72.1348 (= -50 log2 e, i.e. exp(-50 x^2)), 6.28, -0.15. Uses SIN, EX2, RCP, DP2. Shape: sum of damped sinusoids in time plus Gaussian bumps in u, final x = (u,w-dependent dot product) - 0.15.
- `ffd_shader0` (reads u,v): 0.2, 1.4427, 0.5, 2400 (time offset), 0.1, 20, 0.13, 15.7, -2, 0.833333, -14.427 (= -10 log2 e, exp(-10 x^2)), -72.1348, 0.8, 6.28, -0.15, 1.31.
- `ffd_shader2` (reads u): 7.85, -0.5, 1.4427, 2.5, -1.25, 0.2, 1, 2, -0.000144269, 3, 1.3, 0.24.
- `ffd_shader3` (reads u,v): 0.1, 20, 0.5, 1.4427, -14.427, -72.1348, 0.8, 6.28319, -0.15, 1.2.
- `ffd_alpha_blend` crossfades the lattice texture with the previous one (not decoded).

Not yet transcribed into maths; transcription by hand is about 40 instructions per shader (`FW/disasm_moyou.txt`, search for `ffd_shader1`). Observed lattice (capture 21266, texel layout above, v identical so shown for v=0), y component, rows = w index, columns = u index:

```
w=0: 0.8355 0.7493 0.2219 0.0671 0.5389 0.7518 1.3707 1.5161
w=1: 1.0121 0.9259 0.3985 0.2437 0.7155 0.9283 1.5473 1.6927
w=2: 1.0189 0.9327 0.4053 0.2505 0.7222 0.9351 1.5540 1.6995
w=3: 0.8423 0.7561 0.2287 0.0739 0.5457 0.7585 1.3775 1.5229
```
and the x component follows x_i = -0.15 + 0.025 i + 0.0203 i^2 for column i (all w rows equal).

## 3. Rendering pipeline of a real XMB frame (from capture 21266, 1920x1080, Vulkan)

Event numbers refer to RenderDoc events in that capture.

1. Events 30/36: background colour texture 64x32 RGBA16F from `back_colours0` (month and night palette textures, HSV hue rotation, time-of-day tanh/Gaussian curves around 6:00, 12:00, 18:00, UV warp) crossfaded with the previous texture.
2. Events 58/79: FFD lattice 128x1 RGBA32F from `ffd_shader*`, blended by `ffd_alpha_blend`.
3. Event 163: ribbon (35306 indices) rendered additively into an RG target. SPU spline FFD produces a 128x128 vertex grid (clip-space xyzw + normal); strips of 17/16 pairs with primitive restart. `lines1/lines2` VP/FP do the stripe/fresnel shading (fract(u * SPACING), fresnel LUT `freslut*.tga`, encode LUT); `LinesEdge` is a 3x3 Gaussian edge detector.
4. Event 205: composite: `L = R/32 + G*0.5`, `rgb = (L*tc3 + bg*tc2)*8`, then pre-exposure encode into RGBA8 with noise dither. Constants: fc0 = (0.25, 0.25), fc1 = (1/1920, 1/1080), fc2.x = 0.03125, fc3.x = 0.5, noise scales 0.125.
5. Events 218-548: HDR glare chain (decode, luminance, pyramid to 4x2, additive upsample, 256x144 streak chain), tone map `ToneApplyDisplay` (Glare*GlareWeight - noise*0.125).
6. Event 620: composite. Events 643/649: particles (two draws, 12264 indices each). Events 662-734: streak chain. Event 773: dialog blur. Events 778-861: UI.

### 3.1 Ribbon geometry facts established

- Mesh is a 128x128 grid, vertex = 8 floats big-endian (pos xyzw, normal xyz, pad), in `FW/rd_out/capA/e163_vs_buf0.bin`.
- Projection: `z_clip = 1.0002 * w - 0.20002` (standard GL perspective), so near = 0.1, far about 1000.5; `FOVY = 71.846` from BACKGROUND.mnu (aspect assumed 16:9; `P11 = 1/tan(fovy/2)`, `P00 = P11/aspect`).
- Normal = -cross(dP/di, dP/dj) of the clip-space xyz.
- Unprojected to view space the ribbon is a long thin twisted band: x in [-15.7, 16.7], y in [-1.30, 2.59], z in [-10.7, -4.0]; PCA singular values 8.53 / 1.09 / 0.58 (length about 32, width about 3). On screen it spans the full width between NDC y of about -0.3 and 0.4 (`FW/rd_out/mesh_render.png`; the blue/orange flip is back-face along the twist).
- The SPU job (`FW/spline.dis`) evaluates cubic B-spline basis functions (helpers at LS 0x3ad0, 0x3b20, 0x3b70, 0x3bb8) over lattice loads at 0x500/0x9d0/0xea0/0x5b0/0xa80/0xf50/0x660/0xb30/0x1000/0x210/0x6e0; the float kernel is about 150 float ops (clusters at disassembly lines 621-870, 917-1308, 1549-1755).
- Hypotheses already tested and REJECTED (regression R^2 of clip y at most 0.34): plain 2D B-spline surface of the 8x4 lattice (clamped or periodic, either index order); extruded 1D curve; circular cross-section; Euler-rotation camera from ANG (min extent stays about 3.0, inconclusive).

## 4. What is still unknown

1. Exact SPU lattice-to-mesh mapping and the input base mesh (`crd` array, likely in the PPU stream buffer; location/format not found). Without it the ribbon is a grey-box fit at best.
2. Camera construction from POS / ANG / ANG ROT / FOVY and the transform applied to the FFD output (FFD SCALE1/2, OFFSET).
3. `_Time` units for `ffd_shader*` and `back_colours*` (`_DayTime`, etc.).
4. Full `back_colours0` maths (about 538 instructions): month/night palette lookup, hue rotation, time-of-day curves, uv warp. Needs an NV40 FP emulator in scratch or an analytic fit from captures taken across months and times.
5. `lines1/lines2` shading constants as per-draw uniforms (they live in unsized UBO rings addressed through RPCS3's push-constant `draw_params_payload`; locate by value search of the big-endian ring buffers, never call `GetCBufferVariableContents` with a null buffer: it crashes qrenderdoc).
6. HDR glare constants usage, particle model (`particles_quads` VP/FP, `particles.elf`), PPU rope controller (`LinesController`, `LinesControllerQuin`).
7. How month and night colours must be reproduced analytically (do not embed the Sony palettes).

## 5. Code state in the repo

Nothing implemented. Existing code that the new Original renderer will replace or sit next to (read only so far):
`include/openxmb/xmb/procedural_wave.hpp`, `src/xmb/model/procedural_wave.cpp` (heuristic sampler), `src/render/components/procedural_wave_renderer.cppm`, `src/xmb/renderer/{captured_wave_renderer,monthly_background_renderer,original_renderer,wave_renderer,original_particles}.cppm`, `shaders/{procedural_wave,captured_wave,monthly_background,original,original_particles,wave}.{vert,frag}`, `src/xmb/presentation/background.cpp`, `include/openxmb/xmb/background.hpp`, `src/app/shell.cpp` (about lines 955-1175, background path), tests `tests/xmb/{background_tests,procedural_wave_tests,wave_data_tests,animation_clock_tests,visual_harness_tests}`, tools `tools/xmb/{capture_frame.ps1,capture_background_audit.ps1,scene_presets.json,compare_frames.py,run_visual_regression.ps1}`, thresholds `assets/xmb/manifests/visual-thresholds.json`.

Build and test: `build/native-c` in the worktree is configured and fully built at b75826d (settings as `C:/oxdev/OpenXMB-beta4-dev/build/native-c`). ctest needs the vcpkg `installed/x64-windows/bin` on PATH. Baseline: every test passes except `openxmb_document_tests` (Poppler missing locally, expected). OpenXMB headless capture: `tools/xmb/capture_frame.ps1` with `AUROREENGINE_HEADLESS=1`, `OPENXMB_FIXED_UNIX_SECONDS`, `OPENXMB_FIXED_WAVE_SECONDS`. Baseline Original capture is `FW/ox_caps/base1/root/root.png`.

## 6. Captures, comparison images, and how to reproduce

Private RPCS3: `<SCRATCH>/rpcs3_priv/xmbwave.exe` (copy of the RPCS3 exe renamed so it never collides with the owner's instance), `config/config.yml` (1920x1080, Renderdoc Compatibility Mode on), own `dev_flash`, partial `dev_hdd0`. Config key for time offsets: `Console time offset (s)` (private copy only). Backup of the owner config is in `FW/rpcs3_config_backup/`; the owner file was never edited.

Capture:
```
pwsh -NoProfile -File FW/run_priv.ps1            # launches RPCS3 under renderdoccmd, F12 saves a capture to FW/rd_caps/xmb_frame<N>.rdc
pwsh -NoProfile -File FW/sendkey.ps1 -Focus      # sends F12 to the xmbwave window
```
Analysis (headless qrenderdoc python replay, RenderDoc 1.36 under `<SCRATCH>/tools/renderdoc/RenderDoc_1.36_64`):
```
$env:RD_TAG='name'; pwsh -NoProfile -File FW/run_rd.ps1 -Script <abs path to FW/rd_*.py> -Cap <abs path .rdc> -TimeoutSec 270
```
Scripts: `rd_dump1.py` / `rd_dump2.py` (per-draw state, RT and texture PNGs, vertex/index buffers), `rd_texraw.py` (raw texel data), `rd_shaders.py` (SPIR-V per shader), `rd_wave.py` (compact per-frame extract: ribbon draw 35306 indices, 64x32 and 128x1 targets), `rd_bufs.py`/`rd_chunks.py`/`rd_push.py`/`rd_upd.py` (buffer ring spelunking). `rd_cb.py` crashes qrenderdoc, do not use. Scripts hardcode the scratch path in `sys.path` and `rd_common.OUT`.

Captures on disk: `xmb_frame21266.rdc` (good: Dec 5 about 02:58 console time, XMB at night, dialog on top, ribbon present), `xmb_frame8880.rdc` (empty frame). The later captures `86920`, `87187`, `87455`, `90834`, `91162`, `91854` contain NO ribbon: the private instance had fallen back to the "Press the PS button to use the controller" screen (and the last one is a failed 2 MB capture after a burst of 16 F12 presses triggered the RenderDoc bug reporter). Press the PS button (keyboard `Backspace`; Cross = `X`, Start = `Return`, see `rpcs3_priv/config/input_configs/global/Default.yml`) to get back to the XMB before capturing, and wait at least 10 s between F12 presses.

Images so far (no OpenXMB vs RPCS3 side-by-side yet): `FW/rd_out/capA/sheet1.png`, `sheet_tex.png`, `mesh_ndc.png`, `FW/rd_out/capA2/sheet2.png`, `FW/rd_out/mesh_render.png`, `FW/month_bg_sheet.png`, `FW/rpcs3_frames/*.png`.

Housekeeping state at pause: all private processes (xmbwave.exe, renderdoccmd.exe, qrenderdoc.exe) stopped. The owner's own RPCS3 instance (started 02:39 by another process) was not touched by me and was no longer running when checked. RenderDoc UI config (`%APPDATA%\qrenderdoc\UI.config`) has analytics and update checks switched off (harmless, left as is).

## 7. Ordered next steps

1. Relaunch the private RPCS3 (`run_priv.ps1`), press the PS button to reach the XMB, take single spaced captures; confirm the ribbon draw (35306 indices) exists with `rd_wave.py` (`meta.json` `ribbon_event`). Capture a short series a few seconds apart (for `_Time` units and lattice evolution) and, via `Console time offset (s)` in the PRIVATE config, a set across months and hours (at least 12 months x {04:00, 12:00, 19:00, 23:00} for the gradient fit; the owner-visible log timestamps give console time).
2. Hand-transcribe `ffd_shader1` (and `ffd_alpha_blend`) from `FW/disasm_moyou.txt` into Python, check it reproduces the captured 128x1 lattice (`FW/rd_out/capA2/raw/out_*_e79.bin`, `rt_e51/e63_128x1.bin` in `w*` dirs), and from two captures derive `_Time` units and whether `_Param1 = FFD PARAM 1`.
3. Decode lattice-to-mesh: finish the read of `FW/spline.dis` (basis helpers and lattice loads listed in 3.1) or locate the SPU job input base mesh in the stream buffer (search for a 128x128 regular grid, float triplets in [0,1] pattern) and fit; validate against `e163_vs_buf0.bin` (target: clip x,y,z,w R^2 above 0.999). Then derive the camera from POS/ANG/ANG ROT/FOVY by checking the unprojected mesh.
4. Transcribe `lines1`/`lines2` VP and FP (stripe, fresnel, encode) and the `freslut*.tga` role into own GLSL with an analytic fresnel curve (fit, do not embed LUTs); recover per-draw uniform values from the UBO ring dumps; render the ribbon RG target offline in Python first and compare with `capA/rt_*.png`.
5. Composite and tone map: implement constants from section 3 and HDR.mnu; verify the final RGBA8 against the capture numerically.
6. Background: emulate `back_colours0` (write an NV40 FP emulator in scratch or hand-transcribe), or fit an analytic palette model per month/night with the section 2.2 day/night curve parameters; check against the month sweep captures; keep the Sony palettes out of the repo.
7. Particles: decode `particles_quads` VP/FP and `particles.elf` enough to reproduce emission, motion and the spot-light shading from section 2.4.
8. Implement in OpenXMB as a new module (CPU or compute spline), keep original/classic/procedural switch, monthly/night/day, particles toggle, custom colour, overlay/blur path in `shell.cpp`, 60 fps; update `procedural_wave_tests`, `background_tests`, `visual-thresholds.json` deliberately with explanations; add `docs/development/firmware-wave.md` (short, parameters and model only).
9. Produce side-by-side PNGs (RPCS3 vs OpenXMB, same moment) plus numeric metrics in scratch, then the final report.
