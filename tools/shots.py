#!/usr/bin/env python3
"""Turn the frames a SHOTS=1 ROM writes to the debug log into pictures.

    python3 tools/shots.py LOG OUT_DIR             one PNG per frame + numbered sheets
                                                   (a SHOTS=2 log gives one or two strips per
                                                   move, with each tile's tick step on it)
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

def move_of(name):
    """m-<move>-<n> -> <move>"""
    return name[2:name.rindex("-")]

def attempt_order(name, strips):
    """Motion strips in the order they were taken; stills keep theirs."""
    if not name.startswith("m-"):
        return (0, 0, "")
    info = strips.get(move_of(name), {})
    return (int(info.get("run", 0)), int(info.get("tick", 0)), move_of(name))

FAULTS = {"hud": "under the HUD", "sweep": "a Cinder Sweep over it", "hero-near": "the hero within 3 m",
          "off-screen": "starts partly off the screen", "short-charge": "the charge is not seen running",
          "left-water": "leaves the water"}

def parse_log(path, strips=None):
    """Returns the frames. STRIP lines (motion captures) are gathered in `strips`.

    A move may be attempted several times: a later attempt that is not dropped
    replaces the earlier one (the ROM only lets a better one finish)."""
    strips = {} if strips is None else strips
    frames, name, size, parts = [], None, None, []
    kept = {}                                   # move -> (info, frames) set aside by a new attempt

    def aside(move):
        """Take the attempt in progress out of `frames` and `strips`."""
        mine = [f for f in frames if f[0].startswith("m-") and move_of(f[0]) == move]
        frames[:] = [f for f in frames if not (f[0].startswith("m-") and move_of(f[0]) == move)]
        return strips.pop(move, {}), mine

    with open(path, "r", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if line.startswith("STRIP "):
                words = line.split(" ")
                if words[1] == "drop":                   # interrupted: a later one replaces it
                    aside(words[2])
                elif words[1] == "done":
                    strips.setdefault(words[2], {})["faults"] = words[3].split("=")[1]
                elif words[1] in ("start", "contact", "missing"):
                    if words[1] == "start":
                        info, mine = aside(words[2])
                        if mine: kept[words[2]] = (info, mine)
                    info = strips.setdefault(words[2], {})
                    fields = dict(w.split("=") for w in words[3:])
                    if words[1] == "start": info.update(fields)
                    elif words[1] == "contact": info.update(frame=fields["frame"], landed=fields["tick"])
                    else: info["missing"] = True
                else:
                    print(line)
            elif line.startswith("SHOT begin "):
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
    for move, (info, mine) in kept.items():     # unless a later attempt stayed
        if not any(f[0].startswith("m-") and move_of(f[0]) == move for f in frames):
            strips[move] = info
            frames += mine
    frames.sort(key=lambda f: attempt_order(f[0], strips))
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
          "8": "111101111101111", "9": "111101111001111", "x": "000101010101000"}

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

def main_motion(frames, strips, out):
    """Frames named m-<move>-<n>: one strip per move, in time order, 4 across."""
    moves, order = {}, []
    for name, rows in frames:
        move = move_of(name)
        if move not in moves: moves[move] = []; order.append(move)
        moves[move].append(rows if len(rows[0]) == W * 3 else upscale2(rows))   # whole frames stay 1x
    index = []
    for move in order:
        tiles = moves[move]
        info = strips.get(move, {})
        step = info.get("step", "1")
        w, h, rows = sheet(tiles, 4, [str(i + 1) for i in range(len(tiles))])
        canvas = [bytearray(r) for r in rows]
        tw, th = w // 4, h // ((len(tiles) + 3) // 4)
        for i in range(len(tiles)):              # the tick step, top right of every tile
            stamp(canvas, (i % 4 + 1) * tw - (len(step) + 1) * 12 - 7, (i // 4) * th + 4, "x" + step)
        if "frame" in info:                      # a red bar over the tile where the attack lands
            i = int(info["frame"]) - 1
            if i < len(tiles):
                cx, cy = (i % 4) * tw, (i // 4) * th
                for y in range(cy + th - 6, cy + th):
                    canvas[y][cx * 3:(cx + tw) * 3] = b"\xff\x20\x20" * tw
        fname = "motion-%s.png" % move
        png_write(os.path.join(out, fname), w, h, [bytes(r) for r in canvas])
        line = "%s: %d frames, every tick" % (fname, len(tiles)) if step == "1" else \
               "%s: %d frames, one every %s ticks" % (fname, len(tiles), step)
        line += " (x%s), starts run %s tick %s" % (step, info.get("run", "?"), info.get("tick", "?"))
        if "frame" in info:
            line += ", lands on frame %s (tick %s)" % (info["frame"], info["landed"])
        if info.get("faults", "none") != "none":
            line += "; NOT CLEAN, best of the run: " + ", ".join(FAULTS.get(f, f) for f in info["faults"].split(","))
        elif "faults" not in info:
            line += "; INCOMPLETE: the run ended first"
        index.append(line)
    for move, info in strips.items():
        if info.get("missing") and move not in moves:
            index.append("motion-%s.png: MISSING, no subject passed the tests in this run" % move)
    open(os.path.join(out, "index.txt"), "w").write("\n".join(index) + "\n")
    print("%d moves, %d frames -> %s" % (len(order), len(frames), out))

def main_extract(log, out):
    os.makedirs(out, exist_ok=True)
    for old in os.listdir(out):
        if old.endswith(".png") or old == "index.txt": os.remove(os.path.join(out, old))
    strips = {}
    frames = parse_log(log, strips)
    if not frames:
        sys.exit("no frames found in %s" % log)
    if all(name.startswith("m-") for name, _ in frames):
        return main_motion(frames, strips, out)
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
