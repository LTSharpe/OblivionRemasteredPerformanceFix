// GpuPoolSpareAhead self-test, included by selftest.cpp: CreateNewPool, its vtable slot, FRHIMemoryPool::Init and
// TryAllocateInternal on the mapped exe; then the hook and the thread's work on fake allocators whose fake CreateNewPool
// builds a pool as FRHIMemoryPool::Init leaves it (index, head block, one free block), with a fake pool vtable; and the game's end
// (the allocator's deleting destructor hook, poolfix) and the quiet wait.
#pragma once

namespace psp {

static int g_destroyCalls = 0, g_deleteCalls = 0, g_createCalls = 0, g_live = 0, g_allocDtorCalls = 0;
static void* g_lastMade = nullptr;      // the last pool FakeCreate built
static void* g_dtorDuringCreate = nullptr;  // FakeCreate deletes this allocator while it makes a pool (the game ending mid-make)
static HANDLE g_createEntered = nullptr, g_createRelease = nullptr;  // FakeCreate signals the first, then waits for the second
static void (*g_duringCreate)() = nullptr;  // spareup: called once while FakeCreate makes a pool (a switch flipped mid-make)
static void* FakeAllocDtor(void* allocator, uint32_t) { ++g_allocDtorCalls; return allocator; }

static void FakeDestroy(void*) { ++g_destroyCalls; }
static void* FakeDelete(void* pool, uint32_t flags)
{
    ++g_deleteCalls;
    if (flags & 1) {
        uint8_t* p = static_cast<uint8_t*>(pool);
        uint8_t** blocks = *reinterpret_cast<uint8_t***>(p + 0x70);
        delete[] blocks[0];
        delete[] blocks;
        delete[] p;
        --g_live;
    }
    return pool;
}
static void* g_vtbl[3] = {reinterpret_cast<void*>(&FakeDelete), nullptr, reinterpret_cast<void*>(&FakeDestroy)};

// as the game's CreateNewPool + FRHIMemoryPool::Init: size = default (dword +8) unless the minimum is larger (power of two)
static void* FakeCreate(void* allocator, uint16_t index, uint32_t minSize, uint32_t type)
{
    ++g_createCalls;
    ++g_live;
    uint32_t size = *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(allocator) + 8);
    if (minSize > size) {
        uint32_t s = 1;
        while (s < minSize) s <<= 1;
        size = s;
    }
    uint8_t* p = new uint8_t[0xE8]();
    uint8_t* fb = new uint8_t[0x30]();
    uint8_t** blocks = new uint8_t*[4]();
    blocks[0] = fb;
    *reinterpret_cast<void***>(p) = g_vtbl;
    *reinterpret_cast<uint16_t*>(p + 0x08) = index;
    *reinterpret_cast<uint64_t*>(p + 0x10) = size;
    *reinterpret_cast<uint32_t*>(p + 0x1C) = type;
    *reinterpret_cast<uint64_t*>(p + 0x28) = size;
    uint8_t* head = p + 0x40;
    *reinterpret_cast<uint32_t*>(head + 0x0C) = 0xFFE00000u | (3u << 16) | index;  // garbage in the unused bits, as Init leaves them
    *reinterpret_cast<uint8_t**>(head + 0x10) = fb;
    *reinterpret_cast<uint8_t**>(head + 0x18) = fb;
    *reinterpret_cast<uint32_t*>(fb + 0x00) = size;
    *reinterpret_cast<uint32_t*>(fb + 0x04) = 0x10000;
    *reinterpret_cast<uint32_t*>(fb + 0x0C) = (1u << 16) | index;
    *reinterpret_cast<uint8_t**>(fb + 0x10) = head;
    *reinterpret_cast<uint8_t**>(fb + 0x18) = head;
    *reinterpret_cast<uint8_t***>(p + 0x70) = blocks;
    *reinterpret_cast<int32_t*>(p + 0x78) = 1;
    *reinterpret_cast<int32_t*>(p + 0x7C) = 4;
    g_lastMade = p;
    if (g_createRelease) {  // the two-thread end test: our "thread" is inside the game's call until the main thread lets it go
        const HANDLE rel = g_createRelease;
        g_createRelease = nullptr;
        SetEvent(g_createEntered);
        WaitForSingleObject(rel, 5000);
    }
    if (g_duringCreate) {
        void (*const f)() = g_duringCreate;
        g_duringCreate = nullptr;
        f();
    }
    if (g_dtorDuringCreate) {
        void* const d = g_dtorDuringCreate;
        g_dtorDuringCreate = nullptr;
        opf::GpuPoolSpareTestDtor(d, 1);
    }
    return p;
}

static bool Indexed(void* pool, uint16_t index)
{
    uint8_t* p = static_cast<uint8_t*>(pool);
    uint8_t* fb = (*reinterpret_cast<uint8_t***>(p + 0x70))[0];
    return *reinterpret_cast<uint16_t*>(p + 0x08) == index && *reinterpret_cast<uint16_t*>(p + 0x4C) == index &&
           *reinterpret_cast<uint16_t*>(fb + 0x0C) == index && ((*reinterpret_cast<uint32_t*>(p + 0x4C) >> 16) & 0xF) == 3 &&
           ((*reinterpret_cast<uint32_t*>(fb + 0x0C) >> 16) & 0xF) == 1;
}
static uint64_t SizeOf(void* pool) { return *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(pool) + 0x10); }

struct FakeAlloc {
    alignas(16) uint8_t b[0x100];
    FakeAlloc(uint32_t defSize, uint32_t heapType)
    {
        memset(b, 0, sizeof b);
        *reinterpret_cast<uint32_t*>(b + 0x08) = defSize;
        *reinterpret_cast<uint32_t*>(b + 0x98) = heapType;
    }
};

static void Drain()
{
    while (opf::GpuPoolSpareTestWork()) {}
}
static DWORD WINAPI DrainThread(void*)
{
    Drain();
    return 0;
}
static DWORD WINAPI ReleaseAfter10ms(void* ev)
{
    Sleep(10);
    SetEvent(static_cast<HANDLE>(ev));
    return 0;
}

inline void PoolSpareSelfTest(const opf::GameModule& game)
{
    using namespace opf;
    constexpr uint32_t M = 1u << 20;
    if (game.timeDateStamp == 0xF19077A4u) {
        uint32_t c = 0, s = 0, v = 0, pi = 0, ta = 0, dt = 0;
        const bool ok = GpuPoolSpareTestDiscover(game, &c, &s, &v, &pi, &ta, &dt);
        const bool want = ok && c == 0x251FAE0 && s == 0x725D268 && v == 0x725D248 && pi == 0x1CBFF90 && ta == 0x1CC1271 && dt == 0x25172A0;
        Check(want, "poolspare: CreateNewPool, its one vtable slot, the pool vtable, FRHIMemoryPool::Init, TryAllocateInternal and the "
                    "allocator's deleting destructor (slot 0) match");
        if (!want) printf("    found %d: create 0x%X slot 0x%X pool vtbl 0x%X init 0x%X try 0x%X dtor 0x%X\n", ok, c, s, v, pi, ta, dt);
    }
    uint64_t taken, made, under, back, noRoom;
    bool broken;
    FakeAlloc a(32 * M, 1), b(32 * M, 1), up(4 * M, 2);
    void* got[48] = {};
    int n = 0;
    GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
    SetGpuPoolSpare(true, 256, 0);  // cap 128 MB

    // 1. first growth: no spare yet -> the game's call; one spare requested, made by the thread's work
    got[n++] = GpuPoolSpareTestCall(a.b, 3, 4096, 1);
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(got[0] && Indexed(got[0], 3) && taken == 0 && under == 1 && GpuPoolSpareTestReady(a.b) == 0 && GpuPoolSpareBytes() == 32 * M,
          "poolspare: the first new pool is the game's own call; one spare (32 MB) requested");
    Drain();
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(made == 1 && GpuPoolSpareTestReady(a.b) == 1, "poolspare: the thread makes the spare with the game's CreateNewPool");

    // 2. next growth: taken from the spare, the game's index where Init puts it
    const int createsBefore = g_createCalls;
    got[n++] = GpuPoolSpareTestCall(a.b, 7, 32 * M, 1);
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(got[1] && got[1] != got[0] && g_createCalls == createsBefore && taken == 1 && under == 1 && Indexed(got[1], 7) &&
              SizeOf(got[1]) == 32 * M,
          "poolspare: the next new pool comes from the spare (no create under the lock), index 7 in pool, head and free block");
    Check(GpuPoolSpareTestReady(a.b) == 0 && GpuPoolSpareBytes() == 32 * M, "poolspare: a new spare is requested after the take");
    Drain();
    Check(GpuPoolSpareTestReady(a.b) == 1, "poolspare: ... and made");

    // 3. a minimum above the default size: the game's call (power-of-two pool), the spare stays
    got[n++] = GpuPoolSpareTestCall(a.b, 8, 40 * M, 1);
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(got[2] && taken == 1 && under == 2 && SizeOf(got[2]) == 64 * M && GpuPoolSpareTestReady(a.b) == 1,
          "poolspare: a pool larger than the default size is the game's call; the spare stays");

    // 4. another resource type: not served by the first type's spare; its own spare
    got[n++] = GpuPoolSpareTestCall(a.b, 9, 4096, 4);
    Drain();
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(got[3] && taken == 1 && GpuPoolSpareTestReady(a.b) == 2 && GpuPoolSpareBytes() == 64 * M,
          "poolspare: another resource type gets its own spare (one per allocator and type)");

    // 5. not video memory: the game's call, no spare
    got[n++] = GpuPoolSpareTestCall(up.b, 1, 4096, 1);
    Drain();
    Check(got[4] && GpuPoolSpareTestReady(up.b) == 0, "poolspare: an upload-heap allocator gets no spare");

    // 6. a lower cap (96 MB budget -> 48 MB of spares): the least recently grown spare goes first
    const int destroyBefore = g_destroyCalls, deleteBefore = g_deleteCalls;
    SetGpuPoolSpare(true, 96, 0);
    Drain();
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(GpuPoolSpareBytes() == 32 * M && GpuPoolSpareTestReady(nullptr) == 1 && back == 1 &&
              g_destroyCalls == destroyBefore + 1 && g_deleteCalls == deleteBefore + 1,
          "poolspare: over a lower cap the oldest spare is given back (Destroy, then the deleting destructor)");
    // 7. b grows: no room -> a's spare (grew longer ago) is given back for b's
    got[n++] = GpuPoolSpareTestCall(b.b, 0, 4096, 1);
    Drain();
    Check(got[5] && GpuPoolSpareTestReady(b.b) == 1 && GpuPoolSpareTestReady(a.b) == 0 && GpuPoolSpareBytes() == 32 * M,
          "poolspare: a request without room gives back the spare of the allocator that grew least recently");
    got[n++] = GpuPoolSpareTestCall(b.b, 2, 4096, 1);
    Check(got[6] && Indexed(got[6], 2), "poolspare: b's next pool comes from its spare");
    Drain();

    // 8. what counts as untouched
    {
        void* t = FakeCreate(a.b, 0x7FFF, 0, 1);
        Check(GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a fresh pool with the sentinel index is untouched");
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(t) + 0x38) = 1;
        Check(!GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a pool with an allocated block is not taken");
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(t) + 0x38) = 0;
        Check(!GpuPoolSpareTestUntouched(t, 64 * M, 1) && !GpuPoolSpareTestUntouched(t, 32 * M, 2),
              "poolspare: another size or resource type is not taken");
        *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(t) + 0x28) = 16 * M;
        Check(!GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a pool with less free space than its size is not taken");
        *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(t) + 0x28) = 32 * M;
        *reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(t) + 0x4C) = 5;
        Check(!GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a head block with another index is not taken");
        *reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(t) + 0x4C) = 0x7FFF;
        *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(t) + 0xD8) = 12;
        Check(!GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a pool with a last-used fence is not taken");
        *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(t) + 0xD8) = 0;
        void** vt = *reinterpret_cast<void***>(t);
        *reinterpret_cast<void***>(t) = nullptr;
        Check(!GpuPoolSpareTestUntouched(t, 32 * M, 1), "poolspare: a pool with another vtable is not taken");
        *reinterpret_cast<void***>(t) = vt;
        FakeDelete(t, 1);
    }

    // 9. off: every spare given back, then the game's call with nothing requested
    SetGpuPoolSpare(false, 96, 0);
    Drain();
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0 && !broken, "poolspare: off gives every spare back");
    got[n++] = GpuPoolSpareTestCall(a.b, 4, 4096, 1);
    Drain();
    Check(got[7] && GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0, "poolspare: off = the game's call, nothing requested");

    // 10. cap 0 (MemoryRelief / video memory tight): nothing requested
    SetGpuPoolSpare(true, 0, 0);
    got[n++] = GpuPoolSpareTestCall(a.b, 5, 4096, 1);
    Drain();
    GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
    Check(got[8] && GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0 && noRoom >= 1,
          "poolspare: with no budget (relief / tight) no spare is made");

    // 11. quiet wait (GpuPoolSpareQuietMs 40): no spare is made within 40 ms of a growth, then it is
    SetGpuPoolSpare(true, 256, 40);
    got[n++] = GpuPoolSpareTestCall(a.b, 6, 4096, 1);
    uint32_t retry = 0;
    const bool moreQuiet = GpuPoolSpareTestWork(&retry);
    Check(got[9] && !moreQuiet && retry >= 1 && retry <= 41 && GpuPoolSpareTestReady(a.b) == 0 && GpuPoolSpareBytes() == 32 * M,
          "poolspare: within the quiet time after a growth the spare waits (requested, not made; the thread wakes after the rest)");
    Sleep(50);
    Drain();
    Check(GpuPoolSpareTestReady(a.b) == 1, "poolspare: ... and is made once no pool was made for the quiet time");
    SetGpuPoolSpare(true, 256, 0);

    // 12. a ready spare that no longer looks as Init left it (review N2): the game's own call, key off, the pool left alone
    {
        void* const spare = g_lastMade;
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(spare) + 0x38) = 1;  // an allocated block
        const int createsBefore2 = g_createCalls;
        uint64_t under0 = 0;
        GpuPoolSpareTestCounts(&taken, &made, &under0, &back, &noRoom, &broken);
        got[n++] = GpuPoolSpareTestCall(a.b, 10, 4096, 1);
        GpuPoolSpareTestCounts(&taken, &made, &under, &back, &noRoom, &broken);
        Check(got[10] && got[10] != spare && g_createCalls == createsBefore2 + 1 && under == under0 + 1 && broken &&
                  GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0,
              "poolspare: a touched spare is not handed out: the game's call, the key off, the slot and its bytes cleared");
        *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(spare) + 0x38) = 0;
        FakeDelete(spare, 1);  // in the game it is leaked (bounded: one)
    }
    Drain();

    // 13. the game's end (review S1): the first allocator deletion stops all game calls of ours; spares die with their allocator
    GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
    SetGpuPoolSpare(true, 256, 0);
    FakeAlloc c(32 * M, 1), d(32 * M, 1);
    got[n++] = GpuPoolSpareTestCall(a.b, 11, 4096, 1);
    got[n++] = GpuPoolSpareTestCall(b.b, 12, 4096, 1);
    Drain();
    {
        const int destroyBefore2 = g_destroyCalls, dtorBefore = g_allocDtorCalls, createsBefore3 = g_createCalls;
        GpuPoolSpareTestBusy(true);  // as if our thread were making a spare (the wait is 50 ms in the self-test)
        const uint64_t t0 = GetTickCount64();
        void* const r = GpuPoolSpareTestDtor(a.b, 1);
        const uint64_t waitedMs = GetTickCount64() - t0;
        Check(r == a.b && g_allocDtorCalls == dtorBefore + 1 && GpuPoolSpareTestEnding() && g_destroyCalls == destroyBefore2 + 1 &&
                  GpuPoolSpareTestReady(a.b) == 0 && GpuPoolSpareTestReady(b.b) == 1 && GpuPoolSpareBytes() == 32 * M && waitedMs >= 30 &&
                  GpuPoolSpareTestEndTimedOut(),
              "poolspare: deleting an allocator waits (bounded) for our thread, destroys its spare, then calls the game's destructor");
        got[n++] = GpuPoolSpareTestCall(b.b, 13, 4096, 1);
        Check(got[n - 1] && g_createCalls == createsBefore3 + 1 && GpuPoolSpareTestReady(b.b) == 1 && !GpuPoolSpareTestWork(),
              "poolspare: after the end every new pool is the game's call, nothing is requested, our thread does nothing");
        const uint64_t t1 = GetTickCount64();
        GpuPoolSpareTestDtor(b.b, 1);  // our thread still "stuck": the run-out wait is latched (review2 F1)
        Check(GetTickCount64() - t1 < 30 && GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0 &&
                  g_destroyCalls == destroyBefore2 + 2 && g_allocDtorCalls == dtorBefore + 2,
              "poolspare: after one run-out wait the next deletions do not wait again; their spares go with them");
        GpuPoolSpareTestBusy(false);
    }
    // 14. the end while our thread makes a spare for another allocator: the spare is parked, and destroyed with its allocator
    GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
    SetGpuPoolSpare(true, 256, 0);
    got[n++] = GpuPoolSpareTestCall(c.b, 0, 4096, 1);
    {
        const int destroyBefore3 = g_destroyCalls;
        g_dtorDuringCreate = d.b;  // d is deleted while c's spare is being made (same thread here: the wait runs out after 50 ms)
        Drain();
        Check(GpuPoolSpareTestEnding() && GpuPoolSpareTestReady(c.b) == 1 && g_destroyCalls == destroyBefore3,
              "poolspare: a spare finished after the end is parked (our thread calls no game code to destroy it)");
        GpuPoolSpareTestDtor(c.b, 1);
        Check(GpuPoolSpareTestReady(nullptr) == 0 && GpuPoolSpareBytes() == 0 && g_destroyCalls == destroyBefore3 + 1,
              "poolspare: ... and destroyed when its allocator is deleted");
    }
    // 15. the normal end (review2 F4), two threads: our thread is inside the game's call for a spare of e; e is deleted on the main
    // thread; our thread leaves its call during the wait (10 ms), parks the spare; the deletion then destroys it, without a time-out
    GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
    GpuPoolSpareTestEndWait(2000);
    SetGpuPoolSpare(true, 256, 0);
    FakeAlloc e(32 * M, 1);
    got[n++] = GpuPoolSpareTestCall(e.b, 0, 4096, 1);
    {
        const int destroyBefore4 = g_destroyCalls, dtorBefore4 = g_allocDtorCalls;
        g_createEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_createRelease = release;
        HANDLE worker = CreateThread(nullptr, 0, &DrainThread, nullptr, 0, nullptr);
        const bool entered = worker && WaitForSingleObject(g_createEntered, 2000) == WAIT_OBJECT_0;
        LARGE_INTEGER qf, q0, q1;  // the tick count moves in steps of up to 16 ms: too coarse for a 10 ms wait
        QueryPerformanceFrequency(&qf);
        QueryPerformanceCounter(&q0);  // before the releasing thread starts: time lost in between must not shorten the wait
        HANDLE releaser = entered ? CreateThread(nullptr, 0, &ReleaseAfter10ms, release, 0, nullptr) : nullptr;
        void* const r = entered && releaser ? GpuPoolSpareTestDtor(e.b, 1) : nullptr;
        QueryPerformanceCounter(&q1);
        const double waitedMs = static_cast<double>(q1.QuadPart - q0.QuadPart) * 1000.0 / static_cast<double>(qf.QuadPart);
        if (!releaser) SetEvent(release);
        if (worker) WaitForSingleObject(worker, 5000);
        if (releaser) WaitForSingleObject(releaser, 5000);
        Check(entered && r == e.b && waitedMs >= 5.0 && waitedMs < 1000.0 && !GpuPoolSpareTestEndTimedOut() &&
                  g_destroyCalls == destroyBefore4 + 1 && g_allocDtorCalls == dtorBefore4 + 1 && GpuPoolSpareTestReady(nullptr) == 0 &&
                  GpuPoolSpareBytes() == 0 && GpuPoolSpareTestEnding(),
              "poolspare: the end while our thread makes a spare: the deletion waits until it leaves the call (no time-out), then "
              "destroys the parked spare with its allocator");
        if (worker) CloseHandle(worker);
        if (releaser) CloseHandle(releaser);
        CloseHandle(release);
        CloseHandle(g_createEntered);
        g_createEntered = nullptr;
        g_createRelease = nullptr;
    }

    // spareup (S-051): the menu spare's big upload pool made ahead on our thread, sized as the game's own call, taken only by a call
    // of the same allocator, type and pool size; requested only when the game may not hold that pool (review S2-1); held until 2 s
    // after the make or the menu run's end, 20 s at most (S3-4); given back with our keeps (S2-4); the switches mid-make (S3-8)
    GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
    SetGpuPoolSpare(true, 256, 0);
    SetGpuPoolSpareUploadAhead(true, false, false);
    GpuPoolSpareTestUpKeep(0, 0);  // UploadMemoryKeep's clean-up as not hooked (the game's 20 frames: always requested)
    {
        FakeAlloc ub(8 * M, 2);
        *reinterpret_cast<uint32_t*>(ub.b + 0x18) = 64 * M;  // MaxAllocationSize
        const uint32_t bytes = 3840u * 2160u * 4u;           // a 4K BGRA8 placeholder: 33,177,600 bytes -> a 32 MB pool
        uint64_t ut = 0, uu = 0, um = 0, ubk = 0;
        const int r0 = GpuPoolSpareUploadAhead(bytes);       // no call of that size seen yet
        got[n++] = GpuPoolSpareTestCall(ub.b, 5, bytes, 1);  // the game's own call (learned)
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(r0 == 2 && got[n - 1] && SizeOf(got[n - 1]) == 32 * M && uu == 1 && ut == 0 && GpuPoolSpareUploadState() == 0,
              "spareup: before a big upload call was seen nothing is requested; the game's call makes its 32 MB pool and is learned");
        // (UploadMemoryKeep's clean-up not hooked here: the game's 20 frames, so the pool may be gone at any menu: requested)
        const int r1 = GpuPoolSpareUploadAhead(bytes), st1 = GpuPoolSpareUploadState();
        const int r1b = GpuPoolSpareUploadAhead(bytes);
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(r1 == 0 && st1 == 1 && r1b == 1 && GpuPoolSpareUploadState() == 2 && um == 1 && GpuPoolSpareBytes() == 0 &&
                  GpuPoolSpareTestUntouched(g_lastMade, 32 * M, 1),
              "spareup: a request is made by the thread's work with the game's minimum size (32 MB, untouched; not in the video spares' bytes)");
        const int cb = g_createCalls;
        got[n++] = GpuPoolSpareTestCall(ub.b, 9, 40u * M, 1);  // another pool size (64 MB): the game's call, ours stays
        got[n++] = GpuPoolSpareTestCall(ub.b, 10, bytes, 4);   // another resource type: the game's call
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(g_createCalls == cb + 2 && ut == 0 && uu == 3 && SizeOf(got[n - 2]) == 64 * M && GpuPoolSpareUploadState() == 2,
              "spareup: a call of another pool size or resource type is the game's own; ours stays");
        GpuPoolSpareTestUpKeep(1, 7);  // from here UploadMemoryKeep's clean-up is hooked: 7 freeing clean-ups so far
        const int cb2 = g_createCalls;
        got[n++] = GpuPoolSpareTestCall(ub.b, 6, bytes + 512, 1);  // the same pool size (a slightly different minimum): ours
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(g_createCalls == cb2 && ut == 1 && got[n - 1] && Indexed(got[n - 1], 6) && SizeOf(got[n - 1]) == 32 * M &&
                  GpuPoolSpareUploadState() == 0,
              "spareup: the next call of that pool size takes ours (no create under the lock), the game's index in pool, head and free block");
        Drain();  // logs the take
        // review S2-1: the game holds that pool now (kept for the session): not requested until a freeing clean-up
        const int r4 = GpuPoolSpareUploadAhead(bytes);
        GpuPoolSpareTestUpKeep(1, 8);  // one clean-up with another lag (a hand-back at a door)
        const int r5 = GpuPoolSpareUploadAhead(bytes);
        Drain();
        Check(r4 == 4 && r5 == 0 && GpuPoolSpareUploadState() == 2,
              "spareup (review S2-1): after the game made or took that pool nothing is requested; after a freeing clean-up it is again");
        // review S3-4: the menu's make issued: held 2 s more, then given back; a pending one is dropped at once
        GpuPoolSpareUploadDone();
        GpuPoolSpareTestUpAge(1500);
        Drain();
        const int stHeld = GpuPoolSpareUploadState();
        const int dBefore = g_destroyCalls;
        GpuPoolSpareTestUpAge(600);
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(stHeld == 2 && GpuPoolSpareUploadState() == 0 && ubk == 1 && g_destroyCalls == dBefore + 1 && um == 2,
              "spareup (review S3-4): after the menu's make a ready one stays 2 s (the render thread's upload), then it is given back");
        GpuPoolSpareUploadAhead(bytes);
        GpuPoolSpareUploadDone();
        const int stDrop = GpuPoolSpareUploadState();
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(stDrop == 0 && um == 2, "spareup (review S3-4): a menu run that ends before ours is made drops the request (nothing made)");
        // no make and no end seen: 20 s at most
        GpuPoolSpareUploadAhead(bytes);
        Drain();
        GpuPoolSpareTestUpAge(19000);
        Drain();
        const int st19 = GpuPoolSpareUploadState();
        GpuPoolSpareTestUpAge(1100);
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(st19 == 2 && GpuPoolSpareUploadState() == 0 && ubk == 2 && um == 3,
              "spareup: a ready upload pool is never held longer than 20 s after its request");
        // review S2-4: our keeps given back (MemoryRelief / LoadPeakKeepsBack): a ready one goes, none is requested
        GpuPoolSpareUploadAhead(bytes);
        Drain();
        SetGpuPoolSpareUploadAhead(true, true, false);
        const int rRelief = GpuPoolSpareUploadAhead(bytes);
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(rRelief == 3 && GpuPoolSpareUploadState() == 0 && ubk == 3,
              "spareup (review S2-4): while our keeps are given back a ready upload pool is given back and none is requested");
        SetGpuPoolSpareUploadAhead(true, false, false);
        // switched off: no request, a ready one given back
        GpuPoolSpareUploadAhead(bytes);
        Drain();
        SetGpuPoolSpareUploadAhead(false, false, false);
        const int r3 = GpuPoolSpareUploadAhead(bytes);
        Drain();
        GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
        Check(r3 == 3 && GpuPoolSpareUploadState() == 0 && ubk == 4,
              "spareup: GpuMenuShotSpareUploadAhead off: nothing requested, a ready one given back");
        // review S3-3: with the switch off the game's big upload pools are neither logged nor wake our thread (no event)
        got[n++] = GpuPoolSpareTestCall(ub.b, 11, bytes, 7);
        Check(!GpuPoolSpareTestWork() && got[n - 1], "spareup (review S3-3): the switch off: the game's big upload call leaves our thread nothing to do");
        // review S3-8: switched off (and our keeps given back) while ours is being made: made, then given back at once
        SetGpuPoolSpareUploadAhead(true, false, false);
        GpuPoolSpareTestUpKeep(0, 0);
        for (int k = 0; k < 2; ++k) {
            const uint64_t back0 = ubk, made0 = um;
            GpuPoolSpareUploadAhead(bytes);
            g_duringCreate = k == 0 ? +[] { SetGpuPoolSpareUploadAhead(false, false, false); } : +[] { SetGpuPoolSpareUploadAhead(true, true, false); };
            Drain();
            GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
            Check(GpuPoolSpareUploadState() == 0 && ubk == back0 + 1 && um == made0,
                  k == 0 ? "spareup (review S3-8): switched off while being made: given back after the make, never ready"
                         : "spareup (review S3-8): keeps given back while being made: given back after the make, never ready");
            SetGpuPoolSpareUploadAhead(true, false, false);
        }
        // spareup2 (S-051): the pool made behind the door's loading screen. Only while UploadMemoryKeep keeps pools for the session;
        // LoadPeakKeepsBack's episode of that screen neither refuses nor gives it back (it gives back a pool made before the screen);
        // no time cap; given back by MemoryRelief, 2 s after a menu make that did not take it, or the next loading screen once 1 s up
        {
            uint64_t back0 = 0, made0 = 0;
            GpuPoolSpareTestUpCounts(&ut, &uu, &made0, &back0);
            GpuPoolSpareTestUpScreen(0, 0);
            const int rNoKeep = GpuPoolSpareUploadBehindScreen(bytes);
            GpuPoolSpareTestUpScreen(0, 1);
            SetGpuPoolSpareUploadAhead(true, false, true);  // LoadPeakKeepsBack's episode (this screen near the budget)
            const int rMenuEp = GpuPoolSpareUploadAhead(bytes);
            const int rScr = GpuPoolSpareUploadBehindScreen(bytes);
            Drain();
            const int stScr = GpuPoolSpareUploadState();
            const uint64_t scrMade = GpuPoolSpareTestUpScreenMade();
            GpuPoolSpareTestUpAge(600000);  // ten minutes later, still in play
            Drain();
            SetGpuPoolSpareUploadAhead(true, false, false);  // the episode over (the screen ended)
            const int rHeld = GpuPoolSpareUploadAhead(bytes);
            Check(rNoKeep == 5 && rMenuEp == 3 && rScr == 0 && stScr == 2 && scrMade == 1 && GpuPoolSpareUploadState() == 2 && rHeld == 1,
                  "spareup2: behind the screen: refused (5) unless UploadMemoryKeep keeps pools for the session; made during the same "
                  "screen's LoadPeakKeepsBack episode (a menu request is refused there); held with no time cap; a menu request finds it held");
            SetGpuPoolSpareUploadAhead(true, false, false);
            GpuPoolSpareTestUpScreen(100, 1);  // the next loading screen, up for 0.1 s
            Drain();
            const int stNext01 = GpuPoolSpareUploadState();
            GpuPoolSpareTestUpScreen(300, 1);
            Drain();
            GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
            Check(stNext01 == 2 && GpuPoolSpareUploadState() == 0 && ubk == back0 + 1,
                  "spareup2 (review S2-2): the next loading screen gives it back once it has been up for 200 ms (not at a flicker)");
            // review S3-4 / S2-2: a request DURING a screen that has been up for 5 s: that screen's LoadPeakKeepsBack episode and drain
            // keep it (it is that screen's own); a later screen in its episode gives it back at once (not after 200 ms)
            {
                GpuPoolSpareTestUpScreen(5000, 1);
                SetGpuPoolSpareUploadAhead(true, false, true);
                const int rIn = GpuPoolSpareUploadBehindScreen(bytes);
                Drain();
                Drain();
                const int stOwn = GpuPoolSpareUploadState();
                GpuPoolSpareTestUpAge(6000);       // the request 6 s ago
                GpuPoolSpareTestUpScreen(50, 1);   // a later screen, up for 50 ms, in its own episode
                Drain();
                const int stLater = GpuPoolSpareUploadState();
                SetGpuPoolSpareUploadAhead(true, false, false);
                GpuPoolSpareTestUpScreen(0, 1);
                Check(rIn == 0 && stOwn == 2 && stLater == 0,
                      "spareup2 (review S2-2 / S3-4): requested during a screen up for 5 s, its own LoadPeakKeepsBack episode keeps it; a "
                      "later screen's episode gives it back at once");
            }
            // review S2-1: a pending screen request is dropped at the fade-in or after 150 ms, never made in play
            {
                uint64_t m0 = 0, m1 = 0;
                GpuPoolSpareTestUpCounts(&ut, &uu, &m0, &ubk);
                GpuPoolSpareUploadBehindScreen(bytes);
                const int sFade = GpuPoolSpareUploadScreenFade(nullptr);
                Drain();
                const int stFade = GpuPoolSpareUploadState();
                GpuPoolSpareUploadBehindScreen(bytes);
                GpuPoolSpareTestUpAge(200);
                Drain();
                const int stLate = GpuPoolSpareUploadState();
                GpuPoolSpareTestUpCounts(&ut, &uu, &m1, &ubk);
                GpuPoolSpareUploadBehindScreen(bytes);
                Drain();
                double before = -1;
                const int sReady = GpuPoolSpareUploadScreenFade(&before);
                const int stAfterFade = GpuPoolSpareUploadState();
                Check(sFade == 1 && stFade == 0 && stLate == 0 && m1 == m0 && sReady == 3 && before >= 0 && stAfterFade == 2,
                      "spareup2 (review S2-1): a screen request still pending at the fade-in, or not made within 150 ms, is dropped "
                      "(never made); a ready one stays through the fade-in");
            }
            // review S1-1: the game thread's watch asks it back; review S3-1: UploadMemoryKeep no longer keeping for the session
            {
                GpuPoolSpareUploadScreenBack();
                Drain();
                const int stBack = GpuPoolSpareUploadState();
                GpuPoolSpareUploadBehindScreen(bytes);
                Drain();
                const int stHeld2 = GpuPoolSpareUploadState();
                GpuPoolSpareTestUpScreen(0, 0);
                Drain();
                const int stNoKeep = GpuPoolSpareUploadState();
                GpuPoolSpareTestUpScreen(0, 1);
                Check(stBack == 0 && stHeld2 == 2 && stNoKeep == 0,
                      "spareup2 (review S1-1 / S3-1): given back when the watch sees the use climb back, and when UploadMemoryKeep "
                      "stops keeping for the session");
            }
            // the game's call of that pool size takes it (no create under the lock)
            GpuPoolSpareTestUpScreen(0, 1);
            GpuPoolSpareUploadBehindScreen(bytes);
            Drain();
            const int cbS = g_createCalls;
            const uint64_t takenS = ut;
            got[n++] = GpuPoolSpareTestCall(ub.b, 12, bytes, 1);  // review4 S3-6: the kind that took ours before (type 1) is asked first, not the newer type 7
            GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
            Check(g_createCalls == cbS && ut == takenS + 1 && SizeOf(got[n - 1]) == 32 * M && GpuPoolSpareUploadState() == 0,
                  "spareup2: the menu make's upload takes the pool made behind the screen (no pool made under the game's lock)");
            Drain();
            // a menu make that did not take it: given back 2 s after
            GpuPoolSpareUploadBehindScreen(bytes);
            Drain();
            GpuPoolSpareUploadDone();
            GpuPoolSpareTestUpAge(1900);
            Drain();
            const int stDone19 = GpuPoolSpareUploadState();
            GpuPoolSpareTestUpAge(200);
            Drain();
            Check(stDone19 == 2 && GpuPoolSpareUploadState() == 0, "spareup2: 2 s after a menu make that did not take it, it is given back");
            // MemoryRelief (RAM short): refused, and a held one goes back
            GpuPoolSpareUploadBehindScreen(bytes);
            Drain();
            SetGpuPoolSpareUploadAhead(true, true, false);
            const int rRel = GpuPoolSpareUploadBehindScreen(bytes);
            Drain();
            const int stRel = GpuPoolSpareUploadState();
            SetGpuPoolSpareUploadAhead(true, false, false);
            // review S2-4 kept: a pool made in a menu goes back at LoadPeakKeepsBack's episode
            GpuPoolSpareUploadAhead(bytes);
            Drain();
            const int stMenu = GpuPoolSpareUploadState();
            SetGpuPoolSpareUploadAhead(true, false, true);
            Drain();
            const int stMenuEp = GpuPoolSpareUploadState();
            SetGpuPoolSpareUploadAhead(true, false, false);
            Check(rRel == 3 && stRel == 0 && stMenu == 2 && stMenuEp == 0,
                  "spareup2: MemoryRelief refuses a screen request and gives a held one back; a pool made in a menu still goes back at "
                  "LoadPeakKeepsBack's episode (review S2-4)");
            // LoadPeakKeepsBack's episode while the screen pool is being made: kept (it belongs to the screen); MemoryRelief: given back
            for (int k = 0; k < 2; ++k) {
                GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
                const uint64_t bk0 = ubk;
                GpuPoolSpareUploadBehindScreen(bytes);
                g_duringCreate = k == 0 ? +[] { SetGpuPoolSpareUploadAhead(true, false, true); } : +[] { SetGpuPoolSpareUploadAhead(true, true, false); };
                Drain();
                GpuPoolSpareTestUpCounts(&ut, &uu, &um, &ubk);
                Check(k == 0 ? GpuPoolSpareUploadState() == 2 : (GpuPoolSpareUploadState() == 0 && ubk == bk0 + 1),
                      k == 0 ? "spareup2: LoadPeakKeepsBack's episode starting while the screen pool is made: kept"
                             : "spareup2: MemoryRelief starting while the screen pool is made: given back after the make");
                SetGpuPoolSpareUploadAhead(true, false, false);
                GpuPoolSpareTestUpAge(5000);
                GpuPoolSpareTestUpScreen(1100, 1);
                Drain();
                GpuPoolSpareTestUpScreen(0, 1);
            }
            g_duringCreate = nullptr;
            GpuPoolSpareTestUpScreen(-1, -1);
        }
        // review S3-2: matched by pool size: 3440x1440 (rows unpadded 19,814,400 B; the game's padded call 19,906,560 B) and 4K alike
        {
            FakeAlloc uw(8 * M, 2);
            *reinterpret_cast<uint32_t*>(uw.b + 0x18) = 64 * M;
            GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
            SetGpuPoolSpare(true, 256, 0);
            SetGpuPoolSpareUploadAhead(true, false, false);
            GpuPoolSpareTestUpKeep(0, 0);  // UploadMemoryKeep's clean-up as not hooked (the game's 20 frames: always requested)
            got[n++] = GpuPoolSpareTestCall(uw.b, 5, 13824u * 1440u, 1);
            const int rw = GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
            Drain();
            const bool readyW = GpuPoolSpareUploadState() == 2 && SizeOf(g_lastMade) == 32 * M;
            GpuPoolSpareUploadDone();
            GpuPoolSpareTestUpAge(2100);
            Drain();
            Check(rw == 0 && readyW && GpuPoolSpareUploadAhead(2560u * 1440u * 4u) == 2 && GpuPoolSpareUploadAhead(1920u * 1080u * 4u) == 2,
                  "spareup (review S3-2): a request is matched by the pool size of a seen call (3440x1440's padded rows match; 1440p's "
                  "16 MB pool does not, nor 1080p, which fits the default 8 MB pool)");
            // firstbuild2 (T5): a load's many calls of another pool size (six minimums, one 16 MB pool) after the 32 MB call keep it learned
            for (uint32_t k = 0; k < 6; ++k) got[n++] = GpuPoolSpareTestCall(uw.b, static_cast<uint16_t>(20 + k), 9u * M + k * 1000u * 1000u, 1);
            const int rKept = GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
            Drain();
            const bool readyK = GpuPoolSpareUploadState() == 2 && SizeOf(g_lastMade) == 32 * M;
            GpuPoolSpareUploadDone();
            GpuPoolSpareTestUpAge(2100);
            Drain();
            Check(rKept == 0 && readyK && GpuPoolSpareUploadState() == 0,
                  "spareup (firstbuild2, T5's first door): six calls of another pool size after a 32 MB call: the 32 MB call stays learned "
                  "(one entry per pool size), the request is made");
            {  // review4 S3-6: ours taken by a type-1 call; then a 32 MB call of another type is newest; the next request still takes
               // the kind that took ours, and that one is handed again
                void* const o1 = got[n++] = GpuPoolSpareTestCall(uw.b, 30, 13824u * 1440u, 1);
                const int r6a = GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
                Drain();
                void* const ours6 = g_lastMade;
                void* const g6 = got[n++] = GpuPoolSpareTestCall(uw.b, 31, 13824u * 1440u, 1);
                GpuPoolSpareUploadDone();
                GpuPoolSpareTestUpAge(2100);
                Drain();
                void* const o2 = got[n++] = GpuPoolSpareTestCall(uw.b, 32, 13824u * 1440u, 2);
                const int r6b = GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
                Drain();
                void* const ours6b = g_lastMade;
                void* const h6 = got[n++] = GpuPoolSpareTestCall(uw.b, 33, 13824u * 1440u, 1);
                GpuPoolSpareUploadDone();
                GpuPoolSpareTestUpAge(2100);
                Drain();
                Check(o1 && o2 && r6a == 0 && g6 && g6 == ours6 && r6b == 0 && h6 == ours6b && GpuPoolSpareUploadState() == 0,
                      "spareup (review4 S3-6): after a type-1 call took ours, a newer same-size call of another type does not change the "
                      "kind asked: the next one is made of type 1 and handed again");
            }
            // review S3-8: a ready one found touched at the take: the game's own call, the switch goes off (broken); left alone
            GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
            Drain();
            void* const touched = g_lastMade;
            *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(touched) + 0x28) = 16 * M;  // its free size changed
            const int cbt = g_createCalls;
            got[n++] = GpuPoolSpareTestCall(uw.b, 6, 13824u * 1440u, 1);
            bool brokenT = false;
            uint64_t a1, a2, a3, a4, a5;
            GpuPoolSpareTestCounts(&a1, &a2, &a3, &a4, &a5, &brokenT);
            Check(g_createCalls == cbt + 1 && got[n - 1] != touched && brokenT && GpuPoolSpareUploadAhead(bytes) == 3,
                  "spareup (review S3-8): a ready upload pool found touched at the take is left alone, the game makes its own, all off");
            FakeDelete(touched, 1);  // the test's own clean-up of the pool left alone
            // review S3-8: the game's end while ours is being made: parked as made (no game call after the end), left as it is
            GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
            SetGpuPoolSpare(true, 256, 0);
            SetGpuPoolSpareUploadAhead(true, false, false);
            GpuPoolSpareTestUpKeep(0, 0);  // UploadMemoryKeep's clean-up as not hooked (the game's 20 frames: always requested)
            FakeAlloc dev(32 * M, 1);
            got[n++] = GpuPoolSpareTestCall(uw.b, 5, 13824u * 1440u, 1);
            GpuPoolSpareUploadAhead(3440u * 1440u * 4u);
            g_dtorDuringCreate = dev.b;  // a device's pool allocator deleted mid-make: the end
            const int dE = g_destroyCalls;
            Drain();
            void* const parked = g_lastMade;
            Check(GpuPoolSpareTestEnding() && GpuPoolSpareUploadState() == 2 && g_destroyCalls == dE && !GpuPoolSpareTestWork(),
                  "spareup (review S3-8): the end while ours is being made: parked, no game call after the end (left as it is)");
            FakeDelete(parked, 1);
        }
        // the allocator deleted with a ready one (defensive: not a vtable call in the game, review S3-1)
        GpuPoolSpareTestSetup(reinterpret_cast<void*>(&FakeCreate), g_vtbl, reinterpret_cast<void*>(&FakeAllocDtor));
        SetGpuPoolSpare(true, 256, 0);
        SetGpuPoolSpareUploadAhead(true, false, false);
        GpuPoolSpareTestUpKeep(0, 0);  // UploadMemoryKeep's clean-up as not hooked (the game's 20 frames: always requested)
        got[n++] = GpuPoolSpareTestCall(ub.b, 5, bytes, 1);
        GpuPoolSpareUploadAhead(bytes);
        Drain();
        const int dBefore2 = g_destroyCalls;
        GpuPoolSpareTestDtor(ub.b, 1);
        Check(GpuPoolSpareUploadState() == 0 && g_destroyCalls == dBefore2 + 1 && GpuPoolSpareUploadAhead(bytes) == 3,
              "spareup (defensive): an upload allocator's deletion through the hook destroys its ready pool; nothing is requested after the end");
    }

    GpuPoolSpareTestEnd();
    for (int i = 0; i < n; ++i)
        if (got[i]) FakeDelete(got[i], 1);
    Check(g_live == 0, "poolspare: every fake pool made was handed out or destroyed (no spare leaked)");
}

}  // namespace psp
