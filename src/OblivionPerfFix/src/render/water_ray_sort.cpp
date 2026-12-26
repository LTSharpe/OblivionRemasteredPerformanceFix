// WaterRaySortGroups (S-046): Lumen's ray traced reflections with hit lighting sort their rays by material before they are shaded.
// One group of that shader handles 4,096 rays (256 threads x 16), but the engine starts one group per 64 rays: 63 of 64 groups are set
// up, find nothing to do and end. 0 = the game's way; 1 = as many groups as there are rays for. Installed at start-up, then live.
//
// How: the engine has a small pass that writes (rays + size - 1) / size into the first entry of a buffer of group counts
// (DispatchLumenReflectionHardwareRayTracingIndirectArgs, used right after the sort for the ray shader itself). It is called once more
// before the sort's pass, with size 4,096, on the buffer the sort reads. That buffer is made anew for each list of rays, and in the
// path that sorts nothing else reads that entry: hit lighting makes its own buffer for the rays (UE 5.3 LumenReflectionHardwareRayTracing.cpp).
// Epic starts fewer groups since 5.4 (one per 256 rays); the exact number is ours.
//
// The same list: a group past the last ray reads nothing and writes nothing, so every ray is still sorted, and the materials stand in the
// same order. Within one material the order is a race between threads, in the game too: two frames of the game differ there as well.
//
// Nothing is taken from registers in the middle of a function. Two calls lead to us: the one call of CompactTraces that asks for
// sorting (its arguments: the graph and the view), and in it the call that adds the sort's pass (its arguments: the graph, the flags, the
// shader's parameters, the group count buffer). The ray counter is the buffer behind the parameters' second resource. Before anything is
// added, both buffers must carry the names the engine gave them. If not, the key switches itself off until the next start.
// Software Lumen, and reflections without hit lighting, never ask for sorting: neither call happens.
//
// Render thread: the hooks. Monitor thread: the key and the statistics.
#include "site_patch.h"

#include <atomic>
#include <cwchar>

namespace opf {
namespace {

constexpr char kTag[] = "raysort";
constexpr uint64_t kGroup = 4096 | 1ull << 32;  // FIntPoint(4096, 1)

// the hit lighting pass's call of CompactTraces: ray mode 2 (hit lighting), the pass flags, two distances, no culling, the tiles
constexpr char kCompactCall[] =
    "88 4C 24 58 48 8D 4D A0 C7 44 24 50 02 00 00 00 66 44 89 74 24 48 F3 0F 11 74 24 40 F3 0F 11 7C 24 38 C6 44 24 30 00 "
    "48 89 44 24 28 4C 89 64 24 20 E8";
constexpr size_t kCompactCallAt = 0x31;
// in CompactTraces: AddPass(graph, name, flags, shader, parameters, group counts, 0, ...) of "SortTracesByMaterialCS"
constexpr char kSortPass[] =
    "44 0F B7 85 B8 00 00 00 48 8D 4D E0 48 89 4C 24 38 4C 8D 4C 24 50 44 89 6C 24 30 48 8B D0 48 89 5C 24 28 48 8B CE 48 89 7C 24 20 E8";
constexpr size_t kSortPassAt = 0x2B;
constexpr size_t kSortNameBack = 0x22;          // lea rdx,[the pass's name] before it
constexpr wchar_t kSortName[] = L"SortTracesByMaterialCS";
constexpr char kSortNameLea[] = "48 8D 15";
// the helper's own call, right after the sort: its arguments' order and the way from a view of a buffer to the buffer
constexpr char kHelperCall[] = "4C 8B CB 66 89 44 24 28 4C 8B C7 48 89 4C 24 20 49 8B D5 49 8B CF E8";
constexpr size_t kHelperCallAt = 0x16;
constexpr char kHelper[] = "48 89 5C 24 08 48 89 74 24 18 48 89 7C 24 20 48 89 54 24 10 55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 70 48 8B 39 4C 8B F1";
constexpr char kHelperView[] = "48 8B 5D 38 48 89 47 08 48 8B 45 50 48 89 47 10 48 8B 9B ?? ?? 00 00";  // its view -> the shader map
constexpr char kViewBuffer[] = "48 8B 01 4C 89 45 C8 4C 8D 05 ?? ?? ?? ?? 48 89 54 24 50 48 8D 55 00 48 8B 58 30 48 8B 41 08";  // [SRV+30h]

constexpr size_t kParamCounter = 0x100;         // the sort's parameters: 0 the group counts, 100h the view of the ray counter
constexpr size_t kSrvBuffer = 0x30, kResourceName = 8;
constexpr wchar_t kArgsName[] = L"Lumen.Reflections.CompactTracingIndirectArgs";
constexpr wchar_t kCounterName[] = L"Lumen.Reflections.CompactedTraceTexelAllocator";

using CompactFn = void* (*)(void* result, void* graph, void* view, void* tracing, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t sort);
using AddPassFn = void* (*)(void* graph, void* name, uint64_t flags, void* shader, void* params, void* args, uint64_t offset, void* prepare);
using HelperFn = void (*)(void* graph, void* view, void* args, void* counter, uint64_t group, uint64_t flags);

struct Sites { uint8_t *compactCall = nullptr, *sortCall = nullptr, *compact = nullptr, *addPass = nullptr, *helper = nullptr; uint32_t shaderMap = 0; };

struct Sorting { void *graph = nullptr, *view = nullptr; };
thread_local Sorting t_sorting;                 // the sorting call this thread is in

CompactFn g_compact = nullptr;
AddPassFn g_addPass = nullptr;
HelperFn g_helper = nullptr;
uint32_t g_shaderMap = 0;
bool g_installed = false;
std::atomic<bool> g_on{false};
std::atomic<const char*> g_refused{nullptr};    // why the key switched itself off
std::atomic<uint64_t> g_sorts{0}, g_exact{0};
bool g_seenOn = false;                          // monitor thread, as the next two
const char* g_seenRefused = nullptr;
uint64_t g_reportedSorts = 0, g_reportedExact = 0;

template <class T>
T At(const void* p, size_t off) { T v; memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v); return v; }

bool Named(const void* resource, const wchar_t* name)
{
    const auto* const have = At<const wchar_t*>(resource, kResourceName);
    return have && !wcscmp(have, name);
}

// The ray counter if everything is what it has to be, else nullptr and the reason. (No C++ objects: __try needs a plain frame.)
void* Counter(const Sorting& s, const void* graph, const void* params, const void* args, uint32_t offset, const char** why)
{
    __try {
        if (!s.view || s.graph != graph) { *why = "the sort is not in the call it belongs to"; return nullptr; }
        if (!params || !args || offset) { *why = "the sort's group counts are not where they should be"; return nullptr; }
        if (At<const void*>(params, 0) != args || !Named(args, kArgsName)) { *why = "the sort reads another buffer of group counts"; return nullptr; }
        const void* const srv = At<const void*>(params, kParamCounter);
        void* const counter = srv ? At<void*>(srv, kSrvBuffer) : nullptr;
        if (!counter || !Named(counter, kCounterName)) { *why = "the ray counter is not where it should be"; return nullptr; }
        if (!At<const void*>(s.view, g_shaderMap)) { *why = "the view has no shaders"; return nullptr; }
        return counter;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        *why = "the sort's parameters could not be read";
        return nullptr;
    }
}

void* CompactHook(void* result, void* graph, void* view, void* tracing, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9, uint64_t a10,
                  uint64_t a11, uint64_t sort)
{
    if (static_cast<uint8_t>(sort)) t_sorting = {graph, view};
    void* const r = g_compact(result, graph, view, tracing, a5, a6, a7, a8, a9, a10, a11, sort);
    t_sorting = {};
    return r;
}

void* AddPassHook(void* graph, void* name, uint64_t flags, void* shader, void* params, void* args, uint64_t offset, void* prepare)
{
    g_sorts.fetch_add(1, std::memory_order_relaxed);
    if (g_on.load(std::memory_order_relaxed) && !g_refused.load(std::memory_order_relaxed)) {
        const char* why = nullptr;
        if (void* const counter = Counter(t_sorting, graph, params, args, static_cast<uint32_t>(offset), &why)) {
            g_helper(graph, t_sorting.view, args, counter, kGroup, static_cast<uint16_t>(flags));
            g_exact.fetch_add(1, std::memory_order_relaxed);
        } else g_refused.store(why, std::memory_order_relaxed);
    }
    return g_addPass(graph, name, flags, shader, params, args, offset, prepare);
}

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    uint8_t* const call = OneMatch(game.text, kCompactCall);
    if (!call) return "the call that asks for sorted rays not found";
    s.compactCall = call + kCompactCallAt;
    s.compact = RipTarget(s.compactCall, 1, 5);
    uint8_t* const sort = OneMatch(game.text, kSortPass);
    if (!sort) return "the sort's pass not found";
    s.sortCall = sort + kSortPassAt;
    s.addPass = RipTarget(s.sortCall, 1, 5);
    if (!game.text.Contains(s.compact) || !game.text.Contains(s.addPass) || PrimaryFunction(game, s.sortCall) != s.compact)
        return "the sort's pass is not in the function that is asked for sorted rays";
    uint8_t* const lea = sort - kSortNameBack;
    const uint8_t* const name = MatchesAt(lea, ParsePattern(kSortNameLea)) ? RipTarget(lea, 3, 7) : nullptr;
    if (!name || !game.rdata.Contains(name) || !game.rdata.Contains(name + sizeof kSortName) || memcmp(name, kSortName, sizeof kSortName))
        return "the sort's pass has another name";
    uint8_t* const helperCall = OneMatch(game.text, kHelperCall);
    if (!helperCall) return "the engine's group count pass not found";
    s.helper = RipTarget(helperCall + kHelperCallAt, 1, 5);
    if (!game.text.Contains(s.helper) || !game.text.Contains(s.helper + 0x200) || !MatchesAt(s.helper, ParsePattern(kHelper)))
        return "the engine's group count pass not as known";
    uint8_t* const view = OneMatch({s.helper, s.helper + 0x200}, kHelperView);
    if (!view) return "the view's shaders not found";
    memcpy(&s.shaderMap, view + 0x13, 4);
    uint8_t* const caller = PrimaryFunction(game, helperCall);
    if (!caller || caller > helperCall || !OneMatch({caller, helperCall}, kViewBuffer)) return "the way from a buffer's view to the buffer not as known";
    *out = s;
    return nullptr;
}

}  // namespace

bool InstallWaterRaySort(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: WaterRaySortGroups unavailable, the game's group count stays", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w[2];
    w[0].Jump(reinterpret_cast<const void*>(&CompactHook));
    w[1].Jump(reinterpret_cast<const void*>(&AddPassHook));
    uint8_t* const stub[2] = {MakeStub(w[0]), MakeStub(w[1])};
    uint8_t* const at[2] = {s.compactCall, s.sortCall};
    uint8_t before[2][5];
    int written = 0;
    if (stub[0] && stub[1]) {
        g_compact = reinterpret_cast<CompactFn>(s.compact);
        g_addPass = reinterpret_cast<AddPassFn>(s.addPass);
        g_helper = reinterpret_cast<HelperFn>(s.helper);
        g_shaderMap = s.shaderMap;
        for (; written < 2; ++written) {
            memcpy(before[written], at[written], 5);
            if (!PointSite(at[written], 0xE8, stub[written])) break;
        }
    }
    if (written != 2) {
        while (written-- > 0) WriteCode(at[written], before[written]);
        for (uint8_t* const p : stub)
            if (p) FreeOwnCode(p);
        return fail("could not write the hooks");
    }
    g_installed = true;
    Log("[%s] installed (off): ray list exe+0x%X, sort exe+0x%X, group counts exe+0x%X", kTag, static_cast<unsigned>(s.compactCall - game.base),
        static_cast<unsigned>(s.sortCall - game.base), static_cast<unsigned>(s.helper - game.base));
    return true;
}

// Monitor thread, with the periodic statistics (none while the key is 0).
void LogWaterRaySortStats()
{
    if (!g_installed || !g_seenOn) return;
    const uint64_t sorts = g_sorts.load() - g_reportedSorts, exact = g_exact.load() - g_reportedExact;
    if (!sorts) return;                         // nothing sorted: no ray traced reflections with hit lighting
    g_reportedSorts += sorts;
    g_reportedExact += exact;
    Log("[%s] reflection ray sorts since the last report: %llu, %llu of them with one group per 4,096 rays", kTag, sorts, exact);
}

// Monitor thread, every second.
void SetWaterRaySort(bool on)
{
    if (!g_installed) return;
    if (const char* const why = g_refused.load(); why && why != g_seenRefused) {
        g_seenRefused = why;
        Log("[%s] %s: WaterRaySortGroups switched itself off until the next start, the game's group count is back", kTag, why);
    }
    if (on == g_seenOn) return;
    LogWaterRaySortStats();
    g_on.store(on, std::memory_order_relaxed);
    g_seenOn = on;
    g_reportedSorts = g_sorts.load();
    g_reportedExact = g_exact.load();
    Log("[%s] WaterRaySortGroups=%d: %s", kTag, on ? 1 : 0, on ? "the sort of reflection rays gets one group per 4,096 rays" : "the game's group count");
}

// ---- self-test ----
const char* WaterRaySortFind(const GameModule& game, uint32_t rva[3])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.compactCall - game.base);
    rva[1] = static_cast<uint32_t>(s.sortCall - game.base);
    rva[2] = static_cast<uint32_t>(s.helper - game.base);
    return nullptr;
}

namespace {
struct FakeCalls {
    int order = 0, compact = 0, sort = 0, helper = 0, helperAt = 0, sortAt = 0;
    bool addsSort = true;
    uint64_t args[12] = {}, sortFlags = 0, sortOffset = 0, helperGroup = 0, helperFlags = 0;
    void *helperGraph = nullptr, *helperView = nullptr, *helperArgs = nullptr, *helperCounter = nullptr;
    void *graph = nullptr, *params = nullptr, *indirect = nullptr, *name = nullptr, *shader = nullptr, *prepare = nullptr;
    uint64_t offset = 0, flags = 0;
} t;
void* FakeCompact(void* a1, void* a2, void* a3, void* a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9, uint64_t a10, uint64_t a11, uint64_t a12)
{
    ++t.compact;
    const uint64_t all[12] = {reinterpret_cast<uint64_t>(a1), reinterpret_cast<uint64_t>(a2), reinterpret_cast<uint64_t>(a3), reinterpret_cast<uint64_t>(a4), a5, a6, a7, a8, a9, a10, a11, a12};
    memcpy(t.args, all, sizeof all);
    if (t.addsSort) AddPassHook(t.graph, t.name, t.flags, t.shader, t.params, t.indirect, t.offset, t.prepare);
    return a1;
}
void* FakeAddPass(void* graph, void* name, uint64_t flags, void* shader, void* params, void* args, uint64_t offset, void* prepare)
{
    ++t.sort;
    t.sortAt = ++t.order;
    t.sortFlags = flags;
    t.sortOffset = offset;
    return graph == t.graph && name == t.name && shader == t.shader && params == t.params && args == t.indirect && prepare == t.prepare ? prepare : nullptr;
}
void FakeHelper(void* graph, void* view, void* args, void* counter, uint64_t group, uint64_t flags)
{
    ++t.helper;
    t.helperAt = ++t.order;
    t.helperGraph = graph; t.helperView = view; t.helperArgs = args; t.helperCounter = counter; t.helperGroup = group; t.helperFlags = flags;
}
}  // namespace

const char* WaterRaySortTestRun()               // nullptr = all good, else the failing case
{
    const auto keepCompact = g_compact; const auto keepAdd = g_addPass; const auto keepHelper = g_helper;
    const uint32_t keepMap = g_shaderMap;
    g_compact = &FakeCompact; g_addPass = &FakeAddPass; g_helper = &FakeHelper;
    g_shaderMap = 0x40;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    const auto put = [](void* p, size_t off, const auto& v) { memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); };
    alignas(8) uint8_t graph[16] = {}, view[0x80] = {}, params[0x140] = {}, args[0x40] = {}, counter[0x40] = {}, srv[0x40] = {}, result[0x40] = {}, tracing[8] = {}, misc[4] = {};
    const auto reset = [&] {
        t = FakeCalls{};
        t.graph = graph; t.params = params; t.indirect = args; t.name = &misc[0]; t.shader = &misc[1]; t.prepare = &misc[2];
        t.flags = 0xABCD0002; t.offset = 0;
        put(view, 0x40, static_cast<const void*>(misc));
        put(params, 0, static_cast<const void*>(args));
        put(params, kParamCounter, static_cast<const void*>(srv));
        put(srv, kSrvBuffer, static_cast<const void*>(counter));
        put(args, kResourceName, static_cast<const wchar_t*>(kArgsName));
        put(counter, kResourceName, static_cast<const wchar_t*>(kCounterName));
        g_refused = nullptr;
        g_on = true;
        t_sorting = {};
    };
    const auto run = [&](uint64_t sort) { return CompactHook(result, graph, view, tracing, 5, 6, 7, 8, 9, 10, 2, sort) == result; };

    reset();
    ck(run(0xFFFFFF01) && t.compact == 1 && t.sort == 1 && t.helper == 1 && !g_refused, "raysort: on: one group count pass per sort");
    ck(t.helperAt == 1 && t.sortAt == 2, "raysort: the group counts are written before the sort");
    ck(t.helperGraph == graph && t.helperView == view && t.helperArgs == args && t.helperCounter == counter && t.helperGroup == 0x100001000ull && t.helperFlags == 2,
       "raysort: the graph, the view, both buffers, 4096 x 1, the sort's flags");
    const uint64_t want[12] = {reinterpret_cast<uint64_t>(result), reinterpret_cast<uint64_t>(graph), reinterpret_cast<uint64_t>(view), reinterpret_cast<uint64_t>(tracing), 5, 6, 7, 8, 9, 10, 2, 0xFFFFFF01};
    ck(!memcmp(t.args, want, sizeof want) && t.sortFlags == 0xABCD0002, "raysort: the game's calls get their own arguments");
    ck(!t_sorting.view && !t_sorting.graph, "raysort: the view is forgotten after the call");
    reset();
    g_on = false;
    ck(run(1) && t.helper == 0 && t.sort == 1 && !g_refused, "raysort: off: the game's calls only");
    reset();
    t.addsSort = false;
    ck(run(0) && t.compact == 1 && t.helper == 0 && !g_refused, "raysort: no sorting asked for: nothing is added, nothing is refused");

    // everything that must switch the key off; the sort itself always runs
    const auto refused = [&](const char* what) {
        const bool ran = run(1);
        ck(ran && t.helper == 0 && t.sort == 1 && g_refused, what);
        const auto f = g_refused.load();
        t.sort = 0;
        run(1);
        ck(t.helper == 0 && t.sort == 1 && g_refused == f, "raysort: once refused it stays off");
    };
    reset(); put(args, kResourceName, static_cast<const wchar_t*>(kCounterName)); refused("raysort: another buffer of group counts: refused");
    reset(); put(counter, kResourceName, static_cast<const wchar_t*>(kArgsName)); refused("raysort: another ray counter: refused");
    reset(); put(counter, kResourceName, static_cast<const wchar_t*>(nullptr)); refused("raysort: a buffer without a name: refused");
    reset(); put(params, 0, static_cast<const void*>(counter)); refused("raysort: the parameters name another buffer: refused");
    reset(); put(params, kParamCounter, static_cast<const void*>(nullptr)); refused("raysort: no ray counter: refused");
    reset(); put(params, kParamCounter, reinterpret_cast<const void*>(uintptr_t{0x10})); refused("raysort: a wild pointer: refused, no crash");
    reset(); t.offset = 12; refused("raysort: another entry of the group counts: refused");
    reset(); t.graph = misc; refused("raysort: another graph: refused");
    reset(); put(view, 0x40, static_cast<const void*>(nullptr)); refused("raysort: a view without shaders: refused");
    reset();
    ck(AddPassHook(graph, t.name, t.flags, t.shader, params, args, 0, t.prepare) == t.prepare && t.helper == 0 && t.sort == 1 && g_refused, "raysort: a sort outside the known call: refused");

    // the number of groups: every ray has a group, and no group is empty
    for (const uint32_t rays : {0u, 1u, 64u, 4095u, 4096u, 4097u, 27591u * 64u, 8294400u}) {
        const uint32_t size = static_cast<uint32_t>(kGroup), groups = (rays + size - 1) / size;
        ck(groups * size >= rays && (groups == 0 ? rays == 0 : (groups - 1) * size < rays), "raysort: groups for all rays, none empty");
    }
    g_refused = nullptr;
    g_on = false;
    g_sorts = 0; g_exact = 0;
    t_sorting = {};
    g_compact = keepCompact; g_addPass = keepAdd; g_helper = keepHelper;
    g_shaderMap = keepMap;
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks where the two calls lead, puts the bytes back.
const char* WaterRaySortTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[2] = {s.compactCall, s.sortCall};
    const void* const to[2] = {reinterpret_cast<const void*>(&CompactHook), reinterpret_cast<const void*>(&AddPassHook)};
    uint8_t before[2][5];
    for (int i = 0; i < 2; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallWaterRaySort(false) ? "raysort: installed although the game runs already" : nullptr;
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "raysort: bytes changed by a refused install";
    if (!bad && !InstallWaterRaySort(true)) bad = "raysort: install failed";
    for (int i = 0; i < 2 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        if (at[i][0] != 0xE8 || !IsOwnCode(stub) || At<const void*>(stub, 6) != to[i]) bad = "raysort: a call does not lead to its hook";
    }
    if (!bad && (g_on || g_shaderMap == 0)) bad = "raysort: installed but not off";
    if (!bad) {
        SetWaterRaySort(true);
        if (!g_on) bad = "raysort: key 1 does not switch it on";
        SetWaterRaySort(false);
        if (g_on) bad = "raysort: key 0 does not switch it off";
    }
    for (int i = 0; i < 2; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "raysort: bytes not put back";
    g_installed = false;
    return bad;
}

}  // namespace opf
