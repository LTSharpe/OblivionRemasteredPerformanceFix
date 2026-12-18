// MapIconBuildOnce self-test (mapbuild4 2026-12-13, S-051), included by selftest.cpp after selftest_oldmenufix.h (uses
// its x64 length decoder): the thirteen sites are found by their patterns at the known places on the mapped exe (build
// 19115871), the two multi-byte patches sit on instruction starts with no branch into their replaced bytes, and the
// logic and the teardown thunk work with fakes. Nothing is installed.
#pragma once

// No direct branch inside fn (decoded from its start to its .pdata end) lands in (at, at + len); at is an instruction start.
static bool MboPatchClean(const GameModule& game, uint8_t* fn, uint8_t* at, size_t len, bool* onStart)
{
    uint8_t* const fnEnd = OmfFunctionEnd(game, fn);
    *onStart = false;
    if (!fnEnd) return false;
    bool clean = true;
    for (uint8_t* p = fn; p < fnEnd;) {
        const size_t l = OmfInsnLen(p);
        if (!l) return false;
        if (p == at) *onStart = true;
        const uint8_t* t = nullptr;
        if (OmfBranch(p, l, &t) == 1 && t > at && t < at + len) clean = false;
        p += l;
    }
    return clean;
}

static void MapBuildOnceRun(const GameModule& game)
{
    MapIconBuildOnceSites s;
    const bool found = MapIconBuildOnceFind(game, &s);
    if (game.timeDateStamp == 0xF19077A4u) {
        uint8_t* const b = game.base;
        Check(found && s.ui == b + 0x65D74D0 && s.show == b + 0x65D95BD && s.showFn == b + 0x66FB900,
              "MapIconBuildOnce: the interface update exe+0x65D74D0, its map on-show call exe+0x65D95BD -> exe+0x66FB900");
        Check(found && s.page2 == b + 0x65D96F8 && s.page4 == b + 0x65D9704 && s.pageFn == b + 0x6563550 && s.all == b + 0x65D9779 &&
                  s.allFn == b + 0x656C200,
              "MapIconBuildOnce: Set_Map_Page calls exe+0x65D96F8 / 0x65D9704 -> exe+0x6563550, all pages exe+0x65D9779 -> exe+0x656C200");
        Check(found && s.build == b + 0x6565BC0 && s.buildPage == b + 0x6563690 && s.buildCur == b + 0x65638A0,
              "MapIconBuildOnce: the marker build exe+0x6565BC0, called at exe+0x6563690 (Set_Map_Page) and exe+0x65638A0 (Update_Current_Page)");
        Check(found && s.tear == b + 0x65661C3 && s.resume == b + 0x65661FE,
              "MapIconBuildOnce: the teardown's 7 bytes at exe+0x65661C3, resumed at exe+0x65661FE past its list clear");
        Check(found && s.inst[0] == b + 0x6566271 && s.inst[1] == b + 0x65669FD && s.inst[2] == b + 0x6566D02 && s.inst[3] == b + 0x65673D1 &&
                  s.instFn == b + 0x66F9590,
              "MapIconBuildOnce: the four map_world_icon template calls -> exe+0x66F9590");
        Check(found && s.post == b + 0x6567A37 && s.postFn == b + 0x655B3B0,
              "MapIconBuildOnce: the icon list's post exe+0x6567A37 -> exe+0x655B3B0 (UpdateMapIconsHandler)");
        Check(found && s.fourth && s.upd == b + 0x65633B0 && s.updBuild == b + 0x65634ED && s.setF == b + 0x66F55C0 && s.setS == b + 0x66F5630 &&
                  s.buildEnd > s.post,
              "MapIconBuildOnce: the fourth build's call exe+0x65634ED in the page update exe+0x65633B0, trait setters exe+0x66F55C0 / 0x66F5630");
        if (found && !s.fourth) printf("    fourth build: %s\n", s.fourthWhy ? s.fourthWhy : "?");
    } else {
        Check(true, "MapIconBuildOnce: unknown build, pattern search only");
    }
    if (found) {
        bool onStart = false;
        const bool tearClean = MboPatchClean(game, s.build, s.tear, 7, &onStart);
        Check(tearClean && onStart, "MapIconBuildOnce: the teardown patch is on an instruction start, no branch into its 7 bytes");
        const bool uiClean = MboPatchClean(game, s.ui, s.ui, 7, &onStart);
        Check(uiClean && onStart, "MapIconBuildOnce: no branch into the interface update's first 7 bytes (entry detour)");
        // every rel32 call site is a call on an instruction start of its function
        bool sitesOk = true;
        for (uint8_t* site : {s.show, s.page2, s.page4, s.all, s.buildPage, s.buildCur, s.inst[0], s.inst[1], s.inst[2], s.inst[3], s.post}) {
            uint8_t* const fn = PrimaryFunction(game, site);
            bool start = false;
            if (site[0] != 0xE8 || !fn || !MboPatchClean(game, fn, site, 5, &start) || !start) sitesOk = false;
        }
        Check(sitesOk, "MapIconBuildOnce: the eleven call sites are calls on instruction starts, no branch into them");
        if (s.fourth) {
            uint8_t* const fn = PrimaryFunction(game, s.updBuild);
            bool start = false;
            const bool callOk = s.updBuild[0] == 0xE8 && fn == s.upd && MboPatchClean(game, fn, s.updBuild, 5, &start) && start;
            bool startF = false, startS = false;
            const bool setOk = MboPatchClean(game, s.setF, s.setF, 6, &startF) && startF && MboPatchClean(game, s.setS, s.setS, 6, &startS) && startS &&
                               OmfInsnLen(s.setF) == 2 && OmfInsnLen(s.setF + 2) == 4 && OmfInsnLen(s.setS) == 2 && OmfInsnLen(s.setS + 2) == 4;
            Check(callOk && setOk, "MapIconBuildOnce: the fourth build's call site on an instruction start; each setter's first 6 bytes are two "
                                   "whole instructions with no branch into them (entry detours)");
            // every call of the two setters from the build's main body lies inside [build, buildEnd)
            bool inRange = true;
            int calls = 0;
            for (uint8_t* p = s.build; p < s.buildEnd;) {
                const size_t l = OmfInsnLen(p);
                if (!l) {
                    inRange = false;
                    break;
                }
                if (l == 5 && p[0] == 0xE8 && (RipTarget(p, 1, 5) == s.setF || RipTarget(p, 1, 5) == s.setS)) ++calls;
                p += l;
            }
            Check(inRange && calls >= 50, "MapIconBuildOnce: the build's own trait-setter calls decode inside its .pdata range (63 in build 19115871)");
            if (game.timeDateStamp == 0xF19077A4u && calls != 63) printf("    setter calls in the build: %d\n", calls);
        }
    }
    const int logic = MapIconBuildOnceTestLogic();
    Check(logic == 0, "MapIconBuildOnce: one open keeps build 1's tiles for builds 2 and 3; no carry-over between updates; changed "
                      "count / template / list -> stock again; outside-block build, stranger child, two tiles per call, off, other "
                      "thread, nested update, a call without a tile; verify (re-use then stock re-run) equal, a stale trait found, a changed value equal; "
                      "other trait writes -> stock; fourth build: re-used once, aged, tile hash, conditional write, outside build, other thread, "
                      "verify, second open, mode 3, other call site, fewer markers, not installed, inside the same update");
    if (logic) printf("    failed checks (bits): 0x%X\n", logic);
    const int carry = MapTileCarryTestLogic();
    Check(carry == 0, "MapTileCarry: the record outlives the closed map and serves the next open's first build and the page builds "
                      "(renewed each time); refused for another writer's trait, a non-zero picture size, an extra child, the hover "
                      "tile, a new menu or parent; an outside build ends it; a refused page build records anew; a changed write "
                      "sequence -> stock; off / mode 3 as before; verify only at 3 opens carried (block, then page) equal; a page build "
                      "before the block; a same-update record refused; 1 -> 0 live; a page build on another thread; 1 -> 3 live; "
                      "a three-open chain whose third build changes its writes");
    if (carry) printf("    failed checks (bits): 0x%X\n", carry);
    const int thunk = MapIconBuildOnceTestThunk();
    Check(thunk == 0, "MapIconBuildOnce: the teardown thunk runs (game's teardown with its flags, or resumed past it with rbx = 0)");
    if (thunk) printf("    failed checks (bits): 0x%X\n", thunk);
}
