// SaveInflateParallel: a save's compressed data unpacked on several threads, the same bytes (S-085 / S-069).
//
// Picking a save on the Load page (main menu or pause menu) loads that save once to show the "load this save?" box, and Yes
// loads it twice more (build 19115871: Altar's load wrapper exe+0x48C1540). Each load reads the file, then unpacks the
// container's compressed byte array through Unreal's FArchiveLoadCompressedProxy (exe+0xF20870, UE 5.3
// ArchiveLoadCompressedProxy.cpp) with one `Ar << TArray<uint8>` (exe+0xE404D0 at exe+0x48C1730): one proxy Serialize call
// of the whole unpacked size (12-50 MB for 4-7 MB saves). That call unpacks 128 KB block after block on the game
// thread (DecompressMoreData -> FArchive::SerializeCompressedNew exe+0xF28570 -> FCompression::UncompressMemory exe+0xED86F0
// per chunk) and copies each block from the proxy's 128 KB buffer into the array: 17-19 ms of a 29-33 ms load with a 7.2 MB
// save (ClickLoadProbe, 2026-12-08), about two thirds of it on the "load this save?" frame and twice that at Yes.
//
// The blocks are independent: each one is a header (tag, chunk size, in the v2 header the saves use a compressor byte,
// summary sizes, one {compressed, uncompressed} size pair per chunk) followed by its chunks, and each chunk is unpacked by itself. So when the proxy is asked for at least 1 MB
// on the game thread, the fix reads the block headers ahead from the compressed array (the bytes SerializeCompressedNew would
// read), then unpacks every block on the helper threads and the game thread together with the game's own UncompressMemory,
// each block straight into its place in the destination; the last block goes into a buffer of ours and, like the game's,
// into the proxy's 128 KB buffer, of which the caller gets only the part it asked for. Then the proxy is left exactly as the
// game's loop leaves it: the read position in the compressed array after the last block, the 128 KB buffer holding what the
// game's loop leaves in it (the last block, and past its end what earlier blocks left), its cursor and end, the count of bytes
// read. The destination gets the same bytes (a chunk is unpacked by the same function from the same bytes with the same
// sizes and format, only into a different place), so the save the game builds from them is the same.
// Anything unusual goes to the game's function before anything is changed: the proxy reading from its array (the nested reads
// of SerializeCompressedNew), an error already set, a null destination (a Seek), less than 1 MB, more than 2 GB, old-style
// format flags, a byte-swapped header, a v2 header naming another compressor than Oodle, sizes the game would reject (it would stop with a fatal error) or that reach
// past the array, an empty block, a fast-path read buffer on the proxy, a call on any thread but the game thread, a second
// call while one runs. If a chunk fails to unpack, the game's function is run on the untouched proxy (the destination then
// holds the game's bytes up to where the game stops; past that only unpacked bytes of later blocks instead of the array's
// uninitialised memory, which nothing reads).
// Second part, the same key: after the unpack, the game reads the save object from the unpacked bytes with an FMemoryReader;
// SaveBytesBulkRead reads each of its byte arrays (2-14 MB each, ~33 MB in all for a 6 MB save) with one
// FMemoryReader::Serialize (exe+0xD8BC40): one memcpy into the freshly allocated array, ~11 ms of the click with the page
// faults of the new memory. Inside SaveBytesBulkRead's read only (SaveReaderCopyBegin / End, game thread), a reader read of
// >= 1 MB does what FMemoryReader::Serialize does (the error test, Offset + Num against TotalSize(), the same source address
// with the same int32 index, Offset += Num; out of range = the game's function, which sets the error) but the memcpy is
// split into 256 KB pieces copied by the helper threads and the game thread; the same bytes land in the same place. The
// reader's vtable slot is pointed at the hook the first time such an archive is seen, only if it holds a function with
// exactly the game's FMemoryReader::Serialize code (the byte pattern below); outside that scope the hook calls it unchanged.
// Installed only while the game starts (the proxy's Serialize found in its vtable, SerializeCompressedNew's chunk loop and
// UncompressMemory found by byte patterns, or nothing is written); then live: 0 = the game's way.
#include "common.h"

#include <atomic>
#include <cstring>
#include <vector>

namespace opf {
namespace {

// FArchiveLoadCompressedProxy::Serialize (exe+0xF27B90): the from-array branch, the copy loop and the inlined DecompressMoreData
// up to its SerializeCompressedNew call (pins every field offset below).
constexpr char kSerializePattern[] =
    "40 53 55 56 48 83 EC 40 80 B9 B8 00 00 00 00 49 8B F0 48 8B EA 48 8B D9 74 27 48 8B 81 90 00 00 00 48 63 91 98 00 00 00 "
    "48 8B CD 48 03 10 E8 ?? ?? ?? ?? 01 B3 98 00 00 00 48 83 C4 40 5E 5D 5B C3 48 85 F6 0F 84 ?? ?? ?? ?? 4C 89 74 24 70 45 33 "
    "F6 48 89 7C 24 68 66 0F 1F 84 00 00 00 00 00 8B 83 A8 00 00 00 2B 83 B0 00 00 00 3B F0 0F 4C C6 85 C0 74 30 48 63 F8 48 85 "
    "ED 74 15 48 8B 93 B0 00 00 00 4C 8B C7 48 8B CD E8 ?? ?? ?? ?? 48 03 EF 48 01 BB B0 00 00 00 48 2B F7 48 01 BB C0 00 00 00 "
    "EB ?? F6 43 29 02 48 8B 8B A0 00 00 00 75 ?? 48 8D 44 24 60 C6 83 B8 00 00 00 01 48 89 44 24 38 48 8B D1 8B 83 D0 00 00 00 "
    "41 B8 00 00 02 00 44 88 74 24 30 48 8B CB 89 44 24 28 48 8B 83 C8 00 00 00 4C 8B C8 4C 89 74 24 60 48 89 44 24 20 E8";
// The proxy's constructor (exe+0xF20870): sets ArIsLoading etc., stores its vtable and the fields above.
constexpr char kCtorPattern[] =
    "41 80 4E 29 01 48 8D 05 ?? ?? ?? ?? 41 80 4E 28 21 33 D2 49 89 06 B9 00 00 02 00 33 C0 49 89 BE 90 00 00 00 49 89 86 C0 00 "
    "00 00 41 89 86 98 00 00 00 49 89 9E C8 00 00 00 41 89 B6 D0 00 00 00";
constexpr size_t kCtorLea = 5;
// SerializeCompressedNew's chunk loop: Serialize(CompressedBuffer, Chunk.CompressedSize) through the vtable, the error test,
// then UncompressMemory(Format, Dest, (int32)Chunk.UncompressedSize, CompressedBuffer, (int32)Chunk.CompressedSize, 0, 0).
constexpr char kChunkLoop[] =
    "41 FF 91 70 01 00 00 F6 47 29 02 0F 85 ?? ?? ?? ?? 8B 03 4D 8B CC 44 8B 43 08 48 8B 55 ?? 48 8B 4D ?? 89 74 24 30 89 74 24 "
    "28 89 44 24 20 E8 ?? ?? ?? ?? 84 C0";
constexpr size_t kChunkLoopCall = 46;
constexpr size_t kScnSearch = 0x800;  // the chunk loop lies within this many bytes of SerializeCompressedNew's start
// v1 header handling in SerializeCompressedNew: mov esi,PACKAGE_FILE_TAG and the 128 KB default chunk size; the
// deprecated-flags test (test dl,0Fh)
constexpr char kTagMove[] = "BE C1 83 2A 9E";
constexpr char kChunkDefault[] = "BB 00 00 02 00";
constexpr char kFlagsTest[] = "F6 C2 0F";
// v2 header: SerializeCompressedNew compares the tag with ARCHIVE_V2_HEADER_TAG (and its byte-swapped form), then calls
// FCompressionUtil::SerializeCompressorName(Ar, Format) (rdx = &Format, setne r14b = bWasByteSwapped):
constexpr char kV2Compare[] = "48 B9 C1 83 2A 9E 22 22 22 22 48 3B C1 74 ?? 48 BA 22 22 22 22 9E 2A 83 C1 48 3B C2 74";
constexpr char kV2NameCall[] = "48 3B C1 48 8D 55 ?? 48 8B CF 41 0F 95 C6 E8";
// SerializeCompressorName: the byte read, `switch (CompressorNum)` over 0..5 through a jump table of image-relative entries
constexpr char kNameSwitch[] = "0F B6 45 20 83 F8 05 0F 87 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 8B 8C 82";
constexpr size_t kNameSearch = 0x100;
// case 2 (Oodle) and case 3 (Zlib): Format = FName(EName NAME_Oodle 0x105 / NAME_Zlib 0x101) through the same FName constructor
constexpr char kCaseOodle[] = "BA 05 01 00 00 48 8D 4D 30 E8";
constexpr char kCaseZlib[] = "BA 01 01 00 00 48 8D 4D 30 E8";
constexpr uint32_t kOodleEName = 0x105;
constexpr uint8_t kOodleByte = 2;
// FMemoryReader::Serialize (exe+0xD8BC40, UE 5.3 MemoryReader.h): Num 0 / error -> nothing; Offset (+0x90) + Num > TotalSize()
// (vtable +0x30) -> error (exe+0xF29B60); else memcpy(Data, &(*Bytes)[(int32)Offset], Num) (Bytes = +0x98), Offset += Num.
constexpr char kReaderPattern[] =
    "4D 85 C0 74 ?? 48 89 5C 24 10 48 89 6C 24 18 57 48 83 EC 20 F6 41 29 02 49 8B F8 48 8B EA 48 8B D9 75 ?? 48 8B 01 48 89 74 "
    "24 30 48 8B B1 90 00 00 00 FF 50 30 48 8D 0C 3E 48 3B C8 7F ?? 48 8B 83 98 00 00 00 4C 8B C7 48 63 D6 48 8B CD 48 03 10 E8 "
    "?? ?? ?? ?? 48 01 BB 90 00 00 00 EB ?? 48 8B CB E8";
constexpr size_t kReaderOffset = 0x90, kReaderBytes = 0x98, kTotalSizeSlot = 0x30 / 8;
constexpr int64_t kCopyPiece = 256 * 1024;

constexpr size_t kSerializeSlot = 0x170 / 8;  // FArchive::Serialize(void*, int64)
// proxy fields (pinned by the patterns)
constexpr size_t kFpLb = 0x08;        // FArchive::ActiveFPLB (FFastPathLoadBuffer*: Start, End, Original)
constexpr size_t kArFlags29 = 0x29;   // bit 1: ArIsError
constexpr size_t kData = 0x90;        // const TArray<uint8>& CompressedData (pointer)
constexpr size_t kIndex = 0x98;       // int32 CurrentIndex
constexpr size_t kTmpStart = 0xA0, kTmpEnd = 0xA8, kTmp = 0xB0;
constexpr size_t kFromArray = 0xB8;   // bool bShouldSerializeFromArray
constexpr size_t kRaw = 0xC0;         // int64 RawBytesSerialized
constexpr size_t kFormat = 0xC8;      // FName CompressionFormat
constexpr size_t kFlags = 0xD0;       // ECompressionFlags
constexpr int64_t kBlock = 0x20000;   // LOADING_COMPRESSION_CHUNK_SIZE: the proxy's buffer and the Length of each block read
constexpr uint64_t kTag = 0x9E2A83C1;  // PACKAGE_FILE_TAG (v1, not swapped)
constexpr uint64_t kTagV2 = 0x222222229E2A83C1ull;  // ARCHIVE_V2_HEADER_TAG (not swapped)
constexpr int64_t kMinBytes = 1 << 20;
constexpr int kMaxBlocks = 1 << 15;   // 4 GB of 128 KB blocks; more goes to the game

using SerializeFn = void (*)(void* ar, void* data, int64_t count);
using UncompressFn = bool (*)(uint64_t format, void* dst, int32_t usize, const void* src, int32_t csize, int32_t flags, int32_t data);
using FNameFromENameFn = void* (*)(void* out, uint32_t ename);  // FName::FName(EName), returns out

SerializeFn g_orig = nullptr;
UncompressFn g_uncompress = nullptr;
void** g_slot = nullptr;
bool g_installed = false;
std::atomic<int> g_mode{0};
std::atomic<bool> g_broken{false};
std::atomic<bool> g_timers{false};
std::atomic<uint32_t> g_gt{0};  // the game thread (the start-up thread); 0 = any (self-test)
FNameFromENameFn g_fnameFromEName = nullptr;
std::atomic<uint64_t> g_oodle{0};  // the FName SerializeCompressorName gives for byte 2 (made on the first big read); 0 = not yet

struct ScriptArray {
    uint8_t* data;
    int32_t num, max;
};
struct Chunk {
    int64_t src;
    int32_t c, u;
};
struct Block {
    int64_t dstOff;  // where its bytes go in the destination (the last block: into our buffer)
    int32_t u, first, count;  // uncompressed size, its chunks
    uint64_t format;  // what SerializeCompressedNew passes to UncompressMemory for this block
};
struct Plan {
    std::vector<Chunk> chunks;
    std::vector<Block> blocks;
    int64_t lead = 0;      // bytes the proxy's buffer still held (copied first, as the game does)
    int64_t endIndex = 0;  // CurrentIndex after the last block
    int64_t lastUsed = 0;  // bytes of the last block that go to the destination
};

// one job at a time; the caller works on it too
Plan g_plan;  // used only while g_busy is held
std::vector<uint8_t> g_last;  // the last block (kBlock bytes)
std::atomic<bool> g_busy{false};
std::atomic<uint64_t> g_claim{0};  // generation (bits 32-63) | next block (bits 0-31)
std::atomic<int> g_done{0};
std::atomic<int> g_failed{0};
WaitGate g_doneGate;
HANDLE g_wake = nullptr;
int g_helpers = 0;
uint8_t* g_jobDst = nullptr;
const uint8_t* g_jobSrc = nullptr;
int g_jobBlocks = 0;
uint32_t g_jobGen = 0;
int g_jobKind = 0;  // 0 unpack g_plan's blocks, 1 copy g_jobN bytes from g_jobSrc to g_jobDst in kCopyPiece pieces
int64_t g_jobN = 0;
// part 2
using ReaderFn = void (*)(void* ar, void* data, int64_t count);
using TotalSizeFn = int64_t (*)(void* ar);
struct ReaderVt {
    void* vtable;
    ReaderFn orig;
};
ReaderVt g_readerVts[8];
std::atomic<int> g_numReaderVts{0};
thread_local void* t_copyAr = nullptr;
std::atomic<uint64_t> s_copies{0}, s_copyBytes{0}, s_copyTicks{0};

std::atomic<uint64_t> s_calls{0}, s_bytes{0}, s_ticks{0}, s_blocks{0}, s_game{0}, s_gameBytes{0}, s_fail{0}, s_busy{0},
    s_verified{0}, s_different{0};

uint64_t Ticks()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
double Ms(uint64_t ticks)
{
    static const double f = [] {
        LARGE_INTEGER q;
        QueryPerformanceFrequency(&q);
        return static_cast<double>(q.QuadPart);
    }();
    return static_cast<double>(ticks) * 1000.0 / f;
}

template <class T> T& At(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }
int64_t Rd64(const uint8_t* p)
{
    int64_t v;
    memcpy(&v, p, 8);
    return v;
}

// Reads the block headers SerializeCompressedNew would read for `need` more bytes after the proxy's buffer is used up.
// false = something the fix leaves to the game.
bool MakePlan(void* ar, int64_t count, Plan& plan)
{
    plan.chunks.clear();
    plan.blocks.clear();
    const auto* arr = At<const ScriptArray*>(ar, kData);
    if (!arr || !arr->data || arr->num < 0) return false;
    const uint8_t* const data = arr->data;
    const int64_t n = arr->num;
    const uint8_t* const tmp = At<uint8_t*>(ar, kTmp);
    const uint8_t* const tmpEnd = At<uint8_t*>(ar, kTmpEnd);
    const uint8_t* const tmpStart = At<uint8_t*>(ar, kTmpStart);
    if (!tmpStart || tmp < tmpStart || tmpEnd < tmp || tmpEnd > tmpStart + kBlock) return false;
    const int64_t avail = tmpEnd - tmp;
    plan.lead = avail < count ? avail : count;
    int64_t need = count - plan.lead;
    if (need <= 0) return false;
    int64_t pos = At<int32_t>(ar, kIndex);
    if (pos < 0 || pos > n) return false;
    int64_t dstOff = plan.lead;
    while (need > 0) {
        if (static_cast<int>(plan.blocks.size()) >= kMaxBlocks || pos + 32 > n) return false;
        const uint8_t* h = data + pos;
        // v1 (format = the proxy's; the old-style flags that would change it are refused in Eligible) or v2 with the Oodle byte
        // (format = what SerializeCompressorName gives for it); anything else (swapped, other compressors) to the game
        const uint64_t tag = static_cast<uint64_t>(Rd64(h));
        uint64_t format = 0;
        int64_t hdr = 32;
        if (tag == kTag) {
            format = At<uint64_t>(ar, kFormat);
        } else if (tag == kTagV2) {
            if (pos + 33 > n || h[16] != kOodleByte) return false;
            format = g_oodle.load(std::memory_order_relaxed);
            if (!format) return false;
            hdr = 33;
        } else {
            return false;
        }
        int64_t chunkSize = Rd64(h + 8);
        if (static_cast<uint64_t>(chunkSize) == kTag) chunkSize = kBlock;
        if (chunkSize <= 0 || chunkSize >= 0x7FFFFFFF) return false;
        const int64_t sumC = Rd64(h + hdr - 16), sumU = Rd64(h + hdr - 8);
        if (static_cast<uint64_t>(sumC) > 0x3FFFFFFFFFFFFFFFull || static_cast<uint64_t>(sumU) > 0x3FFFFFFFFFFFFFFFull) return false;
        if (sumU <= 0 || sumU > kBlock) return false;  // empty: the game sets an error; larger: fatal
        pos += hdr;
        const int64_t nChunks = (sumU + chunkSize - 1) / chunkSize;
        if (pos + 16 * nChunks > n) return false;
        Block b{dstOff, static_cast<int32_t>(sumU), static_cast<int32_t>(plan.chunks.size()), static_cast<int32_t>(nChunks), format};
        int64_t totC = 0, totU = 0;
        for (int64_t k = 0; k < nChunks; ++k) {
            const int64_t c = Rd64(data + pos), u = Rd64(data + pos + 8);
            pos += 16;
            if (c < 0 || u < 0 || c > n || u > kBlock) return false;
            totC += c;
            totU += u;
            plan.chunks.push_back({0, static_cast<int32_t>(c), static_cast<int32_t>(u)});
        }
        if (totC != sumC || totU != sumU) return false;
        for (int32_t k = 0; k < b.count; ++k) {
            Chunk& ch = plan.chunks[static_cast<size_t>(b.first + k)];
            if (pos + ch.c > n) return false;
            ch.src = pos;
            pos += ch.c;
        }
        plan.blocks.push_back(b);
        dstOff += sumU;
        need -= sumU < need ? sumU : need;
    }
    if (plan.blocks.size() < 2) return false;
    plan.endIndex = pos;
    const Block& last = plan.blocks.back();
    plan.lastUsed = count - last.dstOff;  // <= last.u
    return true;
}

// Unpacks block i of the current job (the last one into g_last).
bool RunBlock(int i)
{
    if (g_jobKind == 1) {
        const int64_t at = static_cast<int64_t>(i) * kCopyPiece;
        const int64_t len = g_jobN - at < kCopyPiece ? g_jobN - at : kCopyPiece;
        memcpy(g_jobDst + at, g_jobSrc + at, static_cast<size_t>(len));
        return true;
    }
    const Block& b = g_plan.blocks[static_cast<size_t>(i)];
    const bool last = i == g_jobBlocks - 1;
    uint8_t* base = last ? g_last.data() : g_jobDst + b.dstOff;
    for (int32_t k = 0; k < b.count; ++k) {
        const Chunk& ch = g_plan.chunks[static_cast<size_t>(b.first + k)];
        if (!g_uncompress(b.format, base, ch.u, g_jobSrc + ch.src, ch.c, 0, 0)) return false;
        base += ch.u;
    }
    return true;
}

bool ClaimAndRun(uint32_t gen)
{
    for (;;) {
        uint64_t c = g_claim.load(std::memory_order_acquire);
        if (static_cast<uint32_t>(c >> 32) != gen) return false;
        const uint32_t next = static_cast<uint32_t>(c & 0xFFFFFFFFu);  // 0xFFFFFFFF = the job is closed
        if (next >= static_cast<uint32_t>(g_jobBlocks)) return false;
        if (!g_claim.compare_exchange_weak(c, c + 1, std::memory_order_acq_rel)) continue;
        if (!RunBlock(static_cast<int>(next))) g_failed.fetch_add(1, std::memory_order_relaxed);
        g_done.fetch_add(1, std::memory_order_release);
        WakeWord(g_done, g_doneGate);
        return true;
    }
}

DWORD WINAPI HelperMain(void*)
{
    for (;;) {
        WaitForSingleObject(g_wake, INFINITE);
        const uint32_t gen = static_cast<uint32_t>(g_claim.load(std::memory_order_acquire) >> 32);
        while (ClaimAndRun(gen)) {
        }
    }
}

bool StartPool()
{
    if (g_wake) return g_helpers > 0;
    int n = static_cast<int>(UsableLogicalProcessors()) / 2 - 1;  // 16 hardware threads -> 7 helpers + the game thread
    n = n < 1 ? 1 : n > 7 ? 7 : n;
    g_wake = CreateSemaphoreW(nullptr, 0, 1 << 20, nullptr);
    if (!g_wake) return false;
    for (int i = 0; i < n; ++i) {
        HANDLE h = CreateThread(nullptr, 256 * 1024, HelperMain, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) break;
        wchar_t name[40];
        swprintf_s(name, L"OblivionPerfFix inflate %d", i + 1);
        DescribeThread(h, name);
        CloseHandle(h);
        ++g_helpers;
    }
    g_last.resize(static_cast<size_t>(kBlock));
    return g_helpers > 0;
}

// Unpacks all blocks of g_plan (dst = the destination); true when every chunk unpacked.
bool RunJob(uint8_t* dst, const uint8_t* src, int kind = 0, int64_t n = 0)
{
    g_jobDst = dst;
    g_jobSrc = src;
    g_jobKind = kind;
    g_jobN = n;
    g_jobBlocks = kind == 1 ? static_cast<int>((n + kCopyPiece - 1) / kCopyPiece) : static_cast<int>(g_plan.blocks.size());
    g_done.store(0, std::memory_order_relaxed);
    g_failed.store(0, std::memory_order_relaxed);
    const uint32_t gen = ++g_jobGen;
    g_claim.store(static_cast<uint64_t>(gen) << 32, std::memory_order_release);
    const int wake = g_jobBlocks - 1 < g_helpers ? g_jobBlocks - 1 : g_helpers;
    if (wake > 0) ReleaseSemaphore(g_wake, wake, nullptr);
    while (ClaimAndRun(gen)) {
    }
    const int blocks = g_jobBlocks;
    WaitWord(g_done, g_doneGate, [blocks](int d) { return d >= blocks; });
    // close the generation so a late helper finds nothing to claim
    g_claim.store(static_cast<uint64_t>(gen) << 32 | 0xFFFFFFFFu, std::memory_order_release);
    return g_failed.load(std::memory_order_relaxed) == 0;
}

// The proxy's 128 KB buffer as the game's loop leaves it: [0, last.u) the last block, beyond that what the latest earlier
// block (of this call, all in the destination) with a larger size wrote, beyond that what was there.
void FillBuffer(uint8_t* buf, const uint8_t* dst)
{
    const Block& last = g_plan.blocks.back();
    memcpy(buf, g_last.data(), static_cast<size_t>(last.u));
    int64_t covered = last.u;
    for (size_t i = g_plan.blocks.size() - 1; i-- > 0 && covered < kBlock;) {
        const Block& b = g_plan.blocks[i];
        if (b.u > covered) {
            memcpy(buf + covered, dst + b.dstOff + covered, static_cast<size_t>(b.u - covered));
            covered = b.u;
        }
    }
}

// Writes the job's results: the destination's last part, the proxy's buffer and fields.
void Commit(void* ar, uint8_t* dst, int64_t count)
{
    const Block& last = g_plan.blocks.back();
    memcpy(dst + last.dstOff, g_last.data(), static_cast<size_t>(g_plan.lastUsed));
    uint8_t* const start = At<uint8_t*>(ar, kTmpStart);
    FillBuffer(start, dst);
    At<int32_t>(ar, kIndex) = static_cast<int32_t>(g_plan.endIndex);
    At<uint8_t*>(ar, kTmp) = start + g_plan.lastUsed;
    At<uint8_t*>(ar, kTmpEnd) = start + last.u;
    At<int64_t>(ar, kRaw) += count;
}

bool Eligible(void* ar, void* data, int64_t count)
{
    if (!data || count < kMinBytes || count > 0x7FFFFFFF) return false;
    if (At<uint8_t>(ar, kArFlags29) & 2) return false;  // error set
    if (At<uint32_t>(ar, kFlags) & 0xF) return false;   // old-style format flags pick another format
    const uint32_t gt = g_gt.load(std::memory_order_relaxed);
    if (gt && GetCurrentThreadId() != gt) return false;
    const auto* fplb = At<uint8_t* const*>(ar, kFpLb);
    if (fplb && fplb[0] != fplb[1]) return false;  // a fast-path buffer would feed the header reads instead of the array
    return true;
}

void SerializeHook(void* ar, void* data, int64_t count)
{
    if (At<uint8_t>(ar, kFromArray) || g_broken.load(std::memory_order_relaxed)) return g_orig(ar, data, count);
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!mode || !Eligible(ar, data, count)) return g_orig(ar, data, count);
    bool expected = false;
    if (!g_helpers || !g_busy.compare_exchange_strong(expected, true, std::memory_order_acquire)) {
        s_busy.fetch_add(1, std::memory_order_relaxed);
        return g_orig(ar, data, count);
    }
    const uint64_t t0 = Ticks();
    if (!g_oodle.load(std::memory_order_relaxed) && g_fnameFromEName) {
        uint64_t name = 0;  // FName {ComparisonIndex, Number}, as SerializeCompressorName stores it
        const auto* made = static_cast<const uint32_t*>(g_fnameFromEName(&name, kOodleEName));
        g_oodle = made ? static_cast<uint64_t>(*made) : 0;
    }
    if (!MakePlan(ar, count, g_plan)) {
        g_busy.store(false, std::memory_order_release);
        s_game.fetch_add(1, std::memory_order_relaxed);
        s_gameBytes.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
        g_orig(ar, data, count);
        if (g_timers.load(std::memory_order_relaxed))
            Log("[inflate] n=%lld %.2f ms path=game (headers not taken)", static_cast<long long>(count), Ms(Ticks() - t0));
        return;
    }
    auto* const dst = static_cast<uint8_t*>(data);
    const uint8_t* const src = At<const ScriptArray*>(ar, kData)->data;
    const uint8_t* const tmp = At<uint8_t*>(ar, kTmp);
    memcpy(dst, tmp, static_cast<size_t>(g_plan.lead));  // what the proxy's buffer still held, first (as the game)
    if (!RunJob(dst, src)) {
        g_busy.store(false, std::memory_order_release);
        s_fail.fetch_add(1, std::memory_order_relaxed);
        Log("[inflate] a chunk did not unpack (n=%lld): the game's function reads it", static_cast<long long>(count));
        return g_orig(ar, data, count);
    }
    Commit(ar, dst, count);
    const size_t blocks = g_plan.blocks.size();
    g_busy.store(false, std::memory_order_release);
    const uint64_t dt = Ticks() - t0;
    s_calls.fetch_add(1, std::memory_order_relaxed);
    s_bytes.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
    s_ticks.fetch_add(dt, std::memory_order_relaxed);
    s_blocks.fetch_add(blocks, std::memory_order_relaxed);
    if (g_timers.load(std::memory_order_relaxed))
        Log("[inflate] n=%lld %.2f ms blocks %zu path=parallel (%d helpers)", static_cast<long long>(count), Ms(dt), blocks, g_helpers);
}

ReaderFn ReaderOrig(void* ar)
{
    void* const vt = *static_cast<void**>(ar);
    const int n = g_numReaderVts.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g_readerVts[i].vtable == vt) return g_readerVts[i].orig;
    return nullptr;
}

// FMemoryReader::Serialize, with a big copy of SaveBytesBulkRead's read split over the helper threads (see the file's head).
void ReaderHook(void* ar, void* data, int64_t count)
{
    const ReaderFn orig = ReaderOrig(ar);
    if (ar != t_copyAr || count < kMinBytes || !data || !g_mode.load(std::memory_order_relaxed) || g_broken.load(std::memory_order_relaxed) ||
        (At<uint8_t>(ar, kArFlags29) & 2))
        return orig(ar, data, count);
    const int64_t offset = At<int64_t>(ar, kReaderOffset);
    const int64_t total = reinterpret_cast<TotalSizeFn>((*static_cast<void***>(ar))[kTotalSizeSlot])(ar);
    if (offset + count > total) return orig(ar, data, count);  // the game's error path (TotalSize is a plain read of sizes)
    const uint8_t* const src = At<uint8_t*>(At<void*>(ar, kReaderBytes), 0) + static_cast<int64_t>(static_cast<int32_t>(offset));
    bool expected = false;
    if (!g_helpers || !g_busy.compare_exchange_strong(expected, true, std::memory_order_acquire)) {
        s_busy.fetch_add(1, std::memory_order_relaxed);
        return orig(ar, data, count);
    }
    const uint64_t t0 = Ticks();
    RunJob(static_cast<uint8_t*>(data), src, 1, count);
    g_busy.store(false, std::memory_order_release);
    At<int64_t>(ar, kReaderOffset) = offset + count;
    s_copies.fetch_add(1, std::memory_order_relaxed);
    s_copyBytes.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
    s_copyTicks.fetch_add(Ticks() - t0, std::memory_order_relaxed);
}


void Hook(void* ar, void* data, int64_t count)
{
    SerializeHook(ar, data, count);
}

bool Fail(const char* why)
{
    Log("[inflate] %s: SaveInflateParallel unavailable", why);
    return false;
}

}  // namespace

// The sites (also on the mapped exe for the self-test): the proxy's vtable slot (checked to hold Serialize), UncompressMemory.
bool SaveInflateFind(const GameModule& game, void*** slotOut, void** serializeOut, void** uncompressOut, void** fnameOut)
{
    const std::vector<uint8_t*> ser = FindAll(game.text, ParsePattern(kSerializePattern));
    if (ser.size() != 1) {
        Log("[inflate] the proxy's Serialize found %zu times (expected 1)", ser.size());
        return false;
    }
    const Pattern sp = ParsePattern(kSerializePattern);
    uint8_t* const scn = RipTarget(ser[0] + sp.size() - 1, 1, 5);
    if (!game.text.Contains(scn) || !game.text.Contains(scn + kScnSearch)) {
        Log("[inflate] SerializeCompressedNew is not in the code");
        return false;
    }
    const Pattern loop = ParsePattern(kChunkLoop);
    uint8_t* site = nullptr;
    int sites = 0;
    for (uint8_t* p = scn; p + loop.size() < scn + kScnSearch; ++p)
        if (MatchesAt(p, loop)) {
            site = p;
            ++sites;
        }
    if (sites != 1) {
        Log("[inflate] SerializeCompressedNew's chunk loop found %d times (expected 1)", sites);
        return false;
    }
    const Pattern tag = ParsePattern(kTagMove), def = ParsePattern(kChunkDefault), fl = ParsePattern(kFlagsTest);
    bool hasTag = false, hasDef = false, hasFlags = false;
    for (uint8_t* p = scn; p < site; ++p) {
        hasTag |= MatchesAt(p, tag);
        hasDef |= MatchesAt(p, def);
        hasFlags |= MatchesAt(p, fl);
    }
    if (!hasTag || !hasDef || !hasFlags) {
        Log("[inflate] SerializeCompressedNew's v1 header handling is not as expected");
        return false;
    }
    // the v2 branch: its compare, its SerializeCompressorName call, that function's switch and its Oodle / Zlib cases
    const Pattern v2c = ParsePattern(kV2Compare), v2n = ParsePattern(kV2NameCall);
    int v2Compares = 0, v2Calls = 0;
    uint8_t* nameCall = nullptr;
    for (uint8_t* p = scn; p < site; ++p) {
        if (MatchesAt(p, v2c)) ++v2Compares;
        if (MatchesAt(p, v2n)) {
            ++v2Calls;
            nameCall = p + v2n.size() - 1;
        }
    }
    uint8_t* const scName = v2Calls == 1 ? RipTarget(nameCall, 1, 5) : nullptr;
    if (v2Compares != 1 || !scName || !game.text.Contains(scName) || !game.text.Contains(scName + kNameSearch)) {
        Log("[inflate] SerializeCompressedNew's v2 header handling is not as expected");
        return false;
    }
    const Pattern sw = ParsePattern(kNameSwitch);
    uint8_t* swAt = nullptr;
    for (uint8_t* p = scName; p < scName + kNameSearch && !swAt; ++p)
        if (MatchesAt(p, sw)) swAt = p;
    uint8_t* fnameFn = nullptr;
    if (swAt) {
        uint8_t* const lea = swAt + 13;                      // lea rdx, [image base]
        uint8_t* const mov = swAt + 20;                      // mov ecx, [rdx + rax*4 + table]
        int32_t tableRva = 0;
        memcpy(&tableRva, mov + 3, 4);
        const uint8_t* const table = game.base + static_cast<uint32_t>(tableRva);
        if (RipTarget(lea, 3, 7) == game.base && game.text.Contains(const_cast<uint8_t*>(table)) && game.text.Contains(const_cast<uint8_t*>(table + 23))) {
            uint32_t e2 = 0, e3 = 0;
            memcpy(&e2, table + 8, 4);
            memcpy(&e3, table + 12, 4);
            uint8_t* const c2 = game.base + e2;
            uint8_t* const c3 = game.base + e3;
            const Pattern po = ParsePattern(kCaseOodle), pz = ParsePattern(kCaseZlib);
            if (game.text.Contains(c2 + 16) && game.text.Contains(c3 + 16) && MatchesAt(c2, po) && MatchesAt(c3, pz)) {
                uint8_t* const f2 = RipTarget(c2 + po.size() - 1, 1, 5);
                uint8_t* const f3 = RipTarget(c3 + pz.size() - 1, 1, 5);
                if (f2 == f3 && game.text.Contains(f2)) fnameFn = f2;
            }
        }
    }
    if (!fnameFn) {
        Log("[inflate] SerializeCompressorName's Oodle case is not as expected");
        return false;
    }
    if (fnameOut) *fnameOut = fnameFn;
    uint8_t* const unc = RipTarget(site + kChunkLoopCall, 1, 5);
    if (!game.text.Contains(unc)) {
        Log("[inflate] UncompressMemory is not in the code");
        return false;
    }
    const std::vector<uint8_t*> ctor = FindAll(game.text, ParsePattern(kCtorPattern));
    if (ctor.size() != 1) {
        Log("[inflate] the proxy's constructor found %zu times (expected 1)", ctor.size());
        return false;
    }
    void** const vt = reinterpret_cast<void**>(RipTarget(ctor[0] + kCtorLea, 3, 7));
    if (!game.rdata.Contains(vt) || !game.rdata.Contains(vt + kSerializeSlot + 1) || vt[kSerializeSlot] != ser[0]) {
        Log("[inflate] the proxy's vtable does not hold its Serialize at slot 0x170");
        return false;
    }
    *slotOut = vt + kSerializeSlot;
    *serializeOut = ser[0];
    *uncompressOut = unc;
    return true;
}

bool InstallSaveInflate(bool beforeGameCode)
{
    if (g_installed) return true;
    const GameModule& game = Game();
    void** slot = nullptr;
    void *ser = nullptr, *unc = nullptr, *fname = nullptr;
    if (!SaveInflateFind(game, &slot, &ser, &unc, &fname)) return Fail("the proxy's code is not as expected");
    if (!beforeGameCode) return Fail("only installed while the game starts");
    if (!StartPool()) return Fail("no helper thread");
    g_orig = reinterpret_cast<SerializeFn>(ser);
    g_uncompress = reinterpret_cast<UncompressFn>(unc);
    g_fnameFromEName = reinterpret_cast<FNameFromENameFn>(fname);
    g_gt = GetCurrentThreadId();  // the start-up thread runs the engine's main loop (the game thread)
    if (!WritePointer(slot, reinterpret_cast<void*>(&Hook))) return Fail("the vtable slot could not be written");
    g_slot = slot;
    g_installed = true;
    Log("[inflate] FArchiveLoadCompressedProxy::Serialize exe+0x%llX (vtable slot exe+0x%llX), UncompressMemory exe+0x%llX, %d helper "
        "threads: SaveInflateParallel installed",
        static_cast<unsigned long long>(static_cast<uint8_t*>(ser) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(slot) - game.base),
        static_cast<unsigned long long>(static_cast<uint8_t*>(unc) - game.base), g_helpers);
    return true;
}

// SaveBytesBulkRead's read of one byte array from archive `ar` (game thread): its reader copy may be split (see the head).
void* SaveReaderCopyBegin(void* ar)
{
    void* const prev = t_copyAr;
    if (!g_installed || !ar || !g_mode.load(std::memory_order_relaxed) || g_broken.load(std::memory_order_relaxed) ||
        GetCurrentThreadId() != g_gt.load(std::memory_order_relaxed))
        return prev;
    const GameModule& game = Game();
    // FArchiveProxy's Serialize forwards to InnerArchive (+0x90): mov rcx,[rcx+90h]; mov rax,[rcx]; jmp [rax+170h]
    static const Pattern fwd = ParsePattern("48 8B 89 90 00 00 00 48 8B 01 48 FF A0 70 01 00 00");
    for (int depth = 0; depth < 4 && !ReaderOrig(ar); ++depth) {
        auto* const fn = static_cast<uint8_t*>((*static_cast<void***>(ar))[kSerializeSlot]);
        if (!game.text.Contains(fn) || !game.text.Contains(fn + fwd.size()) || !MatchesAt(fn, fwd)) break;
        ar = At<void*>(ar, 0x90);
        if (!ar) return prev;
    }
    if (!ReaderOrig(ar)) {
        void** const vt = *static_cast<void***>(ar);
        void** const slot = vt + kSerializeSlot;
        auto* const fn = static_cast<uint8_t*>(*slot);
        const int n = g_numReaderVts.load(std::memory_order_relaxed);
        static const Pattern reader = ParsePattern(kReaderPattern);
        if (n >= 8 || !game.rdata.Contains(slot) || fn == reinterpret_cast<uint8_t*>(&ReaderHook) || !game.text.Contains(fn) ||
            !game.text.Contains(fn + reader.size()) || !MatchesAt(fn, reader)) {
            // not the game's FMemoryReader::Serialize: left alone; said once per reader type, so the log shows that part 2 is off for it
            static void* seen[8] = {};
            static int numSeen = 0;
            bool known = false;
            for (int i = 0; i < numSeen; ++i) known |= seen[i] == static_cast<void*>(vt);
            if (!known && numSeen < 8 && fn != reinterpret_cast<uint8_t*>(&ReaderHook)) {
                seen[numSeen++] = vt;
                Log("[inflate] reader vtable %p (exe+0x%llX): its Serialize at exe+0x%llX is not FMemoryReader's code%s: its copies go the "
                    "game's way",
                    static_cast<void*>(vt), static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(vt) - game.base),
                    static_cast<unsigned long long>(fn - game.base), n >= 8 ? " (or too many reader types)" : "");
            }
            return prev;
        }
        g_readerVts[n] = {vt, reinterpret_cast<ReaderFn>(fn)};
        g_numReaderVts.store(n + 1, std::memory_order_release);
        if (!WritePointer(slot, reinterpret_cast<void*>(&ReaderHook))) {
            g_numReaderVts.store(n, std::memory_order_release);
            return prev;
        }
        Log("[inflate] reader vtable exe+0x%llX: its Serialize (exe+0x%llX, FMemoryReader's code) copies SaveBytesBulkRead's big arrays on "
            "%d threads", static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(vt) - game.base),
            static_cast<unsigned long long>(fn - game.base), g_helpers + 1);
    }
    t_copyAr = ar;
    return prev;
}
void SaveReaderCopyEnd(void* prev) { t_copyAr = prev; }

void SetSaveInflate(int mode, bool timers)
{
    if (mode) mode = 1;
    if (g_mode.exchange(mode) != mode && g_installed)
        Log("[inflate] SaveInflateParallel %d%s", mode, mode == 2 ? " (verify: each big read done both ways and compared)" : "");
    g_timers = timers;
}

void LogSaveInflateStats()
{
    const uint64_t n = s_calls.exchange(0), b = s_bytes.exchange(0), t = s_ticks.exchange(0), bl = s_blocks.exchange(0),
                   g = s_game.exchange(0), gb = s_gameBytes.exchange(0), f = s_fail.exchange(0), busy = s_busy.exchange(0),
                   v = s_verified.exchange(0), d = s_different.exchange(0), cp = s_copies.exchange(0), cb = s_copyBytes.exchange(0),
                   ct = s_copyTicks.exchange(0);
    if (!n && !g && !f && !busy && !v && !cp) return;
    if (cp)
        Log("[inflate] since last report: %llu reader copies on %d threads (%.1f MB, %.1f ms)", static_cast<unsigned long long>(cp),
            g_helpers + 1, static_cast<double>(cb) / 1048576.0, Ms(ct));
    if (!n && !g && !f && !busy && !v) return;
    Log("[inflate] since last report: %llu reads unpacked on %d threads (%.1f MB, %llu blocks, %.1f ms), %llu read the game's way "
        "(%.1f MB; %llu busy, %llu chunk failures), verify %llu (%llu different); SaveInflateParallel %d",
        static_cast<unsigned long long>(n), g_helpers + 1, static_cast<double>(b) / 1048576.0, static_cast<unsigned long long>(bl),
        Ms(t), static_cast<unsigned long long>(g), static_cast<double>(gb) / 1048576.0, static_cast<unsigned long long>(busy),
        static_cast<unsigned long long>(f), static_cast<unsigned long long>(v), static_cast<unsigned long long>(d),
        g_broken.load() ? 0 : g_mode.load());
}

// Self-test: fakes for the game's Serialize and UncompressMemory (the hook is called directly; no vtable is written).
void SaveInflateTestSetup(void* serialize, void* uncompress, uint64_t oodle)
{
    g_oodle = oodle;
    g_fnameFromEName = nullptr;
    g_orig = reinterpret_cast<SerializeFn>(serialize);
    g_uncompress = reinterpret_cast<UncompressFn>(uncompress);
    g_gt = 0;
    g_broken = false;
    StartPool();
}
void SaveInflateTestCall(void* ar, void* data, int64_t count, int mode)
{
    g_mode = mode;
    SerializeHook(ar, data, count);
}
void SaveInflateTestCounts(uint64_t& parallel, uint64_t& game, uint64_t& failed)
{
    parallel = s_calls.load();
    game = s_game.load() + s_busy.load();
    failed = s_fail.load();
}
bool SaveInflateTestBroken() { return g_broken.load(); }
// part 2 on a fake reader (its vtable slot 0x170 = the reference): t_copyAr set as SaveBytesBulkRead's scope sets it
void SaveReaderTestCall(void* ar, void* data, int64_t count, int mode)
{
    void* const vt = *static_cast<void**>(ar);
    if (!ReaderOrig(ar)) {
        const int n = g_numReaderVts.load();
        g_readerVts[n] = {vt, reinterpret_cast<ReaderFn>(static_cast<void**>(vt)[kSerializeSlot])};
        g_numReaderVts.store(n + 1);
    }
    g_mode = mode;
    t_copyAr = ar;
    ReaderHook(ar, data, count);
    t_copyAr = nullptr;
}
uint64_t SaveReaderTestCopies() { return s_copies.load(); }
void SaveReaderTestInstalled(bool on, bool gameThread)
{
    g_installed = on;
    g_gt = gameThread ? GetCurrentThreadId() : 0;
    g_numReaderVts.store(0);
    g_mode = 1;
}
void* SaveReaderTestScope() { return t_copyAr; }
bool SaveReaderPatternAt(const uint8_t* fn) { return MatchesAt(fn, ParsePattern(kReaderPattern)); }
// the plan the hook would make (block count, CurrentIndex after them); false = left to the game
bool SaveInflateTestPlan(void* ar, int64_t count, int64_t& blocks, int64_t& endIndex)
{
    Plan plan;
    if (!MakePlan(ar, count, plan)) return false;
    blocks = static_cast<int64_t>(plan.blocks.size());
    endIndex = plan.endIndex;
    return true;
}

}  // namespace opf
