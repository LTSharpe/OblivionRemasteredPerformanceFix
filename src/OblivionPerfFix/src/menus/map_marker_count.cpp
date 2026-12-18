// The number of markers the world map will show, before the map was ever opened (S-051, worker mapfirst 2026-12-15).
// MapIconAhead makes as many spare markers behind a loading screen as the last map opening used. Before the session's first
// opening there is no such number, so it is read here from the old engine's own data, with the old engine's own rules.
//
// What the old engine does when the map opens (disassembly of game build 19115871):
//  * the world (exe+0x6565CB0, in the marker build exe+0x6565BC0): the current world (TES +0xB0), or its parent (+0xF8) when it
//    has one; without a current world, or with one that has no name (interiors): the world with the form id 0x3C.
//  * the markers (exe+0x671F380): the topmost parent's persistent cell (+0x68) and that of every world whose parent it is (the
//    list [0x9480018] + 0x18). Of each cell's reference list (+0xB8) those with the map-marker extra data (exe+0x6655B00).
//  * shown are those whose marker data has bit 0 of its flags set (known to the player) and whose form is not disabled (+0xC bit 11)
//    (exe+0x656623A).
// The quest targets' markers come on top (a few): the game makes those new.
//
// Read only: plain memory reads under an exception guard, no game function is called and no lock is taken (the old engine's cell lock
// is not taken on purpose: its owner may be waiting for the game thread). A list that changes meanwhile gives a wrong number at
// most; the caller wants the same number twice, some frames apart, and a wrong one only makes too many or too few spares, which the
// hand-out copes with. Every offset and constant is read from the game's code found by pattern; nothing is written.
// Anything not found: no number, and the first map opening is as in the game.
#include "common.h"

#include <cstring>

namespace opf {
namespace {

constexpr char kMarkers[] = "40 55 48 83 EC 20 48 8B E9 48 8B 89 ?? ?? ?? ?? 48 85 C9 74 0A 48 83 C4 20 5D E9 E1 FF FF FF 48 89 5C 24 38 B9 10 00 00 00";
constexpr char kWorld[] =
    "4C 39 25 ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 4C 8B E8 48 85 C0 74 31 48 8B C8 E8 ?? ?? ?? ?? 48 85 C0 74 "
    "10 49 8B CD E8 ?? ?? ?? ?? 4C 8B E8 48 85 C0 74 14 49 8B CD E8 ?? ?? ?? ?? 44 38 20 0F 85";
constexpr char kShown[] = "E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 8B 43 0C C1 E8 0B A8 01 0F 85";
constexpr uint32_t kDisabled = 1u << 11;                 // kShown: mov eax,[form+0Ch]; shr eax,0Bh; test al,1
constexpr size_t kFormFlags = 0x0C, kFormId = 0x10;      // TESForm (kShown; crash_report.cpp reads the id there too)
constexpr size_t kTesInterior = 0x50;                    // TES: the interior cell (row_preload.cpp, crash_report.cpp)
constexpr int kMaxWorlds = 1024, kMaxRefs = 200000, kMaxExtras = 256;

MapMarkerSites g_s;
bool g_found = false;

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const uint8_t* Ptr(const void* p, size_t off)
{
    const uint8_t* v = nullptr;
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : nullptr;
}
// fn is "mov rax,[rcx+disp32]; ..." (tail: the bytes after it)
bool Getter(const GameModule& game, const uint8_t* fn, const char* tail, int32_t* off)
{
    static const Pattern mov = ParsePattern("48 8B 81 ?? ?? ?? ??");
    if (!game.text.Contains(fn) || !MatchesAt(fn, mov) || !MatchesAt(fn + 7, ParsePattern(tail))) return false;
    memcpy(off, fn + 3, 4);
    return *off > 0 && *off < 0x1000 && *off % 8 == 0;
}
bool At(const uint8_t* p, const char* bytes) { return MatchesAt(p, ParsePattern(bytes)); }

// the marker data of a reference, or nullptr: its extra-data list {+8 first, +0x10 presence bits}, each {+8 type, +0x10 next}
const uint8_t* MarkerOf(const uint8_t* ref)
{
    const uint8_t* const list = ref + g_s.extras;
    uint8_t bits = 0;
    if (!Rd(list + 0x10 + g_s.type / 8, &bits) || !(bits & (1u << (g_s.type % 8)))) return nullptr;
    const uint8_t* e = Ptr(list, 8);
    for (int i = 0; e && i < kMaxExtras; ++i, e = Ptr(e, 0x10)) {
        uint8_t t = 0;
        if (!Rd(e + 8, &t)) return nullptr;
        if (t == g_s.type) return Ptr(e, g_s.data);
    }
    return nullptr;
}
// the shown markers of one cell; -1: a list longer than any real one (read while it changed)
int CountCell(const uint8_t* cell)
{
    int n = 0;
    const uint8_t* node = cell ? cell + g_s.refs : nullptr;  // the first node {reference, next} lies in the cell
    for (int i = 0; node; ++i, node = Ptr(node, 8)) {
        if (i >= kMaxRefs) return -1;
        const uint8_t* const ref = Ptr(node, 0);
        const uint8_t* const m = ref ? MarkerOf(ref) : nullptr;
        uint8_t shown = 0;
        uint32_t form = 0;
        if (m && Rd(m + 0x18, &shown) && (shown & 1) && Rd(ref + kFormFlags, &form) && !(form & kDisabled)) ++n;
    }
    return n;
}
const uint8_t* Worlds() { const uint8_t* const t = Ptr(g_s.worlds, 0); return t ? t + g_s.head : nullptr; }  // the first node
const uint8_t* WorldById(uint32_t id)
{
    const uint8_t* node = Worlds();
    for (int i = 0; node && i < kMaxWorlds; ++i, node = Ptr(node, 8)) {
        const uint8_t* const w = Ptr(node, 0);
        uint32_t f = 0;
        if (w && Rd(w + kFormId, &f) && f == id) return w;
    }
    return nullptr;
}
bool Named(const uint8_t* world)  // the name function: the parent's name when it has one
{
    const uint8_t* const p = Ptr(world, static_cast<size_t>(g_s.parent));
    const uint8_t* const text = Ptr(p ? p : world, static_cast<size_t>(g_s.name));
    uint8_t c = 0;
    return text && Rd(text, &c) && c;
}

}  // namespace

bool MapMarkerCountDiscover(const GameModule& game, MapMarkerSites* out)
{
    const auto a = FindAll(game.text, ParsePattern(kMarkers));
    const auto b = FindAll(game.text, ParsePattern(kWorld));
    const auto c = FindAll(game.text, ParsePattern(kShown));
    if (a.size() != 1 || b.size() != 1 || c.size() != 1) return false;
    const uint8_t *const m = a[0], *const w = b[0], *const v = c[0];
    if (!game.text.Contains(m + 0xC8) || !game.text.Contains(w + 0x80) || PrimaryFunction(game, w) != PrimaryFunction(game, v)) return false;
    MapMarkerSites s;
    // the marker list: the parent, the persistent cell, the world list
    memcpy(&s.parent, m + 12, 4);
    int32_t p2 = 0;
    memcpy(&p2, m + 0x8B, 4);
    if (!At(m + 0x56, "48 8B 4D ?? 48 85 C9 74 0D") || !At(m + 0x62, "E8") || !At(m + 0x6C, "48 8B 1D") || !At(m + 0x73, "48 83 C3 ?? 74") ||
        !At(m + 0x80, "48 8B 0B") || !At(m + 0x88, "48 39 A9") || p2 != s.parent || !At(m + 0x96, "48 8B 49 ??") || m[0x99] != m[0x59] ||
        !At(m + 0xA7, "48 8B 5B 08"))
        return false;
    s.cell = m[0x59], s.head = m[0x76];
    s.worlds = RipTarget(m + 0x6C, 3, 7);
    // one cell's list: its offset, the extra data's
    const uint8_t* const f = RipTarget(m + 0x62, 1, 5);
    if (!game.text.Contains(f) || !At(f + 0x29, "48 8D B5") || !At(f + 0x46, "48 8B 1E") || !At(f + 0x66, "E8") || !At(f + 0xAA, "48 8B 76 08"))
        return false;
    memcpy(&s.refs, f + 0x2C, 4);
    const uint8_t* const x = RipTarget(f + 0x66, 1, 5);
    if (!game.text.Contains(x) || !At(x, "48 81 C1 ?? ?? ?? ?? E9")) return false;
    memcpy(&s.extras, x + 3, 4);
    const uint8_t* const y = RipTarget(x + 7, 1, 5);
    if (!game.text.Contains(y) || !At(y, "48 83 EC 28 B2 ?? E8 ?? ?? ?? ?? 48 85 C0 74 09 48 8B 40 ??")) return false;
    s.type = y[5], s.data = y[19];
    const uint8_t* const g = RipTarget(y + 6, 1, 5);  // BaseExtraList::GetExtraData: the bits at +0x10, the list at +8, {+8 type, +0x10 next}
    if (!game.text.Contains(g) || !At(g + 0x3E, "41 84 54 30 10") || !At(g + 0xE8, "48 8B 5E 08") || !At(g + 0xF6, "44 38 7B 08") ||
        !At(g + 0x128, "48 8B 5B 10"))
        return false;
    // which world
    s.tes = RipTarget(w + 13, 3, 7);
    if (!Getter(game, RipTarget(w + 20, 1, 5), "C3", &s.world) || !Getter(game, RipTarget(w + 36, 1, 5), "C3", &p2) || p2 != s.parent ||
        RipTarget(w + 49, 1, 5) != RipTarget(w + 36, 1, 5) || !Getter(game, RipTarget(w + 65, 1, 5), "48 85 C0 74 16 48 8B 40 ??", &p2) ||
        p2 != s.parent || !At(w + 0x66, "4D 39 A7 ?? ?? ?? ?? 75 2E B9 ?? ?? ?? ?? E8"))
        return false;
    s.name = RipTarget(w + 65, 1, 5)[15];
    memcpy(&s.fallback, w + 0x70, 4);
    // which markers
    if (RipTarget(v, 1, 5) != x || !At(RipTarget(v + 8, 1, 5), "0F B6 41 18 24 01 C3")) return false;
    if (!game.data.Contains(s.tes) || !game.data.Contains(s.worlds) || s.refs <= 0 || s.refs > 0x1000 || s.extras <= 0 || s.extras > 0x1000 ||
        s.type < 8 || s.type > 0x7F)
        return false;
    *out = s;
    return true;
}
// start-up, with MapIconAhead or MapPageAhead on (no code is changed); nullptr or what was not found
const char* MapMarkerCountInstall()
{
    if (!g_found) g_found = MapMarkerCountDiscover(Game(), &g_s);
    return g_found ? nullptr : "the old engine's marker list";
}
// a game is loaded (not the title screen): the old engine has an interior or a world
bool MapMarkerGameUp()
{
    const uint8_t* const tes = g_found ? Ptr(g_s.tes, 0) : nullptr;
    return tes && (Ptr(tes, kTesInterior) || Ptr(tes, static_cast<size_t>(g_s.world)));
}
// the markers of the world map if it opened now, without quest targets; < 0 = not known (why)
int MapMarkerCount(const char** why)
{
    if (!g_found) return *why = "the old engine's marker list was not found", -1;
    if (!MapMarkerGameUp()) return *why = "no game is loaded yet", -1;
    const uint8_t* w = Ptr(Ptr(g_s.tes, 0), static_cast<size_t>(g_s.world));
    if (const uint8_t* const p = w ? Ptr(w, static_cast<size_t>(g_s.parent)) : nullptr) w = p;
    if (!w || !Named(w)) w = WorldById(g_s.fallback);
    if (!w) return *why = "the map's world is not known", -1;
    for (int i = 0; i < 8; ++i)  // the topmost parent
        if (const uint8_t* const p = Ptr(w, static_cast<size_t>(g_s.parent))) w = p;
        else break;
    int n = CountCell(Ptr(w, static_cast<size_t>(g_s.cell)));
    const uint8_t* node = Worlds();
    for (int i = 0; n >= 0 && node; ++i, node = Ptr(node, 8)) {
        if (i >= kMaxWorlds) n = -1;
        const uint8_t* const o = n >= 0 ? Ptr(node, 0) : nullptr;
        if (!o || Ptr(o, static_cast<size_t>(g_s.parent)) != w) continue;
        const int k = CountCell(Ptr(o, static_cast<size_t>(g_s.cell)));
        n = k < 0 ? -1 : n + k;
    }
    if (n < 0) *why = "the marker list changed while it was read";
    return n;
}

// self-test: the count on fake worlds (0 = passed)
int MapMarkerCountTestSteps()
{
    int fail = 0, bit = 1;
    auto check = [&](bool c) {
        if (!c) fail |= bit;
        bit <<= 1;
    };
    const MapMarkerSites was = g_s;
    const bool found = g_found;
    alignas(16) static uint8_t tes[0x100], table[0x40], world[3][0x200], cell[3][0x100], ref[8][0x100], extra[8][0x20], mark[8][0x20], node[8][0x10], wnode[2][0x10];
    memset(tes, 0, sizeof tes), memset(table, 0, sizeof table);
    memset(world, 0, sizeof world), memset(cell, 0, sizeof cell), memset(ref, 0, sizeof ref), memset(extra, 0, sizeof extra);
    memset(mark, 0, sizeof mark), memset(node, 0, sizeof node), memset(wnode, 0, sizeof wnode);
    static const char* const name = "Cyrodiil";
    static uint8_t *tesAt = tes, *tableAt = table;
    auto ptr = [](uint8_t* at, const void* p) { memcpy(at, &p, 8); };
    g_s = MapMarkerSites{};
    g_s.tes = reinterpret_cast<uint8_t*>(&tesAt), g_s.worlds = reinterpret_cast<uint8_t*>(&tableAt);
    g_s.world = 0xB0, g_s.parent = 0xF8, g_s.name = 0x50, g_s.cell = 0x68, g_s.head = 0x18, g_s.refs = 0xB8, g_s.extras = 0x88;
    g_s.type = 0x33, g_s.data = 0x18, g_s.fallback = 0x3C;
    g_found = true;
    // worlds: 0 = the big one (id 0x3C, named), 1 = a city in it, 2 = another world without markers
    const uint32_t ids[3] = {0x3C, 0x100, 0x200};
    for (int i = 0; i < 3; ++i) memcpy(world[i] + 0x10, &ids[i], 4), ptr(world[i] + 0x50, name), ptr(world[i] + 0x68, cell[i]);
    ptr(world[1] + 0xF8, world[0]);
    ptr(table + 0x18, world[0]), ptr(table + 0x20, wnode[0]), ptr(wnode[0], world[1]), ptr(wnode[0] + 8, wnode[1]), ptr(wnode[1], world[2]);
    // references: 0-3 markers (3 disabled, 2 not known), 4 without marker data, all in the big world; 5 a marker in the city
    for (int i = 0; i < 6; ++i) {
        ptr(extra[i] + 0x18, mark[i]);
        extra[i][8] = static_cast<uint8_t>(i == 4 ? 0x32 : 0x33);
        ptr(ref[i] + 0x88 + 8, extra[i]);
        ref[i][0x88 + 0x10 + 6] = static_cast<uint8_t>(i == 4 ? 4 : 8);
        mark[i][0x18] = static_cast<uint8_t>(i == 2 ? 2 : 3);
    }
    const uint32_t dis = 1u << 11;
    memcpy(ref[3] + 0xC, &dis, 4);
    ptr(cell[0] + 0xB8, ref[0]), ptr(cell[0] + 0xC0, node[0]);
    for (int i = 1; i < 5; ++i) ptr(node[i - 1], ref[i]), ptr(node[i - 1] + 8, i < 4 ? node[i] : nullptr);
    ptr(cell[1] + 0xB8, ref[5]);
    const char* why = "";
    check(!MapMarkerGameUp() && MapMarkerCount(&why) == -1 && strstr(why, "no game"));  // the title screen
    ptr(tes + 0xB0, world[0]);
    check(MapMarkerGameUp() && MapMarkerCount(&why) == 3);  // two known and enabled ones and the city's
    ptr(tes + 0xB0, world[1]);
    check(MapMarkerCount(&why) == 3);  // in the city: the parent's map
    ptr(tes + 0xB0, nullptr), ptr(tes + 0x50, cell[2]);
    check(MapMarkerCount(&why) == 3);  // an interior: the world 0x3C
    ptr(tes + 0xB0, world[2]);
    check(MapMarkerCount(&why) == 0);  // another world: its own (none)
    ptr(tes + 0xB0, world[0]);
    mark[2][0x18] = 3;
    check(MapMarkerCount(&why) == 4);  // a place found since
    ptr(node[3] + 8, node[0]);  // a list that never ends (changed while read)
    check(MapMarkerCount(&why) == -1);
    ptr(node[3] + 8, reinterpret_cast<const void*>(static_cast<uintptr_t>(0x10)));  // a bad pointer: no fault
    check(MapMarkerCount(&why) == 4);
    g_s = was, g_found = found;
    return fail;
}

}  // namespace opf
