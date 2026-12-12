// The in-game subtitle option as the game reads it (PersuasionSubtitleFix, issue #57).
//
// The remaster's options page (Settings > Interface > Subtitle Visibility, the data table row "SubtitleVisibility") stores
// the option in the console variable Altar.Subtitle.Visibility: choosing Off / On runs `Altar.Subtitle.Visibility 0` / `1`,
// and the value is kept in Saved/SaveGames/Save_Settings.sav. Every subtitle the remaster draws obeys it: the HUD subtitle
// view model (GetSubtitleVisibility = its own switch AND this cvar), the dialogue window's line text
// (GetSubtitleVisibilityCVarSettings) and the video subtitles. (The old engine's Oblivion.ini bools bDialogueSubtitles /
// bGeneralSubtitles are on no options page in the remaster; an earlier version of this file read them: findings sub57.)
//
// This file finds the cvar's value slot once (build 19115871: exe+0x9307CF8) through the cvar's one registration by name,
// checks that the game reads the slot the way this file does (the native read `mov rax,[slot]; movzx eax,byte [rax]; ret`),
// and answers 1 (on), 0 (off) or -1 (not found, or the cvar not registered yet: then the key leaves the game as it is).
#include "common.h"

namespace opf {
namespace {

// A bool cvar's registration (default 1): lea r9,[help]; mov r8b,1; mov [rsp+20h],0; lea rdx,[name];
// call [rax+20h] (RegisterConsoleVariable); ...; call [rax+50h]; lea rcx,..; mov [valueSlot],rax
constexpr const char* kCvarReg =
    "4C 8D 0D ?? ?? ?? ?? 41 B0 01 C7 44 24 20 00 00 00 00 48 8D 15 ?? ?? ?? ?? FF 50 20 48 8B D0 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 8B 01 FF 50 50 48 8D 0D ?? ?? ?? ?? "
    "48 89 05 ?? ?? ?? ??";
constexpr size_t kCvarName = 18, kCvarSlot = 77;
constexpr const wchar_t kCvarNameW[] = L"Altar.Subtitle.Visibility";
// The game's native read of a bool cvar's value: mov rax,[valueSlot]; movzx eax,byte [rax]; ret
constexpr const char* kCvarRead = "48 8B 05 ?? ?? ?? ?? 0F B6 00 C3";

const uint8_t* g_slot = nullptr;  // the value slot (.data): a pointer to the cvar's game-thread value, set at registration
bool g_looked = false;            // FindSubtitleOption has run (start-up, loader thread)

Pattern Exact(const void* data, size_t size)
{
    Pattern p;
    p.bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    p.care.assign(size, 1);
    return p;
}

// The value through the slot; false if a read faults
bool ReadOption(const uint8_t* slot, const uint8_t** value, uint8_t* v)
{
    __try {
        *value = *reinterpret_cast<const uint8_t* const*>(slot);
        if (!*value) return true;
        *v = **value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool DiscoverSubtitleOption(const GameModule& game, const uint8_t** slot, const uint8_t** read)
{
    // the first result is kept: the key's discovery and its install ask for the same answer (one .text scan, not two)
    static const uint8_t* cachedBase = nullptr;
    static const uint8_t* cachedSlot = nullptr;
    static const uint8_t* cachedRead = nullptr;
    if (cachedBase == game.base && cachedSlot) {
        *slot = cachedSlot;
        if (read) *read = cachedRead;
        return true;
    }
    const auto wnames = FindAll(game.rdata, Exact(kCvarNameW, sizeof kCvarNameW));
    const uint8_t* s = nullptr;
    int regs = 0;
    if (wnames.size() == 1)
        for (uint8_t* p : FindAll(game.text, ParsePattern(kCvarReg)))
            if (RipTarget(p + kCvarName, 3, 7) == wnames[0]) {
                s = RipTarget(p + kCvarSlot, 3, 7);
                ++regs;
            }
    if (regs != 1 || !game.data.Contains(s) || !game.data.Contains(s + 7)) {
        Log("[subset] the Subtitle Visibility option (Altar.Subtitle.Visibility) not found (%zu names, %d registrations)",
            wnames.size(), regs);
        return false;
    }
    // the game reads the value through the slot as one byte (its native read; the first one is kept)
    const uint8_t* r = nullptr;
    int reads = 0;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kCvarRead)))
        if (RipTarget(p, 3, 7) == s) {
            if (!r) r = p;
            ++reads;
        }
    if (reads < 1) {
        Log("[subset] the Subtitle Visibility option's read not found (%d candidates; changed by an update?)", reads);
        return false;
    }
    *slot = s;
    if (read) *read = r;
    cachedBase = game.base;
    cachedSlot = s;
    cachedRead = r;
    return true;
}

bool FindSubtitleOption()
{
    if (g_looked) return g_slot != nullptr;
    g_looked = true;
    const uint8_t* s = nullptr;
    if (!DiscoverSubtitleOption(Game(), &s, nullptr)) return false;
    g_slot = s;
    Log("[subset] the Subtitle Visibility option (Altar.Subtitle.Visibility) value slot at exe+0x%llX",
        static_cast<unsigned long long>(s - Game().base));
    return true;
}

int SubtitleOptionOn()
{
    const uint8_t* const s = g_slot;
    if (!s) return -1;
    const uint8_t* value = nullptr;
    uint8_t v = 0;
    if (!ReadOption(s, &value, &v) || !value) return -1;  // not registered yet, or a fault: the game's behaviour
    return v ? 1 : 0;
}

void SubtitleOptionTestSetup(const uint8_t* fakeSlot)
{
    static const uint8_t* realSlot = nullptr;
    static bool saved = false;
    if (fakeSlot) {
        if (!saved) {
            realSlot = g_slot;
            saved = true;
        }
        g_slot = fakeSlot;
    } else if (saved) {
        g_slot = realSlot;
        saved = false;
    }
}

}  // namespace opf
