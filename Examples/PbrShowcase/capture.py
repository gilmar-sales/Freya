#!/usr/bin/env python3
"""Captures and compares the PbrShowcase scenes (needs Pillow).

capture.py render <example build dir> <out dir>
capture.py compare <before dir> <after dir> <out dir>
"""

import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw


def render(build: Path, out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    exe = build.resolve() / "PbrShowcase"
    listing = subprocess.run(
        [exe, "--list"], cwd=build, check=True, capture_output=True, text=True
    ).stdout
    for scene in (line.split()[0] for line in listing.splitlines()):
        ppm = out.resolve() / f"{scene}.ppm"
        subprocess.run(
            [exe, scene, ppm],
            cwd=build,
            check=True,
            stdout=subprocess.DEVNULL,
            timeout=300,
        )
        Image.open(ppm).save(out / f"{scene}.png")
        ppm.unlink()
        print(scene)


def compare(before: Path, after: Path, out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    for first in sorted(before.glob("*.png")):
        a = Image.open(first).convert("RGB")
        b = Image.open(after / first.name).convert("RGB")
        diff = ImageChops.difference(a, b)
        r, g, bl = diff.split()
        peak = ImageChops.lighter(ImageChops.lighter(r, g), bl)
        changed = sum(peak.histogram()[3:])
        print(f"{first.stem}: {100 * changed / (a.width * a.height):.1f}% "
              "of pixels changed")
        w, h = a.width // 2, a.height // 2
        sheet = Image.new("RGB", (w * 2, h))
        sheet.paste(a.resize((w, h)), (0, 0))
        sheet.paste(b.resize((w, h)), (w, 0))
        draw = ImageDraw.Draw(sheet)
        draw.line([(w, 0), (w, h)], fill=(255, 255, 255), width=2)
        draw.text((8, 8), f"{first.stem}: before", fill=(255, 255, 0))
        draw.text((w + 8, 8), f"{first.stem}: after", fill=(255, 255, 0))
        sheet.save(out / first.name)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "render":
        render(Path(sys.argv[2]), Path(sys.argv[3]))
    elif len(sys.argv) == 5 and sys.argv[1] == "compare":
        compare(*map(Path, sys.argv[2:]))
    else:
        sys.exit(__doc__)
