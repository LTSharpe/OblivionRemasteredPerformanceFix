// SlateCloseFast (S-051, worker setclose 2026-12-24): closing a menu takes long lists apart entry by entry; three of these steps are
// made short. Epic's code, the same up to 5.7 and in ue5-main for A and B; a cost of the game, also without the mod.
//
// What the engine does when a menu's widgets die (UE 5.3 source, matched in build 19115871):
//   A Every small panel that keeps its drawing (SInvalidationPanel) takes itself out of two lists of the Slate application:
//     OnGlobalInvalidationToggled (application +F0h) and OnInvalidateAllWidgets (+D8h, FSlateInvalidationRoot). Each time
//     TMulticastDelegateBase::RemoveAll (exe+0xED2E40) walks the whole list with two virtual calls an entry, although the panel is in
//     it once. 11 of 16 stack samples of a player's closing frame (55 ms) were in that walk.
//   B UGCObjectReferencer::RemoveObject (exe+0xFBBC90) looks for the dying widget from the front of the list of all such objects.
//   C FSlateRHIRenderer::DestroyCachedFastPathElementData (exe+0x2AD6670) sends one render command a panel, each waking a thread.
//
// The key, three entry detours:
//   A RemoveAll. Only for the two lists, on the game thread, from 64 entries on; every other call goes straight on. An index "object ->
//     position" is kept beside each list: filled at the first removal, extended when the list has grown (Add puts new entries at the
//     end). A removal looks the position up, checks that the entry there is bound to this object, and then does what the walk does
//     on finding it: the game's own RemoveAtSwap, its threshold, its Shrink. The list is the same afterwards, bit by bit.
//     The walk also throws out entries whose object is gone. Those bound with AddRaw never say so; the few others (each SWindow binds
//     itself weakly to the +F0h list) are asked at every removal, and on a yes the game's own walk runs. So it does for everything
//     not expected: the list is being broadcast, an empty entry, an object bound twice or not in the index, an entry that moved.
//   B RemoveObject. Same lock, same one of the two lists (the object's flag at +8), looked for from the end: new widgets are there. An
//     object is in the list once (its flag at +9), so the same entry goes and the last one takes its place, as in the game.
//   C DestroyCachedFastPathElementData. The data is empty by then (FSlateInvalidationRoot's destructor clears it first) and nothing refers to
//     it any more. The pointers wait here and go to the game's function a few a frame, all at once behind a loading screen. Epic does
//     the same since UE 5.5 (FSlateRHIRenderer::PendingDeletes, let go together once a frame): idea and credit Epic. Never
//     after the renderer is gone: what is left when the game ends stays where it is.
//
// The second half of the work, the settings pages' rows let go over some frames, is in settings_pages.cpp.
// [Fixes] SlateCloseFast: 0 off (default), 1 on, lab 2 = also make the game's walk before each removal and compare; start-up install when
// != 0, then live. Lab builds install it with 0 too, only for the lines "[slateclose] closing frame ..."; lab SlateCloseFastParts: 1 A, 2 B, 4 C.
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace opf {
namespace {

// TMulticastDelegateBase::RemoveAll, whole. One match. +10Ah calls the array's RemoveAtSwap(index, 1, no shrinking), +138h its Shrink.
constexpr char kRemoveAll[] =
    "48 89 5C 24 18 48 89 74 24 20 57 41 54 41 56 48 83 EC 20 33 F6 4C 8B E2 4C 8B F1 8B FE 39 71 14 0F 8E ?? ?? ?? ?? 48 8B 19 "
    "48 89 6C 24 40 48 63 69 08 48 C1 E5 04 48 03 EB 48 3B DD 74 74 66 90 39 73 08 74 41 48 8B 0B 48 85 C9 74 39 48 8B 01 49 8B D4 "
    "FF 50 20 84 C0 74 2C 39 73 08 74 25 48 8B 0B 48 85 C9 74 1D 48 8B 01 33 D2 FF 10 41 B9 10 00 00 00 45 33 C0 33 D2 48 8B CB "
    "E8 ?? ?? ?? ?? 89 73 08 FF C7 48 83 C3 10 48 3B DD 75 B1 8B C7 85 FF 7E 04 41 89 76 10 48 8B 6C 24 40 48 8B 5C 24 50 "
    "48 8B 74 24 58 48 83 C4 20 41 5E 41 5C 5F C3 8B C7 EB E3 8B 51 08 85 D2 7E 61 4C 89 7C 24 48 4C 8B FE 49 8B 06 "
    "41 83 7C 07 08 00 74 2E 49 8B 1C 07 48 85 DB 74 25 48 8B 03 49 8B D4 48 8B CB FF 50 20 84 C0 75 15 48 8B 03 48 8B CB "
    "FF 50 28 84 C0 75 08 FF C6 49 83 C7 10 EB 13 45 33 C9 8B D6 49 8B CE 45 8D 41 01 E8 ?? ?? ?? ?? FF C7 41 8B 56 08 3B F2 7C AC "
    "4C 8B 7C 24 48 8D 04 12 B9 02 00 00 00 3B C1 0F 4C C1 41 89 46 10 41 39 56 0C 74 08 49 8B CE E8 ?? ?? ?? ?? 8B C7 E9";
constexpr size_t kRemoveAllSwap = 0x10A, kRemoveAllShrink = 0x138;
constexpr char kSwapEntry[] =
    "45 85 C0 0F 84 ?? ?? ?? ?? 55 56 41 54 41 57 48 83 EC 28 48 89 5C 24 50 45 0F B6 E1 48 8B 19 41 8B E8 48 89 7C 24 58 48 8B F1 "
    "4C 89 6C 24 60 41 8B F8 4C 89 74 24 20 4C 63 FA 4D 8B F7 49 C1 E6 04 49 03 DE";
constexpr char kShrinkEntry[] = "48 89 5C 24 08 57 48 83 EC 30 48 63 DA 48 8B F9 85 D2";
// ~SInvalidationPanel (twice in the exe, once inlined): mov rcx,[application]; test; je; add rcx,0F0h; mov rdx,rbx; call RemoveAll
constexpr char kPanelDtor[] = "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 0F 48 81 C1 F0 00 00 00 48 8B D3 E8";
// ~FSlateInvalidationRoot: the same with 0D8h, then [application]+20h = the renderer, its table's +188h = DestroyCachedFastPathElementData
constexpr char kRootDtor[] =
    "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 29 48 81 C1 D8 00 00 00 48 8B D3 E8 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 8B 53 48 48 8B 48 20 "
    "48 8B 01 FF 90 88 01 00 00 EB 44";
constexpr size_t kDtorCall = 0x16, kRootAppAgain = 0x1B;
constexpr size_t kListPanels = 0xF0, kListRoots = 0xD8, kAppRenderer = 0x20;
// UGCObjectReferencer::RemoveObject, whole. +Ah reads the referencer, +B4h calls the array's shrink.
constexpr char kRemoveObject[] =
    "48 89 74 24 10 57 48 83 EC 20 48 8B 35 ?? ?? ?? ?? 48 8B F9 48 85 F6 0F 84 ?? ?? ?? ?? 80 79 09 00 0F 84 ?? ?? ?? ?? "
    "48 89 5C 24 30 48 8B 5E 28 48 8B CB FF 15 ?? ?? ?? ?? 48 8B 46 28 80 7F 08 00 48 8D 48 28 48 8D 70 38 48 0F 44 F1 "
    "4C 8B 16 4C 63 4E 08 49 8B C2 4B 8D 14 CA 4C 3B D2 74 59 48 39 38 74 0B 48 83 C0 08 48 3B C2 75 F2 EB 49 49 2B C2 48 C1 F8 03 "
    "83 F8 FF 74 3D B9 01 00 00 00 41 8B D1 2B D0 FF CA 3B D1 0F 4F D1 85 D2 74 1D 44 2B CA 4C 63 C2 49 63 D1 4C 63 C8 49 C1 E0 03 "
    "49 8D 14 D2 4B 8D 0C CA E8 ?? ?? ?? ?? FF 4E 08 48 8B CE E8 ?? ?? ?? ?? 48 85 DB 74 09 48 8B CB FF 15 ?? ?? ?? ?? "
    "48 8B 5C 24 30 C6 47 09 00 48 8B 74 24 38 48 83 C4 20 5F C3";
constexpr size_t kObjReferencer = 0x0A, kObjShrink = 0xB4;
constexpr char kObjShrinkEntry[] = "40 53 48 83 EC 30 8B 51 0C 48 8B D9 4C 63 41 08 44 8B CA 45 2B C8 49 63 C1";
constexpr size_t kReferencerSets = 0x28, kSetGeneral = 0x28, kSetOther = 0x38;
// FSlateRHIRenderer::DestroyCachedFastPathElementData up to its first return. The short start has a second match elsewhere, this has one.
constexpr char kDestroyData[] =
    "40 53 48 83 EC 40 48 8B DA E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 89 74 24 50 48 89 7C 24 60 E8 ?? ?? ?? ?? 48 8B F0 "
    "48 8B 88 98 00 00 00 48 83 C1 07 48 83 E1 F8 48 8D 51 18 48 3B 90 A0 00 00 00 76 24 BA 20 00 00 00 48 8D 88 98 00 00 00 "
    "E8 ?? ?? ?? ?? 48 8B 8E 98 00 00 00 48 83 C1 07 48 83 E1 F8 48 8D 51 18 48 89 96 98 00 00 00 48 8B 46 08 48 8B 7C 24 60 "
    "48 89 08 48 8D 41 08 48 89 46 08 48 8B 74 24 50 48 C7 00 00 00 00 00 48 8D 05 ?? ?? ?? ?? 48 89 01 48 89 59 10 48 83 C4 40 5B C3";
constexpr size_t kStolenRemoveAll = 5, kStolenRemoveObject = 5, kStolenDestroyData = 6;

// an entry's delegate object: its table's HasSameObject (+20h), IsCompactable (+28h) and IsSafeToExecute (+30h) as AddRaw's have them:
// cmp [rcx+18h],rdx; sete al; ret / "not safe to execute" / mov al,1; ret. Such an entry is never compactable, its object is at +18h.
constexpr uint8_t kRawSame[] = {0x48, 0x39, 0x51, 0x18, 0x0F, 0x94, 0xC0, 0xC3};
constexpr uint8_t kAnyCompactable[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x30, 0x84, 0xC0, 0x0F, 0x94, 0xC0, 0x48, 0x83, 0xC4, 0x28, 0xC3};
constexpr uint8_t kRawSafe[] = {0xB0, 0x01, 0xC3};
constexpr size_t kVtSame = 4, kVtCompactable = 5, kVtSafe = 6, kRawObject = 0x18;

constexpr int kMinEntries = 64;    // below: the game's walk is as good
constexpr int kMaxOthers = 32;     // entries that are not raw (windows): more, and the list is left to the game
constexpr int kPause = 256;        // removals left to the game after a list that no index could be made of
constexpr int kMaxPending = 4096;  // C: more in one go to the game's function at once
constexpr int kDataAFrame = 40;    // about 0.2 ms at 5 us a command (estimate)

struct Entry {
    uint8_t* inst;
    int32_t size, pad;
};
struct List {  // TMulticastDelegateBase: TArray<TDelegateBase>, CompactionThreshold, InvocationListLockCount
    Entry* data;
    int32_t num, max, threshold, locks;
};
static_assert(sizeof(Entry) == 16 && sizeof(List) == 24);
struct ObjArray {
    void** data;
    int32_t num, max;
};
using RemoveAllFn = int32_t (*)(List* list, const void* obj);
using SwapFn = void (*)(List* list, int32_t index, int32_t count, bool shrink);
using ShrinkFn = void (*)(List* list, int32_t num);
using RemoveObjectFn = void (*)(uint8_t* obj);
using ObjShrinkFn = void (*)(ObjArray* a);
using DestroyFn = void (*)(void* renderer, void* data);
using SameFn = bool (*)(const void* inst, const void* obj);
using CompactableFn = bool (*)(const void* inst);

// object -> position, open addressing; no destructor (it lives until the process ends)
class PosMap {
public:
    void Clear()
    {
        if (slots_) memset(slots_, 0, sizeof(Slot) * (mask_ + 1));
        used_ = 0;
    }
    int32_t Find(const void* obj) const
    {
        if (!used_) return -1;
        for (uint32_t i = Home(obj);; i = (i + 1) & mask_) {
            if (slots_[i].obj == obj) return slots_[i].pos;
            if (!slots_[i].obj) return -1;
        }
    }
    bool Add(const void* obj, int32_t pos)  // false: there already, or no memory
    {
        if ((used_ + 1) * 2 > (slots_ ? mask_ + 1 : 0) && !Grow()) return false;
        uint32_t i = Home(obj);
        for (; slots_[i].obj; i = (i + 1) & mask_)
            if (slots_[i].obj == obj) return false;
        slots_[i] = {obj, pos};
        ++used_;
        return true;
    }
    void Move(const void* obj, int32_t pos)
    {
        if (!used_) return;
        for (uint32_t i = Home(obj); slots_[i].obj; i = (i + 1) & mask_)
            if (slots_[i].obj == obj) {
                slots_[i].pos = pos;
                return;
            }
    }
    void Remove(const void* obj)
    {
        if (!used_) return;
        uint32_t i = Home(obj);
        for (; slots_[i].obj != obj; i = (i + 1) & mask_)
            if (!slots_[i].obj) return;
        for (uint32_t k = (i + 1) & mask_; slots_[k].obj; k = (k + 1) & mask_) {  // those behind it that only stand there because of it move up
            const uint32_t home = Home(slots_[k].obj);
            if (((k - home) & mask_) >= ((k - i) & mask_)) slots_[i] = slots_[k], i = k;
        }
        slots_[i] = Slot{};
        --used_;
    }

private:
    struct Slot {
        const void* obj;
        int32_t pos;
    };
    uint32_t Home(const void* obj) const { return static_cast<uint32_t>((reinterpret_cast<uintptr_t>(obj) >> 4) * 0x9E3779B97F4A7C15ull >> 32) & mask_; }
    bool Grow()
    {
        const uint32_t n = slots_ ? (mask_ + 1) * 2 : 1024, had = slots_ ? mask_ + 1 : 0;
        Slot* const fresh = static_cast<Slot*>(calloc(n, sizeof(Slot)));
        if (!fresh) return false;
        Slot* const old = slots_;
        slots_ = fresh, mask_ = n - 1;
        for (uint32_t k = 0; k < had; ++k)
            if (old[k].obj) {
                uint32_t i = Home(old[k].obj);
                while (slots_[i].obj) i = (i + 1) & mask_;
                slots_[i] = old[k];
            }
        free(old);
        return true;
    }
    Slot* slots_ = nullptr;
    uint32_t mask_ = 0, used_ = 0;
};

struct Index {  // of one list
    PosMap map;
    int32_t known = 0;  // entries 0..known-1 are in it
    int32_t threshold = 0;  // the list's, then. The engine's Add counts it down by one; any clearing away (which moves entries) sets it anew
    int32_t other[kMaxOthers] = {};           // positions of the entries that are not raw
    const uint8_t* otherInst[kMaxOthers] = {};
    int others = 0;
    int pause = 0;
    int32_t longest = 0;
};

struct State {
    RemoveAllFn removeAll = nullptr;
    SwapFn swap = nullptr;
    ShrinkFn shrink = nullptr;
    uint8_t** app = nullptr;
    RemoveObjectFn removeObject = nullptr;
    ObjShrinkFn objShrink = nullptr;
    uint8_t** referencer = nullptr;
    DestroyFn destroy = nullptr;
    int parts = 0;  // installed: 1 A, 2 B, 4 C
    Index ix[2];    // 0 the panels' list (+F0h), 1 the roots' (+D8h)
    const void* const* rawVt[8] = {};
    int rawVts = 0;
    void* pending[kMaxPending];
    void* renderer = nullptr;
    int first = 0, count = 0;  // of pending
    // since the start (game thread)
    uint64_t byPosition = 0, byGame = 0, handed = 0, differ = 0;
};
State g;
std::atomic<int> g_mode{0};   // 0 off, 1 on, lab 2 verify
std::atomic<int> g_parts{7};
std::atomic<bool> g_foreign{false};  // another thread took something out of one of the two lists
std::atomic<uint64_t> g_objects{0};
const SlateCloseTest* g_test = nullptr;

bool OnGt() { return g_test || NpcPacingOnGameThread(); }
bool On(int part) { return g_mode.load(std::memory_order_relaxed) != 0 && (g_parts.load(std::memory_order_relaxed) & part) != 0; }

uint64_t Ticks()
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart);
}
double Ms(uint64_t ticks)
{
    static const double per = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return 1000.0 / static_cast<double>(x.QuadPart);
    }();
    return static_cast<double>(ticks) * per;
}


// ---- A ---------------------------------------------------------------------------------------------------------------
const void* const* Table(const uint8_t* inst) { return *reinterpret_cast<const void* const* const*>(inst); }
bool IsRaw(const uint8_t* inst)
{
    const void* const* const vt = Table(inst);
    for (int i = 0; i < g.rawVts; ++i)
        if (g.rawVt[i] == vt) return true;
    if (memcmp(vt[kVtSame], kRawSame, sizeof kRawSame) || memcmp(vt[kVtCompactable], kAnyCompactable, sizeof kAnyCompactable) || memcmp(vt[kVtSafe], kRawSafe, sizeof kRawSafe))
        return false;
    if (g.rawVts < 8) g.rawVt[g.rawVts++] = vt;
    return true;
}
const void* RawObject(const uint8_t* inst) { return *reinterpret_cast<const void* const*>(inst + kRawObject); }
bool Same(const uint8_t* inst, const void* obj) { return reinterpret_cast<SameFn>(const_cast<void*>(Table(inst)[kVtSame]))(inst, obj); }
bool Compactable(const uint8_t* inst) { return reinterpret_cast<CompactableFn>(const_cast<void*>(Table(inst)[kVtCompactable]))(inst); }

void Reset(Index& ix) { ix.map.Clear(), ix.known = 0, ix.others = 0; }
// the entries added since; false: one that has no place in an index
bool Extend(Index& ix, const List& l)
{
    for (int32_t i = ix.known; i < l.num; ++i) {
        const Entry& e = l.data[i];
        if (!e.inst || !e.size) {  // an empty entry (taken out during a broadcast): the game's walk clears it away now
            ix.pause = -1;
            return false;
        }
        if (IsRaw(e.inst)) {
            const void* const obj = RawObject(e.inst);
            if (!obj || !ix.map.Add(obj, i)) return false;
        } else {
            if (ix.others == kMaxOthers) return false;
            ix.other[ix.others] = i, ix.otherInst[ix.others++] = e.inst;
        }
    }
    ix.known = l.num, ix.threshold = l.threshold;
    return true;
}
// the position of the one entry the game's walk would take out; -1: let the game do it
int32_t Position(Index& ix, const List& l, const void* obj)
{
    if (l.locks > 0 || l.num < kMinEntries || !obj) {  // (a locked list: its walk leaves an empty entry in the middle)
        if (ix.known) Reset(ix);
        return -1;
    }
    if (ix.pause > 0) {
        --ix.pause;
        return -1;
    }
    if (ix.known && (l.num < ix.known || l.threshold != ix.threshold - (l.num - ix.known))) Reset(ix);
    if (!Extend(ix, l)) {
        Reset(ix);
        ix.pause = ix.pause < 0 ? 0 : kPause;
        return -1;
    }
    for (int k = 0; k < ix.others; ++k) {
        const uint8_t* const inst = l.data[ix.other[k]].inst;
        if (inst != ix.otherInst[k] || !l.data[ix.other[k]].size || IsRaw(inst)) {  // (raw: another entry whose memory is the old one's)
            Reset(ix);
            return -1;
        }
        if (Same(inst, obj) || Compactable(inst)) return -1;
    }
    const int32_t at = ix.map.Find(obj);
    if (at < 0) return -1;
    const Entry& e = l.data[at];
    if (!e.inst || !e.size || !IsRaw(e.inst) || RawObject(e.inst) != obj) {
        Reset(ix);
        return -1;
    }
    return at;
}
bool TakeOut(Index& ix, List* l, const void* obj)
{
    ix.longest = (std::max)(ix.longest, l->num);
    const int32_t at = Position(ix, *l, obj);
    if (at < 0) return false;
    const int32_t last = l->num - 1;
    const uint8_t* const moved = at == last ? nullptr : l->data[last].inst;
    g.swap(l, at, 1, false);
    l->threshold = (std::max)(2, 2 * l->num);
    if (l->max != l->num) g.shrink(l, l->num);
    ix.map.Remove(obj);
    if (moved) {
        bool other = false;
        for (int k = 0; k < ix.others; ++k)
            if (ix.other[k] == last) ix.other[k] = at, other = true;
        if (!other) ix.map.Move(RawObject(moved), at);
    }
    ix.known = last, ix.threshold = l->threshold;
    if (l->num != last) Reset(ix);
    return true;
}

int32_t RemoveAllHook(List* l, const void* obj)
{
    uint8_t* const app = *g.app;
    const size_t at = static_cast<size_t>(reinterpret_cast<uint8_t*>(l) - app);
    if ((at != kListPanels && at != kListRoots) || !app) return g.removeAll(l, obj);
    if (!OnGt()) {
        g_foreign.store(true, std::memory_order_release);
        return g.removeAll(l, obj);
    }
    Index& ix = g.ix[at == kListPanels ? 0 : 1];
    if (g_foreign.load(std::memory_order_relaxed) && g_foreign.exchange(false, std::memory_order_acquire)) Reset(g.ix[0]), Reset(g.ix[1]);
    int32_t taken = 1;
    bool ours = false;
    if (On(1)) {
        ours = TakeOut(ix, l, obj);
        ++(ours ? g.byPosition : g.byGame);
    } else if (ix.known) {
        Reset(ix);  // off: the game changes the list without us
    }
    if (!ours) {
        const int32_t had = l->num;
        taken = g.removeAll(l, obj);
        if (l->num != had || ix.known != had) Reset(ix);
        else ix.threshold = l->threshold;  // nothing taken: the same entries
    }
    return taken;
}

// ---- B ---------------------------------------------------------------------------------------------------------------
void TakeObject(uint8_t* obj, uint8_t* referencer)
{
    uint8_t* const sets = *reinterpret_cast<uint8_t**>(referencer + kReferencerSets);  // begins with the lock
    CRITICAL_SECTION* const lock = reinterpret_cast<CRITICAL_SECTION*>(sets);
    EnterCriticalSection(lock);
    ObjArray* const a = reinterpret_cast<ObjArray*>(sets + (obj[8] ? kSetOther : kSetGeneral));
    for (int32_t i = a->num - 1; i >= 0; --i) {
        if (a->data[i] != obj) continue;
        a->data[i] = a->data[a->num - 1];
        --a->num;
        g.objShrink(a);
        break;
    }
    LeaveCriticalSection(lock);
    obj[9] = 0;
}
void RemoveObjectHook(uint8_t* obj)
{
    uint8_t* const referencer = *g.referencer;
    const bool there = referencer && obj[9];
    if (there && On(2)) {
        TakeObject(obj, referencer);
        g_objects.fetch_add(1, std::memory_order_relaxed);
    } else {
        g.removeObject(obj);
    }
}

// ---- C ---------------------------------------------------------------------------------------------------------------
void* RendererNow()
{
    const uint8_t* const app = *g.app;
    return app ? *reinterpret_cast<void* const*>(app + kAppRenderer) : nullptr;
}
void PassOn(int n)
{
    if (RendererNow() != g.renderer) {  // the renderer is gone (the game ends): its function must not run any more
        g.count = 0;
        return;
    }
    for (; n > 0 && g.count > 0; --n, --g.count, ++g.handed) {
        g.destroy(g.renderer, g.pending[g.first]);
        g.first = (g.first + 1) % kMaxPending;
    }
}
void DestroyHook(void* renderer, void* data)
{
    if (!OnGt()) return g.destroy(renderer, data);
    if (data && On(4) && g.count < kMaxPending && RendererNow() == renderer && (!g.count || g.renderer == renderer)) {
        g.renderer = renderer;
        g.pending[(g.first + g.count++) % kMaxPending] = data;
    } else {
        g.destroy(renderer, data);
    }
}

// ---- the frame's end -----------------------------------------------------------------------------------------------

bool Missing(const char* what)
{
    Log("[slateclose] SlateCloseFast: %s not found as known: this part stays the game's way", what);
    return false;
}
void Slot(uint8_t* fn, size_t n, void* hook, uint8_t* slot)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = fn + n;
    memcpy(slot, fn, n);
    memcpy(slot + n, jmpAbs, 6);
    memcpy(slot + n + 6, &resume, 8);
    memcpy(slot + 64, jmpAbs, 6);
    memcpy(slot + 64 + 6, &hook, 8);
}
struct Site {
    uint8_t* at = nullptr;
    size_t n = 0;
    uint8_t was[8] = {};
} g_sites[3];
}  // namespace

int SlateCloseDiscover(const GameModule& game, SlateCloseInfo* out)
{
    SlateCloseInfo i{};
    const auto one = [&](const char* pattern) -> uint8_t* {
        const auto m = FindAll(game.text, ParsePattern(pattern));
        return m.size() == 1 ? m[0] : nullptr;
    };
    int parts = 0;
    // the application and the two lists, from the two destructors that take themselves out
    uint8_t* const root = one(kRootDtor);
    i.removeAll = one(kRemoveAll);
    if (root) i.app = reinterpret_cast<uint8_t**>(RipTarget(root, 3, 7));
    bool lists = root && i.removeAll && RipTarget(root + kDtorCall, 1, 5) == i.removeAll && RipTarget(root + kRootAppAgain, 3, 7) == reinterpret_cast<uint8_t*>(i.app) &&
                 game.data.Contains(i.app);
    const auto panels = FindAll(game.text, ParsePattern(kPanelDtor));
    lists = lists && !panels.empty();
    for (uint8_t* p : panels) lists = lists && RipTarget(p, 3, 7) == reinterpret_cast<uint8_t*>(i.app) && RipTarget(p + kDtorCall, 1, 5) == i.removeAll;
    if (lists) {
        i.swap = RipTarget(i.removeAll + kRemoveAllSwap, 1, 5), i.shrink = RipTarget(i.removeAll + kRemoveAllShrink, 1, 5);
        if (i.removeAll[kRemoveAllSwap] == 0xE8 && i.removeAll[kRemoveAllShrink] == 0xE8 && game.text.Contains(i.swap) && game.text.Contains(i.shrink) &&
            MatchesAt(i.swap, ParsePattern(kSwapEntry)) && MatchesAt(i.shrink, ParsePattern(kShrinkEntry)))
            parts |= 1;
    }
    if ((i.removeObject = one(kRemoveObject)) != nullptr) {
        i.referencer = reinterpret_cast<uint8_t**>(RipTarget(i.removeObject + kObjReferencer, 3, 7));
        i.objShrink = RipTarget(i.removeObject + kObjShrink, 1, 5);
        if (game.data.Contains(i.referencer) && i.removeObject[kObjShrink] == 0xE8 && game.text.Contains(i.objShrink) && MatchesAt(i.objShrink, ParsePattern(kObjShrinkEntry)))
            parts |= 2;
    }
    i.destroy = one(kDestroyData);
    if (i.destroy && i.app && lists) parts |= 4;  // (the application says whether the renderer is still there)
    if (out) *out = i;
    return parts;
}

bool InstallSlateCloseFast(bool beforeGameCode)
{
    if (g.parts) return true;
    if (!beforeGameCode) {
        Log("[slateclose] SlateCloseFast needs the start-up install and NpcCreationPacing (its frame end): not installed");
        return false;
    }
    FindFreezeSubsystem();
    const GameModule& game = Game();
    SlateCloseInfo i{};
    const int found = SlateCloseDiscover(game, &i);
    if (!(found & 1)) Missing("the two lists of panels and TMulticastDelegateBase::RemoveAll");
    if (!(found & 2)) Missing("UGCObjectReferencer::RemoveObject");
    if (!(found & 4)) Missing("FSlateRHIRenderer::DestroyCachedFastPathElementData");
    if (!found) return false;
    uint8_t* const region = AllocNearGame(3 * 96);
    if (!region) {
        Log("[slateclose] SlateCloseFast: no trampoline memory: not installed");
        return false;
    }
    struct { uint8_t* fn; size_t n; void* hook; } h[3] = {
        {i.removeAll, kStolenRemoveAll, reinterpret_cast<void*>(&RemoveAllHook)},
        {i.removeObject, kStolenRemoveObject, reinterpret_cast<void*>(&RemoveObjectHook)},
        {i.destroy, kStolenDestroyData, reinterpret_cast<void*>(&DestroyHook)},
    };
    for (int k = 0; k < 3; ++k)
        if (found >> k & 1) Slot(h[k].fn, h[k].n, h[k].hook, region + k * 96);
    DWORD old;
    VirtualProtect(region, 3 * 96, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 3 * 96);
    g.app = i.app, g.referencer = i.referencer;
    g.removeAll = reinterpret_cast<RemoveAllFn>(region), g.swap = reinterpret_cast<SwapFn>(i.swap), g.shrink = reinterpret_cast<ShrinkFn>(i.shrink);
    g.removeObject = reinterpret_cast<RemoveObjectFn>(region + 96), g.objShrink = reinterpret_cast<ObjShrinkFn>(i.objShrink);
    g.destroy = reinterpret_cast<DestroyFn>(region + 2 * 96);
    int parts = 0;
    for (int k = 0; k < 3; ++k) {
        if (!(found >> k & 1)) continue;
        const int64_t rel = (region + k * 96 + 64) - (h[k].fn + 5);
        uint8_t code[8];
        memset(code, 0x90, sizeof code);
        code[0] = 0xE9;
        const int32_t rel32 = static_cast<int32_t>(rel);
        memcpy(code + 1, &rel32, 4);
        g_sites[k].at = h[k].fn, g_sites[k].n = h[k].n;
        memcpy(g_sites[k].was, h[k].fn, h[k].n);
        if (rel == rel32 && WriteCode(h[k].fn, std::span<const uint8_t>(code, h[k].n))) parts |= 1 << k;
        else g_sites[k].at = nullptr, Log("[slateclose] SlateCloseFast: a hook at exe+0x%llX could not be written: this part stays the game's way",
                                          static_cast<unsigned long long>(h[k].fn - game.base));
    }
    g.parts = parts;
    if (!parts) return false;
    Log("[slateclose] SlateCloseFast installed (parts %d of 7): RemoveAll exe+0x%llX, RemoveObject exe+0x%llX, DestroyCachedFastPathElementData exe+0x%llX", parts,
        static_cast<unsigned long long>(i.removeAll ? i.removeAll - game.base : 0), static_cast<unsigned long long>(i.removeObject ? i.removeObject - game.base : 0),
        static_cast<unsigned long long>(i.destroy ? i.destroy - game.base : 0));
    return true;
}

void SetSlateCloseFast(int mode, int parts)
{
    if (!g.parts) return;
    g_parts.store(parts, std::memory_order_relaxed);
    g_mode.store(mode, std::memory_order_relaxed);
}

uint64_t SlateCloseFrameEdge()
{
    if (!g.parts) return 0;
    const uint64_t t0 = Ticks();
    bool worked = false;
    if (g.count) {
        int32_t named = 0, mode = 0;
        const bool known = g_test ? (mode = *g_test->freeze, true) : ReadMenuFreeze(&named, &mode);
        PassOn(known && mode == 1 && named == 0 ? g.count : (std::max)(kDataAFrame, g.count / 60));
        worked = true;
    }
    return worked ? static_cast<uint64_t>(Ms(Ticks() - t0) * 1000.0) : 0;
}

void LogSlateCloseStats()
{
    static uint64_t last = 0;
    const uint64_t objects = g_objects.load(std::memory_order_relaxed), now = g.byPosition + g.byGame + g.handed + objects;
    if (now < last + 100) return;
    last = now;
    Log("[slateclose] since start: panels taken out of their lists by position %llu, by the game's walk %llu (lists up to %d and %d long); objects %llu; drawing data handed over later "
        "%llu, waiting %d; compared and different %llu", static_cast<unsigned long long>(g.byPosition), static_cast<unsigned long long>(g.byGame), g.ix[0].longest, g.ix[1].longest,
        static_cast<unsigned long long>(objects), static_cast<unsigned long long>(g.handed), g.count, static_cast<unsigned long long>(g.differ));
}


// ---- self-test seams -----------------------------------------------------------------------------------------------
void SlateCloseTestSetup(const SlateCloseTest* t)
{
    for (Site& s : g_sites)
        if (s.at) WriteCode(s.at, std::span<const uint8_t>(s.was, s.n)), s = Site{};
    for (Index& ix : g.ix) Reset(ix), ix.pause = 0, ix.longest = 0;
    g.parts = 0, g.rawVts = 0, g.first = 0, g.count = 0, g.renderer = nullptr;
    g.byPosition = g.byGame = g.handed = g.differ = 0;
    g_mode = 0, g_parts = 7, g_foreign = false, g_objects = 0;
    g_test = t;
    if (!t) return;
    g.parts = 7;
    g.app = t->app, g.referencer = t->referencer;
    g.removeAll = reinterpret_cast<RemoveAllFn>(t->removeAll), g.swap = reinterpret_cast<SwapFn>(t->swap), g.shrink = reinterpret_cast<ShrinkFn>(t->shrink);
    g.removeObject = reinterpret_cast<RemoveObjectFn>(t->removeObject), g.objShrink = reinterpret_cast<ObjShrinkFn>(t->objShrink);
    g.destroy = reinterpret_cast<DestroyFn>(t->destroy);
}
int32_t SlateCloseTestRemoveAll(void* list, const void* obj) { return RemoveAllHook(static_cast<List*>(list), obj); }
void SlateCloseTestRemoveObject(uint8_t* obj) { RemoveObjectHook(obj); }
void SlateCloseTestDestroy(void* renderer, void* data) { DestroyHook(renderer, data); }
void SlateCloseTestCounts(SlateCloseCounts* c)
{
    c->byPosition = static_cast<int>(g.byPosition), c->byGame = static_cast<int>(g.byGame), c->objects = static_cast<int>(g_objects.load()), c->waiting = g.count;
    c->differ = static_cast<int>(g.differ);
}

}  // namespace opf
