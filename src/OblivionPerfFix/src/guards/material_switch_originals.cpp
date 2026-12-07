// MaterialSwitchOriginalsFix (game bug #48, the body part): after two different status effects of the "material switch"
// kind overlap (Chameleon and Invisibility: a spell on top of the other, or on top of an item's constant effect), the
// character keeps the effect's glassy look for good.
//
// The cause (stock blueprint /Game/Dev/PairingActors/BPC_StatusEffect, one component per character). A material-switch
// effect replaces every material of the owner's meshes with its own dynamic instances and keeps what was there in a list
// of originals, which its end puts back. When another material-switch effect starts while the first one's instances are
// still on the meshes (the old engine ends the first look and starts the second in the same frame), the blueprint empties
// its list (ClearActorsData) and, about 0.4 s later, reads the meshes again with MeshComponent.GetMaterials to fill it:
// what it reads now are the first effect's instances. From then on those are "the originals": every later end puts them
// back, and the real ones (the dynamic ones: skin, eyes, hair) are referenced by nothing and are collected.
//
// The fix. Both calls reach the engine through their exec functions (found by registered name and shape; entry detours):
//  - MeshComponent.GetMaterials called by a BPC_StatusEffect_C: what it returns for a mesh that shows no status-effect
//    material is remembered per slot (the object, its item's serial, its name);
//  - PrimitiveComponent.SetMaterial called by a BPC_StatusEffect_C: a slot that changes to something other than its
//    remembered original now shows a status-effect instance (remembered too); a slot that changes back to its original is
//    clean again;
//  - a later GetMaterials by a BPC_StatusEffect_C that returns that status-effect instance for the slot gets the
//    remembered original in its place, if that object still exists. The blueprint's list then holds the real materials
//    again (and keeps them alive), and its own end puts them back, at the moment and in the way the stock game does for a
//    single effect.
// Nothing is written to a mesh, a material or the blueprint: only the array one GetMaterials call returns to the
// status-effect blueprint changes. Calls by anything else are passed through (a change they make to a followed slot ends
// the following of that slot). Off: both hooks pass everything through and nothing is remembered.
//
// What is left: between the blueprint's ClearActorsData and its GetMaterials (about 0.4 s) nothing references the dynamic
// originals; a garbage collection pass in that time removes them, the fix finds them gone and that slot behaves as in the
// stock game. They are not pinned on purpose (a rooted object inside a world that is being unloaded is worse).
// The first-person arms' mesh is the regular case of "gone": what is read from it before the switch is collected while
// the effect is on (the blueprint does not keep it), and the game gives that mesh its materials again at the effect's
// end, from the body's. So its two slots are left as the stock game has them, and end clean once the body does.
//
// Measured (lab-48, 2026-12-07, build 19115871, a new game's default character, 14 meshes / 24 slots on the pawn, 50 with
// its attached clothes): stock and 2.0.0 keep 24 / 24 status-effect instances after Chameleon + Invisibility 4 s later,
// after the reverse order, and after a constant-Chameleon ring + Invisibility + ring off; with the fix 0 / 24 (0 / 50)
// after each, also three times in a row and with three overlapping effects; after all of them and a forced collection
// 22 to 24 of the 24 materials read at the start are on the meshes (the two that can differ are the first-person arms',
// which a single Chameleon replaces without the fix too). A single Chameleon and the ring alone: 0 with and without.
#include "common.h"

#include <atomic>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// PrimitiveComponent.SetMaterial's exec function (build 19115871 exe+0x2D88850): an int32 and an object parameter, then
// the virtual SetMaterial(index, material).
constexpr char kSetShape[] =
    "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 20 33 FF 48 8B DA 89 7C 24 30 48 8B F1 E8 ?? ?? ?? ?? 48 8B CB "
    "48 39 7B 20 74 10 48 8B 53 18 4C 8D 44 24 30 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 30 49 8B 40 18 "
    "48 89 83 88 00 00 00 E8 ?? ?? ?? ?? 48 89 7C 24 38 E8 ?? ?? ?? ?? 48 8B CB 48 39 7B 20 74 10 48 8B 53 18 "
    "4C 8D 44 24 38 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 38 49 8B 40 18 48 89 83 88 00 00 00 "
    "E8 ?? ?? ?? ?? 48 8B 43 20 48 8B CE 4C 8B 44 24 38 48 85 C0 8B 54 24 30 40 0F 95 C7 48 03 F8 48 89 7B 20 48 8B 06 "
    "FF 90 ?? ?? ?? ??";
constexpr uint8_t kSetPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x18};  // mov [rsp+18h],rbx (whole)
// MeshComponent.GetMaterials's exec function (build 19115871 exe+0x304FDB0): P_FINISH, the virtual GetMaterials() into a
// temporary, then the temporary moved into the result array (r8).
constexpr char kGetShape[] =
    "48 89 5C 24 08 57 48 83 EC 30 4C 8B 4A 20 33 C0 4D 85 C9 49 8B F8 0F 95 C0 49 03 C1 48 89 42 20 48 8D 54 24 20 "
    "48 8B 01 FF 90 ?? ?? ?? ?? 48 8B D8 48 3B F8 74 2E 48 8B 0F 48 85 C9 74 05 E8 ?? ?? ?? ?? 48 8B 0B 48 89 0F";
constexpr uint8_t kGetPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x08};  // mov [rsp+8],rbx (whole)

// UE 5.3 layouts (the same ones StuckEffectLookFix uses)
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructProps = 0x50;
constexpr size_t kFieldNext = 0x18, kFieldName = 0x20, kPropOffset = 0x44;
constexpr size_t kFrameObject = 0x18;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill

constexpr int kSlots = 32;       // material slots followed per mesh (more: those slots as the stock game)
constexpr int kMaxMeshes = 256;  // meshes followed at once (more: not followed, counted)

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using ExecFn = void (*)(uint8_t* context, uint8_t* stack, void* result);

struct Ref {  // an object, its FUObjectItem (index, serial when seen), its class, its outer and its name
    uint8_t* p = nullptr;
    const uint8_t* cls = nullptr;
    const uint8_t* outer = nullptr;
    int32_t index = -1, serial = 0;
    NameId name;
};
struct Slot {
    Ref orig;     // what the blueprint read here while no status-effect material showed
    Ref applied;  // the status-effect material the blueprint put here since (p == nullptr: none)
};
struct Mesh {
    Ref comp;
    int applied = 0;  // slots with `applied` set
    Slot s[kSlots];
};
struct TArrayRaw {
    uint8_t** data;
    int32_t num, max;
};

struct State {
    bool found = false, searched = false, installed = false;
    MaterialSwitchOriginalsInfo info{};
    ExecFn origSet = nullptr, origGet = nullptr;
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    NameId bpcName, overrideName;
    const uint8_t* bpcClass = nullptr;
    uint32_t overrideOffset = 0;  // UMeshComponent::OverrideMaterials (reflected, on the first mesh seen)
    bool overrideTried = false;
    Mesh meshes[kMaxMeshes];
    int count = 0;
};
State g;
std::atomic<bool> g_on{false}, g_reset{false};  // g_reset: switched since the game thread last looked (forget everything)
std::atomic<uint64_t> g_reads{0}, g_sets{0}, g_given{0}, g_gone{0}, g_full{0}, g_foreign{0};
std::atomic<DWORD> g_testGt{0};

bool Fail(const char* why)
{
    Log("[matswitch] %s: MaterialSwitchOriginalsFix not installed", why);
    return false;
}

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
template <class T> bool Wr(void* p, const T& v)
{
    if (!p) return false;
    __try {
        memcpy(p, &v, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const uint8_t* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(p + off, &v) ? v : nullptr;
}

bool ItemOf(int32_t index, uint8_t** obj, int32_t* flags, int32_t* serial)
{
    if (!g.objArray || index < 0) return false;
    int32_t num = 0;
    uint8_t* const* chunks = nullptr;
    if (!Rd(g.objArray + kArrayNum, &num) || !Rd(g.objArray + kArrayChunks, &chunks) || index >= num || !chunks) return false;
    uint8_t* chunk = nullptr;
    if (!Rd(chunks + (index >> 16), &chunk) || !chunk) return false;
    const uint8_t* item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, obj) && Rd(item + kItemFlags, flags) && Rd(item + kItemSerial, serial);
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    Rd(obj + kObjName, &n);
    return n;
}
Ref MakeRef(uint8_t* p)
{
    Ref r;
    int32_t index = -1, flags = 0, serial = 0;
    uint8_t* o = nullptr;
    if (!p || !Rd(p + kObjIndex, &index) || !ItemOf(index, &o, &flags, &serial) || o != p || (flags & kItemDead)) return r;
    r.p = p;
    r.cls = Ptr(p, kObjClass);
    r.outer = Ptr(p, kObjOuter);
    r.index = index;
    r.serial = serial;
    r.name = NameOf(p);
    return r;
}
// Still the object that was seen: same item, same serial if it had one, same class, outer and name, not being destroyed
bool Alive(const Ref& r)
{
    if (!r.p) return false;
    uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    return ItemOf(r.index, &o, &flags, &serial) && o == r.p && !(flags & kItemDead) && (!r.serial || serial == r.serial) &&
           Ptr(r.p, kObjClass) == r.cls && Ptr(r.p, kObjOuter) == r.outer && NameOf(r.p) == r.name;
}
NameId Lookup(const wchar_t* text)
{
    NameId n;
    if (g.fname) g.fname(&n, text, 0);  // FNAME_Find: none until the name exists
    return n;
}
const uint8_t* ClassNamed(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 24; ++depth) {
        if (NameOf(cls) == name) return cls;
        cls = Ptr(cls, kStructSuper);
    }
    return nullptr;
}
const uint8_t* FieldNamed(const uint8_t* st, const NameId& name)
{
    for (int depth = 0; st && depth < 24; ++depth) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 1024; ++k) {
            NameId n;
            if (Rd(f + kFieldName, &n) && n == name) return f;
            f = Ptr(f, kFieldNext);
        }
        st = Ptr(st, kStructSuper);
    }
    return nullptr;
}

bool IsStatusEffect(const uint8_t* obj)
{
    if (!obj) return false;
    const uint8_t* const cls = Ptr(obj, kObjClass);
    if (!cls) return false;
    if (g.bpcClass) return cls == g.bpcClass || ClassNamed(cls, g.bpcName) == g.bpcClass;
    if (!g.bpcName.valid()) {
        g.bpcName = Lookup(L"BPC_StatusEffect_C");
        if (!g.bpcName.valid()) return false;  // the blueprint is not loaded yet: nothing of it can be calling
    }
    const uint8_t* const bpc = ClassNamed(cls, g.bpcName);
    if (!bpc) return false;
    g.bpcClass = bpc;
    Log("[matswitch] BPC_StatusEffect_C found");
    return true;
}

// The mesh's OverrideMaterials array (false: not readable; the offset is the reflected property's, found once)
bool Overrides(const uint8_t* comp, TArrayRaw* out)
{
    if (!g.overrideOffset) {
        if (g.overrideTried) return false;
        g.overrideTried = true;
        g.overrideName = Lookup(L"OverrideMaterials");
        const uint8_t* const f = g.overrideName.valid() ? FieldNamed(Ptr(comp, kObjClass), g.overrideName) : nullptr;
        int32_t off = -1;
        if (!f || !Rd(f + kPropOffset, &off) || off <= 0 || off >= 0x4000) {
            Log("[matswitch] MeshComponent.OverrideMaterials not found: MaterialSwitchOriginalsFix does nothing");
            return false;
        }
        g.overrideOffset = static_cast<uint32_t>(off);
        Log("[matswitch] MeshComponent.OverrideMaterials +0x%X", g.overrideOffset);
    }
    return Rd(comp + g.overrideOffset, out) && out->num >= 0 && out->num <= 4096 && (out->num == 0 || out->data);
}
int Snapshot(const uint8_t* comp, uint8_t** to)
{
    TArrayRaw a{};
    if (!Overrides(comp, &a)) return -1;
    const int n = a.num < kSlots ? a.num : kSlots;
    for (int i = 0; i < n; ++i)
        if (!Rd(a.data + i, &to[i])) return -1;
    return n;
}

Mesh* FindMesh(const uint8_t* comp)
{
    for (int i = 0; i < g.count; ++i)
        if (g.meshes[i].comp.p == comp) return &g.meshes[i];
    return nullptr;
}
void DropMesh(Mesh* m) { *m = g.meshes[--g.count]; }
Mesh* AddMesh(uint8_t* comp)
{
    if (g.count == kMaxMeshes) {  // make room: meshes that no longer exist, then those that show no status-effect material
        for (int i = g.count - 1; i >= 0; --i)
            if (!Alive(g.meshes[i].comp)) DropMesh(&g.meshes[i]);
        if (g.count == kMaxMeshes)
            for (int i = g.count - 1; i >= 0; --i)
                if (g.meshes[i].applied == 0) DropMesh(&g.meshes[i]);  // only what was read is lost; the next read gives it again
        if (g.count == kMaxMeshes) {
            if (g_full++ == 0) Log("[matswitch] %d meshes followed at once: further ones are not (stock), counted", kMaxMeshes);
            return nullptr;
        }
    }
    const Ref r = MakeRef(comp);
    if (!r.p) return nullptr;
    Mesh* const m = &g.meshes[g.count++];
    *m = Mesh{};
    m->comp = r;
    return m;
}
Mesh* LiveMesh(const uint8_t* comp)
{
    Mesh* m = FindMesh(comp);
    if (m && !Alive(m->comp)) {  // a new object at a dead one's address
        DropMesh(m);
        m = nullptr;
    }
    return m;
}

// The status-effect blueprint read the mesh's materials: remember clean slots, give the original for a slot that shows
// the status-effect material the blueprint put there.
void OnRead(uint8_t* comp, TArrayRaw* result)
{
    TArrayRaw a{};
    if (!Rd(result, &a) || a.num <= 0 || a.num > 4096 || !a.data) return;
    ++g_reads;
    Mesh* m = LiveMesh(comp);
    if (!m && !(m = AddMesh(comp))) return;
    const int n = a.num < kSlots ? a.num : kSlots;
    for (int i = 0; i < n; ++i) {
        uint8_t* cur = nullptr;
        if (!Rd(a.data + i, &cur)) continue;
        Slot& s = m->s[i];
        if (s.applied.p && cur == s.applied.p && Alive(s.applied)) {  // still the instance the blueprint put there
            if (Alive(s.orig)) {
                if (Wr(a.data + i, s.orig.p)) {
                    if (g_given++ < 8) Log("[matswitch] a status-effect material read back as an original: the real one given (slot %d)", i);
                }
            } else if (g_gone++ < 4) {
                Log("[matswitch] the material read for slot %d before the switch no longer exists: that slot as the stock game "
                    "(the first-person arms: the game makes their materials again itself; else collected in the gap)", i);
            }
            continue;
        }
        if (s.applied.p) {  // something else is there now (or another object at that address): not ours to follow
            s.applied = Ref{};
            --m->applied;
        }
        s.orig = MakeRef(cur);
    }
}

// A SetMaterial call changed the mesh's overrides. byStatus: the caller is the status-effect blueprint.
void OnSet(uint8_t* comp, bool byStatus, uint8_t* const* before, int nBefore, uint8_t* const* after, int nAfter)
{
    Mesh* const m = LiveMesh(comp);
    if (!m) return;
    const int appliedBefore = m->applied;
    for (int i = 0; i < nAfter; ++i) {
        uint8_t* const was = i < nBefore ? before[i] : nullptr;
        if (after[i] == was) continue;
        Slot& s = m->s[i];
        const bool back = s.orig.p && after[i] == s.orig.p;
        const Ref put = byStatus && !back && s.orig.p ? MakeRef(after[i]) : Ref{};
        if (put.p) {
            if (!s.applied.p) ++m->applied;
            s.applied = put;
            ++g_sets;
        } else {
            if (!byStatus && s.applied.p) ++g_foreign;
            if (s.applied.p) --m->applied;
            s.applied = Ref{};
            if (!back) s.orig = Ref{};  // changed by something else (or to none): what was read is no longer the original
        }
    }
    if (m->applied == 0 && appliedBefore > 0) DropMesh(m);  // all put back: nothing to follow until the blueprint reads again
}

bool OnGt()
{
    const DWORD t = g_testGt.load(std::memory_order_relaxed);
    if (!((t && GetCurrentThreadId() == t) || NpcPacingOnGameThread())) return false;
    if (g_reset.exchange(false, std::memory_order_relaxed)) g.count = 0;  // the key was switched: nothing seen while off counts
    return true;
}

void GetHook(uint8_t* context, uint8_t* stack, void* result)
{
    uint8_t* const caller = Ptr(stack, kFrameObject);
    g.origGet(context, stack, result);
    if (!g_on.load(std::memory_order_relaxed) || !result || !OnGt() || !IsStatusEffect(caller)) return;
    OnRead(context, static_cast<TArrayRaw*>(result));
}

void SetHook(uint8_t* context, uint8_t* stack, void* result)
{
    if (!g_on.load(std::memory_order_relaxed) || !OnGt() || g.count == 0) {
        g.origSet(context, stack, result);
        return;
    }
    uint8_t* const caller = Ptr(stack, kFrameObject);
    if (!FindMesh(context)) {  // not followed: the blueprint has not read it
        g.origSet(context, stack, result);
        return;
    }
    uint8_t* before[kSlots];
    uint8_t* after[kSlots];
    const int nb = Snapshot(context, before);
    g.origSet(context, stack, result);
    const int na = nb < 0 ? -1 : Snapshot(context, after);
    if (na < 0) return;
    OnSet(context, IsStatusEffect(caller), before, nb, after, na);
}

// The stub of an entry detour (64 bytes): the function's first 5 bytes (one whole instruction) and a jump back to fn + 5
// (the trampoline, at +0), and at +32 a jump to the hook.
void WriteStub(uint8_t* stub, uint8_t* fn, const uint8_t* prologue, void* hook)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = fn + 5;
    memcpy(stub, prologue, 5);
    memcpy(stub + 5, jmpAbs, sizeof jmpAbs);
    memcpy(stub + 11, &resume, sizeof resume);
    memcpy(stub + 32, jmpAbs, sizeof jmpAbs);
    memcpy(stub + 38, &hook, sizeof hook);
}
// fn's first instruction becomes a jmp to stub + 32 (one aligned qword written atomically where it fits). The stub is
// complete and executable before this.
bool PatchEntry(uint8_t* fn, uint8_t* stub, bool beforeGameCode)
{
    const int64_t rel = (stub + 32) - (fn + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t jmp[5] = {0xE9, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(jmp + 1, &rel32, sizeof rel32);
    const uintptr_t at = reinterpret_cast<uintptr_t>(fn);
    if ((at & 7) + sizeof jmp <= 8) {
        DWORD old;
        auto* q = reinterpret_cast<volatile LONG64*>(at & ~uintptr_t{7});
        if (!CodeSiteProtect(const_cast<LONG64*>(q), 8, &old)) return false;
        const LONG64 was = *q;
        LONG64 now = was;
        memcpy(reinterpret_cast<uint8_t*>(&now) + (at & 7), jmp, sizeof jmp);
        const bool ok = InterlockedCompareExchange64(q, now, was) == was;
        VirtualProtect(const_cast<LONG64*>(q), 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), const_cast<LONG64*>(q), 8);
        return ok;
    }
    return beforeGameCode && WriteCode(fn, std::span<const uint8_t>(jmp, sizeof jmp));
}

}  // namespace

bool FindMaterialSwitchOriginals(MaterialSwitchOriginalsInfo* out)
{
    if (!g.searched) {
        g.searched = true;
        uint8_t* const set = FindExecByName("SetMaterial", kSetShape);
        if (!set) return Fail("PrimitiveComponent.SetMaterial's exec function not found by its name and shape");
        uint8_t* const get = FindExecByName("GetMaterials", kGetShape);
        if (!get) return Fail("MeshComponent.GetMaterials's exec function not found by its name and shape");
        uint8_t* const fname = FindFNameCtor();
        if (!fname) return Fail("FName's constructor not found");
        uint8_t* const array = FindObjectArrayFromDtor();
        if (!array) return Fail("GUObjectArray not found");
        g.info.setExec = set;
        g.info.getExec = get;
        g.info.objectArray = array;
        g.info.fnameCtor = fname;
        g.found = true;
        const GameModule& game = Game();
        Log("[matswitch] SetMaterial's exec exe+0x%llX, GetMaterials's exec exe+0x%llX",
            static_cast<unsigned long long>(set - game.base), static_cast<unsigned long long>(get - game.base));
    }
    if (out && g.found) *out = g.info;
    return g.found;
}

bool InstallMaterialSwitchOriginals(bool beforeGameCode)
{
    if (g.installed) return true;
    if (!FindMaterialSwitchOriginals(nullptr)) return false;
    static bool tried = false;  // one attempt: a half-placed pair is never placed again
    if (tried) return false;
    tried = true;
    if (memcmp(g.info.getExec, kGetPrologue, 5) != 0 || memcmp(g.info.setExec, kSetPrologue, 5) != 0)
        return Fail("the first instruction of SetMaterial's or GetMaterials's exec function changed");
    uint8_t* const region = AllocNearGame(128);
    if (!region) return Fail("no free memory near the game's code");
    // both stubs complete and executable, and the hooks' own pointers set, before either function is patched
    WriteStub(region, g.info.getExec, kGetPrologue, reinterpret_cast<void*>(&GetHook));
    WriteStub(region + 64, g.info.setExec, kSetPrologue, reinterpret_cast<void*>(&SetHook));
    DWORD old;
    if (!VirtualProtect(region, 128, PAGE_EXECUTE_READ, &old)) return Fail("the stubs could not be made executable");
    FlushInstructionCache(GetCurrentProcess(), region, 128);
    g.fname = reinterpret_cast<FNameFn>(g.info.fnameCtor);
    g.objArray = g.info.objectArray;
    g.origGet = reinterpret_cast<ExecFn>(region);
    g.origSet = reinterpret_cast<ExecFn>(region + 64);
    if (!PatchEntry(g.info.getExec, region, beforeGameCode)) return Fail("GetMaterials's detour could not be placed");
    if (!PatchEntry(g.info.setExec, region + 64, beforeGameCode)) {
        Log("[matswitch] SetMaterial's detour could not be placed: GetMaterials's detour passes everything through, "
            "MaterialSwitchOriginalsFix does nothing");
        return false;  // g_on stays false: GetHook only forwards
    }
    g.installed = true;
    Log("[matswitch] installed (the exec functions of SetMaterial and GetMaterials detoured)");
    return true;
}

void SetMaterialSwitchOriginalsFix(bool on)
{
    if (on && !g.installed) return;
    if (g_on.exchange(on) != on) {
        g_reset.store(true);  // the game thread forgets what it followed before its next use of it
        Log("[matswitch] MaterialSwitchOriginalsFix %s", on ? "on" : "off");
    }
}

void LogMaterialSwitchOriginalsStats()
{
    if (!g.installed) return;
    static uint64_t last = ~0ull;
    const uint64_t given = g_given.load(), sets = g_sets.load(), reads = g_reads.load();
    if (given + sets + reads == last) return;
    last = given + sets + reads;
    Log("[matswitch] %s: status-effect reads of a mesh's materials %llu, material switches seen %llu, originals given back in "
        "a read %llu (their object gone %llu), changed by something else %llu, table full %llu",
        g_on.load() ? "on" : "off", static_cast<unsigned long long>(reads), static_cast<unsigned long long>(sets),
        static_cast<unsigned long long>(given), static_cast<unsigned long long>(g_gone.load()),
        static_cast<unsigned long long>(g_foreign.load()), static_cast<unsigned long long>(g_full.load()));
}


// ---------------------------------------------------------------- self-test: the read / set rules on fake objects
namespace {
struct TestObj {  // UObjectBase's first 0x28 bytes, then room for a class's or a mesh's fields
    uint8_t raw[0x100] = {};
    void Init(int32_t index, const void* cls, NameId name, const void* outer)
    {
        memcpy(raw + kObjIndex, &index, 4);
        memcpy(raw + kObjClass, &cls, 8);
        memcpy(raw + kObjName, &name, 8);
        memcpy(raw + kObjOuter, &outer, 8);
    }
};
struct TestItem {
    uint8_t* obj;
    int32_t flags, cluster, serial, pad;
};
constexpr uint32_t kTestOverrides = 0x80;  // the fake mesh's OverrideMaterials
TestObj* g_testMesh = nullptr;
int g_testSetIndex = -1;
uint8_t* g_testSetTo = nullptr;
uint8_t* g_testRead[kSlots];
NameId* TestFName(NameId* out, const wchar_t* name, int)
{
    *out = NameId{};
    if (wcscmp(name, L"BPC_StatusEffect_C") == 0) out->index = 101;
    if (wcscmp(name, L"OverrideMaterials") == 0) out->index = 102;
    return out;
}
TArrayRaw* TestOverrides(TestObj* mesh) { return reinterpret_cast<TArrayRaw*>(mesh->raw + kTestOverrides); }
void TestGet(uint8_t* context, uint8_t*, void* result)  // the engine's GetMaterials: a copy of the overrides
{
    const TArrayRaw* const o = TestOverrides(reinterpret_cast<TestObj*>(context));
    for (int i = 0; i < o->num; ++i) g_testRead[i] = o->data[i];
    auto* const r = static_cast<TArrayRaw*>(result);
    r->data = g_testRead;
    r->num = r->max = o->num;
}
void TestSet(uint8_t* context, uint8_t*, void*)  // the engine's SetMaterial(index, material)
{
    TestOverrides(reinterpret_cast<TestObj*>(context))->data[g_testSetIndex] = g_testSetTo;
}
}  // namespace

int MaterialSwitchOriginalsTestLogic()
{
    static State saved;  // static: a State is too large for the stack
    static const State empty;
    saved = g;
    const bool wasOn = g_on.load();
    g = empty;
    // the object array: one chunk of items; the classes, a mesh, two callers, materials
    static TestItem items[32];
    static uint8_t* chunks[1];
    static uint8_t array[0x40];
    memset(items, 0, sizeof items);
    chunks[0] = reinterpret_cast<uint8_t*>(items);
    uint8_t** const chunkPtr = chunks;
    const int32_t num = 32;
    memcpy(array + kArrayChunks, &chunkPtr, 8);
    memcpy(array + kArrayNum, &num, 4);
    static TestObj bpcClass, meshClass, otherClass, matClass, mesh, bpc, other, actor, a, b, x, y, z;
    static uint8_t field[0x60];
    TestObj* const all[] = {&bpcClass, &meshClass, &otherClass, &matClass, &mesh, &bpc, &other, &actor, &a, &b, &x, &y, &z};
    for (TestObj* o : all) *o = TestObj{};
    memset(field, 0, sizeof field);
    const NameId overridesName{102, 0};
    const int32_t fieldOffset = static_cast<int32_t>(kTestOverrides);
    memcpy(field + kFieldName, &overridesName, 8);
    memcpy(field + kPropOffset, &fieldOffset, 4);
    bpcClass.Init(1, nullptr, NameId{101, 0}, nullptr);
    meshClass.Init(2, nullptr, NameId{110, 0}, nullptr);
    const uint8_t* const fieldPtr = field;
    memcpy(meshClass.raw + kStructProps, &fieldPtr, 8);
    otherClass.Init(3, nullptr, NameId{111, 0}, nullptr);
    matClass.Init(4, nullptr, NameId{112, 0}, nullptr);
    actor.Init(5, &otherClass, NameId{120, 0}, nullptr);
    mesh.Init(6, &meshClass, NameId{121, 0}, &actor);
    bpc.Init(7, &bpcClass, NameId{122, 0}, &actor);
    other.Init(8, &otherClass, NameId{123, 0}, &actor);
    a.Init(9, &matClass, NameId{130, 1}, &mesh);
    b.Init(10, &matClass, NameId{130, 2}, &mesh);
    x.Init(11, &matClass, NameId{130, 3}, &mesh);
    y.Init(12, &matClass, NameId{130, 4}, &mesh);
    z.Init(13, &matClass, NameId{130, 5}, &mesh);
    for (TestObj* o : all) {
        int32_t index = 0;
        memcpy(&index, o->raw + kObjIndex, 4);
        items[index].obj = o->raw;
    }
    static uint8_t* overrides[2];
    overrides[0] = a.raw;
    overrides[1] = b.raw;
    *TestOverrides(&mesh) = TArrayRaw{overrides, 2, 2};
    g.objArray = array;
    g.fname = &TestFName;
    g.origGet = &TestGet;
    g.origSet = &TestSet;
    g_testMesh = &mesh;
    g_testGt.store(GetCurrentThreadId());
    g_reset.store(false);
    g_on.store(true);
    uint8_t frameBpc[0x40] = {}, frameOther[0x40] = {};
    uint8_t* const bpcPtr = bpc.raw;
    uint8_t* const otherPtr = other.raw;
    memcpy(frameBpc + kFrameObject, &bpcPtr, 8);
    memcpy(frameOther + kFrameObject, &otherPtr, 8);
    TArrayRaw res{};
    const auto read = [&](uint8_t* frame) { res = TArrayRaw{}; GetHook(mesh.raw, frame, &res); };
    const auto set = [&](uint8_t* frame, int index, TestObj* to) {
        g_testSetIndex = index;
        g_testSetTo = to ? to->raw : nullptr;
        SetHook(mesh.raw, frame, nullptr);
    };
    int fail = 0;
    const auto done = [&] {
        g = saved;
        g_on.store(wasOn);
        g_testGt.store(0);
        g_reset.store(false);
        return fail;
    };
#define MSO_CHECK(n, cond) \
    if (!fail && !(cond)) fail = (n)
    // 1: a read of a clean mesh is unchanged and followed; the switch is seen; the next read gets the originals
    read(frameBpc);
    MSO_CHECK(1, res.num == 2 && res.data[0] == a.raw && res.data[1] == b.raw && g.count == 1);
    set(frameBpc, 0, &x);
    set(frameBpc, 1, &y);
    MSO_CHECK(2, g.count == 1 && g.meshes[0].applied == 2 && overrides[0] == x.raw && overrides[1] == y.raw);
    read(frameBpc);
    MSO_CHECK(3, res.data[0] == a.raw && res.data[1] == b.raw && overrides[0] == x.raw);  // only the returned array changes
    // 2: a read by anything else is not changed
    read(frameOther);
    MSO_CHECK(4, res.data[0] == x.raw && res.data[1] == y.raw);
    // 3: the blueprint puts the originals back: nothing followed any more
    set(frameBpc, 0, &a);
    MSO_CHECK(5, g.count == 1 && g.meshes[0].applied == 1);
    set(frameBpc, 1, &b);
    MSO_CHECK(6, g.count == 0);
    // 4: an original that no longer exists: that slot as the game has it, the other still given
    read(frameBpc);
    set(frameBpc, 0, &x);
    set(frameBpc, 1, &y);
    items[9].flags = 1 << 29;
    read(frameBpc);
    MSO_CHECK(7, res.data[0] == x.raw && res.data[1] == b.raw);
    items[9].flags = 0;
    // 5: another object at the status-effect material's address (its name differs): not replaced, taken as what is there
    const NameId renamed{130, 9};
    memcpy(y.raw + kObjName, &renamed, 8);
    read(frameBpc);
    MSO_CHECK(8, res.data[1] == y.raw && g.meshes[0].applied == 1);
    // 6: something else changes a followed slot: the following of that slot ends
    set(frameOther, 0, &z);
    MSO_CHECK(9, g.count == 0);  // slot 1 ended in 5, slot 0 here: nothing left
    read(frameBpc);
    MSO_CHECK(10, res.data[0] == z.raw && res.data[1] == y.raw);
    // 7: off: reads and sets pass through, and what was followed is forgotten when it is switched on again
    overrides[0] = a.raw;
    overrides[1] = b.raw;
    g.count = 0;
    read(frameBpc);
    set(frameBpc, 0, &x);
    g_on.store(false);
    read(frameBpc);
    MSO_CHECK(11, res.data[0] == x.raw);
    g_on.store(true);
    g_reset.store(true);
    read(frameBpc);
    MSO_CHECK(12, res.data[0] == x.raw && g.count == 1 && g.meshes[0].applied == 0);
    // 8: off the game thread: passed through
    g.count = 0;
    overrides[0] = a.raw;
    read(frameBpc);
    set(frameBpc, 0, &x);
    g_testGt.store(GetCurrentThreadId() + 1);
    read(frameBpc);
    MSO_CHECK(13, res.data[0] == x.raw);
    g_testGt.store(GetCurrentThreadId());
    read(frameBpc);
    MSO_CHECK(14, res.data[0] == a.raw);
    // 9: a slot set to none by the blueprint, and a mesh with more slots than are followed
    set(frameBpc, 0, nullptr);
    MSO_CHECK(15, g.count == 0);
#undef MSO_CHECK
    return done();
}

}  // namespace opf
