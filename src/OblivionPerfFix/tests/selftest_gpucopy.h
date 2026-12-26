// FgCopySkip / NaniteReadbackTrim self-test (S-046), included by selftest.cpp: the sites on the mapped exe, a mismatch, the install with
// every byte put back, every condition and way back on fakes, the stubs as real code.
#pragma once

static void GpuCopyRun(const GameModule& game)
{
    uint32_t f[4] = {}, n[3] = {};
    const char* why = FgCopySkipFind(game, f);
    Check(!why && f[0] && f[1] > f[0] && f[2] > f[1] && f[3], why ? why : "FgCopySkip: four sites found");
    why = NaniteReadbackTrimFind(game, n);
    Check(!why && n[0] && n[1] && n[2], why ? why : "NaniteReadbackTrim: three sites found");
    if (game.timeDateStamp == 0xF19077A4u) {  // build 19115871
        Check(f[0] == 0x4097D47 && f[1] == 0x4097E16 && f[2] == 0x40991C3 && f[3] == 0x408D46B, "FgCopySkip: the four sites read by hand");
        Check(n[0] == 0x1D87ED7 && n[1] == 0x35BC449 && n[2] == 0x35BA502, "NaniteReadbackTrim: the three sites read by hand");
    }
    // one changed byte near each site: not found, so nothing is installed
    const auto changed = [&](uint32_t rva, bool fg) {
        uint8_t* const at = game.base + rva;
        const uint8_t old = *at, other = static_cast<uint8_t>(old ^ 0xFF);
        if (!WriteCode(at, std::span<const uint8_t>(&other, 1))) return false;
        uint32_t t[4];
        const bool refused = (fg ? FgCopySkipFind(game, t) : NaniteReadbackTrimFind(game, t)) != nullptr;
        return WriteCode(at, std::span<const uint8_t>(&old, 1)) && refused;
    };
    Check(changed(f[0] + 5, true) && changed(f[0] + 0x3E, true), "FgCopySkip: another mode question or second copy: refused");
    Check(changed(f[1] - 4, true) && changed(f[2] - 6, true), "FgCopySkip: another clear: refused");
    Check(changed(f[3] + 0x50, true) && changed(f[3] + 0xDA, true), "FgCopySkip: another RealFrame copy or question after it: refused");
    Check(changed(n[0] - 5, false) && changed(n[1] - 4, false) && changed(n[2] + 6, false), "NaniteReadbackTrim: another copy, read or limit: refused");
    if (game.timeDateStamp == 0xF19077A4u) {  // places the search only reads: their addresses in build 19115871
        Check(changed(0x4098E68, true) && changed(0x40886C3, true), "FgCopySkip: another size question or output choice: refused");
        Check(changed(0x35DD2B3, false) && changed(0x2655B0C, false), "NaniteReadbackTrim: another pass or size question: refused");
    }
    Check(FgCopySkipFind(game, f) == nullptr && NaniteReadbackTrimFind(game, n) == nullptr, "FgCopySkip, NaniteReadbackTrim: found again with the bytes put back");
    why = FgCopySkipTestRun();
    Check(!why, why ? why : "FgCopySkip: every condition and way back");
    why = NaniteReadbackTrimTestRun();
    Check(!why, why ? why : "NaniteReadbackTrim: every condition and way back");
    why = FgCopySkipTestInstall();
    Check(!why, why ? why : "FgCopySkip: installed off, four sites lead to their hooks, bytes put back");
    why = NaniteReadbackTrimTestInstall();
    Check(!why, why ? why : "NaniteReadbackTrim: installed off, three sites lead to their hooks, bytes put back");
}
