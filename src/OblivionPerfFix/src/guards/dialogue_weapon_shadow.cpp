// DialogueWeaponShadowFix: after a conversation in first person the player's sheathed weapons (bow, quiver, arrows,
// sword) no longer cast shadows on the ground. A bug of the game itself (also without this mod; issue #92).
// Found and fixed by luisAzcuaga (pull request #93, issue #92); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// In first person the game shows a second body (arms, armour and the weapons attached to it) that casts no shadow: the
// player has no shadow there, "not even the feet". The weapon actors' shadows are switched by two functions of their
// own, DeactivateWeaponShadows and ActivateWeaponShadows: "for each mesh of this weapon: SetCastShadow(false / true)".
// Every weapon actor in the world binds them to two events of a world subsystem. A conversation's start raises the
// first event (no weapon casts a shadow during the close-up), then puts the camera in first person; its end puts the
// camera back where it was and then raises the second event, which switches every weapon's shadow ON, whatever it was
// before. For a player who was in first person the weapons hang on the first-person body, their shadows were off, and
// now they are on: a bow, a quiver and six arrows float as shadows next to the player until the camera goes to third
// person and back (the camera switch sets them right again; opening the inventory, jumping or equipping something else
// does not).
// Measured by luisAzcuaga on build 19115871, hidden window, first person, a bow and a quiver sheathed, one conversation: 0 of the 8
// weapon meshes cast a shadow before and during it, 8 of 8 after it, with the mod and without it; 0 of 8 again after
// third person and back. My own test called the game's start and end of the shadow switching directly (no real
// conversation): the same 8 meshes were switched on without the fix and none with it.
//
// The fix: the two functions' calls to SetCastShadow go to two hooks.
//   start (the deactivate call): the mesh is remembered if its shadow is on now; then the game's call, unchanged
//   end (the activate call): a remembered mesh gets the game's call (shadow on, as before). A mesh that is not
//     remembered and whose shadow is off is left off: it was off before the conversation began.
// So the end of a conversation puts back what its start took away, and nothing more. In third person, and for every
// other character's weapons, the shadows were on before, are remembered and come back as in the stock game.
// The memory is one table of mesh addresses (compared only, never read through) with each mesh's identity (its name,
// index and owner, read while the game passes the mesh in), emptied at the first "start" after an "end". A conversation
// cut off by a load has no end: its entries stay, and a new mesh at one of those addresses is told apart by its identity.
// A second "start" before the end (shadow off by now) must keep the entry, so the flag alone cannot tell the two apart; if that table (the mesh memory above) ever fills up, the rest of that conversation's meshes get the game's own behaviour. With the key at 0
// the hooks still remember (so a live switch-on in the middle of a conversation cannot lose a shadow) and every call is
// the game's.
//
// Found by name: the reflected function names in .rdata, their entries in the class's native function table
// {name, thunk}, the thunk's jump to the function, and in each function the one call to the same SetCastShadow, whose
// own code gives the flag's byte and bit.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

constexpr char kActivateName[] = "ActivateWeaponShadows";
constexpr char kDeactivateName[] = "DeactivateWeaponShadows";
// The script thunk of a native function without parameters: step over the end-of-parameters byte, jump to the function.
//   mov rax,[rdx+20h]; xor r8d,r8d; test rax,rax; setnz r8b; add r8,rax; mov [rdx+20h],r8; jmp function
constexpr char kThunk[] = "48 8B 42 20 45 33 C0 48 85 C0 41 0F 95 C0 4C 03 C0 4C 89 42 20 E9";
constexpr size_t kThunkJmp = 21;
// Both functions (108 bytes each in build 19115871), the same but for the value:
//   sub rsp,38h; add rcx,310h; lea rdx,[rsp+20h]; mov rax,[rcx]; call [rax+0B8h]   ; the weapon's meshes -> array
//   mov eax,[rsp+28h]; test eax,eax; jle done; mov [rsp+30h],rbx; xor ebx,ebx; test eax,eax; jle end; nop
//   loop: mov rax,[rsp+20h]; movsxd rcx,ebx; lea rcx,[rax+rcx*8]; call Get        ; weak pointer -> mesh
//         mov dl,1 | xor edx,edx; mov rcx,rax; call SetCastShadow; inc ebx; cmp ebx,[rsp+28h]; jl loop
constexpr char kHead[] =
    "48 83 EC 38 48 81 C1 ?? ?? 00 00 48 8D 54 24 20 48 8B 01 FF 90 ?? ?? 00 00 8B 44 24 28 85 C0 7E 37 48 89 5C 24 30 "
    "33 DB 85 C0 7E 27 0F 1F 40 00 48 8B 44 24 20 48 63 CB 48 8D 0C C8 E8 ?? ?? ?? ??";
constexpr char kActivateTail[] = "B2 01 48 8B C8 E8 ?? ?? ?? ?? FF C3 3B 5C 24 28 7C DD";
constexpr char kDeactivateTail[] = "33 D2 48 8B C8 E8 ?? ?? ?? ?? FF C3 3B 5C 24 28 7C DD";
constexpr size_t kHeadMeshes = 7;    // add rcx,disp32: the interface the meshes come from
constexpr size_t kHeadSlot = 21;     // call [rax+disp32]
constexpr size_t kHeadGet = 60;      // call Get
constexpr size_t kTailAt = 65;       // the tail follows the head
constexpr size_t kTailCall = 5;      // call SetCastShadow, in the tail
// UPrimitiveComponent::SetCastShadow: "if the bit differs: store it, mark the render state dirty".
//   movzx r8d,byte [rcx+disp32]; movzx eax,r8b; shr al,N; and al,1; cmp dl,al; je ret; and r8b,~(1<<N); shl dl,N;
//   or r8b,dl; mov [rcx+disp32],r8b; jmp MarkRenderStateDirty; ret
constexpr char kSetter[] =
    "44 0F B6 81 ?? ?? 00 00 41 0F B6 C0 C0 E8 ?? 24 01 3A D0 74 16 41 80 E0 ?? C0 E2 ?? 44 0A C2 44 88 81 ?? ?? 00 00 "
    "E9 ?? ?? ?? ?? C3";
constexpr size_t kSetLoad = 4, kSetShr = 14, kSetMask = 24, kSetShl = 27, kSetStore = 34;

using SetFn = void (*)(uint8_t* mesh, uint8_t on);

// The meshes whose shadow a conversation's start switched off. Open addressing; bit 0 of an entry = put back already.
constexpr size_t kSlots = 4096;      // a power of two
constexpr size_t kMaxUsed = 3072;
uintptr_t g_table[kSlots];
uint64_t g_ident[kSlots];            // of the mesh remembered in that slot
size_t g_used = 0;
bool g_full = false;                 // more meshes than the table takes: the game's behaviour until it is emptied
bool g_sawEnd = false;               // an "end" since the last "start": the next "start" begins a new table
SRWLOCK g_lock = SRWLOCK_INIT;

SetFn g_set = nullptr;
uint32_t g_flagByte = 0;
uint8_t g_flagBit = 0;
uint8_t* g_activateCall = nullptr;
uint8_t* g_deactivateCall = nullptr;
uint8_t* g_stub = nullptr;
std::atomic<bool> g_enabled{false};
std::atomic<uint64_t> g_starts{0}, g_remembered{0}, g_restored{0}, g_leftOff{0}, g_fullCalls{0};
uint64_t g_leftOffLogged = 0;

uintptr_t* Slot(uintptr_t mesh)
{
    size_t i = static_cast<size_t>((mesh >> 4) * 0x9E3779B97F4A7C15ull >> 52) & (kSlots - 1);
    while (g_table[i] && (g_table[i] & ~uintptr_t{1}) != mesh) i = (i + 1) & (kSlots - 1);
    return &g_table[i];
}

// Which object lives at this address: UObject's InternalIndex (+0x0C), name (+0x18) and outer (+0x20), Unreal 5.3.
uint64_t Identity(const uint8_t* mesh)
{
    uint32_t index;
    uint64_t name, outer;
    memcpy(&index, mesh + 0x0C, sizeof index);
    memcpy(&name, mesh + 0x18, sizeof name);
    memcpy(&outer, mesh + 0x20, sizeof outer);
    return ((index * 0x9E3779B97F4A7C15ull) ^ name) * 0xD6E8FEB86659FD93ull ^ outer;
}

bool ShadowOn(const uint8_t* mesh) { return (mesh[g_flagByte] >> g_flagBit) & 1; }

// A conversation's start: the weapon's call SetCastShadow(mesh, false).
void DeactivateHook(uint8_t* mesh, uint8_t on)
{
    if (mesh) {
        const uintptr_t key = reinterpret_cast<uintptr_t>(mesh);
        const bool wasOn = ShadowOn(mesh);
        const uint64_t ident = Identity(mesh);
        AcquireSRWLockExclusive(&g_lock);
        if (g_sawEnd) {
            memset(g_table, 0, sizeof g_table);
            g_used = 0;
            g_full = false;
            g_sawEnd = false;
            g_starts.fetch_add(1, std::memory_order_relaxed);
        }
        if (wasOn) {
            uintptr_t* const slot = Slot(key);
            if (*slot) {  // remembered again
                *slot = key;
                g_ident[slot - g_table] = ident;
            } else if (g_used < kMaxUsed) {
                *slot = key;
                g_ident[slot - g_table] = ident;
                ++g_used;
                g_remembered.fetch_add(1, std::memory_order_relaxed);
            } else g_full = true;
        } else {  // off already: a second start of this conversation (kept), or an entry of a mesh that is gone (dropped)
            uintptr_t* const slot = Slot(key);
            if (*slot == key && g_ident[slot - g_table] != ident) *slot = key | 1;
        }
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_set(mesh, on);
}

// A conversation's end: the weapon's call SetCastShadow(mesh, true).
void ActivateHook(uint8_t* mesh, uint8_t on)
{
    if (mesh) {
        const uintptr_t key = reinterpret_cast<uintptr_t>(mesh);
        const uint64_t ident = Identity(mesh);
        AcquireSRWLockExclusive(&g_lock);
        g_sawEnd = true;
        uintptr_t* const slot = Slot(key);
        const bool remembered = *slot == key && g_ident[slot - g_table] == ident;
        if (remembered) *slot = key | 1;
        const bool full = g_full;
        ReleaseSRWLockExclusive(&g_lock);
        if (remembered) g_restored.fetch_add(1, std::memory_order_relaxed);
        else if (full) g_fullCalls.fetch_add(1, std::memory_order_relaxed);
        else if (g_enabled.load(std::memory_order_relaxed) && !ShadowOn(mesh)) {
            g_leftOff.fetch_add(1, std::memory_order_relaxed);
            return;  // off before the conversation: left off
        }
    }
    g_set(mesh, on);
}

bool Fail(const char* why)
{
    Log("[wshadow] %s: DialogueWeaponShadowFix not installed", why);
    return false;
}

// The native function behind a reflected name: the name once in .rdata, a pointer to it followed by the thunk, the
// thunk's jump. Stored pointers are absolute: in an image mapped away from its header's base they are off by the difference.
uint8_t* NativeByName(const GameModule& game, const char* text, size_t len, const char** why)
{
    uint8_t* name = nullptr;
    for (uint8_t* p = game.rdata.begin; p + len <= game.rdata.end; ++p) {
        p = static_cast<uint8_t*>(memchr(p, text[0], static_cast<size_t>(game.rdata.end - len - p) + 1));
        if (!p) break;
        if (memcmp(p, text, len) != 0 || (p > game.rdata.begin && p[-1] != 0)) continue;
        if (name) { *why = "a function name is in .rdata more than once"; return nullptr; }
        name = p;
    }
    if (!name) { *why = "a function name was not found in .rdata"; return nullptr; }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game.base + reinterpret_cast<const IMAGE_DOS_HEADER*>(game.base)->e_lfanew);
    const uintptr_t delta = reinterpret_cast<uintptr_t>(game.base) - static_cast<uintptr_t>(nt->OptionalHeader.ImageBase);
    const Pattern thunkPattern = ParsePattern(kThunk);
    uint8_t* fn = nullptr;
    for (uint8_t* p = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(game.rdata.begin) + 7) & ~uintptr_t{7});
         p + 16 <= game.rdata.end; p += 8) {
        uintptr_t v;
        memcpy(&v, p, sizeof(v));
        if (v + delta != reinterpret_cast<uintptr_t>(name)) continue;
        memcpy(&v, p + 8, sizeof(v));
        uint8_t* const thunk = reinterpret_cast<uint8_t*>(v + delta);
        if (!game.text.Contains(thunk) || !game.text.Contains(thunk + kThunkJmp + 5) || !MatchesAt(thunk, thunkPattern)) continue;
        uint8_t* const target = RipTarget(thunk + kThunkJmp, 1, 5);
        if (fn && fn != target) { *why = "a function name leads to two functions"; return nullptr; }
        fn = target;
    }
    if (!fn) { *why = "no thunk follows a pointer to a function name"; return nullptr; }
    return fn;
}

}  // namespace

bool DialogueWeaponShadowDiscover(const GameModule& game, DialogueWeaponShadowSites* out, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    uint8_t* const act = NativeByName(game, kActivateName, sizeof kActivateName, why);
    if (!act) return false;
    uint8_t* const deact = NativeByName(game, kDeactivateName, sizeof kDeactivateName, why);
    if (!deact) return false;
    const Pattern head = ParsePattern(kHead);
    const size_t size = kTailAt + ParsePattern(kActivateTail).size();
    if (act == deact || !game.text.Contains(act) || !game.text.Contains(act + size) || !game.text.Contains(deact) ||
        !game.text.Contains(deact + size) || head.size() != kTailAt || !MatchesAt(act, head) || !MatchesAt(deact, head) ||
        !MatchesAt(act + kTailAt, ParsePattern(kActivateTail)) || !MatchesAt(deact + kTailAt, ParsePattern(kDeactivateTail))) {
        *why = "the two functions are not shaped as known";
        return false;
    }
    if (memcmp(act + kHeadMeshes, deact + kHeadMeshes, 4) != 0 || memcmp(act + kHeadSlot, deact + kHeadSlot, 4) != 0 ||
        RipTarget(act + kHeadGet, 1, 5) != RipTarget(deact + kHeadGet, 1, 5)) {
        *why = "the two functions walk different meshes";
        return false;
    }
    uint8_t* const actCall = act + kTailAt + kTailCall;
    uint8_t* const deactCall = deact + kTailAt + kTailCall;
    uint8_t* const setter = RipTarget(actCall, 1, 5);
    if (setter != RipTarget(deactCall, 1, 5)) { *why = "the two functions call different setters"; return false; }
    const Pattern setPattern = ParsePattern(kSetter);
    if (!game.text.Contains(setter) || !game.text.Contains(setter + setPattern.size()) || !MatchesAt(setter, setPattern)) {
        *why = "the shadow setter is not shaped as known";
        return false;
    }
    uint32_t load, store;
    memcpy(&load, setter + kSetLoad, 4);
    memcpy(&store, setter + kSetStore, 4);
    const uint8_t bit = setter[kSetShr];
    if (load != store || bit > 7 || setter[kSetShl] != bit || setter[kSetMask] != static_cast<uint8_t>(~(1u << bit))) {
        *why = "the shadow setter's flag is not read as known";
        return false;
    }
    out->activate = act;
    out->deactivate = deact;
    out->activateCall = actCall;
    out->deactivateCall = deactCall;
    out->setter = setter;
    out->flagByte = load;
    out->flagBit = bit;
    return true;
}

bool ApplyDialogueWeaponShadowFix()
{
    if (g_stub) {
        Log("[wshadow] already installed");
        return true;
    }
    const GameModule& game = Game();
    DialogueWeaponShadowSites s{};
    const char* why = "";
    if (!DialogueWeaponShadowDiscover(game, &s, &why)) return Fail(why);
    // Each stub: jmp [rip+0]; dq hook
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return Fail("no memory near the game's code");
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const hooks[2] = {reinterpret_cast<void*>(&DeactivateHook), reinterpret_cast<void*>(&ActivateHook)};
    for (int i = 0; i < 2; ++i) {
        memcpy(stub + 16 * i, jmp, sizeof jmp);
        memcpy(stub + 16 * i + sizeof jmp, &hooks[i], sizeof(void*));
    }
    DWORD old;
    if (!VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    const int64_t relDeact = stub - (s.deactivateCall + 5), relAct = stub + 16 - (s.activateCall + 5);
    if (relDeact != static_cast<int32_t>(relDeact) || relAct != static_cast<int32_t>(relAct)) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    g_set = reinterpret_cast<SetFn>(s.setter);
    g_flagByte = s.flagByte;
    g_flagBit = s.flagBit;
    uint8_t deactPatch[5]{0xE8}, actPatch[5]{0xE8}, deactBack[5];
    const int32_t d32 = static_cast<int32_t>(relDeact), a32 = static_cast<int32_t>(relAct);
    memcpy(deactPatch + 1, &d32, 4);
    memcpy(actPatch + 1, &a32, 4);
    memcpy(deactBack, s.deactivateCall, sizeof deactBack);
    // The start's call first: a hooked start with the game's own end is the stock game.
    if (!WriteCode(s.deactivateCall, deactPatch)) {
        FreeOwnCode(stub);
        return Fail("could not write the deactivate call");
    }
    if (!WriteCode(s.activateCall, actPatch)) {
        WriteCode(s.deactivateCall, deactBack);
        return Fail("could not write the activate call");
    }
    g_deactivateCall = s.deactivateCall;
    g_activateCall = s.activateCall;
    g_stub = stub;
    Log("[wshadow] weapon shadows: DeactivateWeaponShadows exe+0x%llX and ActivateWeaponShadows exe+0x%llX call SetCastShadow "
        "exe+0x%llX (flag at +0x%X bit %u) through hooks: a conversation's end switches on only the shadows its start "
        "switched off: fix installed",
        static_cast<unsigned long long>(s.deactivate - game.base), static_cast<unsigned long long>(s.activate - game.base),
        static_cast<unsigned long long>(s.setter - game.base), s.flagByte, static_cast<unsigned>(s.flagBit));
    return true;
}

void SetDialogueWeaponShadowFixEnabled(bool enabled)
{
    if (!g_stub) return;
    if (g_enabled.exchange(enabled) != enabled) Log("[wshadow] DialogueWeaponShadowFix %s", enabled ? "on" : "off");
}

void LogDialogueWeaponShadowFixStats()
{
    const uint64_t leftOff = g_leftOff.load();
    if (!g_stub || leftOff == g_leftOffLogged) return;
    Log("[wshadow] weapon shadows: %llu weapon meshes that cast no shadow before a conversation left without one at its end "
        "(the stock game switches them on), %llu switched back on, %llu with the table full (the game's behaviour)",
        static_cast<unsigned long long>(leftOff), static_cast<unsigned long long>(g_restored.load()),
        static_cast<unsigned long long>(g_fullCalls.load()));
    g_leftOffLogged = leftOff;
}

bool DialogueWeaponShadowFixInfo(DialogueWeaponShadowInfo* out)
{
    if (!g_stub) return false;
    out->activateCall = g_activateCall;
    out->deactivateCall = g_deactivateCall;
    out->stub = g_stub;
    out->setter = reinterpret_cast<void*>(g_set);
    out->deactivateHook = reinterpret_cast<void*>(&DeactivateHook);
    out->activateHook = reinterpret_cast<void*>(&ActivateHook);
    out->flagByte = g_flagByte;
    out->flagBit = g_flagBit;
    out->starts = g_starts.load();
    out->remembered = g_remembered.load();
    out->restored = g_restored.load();
    out->leftOff = g_leftOff.load();
    out->fullCalls = g_fullCalls.load();
    out->capacity = kMaxUsed;
    return true;
}

void DialogueWeaponShadowTestSetup(void* fakeSetter)
{
    static SetFn real = nullptr;
    if (fakeSetter) {
        if (!real) real = g_set;
        g_set = reinterpret_cast<SetFn>(fakeSetter);
    } else if (real) {
        g_set = real;
        real = nullptr;
    }
    AcquireSRWLockExclusive(&g_lock);
    memset(g_table, 0, sizeof g_table);
    g_used = 0;
    g_full = false;
    g_sawEnd = false;
    ReleaseSRWLockExclusive(&g_lock);
    g_starts = g_remembered = g_restored = g_leftOff = g_fullCalls = 0;
    g_leftOffLogged = 0;
}

}  // namespace opf
