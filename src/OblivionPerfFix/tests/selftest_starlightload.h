// StarlightLoadFix self-test (worker fix58sl, 2026-12-01; issue #58, S-095), included by selftest.cpp: the discovery on the
// mapped exe (build 19115871), fail-closed copies (one changed byte in the remove's queue, another program's entry jump at the
// start handler: not installed, nothing written, one log line), the install (entry jump with trampoline, the add call and the
// stop handler's tail jump redirected), then the hooks with fake game functions and a fake pawn: a stop that queues a record
// with no start on its way has the record taken off again; with a start on its way (until its visual is added, at most 30 s)
// the record stays; a stop that removes an entry, another pawn's start, switched off and a null pawn: the game's behaviour;
// the game's functions always run once with the same arguments. Review fix58slrev: the start handler's and the queue's
// patterns twice, the tail jump and the add call retargeted to another mod's code (F3); a hit-shader add (type -1) does not
// release a counted start (F1); only starts whose visual kind is 0 or not seen yet keep a record (F6). Worker fix58cast: the
// magic hit-shader part (trigger handler entry jump, the remove handler's stop call): discovery, install bytes, fail-closed
// (pattern twice, the stop call retargeted), and the hooks (by shader form id, any character).
#pragma once
namespace starlightload {

inline int g_stopCalls = 0, g_startCalls = 0, g_addCalls = 0;
inline bool g_hasEntry = false;      // the fake stop finds an entry (removes it) instead of queuing a record
inline uint64_t g_stopArgs[4];
inline uint64_t g_startArgs[2];
inline float g_startMag = 0, g_addMag = 0;
inline uint64_t g_addArgs[6];
inline int g_record = 0;             // the fake record object
inline int g_shaderTriggerCalls = 0;
inline uint64_t g_shaderTriggerArgs[4];

struct Fakes {
    static uint64_t Stop(void* pawn, int kind, uint8_t force, int type)
    {
        ++g_stopCalls;
        g_stopArgs[0] = reinterpret_cast<uint64_t>(pawn); g_stopArgs[1] = static_cast<uint64_t>(kind);
        g_stopArgs[2] = force; g_stopArgs[3] = static_cast<uint64_t>(type);
        if (pawn && !g_hasEntry) {  // the remove's queue: records[count++] = record
            auto* p = static_cast<uint8_t*>(pawn);
            int& n = *reinterpret_cast<int*>(p + 0xCE8);
            (*reinterpret_cast<void***>(p + 0xCE0))[n++] = &g_record;
        }
        return 0x55;
    }
    static void Start(void* msg, int type, float magnitude)
    {
        ++g_startCalls;
        g_startArgs[0] = reinterpret_cast<uint64_t>(msg); g_startArgs[1] = static_cast<uint64_t>(type);
        g_startMag = magnitude;
    }
    static uint64_t Add(void* pawn, void* cls, void* array, float magnitude, uint8_t a5, uint8_t a6, int type)
    {
        ++g_addCalls;
        g_addArgs[0] = reinterpret_cast<uint64_t>(pawn); g_addArgs[1] = reinterpret_cast<uint64_t>(cls);
        g_addArgs[2] = reinterpret_cast<uint64_t>(array); g_addArgs[3] = a5; g_addArgs[4] = a6;
        g_addArgs[5] = static_cast<uint64_t>(type);
        g_addMag = magnitude;
        return 0x66;
    }
    static void ShaderTrigger(void* msg, int form, int part, int a4)
    {
        ++g_shaderTriggerCalls;
        g_shaderTriggerArgs[0] = reinterpret_cast<uint64_t>(msg); g_shaderTriggerArgs[1] = static_cast<uint64_t>(form);
        g_shaderTriggerArgs[2] = static_cast<uint64_t>(part); g_shaderTriggerArgs[3] = static_cast<uint64_t>(a4);
    }
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const startAt = game.base + 0x4773A70;
    uint8_t* const queueAt = game.base + 0x48637C1;

    StarlightLoadFixInfo d{};
    const bool discovered = StarlightLoadFixDiscover(game, &d);
    Check(discovered, "starlight load: discovery finds the status-effect handlers, the stop, its queue and the add");
    if (discovered) {
        Check(d.startHandler == startAt && d.stopHandler == game.base + 0x4774690 && d.stopTail == game.base + 0x477470F &&
                  d.stop == game.base + 0x4773FD0,
              "starlight load: start handler exe+0x4773A70, stop handler 0x4774690 (tail jump 0x477470F to the stop 0x4773FD0)");
        Check(d.queue == queueAt && d.addSite == game.base + 0x477319B && d.add == game.base + 0x4773240 &&
                  d.addEnd == game.base + 0x4868860,
              "starlight load: queue exe+0x48637C1, add 0x4773240 called at 0x477319B, its end check 0x4868860");
        Check(d.shaderTrigger == game.base + 0x4775BA0 && d.shaderRemove == game.base + 0x476A410 &&
                  d.shaderStopCall == game.base + 0x476A4A4,
              "starlight load: hit-shader trigger handler exe+0x4775BA0, remove handler 0x476A410 (its stop call 0x476A4A4)");
    }

    uint8_t* const triggerAt = game.base + 0x4775BA0;
    uint8_t* const shaderStopAt = game.base + 0x476A4A4;
    uint8_t startBefore[8], tailBefore[5], siteBefore[5], triggerBefore[5], shaderStopBefore[5];
    memcpy(startBefore, startAt, 8);
    memcpy(tailBefore, game.base + 0x477470F, 5);
    memcpy(siteBefore, game.base + 0x477319B, 5);
    memcpy(triggerBefore, triggerAt, 5);
    memcpy(shaderStopBefore, shaderStopAt, 5);
    auto untouched = [&] {
        return memcmp(startAt, startBefore, 8) == 0 && memcmp(game.base + 0x477470F, tailBefore, 5) == 0 &&
               memcmp(game.base + 0x477319B, siteBefore, 5) == 0 && memcmp(triggerAt, triggerBefore, 5) == 0 &&
               memcmp(shaderStopAt, shaderStopBefore, 5) == 0;
    };
    {
        // the queue's record count offset E8 0C -> E0 0C (byte +11)
        const uint8_t orig[1] = {queueAt[11]}, changed[1] = {0xE0};
        const bool setUp = orig[0] == 0xE8 && WriteCode(queueAt + 11, changed);
        Check(setUp, "starlight load: test set-up, the queue's count offset changed");
        if (setUp) {
            StarlightLoadFixInfo x{};
            const bool found = StarlightLoadFixDiscover(game, &x);
            const bool refused = !ApplyStarlightLoadFix();
            WriteCode(queueAt + 11, orig);
            Check(!found && refused && untouched() && !StarlightLoadFixState(nullptr, nullptr) &&
                      LogContains("[starlight-load] the stop's queue for a later add not found: fix not installed"),
                  "starlight load: a changed queue: not installed, nothing written, one log line");
        }
    }
    {
        const uint8_t orig[1] = {startAt[0]}, changed[1] = {0xE9};
        const bool setUp = WriteCode(startAt, changed);
        Check(setUp, "starlight load: test set-up, the start handler's first byte changed to a jump");
        if (setUp) {
            StarlightLoadFixInfo x{};
            const bool found = StarlightLoadFixDiscover(game, &x);
            const bool refused = !ApplyStarlightLoadFix();
            const bool same = startAt[0] == 0xE9 && memcmp(startAt + 1, startBefore + 1, 7) == 0;
            WriteCode(startAt, orig);
            Check(!found && refused && same && memcmp(game.base + 0x477470F, tailBefore, 5) == 0 &&
                      memcmp(game.base + 0x477319B, siteBefore, 5) == 0 && !StarlightLoadFixState(nullptr, nullptr) &&
                      LogContains("[starlight-load] the status-effect start handler not found (changed by an update or by another mod): fix not installed"),
                  "starlight load: a jump at the start handler's entry (another mod's hook): not installed, nothing written, one log line");
        }
    }
    {
        // review F3: a pattern found twice (a copy of its bytes written into int3 padding of the mapped exe's .text, then
        // the padding put back): the start handler (46 bytes) and the remove's queue (59 bytes)
        uint8_t* pad = nullptr;
        for (uint8_t* p = game.text.begin; p + 80 <= game.text.end && !pad; p += 16) {
            size_t n = 0;
            while (n < 80 && p[n] == 0xCC) ++n;
            if (n == 80) pad = p + 8;
        }
        Check(pad != nullptr, "starlight load: test set-up, 80 bytes of int3 padding in .text");
        struct Twice { const uint8_t* src; size_t len; const char* line; const char* what; };
        const Twice cases[3] = {
            {startAt, 46, "[starlight-load] the status-effect start handler found more than once: fix not installed",
             "starlight load: the start handler's pattern twice: not installed, nothing written, one log line"},
            {queueAt, 59, "[starlight-load] the stop's queue for a later add found more than once: fix not installed",
             "starlight load: the queue's pattern twice: not installed, nothing written, one log line"},
            {triggerAt, 38, "[starlight-load] the magic hit-shader trigger handler found more than once: fix not installed",
             "starlight load: the hit-shader trigger handler's pattern twice: not installed, nothing written, one log line"}};
        for (const Twice& t : cases) {
            if (!pad) break;
            uint8_t padBefore[64];
            memcpy(padBefore, pad, t.len);
            const bool setUp = WriteCode(pad, std::span<const uint8_t>(t.src, t.len));
            Check(setUp, "starlight load: test set-up, a second copy of a pattern");
            if (!setUp) continue;
            StarlightLoadFixInfo x{};
            const bool found = StarlightLoadFixDiscover(game, &x);
            const bool refused = !ApplyStarlightLoadFix();
            WriteCode(pad, std::span<const uint8_t>(padBefore, t.len));
            Check(!found && refused && untouched() && !StarlightLoadFixState(nullptr, nullptr) && LogContains(t.line), t.what);
        }
    }
    {
        // review F3: another mod retargets the stop handler's tail jump, or the add call, to its own code
        uint8_t* const theirs = AllocNearGame(64);
        Check(theirs != nullptr, "starlight load: test set-up, another mod's code near the exe");
        struct Retarget { uint8_t* at; const char* line; const char* what; };
        const Retarget cases[3] = {
            {game.base + 0x477470F, "[starlight-load] the status-effect stop differs: fix not installed",
             "starlight load: the stop handler's tail jump retargeted by another mod: not installed, their jump left alone"},
            {game.base + 0x477319B, "[starlight-load] the visual's add differs: fix not installed",
             "starlight load: the add call retargeted by another mod: not installed, their call left alone"},
            {shaderStopAt, "[starlight-load] the hit-shader remove handler does not call the status-effect stop: fix not installed",
             "starlight load: the hit-shader remove handler's stop call retargeted by another mod: not installed, their call left alone"}};
        for (const Retarget& r : cases) {
            if (!theirs) break;
            uint8_t before[5], changed[5];
            memcpy(before, r.at, 5);
            memcpy(changed, r.at, 5);
            const int32_t rel = static_cast<int32_t>(theirs - (r.at + 5));
            memcpy(changed + 1, &rel, 4);
            const bool setUp = WriteCode(r.at, changed);
            Check(setUp, "starlight load: test set-up, a jump or call retargeted");
            if (!setUp) continue;
            StarlightLoadFixInfo x{};
            const bool found = StarlightLoadFixDiscover(game, &x);
            const bool refused = !ApplyStarlightLoadFix();
            const bool theirsKept = memcmp(r.at, changed, 5) == 0;
            WriteCode(r.at, before);
            Check(!found && refused && theirsKept && !StarlightLoadFixState(nullptr, nullptr) && LogContains(r.line), r.what);
        }
        if (theirs) FreeOwnCode(theirs);
    }
    Check(untouched(), "starlight load: the handlers and the add call are back as the exe has them");

    Check(ApplyStarlightLoadFix(), "starlight load fix installed");
    StarlightLoadFixInfo s{};
    StarlightLoadFixCounters c0{}, c{};
    if (!Installed(StarlightLoadFixState(&s, &c0), "StarlightLoadFix (a stop with nothing to stop not kept)")) return;
    auto rel = [](const uint8_t* at) { return at + 5 + *reinterpret_cast<const int32_t*>(at + 1); };
    Check(startAt[0] == 0xE9 && rel(startAt) == s.trampoline + 32 && startAt[5] == 0xCC && startAt[6] == 0xCC && startAt[7] == 0xCC,
          "starlight load: the start handler's entry jumps to the fix's stub (the rest of the 8 bytes int3)");
    Check(memcmp(s.trampoline, startBefore, 8) == 0 && *reinterpret_cast<uint8_t* const*>(s.trampoline + 8 + 6) == startAt + 8,
          "starlight load: the trampoline holds the handler's first 8 bytes and jumps back to exe+0x4773A78");
    Check(s.addSite[0] == 0xE8 && rel(s.addSite) == s.trampoline + 48 && s.stopTail[0] == 0xE9 && rel(s.stopTail) == s.trampoline + 64,
          "starlight load: the add call and the stop handler's tail jump go to the fix's stubs");
    Check(*reinterpret_cast<void* const*>(s.trampoline + 32 + 6) == s.startHook && *reinterpret_cast<void* const*>(s.trampoline + 48 + 6) == s.addHook &&
              *reinterpret_cast<void* const*>(s.trampoline + 64 + 6) == s.stopHook,
          "starlight load: the stubs jump to the three hooks");
    Check(triggerAt[0] == 0xE9 && rel(triggerAt) == s.trampoline + 112 && memcmp(s.shaderTrampoline, triggerBefore, 5) == 0 &&
              s.shaderTrampoline == s.trampoline + 80 && *reinterpret_cast<uint8_t* const*>(s.trampoline + 85 + 6) == triggerAt + 5,
          "starlight load: the hit-shader trigger handler's entry jumps to the fix's stub; its trampoline holds the 5 bytes and jumps back");
    Check(shaderStopAt[0] == 0xE8 && rel(shaderStopAt) == s.trampoline + 128 &&
              *reinterpret_cast<void* const*>(s.trampoline + 112 + 6) == s.shaderTriggerHook &&
              *reinterpret_cast<void* const*>(s.trampoline + 128 + 6) == s.shaderStopHook,
          "starlight load: the hit-shader remove handler's stop call and the trigger stub go to their hooks");
    Check(ApplyStarlightLoadFix() && LogContains("[starlight-load] fix already installed"), "starlight load: second installation finds the fix in place");

    // The hooks with fakes (the game's functions are not run here).
    StarlightLoadFixTestRedirect(reinterpret_cast<void*>(&Fakes::Start), reinterpret_cast<void*>(&Fakes::Add), reinterpret_cast<void*>(&Fakes::Stop),
                                 reinterpret_cast<void*>(&Fakes::ShaderTrigger));
    using StartHookFn = void (*)(void*, int, float);
    using AddHookFn = uint64_t (*)(void*, void*, void*, float, uint8_t, uint8_t, int);
    using StopHookFn = uint64_t (*)(void*, int, uint8_t, int);
    const auto start = reinterpret_cast<StartHookFn>(s.startHook);
    const auto add = reinterpret_cast<AddHookFn>(s.addHook);
    const auto stop = reinterpret_cast<StopHookFn>(s.stopHook);
    alignas(16) static uint8_t pawn[0xD00], other[0xD00];
    static void* records[8];
    *reinterpret_cast<void***>(pawn + 0xCE0) = records;
    *reinterpret_cast<int*>(pawn + 0xCEC) = 8;
    int& count = *reinterpret_cast<int*>(pawn + 0xCE8);
    void* msgPawn[2] = {nullptr, pawn};
    void* msgOther[2] = {nullptr, other};
    alignas(16) static uint8_t clsLight[0x40], clsInvis[0x40];  // a visual's class: its kind at +0x28
    *reinterpret_cast<int*>(clsLight + 0x28) = 0;
    *reinterpret_cast<int*>(clsInvis + 0x28) = 3;
    StarlightLoadFixTestResetKinds();
    auto counters = [&] { StarlightLoadFixState(nullptr, &c); };

    // a stop with nothing to stop, no start on its way: the record is taken off again
    uint64_t r = stop(pawn, 0, 1, 7);
    counters();
    Check(g_stopCalls == 1 && g_stopArgs[0] == reinterpret_cast<uint64_t>(pawn) && g_stopArgs[1] == 0 && g_stopArgs[2] == 1 &&
              g_stopArgs[3] == 7 && r == 0x55,
          "starlight load: the game's stop runs once with the same arguments, its result returned");
    Check(count == 0 && records[0] == nullptr && c.queued == c0.queued + 1 && c.dropped == c0.dropped + 1 && c.kept == c0.kept,
          "starlight load: a stop with nothing to stop and no start on its way: its record taken off (count back, slot cleared)");
    Check(LogContains("[starlight-load] a status-effect stop (type 7) found nothing to stop and no start of its type on its way: not kept for the next cast"),
          "starlight load: the event line names the type");

    // a start on its way: the record stays until the visual is added
    start(msgPawn, 7, 20.0f);
    Check(g_startCalls == 1 && g_startArgs[0] == reinterpret_cast<uint64_t>(msgPawn) && g_startArgs[1] == 7 && g_startMag == 20.0f,
          "starlight load: the game's start handler runs once with the same arguments");
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 1 && records[0] == &g_record && c.kept == c0.kept + 1 && c.dropped == c0.dropped + 1,
          "starlight load: a stop while a start is on its way: the record stays (it cancels that start, as in the game)");
    count = 0;
    records[0] = nullptr;
    r = add(pawn, clsLight, reinterpret_cast<void*>(0x22), 20.0f, 1, 0, 7);
    Check(g_addCalls == 1 && r == 0x66 && g_addArgs[0] == reinterpret_cast<uint64_t>(pawn) && g_addArgs[1] == reinterpret_cast<uint64_t>(clsLight) && g_addArgs[2] == 0x22 &&
              g_addArgs[3] == 1 && g_addArgs[4] == 0 && g_addArgs[5] == 7 && g_addMag == 20.0f,
          "starlight load: the game's add runs once with the same arguments, its result returned");
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 2, "starlight load: after the visual is added, a stop with nothing to stop is not kept again");

    // a stop that finds an entry: the game's stop only
    g_hasEntry = true;
    stop(pawn, 0, 0, 7);
    counters();
    Check(g_stopCalls == 4 && count == 0 && c.queued == c0.queued + 3 && c.dropped == c0.dropped + 2 && c.kept == c0.kept + 1,
          "starlight load: a stop that removes an entry: nothing more");
    g_hasEntry = false;

    // another pawn's start does not keep this pawn's record
    start(msgOther, 7, 20.0f);
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 3, "starlight load: another pawn's start on its way: this pawn's record taken off");
    add(other, clsLight, nullptr, 0, 0, 0, 7);

    // switched off: the game's behaviour
    SetStarlightLoadFixEnabled(false);
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 1 && records[0] == &g_record && c.dropped == c0.dropped + 3, "starlight load: switched off: the record stays");
    SetStarlightLoadFixEnabled(true);
    count = 0;
    records[0] = nullptr;

    // a start whose visual never arrives counts for 30 s
    StarlightLoadFixTestNow(1000000);
    start(msgPawn, 7, 20.0f);
    StarlightLoadFixTestNow(1000000 + 29999);
    stop(pawn, 0, 0, 7);
    Check(count == 1, "starlight load: a start 29.999 s ago with no visual yet: still on its way, the record stays");
    count = 0;
    records[0] = nullptr;
    StarlightLoadFixTestNow(1000000 + 30000);
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 4, "starlight load: a start 30 s ago with no visual: no longer on its way, record taken off");
    StarlightLoadFixTestNow(0);

    // a null pawn (the handler's class check failed): the game's stop only
    const int before = g_stopCalls;
    stop(nullptr, 0, 0, 7);
    counters();
    Check(g_stopCalls == before + 1 && c.dropped == c0.dropped + 4, "starlight load: no pawn: the game's stop only");

    // review F1: a magic hit-shader visual (type -1, no start handler before it) does not release a counted start
    start(msgPawn, 7, 20.0f);
    r = add(pawn, clsLight, nullptr, 0.0f, 0, 0, -1);
    stop(pawn, 0, 0, 7);
    counters();
    Check(r == 0x66 && count == 1 && c.kept == c0.kept + 3 && c.shaderAdds == c0.shaderAdds + 1,
          "starlight load: a hit-shader visual added (type -1) while a Light start is on its way: the record stays");
    count = 0;
    records[0] = nullptr;
    add(pawn, clsLight, nullptr, 20.0f, 0, 0, 7);
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 5, "starlight load: then the Light visual added: released, the next stray record taken off");

    // review F6: only starts whose visual can consume a record (kind 0, or a kind not seen yet) keep it; review fix58rev2 N1:
    // and only a start of the stop's own type (an overtake stop is its own start's)
    StarlightLoadFixTestResetKinds();
    start(msgPawn, 6, 0.0f);
    stop(pawn, 0, 0, 6);
    counters();
    Check(count == 1 && c.kept == c0.kept + 4, "starlight load: a start of the stop's type, its kind not known yet, on its way: the record stays");
    count = 0;
    records[0] = nullptr;
    stop(pawn, 0, 0, 7);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 6, "starlight load: only a start of another type on its way (N1): the record is taken off");
    add(pawn, clsInvis, nullptr, 0.0f, 0, 0, 6);  // learns kind 3 for type 6, releases that start
    start(msgPawn, 6, 0.0f);
    stop(pawn, 0, 0, 6);
    counters();
    Check(count == 0 && c.dropped == c0.dropped + 7,
          "starlight load: a start of the stop's type with a visual of another kind on its way: its add cannot consume the record, taken off");
    add(pawn, clsInvis, nullptr, 0.0f, 0, 0, 6);
    add(pawn, clsLight, nullptr, 20.0f, 0, 0, 7);  // learns kind 0 for type 7 (nothing on its way to release)
    start(msgPawn, 7, 20.0f);
    stop(pawn, 0, 0, 7);
    Check(count == 1, "starlight load: a start of the stop's kind-0 type on its way: the record stays");
    count = 0;
    records[0] = nullptr;
    add(pawn, clsLight, nullptr, 20.0f, 0, 0, 7);
    start(msgPawn, 99, 0.0f);  // a type outside 0..15: its own bucket
    stop(pawn, 0, 0, 99);
    Check(count == 1, "starlight load: a start of an unusual type on its way, a stop of an unusual type: the record stays");
    count = 0;
    records[0] = nullptr;
    stop(pawn, 0, 0, 7);
    Check(count == 0, "starlight load: a start of an unusual type on its way, a Light stop: taken off (N1)");
    add(pawn, clsInvis, nullptr, 0.0f, 0, 0, 99);

    // review fix58setrev R4: a full table (64 pawns with a start on their way, a 65th start finds no slot): every pawn counts as
    // having a start on its way for 30 s, so a stray record stays (stock); after 30 s it is taken off again
    {
        const uint64_t t0 = 5000000000ull;  // far beyond the real tick count: nothing of this case counts once the test clock is reset
        StarlightLoadFixTestNow(t0);
        static uint8_t fakePawns[65][16];
        void* msgFake[65][2];
        for (int k = 0; k < 65; ++k) {
            msgFake[k][0] = nullptr;
            msgFake[k][1] = fakePawns[k];
            start(msgFake[k], 7, 20.0f);
        }
        stop(pawn, 0, 0, 7);
        Check(count == 1, "starlight load: a full table (65 starts for 64 slots): every pawn counts as on its way, the record stays");
        count = 0;
        records[0] = nullptr;
        StarlightLoadFixTestNow(t0 + 30000);
        stop(pawn, 0, 0, 7);
        Check(count == 0, "starlight load: 30 s after the table was full: no start on its way any more, record taken off");
        StarlightLoadFixTestNow(0);
    }

    // fix58cast: magic hit shaders (records of a shader's form id, from the remove handler's stop; by form id, any character)
    {
        using TriggerHookFn = void (*)(void*, int, int, int);
        const auto trigger = reinterpret_cast<TriggerHookFn>(s.shaderTriggerHook);
        const auto shaderStop = reinterpret_cast<StopHookFn>(s.shaderStopHook);
        constexpr int kForm = 0x185EFE, kOther = 0x1234;
        alignas(16) static uint8_t clsShader[0x40], clsOther[0x40];
        *reinterpret_cast<int*>(clsShader + 0x28) = kForm;
        *reinterpret_cast<int*>(clsOther + 0x28) = kOther;
        count = 0;
        records[0] = nullptr;
        const int stopsBefore = g_stopCalls;
        r = shaderStop(pawn, kForm, 0, -1);
        counters();
        Check(g_stopCalls == stopsBefore + 1 && g_stopArgs[1] == static_cast<uint64_t>(kForm) && g_stopArgs[2] == 0 &&
                  g_stopArgs[3] == static_cast<uint64_t>(-1) && r == 0x55 && count == 0 && records[0] == nullptr &&
                  c.shaderQueued == c0.shaderQueued + 1 && c.shaderDropped == c0.shaderDropped + 1,
              "starlight load: a hit shader's stop with nothing to stop and none of it on its way: the game's stop once, its record taken off");
        Check(LogContains("[starlight-load] a magic hit shader's stop (form 00185EFE) found nothing to stop and none of it on its way: not kept"),
              "starlight load: the hit-shader event line names the form");
        trigger(msgPawn, kForm, 0, 7);
        Check(g_shaderTriggerCalls == 1 && g_shaderTriggerArgs[0] == reinterpret_cast<uint64_t>(msgPawn) &&
                  g_shaderTriggerArgs[1] == static_cast<uint64_t>(kForm) && g_shaderTriggerArgs[2] == 0 && g_shaderTriggerArgs[3] == 7,
              "starlight load: the game's hit-shader trigger handler runs once with the same arguments");
        shaderStop(pawn, kForm, 1, -1);
        counters();
        Check(count == 1 && records[0] == &g_record && c.shaderKept == c0.shaderKept + 1,
              "starlight load: a hit shader's stop while that shader is on its way: the record stays (it cancels that add, as in the game)");
        count = 0;
        records[0] = nullptr;
        stop(pawn, 0, 0, 7);
        counters();
        Check(count == 0, "starlight load: a hit shader on its way does not keep a status-effect record");
        add(other, clsShader, nullptr, 0.0f, 0, 0, -1);  // its add (on another actor: the part actor case) releases it
        shaderStop(pawn, kForm, 0, -1);
        counters();
        Check(count == 0 && c.shaderDropped == c0.shaderDropped + 2,
              "starlight load: after that shader's add (on any actor), a stop with nothing to stop is not kept");
        trigger(msgPawn, kOther, 0, 0);
        shaderStop(pawn, kForm, 0, -1);
        counters();
        Check(count == 0 && c.shaderDropped == c0.shaderDropped + 3, "starlight load: another shader on its way: this shader's record taken off");
        add(pawn, clsOther, nullptr, 0.0f, 0, 0, -1);
        g_hasEntry = true;
        shaderStop(pawn, kForm, 0, -1);
        counters();
        Check(count == 0 && c.shaderQueued == c0.shaderQueued + 4 && c.shaderDropped == c0.shaderDropped + 3,
              "starlight load: a hit shader's stop that removes an entry: nothing more");
        g_hasEntry = false;
        SetStarlightLoadFixEnabled(false);
        shaderStop(pawn, kForm, 0, -1);
        Check(count == 1 && records[0] == &g_record, "starlight load: switched off: the hit shader's record stays");
        SetStarlightLoadFixEnabled(true);
        count = 0;
        records[0] = nullptr;
        StarlightLoadFixTestNow(7000000000ull);
        trigger(msgPawn, kForm, 0, 0);
        StarlightLoadFixTestNow(7000000000ull + 29999);
        shaderStop(pawn, kForm, 0, -1);
        Check(count == 1, "starlight load: a hit shader triggered 29.999 s ago and not added: still on its way, the record stays");
        count = 0;
        records[0] = nullptr;
        StarlightLoadFixTestNow(7000000000ull + 30000);
        shaderStop(pawn, kForm, 0, -1);
        Check(count == 0, "starlight load: a hit shader triggered 30 s ago and not added: no longer on its way, record taken off");
        StarlightLoadFixTestNow(0);
        // the type -1 add of a counted Light start still does not release that start (review F1, unchanged)
        start(msgPawn, 7, 20.0f);
        add(pawn, clsShader, nullptr, 0.0f, 0, 0, -1);
        stop(pawn, 0, 0, 7);
        Check(count == 1, "starlight load: a hit-shader add still does not release a counted Light start");
        count = 0;
        records[0] = nullptr;
        add(pawn, clsLight, nullptr, 20.0f, 0, 0, 7);
    }

    LogStarlightLoadFixStats();
    Check(LogContains("[starlight-load] status-effect stops that found nothing to stop: ") && LogContains("hit-shader visuals: see the hit-shader line)"),
          "starlight load: the stats line");
    Check(LogContains("[starlight-load] magic hit-shader stops that found nothing to stop: "), "starlight load: the hit-shader stats line");
}

}  // namespace starlightload
