// Self-test of WaterReflectionFogFix (waterfog 2026-12-21, S-153 / S-121, #123), included by selftest.cpp: the call and every
// field found by pattern at the known places (build 19115871), the installed call, and the rules on fake views and buffers.
#pragma once

static void WaterReflectionFogRun(const GameModule& game)
{
    using namespace opf;
    WaterReflectionFogSites s;
    const char* const why = WaterReflectionFogFind(game, &s);
    printf("  waterfog: %s\n", why ? why : "found");
    Check(!why, "waterfog: the reflection tracer's parameter call, the pass, the fog buffer and the volumetric fog question found");
    if (!why && game.timeDateStamp == 0xF19077A4u)
        Check(s.call - game.base == 0x1F92FB8 && s.params - game.base == 0x200F870 && s.createFog - game.base == 0x1D82F50 &&
                  s.shouldFog - game.base == 0x1DA60B0 && s.hardware - game.base == 0x1F4ABD0 &&
                  reinterpret_cast<const uint8_t*>(s.hardwareVariable) - game.base == 0x9183780 && reinterpret_cast<const uint8_t*>(s.volumetricFog) - game.base == 0x8DD35B0 &&
                  s.screenCompare && s.screenCompare - game.base == 0x1F9304E && reinterpret_cast<const uint8_t*>(s.screenTraces) - game.base == 0x8DCF188 &&
                  s.viewFog == 0xAD60 && s.traceDistance == 0x1FF4 && s.sceneFogData == 0x3AD0 && s.sceneFogNum == 0x3AD8,
              "waterfog: call exe+0x1F92FB8 to exe+0x200F870, fog +0xAD60 and trace distance +0x1FF4 in a view, fogs +0x3AD0 in a scene (Steam 19115871)");
    Check(why || s.traceDistance, "waterfog: the view's trace distance setting found (indoors is told by it)");
    const int bad = WaterReflectionFogTestLogic();
    if (bad) printf("  waterfog: failed cases 0x%X\n", bad);
    Check(bad == 0, "waterfog: water only; start distance, cut-off, no fog, no volumetric fog, a buffer that is not as expected (fakes)");
    Check(why || s.screenCompare, "watertrace: the tracer's screen trace question found");
    if (why || !s.screenCompare) return;
    const std::vector<uint8_t> compareWas(s.screenCompare, s.screenCompare + 16);
    // WaterReflectionRayTraced=2 (2026-12-22)
    Check(s.rangeCall != nullptr, "waterfog 2: the ray generation's distance call, the radiance cache flag and the picture colour question found");
    if (s.rangeCall && game.timeDateStamp == 0xF19077A4u)
        Check(s.rangeCall - game.base == 0x1F8A59F && s.maxDistance - game.base == 0x1F2ACA0 && s.sampleColorRead - game.base == 0x1F93067 &&
                  reinterpret_cast<const uint8_t*>(s.sampleColor) - game.base == 0x8DCF1A8,
              "waterfog 2: call exe+0x1F8A59F to exe+0x1F2ACA0, picture colour exe+0x1F93067 (Steam 19115871)");
    const uint64_t badRange = WaterReflectionRangeTestLogic();
    if (badRange) printf("  waterfog 2: failed cases 0x%llX\n", badRange);
    Check(badRange == 0, "waterfog 2: level 2: water only; radiance cache, software Lumen, no screen traces, haze start, switched while playing; indoors every level leaves the pass alone; the sky's light asked for by the water's pass outdoors with ray hits that stand, not by land, glass, indoors, software Lumen or level 0 (fakes)");
    const std::vector<uint8_t> rangeWas(s.rangeCall ? s.rangeCall - 0x20 : s.call, (s.rangeCall ? s.rangeCall - 0x20 : s.call) + 0x40);
    const std::vector<uint8_t> colorWas(s.screenCompare + 25, s.screenCompare + 41);
    const std::vector<uint8_t> before(s.call - 0x20, s.call + 0x20);
    Check(!InstallWaterReflectionFog(false) && !memcmp(before.data(), s.call - 0x20, 0x40), "waterfog: not installed once the game runs");
    Check(InstallWaterReflectionFog(true), "waterfog: installed");
    if (s.rangeCall) {
        Check(s.rangeCall[0] == 0xE8 && !game.text.Contains(RipTarget(s.rangeCall, 1, 5)) && !memcmp(rangeWas.data(), s.rangeCall - 0x20, 0x20) &&
                  !memcmp(rangeWas.data() + 0x25, s.rangeCall + 5, 0x1B),
              "waterfog 2: the ray generation's distance call goes to our stub, nothing else changed");
        const uint8_t* const color = RipTarget(s.sampleColorRead, 2, 6);
        Check(s.sampleColorRead[0] == 0x8B && s.sampleColorRead[1] == 0x0D && !memcmp(colorWas.data() + 6, s.sampleColorRead + 6, 10) &&
                  (color < game.base || color >= game.base + game.sizeOfImage) && *reinterpret_cast<const int32_t*>(color) == *s.sampleColor,
              "waterfog 2: the picture colour question reads our number, which holds the game's value");
        Check(WaterReflectionRangeTestStub(RipTarget(s.rangeCall, 1, 5)), "waterfog 2: the installed stub: view, pass and radiance cache flag arrive, the distance comes back");
    }
    const uint8_t* const stub = RipTarget(s.call, 1, 5);
    const uint8_t code[] = {0x48, 0x8B, 0x45, 0x98, 0x48, 0x89, 0x44, 0x24, 0x38, 0xFF, 0x25, 0, 0, 0, 0};
    Check(s.call[0] == 0xE8 && !game.text.Contains(stub) && !memcmp(stub, code, sizeof code) && !memcmp(before.data(), s.call - 0x20, 0x20) &&
              !memcmp(before.data() + 0x25, s.call + 5, 0x1B),
          "waterfog: only the call's target changed; the stub hands on the tracer's reflection parameters");
    Check(WaterReflectionFogTestStub(stub), "waterfog: the installed stub run once: the six arguments and the tracer's reflection parameters arrive");
    Check(WaterFarWorldTest(game), "waterfarworld: nothing patched by the haze fix alone; the far height's read leads to our number; the variable is held for a scene of ours and put back after; other passes, a scene that is not ours, the haze fix off, level 0, level 2, the console's value, somebody else's value, no variable yet, unreadable, 60 drawn frames without a scene; bytes put back");
    {
        uint32_t rva[2] = {}, o[15] = {};
        const char* const badFind = FarListFind(game, rva, o);
        if (!badFind)
            printf("  farlist: call exe+0x%X of exe+0x%X; view: lines +%X, culling +%X, init data +%X; entries +%X; scene: ray tracing scene +%X, objects +%X, places +%X, proxies +%X, bounds +%X, "
                   "flags +%X, group numbers +%X; object: cached entry +%X, balls +%X, smallest +%X; view: a bit per object +%X\n",
                   rva[0], rva[1], o[0], o[1], o[2], o[3], o[4], o[5], o[6], o[7], o[8], o[9], o[10], o[11], o[12], o[13], o[14]);
        Check(!badFind, badFind ? badFind : "farlist: the scene init task's call, the build function and every offset found once and in the known order");
        const char* const badRun = FarListTestRun();
        Check(!badRun, badRun ? badRun : "farlist: the three sets, the ring at 300 m, the limit, the gate; a made-up scene counted without a write; in place against twins; the memory of where trees lie; single pieces; the sweep and its reasons; refusals; key 0 touches nothing");
        const char* const badWrite = FarListTestWrite();
        Check(!badWrite, badWrite ? badWrite : "farwrite: key 0 writes not one byte; in place against twins, byte for byte; shade bit only if the group has it; land twins with own matrices 1.5 m lower; "
                                               "command lines copied; both lists grown with the engine's allocator; all or nothing for every refusal; two frames in a row, a scene that shrinks, asked "
                                               "twice; the test forms; with RtDeadInstanceTrim; the second hook's repeated tests, 48 new groups per scene, kept sets; "
                                               "WaterFarLandFit: 0 the same bytes, 1 and 2 a second land twin at the land's own height, all or nothing");
        uint32_t wrva[4] = {}, wo[3] = {};
        const char* const badFindWrite = badFind ? badFind : FarListFindWrite(game, wrva, wo);
        if (!badFindWrite)
            printf("  farwrite: gather task's call exe+0x%X of exe+0x%X; FMemory::Malloc exe+0x%X, Free exe+0x%X; view: hidden objects +%X / +%X, show only +%X\n", wrva[0], wrva[1], wrva[2], wrva[3], wo[0], wo[1], wo[2]);
        Check(!badFindWrite, badFindWrite ? badFindWrite : "farwrite: the gather task's call, the gather function's head, one GMalloc for Malloc and Free, the view's hidden-object sets found");
        const char* const badInstall = badFind ? badFind : FarListTestInstall();
        Check(!badInstall, badInstall ? badInstall : "farlist: both calls lead to stubs (the closure handed on; the second hook), off after the install, the keys' values; bytes put back");
    }
    const uint8_t* const number = RipTarget(s.screenCompare, 3, 7);
    Check((number < game.base || number >= game.base + game.sizeOfImage) && !memcmp(compareWas.data(), s.screenCompare, 3) && !memcmp(compareWas.data() + 7, s.screenCompare + 7, 9) &&
              *reinterpret_cast<const int32_t*>(number) == *s.screenTraces,
          "watertrace: the tracer's compare reads our number, which holds the game's value; nothing else changed");
    // the ini's three levels; a player's 1 keeps its meaning, and any other value counts as 1, as before there was a 2
    {
        wchar_t dir[MAX_PATH], file[MAX_PATH];
        GetTempPathW(MAX_PATH, dir);
        swprintf_s(file, L"%sopf-waterfog-%lu.ini", dir, GetCurrentProcessId());
        bool ok = true;
        for (const auto& [text, want] : {std::pair<const wchar_t*, int>{L"0", 0}, {L"1", 1}, {L"2", 2}, {L"3", 1}, {L"-1", 1}, {L"x", 0}}) {
            ok = WritePrivateProfileStringW(L"Fixes", L"WaterReflectionRayTraced", text, file) && LoadConfig(file).waterReflectionRayTraced == want && ok;
        }
        DeleteFileW(file);
        Check(ok && LoadConfig(file).waterReflectionRayTraced == Config().waterReflectionRayTraced,
              "waterfog: WaterReflectionRayTraced 0 / 1 / 2 from the ini, anything else as 1, no key = the default");
    }
    Check(InstallWaterReflectionFog(true) && RipTarget(s.call, 1, 5) == stub, "waterfog: a second installation changes nothing");
    const char* const badStart = WaterFarStartTest(game);
    Check(!badStart, badStart ? badStart : "waterfarstart: WaterFarTrees and RayHitSunReach go into the game only with WaterReflectionFogFix on and WaterReflectionRayTraced not 0 at the start; "
                                           "else not one byte of the game's code changes; water switched on later: one line, a restart; either key or the water switched off and on live; the values from an ini file");
    const char* const badSky = WaterSkyLightTest(game);
    Check(!badSky, badSky ? badSky : "waterskylight: the reflection tracer's one question for the lighting mode found, a changed byte in any place refused with nothing written; only the call's target changes; only a ray "
                                     "traced water pass outdoors in a scene with a sky light, and only mode 2 becomes 3; the pass after it is the game's; switched in play; bytes put back");
}
