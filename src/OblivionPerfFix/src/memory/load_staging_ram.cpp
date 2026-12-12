// LoadStagingRam (worker loadpeak, 2026-12-03; S-106; public tree, default 0): behind a loading screen, the fast allocator's
// new 4 MB upload pages are made in system memory instead of video memory, so a load's peak video memory is lower.
//
// Why (findings loadpeak; VramWatch in recorded play sessions 2026-11-26..30, 32 loading screens): the game already frees the old
// place first (2.4-4.8 GB in the loading screen's first second, trough 7.7-9.8 GB), then makes the new place's 2-3 GB in its last
// 1-2 s. The peak sits 0.2-1.4 GB above where use settles 3 s later; the largest part of that is upload memory: the device's
// FD3D12FastAllocator holds 0.56-1.08 GB of 4 MB pages at the peak (0.1-0.16 GB settled). A page can only be reused once the GPU
// has finished the FRAME it was last used in (UE 5.3 D3D12Allocation.cpp RequestFastAllocatorPage: the adapter's frame fence;
// unchanged through 5.7), so the textures and buffers a long loading frame creates each take new pages, and the pages go back
// one a frame afterwards. On AMD cards with Smart Access Memory those pages are video memory (UE registers its engine name with
// the driver through AGS; findings vramupload), so the staging copy of the new place's data sits in video memory next to the
// place itself at the load's end.
// With the key on, while the loading-screen state (LoadingScreenNow) is 1, a page the game makes on demand (its one
// RequestFastAllocatorPage call in FD3D12FastAllocator::Allocate's slow path, already probed by UploadPagePreGrow) is created as a
// CUSTOM write-back L0 buffer: system memory, CPU-cached, read by the GPU over PCIe (measured 23.5 GB/s CPU write, ~25 GB/s GPU
// read on the RX 9070 XT, findings vramupload; local upload memory: 21 / 49-92 GB/s; making one: Map 0.01 vs 4.7 ms, release
// 0.2-0.6 vs 4.5 ms). UE still sees an UPLOAD buffer (generic read, CPU-writable, not tracked for residency: the same as UE's own
// rule for a CUSTOM write-back heap, D3D12Util.h IsGPUOnly / DetermineInitialResourceState); only the driver's placement differs.
// A creation the driver refuses is made as the game asked.
// After the screen, so that play goes back to video-memory pages: in play the probe keeps these pages at the page list's
// front and their fence reads "not done" (1<<62, cannot wrap) for the length of the game's scan, so the scan skips them and
// the game's own clean-up (the first idle page, unused for 10 frames, one a frame above the floor) gives them back first. It
// does that only while the list is above the floor AND a video-memory page further on passes the scan's own test (review S1:
// hiding must never make the scan build a new page under the allocator's lock); otherwise they serve as any page. The list's
// length is never changed; fences are restored by page pointer. UploadPagePreGrow counts only video-memory pages against its
// floor, so it makes the video-memory pages play needs on its own thread, outside the allocator's lock. The key stands down
// while the OS-cache or shared-memory relief is active (system memory short; review S3).
// LoadStagingRamGiveBack (s126build 2026-12-08, S-126; public default 0 until a release): the rule above needs the list above the
// floor, and while video memory is tight (an 8 GB card after most loads) the floor is UploadPagesToKeep (24) and pre-grow stops,
// so ~22 of ours stayed in a list of ~24 for the session and served most of play's uploads from system memory (findings
// loadpeak2, s126repro). With the key, in play while tight and ours in the list: pre-grow makes the video-memory pages that
// replace them (counted without ours as always, up to UploadPagesToKeep = what the game keeps when tight with LoadStagingRam off),
// and while the list is at or below the floor ours go to its back, so the scan serves a free video-memory page first (order only,
// nothing hidden: the scan never makes a page it would not make anyway). Once the list is above the floor the rule above gives
// them back one a frame. Behind a loading screen and when not tight nothing changes. upload_page_ahead.cpp (StagingBack,
// ReplaceUpTo; self-test StagingTestGiveBack).
// Needs UploadPagePreGrow (its probe and floor); without it the key does nothing (one log line).
// Identical results: the bytes the game writes into a page and copies out of it are the same; which page (and where it lives)
// differs, nothing drawn or simulated depends on that. Cost: the GPU's copies of a load's data read system memory (about
// 0.8 GB at 25 GB/s = ~30 ms of copy time per load, behind the screen); ~0.6-1.1 GB more system memory for a few seconds.
// How: one ID3D12Device vtable slot (CreateCommittedResource, 27), patched once the game renders (the D3D12 runtime's device
// vtable is shared by its device objects; a hook already there stays in the chain); acts only on the thread the probe armed, for
// a 4 MiB UPLOAD buffer, once per armed call. Live on/off.
#include "common.h"

#include <d3d12.h>
#include <dxgi1_4.h>

#include <atomic>

namespace opf {
IDXGIAdapter3* GameAdapter();  // memory_monitor.cpp: the game's GPU once it renders (not AddRef'd)

namespace {
constexpr int kSlotCommitted = 27;  // d3d12.h: IUnknown 0-2, ID3D12Object 3-6, ID3D12Device ... CreateCommittedResource
constexpr uint64_t kPageBytes = 4ull << 20;

using CommittedFn = HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*,
                                                D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
CommittedFn g_orig = nullptr;
std::atomic<bool> g_on{false}, g_installed{false};
bool g_gaveUp = false;
int g_tries = 0;
ID3D12Device* g_device = nullptr;  // the game's device, our reference kept for the session
thread_local bool t_arm = false, t_moved = false;
std::atomic<uint64_t> s_moved{0}, s_refused{0}, s_screenMoved{0};
std::atomic<int> g_ramPages{0};  // our pages in the page pool's list now (the probe's count, under the allocator's lock)
int g_prevLoading = 0;           // monitor thread
ULONGLONG g_screenEnd = 0;       // monitor thread
bool g_waitGone = false;         // monitor thread: one line once the pages of the last screen are all gone
ULONGLONG g_screenStart = 0;     // monitor thread: when the loading state turned 1 (1 s resolution)

}  // namespace

// The rule alone (self-test): is this creation one of ours?
bool LoadStagingRamWants(bool armed, int heapType, int dimension, uint64_t width)
{
    return armed && heapType == D3D12_HEAP_TYPE_UPLOAD && dimension == D3D12_RESOURCE_DIMENSION_BUFFER && width == kPageBytes;
}

namespace {
HRESULT STDMETHODCALLTYPE CommittedHook(ID3D12Device* d, const D3D12_HEAP_PROPERTIES* p, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC* desc,
                                        D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* c, REFIID r, void** ppv)
{
    if (t_arm && p && desc && LoadStagingRamWants(true, p->Type, desc->Dimension, desc->Width)) {
        t_arm = false;  // one page per armed request
        D3D12_HEAP_PROPERTIES wb = *p;
        wb.Type = D3D12_HEAP_TYPE_CUSTOM;
        wb.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
        wb.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
        const HRESULT hr = g_orig(d, &wb, f, desc, s, c, r, ppv);
        if (SUCCEEDED(hr)) {
            t_moved = true;
            s_moved.fetch_add(1, std::memory_order_relaxed);
            return hr;
        }
        s_refused.fetch_add(1, std::memory_order_relaxed);
    }
    return g_orig(d, p, f, desc, s, c, r, ppv);
}

// true: done (installed or given up)
bool Install()
{
    IDXGIAdapter3* adapter = GameAdapter();
    if (!adapter) return false;
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    auto create = d3d12 ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
    if (!create || FAILED(create(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&g_device))) || !g_device) {
        g_device = nullptr;
        if (++g_tries < 30) return false;
        Log("[loadstaging] LoadStagingRam: no D3D12 device for the game's adapter after 30 tries: off");
        g_gaveUp = true;
        return true;
    }
    ID3D12Device* const device = g_device;  // the adapter's existing device (the game's); our reference is kept
    const ULONG refs = device->AddRef();
    device->Release();
    if (refs <= 2) {  // only our reference: the runtime made a new device, not the game's (a layer or another factory)
        device->Release();
        g_device = nullptr;
        Log("[loadstaging] LoadStagingRam: D3D12CreateDevice gave a new device, not the game's: off");
        g_gaveUp = true;
        return true;
    }
    void** vt = *reinterpret_cast<void***>(device);
    g_orig = reinterpret_cast<CommittedFn>(vt[kSlotCommitted]);
    if (!g_orig || !WritePointer(&vt[kSlotCommitted], reinterpret_cast<void*>(&CommittedHook))) {
        Log("[loadstaging] LoadStagingRam: could not hook the device's CreateCommittedResource: off");
        g_gaveUp = true;
        return true;
    }
    g_installed.store(true);
    Log("[loadstaging] LoadStagingRam installed: fast-allocator pages made behind a loading screen go to system memory");
    return true;
}
}  // namespace

// Monitor thread, once a second. `on` = the key, UploadPagePreGrow's probe and floor in force, and neither MemoryRelief's RAM stage
// (system memory is what is short then) nor a GPU that uses system memory anyway (nothing to gain).
void LoadStagingRamTick(bool on)
{
    const bool was = g_on.exchange(on);
    if (on && !g_installed.load() && !g_gaveUp) {
        if (Install() && !g_installed.load()) g_gaveUp = true;
    }
    if (!g_installed.load()) return;
    if (was != on) Log(on ? "[loadstaging] LoadStagingRam on" : "[loadstaging] LoadStagingRam off: pages are made as the game asks");
    const int loading = LoadingScreenNow();
    if (g_prevLoading == 1 && loading != 1) {
        const uint64_t m = s_moved.exchange(0), rf = s_refused.exchange(0);
        Log("[loadstaging] loading screen over after ~%.0f s: %llu pages (%llu MB) made in system memory behind it%s; %d of them in the pool now",
            g_screenStart ? (GetTickCount64() - g_screenStart) / 1000.0 : 0.0, static_cast<unsigned long long>(m),
            static_cast<unsigned long long>(m * 4), rf ? " (some refused by the driver: made as asked)" : "", g_ramPages.load());
        s_screenMoved.fetch_add(m, std::memory_order_relaxed);
        g_screenEnd = GetTickCount64();
        g_waitGone = true;
    } else if (g_prevLoading != 1 && loading != 1 && g_waitGone && g_ramPages.load() == 0) {
        g_waitGone = false;
        Log("[loadstaging] the system-memory pages are all given back (%.0f s after the screen)",
            g_screenEnd ? (GetTickCount64() - g_screenEnd) / 1000.0 : 0.0);
    }
    if (loading == 1 && g_prevLoading != 1) g_screenStart = GetTickCount64();
    g_prevLoading = loading;
}

bool LoadStagingRamActive() { return g_on.load(std::memory_order_relaxed) && g_installed.load(std::memory_order_relaxed); }

// The probe (allocator lock held): arm this thread's next page creation, then read whether it went to system memory.
void LoadStagingRamArm(bool arm)
{
    t_arm = arm;
    t_moved = false;
}
bool LoadStagingRamTakeMoved()
{
    const bool m = t_moved;
    t_arm = false;
    t_moved = false;
    return m;
}
void LoadStagingRamSetPages(int n) { g_ramPages.store(n, std::memory_order_relaxed); }
int LoadStagingRamPages() { return g_ramPages.load(std::memory_order_relaxed); }  // also after a live off: they are still system memory

// Self-test: the hook on a fake device call
void LoadStagingRamTestOrig(void* orig) { g_orig = reinterpret_cast<CommittedFn>(orig); }
void* LoadStagingRamTestHook() { return reinterpret_cast<void*>(&CommittedHook); }

}  // namespace opf
