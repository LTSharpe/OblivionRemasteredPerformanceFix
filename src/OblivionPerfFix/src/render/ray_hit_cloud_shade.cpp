// RayHitCloudShade (2026-12-25, S-153 / S-157): what a ray hits stands in the clouds' shade, as in the picture.
//
// The fault is the engine's (UE 5.3.2, and by the source still in 5.7). In the picture the sun's light on a surface is multiplied by the
// shadow the clouds throw (DeferredLightPixelShaders.usf, the cloud shadow map). The light on a thing that a ray has hit has every other part
// of the sun, the moving light pattern too, but not this one. So under clouds the trees and hills mirrored in ray traced water are sunlit
// and the real ones beside them are not. Measured in the game: with the map switched off the real trees get the mirrored ones' light.
//
// The fix follows Epic's own pattern of UE 5.6 (RayTracingLighting.cpp:391-397): there the sun's colour in the light list for rays is
// multiplied by one number, for the air. Here it is the number for the clouds:
//     k = 1 - strength * (1 - T)      strength = the light's CloudShadowOnSurfaceStrength, T = the light that comes through the clouds
// which is what the picture does at every pixel. T is not one number but a map, so it is worked out at 30 points of the land the camera
// looks at, 60 m to 1 km ahead, with the picture's own formula (VolumetricCloudCommon.ush), and one value is taken of them.
//
// WHICH LIGHT: every directional entry of the list is put to the engine's own function (SetupLightCloudTransmittanceParameters) that
// decides the same for the picture: is it the sky's sun or moon, does it throw cloud shade, is there a map in this view, is the strength
// above 0. "No" (interior, Clear, the map off, a view without clouds): the entry is not touched. So all switches count as they do there.
//
// WHICH VALUE OF THE 30: the upper quarter's edge (8 points are as bright or brighter). One number for a whole view is wrong somewhere under
// broken clouds. Too bright is what the game does today; too dark would be a new fault. So the sun is only taken away as far as at least
// three quarters of the points are in shade. What stays wrong:
// - Under broken clouds, as long as about a quarter of the points has sun, the mirror stays as in the game: shaded land in it is too bright.
//   A mirrored tree in a small gap is too dark. There are no edges of cloud shade in the mirror.
// - The number depends on where the player looks: the points turn with the camera. Under broken clouds a turn of the head can take the sun from
//   all mirrored things within about a second, and give it back when he turns back, though nothing in the world has changed. How often: not known; the lab
//   build logs the number for eight directions of view (from one copy of the map).
// - A low sun with broken clouds: all points lie at the camera's height, but a hill 200 m higher has the cloud shade of ground 1.1 km (10 degrees
//   of sun) to 2.3 km (5 degrees) away, farther than the points reach. Under a closed or a clear sky this does not matter.
// - What a ray hits behind the camera (armour) gets the number of the land in front.
//
// GETTING THE MAP: right after the engine has made the map of a light, a 64 x 64 piece of it around the points is copied for the processor
// with the engine's own copy pass and read-back object, but only while the number is used: in the last few frames the light list was written and the
// engine gave this map for the light (so not in Clear, and not without hardware ray tracing). Nobody waits for it: it is asked once a frame
// whether it is there, normally 2 to 4 frames later. The value then moves to the new one with a time constant of 0.4 s. After a gap (a load, a menu, an interior) or a jump of
// the camera the old value stays until the first new one, which is taken at once. The strength is the frame's own, never late.
// Nothing new for 2 s although there is a map: back to the game's light, slowly.
// Another light in the same place (a flash of lightning takes the sun's), seen by the direction of its map: it starts from the game's light, not
// from the sun's number, and the sun gets its own number back afterwards.
//
// ONLY THE MAIN VIEW: not a scene capture, and the view state seen first; every other view keeps the game's light.
// WHO READS THE LIST: every hit that is lit directly: Lumen's reflections at LightingMode 2 and 3 (water, armour, wet stone). At 0 and 1 and in
// Lumen's stored light the list's colour is not used (the stored light has the cloud map already), so the key changes nothing there.
//
// Everything is found by byte pattern; what the places mean is checked again while the game runs (the matrix the map was read with must be
// the one the engine gives for the light, the list must have as many entries as lights). Any mismatch: the key switches itself off until the
// next start, with one log line. 0 (live) = the light list is exactly the game's.
#include "common.h"
#include "ray_light_list.h"
#include "site_patch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <malloc.h>

namespace opf {
namespace {

constexpr char kTag[] = "rayhitcloud";

// ---- the light list for rays (UE: CreateRayTracingLightData -> SetupRaytracingLightDataPacked) ----
// The call, the writer and an entry's size: render/ray_light_list.cpp.
// mov rax,[rdx+Scene.Lights]; movsxd rcx,[r14] (a light's index); shl rcx,6; movaps xmm1,[rcx+rax+30h] (its FLightSceneInfo); .. [info+28h] = its proxy
constexpr char kWriterLight[] = "48 8B 82 ?? ?? 00 00 49 63 0E 48 C1 E1 06 0F 28 4C 01 30 66 48 0F 7E CF 0F 29 4D 00 48 8B 47 28";
// the light's place + View.PreViewTranslation
constexpr char kWriterPlace[] = "F2 0F 10 44 24 40 F2 0F 58 81 ?? ?? 00 00 F2 0F 10 4C 24 48 F2 0F 58 89 ?? ?? 00 00";
// the colour x the light's brightness -> entry +30h, +34h, +38h
constexpr char kWriterColour[] = "F3 44 0F 59 C0 45 33 C9 F3 0F 59 F0 F3 0F 59 F8 0F 28 C6 0F 14 C7 F2 0F 11 43 30 F3 44 0F 11 43 38";
constexpr size_t kEntrySize = kRayLightEntry, kEntryColour = 0x30, kLightStride = 0x40, kLightInfo = 0x30;

// ---- the engine's answer for one light (UE: SetupLightCloudTransmittanceParameters) ----
constexpr char kShade[] =
    "48 8B C4 48 89 48 08 53 57 41 55 48 83 EC 50 49 8B F9 4D 8B E8 48 85 D2 0F 84 ?? ?? ?? ?? 4D 85 C9 0F 84 ?? ?? ?? ?? 48 89 68 18 33 DB 48 89 70 E0 48 8B B2 ?? ?? 00 00";
constexpr size_t kShadeSpan = 0x240;
constexpr char kShadeMaps[] = "4D 8B A5 ?? ?? 00 00 0F 57 F6 48 8B E8 48 85 C0 74 ?? 49 83 BD ?? ?? 00 00 00 74 ?? 48 3B 77 28";  // the two maps of a view
// light 0: map -> out +48h, sampler -> +50h, cloud info +80h (far depth) -> +40h, +140h (matrix) -> +0, the light's strength -> +58h; true
constexpr char kShadeOut[] =
    "49 8B 85 ?? ?? 00 00 48 8B CE 48 89 47 48 48 8B 05 ?? ?? ?? ?? 48 89 47 50 8B 85 80 00 00 00 89 47 40 0F 28 85 40 01 00 00 0F 11 07 "
    "0F 28 8D 50 01 00 00 0F 11 4F 10 0F 28 85 60 01 00 00 0F 11 47 20 0F 28 8D 70 01 00 00 0F 11 4F 30 48 8B 06 FF 90 98 01 00 00 F3 0F 11 47 58 B0 01";
constexpr char kShadeOut1[] = "49 8B 85 ?? ?? 00 00 48 8B CB 48 89 47 48 48 8B 05 ?? ?? ?? ?? 48 89 47 50 8B 85 90 00 00 00 89 47 40 0F 28 85 80 01 00 00";
constexpr size_t kInfoFar = 0x80, kInfoFarStep = 0x10, kInfoMatrix = 0x140, kInfoMatrixStep = 0x40;  // of the cloud info

// ---- the maps are made (UE: InitVolumetricCloudsForViews, a lambda called for the sky's light 0 and light 1) ----
constexpr char kStepCalls[] = "48 89 B5 ?? ?? 00 00 E8 ?? ?? ?? ?? 48 8B 55 ?? 48 8D 8D ?? ?? 00 00 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 48 8D 8D";
constexpr size_t kStepCall0 = 7, kStepCall1 = 29, kStepSpan = 0x1000;
// no map for this light: mov rax,[rsi+10h] (the view); lea r15,[rsi+10h]; mov [rax+r12*8+map],0; mov rax,[r15]; mov rdx,[rax+ViewState]
constexpr char kStepNone[] = "48 8B 46 10 4C 8D 7E 10 45 33 F6 4E 89 B4 E0 ?? ?? 00 00 49 8B 07 48 8B 90 ?? ?? 00 00 48 85 D2 74";
constexpr char kStepSelf[] = "4C 8B 29 49 89 73 D0 48 8B F1 4D 63 E0";       // mov r13,[rcx] (the cloud info); mov rsi,rcx; movsxd r12,r8d
constexpr char kStepGraph[] = "48 8B 4E 18 FF C8 89 45 CC 48 C1 EB 20";      // mov rcx,[rsi+18h]: the graph the map's texture is made in
constexpr char kStepFormat[] = "C7 45 E0 01 01 00 1A 66 C7 45 E4 00 FF E8";  // 1 mip, 1 sample, 2D, R11G11B10 float; call CreateTexture
constexpr char kStepName[] = "4C 8D 05 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? 48 8D 55 B0";
constexpr wchar_t kStepNameText[] = L"Cloud.ShadowTexture";
constexpr size_t kCapInfo = 0, kCapView = 2, kCapGraph = 3;                  // of the lambda's captures
// a graph texture's description at +38h: its constructor copies it there, and reads format +33h, dimension +32h, layers +2Eh of it
constexpr char kTexture[] = "48 8D 05 ?? ?? ?? ?? 48 8B D7 48 8D 4B 38 48 89 03 E8 ?? ?? ?? ?? 40 88 73 70";
constexpr char kTextureDesc[] = "0F B6 47 33 3C 0B 74 06 B1 01 3C 2C 75 02 B1 02 0F B6 47 32 44 0F B7 47 2E";
constexpr size_t kDesc = 0x38, kDescExtent = kDesc + 0x24, kDescSamples = kDesc + 0x31, kDescDimension = kDesc + 0x32, kDescFormat = kDesc + 0x33;
constexpr uint8_t kFormat = 0x1A;                                            // PF_FloatR11G11B10

// ---- the copy for the processor (UE: AddEnqueueCopyPass for a texture, FRHIGPUTextureReadback) ----
constexpr char kCopy[] =
    "48 8B C4 53 55 57 41 57 48 81 EC A8 00 00 00 48 8B 39 4C 8B F9 4C 89 60 18 B9 10 00 00 00 4C 89 68 20 4D 8B E1 4C 89 70 D8 4C 8B EA 4D 8B F0 E8";
constexpr size_t kCopySpan = 0x180;
constexpr char kCopyName[] = "48 8D 15 ?? ?? ?? ?? 4C 89 74 24 70";          // lea rdx,L"EnqueueCopy(%s)"
constexpr wchar_t kCopyNameText[] = L"EnqueueCopy(%s)";
constexpr char kCopyRect[] = "4D 8B 46 08 41 0F 10 04 24 4C 89 B4 24 88 00 00 00 0F 11 84 24 90 00 00 00";  // the texture's name; the rectangle's 16 bytes
constexpr char kCopyFlags[] = "B9 18 00 00 00";                              // a copy that is never left out
// new FRHIGPUTextureReadback(L"HZBGPUReadback"); in its constructor lea rax,[vtable]
constexpr char kMaker[] = "41 B8 01 00 00 00 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 E8 ?? ?? ?? ?? 48 8B CF 48 8B 10 E8";
constexpr size_t kMakerName = 6, kMakerCall = 29;
constexpr wchar_t kMakerNameText[] = L"HZBGPUReadback";
// the object's Lock (slot 3): its first graphics card's staging texture at +18h, its fence at +8; Unlock (slot 4)
constexpr char kLock[] = "4C 8B DC 48 83 EC 48 0F BC 41 10 41 B9 20 00 00 00 48 8B D1 44 0F 45 C8 33 C0 4A 39 44 C9 18 4E 8D 04 C9 74 ?? 49 89 43 20";
constexpr char kUnlock[] = "44 8B 41 14 48 8B D1 48 8B 0D ?? ?? ?? ?? 45 8B C8 4E 8B 44 C2 18 48 8D 15 ?? ?? ?? ?? 48 8B 01 48 FF A0 A0 04 00 00";
// how the engine itself asks "is it there": fence vtable +18h (Poll) and the writes still to come at +10h
constexpr char kReady[] = "4D 85 C9 74 ?? 49 8B 01 49 8B C9 FF 50 18 84 C0 74 ?? 33 C0 F0 0F B1 5F 10 74";
constexpr size_t kReadbackSize = 0x58, kReadbackFence = 0x08, kFencePending = 0x10, kSlotPoll = 3, kSlotLock = 3, kSlotUnlock = 4;

// FViewMatrices (UE 5.3): 15 matrices of doubles, then PreViewTranslation, then ViewOrigin. The first is the projection, the fifth view -> world.
constexpr uint32_t kMatrix = 0x80, kProjectionBack = 15 * kMatrix, kViewToWorldBack = 11 * kMatrix, kOriginAfter = 0x18;

constexpr int kAcross = 5, kAhead = 6, kPoints = kAcross * kAhead, kSide = 64, kSlots = 3, kLights = 2;
constexpr double kDistance[kAhead] = {6000, 12000, 22000, 38000, 62000, 100000};  // cm ahead of the camera: 60 m to 1 km
constexpr double kEaseMs = 400, kGapMs = 500, kLostMs = 2000, kJump = 20000;      // kJump in cm per frame
constexpr uint64_t kWantedFrames = 8;                                             // the map is copied while the list has used it in the last frames
constexpr double kSameLight = 0.99939;                                            // cosine of 2 degrees
constexpr int kRound = 8;                                                         // lab: directions of view in the log
constexpr uint64_t kGiveUpFrames = 240;                                           // a copy that has not come by then never will

struct Rect { int32_t x1, y1, x2, y2; };
using Indices = RayLightIndices;
using Entries = RayLightEntries;
struct alignas(16) ShadeOut { float matrix[16]; float farKm; uint32_t pad; const void* map; const void* sampler; float strength; uint32_t pad2; };
static_assert(sizeof(ShadeOut) == 0x60);

using ShadeFn = bool (*)(void* graph, const uint8_t* scene, const uint8_t* view, const void* light, ShadeOut* out);
using StepFn = uint64_t (*)(void* const* captures, void* light, uint32_t index);
using CopyFn = void (*)(void* graph, void* readback, void* texture, const Rect* rect);
using CtorFn = void* (*)(void* self, uint64_t name);

struct Sites {
    uint8_t *listCall = nullptr, *stepCall[kLights] = {}, *writer = nullptr, *step = nullptr, *shade = nullptr, *copy = nullptr, *ctor = nullptr;
    void* vtable = nullptr;
    uint32_t lights = 0, place = 0, maps = 0, state = 0, capture = 0;  // Scene.Lights; of a view: PreViewTranslation, the two maps, ViewState, bIsSceneCapture
};

struct Camera { double at[3], right[3], up[3], ahead[3], tanX; };      // at: moved by PreViewTranslation, the space the map's matrix starts from
struct Point { float x, y, depthKm; };                                 // in the copied piece, in texels from the first one's centre; the way of the light
struct Slot {
    void* readback;
    bool busy, dead;
    uint64_t frame;
    double ms;
    uint32_t place;
    Point points[kPoints];
};
struct Values { float darkest, middle, used, brightest; };

// One of the sky's two lights. Render thread only.
struct Lane {
    Slot slots[kSlots];
    bool has, take;                                                    // there is a value; the next one is taken at once
    float t, target;
    uint64_t frame;
    uint32_t place;                                                    // counts jumps and gaps: a copy asked for before one is not used
    double seenMs, freshMs, resumeMs, at[3];
    const void *view, *map;                                            // of this frame, until the light list has been written
    float matrix[16], farKm;
    uint64_t wanted;                                                   // the last frame in which the list used this map, 0 = never
    bool asking;
    float way[3];                                                      // the direction of the light's map
    struct { bool has; float t, target, way[3]; } before;              // the light that was in this place before
};
// Everything the hook at the map's making needs to know of the frame.
struct Seen { const uint8_t* view; const void* state; void *graph, *map; float matrix[16], farKm; double origin[3]; Camera camera; bool isCamera; int w, h; };

ShadeFn g_shade = nullptr;
StepFn g_step = nullptr;
CopyFn g_copy = nullptr;
CtorFn g_ctor = nullptr;
const void* g_vtable = nullptr;
void* (*g_make)() = nullptr;                                           // a new read-back object (a fake one in the self-test)
uint32_t g_lights = 0, g_place = 0, g_maps = 0, g_state = 0, g_capture = 0;
bool g_installed = false;

Lane g_lane[kLights];                                                  // render thread, as the next two
const void* g_main = nullptr;                                          // the main view's state
double g_mainMs = 0;
int g_badCamera = 0;

std::atomic<bool> g_on{false};
std::atomic<const char*> g_refused{nullptr};
struct Shown {                                                         // for the log
    std::atomic<uint64_t> scaled{0}, reads{0}, thrown{0}, lost{0}, lateFrames{0}, lateMs10{0};
    std::atomic<uint32_t> lateMost{0};
    std::atomic<float> k{1}, strength{0}, t{1}, darkest{1}, middle{1}, used{1}, brightest{1};
} g_shown[kLights];
std::atomic<uint64_t> g_frames{0}, g_ticks{0}, g_ticksMost{0}, g_copies{0};
bool g_seenOn = false;                                                 // monitor thread, as the rest
const char* g_seenRefused = nullptr;
struct Reported { uint64_t scaled, reads, thrown, lost, lateFrames, lateMs10; } g_reported[kLights];
uint64_t g_reportedFrames = 0, g_reportedTicks = 0, g_reportedCopies = 0;

double g_testMs = -1;                                                  // the self-test's clock
uint64_t Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return static_cast<uint64_t>(t.QuadPart); }
double TicksPerMs() { static const double f = [] { LARGE_INTEGER t; QueryPerformanceFrequency(&t); return static_cast<double>(t.QuadPart) / 1000.0; }(); return f; }
double NowMs() { return g_testMs >= 0 ? g_testMs : static_cast<double>(Ticks()) / TicksPerMs(); }

template <class T>
T At(const void* p, size_t off) { T v; memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v); return v; }
template <class F>
F Virtual(const void* object, size_t slot) { return At<F>(At<const void*>(object, 0), slot * 8); }

void Refuse(const char* why) { const char* none = nullptr; g_refused.compare_exchange_strong(none, why); }
bool Acting() { return g_on.load(std::memory_order_relaxed) && !g_refused.load(std::memory_order_relaxed); }

// ---- the numbers ----

// One texel of the map: front depth (km), mean extinction (1/m), largest optical depth. False if one of them is not a number.
bool Decode(uint32_t v, float out[3])
{
    const auto part = [](uint32_t bits, int mantissa, float* f) {
        const uint32_t e = bits >> mantissa, m = bits & ((1u << mantissa) - 1);
        if (e == 31) return false;                                     // infinite or not a number
        const float frac = static_cast<float>(m) / static_cast<float>(1u << mantissa);
        *f = e ? std::ldexp(1.f + frac, static_cast<int>(e) - 15) : std::ldexp(frac, -14);
        return true;
    };
    return part(v & 0x7FF, 6, out) && part((v >> 11) & 0x7FF, 6, out + 1) && part(v >> 22, 5, out + 2);
}

// The light that comes through the clouds to a point (VolumetricCloudCommon.ush, the picture's formula).
float Through(const float texel[3], float depthKm)
{
    const float optical = std::min(texel[2], texel[1] * std::max(0.f, depthKm - texel[0]) * 1000.f);
    return std::clamp(std::exp(-optical), 0.f, 1.f);
}

// The value at a point of the copied piece, mixed from its four texels as the picture's sampler does. False = outside the piece or no number.
bool Sample(const uint32_t* piece, const Point& p, float* t)
{
    if (!(p.x >= 0 && p.y >= 0 && p.x <= kSide - 1 && p.y <= kSide - 1)) return false;
    const int x = static_cast<int>(p.x), y = static_cast<int>(p.y), right = std::min(x + 1, kSide - 1), below = std::min(y + 1, kSide - 1);
    const float fx = p.x - static_cast<float>(x), fy = p.y - static_cast<float>(y);
    float c[4][3], mix[3];
    if (!Decode(piece[y * kSide + x], c[0]) || !Decode(piece[y * kSide + right], c[1]) || !Decode(piece[below * kSide + x], c[2]) || !Decode(piece[below * kSide + right], c[3])) return false;
    for (int i = 0; i < 3; ++i) mix[i] = (c[0][i] * (1 - fx) + c[1][i] * fx) * (1 - fy) + (c[2][i] * (1 - fx) + c[3][i] * fx) * fy;
    *t = Through(mix, p.depthKm);
    return std::isfinite(*t);
}

// One value of up to 30: as bright as the brightest quarter's darkest point. False if fewer than half of the points could be read.
bool Reduce(float* t, int n, Values* out)
{
    if (n < kPoints / 2) return false;
    std::sort(t, t + n);
    *out = {t[0], t[n / 2], t[n - 1 - n / 4], t[n - 1]};
    return true;
}

// ---- the camera and the points ----

// The view's camera, or false if the numbers are not those of a camera (another layout, or a flat view).
bool ReadCamera(const uint8_t* view, Camera* c, double origin[3])
{
    double projection[16], m[16], move[3];
    memcpy(projection, view + g_place - kProjectionBack, sizeof projection);
    memcpy(m, view + g_place - kViewToWorldBack, sizeof m);
    memcpy(move, view + g_place, sizeof move);
    memcpy(origin, view + g_place + kOriginAfter, 24);
    for (const double v : projection) if (!std::isfinite(v)) return false;
    for (const double v : m) if (!std::isfinite(v)) return false;
    if (!(projection[0] > 0.05 && projection[0] < 50) || std::fabs(projection[11] - 1) > 1e-6 || projection[3] != 0) return false;
    for (int a = 0; a < 3; ++a)
        for (int b = a; b < 3; ++b) {
            const double dot = m[a * 4] * m[b * 4] + m[a * 4 + 1] * m[b * 4 + 1] + m[a * 4 + 2] * m[b * 4 + 2];
            if (std::fabs(dot - (a == b)) > 1e-3) return false;
        }
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(origin[i]) || !std::isfinite(move[i]) || std::fabs(m[12 + i] - origin[i]) > 1 + 1e-6 * std::fabs(origin[i])) return false;
        c->at[i] = origin[i] + move[i];
        c->right[i] = m[i];
        c->up[i] = m[4 + i];
        c->ahead[i] = m[8 + i];
    }
    c->tanX = 1 / projection[0];
    return true;
}

// The points for one direction of view (level, a unit vector): five directions across the picture, six distances, all at the camera's height.
// Places in the whole map, in texels. False = no usable place.
bool Fan(const Camera& c, double hx, double hy, const float m[16], float farKm, int w, int h, Point out[kPoints])
{
    int n = 0;
    for (int a = 0; a < kAcross; ++a) {
        const double side = (a - kAcross / 2) * 0.4 * c.tanX;            // to 80 % of the picture's half width
        double dx = hx - hy * side, dy = hy + hx * side;
        const double l = std::sqrt(dx * dx + dy * dy);
        dx /= l;
        dy /= l;
        for (int b = 0; b < kAhead; ++b, ++n) {
            const double p[3] = {c.at[0] + dx * kDistance[b], c.at[1] + dy * kDistance[b], c.at[2]};
            double clip[4];
            for (int i = 0; i < 4; ++i) clip[i] = p[0] * m[i] + p[1] * m[4 + i] + p[2] * m[8 + i] + m[12 + i];
            if (!(clip[3] > 1e-6)) return false;
            const double u = 0.5 + 0.5 * clip[0] / clip[3], v = 0.5 - 0.5 * clip[1] / clip[3];
            if (!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(clip[2])) return false;
            out[n].x = static_cast<float>(std::clamp(u * w - 0.5, 0.0, w - 1.0));  // the sampler repeats the last texel outside the map
            out[n].y = static_cast<float>(std::clamp(v * h - 0.5, 0.0, h - 1.0));
            out[n].depthKm = static_cast<float>(std::clamp(1 - clip[2] / clip[3], 0.0, 1.0) * farKm);
        }
    }
    return true;
}

// The way the camera looks, level, also when it looks at its feet or at the sky.
bool Heading(const Camera& c, double* hx, double* hy)
{
    *hx = c.ahead[0] - c.ahead[2] * c.up[0];
    *hy = c.ahead[1] - c.ahead[2] * c.up[1];
    const double length = std::sqrt(*hx * *hx + *hy * *hy);
    if (!(length > 0.05)) return false;
    *hx /= length;
    *hy /= length;
    return true;
}

// The 30 points of the view and the 64 x 64 texels around them; the points then count from the first of these. False = no usable place.
bool Place(const Camera& c, const float m[16], float farKm, int w, int h, Rect* rect, Point out[kPoints])
{
    double hx, hy, sumX = 0, sumY = 0;
    if (!Heading(c, &hx, &hy) || !(farKm > 0) || w < kSide || h < kSide || !Fan(c, hx, hy, m, farKm, w, h, out)) return false;
    for (int i = 0; i < kPoints; ++i) {
        sumX += out[i].x;
        sumY += out[i].y;
    }
    rect->x1 = std::clamp(static_cast<int>(sumX / kPoints + 0.5) - kSide / 2, 0, w - kSide);
    rect->y1 = std::clamp(static_cast<int>(sumY / kPoints + 0.5) - kSide / 2, 0, h - kSide);
    rect->x2 = rect->x1 + kSide;
    rect->y2 = rect->y1 + kSide;
    for (int i = 0; i < kPoints; ++i) {
        out[i].x -= static_cast<float>(rect->x1);
        out[i].y -= static_cast<float>(rect->y1);
    }
    return true;
}


// ---- the read-back ----

void* MakeReadback()
{
    void* const p = _aligned_malloc(kReadbackSize, 16);
    if (!p) return nullptr;
    memset(p, 0, kReadbackSize);
    g_ctor(p, 0);                                                      // no name
    if (At<const void*>(p, 0) != g_vtable || !At<const void*>(p, kReadbackFence)) return nullptr;  // left alone: not what we know
    return p;
}

// Has the copy arrived? Asked as the engine asks; never waits. Only in a later frame than the copy's: until then the fence is the last copy's.
bool Arrived(const Slot& s)
{
    const auto* const fence = At<const uint8_t*>(s.readback, kReadbackFence);
    return *reinterpret_cast<const volatile int32_t*>(fence + kFencePending) == 0 && Virtual<bool (*)(const void*)>(fence, kSlotPoll)(fence);
}

// The copy that is on its way, if it is there: one value for the light.
void Collect(int index, Lane& lane, double now)
{
    Shown& shown = g_shown[index];
    for (Slot& s : lane.slots) {
        if (!s.busy) continue;
        const uint64_t late = lane.frame - s.frame;
        if (!Arrived(s)) {
            if (late > kGiveUpFrames) { s.busy = false; s.dead = true; }  // the card may still write it: never used again, never given back
            continue;
        }
        s.busy = false;
        const auto* const piece = Virtual<const uint32_t* (*)(void*, uint32_t)>(s.readback, kSlotLock)(s.readback, 0);
        if (!piece) { shown.thrown.fetch_add(1, std::memory_order_relaxed); continue; }
        float t[kPoints];
        int n = 0;
        for (const Point& p : s.points) n += Sample(piece, p, &t[n]);  // a row is 64 x 4 = 256 bytes, what D3D12 rounds rows up to
        Virtual<void (*)(void*)>(s.readback, kSlotUnlock)(s.readback);
        Values v;
        if (s.place != lane.place || !Reduce(t, n, &v)) { shown.thrown.fetch_add(1, std::memory_order_relaxed); continue; }
        lane.target = v.used;
        lane.freshMs = now;
        if (!lane.has || lane.take) lane.t = v.used;
        lane.has = true;
        lane.take = false;
        shown.reads.fetch_add(1, std::memory_order_relaxed);
        shown.lateFrames.fetch_add(late, std::memory_order_relaxed);
        shown.lateMs10.fetch_add(static_cast<uint64_t>((now - s.ms) * 10), std::memory_order_relaxed);
        if (late > shown.lateMost.load(std::memory_order_relaxed)) shown.lateMost.store(static_cast<uint32_t>(late), std::memory_order_relaxed);
        shown.darkest.store(v.darkest, std::memory_order_relaxed);
        shown.middle.store(v.middle, std::memory_order_relaxed);
        shown.used.store(v.used, std::memory_order_relaxed);
        shown.brightest.store(v.brightest, std::memory_order_relaxed);
    }
}

// ---- hook 1: the map of light 0 or 1 has been made ----

// What the frame has. False = nothing to do (no main view, no map); with a reason: the places are not what they should be.
bool See(void* const* captures, uint32_t index, double now, Seen* s, const char** why)
{
    __try {
        const auto* const info = static_cast<const uint8_t*>(captures[kCapInfo]);
        s->view = static_cast<const uint8_t*>(captures[kCapView]);
        s->graph = captures[kCapGraph];
        if (!info || !s->view || !s->graph) { *why = "the cloud map's view or graph is not there"; return false; }
        const uint8_t capture = s->view[g_capture];
        if (capture > 1) { *why = "the mark of a scene capture's view is not a yes or no"; return false; }
        s->state = At<const void*>(s->view, g_state);
        if (capture || !s->state) return false;
        if (s->state != g_main) {
            if (g_main && now - g_mainMs < kGapMs) return false;        // a second view beside the main one
            g_main = s->state;
        }
        g_mainMs = now;
        s->map = At<void*>(s->view, g_maps + 8 * index);
        if (!s->map) return true;
        const int samples = At<uint8_t>(s->map, kDescSamples), dimension = At<uint8_t>(s->map, kDescDimension), format = At<uint8_t>(s->map, kDescFormat);
        s->w = At<int32_t>(s->map, kDescExtent);
        s->h = At<int32_t>(s->map, kDescExtent + 4);
        if (format != kFormat || dimension != 0 || samples != 1 || s->w < 1 || s->h < 1 || s->w > 16384 || s->h > 16384) { *why = "the cloud map has another form"; return false; }
        memcpy(s->matrix, info + kInfoMatrix + kInfoMatrixStep * index, sizeof s->matrix);
        s->farKm = At<float>(info, kInfoFar + kInfoFarStep * index);
        s->isCamera = ReadCamera(s->view, &s->camera, s->origin);
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        *why = "the cloud map's view could not be read";
        return false;
    }
}

// Is another light in this place than in the last frame (or has it leapt)? Seen by the direction its map looks in. Then the old light's value is
// put aside, and the new one starts with its own if it was here before, else with none (the game's light until its first value).
bool Turned(Lane& lane, const float m[16])
{
    double way[3] = {m[2], m[6], m[10]};                               // how the map's depth grows in the world
    const double length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    for (double& v : way) v = length > 0 ? v / length : 0;
    const auto same = [&](const float* o) { return way[0] * o[0] + way[1] * o[1] + way[2] * o[2] > kSameLight; };
    const bool turned = !same(lane.way);
    if (turned) {
        const auto old = lane.before;
        lane.before = {lane.has, lane.t, lane.target, {lane.way[0], lane.way[1], lane.way[2]}};
        lane.has = old.has && same(old.way);
        lane.t = lane.has ? old.t : 1;
        lane.target = lane.has ? old.target : 1;
    }
    for (int i = 0; i < 3; ++i) lane.way[i] = static_cast<float>(way[i]);
    return turned;
}

void Follow(uint32_t index, const Seen& s, double now)
{
    Lane& lane = g_lane[index];
    ++lane.frame;
    lane.view = nullptr;
    if (!s.map) return;                                                // no map for this light: the engine says so to the list too
    if (!s.isCamera) {
        if (++g_badCamera > 600) Refuse("the view's matrices are not a camera's");
    } else g_badCamera = 0;
    double dt = now - lane.seenMs;
    const bool gap = !lane.seenMs || dt > kGapMs;
    bool jump = false;
    if (s.isCamera) {
        const double d[3] = {s.origin[0] - lane.at[0], s.origin[1] - lane.at[1], s.origin[2] - lane.at[2]};
        jump = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kJump * kJump;
        memcpy(lane.at, s.origin, sizeof lane.at);
    }
    const bool wanted = lane.wanted && lane.frame - lane.wanted <= kWantedFrames, again = wanted && !lane.asking;
    lane.asking = wanted;
    const bool turned = Turned(lane, s.matrix);
    if (gap || jump || again || turned) { ++lane.place; lane.take = true; lane.resumeMs = now; }  // the old value stays until the first new one, which is taken at once
    lane.seenMs = now;
    Collect(static_cast<int>(index), lane, now);
    if (wanted && lane.has && lane.target != 1 && now - std::max(lane.freshMs, lane.resumeMs) > kLostMs) {
        lane.target = 1;                                               // a map, but nothing comes back: slowly to the game's light
        lane.take = false;
        g_shown[index].lost.fetch_add(1, std::memory_order_relaxed);
    }
    dt = std::clamp(dt, 0.0, 100.0);
    lane.t += (lane.target - lane.t) * static_cast<float>(1 - std::exp(-dt / kEaseMs));
    lane.view = s.view;
    lane.map = s.map;
    memcpy(lane.matrix, s.matrix, sizeof lane.matrix);
    lane.farKm = s.farKm;
    if (!wanted) return;                                               // nobody uses the number (Clear, no ray tracing): no copy

    Slot* idle = nullptr;
    int dead = 0;
    for (Slot& slot : lane.slots) {
        if (slot.busy) return;                                         // one copy at a time
        if (slot.dead) ++dead;
        else if (!idle) idle = &slot;
    }
    if (!idle) { Refuse("three copies of the cloud map never came back"); return; }
    Rect rect{};
    if (!s.isCamera || !Place(s.camera, s.matrix, s.farKm, s.w, s.h, &rect, idle->points)) return;
    if (!idle->readback) idle->readback = g_make();
    if (!idle->readback) { Refuse("the engine's read-back object is not as known"); return; }
    idle->busy = true;
    idle->frame = lane.frame;
    idle->ms = now;
    idle->place = lane.place;
    g_copy(s.graph, idle->readback, s.map, &rect);
    g_copies.fetch_add(1, std::memory_order_relaxed);
}

// Render thread: the time of both hooks of a frame, for the log. frame: the light list of the main view is done.
void Spent(uint64_t ticks, bool frame)
{
    static uint64_t sum = 0;
    sum += ticks;
    if (!frame) return;
    g_frames.fetch_add(1, std::memory_order_relaxed);
    g_ticks.fetch_add(sum, std::memory_order_relaxed);
    if (sum > g_ticksMost.load(std::memory_order_relaxed)) g_ticksMost.store(sum, std::memory_order_relaxed);
    sum = 0;
}

uint64_t StepHook(void* const* captures, void* light, uint32_t index)
{
    const uint64_t r = g_step(captures, light, index);
    if (index >= kLights) return r;
    if (!Acting()) {
        g_lane[index].view = nullptr;                                  // a note of an earlier frame must not count when the key is 1 again before this frame's light list
        return r;
    }
    const uint64_t start = Ticks();
    const double now = NowMs();
    const char* why = nullptr;
    Seen s{};
    if (See(captures, index, now, &s, &why)) Follow(index, s, now);
    else if (why) Refuse(why);
    Spent(Ticks() - start, false);
    return r;
}

// ---- hook 2: the light list for rays has been written ----

struct Entry { uint8_t* colour; const void* light; };

// The next directional entry from `*at` on, with its light. False = none left; with a reason: the list is not what it should be.
bool NextSun(const uint8_t* scene, const Indices* lights, const uint32_t* out, const Entries* entries, uint32_t* at, Entry* e, const char** why)
{
    __try {
        const uint32_t n = *out;
        if (lights->num < 0 || n != static_cast<uint32_t>(lights->num) || static_cast<int64_t>(entries->num) < static_cast<int64_t>(n)) { *why = "the light list has another length than its lights"; return false; }
        const auto* const all = At<const uint8_t*>(scene, g_lights);
        const int32_t num = At<int32_t>(scene, g_lights + 8);
        for (; *at < n; ++*at) {
            uint8_t* const entry = entries->data + *at * kEntrySize;
            const uint32_t type = At<uint32_t>(entry, 0);
            if (type > 3) { *why = "an entry of the light list has no known type"; return false; }
            if (type) continue;                                        // 0 = directional
            const int32_t index = lights->data[*at];
            if (!all || index < 0 || index >= num) { *why = "an entry of the light list has no light"; return false; }
            *e = {entry + kEntryColour, At<const void*>(all + static_cast<size_t>(index) * kLightStride, kLightInfo)};
            if (!e->light) { *why = "an entry of the light list has no light"; return false; }
            ++*at;
            return true;
        }
        return false;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        *why = "the light list could not be read";
        return false;
    }
}

// Is this the main view, and which maps does it have?
bool MainMaps(const uint8_t* view, const void* maps[kLights], const char** why)
{
    __try {
        if (view[g_capture] || !g_main || At<const void*>(view, g_state) != g_main) return false;
        memcpy(maps, view + g_maps, sizeof(void*) * kLights);
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        *why = "the light list's view could not be read";
        return false;
    }
}

// The number for one light, 1 = not touched.
float Number(const uint8_t* view, const void* const maps[kLights], const ShadeOut& out, const char** why)
{
    if (!(out.strength > 0) || !std::isfinite(out.strength)) return 1;
    int index = 0;
    while (index < kLights && maps[index] != out.map) ++index;
    if (index == kLights) { *why = "the engine names a cloud map the view does not have"; return 1; }
    Lane& lane = g_lane[index];
    float t = 1;
    if (lane.view == view && lane.map == out.map) {                    // else the key was switched on after this frame's map: the next frame
        if (memcmp(lane.matrix, out.matrix, sizeof lane.matrix) || lane.farKm != out.farKm) { *why = "the cloud map's matrix is not the one it was read with"; return 1; }
        lane.wanted = lane.frame;
        if (lane.has) t = lane.t;
    }
    float k = std::clamp(1 - out.strength * (1 - t), 0.f, 1.f);
    Shown& shown = g_shown[index];
    shown.scaled.fetch_add(1, std::memory_order_relaxed);
    shown.k.store(k, std::memory_order_relaxed);
    shown.strength.store(out.strength, std::memory_order_relaxed);
    shown.t.store(t, std::memory_order_relaxed);
    return k;
}

void Scale(uint8_t* colour, float k)
{
    float c[3];
    memcpy(c, colour, sizeof c);
    for (float& v : c) v *= k;
    memcpy(colour, c, sizeof c);
}

// Right after the engine has written the light list for rays (render/ray_light_list.cpp).
void ListWritten(const RayLightList& list)
{
    if (!Acting()) return;
    const uint64_t start = Ticks();
    const char* why = nullptr;
    const void* maps[kLights] = {};
    const bool mine = MainMaps(list.view, maps, &why);
    if (mine) {
        Entry e;
        for (uint32_t at = 0; !why && NextSun(list.scene, list.lights, list.count, list.entries, &at, &e, &why);) {
            ShadeOut answer{};
            if (!g_shade(list.graph, list.scene, list.view, e.light, &answer)) continue;  // no cloud shade for this light in the picture: none here
            const float k = Number(list.view, maps, answer, &why);
            if (k < 1 && !why) Scale(e.colour, k);
        }
        for (Lane& lane : g_lane) lane.view = nullptr;                 // graph textures' addresses come again in the next frame
    }
    if (why) Refuse(why);
    Spent(Ticks() - start, mine);
}

// ---- finding ----

bool Text(const GameModule& game, const uint8_t* lea, const wchar_t* text)
{
    const size_t bytes = (wcslen(text) + 1) * 2;
    const uint8_t* const at = lea ? RipTarget(lea, 3, 7) : nullptr;
    return at && game.rdata.Contains(at) && game.rdata.Contains(at + bytes) && !memcmp(at, text, bytes);
}

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    const auto in = [&](uint8_t* from, size_t span, const char* pattern) { return game.text.Contains(from) && game.text.Contains(from + span) ? OneMatch({from, from + span}, pattern) : nullptr; };
    const auto disp = [](const uint8_t* p, size_t at) { return At<uint32_t>(p, at); };

    RayLightListSites list;
    if (const char* const why = RayLightListFind(game, &list)) return why;
    s.listCall = list.call;
    s.writer = list.writer;
    uint8_t* const light = in(s.writer, kRayLightWriterSpan, kWriterLight);
    uint8_t* const place = in(s.writer, kRayLightWriterSpan, kWriterPlace);
    if (!light || !place || !in(s.writer, kRayLightWriterSpan, kWriterColour)) return "the writer of the light list not as known";
    s.lights = disp(light, 3);
    s.place = disp(place, 10);
    if (disp(place, 24) != s.place + 8 || s.place < kProjectionBack) return "the view's place in the light list's writer not as known";

    s.shade = OneMatch(game.text, kShade);
    if (!s.shade) return "the engine's question for a light's cloud shade not found";
    uint8_t* const maps = in(s.shade, kShadeSpan, kShadeMaps);
    uint8_t* const out0 = in(s.shade, kShadeSpan, kShadeOut);
    uint8_t* const out1 = in(s.shade, kShadeSpan, kShadeOut1);
    if (!maps || !out0 || !out1) return "the engine's answer for a light's cloud shade not as known";
    s.maps = disp(out0, 3);
    if (disp(out1, 3) != s.maps + 8 || disp(maps, 3) != s.maps + 8 || disp(maps, 21) != s.maps) return "the view's two cloud maps not as known";

    uint8_t* const calls = OneMatch(game.text, kStepCalls);
    if (!calls) return "the making of the cloud maps not found";
    s.stepCall[0] = calls + kStepCall0;
    s.stepCall[1] = calls + kStepCall1;
    s.step = RipTarget(s.stepCall[0], 1, 5);
    if (RipTarget(s.stepCall[1], 1, 5) != s.step) return "the two lights' cloud maps are not made by one function";
    uint8_t* const none = in(s.step, kStepSpan, kStepNone);
    uint8_t* const name = in(s.step, kStepSpan, kStepName);
    if (!none || !in(s.step, 0x60, kStepSelf) || !in(s.step, kStepSpan, kStepGraph) || !in(s.step, kStepSpan, kStepFormat) || !Text(game, name, kStepNameText))
        return "the function that makes a cloud map not as known";
    if (disp(none, 15) != s.maps) return "the cloud maps are kept in another place";
    s.state = disp(none, 25);

    uint8_t* const texture = OneMatch(game.text, kTexture);
    uint8_t* const desc = OneMatch(game.text, kTextureDesc);
    if (!texture || !desc || PrimaryFunction(game, texture) != PrimaryFunction(game, desc)) return "a graph texture's description not found";
    s.copy = OneMatch(game.text, kCopy);
    if (!s.copy || !Text(game, in(s.copy, kCopySpan, kCopyName), kCopyNameText) || !in(s.copy, kCopySpan, kCopyRect) || !in(s.copy, kCopySpan, kCopyFlags))
        return "the engine's copy pass not found";

    uint8_t* const maker = OneMatch(game.text, kMaker);
    if (!maker || !Text(game, maker + kMakerName, kMakerNameText)) return "the engine's read-back object not found";
    s.ctor = RipTarget(maker + kMakerCall, 1, 5);
    if (!game.text.Contains(s.ctor) || !game.text.Contains(s.ctor + 0x20)) return "the read-back object's constructor not found";
    uint8_t* const lea = OneMatch({s.ctor, s.ctor + 0x20}, "48 8D 05 ?? ?? ?? ?? 48 89 03");
    uint8_t* const vtable = lea ? RipTarget(lea, 3, 7) : nullptr;
    if (!vtable || !game.rdata.Contains(vtable) || !game.rdata.Contains(vtable + 40)) return "the read-back object's functions not found";
    const auto slot = [&](size_t i, const char* pattern) { const auto p = At<const uint8_t*>(vtable, i * 8); return game.text.Contains(p) && MatchesAt(p, ParsePattern(pattern)); };
    if (!slot(kSlotLock, kLock) || !slot(kSlotUnlock, kUnlock)) return "the read-back object's functions not as known";
    s.vtable = vtable;
    if (!OneMatch(game.text, kReady)) return "the engine's question for a finished copy not found";
    if (!SceneCaptureFlagOffset(game, &s.capture)) return "the mark of a scene capture's view not found";
    *out = s;
    return nullptr;
}

void Use(const Sites& s)
{
    g_shade = reinterpret_cast<ShadeFn>(s.shade);
    g_step = reinterpret_cast<StepFn>(s.step);
    g_copy = reinterpret_cast<CopyFn>(s.copy);
    g_ctor = reinterpret_cast<CtorFn>(s.ctor);
    g_vtable = s.vtable;
    g_make = &MakeReadback;
    g_lights = s.lights;
    g_place = s.place;
    g_maps = s.maps;
    g_state = s.state;
    g_capture = s.capture;
}

}  // namespace

bool InstallRayHitCloudShade(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: RayHitCloudShade unavailable, the game's light at ray hits stays", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w;
    w.Jump(reinterpret_cast<const void*>(&StepHook));
    uint8_t* const stub = MakeStub(w);
    uint8_t before[2][5];
    int written = 0;
    if (stub) {
        Use(s);
        for (; written < 2; ++written) {
            memcpy(before[written], s.stepCall[written], 5);
            if (!PointSite(s.stepCall[written], 0xE8, stub)) break;
        }
    }
    if (written != 2 || !HookRayLightList({s.listCall, s.writer}, RayLightListUser::Clouds, &ListWritten)) {
        while (written-- > 0) WriteCode(s.stepCall[written], before[written]);
        if (stub) FreeOwnCode(stub);
        return fail("could not write the hooks");
    }
    g_installed = true;
    Log("[%s] installed (off): cloud maps exe+0x%X and exe+0x%X, light list exe+0x%X, the engine's answer exe+0x%X, copy exe+0x%X", kTag,
        static_cast<unsigned>(s.stepCall[0] - game.base), static_cast<unsigned>(s.stepCall[1] - game.base), static_cast<unsigned>(s.listCall - game.base),
        static_cast<unsigned>(s.shade - game.base), static_cast<unsigned>(s.copy - game.base));
    return true;
}

// Monitor thread, with the periodic statistics (nothing while the key is 0 or no light had cloud shade).
void LogRayHitCloudShadeStats()
{
    if (!g_installed || !g_seenOn) return;
    for (int i = 0; i < kLights; ++i) {
        Shown& s = g_shown[i];
        Reported& r = g_reported[i];
        const Reported now{s.scaled.load(), s.reads.load(), s.thrown.load(), s.lost.load(), s.lateFrames.load(), s.lateMs10.load()};
        const uint64_t scaled = now.scaled - r.scaled, reads = now.reads - r.reads;
        if (scaled || reads) {
            const double n = reads ? static_cast<double>(reads) : 1;
            Log("[%s] sky light %d: x %.3f at ray hits (strength %.2f, through the clouds %.3f); 30 points: darkest %.3f, middle %.3f, used %.3f, brightest %.3f; "
                "%llu frames, %llu readings %.1f frames (%.0f ms) late, at most %u frames; %llu not used, %llu times nothing came back",
                kTag, i, s.k.load(), s.strength.load(), s.t.load(), s.darkest.load(), s.middle.load(), s.used.load(), s.brightest.load(), scaled, reads,
                static_cast<double>(now.lateFrames - r.lateFrames) / n, static_cast<double>(now.lateMs10 - r.lateMs10) / 10 / n, s.lateMost.load(),
                now.thrown - r.thrown, now.lost - r.lost);
        }
        r = now;
    }
    const uint64_t frames = g_frames.load(), ticks = g_ticks.load(), copies = g_copies.load();
    if (const uint64_t f = frames - g_reportedFrames)
        Log("[%s] own work %.1f us a frame, at most %.1f; %llu copies in %llu frames", kTag, static_cast<double>(ticks - g_reportedTicks) * 1000 / TicksPerMs() / static_cast<double>(f),
            static_cast<double>(g_ticksMost.exchange(0)) * 1000 / TicksPerMs(), copies - g_reportedCopies, f);
    g_reportedFrames = frames;
    g_reportedTicks = ticks;
    g_reportedCopies = copies;
}

// Monitor thread, every second.
void SetRayHitCloudShade(bool on)
{
    if (!g_installed) return;
    if (const char* const why = g_refused.load(); why && why != g_seenRefused) {
        g_seenRefused = why;
        Log("[%s] %s: RayHitCloudShade switched itself off until the next start, the game's light at ray hits is back", kTag, why);
    }
    if (on == g_seenOn) return;
    LogRayHitCloudShadeStats();
    g_on.store(on, std::memory_order_relaxed);
    g_seenOn = on;
    for (int i = 0; i < kLights; ++i) {
        Shown& s = g_shown[i];
        g_reported[i] = {s.scaled.load(), s.reads.load(), s.thrown.load(), s.lost.load(), s.lateFrames.load(), s.lateMs10.load()};
        s.lateMost.store(0);
    }
    Log("[%s] RayHitCloudShade=%d: %s", kTag, on ? 1 : 0, on ? "the sun at ray hits goes through the clouds' shadow map" : "the game's light at ray hits");
}


// ---- self-test ----
const char* RayHitCloudShadeFind(const GameModule& game, uint32_t rva[10])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    const auto of = [&](const void* p) { return static_cast<uint32_t>(static_cast<const uint8_t*>(p) - game.base); };
    const uint32_t v[10] = {of(s.stepCall[0]), of(s.stepCall[1]), of(s.listCall), of(s.shade), of(s.copy), of(s.vtable), s.maps, s.place, s.state, s.capture};
    memcpy(rva, v, sizeof v);
    return nullptr;
}

namespace {

// A small world: a scene with lights, one or two views, a map, a card that answers when told to.
struct FakeFence { void** vtable; int64_t pad; int32_t pending; bool done; };
struct FakeReadback { void** vtable; FakeFence* fence; uint8_t rest[0x48]; uint32_t piece[kSide * kSide]; FakeFence own; int locks, unlocks; };
struct World {
    uint8_t scene[0x40], lights[4 * kLightStride], view[2][0x1200], info[0x200], texture[kLights][0x80], entries[4][kEntrySize];
    uint8_t light[4][8];
    void* captures[8];
    uint32_t count;
    int32_t order[4];
    bool cloudy[4];                                                    // the engine's answer per light
    float strength;
    uint32_t texel[kLights];                                           // what the whole map holds
    int copies, steps, writes, asked;
    Rect rect{};
    FakeReadback* last;
    bool wrongMap, wrongMatrix, split;                                 // split: the right half of a copy has no clouds
} w;
FakeReadback f_made[8];
int f_madeCount = 0;
char f_state[2], f_graph;
bool FakePoll(const void* fence) { return static_cast<const FakeFence*>(fence)->done; }
const uint32_t* FakeLock(void* rb, uint32_t) { ++static_cast<FakeReadback*>(rb)->locks; return static_cast<FakeReadback*>(rb)->piece; }
void FakeUnlock(void* rb) { ++static_cast<FakeReadback*>(rb)->unlocks; }
void* f_fenceTable[4] = {nullptr, nullptr, nullptr, reinterpret_cast<void*>(&FakePoll)};
void* f_table[5] = {nullptr, nullptr, nullptr, reinterpret_cast<void*>(&FakeLock), reinterpret_cast<void*>(&FakeUnlock)};
void* FakeMake()
{
    if (f_madeCount >= 8) return nullptr;
    FakeReadback* const r = &f_made[f_madeCount++];
    r->vtable = f_table;
    r->fence = &r->own;
    r->own = {f_fenceTable, 0, 0, false};
    return r;
}
uint64_t FakeStep(void* const*, void*, uint32_t) { ++w.steps; return 7; }
void FakeCopy(void* graph, void* readback, void* texture, const Rect* rect)
{
    ++w.copies;
    w.rect = *rect;
    w.last = graph == &f_graph ? static_cast<FakeReadback*>(readback) : nullptr;
    if (!w.last) return;
    for (int i = 0; i < kSide * kSide; ++i) w.last->piece[i] = w.split && i % kSide >= kSide / 2 ? 0 : w.texel[texture == w.texture[1]];
    w.last->own.pending = 1;
    w.last->own.done = false;
}
uint64_t FakeWriter(void*, const uint8_t*, const Indices* lights, const uint8_t*, uint32_t* out, const Entries* entries)
{
    ++w.writes;
    for (int i = 0; i < lights->num; ++i) {
        const uint32_t type = lights->data[i] == 3 ? 1u : 0u;          // light 3 is a lamp
        const float c[4] = {10.f + i, 20.f + i, 30.f + i, 40.f + i};
        memcpy(entries->data + i * kEntrySize, &type, 4);
        memcpy(entries->data + i * kEntrySize + kEntryColour, c, sizeof c);
    }
    *out = w.count;
    return 9;
}
bool FakeShade(void*, const uint8_t*, const uint8_t* view, const void* light, ShadeOut* out)
{
    ++w.asked;
    const auto i = static_cast<size_t>(static_cast<const uint8_t*>(light) - w.light[0]) / sizeof w.light[0];
    if (i > 3 || !w.cloudy[i] || !(w.strength > 0)) return false;
    const size_t map = i == 1;                                         // light 0 and 2: the sky's light 0; light 1: its light 1
    memcpy(out->matrix, w.info + kInfoMatrix + kInfoMatrixStep * map, sizeof out->matrix);
    if (w.wrongMatrix) out->matrix[5] += 1;
    out->farKm = At<float>(w.info, kInfoFar + kInfoFarStep * map);
    out->map = w.wrongMap ? w.texture[1] + 1 : At<const void*>(view, g_maps + 8 * map);
    out->strength = w.strength;
    return true;
}

template <class T>
void Put(void* p, size_t off, const T& v) { memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); }

// a texel of the map from three numbers (powers of two times 1 + n/32 come out exactly)
uint32_t Encode(float front, float extinction, float most)
{
    const auto part = [](float f, int mantissa) -> uint32_t {
        if (!(f > 0)) return 0;
        int e;
        const float m = std::frexp(f, &e) * 2;
        return (static_cast<uint32_t>(e - 1 + 15) << mantissa) + static_cast<uint32_t>((m - 1) * static_cast<float>(1 << mantissa));
    };
    return part(front, 6) | part(extinction, 6) << 11 | part(most, 5) << 22;
}

void PutCamera(uint8_t* view, double x, double y, double z, double yaw, double pitch)
{
    const double cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const double m[16] = {-sy, cy, 0, 0, -sp * cy, -sp * sy, cp, 0, cp * cy, cp * sy, sp, 0, x, y, z, 1};
    const double projection[16] = {1, 0, 0, 0, 0, 1.78, 0, 0, 0, 0, 0, 1, 0, 0, 10, 0};
    memcpy(view + g_place - kProjectionBack, projection, sizeof projection);
    memcpy(view + g_place - kViewToWorldBack, m, sizeof m);
    const double move[3] = {-x, -y, -z}, origin[3] = {x, y, z};
    memcpy(view + g_place, move, sizeof move);
    memcpy(view + g_place + kOriginAfter, origin, sizeof origin);
}

void Straight(int light, float tilt)                                   // the light's map looks straight down, or tilted
{
    const float m[16] = {1.f / 8e6f, 0, tilt / 1.6e7f, 0, 0, 1.f / 8e6f, 0, 0, 0, 0, 1.f / 1.6e7f, 0, 0, 0, 0.5f, 1};
    Put(w.info, kInfoMatrix + kInfoMatrixStep * light, m);
}

void NewWorld()
{
    w = World{};
    memset(f_made, 0, sizeof f_made);
    f_madeCount = 0;
    memset(g_lane, 0, sizeof g_lane);
    g_main = nullptr;
    g_mainMs = 0;
    g_badCamera = 0;
    g_refused = nullptr;
    g_on = true;
    g_testMs = 1000;
    Put(w.scene, g_lights, static_cast<const void*>(w.lights));
    Put(w.scene, g_lights + 8, int32_t{4});
    for (int i = 0; i < 4; ++i) {
        Put(w.lights, i * kLightStride + kLightInfo, static_cast<const void*>(w.light[i]));
        w.order[i] = i;
        w.cloudy[i] = i < 2;                                           // light 2: a third directional light without cloud shade; light 3: a lamp
    }
    w.count = 4;
    w.strength = 1;
    for (int v = 0; v < 2; ++v) {
        PutCamera(w.view[v], 500000, -300000, 9000, 0.7, -0.1);
        Put(w.view[v], g_state, static_cast<const void*>(&f_state[v]));
        for (int i = 0; i < kLights; ++i) Put(w.view[v], g_maps + 8 * i, static_cast<const void*>(w.texture[i]));
    }
    for (int i = 0; i < kLights; ++i) {
        // straight down on a map 160 km wide: x to the right, y up in the map, the depth from 1 (above) to 0 (below)
        Straight(i, 0);
        Put(w.info, kInfoFar + kInfoFarStep * i, 160.f);
        Put(w.texture[i], kDescExtent, int32_t{2048});
        Put(w.texture[i], kDescExtent + 4, int32_t{2048});
        Put(w.texture[i], kDescSamples, uint8_t{1});
        Put(w.texture[i], kDescFormat, kFormat);
    }
    w.texel[0] = Encode(64, 0.5f, 2);                                  // deep in the clouds' shade: exp(-2)
    w.texel[1] = Encode(64, 0.5f, 1);
    w.captures[kCapInfo] = w.info;
    w.captures[kCapView] = w.view[0];
    w.captures[kCapGraph] = &f_graph;
}

float Colour(int entry, int i) { return At<float>(w.entries[entry], kEntryColour + 4 * i); }
float Factor(int entry) { return Colour(entry, 0) / (10.f + entry); }
bool Stock(int entry) { for (int i = 0; i < 4; ++i) if (Colour(entry, i) != 10.f * (i + 1) + entry) return false; return true; }
bool AllStock() { for (int i = 0; i < 4; ++i) if (!Stock(i)) return false; return true; }

// The first half of a frame: both maps are made. arrive: earlier copies are finished before.
bool Maps(bool arrive, int view = 0, double ms = 16)
{
    g_testMs += ms;
    if (arrive)
        for (FakeReadback& r : f_made) r.own.pending = 0, r.own.done = true;
    w.captures[kCapView] = w.view[view];
    return StepHook(w.captures, w.light[0], 0) == 7 && StepHook(w.captures, w.light[1], 1) == 7;
}
// The second half: the light list is written, then the hook's part of this key runs.
uint64_t Write(const Indices& lights, int view, uint32_t* out, const Entries& entries)
{
    const uint64_t r = FakeWriter(&f_graph, w.scene, &lights, w.view[view], out, &entries);
    ListWritten({&f_graph, w.scene, &lights, w.view[view], out, &entries});
    return r;
}
bool List(int view = 0)
{
    const Indices lights{w.order, static_cast<int32_t>(w.count), 4};
    const Entries entries{w.entries[0], 4};
    uint32_t out = 99;
    return Write(lights, view, &out, entries) == 9 && out == w.count;
}
bool Frame(bool arrive, int view = 0, double ms = 16) { const bool maps = Maps(arrive, view, ms); return List(view) && maps; }
bool Near(float a, double b, double by = 0.002) { return std::fabs(a - b) <= by; }

}  // namespace

const char* RayHitCloudShadeTestNumbers()       // nullptr = all good, else the failing case
{
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    float c[3];
    ck(Decode(0x3C0u | 0x400u << 11 | 0x1C0u << 22, c) && c[0] == 1 && c[1] == 2 && c[2] == 0.5f, "rayhitcloud: 1, 2 and 0.5 in the map's packed form");
    ck(Decode(1u | 0x20u << 11, c) && c[0] == std::ldexp(1.f, -20) && c[1] == std::ldexp(1.f, -15) && c[2] == 0, "rayhitcloud: the smallest numbers of the packed form");
    ck(!Decode(0x7C0u, c) && !Decode(0x7FFu << 11, c) && !Decode(0x3E0u << 22, c), "rayhitcloud: infinite or not a number: refused");
    ck(Decode(Encode(64, 0.5f, 2), c) && c[0] == 64 && c[1] == 0.5f && c[2] == 2, "rayhitcloud: there and back");
    const float cloud[3] = {10, 0.002f, 5};
    ck(Through(cloud, 9) == 1 && Through(cloud, 10) == 1, "rayhitcloud: before the first cloud the light is whole");
    ck(Near(Through(cloud, 11), std::exp(-2.0), 1e-5), "rayhitcloud: 1 km behind the front, 0.002 a metre: exp(-2)");
    ck(Near(Through(cloud, 50), std::exp(-5.0), 1e-5), "rayhitcloud: never darker than the largest optical depth");
    const float none[3] = {};
    ck(Through(none, 100) == 1, "rayhitcloud: an empty map takes nothing");
    // the mix is made of the three numbers, not of the light: half way between no cloud and optical depth 4 it is exp(-2), not (1 + exp(-4)) / 2
    static uint32_t piece[kSide * kSide];
    for (int i = 0; i < kSide * kSide; ++i) piece[i] = i % kSide >= 10 ? Encode(0, 1, 4) : Encode(0, 1, 0);
    float t = 0;
    ck(Sample(piece, {9.5f, 3, 50}, &t) && Near(t, std::exp(-2.0), 1e-4), "rayhitcloud: mixed between texels as the picture's sampler does");
    ck(Sample(piece, {63, 63, 50}, &t) && Near(t, std::exp(-4.0), 1e-4), "rayhitcloud: the piece's last texel");
    ck(!Sample(piece, {-0.1f, 3, 50}, &t) && !Sample(piece, {3, 63.1f, 50}, &t) && !Sample(piece, {std::nanf(""), 3, 50}, &t), "rayhitcloud: outside the piece: not used");
    piece[3 * kSide + 21] = 0x7C0u;
    ck(!Sample(piece, {20.5f, 3, 50}, &t), "rayhitcloud: a texel that is no number: the point is not used");

    float v[kPoints];
    Values r;
    const auto lit = [&](int n) { for (int i = 0; i < kPoints; ++i) v[i] = (i * 7) % kPoints < n ? 1.f : 0.1f; return Reduce(v, kPoints, &r) ? r.used : -1; };
    ck(lit(0) == 0.1f && lit(7) == 0.1f, "rayhitcloud: under 8 of 30 points in the sun: shade");
    ck(lit(8) == 1 && lit(15) == 1 && lit(30) == 1, "rayhitcloud: 8 of 30 points in the sun or more: the sun stays");
    lit(8);
    ck(r.darkest == 0.1f && r.middle == 0.1f && r.brightest == 1, "rayhitcloud: darkest, middle and brightest for the log");
    ck(!Reduce(v, 14, &r) && Reduce(v, 15, &r), "rayhitcloud: under half of the points: no value");

    // the points: ahead of the camera, level, inside the piece, also when the camera looks at its feet or at the sky
    const uint32_t keep = g_place;
    g_place = 0xAD0;
    static uint8_t view[0x1200];
    const float m[16] = {1.f / 8e6f, 0, 0, 0, 0, 1.f / 8e6f, 0, 0, 0, 0, 1.f / 1.6e7f, 0, 0, 0, 0.5f, 1};
    for (const double pitch : {0.0, -0.3, -1.4, 1.2}) {
        PutCamera(view, 500000, -300000, 9000, 0.7, pitch);
        Camera cam;
        double at[3];
        Rect rect{};
        Point p[kPoints];
        const bool ok = ReadCamera(view, &cam, at) && Place(cam, m, 160, 2048, 2048, &rect, p);
        ck(ok && at[0] == 500000 && std::fabs(cam.at[0]) < 1e-6 && std::fabs(cam.tanX - 1) < 1e-9, "rayhitcloud: the camera is read");
        if (!ok) break;
        ck(rect.x2 - rect.x1 == kSide && rect.y2 - rect.y1 == kSide, "rayhitcloud: the piece is 64 x 64");
        for (int i = 0; i < kPoints; ++i) {
            // back from the texel to the world: 160 km over 2048 texels
            const double x = (p[i].x + rect.x1 + 0.5) / 2048 * 1.6e7 - 8e6, y = 8e6 - (p[i].y + rect.y1 + 0.5) / 2048 * 1.6e7;
            const double ahead = x * std::cos(0.7) + y * std::sin(0.7), aside = -x * std::sin(0.7) + y * std::cos(0.7), away = std::sqrt(x * x + y * y);
            ck(ahead > 0 && std::fabs(aside) < ahead * 0.81 && Near(static_cast<float>(away / kDistance[i % kAhead]), 1, 0.01), "rayhitcloud: a point lies ahead, in the picture, 60 m to 1 km away");
            ck(Near(p[i].depthKm, 80, 0.01), "rayhitcloud: the way of the light to a point");
        }
    }
    {   // the corner of the map, a small map, a camera that is none
        PutCamera(view, 0, 0, 0, 0.7, 0);
        Camera cam;
        double at[3];
        Rect rect{};
        Point p[kPoints];
        ck(ReadCamera(view, &cam, at), "rayhitcloud: a camera in the middle of the world");
        cam.at[0] = 7999000;
        cam.at[1] = 7999000;
        ck(Place(cam, m, 160, 2048, 1024, &rect, p) && rect.x2 == 2048 && rect.y1 == 0 && p[kPoints - 1].x <= 63 && p[kPoints - 1].y >= 0, "rayhitcloud: at the map's corner the piece stays inside it");
        ck(!Place(cam, m, 160, 63, 2048, &rect, p) && !Place(cam, m, 0, 2048, 2048, &rect, p), "rayhitcloud: a map under 64 texels or without depth: no copy");
        Put(view, g_place - kViewToWorldBack, 1.5);
        ck(!ReadCamera(view, &cam, at), "rayhitcloud: matrices that are not a camera's: refused");
        PutCamera(view, 0, 0, 0, 0.7, 0);
        Put(view, g_place - kProjectionBack + 11 * 8, 0.0);
        ck(!ReadCamera(view, &cam, at), "rayhitcloud: a flat view: refused");
        PutCamera(view, 0, 0, 0, 0.7, 0);
        Put(view, g_place + kOriginAfter, 5000.0);
        ck(!ReadCamera(view, &cam, at), "rayhitcloud: a camera in two places: refused");
    }
    g_place = keep;
    return bad;
}

const char* RayHitCloudShadeTestRun()           // nullptr = all good, else the failing case
{
    const auto keepShade = g_shade; const auto keepStep = g_step; const auto keepCopy = g_copy; const auto keepMake = g_make;
    const uint32_t keep[5] = {g_lights, g_place, g_maps, g_state, g_capture};
    g_shade = &FakeShade; g_step = &FakeStep; g_copy = &FakeCopy; g_make = &FakeMake;
    g_lights = 0x10; g_place = 0xAD0; g_maps = 0x1000; g_state = 0x1010; g_capture = 0x1018;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    const double deep = std::exp(-2.0), half = std::exp(-1.0);

    // the way of a value: asked for, not waited for, taken at once the first time
    NewWorld();
    ck(Frame(false) && w.copies == 0 && w.steps == 2 && w.writes == 1 && AllStock(), "rayhitcloud: first frame: the game's list, no copy before the list has used the map");
    ck(Frame(false) && w.copies == 2 && AllStock(), "rayhitcloud: second frame: one copy for each light, the game's list");
    ck(Frame(false) && Frame(false) && w.copies == 2 && AllStock() && !g_refused, "rayhitcloud: no value yet: the game's list, nobody waits, no second copy");
    ck(Frame(true) && Near(Factor(0), deep) && Near(Factor(1), half), "rayhitcloud: the sun and the moon each by their own map");
    ck(Near(Colour(0, 1) / 20, deep) && Near(Colour(0, 2) / 30, deep) && Colour(0, 3) == 40, "rayhitcloud: all three colours, nothing behind them");
    ck(Stock(2) && Stock(3), "rayhitcloud: a light without cloud shade and a lamp are not touched");
    ck(w.copies == 4 && f_made[0].locks == 1 && f_made[0].unlocks == 1 && f_madeCount == 2, "rayhitcloud: read once, given back, the object used again");
    ck(w.rect.x2 - w.rect.x1 == kSide && w.rect.x1 >= 0, "rayhitcloud: a piece of 64 x 64 is asked for");

    // half strength; strength 0; the engine says no
    w.strength = 0.5f;
    ck(Frame(true) && Near(Factor(0), 1 - 0.5 * (1 - deep)), "rayhitcloud: strength 0.5 takes half of it, in the same frame");
    w.strength = 0;
    ck(Frame(true) && AllStock(), "rayhitcloud: Clear (strength 0): the game's list bit for bit");
    w.strength = 1;
    w.cloudy[0] = false;
    ck(Frame(true) && Stock(0) && !Stock(1), "rayhitcloud: the engine says no cloud shade for the sun: not touched");
    w.cloudy[0] = true;

    // a change of the clouds comes slowly, and arrives
    ck(Frame(true) && Near(Factor(0), deep), "rayhitcloud: back in the shade");
    w.texel[0] = Encode(64, 0.5f, 0);
    float last = Factor(0), most = 0;
    for (int i = 0; i < 150; ++i) { ck(Frame(true), "rayhitcloud: a frame while the clouds move"); most = std::max(most, std::fabs(Factor(0) - last)); last = Factor(0); }
    ck(last > 0.99f && most < 0.05f, "rayhitcloud: the sun comes back slowly, at most 5 % a frame");
    w.texel[0] = Encode(64, 0.5f, 2);
    for (int i = 0; i < 200; ++i) Frame(true);
    ck(Near(Factor(0), deep, 0.01), "rayhitcloud: and goes again");

    // a jump of the camera and a gap: the old value until the first new one, that one at once; a copy from before is not used
    w.texel[0] = Encode(64, 0.5f, 0);
    Frame(false);
    PutCamera(w.view[0], 9e6, -300000, 9000, 0.7, -0.1);
    ck(Frame(false) && Near(Factor(0), deep, 0.02), "rayhitcloud: after a jump the old value stays");
    const uint64_t thrown = g_shown[0].thrown.load();
    for (uint32_t& p : f_made[0].piece) p = Encode(64, 0.5f, 4);
    ck(Frame(true) && Near(Factor(0), deep, 0.02) && g_shown[0].thrown.load() > thrown, "rayhitcloud: a copy from before the jump is not used");
    ck(Frame(true) && Factor(0) == 1 && Stock(0), "rayhitcloud: the first one after it is taken at once");
    w.texel[0] = Encode(64, 0.5f, 2);
    Frame(true, 0, 5000);                                              // a menu
    ck(Frame(true) && Near(Factor(0), deep), "rayhitcloud: after a gap the first new value at once");

    // nothing comes back: slowly to the game's light, then the key gives up; the game never waits
    for (int i = 0; i < 100; ++i) Frame(false);
    ck(Near(Factor(0), deep, 0.01) && !g_refused, "rayhitcloud: 1.6 s without a new value: it stays");
    for (int i = 0; i < 145; ++i) Frame(false);
    ck(Factor(0) > 0.95f && g_shown[0].lost.load() > 0, "rayhitcloud: after 2 s slowly back to the game's light");
    for (int i = 0; i < 600; ++i) Frame(false);
    ck(g_refused && Frame(false) && AllStock() && f_madeCount == 2 * kSlots, "rayhitcloud: three copies that never came back: off, three objects at most for each light");
    const int copies = w.copies;
    ck(Frame(true) && AllStock() && w.copies == copies, "rayhitcloud: off stays off");

    // numbers that are none
    NewWorld();
    w.texel[0] = 0x7C0u;
    for (int i = 0; i < 5; ++i) Frame(true);
    ck(Stock(0) && !Stock(1) && !g_refused, "rayhitcloud: a map without numbers: the game's light");

    // views: a scene capture, a second view, no view state, no map
    NewWorld();
    Frame(true); Frame(true); Frame(true);
    ck(!Stock(0), "rayhitcloud: the main view is shaded");
    w.view[1][g_capture] = 1;
    const int before = w.copies;
    ck(Frame(true, 1) && AllStock() && w.copies == before, "rayhitcloud: a scene capture keeps the game's light and asks for no copy");
    w.view[1][g_capture] = 0;
    ck(Frame(true, 1) && AllStock() && w.copies == before, "rayhitcloud: a second view beside the main one: the game's light");
    ck(Frame(true) && !Stock(0) && !g_refused, "rayhitcloud: the main view goes on");
    Frame(true, 1, 1000); Frame(true, 1); Frame(true, 1);
    ck(!Stock(0) && !g_refused, "rayhitcloud: when the main view is gone the other one takes its place");
    Put(w.view[1], g_state, static_cast<const void*>(nullptr));
    ck(Frame(true, 1) && AllStock() && !g_refused, "rayhitcloud: a view without a state: the game's light");
    NewWorld();
    Put(w.view[0], g_maps, static_cast<const void*>(nullptr));
    w.cloudy[0] = false;
    Frame(true); Frame(true); Frame(true);
    ck(Stock(0) && !Stock(1) && !g_refused, "rayhitcloud: the sun has no map, the moon has one");

    // the key and the hand
    NewWorld();
    g_on = false;
    ck(Frame(true) && Frame(true) && AllStock() && !w.copies && !w.asked, "rayhitcloud: 0: nothing read, asked, copied or changed");
    g_on = true;
    ck(Frame(true) && AllStock() && Frame(true) && AllStock() && Frame(true) && !Stock(0), "rayhitcloud: switched on: the first value as soon as the first copy is there");

    // the key goes 0 and 1 again between the two hooks of a frame: a note of an earlier frame must not count (the engine's matrix is another one now)
    ck(Maps(true), "rayhitcloud: a frame whose light list is not written");
    g_on = false;
    Straight(0, 0.001f);
    ck(Maps(true), "rayhitcloud: the maps while the key is 0");
    g_on = true;
    ck(List() && AllStock() && !g_refused, "rayhitcloud: switched on between the maps and the list: the game's list, the key stays on");

    // copies only while the list uses the map
    NewWorld();
    for (int i = 0; i < 20; ++i) Maps(true);
    ck(!w.copies && !g_refused, "rayhitcloud: no light list is written (no ray tracing): no copy");
    NewWorld();
    Frame(true); Frame(true); Frame(true);
    w.strength = 0;
    for (int i = 0; i < 20; ++i) Frame(true, 0, 200);
    const int idle = w.copies;
    const uint64_t lost = g_shown[0].lost.load();
    for (int i = 0; i < 20; ++i) Frame(true, 0, 200);
    ck(w.copies == idle && AllStock() && g_shown[0].lost.load() == lost && !g_refused, "rayhitcloud: Clear for 4 s: no copy, and none is missed");
    w.strength = 1;
    ck(Frame(true) && Near(Factor(0), deep) && w.copies == idle, "rayhitcloud: clouds again: the old value first");
    w.texel[0] = 0;
    ck(Frame(true) && Near(Factor(0), deep) && w.copies == idle + 2, "rayhitcloud: and copies again");
    ck(Frame(true) && Factor(0) == 1, "rayhitcloud: the first new value at once");

    // another light in the sun's place, as in a flash of lightning
    NewWorld();
    Frame(true); Frame(true); Frame(true);
    ck(Near(Factor(0), deep), "rayhitcloud: the sun before the flash");
    Straight(0, 1);
    w.texel[0] = Encode(64, 0.5f, 1);
    ck(Frame(true) && Stock(0) && Near(Factor(1), half), "rayhitcloud: another light in the sun's place: the game's light, not the sun's value; the moon goes on");
    ck(Frame(true) && Near(Factor(0), half), "rayhitcloud: then its own value at once");
    Straight(0, 0);
    w.texel[0] = Encode(64, 0.5f, 2);
    ck(Frame(true) && Near(Factor(0), deep) && !g_refused, "rayhitcloud: the sun back: its own value at once");
    Straight(0, 0.02f);
    ck(Frame(true) && Near(Factor(0), deep), "rayhitcloud: the sun moves by 1 degree: still the sun");
    NewWorld();
    Frame(true); Frame(true); Frame(true);

    // everything that must switch the key off, always with the game's list
    const auto refused = [&](const char* what) { ck(Frame(true) && g_refused && AllStock(), what); ck(Frame(true) && AllStock(), "rayhitcloud: once off it stays off"); };
    NewWorld(); w.count = 3; { const Indices l{w.order, 4, 4}; const Entries e{w.entries[0], 4}; uint32_t out = 0; Frame(true); Write(l, 0, &out, e); ck(g_refused != nullptr, "rayhitcloud: fewer entries than lights: refused"); }
    NewWorld(); w.wrongMap = true; refused("rayhitcloud: a map the view does not have: refused");
    NewWorld(); w.wrongMatrix = true; refused("rayhitcloud: another matrix than the one it was read with: refused");
    NewWorld(); Put(w.texture[0], kDescFormat, uint8_t{18}); refused("rayhitcloud: another format of the map: refused");
    NewWorld(); Put(w.texture[0], kDescSamples, uint8_t{4}); refused("rayhitcloud: a map with several samples: refused");
    NewWorld(); w.view[0][g_capture] = 7; refused("rayhitcloud: a mark that is neither yes nor no: refused");
    NewWorld(); w.captures[kCapInfo] = nullptr; refused("rayhitcloud: no cloud info: refused");
    NewWorld(); w.captures[kCapInfo] = reinterpret_cast<void*>(uintptr_t{0x10}); refused("rayhitcloud: a wild pointer at the maps: refused, no crash");
    NewWorld(); Put(w.scene, g_lights, reinterpret_cast<const void*>(uintptr_t{0x10})); refused("rayhitcloud: a wild pointer at the lights: refused, no crash");
    NewWorld(); w.order[0] = 9; refused("rayhitcloud: a light that does not exist: refused");
    NewWorld(); for (int i = 0; i < kLights; ++i) { Put(w.texture[i], kDescExtent, int32_t{32}); }
    ck(Frame(true) && Frame(true) && Frame(true) && AllStock() && !w.copies && !g_refused, "rayhitcloud: a map under 64 texels: the game's light");
    NewWorld(); Put(w.view[0], g_place - kViewToWorldBack, 3.0);
    for (int i = 0; i < 200; ++i) Frame(true);
    ck(AllStock() && !w.copies && !g_refused, "rayhitcloud: no camera: the game's light");
    for (int i = 0; i < 200; ++i) Frame(true);
    ck(AllStock() && g_refused, "rayhitcloud: no camera for 600 looks: off");

    NewWorld();
    g_on = false;
    g_testMs = -1;
    g_main = nullptr;
    for (Shown& s : g_shown) { s.scaled = 0; s.reads = 0; s.thrown = 0; s.lost = 0; s.lateFrames = 0; s.lateMs10 = 0; s.lateMost = 0; }
    g_frames = 0; g_ticks = 0; g_ticksMost = 0; g_copies = 0;
    memset(g_lane, 0, sizeof g_lane);
    g_shade = keepShade; g_step = keepStep; g_copy = keepCopy; g_make = keepMake;
    g_lights = keep[0]; g_place = keep[1]; g_maps = keep[2]; g_state = keep[3]; g_capture = keep[4];
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks where the three calls lead, puts the bytes back.
const char* RayHitCloudShadeTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[3] = {s.stepCall[0], s.stepCall[1], s.listCall};
    uint8_t before[3][5];
    for (int i = 0; i < 3; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallRayHitCloudShade(false) ? "rayhitcloud: installed although the game runs already" : nullptr;
    for (int i = 0; i < 3 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "rayhitcloud: bytes changed by a refused install";
    if (!bad && !InstallRayHitCloudShade(true)) bad = "rayhitcloud: install failed";
    for (int i = 0; i < 2 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        if (at[i][0] != 0xE8 || !IsOwnCode(stub) || At<const void*>(stub, 6) != reinterpret_cast<const void*>(&StepHook)) bad = "rayhitcloud: a call does not lead to its hook";
    }
    if (!bad && !RayLightListLeadsTo(RayLightListUser::Clouds, &ListWritten)) bad = "rayhitcloud: the light list's call does not lead to its hook";
    if (!bad && (g_on || reinterpret_cast<const uint8_t*>(g_step) != s.step || g_maps != s.maps)) bad = "rayhitcloud: installed but not off";
    if (!bad) {
        SetRayHitCloudShade(true);
        if (!g_on) bad = "rayhitcloud: key 1 does not switch it on";
        SetRayHitCloudShade(false);
        if (g_on) bad = "rayhitcloud: key 0 does not switch it off";
    }
    UnhookRayLightList();
    for (int i = 0; i < 2; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 3 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "rayhitcloud: bytes not put back";
    g_installed = false;
    return bad;
}

// Self-test of another key on the same hook: this key's real install before and after it. install puts the other key in (fn must then be reached).
const char* RayHitCloudShadeTestBeside(bool (*install)(), RayLightListUser user, RayLightListFn fn)
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[3] = {s.stepCall[0], s.stepCall[1], s.listCall};
    uint8_t before[3][5];
    for (int i = 0; i < 3; ++i) memcpy(before[i], at[i], 5);
    const char* bad = nullptr;
    for (int first = 0; first < 2 && !bad; ++first) {
        const bool in = first ? InstallRayHitCloudShade(true) && install() : install() && InstallRayHitCloudShade(true);
        if (!in) bad = first ? "rayhitcloud: another key after this one: not installed" : "rayhitcloud: this key after another one: not installed";
        else if (!RayLightListLeadsTo(RayLightListUser::Clouds, &ListWritten) || !RayLightListLeadsTo(user, fn)) bad = "rayhitcloud: one of two keys on the list is not reached";
        else if (g_on) bad = "rayhitcloud: installed beside another key but not off";
        if (!UnhookRayLightList() && !bad) bad = "rayhitcloud: the list's bytes not put back after two keys";
        for (int i = 0; i < 2; ++i) WriteCode(at[i], before[i]);
        for (int i = 0; i < 3 && !bad; ++i)
            if (memcmp(at[i], before[i], 5)) bad = "rayhitcloud: bytes not put back after two keys";
        g_installed = false;
    }
    return bad;
}

// Self-test: this key and another one change the same list in one frame (Cloudy, a low sun), in both orders. The colour must be what this key
// alone makes of it, everything else what the other key alone makes of it.
const char* RayHitCloudShadeTestWith(RayLightListFn other)
{
    const auto keepShade = g_shade; const auto keepStep = g_step; const auto keepCopy = g_copy; const auto keepMake = g_make;
    const uint32_t keep[5] = {g_lights, g_place, g_maps, g_state, g_capture};
    g_shade = &FakeShade; g_step = &FakeStep; g_copy = &FakeCopy; g_make = &FakeMake;
    g_lights = 0x10; g_place = 0xAD0; g_maps = 0x1000; g_state = 0x1010; g_capture = 0x1018;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    NewWorld();
    const Indices lights{w.order, 4, 4};
    const Entries entries{w.entries[0], 4};
    uint32_t out = 0;
    // The engine writes the list; keys: 1 = this key, 2 = the other, 3 = both, 4 = both, the other one first.
    static uint8_t seen[5][4][kEntrySize];
    const auto frame = [&](int keys) {
        if (keys != 2) ck(Maps(true), "rayhitcloud: two keys: the maps");
        for (int i = 0; i < 4; ++i) {
            const float arrow[3] = {-0.982936f, 0, 0.18395f}, high[3] = {0, 0.6f, 0.8f}, size = 0.0047f;
            for (size_t b = 0; b < kEntrySize; ++b) w.entries[i][b] = static_cast<uint8_t>(b * 5 + static_cast<size_t>(i) * 29 + 3);
            memcpy(w.entries[i] + 0x20, i ? high : arrow, sizeof arrow);
            for (const size_t at : {size_t{0x4C}, size_t{0x58}, size_t{0x5C}}) memcpy(w.entries[i] + at, &size, sizeof size);
        }
        FakeWriter(&f_graph, w.scene, &lights, w.view[0], &out, &entries);
        const RayLightList list{&f_graph, w.scene, &lights, w.view[0], &out, &entries};
        if (keys == 2 || keys == 4) other(list);
        if (keys != 2) ListWritten(list);
        if (keys == 3) other(list);
        memcpy(seen[keys], w.entries, sizeof seen[keys]);
    };
    for (int i = 0; i < 3; ++i) frame(1);                              // until this key has its first value
    for (int keys = 1; keys < 5; ++keys) frame(keys);
    const auto colour = [&](int keys, int i) { return At<float>(seen[keys][0], kEntryColour + 4 * static_cast<size_t>(i)); };
    ck(!g_refused, "rayhitcloud: two keys: this key gave up");
    ck(Near(colour(1, 0) / 10, std::exp(-2.0)) && colour(2, 0) == 10, "rayhitcloud: two keys: the clouds dim the sun, the other key does not");
    ck(memcmp(seen[2][0] + 0x20, seen[1][0] + 0x20, 12) != 0, "rayhitcloud: two keys: the other key does nothing to the sun");
    for (int keys = 3; keys < 5; ++keys) {
        for (int i = 0; i < 3; ++i) ck(Near(colour(keys, i) / colour(1, i), 1, 1e-4), "rayhitcloud: two keys: another colour than with this key alone");
        for (int i = 0; i < 4; ++i)
            for (size_t b = 0; b < kEntrySize; ++b)
                if (b < kEntryColour || b >= kEntryColour + 12) ck(seen[keys][i][b] == seen[2][i][b], "rayhitcloud: two keys: another arrow or size than with the other key alone");
    }
    g_on = false;
    g_refused = nullptr;
    g_testMs = -1;
    g_main = nullptr;
    for (Shown& s : g_shown) { s.scaled = 0; s.reads = 0; s.thrown = 0; s.lost = 0; s.lateFrames = 0; s.lateMs10 = 0; s.lateMost = 0; }
    g_frames = 0; g_ticks = 0; g_ticksMost = 0; g_copies = 0;
    memset(g_lane, 0, sizeof g_lane);
    g_shade = keepShade; g_step = keepStep; g_copy = keepCopy; g_make = keepMake;
    g_lights = keep[0]; g_place = keep[1]; g_maps = keep[2]; g_state = keep[3]; g_capture = keep[4];
    return bad;
}

}  // namespace opf
