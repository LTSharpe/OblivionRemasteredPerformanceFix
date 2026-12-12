// PersuasionSubtitleFix self-test (issue #57), included by selftest.cpp: the in-game subtitle option (Altar.Subtitle.Visibility's
// value slot, found by its registration and the game's own read; fail closed on a changed byte, before the first discovery
// is cached) on the mapped exe (build 19115871); the key's discovery, fail closed on a changed gate byte (not installed,
// nothing written, one log line), not installed without NpcCreationPacing's frame hook, the install (nothing written in the
// game's code); then with fakes: the option's answers (on, off, not registered), the widget function found by name in a fake
// GUObjectArray and its Func set, the override (a show of the HUD layer's instance becomes a hide only for "persuasion open
// + option on"), the refusals (two candidates, another shape), the live switch.
#pragma once
namespace persub {

static uint32_t g_lastType = 0;
static void* g_persuasion = nullptr;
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

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const site = game.base + 0x6767633;  // the gate's tile read (not changed any more)

    // ---- the subtitle option: fail closed on a changed byte of the game's read (before the first discovery is cached) ----
    const uint8_t* slot = nullptr;
    const uint8_t* rdFn = nullptr;
    {
        uint8_t* const b = game.base + 0x491E9C0 + 10;  // `ret` of the native read -> int3
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xCC};
        const bool setUp = orig[0] == 0xC3 && b[-3] == 0x0F && WriteCode(b, changed);
        Check(setUp, "subset: test set-up, the option's read changed");
        if (setUp) {
            const bool found = DiscoverSubtitleOption(game, &slot, &rdFn);
            WriteCode(b, orig);
            Check(!found && LogContains("[subset] the Subtitle Visibility option's read not found"),
                  "subset: the option's read changed: not found, one log line");
        }
    }
    Check(DiscoverSubtitleOption(game, &slot, &rdFn) && slot == game.base + 0x9307CF8 && rdFn == game.base + 0x491E9C0,
          "subset: Altar.Subtitle.Visibility's value slot exe+0x9307CF8, read by exe+0x491E9C0");

    // ---- PersuasionSubtitleFix: discovery, fail closed, install ----
    PersuasionSubtitleInfo d{};
    const bool discovered = PersuasionSubtitleDiscover(game, &d);
    Check(discovered, "persub: discovery finds the HUD subtitle gate, the menu look-up and the option");
    if (discovered)
        Check(d.gate == game.base + 0x67675F9 && d.menuTile == game.base + 0x66F1F80 && d.hide == game.base + 0x67677D4 &&
                  d.optionSlot == game.base + 0x9307CF8,
              "persub: gate exe+0x67675F9, menu look-up exe+0x66F1F80, hide exe+0x67677D4, option slot exe+0x9307CF8");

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
            Check(!found && refused && memcmp(site, before, sizeof before) == 0 && !PersuasionSubtitleFixState(&x, nullptr) &&
                      LogContains("[persub] code not found: PersuasionSubtitleFix not installed"),
                  "persub: a changed gate byte: not installed, nothing written, one log line");
        }
    }
    {
        PersuasionSubtitleInfo x{};
        Check(!ApplyPersuasionSubtitleFix(false) && !PersuasionSubtitleFixState(&x, nullptr) &&
                  LogContains("[persub] NpcCreationPacing's frame hook is not installed: PersuasionSubtitleFix not installed"),
              "persub: without NpcCreationPacing's frame hook: not installed, one log line");
    }

    Check(ApplyPersuasionSubtitleFix(true), "persuasion subtitle fix installed");
    PersuasionSubtitleInfo s{};
    if (!Installed(PersuasionSubtitleFixState(&s, nullptr), "PersuasionSubtitleFix (HUD-layer widget function)")) return;
    Check(memcmp(site, before, sizeof before) == 0 && s.menuTile == game.base + 0x66F1F80 && s.widgetFunc == nullptr &&
              LogContains("nothing is written in the game's code"),
          "persub: installed, the gate's bytes unchanged, no widget function set yet");
    Check(ApplyPersuasionSubtitleFix(true), "persub: second installation finds the fix in place");

    // ---- fakes: the option's value slot ----
    static uint8_t optValue = 1;
    static const uint8_t* optSlot = &optValue;
    SubtitleOptionTestSetup(reinterpret_cast<const uint8_t*>(&optSlot));
    Check(SubtitleOptionOn() == 1, "subset: option on: 1");
    optValue = 0;
    Check(SubtitleOptionOn() == 0, "subset: option off: 0");
    optValue = 2;
    Check(SubtitleOptionOn() == 1, "subset: any nonzero byte: on");
    optSlot = nullptr;
    Check(SubtitleOptionOn() == -1, "subset: the cvar not registered yet (empty slot): -1, the game's behaviour");
    optSlot = &optValue;
    optValue = 1;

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
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeMenuTile), reinterpret_cast<void*>(&TestFName), array, textLo,
                                textLo + 64);
    SetPersuasionSubtitleFixEnabled(true);

    static int wheel = 0;
    SetPersuasionSubtitleFixEnabled(false);
    Check(LogContains("[persub] PersuasionSubtitleFix off"), "persub: switched off live: logged");
    SetPersuasionSubtitleFixEnabled(true);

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
    PersuasionSubtitleFixState(&s2, nullptr);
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
    optValue = 0;
    Check(call(widget, 1) == 1, "persub: option off (the game hides both copies itself): as the game");
    optValue = 1;
    optSlot = nullptr;
    Check(call(widget, 1) == 1, "persub: option not known: as the game");
    optSlot = &optValue;
    SetPersuasionSubtitleFixEnabled(false);
    Check(call(widget, 1) == 1, "persub: switched off live: as the game");
    SetPersuasionSubtitleFixEnabled(true);
    put(frame, 0x10, sib);
    Check(call(widget, 1) == 1, "persub: a frame of another function: as the game");
    put(frame, 0x10, fn);
    uint64_t hudHidden = 0;
    PersuasionSubtitleFixState(&s2, &hudHidden);
    Check(hudHidden == 1, "persub: counter (1 HUD show kept hidden)");

    // ---- refusals: two candidates (and no repeated walks); another shape; Func outside the game's code; a dead object ----
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeMenuTile), reinterpret_cast<void*>(&TestFName), array, textLo,
                                textLo + 64);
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
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeMenuTile), reinterpret_cast<void*>(&TestFName), array, textLo,
                                textLo + 64);
    fn[0xB6] = 2;  // ParmsSize 2
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi && LogContains("has another shape"), "persub: another shape: nothing set");
    fn[0xB6] = 1;
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeMenuTile), reinterpret_cast<void*>(&TestFName), array,
                                textLo + 32, textLo + 64);
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi, "persub: Func outside the game's code: nothing set");
    PersuasionSubtitleTestSetup(reinterpret_cast<void*>(&FakeMenuTile), reinterpret_cast<void*>(&TestFName), array, textLo,
                                textLo + 64);
    items[2].flags = 1 << 29;  // the function's item being destroyed
    PersuasionSubtitleFrameEnd();
    Check(*reinterpret_cast<void**>(fn + 0xD8) == pi, "persub: an object being destroyed is not taken");
    items[2].flags = 0;
    PersuasionSubtitleTestSlice(0, true);
    PersuasionSubtitleTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr);
    LogPersuasionSubtitleFixStats();

    SubtitleOptionTestSetup(nullptr);
}

}  // namespace persub
