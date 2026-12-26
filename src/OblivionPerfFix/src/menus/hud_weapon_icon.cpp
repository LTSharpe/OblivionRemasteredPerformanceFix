// HudWeaponIconFix: after loading a save with a weapon equipped, the HUD's weapon slot shows that weapon, not the fist.
// A bug of the game itself (also without this mod).
// Found and fixed by luisAzcuaga (pull request #102, issue #101); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// The old engine tells the new HUD which weapon icon to show with a message, "Set_New_Weapon_Status" (the icon's path
// and a status number): HUDMainMenu builds it and hands it to a queue, and a handler on Unreal's side later looks the
// icon up and sets it on the HUD's view model (WeaponIcon, WeaponStatus). When a save is loaded the old engine rebuilds
// the player's body: it takes the weapon off (message: Icons\Weapons\HandToHand.dds) and puts it on again about 15 ms
// later (message: the weapon's icon). Measured by luisAzcuaga on build 19115871 with a bow equipped, outdoors in a city, on every
// load: the two handlers do not run in the order the messages were sent. The weapon's handler runs about 30 ms after
// it was sent, the fist's about 1.3 s after it was sent, so the fist is applied last and stays in the HUD until the
// player unequips and equips the weapon. The ammunition count next to it comes with another message and is right.
// My own test did not show the fist after a load (the bow every time, also with the key at 0).
//
// The fix remembers the newest message the old engine sent (path and status) and, where the handler sets the icon,
// drops a message that differs from the newest one when the newest one was already applied: that message is older and
// arrived late. Everything else is applied as the game does: the newest message, and an older message that arrives
// before the newest one (the normal order). So the HUD ends with the icon the old engine sent last, which is what the
// game shows whenever its messages arrive in order.
//
// Three calls are redirected: HUDMainMenu's call that queues the message (to note path and status, then the game's
// function), and the handler's two setter calls (icon, status). The handler still releases its message as before. With
// the key at 0 every message is applied as the game does (the newest one is still noted, so switching on is clean).
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// HUDMainMenu, where it queues the message (rbp-41h: the path, a std::string; r13d: the status):
//   44 89 6C 24 30          mov [rsp+30h],r13d         ; status
//   48 8D 45 BF             lea rax,[rbp-41h]
//   48 89 44 24 28          mov [rsp+28h],rax          ; path
//   48 8D 05 xx xx xx xx    lea rax,[handler]
//   48 89 44 24 20          mov [rsp+20h],rax
//   4C 8D 0D xx xx xx xx    lea r9,["Set_New_Weapon_Status"]
//   44 8B C3                mov r8d,ebx
//   49 8B 57 10             mov rdx,[r15+10h]
//   E8 xx xx xx xx          call queue                 <- redirected
constexpr char kSend[] =
    "44 89 6C 24 30 48 8D 45 ?? 48 89 44 24 28 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 0D ?? ?? ?? ?? 44 8B C3 49 8B 57 10 E8 ?? ?? ?? ??";
constexpr size_t kSendHandlerLea = 14, kSendNameLea = 26, kSendCall = 40;
constexpr char kMessageName[] = "Set_New_Weapon_Status";

// The handler (view model in rdi, the looked-up icon in rsi, the path in rbx, the status in ebp):
//   48 89 5C 24 20 55 56 57 48 83 EC 40    prologue
//   41 8B E8                               mov ebp,r8d        ; status
//   48 8B DA                               mov rbx,rdx        ; path
//   ...
//   48 8B D6             mov rdx,rsi
//   48 8B CF             mov rcx,rdi
//   E8 xx xx xx xx       call SetWeaponIcon      <- redirected
//   8B D5                mov edx,ebp
//   48 8B CF             mov rcx,rdi
//   E8 xx xx xx xx       call SetWeaponStatus    <- redirected
constexpr uint8_t kHandlerHead[] = {0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x41, 0x8B, 0xE8, 0x48, 0x8B, 0xDA};
constexpr char kSetters[] = "48 8B D6 48 8B CF E8 ?? ?? ?? ?? 8B D5 48 8B CF E8 ?? ?? ?? ??";
constexpr size_t kSettersIconCall = 6, kSettersStatusCall = 16, kHandlerSearch = 0x120;
// SetWeaponIcon: sub rsp,38h; cmp [rcx+d32],rdx      SetWeaponStatus: sub rsp,38h; cmp [rcx+d32],edx
constexpr uint8_t kSetIconHead[] = {0x48, 0x83, 0xEC, 0x38, 0x48, 0x39, 0x91};
constexpr uint8_t kSetStatusHead[] = {0x48, 0x83, 0xEC, 0x38, 0x39, 0x91};

struct StdString {  // MSVC std::string
    union {
        char buf[16];
        const char* ptr;
    };
    size_t size, cap;
};
using SendFn = void* (*)(void* queue, void* entry, uint32_t id, const char* name, void* handler, StdString* path, int status);
using SetIconFn = void (*)(void* viewModel, void* icon);
using SetStatusFn = void (*)(void* viewModel, int status);

constexpr size_t kMaxPath = 255;
struct Newest {
    bool known = false;      // a message was sent since the game started (and its path fits)
    bool applied = false;    // a handler with the newest message's content has run
    size_t len = 0;
    int status = 0;
    char text[kMaxPath + 1] = {};
};

struct State {
    uint8_t* stub = nullptr;
    uint8_t* sendCall = nullptr;
    uint8_t* iconCall = nullptr;
    uint8_t* statusCall = nullptr;
    SendFn send = nullptr;
    SetIconFn setIcon = nullptr;
    SetStatusFn setStatus = nullptr;
};
State s;
SRWLOCK g_lock = SRWLOCK_INIT;
Newest g_newest;  // under g_lock (written by the old engine's thread, read by the handler's)
std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_sent{0}, g_applied{0}, g_late{0}, g_early{0};
uint64_t g_sentLogged = 0, g_appliedLogged = 0, g_lateLogged = 0, g_earlyLogged = 0;
thread_local bool t_dropped = false;  // the handler's icon call dropped its message: its status call is dropped too

bool Fail(const char* why)
{
    Log("[hudweapon] %s: HudWeaponIconFix not installed", why);
    return false;
}

bool Text(const StdString* str, const char** text, size_t* len)
{
    if (!str || str->size > str->cap || str->size > kMaxPath) return false;
    *text = str->cap >= 16 ? str->ptr : str->buf;
    *len = str->size;
    return *text != nullptr;
}

void Note(const StdString* path, int status)
{
    const char* text = nullptr;
    size_t len = 0;
    const bool ok = Text(path, &text, &len);
    AcquireSRWLockExclusive(&g_lock);
    g_newest.known = ok;
    g_newest.applied = false;
    g_newest.status = status;
    g_newest.len = ok ? len : 0;
    if (ok) memcpy(g_newest.text, text, len);
    ReleaseSRWLockExclusive(&g_lock);
    g_sent.fetch_add(1, std::memory_order_relaxed);
}

// Whether the handler applies this message.
bool Decide(const StdString* path, int status)
{
    const char* text = nullptr;
    size_t len = 0;
    const bool ok = Text(path, &text, &len);
    bool apply = true, late = false, early = false;
    AcquireSRWLockExclusive(&g_lock);
    if (g_newest.known && ok) {
        if (len == g_newest.len && status == g_newest.status && memcmp(text, g_newest.text, len) == 0) g_newest.applied = true;
        else if (g_newest.applied) late = true;  // older than a message that was already applied
        else early = true;                       // older, but the newest one is still on its way: the game's order
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (late && g_on.load(std::memory_order_relaxed)) apply = false;
    if (!apply) g_late.fetch_add(1, std::memory_order_relaxed);
    else {
        g_applied.fetch_add(1, std::memory_order_relaxed);
        if (early) g_early.fetch_add(1, std::memory_order_relaxed);
    }
    return apply;
}

void* SendHook(void* queue, void* entry, uint32_t id, const char* name, void* handler, StdString* path, int status)
{
    Note(path, status);  // before the game's function: it takes the path over
    return s.send(queue, entry, id, name, handler, path, status);
}

// In place of the handler's SetWeaponIcon call; the stub adds the handler's path (rbx) and status (ebp).
void IconHook(void* viewModel, void* icon, const StdString* path, int status)
{
    t_dropped = !Decide(path, status);
    if (!t_dropped) s.setIcon(viewModel, icon);
}

// In place of the handler's SetWeaponStatus call, which follows the icon call.
void StatusHook(void* viewModel, int status)
{
    const bool dropped = t_dropped;
    t_dropped = false;
    if (!dropped) s.setStatus(viewModel, status);
}

// The stubs, 64 bytes: +0 send, +16 icon, +40 status.
constexpr uint8_t kStubCode[64] = {
    0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,              // +0   jmp [rip+0]     (SendHook, the slot at +6)
    0, 0, 0, 0, 0, 0, 0, 0, 0xCC, 0xCC,
    0x4C, 0x8B, 0xC3,                                // +16  mov r8,rbx      (the handler's path)
    0x44, 0x8B, 0xCD,                                //      mov r9d,ebp     (its status)
    0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,              // +22  jmp [rip+0]     (IconHook, the slot at +28)
    0, 0, 0, 0, 0, 0, 0, 0, 0xCC, 0xCC, 0xCC, 0xCC,
    0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,              // +40  jmp [rip+0]     (StatusHook, the slot at +46)
    0, 0, 0, 0, 0, 0, 0, 0, 0xCC, 0xCC,
    0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
};
constexpr size_t kStubSend = 0, kStubSendSlot = 6, kStubIcon = 16, kStubIconSlot = 28, kStubStatus = 40, kStubStatusSlot = 46;

bool CallTo(uint8_t* call, const uint8_t* target)
{
    const int64_t rel = target - (call + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) return false;
    uint8_t patch[5] = {0xE8, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    return WriteCode(call, patch);
}

}  // namespace

bool HudWeaponIconDiscover(const GameModule& game, HudWeaponIconSites* out, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    uint8_t* send = nullptr;
    int found = 0;
    for (uint8_t* hit : FindAll(game.text, ParsePattern(kSend))) {
        const uint8_t* const name = RipTarget(hit + kSendNameLea, 3, 7);
        if (!game.rdata.Contains(name) || !game.rdata.Contains(name + sizeof kMessageName - 1)) continue;
        if (memcmp(name, kMessageName, sizeof kMessageName) != 0) continue;
        send = hit;
        ++found;
    }
    if (found != 1) {
        *why = found ? "more than one place queues the weapon icon message" : "the place that queues the weapon icon message was not found";
        return false;
    }
    uint8_t* const handler = RipTarget(send + kSendHandlerLea, 3, 7);
    if (!game.text.Contains(handler) || !game.text.Contains(handler + kHandlerSearch) ||
        memcmp(handler, kHandlerHead, sizeof kHandlerHead) != 0) {
        *why = "the weapon icon message's handler does not start as known";
        return false;
    }
    const Pattern setters = ParsePattern(kSetters);
    uint8_t* at = nullptr;
    int n = 0;
    for (uint8_t* p = handler + sizeof kHandlerHead; p + 21 <= handler + kHandlerSearch; ++p) {
        if (MatchesAt(p, setters)) {
            at = p;
            ++n;
        }
    }
    if (n != 1) {
        *why = "the handler's two setter calls were not found once";
        return false;
    }
    uint8_t* const queue = RipTarget(send + kSendCall, 1, 5);
    uint8_t* const setIcon = RipTarget(at + kSettersIconCall, 1, 5);
    uint8_t* const setStatus = RipTarget(at + kSettersStatusCall, 1, 5);
    if (!game.text.Contains(queue) || !game.text.Contains(setIcon) || !game.text.Contains(setStatus) ||
        !game.text.Contains(setIcon + sizeof kSetIconHead) || !game.text.Contains(setStatus + sizeof kSetStatusHead)) {
        *why = "a call of the weapon icon message leaves the game's code";
        return false;
    }
    if (memcmp(setIcon, kSetIconHead, sizeof kSetIconHead) != 0 || memcmp(setStatus, kSetStatusHead, sizeof kSetStatusHead) != 0) {
        *why = "the view model's weapon icon setters do not start as known";
        return false;
    }
    out->sendCall = send + kSendCall;
    out->handler = handler;
    out->iconCall = at + kSettersIconCall;
    out->statusCall = at + kSettersStatusCall;
    out->queue = queue;
    out->setIcon = setIcon;
    out->setStatus = setStatus;
    return true;
}

bool ApplyHudWeaponIconFix()
{
    if (s.stub) {
        Log("[hudweapon] already installed");
        return true;
    }
    const GameModule& game = Game();
    HudWeaponIconSites x{};
    const char* why = "";
    if (!HudWeaponIconDiscover(game, &x, &why)) return Fail(why);
    uint8_t* const stub = AllocNearGame(sizeof kStubCode);
    if (!stub) return Fail("no memory near the game's code");
    memcpy(stub, kStubCode, sizeof kStubCode);
    void* const hooks[3] = {reinterpret_cast<void*>(&SendHook), reinterpret_cast<void*>(&IconHook), reinterpret_cast<void*>(&StatusHook)};
    memcpy(stub + kStubSendSlot, &hooks[0], 8);
    memcpy(stub + kStubIconSlot, &hooks[1], 8);
    memcpy(stub + kStubStatusSlot, &hooks[2], 8);
    DWORD old;
    if (!VirtualProtect(stub, sizeof kStubCode, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, sizeof kStubCode);
    s.send = reinterpret_cast<SendFn>(x.queue);
    s.setIcon = reinterpret_cast<SetIconFn>(x.setIcon);
    s.setStatus = reinterpret_cast<SetStatusFn>(x.setStatus);
    // The handler's two calls first (a pair: both or none), then the sender's.
    if (!CallTo(x.iconCall, stub + kStubIcon)) {
        FreeOwnCode(stub);
        return Fail("could not write the handler's icon call");
    }
    if (!CallTo(x.statusCall, stub + kStubStatus)) {
        CallTo(x.iconCall, x.setIcon);
        FreeOwnCode(stub);
        return Fail("could not write the handler's status call");
    }
    if (!CallTo(x.sendCall, stub + kStubSend)) {
        CallTo(x.iconCall, x.setIcon);
        CallTo(x.statusCall, x.setStatus);
        FreeOwnCode(stub);
        return Fail("could not write the sender's call");
    }
    s.sendCall = x.sendCall;
    s.iconCall = x.iconCall;
    s.statusCall = x.statusCall;
    s.stub = stub;
    Log("[hudweapon] the HUD's weapon icon message is queued at exe+0x%llX and applied at exe+0x%llX: a message that arrives "
        "after a newer one was applied is dropped (the fist icon after loading with a weapon equipped): fix installed",
        static_cast<unsigned long long>(x.sendCall - game.base), static_cast<unsigned long long>(x.iconCall - game.base));
    return true;
}

void SetHudWeaponIconFixEnabled(bool enabled)
{
    if (!s.stub) return;
    if (g_on.exchange(enabled) != enabled) Log("[hudweapon] HudWeaponIconFix %s", enabled ? "on" : "off (every message is applied as the game does)");
}

void LogHudWeaponIconFixStats()
{
    if (!s.stub) return;
    const uint64_t sent = g_sent.load(), applied = g_applied.load(), late = g_late.load(), early = g_early.load();
    if (late == g_lateLogged && early == g_earlyLogged && (sent == g_sentLogged || late == 0)) {
        g_sentLogged = sent;
        g_appliedLogged = applied;
        return;  // a line only when a message was dropped or arrived out of order since the last one
    }
    Log("[hudweapon] weapon icon messages: %llu sent, %llu applied (%llu of them older ones that arrived before the newest), "
        "%llu dropped (older, arrived after the newest was applied)",
        static_cast<unsigned long long>(sent), static_cast<unsigned long long>(applied), static_cast<unsigned long long>(early),
        static_cast<unsigned long long>(late));
    g_sentLogged = sent;
    g_appliedLogged = applied;
    g_lateLogged = late;
    g_earlyLogged = early;
}

bool HudWeaponIconFixInfo(HudWeaponIconInfo* out)
{
    if (!s.stub) return false;
    out->sendCall = s.sendCall;
    out->iconCall = s.iconCall;
    out->statusCall = s.statusCall;
    out->stub = s.stub;
    out->sendHook = reinterpret_cast<void*>(&SendHook);
    out->iconHook = reinterpret_cast<void*>(&IconHook);
    out->statusHook = reinterpret_cast<void*>(&StatusHook);
    out->enabled = g_on.load();
    out->sent = g_sent.load();
    out->applied = g_applied.load();
    out->late = g_late.load();
    out->early = g_early.load();
    return true;
}

void HudWeaponIconTestOriginals(void* fakeQueue, void* fakeSetIcon, void* fakeSetStatus)
{
    static State saved;
    static bool have = false;
    if (fakeQueue) {
        if (!have) {
            saved = s;
            have = true;
        }
        s.send = reinterpret_cast<SendFn>(fakeQueue);
        s.setIcon = reinterpret_cast<SetIconFn>(fakeSetIcon);
        s.setStatus = reinterpret_cast<SetStatusFn>(fakeSetStatus);
    } else if (have) {
        s.send = saved.send;
        s.setIcon = saved.setIcon;
        s.setStatus = saved.setStatus;
        have = false;
    }
    AcquireSRWLockExclusive(&g_lock);
    g_newest = Newest{};
    ReleaseSRWLockExclusive(&g_lock);
    t_dropped = false;
}

namespace {
StdString TestString(const char* path)
{
    StdString str{};
    str.size = strlen(path);
    if (str.size < 16) {
        memcpy(str.buf, path, str.size + 1);
        str.cap = 15;
    } else {
        str.ptr = path;
        str.cap = str.size;
    }
    return str;
}
}  // namespace

void HudWeaponIconTestSend(const char* path, int status)
{
    StdString str = TestString(path);
    SendHook(nullptr, nullptr, 0, kMessageName, nullptr, &str, status);
}

void HudWeaponIconTestHandle(const char* path, int status)
{
    const StdString str = TestString(path);
    IconHook(nullptr, nullptr, &str, status);
    StatusHook(nullptr, status);
}

}  // namespace opf
