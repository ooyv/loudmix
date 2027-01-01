// Loudmix - settings (plain key=value text, UTF-8)
#include "settings.h"
#include "presets.h"
#include <cstdio>
#include <sstream>
#include <fstream>

static std::wstring SettingsPath() { return AppDataDir() + L"Loudmix.ini"; }

static std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}
static float F(const std::string& s, float def) { char* e = nullptr; float v = strtof(s.c_str(), &e); return e == s.c_str() ? def : v; }
static int I(const std::string& s, int def) { char* e = nullptr; long v = strtol(s.c_str(), &e, 10); return e == s.c_str() ? def : (int)v; }
static uint32_t U(const std::string& s) { return (uint32_t)strtoul(s.c_str(), nullptr, 10); }

std::string SerializeSettings(Engine& e, const UiPrefs& ui) {
    std::ostringstream o;
    Params& p = e.p;
    for (int i = vfx::CustomFirst(); i < vfx::VoiceCount(); i++)
        if (!vfx::IsEmpty(i))
            o << "customVoice=" << vfx::Voices()[i].id << "|" << vfx::Voices()[i].name << "|" << vfx::CustomIconOf(i) << "|"
              << vfx::VoiceParams(vfx::CopyVoice(i)) << "\n";
    {
        LockS l(e.lock);
        o << "micId=" << ToUtf8(e.micId) << "\n";
        o << "friendsId=" << ToUtf8(e.friendsId) << "\n";
        o << "monitorId=" << ToUtf8(e.monitorId) << "\n";
        o << "clipDir=" << ToUtf8(e.clipDir) << "\n";
    }
    o << "clipOn=" << p.clipOn << "\nclipSeconds=" << p.clipSeconds << "\nclipMic=" << p.clipMic << "\nclipApps=" << p.clipApps
      << "\nclipSb=" << p.clipSb << "\n";
    o << "micFriends=" << p.micFriends << "\nmicMe=" << p.micMe << "\nmicMute=" << p.micMute
      << "\nmicMode=" << p.micMode << "\nvoice=" << vfx::Voices()[std::max(0, std::min(p.voice.load(), vfx::VoiceCount() - 1))].id << "\nboostDb=" << p.boostDb << "\nbassDb=" << p.bassDb
      << "\ndistortion=" << p.distortion << "\nearrapePowerDb=" << p.earrapePowerDb << "\nearrapeApps=" << p.earrapeApps << "\nearrapeIntro=" << p.earrapeIntro
      << "\ngateOn=" << p.gateOn << "\ngateDb=" << p.gateDb << "\nduckOn=" << p.duckOn << "\nduckDb=" << p.duckDb
      << "\nsbFriends=" << p.sbFriends << "\nsbMe=" << p.sbMe << "\nfriendsMaster=" << p.friendsMaster
      << "\nmeMaster=" << p.meMaster << "\nfriendsLimiter=" << p.friendsLimiter << "\nprotectEars=" << p.protectEars << "\nhideFromRecorders=" << p.hideFromRecorders
      << "\ncloseToTray=" << ui.closeToTray << "\nstartWithWindows=" << ui.startWithWindows << "\nwinW=" << ui.winW
      << "\nwinH=" << ui.winH << "\nseenWelcome=" << ui.seenWelcome << "\n";
    for (int i = 0; i < HK_COUNT; i++) o << "hk" << i << "=" << e.hk[i].load() << "\n";
    o << "eqOn=" << p.eqOn << "\ncompOn=" << p.compOn << "\ncompThr=" << p.compThr << "\ncompRatio=" << p.compRatio
      << "\ncompAtk=" << p.compAtk << "\ncompRel=" << p.compRel << "\ncompMakeup=" << p.compMakeup << "\naiOn=" << p.aiOn
      << "\naiAmount=" << p.aiAmount << "\npitchSemis=" << p.pitchSemis << "\nearrapeStyle=" << p.earrapeStyle
      << "\ntheme=" << ui.theme << "\ncurrentPreset=" << ui.currentPreset << "\npresetModified=" << ui.presetModified
      << "\nautoUpdate=" << ui.autoUpdate << "\nupdateRepo=" << ui.updateRepo << "\n";
    for (int i = 0; i < kBands; i++) {
        EqBandDef b = p.eq[i].Get();
        o << "eq" << i << "=" << b.type << "," << b.freq << "," << b.gain << "," << b.q << "," << b.on << "\n";
    }
    for (int i = 0; i < 9; i++) if (!ui.favs[i].empty()) o << "fav" << i << "=" << ui.favs[i] << "\n";
    {
        std::string favs;
        uint64_t fm = p.voiceFavs;
        const int nv = std::min(vfx::VoiceCount(), kMaxVoices);
        for (int i = 1; i < nv; i++) if ((fm >> i & 1) && !vfx::IsEmpty(i)) favs += std::string(favs.empty() ? "" : ",") + vfx::Voices()[i].id;
        o << "voiceFavs=" << favs << "\n";
        for (int i = 0; i < nv; i++) {
            float s = p.vStrength[i], pt = p.vPitch[i], th = p.vThroat[i];
            if ((s != 1.0f || pt != 0 || th != 0) && !vfx::IsEmpty(i)) o << "voiceTweak=" << vfx::Voices()[i].id << "|" << s << "|" << pt << "|" << th << "\n";
        }
        if (p.myVoiceHz > 0) o << "myVoiceHz=" << p.myVoiceHz << "\n";
    }
    for (auto& pr : Presets()) if (!pr.builtin) o << "preset=" << SerializePreset(pr) << "\n";
    LockS l(e.lock);
    for (auto& a : e.apps) {
        if (a->removed) continue;
        o << "app=" << ToUtf8(a->exe) << "|" << ToUtf8(a->display) << "|" << a->friends << "|" << a->me << "|" << a->mute << "|" << a->dedicated << "\n";
    }
    for (auto& c : e.clips) {  // path|volume|hotkey|trim start|trim end|fade in|fade out|name (older versions read the first 3)
        o << "clip=" << ToUtf8(c->path) << "|" << c->vol << "|" << c->hotkey;
        o << "|" << c->trimStart << "|" << c->trimEnd << "|" << c->fadeIn << "|" << c->fadeOut << "|" << ToUtf8(c->name);
        o << "\n";
    }
    return o.str();
}

void LoadSettings(Engine& e, UiPrefs& ui) {
    for (int i = 0; i < kBands; i++) e.p.eq[i].Set(DefaultBand(i));  // flat 10-band EQ unless the ini says otherwise
    e.p.eqVersion++;
    std::ifstream in(SettingsPath().c_str(), std::ios::binary);
    if (!in) return;
    std::string line;
    Params& p = e.p;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "micId") e.micId = FromUtf8(v);
        else if (k == "friendsId") e.friendsId = FromUtf8(v);
        else if (k == "monitorId") e.monitorId = FromUtf8(v);
        else if (k == "clipDir") e.clipDir = FromUtf8(v);
        else if (k == "clipOn") p.clipOn = I(v, 0) != 0;
        else if (k == "clipSeconds") p.clipSeconds = std::max(5, std::min(I(v, 30), 300));
        else if (k == "clipMic") p.clipMic = I(v, 1) != 0;
        else if (k == "clipApps") p.clipApps = I(v, 1) != 0;
        else if (k == "clipSb") p.clipSb = I(v, 1) != 0;
        else if (k == "micFriends") p.micFriends = F(v, 1);
        else if (k == "micMe") p.micMe = F(v, 0);
        else if (k == "micMute") p.micMute = I(v, 0) != 0;
        else if (k == "micMode") p.micMode = I(v, 0);
        else if (k == "voice") {
            static const char* legacy[] = {"normal", "chipmunk", "demon", "robot", "radio"};  // up to 1.5: a number
            int idx = vfx::SavedVoiceIndex(v.c_str());
            if (idx < 0 && !v.empty() && isdigit((unsigned char)v[0])) idx = vfx::VoiceIndex(legacy[std::max(0, std::min(I(v, 0), 4))]);
            p.voice = std::max(0, std::min(idx, kMaxVoices - 1));
        }
        else if (k == "customVoice") {
            std::vector<std::string> f = Split(v, '|');
            if (f.size() >= 4) {
                vfx::VoiceDef d;
                vfx::ParseVoiceParams(f[3], d);
                vfx::CreateCustom(d, f[1].c_str(), I(f[2], 0), f[0].c_str());
            }
        }
        else if (k == "voiceFavs") {
            uint64_t fm = 0;
            size_t a = 0;
            while (a <= v.size()) {
                size_t b = v.find(',', a);
                if (b == std::string::npos) b = v.size();
                int idx = vfx::SavedVoiceIndex(v.substr(a, b - a).c_str());
                if (idx > 0 && idx < kMaxVoices) fm |= 1ull << idx;
                a = b + 1;
            }
            p.voiceFavs = fm;
        }
        else if (k == "voiceTweak") {
            char id[64] = {};
            float s = 1, pt = 0, th = 0;
            if (sscanf(v.c_str(), "%63[^|]|%f|%f|%f", id, &s, &pt, &th) == 4) {
                int idx = vfx::VoiceIndex(id);
                if (idx >= 0 && idx < kMaxVoices) {
                    p.vStrength[idx] = Clamp(s, 0.0f, 1.5f);
                    p.vPitch[idx] = Clamp(pt, -12.0f, 12.0f);
                    p.vThroat[idx] = Clamp(th, -1.0f, 1.0f);
                }
            }
        }
        else if (k == "myVoiceHz") p.myVoiceHz = Clamp(F(v, 0), 0.0f, 400.0f);
        else if (k == "boostDb") p.boostDb = F(v, 0);
        else if (k == "bassDb") p.bassDb = F(v, 0);
        else if (k == "distortion") p.distortion = F(v, 0);
        else if (k == "earrapePowerDb") p.earrapePowerDb = F(v, 30);
        else if (k == "earrapeApps") p.earrapeApps = I(v, 0) != 0;
        else if (k == "earrapeIntro") p.earrapeIntro = I(v, 1) != 0;
        else if (k == "gateOn") p.gateOn = I(v, 1) != 0;
        else if (k == "gateDb") p.gateDb = F(v, -45);
        else if (k == "duckOn") p.duckOn = I(v, 1) != 0;
        else if (k == "duckDb") p.duckDb = F(v, -10);
        else if (k == "sbFriends") p.sbFriends = F(v, 1);
        else if (k == "sbMe") p.sbMe = F(v, 1);
        else if (k == "friendsMaster") p.friendsMaster = F(v, 1);
        else if (k == "meMaster") p.meMaster = F(v, 1);
        else if (k == "friendsLimiter") p.friendsLimiter = I(v, 1) != 0;
        else if (k == "protectEars") p.protectEars = I(v, 1) != 0;
        else if (k == "hideFromRecorders") p.hideFromRecorders = I(v, 1) != 0;
        else if (k == "closeToTray") ui.closeToTray = I(v, 1) != 0;
        else if (k == "startWithWindows") ui.startWithWindows = I(v, 1) != 0;
        else if (k == "winW") ui.winW = I(v, 0);
        else if (k == "winH") ui.winH = I(v, 0);
        else if (k == "seenWelcome") ui.seenWelcome = I(v, 0) != 0;
        else if (k == "eqOn") p.eqOn = I(v, 1) != 0;
        else if (k == "compOn") p.compOn = I(v, 0) != 0;
        else if (k == "compThr") p.compThr = F(v, -22);
        else if (k == "compRatio") p.compRatio = F(v, 3);
        else if (k == "compAtk") p.compAtk = F(v, 4);
        else if (k == "compRel") p.compRel = F(v, 120);
        else if (k == "compMakeup") p.compMakeup = F(v, 4);
        else if (k == "aiOn") p.aiOn = I(v, 0) != 0;
        else if (k == "aiAmount") p.aiAmount = F(v, 1);
        else if (k == "pitchSemis") p.pitchSemis = F(v, 0);
        else if (k == "earrapeStyle") {  // a mode this version doesn't have: back to Clear
            const int st = I(v, 0);
            p.earrapeStyle = st >= 0 && st < ER_COUNT ? st : ER_CLEAR;
        }
        else if (k == "theme") ui.theme = I(v, 0);
        else if (k == "currentPreset") ui.currentPreset = v;
        else if (k == "presetModified") ui.presetModified = I(v, 0) != 0;
        else if (k == "autoUpdate") ui.autoUpdate = I(v, 1) != 0;
        else if (k == "updateRepo") ui.updateRepo = v;
        else if (k.size() == 3 && k.compare(0, 2, "eq") == 0 && isdigit((unsigned char)k[2])) {
            EqBandDef d = DefaultBand(k[2] - '0');
            int on = 1;
            if (sscanf(v.c_str(), "%d,%f,%f,%f,%d", &d.type, &d.freq, &d.gain, &d.q, &on) >= 4) {
                d.on = on != 0;
                d.type = std::max(0, std::min(d.type, BT_COUNT - 1));
                p.eq[k[2] - '0'].Set(d);
                p.eqVersion++;
            }
        } else if (k.size() == 4 && k.compare(0, 3, "fav") == 0 && isdigit((unsigned char)k[3])) {
            ui.favs[k[3] - '0'] = v;
        } else if (k == "preset") {
            MicPreset pr;
            if (ParsePreset(v, pr) && !FindPreset(pr.name)) Presets().push_back(pr);
        }
        else if (k.size() > 2 && k.compare(0, 2, "hk") == 0) {
            int i = I(k.substr(2), -1);
            if (i >= 0 && i < HK_COUNT) e.hk[i] = U(v);
        } else if (k == "app") {
            auto f = Split(v, '|');
            if (f.size() >= 5 && !f[0].empty()) {
                auto a = e.AddApp(FromUtf8(f[0]), FromUtf8(f[1]), f.size() >= 6 && I(f[5], 0) != 0);
                a->friends = F(f[2], 1);
                a->me = Clamp(F(f[3], 1), 0, 1);
                a->mute = I(f[4], 0) != 0;
            }
        } else if (k == "clip") {
            auto f = Split(v, '|');
            if (f.size() >= 3 && !f[0].empty()) {
                auto c = e.AddClip(FromUtf8(f[0]));
                c->vol = F(f[1], 1);
                c->hotkey = U(f[2]);
                if (f.size() >= 7) {
                    c->trimStart = Clamp(F(f[3], 0), 0.0f, 600.0f);
                    c->trimEnd = Clamp(F(f[4], 0), 0.0f, 600.0f);
                    c->fadeIn = Clamp(F(f[5], 0), 0.0f, 10.0f);
                    c->fadeOut = Clamp(F(f[6], 0), 0.0f, 10.0f);
                }
                if (f.size() >= 8 && !f[7].empty()) c->name = FromUtf8(f[7]);
            }
        }
    }
}

void SaveSettingsIfChanged(Engine& e, const UiPrefs& ui, bool force) {
    static std::string last;
    std::string s = SerializeSettings(e, ui);
    if (!force && s == last) return;
    std::wstring path = SettingsPath(), tmp = path + L".tmp";
    {
        std::ofstream out(tmp.c_str(), std::ios::binary | std::ios::trunc);
        if (!out) return;
        out << s;
    }
    if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) last = s;
}
