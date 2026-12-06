// The "Dialogue Subtitles" option as the game reads it (PersuasionSubtitleFix and DialogueSubtitlesSettingFix, issue #57).
//
// The remaster's options page stores "Dialogue Subtitles" in the game's old engine, as the INI setting
// bDialogueSubtitles:GamePlay (Oblivion.ini [GamePlay]; build 19115871: a Setting object at exe+0x941DAB0, the bool at +0,
// the name pointer at +8). The old engine's dialogue window reads it for every line it sends (exe+0x6760A01 and five more
// senders: its own subtitle tile is visible = the setting); nothing on the Unreal side keeps a copy. Both keys read that
// one byte; this file finds it once (its exact name string and the one static initialiser that loads it) and answers
// 1 (on), 0 (off) or -1 (not found, or the object at the address does not hold its name: then each key leaves the game as it is).
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// The bool INI setting's static initialiser: mov r8b,def; lea rdx,[name]; lea rcx,[setting]; call Setting::Setting
constexpr const char* kSettingInit = "41 B0 ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8";
constexpr const char kSettingName[] = "bDialogueSubtitles:GamePlay";

const uint8_t* g_setting = nullptr;  // the Setting object (bool at +0, name pointer at +8)
const char* g_name = nullptr;        // its name string in .rdata
bool g_looked = false;               // FindDialogueSubtitlesSetting has run (start-up, loader thread)
std::atomic<int> g_nameOk{-1};       // -1 not checked yet, 1 the object holds its name, 0 it does not (both keys stay stock)

Pattern Exact(const void* data, size_t size)
{
    Pattern p;
    p.bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    p.care.assign(size, 1);
    return p;
}

}  // namespace

bool DiscoverDialogueSubtitlesSetting(const GameModule& game, const uint8_t** setting, const char** name)
{
    // the first result is kept: both keys' discovery and the install ask for the same answer (one .text scan, not three)
    static const uint8_t* cachedBase = nullptr;
    static const uint8_t* cachedSetting = nullptr;
    static const char* cachedName = nullptr;
    if (cachedBase == game.base && cachedSetting) {
        *setting = cachedSetting;
        *name = cachedName;
        return true;
    }
    const auto names = FindAll(game.rdata, Exact(kSettingName, sizeof kSettingName));
    const uint8_t* s = nullptr;
    int inits = 0;
    if (names.size() == 1)
        for (uint8_t* p : FindAll(game.text, ParsePattern(kSettingInit)))
            if (RipTarget(p + 3, 3, 7) == names[0]) {
                s = RipTarget(p + 10, 3, 7);
                ++inits;
            }
    if (inits != 1 || !game.data.Contains(s) || !game.data.Contains(s + 15)) {
        Log("[subset] the Dialogue Subtitles setting (%s) not found (%zu names, %d initialisers)", kSettingName, names.size(),
            inits);
        return false;
    }
    *setting = s;
    *name = reinterpret_cast<const char*>(names[0]);
    cachedBase = game.base;
    cachedSetting = s;
    cachedName = *name;
    return true;
}

bool FindDialogueSubtitlesSetting()
{
    if (g_looked) return g_setting != nullptr;
    g_looked = true;
    const uint8_t* s = nullptr;
    const char* n = nullptr;
    if (!DiscoverDialogueSubtitlesSetting(Game(), &s, &n)) return false;
    g_setting = s;
    g_name = n;
    g_nameOk = -1;
    Log("[subset] %s at exe+0x%llX", kSettingName, static_cast<unsigned long long>(s - Game().base));
    return true;
}

int DialogueSubtitlesOn()
{
    const uint8_t* const s = g_setting;
    if (!s) return -1;
    int ok = g_nameOk.load(std::memory_order_relaxed);
    if (ok < 0) {
        // The setting's constructor stores the name pointer at +8 during the exe's static initialisation: after our install
        // on the version.dll route, before it on the OBSE64 route. Either way this first read comes from game code (a
        // dialogue line, a persuasion frame), long after both.
        const char* const name = *reinterpret_cast<const char* const*>(s + 8);
        ok = name == g_name ? 1 : 0;
        g_nameOk = ok;
        if (!ok) Log("[subset] the Dialogue Subtitles setting at %p does not hold its name: both subtitle keys stay as the game", s);
    }
    if (!ok) return -1;
    return *s ? 1 : 0;
}

void DialogueSubtitlesSettingTestSetup(const uint8_t* fakeSetting, const char* fakeName)
{
    static const uint8_t* realSetting = nullptr;
    static const char* realName = nullptr;
    static bool saved = false;
    if (fakeSetting) {
        if (!saved) {
            realSetting = g_setting;
            realName = g_name;
            saved = true;
        }
        g_setting = fakeSetting;
        g_name = fakeName;
    } else if (saved) {
        g_setting = realSetting;
        g_name = realName;
        saved = false;
    }
    g_nameOk = -1;
}

}  // namespace opf
