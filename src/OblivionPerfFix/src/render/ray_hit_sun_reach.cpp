// RayHitSunReach (S-153 / S-157): with a low sun a hill farther than 1 km shades what a ray hits, as in the picture.
//
// The fault is the engine's (UE 5.3.2, RayTracingLightingCommon.ush; 5.4 the same; from 5.5 on the length is handed in, but Lumen's
// reflections give the length of their near rays). From every point that a ray has hit, one more ray goes to the sun, and it ends after 1 km.
// In the evening the hill that shades a slope is often 2 km away: the real slope lies in shade, the mirrored one in the ray traced water
// has sun. Measured (one view, 19.1 h): bright streaks on 0.27 % of the mirrored hill, 0.00 % on the
// real one, and 0.05 % when a copy of the shading hill stands nearer than 1 km.
//
// THE WAY: the 1 km is a number in the shaders (100000 x the length of the light's direction arrow), and the ray is sent along that arrow as
// it is. So an arrow that is s times as long gives a ray of s x s km. The arrow stands in the light list for rays, one entry per light, which
// the engine writes once a frame: right after that the arrow of the sun and the moons is made longer. No changed shader, no second ray.
//
// WHO READS THE ARROW. From the list (all shaders of the game that know it were looked through, build 19115871):
//   the reflection rays (8 of Lumen's 18): the ray to the sun, its start, the side of the surface. The side is asked with the arrow made
//     1 long. The start is 0.01 to 0.05 cm off the surface, less the more the surface faces the sun; with a longer arrow it reaches the
//     0.01 cm sooner. At most 0.04 cm, and never less than the game takes for a surface that faces the sun.
//   the sun's light on the hit (miss shaders): the arrow made 1 long, and the sun's size divided by the arrow's length. So the three sizes
//     are made longer with it and the shine keeps its shape. One place adds 1 to the squared length: the edge between day and night on round
//     things moves, by less than 0.03 % of the sun's light.
//   the engine's older ray traced reflections, ray traced glass and Lumen's debug picture: off in this game.
//   Lamps (types 1 to 3) are not touched: there the length is the way to the lamp.
// From the ray itself: the any-hit shader of cut-out materials takes the ray's direction as the direction of view and does not make it 1 long.
//   397 of the game's 4138 such shaders fade a card that is seen from its edge, by |view . normal|: hair, eyelashes, manes and tails, fur, bear
//   and wolf rugs, the thatch of Bruma's houses (141 materials; no leaves, no grass). With an arrow s times as long the fade is s times as weak
//   FOR THE RAY TO THE SUN, so in a mirror such things shade themselves and what is behind them a little more, as soon as the sun is below
//   37 degrees. The list cannot prevent it. How much one sees of it is not known.
//
// HOW FAR: only as far as something can stand in the way. Shade from beyond 1 km never comes from land more than 520 m above the shaded
// point (worked out for 12,000 places in Tamriel and 25 hours; highest land 752 m; no building is that high), so the ray may end when it is 600 m up:
//     reach = 600 m / (the sun's height as a sine), at least 1 km, at most the key's number of km.
// With the sun higher than 37 degrees (about 9.0 to 17.0 h) that is the game's 1 km: the entry is not touched, the picture is the game's bit by
// bit and nothing costs more. And a longer ray never climbs higher than the game's own at noon, so it cannot meet the engine's lifted far world.
//
// NEEDS far land that sun rays can hit (WaterFarTrees). Without it only what stands in the ray
// tracing scene anyway shades from farther away.
// ALL VIEWS: the ray's length has nothing to do with the view, so every list is treated alike.
// ONLY WITH THE RAY TRACED WATER: installed and switched by render/water_far_start.cpp; with the water back to the game's, the 1 km is back.
//
// ONE HOOK WITH RayHitCloudShade: render/ray_light_list.cpp calls the engine's function and then each key that is there. The two change different
// numbers (colour / arrow and sizes), so each works alone, both work together, and the order does not matter.
//
// TESTED TOGETHER with the real RayHitCloudShade in the self-test: installed in both orders, and both on one made-up list in both orders. In the
// game: both on, on a cloudy evening.
//
// The key: 0 or 1, and 1 is 5 km (RayHitSunReachKm). In this file: 0 = the game's 1 km, else km. Live once installed. If the list is not as known, the
// key switches itself off until the next start and says so.
#include "common.h"
#include "site_patch.h"
#include "ray_light_list.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace opf {
namespace {

constexpr char kTag[] = "sunreach";

// In the engine's function that writes the list (render/ray_light_list.cpp finds it):
// movsxd rbx,[count]; ..; and r12d,3 (the light's type); shl rbx,7; add rbx,[entries]; mov [rbx],r12d; then the arrow: 12 bytes -> entry +20h
constexpr char kWriterArrow[] =
    "49 63 1F 48 8B 8D ?? ?? 00 00 48 8B 85 ?? ?? 00 00 44 8B 65 08 48 C1 E3 07 41 83 E4 03 48 03 18 44 89 23 "
    "F2 0F 10 44 24 70 F2 0F 11 43 20 8B 44 24 78 89 43 28";
// the light's half width -> +4Ch, its length -> +58h, its soft half width -> +5Ch
constexpr char kWriterSizes[] = "F3 0F 10 4D 8C F3 0F 11 4B 4C F3 0F 10 45 9C F3 0F 11 43 58 F3 0F 10 4D 98 F3 0F 11 4B 5C";
// for a directional light only: test r12d,r12d; jne; .. call [vtable+60h] (how soft its shadow is); mov [rbx+68h],xmm0
constexpr char kWriterSun[] = "45 85 E4 75 12 48 8B 4F 28 48 8B 01 FF 50 60 F3 0F 11 43 68";
constexpr size_t kEntrySize = kRayLightEntry, kArrow = 0x20;
constexpr size_t kSizes[3] = {0x4C, 0x58, 0x5C};

constexpr float kGameKm = 1, kRiseKm = 0.6f;
constexpr int kShownLights = 2;

bool g_installed = false;
std::atomic<int> g_km{0};
std::atomic<const char*> g_refused{nullptr};
struct Shown { std::atomic<float> height{0}, reach{0}, light{0}; } g_shown[kShownLights];  // sine of the light's height, km, its brightest colour
std::atomic<uint64_t> g_lists{0}, g_longer{0}, g_ticks{0};
std::atomic<uint32_t> g_suns{0};
int g_seenKm = 0;                                                      // monitor thread, as the rest
const char* g_seenRefused = nullptr;
uint64_t g_reportedLists = 0, g_reportedLonger = 0, g_reportedTicks = 0;

template <class T>
T At(const void* p, size_t off) { T v; memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v); return v; }

uint64_t Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return static_cast<uint64_t>(t.QuadPart); }

// How far the ray to a light goes, in km. up: the sine of the light's height; most: the key.
float Reach(float up, float most)
{
    const float need = up * most > kRiseKm ? kRiseKm / up : most;      // no division by a light at the horizon or below it
    return std::max(need, kGameKm);
}

// The list after the engine has written it. Everything is looked at before anything is written. nullptr = done.
const char* Lengthen(const RayLightList& list, float most)
{
    __try {
        const uint32_t count = *list.count;
        const RayLightEntries entries = *list.entries;
        if (list.lights->num < 0 || count != static_cast<uint32_t>(list.lights->num) || static_cast<int64_t>(entries.num) < static_cast<int64_t>(count)) return "the light list has another length than its lights";
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* const e = entries.data + i * kEntrySize;
            const uint32_t type = At<uint32_t>(e, 0);
            if (type > 3) return "an entry of the light list has no known type";
            if (type) continue;                                        // 0 = directional: the sun, the moons
            float d[3];
            memcpy(d, e + kArrow, sizeof d);
            const float squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (!(squared > 0.999f && squared < 1.001f)) return "the direction of a directional light is not 1 long";
        }
        uint32_t suns = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint8_t* const e = entries.data + i * kEntrySize;
            if (At<uint32_t>(e, 0)) continue;
            const float up = At<float>(e, kArrow + 8), reach = Reach(up, most);
            if (suns < kShownLights) {
                Shown& s = g_shown[suns];
                s.height.store(up, std::memory_order_relaxed);
                s.reach.store(reach, std::memory_order_relaxed);
                s.light.store(std::max({At<float>(e, 0x30), At<float>(e, 0x34), At<float>(e, 0x38)}), std::memory_order_relaxed);
            }
            ++suns;
            if (!(reach > kGameKm)) continue;                          // the game's own length: not a bit is changed
            const float s = std::sqrt(reach / kGameKm);
            for (size_t k = 0; k < 3; ++k) {
                const float arrow = At<float>(e, kArrow + 4 * k) * s, size = At<float>(e, kSizes[k]) * s;
                memcpy(e + kArrow + 4 * k, &arrow, 4);
                memcpy(e + kSizes[k], &size, 4);
            }
            g_longer.fetch_add(1, std::memory_order_relaxed);
        }
        g_suns.store(suns, std::memory_order_relaxed);
        return nullptr;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return "the light list could not be read";
    }
}

// Right after the engine has written the light list for rays (render/ray_light_list.cpp).
void ListWritten(const RayLightList& list)
{
    const int km = g_km.load(std::memory_order_relaxed);
    if (km <= 0 || g_refused.load(std::memory_order_relaxed)) return;
    const uint64_t start = Ticks();
    if (const char* const why = Lengthen(list, static_cast<float>(km))) {
        const char* none = nullptr;
        g_refused.compare_exchange_strong(none, why);
    }
    g_lists.fetch_add(1, std::memory_order_relaxed);
    g_ticks.fetch_add(Ticks() - start, std::memory_order_relaxed);
}

const char* Find(const GameModule& game, RayLightListSites* out)
{
    if (const char* const why = RayLightListFind(game, out)) return why;
    const Section body{out->writer, out->writer + kRayLightWriterSpan};
    return OneMatch(body, kWriterArrow) && OneMatch(body, kWriterSizes) && OneMatch(body, kWriterSun) ? nullptr : "the writer of the light list does not store the arrow and the sizes as known";
}

double Degrees(float sine) { return std::asin(std::clamp(static_cast<double>(sine), -1.0, 1.0)) * 57.29577951308232; }

}  // namespace

bool InstallRayHitSunReach(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: RayHitSunReach unavailable, the game's 1 km stays", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    RayLightListSites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    if (!HookRayLightList(s, RayLightListUser::SunReach, &ListWritten)) return fail("could not write the hook");
    g_installed = true;
    Log("[%s] installed (off): light list exe+0x%X, written by exe+0x%X", kTag, static_cast<unsigned>(s.call - game.base), static_cast<unsigned>(s.writer - game.base));
    return true;
}

// Monitor thread, with the periodic statistics (nothing while the key is 0).
void LogRayHitSunReachStats()
{
    if (!g_installed || g_seenKm <= 0) return;
    const uint64_t lists = g_lists.load(), longer = g_longer.load(), ticks = g_ticks.load();
    if (const uint64_t n = lists - g_reportedLists) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        char text[kShownLights][96] = {};
        const uint32_t suns = g_suns.load();
        for (uint32_t i = 0; i < suns && i < kShownLights; ++i)
            sprintf_s(text[i], "%s%.1f degrees high: %.2f km (light %.3g)", i ? "; " : "", Degrees(g_shown[i].height), g_shown[i].reach.load(), g_shown[i].light.load());
        Log("[%s] %llu light lists, %llu arrows made longer; now %u directional lights: %s%s; own work %.2f us a list", kTag, n, longer - g_reportedLonger, suns, text[0], text[1],
            static_cast<double>(ticks - g_reportedTicks) * 1e6 / static_cast<double>(f.QuadPart) / static_cast<double>(n));
    }
    g_reportedLists = lists;
    g_reportedLonger = longer;
    g_reportedTicks = ticks;
}

// Monitor thread, every second. km: 0 = off, else how far the ray may go (1 = the game's length: for the self-test).
void SetRayHitSunReach(int km)
{
    if (!g_installed) return;
    if (const char* const why = g_refused.load(); why && why != g_seenRefused) {
        g_seenRefused = why;
        Log("[%s] %s: RayHitSunReach switched itself off until the next start, the game's 1 km is back", kTag, why);
    }
    if (km == g_seenKm) return;
    LogRayHitSunReachStats();
    g_km.store(km, std::memory_order_relaxed);
    g_seenKm = km;
    g_reportedLists = g_lists.load();
    g_reportedLonger = g_longer.load();
    g_reportedTicks = g_ticks.load();
    if (km > 0) Log("[%s] on: the sun's rays at ray hits go up to %d km while the sun is low", kTag, km);
    else Log("[%s] off (the key, or the water is not ray traced): the game's 1 km", kTag);
}

// ---- self-test ----
const char* RayHitSunReachFind(const GameModule& game, uint32_t rva[2])
{
    RayLightListSites s;
    if (const char* const why = Find(game, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.call - game.base);
    rva[1] = static_cast<uint32_t>(s.writer - game.base);
    return nullptr;
}

namespace {

struct Light { uint32_t type; float arrow[3]; float light; };
struct World { uint8_t entries[5][kEntrySize], before[5][kEntrySize]; int num; uint32_t count; int32_t order[5]; } w;

// The made-up engine's list: every byte of an entry has a value of its own, then type, arrow and sizes.
void Fill(const Light* l, int n)
{
    w.num = n;
    w.count = static_cast<uint32_t>(n);
    for (int i = 0; i < n; ++i) {
        for (size_t b = 0; b < kEntrySize; ++b) w.before[i][b] = static_cast<uint8_t>(b * 7 + static_cast<size_t>(i) * 31 + 1);
        const float sizes[3] = {0.0047f, 0, 0.01f};
        memcpy(w.before[i], &l[i].type, 4);
        memcpy(w.before[i] + kArrow, l[i].arrow, 12);
        memcpy(w.before[i] + 0x30, &l[i].light, 4);
        for (int k = 0; k < 3; ++k) memcpy(w.before[i] + kSizes[k], &sizes[k], 4);
    }
}
void Go(float colour = 1)                       // the engine writes the list; colour: what another key has done to it before
{
    memset(w.entries, 0xCD, sizeof w.entries);
    memcpy(w.entries, w.before, static_cast<size_t>(w.num) * kEntrySize);
    const float light = At<float>(w.entries[0], 0x30) * colour;
    if (w.num && colour != 1) memcpy(w.entries[0] + 0x30, &light, 4);
    const RayLightIndices lights{w.order, w.num, 5};
    const RayLightEntries entries{w.entries[0], 5};
    ListWritten({&w, w.entries[0], &lights, w.entries[1], &w.count, &entries});
}
bool Untouched(int i) { return !memcmp(w.entries[i], w.before[i], kEntrySize); }

// What the shaders make of an entry, in our own words: where the ray goes, how far, where it starts, how big the sun looks.
struct Seen { double way[3], km, start, wrap, shine; };
Seen Shader(const uint8_t* e, const double normal[3])
{
    double d[3], squared = 0, facing = 0;
    for (int k = 0; k < 3; ++k) {
        d[k] = At<float>(e, kArrow + 4 * static_cast<size_t>(k));
        squared += d[k] * d[k];
        facing += d[k] * normal[k];
    }
    const double length = std::sqrt(squared), size = At<float>(e, 0x4C);
    Seen s{};
    for (int k = 0; k < 3; ++k) s.way[k] = d[k] / length;
    s.km = 100000 * length * length / 100000;                          // the ray's end counts in arrows
    s.start = 0.05 - 0.04 * std::clamp(facing, 0.0, 1.0);
    s.wrap = std::sqrt(size * size / (squared + 1));
    s.shine = size / length;
    return s;
}

}  // namespace

const char* RayHitSunReachTestNumbers()         // nullptr = all good, else the failing case
{
    const auto isNear = [](double a, double b, double by) { return std::fabs(a - b) <= by; };
    // the ray in km, by hand: 0.6 / sine of the height
    if (Reach(1, 5) != 1 || Reach(0.6f, 5) != 1 || Reach(0.8339f, 10) != 1) return "sunreach: a high sun keeps the game's 1 km";
    if (!isNear(Reach(0.5f, 5), 1.2, 1e-6) || !isNear(Reach(0.18395f, 5), 3.2618, 1e-3) || !isNear(Reach(0.18395f, 3), 3, 0) || !isNear(Reach(0.2f, 5), 3, 1e-6)) return "sunreach: the reach at 30, 10.6 and 11.5 degrees";
    if (Reach(0.0349f, 5) != 5 || Reach(0, 5) != 5 || Reach(-0.3f, 5) != 5 || Reach(0.0349f, 10) != 10) return "sunreach: a sun at the horizon: the key's km";
    if (Reach(0, 1) != 1 || Reach(0.2f, 1) != 1 || Reach(-1, 1) != 1) return "sunreach: key 1 is the game's length at every height";
    for (int i = -100; i < 1000; ++i) {
        const float a = Reach(static_cast<float>(i) / 1000, 5), b = Reach(static_cast<float>(i + 1) / 1000, 5);
        if (a < b || a < 1 || a > 5 || a - b > 0.05) return "sunreach: a rising sun makes the ray shorter, without a jump";
        if (i > 0 && a > 1 && a * static_cast<float>(i) / 1000 > 0.6001f) return "sunreach: a longer ray climbs more than 600 m";
    }
    return nullptr;
}

const char* RayHitSunReachTestRun()
{
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    const auto reset = [] { g_refused.store(nullptr); };
    reset();
    const float e = 0.18395f, c = std::sqrt(1 - e * e);                // 10.6 degrees high, in the west
    const Light list[5] = {{1, {0.6f, 0.8f, 0}, 5}, {0, {-c, 0, e}, 40}, {2, {0, 0, 1}, 6}, {0, {0, 0.6f, 0.8f}, 2}, {3, {1, 0, 0}, 7}};
    Fill(list, 5);

    g_km.store(0);
    Go();
    for (int i = 0; i < 5; ++i) ck(Untouched(i), "sunreach: key 0 changes a byte");
    const uint64_t lists = g_lists.load();
    g_km.store(1);
    Go();
    for (int i = 0; i < 5; ++i) ck(Untouched(i), "sunreach: key 1 changes a byte");
    ck(g_lists.load() == lists + 1 && !g_refused.load(), "sunreach: key 1 looks at the list");

    g_km.store(5);
    const uint64_t longer = g_longer.load();
    Go();
    ck(Untouched(0) && Untouched(2) && Untouched(4), "sunreach: a lamp is changed");
    ck(Untouched(3), "sunreach: a light 53 degrees high is changed");
    ck(!Untouched(1) && g_longer.load() == longer + 1, "sunreach: the low sun is not changed");
    for (size_t b = 0; b < kEntrySize; ++b) {
        const bool ours = (b >= 0x20 && b < 0x2C) || (b >= 0x4C && b < 0x50) || (b >= 0x58 && b < 0x60);
        if (!ours) ck(w.entries[1][b] == w.before[1][b], "sunreach: another byte of the sun's entry is changed");
    }
    // what the shaders see before and after, on slopes that face the sun more and less
    for (int i = -10; i <= 10; ++i) {
        const double a = i * 0.157, normal[3] = {-std::cos(a), std::sin(a) * 0.6, std::sin(a) * 0.8};
        const Seen was = Shader(w.before[1], normal), is = Shader(w.entries[1], normal);
        ck(std::fabs(was.km - 1) < 1e-5 && std::fabs(is.km - 0.6 / e) < 1e-4, "sunreach: the ray is not as long as it should be");
        for (int k = 0; k < 3; ++k) ck(std::fabs(was.way[k] - is.way[k]) < 1e-6, "sunreach: the ray goes another way");
        ck(std::fabs(is.shine / was.shine - 1) < 1e-5, "sunreach: the sun's shine has another size");
        ck(std::fabs(is.wrap - was.wrap) / 4 < 0.052 * At<float>(w.before[1], 0x4C), "sunreach: the edge of the day moves too far");
        ck(is.start <= was.start + 1e-9 && is.start > 0.00999 && was.start - is.start < 0.0401, "sunreach: the ray starts at a place the game never uses");
    }
    ck(g_suns.load() == 2 && std::fabs(g_shown[0].reach.load() - 3.2618f) < 1e-3f && g_shown[1].reach.load() == 1 && g_shown[0].height.load() == e && std::fabs(g_shown[0].light.load()) >= 40, "sunreach: the numbers for the log");

    // the other key has dimmed the colour: it stays dimmed, and the arrow gets longer
    const Light sun[1] = {{0, {-c, 0, e}, 40}};
    Fill(sun, 1);
    Go(0.5f);
    ck(At<float>(w.entries[0], 0x30) == 20 && At<float>(w.entries[0], kArrow + 8) > 0.33f, "sunreach: with the other key: colour halved and arrow longer");
    g_km.store(0);
    Go(0.5f);
    ck(At<float>(w.entries[0], 0x30) == 20 && !memcmp(w.entries[0] + kArrow, w.before[0] + kArrow, 12), "sunreach: the other key alone");
    g_km.store(5);

    // no light at all, then everything that switches it off: nothing written, and off from then on
    w.num = 0;
    w.count = 0;
    Go();
    ck(!g_refused.load() && g_suns.load() == 0, "sunreach: an empty list is no fault");
    const auto refuses = [&](const char* what) {
        reset();
        Go();
        ck(g_refused.load() != nullptr, what);
        for (int i = 0; i < w.num; ++i) ck(Untouched(i), "sunreach: something is written although the list is not as known");
        const uint64_t was = g_lists.load();
        Go();
        ck(g_lists.load() == was, "sunreach: still at work after it switched itself off");
        reset();
    };
    Fill(list, 5);
    w.count = 4;
    refuses("sunreach: a list with fewer entries than lights");
    Fill(list, 5);
    w.before[4][0] = 9;
    refuses("sunreach: a light without a known type");
    Fill(list, 5);
    const float two = 2 * e;
    memcpy(w.before[3] + kArrow + 8, &two, 4);                         // the second directional light: the first, a good one, must stay as it is too
    refuses("sunreach: an arrow that is not 1 long (a second hook, another layout)");
    Fill(list, 5);
    const uint32_t none = 0x7FC00000;
    memcpy(w.before[1] + kArrow, &none, 4);
    refuses("sunreach: an arrow that is not a number");
    Fill(sun, 1);
    Go();
    ck(!Untouched(0), "sunreach: works again after the made-up faults");

    g_km.store(0);
    reset();
    return bad;
}

// The hook on the mapped exe: alone, in both orders with the real RayHitCloudShade, and both keys on one list. Every byte is put back.
const char* RayHitSunReachTestInstall()
{
    RayLightListSites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t before[5];
    memcpy(before, s.call, 5);
    const char* bad = InstallRayHitSunReach(false) ? "sunreach: installed although the game runs already" : nullptr;
    if (!bad && memcmp(s.call, before, 5)) bad = "sunreach: bytes changed by a refused install";
    if (!bad && !InstallRayHitSunReach(true)) bad = "sunreach: install failed";
    if (!bad && !RayLightListLeadsTo(RayLightListUser::SunReach, &ListWritten)) bad = "sunreach: the call does not lead to its hook";
    if (!bad && g_km.load()) bad = "sunreach: installed but not off";
    if (!bad) {
        SetRayHitSunReach(5);
        if (g_km.load() != 5) bad = "sunreach: key 5 does not arrive";
        SetRayHitSunReach(0);
        if (g_km.load()) bad = "sunreach: key 0 does not switch it off";
    }
    // the clouds' key after this one: its search must still find the list's writer behind the hook
    uint32_t at[10];
    if (!bad) bad = RayHitCloudShadeFind(Game(), at);
    if (!UnhookRayLightList() || memcmp(s.call, before, 5)) return "sunreach: bytes not put back";
    if (!bad) bad = RayHitCloudShadeTestBeside([] { g_installed = false; return InstallRayHitSunReach(true); }, RayLightListUser::SunReach, &ListWritten);
    g_installed = false;
    if (memcmp(s.call, before, 5)) return "sunreach: bytes not put back after both keys";
    if (!bad) {
        g_refused.store(nullptr);
        g_km.store(5);
        bad = RayHitCloudShadeTestWith(&ListWritten);
        if (!bad && g_refused.load()) bad = "sunreach: gave up beside the clouds' key";
        g_km.store(0);
        g_refused.store(nullptr);
    }
    return bad;
}

}  // namespace opf
