// LoadingScreenKeepsMoving self-test (S-115), included by selftest.cpp. 1: the eleven hook sites, the layout anchors and
// the engine's variables on the mapped exe, and the trampoline builder on the two prologues that hold a RIP-relative
// instruction. 2: the rules of loading_redraw_logic.h (frame records and gate, the hold, the collection barrier with a real
// second thread and a sent window message, the resource checks, batch kinds, time, pacing, frame generation). 3: the hooks
// themselves on fake engine objects (renderer -> policy -> resource manager, viewport info, element list with batches of
// 0x90 bytes, draw buffers, an object array), with fake draw / unlock / fence functions in place of the game's. A fake
// fence passes only after it was handed to the "RHI thread": by the frame's own EndFrame, or by the dispatch a redraw makes.
#pragma once

#include "../src/loading/loading_redraw_logic.h"

namespace lmv {
using namespace opf::loadmove;

template <class T> static T& At(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }

// ---- fakes ----
struct DrawSeen {
    void* list;
    uint8_t clear;
    double real, world;
    int32_t scenes;
};
static DrawSeen g_draws[64];
static int g_nDraws = 0;
static uint64_t g_clock = 1000000;
static uint8_t g_manager[0x250], g_policy[0xA0], g_renderer[0x2F8];
// What the engine's draw does with the vertices (BuildRenderingBuffers): nothing without a batch, a vertex or an index; else both
// buffers are written anew, larger ones made first if they are too small. Every write takes new upload memory of the whole buffers.
static int g_uploads = 0;
static int64_t g_uploadBytes = 0;
// The write itself comes later, on the RHI thread, and reads the list's counts again there (exe+0x2AC7DF0): a count that is 0 by then
// leaves the new block empty. g_holds*: what the vertex buffer really holds.
struct DataWrite {
    const void* list;
    bool handed;
};
static DataWrite g_writes[256];
static int g_nWrites = 0, g_holdsVertices = -1;
static const void* g_holdsList = nullptr;
static bool g_dataLayout = true;
static void FakeUpload(uint8_t* policy, const uint8_t* list)
{
    if (!list) return;
    const int32_t batches = At<int32_t>(const_cast<uint8_t*>(list), 0x50), vertices = At<int32_t>(const_cast<uint8_t*>(list), 0x80),
                  indices = At<int32_t>(const_cast<uint8_t*>(list), 0x90);
    if (batches <= 0 || vertices <= 0 || indices <= 0) return;
    if (vertices * 0x2C > At<int32_t>(policy, 0x38)) At<int32_t>(policy, 0x38) = vertices * 0x2C, At<uint64_t>(policy, 0x30) += 0x100;
    if (indices * 4 > At<int32_t>(policy, 0x60)) At<int32_t>(policy, 0x60) = indices * 4, At<uint64_t>(policy, 0x58) += 0x100;
    At<int32_t>(policy, 0x40) = vertices * 0x2C;
    At<int32_t>(policy, 0x68) = indices * 4;
    ++g_uploads;
    g_uploadBytes += At<int32_t>(policy, 0x38) + At<int32_t>(policy, 0x60);
    if (g_nWrites < 256) g_writes[g_nWrites++] = {list, false};
}
static void FakeDraw(void* renderer, void*, void*, void* list, const uint8_t* params)
{
    FakeUpload(static_cast<uint8_t*>(At<void*>(renderer, 0x2F0)), static_cast<const uint8_t*>(list));
    if (g_nDraws >= 64) return;
    DrawSeen& d = g_draws[g_nDraws++];
    d.list = list;
    d.clear = params[0x31];
    memcpy(&d.real, params + 0x18, 8);
    memcpy(&d.world, params + 0x20, 8);
    void* const policy = At<void*>(renderer, 0x2F0);
    d.scenes = At<int32_t>(At<void*>(policy, 0x98), 0x248);
    g_clock += 2000;  // a draw takes 2 ms
}
static void* g_unlocked[64];
static int g_nUnlocked = 0;
static uint64_t FakeUnlock(uint64_t buffer, uint64_t, uint64_t, uint64_t)
{
    if (g_nUnlocked < 64) g_unlocked[g_nUnlocked++] = reinterpret_cast<void*>(buffer);
    At<uint8_t>(reinterpret_cast<void*>(buffer), 0x58) = 0;
    return 0;
}
static int g_passed = 0, g_inCollectSeen = -1;
static bool g_flushInside = false;  // the game's collection function flushes the render thread itself
static void (*g_duringCollect)() = nullptr;  // what the render thread does while the game's collection function runs
static uint64_t FakePass(uint64_t, uint64_t, uint64_t, uint64_t)
{
    if (g_flushInside) {
        g_flushInside = false;
        opf::LoadMoveTestCountsOut c{};
        opf::LoadMoveTestCounts(&c);
        g_inCollectSeen = c.inCollect;
        opf::LoadMoveTestHook(8);
    }
    if (g_duringCollect) {
        void (*const f)() = g_duringCollect;
        g_duringCollect = nullptr;
        f();
    }
    return 0x1230 + static_cast<uint64_t>(++g_passed);
}
static bool g_composite = false;
static bool FakeComposite(void*) { return g_composite; }
static bool g_fences[256], g_fenceDispatched[256];
static int g_nFences = 0, g_fenceReleases = 0, g_nDispatches = 0;
static bool g_fenceNone = false;  // no event comes back (no RHI thread, or the immediate list was not found)
static bool g_dispatchFails = false;  // the hand-over to the RHI thread is not available
static int g_fenceState = 1, g_rhiThread = 1, g_fgQuiet = 1;
static uint32_t g_fgSwitches = 0;
static void* FakeQueueFence()
{
    if (g_fenceNone || g_nFences >= 256) return nullptr;
    g_fences[g_nFences] = g_fenceDispatched[g_nFences] = false;
    return &g_fences[g_nFences++];
}
// the immediate list's queued commands go to the RHI thread: the engine's EndFrame of a real frame, or our own dispatch
static void EngineDispatch()
{
    for (int i = 0; i < g_nFences; ++i) g_fenceDispatched[i] = true;
    for (int i = 0; i < g_nWrites; ++i) g_writes[i].handed = true;
}
static bool FakeDispatch()
{
    if (g_dispatchFails) return false;
    ++g_nDispatches;
    EngineDispatch();
    return true;
}
static bool FakeFenceDone(void* ev) { return !ev || *static_cast<bool*>(ev); }
static void FakeFenceRelease(void*) { ++g_fenceReleases; }
static void FencesPass()  // the RHI thread runs what it was handed, and nothing else
{
    int left = 0;
    for (int i = 0; i < g_nWrites; ++i) {
        if (!g_writes[i].handed) {
            g_writes[left++] = g_writes[i];
            continue;
        }
        g_holdsList = g_writes[i].list;
        g_holdsVertices = At<int32_t>(static_cast<uint8_t*>(const_cast<void*>(g_holdsList)), 0x80);
    }
    g_nWrites = left;
    for (int i = 0; i < g_nFences; ++i) g_fences[i] = g_fences[i] || g_fenceDispatched[i];
}
// the engine's PumpMessagesOutsideMainLoop: its flag is up around its PeekMessage
static bool g_pumpFlag = false;
static BOOL(WINAPI* g_peekMessage)(MSG*, HWND, UINT, UINT, UINT) = nullptr;
static void FakeEnginePump()
{
    const bool saved = g_pumpFlag;
    g_pumpFlag = true;
    MSG message;
    if (g_peekMessage) g_peekMessage(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    g_pumpFlag = saved;
}
static int FakeFenceState() { return g_fenceState; }
static int FakeRhiThread() { return g_rhiThread; }
static int FakeFgQuiet() { return g_fgQuiet; }
static uint32_t FakeFgSwitches() { return g_fgSwitches; }
// every reading moves the clock by this much; a redraw that is in flight ends at the g_clockLeaves'th reading
static uint64_t g_clockStep = 0;
static int g_clockLeaves = 0;
static uint64_t FakeClock()
{
    g_clock += g_clockStep;
    if (g_clockLeaves && --g_clockLeaves == 0) opf::LoadMoveTestHook(18, 0);
    return g_clock;
}
// the process's modules: the one that is loaded (nullptr = none of the names asked for), what a reading of all of them says
// (-1 = not readable, 0 = no swap-chain layer, 1 = one), and what the menu screenshot's own check has said
static const wchar_t* g_loaded = nullptr;
static int g_layers = 0, g_layerReads = 0, g_menuShotLayer = -1;
static bool g_travelFound = true;  // Setup: the travel handler's flush was found
static int g_watch = 1;  // Setup: Windows tells DLL loads (1) or refused to (-1)
static bool FakeModuleLoaded(const wchar_t* name) { return g_loaded && !wcscmp(name, g_loaded); }
static bool FakeReadLayers(const char** layer, char* detail, size_t size)
{
    ++g_layerReads;
    detail[0] = 0;
    if (g_layers < 0) return false;
    *layer = g_layers ? "OptiScaler" : nullptr;
    if (g_layers) snprintf(detail, size, " (dxgi.dll)");
    return true;
}
static int FakeLayerSeen() { return g_menuShotLayer; }
static int FakeType(const void* res) { return *reinterpret_cast<const int*>(static_cast<const uint8_t*>(res) + 0x30); }
static void* g_vtable[3] = {nullptr, nullptr, reinterpret_cast<void*>(&FakeType)};

// the engine's objects
static uint8_t g_items[64 * 24];
static uint8_t* g_chunks[1] = {g_items};
static uint8_t g_objectArray[0x30];
static uint8_t g_objects[8][0x30];
static uint8_t g_resources[8][0x38];
static void SetItem(int index, void* obj, int32_t flags, int32_t serial)
{
    memcpy(g_items + 24 * index, &obj, 8);
    memcpy(g_items + 24 * index + 8, &flags, 4);
    memcpy(g_items + 24 * index + 16, &serial, 4);
}
// a resource struct of the given type naming object `index` (serial = 100 + index); material: a proxy too
static uint8_t* Resource(int slot, int type, int index, bool mask = false)
{
    uint8_t* const r = g_resources[slot];
    memset(r, 0, sizeof g_resources[slot]);
    At<void*>(r, 0) = g_vtable;
    At<int>(r, 0x30) = type;
    if (index >= 0) {
        uint8_t* const obj = g_objects[index % 8];
        At<int32_t>(obj, 0x0C) = index;
        At<void*>(r, 0x08) = obj;
        SetItem(index, obj, 0, 100 + index);
    }
    if (type == 2) At<void*>(r, 0x10) = r + 0x34;
    if (mask) At<void*>(r, 0x20) = r;
    return r;
}
struct FakeList {
    uint8_t bytes[0xA0];
    uint8_t batches[4][0x90];
    void Set(int n)
    {
        memset(bytes, 0, sizeof bytes);
        memset(batches, 0, sizeof batches);
        At<void*>(bytes, 0x48) = batches;
        At<int32_t>(bytes, 0x50) = n;
    }
    void Data(int32_t vertices, int32_t indices)  // the final vertices and indices of the frame
    {
        At<int32_t>(bytes, 0x80) = vertices;
        At<int32_t>(bytes, 0x90) = indices;
    }
    void Batch(int i, uint8_t shader, void* resource, void* custom = nullptr)
    {
        At<void*>(batches[i], 0x40) = resource;
        At<void*>(batches[i], 0x60) = custom;
        batches[i][0x8A] = shader;
    }
};
struct FakeBuffer {
    uint8_t bytes[0x60];
    void* entries[4][2];
    void Set(std::initializer_list<void*> lists)
    {
        memset(bytes, 0, sizeof bytes);
        int n = 0;
        for (void* l : lists) entries[n++][0] = l;
        At<void*>(bytes, 0x10) = entries;
        At<int32_t>(bytes, 0x18) = n;
        bytes[0x58] = 1;  // locked by the game thread when it took the buffer
    }
};
static uint8_t g_viewportInfo[0xF0], g_gameViewport[0x80], g_engine[0xA60], g_page[0xB0];
alignas(8) static uint8_t g_params[0x38];
static int32_t g_dlssValue = 0;
static int32_t* g_dlssPointer = &g_dlssValue;
static int32_t g_flushRunning = 0, g_suspended = 0;
static FakeList g_lists[3];
static FakeBuffer g_buffers[3];

static opf::LoadMoveTestCountsOut Counts()
{
    opf::LoadMoveTestCountsOut c{};
    opf::LoadMoveTestCounts(&c);
    return c;
}
static uint64_t U(void* p) { return reinterpret_cast<uint64_t>(p); }
static void Setup(int mode, int probe)
{
    memset(g_manager, 0, sizeof g_manager);
    memset(g_policy, 0, sizeof g_policy);
    memset(g_renderer, 0, sizeof g_renderer);
    At<int32_t>(g_manager, 0x248) = 3;
    At<void*>(g_policy, 0x98) = g_manager;
    At<uint64_t>(g_policy, 0x30) = 0x10000;  // the engine's two buffers for 50000 vertices and indices, nothing in them yet
    At<uint64_t>(g_policy, 0x58) = 0x20000;
    At<int32_t>(g_policy, 0x38) = 50000 * 0x2C;
    At<int32_t>(g_policy, 0x60) = 50000 * 4;
    g_uploads = g_nWrites = 0;
    g_uploadBytes = 0;
    g_holdsVertices = -1;
    g_holdsList = nullptr;
    At<void*>(g_renderer, 0x2F0) = g_policy;
    memset(g_objectArray, 0, sizeof g_objectArray);
    At<void*>(g_objectArray, 0x10) = g_chunks;
    At<int32_t>(g_objectArray, 0x24) = 64;
    memset(g_items, 0, sizeof g_items);
    memset(g_viewportInfo, 0, sizeof g_viewportInfo);
    At<uint32_t>(g_viewportInfo, 0xB8) = At<uint32_t>(g_viewportInfo, 0xDC) = 3840;
    At<uint32_t>(g_viewportInfo, 0xBC) = At<uint32_t>(g_viewportInfo, 0xE0) = 2160;
    memset(g_gameViewport, 0, sizeof g_gameViewport);
    At<uint32_t>(g_gameViewport, 0x6C) = 2;  // the world is hidden
    memset(g_engine, 0, sizeof g_engine);
    At<void*>(g_engine, 0xA58) = g_gameViewport;
    memset(g_page, 0, sizeof g_page);
    memset(g_params, 0, sizeof g_params);
    At<double>(g_params, 0x18) = 500.0;
    At<double>(g_params, 0x20) = 50.0;
    g_nDraws = g_nUnlocked = g_passed = g_nFences = g_fenceReleases = g_nDispatches = 0;
    g_composite = g_fenceNone = g_dispatchFails = g_flushInside = false;
    g_duringCollect = nullptr;
    g_inCollectSeen = -1;
    g_fenceState = g_rhiThread = g_fgQuiet = 1;
    g_fgSwitches = 0;
    g_dlssValue = g_flushRunning = g_suspended = 0;
    g_dlssPointer = &g_dlssValue;
    g_loaded = nullptr;
    g_layers = g_layerReads = 0;
    g_menuShotLayer = -1;
    opf::LoadMoveTestFakes f{};
    f.objectArray = g_objectArray;
    f.flushRunning = reinterpret_cast<uint8_t*>(&g_flushRunning);
    f.suspended = reinterpret_cast<uint8_t*>(&g_suspended);
    f.dlssData = reinterpret_cast<const uint8_t*>(&g_dlssPointer);
    f.viewportOffset = 0xA58;
    f.draw = reinterpret_cast<void*>(&FakeDraw);
    f.unlock = reinterpret_cast<void*>(&FakeUnlock);
    f.passThrough = reinterpret_cast<void*>(&FakePass);
    f.composite = reinterpret_cast<void*>(&FakeComposite);
    f.queueFence = &FakeQueueFence;
    f.fenceDone = &FakeFenceDone;
    f.fenceRelease = &FakeFenceRelease;
    f.fenceState = &FakeFenceState;
    f.rhiThread = &FakeRhiThread;
    f.fgQuiet = &FakeFgQuiet;
    f.fgSwitches = &FakeFgSwitches;
    f.clockUs = &FakeClock;
    f.dispatch = &FakeDispatch;
    f.pump = &FakeEnginePump;
    f.moduleLoaded = &FakeModuleLoaded;
    f.readLayers = &FakeReadLayers;
    f.layerSeen = &FakeLayerSeen;
    f.moduleWatch = g_watch;
    f.travelFlush = g_travelFound ? opf::Game().base + 0x4899C1E : nullptr;
    f.dataLayout = g_dataLayout;
    f.mode = mode;
    f.probe = probe;
    opf::LoadMoveTestSetup(&f);
}
// one real frame of the game: the game thread's two calls, then the render thread's draw, then the RHI thread's unlock
static void GameThreadFrame(int i, bool viewportDraw = true)
{
    g_buffers[i].Set({g_lists[i].bytes});
    if (viewportDraw) opf::LoadMoveTestHook(4, U(g_engine));
    opf::LoadMoveTestHook(5, U(g_renderer), U(g_buffers[i].bytes));
}
static void RenderDraw(int i)
{
    opf::LoadMoveTestHook(1, U(g_renderer), 0x77, U(g_viewportInfo), U(g_lists[i].bytes), U(g_params));
    EngineDispatch();  // the frame's own EndFrame hands everything queued so far to the RHI thread
}
static void RhiUnlock(int i) { opf::LoadMoveTestHook(2, U(g_buffers[i].bytes)); }
static void Frame(int i)
{
    GameThreadFrame(i);
    RenderDraw(i);
    RhiUnlock(i);
}
static void Heartbeat(uint64_t afterUs)
{
    g_clock += afterUs;
    opf::LoadMoveTestHook(3);
}
static uint64_t Refused(Why w) { return Counts().refused[static_cast<int>(w)]; }
static uint64_t Blocked(Why w) { return Counts().blocked[static_cast<int>(w)]; }

// ---- the barrier: a second thread "in flight", and a window message it sends to the waiting thread ----
// (user32 through GetProcAddress: the DLL's sources import kernel32 only, the self-test is built the same way)
static std::atomic<int> g_messageSeen{0};
static LRESULT(WINAPI* g_defWindowProc)(HWND, UINT, WPARAM, LPARAM) = nullptr;
static LRESULT CALLBACK BarrierWndProc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m == WM_APP + 7) {
        g_messageSeen.store(g_pumpFlag ? 1 : 2);  // 1 = it arrived inside the engine's pump, with its flag up
        return 42;
    }
    return g_defWindowProc(w, m, a, b);
}

static void Sites(const opf::GameModule& game)
{
    using namespace opf;
    LoadMoveSites s{};
    const char* why = "";
    const bool found = FindLoadMove(game, &s, &why);
    Check(found, "loadmove: the eleven hook sites, the layout anchors and the engine's variables found, each exactly once");
    if (!found) {
        printf("      not found: %s\n", why);
        return;
    }
    const auto rva = [&](const uint8_t* p) { return static_cast<uint32_t>(p - game.base); };
    printf("      DrawWindow exe+0x%X, Unlock exe+0x%X, heartbeat exe+0x%X, RedrawViewports exe+0x%X, DrawWindows_Private exe+0x%X,\n"
           "      switch exe+0x%X, hide exe+0x%X, flush exe+0x%X, EndFrame exe+0x%X, collection thunks exe+0x%X / exe+0x%X, DLSS-G data %s\n",
           rva(s.drawWindow), rva(s.unlock), rva(s.heartbeat), rva(s.redrawViewports), rva(s.drawWindowsPrivate), rva(s.worldSwitch),
           rva(s.pageHide), rva(s.flush), rva(s.endFrame), rva(s.collectFull), rva(s.collectStep), s.dlssData ? "found" : "NOT found");
    if (game.timeDateStamp == 0xF19077A4u) {
        Check(rva(s.drawWindow) == 0x2ADC150 && rva(s.unlock) == 0x123A930 && rva(s.heartbeat) == 0x26A82D0 && rva(s.redrawViewports) == 0x31BC8E0 &&
                  rva(s.drawWindowsPrivate) == 0x2ADEC00,
              "loadmove: DrawWindow, Unlock, heartbeat, RedrawViewports, DrawWindows_Private at their build 19115871 addresses");
        Check(rva(s.worldSwitch) == 0x45893F0 && rva(s.pageHide) == 0x45896F0 && rva(s.flush) == 0x26BC840 && rva(s.collectGarbage) == 0x1019540 &&
                  rva(s.collectFull) == 0x10195D0 && rva(s.collectStep) == 0x10195E0,
              "loadmove: the world-drawing switch, the hide function, FlushRenderingCommands, CollectGarbage and its two thunks at theirs");
        Check(rva(s.buildBuffers) == 0x2ACDDA0, "loadmove: BuildRenderingBuffers (the picture's vertex and index buffers) at its build 19115871 address");
        Check(s.dataLayout, "loadmove: BuildRenderingBuffers' write is as expected (optional: without it the extra pictures send their vertices)");
        Check(rva(s.compositeTest) == 0x2ACF790 && rva(s.drawElements) == 0x2AD7650 && rva(s.suspended) == 0x900E970 && rva(s.flushRunning) == 0x9215604 &&
                  s.viewportOffset == 0xA58,
              "loadmove: the HDR composition test, the batch draw function, \"suspended\", \"flush running\", GameViewport +0xA58");
        Check(s.travelFlush && rva(s.travelFlush) == 0x4899C1E,
              "loadmove: the travel handler's flush returns to exe+0x4899C1E (found by pattern: its call goes to FlushRenderingCommands, "
              "\"SeamlessTravelHandlers\" is read right after it)");
        Check(s.dlssData && rva(s.dlssData) == 0x92CB6F8, "loadmove: r.Streamline.DLSSG.Enable's data pointer at exe+0x92CB6F8 (found by its name)");
    }
    Check(game.text.Contains(s.endFrame) && s.endFrame[0] == 0x48 && s.endFrame[1] == 0x89 && s.endFrame[4] == 0x18 && s.endFrame == FrameFenceEndFrame(),
          "loadmove: EndFrame is the one the frame fence found, with a five-byte first instruction");
    // the fence's hand-over to the RHI thread (the engine's inlined ImmediateFlush(DispatchToRHIThread)) and the engine's pump
    FindImmediateCommandList();
    const char* dispatchWhy = "";
    const bool dispatch = FindImmediateDispatch(&dispatchWhy);
    uint8_t *exec = nullptr, *sw = nullptr, *rhi = nullptr;
    size_t sites = 0, inEndFrame = 0;
    ImmediateDispatchForTest(&exec, &sw, &rhi, &sites, &inEndFrame);
    Check(dispatch && sites >= 2 && inEndFrame >= 1 && game.text.Contains(exec) && game.text.Contains(sw) && game.data.Contains(rhi),
          "loadmove: the engine's dispatch of the immediate command list found: every site agrees, one of them in EndFrame");
    if (!dispatch) printf("      not found: %s\n", dispatchWhy);
    else printf("      ExecuteAndReset exe+0x%X, SwitchPipeline exe+0x%X, GDynamicRHI exe+0x%X, %zu sites (%zu in EndFrame); message pump exe+0x%X, flag exe+0x%X\n",
                rva(exec), rva(sw), rva(rhi), sites, inEndFrame, rva(s.pump), rva(s.pumpFlag));
    Check(game.text.Contains(s.pump) && game.data.Contains(s.pumpFlag) && s.pump[0x1F] == 0xC7 && s.pump[0x25] == 0x40,
          "loadmove: the engine's message pump for waits found: one flag set and restored around a PeekMessage for sent messages only");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(dispatch && rva(exec) == 0x2657780 && rva(sw) == 0x2660A60 && rva(rhi) == 0x9206108 && sites == 7 && inEndFrame == 2 &&
                  rva(s.pump) == 0xF51E20 && rva(s.pumpFlag) == 0x903C64B,
              "loadmove: ExecuteAndReset, SwitchPipeline, GDynamicRHI (7 sites, 2 in EndFrame), the pump and its flag at their build 19115871 addresses");
    Check(s.collectFull[0] == 0xE9 && s.collectStep[0] == 0xE9 && game.text.Contains(RipTarget(s.collectFull, 1, 5)) &&
              game.text.Contains(RipTarget(s.collectStep, 1, 5)) && RipTarget(s.collectFull, 1, 5) != RipTarget(s.collectStep, 1, 5),
          "loadmove: the two collection thunks are plain jumps to two different functions in the game's code");
    // the two prologues with a RIP-relative instruction: moved, the instruction still names the same variable
    uint8_t out[40];
    uint8_t* const near1 = s.heartbeat + 0x1234567;
    size_t n = LoadMoveTestTrampoline(s.heartbeat, 11, 7, 11, out, near1);
    int32_t disp = 0;
    memcpy(&disp, out + 7, 4);
    const uint8_t* resume = nullptr;
    memcpy(&resume, out + 17, 8);
    Check(n == 25 && memcmp(out, s.heartbeat, 7) == 0 && near1 + 11 + disp == RipTarget(s.heartbeat + 4, 3, 7) && out[11] == 0xFF && out[12] == 0x25 &&
              resume == s.heartbeat + 11,
          "loadmove: the heartbeat's moved first 11 bytes still count down the same variable and continue at +11");
    uint8_t* const near2 = s.flush - 0x2345678;
    n = LoadMoveTestTrampoline(s.flush, 11, 6, 11, out, near2);
    memcpy(&disp, out + 6, 4);
    Check(n == 25 && near2 + 11 + disp == RipTarget(s.flush + 4, 2, 7) && out[10] == 0x00 && out[4] == 0x80 && out[5] == 0x3D,
          "loadmove: FlushRenderingCommands' moved first 11 bytes still test the same variable");
    Check(LoadMoveTestTrampoline(s.flush, 11, 6, 11, out, s.flush + 0x100000000ull) == 0, "loadmove: a trampoline out of reach is refused");
    n = LoadMoveTestTrampoline(s.unlock, 5, -1, 0, out, near1);
    Check(n == 19 && memcmp(out, s.unlock, 5) == 0, "loadmove: a plain five-byte prologue is moved as it is");
}

static void Rules()
{
    // ---- frame records and the gate ----
    {
        Records rec;
        int listA = 0, listB = 0;
        const void* la[1] = {&listA};
        const void* lb[1] = {&listB};
        const uint32_t id1 = rec.ViewportDraw(true);
        RecordView v;
        Check(rec.Newest() == id1 && rec.Read(id1, &v) && v.viewportDrawn && v.hideBit && !v.posted,
              "loadmove: a viewport draw opens a record at once (the gate closes for the frame before)");
        Check(!rec.FindByList(&listA, &v), "loadmove: a record that is not posted names no list");
        Check(rec.Post(la, 1, true, 5, 2) == id1 && rec.Read(id1, &v) && v.posted && !v.exited && v.pageUp && v.nLists == 1 && v.flushAtPost == 5 && v.gcEpoch == 2,
              "loadmove: the Slate draw completes the open record with its list, the flush count and the collection count");
        rec.Exit(6);
        Check(rec.Read(id1, &v) && v.exited && v.flushAtExit == 6 && rec.FindByList(&listA, &v) && v.id == id1,
              "loadmove: the record carries the flush count at exit and is found by its list");
        const uint32_t id2 = rec.Post(lb, 1, false, 6, 2);  // the game's nested tick: a Slate draw with no viewport draw before it
        rec.Exit(6);
        Check(id2 == id1 + 1 && rec.Read(id2, &v) && !v.viewportDrawn && !v.pageUp && rec.FindByList(&listA, &v) && v.id == id1,
              "loadmove: a Slate draw with no viewport draw before it gets its own record, marked so");
        for (int i = 0; i < 8; ++i) {
            rec.ViewportDraw(true);
            rec.Post(lb, 1, true, 6, 2);
            rec.Exit(6);
        }
        Check(!rec.Read(id1, &v) && !rec.FindByList(&listA, &v) && rec.FindByList(&listB, &v) && v.id == rec.Newest(),
              "loadmove: a record overwritten by the ring is gone; the newest record naming a list is the one found");

        GateIn in;
        in.on = in.captureValid = in.holdConfirmed = in.pageUp = in.recordExited = in.fencesPassed = in.inFrame = true;
        in.captureRecord = in.newestRecord = 7;
        in.flushSeq = in.flushAtPost = in.flushAtExit = 3;
        Check(Gate(in) == Why::Go, "loadmove gate: open when every rule is met");
        const auto with = [&](auto&& change) {
            GateIn g2 = in;
            change(g2);
            return Gate(g2);
        };
        Check(with([](GateIn& x) { x.on = false; }) == Why::Off && with([](GateIn& x) { x.captureValid = false; }) == Why::NoCapture &&
                  with([](GateIn& x) { x.pageUp = false; }) == Why::Page,
              "loadmove gate: shut when off, without a frame, without a loading screen");
        Check(with([](GateIn& x) { x.newestRecord = 8; }) == Why::Record && with([](GateIn& x) { x.inPost = true; }) == Why::InPost &&
                  with([](GateIn& x) { x.recordExited = false; }) == Why::InPost,
              "loadmove gate: shut from the moment the game thread starts the next frame's draw, and inside the Slate draw");
        Check(with([](GateIn& x) { x.flushSeq = 4; }) == Why::Flush && with([](GateIn& x) { x.flushAtExit = 4; x.flushSeq = 4; }) == Why::Flush,
              "loadmove gate: shut by a flush after the frame, and by a flush inside its Slate draw");
        Check(with([](GateIn& x) { x.gcPause = 1; }) == Why::Gc && with([](GateIn& x) { x.engineFlush = true; }) == Why::Suspended &&
                  with([](GateIn& x) { x.suspended = true; }) == Why::Suspended && with([](GateIn& x) { x.inFrame = false; }) == Why::Frame,
              "loadmove gate: shut in a collection, in the engine's own flush or suspend, outside a render frame");
        Check(with([](GateIn& x) { x.holdConfirmed = false; }) == Why::Hold && with([](GateIn& x) { x.fencesPassed = false; }) == Why::Fence &&
                  with([](GateIn& x) { x.minimised = true; }) == Why::Minimised && with([](GateIn& x) { x.sizeSame = false; }) == Why::Size,
              "loadmove gate: shut until the RHI thread holds the buffer and has passed the fences; when minimised; after a resize");
    }
    // ---- the hold ----
    for (int nBuffers : {3, 6}) {
        struct Buf {
            const void* list;
            bool locked;
        };
        static Buf bufs[8];
        static void* order[64];
        static int nOrder;
        nOrder = 0;
        int lists[8] = {};
        for (int i = 0; i < 8; ++i) bufs[i] = {&lists[i], false};
        Hold hold;
        hold.on.store(true);
        const auto listsOf = [](void* b, const void** out, uint32_t) {
            out[0] = static_cast<Buf*>(b)->list;
            return 1u;
        };
        const auto unlock = [](void* b) {
            static_cast<Buf*>(b)->locked = false;
            order[nOrder++] = b;
        };
        const auto locked = [](void* b) { return static_cast<Buf*>(b)->locked; };
        bool ok = true;
        // frames go round the buffers; every frame is captured: its buffer is kept until the next frame's unlock
        for (int f = 0; f < 20; ++f) {
            Buf& b = bufs[f % nBuffers];
            ok = ok && !b.locked;  // the game thread found it free (stock: one frame's buffer is back before it comes round)
            b.locked = true;
            hold.Know(b.list);
            hold.named.store(b.list);
            const int before = nOrder;
            hold.OnUnlock(&b, listsOf, unlock, locked);
            ok = ok && b.locked && hold.heldList.load() == b.list;
            if (f) ok = ok && nOrder == before + 1 && order[before] == &bufs[(f - 1) % nBuffers];
            else ok = ok && nOrder == before;
        }
        Check(ok && hold.kept.load() == 20 && hold.released.load() == 19 && hold.faults.load() == 0,
              nBuffers == 3 ? "loadmove hold: with 3 draw buffers each frame's buffer stays locked exactly until the next frame's unlock"
                            : "loadmove hold: the same with 6 draw buffers (frame generation's set)");
        // a buffer the render thread never drew (3D widgets, the movie player): passes, the hold is untouched
        int foreignList = 0;
        Buf foreign{&foreignList, true};
        int before = nOrder;
        hold.OnUnlock(&foreign, listsOf, unlock, locked);
        Check(nOrder == before + 1 && order[before] == &foreign && hold.heldBuffer == &bufs[19 % nBuffers] && hold.foreign.load() == 1,
              "loadmove hold: another renderer's buffer is unlocked at once and releases nothing");
        // a refused frame after a captured one: the kept buffer goes first, the new one right after
        Buf& next = bufs[20 % nBuffers];
        next.locked = true;
        hold.named.store(nullptr);
        before = nOrder;
        hold.OnUnlock(&next, listsOf, unlock, locked);
        Check(nOrder == before + 2 && order[before] == &bufs[19 % nBuffers] && order[before + 1] == &next && !hold.heldBuffer && !hold.heldList.load(),
              "loadmove hold: a frame that is not taken releases the kept buffer first and is unlocked itself");
        // the RHI thread is late: the render thread has named frame B before A's unlock runs
        Buf &a = bufs[0], &b = bufs[1];
        a.locked = b.locked = true;
        hold.named.store(b.list);
        before = nOrder;
        hold.OnUnlock(&a, listsOf, unlock, locked);
        hold.OnUnlock(&b, listsOf, unlock, locked);
        Check(nOrder == before + 1 && order[before] == &a && b.locked && hold.heldList.load() == b.list,
              "loadmove hold: an RHI thread that is a frame behind keeps only the buffer that is named now");
        // the key goes off with a buffer kept: it goes at the next unlock and nothing new is kept
        hold.on.store(false);
        a.locked = true;
        hold.named.store(a.list);
        before = nOrder;
        hold.OnUnlock(&a, listsOf, unlock, locked);
        Check(nOrder == before + 2 && order[before] == &b && order[before + 1] == &a && !hold.heldBuffer,
              "loadmove hold: switched off with a buffer kept, the next unlock releases it and keeps nothing");
        hold.on.store(true);
        before = nOrder;
        hold.OnUnlock(&a, listsOf, unlock, locked);  // not locked: stock never does this
        Check(hold.faults.load() == 1 && !hold.on.load() && nOrder == before + 1, "loadmove hold: an unlock of a buffer that is not locked switches the hold off");
    }
    // the set of known lists: the engine makes new lists at every world clean-up, so any number of addresses comes by
    {
        struct Buf {
            const void* list;
            bool locked;
        };
        static Buf bufs[3];
        static int nUnlocks;
        nUnlocks = 0;
        static int addresses[400];
        Hold hold;
        hold.on.store(true);
        const auto listsOf = [](void* b, const void** out, uint32_t) {
            out[0] = static_cast<Buf*>(b)->list;
            return 1u;
        };
        const auto unlock = [](void* b) {
            static_cast<Buf*>(b)->locked = false;
            ++nUnlocks;
        };
        const auto locked = [](void* b) { return static_cast<Buf*>(b)->locked; };
        for (int i = 0; i < 20; ++i) hold.Know(&addresses[i]);
        bool newest = true;
        for (int i = 4; i < 20; ++i) newest = newest && hold.IsKnown(&addresses[i]);
        Check(newest && !hold.IsKnown(&addresses[0]) && !hold.IsKnown(&addresses[3]) && hold.nKnown.load() == 20,
              "loadmove hold: the set of known lists keeps the newest 16 and replaces its oldest entry (it never fills up)");
        hold.Know(&addresses[19]);
        Check(hold.nKnown.load() == 20 && hold.IsKnown(&addresses[4]), "loadmove hold: a list that is known already takes no new place");
        // 100 world clean-ups: every buffer gets a new list each time, three frames in between; the hold works as on day one
        bool ok = true;
        int next = 20, frames = 0;
        for (int cleanup = 0; cleanup < 100 && ok; ++cleanup) {
            for (Buf& b : bufs)
                if (!b.locked) b.list = &addresses[next++];  // the engine empties the list pool of a buffer it has locked itself, never the kept one's
            for (int f = 0; f < 3; ++f, ++frames) {
                Buf& b = bufs[frames % 3];
                ok = ok && !b.locked;
                b.locked = true;
                hold.Know(b.list);
                hold.named.store(b.list);
                hold.OnUnlock(&b, listsOf, unlock, locked);
                ok = ok && b.locked && hold.heldList.load() == b.list && nUnlocks == frames;
            }
        }
        Check(ok && hold.on.load() && hold.faults.load() == 0 && hold.kept.load() == 300 && hold.released.load() == 299 && hold.foreign.load() == 0 &&
                  next == 221 && hold.nKnown.load() >= 221,
              "loadmove hold: 201 new list addresses over 100 world clean-ups: every frame's buffer is still kept and released in order");
    }
    // ---- the collection barrier ----
    {
        Barrier barrier;
        Check(barrier.Enter(), "loadmove barrier: a redraw may start when no collection runs");
        barrier.Leave();
        const HMODULE u32 = LoadLibraryW(L"user32.dll");
        const auto fn = [&](const char* name) { return u32 ? GetProcAddress(u32, name) : nullptr; };
        g_defWindowProc = reinterpret_cast<decltype(g_defWindowProc)>(fn("DefWindowProcW"));
        const auto registerClass = reinterpret_cast<ATOM(WINAPI*)(const WNDCLASSW*)>(fn("RegisterClassW"));
        const auto unregisterClass = reinterpret_cast<BOOL(WINAPI*)(LPCWSTR, HINSTANCE)>(fn("UnregisterClassW"));
        const auto createWindow = reinterpret_cast<HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID)>(
            fn("CreateWindowExW"));
        const auto destroyWindow = reinterpret_cast<BOOL(WINAPI*)(HWND)>(fn("DestroyWindow"));
        const auto sendTimeout = reinterpret_cast<LRESULT(WINAPI*)(HWND, UINT, WPARAM, LPARAM, UINT, UINT, PDWORD_PTR)>(fn("SendMessageTimeoutW"));
        g_peekMessage = reinterpret_cast<decltype(g_peekMessage)>(fn("PeekMessageW"));
        const bool user = g_defWindowProc && registerClass && unregisterClass && createWindow && destroyWindow && sendTimeout && g_peekMessage;
        WNDCLASSW wc{};
        wc.lpfnWndProc = &BarrierWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"OpfLoadMoveSelfTest";
        if (user) registerClass(&wc);
        const HWND window = user ? createWindow(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr) : nullptr;
        std::atomic<int> stage{0};
        std::atomic<LRESULT> answer{0};
        std::atomic<bool> sentInFlight{false};
        std::thread redraw([&] {
            const bool in = barrier.Enter();  // "a redraw is in flight"
            stage.store(in ? 1 : -1);
            while (barrier.gcPause.load() == 0) Sleep(1);  // until the collection waits at the barrier
            // a present without an RHI thread: DXGI sends the game thread's window a message and waits for the answer
            DWORD_PTR result = 0;
            if (window && sendTimeout(window, WM_APP + 7, 0, 0, SMTO_NORMAL, 3000, &result)) answer.store(static_cast<LRESULT>(result));
            sentInFlight.store(barrier.inFlight.load() == 1);
            Sleep(20);
            barrier.Leave();
            stage.store(2);
        });
        while (stage.load() == 0) Sleep(1);
        const uint32_t waits = barrier.Stop([] { opf::LoadMoveTestPump(&FakeEnginePump); });
        const int stageAtReturn = stage.load();
        const bool entered = barrier.Enter();
        barrier.Resume();
        redraw.join();
        Check(waits > 0 && barrier.inFlight.load() == 0 && (stageAtReturn == 2 || barrier.inFlight.load() == 0),
              "loadmove barrier: a collection waits until the redraw in flight has left");
        Check(g_messageSeen.load() == 1 && answer.load() == 42 && sentInFlight.load() && !g_pumpFlag,
              "loadmove barrier: a window message sent to the waiting thread from inside the redraw is answered (no deadlock), and it "
              "arrives inside the engine's own pump with its flag up (the engine then queues it instead of handling it in the collection)");
        Check(!FlushAllowed(0, 0) && !FlushAllowed(0x1234, 0) && !FlushAllowed(0, 0x1234) && !FlushAllowed(0x1235, 0x1234) && FlushAllowed(0x1234, 0x1234),
              "loadmove flush rule: only the one caller named by the lab key is let through; no key, or a caller outside the game's code, never");
        Check(!entered && barrier.Enter(), "loadmove barrier: no redraw starts while the collection runs; one may after it");
        barrier.Leave();
        if (window) destroyWindow(window);
        if (user) unregisterClass(wc.lpszClassName, wc.hInstance);
    }
    // ---- what a redraw reads: the resource checks ----
    {
        static uint8_t object[0x30], other[0x30], resource[0x38];
        static ObjItem item;
        void* const obj = object;
        void* const proxy = resource + 0x30;
        memcpy(resource + kResObject, &obj, 8);
        memcpy(resource + kResProxy, &proxy, 8);
        ResEntry e;
        e.res = resource;
        e.obj = object;
        e.proxy = resource + 0x30;
        e.index = 5;
        e.serial = 77;
        e.material = true;
        item = {object, 0, 77, true};
        const auto itemOf = [](int32_t index) { return index == 5 ? item : ObjItem{}; };
        Check(ResStill(e, itemOf), "loadmove resources: same struct, same object, same slot and serial number: still good");
        item.serial = 78;
        const bool serial = ResStill(e, itemOf);
        item = {other, 0, 77, true};
        const bool slot = ResStill(e, itemOf);
        item = {object, 1 << 21, 77, true};
        const bool garbage = ResStill(e, itemOf);
        item = {object, 1 << 28, 77, true};
        const bool unreachable = ResStill(e, itemOf);
        item = {object, 0, 77, true};
        e.index = 6;
        const bool range = ResStill(e, itemOf);
        e.index = 5;
        Check(!serial && !slot && !garbage && !unreachable && !range && ResStill(e, itemOf),
              "loadmove resources: another serial number, another object in the slot, Garbage, Unreachable, a slot out of range: gone");
        void* const proxy2 = resource + 0x31;
        memcpy(resource + kResProxy, &proxy2, 8);
        const bool proxyChanged = ResStill(e, itemOf);
        memcpy(resource + kResProxy, &proxy, 8);
        void* const obj2 = other;
        memcpy(resource + kResObject, &obj2, 8);
        const bool reused = ResStill(e, itemOf);
        Check(!proxyChanged && !reused, "loadmove resources: a struct that names another proxy or another object (reused) is gone");
        ResEntry none;
        static uint8_t empty[0x38];
        none.res = empty;
        Check(ResStill(none, itemOf), "loadmove resources: a texture struct that named no object and still names none is good");
    }
    // ---- batch kinds ----
    {
        Why why;
        const bool plain = ClassifyBatch(0, false, false, -1, false, &why) == BatchKind::Plain && why == Why::Go;
        const bool texture = ClassifyBatch(1, false, false, 1, false, &why) == BatchKind::Texture;
        const bool material = ClassifyBatch(0, false, false, 2, false, &why) == BatchKind::Material;
        const bool font = ClassifyBatch(2, false, false, 0, false, &why) == BatchKind::Font && ClassifyBatch(3, false, false, 0, false, &why) == BatchKind::Font;
        Check(plain && texture && material && font, "loadmove batches: plain, object texture, material and font atlas batches are redrawn");
        const bool custom = ClassifyBatch(0, true, false, -1, false, &why) == BatchKind::Refused && why == Why::Kind;
        const bool instanced = ClassifyBatch(0, false, true, 1, false, &why) == BatchKind::Refused;
        const bool post = ClassifyBatch(6, false, false, 3, false, &why) == BatchKind::Refused && ClassifyBatch(0, false, false, 3, false, &why) == BatchKind::Refused;
        const bool native = ClassifyBatch(0, false, false, 0, false, &why) == BatchKind::Refused;
        const bool masked = ClassifyBatch(0, false, false, 2, true, &why) == BatchKind::Refused && why == Why::Kind;
        const bool fontMaterial = ClassifyBatch(2, false, false, 2, false, &why) == BatchKind::Refused && why == Why::FontMaterial;
        const bool unknown = ClassifyBatch(9, false, false, -1, false, &why) == BatchKind::Refused && ClassifyBatch(0, false, false, 4, false, &why) == BatchKind::Refused;
        Check(custom && instanced && post && native && masked && fontMaterial && unknown,
              "loadmove batches: a custom drawer, instancing, post-process, a native texture outside text, a masked material, text with a "
              "material, an unknown shader or resource type refuse the frame");
    }
    // ---- time ----
    {
        ShownTime t;
        double w = 100.2;
        const bool before = t.Clamp(&w);
        const double r1 = t.Redraw(100.0, 0.5), r2 = t.Redraw(100.0, 0.3), r3 = t.Redraw(100.0, 0.75), r4 = t.Redraw(100.0, -1.0);
        w = 100.2;
        const bool clamped = t.Clamp(&w);
        double later = 100.9;
        const bool free = t.Clamp(&later);
        t.PageDown();
        double w2 = 3.0;
        Check(!before && r1 == 100.5 && r2 == 100.5 && r3 == 100.75 && r4 == 100.75 && clamped && w == 100.75 && !free && later == 100.9 && !t.Clamp(&w2),
              "loadmove time: the shown time never steps back over redraws and the next real frames; the clamp ends with the loading screen");
    }
    // ---- pacing ----
    {
        Pacer p;
        PacerCfg cfg;
        uint64_t t = 1000000;
        p.RealPresent(t);
        Check(p.StartUs() == 22000 && p.Want(t + 21000, cfg) == Why::Pace && p.Want(t + 22000, cfg) == Why::Go,
              "loadmove pacing: the first redraw comes 22 ms after the last real frame when the frame time is not known yet");
        for (int i = 0; i < 8; ++i) p.RealPresent(t += 20000);  // the game runs at 50 fps
        Check(p.MedianUs() == 20000 && p.StartUs() == 30000 && p.Want(t + 29000, cfg) == Why::Pace && p.Want(t + 30000, cfg) == Why::Go,
              "loadmove pacing: ... and after one and a half usual frame times when it is (a 50 fps game: 30 ms)");
        p.Redraw(t + 32000, 2000);
        Check(p.Want(t + 32000 + 15000, cfg) == Why::Pace && p.Want(t + 32000 + 15500, cfg) == Why::Go, "loadmove pacing: redraws are at least 15.5 ms apart");
        uint64_t at = t + 48000;
        p.Redraw(at, 9000);  // a slow one (over 8 ms)
        int skipped = 0;
        for (int i = 0; i < 6; ++i) {
            at += 16000;
            if (p.Want(at, cfg) == Why::Pace) ++skipped;
            else break;
        }
        Check(skipped == 4, "loadmove pacing: after a redraw of more than 8 ms the next four slots are left out");
        p.Redraw(at, 1000);
        const uint64_t run = p.runStartUs;
        const bool full = p.Want(run + 7900000, cfg) == Why::Go;
        p.lastPresentUs = run + 8100000;
        const bool slowTooSoon = p.Want(run + 8100000 + 50000, cfg) == Why::Pace, slowGo = p.Want(run + 8100000 + 100000, cfg) == Why::Go;
        p.lastPresentUs = run + 30000000;
        const bool over = p.Want(run + 30200000, cfg) == Why::Pace && p.Want(run + 40000000, cfg) == Why::Pace;
        p.RealPresent(run + 41000000);
        Check(full && slowTooSoon && slowGo && over && p.Want(run + 41000000 + 1000000, cfg) == Why::Go,
              "loadmove pacing: full pace for 8 s without a real frame, then one per 100 ms, none after 30 s; a real frame re-arms it");
        Pacer q;
        q.RealPresent(1000);
        for (int i = 0; i < 10; ++i) q.Redraw(2000 + 20000ull * i, i < 6 ? 9000u : 1000u);
        const bool stopped = q.Want(100000000, cfg) == Why::Slow;
        q.Page();
        q.RealPresent(100000000);
        Check(stopped && q.Want(100100000, cfg) == Why::Go, "loadmove pacing: mostly slow redraws stop them for this loading screen only");
    }
    // ---- frame generation ----
    {
        FgIn f;
        f.offFrames = 1;
        f.dlssSetting = 0;
        f.layerLooked = true;
        const bool go = FgRule(f) == FgVerdict::Go;
        const auto with = [&](auto&& change) {
            FgIn x = f;
            change(x);
            return FgRule(x);
        };
        Check(go && with([](FgIn& x) { x.quiet = 0; }) == FgVerdict::Pause && with([](FgIn& x) { x.quiet = -1; }) == FgVerdict::Pause &&
                  with([](FgIn& x) { x.switchesNow = 1; }) == FgVerdict::Pause && with([](FgIn& x) { x.offFrames = 0; }) == FgVerdict::Pause &&
                  with([](FgIn& x) { x.need = 2; }) == FgVerdict::Pause,
              "loadmove frame generation: a redraw needs AMD's configured off, no change since the frame, and enough frames drawn with it off");
        Check(with([](FgIn& x) { x.pageHasCapture = true; x.switchesNow = x.switchesAtCapture = 2; x.switchesAtPageFirst = 1; }) == FgVerdict::StopPage &&
                  with([](FgIn& x) { x.pageHasCapture = true; }) == FgVerdict::Go,
              "loadmove frame generation: a change after the loading screen's first frame ends its redraws");
        Check(with([](FgIn& x) { x.dlssSetting = 1; }) == FgVerdict::OffSession &&
                  with([](FgIn& x) { x.dlssSetting = -1; x.dlssLibrary = true; }) == FgVerdict::Pause &&
                  with([](FgIn& x) { x.dlssSetting = 0; x.dlssLibrary = true; }) == FgVerdict::Go &&
                  with([](FgIn& x) { x.dlssSetting = -1; }) == FgVerdict::Go && with([](FgIn& x) { x.dlssSetting = 1; x.key = 3; }) == FgVerdict::Go,
              "loadmove frame generation: DLSS frame generation on switches the fix off; its library loaded counts as on only when the setting is unknown");
        // another maker's generator, a layer, "not looked yet": no at every value of the DLSS setting, and only lab value 3 passes
        bool foreign = true, unread = true, lab = true;
        for (int setting = -1; setting <= 1; ++setting) {
            const FgVerdict no = setting > 0 ? FgVerdict::OffSession : FgVerdict::Pause;
            FgIn x = f;
            x.dlssSetting = setting;
            x.foreignGenerator = true;
            foreign = foreign && FgRule(x) == no && OtherFgRule(x) == (setting > 0 ? Why::Dlss : Why::OtherFg);
            x.key = 3;
            lab = lab && FgRule(x) == FgVerdict::Go;
            x = f;
            x.dlssSetting = setting;
            x.layerLooked = false;
            unread = unread && FgRule(x) == no && OtherFgRule(x) == (setting > 0 ? Why::Dlss : Why::LayerUnread);
            x.key = 3;
            lab = lab && FgRule(x) == FgVerdict::Go;
        }
        Check(foreign, "loadmove frame generation: another maker's generator or a swap-chain layer is refused whatever the DLSS setting says");
        Check(unread && OtherFgRule(OtherFg{}) == Why::LayerUnread, "loadmove frame generation: \"the modules were not read yet\" is refused the same way");
        Check(lab, "loadmove frame generation: only lab value 3 does not look at other makers'");
    }
}

// a collection between the frame's post and its draw (the travel step starts with one): the frame is taken all the same
static void Collections()
{
    using namespace opf;
    const auto start = [](int probe) {
        Setup(1, probe);
        g_lists[0].Set(2);
        g_lists[0].Batch(0, 1, Resource(0, 1, 5));
        g_lists[0].Batch(1, 0, Resource(1, 2, 6));
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
    };
    const auto redrawn = [] {  // the RHI thread catches up, then the game thread is stuck
        RhiUnlock(0);
        FencesPass();
        Heartbeat(23000);
        return Counts().redraws + Counts().dryRedraws;
    };
    for (const int probe : {0, 1}) {
        start(probe);
        GameThreadFrame(0);
        LoadMoveTestHook(10);
        RenderDraw(0);
        const bool taken = Counts().captures == 1 && Counts().gcCaptures == 1 && Refused(Why::Gc) == 0;
        Check(taken && redrawn() == 1, probe ? "loadmove probe: a frame drawn after a collection that began behind its post is taken and counted"
                                             : "loadmove hooks: a frame drawn after a collection that began behind its post is taken and redrawn");
    }
    start(0);
    GameThreadFrame(0);
    g_duringCollect = [] {  // while objects are being marked every one of them can read as unreachable
        SetItem(5, g_objects[5], 1 << 28, 105);
        SetItem(6, g_objects[6], 1 << 28, 106);
        RenderDraw(0);
        SetItem(5, g_objects[5], 0, 105);
        SetItem(6, g_objects[6], 0, 106);
    };
    LoadMoveTestHook(10);
    const bool taken = Counts().captures == 1 && Counts().gcCaptures == 1;
    Check(taken && redrawn() == 1, "loadmove hooks: a frame drawn while a collection runs is taken; its marks are not final and are not looked at");
    start(0);
    GameThreadFrame(0);
    g_duringCollect = [] { RenderDraw(0); };
    LoadMoveTestHook(10);
    SetItem(6, nullptr, 0, 0);  // that collection freed the material
    const bool lost = Counts().captures == 1 && redrawn() == 0 && Blocked(Why::Lost) == 1 && !Counts().captureValid;
    start(0);
    GameThreadFrame(0);
    LoadMoveTestHook(10);
    SetItem(5, g_objects[5], 1 << 28, 105);  // found dead, not freed yet
    RenderDraw(0);
    const bool dead = Counts().captures == 0 && Refused(Why::Lost) == 1;
    start(0);
    GameThreadFrame(0);
    LoadMoveTestHook(10);
    At<void*>(g_resources[0], 0x08) = nullptr;  // the resource struct was emptied behind the collection
    RenderDraw(0);
    const bool empty = Counts().captures == 0 && Refused(Why::Lost) == 1;
    start(0);
    At<void*>(g_resources[0], 0x08) = nullptr;
    Frame(0);
    const bool never = Counts().captures == 1 && Counts().gcCaptures == 0;  // it never had one: no collection in between
    Check(lost && dead && empty && never, "loadmove hooks: what such a collection freed, found dead or emptied is never redrawn");
}

// what a stretch without a picture is said to be made of, and heartbeats before the render thread is known
// a frame with this many textures: taken up to 128, refused with a reason of its own above
static void Many()
{
    using namespace opf;
    static uint8_t batches[129][0x90], resources[129][0x38];
    const auto frame = [](int n) {
        Setup(1, 0);
        memset(batches, 0, sizeof batches);
        memset(resources, 0, sizeof resources);
        for (int i = 0; i < 129; ++i) {
            At<void*>(resources[i], 0) = g_vtable;
            At<int>(resources[i], 0x30) = 1;  // an object texture without an object
            At<void*>(batches[i], 0x40) = resources[i];
            batches[i][0x8A] = 1;
        }
        g_lists[0].Set(n);
        At<void*>(g_lists[0].bytes, 0x48) = batches;
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
        Frame(0);
        FencesPass();
        Heartbeat(30000);
    };
    frame(128);
    const bool taken = Counts().captures == 1 && Counts().redraws == 1 && Counts().mostRes == 128;
    frame(129);
    const bool many = Counts().captures == 0 && Counts().redraws == 0 && Refused(Why::TooMany) == 1 && Refused(Why::Kind) == 0 && Counts().mostRes == 129;
    frame(20001);  // more pieces than are looked at: refused before any of them is read
    Check(taken && many && Refused(Why::TooMany) == 1 && Counts().captures == 0 && !strcmp(WhyName(Why::TooMany), "too-many-textures") &&
              !strcmp(WhyName(Why::Busy), "drawing-thread-busy"),
          "loadmove hooks: a frame with 128 textures and materials is redrawn, one with more is not, and the log has a reason of its own for it");
}

// a collection that waits for a redraw: told once when it takes long, never given up
static void LongWait()
{
    using namespace opf;
    const auto collect = [](int readings) {
        Setup(1, 0);
        g_clock = 5000000;
        LoadMoveTestHook(18, 1);
        g_clockStep = 60000;
        g_clockLeaves = readings;
        LoadMoveTestHook(10);
        g_clockStep = 0;
        g_clockLeaves = 0;
        return Counts();
    };
    const LoadMoveTestCountsOut brief = collect(3), late = collect(7);
    Check(brief.barrierLate == 0 && brief.barrierLongestUs > 0 && brief.barrierLongestUs < 250000 && brief.gcEpoch == 1 && late.barrierLate == 1 &&
              late.barrierLongestUs > 400000 && late.gcEpoch == 1 && LogContains("[loadmove] a garbage collection has waited 3"),
          "loadmove hooks: a collection waits for a redraw as long as it takes; a wait of more than 250 ms is told once, while it lasts");
}

static void Standing()
{
    using namespace opf;
    StandTime t;
    t.Clear(1000);
    t.Charge(7000, Why::Flush);
    t.Charge(13000, Why::Flush);
    t.Charge(19000, Why::Record);
    const bool most = t.Most() == Why::Flush && t.us[static_cast<int>(Why::Flush)] == 12000 && t.us[static_cast<int>(Why::Record)] == 6000;
    t.Charge(119000, Why::Record);
    Check(most && t.Most() == Why::Busy && t.us[static_cast<int>(Why::Busy)] == 100000,
          "loadmove: a stretch is named by the rule that took most of its time; a silent heartbeat is the render thread's own work");
    const auto us = [](Why w) { return Counts().standWhyUs[static_cast<int>(w)]; };
    const auto beats = [](int n) {
        for (int i = 0; i < n; ++i) Heartbeat(6000);
    };
    Setup(1, 1);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    LoadMoveTestHook(8);  // a flush that is not let through: 120 ms stand still
    beats(20);
    LoadMoveTestHook(4, U(g_engine));  // then the game thread starts its next frame
    beats(1);
    g_buffers[0].Set({g_lists[0].bytes});
    LoadMoveTestHook(5, U(g_renderer), U(g_buffers[0].bytes));
    RenderDraw(0);
    const bool flush = Counts().longestGapWhy == static_cast<int>(Why::Flush) && us(Why::Flush) == 120000 && us(Why::Record) == 6000 &&
                       Counts().standUs == Counts().longestGapUs && Counts().standUs == 128000;  // the draw's own 2 ms are in it
    LoadMoveTestHook(8);
    beats(1);
    g_clock += 200000;  // the render thread draws for 200 ms
    LoadMoveTestHook(4, U(g_engine));
    LoadMoveTestHook(5, U(g_renderer), U(g_buffers[0].bytes));
    RenderDraw(0);
    const bool busy = Counts().longestGapWhy == static_cast<int>(Why::Busy) && us(Why::Busy) == 202000;
    g_fgQuiet = 0;  // a frame that is not taken: the stretch behind it has that reason
    Frame(0);
    g_fgQuiet = 1;
    beats(10);
    Frame(0);
    const bool fg = us(Why::Fg) == 60000 && us(Why::NoCapture) == 0;
    Check(flush && busy && fg, "loadmove probe: the time without a picture is added up by cause (a flush, the render thread's own work, a frame not taken)");
    // stops that can be seen: 28 ms or more between two pictures (each drawing takes 2 ms here)
    const auto frames = [](std::initializer_list<uint64_t> after) {
        g_lists[0].Set(1);
        g_lists[0].Batch(0, 0, nullptr);
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
        Frame(0);
        for (const uint64_t us : after) {
            LoadMoveTestHook(8);  // a flush: no redraws in between
            g_clock += us;
            Frame(0);
        }
        g_page[0xA9] = 1;
        LoadMoveTestHook(7, U(g_page));
    };
    Setup(1, 0);
    frames({26000, 25900, 58000});
    Check(Counts().gaps28 == 2 && Counts().stand28Us == 88000 && Counts().standUs == 60000 && Counts().longestGapUs == 60000,
          "loadmove: stops of 28 ms and more and of 50 ms and more are counted apart, 27.9 ms is not a stop");
    Setup(1, 1);
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    const uint64_t blocked = Blocked(Why::Pace);
    LoadMoveTestHook(17, 0);
    beats(3);
    const bool early = Counts().earlyThread == 3 && Counts().otherThread == 0;
    LoadMoveTestHook(17, 1);  // some other thread is the render thread
    beats(2);
    Check(early && Counts().earlyThread == 3 && Counts().otherThread == 2 && Blocked(Why::Pace) == blocked,
          "loadmove hooks: heartbeats before the game's first frame are not counted as another thread's; neither kind may redraw");
}

// The travel handler's own flush (S-115): part of value 1. Found by pattern; not found = one line, and it counts as any other flush.
static void Travel(const opf::GameModule& game)
{
    using namespace opf;
    // the site itself, in a small made-up program: each thing that must hold, broken once
    static uint8_t mem[0x400];
    const uint8_t code[] = {0x44, 0x38, 0xA1, 0xBA, 0, 0, 0, 0x0F, 0x84, 1, 2, 3, 4, 0x4C, 0x8B, 0x06, 0x33, 0xD2, 0x48, 0x8B, 0xCE, 0x41, 0xFF, 0x90,
                            0x98, 0, 0, 0, 0x4C, 0x39, 0x25, 1, 2, 3, 4, 0x74, 0x05, 0xE8, 0, 0, 0, 0, 0xBA, 0x20, 0, 0, 0, 0x4C, 0x89, 0x64, 0x24, 0x48,
                            0x48, 0x8D, 0x4C, 0x24, 0x40, 0xE8, 1, 2, 3, 4, 0x0F, 0x10, 0x05, 0, 0, 0, 0};
    GameModule fake;
    fake.base = mem;
    fake.timeDateStamp = 0xF19077A4u, fake.sizeOfImage = 0x9E1E000u;
    fake.text.begin = mem, fake.text.end = mem + 0x300;
    fake.rdata.begin = mem + 0x300, fake.rdata.end = mem + 0x400;
    fake.data.begin = fake.data.end = mem + 0x400;
    const uint8_t* const flush = mem + 0x280;
    const auto place = [&](size_t at, const uint8_t* target, size_t text) {
        memcpy(mem + at, code, sizeof code);
        const int32_t call = static_cast<int32_t>(target - (mem + at + 0x2A)), ref = static_cast<int32_t>(mem + text - (mem + at + 0x45));
        memcpy(mem + at + 0x26, &call, sizeof call);
        memcpy(mem + at + 0x41, &ref, sizeof ref);
    };
    const auto fresh = [&](const char* text) {
        memset(mem, 0xCC, sizeof mem);
        memcpy(mem + 0x310, text, strlen(text) + 1);
    };
    const auto ask = [&](const char* expect) {
        const char* why = "";
        const uint8_t* const at = LoadMoveTestTravel(fake, flush, &why);
        return *expect ? !at && strstr(why, expect) != nullptr : at == mem + 0x40 + 0x2A && !*why;
    };
    fresh("SeamlessTravelHandlers");
    const bool none = ask("not found exactly once");
    place(0x40, flush, 0x310);
    const bool good = ask("");
    fake.timeDateStamp = 0x94273715u, fake.sizeOfImage = 0x94A7000u;  // Game Pass: the same bytes at the flush, unread code behind it
    const bool unread = ask("was not checked");
    fake.timeDateStamp = 0xF19077A4u;
    const bool size = ask("was not checked");
    fake.sizeOfImage = 0x9E1E000u;
    place(0x140, flush, 0x310);
    const bool twice = ask("not found exactly once");
    fresh("SeamlessTravelHandlers");
    place(0x40, flush + 16, 0x310);
    const bool other = ask("does not go to FlushRenderingCommands");
    fresh("SeamlessTravelHandlerX");
    place(0x40, flush, 0x310);
    const bool text = ask("not the travel handler's");
    place(0x40, flush, 0x100);  // the text would lie in the code
    Check(none && good && unread && size && twice && other && text && ask("not the travel handler's"),
          "loadmove: the travel handler's flush is taken only in the build whose code behind it was read, when it is there once, calls FlushRenderingCommands and is followed by the handler's own text; "
          "each refusal has its reason");
    (void)game;
    // what it does: value 1 as it is installed, nothing switched on
    const auto page = [] {
        g_lists[0].Set(1);
        g_lists[0].Batch(0, 0, nullptr);
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
        Frame(0);
        FencesPass();
    };
    constexpr char kTold[] = "[loadmove] the game's travel handler is not taken (a self-test): its flush ends the extra pictures like any other";
    Setup(1, 0);
    const bool quiet = !LogContains(kTold);
    page();
    LoadMoveTestHook(12, 0x4899C1E);
    Heartbeat(30000);
    const bool through = Counts().redraws == 1 && Counts().flushSeq == 0 && Counts().allowedFlushes == 1;
    FencesPass();
    LoadMoveTestHook(12, 0x4899C1F);
    Heartbeat(30000);
    const bool ends = Counts().redraws == 1 && Counts().flushSeq == 1 && Blocked(Why::Flush) == 1;
    FencesPass();
    LoadMoveTestHook(12, 0);  // a caller outside the game's code: offset 0 is nobody's name
    Check(quiet && through && ends && Counts().flushSeq == 2 && Counts().allowedFlushes == 1,
          "loadmove hooks: value 1 redraws go on behind the travel handler's own flush; a flush by any other caller ends them");
    g_travelFound = false;
    Setup(1, 0);
    g_travelFound = true;
    page();
    Heartbeat(30000);
    const bool before = Counts().redraws == 1;
    FencesPass();
    LoadMoveTestHook(12, 0x4899C1E);
    Heartbeat(30000);
    const bool stopped = Counts().redraws == 1 && Counts().flushSeq == 1 && Counts().allowedFlushes == 0 && Blocked(Why::Flush) == 1;
    LoadMoveTestHook(12, 0);
    const bool nobody = Counts().flushSeq == 2 && Counts().allowedFlushes == 0;  // "not found" is stored as 0: that names nobody either
    Frame(0);
    FencesPass();
    Heartbeat(30000);
    Check(LogContains(kTold) && before && stopped && nobody && Counts().redraws == 2 && Counts().off == 0,
          "loadmove hooks: travel handler not found: one line, its flush ends the redraws until the next frame, everything else works");
}

// An extra picture sends no vertices: the buffers still hold them from the real frame's own draw (S-115, tag loadafter)
static void Data()
{
    using namespace opf;
    constexpr int64_t kBuffers = 50000 * 0x2C + 50000 * 4;  // 2.4 MB
    const auto realFrame = [](int32_t vertices, int32_t indices) {
        g_lists[0].Set(1);
        g_lists[0].Batch(0, 0, nullptr);
        g_lists[0].Data(vertices, indices);
        g_lists[1].Set(1);
        g_lists[1].Batch(0, 0, nullptr);
        g_lists[1].Data(vertices + 4, indices + 6);
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
        Frame(0);
    };
    const auto page = [&](int32_t vertices, int32_t indices) {
        realFrame(vertices, indices);
        FencesPass();
    };
    const auto redraws = [](int n) {
        for (int i = 0; i < n; ++i) {
            Heartbeat(30000);
            FencesPass();
        }
    };
    Setup(1, 0);
    page(400, 600);
    const bool real = g_uploads == 1 && g_uploadBytes == kBuffers;
    redraws(50);  // a long loading step
    Check(real && Counts().redraws == 50 && g_uploads == 1 && Counts().dataKept == 50 && Counts().dataSent == 0 && Counts().dataBytes == static_cast<uint64_t>(kBuffers),
          "loadmove data: the real frame sends its vertices once; 50 extra pictures of it send nothing (they took 50 x 2.4 MB before)");
    Check(At<int32_t>(g_lists[0].bytes, 0x80) == 400 && At<int32_t>(g_lists[0].bytes, 0x90) == 600 && At<int32_t>(g_policy, 0x40) == 400 * 0x2C &&
              g_holdsVertices == 400 && g_holdsList == g_lists[0].bytes,
          "loadmove data: the list's own counts are back after each extra picture, and the buffers are left as they were");
    Frame(1);
    FencesPass();
    const int next = g_uploads;
    redraws(3);
    Check(next == 2 && Counts().redraws == 53 && g_uploads == 2 && At<int32_t>(g_policy, 0x40) == 404 * 0x2C,
          "loadmove data: the next real frame sends its own vertices, and its extra pictures use those");

    // the real frame's write is still to come on the RHI thread, which reads the counts then: no extra picture may touch them before
    Setup(1, 0);
    realFrame(400, 600);
    Heartbeat(30000);
    Heartbeat(30000);
    const bool waits = Counts().redraws == 0 && g_holdsVertices == -1;
    FencesPass();
    const bool written = g_holdsVertices == 400 && g_holdsList == g_lists[0].bytes;
    redraws(2);
    Check(waits && written && Counts().redraws == 2 && g_uploads == 1 && g_holdsVertices == 400,
          "loadmove data: no extra picture before the RHI thread has written the real frame's vertices; they are all there then");

    // the write is not as expected in this exe: the key works, the extra pictures send their vertices themselves
    g_dataLayout = false;
    Setup(1, 0);
    page(400, 600);
    redraws(3);
    Check(Counts().redraws == 3 && g_uploads == 4 && g_holdsVertices == 400 && Counts().dataKept == 0 && Counts().dataSent == 0,
          "loadmove data: without the optional layout check the engine sends the vertices for every picture, as before");
    g_dataLayout = true;

    // the buffers are not what the real frame left: the engine writes them again, and goes on doing so for this frame
    struct Case {
        size_t at;
        const char* what;
    };
    for (const Case& k : {Case{0x40, "vertices used"}, Case{0x68, "indices used"}, Case{0x30, "vertex buffer"}, Case{0x58, "index buffer"}, Case{0x38, "vertex size"},
                          Case{0x60, "index size"}}) {
        Setup(1, 0);
        page(400, 600);
        redraws(1);
        const int before = g_uploads;
        At<int32_t>(g_policy, k.at) += 0x2C0;
        redraws(2);
        const bool ok = before == 1 && Counts().redraws == 3 && g_uploads == 3 && Counts().dataKept == 1 && Counts().dataSent == 2;
        if (!ok) printf("      changed: %s, uploads %d\n", k.what, g_uploads);
        Check(ok, "loadmove data: a buffer that changed since the real frame: its extra pictures send their vertices themselves, as before");
    }
    Setup(1, 0);
    page(0, 0);  // a picture without vertices: the engine sends none for it either
    redraws(2);
    Check(g_uploads == 0 && Counts().redraws == 2 && Counts().dataKept == 0 && Counts().dataSent == 0, "loadmove data: a frame without vertices: nothing sent, nothing counted");

    DrawData d;
    Check(!DrawDataSent(d), "loadmove data: nothing read counts as \"not known\"");
    int buffer = 0;
    d.vertexBuffer = d.indexBuffer = &buffer;
    d.vertices = 100, d.indices = 150, d.vertexUsed = 4400, d.indexUsed = 600, d.vertexSize = 4400, d.indexSize = 600;
    DrawData used = d, tooSmall = d, none = d;
    used.vertexUsed = 4356;
    tooSmall.indexSize = 596;
    none.indexBuffer = nullptr;
    Check(DrawDataSent(d) && DrawDataSame(d, d) && !DrawDataSent(used) && !DrawDataSent(tooSmall) && !DrawDataSent(none) && !DrawDataSame(d, used),
          "loadmove data: \"sent\" needs both buffers, large enough, holding exactly the list's vertices x 44 and indices x 4 bytes");
}

static void Hooks()
{
    using namespace opf;
    // ---- a loading screen, value 1: capture, hold, redraws, the rules that stop them ----
    Setup(1, 0);
    g_lists[0].Set(3);
    g_lists[0].Batch(0, 0, nullptr);                // plain
    g_lists[0].Batch(1, 1, Resource(0, 1, 5));      // object texture
    g_lists[0].Batch(2, 0, Resource(1, 2, 6));      // material
    g_lists[1].Set(1);
    g_lists[1].Batch(0, 1, Resource(0, 1, 5));
    LoadMoveTestHook(11);                           // the render thread begins a frame
    LoadMoveTestHook(6, U(g_page), 1);              // the loading screen switches world drawing off
    Check(Counts().pageUp == 1 && g_passed == 1, "loadmove hooks: the world-drawing switch marks the loading screen as up and runs the game's function");
    Frame(0);
    opf::LoadMoveTestCountsOut c = Counts();
    Check(g_nDraws == 1 && g_draws[0].clear == 0 && g_draws[0].scenes == 3 && g_draws[0].world == 50.0 && c.captures == 1 && c.captureValid,
          "loadmove hooks: the real frame is drawn as the game asked and taken");
    Check(g_nUnlocked == 0 && c.heldList == g_lists[0].bytes && g_buffers[0].bytes[0x58] == 1 && g_nFences == 1,
          "loadmove hooks: its draw buffer stays locked at the RHI thread's unlock, and a fence follows its present");
    Check((g_lists[0].batches[0][0x8D] & 2) && (g_lists[0].batches[2][0x8D] & 2), "loadmove hooks: the kept batches are marked merged (a second pass appends nothing)");
    Heartbeat(30000);
    Check(g_nDraws == 1 && Blocked(Why::Fence) == 1, "loadmove hooks: no redraw before the RHI thread has presented the frame");
    FencesPass();
    Heartbeat(6000);
    Check(g_nDraws == 2 && g_draws[1].clear == 1 && g_draws[1].scenes == 0 && At<int32_t>(g_manager, 0x248) == 3 && g_draws[1].list == g_lists[0].bytes &&
              Counts().redraws == 1,
          "loadmove hooks: the redraw calls the game's draw with clear set and no scenes, and the scene count is back afterwards");
    Check(g_draws[1].world > 50.035 && g_draws[1].world < 50.037 && g_draws[1].real > 500.035 && g_draws[1].real < 500.037,
          "loadmove hooks: its two times are the frame's plus the time since (36 ms here)");
    Check(g_params[0x31] == 0 && At<double>(g_params, 0x20) == 50.0, "loadmove hooks: the frame's own parameters are not written to");
    FencesPass();
    Heartbeat(6000);
    const int afterPace = g_nDraws;
    Heartbeat(10000);
    Check(afterPace == 2 && g_nDraws == 3 && g_draws[2].world > g_draws[1].world, "loadmove hooks: the next redraw comes 15.5 ms later, not sooner");
    Check(g_nDispatches == 2 && Counts().dispatches == 2 && g_nFences == 3,
          "loadmove hooks: after each redraw its fence is handed to the RHI thread at once (no EndFrame follows a redraw)");
    Heartbeat(16000);
    Check(g_nDraws == 3 && Blocked(Why::Fence) == 2, "loadmove hooks: one redraw outstanding at most: the next waits for the RHI thread");
    FencesPass();
    g_flushInside = true;  // the game's collection function flushes the render thread itself
    LoadMoveTestHook(10);  // a collection: the barrier, then the game's collection, then the epoch
    Check(Counts().gcEpoch == 1 && Counts().flushSeq == 0 && g_inCollectSeen == 1 && Counts().inCollect == 0,
          "loadmove hooks: a collection is counted and runs the game's function; a flush made inside that function is the collection's own");
    Heartbeat(16000);
    Check(g_nDraws == 4, "loadmove hooks: after a collection that freed nothing the frame names, the redraws go on");
    FencesPass();
    SetItem(6, g_objects[6], 0, 999);  // the material's slot was reused by another object
    Heartbeat(16000);
    Check(g_nDraws == 4 && Blocked(Why::Lost) == 1 && !Counts().captureValid, "loadmove hooks: a material that is gone ends the redraws of this frame");
    SetItem(6, g_objects[6], 0, 106);
    // the next real frame: its own time is behind what the redraws showed
    At<double>(g_params, 0x20) = 50.016;
    Frame(1);
    Check(g_nDraws == 5 && g_draws[4].clear == 0 && g_draws[4].world == g_draws[3].world && Counts().clamps == 1 && At<double>(g_params, 0x20) == 50.016,
          "loadmove hooks: a real frame with an earlier time is drawn with the time already shown (no step back)");
    Check(g_nUnlocked == 1 && g_unlocked[0] == g_buffers[0].bytes && Counts().heldList == g_lists[1].bytes && Counts().captures == 2,
          "loadmove hooks: the next frame's unlock releases the buffer kept before and keeps its own");
    FencesPass();
    LoadMoveTestHook(8);  // FlushRenderingCommands from a caller that is not a collection
    Heartbeat(40000);
    Check(g_nDraws == 5 && Blocked(Why::Flush) == 1 && Counts().flushSeq == 1, "loadmove hooks: any flush outside a collection ends the redraws until the next real frame");
    Frame(0);
    FencesPass();
    Heartbeat(40000);
    const int beforeNew = g_nDraws;  // 7: the real frame and one redraw
    LoadMoveTestHook(4, U(g_engine));  // the game thread starts the next frame's viewport draw
    Heartbeat(40000);
    Check(beforeNew == 7 && g_nDraws == 7 && Blocked(Why::Record) == 1, "loadmove hooks: no redraw from the moment the game thread starts the next frame's draw");
    g_buffers[1].Set({g_lists[1].bytes});
    LoadMoveTestHook(5, U(g_renderer), U(g_buffers[1].bytes));
    RenderDraw(1);
    RhiUnlock(1);
    FencesPass();
    LoadMoveTestHook(9);  // EndFrame
    Heartbeat(40000);
    const bool outside = g_nDraws == 8 && Blocked(Why::Frame) == 1;
    LoadMoveTestHook(11);
    g_suspended = 1;
    Heartbeat(1000);
    const bool suspended = g_nDraws == 8 && Blocked(Why::Suspended) == 1;
    g_suspended = 0;
    g_fgSwitches = 1;  // frame generation changed after this loading screen's first frame
    Heartbeat(1000);
    Check(outside && suspended && g_nDraws == 8 && Blocked(Why::Fg) == 1, "loadmove hooks: no redraw outside a render frame, while rendering is suspended, after a "
                                                                          "frame generation change");
    Frame(0);
    FencesPass();
    Heartbeat(40000);
    Check(g_nDraws == 9 && Refused(Why::Fg) == 1 && Counts().captures == 4 && Counts().heldList == nullptr && Counts().redraws == 4,
          "loadmove hooks: ... and no frame is taken for the rest of this loading screen");
    g_page[0xA9] = 1;
    LoadMoveTestHook(7, U(g_page));  // the loading screen is taken down
    Heartbeat(40000);
    Check(Counts().pageUp == 0 && g_nDraws == 9, "loadmove hooks: the hide function ends the loading screen, and with it the redraws");

    // ---- frames that are not taken ----
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    LoadMoveTestHook(11);
    Frame(0);
    const bool noPage = Counts().captures == 0 && g_nUnlocked == 1;  // no loading screen: nothing is kept
    LoadMoveTestHook(6, U(g_page), 1);
    At<uint32_t>(g_gameViewport, 0x6C) = 0;
    Frame(0);
    const bool world = Refused(Why::World) == 1;
    At<uint32_t>(g_gameViewport, 0x6C) = 2;
    GameThreadFrame(0, false);  // the game's nested tick: no viewport draw
    RenderDraw(0);
    RhiUnlock(0);
    const bool nested = Refused(Why::Nested) == 1;
    g_composite = true;
    Frame(0);
    const bool hdr = Refused(Why::HdrComposite) == 1;
    g_composite = false;
    g_lists[0].Batch(0, 0, nullptr, g_page);  // a custom drawer
    Frame(0);
    const bool kind = Refused(Why::Kind) == 1;
    g_lists[0].Batch(0, 2, Resource(2, 2, 7));  // text with a material
    Frame(0);
    const bool fontMaterial = Refused(Why::FontMaterial) == 1;
    g_lists[0].Batch(0, 1, Resource(2, 1, 7));
    SetItem(7, g_objects[7], 0, 0);  // nobody holds a weak pointer: a reused slot could not be told apart
    Frame(0);
    const bool noSerial = Refused(Why::Lost) == 1;
    SetItem(7, g_objects[7], 1 << 28, 107);
    Frame(0);
    const bool dead = Refused(Why::Lost) == 2;
    g_lists[0].Batch(0, 0, nullptr);
    g_fgQuiet = 0;
    Frame(0);
    const bool fg = Refused(Why::Fg) == 1;
    g_fgQuiet = 1;
    g_buffers[0].Set({g_lists[0].bytes, g_lists[1].bytes});  // two windows in one frame
    LoadMoveTestHook(4, U(g_engine));
    LoadMoveTestHook(5, U(g_renderer), U(g_buffers[0].bytes));
    RenderDraw(0);
    RhiUnlock(0);
    const bool two = Refused(Why::MultiDraw) == 1;
    Check(noPage && world && nested && hdr && kind && fontMaterial && noSerial && dead && fg && two && Counts().captures == 0 && Counts().heldList == nullptr,
          "loadmove hooks: not taken: no loading screen, the world drawn behind it, the nested tick, HDR composition, a custom drawer, text with a "
          "material, a texture without a serial number, a dead texture, frame generation on, two windows");
    Check(g_nUnlocked == 10 && g_nDraws == 10, "loadmove hooks: ... and each of those frames is drawn and unlocked exactly as without the fix");
    Frame(0);
    const bool taken = Counts().captures == 1;
    g_lists[1].Set(1);
    g_dlssValue = 1;
    Frame(1);
    Check(taken && Counts().off == static_cast<int>(Why::Dlss), "loadmove hooks: DLSS frame generation on switches the fix off for the session");
    const int unlockedBefore = g_nUnlocked;
    Frame(0);
    Heartbeat(100000);
    Check(g_nUnlocked >= unlockedBefore + 1 && Counts().heldList == nullptr && Counts().redraws == 0,
          "loadmove hooks: switched off, the kept buffer is released at the next unlock and nothing is redrawn");

    // ---- other makers' frame generation: libraries by name, the swap-chain layer, "not looked yet" ----
    {
        const auto page = [] {  // the loading screen goes (if one is up) and the next one comes, with one frame and one heartbeat
            g_page[0xA9] = 1;
            LoadMoveTestHook(7, U(g_page));
            LoadMoveTestHook(6, U(g_page), 1);
            Frame(0);
            FencesPass();
            Heartbeat(30000);
        };
        const auto start = [](int mode) {
            Setup(mode, 0);
            g_lists[0].Set(1);
            g_lists[0].Batch(0, 0, nullptr);
            LoadMoveTestHook(11);
        };
        const auto tells = [](int mode, Why why) {  // the monitor thread's look, once a second: is this the reason it has told?
            LoadMoveTestHook(13, static_cast<uint64_t>(mode));
            return Counts().stayOut == static_cast<int>(why);
        };
        bool names = true;
        for (const wchar_t* lib : {L"libxess_fg.dll", L"dlssg_to_fsr3_amd_is_better.dll", L"NvPresent64.dll"})
            for (const bool readable : {true, false}) {
                start(1);
                g_loaded = lib;
                if (!readable) g_dlssPointer = nullptr;
                page();
                names = names && Refused(Why::OtherFg) == 1 && g_nDraws == 1 && Counts().captures == 0 && Counts().off == 0 && tells(1, Why::OtherFg);
            }
        Check(names, "loadmove hooks: with libxess_fg.dll, dlssg_to_fsr3 or NvPresent64.dll loaded no frame is taken, DLSS setting 0 or not found, and the log "
              "says why");
        bool dlss = true;
        for (const wchar_t* lib : {L"sl.dlss_g.dll", L"nvngx_dlssg.dll"}) {
            start(1);
            g_loaded = lib;
            page();
            dlss = dlss && Counts().captures == 1 && g_nDraws == 2 && tells(1, Why::Go);
            start(1);
            g_loaded = lib;
            g_dlssPointer = nullptr;
            page();
            dlss = dlss && Refused(Why::Dlss) == 1 && g_nDraws == 1 && Counts().off == 0 && tells(1, Why::Dlss);
        }
        Check(dlss, "loadmove hooks: with DLSS's own library loaded the redraws run at setting 0 and not when the setting cannot be read");
        start(1);
        g_layers = 1;
        page();
        const bool layer = Counts().layer == 1 && Refused(Why::OtherFg) == 1 && g_nDraws == 1 && tells(1, Why::OtherFg);
        page();
        Check(layer && g_layerReads == 1 && Refused(Why::OtherFg) == 2 && g_nDraws == 2 && Counts().captures == 0,
              "loadmove hooks: a swap-chain layer found at the first loading screen: no frame is taken, on that one or a later one");
        start(1);
        const bool before = Counts().layer == -1 && !tells(1, Why::Go) && Counts().stayOut == -1;  // no loading screen yet: nothing read, nothing told
        g_layers = -1;
        page();
        const bool notRead = Counts().layer == -1 && Refused(Why::LayerUnread) == 1 && g_nDraws == 1 && tells(1, Why::LayerUnread);
        g_layers = 0;
        page();
        const bool readNow = Counts().layer == 0 && g_layerReads == 2 && Counts().captures == 1 && g_nDraws == 3 && tells(1, Why::Go);
        page();
        Check(before && notRead && readNow && g_layerReads == 2 && Counts().captures == 2,
              "loadmove hooks: the modules are read at the first loading screen; not readable = no frame is taken and it is tried again at the next; "
              "read once, not again");
        g_menuShotLayer = 1;  // the menu screenshot's own, later reading found a layer that was not there at ours
        page();
        Check(Counts().layer == 1 && g_layerReads == 2 && Counts().captures == 2 && Refused(Why::OtherFg) == 1,
              "loadmove hooks: a layer that the menu screenshot's check found later counts from the next loading screen on");
        start(1);
        page();
        const int redrawn = g_nDraws;
        g_loaded = L"libxess_fg.dll";  // loaded while the step is stuck; the monitor thread sees it
        const bool told = tells(1, Why::OtherFg);
        FencesPass();
        Heartbeat(30000);
        Check(redrawn == 2 && told && g_nDraws == 2 && Blocked(Why::OtherFg) == 1,
              "loadmove hooks: a foreign library that is loaded inside a stuck step ends the redraws of the frame taken before");
        // A DLL loaded after the clean reading (hook 15 = Windows' notification), the menu screenshot silent (GpuMenuShot=0).
        start(1);
        page();
        const bool clean = Counts().captures == 1 && g_nDraws == 2 && g_layerReads == 1;
        g_layers = 1;
        LoadMoveTestHook(15, 1);  // the layer comes inside a stuck step ...
        FencesPass();
        Heartbeat(30000);         // ... and is refused before anything has read the modules again
        const bool atOnce = g_nDraws == 2 && Blocked(Why::LayerUnread) == 1 && g_layerReads == 1;
        const bool named = tells(1, Why::OtherFg) && Counts().layer == 1 && g_layerReads == 2;  // the monitor thread's next look
        Heartbeat(30000);
        const bool stays = g_nDraws == 2 && Blocked(Why::OtherFg) == 1;
        page();
        Check(clean && atOnce && named && stays && Counts().captures == 1 && g_nDraws == 3 && g_layerReads == 2 && g_menuShotLayer == -1,
              "loadmove hooks: a layer that loads after a clean reading is refused from its load on and named at the next look, without GpuMenuShot");
        start(1);
        page();
        LoadMoveTestHook(15, 1);  // some other DLL
        const bool again = tells(1, Why::Go) && g_layerReads == 2 && tells(1, Why::Go) && g_layerReads == 2;
        FencesPass();
        Heartbeat(30000);
        const bool goesOn = again && g_nDraws == 3;
        LoadMoveTestHook(15, 2);  // one unloaded: nothing new can be in the way
        const bool unloaded = tells(1, Why::Go) && g_layerReads == 2;
        LoadMoveTestHook(15, 1);
        page();                   // the next loading screen comes before the monitor thread's look
        const bool atPage = g_layerReads == 3 && Counts().captures == 2;
        g_layers = -1;
        LoadMoveTestHook(15, 1);
        const bool unread = tells(1, Why::LayerUnread) && g_layerReads == 4 && tells(1, Why::LayerUnread) && g_layerReads == 5;
        g_layers = 0;
        Check(goesOn && unloaded && atPage && unread && tells(1, Why::Go) && g_layerReads == 6,
              "loadmove hooks: after another DLL's load the modules are read once more (monitor thread or the next loading screen) and the redraws go on; "
              "not readable = no redraws, tried again");
        g_watch = -1;
        start(1);
        page();
        const bool firstRead = Counts().captures == 1 && g_layerReads == 1 && tells(1, Why::Go) && g_layerReads == 1;
        g_layers = 1;
        page();
        Check(firstRead && g_layerReads == 2 && Counts().layer == 1 && Counts().captures == 1,
              "loadmove hooks: without Windows' DLL notification the modules are read at every loading screen's start");
        g_watch = 1;
        start(3);
        g_loaded = L"libxess_fg.dll";
        g_layers = 1;
        page();
        Check(Counts().captures == 1 && g_nDraws == 2 && tells(3, Why::Go), "loadmove hooks: at lab value 3 neither the library nor the layer is looked at");
        // The real reading in this process: it ends, and does not touch the menu screenshot's own answer.
        const char* name = nullptr;
        char detail[300] = "x";
        const int seen = GpuMenuShotLayerSeen();
        const bool ok = GpuMenuShotReadLayers(&name, detail, sizeof detail);
        Check(ok && (name != nullptr) == (detail[0] != 0) && GpuMenuShotLayerSeen() == seen,
              "loadmove: the loaded modules of a process can be read for swap-chain layers without making the menu screenshot's own decision");
    }

    // ---- without an RHI thread, and without a usable fence ----
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    g_fenceNone = true;
    g_rhiThread = 0;
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    Heartbeat(30000);
    const bool noRhi = g_nDraws == 2 && g_nDispatches == 0;  // no event, nothing to hand over
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    g_fenceNone = true;
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    for (int i = 0; i < 200; ++i) Heartbeat(20000);
    Check(noRhi && g_nDraws == 1 && Counts().redraws == 0 && Blocked(Why::Fence) == 1,
          "loadmove hooks: without an RHI thread the redraw needs no fence; with one and no fence to queue there is never a redraw");

    // ---- the hand-over to the RHI thread fails: what the engine does to a redraw's fence without our dispatch ----
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    g_dispatchFails = true;
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    FencesPass();
    Heartbeat(30000);
    const bool first = g_nDraws == 2;  // the frame's own fence went with its EndFrame: one redraw
    FencesPass();
    for (int i = 0; i < 150; ++i) Heartbeat(20000);  // 3 s: the redraw's fence lies in the immediate list and never runs
    const bool stuck = g_nDraws == 2 && Blocked(Why::Fence) == 1;
    EngineDispatch();
    FencesPass();
    Heartbeat(20000);
    Check(first && stuck && g_nDraws == 2 && g_nDispatches == 0,
          "loadmove hooks: a redraw's fence that is not handed to the RHI thread lets no second redraw through, and after 2 s this "
          "loading screen gets none any more");

    // ---- 40 different element lists in one session (the engine makes new ones after every world clean-up) ----
    {
        Setup(1, 0);
        static FakeList many[40];
        LoadMoveTestHook(11);
        LoadMoveTestHook(6, U(g_page), 1);
        for (int k = 0; k < 40; ++k) {
            many[k].Set(1);
            many[k].Batch(0, 0, nullptr);
            FakeBuffer& b = g_buffers[k % 3];
            b.Set({many[k].bytes});
            LoadMoveTestHook(4, U(g_engine));
            LoadMoveTestHook(5, U(g_renderer), U(b.bytes));
            LoadMoveTestHook(1, U(g_renderer), 0x77, U(g_viewportInfo), U(many[k].bytes), U(g_params));
            EngineDispatch();
            LoadMoveTestHook(2, U(b.bytes));
        }
        c = Counts();
        Check(c.off == 0 && c.captures == 40 && c.lists == 40 && c.heldList == many[39].bytes && g_nUnlocked == 39,
              "loadmove hooks: 40 different element lists in one session: the fix stays on, every frame is taken and its buffer kept in turn");
    }

    // ---- an unlock of a buffer that is not locked ----
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    g_buffers[1].Set({g_lists[0].bytes});
    g_buffers[1].bytes[0x58] = 0;
    RhiUnlock(1);
    Check(Counts().off == static_cast<int>(Why::Hold) && Counts().heldList == nullptr, "loadmove hooks: an unlock the game could not have made switches the fix off");

    // ---- the probe (lab): every rule runs, nothing is held, drawn or changed ----
    Setup(1, 1);
    g_lists[0].Set(2);
    g_lists[0].Batch(0, 0, nullptr);
    g_lists[0].Batch(1, 1, Resource(0, 1, 5));
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    Heartbeat(30000);
    Heartbeat(16000);
    At<double>(g_params, 0x20) = 49.0;
    Frame(0);
    c = Counts();
    Check(c.captures == 2 && c.dryRedraws == 2 && c.redraws == 0 && c.clamps == 0 && g_nDraws == 2 && g_draws[1].world == 49.0 && g_nUnlocked == 2 &&
              g_nFences == 0 && !(g_lists[0].batches[0][0x8D] & 2) && c.heldList == nullptr,
          "loadmove probe: frames are judged and would-be redraws counted, but nothing is kept, fenced, marked, clamped or drawn");
    At<double>(g_params, 0x20) = 50.0;
    // probe 2: the same, but the fences are queued and handed over as value 1 would (the real pace of the RHI thread)
    Setup(1, 2);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    Heartbeat(30000);
    const bool waitsForFrame = Counts().dryRedraws == 0 && Blocked(Why::Fence) == 1 && g_nFences == 1;
    FencesPass();
    Heartbeat(16000);
    const bool one = Counts().dryRedraws == 1 && g_nFences == 2 && g_nDispatches == 1;
    Heartbeat(16000);
    const bool waitsForRedraw = Counts().dryRedraws == 1;
    FencesPass();
    Heartbeat(16000);
    c = Counts();
    Check(waitsForFrame && one && waitsForRedraw && c.dryRedraws == 2 && c.redraws == 0 && g_nDraws == 1 && g_nUnlocked == 1 && c.heldList == nullptr &&
              !(g_lists[0].batches[0][0x8D] & 2),
          "loadmove probe 2: would-be redraws wait for their fences, which are queued and handed over; still nothing is kept, marked or drawn");

    // ---- value 0 (live): nothing is taken, held or drawn; the game thread's marks go on ----
    Setup(0, 0);
    g_lists[0].Set(1);
    LoadMoveTestHook(11);
    const uint64_t passed = LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    Heartbeat(100000);
    LoadMoveTestHook(8);
    LoadMoveTestHook(10);
    c = Counts();
    Check(passed == 0x1231 && c.captures == 0 && c.redraws == 0 && c.clamps == 0 && c.heldList == nullptr && g_nFences == 0 && g_nDraws == 1 &&
              g_nUnlocked == 1 && g_passed == 6,
          "loadmove hooks: with the key at 0 nothing is taken, held, fenced or drawn, and every hook calls the game's function");
    Check(c.pageUp == 1 && c.flushSeq == 1 && c.gcEpoch == 1 && c.lists == 1,
          "loadmove hooks: ... while the loading screen mark, the flush count, the collection barrier and the known lists are kept up");

    // ---- the key switched live inside one stuck step: 1 -> 0 -> 1 ----
    Setup(1, 0);
    g_lists[0].Set(1);
    g_lists[0].Batch(0, 0, nullptr);
    g_lists[1].Set(1);
    g_lists[1].Batch(0, 0, nullptr);
    LoadMoveTestHook(11);
    LoadMoveTestHook(6, U(g_page), 1);
    Frame(0);
    FencesPass();
    Heartbeat(30000);
    const bool redrawn = g_nDraws == 2;
    LoadMoveTestHook(13, 0);  // LoadingScreenKeepsMoving=0, live
    FencesPass();
    Heartbeat(30000);
    const bool offNothing = g_nDraws == 2;
    LoadMoveTestHook(13, 1);  // and 1 again, no real frame in between
    Heartbeat(30000);
    const bool notTheOldFrame = g_nDraws == 2 && !Counts().captureValid;
    Frame(1);
    FencesPass();
    Heartbeat(30000);
    Check(redrawn && offNothing && notTheOldFrame && g_nDraws == 4 && Counts().captures == 2 && Counts().heldList == g_lists[1].bytes,
          "loadmove hooks: the key 1 -> 0 -> 1 inside one stuck step: the frame taken before is not redrawn; the next real frame is");
    LoadMoveTestHook(13, 0);
    LoadMoveTestHook(8);  // a flush, the loading screen taken down and a collection while the key is 0
    g_page[0xA9] = 1;
    LoadMoveTestHook(7, U(g_page));
    LoadMoveTestHook(10);
    const int unlockedAt0 = g_nUnlocked;
    Frame(0);
    c = Counts();
    Check(c.flushSeq == 1 && c.pageUp == 0 && c.gcEpoch == 1 && g_nUnlocked == unlockedAt0 + 2 && c.heldList == nullptr && !c.captureValid,
          "loadmove hooks: at 0 the flush, the loading screen's end and the collection are still seen, and the buffer kept before is "
          "released at the next unlock");

    Collections();
    Many();
    LongWait();
    Standing();

    // ---- the redraw call alone ----
    Setup(1, 0);
    At<uint8_t>(g_params, 0x30) = 1;
    LoadMoveTestRedrawCall(reinterpret_cast<void*>(&FakeDraw), g_renderer, g_params, 7.5, 3.25);
    Check(g_nDraws == 1 && g_draws[0].clear == 1 && g_draws[0].real == 7.5 && g_draws[0].world == 3.25 && g_draws[0].scenes == 0 &&
              At<int32_t>(g_manager, 0x248) == 3 && g_params[0x31] == 0,
          "loadmove: the redraw's parameters are a copy with later times and clear = 1; the scene count is 0 only inside the call");
    g_lists[0].Set(1);
    g_lists[0].Data(40, 60);
    LoadMoveTestRedrawCall(reinterpret_cast<void*>(&FakeDraw), g_renderer, g_params, 7.5, 3.25, g_lists[0].bytes, true);
    const int kept = g_uploads;
    LoadMoveTestRedrawCall(reinterpret_cast<void*>(&FakeDraw), g_renderer, g_params, 7.5, 3.25, g_lists[0].bytes, false);
    Check(kept == 0 && g_uploads == 1 && At<int32_t>(g_lists[0].bytes, 0x80) == 40, "loadmove: the call alone: with the data sent before nothing is sent, without it the engine sends it");
    // The real notification: a library that is loaded counts, its unloading does not. Last: from here real loads are counted.
    Setup(1, 0);
    const bool watching = LoadMoveTestHook(16) == 1;
    const uint32_t loadsBefore = Counts().moduleLoads;
    HMODULE lib = nullptr;
    for (const wchar_t* n : {L"mstask.dll", L"wmi.dll", L"hid.dll", L"traffic.dll"})
        if (!GetModuleHandleW(n) && (lib = LoadLibraryW(n)) != nullptr) break;
    const uint32_t loadsAfter = Counts().moduleLoads;
    if (lib) FreeLibrary(lib);
    Check(watching && lib && loadsAfter > loadsBefore && Counts().moduleLoads == loadsAfter,
          "loadmove: Windows tells a DLL's load (counted) and its unloading (not counted)");
    LoadMoveTestSetup(nullptr);
}

inline void LoadMoveSelfTest(const opf::GameModule& game)
{
    Sites(game);
    Rules();
    Travel(game);
    Data();
    Hooks();
}

}  // namespace lmv
