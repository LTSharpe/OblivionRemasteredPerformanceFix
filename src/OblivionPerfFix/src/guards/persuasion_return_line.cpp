// PersuasionReturnLineFix: the line a character says when the persuasion screen is left ends by itself, like every
// other line of a conversation. A bug of the game itself (also without this mod). Issue #94.
// Found and fixed by luisAzcuaga (pull request #95, issue #94); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// When the persuasion screen is left after a round was played, the old engine's dialogue menu lets the character say a
// closing line (exe+0x6760BE0 in build 19115871): it starts the voice, sets the menu's line state to "speaking" (+0xEC
// = 2, timer +0xF0 = 2 s), shows the text and sends Show_Dialogue_Subtitle to the Unreal side, which shows the line
// with a "Skip" prompt in place of the topic list. The same routine exists four times, one per sub-menu the dialogue
// menu comes back from; the other three (exe+0x6760940, +0x6760E70, +0x6761120) also hide the menu's topic tile (+0x78,
// trait 0xFA1 "visible" = 1.0, the old menus' "false"; 2.0 is "true"). The persuasion one does not.
// The dialogue menu's per-frame update (exe+0x675FD10) advances the line state (timer, voice finished, then the next
// line or Hide_Dialogue_Subtitle and the topic list) only while that topic tile is hidden. After a persuasion the tile
// is still visible from before, so the update returns early on every frame: the line never ends, and the Unreal side
// shows it with "Skip" until the player presses Skip. In the 2006 menu the text and the topic list were shown together,
// so nothing was blocked there; in the remaster's menu the line replaces the topic list.
// Measured by luisAzcuaga on build 19115871, one persuasion round with a spawned soldier, then Done: the dialogue view model's
// subtitle ("Are you serious?") still visible 29 s later without the mod and 40 s later with 2.0.1 (also with
// PersuasionSubtitleFix and PersuasionWheelResetFix off); a normal greeting line was gone by itself. With the fix the
// line was visible for about 2 s (three rounds) and the topic list came back.
// My own test did not show the stuck line (one round, the topic list was back after 1.5 s without the fix).
//
// The fix: the persuasion routine's call that sets the line's text goes to a stub that makes the game's call and then
// does what its three siblings do next: SetFloat(menu's topic tile, "visible", 1.0 = false), with the tile offset, the constant
// and the setter read from a sibling. The update then runs as after any other line: the voice ends, the subtitle is
// taken away and the topic list comes back. No topic tile (a menu without it): the game's call alone. With the key at 0
// the stub only makes the game's call. The stub's frame has unwind info, so a crash below it leaves a whole stack.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// The stub's block: code, the slot at +72, the unwind info of its frame [sub rsp .. ret], its RUNTIME_FUNCTION.
constexpr size_t kStubSize = 128, kStubSlot = 72, kStubUnwind = 80, kStubTable = 88, kFrameBegin = 21, kFrameEnd = 66;

// All four routines, from the line state to the text:
//   mov dword [r15+0ECh],2; mov dword [r15+0F0h],40000000h; mov ecx,edi; cmp [rip+..],cl; setne cl; inc ecx;
//   movd xmm2,ecx; cvtdq2ps xmm2,xmm2; mov edx,0FA1h; mov rcx,[r15+58h]; call SetFloat      ; the text tile's "visible"
//   mov r8,[rbx+18h]; mov edx,0FDEh; mov rcx,[r15+58h]; call SetString                      ; the line's text
constexpr char kHead[] =
    "41 C7 87 EC 00 00 00 02 00 00 00 41 C7 87 F0 00 00 00 00 00 00 40 8B CF 38 0D ?? ?? ?? ?? 0F 95 C1 FF C1 66 0F 6E D1 "
    "0F 5B D2 BA A1 0F 00 00 49 8B 4F 58 E8 ?? ?? ?? ?? 4C 8B 43 18 BA DE 0F 00 00 49 8B 4F 58 E8 ?? ?? ?? ??";
constexpr size_t kSetFloatCall = 51, kSetStringCall = 69, kHeadSize = 74;
// The three siblings go on:  movss xmm2,[1.0]; mov edx,0FA1h; mov rcx,[r15+78h]; call SetFloat
constexpr char kSiblingTail[] = "F3 0F 10 15 ?? ?? ?? ?? BA A1 0F 00 00 49 8B 4F ?? E8 ?? ?? ?? ??";
constexpr size_t kSibConst = 0, kSibTile = 16, kSibCall = 17;
// The persuasion routine goes on:  mov rdx,[rbx+18h] (the text again, for the Unreal side's event)
constexpr char kPersuasionTail[] = "48 8B 53 18";

struct Shared {
    uint8_t enabled;
    uint8_t pad[7];
    uint64_t lines;
};
Shared g_shared{};
uint8_t* g_site = nullptr;
uint8_t* g_stub = nullptr;
uint8_t* g_setFloat = nullptr;
uint8_t* g_setString = nullptr;
uint8_t g_tile = 0;
uint64_t g_linesLogged = 0;

bool Fail(const char* why)
{
    Log("[persline] %s: PersuasionReturnLineFix not installed", why);
    return false;
}

void Rel32(uint8_t* at, const uint8_t* next, const uint8_t* target)
{
    const int32_t rel = static_cast<int32_t>(target - next);
    memcpy(at, &rel, 4);
}

}  // namespace

bool PersuasionReturnLineDiscover(const GameModule& game, PersuasionReturnLineSites* out, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    const Pattern sibTail = ParsePattern(kSiblingTail);
    const Pattern persTail = ParsePattern(kPersuasionTail);
    uint8_t* pers = nullptr;
    uint8_t* sibling = nullptr;
    int siblings = 0;
    for (uint8_t* h : FindAll(game.text, ParsePattern(kHead))) {
        if (!game.text.Contains(h + kHeadSize + sibTail.size())) continue;
        if (MatchesAt(h + kHeadSize, sibTail)) {
            ++siblings;
            if (!sibling) sibling = h;
            // every sibling hides the same tile with the same constant through the same setter
            else if (h[kHeadSize + kSibTile] != sibling[kHeadSize + kSibTile] ||
                     RipTarget(h + kHeadSize + kSibConst, 4, 8) != RipTarget(sibling + kHeadSize + kSibConst, 4, 8) ||
                     RipTarget(h + kHeadSize + kSibCall, 1, 5) != RipTarget(sibling + kHeadSize + kSibCall, 1, 5)) {
                *why = "the sibling routines hide different tiles";
                return false;
            }
        } else if (MatchesAt(h + kHeadSize, persTail)) {
            if (pers) { *why = "more than one routine without the topic tile's call"; return false; }
            pers = h;
        } else {
            *why = "a routine that is neither the persuasion one nor a sibling";
            return false;
        }
    }
    if (!pers) { *why = "the persuasion routine was not found"; return false; }
    if (siblings < 2) { *why = "fewer than two sibling routines"; return false; }
    uint8_t* const setFloat = RipTarget(sibling + kHeadSize + kSibCall, 1, 5);
    const uint8_t* const one = RipTarget(sibling + kHeadSize + kSibConst, 4, 8);
    float value = 0;
    if (!game.rdata.Contains(one)) { *why = "the siblings' constant is not in .rdata"; return false; }
    memcpy(&value, one, sizeof value);
    if (value != 1.0f) { *why = "the siblings' constant is not 1.0"; return false; }
    // the same setter shows the text tile in the persuasion routine and in the sibling; one text setter for both
    if (!game.text.Contains(setFloat) || RipTarget(pers + kSetFloatCall, 1, 5) != setFloat ||
        RipTarget(sibling + kSetFloatCall, 1, 5) != setFloat) {
        *why = "the routines use different tile setters";
        return false;
    }
    uint8_t* const setString = RipTarget(pers + kSetStringCall, 1, 5);
    if (!game.text.Contains(setString) || RipTarget(sibling + kSetStringCall, 1, 5) != setString) {
        *why = "the routines use different text setters";
        return false;
    }
    const uint8_t tile = sibling[kHeadSize + kSibTile];
    if (tile >= 0x80 || tile == 0x58) { *why = "the siblings' tile offset is not as known"; return false; }
    out->site = pers + kSetStringCall;
    out->setString = setString;
    out->setFloat = setFloat;
    out->one = one;
    out->tile = tile;
    out->siblings = siblings;
    return true;
}

bool ApplyPersuasionReturnLineFix()
{
    if (g_stub) {
        Log("[persline] already installed");
        return true;
    }
    const GameModule& game = Game();
    PersuasionReturnLineSites s{};
    const char* why = "";
    if (!PersuasionReturnLineDiscover(game, &s, &why)) return Fail(why);
    uint8_t* const stub = AllocNearGame(kStubSize);
    if (!stub) return Fail("no memory near the game's code");
    // rcx = the text tile, edx = 0FDEh, r8 = the text; r15 = the dialogue menu (callee-saved, the routine's own register)
    uint8_t code[80];
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t v : b) code[n++] = v; };
    put({0x48, 0x8B, 0x05, 0, 0, 0, 0});              // mov rax,[rip+shared]
    const size_t sharedAt = n - 4;
    put({0x80, 0x38, 0x00});                          // cmp byte [rax],0
    put({0x0F, 0x84, 0, 0, 0, 0});                    // je SetString (off: the game's call alone)
    const size_t offAt = n - 4;
    put({0xF0, 0x48, 0xFF, 0x40, 0x08});              // lock inc qword [rax+8]
    put({0x48, 0x83, 0xEC, 0x28});                    // sub rsp,28h
    put({0xE8, 0, 0, 0, 0});                          // call SetString
    const size_t callAt = n - 4;
    put({0x49, 0x8B, 0x4F, s.tile});                  // mov rcx,[r15+tile]
    put({0x48, 0x85, 0xC9, 0x74, 0x16});              // test rcx,rcx; je out (no tile: nothing to hide)
    put({0xBA, 0xA1, 0x0F, 0x00, 0x00});              // mov edx,0FA1h
    put({0xF3, 0x0F, 0x10, 0x15, 0, 0, 0, 0});        // movss xmm2,[rip+one]
    const size_t oneAt = n - 4;
    put({0x48, 0x83, 0xC4, 0x28});                    // add rsp,28h
    put({0xE9, 0, 0, 0, 0});                          // jmp SetFloat
    const size_t jmpAt = n - 4;
    put({0x48, 0x83, 0xC4, 0x28, 0xC3});              // out: add rsp,28h; ret
    if (n != kFrameEnd || code[kFrameBegin] != 0x48 || code[kFrameBegin + 2] != 0xEC) {
        FreeOwnCode(stub);
        return Fail("stub layout");
    }
    while (n < kStubSlot) code[n++] = 0xCC;
    const size_t sharedSlot = n;
    const int64_t reach[] = {s.setString - stub, s.setFloat - stub, s.one - stub, stub - s.site};
    for (int64_t r : reach) {
        if (r > 0x7FFF0000ll || r < -0x7FFF0000ll) {
            FreeOwnCode(stub);
            return Fail("stub out of reach");
        }
    }
    Rel32(code + sharedAt, stub + sharedAt + 4, stub + sharedSlot);
    Rel32(code + offAt, stub + offAt + 4, s.setString);
    Rel32(code + callAt, stub + callAt + 4, s.setString);
    Rel32(code + oneAt, stub + oneAt + 4, s.one);
    Rel32(code + jmpAt, stub + jmpAt + 4, s.setFloat);
    memcpy(stub, code, n);
    const Shared* const shared = &g_shared;
    memcpy(stub + sharedSlot, &shared, sizeof shared);
    static constexpr uint8_t kFrame[] = {4, 0x02 | (4 << 4)};  // sub rsp,28h
    PutStubFrame(stub, kStubTable, kStubUnwind, kFrameBegin, kFrameEnd, 4, kFrame);
    DWORD old;
    if (!VirtualProtect(stub, kStubSize, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kStubSize);
    const bool unwind = RegisterStubFrames(stub, kStubTable, 1);
    uint8_t patch[5]{0xE8};
    Rel32(patch + 1, s.site + 5, stub);
    if (!WriteCode(s.site, patch)) {
        if (unwind) UnregisterStubFrames(stub, kStubTable);
        FreeOwnCode(stub);
        return Fail("could not write the routine's call");
    }
    g_site = s.site;
    g_stub = stub;
    g_setFloat = s.setFloat;
    g_setString = s.setString;
    g_tile = s.tile;
    Log("[persline] the dialogue menu's line after a persuasion (call exe+0x%llX) also hides the topic tile (+0x%X, as its %d "
        "sibling routines do), so the line ends by itself: fix installed (stub unwind info %s)",
        static_cast<unsigned long long>(s.site - game.base), static_cast<unsigned>(s.tile), s.siblings,
        unwind ? "registered" : "NOT registered: crash stacks stop there");
    return true;
}

void SetPersuasionReturnLineFixEnabled(bool enabled)
{
    if (!g_stub) return;
    const uint8_t v = enabled ? 1 : 0;
    if (std::atomic_ref<uint8_t>(g_shared.enabled).exchange(v) != v) Log("[persline] PersuasionReturnLineFix %s", enabled ? "on" : "off");
}

void LogPersuasionReturnLineFixStats()
{
    const uint64_t lines = std::atomic_ref<uint64_t>(g_shared.lines).load();
    if (!g_stub || lines == g_linesLogged) return;
    Log("[persline] %llu lines after a persuasion end by themselves (the stock game keeps each until Skip)",
        static_cast<unsigned long long>(lines));
    g_linesLogged = lines;
}

bool PersuasionReturnLineFixInfo(PersuasionReturnLineInfo* out)
{
    if (!g_stub) return false;
    out->site = g_site;
    out->stub = g_stub;
    out->setFloat = g_setFloat;
    out->setString = g_setString;
    out->tile = g_tile;
    out->enabled = std::atomic_ref<uint8_t>(g_shared.enabled).load() != 0;
    out->lines = std::atomic_ref<uint64_t>(g_shared.lines).load();
    return true;
}

}  // namespace opf
