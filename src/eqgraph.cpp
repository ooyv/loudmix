// Loudmix - interactive parametric EQ graph with live spectrum (Sonar-style)
#include "eqgraph.h"
#include "widgets.h"
#include "imgui_internal.h"
#include <complex>
#include <cstdio>

static const float kFMin = 20.0f, kFMax = 20000.0f, kGMax = 15.0f;
static const uint32_t kNodeCol[kBands] = {0x9B5CFF, 0x5B6CFF, 0xFF4FB8, 0xFF5B5B, 0xFF8A3D, 0xFFC23D, 0xB6F23D, 0x2EE6A0, 0x2ED6E6, 0x3DA8FF};
const char* const kBandTypeNames[BT_COUNT] = {"Bell", "Low shelf", "High shelf", "Low cut", "High cut"};

static float FreqToX(float f, float x0, float w) { return x0 + w * (log10f(f / kFMin) / log10f(kFMax / kFMin)); }
static float XToFreq(float x, float x0, float w) { return kFMin * powf(kFMax / kFMin, Clamp((x - x0) / w, 0.0f, 1.0f)); }
static float GainToY(float g, float y0, float h) { return y0 + h * 0.5f - (g / kGMax) * (h * 0.5f); }
static float YToGain(float y, float y0, float h) { return Clamp(-(y - y0 - h * 0.5f) / (h * 0.5f) * kGMax, -12.0f, 12.0f); }

// ---------------------------------------------------------------- spectrum
static void Fft(std::complex<float>* a, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2 * kPi / len;
        std::complex<float> wl(cosf(ang), sinf(ang));
        for (int i = 0; i < n; i += len) {
            std::complex<float> w(1, 0);
            for (int k = 0; k < len / 2; k++) {
                std::complex<float> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

static void DrawSpectrum(Engine& e, ImDrawList* dl, float x0, float y0, float w, float h) {
    const int N = 2048;
    static std::complex<float> buf[N];
    static float win[N];
    static bool init = false;
    static std::vector<float> smooth;
    if (!init) { for (int i = 0; i < N; i++) win[i] = 0.5f - 0.5f * cosf(2 * kPi * i / (N - 1)); init = true; }
    uint32_t wpos = e.specW.load(std::memory_order_relaxed);
    for (int i = 0; i < N; i++) buf[i] = std::complex<float>(e.spec[(wpos - N + i) & (Engine::kSpecN - 1)] * win[i], 0);
    Fft(buf, N);
    int cols = std::max(16, (int)(w / (3.0f * g_scale)));
    if ((int)smooth.size() != cols) smooth.assign(cols, 0.0f);
    float dt = ImGui::GetIO().DeltaTime;
    std::vector<ImVec2> pts;
    pts.reserve(cols + 2);
    for (int c = 0; c < cols; c++) {
        float f0 = kFMin * powf(kFMax / kFMin, (float)c / cols), f1 = kFMin * powf(kFMax / kFMin, (float)(c + 1) / cols);
        int b0 = std::max(1, (int)(f0 * N / kRate)), b1 = std::max(b0, (int)(f1 * N / kRate));
        float mx = 0;
        for (int b = b0; b <= b1 && b < N / 2; b++) mx = std::max(mx, std::abs(buf[b]));
        float db = LinToDb(mx * 4.0f / N);
        float n = Clamp((db + 90.0f) / 80.0f, 0.0f, 1.0f);
        float& s = smooth[c];
        s = n > s ? s + (n - s) * std::min(1.0f, dt * 30.0f) : s - std::min(s - n, dt * 0.9f);
        pts.push_back(ImVec2(x0 + w * (c + 0.5f) / cols, y0 + h - s * h * 0.92f));
    }
    ImVec4 a2 = Acc2();
    for (int c = 0; c + 1 < cols; c++) {  // filled area (vertical gradient quads)
        ImVec2 p0 = pts[c], p1 = pts[c + 1];
        float top = std::min(p0.y, p1.y);
        dl->AddRectFilledMultiColor(ImVec2(p0.x, top), ImVec2(p1.x, y0 + h), U32(a2, 0.16f), U32(a2, 0.16f), U32(a2, 0.0f), U32(a2, 0.0f));
    }
    dl->AddPolyline(pts.data(), (int)pts.size(), U32(a2, 0.35f), 1.2f * g_scale);
}

// ---------------------------------------------------------------- graph
bool DrawEqGraph(Engine& e, float height, int& selected) {
    const float s = g_scale;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    ImDrawList* dl = win->DrawList;
    ImGuiIO& io = ImGui::GetIO();
    bool changed = false;
    const bool enabled = e.p.eqOn;

    // band region header (SUB BASS | BASS | ...)
    const float labelW = 52 * s;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    float totalW = ImGui::GetContentRegionAvail().x;
    float gx = origin.x + labelW, gw = totalW - labelW;
    float headH = 26 * s;
    // full name, then shorter ones for narrow windows (a box is never left empty)
    static const struct { const char* names[3]; float f0, f1; } regions[] = {
        {{"SUB BASS", "SUB", "SUB"}, 20, 60},        {{"BASS", "BASS", "BASS"}, 60, 250},
        {{"LOW MIDS", "LOW MID", "LOW"}, 250, 500},  {{"MID RANGE", "MIDS", "MID"}, 500, 2000},
        {{"UPPER MIDS", "HI MID", "HI"}, 2000, 4000}, {{"HIGHS", "HIGHS", "HIGH"}, 4000, 20000}};
    for (auto& r : regions) {
        float xa = FreqToX(r.f0, gx, gw) + 1.5f * s, xb = FreqToX(r.f1, gx, gw) - 1.5f * s;
        dl->AddRectFilled(ImVec2(xa, origin.y), ImVec2(xb, origin.y + headH), U32(Col::card2), 4 * s);
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 0.78f);
        const char* txt = r.names[0];
        ImVec2 ts = ImGui::CalcTextSize(txt);
        for (int k = 1; k < 3 && ts.x > xb - xa - 8 * s; k++) { txt = r.names[k]; ts = ImGui::CalcTextSize(txt); }
        if (ts.x <= xb - xa - 4 * s) dl->AddText(ImVec2((xa + xb - ts.x) / 2, origin.y + (headH - ts.y) / 2), U32(Col::dim), txt);
        ImGui::PopFont();
    }
    float gy = origin.y + headH + 6 * s, gh = height - headH - 6 * s - 24 * s;
    ImRect area(ImVec2(gx, gy), ImVec2(gx + gw, gy + gh));
    ImGui::ItemSize(ImVec2(totalW, height));
    ImGuiID gid = win->GetID("eqgraph");
    ImGui::ItemAdd(area, gid);

    // background + grid
    dl->AddRectFilled(area.Min, area.Max, U32(HexCol(0x14161B)), 8 * s);
    dl->PushClipRect(area.Min, area.Max, true);
    const float gridDb[] = {12, 6, 0, -6, -12};
    for (float g : gridDb) {
        float y = GainToY(g, gy, gh);
        dl->AddLine(ImVec2(gx, y), ImVec2(gx + gw, y), g == 0 ? IM_COL32(255, 255, 255, 34) : IM_COL32(255, 255, 255, 12));
    }
    const float majors[] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000};
    for (int dec = 1; dec <= 4; dec++)
        for (int m = 2; m <= 9; m++) {
            float f = powf(10.0f, (float)dec) * m;
            if (f < kFMin || f > kFMax) continue;
            float x = FreqToX(f, gx, gw);
            dl->AddLine(ImVec2(x, gy), ImVec2(x, gy + gh), IM_COL32(255, 255, 255, 7));
        }
    for (float f : majors) { float x = FreqToX(f, gx, gw); dl->AddLine(ImVec2(x, gy), ImVec2(x, gy + gh), IM_COL32(255, 255, 255, 16)); }
    DrawSpectrum(e, dl, gx, gy, gw, gh);

    // response curve
    EqBandDef defs[kBands];
    Biquad bq[kBands];
    bool act[kBands];
    for (int b = 0; b < kBands; b++) {
        defs[b] = e.p.eq[b].Get();
        act[b] = BandActive(defs[b]);
        if (act[b]) DesignBand(bq[b], defs[b]);
    }
    int npts = std::max(64, (int)(gw / (2.0f * s)));
    std::vector<ImVec2> curve(npts);
    for (int i = 0; i < npts; i++) {
        float x = gx + gw * i / (npts - 1);
        float f = XToFreq(x, gx, gw), db = 0;
        for (int b = 0; b < kBands; b++) if (act[b]) db += bq[b].MagDb(f);
        curve[i] = ImVec2(x, GainToY(Clamp(db, -kGMax - 3, kGMax + 3), gy, gh));
    }
    ImVec4 a1 = Acc1(), a2 = Acc2();
    float y0db = GainToY(0, gy, gh);
    if (enabled) {
        for (int i = 0; i + 1 < npts; i++) {  // fill between curve and 0 dB
            ImVec2 p = curve[i], q = curve[i + 1];
            float t = (float)i / npts;
            ImU32 c = U32(Lerp4(a1, a2, t), 0.13f);
            dl->AddQuadFilled(ImVec2(p.x, y0db), p, q, ImVec2(q.x, y0db), c);
        }
    }
    ImU32 lineCol = enabled ? IM_COL32(255, 255, 255, 235) : IM_COL32(150, 150, 160, 120);
    if (enabled) dl->AddPolyline(curve.data(), npts, U32(a1, 0.25f), 6.0f * s);
    dl->AddPolyline(curve.data(), npts, lineCol, 2.0f * s);

    // nodes
    auto nodePos = [&](int b) {
        float y = (defs[b].type == BT_LOWCUT || defs[b].type == BT_HIGHCUT) ? y0db : GainToY(defs[b].gain, gy, gh);
        return ImVec2(FreqToX(defs[b].freq, gx, gw), y);
    };
    static int dragging = -1;
    int hovered = -1;
    float best = 14 * s;
    for (int b = 0; b < kBands; b++) {
        ImVec2 np = nodePos(b);
        float d = sqrtf((io.MousePos.x - np.x) * (io.MousePos.x - np.x) + (io.MousePos.y - np.y) * (io.MousePos.y - np.y));
        if (d < best && ImGui::IsWindowHovered()) { best = d; hovered = b; }
    }
    if (hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { dragging = hovered; selected = hovered; ImGui::SetActiveID(gid, win); }
    if (dragging >= 0) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { dragging = -1; ImGui::ClearActiveID(); }
        else {
            EqBandParams& bp = e.p.eq[dragging];
            float f = XToFreq(io.MousePos.x, gx, gw);
            bp.freq = Clamp(f, 20.0f, 20000.0f);
            if (bp.type != BT_LOWCUT && bp.type != BT_HIGHCUT) bp.gain = roundf(YToGain(io.MousePos.y, gy, gh) * 10.0f) / 10.0f;
            e.p.eqVersion++;
            changed = true;
            defs[dragging] = bp.Get();
        }
    }
    int wheelTarget = dragging >= 0 ? dragging : hovered;
    if (wheelTarget >= 0 && io.MouseWheel != 0) {  // wheel = width (Q)
        EqBandParams& bp = e.p.eq[wheelTarget];
        bp.q = Clamp(bp.q * powf(1.15f, io.MouseWheel), 0.1f, 12.0f);
        e.p.eqVersion++;
        changed = true;
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, gid);
    }
    if (hovered >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        e.p.eq[hovered].on = !e.p.eq[hovered].on;
        e.p.eqVersion++;
        changed = true;
    }
    if (hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { selected = hovered; ImGui::OpenPopup("##bandmenu"); }
    if (hovered >= 0 || dragging >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    for (int b = 0; b < kBands; b++) {
        ImVec2 np = nodePos(b);
        ImVec4 c = HexCol(kNodeCol[b]);
        if (!enabled) c = ImVec4(0.55f, 0.55f, 0.6f, 1);
        float r = (b == hovered || b == dragging ? 8.5f : 7.0f) * s;
        if (b == selected) dl->AddCircle(np, r + 5 * s, U32(c, 0.5f), 24, 2.0f * s);
        if (b == dragging || b == hovered) dl->AddCircleFilled(np, r + 8 * s, U32(c, 0.18f), 24);
        if (defs[b].on) dl->AddCircleFilled(np, r, U32(c), 24);
        else dl->AddCircle(np, r - 1 * s, U32(c), 24, 2.0f * s);
    }
    dl->PopClipRect();

    // axis labels
    char lb[32];
    for (float g : gridDb) {
        snprintf(lb, sizeof(lb), g > 0 ? "+%.0f dB" : "%.0f dB", g);
        ImVec2 ts = ImGui::CalcTextSize(lb);
        dl->AddText(ImVec2(gx - ts.x - 8 * s, GainToY(g, gy, gh) - ts.y / 2), U32(Col::dim), lb);
    }
    float lastEnd = -1e9f;
    for (float f : majors) {
        if (f >= 1000) snprintf(lb, sizeof(lb), "%.0fkHz", f / 1000); else snprintf(lb, sizeof(lb), "%.0fHz", f);
        ImVec2 ts = ImGui::CalcTextSize(lb);
        float x = Clamp(FreqToX(f, gx, gw) - ts.x / 2, gx, gx + gw - ts.x);
        if (x < lastEnd + 8 * s) continue;  // skip labels that would overlap
        dl->AddText(ImVec2(x, gy + gh + 4 * s), U32(Col::dim), lb);
        lastEnd = x + ts.x;
    }

    // tooltip while hovering / dragging a node
    int tipB = dragging >= 0 ? dragging : hovered;
    if (tipB >= 0) {
        EqBandDef d = e.p.eq[tipB].Get();
        if (d.type == BT_LOWCUT || d.type == BT_HIGHCUT)
            ImGui::SetTooltip("%s  %.0f Hz  Q %.2f\nDrag to move, wheel = width,\ndouble-click = on/off, right-click = type", kBandTypeNames[d.type], d.freq, d.q);
        else
            ImGui::SetTooltip("%s  %.0f Hz  %+.1f dB  Q %.2f\nDrag to move, wheel = width,\ndouble-click = on/off, right-click = type", kBandTypeNames[d.type], d.freq, d.gain, d.q);
    }

    // right-click menu
    if (ImGui::BeginPopup("##bandmenu")) {
        if (selected >= 0) {
            EqBandParams& bp = e.p.eq[selected];
            ImGui::TextColored(HexCol(kNodeCol[selected]), "Band %d", selected + 1);
            ImGui::Separator();
            for (int t = 0; t < BT_COUNT; t++)
                if (ImGui::MenuItem(kBandTypeNames[t], nullptr, bp.type == t)) { bp.type = t; e.p.eqVersion++; changed = true; }
            ImGui::Separator();
            bool on = bp.on;
            if (ImGui::MenuItem("Enabled", nullptr, &on)) { bp.on = on; e.p.eqVersion++; changed = true; }
            if (ImGui::MenuItem("Reset gain to 0 dB")) { bp.gain = 0; e.p.eqVersion++; changed = true; }
        }
        ImGui::EndPopup();
    }
    return changed;
}
