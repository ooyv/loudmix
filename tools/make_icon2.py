# Loudmix 1.1 icon: neon lightning bolt on a deep violet squircle, with glow and sound-wave arcs.
# Writes res/app.ico (PNG-compressed frames) and build/icon_preview.png.
import io, math, struct, sys
from PIL import Image, ImageDraw, ImageFilter, ImageChops

S = 1024
BOLT = [(0.60, 0.08), (0.25, 0.56), (0.47, 0.56), (0.39, 0.94), (0.77, 0.42), (0.555, 0.42)]


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def vgrad(size, stops):
    """vertical gradient through color stops [(t, (r,g,b)), ...]"""
    w, h = size
    col = Image.new("RGB", (1, h))
    px = col.load()
    for y in range(h):
        t = y / (h - 1)
        for i in range(len(stops) - 1):
            t0, c0 = stops[i]
            t1, c1 = stops[i + 1]
            if t0 <= t <= t1:
                px[0, y] = lerp(c0, c1, (t - t0) / (t1 - t0))
                break
    return col.resize((w, h))


def squircle_mask(n, inset=0.0, power=5.0):
    big = n * 2
    m = Image.new("L", (big, big), 0)
    px = m.load()
    r = big / 2 * (1 - inset)
    c = big / 2
    for y in range(big):
        dy = abs((y + 0.5 - c) / r)
        if dy > 1:
            continue
        dx = (1 - dy ** power) ** (1 / power)
        x0, x1 = int(c - dx * r), int(c + dx * r)
        for x in range(max(0, x0), min(big, x1)):
            px[x, y] = 255
    return m.resize((n, n), Image.LANCZOS)


def bolt_mask(n, scale=1.0, dx=0.0, dy=0.0):
    m = Image.new("L", (n, n), 0)
    pts = [((x - 0.5) * scale + 0.5 + dx, (y - 0.5) * scale + 0.5 + dy) for x, y in BOLT]
    ImageDraw.Draw(m).polygon([(x * n, y * n) for x, y in pts], fill=255)
    return m


def render(n, detail=True):
    k = 4 if n < 128 else 1
    N = max(n * k, 256) if n < 128 else S
    base = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    sq = squircle_mask(N, inset=0.02 if detail else 0.0)
    bg = vgrad((N, N), [(0, (64, 22, 120)), (0.55, (26, 10, 52)), (1, (8, 6, 16))]).convert("RGBA")
    # soft radial glow behind the bolt
    glow = Image.new("L", (N, N), 0)
    ImageDraw.Draw(glow).ellipse([N * 0.18, N * 0.16, N * 0.82, N * 0.84], fill=150)
    glow = glow.filter(ImageFilter.GaussianBlur(N * 0.12))
    pink = Image.new("RGBA", (N, N), (255, 46, 136, 255))
    bg = Image.composite(pink, bg, glow.point(lambda v: int(v * 0.55)))
    base.paste(bg, (0, 0), sq)

    bscale = 1.0 if detail else 1.12
    bm = bolt_mask(N, bscale)
    if detail:
        # sound-wave arcs left and right
        arcs = Image.new("L", (N, N), 0)
        d = ImageDraw.Draw(arcs)
        w = int(N * 0.028)
        for i, r in enumerate((0.345, 0.43)):
            box = [N * (0.5 - r), N * (0.5 - r), N * (0.5 + r), N * (0.5 + r)]
            d.arc(box, 148, 212, fill=210 - i * 80, width=w)
            d.arc(box, -32, 32, fill=210 - i * 80, width=w)
        arcs = ImageChops.subtract(arcs, bm.filter(ImageFilter.MaxFilter(int(N * 0.06) | 1)))
        arcCol = Image.new("RGBA", (N, N), (255, 170, 210, 255))
        base.paste(arcCol, (0, 0), ImageChops.multiply(arcs, sq))
        # bolt glow
        bg2 = bm.filter(ImageFilter.GaussianBlur(N * 0.045))
        neon = Image.new("RGBA", (N, N), (255, 120, 60, 255))
        base.paste(neon, (0, 0), ImageChops.multiply(bg2.point(lambda v: min(255, int(v * 1.6))), sq))
    # bolt fill: yellow -> orange -> hot pink
    fill = vgrad((N, N), [(0, (255, 236, 92)), (0.45, (255, 150, 40)), (1, (255, 46, 136))]).convert("RGBA")
    base.paste(fill, (0, 0), bm)
    if detail:
        # bright core highlight on the upper half
        hl = bm.filter(ImageFilter.MinFilter(int(N * 0.03) | 1)).filter(ImageFilter.GaussianBlur(N * 0.006))
        hl = ImageChops.multiply(hl, vgrad((N, N), [(0, (255, 255, 255)), (0.5, (90, 90, 90)), (1, (0, 0, 0))]).convert("L"))
        base.paste(Image.new("RGBA", (N, N), (255, 255, 230, 255)), (0, 0), hl.point(lambda v: int(v * 0.45)))
    return base.resize((n, n), Image.LANCZOS)


def write_ico(path, images):
    entries, blobs = [], []
    for im in images:
        b = io.BytesIO()
        im.save(b, "PNG")
        blobs.append(b.getvalue())
    off = 6 + 16 * len(images)
    hdr = struct.pack("<HHH", 0, 1, len(images))
    for im, blob in zip(images, blobs):
        w, h = im.size
        hdr += struct.pack("<BBBBHHII", w % 256, h % 256, 0, 0, 1, 32, len(blob), off)
        off += len(blob)
    with open(path, "wb") as f:
        f.write(hdr + b"".join(blobs))


if __name__ == "__main__":
    ico, preview = sys.argv[1], sys.argv[2]
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    frames = [render(s, detail=s >= 40) for s in sizes]
    write_ico(ico, frames)
    # preview sheet: big icon + small sizes on a dark and a light strip
    big = render(512)
    sheet = Image.new("RGBA", (900, 560), (24, 26, 32, 255))
    sheet.paste(big, (20, 24), big)
    x = 560
    for s, fr in zip(sizes, frames):
        if s in (16, 24, 32, 48, 64):
            sheet.paste(fr, (x, 40), fr)
            x += s + 16
    sheet.paste(frames[sizes.index(128)], (600, 150), frames[sizes.index(128)])
    light = Image.new("RGBA", (330, 200), (240, 240, 244, 255))
    sheet.paste(light, (550, 330))
    lx = 565
    for s, fr in zip(sizes, frames):
        if s in (16, 24, 32, 48, 64):
            sheet.paste(fr, (lx, 360), fr)
            lx += s + 14
    sheet.convert("RGB").save(preview)
    print("ok", ico, preview)
