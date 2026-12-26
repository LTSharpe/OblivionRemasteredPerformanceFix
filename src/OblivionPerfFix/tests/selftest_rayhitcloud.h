// RayHitCloudShade self-test (S-153 / S-157), included by selftest.cpp: the places on the mapped exe, a changed byte in each of them,
// who calls the hooked functions, the numbers against values worked out by hand, every rule on a made-up renderer, the install with
// every byte put back. Uses GpuNextCallers of selftest_gpunext.h.
#pragma once
#include "../src/render/ray_light_list.h"

static void RayHitCloudRun(const GameModule& game)
{
    const char* const list = RayLightListTestRun(game);  // the one hook at the light list, shared by the keys that change it
    Check(!list, list ? list : "the light list's hook: the engine's function first, each key once, another mod's hook refused, bytes put back");
    uint32_t at[10] = {};
    const char* why = RayHitCloudShadeFind(game, at);
    Check(!why, why ? why : "RayHitCloudShade: the light list, the cloud maps, the engine's answer and the copy found");
    if (game.timeDateStamp == 0xF19077A4u) {  // build 19115871, read by hand
        Check(at[0] == 0x242F9EA && at[1] == 0x242FA00 && at[2] == 0x2206689, "RayHitCloudShade: the three calls read by hand");
        Check(at[3] == 0x2439360 && at[4] == 0x26AC2A0 && at[5] == 0x7287418, "RayHitCloudShade: the functions read by hand");
        Check(at[6] == 0xBBF8 && at[7] == 0xAD0 && at[8] == 0x2568 && at[9] == 0x1ABA, "RayHitCloudShade: the view's places read by hand");
        Check(GpuNextCallers(game, 0x2220A00) == 1 && GpuNextCallers(game, 0x2416500) == 2, "RayHitCloudShade: one light list for rays, two cloud maps");
    }
    // one changed byte: not found, so nothing is installed
    const auto changed = [&](uint32_t rva) {
        uint8_t* const p = game.base + rva;
        const uint8_t old = *p, other = static_cast<uint8_t>(old ^ 0xFF);
        if (!WriteCode(p, std::span<const uint8_t>(&other, 1))) return false;
        uint32_t t[10];
        const bool refused = RayHitCloudShadeFind(game, t) != nullptr;
        return WriteCode(p, std::span<const uint8_t>(&old, 1)) && refused;
    };
    if (!why) {
        Check(changed(at[0] - 1) && changed(at[2] - 2) && changed(at[2] + 5), "RayHitCloudShade: another call: refused");
        Check(changed(at[3] + 10) && changed(at[4] + 10), "RayHitCloudShade: another answer or copy pass: refused");
    }
    if (game.timeDateStamp == 0xF19077A4u) {  // places that are only read
        Check(changed(0x2220B00 + 14) && changed(0x2220B5C + 22) && changed(0x2220B91 + 24) && changed(0x2220C08 + 27), "RayHitCloudShade: another light, entry size, view place or colour in the list: refused");
        Check(changed(0x24393D2 + 3) && changed(0x24393D2 + 21) && changed(0x243945C + 28) && changed(0x243945C + 38) && changed(0x24394C2 + 3), "RayHitCloudShade: another cloud map, depth or matrix in the engine's answer: refused");
        Check(changed(0x2417184 + 15) && changed(0x241653B + 1) && changed(0x24166A4 + 3) && changed(0x24166D5 + 6), "RayHitCloudShade: another map, view, graph or format where the map is made: refused");
        Check(changed(0x1CDCCA5 + 13) && changed(0x1CDCCCC + 3) && changed(0x26AC38B + 7) && changed(0x26AC3F0 + 1), "RayHitCloudShade: another texture description, rectangle or flag: refused");
        Check(changed(0x265BF70 + 27) && changed(0x2660F30 + 3) && changed(0x265C00F + 13), "RayHitCloudShade: another way to read a copy back: refused");
    }
    uint32_t t[10];
    Check(!RayHitCloudShadeFind(game, t), "RayHitCloudShade: found again with the bytes put back");
    why = RayHitCloudShadeTestNumbers();
    Check(!why, why ? why : "RayHitCloudShade: the map's packed form, the picture's formula, the 30 points, the value taken of them");
    why = RayHitCloudShadeTestRun();
    Check(!why, why ? why : "RayHitCloudShade: which light, which view, late copies, jumps and gaps, and everything that switches it off");
    why = RayHitCloudShadeTestInstall();
    Check(!why, why ? why : "RayHitCloudShade: installed off, the three calls lead to their hooks, bytes put back");
}
