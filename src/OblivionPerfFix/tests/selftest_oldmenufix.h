// ItemSortMemo / ItemTileFast self-test (oldmenufix / tilefastbuild 2026-12-11), included by selftest.cpp: the old engine's
// container list build sites are found by their patterns at the known places on the mapped exe (build 19115871), the
// build's window has the shape both keys rely on (checked with a small x64 length decoder on any build where the patterns
// are found), and the logic works with fakes. Nothing is installed.
#pragma once

// x64 instruction length for compiler code (legacy prefixes, REX, one-byte, 0F / 0F38 / 0F3A, VEX); 0 = not decoded.
// Mirrors our offline decoder script, which matched capstone on 19,941 instructions of 405 functions (one 'out').
static size_t OmfModrmLen(const uint8_t* m)
{
    const uint8_t mod = m[0] >> 6, rm = m[0] & 7;
    size_t n = 1;
    if (mod == 3) return n;
    if (rm == 4) {
        ++n;
        if (mod == 0 && (m[1] & 7) == 5) n += 4;
    } else if (mod == 0 && rm == 5) n += 4;
    if (mod == 1) n += 1;
    else if (mod == 2) n += 4;
    return n;
}
static size_t OmfInsnLen(const uint8_t* b)
{
    const uint8_t* p = b;
    bool op16 = false, w = false;
    for (;;) {
        const uint8_t x = *p;
        if (x == 0x66 || x == 0x67 || x == 0xF0 || x == 0xF2 || x == 0xF3 || x == 0x2E || x == 0x36 || x == 0x3E || x == 0x26 ||
            x == 0x64 || x == 0x65) {
            if (x == 0x66) op16 = true;
            ++p;
        } else break;
    }
    if (*p >= 0x40 && *p <= 0x4F) w = (*p++ & 8) != 0;
    const uint8_t op = *p++;
    const size_t iz = op16 ? 2 : 4;
    auto len = [&](size_t extra) { return static_cast<size_t>(p - b) + extra; };
    if (op == 0xC4 || op == 0xC5) {  // VEX
        unsigned map = 1;
        if (op == 0xC5) p += 1;
        else map = p[0] & 0x1F, p += 2;
        const uint8_t vop = *p++;
        if (map == 1 && vop == 0x77) return len(0);
        return len(OmfModrmLen(p) + (map == 3 ? 1 : 0));
    }
    if (op == 0x0F) {
        const uint8_t o2 = *p++;
        if (o2 == 0x38) { ++p; return len(OmfModrmLen(p)); }
        if (o2 == 0x3A) { ++p; return len(OmfModrmLen(p) + 1); }
        if (o2 >= 0x80 && o2 <= 0x8F) return len(4);
        static const uint8_t noModrm[] = {0x05, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0E, 0x37, 0x77, 0xA0, 0xA1, 0xA2, 0xA8,
                                          0xA9, 0xAA};
        if (o2 >= 0x30 && o2 <= 0x35) return len(0);  // wrmsr, rdtsc, rdmsr, rdpmc, sysenter, sysexit
        for (uint8_t x : noModrm)
            if (o2 == x) return len(0);
        if (o2 >= 0xC8 && o2 <= 0xCF) return len(0);
        static const uint8_t imm8[] = {0x70, 0x71, 0x72, 0x73, 0xA4, 0xAC, 0xBA, 0xC2, 0xC4, 0xC5, 0xC6};
        size_t extra = OmfModrmLen(p);
        for (uint8_t x : imm8)
            if (o2 == x) extra += 1;
        return len(extra);
    }
    if (op < 0x40) {
        const uint8_t lo = op & 7;
        if (lo <= 3) return len(OmfModrmLen(p));
        if (lo == 4) return len(1);
        if (lo == 5) return len(iz);
        return len(0);
    }
    if (op >= 0x50 && op <= 0x5F) return len(0);
    if (op == 0x63) return len(OmfModrmLen(p));
    if (op == 0x68) return len(iz);
    if (op == 0x69) return len(OmfModrmLen(p) + iz);
    if (op == 0x6A) return len(1);
    if (op == 0x6B) return len(OmfModrmLen(p) + 1);
    if (op >= 0x6C && op <= 0x6F) return len(0);
    if (op >= 0x70 && op <= 0x7F) return len(1);
    if (op == 0x80 || op == 0x82 || op == 0x83) return len(OmfModrmLen(p) + 1);
    if (op == 0x81) return len(OmfModrmLen(p) + iz);
    if (op >= 0x84 && op <= 0x8F) return len(OmfModrmLen(p));
    if (op >= 0x90 && op <= 0x9F) return len(0);
    if (op >= 0xA0 && op <= 0xA3) return len(8);
    if (op == 0xA8) return len(1);
    if (op == 0xA9) return len(iz);
    if (op >= 0xA4 && op <= 0xAF) return len(0);
    if (op >= 0xB0 && op <= 0xB7) return len(1);
    if (op >= 0xB8 && op <= 0xBF) return len(w ? 8 : iz);
    if (op == 0xC0 || op == 0xC1 || op == 0xC6) return len(OmfModrmLen(p) + 1);
    if (op == 0xC7) return len(OmfModrmLen(p) + iz);
    if (op == 0xC2) return len(2);
    if (op == 0xC3 || op == 0xC9 || op == 0xCB || op == 0xCC) return len(0);
    if (op == 0xC8) return len(3);
    if (op == 0xCD) return len(1);
    if ((op >= 0xD0 && op <= 0xD3) || (op >= 0xD8 && op <= 0xDF)) return len(OmfModrmLen(p));
    if ((op >= 0xE0 && op <= 0xE7) || op == 0xEB) return len(1);
    if (op == 0xE8 || op == 0xE9) return len(4);
    if (op >= 0xEC && op <= 0xEF) return len(0);
    if (op == 0xF4 || op == 0xF5 || (op >= 0xF8 && op <= 0xFD)) return len(0);
    if (op == 0xF6 || op == 0xF7) {
        const uint8_t reg = (p[0] >> 3) & 7;
        return len(OmfModrmLen(p) + (reg <= 1 ? (op == 0xF6 ? 1 : iz) : 0));
    }
    if (op == 0xFE || op == 0xFF) return len(OmfModrmLen(p));
    return 0;
}
// The branch an instruction makes: 1 = direct jump / jcc (target set), 2 = return, 3 = indirect jump, 0 = none.
static int OmfBranch(const uint8_t* b, size_t l, const uint8_t** target)
{
    const uint8_t* p = b;
    while (*p == 0x66 || *p == 0x67 || *p == 0xF2 || *p == 0xF3 || *p == 0x2E || *p == 0x3E || *p == 0x64 || *p == 0x65) ++p;
    if (*p >= 0x40 && *p <= 0x4F) ++p;
    const uint8_t op = *p;
    if ((op >= 0x70 && op <= 0x7F) || op == 0xEB || (op >= 0xE0 && op <= 0xE3)) {
        *target = b + l + static_cast<int8_t>(b[l - 1]);
        return 1;
    }
    if (op == 0xE9 || (op == 0x0F && p[1] >= 0x80 && p[1] <= 0x8F)) {
        int32_t rel;
        memcpy(&rel, b + l - 4, 4);
        *target = b + l + rel;
        return 1;
    }
    if (op == 0xC3 || op == 0xC2) return 2;
    if (op == 0xFF && (((p[1] >> 3) & 7) == 4 || ((p[1] >> 3) & 7) == 5)) return 3;
    return 0;
}
// The .pdata entry that begins at fn: its end (nullptr if none).
static uint8_t* OmfFunctionEnd(const GameModule& game, const uint8_t* fn)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(game.base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game.base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    const auto* table = reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(game.base + dir.VirtualAddress);
    const uint32_t rva = static_cast<uint32_t>(fn - game.base);
    for (size_t i = 0; i < dir.Size / sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY); ++i)
        if (table[i].BeginAddress == rva) return game.base + table[i].EndAddress;
    return nullptr;
}
// The window [begin, end] of the list build: decoded from the function's start to its .pdata end with every patched site on
// an instruction start; inside [begin, end) no return, no indirect jump, no jump that leaves [begin, end]; outside it no
// jump into (begin, end]. So a build that passed its begin always reaches its end, and nothing reaches a site without
// passing its begin (review sortmemorev S3-4 / point 2).
// walk (if set): the 7-byte walk patch (two instructions replaced): no direct branch may land inside it (review tilefastrev S2-2).
static void OldMenuWindowShape(const GameModule& game, uint8_t* fn, uint8_t* begin, uint8_t* end, std::initializer_list<uint8_t*> sites,
                               uint8_t* walk = nullptr)
{
    uint8_t* const fnEnd = OmfFunctionEnd(game, fn);
    bool decoded = fnEnd != nullptr, inside = true, outside = true, intoWalk = false;
    size_t onBoundary = 0;
    uint8_t* p = fn;
    while (decoded && p < fnEnd) {
        const size_t l = OmfInsnLen(p);
        if (!l) {
            decoded = false;
            break;
        }
        for (uint8_t* s : sites)
            if (s == p) ++onBoundary;
        const uint8_t* t = nullptr;
        const int br = OmfBranch(p, l, &t);
        if (walk && br == 1 && t > walk && t < walk + 7) intoWalk = true;
        if (p >= begin && p < end) {
            if (br == 2 || br == 3 || (br == 1 && (t < begin || t > end))) inside = false;
        } else if (br == 1 && t > begin && t <= end) outside = false;
        p += l;
    }
    decoded = decoded && p == fnEnd && onBoundary == sites.size();
    Check(decoded, "container list window: the build decodes from its start to its .pdata end, every patched site on an instruction start");
    Check(decoded && inside, "container list window: no return, indirect jump or jump out between the begin and the end call");
    Check(decoded && outside, "container list window: no jump from outside into the window (every path to a site passes the begin)");
    if (walk) Check(decoded && !intoWalk, "container list window: no jump lands inside the re-use walk's 7 patched bytes");
}

static void OldMenuFixRun(const GameModule& game)
{
    ItemSortMemoSites s;
    const bool sortFound = ItemSortMemoFind(game, &s);
    ItemTileFastSites t;
    const bool tileFound = ItemTileFastFind(game, &t);
    if (game.timeDateStamp == 0xF19077A4u) {
        Check(sortFound && s.function == game.base + 0x675C060, "ItemSortMemo: the container item list build is found once, at exe+0x675C060");
        Check(sortFound && s.begin == game.base + 0x675C133 && s.beginTarget == game.base + 0x6778B00,
              "ItemSortMemo: the build's first emptying point is the call of exe+0x6778B00 at exe+0x675C133");
        Check(sortFound && s.healthNew == game.base + 0x675C421 && s.healthList == game.base + 0x675C439 && s.health == game.base + 0x6641350,
              "ItemSortMemo: the insertion scan's two condition calls (exe+0x675C421 / exe+0x675C439) reach exe+0x6641350");
        Check(sortFound && s.end == game.base + 0x675D20E && s.endTarget == game.base + 0x6759970,
              "ItemSortMemo: the build's last emptying point is the call of exe+0x6759970 at exe+0x675D20E");
        Check(tileFound && t.listBuild == game.base + 0x675C060 && t.count == game.base + 0x675C642 && t.hasTrait == game.base + 0x66F27F0,
              "ItemTileFast: the stale-marking loop's has-trait call (exe+0x675C642 -> exe+0x66F27F0) in the list build");
        Check(tileFound && t.walk == game.base + 0x675C85F && t.marker == game.base + 0x861AEA4,
              "ItemTileFast: the re-use walk's start at exe+0x675C85F, compared with the stale mark -99 at exe+0x861AEA4");
        Check(tileFound && t.create == game.base + 0x675C94E && t.tileMaker == game.base + 0x675A2F0 && t.inst == game.base + 0x675A41E &&
                  t.instFn == game.base + 0x66F9590,
              "ItemTileFast: the new-tile call exe+0x675C94E -> exe+0x675A2F0, its item template call exe+0x675A41E -> exe+0x66F9590");
        Check(tileFound && t.dfs == game.base + 0x66F255A && t.dfsFn == game.base + 0x66F5550 && t.lookup == game.base + 0x66F2470,
              "ItemTileFast: the name look-up exe+0x66F2470's search call exe+0x66F255A -> exe+0x66F5550");
    } else {
        Check(true, "ItemSortMemo / ItemTileFast: unknown build, pattern search only");
    }
    if (sortFound) {
        if (tileFound)
            OldMenuWindowShape(game, s.function, s.begin, s.end, {s.begin, s.healthNew, s.healthList, s.end, t.count, t.walk, t.create}, t.walk);
        else OldMenuWindowShape(game, s.function, s.begin, s.end, {s.begin, s.healthNew, s.healthList, s.end});
    } else if (tileFound) {  // ItemSortMemo's own patterns not found: still check ItemTileFast's sites in the shared window
        ContainerListWindowSites w;
        if (ContainerListWindowFind(game, &w))
            OldMenuWindowShape(game, w.function, w.begin, w.end, {w.begin, w.end, t.count, t.walk, t.create}, t.walk);
        else Check(true, "container list window: not found (ItemTileFast stays off), no shape to check");
    }
    const int sortFail = ItemSortMemoTestLogic();
    Check(sortFail == 0, "ItemSortMemo: remember per build / forget at begin and end / off / full / other thread / verify with a fake");
    if (sortFail) printf("    failed checks (bits): 0x%X\n", sortFail);
    const int winFail = ContainerListWindowTestLogic();
    Check(winFail == 0, "container list window: begin / end per build, nested or unended builds close the window (both keys stock)");
    if (winFail) printf("    failed checks (bits): 0x%X\n", winFail);
    const int tileFail = ItemTileFastTestLogic();
    Check(tileFail == 0, "ItemTileFast: every look-up of a fake menu gives the game's search's answer (player-named items, duplicates, "
                         "refresh builds, off, other thread, tripwire)");
    if (tileFail) printf("    failed checks (bits): 0x%X\n", tileFail);
    const int thunkFail = ItemTileFastTestThunks();
    Check(thunkFail == 0, "ItemTileFast: the count and walk thunks run (counted per window, skip only armed with an empty start, flags kept)");
    if (thunkFail) printf("    failed checks (bits): 0x%X\n", thunkFail);
}
