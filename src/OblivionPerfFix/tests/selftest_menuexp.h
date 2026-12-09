// MenuCloseExposureFix self-test (issue #40), included by selftest.cpp: the discovery on the mapped exe (build 19115871),
// a fail-closed copy (one changed byte in SetViewTarget: not installed, nothing written, one log line), the install (every
// slot that held the game's functions holds the hooks), then the hooks on fake objects with a fake name pool: the view
// target changes away from the menu's preview box -> counted, and that manager's next two updates set the camera cut bit
// (not the third, not another manager's); from another actor, to the same actor, with the change still pending (a
// blend), with no view target before, with the fix off or without a name pool -> only the game's functions ran.
#pragma once
namespace menuexp {

static int g_origCalls = 0;
static bool g_origAssigns = true;
// the fake game function: assigns the target (or the manager's "owner" at +0x298 when none is given), as the game's
static void FakeOrig(void* manager, void* target, void*)
{
    ++g_origCalls;
    if (!g_origAssigns) return;
    uint8_t* const m = static_cast<uint8_t*>(manager);
    if (!target) memcpy(&target, m + 0x298, 8);
    memcpy(m + 0x330, &target, 8);
}

static int g_updateCalls = 0;
static void FakeUpdate(void*, float) { ++g_updateCalls; }

struct Fakes {
    uint64_t next = 2;
    uint64_t blockWords[64] = {}, poolWords[8] = {}, clsWords[2][9] = {}, objWords[3][8] = {}, managerWords[0x490] = {};
    uint8_t* const block = reinterpret_cast<uint8_t*>(blockWords);
    uint8_t* const pool = reinterpret_cast<uint8_t*>(poolWords);
    uint8_t* const manager = reinterpret_cast<uint8_t*>(managerWords);
    uint8_t* Cls(int i) { return reinterpret_cast<uint8_t*>(clsWords[i]); }
    uint8_t* Obj(int i) { return reinterpret_cast<uint8_t*>(objWords[i]); }
    uint8_t* Class(int i, const char* name)
    {
        const uint32_t index = static_cast<uint32_t>(next);
        const uint16_t hdr = static_cast<uint16_t>(strlen(name) << 6);
        memcpy(block + index * 2, &hdr, 2);
        memcpy(block + index * 2 + 2, name, strlen(name));
        next += (2 + strlen(name) + 1) / 2 + 1;
        memcpy(Cls(i) + 0x18, &index, 4);
        return Cls(i);
    }
    static void Set(uint8_t* o, size_t off, const void* p) { memcpy(o + off, &p, 8); }
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    MenuCloseExposureInfo d{};
    const bool discovered = MenuCloseExposureDiscover(game, &d);
    Check(discovered, "menuexp: discovery finds the camera manager's SetViewTarget");
    if (discovered) {
        Check(d.fn == game.base + 0x3592C60 && d.cutOffset == 0x23D0 && d.cutBit == 0x400,
              "menuexp: discovery: SetViewTarget exe+0x3592C60, camera cut flag +0x23D0 bit 0x400");
        Check(d.slotOffset == 0x860 && d.updateOffset == 0x780, "menuexp: discovery: vtable offsets +0x860 (SetViewTarget), +0x780 (UpdateCamera)");
        Check(d.numSlots >= 1 && *d.firstSlot == d.fn && *d.firstUpdateSlot == d.firstUpdate,
              "menuexp: discovery: one or more vtables hold SetViewTarget");
        bool live = false;  // the game's own camera manager class is among them (its table: exe+0x7BD8D90, slot +0x860)
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p)
            if (*p == d.fn && reinterpret_cast<uint8_t*>(p) == game.base + 0x7BD8D90 + 0x860) live = true;
        Check(live, "menuexp: discovery: the slot of the game's camera manager class at exe+0x7BD95F0");
    }
    MenuCloseExposureInfo x{};
    Check(!MenuCloseExposureState(&x, nullptr), "menuexp: not installed before the install");
    if (discovered) {
        // one changed byte in SetViewTarget (`add rcx,330h` -> 338h)
        uint8_t* const at = d.fn + 67;
        const uint8_t orig[1] = {at[0]}, changed[1] = {0x38};
        const bool setUp = orig[0] == 0x30 && WriteCode(at, changed);
        Check(setUp, "menuexp: test set-up, one byte of SetViewTarget changed");
        if (setUp) {
            const bool found = MenuCloseExposureDiscover(game, &x);
            const bool refused = !InstallMenuCloseExposureFix();
            WriteCode(at, orig);
            Check(!found && refused && *d.firstSlot == d.fn && *d.firstUpdateSlot == d.firstUpdate && !MenuCloseExposureState(&x, nullptr) &&
                      LogContains("[menuexp] the camera manager's SetViewTarget was not found (changed by an update or by "
                                  "another mod): MenuCloseExposureFix not installed"),
                  "menuexp: a changed byte in SetViewTarget: not installed, nothing written, one log line");
        }
    }
    const bool installed = InstallMenuCloseExposureFix();
    if (!Installed(installed, "MenuCloseExposureFix (the game view's brightness after a menu closes)")) return;
    uint64_t cuts = 0;
    Check(MenuCloseExposureState(&x, &cuts) && x.numSlots == d.numSlots && x.fn == d.fn && cuts == 0, "menuexp: installed state");
    {
        int hooked = 0, left = 0;
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == x.hook) ++hooked;
            if (*p == d.fn) ++left;
        }
        Check(hooked == d.numSlots && left == 0 && *d.firstUpdateSlot != d.firstUpdate && game.text.Contains(static_cast<uint8_t*>(d.firstUpdate)),
              "menuexp: every slot that held SetViewTarget holds the hook, the first table's UpdateCamera slot its wrapper");
    }
    Check(InstallMenuCloseExposureFix(), "menuexp: second installation finds the fix in place");

    // the hook on fakes
    static Fakes f;
    {
        const uint8_t* const b = f.block;
        memcpy(f.pool + 16, &b, 8);
    }
    uint8_t* const cBox = f.Class(0, "BP_Box_Preview_Inventory_C");
    uint8_t* const cCamera = f.Class(1, "VAltarCameraActor");
    uint8_t *box = f.Obj(0), *camera = f.Obj(1), *owner = f.Obj(2);
    Fakes::Set(box, 0x10, cBox);
    Fakes::Set(camera, 0x10, cCamera);
    Fakes::Set(owner, 0x10, cCamera);
    Fakes::Set(f.manager, 0x298, owner);
    const uint32_t kOff = 0x23D0, kBit = 0x400, kOther = 0x0000A005;  // other bits of the field must survive
    const auto flags = [&] {
        uint32_t v;
        memcpy(&v, f.manager + kOff, 4);
        return v;
    };
    const auto call = [&](uint8_t* from, uint8_t* to, bool noPool = false) {
        Fakes::Set(f.manager, 0x330, from);
        memcpy(f.manager + kOff, &kOther, 4);
        MenuCloseExposureTestCall(reinterpret_cast<void*>(&FakeOrig), noPool ? nullptr : f.pool, kOff, kBit, f.manager, to);
        return flags();
    };
    const auto count = [] {
        MenuCloseExposureInfo i{};
        uint64_t n = 0;
        MenuCloseExposureState(&i, &n);
        return n;
    };
    // one UpdateCamera of the manager through the wrapper: the flag field afterwards (cleared first, as the world's tick does)
    const auto update = [&](uint8_t* manager = nullptr) {
        memcpy(f.manager + kOff, &kOther, 4);
        const int calls = g_updateCalls;
        MenuCloseExposureTestUpdate(reinterpret_cast<void*>(&FakeUpdate), manager ? manager : f.manager);
        return g_updateCalls == calls + 1 ? flags() : 0xFFFFFFFFu;
    };
    SetMenuCloseExposureFix(true);
    int before = g_origCalls;
    Check(update() == kOther, "menuexp: an update with nothing asked: the game's function only");
    Check(call(box, camera) == kOther && count() == 1 && g_origCalls == before + 1,
          "menuexp: from the preview box to the game's camera: counted, the flag not written in that call");
    Check(update(f.Obj(2)) == kOther, "menuexp: another camera manager's update: no cut");
    Check(update() == (kOther | kBit), "menuexp: the manager's next update: the cut bit set (the field's other bits kept)");
    Check(update() == (kOther | kBit), "menuexp: its second update: the cut bit again");
    Check(update() == kOther, "menuexp: its third update: no cut");
    Check(call(box, nullptr) == kOther && count() == 2 && update() == (kOther | kBit) && update() == (kOther | kBit) && update() == kOther,
          "menuexp: from the preview box to no target (the owner): two cuts");
    Check(call(camera, box) == kOther && count() == 2 && update() == kOther, "menuexp: into the preview box (the menu opens): no cut");
    Check(call(camera, owner) == kOther && count() == 2 && update() == kOther, "menuexp: between two other actors: no cut");
    Check(call(box, box) == kOther && count() == 2 && update() == kOther, "menuexp: the preview box again: no cut");
    Check(call(nullptr, camera) == kOther && count() == 2 && update() == kOther, "menuexp: no view target before: no cut");
    g_origAssigns = false;
    Check(call(box, camera) == kOther && count() == 2 && update() == kOther,
          "menuexp: the change is still pending after the call (a blend): no cut");
    g_origAssigns = true;
    Check(call(box, camera, true) == kOther && count() == 2 && update() == kOther, "menuexp: no name pool yet: no cut");
    SetMenuCloseExposureFix(false);
    before = g_origCalls;
    Check(call(box, camera) == kOther && count() == 2 && g_origCalls == before + 1 && update() == kOther,
          "menuexp: switched off: the game's functions only");
    SetMenuCloseExposureFix(true);
    Check(call(box, camera) == kOther && count() == 3, "menuexp: on again: counted");
    SetMenuCloseExposureFix(false);
    Check(update() == kOther, "menuexp: switched off between the close and the update: no cut");
    SetMenuCloseExposureFix(true);
    Check(update() == (kOther | kBit) && update() == kOther, "menuexp: on again: the one update left of that close cuts");
}

}  // namespace menuexp
