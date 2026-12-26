// ClothBuildFar self-test (goblin 2026-12-24; S-005), included by selftest.cpp: the three sites on the mapped exe (build
// 19115871), then the hold rule, the later builds and the order of them with fakes for the component, its mesh and clothing
// asset, the player, the clock and the game's build.
#pragma once

namespace cfar {
constexpr int kComps = 70;
alignas(16) uint8_t g_comp[kComps][0x1000];
alignas(16) uint8_t g_mesh[2][0x600];
alignas(16) uint8_t g_asset[2][0x100];
alignas(16) uint8_t g_world[0x300];
struct Actor { double pos[3]; bool readable; } g_actor[kComps];
int32_t g_map[4];
const uint8_t* g_assets[2][1];
int g_builds = 0, g_marks = 0, g_order[256];
double g_clock = 0, g_player[3], g_cap = 0, g_costMs[2];
int g_freeze = 0, g_pacing = 2, g_building = 0;
const void* g_dead = nullptr;

uint8_t* FakeMesh(uint8_t* c) { return *reinterpret_cast<uint8_t**>(c + 0x30); }
void FakeMakeWeak(uint64_t* w, const void* o) { *w = reinterpret_cast<uint64_t>(o); }
uint8_t* FakeGetWeak(const uint64_t* w) { return reinterpret_cast<const void*>(*w) == g_dead ? nullptr : reinterpret_cast<uint8_t*>(*w); }
int Index(const uint8_t* c) { return static_cast<int>((c - g_comp[0]) / 0x1000); }
void FakeBuild(uint8_t* c)
{
    g_order[g_builds++ & 255] = Index(c);
    g_clock += g_costMs[FakeMesh(c) == g_mesh[1] ? 1 : 0] / 1000.0;
    *reinterpret_cast<void**>(c + 0xCA0) = c;  // the simulation
}
void FakeMark(uint8_t*) { ++g_marks; }
bool FakePos(const uint8_t* a, double* p)
{
    const Actor* const o = reinterpret_cast<const Actor*>(a);
    if (!o->readable) return false;
    memcpy(p, o->pos, sizeof o->pos);
    return true;
}
void At(int i, double metres) { g_actor[i].pos[0] = metres * 100.0; }
void Setup(bool ahead)  // ahead: CreateAhead itself says whether it builds (selftest_createahead.h)
{
    using namespace opf;
    memset(g_comp, 0, sizeof g_comp);
    memset(g_mesh, 0, sizeof g_mesh);
    memset(g_asset, 0, sizeof g_asset);
    memset(g_world, 0, sizeof g_world);
    g_world[0x13C] = 4;
    *reinterpret_cast<void**>(g_world + 0x228) = g_world;
    g_map[0] = 0; g_map[1] = 1; g_map[2] = -1; g_map[3] = 5;
    for (int m = 0; m < 2; ++m) {
        g_assets[m][0] = g_asset[m];
        *reinterpret_cast<const void**>(g_mesh[m] + 0x448) = g_assets[m];
        *reinterpret_cast<int32_t*>(g_mesh[m] + 0x450) = 1;
        *reinterpret_cast<int32_t*>(g_asset[m] + 0xA8) = 2;  // 2 cloth levels
        *reinterpret_cast<int32_t**>(g_asset[m] + 0xB0) = g_map;
        *reinterpret_cast<int32_t*>(g_asset[m] + 0xB8) = 4;
        g_costMs[m] = m ? 2.0 : 6.0;
    }
    for (int i = 0; i < kComps; ++i) {
        uint8_t* const c = g_comp[i];
        *reinterpret_cast<uint8_t**>(c + 0x30) = g_mesh[0];
        *reinterpret_cast<uint8_t**>(c + 0xB0) = g_world;
        *reinterpret_cast<const void**>(c + 0xA8) = &g_actor[i];
        c[0x8C] = 1;
        c[0xAAA] = 2;
        *reinterpret_cast<float*>(c + 0x388) = -1000.0f;
        *reinterpret_cast<int32_t*>(c + 0x7B0) = 2;  // a level of detail without cloth
        for (int a = 0; a < 3; ++a) reinterpret_cast<double*>(c + 0x260 + 0x40)[a] = 1.0;
        g_actor[i] = {{10000.0, 0.0, 0.0}, true};  // 100 m
    }
    g_clock = 500.0;
    g_cap = 1000.0 / 60.0;
    g_freeze = g_building = g_builds = g_marks = 0;
    g_pacing = 2;
    g_dead = nullptr;
    memset(g_player, 0, sizeof g_player);
    static const ClothFarEnv env = [] {
        ClothFarEnv e{};
        e.getMesh = &FakeMesh; e.makeWeak = &FakeMakeWeak; e.getWeak = &FakeGetWeak; e.build = &FakeBuild;
        e.simOff = 0xCA0; e.numOff = 0x450; e.worldOff = 0xB0; e.sceneOff = 0x228; e.bitOff = 0x13C; e.bitMask = 4;
        e.allowOff = 0xAAA; e.regFlagOff = 0x8C; e.ownerOff = 0xA8; e.xfOff = 0x260;
        return e;
    }();
    static ClothFarFakes fakes{&g_clock, g_player, &g_freeze, &g_pacing, &g_building, &g_cap, &FakePos};
    fakes.building = ahead ? nullptr : &g_building;
    ClothFarSites s{};
    s.mark = reinterpret_cast<uint8_t*>(&FakeMark);
    s.predictedOff = 0x7B0; s.mapOff = 0xB0; s.mapNumOff = 0xB8; s.lodNumOff = 0xA8; s.lastOnScreenOff = 0x388;
    s.sizeOff = 0x7B4;
    ClothFarTestSetup(&env, &s, &fakes);
    SetClothBuildFar(1);
}
void Setup() { Setup(false); }
// component i registers inside a SpawnActor, its cloth takes 6 ms: true = held
bool Register(int i)
{
    if (opf::ClothFarHold(g_comp[i], true)) return true;
    FakeBuild(g_comp[i]);
    opf::ClothFarBuilt(g_comp[i], true, g_costMs[0]);
    return false;
}
// component i registers inside a create: true = held
bool Create(int i)
{
    opf::ClothFarCreateBegin();
    const bool held = opf::ClothFarHold(g_comp[i], true);
    opf::ClothFarCreateEnd();
    return held;
}
// a frame of so much work, the rest of the cap slept; true = a piece was built
bool Frame(double workMs, bool travel = false)
{
    const double sleep = workMs < g_cap ? g_cap - workMs : 0.0;
    g_clock += (workMs + sleep) / 1000.0;
    bool piece = false;
    opf::ClothFarFrame(static_cast<uint64_t>(sleep * 1000.0), travel, &piece);
    return piece;
}
void DrawRt(int i) { *reinterpret_cast<float*>(g_comp[i] + 0x388) = static_cast<float>(g_clock); }  // ray tracing alone: the time
void Draw(int i)  // the normal draw: the time and the measured size
{
    DrawRt(i);
    *reinterpret_cast<float*>(g_comp[i] + 0x7B4) = 0.001f + static_cast<float>(g_clock - 499.0) * 0.001f;
}

void SelfTest(const opf::GameModule& game)
{
    using namespace opf;
    if (game.timeDateStamp == 0xF19077A4u) {
        ClothFarSites s{};
        const char* why = "";
        const bool found = ClothFarLocate(game, &s, &why);
        if (!found) printf("    clothfar locate: %s\n", why);
        Check(found && s.levelFn == game.base + 0x53AF740 && s.predictedOff == 0x7B0 && s.mapOff == 0xB0 && s.mapNumOff == 0xB8 &&
                  s.lodNumOff == 0xA8,
              "clothfar: the cloth level rule exe+0x53AF740: predicted level +0x7B0, level map +0xB0 / +0xB8, levels +0xA8");
        Check(found && s.lastOnScreenOff == 0x388 && s.mark == game.base + 0x2FE7B70,
              "clothfar: LastRenderTimeOnScreen +0x388, MarkRenderTransformDirty exe+0x2FE7B70");
        Check(found && s.sizeOff == 0x7B4, "clothfar: the size on screen +0x7B4, right behind the predicted level");
        uint8_t* const store = game.base + 0x3090E06 + 10;  // the size's offset in UpdateLODStatus_Internal, changed in this mapped copy
        const uint8_t sizeWas[1] = {store[0]}, sizeOther[1] = {static_cast<uint8_t>(store[0] ^ 8)};
        const bool sizeSet = WriteCode(store, sizeOther);
        ClothFarSites u{};
        const bool sizeRefused = !ClothFarLocate(game, &u, &why);
        const bool sizeBack = WriteCode(store, sizeWas);
        Check(sizeSet && sizeRefused && sizeBack, "clothfar: a size on screen that is not behind the predicted level is refused");
        uint8_t* const second = game.base + 0x53AF790 + 26;  // the second getter's component offset, changed in this mapped copy
        const uint8_t was[1] = {second[0]}, other[1] = {static_cast<uint8_t>(second[0] ^ 4)};
        const bool set = WriteCode(second, other);
        ClothFarSites t{};
        const bool refused = !ClothFarLocate(game, &t, &why);
        const bool back = WriteCode(second, was);
        Check(set && refused && back && ClothFarLocate(game, &t, &why), "clothfar: two level rules that differ are refused");
    }
    ClothFarTestCounts c{};
    // the hold rule
    Setup();
    SetClothBuildFar(0);
    const bool off = !Create(0);
    SetClothBuildFar(1);
    const bool noCreate = !ClothFarHold(g_comp[0], true);
    At(1, 59.0);
    const bool closeBy = !Create(1);
    const bool notLegacy = !ClothFarHold(g_comp[2], false);
    g_pacing = 1;
    const bool noDefer = !Create(0);
    g_pacing = 2;
    g_freeze = 1;
    const bool frozen = !Create(0);
    g_freeze = 0;
    *reinterpret_cast<void**>(g_comp[3] + 0xCA0) = g_comp;
    const bool hasSim = !Create(3);
    g_world[0x13C] = 0;
    const bool noPhysics = !Create(0);
    g_world[0x13C] = 4;
    g_comp[4][0x8C] = 0;
    const bool unregistered = !Create(4);
    Check(off && noCreate && closeBy && notLegacy && noDefer && frozen && hasSim && noPhysics && unregistered && ClothFarTestRead().held == 0,
          "clothfar: built as the game with the key off, outside a create, nearer than 60 m, no clothing data, a frame that may not "
          "hold work back, a menu, a simulation already there, physics off, not registered");
    const bool held = Create(0);
    g_building = 1;
    const bool heldSpare = ClothFarHold(g_comp[5], true);
    g_building = 2;
    const bool keeps = !ClothFarHold(g_comp[7], true);  // a spare with room for its cloth
    g_building = 0;
    for (int a = 0; a < 3; ++a) reinterpret_cast<double*>(g_comp[6] + 0x260 + 0x40)[a] = a ? 1.0 : 2.0;  // twice as large
    const bool bigNear = !Create(6);  // 100 m: its line is 120 m
    Check(held && heldSpare && keeps && bigNear && g_builds == 0 && ClothFarTestRead().held == 2,
          "clothfar: held in a create and in a build ahead, not in one that has room for the cloth; the line grows with the component's scale");
    Check(Create(0) && ClothFarTestRead().held == 2, "clothfar: a second call for a held component (another mesh) leaves it held");
    // table full
    Setup();
    int n = 0;
    for (int i = 0; i < kComps; ++i) n += Create(i);
    c = ClothFarTestRead();
    Check(n == 64 && c.held == 64 && c.full == kComps - 64, "clothfar: at most 64 held; more are built as the game does");

    // beyond 60 m it waits; between, one a frame with room (18 ms, 22 ms in the inner half)
    Setup();
    Create(0);
    Create(1);
    for (int i = 0; i < 20; ++i) Frame(8.0);
    const bool waits = g_builds == 0;
    At(0, 55.0);
    At(1, 50.0);
    const bool one = Frame(8.0) && g_builds == 1 && g_order[0] == 1;  // first cost 8 ms (never timed): 16 <= 18
    const bool two = Frame(8.0) && g_builds == 2 && g_order[1] == 0 && !Frame(8.0);
    c = ClothFarTestRead();
    Check(waits && one && two && c.room == 2 && c.held == 0 && g_marks == 2,
          "clothfar: beyond 60 m it waits; between 30 and 60 m one a frame, the nearest first, its bounds told to the renderer");
    Create(2);
    At(2, 55.0);
    for (int i = 0; i < 6; ++i) Frame(13.0);  // timed now: 6 ms; 19 > 18
    const bool noRoom = g_builds == 2;
    At(2, 44.0);  // the inner half: 19 <= 22
    const bool inner = Frame(13.0) && g_builds == 3;
    Create(3);
    At(3, 50.0);
    for (int i = 0; i < 5; ++i) Frame(20.0);
    const bool noRoom2 = g_builds == 3;
    Frame(8.0); Frame(8.0); Frame(8.0);
    const bool still = g_builds == 3;  // the largest of the last 4 frames counts
    Check(noRoom && inner && noRoom2 && still && Frame(8.0) && g_builds == 4,
          "clothfar: room: the largest work of the last 4 frames + the mesh's timed cost within 18 ms, 22 ms nearer than 45 m");
    // the frame that carries a piece is not its own work
    Create(4);
    Create(5);
    At(4, 50.0);
    At(5, 50.0);
    for (int i = 0; i < 4; ++i) g_actor[4].pos[0] = g_actor[5].pos[0] = 9000.0, Frame(11.0);
    At(4, 50.0);
    At(5, 51.0);
    const bool a = Frame(11.0);
    Check(a && Frame(11.0) && g_builds == 6, "clothfar: a piece's own time does not count as the next frame's work");
    // no frame cap: no room test
    Setup();
    g_cap = 0.0;
    Create(0);
    At(0, 55.0);
    Check(Frame(40.0) && ClothFarTestRead().room == 1, "clothfar: without a frame cap one a frame, no room asked");
    // a 30 fps cap: the frame's own length is the room
    Setup();
    g_cap = 1000.0 / 30.0;
    Create(0);
    At(0, 55.0);
    for (int i = 0; i < 4; ++i) g_actor[0].pos[0] = 9000.0, Frame(24.0);
    At(0, 55.0);
    Check(Frame(24.0) && ClothFarTestRead().room == 1, "clothfar: with a cap slower than 18 / 22 ms its period is the room");

    // nearer than 30 m: one a frame whatever the work
    Setup();
    for (int i = 0; i < 3; ++i) Create(i);
    for (int i = 0; i < 3; ++i) At(i, 59.0);
    for (int i = 0; i < 5; ++i) Frame(30.0);
    const bool none = g_builds == 0;
    for (int i = 0; i < 3; ++i) At(i, 29.0 - i);
    const bool f1 = Frame(30.0) && g_builds == 1 && g_order[0] == 2, f2 = Frame(30.0) && g_builds == 2, f3 = Frame(30.0) && g_builds == 3;
    Check(none && f1 && f2 && f3 && ClothFarTestRead().force == 3, "clothfar: nearer than 30 m: one a frame, no room asked");
    // a jump from beyond 60 m to nearer than 30 m: all in that frame
    Setup();
    for (int i = 0; i < 3; ++i) Create(i);
    Frame(8.0);
    for (int i = 0; i < 3; ++i) At(i, 10.0);
    Check(Frame(30.0) && g_builds == 3 && ClothFarTestRead().jump == 3, "clothfar: a jump next to the player: every piece in that frame");
    // a spare built far away and taken by a near create: right after that create
    Setup();
    g_building = 1;
    ClothFarHold(g_comp[0], true);
    ClothFarHold(g_comp[1], true);
    g_building = 0;
    ClothFarCreateBegin();
    At(0, 12.0);
    At(1, 12.0);
    ClothFarCreateEnd();
    Check(g_builds == 2 && ClothFarTestRead().jump == 2 && ClothFarTestRead().held == 0,
          "clothfar: a spare taken by a near create has its cloth when the create ends");

    // seen: drawn in 3 frames at a level that has cloth: all its owner's pieces, at any distance; a level without cloth: no
    Setup();
    Create(0);
    Create(1);
    Create(2);
    *reinterpret_cast<const void**>(g_comp[1] + 0xA8) = &g_actor[0];  // 0 and 1: one character
    for (int i = 0; i < 6; ++i) { Draw(0); Draw(1); Draw(2); Frame(30.0); }
    const bool noLevel = g_builds == 0;
    *reinterpret_cast<int32_t*>(g_comp[0] + 0x7B0) = 3;  // the map's level 5 does not exist
    Draw(0); Frame(30.0);
    const bool badLevel = g_builds == 0;
    *reinterpret_cast<int32_t*>(g_comp[0] + 0x7B0) = 1;
    Draw(0);
    Check(noLevel && badLevel && Frame(30.0) && g_builds == 2 && ClothFarTestRead().shown == 2 && ClothFarTestRead().held == 1,
          "clothfar: drawn 3 frames at a level of detail with cloth: every piece of that character at once; without: it waits");
    Setup();
    Create(0);
    *reinterpret_cast<int32_t*>(g_comp[0] + 0x7B0) = 0;
    for (int i = 0; i < 9; ++i) { if (i % 3 == 0) Draw(0); Frame(8.0); }
    const bool blink = g_builds == 0;
    Draw(0); Frame(8.0); Draw(0); Frame(8.0); Frame(8.0); Draw(0);
    Check(blink && Frame(8.0) && g_builds == 1, "clothfar: a draw now and then is not seen; one look without a new time is let pass");

    // ray tracing sets the on-screen time within 50 m of the camera, also off screen: no size, level 0 = not seen
    Setup();
    for (int i = 0; i < 3; ++i) {
        Create(i);
        *reinterpret_cast<const void**>(g_comp[i] + 0xA8) = &g_actor[0];  // one character
        *reinterpret_cast<int32_t*>(g_comp[i] + 0x7B0) = 0;               // never drawn: the finest level
    }
    At(0, 55.0);
    Frame(21.0);
    At(0, 45.0);
    for (int i = 0; i < 8; ++i) { for (int k = 0; k < 3; ++k) DrawRt(k); Frame(21.0); }
    c = ClothFarTestRead();
    const bool rtNone = g_builds == 0 && c.shown == 0 && c.rtOnly == 3;
    bool rtOne = true;  // with room: one a frame, as everywhere between 30 and 60 m
    for (int i = 0; i < 4; ++i) { for (int k = 0; k < 3; ++k) DrawRt(k); Frame(8.0); }
    for (int i = 1; i < 3; ++i) { for (int k = 0; k < 3; ++k) DrawRt(k); rtOne = Frame(8.0) && g_builds == i + 1 && rtOne; }
    c = ClothFarTestRead();
    Check(rtNone && rtOne && c.room == 3 && c.shown == 0 && c.held == 0,
          "clothfar: 45 m, drawn by ray tracing alone (time moves, no size, level 0): not seen; no room = none, room = one a frame");
    // the same character then drawn for real: a coarse level: waits; a level with cloth: all its pieces
    Setup();
    for (int i = 0; i < 3; ++i) {
        Create(i);
        *reinterpret_cast<const void**>(g_comp[i] + 0xA8) = &g_actor[0];
        *reinterpret_cast<int32_t*>(g_comp[i] + 0x7B0) = 0;
    }
    At(0, 45.0);
    for (int i = 0; i < 5; ++i) { for (int k = 0; k < 3; ++k) DrawRt(k); Frame(21.0); }
    for (int i = 0; i < 5; ++i) {
        for (int k = 0; k < 3; ++k) { Draw(k); *reinterpret_cast<int32_t*>(g_comp[k] + 0x7B0) = 2; }
        Frame(21.0);
    }
    const bool coarse = g_builds == 0;
    for (int k = 0; k < 3; ++k) { Draw(k); *reinterpret_cast<int32_t*>(g_comp[k] + 0x7B0) = 0; }
    Check(coarse && Frame(21.0) && g_builds == 3 && ClothFarTestRead().shown == 3,
          "clothfar: then drawn normally: a coarse level waits, a level with cloth builds every piece at once");
    // another mesh on a held piece: the game sets the level to 0 and keeps the old size, so the size must change again
    Setup();
    Create(0);
    for (int i = 0; i < 4; ++i) { Draw(0); Frame(30.0); }
    *reinterpret_cast<uint8_t**>(g_comp[0] + 0x30) = g_mesh[1];
    *reinterpret_cast<int32_t*>(g_comp[0] + 0x7B0) = 0;
    for (int i = 0; i < 6; ++i) { DrawRt(0); Frame(30.0); }
    const bool swapped = g_builds == 0;
    Draw(0);
    Check(swapped && Frame(30.0) && g_builds == 1, "clothfar: another mesh on a held piece: its old size does not count as drawn");

    // a later call: far = still held, also in a menu; near = the game builds it
    Setup();
    Create(0);
    Create(1);
    g_freeze = 1;
    const bool walkFar = ClothFarHold(g_comp[0], true);
    At(1, 20.0);
    const bool walkNear = !ClothFarHold(g_comp[1], true);
    At(0, 20.0);
    const bool menuNothing = !Frame(8.0) && g_builds == 0;
    g_freeze = 0;
    c = ClothFarTestRead();
    const bool counted = c.walk == 1 && c.held == 1;
    const bool travelNothing = !Frame(8.0, true) && g_builds == 0;
    Check(walkFar && walkNear && menuNothing && counted && travelNothing,
          "clothfar: a call for a held component leaves it held when far, runs when near; nothing is built in a menu or a fast travel");
    // the key switched off live while a menu is open: the walk at its close leaves the far pieces held, then one a frame
    Setup();
    for (int i = 0; i < 4; ++i) Create(i);
    g_freeze = 1;
    SetClothBuildFar(0);
    At(3, 20.0);
    int walkHeld = 0;
    for (int i = 0; i < 4; ++i) walkHeld += ClothFarHold(g_comp[i], true);
    g_freeze = 0;
    bool oneEach = walkHeld == 3 && !ClothFarHold(g_comp[5], true);  // the near one is the game's; nothing new is held
    for (int i = 1; i <= 3; ++i) oneEach = Frame(30.0) && g_builds == i && oneEach;
    c = ClothFarTestRead();
    Check(oneEach && c.off == 3 && c.walk == 1 && c.held == 0 && !Frame(30.0),
          "clothfar: switched off in a menu: the walk at its close does not build the far pieces all at once; one a frame after it");
    // gone, unregistered, another mesh without clothing data: forgotten
    Setup();
    for (int i = 0; i < 4; ++i) Create(i);
    g_dead = g_comp[0];
    g_comp[1][0x8C] = 0;
    const bool lost = !ClothFarHold(g_comp[2], false);
    *reinterpret_cast<int32_t*>(g_mesh[1] + 0x450) = 0;
    *reinterpret_cast<uint8_t**>(g_comp[3] + 0x30) = g_mesh[1];
    Frame(8.0);
    c = ClothFarTestRead();
    Check(lost && c.held == 0 && c.gone == 4 && g_builds == 0, "clothfar: a component gone, unregistered or without clothing data is forgotten");
    // the key off, or pacing off: what is held is built one a frame, nothing more is held
    Setup();
    for (int i = 0; i < 3; ++i) Create(i);
    SetClothBuildFar(0);
    const bool d1 = Frame(30.0) && g_builds == 1;
    SetClothBuildFar(1);
    g_pacing = 0;
    const bool d2 = Frame(30.0) && g_builds == 2 && Frame(30.0) && g_builds == 3;
    Check(d1 && d2 && ClothFarTestRead().off == 3, "clothfar: switched off (or pacing off): what is held is built one a frame");
    // the time of the builds passed on; first builds far away outside a create are counted
    Setup();
    ClothFarBuilt(g_comp[0], true, 5.0);  // no simulation came of it
    const bool zero = ClothFarCreateBuildMs() == 0.0;
    *reinterpret_cast<void**>(g_comp[0] + 0xCA0) = g_comp;
    ClothFarBuilt(g_comp[0], true, 5.0);
    ClothFarBuilt(g_comp[0], false, 2.0);
    Check(zero && ClothFarCreateBuildMs() == 7.0 && ClothFarTestRead().outside == 1,
          "clothfar: the time of builds passed on is summed; far first builds outside a create are counted");
    // lab: hold at any distance; no jump without having been beyond 60 m
    Setup();
    ClothFarTestAny(true);
    At(0, 10.0);
    At(1, 10.0);
    const bool any = Create(0) && Create(1) && g_builds == 0;
    Check(any && Frame(8.0) && g_builds == 1 && Frame(8.0) && g_builds == 2 && ClothFarTestRead().force == 2,
          "clothfar: lab any distance: held near too, then one a frame");
    ClothFarTestSetup(nullptr, nullptr, nullptr);

    // through the entry hook of UnfreezeClothSkip: a held call does not reach the game's function, the registry has it
    {
        UnfreezeClothTestFns f{reinterpret_cast<void*>(&FakeBuild), reinterpret_cast<void*>(&FakeMesh), reinterpret_cast<void*>(&FakeMakeWeak),
                               reinterpret_cast<void*>(&FakeGetWeak), nullptr, 0xCA0, 0x450, 0x13C, 0x98, 0x218, 4};
        Setup();
        UnfreezeClothTestSetup(f);
        ClothFarCreateBegin();
        UnfreezeClothTestRecreate(g_comp[0]);
        const bool notCalled = g_builds == 0 && UnfreezeClothTestRegistry() == 1;
        At(1, 40.0);
        UnfreezeClothTestRecreate(g_comp[1]);
        ClothFarCreateEnd();
        Check(notCalled && g_builds == 1 && UnfreezeClothTestRegistry() == 2 && ClothFarTestRead().held == 1,
              "clothfar: through the entry hook: held = the game's function not called but registered; near = called");
        UnfreezeClothTestReset();
        ClothFarTestSetup(nullptr, nullptr, nullptr);
    }
}
}  // namespace cfar
