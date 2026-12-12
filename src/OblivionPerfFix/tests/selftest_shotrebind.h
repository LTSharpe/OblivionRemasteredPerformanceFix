// MenuShotRebindFix self-test (worker shotlistener 2026-12-11), included by selftest.cpp:
//  - the sites by pattern on the mapped exe: the screenshot service's request (its AddUObject call), the callback its method
//    pointer names (whose Remove is on the same engine delegate the request binds to); on build 19115871 at the known
//    addresses;
//  - the hook with fake game functions: on, the binding in the service's +0x3A8 is removed from the engine delegate before
//    the game's AddUObject (whose result is passed through); handle 0 and another delegate untouched; inside a broadcast
//    (lock count set) nothing removed but the handle noted; off, the orphaned handles are noted (at most 16, no repeats) and
//    removed at the first request once on, each once.
#pragma once

namespace shotrebind_test {
struct Call { void* delegate; uint64_t handle; };
inline Call srCalls[32];
inline int srCallCount = 0;
inline int srAddCalls = 0;
inline bool SrFakeRemove(void* delegate, uint64_t handle)
{
    if (srCallCount < 32) srCalls[srCallCount] = {delegate, handle};
    ++srCallCount;
    return handle < 1000;  // "still bound"
}
inline uint64_t srNext = 500;
inline uint64_t* SrFakeAdd(void*, uint64_t* out, void*, void*)
{
    ++srAddCalls;
    *out = ++srNext;
    return out;
}
}  // namespace shotrebind_test

static void ShotRebindRun(const GameModule& game)
{
    {
        MenuShotRebindSites s{};
        const char* why = MenuShotRebindDiscover(game, &s);
        Check(why == nullptr, "MenuShotRebindFix: the screenshot service's request, its AddUObject call, the callback and its Remove found by pattern");
        if (why) printf("    missing: %s\n", why);
        if (!why) {
            Check(s.addCall[0] == 0xE8 && s.addCall == s.request + 0x7A, "MenuShotRebindFix: the redirected site is an E8 call at request +0x7A");
            if (game.timeDateStamp == 0xF19077A4u)
                Check(s.request - game.base == 0x48CA6F0 && s.addCall - game.base == 0x48CA76A && s.callback - game.base == 0x48C2AF0 &&
                          s.remove - game.base == 0xE01FC0 && s.engineDelegate - game.base == 0x8E50A28,
                      "MenuShotRebindFix: build 19115871's request exe+0x48CA6F0 (AddUObject call exe+0x48CA76A), callback exe+0x48C2AF0, "
                      "Remove exe+0xE01FC0, engine delegate exe+0x8E50A28");
        }
    }
    {
        using shotrebind_test::srCalls; using shotrebind_test::srCallCount; using shotrebind_test::srAddCalls;
        using shotrebind_test::SrFakeRemove; using shotrebind_test::SrFakeAdd;
        alignas(8) static uint8_t engine[0x18] = {}, other[0x18] = {}, svc[0x3B0] = {};
        auto setHandle = [&](uint64_t h) { *reinterpret_cast<uint64_t*>(svc + 0x3A8) = h; };
        auto setLock = [&](int32_t n) { *reinterpret_cast<int32_t*>(engine + 0x14) = n; };
        auto reset = [&](bool on) {
            MenuShotRebindTestSetup(reinterpret_cast<void*>(&SrFakeAdd), reinterpret_cast<void*>(&SrFakeRemove), engine, on);
            srCallCount = 0; srAddCalls = 0; setLock(0);
        };
        uint64_t out = 0;
        // On: the pending binding removed first, then the game's Add, its result passed through.
        reset(true);
        setHandle(42);
        uint64_t* const r = MenuShotRebindTestAdd(engine, &out, svc, nullptr);
        const bool onOk = r == &out && out == shotrebind_test::srNext && srAddCalls == 1 && srCallCount == 1 &&
                          srCalls[0].delegate == engine && srCalls[0].handle == 42;
        // Handle 0 (the first request of a session), another delegate: no Remove.
        reset(true);
        setHandle(0);
        MenuShotRebindTestAdd(engine, &out, svc, nullptr);
        const bool zeroOk = srCallCount == 0 && srAddCalls == 1;
        reset(true);
        setHandle(42);
        MenuShotRebindTestAdd(other, &out, svc, nullptr);
        const bool otherOk = srCallCount == 0 && srAddCalls == 1;
        Check(onOk && zeroOk && otherOk, "MenuShotRebindFix hook: on, the binding in +0x3A8 removed from the engine delegate before the "
                                         "game's AddUObject (result passed through); handle 0 or another delegate: no Remove");
        // Inside a broadcast: nothing removed, the handle noted for the next request.
        reset(true);
        setLock(1);
        setHandle(43);
        MenuShotRebindTestAdd(engine, &out, svc, nullptr);
        const bool lockedOk = srCallCount == 0 && srAddCalls == 1 && MenuShotRebindTestNoted() == 1;
        setLock(0);
        setHandle(44);
        MenuShotRebindTestAdd(engine, &out, svc, nullptr);
        const bool afterLock = srCallCount == 2 && srCalls[0].handle == 44 && srCalls[1].handle == 43 && MenuShotRebindTestNoted() == 0;
        Check(lockedOk && afterLock, "MenuShotRebindFix hook: inside a broadcast nothing removed (noted); the next request removes it");
        // Off: noted (no repeats, at most 16, oldest dropped), nothing removed; once on, each removed once.
        reset(false);
        for (uint64_t h = 1; h <= 20; ++h) {
            setHandle(h);
            MenuShotRebindTestAdd(engine, &out, svc, nullptr);
            MenuShotRebindTestAdd(engine, &out, svc, nullptr);  // the same +0x3A8 twice: noted once
        }
        const bool offOk = srCallCount == 0 && srAddCalls == 40 && MenuShotRebindTestNoted() == 16;
        MenuShotRebindTestSwitch(true);
        setHandle(20);
        MenuShotRebindTestAdd(engine, &out, svc, nullptr);
        bool each = srCallCount == 16 && srCalls[0].handle == 20;
        for (int i = 1; i < srCallCount && i < 32; ++i) each = each && srCalls[i].handle == static_cast<uint64_t>(4 + i);
        Check(offOk && each && MenuShotRebindTestNoted() == 0,
              "MenuShotRebindFix hook: off, orphaned handles noted (no repeats, 16 at most); on again, each removed once at the next request");
        MenuShotRebindTestSetup(nullptr, nullptr, nullptr, false);
    }
}
