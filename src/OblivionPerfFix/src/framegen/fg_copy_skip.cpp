// FgCopySkip (S-046): three operations over the whole picture (two copies, one clear) of AMD's frame generation plugin whose results
// nobody reads. 0 = the game's calls, 1 = left out. Installed at start-up, then live. Every condition is asked for every frame; in any
// other state the game's own calls run.
//
// All of it is the plugin's code inside the game's exe, not AMD's DLL: a newer or replaced DLL is handed the same textures either way.
// Without FSR frame generation (off, or another maker's) none of the four places is ever reached.
//
// With FrameGenAsyncCompute=1 the plugin presents in its "native" mode. In FFXFrameInterpolation::InterpolateFrame it then
//  1. copies the back buffer into BackBufferRT, and once more into AsyncBufferRT, which replaces the first as the generator's input.
//     BackBufferRT's only readers are the other mode's (the window redraw and the debug capture);
//  2. clears InterpolatedRT, the generator's output in the other mode. In native mode with a view that fills the window the generator
//     writes the swap chain's own texture (checked in the exe, kOutput below);
//  3. and FFXFrameInterpolationCustomPresent::CopyBackBufferRT copies the finished picture into RealFrame, read only by the debug
//     capture (r.FidelityFX.FI.CaptureDebugUI, and only in the other mode).
// Left out: (1) in native mode; (2) in native mode when the view fills the window: whether it does is known only later, in InterpolateView,
// so the clear is held back and still made, before anything can use the texture, where that function handles a smaller view;
// (3) in native mode with the debug capture off; the transitions around it stay.
// Render thread only (graph building and the present path), except the key itself.
#include "site_patch.h"

#include <atomic>
#include <cstdio>

namespace opf {
namespace {

constexpr uint32_t kMode = 0xA4;         // FFXFrameInterpolationCustomPresent::Mode (in the patterns below as well)
constexpr int32_t kNative = 1;
constexpr char kTag[] = "fgcopy";

// InterpolateFrame: AddCopyTexturePass(graph, back buffer, BackBufferRT, info); cmp dword [r12+A4h],1 (r12 = the presenter)
constexpr char kFirstCopy[] = "4C 8B C6 48 89 45 C8 48 8B 74 24 60 4C 8D 4D 40 48 8B D6 48 8B CB 4C 8B F0 E8 ?? ?? ?? ?? 41 83 BC 24 A4 00 00 00 01 75";
constexpr size_t kFirstCopyCall = 0x19, kSecondCopyCall = 0x57;
// ... AddClearUAVPass(graph, CreateUAV(InterpolatedRT), zero, compute)
constexpr char kFrameClear[] =
    "4C 89 B5 30 02 00 00 E8 ?? ?? ?? ?? 48 8B D0 4C 8D 05 ?? ?? ?? ?? 44 0F B7 CE 48 8B CB E8 ?? ?? ?? ?? 4D 8D 75 08 44 88 7C 24 50";
constexpr size_t kFrameClearCall = 0x1D;
// InterpolateView: the context's size against the window's; equal = past the branch for a smaller view
constexpr char kWhole[] = "48 8B 45 F0 39 43 2C 75 0C 8B 45 BC 39 43 30 0F 84";
constexpr size_t kWholeJump = 0x0F;
// ... in that branch: the clear of the view's own, smaller target; the pattern's end is where a whole view goes on
constexpr char kViewClear[] =
    "48 89 85 28 03 00 00 E8 ?? ?? ?? ?? 48 8B D0 4C 8D 05 ?? ?? ?? ?? 41 B9 02 00 00 00 49 8B CF E8 ?? ?? ?? ?? 4D 8B 3F";
constexpr size_t kViewClearCall = 0x1F, kViewClearEnd = 0x24;
// the dispatch: the swap chain's own texture is the output if the mode is native and the view is whole, else InterpolatedRT / the view's
constexpr char kOutput[] =
    "48 8B 86 50 01 00 00 48 8D 9E A8 01 00 00 83 B8 A4 00 00 00 01 75 0D 80 3B 00 48 8D 8C 24 50 01 00 00 75 07 48 8D 8E 60 01 00 00";
// CopyBackBufferRT: the copy command into RealFrame (rsi = the presenter), up to the question for the debug capture
constexpr char kReal[] =
    "48 8B 46 48 48 8B 0D ?? ?? ?? ?? 4D 8B 2E 48 83 C1 07 48 83 E1 F8 48 8B 58 08 48 8D 41 60 48 3B 05 ?? ?? ?? ?? 76 22 8D 57 68 "
    "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 83 C1 07 48 83 E1 F8 48 8D 41 60 0F 10 44 24 58 48 89 05 ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? 0F 10 4C 24 68 48 89 08 48 8D 41 08 48 89 05 ?? ?? ?? ?? 0F 11 41 10 48 89 38 48 8D 3D ?? ?? ?? ?? "
    "0F 10 44 24 78 8B 45 90 0F 11 49 20 48 89 39 F2 0F 10 4D 88 0F 11 41 30 4C 89 69 50 F2 0F 11 49 40 89 41 48 48 89 59 58";
constexpr size_t kRealAllocator = 0x04, kRealBack = 0x0B, kRealVtable = 0x76, kRealAfter = 0xA5;
constexpr char kRealThen[] =             // what follows: capture variable, a flag, the mode: the debug branch needs all three
    "48 8B 1D ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 75 13 E8 ?? ?? ?? ?? 84 C0 75 0A B8 04 00 00 00 45 33 ED EB 06 45 33 ED 41 8B C5 "
    "83 3C 03 00 0F 84 ?? ?? ?? ?? 80 BE AB 00 00 00 00 0F 84 ?? ?? ?? ?? 83 BE A4 00 00 00 00 0F 85";

using CopyFn = void (*)(void* graph, void* from, void* to, const void* info);
using ClearFn = void (*)(void* graph, void* view, const void* value, uint64_t passFlags);

struct Sites {
    uint8_t *firstCopy = nullptr, *frameClear = nullptr, *viewClear = nullptr, *real = nullptr;
    uint8_t *copyFn = nullptr, *clearFn = nullptr;
    const void *allocator = nullptr, *vtable = nullptr, *capture = nullptr;  // the command memory's top, the copy command's table, the variable
};

struct { volatile int32_t on = 0, pad = 0; volatile int64_t realLeftOut = 0; } g_state;  // read and counted by the stub at the RealFrame copy
static_assert(sizeof g_state == 16);
Sites g_s;
CopyFn g_copy = nullptr;
ClearFn g_clear = nullptr;
bool g_installed = false;
struct { void *graph, *from, *to; const void* info; } g_heldCopy{};
struct { void *graph, *view; const void* value; uint64_t flags; } g_heldClear{};
std::atomic<uint64_t> g_frames{0}, g_native{0}, g_copies{0}, g_clears{0}, g_clearsBack{0};
uint64_t g_seen[6] = {};                 // the counters at the last line (monitor thread)

bool Native(const void* presenter)
{
    return presenter && *reinterpret_cast<const volatile int32_t*>(static_cast<const uint8_t*>(presenter) + kMode) == kNative;
}

void CopyHook(void* graph, void* from, void* to, const void* info, void* presenter)
{
    g_heldCopy = {};
    if (g_state.on && Native(presenter)) {
        g_heldCopy = {graph, from, to, info};  // settled a few instructions later, in ClearHook, after the plugin asked for the mode itself
        return;
    }
    g_copy(graph, from, to, info);
}

void ClearHook(void* graph, void* view, const void* value, uint64_t flags, void* presenter)
{
    const bool native = Native(presenter);
    if (g_heldCopy.graph == graph && graph) {
        if (native) g_copies.fetch_add(1, std::memory_order_relaxed);
        else g_copy(graph, g_heldCopy.from, g_heldCopy.to, g_heldCopy.info);
    }
    g_heldCopy = {};
    g_heldClear = {};
    g_frames.fetch_add(1, std::memory_order_relaxed);
    if (native) g_native.fetch_add(1, std::memory_order_relaxed);
    if (g_state.on && native) {
        g_heldClear = {graph, view, value, flags};
        g_clears.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_clear(graph, view, value, flags);
}

void ViewClearHook(void* graph, void* view, const void* value, uint64_t flags)  // only reached by a view smaller than the window
{
    if (g_heldClear.graph == graph && graph) {
        g_clear(graph, g_heldClear.view, g_heldClear.value, g_heldClear.flags);
        g_clearsBack.fetch_add(1, std::memory_order_relaxed);
    }
    g_heldClear = {};
    g_clear(graph, view, value, flags);
}

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    uint8_t* const copy = OneMatch(game.text, kFirstCopy);
    if (!copy) return "the first copy of the back buffer not found";
    s.firstCopy = copy + kFirstCopyCall;
    s.copyFn = RipTarget(s.firstCopy, 1, 5);
    if (copy[kSecondCopyCall] != 0xE8 || RipTarget(copy + kSecondCopyCall, 1, 5) != s.copyFn) return "the second copy of the back buffer not where it was";
    uint8_t* const clear = OneMatch(game.text, kFrameClear);
    if (!clear || clear < copy + kSecondCopyCall || clear > copy + 0x200) return "the clear of the generated picture not found";
    s.frameClear = clear + kFrameClearCall;
    s.clearFn = RipTarget(s.frameClear, 1, 5);
    uint8_t* const view = OneMatch(game.text, kViewClear);
    if (!view) return "the clear for a smaller view not found";
    s.viewClear = view + kViewClearCall;
    if (RipTarget(s.viewClear, 1, 5) != s.clearFn) return "the two clears are not the same function";
    uint8_t* const whole = OneMatch({view - 0x600, view}, kWhole);
    if (!whole || RipTarget(whole + kWholeJump, 2, 6) != view + kViewClearEnd) return "the question whether the view fills the window not as known";
    if (!OneMatch(game.text, kOutput)) return "the generator's choice of its output not as known";
    s.real = OneMatch(game.text, kReal);
    if (!s.real || !MatchesAt(s.real + kRealAfter, ParsePattern(kRealThen))) return "the copy into RealFrame not found";
    s.allocator = RipTarget(s.real + kRealAllocator, 3, 7);
    s.vtable = RipTarget(s.real + kRealVtable, 3, 7);
    s.capture = RipTarget(s.real + kRealAfter, 3, 7);
    if (!game.text.Contains(s.copyFn) || !game.text.Contains(s.clearFn) || !game.data.Contains(s.allocator) || !game.data.Contains(s.capture) ||
        !game.rdata.Contains(s.vtable))
        return "a target outside its section";
    *out = s;
    return nullptr;
}

// Jumped to in place of the copy into RealFrame. Registers there: rsi = the presenter, edi = 0; rax and rcx are free (both are loaded next).
void RealStub(StubWriter& w, const void* state, const void* capture, const void* vtable, const void* allocator, const void* after, const void* back)
{
    w.B({0x48, 0xB8}); w.Q(state);                              // mov rax,state
    w.B({0x83, 0x38, 0x00});                                    // cmp dword [rax],0
    const size_t a = w.Short(0x74);
    w.B({0x83, 0xBE, kMode, 0, 0, 0, kNative});                 // cmp dword [rsi+A4h],1
    const size_t b = w.Short(0x75);
    w.B({0x48, 0xB9}); w.Q(capture);                            // mov rcx,&variable
    w.B({0x48, 0x8B, 0x09, 0x48, 0x85, 0xC9});                  // mov rcx,[rcx]; test rcx,rcx
    const size_t c = w.Short(0x74);
    w.B({0x48, 0x83, 0x39, 0x00});                              // cmp qword [rcx],0 (the game thread's and the render thread's value)
    const size_t d = w.Short(0x75);
    w.B({0xF0, 0x48, 0xFF, 0x40, 0x08});                        // lock inc qword [rax+8]
    w.B({0x48, 0xBF}); w.Q(vtable);                             // mov rdi,the copy command's table (as the left out code leaves it)
    w.Jump(after);
    for (const size_t j : {a, b, c, d}) w.Here(j);
    w.B({0x48, 0x8B, 0x46, 0x48});                              // mov rax,[rsi+48h]        } the two instructions
    w.B({0x48, 0xB9}); w.Q(allocator); w.B({0x48, 0x8B, 0x09}); // mov rcx,[allocator top]  } under the jump
    w.Jump(back);
}
void PresenterStub(StubWriter& w, const void* hook)
{
    w.B({0x4C, 0x89, 0x64, 0x24, 0x28});                        // mov [rsp+28h],r12: the caller's presenter as the 5th argument
    w.Jump(hook);
}

}  // namespace

bool InstallFgCopySkip(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: FgCopySkip unavailable, the game's own copies stay", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w[4];
    PresenterStub(w[0], reinterpret_cast<const void*>(&CopyHook));
    PresenterStub(w[1], reinterpret_cast<const void*>(&ClearHook));
    w[2].Jump(reinterpret_cast<const void*>(&ViewClearHook));
    RealStub(w[3], &g_state, s.capture, s.vtable, s.allocator, s.real + kRealAfter, s.real + kRealBack);
    uint8_t* stub[4] = {};
    bool ok = true;
    for (int i = 0; i < 4; ++i) ok = (stub[i] = MakeStub(w[i])) != nullptr && ok;
    uint8_t* const at[4] = {s.firstCopy, s.frameClear, s.viewClear, s.real};
    uint8_t before[4][5];
    int written = 0;
    if (ok) {
        g_s = s;
        g_copy = reinterpret_cast<CopyFn>(s.copyFn);
        g_clear = reinterpret_cast<ClearFn>(s.clearFn);
        for (; written < 4; ++written) {
            memcpy(before[written], at[written], 5);
            if (!PointSite(at[written], written == 3 ? 0xE9 : 0xE8, stub[written])) break;
        }
        ok = written == 4;
    }
    if (!ok) {
        while (written-- > 0) WriteCode(at[written], before[written]);
        for (uint8_t* p : stub)
            if (p) FreeOwnCode(p);
        return fail("could not write the hooks");
    }
    g_installed = true;
    Log("[%s] installed (off): first copy exe+0x%X, clear exe+0x%X, smaller view's clear exe+0x%X, RealFrame copy exe+0x%X", kTag,
        static_cast<unsigned>(s.firstCopy - game.base), static_cast<unsigned>(s.frameClear - game.base),
        static_cast<unsigned>(s.viewClear - game.base), static_cast<unsigned>(s.real - game.base));
    return true;
}

namespace {
// Monitor thread: what was done since the last line; write = false only starts a new count.
void Report(bool write)
{
    const uint64_t v[6] = {g_frames, g_native, g_copies, g_clears, g_clearsBack, static_cast<uint64_t>(g_state.realLeftOut)};
    if (write && v[0] != g_seen[0])      // no line while no frame was generated
        Log("[%s] %llu frames with frame generation, %llu in native mode; left out: %llu first copies, %llu clears (%llu made after all: view smaller than "
            "the window), %llu RealFrame copies", kTag, v[0] - g_seen[0], v[1] - g_seen[1], v[2] - g_seen[2], v[3] - g_seen[3], v[4] - g_seen[4], v[5] - g_seen[5]);
    memcpy(g_seen, v, sizeof v);
}
}  // namespace

// Monitor thread, every second.
void SetFgCopySkip(bool on)
{
    if (!g_installed) return;
    const bool was = g_state.on != 0;
    if (was == on) {
        return;
    }
    g_state.on = on ? 1 : 0;
    Log("[%s] FgCopySkip=%d", kTag, on ? 1 : 0);
    Report(was);
}

// Monitor thread, with the periodic statistics (none while the key is 0).
void LogFgCopySkipStats()
{
    if (g_installed && g_state.on) Report(true);
}

// ---- self-test ----
const char* FgCopySkipFind(const GameModule& game, uint32_t rva[4])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    uint8_t* const at[4] = {s.firstCopy, s.frameClear, s.viewClear, s.real};
    for (int i = 0; i < 4; ++i) rva[i] = static_cast<uint32_t>(at[i] - game.base);
    return nullptr;
}

namespace {
struct TestCall { int what; const void *graph, *a, *b; };       // 1 copy, 2 clear
TestCall g_test[16];
int g_testN = 0;
void TestCopy(void* graph, void* from, void* to, const void*) { if (g_testN < 16) g_test[g_testN++] = {1, graph, from, to}; }
void TestClear(void* graph, void* view, const void* value, uint64_t flags) { if (g_testN < 16 && flags == 2) g_test[g_testN++] = {2, graph, view, value}; }
}  // namespace

const char* FgCopySkipTestRun()          // nullptr = all good, else the failing case
{
    const Sites keepSites = g_s;
    const auto keepCopy = g_copy;
    const auto keepClear = g_clear;
    const int32_t keepOn = g_state.on;
    const int64_t keepLeft = g_state.realLeftOut;
    g_copy = &TestCopy;
    g_clear = &TestClear;
    alignas(8) uint8_t presenter[0x100] = {};
    const auto mode = [&](int32_t m) { memcpy(presenter + kMode, &m, 4); };
    int graph = 0, bb = 0, rt = 0, info = 0, frameView = 0, smallView = 0, zero = 0;
    const auto frame = [&](bool on, int32_t m1, int32_t m2, bool whole) {
        g_testN = 0;
        g_state.on = on;
        mode(m1);
        CopyHook(&graph, &bb, &rt, &info, presenter);
        mode(m2);
        ClearHook(&graph, &frameView, &zero, 2, presenter);
        if (!whole) ViewClearHook(&graph, &smallView, &zero, 2);
    };
    const auto is = [&](std::initializer_list<const void*> want) {  // the calls in order: rt = the copy, a view = its clear
        int i = 0;
        for (const void* p : want) {
            if (i >= g_testN || g_test[i].graph != &graph || (g_test[i].what == 1 ? g_test[i].b : g_test[i].a) != p) return false;
            ++i;
        }
        return i == g_testN;
    };
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    frame(false, 1, 1, true);
    ck(is({&rt, &frameView}), "fgcopy: key off, native: the game's copy and clear");
    frame(false, 1, 1, false);
    ck(is({&rt, &frameView, &smallView}), "fgcopy: key off, native, smaller view: the game's three calls");
    frame(true, 0, 0, true);
    ck(is({&rt, &frameView}), "fgcopy: the other mode: the game's copy and clear");
    frame(true, 1, 1, true);
    ck(is({}), "fgcopy: native, whole window: neither copy nor clear");
    frame(true, 1, 1, false);
    ck(is({&frameView, &smallView}), "fgcopy: native, smaller view: the held clear first, then the view's own");
    frame(true, 1, 0, true);
    ck(is({&rt, &frameView}), "fgcopy: the mode changed in between: the copy is made up, then the clear");
    frame(true, 1, 1, true);
    frame(false, 1, 1, false);
    ck(is({&rt, &frameView, &smallView}), "fgcopy: switched off: nothing left from the frame before");
    frame(true, 1, 1, true);
    int other = 0;
    g_testN = 0;
    ViewClearHook(&other, &smallView, &zero, 2);
    ck(g_testN == 1 && g_test[0].a == &smallView, "fgcopy: a clear held for another graph is not made");
    g_heldClear = {};
    ck(!Native(nullptr), "fgcopy: no presenter: the game's calls");

    // the RealFrame stub as real code: a small caller that jumps to it, with the two ways out writing down the registers
    static uint64_t fakeTop = 0x1122334455667788;
    static int32_t values[2];
    static const int32_t* variable = values;
    static uint8_t vtable[8];
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (mem) {
        StubWriter f, back, after, stub;
        uint8_t *const backAt = mem + 256, *const afterAt = mem + 512, *const stubAt = mem + 1024;
        f.B({0x56, 0x57, 0x48, 0x8B, 0xF1, 0x33, 0xFF});                            // push rsi; push rdi; mov rsi,rcx; xor edi,edi
        f.Jump(stubAt);
        back.B({0x48, 0x89, 0x02, 0x48, 0x89, 0x4A, 0x08, 0x48, 0x89, 0x7A, 0x10, 0xC7, 0x42, 0x18, 1, 0, 0, 0, 0x5F, 0x5E, 0xC3});   // [rdx] = rax, rcx, rdi, 1
        after.B({0x48, 0x89, 0x7A, 0x10, 0xC7, 0x42, 0x18, 2, 0, 0, 0, 0x5F, 0x5E, 0xC3});                                           // rdi, 2
        RealStub(stub, &g_state, &variable, vtable, &fakeTop, afterAt, backAt);
        memcpy(mem, f.code, f.n);
        memcpy(backAt, back.code, back.n);
        memcpy(afterAt, after.code, after.n);
        memcpy(stubAt, stub.code, stub.n);
        FlushInstructionCache(GetCurrentProcess(), mem, 4096);
        const uint64_t dest = 0xABCDEF0123456789;
        memcpy(presenter + 0x48, &dest, 8);
        const auto run = [&](bool on, int32_t m, int32_t game, int32_t render) {
            uint64_t r[4] = {};
            g_state.on = on;
            mode(m);
            values[0] = game;
            values[1] = render;
            g_state.realLeftOut = 0;
            reinterpret_cast<void (*)(void*, uint64_t*)>(mem)(presenter, r);
            if (r[3] == 1) return r[0] == dest && r[1] == fakeTop && r[2] == 0 && g_state.realLeftOut == 0 ? 1 : -1;
            return r[3] == 2 && r[2] == reinterpret_cast<uint64_t>(vtable) && g_state.realLeftOut == 1 ? 2 : -2;
        };
        ck(run(false, 1, 0, 0) == 1, "fgcopy: RealFrame, key off: the copy runs, registers as the game had them");
        ck(run(true, 0, 0, 0) == 1, "fgcopy: RealFrame, the other mode: the copy runs");
        ck(run(true, 1, 0, 0) == 2, "fgcopy: RealFrame, native, capture off: left out and counted");
        ck(run(true, 1, 1, 0) == 1 && run(true, 1, 0, 1) == 1, "fgcopy: RealFrame, capture on in either thread's value: the copy runs");
        variable = nullptr;
        ck(run(true, 1, 0, 0) == 1, "fgcopy: RealFrame, variable not there yet: the copy runs");
        variable = values;
        ck(run(false, 1, 0, 0) == 1, "fgcopy: RealFrame, switched off again: the copy runs");
        VirtualFree(mem, 0, MEM_RELEASE);
    } else ck(false, "fgcopy: no memory for the stub test");
    g_s = keepSites;
    g_copy = keepCopy;
    g_clear = keepClear;
    g_state.on = keepOn;
    g_state.realLeftOut = keepLeft;
    g_frames = g_native = g_copies = g_clears = g_clearsBack = 0;
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks where the four sites lead, puts the bytes back.
const char* FgCopySkipTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[4] = {s.firstCopy, s.frameClear, s.viewClear, s.real};
    uint8_t before[4][5];
    for (int i = 0; i < 4; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallFgCopySkip(false) ? "fgcopy: installed although the game runs already" : nullptr;
    for (int i = 0; i < 4 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "fgcopy: bytes changed by a refused install";
    if (!bad && !InstallFgCopySkip(true)) bad = "fgcopy: install failed";
    const void* const hook[3] = {reinterpret_cast<const void*>(&CopyHook), reinterpret_cast<const void*>(&ClearHook), reinterpret_cast<const void*>(&ViewClearHook)};
    for (int i = 0; i < 4 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        if (at[i][0] != (i == 3 ? 0xE9 : 0xE8) || !IsOwnCode(stub)) bad = "fgcopy: a site does not lead to its stub";
        else if (i < 3) {
            const size_t skip = i < 2 ? 5 : 0;
            const void* to;
            memcpy(&to, stub + skip + 6, 8);
            if (stub[skip] != 0xFF || stub[skip + 1] != 0x25 || to != hook[i]) bad = "fgcopy: a stub does not lead to its hook";
        }
    }
    if (!bad && g_state.on) bad = "fgcopy: installed but not off";
    if (!bad) {
        SetFgCopySkip(true);
        if (g_state.on != 1) bad = "fgcopy: key 1 does not switch it on";
        SetFgCopySkip(false);
        if (g_state.on != 0) bad = "fgcopy: key 0 does not switch it off";
    }
    for (int i = 0; i < 4; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 4 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "fgcopy: bytes not put back";
    g_installed = false;
    return bad;
}

}  // namespace opf
