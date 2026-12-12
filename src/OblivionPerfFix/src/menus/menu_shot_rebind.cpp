// MenuShotRebindFix (worker shotlistener 2026-12-11, findings "shotlistener", S-051; a game bug fix, also without the mod):
// the menus' screenshot service is never left bound twice to the engine's screenshot delegate.
//
// The game bug (build 19115871 addresses): a menu backdrop's RequestCapture (exe+0x492A120) ends in the screenshot
// service's request (exe+0x48CA6F0). With no capture pending (+0x388 clear) the request sets +0x388, binds the service's
// callback (exe+0x48C2AF0) on UGameViewportClient's ScreenshotCapturedDelegate (exe+0x8E50A28; the UObject AddUObject call
// at +0x7A) and stores that binding's handle in +0x3A8; a request while one is pending only waits for it (or re-serves the
// cached picture). The callback removes the handle in +0x3A8 from the engine delegate, stores W/H, copies the picture into
// its cache (+0x398) and calls its handlers. The only other place that clears +0x388 is SetInputMode's game-input branch
// (exe+0x48CE950 at +0x348: +0x388 cleared and the cache emptied), which leaves a pending binding bound. Opening a
// container runs RequestCapture, SetInputMode (game branch), RequestCapture again in one frame (p1211b 19:38:50, our
// 11-23 and 12-03 plays): the second request binds again and overwrites +0x3A8, so the first binding is never removed. It
// stays for the session (one more per container opened) and every later screenshot, a menu's or a save's, calls the
// service once more: the 33 MB picture copied into the cache again (about 3 ms at 4K on the game thread) and its handlers'
// delegate called again. GpuMenuShot and SaveThumbnailAsync then see an unknown listener set and leave every later menu
// backdrop and save thumbnail to the game's synchronous read-back (about +45 ms per menu open at 4K).
//
// The fix: the request's AddUObject call is redirected. Before the game's AddUObject, the binding whose handle the request is
// about to overwrite (+0x3A8) and any earlier service binding this hook saw orphaned while the key was off are removed from
// the engine delegate with the game's own Remove (the one the callback uses; a handle no longer bound is a no-op). Then the
// game's AddUObject, as before. Not inside a broadcast of that delegate (its lock count +0x14 not 0): nothing removed then.
// Equivalence: such a binding can only ever run the service callback again at a later screenshot, in the same broadcast as
// the current binding (both bound to the same object). Whichever of the two runs first does the work (Remove of +0x3A8,
// W/H, the picture copied into the cache, the handlers called); the other repeats it with the same arguments: the same
// W/H, the same bytes into the same cache, its handlers' delegate called again, where the backdrop handlers have already
// unbound themselves and a leftover save binding only rewrites what it wrote (SaveThumbLeftoverFix removes those). A
// screenshot with no current binding (a save's) would copy the save's picture into the closed cache, which nothing reads
// until a new request binds and the next screenshot overwrites it, except a second request in the same frame before
// that screenshot, which would then show the save's picture as the backdrop (only possible because of the leftover).
// Removals and compaction order the invocation list as the game's own Remove does. Start-up only (hook), then live 0/1.
#include "common.h"

#include <atomic>
#include <cstring>
#include <mutex>

namespace opf {
namespace {

// The service's request (exe+0x48CA6F0), whole up to the stored handle: cmp byte [rcx+388h],0 / je / cmp dword [rcx+3A0h],0
// / je / (cached: the handlers' broadcast, tail jump at +0x3B) / the method pointer lea at +0x48 (the callback) / mov byte
// [rcx+388h],1 (+0x63) / mov r8,rbx (the service) / lea rcx,[engine delegate] (+0x6D) / call AddUObject (+0x7A) / mov
// rcx,[rax] / mov [rbx+3A8h],rcx.
constexpr char kRequest[] =
    "40 53 48 83 EC 30 80 B9 88 03 00 00 00 48 8B D9 74 ?? 83 B9 A0 03 00 00 00 74 ?? 44 8B 83 90 03 00 00 4C 8D 89 98 03 00 "
    "00 8B 93 8C 03 00 00 48 81 C1 70 03 00 00 48 83 C4 30 5B E9 ?? ?? ?? ?? C7 44 24 28 00 00 00 00 48 8D 05 ?? ?? ?? ?? 48 89 "
    "44 24 20 4C 8D 4C 24 20 0F 28 44 24 20 48 8D 54 24 40 C6 81 88 03 00 00 01 4C 8B C3 48 8D 0D ?? ?? ?? ?? 66 0F 7F 44 24 20 "
    "E8 ?? ?? ?? ?? 48 8B 08 48 89 8B A8 03 00 00";
constexpr size_t kRequestAnchor = 0x63;  // mov byte [rcx+388h],1 (rarer first byte than the 40 prologue)
constexpr size_t kRqMethodLea = 0x48, kRqDelegateLea = 0x6D, kRqAddCall = 0x7A;
// The service's callback (exe+0x48C2AF0) up to its Remove: mov rdx,[rcx+3A8h] / test / jz / lea rcx,[engine delegate] (+0x31)
// / call Remove (+0x38).
constexpr char kCallbackHead[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 8B EA 4D 8B F1 48 8B 91 A8 03 00 00 41 8B F0 "
    "48 8B F9 48 85 D2 74 0C 48 8D 0D ?? ?? ?? ?? E8";
constexpr size_t kCbDelegateLea = 0x31, kCbRemoveCall = 0x38;
constexpr size_t kSvcHandle = 0x3A8, kDelegateLock = 0x14;
constexpr int kMaxNoted = 16;

using AddFn = uint64_t* (*)(void* delegate, uint64_t* outHandle, void* object, void* method);
using RemoveFn = bool (*)(void* delegate, uint64_t handle);

AddFn g_add = nullptr;
RemoveFn g_remove = nullptr;
uint8_t* g_engineDelegate = nullptr;
bool g_installed = false;
std::atomic<bool> g_on{false};
std::mutex g_lock;
uint64_t g_noted[kMaxNoted] = {};  // service bindings made by the request while off (handles), oldest first
int g_notedCount = 0;
bool g_firstLogged = false;
std::atomic<uint64_t> s_binds{0}, s_removed{0}, s_locked{0};

uint8_t* FindRequest(const Section& text, int* count)
{
    const Pattern full = ParsePattern(kRequest);
    Pattern tail;
    tail.bytes.assign(full.bytes.begin() + kRequestAnchor, full.bytes.end());
    tail.care.assign(full.care.begin() + kRequestAnchor, full.care.end());
    uint8_t* hit = nullptr;
    *count = 0;
    for (uint8_t* h : FindAll(text, tail))
        if (h - kRequestAnchor >= text.begin && MatchesAt(h - kRequestAnchor, full)) { hit = h - kRequestAnchor; ++*count; }
    return *count == 1 ? hit : nullptr;
}

uint8_t* JumpThunk(void* target)
{
    uint8_t* const region = AllocNearGame(16);
    if (!region) return nullptr;
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(region, jmpAbs, sizeof jmpAbs);
    memcpy(region + sizeof jmpAbs, &target, sizeof target);
    DWORD old;
    VirtualProtect(region, 16, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 16);
    return region;
}

bool RedirectSite(uint8_t* call, uint8_t* thunk)
{
    const int64_t rel = thunk - (call + 5);
    if (call[0] != 0xE8 || rel != static_cast<int32_t>(rel)) return false;
    const int32_t rel32 = static_cast<int32_t>(rel);
    return WriteCode(call + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&rel32), 4));
}

// The request's AddUObject (game thread, as the game calls it).
uint64_t* AddHook(void* delegate, uint64_t* outHandle, void* object, void* method)
{
    if (delegate == g_engineDelegate && object) {
        const uint64_t previous = *reinterpret_cast<const uint64_t*>(static_cast<uint8_t*>(object) + kSvcHandle);
        const bool locked = *reinterpret_cast<const int32_t*>(static_cast<uint8_t*>(delegate) + kDelegateLock) != 0;
        std::lock_guard<std::mutex> lk(g_lock);
        if (g_on.load(std::memory_order_relaxed) && !locked) {
            // The binding this request orphans, then those noted while off (removed ones return false: no-op).
            int removed = 0;
            uint64_t first = 0;
            if (previous && g_remove(delegate, previous)) { ++removed; first = previous; }
            for (int i = 0; i < g_notedCount; ++i)
                if (g_noted[i] != previous && g_remove(delegate, g_noted[i])) { ++removed; if (!first) first = g_noted[i]; }
            g_notedCount = 0;
            if (removed) {
                s_removed.fetch_add(static_cast<uint64_t>(removed), std::memory_order_relaxed);
                if (!g_firstLogged) {
                    g_firstLogged = true;
                    Log("[shotrebind] the screenshot service was about to be bound a second time (a capture still pending, e.g. a "
                        "container opening): %d earlier binding(s) removed first (handle %llx), as the service would have when called",
                        removed, static_cast<unsigned long long>(first));
                }
            }
        } else {
            if (locked) s_locked.fetch_add(1, std::memory_order_relaxed);
            // Off (or inside a broadcast): remember the binding the request is about to orphan, for when the key is on.
            if (previous) {
                bool known = false;
                for (int i = 0; i < g_notedCount; ++i) known |= g_noted[i] == previous;
                if (!known) {
                    if (g_notedCount == kMaxNoted) {
                        memmove(g_noted, g_noted + 1, sizeof(uint64_t) * (kMaxNoted - 1));
                        --g_notedCount;
                    }
                    g_noted[g_notedCount++] = previous;
                }
            }
        }
        s_binds.fetch_add(1, std::memory_order_relaxed);
    }
    return g_add(delegate, outHandle, object, method);
}

}  // namespace

// Sites on the running game or a mapped exe (self-test). nullptr = all found.
const char* MenuShotRebindDiscover(const GameModule& game, MenuShotRebindSites* out)
{
    int n = 0;
    uint8_t* const request = FindRequest(game.text, &n);
    if (!request) return n ? "the screenshot service's request (more than one match)" : "the screenshot service's request";
    uint8_t* const callback = RipTarget(request + kRqMethodLea, 3, 7);
    uint8_t* const engine = RipTarget(request + kRqDelegateLea, 3, 7);
    uint8_t* const addCall = request + kRqAddCall;
    uint8_t* const add = RipTarget(addCall, 1, 5);
    if (!game.text.Contains(callback) || !MatchesAt(callback, ParsePattern(kCallbackHead))) return "the screenshot service's callback";
    if (!game.data.Contains(engine) || RipTarget(callback + kCbDelegateLea, 3, 7) != engine) return "the engine screenshot delegate";
    uint8_t* const removeCall = callback + kCbRemoveCall;
    uint8_t* const remove = RipTarget(removeCall, 1, 5);
    if (addCall[0] != 0xE8 || !game.text.Contains(add) || removeCall[0] != 0xE8 || !game.text.Contains(remove))
        return "the request's AddUObject or the callback's Remove";
    if (out) {
        out->request = request;
        out->addCall = addCall;
        out->callback = callback;
        out->remove = remove;
        out->engineDelegate = engine;
    }
    return nullptr;
}

bool InstallMenuShotRebindFix(bool beforeGameCode)
{
    if (g_installed) return true;
    if (!beforeGameCode) { Log("[shotrebind] can only be installed at start-up (loaded late here), not installed"); return false; }
    const GameModule& game = Game();
    MenuShotRebindSites s{};
    if (const char* why = MenuShotRebindDiscover(game, &s)) {
        Log("[shotrebind] %s not found: MenuShotRebindFix not installed (the game's double binding stays)", why);
        return false;
    }
    g_add = reinterpret_cast<AddFn>(RipTarget(s.addCall, 1, 5));
    g_remove = reinterpret_cast<RemoveFn>(s.remove);
    g_engineDelegate = s.engineDelegate;
    uint8_t* const thunk = JumpThunk(reinterpret_cast<void*>(&AddHook));
    if (!thunk) { Log("[shotrebind] no memory near the game's code: MenuShotRebindFix not installed"); return false; }
    if (!RedirectSite(s.addCall, thunk)) {
        Log("[shotrebind] the request's AddUObject call could not be redirected: MenuShotRebindFix not installed");
        return false;
    }
    g_installed = true;
    Log("[shotrebind] screenshot service request exe+0x%X (AddUObject call exe+0x%X), callback exe+0x%X (Remove exe+0x%X), "
        "engine delegate exe+0x%X: installed", static_cast<unsigned>(s.request - game.base), static_cast<unsigned>(s.addCall - game.base),
        static_cast<unsigned>(s.callback - game.base), static_cast<unsigned>(s.remove - game.base),
        static_cast<unsigned>(s.engineDelegate - game.base));
    return true;
}

void SetMenuShotRebindFix(bool on)
{
    if (!g_installed) return;
    if (g_on.exchange(on) != on)
        Log("[shotrebind] MenuShotRebindFix %s", on ? "on: the menus' screenshot service is never left bound twice to the engine's screenshot"
                                                   : "off: a pending binding the next request overwrites stays for the session, as in the game");
}

void LogMenuShotRebindStats()
{
    if (!g_installed) return;
    const uint64_t b = s_binds.exchange(0), r = s_removed.exchange(0), l = s_locked.exchange(0);
    if (r || l)
        Log("[shotrebind] since last report: %llu service bindings made, %llu orphaned earlier binding(s) removed%s",
            static_cast<unsigned long long>(b), static_cast<unsigned long long>(r),
            l ? " (some requests came inside a screenshot broadcast: left for the next request)" : "");
}

// Self-test: the hook with fake game functions (nothing installed). setup: the game's AddUObject / Remove stand-ins, the
// engine delegate and the switch; clears the noted handles.
void MenuShotRebindTestSetup(void* add, void* remove, void* engineDelegate, bool on)
{
    std::lock_guard<std::mutex> lk(g_lock);
    g_add = reinterpret_cast<AddFn>(add);
    g_remove = reinterpret_cast<RemoveFn>(remove);
    g_engineDelegate = static_cast<uint8_t*>(engineDelegate);
    g_on.store(on);
    g_notedCount = 0;
}
void MenuShotRebindTestSwitch(bool on) { g_on.store(on); }
uint64_t* MenuShotRebindTestAdd(void* delegate, uint64_t* out, void* object, void* method) { return AddHook(delegate, out, object, method); }
int MenuShotRebindTestNoted()
{
    std::lock_guard<std::mutex> lk(g_lock);
    return g_notedCount;
}

}  // namespace opf
