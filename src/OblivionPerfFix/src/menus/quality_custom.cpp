// QualityCustomFix (S-051 / S-071): the settings menu's "Quality Level" row with "Custom" sets every quality setting to Low and back
// each time the Graphics page is made. A game bug, also without the mod.
//
// What the game does (build 19115871, read in its code and its table): the row has five entries, Low, Medium, High and Ultra with ten
// commands each and "Custom" with none, numbered 0 to 4. The row's table says that Custom is number 5. While the row is made,
// UVModernSettingWidget::SetSettingRow (exe+0x48F5220) looks which entry fits the saved options; for a mixture it takes the table's
// number for Custom, and its call at +7Fh hands that 5 to ApplyNewValue (exe+0x48DB1F0). 5 is not below the number of entries, so
// ApplyNewValue falls back to entry 0 and sends Low's ten commands. The ten rows below then find their variables changed and send the
// saved values again (not for a saved value that is the row's entry 0: Low on PC, but "Lowest", value 4, on a Steam Deck, which so stays
// at Low; nor for one that is not in the row's list or not saved at all). In a loaded game the cloth quality's command also makes the player's cloth anew, once for Low and once for the way
// back. When the player changes one quality row, another function (exe+0x48ED970) looks for the entry again and finds number 4: the
// game itself uses 4 for Custom there.
// (The row's widget shows entry number modulo 5, read in its script: with 5 it would say "Low" until that function runs.)
//
// The key: that one call goes to our function, which hands on the last entry's number instead of the table's when all of this holds:
// a row of the kind that sends a list of commands (+560h = 4), the value asked for is the table's number for Custom (+5F8h), that
// number is not below the number of entries (+608h), and the last entry (30h each at +600h) has no commands. Then the game's
// ApplyNewValue runs, always. A table that is right, or a mod's own with other entries, is left alone.
// Not covered (read): the search passes over every saved value that no preset has, on any platform: "Lowest" (4) on a Steam Deck, on PC a
// value that is not in the row's list; a setting missing in the options is not looked at either. One or more like that and all the others
// equal: the row takes the others' preset and sends its ten commands (none if that is Low, the row's own number). All ten like that: the
// search gives -1, also entry 0.
// A row that has the focus (+46Bh) is left alone too: there ApplyNewValue tells the other rows about a new number, but not about the
// table's number for Custom. A row being made never has the focus.
//
// SettingsPagesSpread puts a jump over the first five bytes of ApplyNewValue. Both orders of installing work: the check here never looks
// at those five bytes, and SettingsPagesSpread asks QualityCustomBehind what is behind our call.
// [Fixes] QualityCustomFix: 0 off, 1 on; installed at start-up, then live.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// SetSettingRow, from the answer of its search on: test al,al; je; movss xmm1,[rsp+30h]; mov r9b,1; xor r8d,r8d;
// movss [rbx+634h],xmm1; mov rcx,rbx; call ApplyNewValue; mov rcx,rbx; call. One match.
constexpr char kSite[] =
    "84 C0 74 ?? F3 0F 10 4C 24 30 41 B1 01 45 33 C0 F3 0F 11 8B 34 06 00 00 48 8B CB E8 ?? ?? ?? ?? 48 8B CB E8";
constexpr size_t kSiteCall = 27;
// ApplyNewValue from its sixth byte on, up to the loop over the entry's commands: the kinds (+560h, 4 = this one), the current number
// (+5F0h), the table's number for Custom (+5F8h), the focus (+46Bh), the number of entries (+608h), entry * 30h + [+600h], or entry 0
// when the number is out of range, and the entry's commands (+18h, their number at +20h). It proves every offset used below.
constexpr size_t kApplyFrom = 5;
constexpr char kApplyRest[] =
    "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 50 48 8B D9 0F 29 74 24 40 0F B6 89 60 05 00 00 41 0F B6 F1 0F 28 F1 85 C9 "
    "0F 84 ?? ?? ?? ?? 83 E9 01 0F 84 ?? ?? ?? ?? 83 E9 01 0F 84 ?? ?? ?? ?? 83 E9 01 0F 84 ?? ?? ?? ?? 83 F9 01 0F 85 ?? ?? ?? ?? "
    "8B 83 F0 05 00 00 F3 0F 58 CE F3 0F 5C 0D ?? ?? ?? ?? F3 0F 2D E9 D1 FD 3B E8 0F 84 ?? ?? ?? ?? 45 84 C0 74 0F "
    "66 0F 6E C8 48 8B CB 0F 5B C9 E8 ?? ?? ?? ?? 89 AB F0 05 00 00 3B AB F8 05 00 00 74 21 80 BB 6B 04 00 00 00 74 18 "
    "E8 ?? ?? ?? ?? 48 85 C0 74 0E 48 8D 88 48 01 00 00 8B D5 E8 ?? ?? ?? ?? 48 63 83 F0 05 00 00 85 C0 78 19 "
    "3B 83 08 06 00 00 7D 11 48 8D 0C 40 48 C1 E1 04 48 03 8B 00 06 00 00 EB 07 48 8B 8B 00 06 00 00 "
    "48 8B 79 18 48 63 71 20 48 C1 E6 04 48 03 F7 48 3B FE 74 57";

constexpr size_t kRowKind = 0x560, kRowFocused = 0x46B, kRowCustom = 0x5F8, kRowEntries = 0x600, kRowCount = 0x608;
constexpr size_t kEntrySize = 0x30, kEntryCommands = 0x20;
constexpr uint8_t kKindCommands = 4;
constexpr int32_t kMaxEntries = 64;

using ApplyFn = void (*)(void* row, float value, bool notify, bool init);
ApplyFn g_apply = nullptr;     // the game's ApplyNewValue, by its entry: SettingsPagesSpread's jump there stays in the chain
uint8_t* g_call = nullptr;     // SetSettingRow's call
uint8_t* g_stub = nullptr;     // where it goes now
uint8_t g_was[5] = {};
std::atomic<bool> g_on{false};
std::atomic<bool> g_said{false};

struct RowState {
    uint8_t kind = 0, focused = 0;
    int32_t custom = 0, count = 0, lastCommands = -1;
};
bool ReadRow(const uint8_t* row, RowState* s)
{
    __try {
        s->kind = row[kRowKind];
        if (s->kind != kKindCommands) return true;
        s->focused = row[kRowFocused];
        memcpy(&s->custom, row + kRowCustom, 4);
        memcpy(&s->count, row + kRowCount, 4);
        if (s->count <= 0 || s->count > kMaxEntries) return true;
        const uint8_t* entries = nullptr;
        memcpy(&entries, row + kRowEntries, 8);
        memcpy(&s->lastCommands, entries + static_cast<size_t>(s->count - 1) * kEntrySize + kEntryCommands, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}


void ApplyHook(void* row, float value, bool notify, bool init)
{
    float give = value;
    if (g_on.load(std::memory_order_relaxed)) {
        give = QualityCustomValue(row, value);
        if (give != value && !g_said.exchange(true, std::memory_order_relaxed))
            Log("[qualitycustom] the \"Quality Level\" row asked for entry %d, its entries are 0 to %d: \"Custom\" (%d) taken, the quality settings not set to Low and back",
                static_cast<int>(value), static_cast<int>(give), static_cast<int>(give));
    }
    g_apply(row, give, notify, init);
}

bool Stock(const char* why)
{
    Log("[qualitycustom] QualityCustomFix: %s: not installed, the game's own way", why);
    return false;
}
}  // namespace

// the number ApplyNewValue gets for a row being made: `value`, or the last entry's when the table's number for Custom is past the end
float QualityCustomValue(const void* row, float value)
{
    RowState s;
    if (!ReadRow(static_cast<const uint8_t*>(row), &s)) return value;
    if (s.kind != kKindCommands || s.focused || s.count <= 0 || s.custom < s.count || s.lastCommands != 0) return value;
    return value == static_cast<float>(s.custom) ? static_cast<float>(s.count - 1) : value;
}

const char* QualityCustomDiscover(const GameModule& game, uint8_t** call, uint8_t** apply)
{
    const auto sites = FindAll(game.text, ParsePattern(kSite));
    if (sites.size() != 1) return "SetSettingRow's call not found once by its pattern";
    uint8_t* const at = sites[0] + kSiteCall;
    uint8_t* const target = RipTarget(at, 1, 5);
    // (not its first five bytes: another key of ours may have put its jump there)
    if (!game.text.Contains(target) || !MatchesAt(target + kApplyFrom, ParsePattern(kApplyRest))) return "SetSettingRow's call does not lead to ApplyNewValue as known";
    *call = at, *apply = target;
    return nullptr;
}

uint8_t* QualityCustomBehind(const uint8_t* target)
{
    return g_stub && target == g_stub ? reinterpret_cast<uint8_t*>(g_apply) : nullptr;
}

bool InstallQualityCustomFix(bool beforeGameCode)
{
    if (g_stub) return true;
    if (!beforeGameCode) return Stock("can only be installed when the game starts");
    const GameModule& game = Game();
    uint8_t *call = nullptr, *apply = nullptr;
    if (const char* const why = QualityCustomDiscover(game, &call, &apply)) return Stock(why);
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return Stock("no memory near the game's code");
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; dq hook
    void* const hook = reinterpret_cast<void*>(&ApplyHook);
    memcpy(stub, jmp, sizeof jmp);
    memcpy(stub + sizeof jmp, &hook, sizeof hook);
    const int64_t rel = stub - (call + 5);
    DWORD old;
    if (rel != static_cast<int32_t>(rel) || !VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Stock("its jump could not be placed");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    uint8_t code[5] = {0xE8};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(code + 1, &rel32, 4);
    memcpy(g_was, call, 5);
    g_apply = reinterpret_cast<ApplyFn>(apply);
    if (!WriteCode(call, code)) {
        g_apply = nullptr;
        FreeOwnCode(stub);
        return Stock("the call could not be written");
    }
    g_call = call;
    g_stub = stub;
    Log("[qualitycustom] QualityCustomFix installed: SetSettingRow's call exe+0x%llX of ApplyNewValue exe+0x%llX", static_cast<unsigned long long>(call - game.base),
        static_cast<unsigned long long>(apply - game.base));
    return true;
}

void SetQualityCustomFix(bool on) { g_on.store(on && g_stub != nullptr, std::memory_order_relaxed); }


void QualityCustomTestReset()
{
    if (g_call) WriteCode(g_call, g_was);
    g_call = nullptr;
    if (g_stub) FreeOwnCode(g_stub);
    g_stub = nullptr;
    g_apply = nullptr;
    g_on = false;
    g_said = false;
}

}  // namespace opf
