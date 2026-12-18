// SaveDataBulk: the save-data objects of a save written with the same bytes and less work (S-079).
//
// When the game saves, the save system (VAltarSaveSystem) writes every registered save-data object
// (VAltarSaveSystem.AltarSaveDataArray, VBaseAltarSaveData subclasses) into a byte array of the new VAltarSaveGame, on
// the game thread, inside the save frame (build 19115871: exe+0x48AB840, called from exe+0x48AE220). Per object it makes
// an FMemoryWriter over an empty TArray<uint8>, wraps it in an FObjectAndNameAsStringProxyArchive and calls the
// object's Serialize: tagged property serialisation in which every FName, property tags included, is written as a
// string (FName::ToString, a temporary FString, the FString writer), and the writer's array grows step by step. With a
// 2.8 MB save that is about two thirds of a 113 ms save frame (savetimers, 2026-12-10).
//
// The fix keeps the bytes the same and removes two kinds of repeated work:
// 1. the object's Serialize call is redirected through a thunk that first reserves the writer's array to the size the
//    same object's data had at the previous save (TArray::ResizeTo of the game, exe+0xD8B490: only the capacity
//    changes; what is written and its length are the game's);
// 2. while that call runs, the proxy archive's FName writer (its vtable slot) remembers, per FName, the bytes the
//    game's writer appended to the array (int32 length + characters) and appends the same bytes again for the next
//    occurrence of that FName instead of converting it once more. The memory is dropped at every new save.
// Only the proxy archive the thunk was given, on the thread that runs it, while it saves and writes into the plain
// FMemoryWriter made by exe+0x48AB840, takes the second path; every other use of that archive class goes to the game's
// function; a call on any thread other than the first fixed call's (the game thread), or nested, goes the game's way too.
// The remembered bytes are dropped when the writer's string flags (ForceUnicode, byte swap) change, and the previous sizes keep
// only the objects written in the last save. Installed only while the game starts (both patterns found or nothing is written); then live.
#include "common.h"

#include <atomic>
#include <cstring>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace opf {
namespace {

// exe+0x48ABAD8 (inside exe+0x48AB840): lea rax,[FMemoryWriter vtable]; ... lea rax,[proxy vtable]; mov byte [rbp+D8h],1;
// mov [rbp+40h],rax; lea rdx,[rbp+40h]; mov rax,[rdi]; mov rcx,rdi; call [rax+0D0h] (UObject::Serialize(proxy)); ...
constexpr char kSerializeSite[] =
    "48 8D 05 ?? ?? ?? ?? 48 8D 55 90 48 89 45 90 48 8D 4D 40 E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? C6 85 D8 00 00 00 01 "
    "48 89 45 40 48 8D 55 40 48 8B 07 48 8B CF FF 90 D0 00 00 00 48 8D 4D 40 E8";
constexpr size_t kSiteAnchor = 31;      // C6 85 D8 00 00 00 01
constexpr size_t kWriterLea = 0, kProxyLea = 24, kCallSite = 46, kCallLen = 12;
// +0xAE: xor r8d,r8d; lea rcx,[rbx+8]; mov edx,edi; call TArray<uint8>::ResizeTo; mov rcx,[rbx+8]; mov r8,rdi; mov rdx,r14; call memcpy
constexpr size_t kResizeSite = 0xAE;
constexpr char kResizeCall[] = "45 33 C0 48 8D 4B 08 8B D7 E8 ?? ?? ?? ?? 48 8B 4B 08 4C 8B C7 49 8B D6 E8";
constexpr size_t kResizeCallOff = 9;
// FNameAsStringProxyArchive::operator<<(FName&) (exe+0xF21B70): saving = FName::ToString + operator<<(FArchive&, FString&)
// on the inner archive at +0x90.
constexpr char kNameWriter[] =
    "48 89 5C 24 10 57 48 83 EC 30 F6 41 28 01 48 8B FA 48 8D 54 24 20 48 8B D9 74 ?? 48 8B 89 90 00 00 00 33 C0";
constexpr size_t kInnerOff = 0x90;          // proxy archive: the inner archive
constexpr size_t kWriterOffset = 0x90;      // FMemoryWriter: int64 Offset
constexpr size_t kWriterArray = 0x98;       // FMemoryWriter: TArray<uint8>*
constexpr size_t kArFlags = 0x28;           // FArchive: bit 0 = ArIsLoading, bit 7 = ArForceUnicode
constexpr size_t kArFlags2 = 0x2A;          // FArchive: bit 0 = ArForceByteSwapping
constexpr size_t kSerializeSlot = 0x170 / 8;  // FArchive::Serialize(void*, int64)

struct ByteArray {
    uint8_t* data;
    int32_t num, max;
};
using SerializeObjFn = void (*)(void* obj, void* ar);
using NameWriterFn = void* (*)(void* ar, const uint64_t* name);
using ResizeToFn = void (*)(ByteArray* arr, int32_t newMax, int32_t oldMax);
using ArSerializeFn = void (*)(void* ar, const void* data, int64_t n);

NameWriterFn g_nameOrig = nullptr;
ResizeToFn g_resizeTo = nullptr;
void* g_writerVtable = nullptr;
bool g_installed = false;
std::atomic<int> g_mode{0};
std::atomic<bool> g_timers{false};
std::atomic<bool> g_broken{false};  // verify found a difference: off for the session
std::atomic<DWORD> g_thread{0};     // the thread of the first fixed call (the game thread): any other thread goes the game's way
uint8_t* g_site = nullptr;          // the redirected call (self-test)

thread_local void* t_proxy = nullptr;  // the proxy archive of the Serialize call the thunk runs (memo active)
thread_local int t_memo = 0;

struct NameBytes {
    uint32_t at, len;  // into g_pool
};
std::unordered_map<uint64_t, NameBytes> g_names;  // game thread only (the save's serialisation)
std::vector<uint8_t> g_pool;
uint32_t g_memoFlags = 0;  // the inner writer's ForceUnicode / byte-swap bits the remembered bytes were written with
struct LastSize {
    int32_t bytes;
    uint32_t save;
};
std::unordered_map<void*, LastSize> g_lastSize;  // save-data object -> its bytes at the previous save (entries of the last two saves)
constexpr size_t kMaxObjects = 1024;             // bound: more distinct objects than this in two saves -> start again
uint32_t g_save = 0;
uint64_t g_lastCall = 0;
// per-save counters (game thread), reported by the stats tick; counted only with the timers on (Counting(), #84: the public
// build never reports them), except verify's (lab, mode 2)
std::atomic<uint64_t> s_objects{0}, s_bytes{0}, s_ticks{0}, s_reserved{0}, s_hits{0}, s_misses{0}, s_verified{0}, s_different{0};

bool Counting() { return g_timers.load(std::memory_order_relaxed); }

uint64_t Ticks()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
uint64_t TicksPerSecond()
{
    static const uint64_t f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return static_cast<uint64_t>(q.QuadPart); }();
    return f;
}
double Ms(uint64_t ticks) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(TicksPerSecond()); }

uint32_t WriterFlags(const uint8_t* w) { return (w[kArFlags] & 0x80u) | ((w[kArFlags2] & 1u) << 8); }
uint8_t* Inner(void* proxy) { return *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(proxy) + kInnerOff); }
bool PlainWriter(const uint8_t* w) { return w && *reinterpret_cast<void* const*>(w) == g_writerVtable; }
ByteArray* WriterArray(uint8_t* w) { return *reinterpret_cast<ByteArray**>(w + kWriterArray); }
int64_t& WriterOffset(uint8_t* w) { return *reinterpret_cast<int64_t*>(w + kWriterOffset); }

void* NameWriterHook(void* ar, const uint64_t* name)
{
    if (ar != t_proxy || !t_memo || (static_cast<uint8_t*>(ar)[kArFlags] & 1)) return g_nameOrig(ar, name);
    uint8_t* const w = Inner(ar);
    if (const uint32_t f = WriterFlags(w); f != g_memoFlags) {  // other string encoding / byte order: other bytes
        g_names.clear();
        g_pool.clear();
        g_memoFlags = f;
    }
    const auto it = g_names.find(*name);
    if (it != g_names.end()) {
        const auto ser = reinterpret_cast<ArSerializeFn>((*reinterpret_cast<void***>(w))[kSerializeSlot]);
        ser(w, g_pool.data() + it->second.at, it->second.len);
        if (Counting()) s_hits.fetch_add(1, std::memory_order_relaxed);
        return ar;
    }
    const int64_t off0 = WriterOffset(w);
    void* const r = g_nameOrig(ar, name);
    const int64_t off1 = WriterOffset(w);
    const ByteArray* const a = WriterArray(w);
    // remembered only if the game's writer appended at the end of the array (the usual case) and something small
    if (off1 > off0 && off1 - off0 <= 4096 && off1 == a->num) {
        const uint32_t at = static_cast<uint32_t>(g_pool.size());
        g_pool.insert(g_pool.end(), a->data + off0, a->data + off1);
        g_names.emplace(*name, NameBytes{at, static_cast<uint32_t>(off1 - off0)});
    }
    if (Counting()) s_misses.fetch_add(1, std::memory_order_relaxed);
    return r;
}

void RunFix(void* obj, void* proxy, uint8_t* w)
{
    ByteArray* const a = WriterArray(w);
    const auto last = g_lastSize.find(obj);
    if (last != g_lastSize.end() && a->max < last->second.bytes && last->second.bytes > 0) {
        g_resizeTo(a, last->second.bytes, a->max);
        if (Counting()) s_reserved.fetch_add(1, std::memory_order_relaxed);
    }
    t_proxy = proxy;
    t_memo = 1;
    (*reinterpret_cast<SerializeObjFn*>(*reinterpret_cast<uint8_t**>(obj) + 0xD0))(obj, proxy);
    t_memo = 0;
    t_proxy = nullptr;
}

// The redirected call: UObject::Serialize(proxy) of exe+0x48AB840's loop.
void SerializeThunk(void* obj, void* proxy)
{
    const auto stock = *reinterpret_cast<SerializeObjFn*>(*reinterpret_cast<uint8_t**>(obj) + 0xD0);
    const int mode = g_mode.load(std::memory_order_relaxed);
    uint8_t* const w = Inner(proxy);
    ByteArray* const a = PlainWriter(w) ? WriterArray(w) : nullptr;
    if (!mode || g_broken.load(std::memory_order_relaxed) || !a || a->num != 0 || WriterOffset(w) != 0 || t_proxy) {
        stock(obj, proxy);
        return;
    }
    const DWORD me = GetCurrentThreadId();
    DWORD owner = 0;
    if (!g_thread.compare_exchange_strong(owner, me) && owner != me) {  // only ever the thread of the first fixed call
        stock(obj, proxy);
        return;
    }
    const uint64_t t0 = Ticks();
    if (t0 - g_lastCall > TicksPerSecond()) {  // a new save: names remembered for one save only
        g_names.clear();
        g_pool.clear();
        ++g_save;  // sizes kept from the previous save only: objects gone after a load are dropped
        for (auto it = g_lastSize.begin(); it != g_lastSize.end();)
            it = it->second.save + 1 < g_save ? g_lastSize.erase(it) : std::next(it);
        if (g_lastSize.size() > kMaxObjects) g_lastSize.clear();
    }
        RunFix(obj, proxy, w);
    g_lastSize[obj] = LastSize{a->num, g_save};
    g_lastCall = Ticks();  // the save boundary (a new save after a second without a call): always
    if (Counting()) {
        s_objects.fetch_add(1, std::memory_order_relaxed);
        s_bytes.fetch_add(static_cast<uint64_t>(a->num), std::memory_order_relaxed);
        s_ticks.fetch_add(g_lastCall - t0, std::memory_order_relaxed);
    }
}

bool Fail(const char* why)
{
    Log("[savedata] %s: SaveDataBulk unavailable", why);
    return false;
}

}  // namespace

bool InstallSaveDataBulk(bool beforeGameCode)
{
    if (g_installed) return true;
    const GameModule& game = Game();
    const std::vector<uint8_t*> sites = FindAll(game.text, ParsePattern(kSerializeSite));
    if (sites.size() != 1) {
        Log("[savedata] the save-data Serialize call found %zu times (expected 1): SaveDataBulk unavailable", sites.size());
        return false;
    }
    uint8_t* const site = sites[0];
    if (!MatchesAt(site + kResizeSite, ParsePattern(kResizeCall))) return Fail("the array ResizeTo call after it is not as expected");
    void* const writerVtable = RipTarget(site + kWriterLea, 3, 7);
    void** const proxyVtable = reinterpret_cast<void**>(RipTarget(site + kProxyLea, 3, 7));
    uint8_t* const resizeTo = RipTarget(site + kResizeSite + kResizeCallOff, 1, 5);
    if (!game.rdata.Contains(writerVtable) || !game.rdata.Contains(proxyVtable) || !game.text.Contains(resizeTo))
        return Fail("the writer / proxy vtables or ResizeTo are not where expected");
    const Pattern nameWriter = ParsePattern(kNameWriter);
    void** slot = nullptr;
    int slots = 0;
    for (int i = 0; i < 0x80 && game.rdata.Contains(proxyVtable + i); ++i) {
        uint8_t* const f = static_cast<uint8_t*>(proxyVtable[i]);
        if (!game.text.Contains(f)) break;
        if (game.text.Contains(f + nameWriter.size()) && MatchesAt(f, nameWriter)) {
            slot = proxyVtable + i;
            ++slots;
        }
    }
    if (slots != 1) {
        Log("[savedata] the proxy archive's FName writer found in %d vtable slots (expected 1): SaveDataBulk unavailable", slots);
        return false;
    }
    if (!beforeGameCode) return Fail("only installed while the game starts");
    // the call site: mov rax,[rdi]; mov rcx,rdi; call [rax+0D0h] (12 bytes) -> mov rcx,rdi; call thunk; nop x4
    uint8_t* const region = AllocNearGame(16);
    if (!region) return Fail("no memory near the game's code");
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const target = reinterpret_cast<void*>(&SerializeThunk);
    memcpy(region, jmpAbs, sizeof jmpAbs);
    memcpy(region + sizeof jmpAbs, &target, sizeof target);
    DWORD old;
    VirtualProtect(region, 16, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 16);
    uint8_t* const call = site + kCallSite;
    const int64_t rel = region - (call + 3 + 5);
    if (rel != static_cast<int32_t>(rel)) return Fail("the thunk is out of reach");
    const int32_t rel32 = static_cast<int32_t>(rel);
    uint8_t code[kCallLen] = {0x48, 0x8B, 0xCF, 0xE8, 0, 0, 0, 0, 0x0F, 0x1F, 0x40, 0x00};
    memcpy(code + 4, &rel32, 4);
    g_writerVtable = writerVtable;
    g_resizeTo = reinterpret_cast<ResizeToFn>(resizeTo);
    g_nameOrig = reinterpret_cast<NameWriterFn>(*slot);
    if (!WritePointer(slot, reinterpret_cast<void*>(&NameWriterHook))) return Fail("the FName writer slot could not be written");
    if (!WriteCode(call, std::span<const uint8_t>(code, kCallLen))) {
        WritePointer(slot, reinterpret_cast<void*>(g_nameOrig));
        return Fail("the Serialize call could not be redirected");
    }
    g_installed = true;
    g_site = call;
    Log("[savedata] save-data Serialize call exe+0x%llX redirected, FName writer slot exe+0x%llX (exe+0x%llX), ResizeTo exe+0x%llX: SaveDataBulk installed",
        static_cast<unsigned long long>(call - game.base), static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(slot) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(g_nameOrig) - game.base),
        static_cast<unsigned long long>(resizeTo - game.base));
    return true;
}

void SetSaveDataBulk(int mode, bool timers)
{
    if (mode) mode = 1;
    if (g_mode.exchange(mode) != mode && g_installed)
        Log("[savedata] SaveDataBulk %d%s", mode, mode == 2 ? " (verify: each object written both ways and compared)" : "");
    g_timers = timers;
}

void LogSaveDataBulkStats()
{
    const uint64_t n = s_objects.exchange(0), b = s_bytes.exchange(0), t = s_ticks.exchange(0), r = s_reserved.exchange(0),
                   h = s_hits.exchange(0), m = s_misses.exchange(0), v = s_verified.exchange(0), d = s_different.exchange(0);
    if (!n && !v && !d) return;  // timers off: only verify counts (lab)
    if (g_timers.load(std::memory_order_relaxed) || d)
        Log("[savedata] since last report: %llu save-data objects written (%llu bytes, %.1f ms on the game thread), %llu arrays reserved, "
            "FNames %llu reused / %llu converted; verify %llu identical, %llu different; SaveDataBulk %d",
            static_cast<unsigned long long>(n), static_cast<unsigned long long>(b), Ms(t), static_cast<unsigned long long>(r),
            static_cast<unsigned long long>(h), static_cast<unsigned long long>(m), static_cast<unsigned long long>(v),
            static_cast<unsigned long long>(d), g_broken.load() ? 0 : g_mode.load());
}

// Self-test: the thunk and the FName writer on fakes (a fake writer with the game's layout, fake objects whose Serialize
// writes FNames through the hooked writer and raw bytes), compared with the same calls the game's way.
void SaveDataBulkTestSetup(void* writerVtable, void* nameOrig, void* resizeTo)
{
    g_writerVtable = writerVtable;
    g_nameOrig = reinterpret_cast<NameWriterFn>(nameOrig);
    g_resizeTo = reinterpret_cast<ResizeToFn>(resizeTo);
    g_lastSize.clear();
    g_names.clear();
    g_pool.clear();
    g_memoFlags = 0;
    g_broken = false;
    g_thread = 0;
    g_lastCall = 0;
    g_timers = writerVtable != nullptr;  // counting on for the checks that read the counters (SaveDataBulkTestPeek)
}
void SaveDataBulkTestTimers(bool on) { g_timers = on; }
void SaveDataBulkTestCall(void* obj, void* proxy, int mode)
{
    g_mode = mode;
    SerializeThunk(obj, proxy);
}
void* SaveDataBulkTestNameHook() { return reinterpret_cast<void*>(&NameWriterHook); }
bool SaveDataBulkTestBroken() { return g_broken.load(); }
uint8_t* SaveDataBulkTestSite() { return g_site; }
void SaveDataBulkTestPeek(uint64_t& objects, uint64_t& hits, size_t& sizes)
{
    objects = s_objects.load();
    hits = s_hits.load();
    sizes = g_lastSize.size();
}
void SaveDataBulkTestNewSave() { g_lastCall = 0; }  // the next call starts a new save

}  // namespace opf
