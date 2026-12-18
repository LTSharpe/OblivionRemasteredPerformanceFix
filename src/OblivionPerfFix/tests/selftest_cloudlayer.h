// CloudEmptyLayerFix self-test (worker cloudfix 2026-12-16, S-118), included by selftest.cpp: the function that fills a
// material's parameter block found once on the mapped exe with the places of its data; the fingerprint of a made set against
// the number of the offline script; the rule on that set's buffer (key 0 bit for bit, an empty layer, a storm, coverages above 0,
// a material that is not the known one, a moved place); the entry jump, its stub and trampoline.
#pragma once

namespace cloudlayer {

static void Run(const GameModule& game)
{
    using namespace opf;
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
