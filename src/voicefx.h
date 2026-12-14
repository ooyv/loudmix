// Loudmix - voice changer engine.
// Pitch and throat shape (formants) are changed separately with pitch-synchronous overlap-add
// (PSOLA): the voice is cut into one-period grains at each vocal-cord pulse, every grain is
// squeezed or stretched (throat shape), and the grains are laid down again at the new pitch.
// Everything here runs on the audio thread: no allocations after construction.
#pragma once
#include "dsp.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace vfx {

static constexpr float kSR = (float)kRate;

inline float Hermite(const float* r, int mask, double pos) {
    int64_t i = (int64_t)floor(pos);
    float f = (float)(pos - (double)i);
    float xm = r[(i - 1) & mask], x0 = r[i & mask], x1 = r[(i + 1) & mask], x2 = r[(i + 2) & mask];
    float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

struct Rng {
    uint32_t s = 0x9E3779B9u;
    inline float Uni() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s & 0xFFFFFF) / 8388608.0f - 1.0f; }  // -1..1
};

// ------------------------------------------------------------------ pitch tracker (YIN at 12 kHz)
class PitchTracker {
public:
    static constexpr int kDecN = 4096, kDecMask = kDecN - 1;
    static constexpr int kTauMin = 12, kTauMax = 160, kW = 128;  // 1000 Hz .. 75 Hz
    static constexpr int kHop = 256;                              // one estimate every 5.3 ms
    struct Frame { float period = 0; bool voiced = false; float clarity = 0; };

    PitchTracker() { lp1_.LowPass(2400.0f); lp2_.LowPass(2400.0f); }
    // Feed one 48 kHz sample. Returns true when a new frame estimate is ready.
    inline bool Push(float x) {
        float y = lp2_.Run(lp1_.Run(x));
        if (++ph_ == 4) { ph_ = 0; dec_[nDec_++ & kDecMask] = y; }
        if (++hopPh_ == kHop) { hopPh_ = 0; Analyze(); return true; }
        return false;
    }
    Frame last;
private:
    Biquad lp1_, lp2_;
    float dec_[kDecN] = {};
    int64_t nDec_ = 0;
    int ph_ = 0, hopPh_ = 0;
    float prevP_ = 0;
    int unvoicedRun_ = 99;
    float hist_[3] = {0, 0, 0};
    int histN_ = 0;

    void Analyze() {
        const int len = kW + kTauMax;
        if (nDec_ < len) { last = Frame(); return; }
        float x[kW + kTauMax];
        int64_t base = nDec_ - len;
        double e = 0;
        for (int j = 0; j < len; j++) { x[j] = dec_[(base + j) & kDecMask]; e += (double)x[j] * x[j]; }
        float rms = (float)sqrt(e / len);
        float d[kTauMax + 1];
        d[0] = 1;
        double run = 0;
        for (int tau = 1; tau <= kTauMax; tau++) {
            float s = 0;
            for (int j = 0; j < kW; j++) { float df = x[j] - x[j + tau]; s += df * df; }
            run += s;
            d[tau] = run > 0 ? (float)(s * tau / run) : 1.0f;
        }
        // the first dip under the threshold; each dip is judged by its value between whole lags
        // (12 kHz steps are coarse for high voices, so the whole-lag value alone can miss it)
        auto dipMin = [&](int tau) {
            if (tau <= kTauMin || tau >= kTauMax) return d[tau];
            float a = d[tau - 1], b = d[tau], c = d[tau + 1], den = a - 2 * b + c;
            if (den <= 1e-9f) return b;
            float off = Clamp(0.5f * (a - c) / den, -0.5f, 0.5f);
            return std::max(0.0f, b - 0.25f * (a - c) * off);
        };
        int best = -1;
        for (int tau = kTauMin + 1; tau < kTauMax; tau++) {
            if (d[tau] <= d[tau - 1] && d[tau] <= d[tau + 1] && dipMin(tau) < 0.15f) { best = tau; break; }
        }
        if (best < 0) {
            float mn = 9;
            for (int tau = kTauMin; tau <= kTauMax; tau++) if (d[tau] < mn) { mn = d[tau]; best = tau; }
        }
        float dBest = dipMin(best);
        float clar = 1.0f - dBest;
        float t = (float)best;
        if (best > kTauMin && best < kTauMax) {  // parabolic refinement
            float a = d[best - 1], b = d[best], c = d[best + 1], den = a - 2 * b + c;
            if (fabsf(den) > 1e-9f) t += Clamp(0.5f * (a - c) / den, -0.5f, 0.5f);
        }
        float P = t * 4.0f;
        bool voiced = dBest < 0.32f && rms > 0.0015f;
        // octave guard: a sudden octave jump keeps the pitch we were following only if that one fits
        // about as well (YIN already prefers the shortest period, so this never locks onto a wrong octave)
        if (voiced && prevP_ > 0 && unvoicedRun_ < 6) {
            float r = P / prevP_;
            if (r > 1.75f || r < 0.57f) {
                int tp = (int)lrintf(prevP_ / 4.0f);
                if (tp > kTauMin && tp < kTauMax) {
                    int bt = tp;
                    for (int k = std::max(kTauMin + 1, tp - 3); k <= std::min(kTauMax - 1, tp + 3); k++) if (d[k] < d[bt]) bt = k;
                    float dp = dipMin(bt);
                    bool keep = r > 1.75f ? dp < 0.25f : dp < dBest * 0.5f;
                    if (keep) P = bt * 4.0f;
                }
            }
        }
        if (voiced) {
            hist_[histN_++ % 3] = P;
            float a = hist_[0], b = hist_[1], c = hist_[2];
            float med = histN_ >= 3 ? std::max(std::min(a, b), std::min(std::max(a, b), c)) : P;
            if (fabsf(med - P) < P * 0.12f) med = P;  // median only removes outliers
            prevP_ = med;
            unvoicedRun_ = 0;
            last.period = med;
        } else {
            unvoicedRun_++;
            if (unvoicedRun_ > 6) histN_ = 0;
            last.period = prevP_ > 0 ? prevP_ : 400.0f;
        }
        last.voiced = voiced;
        last.clarity = clar;
    }
};

// ------------------------------------------------------------------ PSOLA shifter
class Shifter {
public:
    static constexpr int kN = 1 << 14, kMask = kN - 1;
    static constexpr int kON = 1 << 13, kOMask = kON - 1;
    static constexpr int kRMax = 512;     // longest half grain (94 Hz period)
    static constexpr int kPMax = 640, kPMin = 40;
    static constexpr int kUnv = 288;      // half grain for breath and hiss (6 ms)
    static constexpr int kTrackN = 512, kTrackMask = kTrackN - 1;
    static constexpr int kMarkN = 1024, kMarkMask = kMarkN - 1;
    static constexpr int kPitchLag = 256;  // a frame estimate is used from this far back on

    struct Shape {
        float ratio = 1, formant = 1;
        float monoHz = 0;       // > 0: flat robot pitch
        float tune = 0;         // auto-tune strength 0..1
        float vibHz = 0, vibCents = 0, jitterCents = 0;
        float growl = 0;
    };
    Shape shape;
    float inHz = 0, outHz = 0;  // live readout (voiced only)
    int64_t lostGrains = 0, lostSamples = 0, needLat = 0;  // diagnostics: grain parts that arrived after their output time
    bool voicedNow = false;

    Shifter() { in_.assign(kN, 0.0f); out_.assign(kON, 0.0f); }
    int Latency() const { return lat_; }
    void SetLatency(int l) { lat_ = l; }
    // learned speaking pitch of this user (geometric mean of voiced frames)
    float learnedHz = 120.0f;
    int learnedFrames = 0;

    void Reset() {
        std::fill(in_.begin(), in_.end(), 0.0f);
        std::fill(out_.begin(), out_.end(), 0.0f);
        nIn_ = 0; scan_ = 0; haveMark_ = false; markHead_ = 0; markCount_ = 0;
        trackCount_ = 0; grainN_ = 0; note_ = -1000; noteSm_ = 0;
        nextSyn_ = 1200;  // the first grain must start after position 0 (it is read from 0): it fades in instead of starting cut
    }

    // Track only (no output): keeps the pitch readout and learning alive while the voice is off.
    inline void Observe(float x) {
        if (pt_.Push(x)) OnFrame(nIn_);
        nIn_++;
    }

    inline float Process(float x) {
        in_[nIn_ & kMask] = x;
        nIn_++;
        if (pt_.Push(x)) OnFrame(nIn_);
        if ((nIn_ & 31) == 0) Advance();
        int64_t e = nIn_ - lat_;
        float y = 0;
        if (e >= 0) { y = out_[e & kOMask]; out_[e & kOMask] = 0; }
        return y;
    }

private:
    PitchTracker pt_;
    std::vector<float> in_, out_;
    int64_t nIn_ = 0;
    int lat_ = 1408;
    struct TrackE { int64_t pos; float P; bool voiced; };
    TrackE track_[kTrackN];
    int64_t trackCount_ = 0;
    struct Mark { int64_t pos; float P; };
    Mark marks_[kMarkN];
    int64_t markHead_ = 0, markCount_ = 0;  // marks are kept in order; head = index of the newest + 1
    int64_t scan_ = 0;
    bool haveMark_ = false;
    int64_t lastMark_ = 0;
    float lastMarkP_ = 0;
    double nextSyn_ = 0;
    int64_t grainN_ = 0;
    float vibPh_ = 0;
    int note_ = -1000;
    float noteSm_ = 0;
    Rng rng_;

    void OnFrame(int64_t now) {
        const PitchTracker::Frame& f = pt_.last;
        TrackE& t = track_[trackCount_ & kTrackMask];
        t.pos = now - kPitchLag;
        t.P = Clamp(f.period, (float)kPMin, (float)kPMax);
        t.voiced = f.voiced;
        trackCount_++;
        voicedNow = f.voiced;
        if (f.voiced) {
            inHz = kSR / f.period;
            if (f.clarity > 0.8f && inHz > 60 && inHz < 600) {
                // slow, outlier-proof learning of the user's normal speaking pitch
                float ratio = inHz / learnedHz;
                if (learnedFrames < 400 || (ratio > 0.5f && ratio < 2.0f)) {
                    float a = learnedFrames < 400 ? 1.0f / (learnedFrames + 2) : 1.0f / 3000.0f;
                    learnedHz *= powf(ratio, a);
                    learnedFrames++;
                }
            }
        }
    }
    const TrackE* TrackAt(int64_t pos) const {
        if (trackCount_ == 0) return nullptr;
        int64_t newest = trackCount_ - 1;
        int64_t oldest = std::max<int64_t>(0, trackCount_ - kTrackN + 4);
        const TrackE& tn = track_[newest & kTrackMask];
        int64_t back = (tn.pos - pos + PitchTracker::kHop / 2) / PitchTracker::kHop;
        int64_t idx = std::max(oldest, std::min(newest, newest - std::max<int64_t>(back, 0)));
        return &track_[idx & kTrackMask];
    }
    int64_t KnownUntil() const {  // pitch is known for positions up to here
        if (trackCount_ == 0) return -1;
        return track_[(trackCount_ - 1) & kTrackMask].pos;
    }
    void PushMark(int64_t pos, float P) {
        marks_[markHead_ & kMarkMask] = {pos, P};
        markHead_++;
        markCount_ = std::min<int64_t>(markCount_ + 1, kMarkN - 8);
        lastMark_ = pos;
        lastMarkP_ = P;
        haveMark_ = true;
    }
    // the analysis mark nearest to pos, if one is within half a period
    const Mark* NearestMark(double pos) const {
        const Mark* best = nullptr;
        double bd = 1e18;
        for (int64_t k = markHead_ - 1, n = 0; n < markCount_; k--, n++) {
            const Mark& m = marks_[k & kMarkMask];
            double dd = fabs((double)m.pos - pos);
            if (dd < bd) { bd = dd; best = &m; }
            if ((double)m.pos < pos - 2 * kPMax) break;
        }
        if (best && bd <= best->P * 0.6) return best;
        return nullptr;
    }
    float Corr(int64_t a, int64_t b, int half) const {
        float s = 0;
        for (int j = -half; j < half; j += 2) s += in_[(a + j) & kMask] * in_[(b + j) & kMask];
        return s;
    }
    void MakeMarks() {
        int64_t known = KnownUntil();
        for (;;) {
            int64_t pos = haveMark_ ? lastMark_ + (int64_t)lrintf(lastMarkP_) : scan_;
            if (pos > known) break;
            const TrackE* t = TrackAt(pos);
            if (!t) break;
            int P = (int)lrintf(t->P);
            if (pos + (haveMark_ ? P / 2 + P / 8 + 4 : P + 2) > nIn_) break;
            if (!t->voiced) { haveMark_ = false; scan_ = pos + 64; continue; }
            if (!haveMark_) {  // first pulse of a voiced stretch: the strongest peak in one period
                int64_t bi = pos;
                float bv = -1;
                for (int j = 0; j < P; j++) { float v = fabsf(in_[(pos + j) & kMask]); if (v > bv) { bv = v; bi = pos + j; } }
                PushMark(bi, (float)P);
                scan_ = bi;
                continue;
            }
            // next pulse: the same waveform one period on (keeps every grain in phase)
            int span = std::max(2, P / 8), half = std::min(P / 2, 256);
            int64_t best = pos;
            float bc = -1e30f;
            for (int dlt = -span; dlt <= span; dlt++) {
                float c = Corr(lastMark_, pos + dlt, half);
                if (c > bc) { bc = c; best = pos + dlt; }
            }
            PushMark(best, (float)P);
            scan_ = best;
        }
    }
    inline float TargetPeriod(float Pin) {
        float hz;
        if (shape.monoHz > 0) hz = shape.monoHz;
        else hz = kSR / Pin * shape.ratio;
        if (shape.tune > 0) {
            float m = 69.0f + 12.0f * log2f(std::max(hz, 20.0f) / 440.0f);
            if (note_ == -1000 || fabsf(m - (float)note_) > 0.62f) note_ = (int)lrintf(m);
            float tm = m + ((float)note_ - m) * shape.tune;
            if (noteSm_ == 0) noteSm_ = tm;
            noteSm_ += (tm - noteSm_) * (0.25f + 0.6f * shape.tune);
            hz = 440.0f * exp2f((noteSm_ - 69.0f) / 12.0f);
        }
        float cents = 0;
        if (shape.vibCents > 0) cents += shape.vibCents * sinf(vibPh_);
        if (shape.jitterCents > 0) cents += shape.jitterCents * rng_.Uni();
        if (cents != 0) hz *= exp2f(cents / 1200.0f);
        return Clamp(kSR / std::max(hz, 1.0f), 24.0f, 1500.0f);
    }
    void AddGrain(double src, int R, double dst, float f, float gain) {
        double Ro = R / (double)f;
        int64_t o0 = (int64_t)ceil(dst - Ro), o1 = (int64_t)floor(dst + Ro);
        needLat = std::max<int64_t>(needLat, nIn_ - o0);
        if (o0 < nIn_ - lat_) {
            lostGrains++; lostSamples += nIn_ - lat_ - o0;
        }
        const float invR = kPi / (float)R;
        for (int64_t o = o0; o <= o1; o++) {
            double u = (double)o - dst;
            float t = (float)(u * f);
            float w = 0.5f + 0.5f * cosf(t * invR);
            out_[o & kOMask] += Hermite(in_.data(), kMask, src + t) * w * gain;
        }
    }
    void Advance() {
        MakeMarks();
        const float f = Clamp(shape.formant, 0.45f, 2.2f);
        for (;;) {
            double s = nextSyn_;
            if (s < (double)(nIn_ - lat_ - 2 * kPMax)) { s = (double)(nIn_ - lat_); nextSyn_ = s; }  // fell behind: resync
            const TrackE* t = TrackAt((int64_t)s);
            if (!t) break;
            // the next mark lands at least 7/8 of a period after the newest one, so the nearest mark is
            // already final up to 0.4 periods past the newest (waiting longer only adds delay)
            if (haveMark_ ? s > (double)lastMark_ + 0.4 * lastMarkP_ : (int64_t)s + kPMax / 2 > scan_) break;
            const Mark* m = t->voiced ? NearestMark(s) : nullptr;
            if (m) {
                int R = std::min((int)lrintf(m->P), kRMax);
                if (m->pos + R + 3 > nIn_) break;
                float Pout = TargetPeriod(m->P);
                bool odd = (grainN_ & 1) != 0;
                if (shape.growl > 0) Pout *= odd ? 1.0f + 0.06f * shape.growl : 1.0f - 0.06f * shape.growl;
                float density = (R / f) / Pout;
                float g = 1.0f / sqrtf(Clamp(density, 0.45f, 4.0f));
                if (shape.growl > 0) g *= odd ? 1.0f - 0.55f * shape.growl : 1.0f + 0.15f * shape.growl * rng_.Uni();
                AddGrain((double)m->pos, R, s, f, g);
                if (shape.vibHz > 0) { vibPh_ += 2 * kPi * shape.vibHz * Pout / kSR; if (vibPh_ > 2 * kPi) vibPh_ -= 2 * kPi; }
                outHz = kSR / Pout;
                nextSyn_ = s + Pout;
            } else {
                if ((int64_t)s + kUnv + 3 > nIn_) break;
                AddGrain(s, kUnv, s, f, 1.0f);
                nextSyn_ = s + kUnv / (double)f;
            }
            grainN_++;
        }
    }
};

// ------------------------------------------------------------------ breath / whisper (LPC-shaped noise)
// Noise shaped like the voice's current spectrum: added on top for an airy voice, or in place of
// the voice for a whisper. Uses the previous 10 ms frame's envelope: no extra delay.
class LpcNoise {
public:
    static constexpr int kOrd = 28, kFrame = 480;
    LpcNoise() { std::fill(a_, a_ + kOrd + 1, 0.0f); a_[0] = 1; for (int i = 0; i < 2 * kFrame; i++) win_[i] = 0.5f - 0.5f * cosf(2 * kPi * (i + 0.5f) / (2 * kFrame)); }
    void Reset() { std::fill(hist_, hist_ + 2 * kFrame, 0.0f); std::fill(y_, y_ + kOrd, 0.0f); pos_ = 0; sigma_ = 0; pre_ = 0; de_ = 0; }
    inline float Run(float x) {
        float pe = x - 0.92f * pre_;  // pre-emphasis for analysis
        pre_ = x;
        hist_[kFrame + pos_] = pe;
        if (++pos_ == kFrame) { pos_ = 0; Analyze(); memmove(hist_, hist_ + kFrame, sizeof(float) * kFrame); }
        float e = sigma_ * rng_.Uni() * 1.7320508f;
        float acc = e;
        for (int k = 1; k <= kOrd; k++) acc -= a_[k] * y_[(yp_ + kOrd - k) % kOrd];
        y_[yp_] = acc;
        yp_ = (yp_ + 1) % kOrd;
        de_ = acc + 0.92f * de_;  // de-emphasis
        return de_;
    }
private:
    float hist_[2 * kFrame] = {}, win_[2 * kFrame];
    float a_[kOrd + 1], y_[kOrd] = {};
    int pos_ = 0, yp_ = 0;
    float sigma_ = 0, pre_ = 0, de_ = 0;
    Rng rng_;
    void Analyze() {
        double r[kOrd + 1] = {0};
        float w[2 * kFrame];
        double ww = 0;
        for (int i = 0; i < 2 * kFrame; i++) { w[i] = hist_[i] * win_[i]; ww += win_[i] * win_[i]; }
        for (int k = 0; k <= kOrd; k++) {
            double s = 0;
            for (int i = k; i < 2 * kFrame; i++) s += (double)w[i] * w[i - k];
            r[k] = s * (k == 0 ? 1.0001 : exp(-0.5 * pow(2 * 3.14159265 * 40.0 * k / kSR, 2)));  // lag window
        }
        if (r[0] < 1e-9) { sigma_ = 0; return; }
        double a[kOrd + 1] = {1}, tmp[kOrd + 1], err = r[0];
        for (int i = 1; i <= kOrd; i++) {
            double acc = r[i];
            for (int j = 1; j < i; j++) acc += a[j] * r[i - j];
            double k = -acc / err;
            for (int j = 0; j <= i; j++) tmp[j] = a[j];
            for (int j = 1; j < i; j++) a[j] = tmp[j] + k * tmp[i - j];
            a[i] = k;
            err *= (1 - k * k);
            if (err <= 0) break;
        }
        for (int i = 0; i <= kOrd; i++) a_[i] = (float)a[i];
        sigma_ = (float)sqrt(std::max(err, 0.0) / ww);
    }
};

// ------------------------------------------------------------------ effects after the shifter
struct DelayLine {
    std::vector<float> b;
    int w = 0, mask = 0;
    void Init(int pow2) { b.assign(pow2, 0.0f); mask = pow2 - 1; w = 0; }
    void Clear() { std::fill(b.begin(), b.end(), 0.0f); }
    inline void Push(float x) { b[w] = x; w = (w + 1) & mask; }
    inline float Tap(float d) const {  // d samples back (fractional)
        float rp = (float)w - 1.0f - d;
        while (rp < 0) rp += (float)(mask + 1);
        int i = (int)rp;
        float fr = rp - (float)i;
        return b[i & mask] + (b[(i + 1) & mask] - b[i & mask]) * fr;
    }
};

class Reverb {  // small mono Freeverb
public:
    Reverb() {
        static const int cl[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}, al[4] = {556, 441, 341, 225};
        for (int i = 0; i < 8; i++) comb_[i].assign((size_t)(cl[i] * 48 / 44.1), 0.0f);
        for (int i = 0; i < 4; i++) ap_[i].assign((size_t)(al[i] * 48 / 44.1), 0.0f);
    }
    void Clear() { for (auto& c : comb_) std::fill(c.begin(), c.end(), 0.0f); for (auto& a : ap_) std::fill(a.begin(), a.end(), 0.0f); std::fill(st_, st_ + 8, 0.0f); }
    float size = 0.8f, damp = 0.5f;
    inline float Run(float x) {
        float in = x * 0.03f, o = 0;
        float fb = 0.5f + 0.4f * size;  // tail ~0.6 s (size 0.7) .. ~1.3 s (size 0.95)
        for (int i = 0; i < 8; i++) {
            auto& c = comb_[i];
            float y = c[ci_[i]];
            st_[i] = y * (1 - damp) + st_[i] * damp;
            c[ci_[i]] = in + st_[i] * fb;
            if (++ci_[i] >= (int)c.size()) ci_[i] = 0;
            o += y;
        }
        for (int i = 0; i < 4; i++) {
            auto& a = ap_[i];
            float b = a[ai_[i]];
            a[ai_[i]] = o + b * 0.5f;
            if (++ai_[i] >= (int)a.size()) ai_[i] = 0;
            o = b - o;
        }
        return o;
    }
private:
    std::vector<float> comb_[8], ap_[4];
    int ci_[8] = {}, ai_[4] = {};
    float st_[8] = {};
};

// ------------------------------------------------------------------ voice definitions
enum VoiceCat { VC_MINE, VC_PEOPLE, VC_ROBOTS, VC_CREATURES, VC_FUN, VC_COUNT };

struct VoiceDef {
    const char* id;
    const char* name;
    const char* desc;
    const char* icon;
    int cat;
    // who you become. hz > 0: speaking pitch to land on (adapts to your own voice); else semis.
    float hz = 0, semis = 0;
    // throat size vs. an adult man (1 = man, ~1.17 woman, ~1.3 child). 0: use form as a plain multiplier
    float tract = 0, form = 1;
    float monoHz = 0, tune = 0, vibHz = 0, vibCents = 0, jitter = 0, growl = 0;
    float breath = 0, whisper = 0;
    float hp = 0, lp = 0;                       // band limits (Hz, 0 = off)
    float peakHz = 0, peakDb = 0, peakQ = 1;    // one tone shaping band
    float lowDb = 0, highDb = 0;                // bass / treble shelves
    float drive = 0;                            // saturation
    float ringHz = 0, ringMix = 0;              // ring modulator (metal / alien)
    float crushBits = 0, crushHz = 0;           // lo-fi
    float chorus = 0, flanger = 0;
    float echoMs = 0, echoFb = 0, echoMix = 0;
    float reverb = 0, roomSize = 0.8f;
    float gainDb = 0;
};

const VoiceDef* Voices();        // [0] is "Normal"
// The speaking pitch a voice lands on for a user whose normal pitch is userHz.
inline float VoiceRatio(const VoiceDef& v, float userHz, float strength, float pitchAdj, float extraSemis) {
    userHz = Clamp(userHz, 70.0f, 320.0f);
    float ratio = v.hz > 0 ? v.hz / userHz : exp2f(v.semis / 12.0f);
    ratio = powf(ratio, Clamp(strength, 0.0f, 1.5f)) * exp2f((pitchAdj + extraSemis) / 12.0f);
    return Clamp(ratio, 0.3f, 4.5f);
}
int VoiceCount();               // built-in voices + kMaxCustom slots (empty slots included)
int VoiceIndex(const char* id);  // -1 if unknown
int SavedVoiceIndex(const char* id);  // also maps voices that older versions had (-1 if unknown)
const char* CategoryName(int cat);

// ------------------------------------------------------------------ voices made by the user
// Fixed slots after the built-in voices, so voice numbers never shift. Only the UI thread changes
// them; the audio thread reads a locked copy (CopyVoice) and re-applies when CustomVersion() moves.
constexpr int kMaxCustom = 16;
int CustomFirst();                    // index of the first slot
inline bool IsCustom(int idx) { return idx >= CustomFirst() && idx < CustomFirst() + kMaxCustom; }
bool IsEmpty(int idx);                // an unused custom slot
int CustomCount();                    // slots in use
int CustomIconCount();
const char* CustomIconGlyph(int i);
int CustomIconOf(int idx);
int CreateCustom(const VoiceDef& params, const char* name, int icon, const char* id = nullptr);  // -1 if all are used
void SetCustom(int idx, const VoiceDef& params, const char* name, int icon);  // applies live
void DeleteCustom(int idx);
VoiceDef CopyVoice(int idx);          // a consistent copy, from any thread (empty slot: Normal)
uint32_t CustomVersion();
std::string VoiceParams(const VoiceDef& v);                 // "hz=215;tract=1.17;..." (non-default values only)
void ParseVoiceParams(const std::string& s, VoiceDef& v);   // unknown keys are skipped, every value is clamped
std::string ShareCode(int idx);                             // "LMV1-..." text to paste to a friend
bool ParseShareCode(const std::string& code, VoiceDef& v, std::string& name, int& icon);

// ------------------------------------------------------------------ the whole voice chain
class Engine {
public:
    Engine() {
        echo_.Init(1 << 16);
        chorusD_.Init(1 << 12);
        flangeD_.Init(1 << 10);
    }
    float strength = 1.0f, pitchAdj = 0, throatAdj = 0, extraSemis = 0;  // read by Configure
    Shifter sh;

    bool Active() const { return active_; }
    // Apply a voice. Call from the audio thread; switching fades out and back in (no clicks).
    void Select(int voiceIdx) { if (voiceIdx != want_) { want_ = voiceIdx; } }
    void Process(float* x, int n) {
        for (int i = 0; i < n; i++) x[i] = Sample(x[i]);
    }
    inline float Run(float x) { return Sample(x); }
    float OutLevelHint() const { return active_ ? 1.0f : 0.0f; }

private:
    int want_ = 0, cur_ = -1;
    bool active_ = false;
    float fade_ = 1.0f;  // 1 = fully on
    int fadeDir_ = 0;    // -1 fading out before a switch, +1 fading in
    float tweakSig_ = 0;
    Shifter::Shape target_;
    LpcNoise noise_;
    Biquad hp1_, hp2_, lp1_, lp2_, peak_, low_, high_, breathHp_;
    DelayLine echo_, chorusD_, flangeD_;
    Biquad echoLp_;
    Reverb rev_;
    float ringPh_ = 0, chPh1_ = 0, chPh2_ = 0, flPh_ = 0, crushHold_ = 0, crushAcc_ = 0, flFb_ = 0;
    const VoiceDef* d_ = nullptr;
    VoiceDef live_ = {};   // the playing voice (a copy: custom voices may change under us)
    uint32_t seenVer_ = 0;
    float cfgHz_ = 0;      // the learned pitch the current settings were made for
    float echoSm_ = 0;
    float wetMix_ = 1;

    float Signature() const { return strength * 7.0f + pitchAdj * 131.0f + throatAdj * 977.0f + extraSemis * 3.3f; }

    void Configure(int idx, bool reset) {
        live_ = CopyVoice(std::max(0, std::min(idx, VoiceCount() - 1)));
        const VoiceDef* v = &live_;
        d_ = v;
        float s = Clamp(strength, 0.0f, 1.5f);
        cfgHz_ = sh.learnedHz;
        float userHz = Clamp(sh.learnedHz, 70.0f, 320.0f);
        // own throat size, guessed from the speaking pitch: men ~1.0, women ~1.17
        float userTract = 1.0f + 0.17f * Clamp((userHz - 140.0f) / 60.0f, 0.0f, 1.0f);
        float form = v->tract > 0 ? v->tract / userTract : v->form;
        form = powf(form, s) * exp2f(throatAdj * 0.35f);
        Shifter::Shape sp;
        sp.ratio = VoiceRatio(*v, userHz, s, pitchAdj, extraSemis);
        sp.formant = Clamp(form, 0.5f, 1.9f);
        sp.monoHz = v->monoHz;
        sp.tune = Clamp(v->tune * s, 0.0f, 1.0f);
        sp.vibHz = v->vibHz;
        sp.vibCents = v->vibCents * s;
        sp.jitterCents = v->jitter * s;
        sp.growl = Clamp(v->growl * s, 0.0f, 1.0f);
        sh.shape = sp;
        // longer grains when the throat gets bigger need more delay; rounded up in 128-sample steps so that
        // dragging a slider rarely changes it (a change needs a fade and a reset, see Sample)
        int extra = (int)ceilf(Shifter::kRMax / std::min(sp.formant, 1.0f)) - Shifter::kRMax;
        sh.SetLatency(1424 + (extra + 127) / 128 * 128);
        bool shift = fabsf(sp.ratio - 1) > 0.003f || fabsf(sp.formant - 1) > 0.003f || sp.monoHz > 0 || sp.tune > 0 ||
                     sp.vibCents > 0 || sp.jitterCents > 0 || sp.growl > 0;
        bool fx = v->breath > 0 || v->whisper > 0 || v->hp > 0 || v->lp > 0 || v->peakDb != 0 || v->lowDb != 0 || v->highDb != 0 ||
                  v->drive > 0 || v->ringMix > 0 || v->crushBits > 0 || v->chorus > 0 || v->flanger > 0 || v->echoMix > 0 || v->reverb > 0;
        active_ = (shift || fx) && s > 0.001f;
        wetMix_ = Clamp(s, 0.0f, 1.0f);
        if (reset) { hp1_ = Biquad(); hp2_ = Biquad(); lp1_ = Biquad(); lp2_ = Biquad(); peak_ = Biquad(); low_ = Biquad(); high_ = Biquad(); }
        if (v->hp > 0) { hp1_.HighPass(v->hp); hp2_.HighPass(v->hp); }
        if (v->lp > 0) { lp1_.LowPass(v->lp); lp2_.LowPass(v->lp); }
        if (v->peakDb != 0) peak_.Peak(v->peakHz, v->peakDb * s, v->peakQ);
        if (v->lowDb != 0) low_.LowShelfQ(180.0f, v->lowDb * s, 0.7f);
        if (v->highDb != 0) high_.HighShelfQ(5000.0f, v->highDb * s, 0.7f);
        breathHp_.HighPass(1800.0f);
        echoLp_.LowPass(3500.0f);
        rev_.size = v->roomSize;
        if (reset) {
            echo_.Clear(); chorusD_.Clear(); flangeD_.Clear(); rev_.Clear(); noise_.Reset();
            breathHp_ = Biquad(); breathHp_.HighPass(1800.0f);
            echoLp_ = Biquad(); echoLp_.LowPass(3500.0f);
            echoSm_ = v->echoMs;
            flFb_ = 0;
            sh.Reset();
        }
    }

    inline float Sample(float x) {
        // switching voices (or tweaks): fade out, reconfigure, fade back in
        float sig = Signature();
        if (cur_ < 0) { cur_ = want_; tweakSig_ = sig; seenVer_ = CustomVersion(); Configure(cur_, true); fade_ = 0; fadeDir_ = 1; }
        if (want_ != cur_) { if (fadeDir_ != -1) fadeDir_ = -1; }
        else if (fadeDir_ == 0 && (sig != tweakSig_ || (CustomVersion() != seenVer_ && IsCustom(cur_)) ||
                                   fabsf(sh.learnedHz - cfgHz_) > cfgHz_ * 0.03f)) {  // live changes (also: your voice got learned)
            tweakSig_ = sig;
            seenVer_ = CustomVersion();
            bool was = active_;
            int lat = sh.Latency();
            Configure(cur_, false);
            if (sh.Latency() != lat) { sh.SetLatency(lat); active_ = was; fadeDir_ = -1; }  // new delay: fade, reset, fade in
            else if (was != active_) { sh.Reset(); fade_ = 0; fadeDir_ = 1; }
        }
        if (fadeDir_ == -1) {
            fade_ -= 1.0f / 480.0f;
            if (fade_ <= 0) { fade_ = 0; cur_ = want_; tweakSig_ = sig; seenVer_ = CustomVersion(); Configure(cur_, true); fadeDir_ = 1; }
        } else if (fadeDir_ == 1) {
            fade_ += 1.0f / 480.0f;
            if (fade_ >= 1) { fade_ = 1; fadeDir_ = 0; }
        }
        float y;
        if (!active_) { sh.Observe(x); y = x; }
        else y = Chain(x);
        return y * fade_;
    }

    inline float Chain(float x) {
        const VoiceDef& v = *d_;
        float y = sh.Process(x);
        if (v.whisper > 0 || v.breath > 0) {
            float nz = noise_.Run(y);
            float w = Clamp(v.whisper * wetMix_, 0.0f, 1.0f);
            if (w > 0) y = y * (1 - w) + nz * w * 1.4f;
            if (v.breath > 0) y += breathHp_.Run(nz) * v.breath * wetMix_ * 2.0f;
        }
        if (v.hp > 0) y = hp2_.Run(hp1_.Run(y));
        if (v.lp > 0) y = lp2_.Run(lp1_.Run(y));
        if (v.peakDb != 0) y = peak_.Run(y);
        if (v.lowDb != 0) y = low_.Run(y);
        if (v.highDb != 0) y = high_.Run(y);
        if (v.ringMix > 0) {
            float r = y * sinf(ringPh_);
            ringPh_ += 2 * kPi * v.ringHz / kSR;
            if (ringPh_ > 2 * kPi) ringPh_ -= 2 * kPi;
            float m = v.ringMix * wetMix_;
            y = y * (1 - m) + r * m * 1.4f;
        }
        if (v.flanger > 0) {
            float d = 48.0f + 140.0f * (0.5f + 0.5f * sinf(flPh_));
            flPh_ += 2 * kPi * 0.25f / kSR;
            if (flPh_ > 2 * kPi) flPh_ -= 2 * kPi;
            float tap = flangeD_.Tap(d);
            flangeD_.Push(y + tap * 0.6f * v.flanger);
            y = (y + tap * v.flanger * wetMix_) / (1 + 0.5f * v.flanger);
        }
        if (v.chorus > 0) {
            chorusD_.Push(y);
            float t1 = chorusD_.Tap(600.0f + 180.0f * sinf(chPh1_)), t2 = chorusD_.Tap(840.0f + 240.0f * sinf(chPh2_));
            chPh1_ += 2 * kPi * 0.31f / kSR; if (chPh1_ > 2 * kPi) chPh1_ -= 2 * kPi;
            chPh2_ += 2 * kPi * 0.47f / kSR; if (chPh2_ > 2 * kPi) chPh2_ -= 2 * kPi;
            float c = v.chorus * wetMix_;
            y = (y + (t1 + t2) * 0.5f * c * 1.3f) / (1 + 0.45f * c);
        }
        if (v.drive > 0) { float g = 1 + v.drive * wetMix_; y = tanhf(y * g) / tanhf(g) * 0.9f; }
        if (v.crushBits > 0) {
            crushAcc_ += v.crushHz / kSR;
            if (crushAcc_ >= 1) { crushAcc_ -= 1; float q = exp2f(v.crushBits - 1); crushHold_ = roundf(y * q) / q; }
            y = crushHold_;
        }
        if (v.echoMix > 0) {
            echoSm_ += (v.echoMs - echoSm_) * 0.0004f;  // a changed echo time glides (no zipper clicks)
            float e = echo_.Tap(echoSm_ * kSR / 1000.0f);
            echo_.Push(y + echoLp_.Run(e) * v.echoFb);
            y += e * v.echoMix * wetMix_;
        }
        if (v.reverb > 0) y += rev_.Run(y) * v.reverb * wetMix_ * 2.2f;
        if (v.gainDb != 0) y *= DbToLin(v.gainDb);
        // soft ceiling: peaks over 0.9 bend smoothly toward 1.0 instead of clipping
        float a = fabsf(y);
        if (a > 0.9f) y = copysignf(0.9f + 0.1f * tanhf((a - 0.9f) * 10.0f), y);
        return y;
    }
};

}  // namespace vfx
