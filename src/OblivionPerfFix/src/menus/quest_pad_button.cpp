// QuestMenuGamepadAFix: in the Quests menu the gamepad's A button does its job in both views: "Activate Quest" in the
// quest list and "Skip to Current Step" in a quest's page. A bug of the game itself (also without this mod). Issue #96.
// Found and fixed by luisAzcuaga (pull request #97, issue #96); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// The menus' input is Unreal's Enhanced Input: each menu widget adds a mapping context (a list of key -> action) with a
// priority when it is activated. The Quests menu's two panels (the list and the quest page) add
// IMC_UI_Specific_QuestMenuNavigation with priority 0, the same priority as the menus' common context
// IMC_UI_Generic_BasicNavigation. Both map the gamepad's bottom face button (A), and both actions consume their input:
//   common context:  Gamepad_FaceButton_Bottom -> IA_UI_Generic_Accept               (keyboard: Enter)
//   quest context:   Gamepad_FaceButton_Bottom -> IA_UI_Specific_QuestMenu_GoToQuestDetailsLastStep   (keyboard: F)
// When the engine builds the player's key table it walks the contexts by priority, and a key taken by an action that
// consumes its input is not given to a later context. With equal priorities the order is the engine's map order, which
// changes with the way the page was reached. So A reaches one of the two actions only, in both views: either "Activate
// Quest" does nothing in the list, or "Skip to Current Step" does nothing in the quest page, and which one changes from
// visit to visit. On the keyboard the two actions have their own keys and both always work.
// What each view needs (build 19115871, a gamepad's buttons fed through XInput): the list needs Accept (it activates
// the quest; the other action does nothing there); the page needs the "last step" action ALONE: when Accept gets the
// button in the same frame the page does not move (luisAzcuaga's measurement: A with both actions: no skip; A with the last-step action
// only: skips, like F).
//
// The fix, at the one place where an activated menu widget adds its mapping context (UCommonActivatableWidget's
// activation: mov r8d,[widget+priority]; mov rdx,[widget+mapping]; call AddMappingContext): when the quest context is
// added with the game's priority 0,
//   - by the list panel (class WBP_Modern_QuestListPanel_C): it is added with priority -1, after the common context, so
//     A is Accept there;
//   - by the quest page (class WBP_Modern_QuestHistoryPanel_C): with priority 1, before the common context, so A is
//     the last-step action there.
// The game adds the context again each time one of the two views becomes the active one (page opened, Back, another
// tab and back), so the priority follows the view. Nothing in the context or its actions is written. The context's
// other keys (X, the right stick, F) are in no other context and reach the same actions as before. Every other
// context, another widget class, and the quest context when it already asks for another priority are added as the game
// asks. With the key at 0 the game's priority is used from the next time a view is opened.
// The widget offsets are read from the code; the objects are identified by name (UObject class +0x10, name +0x18,
// Unreal 5.3) with guarded reads. Anything unexpected: the game's own priority. The stub's frame has unwind info.
// Other mods: a UI mod that asks for its own priority, or whose quest panels have other class names, gets what it asks
// for. One that keeps the two class names and priority 0 but gives A another job in a quest's page still gets the
// last-step action there (the page's own buttons go before the common ones).
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// UCommonActivatableWidget's activation, the part that adds the widget's mapping context:
//   44 8B 87 F8 02 00 00   mov r8d,[rdi+2F8h]     ; InputMappingPriority   <- replaced by `call stub` + a 2-byte nop
//   80 E1 F9               and cl,0F9h            ; the options' flags
//   48 8B 97 F0 02 00 00   mov rdx,[rdi+2F0h]     ; InputMapping
//   80 C9 01               or  cl,1
//   88 4C 24 30            mov [rsp+30h],cl
//   48 8D 48 30            lea rcx,[rax+30h]      ; the subsystem's interface
//   48 8B 40 30            mov rax,[rax+30h]
//   FF 90 88 00 00 00      call [rax+88h]         ; AddMappingContext(context, priority, options)
constexpr char kSite[] =
    "44 8B 87 ?? ?? 00 00 80 E1 F9 48 8B 97 ?? ?? 00 00 80 C9 01 88 4C 24 30 48 8D 48 30 48 8B 40 30 FF 90 88 00 00 00";
constexpr size_t kPriorityDisp = 3, kMappingDisp = 13, kPatchSize = 7;

constexpr size_t kObjectClass = 0x10;  // UObject::ClassPrivate
constexpr size_t kObjectName = 0x18;   // UObject::NamePrivate
constexpr int32_t kListPriority = -1, kPagePriority = 1;
constexpr wchar_t kContextName[] = L"IMC_UI_Specific_QuestMenuNavigation";
constexpr wchar_t kListClass[] = L"WBP_Modern_QuestListPanel_C";
constexpr wchar_t kPageClass[] = L"WBP_Modern_QuestHistoryPanel_C";

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);

struct State {
    uint8_t* site = nullptr;
    uint8_t* stub = nullptr;
    uint32_t priorityOff = 0, mappingOff = 0;
    FNameFn fname = nullptr;
    NameId contextName, listClass, pageClass;  // game thread; looked up until the names exist
};
State s;
std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_seen{0}, g_raised{0}, g_lowered{0}, g_unknown{0};
uint64_t g_seenLogged = 0, g_raisedLogged = 0, g_loweredLogged = 0, g_unknownLogged = 0;

bool Fail(const char* why)
{
    Log("[questpad] %s: QuestMenuGamepadAFix not installed", why);
    return false;
}

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool Named(const uint8_t* obj, NameId* cached, const wchar_t* text)
{
    if (!cached->valid() && s.fname) s.fname(cached, text, 0);  // FNAME_Find: none until the name exists
    NameId n;
    return cached->valid() && Rd(obj + kObjectName, &n) && n == *cached;
}

// Called by the stub in place of the game's `mov r8d,[widget+priority]`: the priority the context is added with.
int32_t QuestPadPriority(uint8_t* widget)
{
    const int32_t priority = *reinterpret_cast<const int32_t*>(widget + s.priorityOff);  // the game's own read
    const uint8_t* const context = *reinterpret_cast<uint8_t* const*>(widget + s.mappingOff);
    if (!context || !Named(context, &s.contextName, kContextName)) return priority;
    g_seen.fetch_add(1, std::memory_order_relaxed);
    if (!g_on.load(std::memory_order_relaxed) || priority != 0) return priority;  // off, or already ordered by the game or a mod
    const uint8_t* cls = nullptr;
    if (Rd(widget + kObjectClass, &cls) && cls) {
        if (Named(cls, &s.listClass, kListClass)) {
            g_lowered.fetch_add(1, std::memory_order_relaxed);
            return kListPriority;
        }
        if (Named(cls, &s.pageClass, kPageClass)) {
            g_raised.fetch_add(1, std::memory_order_relaxed);
            return kPagePriority;
        }
    }
    g_unknown.fetch_add(1, std::memory_order_relaxed);
    return priority;
}

}  // namespace

bool QuestMenuGamepadADiscover(const GameModule& game, uint8_t** site, uint32_t* priorityOff, uint32_t* mappingOff, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    const std::vector<uint8_t*> hits = FindAll(game.text, ParsePattern(kSite));
    if (hits.size() != 1) {
        *why = hits.empty() ? "the menu widgets' AddMappingContext call was not found" : "more than one AddMappingContext call matches";
        return false;
    }
    uint32_t pr = 0, mp = 0;
    memcpy(&pr, hits[0] + kPriorityDisp, 4);
    memcpy(&mp, hits[0] + kMappingDisp, 4);
    if (pr != mp + 8 || mp < 0x100 || pr > 0x2000 || (mp & 7)) {
        *why = "the widget's mapping and priority are not next to each other as known";
        return false;
    }
    *site = hits[0];
    *priorityOff = pr;
    *mappingOff = mp;
    return true;
}

bool ApplyQuestMenuGamepadAFix()
{
    if (s.stub) {
        Log("[questpad] already installed");
        return true;
    }
    const GameModule& game = Game();
    uint8_t* site = nullptr;
    uint32_t pr = 0, mp = 0;
    const char* why = "";
    if (!QuestMenuGamepadADiscover(game, &site, &pr, &mp, &why)) return Fail(why);
    if (!s.fname) s.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!s.fname) return Fail("FName's constructor not found");
    constexpr size_t kUnwindAt = 40, kTableAt = 52, kBlock = 64;  // code 0-28, the hook's slot at 32
    uint8_t* const stub = AllocNearGame(kBlock);
    if (!stub) return Fail("no memory near the game's code");
    // rax (the subsystem), cl (the options' flags) and r9 (the options) are live at the replaced instruction; rdi = the widget
    static const uint8_t kCode[] = {
        0x50,                                // push rax
        0x51,                                // push rcx
        0x41, 0x51,                          // push r9
        0x48, 0x83, 0xEC, 0x20,              // sub rsp,20h          (the stack is 16-aligned here)
        0x48, 0x8B, 0xCF,                    // mov rcx,rdi
        0xFF, 0x15, 0x0F, 0x00, 0x00, 0x00,  // call [rip+15]        (the slot below)
        0x44, 0x8B, 0xC0,                    // mov r8d,eax
        0x48, 0x83, 0xC4, 0x20,              // add rsp,20h
        0x41, 0x59,                          // pop r9
        0x59,                                // pop rcx
        0x58,                                // pop rax
        0xC3,                                // ret
        0xCC, 0xCC, 0xCC,
    };
    static_assert(sizeof kCode == 32, "the hook's slot follows the code at +32");
    memcpy(stub, kCode, sizeof kCode);
    void* const hook = reinterpret_cast<void*>(&QuestPadPriority);
    memcpy(stub + sizeof kCode, &hook, sizeof hook);
    static constexpr uint8_t kFrame[] = {8, 0x02 | (3 << 4), 4, 9 << 4, 2, 1 << 4, 1, 0};  // sub rsp,20h; push r9, rcx, rax
    static_assert(kUnwindAt + 4 + sizeof kFrame <= kTableAt && kTableAt + sizeof(RUNTIME_FUNCTION) <= kBlock, "stub block layout");
    PutStubFrame(stub, kTableAt, kUnwindAt, 0, 29, 8, kFrame);
    DWORD old;
    if (!VirtualProtect(stub, kBlock, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kBlock);
    const int64_t rel = stub - (site + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    uint8_t patch[kPatchSize] = {0xE8, 0, 0, 0, 0, 0x66, 0x90};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    s.priorityOff = pr;
    s.mappingOff = mp;
    const bool unwind = RegisterStubFrames(stub, kTableAt, 1);
    if (!WriteCode(site, patch)) {
        if (unwind) UnregisterStubFrames(stub, kTableAt);
        FreeOwnCode(stub);
        return Fail("could not write the call");
    }
    s.site = site;
    s.stub = stub;
    Log("[questpad] menu widgets add their key context at exe+0x%llX (widget +0x%X, priority +0x%X): the Quests menu's context "
        "is added after the common one by the quest list and before it by a quest's page (the gamepad's A button): fix installed (stub unwind info %s)",
        static_cast<unsigned long long>(site - game.base), mp, pr, unwind ? "registered" : "NOT registered: crash stacks stop there");
    return true;
}

void SetQuestMenuGamepadAFixEnabled(bool enabled)
{
    if (!s.stub) return;
    if (g_on.exchange(enabled) != enabled) Log("[questpad] QuestMenuGamepadAFix %s", enabled ? "on" : "off (from the next time a Quests view is opened)");
}

void LogQuestMenuGamepadAFixStats()
{
    if (!s.stub) return;
    const uint64_t seen = g_seen.load(), raised = g_raised.load(), lowered = g_lowered.load(), unknown = g_unknown.load();
    if (seen == g_seenLogged && raised == g_raisedLogged && lowered == g_loweredLogged && unknown == g_unknownLogged) return;
    Log("[questpad] Quests menu: its key context added %llu times: %llu by the quest list (after the common context), %llu by a "
        "quest's page (before it), %llu by another widget (left as the game's)",
        static_cast<unsigned long long>(seen), static_cast<unsigned long long>(lowered), static_cast<unsigned long long>(raised),
        static_cast<unsigned long long>(unknown));
    g_seenLogged = seen;
    g_raisedLogged = raised;
    g_loweredLogged = lowered;
    g_unknownLogged = unknown;
}

bool QuestMenuGamepadAFixInfo(QuestMenuGamepadAInfo* out)
{
    if (!s.stub) return false;
    out->site = s.site;
    out->stub = s.stub;
    out->hook = reinterpret_cast<void*>(&QuestPadPriority);
    out->priorityOff = s.priorityOff;
    out->mappingOff = s.mappingOff;
    out->enabled = g_on.load();
    out->seen = g_seen.load();
    out->raised = g_raised.load();
    out->lowered = g_lowered.load();
    out->unknown = g_unknown.load();
    return true;
}

void QuestMenuGamepadATestSetup(void* fakeFname)
{
    s.fname = fakeFname ? reinterpret_cast<FNameFn>(fakeFname) : reinterpret_cast<FNameFn>(FindFNameCtor());
    s.contextName = {};
    s.listClass = {};
    s.pageClass = {};
}

int32_t QuestMenuGamepadATestPriority(uint8_t* widget)
{
    return QuestPadPriority(widget);
}

}  // namespace opf
