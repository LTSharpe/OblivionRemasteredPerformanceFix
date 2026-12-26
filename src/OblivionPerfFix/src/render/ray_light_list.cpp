// One hook for every key that changes the light list for rays (see ray_light_list.h). The engine's function has one caller; that call is
// led to a hook here, which calls the engine's function and then the keys that have registered, in a fixed order. Each key has its own switch and
// its own reason to give up; the hook itself changes nothing. No key on at start-up = no byte of the game is touched.
#include "ray_light_list.h"
#include "site_patch.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// mov r9,[view]; lea r8,[indices]; mov rdx,[scene]; mov rcx,r15; ..; call writer; mov byte [rsp+30h],1; lea rdx,L"LightBuffer"
constexpr char kListCall[] =
    "4C 8B 4D ?? 4C 8D 45 ?? 48 8B 55 ?? 49 8B CF 48 89 06 48 8D 45 ?? 48 89 44 24 28 4C 89 6C 24 20 48 89 5D ?? 44 89 65 ?? "
    "E8 ?? ?? ?? ?? C6 44 24 30 01 48 8D 15";
constexpr size_t kListCallAt = 40, kListName = 50;
constexpr wchar_t kListNameText[] = L"LightBuffer";
constexpr char kWriter[] = "4C 89 4C 24 20 48 89 54 24 10 55 53 57 41 55 41 56 41 57 48 8D 6C 24 A8 48 81 EC 58 01 00 00 4C 8B BD ?? ?? 00 00 45 33 C9 49 8B F8";
// movsxd rbx,[count]; ..; and r12d,3 (the light's type); shl rbx,7; add rbx,[entries]; mov [rbx],r12d
constexpr char kWriterEntry[] = "49 63 1F 48 8B 8D ?? ?? 00 00 48 8B 85 ?? ?? 00 00 44 8B 65 08 48 C1 E3 07 41 83 E4 03 48 03 18 44 89 23";

constexpr size_t kUsers = static_cast<size_t>(RayLightListUser::Count);
using WriterFn = uint64_t (*)(void* graph, const uint8_t* scene, const RayLightIndices* lights, const uint8_t* view, uint32_t* out, const RayLightEntries* entries);

WriterFn g_writer = nullptr;
std::atomic<RayLightListFn> g_user[kUsers]{};
uint8_t *g_call = nullptr, *g_stub = nullptr;                          // set while the hook is in
uint8_t g_before[5];

uint64_t Hook(void* graph, const uint8_t* scene, const RayLightIndices* lights, const uint8_t* view, uint32_t* out, const RayLightEntries* entries)
{
    const uint64_t r = g_writer(graph, scene, lights, view, out, entries);
    const RayLightList list{graph, scene, lights, view, out, entries};
    for (const auto& user : g_user)
        if (const RayLightListFn fn = user.load(std::memory_order_acquire)) fn(list);
    return r;
}

}  // namespace

const char* RayLightListFind(const GameModule& game, RayLightListSites* out)
{
    uint8_t* const at = OneMatch(game.text, kListCall);
    if (!at) return "the light list for rays not found";
    const uint8_t* const name = RipTarget(at + kListName, 3, 7);
    if (!game.rdata.Contains(name) || !game.rdata.Contains(name + sizeof kListNameText) || memcmp(name, kListNameText, sizeof kListNameText)) return "the light list for rays has another name";
    RayLightListSites s{at + kListCallAt, RipTarget(at + kListCallAt, 1, 5)};
    if (g_stub && s.call == g_call && s.writer == g_stub) s.writer = reinterpret_cast<uint8_t*>(g_writer);
    if (!game.text.Contains(s.writer) || !game.text.Contains(s.writer + kRayLightWriterSpan) || !MatchesAt(s.writer, ParsePattern(kWriter)) ||
        !OneMatch({s.writer, s.writer + kRayLightWriterSpan}, kWriterEntry))
        return "the writer of the light list not as known";
    *out = s;
    return nullptr;
}

bool HookRayLightList(const RayLightListSites& s, RayLightListUser user, RayLightListFn fn)
{
    auto& place = g_user[static_cast<size_t>(user)];
    if (g_stub) {
        if (s.call != g_call || RipTarget(g_call, 1, 5) != g_stub) return false;
        place.store(fn, std::memory_order_release);
        return true;
    }
    StubWriter w;
    w.Jump(reinterpret_cast<const void*>(&Hook));
    uint8_t* const stub = MakeStub(w);
    if (!stub) return false;
    g_writer = reinterpret_cast<WriterFn>(s.writer);
    memcpy(g_before, s.call, sizeof g_before);
    place.store(fn, std::memory_order_release);
    if (!PointSite(s.call, 0xE8, stub)) {
        place.store(nullptr);
        FreeOwnCode(stub);
        return false;
    }
    g_call = s.call;
    g_stub = stub;
    return true;
}

// ---- self-test ----

bool RayLightListLeadsTo(RayLightListUser user, RayLightListFn fn)
{
    uint8_t* stub = nullptr;
    const void* to = nullptr;
    if (!g_stub || g_call[0] != 0xE8 || (stub = RipTarget(g_call, 1, 5)) != g_stub || !IsOwnCode(stub)) return false;
    memcpy(&to, stub + 6, sizeof to);
    return to == reinterpret_cast<const void*>(&Hook) && g_user[static_cast<size_t>(user)].load() == fn;
}

bool UnhookRayLightList()
{
    for (auto& user : g_user) user.store(nullptr);
    if (!g_stub) return true;
    const bool back = WriteCode(g_call, g_before) && !memcmp(g_call, g_before, sizeof g_before);
    FreeOwnCode(g_stub);
    g_call = g_stub = nullptr;
    g_writer = nullptr;
    return back;
}

namespace {

int f_step, f_writer, f_user[2];                                       // when each was called, 0 = not
bool f_good;
int f_graph;
uint8_t f_scene, f_view, f_entry[kRayLightEntry];

uint64_t FakeWriter(void* graph, const uint8_t* scene, const RayLightIndices* lights, const uint8_t* view, uint32_t* out, const RayLightEntries* entries)
{
    f_writer = ++f_step;
    f_good = graph == &f_graph && scene == &f_scene && lights->num == 1 && view == &f_view && entries->data == f_entry;
    *out = 1;
    return 0xFEDCBA9876543210ull;
}
template <int I>
void FakeUser(const RayLightList& l)
{
    f_user[I] = ++f_step;
    f_good = f_good && l.graph == &f_graph && l.scene == &f_scene && l.lights->num == 1 && l.view == &f_view && *l.count == 1 && l.entries->data == f_entry;
}

}  // namespace

const char* RayLightListTestRun(const GameModule& game)
{
    RayLightListSites s, again;
    if (const char* const why = RayLightListFind(game, &s)) return why;
    if (g_stub) return "raylightlist: a hook is in before the test";
    uint8_t before[5];
    memcpy(before, s.call, 5);
    const auto clouds = RayLightListUser::Clouds;
    const char* bad = nullptr;
    if (!HookRayLightList(s, clouds, &FakeUser<0>) || !RayLightListLeadsTo(clouds, &FakeUser<0>)) bad = "raylightlist: the first user's hook";
    if (!bad && reinterpret_cast<uint8_t*>(g_writer) != s.writer) bad = "raylightlist: the hook does not call the engine's function";
    uint8_t first[5];
    memcpy(first, s.call, 5);
    if (!bad && (RayLightListFind(game, &again) || again.call != s.call || again.writer != s.writer)) bad = "raylightlist: not found again with the hook in";
    const auto reach = RayLightListUser::SunReach;
    if (!bad && (!HookRayLightList(again, reach, &FakeUser<1>) || !RayLightListLeadsTo(clouds, &FakeUser<0>) || !RayLightListLeadsTo(reach, &FakeUser<1>))) bad = "raylightlist: a second user beside the first";
    if (!bad && memcmp(s.call, first, 5)) bad = "raylightlist: a second hook was written";
    const int32_t light = 0;
    const RayLightIndices lights{&light, 1, 1};
    const RayLightEntries entries{f_entry, 1};
    uint32_t out = 0;
    const auto run = [&] {
        f_step = f_writer = f_user[0] = f_user[1] = 0;
        g_writer = &FakeWriter;
        return Hook(&f_graph, &f_scene, &lights, &f_view, &out, &entries) == 0xFEDCBA9876543210ull && f_good && out == 1;
    };
    if (!bad && (!run() || f_writer != 1 || f_user[0] != 2)) bad = "raylightlist: the engine's function first, then the added one, everything handed on";
    if (!bad && (f_user[1] != 3 || f_step != 3)) bad = "raylightlist: both users, each once";
    g_user[0].store(nullptr);
    if (!bad && (!run() || f_user[0] || f_user[1] != 2)) bad = "raylightlist: the second user alone";
    if (!UnhookRayLightList() || memcmp(s.call, before, 5)) return "raylightlist: bytes not put back";
    // the other way round: another hook at the call (not ours) is never taken for the engine's function
    if (!bad) {
        StubWriter w;
        w.Jump(reinterpret_cast<const void*>(&FakeWriter));
        uint8_t* const other = MakeStub(w);
        if (!other || !PointSite(s.call, 0xE8, other)) bad = "raylightlist: the test's own hook";
        else if (!RayLightListFind(game, &again)) bad = "raylightlist: another mod's hook at the call: not refused";
        WriteCode(s.call, before);
        if (other) FreeOwnCode(other);
    }
    if (!bad && memcmp(s.call, before, 5)) bad = "raylightlist: bytes not put back";
    return bad;
}

}  // namespace opf
