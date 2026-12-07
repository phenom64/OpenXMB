#!/usr/bin/env python3
"""Bake true 3D tangent-space bevel normal maps for PS3 icons.qrc glass shading.

Encodes smooth cubic-bevel surface normals and silhouette coverage consumed by
shaders/firmware_glass_icon.frag (Sony icons_no_ss_no_shad.fpo chromatic
background refraction, dual Blinn-Phong specular, texenv.png reflection, and
exponential exposure tonemap):
  R = nx * 0.5 + 0.5  (+X right)
  G = ny * 0.5 + 0.5  (+Y up in right-handed view space)
  B = nz              (+Z toward viewer, in [0, 1])
  A = silhouette coverage
"""
from pathlib import Path
import argparse
import numpy as np
from PIL import Image

SIZE = 192

# Non-monochrome / full-color artwork directories must stay on the ordinary RGB
# image renderer (never baked as monochrome glass slabs).
EXCLUDED_TOP_DIRS = frozenset({
    'osk', 'system', 'vp', 'ip',
    'actions', 'branding', 'controller', 'services',
})


def box_blur(field: np.ndarray, radius: int, passes: int = 3) -> np.ndarray:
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


def bake(source: Path, target: Path) -> None:
    original = Image.open(source).convert('RGBA')
    scale = min(SIZE / original.width, SIZE / original.height)
    image = original.resize(
        (round(original.width * scale), round(original.height * scale)),
        Image.Resampling.BILINEAR,
    )
    canvas = Image.new('RGBA', (SIZE, SIZE))
    canvas.paste(image, ((SIZE - image.width) // 2, (SIZE - image.height) // 2))
    alpha = np.asarray(canvas.getchannel('A'), dtype=np.float32) / 255.0

    silhouette = np.argwhere(alpha > 0.15)
    glyph = max(8, int(np.ptp(silhouette, axis=0).max())) if silhouette.size else 8
    # Slightly wider multi-pass bevel radius for lush curved crystal refraction
    radius = max(2, int(np.floor(glyph * 0.042 + 0.5)))
    height = box_blur(alpha, radius, passes=3)
    padded = np.pad(height, 1, mode='edge')
    strength = 2.1 / max(0.05, 1.0 / (2 * radius + 1))
    nx = -(padded[1:-1, 2:] - padded[1:-1, :-2]) * 0.5 * strength
    ny_img = -(padded[2:, 1:-1] - padded[:-2, 1:-1]) * 0.5 * strength
    # Clamp radial slope below 0.96 so nz stays smooth and positive
    norm = np.maximum(1.0, np.hypot(nx, ny_img) / 0.96)
    nx = nx / norm
    ny = -ny_img / norm  # convert image-down +Y to 3D view-up +Y
    nz = np.sqrt(np.maximum(0.0, 1.0 - nx * nx - ny * ny))

    encoded_rgba = np.stack((
        nx * 0.5 + 0.5,
        ny * 0.5 + 0.5,
        nz,
        alpha,
    ), axis=2)
    encoded = np.floor(np.clip(encoded_rgba, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
    target.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(encoded).save(target, optimize=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets', type=Path, default=Path('assets/shell'))
    args = parser.parse_args()
    count = 0
    for source in sorted((args.assets / 'icons').rglob('*.png')):
        rel = source.relative_to(args.assets / 'icons')
        if rel.parts[0] in EXCLUDED_TOP_DIRS:
            continue
        bake(source, args.assets / 'normalmaps' / rel)
        count += 1
    print(f'Baked {count} 3D normal maps for icons.qrc glass refraction')


if __name__ == '__main__':
    main()
