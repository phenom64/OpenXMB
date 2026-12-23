# Firmware-Accurate "Original" Wave Architecture

This document summarizes the mathematical model and Vulkan pipeline implemented for OpenXMB's "Original" XMB background (`include/openxmb/xmb/firmware_wave.hpp`, `src/xmb/model/firmware_wave.cpp`, `src/xmb/model/firmware_palettes.cpp`, `src/xmb/renderer/firmware_wave_renderer.cppm`, and `shaders/firmware_*.{vert,frag}`).

## 1. Scene Schedule & Parameters

Parameters follow a 4-way 6-hour piecewise-linear interpolation across the console clock:

- `00:00` **night** (`EXPOSURE=1.41`, `WHITE=0.999878`, `GLARE=1.33`, `THRESH=0.699812`, `BRIGHTNESS=0.9`, `FRESNEL=0.52`, `ANG ROT=10.0°`, `FFD SCALE2=(3.2, 1.2, 3.0)`)
- `06:00` **dawn (`yoake`)** (`EXPOSURE=1.10`, `WHITE=0.999878`, `GLARE=1.50`, `THRESH=0.80`, `BRIGHTNESS=1.12108`, `FRESNEL=0.463044`, `ANG ROT=18.1208°`, `FFD SCALE2=(3.2, 1.27473, 2.88939)`)
- `12:00` **day** (`EXPOSURE=1.05`, `WHITE=0.899181`, `GLARE=1.10245`, `THRESH=0.738857`, `BRIGHTNESS=0.701917`, `FRESNEL=0.638971`, `ANG ROT=18.1208°`, `FFD SCALE2=(3.2, 1.27579, 2.88782)`)
- `18:00` **dusk (`higure`)** (`EXPOSURE=1.20`, `WHITE=0.999878`, `GLARE=1.10`, `THRESH=0.80`, `BRIGHTNESS=1.06`, `FRESNEL=0.501002`, `ANG ROT=18.1208°`, `FFD SCALE2=(3.2, 1.2, 3.0)`)

Constant ribbon geometry parameters: `LENGTH=0.306001`, `TENSION=0.25`, `DAMPING=0.0001`, `THINNESS=1.0`, `PERTURBATION=0.1`, `TIMESTEP=2.0` (`dt = 0.001 * TIMESTEP` per 60 Hz tick), `POS=(-8.2, -1.08844, -6.40287)`, `ANG=(-0.994157, 0.0867576, 0.065364)`, `END=(3.0, 0.4, 0.2)`, `FFD SCALE1=(5.67726, 1.00077, 1.0)`, `FFD OFFSET=(0, -0.469999, 0)`.

## 2. Geometry Pipeline (CPU Deterministic Simulation)

1. **FFD Lattice (`8×4×4` → `11×7×7`):** Evaluates the damped sinusoid + Gaussian bump + `w`-wave FFD lattice at `u ∈ {0..0.875}`, `v, w ∈ {0..0.75}`, then applies clamped boundary padding (`pad_low = 1, pad_high = 2`) into an `11×7×7` control volume.
2. **`19×19` Cloth Sheet:** Each 60 Hz tick pulls every point towards its neighbours (rest `LENGTH`, stiffness `TENSION`) and second neighbours (rest `2×LENGTH`, stiffness `10×TENSION`) along both axes, adds `PERTURBATION`-scaled noise, then moves with `dt = 0.0001 * TIMESTEP` and loses `DAMPING * TIMESTEP` of its speed. Column `b = 0` is pushed outwards; column `b = 18` is driven to `(0, END.y * (0.5 + 0.5 sin 11φ), END.z * (0.5 + 0.5 cos 15φ))` with `φ = a/19 + phase`. It is drawn between its last two ticks, so it moves evenly at any frame rate.
   - **Start:** `src/xmb/model/firmware_sheet.hpp` holds the sheet after ageing a flat 4×4 one at `z = -3` for 14,000 ticks (day scene, `TIMESTEP = 4`, noise seed `183 × 1000003`). Younger sheets still have creases. The seed was chosen by comparing the Prototype coldboot and the music scene with reference footage. It is stored because rounding differs between compilers, and 14,000 ticks turn that into different folds.
   - **Coldboot** calls `restart()` on its first frame, so every boot opens on the same folds. Without it, the folds depended on how long the app took to load.
   - **Gather (`FFD PARAM 1`):** with `d = max(x - PARAM1, 0)` and `s = 1 - min(d/5, 1)`, `y` and `z` are scaled by `1.3 - s²(3 - 2s) cos(πd/2)`. Raising `PARAM1` closes the folds into a strand; lowering it opens them.
   - **Lattice clock:** wraps at 100 and crossfades the old and new lattice over 200 ticks, so there is no seam after about 13 minutes.
   - **Stalls:** a long frame advances the wave by at most 0.5 s. It is never restarted unless time runs backwards.
3. **3D Cubic B-Spline FFD & Camera:** Each control point `P_in` is normalized by `(P_in - FFD_OFFSET) / FFD_SCALE1`, deformed by the `11×7×7` tricubic uniform B-spline volume, scaled by `FFD_SCALE1 * FFD_SCALE2`, and transformed by `MVP = P(fovy = 53.0°, near = 0.1, far = 1000.1) * Translate(0, 0, -2) * Translate(POS) * RotateAxisAngle(ANG_ROT, ANG)`.
4. **Surface Evaluation (`128×128`):** Evaluates `16×16` bicubic uniform B-spline patches (`8×8` vertices/patch at knot samples `t(s) = 16s / 127`) with analytical partial derivatives `norm = cross(dP/dr, dP/dc)` and edge fade `oldcrd = (r/127, fade(r) * fade(c))`, indexed as 8 tiled triangle strips (`35,306` uint32 indices with `0xFFFFFFFF` primitive restart).

### Music

The `music_1` scene reacts to the song through brightness, glare and particle glints only. The beat never touches `FFD SCALE2`, `TIMESTEP` or `PERTURBATION`: scaling the lattice moves the whole ribbon at once, which reads as flicker. The console never does it. The console's own ribbon starts loose and settles into a tighter braid within a few minutes; ours starts settled.

### Intros share the home wave

The coldboot and gameboot scenes never swap in a wave of their own. `lerp_scene` blends light and colour on each cue; `lerp_shape` blends the camera, cloth and lattice settings separately, as one slow move. Keep them apart: moving the shape on a light cue makes the wave lurch.

The Prototype 0.90 scenes use the preset values as they are, with five adjustments chosen by eye or from footage rather than derived:

- `MIPMAP BIAS` is scaled by 2/3 (`kPrototypeWidth`). At the literal value the folds draw as thin wires.
- Coldboot opens with `FFD PARAM 1` at 1.4 (`kColdbootGather`) until `gameboot4` takes over. The presets' 3 to 4 closes every sheet into one line, about 2% of the screen high; the footage shows separate strands across 12 to 16%.
- Coldboot adds up to 40% `GLARE LEVEL` between 0.6 and 2.5 s for the glow at the right edge.
- The gameboot burst doubles `BRIGHTNESS` and adds 20% `GLARE LEVEL` as it peaks. Otherwise the fireball only appears when folds happen to cross.
- The gameboot strand runs off the right edge between 2.95 and 3.4 s (`POS` x), so the launch ends on black. In the mod it stops as a thin line.

Dismissing the photosensitivity warning brings the light and the menu forward, but the wave's shape stays on its own clock (`BootSample::shape_seconds`). Otherwise the wave jumps by up to 8 seconds in one frame.

A launch waits until black has been drawn (`gameboot_overlay::ready_for_handoff`). Starting a process can stall the shell, which leaves the previous frame on screen.

Two extra lattices shape them: `prototype_surge` (`FFD SHADER 2`) for the red swell and `prototype_twist` (`FFD SHADER 1`) for the later strands.

`openxmb_firmware_wave_tests` runs both hand-overs at 60 Hz and fails if the wave moves more than 1 px per frame (at 1080p) or changes speed abruptly.

## 3. Multi-Pass Vulkan Pipeline

1. **Background (`64×32 RGBA16F`, `firmware_bg.frag`):** Evaluates all 12 monthly day and night palettes from a 6×6 tensor-product Chebyshev polynomial basis (`firmware_palettes.cpp`, mean RMSE `0.59 LSB`, zero embedded textures), applying quintic 64×32 UV warp, dual-Gaussian sun/moon glow, sunrise/sunset tanh boxcars, unclamped-S HSV modulation + `[0,1]` clamp, vertical month-transition sigmoid, and day/night blend (`NIGHT BLEND`, `NIGHT2DAY`, `DAY2NIGHT`, `DAYSPREAD`, `NIGHT WHIT BIAS`). Custom theme colours route through the same lighting and tone-map path.
2. **Ribbon Accumulation (`full-res R16F`, `firmware_ribbon.{vert,frag}`):** Additive `ONE + ONE`, cull NONE, depth OFF. Evaluates grazing-angle foreshortening `r0w = |E·N| * |N| / |P| * MIPMAP_BIAS`, analytic error-function Fresnel rim profile, and column-0 stripe profile (`THINNESS = 1.0`), capped at `0.5` per fragment.
3. **Composite & Pre-Expose (`full-res RGBA8`, `firmware_composite.frag`):** 4-tap bicubic upsample of the 64×32 background combined with ribbon luminance (`C = L * hgrad + bg * vgrad`), half-texel black-level shift `c_eff = clamp((C * 8 - 0.5) / 127, 0, 1) * 16`, Extended Reinhard `T(v) = v(1 + v / W^2) / (1 + v)`, glare alpha `A = (Tmax - THRESH) * max(1, Tmax) / 8`, and 3-bit sub-LSB dither.
4. **HDR Glare (`firmware_glare_{pre,blur,acc}.frag`):** Extracts `rgb * a * 8` (`128×540` → 6-mip pyramid `128×64` down to `4×2`), runs separable 15-tap per-channel RGB Gaussian blurs (`GAUSSIAN RAD R/G/B`), and additively accumulates all 6 mips weighted by `GLARE LEVEL²` over the sum of the `GLARE SUM POW` powers. The downsample averages 4 taps across and 8 rows down, because single samples of a thin fold blink as it moves.
5. **Present & Two-Pass Bokeh Particles (inside `backgroundRenderPass`):** `firmware_present.frag` adds `max(glare - n3 * 0.125, 0)` onto the scene (with startup boot exposure handoff), followed by two additive particle passes (`firmware_particles.{vert,frag}`): Pass 1 depth-of-field bokeh discs (`particles_quads` model with Lambert + specular + procedural pastel iridescent texture) and Pass 2 specular glare halos (`particles_second` model), driven by a 2,044-particle deterministic Park-Miller LCG physics simulation (`PARTICLES.mnu` constants).
