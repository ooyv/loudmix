// Loudmix - the voice list. Real speaking pitches and throat sizes come from speech research:
// men ~85-155 Hz, women ~165-255 Hz, children ~250-400 Hz; a woman's vocal tract is ~15-20%
// shorter than a man's, a child's ~30% (formants rise by the same amount).
#include "voicefx.h"

namespace vfx {

static std::vector<VoiceDef> Build() {
    std::vector<VoiceDef> L;
    auto add = [&](const char* id, const char* name, const char* desc, const char* icon, int cat) -> VoiceDef& {
        VoiceDef v;
        v.id = id; v.name = name; v.desc = desc; v.icon = icon; v.cat = cat;
        L.push_back(v);
        return L.back();
    };
    VoiceDef* v;
    add("normal", "Normal", "Your own voice", "\xEE\x9C\xA0", -1);

    // ---------------------------------------------------------------- people: one girl, one man
    v = &add("girl", "Girl", "A natural young woman", "\xE2\x99\x80", VC_PEOPLE);
    v->hz = 215; v->tract = 1.17f; v->breath = 0.05f; v->highDb = 1.5f;
    v = &add("man", "Man", "A deep, grown man", "\xE2\x99\x82", VC_PEOPLE);
    v->hz = 98; v->tract = 0.94f; v->lowDb = 2;

    // ---------------------------------------------------------------- robots and radio
    v = &add("robot", "Robot", "Flat metal monotone", "\xEE\xA6\x9A", VC_ROBOTS);
    v->monoHz = 105; v->form = 0.97f; v->ringHz = 50; v->ringMix = 0.2f; v->flanger = 0.55f; v->peakHz = 1800; v->peakDb = 3; v->gainDb = 2.5f;
    v = &add("android", "Android", "Smooth synthetic voice", "\xE2\x9A\x99", VC_ROBOTS);
    v->tune = 1.0f; v->form = 1.04f; v->flanger = 0.4f; v->highDb = 2; v->gainDb = 1.2f;
    v = &add("cyborg", "Cyborg", "Half human, half machine", "\xE2\x9A\x9B", VC_ROBOTS);
    v->semis = -3; v->form = 0.94f; v->ringHz = 70; v->ringMix = 0.35f; v->crushBits = 11; v->crushHz = 24000; v->drive = 0.8f;
    v = &add("autotune", "Auto-Tune", "Every word lands on a note", "\xE2\x99\xAC", VC_ROBOTS);
    v->tune = 1.0f; v->reverb = 0.1f;
    v = &add("radio", "Radio", "Old walkie-talkie", "\xE2\x9A\x9F", VC_ROBOTS);
    v->hp = 450; v->lp = 2800; v->drive = 3; v->gainDb = -3.5f;
    v = &add("phone", "Phone Call", "Crackly phone line", "\xE2\x98\x8E", VC_ROBOTS);
    v->hp = 320; v->lp = 3400; v->drive = 1.2f; v->crushBits = 9; v->crushHz = 8000; v->gainDb = -1.3f;
    v = &add("8bit", "8-Bit", "Retro game console", "\xE2\x96\xA6", VC_ROBOTS);
    v->tune = 1.0f; v->crushBits = 5; v->crushHz = 11025; v->hp = 200; v->gainDb = 1.9f;

    // ---------------------------------------------------------------- creatures
    v = &add("demon", "Demon", "Low, rough and evil", "\xE2\x99\xA8", VC_CREATURES);
    v->semis = -8; v->form = 0.74f; v->growl = 0.55f; v->drive = 1.2f; v->reverb = 0.18f; v->roomSize = 0.85f; v->lowDb = 3; v->gainDb = -4.7f;
    v = &add("monster", "Monster", "Growling beast", "\xE2\x98\xA0", VC_CREATURES);
    v->semis = -11; v->form = 0.66f; v->growl = 0.75f; v->drive = 1.5f; v->lowDb = 4; v->reverb = 0.1f; v->gainDb = -5.3f;
    v = &add("dragon", "Dragon", "Ancient and enormous", "\xE2\x99\x86", VC_CREATURES);
    v->semis = -14; v->form = 0.6f; v->growl = 0.6f; v->reverb = 0.3f; v->roomSize = 0.95f; v->lowDb = 4; v->gainDb = -2.0f;
    v = &add("alien", "Alien", "From another planet", "\xE2\x98\x84", VC_CREATURES);
    v->semis = 4; v->form = 0.82f; v->ringHz = 190; v->ringMix = 0.35f; v->chorus = 0.4f; v->gainDb = 4.0f;
    v = &add("ghost", "Ghost", "Whispery spirit", "\xE2\x98\x81", VC_CREATURES);
    v->semis = 2; v->whisper = 0.7f; v->vibHz = 4; v->vibCents = 35; v->reverb = 0.3f; v->roomSize = 0.85f; v->gainDb = -1.0f;
    v = &add("goblin", "Goblin", "Small, nasal and sneaky", "\xE2\x99\xA3", VC_CREATURES);
    v->semis = 6; v->form = 1.12f; v->peakHz = 1300; v->peakDb = 7; v->peakQ = 2; v->drive = 0.6f; v->gainDb = -3.6f;
    v = &add("zombie", "Zombie", "Groaning undead", "\xE2\x98\xA3", VC_CREATURES);
    v->semis = -4; v->form = 0.86f; v->growl = 0.45f; v->breath = 0.22f; v->jitter = 35; v->lp = 5000; v->gainDb = 1.4f;

    // ---------------------------------------------------------------- fun and places
    v = &add("chipmunk", "Chipmunk", "Sped-up cartoon squeak", "\xE2\x8F\xA9", VC_FUN);
    v->semis = 9; v->form = 1.5f;
    v = &add("helium", "Helium", "Breathed a balloon", "\xE2\x97\x8B", VC_FUN);
    v->form = 1.62f;
    v = &add("whisper", "Whisper", "Pure whisper, no voice", "\xE2\x80\xA6", VC_FUN);
    v->whisper = 1.0f; v->hp = 150; v->gainDb = -1.4f;
    v = &add("underwater", "Underwater", "Talking in the deep end", "\xE2\x99\x92", VC_FUN);
    v->lp = 750; v->vibHz = 7; v->vibCents = 55; v->chorus = 0.5f; v->gainDb = 2.4f;
    v = &add("cave", "Cave", "Big echo in a cave", "\xE2\x97\xA0", VC_FUN);
    v->echoMs = 280; v->echoFb = 0.45f; v->echoMix = 0.35f; v->reverb = 0.3f; v->roomSize = 0.9f; v->gainDb = -2.3f;
    v = &add("announcer", "Announcer", "Stadium speaker", "\xE2\x9A\x91", VC_FUN);
    v->semis = -1; v->form = 0.96f; v->hp = 180; v->peakHz = 2200; v->peakDb = 3; v->reverb = 0.3f; v->roomSize = 0.95f; v->gainDb = -0.1f;
    v->echoMs = 140; v->echoFb = 0.2f; v->echoMix = 0.2f;
    return L;
}

static const std::vector<VoiceDef>& Table() { static const std::vector<VoiceDef> v = Build(); return v; }
const VoiceDef* Voices() { return Table().data(); }
int VoiceCount() { return (int)Table().size(); }
int VoiceIndex(const char* id) {
    if (!id) return -1;
    for (int i = 0; i < VoiceCount(); i++) if (!strcmp(Voices()[i].id, id)) return i;
    return -1;
}
int SavedVoiceIndex(const char* id) {
    int i = VoiceIndex(id);
    if (i >= 0 || !id) return i;
    // 1.6.0 had more girl and guy voices: they now map to the one Girl and the one Man
    static const char* girls[] = {"teen-girl", "soft-girl", "cute-girl", "woman", "little-girl", "diva", "anime-girl",
                                  "kawaii", "magical-girl", "chibi", "idol"};
    static const char* guys[] = {"deep", "narrator", "giant", "old-man", "anime-boy", "kid", "baby"};
    for (const char* g : girls) if (!strcmp(g, id)) return VoiceIndex("girl");
    for (const char* g : guys) if (!strcmp(g, id)) return VoiceIndex("man");
    return -1;
}
const char* CategoryName(int cat) {
    static const char* n[VC_COUNT] = {"Girl & man", "Robots & radio", "Creatures", "Fun & places"};
    return cat >= 0 && cat < VC_COUNT ? n[cat] : "";
}

}  // namespace vfx
