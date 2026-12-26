// QuestMenuGamepadAFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the menu
// widgets' `mov r8d,[rdi+2F8h]` before AddMappingContext at exe+0x398AD4F, mapping +0x2F0), fail closed (another
// interface slot; a priority that is not next to the mapping), the install (the instruction becomes `call stub` + a
// 2-byte nop, the stub keeps rax, rcx and r9 and returns the hook's value in r8d), then the hook with a fake FName
// look-up and fake widget / class / context objects: the quest context at priority 0 is added with -1 by the list
// panel's class and with 1 by the quest page's class; other contexts, another priority, another or an unreadable class
// and names that do not exist yet leave the game's priority; nothing is written to the objects; switched off = the
// game's priority.
#pragma once
namespace questpad {

struct Name { uint32_t index, number; };
static bool g_namesExist = true;
static Name* FakeFname(Name* out, const wchar_t* text, int)
{
    out->index = 0;
    out->number = 0;
    if (g_namesExist && wcscmp(text, L"IMC_UI_Specific_QuestMenuNavigation") == 0) out->index = 100;
    if (g_namesExist && wcscmp(text, L"WBP_Modern_QuestListPanel_C") == 0) out->index = 500;
    if (g_namesExist && wcscmp(text, L"WBP_Modern_QuestHistoryPanel_C") == 0) out->index = 600;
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
    Check(StubUnwinds(qi.stub + 17, 0x38) && StubUnwinds(qi.stub + 28, 0),
          "questpad: the stub's frame has unwind info: a stack walk from inside the hook reaches the widget's activation");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(qi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "questpad: the stub is execute-read");
    Check(ApplyQuestMenuGamepadAFix() && RipTarget(site, 1, 5) == qi.stub, "questpad: second installation finds the fix in place");

    // fake objects
    alignas(8) static uint8_t widget[0x400], context[0x80], other[0x80], listCls[0x80], pageCls[0x80], otherCls[0x80];
    memset(widget, 0, sizeof widget);
    memset(context, 0, sizeof context);
    memset(other, 0, sizeof other);
    memset(listCls, 0, sizeof listCls);
    memset(pageCls, 0, sizeof pageCls);
    memset(otherCls, 0, sizeof otherCls);
    const auto setName = [](uint8_t* obj, uint32_t index) { memcpy(obj + 0x18, &index, 4); };
    const auto setPtr = [](uint8_t* at, const void* p) { memcpy(at, &p, sizeof p); };
    const auto setInt = [](uint8_t* at, int32_t v) { memcpy(at, &v, 4); };
    setName(context, 100);
    setName(other, 300);
    setName(listCls, 500);
    setName(pageCls, 600);
    setName(otherCls, 700);
    uint8_t contextBefore[sizeof context];
    memcpy(contextBefore, context, sizeof context);
    const auto call = [&](const void* cls, const uint8_t* ctx, int32_t priority) {
        setPtr(widget + 0x10, cls);
        setPtr(widget + 0x2F0, ctx);
        setInt(widget + 0x2F8, priority);
        return QuestMenuGamepadATestPriority(widget);
    };
    const auto info = [] { QuestMenuGamepadAInfo i{}; QuestMenuGamepadAFixInfo(&i); return i; };

    g_namesExist = false;
    QuestMenuGamepadATestSetup(reinterpret_cast<void*>(&FakeFname));
    SetQuestMenuGamepadAFixEnabled(true);
    const uint64_t seen0 = info().seen, raised0 = info().raised, lowered0 = info().lowered, unknown0 = info().unknown;
    Check(call(listCls, context, 0) == 0 && info().seen == seen0, "questpad: the names do not exist yet: the game's priority");
    g_namesExist = true;
    Check(call(listCls, context, 0) == -1 && info().seen == seen0 + 1 && info().lowered == lowered0 + 1 && info().raised == raised0,
          "questpad: the quest context added by the list panel at priority 0: added with -1 (after the common context)");
    Check(call(pageCls, context, 0) == 1 && info().seen == seen0 + 2 && info().raised == raised0 + 1 && info().lowered == lowered0 + 1,
          "questpad: the quest context added by the quest page at priority 0: added with 1 (before the common context)");
    Check(call(listCls, context, 0) == -1 && call(pageCls, context, 0) == 1 && call(listCls, context, 0) == -1,
          "questpad: the priority follows the view each time the context is added again");
    Check(call(listCls, other, 0) == 0 && call(pageCls, other, 5) == 5 && info().seen == seen0 + 5, "questpad: another context: the game's priority, not counted");
    Check(call(pageCls, nullptr, 3) == 3, "questpad: no context: the game's priority");
    Check(call(listCls, context, 2) == 2 && call(pageCls, context, -3) == -3 && info().lowered == lowered0 + 3 && info().raised == raised0 + 2,
          "questpad: the quest context with another priority: left as it is");
    Check(call(otherCls, context, 0) == 0 && info().unknown == unknown0 + 1, "questpad: the quest context added by another widget class: the game's priority, counted");
    Check(call(nullptr, context, 0) == 0 && call(reinterpret_cast<const void*>(uintptr_t{0x10}), context, 0) == 0 && info().unknown == unknown0 + 3,
          "questpad: no class or an unreadable class: the game's priority, no fault");
    Check(memcmp(context, contextBefore, sizeof context) == 0, "questpad: nothing is written to the context");
    SetQuestMenuGamepadAFixEnabled(false);
    Check(call(listCls, context, 0) == 0 && call(pageCls, context, 0) == 0 && LogContains("[questpad] QuestMenuGamepadAFix off"),
          "questpad: switched off: the game's priority in both views, one log line");
    SetQuestMenuGamepadAFixEnabled(true);
    Check(call(pageCls, context, 0) == 1, "questpad: switched on again: the page's priority");
    LogQuestMenuGamepadAFixStats();
    Check(LogContains("[questpad] Quests menu: its key context added"), "questpad: the stats line");
    QuestMenuGamepadATestSetup(nullptr);
}

}  // namespace questpad
