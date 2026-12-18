// FrameGenPacingTuning (default 1 = Tuning Set B): AMD's frame-generation present pacing, tuned the way AMD
// documents it. With AMD's FSR 3.1.4 or SDK 2.x DLLs the frame generation swap chain paces each present
// against its frame-time history: target = average - variance x varianceFactor - safetyMarginInMs (FidelityFX SDK
// ffx_framegeneration_api_types.h, FfxApiSwapchainFramePacingTuning; swap chain FrameInterpolationSwapchainDX12.cpp
// `conservativeAvg = avg * 0.5 - variance * varianceFactor`). After a few long frames (an arrival in a new area) the
// history holds the game's present for seconds: at Kvatch spot C the render thread waited ~17-20 ms per frame inside
// AMD's Present (a fence poll) for ~4 s while the GPU's own time stayed flat (measured 2026-10-14). AMD's header
// documents exactly this ("Default Tuning now gets stuck at targeting ~33ms after panning to a complex scene") and
// recommends Tuning Set A (0.75 ms, 0.1) or Set B (0.01 ms, 0.3). The game's FSR 3.1.0 plugin never configures it.
//
// The key FRAMEPACINGTUNING (FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_DX12, key 2) is set with the
// library's own ffxConfigure on the swap chain context the game creates: the loader's ffxCreateContext export is
// redirected when the game loads amd_fidelityfx_dx12.dll (as FrameGenCameraInfo does for ffxDispatch), a frame generation swap chain
// context (wrap / new / for-HWND, DX12) is remembered, ffxDestroyContext forgets it. Only with a library whose swap chain
// has the key (SDK 1.1.3+, FidelityFX-SDK FrameInterpolationSwapchainDX12.cpp): AMD's FSR 3.1.4 DLL (1.0.1.41314) or
// the SDK 2.x loader (swap chain 3.1.7), told apart by the DLL's version resource (DescribeFsrLibrary); with the game's
// own FSR 3.1.0 library (whose Configure ignores the key) it does nothing. Mode 0 = the game's pacing (not configured; switched back live: AMD's defaults 0.1 ms / 0.1),
// 1 = Set B on AMD's DLL swap chains (3.1.4, SDK 2.x 3.1.7) and Adrenalin's driver swap chain left at its own pacing,
// 2 = Set A everywhere, 3 = Set B everywhere (what 1 did up to 1.2.1). allowHybridSpin false, hybridSpinTime 2,
// allowWaitForSingleObjectOnFence false (AMD's defaults). What is drawn does not change; only when the presents go out.
//
// Why 1 leaves the driver's swap chain alone (measured 2026-10-26, Adrenalin's FG 4.0.2 / swap chain 4.0.0, 4K, cap 60,
// hidden runs, ABBA in one held game): the driver's swap chain takes the key, and Set B there gives slightly smoother game
// frames but less even shown frames (presented gaps > 25 ms about twice as many per flight, frame-to-frame timing error
// +40 %); unconfigured it paces like AMD's defaults. On AMD's DLL swap chains Set B is what removed the long slow-downs
// after heavy moments (2026-10-14). Which swap chain it is comes from the provider query below (id bit 31 = the driver's).
//
// The same ffxCreateContext redirection also asks each new context which provider runs it (ffxQuery with
// FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION, SDK 1.1.4+; the 3.1.0 library would hand the query to the provider
// itself, so it is not asked) and logs it: with AMD's 3.1.4 DLL Adrenalin's driver can hand frame generation its own
// ML provider (ids with bit 31 set are the driver's), which nothing else in the log shows.
#include "common.h"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace opf {
namespace {

// ---- FidelityFX API (SDK 2.3.0 public headers: ffx_api.h, ffx_api_framegeneration_dx12.h, ffx_framegeneration_api_types.h)
struct ApiHeader {
    uint64_t type;
    ApiHeader* pNext;
};
constexpr uint64_t kTypeSwapWrap = 0x00030001;   // ..._FRAMEGENERATIONSWAPCHAIN_WRAP_DX12
constexpr uint64_t kTypeSwapNew = 0x00030005;    // ..._FRAMEGENERATIONSWAPCHAIN_NEW_DX12
constexpr uint64_t kTypeSwapHwnd = 0x00030006;   // ..._FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12
constexpr uint64_t kTypeKeyValue = 0x00030008;   // FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_DX12
constexpr uint64_t kKeyFramePacingTuning = 2;    // FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING
struct PacingTuning {                            // FfxApiSwapchainFramePacingTuning
    float safetyMarginInMs;
    float varianceFactor;
    bool allowHybridSpin;
    uint32_t hybridSpinTime;
    bool allowWaitForSingleObjectOnFence;
};
static_assert(sizeof(PacingTuning) == 20 && offsetof(PacingTuning, hybridSpinTime) == 12, "FfxApiSwapchainFramePacingTuning layout");
struct KeyValueDesc {                            // ffxConfigureDescFrameGenerationSwapChainKeyValueDX12
    ApiHeader header;
    uint64_t key;
    uint64_t u64;
    void* ptr;
};
static_assert(sizeof(KeyValueDesc) == 40 && offsetof(KeyValueDesc, ptr) == 32, "key-value desc layout");
using CreateFn = uint32_t (*)(void** context, ApiHeader* desc, const void* memCb);
using DestroyFn = uint32_t (*)(void** context, const void* memCb);
using ConfigureFn = uint32_t (*)(void** context, const ApiHeader* desc);
using QueryFn = uint32_t (*)(void** context, ApiHeader* desc);
using DispatchFnApi = uint32_t (*)(void** context, const ApiHeader* desc);
constexpr uint64_t kTypeUpscale = 0x00010000;          // FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE
constexpr uint64_t kTypeFrameGen = 0x00020001;         // FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION
constexpr uint64_t kTypeProviderVersion = 6;           // FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION
struct ProviderVersionDesc {                           // ffxQueryGetProviderVersion
    ApiHeader header;
    uint64_t versionId;
    const char* versionName;
};
static_assert(sizeof(ProviderVersionDesc) == 32, "ffxQueryGetProviderVersion layout");

std::atomic<CreateFn> g_create{nullptr};
std::atomic<DestroyFn> g_destroy{nullptr};
std::atomic<ConfigureFn> g_configure{nullptr};
std::atomic<QueryFn> g_query{nullptr};
uint8_t* g_library = nullptr;
SRWLOCK g_lock = SRWLOCK_INIT;   // the remembered context vs ffxDestroyContext and the live switch
void* g_context = nullptr;       // the frame generation swap chain context (ffxContext), under g_lock
int g_applied = 0;               // the tuning set last configured on it (0 = not configured, the game's pacing)
bool g_driverChain = false;      // under g_lock: the remembered context is Adrenalin's driver swap chain (provider id bit 31)
bool g_driverLogged = false;     // under g_lock: "kept the driver's own pacing" logged for this context
std::atomic<int> g_mode{0};
// allowAsyncWorkloads of the last frame generation configure AMD accepted on this swap chain; -1 unknown (diagnostics)
std::atomic<int> g_queueAsync{-1};
std::atomic<bool> g_unsupportedLogged{false};
std::atomic<uint64_t> s_contexts{0}, s_configured{0}, s_failed{0}, s_providerLines{0};
bool (*g_supported)() = nullptr;  // self-test override
// the library, described once (at the first context: not under the loader lock), and the providers last seen
SRWLOCK g_infoLock = SRWLOCK_INIT;
bool g_infoDone = false;
FsrLibraryInfo g_info;
char g_providerFg[64] = {}, g_providerUpscale[64] = {};  // under g_infoLock

const FsrLibraryInfo& LibraryInfo()
{
    AcquireSRWLockExclusive(&g_infoLock);
    if (!g_infoDone) {
        g_info = DescribeFsrLibrary(g_library);
        g_infoDone = true;
        Log("[fgpace] amd_fidelityfx_dx12.dll is %s (file version %u.%u.%u.%u): pacing tuning %s, provider query %s",
            g_info.name, g_info.version[0], g_info.version[1], g_info.version[2], g_info.version[3],
            g_info.pacingKey ? "available" : "not available", g_info.providerQuery ? "available" : "not available");
    }
    ReleaseSRWLockExclusive(&g_infoLock);
    return g_info;
}

bool SdkSupportsTuning()
{
    if (g_supported) return g_supported();
    return LibraryInfo().pacingKey;
}

const char* ContextKind(uint64_t type)
{
    switch (type) {
    case kTypeUpscale: return "upscaling";
    case kTypeFrameGen: return "frame generation";
    case kTypeSwapWrap: case kTypeSwapNew: case kTypeSwapHwnd: return "frame generation swap chain";
    default: return nullptr;
    }
}

// Logs which provider runs a context the game just created (upscaling, frame generation, its swap chain); true if it
// is one of Adrenalin's driver providers (id bit 31). No answer (or a library without the query) = not the driver's.
bool LogProvider(void* context, uint64_t type)
{
    const char* kind = ContextKind(type);
    const QueryFn query = g_query.load();
    if (!kind || !query || !context || !(g_supported ? g_supported() : LibraryInfo().providerQuery)) return false;
    ProviderVersionDesc q{};
    q.header.type = kTypeProviderVersion;
    void* ctx = context;
    const uint32_t r = query(&ctx, &q.header);
    const bool ok = r == 0 && q.versionName;
    const bool driver = ok && (q.versionId & 0x80000000ull);
    char name[64];
    snprintf(name, sizeof name, "%s%s", ok ? q.versionName : "?", driver ? " (driver)" : "");
    if (type == kTypeFrameGen || type == kTypeUpscale) {
        AcquireSRWLockExclusive(&g_infoLock);
        strcpy_s(type == kTypeFrameGen ? g_providerFg : g_providerUpscale, sizeof g_providerFg, name);
        ReleaseSRWLockExclusive(&g_infoLock);
    }
    if (s_providerLines.fetch_add(1, std::memory_order_relaxed) >= 32) return driver;  // contexts come back on resolution changes
    if (ok)
        Log("[fgpace] %s context created: provider %s, id 0x%016llX (%s)", kind, q.versionName,
            static_cast<unsigned long long>(q.versionId), driver ? "Adrenalin's driver provider" : "inside AMD's DLL");
    else
        Log("[fgpace] %s context created: provider query returned %u (no answer)", kind, r);
    return driver;
}

constexpr int kMaxMode = 3;
// Tuning sets (what g_applied holds): 0 = AMD's defaults / not configured, 1 = Set B, 2 = Set A, lab 4 = between them.
PacingTuning TuningFor(int set)
{
    PacingTuning t{0.1f, 0.1f, false, 2, false};  // AMD's defaults (= the game's pacing)
    if (set == 1) { t.safetyMarginInMs = 0.01f; t.varianceFactor = 0.3f; }   // Tuning Set B
    if (set == 2) { t.safetyMarginInMs = 0.75f; t.varianceFactor = 0.1f; }   // Tuning Set A
    return t;
}
const char* ModeName(int set) { return set == 4 ? "lab middle (0.5 ms, 0.2)" : set == 1 ? "Set B (0.01 ms, 0.3)" : set == 2 ? "Set A (0.75 ms, 0.1)" : "AMD's defaults (0.1 ms, 0.1)"; }
// The key's value -> the tuning set for this swap chain: 1 = Set B except on Adrenalin's driver swap chain (its own
// pacing), 3 = Set B on every swap chain (1.2.1's 1); 0 and 2 (and lab 4) the same everywhere.
int TuningSetFor(int mode, bool driverChain)
{
    if (mode == 1) return driverChain ? 0 : 1;
    if (mode == 3) return 1;
    return mode;
}

// Under g_lock (exclusive). Configures the remembered context for `mode` if it differs from what it has.
void ApplyLocked(int mode)
{
    if (!g_context) return;
    const int set = TuningSetFor(mode, g_driverChain);
    const bool keptForDriver = mode == 1 && g_driverChain;
    if (g_applied == set) {
        if (keptForDriver && !g_driverLogged) {
            g_driverLogged = true;
            Log("[fgpace] the frame generation swap chain is Adrenalin's driver's: its own pacing is kept (FrameGenPacingTuning=1 "
                "sets Set B only on AMD's DLL swap chains; 3 = Set B here too)");
        }
        return;
    }
    const ConfigureFn configure = g_configure.load();
    if (!configure) return;
    if (!SdkSupportsTuning()) {
        if (!g_unsupportedLogged.exchange(true))
            Log("[fgpace] frame pacing tuning not supported by %s (needs AMD's FSR 3.1.4 DLL or the SDK 2.x DLLs); nothing changed",
                g_supported ? "this library" : LibraryInfo().name);
        return;
    }
    PacingTuning t = TuningFor(set);
    KeyValueDesc d{};
    d.header.type = kTypeKeyValue;
    d.key = kKeyFramePacingTuning;
    d.ptr = &t;
    void* ctx = g_context;
    const uint32_t r = configure(&ctx, &d.header);
    if (r == 0) {
        g_applied = set;
        s_configured.fetch_add(1, std::memory_order_relaxed);
        if (keptForDriver) g_driverLogged = true;
    } else {
        s_failed.fetch_add(1, std::memory_order_relaxed);
    }
    Log("[fgpace] frame generation swap chain pacing set to %s%s: ffxConfigure returned %u%s", ModeName(set),
        keptForDriver ? " = Adrenalin's driver swap chain's own pacing (FrameGenPacingTuning=1)" : "", r, r ? " (left as it was)" : "");
}


uint32_t CreateHook(void** context, ApiHeader* desc, const void* memCb)
{
    const uint64_t type = desc ? desc->type : 0;
    const bool swapChain = type == kTypeSwapWrap || type == kTypeSwapNew || type == kTypeSwapHwnd;
    const uint32_t r = g_create.load()(context, desc, memCb);
    const bool driver = r == 0 && context && *context && LogProvider(*context, type);
    if (r != 0 || !swapChain || !context || !*context) return r;
    s_contexts.fetch_add(1, std::memory_order_relaxed);
    g_queueAsync = -1;  // a new swap chain; its generation queue is learnt from its first accepted configure
    AcquireSRWLockExclusive(&g_lock);
    g_context = *context;
    g_applied = 0;
    g_driverChain = driver;
    g_driverLogged = false;
    const int mode = g_mode.load();
    Log("[fgpace] frame generation swap chain context created (desc type 0x%llX)%s", static_cast<unsigned long long>(type),
        mode ? "" : "; pacing left as the game has it (FrameGenPacingTuning=0)");
    ApplyLocked(mode);
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}

uint32_t DestroyHook(void** context, const void* memCb)
{
    AcquireSRWLockExclusive(&g_lock);
    if (context && *context && *context == g_context) {
        g_queueAsync = -1;
        g_context = nullptr;
        g_applied = 0;
        g_driverChain = false;
    }
    const uint32_t r = g_destroy.load()(context, memCb);
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}

// ---- the call order AMD's ML frame generation requires (log only) ----
// AMD (SDK 2.3.0 frame-interpolation-ml.md): per frame ffxConfigure(frame generation) -> ffxDispatch(prepare) ->
// ffxDispatch(frame generation); "calling these functions out of order may result in incorrect rendering results and
// prohibits future automatic driver upgrades". The game's plugin makes these calls (the generation dispatch from the
// swap chain's callback, at present); the redirected ffxConfigure / ffxDispatch exports note each one by its frameID
// (configure desc +136, prepare +16, generation +304; SDK 1.1.4 layouts, unchanged in 2.x) and pass it on unchanged.
// A frame is in order when its configure came before its prepare and its prepare before its generation dispatch.
constexpr uint64_t kTypeFgConfigure = 0x00020002, kTypeFgDispatch = 0x00020003, kTypeFgPrepare = 0x00020004;
constexpr uint32_t kConfigureFrameId = 136, kPrepareFrameId = 16, kDispatchFrameId = 304;
struct OrderEntry { uint64_t id, seqC, seqP; };
OrderEntry g_order[64];              // by frameID & 63, under g_orderLock
SRWLOCK g_orderLock = SRWLOCK_INIT;
uint64_t g_orderSeq = 0, g_lastPrepareId = 0;
bool g_anyPrepare = false;
FrameGenOrderStats g_os;             // under g_orderLock
int g_orderLogged = 0;               // the first calls, logged one by one
std::atomic<DispatchFnApi> g_dispatchApi{nullptr};
std::atomic<ConfigureFn> g_configureNext{nullptr};  // what the redirected ffxConfigure passes calls to

uint64_t FrameIdAt(const ApiHeader* desc, uint32_t off)
{
    uint64_t id;
    memcpy(&id, reinterpret_cast<const uint8_t*>(desc) + off, sizeof id);
    return id;
}

void NoteOrder(uint64_t type, const ApiHeader* desc)
{
    if (!desc || (type != kTypeFgConfigure && type != kTypeFgPrepare && type != kTypeFgDispatch)) return;
    AcquireSRWLockExclusive(&g_orderLock);
    const uint64_t seq = ++g_orderSeq;
    const uint64_t id = FrameIdAt(desc, type == kTypeFgConfigure ? kConfigureFrameId : type == kTypeFgPrepare ? kPrepareFrameId : kDispatchFrameId);
    OrderEntry& e = g_order[id & 63];
    const char* verdict = "";
    if (type == kTypeFgConfigure) {
        ++g_os.configures;
        if (e.id != id) e = OrderEntry{id, 0, 0};
        if (!e.seqC) e.seqC = seq;
    } else if (type == kTypeFgPrepare) {
        ++g_os.prepares;
        if (g_anyPrepare && id != g_lastPrepareId + 1) ++g_os.idJumps;  // AMD: frameID must step by exactly one
        g_anyPrepare = true;
        g_lastPrepareId = id;
        if (e.id != id) e = OrderEntry{id, 0, 0};
        e.seqP = seq;
    } else {
        ++g_os.dispatches;
        if (e.id != id || !e.seqP) { ++g_os.noPrepare; verdict = " (no prepare for this frame)"; }
        else if (!e.seqC) { ++g_os.noConfigure; verdict = " (no configure for this frame)"; }
        else if (!(e.seqC < e.seqP)) { ++g_os.outOfOrder; verdict = " (configure after prepare)"; }
        else { ++g_os.inOrder; verdict = " (frame in order)"; }
    }
    const bool log = g_orderLogged < 9 && !g_supported;
    if (log) ++g_orderLogged;
    ReleaseSRWLockExclusive(&g_orderLock);
    if (log)
        Log("[fgorder] %s frameID %llu, thread %lu%s",
            type == kTypeFgConfigure ? "configure" : type == kTypeFgPrepare ? "prepare  " : "generate ",
            static_cast<unsigned long long>(id), GetCurrentThreadId(), verdict);
}

// ---- whether AMD's frame generation presenter can have presents pending (S-060; CmdMemPregrow asks) ----
// AMD's frame generation swap chain (FidelityFX SDK FrameInterpolationSwapchainDX12.cpp, the driver's ML provider in the same way:
// dump of 2026-11-21) presents a generated frame and its real frame from its own presenter thread: before each Present that thread
// waits for the GPU to finish the frame's composition, and after it signals its present fence on the GPU with the frame's number. A
// frame without generation goes out on the game's own thread at once and signals the next number. When the game hands over such a
// frame right behind a generated one and the presenter's last Present comes after it, the presenter's lower number is signalled
// last: the fence stays one behind what the swap chain counts as sent, and the next configure that changes the generation state
// waits for it with no time limit (AMD's waitForPresents). That is the freeze at the first loading screen: the game turns
// generation off there, two frames go out back to back, and in the frozen launches the presenter's real frame went out 5-8 ms
// after the game's own (0.2-0.4 ms before it in the launches that loaded; findings "freeze1122"). CmdMemPregrow's burst of
// driver memory work fell on that moment. So it does its driver work only while this says quiet: generation configured off (or never
// configured) and no configure under way, i.e. after the configure that turned it off has returned OK (which waited for every pending
// present). Known gaps, outside the race window: a library unload and reload is not watched (the state stays as it was).
std::atomic<int> g_fgEnabled{-1};        // the last frame generation configure entered: -1 none seen, 0 generation off, 1 on
std::atomic<int> g_fgInConfigure{0};     // frame generation configures under way
std::atomic<uint32_t> g_fgSwitches{0};   // changes of the configured state (logged: the first few)
std::atomic<bool> g_configureWatched{false};
constexpr uint32_t kConfigureEnabled = 56;  // ffxConfigureDescFrameGeneration::frameGenerationEnabled (bool; SDK 1.1 and 2.x headers)
constexpr uint32_t kSwitchesLogged = 12;

// ---- FrameGenOffRaceFix (S-076): a frame generation "on" that overlaps an "off" from another thread is not passed on ----
// The game's FSR plugin configures frame generation from two threads: the RHI thread sends an "on" configure for every frame it
// hands over (exe+0x40884B7, build 19115871), the render thread sends "off" when the game stops generating (loading screens,
// doors, the main menu; exe+0x409A1B4). AMD's library serializes the two, so an "on" that the RHI thread sent while the render
// thread's "off" was still inside AMD's code is applied AFTER it and turns generation on again behind the game's back. In our
// repro (fgqueue, 2026-12-01: the game's FSR 3.1.0 DLL, AllowAsyncWorkloads 1, 4K FG, IC Market doors then the main menu) the
// one such overlap in ~140 off/on pairs came a few milliseconds before the render thread's next "off" stuck for ever in AMD's
// wait for the game fence (the S-076 hang record). With the key on, frame generation configures are passed to AMD one at a time
// in the order they reach us, and an "on" that overlapped an "off" (the "off" entered first, or was applied while the "on" waited
// its turn) returns OK without reaching AMD: the "off" wins, as the render thread meant. The RHI thread sends "on" again with the
// next frame if the game still generates, so at most one frame starts generation one frame later. "Off" configures and every
// other call pass as before. AMD's struct (ffxConfigureDescFrameGeneration, 144 bytes, type 0x20002) is the same in every SDK
// since 1.1.0: frameGenerationEnabled at +56, allowAsyncWorkloads at +57, swapChain at +16, frameID at +136.
//
// Mode 2 (fgrace3, 2026-12-08; a 2.0.0 player hung with mode 1 and no overlapping "on" at the hang): the RHI thread runs the "on"
// commands the render thread queued for earlier frames, so an "on" queued BEFORE the render thread's "off" can also reach AMD
// AFTER the "off" has returned, when the RHI thread lags further behind than the "off" takes inside AMD (7-23 ms here). AMD then
// ends up on again exactly as in the overlap, and the next "off" waits for ever. At every "off" from the render thread the hook
// queues an RHI thread fence on the immediate command list (UE 5.3 FRHICommandListBase::RHIThreadFence, translate_frame_fence.cpp):
// every command the render thread queued before the "off" runs on the RHI thread before that fence, every command of a later frame
// after it. An "on" that reaches us while the newest such fence has not run yet ("late") was queued before the "off": mode 1 counts
// it (stats line, hang record), mode 2 returns OK without passing it on, like an overlapping one. Exact by the queue's order,
// whatever the GPU speed, the RHI thread's lag or the "off"'s time inside AMD. Without a separate RHI thread (no fence) nothing is
// late; without the patterns the check is off and mode 2 acts as mode 1 (one log line).
//
// For the hang record: a ring of the last 16 frame generation configures (on/off, thread, when, ms inside AMD, what was done).
constexpr uint32_t kConfigureAllowAsync = 57;
std::atomic<bool> g_raceFix{false};
std::atomic<int> g_raceMode{0};
std::atomic<bool> g_lateCheck{false};        // the immediate command list and RHIThreadFence were found
SRWLOCK g_fenceLock = SRWLOCK_INIT;          // g_offFence: swapped by the render thread, read by "on" threads
void* g_offFence = nullptr;                  // the RHI thread fence queued at the newest "off" (one reference held)
std::atomic<uint64_t> s_lateOn{0}, s_lateDropped{0}, s_fences{0};
// 0 = not known yet, 1 = the render thread, 2 = the RHI thread, 3 = another (by the name UE gives its threads)
thread_local int t_threadKind = 0;
int ThreadKind()
{
    if (t_threadKind) return t_threadKind;
    using DescFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    static const auto desc = reinterpret_cast<DescFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    int kind = 3;
    PWSTR name = nullptr;
    if (desc && SUCCEEDED(desc(GetCurrentThread(), &name)) && name) {
        if (wcsncmp(name, L"RenderThread", 12) == 0) kind = 1;
        else if (wcsncmp(name, L"RHIThread", 9) == 0) kind = 2;
        LocalFree(name);
    }
    t_threadKind = kind;
    return kind;
}
struct FgRingEntry {
    uint64_t qpc, frameId;
    uint32_t tid, us;  // us: microseconds inside AMD, 0xFFFFFFFF = still inside (or not passed)
    uint8_t on, async, kind, outcome;  // outcome: 0 passed, 1 dropped (overlap), 2 dropped (late), 3 passed late, 4 passed overlapping (mode 0)
};
constexpr uint32_t kFgRing = 16;
FgRingEntry g_fgRing[kFgRing];
std::atomic<uint32_t> g_fgRingHead{0};
uint32_t RingAdd(int on, uint8_t async, uint64_t frameId, uint64_t qpc, uint8_t outcome)
{
    const uint32_t n = g_fgRingHead.fetch_add(1);
    FgRingEntry& e = g_fgRing[n % kFgRing];
    e.us = 0xFFFFFFFFu;
    e.qpc = qpc;
    e.frameId = frameId;
    e.tid = GetCurrentThreadId();
    e.on = static_cast<uint8_t>(on);
    e.async = async;
    e.kind = static_cast<uint8_t>(t_threadKind);
    e.outcome = outcome;
    return n;
}
// render thread, at an "off": the newest fence replaces the previous one
void QueueOffFence()
{
    void* const ev = QueueImmediateFence();
    if (!ev && ImmediateFenceUnavailable()) g_lateCheck = false;  // the list failed its check: the late check is off (logged there)
    AcquireSRWLockExclusive(&g_fenceLock);
    void* const old = g_offFence;
    g_offFence = ev;
    ReleaseSRWLockExclusive(&g_fenceLock);
    FenceEventRelease(old);
    if (ev) s_fences.fetch_add(1, std::memory_order_relaxed);
}
// an "on": the newest "off"'s fence has not run on the RHI thread yet (this "on" was queued before that "off")
bool OffFencePending()
{
    AcquireSRWLockShared(&g_fenceLock);
    const bool pending = g_offFence && !FenceEventDone(g_offFence);
    ReleaseSRWLockShared(&g_fenceLock);
    return pending;
}
SRWLOCK g_fgCfgLock = SRWLOCK_INIT;          // with the key on: one frame generation configure inside AMD at a time
std::atomic<int> g_offPending{0};            // "off" configures entered and not yet returned
std::atomic<int> g_cfgWaiters{0};            // configures waiting for g_fgCfgLock (self-test)
thread_local bool t_inFgConfigure = false;   // a configure of this thread is inside the hook: a nested one passes straight on
std::atomic<uint64_t> g_offApplied{0};       // "off" configures AMD returned from
std::atomic<uint64_t> s_offSeen{0}, s_overlapOn{0}, s_droppedOn{0}, s_queueChanges{0};
// for the hang record: the thread inside AMD's frame generation configure, since when, the game's call site, on/off
std::atomic<uint32_t> g_cfgTid{0};
std::atomic<uint64_t> g_cfgSince{0};
std::atomic<uintptr_t> g_cfgCaller{0};
std::atomic<int> g_cfgOn{0};

uint64_t QpcNow()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
int64_t QpcFreq()
{
    static const int64_t f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q.QuadPart; }();
    return f;
}

// Everything a frame generation configure holds, given back in one place (also when a C++ exception unwinds through the hook):
// the hang record's slot, the "off" applied / pending counts, the lock, the re-entrancy flag.
struct FgCfgScope {
    bool off = false, locked = false, slot = false, active = true;
    void Done()
    {
        if (!active) return;
        active = false;
        if (slot) g_cfgTid.store(0, std::memory_order_release);
        if (off) g_offApplied.fetch_add(1);
        if (locked) ReleaseSRWLockExclusive(&g_fgCfgLock);
        if (off) g_offPending.fetch_sub(1);
        t_inFgConfigure = false;
    }
    ~FgCfgScope() { Done(); }
};

uint32_t ConfigureHook(void** context, const ApiHeader* desc)
{
    const bool fg = desc && desc->type == kTypeFgConfigure;
    NoteOrder(desc ? desc->type : 0, desc);
    if (!fg) return g_configureNext.load(std::memory_order_relaxed)(context, desc);
    if (t_inFgConfigure) return g_configureNext.load(std::memory_order_relaxed)(context, desc);  // nested on this thread: as is
    FgCfgScope scope;
    t_inFgConfigure = true;
    const auto* raw = reinterpret_cast<const uint8_t*>(desc);
    const int on = raw[kConfigureEnabled] ? 1 : 0;
    const uint8_t asyncIn = raw[kConfigureAllowAsync];
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool fix = g_raceFix.load(std::memory_order_relaxed);
    const int mode = g_raceMode.load(std::memory_order_relaxed);
    const bool lateCheck = mode >= 1 && g_lateCheck.load(std::memory_order_relaxed);
    ThreadKind();
    if (!on) {
        s_offSeen.fetch_add(1, std::memory_order_relaxed);
        // before this "off" can be applied: every "on" queued before it now runs before this fence on the RHI thread
        if (lateCheck && t_threadKind == 1) QueueOffFence();
        g_offPending.fetch_add(1);
        scope.off = true;
    }
    const uint64_t offSeq0 = g_offApplied.load();
    if (fix) {
        g_cfgWaiters.fetch_add(1);
        AcquireSRWLockExclusive(&g_fgCfgLock);
        g_cfgWaiters.fetch_sub(1);
        scope.locked = true;
    }
    // an "on" overlaps an "off" when an "off" is inside (or waiting) now, or was applied since this "on" arrived
    const bool overlap = on && (g_offPending.load() > 0 || g_offApplied.load() != offSeq0);
    if (overlap) s_overlapOn.fetch_add(1, std::memory_order_relaxed);
    const bool late = on && !overlap && lateCheck && OffFencePending();
    uint64_t latePassedLog = 0;  // mode 1: logged after AMD returned and the lock is released (no file write under the lock)
    if (late) {
        const uint64_t n = s_lateOn.fetch_add(1, std::memory_order_relaxed) + 1;
        if (mode >= 2) {
            scope.Done();
            const uint64_t d = s_lateDropped.fetch_add(1, std::memory_order_relaxed) + 1;
            RingAdd(on, asyncIn, FrameIdAt(desc, kConfigureFrameId), QpcNow(), 2);
            if (d <= 5 || (d & (d - 1)) == 0)
                Log("[fgrace] frame generation \"on\" from thread %lu was queued before the game's \"off\" and came after it: not passed "
                    "to AMD, the \"off\" stays (%llu so far)", GetCurrentThreadId(), static_cast<unsigned long long>(d));
            return 0;  // FFX_API_RETURN_OK
        }
        if (n <= 5 || (n & (n - 1)) == 0) latePassedLog = n;
    }
    if (overlap && fix) {
        scope.Done();
        RingAdd(on, asyncIn, FrameIdAt(desc, kConfigureFrameId), QpcNow(), 1);
        const uint64_t n = s_droppedOn.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 5 || (n & (n - 1)) == 0)
            Log("[fgrace] frame generation \"on\" from thread %lu came while the game's \"off\" was being applied: not passed to AMD, "
                "the \"off\" stays (%llu so far)", GetCurrentThreadId(), static_cast<unsigned long long>(n));
        return 0;  // FFX_API_RETURN_OK
    }
    const auto note = [&](int was) {
        if (was == on) return;
        const uint32_t n = g_fgSwitches.fetch_add(1) + 1;
        if (n <= kSwitchesLogged)
            Log("[fgpace] frame generation configured %s by the game (frameID %llu, change %u)%s", on ? "on" : "off",
                static_cast<unsigned long long>(FrameIdAt(desc, kConfigureFrameId)), n, n == kSwitchesLogged ? "; later changes not logged" : "");
    };
    g_fgInConfigure.fetch_add(1);  // before the state: "quiet" is never seen while a configure turns generation on
    if (on) note(g_fgEnabled.exchange(1));  // "on" counts from the entry: it can't be missed
    const uint64_t t0 = QpcNow();
    const uint32_t ringSlot = RingAdd(on, asyncIn, FrameIdAt(desc, kConfigureFrameId), t0, late ? 3 : overlap ? 4 : 0);
    const uint32_t me = GetCurrentThreadId();
    uint32_t none = 0;
    const bool slot = g_cfgTid.compare_exchange_strong(none, me);  // the first one inside is the one the hang record names
    scope.slot = slot;
    if (slot) {
        g_cfgCaller.store(caller, std::memory_order_relaxed);
        g_cfgOn.store(on, std::memory_order_relaxed);
        g_cfgSince.store(t0, std::memory_order_relaxed);
    }
    const uint32_t r = g_configureNext.load(std::memory_order_relaxed)(context, desc);
    {
        const uint64_t us = (QpcNow() - t0) * 1000000ull / static_cast<uint64_t>(QpcFreq());
        FgRingEntry& e = g_fgRing[ringSlot % kFgRing];
        if (g_fgRingHead.load() - ringSlot <= kFgRing && e.qpc == t0) e.us = static_cast<uint32_t>(us < 0xFFFFFFF0ull ? us : 0xFFFFFFF0ull);
    }
    scope.Done();
    if (latePassedLog)
        Log("[fgrace] frame generation \"on\" from thread %lu was queued before the game's \"off\" and came after it: passed to AMD "
            "(FrameGenOffRaceFix=2 keeps it out) (%llu so far)", GetCurrentThreadId(), static_cast<unsigned long long>(latePassedLog));
    // which queue AMD's swap chain generates on (allowAsyncWorkloads of the last accepted configure): counted, diagnostics only
    if (r == 0 && asyncIn <= 1) {
        const int was = g_queueAsync.exchange(asyncIn);
        if (was >= 0 && was != asyncIn) s_queueChanges.fetch_add(1, std::memory_order_relaxed);
    } else {
        g_queueAsync = -1;
    }
    if (!on) {
        if (r == 0) note(g_fgEnabled.exchange(0));  // "off" counts only when AMD's configure returned OK (FFX_API_RETURN_OK)
        else { int none2 = -1; g_fgEnabled.compare_exchange_strong(none2, 1); }  // a failed "off": AMD may still be on, so not quiet
    }
    g_fgInConfigure.fetch_sub(1);
    return r;
}

uint32_t DispatchHook(void** context, const ApiHeader* desc)
{
    NoteOrder(desc ? desc->type : 0, desc);
    return g_dispatchApi.load(std::memory_order_relaxed)(context, desc);
}

// The export table entry of `name` in a loaded module (32-bit RVA), or nullptr (same as FrameGenCameraInfo's).
uint32_t* ExportSlot(uint8_t* base, const char* name)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) return nullptr;
    const auto* ex = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    const auto* names = reinterpret_cast<const uint32_t*>(base + ex->AddressOfNames);
    const auto* ordinals = reinterpret_cast<const uint16_t*>(base + ex->AddressOfNameOrdinals);
    auto* functions = reinterpret_cast<uint32_t*>(base + ex->AddressOfFunctions);
    for (DWORD i = 0; i < ex->NumberOfNames; ++i) {
        if (strcmp(reinterpret_cast<const char*>(base + names[i]), name) != 0) continue;
        if (ordinals[i] >= ex->NumberOfFunctions) return nullptr;
        uint32_t* slot = &functions[ordinals[i]];
        if (*slot >= dir.VirtualAddress && *slot < dir.VirtualAddress + dir.Size) return nullptr;  // forwarder
        return slot;
    }
    return nullptr;
}

// A jmp [rip+0] stub above the module (export RVAs are 32-bit), then the export entry pointed at it.
bool Redirect(uint8_t* base, uint8_t* stub, uint32_t* slot, const void* hook)
{
    stub[0] = 0xFF;
    stub[1] = 0x25;
    memset(stub + 2, 0, 4);
    memcpy(stub + 6, &hook, sizeof hook);
    const auto rva = static_cast<uint32_t>(stub - base);
    DWORD old;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return false;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(slot), static_cast<LONG>(rva));
    VirtualProtect(slot, sizeof *slot, old, &old);
    return true;
}

bool HookLibrary(uint8_t* base, uint32_t sizeOfImage)
{
    uint32_t* const create = ExportSlot(base, "ffxCreateContext");
    uint32_t* const destroy = ExportSlot(base, "ffxDestroyContext");
    uint32_t* const configure = ExportSlot(base, "ffxConfigure");
    if (!create || !destroy || !configure) {
        Log("[fgpace] amd_fidelityfx_dx12.dll lacks ffxCreateContext/ffxDestroyContext/ffxConfigure: FrameGenPacingTuning unavailable");
        return false;
    }
    uint32_t* const dispatch = ExportSlot(base, "ffxDispatch");
    uint8_t* const stubs = AllocNear(base, sizeOfImage, 64);
    if (!stubs || stubs <= base || static_cast<uint64_t>(stubs - base) > 0xFFFFFFC0ull) {
        Log("[fgpace] no memory above amd_fidelityfx_dx12.dll for the redirections: FrameGenPacingTuning unavailable");
        return false;
    }
    g_create = reinterpret_cast<CreateFn>(base + *create);
    g_destroy = reinterpret_cast<DestroyFn>(base + *destroy);
    g_configure = reinterpret_cast<ConfigureFn>(base + *configure);  // our own calls go straight to the library
    g_configureNext = g_configure.load();
    // ffxDispatch's entry may already lead to FrameGenCameraInfo's counter (its own stub): the order check passes calls on to it
    if (dispatch) g_dispatchApi = reinterpret_cast<DispatchFnApi>(base + *dispatch);
    if (uint32_t* const query = ExportSlot(base, "ffxQuery")) g_query = reinterpret_cast<QueryFn>(base + *query);
    DWORD old;
    VirtualProtect(stubs, 64, PAGE_READWRITE, &old);
    const bool ok1 = Redirect(base, stubs, create, reinterpret_cast<const void*>(&CreateHook));
    const bool ok2 = Redirect(base, stubs + 16, destroy, reinterpret_cast<const void*>(&DestroyHook));
    const bool ok3 = Redirect(base, stubs + 32, configure, reinterpret_cast<const void*>(&ConfigureHook));
    g_configureWatched = ok3;
    if (!ok3) Log("[fgrace] ffxConfigure not redirected: FrameGenOffRaceFix does nothing (frame generation configures pass as the game sends them)");
    const bool ok4 = dispatch && Redirect(base, stubs + 48, dispatch, reinterpret_cast<const void*>(&DispatchHook));
    VirtualProtect(stubs, 64, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), stubs, 64);
    g_library = base;
    Log("[fgpace] amd_fidelityfx_dx12.dll ffxCreateContext (+0x%X) and ffxDestroyContext (+0x%X) watched%s; ffxConfigure / "
        "ffxDispatch watched for the frame generation call order%s",
        static_cast<unsigned>(reinterpret_cast<uint8_t*>(g_create.load()) - base),
        static_cast<unsigned>(reinterpret_cast<uint8_t*>(g_destroy.load()) - base), ok1 && ok2 ? "" : " (a redirection failed)",
        ok3 && ok4 ? "" : " (not: a redirection failed)");
    return ok1 && ok2;
}

struct UnicodeStr { USHORT Length, MaximumLength; PWSTR Buffer; };
struct DllNotificationData { ULONG Flags; const UnicodeStr* FullDllName; const UnicodeStr* BaseDllName; PVOID DllBase; ULONG SizeOfImage; };
using DllNotificationFn = VOID(CALLBACK*)(ULONG reason, const DllNotificationData* data, PVOID context);
using RegisterFn = LONG(NTAPI*)(ULONG flags, DllNotificationFn callback, PVOID context, PVOID* cookie);
constexpr wchar_t kLibrary[] = L"amd_fidelityfx_dx12.dll";
PVOID g_cookie = nullptr;

VOID CALLBACK OnDllLoaded(ULONG reason, const DllNotificationData* data, PVOID)
{
    if (reason != 1 || !data || !data->BaseDllName || g_library) return;
    const UnicodeStr& n = *data->BaseDllName;
    if (n.Length != (std::size(kLibrary) - 1) * sizeof(wchar_t) || _wcsnicmp(n.Buffer, kLibrary, std::size(kLibrary) - 1) != 0) return;
    HookLibrary(static_cast<uint8_t*>(data->DllBase), data->SizeOfImage);
}

}  // namespace

int FrameGenPresentsQuiet()
{
    if (!g_configureWatched.load()) return GetModuleHandleW(kLibrary) ? -1 : 1;  // no library: no presenter of AMD's
    return g_fgEnabled.load() != 1 && g_fgInConfigure.load() == 0 ? 1 : 0;
}
// Whether another maker's frame generation is switched on cannot be read here, only whether its library is loaded (Streamline loads DLSS-G's on
// a card that can run it, whatever the player chose): then "off" is not claimed. Generation by the driver or by another program is not seen at all.
int FrameGenStateRule(bool watched, bool amdLoaded, bool quiet, bool otherLoaded, int layer)
{
    if (watched && !quiet) return 0;
    if (!watched && amdLoaded) return -1;
    return watched && !otherLoaded && layer == 0 ? 1 : 2;
}
int FrameGenState()
{
    const bool watched = g_configureWatched.load();
    bool other = false;
    for (const wchar_t* lib : {L"sl.dlss_g.dll", L"nvngx_dlssg.dll", L"libxess_fg.dll", L"dlssg_to_fsr3_amd_is_better.dll"})
        other = other || GetModuleHandleW(lib);
    return FrameGenStateRule(watched, GetModuleHandleW(kLibrary) != nullptr, FrameGenPresentsQuiet() == 1, other, GpuMenuShotLayerSeen());
}
uint32_t FrameGenSwitches() { return g_fgSwitches.load(); }

bool FrameGenOffRaceFixOn() { return g_raceFix.load(); }
int FrameGenOffRaceFixMode() { return g_raceMode.load(); }
bool FrameGenLateOnCheckAvailable() { return g_lateCheck.load(); }
void PrepareFrameGenLateOnCheck()
{
    static bool tried = false;
    if (tried) return;
    tried = true;
    g_lateCheck = FindImmediateCommandList();  // logs its own line either way
}
void SetFrameGenOffRaceFix(int mode)
{
    if (mode < 0 || mode > 2) mode = 1;
    static std::atomic<bool> started{false};
    const bool first = !started.exchange(true);
    g_raceFix = mode >= 1;
    if (g_raceMode.exchange(mode) == mode && !first) return;
    if (first && mode == 0) return;  // start-up with the key off: main.cpp logs that
    Log("[fgrace] FrameGenOffRaceFix %s %d: %s%s%s", first ? "is" : "switched to", mode,
        mode == 2 ? "frame generation configures reach AMD one at a time; an \"on\" overlapping the game's \"off\", or queued before it "
                    "and coming after it, is not passed on"
        : mode == 1 ? "frame generation configures reach AMD one at a time; an \"on\" overlapping the game's \"off\" is not passed on"
                    : "frame generation configures pass to AMD as the game sends them",
        mode == 2 && !g_lateCheck.load() ? " (the late \"on\" check is unavailable: acts as 1)" : "",
        g_configureWatched.load() ? "" : " (AMD's ffxConfigure is not watched yet: it takes effect once the library is loaded at start-up)");
}
size_t FrameGenConfigureRingText(char* out, size_t cap, uint64_t nowQpc, bool compact)
{
    if (!out || cap < 32) return 0;
    out[0] = 0;
    const uint32_t head = g_fgRingHead.load();
    if (!head) return 0;
    const uint32_t count = head < kFgRing ? head : kFgRing;
    const uint32_t shown = compact && count > 6 ? 6 : count;
    static const char* const kOutcome[] = {"passed", "not passed (overlapped an \"off\")", "not passed (late: queued before the \"off\")",
                                           "passed late (queued before the \"off\")", "passed overlapping an \"off\""};
    static const char* const kKind[] = {"?", "render thread", "RHI thread", "thread"};
    const double freqMs = static_cast<double>(QpcFreq()) / 1000.0;
    int n = compact ? snprintf(out, cap, "frame generation configures before this (oldest first, of %u):", head)
                    : snprintf(out, cap, "frame generation configures, the last %u of %u (oldest first; ms before this record):\n", count, head);
    for (uint32_t i = head - shown; i != head && n > 0 && static_cast<size_t>(n) < cap; ++i) {
        const FgRingEntry e = g_fgRing[i % kFgRing];
        const double ago = nowQpc > e.qpc ? static_cast<double>(nowQpc - e.qpc) / freqMs : 0.0;
        char inside[48];
        if (e.outcome == 1 || e.outcome == 2) snprintf(inside, sizeof inside, "-");
        else if (e.us == 0xFFFFFFFFu) snprintf(inside, sizeof inside, "still inside AMD");
        else snprintf(inside, sizeof inside, "%.1f ms inside AMD", e.us / 1000.0);
        const char* kind = kKind[e.kind < 4 ? e.kind : 0];
        if (compact)
            n += snprintf(out + n, cap - n, "%s %s %s %.0f ms before, %s, %s", i == head - shown ? "" : ";", e.on ? "on" : "off", kind, ago,
                          inside, kOutcome[e.outcome < 5 ? e.outcome : 0]);
        else
            n += snprintf(out + n, cap - n, "  %8.1f ms  %-3s %s %lu, async %u, frameID %llu, %s, %s\n", ago, e.on ? "on" : "off", kind,
                          static_cast<unsigned long>(e.tid), e.async, static_cast<unsigned long long>(e.frameId), inside,
                          kOutcome[e.outcome < 5 ? e.outcome : 0]);
    }
    if (n < 0) return 0;
    return static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}
void LogFrameGenOffRaceFixStats()
{
    static uint64_t logged = ~0ull;
    const uint64_t off = s_offSeen.load(), overlap = s_overlapOn.load(), dropped = s_droppedOn.load(), changes = s_queueChanges.load();
    const uint64_t late = s_lateOn.load(), lateDropped = s_lateDropped.load();
    if (off + overlap + dropped + changes + late + lateDropped == logged) return;
    logged = off + overlap + dropped + changes + late + lateDropped;
    char lateText[160];
    if (g_lateCheck.load())
        snprintf(lateText, sizeof lateText, "; late \"on\" (queued before an \"off\", came after it) %llu, not passed on %llu (RHI thread fences %llu)",
                 static_cast<unsigned long long>(late), static_cast<unsigned long long>(lateDropped),
                 static_cast<unsigned long long>(s_fences.load()));
    else
        snprintf(lateText, sizeof lateText, "; late \"on\" check unavailable");
    Log("[fgrace] frame generation \"off\" configures %llu; \"on\" configures overlapping an \"off\" %llu, not passed on %llu%s; "
        "generation queue changes %llu (FrameGenOffRaceFix %d)",
        static_cast<unsigned long long>(off), static_cast<unsigned long long>(overlap), static_cast<unsigned long long>(dropped), lateText,
        static_cast<unsigned long long>(changes), g_raceMode.load());
}
bool FrameGenConfigureInside(uint32_t* tid, uint64_t* sinceQpc, uintptr_t* caller, int* on)
{
    const uint32_t t = g_cfgTid.load(std::memory_order_acquire);
    if (!t) return false;
    *tid = t;
    *sinceQpc = g_cfgSince.load(std::memory_order_relaxed);
    *caller = g_cfgCaller.load(std::memory_order_relaxed);
    *on = g_cfgOn.load(std::memory_order_relaxed);
    return true;
}
FrameGenRaceCounters FrameGenRaceTestCounters()
{
    FrameGenRaceCounters c;
    c.offSeen = s_offSeen.load();
    c.overlap = s_overlapOn.load();
    c.dropped = s_droppedOn.load();
    c.changes = s_queueChanges.load();
    c.offPending = g_offPending.load();
    c.late = s_lateOn.load();
    c.lateDropped = s_lateDropped.load();
    c.fences = s_fences.load();
    c.waiters = g_cfgWaiters.load();
    return c;
}
void FrameGenRaceTestReset()
{
    g_queueAsync = -1;
    s_offSeen = 0;
    s_overlapOn = 0;
    s_droppedOn = 0;
    s_queueChanges = 0;
    s_lateOn = 0;
    s_lateDropped = 0;
    s_fences = 0;
    g_lateCheck = ImmediateCommandListForTest() && !ImmediateFenceUnavailable();
    AcquireSRWLockExclusive(&g_fenceLock);
    void* const old = g_offFence;
    g_offFence = nullptr;
    ReleaseSRWLockExclusive(&g_fenceLock);
    FenceEventRelease(old);
}
void FrameGenConfigureTestInside(uint32_t tid, uint64_t sinceQpc, uintptr_t caller, int on)
{
    g_cfgCaller = caller;
    g_cfgOn = on;
    g_cfgSince = sinceQpc;
    g_cfgTid = tid;
}

FsrLibraryInfo DescribeFsrLibrary(const void* module)
{
    FsrLibraryInfo info;
    const auto mod = static_cast<HMODULE>(const_cast<void*>(module ? module : GetModuleHandleW(kLibrary)));
    if (!mod) {
        snprintf(info.name, sizeof info.name, "not loaded");
        return info;
    }
    // the file version from the mapped module's own version resource (VS_FIXEDFILEINFO, signature 0xFEEF04BD)
    bool found = false;
    if (const HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16) /* RT_VERSION */)) {
        const DWORD size = SizeofResource(mod, res);
        const HGLOBAL h = LoadResource(mod, res);
        const auto* p = static_cast<const uint8_t*>(h ? LockResource(h) : nullptr);
        for (DWORD at = 0; p && at + sizeof(VS_FIXEDFILEINFO) <= size; at += 4) {
            const auto* ffi = reinterpret_cast<const VS_FIXEDFILEINFO*>(p + at);
            if (ffi->dwSignature != 0xFEEF04BD) continue;
            info.version[0] = HIWORD(ffi->dwFileVersionMS);
            info.version[1] = LOWORD(ffi->dwFileVersionMS);
            info.version[2] = HIWORD(ffi->dwFileVersionLS);
            info.version[3] = LOWORD(ffi->dwFileVersionLS);
            found = true;
            break;
        }
    }
    const uint64_t v = (uint64_t{info.version[0]} << 48) | (uint64_t{info.version[1]} << 32) | (uint64_t{info.version[2]} << 16) |
                       info.version[3];
    constexpr uint64_t k310 = (1ull << 48) | 36604;                         // 1.0.0.36604: the game's FSR 3.1.0 (SDK 1.1.0)
    constexpr uint64_t k314 = (1ull << 48) | (1ull << 16) | 41314;          // 1.0.1.41314: AMD's FSR 3.1.4 (SDK 1.1.4)
    if (GetModuleHandleW(L"amd_fidelityfx_framegeneration_dx12.dll") || info.version[0] >= 2) {
        info.kind = FsrLibrary::Sdk2;
        snprintf(info.name, sizeof info.name, "AMD's SDK 2.x loader");
    } else if (found && v == k310) {
        info.kind = FsrLibrary::Game310;
        snprintf(info.name, sizeof info.name, "the game's own FSR 3.1.0");
    } else if (found && v >= k314) {
        info.kind = FsrLibrary::Sdk114;
        snprintf(info.name, sizeof info.name, v == k314 ? "AMD's FSR 3.1.4 (SDK 1.1.4)" : "an AMD SDK 1.x build newer than FSR 3.1.4");
    } else {
        info.kind = FsrLibrary::Sdk11Other;  // 3.1.1-3.1.3 or unknown: whether its swap chain takes the key is not known
        snprintf(info.name, sizeof info.name, found ? "an FSR 3.1 build older than 3.1.4" : "an FSR library without a version resource");
    }
    info.pacingKey = info.providerQuery = info.kind == FsrLibrary::Sdk2 || info.kind == FsrLibrary::Sdk114;
    return info;
}

bool ApplyFrameGenPacingTuning(bool beforeGameCode, int mode)
{
    g_mode = mode;
    if (g_library || g_cookie) return true;
    if (!beforeGameCode) {  // boottriage P2: this case said "already loaded" even when the library was not loaded yet
        Log("[fgpace] FrameGenPacingTuning not installed: it is set up only at the game's start (loaded late here)");
        return false;
    }
    if (GetModuleHandleW(kLibrary)) {
        Log("[fgpace] AMD's FidelityFX library is already loaded: FrameGenPacingTuning needs the game's start (version.dll)");
        return false;
    }
    const auto reg = reinterpret_cast<RegisterFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    if (!reg || reg(0, &OnDllLoaded, nullptr, &g_cookie) != 0) {
        Log("[fgpace] no DLL load notification: FrameGenPacingTuning unavailable");
        return false;
    }
    Log("[fgpace] frame generation pacing tuning: waiting for amd_fidelityfx_dx12.dll (mode %d: %s)", mode,
        mode == 1   ? "Set B (0.01 ms, 0.3); the driver swap chain keeps its own pacing"
        : mode == 3 ? "Set B (0.01 ms, 0.3) on every swap chain"
        : mode      ? ModeName(mode)
                    : "the game's pacing until switched");
    return true;
}

void SetFrameGenPacingTuning(int mode)
{
    if (mode < 0 || mode > kMaxMode) mode = 0;
    if (g_mode.exchange(mode) == mode) return;
    AcquireSRWLockExclusive(&g_lock);
    // switched back to 0 after a tuning: AMD's defaults, which is what the game's pacing is
    if (g_context && !(mode == 0 && g_applied == 0)) ApplyLocked(mode);
    ReleaseSRWLockExclusive(&g_lock);
}

void LogFrameGenPacingStats()
{
    static uint64_t orderLogged = 0;
    AcquireSRWLockShared(&g_orderLock);
    const FrameGenOrderStats o = g_os;
    ReleaseSRWLockShared(&g_orderLock);
    if (o.configures + o.prepares + o.dispatches != orderLogged) {
        orderLogged = o.configures + o.prepares + o.dispatches;
        Log("[fgorder] since start: %llu frames generated, %llu in AMD's order (configure, prepare, generate), %llu without "
            "a prepare, %llu without a configure, %llu with the configure after the prepare; calls: %llu configure, %llu "
            "prepare; prepare frameIDs not +1: %llu",
            static_cast<unsigned long long>(o.dispatches), static_cast<unsigned long long>(o.inOrder),
            static_cast<unsigned long long>(o.noPrepare), static_cast<unsigned long long>(o.noConfigure),
            static_cast<unsigned long long>(o.outOfOrder), static_cast<unsigned long long>(o.configures),
            static_cast<unsigned long long>(o.prepares), static_cast<unsigned long long>(o.idJumps));
    }
    static uint64_t logged = 0;
    const uint64_t n = s_contexts.load() + s_configured.load() + s_failed.load();
    if (n == logged) return;
    logged = n;
    char providers[160] = {};
    AcquireSRWLockShared(&g_infoLock);
    if (g_providerFg[0] || g_providerUpscale[0])
        snprintf(providers, sizeof providers, "; providers: frame generation %s, upscaling %s", g_providerFg[0] ? g_providerFg : "?",
                 g_providerUpscale[0] ? g_providerUpscale : "?");
    ReleaseSRWLockShared(&g_infoLock);
    AcquireSRWLockShared(&g_lock);
    const char* now = g_applied == 0 && g_driverChain ? "the driver swap chain's own pacing" : ModeName(g_applied);
    ReleaseSRWLockShared(&g_lock);
    Log("[fgpace] swap chain contexts %llu, configured %llu, failed %llu; now %s%s", static_cast<unsigned long long>(s_contexts.load()),
        static_cast<unsigned long long>(s_configured.load()), static_cast<unsigned long long>(s_failed.load()), now,
        providers);
}


// self-test: the create/destroy/configure path with fakes (no library)
bool FrameGenPacingTestRun(void* fakeCreate, void* fakeDestroy, void* fakeConfigure, bool supported, int mode, void** outContext)
{
    static bool sup = false;
    sup = supported;
    g_supported = [] { return sup; };
    g_create = reinterpret_cast<CreateFn>(fakeCreate);
    g_destroy = reinterpret_cast<DestroyFn>(fakeDestroy);
    g_configure = reinterpret_cast<ConfigureFn>(fakeConfigure);
    g_mode = mode;
    alignas(8) uint8_t desc[0x40] = {};  // a whole swap chain desc; no factory (lab: nothing to time)
    reinterpret_cast<ApiHeader*>(desc)->type = kTypeSwapNew;
    void* ctx = nullptr;
    const uint32_t r = CreateHook(&ctx, reinterpret_cast<ApiHeader*>(desc), nullptr);
    if (outContext) *outContext = ctx;
    return r == 0;
}
void FrameGenPacingTestSwitch(int mode) { SetFrameGenPacingTuning(mode); }
void FrameGenPacingTestQuery(void* fakeQuery) { g_query = reinterpret_cast<QueryFn>(fakeQuery); }  // nullptr = no query
void FrameGenPacingTestDestroy(void* context) { DestroyHook(&context, nullptr); }
// self-test: a context of `type` created through the hook with `fakeQuery` as ffxQuery; returns the frame generation
// provider the stats line would name ("" if none)
const char* FrameGenPacingTestProvider(void* fakeCreate, void* fakeQuery, uint64_t type)
{
    static char out[64];
    g_supported = [] { return true; };
    g_create = reinterpret_cast<CreateFn>(fakeCreate);
    g_query = reinterpret_cast<QueryFn>(fakeQuery);
    alignas(8) uint8_t desc[0x40] = {};
    reinterpret_cast<ApiHeader*>(desc)->type = type;
    void* ctx = nullptr;
    CreateHook(&ctx, reinterpret_cast<ApiHeader*>(desc), nullptr);
    g_query = nullptr;
    AcquireSRWLockShared(&g_infoLock);
    strcpy_s(out, g_providerFg);
    ReleaseSRWLockShared(&g_infoLock);
    return out;
}
void FrameGenOrderTestReset(void* fakeConfigure, void* fakeDispatch)
{
    g_supported = [] { return true; };  // also keeps the per-call lines out of the self-test's log
    g_configureNext = reinterpret_cast<ConfigureFn>(fakeConfigure);
    g_dispatchApi = reinterpret_cast<DispatchFnApi>(fakeDispatch);
    AcquireSRWLockExclusive(&g_orderLock);
    g_os = FrameGenOrderStats{};
    memset(g_order, 0, sizeof g_order);
    g_anyPrepare = false;
    ReleaseSRWLockExclusive(&g_orderLock);
}
void FrameGenQuietTestReset(bool watched)
{
    g_configureWatched = watched;
    g_fgEnabled = -1;
    g_fgInConfigure = 0;
    g_fgSwitches = kSwitchesLogged;  // the self-test's switches stay out of the log
}
int FrameGenQuietTestInConfigure() { return g_fgInConfigure.load(); }
uint32_t FrameGenOrderTestCall(bool configure, void* desc)
{
    void* ctx = reinterpret_cast<void*>(0x1234);
    return configure ? ConfigureHook(&ctx, static_cast<ApiHeader*>(desc)) : DispatchHook(&ctx, static_cast<ApiHeader*>(desc));
}
FrameGenOrderStats FrameGenOrderTestStats()
{
    AcquireSRWLockShared(&g_orderLock);
    const FrameGenOrderStats o = g_os;
    ReleaseSRWLockShared(&g_orderLock);
    return o;
}
int FrameGenPacingTestApplied() { return g_applied; }
void* FrameGenPacingTestContext() { return g_context; }

}  // namespace opf
