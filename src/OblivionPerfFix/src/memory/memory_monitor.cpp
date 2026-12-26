// MemoryRelief and the GPU crash report.
//
// Why (2026-10-09): a play session on the test PC ended in a GPU hang (driver timeout, "GPU Crash dump Triggered")
// after 31 minutes at 4K with frame generation, climbing the road to Bruma. UE's crash report says only that the
// D3D12 device was removed. The engine collects DRED data (Lightweight DRED, on by default in 5.3 shipping: the
// render-graph pass markers each command list had completed on the GPU, and page-fault data) but writes it only to
// its log, which the shipping build does not have, so the pass that hung is lost. The report also showed Windows
// short of memory at that moment: 0.9 GB of RAM available and 1.7 GB of commit left (game 21 GB, everything else
// ~41 GB of a 64 GB limit), as in most GPU crashes on record on that PC, stock game included.
//
// GPU crash report ([General] GpuCrashReport, default on; diagnostics only). When the game reports a GPU crash, UE
// raises exception 0x8000 (WindowsPlatformCrashContext's GPU-crash code) on the thread that noticed it, inside
// TerminateOnGPUCrash(device). A vectored handler then finds the game's D3D12 device on that thread's registers and
// stack (a pointer whose object has its vtable in the D3D12 runtime, asked through COM for the device directly or as
// the device of a queue, list or resource) and writes to OblivionPerfFix.log, before UE's crash reporter runs: the
// device-removed reason and DRED device state, every command list the GPU had started but not finished with the pass
// markers that were open where it stopped, the page-fault address and the allocations around it, and the memory
// samples of the last 30 seconds. The handler only reads and logs; the exception then goes on as before. Nothing is
// hooked: the device cannot be caught at creation (on AMD GPUs the engine creates it inside the driver's AGS
// extension, past every import of the exe), and a remembered pointer could belong to one of the engine's short-lived
// test devices.
//
// Memory line ([mem], with the other statistics every StatsIntervalSeconds): Windows' available RAM and commit, the
// game's private bytes and working set, and its video memory use against the budget Windows gives it (DXGI
// QueryVideoMemoryInfo on the GPU the game uses most memory on), with the extremes of the interval. Sampled once a
// second.
//
// MemoryRelief (default on). LumenKeepArrayCapacity and UploadMemoryKeep keep memory on purpose (Lumen arrays keep their capacity, empty
// upload pools stay for the session: up to ~0.5 GB of RAM and commit) and parallel translate (RdgParallelTranslate) costs ~0.7 GB
// of video memory (its own command allocators and the paused buffer defragmentation). When Windows itself runs
// short, that memory is better given back: while available RAM stays under MemoryReliefRamMB (1024) for 3 seconds,
// UploadMemoryKeep behaves as the game does (kept upload pools are released over its frame ramp); while available commit plus the
// room the page files can still grow by stays under MemoryReliefCommitMB (1024), LumenKeepArrayCapacity does as well (the Lumen arrays
// shrink at their next consolidation; see UpdateRelief for why RAM alone does not need that). RAM and commit go back
// once there is twice the threshold free for 60 seconds. While the game's video memory stays over the budget Windows
// gives it, upload retention is suspended first, then parallel translate if needed, only while that helps (see
// VramRelief). Each change is logged. What is drawn never changes.
//
// SharedMemoryGpu (default 2; worker allyfreeze, 2026-10-31). On a GPU without its own memory (D3D12 UMA: integrated
// GPUs, APUs, handhelds such as the ROG Ally) every GPU allocation, upload heaps included, is system RAM: D3D12's L0 pool
// and DXGI's LOCAL segment group are the same memory there, and the "video memory budget" is the share of RAM Windows lets
// the GPU have; it does not see what the CPU side uses. On a 16 GB handheld the stock game already runs close to the end of
// RAM, and what the fixes keep on purpose (UploadMemoryKeep's upload pools up to ~0.5 GB, GpuSceneKeepCapacity's and
// RtSceneBufferKeep's spare buffer capacity, LumenKeepArrayCapacity's spare array capacity, OsPageCache's 64 MB) then comes
// out of the same RAM the game and Windows need. A player's ROG Ally (16 GB, Z1 Extreme) froze hard with 1.2.1 defaults.
// So once the game's device exists, the monitor thread asks it once (GameDevice(), the game's own from its renderer:
// game_device.cpp; CheckFeatureSupport D3D12_FEATURE_ARCHITECTURE1, else ..._ARCHITECTURE)
// and, on a UMA GPU, those fixes act as the game (through their stock paths: upload pools released over UploadMemoryKeep's
// ramp, Lumen arrays and GPU scene buffers shrinking at their next resize, the TLAS buffer re-created as in the game,
// OsPageCache off), RdgParallelTranslate's automatic mode stays off, and CommandAllocatorTrim counts as "tight" (spare
// copy allocators handed back after loads: less than the game keeps). Until the answer is in (seconds after the device is
// made, before any world loads) the automatic parallel translate waits; the keeps start as configured.
// The automatic mode (2) is narrower than "UMA" (decided 2026-10-31): only on Windows itself, not under Wine
// (Proton on Linux and the Steam Deck, CrossOver on Apple Silicon Macs: ntdll exports wine_get_version there; those
// systems handle running out of RAM their own way: macOS compressing and swapping, Linux's OOM killer ending the game),
// and only with less than 20 GB of RAM installed. 20 GB: handhelds and APU laptops come with 16, 24 or 32 GB; the
// installed size (GetPhysicallyInstalledSystemMemory, from the firmware's table) counts the GPU's carve-out, so it is the
// module size give or take a little, and 20 lies half way between 16 and 24: the 16 GB Ally / Legion Go / Claw are in,
// the 24 GB Ally X (where players report the fixes working well) and bigger APUs keep the fixes. When the installed size
// is not available Windows' total is used (the carve-out not counted: a 24 GB device giving the GPU 4 GB or more would
// then count as small, the safe side). Under Wine the device is not asked at all.
// SharedMemoryGpu=0 keeps the fixes as on a GPU with its own memory, 1 acts as on a shared-memory GPU on any PC (how the
// path is tested on a desktop). Live; one log line per change, naming the reasons (UMA, Wine, RAM).
#include "common.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace opf {
namespace {

constexpr DWORD kUeGpuCrashException = 0x8000;  // UE: ReportGPUCrash raises it (WindowsPlatformCrashContext.cpp)
constexpr double kGB = 1024.0 * 1024.0 * 1024.0;

// ---- finding the game's device at the crash ----

struct Range {
    const uint8_t* lo = nullptr;
    const uint8_t* hi = nullptr;
};

Range ModuleRange(const wchar_t* name)
{
    auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(name));
    if (!base) return {};
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    return {base, base + nt->OptionalHeader.SizeOfImage};
}

// Committed, readable, and no guard page (touching another thread's stack guard would break its growth).
bool Readable(const void* p, size_t size)
{
    const auto a = reinterpret_cast<uintptr_t>(p);
    if (a < 0x10000 || a > 0x00007FFFFFFFFFF0ull || (a & 7)) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    if (!(mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                         PAGE_EXECUTE_WRITECOPY)))
        return false;
    return a + size <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

// p is a D3D12 runtime object: the device itself, or something that has one (ID3D12DeviceChild). AddRef'd, or null.
ID3D12Device* AskForDevice(IUnknown* p)
{
    __try {
        ID3D12Device* d = nullptr;
        if (SUCCEEDED(p->QueryInterface(IID_PPV_ARGS(&d))) && d) return d;
        ID3D12DeviceChild* child = nullptr;
        if (SUCCEEDED(p->QueryInterface(IID_PPV_ARGS(&child))) && child) {
            const HRESULT hr = child->GetDevice(IID_PPV_ARGS(&d));
            child->Release();
            if (SUCCEEDED(hr) && d) return d;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

struct Finder {
    Range mods[3];
    int candidates = 0;
};

bool ReadWord(const void* at, const uint8_t** out)
{
    __try {
        *out = *static_cast<const uint8_t* const*>(at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A COM object of the runtime: its first word points to a vtable in a read-only part of a D3D12 module, and the vtable's
// first entry (QueryInterface) into the same module. Only then is it asked anything.
ID3D12Device* TryCandidate(Finder& f, uintptr_t value)
{
    const void* p = reinterpret_cast<const void*>(value);
    const uint8_t *vtable = nullptr, *qi = nullptr;
    if (!Readable(p, sizeof(void*)) || !ReadWord(p, &vtable)) return nullptr;
    const Range* mod = nullptr;
    for (const Range& m : f.mods)
        if (m.lo && vtable >= m.lo && vtable < m.hi) mod = &m;
    if (!mod) return nullptr;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(vtable, &mbi, sizeof mbi) || (mbi.Protect & 0xFF) != PAGE_READONLY) return nullptr;
    if (!ReadWord(vtable, &qi) || qi < mod->lo || qi >= mod->hi) return nullptr;
    ++f.candidates;
    return AskForDevice(reinterpret_cast<IUnknown*>(value));
}

// Registers first, then the words in [lo, hi) (the crashing thread's stack).
ID3D12Device* FindDevice(const CONTEXT* ctx, const uintptr_t* lo, const uintptr_t* hi, int* candidates)
{
    Finder f;
    f.mods[0] = ModuleRange(L"D3D12Core.dll");
    f.mods[1] = ModuleRange(L"d3d12.dll");
    f.mods[2] = ModuleRange(L"D3D12SDKLayers.dll");
    ID3D12Device* d = nullptr;
    if (ctx) {
        const DWORD64 regs[] = {ctx->Rax, ctx->Rbx, ctx->Rcx, ctx->Rdx, ctx->Rsi, ctx->Rdi, ctx->Rbp, ctx->R8,
                                ctx->R9,  ctx->R10, ctx->R11, ctx->R12, ctx->R13, ctx->R14, ctx->R15};
        for (DWORD64 r : regs)
            if (!d) d = TryCandidate(f, r);
    }
    for (const uintptr_t* w = lo; !d && w < hi; ++w) d = TryCandidate(f, *w);
    *candidates = f.candidates;
    return d;
}

// ---- memory samples ----

struct Sample {
    ULONGLONG tick;
    uint64_t ramFree, ramTotal, commitFree, commitLimit;  // Windows (GlobalMemoryStatusEx)
    uint64_t commitGrow;                                  // room the page files can still grow by (PageFileGrowRoom)
    uint64_t priv, ws;                                    // the game process
    uint64_t vram, vramBudget, shared, sharedBudget;      // the game on its GPU (0 = not known yet)
    uint32_t frames, worstFrameUs, gpuFrameUs;            // game-thread frames in the second before, the longest, GPU time (HitchLedger)
    bool framesKnown;
};

constexpr int kRing = 64;  // a minute at one sample per second (the GPU crash report prints them all)
Sample g_ring[kRing];
std::atomic<unsigned> g_ringNext{0};

IDXGIAdapter3* g_adapter = nullptr;  // the GPU the game uses (set once by the monitor thread)
ULONGLONG g_nextAdapterTry = 0;

// The hardware adapter on which this process uses the most video memory (the game's GPU once it renders).
void OpenAdapter()
{
    const ULONGLONG now = GetTickCount64();
    if (g_adapter || now < g_nextAdapterTry) return;
    g_nextAdapterTry = now + 10000;
    HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
    if (!dxgi || !GetModuleHandleW(L"D3D12Core.dll")) return;
    auto create = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
    IDXGIFactory1* factory = nullptr;
    if (!create || FAILED(create(IID_PPV_ARGS(&factory))) || !factory) return;
    IDXGIAdapter3* best = nullptr;
    uint64_t bestUsage = 0;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        IDXGIAdapter3* a3 = nullptr;
        DXGI_QUERY_VIDEO_MEMORY_INFO local{};
        if (SUCCEEDED(a->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&a3))) && a3 &&
            SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) && local.CurrentUsage > bestUsage) {
            if (best) best->Release();
            best = a3;
            bestUsage = local.CurrentUsage;
        } else if (a3) a3->Release();
        a->Release();
    }
    factory->Release();
    if (best && bestUsage >= (256ull << 20)) {
        g_adapter = best;
        DXGI_ADAPTER_DESC1 desc{};
        best->GetDesc1(&desc);
        char name[128];
        WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof name, nullptr, nullptr);
        Log("[mem] the game's GPU: %s, %.1f GB video memory", name, desc.DedicatedVideoMemory / kGB);
        // CrashReport's summary: the GPU, its video memory and its user-mode driver's version, kept as text (no call at a crash)
        LARGE_INTEGER umd{};
        const bool umdOk = SUCCEEDED(best->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd));
        char line[256];
        sprintf_s(line, "GPU: %s, %.1f GB video memory, vendor %04X device %04X, driver (UMD) %s", name, desc.DedicatedVideoMemory / kGB,
                  desc.VendorId, desc.DeviceId, "?");
        if (umdOk)
            sprintf_s(line, "GPU: %s, %.1f GB video memory, vendor %04X device %04X, driver (UMD) %u.%u.%u.%u", name,
                      desc.DedicatedVideoMemory / kGB, desc.VendorId, desc.DeviceId, static_cast<unsigned>(umd.HighPart >> 16),
                      static_cast<unsigned>(umd.HighPart & 0xFFFF), static_cast<unsigned>(umd.LowPart >> 16),
                      static_cast<unsigned>(umd.LowPart & 0xFFFF));
        CrashReportSetGpuLine(line);
        Log("[crash] %s", line);
    } else if (best) best->Release();
}

// ---- SharedMemoryGpu: does the game's GPU use system RAM? ----

std::atomic<int> g_gpuKind{static_cast<int>(GpuMemoryKind::Pending)};

// "UMA yes, Wine no, RAM 16.0 GB installed: applies" and the like, for the log lines.
void SharedGpuReasons(int mode, GpuMemoryKind kind, const SharedGpuHost& host, char* out, size_t size)
{
    const bool on = SharedMemoryGpuWanted(mode, kind, host.wine, host.ramMB);
    sprintf_s(out, size, "UMA %s, Wine %s, RAM %.1f GB %s: SharedMemoryGpu=%d %s",
              kind == GpuMemoryKind::Shared      ? "yes"
              : kind == GpuMemoryKind::Dedicated ? "no"
              : kind == GpuMemoryKind::Pending   ? "not asked yet"
              : host.wine                        ? "not asked (Wine)"
                                                 : "not known",
              host.wine ? "yes" : "no", host.ramMB / 1024.0, host.ramInstalled ? "installed" : host.ramMB ? "seen by Windows" : "(not known)",
              mode,
              mode == 1 ? "(forced in the ini) applies"
              : mode == 0 ? "(off in the ini) does not apply"
              : on      ? "(automatic) applies"
              : kind != GpuMemoryKind::Shared ? "(automatic) does not apply: not a UMA GPU"
              : host.wine ? "(automatic) does not apply: under Wine"
                          : "(automatic) does not apply: 20 GB of RAM or more");
}

// Once, on the monitor thread, after OpenAdapter found the game's GPU and GameDeviceTick its device (Pending while that still
// looks; it gives up by itself). Under Wine not asked.
void DetectGpuMemoryKind(int mode)
{
    if (g_gpuKind.load() != static_cast<int>(GpuMemoryKind::Pending) || !g_adapter) return;
    const SharedGpuHost host = SharedGpuHostFacts();
    if (!host.wine && GameDevicePending()) return;
    ID3D12Device* const d = host.wine ? nullptr : GameDevice();
    DXGI_ADAPTER_DESC1 desc{};
    g_adapter->GetDesc1(&desc);
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, nonLocal{};
    g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
    g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal);
    bool coherent = false;
    const GpuMemoryKind kind = QueryGpuMemoryKind(d, &coherent);  // Unknown without a device
    g_gpuKind = static_cast<int>(kind);
    char reasons[200];
    SharedGpuReasons(mode, kind, host, reasons, sizeof reasons);
    Log("[mem] the game's GPU memory: %s (D3D12 architecture%s); DXGI: dedicated %.2f GB, dedicated system %.2f GB, shared "
        "system %.2f GB, budget %.2f GB local / %.2f GB non-local; %s",
        kind == GpuMemoryKind::Shared      ? "system RAM (UMA)"
        : kind == GpuMemoryKind::Dedicated ? "its own video memory"
        : host.wine                        ? "not asked under Wine"
                                           : "not known (treated as a GPU with its own memory)",
        kind != GpuMemoryKind::Unknown ? (coherent ? ", cache-coherent" : "") : d ? " not answered" : " not asked",
        desc.DedicatedVideoMemory / kGB, desc.DedicatedSystemMemory / kGB, desc.SharedSystemMemory / kGB, local.Budget / kGB,
        nonLocal.Budget / kGB, reasons);
}

// For RdgParallelTranslate's automatic mode: the largest dedicated video memory among the hardware GPUs, asked once (monitor thread;
// dxgi.dll is loaded here, never under the loader lock). The game runs on the biggest GPU of the PC in practice.
uint64_t g_largestGpuMB = 0;
char g_largestGpuName[128] = "";
bool g_largestGpuAsked = false;

// The latest sample's video memory (bytes; 0 = not known yet), for VramCounterFix's game-thread reads.
std::atomic<uint64_t> g_lastVram{0}, g_lastVramBudget{0};
// The latest sample's commit room (available commit + page file growth room, bytes), for LumenGroupsPrior's gate.
std::atomic<uint64_t> g_lastCommitRoom{0}, g_lastCommitFree{0};
std::atomic<bool> g_commitKnown{false};

}  // namespace

IDXGIAdapter3* GameAdapter() { return g_adapter; }

bool LatestGameVram(uint64_t* used, uint64_t* budget)
{
    *used = g_lastVram.load(std::memory_order_relaxed);
    *budget = g_lastVramBudget.load(std::memory_order_relaxed);
    return *budget != 0;
}

bool GameVramNow(uint64_t* used)
{
    DXGI_QUERY_VIDEO_MEMORY_INFO local{};
    if (!g_adapter || FAILED(g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local))) return false;
    *used = local.CurrentUsage;
    return true;
}

bool LatestCommitRoom(uint64_t* room, uint64_t* available)
{
    const bool known = g_commitKnown.load(std::memory_order_acquire);  // first: the values below are at least that sample's
    *room = g_lastCommitRoom.load(std::memory_order_relaxed);
    *available = g_lastCommitFree.load(std::memory_order_relaxed);
    return known;
}

GpuMemoryKind GameGpuMemoryKind() { return static_cast<GpuMemoryKind>(g_gpuKind.load()); }

GpuMemoryKind QueryGpuMemoryKind(void* device, bool* cacheCoherent)
{
    *cacheCoherent = false;
    auto* d = static_cast<ID3D12Device*>(device);
    if (!d) return GpuMemoryKind::Unknown;
    __try {
        D3D12_FEATURE_DATA_ARCHITECTURE1 a1{};
        if (SUCCEEDED(d->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE1, &a1, sizeof a1))) {
            *cacheCoherent = a1.CacheCoherentUMA != FALSE;
            return a1.UMA ? GpuMemoryKind::Shared : GpuMemoryKind::Dedicated;
        }
        D3D12_FEATURE_DATA_ARCHITECTURE a{};
        if (SUCCEEDED(d->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &a, sizeof a))) {
            *cacheCoherent = a.CacheCoherentUMA != FALSE;
            return a.UMA ? GpuMemoryKind::Shared : GpuMemoryKind::Dedicated;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return GpuMemoryKind::Unknown;
}

SharedGpuHost SharedGpuHostFacts()
{
    static const SharedGpuHost facts = [] {
        SharedGpuHost f;
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        f.wine = ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
        using InstalledFn = BOOL(WINAPI*)(PULONGLONG kb);
        const auto installed = reinterpret_cast<InstalledFn>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetPhysicallyInstalledSystemMemory"));
        ULONGLONG kb = 0;
        if (installed && installed(&kb) && kb) {
            f.ramMB = kb / 1024;
            f.ramInstalled = true;
        } else {
            MEMORYSTATUSEX ms{sizeof ms};
            if (GlobalMemoryStatusEx(&ms)) f.ramMB = ms.ullTotalPhys >> 20;
        }
        return f;
    }();
    return facts;
}

WineHostInfo ReadWineHost(const void* wineGetVersion, const void* wineGetHostVersion)
{
    WineHostInfo h;
    h.wine = wineGetVersion != nullptr;
    __try {
        if (wineGetVersion) {
            const char* v = reinterpret_cast<const char*(__cdecl*)()>(wineGetVersion)();
            if (v) strncpy_s(h.version, v, _TRUNCATE);
        }
        if (h.wine && wineGetHostVersion) {
            const char* sys = nullptr;
            const char* rel = nullptr;
            reinterpret_cast<void(__cdecl*)(const char**, const char**)>(wineGetHostVersion)(&sys, &rel);
            if (sys) strncpy_s(h.sysname, sys, _TRUNCATE);
            if (rel) strncpy_s(h.release, rel, _TRUNCATE);
            h.hostKnown = h.sysname[0] != 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        h.hostKnown = false;
    }
    return h;
}

WineHostInfo WineHostFacts()
{
    static const WineHostInfo facts = [] {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return ReadWineHost(ntdll ? reinterpret_cast<const void*>(GetProcAddress(ntdll, "wine_get_version")) : nullptr,
                            ntdll ? reinterpret_cast<const void*>(GetProcAddress(ntdll, "wine_get_host_version")) : nullptr);
    }();
    return facts;
}

bool RdgSubmitBatchOffOnHost(int macOffKey, const WineHostInfo& host)
{
    if (macOffKey == 0 || !host.wine) return false;
    return !host.hostKnown || _stricmp(host.sysname, "Darwin") == 0;
}

int RdgSubmitBatchEffective(int configured, bool hostOff) { return hostOff ? 0 : configured; }

bool SharedMemoryGpuPossible(int mode, bool wine, uint64_t ramMB)
{
    if (mode == 0) return false;
    if (mode == 1) return true;
    return !wine && ramMB && ramMB < kSharedGpuMaxRamMB;  // 2 (and any other value): automatic
}

bool SharedMemoryGpuWanted(int mode, GpuMemoryKind kind, bool wine, uint64_t ramMB)
{
    if (mode == 1) return true;
    return SharedMemoryGpuPossible(mode, wine, ramMB) && kind == GpuMemoryKind::Shared;
}

bool SharedMemoryGpuWaitForAnswer(int mode)
{
    const SharedGpuHost host = SharedGpuHostFacts();
    return mode != 1 && SharedMemoryGpuPossible(mode, host.wine, host.ramMB) && GameGpuMemoryKind() == GpuMemoryKind::Pending;
}

namespace {
bool SharedNow(int mode)
{
    const SharedGpuHost host = SharedGpuHostFacts();
    return SharedMemoryGpuWanted(mode, GameGpuMemoryKind(), host.wine, host.ramMB);
}
}  // namespace

bool AllocatorTrimTightStep(bool tight, uint64_t vram, uint64_t budget, uint64_t headroom, bool shared)
{
    if (!headroom || shared) return true;
    if (budget && vram + headroom > budget) return true;
    if (budget && vram + headroom + (512ull << 20) <= budget) return false;
    return tight;
}

uint64_t LargestGpuMemoryMB(const char** name)
{
    if (!g_largestGpuAsked) {
        g_largestGpuAsked = true;
        if (HMODULE dxgi = LoadLibraryW(L"dxgi.dll")) {
            auto create = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
            IDXGIFactory1* factory = nullptr;
            if (create && SUCCEEDED(create(IID_PPV_ARGS(&factory))) && factory) {
                IDXGIAdapter1* a = nullptr;
                for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
                    DXGI_ADAPTER_DESC1 desc{};
                    if (SUCCEEDED(a->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                        (desc.DedicatedVideoMemory >> 20) > g_largestGpuMB) {
                        g_largestGpuMB = desc.DedicatedVideoMemory >> 20;
                        WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, g_largestGpuName, sizeof g_largestGpuName,
                                            nullptr, nullptr);
                    }
                    a->Release();
                }
                factory->Release();
            }
        }
    }
    if (name) *name = g_largestGpuName;
    return g_largestGpuMB;
}

namespace {

// How far Windows can still raise the commit limit by growing the page files (bytes): per page file the room up to its
// maximum size (a system-managed one grows up to 3x RAM), at most the free space of its volume less 4 GB. When commit
// runs out, Windows grows the page file and the allocation goes through, so "commit available" under the current limit
// is not yet a shortage (2026-10-09: the limit went 63.9 -> 68 GB in each 4K run on the dev PC). 0 if unknown.
uint64_t PageFileGrowRoom()
{
    using QuerySystemInformationFn = LONG(WINAPI*)(ULONG cls, void* info, ULONG size, ULONG* returned);
    static const auto query = reinterpret_cast<QuerySystemInformationFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    if (!query) return 0;
    // SYSTEM_PAGEFILE_INFORMATION_EX (SystemPageFileInformationEx = 144, Windows 8.1+), sizes in pages
    struct PageFileInfo {
        ULONG next, totalSize, totalInUse, peakUsage;
        USHORT nameLength, nameMax;
        const wchar_t* name;
        ULONG minimumSize, maximumSize;
    };
    static_assert(sizeof(PageFileInfo) == 40, "SYSTEM_PAGEFILE_INFORMATION_EX layout");
    alignas(8) uint8_t buf[2048];
    ULONG got = 0;
    if (query(144, buf, sizeof buf, &got) < 0 || got < sizeof(PageFileInfo)) return 0;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uint64_t room = 0;
    for (ULONG at = 0; at + sizeof(PageFileInfo) <= got;) {
        const auto* e = reinterpret_cast<const PageFileInfo*>(buf + at);
        if (e->maximumSize > e->totalSize && e->name) {
            // "\??\C:\pagefile.sys": the volume is the letter before the first colon
            const size_t n = e->nameLength / 2;
            wchar_t root[4] = {0, L':', L'\\', 0};
            for (size_t i = 1; i < n && !root[0]; ++i)
                if (e->name[i] == L':') root[0] = e->name[i - 1];
            ULARGE_INTEGER freeBytes{};
            if (root[0] && GetDiskFreeSpaceExW(root, &freeBytes, nullptr, nullptr)) {
                const uint64_t grow = static_cast<uint64_t>(e->maximumSize - e->totalSize) * si.dwPageSize;
                const uint64_t disk = freeBytes.QuadPart > (4ull << 30) ? freeBytes.QuadPart - (4ull << 30) : 0;
                room += grow < disk ? grow : disk;
            }
        }
        if (!e->next) break;
        at += e->next;
    }
    return room;
}

Sample TakeSample()
{
    Sample s{};
    s.tick = GetTickCount64();
    MEMORYSTATUSEX ms{sizeof ms};
    if (GlobalMemoryStatusEx(&ms)) {
        s.ramFree = ms.ullAvailPhys;
        s.ramTotal = ms.ullTotalPhys;
        s.commitFree = ms.ullAvailPageFile;
        s.commitLimit = ms.ullTotalPageFile;
    }
    s.commitGrow = PageFileGrowRoom();
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm)) {
        s.priv = pm.PrivateUsage;
        s.ws = pm.WorkingSetSize;
    }
    if (g_adapter) {
        DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
        if (SUCCEEDED(g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local))) {
            s.vram = local.CurrentUsage;
            s.vramBudget = local.Budget;
        }
        if (SUCCEEDED(g_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared))) {
            s.shared = shared.CurrentUsage;
            s.sharedBudget = shared.Budget;
        }
    }
    return s;
}

// Extremes since the last [mem] line.
struct Interval {
    uint64_t ramFreeMin = UINT64_MAX, commitFreeMin = UINT64_MAX, privMax = 0, vramMax = 0, vramBudgetAtMax = 0;
    unsigned overBudgetSeconds = 0;
};
Interval g_interval;

// ---- MemoryRelief ----

// Two memory levels (an earlier design had one, which on the dev PC was on for every 4K run and brought back the stalls
// of LumenKeepArrayCapacity and UploadMemoryKeep on the Silver Road):
// - RAM: available RAM under MemoryReliefRamMB. Only UploadMemoryKeep gives back: its upload pools are resident (the GPU reads
//   them), while the capacity LumenKeepArrayCapacity keeps beyond the arrays' contents is never touched again, so Windows can page it
//   out like any idle memory.
// - commit: available commit, plus the room the page files can still grow by, under MemoryReliefCommitMB. Both give
//   back (both hold commit). With a system-managed page file and free disk space this does not happen: Windows grows
//   the page file instead. Under half the threshold (512 MB by default) commit relief starts at once, not after 3 s:
//   without a page file (commit limit = RAM) a streaming burst can use up 1 GB of commit within those seconds.
std::atomic<bool> g_reliefRam{false}, g_reliefCommit{false}, g_reliefVram{false}, g_reliefVramTranslate{false};
std::atomic<bool> g_sharedActive{false};  // SharedMemoryGpu in effect (the last UpdateMemory)
int g_sharedModeLogged = -1;              // the SharedMemoryGpu value of the last UpdateMemory (-1: none yet)

// SharedMemoryGpu in effect: the keeps act as the game (main.cpp also turns GpuSceneKeepCapacity, RtSceneBufferKeep,
// OsPageCache and RdgParallelTranslate=2 by relief.shared).
void ApplySharedGpu(bool shared, MemoryRelief* relief)
{
    relief->shared = shared;
    relief->lumen = relief->lumen || shared;
    relief->upload = relief->upload || shared;
}
int g_ramPressureSeconds = 0, g_ramClearSeconds = 0, g_commitPressureSeconds = 0, g_commitClearSeconds = 0;
unsigned g_ramEpisodes = 0, g_commitEpisodes = 0;

// Video-memory relief: stage 1 releases kept upload pools/pages using UploadMemoryKeep's existing ramp; stage 2 also pauses
// parallel translate. Each saved ~0.36-0.38 GB in the maintainers' tests; upload retention is cheaper to sacrifice.
// GPU scene capacity is deliberately left alone. After 15 consecutive over-budget samples, try stage 1 for 30 s,
// judging its last 10 s (at most 2 over). Escalate only on failure or 15 s of renewed pressure after a success.
// If stage 2 fails, restore configured fixes and back off 10/20/40 min. A successful stage stays until 60 s with
// 512 MB headroom per active stage, leaving room to restore both fixes. Unknown budgets cannot prove success:
// cancel VRAM relief and require fresh pressure samples. RAM/commit relief is independent and still takes priority.
// Step runs once per second. Counts are bounded even in multi-day sessions.
class VramRelief {
public:
    static constexpr int kEngageSeconds = 15;
    static constexpr int kProbeSeconds = 30;
    static constexpr int kProbeJudgeSeconds = 10;
    static constexpr int kProbeOverAllowed = 2;
    static constexpr int kClearSeconds = 60;
    static constexpr uint64_t kHeadroomMB = 512;
    static constexpr int kBackoffMinutes = 10;
    static constexpr int kBackoffMaxMinutes = 40;

    using Event = VramReliefEvent;

    // VramReliefPauseTranslate (hidden: off by default): whether a failed stage 1 escalates to pausing parallel
    // translate. Off, it backs off instead: no fix is switched off for video memory (CommandAllocatorTrim trims first, at once).
    void AllowTranslateStage(bool allow) { translateStage_ = allow; }

    Event Step(uint64_t vram, uint64_t budget, bool enabled)
    {
        if (!enabled || !budget) {
            const bool was = Active();
            state_ = State::Off;
            over_ = roomy_ = 0;
            return was ? (enabled ? Event::BudgetUnknown : Event::SwitchedOff) : Event::None;
        }
        const bool over = vram > budget;
        const bool roomy = vram <= budget && budget - vram >= (HeadroomMB() << 20);
        over_ = over ? (over_ < kEngageSeconds ? over_ + 1 : over_) : 0;
        roomy_ = roomy ? (roomy_ < kClearSeconds ? roomy_ + 1 : roomy_) : 0;
        if (backoffLeft_) --backoffLeft_;
        switch (state_) {
        case State::Off:
            if (over_ >= kEngageSeconds && !backoffLeft_) {
                StartProbe(State::UploadProbe);
                engagedVram_ = vram;
                ++episodes_;
                return Event::Engaged;
            }
            break;
        case State::UploadProbe:
        case State::TranslateProbe:
            ++probe_;
            if (probe_ > kProbeSeconds - kProbeJudgeSeconds && over) ++probeOver_;
            if (probe_ >= kProbeSeconds) {
                if (probeOver_ <= kProbeOverAllowed) {
                    state_ = Paused() ? State::TranslateHold : State::UploadHold;
                    backoffMinutes_ = 0;
                    if (!episodeHelped_) ++helped_;
                    episodeHelped_ = true;
                    return Event::Helped;
                }
                if (!Paused() && translateStage_) {
                    StartProbe(State::TranslateProbe);
                    return Event::Escalated;
                }
                GiveUp();
                return Event::NotHelping;
            }
            break;
        case State::UploadHold:
        case State::TranslateHold:
            if (roomy_ >= kClearSeconds) {
                state_ = State::Off;
                return Event::Cleared;
            }
            if (over_ >= kEngageSeconds) {
                if (!Paused() && translateStage_) {
                    StartProbe(State::TranslateProbe);
                    return Event::Escalated;
                }
                GiveUp();
                return Event::NoLongerHelping;
            }
            break;
        }
        return Event::None;
    }

    bool Active() const { return state_ != State::Off; }
    bool Paused() const { return state_ == State::TranslateProbe || state_ == State::TranslateHold; }
    uint64_t HeadroomMB() const { return Paused() ? 2 * kHeadroomMB : kHeadroomMB; }
    uint64_t EngagedVram() const { return engagedVram_; }
    int BackoffMinutes() const { return backoffMinutes_; }
    unsigned Episodes() const { return episodes_; }
    unsigned Helped() const { return helped_; }

private:
    enum class State { Off, UploadProbe, UploadHold, TranslateProbe, TranslateHold };

    void StartProbe(State state)
    {
        if (state == State::UploadProbe) episodeHelped_ = false;
        state_ = state;
        probe_ = probeOver_ = over_ = roomy_ = 0;
    }

    void GiveUp()
    {
        state_ = State::Off;
        backoffMinutes_ = backoffMinutes_ ? (backoffMinutes_ * 2 < kBackoffMaxMinutes ? backoffMinutes_ * 2 : kBackoffMaxMinutes)
                                          : kBackoffMinutes;
        backoffLeft_ = backoffMinutes_ * 60;
        over_ = 0;
    }

    State state_ = State::Off;
    int over_ = 0, roomy_ = 0, probe_ = 0, probeOver_ = 0, backoffLeft_ = 0, backoffMinutes_ = 0;
    uint64_t engagedVram_ = 0;
    unsigned episodes_ = 0, helped_ = 0;
    bool episodeHelped_ = false;
    bool translateStage_ = true;
};
VramRelief g_vramRelief;

void LogVramEvent(VramRelief::Event e, const VramRelief& r, uint64_t vram, uint64_t budget)
{
    switch (e) {
    case VramRelief::Event::Engaged:
        Log("[mem] video memory over budget for %d s (%.2f of %.2f GB): VRAM stage 1, upload retention suspended; "
            "parallel translate unchanged; trial %d s",
            VramRelief::kEngageSeconds, vram / kGB, budget / kGB, VramRelief::kProbeSeconds);
        break;
    case VramRelief::Event::Escalated:
        Log("[mem] upload relief insufficient (%.2f of %.2f GB): VRAM stage 2, parallel translate also paused; trial %d s",
            vram / kGB, budget / kGB, VramRelief::kProbeSeconds);
        break;
    case VramRelief::Event::Helped:
        Log("[mem] VRAM stage %d helped (%.2f -> %.2f GB, budget %.2f GB): hold until %.1f GB under budget for %d s",
            r.Paused() ? 2 : 1, r.EngagedVram() / kGB, vram / kGB, budget / kGB,
            r.HeadroomMB() / 1024.0, VramRelief::kClearSeconds);
        break;
    case VramRelief::Event::NotHelping:
        Log("[mem] VRAM relief insufficient (%.2f -> %.2f GB, budget %.2f GB): VRAM overrides cleared; "
            "next try in %d min at the earliest", r.EngagedVram() / kGB, vram / kGB, budget / kGB, r.BackoffMinutes());
        break;
    case VramRelief::Event::NoLongerHelping:
        Log("[mem] video memory over budget despite VRAM relief (%.2f of %.2f GB for %d s): VRAM overrides cleared; "
            "next try in %d min at the earliest", vram / kGB, budget / kGB, VramRelief::kEngageSeconds, r.BackoffMinutes());
        break;
    case VramRelief::Event::Cleared:
        Log("[mem] video memory has headroom for %d s (%.2f of %.2f GB): VRAM overrides cleared",
            VramRelief::kClearSeconds, vram / kGB, budget / kGB);
        break;
    case VramRelief::Event::BudgetUnknown:
        Log("[mem] video memory budget unavailable: VRAM overrides cleared");
        break;
    case VramRelief::Event::SwitchedOff:
    case VramRelief::Event::None:
        break;
    }
}

void UpdateRelief(const Sample& s, const Config& cfg)
{
    const uint64_t ramLimit = static_cast<uint64_t>(cfg.memoryReliefRamMB) << 20;
    const uint64_t commitLimit = static_cast<uint64_t>(cfg.memoryReliefCommitMB) << 20;
    const uint64_t commitRoom = s.commitFree + s.commitGrow;
    const bool ramShort = s.ramTotal && s.ramFree < ramLimit;
    const bool ramClear = s.ramFree >= 2 * ramLimit;
    const bool commitShort = s.ramTotal && commitRoom < commitLimit;
    const bool commitCritical = s.ramTotal && commitRoom < commitLimit / 2;
    const bool commitClear = commitRoom >= 2 * commitLimit;

    g_ramPressureSeconds = ramShort ? g_ramPressureSeconds + 1 : 0;
    g_ramClearSeconds = ramClear ? g_ramClearSeconds + 1 : 0;
    g_commitPressureSeconds = commitShort ? g_commitPressureSeconds + 1 : 0;
    g_commitClearSeconds = commitClear ? g_commitClearSeconds + 1 : 0;
    // OsPageCacheAsyncRelease: this sample alone (no 3-second rule), at twice the thresholds: its queue releases at once
    OsPageCacheMemoryLow(s.ramTotal && (s.ramFree < 2 * ramLimit || commitRoom < 2 * commitLimit));

    g_vramRelief.AllowTranslateStage(cfg.vramReliefPauseTranslate);
    // The video-memory stages are off by default (VramRelief=1 brings them back): in three real over-budget
    // runs (an ~8.2 GB budget) stage 1 never got the game under the budget (8.30 -> 8.64 / 8.75 GB) and its upload
    // hand-back added 25-73 ms clean-ups on the RHI thread; CommandAllocatorTrim gives back what the game does not need instead.
    const VramRelief::Event vramEvent = g_vramRelief.Step(s.vram, s.vramBudget, cfg.memoryRelief && cfg.vramRelief);
    // CommandAllocatorTrim's own step (its ini switch, not MemoryRelief's): while over the budget, command allocator pools keep only the
    // last few seconds' need.
    // "Tight": within AllocatorTrimHeadroomMB of the budget; it ends only 512 MB below that (no flip-flop at the line).
    // On a shared-memory GPU (SharedMemoryGpu) always tight: there the budget is a share of RAM that the CPU side also uses.
    const uint64_t headroom = static_cast<uint64_t>((std::max)(cfg.allocatorTrimHeadroomMB, 0)) << 20;
    static bool tight = false;  // unknown budget: as the game
    tight = AllocatorTrimTightStep(tight, s.vram, s.vramBudget, headroom, SharedNow(cfg.sharedMemoryGpu));
    SetAllocatorTrimPressure(s.vramBudget && s.vram > s.vramBudget, tight);
    if (!cfg.memoryRelief) {
        g_reliefVram = false;
        g_reliefVramTranslate = false;
        if (g_reliefRam.exchange(false) | g_reliefCommit.exchange(false) || vramEvent == VramRelief::Event::SwitchedOff)
            Log("[mem] memory relief switched off in the ini");
        return;
    }
    LogVramEvent(vramEvent, g_vramRelief, s.vram, s.vramBudget);
    g_reliefVram = g_vramRelief.Active();
    g_reliefVramTranslate = g_vramRelief.Paused();
    if (!g_reliefRam && g_ramPressureSeconds >= 3) {
        g_reliefRam = true;
        ++g_ramEpisodes;
        Log("[mem] Windows is short of RAM (%.2f GB available): UploadMemoryKeep gives its kept upload memory back until it recovers",
            s.ramFree / kGB);
    } else if (g_reliefRam && g_ramClearSeconds >= 60) {
        g_reliefRam = false;
        Log("[mem] RAM recovered (%.2f GB available for a minute): UploadMemoryKeep keeps upload memory again", s.ramFree / kGB);
    }
    if (!g_reliefCommit && (g_commitPressureSeconds >= 3 || commitCritical)) {
        g_reliefCommit = true;
        ++g_commitEpisodes;
        Log("[mem] Windows is short of commit (%.2f GB available, page files can grow %.2f GB more): LumenKeepArrayCapacity and UploadMemoryKeep give "
            "their kept memory back until it recovers", s.commitFree / kGB, s.commitGrow / kGB);
    } else if (g_reliefCommit && g_commitClearSeconds >= 60) {
        g_reliefCommit = false;
        Log("[mem] commit recovered (%.2f GB available + %.2f GB page file growth for a minute): LumenKeepArrayCapacity and UploadMemoryKeep back on",
            s.commitFree / kGB, s.commitGrow / kGB);
    }
}

// ---- the crash report ----

const char* RemovedReasonName(HRESULT hr)
{
    switch (static_cast<uint32_t>(hr)) {
    case 0: return "S_OK (not removed)";
    case 0x887A0005: return "DXGI_ERROR_DEVICE_REMOVED";
    case 0x887A0006: return "DXGI_ERROR_DEVICE_HUNG (the GPU stopped making progress: driver timeout)";
    case 0x887A0007: return "DXGI_ERROR_DEVICE_RESET";
    case 0x887A0020: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
    case 0x887A0001: return "DXGI_ERROR_INVALID_CALL";
    case 0x8007000E: return "E_OUTOFMEMORY";
    default: return "other";
    }
}

const char* DeviceStateName(D3D12_DRED_DEVICE_STATE s)
{
    switch (s) {
    case D3D12_DRED_DEVICE_STATE_HUNG: return "hung";
    case D3D12_DRED_DEVICE_STATE_FAULT: return "fault";
    case D3D12_DRED_DEVICE_STATE_PAGEFAULT: return "page fault";
    default: return "unknown";
    }
}

// w as UTF-8, cut when it is too long: Windows then fills out without an end mark and returns 0
void Utf8Cut(const wchar_t* w, char* out, int size)
{
    memset(out, 0, static_cast<size_t>(size));
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, nullptr, nullptr)) out[size - 1] = 0;
}
void Narrow(const wchar_t* w, const char* a, char* out, int size)
{
    out[0] = 0;
    if (w && *w) Utf8Cut(w, out, size);
    else if (a && *a) strncpy_s(out, size, a, _TRUNCATE);
    else strcpy_s(out, size, "?");
}

const wchar_t* ContextAt(const D3D12_AUTO_BREADCRUMB_NODE1* n, UINT index)
{
    for (UINT i = 0; i < n->BreadcrumbContextsCount; ++i)
        if (n->pBreadcrumbContexts[i].BreadcrumbIndex == index) return n->pBreadcrumbContexts[i].pContextString;
    return nullptr;
}

void Append(char* buf, size_t size, size_t& len, const char* text)
{
    while (*text && len + 1 < size) buf[len++] = *text++;
    buf[len] = 0;
}

const char* OpName(D3D12_AUTO_BREADCRUMB_OP op)
{
    switch (op) {
    case D3D12_AUTO_BREADCRUMB_OP_SETMARKER: return "marker";
    case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT: return "begin";
    case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT: return "end";
    case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED: return "draw";
    case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED: return "draw indexed";
    case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT: return "execute indirect";
    case D3D12_AUTO_BREADCRUMB_OP_DISPATCH: return "dispatch";
    case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION: return "copy buffer";
    case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION: return "copy texture";
    case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE: return "copy resource";
    case D3D12_AUTO_BREADCRUMB_OP_COPYTILES: return "copy tiles";
    case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER: return "barrier";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW: return "clear RT";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW: return "clear UAV";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW: return "clear depth";
    case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE: return "build RT structure";
    case D3D12_AUTO_BREADCRUMB_OP_COPYRAYTRACINGACCELERATIONSTRUCTURE: return "copy RT structure";
    case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS: return "dispatch rays";
    case D3D12_AUTO_BREADCRUMB_OP_DISPATCHMESH: return "dispatch mesh";
    case D3D12_AUTO_BREADCRUMB_OP_WRITEBUFFERIMMEDIATE: return "write immediate";
    default: return static_cast<int>(op) == kAutoBreadcrumbOpBeginCommandList ? "list start" : "op";
    }
}

// A command list's breadcrumb contexts (the marker names) in index order: a cursor over the array, which the runtime keeps
// sorted by index; ContextAt for anything out of order.
struct Contexts {
    const D3D12_AUTO_BREADCRUMB_NODE1* n;
    UINT at = 0;
    const wchar_t* Get(UINT index)
    {
        if (!n->pBreadcrumbContexts || !n->BreadcrumbContextsCount) return nullptr;
        while (at < n->BreadcrumbContextsCount && n->pBreadcrumbContexts[at].BreadcrumbIndex < index) ++at;
        if (at < n->BreadcrumbContextsCount && n->pBreadcrumbContexts[at].BreadcrumbIndex == index)
            return n->pBreadcrumbContexts[at].pContextString;
        return ContextAt(n, index);
    }
};

// "begin Lumen, begin LumenScreenProbeGather, dispatch, end" for up to `count` operations in [from, to) (names of markers).
void DescribeOps(const D3D12_AUTO_BREADCRUMB_NODE1* n, UINT from, UINT to, int count, char* out, size_t size)
{
    size_t len = 0;
    out[0] = 0;
    Contexts ctx{n};
    char part[128];
    int shown = 0;
    for (UINT i = from; i < to && i < n->BreadcrumbCount && shown < count; ++i) {
        const D3D12_AUTO_BREADCRUMB_OP op = n->pCommandHistory[i];
        if (op == static_cast<D3D12_AUTO_BREADCRUMB_OP>(kAutoBreadcrumbOpBeginCommandList)) continue;
        if (shown++) Append(out, size, len, ", ");
        Append(out, size, len, OpName(op));
        if (op == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT || op == D3D12_AUTO_BREADCRUMB_OP_SETMARKER) {
            Narrow(ctx.Get(i), nullptr, part, sizeof part);
            Append(out, size, len, " ");
            Append(out, size, len, part);
        }
    }
    if (!shown) Append(out, size, len, "(none)");
}

// The markers still open before operation `last`, outermost first: "Frame > Scene > Lumen".
void OpenMarkers(const D3D12_AUTO_BREADCRUMB_NODE1* n, UINT last, char* out, size_t size)
{
    const wchar_t* stack[24] = {};
    int depth = 0;
    Contexts ctx{n};
    for (UINT i = 0; i < last && i < n->BreadcrumbCount; ++i) {
        const D3D12_AUTO_BREADCRUMB_OP op = n->pCommandHistory[i];
        if (op == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT) {
            const wchar_t* c = ctx.Get(i);
            if (depth < 24) stack[depth] = c;
            ++depth;
        } else if (op == D3D12_AUTO_BREADCRUMB_OP_ENDEVENT && depth > 0) --depth;
    }
    size_t len = 0;
    out[0] = 0;
    char part[128];
    for (int d = 0; d < depth && d < 24; ++d) {
        Narrow(stack[d], nullptr, part, sizeof part);
        if (d) Append(out, size, len, " > ");
        Append(out, size, len, part);
    }
    if (!len) Append(out, size, len, "(none)");
}

// The last `count` named markers before `end` and what follows them (for a finished list: how it ended).
void LastMarkers(const D3D12_AUTO_BREADCRUMB_NODE1* n, UINT end, int count, char* out, size_t size)
{
    UINT from = end;
    int found = 0;
    while (from > 0 && found < count) {
        --from;
        const D3D12_AUTO_BREADCRUMB_OP op = n->pCommandHistory[from];
        if (op == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT || op == D3D12_AUTO_BREADCRUMB_OP_SETMARKER) ++found;
    }
    DescribeOps(n, from, end, 12, out, size);
}

// Per queue (3D, compute, copy): how many lists the GPU finished, stopped in and never started; for each list it stopped
// in, the open markers (the pass it was in) and the next operations; where a finished list meets a never-started one on
// the same queue (the GPU stopped between lists), how the one ended and how the other begins.
// The facts CrashReport's summary prints (filled while DRED is read; the last report's)
GpuCrashFacts g_facts;
uint64_t g_testFaultVa = 0;  // self-test only: a page-fault VA when DRED has none
// The 0x8000 handler's report as written to the log (for the crash file): "  line\n" each, the "[gpucrash] " prefix dropped
constexpr size_t kGpuText = 48u << 10;
char g_gpuText[kGpuText];
size_t g_gpuTextLen = 0;
std::atomic<int> g_gpuTextState{0};
std::atomic<DWORD> g_gpuTextTid{0};
void TeeLine(const char* line)
{
    if (strncmp(line, "[gpucrash] ", 11) == 0) line += 11;
    if (g_gpuTextLen >= kGpuText - 4) return;
    const int n = snprintf(g_gpuText + g_gpuTextLen, kGpuText - g_gpuTextLen, "  %s\n", line);
    if (n > 0) g_gpuTextLen += static_cast<size_t>(n) < kGpuText - g_gpuTextLen ? static_cast<size_t>(n) : kGpuText - g_gpuTextLen - 1;
}

void LogBreadcrumbs(const D3D12_AUTO_BREADCRUMB_NODE1* head)
{
    struct Queue {
        const void* key;
        char name[80];
        unsigned lists, done, part, notStarted, detailed, boundaries;
        int lastState;  // -1 none yet, 0 finished, 1 part-way, 2 not started
        const D3D12_AUTO_BREADCRUMB_NODE1* lastNode;
        unsigned lastIndex;
    };
    Queue queues[8] = {};
    int nq = 0;
    unsigned done = 0, notStarted = 0, inFlight = 0, shown = 0, index = 0, total = 0;
    for (const auto* n = head; n && total < 100000; n = n->pNext) ++total;
    char open[600], next[600], list[96];
    for (const auto* n = head; n && index < 100000; n = n->pNext, ++index) {
        const UINT count = n->BreadcrumbCount;
        const UINT last = n->pLastBreadcrumbValue ? *n->pLastBreadcrumbValue : 0;
        const int state = last >= count ? 0 : last == 0 ? 2 : 1;
        int qi = 0;
        while (qi < nq && queues[qi].key != n->pCommandQueue) ++qi;
        if (qi == nq) {
            if (nq == 8) qi = 7;  // more queues than expected: the rest counted with the last one
            else {
                Queue& q = queues[nq++];
                q.key = n->pCommandQueue;
                Narrow(n->pCommandQueueDebugNameW, n->pCommandQueueDebugNameA, q.name, sizeof q.name);
                q.lastState = -1;
            }
        }
        Queue& q = queues[qi];
        ++q.lists;
        if (state == 0) ++done, ++q.done;
        else if (state == 2) ++notStarted, ++q.notStarted;
        else {
            ++inFlight, ++q.part;
            if (shown < 12 && q.detailed < 4 && n->pCommandHistory) {
                ++shown, ++q.detailed;
                Narrow(n->pCommandListDebugNameW, n->pCommandListDebugNameA, list, sizeof list);
                OpenMarkers(n, last, open, sizeof open);
                DescribeOps(n, last, count, 6, next, sizeof next);
                Log("[gpucrash]   %s, list %u of %u (%s): %u of %u operations done; open: %s; next: %s", q.name, index + 1, total, list,
                    last, count, open, next);
                if (g_facts.passKind != 1) {
                    g_facts.passKind = 1;
                    snprintf(g_facts.passQueue, sizeof g_facts.passQueue, "%s list %u of %u (%s)", q.name, index + 1, total, list);
                    snprintf(g_facts.passDone, sizeof g_facts.passDone, "%u of %u operations done, inside: %s", last, count, open);
                    snprintf(g_facts.passNext, sizeof g_facts.passNext, "%s", next);
                }
            }
        }
        // a finished list next to a never-started one on the same queue: the GPU stopped between the two
        if (q.lastState >= 0 && q.boundaries < 2 && n->pCommandHistory && q.lastNode->pCommandHistory &&
            ((q.lastState == 0 && state == 2) || (q.lastState == 2 && state == 0))) {
            ++q.boundaries;
            const auto* fin = state == 0 ? n : q.lastNode;
            const auto* nst = state == 0 ? q.lastNode : n;
            const unsigned finIndex = state == 0 ? index : q.lastIndex, nstIndex = state == 0 ? q.lastIndex : index;
            LastMarkers(fin, fin->BreadcrumbCount, 3, open, sizeof open);
            DescribeOps(nst, 0, nst->BreadcrumbCount, 5, next, sizeof next);
            Log("[gpucrash]   %s: list %u of %u finished (its end: %s), list %u never started (its start: %s)", q.name, finIndex + 1,
                total, open, nstIndex + 1, next);
            if (!g_facts.passKind) {
                g_facts.passKind = 2;
                snprintf(g_facts.passQueue, sizeof g_facts.passQueue, "%s", q.name);
                snprintf(g_facts.passDone, sizeof g_facts.passDone, "list %u (its end: %s)", finIndex + 1, open);
                snprintf(g_facts.passNext, sizeof g_facts.passNext, "list %u (its start: %s)", nstIndex + 1, next);
            }
        }
        q.lastState = state;
        q.lastNode = n;
        q.lastIndex = index;
    }
    for (int i = 0; i < nq; ++i)
        Log("[gpucrash] DRED %s: %u command lists, %u finished, %u stopped part-way, %u never started", queues[i].name, queues[i].lists,
            queues[i].done, queues[i].part, queues[i].notStarted);
    Log("[gpucrash] DRED command lists: %u stopped part-way (%u shown above), %u not started, %u finished", inFlight, shown,
        notStarted, done);
    g_facts.lists = total;
    g_facts.partWay = inFlight;
    g_facts.notStarted = notStarted;
}

const char* AllocationTypeName(D3D12_DRED_ALLOCATION_TYPE t)
{
    switch (t) {
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_QUEUE: return "command queue";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_ALLOCATOR: return "command allocator";
    case D3D12_DRED_ALLOCATION_TYPE_PIPELINE_STATE: return "pipeline state";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_LIST: return "command list";
    case D3D12_DRED_ALLOCATION_TYPE_FENCE: return "fence";
    case D3D12_DRED_ALLOCATION_TYPE_DESCRIPTOR_HEAP: return "descriptor heap";
    case D3D12_DRED_ALLOCATION_TYPE_HEAP: return "heap";
    case D3D12_DRED_ALLOCATION_TYPE_QUERY_HEAP: return "query heap";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_SIGNATURE: return "command signature";
    case D3D12_DRED_ALLOCATION_TYPE_PIPELINE_LIBRARY: return "pipeline library";
    case D3D12_DRED_ALLOCATION_TYPE_RESOURCE: return "resource";
    case D3D12_DRED_ALLOCATION_TYPE_PASS: return "render pass";
    case D3D12_DRED_ALLOCATION_TYPE_STATE_OBJECT: return "state object (ray tracing)";
    default: return "other";
    }
}

// A resource's description for the page-fault lines (the resource may already be gone: guarded).
void DescribeResource(IUnknown* object, uint64_t va, char* out, size_t size)
{
    out[0] = 0;
    __try {
        ID3D12Resource* r = nullptr;
        if (FAILED(object->QueryInterface(IID_PPV_ARGS(&r))) || !r) return;
        const D3D12_RESOURCE_DESC d = r->GetDesc();
        if (d.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER) {
            const uint64_t base = r->GetGPUVirtualAddress();
            sprintf_s(out, size, ": buffer %.2f MB, flags 0x%X, fault %s 0x%llX", d.Width / 1048576.0, static_cast<unsigned>(d.Flags),
                      va >= base ? "at offset" : "before it by", static_cast<unsigned long long>(va >= base ? va - base : base - va));
        } else {
            sprintf_s(out, size, ": texture (dimension %d) %llux%u x%u, %u mips, DXGI format %d, flags 0x%X", static_cast<int>(d.Dimension),
                      static_cast<unsigned long long>(d.Width), d.Height, static_cast<unsigned>(d.DepthOrArraySize),
                      static_cast<unsigned>(d.MipLevels), static_cast<int>(d.Format), static_cast<unsigned>(d.Flags));
        }
        r->Release();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, size, ": (object gone)");
    }
}

void LogAllocations(const char* what, const D3D12_DRED_ALLOCATION_NODE1* n, uint64_t va)
{
    char name[160], desc[200];
    int i = 0;
    for (; n && i < 8; n = n->pNext, ++i) {
        Narrow(n->ObjectNameW, n->ObjectNameA, name, sizeof name);
        desc[0] = 0;
        if (n->AllocationType == D3D12_DRED_ALLOCATION_TYPE_RESOURCE && n->pObject) DescribeResource(const_cast<IUnknown*>(n->pObject), va, desc, sizeof desc);
        Log("[gpucrash]   %s: %s, %s (type %d)%s", what, name, AllocationTypeName(n->AllocationType), static_cast<int>(n->AllocationType),
            desc);
    }
    if (!i) Log("[gpucrash]   %s: none", what);
}

// the first name of a DRED allocation list ("none")
void FirstAllocation(const D3D12_DRED_ALLOCATION_NODE1* n, char* out, size_t size)
{
    if (!n) {
        strcpy_s(out, size, "none");
        return;
    }
    char name[100];
    Narrow(n->ObjectNameW, n->ObjectNameA, name, sizeof name);
    unsigned more = 0;
    for (const auto* m = n->pNext; m && more < 1000; m = m->pNext) ++more;
    snprintf(out, size, "%s (%s)%s", name[0] ? name : "(no name)", AllocationTypeName(n->AllocationType), more ? " and more" : "");
}

void LogDred(ID3D12Device* device)
{
    const HRESULT reason = device->GetDeviceRemovedReason();
    Log("[gpucrash] device removed reason 0x%08X %s", static_cast<uint32_t>(reason), RemovedReasonName(reason));
    g_facts = GpuCrashFacts{};
    g_facts.valid = true;
    g_facts.reason = static_cast<uint32_t>(reason);
    snprintf(g_facts.reasonName, sizeof g_facts.reasonName, "%s", RemovedReasonName(reason));
    ID3D12DeviceRemovedExtendedData2* dred2 = nullptr;
    ID3D12DeviceRemovedExtendedData1* dred1 = nullptr;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dred2))) && dred2) {
        Log("[gpucrash] DRED device state: %s", DeviceStateName(dred2->GetDeviceState()));
        snprintf(g_facts.state, sizeof g_facts.state, "%s", DeviceStateName(dred2->GetDeviceState()));
        dred1 = dred2;
    } else if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dred1))) || !dred1) {
        Log("[gpucrash] no DRED interface (DRED off?)");
        return;
    }
    uint64_t faultVa = 0;  // GpuMemoryRecord: the recorded allocations around it
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 crumbs{};
    const HRESULT hrCrumbs = dred1->GetAutoBreadcrumbsOutput1(&crumbs);
    if (SUCCEEDED(hrCrumbs)) LogBreadcrumbs(crumbs.pHeadAutoBreadcrumbNode);
    else Log("[gpucrash] DRED breadcrumbs not available (0x%08X: DRED off for this device?)", static_cast<uint32_t>(hrCrumbs));
    if (dred2) {
        D3D12_DRED_PAGE_FAULT_OUTPUT2 pf{};
        if (SUCCEEDED(dred2->GetPageFaultAllocationOutput2(&pf)) && pf.PageFaultVA) {
            Log("[gpucrash] GPU page fault at VA 0x%llX (flags 0x%X)", static_cast<unsigned long long>(pf.PageFaultVA),
                static_cast<unsigned>(pf.PageFaultFlags));
            LogAllocations("allocation there", pf.pHeadExistingAllocationNode, pf.PageFaultVA);
            LogAllocations("recently freed there", pf.pHeadRecentFreedAllocationNode, pf.PageFaultVA);
            faultVa = pf.PageFaultVA;
            FirstAllocation(pf.pHeadExistingAllocationNode, g_facts.dredThere, sizeof g_facts.dredThere);
            FirstAllocation(pf.pHeadRecentFreedAllocationNode, g_facts.dredFreed, sizeof g_facts.dredFreed);
        } else Log("[gpucrash] no GPU page fault recorded");
    } else {
        D3D12_DRED_PAGE_FAULT_OUTPUT1 pf{};
        if (SUCCEEDED(dred1->GetPageFaultAllocationOutput1(&pf)) && pf.PageFaultVA) {
            Log("[gpucrash] GPU page fault at VA 0x%llX", static_cast<unsigned long long>(pf.PageFaultVA));
            LogAllocations("allocation there", pf.pHeadExistingAllocationNode, pf.PageFaultVA);
            LogAllocations("recently freed there", pf.pHeadRecentFreedAllocationNode, pf.PageFaultVA);
            faultVa = pf.PageFaultVA;
            FirstAllocation(pf.pHeadExistingAllocationNode, g_facts.dredThere, sizeof g_facts.dredThere);
            FirstAllocation(pf.pHeadRecentFreedAllocationNode, g_facts.dredFreed, sizeof g_facts.dredFreed);
        } else Log("[gpucrash] no GPU page fault recorded");
    }
    dred1->Release();
    if (!faultVa && g_testFaultVa) {
        faultVa = g_testFaultVa;
        Log("[gpucrash] self-test: page fault at VA 0x%llX injected (WARP's removed device has none)", static_cast<unsigned long long>(faultVa));
        strcpy_s(g_facts.dredThere, "none (self-test)");
        strcpy_s(g_facts.dredFreed, "none (self-test)");
    }
    g_facts.va = faultVa;
    g_facts.pageFault = faultVa != 0;
    GpuMemoryRecordReport(faultVa);
    if (faultVa) GpuMemoryRecordOwner(faultVa, g_facts.owner, sizeof g_facts.owner);
}

bool LogDredGuarded(ID3D12Device* device)
{
    __try {
        LogDred(device);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void LogSample(const char* prefix, const Sample& s, ULONGLONG now)
{
    Log("%s %+5.1f s: RAM free %.2f GB, commit free %.2f of %.1f GB, game private %.2f GB, working set %.2f GB, VRAM %.2f of %.2f GB, shared %.2f GB",
        prefix, (static_cast<double>(s.tick) - static_cast<double>(now)) / 1000.0, s.ramFree / kGB, s.commitFree / kGB,
        s.commitLimit / kGB, s.priv / kGB, s.ws / kGB, s.vram / kGB, s.vramBudget / kGB, s.shared / kGB);
}

// ---- what the crash report adds around DRED (worker hangcapture, 2026-11-03) ----

// The ini's [Fixes] and [General] keys as "Key=value" (lab keys included), refreshed by the monitor thread every 10 s so the
// crash report prints what was in effect without reading a file.
wchar_t g_iniPathCopy[MAX_PATH] = L"";
char g_keys[2][12288];
std::atomic<unsigned> g_keysSeq{0};
ULONGLONG g_keysAt = 0;

void SnapshotKeys()
{
    if (!g_iniPathCopy[0]) return;
    const ULONGLONG now = GetTickCount64();
    if (g_keysAt && now - g_keysAt < 10000) return;
    g_keysAt = now;
    static wchar_t section[16384];
    char* out = g_keys[(g_keysSeq.load() + 1) & 1];
    size_t len = 0;
    out[0] = 0;
    const wchar_t* names[] = {L"Fixes", L"General"};
    for (const wchar_t* name : names) {
        const DWORD n = GetPrivateProfileSectionW(name, section, static_cast<DWORD>(sizeof section / sizeof section[0]), g_iniPathCopy);
        char head[16];
        WideCharToMultiByte(CP_UTF8, 0, name, -1, head, sizeof head, nullptr, nullptr);
        Append(out, sizeof g_keys[0], len, len ? " | [" : "[");
        Append(out, sizeof g_keys[0], len, head);
        Append(out, sizeof g_keys[0], len, "]");
        for (const wchar_t* e = section; e < section + n && *e; e += wcslen(e) + 1) {
            if (*e == L';' || *e == L'#') continue;
            char kv[160];
            Utf8Cut(e, kv, sizeof kv);
            Append(out, sizeof g_keys[0], len, " ");
            Append(out, sizeof g_keys[0], len, kv);
        }
    }
    static char custom[4096];  // the player's OblivionPerfFixCustom.ini overrides, which win over the keys above
    if (CustomIniKeysText(custom, sizeof custom)) {
        Append(out, sizeof g_keys[0], len, " | [OblivionPerfFixCustom.ini wins] ");
        Append(out, sizeof g_keys[0], len, custom);
    }
    g_keysSeq.fetch_add(1);
}

double ProcessUpSeconds()
{
    FILETIME created, exited, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return -1;
    GetSystemTimeAsFileTime(&now);
    const uint64_t c = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    const uint64_t t = (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return t > c ? (t - c) / 1e7 : 0;
}

void LogCrashContext(ULONGLONG now)
{
    double x = 0, y = 0, z = 0;
    char pos[96] = "not known";
    if (NpcPacingLastPlayerPos(&x, &y, &z)) sprintf_s(pos, "UE (%.0f, %.0f, %.0f)", x, y, z);
    const int markers = GpuPassMarkersMode();
    Log("[gpucrash] context: game process up %.0f s, player at %s, GpuPassMarkers %s", ProcessUpSeconds(), pos,
        markers < 0   ? "not installed (no pass names in DRED)"
        : markers == 0 ? "0 (off: no pass names in DRED)"
        : markers == 1 ? "1 (pass names in DRED)"
        : markers == 2 ? "2 (AMD markers only: no pass names in DRED)"
                       : "3 (pass names in DRED and AMD markers)");
    static_cast<void>(now);  // used only by the block below, which not every build compiles
}

// The last minute, one line per second (oldest first), then the extremes.
void LogHistory(ULONGLONG now)
{
    const unsigned next = g_ringNext.load();
    unsigned n = 0;
    while (n < kRing && n < next && now - g_ring[(next - 1 - n) % kRing].tick <= 61000) ++n;
    uint64_t ramMin = UINT64_MAX, commitMin = UINT64_MAX, vramMax = 0, budgetAtMax = 0, budgetMin = UINT64_MAX, budgetMax = 0;
    unsigned over = 0, worstUs = 0;
    bool framesKnown = false;
    for (unsigned k = n; k-- > 0;) {
        const Sample& s = g_ring[(next - 1 - k) % kRing];
        char frames[96] = "";
        if (s.framesKnown) sprintf_s(frames, ", frames %u (longest %.1f ms), GPU %.1f ms", s.frames, s.worstFrameUs / 1000.0, s.gpuFrameUs / 1000.0);
        Log("[gpucrash] mem %+5.1f s: VRAM %.2f of %.2f GB (%.0f%%), shared %.2f of %.2f GB, RAM free %.2f GB, commit free %.2f GB "
            "(+%.1f page file growth), game private %.2f GB%s",
            (static_cast<double>(s.tick) - static_cast<double>(now)) / 1000.0, s.vram / kGB, s.vramBudget / kGB,
            s.vramBudget ? 100.0 * static_cast<double>(s.vram) / static_cast<double>(s.vramBudget) : 0.0, s.shared / kGB,
            s.sharedBudget / kGB, s.ramFree / kGB, s.commitFree / kGB, s.commitGrow / kGB, s.priv / kGB, frames);
        ramMin = s.ramFree < ramMin ? s.ramFree : ramMin;
        commitMin = s.commitFree < commitMin ? s.commitFree : commitMin;
        if (s.vram > vramMax) vramMax = s.vram, budgetAtMax = s.vramBudget;
        if (s.vramBudget && s.vramBudget < budgetMin) budgetMin = s.vramBudget;
        if (s.vramBudget > budgetMax) budgetMax = s.vramBudget;
        if (s.vramBudget && s.vram > s.vramBudget) ++over;
        if (s.framesKnown && s.worstFrameUs > worstUs) worstUs = s.worstFrameUs;
        framesKnown = framesKnown || s.framesKnown;
    }
    char longest[48] = "longest frame not known";
    if (framesKnown) sprintf_s(longest, "longest frame %.1f ms", worstUs / 1000.0);
    if (n)
        Log("[gpucrash] last %u s: RAM free min %.2f GB, commit free min %.2f GB, VRAM max %.2f of %.2f GB, budget %.2f-%.2f GB, %u s over "
            "budget, %s",
            n, ramMin / kGB, commitMin / kGB, vramMax / kGB, budgetAtMax / kGB, budgetMin == UINT64_MAX ? 0.0 : budgetMin / kGB,
            budgetMax / kGB, over, longest);
}

void LogKeys()
{
    const unsigned seq = g_keysSeq.load();
    if (!seq) return;
    const char* k = g_keys[seq & 1];
    const size_t total = strlen(k);
    char chunk[904];
    for (size_t at = 0, part = 1; at < total && part <= 16; ++part) {
        size_t n = total - at < 900 ? total - at : 900;
        if (at + n < total) {  // cut at a space
            size_t cut = n;
            while (cut > 600 && k[at + cut] != ' ') --cut;
            if (cut > 600) n = cut;
        }
        memcpy(chunk, k + at, n);
        chunk[n] = 0;
        Log("[gpucrash] ini %zu: %s", part, chunk);
        at += n;
    }
}

std::atomic<bool> g_reported{false};
bool g_reportEnabled = false;

void WriteGpuCrashReport(const CONTEXT* ctx)
{
    const GpuMemoryKind kind = GameGpuMemoryKind();
    Log("[gpucrash] the game reports a GPU crash (thread %lu); OblivionPerfFix %s state: parallel translate %s, memory relief %s/%s/%s, "
        "GPU memory %s%s",
        GetCurrentThreadId(), OPF_VERSION, RdgParallelTranslateActive() ? "on" : "off", g_reliefRam ? "RAM" : "-",
        g_reliefCommit ? "commit" : "-", g_reliefVram ? "VRAM" : "-",
        kind == GpuMemoryKind::Shared ? "shared (UMA)" : kind == GpuMemoryKind::Dedicated ? "dedicated" : "not known",
        g_sharedActive ? ", keeps as the game (SharedMemoryGpu)" : "");
    // The device: UE's TerminateOnGPUCrash got it as its argument, so it is in a register or on this stack.
    ULONG_PTR stackLo = 0, stackHi = 0;
    GetCurrentThreadStackLimits(&stackLo, &stackHi);
    auto* from = reinterpret_cast<const uintptr_t*>(ctx && ctx->Rsp > stackLo && ctx->Rsp < stackHi ? ctx->Rsp : stackLo);
    auto* to = reinterpret_cast<const uintptr_t*>(stackHi);
    if (to - from > 64 * 1024) to = from + 64 * 1024;  // 512 KB of stack at most
    int candidates = 0;
    if (ID3D12Device* device = FindDevice(ctx, from, to, &candidates)) {
        if (!LogDredGuarded(device)) Log("[gpucrash] reading DRED faulted");
        device->Release();
    } else Log("[gpucrash] the game's D3D12 device was not found on this thread (%d D3D12 objects seen): no DRED data", candidates);
    const ULONGLONG now = GetTickCount64();
    LogSample("[gpucrash] memory now", TakeSample(), now);
    LogCrashContext(now);
    LogHistory(now);
    LogKeys();
    Log("[gpucrash] end of the report");
}

LONG CALLBACK GpuCrashHandler(EXCEPTION_POINTERS* info)
{
    if (info->ExceptionRecord->ExceptionCode != kUeGpuCrashException || g_reported.exchange(true))
        return EXCEPTION_CONTINUE_SEARCH;
    LogCrashMode();  // the log's queued lines first; the report's lines are then written as they come
    // the same lines also go to a buffer: CrashReport's record (OblivionPerfFix-crash.txt) prints them (pubdiagD)
    g_gpuTextLen = 0;
    g_gpuTextTid.store(GetCurrentThreadId());
    g_gpuTextState.store(1, std::memory_order_release);
    LogSetTee(&TeeLine);
    WriteGpuCrashReport(info->ContextRecord);
    LogSetTee(nullptr);
    g_gpuTextState.store(2, std::memory_order_release);
    CrashEvent(kEvGpu, 2, g_facts.reason, g_facts.va);
    return EXCEPTION_CONTINUE_SEARCH;
}


}  // namespace

bool InstallGpuCrashReport()
{
    if (g_reportEnabled) return true;
    if (!AddVectoredExceptionHandler(1, &GpuCrashHandler)) {
        Log("[gpucrash] no exception handler: GPU crash report unavailable");
        return false;
    }
    g_reportEnabled = true;
    Log("[gpucrash] a GPU crash (driver timeout, device removed) will be written to this log with DRED and memory data");
    return true;
}

void UpdateMemory(const Config& cfg, MemoryRelief* relief)
{
    OpenAdapter();
    GameDeviceTick();
    DetectGpuMemoryKind(cfg.sharedMemoryGpu);
    Sample s = TakeSample();
    {
        uint32_t frames = 0, maxUs = 0;
        // HitchLedger installed (its GGPUFrameTime search ran at start-up), else NpcCreationPacing's frame hook through
        // CrashReport's frame clock (without either, the report says "longest frame not known"; it printed 0.0 ms before)
        if (LedgerFrameStats(&frames, &maxUs) || CrashReportFrameStats(&frames, &maxUs)) {
            s.framesKnown = true;
            s.frames = frames;
            s.worstFrameUs = maxUs;
            static LARGE_INTEGER qpf{};
            if (!qpf.QuadPart) QueryPerformanceFrequency(&qpf);
            if (const volatile uint32_t* gpu = FindGpuFrameTime())
                s.gpuFrameUs = static_cast<uint32_t>(static_cast<uint64_t>(*gpu) * 1000000ull / static_cast<uint64_t>(qpf.QuadPart));
        }
    }
    g_lastVram.store(s.vram, std::memory_order_relaxed);
    g_lastVramBudget.store(s.vramBudget, std::memory_order_relaxed);
    if (s.ramTotal) {  // GlobalMemoryStatusEx answered
        g_lastCommitRoom.store(s.commitFree + s.commitGrow, std::memory_order_relaxed);
        g_lastCommitFree.store(s.commitFree, std::memory_order_relaxed);
        g_commitKnown.store(true, std::memory_order_release);
    }
    g_ring[g_ringNext.load() % kRing] = s;
    g_ringNext.fetch_add(1);
    Interval& in = g_interval;
    if (s.ramFree < in.ramFreeMin) in.ramFreeMin = s.ramFree;
    if (s.commitFree < in.commitFreeMin) in.commitFreeMin = s.commitFree;
    if (s.priv > in.privMax) in.privMax = s.priv;
    if (s.vram > in.vramMax) in.vramMax = s.vram, in.vramBudgetAtMax = s.vramBudget;
    if (s.vramBudget && s.vram > s.vramBudget) ++in.overBudgetSeconds;
    UpdateRelief(s, cfg);
    const bool shared = SharedNow(cfg.sharedMemoryGpu);
    if (g_sharedActive.exchange(shared) != shared || (g_sharedModeLogged != -1 && cfg.sharedMemoryGpu != g_sharedModeLogged)) {
        char reasons[200];
        SharedGpuReasons(cfg.sharedMemoryGpu, GameGpuMemoryKind(), SharedGpuHostFacts(), reasons, sizeof reasons);
        Log(shared ? "[mem] %s: UploadMemoryKeep, LumenKeepArrayCapacity, GpuSceneKeepCapacity, RtSceneBufferKeep and OsPageCache act "
                     "as the game, RdgParallelTranslate=2 stays off, CommandAllocatorTrim hands spare copy memory back after loads "
                     "(SharedMemoryGpu=0: as on a GPU with its own memory)"
                   : "[mem] %s: the memory-keeping fixes as configured",
            reasons);
    }
    g_sharedModeLogged = cfg.sharedMemoryGpu;
    if (cfg.gpuCrashReport) SnapshotKeys();
    relief->lumen = g_reliefCommit;
    relief->upload = g_reliefRam || g_reliefCommit || g_reliefVram;
    relief->translate = g_reliefVramTranslate;
    relief->osCache = g_reliefRam || g_reliefCommit;
    ApplySharedGpu(shared, relief);
}

void LogMemoryStats()
{
    const unsigned n = g_ringNext.load();
    if (!n) return;
    const Sample& s = g_ring[(n - 1) % kRing];
    Interval& in = g_interval;
    char vram[160] = "VRAM not known yet";
    if (s.vramBudget)
        sprintf_s(vram, "VRAM %.2f GB (max %.2f) of budget %.2f GB, %u s over budget, shared %.2f GB", s.vram / kGB,
                  in.vramMax / kGB, s.vramBudget / kGB, in.overBudgetSeconds, s.shared / kGB);
    char relief[32] = "";
    if (g_reliefRam) strcat_s(relief, "+RAM");
    if (g_reliefCommit) strcat_s(relief, "+commit");
    if (g_reliefVram) strcat_s(relief, g_reliefVramTranslate ? "+VRAM2" : "+VRAM1");
    if (g_sharedActive) strcat_s(relief, "+shared");
    Log("[mem] RAM free %.2f GB (min %.2f) of %.1f, commit free %.2f GB (min %.2f) of %.1f (page files can grow %.1f GB), game private %.2f GB (max %.2f), working set %.2f GB; %s; relief %s (episodes RAM %u, commit %u, VRAM %u of which helped %u)",
        s.ramFree / kGB, in.ramFreeMin / kGB, s.ramTotal / kGB, s.commitFree / kGB, in.commitFreeMin / kGB, s.commitLimit / kGB,
        s.commitGrow / kGB, s.priv / kGB, in.privMax / kGB, s.ws / kGB, vram, relief[0] ? relief + 1 : "off", g_ramEpisodes,
        g_commitEpisodes, g_vramRelief.Episodes(), g_vramRelief.Helped());
    in = Interval{};
}

void SetGpuCrashIniPath(const wchar_t* path) { wcsncpy_s(g_iniPathCopy, path, _TRUNCATE); }


void GpuCrashReportTestBreadcrumbs(const void* headNode1) { LogBreadcrumbs(static_cast<const D3D12_AUTO_BREADCRUMB_NODE1*>(headNode1)); }

// Self-test: three fake samples in the ring (the newest now), then the context and history lines.
void GpuCrashReportTestContext()
{
    const ULONGLONG now = GetTickCount64();
    for (int i = 2; i >= 0; --i) {
        Sample s{};
        s.tick = now - static_cast<ULONGLONG>(i) * 1000;
        s.ramFree = (1ull << 30) - static_cast<uint64_t>(i) * (100ull << 20);
        s.ramTotal = 32ull << 30;
        s.commitFree = 2ull << 30;
        s.vram = 12ull << 30;
        s.vramBudget = (11ull << 30) + static_cast<uint64_t>(i) * (1ull << 30);
        s.framesKnown = true;
        s.frames = 60;
        s.worstFrameUs = 33000 + static_cast<uint32_t>(i);
        s.gpuFrameUs = 14000;
        g_ring[g_ringNext.load() % kRing] = s;
        g_ringNext.fetch_add(1);
    }
    g_keysAt = 0;
    SnapshotKeys();
    LogCrashContext(now);
    LogHistory(now);
    LogKeys();
}

// Self-test: the video-memory level, one second per step on a fresh state machine (reset = true starts one).
bool g_testTranslateStage = true;
void MemoryReliefTestAllowTranslate(bool allow) { g_testTranslateStage = allow; }

bool MemoryReliefTestCommitStep(uint64_t commitRoomMB)
{
    Sample s{};
    s.ramTotal = 32ull << 30;
    s.ramFree = 16ull << 30;
    s.commitLimit = 64ull << 30;
    s.commitFree = commitRoomMB << 20;
    Config cfg;  // the defaults: MemoryReliefCommitMB 1024, video-memory stages off
    UpdateRelief(s, cfg);
    return g_reliefCommit;
}

VramReliefEvent MemoryReliefTestVramStep(bool reset, uint64_t vramMB, uint64_t budgetMB, bool enabled, MemoryRelief* relief)
{
    static VramRelief r;
    if (reset) r = VramRelief{};
    r.AllowTranslateStage(g_testTranslateStage);
    const auto e = r.Step(vramMB << 20, budgetMB << 20, enabled);
    relief->upload = r.Active();
    relief->translate = r.Paused();
    return e;
}

// Self-test: the device search over a block of words (as on a stack), and the DRED part of the report.
void* GpuCrashReportTestFind(const void* words, size_t count)
{
    int candidates = 0;
    auto* lo = static_cast<const uintptr_t*>(words);
    return FindDevice(nullptr, lo, lo + count, &candidates);
}

bool GpuCrashReportTestDred(void* device) { return LogDredGuarded(static_cast<ID3D12Device*>(device)); }

// Self-test: the 0x8000 handler's report (buffer, facts, ring event) on a known removed device, with a page-fault VA injected
// when DRED has none (WARP)
bool GpuCrashReportTestRecord(void* device, uint64_t injectVa)
{
    g_gpuTextLen = 0;
    g_gpuTextTid.store(GetCurrentThreadId());
    g_gpuTextState.store(1, std::memory_order_release);
    g_testFaultVa = injectVa;
    LogSetTee(&TeeLine);
    Log("[gpucrash] the game reports a GPU crash (self-test, thread %lu)", GetCurrentThreadId());
    const bool ok = LogDredGuarded(static_cast<ID3D12Device*>(device));
    Log("[gpucrash] end of the report");
    LogSetTee(nullptr);
    g_testFaultVa = 0;
    g_gpuTextState.store(2, std::memory_order_release);
    CrashEvent(kEvGpu, 2, g_facts.reason, g_facts.va);
    return ok;
}

// Self-test: the relief a detected GPU kind gives with SharedMemoryGpu = mode, Windows itself roomy (the live state's
// kind is put back afterwards). Same rule as UpdateMemory.
void MemoryReliefTestSharedGpu(GpuMemoryKind kind, int mode, bool wine, uint64_t ramMB, MemoryRelief* relief)
{
    const int was = g_gpuKind.exchange(static_cast<int>(kind));
    *relief = MemoryRelief{};
    ApplySharedGpu(SharedMemoryGpuWanted(mode, GameGpuMemoryKind(), wine, ramMB), relief);
    g_gpuKind = was;
}

// ---- for CrashReport / HangReport (crash_report.cpp): the GPU report's parts, printed through the log's sink ----
const GpuCrashFacts& GpuCrashFactsNow() { return g_facts; }
const char* GpuCrashReportText(size_t* len, DWORD* tid, int* state)
{
    *state = g_gpuTextState.load(std::memory_order_acquire);
    *tid = g_gpuTextTid.load();
    *len = g_gpuTextLen;
    return g_gpuText;
}
void GpuReportHistoryLines() { LogHistory(GetTickCount64()); }
void GpuReportKeyLines() { LogKeys(); }
void GpuReportContextLines() { LogCrashContext(GetTickCount64()); }

// The game's own device (GameDevice(): from its renderer) and its removed reason; DRED when removed. Runs on HangReport's helper
// thread. Never makes a device: a second one, destroyed here while pipelines compiled, turned a slow load into an endless one
// (S-160, #125). On a healthy device the question reads a flag and asks the Windows kernel once; no lock of the process, no call
// into the graphics driver (two versions of D3D12Core read as files, not the reporter's). False: the device is not known.
bool GpuReportDeviceState()
{
    ID3D12Device* const d = GameDevice();
    if (!d) return false;
    const HRESULT reason = d->GetDeviceRemovedReason();
    if (reason == S_OK) Log("[gpucrash] the game's D3D12 device is not removed (GetDeviceRemovedReason S_OK)");
    else if (!LogDredGuarded(d)) Log("[gpucrash] the game's D3D12 device is removed (0x%08X); reading DRED faulted", static_cast<uint32_t>(reason));
    return true;
}

// Self-test: a made-up adapter as the game's (code that would hand it to D3D12CreateDevice then does); the one before is returned.
void* GameAdapterTestSet(void* dxgiAdapter3)
{
    IDXGIAdapter3* const before = g_adapter;
    g_adapter = static_cast<IDXGIAdapter3*>(dxgiAdapter3);
    return before;
}
// Self-test: the start-up check (GameAdapterTestSet, GameDeviceTestSet). Returns the kind it settled on.
GpuMemoryKind GpuMemoryKindTestDetect()
{
    const int kind = g_gpuKind.load();
    g_gpuKind = static_cast<int>(GpuMemoryKind::Pending);
    DetectGpuMemoryKind(2);
    const GpuMemoryKind got = GameGpuMemoryKind();
    g_gpuKind = kind;
    return got;
}

}  // namespace opf
