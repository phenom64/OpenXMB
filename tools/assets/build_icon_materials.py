#!/usr/bin/env python3
"""Bake PS3 icons.qrc-accurate translucent glass icon materials (offline only).

Evaluates the dual-light diffuse, Blinn-Phong specular (SPEC1 POW=100,
SPEC2 POW=30), studio environment-map reflection (texenv.png), and exponential
exposure tonemap (1 - exp(-0.82 * E)) from Sony's icons.qrc (ICONS.mnu +
icons_no_ss_no_shad.fpo) into the RGBA material texture consumed by
image_renderer.glass.frag:
  R = tonemapped tinted body light
  G = tonemapped white specular + environment reflection delta
  B = glass opacity (translucent center, denser Fresnel bevel rim)
  A = silhouette coverage
"""
from pathlib import Path
import argparse
import math
import numpy as np
from PIL import Image

SIZE = 192

# Exact ICONS.mnu lighting & exposure constants (icons.qrc)
ATTN_DIFF = 2.0
ATTN_ENV = 0.74
ATTN_SPEC1 = 2.0
ATTN_SPEC2 = 2.0
SPEC1_POW = 100.0
SPEC2_POW = 30.0
LIT1_ANG_Z_DEG = 22.8
LIT1_ANG_X_DEG = -32.4
LIT2_ANG_Z_DEG = 60.0
LIT2_ANG_X_DEG = 135.0
AMB_RGB = (0.74, 0.80, 0.90)
AMB_LUM = 0.2126 * AMB_RGB[0] + 0.7152 * AMB_RGB[1] + 0.0722 * AMB_RGB[2]
EXPOSE = 0.82


def _light_dir(ang_x_deg: float, ang_z_deg: float) -> tuple[float, float, float]:
    ax = math.radians(ang_x_deg)
    az = math.radians(ang_z_deg)
    # Rotate +Z toward light by X then Z in right-handed view space (+X right, +Y up, +Z eye)
    lx = -math.sin(az) * math.sin(ax)
    ly = -math.cos(az) * math.sin(ax)
    lz = math.cos(ax)
    inv = 1.0 / math.sqrt(lx * lx + ly * ly + lz * lz)
    return (lx * inv, ly * inv, lz * inv)


def _halfway(light: tuple[float, float, float]) -> tuple[float, float, float]:
    hx, hy, hz = light[0], light[1], light[2] + 1.0
    inv = 1.0 / max(1e-6, math.sqrt(hx * hx + hy * hy + hz * hz))
    return (hx * inv, hy * inv, hz * inv)


L1 = _light_dir(LIT1_ANG_X_DEG, LIT1_ANG_Z_DEG)
L2 = _light_dir(LIT2_ANG_X_DEG, LIT2_ANG_Z_DEG)
H1 = _halfway(L1)
H2 = _halfway(L2)


def box_blur(field, radius, passes=3):
    width = 2 * radius + 1
    for _ in range(passes):
        for axis in (1, 0):
            padding = [(0, 0), (0, 0)]
            padding[axis] = (radius, radius)
            data = np.pad(field, padding, mode='edge')
            sums = np.cumsum(data, axis=axis, dtype=np.float64)
            padding[axis] = (1, 0)
            sums = np.pad(sums, padding, mode='constant')
            if axis == 1:
                field = ((sums[:, width:] - sums[:, :-width]) / width).astype(np.float32)
            else:
                field = ((sums[width:] - sums[:-width]) / width).astype(np.float32)
    return field


def load_env_luminance(assets_dir: Path) -> np.ndarray | None:
    env_path = assets_dir / 'materials' / 'texenv.png'
    if not env_path.is_file():
        return None
    env = np.asarray(Image.open(env_path).convert('RGB'), dtype=np.float32) / 255.0
    return (0.2126 * env[:, :, 0] + 0.7152 * env[:, :, 1] + 0.0722 * env[:, :, 2]).astype(np.float32)


def sample_bilinear(tex: np.ndarray, u: np.ndarray, v: np.ndarray) -> np.ndarray:
    h, w = tex.shape
    x = np.clip(u, 0.0, 1.0) * (w - 1)
    y = np.clip(v, 0.0, 1.0) * (h - 1)
    x0 = np.floor(x).astype(np.int32)
    y0 = np.floor(y).astype(np.int32)
    x1 = np.minimum(x0 + 1, w - 1)
    y1 = np.minimum(y0 + 1, h - 1)
    fx = x - x0
    fy = y - y0
    c00 = tex[y0, x0]
    c10 = tex[y0, x1]
    c01 = tex[y1, x0]
    c11 = tex[y1, x1]
    return (c00 * (1.0 - fx) + c10 * fx) * (1.0 - fy) + (c01 * (1.0 - fx) + c11 * fx) * fy


def bake(source: Path, target: Path, env_lum: np.ndarray | None = None):
    original = Image.open(source).convert('RGBA')
    scale = min(SIZE/original.width, SIZE/original.height)
    image = original.resize((round(original.width*scale), round(original.height*scale)), Image.Resampling.BILINEAR)
    canvas = Image.new('RGBA', (SIZE, SIZE))
    canvas.paste(image, ((SIZE-image.width)//2, (SIZE-image.height)//2))
    alpha = np.asarray(canvas.getchannel('A'), dtype=np.float32)/255
    silhouette = np.argwhere(alpha > 0.15)
    glyph = max(8, int(np.ptp(silhouette, axis=0).max())) if silhouette.size else 8
    radius = max(1, int(np.floor(glyph*0.028+0.5)))
    height = box_blur(alpha, radius, passes=3)
    padded = np.pad(height, 1, mode='edge')
    strength = 1.65/max(0.05, 1/(2*radius+1))
    nx = -(padded[1:-1, 2:] - padded[1:-1, :-2])*0.5*strength
    ny_img = -(padded[2:, 1:-1] - padded[:-2, 1:-1])*0.5*strength
    norm = np.maximum(1, np.hypot(nx, ny_img)/0.97)
    nx, ny_img = nx/norm, ny_img/norm
    # Convert image-down +Y to right-handed 3D view-up +Y for light dot products
    ny = -ny_img
    nz = np.sqrt(np.maximum(0, 1 - nx*nx - ny*ny))
    rim = (1.0 - nz) ** 2

    # Dual-light diffuse + ambient body energy (ICONS.mnu)
    ndotl1 = np.maximum(0.0, nx * L1[0] + ny * L1[1] + nz * L1[2])
    ndotl2 = np.maximum(0.0, nx * L2[0] + ny * L2[1] + nz * L2[2])
    diff = 0.65 * ATTN_DIFF * (ndotl1 + 0.85 * ndotl2)
    e_body = AMB_LUM * 0.72 + diff

    # Dual Blinn-Phong specular (SPEC1 POW=100 upper-right key, SPEC2 POW=30 lower-left rim)
    ndoth1 = np.maximum(0.0, nx * H1[0] + ny * H1[1] + nz * H1[2])
    ndoth2 = np.maximum(0.0, nx * H2[0] + ny * H2[1] + nz * H2[2])
    spec1 = ATTN_SPEC1 * (ndoth1 ** SPEC1_POW)
    spec2 = ATTN_SPEC2 * (ndoth2 ** SPEC2_POW)

    # Studio environment reflection R = reflect(-V, N) with V = (0, 0, 1)
    rx = 2.0 * nz * nx
    ry = 2.0 * nz * ny
    if env_lum is not None:
        env_sample = sample_bilinear(env_lum, rx * 0.5 + 0.5, 0.5 - ry * 0.5)
    else:
        env_sample = np.full_like(nz, 0.34)
    env_term = env_sample * ATTN_ENV * (0.10 + 0.90 * rim)

    e_gloss = 0.55 * spec1 + 0.35 * spec2 + env_term

    # Sony icons_no_ss_no_shad.fpo exponential exposure tonemap: 1 - exp(-EXPOSE * E)
    lit = 1.0 - np.exp(-EXPOSE * e_body)
    total = 1.0 - np.exp(-EXPOSE * (e_body + e_gloss))
    gloss = np.clip(total - lit, 0.0, 1.0)
    opacity = np.clip(0.42 + 0.48 * rim + 0.18 * gloss, 0.0, 1.0)

    material = np.stack((lit, gloss, opacity, alpha), axis=2)
    encoded = np.floor(np.clip(material, 0, 1)*255+0.5).astype(np.uint8)
    target.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(encoded).save(target, optimize=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets', type=Path, default=Path('assets/shell'))
    args = parser.parse_args()
    env_lum = load_env_luminance(args.assets)
    count = 0
    for source in sorted((args.assets/'icons').rglob('*.png')):
        # Flat controls and format badges stay on the ordinary image path.
        if source.relative_to(args.assets/'icons').parts[0] in ('osk', 'system', 'vp', 'ip'):
            continue
        bake(source, args.assets/'normalmaps'/source.relative_to(args.assets/'icons'), env_lum)
        count += 1
    print(f'Baked {count} icon materials (env_map={"yes" if env_lum is not None else "no"})')


if __name__ == '__main__':
    main()
