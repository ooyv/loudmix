// Loudmix - the Fart EARRAPE mode (added in 1.10). These are real farts: 23 public domain
// recordings (res/farts.bin, made by tools/make_farts.py), each played a little faster or slower
// every time so you never hear the exact same one twice.
//
// FartVoice makes you talk in farts while every word stays clear: your voice goes through a long real
// fart (a vocoder) and flaps along with it. The real ones play in your pauses and answer every
// sentence, and get out of the way as soon as you speak again.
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
    struct Fart { std::vector<float> pcm; bool big = false; };
    std::vector<Fart> f;
    std::vector<int> small_, big_;

    bool Load(const uint8_t* p, size_t n) {
        static const int16_t step[89] = {7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
        static const int next[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
        f.clear(); small_.clear(); big_.clear();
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
            x.big = h[0] != 0;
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
            (x.big ? big_ : small_).push_back((int)f.size());
            f.push_back(std::move(x));
        }
        return !small_.empty() && !big_.empty();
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
    static constexpr int kB = 26, kPoly = 3;
    FartBank bank;
    std::vector<float> loop;  // the long farts joined into one endless fart: this is what you talk through
    Biquad m1[kB], m2[kB], c1[kB], c2[kB];
    float me[kB] = {}, ce[kB] = {};
    double lp = 0;
    float sp = 1, spTo = 1;
    Rng rng;
    FartPlayer pl[kPoly];
    int recent[6] = {-1, -1, -1, -1, -1, -1}, ri = 0;
    Biquad hi1, hi2;
    float fl = 0, flm = 0.1f;  // how open the fart is right now, and on average
    float env = 0, mute = 1, tail = 1, room = 1;
    int tailN = 0, late = 0, talkN = 0, quietN = 0;
    bool talking = false, answered = true;

    static void BandPass(Biquad& b, float fc, float q) {  // 0 dB at the peak
        float w = 2 * kPi * fc / kRate, al = sinf(w) / (2 * q);
        b.Set(al, 0, -al, 1 + al, -2 * cosf(w), 1 - al);
    }
    void Init(const uint8_t* data, size_t n) {
        loop.clear();
        if (!bank.Load(data, n)) return;
        const size_t xf = 1200;  // 50 ms crossfades
        for (int k : bank.big_) {
            const auto& v = bank.f[(size_t)k].pcm;
            if (v.size() < 26000 || k == 22) continue;  // only the long steady ones (22 has gaps, and gaps eat words)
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
    bool Playing() const { for (auto& p : pl) if (p.Playing()) return true; return false; }

    void Reset() {
        for (int i = 0; i < kB; i++) {
            float fc = 110.0f * powf(8200.0f / 110.0f, i / (float)(kB - 1));
            for (Biquad* b : {&m1[i], &m2[i], &c1[i], &c2[i]}) { *b = Biquad(); BandPass(*b, fc, 5.0f); }
            me[i] = 0; ce[i] = 0.1f;
        }
        for (auto& p : pl) p.pcm = nullptr;
        hi1 = Biquad(); hi2 = Biquad();
        hi1.HighPass(2200.0f, 0.7f); hi2.HighPass(2200.0f, 0.7f);
        fl = 0; flm = 0.1f;
        env = 0; tail = 1; tailN = late = talkN = quietN = 0;
        talking = false; answered = true;
    }
    // returns how long it lasts, in samples
    int Play(bool big, float slow, float fast, float gain) {
        const auto& from = big ? bank.big_ : bank.small_;
        int k = from[0];
        for (int tries = 0; tries < 12; tries++) {  // not one of the last few
            k = from[rng.Next() % from.size()];
            bool again = false;
            for (int r : recent) again |= r == k;
            if (!again) break;
        }
        recent[ri] = k;
        ri = (ri + 1) % 6;
        FartPlayer* p = &pl[0];
        for (auto& q : pl) if (!q.Playing()) { p = &q; break; }
        const auto& v = bank.f[(size_t)k].pcm;
        const float s = rng.In(slow, fast);
        p->Start(v, s, gain);
        return (int)((double)v.size() * 2.0 / s);
    }
    // the farts that are playing right now. ok: false while the mic is muted (a muted mic never farts)
    inline float Farts(bool ok) {
        mute += ((ok ? 1.0f : 0.0f) - mute) * 0.01f;
        float y = 0;
        room += ((talking ? 0.04f : 1.0f) - room) * 0.0008f;  // your words come first
        for (auto& p : pl) y += p.Run();
        return y * mute * room;
    }
    // after you let go: the last one gets 0.8 s to finish, then it fades
    inline float Tail(bool ok) {
        if (++tailN > (int)(0.8f * kRate)) tail *= 0.9998f;
        const float y = Farts(ok) * tail;
        if (tail < 0.001f) for (auto& p : pl) p.pcm = nullptr;
        return y;
    }

    // x: your voice, already leveled. farts: the real ones, to be mixed in on top
    inline float Run(float x, bool ok, float& farts) {
        static const float meA = Compressor::Coef(2.0f), meR = Compressor::Coef(12.0f), ceC = Compressor::Coef(25.0f), envR = Compressor::Coef(35.0f);
        const float a = fabsf(x);
        env = a > env ? a : a + (env - a) * envR;
        if (env > 0.10f) {
            if (!talking) {
                talking = true;
                spTo = rng.In(0.75f, 1.3f);  // every bit of speech gets its own fart pitch
                if (quietN > (int)(0.5f * kRate)) talkN = 0;
            }
            quietN = 0; answered = false; late = 0;
        } else if (env < 0.05f) talking = false;
        if (talking) {
            talkN++;
        } else {
            quietN++;
            if (quietN == (int)(0.2f * kRate) && talkN > (int)(0.3f * kRate)) Play(false, 0.85f, 1.3f, 0.9f);  // a short pause: a short one
            if (!answered && quietN > (int)(0.45f * kRate)) {  // you finished a sentence: a big one answers
                answered = true;
                if (talkN > (int)(0.35f * kRate)) {
                    const int len = Play(true, 0.75f, 1.1f, 1.15f);
                    talkN = 0;
                    if (rng.Uni() < 0.45f) late = len + (int)(rng.In(0.25f, 0.6f) * kRate);
                }
            }
            if (late > 0 && --late == 0) Play(false, 1.3f, 1.7f, 0.7f);  // and one shy little one, too late
        }
        sp += (spTo - sp) * 0.0004f;
        const float car = FartPlayer::At(loop, lp, true) + 0.03f * rng.Bi();  // the extra air makes S and T sounds
        lp += 0.5 * sp;
        if (lp >= (double)loop.size()) lp -= (double)loop.size();
        x += 1e-12f * rng.Bi();  // never pure silence: keeps the filters out of slow denormal math
        float y = 0;
        for (int i = 0; i < kB; i++) {
            const float m = fabsf(m2[i].Run(m1[i].Run(x))), c = c2[i].Run(c1[i].Run(car));
            me[i] = m + (me[i] - m) * (m > me[i] ? meA : meR);
            ce[i] = fabsf(c) + (ce[i] - fabsf(c)) * ceC;
            y += c * std::min(me[i] / (ce[i] + 0.002f), 40.0f);
        }
        farts = Farts(ok);
        const float open = std::min(1.0f, env / 0.06f);  // room noise is not speech: don't let it buzz
        const float ca = fabsf(car);
        fl = ca > fl ? ca + (fl - ca) * 0.9f : ca + (fl - ca) * 0.994f;  // each flap of the fart
        flm += (fl - flm) * 0.0006f;
        const float flap = std::min(1.8f, fl / (flm + 0.01f));
        const float z = x * (0.1f + 0.9f * flap * flap), hi = hi2.Run(hi1.Run(x));
        return (y * 0.7f + z * 0.6f + hi * 0.4f) * open * open;  // the fart, you flapping, and your crisp S and T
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
        add(18, 0.00f, 0.95f, 1.0f, 1.75f);  // numbers: the order in tools/farts.json
        add(16, 0.00f, 0.80f, 0.8f, 1.75f);
        add(4, 0.00f, 0.80f, 0.9f, 1.0f);
        add(14, 1.30f, 0.85f, 1.3f, 2.45f);
        add(15, 1.45f, 1.00f, 0.6f, 2.35f);
        add(2, 2.60f, 1.35f, 0.9f, 3.0f);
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
