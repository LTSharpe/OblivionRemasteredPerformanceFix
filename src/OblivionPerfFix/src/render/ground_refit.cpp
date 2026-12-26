// LandscapeRtRefitSkip (S-046), the exact half: which ground sections really need a refit for ray tracing.
//
// For ray tracing the engine keeps a mesh of every ground section, made from the height map by a compute shader. Sections of
// the nearest detail level are made again (16384 corners each) and their acceleration structure refitted EVERY frame, changed
// or not (r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame 0; UE 5.3 to 5.7 and ue5-main all do; 5.6 added the off
// switch, -1). The other levels are refitted only when the engine sees a change: the section's level, the fraction of it, the
// height map's streamed size, the textures of a ground material that moves vertices.
//
// With -1 alone the nearest sections would follow the same checks, but the shader reads one thing more, which they do not cover:
// the levels of the four neighbours (LandscapeVertexFactory.ush: from its middle to a border a section blends to
// max(own level, the neighbour's)). A section whose own level stands still at 0 while a neighbour's changes would keep an old
// border. So here the neighbours are part of the question.
//
// How: FLandscapeComponentSceneProxy::GetDynamicRayTracingInstances asks GetSectionLODValue once per section and frame, only to
// compare the answer with the one of the last refit (refit if they differ by more than ...FractionalLODUpdateThreshold, 0).
// That one call is redirected. For a section of the nearest level the answer becomes a number made from all the levels the
// shader uses (own, and max(own, neighbour) of the four, neighbours outside the map read as the shader does): another number =
// something the mesh depends on changed. No state, no timer, no camera or player position: the refit comes in the frame
// of the change, at any speed, after a jump, in a free camera. Two different sets of levels give the same number once in 10^9.
// Sections of other levels: the game's answer. Always refitted, as in the game: a section whose material moves its vertices
// (the engine notes a texture hash for those only; it is 0 for one without any plain 2D texture, which would be missed: the
// game's own ground never moves its vertices), every nearest section while the threshold or
// ...DetectTextureStreaming is not the game's, and anything that does not look as expected.
// What is left unwatched is what the engine leaves unwatched for its other levels too: the contents of the height map at an
// unchanged size (only an editor writes them) and the height scale (fixed).
//
// Found by bytes; all offsets are the ones in those bytes. Not found: the key does nothing and says so. Installed when the key
// is first on (one call, written atomically), then live.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// mov eax,[rsp+24h] (the level); cmp eax,[LODsUpdateEveryFrame]; mov eax,[rbp-70h]; setle r12b (refit); cmp [r15+rsi+20h],al; je
constexpr char kForced[] = "8B 44 24 24 3B 05 ?? ?? ?? ?? 8B 45 90 41 0F 9E C4 41 38 44 37 20 74";
// mov r8,[rdi+318h] (the section's place); mov rcx,r14 (render system); mov rdx,[rbp-30h] (view); call GetSectionLODValue;
// movss xmm1,[r15+rsi+24h] (the last refit's); subss xmm1,xmm0; andps xmm1,xmm6; comiss xmm1,[threshold]; jbe;
// movss [r15+rsi+24h],xmm0; mov r12b,1; cmp [DetectTextureStreaming],0; jle
constexpr char kAsk[] =
    "4C 8B 87 18 03 00 00 49 8B CE 48 8B 55 D0 E8 ?? ?? ?? ?? F3 41 0F 10 4C 37 24 F3 0F 5C C8 0F 54 CE 0F 2F 0D ?? ?? ?? ?? 76 0A "
    "F3 41 0F 11 44 37 24 41 B4 01 83 3D ?? ?? ?? ?? 00 0F 8E";
constexpr size_t kAskCall = 14, kAskThreshold = 33, kAskDetect = 52;
// cmp [r15+rsi+2Ch],eax; je; mov r12b,1; mov [r15+rsi+2Ch],eax: the texture hash, only for a material that moves vertices
constexpr char kHash[] = "41 39 44 37 2C 74 08 41 B4 01 41 89 44 37 2C";
constexpr size_t kSpan = 0x200;                       // all three lie this close together, in this order
// GetSectionLODValue's end: (y - MinY) * SizeX - MinX + x, then the float at that index
constexpr char kLevelEnd[] = "8B 44 24 44 48 83 C2 10 2B 47 08 0F AF 47 0C 48 8B 0A 2B 47 04 03 C3";
constexpr size_t kLevelSpan = 0xC0;
constexpr size_t kMin = 0x04, kSize = 0x0C;           // FLandscapeRenderSystem: two pairs of int32
constexpr size_t kStateLevel = 0x24, kStateHash = 0x2C;  // FLandscapeSectionRayTracingState
constexpr float kAgainA = 1e12f, kAgainB = 2e12f;     // "refit": the two take turns, further apart than any threshold

using LevelFn = float (*)(const uint8_t* system, const void* view, uint64_t place);

GroundRefitSites g;
LevelFn g_level = nullptr;
bool g_tried = false;
std::atomic<bool> g_installed{false};
std::atomic<int> g_mode{0};
std::atomic<uint64_t> s_near{0}, s_same{0}, s_moving{0}, s_odd{0};

template <class T> T At(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}

float Again(const uint8_t* state) { return At<float>(state, kStateLevel) == kAgainA ? kAgainB : kAgainA; }


// Any set of levels -> a positive float between 2^-63 and 2^64; two of them never differ by less than 2^-86.
float Number(const float levels[5])
{
    uint64_t h = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 5; ++i) {
        uint32_t bits;
        memcpy(&bits, &levels[i], 4);
        h = (h ^ bits) * 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
    }
    const uint32_t out = static_cast<uint32_t>(h >> 34) + (64u << 23);
    float f;
    memcpy(&f, &out, 4);
    return f;
}

// in place of the call of GetSectionLODValue; the stub adds the section's ray tracing state. Render thread.
float LevelHook(const uint8_t* system, const void* view, uint64_t place, const uint8_t* state)
{
    float own = g_level(system, view, place);
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!mode || !(own < 1.f)) return own;
    s_near.fetch_add(1, std::memory_order_relaxed);
    if (At<uint32_t>(state, kStateHash) != 0) {
        s_moving.fetch_add(1, std::memory_order_relaxed);
        return Again(state);
    }
    const int32_t x = static_cast<int32_t>(place), y = static_cast<int32_t>(place >> 32);
    const int32_t minX = At<int32_t>(system, kMin), minY = At<int32_t>(system, kMin + 4), sizeX = At<int32_t>(system, kSize),
                  sizeY = At<int32_t>(system, kSize + 4);
    if (*g.threshold != 0.f || *g.detect <= 0 || sizeX < 1 || sizeY < 1 || sizeX > 0x4000 || sizeY > 0x4000 || x < minX || y < minY ||
        x - minX >= sizeX || y - minY >= sizeY) {
        s_odd.fetch_add(1, std::memory_order_relaxed);
        return Again(state);
    }
    float levels[5] = {own, own, own, own, own};
    const int32_t next[4][2] = {{x, y - 1}, {x - 1, y}, {x + 1, y}, {x, y + 1}};
    for (int i = 0; i < 4; ++i) {
        const int32_t nx = next[i][0], ny = next[i][1];
        if (nx < minX || ny < minY || nx - minX >= sizeX || ny - minY >= sizeY) continue;  // the shader takes the section itself
        float level = g_level(system, view, static_cast<uint32_t>(nx) | static_cast<uint64_t>(static_cast<uint32_t>(ny)) << 32);
        if (level > own) levels[i + 1] = level;
    }
    const float number = Number(levels);
    if (number == At<float>(state, kStateLevel)) s_same.fetch_add(1, std::memory_order_relaxed);
    return number;
}

bool Install()
{
    const auto fail = [](const char* why) { Log("[groundrt] %s: LandscapeRtRefitSkip unavailable", why); return false; };
    const GameModule& game = Game();
    GroundRefitSites s;
    if (const char* const why = GroundRefitFind(game, &s)) return fail(why);
    if (!WriteCodeAtomicFits(s.call, 5)) return fail("the question for a section's level cannot be patched while the game runs");
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return fail("no free memory near the game's code");
    // lea r9,[r15+rsi] (the section's state, as the caller addresses it); jmp the hook
    const uint8_t code[] = {0x4D, 0x8D, 0x0C, 0x37, 0xFF, 0x25, 0, 0, 0, 0};
    void* const hook = reinterpret_cast<void*>(&LevelHook);
    memcpy(stub, code, sizeof code);
    memcpy(stub + sizeof code, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) { FreeOwnCode(stub); return fail("the stub's protection"); }
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    const int64_t rel = stub - (s.call + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(stub); return fail("the stub is out of reach"); }
    uint8_t patch[5] = {0xE8};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    g = s;
    g_level = reinterpret_cast<LevelFn>(s.level);
    if (!WriteCodeAtomic(s.call, patch)) { FreeOwnCode(stub); return fail("could not patch the question for a section's level"); }
    Log("[groundrt] the question for a ground section's level exe+0x%X (exe+0x%X): installed", static_cast<unsigned>(s.call - game.base),
        static_cast<unsigned>(s.level - game.base));
    return true;
}

}  // namespace

const char* GroundRefitFind(const GameModule& game, GroundRefitSites* out)
{
    GroundRefitSites s;
    const auto asks = FindAll(game.text, ParsePattern(kAsk));
    if (asks.size() != 1) return "the ground's question for a section's level not found";
    uint8_t* const ask = asks[0];
    if (!game.text.Contains(ask - kSpan) || !game.text.Contains(ask + kSpan)) return "the ground's code is cut off";
    const auto forced = FindAll({ask - kSpan, ask}, ParsePattern(kForced));
    const auto hash = FindAll({ask, ask + kSpan}, ParsePattern(kHash));
    if (forced.size() != 1 || hash.size() != 1) return "the ground's refit checks not as known";
    s.call = ask + kAskCall;
    s.level = RipTarget(s.call, 1, 5);
    s.everyFrame = reinterpret_cast<const int32_t*>(RipTarget(forced[0] + 4, 2, 6));
    s.threshold = reinterpret_cast<const float*>(RipTarget(ask + kAskThreshold, 3, 7));
    s.detect = reinterpret_cast<const int32_t*>(RipTarget(ask + kAskDetect, 2, 7));
    if (!game.text.Contains(s.level) || !game.text.Contains(s.level + kLevelSpan) ||
        FindAll({s.level, s.level + kLevelSpan}, ParsePattern(kLevelEnd)).size() != 1)
        return "the answer to it not as known";
    for (const void* p : {static_cast<const void*>(s.everyFrame), static_cast<const void*>(s.threshold), static_cast<const void*>(s.detect)})
        if (!game.data.Contains(static_cast<const uint8_t*>(p))) return "the ground's variables not where expected";
    *out = s;
    return nullptr;
}

// Monitor thread, every second. True: installed, so the game may stop refitting every nearest section.
bool SetGroundRefit(int mode)
{
    if (mode && !g_tried) {
        g_tried = true;
        g_installed.store(Install(), std::memory_order_release);
    }
    g_mode.store(mode, std::memory_order_relaxed);
    return g_installed.load(std::memory_order_relaxed);
}

void LogGroundRefitStats()
{
    const uint64_t near_ = s_near.exchange(0), same = s_same.exchange(0), moving = s_moving.exchange(0), odd = s_odd.exchange(0);
    if (!near_) return;
    Log("[groundrt] nearest ground sections since the last report: %llu, left alone %llu (%.0f %%); refitted as in the game: %llu with a material that "
        "moves vertices, %llu not as expected", near_, same, 100.0 * static_cast<double>(same) / static_cast<double>(near_), moving, odd);
}

// self-test: a fake answer function and variables (null: back to nothing)
void GroundRefitTestSetup(void* level, const float* threshold, const int32_t* detect, int mode)
{
    g_level = reinterpret_cast<LevelFn>(level);
    g = {};
    g.threshold = threshold;
    g.detect = detect;
    g_mode = mode;
    s_near = s_same = s_moving = s_odd = 0;
}
float GroundRefitTestAsk(const uint8_t* system, uint64_t place, const uint8_t* state) { return LevelHook(system, nullptr, place, state); }

}  // namespace opf
