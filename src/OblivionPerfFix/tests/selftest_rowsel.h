// ListRowStaleHighlightFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the list
// rows' reset clears the row's "shown as selected" byte at exe+0x2BB3950, byte +0x2E5, entry widget +0x298; the engine's
// selection notifier at exe+0x2B57EC0, the "entry released" notifier at exe+0x2B4A9C0), fail closed (a reset that ends
// differently; a row laid out differently; a notifier that does not look as known), the install (the `mov byte ptr
// [row+shown],0` becomes `call stub` + a 2-byte nop, the instructions after it untouched), then the stub run from our
// own machine code with a fake notifier in its slot: a row shown as selected gets its byte cleared and its entry told
// "not selected" once; a row not shown as selected, a row without an entry widget and every row while the fix is
// switched off are reset as the game does it (byte cleared, nobody told); rcx comes back as it went in, from a stack as
// the reset has it (a function's first instruction) and from an aligned one.
#pragma once
namespace rowsel {

// int Caller(uint8_t* row, void* stub): rbx = rcx = row, call stub; returns rcx == rbx. kCallerEntry calls with the stack
// as the reset has it (a function's first instruction), kCaller with an aligned one.
static const uint8_t kCaller[] = {
    0x53,                          // push rbx
    0x48, 0x83, 0xEC, 0x20,        // sub rsp,20h
    0x48, 0x8B, 0xD9,              // mov rbx,rcx
    0xFF, 0xD2,                    // call rdx
    0x33, 0xC0,                    // xor eax,eax
    0x48, 0x3B, 0xCB,              // cmp rcx,rbx
    0x0F, 0x94, 0xC0,              // sete al
    0x48, 0x83, 0xC4, 0x20,        // add rsp,20h
    0x5B,                          // pop rbx
    0xC3,                          // ret
};
static const uint8_t kCallerEntry[] = {
    0x53,                          // push rbx
    0x48, 0x83, 0xEC, 0x28,        // sub rsp,28h
    0x48, 0x8B, 0xD9,              // mov rbx,rcx
    0xFF, 0xD2,                    // call rdx
    0x33, 0xC0,                    // xor eax,eax
    0x48, 0x3B, 0xCB,              // cmp rcx,rbx
    0x0F, 0x94, 0xC0,              // sete al
    0x48, 0x83, 0xC4, 0x28,        // add rsp,28h
    0x5B,                          // pop rbx
    0xC3,                          // ret
};
using CallerFn = int (*)(uint8_t* row, void* stub);

// Fake notifier: notes its two arguments and its stack pointer, counts the call, clears the volatile registers.
static const uint8_t kFakeNotify[] = {
    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,              // mov rax,imm64 (&state)
    0x48, 0x89, 0x08,                                // mov [rax],rcx          (widget)
    0x89, 0x50, 0x08,                                // mov [rax+8],edx        (selected)
    0x48, 0x89, 0x60, 0x10,                          // mov [rax+10h],rsp
    0xFF, 0x40, 0x18,                                // inc dword ptr [rax+18h] (calls)
    0x33, 0xC9,                                      // xor ecx,ecx
    0x33, 0xD2,                                      // xor edx,edx
    0x45, 0x33, 0xC0,                                // xor r8d,r8d
    0x45, 0x33, 0xC9,                                // xor r9d,r9d
    0xC3,                                            // ret
};
struct FakeState {
    void* widget;
    uint32_t selected, pad;
    uint64_t rsp;
    uint32_t calls;
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    ListRowReleaseSites sites{};
    const char* why = "";
    const bool found = ListRowReleaseDiscover(game, &sites, &why);
    Check(found && sites.clear == game.base + 0x2BB3950 && sites.shownOff == 0x2E5 && sites.widgetOff == 0x298,
          "rowsel: the list rows' reset clears the shown-as-selected byte at exe+0x2BB3950 (byte +0x2E5, entry widget +0x298)");
    Check(found && sites.notify == game.base + 0x2B57EC0 && sites.release == game.base + 0x2B4A9C0,
          "rowsel: the engine's selection notifier at exe+0x2B57EC0, the entry-released notifier at exe+0x2B4A9C0");
    if (!found) {
        Installed(false, "ListRowStaleHighlightFix (a list row put away while selected is told so)");
        return;
    }
    uint8_t* const clear = sites.clear;
    uint8_t before[24];
    memcpy(before, clear, sizeof before);
    ListRowReleaseInfo none{};
    {
        uint8_t* const b = clear + 23;  // the reset's ret
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xCC};
        const bool setUp = orig[0] == 0xC3 && WriteCode(b, changed);
        Check(setUp, "rowsel: test set-up, the reset ends differently");
        if (setUp) {
            const bool refused = !ApplyListRowStaleHighlightFix();
            WriteCode(b, orig);
            Check(refused && memcmp(clear, before, sizeof before) == 0 && !ListRowStaleHighlightFixInfo(&none) &&
                      LogContains("[rowsel] the list rows' reset was not found: ListRowStaleHighlightFix not installed"),
                  "rowsel: a reset that ends differently: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = clear + 2;  // the reset clears +0x2E4: not the byte the rows compare
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xE4};
        const bool setUp = orig[0] == 0xE5 && WriteCode(b, changed);
        Check(setUp, "rowsel: test set-up, the reset clears another byte");
        if (setUp) {
            const bool refused = !ApplyListRowStaleHighlightFix();
            WriteCode(b, orig);
            Check(refused && memcmp(clear, before, sizeof before) == 0 && !ListRowStaleHighlightFixInfo(&none) &&
                      LogContains("[rowsel] the byte the reset clears is not the rows' shown-as-selected byte"),
                  "rowsel: the reset clears another byte than the rows compare: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = sites.notify + 0x41;  // the notifier's tail jump to the interface's slot +18h -> +20h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x20};
        const bool setUp = orig[0] == 0x18 && b[-1] == 0x60 && WriteCode(b, changed);
        Check(setUp, "rowsel: test set-up, the notifier calls another slot");
        if (setUp) {
            const bool refused = !ApplyListRowStaleHighlightFix();
            WriteCode(b, orig);
            Check(refused && memcmp(clear, before, sizeof before) == 0 && !ListRowStaleHighlightFixInfo(&none) &&
                      LogContains("[rowsel] the entry's selection notifier does not look as known"),
                  "rowsel: a notifier that does not look as known: not installed, nothing written, one log line");
        }
    }

    Check(ApplyListRowStaleHighlightFix(), "list row stale highlight fix installed");
    ListRowReleaseInfo ri{};
    if (!Installed(ListRowStaleHighlightFixInfo(&ri), "ListRowStaleHighlightFix (a list row put away while selected is told so)")) return;
    Check(ri.site == clear && clear[0] == 0xE8 && RipTarget(clear, 1, 5) == ri.stub && clear[5] == 0x66 && clear[6] == 0x90 &&
              memcmp(clear + 7, before + 7, sizeof before - 7) == 0,
          "rowsel: the clear is `call stub` + a 2-byte nop; the instructions after it are untouched");
    uint32_t d1 = 0, d2 = 0, dw = 0;
    memcpy(&d1, ri.stub + 2, 4);
    memcpy(&d2, ri.stub + 0x0B, 4);
    memcpy(&dw, ri.stub + 0x1F, 4);
    Check(ri.stub[0] == 0x80 && ri.stub[1] == 0xB9 && d1 == 0x2E5 && ri.stub[9] == 0xC6 && ri.stub[10] == 0x81 && d2 == 0x2E5 &&
              dw == 0x298 && RipTarget(ri.stub + 0x10, 3, 7) == ri.stub + 0x50 && RipTarget(ri.stub + 0x3E, 2, 6) == ri.stub + 0x58 &&
              *reinterpret_cast<void* const*>(ri.stub + 0x50) == ri.shared &&
              *reinterpret_cast<uint8_t* const*>(ri.stub + 0x58) == sites.notify,
          "rowsel: the stub tests and clears the same byte, reads the entry widget, the switch and the notifier through its slots");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(ri.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "rowsel: the stub is execute-read");
    Check(ApplyListRowStaleHighlightFix() && RipTarget(clear, 1, 5) == ri.stub, "rowsel: second installation finds the fix in place");

    // the stub run from our own code, with a fake notifier
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "rowsel: test set-up, memory for the callers");
    if (!code) return;
    static FakeState fake;
    static uint8_t row[0x400];
    static int widget;
    uint8_t* const fakeNotify = code + 512;
    memcpy(code, kCallerEntry, sizeof kCallerEntry);
    memcpy(code + 256, kCaller, sizeof kCaller);
    memcpy(fakeNotify, kFakeNotify, sizeof kFakeNotify);
    void* const statePtr = &fake;
    memcpy(fakeNotify + 2, &statePtr, sizeof statePtr);
    FlushInstructionCache(GetCurrentProcess(), code, 1024);
    Check(ListRowReleaseSetNotifierForTest(fakeNotify) && *reinterpret_cast<uint8_t* const*>(ri.stub + 0x58) == fakeNotify,
          "rowsel: test set-up, the fake notifier in the stub's slot");
    const CallerFn callers[2] = {reinterpret_cast<CallerFn>(code), reinterpret_cast<CallerFn>(code + 256)};
    const auto info = [] { ListRowReleaseInfo i{}; ListRowStaleHighlightFixInfo(&i); return i; };
    // returns 1 when rcx came back and the row's only change is its byte cleared
    const auto run = [&](int stack, bool shown, bool hasWidget) {
        memset(row, 0, sizeof row);
        row[sites.shownOff] = shown ? 1 : 0;
        void* const w = hasWidget ? &widget : nullptr;
        memcpy(row + sites.widgetOff, &w, sizeof w);
        fake.widget = nullptr;
        fake.selected = 99;
        fake.rsp = 0;
        const int back = callers[stack](row, ri.stub);
        void* after = nullptr;
        memcpy(&after, row + sites.widgetOff, sizeof after);
        bool clean = after == w && row[sites.shownOff] == 0;
        for (size_t i = 0; clean && i < sizeof row; ++i)
            if ((i < sites.widgetOff || i >= sites.widgetOff + sizeof(void*)) && row[i] != 0) clean = false;
        return back == 1 && clean ? 1 : 0;
    };

    SetListRowStaleHighlightFixEnabled(true);
    const uint64_t told0 = info().told;
    fake.calls = 0;
    Check(run(0, false, true) == 1 && fake.calls == 0 && info().told == told0,
          "rowsel: on, a row not shown as selected: reset as the game does, nobody told, not counted");
    Check(run(0, true, true) == 1 && fake.calls == 1 && fake.widget == &widget && fake.selected == 0 && (fake.rsp & 15) == 8 &&
              info().told == told0 + 1,
          "rowsel: on, a row shown as selected: byte cleared, its entry told \"not selected\" once on an aligned stack, rcx back, counted");
    Check(run(1, true, true) == 1 && fake.calls == 2 && fake.widget == &widget && fake.selected == 0 && (fake.rsp & 15) == 8 &&
              info().told == told0 + 2,
          "rowsel: on, the same called from an aligned stack: told once, the notifier's stack aligned as well");
    Check(run(0, true, false) == 1 && fake.calls == 2 && info().told == told0 + 2,
          "rowsel: on, a row shown as selected without an entry widget: byte cleared, nobody told");
    SetListRowStaleHighlightFixEnabled(false);
    Check(run(0, true, true) == 1 && fake.calls == 2 && info().told == told0 + 2 && LogContains("[rowsel] ListRowStaleHighlightFix off"),
          "rowsel: switched off, a row shown as selected: byte cleared, nobody told, one log line");
    Check(run(0, false, true) == 1 && fake.calls == 2, "rowsel: switched off, a row not shown as selected: reset as the game does");
    SetListRowStaleHighlightFixEnabled(true);
    Check(run(0, true, true) == 1 && fake.calls == 3 && info().told == told0 + 3, "rowsel: switched on again: told");
    LogListRowStaleHighlightFixStats();
    Check(LogContains("list entries told \"not selected\" when their row was reset while selected"), "rowsel: the stats line");
    Check(ListRowReleaseSetNotifierForTest(nullptr) && *reinterpret_cast<uint8_t* const*>(ri.stub + 0x58) == sites.notify &&
              VirtualQuery(ri.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ,
          "rowsel: the engine's notifier is back in the slot, the stub execute-read again");
    VirtualFree(code, 0, MEM_RELEASE);
}

}  // namespace rowsel
