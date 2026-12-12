// UploadPagePreGrow (worker s083build, 2026-11-26; S-083; public tree, default 0 until a release): the D3D12 fast allocator keeps
// enough 4 MB upload pages for a streaming burst, and a page that is missing is made on our own thread instead of inside the
// burst with the allocator's lock held.
//
// Why (findings fortemp / s083spec, our play-session kmt data from 2026-11-15 to 2026-11-25): after a cell crossing on the road, texture streaming
// creates its new textures' upload data through the device's one FD3D12FastAllocator (4 MB pages of upload memory; UE 5.3
// D3D12Allocation.cpp; RHIAsyncCreateTexture2D, texture locks, buffer initial data). A page is reused once the GPU has finished
// the frame it was last used in and its texture copy has dropped its reference; when no page is free, RequestFastAllocatorPage
// makes a new one (CreateBuffer + Map, 3.2-4.2 ms in the driver) with the allocator's critical section held, so a burst of
// 6-18 new pages runs in series (36-83 ms) and the render thread's own driver calls queue behind it: a 43-98 ms frame at 5 of
// 5 such events in the plays with the probe (Fort Empire road from Aleswell among them). The pool is not empty then: it sits AT
// its floor (UploadMemoryKeep's UploadPagesToKeep, 24 pages; the game's d3d12.FastAllocator.MinPagesToRetain is 5), and the
// burst needs 30-36 pages at once (the RHI thread released exactly as many pages as were created, one a frame, 0.2 s after
// each event). The pool only grows on demand, inside the burst, and is trimmed back to the floor within 0.2-0.4 s.
// Epic: RequestFastAllocatorPage is unchanged in UE 5.4-5.7; from 5.5 RHIAsyncCreateTexture2D takes its upload memory from the
// pooled upload-heap allocator instead (a backport would hook a large function; not done). The make-outside-the-lock idea is
// Epic's for buffer pools (ue5-main 982b0cbcab, CL 50684724; GpuPoolSpareAhead adopted it), applied here to these pages.
//
// With the key on:
//  - floor: MinPagesToRetain is UploadPagePreGrowTarget (hidden, 40 = 160 MB; 24..64) instead of UploadPagesToKeep's 24, so the
//    game's clean-up no longer trims the pool below what a burst needs. While LoadPeakKeepsBack gives our keeps back behind a
//    loading screen near the video memory budget, and while video memory is tight (the game's use within 1 GB of the DXGI
//    budget; room again 1.5 GB below it), the floor stays UploadPagesToKeep; under MemoryRelief the game's 5 (UploadMemoryKeep's own rule).
//  - pre-grow: when the pool holds fewer pages than the floor (a fresh session, after MemoryRelief or a tight spell, after a load
//    near the budget), OPF-PoolAhead (GpuPoolSpareAhead's thread; installed for this key alone when that key is off) makes the
//    missing pages one at a time, at most one per 50 ms, never behind a loading screen, never within UploadPagePreGrowQuietMs
//    (hidden, 300) of a page the game made itself (the burst's own work goes first), never while tight. Each page is made by
//    the game's own RequestFastAllocatorPage called on a private copy of the pool's header with an empty page list: the function
//    scans the empty list, then makes the page exactly as it would (new page object, Adapter->CreateBuffer with the pool's heap
//    properties, DoNotDeferDelete, Map) and returns it, touching no shared allocator state (checked in the exe: it reads the
//    header's parent device, GPU mask, page size and heap properties, and the list only to scan it). Then the allocator's own
//    critical section is taken (a few microseconds) and the game's ReturnFastAllocatorPage puts the page at the end of the list,
//    as the game does with every page it has finished with (fence = the next frame's: usable once that frame completes).
//  - only pages are added; the game's clean-up still decides every release (one a frame above the floor, unused for 10 frames).
// Identical results: the upload data the game writes and copies is the same; which page serves an allocation can differ (the
// scan order is the game's; a page made earlier is simply there), and nothing drawn or simulated depends on that. Memory only: up
// to (40 - 24) x 4 MB = 64 MB more upload memory than UploadMemoryKeep's floor (video memory on cards with resizable BAR), none
// near the budget, behind a near-budget loading screen or under MemoryRelief.
// The game's end: OPF-PoolAhead calls game code only between PoolAheadEnterGame / PoolAheadLeaveGame (the GpuPoolSpareAhead end
// protocol: the D3D12 device's destructor deletes the buffer pool allocators before it destroys the fast allocator; the first
// deletion waits, bounded, until our thread is out of its call, and from then on it calls nothing), so a page we made is always
// in the list before the device's teardown deletes the list's pages.
//
// Probe (same hook; the [upage] lines): the one call of RequestFastAllocatorPage (in FD3D12FastAllocator::Allocate's slow path,
// the allocator's lock held) goes through us: a page is "created" when the pool's page count did not drop (served pages are
// removed from it). Counts and times per report; with UploadPageStats (hidden, 0) also the free pages and one line per burst
// (>= 3 pages created within 200 ms). Also the time of the last creation, which UploadPageScreenRelease reads.
//
// Found by byte pattern (build 19115871 addresses in the comments): Allocate's slow path (Return / Request calls, the page pool's
// and current page's offsets), its lock (lea of the critical section, EnterCriticalSection import), RequestFastAllocatorPage's
// start, scan and new-page code (the pool list and page-size offsets; the frame fence's cached completed value), and
// ReturnFastAllocatorPage's start. Any mismatch: one log line, nothing written.
// [Fixes] UploadPagePreGrow = 0 (default until the release): off; 1: on (needs UploadMemoryKeep). Start-up install, then live.
// Hidden: UploadPagePreGrowTarget (40, 24..64), UploadPagePreGrowQuietMs (300, 0..2000), UploadPageStats (0/1).
#include "common.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstring>

namespace opf {
namespace {

// FD3D12FastAllocator::Allocate's slow path (exe+0x24F2E04): lea r12,[rdi+10h] (PagePool); mov rdx,r8; mov rcx,r12;
// call ReturnFastAllocatorPage; jmp +4; lea r12,[rdi+10h]; mov rcx,r12; >> call RequestFastAllocatorPage <<; mov r8,rax;
// mov [rdi+48h],rax (CurrentAllocatorPage)
constexpr char kSlow[] = "4C 8D 67 ?? 49 8B D0 49 8B CC E8 ?? ?? ?? ?? EB 04 4C 8D 67 ?? 49 8B CC E8 ?? ?? ?? ?? 4C 8B C0 48 89 47 ??";
constexpr size_t kSlowPool1 = 3, kSlowReturn = 10, kSlowPool2 = 20, kSlowRequest = 24, kSlowCurrent = 35;
// ... its lock (exe+0x24F2DBC, 0x48 bytes before): lea rbx,[rcx+50h] (the CS); mov [rsp+88h],r12; mov rcx,rbx; mov [rsp+90h],r13;
// call [EnterCriticalSection]
constexpr char kLock[] = "48 8D 59 ?? 4C 89 A4 24 ?? ?? ?? ?? 48 8B CB 4C 89 AC 24 ?? ?? ?? ?? FF 15";
constexpr size_t kLockCs = 3, kLockCall = 23, kLockMin = 0x30, kLockMax = 0x80;
// ... Allocate's start (exe+0x24F2C90): mov [rsp+20h],rbx; push rbp,rsi,rdi,r14,r15; sub rsp,50h; mov r14,r9; mov ebp,r8d;
// mov rdi,rcx (the allocator); mov r15d,edx; cmp edx,[rcx+20h] (PagePool.PageSize); jbe >> the lock << : so the lock's rcx and
// the slow path's rdi are the same allocator (review S2-1)
constexpr char kAllocStart[] = "48 89 5C 24 20 55 56 57 41 56 41 57 48 83 EC 50 4D 8B F1 41 8B E8 48 8B F9 44 8B FA 3B 51 20 0F 86";
constexpr size_t kAllocJbe = 31, kAllocBack = 0x200;
constexpr uint32_t kFenceOffExpected = 0x548;  // FD3D12Adapter's frame fence (build 19115871; review S2-1)
// RequestFastAllocatorPage (exe+0x2505AC0): push rbx,rsi,rdi,r12,r15; sub rsp,60h; mov rax,[rcx] (parent device); mov rdi,rcx;
// mov dl,1; mov r15,[rax+10h] (adapter); mov rcx,[r15+548h] (frame fence); call GetCompletedFenceValue
constexpr char kRequest[] = "40 53 56 57 41 54 41 57 48 83 EC 60 48 8B 01 48 8B F9 B2 01 4C 8B 78 10 49 8B 8F ?? ?? ?? ?? E8";
constexpr size_t kRequestFence = 27, kRequestFenceCall = 31;
// ... the scan: cmp [rdi+30h],r12d (Pool.Num); jle
constexpr char kRequestNum[] = "44 39 67 30 7E";
// ... mov rcx,[rdi+28h] (Pool.Data); xor eax,eax; mov rbx,[rdx+rcx]; mov rcx,[rbx+8] (the page's buffer); lock cmpxchg [rcx+8],r12d
// (its reference count); cmp eax,1; jne; cmp [rbx+20h],r8 (the page's frame fence)
constexpr char kRequestScan[] = "48 8B 4F 28 33 C0 48 8B 1C 0A 48 8B 4B 08 F0 44 0F B1 61 08 83 F8 01 75 ?? 4C 39 43 20";
// ... the new page: mov ecx,28h; mov [rsp+0A0h],r14; call new; mov rbx,rax; test rax,rax; je; mov eax,[rdi+10h] (PageSize); mov [rbx],eax
constexpr char kRequestNew[] = "B9 28 00 00 00 4C 89 B4 24 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 ?? 8B 47 10 89 03";
constexpr size_t kRequestBody = 0xC0;  // the three above within this many bytes of the start (0x74 in build 19115871)
// GetCompletedFenceValue's cached branch: mov rax,[rcx+20h]; add rsp,20h; pop rbp; ret
constexpr char kFenceCached[] = "48 8B 41 20 48 83 C4 20 5D C3";
constexpr size_t kFenceBody = 0x80;
// ReturnFastAllocatorPage (exe+0x2506760): mov [rsp+8],rbx; mov [rsp+10h],rsi; push rdi; sub rsp,20h; mov rax,[rdx+8]; mov rsi,rdx
constexpr char kReturn[] = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B 42 08 48 8B F2";
constexpr char kReturnPool[] = "48 8D 59 28";  // lea rbx,[rcx+28h] (Pool), within 0x40 bytes
constexpr size_t kReturnBody = 0x40;

// The page pool's layout (FD3D12FastAllocatorPagePool, build 19115871), checked against the patterns above
constexpr uint32_t kHeader = 0x28;    // parent device, GPU / visibility masks, PageSize (+10h), HeapProperties (+14h..+28h)
constexpr uint32_t kPoolData = 0x28, kPoolNum = 0x30, kPoolEnd = 0x38;
constexpr uint32_t kPageSizeOff = 0x10, kHeapTypeOff = 0x14;
constexpr uint32_t kPageBuffer = 0x08, kPageFence = 0x20, kBufferRefs = 0x08;
constexpr uint32_t kHeapUpload = 2;   // D3D12_HEAP_TYPE_UPLOAD
constexpr uint32_t kPageSize = 4u << 20;
constexpr uint64_t kBurstGapMs = 200;
constexpr uint32_t kMinGapMs = 50;    // at most one page made per this many ms

using RequestFn = void* (*)(void* pool);
using ReturnFn = void (*)(void* pool, void* page);

struct Sites {
    uint8_t* call = nullptr;     // the call of RequestFastAllocatorPage in Allocate
    uint8_t* request = nullptr;
    uint8_t* ret = nullptr;      // ReturnFastAllocatorPage
    uint32_t csOff = 0;          // the allocator's critical section, from the page pool
    uint32_t fenceOff = 0;       // the frame fence in the adapter (+548h)
    uint32_t fenceCachedOff = 0; // its cached completed value (+20h)
};
Sites g;
bool g_found = false, g_installed = false, g_workInstalled = false;
RequestFn g_request = nullptr, g_testRequest = nullptr;
ReturnFn g_return = nullptr, g_testReturn = nullptr;
bool g_testMode = false;
int g_testKept = 0, g_testMin = 0;  // self-test: UploadMemoryKeep's floor as if set
uint8_t* g_stub = nullptr;

std::atomic<bool> g_on{false}, g_stats{false}, g_tight{false}, g_broken{false};
// LoadStagingRamGiveBack (s126build, S-126): in play while video memory is tight and our system-memory pages are in the list
std::atomic<bool> g_giveBack{false};
std::atomic<int> g_giveBackFloor{24};  // UploadPagesToKeep: the floor the game keeps when tight (key off: all video memory)
int g_testLoading = -2;                // self-test: the loading state as if read (-2 = the real one)
std::atomic<int> g_target{40};
std::atomic<uint32_t> g_quietMs{300};
std::atomic<void*> g_pool{nullptr};       // the device's page pool (the first one seen; one device)
std::atomic<uint64_t> g_lastCreate{0};    // QPC of the last page the game made on demand
uint64_t g_lastMade = 0;                  // OPF-PoolAhead only: QPC of our last page
uint64_t g_qpf = 10000000;
alignas(16) uint8_t g_private[0x100];     // OPF-PoolAhead only: the header copy with an empty page list (never freed)

std::atomic<uint64_t> s_served{0}, s_created{0}, s_createdUs{0}, s_createdMaxUs{0}, s_other{0};
std::atomic<uint64_t> s_made{0}, s_madeUs{0}, s_madeMaxUs{0}, s_lockMaxUs{0}, s_skipLoading{0}, s_skipTight{0}, s_skipQuiet{0};
std::atomic<uint64_t> s_madeTight{0}, s_stagingBehind{0};  // LoadStagingRamGiveBack: pages made while tight; scans with ours at the back
std::atomic<int> s_freeMin{-1}, s_freeMax{-1};

// bursts (written under the fast allocator's lock; handed to the logger under a leaf lock)
struct Burst {
    uint64_t start, last;
    uint32_t n, us, poolBefore;
    int freeBefore;
    int minPages;
};
SRWLOCK g_burstLock = SRWLOCK_INIT;
Burst g_cur = {};
constexpr int kRing = 16;
Burst g_ring[kRing];
int g_ringN = 0;
std::atomic<uint64_t> s_burstsDropped{0};

uint64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
uint64_t Us(uint64_t ticks) { return ticks / g_qpf * 1000000 + ticks % g_qpf * 1000000 / g_qpf; }
void Max(std::atomic<uint64_t>& m, uint64_t v)
{
    uint64_t c = m.load(std::memory_order_relaxed);
    while (v > c && !m.compare_exchange_weak(c, v, std::memory_order_relaxed)) {}
}
template <class T> T& F(void* p, uint32_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }

int Num(void* pool) { return reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(pool) + kPoolNum)[0]; }

// Outside the allocator's lock (our thread, the monitor's stats): -1 once the game's end began or if unreadable (review S2-3)
int SafeNum(void* pool)
{
    if (!pool || PoolAheadEnding()) return -1;
    __try {
        return Num(pool);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

RequestFn Request() { return g_testRequest ? g_testRequest : g_request; }
ReturnFn Return() { return g_testReturn ? g_testReturn : g_return; }

// Under the allocator's lock: pages in the list that the game's scan would serve now (by the fence's cached completed value: it
// may lag the real one by a frame, so this is a lower bound). -1 if unreadable.
int FreeNow(void* pool)
{
    __try {
        void* const dev = F<void*>(pool, 0);
        void* const adapter = dev ? F<void*>(dev, 0x10) : nullptr;
        void* const fence = adapter ? F<void*>(adapter, g.fenceOff) : nullptr;
        if (!fence && !g_testMode) return -1;
        const uint64_t done = fence ? F<uint64_t>(fence, g.fenceCachedOff) : ~0ull;
        void** const data = F<void**>(pool, kPoolData);
        const int n = Num(pool);
        int free = 0;
        for (int i = 0; i < n && i < 4096; ++i) {
            void* const page = data[i];
            void* const buf = F<void*>(page, kPageBuffer);
            if (buf && F<int32_t>(buf, kBufferRefs) == 1 && F<uint64_t>(page, kPageFence) <= done) ++free;
        }
        return free;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool PoolLooksRight(void* pool)
{
    __try {
        return F<void*>(pool, 0) != nullptr && F<uint32_t>(pool, kPageSizeOff) == kPageSize && F<uint32_t>(pool, kHeapTypeOff) == kHeapUpload &&
               Num(pool) >= 0 && Num(pool) < 100000;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void NoteFree(int free)
{
    if (free < 0) return;
    int mn = s_freeMin.load(std::memory_order_relaxed);
    while ((mn < 0 || free < mn) && !s_freeMin.compare_exchange_weak(mn, free, std::memory_order_relaxed)) {}
    int mx = s_freeMax.load(std::memory_order_relaxed);
    while (free > mx && !s_freeMax.compare_exchange_weak(mx, free, std::memory_order_relaxed)) {}
}


// LoadStagingRam: the set of our system-memory pages in the list (under the allocator's lock; rebuilt from the list each call,
// so a page the clean-up deleted is forgotten before its address can come back as a new page)
}  // namespace
constexpr int kRamMax = 512;  // 2 GB of pages; more are made as the game asks
struct RamSet {
    void* slot[2 * kRamMax] = {};
    int n = 0;
    static unsigned H(void* p) { return static_cast<unsigned>((reinterpret_cast<uintptr_t>(p) >> 4) * 2654435761u) & (2 * kRamMax - 1); }
    bool Has(void* p) const
    {
        for (unsigned i = H(p), k = 0; k < 2 * kRamMax; i = (i + 1) & (2 * kRamMax - 1), ++k) {
            if (!slot[i]) return false;
            if (slot[i] == p) return true;
        }
        return false;
    }
    bool Add(void* p)
    {
        if (!p || n >= kRamMax || Has(p)) return false;
        unsigned i = H(p);
        while (slot[i]) i = (i + 1) & (2 * kRamMax - 1);
        slot[i] = p;
        ++n;
        return true;
    }
    void Prune(void* const* list, int len)  // keep only pages still in the list
    {
        if (!n) return;
        static void* keep[kRamMax];  // under the allocator's lock only
        int k = 0;
        for (int i = 0; i < len && k < kRamMax; ++i)
            if (Has(list[i])) keep[k++] = list[i];
        memset(slot, 0, sizeof slot);
        n = 0;
        for (int i = 0; i < k; ++i) Add(keep[i]);
    }
};
// Stable partition of the list: the set's pages first (order kept within each part). Returns how many are in the set.
int StagingFront(void** list, int len, const RamSet& set)
{
    static void* tmp[kRamMax];  // under the allocator's lock only
    int k = 0;
    for (int i = 0; i < len && k < kRamMax; ++i)
        if (set.Has(list[i])) tmp[k++] = list[i];
    if (!k) return 0;
    int w = len;
    for (int i = len - 1; i >= 0; --i)
        if (!set.Has(list[i])) list[--w] = list[i];
    memcpy(list, tmp, k * sizeof(void*));
    return k;
}
// LoadStagingRamGiveBack: the other way round, the set's pages last (order kept within each part). Returns how many are in the set.
int StagingBack(void** list, int len, const RamSet& set)
{
    static void* tmp[kRamMax];  // under the allocator's lock only
    int k = 0;
    for (int i = 0; i < len && k < kRamMax; ++i)
        if (set.Has(list[i])) tmp[k++] = list[i];
    if (!k) return 0;
    int w = 0;
    for (int i = 0; i < len; ++i)
        if (!set.Has(list[i])) list[w++] = list[i];
    memcpy(list + w, tmp, k * sizeof(void*));
    return k;
}
bool StagingTestPartition()
{
    static RamSet set;
    set = RamSet{};
    int pages[8];
    void* list[8];
    for (int i = 0; i < 8; ++i) list[i] = &pages[i];
    set.Add(&pages[2]);
    set.Add(&pages[5]);
    set.Add(&pages[7]);
    if (set.n != 3 || !set.Has(&pages[5]) || set.Has(&pages[4]) || set.Add(&pages[5])) return false;
    if (StagingFront(list, 8, set) != 3) return false;
    void* const want[8] = {&pages[2], &pages[5], &pages[7], &pages[0], &pages[1], &pages[3], &pages[4], &pages[6]};
    for (int i = 0; i < 8; ++i)
        if (list[i] != want[i]) return false;
    set.Prune(list + 1, 7);  // pages[2] no longer in the list: forgotten
    if (!(set.n == 2 && !set.Has(&pages[2]) && set.Has(&pages[7]))) return false;
    // LoadStagingRamGiveBack's partition: ours last, order kept in both parts
    set.Add(&pages[2]);
    for (int i = 0; i < 8; ++i) list[i] = &pages[i];
    if (StagingBack(list, 8, set) != 3) return false;
    void* const back[8] = {&pages[0], &pages[1], &pages[3], &pages[4], &pages[6], &pages[2], &pages[5], &pages[7]};
    for (int i = 0; i < 8; ++i)
        if (list[i] != back[i]) return false;
    return true;
}
namespace {
RamSet g_ram;  // under the fast allocator's lock
constexpr uint64_t kHiddenFence = 1ull << 62;  // "not done" for the scan; + any frame lag cannot wrap (CleanupPages adds it)
thread_local int t_stagingDepth = 0;
uint64_t g_testDone = ~0ull;  // self-test: the completed fence when there is no adapter
struct StagingDepth {
    StagingDepth() { ++t_stagingDepth; }
    ~StagingDepth() { --t_stagingDepth; }
};
int Loading() { return g_testMode && g_testLoading != -2 ? g_testLoading : LoadingScreenNow(); }
// LoadStagingRamGiveBack: the floor pre-grow may fill with video-memory pages while tight (0 = none: the key off or none of ours left)
int ReplaceUpTo(int ramPages)
{
    return g_giveBack.load(std::memory_order_relaxed) && ramPages > 0 ? g_giveBackFloor.load(std::memory_order_relaxed) : 0;
}
std::atomic<uint64_t> s_stagingHidden{0}, s_stagingServedOk{0}, s_createdPlay{0}, s_createdPlayUs{0};
// Under the allocator's lock: free pages after the first `skip` (our pages at the front), by the scan's own test (buffer refs 1,
// fence <= the cached completed value). -1 if unreadable (then nothing is hidden).
int LocalFreeNow(void* pool, int skip)
{
    __try {
        void* const dev = F<void*>(pool, 0);
        void* const adapter = dev ? F<void*>(dev, 0x10) : nullptr;
        void* const fence = adapter ? F<void*>(adapter, g.fenceOff) : nullptr;
        if (!fence && !g_testMode) return -1;
        const uint64_t done = fence ? F<uint64_t>(fence, g.fenceCachedOff) : g_testDone;
        void** const data = F<void**>(pool, kPoolData);
        const int n = Num(pool);
        int free = 0;
        for (int i = skip; i < n && i < 4096; ++i) {
            void* const buf = F<void*>(data[i], kPageBuffer);
            if (buf && F<int32_t>(buf, kBufferRefs) == 1 && F<uint64_t>(data[i], kPageFence) <= done) ++free;
        }
        return free;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

void PushBurst(const Burst& b)  // under g_burstLock
{
    if (b.n < 3) return;
    if (g_ringN < kRing) g_ring[g_ringN++] = b;
    else s_burstsDropped.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

// The probe: the game's call of RequestFastAllocatorPage (Allocate's slow path, the fast allocator's lock held).
extern "C" void* UploadPageRequestHook(void* pool)
{
    void* known = g_pool.load(std::memory_order_relaxed);
    if (!known && PoolLooksRight(pool)) {
        void* expected = nullptr;
        if (g_pool.compare_exchange_strong(expected, pool)) known = pool;
        else known = expected;
    }
    if (pool != known) {  // another allocator (a second device): the game's call, nothing of ours
        s_other.fetch_add(1, std::memory_order_relaxed);
        return Request()(pool);
    }
    const bool stats = g_stats.load(std::memory_order_relaxed);
    // LoadStagingRam: in play our system-memory pages (made behind a loading screen) go to the list's front (the game's clean-up
    // gives the first idle page back) and are kept out of this scan (their fence reads "not done" for the call's length) while a
    // video-memory page is free for it. We never change the list's length (the scan's own RemoveAt may reallocate the array, so
    // the fences are restored by page pointer). Not on a nested call on this thread (the lock is recursive; static buffers).
    const bool staging = t_stagingDepth == 0 && (LoadStagingRamActive() || g_ram.n > 0);
    StagingDepth depth;
    const int loading = staging ? Loading() : 0;
    int hidden = 0;
    static uint64_t fences[kRamMax];  // the allocator's lock is held: one caller at a time
    static void* hiddenPages[kRamMax];
    if (staging) {
        void** const data = F<void**>(pool, kPoolData);
        const int n = Num(pool);
        g_ram.Prune(data, n);
        // only while the clean-up can still give them back (the list above the floor); at the floor they serve as any page
        if (loading != 1 && g_ram.n > 0 && n > (g_testMode ? g_testMin : UploadMinPagesNow())) {
            const int k = StagingFront(data, n, g_ram);
            // hide only if the scan would find a free video-memory page (else it serves a free staging page, as without the
            // key; a new page made under the lock would be the S-083 stall and more video memory)
            if (k > 0 && LocalFreeNow(pool, k) > 0) {
                hidden = k;
                for (int i = 0; i < hidden; ++i) {
                    hiddenPages[i] = data[i];
                    fences[i] = F<uint64_t>(data[i], kPageFence);
                    F<uint64_t>(data[i], kPageFence) = kHiddenFence;
                }
                s_stagingHidden.fetch_add(1, std::memory_order_relaxed);
            } else if (k > 0) {
                s_stagingServedOk.fetch_add(1, std::memory_order_relaxed);
            }
        } else if (loading != 1 && g_ram.n > 0 && g_giveBack.load(std::memory_order_relaxed) && g_tight.load(std::memory_order_relaxed)) {
            // LoadStagingRamGiveBack (S-126): at or below the floor while video memory is tight the clean-up gives nothing back and
            // pre-grow is making the video-memory pages that replace ours: until the list is above the floor (then the rule above),
            // ours go to the list's back, so the scan serves a free video-memory page first and ours only when none is free (the
            // same pages, only their order: nothing is hidden, so the scan never makes a page it would not make anyway)
            if (StagingBack(data, n, g_ram) > 0) s_stagingBehind.fetch_add(1, std::memory_order_relaxed);
        }
        // arm only while the set can track the page (past kRamMax pages are made as the game asks)
        LoadStagingRamArm(LoadStagingRamActive() && loading == 1 && g_ram.n < kRamMax);
    }
    const int before = Num(pool);
    const int freeBefore = stats ? FreeNow(pool) : -1;
    const uint64_t t0 = Now();
    void* const page = Request()(pool);
    const uint64_t t1 = Now();
    const bool servedNow = Num(pool) != before;
    if (staging) {
        const bool moved = LoadStagingRamTakeMoved();
        for (int i = 0; i < hidden; ++i) F<uint64_t>(hiddenPages[i], kPageFence) = fences[i];
        if (moved && !servedNow && page) g_ram.Add(page);
        LoadStagingRamSetPages(g_ram.n);
    }
    if (servedNow) {  // served from the list (the scan removed it)
        s_served.fetch_add(1, std::memory_order_relaxed);
        if (stats) NoteFree(freeBefore);
        return page;
    }
    const uint64_t us = Us(t1 - t0);
    g_lastCreate.store(t1, std::memory_order_relaxed);
    s_created.fetch_add(1, std::memory_order_relaxed);
    if (Loading() != 1) {  // in play: the S-083 kind (made under the lock while the player plays)
        s_createdPlay.fetch_add(1, std::memory_order_relaxed);
        s_createdPlayUs.fetch_add(us, std::memory_order_relaxed);
    }
    s_createdUs.fetch_add(us, std::memory_order_relaxed);
    Max(s_createdMaxUs, us);
    if (stats) {
        NoteFree(freeBefore);
        AcquireSRWLockExclusive(&g_burstLock);
        if (!g_cur.n || Us(t0 - g_cur.last) / 1000 > kBurstGapMs) {
            PushBurst(g_cur);
            g_cur = {t0, t1, 0, 0, static_cast<uint32_t>(before), freeBefore, UploadMinPagesNow()};
        }
        g_cur.n += 1;
        g_cur.us += static_cast<uint32_t>(us);
        g_cur.last = t1;
        ReleaseSRWLockExclusive(&g_burstLock);
    }
    return page;
}

// The pre-grow decision alone (self-test): make one page now? *retryMs = when to look again.
bool UploadPagePreGrowDecide(bool on, int keptPages, int minPages, int target, int poolNum, int loading, bool tight, uint64_t sinceCreateMs,
                             uint64_t sinceMadeMs, uint32_t quietMs, uint32_t* retryMs, int* why, int replaceUpTo)
{
    *retryMs = 1000;
    *why = 0;
    if (!on || keptPages <= 0 || minPages <= 0) return false;  // the key off, UploadMemoryKeep's floor not ours (off, MemoryRelief)
    int want = target < minPages ? target : minPages;         // never above the floor in force (pages above it would be released)
    // LoadStagingRamGiveBack: while tight, only video-memory pages to replace our system-memory ones, never above UploadPagesToKeep
    // (what the game keeps when tight without LoadStagingRam)
    if (tight && replaceUpTo > 0 && replaceUpTo < want) want = replaceUpTo;
    if (poolNum >= want) return false;
    if (loading == 1) { *retryMs = 250; *why = 1; return false; }  // behind a loading screen the load makes them
    if (tight && replaceUpTo <= 0) { *why = 2; return false; }
    if (sinceCreateMs < quietMs) {  // the game is making pages itself: its burst first
        *retryMs = static_cast<uint32_t>(quietMs - sinceCreateMs) + 1;
        *why = 3;
        return false;
    }
    if (sinceMadeMs < kMinGapMs) { *retryMs = static_cast<uint32_t>(kMinGapMs - sinceMadeMs) + 1; return false; }
    *retryMs = kMinGapMs;
    return true;
}

// The floor UploadMemoryKeep keeps (self-test): the pre-grow target while on and not tight, else UploadPagesToKeep.
int UploadPagePreGrowFloor(bool on, bool tight, int keepPages, int target)
{
    if (!on || tight) return keepPages;
    const int t = target < 24 ? 24 : target > 64 ? 64 : target;
    return t > keepPages ? t : keepPages;
}

namespace {
// One round on OPF-PoolAhead: at most one page. Returns the ms until it wants to look again.
uint32_t Work()
{
    void* const pool = g_pool.load(std::memory_order_relaxed);
    if (!pool || g_broken.load(std::memory_order_relaxed) || PoolAheadEnding()) return 1000;
    const int num = SafeNum(pool);
    if (num < 0) return 1000;
    const uint64_t now = Now();
    const uint64_t lastCreate = g_lastCreate.load(std::memory_order_relaxed);
    const uint64_t sinceCreate = now > lastCreate ? Us(now - lastCreate) / 1000 : 0;
    const uint64_t sinceMade = g_lastMade && now > g_lastMade ? Us(now - g_lastMade) / 1000 : ~0ull;
    uint32_t retry = 1000;
    int why = 0;
    const int ramPages = LoadStagingRamPages();
    const bool tight = g_tight.load(std::memory_order_relaxed);
    const int replaceUpTo = ReplaceUpTo(ramPages);
    const bool make = UploadPagePreGrowDecide(g_on.load(std::memory_order_relaxed), g_testMode ? g_testKept : UploadPagesKeptNow(),
                                              g_testMode ? g_testMin : UploadMinPagesNow(),
                                              g_target.load(std::memory_order_relaxed), num - ramPages, Loading(),
                                              tight, lastCreate ? sinceCreate : ~0ull, sinceMade,
                                              g_quietMs.load(std::memory_order_relaxed), &retry, &why, replaceUpTo);
    if (why == 1) s_skipLoading.fetch_add(1, std::memory_order_relaxed);
    else if (why == 2) s_skipTight.fetch_add(1, std::memory_order_relaxed);
    else if (why == 3) s_skipQuiet.fetch_add(1, std::memory_order_relaxed);
    if (!make) return retry;
    if (!PoolAheadEnterGame()) return 1000;  // the game's end began: no game call any more
    // the header as it is (constant after the pool's construction), the page list empty: the game's scan finds nothing
    memset(g_private, 0, sizeof g_private);
    memcpy(g_private, pool, kHeader);
    const uint64_t t0 = Now();
    void* const page = Request()(g_private);
    const uint64_t t1 = Now();
    bool ok = page != nullptr && F<int32_t>(g_private, kPoolNum) == 0 && F<void*>(g_private, kPoolData) == nullptr;
    if (ok && PoolAheadEnding()) {  // the device's teardown began while we were in the request: the page is left (the process ends)
        PoolAheadLeaveGame();
        return 1000;
    }
    if (ok) {
        auto* const cs = reinterpret_cast<CRITICAL_SECTION*>(static_cast<uint8_t*>(pool) + g.csOff);
        EnterCriticalSection(cs);
        const uint64_t t2 = Now();
        Return()(pool, page);  // the game's own: fence = the next frame's, appended to the list
        LeaveCriticalSection(cs);
        Max(s_lockMaxUs, Us(t2 - t1));
    }
    PoolAheadLeaveGame();
    g_lastMade = t1;
    if (!ok) {  // never seen: the private list was touched or no page came back: off until the game restarts (the page, if any, leaks)
        g_broken.store(true, std::memory_order_relaxed);
        Log("[upage] UploadPagePreGrow: the game's page request did not behave as expected on the private pool copy: off until the game "
            "restarts");
        return 1000;
    }
    const uint64_t us = Us(t1 - t0);
    s_made.fetch_add(1, std::memory_order_relaxed);
    if (tight) s_madeTight.fetch_add(1, std::memory_order_relaxed);
    s_madeUs.fetch_add(us, std::memory_order_relaxed);
    Max(s_madeMaxUs, us);
    return retry;
}
}  // namespace

bool FindUploadPageAhead(const GameModule& game, uint32_t* callRva, uint32_t* requestRva, uint32_t* returnRva, uint32_t* csOff)
{
    if (!g_found) {
        const auto hits = FindAll(game.text, ParsePattern(kSlow));
        if (hits.size() != 1) {
            Log("[upage] FD3D12FastAllocator::Allocate's page switch found %zu times (expected 1): UploadPagePreGrow unavailable", hits.size());
            return false;
        }
        uint8_t* const at = hits[0];
        Sites s;
        s.call = at + kSlowRequest;
        s.request = RipTarget(s.call, 1, 5);
        s.ret = RipTarget(at + kSlowReturn, 1, 5);
        const uint8_t poolOff = at[kSlowPool1];
        if (at[kSlowPool2] != poolOff || poolOff != 0x10 || at[kSlowCurrent] != 0x48) {
            Log("[upage] Allocate's page pool / current page offsets differ (0x%X / 0x%X): UploadPagePreGrow unavailable", poolOff, at[kSlowCurrent]);
            return false;
        }
        // the lock taken before: lea rbx,[rcx+CS] ... call [EnterCriticalSection]
        void** const enter = FindImportSlot(game.base, "KERNEL32.dll", "EnterCriticalSection");
        const Pattern lock = ParsePattern(kLock);
        uint8_t* lk = nullptr;
        for (size_t back = kLockMin; back <= kLockMax && !lk; ++back)
            if (MatchesAt(at - back, lock)) lk = at - back;
        if (!lk || !enter || reinterpret_cast<void**>(RipTarget(lk + kLockCall, 2, 6)) != enter || lk[kLockCs] <= poolOff) {
            Log("[upage] Allocate's lock (EnterCriticalSection before the page switch) not found: UploadPagePreGrow unavailable");
            return false;
        }
        s.csOff = static_cast<uint32_t>(lk[kLockCs] - poolOff);  // 0x50 - 0x10 = 0x40
        {
            const Pattern ps = ParsePattern(kAllocStart);
            bool tied = false;
            for (size_t back = 0; back <= kAllocBack && !tied; ++back)
                tied = MatchesAt(lk - back, ps) && RipTarget(lk - back + kAllocJbe, 2, 6) == lk;
            if (!tied) {
                Log("[upage] Allocate's start (mov rdi,rcx; jbe to the lock) not found: UploadPagePreGrow unavailable");
                return false;
            }
        }
        if (s.csOff < kPoolEnd) { Log("[upage] the allocator's lock lies inside the page pool: UploadPagePreGrow unavailable"); return false; }
        // RequestFastAllocatorPage: start, scan of the list (+28h/+30h, page +8/+20h), new page (+10h PageSize)
        uint8_t* q = nullptr;
        if (!game.text.Contains(s.request) || !MatchesAt(s.request, ParsePattern(kRequest))) {
            Log("[upage] RequestFastAllocatorPage's start does not match: UploadPagePreGrow unavailable");
            return false;
        }
        bool num = false, scan = false, nw = false;
        const Pattern pn = ParsePattern(kRequestNum), ps = ParsePattern(kRequestScan), pw = ParsePattern(kRequestNew);
        for (q = s.request; q < s.request + kRequestBody; ++q) {
            num = num || MatchesAt(q, pn);
            scan = scan || MatchesAt(q, ps);
            nw = nw || MatchesAt(q, pw);
        }
        if (!num || !scan || !nw) {
            Log("[upage] RequestFastAllocatorPage's list scan / new page do not match: UploadPagePreGrow unavailable");
            return false;
        }
        s.fenceOff = *reinterpret_cast<const uint32_t*>(s.request + kRequestFence);
        uint8_t* const fenceFn = RipTarget(s.request + kRequestFenceCall, 1, 5);
        bool cached = false;
        if (game.text.Contains(fenceFn)) {
            const Pattern pc = ParsePattern(kFenceCached);
            for (q = fenceFn; q < fenceFn + kFenceBody && !cached; ++q) cached = MatchesAt(q, pc);
        }
        if (!cached || s.fenceOff != kFenceOffExpected) {
            Log("[upage] the frame fence's cached value not found: UploadPagePreGrow unavailable");
            return false;
        }
        s.fenceCachedOff = 0x20;
        bool retPool = false;
        if (game.text.Contains(s.ret) && MatchesAt(s.ret, ParsePattern(kReturn))) {
            const Pattern pr = ParsePattern(kReturnPool);
            for (q = s.ret; q < s.ret + kReturnBody && !retPool; ++q) retPool = MatchesAt(q, pr);
        }
        if (!retPool) {
            Log("[upage] ReturnFastAllocatorPage does not match: UploadPagePreGrow unavailable");
            return false;
        }
        g = s;
        g_found = true;
    }
    if (callRva) *callRva = static_cast<uint32_t>(g.call - game.base);
    if (requestRva) *requestRva = static_cast<uint32_t>(g.request - game.base);
    if (returnRva) *returnRva = static_cast<uint32_t>(g.ret - game.base);
    if (csOff) *csOff = g.csOff;
    return true;
}

// Start-up: the probe (the Request call) and, with pre-grow wanted, the OPF-PoolAhead host and our work item.
bool InstallUploadPageAhead(bool beforeGameCode, bool preGrow)
{
    if (g_installed) return true;
    const GameModule& game = Game();
    if (!FindUploadPageAhead(game, nullptr, nullptr, nullptr, nullptr)) return false;
    if (!beforeGameCode) { Log("[upage] UploadPagePreGrow: only installed while the game starts"); return false; }
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpf = static_cast<uint64_t>(f.QuadPart);
    if (preGrow && !InstallPoolAheadHost(true, "UploadPagePreGrow")) {
        Log("[upage] UploadPagePreGrow: no OPF-PoolAhead thread: pages are not made ahead (the floor and the probe still act)");
        preGrow = false;
    }
    uint8_t* const stub = AllocNearGame(16);
    if (!stub) { Log("[upage] UploadPagePreGrow: no memory near the game's code: not installed"); return false; }
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    const void* hook = reinterpret_cast<const void*>(&UploadPageRequestHook);
    memcpy(stub, jmpAbs, 6);
    memcpy(stub + 6, &hook, 8);
    DWORD old;
    if (!VirtualProtect(stub, 16, PAGE_EXECUTE_READ, &old)) { Log("[upage] UploadPagePreGrow: stub not executable: not installed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    const int64_t rel = stub - (g.call + 5);
    if (rel != static_cast<int32_t>(rel)) { Log("[upage] UploadPagePreGrow: the stub is out of reach: not installed"); return false; }
    g_request = reinterpret_cast<RequestFn>(g.request);
    g_return = reinterpret_cast<ReturnFn>(g.ret);
    uint8_t patch[5] = {0xE8, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    if (!WriteCode(g.call, patch)) { Log("[upage] UploadPagePreGrow: could not patch the call: not installed"); return false; }
    g_stub = stub;
    g_installed = true;
    if (preGrow) {
        SetPoolAheadWork(&Work);
        g_workInstalled = true;
    }
    Log("[upage] UploadPagePreGrow installed: RequestFastAllocatorPage exe+0x%X (its call exe+0x%X), ReturnFastAllocatorPage exe+0x%X, "
        "the allocator's lock at page pool +0x%X; %s",
        static_cast<unsigned>(g.request - game.base), static_cast<unsigned>(g.call - game.base), static_cast<unsigned>(g.ret - game.base),
        g.csOff, preGrow ? "missing pages made on OPF-PoolAhead" : "probe and floor only");
    return true;
}

bool UploadPageAheadInstalled() { return g_installed; }
bool UploadPagePreGrowReady() { return g_installed && g_workInstalled; }  // the work item too (review S3-1)
uint32_t UploadPageAheadTestFenceOff() { return g.fenceOff; }

void SetUploadPagePreGrow(bool on, int target, int quietMs, bool stats, bool tight)
{
    const int t = target < 24 ? 24 : target > 64 ? 64 : target;
    g_target.store(t, std::memory_order_relaxed);
    g_quietMs.store(quietMs < 0 ? 0u : quietMs > 2000 ? 2000u : static_cast<uint32_t>(quietMs), std::memory_order_relaxed);
    g_stats.store(stats, std::memory_order_relaxed);
    const bool wasTight = g_tight.exchange(tight);
    const bool was = g_on.exchange(on);
    if (!g_installed) return;
    if (was != on) {
        if (on) Log("[upage] UploadPagePreGrow on: up to %d fast-allocator pages kept and made ahead", t);
        else Log("[upage] UploadPagePreGrow off: the floor is UploadPagesToKeep again, no pages made ahead");
    }
    if (on && wasTight != tight)
        Log(tight ? "[upage] video memory tight: the fast allocator's floor back to UploadPagesToKeep, no pages made ahead"
                  : "[upage] video memory has room again: floor %d pages", t);
    if (on) PoolAheadWake();
}

// LoadStagingRamGiveBack (s126build, S-126): monitor thread, live. tightFloor = UploadPagesToKeep.
void SetLoadStagingRamGiveBack(bool on, int tightFloor)
{
    g_giveBackFloor.store(tightFloor < 5 ? 5 : tightFloor > 64 ? 64 : tightFloor, std::memory_order_relaxed);
    const bool was = g_giveBack.exchange(on);
    if (!g_installed || was == on) return;
    Log(on ? "[upage] LoadStagingRamGiveBack on: while video memory is tight after a loading screen, LoadStagingRam's system-memory pages "
             "are served last and replaced by video-memory pages made ahead (up to %d), so the game's clean-up gives them back"
           : "[upage] LoadStagingRamGiveBack off", g_giveBackFloor.load());
    if (on) PoolAheadWake();
}

uint64_t UploadPageLastCreateQpc() { return g_lastCreate.load(std::memory_order_relaxed); }

void LogUploadPageStats()
{
    if (!g_installed) return;
    const uint64_t served = s_served.exchange(0), created = s_created.exchange(0), cUs = s_createdUs.exchange(0), cMax = s_createdMaxUs.exchange(0),
                   made = s_made.exchange(0), mUs = s_madeUs.exchange(0), mMax = s_madeMaxUs.exchange(0), lockMax = s_lockMaxUs.exchange(0),
                   skL = s_skipLoading.exchange(0), skT = s_skipTight.exchange(0), skQ = s_skipQuiet.exchange(0), other = s_other.exchange(0);
    const int fMin = s_freeMin.exchange(-1), fMax = s_freeMax.exchange(-1);
    void* const pool = g_pool.load(std::memory_order_relaxed);
    const int num = SafeNum(pool);
    if (created || made || other || (g_stats.load(std::memory_order_relaxed) && served))
        Log("[upage] since last report: %llu pages created on demand under the allocator's lock (%.1f ms, longest %.1f), %llu served from "
            "the pool, %llu made ahead on OPF-PoolAhead (%.1f ms, longest %.1f; lock held %.2f ms at most); pool %d pages (free %d..%d), "
            "floor %d; ahead skipped: %llu loading, %llu tight, %llu quiet waits%s",
            static_cast<unsigned long long>(created), cUs / 1000.0, cMax / 1000.0, static_cast<unsigned long long>(served),
            static_cast<unsigned long long>(made), mUs / 1000.0, mMax / 1000.0, lockMax / 1000.0, num, fMin, fMax, UploadMinPagesNow(),
            static_cast<unsigned long long>(skL), static_cast<unsigned long long>(skT), static_cast<unsigned long long>(skQ),
            other ? "; another device's allocator seen (left alone)" : "");
    {
        const uint64_t cp = s_createdPlay.exchange(0), cpUs = s_createdPlayUs.exchange(0), sh = s_stagingHidden.exchange(0),
                       so = s_stagingServedOk.exchange(0), sb = s_stagingBehind.exchange(0), mt = s_madeTight.exchange(0);
        if (cp || sh || so || sb || mt) {
            char give[256] = "";
            if (g_giveBack.load(std::memory_order_relaxed) || sb || mt)  // only with the key on (or after it did something)
                snprintf(give, sizeof give,
                         "; LoadStagingRamGiveBack (tight): ours behind the video-memory pages in %llu scans, %llu video-memory pages made "
                         "ahead to replace them, %d of ours still tracked (in the list or in use)",
                         static_cast<unsigned long long>(sb), static_cast<unsigned long long>(mt), LoadStagingRamPages());
            Log("[upage] in play: %llu pages created on demand (%.1f ms); LoadStagingRam: our pages kept out of %llu scans, left to %llu "
                "scans with no free video-memory page%s",
                static_cast<unsigned long long>(cp), cpUs / 1000.0, static_cast<unsigned long long>(sh), static_cast<unsigned long long>(so),
                give);
        }
    }
    // bursts: the finished ones, and the current one once 200 ms have passed
    Burst out[kRing + 1];
    int n = 0;
    AcquireSRWLockExclusive(&g_burstLock);
    for (int i = 0; i < g_ringN; ++i) out[n++] = g_ring[i];
    g_ringN = 0;
    if (g_cur.n && Us(Now() - g_cur.last) / 1000 > kBurstGapMs) {
        if (g_cur.n >= 3) out[n++] = g_cur;
        g_cur = {};
    }
    ReleaseSRWLockExclusive(&g_burstLock);
    for (int i = 0; i < n; ++i)
        Log("[upage] burst: %u pages created on demand in %.0f ms (%.1f ms each) at qpc_ms %.1f, pool before %u free %d, floor %d",
            out[i].n, Us(out[i].last - out[i].start) / 1000.0, out[i].us / 1000.0 / out[i].n, out[i].start * 1000.0 / g_qpf,
            out[i].poolBefore, out[i].freeBefore, out[i].minPages);
    if (const uint64_t d = s_burstsDropped.exchange(0)) Log("[upage] %llu more bursts not listed", static_cast<unsigned long long>(d));
}

// ---- self-test ----
bool UploadPageAheadTestPatched()
{
    return g_installed && g.call[0] == 0xE8 && RipTarget(g.call, 1, 5) == g_stub &&
           *reinterpret_cast<void* const*>(g_stub + 6) == reinterpret_cast<void*>(&UploadPageRequestHook);
}
void UploadPageAheadTestSetup(void* request, void* ret, uint32_t csOff)
{
    g_testRequest = reinterpret_cast<RequestFn>(request);
    g_testReturn = reinterpret_cast<ReturnFn>(ret);
    g_testMode = request != nullptr;
    if (csOff) g.csOff = csOff;
    g_pool = nullptr;
    g_lastCreate = 0;
    g_lastMade = 0;
    g_broken = false;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpf = static_cast<uint64_t>(f.QuadPart);
    AcquireSRWLockExclusive(&g_burstLock);
    g_cur = {};
    g_ringN = 0;
    ReleaseSRWLockExclusive(&g_burstLock);
    s_served = 0; s_created = 0; s_made = 0;
}
uint32_t UploadPageAheadTestWork() { return Work(); }
void UploadPageAheadTestFloor(int kept, int minPages) { g_testKept = kept; g_testMin = minPages; }
void UploadPageAheadTestCounts(uint64_t* served, uint64_t* created, uint64_t* made, int* bursts, bool* broken)
{
    *served = s_served.load(); *created = s_created.load(); *made = s_made.load(); *broken = g_broken.load();
    AcquireSRWLockShared(&g_burstLock);
    *bursts = g_ringN + (g_cur.n >= 3 ? 1 : 0);
    ReleaseSRWLockShared(&g_burstLock);
}
void UploadPageAheadTestAge(uint64_t ms)  // as if the last creation / our last page were `ms` ago
{
    const uint64_t back = ms * g_qpf / 1000, now = Now();
    if (g_lastCreate.load()) g_lastCreate = now > back ? now - back : 1;
    if (g_lastMade) g_lastMade = now > back ? now - back : 1;
}

// Self-test of the probe's LoadStagingRam part on a fake pool (the game's page layout; the fake scan serves the first page with
// refs 1 and fence <= 1000 and removes it from the list, else makes a page): hide above the floor while a video-memory page is
// free, leave our pages to the scan when none is, nothing at the floor; fences restored; our pages at the front.
namespace {
struct TPage { uint32_t size, pad; int32_t* buf; uint32_t next, pad2; void* data; uint64_t fence; };
int32_t t_bufs[8][4];
TPage t_pages[8];
void* t_list[16];
alignas(16) uint8_t t_pool[0x100];
TPage t_new;
void* TestScan(void* pool)
{
    void** data = F<void**>(pool, kPoolData);
    int32_t& num = F<int32_t>(pool, kPoolNum);
    for (int i = 0; i < num; ++i) {
        auto* p = static_cast<TPage*>(data[i]);
        if (p->buf[2] == 1 && p->fence <= 1000) {
            for (int j = i + 1; j < num; ++j) data[j - 1] = data[j];
            --num;
            return p;
        }
    }
    return &t_new;
}
}  // namespace
bool StagingTestProbe()
{
    static_assert(offsetof(TPage, buf) == kPageBuffer && offsetof(TPage, fence) == kPageFence, "page layout");
    const RequestFn oldReq = g_testRequest;
    const bool oldMode = g_testMode;
    const int oldMin = g_testMin;
    void* const oldPool = g_pool.load();
    bool ok = true;
    auto setup = [&](int n, uint64_t localFence) {
        memset(t_pool, 0, sizeof t_pool);
        F<void**>(t_pool, kPoolData) = t_list;
        F<int32_t>(t_pool, kPoolNum) = n;
        F<int32_t>(t_pool, kPoolNum + 4) = 16;
        g_ram = RamSet{};
        for (int i = 0; i < n; ++i) {
            t_bufs[i][2] = 1;  // refs at +8
            t_pages[i] = {4u << 20, 0, reinterpret_cast<int32_t*>(t_bufs[i]), 0, 0, nullptr, (i == 3 || i == 4) ? 0ull : localFence};
            t_list[i] = &t_pages[i];
        }
        // our pages: list slots 3 and 4 (fence 0: free)
        g_ram.Add(&t_pages[3]);
        g_ram.Add(&t_pages[4]);
    };
    g_testRequest = &TestScan;
    g_testMode = true;
    g_testDone = 1000;
    g_testMin = 3;
    g_pool.store(t_pool);
    // 1: above the floor, a free video-memory page: ours hidden, a video-memory page served, ours at the front, fences restored
    setup(6, 0);
    void* p = UploadPageRequestHook(t_pool);
    ok = ok && p == &t_pages[0] && t_list[0] == &t_pages[3] && t_list[1] == &t_pages[4] && t_pages[3].fence == 0 && t_pages[4].fence == 0 &&
         F<int32_t>(t_pool, kPoolNum) == 5;
    // 2: no free video-memory page: the scan serves ours (no new page made under the lock)
    setup(6, 5000);
    p = UploadPageRequestHook(t_pool);
    ok = ok && p == &t_pages[3] && t_pages[4].fence == 0 && F<int32_t>(t_pool, kPoolNum) == 5;
    // 3: at the floor: nothing hidden, the list's order kept
    g_testMin = 6;
    setup(6, 5000);
    p = UploadPageRequestHook(t_pool);
    ok = ok && p == &t_pages[3] && t_list[0] == &t_pages[0];
    g_ram = RamSet{};
    LoadStagingRamSetPages(0);
    g_testRequest = oldReq;
    g_testMode = oldMode;
    g_testMin = oldMin;
    g_testDone = ~0ull;
    g_pool.store(oldPool);
    return ok;
}

// Self-test of LoadStagingRamGiveBack (s126build, S-126) on a simulated pool: frames of 3 page requests through the probe (the
// fake scan as the game's: the first page with refs 1 and fence <= the completed frame, else a new page "under the lock"), the
// current page returned right before each request (fence = that frame; Allocate's order, so the probe sees every page but the
// one in use), the GPU 2 frames behind; pre-grow's decision once a frame (its 50 ms /
// quiet gaps left out) appending a video-memory page as ReturnFastAllocatorPage does; the game's clean-up once a frame (above the
// floor: the first page unused for 10 frames is deleted). Starts with `ram` staging pages at the list's front, then `local` ones.
namespace {
constexpr int kSimMax = 640;
struct SimPage { uint32_t size, pad; int32_t* buf; uint32_t next, pad2; void* data; uint64_t fence; };
int32_t s_simBufs[kSimMax][4];
SimPage s_simPages[kSimMax];
void* s_simList[kSimMax];
alignas(16) uint8_t s_simPool[0x100];
int s_simUsed = 0, s_simScanMade = 0;
uint64_t s_simDone = 0;
SimPage* SimNew()
{
    if (s_simUsed >= kSimMax) return nullptr;
    const int i = s_simUsed++;
    memset(s_simBufs[i], 0, sizeof s_simBufs[i]);
    s_simBufs[i][2] = 1;
    s_simPages[i] = {4u << 20, 0, s_simBufs[i], 0, 0, nullptr, 0};
    return &s_simPages[i];
}
void* SimScan(void* pool)
{
    void** data = F<void**>(pool, kPoolData);
    int32_t& num = F<int32_t>(pool, kPoolNum);
    for (int i = 0; i < num; ++i) {
        auto* p = static_cast<SimPage*>(data[i]);
        if (p->buf[2] == 1 && p->fence <= s_simDone) {
            for (int j = i + 1; j < num; ++j) data[j - 1] = data[j];
            --num;
            return p;
        }
    }
    ++s_simScanMade;
    return SimNew();
}
void SimAppend(void* page, uint64_t fence)
{
    int32_t& num = F<int32_t>(s_simPool, kPoolNum);
    if (!page || num >= kSimMax) return;
    static_cast<SimPage*>(page)->fence = fence;
    s_simList[num++] = page;
}
struct SimOut {
    int ram, local, ramServed, ramServedLate, ramDeleted, localDeleted, made, scanMade, firstBackOk;
    uint64_t hash;  // the served / made / deleted sequence
};
SimOut SimRun(int ram, int local, bool tight, int loading, bool giveBack, int floor, int frames)
{
    SimOut o{};
    s_simUsed = 0;
    s_simScanMade = 0;
    memset(s_simPool, 0, sizeof s_simPool);
    F<void**>(s_simPool, kPoolData) = s_simList;
    F<int32_t>(s_simPool, kPoolNum) = 0;
    F<int32_t>(s_simPool, kPoolNum + 4) = kSimMax;
    g_ram = RamSet{};
    for (int i = 0; i < ram; ++i) {
        void* const p = SimNew();
        g_ram.Add(p);
        SimAppend(p, 0);
    }
    for (int i = 0; i < local; ++i) SimAppend(SimNew(), 0);
    LoadStagingRamSetPages(g_ram.n);
    g_tight.store(tight);
    g_giveBack.store(giveBack);
    g_giveBackFloor.store(24);
    g_testLoading = loading;
    g_testMin = floor;
    g_testKept = floor;
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    void* cur = nullptr;  // the allocator's current page: returned (fence = this frame) right before each request, as Allocate does
    for (int f = 1; f <= frames; ++f) {
        s_simDone = f > 2 ? static_cast<uint64_t>(f - 2) : 0;
        g_testDone = s_simDone;
        for (int r = 0; r < 3; ++r) {
            if (cur) SimAppend(cur, static_cast<uint64_t>(f));
            void* const p = UploadPageRequestHook(s_simPool);
            cur = p;
            const int idx = static_cast<int>(static_cast<SimPage*>(p) - s_simPages);
            mix(static_cast<uint64_t>(idx) + 1);
            if (idx < ram) {
                ++o.ramServed;
                if (f > frames / 2) ++o.ramServedLate;
            }
            if (f == 1 && r == 0) {  // the order the probe left: ours last while at or below the floor and tight with the key on
                const int n = F<int32_t>(s_simPool, kPoolNum);
                int tailRam = 0;
                for (int i = n - 1; i >= 0 && g_ram.Has(s_simList[i]); --i) ++tailRam;
                o.firstBackOk = tailRam;
            }
        }
        // pre-grow (Work's decision, its time gaps left out)
        {
            const int num = F<int32_t>(s_simPool, kPoolNum);
            const int ramPages = LoadStagingRamPages();
            uint32_t retry = 0;
            int why = 0;
            if (UploadPagePreGrowDecide(true, floor, floor, 40, num - ramPages, g_testLoading, tight, ~0ull, ~0ull, 300, &retry, &why,
                                        ReplaceUpTo(ramPages))) {
                SimAppend(SimNew(), static_cast<uint64_t>(f) + 1);
                ++o.made;
                mix(1000);
            }
        }
        // the game's clean-up (FD3D12FastAllocatorPagePool::CleanupPages, frame lag 10): at most one a frame, above the floor
        {
            int32_t& num = F<int32_t>(s_simPool, kPoolNum);
            if (num > floor) {
                for (int i = 0; i < num; ++i) {
                    auto* p = static_cast<SimPage*>(s_simList[i]);
                    if (p->buf[2] == 1 && p->fence + 10 <= s_simDone) {
                        const int idx = static_cast<int>(p - s_simPages);
                        if (idx < ram) ++o.ramDeleted;
                        else ++o.localDeleted;
                        mix(2000 + static_cast<uint64_t>(idx));
                        for (int j = i + 1; j < num; ++j) s_simList[j - 1] = s_simList[j];
                        --num;
                        break;
                    }
                }
            }
        }
    }
    if (cur) SimAppend(cur, static_cast<uint64_t>(frames));
    const int n = F<int32_t>(s_simPool, kPoolNum);
    for (int i = 0; i < n; ++i) {
        if (static_cast<SimPage*>(s_simList[i]) - s_simPages < ram) ++o.ram;
        else ++o.local;
        mix(static_cast<uint64_t>(static_cast<SimPage*>(s_simList[i]) - s_simPages) + 5000);
    }
    o.scanMade = s_simScanMade;
    o.hash = h;
    return o;
}
}  // namespace
bool StagingTestGiveBack(char* why, size_t whyLen)
{
    const RequestFn oldReq = g_testRequest;
    const bool oldMode = g_testMode, oldTight = g_tight.load(), oldGive = g_giveBack.load();
    const int oldMin = g_testMin, oldKept = g_testKept;
    void* const oldPool = g_pool.load();
    g_testRequest = &SimScan;
    g_testMode = true;
    g_pool.store(s_simPool);
    bool ok = true;
    auto fail = [&](const char* what, const SimOut& o) {
        const size_t used = strnlen(why, whyLen);
        if (used + 1 < whyLen)
            snprintf(why + used, whyLen - used, "%s%s: ram %d local %d ramServed %d late %d ramDel %d localDel %d made %d scanMade %d back %d",
                     used ? " | " : "", what, o.ram, o.local, o.ramServed, o.ramServedLate, o.ramDeleted, o.localDeleted, o.made, o.scanMade,
                     o.firstBackOk);
        ok = false;
    };
    // 1: tight, in play, 22 of ours + 2 video-memory pages at the floor 24 (the residue seen at 7400 MB). Key off: stuck (the bug).
    SimOut off = SimRun(22, 2, true, 0, false, 24, 400);
    if (!(off.ram == 22 && off.ramDeleted == 0 && off.made == 0 && off.ramServedLate > 0)) fail("tight key off (the residue)", off);
    // ... key on: ours last at once, video-memory pages made up to the floor, all 22 of ours given back by the clean-up, none served
    // in the second half, the list ends at the floor of video-memory pages (+ the current page), no page made by the scan
    SimOut on = SimRun(22, 2, true, 0, true, 24, 400);
    if (!(on.firstBackOk == 22 && on.ram == 0 && on.ramDeleted == 22 && on.ramServedLate == 0 && on.local >= 24 && on.local <= 25 && on.made == on.local - 2 + on.localDeleted &&
          on.scanMade == 0 && on.ramServed < off.ramServed))
        fail("tight key on, 22 + 2", on);
    // 2: tight, in play, 22 of ours + 24 video-memory pages (above the floor): the rule before the key gives them back with and
    // without it; the key makes at most the one page that fills the list to the floor beside the page in use (pre-grow counts the
    // list, as always; the game without the key keeps the same: the floor in the list plus the current page)
    SimOut a = SimRun(22, 24, true, 0, false, 24, 400), b = SimRun(22, 24, true, 0, true, 24, 400);
    // (without the key the list stops at the floor with one of ours left beside the page in use: 23 + 1, served from then on)
    if (!(b.ram == 0 && b.ramDeleted == 22 && b.ramServed == 0 && b.made <= 1 && b.scanMade == 0 && a.scanMade == 0 && a.ram <= 1))
        fail("tight 22 + 24", b);
    // 3: behind a loading screen, tight: the key changes nothing (same pages served, nothing made, same list)
    a = SimRun(22, 2, true, 1, false, 24, 200);
    b = SimRun(22, 2, true, 1, true, 24, 200);
    if (!(a.hash == b.hash && b.made == 0 && b.firstBackOk == 0)) fail("loading screen, tight", b);
    // 4: not tight (floor 40, pre-grow to 40), in play and behind a screen: the key changes nothing; in play ours go back as before
    a = SimRun(22, 2, false, 0, false, 40, 400);
    b = SimRun(22, 2, false, 0, true, 40, 400);
    if (!(a.hash == b.hash && b.ram == 0 && b.ramDeleted == 22)) fail("not tight, play", b);
    a = SimRun(22, 2, false, 1, false, 40, 200);
    b = SimRun(22, 2, false, 1, true, 40, 200);
    if (!(a.hash == b.hash && b.made == 0)) fail("not tight, loading screen", b);
    // 5: none of ours: the key makes nothing while tight
    a = SimRun(0, 2, true, 0, true, 24, 100);
    if (!(a.made == 0 && a.firstBackOk == 0)) fail("tight, none of ours", a);
    g_ram = RamSet{};
    LoadStagingRamSetPages(0);
    g_testRequest = oldReq;
    g_testMode = oldMode;
    g_testMin = oldMin;
    g_testKept = oldKept;
    g_testDone = ~0ull;
    g_testLoading = -2;
    g_tight.store(oldTight);
    g_giveBack.store(oldGive);
    g_pool.store(oldPool);
    return ok;
}

}  // namespace opf

