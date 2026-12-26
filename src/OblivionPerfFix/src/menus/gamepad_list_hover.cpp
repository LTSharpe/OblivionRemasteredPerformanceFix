// GamepadListHoverFix: with a gamepad, a list of the menus no longer moves its selection to the row that happens to lie
// under the hidden mouse cursor. A bug of the game itself (also without this mod). Seen in the Alchemy menu's ingredient
// Filters: stick up to the header button, and a second row (the fifth) is lit as well; Down then goes to that row.
// Found and fixed by luisAzcuaga (pull request #109, issue #108); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// The menus' lists are VNavigableListView widgets. Such a list follows the mouse: when one of its rows becomes hovered,
// the list's handler (build 19115871, exe+0x45AF030) notes the row and, if the list's "navigate on hover" setting is
// on, moves the list's current row to it, as if the player had gone there:
//     void OnRowHovered(row, hovered) {
//         if (hovered && row != hoveredRow) {
//             hoveredRow = row;
//             if (navigateOnHover) NavigateToIndex(IndexOf(row));
//             broadcast "row hovered";
//         }
//     }
// With a gamepad the engine hides the mouse cursor and keeps it on the centre of the widget that has the focus. As long
// as the focus is on a row, the cursor is on that row and the handler changes nothing. But when the focus goes to the
// list as a whole (the Filters panel does that for its header button), the cursor lands on the list's centre, the row
// there becomes hovered, and the list moves its current row to it: two lit entries, and the next Down starts from a row
// the player never went to.
//
// The fix: the move is left out while the gamepad is the input method in use. That is asked the way the game's own
// buttons ask it (the widget's input subsystem, then its current input type; 1 = gamepad). The hovered row is still
// noted for the event and the "row hovered" event still sent; then the note is taken back (the handler compares a newly
// hovered row with it), so a mouse that points at that same row later lights it at once instead of only after another
// row. With mouse and keyboard the handler runs as before.
// The `cmp navigateOnHover,0` becomes a call to a small stub that makes the comparison and, when it would navigate,
// asks for the input type; it returns with the zero flag the game's next instruction (`je`, skip the move) reads. The
// stub's frame has unwind info, so a crash in the game's two getters leaves a whole stack.
#include "common.h"

#include <cstring>

namespace opf {
namespace {

// The list's hover handler (this = rcx, row = rdx, hovered = r8b):
//   45 84 C0                test r8b,r8b
//   74 xx                   je  out
//   48 89 5C 24 08          mov [rsp+8],rbx
//   57                      push rdi
//   48 83 EC 20             sub rsp,20h
//   48 8B FA                mov rdi,rdx                ; the row
//   48 8B D9                mov rbx,rcx                ; the list
//   48 39 91 28 05 00 00    cmp [rcx+528h],rdx         ; the hovered row
//   74 xx                   je  done
//   48 89 91 28 05 00 00    mov [rcx+528h],rdx
//   80 B9 FD 04 00 00 00    cmp byte ptr [rcx+4FDh],0  ; navigate on hover?   <- becomes `call stub` + a 2-byte nop
//   74 16                   je  +16h                   ; no: only the event
//   48 8B 89 00 05 00 00    mov rcx,[rcx+500h]         ; the engine's list view
//   E8 xx xx xx xx          call IndexOf
//   8B D0                   mov edx,eax
//   48 8B CB                mov rcx,rbx
//   E8 xx xx xx xx          call NavigateToIndex
constexpr char kSite[] =
    "45 84 C0 74 ?? 48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 48 39 91 ?? ?? 00 00 74 ?? 48 89 91 ?? ?? 00 00 "
    "80 B9 ?? ?? 00 00 00 74 16 48 8B 89 ?? ?? 00 00 E8 ?? ?? ?? ?? 8B D0 48 8B CB E8 ?? ?? ?? ??";
constexpr size_t kHoveredCmpDisp = 24, kHoveredMovDisp = 33, kCmp = 37, kFlagDisp = 39, kListDisp = 49, kCmpSize = 7;

// How a button of the game asks whether the gamepad is in use (in its set-up, exe+0x45B6EB6):
//   48 8B CB                mov rcx,rbx                ; the widget
//   E8 xx xx xx xx          call InputSubsystemOf      ; the widget's player's input subsystem, or null
//   48 85 C0                test rax,rax
//   74 xx                   je  out
//   48 8B C8                mov rcx,rax
//   E8 xx xx xx xx          call CurrentInputType
//   3C 01                   cmp al,1                   ; gamepad
//   48 8B CB                mov rcx,rbx
//   0F 94 C2                sete dl
//   88 93 xx xx 00 00       mov [rbx+d32],dl           ; the button's "controller active"
constexpr char kAsk[] = "48 8B CB E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B C8 E8 ?? ?? ?? ?? 3C 01 48 8B CB 0F 94 C2 88 93 ?? ?? 00 00";
constexpr size_t kAskSubCall = 3, kAskTypeCall = 16;
// InputSubsystemOf: the widget's virtual "owning local player", then the subsystem of that player (a tail jump).
constexpr char kSubHead[] = "48 83 EC 28 48 8B 01 FF 90 ?? ?? 00 00 48 8B C8 48 83 C4 28 E9";
// CurrentInputType: one byte of the subsystem.
constexpr char kTypeHead[] = "0F B6 81 ?? ?? 00 00 C3";

struct Shared {  // read and written by the stub
    volatile uint8_t on = 0;
    uint8_t pad[7] = {};
    volatile uint64_t skipped = 0;  // hover moves left out (game thread)
};
Shared g_shared;
static_assert(offsetof(Shared, skipped) == 8, "the stub counts at +8");

// The stub, 128 bytes of code and slots. In: rcx = rbx = the list, rdx = rdi = the row (the handler has just copied
// both). Out: the zero flag set = no move; rcx and rdx as they came in (the game's next instructions use them).
constexpr uint8_t kStub[128] = {
    0x80, 0xB9, 0, 0, 0, 0, 0x00,                    // 00  cmp byte ptr [rcx+d32],0   (the game's comparison; d32 from the site)
    0x74, 0x4A,                                      // 07  je  53 (off for this list: ret, zero flag set)
    0x48, 0x8B, 0x05, 0x58, 0x00, 0x00, 0x00,        // 09  mov rax,[rip+58h]          (slot 68: &g_shared)
    0x80, 0x38, 0x00,                                // 10  cmp byte ptr [rax],0       (fix on?)
    0x74, 0x49,                                      // 13  je  5E (off: move as the game does)
    0x48, 0x83, 0xEC, 0x28,                          // 15  sub rsp,28h
    0xFF, 0x15, 0x51, 0x00, 0x00, 0x00,              // 19  call [rip+51h]             (slot 70: InputSubsystemOf, rcx = the list)
    0x48, 0x85, 0xC0,                                // 1F  test rax,rax
    0x74, 0x30,                                      // 22  je  54 (none: move)
    0x48, 0x8B, 0xC8,                                // 24  mov rcx,rax
    0xFF, 0x15, 0x4B, 0x00, 0x00, 0x00,              // 27  call [rip+4Bh]             (slot 78: CurrentInputType)
    0x3C, 0x01,                                      // 2D  cmp al,1                   (gamepad?)
    0x75, 0x23,                                      // 2F  jne 54 (no: move)
    0x48, 0x83, 0xC4, 0x28,                          // 31  add rsp,28h
    0x48, 0x8B, 0xCB,                                // 35  mov rcx,rbx
    0x48, 0x8B, 0xD7,                                // 38  mov rdx,rdi
    0x48, 0xC7, 0x83, 0, 0, 0, 0, 0, 0, 0, 0,        // 3B  mov qword ptr [rbx+d32],0  (the noted hovered row forgotten)
    0x48, 0x8B, 0x05, 0x1B, 0x00, 0x00, 0x00,        // 46  mov rax,[rip+1Bh]          (slot 68)
    0x48, 0xFF, 0x40, 0x08,                          // 4D  inc qword ptr [rax+8]      (skipped)
    0x31, 0xC0,                                      // 51  xor eax,eax                (zero flag set: no move)
    0xC3,                                            // 53  ret
    0x48, 0x83, 0xC4, 0x28,                          // 54  add rsp,28h
    0x48, 0x8B, 0xCB,                                // 58  mov rcx,rbx
    0x48, 0x8B, 0xD7,                                // 5B  mov rdx,rdi
    0x48, 0x85, 0xE4,                                // 5E  test rsp,rsp               (zero flag clear: move)
    0xC3,                                            // 61  ret
    0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0, 0, 0, 0, 0, 0, 0, 0,                          // 68  slot: &g_shared
    0, 0, 0, 0, 0, 0, 0, 0,                          // 70  slot: InputSubsystemOf
    0, 0, 0, 0, 0, 0, 0, 0,                          // 78  slot: CurrentInputType
};
constexpr size_t kStubCmpDisp = 2, kStubForgetDisp = 0x3E, kStubSlotShared = 0x68, kStubSlotSub = 0x70, kStubSlotType = 0x78;
// Behind it: the unwind info of the code that runs with the frame, [15, 35) and [54, 58) (everything else is a leaf), and
// the two RUNTIME_FUNCTIONs.
constexpr size_t kUnwind1 = 0x80, kUnwind2 = 0x88, kTableAt = 0x90, kBlock = 0xC0;

struct State {
    uint8_t* site = nullptr;  // the comparison
    uint8_t* stub = nullptr;
    uint8_t* subsystemOf = nullptr;
    uint8_t* inputType = nullptr;
    uint32_t flagOff = 0, hoveredOff = 0;
};
State s;
uint64_t g_skippedLogged = 0;

bool Fail(const char* why)
{
    Log("[padhover] %s: GamepadListHoverFix not installed", why);
    return false;
}

}  // namespace

bool GamepadListHoverDiscover(const GameModule& game, GamepadListHoverSites* out, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    const std::vector<uint8_t*> hits = FindAll(game.text, ParsePattern(kSite));
    if (hits.size() != 1) {
        *why = hits.empty() ? "the lists' hover handler was not found" : "more than one hover handler matches";
        return false;
    }
    uint32_t hovered1 = 0, hovered2 = 0, flag = 0, list = 0;
    memcpy(&hovered1, hits[0] + kHoveredCmpDisp, 4);
    memcpy(&hovered2, hits[0] + kHoveredMovDisp, 4);
    memcpy(&flag, hits[0] + kFlagDisp, 4);
    memcpy(&list, hits[0] + kListDisp, 4);
    if (hovered1 != hovered2 || flag >= list || list >= hovered1 || hovered1 - flag > 0x100 || (list & 7) || (hovered1 & 7)) {
        *why = "the list's fields are not laid out as known";
        return false;
    }
    const std::vector<uint8_t*> ask = FindAll(game.text, ParsePattern(kAsk));
    if (ask.size() != 1) {
        *why = ask.empty() ? "the buttons' gamepad question was not found" : "more than one gamepad question matches";
        return false;
    }
    uint8_t* const subsystemOf = RipTarget(ask[0] + kAskSubCall, 1, 5);
    uint8_t* const inputType = RipTarget(ask[0] + kAskTypeCall, 1, 5);
    const auto inText = [&](const uint8_t* p, size_t n) { return p >= game.text.begin && p + n <= game.text.end; };
    if (!inText(subsystemOf, 32) || !inText(inputType, 16) || !MatchesAt(subsystemOf, ParsePattern(kSubHead)) ||
        !MatchesAt(inputType, ParsePattern(kTypeHead))) {
        *why = "the input subsystem getters do not look as known";
        return false;
    }
    out->cmp = hits[0] + kCmp;
    out->subsystemOf = subsystemOf;
    out->inputType = inputType;
    out->flagOff = flag;
    out->listOff = list;
    out->hoveredOff = hovered1;
    return true;
}

bool ApplyGamepadListHoverFix()
{
    if (s.stub) {
        Log("[padhover] already installed");
        return true;
    }
    const GameModule& game = Game();
    GamepadListHoverSites sites{};
    const char* why = "";
    if (!GamepadListHoverDiscover(game, &sites, &why)) return Fail(why);
    uint8_t* const stub = AllocNearGame(kBlock);
    if (!stub) return Fail("no memory near the game's code");
    memcpy(stub, kStub, sizeof kStub);
    memcpy(stub + kStubCmpDisp, &sites.flagOff, 4);
    memcpy(stub + kStubForgetDisp, &sites.hoveredOff, 4);
    void* const shared = &g_shared;
    memcpy(stub + kStubSlotShared, &shared, sizeof shared);
    memcpy(stub + kStubSlotSub, &sites.subsystemOf, sizeof(void*));
    memcpy(stub + kStubSlotType, &sites.inputType, sizeof(void*));
    static constexpr uint8_t kFrame1[] = {4, 0x02 | (4 << 4)}, kFrame2[] = {0, 0x02 | (4 << 4)};  // sub rsp,28h
    PutStubFrame(stub, kTableAt, kUnwind1, 0x15, 0x35, 4, kFrame1);
    PutStubFrame(stub, kTableAt + sizeof(RUNTIME_FUNCTION), kUnwind2, 0x54, 0x58, 0, kFrame2);
    DWORD old;
    if (!VirtualProtect(stub, kBlock, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kBlock);
    const int64_t rel = stub - (sites.cmp + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    uint8_t patch[kCmpSize] = {0xE8, 0, 0, 0, 0, 0x66, 0x90};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    const bool unwind = RegisterStubFrames(stub, kTableAt, 2);
    if (!WriteCode(sites.cmp, patch)) {
        if (unwind) UnregisterStubFrames(stub, kTableAt);
        FreeOwnCode(stub);
        return Fail("could not write the call");
    }
    s.site = sites.cmp;
    s.stub = stub;
    s.subsystemOf = sites.subsystemOf;
    s.inputType = sites.inputType;
    s.flagOff = sites.flagOff;
    s.hoveredOff = sites.hoveredOff;
    Log("[padhover] the lists' hover handler at exe+0x%llX (navigate on hover +0x%X) asks for the input method in use "
        "(exe+0x%llX, exe+0x%llX) and leaves its move to the hovered row out with a gamepad: fix installed (stub unwind info %s)",
        static_cast<unsigned long long>(sites.cmp - game.base), sites.flagOff,
        static_cast<unsigned long long>(sites.subsystemOf - game.base), static_cast<unsigned long long>(sites.inputType - game.base),
        unwind ? "registered" : "NOT registered: crash stacks stop there");
    return true;
}

void SetGamepadListHoverFixEnabled(bool enabled)
{
    if (!s.stub) return;
    const uint8_t v = enabled ? 1 : 0;
    if (g_shared.on != v) {
        g_shared.on = v;
        Log("[padhover] GamepadListHoverFix %s", enabled ? "on" : "off (the game's move on hover, also with a gamepad)");
    }
}

void LogGamepadListHoverFixStats()
{
    if (!s.stub) return;
    const uint64_t skipped = g_shared.skipped;
    if (skipped == g_skippedLogged) return;
    Log("[padhover] %llu moves to the row under the hidden cursor left out with a gamepad (%llu since the last line)",
        static_cast<unsigned long long>(skipped), static_cast<unsigned long long>(skipped - g_skippedLogged));
    g_skippedLogged = skipped;
}

// Self-test only: other functions in the stub's two getter slots (nullptr = the game's again).
bool GamepadListHoverSetGettersForTest(void* subsystemOf, void* inputType)
{
    if (!s.stub) return false;
    void* const sub = subsystemOf ? subsystemOf : s.subsystemOf;
    void* const type = inputType ? inputType : s.inputType;
    DWORD old, back;
    if (!VirtualProtect(s.stub, sizeof kStub, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(s.stub + kStubSlotSub, &sub, sizeof sub);
    memcpy(s.stub + kStubSlotType, &type, sizeof type);
    const bool ok = VirtualProtect(s.stub, sizeof kStub, PAGE_EXECUTE_READ, &back) != 0;
    FlushInstructionCache(GetCurrentProcess(), s.stub, sizeof kStub);
    return ok;
}

bool GamepadListHoverFixInfo(GamepadListHoverInfo* out)
{
    if (!s.stub) return false;
    out->site = s.site;
    out->stub = s.stub;
    out->shared = &g_shared;
    out->subsystemOf = s.subsystemOf;
    out->inputType = s.inputType;
    out->flagOff = s.flagOff;
    out->enabled = g_shared.on != 0;
    out->skipped = g_shared.skipped;
    return true;
}

}  // namespace opf
