// WaterVolumeDryGroundFix self-test (issue #64), included by selftest.cpp: the discovery on the mapped exe (build
// 19115871), a fail-closed copy (one changed byte in the inside test: not installed, nothing written, one log line), the
// install (every slot that held the game's function holds the hook), then the hook on fake objects with a fake name pool:
// a component of a Tamriel water volume that overlaps the volume and no water body is "not in water"; with a water body
// in its overlap list, without the volume in the list, in another world, in the sea's volume, in a volume that is not water, for a component
// that is not a primitive component, with the fix off or without a name pool, the game's answer stands.
#pragma once
namespace drywater {

static int g_origCalls = 0;
static bool g_origAnswer = true;
static bool FakeOrig(const void*, const void*)
{
    ++g_origCalls;
    return g_origAnswer;
}
static void* FakeWeakGet(const void* weak) { return *static_cast<void* const*>(weak); }

struct Fakes {
    uint64_t next = 2;
    uint64_t blockWords[64] = {}, poolWords[8] = {}, clsWords[8][9] = {}, objWords[8][0x80] = {}, listWords[3 * 0x1E] = {};
    uint8_t* const block = reinterpret_cast<uint8_t*>(blockWords);
    uint8_t* const pool = reinterpret_cast<uint8_t*>(poolWords);
    uint8_t* const list = reinterpret_cast<uint8_t*>(listWords);
    uint8_t* Cls(int i) { return reinterpret_cast<uint8_t*>(clsWords[i]); }
    uint8_t* Obj(int i) { return reinterpret_cast<uint8_t*>(objWords[i]); }

    uint32_t Name(const char* s)
    {
        const uint32_t index = static_cast<uint32_t>(next);
        const uint16_t hdr = static_cast<uint16_t>(strlen(s) << 6);
        memcpy(block + index * 2, &hdr, 2);
        memcpy(block + index * 2 + 2, s, strlen(s));
        next += (2 + strlen(s) + 1) / 2 + 1;
        return index;
    }
    uint8_t* Class(int i, const char* name, uint8_t* super)
    {
        const uint32_t n = Name(name);
        memcpy(Cls(i) + 0x18, &n, 4);
        memcpy(Cls(i) + 0x40, &super, 8);
        return Cls(i);
    }
    static void Set(uint8_t* o, size_t off, const void* p) { memcpy(o + off, &p, 8); }
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    WaterVolumeDryGroundInfo d{};
    const bool discovered = WaterVolumeDryGroundDiscover(game, &d);
    Check(discovered, "drywater: discovery finds the physics volume's inside test");
    if (discovered) {
        Check(d.fn == game.base + 0x3586200 && d.loop == game.base + 0x30349F7 && d.weakGet == game.base + 0x1126290,
              "drywater: discovery: inside test exe+0x3586200, overlap loop exe+0x30349F7, weak getter exe+0x1126290");
        Check(d.numSlots >= 2 && *d.firstSlot == d.fn, "drywater: discovery: two or more vtable slots hold the inside test");
    }
    WaterVolumeDryGroundInfo x{};
    Check(!WaterVolumeDryGroundState(&x, nullptr), "drywater: not installed before the install");
    if (discovered) {
        // one changed byte in the inside test (`test byte [rcx+2DCh],2` -> ,3)
        uint8_t* const at = d.fn + 12;
        const uint8_t orig[1] = {at[0]}, changed[1] = {0x03};
        const bool setUp = WriteCode(at, changed);
        Check(setUp, "drywater: test set-up, one byte of the inside test changed");
        if (setUp) {
            const bool found = WaterVolumeDryGroundDiscover(game, &x);
            const bool refused = !InstallWaterVolumeDryGroundFix();
            WriteCode(at, orig);
            Check(!found && refused && *d.firstSlot == d.fn && !WaterVolumeDryGroundState(&x, nullptr) &&
                      LogContains("[drywater] the physics volume's inside test was not found (changed by an update or by "
                                  "another mod): WaterVolumeDryGroundFix not installed"),
                  "drywater: a changed byte in the inside test: not installed, nothing written, one log line");
        }
    }
    const bool installed = InstallWaterVolumeDryGroundFix();
    if (!Installed(installed, "WaterVolumeDryGroundFix (dry ground inside a water volume)")) return;
    uint64_t dry = 0;
    Check(WaterVolumeDryGroundState(&x, &dry) && x.numSlots == d.numSlots && x.fn == d.fn && dry == 0, "drywater: installed state");
    {
        int hooked = 0, left = 0;
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == x.hook) ++hooked;
            if (*p == d.fn) ++left;
        }
        Check(hooked == d.numSlots && left == 0, "drywater: every slot that held the inside test holds the hook");
    }
    Check(InstallWaterVolumeDryGroundFix(), "drywater: second installation finds the fix in place");

    // the hook on fakes
    static Fakes f;
    const uint8_t* const pool = f.pool;
    {
        const uint8_t* const b = f.block;
        memcpy(f.pool + 16, &b, 8);
    }
    uint8_t* const cPrim = f.Class(0, "PrimitiveComponent", nullptr);
    uint8_t* const cCapsule = f.Class(1, "CapsuleComponent", cPrim);
    uint8_t* const cScene = f.Class(2, "SceneComponent", nullptr);
    uint8_t* const cBody = f.Class(3, "WaterBody", nullptr);
    uint8_t* const cLake = f.Class(4, "WaterBodyLake", cBody);
    uint8_t* const cActor = f.Class(5, "Actor", nullptr);
    uint8_t *world = f.Obj(0), *level = f.Obj(1), *volume = f.Obj(2), *comp = f.Obj(3), *brush = f.Obj(4), *lakeComp = f.Obj(5),
            *lakeActor = f.Obj(6), *other = f.Obj(7);
    const uint32_t tamriel = f.Name("L_Tamriel"), town = f.Name("L_CheydinhalWorld");
    memcpy(world + 0x18, &tamriel, 4);
    Fakes::Set(level, 0x20, world);
    Fakes::Set(volume, 0x20, level);
    Fakes::Set(volume, 0x1A0, brush);
    volume[0x2DC] = 1;
    const double originZ = 5000.0, extentZ = 4000.0, seaOriginZ = -5850.0, seaExtentZ = 5850.0;
    memcpy(brush + 0x118, &originZ, 8);
    memcpy(brush + 0x130, &extentZ, 8);
    Fakes::Set(comp, 0x10, cCapsule);
    Fakes::Set(comp, 0x3B8, f.list);
    Fakes::Set(lakeActor, 0x10, cLake);
    Fakes::Set(lakeComp, 0xA8, lakeActor);
    Fakes::Set(other, 0xA8, f.Obj(0));  // an owner whose class is not a water body's
    Fakes::Set(f.Obj(0), 0x10, cActor);
    const auto list = [&](std::initializer_list<uint8_t*> items) {
        int32_t n = 0;
        for (uint8_t* it : items) Fakes::Set(f.list + n++ * 0xF0, 0xD8, it);
        memcpy(comp + 0x3C0, &n, 4);
    };
    const auto call = [&](const uint8_t* p = nullptr, bool noPool = false) {
        return WaterVolumeDryGroundTestCall(reinterpret_cast<void*>(&FakeOrig), reinterpret_cast<void*>(&FakeWeakGet),
                                            noPool ? nullptr : (p ? p : pool), volume, comp);
    };
    const auto count = [] {
        WaterVolumeDryGroundInfo i{};
        uint64_t n = 0;
        WaterVolumeDryGroundState(&i, &n);
        return n;
    };
    SetWaterVolumeDryGroundFix(true);
    list({brush, other, nullptr});
    Check(!call() && count() == 1, "drywater: in the volume, no water body in the overlap list: not in water, counted");
    list({other, lakeComp, brush});
    Check(call() && count() == 1, "drywater: a water body's component in the overlap list: the game's answer");
    list({other});
    Check(call() && count() == 1, "drywater: the volume is not in the overlap list: the game's answer");
    list({brush});
    memcpy(world + 0x18, &town, 4);
    Check(call() && count() == 1, "drywater: another world: the game's answer");
    memcpy(world + 0x18, &tamriel, 4);
    memcpy(brush + 0x118, &seaOriginZ, 8);
    memcpy(brush + 0x130, &seaExtentZ, 8);
    Check(call() && count() == 1, "drywater: a volume with its top at sea level: the game's answer");
    memcpy(brush + 0x118, &originZ, 8);
    memcpy(brush + 0x130, &extentZ, 8);
    volume[0x2DC] = 2;
    Check(call() && count() == 1, "drywater: a volume that is not water: the game's answer");
    volume[0x2DC] = 1;
    Fakes::Set(comp, 0x10, cScene);
    Check(call() && count() == 1, "drywater: a component that is not a primitive component: the game's answer");
    Fakes::Set(comp, 0x10, cCapsule);
    Check(call(nullptr, true) && count() == 1, "drywater: no name pool yet: the game's answer");
    SetWaterVolumeDryGroundFix(false);
    Check(call() && count() == 1, "drywater: switched off: the game's answer");
    SetWaterVolumeDryGroundFix(true);
    g_origAnswer = false;
    const int before = g_origCalls;
    Check(!call() && g_origCalls == before + 1 && count() == 1, "drywater: the game says outside: passed on, not counted");
    g_origAnswer = true;
    Check(!call() && count() == 2, "drywater: dry ground again: not in water, counted");
}

}  // namespace drywater
