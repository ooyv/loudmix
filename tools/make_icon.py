# Draws the Loudmix icon (rounded square + equalizer bars) and writes a multi-size .ico (PNG entries).
import struct, zlib, math, sys

def png(w, h, px):
    raw = b''.join(b'\x00' + bytes(px[y*w*4:(y+1)*w*4]) for y in range(h))
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')

def draw(n):
    ss = 4; N = n * ss
    acc = [[0.0]*4 for _ in range(n*n)]
    r = 0.22 * N
    bars = [0.38, 0.62, 0.86, 0.55, 0.30]   # equalizer heights
    bw = N * 0.105; gap = N * 0.045
    total = len(bars)*bw + (len(bars)-1)*gap; x0 = (N - total)/2
    for y in range(N):
        for x in range(N):
            # rounded square mask
            dx = max(r - x, 0, x - (N-1-r)); dy = max(r - y, 0, y - (N-1-r))
            if dx*dx + dy*dy > r*r: continue
            t = (x + y) / (2*N)
            col = (int(255*(1-t) + 139*t), int(90*(1-t) + 92*t), int(54*(1-t) + 246*t))  # orange -> purple
            a = 255
            # bars (white)
            for i, hgt in enumerate(bars):
                bx = x0 + i*(bw+gap)
                top = N*0.5 - hgt*N*0.36; bot = N*0.5 + hgt*N*0.36
                if bx <= x < bx+bw and top <= y < bot:
                    col = (255, 255, 255)
            p = acc[(y//ss)*n + x//ss]
            p[0] += col[0]*a; p[1] += col[1]*a; p[2] += col[2]*a; p[3] += a
    out = bytearray()
    for p in acc:
        a = p[3]
        if a == 0: out += b'\x00\x00\x00\x00'
        else: out += bytes([int(p[0]/a), int(p[1]/a), int(p[2]/a), int(a/(ss*ss))])
    return png(n, n, out)

sizes = [16, 20, 24, 32, 40, 48, 64, 256]
imgs = [draw(s) for s in sizes]
hdr = struct.pack('<HHH', 0, 1, len(sizes)); off = 6 + 16*len(sizes); dirs = b''
for s, d in zip(sizes, imgs):
    dirs += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), off); off += len(d)
open(sys.argv[1], 'wb').write(hdr + dirs + b''.join(imgs))
