#!/usr/bin/env python3
"""Pillow reference converter for OSPTEK EPD037A02, for Mac/PC.
Adapted from OSPTEK's epd_e6_720x480_display_image.py (CC BY 4.0),
https://gitee.com/osptek/display-epd-3.7inch-480x720 .
Changes: configurable file paths/rotation/dither and optional HTTP upload;
hardware-specific Raspberry Pi GPIO/SPI code is omitted.
"""
import argparse
from pathlib import Path
from urllib.request import Request, urlopen
from PIL import Image, ImageOps

SIZE = (720, 480)
PALETTE = [(0, 0, 0), (255, 255, 255), (255, 230, 0),
           (220, 20, 20), (20, 80, 220), (20, 160, 60)]
CODES = (0, 1, 2, 3, 5, 6)

def convert(path, mode="photo", fit="fill", rotation=None):
    with Image.open(path) as raw:
        src = ImageOps.exif_transpose(raw)
        if src.mode in ("RGBA", "LA") or "transparency" in src.info:
            rgba = src.convert("RGBA")
            rgb = Image.alpha_composite(Image.new("RGBA", rgba.size, (255, 255, 255, 255)), rgba).convert("RGB")
        else:
            rgb = src.convert("RGB")
    cw = rotation if rotation is not None else (90 if rgb.height > rgb.width else 0)
    if cw:
        rgb = rgb.rotate((360 - cw) % 360, expand=True)
    if fit == "fit":
        canvas = ImageOps.pad(rgb, SIZE, method=Image.Resampling.LANCZOS, color=(255,255,255))
    elif fit == "stretch":
        canvas = rgb.resize(SIZE, resample=Image.Resampling.LANCZOS)
    else:
        canvas = ImageOps.fit(rgb, SIZE, method=Image.Resampling.LANCZOS)
    palette = Image.new("P", (6, 1))
    palette.putpalette([c for color in PALETTE for c in color] + [255,255,255] * 250)
    quantized = canvas.quantize(palette=palette, dither=Image.Dither.FLOYDSTEINBERG if mode == "photo" else Image.Dither.NONE)
    indices = quantized.tobytes()
    packed = bytes((CODES[min(a,5)] << 4) | CODES[min(b,5)] for a,b in zip(indices[::2], indices[1::2]))
    assert len(packed) == 172800
    return packed, quantized.convert("RGB")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--mode", choices=("photo","none"), default="photo")
    parser.add_argument("--fit", choices=("fill","fit","stretch"), default="fill")
    parser.add_argument("--rotation", type=int, choices=(0,90,180,270))
    parser.add_argument("--output", type=Path, default=Path("epd_official.bin"))
    parser.add_argument("--preview", type=Path, default=Path("epd_official_preview.png"))
    parser.add_argument("--upload", action="store_true", help="Send to EPD-Photo at 192.168.4.1 after conversion")
    args = parser.parse_args()
    packed, preview = convert(args.image, args.mode, args.fit, args.rotation)
    args.output.write_bytes(packed)
    preview.save(args.preview)
    print(f"Saved {args.output} ({len(packed)} bytes) and {args.preview}")
    if args.upload:
        req = Request("http://192.168.4.1/upload", data=packed, headers={"Content-Type":"application/octet-stream"}, method="POST")
        with urlopen(req, timeout=45) as response:
            print(f"{response.status}: {response.read().decode('utf-8', 'replace')}")

if __name__ == "__main__":
    main()
