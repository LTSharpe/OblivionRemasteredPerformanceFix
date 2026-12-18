// QuestMenuGamepadAFix: in the Quests menu the gamepad's A button always does both of its jobs: "Activate Quest" in the
// quest list and "Skip to Current Step" in a quest's page. A bug of the game itself (also without this mod). Issue #96.
//
// The menus' input is Unreal's Enhanced Input: each menu widget adds a mapping context (a list of key -> action) with a
// priority when it is activated. The Quests menu's two panels (the list and the quest page) add
// IMC_UI_Specific_QuestMenuNavigation with priority 0, the same priority as the menus' common context
// IMC_UI_Generic_BasicNavigation. Both map the gamepad's bottom face button (A):
//   common context:  Gamepad_FaceButton_Bottom -> IA_UI_Generic_Accept               (keyboard: Enter)
//   quest context:   Gamepad_FaceButton_Bottom -> IA_UI_Specific_QuestMenu_GoToQuestDetailsLastStep   (keyboard: F)
// When the engine builds the player's key table it walks the contexts by priority, and a key taken by an action that
// consumes its input is not given to a later context. With equal priorities the order is the engine's map order, which
// changes with the way the page was reached. So A reaches one of the two actions only: either "Activate Quest" does
// nothing in the list, or "Skip to Current Step" does nothing in the quest page, and which one changes from visit to
// visit. On the keyboard the two actions have their own keys and both always work. The inventory and the map add their
// contexts with priority 1; the Quests menu's panels were left at 0.
// Measured on build 19115871 without the mod (the player's key table read through UE4SS after reaching the Quests page
// in six ways): A reached GoToQuestDetailsLastStep alone three times and Generic_Accept alone three times; with the fix
// both, six of six, and the map, magic and inventory pages' tables were unchanged. In the list only Accept does
// something (Enter activates the quest, F does nothing), in the quest page only the other one (F skips to the current
// step, Enter does nothing), so giving A to both changes nothing else.
//
// The fix, at the one place where an activated menu widget adds its mapping context (UCommonActivatableWidget's
// activation: mov r8d,[widget+priority]; mov rdx,[widget+mapping]; call AddMappingContext): for the quest context,
//   - the "last step" action's "consume input" flag is cleared, so its key is also given to the next context, and
//   - the context is added with priority 1, so it is always walked before the common context.
// A then reaches both actions on every visit. Every other context, and the quest context
// when it already asks for another priority, is added as the game asks. With the key at 0 the flag is put back and the
// game's priority is used from the next time the page is opened.
// The widget offsets are read from the code; the context's and the action's layouts are Unreal 5.3's (UObject name
// +0x18, UInputMappingContext::Mappings +0x30, FEnhancedActionKeyMapping 0x50 bytes with Action +0x20,
// UInputAction::bConsumeInput +0x49), checked on every use: both objects are found by name, the mappings' count must be
// small, the flag must hold 0 or 1, and every read is guarded. Anything unexpected: the game's own priority.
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

constexpr size_t kObjectName = 0x18;    // UObject::NamePrivate
constexpr size_t kMappings = 0x30;      // UInputMappingContext::Mappings (TArray: data, num, max)
constexpr size_t kMappingSize = 0x50;   // FEnhancedActionKeyMapping
constexpr size_t kMappingAction = 0x20; // its Action
constexpr size_t kConsumeInput = 0x49;  // UInputAction::bConsumeInput
constexpr int32_t kMaxMappings = 64;
constexpr wchar_t kContextName[] = L"IMC_UI_Specific_QuestMenuNavigation";
constexpr wchar_t kActionName[] = L"IA_UI_Specific_QuestMenu_GoToQuestDetailsLastStep";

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
    NameId contextName, actionName;  // game thread; looked up until the names exist
};
State s;
std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_seen{0}, g_raised{0}, g_unknown{0};
std::atomic<bool> g_cleared{false};  // the action's flag is 0 because we wrote it
uint64_t g_seenLogged = 0, g_raisedLogged = 0, g_unknownLogged = 0;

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
bool WrByte(uint8_t* p, uint8_t v)
{
    __try {
        *p = v;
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

// The quest context's "last step" action: its consume flag set to `consume`. True when the flag now holds that value.
bool SetLastStepConsume(const uint8_t* context, bool consume)
{
    uint8_t* data = nullptr;
    int32_t num = 0;
    if (!Rd(context + kMappings, &data) || !Rd(context + kMappings + 8, &num) || !data || num < 1 || num > kMaxMappings) return false;
    bool found = false;
    for (int32_t i = 0; i < num; ++i) {
        uint8_t* action = nullptr;
        if (!Rd(data + i * kMappingSize + kMappingAction, &action) || !action) continue;
        if (!Named(action, &s.actionName, kActionName)) continue;
        uint8_t flag = 0xFF;
        if (!Rd(action + kConsumeInput, &flag) || flag > 1) return false;
        if (flag != (consume ? 1 : 0)) {
            if (consume && !g_cleared.load(std::memory_order_relaxed)) return false;  // 0 and not by us: not ours to set
            if (!WrByte(action + kConsumeInput, consume ? 1 : 0)) return false;
            g_cleared.store(!consume, std::memory_order_relaxed);
        }
        found = true;  // the action is mapped more than once (gamepad and keyboard): the same object
    }
    return found;
}

// Called by the stub in place of the game's `mov r8d,[widget+priority]`: the priority the context is added with.
int32_t QuestPadPriority(uint8_t* widget)
{
    const int32_t priority = *reinterpret_cast<const int32_t*>(widget + s.priorityOff);  // the game's own read
    const uint8_t* const context = *reinterpret_cast<uint8_t* const*>(widget + s.mappingOff);
    if (!context || !Named(context, &s.contextName, kContextName)) return priority;
    g_seen.fetch_add(1, std::memory_order_relaxed);
    if (!g_on.load(std::memory_order_relaxed)) {
        if (g_cleared.load(std::memory_order_relaxed)) SetLastStepConsume(context, true);
        return priority;
    }
    if (priority != 0) return priority;  // the game (or another mod) already orders it
    if (!SetLastStepConsume(context, false)) {
        g_unknown.fetch_add(1, std::memory_order_relaxed);
        return priority;
    }
    g_raised.fetch_add(1, std::memory_order_relaxed);
    return 1;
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
    uint8_t* const stub = AllocNearGame(64);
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
    DWORD old;
    if (!VirtualProtect(stub, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 64);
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
    if (!WriteCode(site, patch)) {
        FreeOwnCode(stub);
        return Fail("could not write the call");
    }
    s.site = site;
    s.stub = stub;
    Log("[questpad] menu widgets add their key context at exe+0x%llX (widget +0x%X, priority +0x%X): the Quests menu's context "
        "is added before the common one and shares the gamepad's A button with it: fix installed",
        static_cast<unsigned long long>(site - game.base), mp, pr);
    return true;
}

void SetQuestMenuGamepadAFixEnabled(bool enabled)
{
    if (!s.stub) return;
    if (g_on.exchange(enabled) != enabled) Log("[questpad] QuestMenuGamepadAFix %s", enabled ? "on" : "off (from the next time the Quests menu is opened)");
}

void LogQuestMenuGamepadAFixStats()
{
    if (!s.stub) return;
    const uint64_t seen = g_seen.load(), raised = g_raised.load(), unknown = g_unknown.load();
    if (seen == g_seenLogged && raised == g_raisedLogged && unknown == g_unknownLogged) return;
    Log("[questpad] Quests menu: its key context added %llu times, %llu with the A button shared (before the common context), "
        "%llu left as the game's (its action not as known)",
        static_cast<unsigned long long>(seen), static_cast<unsigned long long>(raised), static_cast<unsigned long long>(unknown));
    g_seenLogged = seen;
    g_raisedLogged = raised;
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
    out->unknown = g_unknown.load();
    return true;
}

void QuestMenuGamepadATestSetup(void* fakeFname)
{
    s.fname = fakeFname ? reinterpret_cast<FNameFn>(fakeFname) : reinterpret_cast<FNameFn>(FindFNameCtor());
    s.contextName = {};
    s.actionName = {};
    g_cleared.store(false);
}

int32_t QuestMenuGamepadATestPriority(uint8_t* widget)
{
    return QuestPadPriority(widget);
}

}  // namespace opf
