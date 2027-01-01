# Builds res/farts.bin, the real fart recordings behind the Fart EARRAPE mode.
#   python tools/make_farts.py <folder with <freesound id>.mp3.f32 files: 48 kHz mono float32>
# Every recording is CC0 (public domain) from freesound.org, found through openverse.org:
#   643660 SnowFightStudios, 659934 Legand569, 727391 ihadtosignintodownload,
#   728948 BipolarBad, 366267 albebotha2633
# File: "FRT1", count, then per fart: kind (0 short, 1 long), sample count, IMA ADPCM at 24 kHz.
import json, struct, sys
import numpy as np

SR = 48000
CUTS = json.load(open("tools/farts.json"))  # [freesound id, from, to (seconds), kind]
STEP = [7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767]
IDX = [-1, -1, -1, -1, 2, 4, 6, 8]

def clean(x):
    n = 1 << int(np.ceil(np.log2(len(x) + SR)))  # cut rumble under 35 Hz and everything over 11 kHz
    f = np.fft.rfftfreq(n, 1 / SR)
    x = np.fft.irfft(np.fft.rfft(x, n) * (1 / (1 + (35 / np.maximum(f, 1e-3)) ** 6)) * (f < 11000), n)[:len(x)]
    w = int(0.08 * SR)  # even out the loudness slowly, so the quiet tail is still heard but the flaps stay
    e = np.sqrt(np.convolve(x ** 2, np.ones(w) / w, "same")) + 1e-9
    x = x * (np.maximum(e, e.max() * 0.06) / e.max()) ** -0.45
    a = int(0.003 * SR); b = int(0.03 * SR)
    x[:a] *= np.linspace(0, 1, a); x[-b:] *= np.linspace(1, 0, b)
    x = x / np.sqrt(np.mean(x ** 2)) * 10 ** (-13 / 20)
    return (np.tanh(x * 1.1) * 0.98)[::2]

def adpcm(x):
    out = bytearray(); pred = idx = 0; nib = []
    for s in (x * 32767).astype(int):
        d = int(s) - pred; code = 8 if d < 0 else 0; d = abs(d); st = STEP[idx]; dq = st >> 3
        for bit in (4, 2, 1):
            if d >= st: code |= bit; d -= st; dq += st
            st >>= 1
        pred = max(-32768, min(32767, pred - dq if code & 8 else pred + dq))
        idx = max(0, min(88, idx + IDX[code & 7])); nib.append(code)
    if len(nib) & 1: nib.append(0)
    for i in range(0, len(nib), 2): out.append(nib[i] | nib[i + 1] << 4)
    return bytes(out)

blob = b"FRT1" + struct.pack("<I", len(CUTS)); total = 0
for fid, a, b, kind in CUTS:
    x = np.fromfile(f"{sys.argv[1]}/{fid}.mp3.f32", np.float32).astype(float)[int(a * SR):int(b * SR)]
    y = clean(x); total += len(y) / 24000
    blob += struct.pack("<II", kind, len(y)) + adpcm(y)
open("res/farts.bin", "wb").write(blob)
print(len(CUTS), "farts,", round(total, 1), "s,", len(blob), "bytes")
