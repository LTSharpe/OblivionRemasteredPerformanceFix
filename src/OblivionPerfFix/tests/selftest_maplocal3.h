// Self-test of ScreenshotReadbackKeep, CaptureFsrCopySkip and TransientHeapKeepMB (maplocal3 2026-12-16, S-051), included by
// selftest.cpp: what each needs of the exe found by pattern at the known places (build 19115871), and the rules on fakes.
#pragma once

static void MapLocal3Run(const GameModule& game)
{
    using namespace opf;
    const bool known = game.timeDateStamp == 0xF19077A4u;
    const auto logic = [](int bad, const char* what) {
        if (bad) printf("  %s: failed cases 0x%X\n", what, bad);
        return bad == 0;
    };
    // ScreenshotReadbackKeep
    if (known) Check(SaveThumbTestReuse(game.base + 0x2655C50), "readbackkeep: the engine's EnqueueCopy (exe+0x2655C50) uses the staging texture it has");
    if (known) Check(!SaveThumbTestReuse(game.base + 0x2650B00), "readbackkeep: another function is refused");
    Check(logic(SaveThumbTestReadbackKeep(), "readbackkeep"), "readbackkeep: kept, used again, another size, not mapped, another format, switched off (fakes)");
    // CaptureFsrCopySkip: FSR's PostRenderOpaque by the same bytes water_info.cpp finds it
    const auto fsr = FindAll(game.text, ParsePattern("40 55 56 57 41 57 48 8D AC 24 18 FF FF FF"));
    Check(fsr.size() == 1, "capfsr: FSR's PostRenderOpaque found once");
    if (fsr.size() == 1) {
        CaptureFsrSites s;
        const char* const why = CaptureFsrFind(game, fsr[0], &s);
        printf("  capfsr: %s\n", why ? why : "found");
        Check(!why, "capfsr: the walk over the views, the capture flag and the engine's question for an upscaler found");
        if (!why && known)
            Check(s.capture == 0x1ABA && s.family == 0x10 && s.upscaler == 0x118 && s.passConfig - game.base == 0x21DA8B0,
                  "capfsr: capture flag +0x1ABA, family +0x10, its upscaler +0x118, GetMainTAAPassConfig exe+0x21DA8B0 (Steam 19115871)");
        Check(CaptureFsrFind(game, s.passConfig ? s.passConfig : fsr[0] + 0x400, &s) != nullptr, "capfsr: another function is refused");
    }
    Check(logic(CaptureFsrSkipTestLogic(), "capfsr"), "capfsr: left out only for captures without an upscaler (fake views)");
    // TransientHeapKeepMB
    TransientHeapKeepSites t;
    const char* const why = TransientHeapKeepFind(game, &t);
    printf("  heapkeep: %s\n", why ? why : "found");
    Check(!why, "heapkeep: the clean-up, its age test, its lock, its table slots and Acquire found");
    if (!why && known) {
        bool d3d12 = false;  // the table FD3D12TransientHeapCache's constructor writes: exe+0x7263280, the clean-up in its second slot
        for (int i = 0; i < t.slotCount; ++i) d3d12 |= reinterpret_cast<uint8_t*>(t.slots[i]) - game.base == 0x7263288;
        Check(t.collect - game.base == 0x1CBFB00 && t.acquire - game.base == 0x1CBD632 && t.slotCount == 3 && d3d12,
              "heapkeep: clean-up exe+0x1CBFB00 in three table slots, D3D12's among them, Acquire exe+0x1CBD600 (Steam 19115871)");
    }
    Check(logic(TransientHeapKeepTestLogic(), "heapkeep"), "heapkeep: what is kept, what goes, the order of use and the budget rule (a fake cache)");
}
