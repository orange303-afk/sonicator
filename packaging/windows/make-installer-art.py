#!/usr/bin/env python3
"""Build the two WiX UI bitmaps from the installer artwork.

WiX fixes the sizes: the dialog image is 493 x 312 and the top banner is 493 x 58. Both files have
to be 24-bit BMP. The vertical poster is scaled to the dialog width and cropped from the top so its
logo stays visible; the banner continues the same surface and carries the square mark on the right,
which is where the standard MSI header puts it.

Usage:
  python make-installer-art.py --big resources/branding/installer-big.png \
      --square resources/branding/installer-square.png --out <staging>
"""

import argparse
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:
    raise SystemExit("Installer art needs Pillow: python -m pip install Pillow") from None

DIALOG_SIZE = (493, 312)
BANNER_SIZE = (493, 58)
# WiX paints the dialog text over the right part of the 493x312 background. The art therefore
# occupies the left 164-pixel strip and the rest stays light enough for the stock black text; the
# banner is the same light surface with the square mark at the right end.
STRIP_WIDTH = 164
SURFACE = (255, 255, 255)
MARK_SIZE = 46
MARK_MARGIN = 8


def cover(image, size, anchor="top"):
    """Scale to fill the box and crop the overflow, keeping the chosen edge."""
    target_w, target_h = size
    scale = max(target_w / image.width, target_h / image.height)
    resized = image.resize((round(image.width * scale), round(image.height * scale)), Image.LANCZOS)
    left = (resized.width - target_w) // 2
    top = 0 if anchor == "top" else (resized.height - target_h) // 2
    return resized.crop((left, top, left + target_w, top + target_h))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--big", required=True)
    parser.add_argument("--square", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    big = Image.open(args.big).convert("RGB")
    square = Image.open(args.square).convert("RGB")
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    dialog = Image.new("RGB", DIALOG_SIZE, SURFACE)
    dialog.paste(cover(big, (STRIP_WIDTH, DIALOG_SIZE[1]), anchor="top"), (0, 0))
    dialog.save(out / "installer-dialog.bmp", format="BMP")

    banner = Image.new("RGB", BANNER_SIZE, SURFACE)
    mark = square.resize((MARK_SIZE, MARK_SIZE), Image.LANCZOS)
    # The square sits on the same light surface; a rounded background keeps its corners from
    # reading as a pasted rectangle.
    surface = Image.new("RGB", (MARK_SIZE, MARK_SIZE), SURFACE)
    mask = Image.new("L", (MARK_SIZE, MARK_SIZE), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, MARK_SIZE - 1, MARK_SIZE - 1), radius=9, fill=255)
    surface.paste(mark, (0, 0), mask)
    banner.paste(surface, (BANNER_SIZE[0] - MARK_SIZE - MARK_MARGIN,
                           (BANNER_SIZE[1] - MARK_SIZE) // 2))
    banner.save(out / "installer-banner.bmp", format="BMP")

    for name in ("installer-dialog.bmp", "installer-banner.bmp"):
        path = out / name
        with Image.open(path) as check:
            if check.mode != "RGB":
                raise SystemExit(f"{path}: expected RGB, got {check.mode}")
        if path.stat().st_size == 0:
            raise SystemExit(f"{path}: empty")
    print(f"installer art: {out / 'installer-dialog.bmp'}, {out / 'installer-banner.bmp'}")


if __name__ == "__main__":
    main()
