// GamepadListHoverFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the lists' hover
// handler's `cmp navigateOnHover,0` at exe+0x45AF055, fields +0x4FD / +0x500 / +0x528; the input subsystem getters at
// exe+0x397EB00 and exe+0x2E6CC30), fail closed (another branch after the comparison; fields not laid out as known; a
// getter that does not look as known), the install (the comparison becomes `call stub` + a 2-byte nop, the branch after
// it untouched), then the stub run from our own machine code with fake getters in its slots: it answers "no move" (zero
// flag set) for a list that does not navigate on hover and, with the fix on, for a gamepad; "move" for mouse and
// keyboard, touch, no input subsystem, and always when switched off; rcx and rdx come back as they went in.
#pragma once
namespace padhover {

// int Caller(uint8_t* list, void* row, void* stub): rbx = rcx = list, rdi = rdx = row, call stub; returns
// (zero flag set) | (rcx == rbx) << 1 | (rdx == rdi) << 2.
static const uint8_t kCaller[] = {
    0x53,                          // push rbx
    0x57,                          // push rdi
    0x48, 0x83, 0xEC, 0x28,        // sub rsp,28h
    0x48, 0x8B, 0xD9,              // mov rbx,rcx
    0x48, 0x8B, 0xFA,              // mov rdi,rdx
    0x41, 0xFF, 0xD0,              // call r8
    0x0F, 0x94, 0xC0,              // sete al
    0x0F, 0xB6, 0xC0,              // movzx eax,al
    0x48, 0x3B, 0xCB,              // cmp rcx,rbx
    0x75, 0x03,                    // jne +3
    0x83, 0xC8, 0x02,              // or eax,2
    0x48, 0x3B, 0xD7,              // cmp rdx,rdi
    0x75, 0x03,                    // jne +3
    0x83, 0xC8, 0x04,              // or eax,4
    0x48, 0x83, 0xC4, 0x28,        // add rsp,28h
    0x5F,                          // pop rdi
    0x5B,                          // pop rbx
    0xC3,                          // ret
};
using CallerFn = int (*)(uint8_t* list, void* row, void* stub);

// Fake "input subsystem of this widget": clears rdx, counts the call, returns the pointer stored at the address given.
static const uint8_t kFakeSub[] = {
    0x33, 0xD2,                                      // xor edx,edx
    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,              // mov rax,imm64 (&state)
    0xFF, 0x40, 0x08,                                // inc dword ptr [rax+8]   (calls)
    0x48, 0x8B, 0x00,                                // mov rax,[rax]           (the fake subsystem, or null)
    0xC3,                                            // ret
};
// Fake "current input type": clears rdx, returns the first byte of the fake subsystem.
static const uint8_t kFakeType[] = {
    0x33, 0xD2,                    // xor edx,edx
    0x0F, 0xB6, 0x01,              // movzx eax,byte ptr [rcx]
    0xC3,                          // ret
};
struct FakeState {
    void* subsystem;
    uint32_t calls;
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    GamepadListHoverSites sites{};
    const char* why = "";
    const bool found = GamepadListHoverDiscover(game, &sites, &why);
    Check(found && sites.cmp == game.base + 0x45AF055 && sites.flagOff == 0x4FD && sites.listOff == 0x500 && sites.hoveredOff == 0x528,
          "padhover: the lists' hover handler's navigate-on-hover comparison at exe+0x45AF055 (fields +0x4FD, +0x500, +0x528)");
    Check(found && sites.subsystemOf == game.base + 0x397EB00 && sites.inputType == game.base + 0x2E6CC30,
          "padhover: the widget's input subsystem at exe+0x397EB00 and its current input type at exe+0x2E6CC30");
    if (!found) {
        Installed(false, "GamepadListHoverFix (a list does not follow the hidden cursor with a gamepad)");
        return;
    }
    uint8_t* const cmp = sites.cmp;
    uint8_t before[21];
    memcpy(before, cmp, sizeof before);
    GamepadListHoverInfo none{};
    {
        uint8_t* const b = cmp + 8;  // je +16h -> je +17h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x17};
        const bool setUp = orig[0] == 0x16 && b[-1] == 0x74 && WriteCode(b, changed);
        Check(setUp, "padhover: test set-up, the branch after the comparison changed");
        if (setUp) {
            const bool refused = !ApplyGamepadListHoverFix();
            WriteCode(b, orig);
            Check(refused && memcmp(cmp, before, sizeof before) == 0 && !GamepadListHoverFixInfo(&none) &&
                      LogContains("[padhover] the lists' hover handler was not found: GamepadListHoverFix not installed"),
                  "padhover: another branch after the comparison: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = cmp + 3;  // cmp byte ptr [rcx+4FDh],0 -> [rcx+5FDh]: behind the list view's pointer
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x05};
        const bool setUp = orig[0] == 0x04 && WriteCode(b, changed);
        Check(setUp, "padhover: test set-up, the navigate-on-hover field moved");
        if (setUp) {
            const bool refused = !ApplyGamepadListHoverFix();
            WriteCode(b, orig);
            Check(refused && memcmp(cmp, before, sizeof before) == 0 &&
                      LogContains("[padhover] the list's fields are not laid out as known"),
                  "padhover: fields not laid out as known: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = sites.inputType + 7;  // the getter's ret
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xCC};
        const bool setUp = orig[0] == 0xC3 && WriteCode(b, changed);
        Check(setUp, "padhover: test set-up, the input type getter changed");
        if (setUp) {
            const bool refused = !ApplyGamepadListHoverFix();
            WriteCode(b, orig);
            Check(refused && memcmp(cmp, before, sizeof before) == 0 && !GamepadListHoverFixInfo(&none) &&
                      LogContains("[padhover] the input subsystem getters do not look as known"),
                  "padhover: a getter that does not look as known: not installed, nothing written, one log line");
        }
    }

    Check(ApplyGamepadListHoverFix(), "gamepad list hover fix installed");
    GamepadListHoverInfo gi{};
    if (!Installed(GamepadListHoverFixInfo(&gi), "GamepadListHoverFix (a list does not follow the hidden cursor with a gamepad)")) return;
    Check(gi.site == cmp && cmp[0] == 0xE8 && RipTarget(cmp, 1, 5) == gi.stub && cmp[5] == 0x66 && cmp[6] == 0x90 &&
              memcmp(cmp + 7, before + 7, 14) == 0,
          "padhover: the comparison is `call stub` + a 2-byte nop; the branch and the instructions after it are untouched");
    uint32_t stubDisp = 0;
    memcpy(&stubDisp, gi.stub + 2, 4);
    uint32_t forgetDisp = 0;
    memcpy(&forgetDisp, gi.stub + 0x3E, 4);
    Check(gi.stub[0] == 0x80 && gi.stub[1] == 0xB9 && stubDisp == 0x4FD && gi.stub[6] == 0x00 && forgetDisp == 0x528 &&
              RipTarget(gi.stub + 0x09, 3, 7) == gi.stub + 0x68 && RipTarget(gi.stub + 0x46, 3, 7) == gi.stub + 0x68 &&
              RipTarget(gi.stub + 0x19, 2, 6) == gi.stub + 0x70 && RipTarget(gi.stub + 0x27, 2, 6) == gi.stub + 0x78 &&
              *reinterpret_cast<void* const*>(gi.stub + 0x68) == gi.shared &&
              *reinterpret_cast<uint8_t* const*>(gi.stub + 0x70) == sites.subsystemOf &&
              *reinterpret_cast<uint8_t* const*>(gi.stub + 0x78) == sites.inputType,
          "padhover: the stub makes the game's comparison and reads its switch and the two getters through its slots");
    Check(StubUnwinds(gi.stub + 0x1F, 0x28) && StubUnwinds(gi.stub + 0x2D, 0x28) && StubUnwinds(gi.stub + 0x54, 0x28) &&
              !StubUnwinds(gi.stub + 0x35, 0) && !StubUnwinds(gi.stub + 0x58, 0),
          "padhover: the stub's frame has unwind info (a stack walk from inside both getters reaches the handler); the rest is a leaf");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(gi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "padhover: the stub is execute-read");
    Check(ApplyGamepadListHoverFix() && RipTarget(cmp, 1, 5) == gi.stub, "padhover: second installation finds the fix in place");

    // the stub run from our own code, with fake getters
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "padhover: test set-up, memory for the caller");
    if (!code) return;
    static FakeState fake;
    static uint8_t fakeSubsystem[16];
    static uint8_t list[0x600];
    static int row;
    uint8_t* const fakeSub = code + 256;
    uint8_t* const fakeType = code + 512;
    memcpy(code, kCaller, sizeof kCaller);
    memcpy(fakeSub, kFakeSub, sizeof kFakeSub);
    void* const statePtr = &fake;
    memcpy(fakeSub + 4, &statePtr, sizeof statePtr);
    memcpy(fakeType, kFakeType, sizeof kFakeType);
    FlushInstructionCache(GetCurrentProcess(), code, 1024);
    Check(GamepadListHoverSetGettersForTest(fakeSub, fakeType) && *reinterpret_cast<uint8_t* const*>(gi.stub + 0x70) == fakeSub &&
              *reinterpret_cast<uint8_t* const*>(gi.stub + 0x78) == fakeType,
          "padhover: test set-up, fake getters in the stub's slots");
    const CallerFn caller = reinterpret_cast<CallerFn>(code);
    const auto info = [] { GamepadListHoverInfo i{}; GamepadListHoverFixInfo(&i); return i; };
    const auto run = [&](bool navigateOnHover, int inputType) {  // inputType -1 = no input subsystem
        memset(list, 0, sizeof list);
        list[sites.flagOff] = navigateOnHover ? 1 : 0;
        void* const noted = &row;  // the handler has just noted the row
        memcpy(list + sites.hoveredOff, &noted, sizeof noted);
        fakeSubsystem[0] = static_cast<uint8_t>(inputType < 0 ? 0 : inputType);
        fake.subsystem = inputType < 0 ? nullptr : fakeSubsystem;
        return caller(list, &row, gi.stub);
    };
    const auto noted = [&] { void* p = nullptr; memcpy(&p, list + sites.hoveredOff, sizeof p); return p; };
    const auto listUntouched = [&](bool navigateOnHover) {  // but for the noted row
        for (size_t i = 0; i < sizeof list; ++i)
            if ((i < sites.hoveredOff || i >= sites.hoveredOff + sizeof(void*)) && list[i] != ((i == sites.flagOff && navigateOnHover) ? 1 : 0)) return false;
        return true;
    };

    SetGamepadListHoverFixEnabled(true);
    const uint64_t skipped0 = info().skipped;
    fake.calls = 0;
    Check(run(false, 1) == 7 && fake.calls == 0 && info().skipped == skipped0 && listUntouched(false) && noted() == &row,
          "padhover: on, a list that does not navigate on hover: no move, the input method not asked, not counted");
    Check(run(true, 1) == 7 && fake.calls == 1 && info().skipped == skipped0 + 1 && listUntouched(true) && noted() == nullptr,
          "padhover: on, gamepad: no move, rcx and rdx back as they were, counted; the noted row forgotten, nothing else written");
    Check(run(true, 0) == 6 && fake.calls == 2 && info().skipped == skipped0 + 1 && listUntouched(true) && noted() == &row,
          "padhover: on, mouse and keyboard: the move as the game does it, rcx and rdx back as they were");
    Check(run(true, 2) == 6 && info().skipped == skipped0 + 1, "padhover: on, touch: the move");
    Check(run(true, -1) == 6 && fake.calls == 4 && info().skipped == skipped0 + 1, "padhover: on, no input subsystem: the move");
    SetGamepadListHoverFixEnabled(false);
    Check(run(true, 1) == 6 && fake.calls == 4 && info().skipped == skipped0 + 1 && noted() == &row && LogContains("[padhover] GamepadListHoverFix off"),
          "padhover: switched off, gamepad: the move, the input method not asked, one log line");
    Check(run(false, 1) == 7 && fake.calls == 4, "padhover: switched off, a list that does not navigate on hover: no move");
    SetGamepadListHoverFixEnabled(true);
    Check(run(true, 1) == 7 && info().skipped == skipped0 + 2, "padhover: switched on again, gamepad: no move");
    LogGamepadListHoverFixStats();
    Check(LogContains("moves to the row under the hidden cursor left out with a gamepad"), "padhover: the stats line");
    Check(GamepadListHoverSetGettersForTest(nullptr, nullptr) && *reinterpret_cast<uint8_t* const*>(gi.stub + 0x70) == sites.subsystemOf &&
              *reinterpret_cast<uint8_t* const*>(gi.stub + 0x78) == sites.inputType &&
              VirtualQuery(gi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ,
          "padhover: the game's getters are back in the slots, the stub execute-read again");
    VirtualFree(code, 0, MEM_RELEASE);
}

}  // namespace padhover
