// PreloadRequestGuard self-test (issue #67), included by selftest.cpp: the discovery on the mapped exe (build 19115871),
// fail-closed copies (one changed byte in the handler, a changed world getter: not installed, nothing written, one log
// line), the install (only the call's target changes, the call goes to the stub, the stub's bytes), then a stub built
// for a fake getter and run: an object goes to the getter with its argument and the getter's result comes back; no
// object returns null without calling the getter and is counted.
#pragma once
namespace preloadreq {

static int g_calls = 0;
static void* g_lastArg = nullptr;
static void* FakeWorldGetter(void* actor)
{
    ++g_calls;
    g_lastArg = actor;
    return reinterpret_cast<void*>(0x5678);
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const handlerAt = game.base + 0x476A890;
    uint8_t* const siteAt = game.base + 0x476A8D2;

    PreloadRequestGuardInfo d{};
    const bool discovered = PreloadRequestGuardDiscover(game, &d);
    Check(discovered, "preloadreq: discovery finds the preload request handler");
    if (discovered) {
        Check(d.handler == handlerAt && d.site == siteAt && d.entryGetter == game.base + 0xD890E0 &&
                  d.worldGetter == game.base + 0x2DC0350 && d.exit == game.base + 0x476AAB8,
              "preloadreq: discovery: handler exe+0x476A890, call exe+0x476A8D2, actor getter exe+0xD890E0, world getter "
              "exe+0x2DC0350, exit exe+0x476AAB8");
    }

    PreloadRequestGuardInfo x{};
    uint8_t siteBefore[5];
    memcpy(siteBefore, siteAt, sizeof siteBefore);
    Check(!PreloadRequestGuardState(&x, nullptr), "preloadreq: not installed before the install");
    {
        // one changed byte in the handler (`mov r14,rdx` 4C 8B F2 -> 4D 8B F2 at +9)
        const uint8_t orig[1] = {handlerAt[9]}, changed[1] = {static_cast<uint8_t>(handlerAt[9] ^ 0x01)};
        const bool setUp = WriteCode(handlerAt + 9, changed);
        Check(setUp, "preloadreq: test set-up, one byte of the handler changed");
        if (setUp) {
            const bool found = PreloadRequestGuardDiscover(game, &x);
            const bool refused = !InstallPreloadRequestGuard(true);
            WriteCode(handlerAt + 9, orig);
            Check(!found && refused && memcmp(siteAt, siteBefore, sizeof siteBefore) == 0 && !PreloadRequestGuardState(&x, nullptr) &&
                      LogContains("[preloadreq] preload request handler not found (changed by an update or by another mod): "
                                  "PreloadRequestGuard not installed"),
                  "preloadreq: a changed byte in the handler: not installed, nothing written, one log line");
        }
    }
    if (discovered) {
        // the world getter no longer reads its object first (`mov eax,[rcx+8]` 8B 41 08 -> 8B 41 10 at +8)
        uint8_t* const at = d.worldGetter + 8;
        const uint8_t orig[1] = {at[0]}, changed[1] = {0x10};
        const bool setUp = WriteCode(at, changed);
        Check(setUp, "preloadreq: test set-up, one byte of the world getter changed");
        if (setUp) {
            const bool found = PreloadRequestGuardDiscover(game, &x);
            const bool refused = !InstallPreloadRequestGuard(true);
            WriteCode(at, orig);
            Check(!found && refused && memcmp(siteAt, siteBefore, sizeof siteBefore) == 0 && !PreloadRequestGuardState(&x, nullptr) &&
                      LogContains("[preloadreq] the handler's world getter differs: PreloadRequestGuard not installed"),
                  "preloadreq: a changed world getter: not installed, nothing written, one log line");
        }
    }
    Check(!InstallPreloadRequestGuard(false) && memcmp(siteAt, siteBefore, sizeof siteBefore) == 0 &&
              LogContains("[preloadreq] only installed while the game starts: PreloadRequestGuard not installed"),
          "preloadreq: loaded late: not installed, nothing written, one log line");

    static uint8_t before[0x60];
    memcpy(before, handlerAt, sizeof before);
    Check(InstallPreloadRequestGuard(true), "preload request guard installed");
    PreloadRequestGuardInfo s{};
    uint64_t skips = 0;
    if (!Installed(PreloadRequestGuardState(&s, &skips), "PreloadRequestGuard (preload request without an actor)")) return;
    Check(s.handler == handlerAt && s.site == siteAt && skips == 0, "preloadreq: installed at exe+0x476A8D2, nothing counted yet");
    Check(memcmp(handlerAt, before, 0x43) == 0 && memcmp(handlerAt + 0x47, before + 0x47, sizeof before - 0x47) == 0 &&
              siteAt[0] == 0xE8,
          "preloadreq: only the call's target changed");
    Check(siteAt + 5 + *reinterpret_cast<const int32_t*>(siteAt + 1) == s.stub, "preloadreq: the call goes to the stub");
    uint8_t want[64] = {};
    volatile uint64_t dummy = 0;
    const size_t n = PreloadRequestGuardTestBuildStub(want, &dummy, s.worldGetter);
    Check(n == 34 && memcmp(s.stub, want, 19) == 0 && memcmp(s.stub + 27, want + 27, 7) == 0 &&
              *reinterpret_cast<uint8_t* const*>(s.stub + 7) == s.worldGetter,
          "preloadreq: the stub is test rcx,rcx; jz; mov rax,getter; jmp rax; mov rcx,counter; lock inc; xor eax,eax; ret (34 bytes)");
    Check(InstallPreloadRequestGuard(true), "preloadreq: a second install finds it in place");

    // a stub for a fake getter, run
    auto* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "preloadreq: test set-up, executable memory");
    if (!code) return;
    static volatile uint64_t counted = 0;
    PreloadRequestGuardTestBuildStub(code, &counted, reinterpret_cast<const uint8_t*>(&FakeWorldGetter));
    FlushInstructionCache(GetCurrentProcess(), code, 64);
    using Fn = void* (*)(void*);
    const auto stub = reinterpret_cast<Fn>(code);
    static uintptr_t actor[8];
    void* r = stub(actor);
    Check(r == reinterpret_cast<void*>(0x5678) && g_calls == 1 && g_lastArg == actor && counted == 0,
          "preloadreq: an actor: the game's getter runs with it and its result is returned, nothing counted");
    r = stub(nullptr);
    Check(r == nullptr && g_calls == 1 && counted == 1, "preloadreq: no actor: null without calling the getter, counted");
    r = stub(actor);
    Check(r == reinterpret_cast<void*>(0x5678) && g_calls == 2 && counted == 1, "preloadreq: an actor again: as before");
    VirtualFree(code, 0, MEM_RELEASE);
}

}  // namespace preloadreq
