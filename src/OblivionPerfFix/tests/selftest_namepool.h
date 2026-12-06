// S-103 self-test (2026-12-01), included by selftest.cpp: the shared FName pool scan (core/mem.cpp FNamePoolAt /
// FindFNamePool) on fake memory: a false candidate whose first block pointer is unmapped (the 8 handled access violations
// per launch before), a candidate whose Blocks[] span runs past its region into reserved memory, the real pool after
// them, and a pool whose Blocks[] span crosses into a second readable region of another protection (accepted, as the old
// plain read did). Same answers as the old reads (false, false, the pool, the pool), with no access violation raised on
// this thread; the old reads of cases 1 and 2 are shown to fault.
#pragma once

namespace npool {

static volatile LONG g_avs = 0;
static DWORD g_thread = 0;
static LONG CALLBACK CountAv(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && GetCurrentThreadId() == g_thread)
        InterlockedIncrement(&g_avs);
    return EXCEPTION_CONTINUE_SEARCH;
}

// An old read (what PoolAt did before S-103) at that address: 2 = faulted (caught).
static int OldRead(const uint8_t* b0)
{
    __try {
        return *reinterpret_cast<const volatile uint16_t*>(b0) == 0xFFFF ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 2;
    }
}

static int Run(char* why, size_t cap)
{
    constexpr size_t kPage = 0x1000;
    // [0, 2 pages) committed read/write (the fake .data), [2, 3) reserved only (unmapped), [3, 4) committed (block 0 of the pool)
    uint8_t* const base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4 * kPage, MEM_RESERVE, PAGE_NOACCESS));
    if (!base || !VirtualAlloc(base, 2 * kPage, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc(base + 3 * kPage, kPage, MEM_COMMIT, PAGE_READWRITE)) {
        snprintf(why, cap, "FName pool scan: could not set up the fake memory");
        if (base) VirtualFree(base, 0, MEM_RELEASE);
        return 1;
    }
    uint8_t* const unmapped = base + 2 * kPage + 0x10;
    uint8_t* const block0 = base + 3 * kPage;
    const uint16_t none = 4u << 6;
    memcpy(block0, &none, 2);
    memcpy(block0 + 2, "None", 4);
    auto put = [](uint8_t* at, uint32_t lo, uint32_t hi, const void* const* blocks, int n) {
        const uint64_t q = (static_cast<uint64_t>(hi) << 32) | lo;
        memcpy(at, &q, 8);
        memcpy(at + 8, blocks, 8 * static_cast<size_t>(n));
    };
    // (1) a false candidate as in the game: lo 2, hi even and small, Blocks[0..2] > 0x10000 but unmapped, Blocks[3] = 0
    uint8_t* const falseHit = base + 0x100;
    const void* const bad[4] = {unmapped, unmapped, unmapped, nullptr};
    put(falseHit, 2, 0x100, bad, 4);
    // (2) a candidate at the end of the committed pages: Blocks[0 .. lo + 1] run into the reserved page
    uint8_t* const pastEnd = base + 2 * kPage - 16;
    const uint64_t q2 = (static_cast<uint64_t>(0x200) << 32) | 3;
    memcpy(pastEnd, &q2, 8);
    memcpy(pastEnd + 8, &block0, 8);
    // (3) the real pool (lock word before it): CurrentBlock 1, cursor 0x40, Blocks[0] = block0, Blocks[1] mapped, Blocks[2] = 0
    uint8_t* const pool = base + 0x800;
    const void* const good[3] = {block0, block0 + 0x100, nullptr};
    put(pool + 8, 1, 0x40, good, 3);

    // (4) two readable regions of different protection: the pool's Blocks[] span starts in the read/write page and ends in the
    // read-only one after it (the scanned region ends between them); the old read went straight through: accepted
    uint8_t* const two = static_cast<uint8_t*>(VirtualAlloc(nullptr, 2 * kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    uint8_t* const crossing = two ? two + kPage - 16 : nullptr;  // q in page 0, Blocks[0] in page 0, Blocks[1..2] in page 1
    DWORD oldProt = 0;
    bool twoRegions = false;
    if (two) {
        put(crossing, 1, 0x40, good, 3);
        MEMORY_BASIC_INFORMATION m0{};
        twoRegions = VirtualProtect(two + kPage, kPage, PAGE_READONLY, &oldProt) && VirtualQuery(two, &m0, sizeof m0) &&
                     m0.RegionSize == kPage;
    }

    const int oldFault = OldRead(unmapped);  // case 1: the read the old code made here faults
    const int oldFault2 = OldRead(pastEnd + 8 + 8 * 4);  // case 2: the old code's first read, Blocks[lo + 1], faults
    g_thread = GetCurrentThreadId();
    g_avs = 0;
    void* const veh = AddVectoredExceptionHandler(1, CountAv);
    const bool r1 = FNamePoolAt(falseHit, base + 2 * kPage);
    const bool r2 = FNamePoolAt(pastEnd, base + 2 * kPage);
    const bool r3 = FNamePoolAt(pool + 8, base + 2 * kPage);
    const bool r4 = two && FNamePoolAt(crossing, two + kPage);
    GameModule fake;
    fake.data.begin = base;
    fake.data.end = base + 2 * kPage;
    const uint8_t* const found = FindFNamePool(fake);
    const bool readable = ReadableRange(base, 2 * kPage) && !ReadableRange(base + 2 * kPage - 8, 16) &&
                          !ReadableRange(unmapped, 6) && ReadableRange(block0, 6) && !ReadableRange(nullptr, 8);
    if (veh) RemoveVectoredExceptionHandler(veh);
    const LONG avs = g_avs;
    snprintf(why, cap, "FName pool scan: old reads fault (case 1 %d, case 2 %d), false candidate %d, span past the region %d, "
             "real pool %d, span into a read-only region %d (two regions %d), scan finds the pool %d, readable-range answers %d, "
             "access violations raised %ld",
             oldFault == 2 ? 1 : 0, oldFault2 == 2 ? 1 : 0, r1 ? 1 : 0, r2 ? 1 : 0, r3 ? 1 : 0, r4 ? 1 : 0, twoRegions ? 1 : 0,
             found == pool ? 1 : 0, readable ? 1 : 0, avs);
    VirtualFree(base, 0, MEM_RELEASE);
    if (two) VirtualFree(two, 0, MEM_RELEASE);
    return (oldFault != 2) + (oldFault2 != 2) + r1 + r2 + !r3 + !r4 + !twoRegions + (found != pool) + !readable + (avs != 0) + !veh;
}

}  // namespace npool
