// CreateAhead self-test (aheadport 2026-11-16), included by selftest.cpp: on the mapped exe the spawner's SpawnActor /
// FinishSpawning call pair, FinishSpawning's head, K2_DestroyActor and its exec thunk (the vtable slot), the attach's cell walk,
// Spawn_Paired_Actor's reads and OnActorSpawned are found once (nothing installed); then, with fakes for SpawnActor, the class
// lookup, the object array, the clock, the menu freeze and the player: the parameter compare, the scale rule, the cell walk,
// one build per frame only after slack and while pacing holds nothing, adoption (exact class / parameters / scale only), spares
// per base form, the caps, and every drop rule (timeout, menu / loading, fast travel, save, key off, an actor the engine took).
// The fake SpawnActor and destroy call the redirected broadcast hook as UWorld::SpawnActor / DestroyActor do: a build's two
// broadcasts are held back and made once at the adoption, a destroy of ours makes none, a stock spawn passes them on; the
// adopted actor's CreationTime is the world's time at the adoption; a build's fault keeps the key off.
#pragma once

namespace cfar {  // selftest_clothfar.h: the component whose cloth registers
void Setup(bool ahead);
void At(int i, double metres);
bool Register(int i);
}  // namespace cfar

namespace cah {

struct FakeObj {            // enough of a UObject / AActor for the fix's reads
    void** vt;              // +0x00
    int32_t flags, index;   // +0x08, +0x0C
    void* cls;              // +0x10
    float creation;         // +0x18 (the fake CreationTime)
    uint32_t pad0;
    double time;            // +0x20 (the fake world's TimeSeconds)
    uint8_t pad[0x5C - 0x28];
    uint8_t finished, destroying;  // +0x5C, +0x5D
    uint8_t pad2[2];
    uint8_t pad3[0x1A0 - 0x60];
    struct FakeRoot* root;  // +0x1A0 (AActor::RootComponent)
};
struct FakeRoot {
    uint8_t pad[0x280];
    double loc[3];  // +0x280 (the ComponentToWorld translation)
};
static_assert(offsetof(FakeObj, index) == 0x0C && offsetof(FakeObj, cls) == 0x10 && offsetof(FakeObj, finished) == 0x5C &&
                  offsetof(FakeObj, creation) == 0x18 && offsetof(FakeObj, time) == 0x20 && offsetof(FakeObj, root) == 0x1A0 &&
                  offsetof(FakeRoot, loc) == 0x280,
              "fake object");
struct FakeItem { void* obj; int32_t flags, cluster, serial, pad; };
static_assert(sizeof(FakeItem) == 24, "fake item");

inline FakeItem items[256];
inline FakeItem* chunkTable[1] = {items};
inline uint8_t arrayMem[0x40];
inline FakeObj objs[256];
inline FakeRoot roots[256];
inline int nObjs = 0, spawns = 0, destroys = 0, nextSerial = 100;
inline void* vtable[0x80];
inline double clockS = 1000.0;
inline int freeze = 0;
inline double player[3] = {1000.0, 2000.0, 300.0};
inline int clsA = 0, clsB = 0, clsC = 0, clsD = 0;
inline int gcClass = 0;    // 0xB1's class: 0 clsA, 1 collected (the lookup finds nothing), 2 loaded again as clsD
inline int purgeFlag = 0;  // != 0: a GC purge is pending
inline double lastScale = 0;
inline bool (*clothFn)() = nullptr;        // the spawned actor's old mesh cloth registers; true = ClothBuildFar held it (else 6 ms)
inline int clothHeld = 0, clothMade = 0;
inline double msA = 0, msB = 0, msC = 0;  // what a SpawnActor of clsA / clsB / clsC takes on the fake clock
inline int broadcasts = 0;
inline uint8_t* broadcastActor = nullptr;
inline uintptr_t broadcastOrder = 0;  // the delegates' addresses in call order, two hex digits each
inline double announced[3] = {};       // the actor's root translation when the listeners are told (aheadindex)
inline void FakeBroadcast(void* delegate, uint8_t* actor)
{
    ++broadcasts;
    broadcastActor = actor;
    if (const FakeRoot* const r = reinterpret_cast<FakeObj*>(actor)->root) memcpy(announced, r->loc, sizeof announced);
    broadcastOrder = broadcastOrder * 16 + (reinterpret_cast<uintptr_t>(delegate) & 0xF);
}

inline uint8_t* fakeWorld = nullptr;
inline void FakeDestroy(uint8_t* a)
{
    FakeObj* const o = reinterpret_cast<FakeObj*>(a);
    ++destroys;
    opf::CreateAheadTestBroadcast(fakeWorld + 3, a);  // OnActorDestroyed
    opf::CreateAheadTestBroadcast(fakeWorld + 4, a);  // OnActorRemovedFromWorld
    o->destroying |= 2;
    items[o->index].obj = nullptr;  // as after the purge
    items[o->index].serial = 0;
}
inline FakeObj* NewObj(void* cls)
{
    FakeObj* const o = &objs[nObjs];
    memset(o, 0, sizeof *o);
    o->vt = vtable;
    o->index = nObjs;
    o->cls = cls;
    items[nObjs] = {o, 0, 0, nextSerial++, 0};
    ++nObjs;
    return o;
}
inline uint8_t* FakeSpawn(uint8_t* world, uint8_t* cls, const uint8_t* xf, const uint8_t*)
{
    ++spawns;
    clockS += (cls == reinterpret_cast<uint8_t*>(&clsA) ? msA : cls == reinterpret_cast<uint8_t*>(&clsB) ? msB
                                                            : cls == reinterpret_cast<uint8_t*>(&clsC) ? msC : 0.0) / 1000.0;
    if (clothFn) {
        if (clothFn()) ++clothHeld;
        else ++clothMade, clockS += 0.006;
    }
    lastScale = reinterpret_cast<const double*>(xf)[8];
    uint8_t* const a = reinterpret_cast<uint8_t*>(NewObj(cls));
    reinterpret_cast<FakeObj*>(a)->creation = 777.0f;   // PostSpawnInitialize: the world's time at the build
    FakeRoot* const root = &roots[reinterpret_cast<FakeObj*>(a)->index];  // PostSpawnInitialize: the root at the spawn transform
    memcpy(root->loc, xf + 4 * 8, sizeof root->loc);
    reinterpret_cast<FakeObj*>(a)->root = root;
    opf::CreateAheadTestBroadcast(world + 1, a);  // OnActorPreSpawnInitialization
    opf::CreateAheadTestBroadcast(world + 2, a);  // OnActorSpawned
    return a;
}
inline void* FakeClassOf(uint32_t base, bool) { return base == 0xB1 ? (gcClass == 0 ? static_cast<void*>(&clsA) : gcClass == 1 ? nullptr : &clsD) : base == 0xB2 ? &clsB : base >= 0xC0 && base < 0xD0 ? &clsC : nullptr; }

// old-engine fakes: a reference (vtable with the scale virtual at +0x200) and a cell with its list
struct FakeRef {
    void** vt;
    uint8_t type; uint8_t pad[7];   // +0x08
    uint32_t id; uint8_t pad2[0x34];  // +0x10
    void* paired;                   // +0x48
    void* base;                     // +0x50
    uint8_t pad3[0x0C];
    float pos[3];                   // +0x64
    float scale;                    // read by the fake virtual
};
static_assert(offsetof(FakeRef, paired) == 0x48 && offsetof(FakeRef, base) == 0x50 && offsetof(FakeRef, pos) == 0x64, "fake reference");
struct FakeForm { void* vt; uint64_t pad; uint32_t id; };
static_assert(offsetof(FakeForm, id) == 0x10, "fake form");
struct FakeNode { FakeRef* ref; FakeNode* next; };
inline void* refVtable[0x80];
inline float FakeScale(const uint8_t* ref) { return reinterpret_cast<const FakeRef*>(ref)->scale; }

inline void Stock(uint8_t* world, uint32_t ref, uint32_t base, void* cls, double scale, const uint8_t* params, uint8_t** out, bool* took)
{
    alignas(16) double xf[12] = {0, 0, 0, 1, 10, 20, 30, 0, scale, scale, scale, 0};
    opf::CreateAheadCreateBegin(ref, base);
    *out = opf::CreateAheadTestSpawnCall(world, static_cast<uint8_t*>(cls), reinterpret_cast<const uint8_t*>(xf), params);
    *took = opf::CreateAheadCreateEnd();
}

inline void CreateAheadSelfTest(const opf::GameModule& game)
{
    using namespace opf;
    CreateAheadSites f{};
    const char* missing = nullptr;
    const bool found = CreateAheadDiscover(game, &f, &missing);
    Check(found, "createahead: the spawner's SpawnActor / FinishSpawning calls, FinishSpawning's head, K2_DestroyActor and its exec thunk, "
                 "the attach's cell walk and Spawn_Paired_Actor's reads found once");
    if (!found) Log("[selftest] createahead: %s not recognised", missing ? missing : "?");
    if (found && game.timeDateStamp == 0xF19077A4u) {
        Check(f.spawnCall == game.base + 0x47A413E && f.spawnFn == game.base + 0x332D0F0 && f.finishFn == game.base + 0x2DBA830 &&
                  f.destroyFn == game.base + 0x2DC21D0 && f.destroyThunk == game.base + 0x2DD4FE0 && f.walk == game.base + 0x66606BF,
              "createahead: the sites are build 19115871's (SpawnActor call, UWorld::SpawnActor, FinishSpawning, K2_DestroyActor, thunk, walk)");
        Check(f.destroySlot == 0x370 && f.spawnedDelegate == 0x398 && f.preSpawnDelegate == 0x3B0,
              "createahead: K2_DestroyActor's vtable slot +0x370, UWorld::OnActorSpawned +0x398, OnActorPreSpawnInitialization +0x3B0");
        Check(f.preSpawnCall == game.base + 0x332E032 && f.spawnedCall == game.base + 0x332E0AB && f.broadcastFn == game.base + 0xDF1F50,
              "createahead: UWorld::SpawnActor's two broadcast calls and their one target are build 19115871's");
        Check(f.destroyedCall == game.base + 0x331DA38 && f.removedCall == game.base + 0x331DCCE && f.destroyedDelegate == 0x3C8 &&
                  f.removedDelegate == 0x410,
              "createahead: UWorld::DestroyActor's two broadcast calls (OnActorDestroyed +0x3C8, OnActorRemovedFromWorld +0x410) are build "
              "19115871's");
        Check(f.creationTimeOff == 0x158 && f.worldTimeOff == 0x6C0,
              "createahead: AActor::CreationTime +0x158 and UWorld::TimeSeconds +0x6C0 (PostSpawnInitialize's store) are build 19115871's");
        Check(f.pawnBox == game.base + 0x4506D7F && f.rootOff == 0x1A0 && f.locOff == 0x280,
              "createahead (aheadindex): the pawn index's read of a pawn's place (exe+0x4506D7F: root +0x1A0, ComponentToWorld "
              "translation +0x280) is build 19115871's");
    }
    {  // the GC purge query on the mapped exe: GcPassAfterBusy's discovery result, not a fake left by another test (review rev-aheadgc SF1)
        uint8_t* const q = FindIncrementalPurgePending(game);
        uint32_t r[7] = {}, off[3] = {};
        const bool disc = GcPassAfterBusyTestDiscover(game, r, off);
        Check(q != nullptr && disc && q == game.base + r[2],
              "createahead: UE's IsIncrementalPurgePending found on the mapped exe (the GC purge query; crash1118)");
        if (game.timeDateStamp == 0xF19077A4u)
            Check(q == game.base + 0x102F9D0, "createahead: IsIncrementalPurgePending is build 19115871's (exe+0x102F9D0)");
    }
    if (found)
        Check(f.destroyedDelegate == f.spawnedDelegate + 0x30 && f.removedDelegate == f.spawnedDelegate + 0x78 && f.creationTimeOff &&
                  f.worldTimeOff,
              "createahead: DestroyActor's delegates follow OnActorSpawned as in UE 5.3's UWorld; the CreationTime store is read");

    // the parameter compare
    alignas(16) uint8_t tmpl[0x80] = {}, p[0x80] = {};
    tmpl[0x30] = 1; tmpl[0x31] = 1; tmpl[0x32] = 0x04; tmpl[0x33] = 0; tmpl[0x34] = 0x08;
    memcpy(p, tmpl, sizeof p);
    bool ok = CreateAheadTestParams(tmpl, p) == 0;
    p[0x32] = 0xE4;  // the padding bits above the five flags are not compared
    ok = ok && CreateAheadTestParams(tmpl, p) == 0;
    static const int kFields[] = {0x00, 0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x31, 0x33, 0x34, 0x40};
    for (int o : kFields) {
        memcpy(p, tmpl, sizeof p);
        p[o] ^= 2;
        ok = ok && CreateAheadTestParams(tmpl, p) != 0;
    }
    for (int bit = 0; bit < 5; ++bit) {
        memcpy(p, tmpl, sizeof p);
        p[0x32] ^= static_cast<uint8_t>(1 << bit);
        ok = ok && CreateAheadTestParams(tmpl, p) == 0x33;
    }
    Check(ok, "createahead: parameters compare field by field (name, template, owner, instigator, level, parent, collision, scale "
              "method, the five flags, name mode, object flags, no pre-spawn function: its callable)");
    {   // padfix (S-005, our bug): +0x38 and +0x48 are alignment padding that the game never writes (leftovers of the stack); an
        // unbound function's storage (+0x50 on) is not looked at either
        alignas(16) uint8_t a[0x80], b[0x80];
        memcpy(a, tmpl, sizeof a);
        memset(a + 0x38, 0xCD, 8);
        memset(a + 0x48, 0xCD, 8);
        memcpy(b, tmpl, sizeof b);
        memset(b + 0x38, 0x5A, 8);
        memset(b + 0x48, 0x5A, 0x38);
        Check(CreateAheadTestParams(a, tmpl) == 0 && CreateAheadTestParams(tmpl, a) == 0 && CreateAheadTestParams(a, b) == 0 &&
                  CreateAheadTestParams(b, a) == 0,
              "createahead (padfix): leftovers in the parameters' alignment padding neither refuse nor tell two sets apart");
        b[0x40] = 1;  // a bound pre-spawn function
        Check(CreateAheadTestParams(b, b) == -1 && CreateAheadTestParams(a, b) == 0x41,
              "createahead (padfix): a bound pre-spawn function (callable at +0x40) is still refused");
    }
    if (game.timeDateStamp == 0xF19077A4u) {
        // UWorld::SpawnActor's one test of the pre-spawn function: mov r14,[rdi+40h]; test r14,r14; je; mov rax,[rdi+50h];
        // lea rcx,[rdi+60h]
        static const uint8_t kRead[] = {0x4C, 0x8B, 0x77, 0x40, 0x4D, 0x85, 0xF6, 0x74, 0x25, 0x48, 0x8B, 0x47, 0x50, 0x48, 0x8D, 0x4F, 0x60};
        // the constructor, whole: writes +0x00..+0x37, +0x40 and +0x50, not +0x38 or +0x48
        static const uint8_t kCtor[] = {0x33, 0xC0, 0x48, 0x89, 0x01, 0x80, 0x61, 0x32, 0xE0, 0x48, 0x89, 0x41, 0x08, 0x48, 0x89,
                                        0x41, 0x10, 0x48, 0x89, 0x41, 0x18, 0x48, 0x89, 0x41, 0x20, 0x48, 0x89, 0x41, 0x28, 0x88,
                                        0x41, 0x33, 0x48, 0x89, 0x41, 0x40, 0x48, 0x89, 0x41, 0x50, 0x48, 0x8B, 0xC1, 0x66, 0xC7,
                                        0x41, 0x30, 0x00, 0x01, 0xC7, 0x41, 0x34, 0x08, 0x00, 0x00, 0x00, 0xC3};
        Check(memcmp(game.base + 0x332DF77, kRead, sizeof kRead) == 0 && memcmp(game.base + 0x384E8B0, kCtor, sizeof kCtor) == 0,
              "createahead (padfix): build 19115871's SpawnActor reads the pre-spawn callable at +0x40, and the parameters' constructor "
              "leaves +0x38 and +0x48 unwritten");
    }
    memcpy(p, tmpl, sizeof p);
    p[0x10] = 1;  // an owner
    alignas(16) uint8_t notDeferred[0x80] = {};
    notDeferred[0x30] = 1;
    Check(CreateAheadTestParams(p, p) == -1 && CreateAheadTestParams(notDeferred, notDeferred) == -1,
          "createahead: a parameter set with an owner, or not deferred, is never copied");

    // the scale rule
    const double s103 = static_cast<double>(1.03f), s09 = static_cast<double>(0.9f);
    const double exact1[3] = {1.0, 1.0, 1.0}, exact103[3] = {s103, s103, s103}, ulp[3] = {s103, std::nextafter(s103, 2.0), s103},
                 nonUni[3] = {1.0, 1.0, 1.03}, r09[3] = {s09, s09, s09};
    Check(CreateAheadTestScale(exact1, 1.0) && CreateAheadTestScale(exact103, s103), "createahead: a requested scale equal to the build scale is adoptable");
    Check(!CreateAheadTestScale(ulp, s103) && !CreateAheadTestScale(nonUni, 1.0) && !CreateAheadTestScale(exact1, s103),
          "createahead: one unit in the last place off, or a non-uniform scale, is not");
    Check(s09 * (1.0 / s09) != 1.0 && !CreateAheadTestScale(r09, s09),
          "createahead: a scale whose reciprocal does not multiply back to exactly 1 is not adopted (UE's re-place would not be exact)");

    // the flow with fakes; every create below comes with leftovers in the padding, as the game's do (padfix)
    memset(tmpl + 0x38, 0xCD, 8);
    memset(tmpl + 0x48, 0xCD, 8);
    memset(arrayMem, 0, sizeof arrayMem);
    void* const chunks = chunkTable;
    memcpy(arrayMem + 0x10, &chunks, 8);
    const int32_t num = 256;
    memcpy(arrayMem + 0x24, &num, 4);
    for (void*& v : vtable) v = nullptr;
    vtable[5] = reinterpret_cast<void*>(&FakeDestroy);
    for (void*& v : refVtable) v = nullptr;
    refVtable[0x200 / 8] = reinterpret_cast<void*>(&FakeScale);
    nObjs = spawns = destroys = 0;
    clockS = 1000.0;
    freeze = 0;
    broadcasts = 0;
    broadcastOrder = 0;
    gcClass = purgeFlag = 0;
    const CreateAheadFakes fakes{&FakeSpawn, &FakeClassOf, arrayMem, 5, &clockS, &freeze, player, &FakeBroadcast, 0x18, 0x20, &purgeFlag, 0x1A0, 0x280};
    CreateAheadTestSetup(&fakes);
    uint8_t* const world = reinterpret_cast<uint8_t*>(NewObj(nullptr));
    fakeWorld = world;
    reinterpret_cast<FakeObj*>(world)->time = 1234.5;
    uint8_t* got = nullptr;
    bool took = false;

    // nothing is built before a stock character create gave the parameters and the world
    static FakeForm formB1{nullptr, 0, 0xB1}, formItem{nullptr, 0, 0x77};
    static FakeRef r1{}, r2{}, r3{}, r4{}, r5{};
    r1 = {}; r2 = {}; r3 = {}; r4 = {}; r5 = {};
    r1.vt = r2.vt = r3.vt = r4.vt = r5.vt = refVtable;
    r1.type = 0x32; r1.id = 0x1001; r1.base = &formB1; r1.pos[0] = 4096; r1.pos[1] = -8192; r1.pos[2] = 100; r1.scale = 1.0f;
    r2.type = 0x33; r2.id = 0x1002; r2.base = &formB1; r2.scale = 1.03f;
    r3.type = 0x20; r3.id = 0x1003; r3.base = &formItem; r3.scale = 1.0f;          // an item: never noted
    r4.type = 0x32; r4.id = 0x1004; r4.base = &formB1; r4.scale = 1.0f; r4.paired = &r4;  // has its actor already
    r5.type = 0x32; r5.id = 0xFF000009; r5.base = &formB1; r5.scale = 1.0f;        // a run-time reference: spares only
    static FakeNode n5{&r5, nullptr}, n4{&r4, &n5}, n3{&r3, &n4}, n2{&r2, &n3};
    alignas(8) static uint8_t cell[0x100];
    memset(cell, 0, sizeof cell);
    FakeNode head{&r1, &n2};
    memcpy(cell + 0xB8, &head, sizeof head);
    CreateAheadCell(cell);
    CreateAheadFrame(8000, false, false);
    auto c = CreateAheadTestRead();
    Check(c.queued == 2 && c.built == 0 && spawns == 0, "createahead: the cell walk notes character references without an actor only; "
                                                          "nothing is built before a stock create gave the spawner's parameters");
    Stock(world, 0x900, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    Check(spawns == 1 && !took && got, "createahead: a create with nothing held runs the game's SpawnActor");
    Check(broadcasts == 2 && broadcastActor == got && CreateAheadTestRead().heldBack == 0,
          "createahead: a stock SpawnActor's broadcasts pass the hook unchanged");

    // one build per frame, only after slack, only while pacing holds nothing
    CreateAheadFrame(1000, false, false);
    const int b0 = CreateAheadTestRead().built;
    CreateAheadFrame(8000, true, false);
    const int b1 = CreateAheadTestRead().built;
    CreateAheadFrame(8000, false, false);
    const int b2 = CreateAheadTestRead().built;
    const double sc1 = lastScale;
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(b0 == 0 && b1 == 0 && b2 == 1 && c.built == 2 && c.held == 2 && spawns == 3,
          "createahead: no build after a frame without slack or while pacing holds a unit; then one per frame");
    Check(sc1 == 1.0 && lastScale == s103, "createahead: each is built at the scale its reference gives (the create command's own)");
    Check(broadcasts == 2 && c.heldBack == 4, "createahead: a build's two SpawnActor broadcasts are held back (nobody is told of it)");
    broadcasts = 0;
    broadcastOrder = 0;

    // adoption: exact class, parameters and scale only
    const int sp0 = spawns;
    memset(tmpl + 0x38, 0x5A, 8);  // other leftovers than at the create the parameters were taken from
    Stock(world, 0x1001, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    Check(took && spawns == sp0 && got == reinterpret_cast<uint8_t*>(&objs[2]) && destroys == 0,
          "createahead: the create of a reference with a held actor takes it (no SpawnActor)");
    Check(broadcasts == 2 && broadcastActor == got &&
              broadcastOrder == (((reinterpret_cast<uintptr_t>(world) + 1) & 0xF) * 16 + ((reinterpret_cast<uintptr_t>(world) + 2) & 0xF)),
          "createahead: at the adoption the two spawn broadcasts held back at the build are made for the actor, pre-spawn first; none before");
    Check(reinterpret_cast<FakeObj*>(got)->creation == 1234.5f,
          "createahead: the adopted actor's CreationTime is the world's time at the adoption (its age as stock), not the build's");
    {
        constexpr double k = 100.0 / 70.0;
        const double* const at = reinterpret_cast<FakeObj*>(got)->root->loc;
        Check(announced[0] == 10.0 && announced[1] == 20.0 && announced[2] == 30.0,
              "createahead (aheadindex): at the adoption's broadcasts the actor stands at the requested translation, as the stock "
              "SpawnActor's would (the pawn index files it there)");
        Check(at[0] == 4096.0 * k && at[1] == 8192.0 * k && at[2] == 100.0 * k - 50000.0,
              "createahead (aheadindex): after them its root is back at the park translation (FinishSpawning's re-place reads it)");
    }
    const double offScale = std::nextafter(s103, 2.0);
    Stock(world, 0x1002, 0xB1, &clsA, offScale, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(!took && spawns == sp0 + 1 && destroys == 1 && c.rejScale == 1 && c.held == 0,
          "createahead: a requested scale one unit in the last place off: the held actor is destroyed, the game's SpawnActor runs");

    // spares for run-time references: up to 3 per base form in use, built one per frame, adopted by class + scale
    Stock(world, 0xFF000001, 0xB2, &clsB, 1.0, tmpl, &got, &took);
    for (int i = 0; i < 6; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const int sp1 = spawns;
    Check(c.held == 3 && c.built == 5, "createahead: three spares for a base form the game created, no more");
    Stock(world, 0xFF000002, 0xB2, &clsB, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(took && spawns == sp1 && c.spareAdopted == 1 && c.held == 2, "createahead: a run-time reference of that base form takes a spare");
    Stock(world, 0xFF000003, 0xB2, &clsA, 1.0, tmpl, &got, &took);  // another class asked for the same base form
    Check(!took, "createahead: a spare of another class is not taken");
    // the cap: five more base forms in use would want 15 spares
    for (uint32_t b = 0xC0; b < 0xC5; ++b) Stock(world, 0xFF000010 + b, b, &clsC, 1.0, tmpl, &got, &took);
    for (int i = 0; i < 30; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(c.held == 8, "createahead: spares are only built while fewer than 8 actors are held (room for references; 12 at most)");

    // a menu / loading screen: everything held is destroyed with the game's own destroy
    const int d0 = destroys;
    freeze = 1;
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(c.held == 0 && destroys == d0 + 8, "createahead: a menu or loading screen destroys every held actor");
    freeze = 0;
    CreateAheadFrame(8000, false, false);
    Check(CreateAheadTestRead().built == c.built, "createahead: after it nothing is built until the next stock create gave the world again");

    // an actor the engine took away is forgotten, never touched; a finished one is not ours
    Stock(world, 0x901, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    static FakeRef r6{}, r7{}, r8{};
    r6 = {}; r7 = {}; r8 = {};
    r6.vt = r7.vt = r8.vt = refVtable;
    r6.type = r7.type = r8.type = 0x32;
    r6.id = 0x1006; r7.id = 0x1007; r8.id = 0x1008;
    r6.base = r7.base = r8.base = &formB1;
    r6.scale = r7.scale = r8.scale = 1.0f;
    static FakeNode m8{&r8, nullptr}, m7{&r7, &m8};
    FakeNode head2{&r6, &m7};
    memcpy(cell + 0xB8, &head2, sizeof head2);
    CreateAheadCell(cell);
    // (the spares of base forms still in use come back too: let every build happen)
    for (int i = 0; i < 20; ++i) CreateAheadFrame(8000, false, false);
    int i6 = -1, i7 = -1;
    {
        // the three references were built first (oldest noted first): the first three spawns after the stock create
        const int first = nObjs - CreateAheadTestRead().held;
        i6 = first; i7 = first + 1;
    }
    const int d1 = destroys;
    items[i6].obj = nullptr;                 // purged by the engine
    items[i7].serial += 1;                   // its slot reused by another object
    const int sp2 = spawns;
    Stock(world, 0x1006, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    const bool t6 = took;
    Stock(world, 0x1007, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    const bool t7 = took;
    objs[i7 + 1].finished |= 1;              // somebody finished the third
    Stock(world, 0x1008, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(!t6 && !t7 && !took && spawns == sp2 + 3 && destroys == d1 && c.gone == 3,
          "createahead: a held actor whose slot is empty, reused or that somebody finished is not taken and not destroyed (weak handle)");

    // no create came: destroyed after the hold time and not noted again at once
    static FakeRef r9{};
    r9 = {};
    r9.vt = refVtable; r9.type = 0x32; r9.id = 0x1009; r9.base = &formB1; r9.scale = 1.0f;
    FakeNode head3{&r9, nullptr};
    memcpy(cell + 0xB8, &head3, sizeof head3);
    // make room: the spares' base forms are forgotten after 90 s
    clockS += 91.0;
    const int hs0 = CreateAheadTestRead().held, ds0 = destroys;
    CreateAheadFrame(1000, false, false);  // no slack: no timeout destroy
    const int ds1 = destroys;
    CreateAheadFrame(8000, true, false);   // pacing busy: none either
    const int ds2 = destroys;
    CreateAheadFrame(8000, false, false);  // slack: exactly one
    const int ds3 = destroys;
    for (int i = 0; i < 16; ++i) CreateAheadFrame(8000, false, false);
    Check(hs0 > 1 && ds1 == ds0 && ds2 == ds0 && ds3 == ds0 + 1 && destroys == ds0 + hs0,
          "createahead: timed-out actors are destroyed one per frame, only after a frame with slack while pacing holds nothing");
    Stock(world, 0x902, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    Check(CreateAheadTestRead().held == 0, "createahead: spares of a base form not created for 90 s are destroyed");
    CreateAheadCell(cell);
    CreateAheadFrame(8000, false, false);
    const int h1 = CreateAheadTestRead().held;
    clockS += 21.0;
    const int d2 = destroys;
    CreateAheadFrame(8000, false, false);
    const int q1 = CreateAheadTestRead().queued;
    CreateAheadCell(cell);
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(h1 == 1 && destroys == d2 + 1 && c.held == 0 && c.queued == q1,
          "createahead: an actor whose create has not come after 20 s is destroyed; its reference is not noted again for two minutes");

    // a save, a pending fast travel, the key off
    static FakeRef ra{}, rb{}, rc{};
    ra = {}; rb = {}; rc = {};
    ra.vt = rb.vt = rc.vt = refVtable;
    ra.type = rb.type = rc.type = 0x32;
    ra.id = 0x100A; rb.id = 0x100B; rc.id = 0x100C;
    ra.base = rb.base = rc.base = &formB1;
    ra.scale = rb.scale = rc.scale = 1.0f;
    const auto one = [&](FakeRef* r) {
        FakeNode h{r, nullptr};
        memcpy(cell + 0xB8, &h, sizeof h);
        CreateAheadCell(cell);
        CreateAheadFrame(8000, false, false);
        return CreateAheadTestRead().held;
    };
    for (int i = 0; i < 4; ++i) CreateAheadFrame(8000, false, false);  // the clock's jump of 21 s was a frame without room (S-005)
    const int ha = one(&ra);
    const int d3 = destroys;
    CreateAheadDropAll(0);
    const bool saveOk = ha == 1 && destroys == d3 + 1 && CreateAheadTestRead().held == 0;
    const int hb = one(&rb);
    CreateAheadFrame(8000, false, true);
    const bool travelOk = hb == 1 && destroys == d3 + 2 && CreateAheadTestRead().held == 0;
    Stock(world, 0x903, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    const int hc = one(&rc);
    SetCreateAhead(0, 4);
    CreateAheadFrame(8000, false, false);
    const bool offOk = hc == 1 && destroys == d3 + 3 && CreateAheadTestRead().held == 0;
    Check(saveOk && travelOk && offOk, "createahead: a save, a pending fast travel and switching the key off each destroy every held actor");
    c = CreateAheadTestRead();
    Check(c.destroyQuiet == 2 * destroys && destroys > 0,
          "createahead: destroying an actor built ahead and never adopted makes neither OnActorDestroyed nor OnActorRemovedFromWorld");
    SetCreateAhead(1, 4);
    const bool onAgain = CreateAheadTestRead().mode == 1;
    CreateAheadTestFault();
    SetCreateAhead(1, 4);
    Check(onAgain && CreateAheadTestRead().mode == 0, "createahead: after a build's fault the ini's re-read cannot switch the key back on");

    // CreateAheadPool (aheadwide): a larger pool, and idle spares of other base forms make room for a base form in use
    CreateAheadTestSetup(&fakes);
    SetCreateAheadPool(24);
    clockS = 5000.0;
    for (uint32_t b = 0xC0; b < 0xC7; ++b) Stock(world, 0xFF000100 + b, b, &clsC, 1.0, tmpl, &got, &took);  // 7 forms want 21
    for (int i = 0; i < 40; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(c.held == 20 && c.idleEvicted == 0, "createahead pool 24: spares are built while fewer than 20 actors are held");
    clockS += 10.0;
    Stock(world, 0xFF000200, 0xC8, &clsC, 1.0, tmpl, &got, &took);  // a new form; the others idle 10 s: nothing makes room
    for (int i = 0; i < 10; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const bool notYet = c.held == 20 && c.idleEvicted == 0;
    clockS += 15.0;                                                  // the first 7 forms idle 25 s, 0xC8 15 s
    Stock(world, 0xFF000201, 0xC7, &clsC, 1.0, tmpl, &got, &took);   // another new form
    const int dE0 = destroys, sE0 = spawns;
    for (int i = 0; i < 3; ++i) CreateAheadFrame(1000, false, false);  // no slack: nothing (the first is the clock's jump of 15 s:
                                                                     // 4 frames without room, S-005)
    CreateAheadFrame(8000, true, false);                             // pacing busy: nothing
    const bool quiet = destroys == dE0 && spawns == sE0;
    CreateAheadFrame(8000, false, false);                            // slack: one destroy, no build in the same frame
    const bool oneWork = destroys == dE0 + 1 && spawns == sE0;
    CreateAheadFrame(8000, false, false);                            // the next slack frame: the spare for 0xC7
    const bool thenBuild = destroys == dE0 + 1 && spawns == sE0 + 1;
    for (int i = 0; i < 30; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(notYet && quiet && oneWork && thenBuild && c.held == 20 && c.idleEvicted == 6,
          "createahead pool 24: a spare of a form idle 20 s (and longer than the one that wants room) makes room, one destroy per slack "
          "frame, the build in a later frame; forms idle less than 20 s keep theirs");
    // 0xC7 and 0xC8 now hold three each; the 0xC7 spares go to 0xFF references of 0xC7
    Stock(world, 0xFF000202, 0xC7, &clsC, 1.0, tmpl, &got, &took);
    Check(took, "createahead pool 24: a run-time reference takes the spare built after the eviction");
    // a base form whose class is not resident: its spare cannot be built, so nothing is destroyed for it (review rev-pool SF3)
    for (int i = 0; i < 5; ++i) CreateAheadFrame(8000, false, false);  // the adopted spare's form gets its spare back
    const int dS0 = destroys, eS0 = CreateAheadTestRead().idleEvicted, hS0 = CreateAheadTestRead().held;
    Stock(world, 0xFF000204, 0xD0, &clsC, 1.0, tmpl, &got, &took);
    for (int i = 0; i < 10; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(hS0 == 20 && destroys == dS0 && c.idleEvicted == eS0 && c.held == 20,
          "createahead pool 24: no spare is destroyed for a base form whose class is not resident");
    // back to 0 (live): the pool shrinks to 12 one spare per slack frame, no idle eviction any more
    SetCreateAheadPool(0);
    for (int i = 0; i < 20; ++i) CreateAheadFrame(8000, false, false);
    const int e0 = CreateAheadTestRead().idleEvicted;
    clockS += 30.0;
    Stock(world, 0xFF000203, 0xC9, &clsC, 1.0, tmpl, &got, &took);
    for (int i = 0; i < 10; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(c.held == 12 && c.idleEvicted == e0, "createahead pool 0 (live): back to 12 held, idle spares are not evicted");
    SetCreateAheadPool(0);

    // CreateAheadLevelled (rollahead): the game's levelled spawns already made (run-time references, ids FF......) found in a
    // cell ahead are built as references and taken by their own create; another base form, or a create before the build,
    // lets the entry go and the spares apply as before; with 0 they are not noted
    CreateAheadTestSetup(&fakes);
    clockS = 9000.0;
    Stock(world, 0x910, 0xB1, &clsA, 1.0, tmpl, &got, &took);  // a stock create gives the world and the parameters
    static FakeForm formC1{nullptr, 0, 0xC1};
    static FakeRef lv1{}, lv2{}, lv3{}, lv4{};
    lv1 = {}; lv2 = {}; lv3 = {}; lv4 = {};
    lv1.vt = lv2.vt = lv3.vt = lv4.vt = refVtable;
    lv1.type = lv3.type = lv4.type = 0x32; lv2.type = 0x33;
    lv1.id = 0xFF000301; lv2.id = 0xFF000302; lv3.id = 0xFF000303; lv4.id = 0xFF000304;
    lv1.base = lv3.base = lv4.base = &formB1; lv2.base = &formC1;
    lv1.scale = lv2.scale = lv3.scale = lv4.scale = 1.0f;
    static FakeNode lk3{&lv3, nullptr}, lk2{&lv2, &lk3};
    FakeNode headL{&lv1, &lk2};
    memcpy(cell + 0xB8, &headL, sizeof headL);
    CreateAheadCell(cell);
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const bool offNone = c.queued == 0 && c.runtimeNoted == 0 && c.held == 0;
    SetCreateAheadLevelled(1);
    CreateAheadCell(cell);
    for (int i = 0; i < 4; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(offNone && c.queued == 3 && c.runtimeNoted == 3 && c.built == 3 && c.held == 3,
          "createahead levelled: with 0 a cell's run-time references are not noted; with 1 they are noted and built one per frame");
    const int spL0 = spawns;
    Stock(world, 0xFF000301, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(took && spawns == spL0 && c.runtimeTook == 1 && c.spareAdopted == 0 && c.held == 2,
          "createahead levelled: a run-time reference's create takes the actor built for that very reference");
    const int dL0 = destroys;
    Stock(world, 0xFF000302, 0xC2, &clsC, 1.0, tmpl, &got, &took);  // the same id and class, another base form
    c = CreateAheadTestRead();
    Check(!took && spawns == spL0 + 1 && destroys == dL0 + 1 && c.rejBase == 1 && c.held == 1,
          "createahead levelled: a create of another base form under that id does not take it (destroyed, the game's SpawnActor runs)");
    // spares of 0xC2 and 0xB1 (run-time references of both were created): three each in the next six slack frames
    for (int i = 0; i < 6; ++i) CreateAheadFrame(8000, false, false);
    const int spareHeld = CreateAheadTestRead().held;
    FakeNode headL2{&lv4, nullptr};
    memcpy(cell + 0xB8, &headL2, sizeof headL2);
    CreateAheadCell(cell);
    CreateAheadFrame(1000, false, false);  // noted, no slack: not built
    const int spL1 = spawns;
    Stock(world, 0xFF000304, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(spareHeld == 7 && took && spawns == spL1 && c.runtimeLate == 1 && c.spareAdopted == 1 && c.runtimeTook == 1,
          "createahead levelled: a create before its reference's build lets the entry go and takes a spare of its base form as before");
    SetCreateAheadLevelled(0);
    const int nL = CreateAheadTestRead().runtimeNoted;
    CreateAheadCell(cell);
    CreateAheadFrame(8000, false, false);
    Check(CreateAheadTestRead().runtimeNoted == nL, "createahead levelled 0 (live): run-time references are no longer noted");

    // CreateAheadLevelled review fixes (rev-levelled S1 S2 S3 N6): each case from a fresh state, three spares of 0xB1 held
    static FakeForm fC3{nullptr, 0, 0xC3}, fC5{nullptr, 0, 0xC5}, fC6{nullptr, 0, 0xC6}, fC7{nullptr, 0, 0xC7}, fC8{nullptr, 0, 0xC8},
        fC9{nullptr, 0, 0xC9}, fCB{nullptr, 0, 0xCB}, fCC{nullptr, 0, 0xCC};
    static FakeRef rf{};
    const auto fresh = [&] {
        CreateAheadTestSetup(&fakes);
        clockS = 9500.0;
        Stock(world, 0x920, 0xB1, &clsA, 1.0, tmpl, &got, &took);  // the world, the parameters, 0xB1 in use
        SetCreateAheadLevelled(1);
        for (int i = 0; i < 6; ++i) CreateAheadFrame(8000, false, false);  // its three spares
    };
    const auto note = [&](uint32_t id, FakeForm& form, float scale) {
        rf = {};
        rf.vt = refVtable;
        rf.type = 0x32;
        rf.id = id;
        rf.base = &form;
        rf.scale = scale;
        FakeNode h{&rf, nullptr};
        memcpy(cell + 0xB8, &h, sizeof h);
        CreateAheadCell(cell);
    };
    // S2: a held run-time entry that fails the scale check does not block the spare of the create's scale
    fresh();
    Stock(world, 0xFF000500, 0xC3, &clsC, 1.25, tmpl, &got, &took);  // 0xC3 in use at scale 1.25: its spares are built at 1.25
    for (int i = 0; i < 6; ++i) CreateAheadFrame(8000, false, false);
    note(0xFF000401, fC3, 1.0f);                                      // the reference as the walk saw it: 1.0
    for (int i = 0; i < 3; ++i) CreateAheadFrame(8000, false, false);
    const int sS2 = spawns, dS2 = destroys, sa0 = CreateAheadTestRead().spareAdopted;
    Stock(world, 0xFF000401, 0xC3, &clsC, 1.25, tmpl, &got, &took);  // the create asks for 1.25
    c = CreateAheadTestRead();
    Check(took && spawns == sS2 && destroys == dS2 + 1 && c.spareAdopted == sa0 + 1 && c.runtimeTook == 0,
          "createahead levelled: a run-time reference built at another scale than its create asks for is destroyed and the create takes a "
          "spare of its base form and scale, as with the key at 0");
    // S1 (a): switched off live before the build: an entry noted, not built, is not built after the switch
    fresh();
    note(0xFF000402, fC5, 1.0f);
    CreateAheadFrame(1000, false, false);  // noted, no slack
    SetCreateAheadLevelled(0);
    const int sS1 = spawns, hS1 = CreateAheadTestRead().held;
    for (int i = 0; i < 4; ++i) CreateAheadFrame(8000, false, false);
    Check(spawns == sS1 && CreateAheadTestRead().held == hS1,
          "createahead levelled 1 -> 0 (live): a noted run-time reference that was not built yet is not built any more");
    // S1 (b) + S3: switched off live after the build: not adopted, destroyed in a slack frame, counted under key off
    fresh();
    const int hB0 = CreateAheadTestRead().held;
    note(0xFF000403, fC6, 1.0f);
    for (int i = 0; i < 3; ++i) CreateAheadFrame(8000, false, false);
    const bool built6 = CreateAheadTestRead().held == hB0 + 1;
    SetCreateAheadLevelled(0);
    const int sB = spawns, dB = destroys;
    Stock(world, 0xFF000403, 0xC6, &clsC, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    const bool notTaken = !took && spawns == sB + 1 && destroys == dB && c.runtimeTook == 0;
    CreateAheadFrame(1000, false, false);  // no slack: nothing destroyed
    const bool waits = destroys == dB;
    CreateAheadFrame(8000, false, false);  // slack: its one destroy
    c = CreateAheadTestRead();
    Check(built6 && notTaken && waits && destroys == dB + 1 && c.dropOff == 1,
          "createahead levelled 1 -> 0 (live): a built run-time reference is not adopted, and is destroyed in a slack frame");
    // S3: noted references whose create never came: counted apart (all, and of them the built)
    fresh();
    note(0xFF000404, fC7, 1.0f);
    CreateAheadFrame(8000, false, false);  // builds it
    note(0xFF000405, fC8, 1.0f);
    CreateAheadFrame(1000, false, false);  // noted, no slack: not built
    clockS += 30.0;
    for (int i = 0; i < 4; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(c.runtimeNever == 2 && c.runtimeNeverBuilt == 1,
          "createahead levelled: run-time references noted ahead whose create never came are counted apart from placed references' timeouts");
    // N6: a held run-time actor that is gone at its create: the spares apply
    fresh();
    note(0xFF000406, fC9, 1.0f);
    for (int i = 0; i < 3; ++i) CreateAheadFrame(8000, false, false);
    items[nObjs - 1].obj = nullptr;  // purged by the engine
    const int sG = spawns, g0 = CreateAheadTestRead().gone;
    Stock(world, 0xFF000406, 0xC9, &clsC, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(!took && spawns == sG + 1 && c.gone == g0 + 1 && c.runtimeTook == 0,
          "createahead levelled: a held run-time actor that is gone at its create is forgotten and the game's SpawnActor runs");
    // N6: another base form under the run-time id: that entry is destroyed and a held spare of the create's base form is taken
    fresh();
    Stock(world, 0xFF000501, 0xCB, &clsC, 1.0, tmpl, &got, &took);  // 0xCB in use
    for (int i = 0; i < 6; ++i) CreateAheadFrame(8000, false, false);
    note(0xFF000407, fCC, 1.0f);
    for (int i = 0; i < 3; ++i) CreateAheadFrame(8000, false, false);
    const int sM = spawns, dM = destroys, saM = CreateAheadTestRead().spareAdopted, rbM = CreateAheadTestRead().rejBase;
    Stock(world, 0xFF000407, 0xCB, &clsC, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(took && spawns == sM && destroys == dM + 1 && c.rejBase == rbM + 1 && c.spareAdopted == saM + 1,
          "createahead levelled: a run-time id built for another base form is destroyed and the create takes a held spare of its own base form");

    // crash1118: never built from a class the garbage collector is taking away
    // (a) a purge pending: no spare and no reference is built, nothing is destroyed for room; after it, as before
    CreateAheadTestSetup(&fakes);
    clockS = 9600.0;
    gcClass = purgeFlag = 0;
    Stock(world, 0x930, 0xB1, &clsA, 1.0, tmpl, &got, &took);  // the world, the parameters, 0xB1 in use
    purgeFlag = 1;
    const int sQ0 = spawns, dQ0 = destroys;
    for (int i = 0; i < 4; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const bool noSpare = spawns == sQ0 && destroys == dQ0 && c.purgeWait == 4 && c.held == 0;
    note(0x1301, formB1, 1.0f);
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(noSpare && spawns == sQ0 && c.purgeWait == 5, "createahead: while a GC purge is pending nothing is built (spares, references)");
    purgeFlag = 0;
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(spawns == sQ0 + 1 && c.held == 1 && objs[nObjs - 1].cls == &clsA && c.classRenewed == 0 && c.classLost == 0,
          "createahead: after the purge the reference is built with its class (the build frame's lookup gives the same one)");
    // (b) the class noted with a reference is collected before its build: the build frame's lookup finds nothing, nothing is built,
    // the reference asks for its class again and is built with the class loaded anew
    note(0x1302, formB1, 1.0f);
    CreateAheadFrame(1000, false, false);  // noted, its class looked up (clsA), no slack: not built
    gcClass = 1;                           // collected: the lookup finds nothing (as ResolveObject skips unreachable objects)
    const int sQ1 = spawns;
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(spawns == sQ1 && c.classLost == 1, "createahead: a reference whose class is no longer found in the build frame is not built");
    gcClass = 2;                           // loaded again, another object
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const bool builtD = spawns == sQ1 + 1 && objs[nObjs - 1].cls == &clsD;
    Stock(world, 0x1302, 0xB1, &clsD, 1.0, tmpl, &got, &took);
    Check(builtD && took && got == reinterpret_cast<uint8_t*>(&objs[nObjs - 1]),
          "createahead: it asks for its class again and is built with the class the lookup gives now; its create takes it");
    // (c) the class changed between note and build (collected and loaded again): built with the current one, never the noted one
    gcClass = 0;
    note(0x1303, formB1, 1.0f);
    CreateAheadFrame(1000, false, false);  // noted with clsA, not built
    gcClass = 2;
    const int sQ2 = spawns;
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(spawns == sQ2 + 1 && objs[nObjs - 1].cls == &clsD && c.classRenewed == 1,
          "createahead: a reference whose class is another object in the build frame is built with that one, not the one noted");
    // (d) the pool full and a purge pending: the destroy that makes room for a reference waits too (review rev-aheadgc N4)
    CreateAheadTestSetup(&fakes);
    clockS = 9700.0;
    gcClass = purgeFlag = 0;
    Stock(world, 0xFF000940, 0xB1, &clsA, 1.0, tmpl, &got, &took);  // three base forms in use (run-time creates): spares fill 8 of 12
    Stock(world, 0xFF000941, 0xB2, &clsB, 1.0, tmpl, &got, &took);
    Stock(world, 0xFF000942, 0xC0, &clsC, 1.0, tmpl, &got, &took);
    for (int i = 0; i < 12; ++i) CreateAheadFrame(8000, false, false);
    const int spF = CreateAheadTestRead().held;
    for (uint32_t id = 0x1311; id < 0x1315; ++id) {              // four references built: the pool holds 12
        note(id, formB1, 1.0f);
        CreateAheadFrame(8000, false, false);
    }
    const int hF = CreateAheadTestRead().held;
    note(0x1315, formB1, 1.0f);                                  // a fifth reference wants room
    purgeFlag = 1;
    const int sF = spawns, dF = destroys, wF = CreateAheadTestRead().purgeWait;
    for (int i = 0; i < 3; ++i) CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    const bool held12 = spF == 8 && hF == 12 && spawns == sF && destroys == dF && c.held == 12 && c.purgeWait == wF + 3;
    const int dbgHeld = c.held, dbgWait = c.purgeWait - wF, dbgS = spawns - sF, dbgD = destroys - dF;
    purgeFlag = 0;
    CreateAheadFrame(8000, false, false);                        // after the purge: the room destroy (one piece of work)
    const bool room = destroys == dF + 1 && spawns == sF;
    CreateAheadFrame(8000, false, false);                        // then the build
    c = CreateAheadTestRead();
    Check(held12 && room && spawns == sF + 1 && c.held == 12 && nObjs < 256,
          "createahead: with the pool full and a GC purge pending nothing is destroyed for room either; after it, the oldest spare makes "
          "room and the reference is built");
    if (!(held12 && room)) printf("    pool-full case: spares %d, then %d held; pending: held %d, waits %d, spawns %d, destroys %d; after: spawns %d, destroys %d, held %d, objects %d\n",
                                  spF, hF, dbgHeld, dbgWait, dbgS, dbgD, spawns - sF, destroys - dF, c.held, nObjs);

    // aheadindex: a held actor whose root is no longer exactly at its build translation is not adopted (the requested
    // translation shown to the listeners would not be the stock one)
    CreateAheadTestSetup(&fakes);
    clockS = 9800.0;
    gcClass = purgeFlag = 0;
    Stock(world, 0x950, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    note(0x1401, formB1, 1.0f);
    CreateAheadFrame(8000, false, false);
    FakeObj* const moved = &objs[nObjs - 1];
    const bool heldOne = CreateAheadTestRead().held == 1 && moved->root;
    if (heldOne) moved->root->loc[2] += 1.0;
    const int sP = spawns, dP = destroys;
    Stock(world, 0x1401, 0xB1, &clsA, 1.0, tmpl, &got, &took);
    c = CreateAheadTestRead();
    Check(heldOne && !took && spawns == sP + 1 && destroys == dP + 1 && c.rejPlace == 1,
          "createahead (aheadindex): a held actor no longer at its build place is not adopted: destroyed, the game's SpawnActor runs");
    {
        const FakeRoot* const r = reinterpret_cast<FakeObj*>(got)->root;
        Check(r && r->loc[0] == 10.0 && r->loc[1] == 20.0 && r->loc[2] == 30.0 && announced[2] == 30.0,
              "createahead (aheadindex): the stock SpawnActor's actor is announced at its spawn place, untouched");
    }
    // SF2: the class is remembered: another reference of the same base form is not built ahead (no spawn, no destroy later)
    const int sK = spawns, dK = destroys;
    note(0x1402, formB1, 1.0f);
    CreateAheadFrame(8000, false, false);  // class asked for
    CreateAheadFrame(8000, false, false);  // the build would come here
    CreateAheadFrame(8000, false, false);
    c = CreateAheadTestRead();
    Check(spawns == sK && destroys == dK && c.held == 0 && c.offsetSkipped >= 1,
          "createahead (aheadindex): a class whose root had an offset of its own is not built ahead any more (SF2)");

    // CreateAheadDueMs (gateahead 2026-11-27): a noted reference may be built after a frame WITHOUT slack when the next frame
    // keeps within the target with the build in it; bounded by a gap, the look-ahead, creates, grid shifts and the cell edge
    {
        static uint64_t shiftCount = 0;
        static int gcBitsV = 0, uncappedV = 0;
        CreateAheadFakes fakesD = fakes;
        fakesD.shifts = &shiftCount;
        fakesD.gcBits = &gcBitsV;
        fakesD.uncapped = &uncappedV;
        gcBitsV = uncappedV = 0;
        CreateAheadTestSetup(&fakesD);
        if (nObjs > 160) nObjs = 1;  // the fake object table (256): the world (object 0) stays, nothing else is referenced now
        gcClass = purgeFlag = 0;
        constexpr double k = 100.0 / 70.0;
        const auto at = [&](double oldX, double oldY) { player[0] = oldX * k, player[1] = -oldY * k, player[2] = 0.0; };
        at(4096.0 * 10 + 2048.0, 4096.0 * 3 + 2048.0);  // the middle of a cell, standing
        clockS = 20000.0;
        // a frame: its work (ms) and its cap sleep (us); the clock advances by both
        const auto frame = [&](double workMs, uint64_t sleepUs, bool busy = false) {
            clockS += workMs / 1000.0 + static_cast<double>(sleepUs) / 1e6;
            CreateAheadFrame(sleepUs, busy, false);
        };
        const auto frames = [&](int n, double workMs, uint64_t sleepUs = 0, bool busy = false) {
            for (int i = 0; i < n; ++i) frame(workMs, sleepUs, busy);
        };
        Stock(world, 0x960, 0xB1, &clsA, 1.0, tmpl, &got, &took);  // the world, the parameters
        frames(80, 18.0);                                          // > 1 s after that create, no slack
        // (a) key 0: nothing is built after frames without slack (as before)
        note(0x1501, formB1, 1.0f);
        frames(20, 18.0);
        c = CreateAheadTestRead();
        const bool off = c.built == 0 && c.dueBuilt == 0;
        // (b) key 25: work 18 + estimate 3 (its form was timed by the create above: the 3 ms floor) <= 25: built once, by the due rule; its create takes it
        SetCreateAheadDue(25);
        frames(1, 18.0);
        c = CreateAheadTestRead();
        const bool dOne = c.built == 1 && c.dueBuilt == 1 && c.held == 1;
        Check(off && dOne, "createahead due: with CreateAheadDueMs=0 nothing is built after frames without slack; with 25 a noted "
                          "reference is built after one (work 18 ms + estimate 3 ms within 25)");
        Stock(world, 0x1501, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        c = CreateAheadTestRead();
        Check(took && c.dueAdopted == 1 && c.adopted >= 1, "createahead due: the create of a reference built by the due rule takes its actor "
                                                            "(the same adoption check)");
        // (c) after a character create: no due build for 1 s
        note(0x1502, formB1, 1.0f);
        frames(30, 18.0);  // 0.54 s
        c = CreateAheadTestRead();
        const bool waitCreate = c.dueBuilt == 1 && c.dueSkipCreate > 0;
        frames(40, 18.0);  // past 1 s
        c = CreateAheadTestRead();
        Check(waitCreate && c.dueBuilt == 2, "createahead due: no due build within 1 s after a character create; after it, one");
        frames(20, 18.0);  // nothing ready: a clean start for the gap case
        // (d) the gap: two references, the second waits at least 10 frames and 0.25 s
        note(0x1503, formB1, 1.0f);
        note(0x1504, formB1, 1.0f);
        frames(1, 18.0);
        const int dG0 = CreateAheadTestRead().dueBuilt;  // the first at once
        frames(12, 18.0);
        const int dG1 = CreateAheadTestRead().dueBuilt;  // 12 frames, 0.216 s since it: within 0.25 s
        frames(2, 18.0);                                // 14 frames, 0.252 s
        c = CreateAheadTestRead();
        Check(dG0 == 3 && dG1 == 3 && c.dueBuilt == 4 && c.dueSkipGap > 0,
              "createahead due: at most one due build per 0.25 s and 10 frames (the next one waits)");
        const bool both = true;
        // (e) no fit: work 23 + estimate 3 (timed builds: the 3 ms floor) > 25: not built; work 21 + 3 <= 25: built
        note(0x1505, formB1, 1.0f);
        frames(20, 23.0);
        c = CreateAheadTestRead();
        const bool noFit = c.dueBuilt == 4 && c.dueSkipFit > 0;
        frames(3, 21.0);  // the largest of the last 4 frames is still 23
        const bool stillNo = CreateAheadTestRead().dueBuilt == 4;
        frames(1, 21.0);
        c = CreateAheadTestRead();
        Check(both && noFit && stillNo && c.dueBuilt == 5,
              "createahead due: built only when the largest work of the last 4 frames + the build's estimate stays within the target");
        // (f) pacing holds a unit: no due build (as with slack)
        note(0x1506, formB1, 1.0f);
        frames(30, 18.0, 0, true);
        const bool busyNo = CreateAheadTestRead().dueBuilt == 5;
        // (g) a grid shift: no due build for 2.5 s
        ++shiftCount;
        frames(100, 18.0);  // 1.8 s
        c = CreateAheadTestRead();
        const bool shiftNo = c.dueBuilt == 5 && c.dueSkipShift > 0;
        frames(50, 18.0);
        c = CreateAheadTestRead();
        Check(busyNo && shiftNo && c.dueBuilt == 6, "createahead due: none while pacing holds a unit, none within 2.5 s after a grid shift");
        // (h) the grid shifts only on a cell-middle line (x or y = 4096 k + 2048; gateaheadrev B1): 280 units before one, moving
        // east at 500 units/s: none while it is 0.6 s away or less; past it (the next one 8 s away), built
        double x = 4096.0 * 11 + 2048.0 - 460.0;
        for (int i = 0; i < 20; ++i) {  // moving, nothing noted: the velocity is known (500 units/s), 280 units left
            x += 500.0 * 0.018;
            at(x, 4096.0 * 3 + 2048.0);
            frame(18.0, 0);
        }
        note(0x1507, formB1, 1.0f);
        for (int i = 0; i < 20; ++i) {  // 0.36 s, 180 units: still in the cell, the edge 0.56 s away or less
            x += 500.0 * 0.018;
            at(x, 4096.0 * 3 + 2048.0);
            frame(18.0, 0);
        }
        c = CreateAheadTestRead();
        const bool edgeNo = c.dueBuilt == 6 && c.dueSkipEdge > 0;
        for (int i = 0; i < 30; ++i) {
            x += 500.0 * 0.018;
            at(x, 4096.0 * 3 + 2048.0);
            frame(18.0, 0);
        }
        c = CreateAheadTestRead();
        if (!(edgeNo && c.dueBuilt == 7)) printf("    edge case: due built %d, edge waits %d, fit %d, velocity %d, gap %d\n", c.dueBuilt, c.dueSkipEdge, c.dueSkipFit, c.dueSkipPos, c.dueSkipGap);
        Check(edgeNo && c.dueBuilt == 7, "createahead due: none when the player crosses a cell-middle line (where the grid shifts) within 0.6 s; "
                                         "past it, built");
        // (h2) crossing a cell's EDGE (the grid does not shift there): built while the next middle line is far (4.5 s)
        note(0x150B, formB1, 1.0f);
        x = 4096.0 * 13 - 200.0;
        for (int i = 0; i < 40; ++i) {  // crosses the edge at 53248 after about 0.4 s
            x += 500.0 * 0.018;
            at(x, 4096.0 * 3 + 2048.0);
            frame(18.0, 0);
        }
        c = CreateAheadTestRead();
        Check(c.dueBuilt == 8,
              "createahead due: crossing a cell's edge (no grid shift there) does not hold a due build back");
        // (i) a jump (teleport-sized move): the velocity is not known, no due build until two samples agree again
        note(0x1508, formB1, 1.0f);
        at(4096.0 * 20 + 2048.0, 4096.0 * 3 + 2048.0);
        frames(3, 18.0);
        c = CreateAheadTestRead();
        const bool jumpNo = c.dueBuilt == 8 && c.dueSkipPos > 0;
        frames(20, 18.0);
        c = CreateAheadTestRead();
        Check(jumpNo && c.dueBuilt == 9, "createahead due: after a jump of the player the velocity is not known: none until it is again");
        // (j) the look-ahead: a reference noted more than 6 s ago is not built by the due rule (a slack frame may still build it)
        note(0x1509, formB1, 1.0f);
        frames(1, 18.0, 0, true);  // noted, its class looked up; held back (busy)
        frames(340, 18.0, 0, true);  // 6.1 s while busy
        frames(5, 18.0);
        c = CreateAheadTestRead();
        const bool oldNo = c.dueBuilt == 9 && c.dueSkipOld > 0;
        frame(10.0, 6000);  // a slack frame: built as before (noted 6.3 s ago, within the 10 s build window)
        c = CreateAheadTestRead();
        Check(oldNo && c.dueBuilt == 9 && c.built == 10,
              "createahead due: a reference noted more than 6 s ago is not built by the due rule; a slack frame still builds it");
        // (k) live 0: back to slack only
        SetCreateAheadDue(0);
        note(0x150A, formB1, 1.0f);
        frames(40, 18.0);
        c = CreateAheadTestRead();
        Check(c.dueBuilt == 9 && c.built == 10, "createahead due: CreateAheadDueMs=0 (live): nothing after frames without slack again");
        Check(c.dueFrames == 9 && c.dueFramesOver == 0 && c.dueWasted == 0 && c.dueHeld == 8,
              "createahead due: each due build's carrying frame is counted (9, none at or over the target here), none dropped yet, 8 held");
        // (m) gateaheadrev S3: held actors whose 20 s are up are destroyed after frames WITHOUT slack too (under the due guards,
        // one per frame and gap), so a ride without slack does not keep them until a menu
        SetCreateAheadDue(25);
        frames(400, 18.0);  // 7.2 s: the first due builds pass their 20 s
        c = CreateAheadTestRead();
        Check(c.dueExpired >= 1 && c.dueWasted >= 1 && c.dueHeld < 9 && c.dueBuilt == 10,
              "createahead due: held actors past their time are destroyed after frames without slack (counted)");
        const int wastedM = c.dueWasted;
        freeze = 1;  // a menu: every held actor goes; the seven due-built ones no create took count as dropped without an adoption
        frame(18.0, 0);
        freeze = 0;
        c = CreateAheadTestRead();
        Check(c.dueWasted == 9 && c.held == 0 && c.dueHeld == 0 && wastedM <= 9,
              "createahead due: due builds dropped without an adoption are counted (9 of 10; one adopted), expired or at the menu");
        // after the menu: a stock create gives the world and the parameters again (and the 1 s create guard follows)
        Stock(world, 0x970, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        frames(70, 18.0);
        // (o) gateaheadrev S1: the coming frame carries the timer GC pass / a removal / an add: none; then built
        gcBitsV = 1;
        note(0x1601, formB1, 1.0f);
        frames(20, 18.0);
        c = CreateAheadTestRead();
        const bool gcNo = c.dueBuilt == 10 && c.dueSkipStream > 0;
        gcBitsV = 0;
        frames(1, 18.0);
        c = CreateAheadTestRead();
        Check(gcNo && c.dueBuilt == 11, "createahead due: none before a frame known to carry the timer GC pass or level streaming");
        // (p) gateaheadrev S5: no frame cap: none (CreateAhead's rules are for a capped frame); capped again: built
        uncappedV = 1;
        note(0x1602, formB1, 1.0f);
        frames(20, 18.0);
        c = CreateAheadTestRead();
        const bool capNo = c.dueBuilt == 11 && c.dueSkipCap > 0;
        uncappedV = 0;
        frames(1, 18.0);
        c = CreateAheadTestRead();
        Check(capNo && c.dueBuilt == 12, "createahead due: without a frame cap the key does nothing");
        // (q) a GC purge pending: the due path builds nothing either; after it, built
        purgeFlag = 1;
        note(0x1603, formB1, 1.0f);
        const int pw0 = CreateAheadTestRead().purgeWait;
        frames(20, 18.0);
        c = CreateAheadTestRead();
        const bool purgeNo = c.dueBuilt == 12 && c.purgeWait > pw0;
        purgeFlag = 0;
        frames(1, 18.0);
        c = CreateAheadTestRead();
        Check(purgeNo && c.dueBuilt == 13, "createahead due: none while a GC purge is pending");
        // (n) gateaheadrev S3: at most 8 due-built actors held at once (3 held now; 6 more noted: 5 built, then it waits)
        for (uint32_t id = 0x1611; id < 0x1617; ++id) note(id, formB1, 1.0f);
        frames(120, 18.0);
        c = CreateAheadTestRead();
        Check(c.dueHeld == 8 && c.dueBuilt == 18 && c.dueSkipRoom > 0, "createahead due: at most 8 due-built actors held at once");
        // (r) CreateAheadMenuKeep's bound (review dlgclose2 finding 4): with CreateAheadDueMs=0, actors kept through a menu stay while
        // no frame has slack for 20 s after the close; after that they go under the due guards with a 25 ms target, one per gap
        SetCreateAheadDue(0);
        SetCreateAheadMenuKeep(1);
        const int hr0 = CreateAheadTestRead().held;
        freeze = 2;
        frame(18.0, 0);
        freeze = 0;
        const int dr0 = destroys;
        frames(1000, 18.0);  // 18 s without slack
        const int dr1 = destroys;
        frames(400, 18.0);   // past 20 s: one per 10 frames / 0.25 s
        c = CreateAheadTestRead();
        Check(hr0 > 0 && dr1 == dr0 && destroys == dr0 + hr0 && c.held == 0,
              "createahead menukeep: kept actors stay 20 s after the close without slack (CreateAheadDueMs=0), then go under the due "
              "guards with a 25 ms target");
        SetCreateAheadMenuKeep(0);
        gcBitsV = uncappedV = 0;
        player[0] = 1000.0, player[1] = 2000.0, player[2] = 300.0;
    }
    // CreateAheadMenuKeep (dlgclose2, S-050): an in-game menu / conversation keeps the held actors (no destroy in it); after
    // the close they are never taken by a create and are destroyed one per slack frame, not in the first 8 frames; a loading
    // screen still destroys everything at once; 0 = as before
    {
        CreateAheadTestSetup(&fakes);
        SetCreateAheadPool(0);
        SetCreateAheadMenuKeep(1);
        clockS = 9000.0;
        gcClass = purgeFlag = 0;
        freeze = 0;
        for (uint32_t b = 0xC0; b < 0xC2; ++b) Stock(world, 0xFF000300 + b, b, &clsC, 1.0, tmpl, &got, &took);  // 2 forms: 6 spares
        for (int i = 0; i < 10; ++i) CreateAheadFrame(8000, false, false);
        auto k = CreateAheadTestRead();
        const int kd0 = destroys, kh0 = k.held;
        freeze = 2;  // a conversation
        for (int i = 0; i < 5; ++i) CreateAheadFrame(8000, false, false);
        k = CreateAheadTestRead();
        Check(kh0 == 6 && k.held == 6 && destroys == kd0, "createahead menukeep: a menu or conversation destroys nothing (6 held kept)");
        freeze = 0;
        for (int i = 0; i < 8; ++i) CreateAheadFrame(8000, false, false);
        const bool kWaited = destroys == kd0;
        const int ksa0 = CreateAheadTestRead().spareAdopted;
        Stock(world, 0xFF000400, 0xC0, &clsC, 1.0, tmpl, &got, &took);  // a create of a kept actor's form right after the close
        const bool kNotTaken = !took && destroys == kd0 && CreateAheadTestRead().spareAdopted == ksa0;
        CreateAheadFrame(1000, false, false);  // no slack: nothing
        const bool kNoSlack = destroys == kd0;
        CreateAheadFrame(8000, false, false);
        const bool kOne = destroys == kd0 + 1;
        for (int i = 0; i < 5; ++i) CreateAheadFrame(8000, false, false);
        k = CreateAheadTestRead();
        Check(kWaited && kNotTaken && kNoSlack && kOne && destroys == kd0 + 6,
              "createahead menukeep: after the close nothing for 8 frames, a kept actor is never taken by a create, then one destroy "
              "per slack frame");
        for (int i = 0; i < 10; ++i) CreateAheadFrame(8000, false, false);  // spares again for the form the create used
        k = CreateAheadTestRead();
        const int kd1 = destroys, kh1 = k.held;
        freeze = 1;  // a loading screen: all at once, as before
        CreateAheadFrame(8000, false, false);
        k = CreateAheadTestRead();
        Check(kh1 > 0 && k.held == 0 && destroys == kd1 + kh1, "createahead menukeep: a loading screen still destroys every held actor at once");
        freeze = 0;
        SetCreateAheadMenuKeep(0);
    }
    // CreateAheadMenuKeep (review dlgclose2 findings 3 and 7): nothing is destroyed to make room right after a close; a second
    // menu starts the wait again; a slot a kept actor had is not kept when reused; a placed reference built before a menu is not
    // taken by its create after it; a fast travel pending in a menu, a save and the key off during a keep destroy everything
    {
        CreateAheadTestSetup(&fakes);
        SetCreateAheadPool(24);
        SetCreateAheadMenuKeep(1);
        clockS = 9500.0;
        gcClass = purgeFlag = 0;
        freeze = 0;
        const auto run = [&](int n) {
            for (int i = 0; i < n; ++i) CreateAheadFrame(8000, false, false);
        };
        const auto menu = [&](bool travel) {
            freeze = 2;
            CreateAheadFrame(8000, false, travel);
            freeze = 0;
        };
        for (uint32_t b = 0xC0; b < 0xC5; ++b) Stock(world, 0xFF000500 + b, b, &clsC, 1.0, tmpl, &got, &took);  // 5 forms: 15 spares
        run(20);
        const int mk_e0 = CreateAheadTestRead().held;
        // (a) the pool lowered right after a close: nothing destroyed in the first 8 frames; then one per slack frame
        menu(false);
        int mk_d0 = destroys;
        SetCreateAheadPool(12);
        run(8);
        const bool waitPool = destroys == mk_d0;
        run(1);
        Check(mk_e0 == 15 && waitPool && destroys == mk_d0 + 1,
              "createahead menukeep: nothing is destroyed to make room in the first 8 frames after a close; then one per slack frame");
        // (b) a second menu while the kept actors drain: the 8-frame wait starts again
        menu(false);
        mk_d0 = destroys;
        run(8);
        const bool wait2 = destroys == mk_d0;
        run(1);
        Check(wait2 && destroys == mk_d0 + 1, "createahead menukeep: a second menu while kept actors drain starts the 8-frame wait again");
        // (c) drained, spares built again in the freed slots: a create takes one (a reused slot is not kept)
        run(20);
        Stock(world, 0xFF0005FF, 0xC4, &clsC, 1.0, tmpl, &got, &took);  // after a menu: the world and the parameters again
        run(40);
        const int mk_sa0 = CreateAheadTestRead().spareAdopted;
        Stock(world, 0xFF000600, 0xC0, &clsC, 1.0, tmpl, &got, &took);
        Check(took && CreateAheadTestRead().spareAdopted == mk_sa0 + 1,
              "createahead menukeep: after the drain a spare built in a slot a kept actor had is taken by a create");
        // (d) a placed reference built before a menu: its create after the menu does not take it (Find passes kept entries over)
        static FakeRef rk{};
        rk = {};
        rk.vt = refVtable;
        rk.type = 0x32;
        rk.id = 0x100D;
        rk.base = &formB1;
        rk.scale = 1.0f;
        FakeNode hk{&rk, nullptr};
        memcpy(cell + 0xB8, &hk, sizeof hk);
        run(10);
        const int hk0 = CreateAheadTestRead().held;
        CreateAheadCell(cell);
        run(3);
        const int hk1 = CreateAheadTestRead().held;
        menu(false);
        const int ad0 = CreateAheadTestRead().adopted;
        Stock(world, 0x100D, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        Check(hk1 == hk0 + 1 && !took && CreateAheadTestRead().adopted == ad0,
              "createahead menukeep: a placed reference built before a menu is not taken by its create after it");
        // (e) a fast travel pending in a menu, (f) a save during a keep, (g) the key off during a keep: everything at once
        run(40);
        int hh = CreateAheadTestRead().held;
        mk_d0 = destroys;
        freeze = 2;
        CreateAheadFrame(8000, false, true);
        freeze = 0;
        const bool mkTravelOk = hh > 0 && CreateAheadTestRead().held == 0 && destroys == mk_d0 + hh;
        Stock(world, 0xFF000601, 0xC0, &clsC, 1.0, tmpl, &got, &took);  // the world and the parameters again
        run(40);
        menu(false);
        run(2);
        hh = CreateAheadTestRead().held;
        mk_d0 = destroys;
        CreateAheadDropAll(0);
        const bool mkSaveOk = hh > 0 && CreateAheadTestRead().held == 0 && destroys == mk_d0 + hh;
        Stock(world, 0xFF000602, 0xC0, &clsC, 1.0, tmpl, &got, &took);
        run(40);
        menu(false);
        hh = CreateAheadTestRead().held;
        mk_d0 = destroys;
        SetCreateAhead(0, 4);
        CreateAheadFrame(8000, false, false);
        const bool mkOffOk = hh > 0 && CreateAheadTestRead().held == 0 && destroys == mk_d0 + hh;
        SetCreateAhead(1, 4);
        Check(mkTravelOk && mkSaveOk && mkOffOk,
              "createahead menukeep: a fast travel pending in a menu, a save and the key off during a keep each destroy every held actor at once");
        freeze = 0;
        SetCreateAheadMenuKeep(0);
        SetCreateAheadPool(0);
    }
    // Room (goblin 2026-12-24, S-005): a build after a frame with slack needs room for its own form's cost
    {
        CreateAheadTestSetup(&fakes);
        SetCreateAheadPool(24);
        SetCreateAheadDue(0);
        if (nObjs > 100) nObjs = 1;
        clockS = 30000.0;
        gcClass = purgeFlag = 0;
        freeze = 0;
        static FakeForm formR2{nullptr, 0, 0xB2};
        const auto frame = [&](double workMs, uint64_t sleepUs) {
            clockS += workMs / 1000.0 + static_cast<double>(sleepUs) / 1e6;
            CreateAheadFrame(sleepUs, false, false);
        };
        const auto lastCls = [&] { return objs[nObjs - 1].cls; };
        // the costs
        const bool cold = CreateAheadTestCost(0xB1, &clsA) == 4.0;
        const auto near1 = [](double a, double b) { return std::fabs(a - b) < 0.01; };
        msA = 9.0;
        Stock(world, 0x980, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        msB = 2.0;
        Stock(world, 0x981, 0xB2, &clsB, 1.0, tmpl, &got, &took);
        msC = 7.0;
        Stock(world, 0x982, 0xC0, &clsC, 1.0, tmpl, &got, &took);
        Check(cold && near1(CreateAheadTestCost(0xB1, &clsA), 9.0) && near1(CreateAheadTestCost(0xB2, nullptr), 2.0) &&
                  near1(CreateAheadTestCost(0xC5, &clsC), 7.0) && CreateAheadTestCost(0xC5, nullptr) == 4.0,
              "createahead room: a form's cost is its SpawnActor time in the game's own creates; never timed: its class's largest, else 4 ms");
        msC = 1.0;
        for (int i = 0; i < 3; ++i) Stock(world, 0x983, 0xC0, &clsC, 1.0, tmpl, &got, &took);
        const bool three = near1(CreateAheadTestCost(0xC0, &clsC), 7.0);
        Stock(world, 0x983, 0xC0, &clsC, 1.0, tmpl, &got, &took);
        Check(three && near1(CreateAheadTestCost(0xC0, &clsC), 1.0), "createahead room: the largest of a form's last 4 times");
        // references: the dear one (noted first) waits, the cheap one goes ahead; the dear one after 4 lighter frames
        for (int i = 0; i < 5; ++i) frame(14.0, 5000);
        const int bR = CreateAheadTestRead().built;
        note(0x1701, formB1, 1.0f);
        note(0x1702, formR2, 1.0f);
        frame(14.0, 5000);
        c = CreateAheadTestRead();
        const bool cheap = c.built == bR + 1 && lastCls() == &clsB;
        for (int i = 0; i < 8; ++i) frame(14.0, 5000);
        c = CreateAheadTestRead();
        const bool dearWaits = c.built == bR + 1 && c.roomSkipped >= 8;
        for (int i = 0; i < 3; ++i) frame(10.0, 6000);
        const bool still = CreateAheadTestRead().built == bR + 1;
        frame(10.0, 6000);
        c = CreateAheadTestRead();
        Check(cheap && dearWaits && still && c.built == bR + 2 && lastCls() == &clsA,
              "createahead room: work 14 + cost 9 ms is over 22: it waits, the next one that fits is built; after 4 frames of 10 ms it is built");
        frame(10.0, 0);
        c = CreateAheadTestRead();
        Check(c.afterFrames == 2 && c.after22 == 0, "createahead room: the frames after a build are timed with it (none at 22 ms or more)");
        // spares: only those that fit
        CreateAheadTestSetup(&fakes);
        SetCreateAheadPool(24);
        clockS = 30100.0;
        Stock(world, 0xFF000801, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        Stock(world, 0xFF000802, 0xB2, &clsB, 1.0, tmpl, &got, &took);
        const int spB = spawns;
        for (int i = 0; i < 10; ++i) frame(14.0, 5000);
        bool onlyB = spawns > spB;
        for (int k = nObjs - (spawns - spB); k < nObjs; ++k) onlyB = onlyB && objs[k].cls == &clsB;
        for (int i = 0; i < 5; ++i) frame(10.0, 6000);
        Check(onlyB && lastCls() == &clsA, "createahead room: a spare is built only when its form's cost fits");
        // a cloth of ClothBuildFar was this frame's piece: nothing built in it, and its time is not the next frame's work
        CreateAheadTestSetup(&fakes);
        clockS = 30200.0;
        Stock(world, 0x984, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        for (int i = 0; i < 5; ++i) frame(10.0, 6000);
        note(0x1703, formB1, 1.0f);
        const int bC = CreateAheadTestRead().built;
        clockS += 0.016 + 0.006;  // 10 ms of work, 6 ms of sleep, then a cloth of 6 ms just before this step
        CreateAheadFrame(6000, false, false, 6.0, true);
        const bool noneC = CreateAheadTestRead().built == bC;
        frame(10.0, 6000);
        Check(noneC && CreateAheadTestRead().built == bC + 1,
              "createahead room: a cloth piece (ClothBuildFar) is its frame's one piece of work and not the next frame's own work");
        // a spare and its old mesh cloth (ClothBuildFar): 3 ms of its own, 6 ms of cloth
        {
            static int comp = 0;
            clothFn = [] { return cfar::Register(comp++); };
            const auto fill = [&](double createM, double workMs) {  // a create of the form, so far from the player; then its spares
                CreateAheadTestSetup(&fakes);
                SetCreateAheadPool(24);
                clockS += 10.0;
                cfar::Setup(true);
                comp = clothHeld = clothMade = 0;
                msB = 3.0;
                cfar::At(0, createM);
                ClothFarCreateBegin();
                Stock(world, 0xFF000810, 0xB2, &clsB, 1.0, tmpl, &got, &took);
                ClothFarCreateEnd();
                for (int i = 0; i < 4; ++i) frame(workMs, 1000);  // no slack: only the work is learnt
                clothHeld = clothMade = 0;
                for (int i = 0; i < 12; ++i) frame(workMs, 5000);
            };
            fill(10.0, 10.0);
            const bool keeps = clothMade > 0 && clothHeld == 0 && near1(CreateAheadTestCost(0xB2, nullptr), 3.0);  // 10 + 3 + 6
            const int spares = clothMade;
            note(0x1707, formR2, 1.0f);
            for (int i = 0; i < 3; ++i) frame(10.0, 6000);
            const bool refHeld = clothHeld == 1 && clothMade == spares;  // a reference's place is known: its cloth waits
            fill(10.0, 14.0);
            const bool noRoom = clothMade == 0 && clothHeld == spares;  // 14 + 3 fits, 14 + 3 + 6 does not: as many spares, without it
            fill(100.0, 10.0);
            const bool unknown = clothMade == 0 && clothHeld == spares;  // only created far away: its cloth was never timed
            clothFn = nullptr;
            msB = 2.0;
            ClothFarTestSetup(nullptr, nullptr, nullptr);
            Check(keeps && refHeld && noRoom && unknown,
                  "createahead room: with ClothBuildFar a spare keeps its cloth when form + cloth fit the room rule; no room, never timed or a placed "
                  "reference: held");
        }
        // the due rule: each form's own cost (one dear build no longer holds the cheap ones back)
        CreateAheadTestSetup(&fakes);
        clockS = 30300.0;
        SetCreateAheadDue(25);
        player[0] = 14336.0 * (100.0 / 70.0), player[1] = -14336.0 * (100.0 / 70.0);  // the middle of a cell, standing
        Stock(world, 0x985, 0xB1, &clsA, 1.0, tmpl, &got, &took);
        Stock(world, 0x986, 0xB2, &clsB, 1.0, tmpl, &got, &took);
        for (int i = 0; i < 160; ++i) frame(18.0, 0);
        note(0x1704, formB1, 1.0f);
        note(0x1705, formR2, 1.0f);
        const int bD = CreateAheadTestRead().dueBuilt;
        for (int i = 0; i < 30; ++i) frame(18.0, 0);
        c = CreateAheadTestRead();
        Check(c.dueBuilt == bD + 1 && lastCls() == &clsB && c.dueSkipFit > 0,
              "createahead room: the due rule takes each form's own cost: 18 + 3 ms goes, 18 + 9 ms does not");
        SetCreateAheadDue(0);
        msA = msB = msC = 0.0;
        player[0] = 1000.0, player[1] = 2000.0, player[2] = 300.0;
    }
    gcClass = purgeFlag = 0;
    CreateAheadTestSetup(nullptr);
}

}  // namespace cah
