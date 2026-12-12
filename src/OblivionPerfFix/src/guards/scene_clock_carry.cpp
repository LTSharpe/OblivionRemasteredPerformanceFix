// SceneClockCarry: doors and other old-engine world animations stop after very long play (game bug, GitHub #66, S-116).
//
// The old engine drives its world scene graph with one float32 clock (build 19115871: exe+0x9480A44). Every frame its world
// update (exe+0x66B1D50) does `T = T + dt` (one of two identical sites, exe+0x66B1D98 / exe+0x66B1DE4, on its two branches)
// and then updates the world root at T. T is saved with the game (the TES block's last float: read at exe+0x66AD694, written
// at exe+0x66B009D), so it grows over the character's whole in-world life. dt is whole milliseconds of GetTickCount (15/16 ms
// per system tick, 1 ms when the tick has not moved, at most 166 ms). A float near T can only change in steps of its ulp, and
// a dt below half an ulp is rounded away: from T >= 2^19 s (145.6 h) every frame under ~31 ms is lost and the clock stands
// still at any frame rate above ~32 fps; 2^18..2^19 s it runs 1.25x fast at 60+ fps (15 ms rounds to 0, 16 ms to 31.25 ms).
// A door's open/close is a NiControllerSequence on that clock; with T frozen the sequence never ends and the door refuses the
// next activation until a loading screen (one long frame) moves T. Reported in #66 (credit: Shevvv); stock game.
//
// The fix: both add sites call a stub that keeps the clock's true value in a double D beside T. If T is not the float the
// stub last wrote (a load, the game's reset, a value written by anyone else), D is taken from T; then D += dt and
// T = (float)D, so T stays within half a float step of the exact sum and every frame's dt counts. Below T = 2^17 s (36.4 h)
// the stub runs the game's own add (bit-identical); NaN takes the game's add too. Off (live) = the game's add everywhere.
// Nothing else changes: the same float clock, the same readers, no save-format change (T is saved as before).
// Each site becomes `call stub` + 16 bytes of nops; the stub is a leaf (no stack use but its return address), so a stack
// walk from inside it goes back through the world update as it would from the game's add.
#include "common.h"

#include <atomic>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// movss xmm1,[T]; addss xmm1,xmm8; movss [T],xmm1 (21 bytes; both rel32 name the same global)
constexpr const char* kSite = "F3 0F 10 0D ?? ?? ?? ?? F3 41 0F 58 C8 F3 0F 11 0D ?? ?? ?? ??";
constexpr size_t kSiteLen = 21;
// The TES block's save write and load read of T: mov r8d,4; lea rdx,[T]; call (the byte writer / reader)
constexpr const char* kSaveLoad = "41 B8 04 00 00 00 48 8D 15 ?? ?? ?? ?? E8";
constexpr size_t kStubLen = 131;
constexpr float kFrom = 131072.0f;  // 2^17 s: below it the game's own add

struct Data {
    uint8_t on;
    uint8_t pad[7];
    double d;          // +8: the clock in double precision
    float last;        // +16: the float the stub wrote last
    float from;        // +20: 2^17
    uint64_t carried;  // +24: frames advanced by the carry
    uint64_t resyncs;  // +32: D taken from T
};
static_assert(offsetof(Data, d) == 8 && offsetof(Data, last) == 16 && offsetof(Data, from) == 20 && offsetof(Data, carried) == 24 &&
              offsetof(Data, resyncs) == 32);

struct State {
    uint8_t* sites[2] = {};
    uint8_t* stub = nullptr;
    float* t = nullptr;
    Data* data = nullptr;
    bool installed = false;
} s;
uint64_t g_loggedResyncs = 0;

bool Fail(const char* why)
{
    Log("[sceneclock] %s: SceneClockCarry not installed", why);
    return false;
}

void Put32(uint8_t* p, int32_t v) { memcpy(p, &v, 4); }
int32_t Rel(const uint8_t* from, const uint8_t* to) { return static_cast<int32_t>(to - from); }

}  // namespace

size_t SceneClockCarryBuildStub(uint8_t* c, void* dataPtr, float* t)
{
    Data* const data = static_cast<Data*>(dataPtr);
    const uint8_t* const T = reinterpret_cast<const uint8_t*>(t);
    const uint8_t* const on = &data->on;
    const uint8_t* const d = reinterpret_cast<const uint8_t*>(&data->d);
    const uint8_t* const last = reinterpret_cast<const uint8_t*>(&data->last);
    const uint8_t* const from = reinterpret_cast<const uint8_t*>(&data->from);
    const uint8_t* const carried = reinterpret_cast<const uint8_t*>(&data->carried);
    const uint8_t* const resyncs = reinterpret_cast<const uint8_t*>(&data->resyncs);
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    auto rip = [&](const uint8_t* to, size_t after) { Put32(c + n, Rel(c + n + 4 + after, to)); n += 4; };
    b({0xF3, 0x0F, 0x10, 0x0D}); rip(T, 0);              // 0: movss xmm1,[T]           (the game's load)
    b({0x80, 0x3D}); rip(on, 1); b({0x00});              // 8: cmp byte [on],0
    b({0x74, 117 - 17});                                 // 15: je stock
    b({0x0F, 0x2E, 0x0D}); rip(from, 0);                 // 17: ucomiss xmm1,[2^17]
    b({0x72, 117 - 26});                                 // 24: jb stock (also NaN: unordered sets CF)
    b({0x0F, 0x2E, 0x0D}); rip(last, 0);                 // 26: ucomiss xmm1,[last]
    b({0x75, 37 - 35});                                  // 33: jne resync
    b({0x7B, 60 - 37});                                  // 35: jnp carry
    b({0xF3, 0x0F, 0x5A, 0x0D}); rip(T, 0);              // 37: resync: cvtss2sd xmm1,[T]
    b({0xF2, 0x0F, 0x11, 0x0D}); rip(d, 0);              // 45: movsd [d],xmm1
    b({0x48, 0xFF, 0x05}); rip(resyncs, 0);              // 53: inc qword [resyncs]
    b({0xF3, 0x41, 0x0F, 0x5A, 0xC8});                   // 60: carry: cvtss2sd xmm1,xmm8   (dt, exact)
    b({0xF2, 0x0F, 0x58, 0x0D}); rip(d, 0);              // 65: addsd xmm1,[d]
    b({0xF2, 0x0F, 0x11, 0x0D}); rip(d, 0);              // 73: movsd [d],xmm1
    b({0xF2, 0x0F, 0x5A, 0xC9});                         // 81: cvtsd2ss xmm1,xmm1      (nearest)
    b({0xF3, 0x0F, 0x11, 0x0D}); rip(last, 0);           // 85: movss [last],xmm1
    b({0xF3, 0x0F, 0x11, 0x0D}); rip(T, 0);              // 93: movss [T],xmm1
    b({0xF3, 0x0F, 0x10, 0x0D}); rip(T, 0);              // 101: movss xmm1,[T]         (upper lanes zero, as the game's)
    b({0x48, 0xFF, 0x05}); rip(carried, 0);              // 109: inc qword [carried]
    b({0xC3});                                           // 116: ret
    b({0xF3, 0x41, 0x0F, 0x58, 0xC8});                   // 117: stock: addss xmm1,xmm8  (the game's add)
    b({0xF3, 0x0F, 0x11, 0x0D}); rip(T, 0);              // 122: movss [T],xmm1         (the game's store)
    b({0xC3});                                           // 130: ret
    return n;  // 131
}

bool SceneClockCarryDiscover(const GameModule& game, SceneClockCarryInfo* out)
{
    *out = {};
    const auto hits = FindAll(game.text, ParsePattern(kSite));
    out->siteMatches = hits.size();
    if (hits.size() != 2) return false;
    uint8_t* t = nullptr;
    for (int i = 0; i < 2; ++i) {
        uint8_t* const load = RipTarget(hits[i], 4, 8);
        uint8_t* const store = RipTarget(hits[i] + 13, 4, 8);
        if (load != store || (t && load != t)) return false;
        t = load;
        out->sites[i] = hits[i];
    }
    // the two sites lie in one function (its two branches, 0x4C apart in build 19115871); T is a global in .data
    if (hits[1] <= hits[0] || hits[1] - hits[0] > 0x100 || !game.data.Contains(t)) return false;
    out->t = reinterpret_cast<float*>(t);
    // the same global is the float the TES block saves and loads (exactly its write and its read)
    for (uint8_t* p : FindAll(game.text, ParsePattern(kSaveLoad))) {
        if (RipTarget(p + 6, 3, 7) != t) continue;
        if (out->saveLoadMatches < 2) out->saveLoad[out->saveLoadMatches] = p;
        ++out->saveLoadMatches;
    }
    return out->saveLoadMatches == 2;
}

bool InstallSceneClockCarry(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    const GameModule& game = Game();
    SceneClockCarryInfo d{};
    if (!SceneClockCarryDiscover(game, &d)) {
        Log("[sceneclock] the old engine's scene clock not found as expected (%zu add sites, %zu save/load references): "
            "SceneClockCarry not installed",
            d.siteMatches, d.saveLoadMatches);
        return false;
    }
    // one 8 KB allocation: the stub's page (read-execute; both sites call the one stub) and the data page
    uint8_t* const mem = AllocNearGame(0x2000);
    if (!mem) return Fail("no free memory near the game's code");
    Data* const data = reinterpret_cast<Data*>(mem + 0x1000);
    data->on = 0;
    data->from = kFrom;
    data->last = 0.0f;
    const size_t len = SceneClockCarryBuildStub(mem, data, d.t);
    DWORD old;
    if (len != kStubLen || !VirtualProtect(mem, 0x1000, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stub");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 0x1000);
    static const uint8_t kNops[16] = {0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00};
    uint8_t patch[2][kSiteLen];
    for (int i = 0; i < 2; ++i) {
        const int64_t rel = mem - (d.sites[i] + 5);
        if (rel != static_cast<int32_t>(rel)) {
            FreeOwnCode(mem);
            return Fail("the stub is out of reach");
        }
        patch[i][0] = 0xE8;
        Put32(patch[i] + 1, static_cast<int32_t>(rel));
        memcpy(patch[i] + 5, kNops, 16);
    }
    uint8_t orig0[kSiteLen];
    memcpy(orig0, d.sites[0], kSiteLen);
    if (!WriteCode(d.sites[0], patch[0])) {
        FreeOwnCode(mem);
        return Fail("could not write the first add site");
    }
    if (!WriteCode(d.sites[1], patch[1])) {
        WriteCode(d.sites[0], orig0);
        FreeOwnCode(mem);
        return Fail("could not write the second add site");
    }
    s.sites[0] = d.sites[0];
    s.sites[1] = d.sites[1];
    s.stub = mem;
    s.t = d.t;
    s.data = data;
    s.installed = true;
    Log("[sceneclock] installed: the old engine's scene clock exe+0x%llX (adds at exe+0x%llX / exe+0x%llX, saved at exe+0x%llX, "
        "loaded at exe+0x%llX): from 2^17 s on it advances in double precision",
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.t) - game.base),
        static_cast<unsigned long long>(d.sites[0] - game.base), static_cast<unsigned long long>(d.sites[1] - game.base),
        static_cast<unsigned long long>(d.saveLoad[1] - game.base), static_cast<unsigned long long>(d.saveLoad[0] - game.base));
    return true;
}

void SetSceneClockCarry(bool on)
{
    if (!s.installed) return;
    const uint8_t v = on ? 1 : 0;
    if (reinterpret_cast<std::atomic<uint8_t>*>(&s.data->on)->exchange(v) != v)
        Log("[sceneclock] %s", on ? "the scene clock is carried in double precision from 2^17 s (SceneClockCarry on)"
                                  : "the game's own scene clock add (SceneClockCarry off)");
}

void LogSceneClockCarryStats()
{
    if (!s.installed) return;
    const uint64_t r = reinterpret_cast<std::atomic<uint64_t>*>(&s.data->resyncs)->load();
    if (r == g_loggedResyncs) return;
    g_loggedResyncs = r;
    const uint64_t c = reinterpret_cast<std::atomic<uint64_t>*>(&s.data->carried)->load();
    const float t = *reinterpret_cast<volatile float*>(s.t);
    Log("[sceneclock] scene clock now %.3f s (%.1f h); so far %llu frames carried in double precision, %llu times taken from "
        "the game's value (a load, a reset or the first frame at or above 2^17 s)",
        static_cast<double>(t), static_cast<double>(t) / 3600.0, static_cast<unsigned long long>(c), static_cast<unsigned long long>(r));
}

bool SceneClockCarryInstalledInfo(uint8_t** sites, uint8_t** stub, float** t, void** data)
{
    if (!s.installed) return false;
    sites[0] = s.sites[0];
    sites[1] = s.sites[1];
    *stub = s.stub;
    *t = s.t;
    *data = s.data;
    return true;
}

}  // namespace opf
