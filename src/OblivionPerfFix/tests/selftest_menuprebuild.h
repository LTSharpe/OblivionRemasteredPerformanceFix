// MenuPrebuildLoad self-test (S-051 P2, worker menuprebuild 2026-12-11), included by selftest.cpp: discovery on the mapped
// exe (build 19115871: UWidget::TakeWidget exe+0x2BC1BE0, TakeWidget_Private exe+0x2BC1C20, MyGCWidget +0x? from
// GetCachedWidget, the input getters from VAltarMenu::OnInputMethodChanged exe+0x48C2BD0), then the loading-screen state
// machine with a fake freeze mode, fade counter, build and drop (built once from a loading screen's 30th frame; held in the
// world; let go after the hand-out once the pool holds it; an unused tree let go at the next loading screen's start; no
// build once the fade-to-game started; none with the key off).
#pragma once
namespace menuprebuild {

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t *take = nullptr, *priv = nullptr, *gs = nullptr, *gt = nullptr;
    int gc = -1;
    const char* why = MenuPrebuildDiscover(game, &take, &priv, &gc, &gs, &gt);
    if (why) printf("    menu prebuild: %s not found\n", why);
    Check(!why && take == game.base + 0x2BC1BE0 && priv == game.base + 0x2BC1C20 && gc > 0 && (gc & 7) == 0 &&
              gs == game.base + 0x397EB00 && gt == game.base + 0x2E6CC30,
          "menu prebuild: TakeWidget exe+0x2BC1BE0 -> TakeWidget_Private exe+0x2BC1C20, MyGCWidget offset, input getters "
          "exe+0x397EB00 / exe+0x2E6CC30 (one match each)");
    const int steps = MenuPrebuildTestSteps();
    Check(steps == 0, "menu prebuild: one build from a loading screen's 30th frame, held in the world, let go after the hand-out, "
                      "an unused tree let go at the next loading screen, none after the fade started or with the key off");
    const int oldHints = MenuOldHintTestSteps();
    Check(oldHints == 0, "menu old hints (MenuOldHintDrop): the last menu's button hints taken out before the menu's build by the footer's own clean-up, "
                         "filled again by the menu's own refresh if the open did not; a changed function, a missing name or a menu on screen: as the game");
    Check(MenuOldHintFind(game), "menu old hints (MenuOldHintDrop): the hint's native clean-up code found (where it keeps its action's own text)");
    const int unused = MenuUnusedPageTestSteps();
    Check(unused == 0, "menu unused page (MenuUnusedPageDrop): pages left in the menu's switcher taken out before its build only when the page "
                       "asked for is not among them, by the menu's own argument-less clean-up; else, or with a name missing, as the game");
}

}  // namespace menuprebuild
