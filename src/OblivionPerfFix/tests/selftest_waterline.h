// WaterLineGate self-test, included by selftest.cpp: FindWaterLine and the engine sites on the mapped exe, then the gate
// with fake objects (world, physics-volume list, GUObjectArray, character, owner, capsule) and a fake FindWaterLine.
#pragma once

namespace wlg {
alignas(16) uint8_t g_world[0x1000], g_mc[0x1300], g_owner[0x400], g_root[0x300], g_cap[0x600], g_array[0x40];
alignas(16) uint8_t g_vol[4][0x300], g_brush[4][0x140];
alignas(16) uint8_t g_items[24 * 8];
uint8_t* g_chunks[1];
uint8_t g_weak[4][8];
void* g_vtable[0x700 / 8];
int g_origCalls = 0, g_cylCalls = 0;
uint32_t g_origResult = 0xBF800000u;  // what the fake game function writes to +0x1230
constexpr uint32_t kPending = 0x400;

void FakeOrig(uint8_t* mc)
{
    ++g_origCalls;
    memcpy(mc + 0x1230, &g_origResult, 4);
}
void FakeCyl(void*, float* r, float* h) { ++g_cylCalls; *r = 1; *h = 2; }

template <class T> void Put(uint8_t* p, T v) { memcpy(p, &v, sizeof v); }

void Reset()
{
    memset(g_world, 0, sizeof g_world); memset(g_mc, 0, sizeof g_mc); memset(g_owner, 0, sizeof g_owner);
    memset(g_root, 0, sizeof g_root); memset(g_cap, 0, sizeof g_cap); memset(g_array, 0, sizeof g_array);
    memset(g_vol, 0, sizeof g_vol); memset(g_brush, 0, sizeof g_brush); memset(g_items, 0, sizeof g_items);
    g_chunks[0] = g_items;
    Put<uint8_t**>(g_array + 0x10, g_chunks);
    Put<int32_t>(g_array + 0x24, 8);
    g_vtable[0x640 / 8] = reinterpret_cast<void*>(&FakeCyl);
    Put<void**>(g_owner, g_vtable);
    Put<uint8_t*>(g_owner + 0x1A0, g_root);
    Put<uint8_t*>(g_owner + 0x330, g_cap);
    Put<double>(g_root + 0x280, 1000.0); Put<double>(g_root + 0x288, 2000.0); Put<double>(g_root + 0x290, 500.0);
    Put<double>(g_cap + 0x2B0, 1.0); Put<float>(g_cap + 0x5C0, 90.0f);
    Put<uint8_t*>(g_mc + 0xB0, g_world); Put<uint8_t*>(g_mc + 0x180, g_owner);
    Put<float>(g_mc + 0x1148, 0.0f); Put<float>(g_mc + 0x1144, 200.0f);  // line z 410 -> 210
    Put<uint32_t>(g_mc + 0x1230, 0x12345678u);
    Put<uint8_t*>(g_world + 0x218, &g_weak[0][0]);
    Put<int32_t>(g_world + 0x220, 0);
    for (int i = 0; i < 4; ++i) {
        // volume i at object index i + 1, serial 7 + i; brush at +0x2B0, bounds at +0x108
        Put<int32_t>(g_weak[i], i + 1); Put<int32_t>(g_weak[i] + 4, 7 + i);
        uint8_t* const item = g_items + 24 * (i + 1);
        Put<uint8_t*>(item, g_vol[i]); Put<int32_t>(item + 16, 7 + i);
        Put<uint8_t*>(g_vol[i] + 0x2B0, g_brush[i]);
    }
    g_origCalls = g_cylCalls = 0;
    g_origResult = 0xBF800000u;
}
// volume i: water or not, box centre and half size
void Volume(int i, bool water, double cx, double cy, double cz, double ex, double ey, double ez)
{
    g_vol[i][0x2DC] = water ? 1 : 0;
    double b[7] = {cx, cy, cz, ex, ey, ez, ex + ey + ez};
    memcpy(g_brush[i] + 0x108, b, sizeof b);
}
uint32_t Line() { uint32_t v; memcpy(&v, g_mc + 0x1230, 4); return v; }
uint64_t g_frame = 1;
void Call() { opf::WaterLineGateTestSetFrame(++g_frame); opf::WaterLineGateTestCall(g_mc); }  // one call, a new frame
void CallSameFrame() { opf::WaterLineGateTestCall(g_mc); }

void WaterLineSelfTest(const opf::GameModule& game)
{
    char why[128] = "";
    uint8_t* const f = opf::WaterLineGateFind(game, why, sizeof why);
    Check(f && f - game.base == 0x4819A90, "waterline: FindWaterLine at exe+0x4819A90 with its body, AddPhysicsVolume, "
                                           "APhysicsVolume::EndPlay and UpdateBounds as expected");
    if (!f) printf("    (%s)\n", why);

    opf::WaterLineGateTestSetup(reinterpret_cast<void*>(&FakeOrig), g_array, kPending);
    // 1. key 1, no volumes: skipped like the game (-1 written, the owner's call made, no trace)
    Reset();
    opf::WaterLineGateTestSetMode(1);
    Call();
    Check(g_origCalls == 0 && Line() == 0xBF800000u && g_cylCalls == 1, "waterline: no volume: -1 and the owner call, no trace");
    // 2. a water volume far away (its box 300 units beside the line): skipped
    Reset();
    Put<int32_t>(g_world + 0x220, 2);
    Volume(0, true, 1400.0, 2000.0, 300.0, 100.0, 100.0, 100.0);   // x 1300..1500: 300 beside
    Volume(1, false, 1000.0, 2000.0, 300.0, 500.0, 500.0, 500.0);  // not water, on the line
    opf::WaterLineGateTestSetMode(1);
    Call();
    Check(g_origCalls == 0 && Line() == 0xBF800000u, "waterline: far water volume and a non-water volume on the line: skipped");
    // 3. the water volume's box touches the line (its top at z 215, the line ends at 210): the game's function runs
    Volume(0, true, 1000.0, 2000.0, 115.0, 100.0, 100.0, 100.0);
    Call();
    Check(g_origCalls == 1, "waterline: a water volume's box on the line: the game's trace runs");
    // 3b. within the 10-unit pad (top at z 205): still runs
    Volume(0, true, 1000.0, 2000.0, 105.0, 100.0, 100.0, 100.0);
    Call();
    Check(g_origCalls == 2, "waterline: a water volume 5 units below the line's end (inside the pad): the trace runs");
    // 3c. below the pad (top at z 195): skipped
    Volume(0, true, 1000.0, 2000.0, 95.0, 100.0, 100.0, 100.0);
    Call();
    Check(g_origCalls == 2, "waterline: a water volume 15 units below the line's end: skipped");
    // 4. a level pending visibility: the game's function runs
    Put<void*>(g_world + kPending, g_root);
    Call();
    Check(g_origCalls == 3, "waterline: a level being made visible: the trace runs");
    Put<void*>(g_world + kPending, nullptr);
    // 5. a stale weak pointer (serial changed) to a water volume on the line: ignored (its object is gone)
    Volume(0, true, 1000.0, 2000.0, 300.0, 100.0, 100.0, 100.0);
    Put<int32_t>(g_items + 24 * 1 + 16, 99);
    const int before5 = g_origCalls;
    Call();
    Check(g_origCalls == before5, "waterline: a stale list entry is not a volume");
    Put<int32_t>(g_items + 24 * 1 + 16, 7);
    // 6. a water volume without a box (zero extent) or a NaN location: the trace runs
    Volume(0, true, 1000.0, 9000.0, 300.0, 0.0, 0.0, 0.0);
    Call();
    Check(g_origCalls == before5 + 1, "waterline: a water volume with no box: the trace runs");
    Volume(0, true, 1400.0, 2000.0, 300.0, 100.0, 100.0, 100.0);
    Put<double>(g_root + 0x280, std::nan(""));
    Call();
    Check(g_origCalls == before5 + 2, "waterline: a NaN location: the trace runs");
    Put<double>(g_root + 0x280, 1000.0);
    // 7. key 0: the game's function always
    opf::WaterLineGateTestSetMode(0);
    const int before7 = g_origCalls;
    Call();
    Check(g_origCalls == before7 + 1, "waterline: key 0: the game's function");
    // 8. check mode: the game's function always runs; a skip prediction that meets water is counted
    opf::WaterLineGateTestVerifyDiff();
    opf::WaterLineGateTestSetMode(2);
    g_origResult = 0x42C80000u;  // 100.0: the fake game found water where the gate sees none
    Call();
    Check(g_origCalls == before7 + 2 && Line() == 0x42C80000u && opf::WaterLineGateTestVerifyDiff() == 1,
          "waterline: check mode runs the game's function and counts a difference");
    // 9. key 1: every 64th skip runs the game's function; a difference turns the gate off for the session
    Reset();
    opf::WaterLineGateTestSetup(reinterpret_cast<void*>(&FakeOrig), g_array, kPending);
    opf::WaterLineGateTestSetMode(1);
    for (int i = 0; i < 63; ++i) Call();
    const bool none63 = g_origCalls == 0;
    g_origResult = 0x42C80000u;
    Call();
    Check(none63 && g_origCalls == 1 && opf::WaterLineGateTestSelfOff(),
          "waterline: the 64th skip is checked against the game's function; a difference turns the gate off");
    Call();
    Check(g_origCalls == 2, "waterline: after a self-check difference every call is the game's");
    // 10. review revwl S3-8: no root, off thread, flagged entry, upward line, attach-parent bounds, first call, cache
    opf::WaterLineGateTestSetup(reinterpret_cast<void*>(&FakeOrig), g_array, kPending);
    opf::WaterLineGateTestSetMode(1);
    Reset();
    Put<int32_t>(g_world + 0x220, 1);
    Volume(0, true, 0.0, 0.0, -200.0, 50.0, 50.0, 50.0);  // around the origin, z -250..-150
    Put<uint8_t*>(g_owner + 0x1A0, nullptr);              // no root: the line is at (0,0), z -90 -> -290
    Call();
    Check(g_origCalls == 1, "waterline: no root component: the line at the origin, a water volume there: the trace runs");
    Volume(0, true, 0.0, 0.0, -400.0, 50.0, 50.0, 50.0);  // z -450..-350: below the line
    Call();
    Check(g_origCalls == 1, "waterline: no root component, water volume below the line: skipped");
    Put<uint8_t*>(g_owner + 0x1A0, g_root);
    opf::WaterLineGateTestSetOffThread(true);
    Call();
    Check(g_origCalls == 2, "waterline: not on the game thread: the game's function");
    opf::WaterLineGateTestSetOffThread(false);
    Put<int32_t>(g_items + 24 * 1 + 8, 0x20000000);  // Garbage flag, serial unchanged
    Call();
    Check(g_origCalls == 3, "waterline: a list entry flagged Garbage but still in its slot: unknown, the trace runs");
    Put<int32_t>(g_items + 24 * 1 + 8, 0);
    Put<float>(g_mc + 0x1144, -200.0f);                  // the line goes up: z 410 -> 610
    Volume(0, true, 1000.0, 2000.0, 650.0, 100.0, 100.0, 100.0);
    Call();
    Check(g_origCalls == 4, "waterline: a negative length (line upwards) meeting a water volume above: the trace runs");
    Volume(0, true, 1000.0, 2000.0, 800.0, 50.0, 50.0, 50.0);  // 750..850: above the line's top 610 + pad
    Call();
    Check(g_origCalls == 4, "waterline: a negative length, water volume beyond the line's top: skipped");
    Put<float>(g_mc + 0x1144, 200.0f);
    g_brush[0][0x1A2] = 1;
    Call();
    Check(g_origCalls == 5, "waterline: a brush whose bounds come from its attach parent: unknown, the trace runs");
    g_brush[0][0x1A2] = 0;
    opf::WaterLineGateTestSetRanOnce(false);
    Call();
    const int firstRuns = g_origCalls;
    Call();
    Check(firstRuns == 6 && g_origCalls == 6, "waterline: nothing skipped before the game's function has run once");
    // cache: in ONE frame the list's entry swapped for another (water) volume on the line: rebuilt, the trace runs
    Volume(0, false, 1000.0, 2000.0, 300.0, 100.0, 100.0, 100.0);  // volume 0 not water
    Volume(1, true, 1000.0, 2000.0, 300.0, 100.0, 100.0, 100.0);   // volume 1 water, on the line
    Call();
    const int c0 = g_origCalls;  // list = volume 0 only: skipped
    memcpy(g_weak[0], g_weak[1], 8);  // same Num, same data pointer, another volume
    CallSameFrame();
    Check(c0 == 6 && g_origCalls == 7, "waterline: the list's bytes changed inside a frame: resolved again, the trace runs");
    // cache: same frame, same list, the water volume moved onto / off the line: boxes are read on every call
    Volume(1, true, 5000.0, 2000.0, 300.0, 100.0, 100.0, 100.0);
    CallSameFrame();
    Volume(1, true, 1000.0, 2000.0, 300.0, 100.0, 100.0, 100.0);
    CallSameFrame();
    Check(g_origCalls == 8, "waterline: a water volume moved inside a frame: its box is read on every call");
    opf::WaterLineGateTestSetMode(0);
    opf::WaterLineGateTestSetup(nullptr, nullptr, 0);
}
}  // namespace wlg
