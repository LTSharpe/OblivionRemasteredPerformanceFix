// WaterRaySortGroups / RtDeadInstanceTrim / LightShaftZeroSkip self-test (S-046), included by selftest.cpp: the places on the mapped
// exe, a changed byte near each one, who calls the hooked functions, every rule on fakes, the install with every byte put back.
#pragma once

// How often a call (E8) in the exe's code leads to `target`.
static int GpuNextCallers(const GameModule& game, uint32_t target)
{
    int n = 0;
    const uint8_t* const to = game.base + target;
    for (const uint8_t* p = game.text.begin; p + 5 <= game.text.end; ++p) {
        if (*p != 0xE8) continue;
        int32_t rel;
        memcpy(&rel, p + 1, 4);
        n += p + 5 + rel == to;
    }
    return n;
}

static void GpuNextRun(const GameModule& game)
{
    uint32_t sort[3] = {}, dead[3] = {}, shaft[4] = {};
    const char* why = WaterRaySortFind(game, sort);
    Check(!why, why ? why : "WaterRaySortGroups: two calls and the group count pass found");
    why = RtDeadTrimFind(game, dead);
    Check(!why, why ? why : "RtDeadInstanceTrim: two calls, the function and the layout found");
    why = LightShaftSkipFind(game, shaft);
    Check(!why, why ? why : "LightShaftZeroSkip: two calls, the settings and the layout found");
    if (game.timeDateStamp == 0xF19077A4u) {  // build 19115871
        Check(sort[0] == 0x1F890DA && sort[1] == 0x1F74986 && sort[2] == 0x1F78B10, "WaterRaySortGroups: the places read by hand");
        Check(dead[0] == 0x220309A && dead[1] == 0x2204B26 && dead[2] == 0x2207A40, "RtDeadInstanceTrim: the places read by hand");
        Check(shaft[0] == 0x1D603DC && shaft[1] == 0x1D60E45 && shaft[2] == 0x8DCED34 && shaft[3] == 0x917CFDC, "LightShaftZeroSkip: the places read by hand");
        Check(GpuNextCallers(game, 0x2207A40) == 2, "RtDeadInstanceTrim: no third call of the function");
        const auto two = [&](uint32_t number, uint32_t handed) { return MatchesAt(game.base + number, ParsePattern("41 B9 02 00 00 00")) && MatchesAt(game.base + handed, ParsePattern("45 0F B6 C1")); };
        Check(two(0x2203070, 0x220307A) && two(0x2204AE6, 0x2204B10), "RtDeadInstanceTrim: both calls name 2 layers (base and decals)");
        Check(GpuNextCallers(game, 0x1F37960) == 1 && GpuNextCallers(game, 0x1F36DF0) == 1, "LightShaftZeroSkip: no second call of either function");
        Check(GpuNextCallers(game, 0x1F60160) == 1 && GpuNextCallers(game, 0x1F739D0) == 5, "WaterRaySortGroups: one sort, five lists of rays");
        // the two buffers' names: the exe has each once, and the function that makes the ray list uses them
        const auto has = [&](const wchar_t* name) {
            const size_t bytes = (wcslen(name) + 1) * 2;
            for (const uint8_t* p = game.rdata.begin; p + bytes <= game.rdata.end; p += 2)
                if (*p == 'L' && !memcmp(p, name, bytes)) return true;
            return false;
        };
        Check(has(L"Lumen.Reflections.CompactTracingIndirectArgs") && has(L"Lumen.Reflections.CompactedTraceTexelAllocator"), "WaterRaySortGroups: the buffers' names are in the exe");
    }
    // one changed byte: not found, so nothing is installed
    const auto changed = [&](uint32_t rva, int key) {
        uint8_t* const at = game.base + rva;
        const uint8_t old = *at, other = static_cast<uint8_t>(old ^ 0xFF);
        if (!WriteCode(at, std::span<const uint8_t>(&other, 1))) return false;
        uint32_t t[4];
        const bool refused = (key == 3 ? WaterRaySortFind(game, t) : key == 1 ? RtDeadTrimFind(game, t) : LightShaftSkipFind(game, t)) != nullptr;
        return WriteCode(at, std::span<const uint8_t>(&old, 1)) && refused;
    };
    Check(changed(sort[0] - 1, 3) && changed(sort[1] - 1, 3) && changed(sort[2] + 4, 3), "WaterRaySortGroups: another call, sort or group count pass: refused");
    Check(changed(dead[0] - 2, 1) && changed(dead[1] - 2, 1) && changed(dead[2] + 10, 1), "RtDeadInstanceTrim: another call or function: refused");
    Check(changed(shaft[0] - 1, 2) && changed(shaft[1] - 1, 2), "LightShaftZeroSkip: another call: refused");
    if (game.timeDateStamp == 0xF19077A4u) {  // places that are only read
        Check(changed(0x1F74939 + 1, 3) && changed(0x1F78E16 + 3, 3) && changed(0x1F78C1A, 3), "WaterRaySortGroups: another name, buffer or view: refused");
        Check(changed(0x2207DD3 + 3, 1) && changed(0x1D53029 + 3, 1) && changed(0x1D530CB + 3, 1), "RtDeadInstanceTrim: another group size or bit list: refused");
        Check(changed(0x1F37982 + 4, 2) && changed(0x1F379F8 + 3, 2) && changed(0x1E932FA + 2, 2) && changed(0x1F37A82 + 2, 2) && changed(0x1F37018 + 2, 2), "LightShaftZeroSkip: another setting, light list or light: refused");
        Check(changed(0x1F37E00 + 3, 2) && changed(0x21CA93A + 2, 2) && changed(0x21CB927 + 2, 2) && changed(0x1F1C781 + 3, 2), "LightShaftZeroSkip: another place of the shading's old picture or its mark: refused");
    }
    uint32_t t[4];
    Check(!WaterRaySortFind(game, t) && !RtDeadTrimFind(game, t) && !LightShaftSkipFind(game, t), "WaterRaySortGroups, RtDeadInstanceTrim, LightShaftZeroSkip: found again with the bytes put back");
    why = WaterRaySortTestRun();
    Check(!why, why ? why : "WaterRaySortGroups: the added pass, and everything that switches it off");
    why = RtDeadTrimTestRun();
    Check(!why, why ? why : "RtDeadInstanceTrim: every cut, what stays, and what switches it off");
    why = LightShaftSkipTestRun();
    Check(!why, why ? why : "LightShaftZeroSkip: 32 frames, lights, views, the sun's place, and what switches it off");
    why = WaterRaySortTestInstall();
    Check(!why, why ? why : "WaterRaySortGroups: installed off, both calls lead to their hooks, bytes put back");
    why = RtDeadTrimTestInstall();
    Check(!why, why ? why : "RtDeadInstanceTrim: installed off, both calls lead to the hook, bytes put back");
    why = LightShaftSkipTestInstall();
    Check(!why, why ? why : "LightShaftZeroSkip: installed off, both calls lead to their hooks, the game's projection, bytes put back");
}
