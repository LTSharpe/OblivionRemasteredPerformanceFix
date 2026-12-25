// CloudEmptyLayerFix self-test (worker cloudfix 2026-12-16, S-118), included by selftest.cpp: the function that fills a
// material's parameter block found once on the mapped exe with the places of its data; the fingerprint of a made set against
// the number of the offline script; the rule on that set's buffer (key 0 bit for bit, an empty layer, a storm, coverages above 0,
// a material that is not the known one, a moved place); the entry jump, its stub and trampoline; the monitor tick before
// and after the game's name table exists.
#pragma once

namespace cloudlayer {

// The monitor tick calls the game only once the name table exists. The mapped exe has none (its main thread never ran, as in
// a start through obse64_loader whose other loaders take long); then one is made in its .data and taken away again.
static void Tick()
{
    using namespace opf;
    Check(!FindFNamePool(Game()), "cloudlayer: the mapped exe has no name table (the game has not started)");
    Check(CloudLayerTestTickCalls() == 0, "cloudlayer: a tick before the name table exists does not call the game");
    static uint8_t block[16] = {0, 1, 'N', 'o', 'n', 'e'};  // the entry "None": header 0x0100 = length 4 << 6
    const uint64_t none = reinterpret_cast<uint64_t>(block);
    const uint64_t made[5] = {0, 1 | 2ull << 32, none, none, 0};  // lock, {block 1, cursor 2}, Blocks[0..2]
    uint8_t* const at = const_cast<uint8_t*>(Game().data.begin);
    uint8_t kept[sizeof made];
    DWORD old = 0;
    if (!VirtualProtect(at, sizeof made, PAGE_READWRITE, &old)) {
        Check(false, "cloudlayer: the mapped .data can be written");
        return;
    }
    memcpy(kept, at, sizeof made);
    memcpy(at, made, sizeof made);
    Check(FindFNamePool(Game()) == at, "cloudlayer: the made name table is found");
    Check(CloudLayerTestTickCalls() > 0, "cloudlayer: a tick with the name table looks the names up");
    memcpy(at, kept, sizeof made);
    VirtualProtect(at, sizeof made, old, &old);
}

static void Run(const GameModule& game)
{
    using namespace opf;
    Tick();
    uint8_t* fill = nullptr;
    const char* const why = CloudLayerFind(game, &fill);
    printf("  cloudlayer: %s\n", why ? why : "found");
    Check(!why && fill, "cloudlayer: the function that fills a material's parameter block found once, its data at the known places");
    if (fill && game.timeDateStamp == 0xF19077A4u)
        Check(fill - game.base == 0x33AF450, "cloudlayer: exe+0x33AF450 (Steam 19115871)");
    Check(CloudLayerTestFingerprint() == 0xE6E398FD93C9F167ull, "cloudlayer: the fingerprint of a made set = the offline script's");
    const int logic = CloudLayerTestLogic();
    if (logic) printf("  cloudlayer: failed cases 0x%X\n", logic);
    Check(logic == 0, "cloudlayer: the rule on a made set (only an empty layer is changed, only its coverage and altitude)");
    if (!fill) return;
    uint8_t before[16];
    memcpy(before, fill, sizeof before);
    if (!Installed(InstallCloudEmptyLayerFix(true), "CloudEmptyLayerFix (installs on the mapped exe)")) return;
    const uint8_t* const stub = fill[0] == 0xE9 ? RipTarget(fill, 1, 5) : nullptr;
    Check(stub && fill[5] == 0x90 && memcmp(fill + 6, before + 6, sizeof before - 6) == 0,
          "cloudlayer: the entry's 6 bytes are a jump and a nop, the rest unchanged");
    if (!stub) return;
    const uint8_t* const tramp = stub - 32;
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* back = nullptr;
    memcpy(&back, tramp + 12, 8);
    Check(memcmp(stub, jmpAbs, 6) == 0 && memcmp(tramp, before, 6) == 0 && memcmp(tramp + 6, jmpAbs, 6) == 0 && back == fill + 6,
          "cloudlayer: the stub jumps to the hook; the trampoline runs the moved bytes and returns behind them");
    MEMORY_BASIC_INFORMATION mi{};
    Check(VirtualQuery(stub, &mi, sizeof mi) && mi.Protect == PAGE_EXECUTE_READ, "cloudlayer: the stub's page is read-execute");
    Check(InstallCloudEmptyLayerFix(true), "cloudlayer: a second install finds it in place");
}

}  // namespace cloudlayer
