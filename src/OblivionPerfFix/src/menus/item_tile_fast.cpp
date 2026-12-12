// ItemTileFast (worker tilefastbuild 2026-12-11; S-051 container opens; design notes L9 + L2b):
// two searches of the old engine's container item list build that grow with the square of the number of items, cut to
// what they can actually find, with the same results.
//
// Every container, corpse or merchant-container open builds its item list in the old engine (Update_Container_Menu_Item_
// List_Handler, build 19115871 exe+0x675C060, on the old-engine thread; the game thread waits for it). For each item
// (the container's and all of the player's) it makes the item's tiles from the menu's item template (exe+0x675A2F0 >
// exe+0x66F9590). Two parts of that work walk every item tile made so far:
//
// L9, the re-use search. Before making an item's tiles the build walks every child of the list tile (cont_list_contents)
// from the tail, looking for a tile left over from the previous build of the same menu (marked stale, trait 0xFAA = -99,
// by a loop at the build's start) with the same name and pass, to re-use it. A container menu is read fresh from its
// layout file at every open, so on an open the list starts empty: every child the walk meets was made in this build,
// whose 0xFAA was set to its list index (>= -1, exe+0x675A54A), so the walk can never find one (O(n^2) reads, 2.6 / 8.8 /
// 14.7 ms per open with ~170 / +100 / +200 items in our runs). The stale-marking loop's "has trait 0xFB8" call
// (exe+0x675C642) counts the children it visits; the walk (exe+0x675C85F, `mov r12,[rax+70h]; test r12,r12`) starts at
// an empty list instead when that count is 0 in this build. Builds that start with children (a refresh after a take or
// give) keep the game's walk. Identical: the walk only reads (0x66F1EE0 / 0x66F2430 / 0x663D360 are getters; its stack
// slot [rsp+60h] is written and read only inside it), and in a build with no child at the start it can only end without
// a match, which is the path taken. Exit registers (review tilefastrev S3-2): the skip leaves by the `je` that bypasses
// `mov r14d,[rsp+34h]` (exe+0x675C91D), identical because r14d == [rsp+34h] at the walk (both written at exe+0x675C827 /
// 0x675C82A); rsi / rdi / rax are rewritten before any read.
//
// L2b, the scroll-bar name search. The item template names "cont_scroll_bar" four times (and "cont_item_icon"); each
// name is resolved when the template's operators are linked (exe+0x66F2470 > exe+0x66F5550 at exe+0x66F255A): a
// pre-order search from the menu's tile, first case-insensitive name match wins. Tiles are prepended to their parent's
// child list, so the search walks the list tile's whole subtree (every item made so far, ~11 tiles each) before it
// reaches the scroll bar: ~92 % of the ~0.7-1.7 million tiles visited per open. Inside one build the answer is
// remembered per (menu tile, query text), and only when it lies outside the list tile's subtree: the build changes the
// tree only below the list tile (new item subtrees are put at the head of its children; the item's root tile is renamed
// to the item's name after its template is made, spaces -> '_'), so a remembered answer R can only change if a tile with
// a matching name appears there. That is checked with the game's own search on the newest item subtree: before each
// item's template is made (the previous item, now with its final name: a player-named item called "cont scroll bar"
// gives a root tile "cont_scroll_bar", which stock finds first) and on every remembered answer (the item being made).
// A match drops the remembered answer and the game's full search runs. The memory is used only while an item's template
// is made from exe+0x675A2F0 (exe+0x675A41E) in a build whose list started empty (as L9), only for searches from the
// list's own menu tile, and only while the newest child of the list is the tile the last template made (else it is
// emptied for the rest of the build). Duplicate names and the search order are the game's: R is what the game's search
// returned, and the tiles before it in the order are unchanged or checked.
// The inventory and stats pages (inv_scroll_bar, stat_p3_scroll_bar) use the same name search from their own list
// builds; they are not covered (their windows and mutations are not audited).
//
// Lab mode 2 (verify): the walk runs as stock and the build counts walks against new item tiles (a fresh build must make
// one new tile per walk, i.e. the walk found nothing); every remembered answer also runs the game's search, compares the
// tile pointers, counts differences and returns the game's answer.
//
// Ini [Fixes] ItemTileFast: 0 = off (not installed), 1 = on; lab 2 = verify. Installed at start-up only (a late load
// refuses with a log line), then live (a switch takes effect at the next list build). Shares the build's begin and end
// calls with ItemSortMemo (container_list_window.cpp).
#include "common.h"

#include <atomic>
#include <cstddef>
#include <cstring>

namespace opf {
namespace {

// In the list build: the stale-marking loop (exe+0x675C613): mov rbx,[rbp+list]; mov rbx,[rbx+68h]; movss xmm7,[-99.0];
// test rbx,rbx; je; nop; lea rax,[rbx+10h]; mov rbx,[rbx]; mov rdi,[rax]; mov edx,0FB8h; mov rcx,rdi; call has-trait
// (+0x2F); test rax,rax; je; movaps xmm2,xmm7; mov edx,0FAAh; mov rcx,rdi; call set-float
constexpr char kStale[] =
    "48 8B 5D ?? 48 8B 5B 68 F3 0F 10 3D ?? ?? ?? ?? 48 85 DB 74 ?? 0F 1F 84 00 00 00 00 00 48 8D 43 10 48 8B 1B 48 8B 38 "
    "BA B8 0F 00 00 48 8B CF E8 ?? ?? ?? ?? 48 85 C0 74 ?? 0F 28 D7 BA AA 0F 00 00 48 8B CF E8";
constexpr size_t kStaleListDisp = 3, kStaleMarker = 8, kStaleCount = 0x2F;
// The re-use walk (exe+0x675C85B): mov rax,[rbp+list]; mov r12,[rax+70h]; test r12,r12 (+4, 7 bytes); je new-tile; nop;
// lea rax,[r12+10h]; mov r12,[r12+8]; mov r14,[rax]; mov edx,0FBCh; ...; mov edx,0FAFh; ...; mov edx,0FAAh; mov rcx,r14;
// call get-float; ucomiss xmm0,xmm7; jp; jne
constexpr char kWalk[] =
    "48 8B 45 ?? 4C 8B 60 70 4D 85 E4 0F 84 ?? ?? ?? ?? 0F 1F 40 00 49 8D 44 24 10 4D 8B 64 24 08 4C 8B 30 BA BC 0F 00 00 "
    "49 8B CE E8 ?? ?? ?? ?? F3 0F 2C C0 89 44 24 ?? BA AF 0F 00 00 49 8B CE E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B 0E E8 ?? ?? "
    "?? ?? 48 85 C0 74 ?? BA AA 0F 00 00 49 8B CE E8 ?? ?? ?? ?? 0F 2E C7 7A ?? 75";
constexpr size_t kWalkListDisp = 3, kWalkSite = 4;
constexpr uint8_t kWalkOrig[7] = {0x4C, 0x8B, 0x60, 0x70, 0x4D, 0x85, 0xE4};
// The new-tile call (exe+0x675C944): mov r9d,edi; lea rdx,[rbp+..]; mov rcx,r13; call item-tile maker (+10); mov rsi,rax
constexpr char kCreate[] = "44 8B CF 48 8D 55 ?? 49 8B CD E8 ?? ?? ?? ?? 48 8B F0";
constexpr size_t kCreateSite = 10;
// In the item tile maker (exe+0x675A407): the template call with the menu's list tile: ...; xor r9d,r9d; mov r8,r15;
// mov rdx,[r13+60h]; mov rcx,r13; call exe+0x66F9590 (+0x17); mov rdi,rax; test rax,rax; je
constexpr char kInst[] =
    "66 89 7C 24 42 66 89 7C 24 40 45 33 C9 4D 8B C7 49 8B 55 60 49 8B CD E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 0F 84";
constexpr size_t kInstSite = 0x17;
// In the name look-up exe+0x66F2470: the walk up to the tile below the top, then the search (+0x31): test rbx,rbx; je;
// nop; mov rax,[rbx+20h]; test rax,rax; je; cmp [rax+20h],rsi; je; mov rbx,rax; jmp; mov dl,1; xor ecx,ecx; call;
// mov rbx,[rax+0A0h]; mov rdx,rdi; mov rcx,rbx; call exe+0x66F5550; jmp
constexpr char kDfsSiteP[] =
    "48 85 DB 74 ?? ?? ?? 48 8B 43 20 48 85 C0 74 ?? 48 39 70 20 74 ?? 48 8B D8 EB ?? B2 01 33 C9 E8 ?? ?? ?? ?? 48 8B 98 A0 00 "
    "00 00 48 8B D7 48 8B CB E8 ?? ?? ?? ?? E9";
constexpr size_t kDfsSite = 0x31;
// The search exe+0x66F5550: name at tile+10h compared with _stricmp (import), children list at tile+68h (node: next +0,
// tile +10h), recursion (+0x4D).
constexpr char kDfsFn[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 48 85 C9 74 ?? 48 8B 49 10 48 85 C9 74 ?? FF 15 ?? ?? ?? ?? 85 C0 75 ?? "
    "48 8B C3 48 8B 5C 24 30 48 83 C4 20 5F C3 48 8B 5B 68 48 85 DB 74 ?? ?? 48 8D 4B 10 48 8B D7 48 8B 09 48 8B 1B E8";
constexpr size_t kDfsRecurse = 0x4D;
constexpr char kHasTrait[] = "48 8B 41 30 48 85 C0 74";  // exe+0x66F27F0
constexpr char kInstFn[] = "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 20 49 8B F0 4C 8B F2";  // exe+0x66F9590

// Tile layout (from the search and the look-up): name char* +10h, parent +20h, children list head +68h (node: next +0, tile +10h).
// The child list (exe+0x66F5A50, the attach): head node +68h, tail node +70h, child count +78h (dword, ++ per attach).
constexpr size_t kName = 0x10, kParent = 0x20, kChildren = 0x68, kChildCount = 0x78, kNodeTile = 0x10;

// The thunks' shared block (read by our machine code at fixed offsets).
struct Ctl {
    volatile uint32_t owner;     // +0: thread of the open window with ItemTileFast on (0 = none)
    volatile uint32_t armed;     // +4: 1 = skip the walk when the list started empty (mode 1)
    volatile uint64_t children;  // +8: children counted by the stale-marking loop in this build
    volatile uint64_t walks;     // +10h: re-use walks reached in this build
    volatile uint64_t skipped;   // +18h: walks skipped
};
static_assert(offsetof(Ctl, armed) == 4 && offsetof(Ctl, children) == 8 && offsetof(Ctl, walks) == 0x10 && offsetof(Ctl, skipped) == 0x18);
Ctl g_ctl{};
void ClearCtl()
{
    g_ctl.owner = 0;
    g_ctl.armed = 0;
    g_ctl.children = 0;
    g_ctl.walks = 0;
    g_ctl.skipped = 0;
}

using DfsFn = uint8_t* (*)(uint8_t* root, const char* query);
using Fn4 = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
DfsFn g_dfs = nullptr;   // exe+0x66F5550 (or a fake in the self-test)
Fn4 g_instFn = nullptr;  // exe+0x66F9590 (or a fake)
uint8_t* g_thunks = nullptr;
bool g_installed = false, g_searched = false, g_testing = false;
std::atomic<int> g_mode{0};

// One build's state: only the build's (owner) thread reads or writes it.
int g_buildMode = 0;
uint8_t* g_list = nullptr;      // the list tile the template calls name
uint8_t* g_root = nullptr;      // its menu tile (the search root of its look-ups)
uint8_t* g_lastHead = nullptr;  // the list's newest child after the last template
bool g_inInst = false, g_broken = false;
uint64_t g_creates = 0;
uint32_t g_items = 0;  // item roots our templates put under the list in this build (the list started empty)
struct Memo {
    uint8_t* result;
    uint32_t len;
    char text[64];
};
constexpr int kMemoMax = 8;
Memo g_memo[kMemoMax];
int g_memoUsed = 0;

std::atomic<uint64_t> g_builds{0}, g_fresh{0}, g_skipped{0}, g_walks{0}, g_creates2{0}, g_walkDiff{0};
std::atomic<uint64_t> g_lookups{0}, g_hits{0}, g_kept{0}, g_dropRenamed{0}, g_dropNewest{0}, g_tripped{0}, g_verified{0}, g_mismatch{0};
uint64_t g_logged = 0;

uint8_t* At(uint8_t* p, size_t off) { return *reinterpret_cast<uint8_t**>(p + off); }
uint8_t* Head(uint8_t* list)
{
    uint8_t* const node = At(list, kChildren);
    return node ? At(node, kNodeTile) : nullptr;
}
// the look-up's search root for a tile (exe+0x66F2470: up to the tile whose parent has no parent)
uint8_t* RootOf(uint8_t* t)
{
    for (int i = 0; t && i < 4096; ++i) {
        uint8_t* const p = At(t, kParent);
        if (!p || !At(p, kParent)) return t;
        t = p;
    }
    return nullptr;
}
bool InsideList(uint8_t* t)
{
    for (int i = 0; t && i < 4096; ++i, t = At(t, kParent))
        if (t == g_list) return true;
    return t != nullptr;  // a chain longer than 4096: treat as inside (not kept)
}

void Forget()
{
    g_memoUsed = 0;
}

void Drop(int i)
{
    if (g_memoUsed > 0 && i < g_memoUsed) g_memo[i] = g_memo[--g_memoUsed];
}

// The list is exactly what our templates made (review tilefastrev S2-1, O(1)): its child count is g_items and its newest child
// the last template's item, or (during a template, newItem) one more child at the head whose next is that item. Anything else
// (a second new tile under the list, a removal, an attach elsewhere in the list) -> the premise is gone.
bool ListIsOurs(uint8_t* l, bool newItem)
{
    const uint32_t count = *reinterpret_cast<const uint32_t*>(l + kChildCount);
    uint8_t* const node = At(l, kChildren);
    uint8_t* const head = node ? At(node, kNodeTile) : nullptr;
    if (head == g_lastHead) return count == g_items;
    if (!newItem || !node || count != g_items + 1) return false;
    uint8_t* const next = At(node, 0);
    return (next ? At(next, kNodeTile) : nullptr) == g_lastHead;
}

void Trip()
{
    g_tripped.fetch_add(1, std::memory_order_relaxed);
    g_broken = true;
    Forget();
}

uint8_t* DfsHook(uint8_t* root, const char* query)
{
    const uint32_t owner = g_ctl.owner;
    if (!owner || owner != GetCurrentThreadId() || !g_inInst || g_broken || root != g_root || !root || !query) return g_dfs(root, query);
    g_lookups.fetch_add(1, std::memory_order_relaxed);
    const size_t len = strnlen(query, sizeof Memo::text);
    if (len >= sizeof Memo::text) return g_dfs(root, query);
    if (!ListIsOurs(g_list, true)) {  // something besides this item's root changed the list: the game's searches from now on
        Trip();
        return g_dfs(root, query);
    }
    for (int i = 0; i < g_memoUsed; ++i) {
        Memo& m = g_memo[i];
        if (m.len != len || memcmp(m.text, query, len) != 0) continue;
        uint8_t* const head = Head(g_list);
        if (head && g_dfs(head, query)) {  // the item being made has a tile of that name: the game's search decides
            g_dropNewest.fetch_add(1, std::memory_order_relaxed);
            Drop(i);
            break;
        }
        g_hits.fetch_add(1, std::memory_order_relaxed);
        if (g_buildMode == 2) {
            uint8_t* const r = g_dfs(root, query);
            g_verified.fetch_add(1, std::memory_order_relaxed);
            if (r != m.result) g_mismatch.fetch_add(1, std::memory_order_relaxed);
            return r;
        }
        return m.result;
    }
    uint8_t* const r = g_dfs(root, query);
    if (r && g_memoUsed < kMemoMax && !InsideList(r)) {
        Memo& m = g_memo[g_memoUsed++];
        m.result = r;
        m.len = static_cast<uint32_t>(len);
        memcpy(m.text, query, len);
        m.text[len] = 0;
        g_kept.fetch_add(1, std::memory_order_relaxed);
    }
    return r;
}

uint64_t InstHook(uint64_t menu, uint64_t list, uint64_t name, uint64_t r9)
{
    if (!g_buildMode || g_ctl.owner != GetCurrentThreadId()) return g_instFn(menu, list, name, r9);
    ++g_creates;
    uint8_t* const l = reinterpret_cast<uint8_t*>(list);
    if (g_ctl.children != 0 || g_broken || !l) return g_instFn(menu, list, name, r9);  // refresh build: the game's searches
    if (l != g_list) {
        if (g_list) {  // another list tile in the same build: not expected
            Trip();
            return g_instFn(menu, list, name, r9);
        }
        g_list = l;
        g_root = RootOf(l);
    }
    uint8_t* const head = Head(l);
    if (head != g_lastHead || !ListIsOurs(l, false)) {  // something else changed the list since the last template
        Trip();
        return g_instFn(menu, list, name, r9);
    }
    if (head)  // the previous item, renamed to its item's name after its template: its names against the remembered queries
        for (int i = 0; i < g_memoUsed;) {
            if (g_dfs(head, g_memo[i].text)) {
                g_dropRenamed.fetch_add(1, std::memory_order_relaxed);
                Drop(i);
            } else ++i;
        }
    g_inInst = true;
    const uint64_t r = g_instFn(menu, list, name, r9);
    g_inInst = false;
    // the new item must be the list's one new child, at its head, in front of the previous item: else stop remembering
    const bool ours = !g_broken && reinterpret_cast<uint8_t*>(r) == Head(l) && ListIsOurs(l, true);
    g_lastHead = Head(l);
    if (!ours) {
        if (!g_broken) Trip();
    } else ++g_items;
    return r;
}

void BuildBegins(DWORD tid)
{
    Forget();
    g_list = g_root = g_lastHead = nullptr;
    g_inInst = g_broken = false;
    g_creates = 0;
    g_items = 0;
    g_buildMode = g_installed || g_testing ? g_mode.load(std::memory_order_relaxed) : 0;
    g_ctl.children = 0;
    g_ctl.walks = 0;
    g_ctl.skipped = 0;
    g_ctl.armed = g_buildMode == 1 ? 1u : 0u;
    g_ctl.owner = g_buildMode ? static_cast<uint32_t>(tid) : 0u;
}

void BuildEnds()
{
    if (g_buildMode && g_ctl.owner == GetCurrentThreadId()) {
        g_builds.fetch_add(1, std::memory_order_relaxed);
        if (g_ctl.children == 0) {
            g_fresh.fetch_add(1, std::memory_order_relaxed);
            g_walks.fetch_add(g_ctl.walks, std::memory_order_relaxed);
            g_creates2.fetch_add(g_creates, std::memory_order_relaxed);
            if (g_ctl.walks != g_creates) g_walkDiff.fetch_add(1, std::memory_order_relaxed);
        }
        g_skipped.fetch_add(g_ctl.skipped, std::memory_order_relaxed);
    }
    g_ctl.owner = 0;
    g_ctl.armed = 0;
    g_buildMode = 0;
    g_inInst = false;
    Forget();
}

// ---- the two machine-code thunks (their bytes are also run by the self-test) ----
// count: if (gs:[48h] == ctl.owner) ++ctl.children; jmp has-trait
//   mov r11,&ctl; mov eax,gs:[48h]; cmp eax,[r11]; jne +4; inc qword [r11+8]; jmp [rip+0]; dq target
size_t BuildCountThunk(uint8_t* out, const void* ctl, const void* target)
{
    const uint8_t a[] = {0x49, 0xBB};
    const uint8_t b[] = {0x65, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00, 0x41, 0x3B, 0x03, 0x75, 0x04, 0x49, 0xFF, 0x43, 0x08,
                         0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    size_t n = 0;
    memcpy(out + n, a, sizeof a), n += sizeof a;
    memcpy(out + n, &ctl, 8), n += 8;
    memcpy(out + n, b, sizeof b), n += sizeof b;
    memcpy(out + n, &target, 8), n += 8;
    return n;  // 41
}
// walk (called from the 7-byte site, flags of `test r12,r12` survive the ret into the game's je):
//   mov r12,[rax+70h]; mov r11,&ctl; mov eax,gs:[48h]; cmp eax,[r11]; jne T; inc qword [r11+10h]; cmp dword [r11+4],0; je T;
//   cmp qword [r11+8],0; jne T; inc qword [r11+18h]; xor r12d,r12d; T: test r12,r12; ret
// rax is dead after the site (both paths write it before reading), r11 is not read before the next call.
size_t BuildWalkThunk(uint8_t* out, const void* ctl)
{
    const uint8_t a[] = {0x4C, 0x8B, 0x60, 0x70, 0x49, 0xBB};
    const uint8_t b[] = {0x65, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00,  // mov eax,gs:[48h]
                         0x41, 0x3B, 0x03, 0x75, 0x19,                    // cmp eax,[r11]; jne T
                         0x49, 0xFF, 0x43, 0x10,                          // inc qword [r11+10h]
                         0x41, 0x83, 0x7B, 0x04, 0x00, 0x74, 0x0E,        // cmp dword [r11+4],0; je T
                         0x49, 0x83, 0x7B, 0x08, 0x00, 0x75, 0x07,        // cmp qword [r11+8],0; jne T
                         0x49, 0xFF, 0x43, 0x18,                          // inc qword [r11+18h]
                         0x45, 0x33, 0xE4,                                // xor r12d,r12d
                         0x4D, 0x85, 0xE4, 0xC3};                         // T: test r12,r12; ret
    size_t n = 0;
    memcpy(out + n, a, sizeof a), n += sizeof a;
    memcpy(out + n, &ctl, 8), n += 8;
    memcpy(out + n, b, sizeof b), n += sizeof b;
    return n;  // 56
}

bool Fail(const char* why)
{
    Log("[tilefast] ItemTileFast not installed: %s", why);
    return false;
}

}  // namespace

bool ItemTileFastFind(const GameModule& game, ItemTileFastSites* out)
{
    *out = {};
    ContainerListWindowSites w;
    if (!ContainerListWindowFind(game, &w)) return false;
    const auto stales = FindAll(game.text, ParsePattern(kStale));
    const auto walks = FindAll(game.text, ParsePattern(kWalk));
    const auto creates = FindAll(game.text, ParsePattern(kCreate));
    const auto insts = FindAll(game.text, ParsePattern(kInst));
    const auto dfss = FindAll(game.text, ParsePattern(kDfsSiteP));
    if (stales.size() != 1 || walks.size() != 1 || insts.size() != 1 || dfss.size() != 1) return false;
    // the stale loop, the walk and the new-tile call in this order inside the window, the walk on the stale loop's list slot
    uint8_t* create = nullptr;
    for (uint8_t* c : creates)
        if (PrimaryFunction(game, c) == w.function && c > walks[0] && (!create || c < create)) create = c;
    if (!create) return false;
    if (PrimaryFunction(game, stales[0]) != w.function || PrimaryFunction(game, walks[0]) != w.function) return false;
    if (!(w.begin < stales[0] && stales[0] < walks[0] && walks[0] < create && create < w.end)) return false;
    if (stales[0][kStaleListDisp] != walks[0][kWalkListDisp]) return false;
    out->listBuild = w.function;
    out->count = stales[0] + kStaleCount;
    out->hasTrait = RipTarget(out->count, 1, 5);
    out->marker = RipTarget(stales[0] + kStaleMarker, 4, 8);
    out->walk = walks[0] + kWalkSite;
    out->create = create + kCreateSite;
    out->tileMaker = RipTarget(out->create, 1, 5);
    out->inst = insts[0] + kInstSite;
    out->instFn = RipTarget(out->inst, 1, 5);
    out->dfs = dfss[0] + kDfsSite;
    out->dfsFn = RipTarget(out->dfs, 1, 5);
    out->lookup = PrimaryFunction(game, dfss[0]);
    if (PrimaryFunction(game, out->inst) != out->tileMaker) return false;  // the template call is the new-tile maker's own
    if (!game.text.Contains(out->hasTrait) || !game.text.Contains(out->instFn) || !game.text.Contains(out->dfsFn)) return false;
    if (!game.rdata.Contains(out->marker) && !game.data.Contains(out->marker)) return false;
    float marker;
    memcpy(&marker, out->marker, 4);
    if (marker != -99.0f) return false;  // the stale mark the walk compares against
    if (!MatchesAt(out->dfsFn, ParsePattern(kDfsFn)) || RipTarget(out->dfsFn + kDfsRecurse, 1, 5) != out->dfsFn) return false;
    return MatchesAt(out->hasTrait, ParsePattern(kHasTrait)) && MatchesAt(out->instFn, ParsePattern(kInstFn)) &&
           memcmp(out->walk, kWalkOrig, sizeof kWalkOrig) == 0;
}

void ItemTileFastBuildBegins(DWORD tid) { BuildBegins(tid); }
void ItemTileFastBuildEnds() { BuildEnds(); }

bool InstallItemTileFast(bool beforeGameCode)
{
    if (g_installed) return true;
    if (g_searched) return false;
    g_searched = true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    const GameModule& game = Game();
    ItemTileFastSites s;
    if (!ItemTileFastFind(game, &s))
        return Fail("the container item list build's re-use walk / item template / name search not found by their byte patterns (another game version?)");
    if (!MatchesAtCallable(s.dfsFn, ParsePattern(kDfsFn), "tilefast") || !MatchesAtCallable(s.instFn, ParsePattern(kInstFn), "tilefast") ||
        !MatchesAtCallable(s.hasTrait, ParsePattern(kHasTrait), "tilefast"))
        return Fail("a called function's start changed (another mod?)");
    if (!InstallContainerListWindow(beforeGameCode)) return Fail("the container list window is not installed (see the [listwin] line)");
    // count thunk +0, walk thunk +64, jmp [rip] -> InstHook +128, jmp [rip] -> DfsHook +144
    uint8_t* const t = AllocNearGame(192);
    if (!t) return Fail("no free memory near the game's code");
    BuildCountThunk(t, &g_ctl, s.hasTrait);
    BuildWalkThunk(t + 64, &g_ctl);
    void* const hooks[2] = {reinterpret_cast<void*>(&InstHook), reinterpret_cast<void*>(&DfsHook)};
    for (int i = 0; i < 2; ++i) {
        const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
        memcpy(t + 128 + 16 * i, jmp, sizeof jmp);
        memcpy(t + 128 + 16 * i + 6, &hooks[i], 8);
    }
    DWORD old;
    if (!VirtualProtect(t, 192, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(t);
        return Fail("thunk protection");
    }
    FlushInstructionCache(GetCurrentProcess(), t, 192);
    g_dfs = reinterpret_cast<DfsFn>(s.dfsFn);
    g_instFn = reinterpret_cast<Fn4>(s.instFn);
    // Sites: the count, the template call, the search, then the walk (it reads the count; all are inert until a build
    // with the key on opens the window).
    struct Site {
        uint8_t* at;
        uint8_t bytes[7];
        size_t len;
    } sites[4]{};
    auto call = [&](Site& x, uint8_t* at, uint8_t* to, size_t len) {
        x.at = at;
        x.len = len;
        const int64_t rel = to - (at + 5);
        if (rel != static_cast<int32_t>(rel)) return false;
        x.bytes[0] = 0xE8;
        const int32_t r = static_cast<int32_t>(rel);
        memcpy(x.bytes + 1, &r, 4);
        if (len == 7) x.bytes[5] = 0x66, x.bytes[6] = 0x90;  // nop
        return true;
    };
    if (!call(sites[0], s.count, t, 5) || !call(sites[1], s.inst, t + 128, 5) || !call(sites[2], s.dfs, t + 144, 5) ||
        !call(sites[3], s.walk, t + 64, 7)) {
        FreeOwnCode(t);
        g_dfs = nullptr;
        g_instFn = nullptr;
        return Fail("thunk out of reach");
    }
    uint8_t saved[4][7];
    for (int i = 0; i < 4; ++i) {
        memcpy(saved[i], sites[i].at, sites[i].len);
        if (!WriteCode(sites[i].at, std::span<const uint8_t>(sites[i].bytes, sites[i].len))) {
            for (int j = 0; j < i; ++j) WriteCode(sites[j].at, std::span<const uint8_t>(saved[j], sites[j].len));
            FreeOwnCode(t);  // start-up: nothing runs it, every site holds the game's bytes again
            g_dfs = nullptr;
            g_instFn = nullptr;
            return Fail("could not write a call site");
        }
    }
    g_thunks = t;
    g_installed = true;
    Log("[tilefast] installed: container item list build exe+0x%llX: re-use walk exe+0x%llX skipped when the list starts empty "
        "(count at exe+0x%llX), scroll-bar name search exe+0x%llX remembered inside the item template exe+0x%llX",
        static_cast<unsigned long long>(s.listBuild - game.base), static_cast<unsigned long long>(s.walk - game.base),
        static_cast<unsigned long long>(s.count - game.base), static_cast<unsigned long long>(s.dfs - game.base),
        static_cast<unsigned long long>(s.inst - game.base));
    return true;
}

void SetItemTileFast(int mode)
{
    if (!g_installed) return;
    if (mode > 1) mode = 1;
    if (mode < 0 || mode > 2) mode = 1;
    if (g_mode.exchange(mode) != mode) Log("[tilefast] ItemTileFast %d", mode);
}

void LogItemTileFastStats()
{
    if (!g_installed) return;
    const uint64_t builds = g_builds.load();
    if (builds == g_logged) return;
    g_logged = builds;
    Log("[tilefast] stats: %llu list builds (%llu started empty), %llu re-use walks skipped; empty-start builds: %llu walks, "
        "%llu new item tiles, %llu builds different; %llu name look-ups in item templates, %llu answered from memory "
        "(%llu kept; dropped: %llu renamed item, %llu item being made; %llu tripwire), verify %llu compared, %llu different",
        static_cast<unsigned long long>(builds), static_cast<unsigned long long>(g_fresh.load()),
        static_cast<unsigned long long>(g_skipped.load()), static_cast<unsigned long long>(g_walks.load()),
        static_cast<unsigned long long>(g_creates2.load()), static_cast<unsigned long long>(g_walkDiff.load()),
        static_cast<unsigned long long>(g_lookups.load()), static_cast<unsigned long long>(g_hits.load()),
        static_cast<unsigned long long>(g_kept.load()), static_cast<unsigned long long>(g_dropRenamed.load()),
        static_cast<unsigned long long>(g_dropNewest.load()), static_cast<unsigned long long>(g_tripped.load()),
        static_cast<unsigned long long>(g_verified.load()), static_cast<unsigned long long>(g_mismatch.load()));
}

// ---- self-test: a fake tile tree with the game's layout, the game's search re-written as the fake, and the thunks run ----
namespace {
struct FakeTile {
    uint8_t raw[0x80];
};
struct FakeNode {
    FakeNode* next;
    FakeNode* prev;
    FakeTile* tile;
};
static_assert(offsetof(FakeNode, tile) == kNodeTile);
FakeTile g_tiles[1200];
FakeNode g_nodes[1200];
char g_names[1200][48];
int g_nTiles = 0;
uint64_t g_fakeDfsCalls = 0;
uint8_t* Raw(FakeTile* t) { return t->raw; }
void SetPtr(FakeTile* t, size_t off, void* v) { memcpy(t->raw + off, &v, 8); }
void Name(FakeTile* t, const char* n)
{
    char* const dst = g_names[t - g_tiles];
    strncpy_s(dst, 48, n, _TRUNCATE);
    SetPtr(t, kName, dst);
}
FakeTile* NewTile(FakeTile* parent, const char* name)  // prepended to the parent's children, as the game does
{
    FakeTile* const t = &g_tiles[g_nTiles];
    FakeNode* const node = &g_nodes[g_nTiles++];
    memset(t, 0, sizeof *t);
    Name(t, name);
    SetPtr(t, kParent, parent);
    if (parent) {
        node->tile = t;
        node->prev = nullptr;
        node->next = reinterpret_cast<FakeNode*>(At(Raw(parent), kChildren));
        SetPtr(parent, kChildren, node);
        ++*reinterpret_cast<uint32_t*>(Raw(parent) + kChildCount);
    }
    return t;
}
// the game's search (exe+0x66F5550) re-written: pre-order, first _stricmp == 0
uint8_t* FakeDfs(uint8_t* root, const char* q)
{
    ++g_fakeDfsCalls;
    if (!root) return nullptr;
    const char* const n = reinterpret_cast<const char*>(At(root, kName));
    if (n && _stricmp(n, q) == 0) return root;
    for (FakeNode* c = reinterpret_cast<FakeNode*>(At(root, kChildren)); c; c = c->next)
        if (uint8_t* const r = FakeDfs(Raw(c->tile), q)) return r;
    return nullptr;
}
FakeTile* g_menuTile = nullptr;
int g_lookupDiff = 0, g_lookupCount = 0;
// look-up as the template's operators do it: from the tile's menu tile through the hooked search; compared with the fake
void LookUp(FakeTile* from, const char* q)
{
    uint8_t* const root = RootOf(Raw(from));
    uint8_t* const got = DfsHook(root, q);
    ++g_lookupCount;
    if (got != FakeDfs(root, q)) ++g_lookupDiff;
}
// the item template (exe+0x66F9590 from exe+0x675A2F0): root under the list, its tiles, their 8 named look-ups
// variants (a mod's template, review tilefastrev S2-1 / S3-3): 1 = a second top-level tile per row under the list, named like
// the scroll bar; 2 = a tile named like the scroll bar inside the item
int g_fakeVariant = 0;
uint64_t FakeInst(uint64_t, uint64_t list, uint64_t, uint64_t)
{
    if (g_fakeVariant == 1) NewTile(reinterpret_cast<FakeTile*>(list), "cont_scroll_bar");
    FakeTile* const item = NewTile(reinterpret_cast<FakeTile*>(list), "cont_item");
    if (g_fakeVariant == 2) NewTile(item, "CONT_SCROLL_BAR");
    LookUp(item, "cont_scroll_bar");
    FakeTile* const icon = NewTile(item, "cont_item_icon");
    LookUp(icon, "cont_scroll_bar");
    LookUp(icon, "cont_item_icon");
    for (const char* n : {"cont_equiped_marker", "cont_item_name", "cont_item_value", "cont_item_weight"}) NewTile(item, n);
    FakeTile* const status = NewTile(item, "cont_item_status");
    LookUp(status, "cont_item_icon");
    LookUp(status, "cont_scroll_bar");
    LookUp(status, "cont_scroll_bar");
    LookUp(status, "cont_item_icon");
    return reinterpret_cast<uint64_t>(item);
}
// one item as exe+0x675A2F0 does it: template, then the root renamed to the item's name (spaces -> '_')
void MakeItem(FakeTile* list, const char* itemName)
{
    const uint64_t t = InstHook(reinterpret_cast<uint64_t>(Raw(&g_tiles[0])), reinterpret_cast<uint64_t>(Raw(list)), 0, 0);
    if (!itemName) {  // an item without a name: the game stores a null name pointer (exe+0x675A4B6)
        SetPtr(reinterpret_cast<FakeTile*>(t), kName, nullptr);
    } else {
        char n[48];
        strncpy_s(n, itemName, _TRUNCATE);
        for (char* p = n; *p; ++p)
            if (*p == ' ') *p = '_';
        Name(reinterpret_cast<FakeTile*>(t), n);
    }
    LookUp(reinterpret_cast<FakeTile*>(t), "cont_scroll_bar");  // a look-up outside the template: the game's search
}
// the container menu: interface root > menu tile > [cont_window > cont_list_contents, cont_scroll_bar, a second
// cont_scroll_bar deeper (duplicate)], DFS order: cont_window first (as in the game: list before the scroll bar)
FakeTile* MakeMenu()
{
    g_nTiles = 0;
    FakeTile* const ifc = NewTile(nullptr, "interface");
    g_menuTile = NewTile(ifc, "ContainerMenu");
    FakeTile* const deep = NewTile(g_menuTile, "cont_background");
    NewTile(deep, "cont_scroll_bar");  // duplicate, later in the order
    NewTile(g_menuTile, "cont_scroll_bar");
    FakeTile* const window = NewTile(g_menuTile, "cont_window");
    return NewTile(window, "cont_list_contents");
}
void ResetForTest()
{
    g_builds = g_fresh = g_skipped = g_walks = g_creates2 = g_walkDiff = 0;
    g_lookups = g_hits = g_kept = g_dropRenamed = g_dropNewest = g_tripped = g_verified = g_mismatch = 0;
    g_lookupDiff = g_lookupCount = 0;
    g_fakeDfsCalls = 0;
    ClearCtl();
    g_buildMode = 0;
}
}  // namespace

int ItemTileFastTestLogic()
{
    if (g_installed) return 0x80000000;  // never on a live install
    int fail = 0;
    ResetForTest();
    g_testing = true;
    g_dfs = &FakeDfs;
    g_instFn = &FakeInst;
    const DWORD tid = GetCurrentThreadId();
    const char* const items[] = {"Iron Sword", "Bread", "cont scroll bar", "Apple", "CONT SCROLL BAR", "Arrow", "cont_item_icon",
                                 "Torch", "Lockpick", "Potion of Healing"};
    // modes 1 and 2: every look-up gives the game's answer, the player-named items included
    for (int mode = 1; mode <= 2; ++mode) {
        FakeTile* const list = MakeMenu();
        g_mode = mode;
        ItemTileFastBuildBegins(tid);
        for (int k = 0; k < 6; ++k)
            for (const char* it : items) MakeItem(list, it);
        if (g_lookupDiff != 0) fail |= mode == 1 ? 1 : 2;
        if (g_hits.load() == 0 || g_kept.load() == 0) fail |= 4;                      // it did remember
        if (g_dropRenamed.load() == 0) fail |= 8;                                     // the named items were seen
        if (g_tripped.load() != 0) fail |= 16;
        if (mode == 2 && (g_verified.load() != g_hits.load() || g_mismatch.load() != 0)) fail |= 32;
        ItemTileFastBuildEnds();
        if (g_creates2.load() != 60 || g_fresh.load() != 1) fail |= 64;
        ResetForTest();
    }
    // the remembered answer is used only for the menu tile's own searches; a scroll bar first in the order also works
    {
        FakeTile* const list = MakeMenu();
        NewTile(g_menuTile, "cont_scroll_bar");  // now before cont_window in the order
        g_mode = 1;
        ItemTileFastBuildBegins(tid);
        for (const char* it : items) MakeItem(list, it);
        if (g_lookupDiff != 0 || g_hits.load() == 0) fail |= 128;
        ItemTileFastBuildEnds();
        ResetForTest();
    }
    // a build whose list did not start empty, mode 0, outside a window, another thread: the game's search every time
    {
        FakeTile* const list = MakeMenu();
        g_mode = 1;
        ItemTileFastBuildBegins(tid);
        g_ctl.children = 3;
        for (const char* it : items) MakeItem(list, it);
        if (g_lookupDiff != 0 || g_lookups.load() != 0 || g_hits.load() != 0) fail |= 256;
        ItemTileFastBuildEnds();
        ResetForTest();
        g_mode = 0;
        ItemTileFastBuildBegins(tid);
        if (g_ctl.owner != 0 || g_ctl.armed != 0) fail |= 512;
        for (const char* it : items) MakeItem(list, it);
        ItemTileFastBuildEnds();
        g_mode = 1;
        ItemTileFastBuildBegins(tid);
        g_ctl.owner = g_ctl.owner ^ 1u;
        for (const char* it : items) MakeItem(list, it);
        g_ctl.owner = g_ctl.owner ^ 1u;
        ItemTileFastBuildEnds();
        for (const char* it : items) MakeItem(list, it);
        if (g_lookupDiff != 0 || g_lookups.load() != 0 || g_builds.load() != 1) fail |= 1024;
        ResetForTest();
    }
    // tripwire: something else puts a child at the head of the list between two templates -> stop remembering
    {
        FakeTile* const list = MakeMenu();
        g_mode = 1;
        ItemTileFastBuildBegins(tid);
        MakeItem(list, "Bread");
        MakeItem(list, "Apple");
        NewTile(list, "cont_scroll_bar");
        MakeItem(list, "Torch");
        if (g_lookupDiff != 0 || g_tripped.load() != 1 || !g_broken) fail |= 2048;
        ItemTileFastBuildEnds();
        ResetForTest();
    }
    // S2-1: a template with two top-level tiles per row (one named like the scroll bar) -> tripped at its first look-up, the
    // game's answers throughout (without the count check the remembered scroll bar would be returned: stock finds the row's)
    for (int mode = 1; mode <= 2; ++mode) {
        FakeTile* const list = MakeMenu();
        g_mode = mode;
        ItemTileFastBuildBegins(tid);
        MakeItem(list, "Bread");
        MakeItem(list, "Apple");
        const uint64_t hitsBefore = g_hits.load();
        g_fakeVariant = 1;
        MakeItem(list, "Torch");
        MakeItem(list, "Arrow");
        g_fakeVariant = 0;
        if (hitsBefore == 0 || g_lookupDiff != 0 || g_tripped.load() != 1 || !g_broken || g_hits.load() != hitsBefore) fail |= 4096;
        ItemTileFastBuildEnds();
        ResetForTest();
    }
    // S3-3: a tile named like a remembered query inside the item being made -> dropped, the game's search; an item without a name
    for (int mode = 1; mode <= 2; ++mode) {
        FakeTile* const list = MakeMenu();
        g_mode = mode;
        ItemTileFastBuildBegins(tid);
        MakeItem(list, "Bread");
        MakeItem(list, nullptr);
        MakeItem(list, "Apple");
        g_fakeVariant = 2;
        MakeItem(list, "Torch");
        g_fakeVariant = 0;
        MakeItem(list, nullptr);
        MakeItem(list, "Arrow");
        if (g_lookupDiff != 0 || g_dropNewest.load() == 0 || g_tripped.load() != 0 || g_hits.load() == 0 || g_mismatch.load() != 0)
            fail |= 8192;
        ItemTileFastBuildEnds();
        ResetForTest();
    }
    g_testing = false;
    g_dfs = nullptr;
    g_instFn = nullptr;
    g_mode = 0;
    g_nTiles = 0;
    return fail;
}

// The thunks' bytes run on real memory: the count thunk in front of a fake has-trait, the walk thunk through a small caller
// (push r12; mov rax,rcx; call walk; setz byte [rdx]; mov rax,r12; pop r12; ret).
namespace {
uint64_t FakeHasTrait(uint64_t tile, uint64_t id, uint64_t, uint64_t) { return tile + id; }
}  // namespace

int ItemTileFastTestThunks()
{
    if (g_installed) return 0x80000000;
    int fail = 0;
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!mem) return 0x40000000;
    const size_t nc = BuildCountThunk(mem, &g_ctl, reinterpret_cast<const void*>(&FakeHasTrait));
    const size_t nw = BuildWalkThunk(mem + 64, &g_ctl);
    if (nc != 41 || nw != 56) fail |= 1;
    uint8_t* const caller = mem + 128;
    const uint8_t c1[] = {0x41, 0x54, 0x48, 0x89, 0xC8, 0xE8};
    memcpy(caller, c1, sizeof c1);
    const int32_t rel = static_cast<int32_t>((mem + 64) - (caller + sizeof c1 + 4));
    memcpy(caller + sizeof c1, &rel, 4);
    const uint8_t c2[] = {0x0F, 0x94, 0x02, 0x4C, 0x89, 0xE0, 0x41, 0x5C, 0xC3};
    memcpy(caller + sizeof c1 + 4, c2, sizeof c2);
    DWORD old;
    VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    using Count = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
    using Walk = uint64_t (*)(const uint8_t* list, uint8_t* zf);
    const auto count = reinterpret_cast<Count>(mem);
    const auto walk = reinterpret_cast<Walk>(caller);
    const uint32_t tid = GetCurrentThreadId();
    alignas(16) uint8_t list[0x80] = {};
    uint8_t* const tail = reinterpret_cast<uint8_t*>(uintptr_t{0x123450});
    memcpy(list + 0x70, &tail, 8);
    uint8_t zf = 0;
    ClearCtl();
    // no window: the target is reached with the arguments, nothing counted; the walk keeps the tail
    if (count(100, 0xFB8, 0, 0) != 100 + 0xFB8 || g_ctl.children != 0) fail |= 2;
    if (walk(list, &zf) != reinterpret_cast<uint64_t>(tail) || zf != 0 || g_ctl.walks != 0) fail |= 4;
    // window, armed, nothing counted: the walk starts empty (r12 = 0, ZF set), counted as walked and skipped
    g_ctl.owner = tid;
    g_ctl.armed = 1;
    if (walk(list, &zf) != 0 || zf != 1 || g_ctl.walks != 1 || g_ctl.skipped != 1) fail |= 8;
    // a child counted: the game's walk
    if (count(7, 0xFB8, 0, 0) != 7 + 0xFB8 || g_ctl.children != 1) fail |= 16;
    if (walk(list, &zf) != reinterpret_cast<uint64_t>(tail) || zf != 0 || g_ctl.walks != 2 || g_ctl.skipped != 1) fail |= 32;
    // verify (not armed), empty start: the game's walk, counted
    g_ctl.children = 0;
    g_ctl.armed = 0;
    if (walk(list, &zf) != reinterpret_cast<uint64_t>(tail) || zf != 0 || g_ctl.walks != 3 || g_ctl.skipped != 1) fail |= 64;
    // an empty list stays empty (ZF from the game's own test)
    uint8_t* const none = nullptr;
    memcpy(list + 0x70, &none, 8);
    if (walk(list, &zf) != 0 || zf != 1) fail |= 128;
    // another thread's window: nothing counted, nothing skipped
    memcpy(list + 0x70, &tail, 8);
    g_ctl.owner = tid ^ 1;
    g_ctl.armed = 1;
    const uint64_t w = g_ctl.walks;
    if (walk(list, &zf) != reinterpret_cast<uint64_t>(tail) || g_ctl.walks != w || count(1, 2, 0, 0) != 3 || g_ctl.children != 0) fail |= 256;
    ClearCtl();
    VirtualFree(mem, 0, MEM_RELEASE);
    return fail;
}

}  // namespace opf
