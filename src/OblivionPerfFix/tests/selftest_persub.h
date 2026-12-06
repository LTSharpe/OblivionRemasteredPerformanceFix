// PersuasionSubtitleFix and DialogueSubtitlesSettingFix self-test (issue #57), included by selftest.cpp: discovery on the
// mapped exe (build 19115871) including the shared Dialogue Subtitles setting, fail closed on a changed byte (not installed,
// nothing written, one log line), the installs (call -> stub -> hook); then with fakes: the gate hook (2.0 only for
// "persuasion open + option off"), the widget function found by name in a fake GUObjectArray and its Func set, the override
// (a show of the HUD layer's instance becomes a hide only for "persuasion open + option on"), the refusals (two candidates,
// another shape), the dialogue line-text answer (cvar and option), the live switches.
#pragma once
namespace persub {

static uint32_t g_lastTrait = 0, g_lastType = 0;
static void* g_lastTile = nullptr;
static float g_value = 1.0f;
static void* g_persuasion = nullptr;
static float FakeGetFloat(void* tile, uint32_t trait)
{
    g_lastTile = tile;
    g_lastTrait = trait;
    return g_value;
}
static void* FakeMenuTile(uint32_t type)
{
    g_lastType = type;
    return type == 0x40A ? g_persuasion : nullptr;
}

// fake names: index = position + 1
static const wchar_t* const kTestNames[] = {L"Update Subtitle Visibility", L"WBP_ModernHud_Subtitle_C",
                                             L"WBP_ModernHud_PrimaryLayout_C", L"InVisibility", L"ShowHide",
                                             L"WBP_ModernMenu_Persuasion_C", L"WidgetTree"};
struct TName {
    uint32_t index, number;
};
static TName* TestFName(TName* out, const wchar_t* name, int)
{
    out->index = out->number = 0;
    for (uint32_t i = 0; i < sizeof kTestNames / sizeof kTestNames[0]; ++i)
        if (wcscmp(kTestNames[i], name) == 0) out->index = i + 1;
    return out;
}
static void SetName(uint8_t* obj, uint32_t idx) { memcpy(obj + 0x18, &idx, 4); }

static int g_piCalls = 0;
static uint8_t g_piSaw = 0xEE;
static void FakeProcessInternal(void*, uint8_t* stack, void*)
{
    ++g_piCalls;
    uint8_t* locals = nullptr;
    memcpy(&locals, stack + 0x28, 8);
    g_piSaw = locals[0];
}

static uint8_t g_cvarValue = 1;
static void* g_lastSelf = nullptr;
static int g_readCalls = 0;
static uint8_t FakeRead(void* self)
{
    g_lastSelf = self;
    ++g_readCalls;
    return g_cvarValue;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const site = game.base + 0x6767633;

    // ---- the shared setting ----
    const uint8_t* setPtr = nullptr;
    const char* setName = nullptr;
    Check(DiscoverDialogueSubtitlesSetting(game, &setPtr, &setName) && setPtr == game.base + 0x941DAB0 &&
              setName == reinterpret_cast<const char*>(game.base + 0x8613500),
          "persub: bDialogueSubtitles:GamePlay at exe+0x941DAB0 (name exe+0x8613500)");

    // ---- PersuasionSubtitleFix: discovery, fail closed, install ----
    PersuasionSubtitleInfo d{};
    const bool discovered = PersuasionSubtitleDiscover(game, &d);
    Check(discovered, "persub: discovery finds the HUD subtitle gate and the setting");
    if (discovered)
        Check(d.gate == game.base + 0x67675F9 && d.site == site && d.getFloat == game.base + 0x66F1EE0 &&
                  d.menuTile == game.base + 0x66F1F80 && d.hide == game.base + 0x67677D4 && d.setting == game.base + 0x941DAB0,
              "persub: gate exe+0x67675F9, call exe+0x6767633 -> exe+0x66F1EE0, menu look-up exe+0x66F1F80, hide exe+0x67677D4");

    uint8_t before[5];
    memcpy(before, site, sizeof before);
    {
        uint8_t* const b = site - 7;  // `mov edx,0FA1h` -> 0FA2h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xA2};
        const bool setUp = orig[0] == 0xA1 && WriteCode(b, changed);
        Check(setUp, "persub: test set-up, one byte of the gate changed");
        if (setUp) {
            PersuasionSubtitleInfo x{};
            const bool found = PersuasionSubtitleDiscover(game, &x);
            const bool refused = !ApplyPersuasionSubtitleFix(true);
            WriteCode(b, orig);
            Check(!found && refused && memcmp(site, before, sizeof before) == 0 && !PersuasionSubtitleFixState(&x, nullptr, nullptr) &&
                      LogContains("[persub] code not found: PersuasionSubtitleFix not installed"),
                  "persub: a changed gate byte: not installed, nothing written, one log line");
        }
    }

    Check(ApplyPersuasionSubtitleFix(true), "persuasion subtitle fix installed");
    PersuasionSubtitleInfo s{};
    if (!Installed(PersuasionSubtitleFixState(&s, nullptr, nullptr), "PersuasionSubtitleFix (HUD subtitle gate)")) return;
    Check(s.site == site && site[0] == 0xE8, "persub: the gate's tile read is still a call");
    const uint8_t* const stub = site + 5 + *reinterpret_cast<const int32_t*>(site + 1);
    Check(stub == s.stub && stub[0] == 0xFF && stub[1] == 0x25 && *reinterpret_cast<void* const*>(stub + 6) == s.hook,
          "persub: the call goes to the stub, the stub jumps to the hook");
    Check(ApplyPersuasionSubtitleFix(true), "persub: second installation finds the fix in place");

    // ---- fakes: setting, objects ----
    static const char name[] = "bDialogueSubtitles:GamePlay";
    static struct { uint8_t value; uint8_t pad[7]; const char* name; } setting{1, {}, name};
    DialogueSubtitlesSettingTestSetup(reinterpret_cast<const uint8_t*>(&setting), name);

    // objects (zeroed, 0x100 bytes each): the class, its two functions, the parameter, a HUD widget and a persuasion one
    static uint8_t cls[0x100], fn[0x100], sib[0x100], prm[0x100], layoutCls[0x100], layout[0x100], tree[0x100], widget[0x100];
    static uint8_t otherCls[0x100], other[0x100], otherTree[0x100], otherWidget[0x100], dup[0x100];
    for (uint8_t* o : {cls, fn, sib, prm, layoutCls, layout, tree, widget, otherCls, other, otherTree, otherWidget, dup})
        memset(o, 0, 0x100);
    auto put = [](uint8_t* o, size_t off, const void* v) { memcpy(o + off, &v, 8); };
    SetName(cls, 2);  // WBP_ModernHud_Subtitle_C
    put(cls, 0x48, fn);  // Children: fn -> sib
    SetName(fn, 1);
    put(fn, 0x20, cls);
    put(fn, 0x28, sib);
    const uint32_t flags = 0x0C020000;
    memcpy(fn + 0xB0, &flags, 4);
    fn[0xB4] = 1;
    fn[0xB6] = 1;
    put(fn, 0x50, prm);
    void* const pi = reinterpret_cast<void*>(&FakeProcessInternal);
    put(fn, 0xD8, pi);
    SetName(sib, 5);  // ShowHide
    put(sib, 0x20, cls);
    put(sib, 0xD8, pi);
    { const uint32_t n = 4; memcpy(prm + 0x20, &n, 4); }  // InVisibility
    { const int32_t es = 1; memcpy(prm + 0x34, &es, 4); }
    { const uint64_t pf = 0x8001040000294ull; memcpy(prm + 0x38, &pf, 8); }
    prm[0x73] = 0xFF;
    SetName(layoutCls, 3);  // WBP_ModernHud_PrimaryLayout_C
    put(layout, 0x10, layoutCls);
    SetName(tree, 7);
    put(tree, 0x20, layout);
    put(widget, 0x20, tree);
    SetName(otherCls, 6);  // the persuasion screen
    put(other, 0x10, otherCls);
    put(otherTree, 0x20, other);
    put(otherWidget, 0x20, otherTree);
    // GUObjectArray: chunk table at +0x10, NumElements at +0x24; items {obj, flags, cluster, serial}
    struct Item {
        void* obj;
        int32_t flags, cluster, serial, pad;
    };
    static Item items[8];
    static Item* chunks[1] = {items};
    static uint8_t array[0x40];
    memset(items, 0, sizeof items);
    memset(array, 0, sizeof array);
    items[0].obj = cls;
    items[1].obj = sib;
    items[2].obj = fn;
    items[2].serial = 7;
    items[3].obj = widget;
    int32_t num = 4;
    put(array, 0x10, chunks);
    memcpy(array + 0x24, &num, 4);
    const uint8_t* const textLo = reinterpret_cast<const uint8_t*>(&FakeProcessInternal) - 16;
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeGetFloat), reinterpret_cast<void*>(&FakeMenuTile),
                                reinterpret_cast<void*>(&TestFName), array, textLo, textLo + 64);
    SetPersuasionSubtitleFixEnabled(true);

    // ---- the gate hook ----
    using Hook = float (*)(void*, uint32_t);
    const Hook hook = reinterpret_cast<Hook>(s.hook);
    static int tile = 0, wheel = 0;
    g_persuasion = &wheel;
    g_value = 2.0f;
    Check(hook(&tile, 0xFA1) == 2.0f && g_lastTile == &tile && g_lastTrait == 0xFA1,
          "persub: a visible dialogue window: the game's value, arguments passed through");
    g_value = 1.0f;
    g_persuasion = nullptr;
    Check(hook(&tile, 0xFA1) == 1.0f && g_lastType == 0x40A, "persub: dialogue hidden, no persuasion wheel (barter etc.): stock");
    g_persuasion = &wheel;
    Check(hook(&tile, 0xFA1) == 1.0f, "persub: persuasion open, Dialogue Subtitles on: the gate as the game (Show)");
    setting.value = 0;
    Check(hook(&tile, 0xFA1) == 2.0f, "persub: persuasion open, Dialogue Subtitles off: the gate hides the HUD subtitle");
    SetPersuasionSubtitleFixEnabled(false);
    Check(hook(&tile, 0xFA1) == 1.0f && LogContains("[persub] PersuasionSubtitleFix off"), "persub: switched off live: stock");
    SetPersuasionSubtitleFixEnabled(true);
    setting.value = 1;

    // ---- the widget function: found by a walk in slices once the names exist (no persuasion menu needed), Func set ----
    g_persuasion = nullptr;
    PersuasionSubtitleTestSlice(2, true);  // 2 items a frame: the 4 fake objects take two frames
    PersuasionSubtitleFrameEnd();
    uint32_t walks = 0, wframes = 0;
    bool walking = false;
    Check(!PersuasionSubtitleWalkState(&walks, &wframes, &walking) && walking && walks == 1 && wframes == 1 &&
              *reinterpret_cast<void**>(fn + 0xD8) == pi,
          "persub: first frame: the walk has started, one slice done, the widget function untouched");
    PersuasionSubtitleFrameEnd();
    Check(PersuasionSubtitleWalkState(&walks, &wframes, &walking) && !walking && walks == 1 && wframes == 2 &&
              *reinterpret_cast<void**>(fn + 0xD8) == s.widgetHook && *reinterpret_cast<void**>(sib + 0xD8) == pi &&
              LogContains("runs through the fix") && LogContains("longest slice"),
          "persub: second frame: walk done, \"Update Subtitle Visibility\" runs through the fix (ShowHide untouched), slice time logged");
    PersuasionSubtitleFrameEnd();
    g_persuasion = &wheel;
    PersuasionSubtitleFrameEnd();
    Check(PersuasionSubtitleWalkState(&walks, nullptr, &walking) && walks == 1 && !walking,
          "persub: later frames and a persuasion opening: checked, no new walk");
    PersuasionSubtitleInfo s2{};
    PersuasionSubtitleFixState(&s2, nullptr, nullptr);
    Check(s2.widgetFunc == fn, "persub: the set function is the one found");

    // the override, called as UFunction::Invoke would: (context, frame, result); frame Node +0x10, Locals +0x28
    using Native = void (*)(void*, uint8_t*, void*);
    const Native over = reinterpret_cast<Native>(s.widgetHook);
    static uint8_t frame[0x80], locals[16];
    memset(frame, 0, sizeof frame);
    put(frame, 0x10, fn);
    put(frame, 0x28, locals);
    auto call = [&](uint8_t* ctx, uint8_t show) {
        locals[0] = show;
        g_piSaw = 0xEE;
        const int before = g_piCalls;
        over(ctx, frame, nullptr);
        return g_piCalls == before + 1 ? g_piSaw : 0xEE;
    };
    Check(call(widget, 1) == 0, "persub: HUD layer, persuasion open, option on: show passed as hide");
    Check(call(widget, 0) == 0, "persub: a hide stays a hide");
    Check(call(otherWidget, 1) == 1, "persub: another widget of the class (not in the HUD layer): as the game");
    g_persuasion = nullptr;
    Check(call(widget, 1) == 1, "persub: no persuasion menu: as the game");
    g_persuasion = &wheel;
    setting.value = 0;
    Check(call(widget, 1) == 1, "persub: option off (the gate hides the view model instead): as the game");
    setting.value = 1;
    SetPersuasionSubtitleFixEnabled(false);
    Check(call(widget, 1) == 1, "persub: switched off live: as the game");
    SetPersuasionSubtitleFixEnabled(true);
    put(frame, 0x10, sib);
    Check(call(widget, 1) == 1, "persub: a frame of another function: as the game");
    put(frame, 0x10, fn);
    uint64_t offFrames = 0, hudHidden = 0;
    PersuasionSubtitleFixState(&s2, &offFrames, &hudHidden);
    Check(offFrames == 1 && hudHidden == 1, "persub: counters (1 gate frame for option off, 1 HUD show kept hidden)");
    // a name that does not hold: the setting not trusted -> stock
    DialogueSubtitlesSettingTestSetup(reinterpret_cast<const uint8_t*>(&setting), name + 1);
    setting.value = 0;
    Check(hook(&tile, 0xFA1) == 1.0f && call(widget, 1) == 1 && LogContains("does not hold its name"),
          "persub: a setting that does not hold its name: both parts as the game, one log line");
    setting.value = 1;
    DialogueSubtitlesSettingTestSetup(reinterpret_cast<const uint8_t*>(&setting), name);

    // ---- refusals: two candidates (and no repeated walks); another shape; Func outside the game's code; a dead object ----
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeGetFloat), reinterpret_cast<void*>(&FakeMenuTile),
                                reinterpret_cast<void*>(&TestFName), array, textLo, textLo + 64);
    put(fn, 0xD8, pi);
    memcpy(dup, fn, sizeof dup);
    items[4].obj = dup;
    num = 5;
    memcpy(array + 0x24, &num, 4);
    g_persuasion = nullptr;
    for (int i = 0; i < 40; ++i) PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi && *reinterpret_cast<void**>(dup + 0xD8) == pi &&
              LogContains("(expected 1): the HUD copy stays") && !PersuasionSubtitleWalkState(&walks, nullptr, nullptr) && walks == 1,
          "persub: two candidates: nothing set, one log line, no second walk while nothing changes");
    for (int k = 0; k < 4; ++k) {  // four persuasion openings: a walk again at each, at most 3 in all
        g_persuasion = nullptr;
        PersuasionSubtitleFrameEnd();
        g_persuasion = &wheel;
        PersuasionSubtitleFrameEnd();
    }
    Check(!PersuasionSubtitleWalkState(&walks, nullptr, nullptr) && walks == 3, "persub: a failing walk is retried at openings, 3 walks at most");
    num = 4;
    memcpy(array + 0x24, &num, 4);
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeGetFloat), reinterpret_cast<void*>(&FakeMenuTile),
                                reinterpret_cast<void*>(&TestFName), array, textLo, textLo + 64);
    fn[0xB6] = 2;  // ParmsSize 2
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi && LogContains("has another shape"), "persub: another shape: nothing set");
    fn[0xB6] = 1;
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeGetFloat), reinterpret_cast<void*>(&FakeMenuTile),
                                reinterpret_cast<void*>(&TestFName), array, textLo + 32, textLo + 64);
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi, "persub: Func outside the game's code: nothing set");
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeGetFloat), reinterpret_cast<void*>(&FakeMenuTile),
                                reinterpret_cast<void*>(&TestFName), array, textLo, textLo + 64);
    items[2].flags = 1 << 29;  // the function's item being destroyed
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi, "persub: an object being destroyed is not taken");
    items[2].flags = 0;
    PersuasionSubtitleTestSlice(0, true);
    PersuasionSubtitleTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    LogPersuasionSubtitleFixStats();

    // ---- DialogueSubtitlesSettingFix ----
    uint8_t* const dsite = game.base + 0x46388DE;
    DialogueSubtitlesSettingInfo dd{};
    const bool dfound = DialogueSubtitlesSettingDiscover(game, &dd);
    Check(dfound && dd.thunk == game.base + 0x46388C0 && dd.site == dsite && dd.read == game.base + 0x491E9C0 &&
              dd.cvarSlot == game.base + 0x9307CF8 && dd.setting == game.base + 0x941DAB0,
          "dlgsub: GetSubtitleVisibilityCVarSettings exec exe+0x46388C0, call exe+0x46388DE -> exe+0x491E9C0, cvar slot exe+0x9307CF8");
    uint8_t dbefore[5];
    memcpy(dbefore, dsite, sizeof dbefore);
    {
        uint8_t* const b = dsite + 5;  // `mov [rbx],al` -> `mov [rbx],cl`
        const uint8_t orig[1] = {b[1]}, changed[1] = {0x0B};
        const bool setUp = b[0] == 0x88 && orig[0] == 0x03 && WriteCode(b + 1, changed);
        Check(setUp, "dlgsub: test set-up, one byte of the exec function changed");
        if (setUp) {
            DialogueSubtitlesSettingInfo x{};
            const bool found = DialogueSubtitlesSettingDiscover(game, &x);
            const bool refused = !ApplyDialogueSubtitlesSettingFix();
            WriteCode(b + 1, orig);
            Check(!found && refused && memcmp(dsite, dbefore, sizeof dbefore) == 0 &&
                      !DialogueSubtitlesSettingFixState(&x, nullptr, nullptr) &&
                      LogContains("[dlgsub] code not found: DialogueSubtitlesSettingFix not installed"),
                  "dlgsub: a changed byte in the exec function: not installed, nothing written, one log line");
        }
    }
    Check(ApplyDialogueSubtitlesSettingFix(), "dialogue subtitles setting fix installed");
    DialogueSubtitlesSettingInfo ds{};
    if (!Installed(DialogueSubtitlesSettingFixState(&ds, nullptr, nullptr), "DialogueSubtitlesSettingFix (line text)"))
        return;
    const uint8_t* const dstub = dsite + 5 + *reinterpret_cast<const int32_t*>(dsite + 1);
    Check(dsite[0] == 0xE8 && dstub == ds.stub && dstub[0] == 0xFF && dstub[1] == 0x25 &&
              *reinterpret_cast<void* const*>(dstub + 6) == ds.hook,
          "dlgsub: the call goes to the stub, the stub jumps to the hook");
    Check(ApplyDialogueSubtitlesSettingFix(), "dlgsub: second installation finds the fix in place");
    using ReadHook = uint8_t (*)(void*);
    const ReadHook rd = reinterpret_cast<ReadHook>(ds.hook);
    DialogueSubtitlesFixTestSetup(reinterpret_cast<void*>(&FakeRead));
    SetDialogueSubtitlesSettingFixEnabled(true);
    static int vm = 0;
    setting.value = 1;
    g_cvarValue = 1;
    Check(rd(&vm) == 1 && g_lastSelf == &vm, "dlgsub: option on: the game's answer (1), the object passed through");
    setting.value = 0;
    Check(rd(&vm) == 0, "dlgsub: option off: the line text collapsed (0)");
    g_cvarValue = 0;
    Check(rd(&vm) == 0, "dlgsub: cvar off: 0 as the game");
    g_cvarValue = 1;
    SetDialogueSubtitlesSettingFixEnabled(false);
    Check(rd(&vm) == 1 && LogContains("[dlgsub] DialogueSubtitlesSettingFix off"), "dlgsub: switched off live: as the game");
    SetDialogueSubtitlesSettingFixEnabled(true);
    DialogueSubtitlesSettingTestSetup(reinterpret_cast<const uint8_t*>(&setting), name + 1);
    Check(rd(&vm) == 1 && g_readCalls == 5, "dlgsub: a setting that does not hold its name: as the game");
    uint64_t hidden = 0, shown = 0;
    DialogueSubtitlesSettingFixState(&ds, &hidden, &shown);
    Check(hidden == 1 && shown == 2, "dlgsub: counters (1 hidden, 2 shown)");
    DialogueSubtitlesFixTestSetup(nullptr);
    DialogueSubtitlesSettingTestSetup(static_cast<const uint8_t*>(nullptr), nullptr);
    LogDialogueSubtitlesSettingFixStats();
    setting.value = 1;
}

}  // namespace persub
