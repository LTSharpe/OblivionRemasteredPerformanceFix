// CaptureShadowPoolKeep self-test (maplocal 2026-12-15, S-051), included by selftest.cpp: the call and the texture's field found by
// their patterns at the known places on the mapped exe (build 19115871), and the wrapper's rules on a fake texture pool (key off = made
// anew; on = the same texture back and the reference counts right; another manager, no virtual shadow maps, another size,
// switched off while held, another world, no world view yet, no world view after it, a loading screen). Nothing is installed.
#pragma once

static void CaptureShadowPoolRun(const GameModule& game)
{
    using namespace opf;
    CaptureShadowPoolSites s;
    const char* const why = CaptureShadowPoolFind(game, &s);
    printf("  capshadow: %s\n", why ? why : "found");
    Check(!why, "capshadow: the shadow map set-up's call and the page texture's field found");
    if (!why && game.timeDateStamp == 0xF19077A4u) {
        Check(s.call - game.base == 0x1D5C07E && s.initialize - game.base == 0x242FB10, "capshadow: call exe+0x1D5C07E, set-up exe+0x242FB10 (Steam 19115871)");
        Check(s.field == 0xB0, "capshadow: the page texture at +0xB0 of the cache");
    }
    const int logic = CaptureShadowPoolTestLogic();
    if (logic) printf("  capshadow: failed cases 0x%X\n", logic);
    Check(logic == 0, "capshadow: the wrapper on a fake texture pool");
}
