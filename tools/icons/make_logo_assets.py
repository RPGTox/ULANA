"""Generate ULANA's branding assets from the logo art in assets/branding (developer tool, plain
Python, no dependency).

Writes:
  - src/app/resources/win32/ulana.ico      application icon (exe, window): 16-256 px
  - src/app/resources/win32/{idle,connected,conversation,error}.ico
                                           tray icons: the logo with a small state dot (none when idle)
  - images/ulana_wordmark.tga              the "ULANA" wordmark for the settings window header,
                                           transparent margins trimmed, 256 px tall, 32-bit
                                           uncompressed TGA (ULANA scales it to the exact size)

Inputs: assets/branding/logo_256.png and logo_with_text.png (8-bit RGBA PNG).
Usage: python -I tools/icons/make_logo_assets.py
"""
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BRANDING = ROOT / "assets" / "branding"
WIN32 = ROOT / "src" / "app" / "resources" / "win32"
IMAGES = ROOT / "images"

STATE_DOTS = {
    "idle": None,
    "connected": (0x2E, 0xC0, 0x5A),
    "conversation": (0x3D, 0x9B, 0xFF),
    "error": (0xE5, 0x3E, 0x2E),
}


# --- PNG (8-bit RGBA, non-interlaced) -----------------------------------------------------------
def read_png(path):
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            w, h, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            assert depth == 8 and color == 6 and interlace == 0, f"{path}: needs 8-bit RGBA, not interlaced"
        elif kind == b"IDAT":
            idat += body
        pos += 12 + length
    raw = zlib.decompress(idat)
    stride = w * 4
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - 4] if x >= 4 else 0
            b = prev[x]
            c = prev[x - 4] if x >= 4 else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return w, h, rows


def write_png(w, h, rgba_rows):
    raw = b"".join(b"\x00" + bytes(r) for r in rgba_rows)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


# --- images as premultiplied float RGBA rows -----------------------------------------------------
def to_premul(rows):
    out = []
    for r in rows:
        line = []
        for x in range(0, len(r), 4):
            a = r[x + 3] / 255.0
            line.append((r[x] * a, r[x + 1] * a, r[x + 2] * a, a * 255.0))
        out.append(line)
    return out


def to_bytes(img):
    rows = []
    for line in img:
        r = bytearray()
        for (pr, pg, pb, pa) in line:
            a = max(0.0, min(255.0, pa))
            k = 255.0 / a if a > 0 else 0.0
            r += bytes((min(255, round(pr * k)), min(255, round(pg * k)), min(255, round(pb * k)), round(a)))
        rows.append(r)
    return rows


def resample_1d(src, n):
    """Area-average resampling of a list of RGBA tuples to n samples."""
    m = len(src)
    out, scale = [], m / n
    for i in range(n):
        lo, hi = i * scale, (i + 1) * scale
        acc, wsum = [0.0, 0.0, 0.0, 0.0], 0.0
        j = int(lo)
        while j < hi and j < m:
            wgt = min(hi, j + 1) - max(lo, j)
            if wgt > 0:
                p = src[j]
                for k in range(4):
                    acc[k] += p[k] * wgt
                wsum += wgt
            j += 1
        out.append(tuple(a / wsum for a in acc) if wsum else (0.0, 0.0, 0.0, 0.0))
    return out


def resize(img, w, h):
    rows = [resample_1d(line, w) for line in img]
    cols = [resample_1d([rows[y][x] for y in range(len(rows))], h) for x in range(w)]
    return [[cols[x][y] for x in range(w)] for y in range(h)]


def trim(img, threshold=24):
    """Crops transparent margins (alpha below threshold: the cut-out halo specks)."""
    h, w = len(img), len(img[0])
    ys = [y for y in range(h) if any(p[3] >= threshold for p in img[y])]
    xs = [x for x in range(w) if any(img[y][x][3] >= threshold for y in ys)]
    y0, y1, x0, x1 = ys[0], ys[-1] + 1, xs[0], xs[-1] + 1
    return [line[x0:x1] for line in img[y0:y1]]


def add_dot(img, color):
    """A state dot with a dark ring in the bottom-right corner (tray icons)."""
    n = len(img)
    r = n * 0.22
    cx = cy = n - r - n * 0.02
    ss = 4
    out = [list(line) for line in img]
    for y in range(n):
        for x in range(n):
            cover = ring = 0
            for sy in range(ss):
                for sx in range(ss):
                    d = ((x + (sx + 0.5) / ss - cx) ** 2 + (y + (sy + 0.5) / ss - cy) ** 2) ** 0.5
                    if d <= r:
                        cover += 1
                    elif d <= r + max(1.0, n / 24):
                        ring += 1
            if cover or ring:
                fc, fr = cover / ss ** 2, ring / ss ** 2
                base = out[y][x]
                keep = 1.0 - fc - fr
                out[y][x] = tuple(base[k] * keep + (color[k] if k < 3 else 255.0) * fc +
                                  ((18, 10, 30)[k] if k < 3 else 255.0) * fr for k in range(4))
    return out


def write_ico(path, images):
    """images: list of (size, rgba_rows); PNG-compressed entries (Windows Vista and later)."""
    blobs = [(s, write_png(s, s, rows)) for s, rows in images]
    head = struct.pack("<HHH", 0, 1, len(blobs))
    offset = 6 + 16 * len(blobs)
    entries, body = b"", b""
    for s, png in blobs:
        entries += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(png), offset + len(body))
        body += png
    path.write_bytes(head + entries + body)


def write_tga(path, w, h, rows):
    head = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 8 | 0x20)  # top-left origin
    body = bytearray()
    for r in rows:
        for x in range(0, len(r), 4):
            body += bytes((r[x + 2], r[x + 1], r[x], r[x + 3]))  # BGRA
    path.write_bytes(head + bytes(body))


def main():
    w, h, rows = read_png(BRANDING / "logo_256.png")
    logo = to_premul(rows)
    sizes = (16, 20, 24, 32, 40, 48, 64, 256)
    scaled = {s: (logo if s == w else resize(logo, s, s)) for s in sizes}
    write_ico(WIN32 / "ulana.ico", [(s, to_bytes(scaled[s])) for s in sizes])
    for state, color in STATE_DOTS.items():
        imgs = []
        for s in (16, 20, 24, 32, 40, 48):
            img = scaled[s] if color is None else add_dot(scaled[s], color)
            imgs.append((s, to_bytes(img)))
        write_ico(WIN32 / f"{state}.ico", imgs)
    print("icons written to", WIN32)

    w, h, rows = read_png(BRANDING / "logo_with_text.png")
    mark = trim(to_premul(rows))
    th = 256
    tw = round(len(mark[0]) * th / len(mark))
    IMAGES.mkdir(exist_ok=True)
    write_tga(IMAGES / "ulana_wordmark.tga", tw, th, to_bytes(resize(mark, tw, th)))
    print(f"wordmark {tw}x{th} written to", IMAGES / "ulana_wordmark.tga")


if __name__ == "__main__":
    main()
