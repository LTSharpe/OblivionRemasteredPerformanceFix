// InventoryEffectsBoxFix: the inventory's small "Effects" box is shown again after the inventory was closed with the
// cursor on a row. A bug of the game itself (also without this mod; issue #90).
// Found and fixed by luisAzcuaga (pull request #91, issue #90); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// With the details panel hidden, hovering a potion or an ingredient shows a small "Effects" box at the bottom right.
// The inventory's view model (VInventoryMenuViewModel) has a flag "the cursor is on the list" (bIsListViewHovered); the
// menu's Blueprint sets it through SetIsListViewHovered, and the box follows the flag's change notification. The setter
// is the usual one: "if the value differs: store it and notify". The view model outlives the menu, and closing the
// inventory with the cursor on a row leaves the flag true. The reopened menu builds its box hidden; the first hover
// sets the flag to true again, which is no change, so nothing is notified and the box stays hidden for every item until
// something sets the flag to false first (the cursor leaves the list, a tab switch, scrolling, the window loses focus).
// Measured by luisAzcuaga on build 19115871, real cursor, inventory closed on a row: box missing 30 of 30 reopenings with the mod, 12
// of 12 without it; with the flag cleared by hand while the menu was closed: shown 7 of 7.
//
// The fix: in the native setter (exe+0x49307C0 in build 19115871)
//   sub rsp,38h; cmp [rcx+131h],dl; jz <return>; ...; mov [rcx+131h],dl; ...; notify twice; return
// the CMP becomes OR (one byte, 38 -> 08): "or [rcx+131h],dl; jz" skips only when the old and the new value are both
// false. Setting true always notifies (also true over true: the reopened menu's first hover); setting false notifies
// only when the flag was true, as before (the OR leaves a true flag true, the function's own store then writes false).
// The stored value is the stock one in every case. What changes: a repeated "true" notifies its listeners again with
// the value they already have.
//
// Found by name, not by the flag's offset: the reflected function name "SetIsListViewHovered" in .rdata, its entry in
// the class's native function table {name, thunk} (the pointer to the name that is followed by the thunk), and the
// thunk's call to the setter, which must have the shape above and be the only such call.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

constexpr char kName[] = "SetIsListViewHovered";
// The setter up to its first notification; the flag's offset (disp32, twice) is read from the match, not fixed.
//   sub rsp,38h; cmp [rcx+disp32],dl; jz rel8; mov eax,[rip+..]; movsd xmm0,[rip+..]; mov [rcx+disp32],dl;
//   lea rdx,[rsp+20h]; mov [rsp+28h],eax; mov rax,[rcx+28h]; mov [rsp+30h],rbx; lea rbx,[rcx+28h]; mov rcx,rbx;
//   movsd [rsp+20h],xmm0; call [rax+38h]
constexpr char kSetter[] =
    "48 83 EC 38 38 91 ?? ?? 00 00 74 ?? 8B 05 ?? ?? ?? ?? F2 0F 10 05 ?? ?? ?? ?? 88 91 ?? ?? 00 00 48 8D 54 24 20 "
    "89 44 24 28 48 8B 41 28 48 89 5C 24 30 48 8D 59 28 48 8B CB F2 0F 11 44 24 20 FF 50 38";
constexpr size_t kOpOffset = 4;        // the CMP's opcode byte (38 stock, 08 on)
constexpr size_t kJzOffset = 10;       // jz rel8
constexpr size_t kStoreOffset = 26;    // mov [rcx+disp32],dl
constexpr uint8_t kReturn[] = {0x48, 0x83, 0xC4, 0x38, 0xC3};  // add rsp,38h; ret at the jz's target
constexpr size_t kThunkScan = 0x100;   // the script thunk is 135 bytes in build 19115871

uint8_t* g_site = nullptr;             // the CMP/OR opcode byte
std::atomic<bool> g_on{false};

}  // namespace

uint8_t* InventoryEffectsBoxLocate(const GameModule& game, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    // 1. the function's reflected name, a NUL-terminated ASCII string in .rdata, exactly once
    const size_t nameLen = sizeof(kName);  // with the NUL
    uint8_t* name = nullptr;
    for (uint8_t* p = game.rdata.begin; p + nameLen <= game.rdata.end; ++p) {
        p = static_cast<uint8_t*>(memchr(p, kName[0], static_cast<size_t>(game.rdata.end - nameLen - p) + 1));
        if (!p) break;
        if (memcmp(p, kName, nameLen) != 0 || (p > game.rdata.begin && p[-1] != 0)) continue;
        if (name) { *why = "the name is in .rdata more than once"; return nullptr; }
        name = p;
    }
    if (!name) { *why = "the name was not found in .rdata"; return nullptr; }
    // 2. the pointers to the name (the native function table's entry {const char* name, thunk}, and the function's
    // description, which is followed by a code pointer too); 3. exactly one function shaped like the setter is called
    // from the code such a pointer is followed by: the thunk's call. Stored pointers are absolute: in an image mapped away from the base its header names they are
    // off by the difference.
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game.base + reinterpret_cast<const IMAGE_DOS_HEADER*>(game.base)->e_lfanew);
    const uintptr_t delta = reinterpret_cast<uintptr_t>(game.base) - static_cast<uintptr_t>(nt->OptionalHeader.ImageBase);
    const Pattern setter = ParsePattern(kSetter);
    uint8_t* fn = nullptr;
    int refs = 0;
    for (uint8_t* p = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(game.rdata.begin) + 7) & ~uintptr_t{7});
         p + 16 <= game.rdata.end; p += 8) {
        uintptr_t v;
        memcpy(&v, p, sizeof(v));
        if (v + delta != reinterpret_cast<uintptr_t>(name)) continue;
        ++refs;
        memcpy(&v, p + 8, sizeof(v));
        uint8_t* thunk = reinterpret_cast<uint8_t*>(v + delta);
        if (!game.text.Contains(thunk) || !game.text.Contains(thunk + kThunkScan)) continue;
        for (size_t i = 0; i + 5 <= kThunkScan; ++i) {
            if (thunk[i] != 0xE8) continue;
            uint8_t* target = RipTarget(thunk + i, 1, 5);
            if (!game.text.Contains(target) || !game.text.Contains(target + setter.size()) || !MatchesAt(target, setter)) continue;
            if (fn && fn != target) { *why = "the name leads to two functions shaped like the setter"; return nullptr; }
            fn = target;
        }
    }
    if (!refs) { *why = "nothing points to the name"; return nullptr; }
    if (!fn) { *why = "no function after a pointer to the name calls one shaped like the setter"; return nullptr; }
    // 4. the compare and the store use the same flag; the jz goes to the plain return
    if (memcmp(fn + kOpOffset + 2, fn + kStoreOffset + 2, 4) != 0) { *why = "the compare and the store use different offsets"; return nullptr; }
    const uint8_t* ret = fn + kJzOffset + 2 + fn[kJzOffset + 1];
    if (fn[kJzOffset + 1] >= 0x80 || !game.text.Contains(ret + sizeof(kReturn)) || memcmp(ret, kReturn, sizeof(kReturn)) != 0) {
        *why = "the jz does not go to the function's return";
        return nullptr;
    }
    return fn + kOpOffset;
}

bool FindInventoryEffectsBoxFix()
{
    if (g_site) return true;
    const GameModule& game = Game();
    const char* why = "";
    uint8_t* site = InventoryEffectsBoxLocate(game, &why);
    if (!site) {
        Log("[fxbox] %s: InventoryEffectsBoxFix unavailable", why);
        return false;
    }
    uint32_t flag;
    memcpy(&flag, site + 2, sizeof(flag));
    g_site = site;
    Log("[fxbox] the inventory's list-hover setter found at exe+0x%X (flag at +0x%X)", static_cast<unsigned>(site - kOpOffset - game.base), flag);
    return true;
}

void SetInventoryEffectsBoxFix(bool enabled)
{
    static std::atomic<int> refused{0};  // writes refused in a row: kLiveWriteTries, not one every second for ever
    if (!g_site) return;
    if (g_on.load() == enabled) {
        refused = 0;
        return;
    }
    if (refused.load() >= kLiveWriteTries) return;
    const uint8_t v = enabled ? 0x08 : 0x38;  // or [rcx+flag],dl / cmp [rcx+flag],dl
    if (!WriteCode(g_site, std::span<const uint8_t>(&v, 1))) {
        ++refused;
        Log("[fxbox] VirtualProtect failed: InventoryEffectsBoxFix left as it was");
        return;
    }
    g_on = enabled;
    Log("[fxbox] %s", enabled ? "entering the inventory list always notifies (the Effects box shows after reopening)"
                             : "as before (a list-hover flag left true by the last close hides the Effects box)");
}

uint8_t* InventoryEffectsBoxSite() { return g_site; }

}  // namespace opf
