// NaniteReadbackTrim (S-046): Nanite's list of wanted pages is copied back from the graphics card every frame, always the whole
// buffer (262,144 entries of 12 bytes = 3 MB), however short the list is. 0 = the game's whole copies; 1 = only as much as the recent
// lists need, never less than 65,536 entries. Installed at start-up, then live.
//
// The size rule is Epic's own (UE 5.5 FReadbackManager / FBufferSizeManager; its least size 65,536 since 5.6): a quarter of headroom
// over the list; grows when two lists in a row need more; after 30 lists that use less than half it shrinks by 2 % a list. Epic makes the
// graphics card's buffer that size; here the buffer stays (the game's shaders have the old size built in) and only the copy is shorter.
// More careful than Epic's: it starts at the full size, and a list near the limit makes the very next copy a full one. A list longer than
// the size makes it grow at once and keeps it from shrinking for 3,600 lists: with Epic's rule alone a long list every
// few frames never counts as two in a row, so it could be cut again and again.
//
// What the game must never see is an entry that was not copied: the list's length is limited to what this very buffer received
// (AddPendingGPURequests: min(count, 262,143) -> min(count, copied - 1)). Every staging buffer's first copy is a full one: a buffer is only
// known here once it has been read. Requests left out by a sudden jump come again in the next frames, as in Epic's version; they are counted.
//
// Render thread: the read (BeginAsyncUpdate). Any thread that runs graph passes: the copy. A worker task reads the limit afterwards.
#include "site_patch.h"

#include <algorithm>
#include <atomic>
#include <cstdio>

namespace opf {
namespace {

constexpr char kTag[] = "nanitereq";
constexpr uint32_t kEntries = 256 * 1024, kEntryBytes = 12, kBufferBytes = kEntries * kEntryBytes;
constexpr uint32_t kStaging = 0x18, kBufferSize = 0x20;  // FRHIGPUBufferReadback::DestinationStagingBuffers[0], FRHIBuffer's size

// SubmitFrameStreamingRequests: the "Readback" graph pass; its table's second function is the body below
constexpr char kSubmit[] =
    "48 8B 46 28 4C 8D 43 10 4C 89 7C 24 30 41 B9 18 00 00 00 C7 44 24 38 40 00 00 00 49 8B D4 0F 10 44 24 30 48 89 1C E8 49 8B CE "
    "48 8D 44 24 40 48 89 44 24 20 41 0F 11 00 E8";
constexpr size_t kSubmitCall = 0x38;
constexpr char kPassTable[] = "48 8D 05 ?? ?? ?? ?? 48 89 03 48 8B 84 24 F0 00 00 00 0F 10 00";  // in AddPass: lea rax,[the pass class's table]
// the pass body: ReadbackBuffer->EnqueueCopy(list, Buffer->GetRHI(), 0); shared by every pass of this shape
constexpr char kCopy[] = "4C 8B 86 40 02 00 00 45 33 C9 48 8B 8E 38 02 00 00 48 8B D7 4D 8B 40 10 E8";
constexpr size_t kCopyCall = 0x18;
constexpr char kEnqueue[] = "4C 89 44 24 18 48 89 4C 24 08 55 41 54 41 55 41 56 41 57 48 83 EC 40 4C 8B F9 45 8B E9 48 8B 49 08";
constexpr char kSize[] = "45 85 ED 74 05 45 8B FD EB 0C 48 8B 84 24 80 00 00 00 44 8B 78 20";  // in it: no size given = the buffer's own
// BeginAsyncUpdate: LatestReadbackBufferPtr = LatestReadbackBuffer->Lock(3 MB)
constexpr char kLock[] = "48 8B 8B 20 05 00 00 4C 8B B4 24 B8 00 00 00 48 85 C9 74 11 BA 00 00 30 00 E8 ?? ?? ?? ?? 48 89 83 28 05 00 00";
constexpr size_t kLockCall = 0x19;
constexpr char kLockFn[] = "48 83 EC 38 0F BC 41 10 41 B8 20 00 00 00 4C 8B C9 44 0F 45 C0 4A 83 7C C1 18 00";
// AddPendingGPURequests: mov ecx,3FFFFh; cmp [list],ecx; cmovb ecx,[list]
constexpr char kLimit[] = "48 8B 91 28 05 00 00 48 8B F1 B9 FF FF 03 00 39 0A 0F 42 0A 85 C9";
constexpr size_t kLimitMov = 0x0A;

using CopyFn = void (*)(void* readback, void* list, void* source, uint32_t bytes);
using LockFn = void* (*)(void* readback, uint32_t bytes);

struct Sites { uint8_t *copyCall = nullptr, *lockCall = nullptr, *limit = nullptr, *copyFn = nullptr, *lockFn = nullptr; };

// Epic's size rule with our two additions.
constexpr uint32_t kRest = 3600;             // lists without shrinking after one that was too long: a minute at 60 frames/s
struct SizeRule {
    float size = static_cast<float>(kEntries);
    uint32_t over = 0, under = 0, last = 0, rest = 0;
    bool any = false, jumped = false;
    void Update(uint32_t count, uint32_t least)
    {
        const uint32_t target = count > kEntries ? kEntries : static_cast<uint32_t>(static_cast<float>(count) * 1.25f);
        over = static_cast<float>(target) > size ? over + 1 : 0;
        under = static_cast<float>(count) < size * 0.5f ? under + 1 : 0;
        jumped = static_cast<float>(count) >= size;  // longer than a copy of this size (its first entry is the count)
        if (jumped) rest = kRest;
        else if (rest) { --rest; under = 0; }
        if (over >= 2 || jumped) size = (std::max)(size, static_cast<float>(target));
        else if (under >= 30) size *= 0.98f;
        size = std::clamp(size, static_cast<float>(least), static_cast<float>(kEntries));
        last = target;
        any = true;
    }
    uint32_t Entries() const                 // of the next copy
    {
        if (!any || jumped || static_cast<float>(last) > size) return kEntries;
        return (std::min)((static_cast<uint32_t>(size) + 1023) & ~1023u, kEntries);
    }
};

struct Buffer { void *readback = nullptr, *staging = nullptr; uint32_t copied = kEntries; };
constexpr int kBuffers = 8;                  // the game has four

SRWLOCK g_lock = SRWLOCK_INIT;               // everything below up to g_least
Buffer g_buffers[kBuffers];
SizeRule g_rule;
NaniteReadbackSums g_sum;                    // since the start

std::atomic<uint32_t> g_least{0};            // 0 = key off
std::atomic<uint32_t> g_limit{kEntries - 1}; // read by the stub in AddPendingGPURequests
static_assert(sizeof g_limit == 4);
CopyFn g_copy = nullptr;
LockFn g_read = nullptr;
bool g_installed = false;
uint32_t g_seenLeast = 0;                    // monitor thread, as g_reported
NaniteReadbackSums g_reported;               // the sums at the last line

uint32_t LeastOf(int trim)                   // the key's value -> the least size in entries, 0 = off
{
    if (trim <= 0) return 0;
    return 65536;
}

Buffer* FindBuffer(const void* readback)     // under g_lock
{
    for (Buffer& b : g_buffers)
        if (b.readback == readback) return &b;
    return nullptr;
}
void* Staging(const void* readback) { return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(readback) + kStaging); }

void CopyHook(void* readback, void* list, void* source, uint32_t bytes)
{
    if (bytes == 0 && readback && source) {
        AcquireSRWLockExclusive(&g_lock);
        if (Buffer* const b = FindBuffer(readback)) {
            void* const staging = Staging(readback);
            uint32_t entries = kEntries;
            if (g_least.load(std::memory_order_relaxed) && staging && staging == b->staging &&
                *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(source) + kBufferSize) == kBufferBytes)
                entries = g_rule.Entries();
            b->copied = entries;
            ++g_sum.copies;
            g_sum.wholeCopies += entries == kEntries;
            g_sum.entries += entries;
            if (entries != kEntries) bytes = entries * kEntryBytes;
        }
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_copy(readback, list, source, bytes);
}

void* LockHook(void* readback, uint32_t bytes)
{
    void* const p = g_read(readback, bytes);
    uint32_t limit = kEntries - 1;
    if (p && readback && bytes == kBufferBytes) {
        const uint32_t count = *static_cast<const volatile uint32_t*>(p);
        const uint32_t least = g_least.load(std::memory_order_relaxed);
        AcquireSRWLockExclusive(&g_lock);
        Buffer* b = FindBuffer(readback);
        if (!b) {                            // its copies so far were the game's own, full ones
            if ((b = FindBuffer(nullptr)) != nullptr) *b = Buffer{readback, nullptr, kEntries};
            else g_sum.tableFull = true;     // stays unknown: full copies
        }
        if (b) {
            limit = b->copied - 1;
            if (b->copied == kEntries) b->staging = Staging(readback);
        }
        g_rule.Update(count, least ? least : 65536);
        ++g_sum.lists;
        const uint32_t stock = (std::min)(count, kEntries - 1);  // what the game would read
        g_sum.requests += stock;
        if (stock > limit) {
            ++g_sum.cut;
            g_sum.leftOut += stock - limit;
        }
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_limit.store(limit, std::memory_order_release);
    return p;
}

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    uint8_t* const submit = OneMatch(game.text, kSubmit);
    if (!submit) return "Nanite's readback pass not found";
    uint8_t* const add = RipTarget(submit + kSubmitCall, 1, 5);
    if (!game.text.Contains(add) || !game.text.Contains(add + 0x200)) return "the pass's set-up out of place";
    uint8_t* const table = OneMatch({add, add + 0x200}, kPassTable);
    uint8_t* const vt = table ? RipTarget(table, 3, 7) : nullptr;
    if (!vt || !game.rdata.Contains(vt) || !game.rdata.Contains(vt + 24)) return "the pass's table not found";
    uint8_t* const copy = OneMatch(game.text, kCopy);
    if (!copy) return "the pass's copy call not found";
    bool mine = false;                       // one of the table's first functions holds that call
    for (int i = 0; i < 3; ++i) {
        const uint8_t* f;
        memcpy(&f, vt + 8 * i, 8);
        mine = mine || (f <= copy && copy < f + 0x200);
    }
    if (!mine) return "the copy call is not in Nanite's pass";
    s.copyCall = copy + kCopyCall;
    s.copyFn = RipTarget(s.copyCall, 1, 5);
    if (!game.text.Contains(s.copyFn) || !MatchesAt(s.copyFn, ParsePattern(kEnqueue)) || !OneMatch({s.copyFn, s.copyFn + 0x200}, kSize))
        return "the engine's copy to a staging buffer not as known";
    uint8_t* const lock = OneMatch(game.text, kLock);
    if (!lock) return "the read of the request list not found";
    s.lockCall = lock + kLockCall;
    s.lockFn = RipTarget(s.lockCall, 1, 5);
    if (!game.text.Contains(s.lockFn) || !MatchesAt(s.lockFn, ParsePattern(kLockFn))) return "the staging buffer's lock not as known";
    uint8_t* const limit = OneMatch(game.text, kLimit);
    if (!limit) return "the list's limit not found";
    s.limit = limit + kLimitMov;
    *out = s;
    return nullptr;
}

void LimitStub(StubWriter& w, const void* limit, const void* back)
{
    w.B({0x48, 0xB9}); w.Q(limit);           // mov rcx,&limit
    w.B({0x8B, 0x09});                       // mov ecx,[rcx]  (no flags, no other register)
    w.Jump(back);
}

}  // namespace

bool InstallNaniteReadbackTrim(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: NaniteReadbackTrim unavailable, the game's whole copies stay", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w[3];
    LimitStub(w[0], &g_limit, s.limit + 5);
    w[1].Jump(reinterpret_cast<const void*>(&LockHook));
    w[2].Jump(reinterpret_cast<const void*>(&CopyHook));
    uint8_t* stub[3] = {};
    bool ok = true;
    for (int i = 0; i < 3; ++i) ok = (stub[i] = MakeStub(w[i])) != nullptr && ok;
    uint8_t* const at[3] = {s.limit, s.lockCall, s.copyCall};  // the shorter copy last: never without its limit
    uint8_t before[3][5];
    int written = 0;
    if (ok) {
        g_copy = reinterpret_cast<CopyFn>(s.copyFn);
        g_read = reinterpret_cast<LockFn>(s.lockFn);
        for (; written < 3; ++written) {
            memcpy(before[written], at[written], 5);
            if (!PointSite(at[written], written == 0 ? 0xE9 : 0xE8, stub[written])) break;
        }
        ok = written == 3;
    }
    if (!ok) {
        while (written-- > 0) WriteCode(at[written], before[written]);
        for (uint8_t* p : stub)
            if (p) FreeOwnCode(p);
        return fail("could not write the hooks");
    }
    g_installed = true;
    Log("[%s] installed (off): copy exe+0x%X, read exe+0x%X, limit exe+0x%X", kTag, static_cast<unsigned>(s.copyCall - game.base),
        static_cast<unsigned>(s.lockCall - game.base), static_cast<unsigned>(s.limit - game.base));
    return true;
}

// The sums since the start and the size of the next copy.
void NaniteReadbackTrimSums(NaniteReadbackSums* out)
{
    AcquireSRWLockExclusive(&g_lock);
    *out = g_sum;
    out->next = g_rule.Entries();
    ReleaseSRWLockExclusive(&g_lock);
}

// Monitor thread, with the periodic statistics (none while the key is 0): what was copied since the last line.
void LogNaniteReadbackTrimStats()
{
    if (!g_installed || !g_seenLeast) return;
    NaniteReadbackSums s;
    NaniteReadbackTrimSums(&s);
    const NaniteReadbackSums& r = g_reported;
    const uint64_t lists = s.lists - r.lists, copies = s.copies - r.copies;
    if (!lists || !copies) return;           // the world was not drawn
    Log("[%s] page request copies since the last report: %llu, mean %.0f KB instead of %u, %llu of them whole; %llu lists, mean %.0f of %u entries used, "
        "%llu cut short (%llu requests asked for again later)%s", kTag, copies, static_cast<double>(s.entries - r.entries) * kEntryBytes / 1024 / static_cast<double>(copies),
        kBufferBytes / 1024, s.wholeCopies - r.wholeCopies, lists, static_cast<double>(s.requests - r.requests) / static_cast<double>(lists), kEntries,
        s.cut - r.cut, s.leftOut - r.leftOut, s.tableFull ? "; more staging buffers than known: those stay whole" : "");
    g_reported = s;
}

// Monitor thread, every second.
void SetNaniteReadbackTrim(int trim)
{
    if (!g_installed) return;
    const uint32_t least = LeastOf(trim);
    if (least == g_seenLeast) return;
    LogNaniteReadbackTrimStats();            // what the value until now did
    g_least.store(least, std::memory_order_relaxed);
    g_seenLeast = least;
    NaniteReadbackTrimSums(&g_reported);     // the next line counts from here
    if (least) Log("[%s] NaniteReadbackTrim=%d: at least %u of %u entries", kTag, trim, least, kEntries);
    else Log("[%s] NaniteReadbackTrim=%d: whole copies", kTag, trim);
}

// ---- self-test ----
const char* NaniteReadbackTrimFind(const GameModule& game, uint32_t rva[3])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.copyCall - game.base);
    rva[1] = static_cast<uint32_t>(s.lockCall - game.base);
    rva[2] = static_cast<uint32_t>(s.limit - game.base);
    return nullptr;
}

namespace {
uint32_t g_testBytes = 0;
int g_testCopies = 0;
uint32_t g_testList[4] = {};
void TestCopy(void*, void*, void*, uint32_t bytes) { g_testBytes = bytes; ++g_testCopies; }
void* TestLock(void* readback, uint32_t) { return readback ? g_testList : nullptr; }
void ResetState()
{
    for (Buffer& b : g_buffers) b = Buffer{};
    g_rule = SizeRule{};
    g_sum = NaniteReadbackSums{};
    g_least = 0;
    g_limit = kEntries - 1;
}
}  // namespace

const char* NaniteReadbackTrimTestRun()      // nullptr = all good, else the failing case
{
    const auto keepCopy = g_copy;
    const auto keepRead = g_read;
    g_copy = &TestCopy;
    g_read = &TestLock;
    ResetState();
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    alignas(8) uint8_t rb[10][0x40] = {}, source[0x40] = {};
    int stagings[10];
    const auto put = [](uint8_t* p, size_t off, const auto& v) { memcpy(p + off, &v, sizeof v); };
    for (int i = 0; i < 10; ++i) put(rb[i], kStaging, static_cast<void*>(&stagings[i]));
    put(source, kBufferSize, kBufferBytes);
    int list = 0;
    const auto copy = [&](int i) { g_testBytes = 0xFFFFFFFF; CopyHook(rb[i], &list, source, 0); return g_testBytes; };
    const auto read = [&](int i, uint32_t count) { g_testList[0] = count; return LockHook(rb[i], kBufferBytes) == g_testList ? g_limit.load() : 0; };
    const uint32_t whole = kEntries - 1;

    // key off: always the game's copy and limit, while the rule already follows the lists
    for (int f = 0; f < 200; ++f) ck(copy(f % 4) == 0 && read(f % 4, 1000) == whole, "nanitereq: key off: whole copies, the game's limit");
    ck(g_rule.Entries() == 65536, "nanitereq: short lists: the size settles at the least one");
    // on: a known buffer trimmed, its limit follows its own copy
    g_least = 65536;
    ck(copy(0) == 65536 * kEntryBytes, "nanitereq: on: a known buffer gets the short copy");
    ck(read(1, 1000) == whole, "nanitereq: a buffer whose last copy was whole keeps the game's limit");
    ck(read(0, 1000) == 65535, "nanitereq: a short copy limits the list");
    ck(copy(5) == 0, "nanitereq: a buffer never read (another pass's, or a new one): the game's copy");
    ck(read(5, 1000) == whole && copy(5) == 65536 * kEntryBytes, "nanitereq: a new buffer: whole first, short after its first read");
    // a new staging buffer behind a known readback
    put(rb[0], kStaging, static_cast<void*>(&stagings[9]));
    ck(copy(0) == 0 && read(0, 1000) == whole && copy(0) == 65536 * kEntryBytes, "nanitereq: another staging buffer: whole first");
    void* none = nullptr;
    put(rb[0], kStaging, none);
    ck(copy(0) == 0, "nanitereq: no staging buffer yet: whole");
    put(rb[0], kStaging, static_cast<void*>(&stagings[9]));
    // another source size, a size given by the caller
    put(source, kBufferSize, kBufferBytes / 2);
    ck(copy(1) == 0, "nanitereq: a source of another size: the game's copy");
    put(source, kBufferSize, kBufferBytes);
    CopyHook(rb[1], &list, source, 4096);
    ck(g_testBytes == 4096, "nanitereq: a size given by the game is kept");
    ck(LockHook(nullptr, kBufferBytes) == nullptr && g_limit == whole, "nanitereq: nothing locked: the game's limit");
    // near the limit: the next copy is whole at once; nothing is read past the copy
    copy(1);
    read(1, 1000);
    ck(copy(1) == 65536 * kEntryBytes, "nanitereq: short again");
    const uint64_t cut = g_sum.cut;
    ck(read(1, 60000) == 65535 && g_sum.cut == cut, "nanitereq: 60,000 of 65,535: nothing cut");
    ck(copy(1) == 0, "nanitereq: with the headroom gone the next copy is whole");
    read(1, 1000);
    ck(copy(1) == 65536 * kEntryBytes && read(1, 200000) == 65535 && g_sum.cut == cut + 1 && g_sum.leftOut >= 200000 - 65535, "nanitereq: a jump: cut and counted");
    ck(copy(1) == 0 && read(1, 200000) == whole, "nanitereq: ... then whole");
    read(1, 200000);
    ck(g_rule.Entries() >= 250000, "nanitereq: long lists: the size grows");
    ck(read(1, 0xFFFFFFFF) == whole && g_rule.Entries() == kEntries, "nanitereq: an overflowing count: whole");
    // back down, 2 % a list after the rest and 30 more
    int n = 0;
    while (g_rule.Entries() > 65536 && n < 10000) { read(1, 2000); ++n; }
    ck(n > static_cast<int>(kRest) + 60 && n < static_cast<int>(kRest) + 130, "nanitereq: shrinks in about 100 lists after the rest");
    // a long list every few frames, read four frames late: only those already under way are cut, never again and again
    for (const int every : {2, 3, 5, 7, 50, 500}) {
        g_rule = SizeRule{};
        for (int f = 0; f < 200; ++f) { read(f % 4, 1000); copy(f % 4); }
        ck(g_rule.Entries() == 65536, "nanitereq: settled before the long lists");
        const uint64_t before = g_sum.cut;
        for (int f = 200; f < 3000; ++f) { read(f % 4, f >= 204 && (f - 4) % every == 0 ? 100000 : 1000); copy(f % 4); }
        ck(g_sum.cut - before >= 1 && g_sum.cut - before <= 2, "nanitereq: a long list every few frames: cut again and again");
    }
    g_rule = SizeRule{};
    for (int f = 0; f < 200; ++f) read(1, 2000);
    // another least size, then off
    g_least = 16384;
    for (int f = 0; f < 200; ++f) read(1, 2000);
    ck(copy(1) == 16384 * kEntryBytes && read(1, 2000) == 16383, "nanitereq: the least size is the key's");
    copy(2);
    g_least = 0;
    ck(copy(1) == 0 && read(1, 2000) == whole && read(2, 2000) == 16383, "nanitereq: off: whole copies; a short one still under way keeps its limit");
    // more buffers than the table holds
    for (int i = 0; i < 10; ++i) read(i, 10);
    g_least = 65536;
    ck(g_sum.tableFull && copy(9) == 0 && read(9, 10) == whole, "nanitereq: a buffer that does not fit the table: whole");
    ck(LeastOf(0) == 0 && LeastOf(-1) == 0 && LeastOf(1) == 65536 && LeastOf(2) == 65536 && LeastOf(300) == 65536, "nanitereq: the key's values");

    // the limit's stub as real code
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (mem) {
        StubWriter stub, back;
        static uint32_t limit;
        LimitStub(stub, &limit, mem + 512);
        back.B({0x39, 0x0A, 0x0F, 0x42, 0x0A, 0x8B, 0xC1, 0xC3});  // cmp [rdx],ecx; cmovb ecx,[rdx] (the game's); mov eax,ecx; ret
        memcpy(mem, stub.code, stub.n);
        memcpy(mem + 512, back.code, back.n);
        FlushInstructionCache(GetCurrentProcess(), mem, 4096);
        const auto run = [&](uint32_t count, uint32_t l) { limit = l; return reinterpret_cast<uint32_t (*)(void*, const uint32_t*)>(mem)(nullptr, &count); };
        ck(run(5, 65535) == 5 && run(70000, 65535) == 65535 && run(70000, whole) == 70000 && run(0xFFFFFFFF, whole) == whole, "nanitereq: the limit stub");
        VirtualFree(mem, 0, MEM_RELEASE);
    } else ck(false, "nanitereq: no memory for the stub test");
    ResetState();
    g_copy = keepCopy;
    g_read = keepRead;
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks where the three sites lead, puts the bytes back.
const char* NaniteReadbackTrimTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[3] = {s.limit, s.lockCall, s.copyCall};
    const void* const to[3] = {s.limit + 5, reinterpret_cast<const void*>(&LockHook), reinterpret_cast<const void*>(&CopyHook)};
    const size_t jump[3] = {12, 0, 0};
    uint8_t before[3][5];
    for (int i = 0; i < 3; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallNaniteReadbackTrim(false) ? "nanitereq: installed although the game runs already" : nullptr;
    for (int i = 0; i < 3 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "nanitereq: bytes changed by a refused install";
    if (!bad && !InstallNaniteReadbackTrim(true)) bad = "nanitereq: install failed";
    for (int i = 0; i < 3 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        if (at[i][0] != (i == 0 ? 0xE9 : 0xE8) || !IsOwnCode(stub)) { bad = "nanitereq: a site does not lead to its stub"; break; }
        const void* target;
        memcpy(&target, stub + jump[i] + 6, 8);
        if (stub[jump[i]] != 0xFF || stub[jump[i] + 1] != 0x25 || target != to[i]) bad = "nanitereq: a stub does not lead on as it should";
    }
    if (!bad && g_least != 0) bad = "nanitereq: installed but not off";
    if (!bad) {
        SetNaniteReadbackTrim(1);
        if (g_least != 65536) bad = "nanitereq: key 1 does not switch it on";
        SetNaniteReadbackTrim(0);
        if (g_least != 0) bad = "nanitereq: key 0 does not switch it off";
    }
    for (int i = 0; i < 3; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 3 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "nanitereq: bytes not put back";
    g_installed = false;
    return bad;
}

}  // namespace opf
