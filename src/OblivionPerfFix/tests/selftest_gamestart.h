// The game starts late (#128, reported by MikalaiKryvusha, whose test in PR #129 the clouds' part and the made name table
// follow), included by selftest.cpp. The mapped exe is a game that has not started: no C runtime, no name table. While it is
// like that, the monitor thread's rounds of every fix that needs names run with the exe's code made not executable: one call
// into the game ends in an access violation, which is caught and counted. Then a name table is made in the mapped .data and
// each of them takes it in one round.
#pragma once

namespace gamestart {

static bool g_execFault = false;
static int Caught(const EXCEPTION_RECORD* e)
{
    g_execFault = e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && e->NumberParameters >= 2 && e->ExceptionInformation[0] == 8;
    return EXCEPTION_EXECUTE_HANDLER;
}
enum Ran { kRan, kCalledTheGame, kFault };
static Ran Round(void (*tick)())
{
    __try {
        tick();
        return kRan;
    } __except (Caught(GetExceptionInformation()->ExceptionRecord)) {
        return g_execFault ? kCalledTheGame : kFault;
    }
}

static void CallTheGame()  // what 2.0.2 did: FName(name, FNAME_Find)
{
    static void* ctor = opf::FindFNameCtor();
    uint64_t id = 0;
    if (ctor) reinterpret_cast<uint64_t* (*)(uint64_t*, const wchar_t*, int)>(ctor)(&id, L"None", 0);
}

static void Run()
{
    using namespace opf;
    printf("\nThe game starts late (#128): nothing of the game is called before its name table exists\n");
    const GameModule& game = Game();
    Check(!FindFNamePool(game), "late start: the mapped exe has no name table (its main thread never ran)");

    // the looks: one a round for 120 rounds, then every tenth, without an end
    static uint8_t block[16] = {0, 1, 'N', 'o', 'n', 'e'};  // the entry "None": header 0x0100 = length 4 << 6
    const uint64_t none = reinterpret_cast<uint64_t>(block);
    const uint64_t made[5] = {0, 1 | 2ull << 32, none, none, 0};  // lock, {block 1, cursor 2}, Blocks[0..2]
    {
        static uint64_t fakeData[16];
        GameModule fake;
        fake.data.begin = reinterpret_cast<uint8_t*>(fakeData);
        fake.data.end = reinterpret_cast<uint8_t*>(fakeData + 16);
        GameNames n;
        for (int i = 0; i < 300; ++i) GameNamesStep(n, fake);
        const bool nothing = !n.pool && n.looks == 300;
        memcpy(fakeData, made, sizeof made);
        for (int i = 0; i < 9; ++i) GameNamesStep(n, fake);
        const bool between = !n.pool;
        GameNamesStep(n, fake);
        Check(nothing && between && n.pool == reinterpret_cast<uint8_t*>(fakeData),
              "late start: after 120 rounds without a table it is still looked for, every tenth round");
        GameNames m;
        GameNamesStep(m, fake);
        Check(m.pool == reinterpret_cast<uint8_t*>(fakeData) && m.looks == 1, "late start: an ordinary start finds the table in the first round");
    }

    // which fixes the test has installed on the mapped exe (a fix not found has had its FAIL line already)
    uint8_t* stub = nullptr;
    void** slot = nullptr;
    void* hook = nullptr;
    const bool compass = CompassHeadingInstalledInfo(&stub), horse = HorseTurnInstalledInfo(&slot, &hook);
    WaterVolumeDryGroundInfo wi;
    const bool water = WaterVolumeDryGroundState(&wi, nullptr);
    if (compass) SetCompassMountedHeadingFix(true);
    if (horse) SetHorseTurnDeadBand(3);
    SeparableSkinTestSetup(nullptr, nullptr, nullptr);

    // before: no name table, the exe's code not executable
    GameNamesTestReset();
    uint8_t* const text = const_cast<uint8_t*>(game.text.begin);
    const size_t textSize = static_cast<size_t>(game.text.end - game.text.begin);
    DWORD old = 0;
    if (!VirtualProtect(text, textSize, PAGE_READONLY, &old)) {
        Check(false, "late start: the mapped exe's code can be made not executable");
        return;
    }
    const Ran control = Round(&CallTheGame);
    const Ran names = Round(&GameNamesTick);
    const Ran clouds = Round(&CloudEmptyLayerTick);
    const Ran comp = Round(&CompassMountedHeadingTick);
    const Ran turn = Round(&HorseTurnDeadBandTick);
    const Ran dry = Round([] { WaterVolumeDryGroundNames(); WaterVolumeDryGroundTick(); });
    static bool mapTook, menuTook, waterTook;
    mapTook = menuTook = waterTook = false;
    const Ran map = Round([] { mapTook = MapIconKeepTestTick(); });
    const Ran menu = Round([] { menuTook = MenuLoadKeepTestTick(); });
    const Ran skin = Round([] { SetSeparableSkinAbove4K(true); });
    const Ran gpuScene = Round([] { SetGpuSceneParallelUpload(true); });
    const int cloudCalls = CloudLayerTestTickCalls();
    DWORD now = 0;
    VirtualProtect(text, textSize, PAGE_EXECUTE_READ, &now);
    Check(control == kCalledTheGame, "late start: the trap works (a call of the game's FName constructor is caught)");
    if (names || clouds || comp || turn || dry || map || menu || skin || gpuScene)
        printf("  late start: names %d, clouds %d, compass %d, horse %d, water %d, map %d, menu %d, skin %d, gpu scene %d (1 = called the game, 2 = another fault)\n",
               names, clouds, comp, turn, dry, map, menu, skin, gpuScene);
    Check(!names && !clouds && !comp && !turn && !dry && !map && !menu && !skin && !gpuScene,
          "late start: before the name table exists no round calls the game (clouds, compass, horse, water, map, menus, skin, GPU scene)");
    Check(!GameNamePool() && !GameHasStarted() && !GameNamesRound() && !mapTook && !menuTook && cloudCalls == 0,
          "late start: before the name table exists nobody has one, and FName's constructor is not called");

    // after: a table in the mapped .data
    uint8_t* const at = const_cast<uint8_t*>(game.data.begin);
    uint8_t kept[sizeof made];
    if (!VirtualProtect(at, sizeof made, PAGE_READWRITE, &old)) {
        Check(false, "late start: the mapped .data can be written");
        return;
    }
    memcpy(kept, at, sizeof made);
    memcpy(at, made, sizeof made);
    GameNamesTick();
    Check(GameNamePool() == at && GameHasStarted() && GameNamesRound() == 2, "late start: the round after the table is there finds it (round 2)");
    Check(CloudLayerTestTickCalls() > 0, "late start: then the clouds' names are looked up");
    Check(MapIconKeepTestTick() && MenuLoadKeepTestTick(), "late start: then the kept map icons and the kept menu files have the names, however late");
    if (water) Check(WaterVolumeDryGroundTestTick(), "late start: then the water fix has the names");
    if (compass) Check(CompassHeadingTestTick(), "late start: then the compass has the names");
    if (horse) Check(HorseTurnTestTick(), "late start: then the ridden horse has the names");
    memcpy(at, kept, sizeof made);
    VirtualProtect(at, sizeof made, old, &now);
    GameNamesTestReset();
    if (compass) SetCompassMountedHeadingFix(false);
    if (horse) SetHorseTurnDeadBand(0);
}

}  // namespace gamestart
