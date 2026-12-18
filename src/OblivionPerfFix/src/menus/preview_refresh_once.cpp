// MenuPreviewRefreshOnce (S-051, worker mapplay 2026-12-15; default 0): opening a page of the player menu refreshes the menu's
// character (the 3D preview, BP_InventoryPlayer_C) two to five times in one frame with the same flags; only the last refresh counts.
//
// Stock, all inside the menu shell's NativeOnActivated (exe+0x48EBDD0 > BP_OnActivated > InitPreview > DisplayPlayerPreview):
//   (1) Init or Enable Box Preview > EnableInventoryCamera: ReapplyPhenotypeData(15), RefreshAppearance(15);
//   (2) ... > ShowInventoryItem > OnInventoryItemDisplayed > the character's ChangeEquippedObjectVisibility: the weapon's, the
//       quiver's and the torch's actor hidden or shown, each followed by RefreshAppearance(15) (none without such an item);
//   (3) ShowInventoryCharacter: bIsInItemPreviewMode set, RefreshAppearance(15).
// RefreshAppearance (exe+0x46B2B10 > vtable +0xAA8 = exe+0x483B500 > exe+0x48625F0) sets the body, head and clothing meshes, their
// materials, the skin values, a cloth proxy per cloth piece, the parts' visibility (= not bIsInItemPreviewMode) and the hidden
// state of the weapon, quiver, torch and shield actors (= bIsInItemPreviewMode), all from the character's current data: every
// call writes all of it again, so the state after (3) does not depend on (1) and (2). In between the script only moves and turns
// the character, hides those actors (written again by (3)) and reads which items are equipped; no frame is drawn, nothing ticks.
// Not when a status effect's look runs on the character ([character+0xCF0], e.g. Chameleon): a refresh then also sends the effect on
// (its relay exe+0x484EA90 is bound to the refresh's broadcast) to the Blueprint component BPC_StatusEffect, which keeps state of its
// own (a skip-fade flag, fade timers), so one refresh is not the same as three. The shipped game never copies the player's effects
// to this character (bIsStatusEffectVfxInInventory=False in DefaultAltar.ini); a mod can. Other listeners of the broadcast: the
// character's own hidden-state function (which the refresh calls anyway), the character creation menu, and BPC_WeapBloodSplatter
// on the world's player only.
// Evidence: findings "mapzero2" (e) and "mapplay" (the 12 clothing Blueprints' OnAttachedToPhenotype, the native refresh).
//
// The hook: the virtual call in RefreshAppearance's exec thunk (Blueprint calls only; the game's own native refreshes do not pass
// it). (1) is held; a further refresh of the same character with the same flags replaces the held one; (3) runs in place and the
// held one is dropped. Anything else runs the held one first: another character, other flags, the end of the activation.
//
// Held only when (3) is certain to follow: inside the activation, called from EnableInventoryCamera under DisplayPlayerPreview,
// whose script goes on to ShowInventoryCharacter on the same path, and the Blueprint functions concerned have the stock script
// lengths (a UI mod that changes one: stock). Otherwise the late refresh at the activation's end would write the shield
// actor's hidden state after the script did; if that ever happens it is logged and the key is off for the session.
//
// MenuPreviewRefreshLater (worker mapmargin 2026-12-15; default 0; needs MenuPreviewRefreshOnce): when the page that opens does not show
// the character (map, quests, magic: ShowInventoryCharacter(false), bIsInItemPreviewMode set), the one refresh left runs at the end of
// the same frame, after its draw, instead of before it (1.5 ms of the map open's first frame in our stacks; moved, not removed: the split
// map open counts it in its second frame). Why no picture changes: in that frame the view is still the game's own camera. The box's camera
// becomes the view target a tick after the background picture arrives (the box's OnBackgroundChanged handler: DelayUntilNextTick, then
// Switch Camera), and that picture is taken from this very frame, after its draw. The character stands at the box, and in normal play it
// stays as the last menu left it, shown or hidden, without the player ever seeing it.
// Not so when the screenshot service still holds a picture (its +0x388 set, +0x3A0 not 0): it then answers the box's request at once, inside
// the activation, and the delayed switch may come in this same frame's tick: the frame could be drawn from the box with the old look. So
// nothing waits when the service has a picture at the box's request or at the hold (or cannot be read), nor when the view target is the box
// already or not readable (review mapmarginrev S2-1). The service: the two getters that the menus' own request calls (RequestCapture).
// The refresh has run before anything of the next frame. Nothing else of the game reads the character's look in between: the world stands
// still behind the menu, and every other refresh that passes this hook, and the next menu activation, runs the waiting one first, in the
// game's order. The refresh takes all it writes from the character's current data, so running it later writes the same or newer state. The
// character gone by then (weak pointer, or marked for collection): dropped. A page that shows the character (inventory, character page)
// refreshes it in place, and switching to one always runs ShowInventoryCharacter(true) with its own refresh.
//
// [Fixes] MenuPreviewRefreshOnce: 0 off (default), 1 on (lab builds log one line per activation; 2 = 1). Installed at start-up when != 0
// (needs NpcCreationPacing: it knows the game thread), then live.
#include "common.h"

#include <cstring>

namespace opf {
uint64_t NpcPacingNowUs();  // npc_pacing.cpp

namespace {

// the exec thunk: rbx = Stack, rdi = this; the flags byte read from the script, then mov rcx,rdi; mov rax,[rdi]; call [rax+slot]
constexpr char kExec[] =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B DA C6 44 24 30 00 48 8B F9 E8 ?? ?? ?? ?? 48 83 7B 20 00 48 8B CB 74 10 48 8B 53 18 "
    "4C 8D 44 24 30 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 30 49 8B 40 18 48 89 83 88 00 00 00 E8 ?? ?? ?? ?? "
    "48 8B 43 20 33 C9 0F B6 54 24 30 48 85 C0 0F 95 C1 48 03 C8 48 89 4B 20 48 8B CF 48 8B 07 FF 90 ?? ?? 00 00 48 8B 5C 24 38";
constexpr size_t kExecCall = 0x6E;
// the menu shell's NativeOnActivated: calls its parent's, then looks the player controller up twice
constexpr char kActivated[] =
    "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 03 48 8B CB FF 90 88 01 00 00 48 85 C0 0F 84 ?? ?? 00 00 48 8B 03 48 8B CB "
    "FF 90 88 01 00 00 48 8B C8 E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? 00 00 48 8B 03 48 8B CB 48 89 74 24 30 48 89 7C 24 38 FF 90 "
    "88 01 00 00 48 8B C8 E8 ?? ?? ?? ?? 48 8B B8 E8 02 00 00";

// the paired character's texture-effect relay: reads the running effect [rcx+0CF0h]; none: nothing; else resets and sends it on
constexpr char kRelay[] =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B 99 ?? ?? 00 00 48 8B F9 48 85 DB 74 3B 48 81 C1 28 09 00 00 E8 ?? ?? ?? ?? 48 8D 8F 38 09 00 00 E8";
constexpr size_t kRelayEffect = 0x0D;
// the menus' picture request (VBackgroundWidgetBase::RequestCapture exe+0x492A120): get the local player's subsystem, the screenshot service
// of it, unbind this+0x500, bind on the service's +0x370
constexpr char kRequest[] =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B D9 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B 93 00 05 00 00 "
    "48 8B F0 48 85 D2 74 0C 48 8D 88 70 03 00 00 E8 ?? ?? ?? ?? C7 44 24 28 00 00 00 00 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20";
constexpr size_t kRequestOwner = 0x12, kRequestService = 0x1A;  // the two getter calls
constexpr size_t kSvcCaptured = 0x388, kSvcPictureNum = 0x3A0;  // a capture asked for; the picture's pixel count (the request's own two tests)

// UE 5.3: UObject, UStruct, FFrame (Stack.h)
constexpr size_t kObjClass = 0x10, kObjName = 0x18, kNext = 0x28, kChildren = 0x48, kScriptNum = 0x68;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // FUObjectItem flags: Garbage, Unreachable, PendingKill
constexpr size_t kObjIndex = 0x0C, kStructSuper = 0x40, kStructProps = 0x50, kFieldNext = 0x18, kFieldName = 0x20;  // + FField, FProperty
constexpr size_t kPropOffset = 0x44, kBoolByteOffset = 0x71, kBoolByteMask = 0x72;                                 // and FBoolProperty
constexpr size_t kFrameNode = 0x10, kFrameObject = 0x18, kFramePrev = 0x78;
constexpr uint8_t kAllFlags = 15;

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using RefreshFn = void (*)(void* self, uint8_t flags);
using ActivatedFn = void (*)(void* shell);
using OwnerFn = uint8_t* (*)();
using ServiceFn = uint8_t* (*)(uint8_t* owner);

// the Blueprint functions the rule relies on, with their script lengths (build 19115871)
enum Fn { kDisplay, kEnable, kShow, kForce, kNumFns };
struct FnId {
    const wchar_t* name;
    int32_t script;
};
constexpr FnId kFns[kNumFns] = {
    {L"DisplayPlayerPreview", 568}, {L"EnableInventoryCamera", 703}, {L"ShowInventoryCharacter", 337}, {L"ForceRefreshItemBodyParts", 84}};

struct State {
    bool installed = false, searched = false;
    RefreshFn (*pick)(void* self) = nullptr;  // self-test: the fake refresh; else the object's vtable
    uint32_t slot = 0, effect = 0;
    ActivatedFn activated = nullptr;
    FNameFn fname = nullptr;
    NameId fn[kNumFns], nPlayer;
    const uint8_t* box = nullptr;  // the box class whose functions were checked, and the answer
    bool boxOk = false;
    // game thread
    int depth = 0;       // inside the shell's activation
    void* held = nullptr;
    uint8_t heldFlags = 0;
    int n = 0, ran = 0;  // refreshes held / run in this activation
    bool disarmed = false;
    // MenuPreviewRefreshLater (game thread)
    uint8_t* objArray = nullptr;
    NameId nItemMode, nCamMan, nViewTarget;
    void* testPc = nullptr;  // self-test: the player controller
    OwnerFn owner = nullptr;  // the screenshot service's getters (nullptr: not found, nothing waits)
    ServiceFn service = nullptr;
    bool picture = false;     // this activation: the service had a picture (or could not be read) when the box had asked for one
    const uint8_t* itemCls = nullptr;  // the character class whose bIsInItemPreviewMode was looked up, its byte (-1 none) and bit
    int itemOff = -1;
    uint8_t itemMask = 0;
    void* later = nullptr;  // the character whose refresh waits for the end of this frame
    int32_t laterIndex = -1, laterSerial = 0;
    uint8_t laterFlags = 0;
};
State g;
std::atomic<int> g_mode{0}, g_laterMode{0};
std::atomic<uint64_t> st_later{0}, st_laterEarly{0}, st_laterGone{0}, st_laterUs{0}, st_laterPicture{0};
std::atomic<uint64_t> st_acts{0}, st_held{0}, st_kept{0}, st_flushed{0}, st_late{0};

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
bool Is(const uint8_t* obj, const NameId& name)
{
    NameId n;
    return obj && name.index && Rd(obj + kObjName, &n) && n == name;
}
bool IsFn(const uint8_t* fn, Fn k)
{
    int32_t num = 0;
    return Is(fn, g.fn[k]) && Rd(fn + kScriptNum, &num) && num == kFns[k].script;
}
bool NamesReady()
{
    auto look = [](NameId& n, const wchar_t* text) {
        if (!n.index && g.fname) g.fname(&n, text, 0);  // FNAME_Find: none until the name exists
        return n.index != 0;
    };
    bool ok = look(g.nPlayer, L"BP_InventoryPlayer_C");
    for (int k = 0; k < kNumFns; ++k) ok = look(g.fn[k], kFns[k].name) && ok;
    return ok;
}
// the preview box's class has the stock functions that make and end the sequence
bool BoxStock(const uint8_t* box)
{
    const uint8_t* const cls = Ptr(box, kObjClass);
    if (!cls) return false;
    if (cls == g.box) return g.boxOk;
    bool have[kNumFns] = {};
    const uint8_t* f = Ptr(cls, kChildren);
    for (int i = 0; f && i < 4096; ++i, f = Ptr(f, kNext))
        for (int k = kEnable; k < kNumFns; ++k)
            if (IsFn(f, static_cast<Fn>(k))) have[k] = true;
    g.box = cls;
    g.boxOk = have[kEnable] && have[kShow] && have[kForce];
    return g.boxOk;
}
// The script frames above this call: the first whose function is `k`, at most 8 up (nullptr = none).
const uint8_t* Above(const uint8_t* frame, Fn k)
{
    for (int i = 0; frame && i < 8; ++i, frame = Ptr(frame, kFramePrev))
        if (IsFn(Ptr(frame, kFrameNode), k)) return frame;
    return nullptr;
}

// a status effect's look runs on the character (or that cannot be read)
bool EffectRuns(const void* self)
{
    const void* e = nullptr;
    return !g.effect || !Rd(static_cast<const uint8_t*>(self) + g.effect, &e) || e;
}

void Refresh(void* self, uint8_t flags)
{
    if (g.pick) return g.pick(self)(self, flags);
    (*reinterpret_cast<RefreshFn**>(self))[g.slot / 8](self, flags);
}
void Flush()
{
    void* const self = g.held;
    if (!self) return;
    g.held = nullptr;
    ++g.ran;
    st_flushed.fetch_add(1, std::memory_order_relaxed);
    Refresh(self, g.heldFlags);
}

// ---- MenuPreviewRefreshLater
// {index, serial} of an object in GUObjectArray (chunks +0x10, 64 K items of 24 bytes: object, flags, cluster, serial); false = not there,
// or destroyed and only waiting for the garbage collection
bool WeakOf(const void* obj, int32_t* index, int32_t* serial)
{
    if (g.pick) return *index = 0, *serial = 0, true;  // self-test
    int32_t i = -1, num = 0;
    if (!g.objArray || !Rd(static_cast<const uint8_t*>(obj) + kObjIndex, &i) || !Rd(g.objArray + 0x24, &num) || i < 0 || i >= num) return false;
    const uint8_t* const chunk = Ptr(Ptr(g.objArray, 0x10), static_cast<size_t>(i >> 16) * 8);
    const uint8_t* const item = chunk ? chunk + static_cast<size_t>(i & 0xFFFF) * 24 : nullptr;
    int32_t flags = 0;
    *index = i;
    return item && Ptr(item, 0) == obj && Rd(item + 8, &flags) && !(flags & kItemDead) && Rd(item + 16, serial);
}
// a class's property by name (its own or a parent's) and its offset; nullptr = none
const uint8_t* PropOf(const uint8_t* cls, const NameId& name, int32_t* off)
{
    for (int d = 0; name.index && cls && d < 24; ++d, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* p = Ptr(cls, kStructProps);
        for (int i = 0; p && i < 4096; ++i, p = Ptr(p, kFieldNext)) {
            NameId n;
            if (Rd(p + kFieldName, &n) && n == name) return Rd(p + kPropOffset, off) && *off > 0 && *off < 0x10000 ? p : nullptr;
        }
    }
    return nullptr;
}
// Does the player look at something other than the preview box now? (PlayerCameraManager.ViewTarget.Target, FTViewTarget's first member)
bool ViewIsNot(const uint8_t* box)
{
    if (g.fname) {
        if (!g.nCamMan.index) g.fname(&g.nCamMan, L"PlayerCameraManager", 0);
        if (!g.nViewTarget.index) g.fname(&g.nViewTarget, L"ViewTarget", 0);
    }
    const void* const pc = g.pick ? g.testPc : NpcPacingPlayerController();
    int32_t mo = 0, vo = 0;
    const uint8_t* const man = PropOf(Ptr(pc, kObjClass), g.nCamMan, &mo) ? Ptr(pc, static_cast<size_t>(mo)) : nullptr;
    const uint8_t* const target = PropOf(Ptr(man, kObjClass), g.nViewTarget, &vo) ? Ptr(man, static_cast<size_t>(vo)) : nullptr;
    return box && target && target != box;
}
// Does the screenshot service hold a picture, i.e. does it answer a request at once? Also true when that cannot be told.
bool HasPicture()
{
    uint8_t* const o = g.owner ? g.owner() : nullptr;
    const uint8_t* const s = o && g.service ? g.service(o) : nullptr;
    uint8_t captured = 0;
    int32_t num = 0;
    return !s || !Rd(s + kSvcCaptured, &captured) || !Rd(s + kSvcPictureNum, &num) || (captured && num);
}
// the character's bIsInItemPreviewMode, as the script has just set it: 1 = the character is not shown, 0 = shown, -1 = not readable
int ItemMode(const uint8_t* self)
{
    if (!g.nItemMode.index && g.fname) g.fname(&g.nItemMode, L"bIsInItemPreviewMode", 0);
    const uint8_t* const cls = Ptr(self, kObjClass);
    if (!g.nItemMode.index || !cls) return -1;
    if (cls != g.itemCls) {
        g.itemCls = cls, g.itemOff = -1;
        int32_t off = -1;
        uint8_t byte = 0, mask = 0;
        const uint8_t* const p = PropOf(cls, g.nItemMode, &off);
        if (p && Rd(p + kBoolByteOffset, &byte) && Rd(p + kBoolByteMask, &mask) && mask) g.itemOff = off + byte, g.itemMask = mask;
    }
    uint8_t v = 0;
    return g.itemOff >= 0 && Rd(self + g.itemOff, &v) ? (v & g.itemMask) != 0 : -1;
}
// the waiting refresh now (at the frame's end, or before anything that could tell); its time in us
uint64_t RunLater(bool early)
{
    void* const self = g.later;
    if (!self) return 0;
    g.later = nullptr;
    int32_t index = -1, serial = 0;
    if (!WeakOf(self, &index, &serial) || index != g.laterIndex || serial != g.laterSerial) {
        st_laterGone.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    if (early) st_laterEarly.fetch_add(1, std::memory_order_relaxed);
    const uint64_t t0 = NpcPacingNowUs();
    Refresh(self, g.laterFlags);
    const uint64_t us = NpcPacingNowUs() - t0;
    st_laterUs.fetch_add(us, std::memory_order_relaxed);
    return us;
}
// the one refresh left of an activation, of a character the page does not show: at the end of this frame?
bool HoldLater(void* self, uint8_t flags, const uint8_t* show)
{
    if (!g_laterMode.load(std::memory_order_relaxed) || g.disarmed || ItemMode(static_cast<const uint8_t*>(self)) != 1) return false;
    if (g.picture || HasPicture()) {  // the box's camera may become the view in this very frame
        st_laterPicture.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!ViewIsNot(Ptr(show, kFrameObject)) || !WeakOf(self, &g.laterIndex, &g.laterSerial)) return false;
    g.later = self;
    g.laterFlags = flags;
    st_later.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// in place of the thunk's virtual call (stack = the calling script's FFrame)
void RefreshHook(void* self, uint8_t flags, const uint8_t* stack)
{
    if (!NpcPacingOnGameThread()) return Refresh(self, flags);
    if (g.later) RunLater(true);  // MenuPreviewRefreshLater: the game's order
    if (g.depth != 1) return Refresh(self, flags);
    if (g.held) {
        if (g.held != self || g.heldFlags != flags || EffectRuns(self)) {
            Flush();
        } else if (Above(stack, kShow)) {  // (3): the one that counts
            g.held = nullptr;
            st_kept.fetch_add(1, std::memory_order_relaxed);
            if (HoldLater(self, flags, Above(stack, kShow))) return;
        } else {  // (2): it takes the held one's place
            ++g.n;
            st_held.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    } else if (g_mode.load(std::memory_order_relaxed) && !g.disarmed && flags == kAllFlags && NamesReady() &&
               Is(Ptr(self, kObjClass), g.nPlayer) && !EffectRuns(self)) {
        const uint8_t* const enable = Above(stack, kEnable);
        if (enable && Above(enable, kDisplay) && BoxStock(Ptr(enable, kFrameObject))) {  // (1)
            g.held = self;
            g.heldFlags = flags;
            g.picture = g_laterMode.load(std::memory_order_relaxed) && HasPicture();  // (the box has just sent its request)
            ++g.n;
            st_held.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    ++g.ran;
    Refresh(self, flags);
}

void ActivatedHook(void* shell)
{
    if (!NpcPacingOnGameThread()) return g.activated(shell);
    if (g.depth == 0) g.n = g.ran = 0, g.picture = false;
    if (g.later) RunLater(true);  // (a second activation in one frame)
    ++g.depth;
    g.activated(shell);
    if (g.depth == 1 && g.held) {  // no later refresh came (cannot happen with the stock scripts): the held one now, then off
        st_late.fetch_add(1, std::memory_order_relaxed);
        g.disarmed = true;
        Flush();
        Log("[prevonce] a held character refresh ran at the end of the menu's activation (no later one came): off for this session");
    }
    --g.depth;
    if (g.depth == 0) {
        if (g.n) st_acts.fetch_add(1, std::memory_order_relaxed);
    }
}

bool Fail(const char* why)
{
    Log("[prevonce] %s: MenuPreviewRefreshOnce not installed", why);
    return false;
}

// The code slot of a native table entry {const char* name, function} whose function matches the pattern (exactly one).
uint8_t* NativeFn(const GameModule& game, const char* name, const Pattern& start)
{
    const size_t len = strlen(name) + 1;
    uint8_t* found = nullptr;
    for (uint8_t* p = game.rdata.begin + 1; p + len <= game.rdata.end; ++p) {
        if (*p != static_cast<uint8_t>(name[0]) || p[-1] != 0 || memcmp(p, name, len) != 0) continue;
        for (uint8_t* s = game.rdata.begin; s + 16 <= game.rdata.end; s += 8) {
            uint8_t* v[2];
            memcpy(v, s, 16);
            if (v[0] != p || !game.text.Contains(v[1]) || !MatchesAt(v[1], start)) continue;
            if (found && found != v[1]) return nullptr;
            found = v[1];
        }
    }
    return found;
}

}  // namespace

// The sites by pattern (nothing patched). nullptr = found; else what is missing.
const char* PreviewRefreshOnceFind(const GameModule& game, PreviewRefreshOnceSites* out)
{
    uint8_t* const exec = NativeFn(game, "RefreshAppearance", ParsePattern(kExec));
    if (!exec) return "RefreshAppearance's native function";
    out->call = exec + kExecCall;
    uint32_t slot = 0;
    memcpy(&slot, out->call + 2, 4);
    if (out->call[0] != 0xFF || out->call[1] != 0x90 || slot < 0x400 || slot > 0x2000 || (slot & 7)) return "RefreshAppearance's virtual call";
    out->slot = slot;
    const auto hits = FindAll(game.text, ParsePattern(kActivated));
    if (hits.size() != 1) return "the menu shell's activation";
    out->activated = hits[0];
    const auto relay = FindAll(game.text, ParsePattern(kRelay));
    if (relay.size() != 1) return "the character's status-effect relay";
    memcpy(&out->effect, relay[0] + kRelayEffect, 4);
    if (out->effect < 0x400 || out->effect > 0x2000 || (out->effect & 7)) return "the character's status-effect field";
    int n = 0;
    for (uint8_t* p = game.rdata.begin; p + 8 <= game.rdata.end; p += 8) {
        void* v;
        memcpy(&v, p, 8);
        if (v == out->activated) ++n, out->activatedSlot = reinterpret_cast<void**>(p);
    }
    return n == 1 ? nullptr : "the menu shell's activation slot";
}

// MenuPreviewRefreshLater's reading: the two getters in the menus' picture request (nothing patched)
bool PreviewRefreshLaterFind(const GameModule& game, uint8_t** owner, uint8_t** service)
{
    const auto hits = FindAll(game.text, ParsePattern(kRequest));
    if (hits.size() != 1) return false;
    *owner = RipTarget(hits[0] + kRequestOwner, 1, 5);
    *service = RipTarget(hits[0] + kRequestService, 1, 5);
    return game.text.Contains(*owner) && game.text.Contains(*service);
}

// The thunk's call site: call stub; nop. The stub hands the script frame (rbx in the thunk) over as the third argument.
size_t PreviewRefreshOnceStub(uint8_t* stub, void* hook)
{
    const uint8_t code[9] = {0x49, 0x89, 0xD8, 0xFF, 0x25, 0, 0, 0, 0};  // mov r8, rbx; jmp [rip+0]
    memcpy(stub, code, sizeof code);
    memcpy(stub + sizeof code, &hook, 8);
    return sizeof code + 8;
}

bool InstallPreviewRefreshOnce(bool beforeGameCode, bool pacingHooked)
{
    if (g.installed) return true;
    if (g.searched) return false;
    g.searched = true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    if (!pacingHooked) return Fail("needs NpcCreationPacing");
    const GameModule& game = Game();
    PreviewRefreshOnceSites s;
    if (const char* why = PreviewRefreshOnceFind(game, &s)) {
        Log("[prevonce] not found by its byte pattern: %s (another game version, or another hook there?)", why);
        return Fail("a site was not found");
    }
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!g.fname) return Fail("FName's constructor not found");
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return Fail("no free memory near the game's code");
    PreviewRefreshOnceStub(stub, reinterpret_cast<void*>(&RefreshHook));
    const int64_t rel = stub - (s.call + 5);
    DWORD old;
    if (rel != static_cast<int32_t>(rel) || !VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("the stub is out of reach");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    g.slot = s.slot;
    g.effect = s.effect;
    g.objArray = FindObjectArrayFromDtor();  // MenuPreviewRefreshLater: without it nothing waits
    uint8_t *owner = nullptr, *service = nullptr;
    if (PreviewRefreshLaterFind(game, &owner, &service))
        g.owner = reinterpret_cast<OwnerFn>(owner), g.service = reinterpret_cast<ServiceFn>(service);
    else Log("[prevonce] the menus' picture request not found by its byte pattern: MenuPreviewRefreshLater moves nothing");
    g.activated = reinterpret_cast<ActivatedFn>(s.activated);
    uint8_t bytes[6] = {0xE8, 0, 0, 0, 0, 0x90}, was[6];
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(bytes + 1, &r32, 4);
    memcpy(was, s.call, 6);
    if (!WriteCode(s.call, std::span<const uint8_t>(bytes, 6))) {
        FreeOwnCode(stub);
        return Fail("could not patch the call");
    }
    if (!WritePointer(s.activatedSlot, reinterpret_cast<void*>(&ActivatedHook))) {
        WriteCode(s.call, std::span<const uint8_t>(was, 6));
        FreeOwnCode(stub);
        return Fail("could not write the activation's slot");
    }
    g.installed = true;
    Log("[prevonce] installed: RefreshAppearance's refresh call exe+0x%llX (vtable +0x%X), the menu shell's activation exe+0x%llX, the character's running effect +0x%X",
        static_cast<unsigned long long>(s.call - game.base), s.slot, static_cast<unsigned long long>(s.activated - game.base), s.effect);
    return true;
}

void SetPreviewRefreshOnce(int mode)
{
    if (mode) mode = 1;
    mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    if (!g.installed || g_mode.exchange(mode) == mode) return;
    g.disarmed = false;
    Log("[prevonce] MenuPreviewRefreshOnce=%d: %s", mode,
        mode ? "the menu character is refreshed once when a menu page opens (the last refresh)" : "the menu character's refreshes as in the game");
}

void SetPreviewRefreshLater(int mode)
{
    mode = mode != 0;
    if (!g.installed || g_laterMode.exchange(mode) == mode) return;
    Log("[prevonce] MenuPreviewRefreshLater=%d: %s", mode,
        mode ? "a menu character the opened page does not show is refreshed at the end of that frame" : "the menu character's last refresh where the game has it");
}

// GT, the engine tick's end (NpcCreationPacing's cap hook: the frame is handed to the renderer), and as a fallback the next frame's first pairing run;
// the time it took (us): MapOpenSplit counts it in its second frame
uint64_t PreviewRefreshFrameEdge() { return g.later && g.depth == 0 ? RunLater(false) : 0; }

void LogPreviewRefreshOnceStats()
{
    if (!g.installed) return;
    if (const uint64_t n = st_later.exchange(0)) {
        const uint64_t us = st_laterUs.exchange(0), e = st_laterEarly.exchange(0), gone = st_laterGone.exchange(0);
        Log("[prevonce] last refreshes moved to the frame's end %llu (%.2f ms each), run earlier for another refresh or menu %llu, character gone %llu",
            static_cast<unsigned long long>(n), us / 1000.0 / static_cast<double>(n), static_cast<unsigned long long>(e),
            static_cast<unsigned long long>(gone));
    }
    if (const uint64_t p = st_laterPicture.exchange(0))
        Log("[prevonce] last refreshes left where the game has them because the menus' background picture was there already %llu", static_cast<unsigned long long>(p));
    const uint64_t a = st_acts.exchange(0), h = st_held.exchange(0), k = st_kept.exchange(0), f = st_flushed.exchange(0), l = st_late.exchange(0);
    if (!a && !h && !f) return;
    Log("[prevonce] menu activations with a refresh left out %llu: left out %llu, the last one run %llu, held ones run early %llu (at the "
        "activation's end %llu)",
        static_cast<unsigned long long>(a), static_cast<unsigned long long>(h - f), static_cast<unsigned long long>(k),
        static_cast<unsigned long long>(f), static_cast<unsigned long long>(l));
}

// ---- self-test seams ----
void PreviewRefreshOnceTestSetup(void (*(*pick)(void*))(void*, uint8_t), void (*activated)(void*), void* fname)
{
    g = State{};
    g.installed = true;
    g.effect = 0x30;
    g.pick = pick;
    g.activated = activated;
    g.fname = reinterpret_cast<FNameFn>(fname);
}
void PreviewRefreshOnceTestRefresh(void* self, uint8_t flags, const void* stack) { RefreshHook(self, flags, static_cast<const uint8_t*>(stack)); }
void PreviewRefreshOnceTestActivate(void* shell) { ActivatedHook(shell); }
bool PreviewRefreshOnceTestDisarmed() { return g.disarmed; }
void PreviewRefreshOnceTestController(void* pc) { g.testPc = pc; }
bool PreviewRefreshOnceTestWaiting() { return g.later != nullptr; }
void PreviewRefreshOnceTestService(uint8_t* (*owner)(), uint8_t* (*service)(uint8_t*)) { g.owner = owner, g.service = service; }
void PreviewRefreshOnceTestOff()
{
    g = State{};
    g_mode.store(0), g_laterMode.store(0);
    st_later = st_laterEarly = st_laterGone = st_laterUs = st_laterPicture = 0;
    st_acts = st_held = st_kept = st_flushed = st_late = 0;
}

}  // namespace opf
