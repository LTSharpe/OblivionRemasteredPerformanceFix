// SettingsPagesSpread self-test (S-051 / S-071), included by selftest.cpp: discovery on the mapped exe and the install's
// entry jumps, the value comparison, the time rule, then the page logic on a fake settings menu: fake classes, tables,
// pages and rows laid out as the game's, the page's script functions played by a fake ProcessEvent. Every page is compared
// child by child with the page the fake game makes in one call.
#pragma once
#include <algorithm>
#include <memory>
#include <vector>
#include <string>
#include <cstdlib>
namespace settingspages {

struct TArr { uint8_t* data; int32_t num, max; };
struct FStr { wchar_t* data; int32_t num, max; };
struct Cmd { FStr name, value; };

// ---- the fake engine
static std::vector<std::wstring> g_names;
static std::vector<std::unique_ptr<uint8_t[]>> g_mem;
static uint64_t g_clock = 1000000;
static int64_t g_work = 5000;
static double g_period = 16667;
static std::vector<void*> g_dead, g_reborn;  // gone; gone and another object made at the same address
static uint8_t* g_gameInstance;
static bool g_modRow = false;  // a UI mod adds its own row after the page's BP_OnActivated
static int g_applySaw = -1;    // children of the page when the game's ApplyNewValue ran
static uint8_t* g_applyPage;
static int g_runs = 0, g_gameBuilds = 0, g_allocs = 0;
static std::vector<std::wstring> g_ran;
static std::wstring g_live[8];
static uint8_t *g_panelCls, *g_labelCls, *g_rowCls, *g_scrollCls, *g_slotCls, *g_menuCls, *g_switchCls, *g_tableCls, *g_settings;
static uint8_t *g_fClear, *g_fHave, *g_fLabel, *g_fRow, *g_fActivated, *g_fSetBar, *g_fPopulate;
static uint8_t g_focusCode[0x200];
// closing: a widget's Slate wrapper's reference counts at MyGCWidget (kGc, kGc + 8)
constexpr uint32_t kGc = 0x160;
struct Ctrl { void** vt; int32_t shared, weak; uint8_t* w; };
static bool g_closing = false;         // the engine's part of closing is there
static uint8_t *g_fHover, *g_fFocus, *g_fInside;
static std::vector<int> g_gone;        // ids of the rows whose wrapper died, in order
static int g_ctrlFreed = 0, g_goneCost = 700, g_clears = 0;
static bool g_mouse = false, g_loading = false, g_goneSends = false;

constexpr uint32_t kData = 0x520, kWidgets = 0x530, kPop = 0x540, kSlotOff = 0x28, kCat = 0x20, kCatTable = 0x18, kRow = 0x138;
// a key list (Keyboard & Mouse, Controller): its class, table and rows
static uint8_t *g_keyCls, *g_keyTableCls, *g_keyRowCls, *g_keyLabelCls, *g_pageSwCls, *g_saveCls;
static uint8_t *g_fkClear, *g_fkPopulate, *g_fkActivated, *g_fGetIndex, *g_fSetIndex, *g_fGetSwitcher;
static uint8_t* g_landing = nullptr;   // the page the menu shows when it is activated
static int g_keyBreak = -1;            // the game's Populate leaves out this row (a list we do not know how to make in parts)
static int g_keyFills = 0, g_keyCost = 1300, g_keyClears = 0;
static int g_keyHook = 0;              // a script mod sees Populate called: 1 adds its own row to the table if it is not there, 2 takes one out
static int g_saved[64], g_mapped[64];  // the saved keys and the live input mapping, by action
static int g_listenSaw = -1, g_keyRegistered = 0;
static uint8_t* g_listenPage = nullptr;
constexpr uint32_t kKTable = 0x560, kKWidgets = 0x568, kKPop = 0x578, kKListen = 0x579, kKRow = 0x60, kKRowData = 0x620, kKIndex = 0x578, kMenuPages = 0x718;
constexpr uint32_t kTableRows = 0x30, kSlots = 0x150, kBar = 0x160, kContent = 0x30, kParent = 0x38, kLocked = 0x700, kModified = 0x708;

static uint8_t* New(size_t n)
{
    g_mem.emplace_back(new uint8_t[n]());
    return g_mem.back().get();
}
template <class T> static void Put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
template <class T> static T Get(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }
static uint32_t Name(const wchar_t* t)
{
    for (size_t i = 0; i < g_names.size(); ++i)
        if (g_names[i] == t) return static_cast<uint32_t>(i + 1);
    g_names.push_back(t);
    return static_cast<uint32_t>(g_names.size());
}
static void* FakeFname(void* out, const wchar_t* t, int)
{
    const uint64_t id = Name(t);
    memcpy(out, &id, 8);
    return out;
}
static uint8_t* Class(const wchar_t* name)
{
    uint8_t* const c = New(0x200);
    Put<uint64_t>(c, 0x18, Name(name));
    return c;
}
static uint8_t* Obj(size_t n, uint8_t* cls, uint8_t* outer = nullptr)
{
    uint8_t* const o = New(n);
    Put(o, 0x10, cls), Put(o, 0x20, outer);
    return o;
}
static uint8_t* Prop(uint8_t* st, const wchar_t* name, const wchar_t* kind, int size, uint32_t off, uint8_t* inner = nullptr)
{
    uint8_t *const p = New(0x80), *const fc = New(16);
    Put<uint64_t>(fc, 0, Name(kind));
    Put(p, 0x08, fc), Put<uint64_t>(p, 0x20, Name(name)), Put<int32_t>(p, 0x34, size), Put<uint32_t>(p, 0x44, off);
    if (wcscmp(kind, L"ArrayProperty") == 0) Put(p, 0x78, inner);
    else if (inner) Put(p, 0x70, inner);
    if (wcscmp(kind, L"BoolProperty") == 0) p[0x71] = 0, p[0x72] = 1, p[0x73] = 0xFF;
    if (st) Put(p, 0x18, Get<uint8_t*>(st, 0x50)), Put(st, 0x50, p);
    return p;
}
static uint8_t* Fn(uint8_t* cls, const wchar_t* name, int parms, int size, int script)
{
    uint8_t* const f = New(0x100);
    Put<uint64_t>(f, 0x18, Name(name)), f[0xB4] = static_cast<uint8_t>(parms), Put<uint16_t>(f, 0xB6, static_cast<uint16_t>(size)), Put<int32_t>(f, 0x68, script);
    Put(f, 0x28, Get<uint8_t*>(cls, 0x48)), Put(cls, 0x48, f);
    return f;
}
static uint8_t* StructArray(const wchar_t* stName, uint8_t* st, int stride)
{
    (void)stName;
    return Prop(nullptr, L"Inner", L"StructProperty", stride, 0, st);
}
static void Push(uint8_t* owner, size_t off, void* v)
{
    TArr a = Get<TArr>(owner, off);
    if (!a.data) a.data = New(8 * 256), a.max = 256;
    reinterpret_cast<void**>(a.data)[a.num++] = v;
    Put(owner, off, a);
}
static void MakeClasses(int rowScript = 974, int keyScript = 1518, uint8_t clearFirst = 0x4C)
{
    g_mem.clear(), g_names.clear(), g_gameInstance = nullptr;
    uint8_t *const row = New(0x200), *const cat = New(0x200);
    Prop(row, L"SubType", L"EnumProperty", 1, 0x132), Prop(row, L"bIsHiddenInUI", L"BoolProperty", 1, 0x130), Prop(row, L"PlatformFlag", L"IntProperty", 4, 0x12C);
    Prop(cat, L"Settings", L"ObjectProperty", 8, kCatTable);
    g_tableCls = Class(L"VModernSettingTable");
    Prop(g_tableCls, L"Settings", L"ArrayProperty", 0x10, kTableRows, StructArray(L"row", row, kRow));
    uint8_t* const base = Class(L"Widget");
    Prop(base, L"Slot", L"ObjectPtrProperty", 8, kSlotOff);
    Prop(base, L"bIsEnabled", L"BoolProperty", 1, 0x40), Prop(base, L"Visibility", L"EnumProperty", 1, 0x41);
    g_fHover = Fn(base, L"IsHovered", 1, 1, 0), g_fFocus = Fn(base, L"HasAnyUserFocus", 1, 1, 0), g_fInside = Fn(base, L"HasFocusedDescendants", 1, 1, 0);
    g_panelCls = Class(L"WBP_Modern_Settings_SettingsPanel_C");
    Put(g_panelCls, 0x40, base);
    Prop(g_panelCls, L"Data", L"ArrayProperty", 0x10, kData, StructArray(L"cat", cat, kCat));
    Prop(g_panelCls, L"SettingsWidget", L"ArrayProperty", 0x10, kWidgets), Prop(g_panelCls, L"IsPopulated", L"BoolProperty", 1, kPop);
    g_fPopulate = Fn(g_panelCls, L"Populate", 1, 0x10, 1071), g_fClear = Fn(g_panelCls, L"Clear", 0, 0, 65);
    g_fHave = Fn(g_panelCls, L"HaveAnySettingsForCurrentPlatform", 2, kCat + 1, 472);
    g_fLabel = Fn(g_panelCls, L"CreateSettingCategoryWidget", 1, kCat, 297), g_fRow = Fn(g_panelCls, L"CreateSettingWidget", 1, kRow, rowScript);
    g_fActivated = Fn(g_panelCls, L"BP_OnActivated", 0, 0, 14);
    Fn(g_panelCls, L"ExecuteUbergraph_WBP_Modern_Settings_SettingsPanel", 1, 4, 1263), Fn(g_panelCls, L"Destruct", 0, 0, 18);
    g_scrollCls = Class(L"ScrollBox");
    Prop(g_scrollCls, L"Slots", L"ArrayProperty", 0x10, kSlots), Prop(g_scrollCls, L"ScrollBarVisibility", L"EnumProperty", 1, kBar);
    g_fSetBar = Fn(g_scrollCls, L"SetScrollBarVisibility", 1, 1, 0);
    g_slotCls = Class(L"PanelSlot");
    Prop(g_slotCls, L"Content", L"ObjectProperty", 8, kContent), Prop(g_slotCls, L"Parent", L"ObjectProperty", 8, kParent);
    Prop(g_slotCls, L"Padding", L"StructProperty", 0x10, 0x40);
    g_switchCls = Class(L"WidgetSwitcher");
    Prop(g_switchCls, L"Slots", L"ArrayProperty", 0x10, kSlots);
    g_menuCls = Class(L"WBP_Modern_SettingsMenu_C");
    Prop(g_menuCls, L"bIsSettingsLocked", L"BoolProperty", 1, kLocked), Prop(g_menuCls, L"ModifiedSettingWidgets", L"ArrayProperty", 0x10, kModified);
    g_labelCls = Class(L"Label"), g_rowCls = Class(L"Row");
    Put(g_labelCls, 0x40, base), Put(g_rowCls, 0x40, base);
    for (const wchar_t* n : {L"ByteProperty", L"ObjectPtrProperty"}) Name(n);
    Prop(g_menuCls, L"PageSwitcher", L"ObjectProperty", 8, kMenuPages);
    g_pageSwCls = Class(L"WBP_Modern_Settings_PageSwitcher_C"), g_saveCls = Class(L"WBP_Modern_Settings_SaveLoadPage_C");
    Put(g_saveCls, 0x40, base);
    g_fGetSwitcher = Fn(g_pageSwCls, L"GetSwitcher", 1, 8, 0);
    uint8_t* const keyRow = New(0x200);
    g_keyTableCls = Class(L"VModernRebindTable");
    Prop(g_keyTableCls, L"RebindSettings", L"ArrayProperty", 0x10, kTableRows, StructArray(L"key", keyRow, kKRow));
    g_keyCls = Class(L"WBP_Modern_Settings_RebindPanel_ScrollBox_C");
    Put(g_keyCls, 0x40, base);
    Prop(g_keyCls, L"RebindDataTable", L"ObjectProperty", 8, kKTable), Prop(g_keyCls, L"WidgetArray", L"ArrayProperty", 0x10, kKWidgets);
    Prop(g_keyCls, L"IsPopulated", L"BoolProperty", 1, kKPop), Prop(g_keyCls, L"ListenState", L"BoolProperty", 1, kKListen);
    g_fkPopulate = Fn(g_keyCls, L"Populate", 1, 8, keyScript), g_fkClear = Fn(g_keyCls, L"Clear", 0, 0, 552), g_fkActivated = Fn(g_keyCls, L"BP_OnActivated", 0, 0, 18);
    uint8_t* const code = New(552);
    code[0] = clearFirst, code[1] = 0x25, code[2] = 0x02;
    Put(g_fkClear, 0x60, code);
    Fn(g_keyCls, L"ResetBindingsToDefault", 0, 0, 435), Fn(g_keyCls, L"BroadcastNavigationIndexChanged", 1, 4, 443), Fn(g_keyCls, L"Destruct", 0, 0, 18);
    Fn(g_keyCls, L"ExecuteUbergraph_WBP_Modern_Settings_RebindPanel_ScrollBox", 1, 4, 609), Fn(g_keyCls, L"Binding", 0, 0, 225), Fn(g_keyCls, L"Unbinding", 0, 0, 409);
    uint8_t* const nativeRow = Class(L"VModernRebindSettingWidget");
    Put(nativeRow, 0x40, base);
    g_fGetIndex = Fn(nativeRow, L"GetCurrentWidgetIndex", 1, 4, 0), g_fSetIndex = Fn(nativeRow, L"SetNavigationIndex", 1, 4, 0);
    g_keyRowCls = Class(L"KeyRow"), g_keyLabelCls = Class(L"KeyLabel");
    Put(g_keyRowCls, 0x40, nativeRow), Put(g_keyLabelCls, 0x40, base);
    Prop(g_keyRowCls, L"RebindSettings", L"StructProperty", kKRow, kKRowData), Prop(g_keyLabelCls, L"RebindData", L"StructProperty", kKRow, kKRowData);
    // the settings object with one saved option ("A" = "1") in its map
    g_settings = New(0x400);
    uint8_t* const e = New(0x28 * 4);
    static wchar_t key[] = L"A";
    wchar_t* const val = reinterpret_cast<wchar_t*>(New(16));
    val[0] = L'1';
    Put(e, 0, FStr{key, 2, 2}), Put(e, 0x10, FStr{val, 2, 2});
    Put(g_settings, 0x1C8, e), Put<int32_t>(g_settings, 0x1D0, 1), Put<uint32_t>(g_settings, 0x1D8, 1), Put<int32_t>(g_settings, 0x1F0, 1);
}
static wchar_t* SavedText() { return Get<FStr>(Get<uint8_t*>(g_settings, 0x1C8), 0x10).data; }

struct RowSpec { int sub = 0; int cost = 1500; bool hidden = false; int platform = 1; int cvar = -1; const wchar_t* value = L""; };
// a row as the page's table holds it (the test's own words in the bytes the code does not read)
static void WriteRow(uint8_t* r, const RowSpec& s, int id)
{
    Put<int32_t>(r, 0, id), Put<int32_t>(r, 4, s.cost), Put<int32_t>(r, 8, s.cvar), Put(r, 0x10, s.value);
    r[0x130] = s.hidden ? 1 : 0, Put<int32_t>(r, 0x12C, s.platform), r[0x132] = static_cast<uint8_t>(s.sub);
}
static uint8_t* Table(const std::vector<RowSpec>& rows, int firstId)
{
    uint8_t* const t = Obj(0x80, g_tableCls);
    uint8_t* const d = New(rows.size() * kRow + 1);
    for (size_t i = 0; i < rows.size(); ++i) WriteRow(d + i * kRow, rows[i], firstId + static_cast<int>(i));
    Put(t, kTableRows, TArr{d, static_cast<int32_t>(rows.size()), static_cast<int32_t>(rows.size())});
    return t;
}
// Owners as in the running game: a page made for a player belongs to the game instance, not to the switcher it is put into; the
// switcher was placed in the designer, so its Outers lead to the menu: widget tree, page switcher, widget tree, menu.
static uint8_t *g_menu, *g_switcher;
static uint8_t* Placed(uint8_t* cls)  // a page of `cls` in the menu's switcher
{
    uint8_t* const p = Obj(0x800, cls, g_gameInstance);
    uint8_t *const scroll = Obj(0x200, g_scrollCls), *const slot = Obj(0x80, g_slotCls);
    scroll[kBar] = 1;
    Put(p, 0x4D0, scroll), Put(p, kSlotOff, slot), Put(slot, kContent, p), Put(slot, kParent, g_switcher);
    Push(g_switcher, kSlots, slot);
    return p;
}
// a key list of n rows: a group label at the first and at every tenth row; row i is the key of action `from` + i
static uint8_t* KeyPage(int n, int from = 0)
{
    uint8_t *const p = Placed(g_keyCls), *const t = Obj(0x80, g_keyTableCls), *const d = New(static_cast<size_t>(n) * kKRow + 1);
    for (int i = 0; i < n; ++i) Put<int32_t>(d + i * kKRow, 0, 7000 + from + i), Put<int32_t>(d + i * kKRow, 4, i % 10 ? 1 : 0), Put<int32_t>(d + i * kKRow, 8, from + i);
    Put(t, kTableRows, TArr{d, n, n}), Put(p, kKTable, t);
    return p;
}
static uint8_t* Panel(const std::vector<std::vector<RowSpec>>& cats)
{
    uint8_t* const p = Placed(g_panelCls);
    uint8_t* const d = New(cats.size() * kCat + 1);
    for (size_t c = 0; c < cats.size(); ++c) Put(d + c * kCat, 0, static_cast<int32_t>(1000 * (c + 1))), Put(d + c * kCat, kCatTable, Table(cats[c], static_cast<int>(1000 * (c + 1) + 1)));
    Put(p, kData, TArr{d, static_cast<int32_t>(cats.size()), static_cast<int32_t>(cats.size())});
    return p;
}
static void NewMenu(bool known = true)
{
    uint8_t* const plain = Class(L"Object");
    if (!g_gameInstance) g_gameInstance = Obj(0x40, plain, Obj(0x40, plain, Obj(0x40, plain)));  // -> engine -> package
    g_menu = Obj(0x800, known ? g_menuCls : plain, g_gameInstance), g_menu[0x348] = 1;
    uint8_t* const pageSwitcher = Obj(0x400, g_pageSwCls, Obj(0x40, plain, g_menu));
    Put(g_menu, kMenuPages, pageSwitcher);
    g_switcher = Obj(0x400, g_switchCls, Obj(0x40, plain, pageSwitcher));
}
static void GoneRow(void* ctrl)  // ~SObjectWidget: the row's Destruct
{
    const Ctrl* const c = static_cast<Ctrl*>(ctrl);
    g_gone.push_back(Get<int32_t>(c->w, 0x600)), g_clock += g_goneCost;
    if (g_goneSends) {
        wchar_t name[] = L"cv6", v[] = L"1";
        const Cmd set{{name, 4, 4}, {v, 2, 2}};
        opf::SettingsPagesTestSetter(&set, false);
    }
}
static void* FreeCtrl(void* ctrl, unsigned) { ++g_ctrlFreed; return ctrl; }
static void Wrap(uint8_t* w)  // shown in Slate: one shared reference, the widget's own weak one
{
    static void* vt[2] = {reinterpret_cast<void*>(&GoneRow), reinterpret_cast<void*>(&FreeCtrl)};
    Ctrl* const c = reinterpret_cast<Ctrl*>(New(sizeof(Ctrl)));
    *c = {vt, 1, 2, w};  // (all shared ones together count as one weak)
    Put<void*>(w, kGc + 8, c);
}
static Ctrl* CtrlOf(uint8_t* w) { return Get<Ctrl*>(w, kGc + 8); }
// VNavigableScrollBox::ClearChildren: the page's list lets its rows go, those nobody else holds die here
static void GameClear(void* page)
{
    ++g_clears;
    uint8_t *const p = static_cast<uint8_t*>(page), *const s = Get<uint8_t*>(p, 0x4D0);
    const TArr a = Get<TArr>(s, kSlots);
    Put(s, kSlots, TArr{}), Put<int32_t>(p, 0x4D8, 0);
    for (int i = a.num - 1; i >= 0; --i)  // UPanelWidget::ClearChildren: from the last to the first
        if (Ctrl* const c = CtrlOf(Get<uint8_t*>(reinterpret_cast<uint8_t**>(a.data)[i], kContent)); c && --c->shared == 0) {
            GoneRow(c);
            if (--c->weak == 0) FreeCtrl(c, 1);
        }
}
static void AddChild(uint8_t* panel, uint8_t* w)
{
    if (g_closing) Wrap(w);
    uint8_t* const s = Obj(0x80, g_slotCls);
    Put(s, kContent, w);
    Push(Get<uint8_t*>(panel, 0x4D0), kSlots, s);
}
static bool RunCommand(const Cmd* c, bool)
{
    const int i = c->name.data[2] - L'0';
    const bool same = g_live[i] == c->value.data;
    if (!same) g_live[i] = c->value.data, ++g_runs, g_ran.push_back(std::wstring(c->name.data) + L"=" + c->value.data);
    return same;
}
static void Event(void* obj, void* fn, void* parms);
static void AddModRow(uint8_t* p)
{
    uint8_t* const w = Obj(0x700, g_labelCls);
    Put<int32_t>(w, 0x600, 9999);
    AddChild(p, w);
}
static void GamePopulate(uint8_t* p)
{
    ++g_gameBuilds;
    Event(p, g_fClear, nullptr);
    const TArr d = Get<TArr>(p, kData);
    for (int c = 0; c < d.num; ++c) {
        uint8_t block[kRow + 16] = {};
        memcpy(block, d.data + c * kCat, kCat);
        Event(p, g_fHave, block);
        if (!block[kCat]) continue;
        Event(p, g_fLabel, d.data + c * kCat);
        const TArr r = Get<TArr>(Get<uint8_t*>(d.data + c * kCat, kCatTable), kTableRows);
        for (int i = 0; i < r.num; ++i) Event(p, g_fRow, r.data + i * kRow);
    }
    p[kPop] |= 1;
    uint8_t two = 2;
    if (Get<uint8_t*>(p, 0x4D0)[kBar] == 1) Event(Get<uint8_t*>(p, 0x4D0), g_fSetBar, &two);
}
// the key page's Populate: its Clear (which the VM leaves at once when its script begins with "return, nothing"), then every row the
// table has at that moment; a key row's Construct enters it in the rebind subsystem and maps its saved key
static void KeyHook(uint8_t* table)  // as the engine's array works: in place while there is room, otherwise a new block with the rows it knows of
{
    TArr a = Get<TArr>(table, kTableRows);
    int at = 0;
    while (at < a.num && Get<int32_t>(a.data + at * kKRow, 0) != (g_keyHook == 1 ? 9000 : 7003)) ++at;
    if (g_keyHook == 1 && at == a.num) {
        if (a.num == a.max) {
            uint8_t* const d = New((a.num + 8) * kKRow);
            memcpy(d, a.data, a.num * kKRow), a.data = d, a.max = a.num + 8;
        }
        uint8_t* const r = a.data + a.num++ * kKRow;
        memset(r, 0, kKRow), Put<int32_t>(r, 0, 9000), Put<int32_t>(r, 4, 1), Put<int32_t>(r, 8, 63);
    } else if (g_keyHook == 2 && at < a.num) {
        --a.num, memmove(a.data + at * kKRow, a.data + (at + 1) * kKRow, (a.num - at) * kKRow);
    }
    Put(table, kTableRows, a);
}
static void KeyPopulate(uint8_t* p, uint8_t* table)
{
    ++g_keyFills;
    if (g_keyHook) KeyHook(table);
    Event(p, g_fkClear, nullptr);
    Put(p, kKTable, table);
    for (int i = 0; i < Get<TArr>(table, kTableRows).num; ++i) {
        const uint8_t* const row = Get<TArr>(table, kTableRows).data + i * kKRow;
        const bool key = Get<int32_t>(row, 4) != 0;
        if (Get<int32_t>(row, 8) == g_keyBreak) continue;
        uint8_t* const w = Obj(0x700, key ? g_keyRowCls : g_keyLabelCls);
        memcpy(w + kKRowData, row, kKRow);
        Put<int32_t>(w, 0x600, Get<int32_t>(row, 0));
        Push(p, kKWidgets, w), AddChild(p, w);
        if (key) ++g_keyRegistered, g_mapped[Get<int32_t>(row, 8)] = g_saved[Get<int32_t>(row, 8)];
        p[kKPop] = 1, g_clock += g_keyCost;
    }
}
static void Event(void* obj, void* fn, void* parms)
{
    uint8_t *const o = static_cast<uint8_t*>(obj), *const a = static_cast<uint8_t*>(parms);
    if (fn == g_fkClear) {
        const uint8_t* const code = Get<uint8_t*>(g_fkClear, 0x60);
        ++g_keyClears;
        if (code[0] == 0x04 && code[1] == 0x0B) return;
        if (g_closing) opf::SettingsPagesTestClearChildren(o);
        Put(Get<uint8_t*>(o, 0x4D0), kSlots, TArr{}), Put(o, kKWidgets, TArr{}), Put<int32_t>(o, 0x4D8, 0), o[kKPop] = 0;
    } else if (fn == g_fkPopulate) {
        KeyPopulate(o, Get<uint8_t*>(a, 0));
    } else if (fn == g_fkActivated) {
        if (!o[kKPop]) KeyPopulate(o, Get<uint8_t*>(o, kKTable));
    } else if (fn == g_fGetIndex) {
        Put<int32_t>(a, 0, Get<int32_t>(o, kKIndex));
    } else if (fn == g_fSetIndex) {
        Put<int32_t>(o, kKIndex, Get<int32_t>(a, 0));
    } else if (fn == g_fGetSwitcher) {
        Put(a, 0, g_switcher);
    } else if (fn == g_fHover || fn == g_fFocus || fn == g_fInside) {
        *a = Get<int32_t>(o, 0x60C) == (fn == g_fHover ? 1 : fn == g_fFocus ? 2 : 3);
    } else if (fn == g_fClear) {
        uint8_t* const s = Get<uint8_t*>(o, 0x4D0);
        if (g_closing) opf::SettingsPagesTestClearChildren(o);
        Put(s, kSlots, TArr{}), Put(o, kWidgets, TArr{}), Put<int32_t>(o, 0x4D8, 0);
        o[kPop] &= ~1;
    } else if (fn == g_fHave) {
        const TArr r = Get<TArr>(Get<uint8_t*>(a, kCatTable), kTableRows);
        a[kCat] = 0;
        for (int i = 0; i < r.num; ++i)
            if (Get<int32_t>(r.data + i * kRow, 0x12C) & 1) a[kCat] = 1;
    } else if (fn == g_fLabel) {
        uint8_t* const w = Obj(0x700, g_labelCls);
        Put<int32_t>(w, 0x600, Get<int32_t>(a, 0));
        AddChild(o, w), g_clock += 500;
    } else if (fn == g_fRow) {
        if (a[0x130] || !(Get<int32_t>(a, 0x12C) & 1)) return;
        uint8_t* const w = Obj(0x700, g_rowCls);
        Put<int32_t>(w, 0x600, Get<int32_t>(a, 0));
        Push(o, kWidgets, w);
        const int cv = Get<int32_t>(a, 8);
        if (cv >= 0) {
            wchar_t name[4] = {L'c', L'v', static_cast<wchar_t>(L'0' + cv), 0};
            const wchar_t* const v = Get<const wchar_t*>(a, 0x10);
            const Cmd c{{name, 4, 4}, {const_cast<wchar_t*>(v), static_cast<int32_t>(wcslen(v)) + 1, 0}};
            opf::SettingsPagesTestSetter(&c, false);  // as the entry detour gets it
            Put<float>(w, 0x604, static_cast<float>(_wtof(v)));
        }
        AddChild(o, w), g_clock += Get<int32_t>(a, 4);
    } else if (fn == g_fActivated) {
        if (!(o[kPop] & 1)) GamePopulate(o);
        if (g_modRow) AddModRow(o);
    } else if (fn == g_fSetBar) {
        o[kBar] = *a;
    }
}
static void Activated(void* self)
{
    uint8_t* const o = static_cast<uint8_t*>(self);
    const uint8_t* const cls = Get<uint8_t*>(o, 0x10);
    if (!o[0x348]) return;
    if (cls == g_panelCls) Event(self, g_fActivated, nullptr);
    else if (cls == g_keyCls) Event(self, g_fkActivated, nullptr);
    else if (cls == g_menuCls && g_landing) g_landing[0x348] = 1, opf::SettingsPagesTestActivate(g_landing);  // the menu shows its first page
}
static uint64_t Listen(void*, void* row, void*)  // VRebindGlobalSubsystem::RegisterListeningWidget
{
    g_listenSaw = g_listenPage ? Get<TArr>(Get<uint8_t*>(g_listenPage, 0x4D0), kSlots).num : -1;
    (void)row;
    return 0;
}
static uint64_t Revert(void* row, bool)  // the row's action gets its default key (900 + action), saved only later
{
    const int action = Get<int32_t>(static_cast<uint8_t*>(row), kKRowData + 8);
    g_mapped[action] = 900 + action;
    return 0;
}
static bool Search(uint8_t* p, int32_t* out, int dir)  // the game's: skips labels, wraps round
{
    const TArr s = Get<TArr>(Get<uint8_t*>(p, 0x4D0), kSlots);
    const int cur = Get<int32_t>(p, 0x4D8);
    for (int k = 1; k < s.num; ++k) {
        const int i = ((cur + dir * k) % s.num + s.num) % s.num;
        uint8_t* const w = Get<uint8_t*>(reinterpret_cast<uint8_t**>(s.data)[i], kContent);
        if ((Get<uint8_t*>(w, 0x10) != g_rowCls && Get<uint8_t*>(w, 0x10) != g_keyRowCls) || Get<int32_t>(w, 0x608)) continue;  // +608h: a row that cannot be chosen
        *out = i;
        return true;
    }
    *out = cur;
    return false;
}
static bool Next(void* p, int32_t* out) { return Search(static_cast<uint8_t*>(p), out, 1); }
static bool Prev(void* p, int32_t* out) { return Search(static_cast<uint8_t*>(p), out, -1); }
static FStr* GetCommand(FStr* out, const Cmd* c)
{
    const std::wstring& v = g_live[c->name.data[0] == L'c' && c->name.data[1] == L'v' ? c->name.data[2] - L'0' : 7];
    out->num = out->max = static_cast<int32_t>(v.size()) + 1;
    out->data = static_cast<wchar_t*>(malloc((v.size() + 1) * 2));
    wcscpy_s(out->data, v.size() + 1, v.c_str());
    ++g_allocs;
    return out;
}
static void Free(void* p) { free(p), --g_allocs; }
static float Value(void* w) { return Get<float>(static_cast<uint8_t*>(w), 0x604); }
static uint8_t* Instance() { return g_settings; }
static int Children(uint8_t* p) { return Get<TArr>(Get<uint8_t*>(p, 0x4D0), kSlots).num; }
static void Apply(void* w, float v, bool, bool) { Put<float>(static_cast<uint8_t*>(w), 0x604, v), g_applySaw = g_applyPage ? Children(g_applyPage) : -1; }
static bool Live(void* o) { for (void* d : g_dead) if (d == o) return false; return true; }

static void Setup(int mode, int rowScript = 974, int keyScript = 1518, uint8_t clearFirst = 0x4C, bool keyHooks = true)
{
    MakeClasses(rowScript, keyScript, clearFirst);
    g_reborn.clear(), g_keyHook = 0, g_keyClears = 0;
    g_landing = nullptr, g_keyBreak = -1, g_keyFills = 0, g_keyCost = 1300, g_listenSaw = -1, g_listenPage = nullptr, g_keyRegistered = 0;
    for (int i = 0; i < 64; ++i) g_saved[i] = 100 + i, g_mapped[i] = 0;
    NewMenu();
    g_dead.clear(), g_ran.clear(), g_modRow = false, g_applySaw = -1, g_applyPage = nullptr, g_runs = g_gameBuilds = 0, g_work = 5000, g_period = 16667, g_clock += 10000000;
    for (auto& v : g_live) v.clear();
    opf::SettingsPagesTest t{};
    t.activated = reinterpret_cast<void*>(&Activated), t.next = reinterpret_cast<void*>(&Next), t.prev = reinterpret_cast<void*>(&Prev);
    t.setter = reinterpret_cast<void*>(&RunCommand), t.getCommand = reinterpret_cast<void*>(&GetCommand), t.free = reinterpret_cast<void*>(&Free);
    t.value = reinterpret_cast<void*>(&Value), t.instance = reinterpret_cast<void*>(&Instance), t.fname = reinterpret_cast<void*>(&FakeFname);
    t.processEvent = reinterpret_cast<void*>(&Event), t.focus = g_focusCode, t.apply = reinterpret_cast<void*>(&Apply);
    if (keyHooks) t.listen = reinterpret_cast<void*>(&Listen), t.revert = reinterpret_cast<void*>(&Revert);
    t.serial = [](void* o) { return static_cast<int32_t>(std::count(g_reborn.begin(), g_reborn.end(), o)); };
    t.live = &Live, t.now = [] { return ++g_clock; }, t.work = [] { return g_work; }, t.period = [] { return g_period; };
    g_gone.clear(), g_ctrlFreed = 0, g_goneCost = 700, g_clears = 0, g_mouse = g_loading = g_goneSends = false;
    if (g_closing) t.clearChildren = reinterpret_cast<void*>(&GameClear), t.gcOff = kGc;
    t.loading = [] { return g_loading; }, t.mouse = [] { return g_mouse; };
    opf::SettingsPagesTestSetup(&t);
    opf::SetSettingsPages(mode);
}
static std::vector<int> Ids(uint8_t* p)
{
    std::vector<int> v;
    const TArr s = Get<TArr>(Get<uint8_t*>(p, 0x4D0), kSlots);
    for (int i = 0; i < s.num; ++i) v.push_back(Get<int32_t>(Get<uint8_t*>(reinterpret_cast<uint8_t**>(s.data)[i], kContent), 0x600));
    return v;
}
static void Show(uint8_t* p) { p[0x348] = 1; opf::SettingsPagesTestActivate(p); }
// n frame ends of 16.7 ms; the longest of them
static uint64_t Frames(int n)
{
    uint64_t most = 0;
    for (int i = 0; i < n; ++i) {
        g_clock += 5000;
        const uint64_t us = opf::SettingsPagesFrameEdge();
        most = (std::max)(most, us);
        g_clock += 11667;
    }
    return most;
}
static opf::SettingsPagesCounts Counts()
{
    opf::SettingsPagesCounts c{};
    opf::SettingsPagesTestCounts(&c);
    return c;
}
static std::vector<RowSpec> Rows(int n, int cost = 1500) { RowSpec r; r.cost = cost; return std::vector<RowSpec>(n, r); }
static std::vector<std::vector<RowSpec>> Mixed()  // hidden rows, rows of another platform, a category without rows for the PC
{
    std::vector<RowSpec> a = Rows(18), b = Rows(4), c = Rows(14);
    a[1].hidden = true, a[5].platform = 2, a[17].hidden = true, c[0].platform = 4, c[13].platform = 2;
    for (auto& r : b) r.platform = 2;
    return {a, b, c, {}};
}
// the page the fake game makes of the same tables in one call
static std::vector<int> GameIds(uint8_t* p)
{
    uint8_t* const q = Obj(0x800, g_panelCls);
    uint8_t* const scroll = Obj(0x200, g_scrollCls);
    scroll[kBar] = 1;
    Put(q, 0x4D0, scroll), Put(q, kData, Get<TArr>(p, kData));
    const int builds = g_gameBuilds;
    GamePopulate(q);
    g_gameBuilds = builds;
    return Ids(q);
}
static bool Whole(uint8_t* p) { return Ids(p) == GameIds(p) && p[kPop] == 1 && Get<uint8_t*>(p, 0x4D0)[kBar] == 2; }

// a key list as the game makes it: every row of its table in order, its own list the same, table and Clear's script as they were
static bool KeysAsKnown(uint8_t* p, int n)
{
    const TArr t = Get<TArr>(Get<uint8_t*>(p, kKTable), kTableRows);
    const uint8_t* const code = Get<uint8_t*>(g_fkClear, 0x60);
    (void)p;
    return t.num == n && t.max == n && Get<int32_t>(t.data, 0) >= 7000 && Get<int32_t>(t.data, 4) == 0 && code[0] == 0x4C && code[1] == 0x25;
}
static bool KeysWhole(uint8_t* p, int n)
{
    const TArr t = Get<TArr>(Get<uint8_t*>(p, kKTable), kTableRows), w = Get<TArr>(p, kKWidgets), c = Get<TArr>(Get<uint8_t*>(p, 0x4D0), kSlots);
    bool ok = KeysAsKnown(p, n) && c.num == n && w.num == n && p[kKPop] == 1;
    for (int i = 0; ok && i < n; ++i) {
        uint8_t* const child = Get<uint8_t*>(reinterpret_cast<uint8_t**>(c.data)[i], kContent);
        ok = child == reinterpret_cast<uint8_t**>(w.data)[i] && memcmp(child + kKRowData, t.data + i * kKRow, kKRow) == 0;
    }
    return ok;
}
static uint8_t* KeyRow(uint8_t* p, int i) { return reinterpret_cast<uint8_t**>(Get<TArr>(p, kKWidgets).data)[i]; }
static void OpenMenu(uint8_t* landing) { g_landing = landing, g_menu[0x348] = 1, opf::SettingsPagesTestActivate(g_menu); }

static void RunKeys()
{
    using namespace opf;
    // --- the click, the rest, the end state
    Setup(1);
    uint8_t* k = KeyPage(42);
    Show(k);
    Check(Children(k) == 14 && g_keyFills == 1 && KeysAsKnown(k, 42), "setpages: key list: 14 rows in the click's frame, the table and Clear's script as before");
    Frames(1);
    Check(Children(k) == 14, "setpages: key list: nothing more at the end of the click's own frame");
    bool between = true;
    uint64_t most = 0;
    int frames = 0;
    for (; frames < 20 && Children(k) < 42; ++frames) most = (std::max)(most, Frames(1)), between = between && KeysAsKnown(k, 42);
    Check(KeysWhole(k, 42) && between && frames >= 4 && frames <= 7 && most <= 10500 && Counts().gameWays == 0,
          "setpages: key list: whole after 4 to 7 frames of at most 10 ms, every row once and in order, the page's own row list the same");
    const int fills = g_keyFills;
    Show(k), Frames(5);
    Check(KeysWhole(k, 42) && g_keyFills == fills && Counts().click == 14 && Counts().after == 28, "setpages: key list: shown again: nothing is made again");
    Setup(1);
    k = KeyPage(9);
    Show(k), Frames(3);
    Check(KeysWhole(k, 9) && g_keyFills == 1, "setpages: key list: a short one comes whole with the click");
    Setup(1);
    k = KeyPage(42);
    Show(k), g_work = 22000;
    const uint64_t busy = Frames(4);
    Check(busy <= 4200 && Children(k) > 14 && Children(k) < 30, "setpages: key list: a frame of 22 ms: two rows, not more than 26 ms in all");
    // --- the chosen column (left / right) goes to the rows made later
    Setup(1);
    k = KeyPage(42);
    Show(k);
    for (int i = 0; i < 14; ++i) if (i % 10) Put<int32_t>(KeyRow(k, i), kKIndex, 1);
    Frames(12);
    bool col = KeysWhole(k, 42);
    for (int i = 0; col && i < 42; ++i) col = Get<int32_t>(KeyRow(k, i), kKIndex) == (i % 10 ? 1 : 0);
    Check(col, "setpages: key list: rows made after a step to the right have the same column chosen");

    // --- never before the visit, but the other tabs from there
    Setup(1);
    uint8_t *a = Panel({Rows(20)}), *b = Panel({Rows(20)});
    k = KeyPage(42);
    uint8_t* c = KeyPage(23, 42 - 23);
    Show(a), Frames(60);
    Check(Whole(a) && Whole(b) && Children(k) == 0 && Children(c) == 0 && g_keyRegistered == 0 && g_keyFills == 0,
          "setpages: key lists are not made before their tab is opened (no row registered, no key mapped)");
    Setup(1);
    a = Panel({Rows(20)}), k = KeyPage(42), b = Panel({Rows(20)});
    Show(k), Frames(60);
    Check(KeysWhole(k, 42) && Whole(a) && Whole(b), "setpages: the menu opens on a key list: the settings pages are filled ahead from there");
    int click = Counts().click;
    Show(b);
    Check(Counts().click == click && g_gameBuilds == 0, "setpages: ... no row at their click");
    // the menu's own activation: Save & Load, a page of a third class, is shown
    Setup(1);
    uint8_t* save = Placed(g_saveCls);
    a = Panel({Rows(20)}), b = Panel({Rows(20)}), k = KeyPage(42);
    OpenMenu(save);
    Check(Children(a) == 0 && Counts().tracked == 2, "setpages: the menu opens on Save & Load: the settings pages are noted, nothing made in that frame");
    Frames(1);
    Check(Children(a) == 0, "setpages: ... nor at its end");
    Frames(40);
    Check(Children(a) == 11 && Children(b) == 11 && Children(k) == 0, "setpages: ... and a screenful of each in the frames after it, no more while no tab was opened");
    click = Counts().click;
    Show(b);
    Check(Counts().click == click && Children(b) == 11, "setpages: ... the first tab clicked: no row in the click's frame");
    Frames(40);
    Check(Whole(a) && Whole(b) && Children(k) == 0, "setpages: ... then that page's rest and the other pages whole, as from any settings page");
    g_menu[0x348] = 0, Frames(5);
    {
        uint8_t* const old = a;
        NewMenu();
        save = Placed(g_saveCls), a = Panel({Rows(20)}), b = Panel({Rows(20)});
        OpenMenu(save), Frames(40);
        Check(Children(old) == 0 && Children(a) == 11 && Children(b) == 11 && Counts().tracked == 2, "setpages: ... the same at the next opening, the closed menu's pages given back");
    }
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    OpenMenu(a);
    Check(Children(a) == 11, "setpages: the menu opens on a settings page: its first rows inside the menu's own activation");
    Frames(40);
    Check(Whole(a) && Whole(b), "setpages: ... then as always");
    NewMenu();
    save = Placed(g_saveCls), k = Panel({Rows(20)});
    OpenMenu(save), Frames(40);
    Check(Children(k) == 11, "setpages: a new menu on Save & Load after one that was left on a settings page: a screenful again");

    // --- the menu's classes unloaded and loaded again: the settings pages' class where the key lists' class was
    Setup(1);
    k = KeyPage(42);
    Show(k), Frames(12);
    {
        const bool known = KeysWhole(k, 42);
        g_dead.push_back(k), Frames(1);
        memcpy(g_keyCls, g_panelCls, 0x200), g_panelCls = g_keyCls, g_reborn.push_back(g_keyCls), g_keyClears = 0;
        g_keyCls = nullptr;
        NewMenu();
        a = Panel({Rows(20)}), b = Panel({Rows(20)});
        Show(a), Frames(40);
        Check(known && Whole(a) && Whole(b) && Counts().gameWays == 0 && Counts().tracked == 2 && g_gameBuilds == 0,
              "setpages: the settings pages' class loaded at the key lists' old address: filled as settings pages");
        Check(g_keyClears == 0, "setpages: ... and no function of the unloaded class is called");
    }

    // --- a key is bound, reset: every opened page is whole first
    Setup(1);
    k = KeyPage(42), c = KeyPage(23, 30);  // both lists have the actions 30 to 41
    Show(k), Frames(2), Show(c);
    const int part = Children(k);
    g_listenPage = c, g_keyCost = 100;
    SettingsPagesTestListen(nullptr, KeyRow(c, 1));
    Check(part < 42 && g_listenSaw == 23 && KeysWhole(k, 42) && KeysWhole(c, 23), "setpages: a row waits for a key: both opened key lists are whole before the game notes it");
    Setup(1);
    k = KeyPage(42), c = KeyPage(23, 30);
    Show(k), Show(c);
    SettingsPagesTestRevert(KeyRow(c, 1));
    const bool set = g_mapped[31] == 931;
    Frames(20);
    Check(set && g_mapped[31] == 931 && g_mapped[35] == 135 && KeysWhole(k, 42), "setpages: a key changed on one list is not put back by a late row of the other");
    Setup(1);
    k = KeyPage(42);
    Show(k);
    int reset = 0;
    for (int i = 0; i < Get<TArr>(k, kKWidgets).num; ++i)  // the page's ResetBindingsToDefault: the length read again at every row
        if (Get<uint8_t*>(KeyRow(k, i), 0x10) == g_keyRowCls) SettingsPagesTestRevert(KeyRow(k, i)), ++reset;
    Frames(5);
    Check(reset == 37 && KeysWhole(k, 42) && g_mapped[41] == 941 && g_mapped[1] == 901, "setpages: Reset All right after the click reaches every key row");
    Setup(1);
    k = KeyPage(42);
    Show(k), Put<int32_t>(k, 0x4D8, 1);
    int32_t out = 0;
    Check(SettingsPagesTestNav(true, k, &out, true) && out == 2 && Children(k) == 14, "setpages: key list: one row down: no more rows made");
    Check(SettingsPagesTestNav(false, k, &out, false) && out == 41 && KeysWhole(k, 42), "setpages: key list: up from the first row: finished, the last row chosen");

    // --- a check that fails while the game works with one of the rows
    Setup(1);
    k = KeyPage(42);
    Show(k);
    {
        AddModRow(k);
        uint8_t* const row = KeyRow(k, 1);
        k[kKListen] = 1;
        SettingsPagesTestListen(nullptr, row);
        Frames(5);
        const TArr s = Get<TArr>(Get<uint8_t*>(k, 0x4D0), kSlots);
        const bool stays = s.num == 15 && Get<uint8_t*>(reinterpret_cast<uint8_t**>(s.data)[1], kContent) == row && Counts().gameWays == 0;
        k[kKListen] = 0;
        Frames(1);
        Check(stays, "setpages: key list: something else added a row: the row that waits for a key stays where it is");
        Check(KeysWhole(k, 42) && Counts().gameWays == 1 && KeysAsKnown(k, 42), "setpages: ... and once no key is awaited the game makes the page anew");
    }
    Setup(1);
    k = KeyPage(42);
    Show(k), AddModRow(k);
    uint8_t* const held = KeyRow(k, 1);
    SettingsPagesTestRevert(held);
    Check(Children(k) == 15 && KeyRow(k, 1) == held, "setpages: ... the same for a row that goes back to its default");
    Setup(1);
    a = Panel({Rows(30)});
    Show(a), AddModRow(a);
    SettingsPagesTestApply(Get<uint8_t*>(Get<TArr>(a, kWidgets).data, 0), 3.f, false);
    const bool kept = Children(a) == 12;
    Frames(2);
    Check(kept && Whole(a) && Counts().gameWays == 1, "setpages: ... and for a settings page: emptied at the frame's end, not under the changed row");

    // --- lists that cannot be made in parts
    Setup(1);
    k = KeyPage(42), c = KeyPage(23);
    g_keyBreak = 20;  // a later window comes one row short
    Show(k), Frames(3);
    Check(Counts().gameWays == 1 && Children(k) == 41 && KeysAsKnown(k, 42) && k[kKPop] == 1, "setpages: key list: a window that comes short: the game makes the page, table and script restored");
    const int before = g_keyFills;
    Show(c), Frames(5);
    Check(g_keyFills == before + 1 && Children(c) == 22, "setpages: ... and every later key list, in one call");
    Setup(1);
    k = KeyPage(42);
    g_keyBreak = 5;  // already the first window
    Show(k);
    Check(Counts().gameWays == 1 && Children(k) == 41 && KeysAsKnown(k, 42), "setpages: key list: ... the same for the first window, still in the click");
    Setup(1);
    k = KeyPage(42);
    Show(k);
    Put(Get<uint8_t*>(k, kKTable), kTableRows, Get<TArr>(Get<uint8_t*>(KeyPage(30), kKTable), kTableRows));
    Frames(2);
    Check(KeysWhole(k, 30) && Counts().gameWays == 1, "setpages: key list: the table changed half way: the game makes the page anew");
    Setup(1);
    k = KeyPage(1);
    Put(Get<uint8_t*>(k, kKTable), kTableRows, TArr{});
    Show(k), Frames(3);
    Check(Children(k) == 0 && k[kKPop] == 0 && Counts().gameWays == 0 && g_keyFills == 1, "setpages: key list: an empty table is left to the game");
    // --- a script mod changes the table when it sees Populate called
    for (int late = 0; late < 2; ++late) {
        Setup(1);
        k = KeyPage(42);
        if (!late) g_keyHook = 1;
        Show(k);
        if (late) g_keyHook = 1, Frames(3);
        const TArr t = Get<TArr>(Get<uint8_t*>(k, kKTable), kTableRows);
        bool rows = t.num == 43 && Get<int32_t>(t.data + 42 * kKRow, 0) == 9000;
        for (int i = 0; rows && i < 42; ++i) rows = Get<int32_t>(t.data + i * kKRow, 0) == 7000 + i;
        const std::vector<int> ids = Ids(k);
        Check(rows && ids.size() == 43 && ids[14] == 7014 && ids[42] == 9000 && Counts().gameWays == 1,
              late ? "setpages: key list: ... the same when it happens in a later part" : "setpages: key list: a mod adds its row to the table during the first part: no row of the game's is lost, the mod's comes last");
    }
    Setup(1);
    k = KeyPage(42);
    g_keyHook = 2;
    Show(k);
    {
        const std::vector<int> ids = Ids(k);
        Check(Get<TArr>(Get<uint8_t*>(k, kKTable), kTableRows).num == 41 && ids.size() == 41 && ids[2] == 7002 && ids[3] == 7004 && ids[14] == 7015 && ids[40] == 7041 &&
                  LogContains("[setpages] something else changes the key lists' table while a list is made (14 rows, now 13)"),
              "setpages: key list: ... or takes one out: the others stay, in order");
    }
    // --- closed, gone, switched off
    Setup(1);
    k = KeyPage(42);
    Show(k), Event(k, g_fkClear, nullptr), Frames(5);
    Check(Children(k) == 0 && Counts().gameWays == 0 && Counts().tracked == 0, "setpages: key list: closed half way: left alone and forgotten");
    Setup(1);
    k = KeyPage(42);
    Show(k), g_dead.push_back(k), Frames(3);
    Check(Counts().tracked == 0 && Children(k) == 14, "setpages: key list: a page that is gone is not touched");
    Setup(1);
    k = KeyPage(42), c = KeyPage(23);
    Show(k), Frames(1), SetSettingsPages(0), Frames(1);
    const bool off = KeysWhole(k, 42) && Counts().tracked == 0;
    const int was = g_keyFills;
    Show(c);
    Check(off && KeysWhole(c, 23) && g_keyFills == was + 1, "setpages: key list: switched off live: the opened one is finished, the next is the game's");
    // --- not the game's
    Setup(1, 974, 1520);
    k = KeyPage(42), a = Panel({Rows(30)}), b = Panel({Rows(20)});
    Show(k);
    Check(KeysWhole(k, 42) && g_keyFills == 1 && LogContains("[setpages] the key lists' page is not the game's own (Populate: script of 1520 bytes, the game's has 1518)"),
          "setpages: a key list's page a mod has changed: the game's own way, one log line");
    Show(a), Frames(30);
    Check(Whole(a) && Whole(b) && g_gameBuilds == 0, "setpages: ... the settings pages as always");
    Setup(1, 974, 1518, 0x5E);
    k = KeyPage(42);
    Show(k);
    Check(KeysWhole(k, 42) == false && Children(k) == 42 && g_keyFills == 1 && LogContains("[setpages] the key lists' page is not as known (Clear's first step)"),
          "setpages: ... and when Clear's script begins otherwise: its bytes are never touched");
    Setup(1, 974, 1518, 0x4C, false);
    k = KeyPage(42);
    Show(k);
    Check(KeysWhole(k, 42) && g_keyFills == 1 && Counts().tracked == 0, "setpages: without the two key hooks the key lists are the game's");
}

static void Close(uint8_t* p)  // the page's own Slate wrapper dies: its Destruct runs its Clear
{
    if (!CtrlOf(p)) Wrap(p);
    CtrlOf(p)->shared = 0;
    p[0x348] = 0;
    Event(p, Get<uint8_t*>(p, 0x10) == g_keyCls ? g_fkClear : g_fClear, nullptr);
}
static uint8_t* RowAt(uint8_t* p, int i) { return Get<uint8_t*>(reinterpret_cast<uint8_t**>(Get<TArr>(Get<uint8_t*>(p, 0x4D0), kSlots).data)[i], kContent); }
static int Gone() { return static_cast<int>(g_gone.size()); }
// a closed page's rows let go over the frames after it (setclose)
static void RunClose()
{
    using namespace opf;
    g_closing = true;
    Setup(1);
    uint8_t *a = Panel({Rows(30)}), *b, *c;
    Show(a), Frames(14);
    std::vector<int> ids = Ids(a);
    std::reverse(ids.begin(), ids.end());
    g_menu[0x348] = 0, Close(a);
    Check(Children(a) == 0 && Gone() == 0 && SettingsPagesHeld() == 31, "setpages close: the page is empty at once, its 31 rows are held");
    Frames(1);
    const bool none = Gone() == 0 && Counts().tracked == 0;
    int frames = 0, least = 99, most = 0;
    while (SettingsPagesHeld() && frames < 99) {
        const int had = Gone();
        Frames(1), ++frames;
        if (SettingsPagesHeld()) least = (std::min)(least, Gone() - had);
        most = (std::max)(most, Gone() - had);
    }
    Check(none, "setpages close: none goes in the closing frame itself, no page is tracked any more");
    Check(SettingsPagesHeld() == 0 && g_gone == ids && least >= 2 && most <= 4 && frames >= 8 && frames <= 16, "setpages close: ... then 2 to 4 a frame (3 ms), from the page's last row to its first, until none is left");
    bool freed = true;
    for (int i = 0; i < 40; ++i) freed = freed && SettingsPagesFrameEdge() == 0;
    Check(freed && Gone() == 31 && g_ctrlFreed == 0, "setpages close: ... each once; the widgets' own weak references are untouched");

    // long frames: the smallest number a frame, so there is an end
    Setup(1);
    std::vector<uint8_t*> pages;
    for (int i = 0; i < 3; ++i) pages.push_back(Panel({Rows(149)}));
    for (uint8_t* p : pages) Show(p), Frames(80);
    g_menu[0x348] = 0, g_work = 40000;
    for (uint8_t* p : pages) Close(p);
    Check(SettingsPagesHeld() == 400 && Gone() == 50, "setpages close: 450 rows: 400 held, the others go with the close");
    Frames(1);
    for (frames = 0; SettingsPagesHeld() && frames < 99; ++frames) Frames(1);
    Check(Gone() == 450 && frames == 29, "setpages close: frames of 40 ms: 14 a frame at least, all gone after 29");

    // shown rows before those the player never saw
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    Show(a), Frames(20);
    const bool ahead = Children(b) > 0;
    const int unseen = Children(b);
    std::vector<int> seen = Ids(a);
    std::reverse(seen.begin(), seen.end());
    g_menu[0x348] = 0, Close(b), Close(a), Frames(40);
    Check(ahead && Gone() == unseen + 21 && std::equal(seen.begin(), seen.end(), g_gone.begin()), "setpages close: rows of the opened page first, those made ahead after them");

    // two opened pages: the same order as the game's own closing
    std::vector<int> order[2];
    for (int k = 0; k < 2; ++k) {
        Setup(k);
        a = Panel({Rows(8)}), b = Panel({Rows(5)});
        for (uint8_t* p : {a, b}) Show(p), Frames(40);
        g_menu[0x348] = 0, Close(a), Close(b);
        if (k) Frames(40);
        order[k] = g_gone;
    }
    Check(order[0].size() == 15 && order[0] == order[1], "setpages close: two opened pages: page by page and row by row in the order of the game's own closing");

    // not held
    Setup(1);
    a = Panel({Rows(20)});
    Show(a), Frames(10);
    for (int i = 1; i <= 3; ++i) Put<int32_t>(RowAt(a, i * 4), 0x60C, i);
    const std::vector<int> used = {Get<int32_t>(RowAt(a, 12), 0x600), Get<int32_t>(RowAt(a, 8), 0x600), Get<int32_t>(RowAt(a, 4), 0x600)};
    Close(a);
    Check(g_gone == used && SettingsPagesHeld() == 18, "setpages close: the rows under the mouse, with the focus or with it inside go with the close");
    for (int k = 0; k < 2; ++k) {
        Setup(1);
        a = Panel({Rows(20)});
        Show(a), Frames(10);
        (k ? g_loading : g_mouse) = true;
        Close(a);
        Check(Gone() == 21 && SettingsPagesHeld() == 0, k ? "setpages close: behind a loading screen: all go with the close" : "setpages close: a mouse button is down: all go with the close");
    }
    Setup(1);
    a = Panel({Rows(20)});
    Show(a), Frames(10), Wrap(a);
    Event(a, g_fClear, nullptr);
    Check(Gone() == 21 && SettingsPagesHeld() == 0, "setpages close: a page that is emptied while it is shown (not closed): nothing is held");

    // all at once, before something else happens
    for (int k = 0; k < 6; ++k) {
        Setup(1);
        a = Panel({Rows(20)}), b = c = nullptr;
        if (k != 5) b = Panel({Rows(4)}), c = KeyPage(12);
        Show(a), Frames(20);
        if (k == 3 || k == 4) Show(c), Frames(10);
        g_menu[0x348] = 0, Close(a), Frames(1);
        const int had = SettingsPagesHeld(), tracked = Counts().tracked;
        if (k == 0) Show(b);
        if (k == 1) {
            wchar_t name[] = L"cv7", v[] = L"1";
            const Cmd set{{name, 4, 4}, {v, 2, 2}};
            SettingsPagesTestSetter(&set, false);
        }
        if (k == 2) g_loading = true, Frames(1);
        if (k == 3) SettingsPagesTestListen(nullptr, RowAt(c, 1));
        if (k == 4) SettingsPagesTestRevert(RowAt(c, 1));
        if (k == 5) SetSettingsPages(0), Frames(1);
        const char* const text[] = {"setpages close: a settings page opens: the old rows go first", "setpages close: a setting is sent: they go first",
                                    "setpages close: a loading screen: all go at the frame's end", "setpages close: a row waits for a key: they go first",
                                    "setpages close: a key goes back to its default: they go first", "setpages close: switched off with no page tracked: all go at the frame's end"};
        Check(had == 21 && SettingsPagesHeld() == 0 && Gone() >= 21 && (k != 5 || !tracked), text[k]);
    }

    // a row's Destruct sends a setting: no second round inside the first
    Setup(1);
    a = Panel({Rows(20)});
    Show(a), Frames(10), g_goneSends = true, Close(a), Frames(30);
    Check(Gone() == 21 && SettingsPagesHeld() == 0, "setpages close: a row's Destruct that sends a setting: each row still goes once");

    // pages made ahead whose menu is hidden but alive: given back in a frame with room, held the same way
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)}), c = Panel({Rows(20)});
    Show(a), Frames(30);
    const int nb = Children(b), nc = Children(c);
    g_menu[0x348] = 0, Close(a), Frames(2);
    const bool waits = nb > 0 && nc > 0 && Children(b) == nb && Children(c) == nc;
    g_work = 15000;
    for (int k = 0; k < 40 && SettingsPagesHeld(); ++k) Frames(1);
    const int first = Gone();
    Frames(20);
    const bool room = Children(b) == nb && Children(c) == nc && !SettingsPagesHeld();
    g_work = 5000;
    Frames(1);
    const int held = SettingsPagesHeld();
    Check(waits && first == 21 && room, "setpages close: pages made ahead wait for the closed page's rows and for a frame with room");
    Check(Children(b) + Children(c) < nb + nc && held > 0 && Gone() == first, "setpages close: ... then one is emptied, its rows held");
    Frames(60);
    Check(Children(b) + Children(c) == 0 && Gone() == 21 + nb + nc && !SettingsPagesHeld() && Counts().tracked == 0, "setpages close: ... until every page is given back");
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    Show(a), Frames(30);
    g_menu[0x348] = 0, g_work = 30000, Frames(80);
    Check(Children(b) == 0, "setpages close: ... with no room for 60 frames: given back all the same");
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    Show(a), Frames(30);
    const int kept = Children(b);
    g_menu[0x348] = 0, g_mouse = true, Frames(50);
    const bool still = kept > 0 && Children(b) == kept;
    Frames(30);
    Check(still && Children(b) == 0 && Gone() == kept && !SettingsPagesHeld(), "setpages close: ... with a mouse button down for 60 frames too, all its rows at once then");
    Setup(0);
    a = Panel({Rows(20)});
    Show(a), Close(a);
    Check(Gone() == 21 && SettingsPagesHeld() == 0 && g_clears == 2, "setpages close: key 0: the game's way");
    g_closing = false;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    // --- discovery and install
    SettingsPagesInfo i{};
    const char* const why = SettingsPagesDiscover(game, &i);
    if (why) Log("[setpages] self-test: %s not found", why);
    if (!Installed(!why, "SettingsPagesSpread (settings pages' rows over several frames)")) return;
    Check(i.activated == game.base + 0x398ACE0 && i.focus == game.base + 0x45ADC70 && i.next == game.base + 0x45B7020 && i.prev == game.base + 0x45B7310,
          "setpages: activation exe+0x398ACE0, focus step +0x45ADC70, next / previous row +0x45B7020 / +0x45B7310");
    Check(i.setRow == game.base + 0x48F5220 && i.instance == game.base + 0x4764B30 && i.savedOff == 0x1C8 && i.value == game.base + 0x48E2C90,
          "setpages: SetSettingRow exe+0x48F5220, the settings object's getter +0x4764B30 (saved options +0x1C8), a row's value +0x48E2C90");
    Check(i.setter == game.base + 0x48F7F10 && i.getCommand == game.base + 0x48E2800 && i.free == game.base + 0xE26500,
          "setpages: command setter exe+0x48F7F10, GetCommandValue +0x48E2800, FMemory::Free +0xE26500");
    Check(i.apply == game.base + 0x48DB1F0, "setpages: ApplyNewValue exe+0x48DB1F0");
    Check(i.listen == game.base + 0x4926450 && i.revert == game.base + 0x48F1EB0, "setpages: RegisterListeningWidget exe+0x4926450, a key row's RevertBindingToDefault +0x48F1EB0");
    if (!i.listen || !i.revert) return;
    {
        constexpr int kN = 7;
        uint8_t* const at[kN] = {i.activated, i.next, i.prev, i.setter, i.apply, i.listen, i.revert};
        const size_t n[kN] = {6, 5, 5, 6, 5, 5, 8};
        uint8_t was[kN][8];
        for (int k = 0; k < kN; ++k) memcpy(was[k], at[k], 8);
        Check(!InstallSettingsPages(false) && memcmp(was[0], at[0], 8) == 0, "setpages: loaded late: not installed, nothing written");
        const bool ok = InstallSettingsPages(true);
        bool jumps = ok, stubs = ok;
        for (int k = 0; ok && k < kN; ++k) {
            int32_t rel = 0;
            memcpy(&rel, at[k] + 1, 4);
            const uint8_t* const hook = at[k] + 5 + rel;
            const uint8_t* const slot = hook - 64;
            jumps = jumps && at[k][0] == 0xE9 && (n[k] == 5 || at[k][5] == 0x90) && (n[k] < 8 || (at[k][6] == 0x90 && at[k][7] == 0x90)) && hook[0] == 0xFF && hook[1] == 0x25;
            stubs = stubs && memcmp(slot, was[k], n[k]) == 0 && slot[n[k]] == 0xFF && slot[n[k] + 1] == 0x25 &&
                    Get<uint8_t*>(slot, n[k] + 6) == at[k] + n[k] && (n[k] == 8 || (at[k][6] == was[k][6] && at[k][7] == was[k][7]));
        }
        Check(jumps, "setpages: installed: seven entry jumps");
        Check(stubs, "setpages: each stub holds the replaced bytes and goes back right after them; the bytes after are untouched");
        for (int k = 0; ok && k < kN; ++k) WriteCode(at[k], std::span<const uint8_t>(was[k], n[k]));
        // the eighth, for closing: on its own
        const uint8_t clear[8] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B};
        Check(i.clearChildren == game.base + 0x45AD260 && i.gcOff >= 0x40 && i.gcOff <= 0x400, "setpages: a page's ClearChildren exe+0x45AD260, UWidget::MyGCWidget known");
        if (ok && i.clearChildren) {
            const bool on = i.clearChildren[0] == 0xE9 && i.clearChildren[5] == 0x90 && memcmp(i.clearChildren + 6, clear + 6, 2) == 0;
            SettingsPagesTestSetup(nullptr);
            Check(on && memcmp(i.clearChildren, clear, 8) == 0, "setpages: ... hooked, and the game's bytes back afterwards");
            uint8_t other = 0x90;
            WriteCode(i.clearChildren + 6, std::span<const uint8_t>(&other, 1));
            const bool rest = InstallSettingsPages(true) && i.clearChildren[0] == 0x40;
            WriteCode(i.clearChildren + 6, std::span<const uint8_t>(clear + 6, 1));
            for (int k = 0; k < kN; ++k) WriteCode(at[k], std::span<const uint8_t>(was[k], n[k]));
            SettingsPagesTestSetup(nullptr);
            Check(rest && LogContains("the page's ClearChildren not found by its pattern: closing the menu stays the game's way"),
                  "setpages: ClearChildren not as known: only the closing stays the game's way, one log line");
        }
    }
    // --- the rules
    Check(SettingsPagesTestSame(L"0.500000", L"0.5") && SettingsPagesTestSame(L"1", L"1") && SettingsPagesTestSame(L"0", L" 0") &&
              SettingsPagesTestSame(L"3840x2160w", L"3840x2160w") && SettingsPagesTestSame(L"", L""),
          "setpages: a slider's 0.500000 is its command's 0.5");
    Check(!SettingsPagesTestSame(L"0", L"60") && !SettingsPagesTestSame(L"0.5", L"0.51") && !SettingsPagesTestSame(L"", L"en") &&
              !SettingsPagesTestSame(L"3840x2160w", L"3840x2160f") && !SettingsPagesTestSame(L"", L"0"),
          "setpages: another number, another text or no value is a difference");
    Check(SettingsPagesFits(8000, 0, 16667, 2000, false) && !SettingsPagesFits(13000, 0, 16667, 2000, false) && !SettingsPagesFits(5000, 6500, 33333, 2000, false) &&
              SettingsPagesFits(9000, 0, 0, 2000, false) && !SettingsPagesFits(9000, 3500, 0, 2000, false) && !SettingsPagesFits(13000, 0, 0, 2000, false),
          "setpages: a row ahead only inside the frame: 2 ms left at a cap, 14 ms in all without one, 8 / 5 ms of ours");
    Check(SettingsPagesFits(5000, 0, 16667, 14000, true) && !SettingsPagesFits(8000, 0, 16667, 14000, true) && !SettingsPagesFits(5000, 1, 16667, 10000, true),
          "setpages: a display row alone in its frame, at most 3 ms over the period");

    // --- a page opened first: a screenful at once, the rest over the next frames, the game's page in the end
    Setup(1);
    uint8_t* a = Panel(Mixed());
    Show(a);
    Check(Children(a) == 11 && a[kPop] == 1 && g_gameBuilds == 0, "setpages: 11 children in the click's frame, the game's own fill skipped");
    Check(Get<uint8_t*>(a, 0x4D0)[kBar] == 2, "setpages: the scroll bar as the game leaves it, already with the first rows");
    Frames(1);
    Check(Children(a) == 11, "setpages: nothing more at the end of the click's own frame");
    const uint64_t most = Frames(12);
    Check(Whole(a) && Counts().gameWays == 0, "setpages: whole after a few frames: same children in the same order as the game's (hidden, other-platform and empty parts included)");
    Check(most <= 10500, "setpages: the rest took at most 10 ms of a frame");
    Show(a);
    Check(Whole(a) && g_gameBuilds == 0 && Counts().click == 11, "setpages: shown again: nothing is made again");

    // --- pages made ahead
    Setup(1);
    a = Panel({Rows(8)});
    uint8_t *b = Panel(Mixed()), *c = Panel({Rows(30)}), *d = Panel({Rows(20)});
    Show(b);
    Frames(6);
    Check(Whole(b), "setpages: the shown page first");
    bool screens = false;
    for (int k = 0; k < 60 && !screens; ++k) Frames(1), screens = Children(a) == 9 && Children(c) >= 11 && Children(d) >= 11;
    Check(screens && Children(c) < 31, "setpages: then a screenful of every other page before the rest of any");
    const uint64_t one = Frames(40);
    Check(Whole(a) && Whole(c) && Whole(d) && one <= 9000, "setpages: all pages whole ahead, at most 8 ms a frame at a 60 cap");
    int click = Counts().click;
    Show(c);
    Check(Whole(c) && Counts().click == click && g_gameBuilds == 0, "setpages: a page made ahead: no row at its click");
    LogSettingsPagesStats();
    Check(LogContains("[setpages] ") && LogContains("settings pages opened; rows made ahead"), "setpages: the stats line");
    // no room, menu closed, a key being rebound
    Setup(1);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    Show(a), g_work = 16000, Frames(10);
    Check(Whole(a) && Children(b) == 0, "setpages: a frame without room: the opened page is still finished, nothing ahead");
    g_work = 5000, g_menu[kLocked] = 1, Frames(10);
    Check(Children(b) == 0, "setpages: nothing ahead while the menu waits for a key");
    g_menu[kLocked] = 0, g_menu[0x348] = 0, Frames(10);
    Check(Children(b) == 0, "setpages: nothing ahead while the menu is not open");
    g_menu[0x348] = 1, Frames(10);
    Check(Whole(b), "setpages: ... and ahead again afterwards");

    // --- the menu around the page
    Setup(1);
    NewMenu(false);
    a = Panel({Rows(20)}), b = Panel({Rows(20)});
    Show(a), Frames(20);
    Check(Whole(a) && Children(b) == 0 && LogContains("[setpages] the settings menu around a page was not found: no page is made ahead"),
          "setpages: a page outside the known menu: finished, nothing ahead, one log line");
    Setup(1);
    {
        std::vector<uint8_t*> old;
        bool empty = true;
        for (int k = 0; k < 7; ++k) {  // opened and closed at once, some before and some after the work ahead began; the closed menu's pages stay in memory
            NewMenu();
            for (int q = 0; q < 5; ++q) old.push_back(Panel({Rows(20)}));
            Show(old[old.size() - 5]), Frames(k * 3);
            if (k % 2) g_menu[0x348] = 0, Frames(k == 5 ? 8 : 1);  // the others are replaced before a frame saw them closed
        }
        NewMenu();
        a = Panel({Rows(20)}), b = Panel({Rows(20)});
        Show(a), Frames(30);
        for (size_t q = 0; q < old.size(); ++q) empty = empty && (q % 5 == 0 || Children(old[q]) == 0);
        Check(Whole(a) && Whole(b) && g_gameBuilds == 0, "setpages: after seven quick opens the next menu's pages are made ahead as usual");
        Check(empty && Counts().tracked == 2, "setpages: ... and the closed menus' pages are given back empty and forgotten");
    }

    // --- one long row must not stop the work ahead
    Setup(1);
    a = Panel({Rows(3)});
    std::vector<RowSpec> gfx = Rows(41);
    gfx[1].sub = 9, gfx[1].cost = 11400, gfx[2].sub = 1, gfx[2].cost = 11400, gfx[7].cost = 11000;
    b = Panel({gfx});
    Show(a), Frames(80);
    Check(Whole(b), "setpages: two display rows of 11.4 ms and one other slow row, then 38 usual rows: all made ahead");
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({gfx}), c = Panel({Rows(20)});
    g_work = 11500;  // no room for a display row (11.5 + 10 ms), room for a usual one
    Show(a), Frames(40);
    Check(Children(b) < 5 && Whole(c), "setpages: a display row that does not fit holds only its own page");
    const uint64_t late = Frames(40);
    Check(Children(b) > 3 && late >= 11000 && late < 12000, "setpages: ... and is made alone after a second, in a frame of at most 26 ms");
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({gfx});
    g_work = 11500;
    Show(a), Frames(20);
    Show(b);
    Check(Children(b) == 11 && g_gameBuilds == 0, "setpages: ... which goes on at its click");

    // --- a row that would change a setting
    Setup(1);
    std::vector<RowSpec> cmd = Rows(30);
    cmd[3].cvar = 1, cmd[3].value = L"0.5";   // a slider: the variable says 0.500000
    cmd[14].cvar = 2, cmd[14].value = L"60";  // the variable says 0
    cmd[20].cvar = 3, cmd[20].value = L"2";
    g_live[1] = L"0.500000", g_live[2] = L"0", g_live[3] = L"1";
    a = Panel({Rows(3)}), b = Panel({cmd});
    Show(a), Frames(60);
    Check(g_live[2] == L"0" && g_live[3] == L"1" && Children(b) == 15 && Counts().held == 1,
          "setpages: a page not opened yet changes no setting: its rows are made up to the one that would");
    Show(b), Frames(15);
    Check(Whole(b) && g_live[2] == L"60" && g_live[3] == L"2" && g_ran.size() >= 2 && g_ran[g_ran.size() - 2] == L"cv2=60" && g_ran.back() == L"cv3=2",
          "setpages: opened: its commands run, in the page's order");
    Check(g_allocs == 0, "setpages: every value text asked for is given back");
    // ... and a page whose row changes a setting is whole in that frame: a later row may change it back ("Quality Level" with "Custom")
    Setup(1);
    std::vector<RowSpec> back = Rows(40);
    back[14].cvar = 2, back[14].value = L"0", back[20].sub = 9, back[33].cvar = 2, back[33].value = L"3";
    g_live[2] = L"3";
    a = Panel({Rows(3)}), b = Panel({back});
    Show(a), Frames(60);
    {
        const bool ahead = Children(b) == 15 && g_live[2] == L"3";
        Show(b), Frames(1);
        const bool atClick = Children(b) == 15 && g_live[2] == L"3";
        Frames(1);
        Check(ahead && atClick && Children(b) == 41 && g_live[2] == L"3" && g_ran.size() == 2 && g_ran[0] == L"cv2=0" && g_ran[1] == L"cv2=3",
              "setpages: a row changes a setting, a later one changes it back: the change does not last over a frame's end");
        Check(Whole(b) && Counts().gameWays == 0 && LogContains("row 14 changes cv2 from 3 to 0 while it is made: the page is finished in this frame, as the game does"),
              "setpages: ... the page is the game's, one log line");
    }
    Setup(1);
    back = Rows(40);
    back[4].cvar = 2, back[4].value = L"0", back[33].cvar = 2, back[33].value = L"3";
    g_live[2] = L"3";
    a = Panel({back});
    Show(a);
    Check(Children(a) == 41 && g_live[2] == L"3" && g_ran.size() == 2, "setpages: ... the same among the click's own rows: the page is whole with the click");
    Setup(1);
    back = Rows(40);
    back[4].cvar = 2, back[4].value = L"10", back[5].cvar = 3, back[5].value = L"en";
    g_live[2] = L"10.00";  // cv3 has no value: a command without a variable
    a = Panel({back});
    Show(a);
    Check(Children(a) == 11, "setpages: ... an equal number in another text, or a command without a variable, is no such change");
    // the game's own HDR row reports a change by itself when made: never ahead
    Setup(1);
    std::vector<RowSpec> hdr = Rows(20);
    hdr[12].sub = 5;
    a = Panel({Rows(3)}), b = Panel({hdr});
    Show(a), Frames(60);
    Check(Children(b) == 13 && Counts().held == 0, "setpages: the game's own HDR row is not made ahead");
    Show(b), Frames(10);
    Check(Whole(b), "setpages: ... but at the click");

    // --- a page made ahead that is out of date
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({Rows(20)});
    Show(a), Frames(40);
    SavedText()[0] = L'2';
    Show(b);
    Check(Children(b) == 11 && Counts().refilled == 1, "setpages: a saved option changed since: the page is made at its click");
    Frames(10);
    Check(Whole(b), "setpages: ... and whole after a few frames");
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({Rows(20)});
    Show(a), Frames(40);
    {
        wchar_t name[] = L"cv4", v[] = L"7";
        const Cmd set{{name, 4, 4}, {v, 2, 2}};
        SettingsPagesTestSetter(&set, false);
        Check(g_live[4] == L"7", "setpages: the player's own change goes straight to the game");
        Frames(10);
        const int before = Counts().refilled;
        Frames(120);
        Check(before == 0 && Counts().refilled == 1 && Whole(b), "setpages: a second after the change the page ahead is made again");
        SettingsPagesTestSetter(&set, false);
        Frames(120);
        Check(Counts().refilled == 1, "setpages: the same value again is no change");
    }
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({Rows(20)});
    Show(a), Frames(40);
    {
        uint8_t* const w = Get<uint8_t*>(Get<TArr>(b, kWidgets).data, 8);
        Put<float>(w, 0x604, 3.f);
        Show(b);
        Check(Counts().refilled == 1 && Children(b) == 11, "setpages: a row's value changed since: made at the click");
    }

    // --- keys and pad on a page that is not whole yet
    Setup(1);
    a = Panel({Rows(30)});
    Show(a);
    int32_t out = 1;
    Check(SettingsPagesTestNav(true, a, &out, true) && out == 1 && SettingsPagesTestNav(false, a, &out, true) && Children(a) == 11,
          "setpages: the focus step of the click itself needs no more rows");
    Put<int32_t>(a, 0x4D8, 5);
    Check(SettingsPagesTestNav(true, a, &out, false) && out == 6 && SettingsPagesTestNav(false, a, &out, false) && out == 4 && Children(a) == 11,
          "setpages: one row down or up inside the first rows: no more rows made");
    Put<int32_t>(a, 0x4D8, 1);
    Check(SettingsPagesTestNav(false, a, &out, false) && out == 30 && Whole(a), "setpages: up from the first row: the page is finished and the last row chosen");
    Setup(1);
    a = Panel({Rows(30)});
    Show(a);
    Put<int32_t>(a, 0x4D8, 10);
    Check(SettingsPagesTestNav(true, a, &out, false) && out == 11 && Whole(a), "setpages: down from the last row made: the next one is there");
    Setup(1);
    a = Panel({Rows(30)});
    Show(a);
    Put<int32_t>(Get<uint8_t*>(Get<TArr>(a, kWidgets).data, 0), 0x608, 1);
    Check(SettingsPagesTestNav(true, a, &out, true) && out == 2 && SettingsPagesTestNav(false, a, &out, true) && out == 30 && Whole(a),
          "setpages: the first row cannot be chosen: the focus step sees the whole page, as in the game");

    // --- the player changes something on a page that is not whole yet
    Setup(1);
    std::vector<RowSpec> res = Rows(30);
    for (auto& r : res) r.cvar = 5, r.value = L"1";
    g_live[5] = L"1";
    a = Panel({res});
    Show(a);
    {
        const bool part = Children(a) == 11;
        int reset = 0;
        for (int k = 0; k < Get<TArr>(a, kWidgets).num; ++k, ++reset) {  // the page's ResetSettingsToDefault: the list's length read again at every row
            wchar_t name[] = L"cv5", v[] = L"1";
            const Cmd set{{name, 4, 4}, {v, 2, 2}};
            SettingsPagesTestSetter(&set, false);
        }
        Check(part && reset == 30 && Whole(a) && g_allocs == 0, "setpages: Reset All right after the click reaches every row");
    }
    Setup(1);
    a = Panel({Rows(30)});
    Show(a), g_applyPage = a;
    uint8_t* const first = Get<uint8_t*>(Get<TArr>(a, kWidgets).data, 0);
    SettingsPagesTestApply(first, 2.f, true);
    const int init = g_applySaw;
    SettingsPagesTestApply(first, 3.f, false);
    Check(init == 11 && g_applySaw == 31 && Whole(a) && Value(first) == 3.f, "setpages: a new value by the player: the page is whole before the game sends it to the rows");

    // --- a frame that is long without us
    Setup(1);
    a = Panel({Rows(30)});
    Show(a), g_work = 22000;
    {
        const uint64_t busy = Frames(4);
        const int part = Children(a);
        Frames(12);
        Check(busy >= 2500 && busy <= 4200 && part < 31 && Whole(a), "setpages: a frame of 22 ms: two rows at a time, at most 26 ms in all");
    }

    // --- closed, changed under us, switched off
    Setup(1);
    a = Panel({Rows(30)}), b = Panel({Rows(30)});
    Show(a), Event(a, g_fClear, nullptr), Event(b, g_fClear, nullptr), Frames(5);
    Check(Children(a) == 0 && Counts().gameWays == 0, "setpages: closed half way: the emptied page is left alone");
    Setup(1);
    a = Panel({Rows(30)});
    Show(a), g_dead.push_back(a), Frames(5);
    Check(Counts().tracked == 0 && Children(a) == 11, "setpages: a page that is gone is not touched");
    Setup(1);
    a = Panel({Rows(30)});
    Show(a), Frames(1);
    Put(Get<uint8_t*>(Get<TArr>(a, kData).data, kCatTable), kTableRows, Get<TArr>(Table(Rows(25), 5001), kTableRows));
    Frames(4);
    Check(Whole(a) && Counts().gameWays == 1 && g_gameBuilds == 1, "setpages: the table changed half way: the game makes the page anew");
    Setup(1);
    a = Panel({Rows(30)}), b = Panel({Rows(30)}), c = Panel({Rows(30)});
    Show(a), Frames(14);
    const bool part = Children(b) > 0;
    Show(c), SetSettingsPages(0), Frames(2);
    Check(part && Whole(a) && Whole(c) && Children(b) == 0 && !(b[kPop] & 1) && Counts().tracked == 0,
          "setpages: switched off live: the opened page is finished, the page ahead given back empty");
    Show(b);
    Check(Whole(b) && g_gameBuilds == 1, "setpages: ... and made by the game at its click");
    Setup(0);
    a = Panel(Mixed());
    Show(a);
    Check(Whole(a) && g_gameBuilds == 1 && Counts().click == 0 && SettingsPagesFrameEdge() == 0, "setpages: off: the game's own way");

    // --- a UI mod that adds its own row once the page is activated
    Setup(1);
    a = Panel({Rows(30)}), b = Panel({Rows(30)}), c = Panel({Rows(5)});
    g_modRow = true;
    Show(c), Frames(20);
    {
        const bool whole = Children(c) == 7 && Ids(c).back() == 9999 && Counts().gameWays == 0 && Children(b) > 0;
        Show(a);  // made ahead whole
        const bool ahead = Children(a) == 32 && Ids(a).back() == 9999;
        Check(whole && ahead && Counts().gameWays == 0, "setpages: a mod's own row on a page that is whole: last, as in the game");
    }
    Setup(1);
    a = Panel({Rows(30)}), b = Panel({Rows(30)});
    g_modRow = true;
    Show(a);
    Check(Children(a) == 32 && Ids(a).back() == 9999 && Counts().gameWays == 1 && LogContains("[setpages] something else adds rows to the settings pages"),
          "setpages: ... on an unfinished page: the game makes it whole at once, the mod's row last");
    Frames(10);
    Check(Children(a) == 32 && Children(b) == 0 && Counts().tracked == 1, "setpages: ... and nothing more is made ahead");
    Show(b);
    Check(Children(b) == 32 && Ids(b).back() == 9999 && g_gameBuilds == 2 && Counts().gameWays == 1, "setpages: ... every later page is made the game's way");
    Setup(1);
    a = Panel({Rows(3)}), b = Panel({Rows(30)}), c = Panel({Rows(30)});
    Show(a), Frames(5);
    const bool begun = Children(b) > 0 && Children(b) < 31;
    Show(c), AddModRow(c), Frames(2);
    Show(b);
    Check(begun && Children(b) == 31 && b[kPop] == 1 && g_gameBuilds == 2, "setpages: ... a page begun ahead before that is emptied and made by the game");

    // --- not the game's page
    Setup(1, 980);
    a = Panel({Rows(30)});
    Show(a);
    Check(Whole(a) && g_gameBuilds == 1 && LogContains("[setpages] the settings page is not the game's own (CreateSettingWidget: script of 980 bytes, the game's has 974)"),
          "setpages: a page a mod has changed: the game's own way, one log line");
    RunKeys();
    RunClose();
    SettingsPagesTestSetup(nullptr);
    g_mem.clear();
}

}  // namespace settingspages
