// Loudmix - the "chaos" EARRAPE modes (added in 1.8). Clear, Crunchy and Destroyed stay in
// engine.cpp exactly as they were; everything here only runs for the newer modes.
//
// Fart uses real recordings (see fart.h).
// Some modes open with an intro blast (an explosion, an air horn, a bass drop, an error storm,
// sirens, a fart). The intro
// sounds are made once, in code, when the engine starts.
#pragma once
#include "dsp.h"
#include "fart.h"
#include <vector>

enum EarrapeStyle {
    ER_CLEAR, ER_CRUNCHY, ER_DESTROYED,                              // the originals (1.x)
    ER_NUKE, ER_AIRHORN, ER_BASSDROP, ER_FRIED, ER_GLITCH, ER_DOOM,  // chaos modes (1.8)
    ER_SYSERR, ER_SIREN,                                             // more intros (1.9)
    ER_FART,                                                         // real farts (1.10)
    ER_COUNT
};
static constexpr int kFirstChaos = ER_NUKE;

namespace er {

inline bool HasIntro(int style) {
    return style == ER_NUKE || style == ER_AIRHORN || style == ER_BASSDROP || style == ER_SYSERR || style == ER_SIREN || style == ER_FART;
}
inline int IntroIndex(int style) {
    switch (style) {
        case ER_NUKE: return 0;
        case ER_AIRHORN: return 1;
        case ER_BASSDROP: return 2;
        case ER_SYSERR: return 3;
        case ER_SIREN: return 4;
        default: return 5;  // ER_FART
    }
}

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

// One "error ding": an original two-note falling chime (bell partials), not any real OS sound.
inline void AddErrorDing(std::vector<float>& out, int at, float pitch, float gain) {
    static const float notes[2] = {880.0f, 659.3f};  // A5 then E5
    static const float parts[4][2] = {{1.0f, 1.0f}, {2.0f, 0.45f}, {3.0f, 0.18f}, {4.2f, 0.12f}};
    const int len = (int)(0.42f * kRate), half = (int)(0.075f * kRate);
    for (int i = 0; i < len && at + i < (int)out.size(); i++) {
        float t = i / (float)kRate, x = 0;
        for (int nIdx = 0; nIdx < 2; nIdx++) {
            float tn = t - nIdx * half / (float)kRate;
            if (tn < 0) continue;
            float env = (1.0f - expf(-tn / 0.002f)) * expf(-tn / (nIdx ? 0.16f : 0.07f));
            for (auto& p : parts) x += sinf(2.0f * kPi * notes[nIdx] * pitch * p[0] * tn) * p[1] * env;
        }
        out[at + i] += x * gain;
    }
}

// System error: dings that speed up and pile on top of each other, climb in pitch, overload,
// then the "PC froze" buzz: a tiny loop of the last 40 ms stuck on repeat, crushed.
inline std::vector<float> MakeSystemError() {
    const int n = (int)(3.0f * kRate);
    std::vector<float> out(n, 0.0f);
    float t = 0, gap = 0.3f, pitch = 1.0f;
    int k = 0;
    while (t < 1.95f) {
        AddErrorDing(out, (int)(t * kRate), pitch, 0.5f + 0.04f * k);
        t += gap;
        gap = std::max(0.035f, gap * 0.8f);
        pitch *= (k % 3 == 2) ? 1.12f : 1.03f;
        k++;
    }
    for (int i = 0; i < (int)(2.05f * kRate); i++) {  // the overload grows as the dings stack up
        float tt = i / (float)kRate;
        out[i] = tanhf(out[i] * (1.5f + 4.0f * tt));
    }
    // freeze: loop 40 ms from just before 2.0 s, bitcrushed, for the rest of the intro
    const int loop = (int)(0.04f * kRate), from = (int)(1.96f * kRate), start = (int)(2.05f * kRate);
    for (int i = start; i < n; i++) {
        float x = out[from + (i - start) % loop];
        x = floorf(Clamp(x * 1.6f, -1.0f, 1.0f) * 5.0f + 0.5f) / 5.0f;
        float tail = (float)(i - start) / (float)(n - start);
        out[i] = x * (tail < 0.85f ? 1.0f : (1.0f - tail) / 0.15f);
    }
    Normalize(out, 1.0f);
    FadeOut(out, 480);
    return out;
}

// Sirens: a slow wail and a fast yelp on top of each other, getting louder, then a piercing
// whistle that climbs past 4 kHz.
inline std::vector<float> MakeSirens() {
    const int n = (int)(3.1f * kRate);
    std::vector<float> out(n);
    double p1 = 0, p2 = 0, p3 = 0;
    Biquad hp;
    hp.HighPass(300.0f, 0.7f);
    for (int i = 0; i < n; i++) {
        float t = i / (float)kRate, x = 0;
        if (t < 2.3f) {
            float wail = 650.0f + 650.0f * (0.5f - 0.5f * cosf(2.0f * kPi * t / 1.15f));  // up and down every 1.15 s
            float yelp = 900.0f + 700.0f * fabsf(fmodf(t * 7.0f, 2.0f) - 1.0f);         // fast triangle sweep
            p1 += wail / kRate; p1 -= floor(p1);
            p2 += yelp / kRate; p2 -= floor(p2);
            float sq1 = p1 < 0.5 ? 1.0f : -1.0f, saw2 = (float)(2.0 * p2 - 1.0);
            float swell = 0.55f + 0.45f * Clamp(t / 1.6f, 0.0f, 1.0f);
            x = (sq1 * 0.55f + saw2 * 0.45f) * swell;
        }
        if (t > 2.1f) {  // the very high whistle, overlapping the end of the sirens
            float tw = t - 2.1f;
            float f = 3000.0f + 1800.0f * Clamp(tw / 0.5f, 0.0f, 1.0f);
            p3 += f / kRate; p3 -= floor(p3);
            float env = Clamp(tw / 0.05f, 0.0f, 1.0f);
            x += (float)sin(2.0 * kPi * p3) * 1.1f * env + (p3 < 0.5 ? 0.25f : -0.25f) * env;
        }
        out[i] = Clamp(tanhf(hp.Run(x) * 2.6f) * 1.08f, -1.0f, 1.0f);
    }
    Normalize(out, 1.0f);
    FadeOut(out, 1200);
    return out;
}

// Per-mode voice wrecker. Run() is called for every mic sample while a chaos mode is picked.
struct Chaos {
    std::vector<float> intros[6];  // nuke, air horn, bass drop, system error, sirens, fart
    std::vector<float> ding;       // one error ding, dropped into the voice now and then
    size_t dingPos = SIZE_MAX;
    int dingWait = 0;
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
    // siren: an octave-up pitch shifter (two crossfaded read heads on a short delay line)
    std::vector<float> ps;
    size_t pw = 0;
    float pph = 0;
    FartVoice fart;
    // doom echo
    std::vector<float> db;
    size_t dw = 0;
    Biquad dLp, dHp;

    void Init(const uint8_t* farts, size_t fartsLen) {  // the recordings for Fart (res/farts.bin)
        intros[0] = MakeExplosion();
        intros[1] = MakeAirHorn();
        intros[2] = MakeBassDrop();
        intros[3] = MakeSystemError();
        intros[4] = MakeSirens();
        fart.Init(farts, fartsLen);
        intros[5] = fart.MakeIntro();
        ding.assign((size_t)(0.45f * kRate), 0.0f);
        AddErrorDing(ding, 0, 1.0f, 0.6f);
        ps.assign(4096, 0.0f);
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
            case ER_SYSERR:   pres.Peak(3000.0f, 6.0f, 0.8f); bass.LowShelfQ(130.0f, 5.0f, 0.7f); break;
            case ER_SIREN:    pres.Peak(3500.0f, 7.0f, 0.8f); bass.LowShelfQ(150.0f, -4.0f, 0.7f); break;
            case ER_FART:     pres.Peak(2500.0f, 3.0f, 0.6f); bass.LowShelfQ(220.0f, -3.0f, 0.7f); break;
            default:          pres.Peak(2400.0f, 4.0f, 0.9f); bass.LowShelfQ(120.0f, 8.0f, 0.7f); break;
        }
        lp1.LowPass(320.0f, 0.7f); lp2.LowPass(320.0f, 0.7f);
        sub1.LowPass(150.0f, 0.7f); sub2.LowPass(150.0f, 0.7f);
        dLp.LowPass(3800.0f, 0.6f); dHp.HighPass(140.0f, 0.6f);
        fart.Reset();
        subSign = 1; subEnv = 0; lastLp = 0; armed = true;
        held = 0; holdPh = 1;
        dingPos = SIZE_MAX; dingWait = (int)(1.2f * kRate);
        std::fill(ps.begin(), ps.end(), 0.0f); pw = 0; pph = 0;
        gMode = 0; gLeft = (int)(0.25f * kRate); gCount = 0; gSpeed = 1;
        std::fill(gb.begin(), gb.end(), 0.0f);
        std::fill(db.begin(), db.end(), 0.0f);
    }

    // x: the mic sample after the normal chain. on: EARRAPE is held/locked. introOk: false while
    // the mic is muted (a muted mic never blasts). power: the Power slider (10..40 dB).
    inline float Run(float x, int s, float power, bool on, bool introOk) {
        if (s != style) SetStyle(s);
        if (on && !wasOn && HasIntro(s) && introOk) {
            const auto& v = intros[IntroIndex(s)];
            intro = v.data(); introLen = v.size(); introPos = 0;
        }
        if (on && !wasOn && s == ER_FART) fart.Reset();
        wasOn = on;
        float y = x;
        if (on) y = Wreck(x, s, power, introOk);
        else if (s == ER_DOOM) y = x + DoomTail();
        else if (s == ER_FART && fart.Playing()) y = Clamp(x + tanhf(fart.Tail(introOk) * DbToLin((power - 10.0f) * 0.5f)), -1.0f, 1.0f);  // let it finish
        if (IntroPlaying()) {
            float g = std::min(1.0f, DbToLin((power - 30.0f) * 0.5f));
            float in = introOk ? intro[introPos] * g : 0.0f;
            introPos++;
            y = Clamp(y * (on ? 0.7f : 1.0f) + in, -1.0f, 1.0f);
        }
        return y;
    }

    inline float Wreck(float x, int s, float power, bool micOk) {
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
            case ER_SYSERR: {  // crunchy, lightly crushed, and error dings pop in while you talk
                x = pres.Run(bass.Run(x));
                x = tanhf(x * DbToLin(power * 0.65f));
                holdPh += 11000.0f / kRate;
                if (holdPh >= 1.0f) { holdPh -= 1.0f; held = x; }
                float y = floorf(held * 15.0f + 0.5f) / 15.0f;
                if (dingPos < ding.size()) y += ding[dingPos++];
                else if (fabsf(x) > 0.3f && --dingWait <= 0) {  // only while you're talking
                    dingPos = 0;
                    dingWait = (int)((1.5f + 2.0f * rng.Uni()) * kRate);
                }
                return lim.Run(y * 1.05f, 0.98f);
            }
            case ER_SIREN: {  // your voice an octave up, screaming
                x = Octave(x);
                x = pres.Run(bass.Run(x));
                x = tanhf(x * DbToLin(power * 0.7f));
                return lim.Run(x * 1.05f, 0.98f);
            }
            case ER_FART: {  // you talk through a fart but stay readable, and real ones play in your pauses
                if (!fart.Ready()) return x;
                float farts = 0;
                x = pres.Run(bass.Run(fart.Run(x, micOk, farts)));
                x = tanhf(x * DbToLin(power * 0.36f)) * 0.85f;  // gentle: hard clipping is what makes words unreadable
                x += tanhf(farts * DbToLin((power - 10.0f) * 0.5f));  // the real ones stay out of the EQ: they're already perfect
                return lim.Run(x * 1.05f, 0.98f);
            }
            case ER_DOOM: default: {
                x = pres.Run(bass.Run(x));
                float d = DoomFeed(x);
                float y = tanhf((x + d * 0.9f) * DbToLin(power * 0.5f));
                return lim.Run(y * 1.05f, 0.98f);
            }
        }
    }

    // ---- octave up: two read heads 20 ms apart sweep through a 40 ms window at double speed
    inline float Octave(float x) {
        const size_t m = ps.size() - 1;
        const float W = 0.04f * kRate;
        ps[pw & m] = x;
        float y = 0;
        for (int h = 0; h < 2; h++) {
            float ph = pph + h * 0.5f;
            if (ph >= 1.0f) ph -= 1.0f;
            double pos = (double)pw - (double)(1.0f - ph) * W - 2.0;  // the delay shrinks: plays back twice as fast
            double f = floor(pos);
            size_t i = (size_t)(int64_t)f & m;
            float fr = (float)(pos - f);
            float s = ps[i] + (ps[(i + 1) & m] - ps[i]) * fr;
            y += s * sinf(kPi * ph);  // each head fades out where it jumps
        }
        pph += 1.0f / W;
        if (pph >= 1.0f) pph -= 1.0f;
        pw++;
        return y;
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
