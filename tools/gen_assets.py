#!/usr/bin/env python3
"""Generate the 3DS texture atlases and C headers.

Run from the project root:  python tools/gen_assets.py
Requires Pillow and tex3ds (devkitPro).
"""
from __future__ import annotations

import os
import struct
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
GFX = ROOT / "gfx"
SRC = ROOT / "source"
TEX3DS = Path(r"D:\msys64\opt\devkitpro\tools\bin\tex3ds.exe")
FONT_PATH = ASSETS / "OpenSans-SemiBold.ttf"

PIECE_ORDER = [
    ("wK", "WK"), ("wQ", "WQ"), ("wR", "WR"), ("wB", "WB"), ("wN", "WN"), ("wP", "WP"),
    ("bK", "BK"), ("bQ", "BQ"), ("bR", "BR"), ("bB", "BB"), ("bN", "BN"), ("bP", "BP"),
]

# ASCII, Cyrillic and a few UI symbols.  Missing glyphs are skipped.
CHARSET = [chr(c) for c in range(32, 127)]
CHARSET += ["Ё", "ё"]
CHARSET += [chr(c) for c in range(0x0410, 0x0450)]
# Ukrainian letters outside the Russian Cyrillic block.
CHARSET += ["Є", "є", "І", "і", "Ї", "ї", "Ґ", "ґ"]
CHARSET += ["←", "↑", "→", "↓", "×", "✓", "●", "○", "…", "«", "»", "–", "—", "₽",
            "•", "·"]


def c_array(data: bytes, name: str) -> str:
    lines = [f"static const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i:i + 16])
        lines.append("    " + chunk + ",")
    lines.append("};")
    lines.append(f"static const unsigned int {name}_size = sizeof({name});")
    return "\n".join(lines)


def run_tex3ds(png: Path, out: Path) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(TEX3DS), "-f", "rgba8888", "-z", "auto", "-o", str(out), str(png)]
    subprocess.run(cmd, check=True)


def make_pieces() -> list[tuple[int, int, int, int]]:
    cell = 64
    pad = 2
    stride = cell + pad * 2
    width, height = 512, 256
    atlas = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    rects = []
    for i, (short, _) in enumerate(PIECE_ORDER):
        col = i % 6
        row = i // 6
        x = col * stride + pad
        y = row * stride + pad
        piece = Image.open(ASSETS / "pieces" / f"{short}.png").convert("RGBA")
        piece = piece.resize((cell, cell), Image.Resampling.LANCZOS)
        atlas.alpha_composite(piece, (x, y))
        rects.append((x, y, cell, cell))
    atlas.save(GFX / "pieces.png")
    run_tex3ds(GFX / "pieces.png", GFX / "pieces.t3x")
    return rects


def make_font() -> tuple[list[tuple[int, int, int, int, int, int, int]], int, int, int]:
    size = 24
    font = ImageFont.truetype(str(FONT_PATH), size)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent
    atlas_w, atlas_h = 256, 512
    atlas = Image.new("RGBA", (atlas_w, atlas_h), (255, 255, 255, 0))
    draw = ImageDraw.Draw(atlas)

    entries = []
    x, y, row_h = 1, 1, 0
    seen = set()
    for ch in CHARSET:
        cp = ord(ch)
        if cp in seen:
            continue
        seen.add(cp)
        try:
            bbox = font.getbbox(ch)
            advance = int(round(font.getlength(ch)))
        except Exception:
            continue
        w = bbox[2] - bbox[0]
        h = bbox[3] - bbox[1]
        if w <= 0 or h <= 0:
            if cp == 32:
                entries.append((cp, 0, 0, 0, 0, 0, 0, advance))
            continue
        if x + w + 1 > atlas_w:
            x = 1
            y += row_h + 1
            row_h = 0
        if y + h + 1 > atlas_h:
            raise RuntimeError(f"font atlas overflow at {ch!r}")
        draw.text((x - bbox[0], y - bbox[1]), ch, font=font, fill=(255, 255, 255, 255))
        entries.append((cp, x, y, w, h, bbox[0], bbox[1], advance))
        x += w + 1
        row_h = max(row_h, h)

    entries.sort(key=lambda e: e[0])
    atlas.save(GFX / "font.png")
    run_tex3ds(GFX / "font.png", GFX / "font.t3x")
    return entries, atlas_w, atlas_h, line_height


def make_icon() -> None:
    icon = Image.new("RGBA", (48, 48), (0, 0, 0, 0))
    d = ImageDraw.Draw(icon)
    d.rounded_rectangle((0, 0, 47, 47), radius=9, fill=(24, 26, 34, 255))
    for row in range(4):
        for col in range(4):
            if (row + col) & 1:
                d.rectangle((4 + col * 10, 4 + row * 10, 13 + col * 10, 13 + row * 10),
                            fill=(42, 46, 58, 255))
    knight = Image.open(ASSETS / "pieces" / "wN.png").convert("RGBA").resize((40, 40), Image.Resampling.LANCZOS)
    icon.alpha_composite(knight, (4, 5))
    d.ellipse((37, 37, 44, 44), fill=(122, 204, 94, 255))
    icon.save(ROOT / "icon.png")


def make_banner() -> None:
    banner = Image.new("RGB", (256, 128), (20, 22, 29))
    d = ImageDraw.Draw(banner)
    for row in range(8):
        for col in range(16):
            if (row + col) & 1:
                d.rectangle((col * 16, row * 16, col * 16 + 15, row * 16 + 15), fill=(28, 31, 41))
    overlay = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    od.rectangle((0, 30, 255, 98), fill=(16, 18, 24, 220))
    banner = Image.alpha_composite(banner.convert("RGBA"), overlay)
    d = ImageDraw.Draw(banner)
    title_font = ImageFont.truetype(str(FONT_PATH), 30)
    sub_font = ImageFont.truetype(str(FONT_PATH), 13)
    d.text((128, 62), "Lichess 3DS", font=title_font, fill=(245, 245, 250), anchor="mm")
    d.text((128, 86), "online chess for old & new Nintendo 3DS", font=sub_font, fill=(150, 220, 130), anchor="mm")
    knight = Image.open(ASSETS / "pieces" / "wN.png").convert("RGBA").resize((34, 34), Image.Resampling.LANCZOS)
    banner.alpha_composite(knight, (14, 47))
    banner.alpha_composite(knight, (208, 47))
    banner.convert("RGB").save(GFX / "banner.png")


def write_pieces_header(rects: list[tuple[int, int, int, int]]) -> None:
    data = (GFX / "pieces.t3x").read_bytes()
    lines = [
        "/* Generated by tools/gen_assets.py. Do not edit. */",
        "#pragma once",
        "",
        c_array(data, "pieces_t3x"),
        "",
        "#define PIECE_ATLAS_W 512",
        "#define PIECE_ATLAS_H 256",
        "/* x, y, w, h in the atlas, in the order WK WQ WR WB WN WP BK BQ BR BB BN BP */",
        "static const short pieces_rect[12][4] = {",
    ]
    for r in rects:
        lines.append("    {%d, %d, %d, %d}," % r)
    lines += ["};", ""]
    (SRC / "assets_pieces.h").write_text("\n".join(lines), encoding="utf-8")


def write_font_header(entries, atlas_w: int, atlas_h: int, line_height: int) -> None:
    data = (GFX / "font.t3x").read_bytes()
    lines = [
        "/* Generated by tools/gen_assets.py. Do not edit. */",
        "#pragma once",
        "",
        c_array(data, "font_t3x"),
        "",
        f"#define FONT_ATLAS_W {atlas_w}",
        f"#define FONT_ATLAS_H {atlas_h}",
        f"#define FONT_LINE_HEIGHT {line_height}",
        "",
        "typedef struct {",
        "    unsigned short codepoint;",
        "    short x, y, w, h;",
        "    short bearing_x, bearing_y;",
        "    unsigned short advance;",
        "} FontGlyphDef;",
        "",
        f"static const FontGlyphDef font_glyphs[{len(entries)}] = {{",
    ]
    for cp, x, y, w, h, bx, by, adv in entries:
        lines.append("    {%d, %d, %d, %d, %d, %d, %d, %d}," % (cp, x, y, w, h, bx, by, adv))
    lines += ["};", ""]
    (SRC / "assets_font.h").write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    GFX.mkdir(parents=True, exist_ok=True)
    SRC.mkdir(parents=True, exist_ok=True)
    if not FONT_PATH.exists():
        print("Missing assets/OpenSans-SemiBold.ttf", file=sys.stderr)
        return 1
    rects = make_pieces()
    entries, aw, ah, line_height = make_font()
    make_icon()
    make_banner()
    write_pieces_header(rects)
    write_font_header(entries, aw, ah, line_height)
    print(f"pieces: {len(rects)} sprites; font: {len(entries)} glyphs, "
          f"atlas {aw}x{ah}, line height {line_height}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
