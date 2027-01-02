# Redraws the "Two Fools" print as res/fools.bin: six flat colours and black dither, one pixel per design pixel, without
# its caption. Needs Pillow. The source is the 992 x 800 picture named in THIRD_PARTY_NOTICES.md.
#
# Output: "JTM1", width and height (u16 LE), then one colour (0..5, see core/fools.cpp) per pixel, two per byte, high
# nibble first.
#
#   python scripts/make-fools.py path/to/two-fools.webp res/fools.bin [preview.png]
import struct
import sys

from PIL import Image, ImageDraw, ImageFilter

PAPER, YELLOW, RED, GREEN, PURPLE, INK = range(6)
COLOURS = [(206, 197, 166), (199, 180, 116), (202, 116, 78), (118, 148, 114), (138, 117, 118), (38, 34, 30)]
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
CROP = (73, 77, 919, 697)  # the figures, inside the printed border
W, H = 680, 498            # the same, drawn
BAND = 28                  # the caption's strip under them
# The left hat: no bare paper there, though where green and purple meet they look like it.
HAT = [(8, 150), (40, 30), (125, 30), (125, 90), (76, 165), (25, 218), (0, 218), (0, 150)]


def hue(c):
    s = sum(c) / 3
    return (c[0] - c[1]) / s, (c[1] - c[2]) / s, s / 255 * 0.25


def washes(art):
    """Which colour each drawn pixel was painted: source pixels vote by hue, the lighter the surer, pooled nearby."""
    w, h = art.size
    px = art.load()
    known = [hue(c) for c in COLOURS[:5]]
    votes = [Image.new('L', (w, h)) for _ in known]
    at = [v.load() for v in votes]
    for y in range(h):
        for x in range(w):
            light = sum(px[x, y]) / 3
            if light < 70:
                continue
            k = hue(px[x, y])
            best = min(range(5), key=lambda j: sum((a - b) ** 2 for a, b in zip(k, known[j])))
            at[best][x, y] = int(min(255, (light - 60) * 1.6) * (1 if best else 0.8))
    votes = [v.filter(ImageFilter.GaussianBlur(2.6)).resize((W, H), Image.BOX) for v in votes]
    at = [v.load() for v in votes]
    hat = Image.new('1', (W, H))
    ImageDraw.Draw(hat).polygon(HAT, fill=1)
    hat = hat.load()
    out = Image.new('L', (W, H))
    o = out.load()
    for y in range(H):
        for x in range(W):
            o[x, y] = max(range(1 if hat[x, y] else 0, 5), key=lambda j: at[j][x, y])
    out = out.filter(ImageFilter.ModeFilter(7))
    join_islands(out, 90)
    return out


def join_islands(lab, least):
    """Patches smaller than `least` pixels take the colour they touch most."""
    lp = lab.load()
    seen = set()
    for start in ((x, y) for y in range(H) for x in range(W)):
        if start in seen:
            continue
        seen.add(start)
        todo, patch, touch = [start], [], {}
        while todo:
            x, y = todo.pop()
            patch.append((x, y))
            for q in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if not (0 <= q[0] < W and 0 <= q[1] < H):
                    continue
                if lp[q] != lp[start]:
                    touch[lp[q]] = touch.get(lp[q], 0) + 1
                elif q not in seen:
                    seen.add(q)
                    todo.append(q)
        if len(patch) < least and touch:
            to = max(touch, key=touch.get)
            for p in patch:
                lp[p] = to


def lines(art):
    """The black lines alone: how much darker each pixel is than the paint round it, 0..255."""
    paint = art.filter(ImageFilter.RankFilter(9, 64)).filter(ImageFilter.GaussianBlur(1.5)).convert('L').load()
    lum = art.convert('L').load()
    w, h = art.size
    ink = Image.new('L', (w, h))
    o = ink.load()
    for y in range(h):
        for x in range(w):
            o[x, y] = max(0, min(255, int(408 * (1 - lum[x, y] / max(1, paint[x, y])))))
    return ink.resize((W, H), Image.LANCZOS).filter(ImageFilter.UnsharpMask(1.2, 120, 0))


def main(source, out, preview=None):
    art = Image.open(source).convert('RGB').crop(CROP)
    wash, ink = washes(art).load(), lines(art).load()
    fig = [[INK if (ink[x, y] / 255 - 0.25) / 0.2 > (BAYER[y & 3][x & 3] + 0.5) / 16 else wash[x, y] for x in range(W)]
           for y in range(H)]
    for y in range(H):  # lone specks
        for x in range(W):
            near = (fig[v][u] for v in range(max(0, y - 2), min(H, y + 3)) for u in range(max(0, x - 2), min(W, x + 3))
                    if (u, v) != (x, y))
            if fig[y][x] == INK and INK not in near:
                fig[y][x] = wash[x, y]
    rim = [INK] + [YELLOW] * 9 + [INK] + [YELLOW] * 2 + [INK]  # the painted edge and the print's double line
    n = len(rim)
    w, h = W + 2 * n, H + 1 + BAND + 2 * n
    px = [[YELLOW] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            d = min(x, y, w - 1 - x, h - 1 - y)
            if d < n:
                px[y][x] = rim[d]
            elif y - n < H:
                px[y][x] = fig[y - n][x - n]
            elif y - n == H:
                px[y][x] = INK
    flat = [c for row in px for c in row]
    flat += [0] * (len(flat) % 2)
    with open(out, 'wb') as f:
        f.write(b'JTM1' + struct.pack('<HH', w, h) + bytes(a << 4 | b for a, b in zip(flat[::2], flat[1::2])))
    print(f'{w} x {h}, the strip at {n},{n + H + 1} {W} x {BAND}')
    if preview:
        im = Image.new('RGB', (w, h))
        im.putdata([COLOURS[c] for c in flat[:w * h]])
        im.save(preview)


if __name__ == '__main__':
    main(*sys.argv[1:])
