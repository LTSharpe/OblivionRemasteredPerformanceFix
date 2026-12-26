// TabPageAhead self-test (tabpage 2026-12-24, S-051), included by selftest.cpp: its two places on the mapped exe (build 19115871), a changed
// byte = not found, switched on without the hook it needs = off with one line, then the page change with fakes. It patches nothing.
#pragma once
namespace tabpage {

using namespace opf;

inline void Run(const GameModule& game)
{
    TabPageSites s;
    const bool ok = TabPageFindSites(game, &s);
    Check(ok && s.keys == 0xB8 && reinterpret_cast<uint8_t*>(s.removeAt) == game.base + 0x3259DF0 && reinterpret_cast<uint8_t*>(s.bind) == game.base + 0x3241880,
          "tab page ahead: the input component's old-style key events at +0xB8 (0x60 each), removed by exe+0x3259DF0, bound by exe+0x3241880");
    if (!ok) return;
    for (const uint32_t at : {0x3242D10u + 88, 0x2BEAE2Fu + 24}) {  // an entry of another size; a widget's input component elsewhere in the code
        uint8_t* const p = game.base + at;
        const uint8_t was = *p, odd = static_cast<uint8_t>(was ^ 0x08);
        WriteCode(p, std::span<const uint8_t>(&odd, 1));
        Check(!TabPageFindSites(game, &s) && s.keys == 0 && !s.removeAt && !s.bind, "tab page ahead: a changed byte is not found, nothing is used");
        WriteCode(p, std::span<const uint8_t>(&was, 1));
    }
    Check(TabPageFindSites(game, &s), "tab page ahead: found again with the byte back");
    Check(TabPageLiveSwitchTest(1, false) == 0 && LogContains("[tabpage] TabPageAhead is on, but the hook it needs") &&
              LogContains("(it takes a restart, with NpcCreationPacing not 0)"),
          "tab page ahead: without the hook of the page's create it stays off, with one line in the log that names the key it needs");
    const int steps = TabPageAheadTestSteps();
    Check(steps == 0, "tab page ahead (TabPageAhead) with fakes: made after 0.1 s of a press or at once after a click, not for pages passed over, not when the menu closes, only with room in the frame, before "
                      "the map's maker; old-style key events held and bound again once by the game's function; every change = the game's own; not understood = off for the session");
    const int parts = TabPagePartsTestSteps();
    Check(parts == 0, "tab page ahead, its smaller parts with fakes: key hints one per quiet frame and only as many as were asked for, let go at settings, device, language, world and closing; item rows in the waiting page's own list part, "
                      "gone with their page; other classes, UE4SS or anything not understood = the game's own; the figure's refresh waits only between Character and Inventory");
    const int slate = TabPageSlateTestSteps();
    Check(slate == 0, "tab page ahead, the waiting page's Slate (TabPageSlateAhead) with fakes: built one frame after the page and only with room, held calls made at each subtree's take in the game's order, "
                      "a subtree not taken or a page let go, changed or refused = given back; UE4SS, value 0, a stopped Slate key = the page as before; the map's own set untouched; public build = off");
    const int cont = ContainerAheadTestSteps();
    Check(cont == 0, "container menu (ContainerSlateAhead) with fakes: rows, key hints and drawing objects made after a close, one kind per frame and only with room; handed out at the next opening, held calls made in the "
                     "game's order; loading screen, world, device, setting, key off, UE4SS, another menu object, a part taken or added to by something else = given back, the game's own; the menu's own root flag never "
                     "touched; the map's and the tab page's sets untouched; public build = off");
}

}  // namespace tabpage
