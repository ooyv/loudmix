// Loudmix - the Clips page (instant replay) and the clip editor. Included by ui.cpp.

static ImVec4 TrackCol(int kind, int i) {
    static const uint32_t apps[] = {0x4F8BFF, 0xFF5FA2, 0x22C7E0, 0x8F6BFF, 0xFF8A00, 0xFF5B4F, 0x2EE6A0, 0xFFB020};
    if (kind == RK_MIC) return HexCol(0x2EE6A0);
    if (kind == RK_SOUNDBOARD) return HexCol(0xFFB020);
    return HexCol(apps[i % 8]);
}

static std::wstring CleanFileName(std::wstring s) {
    for (auto& c : s) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_';
    while (!s.empty() && (s.back() == L'.' || s.back() == L' ')) s.pop_back();
    return s.empty() ? L"Clip" : s;
}

static std::string ReadSmallFile(const std::wstring& path) {
    std::string s;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        char b[4096];
        size_t k;
        while ((k = fread(b, 1, sizeof(b), f)) > 0) s.append(b, k);
        fclose(f);
    }
    return s;
}

struct ClipTrackInfo {
    std::wstring file;
    std::string name;
    int kind = RK_APP;
    float vol = 1;
    bool mute = false, solo = false;
};
struct ClipEntry {
    std::wstring dir, folderName;
    std::string name;
    int seconds = 0;
    float a = 0, b = 0;  // saved cut (b 0 = to the end)
    std::vector<ClipTrackInfo> tracks;
};

static bool ParseClipIni(const std::wstring& dir, ClipEntry& c) {
    std::string s = ReadSmallFile(dir + L"\\clip.ini");
    if (s.empty()) return false;
    c.dir = dir;
    size_t sl = dir.find_last_of(L'\\');
    c.folderName = sl == std::wstring::npos ? dir : dir.substr(sl + 1);
    size_t pos = 0;
    while (pos < s.size()) {
        size_t e = s.find('\n', pos);
        std::string line = s.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        pos = e == std::string::npos ? s.size() : e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "name") c.name = v;
        else if (k == "seconds") c.seconds = atoi(v.c_str());
        else if (k == "trim") {
            c.a = (float)atof(v.c_str());
            size_t b = v.find('|');
            if (b != std::string::npos) c.b = (float)atof(v.c_str() + b + 1);
        } else if (k == "track") {
            ClipTrackInfo t;
            size_t p1 = v.find('|'), p2 = p1 == std::string::npos ? p1 : v.find('|', p1 + 1);
            if (p1 == std::string::npos || p2 == std::string::npos) continue;
            t.file = FromUtf8(v.substr(0, p1));
            t.name = v.substr(p1 + 1, p2 - p1 - 1);
            t.kind = atoi(v.c_str() + p2 + 1);
            c.tracks.push_back(t);
        } else if (k == "mix") {  // index|volume|mute|solo
            int i = atoi(v.c_str()), mu = 0, so = 0;
            float vol = 1;
            size_t p1 = v.find('|');
            if (p1 != std::string::npos) sscanf(v.c_str() + p1 + 1, "%f|%d|%d", &vol, &mu, &so);
            if (i >= 0 && i < (int)c.tracks.size()) {
                c.tracks[i].vol = Clamp(vol, 0.0f, 2.0f);
                c.tracks[i].mute = mu != 0;
                c.tracks[i].solo = so != 0;
            }
        }
    }
    if (c.name.empty()) c.name = ToUtf8(c.folderName);
    return !c.tracks.empty();
}

static void WriteClipIni(const ClipEntry& c) {
    std::string s = "name=" + c.name + "\nseconds=" + std::to_string(c.seconds) + "\n";
    for (auto& t : c.tracks) s += "track=" + ToUtf8(t.file) + "|" + t.name + "|" + std::to_string(t.kind) + "\n";
    char b[96];
    snprintf(b, sizeof(b), "trim=%.4f|%.4f\n", c.a, c.b);
    s += b;
    for (size_t i = 0; i < c.tracks.size(); i++) {
        snprintf(b, sizeof(b), "mix=%d|%.3f|%d|%d\n", (int)i, c.tracks[i].vol, (int)c.tracks[i].mute, (int)c.tracks[i].solo);
        s += b;
    }
    if (FILE* f = _wfopen((c.dir + L"\\clip.ini").c_str(), L"wb")) {
        fwrite(s.data(), 1, s.size(), f);
        fclose(f);
    }
}

static std::vector<ClipEntry> g_clipList;
static bool g_clipListDirty = true;
static int g_clipSavesSeen = -1, g_clipFailsSeen = -1;

static void RefreshClipList() {
    g_clipListDirty = false;
    g_clipList.clear();
    std::wstring root = E->ClipFolder();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        ClipEntry c;
        if (ParseClipIni(root + L"\\" + fd.cFileName, c)) g_clipList.push_back(std::move(c));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_clipList.begin(), g_clipList.end(), [](const ClipEntry& a, const ClipEntry& b) { return a.folderName > b.folderName; });
}

// "Clip 2026-12-17 21-04-33" -> "Dec 17, 21:04"
static std::string ClipWhen(const std::wstring& folder) {
    int y, mo, d, h, mi, s;
    if (swscanf(folder.c_str(), L"Clip %d-%d-%d %d-%d-%d", &y, &mo, &d, &h, &mi, &s) != 6) return "";
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[48];
    snprintf(b, sizeof(b), "%s %d, %02d:%02d", months[std::max(1, std::min(mo, 12)) - 1], d, h, mi);
    return b;
}

// every frame, on any page: a toast when a clip was saved (or there was nothing to save)
static void ClipWatch() {
    int s = E->clipSaves, f = E->clipFails;
    if (g_clipSavesSeen < 0) { g_clipSavesSeen = s; g_clipFailsSeen = f; }
    if (s != g_clipSavesSeen) {
        g_clipSavesSeen = s;
        g_clipListDirty = true;
        Toast("Clip saved. Open Clips to cut it or add it to the soundboard.");
    }
    if (f != g_clipFailsSeen) {
        g_clipFailsSeen = f;
        Toast("Nothing to clip: there was no sound.");
    }
}

// ------------------------------------------------------------------ clip editor
struct CeTrack {
    ClipTrackInfo info;
    std::vector<float> pcm;
    std::vector<ImVec2> peaks;
    float pv0 = -1, pv1 = -1;
    int pw = 0;
};
static struct {
    bool openReq = false;
    ClipEntry entry;
    char name[96] = "";
    std::vector<CeTrack> tr;
    std::atomic<int> state{0};  // 0 closed, 1 loading, 2 ready, 3 failed
    std::thread loader;
    float len = 0, a = 0, b = 0, v0 = 0, v1 = 0;
    int drag = 0;
    bool delArm = false;
    std::shared_ptr<Clip> pv;  // the mix being previewed (your headphones only)
} g_ce;

static void OpenClipEditor(const ClipEntry& c) {
    if (g_ce.loader.joinable()) g_ce.loader.join();
    g_ce.entry = c;
    snprintf(g_ce.name, sizeof(g_ce.name), "%s", c.name.c_str());
    g_ce.tr.clear();
    for (auto& t : c.tracks) {
        CeTrack ct;
        ct.info = t;
        g_ce.tr.push_back(std::move(ct));
    }
    g_ce.len = 0;
    g_ce.v1 = 0;
    g_ce.drag = 0;
    g_ce.delArm = false;
    g_ce.pv.reset();
    g_ce.state = 1;
    g_ce.openReq = true;
    g_ce.loader = std::thread([] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool any = false;
        for (auto& t : g_ce.tr) any |= DecodeAudioFile(g_ce.entry.dir + L"\\" + t.info.file, t.pcm, 330);
        CoUninitialize();
        g_ce.state = any ? 2 : 3;
    });
}

static void CePeaks(CeTrack& t, int w) {
    if (t.pw == w && t.pv0 == g_ce.v0 && t.pv1 == g_ce.v1) return;
    t.pw = w;
    t.pv0 = g_ce.v0;
    t.pv1 = g_ce.v1;
    t.peaks.assign(w, ImVec2(0, 0));
    const size_t total = t.pcm.size() / 2;
    for (int x = 0; x < w; x++) {
        size_t i0 = (size_t)std::max(0.0, (g_ce.v0 + (g_ce.v1 - g_ce.v0) * x / (double)w) * kRate);
        size_t i1 = (size_t)std::max(0.0, (g_ce.v0 + (g_ce.v1 - g_ce.v0) * (x + 1) / (double)w) * kRate);
        i0 = std::min(i0, total);
        i1 = std::min(std::max(i1, i0 + 1), total);
        size_t step = std::max<size_t>(1, (i1 - i0) / 1500);
        float lo = 0, hi = 0;
        for (size_t i = i0; i < i1; i += step) {
            float v = 0.5f * (t.pcm[2 * i] + t.pcm[2 * i + 1]);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        t.peaks[x] = ImVec2(lo, hi);
    }
}

static bool CeAudible(const CeTrack& t, bool anySolo) { return anySolo ? t.info.solo : !t.info.mute; }

// the tracks you picked, mixed. trimmed: only the cut, with 5 ms edges and never clipping
static std::vector<float> CeMix(bool trimmed) {
    bool anySolo = false;
    size_t frames = 0;
    for (auto& t : g_ce.tr) {
        anySolo |= t.info.solo;
        frames = std::max(frames, t.pcm.size() / 2);
    }
    size_t a = 0, b = frames;
    if (trimmed) {
        a = std::min(frames, (size_t)(g_ce.a * kRate));
        b = std::min(frames, std::max(a, (size_t)(g_ce.b * kRate)));
    }
    std::vector<float> out((b - a) * 2, 0.0f);
    for (auto& t : g_ce.tr) {
        if (!CeAudible(t, anySolo) || t.info.vol <= 0) continue;
        const float g = t.info.vol;
        const size_t tf = t.pcm.size() / 2;
        for (size_t f = a; f < b && f < tf; f++) {
            out[2 * (f - a)] += t.pcm[2 * f] * g;
            out[2 * (f - a) + 1] += t.pcm[2 * f + 1] * g;
        }
    }
    if (trimmed) {
        float pk = 0;
        for (float v : out) pk = std::max(pk, fabsf(v));
        const float g = pk > 0.99f ? 0.99f / pk : 1.0f;
        const size_t n = out.size() / 2, edge = std::min<size_t>(240, n / 2);
        for (size_t i = 0; i < n; i++) {
            float k = g;
            if (edge && i < edge) k *= (float)i / edge;
            if (edge && i + edge > n) k *= (float)(n - i) / edge;
            out[2 * i] *= k;
            out[2 * i + 1] *= k;
        }
    }
    return out;
}

static void CePreview(float from) {
    auto c = std::make_shared<Clip>();
    c->pcm = CeMix(false);
    c->name = L"clip preview";
    c->trimStart = g_ce.a;
    c->trimEnd = g_ce.b;
    c->loaded = true;
    g_ce.pv = c;
    E->PreviewClip(c, from);
}
static bool CePlaying() { return g_ce.pv && g_ce.pv->previewPos >= 0; }

static void CeStore() {  // the editor's choices back into clip.ini, so the clip opens the same next time
    ClipEntry& c = g_ce.entry;
    c.name = g_ce.name[0] ? g_ce.name : ToUtf8(c.folderName);
    c.a = g_ce.a;
    c.b = g_ce.b >= g_ce.len - 0.0005f ? 0.0f : g_ce.b;
    for (size_t i = 0; i < c.tracks.size() && i < g_ce.tr.size(); i++) c.tracks[i] = g_ce.tr[i].info;
    WriteClipIni(c);
    g_clipListDirty = true;
}

// the mix, cut, to Loudmix Clips\Exports\<name>.m4a; returns the file ("" if it failed)
static std::wstring CeExport() {
    std::vector<float> mix = CeMix(true);
    if (mix.size() < 2 * 480) return L"";
    std::wstring dir = E->ClipFolder() + L"\\Exports";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring nm = CleanFileName(FromUtf8(g_ce.name[0] ? g_ce.name : "Clip")), base = dir + L"\\" + nm;
    for (int k = 2; GetFileAttributesW((base + L".m4a").c_str()) != INVALID_FILE_ATTRIBUTES ||
                    GetFileAttributesW((base + L".wav").c_str()) != INVALID_FILE_ATTRIBUTES;
         k++)
        base = dir + L"\\" + nm + L" (" + std::to_wstring(k) + L")";
    std::wstring written;
    return EncodeAudioFile(base, mix.data(), mix.size() / 2, written) ? written : L"";
}

static bool RecycleFolder(const std::wstring& dir) {
    std::wstring from = dir;
    from.push_back(L'\0');  // the list ends with two zeros
    SHFILEOPSTRUCTW op = {};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

static void DrawClipEditor() {
    if (g_ce.openReq) {
        g_ce.openReq = false;
        ImGui::OpenPopup("Clip editor");
    }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float Wd = std::min(vp->WorkSize.x * 0.94f, S(1100));
    ImGui::SetNextWindowSize(ImVec2(Wd, 0), ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Col::bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    if (!ImGui::BeginPopupModal("Clip editor", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        return;
    }
    const float W = ImGui::GetContentRegionAvail().x;
    const float x0 = ImGui::GetCursorPosX();
    bool close = false;
    // ---- header: title, name, when, close
    ImGui::PushFont(g_fontBig, ImGui::GetStyle().FontSizeBase * 1.5f);
    ImGui::TextUnformatted("Edit clip");
    ImGui::PopFont();
    ImGui::SameLine(0, S(16));
    ImGui::SetNextItemWidth(S(320));
    ImGui::InputTextWithHint("##cname", "Clip name", g_ce.name, sizeof(g_ce.name));
    ImGui::SameLine(0, S(12));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "%s", ClipWhen(g_ce.entry.folderName).c_str());
    ImGui::SameLine(x0 + W - ImGui::GetFrameHeight());
    if (IconButton("\xEE\x9C\x91", "close", "Close (your changes are kept)")) close = true;
    ImGui::Dummy(ImVec2(0, S(6)));

    const int st = g_ce.state;
    if (st == 1) {
        ImGui::Dummy(ImVec2(0, S(30)));
        Dim("Loading the tracks...");
        ImGui::Dummy(ImVec2(0, S(30)));
    } else if (st == 3) {
        ImGui::Dummy(ImVec2(0, S(20)));
        ImGui::TextColored(Col::warn, "Loudmix can't read this clip's files. Were they moved or deleted?");
        ImGui::Dummy(ImVec2(0, S(20)));
    } else if (st == 2) {
        if (g_ce.loader.joinable()) g_ce.loader.join();
        if (g_ce.len == 0) {
            float len = 0;
            for (auto& t : g_ce.tr) len = std::max(len, (float)(t.pcm.size() / 2) / kRate);
            g_ce.len = std::max(len, 0.1f);
            g_ce.a = Clamp(g_ce.entry.a, 0.0f, g_ce.len);
            g_ce.b = g_ce.entry.b > 0 ? Clamp(g_ce.entry.b, std::min(g_ce.len, g_ce.a + 0.05f), g_ce.len) : g_ce.len;
            g_ce.v0 = 0;
            g_ce.v1 = g_ce.len;
#ifdef LOUDMIX_UI_PREVIEW
            if (const char* t = getenv("LOUDMIX_PREVIEW_CLIPCUT")) {
                float pa = 0, pb = 0;
                if (sscanf(t, "%f,%f", &pa, &pb) == 2) { g_ce.a = pa; g_ce.b = pb; }
            }
#endif
        }
        const float len = g_ce.len, minLen = 0.05f;
        const float leftW = S(250), rowH = S(62), gapY = S(6), WW = W - leftW - S(12);
        const ImVec2 area0 = ImGui::GetCursorScreenPos();
        const float wx = area0.x + leftW + S(12);
        const float span = std::max(g_ce.v1 - g_ce.v0, 1e-4f);
        auto toX = [&](float t) { return wx + (t - g_ce.v0) / span * WW; };
        auto toT = [&](float x) { return Clamp(g_ce.v0 + (x - wx) / WW * span, 0.0f, len); };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        bool remix = false, anySolo = false;
        for (auto& t : g_ce.tr) anySolo |= t.info.solo;
        // ---- one row per track
        for (size_t i = 0; i < g_ce.tr.size(); i++) {
            CeTrack& t = g_ce.tr[i];
            ImGui::PushID((int)i);
            const ImVec4 cc = TrackCol(t.info.kind, (int)i);
            const bool aud = CeAudible(t, anySolo);
            const ImVec2 r0 = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(r0, ImVec2(r0.x + W, r0.y + rowH), U32(Col::card), S(10));
            dl->AddRectFilled(r0, ImVec2(r0.x + S(5), r0.y + rowH), U32(cc, aud ? 1.0f : 0.3f), S(10), ImDrawFlags_RoundLeft);
            ImGui::SetCursorScreenPos(ImVec2(r0.x + S(16), r0.y + S(6)));
            ImGui::PushFont(g_fontBold, 0.0f);
            ImGui::TextColored(aud ? Col::text : Col::dim, "%s", t.info.name.c_str());
            ImGui::PopFont();
            const float fh = ImGui::GetFrameHeight();
            ImGui::SetCursorScreenPos(ImVec2(r0.x + S(14), r0.y + rowH - fh - S(6)));
            if (IconButton(t.info.mute ? I_MUTE : I_VOLUME, "m", t.info.mute ? "Unmute" : "Mute this track", t.info.mute, Col::red)) {
                t.info.mute = !t.info.mute;
                remix = true;
            }
            ImGui::SameLine(0, S(4));
            if (IconButton(I_HEADPH, "s", t.info.solo ? "Solo is on: click to hear the other tracks again" : "Solo: hear only this track", t.info.solo, cc)) {
                t.info.solo = !t.info.solo;
                remix = true;
            }
            ImGui::SameLine(0, S(8));
            float vol = t.info.vol;
            const float sw = leftW - S(14) - 2 * fh - S(12) - S(10);
            if (CoolSlider("##vol", &vol, 0, 2, "%.0f%%", 100, 1.0f, -1, sw)) t.info.vol = vol;
            if (ImGui::IsItemDeactivatedAfterEdit()) remix = true;
            // waveform
            const ImVec2 q(wx, r0.y + S(5)), e(wx + WW, r0.y + rowH - S(5));
            CePeaks(t, (int)WW);
            const float mid = (q.y + e.y) * 0.5f, amp = (e.y - q.y) * 0.48f;
            const ImU32 inCol = U32(cc, aud ? 0.95f : 0.3f), outCol = U32(Col::dim, 0.3f);
            for (int x = 0; x < (int)t.peaks.size(); x++) {
                float tt = g_ce.v0 + span * (x + 0.5f) / WW;
                float y0 = mid - t.peaks[x].y * amp, y1 = mid - t.peaks[x].x * amp;
                if (y1 - y0 < 1) { y0 -= 0.5f; y1 += 0.5f; }
                dl->AddLine(ImVec2(q.x + x + 0.5f, y0), ImVec2(q.x + x + 0.5f, y1), (tt >= g_ce.a && tt <= g_ce.b) ? inCol : outCol);
            }
            ImGui::SetCursorScreenPos(ImVec2(r0.x, r0.y + rowH + gapY));
            ImGui::PopID();
        }
        const float rowsH = (rowH + gapY) * g_ce.tr.size() - gapY;
        const ImVec2 afterRows = ImGui::GetCursorScreenPos();
        // ---- one surface over all the waveforms: drag an edge to cut, click to listen from there
        ImGui::SetCursorScreenPos(ImVec2(wx, area0.y));
        ImGui::InvisibleButton("wave", ImVec2(WW, std::max(rowsH, 1.0f)));
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        const float mx = ImGui::GetIO().MousePos.x;
        if (hov && ImGui::GetIO().MouseWheel != 0) {
            float at = toT(mx), k = ImGui::GetIO().MouseWheel > 0 ? 0.8f : 1.25f;
            float ns = Clamp(span * k, 0.1f, len), f = (mx - wx) / WW;
            g_ce.v0 = Clamp(at - ns * f, 0.0f, std::max(0.0f, len - ns));
            g_ce.v1 = g_ce.v0 + ns;
        }
        const float xa = toX(g_ce.a), xb = toX(g_ce.b), grab = S(10);
        if (ImGui::IsItemActivated()) {
            if (fabsf(mx - xa) < grab && fabsf(mx - xa) <= fabsf(mx - xb)) g_ce.drag = 1;
            else if (fabsf(mx - xb) < grab) g_ce.drag = 2;
            else if (mx < xa) g_ce.drag = 1;
            else if (mx > xb) g_ce.drag = 2;
            else {
                g_ce.drag = 0;
                CePreview(toT(mx));
            }
        }
        if (act && ImGui::IsMousePosValid() && g_ce.drag == 1) g_ce.a = Clamp(toT(mx), 0.0f, g_ce.b - minLen);
        if (act && ImGui::IsMousePosValid() && g_ce.drag == 2) g_ce.b = Clamp(toT(mx), g_ce.a + minLen, len);
        if (ImGui::IsItemDeactivated() && g_ce.drag) {
            CePreview(g_ce.drag == 1 ? g_ce.a : std::max(g_ce.a, g_ce.b - 1.5f));
            g_ce.drag = 0;
        }
        if (hov && !act && (fabsf(mx - xa) < grab || fabsf(mx - xb) < grab)) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        dl->PushClipRect(ImVec2(wx - S(2), area0.y), ImVec2(wx + WW + S(2), area0.y + rowsH + S(24)), true);
        if (xa > wx) dl->AddRectFilled(ImVec2(wx, area0.y), ImVec2(xa, area0.y + rowsH), IM_COL32(0, 0, 0, 110));
        if (xb < wx + WW) dl->AddRectFilled(ImVec2(xb, area0.y), ImVec2(wx + WW, area0.y + rowsH), IM_COL32(0, 0, 0, 110));
        for (int h = 0; h < 2; h++) {
            const float x = h ? xb : xa;
            const bool hot = g_ce.drag == h + 1 || (hov && !act && fabsf(mx - x) < grab);
            const ImU32 col = hot ? IM_COL32_WHITE : U32(Acc2());
            dl->AddLine(ImVec2(x, area0.y), ImVec2(x, area0.y + rowsH), col, S(2.5f));
            ImVec2 t0(h ? x - S(14) : x, area0.y), t1(h ? x : x + S(14), area0.y + S(22));
            dl->AddRectFilled(t0, t1, col, S(4), h ? ImDrawFlags_RoundLeft : ImDrawFlags_RoundRight);
        }
        if (CePlaying()) {
            const float x = toX(g_ce.pv->previewPos);
            dl->AddLine(ImVec2(x, area0.y), ImVec2(x, area0.y + rowsH), IM_COL32_WHITE, S(1.5f));
        }
        // ruler
        float stepT = 60.0f;
        for (float s : {0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 15.0f, 30.0f, 60.0f})
            if (WW / (span / s) >= S(70)) { stepT = s; break; }
        const float ry = area0.y + rowsH + S(3);
        for (float tt = ceilf(g_ce.v0 / stepT - 1e-4f) * stepT; tt <= g_ce.v1 + 1e-4f; tt += stepT) {
            const float x = toX(tt);
            dl->AddLine(ImVec2(x, ry), ImVec2(x, ry + S(5)), U32(Col::dim, 0.6f));
            char lb[24];
            if (stepT >= 1) snprintf(lb, sizeof(lb), "%d:%02d", (int)(tt + 0.5f) / 60, (int)(tt + 0.5f) % 60);
            else snprintf(lb, sizeof(lb), "%.1fs", tt);
            dl->AddText(ImVec2(x + S(3), ry + S(2)), U32(Col::dim, 0.85f), lb);
        }
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(afterRows);
        ImGui::Dummy(ImVec2(W, S(20)));
        Dim("Drag the edges to cut. Click a waveform to listen from there, scroll to zoom. Mute or solo tracks to pick who's in the clip.");
        ImGui::Dummy(ImVec2(0, S(4)));
        // ---- tools
        if (CePlaying()) {
            if (AccentButton(I_STOP "  Stop", ImVec2(S(140), 0))) E->StopPreview();
        } else if (AccentButton(I_PLAY "  Play", ImVec2(S(140), 0))) {
            CePreview(g_ce.a);
        }
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_SEARCH "  Zoom to cut")) {
            const float pad = (g_ce.b - g_ce.a) * 0.08f + 0.05f;
            g_ce.v0 = std::max(0.0f, g_ce.a - pad);
            g_ce.v1 = std::min(len, g_ce.b + pad);
        }
        ImGui::SameLine(0, S(8));
        ImGui::BeginDisabled(g_ce.v0 <= 0 && g_ce.v1 >= len);
        if (GhostButton("Show all")) {
            g_ce.v0 = 0;
            g_ce.v1 = len;
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, S(8));
        if (GhostButton(I_REFRESH "  Reset")) {
            g_ce.a = 0;
            g_ce.b = len;
            g_ce.v0 = 0;
            g_ce.v1 = len;
            for (auto& t : g_ce.tr) {
                t.info.vol = 1;
                t.info.mute = t.info.solo = false;
            }
            remix = true;
        }
        ImGui::SameLine(0, S(20));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Col::dim, "%.1f s  to  %.1f s", g_ce.a, g_ce.b);
        ImGui::SameLine(0, S(12));
        ImGui::PushFont(g_fontBold, 0.0f);
        ImGui::Text("%.1f s long", g_ce.b - g_ce.a);
        ImGui::PopFont();
        if (!E->CanPreview()) ImGui::TextColored(Col::warn, I_HEADPH "  Pick your headphones in Settings to hear the clip here.");
        if (remix && CePlaying()) CePreview(g_ce.pv->previewPos);  // keep playing with the new mix
    }

    // ---- footer
    ImGui::Dummy(ImVec2(0, S(12)));
    const bool ready = st == 2;
    if (g_ce.delArm) {
        ImGui::PushStyleColor(ImGuiCol_Button, Col::red);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Col::red);
        if (ImGui::Button(I_DELETE "  Click again to delete", ImVec2(S(220), 0))) {
            E->StopPreview();
            if (g_ce.loader.joinable()) g_ce.loader.join();
            if (RecycleFolder(g_ce.entry.dir)) Toast("Clip moved to the Recycle Bin.");
            g_clipListDirty = true;
            g_ce.state = 0;
            close = true;
        }
        ImGui::PopStyleColor(2);
        if (!ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_ce.delArm = false;
    } else if (GhostButton(I_DELETE "  Delete clip", ImVec2(S(150), 0))) {
        g_ce.delArm = true;
    }
    const float bw = S(200), dw = S(110);
    ImGui::SameLine(x0 + W - bw * 2 - dw - S(20));
    if (GhostButton("Done", ImVec2(dw, 0))) close = true;
    ImGui::SameLine(0, S(10));
    ImGui::BeginDisabled(!ready);
    if (GhostButton(I_SAVE "  Save as file", ImVec2(bw, 0))) {
        std::wstring f = CeExport();
        if (!f.empty()) {
            Toast("Saved " + ToUtf8(f.substr(f.find_last_of(L'\\') + 1)) + " in Loudmix Clips\\Exports.");
            ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + f + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        } else {
            Toast("Couldn't save the clip.");
        }
    }
    ImGui::SameLine(0, S(10));
    if (AccentButton(I_GRID "  Add to soundboard", ImVec2(bw, 0))) {
        std::wstring f = CeExport();
        if (!f.empty()) {
            E->AddClip(f);
            Toast("Added to your soundboard. Give it a hotkey there.");
            g_page = PG_SOUNDBOARD;
            close = true;
        } else {
            Toast("Couldn't add the clip.");
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsAnyItemActive()) close = true;
    if (close) {
        E->StopPreview();
        if (g_ce.loader.joinable()) g_ce.loader.join();
        if (g_ce.state == 2) CeStore();
        g_ce.tr.clear();
        g_ce.pv.reset();
        g_ce.len = 0;
        g_ce.state = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ------------------------------------------------------------------ the page
void DrawClips() {
    Params& p = E->p;
    PageHeader("Clips", "Instant replay: press one key and the last seconds are saved, every app on its own track.");
    if (g_clipListDirty) RefreshClipList();
#ifdef LOUDMIX_UI_PREVIEW
    static bool pvOpen = false;
    if (!pvOpen && getenv("LOUDMIX_PREVIEW_CLIPEDIT") && !g_clipList.empty()) { pvOpen = true; OpenClipEditor(g_clipList[0]); }
#endif
    const bool on = p.clipOn;

    CardBegin("##replay", nullptr);
    {
        bool b = on;
        if (ToggleSwitch("##clipon", &b)) p.clipOn = b;
        ImGui::SameLine(0, S(12));
        ImGui::PushFont(g_fontBold, ImGui::GetStyle().FontSizeBase * 1.15f);
        ImGui::TextUnformatted("Instant replay");
        ImGui::PopFont();
        ImGui::SameLine(0, S(14));
        if (on) ImGui::TextColored(Col::green, "On: always keeping the last %d seconds", p.clipSeconds.load());
        else ImGui::TextColored(Col::dim, "Off: nothing is recorded and no memory is used");
    }
    ImGui::Dummy(ImVec2(0, S(8)));
    ImGui::BeginDisabled(!on);
    if (BeginGrid("clipset", 2)) {
        ImGui::TableNextColumn();
        SmallCaps("CLIP LENGTH");
        static const int lens[4] = {15, 30, 60, 120};
        static const char* const lensT[4] = {"15 s", "30 s", "60 s", "2 min"};
        int li = 1;
        for (int k = 0; k < 4; k++)
            if (p.clipSeconds == lens[k]) li = k;
        if (Segmented("cliplen", &li, lensT, 4)) p.clipSeconds = lens[li];
        ImGui::Dummy(ImVec2(0, S(6)));
        SmallCaps("SAVE KEY");
        HotkeyButton("clipkey", E->hk[HK_CLIP_SAVE], HK_CLIP_SAVE, nullptr, S(230));
        ImGui::SameLine(0, S(8));
        ImGui::BeginDisabled(E->clipSaving);
        if (AccentButton(I_RECORD "  Save clip now")) E->SaveClipNow();
        ImGui::EndDisabled();
        Dim("Works while you're in a game. You hear a short chime when it's saved.");

        ImGui::TableNextColumn();
        SmallCaps("KEEP A TRACK FOR");
        SwitchRowA("Your mic (what friends hear)", p.clipMic);
        SwitchRowA("Apps: Discord, games, music...", p.clipApps);
        SwitchRowA("Soundboard", p.clipSb);
        auto rs = E->ReplayStatus();
        if (on && !rs.empty()) {
            ImGui::Dummy(ImVec2(0, S(2)));
            SmallCaps("RECORDING NOW");
            const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            const float fh = ImGui::GetFrameHeight();
            for (size_t i = 0; i < rs.size(); i++) {
                std::string nm = ToUtf8(rs[i].name);
                const float w = ImGui::CalcTextSize(nm.c_str()).x + S(36);
                if (i && ImGui::GetItemRectMax().x + S(6) + w < right) ImGui::SameLine(0, S(6));
                const ImVec2 q = ImGui::GetCursorScreenPos();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec4 cc = TrackCol(rs[i].kind, (int)i);
                dl->AddRectFilled(q, ImVec2(q.x + w, q.y + fh), U32(Col::bg), fh * 0.5f);
                const float lv = Clamp(sqrtf(rs[i].level) * 1.5f, 0.0f, 1.0f);
                dl->AddCircleFilled(ImVec2(q.x + S(14), q.y + fh * 0.5f), S(4) + lv * S(2), U32(cc, rs[i].live ? 0.35f + 0.65f * lv : 0.2f));
                dl->AddText(ImVec2(q.x + S(26), q.y + (fh - ImGui::GetTextLineHeight()) * 0.5f), U32(rs[i].live ? Col::text : Col::dim), nm.c_str());
                ImGui::Dummy(ImVec2(w, fh));
            }
            size_t bytes = 0;
            for (auto& r : rs) bytes += (size_t)(p.clipSeconds + 8) * kRate * (r.kind == RK_MIC ? 2 : 4);
            Dim("About %d MB of memory. Apps join when they make sound.", (int)(bytes >> 20) + 1);
        }
        EndGrid();
    }
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, S(4)));
    const std::wstring folder = E->ClipFolder();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Col::dim, "Saved in %s", ToUtf8(folder).c_str());
    ImGui::SameLine(0, S(10));
    if (GhostButton("Open folder")) {
        SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    CardEnd();

    ImGui::Dummy(ImVec2(0, S(4)));
    CardBegin("##cliplist", "Your clips", nullptr, I_RECORD);
    if (g_clipList.empty()) {
        ImGui::Dummy(ImVec2(0, S(8)));
        const std::string key = HotkeyName(E->hk[HK_CLIP_SAVE]);
        if (on) Dim("No clips yet. Press %s when something funny happens.", key.c_str());
        else Dim("No clips yet. Turn on Instant replay, then press %s when something funny happens.", key.c_str());
        ImGui::Dummy(ImVec2(0, S(8)));
    }
    static std::wstring armDel;
    for (size_t i = 0; i < g_clipList.size(); i++) {
        ClipEntry& c = g_clipList[i];
        ImGui::PushID((int)i);
        const ImVec2 q = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x, h = S(62), fh = ImGui::GetFrameHeight();
        ImGui::SetNextItemAllowOverlap();
        const bool clicked = ImGui::InvisibleButton("row", ImVec2(w, h));
        const bool hov = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), U32(hov ? Col::card2 : Col::bg), S(12));
        const float r = S(19);
        const ImVec2 cc(q.x + S(12) + r, q.y + h * 0.5f);
        dl->AddCircleFilled(cc, r, U32(Acc1(), 0.18f));
        const ImVec2 is = ImGui::CalcTextSize(I_RECORD);
        dl->AddText(ImVec2(cc.x - is.x * 0.5f, cc.y - is.y * 0.5f), U32(Acc1()), I_RECORD);
        const float tx = cc.x + r + S(14);
        std::string sub = ClipWhen(c.folderName);
        char lb[48];
        snprintf(lb, sizeof(lb), "  \xC2\xB7  %d s  \xC2\xB7  ", c.seconds);
        sub += lb;
        for (size_t k = 0; k < c.tracks.size(); k++) sub += (k ? ", " : "") + c.tracks[k].name;
        const float textRight = q.x + w - S(12) - fh * 2 - S(6) - S(96) - S(12);
        dl->PushClipRect(q, ImVec2(textRight, q.y + h), true);
        ImGui::PushFont(g_fontBold, 0.0f);
        dl->AddText(ImVec2(tx, q.y + S(11)), U32(Col::text), c.name.c_str());
        ImGui::PopFont();
        dl->AddText(ImVec2(tx, q.y + S(34)), U32(Col::dim), sub.c_str());
        dl->PopClipRect();
        // buttons on the right
        const float by = q.y + (h - fh) * 0.5f, bx = q.x + w - S(12);
        bool act = false;
        ImGui::SetCursorScreenPos(ImVec2(bx - fh, by));
        const bool armed = armDel == c.dir;
        if (IconButton(I_DELETE, "del", armed ? "Click again: move it to the Recycle Bin" : "Delete", armed, Col::red)) {
            act = true;
            if (armed) {
                if (RecycleFolder(c.dir)) Toast("Clip moved to the Recycle Bin.");
                g_clipListDirty = true;
                armDel.clear();
            } else {
                armDel = c.dir;
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(bx - fh * 2 - S(6), by));
        if (IconButton("\xEE\xA0\xB8", "fold", "Show the files")) {
            act = true;
            ShellExecuteW(nullptr, L"open", c.dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::SetCursorScreenPos(ImVec2(bx - fh * 2 - S(6) - S(96) - S(6), by));
        if (AccentButton(I_CUT "  Edit", ImVec2(S(96), 0))) {
            act = true;
            OpenClipEditor(c);
        }
        ImGui::SetCursorScreenPos(ImVec2(q.x, q.y + h + S(6)));
        ImGui::Dummy(ImVec2(0, 0));
        if (clicked && !act) OpenClipEditor(c);
        ImGui::PopID();
        if (g_clipListDirty) break;  // the list changed under us
    }
    CardEnd();
    DrawClipEditor();
}
