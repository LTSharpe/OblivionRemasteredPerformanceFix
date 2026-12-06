// TaskMapReadGuard self-test (S-109), included by selftest.cpp: discovery on the mapped exe (build 19115871: two copies of
// the task map template, five sites each); fail closed when a site changed, when a copy call's target is not the game's
// NiPointer assignment, and once game code runs; the install (calls -> thunks, block starts -> stubs, the rest of each
// block unchanged; thunk and stub bytes as built; unwind info registered for every stub). Then both copies' own
// first-step functions (exe+0x67E0FA0, 64-bit keys; exe+0x6925810, 32-bit keys) run on fakes (a map with a fake key
// vtable, buckets, nodes, counting task objects), stock first and guarded after the install: no race = the same end
// state; the race (the node marked and retired between its validation and the copy, simulated in the key copy the
// function makes just before the task copy) = stock adds and drops a reference on the retired node and "deletes" it (the
// crash of S-109), guarded leaves it alone and returns the next node's task with the same references.
// Every inline block of both copies (found, next, GetAt) runs through a small entry/exit thunk, the game's own block
// bytes next to a stub built for it: unmarked = identical end states, marked = stock takes the retired link, the stub
// leaves the holder. A stack walk from inside a stub's call reaches the stub and the frame above it (unwind info). The
// replace guard on its own: unmarked = the game's assignment, marked = no write.
#pragma once
namespace taskguard {

// a counting "task" (NiRefObject: vtable +0, refcount +8)
struct FakeObj {
    void** vtbl;
    volatile long ref;
    int deletes;
};
static void __fastcall FakeDelete(FakeObj* self, int) { ++self->deletes; }
static void* g_objVtbl[4] = {reinterpret_cast<void*>(&FakeDelete), nullptr, nullptr, nullptr};

// a map node {key, task NiPointer, next | mark}
struct FakeNode {
    int64_t key;
    FakeObj* task;
    uintptr_t next;
};

// the map (vtable +0, buckets +0x18) and the iterator the first-step function works on (rbx)
struct FakeMap {
    void** vtbl;
    uint64_t pad[2];
    uintptr_t* buckets;
    // the race, done once inside the first key copy: the node marked, its task released, node+8 = a retired node
    FakeNode* raceNode = nullptr;
    FakeNode* raceNewHead = nullptr;
    FakeObj* raceRetired = nullptr;
    int copies = 0;
};
static void Race(FakeMap* m)
{
    if (m->copies++ == 0 && m->raceNode) {
        FakeNode* n = m->raceNode;
        n->next |= 1;                                    // remove: mark
        m->buckets[0] = reinterpret_cast<uintptr_t>(m->raceNewHead);  // unlink
        _InterlockedDecrement(&n->task->ref);            // retire: release the task (the map's reference)
        n->task = m->raceRetired;                        // retire: node+8 = the remover's retired-list link
    }
}
static void __fastcall KeyDestroy(FakeMap*, int64_t) {}
static int64_t __fastcall KeyCopy(FakeMap* m, int64_t key)
{
    Race(m);
    return key;
}
static void __fastcall KeyDestroy32(FakeMap*, int) {}
static int __fastcall KeyCopy32(FakeMap* m, int key)
{
    Race(m);
    return key;
}
static void* g_mapVtbl[0x60 / 8] = {};
static void* g_mapVtbl32[0x60 / 8] = {};
struct FakeIter {
    FakeMap* map;      // +0
    uint64_t* out8;    // +8 (cleared at a failed step)
    uint64_t* hazard;  // +0x10
    uint64_t* out18;   // +0x18
    uintptr_t* bucket; // +0x20
    uintptr_t cur;     // +0x28 (GetAt's node, the next-step function's following node)
    uintptr_t found;   // +0x30 (the next-step function's found node)
};

struct World {
    FakeMap map;
    uintptr_t buckets[2];
    uint64_t hazard = 0, o8 = 0, o18 = 0;
    FakeIter it{};
    FakeNode n1{}, n2{};
    FakeObj t1{}, t2{}, h0{}, r{};
    FakeObj* holder = nullptr;
    int64_t key = 0;
};
static void Setup(World& w, bool race, bool keys32 = false)
{
    for (FakeObj* o : {&w.t1, &w.t2, &w.h0, &w.r}) { o->vtbl = g_objVtbl; o->ref = 1; o->deletes = 0; }
    w.r.ref = 0;  // the retired node "R": its link is 0 (the end of its thread's retired list), read as a refcount
    w.n1 = {0x0200000400000011, &w.t1, 0};
    w.n2 = {0x0200000400000022, &w.t2, 0};
    w.map.vtbl = keys32 ? g_mapVtbl32 : g_mapVtbl;
    w.map.buckets = w.buckets;
    w.buckets[0] = reinterpret_cast<uintptr_t>(&w.n1);
    w.buckets[1] = 0;
    w.map.raceNode = race ? &w.n1 : nullptr;
    w.map.raceNewHead = &w.n2;
    w.map.raceRetired = &w.r;
    w.map.copies = 0;
    w.it = FakeIter{&w.map, &w.o8, &w.hazard, &w.o18, nullptr, 0, 0};
    w.holder = &w.h0;  // the holder owns one reference of h0
    w.key = 0x77;
}
static int64_t KeyOf(const FakeNode& n, bool keys32) { return keys32 ? (n.key & 0xFFFFFFFF) : n.key; }
// the state that matters after a step: the holder, every refcount and delete count, the key, the hazard pointer
static bool Same(const World& a, const World& b)
{
    auto idx = [](const World& w, const FakeObj* o) {
        return o == &w.t1 ? 1 : o == &w.t2 ? 2 : o == &w.h0 ? 3 : o == &w.r ? 4 : o ? 9 : 0;
    };
    return idx(a, a.holder) == idx(b, b.holder) && a.t1.ref == b.t1.ref && a.t2.ref == b.t2.ref && a.h0.ref == b.h0.ref &&
           a.r.ref == b.r.ref && a.t1.deletes == b.t1.deletes && a.t2.deletes == b.t2.deletes && a.h0.deletes == b.h0.deletes &&
           a.r.deletes == b.r.deletes && a.key == b.key && (a.hazard == 0) == (b.hazard == 0);
}

using FirstStepFn = bool (*)(FakeIter* it, uint32_t bucket, int64_t* key, FakeObj** holder);
using EntryFn = void (*)(FakeIter* it, FakeObj** holder, const void* code);

// a stub's call target that records a stack walk from inside the stub's call (unwind check)
static USHORT g_walkN = 0;
static void* g_walk[16] = {};
// (RtlLookupFunctionEntry / RtlVirtualUnwind frame by frame, as the crash record's stack walk does)
static int g_walkTable = -1;  // the frame whose function entry was found in a dynamic table (not an image)
static void** __fastcall CaptureWalk(void** holder, void* const*, uint32_t)
{
    CONTEXT c{};
    RtlCaptureContext(&c);
    g_walkN = 0;
    g_walkTable = -1;
    const auto* const self = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    for (int f = 0; f < 4 && c.Rip; ++f) {
        g_walk[g_walkN++] = reinterpret_cast<void*>(c.Rip);
        DWORD64 image = 0;
        const PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
        if (!fe) break;  // only frames with unwind info (a leaf frame is not expected here)
        if (image != reinterpret_cast<DWORD64>(self)) g_walkTable = f;
        void* handlerData = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, fe, &c, &handlerData, &establisher, nullptr);
    }
    return holder;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    g_mapVtbl[0x48 / 8] = reinterpret_cast<void*>(&KeyDestroy);
    g_mapVtbl[0x50 / 8] = reinterpret_cast<void*>(&KeyCopy);
    g_mapVtbl32[0x48 / 8] = reinterpret_cast<void*>(&KeyDestroy32);
    g_mapVtbl32[0x50 / 8] = reinterpret_cast<void*>(&KeyCopy32);
    TaskMapGuardInfo d{};
    const bool found = TaskMapGuardDiscover(game, &d);
    const bool known = game.timeDateStamp == 0xF19077A4u;  // build 19115871: addresses known, the game's code may run
    Check(found && d.copies >= 1, "taskguard: the task maps' copy sites found");
    if (!found) return;
    if (known)
        Check(d.copies == 2 && d.callSite[0] == game.base + 0x67E105E && d.blockFound[0] == game.base + 0x67E1138 &&
                  d.blockNext[0] == game.base + 0x67E11C7 && d.blockGetAt[0] == game.base + 0x67425BB &&
                  d.replaceSite[0] == game.base + 0x67488C8 && d.callSite[1] == game.base + 0x69258CB &&
                  d.blockFound[1] == game.base + 0x69259D7 && d.blockNext[1] == game.base + 0x6925A65 &&
                  d.blockGetAt[1] == game.base + 0x6925739 && d.replaceSite[1] == game.base + 0x69266A6 &&
                  d.assign == game.base + 0x65EF040,
              "taskguard: 2 copies: exe+0x67E105E / 0x67E1138 / 0x67E11C7 / 0x67425BB / 0x67488C8 and exe+0x69258CB / "
              "0x69259D7 / 0x6925A65 / 0x6925739 / 0x69266A6, assignment exe+0x65EF040");
    // the game's bytes before the install, per copy
    constexpr int kC = TaskMapGuardInfo::kMaxCopies;
    uint8_t blockFound[kC][0x3F], blockNext[kC][0x3F], blockGetAt[kC][0x3D], call[kC][5], repl[kC][5];
    for (int i = 0; i < d.copies; ++i) {
        memcpy(blockFound[i], d.blockFound[i], 0x3F);
        memcpy(blockNext[i], d.blockNext[i], 0x3F);
        memcpy(blockGetAt[i], d.blockGetAt[i], 0x3D);
        memcpy(call[i], d.callSite[i], 5);
        memcpy(repl[i], d.replaceSite[i], 5);
    }
    // one site changed (another mod's jump, an update): not installed, nothing written; a next block and a GetAt block
    for (uint8_t* const at : {d.blockNext[d.copies - 1] + 0x10, d.blockGetAt[d.copies - 1] + 0x10}) {
        const uint8_t orig[1] = {at[0]}, changed[1] = {static_cast<uint8_t>(orig[0] ^ 0x01)};
        const bool setUp = WriteCode(at, changed);
        Check(setUp, "taskguard: test set-up, one inline copy changed");
        if (setUp) {
            TaskMapGuardInfo x{};
            const bool again = TaskMapGuardDiscover(game, &x);
            const bool refused = !InstallTaskMapReadGuard(true);
            WriteCode(at, orig);
            Check(!again && refused && !TaskMapGuardState(nullptr, nullptr) && memcmp(d.callSite[0], call[0], 5) == 0 &&
                      memcmp(d.blockFound[0], blockFound[0], 0x3F) == 0 && memcmp(d.replaceSite[0], repl[0], 5) == 0 &&
                      LogContains("[taskguard] the task map's copy sites not found") &&
                      LogContains("[taskguard] code not found: TaskMapReadGuard not installed"),
                  "taskguard: one copy site changed: not installed, nothing written, one log line");
        }
    }
    {  // the copy call's target is not the game's assignment
        const uint8_t orig[1] = {d.assign[0x13]}, changed[1] = {0x90};
        const bool setUp = WriteCode(d.assign + 0x13, changed);
        if (setUp) {
            TaskMapGuardInfo x{};
            const bool again = TaskMapGuardDiscover(game, &x);
            WriteCode(d.assign + 0x13, orig);
            Check(!again && LogContains("[taskguard] the task map's copy call does not go to the game's NiPointer assignment"),
                  "taskguard: a changed assignment: not found, one log line");
        }
    }
    Check(!InstallTaskMapReadGuard(false) && !TaskMapGuardState(nullptr, nullptr),
          "taskguard: not installed once game code runs (start-up only)");
    {  // a stub's unwind info: the game function's own codes, prolog size 0, every CodeOffset 0
        uint8_t ui[64] = {};
        const size_t n = TaskMapStubUnwind(game.base, d.blockFound[0], ui, sizeof ui);
        const RUNTIME_FUNCTION* const f = TaskMapGameFunction(game.base, d.blockFound[0]);
        const uint8_t* const g = f ? game.base + f->UnwindData : nullptr;
        bool codes = n >= 4 && g && n == 4 + 2 * static_cast<size_t>((g[2] + 1) & ~1) && ui[0] == g[0] && ui[1] == 0 &&
                     ui[2] == g[2] && ui[3] == g[3];
        // the same codes; a slot's first byte is either the same (a data slot) or 0 (a code's CodeOffset), and the first
        // slot's is 0
        for (size_t k = 0; codes && k < g[2]; ++k)
            codes = ui[5 + 2 * k] == g[5 + 2 * k] && (ui[4 + 2 * k] == g[4 + 2 * k] || ui[4 + 2 * k] == 0);
        Check(codes && g[2] && ui[4] == 0 && f == TaskMapGameFunction(game.base, d.blockNext[0]) &&
                  (!known || f->BeginAddress == 0x67E10B0),
              "taskguard: stub unwind info = the next-step function's own unwind codes, prolog size 0, CodeOffsets 0");
    }

    // ---- both copies' first-step functions on fakes, stock (before the install) ----
    const uint32_t firstRva[kC] = {0x67E0FA0, 0x6925810};
    World s0[kC], s1[kC];
    bool r0[kC] = {}, r1[kC] = {};
    if (known)
        for (int i = 0; i < d.copies; ++i) {
            const bool k32 = i == 1;
            const auto firstStep = reinterpret_cast<FirstStepFn>(game.base + firstRva[i]);
            Setup(s0[i], false, k32);
            r0[i] = firstStep(&s0[i].it, 0, &s0[i].key, &s0[i].holder);
            Check(r0[i] && s0[i].holder == &s0[i].t1 && s0[i].t1.ref == 2 && s0[i].h0.ref == 0 && s0[i].h0.deletes == 1 &&
                      s0[i].key == KeyOf(s0[i].n1, k32) && s0[i].hazard == 0,  // the step clears its hazard pointer
                  k32 ? "taskguard: stock first step, 32-bit keys (control): the head's task copied, the old one released"
                      : "taskguard: stock first step (control): the head's task copied, the old one released");
            Setup(s1[i], true, k32);
            r1[i] = firstStep(&s1[i].it, 0, &s1[i].key, &s1[i].holder);
            Check(r1[i] && s1[i].holder == &s1[i].t2 && s1[i].t2.ref == 2 && s1[i].r.deletes == 1 && s1[i].r.ref == 0 &&
                      s1[i].key == KeyOf(s1[i].n2, k32),
                  k32 ? "taskguard: stock first step with the race, 32-bit keys (control): the retired node taken for a task, "
                        "released, \"deleted\" (S-109)"
                      : "taskguard: stock first step with the race (control): the retired node taken for a task, released, "
                        "\"deleted\" (S-109)");
        }

    // ---- install ----
    Check(InstallTaskMapReadGuard(true), "task map read guard installed");
    TaskMapGuardInfo s{};
    int64_t skips0 = 0;
    if (!Installed(TaskMapGuardState(&s, &skips0), "TaskMapReadGuard (task map copy sites)")) return;
    const void* const fn = reinterpret_cast<const void*>(&TaskMapAssignIfLive);
    const void* const fnReplace = reinterpret_cast<const void*>(&TaskMapReplaceIfLive);
    bool bytesOk = true, restOk = true, unwindOk = s.unwindStubs == 3 * s.copies;
    auto target = [](const uint8_t* at) { return at + 5 + *reinterpret_cast<const int32_t*>(at + 1); };
    for (int i = 0; i < s.copies; ++i) {
        const uint32_t site = static_cast<uint32_t>(TaskMapGuardInfo::kSitesPerCopy * i);
        bytesOk &= s.callSite[i][0] == 0xE8 && target(s.callSite[i]) == s.thunk[i];
        bytesOk &= s.replaceSite[i][0] == 0xE8 && target(s.replaceSite[i]) == s.thunkReplace[i];
        bytesOk &= s.blockFound[i][0] == 0xE9 && target(s.blockFound[i]) == s.stubFound[i];
        bytesOk &= s.blockNext[i][0] == 0xE9 && target(s.blockNext[i]) == s.stubNext[i];
        bytesOk &= s.blockGetAt[i][0] == 0xE9 && target(s.blockGetAt[i]) == s.stubGetAt[i];
        uint8_t want[64];
        size_t n = TaskMapBuildCallThunk(want, site, fn);
        bytesOk &= n == 20 && memcmp(s.thunk[i], want, n) == 0;
        n = TaskMapBuildCallThunk(want, site + 4, fnReplace);
        bytesOk &= n == 20 && memcmp(s.thunkReplace[i], want, n) == 0;
        uint8_t* const stubs[3] = {s.stubFound[i], s.stubNext[i], s.stubGetAt[i]};
        const uint8_t* const backs[3] = {s.blockFound[i] + 0x3F, s.blockNext[i] + 0x3F, s.blockGetAt[i] + 0x3D};
        for (int k = 0; k < 3; ++k) {
            n = TaskMapBuildBlockStub(want, k, site + 1 + k, fn, backs[k]);
            bytesOk &= n == 47 && memcmp(stubs[k], want, n) == 0;
            DWORD64 base = 0;
            const RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(stubs[k] + 27), &base, nullptr);
            unwindOk &= rf && base == reinterpret_cast<DWORD64>(s.stubs) && base + rf->BeginAddress == reinterpret_cast<DWORD64>(stubs[k]);
        }
        restOk &= memcmp(s.blockFound[i] + 5, blockFound[i] + 5, 0x3F - 5) == 0 &&
                  memcmp(s.blockNext[i] + 5, blockNext[i] + 5, 0x3F - 5) == 0 &&
                  memcmp(s.blockGetAt[i] + 5, blockGetAt[i] + 5, 0x3D - 5) == 0 && s.callSite[i][0] == call[i][0] &&
                  s.replaceSite[i][0] == repl[i][0];
    }
    Check(bytesOk, "taskguard: copy and replace calls -> thunks (mov r8d,site; jmp ours), block starts -> stubs (back to the "
                   "block ends), bytes as built, every copy");
    Check(restOk, "taskguard: only the first 5 bytes of each block and the calls' targets changed, every copy");
    Check(unwindOk, "taskguard: every block stub has its unwind info registered");
    {  // a virtual unwind from every instruction of every block stub = the same unwind from the game function's body (its
       // own .pdata entry, after its prolog) over the same fake stack: the game function's caller, its registers restored
        static const int kPcs[] = {0, 4, 8, 11, 15, 21, 27, 37};  // every instruction of the stub (all three kinds; 37 = jmp rax; +39 is the dq fn data)
        alignas(16) static uint64_t stack[256];
        bool all = true;
        int badCopy = -1, badKind = -1, badPc = -1;
        for (int i = 0; i < s.copies; ++i) {
            uint8_t* const stubs[3] = {s.stubFound[i], s.stubNext[i], s.stubGetAt[i]};
            const uint8_t* const blocks[3] = {s.blockFound[i], s.blockNext[i], s.blockGetAt[i]};
            for (int k = 0; k < 3; ++k) {
                const RUNTIME_FUNCTION* const gf = TaskMapGameFunction(game.base, blocks[k]);
                const DWORD64 body = gf ? reinterpret_cast<DWORD64>(game.base) + gf->BeginAddress +
                                              (game.base + gf->UnwindData)[1]
                                        : 0;  // the first instruction after the game function's prolog
                for (int pcAt : kPcs) {
                    CONTEXT want{}, got{};
                    for (int q = 0; q < 256; ++q) stack[q] = 0x2222000000000000ull + q;
                    want.Rsp = got.Rsp = reinterpret_cast<DWORD64>(stack);
                    want.Rbx = got.Rbx = 0xB0, want.Rbp = got.Rbp = 0xB1, want.Rsi = got.Rsi = 0xB2, want.Rdi = got.Rdi = 0xB3;
                    want.R12 = got.R12 = 0xC2, want.R13 = got.R13 = 0xC3, want.R14 = got.R14 = 0xC4, want.R15 = got.R15 = 0xC5;
                    void* hd = nullptr;
                    DWORD64 est = 0, image = 0;
                    bool ok = gf != nullptr;
                    if (ok) {
                        want.Rip = body;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER, reinterpret_cast<DWORD64>(game.base), body,
                                         const_cast<PRUNTIME_FUNCTION>(gf), &want, &hd, &est, nullptr);
                        got.Rip = reinterpret_cast<DWORD64>(stubs[k] + pcAt);
                        const PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(got.Rip, &image, nullptr);
                        ok = rf != nullptr;
                        if (ok) RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, got.Rip, rf, &got, &hd, &est, nullptr);
                    }
                    ok = ok && want.Rip == got.Rip && want.Rsp == got.Rsp && want.Rsp != reinterpret_cast<DWORD64>(stack + 1) &&
                         want.Rbx == got.Rbx && want.Rbp == got.Rbp && want.Rsi == got.Rsi && want.Rdi == got.Rdi &&
                         want.R12 == got.R12 && want.R13 == got.R13 && want.R14 == got.R14 && want.R15 == got.R15;
                    if (!ok && badCopy < 0) badCopy = i, badKind = k, badPc = pcAt;
                    all = all && ok;
                }
            }
        }
        char line[200];
        snprintf(line, sizeof line, "taskguard: a virtual unwind from each instruction of every block stub = the game function's own "
                 "(caller, rsp, saved registers; first bad: copy %d stub %d +%d)", badCopy, badKind, badPc);
        Check(all, line);
    }

    // ---- the same functions, guarded ----
    if (known)
        for (int i = 0; i < s.copies; ++i) {
            const bool k32 = i == 1;
            const auto firstStep = reinterpret_cast<FirstStepFn>(game.base + firstRva[i]);
            World g0, g1;
            Setup(g0, false, k32);
            const bool q0 = firstStep(&g0.it, 0, &g0.key, &g0.holder);
            int64_t skips1 = 0;
            TaskMapGuardState(nullptr, &skips1);
            Check(q0 == r0[i] && Same(g0, s0[i]) && skips1 == skips0,
                  k32 ? "taskguard: guarded first step, 32-bit keys, no race: the same end state as stock, nothing skipped"
                      : "taskguard: guarded first step, no race: the same end state as stock, nothing skipped");
            Setup(g1, true, k32);
            const bool q1 = firstStep(&g1.it, 0, &g1.key, &g1.holder);
            int64_t skips2 = 0;
            TaskMapGuardState(nullptr, &skips2);
            Check(q1 && g1.holder == &g1.t2 && g1.t2.ref == 2 && g1.r.ref == 0 && g1.r.deletes == 0 && g1.h0.ref == 0 &&
                      g1.h0.deletes == 1 && g1.t1.ref == 0 && g1.key == KeyOf(g1.n2, k32) && skips2 == skips0 + 1,
                  k32 ? "taskguard: guarded first step with the race, 32-bit keys: the retired node left alone, the next "
                        "node's task copied, one skip"
                      : "taskguard: guarded first step with the race: the retired node left alone, the next node's task "
                        "copied, one skip");
            skips0 = skips2;
        }

    if (!known) {  // the guard calls the game's assignment: only on the build we know
        Check(InstallTaskMapReadGuard(true), "taskguard: second installation finds the guard in place");
        return;
    }
    // ---- every inline block (both copies, three kinds) and its stub, through entry/exit thunks ----
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "taskguard: test set-up, a code page");
    if (!code) return;
    memset(code, 0xCC, 4096);
    // iterator blocks: rbx = iterator, rdi = holder (3 pushes + sub 20h: rsp 16-byte aligned, as in the game function)
    static const uint8_t entryIt[] = {0x53, 0x57, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0xFA, 0x41, 0xFF, 0xE0};
    static const uint8_t leaveIt[] = {0x48, 0x83, 0xC4, 0x20, 0x5E, 0x5F, 0x5B, 0xC3};
    // GetAt blocks: rdi = iterator, r14 = out holder, ebp = 0 (5 pushes + sub 20h)
    static const uint8_t entryGa[] = {0x53, 0x57, 0x56, 0x55, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF9,
                                      0x4C, 0x8B, 0xF2, 0x33, 0xED, 0x41, 0xFF, 0xE0};
    static const uint8_t leaveGa[] = {0x48, 0x83, 0xC4, 0x20, 0x41, 0x5E, 0x5D, 0x5E, 0x5F, 0x5B, 0xC3};
    uint8_t* const enterIt = code, *const backIt = code + 0x20, *const enterGa = code + 0x40, *const backGa = code + 0x60;
    memcpy(enterIt, entryIt, sizeof entryIt);
    memcpy(backIt, leaveIt, sizeof leaveIt);
    memcpy(enterGa, entryGa, sizeof entryGa);
    memcpy(backGa, leaveGa, sizeof leaveGa);
    uint8_t* const stub = code + 0x100;   // the stub under test
    uint8_t* const stock = code + 0x200;  // the game's block (copied before the install) + jmp [rip] back
    static const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    auto prepare = [&](int i, int k, const void* callee) {
        const bool ga = k == 2;
        const uint8_t* const bytes = k == 0 ? blockFound[i] : k == 1 ? blockNext[i] : blockGetAt[i];
        const size_t len = ga ? 0x3D : 0x3F;
        uint8_t* const back = ga ? backGa : backIt;
        memset(stub, 0xCC, 0x200);
        TaskMapBuildBlockStub(stub, k, static_cast<uint32_t>(TaskMapGuardInfo::kSitesPerCopy * i + 1 + k), callee, back);
        memcpy(stock, bytes, len);
        memcpy(stock + len, jmp, sizeof jmp);
        memcpy(stock + len + 6, &back, 8);
        FlushInstructionCache(GetCurrentProcess(), code, 4096);
        return reinterpret_cast<EntryFn>(ga ? enterGa : enterIt);
    };
    auto runBlock = [&](World& w, bool marked, int k, EntryFn enter, const uint8_t* body) {
        Setup(w, false);
        if (marked) { w.n1.next |= 1; w.n1.task = &w.r; }  // removed and retired before the copy
        if (k == 0) w.it.found = reinterpret_cast<uintptr_t>(&w.n1);
        else w.it.cur = reinterpret_cast<uintptr_t>(&w.n1);
        enter(&w.it, &w.holder, body);
    };
    static const char* const kKind[3] = {"found", "next", "GetAt"};
    bool sameUnmarked = true, keptMarked = true;
    for (int i = 0; i < s.copies; ++i)
        for (int k = 0; k < 3; ++k) {
            const EntryFn enter = prepare(i, k, fn);
            World a, b, c, e;
            int64_t k0 = 0, k1 = 0, k2 = 0;
            TaskMapGuardState(nullptr, &k0);
            runBlock(a, false, k, enter, stock);
            runBlock(b, false, k, enter, stub);
            TaskMapGuardState(nullptr, &k1);
            const bool same = a.holder == &a.t1 && a.t1.ref == 2 && a.h0.deletes == 1 && Same(a, b) && k1 == k0;
            runBlock(c, true, k, enter, stock);
            runBlock(e, true, k, enter, stub);
            TaskMapGuardState(nullptr, &k2);
            const bool kept = c.holder == &c.r && c.r.ref == 1 && e.holder == &e.h0 && e.h0.ref == 1 && e.r.ref == 0 &&
                              e.h0.deletes == 0 && k2 == k1 + 1;
            if (!same || !kept) Log("[taskguard] self-test: copy %d, %s block: unmarked same %d, marked kept %d", i, kKind[k], same, kept);
            sameUnmarked &= same;
            keptMarked &= kept;
        }
    Check(sameUnmarked, "taskguard: every inline block (2 copies x found / next / GetAt), unmarked node: the stub's end state "
                        "equals the game's block (task copied, old released)");
    Check(keptMarked, "taskguard: every inline block, node being removed: the game's block takes the retired link, the stub "
                      "keeps the holder (one skip each)");
    {  // a stack walk from inside a stub's call passes the stub and reaches the frame above it
        const EntryFn enter = prepare(0, 0, reinterpret_cast<const void*>(&CaptureWalk));
        uint8_t* const ui = code + 0x400;
        static const uint8_t unwindIt[] = {0x01, 0x00, 0x04, 0x00, 0x07, 0x32, 0x03, 0x60, 0x02, 0x70, 0x01, 0x30};
        memcpy(ui, unwindIt, sizeof unwindIt);  // the entry thunk's frame: push rbx/rdi/rsi, sub rsp,20h; prolog size 0
        auto* const rf = reinterpret_cast<RUNTIME_FUNCTION*>(code + 0x420);
        rf->BeginAddress = 0x100;
        rf->EndAddress = 0x100 + 47;
        rf->UnwindData = 0x400;
        const bool added = RtlAddFunctionTable(rf, 1, reinterpret_cast<DWORD64>(code));
        World w;
        g_walkN = 0;
        runBlock(w, false, 0, enter, stub);
        if (added) RtlDeleteFunctionTable(rf);
        const auto* const self = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
        const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(self + reinterpret_cast<const IMAGE_DOS_HEADER*>(self)->e_lfanew);
        int at = -1;
        for (int f = 0; f < g_walkN; ++f)
            if (g_walk[f] == stub + 27) at = f;
        const auto* const above = at >= 0 && at + 1 < g_walkN ? static_cast<const uint8_t*>(g_walk[at + 1]) : nullptr;
        if (!(added && at >= 0 && g_walkTable == at && above >= self && above < self + nt->OptionalHeader.SizeOfImage))
            Log("[taskguard] self-test walk: table %d, %u frames, stub return %p at frame %d (dynamic entry at %d); frames %p "
                "%p %p %p (exe %p)",
                added, static_cast<unsigned>(g_walkN), static_cast<void*>(stub + 27), at, g_walkTable, g_walk[0], g_walk[1],
                g_walk[2], g_walk[3], static_cast<const void*>(self));
        Check(added && at >= 0 && g_walkTable == at && above >= self && above < self + nt->OptionalHeader.SizeOfImage,
              "taskguard: a stack walk from inside a stub's call passes the stub (its return address) and reaches the "
              "caller's frame above it (unwind info)");
    }
    VirtualFree(code, 0, MEM_RELEASE);
    // the reader guard on its own: a null old holder, a null task
    {
        World w;
        Setup(w, false);
        w.holder = nullptr;
        TaskMapAssignIfLive(reinterpret_cast<void**>(&w.holder), reinterpret_cast<void* const*>(&w.n1.task), 0);
        FakeNode empty{1, nullptr, 0};
        FakeObj* h = &w.t2;
        TaskMapAssignIfLive(reinterpret_cast<void**>(&h), reinterpret_cast<void* const*>(&empty.task), 0);
        Check(w.holder == &w.t1 && w.t1.ref == 2 && h == nullptr && w.t2.ref == 0 && w.t2.deletes == 1,
              "taskguard: the guard alone: null holder takes the task; a null task releases the holder (as the game's assignment)");
    }
    // the replace guard on its own: node+8 is the slot, the caller's task the source
    {
        World w, m;
        Setup(w, false);
        Setup(m, false);
        int64_t q0 = 0, q1 = 0;
        TaskMapGuardState(nullptr, &q0);
        const int64_t c0 = TaskMapGuardReplaceCalls();
        FakeObj* src = &w.t2;
        TaskMapReplaceIfLive(reinterpret_cast<void**>(&w.n1.task), reinterpret_cast<void* const*>(&src), 4);
        m.n1.next |= 1;
        m.n1.task = &m.r;  // removed and retired: +8 is the retired-list link
        FakeObj* msrc = &m.t2;
        TaskMapReplaceIfLive(reinterpret_cast<void**>(&m.n1.task), reinterpret_cast<void* const*>(&msrc), 4);
        TaskMapGuardState(nullptr, &q1);
        Check(w.n1.task == &w.t2 && w.t2.ref == 2 && w.t1.ref == 0 && w.t1.deletes == 1 && m.n1.task == &m.r && m.r.ref == 0 &&
                  m.r.deletes == 0 && m.t2.ref == 1 && q1 == q0 + 1 && TaskMapGuardReplaceCalls() == c0 + 2,
              "taskguard: the replace guard alone: a live node gets the new task (the game's assignment), a node being "
              "removed gets no write (one skip)");
    }
    Check(InstallTaskMapReadGuard(true), "taskguard: second installation finds the guard in place");
}

}  // namespace taskguard
