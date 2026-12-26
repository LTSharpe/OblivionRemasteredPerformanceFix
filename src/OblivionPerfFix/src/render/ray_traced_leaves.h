// RayTracedLeavesFix (S-157), the self-test's way in: see ray_traced_leaves.cpp.
#pragma once

#include "common.h"
#include "leaf_mesh_buffers.h"

namespace opf {

// ---- self-test (what main.cpp calls is in common.h) ----
enum class LeavesOutcome : uint8_t {
    kOff,       // the fix has turned itself off, or the game does not use ray tracing
    kOrdinary,  // not a mesh this looks at
    kHealthy,   // looked at; no section lost its leaves
    kRefused,   // looked at; left as the game made it for a reason that is counted
    kRepaired,
    kNotRead,   // looked at; a cluster with more than three materials: counted by itself
};
struct LeavesTestHooks {
    leaf::EngineMemory engine;                   // stands in for FMemory; the vertex arrays' vtables are then the test's own
    bool (*rayTracing)() = nullptr;              // stands in for IsRayTracingAllowed
    void* (*workAlloc)(size_t bytes) = nullptr;  // 16-byte aligned; null: the real one
    void (*workFree)(void* block) = nullptr;
    const wchar_t* dumpFolder = nullptr;         // lab: LeafDump
    unsigned long gameThread = 0;                // the id of the game thread
};
struct LeavesTestCounts {
    uint64_t glanced = 0, many = 0;       // healthy without decoding; more than three materials in a cluster
    uint64_t onGameThread = 0, elsewhere = 0, longestOnGameThread = 0, longestElsewhere = 0;  // calls of the hook; ticks
};
void RayTracedLeavesTestReset(const LeavesTestHooks* hooks);          // forgets everything; nullptr = back to the real functions
LeavesOutcome RayTracedLeavesTestVisit(uint8_t* mesh);                // the hook's body
void RayTracedLeavesTestHook(uint8_t* mesh, const uint8_t* archive);  // the hook as the stub calls it
uint32_t RayTracedLeavesTestCount(const char* reason);                // how often a mesh was left for this reason
LeavesTestCounts RayTracedLeavesTestCounted();
bool RayTracedLeavesTestTurnedOff();
const char* RayTracedLeavesTestProve(const GameModule& game, const uint8_t** isAllowed);  // nullptr = the exe's code fits
uint8_t* RayTracedLeavesTestPatched(uint8_t* saved);                  // after an install: the site and its 7 original bytes

}  // namespace opf
