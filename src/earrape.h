// Loudmix - the "chaos" EARRAPE modes (added in 1.8). Clear, Crunchy and Destroyed stay in
// engine.cpp exactly as they were; everything here only runs for the newer modes.
//
// Some modes open with an intro blast (an explosion, an air horn, a bass drop). The intro
// sounds are made once, in code, when the engine starts: no sound files ship with Loudmix.
#pragma once
#include "dsp.h"
#include <vector>

enum EarrapeStyle {
    ER_CLEAR, ER_CRUNCHY, ER_DESTROYED,                              // the originals (1.x)
    ER_NUKE, ER_AIRHORN, ER_BASSDROP, ER_FRIED, ER_GLITCH, ER_DOOM,  // chaos modes (1.8)
    ER_COUNT
};
static constexpr int kFirstChaos = ER_NUKE;

namespace er {

inline bool HasIntro(int style) { return style == ER_NUKE || style == ER_AIRHORN || style == ER_BASSDROP; }

struct Rng {
    uint32_t s = 0x9E3779B9u;
    inline uint32_t Next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float Uni() { return (Next() >> 8) * (1.0f / 16777216.0f); }  // 0..1
    inline float Bi() { return Uni() * 2.0f - 1.0f; }                    // -1..1
};

inline void Normalize(std::vector<float>& v, float peak) {
    float m = 0;
    for (float x : v) m = std::max(m, fabsf(x));
    if (m > 0) for (float& x : v) x *= peak / m;
}
inline void FadeOut(std::vector<float>& v, int n) {
    n = std::min<int>(n, (int)v.size());
    for (int i = 0; i < n; i++) v[v.size() - 1 - i] *= (float)i / (float)n;
}

// A nuke: a cracking blast, a huge falling boom, rumble, flying debris, then the ear-ringing
// whine you hear in films after an explosion. Pushed hard into clipping on purpose.
inline std::vector<float> MakeExplosion() {
    const int n = (int)(3.4f * kRate);
    std::vector<float> boom(n), rumble(n), debris(n), out(n);
    Rng r;
    double ph = 0;
    float b1 = 0, b2 = 0, hp = 0, prev = 0;
    for (int i = 0; i < n; i++) {
        float t = i / (float)kRate;
        float f = 26.0f + 95.0f * expf(-t / 0.22f);  // the boom falls from ~120 Hz to a sub rumble
        ph += 2.0 * kPi * f / kRate;
        float env = (1.0f - expf(-t / 0.004f)) * expf(-t / 0.95f);
        boom[i] = (float)(sin(ph) + 0.35 * sin(2.0 * ph + 0.3)) * env;
        float w = r.Bi();
        b1 += (w - b1) * 0.02f;   // brown-ish noise for the rumble
        b2 += (b1 - b2) * 0.05f;
        rumble[i] = b2 * expf(-t / 1.25f) * (1.0f - expf(-t / 0.03f));
        float spark = (r.Uni() < 0.0025f * expf(-t / 0.7f)) ? r.Bi() : 0.0f;  // debris crackle
        hp = 0.6f * (hp + spark - prev);
        prev = spark;
        debris[i] = hp;
    }
    Normalize(boom, 1.0f);
    Normalize(rumble, 1.0f);
    Normalize(debris, 1.0f);
    for (int i = 0; i < n; i++) {
        float t = i / (float)kRate;
        float crack = r.Bi() * expf(-t / 0.018f) * 1.6f;
        float x = boom[i] * 1.5f + rumble[i] * 1.1f + crack + debris[i] * 0.5f * (t > 0.05f);
        x = Clamp(tanhf(x * 6.0f) * 1.15f, -1.0f, 1.0f);  // fully blown out
        // tinnitus: a pure whine that rises as the blast dies down
        float ring = sinf(2.0f * kPi * 3700.0f * t) * 0.09f * Clamp((t - 0.35f) / 0.4f, 0.0f, 1.0f) * expf(-std::max(0.0f, t - 0.75f) / 1.0f);
        out[i] = Clamp(x * expf(-std::max(0.0f, t - 1.6f) / 0.5f) + ring, -1.0f, 1.0f);
    }
    FadeOut(out, 2400);
    return out;
}

// An air horn: BWAA - BWA - BWAAAAAA. Three detuned saw stacks, a bend into each note, a
// stadium slapback, then clipped.
inline std::vector<float> MakeAirHorn() {
    const int n = (int)(2.5f * kRate);
    std::vector<float> out(n);
    static const float blasts[3][2] = {{0.00f, 0.16f}, {0.27f, 0.40f}, {0.53f, 1.85f}};
    static const float freqs[5] = {349.2f, 351.0f, 440.0f, 523.3f, 525.6f};
    double ph[5] = {};
    Biquad hp, pk, lp;
    hp.HighPass(220.0f, 0.7f);
    pk.Peak(1500.0f, 7.0f, 0.8f);
    lp.LowPass(7000.0f, 0.7f);
    float env = 0;
    for (int i = 0; i < n; i++) {
        float t = i / (float)kRate, target = 0, since = 0;
        for (auto& b : blasts) if (t >= b[0] && t < b[1]) { target = 1; since = t - b[0]; }
        env += (target - env) * (target > env ? 0.006f : 0.0012f);
        float bend = 1.0f - 0.06f * expf(-since / 0.04f) + 0.004f * sinf(2.0f * kPi * 6.0f * t);
        float x = 0;
        for (int k = 0; k < 5; k++) {
            ph[k] += freqs[k] * bend / kRate;
            ph[k] -= floor(ph[k]);
            x += (float)(2.0 * ph[k] - 1.0);
        }
        out[i] = lp.Run(pk.Run(hp.Run(x * 0.25f * env)));
    }
    Normalize(out, 1.0f);
    for (float& x : out) x = Clamp(tanhf(x * 3.5f) * 1.1f, -1.0f, 1.0f);
    // stadium slapback, after the distortion so the gaps between blasts stay audible
    const int d = (int)(0.12f * kRate);
    for (int i = n - 1; i >= d; i--) out[i] += 0.22f * out[i - d];
    Normalize(out, 1.0f);
    FadeOut(out, 4800);
    return out;
}

// An 808 bass drop: a kick click into a long, falling, distorted sub.
inline std::vector<float> MakeBassDrop() {
    const int n = (int)(2.4f * kRate);
    std::vector<float> out(n);
    Rng r;
    double ph = 0;
    for (int i = 0; i < n; i++) {
        float t = i / (float)kRate;
        float f = 38.0f + 90.0f * expf(-t / 0.09f) - 6.0f * t;
        ph += 2.0 * kPi * f / kRate;
        float env = (1.0f - expf(-t / 0.002f)) * expf(-t / 1.1f);
        float x = (float)sin(ph) * env * 1.3f + r.Bi() * expf(-t / 0.004f) * 0.8f;
        out[i] = Clamp(tanhf(x * 4.0f) * 1.1f, -1.0f, 1.0f);
    }
    Normalize(out, 1.0f);
    FadeOut(out, 4800);
    return out;
}

// Per-mode voice wrecker. Run() is called for every mic sample while a chaos mode is picked.
struct Chaos {
    std::vector<float> intros[3];  // nuke, air horn, bass drop
    const float* intro = nullptr;
    size_t introLen = 0, introPos = 0;
    bool wasOn = false;
    int style = -1;

    Compressor agc;
    Biquad hp, pres, bass, lp1, lp2, sub1, sub2;
    MonoLimiter lim;
    // bass drop: octave-down sub generator
    float subSign = 1, subEnv = 0, lastLp = 0;
    bool armed = true;
    // deep fried: sample-and-hold crusher
    float held = 0, holdPh = 1;
    // glitch: last second of voice, a little state machine of stutters, speed jumps and reverses
    std::vector<float> gb;
    size_t gw = 0;
    int gMode = 0, gLeft = 0, gLen = 0, gCount = 0;
    double gStart = 0, gRead = 0, gSpeed = 1;
    Rng rng;
    // doom echo
    std::vector<float> db;
    size_t dw = 0;
    Biquad dLp, dHp;

    void Init() {
        intros[0] = MakeExplosion();
        intros[1] = MakeAirHorn();
        intros[2] = MakeBassDrop();
        gb.assign(65536, 0.0f);
        db.assign(65536, 0.0f);
    }
    bool IntroPlaying() const { return intro && introPos < introLen; }

    void SetStyle(int s) {
        style = s;
        agc = Compressor();
        hp = Biquad(); pres = Biquad(); bass = Biquad(); lp1 = Biquad(); lp2 = Biquad(); sub1 = Biquad(); sub2 = Biquad();
        dLp = Biquad(); dHp = Biquad();
        lim = MonoLimiter();
        hp.HighPass(s == ER_BASSDROP ? 40.0f : 90.0f, 0.707f);
        switch (s) {
            case ER_NUKE:     pres.Peak(2600.0f, 6.0f, 0.9f); bass.LowShelfQ(120.0f, 10.0f, 0.7f); break;
            case ER_AIRHORN:  pres.Peak(2800.0f, 5.0f, 0.9f); bass.LowShelfQ(130.0f, 6.0f, 0.7f); break;
            case ER_BASSDROP: pres.Peak(2500.0f, 2.0f, 0.9f); bass.LowShelfQ(90.0f, 16.0f, 0.6f); break;
            case ER_FRIED:    pres.Peak(3200.0f, 10.0f, 0.7f); bass.LowShelfQ(150.0f, 6.0f, 0.7f); break;
            case ER_GLITCH:   pres.Peak(2800.0f, 5.0f, 0.9f); bass.LowShelfQ(130.0f, 6.0f, 0.7f); break;
            default:          pres.Peak(2400.0f, 4.0f, 0.9f); bass.LowShelfQ(120.0f, 8.0f, 0.7f); break;
        }
        lp1.LowPass(320.0f, 0.7f); lp2.LowPass(320.0f, 0.7f);
        sub1.LowPass(150.0f, 0.7f); sub2.LowPass(150.0f, 0.7f);
        dLp.LowPass(3800.0f, 0.6f); dHp.HighPass(140.0f, 0.6f);
        subSign = 1; subEnv = 0; lastLp = 0; armed = true;
        held = 0; holdPh = 1;
        gMode = 0; gLeft = (int)(0.25f * kRate); gCount = 0; gSpeed = 1;
        std::fill(gb.begin(), gb.end(), 0.0f);
        std::fill(db.begin(), db.end(), 0.0f);
    }

    // x: the mic sample after the normal chain. on: EARRAPE is held/locked. introOk: false while
    // the mic is muted (a muted mic never blasts). power: the Power slider (10..40 dB).
    inline float Run(float x, int s, float power, bool on, bool introOk) {
        if (s != style) SetStyle(s);
        if (on && !wasOn && HasIntro(s) && introOk) {
            const auto& v = intros[s == ER_NUKE ? 0 : s == ER_AIRHORN ? 1 : 2];
            intro = v.data(); introLen = v.size(); introPos = 0;
        }
        wasOn = on;
        float y = x;
        if (on) y = Wreck(x, s, power);
        else if (s == ER_DOOM) y = x + DoomTail();
        if (IntroPlaying()) {
            float g = std::min(1.0f, DbToLin((power - 30.0f) * 0.5f));
            float in = introOk ? intro[introPos] * g : 0.0f;
            introPos++;
            y = Clamp(y * (on ? 0.7f : 1.0f) + in, -1.0f, 1.0f);
        }
        return y;
    }

    inline float Wreck(float x, int s, float power) {
        static const float agcAtk = Compressor::Coef(2.0f), agcRel = Compressor::Coef(150.0f), agcMk = DbToLin(22.0f);
        x = agc.Run(x, -34.0f, 8.0f, agcAtk, agcRel, agcMk);  // level the voice first (like Clear / Crunchy)
        x = hp.Run(x);
        switch (s) {
            case ER_NUKE: {  // the loudest voice there is: max drive, hard clipped
                x = pres.Run(bass.Run(x));
                x = Clamp(tanhf(x * DbToLin(power * 0.8f)) * 1.35f, -1.0f, 1.0f);
                return x;
            }
            case ER_AIRHORN: {
                x = pres.Run(bass.Run(x));
                x = tanhf(x * DbToLin(power * 0.65f));
                return lim.Run(x * 1.05f, 0.98f);
            }
            case ER_BASSDROP: {
                // octave-down sub: a flip-flop on the voice's low band, shaped by its level
                float l = lp2.Run(lp1.Run(x));
                float a = fabsf(l);
                subEnv = a > subEnv ? a + (subEnv - a) * 0.99f : a + (subEnv - a) * 0.9995f;
                float th = subEnv * 0.2f;
                if (armed && l > th && lastLp <= th) { subSign = -subSign; armed = false; }
                if (l < -th) armed = true;
                lastLp = l;
                float sub = sub2.Run(sub1.Run(subSign * subEnv));
                x = bass.Run(x * 0.7f + sub * 4.0f);
                x = pres.Run(x);
                x = tanhf(x * DbToLin(power * 0.55f));
                return lim.Run(x * 1.05f, 0.98f);
            }
            case ER_FRIED: {  // deep fried: crushed to ~5 kHz and 4 bits, harsh and blown out
                x = pres.Run(bass.Run(x));
                x = Clamp(x * DbToLin(power * 0.7f), -1.0f, 1.0f);
                holdPh += 5200.0f / kRate;
                if (holdPh >= 1.0f) { holdPh -= 1.0f; held = x; }
                const float q = 7.0f;  // ~4 bits
                return Clamp(floorf(held * q + 0.5f) / q, -1.0f, 1.0f);
            }
            case ER_GLITCH: {
                x = pres.Run(bass.Run(x));
                float y = Glitch(x);
                y = tanhf(y * DbToLin(power * 0.6f));
                return lim.Run(y * 1.05f, 0.98f);
            }
            case ER_DOOM: default: {
                x = pres.Run(bass.Run(x));
                float d = DoomFeed(x);
                float y = tanhf((x + d * 0.9f) * DbToLin(power * 0.5f));
                return lim.Run(y * 1.05f, 0.98f);
            }
        }
    }

    // ---- glitch
    inline float GbAt(double pos) const {  // linear-interpolated read from the glitch buffer
        const size_t m = gb.size() - 1;
        double f = floor(pos);
        size_t i = (size_t)(int64_t)f & m;
        float fr = (float)(pos - f);
        return gb[i] + (gb[(i + 1) & m] - gb[i]) * fr;
    }
    inline float Glitch(float x) {
        const size_t m = gb.size() - 1;
        gb[gw & m] = x;
        gw++;
        if (--gLeft <= 0) {  // pick what happens next
            if (gMode != 0) { gMode = 0; gLeft = (int)((0.12f + 0.35f * rng.Uni()) * kRate); }
            else {
                float u = rng.Uni();
                if (u < 0.45f) {         // stutter: repeat the last 30..110 ms 3..7 times
                    gMode = 1; gLen = (int)((0.03f + 0.08f * rng.Uni()) * kRate);
                    gCount = 3 + (int)(rng.Uni() * 5);
                    gStart = (double)gw - gLen; gRead = gStart; gLeft = gLen * gCount;
                } else if (u < 0.65f) {  // chipmunk burst: play the last 0.4 s at double speed
                    gMode = 2; gSpeed = 2.0; gRead = (double)gw - 0.4 * kRate; gLeft = (int)(0.3f * kRate);
                } else if (u < 0.8f) {   // slow-mo demon: half speed
                    gMode = 2; gSpeed = 0.5; gRead = (double)gw - 0.05 * kRate; gLeft = (int)(0.4f * kRate);
                } else if (u < 0.92f) {  // reverse the last 150..300 ms
                    gMode = 3; gLen = (int)((0.15f + 0.15f * rng.Uni()) * kRate);
                    gRead = (double)gw; gLeft = gLen;
                } else {                 // dropout buzz
                    gMode = 4; gLeft = (int)((0.04f + 0.06f * rng.Uni()) * kRate);
                }
            }
        }
        switch (gMode) {
            case 1: {
                float y = GbAt(gRead);
                gRead += 1.0;
                if (gRead >= gStart + gLen) gRead = gStart;
                return y;
            }
            case 2: { float y = GbAt(gRead); gRead += gSpeed; return y; }
            case 3: { gRead -= 1.0; return GbAt(gRead); }
            case 4: return ((gw / 60) & 1) ? 0.35f : -0.35f;  // 400 Hz square buzz
            default: return x;
        }
    }

    // ---- doom echo: two taps feeding back through a saturator, so it piles into a wall
    inline float DoomTaps() const {
        const size_t m = db.size() - 1;
        const size_t t1 = (size_t)(0.11f * kRate), t2 = (size_t)(0.17f * kRate);
        return db[(dw - t1) & m] * 0.62f + db[(dw - t2) & m] * 0.5f;
    }
    inline float DoomFeed(float x) {
        float d = DoomTaps();
        db[dw & (db.size() - 1)] = dHp.Run(dLp.Run(tanhf(x + d * 0.8f)));
        dw++;
        return d;
    }
    inline float DoomTail() {  // after release: the echo dies away instead of stopping dead
        float d = DoomTaps();
        db[dw & (db.size() - 1)] = dHp.Run(dLp.Run(tanhf(d * 0.6f)));
        dw++;
        return d * 0.6f;
    }
};

}  // namespace er
