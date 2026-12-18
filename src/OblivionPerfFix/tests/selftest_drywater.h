// WaterVolumeDryGroundFix self-test (issue #64, S-122; from PR #75 by luisAzcuaga, pins added at the port, characters only and
// the shallow-ground rule added by pr75fix2), included by selftest.cpp: the discovery on the mapped exe (build 19115871) with
// its pins (the 5 physics volume vtables, one common GetGravityZ 0x18 bytes before each slot, the bounds store at +0x108, the
// walkable-floor test on +0x428, the engine's property table for the character offsets), a stray .rdata qword holding the
// inside test outside a physics volume's virtual block (refused), fail-closed copies (one changed byte in the inside test; a
// property name missing from the table: not installed, nothing written, one log line), the install (every slot that held
// the game's function holds the hook), then the hook on fake objects with a fake name pool:
// rule 1 (dry box): a character's capsule in an inland Tamriel water volume that overlaps the volume and no water body is
// "not in water"; with a water body in its overlap list, without the volume in the list, in another world, in a volume that
// is not water, for a component that is not a character's capsule (owner not a Character, the owner's capsule or its
// movement component's updated component another one), with the fix off or without a name pool, the game's answer stands;
// rule 2 (sea-level band, pr75fix3): a character walking on a walkable floor with less than 2 uu of its capsule (its lowest
// point: z minus half height times the smallest scale axis) in the sea's water volume is "not in water" (also with a water
// body in its overlap list; the lab key adds that test); exactly 2, deeper (a ford), nav walking, a floor that is not walkable
// or whose contact is 300 uu off the capsule's axis (stale), falling, swimming, a NaN or a zero scale, a sloped bank (contact
// 2 under the top, the capsule 5 under), an inland lake's shore: the game's answer; the top exactly at 100 is still the sea's;
// the lab keys move the band and add the water-body test live.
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
static bool FakeNear(const void*) { return true; }

struct Fakes {
    uint64_t next = 2;
    uint64_t blockWords[64] = {}, poolWords[8] = {}, clsWords[10][9] = {}, objWords[12][0x80] = {}, listWords[3 * 0x1E] = {};
    uint64_t ownerWords[0x70] = {}, moverWords[0x92] = {}, compWords[0xC0] = {};
    uint8_t* const block = reinterpret_cast<uint8_t*>(blockWords);
    uint8_t* const pool = reinterpret_cast<uint8_t*>(poolWords);
    uint8_t* const list = reinterpret_cast<uint8_t*>(listWords);
    uint8_t* const owner = reinterpret_cast<uint8_t*>(ownerWords);
    uint8_t* const mover = reinterpret_cast<uint8_t*>(moverWords);
    uint8_t* const comp = reinterpret_cast<uint8_t*>(compWords);  // a capsule: CapsuleHalfHeight at +0x5C0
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
    Check(discovered, "drywater: discovery finds the physics volume's inside test and confirms its pins");
    if (discovered) {
        Check(d.fn == game.base + 0x3586200 && d.loop == game.base + 0x30349F7 && d.weakGet == game.base + 0x1126290,
              "drywater: discovery: inside test exe+0x3586200, overlap loop exe+0x30349F7, weak getter exe+0x1126290");
        Check(d.numSlots == 5 && *d.firstSlot == d.fn, "drywater: discovery: the 5 physics volume vtable slots hold the inside test");
        Check(d.gravity == game.base + 0x357B490 && d.bounds && game.text.Contains(d.bounds),
              "drywater: discovery: GetGravityZ exe+0x357B490 0x18 bytes before every slot, UpdateBounds' store at +0x108 found");
        Check(d.walkable == game.base + 0x2FD4051, "drywater: discovery: the walkable-floor test on +0x428 at exe+0x2FD4051");
        Check(d.nearFn == game.base + 0x47F4C90 && d.deepFn == game.base + 0x47F4DF0 && d.surfaceRet == game.base + 0x497F0A6 &&
                  d.numFootSlots == 2 && *d.firstFootSlot == d.nearFn,
              "drywater: discovery: footsteps: +0xC80 exe+0x47F4C90 in 2 vtable slots, +0xC70 exe+0x47F4DF0 two before, the "
              "surface picker's call returns to exe+0x497F0A6");
        // one changed byte in +0xC80 (`cmp byte [rbx+113Ch],0` -> 113Dh): the footsteps part is not found, the rest is
        {
            uint8_t* const at = d.nearFn + 0x18;
            const uint8_t orig[1] = {at[0]}, changed[1] = {0x3D};
            if (at[0] == 0x3C && WriteCode(at, changed)) {
                WaterVolumeDryGroundInfo y{};
                const bool found = WaterVolumeDryGroundDiscover(game, &y);
                WriteCode(at, orig);
                Check(found && y.fn == d.fn && y.numFootSlots == 0 && !y.footHook,
                      "drywater: footsteps: a changed byte in +0xC80: the footsteps part is not found, the volume part is");
            } else {
                Check(false, "drywater: test set-up, one byte of +0xC80 changed");
            }
        }
        // a stray .rdata qword with the inside test, not in a physics volume's block: refused, nothing written
        void** stray = nullptr;
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin) + 8; reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == nullptr && p[-3] == nullptr) { stray = p; break; }
        }
        if (stray && WritePointer(stray, d.fn)) {
            WaterVolumeDryGroundInfo y{};
            const bool found = WaterVolumeDryGroundDiscover(game, &y);
            const bool refused = !InstallWaterVolumeDryGroundFix();
            WritePointer(stray, nullptr);
            Check(!found && refused && *d.firstSlot == d.fn &&
                      LogContains("[drywater] a vtable slot that holds the inside test is not in a physics volume's virtual block"),
                  "drywater: a stray .rdata copy of the inside test outside a physics volume's block: not installed, one log line");
        } else {
            Check(false, "drywater: test set-up, a free .rdata qword for the stray-slot test");
        }
        // the property name "CurrentFloor" changed in the table's strings: its offset is not confirmed, not installed
        const auto names = FindAll(game.rdata, ParsePattern("00 43 75 72 72 65 6E 74 46 6C 6F 6F 72 00"));
        if (names.size() == 1) {
            uint8_t* const at = names[0] + 1;
            const uint8_t orig[1] = {at[0]}, changed[1] = {'X'};
            if (WriteCode(at, changed)) {
                WaterVolumeDryGroundInfo y{};
                const bool found = WaterVolumeDryGroundDiscover(game, &y);
                const bool refused = !InstallWaterVolumeDryGroundFix();
                WriteCode(at, orig);
                Check(!found && refused && *d.firstSlot == d.fn &&
                          LogContains("[drywater] the engine's property table does not confirm CurrentFloor's offset: "
                                      "WaterVolumeDryGroundFix not installed"),
                      "drywater: a property of the floor rule missing from the engine's table: not installed, one log line");
            } else {
                Check(false, "drywater: test set-up, the property name changed");
            }
        } else {
            Check(false, "drywater: test set-up, the property name CurrentFloor once in .rdata");
        }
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
    // a stray .rdata copy of +0xC80 without +0xC70 two slots before it: the volume part installs, the footsteps part does not
    void** strayFoot = nullptr;
    if (discovered) {
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin) + 8; reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == nullptr && p[-2] == nullptr) { strayFoot = p; break; }
        }
        if (!strayFoot || !WritePointer(strayFoot, d.nearFn)) {
            strayFoot = nullptr;
            Check(false, "drywater: test set-up, a free .rdata qword for the stray +0xC80 slot");
        }
    }
    const bool installed = InstallWaterVolumeDryGroundFix();
    if (!Installed(installed, "WaterVolumeDryGroundFix (dry ground inside a water volume)")) return;
    if (strayFoot) {
        WaterVolumeDryGroundInfo y{};
        WaterVolumeDryGroundState(&y, nullptr);
        Check(y.numFootSlots == 0 && *d.firstFootSlot == d.nearFn &&
                  LogContains("[drywater] a vtable slot that holds +0xC80 does not have +0xC70 two slots before it: the footstep "
                              "part of WaterVolumeDryGroundFix not installed"),
              "drywater: footsteps: a stray .rdata copy of +0xC80: the volume part installed, the footsteps part not, one log line");
        WritePointer(strayFoot, nullptr);
        Check(InstallWaterVolumeDryGroundFix(), "drywater: footsteps: the install again once the stray copy is gone");
    }
    uint64_t dry = 0, dryLow = 0;
    Check(WaterVolumeDryGroundState(&x, &dry, &dryLow) && x.numSlots == d.numSlots && x.fn == d.fn && x.walkable == d.walkable &&
              dry == 0 && dryLow == 0,
          "drywater: installed state");
    {
        int hooked = 0, left = 0;
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == x.hook) ++hooked;
            if (*p == d.fn) ++left;
        }
        Check(hooked == d.numSlots && left == 0, "drywater: every slot that held the inside test holds the hook");
        int footHooked = 0, footLeft = 0;
        for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
            if (*p == x.footHook) ++footHooked;
            if (*p == d.nearFn) ++footLeft;
        }
        Check(x.numFootSlots == 2 && footHooked == 2 && footLeft == 0 && x.surfaceRet == d.surfaceRet,
              "drywater: footsteps: both +0xC80 slots hold the footsteps hook");
    }
    Check(InstallWaterVolumeDryGroundFix(), "drywater: second installation finds the fix in place");

    // the hook on fakes: `comp` is the capsule of a Character (owner) whose movement component (mover) updates it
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
    uint8_t* const cPawn = f.Class(6, "Pawn", cActor);
    uint8_t* const cCharacter = f.Class(7, "Character", cPawn);
    uint8_t* const cHorse = f.Class(8, "BP_Horse_Black_C", cCharacter);
    uint8_t *world = f.Obj(0), *level = f.Obj(1), *volume = f.Obj(2), *comp = f.comp, *brush = f.Obj(4), *lakeComp = f.Obj(5),
            *lakeActor = f.Obj(6), *other = f.Obj(7);
    uint8_t* const owner = f.owner;
    uint8_t* const mover = f.mover;
    const uint32_t tamriel = f.Name("L_Tamriel"), town = f.Name("L_CheydinhalWorld");
    memcpy(world + 0x18, &tamriel, 4);
    Fakes::Set(level, 0x20, world);
    Fakes::Set(volume, 0x20, level);
    Fakes::Set(volume, 0x1A0, brush);
    volume[0x2DC] = 1;
    const auto top = [&](double originZ, double extentZ) {
        memcpy(brush + 0x118, &originZ, 8);
        memcpy(brush + 0x130, &extentZ, 8);
    };
    top(5000.0, 4000.0);  // inland: top 9000
    Fakes::Set(comp, 0x10, cCapsule);
    Fakes::Set(comp, 0x3B8, f.list);
    Fakes::Set(comp, 0xA8, owner);
    Fakes::Set(owner, 0x10, cHorse);
    Fakes::Set(owner, 0x330, comp);
    Fakes::Set(owner, 0x328, mover);
    Fakes::Set(mover, 0xB8, comp);
    const auto walk = [&](uint8_t mode, uint32_t floorBits, double groundZ) {
        mover[0x221] = mode;
        memcpy(mover + 0x428, &floorBits, 4);
        memcpy(mover + 0x470, &groundZ, 8);
    };
    walk(1, 3, 8990.0);  // walking on a walkable floor 10 below the inland top: rule 2 does not apply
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
    const auto countLow = [] {
        WaterVolumeDryGroundInfo i{};
        uint64_t n = 0;
        WaterVolumeDryGroundState(&i, nullptr, &n);
        return n;
    };
    SetWaterVolumeDryGroundFix(true);
    SetWaterVolumeDryGroundShallow(0);
    // rule 1
    list({brush, other, nullptr});
    Check(!call() && count() == 1, "drywater: dry box: in the volume, no water body in the overlap list: not in water, counted");
    walk(3, 0, 0.0);
    Check(!call() && count() == 2, "drywater: dry box: falling (a jump) inside the volume, no water body: not in water");
    walk(1, 3, 8990.0);
    list({other, lakeComp, brush});
    Check(call() && count() == 2, "drywater: dry box: a water body's component in the overlap list: the game's answer");
    list({other});
    Check(call() && count() == 2, "drywater: dry box: the volume is not in the overlap list: the game's answer");
    list({brush});
    memcpy(world + 0x18, &town, 4);
    Check(call() && count() == 2, "drywater: another world: the game's answer");
    memcpy(world + 0x18, &tamriel, 4);
    volume[0x2DC] = 2;
    Check(call() && count() == 2, "drywater: a volume that is not water: the game's answer");
    volume[0x2DC] = 1;
    Fakes::Set(comp, 0x10, cScene);
    Check(!call() && count() == 3, "drywater: the capsule's own class is not read (only its owner's): not in water");
    Fakes::Set(comp, 0x10, cCapsule);
    Fakes::Set(owner, 0x10, cActor);
    Check(call() && count() == 3, "drywater: the owner is not a Character (an arrow, an item, a body part): the game's answer");
    Fakes::Set(owner, 0x10, cHorse);
    Fakes::Set(owner, 0x330, other);
    Check(call() && count() == 3, "drywater: not the owner's capsule: the game's answer");
    Fakes::Set(owner, 0x330, comp);
    Fakes::Set(mover, 0xB8, other);
    Check(call() && count() == 3, "drywater: the movement component updates another component: the game's answer");
    Fakes::Set(mover, 0xB8, comp);
    Fakes::Set(owner, 0x328, nullptr);
    Check(call() && count() == 3, "drywater: no movement component: the game's answer");
    Fakes::Set(owner, 0x328, mover);
    Fakes::Set(comp, 0xA8, nullptr);
    Check(call() && count() == 3, "drywater: no owner: the game's answer");
    Fakes::Set(comp, 0xA8, owner);
    Check(call(nullptr, true) && count() == 3, "drywater: no name pool yet: the game's answer");
    SetWaterVolumeDryGroundFix(false);
    Check(call() && count() == 3, "drywater: switched off: the game's answer");
    SetWaterVolumeDryGroundFix(true);
    g_origAnswer = false;
    const int before = g_origCalls;
    Check(!call() && g_origCalls == before + 1 && count() == 3, "drywater: the game says outside: passed on, not counted");
    g_origAnswer = true;
    Check(!call() && count() == 4, "drywater: dry box again: not in water, counted");

    // rule 2: the sea's volume (top 0), the capsule (half height 90, scale 1) overlapping only it
    top(-5850.0, 5850.0);
    list({brush});
    const auto capsule = [&](double bottomZ, double scale = 1.0) {
        const float hh = 90.0f;
        const double z = bottomZ + hh * scale, one = 1.0;
        memcpy(comp + 0x290, &z, 8);
        memcpy(comp + 0x5C0, &hh, 4);
        memcpy(comp + 0x2A0, &one, 8);
        memcpy(comp + 0x2A8, &scale, 8);
        memcpy(comp + 0x2B0, &one, 8);
    };
    const uint64_t low0 = countLow();
    walk(1, 3, -3.0);
    capsule(-1.0);
    Check(!call() && countLow() == low0 + 1 && count() == 4,
          "drywater: band: walking, 1 uu of the capsule in the sea's volume, no water body: not in water, counted");
    capsule(-1.9);
    Check(!call() && countLow() == low0 + 2, "drywater: band: 1.9 uu of the capsule in it: not in water");
    capsule(-2.0);
    Check(call() && countLow() == low0 + 2, "drywater: band: exactly 2 uu of the capsule in it: the game's answer");
    walk(1, 3, -42.0);
    capsule(-40.0);
    Check(call(), "drywater: band: a ford 40 uu deep: the game's answer");
    walk(1, 3, -2.0);
    capsule(-5.0);
    Check(call() && countLow() == low0 + 2,
          "drywater: band: a sloped bank (floor contact 2 uu under the top, the capsule 5 under): the game's answer");
    walk(1, 3, 1.0);
    capsule(3.0);
    Check(!call() && countLow() == low0 + 3, "drywater: band: the capsule above the top (a dock; the box said inside): not in water");
    walk(1, 3, -3.0);
    capsule(-1.0);
    list({brush, lakeComp});
    Check(!call() && countLow() == low0 + 4,
          "drywater: band: a water body in the overlap list too (a river's collision lies over dry banks): not in water");
    SetWaterVolumeDryGroundBandBody(true);
    Check(call() && countLow() == low0 + 4, "drywater: band: the lab key adds the water-body test: the game's answer");
    SetWaterVolumeDryGroundBandBody(false);
    list({brush});
    walk(2, 3, -3.0);
    Check(call() && countLow() == low0 + 4, "drywater: band: nav walking (the engine clears its floor): the game's answer");
    walk(1, 1, -3.0);
    Check(call(), "drywater: band: a floor that is not walkable: the game's answer");
    walk(1, 2, -3.0);
    Check(call(), "drywater: band: no blocking floor: the game's answer");
    walk(3, 3, -3.0);
    Check(call(), "drywater: band: falling (a jump): the game's answer");
    walk(4, 3, -3.0);
    Check(call(), "drywater: band: swimming: the game's answer");
    {
        const double awayX = 300.0, nearX = 100.0, zero = 0.0;
        walk(1, 3, -3.0);
        memcpy(mover + 0x460, &awayX, 8);
        Check(call() && countLow() == low0 + 4, "drywater: band: the floor's contact 300 uu away (from before a teleport): the game's answer");
        memcpy(mover + 0x460, &zero, 8);
        memcpy(mover + 0x468, &nearX, 8);
        Check(!call() && countLow() == low0 + 5, "drywater: band: the floor's contact 100 uu from the axis: not in water");
        memcpy(mover + 0x468, &zero, 8);
    }
    {
        const double nan = std::nan("");
        memcpy(comp + 0x290, &nan, 8);
        Check(call() && countLow() == low0 + 5, "drywater: band: a NaN capsule position: the game's answer");
        capsule(-1.0, 0.0);
        Check(call() && countLow() == low0 + 5, "drywater: band: a zero scale: the game's answer");
        capsule(-1.0, 0.5);  // half height 45 at scale 0.5: the lowest point is z - 45, 1 uu under the top
        Check(!call() && countLow() == low0 + 6, "drywater: band: a scaled capsule (0.5) uses its scaled half height: not in water");
        capsule(-1.0);
    }
    SetWaterVolumeDryGroundShallow(60);
    capsule(-5.0);
    Check(!call() && countLow() == low0 + 7, "drywater: band: the lab band 6.0 uu: 5 uu of the capsule in it: not in water");
    SetWaterVolumeDryGroundShallow(0);
    Check(call() && countLow() == low0 + 7, "drywater: band: back to 2 uu: 5 uu of the capsule in it: the game's answer");
    capsule(-1.0);
    memcpy(world + 0x18, &town, 4);
    Check(call(), "drywater: band: another world: the game's answer");
    memcpy(world + 0x18, &tamriel, 4);
    Fakes::Set(owner, 0x10, cActor);
    Check(call(), "drywater: band: not a Character: the game's answer");
    Fakes::Set(owner, 0x10, cHorse);
    // the top exactly at 100 is the sea's (rule 2); above it, inland (rule 1)
    top(50.0, 50.0);
    walk(1, 3, 97.0);
    capsule(99.0);
    Check(!call() && countLow() == low0 + 8 && count() == 4, "drywater: band: a volume's top exactly at 100: the sea's rule");
    top(50.0, 50.5);
    Check(!call() && countLow() == low0 + 8 && count() == 5, "drywater: a volume's top at 100.5: inland, the dry-box rule");
    // an inland lake with its water body: rule 1 keeps the game's answer, and rule 2 is for the sea's volume only
    top(5000.0, 4000.0);
    list({brush, lakeComp});
    walk(1, 3, 8997.0);
    capsule(8999.0);
    Check(call() && countLow() == low0 + 8 && count() == 5,
          "drywater: band: an inland lake's shore 1 uu of the capsule under its top (water body overlapped): the game's answer");
    walk(1, 3, 8900.0);
    capsule(8902.0);
    Check(call() && count() == 5, "drywater: an inland lake 100 uu deep with its water body: the game's answer");
    SetWaterVolumeDryGroundFix(false);
    top(-5850.0, 5850.0);
    list({brush});
    walk(1, 3, -3.0);
    capsule(-1.0);
    Check(call(), "drywater: band: switched off: the game's answer");
    SetWaterVolumeDryGroundFix(true);

    // footsteps (s122step): +0xC80's "yes" for the surface picker; the volume's class is PhysicsVolume, its root the brush
    uint8_t* const cVolume = f.Class(9, "PhysicsVolume", cActor);
    Fakes::Set(volume, 0x10, cVolume);
    Fakes::Set(brush, 0xA8, volume);
    call();  // the fakes (weak getter, name pool) in place
    const auto foot = [&](bool in = true, const void* ret = nullptr) { return WaterVolumeDryGroundFootTestCall(mover, in, ret); };
    const auto footCount = [] {
        WaterVolumeDryGroundInfo i{};
        WaterVolumeDryGroundState(&i, nullptr);
        return i.dryFoot;
    };
    top(5000.0, 4000.0);  // inland top 9000, the feet in it, the centre out of it
    walk(1, 3, 8950.0);
    capsule(8950.0);
    list({brush, other});
    mover[0x122C] = 0;
    volume[0x2DC] = 3;  // water, acts on contact (as the Skingrad road's box and the sea)
    const uint64_t foot0 = footCount();
    Check(!foot() && footCount() == foot0 + 1,
          "drywater: footsteps: feet in a dry box (in its overlap list, no water body), not in water for the game: the ground's surface, counted");
    Check(!foot(false) && footCount() == foot0 + 1, "drywater: footsteps: +0xC80 says no: passed on, not counted");
    Check(foot(true, reinterpret_cast<const void*>(&FakeNear)) && footCount() == foot0 + 1,
          "drywater: footsteps: another caller of +0xC80 (the jump test, Blueprint): the game's answer");
    Check(WaterVolumeDryGroundFootHookCall(reinterpret_cast<void*>(&FakeNear), mover) && footCount() == foot0 + 1,
          "drywater: footsteps: the hook called from elsewhere than the surface picker: the game's answer");
    mover[0x122C] = 1;
    Check(foot(), "drywater: footsteps: in a water volume for the game (+0x122C): the game's answer");
    mover[0x122C] = 0;
    list({brush, lakeComp});
    Check(foot(), "drywater: footsteps: a water body's component in the overlap list (wading at a lake's edge): the game's answer");
    list({other});
    Check(foot(), "drywater: footsteps: no water volume in the overlap list (above water): the game's answer");
    list({});
    Check(foot(), "drywater: footsteps: empty overlap list: the game's answer");
    list({brush});
    volume[0x2DC] = 2;
    Check(foot(), "drywater: footsteps: the volume is not water: the game's answer");
    volume[0x2DC] = 1;
    Check(foot(), "drywater: footsteps: a dry water volume that does not act on contact (feet-only overlap never judged by 2.0.1): "
                  "the game's answer");
    volume[0x2DC] = 3;
    Fakes::Set(volume, 0x10, cActor);
    Check(foot(), "drywater: footsteps: the overlapped component's owner is not a physics volume: the game's answer");
    Fakes::Set(volume, 0x10, cVolume);
    Fakes::Set(volume, 0x1A0, other);
    Check(foot(), "drywater: footsteps: the overlapped component is not the volume's root: the game's answer");
    Fakes::Set(volume, 0x1A0, brush);
    memcpy(world + 0x18, &town, 4);
    Check(foot(), "drywater: footsteps: a water volume of another world: the game's answer");
    memcpy(world + 0x18, &tamriel, 4);
    Fakes::Set(mover, 0xB8, other);
    Check(foot(), "drywater: footsteps: the movement component updates another component: the game's answer");
    Fakes::Set(mover, 0xB8, comp);
    Fakes::Set(owner, 0x10, cActor);
    Check(foot(), "drywater: footsteps: the owner is not a Character: the game's answer");
    Fakes::Set(owner, 0x10, cHorse);
    SetWaterVolumeDryGroundFix(false);
    Check(foot(), "drywater: footsteps: switched off: the game's answer");
    SetWaterVolumeDryGroundFix(true);
    Check(!foot() && footCount() == foot0 + 2, "drywater: footsteps: dry box again: the ground's surface");
    // two water volumes, one of them water for the character (here: of another world): the game's answer (s122stepfix)
    {
        uint8_t *volume2 = f.Obj(8), *brush2 = f.Obj(9), *level2 = f.Obj(10), *world2 = f.Obj(11);
        memcpy(world2 + 0x18, &town, 4);
        Fakes::Set(level2, 0x20, world2);
        Fakes::Set(volume2, 0x20, level2);
        Fakes::Set(volume2, 0x10, cVolume);
        Fakes::Set(volume2, 0x1A0, brush2);
        Fakes::Set(brush2, 0xA8, volume2);
        volume2[0x2DC] = 3;
        list({brush, brush2});
        Check(foot() && footCount() == foot0 + 2,
              "drywater: footsteps: one of two water volumes is water for the capsule: the game's answer");
        list({brush2, brush});
        Check(foot() && footCount() == foot0 + 2,
              "drywater: footsteps: one of two water volumes is water for the capsule (listed first): the game's answer");
        list({brush});
    }
    // the sea's volume: walking with the feet less than 2 uu in it is dry; deeper is water
    top(-5850.0, 5850.0);
    walk(1, 3, -3.0);
    capsule(-1.0);
    Check(!foot() && footCount() == foot0 + 3, "drywater: footsteps: 1 uu of the feet in the sea's volume, walking: the ground's surface");
    walk(1, 3, -6.0);
    capsule(-5.0);
    Check(foot() && footCount() == foot0 + 3, "drywater: footsteps: 5 uu in the sea's volume (shallow water): the game's answer");
    walk(3, 0, 0.0);
    capsule(-1.0);
    Check(foot(), "drywater: footsteps: falling with 1 uu in the sea's volume: the game's answer");
}

}  // namespace drywater
