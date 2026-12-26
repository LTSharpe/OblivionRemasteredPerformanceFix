// RayHitSunReach self-test (S-153 / S-157), included by selftest.cpp after selftest_rayhitcloud.h (GpuNextCallers of selftest_gpunext.h):
// the places on the mapped exe, a changed byte in each store the key relies on, the ray's length against values worked out by hand, the entries
// before and after as the shaders read them, everything that switches it off, the install alone and in both orders with the real RayHitCloudShade, both keys on one list.
#pragma once

static void SunReachRun(const GameModule& game)
{
    uint32_t at[2] = {};
    const char* why = RayHitSunReachFind(game, at);
    Check(!why, why ? why : "RayHitSunReach: the light list's call, its writer, the stores of arrow and sizes found");
    const auto changed = [&](uint32_t rva) {
        uint8_t* const p = game.base + rva;
        const uint8_t old = *p, other = static_cast<uint8_t>(old ^ 0xFF);
        if (!WriteCode(p, std::span<const uint8_t>(&other, 1))) return false;
        uint32_t t[2];
        const bool refused = RayHitSunReachFind(game, t) != nullptr;
        return WriteCode(p, std::span<const uint8_t>(&old, 1)) && refused;
    };
    if (game.timeDateStamp == 0xF19077A4u) {  // build 19115871, read by hand
        Check(at[0] == 0x2206689 && at[1] == 0x2220A00 && GpuNextCallers(game, 0x2220A00) == 1, "RayHitSunReach: the call and the writer read by hand, no second caller");
        Check(changed(0x2220B85 + 4) && changed(0x2220B8E + 2), "RayHitSunReach: the arrow in another place: refused");
        Check(changed(0x2220CFC + 4) && changed(0x2220D06 + 4) && changed(0x2220D10 + 4), "RayHitSunReach: a size in another place: refused");
        Check(changed(0x2220D6C + 2) && changed(0x2220B75 + 3) && changed(0x2220B71 + 3), "RayHitSunReach: another type or entry size: refused");
    }
    if (!why) Check(changed(at[0] - 2) && changed(at[0] + 5), "RayHitSunReach: another call: refused");
    uint32_t t[2];
    Check(!RayHitSunReachFind(game, t), "RayHitSunReach: found again with the bytes put back");
    why = RayHitSunReachTestNumbers();
    Check(!why, why ? why : "RayHitSunReach: the ray's length by the sun's height, without a jump, never over 600 m up");
    why = RayHitSunReachTestRun();
    Check(!why, why ? why : "RayHitSunReach: only the low sun's arrow and sizes; way and shine as before, the start at most 0.04 cm nearer (hair, fur and thatch cards: not tested here); off when the list is not as known");
    why = RayHitSunReachTestInstall();
    Check(!why, why ? why : "RayHitSunReach: installed off, alone and in both orders with the real RayHitCloudShade, both on one list in both orders, bytes put back");
}
