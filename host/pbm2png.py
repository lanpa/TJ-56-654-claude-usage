#!/usr/bin/env python3
"""Convert the renderer's ASCII PBMs to x4 PNGs (lit pixel = white on black)
and write an index.html contact sheet. Standard library only."""
import html
import struct
import sys
import zlib
from pathlib import Path

SCALE = 4


def read_pbm(path):
    tokens = []
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0]
        tokens.extend(line.split())
    if tokens[0] != "P1":
        raise ValueError(f"{path}: not an ASCII PBM")
    w, h = int(tokens[1]), int(tokens[2])
    bits = "".join(tokens[3:])
    if len(bits) != w * h:
        raise ValueError(f"{path}: expected {w*h} pixels, got {len(bits)}")
    return w, h, [[bits[y * w + x] == "1" for x in range(w)] for y in range(h)]


def write_png(path, w, h, rows):
    W, H = w * SCALE, h * SCALE
    raw = bytearray()
    for y in range(H):
        raw.append(0)  # filter: none
        src = rows[y // SCALE]
        for x in range(W):
            raw.append(255 if src[x // SCALE] else 0)

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    path.write_bytes(png)


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "out")
    captions = dict(
        line.split("\t", 1) for line in (out / "captions.tsv").read_text().splitlines() if line
    )
    cards = []
    for pbm in sorted(out.glob("*.pbm")):
        w, h, rows = read_pbm(pbm)
        png = pbm.with_suffix(".png")
        write_png(png, w, h, rows)
        cap = html.escape(captions.get(pbm.stem, pbm.stem))
        cards.append(
            f'<figure><img src="{png.name}" width="{w*SCALE}" height="{h*SCALE}">'
            f"<figcaption><b>{html.escape(pbm.stem)}</b><br>{cap}</figcaption></figure>"
        )
    (out / "index.html").write_text(
        "<!doctype html><meta charset=utf-8><title>OLED screens</title>"
        "<style>body{background:#1b1b1f;color:#ddd;font:14px system-ui;margin:24px}"
        "main{display:flex;flex-wrap:wrap;gap:24px}figure{margin:0}"
        "img{image-rendering:pixelated;border:1px solid #444;display:block}"
        "figcaption{margin-top:6px;max-width:512px}</style>"
        f"<h1>OLED screens ({len(cards)} states, 128x64 at x{SCALE})</h1><main>"
        + "".join(cards)
        + "</main>"
    )
    print(f"wrote {len(cards)} PNGs + index.html in {out}/")


if __name__ == "__main__":
    main()
