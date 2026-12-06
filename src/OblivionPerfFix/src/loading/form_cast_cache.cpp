// FormCastCache (worker s058cut, 2026-12-03; S-058): the old engine's per-form "component table" (26 dynamic_casts of a
// form to each of its component types) is filled from a cache per form class instead of running the 26 casts each time.
//
// What the game does (game behaviour, also without OblivionPerfFix; our reading of build 19115871): the function at
// exe+0x692E4D0 (table, form) clears a table of 26 pointers (0xD0 bytes) and fills it: entry 0 = the form itself, entries
// 1-25 = __RTDynamicCast(form, 0, TESForm, <component type i>, false) for 25 fixed component types (TESAIForm ...
// TESModelList). The old engine calls it from its per-form steps (exe+0x6610A30 and three siblings), at start-up for every
// form record its data load reads (tens of thousands), on the old engine's thread while the start-up screen is black and
// the game thread waits for it: 0.1-0.2 s of that wait in our start-up samples (findings `s058probe`). Each
// __RTDynamicCast walks the form class's RTTI base-class list comparing type names, so the 25 casts of one form cost
// microseconds.
//
// What this does: the function's entry jumps to ours. The first time a form class is seen (its vtable pointer, the key),
// the game's own function runs and its 26 results are stored as offsets from the form (or "null"); later forms of the same
// class get the 26 entries written from those offsets. A form class is cached only when its RTTI shows that the casts can
// depend on nothing but the class (below); any other class, a null form or a full cache runs the game's function.
// Identical: the MSVC runtime's __RTDynamicCast (vcruntime rtti.cpp) finds the complete object at form - COL.offset
// (plus a vtordisp read from the object only when COL.cdOffset != 0), picks the base-class descriptor from the class's
// hierarchy descriptor (RTTI data in .rdata, reached through vtable[-1]; read-only), and returns complete object +
// PMD offset of that base, where the PMD offset reads the object (its virtual-base table) only when the descriptor's pdisp
// is >= 0, i.e. only for virtual inheritance. We cache a class only when its COL is the game's own (in its .rdata,
// signature 1, image base from pSelf = the game's), COL.cdOffset == 0, the hierarchy has no virtual inheritance (attribute
// bit 2 clear) and every base-class descriptor has pdisp < 0. Then each cast's result is null for every object of the
// class or form + a constant (mdisp - COL.offset): exactly what the cache writes. Entry 0 is the form itself (offset 0).
// The function's code is matched whole at install (the table size, the 26-way switch, each case's argument registers and
// the one __RTDynamicCast import thunk), so its meaning is checked, not assumed. Our hook also returns entry 25 in rax as
// the game's function leaves it there (no caller reads it).
//
// Key FormCastCache: 0 = the game's casts every time; 1 = the cache. Start-up install only (version.dll route); with it
// installed 1 -> 0 live goes back to the game's casts. Lab: 2 = compare (the game's function runs and its table is kept;
// the cached table is built alongside and every entry compared; mismatches counted and logged).
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// exe+0x692E4D0 up to the end of case 0: prologue; mov rsi,rdx; memset(rcx, 0, 0xD0); xor ebp,ebp; lea r14,[image base];
// mov edi,ebp; the loop: cmp edi,19h; ja; movsxd; mov ecx,[r14+rax*4+table]; add rcx,r14; jmp rcx;
// case 0: inc edi; mov [rbx],rsi; add rbx,8; jmp loop
constexpr char kFill[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 48 8B F2 41 B8 D0 00 00 00 33 D2 48 8B D9 "
    "E8 ?? ?? ?? ?? 33 ED 4C 8D 35 ?? ?? ?? ?? 8B FD 0F 1F 84 00 00 00 00 00 83 FF 19 0F 87 ?? ?? ?? ?? 48 63 C7 41 8B 8C 86 "
    "?? ?? ?? ?? 49 03 CE FF E1 FF C7 48 89 33 48 83 C3 08 EB DC";
constexpr size_t kMemsetCall = 0x28;  // call: the game's memset wrapper (movzx edx,dl; jmp -> jmp [vcruntime140!memset])
constexpr size_t kLeaBase = 0x2F;    // lea r14,[rip+disp32] = the image base (7 bytes)
constexpr size_t kLoop = 0x40;       // cmp edi,19h
constexpr size_t kJumpDisp = 0x50;   // the jump table's disp32 in mov ecx,[r14+rax*4+disp32]
constexpr size_t kCase0 = 0x59;      // inc edi; mov [rbx],rsi; ...
constexpr size_t kPrologue = 10;     // mov [rsp+8],rbx; mov [rsp+10h],rbp: moved to the trampoline (no rip-relative bytes)
constexpr int kEntries = 26;
// one cast case: lea r9,[rip+target type]; mov [rsp+20h],ebp; lea r8,[rip+TESForm]; xor edx,edx; mov rcx,rsi; call thunk
constexpr char kCase[] = "4C 8D 0D ?? ?? ?? ?? 89 6C 24 20 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B CE E8 ?? ?? ?? ??";
constexpr size_t kCaseLen = 28;
// after the call: inc edi; mov [rbx],rax; add rbx,8; jmp loop (rel32 or rel8)  |  the last case: mov [rbx],rax; epilogue
constexpr char kCaseNext[] = "FF C7 48 89 03 48 83 C3 08";
constexpr char kCaseLast[] = "48 89 03 48 8B 5C 24 40";

using FillFn = uint64_t (*)(void** table, uint8_t* form);

struct Entry {
    std::atomic<uintptr_t> key{0};  // the vtable pointer; kBusy while being written
    bool refused = false;           // the class is not cacheable: the game's function every time (verdict kept, RTTI not re-read)
    uint32_t nullMask = 0;          // bit i: entry i is null
    int32_t delta[kEntries] = {};   // entry i = form + delta[i]
};
constexpr uintptr_t kBusy = 1;
constexpr size_t kSlots = 1024;     // form classes (a few hundred at most); full -> the game's function
Entry g_cache[kSlots];

bool g_installed = false;
std::atomic<int> g_mode{0};
FillFn g_orig = nullptr;
const GameModule* g_game = nullptr;
std::atomic<uint64_t> s_hits{0}, s_firsts{0}, s_uncacheable{0}, s_full{0}, s_nulls{0}, s_compared{0}, s_mismatch{0}, s_lines{0};

size_t SlotOf(uintptr_t key) { return static_cast<size_t>((key >> 3) * 0x9E3779B97F4A7C15ull >> 54) & (kSlots - 1); }

const Entry* Find(uintptr_t key)
{
    size_t i = SlotOf(key);
    for (size_t n = 0; n < kSlots; ++n, i = (i + 1) & (kSlots - 1)) {
        const uintptr_t k = g_cache[i].key.load(std::memory_order_acquire);
        if (k == key) return &g_cache[i];
        if (k == 0) return nullptr;
    }
    return nullptr;
}

template <class T>
const T* At(uintptr_t imageBase, uint32_t rva) { return reinterpret_cast<const T*>(imageBase + rva); }

// Whether every dynamic_cast of an object with this vtable depends on the vtable only (see the file comment).
bool Cacheable(const void* vptr)
{
    const GameModule& g = *g_game;
    if (!g.rdata.Contains(vptr)) return false;
    const uint8_t* const col = *(reinterpret_cast<const uint8_t* const*>(vptr) - 1);
    if (!g.rdata.Contains(col) || !g.rdata.Contains(col + 0x18)) return false;
    uint32_t sig, offset, cdOffset, chdRva, selfRva;
    memcpy(&sig, col + 0x00, 4);
    memcpy(&offset, col + 0x04, 4);
    memcpy(&cdOffset, col + 0x08, 4);
    memcpy(&chdRva, col + 0x10, 4);
    memcpy(&selfRva, col + 0x14, 4);
    (void)offset;
    if (sig != 1 || cdOffset != 0) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(col) - selfRva;
    if (base != reinterpret_cast<uintptr_t>(g.base)) return false;
    const uint8_t* const chd = At<uint8_t>(base, chdRva);
    if (!g.rdata.Contains(chd) || !g.rdata.Contains(chd + 0x0F)) return false;
    uint32_t attributes, numBases, bcaRva;
    memcpy(&attributes, chd + 0x04, 4);
    memcpy(&numBases, chd + 0x08, 4);
    memcpy(&bcaRva, chd + 0x0C, 4);
    if (attributes & 2) return false;  // CHD_VIRTINH
    if (numBases == 0 || numBases > 256) return false;
    const uint32_t* const bca = At<uint32_t>(base, bcaRva);
    if (!g.rdata.Contains(bca) || !g.rdata.Contains(reinterpret_cast<const uint8_t*>(bca + numBases) - 1)) return false;
    for (uint32_t i = 0; i < numBases; ++i) {
        const uint8_t* const bcd = At<uint8_t>(base, bca[i]);
        if (!g.rdata.Contains(bcd) || !g.rdata.Contains(bcd + 0x13)) return false;
        int32_t pdisp;
        memcpy(&pdisp, bcd + 0x0C, 4);  // {pTypeDescriptor, numContainedBases, PMD {mdisp, pdisp, vdisp}, attributes}
        if (pdisp >= 0) return false;
    }
    return true;
}

// The game's table of one form -> a cache entry for its vtable (first sight).
// A refused class gets an entry too (refused = true): its verdict depends on the vtable's RTTI only, so it is not re-checked.
void Remember(uintptr_t key, const uint8_t* form, void* const* table)
{
    bool refused = !Cacheable(reinterpret_cast<const void*>(key)) || table[0] != form;
    uint32_t mask = 0;
    int32_t delta[kEntries] = {};
    for (int i = 0; i < kEntries && !refused; ++i) {
        if (!table[i]) { mask |= 1u << i; continue; }
        const int64_t d = static_cast<const uint8_t*>(table[i]) - form;
        if (d != static_cast<int32_t>(d)) refused = true;
        else delta[i] = static_cast<int32_t>(d);
    }
    if (refused) s_uncacheable.fetch_add(1, std::memory_order_relaxed);
    // Two threads seeing a new class at once may both insert it (a slot marked busy is skipped): the second entry is never
    // found (probing stops at the first), harmless, and costs one slot.
    size_t i = SlotOf(key);
    for (size_t n = 0; n < kSlots; ++n, i = (i + 1) & (kSlots - 1)) {
        uintptr_t k = g_cache[i].key.load(std::memory_order_acquire);
        if (k == key) return;  // another thread was first
        if (k != 0) continue;
        if (!g_cache[i].key.compare_exchange_strong(k, kBusy, std::memory_order_acq_rel)) {
            if (k == key) return;
            continue;
        }
        g_cache[i].refused = refused;
        g_cache[i].nullMask = mask;
        memcpy(g_cache[i].delta, delta, sizeof delta);
        g_cache[i].key.store(key, std::memory_order_release);
        if (!refused) s_firsts.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    s_full.fetch_add(1, std::memory_order_relaxed);
}

uint64_t WriteFrom(const Entry& e, void** table, uint8_t* form)
{
    for (int i = 0; i < kEntries; ++i) table[i] = (e.nullMask >> i) & 1 ? nullptr : form + e.delta[i];
    return reinterpret_cast<uint64_t>(table[kEntries - 1]);
}

}  // namespace

// The entry's target (public for the self-test).
uint64_t FormCastCacheFill(void** table, uint8_t* form)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0 || !form) {
        if (form == nullptr && mode != 0) s_nulls.fetch_add(1, std::memory_order_relaxed);
        return g_orig(table, form);
    }
    const uintptr_t key = *reinterpret_cast<const uintptr_t*>(form);
    const Entry* const e = Find(key);
    if (e && e->refused) {
        s_uncacheable.fetch_add(1, std::memory_order_relaxed);
        return g_orig(table, form);
    }
    if (e) {
        s_hits.fetch_add(1, std::memory_order_relaxed);
        return WriteFrom(*e, table, form);
    }
    const uint64_t r = g_orig(table, form);
    Remember(key, form, table);
    return r;
}

namespace {

struct Found {
    uint8_t* fn = nullptr;
    void** castSlot = nullptr;
};

bool Discover(const GameModule& game, Found* f, const char** why)
{
    const auto hits = FindAll(game.text, ParsePattern(kFill));
    if (hits.size() != 1) { *why = "the form component table was not found once"; return false; }
    uint8_t* const fn = hits[0];
    {
        const uint8_t* const w = RipTarget(fn + kMemsetCall, 1, 5);  // movzx edx,dl; jmp rel32 -> jmp [rip+slot]
        const uint8_t* const t = game.text.Contains(w) && w[0] == 0x0F && w[1] == 0xB6 && w[2] == 0xD2 && w[3] == 0xE9 ? RipTarget(w + 3, 1, 5) : nullptr;
        void* const* const ms = t && game.text.Contains(t) && t[0] == 0xFF && t[1] == 0x25 ? reinterpret_cast<void* const*>(RipTarget(t, 2, 6)) : nullptr;
        if (!ms || ms != FindImportSlot(game.base, "vcruntime140.dll", "memset")) { *why = "its table is not cleared with vcruntime140's memset"; return false; }
    }
    if (RipTarget(fn + kLeaBase, 3, 7) != game.base) { *why = "its switch base is not the image base"; return false; }
    int32_t jt = 0;
    memcpy(&jt, fn + kJumpDisp, 4);
    const uint8_t* const table = game.base + jt;
    if (!game.text.Contains(table) && !game.rdata.Contains(table)) { *why = "its switch table is out of the image"; return false; }
    const Pattern pc = ParsePattern(kCase), pn = ParsePattern(kCaseNext), pl = ParsePattern(kCaseLast);
    const uint8_t* srcType = nullptr;
    uint8_t* thunk = nullptr;
    for (int i = 0; i < kEntries; ++i) {
        uint32_t off = 0;
        memcpy(&off, table + 4 * i, 4);
        uint8_t* const c = game.base + off;
        if (i == 0) {
            if (c != fn + kCase0) { *why = "its case 0 is not the form itself"; return false; }
            continue;
        }
        if (!game.text.Contains(c) || !MatchesAt(c, pc)) { *why = "a case is not a dynamic cast"; return false; }
        const uint8_t* const src = RipTarget(c + 11, 3, 7);
        uint8_t* const call = RipTarget(c + 23, 1, 5);
        if (!srcType) srcType = src, thunk = call;
        if (src != srcType || call != thunk) { *why = "the casts do not share one source type and one cast function"; return false; }
        const bool last = i == kEntries - 1;
        if (!MatchesAt(c + kCaseLen, last ? pl : pn)) { *why = "a case does not store its result in order"; return false; }
        if (!last) {
            const uint8_t* const j = c + kCaseLen + 9;
            const uint8_t* const back = j[0] == 0xEB ? j + 2 + static_cast<int8_t>(j[1])
                                      : j[0] == 0xE9 ? j + 5 + *reinterpret_cast<const int32_t*>(j + 1) : nullptr;
            if (back != fn + kLoop) { *why = "a case does not go back to the loop"; return false; }
        }
    }
    if (!game.data.Contains(srcType) && !game.rdata.Contains(srcType)) { *why = "the source type is out of the image"; return false; }
    if (!thunk || thunk[0] != 0xFF || thunk[1] != 0x25) { *why = "the cast is not an import thunk"; return false; }
    void** const slot = reinterpret_cast<void**>(RipTarget(thunk, 2, 6));
    if (!slot || slot != FindImportSlot(game.base, "vcruntime140.dll", "__RTDynamicCast")) {
        *why = "the cast is not vcruntime140's __RTDynamicCast";
        return false;
    }
    f->fn = fn;
    f->castSlot = slot;
    return true;
}

bool Patch(const Found& f, const char** why)
{
    uint8_t* const region = AllocNearGame(64);
    if (!region) { *why = "no memory near the game's code"; return false; }
    memcpy(region, f.fn, kPrologue);
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(region + kPrologue, jmpAbs, sizeof jmpAbs);
    uint8_t* const back = f.fn + kPrologue;
    memcpy(region + kPrologue + sizeof jmpAbs, &back, sizeof back);
    uint8_t* const stub = region + 32;
    memcpy(stub, jmpAbs, sizeof jmpAbs);
    void* const hook = reinterpret_cast<void*>(&FormCastCacheFill);
    memcpy(stub + sizeof jmpAbs, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(region, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(region);
        *why = "could not make the stubs executable";
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), region, 64);
    const int64_t rel = stub - (f.fn + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(region); *why = "out of reach"; return false; }
    g_orig = reinterpret_cast<FillFn>(region);
    uint8_t bytes[5] = {0xE9};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(bytes + 1, &rel32, 4);
    if (!WriteCode(f.fn, bytes)) { *why = "could not write the entry"; return false; }
    return true;
}

int ModeOf(int key)
{
    return key == 1 ? 1 : 0;
}

}  // namespace

bool InstallFormCastCache(bool beforeGameCode, int key)
{
    if (g_installed) return true;
    if (key == 0) {
        Log("[castcache] FormCastCache off in OblivionPerfFix.ini (takes a restart to switch on)");
        return false;
    }
    if (!beforeGameCode) {
        Log("[castcache] FormCastCache: only installed when the game starts (loaded late here), not installed");
        return false;
    }
    const GameModule& game = Game();
    Found f;
    const char* why = "";
    if (!Discover(game, &f, &why)) {
        Log("[castcache] FormCastCache not installed: %s", why);
        return false;
    }
    g_game = &game;
    g_mode = ModeOf(key);
    if (!Patch(f, &why)) {
        Log("[castcache] FormCastCache not installed: %s", why);
        return false;
    }
    g_installed = true;
    Log("[castcache] form component table exe+0x%X (26 entries, __RTDynamicCast import exe+0x%X): installed, %s",
        static_cast<unsigned>(f.fn - game.base), static_cast<unsigned>(reinterpret_cast<uint8_t*>(f.castSlot) - game.base),
        g_mode == 1 ? "cache per form class" : "compare (the game's casts kept, the cache compared)");
    return true;
}

void SetFormCastCache(int key)
{
    const int mode = ModeOf(key);
    if (!g_installed || g_mode.load() == mode) return;
    g_mode = mode;
    Log("[castcache] FormCastCache now %d", mode);
}

void LogFormCastCacheStats()
{
    if (!g_installed) return;
    const uint64_t hits = s_hits.exchange(0), firsts = s_firsts.exchange(0), unc = s_uncacheable.exchange(0), full = s_full.exchange(0);
    const uint64_t cmp = s_compared.exchange(0), mis = s_mismatch.exchange(0), nulls = s_nulls.exchange(0);
    if (!hits && !firsts && !unc && !full && !cmp && !mis && !nulls) return;
    (void)cmp;
    (void)mis;
    Log("[castcache] since last report: %llu tables from the cache, %llu new form classes, %llu by the game (class not cacheable or cache full)",
        static_cast<unsigned long long>(hits), static_cast<unsigned long long>(firsts), static_cast<unsigned long long>(unc + full + nulls));
}

// self-test
bool FormCastCacheTestInstall(const GameModule& game, int mode, uint32_t* fnRva, uint32_t* slotRva)
{
    Found f;
    const char* why = "";
    if (!Discover(game, &f, &why)) {
        printf("    FormCastCache discover: %s\n", why);
        return false;
    }
    *fnRva = static_cast<uint32_t>(f.fn - game.base);
    *slotRva = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(f.castSlot) - game.base);
    g_game = &game;
    g_mode = ModeOf(mode);
    if (!g_installed) {
        if (!Patch(f, &why)) return false;
        g_installed = true;
    }
    return true;
}
void FormCastCacheTestMode(int mode) { g_mode = ModeOf(mode); }
void FormCastCacheTestCompare(uint64_t* compared, uint64_t* mismatch)
{
    *compared = s_compared.exchange(0);
    *mismatch = s_mismatch.exchange(0);
}
bool FormCastCacheTestCacheable(const void* vptr) { return Cacheable(vptr); }
void FormCastCacheTestCounts(uint64_t* hits, uint64_t* firsts, uint64_t* uncacheable)
{
    *hits = s_hits.exchange(0);
    *firsts = s_firsts.exchange(0);
    *uncacheable = s_uncacheable.exchange(0);
}

}  // namespace opf
