// PersuasionReturnLineFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the persuasion
// routine's text call exe+0x6760CCE, three sibling routines that hide the topic tile +0x78 with 1.0 through
// exe+0x66F55C0), fail closed (a sibling that hides another tile, a persuasion routine that no longer continues as known,
// a routine that already hides the tile: not installed, nothing written, one log line each), the install (the call goes to
// the stub; the stub's instructions decoded: off -> the game's text call alone; on -> the text call, then the siblings'
// SetFloat(menu's topic tile, 0xFA1, 1.0)), the second install and the live switch.
#pragma once
namespace persline {

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    PersuasionReturnLineSites s{};
    const char* why = "";
    const bool found = PersuasionReturnLineDiscover(game, &s, &why);
    float one = 0;
    if (found) memcpy(&one, s.one, sizeof one);
    Check(found && s.site == game.base + 0x6760CCE && s.setString == game.base + 0x66F5630 &&
              s.setFloat == game.base + 0x66F55C0 && s.tile == 0x78 && s.siblings == 3 && one == 1.0f,
          "persline: the persuasion routine's text call at exe+0x6760CCE; 3 siblings hide tile +0x78 with 1.0 via exe+0x66F55C0");
    if (!found) {
        Installed(false, "PersuasionReturnLineFix (the line after a persuasion)");
        return;
    }
    uint8_t before[5];
    memcpy(before, s.site, sizeof before);
    PersuasionReturnLineInfo x{};
    {
        // a sibling (the first routine, 0x2A0 before the persuasion one in this build) that hides tile +0x70 instead
        uint8_t* sib = nullptr;
        for (uint8_t* p = s.site - 0x400; p < s.site - 0x100 && !sib; ++p)
            if (p[0] == 0x49 && p[1] == 0x8B && p[2] == 0x4F && p[3] == 0x78 && p[4] == 0xE8 && RipTarget(p + 4, 1, 5) == s.setFloat) sib = p + 3;
        const uint8_t orig[1] = {0x78}, changed[1] = {0x70};
        const bool setUp = sib && WriteCode(sib, changed);
        Check(setUp, "persline: test set-up, a sibling's tile changed");
        if (setUp) {
            const bool refused = !ApplyPersuasionReturnLineFix();
            WriteCode(sib, orig);
            Check(refused && memcmp(s.site, before, sizeof before) == 0 && !PersuasionReturnLineFixInfo(&x) &&
                      LogContains("[persline] the sibling routines hide different tiles: PersuasionReturnLineFix not installed"),
                  "persline: siblings that hide different tiles: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = s.site + 5 + 3;  // mov rdx,[rbx+18h] after the text call: the disp8 -> 20h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x20};
        const bool setUp = orig[0] == 0x18 && WriteCode(b, changed);
        Check(setUp, "persline: test set-up, the persuasion routine's next instruction changed");
        if (setUp) {
            const bool refused = !ApplyPersuasionReturnLineFix();
            WriteCode(b, orig);
            Check(refused && memcmp(s.site, before, sizeof before) == 0 &&
                      LogContains("[persline] a routine that is neither the persuasion one nor a sibling: PersuasionReturnLineFix not installed"),
                  "persline: an unknown routine shape: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = s.site - 8;  // mov edx,0FDEh of the text call: 0FDFh, so the persuasion routine is not found
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xDF};
        const bool setUp = orig[0] == 0xDE && b[-1] == 0xBA && WriteCode(b, changed);
        Check(setUp, "persline: test set-up, the persuasion routine's text trait changed");
        if (setUp) {
            const bool refused = !ApplyPersuasionReturnLineFix();
            WriteCode(b, orig);
            Check(refused && memcmp(s.site, before, sizeof before) == 0 &&
                      LogContains("[persline] the persuasion routine was not found: PersuasionReturnLineFix not installed"),
                  "persline: no persuasion routine (e.g. the game fixed it): not installed, nothing written, one log line");
        }
    }

    Check(ApplyPersuasionReturnLineFix(), "persuasion return line fix installed");
    PersuasionReturnLineInfo pi{};
    if (!Installed(PersuasionReturnLineFixInfo(&pi), "PersuasionReturnLineFix (the line after a persuasion)")) return;
    Check(pi.site == s.site && s.site[0] == 0xE8 && RipTarget(s.site, 1, 5) == pi.stub && pi.setString == s.setString &&
              pi.setFloat == s.setFloat && pi.tile == 0x78 && s.site[5] == 0x48 && s.site[8] == 0x18,
          "persline: the routine's text call goes to the stub; the bytes after it are untouched");
    const uint8_t* const t = pi.stub;
    const uint8_t* const shared = *reinterpret_cast<const uint8_t* const*>(RipTarget(t, 3, 7));
    Check(t[0] == 0x48 && t[1] == 0x8B && t[2] == 0x05 && RipTarget(t, 3, 7) == t + 72 && shared != nullptr &&
              t[7] == 0x80 && t[8] == 0x38 && t[9] == 0x00 && t[10] == 0x0F && t[11] == 0x84 && RipTarget(t + 10, 2, 6) == s.setString,
          "persline: the stub, switched off: a jump to the game's text setter (the game's call alone)");
    Check(t[16] == 0xF0 && t[21] == 0x48 && t[22] == 0x83 && t[23] == 0xEC && t[24] == 0x28 && t[25] == 0xE8 &&
              RipTarget(t + 25, 1, 5) == s.setString,
          "persline: the stub, on: counts the line, then the game's text call with the routine's arguments (stack aligned)");
    Check(t[30] == 0x49 && t[31] == 0x8B && t[32] == 0x4F && t[33] == 0x78 && t[39] == 0xBA && t[40] == 0xA1 && t[41] == 0x0F &&
              t[42] == 0x00 && t[43] == 0x00 && t[44] == 0xF3 && t[45] == 0x0F && t[46] == 0x10 && t[47] == 0x15 &&
              RipTarget(t + 44, 4, 8) == s.one,
          "persline: the stub then loads the siblings' arguments: the menu's topic tile [r15+78h], trait 0FA1h, 1.0");
    Check(t[52] == 0x48 && t[53] == 0x83 && t[54] == 0xC4 && t[55] == 0x28 && t[56] == 0xE9 && RipTarget(t + 56, 1, 5) == s.setFloat,
          "persline: and leaves through the siblings' tile setter (returns into the routine)");
    Check(t[34] == 0x48 && t[35] == 0x85 && t[36] == 0xC9 && t[37] == 0x74 && t + 39 + t[38] == t + 61 && t[61] == 0x48 && t[62] == 0x83 &&
              t[63] == 0xC4 && t[64] == 0x28 && t[65] == 0xC3,
          "persline: a menu without a topic tile: back into the routine after the game's call");
    Check(StubUnwinds(t + 30, 0x28) && StubUnwinds(t + 56, 0) && StubUnwinds(t + 65, 0),
          "persline: the stub's frame has unwind info: a stack walk from inside the game's call reaches the routine");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(t, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "persline: the stub is execute-read");
    Check(ApplyPersuasionReturnLineFix() && RipTarget(s.site, 1, 5) == pi.stub, "persline: second installation finds the fix in place");
    Check(!pi.enabled && shared[0] == 0, "persline: off until the ini switch is applied");
    SetPersuasionReturnLineFixEnabled(true);
    PersuasionReturnLineFixInfo(&pi);
    Check(pi.enabled && shared[0] == 1 && LogContains("[persline] PersuasionReturnLineFix on"), "persline: switched on live, one log line");
    SetPersuasionReturnLineFixEnabled(false);
    PersuasionReturnLineFixInfo(&pi);
    Check(!pi.enabled && shared[0] == 0 && LogContains("[persline] PersuasionReturnLineFix off"), "persline: switched off live, one log line");
    SetPersuasionReturnLineFixEnabled(true);
    PersuasionReturnLineDiscover(game, &s, &why);
    Check(!PersuasionReturnLineDiscover(game, &s, &why) || s.site == pi.site,
          "persline: discovery after the install does not point anywhere else");
}

}  // namespace persline
