// Loudmix - small, allocation-free DSP blocks (all run on the audio thread)
#pragma once
#include "common.h"

static constexpr float kPi = 3.14159265358979f;

// RBJ biquad, transposed direct form II
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(float B0, float B1, float B2, float A0, float A1, float A2) {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    void LowShelf(float f0, float gainDb) {
        float A = powf(10.0f, gainDb / 40.0f), w = 2 * kPi * f0 / kRate, c = cosf(w), s = sinf(w);
        float alpha = s / 2 * sqrtf(2.0f), sa = 2 * sqrtf(A) * alpha;
        Set(A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa),
            (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
    }
    void HighPass(float f0, float q = 0.707f) {
        float w = 2 * kPi * f0 / kRate, c = cosf(w), al = sinf(w) / (2 * q);
        Set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void LowPass(float f0, float q = 0.707f) {
        float w = 2 * kPi * f0 / kRate, c = cosf(w), al = sinf(w) / (2 * q);
        Set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void Peak(float f0, float gainDb, float q) {
        float A = powf(10.0f, gainDb / 40.0f), w = 2 * kPi * f0 / kRate, c = cosf(w), al = sinf(w) / (2 * q);
        Set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void LowShelfQ(float f0, float gainDb, float q) {
        float A = powf(10.0f, gainDb / 40.0f), w = 2 * kPi * f0 / kRate, c = cosf(w), al = sinf(w) / (2 * q), sa = 2 * sqrtf(A) * al;
        Set(A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa),
            (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
    }
    void HighShelfQ(float f0, float gainDb, float q) {
        float A = powf(10.0f, gainDb / 40.0f), w = 2 * kPi * f0 / kRate, c = cosf(w), al = sinf(w) / (2 * q), sa = 2 * sqrtf(A) * al;
        Set(A * ((A + 1) + (A - 1) * c + sa), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sa),
            (A + 1) - (A - 1) * c + sa, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sa);
    }
    // magnitude response in dB at frequency f (used by the EQ graph)
    float MagDb(float f) const {
        float w = 2 * kPi * f / kRate;
        float c1 = cosf(w), s1 = sinf(w), c2 = cosf(2 * w), s2 = sinf(2 * w);
        float nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        float dr = 1 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        float m = (nr * nr + ni * ni) / std::max(dr * dr + di * di, 1e-20f);
        return 10.0f * log10f(std::max(m, 1e-20f));
    }
    inline float Run(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// ------------------------------------------------------------------ parametric EQ
enum BandType { BT_PEAK, BT_LOWSHELF, BT_HIGHSHELF, BT_LOWCUT, BT_HIGHCUT, BT_COUNT };
static constexpr int kBands = 10;
struct EqBandDef { int type = BT_PEAK; float freq = 1000, gain = 0, q = 1.0f; bool on = true; };

inline void DesignBand(Biquad& b, const EqBandDef& d) {
    float f = Clamp(d.freq, 15.0f, 21000.0f), q = Clamp(d.q, 0.1f, 12.0f);
    switch (d.type) {
        case BT_LOWSHELF:  b.LowShelfQ(f, d.gain, q); break;
        case BT_HIGHSHELF: b.HighShelfQ(f, d.gain, q); break;
        case BT_LOWCUT:    b.HighPass(f, q); break;
        case BT_HIGHCUT:   b.LowPass(f, q); break;
        default:           b.Peak(f, d.gain, q); break;
    }
}
inline bool BandActive(const EqBandDef& d) {
    if (!d.on) return false;
    if (d.type == BT_LOWCUT || d.type == BT_HIGHCUT) return true;
    return fabsf(d.gain) > 0.05f;
}

// Feed-forward compressor with a 6 dB soft knee. Mono.
struct Compressor {
    float env = 0, gr = 0;  // gr = current gain reduction in dB (for the meter)
    inline float Run(float x, float thrDb, float ratio, float atk, float rel, float makeup) {
        float a = fabsf(x);
        env = a > env ? atk * (env - a) + a : rel * (env - a) + a;
        float over = LinToDb(env) - thrDb, knee = 6.0f, red;
        if (over <= -knee / 2) red = 0;
        else if (over >= knee / 2) red = over * (1 - 1 / ratio);
        else { float t = over + knee / 2; red = (1 - 1 / ratio) * t * t / (2 * knee); }
        gr = red;
        return x * DbToLin(-red) * makeup;
    }
    static float Coef(float ms) { return expf(-1.0f / (std::max(ms, 0.05f) * 0.001f * kRate)); }
};

// Mono peak limiter (instant attack) used at the end of the earrape chain.
struct MonoLimiter {
    float g = 1;
    inline float Run(float x, float ceil) {
        float a = fabsf(x);
        float want = a > ceil ? ceil / a : 1.0f;
        if (want < g) g = want; else g += (1.0f - g) * 0.0004f;
        return Clamp(x * g, -ceil, ceil);
    }
};

// Delay-line pitch shifter (two crossfaded taps). Cheap and good enough for voice FX.
struct PitchShifter {
    static constexpr int N = 4096;
    float buf[N] = {};
    int w = 0;
    float phase = 0;
    float win = 1680.0f;  // 35 ms window
    inline float Read(float d) const {
        float rp = (float)w - d;
        while (rp < 0) rp += N;
        int i = (int)rp; float f = rp - i;
        float a = buf[i & (N - 1)], b = buf[(i + 1) & (N - 1)];
        return a + (b - a) * f;
    }
    inline float Run(float x, float ratio) {
        buf[w] = x;
        float y = x;
        if (ratio != 1.0f) {
            phase += (1.0f - ratio) / win;
            phase -= floorf(phase);
            float p2 = phase + 0.5f; if (p2 >= 1) p2 -= 1;
            float g1 = 0.5f - 0.5f * cosf(2 * kPi * phase);
            y = g1 * Read(phase * win + 2) + (1 - g1) * Read(p2 * win + 2);
        }
        w = (w + 1) & (N - 1);
        return y;
    }
};

// Noise gate with a voice detector (detector also drives auto-ducking).
struct Gate {
    float env = 0, gain = 1;
    int hold = 0;
    bool voice = false;
    inline float Run(float x, bool enabled, float thr) {
        float a = fabsf(x);
        env = a > env ? a : env * 0.99948f;          // ~40 ms release
        if (env > thr) hold = 9600; else if (hold > 0) hold--;  // 200 ms hold
        voice = hold > 0;
        float target = (!enabled || voice) ? 1.0f : 0.0f;
        gain += (target - gain) * (target > gain ? 0.02f : 0.0006f);
        return x * gain;
    }
};

// Peak limiter, instant attack, ~100 ms release. Stereo interleaved.
struct Limiter {
    float g = 1;
    void Run(float* st, int n, float ceil) {
        for (int i = 0; i < n; i++) {
            float l = st[2 * i], r = st[2 * i + 1];
            float pk = std::max(fabsf(l), fabsf(r));
            float want = pk > ceil ? ceil / pk : 1.0f;
            if (want < g) g = want; else g += (1.0f - g) * 0.0002f;
            st[2 * i] = Clamp(l * g, -ceil, ceil);
            st[2 * i + 1] = Clamp(r * g, -ceil, ceil);
        }
    }
};

inline void HardClip(float* st, int n, float c) {
    for (int i = 0; i < 2 * n; i++) st[i] = Clamp(st[i], -c, c);
}
inline float PeakOf(const float* st, int n) {
    float p = 0;
    for (int i = 0; i < 2 * n; i++) p = std::max(p, fabsf(st[i]));
    return p;
}
// dst += src * gain, gain ramps linearly from *cur to target over the block (no zipper noise)
inline void MixRamp(float* dst, const float* src, int n, float& cur, float target) {
    float g = cur, step = (target - cur) / (float)std::max(n, 1);
    if (g == 0 && target == 0) return;
    for (int i = 0; i < n; i++) {
        g += step;
        dst[2 * i] += src[2 * i] * g;
        dst[2 * i + 1] += src[2 * i + 1] * g;
    }
    cur = target;
}
inline void GainRamp(float* st, int n, float& cur, float target) {
    float g = cur, step = (target - cur) / (float)std::max(n, 1);
    for (int i = 0; i < n; i++) { g += step; st[2 * i] *= g; st[2 * i + 1] *= g; }
    cur = target;
}

// Stereo FIFO that bridges two device clocks. The reader resamples very slightly
// (+-0.3%, cubic Hermite) to keep the fill level at the target: no drift, no clicks.
struct Ring {
    std::vector<float> b;
    uint64_t mask = 0, w = 0;
    double r = 0, fill = 0;
    bool primed = false;
    double target = 1200;  // frames kept queued at read time (~25 ms)

    void Init(int capFramesPow2 = 32768, double tgt = 1200) {
        b.assign((size_t)capFramesPow2 * 2, 0.0f);
        mask = (uint64_t)capFramesPow2 - 1;
        w = 0; r = 0; primed = false; target = tgt; fill = tgt;
    }
    void Reset() { r = (double)w; primed = false; }
    void Push(const float* st, int n) {
        for (int i = 0; i < n; i++) {
            uint64_t k = (w + i) & mask;
            b[2 * k] = st[2 * i]; b[2 * k + 1] = st[2 * i + 1];
        }
        w += n;
        if ((double)w - r > (double)mask - 4096) r = (double)w - target;  // overflow: nobody is reading
    }
    void PushMono(const float* m, int n) {
        for (int i = 0; i < n; i++) {
            uint64_t k = (w + i) & mask;
            b[2 * k] = b[2 * k + 1] = m[i];
        }
        w += n;
        if ((double)w - r > (double)mask - 4096) r = (double)w - target;
    }
    void PushSilence(int n) {
        for (int i = 0; i < n; i++) { uint64_t k = (w + i) & mask; b[2 * k] = b[2 * k + 1] = 0; }
        w += n;
        if ((double)w - r > (double)mask - 4096) r = (double)w - target;
    }
    // Writes n frames to out. Returns false (and writes silence) when starved.
    bool Read(float* out, int n) {
        double avail = (double)w - r;
        if (!primed) {
            if (avail >= target + n) { primed = true; fill = avail; }
            else { memset(out, 0, sizeof(float) * 2 * n); return false; }
        }
        if (avail > target * 5 + n) { r = (double)w - target - n; avail = target + n; fill = avail; }  // backlog
        fill += (avail - fill) * 0.05;
        double err = (fill - target) / target;
        double ratio = 1.0 + std::max(-0.003, std::min(0.003, err * 0.002));
        if (r + n * ratio + 3 > (double)w) {  // underrun -> silence, re-prime
            memset(out, 0, sizeof(float) * 2 * n);
            primed = false;
            r = std::max(r, (double)w - 2);
            return false;
        }
        for (int i = 0; i < n; i++) {
            double pos = r + i * ratio;
            uint64_t ip = (uint64_t)pos;
            float t = (float)(pos - (double)ip);
            for (int c = 0; c < 2; c++) {
                float y0 = b[2 * ((ip - 1) & mask) + c], y1 = b[2 * (ip & mask) + c];
                float y2 = b[2 * ((ip + 1) & mask) + c], y3 = b[2 * ((ip + 2) & mask) + c];
                float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                out[2 * i + c] = ((c3 * t + c2) * t + c1) * t + y1;
            }
        }
        r += n * ratio;
        return true;
    }
};
