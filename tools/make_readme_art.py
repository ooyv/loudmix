"""Generates the README artwork in docs/ (animated SVGs in Loudmix's neon colors).

    python tools/make_readme_art.py            # version from src/common.h, size from build/Loudmix.exe

release.sh runs this, so the download button and badges always show the current version.
"""
import math
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = os.path.join(ROOT, "docs")

YEL, ORA, PINK = "#FFEC5C", "#FF9628", "#FF2E88"
FONT = "'Segoe UI Variable Display','Segoe UI',-apple-system,BlinkMacSystemFont,'Helvetica Neue',Arial,sans-serif"
# Bolt outline in a 0..1 box (same shape as the app icon and the in-app logo)
BOLT = [(0.60, 0.08), (0.25, 0.56), (0.47, 0.56), (0.39, 0.94), (0.77, 0.42), (0.555, 0.42)]


def version():
    src = open(os.path.join(ROOT, "src", "common.h"), encoding="utf-8").read()
    return re.search(r'#define\s+APP_VERSION\s+"([^"]+)"', src).group(1)


def exe_mb():
    p = os.path.join(ROOT, "build", "Loudmix.exe")
    if os.path.exists(p):
        return os.path.getsize(p) / (1024 * 1024)
    # no build here: keep the size the current badge already shows
    old = os.path.join(DOCS, "badges.svg")
    m = re.search(r">([0-9.]+) MB<", open(old, encoding="utf-8").read()) if os.path.exists(old) else None
    return float(m.group(1)) if m else 4.0


def bolt_path(x, y, s):
    return "M" + " L".join(f"{x + px * s:.1f},{y + py * s:.1f}" for px, py in BOLT) + " Z"


def neon_defs():
    return f"""
    <linearGradient id="neon" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{YEL}"/><stop offset=".45" stop-color="{ORA}"/><stop offset="1" stop-color="{PINK}"/>
    </linearGradient>
    <linearGradient id="neonH" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="{YEL}"/><stop offset=".45" stop-color="{ORA}"/><stop offset="1" stop-color="{PINK}"/>
    </linearGradient>
    <filter id="glow" x="-50%" y="-50%" width="200%" height="200%">
      <feGaussianBlur stdDeviation="9" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge>
    </filter>
    <filter id="soft" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="18"/></filter>"""


def logo(x, y, s):
    """squircle app logo with a glowing bolt, top-left at x,y, size s"""
    return f"""
  <g>
    <rect x="{x}" y="{y}" width="{s}" height="{s}" rx="{s * .26:.0f}" fill="url(#sq)"/>
    <rect x="{x}" y="{y}" width="{s}" height="{s}" rx="{s * .26:.0f}" fill="none" stroke="#ffffff" stroke-opacity=".10" stroke-width="2"/>
    <circle cx="{x + s * .62:.0f}" cy="{y + s * .40:.0f}" r="{s * .34:.0f}" fill="{PINK}" opacity=".28" filter="url(#soft)"/>
    <path class="boltglow" d="{bolt_path(x, y, s)}" fill="{ORA}" filter="url(#soft)"/>
    <path d="{bolt_path(x, y, s)}" fill="url(#neon)" filter="url(#glow)"/>
  </g>"""


def banner():
    W, H = 1200, 400
    bars = []
    n, bx0, bw, gap, base = 15, 905, 10, 6, 300
    for i in range(n):
        dur = 0.7 + ((i * 37) % 9) / 10
        delay = -((i * 53) % 11) / 10
        bars.append(f'<rect class="bar" x="{bx0 + i * (bw + gap)}" y="{base - 170}" width="{bw}" height="170" rx="5" '
                    f'style="animation-duration:{dur:.1f}s;animation-delay:{delay:.1f}s"/>')
    chips = ["App → Mic", "10-band EQ", "AI denoise", "Earrape"]
    chip_svg = []
    for i, c in enumerate(chips):
        cx = 350 + i * 132
        chip_svg.append(f'<rect x="{cx}" y="268" width="122" height="34" rx="17" fill="#ffffff" fill-opacity=".06" stroke="url(#neonH)" stroke-opacity=".55"/>'
                        f'<text x="{cx + 61}" y="290" text-anchor="middle" font-size="15" font-weight="600" fill="#efe7ff">{c}</text>')
    wave = " ".join(f"{'M' if i == 0 else 'L'}{i * 10},{348 + 14 * math.sin(i / 3.0) * math.sin(i / 17.0):.1f}"
                    for i in range(0, W // 10 + 2))
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="{FONT}">
  <defs>{neon_defs()}
    <linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0" stop-color="#1d0c33"/><stop offset=".55" stop-color="#0c0814"/><stop offset="1" stop-color="#1a0716"/>
    </linearGradient>
    <linearGradient id="sq" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3b1672"/><stop offset="1" stop-color="#0f0818"/></linearGradient>
    <linearGradient id="barg" x1="0" y1="1" x2="0" y2="0"><stop offset="0" stop-color="{PINK}"/><stop offset=".6" stop-color="{ORA}"/><stop offset="1" stop-color="{YEL}"/></linearGradient>
    <pattern id="dots" width="22" height="22" patternUnits="userSpaceOnUse"><circle cx="2" cy="2" r="1.2" fill="#ffffff" fill-opacity=".07"/></pattern>
    <clipPath id="clip"><rect width="{W}" height="{H}" rx="28"/></clipPath>
  </defs>
  <style>
    .bar {{ fill:url(#barg); transform-box:fill-box; transform-origin:50% 100%; animation:eq 1s ease-in-out infinite alternate; }}
    @keyframes eq {{ 0% {{ transform:scaleY(.12) }} 50% {{ transform:scaleY(.75) }} 100% {{ transform:scaleY(1) }} }}
    .boltglow {{ animation:pulse 2.4s ease-in-out infinite; }}
    @keyframes pulse {{ 0%,100% {{ opacity:.35 }} 50% {{ opacity:.95 }} }}
    .wave {{ stroke-dasharray:14 10; animation:flow 2.5s linear infinite; }}
    @keyframes flow {{ to {{ stroke-dashoffset:-48 }} }}
  </style>
  <g clip-path="url(#clip)">
    <rect width="{W}" height="{H}" fill="url(#bg)"/>
    <rect width="{W}" height="{H}" fill="url(#dots)"/>
    <circle cx="1030" cy="190" r="190" fill="{PINK}" opacity=".16" filter="url(#soft)"/>
    <circle cx="180" cy="80" r="160" fill="{ORA}" opacity=".10" filter="url(#soft)"/>
    <path class="wave" d="{wave}" fill="none" stroke="url(#neonH)" stroke-width="3" stroke-linecap="round" opacity=".55"/>
    {logo(110, 95, 200)}
    <text x="346" y="188" font-size="100" font-weight="900" letter-spacing="3"><tspan fill="url(#neonH)">LOUD</tspan><tspan fill="#ffffff">MIX</tspan></text>
    <text x="350" y="240" font-size="30" font-weight="600" fill="#e4dcf5">Your mic, supercharged.</text>
    {''.join(chip_svg)}
    <g>{''.join(bars)}</g>
    <rect x="895" y="{base + 6}" width="{n * (bw + gap) + 4}" height="3" rx="1.5" fill="#ffffff" fill-opacity=".18"/>
  </g>
  <rect x="1" y="1" width="{W - 2}" height="{H - 2}" rx="27" fill="none" stroke="#ffffff" stroke-opacity=".08" stroke-width="2"/>
</svg>
"""


def download_button(ver, mb):
    W, H = 620, 150
    bx, by, bw, bh = 26, 26, W - 52, H - 52
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="{FONT}">
  <defs>{neon_defs()}
    <linearGradient id="btn" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0" stop-color="{YEL}"/><stop offset=".5" stop-color="{ORA}"/><stop offset="1" stop-color="{PINK}"/>
    </linearGradient>
    <linearGradient id="shine" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#fff" stop-opacity="0"/><stop offset=".5" stop-color="#fff" stop-opacity=".55"/><stop offset="1" stop-color="#fff" stop-opacity="0"/>
    </linearGradient>
    <filter id="halo" x="-20%" y="-40%" width="140%" height="180%"><feGaussianBlur stdDeviation="9"/></filter>
    <clipPath id="bc"><rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="26"/></clipPath>
  </defs>
  <style>
    .halo {{ animation:halo 2.6s ease-in-out infinite; }}
    @keyframes halo {{ 0%,100% {{ opacity:.35 }} 50% {{ opacity:.8 }} }}
    .shine {{ animation:shine 3.2s ease-in-out infinite; }}
    @keyframes shine {{ 0% {{ transform:translateX(-260px) skewX(-20deg) }} 60%,100% {{ transform:translateX({W + 80}px) skewX(-20deg) }} }}
    .arrow {{ animation:drop 1.4s ease-in-out infinite; }}
    @keyframes drop {{ 0%,100% {{ transform:translateY(-4px) }} 50% {{ transform:translateY(5px) }} }}
  </style>
  <rect class="halo" x="{bx + 6}" y="{by + 6}" width="{bw - 12}" height="{bh - 12}" rx="26" fill="url(#btn)" filter="url(#halo)"/>
  <rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="26" fill="url(#btn)"/>
  <g clip-path="url(#bc)"><rect class="shine" x="0" y="0" width="150" height="{H}" fill="url(#shine)"/></g>
  <rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="26" fill="none" stroke="#fff" stroke-opacity=".45" stroke-width="2"/>
  <circle cx="{bx + 52}" cy="{by + bh / 2}" r="31" fill="#1a0712"/>
  <g class="arrow" stroke="{YEL}" stroke-width="5" stroke-linecap="round" stroke-linejoin="round" fill="none">
    <path d="M{bx + 52},{by + bh / 2 - 15} V{by + bh / 2 + 11}"/>
    <path d="M{bx + 41},{by + bh / 2 + 1} L{bx + 52},{by + bh / 2 + 12} L{bx + 63},{by + bh / 2 + 1}"/>
  </g>
  <path d="M{bx + 38},{by + bh / 2 + 20} H{bx + 66}" stroke="{PINK}" stroke-width="4" stroke-linecap="round"/>
  <text x="{bx + 102}" y="{by + 50}" font-size="31" font-weight="800" fill="#1a0712">Download for Windows</text>
  <text x="{bx + 103}" y="{by + 78}" font-size="16.5" font-weight="600" fill="#3d0f22" fill-opacity=".85">Loudmix v{ver}  ·  {mb:.1f} MB  ·  one .exe, nothing to install</text>
</svg>
"""


def badges(ver, mb):
    items = [("VERSION", f"v{ver}"), ("WINDOWS", "10 · 11"), ("SIZE", f"{mb:.1f} MB"), ("CPU", "&lt; 1%"), ("INSTALL", "NONE")]
    x, out, h = 0, [], 30
    for label, value in items:
        vlen = len(value.replace("&lt;", "<"))
        lw = 12 + 8.2 * len(label)
        vw = 16 + (9.6 if value.isupper() else 8.6) * vlen
        w = lw + vw
        seg = f"M{lw:.1f},0 H{w - 8:.1f} Q{w:.1f},0 {w:.1f},8 V{h - 8} Q{w:.1f},{h} {w - 8:.1f},{h} H{lw:.1f} Z"
        out.append(f"""
  <g transform="translate({x:.0f},0)">
    <rect width="{lw + vw:.0f}" height="{h}" rx="8" fill="#17121f"/>
    <path d="{seg}" fill="url(#neonH)"/>
    <rect width="{lw + vw:.0f}" height="{h}" rx="8" fill="none" stroke="#fff" stroke-opacity=".12"/>
    <text x="{lw / 2:.0f}" y="20" text-anchor="middle" font-size="11.5" font-weight="700" letter-spacing="1.2" fill="#b9add0">{label}</text>
    <text x="{lw + vw / 2:.0f}" y="20.5" text-anchor="middle" font-size="13.5" font-weight="800" fill="#1a0712">{value}</text>
  </g>""")
        x += lw + vw + 10
    W = int(x - 10 + 2)
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="-1 -1 {W} {h + 2}" width="{W}" height="{h + 2}" font-family="{FONT}">
  <defs>{neon_defs()}</defs>{''.join(out)}
</svg>
"""


def flow():
    W, H = 1010, 330
    srcs = [("🎵", "Any browser", "YouTube, Twitch, music…"), ("🎮", "Any game", "or any other app"), ("🎙️", "Your mic", "your voice")]
    cards, paths = [], []
    for i, (ic, t, sub) in enumerate(srcs):
        y = 30 + i * 100
        cards.append(f"""
    <rect x="20" y="{y}" width="250" height="76" rx="18" fill="#17121f" stroke="#fff" stroke-opacity=".10"/>
    <text x="52" y="{y + 49}" font-size="30" text-anchor="middle">{ic}</text>
    <text x="84" y="{y + 34}" font-size="19" font-weight="700" fill="#f3edff">{t}</text>
    <text x="84" y="{y + 57}" font-size="15.5" fill="#9e93b5">{sub}</text>""")
        paths.append(f'<path class="pipe" d="M270,{y + 38} C360,{y + 38} 360,165 450,165" style="animation-delay:{-i * .4:.1f}s"/>')
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="{FONT}">
  <defs>{neon_defs()}
    <linearGradient id="sq" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3b1672"/><stop offset="1" stop-color="#0f0818"/></linearGradient>
  </defs>
  <style>
    .pipe {{ fill:none; stroke:url(#neonH); stroke-width:4; stroke-linecap:round; stroke-dasharray:3 13; animation:flow 1.2s linear infinite; }}
    .pipe2 {{ fill:none; stroke:url(#neonH); stroke-width:6; stroke-linecap:round; stroke-dasharray:3 15; animation:flow 1s linear infinite; }}
    @keyframes flow {{ to {{ stroke-dashoffset:-32 }} }}
    .boltglow {{ animation:pulse 2.4s ease-in-out infinite; }}
    @keyframes pulse {{ 0%,100% {{ opacity:.35 }} 50% {{ opacity:.95 }} }}
    .ring {{ transform-box:fill-box; transform-origin:center; animation:ring 2.4s ease-out infinite; }}
    @keyframes ring {{ 0% {{ transform:scale(.7); opacity:.8 }} 100% {{ transform:scale(1.35); opacity:0 }} }}
  </style>
  {''.join(paths)}
  {''.join(cards)}
  <rect x="450" y="55" width="220" height="220" rx="34" fill="#120c1b" stroke="url(#neonH)" stroke-opacity=".6" stroke-width="2"/>
  {logo(505, 75, 110)}
  <text x="560" y="222" text-anchor="middle" font-size="24" font-weight="900" letter-spacing="2"><tspan fill="url(#neonH)">LOUD</tspan><tspan fill="#fff">MIX</tspan></text>
  <text x="560" y="250" text-anchor="middle" font-size="16" fill="#b9add0">EQ · AI denoise · earrape</text>
  <path class="pipe2" d="M670,165 L820,165"/>
  <text x="745" y="146" text-anchor="middle" font-size="16" font-weight="600" fill="#b9add0">your own volume</text>
  <text x="745" y="198" text-anchor="middle" font-size="16" font-weight="600" fill="#b9add0">for each app</text>
  <circle class="ring" cx="925" cy="165" r="62" fill="none" stroke="{PINK}" stroke-width="3"/>
  <circle cx="925" cy="165" r="62" fill="#17121f" stroke="#fff" stroke-opacity=".12"/>
  <text x="925" y="180" text-anchor="middle" font-size="44">🎧</text>
  <text x="925" y="262" text-anchor="middle" font-size="19" font-weight="700" fill="#f3edff">Your friends</text>
  <text x="925" y="286" text-anchor="middle" font-size="15.5" fill="#9e93b5">on Discord, in-game chat…</text>
</svg>
"""


def main():
    os.makedirs(DOCS, exist_ok=True)
    ver, mb = version(), exe_mb()
    files = {"banner.svg": banner(), "download.svg": download_button(ver, mb), "badges.svg": badges(ver, mb), "flow.svg": flow()}
    for name, svg in files.items():
        with open(os.path.join(DOCS, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(svg)
    print(f"README art written for v{ver} ({mb:.1f} MB):", ", ".join(files))


if __name__ == "__main__":
    sys.exit(main())
