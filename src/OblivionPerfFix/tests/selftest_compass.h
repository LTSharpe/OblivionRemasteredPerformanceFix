// CompassMountedHeadingFix self-test (worker s105 2026-12-02, S-105), included by selftest.cpp: the discovery on the mapped
// exe (the compass setter and its offsets, the bridge's tail jump, the controller's offset function with its POV / pawn /
// camera / view-model / root / rotation offsets and its two offset-setter calls, the old engine's HUD heading: the player
// singleton, the cell's interior bit, the look offset and heading of the vfunc), the install (the three rel32 re-points lead
// to the stubs; the stubs' page read-execute; the offset stub passes rdi in r8), and the maths: FQuat::Rotator's yaw on known
// rotations, the target heading on the 11-23 dump's sample and its wrap at 0 / 360.
#pragma once
namespace cmps {

static void Run(const GameModule& game)
{
    CompassHeadingInfo d{};
    const bool found = CompassHeadingDiscover(game, &d);
    Check(found && d.setterMatches == 1 && d.offsetFnMatches == 1 && d.hudMatches == 1,
          "CompassMountedHeadingFix: the compass setter, its bridge, the offset function and the HUD heading found once");
    Check(d.valueOff == 0xE4 && d.offsetOff == 0xE8, "CompassMountedHeadingFix: CompassDirectionValue +0xE4, ThirdPersonCompassOffset +0xE8");
    Check(d.povOff == 0x97A && d.pawnOff == 0x95C && d.camOff == 0x9B8 && d.vmOff == 0x9DC && d.rootOff == 0x1A0 && d.quatOff == 0x260,
          "CompassMountedHeadingFix: POV +0x97A, pawn +0x95C, camera +0x9B8, view model +0x9DC, root +0x1A0, world rotation +0x260");
    Check(d.cellOff == 0x80 && d.interiorOff == 0x79 && d.lookOff == 0x8E4 && d.rotZOff == 0x60 && d.vfOff == 0x430,
          "CompassMountedHeadingFix: player cell +0x80 (interior bit at +0x79), look +0x8E4, heading +0x60, vfunc +0x430");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(d.setter - game.base == 0x492C200 && d.bridgeJmp - game.base == 0x476D9F0 && d.offsetFn - game.base == 0x487E3C0 &&
                  d.tailCall - game.base == 0x487E6D8 && d.zeroCall - game.base == 0x487E71C &&
                  d.offsetSetter - game.base == 0x49378E0 && d.weakGet - game.base == 0x1126290 &&
                  d.isValid - game.base == 0x1126460 && d.playerSlot - game.base == 0x941F708 && d.lookFn - game.base == 0x65F8DE0,
              "CompassMountedHeadingFix: setter exe+0x492C200, bridge jmp exe+0x476D9F0, offset function exe+0x487E3C0 (calls "
              "+0x487E6D8 / +0x487E71C -> exe+0x49378E0), weak Get / IsValid, player exe+0x941F708, look vfunc exe+0x65F8DE0 (build 19115871)");

    // ---- the maths ----
    auto nearly = [](double a, double b, double eps) { return std::fabs(a - b) <= eps; };
    const double r = 3.14159265358979323846 / 180.0;
    auto yawQ = [&](double deg) { return CompassYawFromQuat(0, 0, std::sin(deg * r / 2), std::cos(deg * r / 2)); };
    Check(nearly(yawQ(0), 0, 1e-9) && nearly(yawQ(90), 90, 1e-9) && nearly(yawQ(-134.598), -134.598, 1e-9) && nearly(std::fabs(yawQ(180)), 180, 1e-9),
          "CompassMountedHeadingFix: FQuat::Rotator's yaw of pure yaw rotations (0, 90, -134.598, 180)");
    {
        // yaw 30 then pitch -20 (a camera looking down): the yaw stays 30
        const double cy = std::cos(30 * r / 2), sy = std::sin(30 * r / 2), cp = std::cos(-20 * r / 2), sp = std::sin(-20 * r / 2);
        // UE FRotator::Quaternion with roll 0
        const double qX = sp * sy, qY = -sp * cy, qZ = cp * sy, qW = cp * cy;  // X = SP*SY, Y = -SP*CY, Z = CP*SY, W = CP*CY
        Check(nearly(CompassYawFromQuat(qX, qY, qZ, qW), 30, 1e-9), "CompassMountedHeadingFix: the yaw of a pitched camera is its yaw");
    }
    // the 11-23 dump: camera -134.598, offset 33.345, look 0 -> H' = 282.057 (the game's H 282.043 = horse -167.957 + 90),
    // compass = H' + offset = 315.402 = camera + 90 + 360
    const float h = CompassTargetHeading(-134.598, 0.0, 33.345f);
    Check(nearly(h, 282.057, 1e-3) && nearly(static_cast<double>(h) + 33.345, 315.402, 1e-3),
          "CompassMountedHeadingFix: the dump's sample: H' = camera + 90 - offset, compass = camera + 90");
    Check(nearly(CompassTargetHeading(-89.9, 0.0, 0.0f), 0.1, 1e-4) && nearly(CompassTargetHeading(-90.0, 0.0, 0.0f), 0.0, 1e-9) &&
              nearly(CompassTargetHeading(-90.1, 0.0, 0.0f), 359.9, 1e-4) && nearly(CompassTargetHeading(269.95, 0.0, 0.0f), 359.95, 1e-4),
          "CompassMountedHeadingFix: the heading wraps to [0, 360) at 0 / 360");
    Check(nearly(CompassTargetHeading(170.0, 0.0, -150.0f), 50.0, 1e-4) && nearly(CompassTargetHeading(-170.0, 0.0, 179.0f), 101.0, 1e-4),
          "CompassMountedHeadingFix: offsets of either sign (H' + offset == camera + 90 mod 360)");
    Check(nearly(CompassTargetHeading(0.0, 1.5707963267948966, 0.0f), 180.0, 1e-4) && nearly(CompassTargetHeading(0.0, -1.5707963267948966, 0.0f), 0.0, 1e-4),
          "CompassMountedHeadingFix: the seated look offset kept (+-90 degrees)");
    Check(CompassTargetHeading(-90.0 - 1e-9, 0.0, 0.0f) < 360.0f, "CompassMountedHeadingFix: never 360 after rounding to float");
    if (!found) return;

    // ---- the install on the mapped exe ----
    if (!Installed(InstallCompassMountedHeadingFix(true), "CompassMountedHeadingFix (installs on the mapped exe)")) return;
    uint8_t* stub = nullptr;
    Check(CompassHeadingInstalledInfo(&stub) && stub, "CompassMountedHeadingFix: installed");
    Check(d.tailCall[0] == 0xE8 && RipTarget(d.tailCall, 1, 5) == stub && d.zeroCall[0] == 0xE8 && RipTarget(d.zeroCall, 1, 5) == stub,
          "CompassMountedHeadingFix: both offset-setter calls go to the offset stub");
    Check(d.bridgeJmp[0] == 0xE9 && RipTarget(d.bridgeJmp, 1, 5) == stub + 0x20, "CompassMountedHeadingFix: the bridge's tail jump goes to the bridge stub");
    Check(stub[0] == 0x49 && stub[1] == 0x89 && stub[2] == 0xF8 && stub[3] == 0xFF && stub[4] == 0x25 && stub[0x20] == 0xFF && stub[0x21] == 0x25,
          "CompassMountedHeadingFix: the offset stub passes rdi (the controller) in r8, both stubs jump on to our hooks");
    MEMORY_BASIC_INFORMATION mi{};
    Check(VirtualQuery(stub, &mi, sizeof mi) && mi.Protect == PAGE_EXECUTE_READ, "CompassMountedHeadingFix: the stubs' page is read-execute");
    Check(InstallCompassMountedHeadingFix(true), "CompassMountedHeadingFix: a second install finds it in place");
}

}  // namespace cmps
