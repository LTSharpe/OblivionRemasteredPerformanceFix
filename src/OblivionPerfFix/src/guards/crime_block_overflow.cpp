// CrimeBlockOverflowFix (2026-12-20, S-149; GitHub #89, reported by nantr0nic; a game bug, also without this
// DLL): a save with very many recorded crimes is written damaged, and crashes the game when it is loaded.
//
// The old engine keeps the crimes the player and others committed in six lists, one per crime type (crime manager +0x50,
// nodes {crime, next}, a new crime goes to the front). The save's head holds them in one block: a 16-bit length, then 4 bytes
// the reader throws away, then per list a 16-bit count and the crimes, 33 bytes + 4 per witness each (saves of the versions
// 0x1F..0x59 have 6 more bytes per crime). The game adds the length up in 16 bits (exe+0x6743040, build 19115871: 37 + 4 per
// witness, so 4 spare bytes per crime). Above 65,535 (about 1,700 crimes) the length wraps:
//   save: the game allocates the wrapped length (exe+0x671AAB9), writes ALL crimes into it (exe+0x6747700) and so overwrites
//         up to tens of KB of other memory, and stores only the wrapped length's bytes in the file;
//   load: it allocates and reads the wrapped length (exe+0x6712BB9) and then reads ALL claimed crimes (exe+0x6744040), far
//         past the end: a crash, or crimes made of whatever lies there.
// The reporter's dump: length 5,124, 1,876 crimes claimed in list 4. 1,876 crimes with 308 witnesses are 70,660 by the game's
// sum, which wraps to exactly 5,124.
//
// The fix, at the three calls (each made from one place only):
//   load: the block is walked first with the reader's own layout. Everything fits: the game's reader runs on the game's buffer,
//         identical. It does not: the reader gets a copy with the crimes that are whole and the counts corrected.
//   save: the sum in 32 bits. Up to 65,535: the game's length and writer, identical. Above: first the exact length (without
//         the 4 spare bytes; the game's reader never looks at them, also without this DLL). That alone holds the reporter's
//         crimes (63,156 bytes). If the exact length is too long as well, the longest lists are written without their oldest
//         crimes. The writer is handed a stand-in for the crime manager (it reads nothing but the six list heads) whose
//         shortened lists are our own copies of the nodes: the game's lists are never changed, so nothing has to be put back.
//   The oldest crimes are at the END of a list (added at the front: exe+0x673FF40 -> 0x6579740; the reader keeps the order).
//   Leaving out the end also keeps the places of all others: other records of the save name a crime by its list and place
//   (written exe+0x6956035, read exe+0x69557B9; a place past the end is skipped by the game, and an alarm whose crimes are all
//   gone ends as a finished package: exe+0x6813890 tests the first crime for 0).
//   Because only the end may go, one crime with thousands of witnesses near the front takes every older one of its list with it.
//   The bounty is not in this list: it is extra data 0x3D of the actor (added exe+0x680B460 with the actor's change flag 0x80,
//   written exe+0x661EAD2, read exe+0x661AC9D); loading the crimes neither adds to it nor clears it.
//
// Everything is found by byte pattern, the layout included (the functions that read and write one crime are checked whole);
// each half is installed on its own and only if all its parts match. Saves and loads run on the OblivionThread (seen in stacks). Crimes
// are added only by the old engine's actor code (exe+0x673FF40 is called from six functions of Character); the game takes no lock
// there, and none is added here.
#include "common.h"

#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace opf {
namespace {

constexpr char kLength[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 BF 04 00 00 00 48 8D 71 50 8D 6F 02 48 8B 06 66 "
    "83 C7 02 48 85 C0 74 28 0F 1F 40 00 48 83 78 08 00 48 8D 58 08 75 06 48 83 38 00 74 13 48 8B 08 E8 ?? ?? ?? "
    "?? 66 03 F8 48 8B 03 48 85 C0 75 DC 48 83 C6 08 48 83 ED 01 75 C2 48 8B 5C 24 30 0F B7 C7 48 8B 6C 24 38 48 "
    "8B 74 24 40 48 83 C4 20 5F C3";
constexpr char kCrimeLength[] =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 33 DB 48 8B 0D ?? ?? ?? ?? 0F B7 FB E8 ?? ?? ?? ?? 84 "
    "C0 74 03 8D 7B 06 48 8D 46 30 48 85 C0 74 11 48 83 38 00 74 02 FF C3 48 8B 40 08 48 85 C0 75 EF 66 C1 E3 02 "
    "66 83 C3 25 66 03 FB";
constexpr char kVersion[] =
    "48 8B 05 ?? ?? ?? ?? 0F B6 88 F8 00 00 00 80 E9 1F 80 F9 3A 0F 96 C0 C3";
constexpr char kWriter[] =
    "48 89 5C 24 08 48 89 6C 24 18 56 57 41 56 48 83 EC 20 48 8B F9 48 8D 15 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 41 "
    "B8 04 00 00 00 E8 ?? ?? ?? ?? 48 83 C7 50 BE 06 00 00 00 33 ED 0F 1F 80 00 00 00 00 48 8B 0D ?? ?? ?? ?? 48 "
    "8D 54 24 48 66 89 6C 24 48 41 B8 02 00 00 00 4C 8B 71 28 E8 ?? ?? ?? ?? 48 8B 07 48 85 C0 74 2C 0F 1F 84 00 "
    "00 00 00 00 48 39 68 08 48 8D 58 08 75 05 48 39 28 74 15 48 8B 08 E8 ?? ?? ?? ?? 66 FF 44 24 48 48 8B 03 48 "
    "85 C0 75 DC 0F B7 44 24 48 48 83 C7 08 66 41 89 06 48 83 EE 01 75 99 48 8B 5C 24 40 48 8B 6C 24 50 48 83 C4 "
    "20 41 5E 5F 5E C3";
constexpr char kCrimeWriter[] =
    "48 8B 0D ?? ?? ?? ?? 48 8D 53 18 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 53 19 41 B8 01 "
    "00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 53 4C 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? "
    "?? 48 8D 53 04 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 53 28 41 B8 04 00 00 00 E8 ?? ?? "
    "?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 53 48 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 43 08 89 74 24 60 48 85 C0 74 "
    "07 8B 40 10 89 44 24 60 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 60 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 43 10 89 "
    "74 24 68 48 85 C0 74 07 8B 40 10 89 44 24 68 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 68 41 B8 04 00 00 00 E8 ?? ?? "
    "?? ?? 48 8B 43 20 89 74 24 20 48 85 C0 74 07 8B 40 10 89 44 24 20 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 20 41 B8 "
    "04 00 00 00 E8 ?? ?? ?? ?? 48 8B 43 40 89 74 24 24 48 85 C0 74 07 8B 40 10 89 44 24 24 48 8B 0D ?? ?? ?? ?? "
    "48 8D 54 24 24 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 54 24 50 66 89 74 24 50 41 B8 02 "
    "00 00 00 48 8B 71 28 E8 ?? ?? ?? ?? 48 8D 43 30 48 85 C0 74 3F 48 83 78 08 00 48 8D 58 08 75 06 48 83 38 00 "
    "74 2E 48 8B 08 48 8D 54 24 28 41 B8 04 00 00 00 8B 41 10 48 8B 0D ?? ?? ?? ?? 89 44 24 28 E8 ?? ?? ?? ?? 66 "
    "FF 44 24 50 48 8B 03 48 85 C0 75 C1 0F B7 44 24 50 66 89 06";
constexpr char kReader[] =
    "48 89 5C 24 08 55 56 57 41 56 41 57 48 83 EC 20 4C 8B F1 41 B8 04 00 00 00 48 8D 15 ?? ?? ?? ?? 48 8B 0D ?? "
    "?? ?? ?? E8 ?? ?? ?? ?? C7 05 ?? ?? ?? ?? 00 00 00 00 49 83 C6 50 BD 06 00 00 00 45 33 FF 41 B8 02 00 00 00 "
    "48 8D 54 24 58 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 0F B7 44 24 58 66 85 C0 0F 84 C7 00 00 00 49 83 3E 00 75 "
    "28 B9 10 00 00 00 E8 ?? ?? ?? ?? 48 89 44 24 60 48 85 C0 74 09 4C 89 38 4C 89 78 08 EB 03 49 8B C7 49 89 06 "
    "0F B7 44 24 58 41 8B F7 66 44 3B F8 0F 83 8C 00 00 00 B9 50 00 00 00 E8 ?? ?? ?? ?? 48 89 44 24 68 48 85 C0 "
    "74 0D 48 8B C8 E8 ?? ?? ?? ?? 48 8B F8 EB 03 49 8B FF 48 8B CF E8 ?? ?? ?? ?? 48 85 FF 74 4C 49 8B 1E 48 8B "
    "43 08 48 85 C0 74 0D 90 48 8B D8 48 8B 40 08 48 85 C0 75 F4 48 83 3B 00 74 2A B9 10 00 00 00 E8 ?? ?? ?? ?? "
    "48 89 44 24 60 48 85 C0 74 0D 48 89 38 4C 89 78 08 48 89 43 08 EB 0C 49 8B C7 48 89 43 08 EB 03 48 89 3B FF "
    "C6 0F B7 44 24 58 3B F0 0F 82 74 FF FF FF 49 83 C6 08 48 83 ED 01 0F 85 06 FF FF FF 48 8B 5C 24 50 48 83 C4 "
    "20 41 5F 41 5E 5F 5E 5D C3";
constexpr char kCrimeReader[] =
    "48 8B 0D ?? ?? ?? ?? 48 8D 57 18 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 57 19 41 B8 01 "
    "00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 57 4C 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? "
    "?? 48 8D 57 04 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 57 28 41 B8 04 00 00 00 E8 ?? ?? "
    "?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 57 48 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 94 24 A8 "
    "00 00 00 41 B8 04 00 00 00 E8 ?? ?? ?? ?? 8B 84 24 A8 00 00 00 48 8D 54 24 40 48 89 47 08 41 B8 04 00 00 00 "
    "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 8B 44 24 40 48 8D 54 24 44 48 89 47 10 41 B8 04 00 00 00 48 8B 0D ?? ?? "
    "?? ?? E8 ?? ?? ?? ?? 8B 44 24 44 48 8D 54 24 48 48 89 47 20 41 B8 04 00 00 00 48 8B 0D ?? ?? ?? ?? E8 ?? ?? "
    "?? ?? 8B 44 24 48 48 8D 94 24 98 00 00 00 48 89 47 40 41 B8 02 00 00 00 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "41 8B F6 66 44 3B B4 24 98 00 00 00 73 73 0F 1F 44 00 00 48 8B 0D ?? ?? ?? ?? 48 8D 94 24 A0 00 00 00 41 B8 "
    "04 00 00 00 E8 ?? ?? ?? ?? 8B 9C 24 A0 00 00 00 48 85 DB 74 3A 4C 39 77 30 74 30 B9 10 00 00 00 E8 ?? ?? ?? "
    "?? 48 89 44 24 50 48 85 C0 74 0D 48 8B 4F 30 48 89 08 4C 89 70 08 EB 03 49 8B C6 48 8B 4F 38 48 89 48 08 48 "
    "89 47 38 48 89 5F 30 0F B7 84 24 98 00 00 00 FF C6 3B F0 7C 92";
constexpr char kLoadSite[] =
    "0F B7 44 24 60 0F B7 C8 E8 ?? ?? ?? ?? 48 8B D8 48 8D 7E 28 48 89 07 44 89 6C 24 68 44 0F B7 44 24 60 44 89 "
    "6C 24 20 4C 8D 4C 24 68 48 8B D0 49 8B CE 41 FF 56 08 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B CB E8 ?? "
    "?? ?? ?? 33 C0 48 89 07";
constexpr char kLengthSite[] =
    "E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 8B 4E 30 C1 E9 09 66 89 45 38 F6 C1 01";
constexpr char kWriteSite[] =
    "0F B7 C8 E8 ?? ?? ?? ?? 48 8B D8 48 89 46 28 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 8B 46 30 44 0F B7 45 38 "
    "C1 E8 09 A8 01 74 05";
constexpr char kReadBytes[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B C2 41 8B D8 48 8B 51 28 48 8B F9 48 8B C8 45 8B C0 E8 ?? ?? ?? ?? 48 01 "
    "5F 28 48 8B 5C 24 30 48 83 C4 20 5F C3";
// The two writers: both first report an error when the object's "loading" bits are set (used by the lab test below). kWriteIds
// ends before the id lookup, which SaveRefIdIndex may have changed.
constexpr char kWriteBytes[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 48 8B EA 41 8B F0 48 8B F9 "
    "8B 58 18 FF 15 ?? ?? ?? ?? 3B C3 75 06 0F B6 47 30 EB 06 8B 47 30 C1 E8 12 A8 01 74 14 48 8B 0D ?? ?? ?? ?? "
    "48 8D 15 ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 4F 28 4C 8B C6 48 8B D5 E8 ?? ?? ?? ?? 48 01 77 28 48 8B 74 24 "
    "40 48 8B 5C 24 30 48 8B 6C 24 38 48 83 C4 20 5F C3";
constexpr char kWriteIds[] =
    "48 89 5C 24 08 56 57 41 56 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 41 8B F0 4C 8B F2 48 8B F9 8B 58 18 FF 15 ?? ?? "
    "?? ?? 3B C3 75 06 0F B6 47 30 EB 06 8B 47 30 C1 E8 12 A8 01 74 14 48 8B 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "48 8B 01 FF 50 40 C1 EE 02 85 F6 0F 84 80 00 00 00";
constexpr char kReadIds[] =
    "48 89 5C 24 18 48 89 6C 24 20 56 57 41 57 48 83 EC 20 48 8B FA 41 8B D8 48 8B 51 28 48 8B E9 45 8B F8 48 8B "
    "CF 45 8B C0 40 32 F6 E8 ?? ?? ?? ?? 40 38 B5 F9 00 00 00 74 76";

// Places inside the patterns (build 19115871).
constexpr size_t kLengthCrimeCall = 0x44;                    // length: call crime length
constexpr size_t kCrimeLengthVersionCall = 0x1E;             // crime length: call "6 more bytes?"
constexpr size_t kWriterGlobal = 0x1C, kWriterCrimeCall = 0x82;  // writer: mov rcx,[save/load object]; call write crime
constexpr size_t kWriterBytesCall = 0x29, kWriterCountCall = 0x5B;
constexpr size_t kCrimeWriterBody = 0x5A;                    // write crime: its body's pattern starts here
// The body's calls: ten fields (six of bytes, four ids), the witness count, and one id per witness.
constexpr size_t kCrimeWriterBytesCalls[] = {0x11, 0x27, 0x3D, 0x53, 0x69, 0x7F, 0x14B};
constexpr size_t kCrimeWriterIdsCalls[] = {0xAA, 0xD5, 0x100, 0x12B};
constexpr size_t kReaderGlobal = 0x20, kReaderBytesCall = 0x27, kReaderCrimeCall = 0xC9;
constexpr size_t kCrimeReaderBody = 0xCD, kCrimeReaderBytesCall = 0x11, kCrimeReaderIdsCall = 0x99;
constexpr size_t kLoadCall = 0x3E;    // load site: call reader (the block's length is the caller's word [rsp+60h])
constexpr size_t kLoadLengthSlot = 0x60;
constexpr size_t kLengthCall = 0x08;  // length site: call length
constexpr size_t kWriteCall = 0x17;   // write site: call writer
constexpr size_t kPosOff = 0x28, kVersionOff = 0xF8;  // save/load object: the read / write position, the save's version
constexpr size_t kListsOff = 0x50, kWitnessOff = 0x30, kManagerSize = 0x80;

constexpr int kLists = 6;
constexpr uint32_t kMaxBlock = 0xFFFF;
constexpr uint32_t kHead = 4 + 2 * kLists;   // the 4 unused bytes and the six counts
constexpr uint32_t kCrimeBytes = 33, kSpare = 4, kOldExtra = 6;
constexpr uint32_t kMaxWalk = 4000000;       // nodes; a longer walk is a broken list

struct Node {
    uint8_t* item;
    Node* next;
};

using ReadFn = void (*)(void* manager);
using WriteFn = void (*)(void* manager);
using LengthFn = uint16_t (*)(void* manager);

ReadFn g_read = nullptr;
WriteFn g_write = nullptr;
LengthFn g_length = nullptr;
uint8_t** g_saveLoad = nullptr;
const void* g_loadReturn = nullptr;  // where the load call returns to: the only caller whose [rsp+60h] is the length
std::atomic<bool> g_enabled{false};
bool g_loadInstalled = false, g_saveInstalled = false;
CrimeBlockInfo g_info{};
std::atomic<uint64_t> g_cutLoads{0}, g_exactSaves{0}, g_cutSaves{0};

// Save and load run on the OblivionThread, one at a time: plain statics, no allocation in the middle of a save.
uint8_t g_fixedBlock[kMaxBlock + 1 + kHead];
Node g_nodes[kMaxBlock / kCrimeBytes + 1];
alignas(8) uint8_t g_standIn[kManagerSize];
struct Plan {
    void* manager = nullptr;  // set = the length function's answer for this manager was ours
    uint32_t length = 0;
    DWORD thread = 0;
} g_plan;

// The 6 more bytes ("BLOK" and a size) per crime of the save versions 0x1F..0x59, as exe+0x671D420 decides.
uint32_t ExtraBytes()
{
    const uint8_t version = (*g_saveLoad)[kVersionOff];
    return static_cast<uint8_t>(version - 0x1F) <= 0x3A ? kOldExtra : 0;
}

uint32_t Word(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8; }
void PutWord(uint8_t* p, uint32_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }

// ---- load ----

// Walks a block of `len` bytes as the game's reader does. out = nullptr: only whether everything claimed is inside. Else the
// crimes that are whole are copied there with corrected counts (at most len + kHead bytes). Never reads past p + len.
CrimeBlockParse Parse(const uint8_t* p, uint32_t len, uint32_t extra, uint8_t* out)
{
    CrimeBlockParse r{};
    r.fits = len >= 4;
    if (out) {
        memset(out, 0, 4);
        if (r.fits) memcpy(out, p, 4);
    }
    uint32_t at = 4;
    r.bytes = 4;
    for (int i = 0; i < kLists; ++i) {
        const uint32_t countAt = r.bytes;
        r.bytes += 2;
        if (r.fits && at + 2 > len) r.fits = false;
        uint32_t claimed = 0, kept = 0;
        if (r.fits) {
            claimed = Word(p + at);
            at += 2;
            r.listsSeen = i + 1;
            for (; kept < claimed; ++kept) {
                const uint32_t fixed = kCrimeBytes + extra;
                if (at + fixed > len) break;
                const uint32_t size = fixed + 4 * Word(p + at + fixed - 2);
                if (at + size > len) break;
                if (out) memcpy(out + r.bytes, p + at, size);
                at += size;
                r.bytes += size;
            }
            if (kept < claimed) r.fits = false;
        }
        r.claimed[i] = claimed;
        r.kept[i] = kept;
        if (out) PutWord(out + countAt, kept);
    }
    return r;
}

uint32_t Sum(const uint32_t (&v)[kLists])
{
    uint32_t n = 0;
    for (uint32_t x : v) n += x;
    return n;
}

void ReadCore(void* manager, uint32_t len)
{
    uint8_t* const sl = *g_saveLoad;
    if (!g_enabled.load(std::memory_order_relaxed) || !sl) return g_read(manager);
    uint8_t** const pos = reinterpret_cast<uint8_t**>(sl + kPosOff);
    uint8_t* const block = *pos;
    const uint32_t extra = ExtraBytes();
    if (!block || Parse(block, len, extra, nullptr).fits) return g_read(manager);
    const CrimeBlockParse r = Parse(block, len, extra, g_fixedBlock);
    g_cutLoads.fetch_add(1, std::memory_order_relaxed);
    Log("[crimeblock] this save's crime list is cut off: its block holds %u bytes but claims %u crimes%s (lists %u/%u/%u/%u/%u/%u). "
        "Loaded the %u that are whole (%u/%u/%u/%u/%u/%u); the rest is not in the file. Without CrimeBlockOverflowFix the game "
        "reads past the block here and may crash",
        len, Sum(r.claimed), r.listsSeen < kLists ? " or more" : "", r.claimed[0], r.claimed[1], r.claimed[2], r.claimed[3],
        r.claimed[4], r.claimed[5], Sum(r.kept), r.kept[0], r.kept[1], r.kept[2], r.kept[3], r.kept[4], r.kept[5]);
    *pos = g_fixedBlock;
    g_read(manager);
    *pos = block;  // the caller frees its own buffer and clears the position itself
}

// ---- save ----

struct ListSize {
    uint32_t crimes = 0;
    uint64_t bytes = 0;  // exact
};
struct Sizes {
    ListSize list[kLists];
    uint64_t crimes = 0, exact = 0, games = 0;  // games: by the game's sum, with the spare bytes
};

// One crime's exact bytes; false = a list the game's writer could not write either.
bool CrimeSize(const uint8_t* crime, uint32_t extra, uint64_t* bytes, uint32_t* walk)
{
    uint64_t witnesses = 0;
    for (const Node* n = reinterpret_cast<const Node*>(crime + kWitnessOff); n; n = n->next) {
        if (!n->item) {
            if (n->next) return false;
            break;  // {0, 0}: the empty list
        }
        ++witnesses;
        if (++*walk > kMaxWalk) return false;
    }
    *bytes = kCrimeBytes + extra + 4 * witnesses;
    return true;
}

bool Measure(const uint8_t* manager, uint32_t extra, Sizes* out)
{
    *out = {};
    uint32_t walk = 0;
    for (int i = 0; i < kLists; ++i) {
        for (const Node* n = reinterpret_cast<Node* const*>(manager + kListsOff)[i]; n; n = n->next) {
            if (!n->item) {
                if (n->next) return false;
                break;
            }
            uint64_t bytes = 0;
            if (++walk > kMaxWalk || !CrimeSize(n->item, extra, &bytes, &walk)) return false;
            ++out->list[i].crimes;
            out->list[i].bytes += bytes;
        }
        out->crimes += out->list[i].crimes;
        out->exact += out->list[i].bytes;
    }
    out->games = out->exact + kSpare * out->crimes + kHead;
    out->exact += kHead;
    return true;
}

// The stand-in manager: each list whole (the game's own nodes) if it is not longer than a common limit, else its first (newest)
// crimes up to that limit, in our nodes. The limit is the largest with which all six stay within `budget` bytes, so only the
// longest lists lose crimes. Returns the exact length of what is left.
uint32_t BuildStandIn(const uint8_t* manager, uint32_t extra, const Sizes& s, uint32_t budget, uint32_t* keptCrimes)
{
    memset(g_standIn, 0, sizeof g_standIn);
    Node** const heads = reinterpret_cast<Node**>(g_standIn + kListsOff);
    uint64_t sorted[kLists];
    for (int i = 0; i < kLists; ++i) sorted[i] = s.list[i].bytes;
    std::sort(sorted, sorted + kLists);
    uint64_t left = budget > kHead ? budget - kHead : 0, limit = ~0ull;
    for (int i = 0; i < kLists; ++i) {
        const uint64_t share = left / static_cast<uint64_t>(kLists - i);
        if (sorted[i] > share) { limit = share; break; }
        left -= sorted[i];
    }
    uint32_t length = kHead, kept = 0;
    size_t used = 0;
    for (int i = 0; i < kLists; ++i) {
        Node* const head = reinterpret_cast<Node* const*>(manager + kListsOff)[i];
        if (s.list[i].bytes <= limit) {
            heads[i] = head;
            length += static_cast<uint32_t>(s.list[i].bytes);
            kept += s.list[i].crimes;
            continue;
        }
        uint64_t bytes = 0;
        uint32_t walk = 0;
        Node* last = nullptr;
        for (const Node* n = head; n && n->item && used < std::size(g_nodes); n = n->next) {
            uint64_t size = 0;
            if (!CrimeSize(n->item, extra, &size, &walk) || bytes + size > limit) break;
            bytes += size;
            Node* const copy = &g_nodes[used++];
            *copy = {n->item, nullptr};
            (last ? last->next : heads[i]) = copy;
            last = copy;
            ++kept;
        }
        length += static_cast<uint32_t>(bytes);
    }
    if (keptCrimes) *keptCrimes = kept;
    return length;
}

uint16_t LengthCore(void* manager)
{
    g_plan = {};
    const uint16_t games = g_length(manager);
    if (!g_enabled.load(std::memory_order_relaxed) || !manager || !*g_saveLoad) return games;
    const uint32_t extra = ExtraBytes();
    Sizes s;
    if (!Measure(static_cast<uint8_t*>(manager), extra, &s) || static_cast<uint16_t>(s.games) != games) {
        static uint64_t told = ~0ull;  // again when the lists are others than at the last such line
        const uint64_t now = s.crimes << 16 | games;
        if (told != now)
            Log("[crimeblock] the crime lists are not laid out as expected (%llu crimes followed, the game's length %u): saved the game's way",
                static_cast<unsigned long long>(s.crimes), games);
        told = now;
        return games;
    }
    if (s.games <= kMaxBlock) return games;
    uint32_t length = 0, kept = 0;
    if (s.exact <= kMaxBlock) {
        length = static_cast<uint32_t>(s.exact);
        kept = static_cast<uint32_t>(s.crimes);
    } else {
        length = BuildStandIn(static_cast<uint8_t*>(manager), extra, s, kMaxBlock, &kept);
    }
    g_plan = {manager, length, GetCurrentThreadId()};
    static uint64_t lastCrimes = 0;  // the same state is told once (the game may save often)
    (kept == s.crimes ? g_exactSaves : g_cutSaves).fetch_add(1, std::memory_order_relaxed);
    if (s.crimes != lastCrimes) {
        lastCrimes = s.crimes;
        Log("[crimeblock] saving %llu recorded crimes: %llu bytes by the game's sum, more than the 65,535 its 16-bit length can "
            "hold (the game would write %u and overrun its memory). Written: %u bytes, %s",
            static_cast<unsigned long long>(s.crimes), static_cast<unsigned long long>(s.games), games, length,
            kept == s.crimes ? "all crimes" : "without the oldest crimes of the longest list or lists");
        if (kept != s.crimes)
            Log("[crimeblock] %llu oldest crimes left out of the save, %u written; the running game keeps all of them",
                static_cast<unsigned long long>(s.crimes - kept), kept);
    }
    return static_cast<uint16_t>(length);
}

void WriteCore(void* manager)
{
    const Plan plan = g_plan;
    g_plan = {};
    if (!plan.manager || plan.manager != manager || plan.thread != GetCurrentThreadId()) return g_write(manager);
    // The game allocated plan.length bytes: whatever the lists are now, no more than that is written.
    const uint8_t* const m = static_cast<uint8_t*>(manager);
    const uint32_t extra = ExtraBytes();
    Sizes s;
    if (!Measure(m, extra, &s)) {
        memset(g_standIn, 0, sizeof g_standIn);
        Log("[crimeblock] the crime lists changed while saving and cannot be read: none written");
        return g_write(g_standIn);
    }
    if (s.exact <= plan.length) return g_write(manager);
    if (BuildStandIn(m, extra, s, kMaxBlock, nullptr) > plan.length) BuildStandIn(m, extra, s, plan.length, nullptr);
    g_write(g_standIn);
}

// ---- the three calls ----


// The call goes through a stub that only jumps, so the caller's frame starts right above the return address. Any other caller
// (another mod's hook in between) has something else at [rsp+60h]: the game's reader then, untouched.
__declspec(noinline) void ReadHook(void* manager)
{
    if (_ReturnAddress() != g_loadReturn) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) Log("[crimeblock] the crime block's reader was called from another place than the game's load: the game's reader, unchecked");
        return g_read(manager);
    }
    const uint8_t* const callerRsp = static_cast<const uint8_t*>(_AddressOfReturnAddress()) + 8;
    uint32_t len = *reinterpret_cast<const uint16_t*>(callerRsp + kLoadLengthSlot);
    ReadCore(manager, len);
}

uint16_t LengthHook(void* manager)
{
    return LengthCore(manager);
}
void WriteHook(void* manager) { WriteCore(manager); }

uint8_t* CallTarget(const uint8_t* call) { return call[0] == 0xE8 ? RipTarget(call, 1, 5) : nullptr; }

bool Is(const GameModule& game, const uint8_t* at, const char* pattern)
{
    const Pattern p = ParsePattern(pattern);
    return at && game.text.Contains(at) && game.text.Contains(at + p.size() - 1) && MatchesAt(at, p);
}

// The one site of `pattern` whose call at `call` goes to `target`.
uint8_t* SiteCalling(const GameModule& game, const char* pattern, size_t call, const uint8_t* target)
{
    uint8_t* found = nullptr;
    for (uint8_t* h : FindAll(game.text, ParsePattern(pattern))) {
        if (CallTarget(h + call) != target) continue;
        if (found) return nullptr;
        found = h;
    }
    return found;
}

const char* DiscoverLoad(const GameModule& game, CrimeBlockInfo* d)
{
    const auto sites = FindAll(game.text, ParsePattern(kLoadSite));
    if (sites.size() != 1) return "the place that loads the crime block was not found";
    uint8_t* const reader = CallTarget(sites[0] + kLoadCall);
    if (!Is(game, reader, kReader)) return "the crime block's reader is not the expected one (or another mod changed it)";
    uint8_t* const crime = CallTarget(reader + kReaderCrimeCall);
    if (!crime || !Is(game, crime + kCrimeReaderBody, kCrimeReader)) return "a crime is not read in the expected layout";
    if (!Is(game, CallTarget(reader + kReaderBytesCall), kReadBytes) ||
        CallTarget(crime + kCrimeReaderBody + kCrimeReaderBytesCall) != CallTarget(reader + kReaderBytesCall) ||
        !Is(game, CallTarget(crime + kCrimeReaderBody + kCrimeReaderIdsCall), kReadIds))
        return "the save's byte reader is not the expected one";
    uint8_t* const global = RipTarget(reader + kReaderGlobal, 3, 7);
    if (!game.data.Contains(global)) return "the save / load object was not found";
    d->reader = reader;
    d->loadCall = sites[0] + kLoadCall;
    d->saveLoad = reinterpret_cast<uint8_t**>(global);
    return nullptr;
}

const char* DiscoverSave(const GameModule& game, CrimeBlockInfo* d)
{
    const auto lengths = FindAll(game.text, ParsePattern(kLength));
    if (lengths.size() != 1) return "the crime block's length function was not found (or another mod changed it)";
    uint8_t* const crimeLength = CallTarget(lengths[0] + kLengthCrimeCall);
    if (!Is(game, crimeLength, kCrimeLength)) return "a crime's length is not added up as expected";
    uint8_t* const version = CallTarget(crimeLength + kCrimeLengthVersionCall);
    if (!Is(game, version, kVersion)) return "the save version's test is not the expected one";
    uint8_t* const site = SiteCalling(game, kLengthSite, kLengthCall, lengths[0]);
    if (!site) return "the place that asks for the crime block's length was not found";
    const auto writers = FindAll(game.text, ParsePattern(kWriter));
    if (writers.size() != 1) return "the crime block's writer was not found (or another mod changed it)";
    uint8_t* const crime = CallTarget(writers[0] + kWriterCrimeCall);
    if (!crime || !Is(game, crime + kCrimeWriterBody, kCrimeWriter)) return "a crime is not written in the expected layout";
    uint8_t* const bytes = CallTarget(writers[0] + kWriterBytesCall);
    if (!Is(game, bytes, kWriteBytes) || CallTarget(writers[0] + kWriterCountCall) != bytes) return "the save's byte writer is not the expected one";
    for (size_t c : kCrimeWriterBytesCalls)
        if (CallTarget(crime + kCrimeWriterBody + c) != bytes) return "a crime's fields do not go through the save's byte writer";
    uint8_t* const ids = CallTarget(crime + kCrimeWriterBody + kCrimeWriterIdsCalls[0]);
    if (!Is(game, ids, kWriteIds)) return "the save's id writer is not the expected one";
    for (size_t c : kCrimeWriterIdsCalls)
        if (CallTarget(crime + kCrimeWriterBody + c) != ids) return "a crime's ids do not go through the save's id writer";
    uint8_t* const write = SiteCalling(game, kWriteSite, kWriteCall, writers[0]);
    if (!write || write < site || write > site + 0x200) return "the place that writes the crime block was not found";
    uint8_t* const global = RipTarget(writers[0] + kWriterGlobal, 3, 7);
    if (!game.data.Contains(global) || RipTarget(version, 3, 7) != global || (d->saveLoad && reinterpret_cast<uint8_t*>(d->saveLoad) != global))
        return "the save / load object was not found";
    d->length = lengths[0];
    d->writer = writers[0];
    d->lengthCall = site + kLengthCall;
    d->writeCall = write + kWriteCall;
    d->saveLoad = reinterpret_cast<uint8_t**>(global);
    return nullptr;
}

bool Retarget(uint8_t* call, const uint8_t* to)
{
    const int64_t rel = to - (call + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t code[5] = {0xE8};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(code + 1, &r32, 4);
    return WriteCode(call, std::span<const uint8_t>(code, sizeof code));
}

}  // namespace

bool CrimeBlockDiscover(const GameModule& game, CrimeBlockInfo* out, const char** whyLoad, const char** whySave)
{
    *out = {};
    *whyLoad = DiscoverLoad(game, out);
    *whySave = DiscoverSave(game, out);
    return !*whyLoad && !*whySave;
}

bool InstallCrimeBlockOverflowFix(bool beforeGameCode)
{
    if (g_loadInstalled || g_saveInstalled) return true;
    if (!beforeGameCode) {
        Log("[crimeblock] CrimeBlockOverflowFix: only installed when the game starts (loaded late here), not installed");
        return false;
    }
    const GameModule& game = Game();
    CrimeBlockInfo d{};
    const char *whyLoad = nullptr, *whySave = nullptr;
    CrimeBlockDiscover(game, &d, &whyLoad, &whySave);
    uint8_t* stubs = nullptr;
    if (!whyLoad || !whySave) {
        stubs = AllocNearGame(48);
        if (!stubs) whyLoad = whySave = "no memory near the game's code";
    }
    if (stubs) {
        void* const hooks[3] = {reinterpret_cast<void*>(&ReadHook), reinterpret_cast<void*>(&LengthHook), reinterpret_cast<void*>(&WriteHook)};
        for (int i = 0; i < 3; ++i) {
            const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
            memcpy(stubs + 16 * i, jmpAbs, 6);
            memcpy(stubs + 16 * i + 6, &hooks[i], 8);
        }
        DWORD old;
        if (!VirtualProtect(stubs, 48, PAGE_EXECUTE_READ, &old)) whyLoad = whySave = "its jumps could not be made executable";
        FlushInstructionCache(GetCurrentProcess(), stubs, 48);
        g_saveLoad = d.saveLoad;
        if (!whyLoad) {
            g_read = reinterpret_cast<ReadFn>(d.reader);
            g_loadReturn = d.loadCall + 5;
            if (Retarget(d.loadCall, stubs)) g_loadInstalled = true;
            else whyLoad = "the load's call could not be changed";
        }
        if (!whySave) {
            g_length = reinterpret_cast<LengthFn>(d.length);
            g_write = reinterpret_cast<WriteFn>(d.writer);
            // the writer first: without a plan from the length call it only passes through
            if (!Retarget(d.writeCall, stubs + 32)) whySave = "the writer's call could not be changed";
            else if (!Retarget(d.lengthCall, stubs + 16)) {
                Retarget(d.writeCall, d.writer);
                whySave = "the length's call could not be changed";
            } else g_saveInstalled = true;
        }
    }
    d.loadInstalled = g_loadInstalled;
    d.saveInstalled = g_saveInstalled;
    g_info = d;
    const auto rva = [&](const uint8_t* p) { return p ? static_cast<unsigned>(p - game.base) : 0u; };
    if (g_loadInstalled && g_saveInstalled)
        Log("[crimeblock] CrimeBlockOverflowFix installed: load call exe+0x%X, length call exe+0x%X, write call exe+0x%X", rva(d.loadCall),
            rva(d.lengthCall), rva(d.writeCall));
    else
        Log("[crimeblock] CrimeBlockOverflowFix: load half %s%s; save half %s%s%s", g_loadInstalled ? "installed" : "NOT installed: ",
            g_loadInstalled ? "" : whyLoad, g_saveInstalled ? "installed" : "NOT installed: ", g_saveInstalled ? "" : whySave,
            game.timeDateStamp == 0xF19077A4u ? "" : " (this game version differs from the Steam build 19115871 the fix was made on)");
    return g_loadInstalled || g_saveInstalled;
}

void SetCrimeBlockOverflowFix(bool on)
{
    if (!g_loadInstalled && !g_saveInstalled) return;
    if (g_enabled.exchange(on) != on)
        Log(on ? "[crimeblock] CrimeBlockOverflowFix on: a crime list too long for the save's 16-bit length is saved and loaded without overrunning memory"
               : "[crimeblock] CrimeBlockOverflowFix off: the game's behaviour");
}

bool CrimeBlockInstalledInfo(CrimeBlockInfo* out, CrimeBlockCounters* counters)
{
    if (out) *out = g_info;
    if (counters) *counters = {g_cutLoads.load(), g_exactSaves.load(), g_cutSaves.load()};
    return g_loadInstalled && g_saveInstalled;
}

// Self-test only: fakes instead of the game's functions and its save / load object.
void CrimeBlockTestSetup(void* read, void* length, void* write, void* saveLoad, bool on)
{
    static uint8_t* object = nullptr;
    object = static_cast<uint8_t*>(saveLoad);
    g_read = reinterpret_cast<ReadFn>(read);
    g_length = reinterpret_cast<LengthFn>(length);
    g_write = reinterpret_cast<WriteFn>(write);
    g_saveLoad = &object;
    g_enabled = on;
    g_plan = {};
}
void CrimeBlockTestLoadReturn(const void* from) { g_loadReturn = from; }
void CrimeBlockTestRead(void* manager, uint32_t len) { ReadCore(manager, len); }
uint16_t CrimeBlockTestLength(void* manager) { return LengthCore(manager); }
void CrimeBlockTestWrite(void* manager) { WriteCore(manager); }
CrimeBlockParse CrimeBlockTestParse(const uint8_t* block, uint32_t len, uint32_t extra, uint8_t* out) { return Parse(block, len, extra, out); }


}  // namespace opf
