// CloudEmptyLayerFix (worker cloudfix 2026-12-16, S-118): the clouds' second layer stays empty in weathers that have none.
// The division is in the game's own shaders; the flicker is reported mostly with NVIDIA cards and DLSS frame generation, by
// another mod's author on a clean install too. Not yet tested on an affected PC. viktor2097 found the division and corrected
// it first (CloudCoverageFix on GitHub, kernel0010 on Nexus; a ReShade add-on with corrected shaders). This fix works in
// another way and contains none of its code or data.
//
// The game's cloud material has two layers, each with a coverage (01_Coverage, 02_Coverage). Clear, Cloudy, Fog, Overcast,
// Rain and Snow set the second one to 0. Every cloud shader (view, cloud shadow map) computes for a layer
//     r = sat((m - 1 + 1.5 c) / (1.5 c))      m = texture value 0..1, c = the layer's coverage at that place
//     layer = sat((h - 1 + r) / (6 - 2 c))    h = height shape 0..1, from C02_Altitude / C02_Thickness
// With c = +0 the quotient is -infinity (or 0/0) and r = 0: no cloud, as meant. With c = -0.000001, or with a divisor whose
// zero the shader compiler gave the other sign (the division is compiled with "the sign of zero does not matter"), the quotient
// is a large positive number, r = 1 nearly everywhere, and the empty layer is a veil over the whole sky.
//
// The fix does not touch a shader. All passes read the coverage from the material's parameter block, which one engine function
// writes (FUniformExpressionSet::FillUniformBuffer, UE 5.3; on the render thread or on the engine's update task). Right after
// it has written the block of the game's cloud material, and before the block goes to the GPU, for a second layer that is
// empty (coverage not above 0, no storm):
//     02_Coverage := 0.000001, C02_Altitude := 1000000 (the cloud band is 0..1)
// so the divisor is a positive number whatever the driver does and h = 0, hence h - 1 + r <= 0 and the layer is 0 whatever r is: the
// path every sample above or below the layer takes in the unchanged game. Read in all shaders of both cloud materials (two
// layers, and the "one layer" form, which still computes the second one); the altitude is used for h only.
// In a storm (03_Storm above 0) the layer's coverage depends on the place, lerp(02_Coverage, Storm_Stratus_Coverage,
// sat(10 * 03_Storm) * distance mask), so the altitude is never touched: there a coverage of -0, below 0 or not a number
// becomes +0 and nothing else changes. NOT covered: the place outside the storm in a storm weather whose own coverage is +0
// (the Shivering Isles' gloom storm), if a driver picks the zero's sign. Coverages above 0 (Thunderstorm, the Shivering Isles weathers, every step of a
// weather change) are never touched: there is no lower limit of 0.000001 for them.
//
// Which material: the game's cloud material is recognised by its parameter program (sizes, then a fingerprint of the opcodes
// and buffer places) AND by the parameters' names; each value's place comes from the program entry that is exactly that one
// parameter. Anything else (other materials, a cloud material of another mod or of a later game version) is left as it is.
// Found by byte pattern and checked; not found: nothing is written. 0 (live) = the game's values, bit for bit.
#include "common.h"

#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>

namespace opf {
namespace {

// FUniformExpressionSet::FillUniformBuffer(context, virtual textures, layout, buffer, size) (build 19115871: exe+0x33AF450):
//   4C 8B DC 55 41 54                mov r11,rsp; push rbp; push r12      (the 6 bytes the entry jump replaces)
//   41 55 41 56 49 8D AB [-6D8]      push r13; push r14; lea rbp,[r11-6D8h]
//   48 81 EC [] 48 8B 05 [] 48 33 C4 48 89 85 []       frame and cookie
//   41 83 B9 84 00 00 00 00          cmp dword [r9+84h],0                  (layout: constant buffer size)
//   4C 8B E2 4C 8B B5 [+700]         mov r12,rdx; mov r14,[rbp+700h]       (the 5th argument: the buffer)
//   4C 8B E9                         mov r13,rcx                           (the set)
constexpr const char* kFill =
    "4C 8B DC 55 41 54 41 55 41 56 49 8D AB ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? "
    "41 83 B9 84 00 00 00 00 4C 8B E2 4C 8B B5 ?? ?? ?? ?? 4C 8B E9";
constexpr size_t kSteal = 6, kFrameAt = 13, kBufferAt = 55;
// The set's fields, each read in the function's first bytes (UE 5.3.2 MaterialShared.h, same order).
struct Read {
    const char* code;
    const char* what;
};
constexpr size_t kSpan = 0x480;
constexpr Read kReads[] = {
    {"39 B9 10 01 00 00", "the count of virtual texture stacks"},       // cmp [rcx+110h],edi
    {"45 39 BD 88 00 00 00", "the count of virtual textures"},          // cmp [r13+88h],r15d
    {"41 39 9D 98 00 00 00", "the count of sparse volume textures"},    // cmp [r13+98h],ebx
    {"49 8D 95 B8 00 00 00", "the parameter program's data"},           // lea rdx,[r13+0B8h]
    {"49 8B 45 00 A8 01", "the parameter program's entries"},           // mov rax,[r13]; test al,1
    {"49 63 55 08 48 C1 E2 04", "the size of an entry"},                // movsxd rdx,[r13+8]; shl rdx,4
    {"49 8D 7D 10", "the buffer places"},                               // lea rdi,[r13+10h]
    {"4D 8D 0C 86", "the write to the buffer"},                         // lea r9,[r14+rax*4]
};
constexpr size_t kEntries = 0x00, kFields = 0x10, kParams = 0x20, kVirtualNum = 0x88, kSparseNum = 0x98, kBufferVec4 = 0xB0,
                 kOpcodes = 0xE8, kStackNum = 0x110;
constexpr size_t kLayoutBytes = 0x84;  // FRHIUniformBufferLayout::ConstantBufferSize
struct Entry {  // FMaterialUniformPreshaderHeader
    uint32_t at, size, field, fields;
};
struct Field {  // FMaterialUniformPreshaderField
    uint32_t place, component;
    uint8_t type, pad[3];
};
struct Param {  // FMaterialNumericParameterInfo: name (index, display index, number), layer index, association, type, default
    uint32_t name, display, number;
    int32_t layer;
    uint8_t association, pad0[3], type, pad1[3];
    uint32_t def;
};
static_assert(sizeof(Entry) == 16 && sizeof(Field) == 12 && sizeof(Param) == 28);
constexpr uint8_t kOpParameter = 3, kFloat1 = 1, kGlobal = 2, kScalar = 0;

// The game's materials with these parameters (Steam 19115871), read from its files: only these four have them.
struct Known {
    int32_t entries, params;
    uint32_t opcodes, vec4s;
    uint64_t print;
    bool sun;  // a light function (counted only)
    const char* what;
};
constexpr Known kKnown[] = {
    {167, 121, 727, 55, 0xA03F7AEAE6F7ED33ull, false, "two layers"},
    {159, 115, 691, 50, 0x75902BF96C74F3E3ull, false, "the one-layer form"},
    {38, 17, 353, 14, 0x672BFD8864E4CBE9ull, true, "light function"},
    {41, 18, 377, 15, 0x4884231EDB1BF4F5ull, true, "light function of the sun"},
};

constexpr float kCoverage = 1e-6f;  // the empty layer's coverage: a positive number, far above the smallest one
constexpr float kAltitude = 1e6f;   // ... and its altitude: the cloud band is 0..1

using FillFn = void (*)(const uint8_t* set, void* context, void* stacks, const uint8_t* layout, uint8_t* buffer, uint64_t size);
using FNameFn = uint64_t* (*)(uint64_t* out, const wchar_t* name, int findType);
FillFn g_orig = nullptr;
FNameFn g_fname = nullptr;
std::atomic<bool> g_installed{false}, g_fault{false};
std::atomic<int> g_mode{0};

enum Name { kCoverage2, kAltitude2, kStorm, kStormCoverage2, kCoverage1, kNames };
constexpr const wchar_t* kNameText[kNames] = {L"02_Coverage", L"C02_Altitude", L"03_Storm", L"Storm_Stratus_Coverage",
                                              L"01_Coverage"};
std::atomic<uint64_t> g_names[kNames];  // FNames (index | number << 32); 0 = not looked up yet

// What the game wrote, since the last line. Several threads may count: relaxed counters, min / max may lose a race.
enum Kind { kAbove, kTiny, kZero, kMinusZero, kBelow, kNotANumber, kKinds };
struct Counts {
    std::atomic<uint64_t> kind[kKinds];
    std::atomic<uint64_t> def;      // exactly a default of the material (0.2 or 0.5)
    std::atomic<uint64_t> storm;    // empty layer in a storm
    std::atomic<uint64_t> changed;  // corrected by this fix
    std::atomic<float> least{FLT_MAX}, most{-FLT_MAX};
};
Counts g_layer2, g_layer1, g_sun;
std::atomic<uint32_t> g_seen{0};  // bit k: kKnown[k] met
// A cloud material that is not one of the known ones (by its parameters' names): entries << 16 | parameters, for one log line.
std::atomic<uint32_t> g_unknown{0};
std::atomic<int> g_others{0};              // how many more sets may be searched for the names (0 until the names are known)
constexpr int kOthers = 4096, kBigSet = 40;  // only sets with this many parameters: the game's cloud materials have 115 and 121
std::atomic<uint32_t> g_othersSeen[256];   // sets already searched, by their sizes
std::atomic<bool> g_odd{false};   // a coverage that is -0, below 0 or not a number was met (a line at once, one time)

Kind KindOf(float v)  // by the bits: the same answer whatever the thread does with very small numbers
{
    uint32_t b;
    memcpy(&b, &v, 4);
    if ((b & 0x7FFFFFFFu) > 0x7F800000u) return kNotANumber;
    if (b & 0x80000000u) return b == 0x80000000u ? kMinusZero : kBelow;
    return b == 0 ? kZero : b < 0x00800000u ? kTiny : kAbove;  // tiny: below FLT_MIN, which a GPU may take as 0
}
bool WrongSign(Kind k) { return k == kMinusZero || k == kBelow || k == kNotANumber; }
Kind Count(Counts& c, float v)
{
    const Kind k = KindOf(v);
    c.kind[k].fetch_add(1, std::memory_order_relaxed);
    if (WrongSign(k)) g_odd.store(true, std::memory_order_relaxed);
    if (k != kNotANumber) {
        if (v < c.least.load(std::memory_order_relaxed)) c.least.store(v, std::memory_order_relaxed);
        if (v > c.most.load(std::memory_order_relaxed)) c.most.store(v, std::memory_order_relaxed);
    }
    return k;
}

// The items of a TMemoryImageArray: a pointer, or (bit 0) a distance from the field itself.
template <class T> const T* Items(const uint8_t* field)
{
    int64_t p;
    memcpy(&p, field, 8);
    return reinterpret_cast<const T*>((p & 1) ? field + (p >> 24) : reinterpret_cast<const uint8_t*>(p));
}
int32_t Num(const uint8_t* field) { return *reinterpret_cast<const int32_t*>(field + 8); }
uint32_t U32(const uint8_t* at) { return *reinterpret_cast<const uint32_t*>(at); }

bool SizesAre(const uint8_t* set, const Known& k)
{
    return Num(set + kEntries) == k.entries && Num(set + kParams) == k.params && Num(set + kFields) == k.entries &&
           Num(set + kOpcodes) == static_cast<int32_t>(k.opcodes) && U32(set + kBufferVec4) == k.vec4s &&
           U32(set + kStackNum) == 0 && U32(set + kVirtualNum) == 0 && U32(set + kSparseNum) == 0;
}

// The parameter program: entries, places, opcodes, the parameters' kinds (not their names: those are compared by themselves).
uint64_t Fingerprint(const uint8_t* set)
{
    uint64_t h = 0xCBF29CE484222325ull;
    const auto mix = [&h](uint32_t w) {
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    };
    const int32_t n = Num(set + kEntries), nf = Num(set + kFields), np = Num(set + kParams), no = Num(set + kOpcodes);
    const Entry* const e = Items<Entry>(set + kEntries);
    mix(static_cast<uint32_t>(n));
    for (int32_t i = 0; i < n; ++i) {
        mix(e[i].at);
        mix(e[i].size);
        mix(e[i].field);
        mix(e[i].fields);
    }
    const Field* const f = Items<Field>(set + kFields);
    mix(static_cast<uint32_t>(nf));
    for (int32_t i = 0; i < nf; ++i) {
        mix(f[i].place);
        mix(f[i].component);
        mix(f[i].type);
    }
    const uint8_t* const o = Items<uint8_t>(set + kOpcodes);
    mix(static_cast<uint32_t>(no));
    for (int32_t i = 0; i < no; i += 4) {
        uint32_t w = 0;
        memcpy(&w, o + i, static_cast<size_t>(no - i < 4 ? no - i : 4));
        mix(w);
    }
    mix(U32(set + kBufferVec4));
    const Param* const p = Items<Param>(set + kParams);
    mix(static_cast<uint32_t>(np));
    for (int32_t i = 0; i < np; ++i) {
        mix(static_cast<uint32_t>(p[i].layer));
        mix(p[i].association);
        mix(p[i].type);
    }
    return h;
}

// The names, looked up (never added) the first time a set of a known size is met: they exist by then, and so does the name
// table. Two threads may do it at once: both store the same.
bool NamesReady()
{
    if (g_names[kNames - 1].load(std::memory_order_acquire)) return true;
    if (!g_fname) return false;
    uint64_t ids[kNames] = {};
    for (int i = 0; i < kNames; ++i) {
        g_fname(&ids[i], kNameText[i], 0 /* FNAME_Find */);
        if (!ids[i]) return false;
    }
    for (int i = 0; i < kNames; ++i) g_names[i].store(ids[i], std::memory_order_release);
    return true;
}

// The float in the buffer that holds exactly the parameter with this name, or -1: one scalar parameter with the name, one
// program entry that is that parameter alone, one buffer place for it.
int PlaceOf(const uint8_t* set, Name name)
{
    const uint64_t id = g_names[name].load(std::memory_order_acquire);
    if (!id) return -1;
    const Param* const p = Items<Param>(set + kParams);
    int param = -1;
    for (int32_t i = 0; i < Num(set + kParams); ++i) {
        if (p[i].name != static_cast<uint32_t>(id) || p[i].number != static_cast<uint32_t>(id >> 32)) continue;
        if (param >= 0 || p[i].type != kScalar || p[i].association != kGlobal || p[i].layer != -1) return -1;
        param = i;
    }
    if (param < 0) return -1;
    const Entry* const e = Items<Entry>(set + kEntries);
    const Field* const f = Items<Field>(set + kFields);
    const uint8_t* const o = Items<uint8_t>(set + kOpcodes);
    int place = -1;
    for (int32_t i = 0; i < Num(set + kEntries); ++i) {
        const uint8_t* const c = o + e[i].at;
        if (e[i].size != 3 || c[0] != kOpParameter || (c[1] | c[2] << 8) != param) continue;
        if (place >= 0 || e[i].fields != 1 || f[e[i].field].type != kFloat1 || f[e[i].field].component != 0) return -1;
        place = static_cast<int>(f[e[i].field].place);
    }
    return place;
}
// The float that holds sat(10 * 03_Storm), the number the shaders multiply the storm's distance mask with: parameter, constant
// 10, multiply, saturate. -1 = not there exactly once.
int StormMaskPlace(const uint8_t* set)
{
    const Param* const p = Items<Param>(set + kParams);
    const Entry* const e = Items<Entry>(set + kEntries);
    const Field* const f = Items<Field>(set + kFields);
    const uint8_t* const o = Items<uint8_t>(set + kOpcodes);
    constexpr uint8_t kRest[8] = {2, kFloat1, 0x00, 0x00, 0x20, 0x41, 6, 25};
    const uint32_t storm = static_cast<uint32_t>(g_names[kStorm].load(std::memory_order_acquire));
    int place = -1;
    for (int32_t i = 0; i < Num(set + kEntries); ++i) {
        const uint8_t* const c = o + e[i].at;
        if (e[i].size != 3 + sizeof kRest || c[0] != kOpParameter || memcmp(c + 3, kRest, sizeof kRest) != 0) continue;
        const int param = c[1] | c[2] << 8;
        if (param >= Num(set + kParams) || p[param].name != storm) continue;
        if (place >= 0 || e[i].fields != 1 || f[e[i].field].type != kFloat1 || f[e[i].field].component != 0) return -1;
        place = static_cast<int>(f[e[i].field].place);
    }
    return place;
}

// A set that is not a known one: does it have the clouds' second layer? Each kind of set is searched once (by its sizes).
void LookOther(const uint8_t* set)
{
    const uint32_t n = static_cast<uint32_t>(Num(set + kEntries)), np = static_cast<uint32_t>(Num(set + kParams));
    const uint32_t tag = ((n * 31 + np) * 8191 + static_cast<uint32_t>(Num(set + kOpcodes))) | 1;
    std::atomic<uint32_t>& slot = g_othersSeen[(tag >> 1) & 255];
    if (slot.load(std::memory_order_relaxed) == tag) return;
    slot.store(tag, std::memory_order_relaxed);
    g_others.fetch_sub(1, std::memory_order_relaxed);
    const Param* const p = Items<Param>(set + kParams);
    const uint32_t coverage = static_cast<uint32_t>(g_names[kCoverage2].load(std::memory_order_acquire));
    const uint32_t altitude = static_cast<uint32_t>(g_names[kAltitude2].load(std::memory_order_acquire));
    bool c = false, a = false;
    for (uint32_t i = 0; i < np; ++i) {
        c |= p[i].name == coverage;
        a |= p[i].name == altitude;
    }
    if (!c || !a) return;
    g_others.store(0, std::memory_order_relaxed);  // one line is enough
    g_unknown.store((n & 0xFFFF) << 16 | (np & 0xFFFF), std::memory_order_relaxed);
}

// The rule, on the three floats.
void Repair(float& coverage, float& altitude, float stormMask, int mode)
{
    if (coverage == 0.2f || coverage == 0.5f) g_layer2.def.fetch_add(1, std::memory_order_relaxed);
    const Kind k = Count(g_layer2, coverage);
    if (k == kAbove) return;
    const bool calm = stormMask == 0;
    if (!calm) g_layer2.storm.fetch_add(1, std::memory_order_relaxed);
    if (mode == 1 && calm) {
        coverage = kCoverage;
        altitude = kAltitude;
    } else if ((mode == 1 && WrongSign(k)) || (mode == 2 && (k == kMinusZero || k == kBelow))) {
        coverage = 0.0f;
    } else {
        return;
    }
    g_layer2.changed.fetch_add(1, std::memory_order_relaxed);
}

// A set with the two counts of a known material, just after the game filled its buffer.
void Look(const uint8_t* set, const uint8_t* layout, uint8_t* buffer, const Known& known, int bit)
{
    if (!NamesReady()) return;
    if (!SizesAre(set, known) || Fingerprint(set) != known.print) {
        if (g_others.load(std::memory_order_relaxed) > 0) LookOther(set);
        return;
    }
    float* const v = reinterpret_cast<float*>(buffer);  // no virtual or sparse textures (SizesAre): the parameters come first
    const int floats = known.vec4s * 16u <= U32(layout + kLayoutBytes) ? static_cast<int>(known.vec4s * 4u) : 0;
    const auto inside = [floats](int place) { return place >= 0 && place < floats; };
    const int c1 = PlaceOf(set, kCoverage1);
    if (!inside(c1)) return;
    if (known.sun) {
        Count(g_sun, v[c1]);
        g_seen.fetch_or(1u << bit, std::memory_order_relaxed);
        return;
    }
    const int c2 = PlaceOf(set, kCoverage2), alt = PlaceOf(set, kAltitude2), mask = StormMaskPlace(set);
    if (!inside(c2) || !inside(alt) || !inside(mask) || !inside(PlaceOf(set, kStorm)) || !inside(PlaceOf(set, kStormCoverage2))) return;
    g_seen.fetch_or(1u << bit, std::memory_order_relaxed);
    Count(g_layer1, v[c1]);
    Repair(v[c2], v[alt], v[mask], g_mode.load(std::memory_order_relaxed));
}
__declspec(noinline) void LookGuarded(const uint8_t* set, const uint8_t* layout, uint8_t* buffer, int k)
{
    __try {
        Look(set, layout, buffer, kKnown[k], k);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fault.store(true, std::memory_order_relaxed);  // off for this session (logged by the tick)
    }
}
__declspec(noinline) void LookOtherGuarded(const uint8_t* set)
{
    __try {
        LookOther(set);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_others.store(0, std::memory_order_relaxed);  // only the log line is lost
    }
}

// Every other material: the engine's function, then the two counts of its set compared with four pairs.
void FillHook(const uint8_t* set, void* context, void* stacks, const uint8_t* layout, uint8_t* buffer, uint64_t size)
{
    g_orig(set, context, stacks, layout, buffer, size);
    const int32_t n = Num(set + kEntries), p = Num(set + kParams);
    for (int k = 0; k < static_cast<int>(std::size(kKnown)); ++k) {
        if (n != kKnown[k].entries || p != kKnown[k].params) continue;
        if (!g_fault.load(std::memory_order_relaxed) && U32(layout + kLayoutBytes) != 0) {
            LookGuarded(set, layout, buffer, k);
        }
        return;
    }
    if (p >= kBigSet && g_others.load(std::memory_order_relaxed) > 0) LookOtherGuarded(set);
}

bool Fail(const char* why)
{
    Log("[clouds] CloudEmptyLayerFix: %s: not installed, the game's clouds as they are", why);
    return false;
}

// ---- the log: a few lines per session, from the monitor thread ----
int g_reports = 0;
constexpr int kMaxReports = 10;
uint64_t g_first = 0;  // when a cloud material was first met (ms)

void Describe(Counts& c, char* out, size_t size)
{
    uint64_t k[kKinds], all = 0;
    for (int i = 0; i < kKinds; ++i) all += k[i] = c.kind[i].exchange(0);
    const float least = c.least.exchange(FLT_MAX), most = c.most.exchange(-FLT_MAX);
    if (!all) {
        snprintf(out, size, "not written");
        return;
    }
    char range[64] = "";
    if (least <= most) snprintf(range, sizeof range, ", %.7g to %.7g", static_cast<double>(least), static_cast<double>(most));
    const auto u = [](uint64_t x) { return static_cast<unsigned long long>(x); };
    snprintf(out, size, "written %llu times%s: above 0 %llu, exactly 0 %llu, -0 %llu, below 0 %llu, not a number %llu, next to 0 %llu", u(all), range,
             u(k[kAbove]), u(k[kZero]), u(k[kMinusZero]), u(k[kBelow]), u(k[kNotANumber]), u(k[kTiny]));
}
void Report(const char* why)
{
    if (g_reports >= kMaxReports) return;
    ++g_reports;
    char two[256], one[256], sun[256];
    Describe(g_layer2, two, sizeof two);
    Describe(g_layer1, one, sizeof one);
    Describe(g_sun, sun, sizeof sun);
    Log("[clouds] %s (CloudEmptyLayerFix=%d): 2nd layer's coverage %s; exactly 0.2 or 0.5 (the material's defaults) %llu; empty in a storm %llu; corrected %llu",
        why, g_mode.load(), two, static_cast<unsigned long long>(g_layer2.def.exchange(0)),
        static_cast<unsigned long long>(g_layer2.storm.exchange(0)), static_cast<unsigned long long>(g_layer2.changed.exchange(0)));
    Log("[clouds] ... 1st layer's coverage %s; the sun's light function: coverage %s", one, sun);
}

}  // namespace

const char* CloudLayerFind(const GameModule& game, uint8_t** fill)
{
    *fill = nullptr;
    const auto hits = FindAll(game.text, ParsePattern(kFill));
    if (hits.size() != 1) return "the function that fills a material's parameter block (not found once)";
    uint8_t* const fn = hits[0];
    int32_t frame, arg;  // lea rbp,[r11 + frame]; mov r14,[rbp + arg]: the 5th argument is at the caller's rsp + 28h
    memcpy(&frame, fn + kFrameAt, 4);
    memcpy(&arg, fn + kBufferAt, 4);
    if (frame + arg != 0x28) return "the place of the parameter block";
    if (!game.text.Contains(fn + kSpan)) return "the function's size";
    for (const Read& r : kReads) {
        const Pattern p = ParsePattern(r.code);
        bool found = false;
        for (size_t i = 0; i + p.size() <= kSpan && !found; ++i) found = MatchesAt(fn + i, p);
        if (!found) return r.what;
    }
    *fill = fn;
    return nullptr;
}

static bool g_tried = false;  // an installation was asked for at the start
bool InstallCloudEmptyLayerFix(bool beforeGameCode)
{
    g_tried = true;
    if (g_installed.load()) return true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    uint8_t* fn = nullptr;
    if (const char* const why = CloudLayerFind(Game(), &fn)) {
        char text[160];
        snprintf(text, sizeof text, "not as expected in this game version: %s", why);
        return Fail(text);
    }
    g_fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!g_fname) return Fail("FName's constructor not found");
    // entry jump -> near stub -> FillHook; the trampoline runs the 6 moved bytes (three whole instructions, position
    // independent; r11 = rsp is taken there, as after the game's own call) and jumps back.
    uint8_t* const mem = AllocNearGame(64);
    if (!mem) return Fail("no free memory near the game's code");
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint8_t* const back = fn + kSteal;
    void* const hook = reinterpret_cast<void*>(&FillHook);
    memcpy(mem, fn, kSteal);
    memcpy(mem + kSteal, jmpAbs, 6);
    memcpy(mem + kSteal + 6, &back, 8);
    uint8_t* const stub = mem + 32;
    memcpy(stub, jmpAbs, 6);
    memcpy(stub + 6, &hook, 8);
    const int64_t rel = stub - (fn + 5);
    const int32_t rel32 = static_cast<int32_t>(rel);
    DWORD old;
    if (rel != rel32 || !VirtualProtect(mem, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("a stub is out of reach");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    uint8_t jump[kSteal] = {0xE9, 0, 0, 0, 0, 0x90};
    memcpy(jump + 1, &rel32, 4);
    g_orig = reinterpret_cast<FillFn>(mem);
    if (!WriteCode(fn, std::span<const uint8_t>(jump, kSteal))) {
        g_orig = nullptr;
        FreeOwnCode(mem);
        return Fail("could not write the entry jump");
    }
    g_installed = true;
    Log("[clouds] CloudEmptyLayerFix installed: a material's parameter block is filled at exe+0x%llX",
        static_cast<unsigned long long>(fn - Game().base));
    return true;
}

void SetCloudEmptyLayerFix(int mode)
{
    if (!g_installed.load()) {
        static bool said = false;
        if (!g_tried && mode && !said) {
            said = true;
            Log("[clouds] CloudEmptyLayerFix=%d is NOT active: it was 0 when the game started. It needs a restart of the game with the key at 1 or 2", mode);
        }
        return;
    }
    if (g_mode.load() == mode) return;
    if (g_first) Report("until this change");
    g_mode = mode;
    Log(mode == 1   ? "[clouds] CloudEmptyLayerFix=1: an empty second cloud layer is written with harmless numbers (from the game's next write of the clouds' values on)"
        : mode == 2 ? "[clouds] CloudEmptyLayerFix=2 (for tests): a coverage below 0 is written as 0, nothing else"
                    : "[clouds] CloudEmptyLayerFix=0: the game's clouds as they are");
}

void CloudEmptyLayerTick()  // monitor thread, every second
{
    static uint32_t reported = 0;
    static int step = 0;
    static bool odd = false, fault = false, other = false, none = false, names = false, asked = false;
    static const uint64_t start = GetTickCount64();
    if (!g_installed.load()) return;
    // Not before the game has started (crash at start-up in 2.0.2, OUR bug; #128, found, explained and first repaired by
    // MikalaiKryvusha in PR #129): this round can come before the game's main thread has run, and FName's constructor needs
    // the exe's C runtime and the name table.
    if (!names && GameHasStarted()) {  // looked up here until they exist; then other materials are looked at too
        const bool here = !g_names[kNames - 1].load(std::memory_order_acquire);  // false: the render thread has them already
        names = NamesReady();
        if (names) g_others = kOthers;
        if (!asked && here && GameNamesRound() > 1)  // after a late start only: this thread's first call of the game is over
            Log("[clouds] the parameters' names asked for from the monitor thread in round %u: %s", GameNamesRound(),
                names ? "there" : "not all there yet, asked again every second");
        asked = true;
    }
    if (const uint32_t u = g_unknown.load(); u && !other) {
        other = true;
        Log("[clouds] a cloud material that this fix does not know (%u values, %u parameters; a mod's or another game version's): it is left as it is",
            u >> 16, u & 0xFFFF);
    }
    if (g_fault.load() && !fault) {
        fault = true;
        Log("[clouds] CloudEmptyLayerFix: a material's data could not be read: off for this session, the game's clouds as they are");
    }
    const uint32_t seen = g_seen.load();
    for (int k = 0; k < static_cast<int>(std::size(kKnown)); ++k) {
        if (kKnown[k].sun || !(seen & ~reported & (1u << k))) continue;
        Log("[clouds] the game's cloud material found (%s)", kKnown[k].what);
        if (!g_first) g_first = GetTickCount64();
    }
    reported |= seen;
    if (!g_first) {
        if (!none && GetTickCount64() - start >= 600000) {
            none = true;
            Log("[clouds] the game's cloud material has not been met in 10 minutes: nothing corrected so far");
        }
        return;
    }
    if (g_odd.load() && !odd) {
        odd = true;
        Report("a coverage with a wrong sign met");
    }
    const uint64_t at = step == 0 ? 60 : step == 1 ? 600 : 3600ull * static_cast<uint64_t>(step - 1);  // s after the first clouds, then hourly
    if (GetTickCount64() - g_first >= at * 1000) {
        ++step;
        Report("since the clouds or the last such line");
    }
}


// ---- self-test: a set made here (no game data), its buffer and layout ----
namespace {
uint64_t* FakeFName(uint64_t* out, const wchar_t* name, int)
{
    *out = 0;
    for (uint64_t i = 0; i < kNames; ++i)
        if (!wcscmp(name, kNameText[i])) *out = 100u + i;
    return out;
}
struct FakeSet {
    uint64_t setWords[0x28];  // 8-byte words: no padding from an alignment specifier
    Entry entries[8];
    Field fields[8];
    Param params[8];
    uint8_t ops[64];
    uint64_t layoutWords[0x12];
    float buffer[12];
    int n, np, no;
    uint8_t* Set() { return reinterpret_cast<uint8_t*>(setWords); }
    uint8_t* Layout() { return reinterpret_cast<uint8_t*>(layoutWords); }
    void Array(size_t at, const void* items, int num)
    {
        // bit 0 set = the distance from the field itself, as in the game's loaded materials
        const int64_t p = ((static_cast<const uint8_t*>(items) - (Set() + at)) * (int64_t{1} << 24)) | 1;
        memcpy(Set() + at, &p, 8);
        memcpy(Set() + at + 8, &num, 4);
        memcpy(Set() + at + 12, &num, 4);
    }
    void Op(const uint8_t* code, int size)
    {
        memcpy(ops + no, code, static_cast<size_t>(size));
        entries[n] = {static_cast<uint32_t>(no), static_cast<uint32_t>(size), static_cast<uint32_t>(n), 1};
        fields[n] = {static_cast<uint32_t>(n), 0, kFloat1, {}};
        ++n;
        no += size;
    }
    // the buffer: 02_Coverage, 03_Storm, sat(10 * 03_Storm), C02_Altitude, Storm_Stratus_Coverage, 01_Coverage, 2 unused | 4 guard floats
    void Make()
    {
        memset(static_cast<void*>(this), 0, sizeof *this);
        constexpr Name order[] = {kCoverage2, kStorm, kAltitude2, kStormCoverage2, kCoverage1};
        for (const Name nm : order) {
            const uint32_t id = 100u + static_cast<uint32_t>(nm);
            params[np++] = {id, id, 0, -1, kGlobal, {}, kScalar, {}, 0};
        }
        const auto one = [this](uint8_t param) {
            const uint8_t c[3] = {kOpParameter, param, 0};
            Op(c, 3);
        };
        one(0);
        one(1);
        const uint8_t mask[11] = {kOpParameter, 1, 0, 2, kFloat1, 0, 0, 0x20, 0x41, 6, 25};
        Op(mask, 11);
        one(2);
        one(3);
        one(4);
        Array(kEntries, entries, n);
        Array(kFields, fields, n);
        Array(kParams, params, np);
        Array(kOpcodes, ops, no);
        Put(Set() + kBufferVec4, 2);
        Put(Layout() + kLayoutBytes, 32);
    }
    static void Put(uint8_t* at, uint32_t v) { memcpy(at, &v, 4); }
    void Values(float coverage, float storm)
    {
        const float m = storm * 10 > 1 ? 1.0f : storm * 10;
        const float v[12] = {coverage, storm, m, 0.1f, 0.6f, 0.7f, 0, 0, -7, -7, -7, -7};
        memcpy(buffer, v, sizeof v);
    }
};
}  // namespace

// One round of the monitor thread with a counting FName constructor that finds no name: how often the round called it (after
// MikalaiKryvusha's test in PR #129).
int CloudLayerTestTickCalls()
{
    static int calls;
    calls = 0;
    const FNameFn fname = g_fname;
    const bool installed = g_installed.exchange(true);
    uint64_t kept[kNames];
    for (int i = 0; i < kNames; ++i) kept[i] = g_names[i].exchange(0);
    g_fname = [](uint64_t* out, const wchar_t*, int) {
        ++calls;
        *out = 0;
        return out;
    };
    CloudEmptyLayerTick();
    g_fname = fname;
    for (int i = 0; i < kNames; ++i) g_names[i] = kept[i];
    g_installed = installed;
    return calls;
}

uint64_t CloudLayerTestFingerprint()  // of the made set: compared with the number the offline script gives for the same one
{
    static FakeSet s;
    s.Make();
    return Fingerprint(s.Set());
}

int CloudLayerTestLogic()  // 0 = all passed, else a bit per failed case
{
    static FakeSet s;
    const FNameFn fname = g_fname;
    const int mode = g_mode.load();
    uint64_t names[kNames];
    for (int i = 0; i < kNames; ++i) names[i] = g_names[i].exchange(0);
    g_fname = &FakeFName;
    s.Make();
    Known known{s.n, s.np, static_cast<uint32_t>(s.no), 2, Fingerprint(s.Set()), false, "test"};
    int bad = 0;
    float before[12];
    const auto run = [&](int m, float coverage, float storm) {
        g_mode = m;
        s.Values(coverage, storm);
        memcpy(before, s.buffer, sizeof before);
        Look(s.Set(), s.Layout(), reinterpret_cast<uint8_t*>(s.buffer), known, 31);
    };
    // only the coverage (float 0) and the altitude (float 3) may differ, and they must be these, bit for bit
    const auto want = [&](int bit, float coverage, float altitude) {
        before[0] = coverage;
        before[3] = altitude;
        if (memcmp(before, s.buffer, sizeof before) != 0) bad |= 1 << bit;
    };
    const auto test = [&](int bit, int m, float coverage, float storm, float wantCoverage, float wantAltitude) {
        run(m, coverage, storm);
        want(bit, wantCoverage, wantAltitude);
    };
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN(), kLeast = std::numeric_limits<float>::denorm_min(), kAlt = 0.1f;
    for (const float c : {0.0f, -0.0f, -1e-6f, -0.5f, kNan, kLeast, 1e-30f, 1e-6f, 0.2f, 0.65f})
        for (const float storm : {0.0f, 0.001f, 1.0f}) test(0, 0, c, storm, c, kAlt);  // key 0: bit for bit
    for (const float c : {0.0f, -0.0f, -1e-30f, -1e-6f, -0.5f, kNan, kLeast, -kLeast}) test(1, 1, c, 0, kCoverage, kAltitude);
    for (const float storm : {0.0f, 0.001f, 1.0f}) {
        for (const float c : {FLT_MIN, 1e-30f, 1e-7f, 1e-6f, 0.2f, 0.65f, 1.0f})
            for (const int m : {1, 2}) test(2, m, c, storm, c, kAlt);  // above 0: never touched
        for (const float c : {-0.0f, -1e-6f, -0.5f, -kLeast}) test(5, 2, c, storm, 0.0f, kAlt);
        for (const float c : {0.0f, kNan, kLeast}) test(6, 2, c, storm, c, kAlt);
        if (storm == 0) continue;
        for (const float c : {-0.0f, -1e-6f, kNan}) test(3, 1, c, storm, 0.0f, kAlt);  // a storm: the sign only
        for (const float c : {0.0f, kLeast}) test(4, 1, c, storm, c, kAlt);
    }
    // not the known material: another program, another name, a buffer too small, virtual textures before the parameters
    known.print ^= 1;
    test(7, 1, -1e-6f, 0, -1e-6f, kAlt);
    known.print ^= 1;
    s.params[2].name = 999;
    test(8, 1, -1e-6f, 0, -1e-6f, kAlt);
    s.params[2].name = 100u + static_cast<uint32_t>(kAltitude2);
    s.params[0].number = 1;
    test(9, 1, -1e-6f, 0, -1e-6f, kAlt);
    s.params[0].number = 0;
    FakeSet::Put(s.Layout() + kLayoutBytes, 16);
    test(10, 1, -1e-6f, 0, -1e-6f, kAlt);
    FakeSet::Put(s.Layout() + kLayoutBytes, 32);
    FakeSet::Put(s.Set() + kStackNum, 1);
    test(11, 1, -1e-6f, 0, -1e-6f, kAlt);
    FakeSet::Put(s.Set() + kStackNum, 0);
    s.fields[3].place = 4;  // the altitude at another place of the buffer: found there, not at a fixed one
    s.fields[4].place = 3;
    known.print = Fingerprint(s.Set());
    run(1, -1e-6f, 0);
    if (s.buffer[0] != kCoverage || s.buffer[4] != kAltitude || s.buffer[3] != kAlt) bad |= 1 << 12;
    s.fields[3].place = 3;
    s.fields[4].place = 4;
    known.print = Fingerprint(s.Set());
    test(13, 1, -1e-6f, 0, kCoverage, kAltitude);  // and as at the start
    // a material that is not known: named once if it has the second layer's two parameters, else not
    const int others = g_others.exchange(kOthers);
    for (auto& slot : g_othersSeen) slot = 0;
    g_unknown = 0;
    s.params[0].name = 999;
    LookOther(s.Set());
    if (g_unknown.load() || g_others.load() != kOthers - 1) bad |= 1 << 19;
    s.params[0].name = 100u + static_cast<uint32_t>(kCoverage2);
    LookOther(s.Set());  // the same sizes: not searched again
    if (g_unknown.load() || g_others.load() != kOthers - 1) bad |= 1 << 20;
    for (auto& slot : g_othersSeen) slot = 0;
    LookOther(s.Set());
    if (g_unknown.load() != (static_cast<uint32_t>(s.n) << 16 | static_cast<uint32_t>(s.np)) || g_others.load() != 0) bad |= 1 << 21;
    for (auto& slot : g_othersSeen) slot = 0;
    g_unknown = 0;
    g_others = others;
    g_fname = fname;
    g_mode = mode;
    for (int i = 0; i < kNames; ++i) g_names[i] = names[i];
    g_seen = 0;
    g_odd = false;
    for (Counts* const c : {&g_layer2, &g_layer1, &g_sun}) {
        char text[256];
        Describe(*c, text, sizeof text);
        c->def = 0;
        c->storm = 0;
        c->changed = 0;
    }
    return bad;
}

}  // namespace opf
