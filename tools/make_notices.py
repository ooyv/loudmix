"""Builds THIRD_PARTY_NOTICES.md from the license files of everything compiled into Loudmix.exe.

    python tools/make_notices.py

Needs the Zig toolchain in third_party/zig (its libc++ and mingw-w64 licenses are read from there).
The file is also embedded in the exe (res/app.rc) and shown under Settings > About > Open-source licenses.
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ZIG = os.path.join(ROOT, "third_party", "zig", "zig-x86_64-windows-0.17.1")

PARTS = [
    ("Dear ImGui", "https://github.com/ocornut/imgui", "MIT",
     "The user interface library.", ["third_party/imgui/LICENSE.txt"]),
    ("RNNoise (includes KISS FFT)", "https://github.com/xiph/rnnoise", "BSD-3-Clause",
     "The AI noise removal model and code.", ["third_party/rnnoise/COPYING"]),
    ("LLVM libc++, libc++abi and libunwind", "https://libcxx.llvm.org", "Apache-2.0 WITH LLVM-exception",
     "The C++ standard library, linked into the exe by the Zig toolchain. libc++abi and libunwind use this same license text with their own names.",
     [os.path.join(ZIG, "lib", "libcxx", "LICENSE.TXT")]),
    ("mingw-w64 runtime", "https://www.mingw-w64.org", "ZPL-2.1",
     "Windows startup code and headers, linked into the exe by the Zig toolchain.",
     [os.path.join(ZIG, "lib", "libc", "mingw", "COPYING")]),
    ("Zig", "https://ziglang.org", "MIT",
     "The compiler toolchain that builds Loudmix (and its compiler-rt support code).",
     [os.path.join(ZIG, "LICENSE")]),
]

HEADER = """# Third-party notices

Loudmix is made by ooyv, designed and coded together with Claude (Anthropic).
It includes or is built with the open-source software below. Each one keeps its own license, copied here unchanged.

Loudmix works with **VB-CABLE** (https://vb-audio.com/Cable/), a separate free driver by VB-Audio Software.
VB-CABLE is not part of Loudmix and not open source: users install it from VB-Audio's website.
VB-CABLE is donationware, all participations are welcome (www.vb-cable.com).
"""

FOOTER = """
---

## Fart recordings

The Fart EARRAPE mode uses real recordings from https://freesound.org, found through https://openverse.org.
License: CC0 1.0 (public domain, https://creativecommons.org/publicdomain/zero/1.0/). No credit is required, but thank you:

- SnowFightStudios: https://freesound.org/people/SnowFightStudios/sounds/643660/
- Legand569: https://freesound.org/people/Legand569/sounds/659934/
- ihadtosignintodownload: https://freesound.org/people/ihadtosignintodownload/sounds/727391/
- BipolarBad: https://freesound.org/people/BipolarBad/sounds/728948/
- albebotha2633: https://freesound.org/people/albebotha2633/sounds/366267/
"""


def main():
    out = [HEADER]
    for name, url, lic, what, files in PARTS:
        out.append(f"\n---\n\n## {name}\n\n{url}  \nLicense: {lic}. {what}\n")
        for f in files:
            path = f if os.path.isabs(f) else os.path.join(ROOT, f)
            text = open(path, encoding="utf-8", errors="replace").read().strip("\n")
            out.append("\n```text\n" + text.replace("```", "'''") + "\n```\n")
    out.append(FOOTER)
    dst = os.path.join(ROOT, "THIRD_PARTY_NOTICES.md")
    with open(dst, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("".join(out))
    print("wrote", dst, os.path.getsize(dst), "bytes")


if __name__ == "__main__":
    main()
