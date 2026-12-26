// WaterReflectionFogFix (waterfog 2026-12-21, S-153 / S-121, GitHub #123; a game bug): much weaker dark copies of the bow and other
// near things in the lake's reflection of far hills. The bow string's line and most of a shore tree's trace stay (measured 2026-12-23).
//
// The bug. A water pixel's reflected ray is first followed in the finished picture. Where something near you (the first person
// bow, a tree on the shore) covers the place the ray would reach, that fails and the ray goes to hardware ray tracing (or
// software Lumen). What the picture holds has the distance haze on it; what the ray tracing returns has none (UE 5.3:
// r.Lumen.SampleFog 0). So the hazy blue hills come back dark olive exactly in the outline of the bow or the tree.
//
// The fix. The engine can already put the height fog on its ray hits: a number in the tracing parameters (SampleHeightFog) that
// every compiled tracing shader reads, and a fog buffer made anew for each pass. Lumen's reflection tracer (TraceReflections)
// asks for both in one call. This hook makes that call and then, for the water's pass only and only outdoors ("Indoors" below):
//   - SampleHeightFog = 1;
//   - the fog starts where the main view's height fog starts: behind the volumetric fog's distance. The tracing shader itself
//     leaves nothing out (ExcludeDistance = 0), so with the number alone the hits are hazier than the picture;
//   - no fog on rays that hit nothing: they carry the sky, which has its haze already. Their distance is the longest the tracer
//     follows a ray, so the fog's own cut-off distance is set just below that. Hardware ray tracing follows them to the far
//     field's end; software Lumen only to the near distance (its far hits come from the picture, haze included, and report
//     65504), so the game is asked which of the two it will use.
// The global variable (r.Lumen.SampleFog 1) would do the first for the light that bounces between things too and change the land.
//
// The idea to put fog on reflection rays only is Epic's (ue5-main, 505ddc7b76); there with a variable of its own. Water only, the
// start distance and the cut-off are ours.
//
// Every ray-traced hit in water beyond the start distance changes, so also the water near the shore that reflects hills above
// your picture. Limits: the haze is counted from the water, not from your eye (the engine's own shader does so), so far water
// that reflects something just behind it keeps the game's look; and where the engine paints a hit with the picture's colour
// (SampleSceneColorAtHit) the haze is on it twice (not visible in the tests, thick fog included).
// Other reflections, the bounced light and the fog of the view itself get their own parameters and do not change. The fog
// buffer is written before the engine sends it to the GPU (its RHI resource must still be missing). Render thread only.
// Start-up install (one call in TraceReflections, and the places named below), then live.
//
// WaterReflectionRayTraced (an optional tweak, off) goes after what is left of the near things' outlines: ray tracing's hills are not
// quite the picture's, so the border between the two sources still follows the leaves.
//
// 1 (2026-12-21): the water's whole reflection from ray tracing. With one source there is no outline. TraceReflections asks
// r.Lumen.Reflections.ScreenTraces with one compare right after the call above; that compare reads a number of ours instead, which the
// hook sets before each time: the game's own value, or 0 for the water pass (with the haze fix on and hardware ray tracing in use).
// The same switch takes the picture's colour off the hits (SampleSceneColorAtHit; not at its value 2, which nothing in the game sets).
//
// 2 (2026-12-22, S-157 / S-153): the picture up to 280 m from the water, ray tracing beyond. The outlines come from the far hills; near
// trees are better in the picture, because ray tracing's simplified ones have lost their leaves. And most rays end in the picture, so
// nearly all of 1's graphics card time is saved. In the water pass the ray generation gets 280 m instead of the longest near ray
// (Lumen::GetMaxTraceDistance): with hardware ray tracing and without Lumen's radiance cache only the screen trace reads that number
// (LumenReflectionTracing.usf). It ends there, and the ray goes on in ray tracing. Ray hits do not take the picture's colour
// (SampleSceneColorAtHit reads a number of ours, 0 in this pass), else the far hills would come from the picture again. Everything else
// in the pass (near and far field distances) is the game's. Where 280 m would end the ray itself (software Lumen, radiance cache) the
// pass is left to the haze fix alone; with the game's screen traces off the water is ray traced alone anyway, as at 1.
// 280 m: at Lake Rumare the farthest mirrored crown lies 268 m away; at 150 m the border was a line on the far water, at 230 m a faint
// edge, at 280 m nothing was seen there. Later (2026-12-24, another place, clear weather) the 280 m did show as hard edges: a dark steep
// bank stands 200 to 500 m behind that water, and ray traced hills have about 0.74 of the picture's light.
//
// Where the haze starts. At 0 and 2 where the main view's height fog does: at the fog's own start distance or behind the volumetric fog,
// whichever is farther (100 m; 40 to 60 m in fog weather). At 1 after 0.4 of the volumetric fog's distance (40 m; 16 to 24 m in fog
// weather), plus the stretch that has no haze in the view either (a fog that starts behind the volumetric part).
//   Why less than the whole distance. The water's own pixel has the haze of the way from your eye to the water; the way from the water to
//   the hit is the hit's to bring, and a ray hit can only get height fog. Started a whole volumetric distance behind the water, the first
//   100 m of the ray have no haze at all, and land and trees come out too dark.
//   Why not from the water's edge on. The first stretch of a straight look is volumetric fog, which knows shade and is not as dense as the
//   height fog everywhere; the ray's is height fog, which knows none. Without a gap the mist of a small swamp pond under trees was brighter
//   in the water than itself.
//   So the share is a middle value, not a law: see kWaterHazeShare.
//   2026-12-26, one run (dark4), haze from 40 m against 100 m, compared with the same things seen directly and the light a reflection should
//   have. Mean error, grey levels of 255: a bridge 5.6 against 10.1, a swamp pond 2.2 against 2.8, a river 8.9 against 8.9 (no better, which
//   broke one of the run's rules). A lake in the morning: trees 0.94 of the right light against 0.81, the slope behind them 0.97 against
//   0.89; under clouds 1.06 against 1.01 and 1.05 against 1.00.
//   At 2 100 m was nearer to the game at all five places outdoors (2026-12-22), so 2 keeps it.
//
// Indoors (2026-12-22): the water's pass stays the game's at 0, 1 and 2. The height fog a ray hit gets in caves and houses is black, and the
// haze you see in there is not in it: level 1 made cave water about a third too dark, and level 2 drew thin dark lines where the hits had
// lost the picture's colour, whatever the haze start. Indoors is told by the view's own setting LumenMaxTraceDistance (read before
// r.Lumen.TraceDistanceScale): 200 m in interiors, 800 m outdoors, in towns and in Oblivion; up to 280 m counts as indoors. Where it stands
// in the view comes from the code of Lumen::GetMaxTraceDistance. Not found: the pass's near distance is asked, which is the same number
// with the scale on it.
#include "common.h"

#include <atomic>
#include <cstring>
#include <utility>

namespace opf {
namespace {

// RenderLumenReflections' call of TraceReflections: lea rcx,[ReflectionTracingParameters]; mov [rsp+30h],rcx (7th argument);
// mov rcx,GraphBuilder; mov [rsp+28h],r15; mov [rsp+20h],al; call
constexpr char kTraceCall[] = "48 8D 8D 20 01 00 00 48 89 4C 24 30 48 8B CE 4C 89 7C 24 28 88 44 24 20 E8";
constexpr size_t kTraceCallAt = 24;
// ... and what it wrote there: the pass (+34h) from its own argument, the longest ray (+50h, without the far field)
constexpr char kPassWrite[] = "8B 85 58 08 00 00 89 85 54 01 00 00 F3 0F 11 8D 48 01 00 00";
constexpr char kNearWrite[] = "F3 0F 11 85 64 01 00 00";
constexpr char kFarWrite[] = "F3 0F 11 85 70 01 00 00 C7 85 68 01 00 00 00 00 00 00";
constexpr uint32_t kReflPass = 0x34, kReflNearDistance = 0x44, kReflMaxDistance = 0x50;
constexpr uint32_t kPassWater = 1;  // ELumenReflectionPass::SingleLayerWater
constexpr uint32_t kPassOpaque = 0;  // ELumenReflectionPass::Opaque: once per drawn frame and view
// TraceReflections keeps its 7th argument at [rbp-68h] ...
constexpr char kKeepArg[] = "48 8B 85 F0 04 00 00 48 89 45 98";
// ... until its call of GetLumenCardTracingParameters: mov r9,[rbp+30h]; lea rcx,[TracingParameters]; mov [rsp+28h],rcx; mov r8,rax;
// mov rcx,r12; mov [rsp+20h],dil; mov rdx,r13; call
constexpr char kParamCall[] = "4C 8B 4D 30 48 8D 8D 90 00 00 00 48 89 4C 24 28 4C 8B C0 49 8B CC 40 88 7C 24 20 49 8B D5 E8";
constexpr size_t kParamCallAt = 30;
// later in it, UseHardwareRayTracedReflections inlined: rbx = the view's family; IsRayTracingEnabled(); Lumen::UseHardwareRayTracing(family);
// r.Lumen.Reflections.HardwareRayTracing (render thread's value at +4) != 0
constexpr char kHardware[] =
    "49 8B 5D 10 E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 84 C0 75 0E E8 ?? ?? ?? ?? 84 C0 B8 04 00 00 00 74 03 49 8B C7 44 39 3C 03 0F 84";
constexpr size_t kHwAsk = 20, kHwVariable = 33;
// after the call: cmp [GLumenReflectionScreenTraces],r15d (0); je; mov rax,[r13+Family]; test byte [rax+38h],80h (the show flag); je; mov al,1; jmp;
// xor al,al; mov ecx,[GLumenReflectionsSampleSceneColorAtHit]; test ecx,ecx
constexpr char kScreenTraces[] = "44 39 3D ?? ?? ?? ?? 74 0E 49 8B 45 10 F6 40 38 80 74 04 B0 01 EB 02 32 C0 8B 0D ?? ?? ?? ?? 85 C9 74 04 84 C0 75 0A";
// GetLumenCardTracingParameters: mov rax,[r.Lumen.SampleFog]; cmp [rax+4],ecx; setg cl; mov [rsi+50h],ecx (SampleHeightFog);
// mov rcx,r14; call CreateFogUniformBuffer; ... movups [rsi+60h],xmm0 (the fog buffer)
constexpr char kSampleFog[] = "48 8B 05 ?? ?? ?? ?? 39 48 04 0F 9F C1 89 4E 50 49 8B CE E8 ?? ?? ?? ?? 48 8B D8 E8";
constexpr size_t kSampleFogCreate = 19;
constexpr char kFogBufferStore[] = "40 88 7D B8 0F 28 45 B0 0F 11 46 60";
constexpr uint32_t kTracingSampleFog = 0x50, kTracingFogBuffer = 0x60;
// CreateFogUniformBuffer: the view's first fog vector (w = start distance) to +0 of the contents, the fourth (w = cut-off) to +30h
constexpr char kFogFirst[] = "0F 10 85 ?? ?? 00 00 F3 0F 10 25 ?? ?? ?? ?? 0F 57 F6 0F 11 43 10";
constexpr char kFogFourth[] = "0F 10 85 ?? ?? 00 00 0F 28 5C 24 20 0F 11 43 40";
constexpr char kFogMakeBuffer[] = "48 8D 53 10 E8 ?? ?? ?? ?? 48 8B F8";  // lea rdx,[contents]; call FRDGUniformBuffer's constructor
constexpr uint32_t kFogStartDistance = 0x0C, kFogCutoff = 0x3C;
// FRDGUniformBuffer: +10h the RHI resource (0 until the graph is executed), +18h the contents
constexpr char kBufferCtor[] = "48 C7 41 10 00 00 00 00 E8 ?? ?? ?? ?? 48 89 7B 18";
constexpr uint32_t kBufferRhi = 0x10, kBufferContents = 0x18;
// ShouldRenderVolumetricFog as inlined: family = [view+10h]; scene = [family+28h]; call ShouldRenderFog(family); cmp GVolumetricFog,0;
// the show flag; the scene's first fog: enabled (+6Ch), VolumetricFogDistance (+98h) > 0
constexpr char kVolumetric[] =
    "48 8B 71 10 48 8B E9 48 8B CE 48 8B FA 48 8B 5E 28 E8 ?? ?? ?? ?? 0F 57 C9 84 C0 0F 84 ?? ?? ?? ?? 48 85 DB 0F 84 ?? ?? ?? ?? "
    "83 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? F6 46 38 01 0F 84 ?? ?? ?? ?? 83 BB ?? ?? 00 00 00 0F 8E ?? ?? ?? ?? "
    "48 8B 83 ?? ?? 00 00 80 78 6C 00 0F 84 ?? ?? ?? ?? 0F 2F 88 98 00 00 00";
constexpr size_t kVolShould = 17, kVolSwitch = 42, kVolNum = 67, kVolData = 81;
constexpr uint32_t kViewFamily = 0x10, kFamilyScene = 0x28, kFamilyFlags = 0x38, kFogEnabled = 0x6C, kFogDistance = 0x98;

// WaterReflectionRayTraced=2: RenderLumenReflections, the ray generation's parameters (rbp+154h: the pass, as kPassWrite): movups [r15+20h],xmm0;
// call Lumen::GetMaxTraceDistance (rcx = the view); mov rax,..; movss [r15+30h],xmm0 (MaxTraceDistance)
constexpr char kRangeCall[] = "41 0F 11 47 20 E8 ?? ?? ?? ?? 48 8B 45 ?? F3 41 0F 11 47 30";
constexpr size_t kRangeCallAt = 5;
// ... which knows by then whether it uses the radiance cache: cmp qword [rbp+430h],0; mov byte [rsp+72h],1; jne; mov byte [rsp+72h],0
constexpr char kRadianceCache[] = "48 83 BD 30 04 00 00 00 C6 44 24 72 01 75 05 C6 44 24 72 00";
// Lumen::GetMaxTraceDistance: r.Lumen.TraceDistanceScale * the view's LumenMaxTraceDistance, clamped
constexpr char kMaxDistance[] = "F3 0F 10 05 ?? ?? ?? ?? F3 0F 59 81 ?? ?? 00 00 F3 0F 5D 05 ?? ?? ?? ?? F3 0F 5F 05 ?? ?? ?? ?? C3";
constexpr size_t kMaxDistanceSetting = 12;  // in it: where the view keeps LumenMaxTraceDistance
constexpr size_t kSampleColorAt = 25;  // in kScreenTraces: mov ecx,[GLumenReflectionsSampleSceneColorAtHit]
constexpr float kPictureRange = 28000.f;  // cm from the water: the picture's part at WaterReflectionRayTraced=2; a view that traces no farther is indoors
// Level 1: the haze on ray hits starts after this share of the volumetric fog's distance (see "Where the haze starts"). That it goes with the
// fog's distance follows the game: the distance is the weather's own. The 0.4 itself is NOT derived from anything: it is a middle value
// between 0 (mist in the water brighter than itself) and 1 (land too dark), chosen by comparing pictures of a few places. What would be exact
// depends on the eye's height over the water and on how dense the volumetric fog is. A test at places drawn by lot (dark5) gave no verdict yet
// (3 views judged, 6 needed); dark ponds under trees can come out paler than right.
constexpr float kWaterHazeShare = 0.4f;
constexpr float kLongestRange = 65500.f;  // cm; the shader keeps the distance as a half float (65504 at most)
using DistanceFn = float (*)(const uint8_t* view);

using ParamFn = void (*)(void* graph, uint8_t* view, void* sceneData, void* frame, bool feedback, uint8_t* tracing);
using FamilyFn = bool (*)(const uint8_t* family);

WaterReflectionFogSites g;
ParamFn g_original = nullptr;
FamilyFn g_shouldFog = nullptr, g_hardware = nullptr;
bool g_installed = false;
const uint8_t* g_lastReflection = nullptr;  // self-test: what the stub handed on (render thread)
std::atomic<bool> g_on{false};
std::atomic<int> g_rayTraced{0};  // WaterReflectionRayTraced: 0, 1 all of it, 2 beyond kPictureRange
int32_t* g_screenTraces = nullptr;  // what the tracer's compare reads (near the game's code); null: the compare is the game's
std::atomic<uint64_t> s_passes{0}, s_software{0}, s_rayTraced{0}, s_noFog{0}, s_refused{0};
std::atomic<uint64_t> s_indoors{0};
std::atomic<float> s_start{0.f}, s_startLow{0.f}, s_startHigh{0.f}, s_cutoff{0.f}, s_traceDistance{0.f};
DistanceFn g_maxDistance = nullptr;
int32_t* g_sampleColor = nullptr;  // what the tracer reads instead of SampleSceneColorAtHit; null: not patched, no border
bool g_rangeInstalled = false;
// The far height for WaterFarTrees (S-153 / S-157): far trees and far land in the ray traced water, at their real place, so that the sun's
// shadow reaches them. render/far_list.cpp writes twins of the far land (1.5 m lower than it lies) and of the far trees
// (at their real height) into a scene's list.
// For such a scene the game's far height (r.LumenScene.FarField.ReferencePos.Z, 1 km in the game) is held at 3 km. The engine lifts
// every far object by that height when it builds the ray tracing scene (UE 5.3 RayTracingInstanceBufferUtil.usf: by the object's far mark,
// for objects whose places come from the scene's own list). So the game's own far land stands 3 km up, the twins at their real
// place. Every pass that sends far rays (the stored light's sun rays, the screen probes, the radiance cache, the other reflections) starts
// them at that same variable: they meet the game's far land as before, 3 km up instead of 1. Only the ray traced water starts its far rays
// at height 0 and so meets the twins, where a sun shadow ray from a hit can reach them too and cannot reach the game's far land.
// What is touched (start-up, only from StartWaterFar: never with the game's own water):
//   - the reflection tracer's own read of the far height (DispatchRayGenOrComputeShader; first rays, far rays and hit lighting alike) reads
//     our number: the variable's value, or 0 for a ray traced water pass in a frame whose scene was lifted;
//   - the render thread's copy of the variable itself, written once per ray tracing scene (FarWorldSceneOwn, FarWorldScene). That is
//     before anything of the frame reads it: the scene's lift is read when its buffer is built, the passes read at their set-up, and
//     both come after the scene's data are made (UE 5.3 DeferredShadingRenderer.cpp: the scene's init task is awaited in
//     DispatchRayTracingWorldUpdates, all Lumen passes follow). The exe has two readers of the variable: the tracer's read and
//     Lumen::GetFarFieldReferencePos. The game thread's copy is never written: it keeps the game's (or the console's) value, and that is
//     what is put back.
// A scene without our twins gets the game's value back (only while the variable still holds ours), and so do 60 drawn frames without
// any scene (ray tracing switched off). The water's rays go to 0 only when this frame's scene was lifted and the variable still
// holds that lift; else they go where the variable says. So scene and rays agree in every frame, at a switch either way.
// Nothing is kept in lifted places from frame to frame: stored light and probes keep real places; the lift exists only in the scene's
// buffer and in the rays' start, both made new every frame.
constexpr char kFarHeight[] = "48 8B 05 ?? ?? ?? ?? 0F 14 C6 F3 0F 10 48 04 F2 41 0F 11 86 B0 02 00 00 F3 41 0F 11 8E B8 02 00 00";
constexpr size_t kFarHeightSize = 33;
constexpr float kFarGame = 100000.f;        // cm: the engine's own far height, used only while the game's variable is not there yet
struct FarCell { const float* read; float unused, height; };  // the tracer loads `read` and takes read[1]
static_assert(sizeof(FarCell) == 16);
FarCell* g_far = nullptr;                   // set: the tracer reads g_far->height
float* const* g_farHeight = nullptr;        // the game's variable: {the game thread's value, the render thread's value}
uint8_t* g_farHeightAt = nullptr;
std::atomic<float> g_farScene{0.f};         // cm: the running frame's scene is lifted that much; 0 = it is the game's
std::atomic<float> g_farHeld{0.f};          // cm: the variable's render copy holds this value of ours; 0 = it is the game's
std::atomic<bool> g_farBroken{false};       // the variable could not be written: nothing more is tried
std::atomic<int> g_farIdle{0};              // drawn frames (opaque reflection passes) since the last ray tracing scene decided the far height
constexpr int kFarIdleFrames = 60;          // so many without a scene while the height is ours: the game's value back, on the render thread
std::atomic<uint64_t> s_farPasses{0}, s_farScenes{0};
bool g_farSaidBroken = false;               // monitor thread

// The render thread's copy of the far height: ours while `lift` is above 0, else the game's again. Returns the lift that holds.
// (No C++ objects with destructors: __try needs a plain frame.)
float FarHold(float lift)
{
    __try {
        float* const v = *g_farHeight;
        if (!v) return 0.f;                 // the game's variable is not there yet
        if (lift > 0.f) {
            if (v[1] != lift) v[1] = lift;
            g_farHeld.store(lift, std::memory_order_relaxed);
            return lift;
        }
        if (const float held = g_farHeld.load(std::memory_order_relaxed); held > 0.f) {
            if (v[1] == held) v[1] = v[0];  // still ours: the game's value back. Another value is somebody's (the console): left alone
            g_farHeld.store(0.f, std::memory_order_relaxed);
        }
        return 0.f;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        g_farBroken.store(true, std::memory_order_relaxed);
        return 0.f;
    }
}

// Does the water take its ray hits without the picture's colour at all, so that far trees and far land are of use to it?
bool FarWanted()
{
    bool traced = g_rayTraced.load(std::memory_order_relaxed) > 0;
    return traced && g_on.load(std::memory_order_relaxed);
}

// Scene init task or render thread, once per ray tracing scene that the far list has not decided, before the engine counts the scene's
// entries (render/rt_dead_trim.cpp): such a scene is the game's, and a far height that is still ours goes back.
// Returns the cm this frame's scene is lifted; 0 = the scene is the game's (always, but for a test build's copies).
float FarSceneLift()
{
    if (!g_far || g_farBroken.load(std::memory_order_relaxed)) return 0.f;
    float scene = 0.f;
    scene = FarHold(scene);
    g_farScene.store(scene, std::memory_order_relaxed);
    g_farIdle.store(0, std::memory_order_relaxed);
    if (scene > 0.f) s_farScenes.fetch_add(1, std::memory_order_relaxed);
    return scene;
}

// WaterFarTrees (render/far_list.cpp), scene init task, once per scene it decides: the far trees and the far land twins of this scene are
// written by the DLL itself, so the scene is lifted `cm` without any copies in the world; 0 = this scene is the game's. Lifted only
// while the water takes ray hits at all (as above). Returns the lift that holds.
float FarSceneOwnLift(float cm)
{
    if (!g_far || g_farBroken.load(std::memory_order_relaxed)) return 0.f;
    const float scene = FarHold(cm > 0.f && FarWanted() ? cm : 0.f);
    g_farScene.store(scene, std::memory_order_relaxed);
    g_farIdle.store(0, std::memory_order_relaxed);
    if (scene > 0.f) s_farScenes.fetch_add(1, std::memory_order_relaxed);
    return scene;
}

// before every reflection pass, on the thread that sets up its rays. water: this pass is the water's and its ray hits stand
// frame: this pass is a drawn frame's first (the opaque reflections). The far height goes back when it is still ours and no ray tracing
// scene has decided it for 60 drawn frames (ray tracing switched off, the scene no longer built): counted here, on the render thread, and
// not by a clock, so that one long frame cannot take it back between a scene and its passes.
void FarWorld(bool water, bool frame = false)
{
    if (!g_far) return;
    if (frame && g_farHeld.load(std::memory_order_relaxed) > 0.f && g_farIdle.fetch_add(1, std::memory_order_relaxed) + 1 >= kFarIdleFrames) {
        FarHold(0.f);
        g_farScene.store(0.f, std::memory_order_relaxed);
    }
    const float* const h = *g_farHeight;
    const float height = h ? h[1] : kFarGame, scene = g_farScene.load(std::memory_order_relaxed);
    // from height 0 only in a frame whose scene was lifted, and only while the variable still says so
    const bool real = water && scene > 0.f && height == scene;
    g_far->height = real ? 0.f : height;
    if (real) s_farPasses.fetch_add(1, std::memory_order_relaxed);
}
float g_rangeNow = 0.f;    // render thread: how far this pass follows the picture, cm, from the ray generation to the tracer; 0 = the game's
uint32_t g_lastPass = 0, g_lastRadianceCache = 0;  // self-test: what the stub handed on
std::atomic<uint64_t> s_range{0}, s_rangeNot{0}, s_rangeNoHaze{0};
std::atomic<float> s_rangeLow{0.f}, s_rangeHigh{0.f}, s_rangeOwn{0.f};

template <class T> T At(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}

// How far the view's volumetric fog reaches (its height fog starts behind that), 0 = none. Same questions as the engine's.
float VolumetricFogDistance(const uint8_t* family)
{
    if (!*g.volumetricFog || !(family[kFamilyFlags] & 1)) return 0.f;
    const uint8_t* const scene = At<const uint8_t*>(family, kFamilyScene);
    if (!scene || At<int32_t>(scene, g.sceneFogNum) <= 0) return 0.f;
    const uint8_t* const fog = At<const uint8_t*>(scene, g.sceneFogData);
    if (!fog || !fog[kFogEnabled]) return 0.f;
    const float d = At<float>(fog, kFogDistance);
    return d > 0.f ? d : 0.f;
}

// Do Lumen's reflections use hardware ray tracing here?
bool HardwareReflections(const uint8_t* family)
{
    const int32_t* const variable = *g.hardwareVariable;
    return g_hardware(family) && variable && variable[1] != 0;
}

// Does the game look for reflections in the picture first (its variable and the show flag)?
bool ScreenTracesUsed(const uint8_t* family) { return *g.screenTraces && (family[kFamilyFlags] & 0x80); }

// Is the view indoors? Then the water's pass stays the game's (top of the file). reflection: the pass's parameters, for the second source;
// null in the ray generation, which is only patched when the first was found.
bool Indoors(const uint8_t* view, const uint8_t* reflection)
{
    const float d = g.traceDistance ? At<float>(view, g.traceDistance) : reflection ? At<float>(reflection, kReflNearDistance) : 0.f;
    s_traceDistance.store(d, std::memory_order_relaxed);
    return d > 0.f && d <= kPictureRange;
}

// rayTraced: ray hits are to stand without the picture's colour (level 1, or level 2 with g_rangeNow set); true: they do (nothing
// unexpected, hardware ray tracing)
bool Apply(const uint8_t* view, uint8_t* tracing, const uint8_t* reflection, bool rayTraced)
{
    const uint8_t* const family = At<const uint8_t*>(view, kViewFamily);
    if (!family) { s_refused.fetch_add(1, std::memory_order_relaxed); return false; }
    const bool hardware = HardwareReflections(family);
    const bool only = hardware && rayTraced;
    if (!g_shouldFog(family)) { s_noFog.fetch_add(1, std::memory_order_relaxed); return only; }
    // the distance of a ray that hit nothing
    float maxDistance = At<float>(reflection, hardware ? kReflMaxDistance : kReflNearDistance);
    if (!hardware && maxDistance > 65000.f) maxDistance = 65000.f;  // below software Lumen's distance of a hit taken from the picture
    const uint8_t* const buffer = At<const uint8_t*>(tracing, kTracingFogBuffer);
    uint8_t* const fog = buffer ? At<uint8_t*>(buffer, kBufferContents) : nullptr;
    // not as expected (another layout, or already on its way to the GPU): this pass stays as the game made it
    if (!fog || At<const void*>(buffer, kBufferRhi) || memcmp(fog, view + g.viewFog, 16) || !(maxDistance > 1.f)) {
        s_refused.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    const float own = At<float>(fog, kFogStartDistance), volumetric = VolumetricFogDistance(family);
    float start = own > volumetric ? own : volumetric;  // where the main view's height fog starts
    if (only && !(g_rangeNow > 0.f)) start = (own > volumetric ? own - volumetric : 0.f) + kWaterHazeShare * volumetric;  // level 1: a stretch without haze in the view too, and a share of the volumetric part
    float cutoff = At<float>(fog, kFogCutoff);
    if (!(cutoff > 0.f) || cutoff > maxDistance * 0.99f) cutoff = maxDistance * 0.99f;
    const uint32_t one = 1;
    memcpy(fog + kFogStartDistance, &start, 4);
    memcpy(fog + kFogCutoff, &cutoff, 4);
    memcpy(tracing + kTracingSampleFog, &one, 4);
    const bool first = !s_passes.load(std::memory_order_relaxed) && !s_software.load(std::memory_order_relaxed);  // since the last report
    if (first || start < s_startLow.load(std::memory_order_relaxed)) s_startLow.store(start, std::memory_order_relaxed);
    if (first || start > s_startHigh.load(std::memory_order_relaxed)) s_startHigh.store(start, std::memory_order_relaxed);
    s_start.store(start, std::memory_order_relaxed);
    s_cutoff.store(cutoff, std::memory_order_relaxed);
    (hardware ? s_passes : s_software).fetch_add(1, std::memory_order_relaxed);
    return only;
}


// in place of the ray generation's call of Lumen::GetMaxTraceDistance, every reflection pass; the stub adds the pass and whether
// the radiance cache is used. The tracer's call (ParamHook) follows in the same function, on this thread.
float RangeHook(const uint8_t* view, uint32_t pass, uint32_t radianceCache)
{
    const float own = g_maxDistance(view);
    g_lastPass = pass;
    g_lastRadianceCache = radianceCache;
    g_rangeNow = 0.f;
    bool wanted = g_rayTraced.load(std::memory_order_relaxed) == 2;
    if (!wanted || pass != kPassWater || !g_on.load(std::memory_order_relaxed) || !g_sampleColor) return own;
    if (Indoors(view, nullptr)) return own;
    s_rangeOwn.store(own, std::memory_order_relaxed);
    const uint8_t* const family = At<const uint8_t*>(view, kViewFamily);
    if (!family || radianceCache || !HardwareReflections(family) || !ScreenTracesUsed(family)) {
        s_rangeNot.fetch_add(1, std::memory_order_relaxed);
        return own;
    }
    float x = kPictureRange;
    g_rangeNow = x;
    if (s_range.fetch_add(1, std::memory_order_relaxed) == 0) { s_rangeLow.store(x); s_rangeHigh.store(x); }
    if (x < s_rangeLow.load(std::memory_order_relaxed)) s_rangeLow.store(x);
    if (x > s_rangeHigh.load(std::memory_order_relaxed)) s_rangeHigh.store(x);
    return x;
}

// in place of TraceReflections' call; the stub adds the 7th argument (TraceReflections' own ReflectionTracingParameters)
void ParamHook(void* graph, uint8_t* view, void* sceneData, void* frame, bool feedback, uint8_t* tracing, const uint8_t* reflection)
{
    g_original(graph, view, sceneData, frame, feedback, tracing);
    g_lastReflection = reflection;
    bool only = false, ranged = false;
    if (g_on.load(std::memory_order_relaxed) && reflection && At<uint32_t>(reflection, kReflPass) == kPassWater) {
        ranged = g_rangeNow > 0.f;  // a pass begun with a border ends with it
        const bool indoors = !ranged && Indoors(view, reflection);
        const int level = g_screenTraces ? g_rayTraced.load(std::memory_order_relaxed) : 0;
        const uint8_t* const family = At<const uint8_t*>(view, kViewFamily);
        // level 2 with the game's screen traces off: all of it is ray traced already, as at level 1
        const bool all = level == 1 || (level == 2 && !ranged && family && !ScreenTracesUsed(family));
        if (indoors) s_indoors.fetch_add(1, std::memory_order_relaxed);  // the game's haze, picture colour and screen traces
        else only = Apply(view, tracing, reflection, ranged || all);
        if (ranged && !only) s_rangeNoHaze.fetch_add(1, std::memory_order_relaxed);
    }
    if (g_sampleColor) *g_sampleColor = ranged && only ? 0 : *g.sampleColor;
    // here `only` still means: this water pass has ray hits that stand (levels 1 and 2, outdoors, hardware ray tracing)
    FarWorld(only, reflection && At<uint32_t>(reflection, kReflPass) == kPassOpaque);
    WaterSkyLightPass(only, view);  // WaterReflectionSkyLight (render/water_sky_light.cpp)
    if (ranged) only = false;  // the picture first, up to the border
    g_rangeNow = 0.f;
    if (g_screenTraces) {  // read by the tracer right after this call, on this thread
        *g_screenTraces = only ? 0 : *g.screenTraces;
        if (only) s_rayTraced.fetch_add(1, std::memory_order_relaxed);
    }
}

// the one match of a pattern in [from, from + size), or nullptr
uint8_t* One(const GameModule& game, uint8_t* from, size_t size, const char* pattern)
{
    if (!game.text.Contains(from) || !game.text.Contains(from + size)) return nullptr;
    const auto hits = FindAll({from, from + size}, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] : nullptr;
}

// the read behind the far height; the haze fix is in place already
bool InstallFarWorld(const GameModule& game)
{
    const auto fail = [](const char* why) { Log("[waterfog] %s: the far height for WaterFarTrees cannot be held", why); return false; };
    const auto height = FindAll(game.text, ParsePattern(kFarHeight));
    if (height.size() != 1) return fail("the tracer's read of the far height not found");
    uint8_t* const var = RipTarget(height[0], 3, 7);
    if (!var || game.text.Contains(var) || !ReadableRange(var, sizeof(void*))) return fail("the far height's variable is not where expected");
    auto* const cell = reinterpret_cast<FarCell*>(AllocNearGame(sizeof(FarCell)));  // stays writable
    if (!cell) return fail("no free memory near the game's code");
    const int64_t toCell = reinterpret_cast<uint8_t*>(cell) - (height[0] + 7);
    if (toCell != static_cast<int32_t>(toCell)) {
        FreeOwnCode(cell);
        return fail("our memory is out of reach");
    }
    g_farHeight = reinterpret_cast<float* const*>(var);
    const float* const now = *g_farHeight;  // not there yet while the game starts
    *cell = {&cell->unused, 0.f, now && ReadableRange(now, 2 * sizeof(float)) ? now[1] : kFarGame};  // the game's height, until the first pass
    const int32_t toCell32 = static_cast<int32_t>(toCell);
    uint8_t load[7] = {0x48, 0x8B, 0x05};  // mov rax,[cell]
    memcpy(load + 3, &toCell32, 4);
    g_far = cell;  // from here on FarWorld keeps the cell's height current
    if (!WriteCode(height[0], load)) {
        g_far = nullptr;
        FreeOwnCode(cell);
        return fail("could not patch the far height's read");
    }
    g_farHeightAt = height[0];
    Log("[waterfog] the far height's read exe+0x%X installed for WaterFarTrees (the variable at exe+0x%X)", static_cast<unsigned>(height[0] - game.base),
        static_cast<unsigned>(var - game.base));
    return true;
}

// the call and the read behind WaterReflectionRayTraced=2; the haze fix is in place already
void InstallScreenRange()
{
    const auto fail = [](const char* why) { Log("[waterfog] %s: WaterReflectionRayTraced=2 unavailable (it then acts as 0)", why); };
    if (!g.rangeCall) return fail("the ray generation's longest distance or the tracer's picture colour question not found");
    uint8_t* const stub = AllocNearGame(32);
    auto* const number = reinterpret_cast<int32_t*>(AllocNearGame(16));  // stays writable
    const auto drop = [&](const char* why) {
        if (stub) FreeOwnCode(stub);
        if (number) FreeOwnCode(number);
        fail(why);
    };
    if (!stub || !number) return drop("no free memory near the game's code");
    // mov edx,[rbp+154h] (the pass); movzx r8d,byte [rsp+72h + 8] (the caller's radiance cache flag); jmp the hook
    const uint8_t code[] = {0x8B, 0x95, 0x54, 0x01, 0x00, 0x00, 0x44, 0x0F, 0xB6, 0x44, 0x24, 0x7A, 0xFF, 0x25, 0, 0, 0, 0};
    void* const hook = reinterpret_cast<void*>(&RangeHook);
    memcpy(stub, code, sizeof code);
    memcpy(stub + sizeof code, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) return drop("the stub's protection");
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    const int64_t toStub = stub - (g.rangeCall + 5), toNumber = reinterpret_cast<uint8_t*>(number) - (g.sampleColorRead + 6);
    if (toStub != static_cast<int32_t>(toStub) || toNumber != static_cast<int32_t>(toNumber)) return drop("our memory is out of reach");
    *number = *g.sampleColor;
    uint8_t read[6] = {0x8B, 0x0D}, call[5] = {0xE8};
    const int32_t toNumber32 = static_cast<int32_t>(toNumber), toStub32 = static_cast<int32_t>(toStub);
    memcpy(read + 2, &toNumber32, 4);
    memcpy(call + 1, &toStub32, 4);
    g_maxDistance = reinterpret_cast<DistanceFn>(g.maxDistance);
    if (!WriteCode(g.sampleColorRead, read)) return drop("could not patch the picture colour question");
    g_sampleColor = number;  // from here on the number must be kept up to date (ParamHook) and must stay
    if (!WriteCode(g.rangeCall, call)) {
        FreeOwnCode(stub);
        return fail("could not patch the ray generation's call");
    }
    g_rangeInstalled = true;
    Log("[waterfog] the ray generation's distance call exe+0x%X, the picture colour question exe+0x%X: installed for WaterReflectionRayTraced=2",
        static_cast<unsigned>(g.rangeCall - Game().base), static_cast<unsigned>(g.sampleColorRead - Game().base));
}

}  // namespace

const char* WaterReflectionFogFind(const GameModule& game, WaterReflectionFogSites* out)
{
    WaterReflectionFogSites s;
    const auto traceCalls = FindAll(game.text, ParsePattern(kTraceCall));
    if (traceCalls.size() != 1) return "Lumen's call of its reflection tracer not found";
    uint8_t* const setup = traceCalls[0] - 0x1200;  // the same function wrote the parameters before this call
    if (!One(game, setup, 0x1200, kPassWrite) || !One(game, setup, 0x1200, kNearWrite) || !One(game, setup, 0x1200, kFarWrite))
        return "the reflection pass and its longest rays not where they were";
    uint8_t* const trace = RipTarget(traceCalls[0] + kTraceCallAt, 1, 5);
    uint8_t* const keep = One(game, trace, 0x100, kKeepArg);
    uint8_t* const call = One(game, trace, 0x500, kParamCall);
    if (!keep || !call) return "the reflection tracer does not ask for its parameters as known";
    s.call = call + kParamCallAt;
    s.params = RipTarget(s.call, 1, 5);
    // WaterReflectionRayTraced only: without it the haze fix still works
    s.screenCompare = One(game, s.call + 5, 0x100, kScreenTraces);
    if (s.screenCompare) s.screenTraces = reinterpret_cast<const int32_t*>(RipTarget(s.screenCompare, 3, 7));
    // the ray generation's longest distance; the call itself is for WaterReflectionRayTraced=2 only
    uint8_t* const range = One(game, setup, 0x1200, kRangeCall);
    uint8_t* const distance = range ? RipTarget(range + kRangeCallAt, 1, 5) : nullptr;
    if (distance && One(game, distance, 0x21, kMaxDistance) == distance) {
        s.traceDistance = At<uint32_t>(distance, kMaxDistanceSetting);  // every level: is the view indoors?
        if (s.screenCompare && One(game, setup, 0x1200, kRadianceCache)) {
            s.rangeCall = range + kRangeCallAt;
            s.maxDistance = distance;
            s.sampleColorRead = s.screenCompare + kSampleColorAt;
            s.sampleColor = reinterpret_cast<const int32_t*>(RipTarget(s.sampleColorRead, 2, 6));
        }
    }
    uint8_t* const hw = One(game, trace, 0x1000, kHardware);
    if (!hw) return "the question whether reflections use hardware ray tracing not found";
    s.hardware = RipTarget(hw + kHwAsk, 1, 5);
    s.hardwareVariable = reinterpret_cast<const int32_t* const*>(RipTarget(hw + kHwVariable, 3, 7));
    if (!game.text.Contains(s.hardware)) return "the hardware ray tracing question not as known";
    uint8_t* const sample = One(game, s.params, 0x300, kSampleFog);
    uint8_t* const store = One(game, s.params, 0x300, kFogBufferStore);
    if (!sample || !store || store < sample) return "the tracing parameters' fog fields not found";
    s.createFog = RipTarget(sample + kSampleFogCreate, 1, 5);
    uint8_t* const first = One(game, s.createFog, 0x400, kFogFirst);
    uint8_t* const fourth = One(game, s.createFog, 0x400, kFogFourth);
    uint8_t* const make = One(game, s.createFog, 0x400, kFogMakeBuffer);
    if (!first || !fourth || !make) return "the fog buffer's contents not as known";
    s.viewFog = At<uint32_t>(first, 3);
    if (At<uint32_t>(fourth, 3) != s.viewFog + 0x30) return "the view's fog vectors not as known";
    if (!One(game, RipTarget(make + 4, 1, 5), 0x80, kBufferCtor)) return "the engine's buffer object not as known";
    const auto vol = FindAll(game.text, ParsePattern(kVolumetric));
    if (vol.empty()) return "the engine's volumetric fog question not found";
    s.shouldFog = RipTarget(vol[0] + kVolShould, 1, 5);
    s.volumetricFog = reinterpret_cast<const int32_t*>(RipTarget(vol[0] + kVolSwitch, 2, 7));
    s.sceneFogNum = At<uint32_t>(vol[0], kVolNum);
    s.sceneFogData = At<uint32_t>(vol[0], kVolData);
    for (uint8_t* v : vol)
        if (RipTarget(v + kVolShould, 1, 5) != s.shouldFog || RipTarget(v + kVolSwitch, 2, 7) != reinterpret_cast<const uint8_t*>(s.volumetricFog) ||
            At<uint32_t>(v, kVolNum) != s.sceneFogNum || At<uint32_t>(v, kVolData) != s.sceneFogData)
            return "the engine's volumetric fog questions disagree";
    if (s.sceneFogNum != s.sceneFogData + 8 || !game.text.Contains(s.shouldFog)) return "the scene's fog list not as known";
    *out = s;
    return nullptr;
}

bool InstallWaterReflectionFog(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[waterfog] %s: WaterReflectionFogFix unavailable", why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    WaterReflectionFogSites s;
    if (const char* const why = WaterReflectionFogFind(game, &s)) return fail(why);
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return fail("no free memory near the game's code");
    // the caller's [rbp-68h] into its own outgoing argument area as the 7th argument ([rsp+38h] behind the return address)
    const uint8_t code[] = {0x48, 0x8B, 0x45, 0x98, 0x48, 0x89, 0x44, 0x24, 0x38, 0xFF, 0x25, 0, 0, 0, 0};
    void* const hook = reinterpret_cast<void*>(&ParamHook);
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
    g_original = reinterpret_cast<ParamFn>(s.params);
    g_shouldFog = reinterpret_cast<FamilyFn>(s.shouldFog);
    g_hardware = reinterpret_cast<FamilyFn>(s.hardware);
    if (!WriteCode(s.call, patch)) { FreeOwnCode(stub); return fail("could not patch the call"); }
    g_installed = true;
    if (s.screenCompare) {
        // the number stays writable, so not in the stub's page
        auto* const number = reinterpret_cast<int32_t*>(AllocNearGame(16));
        const int64_t reach = number ? reinterpret_cast<uint8_t*>(number) - (s.screenCompare + 7) : INT64_MAX;
        uint8_t compare[7] = {0x44, 0x39, 0x3D};
        if (reach == static_cast<int32_t>(reach)) {
            *number = *s.screenTraces;
            const int32_t reach32 = static_cast<int32_t>(reach);
            memcpy(compare + 3, &reach32, 4);
            if (WriteCode(s.screenCompare, compare)) g_screenTraces = number;
        }
        if (!g_screenTraces && number) FreeOwnCode(number);
    }
    InstallScreenRange();
    if (!g_screenTraces) Log("[waterfog] the tracer's screen trace question not found or not patched: WaterReflectionRayTraced unavailable");
    if (!s.traceDistance) Log("[waterfog] the view's trace distance setting not found: indoors is told by the reflections' near distance instead");
    Log("[waterfog] the reflection tracer's parameter call exe+0x%X (exe+0x%X), fog buffer exe+0x%X, view fog +0x%X, scene fogs +0x%X, view trace distance +0x%X: installed",
        static_cast<unsigned>(s.call - game.base), static_cast<unsigned>(s.params - game.base),
        static_cast<unsigned>(s.createFog - game.base), s.viewFog, s.sceneFogData, s.traceDistance);
    return true;
}

void SetWaterReflectionFog(bool on)
{
    if (!g_installed || g_on.exchange(on) == on) return;
    Log("[waterfog] %s", on ? "ray-traced water reflections get the distance haze" : "off: ray-traced water reflections without haze, as the game");
}

void SetWaterReflectionRayTraced(int level)
{
    if (!g_installed || !g_screenTraces || g_rayTraced.exchange(level) == level) return;
    if (level == 2 && !g_rangeInstalled) Log("[waterfog] WaterReflectionRayTraced=2 cannot act in this game version: the haze fix alone");
    else if (level == 2) Log("[waterfog] water reflections from the picture up to %.0f m from the water, ray traced beyond (while WaterReflectionFogFix is on)", kPictureRange / 100.f);
    else Log("[waterfog] %s", level ? "water reflections from ray tracing only (while WaterReflectionFogFix is on)" : "water reflections from the picture first, as the game");
}

float FarWorldScene() { return FarSceneLift(); }
float FarWorldSceneOwn(float cm) { return FarSceneOwnLift(cm); }
bool FarWorldWanted() { return g_far && !g_farBroken.load(std::memory_order_relaxed) && FarWanted(); }
bool WaterTakesRayHits() { return FarWanted(); }

bool InstallWaterFarWorld(bool beforeGameCode)
{
    if (!g_installed) return false;
    if (g_far) return true;
    // the ray tracing scene's hook gives the far height back; without it nothing may act
    if (!InstallRtDeadTrim(beforeGameCode)) {
        Log("[waterfog] the ray tracing scene's hook is not installed: the far height for WaterFarTrees cannot be held");
        return false;
    }
    return InstallFarWorld(Game());
}

// Monitor thread, once a second
void WaterFarHeightSay()
{
    if (!g_farBroken.load() || g_farSaidBroken) return;
    g_farSaidBroken = true;
    Log("[waterfog] the far height's variable could not be written: WaterFarTrees does nothing until the next start");
}


bool WaterFarWorldTest(const GameModule& game)
{
    const auto height0 = FindAll(game.text, ParsePattern(kFarHeight));
    if (g_far || height0.size() != 1) return false;  // still the game's although the haze fix is in
    uint8_t wasHeight[kFarHeightSize];
    memcpy(wasHeight, height0[0], sizeof wasHeight);
    if (!InstallFarWorld(game) || !g_far || g_farHeightAt != height0[0]) return false;
    uint8_t* const cell = reinterpret_cast<uint8_t*>(g_far);
    // only the read's address changed, and it leads to our number
    bool good = !game.text.Contains(cell) && RipTarget(g_farHeightAt, 3, 7) == cell && !memcmp(g_farHeightAt, wasHeight, 3) &&
                !memcmp(g_farHeightAt + 7, wasHeight + 7, kFarHeightSize - 7) && g_far->read + 1 == &g_far->height;
    float height[2] = {100000.f, 100000.f};  // the game thread's value, the render thread's
    float* h = height;
    const auto keepH = g_farHeight;
    const bool keepOn = g_on.exchange(true);
    const int keepLevel = g_rayTraced.exchange(1);
    g_farHeight = &h;
    const float G = 100000.f, U = 300000.f;
    const auto var = [&](float gameThread, float renderThread) { good = good && height[0] == gameThread && height[1] == renderThread; };
    const auto pass = [&](bool water, float z) {
        FarWorld(water);
        good = good && g_far->height == z;
    };
    // the list way's own lift (WaterFarTrees): scene and rays agree
    good = good && FarWorldScene() == 0.f;  var(G, G);  pass(true, G);    // no scene of ours yet: the game's numbers
    good = good && FarWorldSceneOwn(U) == U && g_farScene.load() == U;  var(G, U);
    pass(false, U);                                       // every other pass's rays start where the variable says
    pass(true, 0.f);                                      // the water's at the real height
    good = good && FarWorldScene() == 0.f && g_farScene.load() == 0.f;  var(G, G);  pass(true, G);  // a scene the far list has not decided: back at once
    good = good && FarWorldSceneOwn(U) == U;
    height[0] = height[1] = 130000.f;  pass(true, 130000.f);  // the console moves the variable in between: this pass goes where it says
    good = good && FarWorldSceneOwn(U) == U;  var(130000.f, U);  pass(true, 0.f);  // the next scene holds it again
    good = good && FarWorldSceneOwn(0.f) == 0.f;  var(130000.f, 130000.f);  // and what comes back is the console's value
    good = good && FarWorldSceneOwn(U) == U;
    height[0] = height[1] = 250000.f;                     // somebody else's value while ours was held: left alone when we let go
    good = good && FarWorldSceneOwn(0.f) == 0.f;  var(250000.f, 250000.f);  pass(true, 250000.f);
    height[0] = height[1] = G;
    g_rayTraced = 2;
    good = good && FarWorldWanted() && WaterTakesRayHits() && FarWorldSceneOwn(U) == U && FarWorldSceneOwn(0.f) == 0.f;  var(G, G);
    g_rayTraced = 1;
    h = nullptr;
    good = good && FarWorldSceneOwn(U) == 0.f;  pass(false, G);  pass(true, G);  // the game's variable is not there yet: nothing acts
    h = height;
    g_farHeight = reinterpret_cast<float* const*>(uintptr_t{0x10});  // nothing readable there: given up for good, no crash
    good = good && FarWorldSceneOwn(U) == 0.f && g_farBroken.load() && !FarWorldWanted();
    g_farHeight = &h;
    good = good && FarWorldSceneOwn(U) == 0.f && FarWorldScene() == 0.f && height[1] == G;
    g_farBroken = false;
    // ... and the way back without a scene: 60 drawn frames, counted on the render thread
    good = good && FarWorldWanted() && FarWorldSceneOwn(U) == U && g_farScene.load() == U;  var(G, U);  pass(true, 0.f);
    for (int i = 0; i < kFarIdleFrames - 1; ++i) FarWorld(false, true);
    var(G, U);                                            // 59 drawn frames without a scene: still held
    good = good && g_farHeld.load() == U;
    FarWorld(false, true);   var(G, G);                   // the 60th: the game's value back
    good = good && g_farHeld.load() == 0.f && g_farScene.load() == 0.f;
    pass(true, G);
    good = good && FarWorldSceneOwn(U) == U;
    for (int i = 0; i < 4 * kFarIdleFrames; ++i) {        // scenes keep coming, now and then: held all the time
        if (i % 50 == 49) good = good && FarWorldSceneOwn(U) == U;
        FarWorld(i % 2 == 0, true);
        good = good && height[1] == U;
    }
    good = good && FarWorldSceneOwn(U) == U;
    for (int i = 0; i < 500; ++i) FarWorld(true, false);  // passes that are not a frame's first do not count
    var(G, U);
    good = good && FarWorldSceneOwn(0.f) == 0.f;  var(G, G);  pass(true, G);  // a scene that is the game's: back at once
    for (int i = 0; i < 2 * kFarIdleFrames; ++i) FarWorld(false, true);       // nothing held: nothing to take back
    var(G, G);
    g_rayTraced = 0;
    good = good && !FarWorldWanted() && FarWorldSceneOwn(U) == 0.f;  var(G, G);  // the water is not ray traced: never lifted
    g_rayTraced = 1;
    g_on = false;
    good = good && !FarWorldWanted() && FarWorldSceneOwn(U) == 0.f;  var(G, G);  // the haze fix off: never lifted
    g_on = true;
    good = good && FarWorldSceneOwn(U) == U && FarWorldSceneOwn(0.f) == 0.f && g_farHeld.load() == 0.f;
    g_on = keepOn;
    g_rayTraced = keepLevel;
    g_farHeight = keepH;
    g_farScene = 0.f;
    g_farHeld = 0.f;
    g_farBroken = false;
    g_farIdle = 0;
    s_farPasses = s_farScenes = 0;
    // the game's bytes back, as the test found them
    good = WriteCode(g_farHeightAt, wasHeight) && good;
    FreeOwnCode(g_far);
    g_far = nullptr;
    g_farHeightAt = nullptr;
    g_farHeight = nullptr;
    return good && FindAll(game.text, ParsePattern(kFarHeight)).size() == 1;
}


void LogWaterReflectionFogStats()
{
    LogWaterSkyLightStats();
    const uint64_t ranged = s_range.exchange(0), rangeNot = s_rangeNot.exchange(0), rangeNoHaze = s_rangeNoHaze.exchange(0);
    if (ranged || rangeNot)
        Log("[waterfog] ray traced beyond a border since the last report: %llu water passes with %.1f to %.1f m (the game's own near distance %.1f m), %llu not possible (software Lumen, radiance cache or no screen traces), %llu without haze (the picture's colour kept on ray hits)",
            ranged, s_rangeLow.load() / 100.f, s_rangeHigh.load() / 100.f, s_rangeOwn.load() / 100.f, rangeNot, rangeNoHaze);
    const uint64_t farPasses = s_farPasses.exchange(0), farScenes = s_farScenes.exchange(0);
    if (farPasses || farScenes)
        Log("[waterfog] WaterFarTrees since the last report: %llu ray tracing scenes with far trees and far land for the water, %llu water passes that met them", farScenes, farPasses);
    if (const uint64_t only = s_rayTraced.exchange(0)) Log("[waterfog] water reflections from ray tracing only since the last report: %llu", only);
    const uint64_t indoors = s_indoors.exchange(0), n = s_passes.exchange(0), soft = s_software.exchange(0), none = s_noFog.exchange(0), refused = s_refused.exchange(0);
    if (!n && !soft && !none && !refused && !indoors) return;
    Log("[waterfog] water reflection passes since the last report: %llu with haze with hardware ray tracing and %llu with software Lumen (last from %.0f to %.0f; lowest start %.0f, highest %.0f), %llu in scenes without fog, %llu left as the game made them, %llu indoors, left as the game made them (the view's trace distance, last: %.0f m)",
        n, soft, s_start.load(), s_cutoff.load(), s_startLow.load(), s_startHigh.load(), none, refused, indoors, s_traceDistance.load() / 100.f);
}

int WaterReflectionFogTestLogic()
{
    const WaterReflectionFogSites keepSites = g;
    const ParamFn keepOriginal = g_original;
    const FamilyFn keepShould = g_shouldFog, keepHardware = g_hardware;
    const bool keepOn = g_on.load();
    const int keepRayTraced = g_rayTraced.load();
    int32_t* const keepScreen = g_screenTraces;
    static int32_t gameScreen, ourScreen;
    alignas(16) static uint8_t view[0x100], family[0x60], scene[0x40], fogs[0xA0], tracing[0x80], buffer[0x30], contents[0xC0], refl[0x60];
    static int32_t volumetric;
    static bool fogShown, hardwareUsed;
    static int32_t variable[2];
    static const int32_t* variablePointer = variable;
    static int calls;
    g = {};
    g.viewFog = 0x40;
    g.traceDistance = 0xF0;
    g.sceneFogData = 0x10;
    g.sceneFogNum = 0x18;
    g.volumetricFog = &volumetric;
    g.hardwareVariable = &variablePointer;
    g_hardware = [](const uint8_t* f) { return f == family && hardwareUsed; };
    g_shouldFog = [](const uint8_t* f) { return f == family && fogShown; };
    // the engine's part: the number from its variable (0) and a new buffer with the view's vectors
    g_original = [](void*, uint8_t* v, void*, void*, bool feedback, uint8_t* t) {
        calls += feedback ? 1 : 100;
        memset(contents, 0, sizeof contents);
        memcpy(contents, v + 0x40, 0x10);
        memcpy(contents + 0x30, v + 0x70, 0x10);
        const uint32_t zero = 0;
        memcpy(t + kTracingSampleFog, &zero, 4);
        const uint8_t* const b = buffer;
        memcpy(t + kTracingFogBuffer, &b, 8);
    };
    const auto put = [](uint8_t* at, size_t off, auto v) { memcpy(at + off, &v, sizeof v); };
    const auto reset = [&] {
        for (auto [p, n] : {std::pair<uint8_t*, size_t>{view, sizeof view}, {family, sizeof family}, {scene, sizeof scene}, {fogs, sizeof fogs},
                            {tracing, sizeof tracing}, {buffer, sizeof buffer}, {refl, sizeof refl}}) memset(p, 0, n);
        put(view, kViewFamily, static_cast<uint8_t*>(family));
        put(family, kFamilyScene, static_cast<uint8_t*>(scene));
        family[kFamilyFlags] = 1;
        put(scene, 0x10, static_cast<uint8_t*>(fogs));
        put(scene, 0x18, int32_t{1});
        fogs[kFogEnabled] = 1;
        put(fogs, kFogDistance, 10000.f);
        put(view, 0x40, 0.5f);
        put(view, 0x4C, 200.f);
        put(view, 0xF0, 80000.f);  // outdoors
        put(buffer, kBufferContents, static_cast<uint8_t*>(contents));
        put(refl, kReflPass, kPassWater);
        put(refl, kReflMaxDistance, 1000000.f);
        put(refl, kReflNearDistance, 20000.f);
        volumetric = 1;
        hardwareUsed = true;
        variable[0] = 0;  // the game thread's value is not asked
        variable[1] = 1;
        fogShown = true;
        g_on = true;
        g_rayTraced = 0;
        g.screenTraces = &gameScreen;
        gameScreen = 1;
        ourScreen = 7;
        g_screenTraces = &ourScreen;
    };
    const auto run = [&](uint32_t sample, float start, float cutoff) {
        ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl);
        return At<uint32_t>(tracing, kTracingSampleFog) == sample && At<float>(contents, kFogStartDistance) == start && At<float>(contents, kFogCutoff) == cutoff;
    };
    unsigned bad = 0;
    int bit = 0;
    const auto expect = [&](bool ok) { if (!ok) bad |= 1u << bit; ++bit; };
    calls = 0;
    const float kCut = 1000000.f * 0.99f;
    reset(); expect(run(1, 10000.f, kCut));                                        // 0: water
    reset(); put(refl, kReflPass, uint32_t{0}); expect(run(0, 200.f, 0.f));         // 1: the land's reflections: untouched
    reset(); put(refl, kReflPass, uint32_t{2}); expect(run(0, 200.f, 0.f));         // 2: glass: untouched
    reset(); g_on = false; expect(run(0, 200.f, 0.f));                              // 3: key off
    reset(); fogShown = false; expect(run(0, 200.f, 0.f));                          // 4: no fog in the scene
    reset(); volumetric = 0; expect(run(1, 200.f, kCut));                           // 5: no volumetric fog: the fog's own start
    reset(); family[kFamilyFlags] = 0; expect(run(1, 200.f, kCut));                 // 6
    reset(); put(scene, 0x18, int32_t{0}); expect(run(1, 200.f, kCut));             // 7
    reset(); fogs[kFogEnabled] = 0; expect(run(1, 200.f, kCut));                    // 8
    reset(); put(view, 0x4C, 30000.f); expect(run(1, 30000.f, kCut));               // 9: a fog that starts farther away
    reset(); put(view, 0x7C, 50000.f); expect(run(1, 10000.f, 50000.f));            // 10: the game's own nearer cut-off stays
    reset(); put(view, 0x7C, 2000000.f); expect(run(1, 10000.f, kCut));             // 11: ... a farther one would fog the sky
    reset(); put(refl, kReflMaxDistance, 20000.f); expect(run(1, 10000.f, 20000.f * 0.99f));  // 12: no far field
    reset(); put(buffer, kBufferRhi, uint64_t{1}); expect(run(0, 200.f, 0.f));      // 13: already on its way to the GPU
    reset(); put(buffer, kBufferContents, static_cast<uint8_t*>(contents) + 4); expect(run(0, 200.f, 0.f));  // 14: not the view's fog
    reset(); put(buffer, kBufferContents, uint64_t{0}); expect(run(0, 200.f, 0.f));  // 15
    reset(); put(refl, kReflMaxDistance, 0.f); expect(run(0, 200.f, 0.f));          // 16
    const float kNear = 20000.f * 0.99f;
    reset(); hardwareUsed = false; expect(run(1, 10000.f, kNear));                  // 17: software Lumen: rays end at the near distance
    reset(); variable[1] = 0; expect(run(1, 10000.f, kNear));                       // 18: hardware ray tracing on, but not for reflections
    reset(); hardwareUsed = false; put(refl, kReflNearDistance, 200000.f); expect(run(1, 10000.f, 65000.f * 0.99f));  // 19
    const auto screen = [&](int32_t want) { ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl); return ourScreen == want; };
    const auto resetRt = [&] { reset(); g_rayTraced = 1; };
    resetRt(); expect(screen(0) && At<float>(contents, kFogStartDistance) == 4000.f && At<float>(contents, kFogCutoff) == kCut);  // 20: water from ray tracing only, haze after 0.4 of the volumetric distance
    resetRt(); put(refl, kReflPass, uint32_t{0}); expect(screen(1));                  // 21: the land: the game's value
    resetRt(); g_rayTraced = 0; expect(screen(1));                                // 22
    resetRt(); g_on = false; expect(screen(1));                                       // 23: not without the haze
    resetRt(); hardwareUsed = false; expect(screen(1));                               // 24: not with software Lumen
    resetRt(); put(buffer, kBufferRhi, uint64_t{1}); expect(screen(1));               // 25: haze refused: as the game
    resetRt(); fogShown = false; expect(screen(0));                                   // 26: a scene without fog needs none
    resetRt(); gameScreen = 0; g_rayTraced = 0; expect(screen(0));                // 27: the player's own choice (the option off)
    resetRt(); variable[1] = 0; expect(screen(1));                                    // 28: reflections without hardware ray tracing
    resetRt(); put(refl, kReflPass, uint32_t{2}); expect(screen(1));                  // 29: glass
    resetRt(); g_screenTraces = nullptr; expect(screen(7) && At<uint32_t>(tracing, kTracingSampleFog) == 1);  // 30: compare not patched: haze only
    expect(calls == bit);                                                          // 31: the engine's own call once each time, its flag passed on
    g = keepSites;
    g_original = keepOriginal;
    g_shouldFog = keepShould;
    g_hardware = keepHardware;
    g_on = keepOn;
    g_rayTraced = keepRayTraced;
    g_screenTraces = keepScreen;
    s_passes = 0; s_software = 0; s_rayTraced = 0; s_noFog = 0; s_refused = 0; s_indoors = 0;
    return static_cast<int>(bad);
}

// the installed stub, called as TraceReflections does: rbp - 68h holds its reflection parameters, 7 argument slots below
bool WaterReflectionFogTestStub(const uint8_t* stub)
{
    static uint8_t view[8], reflection[0x60], tracing[8];
    static int seen;
    static uint64_t frame[0x20];
    seen = 0;
    memset(reflection, 0, sizeof reflection);
    // push rbp; mov rbp,rcx (fake frame); sub rsp,40h; the five other arguments from r8 (an array); call rdx (the stub); add rsp,40h; pop rbp; ret
    const uint8_t code[] = {0x55, 0x48, 0x89, 0xCD, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x89, 0xD0, 0x4D, 0x89, 0xC2, 0x49, 0x8B, 0x4A, 0x28, 0x48, 0x89, 0x4C, 0x24, 0x28,
                            0xC6, 0x44, 0x24, 0x20, 0x01, 0x49, 0x8B, 0x0A, 0x49, 0x8B, 0x52, 0x08, 0x4D, 0x8B, 0x42, 0x10, 0x4D, 0x8B, 0x4A, 0x18, 0xFF, 0xD0,
                            0x48, 0x83, 0xC4, 0x40, 0x5D, 0xC3};
    auto* const page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!page) return false;
    memcpy(page, code, sizeof code);
    const ParamFn keep = g_original;
    g_original = [](void* graph, uint8_t* v, void* data, void* fr, bool feedback, uint8_t* t) {
        seen = graph == reinterpret_cast<void*>(1) && v == view && data == reinterpret_cast<void*>(3) && fr == reinterpret_cast<void*>(4) && feedback && t == tracing;
    };
    const uint8_t* const pointer = reflection;
    memcpy(reinterpret_cast<uint8_t*>(frame + 0x10) - 0x68, &pointer, 8);
    void* args[] = {reinterpret_cast<void*>(1), view, reinterpret_cast<void*>(3), reinterpret_cast<void*>(4), nullptr, tracing};
    g_lastReflection = nullptr;
    reinterpret_cast<void (*)(void*, const void*, void**)>(page)(frame + 0x10, stub, args);
    g_original = keep;
    VirtualFree(page, 0, MEM_RELEASE);
    return seen == 1 && g_lastReflection == reflection;
}

uint64_t WaterReflectionRangeTestLogic()
{
    const WaterReflectionFogSites keepSites = g;
    const ParamFn keepOriginal = g_original;
    const FamilyFn keepShould = g_shouldFog, keepHardware = g_hardware;
    const DistanceFn keepDistance = g_maxDistance;
    const bool keepOn = g_on.load();
    const int keepRayTraced = g_rayTraced.load();
    int32_t *const keepScreen = g_screenTraces, *const keepColor = g_sampleColor;
    static int32_t gameScreen, ourScreen, gameColor, ourColor, volumetric, variable[2];
    static const int32_t* variablePointer = variable;
    alignas(16) static uint8_t view[0x100], family[0x60], scene[0x40], fogs[0xA0], tracing[0x80], buffer[0x30], contents[0xC0], refl[0x60];
    static bool fogShown, hardwareUsed;
    static float ownDistance;  // what the game's distance function returns
    constexpr uint32_t kSetting = 0xF0;  // the view's LumenMaxTraceDistance
    g = {};
    g.viewFog = 0x40;
    g.sceneFogData = 0x10;
    g.sceneFogNum = 0x18;
    g.volumetricFog = &volumetric;
    g.hardwareVariable = &variablePointer;
    g.screenTraces = &gameScreen;
    g.sampleColor = &gameColor;
    g_screenTraces = &ourScreen;
    g_maxDistance = [](const uint8_t* v) { return v == view ? ownDistance : -1.f; };
    g_hardware = [](const uint8_t* f) { return f == family && hardwareUsed; };
    g_shouldFog = [](const uint8_t* f) { return f == family && fogShown; };
    g_original = [](void*, uint8_t* v, void*, void*, bool, uint8_t* t) {
        memset(contents, 0, sizeof contents);
        memcpy(contents, v + 0x40, 0x10);
        const uint32_t zero = 0;
        memcpy(t + kTracingSampleFog, &zero, 4);
        const uint8_t* const b = buffer;
        memcpy(t + kTracingFogBuffer, &b, 8);
    };
    const auto put = [](uint8_t* at, size_t off, auto v) { memcpy(at + off, &v, sizeof v); };
    const auto reset = [&] {
        for (auto [p, n] : {std::pair<uint8_t*, size_t>{view, sizeof view}, {family, sizeof family}, {scene, sizeof scene}, {fogs, sizeof fogs},
                            {tracing, sizeof tracing}, {buffer, sizeof buffer}, {refl, sizeof refl}}) memset(p, 0, n);
        put(view, kViewFamily, static_cast<uint8_t*>(family));
        put(family, kFamilyScene, static_cast<uint8_t*>(scene));
        family[kFamilyFlags] = 0x81;  // fog and screen traces shown
        put(scene, 0x10, static_cast<uint8_t*>(fogs));
        put(scene, 0x18, int32_t{1});
        fogs[kFogEnabled] = 1;
        put(fogs, kFogDistance, 10000.f);
        put(view, 0x4C, 5800.f);
        put(view, kSetting, 80000.f);  // outdoors, though the game's function and the pass say 20000: a TraceDistanceScale of 0.25
        g.traceDistance = kSetting;
        ownDistance = 20000.f;
        put(buffer, kBufferContents, static_cast<uint8_t*>(contents));
        put(refl, kReflPass, kPassWater);
        put(refl, kReflMaxDistance, 1000000.f);
        put(refl, kReflNearDistance, 20000.f);
        volumetric = 1;
        variable[1] = 1;
        hardwareUsed = fogShown = true;
        g_on = true;
        g_rayTraced = 2;
        g_rangeNow = 7.f;  // left by an earlier pass
        g_sampleColor = &ourColor;
        gameScreen = gameColor = 1;
        ourScreen = ourColor = 9;
    };
    // one reflection pass as the engine runs it: the ray generation's question, then the tracer's; what each got
    const auto pass = [&](uint32_t which, uint32_t radiance, float distance, int32_t screen, int32_t color, float start) {
        put(refl, kReflPass, which);
        const float got = RangeHook(view, which, radiance);
        ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl);
        const float haze = At<uint32_t>(tracing, kTracingSampleFog) ? At<float>(contents, kFogStartDistance) : -1.f;
        return got == distance && ourScreen == screen && ourColor == color && haze == start && g_rangeNow == 0.f;
    };
    uint64_t bad = 0;
    int bit = 0;
    const auto expect = [&](bool ok) { if (!ok) bad |= 1ull << bit; ++bit; };
    constexpr float X = kPictureRange;
    // the water's pass outdoors at a level
    const auto outdoors = [&](int level) {
        return level == 2 ? pass(1, 0, X, 1, 0, 10000.f) : level ? pass(1, 0, 20000.f, 0, 1, 4000.f) : pass(1, 0, 20000.f, 1, 1, 10000.f);
    };
    reset(); expect(pass(1, 0, X, 1, 0, 10000.f));                                // 0: water: picture to 280 m, no picture colour on hits, haze from the volumetric distance
    expect(pass(0, 0, 20000.f, 1, 1, -1.f));                                      // 1: the land's pass right after it: all the game's
    expect(pass(2, 0, 20000.f, 1, 1, -1.f));                                      // 2: glass
    reset(); g_rayTraced = 0; expect(pass(1, 0, 20000.f, 1, 1, 10000.f));         // 3: 0: the haze fix alone
    reset(); g_rayTraced = 1; expect(pass(1, 0, 20000.f, 0, 1, 4000.f));          // 4: 1: ray traced only, haze after 0.4 of the volumetric distance
    reset(); g_on = false; expect(pass(1, 0, 20000.f, 1, 1, -1.f));               // 5: not without the haze fix
    reset(); expect(pass(1, 1, 20000.f, 1, 1, 10000.f));                          // 6: radiance cache: the distance would end the ray: haze fix alone
    reset(); hardwareUsed = false; expect(pass(1, 0, 20000.f, 1, 1, 10000.f));    // 7: software Lumen
    reset(); variable[1] = 0; expect(pass(1, 0, 20000.f, 1, 1, 10000.f));         // 8: ... for reflections only
    reset(); gameScreen = 0; expect(pass(1, 0, 20000.f, 0, 1, 4000.f));           // 9: the player has screen traces off: ray traced anyway, as at 1
    reset(); family[kFamilyFlags] = 1; expect(pass(1, 0, 20000.f, 0, 1, 4000.f));  // 10: ... by the show flag
    reset(); gameScreen = 0; hardwareUsed = false; expect(pass(1, 0, 20000.f, 0, 1, 10000.f));  // 11: ... with software Lumen
    reset(); fogShown = false; expect(pass(1, 0, X, 1, 0, -1.f));                 // 12: a scene without fog
    reset(); put(buffer, kBufferRhi, uint64_t{1}); expect(pass(1, 0, X, 1, 1, -1.f));  // 13: haze refused: the picture's colour stays on hits
    reset(); gameColor = 2; expect(pass(1, 0, X, 1, 0, 10000.f) && pass(0, 0, 20000.f, 1, 2, -1.f));  // 14
    reset(); g_sampleColor = nullptr; expect(pass(1, 0, 20000.f, 1, 9, 10000.f));  // 15: that question not patched: haze fix alone
    reset(); put(view, kViewFamily, uint64_t{0}); expect(RangeHook(view, 1, 0) == 20000.f && g_rangeNow == 0.f);  // 16
    reset(); volumetric = 0; expect(pass(1, 0, X, 1, 0, 5800.f));                 // 17: no volumetric fog: the fog's own start
    reset(); volumetric = 0; put(view, 0x4C, 30000.f); expect(pass(1, 0, X, 1, 0, 30000.f));  // 18: a fog that starts far away
    reset(); put(view, 0x4C, 30000.f); expect(pass(1, 0, X, 1, 0, 30000.f));      // 19: ... behind the volumetric part
    // 20: switched while playing, pass after pass, nothing of one level stays in the next
    reset();
    bool live = true;
    for (int i = 0; i < 12; ++i) {
        const int level = "201021012021"[i] - '0';
        g_rayTraced = level;
        live = live && outdoors(level) && pass(0, 0, 20000.f, 1, 1, -1.f);
    }
    expect(live);
    // 21, 22: switched between the ray generation and the tracer: that pass keeps the border it began with; or none
    reset(); { const float got = RangeHook(view, 1, 0); g_rayTraced = 0; ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl); expect(got == X && ourScreen == 1 && ourColor == 0); }
    reset(); g_rayTraced = 0; { const float got = RangeHook(view, 1, 0); g_rayTraced = 2; ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl); expect(got == 20000.f && ourScreen == 1 && ourColor == 1); }
    bit = 32;  // the same numbers in the public build
    // indoors, at every level: the water's pass is the game's (distance, screen traces, picture colour, fog buffer), and so is the land's after it
    const auto game = [&](float distance, int32_t screen, int32_t color) {
        const bool water = pass(1, 0, distance, screen, color, -1.f) && At<float>(contents, kFogStartDistance) == 5800.f && At<float>(contents, kFogCutoff) == 0.f;
        return pass(0, 0, distance, screen, color, -1.f) && water;
    };
    const auto indoors = [&](int level) { reset(); put(view, kSetting, 20000.f); g_rayTraced = level; };
    const auto each = [&](auto change, float distance, int32_t screen, int32_t color) {
        bool same = true;  // not "ok": the lab part above has one
        for (int level = 0; level < 3; ++level) { indoors(level); change(); same = game(distance, screen, color) && same; }
        return same;
    };
    for (int level = 0; level < 3; ++level) {                                     // 32, 33, 34: levels 0, 1, 2; counted as indoors, not as "not possible"
        indoors(level);
        s_indoors = s_rangeNot = s_passes = s_rayTraced = 0;
        expect(game(20000.f, 1, 1) && s_indoors == 1 && s_rangeNot == 0 && s_passes == 0 && s_rayTraced == 0);
    }
    expect(each([&] { gameScreen = 0; }, 20000.f, 0, 1));                         // 35: the player's screen traces off stay off
    expect(each([&] { family[kFamilyFlags] = 1; }, 20000.f, 1, 1));               // 36: ... by the show flag, which the tracer asks itself
    expect(each([&] { hardwareUsed = false; }, 20000.f, 1, 1));                   // 37: software Lumen
    expect(each([&] { gameColor = 2; }, 20000.f, 1, 2));                          // 38: the game's other picture colour value
    expect(each([&] { g_on = false; }, 20000.f, 1, 1));                           // 39: with the haze fix off
    expect(each([&] { put(view, kSetting, 28000.f); }, 20000.f, 1, 1));           // 40: 280 m is indoors ...
    // 41: ... a little more is not, nor is no number
    live = true;
    for (int level = 0; level < 3; ++level)
        for (const float setting : {28001.f, 0.f}) { reset(); put(view, kSetting, setting); g_rayTraced = level; live = outdoors(level) && live; }
    expect(live);
    expect(each([&] { ownDistance = 80000.f; put(refl, kReflNearDistance, 80000.f); }, 80000.f, 1, 1));  // 42: a TraceDistanceScale of 4 does not make it outdoors
    // 43, 44: the setting not found (then there is no level 2 either): the pass's near distance is asked
    reset(); g.traceDistance = 0; g_rayTraced = 0; live = game(20000.f, 1, 1); g_rayTraced = 1; expect(game(20000.f, 1, 1) && live);
    reset(); g.traceDistance = 0; put(refl, kReflNearDistance, 80000.f); g_rayTraced = 0; live = outdoors(0); g_rayTraced = 1; expect(outdoors(1) && live);
    // 45: in and out from pass to pass, nothing of one stays in the next
    reset();
    live = true;
    for (int i = 0; i < 18; ++i) {
        const int level = i / 6;
        const bool inside = "010011"[i % 6] == '1';
        g_rayTraced = level;
        put(view, kSetting, inside ? 20000.f : 80000.f);
        live = (inside ? game(20000.f, 1, 1) : outdoors(level) && pass(0, 0, 20000.f, 1, 1, -1.f)) && live;
    }
    expect(live);
    // 46 to 51: the setting changes between the two hooks (it can not in the game): one whole state each time, and the land's pass after it is the game's
    const auto between = [&](int level, float before, float after, float distance, int32_t screen, int32_t color, float start) {
        reset();
        g_rayTraced = level;
        put(view, kSetting, before);
        const float got = RangeHook(view, 1, 0);
        put(view, kSetting, after);
        ParamHook(nullptr, view, nullptr, nullptr, true, tracing, refl);
        const float haze = At<uint32_t>(tracing, kTracingSampleFog) ? At<float>(contents, kFogStartDistance) : -1.f;
        return got == distance && ourScreen == screen && ourColor == color && haze == start && g_rangeNow == 0.f && pass(0, 0, 20000.f, 1, 1, -1.f);
    };
    expect(between(0, 80000.f, 20000.f, 20000.f, 1, 1, -1.f));                    // 46: out to in: the game's
    expect(between(1, 80000.f, 20000.f, 20000.f, 1, 1, -1.f));                    // 47
    expect(between(2, 80000.f, 20000.f, X, 1, 0, 10000.f));                       // 48: a pass begun with a border ends with it
    expect(between(0, 20000.f, 80000.f, 20000.f, 1, 1, 10000.f));                 // 49: in to out
    expect(between(1, 20000.f, 80000.f, 20000.f, 0, 1, 4000.f));                  // 50
    expect(between(2, 20000.f, 80000.f, 20000.f, 1, 1, 10000.f));                 // 51: begun without a border: the haze fix alone
    bit = 54;  // the same numbers in the public build
    // where the haze starts at 1: 0.4 of the volumetric fog's distance, and a stretch without haze in the view too
    const auto start1 = [&](float own, float distance, float want) {  // distance 0: the volumetric fog is off
        reset();
        g_rayTraced = 1;
        volumetric = distance > 0.f;
        if (volumetric) put(fogs, kFogDistance, distance);
        put(view, 0x4C, own);
        return pass(1, 0, 20000.f, 0, 1, want);
    };
    expect(start1(0.f, 10000.f, 4000.f) && start1(5800.f, 10000.f, 4000.f) && start1(10000.f, 10000.f, 4000.f) &&  // 54: the fog begins within the volumetric part ...
           start1(0.f, 4000.f, 1600.f) && start1(0.f, 6000.f, 2400.f));           // ... in fog weather
    expect(start1(30000.f, 10000.f, 24000.f) && start1(10001.f, 10000.f, 4001.f) && start1(5800.f, 4000.f, 3400.f));  // 55: ... behind it: the gap too
    expect(start1(0.f, 0.f, 0.f) && start1(5800.f, 0.f, 5800.f) && start1(30000.f, 0.f, 30000.f));  // 56: no volumetric fog: the fog's own start
    // 57: 1 with software Lumen: the hits do not stand, the haze starts where it does at 0
    reset(); g_rayTraced = 1; hardwareUsed = false; expect(pass(1, 0, 20000.f, 1, 1, 10000.f));
    bit = 59;  // the same numbers in the public build
    // WaterReflectionSkyLight: the hook names a pass as one for the sky's light only when it is the water's, outdoors, and its ray hits stand; each
    // time right after a pass that had it, so that nothing stays from one pass to the next
    WaterSkyLightTestOn(true);
    const auto lit = [&](uint32_t which, auto change) {  // 1 with the sky's light, 0 without, -1 when the water's pass before it had none
        reset();
        g_rayTraced = 1;
        pass(1, 0, 0.f, 0, 0, 0.f);
        if (WaterSkyLightTestScene() != scene) return -1;
        reset();
        g_rayTraced = 1;
        change();
        pass(which, 0, 0.f, 0, 0, 0.f);
        return WaterSkyLightTestScene() ? 1 : 0;
    };
    const auto none = [] {};
    expect(lit(1, none) == 1 && lit(1, [&] { g_rayTraced = 2; }) == 1 && lit(1, [&] { fogShown = false; }) == 1);  // 59: the water at 1 and 2; in a scene without fog too
    expect(lit(0, none) == 0 && lit(2, none) == 0);                               // 60: the land's pass, glass
    expect(lit(1, [&] { put(view, kSetting, 20000.f); }) == 0);                   // 61: indoors
    expect(lit(1, [&] { hardwareUsed = false; }) == 0 && lit(1, [&] { variable[1] = 0; }) == 0);  // 62: software Lumen, reflections without hardware ray tracing
    expect(lit(1, [&] { g_rayTraced = 0; }) == 0 && lit(1, [&] { g_on = false; }) == 0 && lit(1, [&] { put(buffer, kBufferRhi, uint64_t{1}); }) == 0);  // 63: the game's own water, no haze fix, haze refused
    WaterSkyLightTestOn(false);
    g = keepSites;
    g_original = keepOriginal;
    g_shouldFog = keepShould;
    g_hardware = keepHardware;
    g_maxDistance = keepDistance;
    g_on = keepOn;
    g_rayTraced = keepRayTraced;
    g_screenTraces = keepScreen;
    g_sampleColor = keepColor;
    g_rangeNow = 0.f;
    s_passes = 0; s_software = 0; s_rayTraced = 0; s_noFog = 0; s_refused = 0; s_range = 0; s_rangeNot = 0; s_rangeNoHaze = 0; s_indoors = 0;
    return bad;
}

// the installed stub, called as RenderLumenReflections does: rbp + 154h holds the pass, rsp + 72h the radiance cache flag
bool WaterReflectionRangeTestStub(const uint8_t* stub)
{
    static uint8_t view[8];
    alignas(16) static uint8_t frame[0x160];
    // push rbp; mov rbp,rdx; sub rsp,80h; mov byte [rsp+72h],r8b; call r9 (the stub); add rsp,80h; pop rbp; ret
    const uint8_t code[] = {0x55, 0x48, 0x89, 0xD5, 0x48, 0x81, 0xEC, 0x80, 0, 0, 0, 0x44, 0x88, 0x44, 0x24, 0x72, 0x41, 0xFF, 0xD1,
                            0x48, 0x81, 0xC4, 0x80, 0, 0, 0, 0x5D, 0xC3};
    auto* const page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!page) return false;
    memcpy(page, code, sizeof code);
    const DistanceFn keep = g_maxDistance;
    const int keepRayTraced = g_rayTraced.exchange(0);
    g_maxDistance = [](const uint8_t* v) { return v == view ? 1234.5f : -1.f; };
    const auto call = reinterpret_cast<float (*)(const void*, const void*, uint32_t, const void*)>(page);
    bool ok = true;
    for (uint32_t pass = 0; pass < 3; ++pass)
        for (uint32_t radiance = 0; radiance < 2; ++radiance) {
            memcpy(frame + 0x154, &pass, 4);
            g_lastPass = g_lastRadianceCache = 99;
            ok = call(view, frame, radiance, stub) == 1234.5f && g_lastPass == pass && g_lastRadianceCache == radiance && ok;
        }
    g_maxDistance = keep;
    g_rayTraced = keepRayTraced;
    VirtualFree(page, 0, MEM_RELEASE);
    return ok;
}

}  // namespace opf
