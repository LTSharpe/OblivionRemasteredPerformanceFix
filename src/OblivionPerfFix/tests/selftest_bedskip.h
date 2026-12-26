// DeepWaterBedSkip self-test, included by selftest.cpp: the function whose entry is hooked and all names on the exe; then the
// rules, the camera and the life of the sheets on a small fake engine (classes with properties and functions, an object array,
// ProcessEvent), where every call on a dead object, every array not freed and every wrong setting counts as an error.
#pragma once

#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace bedtest {

struct Fake {
    alignas(16) uint8_t b[0x1000];  // all offsets used below are smaller
};
struct Xf {
    double q[4], t[4], s[4];
};
// where the fake keeps what the engine keeps elsewhere
constexpr size_t kXf = 0x400, kBox = 0x480, kParent = 0x3F0, kMeshBox = 0x480, kWave = 0x4C0, kVec = 0x4D0, kCollision = 0x4E0, kMat = 0x4E8, kReg = 0x4F0;

struct World {
    std::map<std::wstring, uint32_t> names;
    std::vector<Fake*> objects;
    std::vector<uint8_t> items, array;
    uint8_t* chunk = nullptr;
    std::map<std::wstring, Fake*> cls;       // by name, also the assets by "package.asset"
    std::map<const void*, std::wstring> fnName;
    std::map<const void*, std::map<std::wstring, uint16_t>> fnAt;
    std::vector<Fake*> water;                // the water actors GetAllActorsOfClass gives
    std::vector<Fake*> sheets;
    Fake *pc = nullptr, *manager = nullptr, *black = nullptr;
    uint64_t frame = 100, ms = 1000;
    int players = 1, spawns = 0, badCalls = 0, arrays = 0, loads = 0, setVisible = 0, loading = 0;
    bool waterOn = true, gameThread = true, spawnFails = false, faults = false, wrongLevel = false, stickyShadow = false, keepBlackAway = false;
    void (*onVisible)() = nullptr;
};
static World* w;

template <class T> void Put(void* p, size_t at, const T& v) { memcpy(static_cast<uint8_t*>(p) + at, &v, sizeof v); }
template <class T> T At(const void* p, size_t at)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + at, sizeof v);
    return v;
}
static uint32_t Name(const std::wstring& s)
{
    auto& n = w->names[s];
    if (!n) n = static_cast<uint32_t>(w->names.size());
    return n;
}
static uint8_t* Item(int i) { return w->chunk + 24 * i; }
static Fake* New(Fake* cls, const std::wstring& name, Fake* outer)
{
    Fake* const f = static_cast<Fake*>(_aligned_malloc(sizeof(Fake), 16));
    memset(f, 0, sizeof *f);
    const int32_t i = static_cast<int32_t>(w->objects.size());
    w->objects.push_back(f);
    Put(f, 0x0C, i);
    Put(f, 0x10, cls);
    Put(f, 0x18, Name(name));
    Put(f, 0x20, outer);
    Put(Item(i), 0, f);
    Put(Item(i), 8, 0);
    Put(Item(i), 16, 0);
    Put(w->array.data(), 0x24, i + 1);
    return f;
}
static bool Dead(const void* o) { return (At<int32_t>(Item(At<int32_t>(o, 0x0C)), 8) & (1 << 21)) != 0; }
static void Kill(void* o) { if (o) Put(Item(At<int32_t>(o, 0x0C)), 8, 1 << 21); }

struct P {
    const wchar_t* name;
    int size, at;
    uint8_t mask;
};
static uint8_t* AddField(Fake* owner, const wchar_t* name, int size, int at, uint8_t byteOff, uint8_t mask, const void* inner = nullptr)
{
    Fake* const f = New(nullptr, L"field", nullptr);
    Put(f, 0x20, Name(name));
    Put(f, 0x24, 0);
    Put(f, 0x34, size);
    Put(f, 0x44, at);
    if (inner) Put(f, 0x70, inner);
    else {
        f->b[0x71] = byteOff;
        f->b[0x72] = mask;
    }
    Put(f, 0x18, At<void*>(owner, 0x50));
    Put(owner, 0x50, f);
    return f->b;
}
static Fake* Class(const wchar_t* name, const wchar_t* super, std::initializer_list<P> props = {})
{
    Fake* const c = New(nullptr, name, nullptr);
    if (super) Put(c, 0x40, w->cls[super]);
    // a bit lies at (offset of its first byte) + byte offset: here split so that both parts are used
    for (const P& p : props) AddField(c, p.name, p.mask ? 1 : p.size, p.mask && p.at ? p.at - 1 : p.at, p.mask && p.at ? 1 : 0, p.mask);
    w->cls[name] = c;
    return c;
}
static void Fn(const wchar_t* cls, const wchar_t* name, std::initializer_list<P> parms)
{
    Fake* const f = New(nullptr, name, nullptr);
    int at = 0;
    for (const P& p : parms) {
        const int align = p.size == 0x60 ? 16 : p.size > 8 ? 8 : p.size;
        const int al = p.size == 16 && wcscmp(p.name, L"ReturnValue") == 0 ? 4 : align;
        at = (at + al - 1) / al * al;
        AddField(f, p.name, p.size, at, 0, 1);
        w->fnAt[f][p.name] = static_cast<uint16_t>(at);
        at += p.size;
    }
    Put(f, 0xB0, 0x400u);
    f->b[0xB4] = static_cast<uint8_t>(parms.size());
    Put(f, 0xB6, static_cast<uint16_t>(at));
    Put(f, 0x28, At<void*>(w->cls[cls], 0x48));
    Put(w->cls[cls], 0x48, f);
    w->fnName[f] = name;
}
static void SetBox(Fake* c, double x0, double y0, double x1, double y1, double z0, double z1)
{
    const double box[6] = {(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2};
    Put(c, kBox, box);
}
static void SetXf(Fake* c, double x, double y, double z)
{
    const Xf t{{0, 0, 0, 1}, {x, y, z, 0}, {1, 1, 1, 0}};
    Put(c, kXf, t);
}
// The outline: a flat mesh in its own space, round its component's place (which has no turn here)
struct Lake;
static void SetOutline(const Lake& l, double x0, double y0, double x1, double y1, double z0, double z1);

static void ProcessEvent(void* objp, void* fn, void* parms)
{
    uint8_t* const o = static_cast<uint8_t*>(objp);
    uint8_t* const p = static_cast<uint8_t*>(parms);
    const std::wstring& name = w->fnName[fn];
    auto& at = w->fnAt[fn];
    if (Dead(o) || name.empty()) {
        ++w->badCalls;
        return;
    }
    if (w->faults && name == L"GetMaxWaveHeight") RaiseException(0xC0000005, 0, 0, nullptr);
    const auto in8 = [&](const wchar_t* n) { return At<uint8_t*>(p, at[n]); };
    const auto in1 = [&](const wchar_t* n) { return p[at[n]]; };
    if (name == L"GetAllActorsOfClass") {
        ++w->arrays;
        void** const a = static_cast<void**>(malloc((w->water.size() + 1) * 8));
        for (size_t i = 0; i < w->water.size(); ++i) a[i] = w->water[i];
        Put(p, at[L"OutActors"], a);
        Put(p, at[L"OutActors"] + 8, static_cast<int32_t>(w->water.size()));
    } else if (name == L"GetNumLocalPlayerControllers") Put(p, at[L"ReturnValue"], w->players);
    else if (name == L"BeginDeferredActorSpawnFromClass") {
        ++w->spawns;
        if (w->spawnFails) return;
        Fake* const owner = reinterpret_cast<Fake*>(in8(L"Owner"));
        if (Dead(owner)) ++w->badCalls;
        Fake* const a = New(reinterpret_cast<Fake*>(in8(L"ActorClass")), L"StaticMeshActor_1", w->wrongLevel ? w->black : At<Fake*>(owner, 0x20));
        Fake* const c = New(w->cls[L"StaticMeshComponent"], L"StaticMeshComponent0", a);
        Put(a, 0x140, owner);
        Put(a, 0x298, c);
        a->b[0x5A] = 0xFF;
        memset(c->b + 0x200, 0xA5, 0x20);    // the flags: some on, some off
        c->b[0x1A0] = 0x20;
        c->b[kCollision] = 3;
        Put(c, kXf, At<Xf>(p, at[L"SpawnTransform"]));
        w->sheets.push_back(a);
        Put(p, at[L"ReturnValue"], a);
    } else if (name == L"FinishSpawningActor") Put(p, at[L"ReturnValue"], in8(L"Actor"));
    else if (name == L"GetComponentBounds") {
        // as in UE 5.3 (USceneComponent::UpdateBounds, bUseAttachParentBound): the outline's component gives the box of the body it hangs on
        const uint8_t* const c = in8(L"Component");
        const uint8_t* const parent = At<const uint8_t*>(c, kParent);
        const auto b = At<std::array<double, 6>>(parent ? parent : c, kBox);
        memcpy(p + at[L"Origin"], &b[0], 24);
        memcpy(p + at[L"BoxExtent"], &b[3], 24);
    } else if (name == L"GetBounds") {
        if (!At<const void*>(o, 0x10)) ++w->badCalls;
        double box[7]{};                         // origin, half size, radius, in the mesh's own space
        memcpy(box, o + kMeshBox, 48);
        box[6] = std::hypot(box[3], box[4], box[5]);
        Put(p, at[L"ReturnValue"], box);
    } else if (name == L"K2_GetComponentToWorld") Put(p, at[L"ReturnValue"], At<Xf>(o, kXf));
    else if (name == L"GetMaxWaveHeight") Put(p, at[L"ReturnValue"], At<float>(o, kWave));
    else if (name == L"K2_GetVectorParameterValue") {
        if (At<uint32_t>(p, at[L"ParameterName"]) == Name(L"Absorption")) memcpy(p + at[L"ReturnValue"], o + kVec, 16);
    } else if (name == L"SetVisibility") {
        ++w->setVisible;
        o[0x1A0] = static_cast<uint8_t>(in1(L"bNewVisibility") ? o[0x1A0] | 0x20 : o[0x1A0] & ~0x20);
        if (w->onVisible) w->onVisible();
    } else if (name == L"SetMobility") o[kReg] = in1(L"NewMobility");
    else if (name == L"SetCollisionEnabled") o[kCollision] = in1(L"NewType");
    else if (name == L"GetCollisionEnabled") p[at[L"ReturnValue"]] = o[kCollision];
    else if (name == L"SetCastShadow") {
        if (!w->stickyShadow) o[0x200] = static_cast<uint8_t>(in1(L"NewCastShadow") ? o[0x200] | 1 : o[0x200] & ~1);
    } else if (name == L"SetStaticMesh") {
        if (Dead(in8(L"NewMesh"))) ++w->badCalls;
        Put(o, 0x5B0, in8(L"NewMesh"));
        p[at[L"ReturnValue"]] = 1;
    } else if (name == L"GetNumMaterials") Put(p, at[L"ReturnValue"], 1);
    else if (name == L"SetMaterial") Put(o, kMat, in8(L"Material"));
    else if (name == L"GetMaterial") Put(p, at[L"ReturnValue"], At<void*>(o, kMat));
    else if (name == L"K2_DestroyActor") {
        Kill(At<void*>(o, 0x298));
        Kill(o);
    } else if (name != L"SetGenerateOverlapEvents" && name != L"SetActorEnableCollision") ++w->badCalls;
}
static void* FName(void* out, const wchar_t* text, int)
{
    const auto it = w->names.find(text);  // find only: none before something has that name
    const uint32_t id[2] = {it == w->names.end() ? 0 : it->second, 0};
    memcpy(out, id, 8);
    return out;
}
static const void* Resolve(const void* path)
{
    const uint32_t package = At<uint32_t>(path, 0), asset = At<uint32_t>(path, 8);
    std::wstring name, dir;
    for (const auto& [k, v] : w->names) {
        if (v == asset) name = k;
        if (v == package) dir = k;
    }
    if (dir == L"/Engine/EngineDebugMaterials/BlackUnlitMaterial") return w->keepBlackAway ? nullptr : w->black;
    const auto it = w->cls.find(name);
    return it == w->cls.end() ? nullptr : it->second;
}

struct Lake {
    Fake *actor, *comp, *info, *mesh, *zone, *zoneMesh, *material, *mid;
};
static Fake* Material(const wchar_t* name, float r, float gr, float bl, float a)
{
    Fake* const package = New(nullptr, std::wstring(L"/Game/Art/Environment/Water/") + name, nullptr);
    Fake* const m = New(w->cls[L"MaterialInstanceConstant"], name, package);
    const float v[4] = {r, gr, bl, a};
    Put(m, kVec, v);
    Name(L"Absorption");
    return m;
}
static void SetOutline(const Lake& l, double x0, double y0, double x1, double y1, double z0, double z1)
{
    const Xf t = At<Xf>(l.info, kXf);
    const double box[6] = {(x0 + x1) / 2 - t.t[0], (y0 + y1) / 2 - t.t[1], (z0 + z1) / 2 - t.t[2], (x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2};
    Put(l.mesh, kMeshBox, box);
}
// a square of water in its own level and with its own zone
static Lake AddLake(const wchar_t* material, double x0, double y0, double x1, double y1, double z = 0, bool river = false)
{
    Lake l{};
    Fake* const level = New(nullptr, L"PersistentLevel", nullptr);
    l.material = Material(material, 0.5f, 1.f, 0.8f, 200.f);
    l.mid = New(w->cls[L"MaterialInstanceDynamic"], L"WaterMID", nullptr);
    Put(l.mid, 0x118, l.material);
    memcpy(l.mid->b + kVec, l.material->b + kVec, 16);
    l.actor = New(w->cls[river ? L"WaterBodyRiver" : L"WaterBodyLake"], L"WaterBody_0", level);
    l.comp = New(w->cls[river ? L"WaterBodyRiverComponent" : L"WaterBodyComponent"], L"WaterBodyComponent", l.actor);
    l.info = New(w->cls[L"StaticMeshComponent"], L"WaterInfoMeshComponent", l.actor);
    l.mesh = New(w->cls[L"StaticMesh"], L"WaterInfoMesh_0", l.actor);
    Put(l.info, kParent, l.comp);
    l.zone = New(w->cls[L"WaterZone"], L"WaterZone_0", level);
    l.zoneMesh = New(w->cls[L"WaterMeshComponent"], L"WaterMesh", l.zone);
    Put(l.actor, 0x2A8, l.comp);
    Put(l.actor, 0x2B0, l.info);
    Put(l.info, 0x5B0, l.mesh);
    Put(l.comp, 0xCE0, l.material);
    Put(l.comp, 0xDC8, l.mid);
    const int32_t zi = At<int32_t>(l.zone, 0x0C), weak[2] = {zi, 7};
    Put(Item(zi), 16, 7);
    Put(l.comp, 0xE10, weak);
    Put(l.zone, 0x2B8, l.zoneMesh);
    Put(l.zoneMesh, 0x5EC, 1000.f);
    const int32_t extent[2] = {200, 200};    // 2 km to each side
    Put(l.zoneMesh, 0x5F0, extent);
    SetXf(l.zoneMesh, 0, 0, z);
    SetXf(l.comp, (x0 + x1) / 2, (y0 + y1) / 2, z);
    SetXf(l.info, (x0 + x1) / 2, (y0 + y1) / 2, z);
    SetBox(l.comp, x0, y0, x1, y1, z - 300, z + 20);
    SetOutline(l, x0, y0, x1, y1, z, z);
    // every river of the game has the plugin's material for tiles shared with an ocean
    if (river) Put(l.comp, 0xF10, Material(L"Water_Material_River_To_Ocean_Transition", 1, 1, 1, 0));
    Put(l.comp, kWave, 20.f);
    l.comp->b[0x1A0] = l.zoneMesh->b[0x1A0] = 0x20;
    Put(Item(At<int32_t>(l.comp, 0x0C)), 16, 1000 + zi);
    const int32_t owned[4] = {zi, 7, At<int32_t>(l.comp, 0x0C), 1000 + zi};  // the zone's list: something else, then this body
    Put(l.zone, 0x600, owned);
    Put(l.zone, 0x2A0, l.zone->b + 0x600);
    Put(l.zone, 0x2A8, 2);
    w->water.push_back(l.actor);
    return l;
}
static void NewWorldOutside()
{
    Fake* const world = New(nullptr, L"World", nullptr);
    Fake* const level = New(nullptr, L"PersistentLevel", world);
    w->pc = New(w->cls[L"PlayerController"], L"PlayerController", level);
    w->manager = New(w->cls[L"PlayerCameraManager"], L"PlayerCameraManager", level);
    Put(w->pc, 0x350, w->manager);
}
static void* TheWorld() { return At<Fake*>(At<Fake*>(w->pc, 0x20), 0x20); }
static void Camera(double x, double y, double z)
{
    const double c[3] = {x, y, z};
    Put(w->manager, 0x900 + 0x10, c);
}
static void Reset(bool pinsRight = true)
{
    DeepWaterBedTestSetup(nullptr);
    if (w) {
        for (Fake* f : w->objects) _aligned_free(f);
        delete w;
    }
    w = new World;
    w->items.resize(24 * 65536);
    w->chunk = w->items.data();
    w->array.resize(0x40);
    static uint8_t* chunks[1];
    chunks[0] = w->chunk;
    Put(w->array.data(), 0x10, &chunks[0]);

    Class(L"Object", nullptr);
    Class(L"GameplayStatics", L"Object");
    Class(L"KismetSystemLibrary", L"Object");
    Class(L"Actor", L"Object", {{L"Owner", 8, 0x140, 0}, {L"bHidden", 0, 0x58, 0x80}, {L"bCanBeDamaged", 0, 0x5A, 0x04}});
    Class(L"SceneComponent", L"Object", {{L"bVisible", 0, 0x1A0, 0x20}, {L"bHiddenInGame", 0, 0x1A1, 0x08}});
    Fake* const prim = Class(L"PrimitiveComponent", L"SceneComponent");
    int bit = 0;
    for (const wchar_t* n : {L"CastShadow", L"bCanEverAffectNavigation", L"bCastDynamicShadow", L"bCastStaticShadow", L"bAffectDynamicIndirectLighting",
                             L"bAffectIndirectLightingWhileHidden", L"bAffectDistanceFieldLighting", L"bVisibleInRayTracing", L"bVisibleInReflectionCaptures",
                             L"bVisibleInRealTimeSkyCaptures", L"bReceivesDecals", L"bAllowCullDistanceVolume", L"bRenderCustomDepth", L"bHiddenInSceneCapture",
                             L"bRenderInMainPass", L"bRenderInDepthPass", L"bUseAsOccluder", L"bNeverDistanceCull"}) {
        AddField(prim, n, 1, 0x200, static_cast<uint8_t>(bit / 8), static_cast<uint8_t>(1 << (bit % 8)));
        ++bit;
    }
    Class(L"StaticMeshComponent", L"PrimitiveComponent", {{L"StaticMesh", 8, 0x5B0, 0}});
    Class(L"StaticMesh", L"Object");
    Class(L"StaticMeshActor", L"Actor", {{L"StaticMeshComponent", 8, 0x298, 0}});
    Class(L"Material", L"Object", {{L"BlendMode", 1, 0x130, 0}, {L"ShadingModel", 1, 0x131, 0}, {L"TwoSided", 0, 0x138, 0x02}});
    Class(L"MaterialInstance", L"Object", {{L"Parent", 8, 0x118, 0}});
    Class(L"MaterialInstanceConstant", L"MaterialInstance");
    Class(L"MaterialInstanceDynamic", L"MaterialInstance");
    Class(L"PlayerController", L"Actor", {{L"PlayerCameraManager", 8, 0x350, 0}});
    Fake* const camera = Class(L"PlayerCameraManager", L"Actor");
    Fake* const view = New(nullptr, L"MinimalViewInfo", nullptr);
    AddField(view, L"Location", 24, 0, 0, 1);
    Fake* const entry = New(nullptr, L"CameraCacheEntry", nullptr);
    AddField(entry, L"POV", 0x800, 0x10, 0, 0, view);
    AddField(camera, L"CameraCachePrivate", 0x810, 0x900, 0, 0, entry);
    Class(L"WaterBody", L"Actor", {{L"WaterBodyComponent", 8, 0x2A8, 0}, {L"WaterInfoMeshComponent", 8, 0x2B0, 0}});
    Class(L"WaterBodyLake", L"WaterBody");
    Class(L"WaterBodyRiver", L"WaterBody");
    Class(L"WaterBodyOcean", L"WaterBody");
    Class(L"WaterBodyComponent", L"PrimitiveComponent", {{L"WaterMaterial", 8, pinsRight ? 0xCE0 : 0xCE8, 0}, {L"WaterMID", 8, 0xDC8, 0}, {L"WaterMeshOverride", 8, 0xDB0, 0},
                                                        {L"OwningWaterZone", 0x28, 0xE10, 0}});
    Class(L"WaterBodyRiverComponent", L"WaterBodyComponent", {{L"LakeTransitionMaterial", 8, 0xF00, 0}, {L"LakeTransitionMID", 8, 0xF08, 0},
                                                             {L"OceanTransitionMaterial", 8, 0xF10, 0}, {L"OceanTransitionMID", 8, 0xF18, 0}});
    Class(L"WaterZone", L"Actor", {{L"WaterMesh", 8, 0x2B8, 0}, {L"OwnedWaterBodies", 16, 0x2A0, 0}});
    Class(L"WaterMeshComponent", L"PrimitiveComponent", {{L"TileSize", 4, 0x5EC, 0}, {L"ExtentInTiles", 8, 0x5F0, 0}, {L"FarDistanceMaterial", 8, 0x5D0, 0},
                                                        {L"FarDistanceMeshExtent", 4, 0x5D8, 0}, {L"bUseFarMeshWithoutOcean", 0, 0x6E0, 1}});
    w->cls[L"Default__GameplayStatics"] = New(w->cls[L"GameplayStatics"], L"Default__GameplayStatics", nullptr);
    w->cls[L"Default__KismetSystemLibrary"] = New(w->cls[L"KismetSystemLibrary"], L"Default__KismetSystemLibrary", nullptr);
    w->black = New(w->cls[L"Material"], L"BlackUnlitMaterial", nullptr);

    Fn(L"GameplayStatics", L"GetAllActorsOfClass", {{L"WorldContextObject", 8}, {L"ActorClass", 8}, {L"OutActors", 16}});
    Fn(L"GameplayStatics", L"GetNumLocalPlayerControllers", {{L"WorldContextObject", 8}, {L"ReturnValue", 4}});
    Fn(L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", {{L"WorldContextObject", 8}, {L"ActorClass", 8}, {L"SpawnTransform", 0x60},
        {L"CollisionHandlingOverride", 1}, {L"Owner", 8}, {L"TransformScaleMethod", 1}, {L"ReturnValue", 8}});
    Fn(L"GameplayStatics", L"FinishSpawningActor", {{L"Actor", 8}, {L"SpawnTransform", 0x60}, {L"TransformScaleMethod", 1}, {L"ReturnValue", 8}});
    Fn(L"KismetSystemLibrary", L"GetComponentBounds", {{L"Component", 8}, {L"Origin", 24}, {L"BoxExtent", 24}, {L"SphereRadius", 4}});
    Fn(L"SceneComponent", L"K2_GetComponentToWorld", {{L"ReturnValue", 0x60}});
    Fn(L"WaterBodyComponent", L"GetMaxWaveHeight", {{L"ReturnValue", 4}});
    Fn(L"MaterialInstanceDynamic", L"K2_GetVectorParameterValue", {{L"ParameterName", 8}, {L"ReturnValue", 16}});
    Fn(L"MaterialInstanceConstant", L"K2_GetVectorParameterValue", {{L"ParameterName", 8}, {L"ReturnValue", 16}});
    Fn(L"SceneComponent", L"SetVisibility", {{L"bNewVisibility", 1}, {L"bPropagateToChildren", 1}});
    Fn(L"SceneComponent", L"SetMobility", {{L"NewMobility", 1}});
    Fn(L"PrimitiveComponent", L"SetCollisionEnabled", {{L"NewType", 1}});
    Fn(L"PrimitiveComponent", L"GetCollisionEnabled", {{L"ReturnValue", 1}});
    Fn(L"PrimitiveComponent", L"SetGenerateOverlapEvents", {{L"bInGenerateOverlapEvents", 1}});
    Fn(L"PrimitiveComponent", L"SetCastShadow", {{L"NewCastShadow", 1}});
    Fn(L"StaticMeshComponent", L"SetStaticMesh", {{L"NewMesh", 8}, {L"ReturnValue", 1}});
    Fn(L"PrimitiveComponent", L"GetNumMaterials", {{L"ReturnValue", 4}});
    Fn(L"PrimitiveComponent", L"SetMaterial", {{L"ElementIndex", 4}, {L"Material", 8}});
    Fn(L"PrimitiveComponent", L"GetMaterial", {{L"ElementIndex", 4}, {L"ReturnValue", 8}});
    Fn(L"Actor", L"SetActorEnableCollision", {{L"bNewActorEnableCollision", 1}});
    Fn(L"Actor", L"K2_DestroyActor", {});
    Fn(L"StaticMesh", L"GetBounds", {{L"ReturnValue", 56}});
    for (const wchar_t* n : {L"/Script/Engine", L"/Script/Water", L"/Engine/EngineDebugMaterials/BlackUnlitMaterial"}) Name(n);
    NewWorldOutside();
    Camera(0, 0, 1000);

    DeepWaterBedTestEnv e{};
    e.fname = reinterpret_cast<void*>(&FName);
    e.processEvent = &ProcessEvent;
    e.objects = w->array.data();
    e.resolve = &Resolve;
    e.free = [](void* p) { --w->arrays; free(p); };
    e.load = [](const wchar_t*) { ++w->loads; };
    e.player = []() -> void* { return w->pc; };
    e.gameThread = [] { return w->gameThread; };
    e.loading = [] { return w->loading; };
    e.ms = [] { return w->ms; };
    e.water = [] { return w->waterOn; };
    e.frame = &w->frame;
    DeepWaterBedTestSetup(&e);
    DeepWaterBedTestKey(1);
}
// one frame of the game: the frame hook, then the draw with this frame's camera
static void Frame(int n = 1)
{
    for (int i = 0; i < n; ++i) {
        DeepWaterBedFrameEnd();
        ++w->frame;
        w->ms += 16;
        DeepWaterBedTestDraw(TheWorld());
    }
}
static int Covers()
{
    DeepWaterBedTestInfo i;
    DeepWaterBedTestState(&i);
    return i.covers;
}
static int Shown()
{
    DeepWaterBedTestInfo i;
    DeepWaterBedTestState(&i);
    return i.shown;
}
static bool Clean() { return !w->badCalls && !w->arrays; }
static int WhyOf(const Lake& l) { return DeepWaterBedTestBody(l.comp, nullptr, nullptr); }
static double DepthOf(const Lake& l)
{
    double d = 0;
    DeepWaterBedTestBody(l.comp, &d, nullptr);
    return d;
}
constexpr const wchar_t* kLakes = L"MIC_WP_Tamriel_Lakes";
constexpr const wchar_t* kRivers = L"MIC_WP_Tamriel_Rivers";
constexpr const wchar_t* kToLake = L"MIC_WP_Tamriel_RiverToLake";
constexpr const wchar_t* kOther = L"MIC_WP_Tamriel_CustomLakes";
enum { kOk, kUnread, kKind, kOverride, kMaterial, kNoZone, kZoneBox, kParameter, kTooClear, kNoOutline, kPlace, kLower, kUnknownNear, kFailed };

// The one lake of a fresh world, changed by `change`, ends with this verdict (and a sheet only with the verdict 0)
template <class F> static bool Verdict(int want, F change, bool river = false)
{
    Reset();
    const Lake l = AddLake(river ? kRivers : kLakes, -50000, -50000, 50000, 50000, 0, river);
    change(l);
    Frame(80);
    return WhyOf(l) == want && Covers() == (want == kOk ? 1 : 0) && Clean();
}

static void Rules()
{
    Check(DeepWaterBedTestDepth(200, 0) == 640 && DeepWaterBedTestDepth(120, 0) == 640 && DeepWaterBedTestDepth(250, 0) == 800 && DeepWaterBedTestDepth(300, 0) == 960 &&
              DeepWaterBedTestDepth(301, 0) == 0 && DeepWaterBedTestDepth(200, 30) == 670 && DeepWaterBedTestDepth(NAN, 0) == 0,
          "DeepWaterBedSkip: depth 6.4 m or 3.2 fade lengths plus the waves, none in water that is too clear");
    Check(Verdict(kOk, [](const Lake&) {}), "DeepWaterBedSkip: a lake of a known kind gets a sheet");
    Check(Verdict(kOk, [](const Lake& l) { Put(l.comp, 0xDC8, static_cast<void*>(nullptr)); }), "DeepWaterBedSkip: ... also before its own copy of the material exists");
    Check(Verdict(kMaterial, [](const Lake& l) { Put(l.comp, 0xCE0, Material(kOther, 1, 1, 1, 200)); }), "DeepWaterBedSkip: another water material: left alone");
    Check(Verdict(kMaterial, [](const Lake& l) { Put(l.mid, 0x118, Material(kLakes, 1, 1, 1, 200)); }), "DeepWaterBedSkip: a copy made from another material: left alone");
    Check(Verdict(kMaterial, [](const Lake& l) { Put(l.material, 0x20, New(nullptr, L"/Game/Mod/MIC_WP_Tamriel_Lakes", nullptr)); }),
          "DeepWaterBedSkip: the same name in another folder: left alone");
    Check(Verdict(kParameter, [](const Lake& l) { Put(l.mid, kVec, 0.f); }), "DeepWaterBedSkip: no usable absorption: left alone");
    Check(Verdict(kTooClear, [](const Lake& l) { Put(l.mid, kVec + 12, 301.f); }), "DeepWaterBedSkip: water cleared by a mod: left alone");
    Check(Verdict(kOverride, [](const Lake& l) { Put(l.comp, 0xDB0, l.mesh); }), "DeepWaterBedSkip: water with a mesh of its own: left alone");
    Check(Verdict(kKind, [](const Lake& l) { Put(l.actor, 0x10, w->cls[L"WaterBodyOcean"]); }), "DeepWaterBedSkip: an ocean: left alone");
    Check(Verdict(kNoZone, [](const Lake& l) { Kill(l.zone); }), "DeepWaterBedSkip: no zone draws it: left alone");
    Check(Verdict(kNoOutline, [](const Lake& l) { Put(l.info, 0x5B0, static_cast<void*>(nullptr)); }), "DeepWaterBedSkip: no outline: left alone");
    Check(Verdict(kPlace, [](const Lake& l) { SetOutline(l, -5e4, -5e4, 5e4, 5e4, -40, 40); }), "DeepWaterBedSkip: an outline that is not flat: left alone");
    // the zone's box: 200 tiles of 10 m to each side = 2 km
    Check(Verdict(kOk, [](const Lake& l) { SetOutline(l, -200000, -5e4, 200000, 5e4, 0, 0); }), "DeepWaterBedSkip: up to the edge of the drawn water: a sheet");
    Check(Verdict(kZoneBox, [](const Lake& l) { SetOutline(l, -200100, -5e4, 5e4, 5e4, 0, 0); }), "DeepWaterBedSkip: a metre past the drawn water: left alone");
    // what the first run in the game showed: the component's own box is the whole body's, 9 m deep or more, for every water there is
    Check(Verdict(kOk, [](const Lake& l) { SetBox(l.comp, -5e4, -5e4, 5e4, 5e4, -10500, 0); }), "DeepWaterBedSkip: the outline is measured by its mesh, not by its component's box, which is the body's with its depth");
    // a mesh turned, scaled and off its origin: 1500 x 500 m turned by 90 degrees, then scaled to twice the length, half a metre too long
    const auto turned = [](const Lake& l, double angle, double scale, double halfX, double x, double tilt) {
        const Xf t{{0, std::sin(tilt / 2), std::sin(angle / 2) * std::cos(tilt / 2), std::cos(angle / 2) * std::cos(tilt / 2)}, {x, 0, 0, 0}, {scale, 1, 1, 0}};
        Put(l.info, kXf, t);
        const double box[6] = {0, 0, 0, halfX, 1000, 0};
        Put(l.mesh, kMeshBox, box);
    };
    const double quarter = std::acos(0.0);
    const bool fits = Verdict(kOk, [&](const Lake& l) { turned(l, quarter, 2, 99999, 198900, 0); });
    const Xf sheet = w->sheets.empty() ? Xf{} : At<Xf>(At<Fake*>(w->sheets[0], 0x298), kXf);
    Check(fits && std::fabs(sheet.q[2] - std::sin(quarter / 2)) < 1e-9 && sheet.s[0] == 2 && sheet.t[0] == 198900 && Verdict(kZoneBox, [&](const Lake& l) { turned(l, 0, 2, 100000, 198900, 0); }) &&
              Verdict(kZoneBox, [&](const Lake& l) { turned(l, quarter, 2, 100050, 0, 0); }) && Verdict(kOk, [&](const Lake& l) { turned(l, 0, 2, 100000, 0, 0); }),
          "DeepWaterBedSkip: ... with its component's turn and scale");
    Check(Verdict(kPlace, [&](const Lake& l) { turned(l, 0, 1, 50000, 0, 0.01); }), "DeepWaterBedSkip: ... a tilted one is not flat: left alone");
    Check(Verdict(kUnread, [](const Lake& l) { Put(l.info, kXf, Xf{{0, 0, 0, 0}, {}, {1, 1, 1, 0}}); }), "DeepWaterBedSkip: ... no usable turn: left alone");
    Check(Verdict(kNoOutline, [](const Lake& l) { Put(l.mesh, 0x10, w->cls[L"Material"]); }), "DeepWaterBedSkip: an outline that is no mesh: left alone");
    const auto far_ = [](const Lake& l, double z) {
        SetOutline(l, -200100, -5e4, 5e4, 5e4, 0, 0);
        Put(l.zoneMesh, 0x5D0, l.material);
        Put(l.zoneMesh, 0x5D8, 100000.f);
        l.zoneMesh->b[0x6E0] = 1;
        SetXf(l.zoneMesh, 0, 0, z);
    };
    Check(Verdict(kOk, [&](const Lake& l) { far_(l, 0); }), "DeepWaterBedSkip: ... with a far mesh at its level: a sheet");
    Check(Verdict(kZoneBox, [&](const Lake& l) { far_(l, -100); }), "DeepWaterBedSkip: ... with a far mesh a metre lower: left alone");
    // rivers draw a second material where they meet a lake
    Check(Verdict(kOk, [](const Lake& l) { Put(l.comp, 0xF00, Material(kToLake, 1, 1, 1, 200)); }, true), "DeepWaterBedSkip: a river with its known lake transition: a sheet");
    Check(Verdict(kMaterial, [](const Lake& l) { Put(l.comp, 0xF00, Material(kOther, 1, 1, 1, 200)); }, true), "DeepWaterBedSkip: a river with an unknown transition: left alone");
    Check(Verdict(kTooClear, [](const Lake& l) { Put(l.comp, 0xF00, Material(kToLake, 1, 1, 1, 310)); }, true), "DeepWaterBedSkip: a river with a clear transition: left alone");
    Check(Verdict(kTooClear, [](const Lake& l) { Put(l.comp, 0xF10, Material(kToLake, 1, 1, 1, 310)); }, true), "DeepWaterBedSkip: ... also a known one towards an ocean");
    {
        Reset();
        const Lake r = AddLake(kRivers, -50000, -50000, 50000, 50000, 0, true);
        const Lake l = AddLake(kLakes, 100000, -50000, 150000, 50000);
        Frame(80);
        const bool alone = WhyOf(r) == kOk && WhyOf(l) == kOk && Covers() == 2;
        const Lake o = AddLake(kOther, -190000, -50000, -180000, 50000, 200);  // anywhere: the far mesh and the edges of an ocean are not this body's box
        Put(o.actor, 0x10, w->cls[L"WaterBodyOcean"]);
        Frame(120);
        Check(alone && WhyOf(r) == kUnknownNear && WhyOf(l) == kOk && WhyOf(o) == kKind && Covers() == 1 && Clean(),
              "DeepWaterBedSkip: the unknown material every river has for an ocean counts only when there is an ocean");
    }

    // neighbours: a second water touching the first
    const auto two = [](const wchar_t* kind, double x, double z, int first) {
        Reset();
        const Lake a = AddLake(kLakes, -50000, -50000, 50000, 50000);
        const Lake b = AddLake(kind, x, -50000, x + 20000, 50000, z);
        Frame(120);
        return WhyOf(a) == first && Clean() && (first != kOk || DepthOf(a) == 660) && WhyOf(b) != kUnread;
    };
    Check(two(kLakes, 55000, -51, kLower), "DeepWaterBedSkip: water 51 cm lower next to it: left alone");
    Check(two(kLakes, 55000, -49, kOk), "DeepWaterBedSkip: water 49 cm lower: a sheet");
    Check(two(kOther, 55000, 0, kUnknownNear), "DeepWaterBedSkip: unknown water at its level next to it: left alone");
    Check(two(kOther, 55000, 500, kOk), "DeepWaterBedSkip: unknown water above it: a sheet");
    Check(two(kOther, 61000, 0, kOk), "DeepWaterBedSkip: unknown water more than 100 m away: a sheet");
    Reset();
    {
        const Lake a = AddLake(kLakes, -50000, -50000, 50000, 50000);
        Frame(40);
        const bool alone = DepthOf(a) == 660 && Shown() == 1;
        const Lake b = AddLake(kRivers, 50000, -5000, 90000, 5000, 0, true);
        Put(b.mid, kVec + 12, 250.f);
        Frame(120);
        const bool both = DepthOf(a) == 820 && DepthOf(b) == 820 && Shown() == 2;
        Put(b.comp, 0xCE0, Material(kOther, 1, 1, 1, 200));  // a mod changes it while the game runs
        Frame(120);
        Check(alone && both && !Covers() && WhyOf(a) == kUnknownNear && Clean(), "DeepWaterBedSkip: neighbours that share tiles share the deeper depth; a change in play is followed");
    }
}

static void SheetAndCamera()
{
    Reset();
    const Lake l = AddLake(kLakes, -50000, -50000, 50000, 50000);  // waves up to 20 cm: 6.4 m + 20 cm
    DeepWaterBedFrameEnd();
    Check(Covers() == 1 && !Shown() && w->sheets.size() == 1, "DeepWaterBedSkip: the sheet is made hidden");
    Fake* const a = w->sheets[0];
    Fake* const c = At<Fake*>(a, 0x298);
    const Xf x = At<Xf>(c, kXf);
    Check(x.t[0] == 0 && x.t[1] == 0 && x.t[2] == -660 && At<void*>(a, 0x140) == l.actor && At<void*>(a, 0x20) == At<void*>(l.actor, 0x20) && At<void*>(c, 0x5B0) == l.mesh &&
              At<void*>(c, kMat) == w->black,
          "DeepWaterBedSkip: the water's outline in black, 6.4 m and the waves' height below, in the water's own level");
    const uint32_t flags = At<uint32_t>(c, 0x200) & 0x3FFFF;
    Check(flags == 0x3E000 && c->b[kCollision] == 0 && c->b[kReg] == 2 && !(a->b[0x5A] & 4) && (a->b[8] & 0x40) && (c->b[8] & 0x40),
          "DeepWaterBedSkip: no shadow, ray tracing, distance field, capture, decal, navigation, collision; transient");
    ++w->frame;
    DeepWaterBedTestDraw(TheWorld());
    DeepWaterBedTestDraw(TheWorld());  // a capture in the same frame
    DeepWaterBedTestDraw(TheWorld());
    DeepWaterBedTestDraw(TheWorld());
    const bool once = !Shown();
    Frame(1);
    const bool two = !Shown();
    Frame(1);
    Check(once && two && Shown() == 1 && (c->b[0x1A0] & 0x20), "DeepWaterBedSkip: shown in the third frame, however often the hook runs in one");

    // slowly down: hidden under 1 m above the waves (their top is at 20 cm)
    bool ok = true;
    const auto at = [&](double z, int shown) {
        Camera(0, 0, z);
        Frame();
        ok &= Shown() == shown;
    };
    Camera(0, 0, 181);
    Frame(6);
    for (double z = 180; z >= 125; z -= 1) at(z, 1);
    at(119, 0);
    Check(ok, "DeepWaterBedSkip: a slow camera: drawn down to 1 m above the waves, hidden below");
    ok = true;
    for (int i = 0; i < 20; ++i) at(140 + i % 2, 0);
    at(175, 0);
    at(175, 0);
    at(175, 1);
    for (double z = 174; z >= 140; z -= 1) at(z, 1);
    for (int i = 0; i < 20; ++i) at(140 + i % 2, 1);
    Check(ok, "DeepWaterBedSkip: no flicker between 1 and 1.5 m, shown again after three frames above");
    // 40 m/s at 30 pictures a second = 133 cm a frame: hidden at least one frame before the camera is under the surface
    ok = true;
    at(1000, 1);
    at(1000, 1);
    int hiddenFor = 0;
    for (double z = 1000 - 133; z > 0; z -= 133) {
        Camera(0, 0, z);
        Frame();
        if (!Shown()) ++hiddenFor;
    }
    Check(ok && hiddenFor >= 2, "DeepWaterBedSkip: a falling camera: hidden frames before the surface");
    // swung under the surface within one frame: off in that very frame, before the picture
    Camera(0, 0, 1000);
    Frame(6);
    ok = Shown() == 1;
    Camera(300, 0, -50);
    ++w->frame;
    DeepWaterBedTestDraw(TheWorld());
    Check(ok && !Shown() && !(c->b[0x1A0] & 0x20), "DeepWaterBedSkip: under the surface from one frame to the next: hidden before the picture is made");
    // garbage collection and captures run the hook with the old camera first: the draw decides
    Camera(0, 0, 1000);
    Frame(6);
    ++w->frame;
    DeepWaterBedTestDraw(TheWorld());
    ok = Shown() == 1;
    Camera(0, 0, 600);                  // 4 m down in this frame: 10 m of lead
    DeepWaterBedTestDraw(TheWorld());
    Check(ok && !Shown(), "DeepWaterBedSkip: the speed counts from the frame before, not from an earlier call in the same frame");
    Camera(0, 0, 90000);
    Frame(6);
    Camera(0, 0, 500);                  // a jump of 895 m: no speed
    Frame();
    Check(Shown() == 1, "DeepWaterBedSkip: a jump has no speed");
    Check(w->spawns == 1 && Clean(), "DeepWaterBedSkip: one sheet all the time, no call on a dead object");
}

static void Gates()
{
    const auto start = [] {
        Reset();
        const Lake l = AddLake(kLakes, -50000, -50000, 50000, 50000);
        Frame(6);
        return l;
    };
    Lake l = start();
    bool ok = Shown() == 1;
    w->waterOn = false;
    Frame();
    ok &= !Shown();
    w->waterOn = true;
    Frame(3);
    Check(ok && Shown() == 1, "DeepWaterBedSkip: hidden in the frame in which the water is switched off, back after it");
    Camera(3.36e7, 0, 1000);
    w->waterOn = false;
    const int calls = w->setVisible;
    Frame(20);
    ok = Shown() == 1 && w->setVisible == calls;
    Camera(0, 0, 1000);
    w->waterOn = true;
    Frame(2);
    Check(ok && Shown() == 1 && w->setVisible == calls, "DeepWaterBedSkip: a menu's camera far outside the world: nothing is touched");
    ok = true;
    const auto gate = [&](Fake* o, size_t byte, uint8_t mask) {
        o->b[byte] ^= mask;
        Frame();
        ok &= !Shown();
        o->b[byte] ^= mask;
        Frame(3);
        ok &= Shown() == 1;
    };
    gate(l.comp, 0x1A0, 0x20);
    gate(l.comp, 0x1A1, 0x08);
    gate(l.actor, 0x58, 0x80);
    gate(l.zoneMesh, 0x1A0, 0x20);
    gate(l.zone, 0x58, 0x80);
    gate(l.zone, 0x2A8, 3);    // the list one shorter: the body has left it (its level is on its way out)
    gate(l.zone, 0x60C, 1);    // another object in its place there
    Check(ok, "DeepWaterBedSkip: hidden while the game hides the water or its zone, and from the frame in which the water leaves its zone");
    w->players = 2;
    Frame(35);
    ok = !Shown();
    w->players = 1;
    Frame(35);
    Check(ok && Shown() == 1, "DeepWaterBedSkip: hidden with two players on one screen");
    // not ours: another world, another thread, a call from inside a call
    Camera(0, 0, -100);
    ++w->frame;
    DeepWaterBedTestDraw(w->black);
    ok = Shown() == 1;
    w->gameThread = false;
    DeepWaterBedTestDraw(TheWorld());
    ok &= Shown() == 1;
    w->gameThread = true;
    w->onVisible = [] { DeepWaterBedTestDraw(TheWorld()); };
    DeepWaterBedTestDraw(TheWorld());
    w->onVisible = nullptr;
    Check(ok && !Shown() && Clean(), "DeepWaterBedSkip: another world's or thread's call does nothing, a call inside a call neither");
    // many at once
    Reset();
    std::vector<Lake> many;
    for (int i = 0; i < 12; ++i) many.push_back(AddLake(kLakes, -200000 + i * 30000, 0, -200000 + i * 30000 + 5000, 5000));
    w->loading = 1;
    DeepWaterBedFrameEnd();
    DeepWaterBedFrameEnd();
    DeepWaterBedFrameEnd();
    DeepWaterBedFrameEnd();
    ok = Covers() == 12 && w->spawns == 12;
    w->loading = 0;
    Frame(3);
    const int first = Shown();
    Frame(1);
    const int second = Shown();
    Frame(1);
    ok &= first == 4 && second == 8 && Shown() == 12;
    Camera(0, 0, 0);
    ++w->frame;
    DeepWaterBedTestDraw(TheWorld());
    Check(ok && !Shown(), "DeepWaterBedSkip: made eight a frame behind a loading screen, shown four a frame, hidden all at once");
    // the way back, and on again (below)
    Camera(0, 0, 1000);
    Frame(8);
    DeepWaterBedTestKey(0);
    ++w->frame;
    DeepWaterBedTestDraw(TheWorld());
    ok = !Shown() && Covers() == 12;
    Frame(3);
    ok &= !Covers();
    for (Fake* s : w->sheets) ok &= Dead(s);
    const int spawned = w->spawns, arrays = w->setVisible;
    Frame(100);
    ok &= w->spawns == spawned && w->setVisible == arrays;
    Check(ok && Clean(), "DeepWaterBedSkip=0: nothing drawn in the next picture, all sheets gone two frames later, then no work at all");
    DeepWaterBedTestKey(1);
    Frame(60);
    Check(Shown() == 12 && Clean(), "DeepWaterBedSkip: switched on again: all back");
}

static void Life()
{
    Reset();
    for (int i = 0; i < 257; ++i) AddLake(kLakes, -190000 + i * 1000, 0, -190000 + i * 1000 + 500, 500);
    Frame(300);
    Check(!w->spawns && Clean(), "DeepWaterBedSkip: more water than the table holds: all of it left alone");
    Reset();
    Lake l = AddLake(kLakes, -50000, -50000, 50000, 50000);
    Frame(6);
    // the level leaves with its water and our sheet: everything dies at once, between two calls
    Kill(l.actor);
    Kill(l.comp);
    Kill(w->sheets[0]);
    Kill(At<Fake*>(w->sheets[0], 0x298));
    w->water.clear();
    Frame(40);
    DeepWaterBedTestInfo info;
    DeepWaterBedTestState(&info);
    Check(!info.bodies && !info.covers && Clean(), "DeepWaterBedSkip: a level that goes takes its sheet along; no call on what is dead");
    NewWorldOutside();
    Camera(0, 0, 1000);
    Lake n = AddLake(kLakes, -50000, -50000, 50000, 50000);
    Frame(40);
    Check(Shown() == 1 && WhyOf(n) == kOk && w->spawns == 2 && Clean(), "DeepWaterBedSkip: a new world gets its own sheets");
    // out of the world but not unloaded, and back
    const std::vector<Fake*> list = w->water;
    w->water.clear();
    Frame(31);
    bool ok = !Shown() && Covers() == 1;
    w->water = list;
    Frame(35);
    Check(ok && Shown() == 1 && w->spawns == 2 && Clean(), "DeepWaterBedSkip: a level taken out of the world and put back keeps its sheet");
    // the water moves: a new sheet at the new place, never moved while drawn
    SetXf(n.comp, 0, 0, 300);
    SetXf(n.info, 0, 0, 300);
    SetXf(n.zoneMesh, 0, 0, 300);
    SetBox(n.comp, -5e4, -5e4, 5e4, 5e4, 0, 320);
    SetOutline(n, -5e4, -5e4, 5e4, 5e4, 300, 300);
    Frame(40);
    ok = Shown() == 1 && w->spawns == 3 && Dead(w->sheets[1]) && At<Xf>(At<Fake*>(w->sheets[2], 0x298), kXf).t[2] == 300 - 660;
    Check(ok && Clean(), "DeepWaterBedSkip: moved water gets a new sheet at its new level");
    // somebody destroys ours, and something else takes its place in the object array
    Kill(At<Fake*>(w->sheets[2], 0x298));
    Kill(w->sheets[2]);
    const int32_t index = At<int32_t>(w->sheets[2], 0x0C);
    Put(Item(index), 0, w->black);
    Put(Item(index), 8, 0);
    Frame(40);
    ok = !Covers() || w->spawns == 3;
    w->ms += 11000;
    Frame(40);
    Check(ok && Shown() == 1 && w->spawns == 4 && Clean(), "DeepWaterBedSkip: a sheet destroyed by somebody else is made again after 10 s; its old place in the array is not touched");
    // the water's actor alone goes: our sheet goes too
    Kill(n.actor);
    Kill(n.comp);
    Put(w->sheets[3], 0x140, static_cast<void*>(nullptr));
    w->water.clear();
    Frame(40);
    Check(Dead(w->sheets[3]) && !Covers() && Clean(), "DeepWaterBedSkip: water that is removed takes its sheet along");

    const auto fails = [](bool World::*what, bool leavesActor) {
        Reset();
        AddLake(kLakes, -50000, -50000, 50000, 50000);
        w->*what = true;
        for (int i = 0; i < 8; ++i) {
            Frame(40);
            w->ms += 11000;
        }
        bool gone = true;
        for (Fake* s : w->sheets) gone &= Dead(s);
        return w->spawns == 3 && gone && !Covers() && (w->sheets.size() == 3) == leavesActor && Clean();
    };
    Check(fails(&World::spawnFails, false), "DeepWaterBedSkip: the engine makes no actor: three tries, then left alone");
    Check(fails(&World::wrongLevel, true), "DeepWaterBedSkip: a sheet in another level: destroyed at once, three tries");
    Check(fails(&World::stickyShadow, true), "DeepWaterBedSkip: a setting that does not stay: destroyed at once, three tries");
    Reset();
    AddLake(kLakes, -50000, -50000, 50000, 50000);
    w->black->b[0x138] = 0x02;
    Frame(60);
    Check(!w->spawns && Clean(), "DeepWaterBedSkip: a black material that is not one-sided: no sheets");
    Reset();
    AddLake(kLakes, -50000, -50000, 50000, 50000);
    w->keepBlackAway = true;
    Frame(60);
    ok = !w->spawns && w->loads == 1;
    w->keepBlackAway = false;
    Frame(6);
    Check(ok && Shown() == 1 && Clean(), "DeepWaterBedSkip: the black material is asked for once and used when it is there");
    Reset();
    l = AddLake(kLakes, -50000, -50000, 50000, 50000);
    AddLake(kLakes, 100000, -50000, 150000, 50000);
    Put(l.zone, 0x2A8, 1);
    Frame(60);
    Check(Covers() == 1 && Shown() == 1 && w->spawns == 1 && Clean(), "DeepWaterBedSkip: water its zone does not draw gets no sheet and does not hold up the next");
    // the outlines are exchanged between a body's check and the making of its sheet (up to a round of all bodies later)
    Reset();
    {
        std::vector<Lake> some;
        for (int i = 0; i < 6; ++i) some.push_back(AddLake(kLakes, -200000 + i * 30000, 0, -200000 + i * 30000 + 5000, 5000));
        w->spawnFails = true;
        w->loading = 1;
        Frame(10);
        w->spawnFails = false;
        w->ms += 11000;
        for (const Lake& s : some) {
            Kill(s.mesh);
            Fake* const other = New(w->cls[L"StaticMesh"], L"WaterInfoMesh_1", s.actor);
            memcpy(other->b + kMeshBox, s.mesh->b + kMeshBox, 48);
            Put(s.info, 0x5B0, other);
        }
        Frame(1);
        ok = Covers() <= 1 && Clean();
        Frame(20);
        Check(ok && Covers() == 6 && Shown() == 6 && Clean(), "DeepWaterBedSkip: an outline exchanged since the body was checked is not used; the new one is");
    }
    // a call into the game faults while the sheet is drawn
    Reset();
    l = AddLake(kLakes, -50000, -50000, 50000, 50000);
    Frame(6);
    ok = Shown() == 1;
    w->faults = true;
    Frame(1);
    {
        const int calls = w->setVisible, made = w->spawns;
        const bool hidden = !(At<Fake*>(w->sheets[0], 0x298)->b[0x1A0] & 0x20);
        w->faults = false;
        Frame(50);
        DeepWaterBedTestState(&info);
        Check(ok && hidden && info.fault && !Shown() && w->setVisible == calls && w->spawns == made, "DeepWaterBedSkip: a call that fails: the sheets are hidden, then nothing more");
    }
    Reset(false);
    AddLake(kLakes, -50000, -50000, 50000, 50000);
    Frame(200);
    Check(!DeepWaterBedTestState(&info) && info.failed && !w->spawns, "DeepWaterBedSkip: a field that is not where the game's code reads it: nothing is done");
    Reset();
    Frame(300);
    Check(!w->spawns && !w->setVisible && Clean(), "DeepWaterBedSkip: a world without water: nothing is made");
    AddLake(kLakes, -50000, -50000, 50000, 50000);
    Frame(40);
    Check(Shown() == 1 && Clean(), "DeepWaterBedSkip: water loaded later, with names that did not exist before: a sheet");
}

static void Run(const GameModule& game)
{
    uint8_t* chain = nullptr;
    const uint8_t* const at = DeepWaterBedFind(game, &chain);
    Check(at && !chain && (game.timeDateStamp != 0xF19077A4u || at - game.base == 0x332AD20) && (reinterpret_cast<uintptr_t>(at) & 7) <= 3,
          "DeepWaterBedSkip: UWorld::SendAllEndOfFrameUpdates found once, its entry can be written in one step");
    char first[128] = "";
    const int missing = DeepWaterBedNamesMissing(game, first, sizeof first);
    if (missing) printf("  DeepWaterBedSkip: %d names not in the exe, the first: %s\n", missing, first);
    Check(!missing, "DeepWaterBedSkip: every function, parameter and property it asks for has its name in the exe");
    Rules();
    SheetAndCamera();
    Gates();
    Life();
    DeepWaterBedTestSetup(nullptr);
    for (Fake* f : w->objects) _aligned_free(f);
    delete w;
    w = nullptr;
}

}  // namespace bedtest

static void DeepWaterBedRun(const GameModule& game) { bedtest::Run(game); }
