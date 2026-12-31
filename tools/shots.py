#!/usr/bin/env python3
"""Turn the frames a SHOTS=1 ROM writes to the debug log into pictures.

    python3 tools/shots.py LOG OUT_DIR             one PNG per frame + numbered sheets
                                                   (a SHOTS=2 log gives one strip per move)
    python3 tools/shots.py --compare DIR_A DIR_B OUT_DIR
                                                   before | after sheets, matched by name

Frames are the console's raw 320x240 16-bit framebuffer, shown at 2x. The
console's video output stage (resampling, and anti-aliasing or de-dithering
when enabled) is not applied, so edges and dither look slightly harsher here
than on a television. Standard library only.
"""
import base64, os, struct, sys, zlib

W, H = 320, 240

def png_write(path, width, height, rows):
    """rows: list of bytes, RGB, one per scanline."""
    raw = b"".join(b"\x00" + r for r in rows)
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

def png_read(path):
    data = open(path, "rb").read()
    pos, idat, width, height = 8, b"", 0, 0
    while pos < len(data):
        n, tag = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if tag == b"IHDR": width, height = struct.unpack(">II", body[:8])
        if tag == b"IDAT": idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)                 # written by png_write: filter 0 on every row
    stride = width * 3 + 1
    return width, height, [raw[y * stride + 1:(y + 1) * stride] for y in range(height)]

LUT5 = [(v << 3) | (v >> 2) for v in range(32)]

def decode_frame(blob, width, height):
    rows = []
    for y in range(height):
        line = blob[y * width * 2:(y + 1) * width * 2]
        out = bytearray(width * 3)
        for x in range(width):
            v = line[2 * x] << 8 | line[2 * x + 1]
            out[3 * x] = LUT5[v >> 11]
            out[3 * x + 1] = LUT5[(v >> 6) & 31]
            out[3 * x + 2] = LUT5[(v >> 1) & 31]
        rows.append(bytes(out))
    return rows

def parse_log(path):
    frames, name, size, parts = [], None, None, []
    with open(path, "r", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if line.startswith("SHOT begin "):
                _, _, name, w, h = line.split(" ")
                size, parts = (int(w), int(h)), []
            elif line.startswith("S:") and name:
                parts.append(base64.b64decode(line[2:]))
            elif line.startswith("SHOT end") and name:
                blob = b"".join(parts)
                if len(blob) == size[0] * size[1] * 2:
                    frames.append((name, decode_frame(blob, *size)))
                else:
                    print("skipping %s: %d bytes, expected %d" % (name, len(blob), size[0] * size[1] * 2))
                name = None
    return frames

def upscale2(rows):
    out = []
    for r in rows:
        wide = b"".join(r[i:i + 3] * 2 for i in range(0, len(r), 3))
        out.append(wide)
        out.append(wide)
    return out

DIGITS = {"0": "111101101101111", "1": "010110010010111", "2": "111001111100111", "3": "111001111001111",
          "4": "101101111001001", "5": "111100111001111", "6": "111100111101111", "7": "111001001001001",
          "8": "111101111101111", "9": "111101111001111"}

def stamp(canvas, x0, y0, text, scale=3):
    """Draw digits, white on a black plate, into a list of bytearrays."""
    wide = len(text) * 4 * scale + scale
    for y in range(y0, y0 + 7 * scale):
        canvas[y][x0 * 3:(x0 + wide) * 3] = bytes(wide * 3)
    for n, ch in enumerate(text):
        bits = DIGITS[ch]
        for by in range(5):
            for bx in range(3):
                if bits[by * 3 + bx] != "1": continue
                for y in range(scale):
                    row = canvas[y0 + scale + by * scale + y]
                    x = x0 + scale + n * 4 * scale + bx * scale
                    row[x * 3:(x + scale) * 3] = b"\xff" * (scale * 3)

def sheet(tiles, cols, labels):
    """tiles: list of row-lists, all the same size. Returns (width, height, rows)."""
    tw, th = len(tiles[0][0]) // 3, len(tiles[0])
    lines = (len(tiles) + cols - 1) // cols
    canvas = [bytearray(tw * cols * 3) for _ in range(th * lines)]
    for i, t in enumerate(tiles):
        cx, cy = (i % cols) * tw, (i // cols) * th
        for y in range(th):
            canvas[cy + y][cx * 3:(cx + tw) * 3] = t[y]
        stamp(canvas, cx + 4, cy + 4, labels[i])
    return tw * cols, th * lines, [bytes(r) for r in canvas]

def main_motion(frames, out):
    """Frames named m-<move>-<n>: one strip per move, in time order, 4 across."""
    moves, order = {}, []
    for name, rows in frames:
        move = name[2:name.rindex("-")]
        if move not in moves: moves[move] = []; order.append(move)
        moves[move].append(upscale2(rows))
    index = []
    for move in order:
        tiles = moves[move]
        w, h, rows = sheet(tiles, 4, [str(i + 1) for i in range(len(tiles))])
        fname = "motion-%s.png" % move
        png_write(os.path.join(out, fname), w, h, rows)
        index.append("%s: %d frames" % (fname, len(tiles)))
    open(os.path.join(out, "index.txt"), "w").write("\n".join(index) + "\n")
    print("%d moves, %d frames -> %s" % (len(order), len(frames), out))

def main_extract(log, out):
    os.makedirs(out, exist_ok=True)
    for old in os.listdir(out):
        if old.endswith(".png") or old == "index.txt": os.remove(os.path.join(out, old))
    frames = parse_log(log)
    if not frames:
        sys.exit("no frames found in %s" % log)
    if all(name.startswith("m-") for name, _ in frames):
        return main_motion(frames, out)
    big, index = [], []
    for name, rows in frames:
        up = upscale2(rows)
        png_write(os.path.join(out, name + ".png"), W * 2, H * 2, up)
        big.append(up)
    for s in range(0, len(big), 4):
        labels = [frames[s + k][0][:2] for k in range(len(big[s:s + 4]))]
        w, h, rows = sheet(big[s:s + 4], 2, labels)
        fname = "sheet-%d.png" % (s // 4 + 1)
        png_write(os.path.join(out, fname), w, h, rows)
        index.append("%s: %s" % (fname, ", ".join(n for n, _ in frames[s:s + 4])))
    open(os.path.join(out, "index.txt"), "w").write("\n".join(index) + "\n")
    print("%d frames, %d sheets -> %s" % (len(frames), len(index), out))

def main_compare(a, b, out):
    os.makedirs(out, exist_ok=True)
    key = lambda n: n[3:-4]                      # name without its running number
    left = {key(n): n for n in os.listdir(a) if n.endswith(".png") and not n.startswith("sheet")}
    right = {key(n): n for n in os.listdir(b) if n.endswith(".png") and not n.startswith("sheet")}
    names = sorted(set(left) & set(right), key=lambda k: right[k])
    pairs = []
    for k in names:
        _, _, ra = png_read(os.path.join(a, left[k]))
        _, _, rb = png_read(os.path.join(b, right[k]))
        pairs.append((right[k][:2], [x + y for x, y in zip(ra, rb)]))
    index = []
    for s in range(0, len(pairs), 2):
        group = pairs[s:s + 2]
        w, h, rows = sheet([p[1] for p in group], 1, [p[0] for p in group])
        fname = "compare-%d.png" % (s // 2 + 1)
        png_write(os.path.join(out, fname), w, h, rows)
        index.append("%s: %s" % (fname, ", ".join(names[s:s + 2])))
    open(os.path.join(out, "index.txt"), "w").write("left = %s, right = %s\n" % (a, b) + "\n".join(index) + "\n")
    print("%d pairs -> %s" % (len(pairs), out))

if __name__ == "__main__":
    if len(sys.argv) == 5 and sys.argv[1] == "--compare":
        main_compare(sys.argv[2], sys.argv[3], sys.argv[4])
    elif len(sys.argv) == 3:
        main_extract(sys.argv[1], sys.argv[2])
    else:
        sys.exit(__doc__)
