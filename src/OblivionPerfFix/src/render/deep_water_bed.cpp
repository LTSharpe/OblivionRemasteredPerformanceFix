// DeepWaterBedSkip (S-046, workers bedcover / bedfix 2026-12-22; default off until it has been played): the bottom of deep
// lakes and rivers is drawn, shadowed, lit and ray traced in full although nothing of it can be seen through the water.
//
// The fix. Under every water body of a kind whose water is known, a flat black unlit sheet in the shape of the water (the
// outline mesh the game ships for that body, UE 5.3 UWaterBodyInfoMeshComponent) lies so deep that the water above lets
// through less than 0.2 % of the light: at least 6.4 m. The graphics card draws it first, the bottom fails the depth test
// behind it and costs nothing more; rocks and plants down there are culled like things behind a hill. The sheet has no
// collision, casts no shadow and is in no ray tracing scene, distance field, Lumen scene, capture or navigation.
//
// Ordinary engine objects, made only through functions a blueprint may call too (found by name, their parameters checked):
//  - one StaticMeshActor per water body, spawned with the body's actor as Owner, so the engine puts it into the same level
//    (UWorld::SpawnActor) and it comes and goes with its water; nothing is kept alive or remembered across worlds;
//  - NpcCreationPacing's frame hook (game thread, outside the world's tick) finds the bodies (GetAllActorsOfClass, every 30th
//    frame), checks the rules below again and again (one body a frame), and makes or removes sheets;
//  - an entry detour of UWorld::SendAllEndOfFrameUpdates switches their visibility. UE 5.3's BeginRenderingViewFamilies
//    calls that function after the frame's camera is known and before changed render state is sent, so a camera that goes
//    under water this frame sees no sheet this frame. The same function also runs for captures and before garbage collection,
//    with the last frame's camera: everything that counts frames goes by the engine's frame counter.
//
// The rules (Own, Neighbours): a body gets a sheet only if it is a lake or river drawn by the water mesh, with one of four
// known materials (by asset path), wholly inside the box its zone's water mesh covers (or with a far mesh at its level), flat,
// and as clear as its material's live "Absorption" says: depth = max(6.4 m, 3.2 / absorption of the clearest colour) + the
// waves' height; more than 9.6 m = too clear = left alone. No other water may lie below it nearby, no unknown water at its
// level. The outline's size comes from the mesh itself (UStaticMesh::GetBounds, brought to the world with its component's
// transform): the component's own bounds are those of the whole body with its depth (bUseAttachParentBound). A river's material
// for tiles it shares with an ocean (every river has Epic's) counts only if there is an ocean (AWaterBody that is no lake or river). Everything else stays as the game draws it. The camera rule (Draw): hidden under 1 m above the highest wave plus 2.5
// times the last frame's fall, shown above 1.5 m plus the same in three frames in a row.
#include "common.h"
#include "held_cvar.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>

namespace opf {
namespace {

// UWorld::SendAllEndOfFrameUpdates (build 19115871: exe+0x332AD20): the prologue up to OnWorldPreSendAllEndOfFrameUpdates' list
constexpr char kSendUpdates[] =
    "48 89 5C 24 18 55 56 57 41 54 41 56 48 8D AC 24 40 FF FF FF 48 81 EC C0 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 B0 00 00 00 "
    "8B 15 ?? ?? ?? ?? 48 8B F1 8B 0D ?? ?? ?? ?? 45 32 F6 FF C1 89 0D ?? ?? ?? ?? 8D 42 FF 48 63 F8 85 C0 78";
constexpr uint8_t kPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x18};  // mov [rsp+18h],rbx (whole; the next one starts at +5)

// UE 5.3 layouts (as StuckEffectLookFix, GhostRemainsFix and WeaponCameraStateFix use them)
constexpr size_t kObjFlags = 0x08, kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructChildren = 0x48, kStructProps = 0x50, kFieldNextObj = 0x28;
constexpr size_t kFieldNext = 0x18, kFieldName = 0x20, kPropElementSize = 0x34, kPropOffset = 0x44;
constexpr size_t kBoolByteOffset = 0x71, kBoolByteMask = 0x72, kStructPropStruct = 0x70;
constexpr size_t kFnFlags = 0xB0, kFnNumParms = 0xB4, kFnParmsSize = 0xB6;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
constexpr uint32_t kFuncNative = 0x400, kRfTransient = 0x40;
constexpr int kMaxDepth = 24;

// the rules' numbers (cm)
constexpr double kFloorDepth = 640, kPerAbsorption = 3.2, kMaxClear = 300, kMaxWave = 1000;
constexpr double kSameLevel = 50, kNear = 10000, kFlat = 25;
constexpr double kHideHeight = 100, kShowHeight = 150, kLeadFrames = 2.5, kMaxLead = 5000;
constexpr double kFarCamera = 1e7;          // 100 km: the player menus look at a box far outside the world
constexpr uint64_t kSpeedGapMs = 500;       // older than this: no speed
constexpr int kShowRow = 3, kShowPerFrame = 4;
constexpr int kMaxBodies = 256, kPollEvery = 30, kEvalNew = 4, kMaxFails = 3;
constexpr uint64_t kRetryMs = 10000;

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
struct SoftPath {  // FSoftObjectPath: package, asset, an empty sub path
    NameId package, asset;
    const wchar_t* sub = nullptr;
    int32_t num = 0, max = 0;
};
struct FStr {
    const wchar_t* data;
    int32_t num, max;
};
struct ActorArray {  // TArray<AActor*>
    uint8_t** data;
    int32_t num, max;
};
struct Transform {  // FTransform
    double rotation[4], place[4], scale[4];
};
static_assert(sizeof(Transform) == 0x60);
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using PeFn = void (*)(void* obj, void* fn, void* parms);

// ---- what is looked up by name ----
enum ClassIx {
    cGameplay, cSystem, cActor, cScene, cPrimitive, cMeshComp, cMeshActor, cMaterial, cInstance, cMic, cMid, cController, cCamera,
    cBody, cLake, cRiver, cBodyComp, cRiverComp, cZone, cZoneMesh, cMesh, kClasses
};
struct ClassWant {
    const wchar_t *package, *name;
};
constexpr const wchar_t* kEngine = L"/Script/Engine";
constexpr const wchar_t* kWater = L"/Script/Water";
constexpr ClassWant kClassWants[kClasses] = {
    {kEngine, L"GameplayStatics"},   {kEngine, L"KismetSystemLibrary"},     {kEngine, L"Actor"},
    {kEngine, L"SceneComponent"},    {kEngine, L"PrimitiveComponent"},      {kEngine, L"StaticMeshComponent"},
    {kEngine, L"StaticMeshActor"},   {kEngine, L"Material"},                {kEngine, L"MaterialInstance"},
    {kEngine, L"MaterialInstanceConstant"}, {kEngine, L"MaterialInstanceDynamic"}, {kEngine, L"PlayerController"},
    {kEngine, L"PlayerCameraManager"}, {kWater, L"WaterBody"},              {kWater, L"WaterBodyLake"},
    {kWater, L"WaterBodyRiver"},     {kWater, L"WaterBodyComponent"},       {kWater, L"WaterBodyRiverComponent"},
    {kWater, L"WaterZone"},          {kWater, L"WaterMeshComponent"},       {kEngine, L"StaticMesh"},
};

enum FnIx {
    fGetAll, fPlayers, fBegin, fFinish, fBounds, fToWorld, fWave, fVecMid, fVecMic, fSetVisible, fSetMobility, fSetCollision,
    fGetCollision, fSetOverlap, fSetShadow, fSetMesh, fNumMaterials, fSetMaterial, fGetMaterial, fActorCollision, fDestroy, fMeshBounds, kFns
};
struct ParmWant {
    const wchar_t* name;
    int size;
};
struct FnWant {
    ClassIx cls;
    const wchar_t* name;
    int count;
    ParmWant parms[7];
};
constexpr FnWant kFnWants[kFns] = {
    {cGameplay, L"GetAllActorsOfClass", 3, {{L"WorldContextObject", 8}, {L"ActorClass", 8}, {L"OutActors", 16}}},
    {cGameplay, L"GetNumLocalPlayerControllers", 2, {{L"WorldContextObject", 8}, {L"ReturnValue", 4}}},
    {cGameplay, L"BeginDeferredActorSpawnFromClass", 7,
     {{L"WorldContextObject", 8}, {L"ActorClass", 8}, {L"SpawnTransform", 0x60}, {L"CollisionHandlingOverride", 1}, {L"Owner", 8},
      {L"TransformScaleMethod", 1}, {L"ReturnValue", 8}}},
    {cGameplay, L"FinishSpawningActor", 4, {{L"Actor", 8}, {L"SpawnTransform", 0x60}, {L"TransformScaleMethod", 1}, {L"ReturnValue", 8}}},
    {cSystem, L"GetComponentBounds", 4, {{L"Component", 8}, {L"Origin", 24}, {L"BoxExtent", 24}, {L"SphereRadius", 4}}},
    {cScene, L"K2_GetComponentToWorld", 1, {{L"ReturnValue", 0x60}}},
    {cBodyComp, L"GetMaxWaveHeight", 1, {{L"ReturnValue", 4}}},
    {cMid, L"K2_GetVectorParameterValue", 2, {{L"ParameterName", 8}, {L"ReturnValue", 16}}},
    {cMic, L"K2_GetVectorParameterValue", 2, {{L"ParameterName", 8}, {L"ReturnValue", 16}}},
    {cScene, L"SetVisibility", 2, {{L"bNewVisibility", 1}, {L"bPropagateToChildren", 1}}},
    {cScene, L"SetMobility", 1, {{L"NewMobility", 1}}},
    {cPrimitive, L"SetCollisionEnabled", 1, {{L"NewType", 1}}},
    {cPrimitive, L"GetCollisionEnabled", 1, {{L"ReturnValue", 1}}},
    {cPrimitive, L"SetGenerateOverlapEvents", 1, {{L"bInGenerateOverlapEvents", 1}}},
    {cPrimitive, L"SetCastShadow", 1, {{L"NewCastShadow", 1}}},
    {cMeshComp, L"SetStaticMesh", 2, {{L"NewMesh", 8}, {L"ReturnValue", 1}}},
    {cPrimitive, L"GetNumMaterials", 1, {{L"ReturnValue", 4}}},
    {cPrimitive, L"SetMaterial", 2, {{L"ElementIndex", 4}, {L"Material", 8}}},
    {cPrimitive, L"GetMaterial", 2, {{L"ElementIndex", 4}, {L"ReturnValue", 8}}},
    {cActor, L"SetActorEnableCollision", 1, {{L"bNewActorEnableCollision", 1}}},
    {cActor, L"K2_DestroyActor", 0, {}},
    {cMesh, L"GetBounds", 1, {{L"ReturnValue", 56}}},  // FBoxSphereBounds, in the mesh's own space
};

// size 0 = a single bit (or a plain bool). pin: where our other water fix reads the same field in the game's code, 0 = none
enum PropIx {
    pCamera, pOwner, pActorHidden, pDamage, pVisible, pHiddenInGame, pMeshActorComp, pMesh, pParent, pBlend, pShading, pTwoSided, pBodyComp,
    pInfoMesh, pWaterMaterial, pWaterMid, pOverride, pZoneOf, pLakeMat, pLakeMid, pOceanMat, pOceanMid, pZoneMesh, pZoneBodies, pTile,
    pExtent, pFarMaterial, pFarExtent, pFarAlone, kProps
};
struct PropWant {
    ClassIx cls;
    const wchar_t* name;
    int size;
    uint32_t pin;
    uint8_t pinMask;
};
constexpr PropWant kPropWants[kProps] = {
    {cController, L"PlayerCameraManager", 8, 0, 0},
    {cActor, L"Owner", 8, 0, 0},
    {cActor, L"bHidden", 0, 0, 0},
    {cActor, L"bCanBeDamaged", 0, 0, 0},
    {cScene, L"bVisible", 0, 0x1A0, 0x20},
    {cScene, L"bHiddenInGame", 0, 0x1A1, 0x08},
    {cMeshActor, L"StaticMeshComponent", 8, 0, 0},
    {cMeshComp, L"StaticMesh", 8, 0, 0},
    {cInstance, L"Parent", 8, 0, 0},
    {cMaterial, L"BlendMode", 1, 0, 0},
    {cMaterial, L"ShadingModel", 1, 0, 0},
    {cMaterial, L"TwoSided", 0, 0, 0},
    {cBody, L"WaterBodyComponent", 8, 0, 0},
    {cBody, L"WaterInfoMeshComponent", 8, 0, 0},
    {cBodyComp, L"WaterMaterial", 8, 0xCE0, 0},
    {cBodyComp, L"WaterMID", 8, 0xDC8, 0},
    {cBodyComp, L"WaterMeshOverride", 8, 0xDB0, 0},
    {cBodyComp, L"OwningWaterZone", -1, 0xE10, 0},
    {cRiverComp, L"LakeTransitionMaterial", 8, 0, 0},
    {cRiverComp, L"LakeTransitionMID", 8, 0, 0},
    {cRiverComp, L"OceanTransitionMaterial", 8, 0, 0},
    {cRiverComp, L"OceanTransitionMID", 8, 0, 0},
    {cZone, L"WaterMesh", 8, 0x2B8, 0},
    {cZone, L"OwnedWaterBodies", 16, 0x2A0, 0},
    {cZoneMesh, L"TileSize", 4, 0x5EC, 0},
    {cZoneMesh, L"ExtentInTiles", 8, 0x5F0, 0},
    {cZoneMesh, L"FarDistanceMaterial", 8, 0, 0},
    {cZoneMesh, L"FarDistanceMeshExtent", 4, 0, 0},
    {cZoneMesh, L"bUseFarMeshWithoutOcean", 0, 0, 0},
};

// the sheet component's switches: set before it gets its mesh, read back afterwards
struct FlagWant {
    const wchar_t* name;
    bool value;
    bool write;  // false: set by its function above, only read back
};
constexpr FlagWant kFlagWants[] = {
    {L"CastShadow", false, false},
    {L"bCanEverAffectNavigation", false, true},
    {L"bCastDynamicShadow", false, true},
    {L"bCastStaticShadow", false, true},
    {L"bAffectDynamicIndirectLighting", false, true},
    {L"bAffectIndirectLightingWhileHidden", false, true},
    {L"bAffectDistanceFieldLighting", false, true},
    {L"bVisibleInRayTracing", false, true},
    {L"bVisibleInReflectionCaptures", false, true},
    {L"bVisibleInRealTimeSkyCaptures", false, true},
    {L"bReceivesDecals", false, true},
    {L"bAllowCullDistanceVolume", false, true},
    {L"bRenderCustomDepth", false, true},
    {L"bHiddenInSceneCapture", true, true},
    {L"bRenderInMainPass", true, true},
    {L"bRenderInDepthPass", true, true},
    {L"bUseAsOccluder", true, true},
    {L"bNeverDistanceCull", true, true},
};
constexpr int kFlags = static_cast<int>(std::size(kFlagWants));

// the water whose look through 6.4 m has been compared (all of it at the sea's level)
constexpr const wchar_t* kKnownWater[] = {
    L"/Game/Art/Environment/Water/MIC_WP_Tamriel_Lakes", L"/Game/Art/Environment/Water/MIC_WP_Tamriel_Rivers",
    L"/Game/Art/Environment/Water/MIC_WP_Tamriel_RiverToLake", L"/Game/Art/Environment/Water/MIC_WP_SEWorld_Lakes"};
constexpr int kKnown = static_cast<int>(std::size(kKnownWater));
constexpr wchar_t kBlackPackage[] = L"/Engine/EngineDebugMaterials/BlackUnlitMaterial";

struct Field {
    uint32_t at = 0;
    uint8_t mask = 0;
};
struct Function {
    uint8_t* fn = nullptr;
    uint16_t size = 0;
    uint16_t at[7]{};
};

// ---- the state (game thread) ----
enum Why : uint8_t {
    kOk, kUnread, kKind, kOverride, kMaterial, kNoZone, kZoneBox, kParameter, kTooClear, kNoOutline, kPlace, kLower, kUnknownNear, kFailed, kWhys
};
constexpr const char* kWhyText[kWhys] = {
    "covered", "not read", "not a lake or river", "own mesh", "another water material", "no water zone", "reaches past the drawn water",
    "no usable absorption", "too clear", "no outline", "outline not flat at the surface", "lower water next to it",
    "unknown water at its level next to it", "the sheet could not be made"};
enum Off : uint8_t { kOffNone, kOffSurface, kOffWater, kOffPlayers, kOffBody, kOffKey, kOffCamera, kOffFault, kOffs };
constexpr const char* kOffText[kOffs] = {
    "", "the camera is at or under the surface", "the water is not drawn", "more than one player", "their water is hidden", "switched off", "no camera", "stopped after a failed call"};

struct Obj {
    uint8_t* p = nullptr;
    int32_t index = -1, serial = 0;
};
struct Sheet {             // where and what a sheet has to be
    const uint8_t* mesh = nullptr;
    Transform t{};
    double depth = 0;
};
struct Body {
    Obj comp, actor;
    Obj zoneMesh, zone;    // the water mesh that draws it
    int32_t slot = 0;      // its place in the zone's list when last seen
    double lo[2]{}, hi[2]{}, z = 0, top = 0;  // the water's box, its surface, the highest wave
    double own = 0;        // the depth its own water asks for
    Sheet want;
    Why why = kUnread, logged = kWhys;
    bool read = false, known = false, listed = false;
    bool oceanOdd = false;  // a river whose material for tiles shared with an ocean is not a known one
    // the sheet
    Obj cover, coverComp;
    Sheet have;
    bool shown = false;
    int row = 0;
    uint64_t rowFrame = 0;
    int fails = 0;
    uint64_t retryAt = 0;
};

struct Env {  // what the self-test replaces
    FNameFn fname = nullptr;
    PeFn pe = nullptr;
    uint8_t* objects = nullptr;
    const void* (*resolve)(const void* path) = nullptr;
    void (*free)(void*) = nullptr;
    void (*load)(const wchar_t* package) = nullptr;
    void* (*player)() = nullptr;
    bool (*gameThread)() = nullptr;
    int (*loading)() = nullptr;
    uint64_t (*ms)() = nullptr;
    bool (*water)() = nullptr;          // all four console variables are on
    const volatile uint64_t* frame = nullptr;
};

struct State {
    Env env;
    bool resolved = false, failed = false, fault = false;
    uint32_t tries = 0;
    const uint8_t* cls[kClasses]{};
    uint8_t* library[2]{};              // the default objects of the two function libraries
    Function fn[kFns];
    Field prop[kProps];
    Field flag[kFlags];
    uint32_t cameraPlace = 0;           // PlayerCameraManager.CameraCachePrivate.POV.Location
    NameId absorption, knownPackage[kKnown], knownAsset[kKnown], blackPackage, blackAsset;
    // the world
    const uint8_t* world = nullptr;
    Body body[kMaxBodies];
    int n = 0, next = 0;
    uint32_t frames = 0;
    bool dirty = false, tooMany = false, onePlayer = false;
    int loads = 0;                      // requests for the black material in this world
    uint64_t loadAt = 0;
    bool blackBad = false;
    // the camera
    double cam[3]{}, before[3]{};
    uint64_t camMs = 0, beforeMs = 0, camFrame = 0;
    bool camOk = false, beforeOk = false;
    int showsLeft = 0;
    bool inside = false;
    Off off = kOffNone;
    // the log
    bool changed = false, toLog = false;
    uint64_t changedMs = 0, loggedMs = 0;
    uint32_t loggedSum = 0;
};
State g;
std::atomic<int> g_key{0};
std::atomic<bool> g_installed{false};
bool g_tried = false;
std::atomic<int> s_bodies{0}, s_covers{0}, s_shown{0}, s_off{0}, s_why[kWhys];
std::atomic<int> s_depthMin{0}, s_depthMax{0}, s_height{0};
std::atomic<uint64_t> s_made{0}, s_removed{0}, s_shows{0}, s_hides{0};

using SendFn = void (*)(void* world);
SendFn g_send = nullptr;

// ---- guarded reads ----
template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const uint8_t* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(p + off, &v) ? v : nullptr;
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    if (obj) Rd(obj + kObjName, &n);
    return n;
}
bool ItemOf(int32_t index, uint8_t** obj, int32_t* flags, int32_t* serial)
{
    int32_t num = 0;
    uint8_t* const* chunks = nullptr;
    uint8_t* chunk = nullptr;
    if (!g.env.objects || index < 0 || !Rd(g.env.objects + kArrayNum, &num) || !Rd(g.env.objects + kArrayChunks, &chunks) || index >= num ||
        !chunks || !Rd(chunks + (index >> 16), &chunk) || !chunk)
        return false;
    const uint8_t* const item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, obj) && Rd(item + kItemFlags, flags) && Rd(item + kItemSerial, serial);
}
bool IsA(const uint8_t* obj, ClassIx cls)
{
    const uint8_t* c = Ptr(obj, kObjClass);
    for (int depth = 0; c && depth < kMaxDepth; ++depth, c = Ptr(c, kStructSuper))
        if (c == g.cls[cls]) return true;
    return false;
}
// A live object of the class: noted with its place in the object array
Obj Note(uint8_t* p, ClassIx cls)
{
    Obj o;
    int32_t index = -1, flags = 0, serial = 0;
    uint8_t* there = nullptr;
    if (!p || !Rd(p + kObjIndex, &index) || !ItemOf(index, &there, &flags, &serial) || there != p || (flags & kItemDead) || !IsA(p, cls)) return o;
    o.p = p;
    o.index = index;
    o.serial = serial;
    return o;
}
// Still the object noted: garbage collection runs between two uses, so this is asked before every use
bool Alive(const Obj& o, ClassIx cls)
{
    int32_t flags = 0, serial = 0;
    uint8_t* there = nullptr;
    return o.p && ItemOf(o.index, &there, &flags, &serial) && there == o.p && !(flags & kItemDead) && (!o.serial || serial == o.serial) && IsA(o.p, cls);
}
template <class T> bool Get(const uint8_t* obj, PropIx p, T* v) { return obj && Rd(obj + g.prop[p].at, v); }
uint8_t* GetPtr(const uint8_t* obj, PropIx p) { return Ptr(obj, g.prop[p].at); }
bool Bit(const uint8_t* obj, const Field& f, bool* v)
{
    uint8_t b = 0;
    if (!obj || !Rd(obj + f.at, &b)) return false;
    *v = (b & f.mask) != 0;
    return true;
}
bool IsBit(const uint8_t* obj, PropIx p, bool want)
{
    bool v = !want;
    return Bit(obj, g.prop[p], &v) && v == want;
}

// ---- finding everything by name ----
const uint8_t* FieldNamed(const uint8_t* st, const NameId& name, bool parents)
{
    for (int depth = 0; st && depth < kMaxDepth; ++depth, st = parents ? Ptr(st, kStructSuper) : nullptr) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 2048; ++k, f = Ptr(f, kFieldNext)) {
            NameId n;
            if (Rd(f + kFieldName, &n) && n == name) return f;
        }
    }
    return nullptr;
}
// size 0: a bool; -1: any size
bool ReadField(const uint8_t* f, int size, Field* out)
{
    int32_t at = -1, es = 0;
    if (!f || !Rd(f + kPropOffset, &at) || !Rd(f + kPropElementSize, &es) || at < 0 || at >= 0x4000) return false;
    if (size > 0 && es != size) return false;
    out->at = static_cast<uint32_t>(at);
    out->mask = 0;
    if (size) return true;
    uint8_t byteOff = 0;
    if (es < 1 || es > 8 || !Rd(f + kBoolByteOffset, &byteOff) || !Rd(f + kBoolByteMask, &out->mask) || byteOff > 7 || !out->mask) return false;
    out->at += byteOff;
    return true;
}
NameId Find(const wchar_t* text)
{
    NameId n;
    g.env.fname(&n, text, 0);  // FNAME_Find: none until something has that name
    return n;
}
const uint8_t* Resolve(const NameId& package, const NameId& asset)
{
    if (!package.valid() || !asset.valid()) return nullptr;
    SoftPath path;
    path.package = package;
    path.asset = asset;
    __try {
        return static_cast<const uint8_t*>(g.env.resolve(&path));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
bool GiveUp(const char* what, const wchar_t* name)
{
    g.failed = true;
    Log("[bedskip] %s %ls is not as in Unreal 5.3: DeepWaterBedSkip does nothing", what, name);
    return false;
}
bool FindFunction(const FnWant& w, Function* out)
{
    const NameId name = Find(w.name);
    const uint8_t* c = name.valid() ? g.cls[w.cls] : nullptr;
    uint8_t* fn = nullptr;
    for (int depth = 0; c && !fn && depth < kMaxDepth; ++depth, c = Ptr(c, kStructSuper)) {
        int guard = 0;
        for (uint8_t* f = Ptr(c, kStructChildren); f && guard < 4096 && !fn; f = Ptr(f, kFieldNextObj), ++guard)
            if (NameOf(f) == name) fn = f;
    }
    uint32_t flags = 0;
    uint8_t parms = 0xFF;
    uint16_t size = 0;
    if (!fn || !Rd(fn + kFnFlags, &flags) || !Rd(fn + kFnNumParms, &parms) || !Rd(fn + kFnParmsSize, &size) || !(flags & kFuncNative) ||
        parms != w.count || size > 0x100)
        return false;
    for (int i = 0; i < w.count; ++i) {
        Field f;
        const NameId p = Find(w.parms[i].name);
        if (!p.valid() || !ReadField(FieldNamed(fn, p, false), -1, &f)) return false;
        int32_t es = 0;
        Rd(FieldNamed(fn, p, false) + kPropElementSize, &es);
        if (es != w.parms[i].size || f.at + static_cast<uint32_t>(es) > size) return false;
        out->at[i] = static_cast<uint16_t>(f.at);
    }
    out->fn = fn;
    out->size = size;
    return true;
}
// Once, on the first frames with a player: classes, functions, properties. False = not yet, or never (g.failed).
bool ResolveAll()
{
    if (g.resolved) return true;
    if (g.failed || (g.tries++ % 64) != 0) return false;
    for (int i = 0; i < kClasses; ++i) {
        const NameId name = Find(kClassWants[i].name);
        g.cls[i] = Resolve(Find(kClassWants[i].package), name);
        if (g.cls[i] && NameOf(g.cls[i]) == name) continue;
        if (g.tries > 64 * 120) return GiveUp("the class", kClassWants[i].name);  // about two minutes with a player
        return false;
    }
    g.library[0] = const_cast<uint8_t*>(Resolve(Find(kEngine), Find(L"Default__GameplayStatics")));
    g.library[1] = const_cast<uint8_t*>(Resolve(Find(kEngine), Find(L"Default__KismetSystemLibrary")));
    if (!g.library[0] || !IsA(g.library[0], cGameplay)) return GiveUp("the function library", L"GameplayStatics");
    if (!g.library[1] || !IsA(g.library[1], cSystem)) return GiveUp("the function library", L"KismetSystemLibrary");
    for (int i = 0; i < kFns; ++i)
        if (!FindFunction(kFnWants[i], &g.fn[i])) return GiveUp("the function", kFnWants[i].name);
    for (int i = 0; i < kProps; ++i) {
        const PropWant& w = kPropWants[i];
        const NameId name = Find(w.name);
        if (!name.valid() || !ReadField(FieldNamed(g.cls[w.cls], name, true), w.size, &g.prop[i])) return GiveUp("the property", w.name);
        if ((w.pin && g.prop[i].at != w.pin) || (w.pinMask && g.prop[i].mask != w.pinMask)) return GiveUp("the place of", w.name);
    }
    for (int i = 0; i < kFlags; ++i) {
        const NameId name = Find(kFlagWants[i].name);
        if (!name.valid() || !ReadField(FieldNamed(g.cls[cMeshComp], name, true), 0, &g.flag[i])) return GiveUp("the property", kFlagWants[i].name);
    }
    // the camera's place: three structures inside each other
    const uint8_t* st = g.cls[cCamera];
    constexpr const wchar_t* kSteps[3] = {L"CameraCachePrivate", L"POV", L"Location"};
    uint32_t place = 0;
    for (int i = 0; i < 3; ++i) {
        const NameId name = Find(kSteps[i]);
        const uint8_t* const f = name.valid() ? FieldNamed(st, name, true) : nullptr;
        Field at;
        if (!ReadField(f, i == 2 ? 24 : -1, &at)) return GiveUp("the property", kSteps[i]);
        place += at.at;
        st = Ptr(f, kStructPropStruct);
    }
    g.cameraPlace = place;
    g.blackPackage = Find(kBlackPackage);
    g.blackAsset = Find(wcsrchr(kBlackPackage, L'/') + 1);
    g.resolved = true;
    Log("[bedskip] water bodies, their materials and the functions for the sheets found (%d classes, %d functions, %d properties)", kClasses, kFns,
        kProps + kFlags);
    return true;
}

// ---- calls ----
struct Parms {
    alignas(16) uint8_t bytes[0x100];
    const Function& f;
    uint64_t rest = 0;  // a whole number of 16 bytes
    explicit Parms(FnIx i) : f(g.fn[i]) { memset(bytes, 0, sizeof bytes); }
    template <class T> void Set(int i, const T& v) { memcpy(bytes + f.at[i], &v, sizeof v); }
    template <class T> T Out(int i) const
    {
        T v;
        memcpy(&v, bytes + f.at[i], sizeof v);
        return v;
    }
};
bool CallRaw(void* obj, void* fn, void* parms)
{
    __try {
        g.env.pe(obj, fn, parms);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void HideAfterFault();
bool Call(const uint8_t* obj, Parms& p)
{
    if (g.fault || !obj) return false;
    if (CallRaw(const_cast<uint8_t*>(obj), p.f.fn, p.bytes)) return true;
    g.fault = true;
    Log("[bedskip] a call into the game failed: DeepWaterBedSkip hides its sheets and does nothing more until the next start");
    HideAfterFault();
    return false;
}
bool Bounds(const uint8_t* comp, double origin[3], double extent[3])
{
    Parms p(fBounds);
    p.Set(0, comp);
    if (!Call(g.library[1], p)) return false;
    memcpy(origin, p.bytes + p.f.at[1], 24);
    memcpy(extent, p.bytes + p.f.at[2], 24);
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(origin[i]) || !std::isfinite(extent[i]) || extent[i] < 0) return false;
    return true;
}
bool ToWorld(const uint8_t* comp, Transform* t)
{
    Parms p(fToWorld);
    if (!Call(comp, p)) return false;
    *t = p.Out<Transform>(0);
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(t->place[i]) || !std::isfinite(t->scale[i])) return false;
    return true;
}
// The box in the world of a mesh drawn with this transform, from the mesh's own bounds
bool MeshBounds(const uint8_t* mesh, const Transform& t, double local[6], double origin[3], double extent[3])
{
    Parms p(fMeshBounds);
    if (!Call(mesh, p)) return false;
    memcpy(local, p.bytes + p.f.at[0], 48);
    const double x = t.rotation[0], y = t.rotation[1], z = t.rotation[2], w = t.rotation[3];
    if (!(std::fabs(x * x + y * y + z * z + w * w - 1) < 1e-3)) return false;
    const double axis[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},  // where the mesh's x, y and z point
                               {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                               {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i) {
        origin[i] = t.place[i];
        extent[i] = 0;
        for (int k = 0; k < 3; ++k) {
            origin[i] += axis[k][i] * t.scale[k] * local[k];
            extent[i] += std::fabs(axis[k][i] * t.scale[k]) * local[3 + k];
        }
        if (!std::isfinite(origin[i]) || !std::isfinite(extent[i]) || local[3 + i] < 0) return false;
    }
    return true;
}
bool SetVisible(const uint8_t* comp, bool on)
{
    Parms p(fSetVisible);
    p.Set(0, static_cast<uint8_t>(on));
    return Call(comp, p);
}
template <class T> bool Set1(const uint8_t* obj, FnIx f, T v)
{
    Parms p(f);
    p.Set(0, v);
    return Call(obj, p);
}

// ---- the rules ----
// One of the four known materials, by its asset path
bool KnownMaterial(const uint8_t* m)
{
    if (!m || !IsA(m, cMic)) return false;
    const NameId asset = NameOf(m), package = NameOf(Ptr(m, kObjOuter));
    for (int i = 0; i < kKnown; ++i) {
        if (!g.knownPackage[i].valid() || !g.knownAsset[i].valid()) {  // names exist once the asset has been loaded
            g.knownPackage[i] = Find(kKnownWater[i]);
            g.knownAsset[i] = Find(wcsrchr(kKnownWater[i], L'/') + 1);
        }
        if (g.knownAsset[i].valid() && g.knownPackage[i].valid() && asset == g.knownAsset[i] && package == g.knownPackage[i]) return true;
    }
    return false;
}
// The length in cm over which the clearest colour fades to 1/e, from the material as it is drawn now
Why Clearness(const uint8_t* material, const uint8_t* mid, double* length)
{
    if (!KnownMaterial(material)) return kMaterial;
    if (!g.absorption.valid()) g.absorption = Find(L"Absorption");  // exists once a water material has been loaded
    if (mid && (!IsA(mid, cMid) || GetPtr(mid, pParent) != material)) return kMaterial;
    Parms p(mid ? fVecMid : fVecMic);
    p.Set(0, g.absorption);
    if (!Call(mid ? mid : material, p)) return kUnread;
    float a[4];
    memcpy(a, p.bytes + p.f.at[1], sizeof a);
    for (float v : a)
        if (!std::isfinite(v) || v <= 0) return kParameter;
    *length = (std::max)(*length, static_cast<double>((std::max)({a[0], a[1], a[2]})) * a[3]);
    return kOk;
}
// The sheet's depth under the surface, 0 = too clear
double DepthFor(double length, double wave)
{
    if (!(length <= kMaxClear)) return 0;
    return (std::max)(kFloorDepth, kPerAbsorption * length) + (std::max)(wave, 0.0);
}
struct ZoneBox {
    double place[3];
    double tile;
    int32_t extent[2];
    double farExtent;  // 0 = no far mesh
};
// The water mesh is built in this box only (UWaterMeshComponent::RebuildWaterMesh); its far mesh goes on from there.
// room: from the outline to the nearest edge of that box, < 0 = the outline reaches past it (or the zone draws nothing)
double RoomInZone(const ZoneBox& zone, const double lo[2], const double hi[2], double z)
{
    if (!(zone.tile >= 1) || zone.extent[0] < 1 || zone.extent[1] < 1) return -1e9;
    const double more = zone.farExtent > 0 && std::fabs(zone.place[2] - z) <= kSameLevel ? zone.farExtent : 0;
    double room = 1e9;
    for (int i = 0; i < 2; ++i) {
        const double centre = std::floor((zone.place[i] + zone.tile * 0.5) / zone.tile) * zone.tile, half = zone.tile * zone.extent[i] + more;
        room = (std::min)({room, lo[i] - (centre - half), centre + half - hi[i]});
    }
    return room;
}

// Lab, DeepWaterBedSkipLog: the numbers behind a body's verdict, for its line in the log
#define BED_SAY(...) (void)0

// Everything about the body itself. Its place is read for every kind: it counts as a neighbour.
Why Own(Body& b)
{
    const uint8_t* const comp = b.comp.p;
    const uint8_t* const actor = b.actor.p;
    b.known = b.oceanOdd = false;
    b.want = Sheet{};
    double origin[3], extent[3];
    Transform at;
    BED_SAY(b, "the body's own box or transform");
    if (!Bounds(comp, origin, extent) || !ToWorld(comp, &at)) return kUnread;
    b.z = at.place[2];
    b.top = origin[2] + extent[2];
    for (int i = 0; i < 2; ++i) {
        b.lo[i] = origin[i] - extent[i];
        b.hi[i] = origin[i] + extent[i];
    }
    const bool river = IsA(actor, cRiver);
    BED_SAY(b, "class %s", NameText(Ptr(actor, kObjClass)).s);
    if ((!river && !IsA(actor, cLake)) || (river && !IsA(comp, cRiverComp))) return kKind;
    if (GetPtr(comp, pOverride)) return kOverride;
    double length = 0;
    const uint8_t* const water = GetPtr(comp, pWaterMaterial);
    const uint8_t* const toLake = river ? GetPtr(comp, pLakeMat) : nullptr;
    const uint8_t* const toOcean = river ? GetPtr(comp, pOceanMat) : nullptr;
    Why why = Clearness(water, GetPtr(comp, pWaterMid), &length);
    BED_SAY(b, "water %s (%s), fades over %.0f cm", NameText(water).s, kWhyText[why], length);
    if (why == kOk && toLake) {
        why = Clearness(toLake, GetPtr(comp, pLakeMid), &length);
        BED_SAY(b, "water %s, where it meets a lake %s (%s), fades over %.0f cm", NameText(water).s, NameText(toLake).s, kWhyText[why], length);
    }
    if (why != kOk) return why;
    // The engine draws it on the tiles a river shares with an ocean only (WaterQuadTree.cpp), and the game's worlds have none.
    b.oceanOdd = toOcean && Clearness(toOcean, GetPtr(comp, pOceanMid), &length) != kOk;
    Parms wave(fWave);
    if (!Call(comp, wave)) return kUnread;
    const double height = wave.Out<float>(0);
    BED_SAY(b, "water %s, to a lake %s, to an ocean %s, fades over %.0f cm, waves %.0f cm", NameText(water).s, NameText(toLake).s, NameText(toOcean).s, length, height);
    if (!(height >= -kMaxWave && height <= kMaxWave)) return kParameter;
    b.top = (std::max)(b.top, b.z + (std::max)(height, 0.0));
    b.own = DepthFor(length, height);
    if (b.own <= 0) return kTooClear;
    b.known = true;

    // the zone that draws it: a soft pointer, whose first half is the object's index and serial number
    int32_t weak[2]{};
    uint8_t* zone = nullptr;
    int32_t flags = 0, serial = 0;
    BED_SAY(b, "the zone's pointer does not resolve");
    if (!Get(comp, pZoneOf, &weak) || !weak[1] || !ItemOf(weak[0], &zone, &flags, &serial) || serial != weak[1]) return kNoZone;
    BED_SAY(b, "zone %s has no water mesh or is on its way out", NameText(zone).s);
    b.zone = Note(zone, cZone);
    b.zoneMesh = Note(GetPtr(b.zone.p, pZoneMesh), cZoneMesh);
    if (!b.zone.p || !b.zoneMesh.p) return kNoZone;
    ZoneBox box{};
    Transform zoneAt;
    float tile = 0, farExtent = 0;
    if (!ToWorld(b.zoneMesh.p, &zoneAt) || !Get(b.zoneMesh.p, pTile, &tile) || !Get(b.zoneMesh.p, pExtent, &box.extent) ||
        !Get(b.zoneMesh.p, pFarExtent, &farExtent))
        return kUnread;
    memcpy(box.place, zoneAt.place, sizeof box.place);
    box.tile = tile;
    if (GetPtr(b.zoneMesh.p, pFarMaterial) && IsBit(b.zoneMesh.p, pFarAlone, true) && farExtent > 0) box.farExtent = farExtent;

    // the outline
    const uint8_t* const info = GetPtr(actor, pInfoMesh);
    const uint8_t* const mesh = info && IsA(info, cMeshComp) ? GetPtr(info, pMesh) : nullptr;
    BED_SAY(b, "outline component %s, mesh %s", NameText(info).s, NameText(mesh).s);
    if (!mesh || !IsA(mesh, cMesh)) return kNoOutline;
    double local[6], meshOrigin[3], meshExtent[3];
    Transform place;
    if (!ToWorld(info, &place) || !MeshBounds(mesh, place, local, meshOrigin, meshExtent)) return kUnread;
    BED_SAY(b, "outline in its mesh z %.1f +- %.1f cm, in the world z %.1f +- %.1f cm; its component at z %.1f, scale %.3f; the water at z %.1f", local[2], local[5],
            meshOrigin[2], meshExtent[2], place.place[2], place.scale[2], b.z);
    if (meshExtent[2] > kFlat || std::fabs(meshOrigin[2] - b.z) > kFlat || std::fabs(place.place[2] - b.z) > 1 || !(place.scale[2] > 0)) return kPlace;
    double lo[2], hi[2];
    for (int i = 0; i < 2; ++i) {
        lo[i] = meshOrigin[i] - meshExtent[i];
        hi[i] = meshOrigin[i] + meshExtent[i];
        b.lo[i] = (std::min)(b.lo[i], lo[i]);
        b.hi[i] = (std::max)(b.hi[i], hi[i]);
    }
    const double room = RoomInZone(box, lo, hi, b.z);
    BED_SAY(b, "outline x %.0f to %.0f, y %.0f to %.0f m; zone at %.0f, %.0f, z %.0f m, %d x %d tiles of %.0f m to each side%s; %.1f m of room", lo[0] / 100, hi[0] / 100,
            lo[1] / 100, hi[1] / 100, box.place[0] / 100, box.place[1] / 100, box.place[2] / 100, box.extent[0], box.extent[1], box.tile / 100,
            box.farExtent > 0 ? ", far mesh" : "", room / 100);
    bool inside = room >= 0;
    if (!inside) return kZoneBox;
    b.want.mesh = mesh;
    b.want.t = place;
    return kOk;
}
// The rule about other water within 100 m: none lower, none unknown at the same level; the depth is the largest asked for
Why Neighbours(const Body* all, int n, int me, double* depth, int* who)
{
    const Body& b = all[me];
    *depth = b.own;
    for (int i = 0; i < n; ++i) {
        const Body& o = all[i];
        if (i == me || !o.listed || !o.read) continue;
        *who = i;
        if (b.oceanOdd && o.why == kKind) return kUnknownNear;  // an ocean: its shared tiles have a material nobody compared
        if (o.lo[0] > b.hi[0] + kNear || o.hi[0] < b.lo[0] - kNear || o.lo[1] > b.hi[1] + kNear || o.hi[1] < b.lo[1] - kNear) continue;
        if (o.z < b.z - kSameLevel) return kLower;
        if (o.known) *depth = (std::max)(*depth, o.own);
        else if (o.z <= b.z + kSameLevel) return kUnknownNear;
    }
    return kOk;
}
bool SameSheet(const Sheet& a, const Sheet& b)
{
    if (a.mesh != b.mesh || std::fabs(a.depth - b.depth) > 1) return false;
    for (int i = 0; i < 4; ++i)
        if (std::fabs(a.t.rotation[i] - b.t.rotation[i]) > 1e-6 || (i < 3 && (std::fabs(a.t.place[i] - b.t.place[i]) > 1 || std::fabs(a.t.scale[i] - b.t.scale[i]) > 1e-4)))
            return false;
    return true;
}

// Is the body in its zone's list, from which the water mesh is built? The game takes a body out in the frame its component is
// unregistered. A level that leaves is unregistered over several frames, our sheet last (it was added last): without this the
// sheet would lie there black after its water has gone.
bool InZone(Body& b)
{
    struct { const int32_t (*data)[2]; int32_t num, max; } list{};  // TArray<TWeakObjectPtr>
    uint8_t* there = nullptr;
    int32_t flags = 0, serial = 0, weak[2]{};
    if (!Get(b.zone.p, pZoneBodies, &list) || !list.data || list.num < 1 || list.num > 4096 || !ItemOf(b.comp.index, &there, &flags, &serial)) return false;
    const auto at = [&](int32_t i) { return Rd(list.data + i, &weak) && weak[0] == b.comp.index && weak[1] == serial; };
    if (b.slot < list.num && at(b.slot)) return true;
    for (int32_t i = 0; i < list.num; ++i)
        if (at(i)) {
            b.slot = i;
            return true;
        }
    return false;
}

// ---- the sheets ----
// Ours and still there: the actor, its component, the mesh we gave it, its owner (or none, once its water has gone)
bool CoverAlive(const Body& b)
{
    if (!b.cover.p || !Alive(b.cover, cMeshActor) || !Alive(b.coverComp, cMeshComp)) return false;
    if (GetPtr(b.cover.p, pMeshActorComp) != b.coverComp.p || GetPtr(b.coverComp.p, pMesh) != b.have.mesh) return false;
    const uint8_t* const owner = GetPtr(b.cover.p, pOwner);
    return !owner || owner == b.actor.p;
}
// Nobody looks after the sheets from here on, and one that stays drawn would be a black floor for a diver: one last try for each.
void HideAfterFault()
{
    for (int i = 0; i < g.n; ++i) {
        Body& b = g.body[i];
        b.shown = false;
        if (!b.cover.p || !CoverAlive(b)) continue;
        Parms p(fSetVisible);  // all zero: not visible
        CallRaw(b.coverComp.p, p.f.fn, p.bytes);
    }
    s_shown = 0;
    s_off = kOffFault;
}
void Hide(Body& b, Off why)
{
    b.row = 0;
    if (!b.shown) return;
    b.shown = false;
    SetVisible(b.coverComp.p, false);
    s_hides.fetch_add(1, std::memory_order_relaxed);
    g.off = why;
    g.changed = true;
}
void Forget(Body& b)
{
    if (b.cover.p) g.changed = true;
    b.cover = b.coverComp = Obj{};
    b.have = Sheet{};
    b.shown = false;
    b.row = 0;
}
void Remove(Body& b, Off why)
{
    if (CoverAlive(b)) {
        Hide(b, why);
        Parms p(fDestroy);
        Call(b.cover.p, p);
        s_removed.fetch_add(1, std::memory_order_relaxed);
    }
    Forget(b);
}
// The engine's black material: in memory in the game; asked for when it is not. Never kept: a sheet holds it while it needs it.
const uint8_t* Black()
{
    if (g.blackBad) return nullptr;
    if (!g.blackPackage.valid()) g.blackPackage = Find(kBlackPackage);
    if (!g.blackAsset.valid()) g.blackAsset = Find(wcsrchr(kBlackPackage, L'/') + 1);
    const uint8_t* const m = Resolve(g.blackPackage, g.blackAsset);
    if (!m) {
        const uint64_t now = g.env.ms();
        if (g.loads >= kMaxFails || now < g.loadAt) return nullptr;
        ++g.loads;
        g.loadAt = now + kRetryMs;
        if (g.env.load) g.env.load(kBlackPackage);
        return nullptr;
    }
    uint8_t blend = 0xFF, shading = 0xFF;
    if (IsA(m, cMaterial) && Get(m, pBlend, &blend) && Get(m, pShading, &shading) && blend == 0 && shading == 0 && IsBit(m, pTwoSided, false)) return m;
    g.blackBad = true;
    Log("[bedskip] the engine's black material is not opaque, unlit and one-sided (%d, %d): no sheets in this world", blend, shading);
    return nullptr;
}
bool Near(const Transform& a, const Transform& b)
{
    double turn = 0;
    for (int i = 0; i < 4; ++i) turn += a.rotation[i] * b.rotation[i];
    if (std::fabs(turn) < 0.999999) return false;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(a.place[i] - b.place[i]) > 1 || std::fabs(a.scale[i] - b.scale[i]) > 1e-3 * (std::max)(1.0, std::fabs(b.scale[i]))) return false;
    return true;
}
void OrFlags(uint8_t* obj, uint32_t bits)
{
    __try {
        _InterlockedOr(reinterpret_cast<volatile long*>(obj + kObjFlags), static_cast<long>(bits));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
bool WriteBit(uint8_t* obj, const Field& f, bool on)
{
    __try {
        uint8_t& b = obj[f.at];
        b = static_cast<uint8_t>(on ? b | f.mask : b & ~f.mask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Dresses a fresh actor; nullptr = as it has to be (still hidden), else what is wrong
const char* Dress(const Body& b, uint8_t* actor, uint8_t* comp, const uint8_t* black, const Transform& where)
{
    if (!SetVisible(comp, false)) return "hiding it";
    OrFlags(actor, kRfTransient);
    OrFlags(comp, kRfTransient);
    if (Ptr(actor, kObjOuter) != Ptr(b.actor.p, kObjOuter)) return "it is not in its water's level";
    if (!Set1(comp, fSetMobility, uint8_t{2}) || !Set1(actor, fActorCollision, uint8_t{0}) || !Set1(comp, fSetCollision, uint8_t{0}) ||
        !Set1(comp, fSetOverlap, uint8_t{0}) || !Set1(comp, fSetShadow, uint8_t{0}) || !WriteBit(actor, g.prop[pDamage], false))
        return "a setting";
    for (int i = 0; i < kFlags; ++i)
        if (kFlagWants[i].write && !WriteBit(comp, g.flag[i], kFlagWants[i].value)) return "a setting";
    Parms mesh(fSetMesh);
    mesh.Set(0, b.want.mesh);
    if (!Call(comp, mesh) || GetPtr(comp, pMesh) != b.want.mesh) return "its mesh";
    Parms count(fNumMaterials);
    if (!Call(comp, count)) return "its materials";
    const int32_t slots = count.Out<int32_t>(0);
    if (slots < 1 || slots > 16) return "its materials";
    for (int32_t i = 0; i < slots; ++i) {
        Parms set(fSetMaterial), get(fGetMaterial);
        set.Set(0, i);
        set.Set(1, black);
        get.Set(0, i);
        if (!Call(comp, set) || !Call(comp, get) || get.Out<const uint8_t*>(1) != black) return "its material";
    }
    for (int i = 0; i < kFlags; ++i) {
        bool v = !kFlagWants[i].value;
        if (!Bit(comp, g.flag[i], &v) || v != kFlagWants[i].value) return "a setting did not stay";
    }
    Parms collision(fGetCollision);
    if (!Call(comp, collision) || collision.Out<uint8_t>(0) != 0) return "its collision";
    Transform now;
    if (!ToWorld(comp, &now) || !Near(now, where)) return "its place";
    if (!IsBit(comp, pVisible, false)) return "it is not hidden";
    return nullptr;
}
// false: nothing was tried
bool Make(Body& b, const uint8_t* black)
{
    if (!Alive(b.comp, cBodyComp) || !Alive(b.zone, cZone) || !InZone(b)) return false;  // on its way out, or not drawn yet
    // The outline was noted when the body was last checked, frames ago; only its component keeps it in memory. Another one now:
    // looked at again when it is the body's turn.
    if (GetPtr(GetPtr(b.actor.p, pInfoMesh), pMesh) != b.want.mesh) return false;
    bool ruled = b.want.depth >= kFloorDepth;  // never a sheet above the tested depth, whatever the state says
    if (!ruled) return false;
    Transform where = b.want.t;
    where.place[2] -= b.want.depth;
    Parms begin(fBegin);
    begin.Set(0, b.actor.p);
    begin.Set(1, g.cls[cMeshActor]);
    begin.Set(2, where);
    begin.Set(3, uint8_t{1});  // AlwaysSpawn
    begin.Set(4, b.actor.p);
    begin.Set(5, uint8_t{1});  // MultiplyWithRoot
    uint8_t* const actor = Call(g.library[0], begin) ? begin.Out<uint8_t*>(6) : nullptr;
    const char* wrong = "the engine made none";
    if (actor) {
        Parms finish(fFinish);
        finish.Set(0, actor);
        finish.Set(1, where);
        finish.Set(2, uint8_t{1});
        const bool finished = Call(g.library[0], finish);
        b.cover = Note(actor, cMeshActor);
        b.coverComp = Note(GetPtr(actor, pMeshActorComp), cMeshComp);
        if (b.cover.p && b.coverComp.p) {
            b.have = b.want;
            wrong = finished ? Dress(b, actor, b.coverComp.p, black, where) : "finishing it";
        } else wrong = "it has no mesh component";
        if (wrong && !g.fault) {
            Parms destroy(fDestroy);
            Call(actor, destroy);
        }
    }
    if (!wrong) {
        s_made.fetch_add(1, std::memory_order_relaxed);
        g.changed = true;
        return true;
    }
    Forget(b);
    ++b.fails;
    b.retryAt = g.env.ms() + kRetryMs;
    Log("[bedskip] sheet for the water at %.0f, %.0f not made (%s), try %d of %d", (b.lo[0] + b.hi[0]) / 2 / 1.428571, -(b.lo[1] + b.hi[1]) / 2 / 1.428571, wrong,
        b.fails, kMaxFails);
    return true;
}

// ---- frame end ----
void Drop(int i)
{
    g.body[i] = g.body[--g.n];
    g.body[g.n] = Body{};
    g.dirty = g.changed = true;
}
// Every water body in the world's visible levels; the ones that went are dropped with what is left of their sheet
void Poll(uint8_t* player)
{
    for (int i = g.n - 1; i >= 0; --i) {
        Body& b = g.body[i];
        if (Alive(b.comp, cBodyComp) && Alive(b.actor, cBody)) continue;
        Remove(b, kOffBody);
        Drop(i);
    }
    Parms players(fPlayers);
    players.Set(0, player);
    g.onePlayer = Call(g.library[0], players) && players.Out<int32_t>(1) == 1;
    Parms p(fGetAll);
    p.Set(0, player);
    p.Set(1, g.cls[cBody]);
    if (!Call(g.library[0], p)) return;
    const ActorArray list = p.Out<ActorArray>(2);
    static uint8_t* actors[1024];
    int count = 0;
    for (int32_t i = 0; list.data && i < list.num && count < 1024; ++i)
        if (uint8_t* a = nullptr; Rd(list.data + i, &a) && a) actors[count++] = a;
    if (list.data) g.env.free(list.data);
    bool was[kMaxBodies];
    for (int i = 0; i < g.n; ++i) {
        was[i] = g.body[i].listed;
        g.body[i].listed = false;
    }
    const int before = g.n;
    for (int k = 0; k < count; ++k) {
        const Obj actor = Note(actors[k], cBody);
        const Obj comp = Note(GetPtr(actor.p, pBodyComp), cBodyComp);
        if (!actor.p || !comp.p) continue;
        int i = 0;
        while (i < g.n && g.body[i].comp.p != comp.p) ++i;
        if (i == g.n) {
            if (g.n >= kMaxBodies) {
                if (!g.tooMany) Log("[bedskip] more than %d water bodies: all of it stays as the game draws it", kMaxBodies);
                g.dirty |= !g.tooMany;
                g.tooMany = true;  // the neighbours' rule needs to know them all
                continue;
            }
            ++g.n;
            g.body[i] = Body{};
            g.body[i].comp = comp;
            g.body[i].actor = actor;
            g.dirty = true;
        }
        g.body[i].listed = true;
    }
    for (int i = 0; i < before; ++i) g.dirty |= was[i] != g.body[i].listed;
}
void Evaluate(Body& b)
{
    const Body old = b;
    if (!Alive(b.comp, cBodyComp) || !Alive(b.actor, cBody)) return;  // the next poll drops it
    b.why = Own(b);
    b.read = true;
    if (!old.read || old.known != b.known || old.own != b.own || old.z != b.z || memcmp(old.lo, b.lo, sizeof b.lo) || memcmp(old.hi, b.hi, sizeof b.hi)) g.dirty = true;
}
bool Unread()
{
    for (int i = 0; i < g.n; ++i)
        if (g.body[i].listed && !g.body[i].read) return true;
    return false;
}
// The neighbours' rule, and whether the sheet there is still what is wanted
void Decide(Body& b, int i)
{
    if (!b.listed) return;  // its level is out of the world: looked at again when it is back
    if (!b.read || b.why != kOk) {
        if (b.cover.p) Remove(b, kOffBody);
        return;
    }
    double depth = 0;
    int who = i;
    const Why near_ = g.tooMany ? kUnknownNear : Neighbours(g.body, g.n, i, &depth, &who);
    b.want.depth = depth;
    if (near_ != kOk) {
        b.why = near_;
        BED_SAY(b, "the other water at %.0f, %.0f, z %.0f (%s), this one at z %.0f", (g.body[who].lo[0] + g.body[who].hi[0]) / 2 / 1.428571,
                -(g.body[who].lo[1] + g.body[who].hi[1]) / 2 / 1.428571, g.body[who].z, kWhyText[g.body[who].why], b.z);
        if (b.cover.p) Remove(b, kOffBody);
        return;
    }
    if (b.cover.p && !CoverAlive(b)) {  // somebody destroyed it, or it left with its level
        Forget(b);
        ++b.fails;
        b.retryAt = g.env.ms() + kRetryMs;
    }
    if (b.cover.p && !SameSheet(b.want, b.have)) Remove(b, kOffBody);
}
// Counts for the statistics after every change; the line once it has been quiet for half a second, at most one in two seconds
void Report(bool on)
{
    const uint64_t now = g.env.ms();
    if (g.changed) {
        g.changed = false;
        g.toLog = true;
        g.changedMs = now;
    } else if (!g.toLog || now - g.changedMs < 500 || (g.loggedMs && now - g.loggedMs < 2000)) return;
    int why[kWhys]{}, covers = 0, shown = 0;
    double lo = 1e9, hi = -1e9;
    for (int i = 0; i < g.n; ++i) {
        const Body& b = g.body[i];
        if (!b.listed) continue;
        const Why w = b.why == kOk && !b.cover.p && b.fails >= kMaxFails ? kFailed : b.why;
        ++why[w];
        if (!b.cover.p) continue;
        ++covers;
        shown += b.shown;
        lo = (std::min)(lo, b.have.depth);
        hi = (std::max)(hi, b.have.depth);
    }
    int bodies = 0;
    uint32_t sum = 17;
    for (int i = 0; i < kWhys; ++i) {
        s_why[i].store(why[i], std::memory_order_relaxed);
        bodies += why[i];
        sum = sum * 31 + static_cast<uint32_t>(why[i]);
    }
    s_bodies = bodies;
    s_covers = covers;
    s_shown = shown;
    s_off = shown == covers ? kOffNone : g.off;
    s_depthMin = covers ? static_cast<int>(lo) : 0;
    s_depthMax = covers ? static_cast<int>(hi) : 0;
    if (g.changedMs == now) return;
    g.toLog = false;
    sum = sum * 31 + static_cast<uint32_t>(covers * 1000 + on);
    if (sum == g.loggedSum) return;
    g.loggedSum = sum;
    g.loggedMs = now;
    if (!on) Log("[bedskip] off: %d sheets left", covers);
    else
        Log("[bedskip] %d water bodies: %d sheets %.1f to %.1f m deep, %d drawn%s%s", bodies, covers, covers ? lo / 100 : 0.0, covers ? hi / 100 : 0.0, shown,
            shown < covers && g.off ? ", the others not: " : "", shown < covers ? kOffText[g.off] : "");
}

void FrameEnd()
{
    const bool on = g_key.load(std::memory_order_relaxed) != 0;
    if ((!on && !g.n && !g.changed && !g.toLog) || g.fault || g.failed || !g.env.gameThread()) return;
    if (!on) {  // the way back: everything hidden at once, then removed a few a frame
        int left = 8;
        for (int i = 0; i < g.n; ++i)
            if (g.body[i].cover.p && CoverAlive(g.body[i])) Hide(g.body[i], kOffKey);
        for (int i = g.n - 1; i >= 0 && left; --i) {
            left -= g.body[i].cover.p != nullptr;
            Remove(g.body[i], kOffKey);
            Drop(i);
        }
        if (!g.n) Report(false);
        return;
    }
    uint8_t* const player = static_cast<uint8_t*>(g.env.player());
    if (!player || !ResolveAll()) return;
    const uint8_t* const world = Ptr(Ptr(player, kObjOuter), kObjOuter);
    if (!world) return;
    if (world != g.world) {  // the old bodies die with their world; the new one starts with fresh tries
        g.world = world;
        g.frames = 0;
        g.loads = 0;
        g.blackBad = g.tooMany = false;
        for (int i = 0; i < g.n; ++i) g.body[i].fails = 0;
    }
    if (g.frames++ % kPollEvery == 0) Poll(player);
    // new ones first, else one a frame in turn
    int fresh = 0;
    for (int i = 0; i < g.n && fresh < kEvalNew; ++i)
        if (g.body[i].listed && !g.body[i].read) {
            Evaluate(g.body[i]);
            if (g.body[i].read) ++fresh;
        }
    if (!fresh && g.n) {
        g.next = (g.next + 1) % g.n;
        Body& b = g.body[g.next];
        if (b.listed) {
            Evaluate(b);
            if (!g.dirty) Decide(b, g.next);
        }
    }
    if (g.fault) return;
    const bool waiting = Unread();
    if (g.dirty && !waiting) {
        g.dirty = false;
        for (int i = 0; i < g.n; ++i) {
            Body& b = g.body[i];
            if (b.why == kLower || b.why == kUnknownNear) b.why = kOk;  // the neighbours' verdict is made new
            Decide(b, i);
        }
        g.changed = true;
    }
    if (!waiting && !g.dirty) {
        int make = g.env.loading() == 1 ? 8 : 1;
        const uint64_t now = g.env.ms();
        const uint8_t* black = nullptr;
        for (int i = 0; i < g.n && make && !g.fault; ++i) {
            Body& b = g.body[i];
            if (!b.listed || b.cover.p || b.why != kOk || b.fails >= kMaxFails || now < b.retryAt || !Alive(b.actor, cBody)) continue;
            if (!black) black = Black();
            if (!black) break;
            make -= Make(b, black);
        }
    }
    Report(true);
}

// ---- the draw ----
bool BodyVisible(const Body& b)
{
    return IsBit(b.comp.p, pVisible, true) && IsBit(b.comp.p, pHiddenInGame, false) && IsBit(b.actor.p, pActorHidden, false) &&
           Alive(b.zone, cZone) && Alive(b.zoneMesh, cZoneMesh) && IsBit(b.zoneMesh.p, pVisible, true) && IsBit(b.zoneMesh.p, pHiddenInGame, false) &&
           IsBit(b.zone.p, pActorHidden, false);
}
double FarFrom(const Body& b, const double cam[3])
{
    double d = std::fabs(cam[2] - b.z);
    for (int i = 0; i < 2; ++i) d = (std::max)(d, (std::max)(b.lo[i] - cam[i], cam[i] - b.hi[i]));
    return d;
}
void Draw(const void* world)
{
    if (!g.n || g.inside || g.fault || !g.env.gameThread() || world != g.world) return;
    bool any = false;
    for (int i = 0; i < g.n && !any; ++i) any = g.body[i].cover.p != nullptr;
    if (!any) return;
    g.inside = true;
    const uint64_t frame = *g.env.frame, ms = g.env.ms();
    if (frame != g.camFrame) {  // the last camera of the frame before
        memcpy(g.before, g.cam, sizeof g.cam);
        g.beforeMs = g.camMs;
        g.beforeOk = g.camOk;
        g.camFrame = frame;
        g.showsLeft = kShowPerFrame;
    }
    const uint8_t* const player = static_cast<const uint8_t*>(g.env.player());
    const uint8_t* const manager = GetPtr(player, pCamera);
    g.camOk = manager && Rd(manager + g.cameraPlace, &g.cam) && std::isfinite(g.cam[0]) && std::isfinite(g.cam[1]) && std::isfinite(g.cam[2]);
    g.camMs = ms;
    double lead = 0;
    if (g.camOk && g.beforeOk && ms - g.beforeMs <= kSpeedGapMs) {
        const double dx = g.cam[0] - g.before[0], dy = g.cam[1] - g.before[1], dz = g.cam[2] - g.before[2];
        if (dz < 0 && std::sqrt(dx * dx + dy * dy + dz * dz) <= kMaxLead) lead = (std::min)(-dz * kLeadFrames, kMaxLead);
    }
    const bool water = g.env.water();
    const Off all = !g_key.load(std::memory_order_relaxed) ? kOffKey : !g.camOk ? kOffCamera : !water ? kOffWater : !g.onePlayer ? kOffPlayers : kOffNone;
    double lowest = 1e9;
    for (int i = 0; i < g.n && !g.fault; ++i) {
        Body& b = g.body[i];
        if (!b.cover.p || !CoverAlive(b)) continue;
        if (all != kOffKey && g.camOk && FarFrom(b, g.cam) > kFarCamera) continue;  // a menu's camera: nothing of this is seen
        Off off = all;
        if (off == kOffNone && (!b.listed || b.why != kOk || !Alive(b.comp, cBodyComp) || !Alive(b.actor, cBody) || !BodyVisible(b) || !InZone(b))) off = kOffBody;
        const double height = g.cam[2] - b.top;
        if (g.camOk) lowest = (std::min)(lowest, height);
        if (off == kOffNone && !(height >= kHideHeight + lead)) off = kOffSurface;
        if (off != kOffNone) {
            Hide(b, off);
            continue;
        }
        if (!(height > kShowHeight + lead)) {
            b.row = 0;
            continue;
        }
        if (b.shown) continue;
        if (!b.row || b.rowFrame != frame) {
            b.rowFrame = frame;
            ++b.row;
        }
        if (b.row < kShowRow || !g.showsLeft) continue;
        --g.showsLeft;
        if (!SetVisible(b.coverComp.p, true)) continue;
        b.shown = true;
        s_shows.fetch_add(1, std::memory_order_relaxed);
        g.changed = true;
    }
    if (lowest < 1e8) s_height.store(static_cast<int>(lowest), std::memory_order_relaxed);
    g.inside = false;
}


void SendHook(void* world)
{
    Draw(world);
    g_send(world);
}

// ---- the game's side of Env ----
HeldCvar g_vars[] = {  // only read
    {L"r.Water.Enabled", "bedskip", 1, false, true},
    {L"r.Water.WaterMesh.Enabled", "bedskip", 1, false, true},
    {L"r.Water.WaterMesh.EnableRendering", "bedskip", 1, false, true},
    {L"r.Water.SingleLayer", "bedskip", 1, false, true},
};
bool WaterDrawn()
{
    __try {
        for (HeldCvar& v : g_vars) {
            if (!v.c) {
                void** const slot = SeparableSkinConsoleManager();
                if (!v.Find(slot ? *slot : nullptr)) return false;
            }
            if (v.Value() == 0) return false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
SoftLoadApi g_api{};
void LoadPackage(const wchar_t* package)
{
    const int32_t num = static_cast<int32_t>(wcslen(package)) + 1;
    const FStr name{package, num, num};
    uint64_t none[2] = {0, 0};  // no delegate
    __try {
        reinterpret_cast<int32_t (*)(const void*, void*, int32_t, uint32_t, int32_t)>(g_api.loadAsync)(&name, none, 0, 0, -1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
bool Fail(const char* why)
{
    Log("[bedskip] not installed: %s", why);
    return false;
}
// The entry's 5 bytes lie inside one aligned qword: written in one step, at any time.
bool Detour(uint8_t* fn, uint8_t* chain)
{
    uint8_t* const region = AllocNearGame(64);
    if (!region) return Fail("no free memory near the game's code");
    const uint8_t jump[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const back = chain ? chain : fn + sizeof kPrologue;
    const size_t moved = chain ? 0 : sizeof kPrologue;
    memcpy(region, kPrologue, moved);
    memcpy(region + moved, jump, sizeof jump);
    memcpy(region + moved + sizeof jump, &back, sizeof back);
    void* const hook = reinterpret_cast<void*>(&SendHook);
    memcpy(region + 32, jump, sizeof jump);
    memcpy(region + 38, &hook, sizeof hook);
    DWORD old;
    VirtualProtect(region, 64, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 64);
    g_send = reinterpret_cast<SendFn>(region);
    const int64_t rel = (region + 32) - (fn + 5);
    const uintptr_t at = reinterpret_cast<uintptr_t>(fn);
    if (rel != static_cast<int32_t>(rel) || (at & 7) + 5 > 8) return Fail("the function's entry can not be written in one step");
    uint8_t entry[5] = {0xE9};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(entry + 1, &rel32, sizeof rel32);
    auto* const word = reinterpret_cast<volatile LONG64*>(at & ~uintptr_t{7});
    if (!CodeSiteProtect(const_cast<LONG64*>(word), 8, &old)) return Fail("the game's code can not be written");
    const LONG64 was = *word;
    LONG64 now = was;
    memcpy(reinterpret_cast<uint8_t*>(&now) + (at & 7), entry, sizeof entry);
    const bool ok = InterlockedCompareExchange64(word, now, was) == was;
    VirtualProtect(const_cast<LONG64*>(word), 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), const_cast<LONG64*>(word), 8);
    if (ok) RecordOwnWrite(fn, sizeof entry);
    return ok || Fail("the game's code changed while it was written");
}
bool Install()
{
    g_tried = true;
    const GameModule& game = Game();
    if (!NpcPacingCapHooked()) return Fail("it needs NpcCreationPacing, on when the game starts");
    uint8_t* chain = nullptr;
    uint8_t* const send = DeepWaterBedFind(game, &chain);
    if (!send) return Fail("UWorld::SendAllEndOfFrameUpdates not found (byte pattern; another game version?)");
    Env e;
    e.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    e.pe = reinterpret_cast<PeFn>(FindProcessEvent());
    e.objects = FindObjectArrayFromDtor();
    e.frame = FindGFrameCounter();
    if (!e.fname || !e.pe || !e.objects || !e.frame)
        return Fail(!e.fname ? "FName's constructor not found" : !e.pe ? "UObject::ProcessEvent not found" : !e.objects ? "GUObjectArray not found" : "the frame counter not found");
    if (!FindSoftLoadApi(game, &g_api)) return Fail("the engine's object look-up not found");
    if (!SeparableSkinConsoleManager()) return Fail("the console variables not found");
    e.resolve = reinterpret_cast<const void* (*)(const void*)>(g_api.resolve);
    e.free = reinterpret_cast<void (*)(void*)>(g_api.free);
    e.load = &LoadPackage;
    e.player = &NpcPacingPlayerController;
    e.gameThread = &NpcPacingOnGameThread;
    e.loading = &LoadingScreenNow;
    e.ms = [] { return static_cast<uint64_t>(GetTickCount64()); };
    e.water = &WaterDrawn;
    g.env = e;
    if (!Detour(send, chain)) return false;
    g_installed.store(true, std::memory_order_release);
    Log("[bedskip] installed: UWorld::SendAllEndOfFrameUpdates exe+0x%llX%s", static_cast<unsigned long long>(send - game.base), chain ? " (behind another hook of ours)" : "");
    return true;
}

}  // namespace

// The function whose entry is hooked, or null. chain: where its first instruction already jumps to (lab: PostSplit's timer).
uint8_t* DeepWaterBedFind(const GameModule& game, uint8_t** chain)
{
    *chain = nullptr;
    const auto hits = FindAll(game.text, ParsePattern(kSendUpdates));
    if (hits.size() == 1) return hits[0];
    return nullptr;
}

// Monitor thread, once per second. Installed at the first call with the key on, then live.
void SetDeepWaterBed(int key)
{
    if (key && !g_tried) OPF_INSTALL("DeepWaterBedSkip", Install());
    const int now = key != 0 && g_installed.load(std::memory_order_acquire) ? 1 : 0;
    if (g_key.exchange(now) != now && g_installed.load()) Log("[bedskip] DeepWaterBedSkip=%d", now);
}

// Game thread, every frame, between two frames (NpcCreationPacing's cap hook)
void DeepWaterBedFrameEnd()
{
    if (!g_installed.load(std::memory_order_acquire)) return;
    FrameEnd();
}

void LogDeepWaterBedStats()
{
    if (!g_installed.load() || !g_key.load()) return;
    const int covers = s_covers, shown = s_shown, off = s_off, height = s_height;
    char stock[256] = "";
    int at = 0;
    for (int i = 1; i < kWhys && at < 200; ++i)
        if (const int n = s_why[i]) at += snprintf(stock + at, sizeof stock - at, "%s%d %s", at ? ", " : "", n, kWhyText[i]);
    Log("[bedskip] in effect: %d of %d water bodies have a sheet (%.1f to %.1f m deep), %d drawn%s%s; camera %.1f m above the lowest checked; left alone: %s; "
        "made %llu, removed %llu, shown %llu, hidden %llu times",
        covers, s_bodies.load(), s_depthMin / 100.0, s_depthMax / 100.0, shown, shown < covers && off ? ", the others not: " : "", shown < covers ? kOffText[off] : "",
        height / 100.0, stock[0] ? stock : "none", static_cast<unsigned long long>(s_made.load()), static_cast<unsigned long long>(s_removed.load()),
        static_cast<unsigned long long>(s_shows.load()), static_cast<unsigned long long>(s_hides.load()));
}

// ---- self-test ----
void DeepWaterBedTestSetup(const DeepWaterBedTestEnv* t)
{
    g = State{};
    g_key = 0;
    g_installed = false;
    s_made = s_removed = s_shows = s_hides = 0;
    if (!t) return;
    g.env.fname = reinterpret_cast<FNameFn>(t->fname);
    g.env.pe = t->processEvent;
    g.env.objects = t->objects;
    g.env.resolve = t->resolve;
    g.env.free = t->free;
    g.env.load = t->load;
    g.env.player = t->player;
    g.env.gameThread = t->gameThread;
    g.env.loading = t->loading;
    g.env.ms = t->ms;
    g.env.water = t->water;
    g.env.frame = t->frame;
    g_installed = true;
}
void DeepWaterBedTestKey(int key) { g_key = key; }
void DeepWaterBedTestDraw(void* world) { Draw(world); }
bool DeepWaterBedTestState(DeepWaterBedTestInfo* out)
{
    *out = DeepWaterBedTestInfo{};
    out->bodies = g.n;
    for (int i = 0; i < g.n; ++i) {
        out->covers += g.body[i].cover.p != nullptr;
        out->shown += g.body[i].shown;
    }
    out->failed = g.failed;
    out->fault = g.fault;
    return g.resolved;
}
// why the body is left alone (0 = it gets a sheet) and the sheet's depth; -1 = not in the table
int DeepWaterBedTestBody(const void* comp, double* depth, bool* shown)
{
    for (int i = 0; i < g.n; ++i)
        if (g.body[i].comp.p == comp) {
            if (depth) *depth = g.body[i].cover.p ? g.body[i].have.depth : 0;
            if (shown) *shown = g.body[i].shown;
            return g.body[i].why;
        }
    return -1;
}
double DeepWaterBedTestDepth(double length, double wave) { return DepthFor(length, wave); }
// All names looked up in the game: found as text in the exe
int DeepWaterBedNamesMissing(const GameModule& game, char* first, size_t size)
{
    int missing = 0;
    const auto look = [&](const wchar_t* name) {
        char text[128];
        size_t n = 0;
        for (; name[n] && n + 1 < sizeof text; ++n) text[n] = static_cast<char>(name[n]);
        text[n] = 0;
        const uint8_t* p = game.rdata.begin;
        const uint8_t* const end = game.rdata.end - n - 1;
        while (p < end) {
            p = static_cast<const uint8_t*>(memchr(p, text[0], static_cast<size_t>(end - p)));
            if (!p) break;
            if (memcmp(p, text, n + 1) == 0) return;
            ++p;
        }
        // names of functions and assets can be stored as wide text
        for (const uint8_t* q = game.rdata.begin; q + 2 * n + 2 <= game.rdata.end; q += 2)
            if (q[0] == static_cast<uint8_t>(name[0]) && memcmp(q, name, 2 * n + 2) == 0) return;
        if (!missing++) snprintf(first, size, "%s", text);
    };
    for (const auto& w : kFnWants) {
        look(w.name);
        for (int i = 0; i < w.count; ++i) look(w.parms[i].name);
    }
    for (const auto& w : kPropWants) look(w.name);
    for (const auto& w : kFlagWants) look(w.name);
    for (const wchar_t* w : {L"CameraCachePrivate", L"POV", L"Location"}) look(w);
    return missing;
}

}  // namespace opf
