// QuestMenuGamepadAFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the menu
// widgets' `mov r8d,[rdi+2F8h]` before AddMappingContext at exe+0x398AD4F, mapping +0x2F0), fail closed (another
// interface slot; a priority that is not next to the mapping), the install (the instruction becomes `call stub` + a
// 2-byte nop, the stub keeps rax, rcx and r9 and returns the hook's value in r8d), then the hook with a fake FName
// look-up and fake widget / context / action objects: the quest context at priority 0 is raised to 1 and its "last
// step" action's consume flag cleared; other contexts, another priority, a missing or unknown action, unreadable or
// absurd arrays and names that do not exist yet leave the game's priority; the switch-off puts the flag back, and never
// sets a flag the fix did not clear.
#pragma once
namespace questpad {

struct Name { uint32_t index, number; };
static bool g_namesExist = true;
static Name* FakeFname(Name* out, const wchar_t* text, int)
{
    out->index = 0;
    out->number = 0;
    if (g_namesExist && wcscmp(text, L"IMC_UI_Specific_QuestMenuNavigation") == 0) out->index = 100;
    if (g_namesExist && wcscmp(text, L"IA_UI_Specific_QuestMenu_GoToQuestDetailsLastStep") == 0) out->index = 200;
    return out;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* site = nullptr;
    uint32_t pr = 0, mp = 0;
    const char* why = "";
    const bool found = QuestMenuGamepadADiscover(game, &site, &pr, &mp, &why);
    Check(found && site == game.base + 0x398AD4F && pr == 0x2F8 && mp == 0x2F0,
          "questpad: the menu widgets' priority read before AddMappingContext at exe+0x398AD4F (mapping +0x2F0, priority +0x2F8)");
    if (!found) {
        Installed(false, "QuestMenuGamepadAFix (the Quests menu's A button)");
        return;
    }
    uint8_t before[7];
    memcpy(before, site, sizeof before);
    QuestMenuGamepadAInfo x{};
    {
        uint8_t* const b = site + 34;  // call [rax+88h]: the interface slot -> 90h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x90};
        const bool setUp = orig[0] == 0x88 && b[-1] == 0x90 && b[-2] == 0xFF && WriteCode(b, changed);
        Check(setUp, "questpad: test set-up, the interface slot changed");
        if (setUp) {
            const bool refused = !ApplyQuestMenuGamepadAFix();
            WriteCode(b, orig);
            Check(refused && memcmp(site, before, sizeof before) == 0 && !QuestMenuGamepadAFixInfo(&x) &&
                      LogContains("[questpad] the menu widgets' AddMappingContext call was not found: QuestMenuGamepadAFix not installed"),
                  "questpad: another interface slot: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = site + 13;  // mov rdx,[rdi+2F0h]: the mapping's offset -> 2E0h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xE0};
        const bool setUp = orig[0] == 0xF0 && WriteCode(b, changed);
        Check(setUp, "questpad: test set-up, the mapping's offset changed");
        if (setUp) {
            const bool refused = !ApplyQuestMenuGamepadAFix();
            WriteCode(b, orig);
            Check(refused && memcmp(site, before, sizeof before) == 0 &&
                      LogContains("[questpad] the widget's mapping and priority are not next to each other as known"),
                  "questpad: mapping and priority not adjacent: not installed, nothing written, one log line");
        }
    }

    Check(ApplyQuestMenuGamepadAFix(), "quest menu gamepad A fix installed");
    QuestMenuGamepadAInfo qi{};
    if (!Installed(QuestMenuGamepadAFixInfo(&qi), "QuestMenuGamepadAFix (the Quests menu's A button)")) return;
    static const uint8_t kStub[] = {0x50, 0x51, 0x41, 0x51, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xCF, 0xFF, 0x15, 0x0F, 0x00, 0x00,
                                    0x00, 0x44, 0x8B, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x41, 0x59, 0x59, 0x58, 0xC3};
    Check(qi.site == site && site[0] == 0xE8 && RipTarget(site, 1, 5) == qi.stub && site[5] == 0x66 && site[6] == 0x90 &&
              site[7] == 0x80 && site[8] == 0xE1 && site[9] == 0xF9 && site[10] == 0x48,
          "questpad: the priority read is `call stub` + a 2-byte nop; the next instructions are untouched");
    Check(memcmp(qi.stub, kStub, sizeof kStub) == 0 && RipTarget(qi.stub + 11, 2, 6) == qi.stub + 32 &&
              *reinterpret_cast<void* const*>(qi.stub + 32) == qi.hook,
          "questpad: the stub keeps rax, rcx and r9, calls the hook with the widget (stack aligned) and returns its value in r8d");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(qi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "questpad: the stub is execute-read");
    Check(ApplyQuestMenuGamepadAFix() && RipTarget(site, 1, 5) == qi.stub, "questpad: second installation finds the fix in place");

    // fake objects
    alignas(8) static uint8_t widget[0x400], context[0x80], other[0x80], last[0x80], accept[0x80], maps[3 * 0x50];
    memset(widget, 0, sizeof widget);
    memset(context, 0, sizeof context);
    memset(other, 0, sizeof other);
    memset(last, 0, sizeof last);
    memset(accept, 0, sizeof accept);
    memset(maps, 0, sizeof maps);
    const auto setName = [](uint8_t* obj, uint32_t index) { memcpy(obj + 0x18, &index, 4); };
    const auto setPtr = [](uint8_t* at, const void* p) { memcpy(at, &p, sizeof p); };
    const auto setInt = [](uint8_t* at, int32_t v) { memcpy(at, &v, 4); };
    setName(context, 100);
    setName(other, 300);
    setName(last, 200);
    setName(accept, 400);
    last[0x49] = 1;
    accept[0x49] = 1;
    setPtr(maps + 0 * 0x50 + 0x20, accept);
    setPtr(maps + 1 * 0x50 + 0x20, last);  // the gamepad mapping
    setPtr(maps + 2 * 0x50 + 0x20, last);  // the keyboard mapping: the same action
    const auto setMaps = [&](uint8_t* ctx, const void* data, int32_t num) { setPtr(ctx + 0x30, data); setInt(ctx + 0x38, num); setInt(ctx + 0x3C, num); };
    setMaps(context, maps, 3);
    setMaps(other, maps, 3);
    const auto call = [&](const uint8_t* ctx, int32_t priority) {
        setPtr(widget + 0x2F0, ctx);
        setInt(widget + 0x2F8, priority);
        return QuestMenuGamepadATestPriority(widget);
    };
    const auto info = [] { QuestMenuGamepadAInfo i{}; QuestMenuGamepadAFixInfo(&i); return i; };

    g_namesExist = false;
    QuestMenuGamepadATestSetup(reinterpret_cast<void*>(&FakeFname));
    SetQuestMenuGamepadAFixEnabled(true);
    Check(call(context, 0) == 0 && last[0x49] == 1 && info().seen == 0, "questpad: the names do not exist yet: the game's priority, nothing written");
    g_namesExist = true;
    Check(call(context, 0) == 1 && last[0x49] == 0 && accept[0x49] == 1 && info().seen == 1 && info().raised == 1,
          "questpad: the quest context at priority 0: added with 1, its last-step action no longer consumes; the other action untouched");
    Check(call(context, 0) == 1 && last[0x49] == 0 && info().raised == 2, "questpad: the second panel: the same");
    Check(call(other, 0) == 0 && call(other, 5) == 5 && info().seen == 2, "questpad: another context: the game's priority, not counted");
    Check(call(nullptr, 3) == 3, "questpad: no context: the game's priority");
    last[0x49] = 1;
    Check(call(context, 2) == 2 && last[0x49] == 1, "questpad: the quest context with another priority: left as it is");
    Check(call(context, 0) == 1 && last[0x49] == 0, "questpad: set-up for the switch-off, the flag cleared by the fix");
    SetQuestMenuGamepadAFixEnabled(false);
    Check(call(context, 0) == 0 && last[0x49] == 1 && LogContains("[questpad] QuestMenuGamepadAFix off"),
          "questpad: switched off: the game's priority, the flag put back, one log line");
    last[0x49] = 0;  // cleared by someone else
    Check(call(context, 0) == 0 && last[0x49] == 0, "questpad: switched off, a flag the fix did not clear: left alone");
    SetQuestMenuGamepadAFixEnabled(true);
    last[0x49] = 1;
    {
        const uint64_t unknown = info().unknown;
        setMaps(context, maps, 1);  // only the other action
        Check(call(context, 0) == 0 && last[0x49] == 1 && info().unknown == unknown + 1, "questpad: the action is not in the context: the game's priority, counted");
        setMaps(context, maps, 0);
        Check(call(context, 0) == 0, "questpad: an empty mappings array: the game's priority");
        setMaps(context, maps, 65);
        Check(call(context, 0) == 0 && last[0x49] == 1, "questpad: an absurd mappings count: the game's priority");
        setMaps(context, reinterpret_cast<const void*>(uintptr_t{0x10}), 3);
        Check(call(context, 0) == 0, "questpad: an unreadable mappings array: the game's priority, no fault");
        setMaps(context, maps, 3);
        last[0x49] = 7;
        Check(call(context, 0) == 0 && last[0x49] == 7, "questpad: a flag that is neither 0 nor 1: the game's priority, nothing written");
        last[0x49] = 1;
        setPtr(maps + 1 * 0x50 + 0x20, reinterpret_cast<const void*>(uintptr_t{0x10}));
        Check(call(context, 0) == 1 && last[0x49] == 0, "questpad: one unreadable action pointer is skipped; the action's other mapping still found");
        setPtr(maps + 1 * 0x50 + 0x20, last);
    }
    LogQuestMenuGamepadAFixStats();
    Check(LogContains("[questpad] Quests menu: its key context added"), "questpad: the stats line");
    QuestMenuGamepadATestSetup(nullptr);
}

}  // namespace questpad
