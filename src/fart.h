// Loudmix - the Fart EARRAPE mode (added in 1.10). Your voice becomes a fart: a real recorded one
// takes the place of your vocal cords. It follows your pitch and loudness, and your mouth still
// shapes it into words (a vocoder), so people understand you. No separate fart sounds are played,
// except for the intro blast.
//
// The recordings are public domain (res/farts.bin, made by tools/make_farts.py).
#pragma once
#include "dsp.h"
#include <vector>

namespace er {

struct Rng {
    uint32_t s = 0x9E3779B9u;
    inline uint32_t Next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float Uni() { return (Next() >> 8) * (1.0f / 16777216.0f); }  // 0..1
    inline float Bi() { return Uni() * 2.0f - 1.0f; }                    // -1..1
    inline float In(float a, float b) { return a + (b - a) * Uni(); }
};

// The recordings, unpacked from res/farts.bin (IMA ADPCM, 24 kHz)
struct FartBank {
    struct Fart { std::vector<float> pcm; bool steady = false; };  // steady: long and even, good to talk through
    std::vector<Fart> f;

    bool Load(const uint8_t* p, size_t n) {
        static const int16_t step[89] = {7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
        static const int next[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
        f.clear();
        if (!p || n < 8 || memcmp(p, "FRT1", 4) != 0) return false;
        uint32_t count;
        memcpy(&count, p + 4, 4);
        size_t at = 8;
        for (uint32_t k = 0; k < count && at + 8 <= n; k++) {
            uint32_t h[2];
            memcpy(h, p + at, 8);
            at += 8;
            const size_t bytes = ((size_t)h[1] + 1) / 2;
            if (bytes > n - at) break;
            Fart x;
            x.steady = h[0] != 0;
            x.pcm.resize(h[1]);
            int pred = 0, idx = 0;
            for (uint32_t i = 0; i < h[1]; i++) {
                const int c = (p[at + i / 2] >> ((i & 1) * 4)) & 15, st = step[idx];
                int d = st >> 3;
                if (c & 4) d += st;
                if (c & 2) d += st >> 1;
                if (c & 1) d += st >> 2;
                pred = std::max(-32768, std::min(32767, (c & 8) ? pred - d : pred + d));
                idx = std::max(0, std::min(88, idx + next[c & 7]));
                x.pcm[i] = pred / 32768.0f;
            }
            at += bytes;
            f.push_back(std::move(x));
        }
        return f.size() == count;
    }
};

// One fart being played. speed 1 = as recorded.
struct FartPlayer {
    const std::vector<float>* pcm = nullptr;
    double pos = 0, inc = 0.5;
    float gain = 1;
    bool Playing() const { return pcm != nullptr; }
    void Start(const std::vector<float>& v, float speed, float g) { pcm = &v; pos = 0; inc = 0.5 * speed; gain = g; }
    static inline float At(const std::vector<float>& v, double p, bool loop) {  // cubic
        const int64_t n = (int64_t)v.size(), i = (int64_t)p;
        auto g = [&](int64_t k) { return loop ? v[(size_t)((k + n) % n)] : (k >= 0 && k < n ? v[(size_t)k] : 0.0f); };
        const float t = (float)(p - (double)i), a = g(i - 1), b = g(i), c = g(i + 1), d = g(i + 2);
        return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
    }
    inline float Run() {
        if (!pcm) return 0;
        if (pos >= (double)pcm->size()) { pcm = nullptr; return 0; }
        const float y = At(*pcm, pos, false) * gain;
        pos += inc;
        return y;
    }
};

struct FartVoice {
    static constexpr int kB = 26;
    FartBank bank;
    std::vector<float> loop;  // the steady farts joined into one endless fart: your new vocal cords
    double lp = 0;            // where we are in it
    float sp = 1;             // how fast it plays (its pitch)
    Rng rng;
    Biquad m1[kB], m2[kB], c1[kB], c2[kB], hi1, hi2, pl1, pl2;
    float me[kB] = {}, ce[kB] = {};
    float env = 0, body = 0;
    float fl = 0, flm = 0.1f;  // how open the fart is right now, and on average
    // pitch of the voice
    float pPrev = 0, pEnv = 0, hz = 0, avgHz = 0, last[3] = {};
    int pN = 0, lastI = 0;
    bool pArm = true;

    static void BandPass(Biquad& b, float fc, float q) {  // 0 dB at the peak
        float w = 2 * kPi * fc / kRate, al = sinf(w) / (2 * q);
        b.Set(al, 0, -al, 1 + al, -2 * cosf(w), 1 - al);
    }
    void Init(const uint8_t* data, size_t n) {
        loop.clear();
        if (!bank.Load(data, n)) { bank.f.clear(); return; }
        const size_t xf = 1200;  // 50 ms crossfades
        for (auto& k : bank.f) {
            const auto& v = k.pcm;
            if (!k.steady || v.size() < 10000) continue;
            const size_t from = 1500, to = v.size() - 4000;
            const size_t at = loop.size() >= xf ? loop.size() - xf : 0;
            const bool join = loop.size() >= xf;
            for (size_t i = from; i < to; i++) {
                const size_t o = at + (i - from);
                const float g = join && i - from < xf ? (float)(i - from) / xf : 1.0f;
                if (o < loop.size()) loop[o] = loop[o] * (1 - g) + v[i] * g;
                else loop.push_back(v[i]);
            }
        }
    }
    bool Ready() const { return !loop.empty(); }

    void Reset() {
        for (int i = 0; i < kB; i++) {
            float fc = 110.0f * powf(8200.0f / 110.0f, i / (float)(kB - 1));
            for (Biquad* b : {&m1[i], &m2[i], &c1[i], &c2[i]}) { *b = Biquad(); BandPass(*b, fc, 5.0f); }
            me[i] = 0; ce[i] = 0.1f;
        }
        for (Biquad* b : {&hi1, &hi2}) { *b = Biquad(); b->HighPass(2200.0f, 0.7f); }
        for (Biquad* b : {&pl1, &pl2}) { *b = Biquad(); b->LowPass(260.0f, 0.7f); }
        env = body = 0; fl = 0; flm = 0.1f;
        pPrev = pEnv = hz = avgHz = 0; pN = 0; pArm = true;
        last[0] = last[1] = last[2] = 0;
    }

    // How high you are speaking right now compared to your normal pitch (1 = normal). Measures the
    // time between upward zero crossings of the low end, median of three.
    inline float Pitch(float x) {
        const float l = pl2.Run(pl1.Run(x)), a = fabsf(l);
        pEnv = a > pEnv ? a : pEnv * 0.9993f;
        pN++;
        if (l < -0.25f * pEnv) pArm = true;
        if (pArm && l > 0 && pPrev <= 0 && pEnv > 0.02f) {
            const float f = (float)kRate / (float)pN;
            pArm = false; pN = 0;
            if (f > 65 && f < 420) {
                last[lastI] = f;
                lastI = (lastI + 1) % 3;
                const float m = std::max(std::min(last[0], last[1]), std::min(std::max(last[0], last[1]), last[2]));
                if (m > 0) { hz = m; avgHz = avgHz <= 0 ? m : avgHz + (m - avgHz) * 0.01f; }
            }
        }
        pPrev = l;
        return avgHz > 0 ? Clamp(hz / avgHz, 0.6f, 1.7f) : 1.0f;
    }

    // x: your voice, already leveled
    inline float Run(float x) {
        static const float meA = Compressor::Coef(2.0f), meR = Compressor::Coef(12.0f), ceC = Compressor::Coef(60.0f), envR = Compressor::Coef(35.0f), bodyR = Compressor::Coef(18.0f);
        const float a = fabsf(x);
        env = a > env ? a : a + (env - a) * envR;
        body = a > body ? a + (body - a) * 0.99f : a + (body - a) * bodyR;
        // the fart goes up and down with your voice
        sp += (0.85f * Pitch(x) - sp) * 0.002f;
        const float car = FartPlayer::At(loop, lp, true) + 0.03f * rng.Bi();  // the extra air makes S and T sounds
        lp += 0.5 * sp;
        if (lp >= (double)loop.size()) lp -= (double)loop.size();
        x += 1e-12f * rng.Bi();  // never pure silence: keeps the filters out of slow denormal math
        float y = 0;             // the fart, shaped by your mouth
        for (int i = 0; i < kB; i++) {
            const float m = fabsf(m2[i].Run(m1[i].Run(x))), c = c2[i].Run(c1[i].Run(car));
            me[i] = m + (me[i] - m) * (m > me[i] ? meA : meR);
            ce[i] = fabsf(c) + (ce[i] - fabsf(c)) * ceC;
            y += c * std::min(me[i] / (ce[i] + 0.002f), 40.0f);
        }
        const float open = std::min(1.0f, env / 0.06f);  // room noise is not speech: don't let it buzz
        const float ca = fabsf(car);
        fl = ca > fl ? ca + (fl - ca) * 0.9f : ca + (fl - ca) * 0.994f;  // each flap opens and shuts your voice
        flm += (fl - flm) * 0.0006f;
        const float flap = std::min(1.8f, fl / (flm + 0.01f));
        // the shaped fart, a crisp top so S and T stay clear, and the raw fart following your loudness
        return (y * (0.6f + 0.4f * flap * flap) + hi2.Run(hi1.Run(x)) * 0.3f + car * body * 0.8f) * open * open;
    }

    // The opening: three big ones at once the moment you press, a machine gun, and one last squeak.
    std::vector<float> MakeIntro() const {
        const int n = (int)(3.0f * kRate);
        std::vector<float> out(n, 0.0f);
        if (!Ready()) return out;
        auto add = [&](size_t k, float at, float speed, float gain, float stop) {
            if (k >= bank.f.size()) return;
            FartPlayer p;
            p.Start(bank.f[k].pcm, speed, gain);
            for (int i = (int)(at * kRate); i < n && p.Playing(); i++) {
                const float left = (stop * kRate - i) / (0.06f * kRate);
                if (left <= 0) break;
                out[(size_t)i] += p.Run() * std::min(1.0f, left);
            }
        };
        add(6, 0.00f, 0.95f, 1.0f, 1.75f);  // numbers: the order in tools/farts.json
        add(4, 0.00f, 0.80f, 0.8f, 1.75f);
        add(1, 0.00f, 0.80f, 0.9f, 1.0f);
        add(2, 1.30f, 0.85f, 1.3f, 2.45f);
        add(3, 1.45f, 1.00f, 0.6f, 2.35f);
        add(0, 2.60f, 1.35f, 0.9f, 3.0f);
        // a tiled bathroom: four short echoes, each one feeding back
        std::vector<float> wet(n, 0.0f);
        for (int d : {1423, 1789, 2237, 2741}) {
            std::vector<float> c(n, 0.0f);
            for (int i = 0; i < n; i++) {
                c[(size_t)i] = out[(size_t)i] + (i >= d ? c[(size_t)(i - d)] * 0.62f : 0.0f);
                if (i >= d) wet[(size_t)i] += c[(size_t)(i - d)] * 0.25f;
            }
        }
        for (int i = 0; i < n; i++) {
            const float fade = std::min(1.0f, (n - i) / 2400.0f);
            out[(size_t)i] = Clamp(tanhf((out[(size_t)i] + wet[(size_t)i] * 0.35f) * 2.6f) * 1.03f, -1.0f, 1.0f) * fade;
        }
        return out;
    }
};

}  // namespace er
