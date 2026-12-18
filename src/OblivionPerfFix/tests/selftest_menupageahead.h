// MenuPageAhead self-test (S-051 stage 2, worker menupageahead 2026-12-11), included by selftest.cpp: discovery on the
// mapped exe (build 19115871: UUserWidget::CreateInstanceInternal exe+0x2BE2950, one match of its prologue), then the
// loading-screen schedule and the hand-out rules with fakes (nothing in the world; from a loading screen's 30th frame one
// page per frame, inventory first, only pages opened this session; spares held in the world; hand-out only inside the
// player menu's open with the same class / arguments / world and an unnamed create, or at a tab switch with the lab bit;
// spares let go at the next loading screen's start and made again behind it; none once the fade started or with the key off).
#pragma once
namespace menupageahead {

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* create = nullptr;
    const char* why = MenuPageAheadDiscover(game, &create);
    if (why) printf("    menu page ahead: %s not found\n", why);
    Check(!why && create == game.base + 0x2BE2950, "menu page ahead: UUserWidget::CreateInstanceInternal exe+0x2BE2950 (one match)");
    const int steps = MenuPageAheadTestSteps();
    Check(steps == 0, "menu page ahead: pages made from a loading screen's 30th frame one per frame, held in the world, handed out "
                      "only at the open with the same arguments, let go at the next loading screen, none after the fade or key off");
    const int mapSteps = MapPageAheadTestSteps();
    Check(mapSteps == 0, "map page ahead (MapPageAhead): binds taken off at the build and put back at the end at the hand-out, "
                         "refused for any other change; idle-map rule (0.3 s, calm, 25 ms budget, one try per open; the estimate's slow sample set aside after 3 refused opens, gap doubling to 48 when slow again); allow-list in "
                         "mode 1; made behind a loading screen and in the open map, handed out, a changed spare made as stock; before the session's "
                         "first opening: read from the player menu, not at the title screen, not for a UI mod's classes, let go at a second "
                         "load or after half an hour, made again after an inventory and a door");
    // MenuHintAhead (S-051, mapshell): the footer hints made ahead on the same CreateInstanceInternal detour
    const int hintSteps = MenuHintAheadTestSteps();
    Check(hintSteps == 0, "menu hints ahead (MenuHintAhead): nothing before a stock open showed the hints; one spare per calm frame "
                          "end up to the open's count, none after a busy frame or behind a loading screen; handed out in order only "
                          "inside the open with the same arguments (the close's creates and other outer / world stock); let go at "
                          "a loading screen and with the key off");
    // MapPageSlateAhead (S-051 2b P2, mappagep2): the tail of TakeWidget_Private and SObjectWidget::ResetWidget, the same
    // offsets MapIconKeep reads; then the subtree choice, the held calls and their replay at the takes with fakes
    uint8_t* tail = nullptr;
    int sy = 0, rb = 0, rl = 0, wo = 0;
    const char* const smiss = MapPageSlateDiscover(game, &tail, &sy, &rb, &rl, &wo);
    if (smiss) printf("    map page Slate ahead: %s not found\n", smiss);
    int kgc = 0, ksy = 0, krb = 0, kde = 0, kwo = 0;
    const char* const kmiss = MapIconKeepTestSlateFind(game, &kgc, &ksy, &krb, &kde, &kwo);
    Check(!smiss && !kmiss && tail && sy == ksy && rb == krb && wo == kwo && rl != kde && tail[6] == 0xFF && tail[7] == 0x90 &&
              tail[18] == 0xFF && tail[19] == 0x90,
          "map page Slate ahead: TakeWidget_Private's tail (two FF 90 calls) and ResetWidget found once, offsets as MapIconKeep's");
    const int myOff = MapPageSlateMyOff(game, kgc);
    Check(myOff == kgc - 0x10, "map page Slate ahead: UWidget::MyWidget confirmed right before MyGCWidget in GetCachedWidget's body; "
                               "RebuildWidget's call (slot next to OnWidgetRebuilt) in TakeWidget_Private");
    const int slSteps = MapPageSlateTestSteps();
    Check(slSteps == 0, "map page Slate ahead (MapPageSlateAhead): clean subtrees chosen (excluded classes left to the open), "
                        "SynchronizeProperties / OnWidgetRebuilt held at the build and made at each root's take in stock order, "
                        "unadopted and dropped subtrees given back, a stray call stops the lever");
}

}  // namespace menupageahead
