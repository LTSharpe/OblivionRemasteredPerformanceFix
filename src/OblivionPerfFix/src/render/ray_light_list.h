// The light list for rays (UE: CreateRayTracingLightData -> SetupRaytracingLightDataPacked): one entry of 128 bytes per light, written by the
// engine once for each frame's ray tracing scene. render/ray_light_list.cpp owns the one hook right after that; keys that change the list register here.
#pragma once
#include "common.h"

namespace opf {

struct RayLightIndices { const int32_t* data; int32_t num, max; };     // the lights, as places in Scene.Lights
struct RayLightEntries { uint8_t* data; int32_t num; };
struct RayLightList {                                                  // what the engine's function was called with, after its return
    void* graph;
    const uint8_t* scene;
    const RayLightIndices* lights;
    const uint8_t* view;
    const uint32_t* count;                                             // entries written
    const RayLightEntries* entries;
};
constexpr size_t kRayLightEntry = 0x80, kRayLightWriterSpan = 0x440;   // an entry's size; how far the writer's code goes

using RayLightListFn = void (*)(const RayLightList& list);
enum class RayLightListUser {
    Clouds,
    SunReach,
    Count
};
struct RayLightListSites { uint8_t *call = nullptr, *writer = nullptr; };

const char* RayLightListFind(const GameModule& game, RayLightListSites* out);  // nullptr = found; also when the hook is in already
// The first fix that asks writes the hook, a later one is only added. fn may run at once: that fix's own switch must be off. False = nothing changed.
bool HookRayLightList(const RayLightListSites& s, RayLightListUser user, RayLightListFn fn);
bool RayLightListLeadsTo(RayLightListUser user, RayLightListFn fn);    // self-test: the call leads to the hook, the hook to the engine's function and to fn
bool UnhookRayLightList();                                             // self-test: bytes put back, every user forgotten
const char* RayLightListTestRun(const GameModule& game);               // self-test: nullptr = pass

}  // namespace opf
