// LightShaftZeroSkip (S-046): the sun's light shafts are worked out in full also when they cannot change the picture: a glow of strength 0
// that is added, and a shading of exactly 1 that the fog is multiplied with. The game's rainy weathers set these values, and a sun far
// outside the picture has no glow either. 0 = the game's way; 1 = passes without effect are left out; 2 = nothing is left out, the
// lights' values are logged. Installed at start-up, then live.
//
// How: the main render function's two calls (UE 5.3 LightShaftRendering.cpp) lead to us:
//  - RenderLightShaftOcclusion returns a texture; without one the fog takes the engine's white picture, which is the same 1 everywhere;
//  - RenderLightShaftBloom adds its picture to the scene.
// In every frame, before anything is drawn, each directional light (the sun, the moon, lightning) is asked the way the engine asks it: is
// the effect on, is the light in front of the camera, in each view. Then the shader's own numbers decide:
//  - shading: lerp(darkness, 1, x) is 1 for every x if darkness is 1;
//  - glow: brightness clamped to a maximum of 0, or a scale of 0, is 0; and so is everything farther than half a picture from the light
//    (the shader fades the glow out there), so a light more than 0.55 of a picture outside the frame gives none.
// A call is left out only if every light that would draw, in every view, has been without effect for 32 frames in a row that were really
// drawn. One light with any effect, and the game's own call runs, for all lights (the shading of several lights ends in one picture).
//
// Starting again. The engine smooths the glow over time with the last picture. After 32 frames of nothing that picture is black, and it stays
// black, just as it would have in the game: so the first glow afterwards is blended exactly as it is without the key, and the old
// picture must not be thrown away. The shading's old picture is not nothing: the game keeps it going although its effect is 0, and with the
// passes left out it stands still, perhaps for minutes, and also across a camera cut (the engine only looks for one when it draws). So
// with every shading left out, the view's old picture is marked as not usable, by the mark the engine itself tests beside the camera cut
// (FTemporalAAHistory::OutputSliceIndex); the engine clears it when it stores the next picture. The mark is in the view's own memory, so it
// holds whatever happens to the key meanwhile. The first shading afterwards starts from its own picture, as after a camera cut. The game's
// would be smoothed already (1/64 of the new picture per frame), so for a few seconds the fog can differ by a trace at fine edges, only as far
// as the darkness has moved away from 1.
// While the world is paused but still drawn, the engine stores no next picture (5.3 TemporalAA.cpp, SceneVisibility.cpp), so the mark
// stays: if the darkness falls below 1 in such a pause, every paused frame starts anew and the shading is smoothed only after the
// pause. The jitter stands still in a pause too, so the picture is steady. Whether the game ever does this is not known.
//
// The count of 32 goes by the addresses of the light and the view's memory. A new view at an old one's address within 2 s would take over its
// count. It still leaves out only what has no effect in that frame; its first glow would be drawn unblended.
//
// Never left out: with a light in a view without a memory of its own (pictures taken once), and the glow when r.LightShaftRenderToSeparateTranslucency
// draws it into another picture, which others may then expect.
//
// Epic draws them always, in 5.7 too. Render thread: the hooks. Monitor thread: the key and the statistics.
#include "site_patch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace opf {
namespace {

constexpr char kTag[] = "shafts";
constexpr uint32_t kWait = 32;                  // drawn frames without effect before the first one left out
constexpr float kFar = 0.55f;                   // the shader's glow ends at 0.5

constexpr char kOcclusionCall[] = "F7 83 94 00 00 00 00 00 10 00 74 11 4D 8B C5 49 8B D4 48 8B CB E8 ?? ?? ?? ?? 48 8B F8";
constexpr size_t kOcclusionCallAt = 0x15;
constexpr char kBloomCall[] = "F7 83 94 00 00 00 00 00 10 00 74 15 4C 8D 8D A0 25 00 00 4D 8B C5 49 8B D4 48 8B CB E8";
constexpr size_t kBloomCallAt = 0x1C;
constexpr char kOcclusion[] = "4C 89 44 24 18 48 89 54 24 10 55 53 56 41 55 41 56 48 8D AC 24 C0 FE FF FF 48 81 EC 40 02 00 00";
constexpr size_t kOcclusionSize = 0x68F;
constexpr char kBloom[] = "4C 8B DC 55 57 41 56 41 57 49 8D AB 08 FD FF FF 48 81 EC D8 03 00 00";
constexpr size_t kBloomSize = 0xB6D;
// in the first function: every place read below, as the engine reads it
constexpr char kQuality[] = "44 39 35 ?? ?? ?? ?? 41 8B F6 40 88 B5 70 01 00 00";  // r.LightShaftQuality
constexpr char kIterate[] = "49 8B 4D 58 48 8D 55 38 48 81 C1 00 23 00 00 E8";     // the renderer's scene +58h, its lights +2300h
constexpr char kProject[] = "FF 90 A0 00 00 00 48 8D 55 60 49 8B CE 4C 8B C0 E8 ?? ?? ?? ?? 45 8B BD 50 05 00 00 F2 0F 10 40 18";
constexpr char kParams[] = "48 8D 8D B0 00 00 00 48 89 44 24 20 E8";
constexpr const char* kOcclusionReads[] = {
    "25 00 20 10 00 3D 00 20 10 00",                             // show flags +94h: light shafts and lighting
    "48 C1 E2 06 48 8B 08 48 8B 44 0A 30",                       // a light's entry: 40h bytes, the light at +30h
    "48 8B 78 28",                                               // its proxy +28h
    "0F B6 87 00 02 00 00",                                      // the proxy's type +200h, 0 = directional
    "4C 8D 45 08 48 8D 55 0C 48 8B CF FF 90 98 00 00 00 84 C0",  // vtable +98h: (darkness, depth range) -> on
    "41 83 BD 50 05 00 00 00",                                   // the number of views
    "4D 8B B5 48 05 00 00",                                      // the views
    "41 0F 10 86 E8 0A 00 00",                                   // the camera's place in a view
    "48 8B BD 80 01 00 00",                                      // the scene textures (third argument) ...
    "48 8B 7F 10",                                               // ... their size +10h
    "49 8B 4E 18 4C 8D 8D B0 00 00 00",                          // the view's state +18h
    "48 81 C6 B0 C0 00 00",                                      // the size of a view
};
constexpr char kList[] = "8B 59 28 4C 8D 51 10";                 // the light list: length +28h, the used places' bits +10h ...
constexpr char kListLong[] = "49 8B 42 10 48 85 C0 4C 0F 45 D0"; // ... or behind the pointer +20h
constexpr char kProjectFn[] = "48 83 EC 28 66 41 0F 10 20 48 8B C2";
// the shading's old picture: in the view's state, handed on through one function to the smoothing pass
constexpr char kOldShading[] = "49 8B 4E 18 4C 8D 8D B0 00 00 00 0F 10 44 24 58 48 85 C9 48 8B 95 78 01 00 00 F2 0F 10 4C 24 68 4D 8B C6 48 8D 81 70 13 00 00";
constexpr char kSetupCall[] = "48 89 44 24 38 48 8D 45 B0 48 89 44 24 30 48 8D 44 24 70 48 89 44 24 28 48 8B 85 80 01 00 00 0F 11 45 B0 4C 89 7D F8 0F 10 45 20 "
                              "48 8B 80 60 01 00 00 48 89 44 24 20 48 89 7D F0 0F 11 44 24 70 F2 0F 11 4D 80 E8";
constexpr size_t kSetupCallAt = 0x45, kSetupSize = 0x236;
constexpr char kSetupTakes[] = "48 8B B5 A8 00 00 00 48 85 F6 0F 84";                       // its eighth argument, may be null ...
constexpr char kSmoothCall[] = "48 89 74 24 28 89 45 98 48 8D 4D D8";                       // ... is both the old picture and the place for the new one
constexpr char kSmoothCall2[] = "48 89 7D B0 48 89 74 24 20 E8 ?? ?? ?? ?? 0F 10 08 F2 0F 10 40 10";
constexpr size_t kSmoothCallAt = 9, kSmoothSize = 0x1219;
constexpr char kOldTested[] = "48 8B 85 B0 01 00 00 83 FA 02 0F 96 44 24 40 48 83 38 00 74 13 83 78 30 00 75 0D 80 BB ?? ?? 00 00 00 75 04 32 C0";  // no picture, the mark +30h, a camera cut
constexpr char kOldCleared[] = "48 8D 56 18 48 89 02 48 8B 85 90 00 00 00 48 89 46 20 48 8B 85 98 00 00 00 48 89 46 28 8B 85 A0 00 00 00 48 89 55 10 48 8D 56 20 89 46 30";  // size +18h, frame +20h, the mark
constexpr const char* kBloomReads[] = {
    "F6 82 E4 00 00 00 04",                                      // the light's glow is on: +E4h bit 2
    "41 80 BE A0 01 00 00 00",                                   // transparent things after the depth of field
};
constexpr char kSeparate[] = "83 3D ?? ?? ?? ?? 00 0F 84 A9 00 00 00 48 8B 75 A0";  // r.LightShaftRenderToSeparateTranslucency
constexpr size_t kParamsSize = 0x3C6;
constexpr const char* kParamReads[] = {
    "49 8B 70 28",                                               // the light's proxy
    "49 8B E8",                                                  // rbp = the light
    "8B 85 F0 00 00 00",                                         // the glow's largest brightness +F0h
    "F3 0F 10 85 E8 00 00 00",                                   // its scale +E8h
};

constexpr size_t kRendererScene = 0x58, kShowFlags = 0x94, kViews = 0x548, kViewCount = 0x550, kViewSize = 0xC0B0;
constexpr uint32_t kShafts = 0x102000;
constexpr size_t kLights = 0x2300, kEntrySize = 0x40, kEntryLight = 0x30;
constexpr size_t kViewState = 0x18, kViewOrigin = 0xAE8;
constexpr size_t kLightProxy = 0x28, kBloomOn = 0xE4, kBloomScale = 0xE8, kBloomThreshold = 0xEC, kBloomMax = 0xF0, kProxyType = 0x200;
constexpr size_t kExtent = 0x10;
constexpr size_t kOldPicture = 0x1370, kOldSize = 0x18, kOldMark = 0x30;  // in a view's state; the picture itself is at +0

using OcclusionFn = void* (*)(void* renderer, void* graph, void* textures);
using BloomFn = void* (*)(void* renderer, void* graph, void* textures, void* translucency);
struct alignas(16) Double4 { double x, y, z, w; };
using ShadingFn = bool (*)(const void* proxy, float* darkness, float* range);
using PlaceFn = const Double4* (*)(const void* proxy, Double4* out, const double* origin);
using ProjectFn = const Double4* (*)(const void* view, Double4* out, const Double4* place);

struct Sites {
    uint8_t *occlusionCall = nullptr, *bloomCall = nullptr, *occlusion = nullptr, *bloom = nullptr, *project = nullptr;
    const int32_t *quality = nullptr, *separate = nullptr;
};
Sites g;
OcclusionFn g_occlusion = nullptr;
BloomFn g_bloom = nullptr;
ProjectFn g_project = nullptr;
bool g_installed = false;
std::atomic<int> g_mode{0};
std::atomic<uint32_t> g_epoch{0};               // one more at each change of the key: old counts no longer hold
std::atomic<const char*> g_refused{nullptr};

enum Kind { kShading, kGlow };
struct Run { const void *light = nullptr, *state = nullptr; uint64_t at = 0; uint32_t epoch = 0, frames = 0; Kind kind = kShading; };
constexpr int kRuns = 64;
Run g_runs[kRuns];                              // render thread
constexpr uint64_t kForget = 2000;              // ms a light in a view was not asked about: count again

struct Seen {                                   // a light's values, for the log
    const void* light = nullptr;
    uint64_t at = 0;
    float bloomMax = 0, bloomScale = 0, threshold = 0, darkness = 0, away = 0;
    bool glowOn = false, shadingOn = false, front = false, glowNothing = false, shadingNothing = false;
    bool Same(const Seen& o) const { return light == o.light && glowOn == o.glowOn && shadingOn == o.shadingOn && front == o.front && glowNothing == o.glowNothing && shadingNothing == o.shadingNothing; }
};
constexpr int kSeen = 6;
struct Sums { uint64_t asked[2] = {}, drawn[2] = {}, skipped[2] = {}, separate = 0; };
SRWLOCK g_lock = SRWLOCK_INIT;                  // the next two
Seen g_seen[kSeen];
Sums g_sums;
int g_seenMode = 0;                             // monitor thread, as the next two
const char* g_seenRefused = nullptr;
Seen g_logged[kSeen];

template <class T>
T At(const void* p, size_t off) { T v; memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v); return v; }

// The frames in a row in which this light drew nothing in this view, before this one; counts this one.
uint32_t Count(const void* light, const void* state, Kind kind, bool nothing, uint64_t now, uint32_t epoch)
{
    Run* r = nullptr;
    Run* oldest = &g_runs[0];
    for (Run& x : g_runs) {
        if (x.light == light && x.state == state && x.kind == kind) { r = &x; break; }
        if (x.at < oldest->at) oldest = &x;
    }
    if (!r) { r = oldest; *r = Run{light, state, now, epoch, 0, kind}; }
    if (r->epoch != epoch || now - r->at > kForget) r->frames = 0;
    r->epoch = epoch;
    r->at = now;
    const uint32_t before = r->frames;
    r->frames = nothing ? (std::min)(before + 1, kWait) : 0;
    return before;
}
void Touch(const void* light, const void* state, Kind kind, uint64_t now, uint32_t epoch)  // behind the camera: nothing drawn, nothing changes
{
    for (Run& x : g_runs)
        if (x.light == light && x.state == state && x.kind == kind && x.epoch == epoch && now - x.at <= kForget) x.at = now;
}

// How far the light is outside the picture, in the shader's measure (picture widths).
float Away(const Double4& p, int32_t width, int32_t height)
{
    const float w = static_cast<float>(p.w), x = std::fabs(static_cast<float>(p.x) / w), y = std::fabs(static_cast<float>(p.y) / w);
    const float dx = x > 1.f ? (x - 1.f) * .5f : 0.f;
    const float dy = y > 1.f ? (y - 1.f) * .5f * static_cast<float>(height) / static_cast<float>(width) : 0.f;
    return std::sqrt(dx * dx + dy * dy);
}

struct Answer { uint32_t draws = 0; uint64_t views = 0; bool nothing = true; const char* why = nullptr; int seen = 0; Seen list[kSeen]; };

// Asks every directional light in every view. (No C++ objects: __try needs a plain frame.)
void Ask(const void* renderer, const void* textures, Kind kind, uint64_t now, uint32_t epoch, Answer* a)
{
    __try {
        const uint8_t* const lights = At<const uint8_t*>(renderer, kRendererScene) + kLights;
        const uint8_t* const views = At<const uint8_t*>(renderer, kViews);
        const int32_t viewCount = At<int32_t>(renderer, kViewCount), places = At<int32_t>(lights, 0x28);
        const int32_t width = At<int32_t>(textures, kExtent), height = At<int32_t>(textures, kExtent + 4);
        if (!views || viewCount < 1 || viewCount > 64 || places < 0 || places > 1 << 20 || width < 1 || height < 1 || width > 32768 || height > 32768) {
            a->why = "the views or lights are not where they should be";
            return;
        }
        const uint8_t* const entries = At<const uint8_t*>(lights, 0);
        const uint32_t* bits = At<const uint32_t*>(lights, 0x20);
        if (!bits) {
            bits = reinterpret_cast<const uint32_t*>(lights + 0x10);
            if (places > 128) { a->why = "the light list is not as known"; return; }
        }
        for (int32_t i = 0; i < places; ++i) {
            if (!(bits[i / 32] >> (i % 32) & 1)) continue;
            const uint8_t* const light = At<const uint8_t*>(entries, i * kEntrySize + kEntryLight);
            const uint8_t* const proxy = At<const uint8_t*>(light, kLightProxy);
            if (proxy[kProxyType] != 0) continue;
            const uint8_t* const vt = At<const uint8_t*>(proxy, 0);
            Seen s;
            float range = 0;
            s.light = light;
            s.at = now;
            s.shadingOn = At<ShadingFn>(vt, 0x98)(proxy, &s.darkness, &range);
            s.glowOn = (light[kBloomOn] & 4) != 0;
            s.bloomScale = At<float>(light, kBloomScale);
            s.threshold = At<float>(light, kBloomThreshold);
            s.bloomMax = At<float>(light, kBloomMax);
            s.shadingNothing = s.darkness == 1.f;
            const bool on = kind == kGlow ? s.glowOn : s.shadingOn;
            for (int32_t v = 0; v < viewCount; ++v) {
                const uint8_t* const view = views + v * kViewSize;
                const void* const state = At<const void*>(view, kViewState);
                double origin[4] = {};
                memcpy(origin, view + kViewOrigin, 24);
                Double4 place{}, screen{};
                const Double4* const p = g_project(view, &screen, At<PlaceFn>(vt, 0xA0)(proxy, &place, origin));
                const bool front = static_cast<float>(p->w) > 0.f;
                const float away = front ? Away(*p, width, height) : 0.f;
                const bool glowNothing = s.bloomMax == 0.f || s.bloomScale == 0.f || away >= kFar;
                if (v == 0) { s.front = front; s.away = away; s.glowNothing = glowNothing; }
                const void* const key = At<const void*>(proxy, 0x10);  // the component: the engine's own key for the old picture
                if (!on || !front) { Touch(key, state, kind, now, epoch); continue; }
                ++a->draws;
                a->views |= 1ull << v;
                const bool nothing = kind == kGlow ? glowNothing : s.shadingNothing;
                if (!state) a->nothing = false;
                else if (Count(key, state, kind, nothing, now, epoch) < kWait || !nothing) a->nothing = false;
            }
            if (a->seen < kSeen) a->list[a->seen++] = s;
        }
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        a->why = "the lights could not be read";
    }
}

// The shading is left out in these views: their old pictures will not fit when it returns. The mark makes the engine start anew.
const char* MarkOldShading(const void* renderer, uint64_t views)
{
    __try {
        for (const uint8_t* view = At<const uint8_t*>(renderer, kViews); views; views >>= 1, view += kViewSize) {
            if (!(views & 1)) continue;
            uint8_t* const old = At<uint8_t*>(view, kViewState) + kOldPicture;
            if (!At<const void*>(old, 0)) continue;  // none: the engine starts anew by itself
            const int32_t width = At<int32_t>(old, kOldSize), height = At<int32_t>(old, kOldSize + 4), mark = At<int32_t>(old, kOldMark);
            if (width < 1 || height < 1 || width > 32768 || height > 32768 || mark < 0 || mark > 1) return "the shading's old picture is not where it should be";
            constexpr int32_t one = 1;
            memcpy(old + kOldMark, &one, sizeof one);
        }
        return nullptr;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return "the shading's old picture could not be read";
    }
}

// Whether this call can be left out.
bool WithoutEffect(const void* renderer, const void* textures, Kind kind, uint64_t now)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!mode || !renderer || !textures || g_refused.load(std::memory_order_relaxed)) return false;
    if (!*g.quality || (At<uint32_t>(renderer, kShowFlags) & kShafts) != kShafts) return false;  // the engine draws none by itself
    Answer a;
    Ask(renderer, textures, kind, now, g_epoch.load(std::memory_order_relaxed), &a);
    if (a.why) { g_refused.store(a.why, std::memory_order_relaxed); return false; }
    const bool separate = kind == kGlow && *g.separate != 0;
    const bool skip = mode == 1 && a.draws && a.nothing && !separate;
    if (skip && kind == kShading)
        if (const char* const why = MarkOldShading(renderer, a.views)) { g_refused.store(why, std::memory_order_relaxed); return false; }
    AcquireSRWLockExclusive(&g_lock);
    ++g_sums.asked[kind];
    if (a.draws) ++(skip ? g_sums.skipped : g_sums.drawn)[kind];
    g_sums.separate += separate;
    for (int i = 0; i < kSeen; ++i) g_seen[i] = i < a.seen ? a.list[i] : Seen{};
    ReleaseSRWLockExclusive(&g_lock);
    return skip;
}

void* OcclusionHook(void* renderer, void* graph, void* textures)
{
    if (WithoutEffect(renderer, textures, kShading, GetTickCount64())) return nullptr;
    return g_occlusion(renderer, graph, textures);
}

void* BloomHook(void* renderer, void* graph, void* textures, void* translucency)
{
    if (WithoutEffect(renderer, textures, kGlow, GetTickCount64())) return nullptr;
    return g_bloom(renderer, graph, textures, translucency);
}

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    uint8_t* const a = OneMatch(game.text, kOcclusionCall);
    uint8_t* const b = OneMatch(game.text, kBloomCall);
    if (!a || !b) return "the light shafts' two calls not found";
    s.occlusionCall = a + kOcclusionCallAt;
    s.bloomCall = b + kBloomCallAt;
    s.occlusion = RipTarget(s.occlusionCall, 1, 5);
    s.bloom = RipTarget(s.bloomCall, 1, 5);
    if (!game.text.Contains(s.occlusion) || !game.text.Contains(s.occlusion + kOcclusionSize) || !MatchesAt(s.occlusion, ParsePattern(kOcclusion)) ||
        !game.text.Contains(s.bloom) || !game.text.Contains(s.bloom + kBloomSize) || !MatchesAt(s.bloom, ParsePattern(kBloom)))
        return "the light shafts' functions not as known";
    const Section one{s.occlusion, s.occlusion + kOcclusionSize}, two{s.bloom, s.bloom + kBloomSize};
    for (const char* const p : kOcclusionReads)
        if (FindAll(one, ParsePattern(p)).empty()) return "a place the shading reads not as known";
    for (const char* const p : kBloomReads)
        if (FindAll(two, ParsePattern(p)).empty()) return "a place the glow reads not as known";
    const uint8_t *const quality = OneMatch(one, kQuality), *const iterate = OneMatch(one, kIterate), *const project = OneMatch(one, kProject), *const params = OneMatch(one, kParams),
                  *const separate = OneMatch(two, kSeparate);
    if (!quality || !iterate || !project || !params || !separate) return "the light shafts' steps not as known";
    s.quality = reinterpret_cast<const int32_t*>(RipTarget(quality, 3, 7));
    s.separate = reinterpret_cast<const int32_t*>(RipTarget(separate, 2, 7));
    if (!game.data.Contains(s.quality) || !game.data.Contains(s.separate)) return "the light shafts' settings not found";
    uint8_t* const list = RipTarget(iterate + 0x0F, 1, 5);
    s.project = RipTarget(project + 0x10, 1, 5);
    uint8_t* const numbers = RipTarget(params + 0x0C, 1, 5);
    if (!game.text.Contains(list) || !game.text.Contains(list + 0x60) || !OneMatch({list, list + 0x60}, kList) || !OneMatch({list, list + 0x60}, kListLong)) return "the light list not as known";
    if (!game.text.Contains(s.project) || !MatchesAt(s.project, ParsePattern(kProjectFn))) return "the projection not as known";
    if (!game.text.Contains(numbers) || !game.text.Contains(numbers + kParamsSize)) return "the shader's numbers not found";
    const uint8_t* const setupCall = OneMatch(one, kSetupCall);
    if (!OneMatch(one, kOldShading) || !setupCall) return "the shading's old picture not as known";
    uint8_t* const setup = RipTarget(setupCall + kSetupCallAt, 1, 5);
    if (!game.text.Contains(setup) || !game.text.Contains(setup + kSetupSize)) return "the light shafts' smoothing not found";
    const Section three{setup, setup + kSetupSize};
    const uint8_t* const smoothCall = OneMatch(three, kSmoothCall2);
    if (!OneMatch(three, kSetupTakes) || !OneMatch(three, kSmoothCall) || !smoothCall) return "the light shafts' smoothing not as known";
    uint8_t* const smooth = RipTarget(smoothCall + kSmoothCallAt, 1, 5);
    if (!game.text.Contains(smooth) || !game.text.Contains(smooth + kSmoothSize) || !OneMatch({smooth, smooth + kSmoothSize}, kOldTested) || !OneMatch({smooth, smooth + kSmoothSize}, kOldCleared))
        return "the mark of an old picture not as known";
    for (const char* const p : kParamReads)
        if (FindAll({numbers, numbers + kParamsSize}, ParsePattern(p)).empty()) return "the shader's numbers not as known";
    *out = s;
    return nullptr;
}

void LogLights(const Seen (&list)[kSeen], uint64_t now)
{
    int n = 0;
    for (const Seen& s : list) {
        if (!s.light || now - s.at > kForget) continue;
        char place[64];
        if (s.front) snprintf(place, sizeof place, "in front, %.2f picture widths outside the frame", s.away);
        else snprintf(place, sizeof place, "behind the camera");
        Log("[%s] directional light %d: %s; glow %s, largest brightness %g, scale %g, threshold %g -> %s; fog shading %s, darkness %g -> %s", kTag, ++n, place, s.glowOn ? "on" : "off",
            s.bloomMax, s.bloomScale, s.threshold, s.glowNothing ? "no effect" : "effect", s.shadingOn ? "on" : "off", s.darkness, s.shadingNothing ? "no effect" : "effect");
    }
}

}  // namespace

bool InstallLightShaftSkip(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: LightShaftZeroSkip unavailable, light shafts are always drawn, as the game", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w[2];
    w[0].Jump(reinterpret_cast<const void*>(&OcclusionHook));
    w[1].Jump(reinterpret_cast<const void*>(&BloomHook));
    uint8_t* const stub[2] = {MakeStub(w[0]), MakeStub(w[1])};
    uint8_t* const at[2] = {s.occlusionCall, s.bloomCall};
    uint8_t before[2][5];
    int written = 0;
    if (stub[0] && stub[1]) {
        g = s;
        g_occlusion = reinterpret_cast<OcclusionFn>(s.occlusion);
        g_bloom = reinterpret_cast<BloomFn>(s.bloom);
        g_project = reinterpret_cast<ProjectFn>(s.project);
        for (; written < 2; ++written) {
            memcpy(before[written], at[written], 5);
            if (!PointSite(at[written], 0xE8, stub[written])) break;
        }
    }
    if (written != 2) {
        while (written-- > 0) WriteCode(at[written], before[written]);
        for (uint8_t* const p : stub)
            if (p) FreeOwnCode(p);
        return fail("could not write the hooks");
    }
    g_installed = true;
    Log("[%s] installed (off): fog shading exe+0x%X, glow exe+0x%X", kTag, static_cast<unsigned>(s.occlusionCall - game.base), static_cast<unsigned>(s.bloomCall - game.base));
    return true;
}

// Monitor thread, with the periodic statistics (none while the key is 0).
void LogLightShaftSkipStats()
{
    if (!g_installed || !g_seenMode) return;
    Seen list[kSeen];
    AcquireSRWLockExclusive(&g_lock);
    const Sums s = g_sums;
    g_sums = Sums{};
    memcpy(list, g_seen, sizeof list);
    ReleaseSRWLockExclusive(&g_lock);
    if (!s.asked[kShading] && !s.asked[kGlow]) return;  // the world was not drawn
    Log("[%s] frames since the last report: %llu; fog shading drawn in %llu, left out in %llu; glow drawn in %llu, left out in %llu%s", kTag, (std::max)(s.asked[kShading], s.asked[kGlow]),
        s.drawn[kShading], s.skipped[kShading], s.drawn[kGlow], s.skipped[kGlow], s.separate ? " (never: r.LightShaftRenderToSeparateTranslucency is on)" : "");
    if (g_seenMode == 2) LogLights(list, GetTickCount64());
}

// Monitor thread, every second.
void SetLightShaftSkip(int key)
{
    if (!g_installed) return;
    if (const char* const why = g_refused.load(); why && why != g_seenRefused) {
        g_seenRefused = why;
        Log("[%s] %s: LightShaftZeroSkip switched itself off until the next start", kTag, why);
    }
    const int mode = key <= 0 ? 0 : key == 2 ? 2 : 1;
    if (mode != g_seenMode) {
        LogLightShaftSkipStats();               // what the value until now did
        g_epoch.fetch_add(1);
        g_mode.store(mode, std::memory_order_relaxed);
        g_seenMode = mode;
        AcquireSRWLockExclusive(&g_lock);
        g_sums = Sums{};
        for (Seen& s : g_seen) s = Seen{};
        ReleaseSRWLockExclusive(&g_lock);
        for (Seen& s : g_logged) s = Seen{};
        Log("[%s] LightShaftZeroSkip=%d: %s", kTag, key, mode == 0 ? "light shafts are always drawn, as the game" : mode == 1 ? "light shafts without effect are left out" : "nothing is left out, the lights' values are logged");
    }
    if (mode != 2) return;                      // the lights at every change of an answer
    Seen list[kSeen];
    AcquireSRWLockExclusive(&g_lock);
    memcpy(list, g_seen, sizeof list);
    ReleaseSRWLockExclusive(&g_lock);
    bool same = true;
    for (int i = 0; i < kSeen; ++i) same = same && list[i].Same(g_logged[i]);
    if (same) return;
    memcpy(g_logged, list, sizeof list);
    LogLights(list, GetTickCount64());
}

// ---- self-test ----
const char* LightShaftSkipFind(const GameModule& game, uint32_t rva[4])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.occlusionCall - game.base);
    rva[1] = static_cast<uint32_t>(s.bloomCall - game.base);
    rva[2] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(s.quality) - game.base);
    rva[3] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(s.separate) - game.base);
    return nullptr;
}

namespace {
struct TestScreen { double x, y, z, w; };
struct TestLight { float darkness = 1.f; bool shading = true; uint8_t pad[3] = {}; TestScreen screen{0, 0, 0, 1}; };
struct TestProxy { void* vt; uint8_t pad8[8]; const void* component; uint8_t rest[0x1E8]; uint8_t type; uint8_t end[0x5F]; TestLight t; };
static_assert(offsetof(TestProxy, component) == 0x10 && offsetof(TestProxy, type) == 0x200);
bool TestShading(const void* proxy, float* darkness, float* range) { *darkness = static_cast<const TestProxy*>(proxy)->t.darkness; *range = 1.f; return static_cast<const TestProxy*>(proxy)->t.shading; }
const Double4* TestPlace(const void* proxy, Double4* out, const double* origin) { const TestScreen& s = static_cast<const TestProxy*>(proxy)->t.screen; *out = {s.x, s.y, origin[1], s.w}; return out; }
const Double4* TestProject(const void* view, Double4* out, const Double4* place) { *out = *place; if (const double y = At<double>(view, kViewOrigin + 8); y != place->z || y == 8.0) out->w = -1; return out; }  // 8: looks the other way
int g_testDrawn[2];
void* TestOcclusion(void* r, void*, void*) { ++g_testDrawn[0]; return r; }
void* TestBloom(void* r, void*, void*, void* t) { ++g_testDrawn[1]; return t ? r : nullptr; }
}  // namespace

const char* LightShaftSkipTestRun()             // nullptr = all good, else the failing case
{
    const Sites keep = g;
    const auto keepOcclusion = g_occlusion; const auto keepBloom = g_bloom; const auto keepProject = g_project;
    g_occlusion = &TestOcclusion; g_bloom = &TestBloom; g_project = &TestProject;
    static int32_t quality, separate;
    g.quality = &quality; g.separate = &separate;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    const auto put = [](void* p, size_t off, const auto& v) { memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); };
    alignas(16) static uint8_t renderer[0x600], scene[0x2400], views[2 * kViewSize], entries[200 * kEntrySize], lights[3][0x100], textures[0x40];
    static TestProxy proxies[4];
    static uint32_t longBits[7];
    static int components[3];
    alignas(8) static uint8_t states[2][kOldPicture + 0x40];
    const auto mark = [&](int v) { return At<int32_t>(states[v], kOldPicture + kOldMark); };
    void* vt[0x20] = {};
    vt[0x98 / 8] = reinterpret_cast<void*>(&TestShading);
    vt[0xA0 / 8] = reinterpret_cast<void*>(&TestPlace);
    uint64_t now = 100000;
    // lights 0 and 1 directional (places 1 and 3), light 2 a lamp (place 2); place 0 is free and holds rubbish
    const auto reset = [&](int mode, int viewCount) {
        memset(renderer, 0, sizeof renderer); memset(scene, 0, sizeof scene); memset(views, 0, sizeof views); memset(lights, 0, sizeof lights); memset(textures, 0, sizeof textures);
        memset(states, 0, sizeof states);
        memset(entries, 0xCD, sizeof entries); memset(longBits, 0, sizeof longBits);
        put(renderer, kRendererScene, static_cast<void*>(scene));
        put(renderer, kViews, static_cast<void*>(views));
        put(renderer, kViewCount, viewCount);
        put(renderer, kShowFlags, 0xFFFFFFFFu);
        put(textures, kExtent, 2000);
        put(textures, kExtent + 4, 1000);
        put(scene, kLights, static_cast<void*>(entries));
        put(scene, kLights + 0x10, 0b1110u);
        put(scene, kLights + 0x28, 4);
        for (int i = 0; i < 2; ++i) {
            put(views, i * kViewSize + kViewState, static_cast<void*>(states[i]));
            put(states[i], kOldPicture, static_cast<void*>(states));
            put(states[i], kOldPicture + kOldSize, 1000);
            put(states[i], kOldPicture + kOldSize + 4, 500);
            put(views, i * kViewSize + kViewOrigin + 8, 7.0 );
        }
        const int place[3] = {1, 3, 2};
        for (int i = 0; i < 3; ++i) {
            memset(static_cast<void*>(&proxies[i]), 0, sizeof proxies[i]);
            proxies[i].vt = vt;
            proxies[i].component = &components[i];
            proxies[i].type = i == 2 ? 1 : 0;
            proxies[i].t = TestLight{};
            put(lights[i], kLightProxy, static_cast<void*>(&proxies[i]));
            put(entries, place[i] * kEntrySize + kEntryLight, static_cast<void*>(lights[i]));
            lights[i][kBloomOn] = 0xFF;
            put(lights[i], kBloomScale, 1.f);
            put(lights[i], kBloomMax, 0.f);
        }
        proxies[1].t.screen.w = -5;             // the moon is behind
        quality = 1; separate = 0;
        g_refused = nullptr;
        g_epoch.fetch_add(1);
        g_mode = mode;
        g_sums = Sums{};
        now += 100000;
    };
    // one frame; which of the two were drawn (bit 0 shading, bit 1 glow)
    const auto frame = [&] {
        now += 16;
        g_testDrawn[0] = g_testDrawn[1] = 0;
        if (!WithoutEffect(renderer, textures, kShading, now)) ++g_testDrawn[0];
        if (!WithoutEffect(renderer, textures, kGlow, now)) ++g_testDrawn[1];
        return g_testDrawn[0] | g_testDrawn[1] << 1;
    };
    const auto frames = [&](int n, int want) { bool ok = true; for (int i = 0; i < n; ++i) ok = frame() == want && ok; return ok; };

    reset(1, 1);
    ck(frames(32, 3) && frames(100, 0) && !g_refused, "shafts: without effect: 32 frames drawn, then left out");
    ck(g_sums.asked[0] == 132 && g_sums.drawn[0] == 32 && g_sums.skipped[1] == 100 && g_seen[0].light == lights[0] && g_seen[1].light == lights[1] && !g_seen[2].light, "shafts: counted, lamps are not looked at");
    // the shading's old picture: marked in every frame that is left out, and nothing else in the view's memory is touched
    reset(1, 1);
    ck(frames(32, 3) && mark(0) == 0, "shafts: old shading: not marked while it is drawn");
    ck(frame() == 0 && mark(0) == 1 && mark(1) == 0, "shafts: old shading: marked when it is left out, only in this view");
    {
        static uint8_t want[sizeof states[0]];
        memset(want, 0, sizeof want);
        put(want, kOldPicture, static_cast<void*>(states)); put(want, kOldPicture + kOldSize, 1000); put(want, kOldPicture + kOldSize + 4, 500); put(want, kOldPicture + kOldMark, 1);
        ck(!memcmp(want, states[0], sizeof want), "shafts: old shading: only the mark is written");
    }
    g_mode = 0;
    ck(frame() == 3 && mark(0) == 1, "shafts: old shading: the mark outlives the key");
    reset(1, 1);
    put(lights[0], kBloomMax, 1.f);
    frames(32, 3);
    put(states[0], kOldPicture, static_cast<void*>(nullptr));
    ck(frame() == 2 && mark(0) == 0 && !g_refused, "shafts: old shading: there is none: nothing written");
    reset(1, 1);
    proxies[0].t.darkness = .5f;
    ck(frames(32, 3) && frames(5, 1) && mark(0) == 0, "shafts: old shading: only the glow left out: not marked");
    reset(1, 2);
    put(views, kViewSize + kViewOrigin + 8, 8.0);  // behind the camera in the second view
    ck(frames(32, 3) && frame() == 0 && mark(0) == 1 && mark(1) == 0, "shafts: old shading: a view without the light keeps its picture, as in the game");
    reset(1, 2);
    ck(frames(32, 3) && frame() == 0 && mark(0) == 1 && mark(1) == 1, "shafts: old shading: marked in both views");
    for (const int odd : {2, -1}) {
        reset(1, 1);
        frames(32, 3);
        put(states[0], kOldPicture + kOldMark, odd);
        ck(frame() == 3 && g_refused && mark(0) == odd, "shafts: old shading: an impossible mark: drawn, refused");
    }
    reset(1, 1);
    frames(32, 3);
    put(states[0], kOldPicture + kOldSize, 0);
    ck(frame() == 3 && g_refused && mark(0) == 0, "shafts: old shading: an impossible size: drawn, refused");
    reset(1, 1);
    frames(40, 0);
    // each effect on its own; back at once, then 32 frames again
    put(lights[0], kBloomMax, 1e-30f);
    ck(frame() == 2 && frames(50, 2), "shafts: the smallest glow is drawn at once, the shading stays out");
    put(lights[0], kBloomMax, 0.f);
    ck(frames(32, 2) && frame() == 0, "shafts: ... 32 frames again");
    proxies[0].t.darkness = 0.99999994f;
    ck(frame() == 1 && frame() == 1, "shafts: the smallest shading is drawn at once");
    proxies[0].t.darkness = 1.f;
    ck(frames(32, 1) && frame() == 0, "shafts: ... 32 frames again");
    put(lights[0], kBloomMax, -1.f);
    ck(frame() == 2, "shafts: a brightness below 0 is not 0");
    put(lights[0], kBloomMax, std::nanf(""));
    ck(frame() == 2, "shafts: not a number is not 0");
    put(lights[0], kBloomMax, 5.f);
    put(lights[0], kBloomScale, 0.f);
    ck(frames(32, 2) && frame() == 0, "shafts: a scale of 0");
    // the sun outside the picture: 2000 x 1000
    put(lights[0], kBloomScale, 1.f);
    const auto at = [&](double x, double y) { proxies[0].t.screen = {x * 3, y * 3, 0, 3}; };
    static constexpr double kPlaces[][3] = {{0, 0, 0}, {2.05, 0, 0}, {-2.05, 0, 0}, {2.15, 0, 1}, {-2.15, .9, 1}, {.5, 3.1, 0}, {.5, -3.3, 1}, {1.8, 2.5, 0}, {1.8, 2.6, 1}};
    for (const auto& c : kPlaces) {
        reset(1, 1);
        put(lights[0], kBloomMax, 5.f);
        at(c[0], c[1]);
        ck(frames(32, 3) && frame() == (c[2] != 0 ? 0 : 2), "shafts: the glow ends 0.55 picture widths outside the frame");
        // the shader itself, at the nearest point of the picture
        const double u = 0.5 + 0.5 * c[0], v = 0.5 - 0.5 * c[1], du = u - std::clamp(u, 0.0, 1.0), dv = (v - std::clamp(v, 0.0, 1.0)) * 0.5;
        const double mask = 1 - (std::min)(std::sqrt(du * du + dv * dv) * 2, 1.0);
        ck(c[2] == 0 || mask == 0, "shafts: left out only where the shader's own fade is 0");
    }
    // a second light: one effect is enough
    reset(1, 1);
    frames(40, 0);
    proxies[1].t.screen.w = 1;                  // the moon turns up, without effect: its own 32 frames
    ck(frames(32, 3) && frame() == 0, "shafts: a new light waits too");
    put(lights[1], kBloomMax, 1.f);
    proxies[1].t.darkness = .5f;
    ck(frames(40, 3), "shafts: one light with an effect: all are drawn");
    proxies[1].t.screen.w = -1;
    ck(frame() == 0, "shafts: ... until it is behind the camera");
    lights[0][kBloomOn] = 0;
    proxies[0].t.shading = false;
    ck(frame() == 3, "shafts: no light left that draws: the game's own calls (they draw nothing)");
    // a light switched off and on: its last pictures were drawn without effect, nothing has been drawn since
    lights[0][kBloomOn] = 4;
    proxies[0].t.shading = true;
    ck(frame() == 0, "shafts: on again");
    // two views
    reset(1, 2);
    ck(frames(32, 3) && frame() == 0, "shafts: two views");
    put(views, kViewSize + kViewOrigin + 8, 7.0);
    put(views, kViewSize + kViewState, static_cast<void*>(nullptr));
    ck(frames(40, 3), "shafts: a view without a memory: always drawn");
    // more than 128 places: the bits are elsewhere
    reset(1, 1);
    put(scene, kLights + 0x10, 0u);
    put(scene, kLights + 0x20, static_cast<void*>(longBits));
    put(scene, kLights + 0x28, 200);
    longBits[6] = 0x80;                         // place 199
    put(entries, 199 * kEntrySize + kEntryLight, static_cast<void*>(lights[0]));
    ck(frames(32, 3) && frame() == 0 && g_seen[0].light == lights[0] && !g_seen[1].light, "shafts: a long light list");
    // the key and the pauses
    reset(1, 1);
    frames(40, 0);
    g_epoch.fetch_add(1);
    ck(frames(32, 3) && frame() == 0, "shafts: after a change of the key 32 frames are drawn again");
    now += 3000;
    ck(frames(32, 3) && frame() == 0, "shafts: after a pause too");
    separate = 1;
    ck(frame() == 2, "shafts: the glow in a picture of its own is always drawn");
    separate = 0;
    quality = 0;
    const uint64_t asked = g_sums.asked[0];
    ck(frame() == 3 && g_sums.asked[0] == asked, "shafts: switched off in the engine: its own way");
    quality = 1;
    put(renderer, kShowFlags, 0xFFFFFFFFu & ~0x2000u);
    ck(frame() == 3, "shafts: not shown in this picture: its own way");
    reset(2, 1);
    ck(frames(50, 3) && g_seen[0].glowNothing && g_seen[0].shadingNothing && g_seen[0].front && !g_seen[1].front, "shafts: 2 leaves nothing out");
    reset(0, 1);
    ck(frames(50, 3) && !g_sums.asked[0], "shafts: 0 does nothing");
    // what switches it off
    reset(1, 1);
    put(renderer, kViewCount, 1000);
    ck(frame() == 3 && g_refused, "shafts: impossible views: refused");
    reset(1, 1);
    put(scene, kLights + 0x28, 129);
    ck(frame() == 3 && g_refused, "shafts: an impossible light list: refused");
    reset(1, 1);
    frames(40, 0);
    put(entries, kEntrySize + kEntryLight, reinterpret_cast<void*>(uintptr_t{0x100}));
    ck(frame() == 3 && g_refused, "shafts: an unreadable light: refused, no crash");
    put(entries, kEntrySize + kEntryLight, static_cast<void*>(lights[0]));
    ck(frames(40, 3), "shafts: ... and it stays off");
    // the hooks: arguments and answers
    reset(1, 1);
    for (int i = 0; i < 40; ++i) { OcclusionHook(renderer, nullptr, textures); BloomHook(renderer, nullptr, textures, vt); }
    ck(OcclusionHook(renderer, nullptr, textures) == nullptr && BloomHook(renderer, nullptr, textures, vt) == nullptr, "shafts: left out: no texture");
    proxies[0].t.darkness = 0.f;
    put(lights[0], kBloomMax, 1.f);
    ck(OcclusionHook(renderer, nullptr, textures) == renderer && BloomHook(renderer, nullptr, textures, vt) == renderer, "shafts: drawn: the game's calls and answers");
    reset(0, 1);
    for (Run& r : g_runs) r = Run{};
    for (Seen& s : g_seen) s = Seen{};
    g_sums = Sums{};
    g_refused = nullptr;
    g = keep;
    g_occlusion = keepOcclusion; g_bloom = keepBloom; g_project = keepProject;
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks where the two calls lead, puts the bytes back.
const char* LightShaftSkipTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[2] = {s.occlusionCall, s.bloomCall};
    const void* const to[2] = {reinterpret_cast<const void*>(&OcclusionHook), reinterpret_cast<const void*>(&BloomHook)};
    uint8_t before[2][5];
    for (int i = 0; i < 2; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallLightShaftSkip(false) ? "shafts: installed although the game runs already" : nullptr;
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "shafts: bytes changed by a refused install";
    if (!bad && !InstallLightShaftSkip(true)) bad = "shafts: install failed";
    for (int i = 0; i < 2 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        if (at[i][0] != 0xE8 || !IsOwnCode(stub) || At<const void*>(stub, 6) != to[i]) bad = "shafts: a call does not lead to its hook";
    }
    if (!bad && g_mode != 0) bad = "shafts: installed but not off";
    if (!bad) {
        for (const int key : {1, 2, 5, 0, -1}) {
            SetLightShaftSkip(key);
            if (g_mode != (key <= 0 ? 0 : key == 2 ? 2 : 1)) bad = "shafts: the key's values";
        }
    }
    SetLightShaftSkip(0);
    // the game's own projection on a view with a plain matrix: x, y, z, w come out as they went in
    if (!bad) {
        alignas(16) static uint8_t view[0x700];
        for (int i = 0; i < 4; ++i) { const double one = 1; memcpy(view + 0x5D0 + 40 * i, &one, 8); }
        const Double4 in{1, 2, 3, 4};
        Double4 out{};
        const Double4* const r = reinterpret_cast<ProjectFn>(s.project)(view, &out, &in);
        if (r != &out || out.x != 1 || out.y != 2 || out.z != 3 || out.w != 1) bad = "shafts: the game's projection does not answer as expected";
    }
    for (int i = 0; i < 2; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "shafts: bytes not put back";
    g_installed = false;
    return bad;
}

}  // namespace opf
