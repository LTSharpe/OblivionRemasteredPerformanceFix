// CharPageAhead self-test (charpage 2026-12-23, S-051), included by selftest.cpp: the three places on the mapped exe (build 19115871), really
// installed and called with fakes behind them, HdrMenuRows' look-up of SpawnObject before and after our redirect, the rule for settings
// commands, a changed byte = not found, everything taken out again; then the set's schedule, hand-out and letting go with fakes.
#pragma once
namespace charpage {

using namespace opf;
struct Text {
    const wchar_t* data;
    int32_t num, max;
};
static int g_spawns = 0, g_runs = 0;
static void* Spawn(void* cls, void* outer) { return ++g_spawns, static_cast<uint8_t*>(cls) + reinterpret_cast<uintptr_t>(outer); }
static void* Run_(void* world, const void*, void* controller, uint8_t log) { return ++g_runs, world && !controller && log == 1 ? world : nullptr; }

inline void Run(const GameModule& game)
{
    uint8_t *create = nullptr, *target = nullptr;
    const char* const miss = MenuPageAheadDiscover(game, &create);
    uint8_t* const call = SpawnObjectCallSite(&target);
    uint8_t* const run = SettingsCommandCall(game);
    Check(call == game.base + 0x31DCB91 && target == game.base + 0x31C1860, "character page ahead: scripts' SpawnObject call at exe+0x31DCB91 to exe+0x31C1860");
    Check(run == game.base + 0x48F80E8 && RipTarget(run, 1, 5) == game.base + 0x3295010, "character page ahead: the settings command's call at exe+0x48F80E8 to exe+0x3295010");
    Check(!miss && WidgetInitializeFind(game, create) == 0x318 && WidgetInitializeFind(game, create + 0x1000) == 0,
          "character page ahead: UUserWidget::Initialize at +0x318 of the function table, read inside CreateInstanceInternal only");
    if (!call || !run || miss) return;
    uint8_t* probe[2] = {};
    uint8_t stock[2][5], probeStock[2][18];
    memcpy(stock[0], call, 5), memcpy(stock[1], run, 5);
    (void)probe, (void)probeStock;
    const uint8_t odd = 0x90;  // a changed byte in front of a call: not found, nothing patched
    const uint8_t was = run[-1];
    WriteCode(run - 1, std::span<const uint8_t>(&odd, 1));
    Check(SettingsCommandCall(game) == nullptr, "character page ahead: another settings setter is not taken");
    WriteCode(run - 1, std::span<const uint8_t>(&was, 1));

    Check(!InstallCharPageAhead(true, nullptr) && memcmp(call, stock[0], 5) == 0 && memcmp(run, stock[1], 5) == 0, "character page ahead: not without the hook of the page's create");
    Check(!CharPageInstalled() && CharPageLiveSwitchTest(1) == 0 && LogContains("[charpage] CharPageAhead is on in the ini, but it was not installed"),
          "character page ahead: switched on live without its start-up install it stays off, with one line in the log");
    Check(!InstallSettingsCount(false) && memcmp(run, stock[1], 5) == 0, "settings count: not once the game's code runs");
    const uint32_t openings = MapIconAheadSettings();
    MenuPrebuildTestSettingsTake();
    Check(SettingsChangeCounted() || MapIconAheadSettings() == openings + 1, "settings count: without it every opening of the settings page counts for MapIconAhead, as before");
    Check(InstallSettingsCount(true) && SettingsChangeCounted() && memcmp(run, stock[1], 5) != 0 && memcmp(call, stock[0], 5) == 0 && !CharPageInstalled(),
          "settings count: installed alone for MapIconAhead, the object call untouched");
    uint8_t once[5];
    memcpy(once, run, 5);
    Check(InstallSettingsCount(true) && memcmp(run, once, 5) == 0, "settings count: a second install changes nothing");
    Check(InstallCharPageAhead(true, create) && memcmp(call, stock[0], 5) != 0 && memcmp(run, stock[1], 5) != 0 && SpawnObjectKnown() && WidgetInitializeSlot() == 0x318 && SettingsChangeCounted(),
          "character page ahead: installed");
    Check(CharPageInstalled() && CharPageLiveSwitchTest(1) == 1 && CharPageLiveSwitchTest(0) == 0, "character page ahead: installed, it switches live");
    uint8_t* behind = nullptr;
    HdrMenuInfoOut h{};
    Check(SpawnObjectCallSite(&behind) == call && behind == target && SpawnObjectBehind(create) == create && FindHdrMenu(&h) && h.spawnObject == target,
          "character page ahead with HdrMenuRows: SpawnObject is found behind our redirect too (either order)");
    CharPageSitesTestFakes(&Spawn, &Run_);
    g_spawns = g_runs = 0;
    const auto spawn = reinterpret_cast<void* (*)(void*, void*)>(RipTarget(call, 1, 5));
    Check(spawn(create, reinterpret_cast<void*>(8)) == create + 8 && g_spawns == 1, "character page ahead: with the key off a script's object is the game's");
    const auto command = reinterpret_cast<void* (*)(void*, const void*, void*, uint8_t)>(RipTarget(run, 1, 5));
    const auto say = [&](const wchar_t* text) {
        const int n = static_cast<int>(wcslen(text)) + 1;
        const Text t{text, n, n};
        const uint32_t before = SettingsChangeCount();
        const int runs = g_runs;
        const bool went = command(create, &t, nullptr, 1) == create && g_runs == runs + 1;
        return went ? static_cast<int>(SettingsChangeCount() - before) : -1;
    };
    SettingsCommandTestReset();
    Check(say(L"culture=en") == 1 && say(L"culture=en") == 0 && say(L"culture=de") == 1 && say(L"culture=de") == 0, "settings rule: the language counts when it changes, not at every look at its page");
    Check(say(L"Altar.GeneralFontSize 1") == 1 && say(L"altar.generalfontsize 1") == 0 && say(L"Altar.GeneralFontSize 2") == 1 && say(L"Altar.GeneralFontSize 1") == 1,
          "settings rule: any other setting counts at first sight and at every other value");
    Check(say(L"r.ScreenPercentage 60") == 0 && say(L"sg.ShadowQuality 3") == 0 && say(L"t.MaxFPS 60") == 0 && say(L"Altar.GraphicsOptions.Brightness 1") == 0 && say(L"Altar.DLSS.Enabled 1") == 0 &&
              say(L"Altar.UpscalingMethod 2") == 0,
          "settings rule: picture settings never count, and every command still runs");
    // MapIconAhead's own count, by the real rule (no test value): a settings page that is built changes nothing (Esc builds it every time), a setting
    // that could touch a marker counts once, sound and the like never
    const auto marker = [&](const wchar_t* text) {
        const uint32_t before = MapIconAheadSettings();
        return say(text) == 1 ? static_cast<int>(MapIconAheadSettings() - before) : -1;
    };
    const uint32_t spares = MapIconAheadSettings(), takes = MenuPrebuildSettingsEpoch();
    MenuPrebuildTestSettingsTake();
    Check(MenuPrebuildSettingsEpoch() == takes + 1 && MapIconAheadSettings() == spares, "settings count: Esc (the settings page is built) does not count for MapIconAhead");
    Check(marker(L"Altar.GeneralFontSize 3") == 1 && marker(L"culture=fr") == 1 && marker(L"Altar.SomethingNew 1") == 1 && SettingsCommandMattersToMarker(nullptr, 0),
          "settings count: text size, language and an unknown setting count for MapIconAhead");
    Check(marker(L"Altar.Audio.MasterVolume 0.5") == 0 && marker(L"altar.audio.mastervolume 0.6") == 0 && marker(L"Altar.InvertMouseYAxis 1") == 0 && marker(L"Altar.MouseCameraVerticalSensitivity 2") == 0 &&
              marker(L"Altar.ControllerAimCameraSensitivity 2") == 0 && marker(L"Altar.DeltaCursorSize 2") == 0 && marker(L"Altar.BloodVFXVisibility 0") == 0 && marker(L"Altar.SubtitleFontSize 2") == 0 &&
              marker(L"Altar.Subtitle.Visibility 1") == 0 && marker(L"Altar.FirstPersonFOV 90") == 0,
          "settings count: sound, camera, mouse, pad, blood and subtitle settings do not count for MapIconAhead, but still for the Character page");
    Check(say(L"rx.Something 1") == 1 && SettingsCommandMatters(nullptr, 0), "settings rule: a like name or an unreadable text counts");
    CharPageSitesTestFakes(reinterpret_cast<void* (*)(void*, void*)>(target), reinterpret_cast<void* (*)(void*, const void*, void*, uint8_t)>(game.base + 0x3295010));
    WriteCode(call, stock[0]), WriteCode(run, stock[1]);
    Check(SpawnObjectCallSite(&behind) == call && behind == target && SettingsCommandCall(game) == run, "character page ahead: taken out again");
    const int steps = CharPageAheadTestSteps();
    Check(steps == 0, "character page ahead (CharPageAhead) with fakes: two image records; learnt at an opening and at a tab click; page then rows behind a loading screen, in quiet menu frames "
                      "(System too, not beside a question) and rows in calm world frames; handed out only for the same create and the same page; every change = the game's own; unused rows go when the "
                      "menu gives its page up; memory limit; one piece per frame with the map's");
}

}  // namespace charpage
