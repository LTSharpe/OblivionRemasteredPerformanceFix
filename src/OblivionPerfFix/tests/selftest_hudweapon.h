// HudWeaponIconFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: HUDMainMenu queues
// "Set_New_Weapon_Status" at exe+0x66FF841, its handler at exe+0x476F7D0 sets the icon at exe+0x476F86C and the status
// at exe+0x476F876), fail closed (another message name, a handler that starts differently, a setter that starts
// differently), the install (three calls go to the stubs; the icon stub passes the handler's path and status on), then
// the hooks with fake functions: messages in the order sent are all applied; an older message that arrives after the
// newest one was applied is dropped, icon and status together; an older one that arrives before the newest is applied
// as the game does; the same path with another status is another message; switched off = everything applied.
#pragma once
namespace hudweapon {

// void Caller(void* viewModel, void* icon, const void* path, int status, void* stub): rbx = path, ebp = status as the
// handler holds them, r8 and r9 something else, call stub.
static const uint8_t kCaller[] = {
    0x53,                                // push rbx
    0x55,                                // push rbp
    0x48, 0x83, 0xEC, 0x28,              // sub rsp,28h
    0x49, 0x8B, 0xD8,                    // mov rbx,r8
    0x41, 0x8B, 0xE9,                    // mov ebp,r9d
    0x45, 0x33, 0xC0,                    // xor r8d,r8d
    0x41, 0xB9, 0x77, 0x00, 0x00, 0x00,  // mov r9d,77h
    0xFF, 0x54, 0x24, 0x60,              // call [rsp+60h]      (the fifth argument)
    0x48, 0x83, 0xC4, 0x28,              // add rsp,28h
    0x5D,                                // pop rbp
    0x5B,                                // pop rbx
    0xC3,                                // ret
};
using CallerFn = void (*)(void* viewModel, void* icon, const void* path, int status, void* stub);
static void* g_lastModel = nullptr;
static void* g_lastIcon = nullptr;

static int g_queued = 0, g_icons = 0, g_statuses = 0, g_lastStatus = -1;
static char g_lastQueued[300];
static void* FakeQueue(void*, void*, uint32_t, const char*, void*, void* path, int)
{
    struct Str { union { char buf[16]; const char* ptr; }; size_t size, cap; };
    const Str* const str = static_cast<const Str*>(path);
    strcpy_s(g_lastQueued, str->cap >= 16 ? str->ptr : str->buf);
    ++g_queued;
    return nullptr;
}
static void FakeSetIcon(void* viewModel, void* icon)
{
    ++g_icons;
    g_lastModel = viewModel;
    g_lastIcon = icon;
}
static void FakeSetStatus(void*, int status)
{
    ++g_statuses;
    g_lastStatus = status;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    static const char kFist[] = "Icons\\Weapons\\HandToHand.dds", kBow[] = "Icons\\Weapons\\IronBow.dds", kShort[] = "Icons\\a.dds";
    HudWeaponIconSites x{};
    const char* why = "";
    const bool found = HudWeaponIconDiscover(game, &x, &why);
    Check(found && x.sendCall == game.base + 0x66FF841 && x.handler == game.base + 0x476F7D0 && x.iconCall == game.base + 0x476F86C &&
              x.statusCall == game.base + 0x476F876,
          "hudweapon: the weapon icon message is queued at exe+0x66FF841; its handler at exe+0x476F7D0 sets icon and status at +0x9C / +0xA6");
    if (!found) {
        Installed(false, "HudWeaponIconFix (the HUD's weapon icon after a load)");
        return;
    }
    Check(x.queue == game.base + 0x66FA920 && x.setIcon == game.base + 0x4938770 && x.setStatus == game.base + 0x49387F0,
          "hudweapon: the three calls' targets at exe+0x66FA920, exe+0x4938770 and exe+0x49387F0");
    uint8_t before[3][5];
    memcpy(before[0], x.sendCall, 5);
    memcpy(before[1], x.iconCall, 5);
    memcpy(before[2], x.statusCall, 5);
    const auto untouched = [&] {
        return memcmp(before[0], x.sendCall, 5) == 0 && memcmp(before[1], x.iconCall, 5) == 0 && memcmp(before[2], x.statusCall, 5) == 0;
    };
    HudWeaponIconInfo none{};
    {
        uint8_t* const b = x.handler;  // the handler's first byte
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x4C};
        const bool setUp = orig[0] == 0x48 && WriteCode(b, changed);
        Check(setUp, "hudweapon: test set-up, the handler's first byte changed");
        if (setUp) {
            const bool refused = !ApplyHudWeaponIconFix();
            WriteCode(b, orig);
            Check(refused && untouched() && !HudWeaponIconFixInfo(&none) &&
                      LogContains("[hudweapon] the weapon icon message's handler does not start as known: HudWeaponIconFix not installed"),
                  "hudweapon: a handler that starts differently: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = x.setStatus + 4;  // cmp [rcx+d32],edx -> another instruction
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x3B};
        const bool setUp = orig[0] == 0x39 && WriteCode(b, changed);
        Check(setUp, "hudweapon: test set-up, the status setter's compare changed");
        if (setUp) {
            const bool refused = !ApplyHudWeaponIconFix();
            WriteCode(b, orig);
            Check(refused && untouched() && LogContains("[hudweapon] the view model's weapon icon setters do not start as known"),
                  "hudweapon: a setter that starts differently: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = x.iconCall - 6;  // mov rdx,rsi -> mov rdx,rdi: the two setter calls no longer match
        const uint8_t orig[3] = {b[0], b[1], b[2]}, changed[3] = {0x48, 0x8B, 0xD7};
        const bool setUp = orig[2] == 0xD6 && WriteCode(b, changed);
        Check(setUp, "hudweapon: test set-up, the icon call's argument changed");
        if (setUp) {
            const bool refused = !ApplyHudWeaponIconFix();
            WriteCode(b, orig);
            Check(refused && untouched() && LogContains("[hudweapon] the handler's two setter calls were not found once"),
                  "hudweapon: setter calls that do not match: not installed, nothing written, one log line");
        }
    }

    Check(ApplyHudWeaponIconFix(), "hud weapon icon fix installed");
    HudWeaponIconInfo hi{};
    if (!Installed(HudWeaponIconFixInfo(&hi), "HudWeaponIconFix (the HUD's weapon icon after a load)")) return;
    Check(hi.sendCall == x.sendCall && x.sendCall[0] == 0xE8 && RipTarget(x.sendCall, 1, 5) == hi.stub &&
              x.iconCall[0] == 0xE8 && RipTarget(x.iconCall, 1, 5) == hi.stub + 16 && x.statusCall[0] == 0xE8 &&
              RipTarget(x.statusCall, 1, 5) == hi.stub + 40 && x.iconCall[5] == 0x8B && x.iconCall[6] == 0xD5 && x.sendCall[5] == 0x90,
          "hudweapon: the three calls go to the stubs; the instructions between and after them are untouched");
    static const uint8_t kJmp[] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t kArgs[] = {0x4C, 0x8B, 0xC3, 0x44, 0x8B, 0xCD};
    Check(memcmp(hi.stub, kJmp, 6) == 0 && *reinterpret_cast<void* const*>(hi.stub + 6) == hi.sendHook &&
              memcmp(hi.stub + 16, kArgs, 6) == 0 && memcmp(hi.stub + 22, kJmp, 6) == 0 &&
              *reinterpret_cast<void* const*>(hi.stub + 28) == hi.iconHook && memcmp(hi.stub + 40, kJmp, 6) == 0 &&
              *reinterpret_cast<void* const*>(hi.stub + 46) == hi.statusHook,
          "hudweapon: the stubs jump to the hooks; the icon stub adds the handler's path (rbx) and status (ebp)");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(hi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "hudweapon: the stubs are execute-read");
    Check(ApplyHudWeaponIconFix() && RipTarget(x.sendCall, 1, 5) == hi.stub, "hudweapon: second installation finds the fix in place");

    const auto info = [] { HudWeaponIconInfo i{}; HudWeaponIconFixInfo(&i); return i; };
    const auto reset = [] {
        HudWeaponIconTestOriginals(reinterpret_cast<void*>(&FakeQueue), reinterpret_cast<void*>(&FakeSetIcon), reinterpret_cast<void*>(&FakeSetStatus));
        g_queued = g_icons = g_statuses = 0;
        g_lastStatus = -1;
    };
    SetHudWeaponIconFixEnabled(true);
    reset();
    const uint64_t late0 = info().late, early0 = info().early, sent0 = info().sent;
    HudWeaponIconTestHandle(kBow, 0);
    Check(g_icons == 1 && g_statuses == 1 && info().late == late0, "hudweapon: no message sent yet: a handled message is applied");

    reset();
    HudWeaponIconTestSend(kFist, 0);
    Check(g_queued == 1 && strcmp(g_lastQueued, kFist) == 0 && info().sent == sent0 + 1, "hudweapon: the sender's hook passes the message on to the game's queue");
    HudWeaponIconTestHandle(kFist, 0);
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kBow, 0);
    Check(g_icons == 2 && g_statuses == 2 && info().late == late0 && info().early == early0,
          "hudweapon: messages handled in the order sent, one at a time: all applied");

    reset();
    HudWeaponIconTestSend(kFist, 0);
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kFist, 0);
    HudWeaponIconTestHandle(kBow, 0);
    Check(g_icons == 2 && g_statuses == 2 && info().late == late0 && info().early == early0 + 1,
          "hudweapon: two messages sent before the first is handled, handled in order: both applied (the older one counted)");

    reset();
    HudWeaponIconTestSend(kFist, 0);  // the load: the fist, then the weapon; the weapon's handler runs first
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kBow, 0);
    const int iconsAfterBow = g_icons;
    HudWeaponIconTestHandle(kFist, 0);
    Check(iconsAfterBow == 1 && g_icons == 1 && g_statuses == 1 && info().late == late0 + 1,
          "hudweapon: the older message handled after the newest: dropped, icon and status together");
    HudWeaponIconTestHandle(kBow, 0);
    Check(g_icons == 2 && g_statuses == 2, "hudweapon: the status call after a dropped message does not stay dropped");
    HudWeaponIconTestSend(kFist, 0);
    HudWeaponIconTestHandle(kFist, 0);
    Check(g_icons == 3 && info().late == late0 + 1, "hudweapon: the next message (the weapon really taken off) is applied");

    reset();
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestSend(kBow, 1);
    HudWeaponIconTestHandle(kBow, 1);
    HudWeaponIconTestHandle(kBow, 0);
    Check(g_icons == 1 && g_statuses == 1 && g_lastStatus == 1 && info().late == late0 + 2,
          "hudweapon: the same icon with an older status handled after the newest: dropped");

    reset();
    HudWeaponIconTestSend(kShort, 0);  // a path stored inside the string
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kBow, 0);
    HudWeaponIconTestHandle(kShort, 0);
    Check(g_icons == 1 && strcmp(g_lastQueued, kBow) == 0 && info().late == late0 + 3, "hudweapon: a short path (inside the string) compares the same way");

    static char longPath[300];
    memset(longPath, 'a', sizeof longPath - 1);
    reset();
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kBow, 0);
    HudWeaponIconTestSend(longPath, 0);  // too long to note: nothing is known, everything is applied
    HudWeaponIconTestHandle(kFist, 0);
    HudWeaponIconTestHandle(longPath, 0);
    Check(g_queued == 2 && g_icons == 3 && info().late == late0 + 3, "hudweapon: a path too long to note: every message applied");

    reset();
    SetHudWeaponIconFixEnabled(false);
    HudWeaponIconTestSend(kFist, 0);
    HudWeaponIconTestSend(kBow, 0);
    HudWeaponIconTestHandle(kBow, 0);
    HudWeaponIconTestHandle(kFist, 0);
    Check(g_icons == 2 && g_statuses == 2 && info().late == late0 + 3 && LogContains("[hudweapon] HudWeaponIconFix off"),
          "hudweapon: switched off: the late older message is applied as the game does, one log line");
    SetHudWeaponIconFixEnabled(true);
    HudWeaponIconTestHandle(kFist, 0);
    Check(g_icons == 2 && info().late == late0 + 4, "hudweapon: switched on again: the newest message noted while off still counts");

    // the icon stub itself, called as the handler calls it (path in rbx, status in ebp)
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "hudweapon: test set-up, memory for the caller");
    if (code) {
        memcpy(code, kCaller, sizeof kCaller);
        FlushInstructionCache(GetCurrentProcess(), code, sizeof kCaller);
        const CallerFn caller = reinterpret_cast<CallerFn>(code);
        struct Str { const char* ptr; size_t pad, size, cap; };
        const Str bow{kBow, 0, sizeof kBow - 1, sizeof kBow - 1}, fist{kFist, 0, sizeof kFist - 1, sizeof kFist - 1};
        int model = 0, icon = 0;
        reset();
        g_lastModel = g_lastIcon = nullptr;
        const uint64_t late1 = info().late, applied1 = info().applied;
        HudWeaponIconTestSend(kFist, 0);
        HudWeaponIconTestSend(kBow, 2);
        caller(&model, &icon, &bow, 2, hi.stub + 16);
        Check(g_icons == 1 && g_lastModel == &model && g_lastIcon == &icon && info().applied == applied1 + 1 && info().late == late1,
              "hudweapon: the icon stub run as the handler runs it (rbx = path, ebp = status): the newest message applied with the game's arguments");
        caller(&model, &icon, &fist, 0, hi.stub + 16);
        Check(g_icons == 1 && info().late == late1 + 1, "hudweapon: the icon stub with the older message's path: dropped");
        caller(&model, &icon, &bow, 0, hi.stub + 16);
        Check(g_icons == 1 && info().late == late1 + 2, "hudweapon: the icon stub with the newest path and another status: the status counts too");
        VirtualFree(code, 0, MEM_RELEASE);
    }
    LogHudWeaponIconFixStats();
    Check(LogContains("[hudweapon] weapon icon messages:"), "hudweapon: the stats line");
    HudWeaponIconTestOriginals(nullptr, nullptr, nullptr);
}

}  // namespace hudweapon
