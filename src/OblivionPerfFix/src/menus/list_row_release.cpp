// ListRowStaleHighlightFix: a list row that is put away while it is the list's selected row is told that it is no longer
// selected. A bug of Unreal Engine's list widgets (SObjectTableRow::ResetObjectRow, Epic's code; the same in 5.3 to 5.7)
// that shows in the game's menus, also without this mod. Seen in the Alchemy
// menu's ingredient Filters with a gamepad: close the panel on a row further down, open it again, and besides the first
// row other rows are lit; each stays lit until the selection has passed over it.
// Found and fixed by luisAzcuaga (pull request #113, issue #112); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// A list view keeps one Slate row per visible item, and each row holds the entry widget that draws the item. The row
// remembers whether its entry currently "shows as selected" (one byte) and tells the entry only when that changes:
//     void DetectSelectionChange() {                       // build 19115871, exe+0x2B93DEB
//         bool selected = list->IsItemSelected(item);
//         if (selected != shownSelected) { shownSelected = selected; OnItemSelectionChanged(selected); }
//     }
// OnItemSelectionChanged passes it on to the entry widget ("selection changed" of the list-entry interface, in the
// game's entries a blueprint event that shows or hides the highlight).
// When the list is emptied or rebuilt, its rows are reset and their entry widgets go back to a pool for reuse:
//     void ResetRow() { shownSelected = false; EntryReleased(entry); }       // exe+0x2BB3950
// The reset clears the byte without telling the entry. The entry keeps its highlight, goes to the pool lit, and comes
// back lit for whichever item it is handed next. Nothing ever sends it "not selected", because for its new row the byte
// starts at false; only a selection that arrives and leaves again clears it.
//
// The fix: where the reset clears the byte, a row whose byte was set first sends its entry the engine's own "selection
// changed: no" (the function OnItemSelectionChanged calls, exe+0x2B57EC0), exactly what the entry would have got had the
// selection left before the reset. A row that was not shown as selected is reset as before. The `mov byte ptr
// [row+shown],0` (7 bytes) becomes a call to a small stub + a 2-byte nop.
// How often: whenever a list view resets its rows, not only when a list is opened again. The inventory rebuilds its
// entries at every refresh (an item equipped, dropped or taken), so its selected row is told "not selected" there and
// "selected" again at its next check.
// CommonUI's own row type has a second reset of the same shape (exe+0x39A0760), which also deselects an entry that is one
// of its buttons. The game's menu lists were never seen to run it, so it is left as it is.
#include "common.h"

#include <cstring>

namespace opf {
namespace {

// The row's reset (this = rcx):
//   C6 81 E5 02 00 00 00    mov byte ptr [rcx+2E5h],0  <- becomes `call stub` + a 2-byte nop
//   48 8B 89 98 02 00 00    mov rcx,[rcx+298h]
//   48 85 C9                test rcx,rcx
//   0F 85 xx xx xx xx       jne EntryReleased
//   C3                      ret
constexpr char kResetBase[] = "C6 81 ?? ?? 00 00 00 48 8B 89 ?? ?? 00 00 48 85 C9 0F 85 ?? ?? ?? ?? C3";
constexpr size_t kBaseShownDisp = 2, kBaseWidgetDisp = 10, kBaseReleaseJump = 17;
constexpr size_t kClearSize = 7;
// The row's change detection (where the byte is compared and set):
//   0F B6 8F E5 02 00 00    movzx ecx,byte ptr [rdi+2E5h]
//   3A C8                   cmp cl,al                  ; al = the item is selected
//   74 xx                   je  same
//   48 8B 07                mov rax,[rdi]
//   84 C9                   test cl,cl
//   48 8B CF                mov rcx,rdi
//   0F 94 C2                sete dl                    ; the new value
//   88 97 E5 02 00 00       mov [rdi+2E5h],dl
//   FF 90 xx xx 00 00       call [rax+d32]             ; OnItemSelectionChanged(new)
constexpr char kDetect[] = "0F B6 8F ?? ?? 00 00 3A C8 74 ?? 48 8B 07 84 C9 48 8B CF 0F 94 C2 88 97 ?? ?? 00 00 FF 90 ?? ?? 00 00";
constexpr size_t kDetectReadDisp = 3, kDetectWriteDisp = 24;
// OnItemSelectionChanged(selected) of CommonUI's row type; read only, for the notifier's address:
//   48 89 5C 24 08          mov [rsp+8],rbx
//   57                      push rdi
//   48 83 EC 20             sub rsp,20h
//   48 8D 99 98 02 00 00    lea rbx,[rcx+298h]
//   0F B6 FA                movzx edi,dl
//   48 8B 0B                mov rcx,[rbx]
//   48 85 C9                test rcx,rcx
//   74 05                   je  +5
//   E8 xx xx xx xx          call NotifySelection       ; (entry widget, selected)
//   48 83 3B 00             cmp qword ptr [rbx],0
constexpr char kChanged[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8D 99 ?? ?? 00 00 0F B6 FA 48 8B 0B 48 85 C9 74 05 E8 ?? ?? ?? ?? 48 83 3B 00 74 ??";
constexpr size_t kChangedWidgetDisp = 13, kChangedNotifyCall = 28;
// NotifySelection(widget = rcx, selected = dl): the widget's native list-entry interface if it has one (a tail jump to
// its slot +18h), else the blueprint event. EntryReleased starts the same way with the same interface class.
constexpr char kNotifyHead[] =
    "48 89 5C 24 18 56 48 83 EC 20 0F B6 F2 48 8B D9 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 8B D0 48 8B CB E8 ?? ?? ?? ?? "
    "48 85 C0 74 ?? 4C 8B 00 40 0F B6 D6 48 8B C8 48 8B 5C 24 40 48 83 C4 20 5E 49 FF 60 18";
constexpr size_t kNotifyClassCall = 21;
constexpr char kReleaseHead[] = "40 53 48 83 EC 20 48 8B D9 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 8B D0 48 8B CB E8 ?? ?? ?? ??";
constexpr size_t kReleaseClassCall = 14;

struct Shared {  // read and written by the stubs
    volatile uint8_t on = 0;
    uint8_t pad[7] = {};
    volatile uint64_t told = 0;  // "not selected" sent at a reset (game thread)
};
Shared g_shared;
static_assert(offsetof(Shared, told) == 8, "the stub counts at +8");

// The stub, 96 bytes of code and slots. In: rcx = the row. Out: the row's byte cleared, rcx as it came in; rax and rdx are
// free (the reset's first instruction, a function without further arguments). The call comes from a function's first
// instruction, so the stack is 16-aligned here and a plain frame keeps it so.
constexpr uint8_t kStub[96] = {
    0x80, 0xB9, 0, 0, 0, 0, 0x00,                    // 00  cmp byte ptr [rcx+shown],0
    0x74, 0x40,                                      // 07  je  49 (not shown as selected: nothing to clear, nothing to tell)
    0xC6, 0x81, 0, 0, 0, 0, 0x00,                    // 09  mov byte ptr [rcx+shown],0   (the game's instruction)
    0x48, 0x8B, 0x05, 0x39, 0x00, 0x00, 0x00,        // 10  mov rax,[rip+39h]            (slot 50: &g_shared)
    0x80, 0x38, 0x00,                                // 17  cmp byte ptr [rax],0         (fix on?)
    0x74, 0x2D,                                      // 1A  je  49
    0x48, 0x8B, 0x91, 0, 0, 0, 0,                    // 1C  mov rdx,[rcx+widget]
    0x48, 0x85, 0xD2,                                // 23  test rdx,rdx
    0x74, 0x21,                                      // 26  je  49 (no entry widget)
    0x48, 0xFF, 0x40, 0x08,                          // 28  inc qword ptr [rax+8]        (told)
    0x48, 0x83, 0xEC, 0x30,                          // 2C  sub rsp,30h
    0x48, 0x89, 0x4C, 0x24, 0x20,                    // 30  mov [rsp+20h],rcx
    0x48, 0x8B, 0xCA,                                // 35  mov rcx,rdx                  (the entry widget)
    0x33, 0xD2,                                      // 38  xor edx,edx                  (selected = false)
    0xFF, 0x15, 0x18, 0x00, 0x00, 0x00,              // 3A  call [rip+18h]               (slot 58: NotifySelection)
    0x48, 0x8B, 0x4C, 0x24, 0x20,                    // 40  mov rcx,[rsp+20h]
    0x48, 0x83, 0xC4, 0x30,                          // 45  add rsp,30h
    0xC3,                                            // 49  ret
    0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0, 0, 0, 0, 0, 0, 0, 0,                          // 50  slot: &g_shared
    0, 0, 0, 0, 0, 0, 0, 0,                          // 58  slot: NotifySelection
};
constexpr size_t kStubShownDisp1 = 2, kStubShownDisp2 = 0x0B, kStubWidgetDisp = 0x1F, kStubSlotShared = 0x50, kStubSlotNotify = 0x58;
// Behind it: the unwind info of [2C, 4A), the code with the frame (the notifier can run a menu's script, and a crash there
// must leave a whole stack), and its RUNTIME_FUNCTION.
constexpr size_t kUnwindAt = 0x60, kTableAt = 0x68, kBlock = 0x80;

struct State {
    uint8_t* site = nullptr;  // the reset's clear
    uint8_t* stub = nullptr;
    uint8_t* notify = nullptr;
    uint32_t shownOff = 0, widgetOff = 0;
};
State s;
uint64_t g_toldLogged = 0;

bool Fail(const char* why)
{
    Log("[rowsel] %s: ListRowStaleHighlightFix not installed", why);
    return false;
}

}  // namespace

bool ListRowReleaseDiscover(const GameModule& game, ListRowReleaseSites* out, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    const std::vector<uint8_t*> reset = FindAll(game.text, ParsePattern(kResetBase));
    if (reset.size() != 1) {
        *why = reset.empty() ? "the list rows' reset was not found" : "more than one list row reset matches";
        return false;
    }
    uint32_t shown = 0, widget = 0;
    memcpy(&shown, reset[0] + kBaseShownDisp, 4);
    memcpy(&widget, reset[0] + kBaseWidgetDisp, 4);
    if ((widget & 7) || shown <= widget || shown - widget > 0x100) {
        *why = "the row's fields are not laid out as known";
        return false;
    }
    const std::vector<uint8_t*> detect = FindAll(game.text, ParsePattern(kDetect));
    if (detect.empty()) {
        *why = "the rows' selection change detection was not found";
        return false;
    }
    for (const uint8_t* d : detect) {
        uint32_t rd = 0, wr = 0;
        memcpy(&rd, d + kDetectReadDisp, 4);
        memcpy(&wr, d + kDetectWriteDisp, 4);
        if (rd != shown || wr != shown) {
            *why = "the byte the reset clears is not the rows' shown-as-selected byte";
            return false;
        }
    }
    const std::vector<uint8_t*> changed = FindAll(game.text, ParsePattern(kChanged));
    if (changed.size() != 1) {
        *why = changed.empty() ? "the row's selection-changed function was not found" : "more than one selection-changed function matches";
        return false;
    }
    uint32_t widget2 = 0;
    memcpy(&widget2, changed[0] + kChangedWidgetDisp, 4);
    uint8_t* const release = RipTarget(reset[0] + kBaseReleaseJump, 2, 6);
    uint8_t* const notify = RipTarget(changed[0] + kChangedNotifyCall, 1, 5);
    const auto inText = [&](const uint8_t* p, size_t n) { return p >= game.text.begin && p + n <= game.text.end; };
    if (widget2 != widget || !inText(notify, 0x60) || !inText(release, 0x30) || !MatchesAt(notify, ParsePattern(kNotifyHead)) ||
        !MatchesAt(release, ParsePattern(kReleaseHead)) ||
        RipTarget(notify + kNotifyClassCall, 1, 5) != RipTarget(release + kReleaseClassCall, 1, 5)) {
        *why = "the entry's selection notifier does not look as known";
        return false;
    }
    out->clear = reset[0];
    out->release = release;
    out->notify = notify;
    out->shownOff = shown;
    out->widgetOff = widget;
    return true;
}

bool ApplyListRowStaleHighlightFix()
{
    if (s.stub) {
        Log("[rowsel] already installed");
        return true;
    }
    const GameModule& game = Game();
    ListRowReleaseSites sites{};
    const char* why = "";
    if (!ListRowReleaseDiscover(game, &sites, &why)) return Fail(why);
    uint8_t* const stub = AllocNearGame(kBlock);
    if (!stub) return Fail("no memory near the game's code");
    memcpy(stub, kStub, sizeof kStub);
    memcpy(stub + kStubShownDisp1, &sites.shownOff, 4);
    memcpy(stub + kStubShownDisp2, &sites.shownOff, 4);
    memcpy(stub + kStubWidgetDisp, &sites.widgetOff, 4);
    void* const shared = &g_shared;
    memcpy(stub + kStubSlotShared, &shared, sizeof shared);
    memcpy(stub + kStubSlotNotify, &sites.notify, sizeof(void*));
    static constexpr uint8_t kFrame[] = {4, 0x02 | (5 << 4)};  // sub rsp,30h
    PutStubFrame(stub, kTableAt, kUnwindAt, 0x2C, 0x4A, 4, kFrame);
    DWORD old;
    if (!VirtualProtect(stub, kBlock, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kBlock);
    const int64_t rel = stub - (sites.clear + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    uint8_t patch[kClearSize] = {0xE8, 0, 0, 0, 0, 0x66, 0x90};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    const bool unwind = RegisterStubFrames(stub, kTableAt, 1);
    if (!WriteCode(sites.clear, patch)) {
        if (unwind) UnregisterStubFrames(stub, kTableAt);
        FreeOwnCode(stub);
        return Fail("could not write the call");
    }
    s.site = sites.clear;
    s.stub = stub;
    s.notify = sites.notify;
    s.shownOff = sites.shownOff;
    s.widgetOff = sites.widgetOff;
    Log("[rowsel] the list rows' reset at exe+0x%llX (shown as selected +0x%X, entry widget +0x%X) tells an entry that was "
        "shown as selected \"not selected\" through the engine's notifier (exe+0x%llX): fix installed (stub unwind info %s)",
        static_cast<unsigned long long>(sites.clear - game.base), sites.shownOff, sites.widgetOff,
        static_cast<unsigned long long>(sites.notify - game.base),
        unwind ? "registered" : "NOT registered: crash stacks stop there");
    return true;
}

void SetListRowStaleHighlightFixEnabled(bool enabled)
{
    if (!s.stub) return;
    const uint8_t v = enabled ? 1 : 0;
    if (g_shared.on != v) {
        g_shared.on = v;
        Log("[rowsel] ListRowStaleHighlightFix %s", enabled ? "on" : "off (a row reset while selected keeps its highlight, as in the game)");
    }
}

void LogListRowStaleHighlightFixStats()
{
    if (!s.stub) return;
    const uint64_t told = g_shared.told;
    if (told == g_toldLogged) return;
    Log("[rowsel] %llu list entries told \"not selected\" when their row was reset while selected (%llu since the last line)",
        static_cast<unsigned long long>(told), static_cast<unsigned long long>(told - g_toldLogged));
    g_toldLogged = told;
}

// Self-test only: another function in the stub's notifier slot (nullptr = the engine's again).
bool ListRowReleaseSetNotifierForTest(void* notify)
{
    if (!s.stub) return false;
    void* const fn = notify ? notify : s.notify;
    DWORD old, back;
    if (!VirtualProtect(s.stub, sizeof kStub, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(s.stub + kStubSlotNotify, &fn, sizeof fn);
    const bool ok = VirtualProtect(s.stub, sizeof kStub, PAGE_EXECUTE_READ, &back) != 0;
    FlushInstructionCache(GetCurrentProcess(), s.stub, sizeof kStub);
    return ok;
}

bool ListRowStaleHighlightFixInfo(ListRowReleaseInfo* out)
{
    if (!s.stub) return false;
    out->site = s.site;
    out->stub = s.stub;
    out->shared = &g_shared;
    out->notify = s.notify;
    out->shownOff = s.shownOff;
    out->widgetOff = s.widgetOff;
    out->enabled = g_shared.on != 0;
    out->told = g_shared.told;
    return true;
}

}  // namespace opf
