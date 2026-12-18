// MapCaptureAnimWakeFix self-test (menuanim 2026-12-13, S-051), included by selftest.cpp after selftest_mapcapture.h: the
// three sites and the component / world layout found on the mapped exe (build 19115871 places checked); the entry stub works
// on a copy of the game function's bytes in executable memory; CaptureScene's note and the render wrapper work with fakes.
// Nothing is installed.
#pragma once

static void MapAnimRun(const GameModule& game)
{
    MapCaptureAnimSites s;
    const char* const miss = MapCaptureAnimFind(game, &s);
    Check(!miss, "MapCaptureAnimWakeFix: UpdateComponentLastRenderTime, the render thread's scene capture call and its callee, "
                 "CaptureScene and the component / world layout found by pattern");
    if (miss) printf("    missing: %s\n", miss);
    if (!miss && game.timeDateStamp == 0xF19077A4u) {
        uint8_t* const b = game.base;
        Check(s.lrt == b + 0x21E8EB0 && s.rtCall == b + 0x22EA96C && s.deferred == b + 0x22E9BE0 && s.capture == b + 0x30691B0,
              "MapCaptureAnimWakeFix: UpdateComponentLastRenderTime exe+0x21E8EB0, capture call exe+0x22EA96C -> exe+0x22E9BE0, "
              "CaptureScene exe+0x30691B0");
        Check(s.trigCall[0] == b + 0x4844930 && s.trigCall[1] == b + 0x4844984,
              "MapCaptureAnimWakeFix: TriggerLocalMapMode's CaptureScene calls exe+0x4844930 / exe+0x4844984");
        Check(s.worldOff == 0xB0 && s.timeOff == 0x6C0 && s.lastOff == 0x384,
              "MapCaptureAnimWakeFix: component world +0xB0, UWorld::TimeSeconds +0x6C0, LastRenderTime +0x384");
    } else if (!miss) {
        Check(true, "MapCaptureAnimWakeFix: unknown build, pattern search only");
    }
    const int stub = MapCaptureAnimTestStub();
    Check(stub == 0, "MapCaptureAnimWakeFix: the entry stub runs the game's three writes unless a capture renders and the time is "
                     "a noted one (then nothing is written and the skip is counted); no owner actor handled as the game");
    if (stub) printf("    failed checks (bits): 0x%X\n", stub);
    const int logic = MapCaptureAnimTestLogic();
    Check(logic == 0, "MapCaptureAnimWakeFix: off passes; only the two local-map components (name number 0, with a world) are "
                      "noted; their render skips writes at their time only; same-frame captures share a slot; times older than "
                      "2 s and a live switch to 0 are not used; names not resolvable yet note nothing; the last four times kept; a call from Trigger's call sites (return address) and the exe's subobject name noted; with no menu freeze a named component is not noted (counted) but Trigger's call still is");
    if (logic) printf("    failed checks (bits): 0x%X\n", logic);
}
