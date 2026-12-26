// Shared declarations: the version string, the ini settings (Config, with each fix's default), the pattern
// search and memory-write helpers (mem.cpp), and the entry points each fix file exports to main.cpp.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

struct ID3D12Device;  // d3d12.h

// ---- ini_custom.cpp ----
// The player's own OblivionPerfFixCustom.ini (optional, next to OblivionPerfFix.ini): every [section] key found there with
// a value wins over the shipped file, every other key is read from OblivionPerfFix.ini as before. All of the DLL's
// GetPrivateProfileIntW / GetPrivateProfileStringW reads go through these two (the macros below): a read of a file not
// named OblivionPerfFix.ini, and enumeration reads (a null section or key), go straight to Windows. No custom file: every
// read is the plain Windows read, as before.
namespace opf {
UINT IniInt(LPCWSTR section, LPCWSTR key, INT def, LPCWSTR file);
DWORD IniString(LPCWSTR section, LPCWSTR key, LPCWSTR def, LPWSTR out, DWORD size, LPCWSTR file);
void CustomIniReport(bool atStartup);  // after LogOpen (atStartup) and each second (MonitorThread): logs the file when it changed
void CustomIniWarnUnknown();           // end of Init: one warning per custom key / section this build has not read
size_t CustomIniKeysText(char* out, size_t cap);  // the overrides as "Section.Key=value ..." (crash report); 0 = none
int CustomIniOverrides();              // the number of overrides in effect now
void CustomIniTestSetCheckMs(unsigned ms);  // self-test: how often the file's stamp is checked (default 250 ms)
// MonitorThread's first step (not in DllMain): an OblivionPerfFixCustom.ini with every line commented out, created with
// CREATE_NEW next to `shippedIni` when there is none (an existing file is never opened for writing), so players see the
// option. Not while Run-Benchmark.ps1's OblivionPerfFixCustom.ini.benchmark-aside is there. Any failure: one log line.
bool CustomIniCreateTemplate(LPCWSTR shippedIni);
void CustomIniByRound(bool on);        // on: the file's content comes only from CustomIniTake (IniRound looks at the file)
bool CustomIniTake(LPCWSTR shippedIni, const std::string* bytes);  // the custom file's content (null: no file); true: it is new

// ---- ini_round.cpp ----
// MonitorThread's look at both files, once a round: each is read whole and compared with its last content. True: one of
// them changed (or this is the first look), so LoadConfig must run again. From then on the calling thread's reads of
// `shippedIni` are answered from a copy in memory, with Windows' answers; every other thread still asks Windows.
bool IniRound(LPCWSTR shippedIni);
// After that LoadConfig, on the same thread. False: Windows was asked (not our copy) and the file is no longer as IniRound found
// it, so the settings just read may be wrong: keep the old ones, IniRound says "changed" again once the file is readable.
bool IniRoundConfirm();
bool IniRoundWaits();  // same thread: a change was seen, but its keys can't be read yet (OblivionPerfFix.ini is not usable)
enum class IniCopy { NotMine, Missing, Found };  // NotMine: ask Windows
IniCopy IniCopyFind(LPCWSTR section, LPCWSTR key, LPCWSTR file, std::wstring* value);
void IniRoundTestReset(unsigned againMs, unsigned cutMs);  // self-test: forget everything; the wait before the second look (100 ms), how long a cut-off file must stay so (900 ms)
}  // namespace opf
#ifndef OPF_INI_CUSTOM_IMPL
#define GetPrivateProfileIntW ::opf::IniInt
#define GetPrivateProfileStringW ::opf::IniString
#endif

#define OPF_VERSION "2.1.0"
// The release label after the version (the tag is v<OPF_VERSION><OPF_RELEASE_SUFFIX>): in the log's first line and the DLL's
// version resource (build.ps1 reads both lines; CI checks the tag against OPF_VERSION).
#define OPF_RELEASE_SUFFIX ""

namespace opf {

// Process affinity, QPC conversion (frequency must be nonzero), and optional thread names.
unsigned UsableLogicalProcessors();
uint64_t QpcToMicroseconds(uint64_t ticks, uint64_t frequency);
void DescribeThread(HANDLE thread, const wchar_t* name);

// Waits on a thread that may not be running (a helper preempted on a busy core): spin for about 50 us, then block until
// the word changes, so this processor goes idle and the scheduler can run the awaited thread on it. SwitchToThread
// would only yield to threads already queued on this processor. The writer calls WakeWord after its store; the wake
// costs a call only while a waiter sleeps. Blocking is WaitOnAddress (looked up at run time; Sleep(0) polling without).
struct WaitGate {
    std::atomic<int> sleepers{0};
};
bool SpinPhase(int& spin, uint64_t& deadline);                      // true while the spin phase lasts (pauses once)
void BlockOnWord(volatile void* word, const void* seen, size_t size);  // returns when *word may differ from *seen
void WakeWordAll(volatile void* word);
template <class T> void WakeWord(std::atomic<T>& word, WaitGate& gate)
{
    std::atomic_thread_fence(std::memory_order_seq_cst);  // the caller's store before the sleeper check
    if (gate.sleepers.load(std::memory_order_relaxed) > 0) WakeWordAll(&word);
}
// Returns once done(word's value) holds; the value that satisfied it is returned.
template <class T, class Done> T WaitWord(std::atomic<T>& word, WaitGate& gate, Done done)
{
    int spin = 0;
    uint64_t deadline = 0;
    for (;;) {
        T v = word.load(std::memory_order_acquire);
        if (done(v)) return v;
        if (SpinPhase(spin, deadline)) continue;
        gate.sleepers.fetch_add(1, std::memory_order_seq_cst);
        v = word.load(std::memory_order_seq_cst);  // after the sleeper count: a writer that missed it is seen here
        if (done(v)) {
            gate.sleepers.fetch_sub(1, std::memory_order_relaxed);
            return v;
        }
        BlockOnWord(&word, &v, sizeof v);
        gate.sleepers.fetch_sub(1, std::memory_order_relaxed);
    }
}

// ---- log.cpp ----
void LogOpen(const wchar_t* path, int keepPrevious = 0, bool enabled = true);  // keepPrevious: earlier logs kept as <name>.1.log, .2.log, ...; enabled=false ([General] LogFile=0): nothing is written or renamed until a [gpucrash] line arrives
bool LogEnabled();  // false with LogFile=0
void LogClose();    // self-test only
void Log(const char* fmt, ...);
void LogGoAsync(uint8_t* exeBase);  // end of Init: a background thread writes the lines from here on; exeBase: guard the exe's TerminateProcess import
void LogFlush();                    // everything queued so far is in the file when this returns (crash dumps, self-test)
void LogCrashMode();                // a crash: flush, and every later line is written by its caller at once
void LogSetTee(void (*tee)(const char* line));   // this thread's Log lines are also copied to tee (nullptr: off); the GPU crash report
void LogSetSink(void (*sink)(const char* line));  // this thread's Log lines go to sink (nullptr: back to the log); CrashReport
// a crash / hang record's summary line: try-locks only (200 ms), written at once. crashMode: from then on every line is
// written by its caller (off for a message box and for a hang, after which the game may go on)
bool LogCrashTry(const char* text, bool crashMode = true);
// For blanking the Windows user name, the profile folder's name and the computer name in texts that players paste (log.cpp)
void ReadPrivateNames();             // LogOpen; self-test: again after a change of the environment
size_t PrivateNameAt(const wchar_t* p, bool* pc);  // length of the longest of them that p begins with (a whole word); 0: none
size_t UserFolderLength(const wchar_t* p);  // p = right after "\Users\": length of the folder's name, blanks in it included
size_t UserFolderLength(const char* p);     // the same for UTF-8
// p = a separator that begins "\\Users\\" or, on Linux (Proton), "/home/" or "/run/media/" (either separator): the length up to the name; else 0
size_t UserFolderStart(const wchar_t* p);
size_t UserFolderStart(const char* p);
std::wstring InsideGameFolder(const std::wstring& exePath, const std::wstring& path);  // path without the folder the game is in (its
                                                                                       // folders may hold a user name): for the log
void LogBeforeExit();               // the game ends now (TerminateProcess): the same as LogCrashMode
void LogProcessExit(bool otherThreadsEnded);  // DLL_PROCESS_DETACH; true (ExitProcess): no locks, writes the rest of an ended write too
void LogTestHoldWriter(bool hold);  // self-test: once this returns, the writer thread takes nothing while held
void LogTestSetCapacity(size_t bytes);  // self-test: a smaller queue (0 = the default)
bool LogTestAsync();                // self-test: lines go through the writer thread
bool LogTestEndedMidWrite(size_t written);  // self-test: the queue becomes a write that ExitProcess cut after `written` bytes

// ---- config.cpp ----
struct Config {
    bool boneUploadStores = true;      // BoneUploadStores
    bool atmosphereDirtyFilter = true; // AtmosphereDirtyFilter
    bool atmosphereLightFastPath = true; // AtmosphereLightFastPath (light fast path; needs AtmosphereDirtyFilter)
    bool atmosphereLightCloudPath = true; // AtmosphereLightFastPath: the sun's/moon's cloud values into their render proxy
    int rdgParallelTranslate = 2;      // RdgParallelTranslate: translate all RDG pass sets on worker threads (1 on, 0 off, 2 auto = on unless
                                       // the GPU has less than 9.5 GB: there video memory is the limit)
    bool rdgFrameFence = true;         // not in the shipped ini: RdgParallelTranslate orders each frame's start before its translates, so
                                       // buffer defrag can run with it (-0.2 GB of video memory;
                                       // used only while ViewRenameGuard is installed and on)
    int viewRenameGuard = 1;           // ViewRenameGuard: view creation vs pool defragmentation (UE-217692), installed at
                                       // start-up; 0 off, 1 on (lab: 2 count only, 3 repair counter UAVs too)
    int rdgSubmitBatch = 32;           // RdgSubmitBatch: command lists per GPU submission while parallel translate is on (0 = off)
    int rdgSubmitMaxAgeUs = 1000;      // not in the shipped ini: longest time a command list is held back
    int rdgSubmitBatchMacOff = 1;      // RdgSubmitBatchMacOff (S-128): 1 = RdgSubmitBatch acts as 0 under Wine on a Mac (or an unknown
                                       // host); start-up only. Public default 0 until release prep
    bool clothConfigCache = true;      // ClothConfigCache: skip the per-frame cloth config copy when nothing changed
    bool frozenClothStretchFix = true; // FrozenClothStretchFix: a frozen cloth's LOD change keeps its pose (game bug: stretched robes)
    bool npcFadeInNoRebuild = true;    // NpcFadeInNoRebuild: a character's fade-in dither value reaches the GPU without a render-state rebuild
    bool prepareCollisionBehindLoadingScreen = true;   // PrepareCollisionBehindLoadingScreen: hand a transition's new area to physics while still frozen (A-B clean, 2026-10-05)
    bool editorIdLookupGuard = true;   // NameLookupCrashGuard: name lookups skip freed name-table entries instead of crashing (game bug)
    bool trapCrashGuard = true;        // TrapCrashGuard: traps drop actors that no longer exist instead of crashing (game bug)
    bool horseFadeCrashGuard = true;  // HorseFadeCrashGuard: the camera forgets a faded horse that was destroyed (game bug, #38;
                                      // PR #62 by luisAzcuaga; on since 2.0.0)
    bool starlightWorldChangeFix = true;  // StarlightWorldChangeFix: the player's Light spell shines again after a door or world
                                          // change (game bug, #58; on since 2.0.0)
    bool starlightLoadFix = true;  // StarlightLoadFix: the player's Light spell stays lit after a save made while it ran is
                                   // loaded (game bug, #58; on since 2.0.0)
    bool persuasionSubtitleFix = true;  // PersuasionSubtitleFix: the persuasion reaction line drawn once, not twice, while the
                                        // in-game Subtitle Visibility option is on (game bug, #57; on since 2.0.0)
    bool ghostRemainsFix = true;  // GhostRemainsFix: a dead ghost's ectoplasm puddle is drawn where its remains came to
                                  // rest, not a metre beside them (game bug)
    bool taskMapReadGuard = true;  // TaskMapReadGuard: the old engine's task maps read or replace a node's task only while
                                   // the node is not being removed (game bug, S-109; on since 2.0.0); start-up
    bool pairedRefLoadedGuard = true;  // PairedRefLoadedGuard: a released reference's "actor loaded" reply skips its write
                                        // instead of crashing (our bug since 1.3.0-beta via CreatePreload, at a check the
                                        // game's code lacks; #65; off until the next release); start-up
    bool goneObjectCommandGuard = true;  // GoneObjectCommandGuard: four of the old engine's commands to the Unreal side skip
                                          // their call for an object that is gone instead of crashing (game bug at a check
                                          // its code lacks, #67, S-125; 0 until a release, lab ini 1); start-up
    bool padBluetoothFix = true;        // PadBluetoothFix: a DualShock 4 over Bluetooth works as a wired one (game bug, S-104;
                                        // on since 2.0.0); start-up
    bool riddenHorseRemovalFix = true;  // RiddenHorseRemovalFix (S-066): a removed horse the player still rides on the Unreal
                                         // side gets the game's undock request and does not take the player controller with
                                         // it (crash); on since 2.0.0
    bool activeEffectShaderAfterLoadFix = true;  // ActiveEffectShaderAfterLoadFix: an active effect's magic shader (a worn
                                            // enchantment's, a spell's) that already played out is not restarted by a load; the next key's hook
    bool effectShaderAfterLoadFix = true;   // EffectShaderAfterLoadFix (S-111): a script's magic shader that already played out
                                            // (e.g. the Mages Guild portal's lightning) is not started again for ever by a load
                                            // (game bug); on since 2.0.0; start-up, then live
    int dialogueSubtitlesSettingFixObsolete = -1;  // DialogueSubtitlesSettingFix, removed after 2.0.0 (it read an old-engine ini
                                                   // bool instead of the in-game option, #57): the ini value if present (one
                                                   // log line at start-up), -1 absent; nothing else
    int pairReleaseOnce = 1;           // PairReleaseOnce (game bug fix, on; findings crash4590f5c): guards/pair_race.cpp, a pairing
                                       // session's buffer ids released once (the destructor's), not twice; start-up only
    bool bowSneakAttackFix = true;     // BowSneakAttackFix (game bug fix, on; user 2026-10-31): one hit per player arrow, the old engine's with the Unreal side's sneak
                                       // multiplier (game bug: bow sneak attacks at 1x or hit twice)
    bool gateParentStateFix = true;   // GateParentStateFix (S-113): an Oblivion gate or its map marker left enabled under a disabled
                                      // enable parent (quest has not opened it) is disabled again (game bug); on since 2.0.0;
                                      // start-up, then live
    bool stuckEffectLookFix = true;   // StuckEffectLookFix (game bug fix #48; default off until it has been tested in play, then on; stuckfx2
                                       // 2026-11-20): guards/stuck_effect_look.cpp, a status effect's overlay look left on weapons,
                                       // the quiver or a dismounted rider after the effect ended is taken off (or the look under it
                                       // that is still showing put back)
    bool persuasionWheelResetFix = true;  // PersuasionWheelResetFix (S-130, s130fix 2026-12-09; game bug fix; default 0 until a
                                       // release): guards/persuasion_wheel_reset.cpp, the persuasion wheel readied for the
                                       // next round also after a round that left the disposition unchanged (start-up, then live)
    bool dialogueWeaponShadowFix = true;  // DialogueWeaponShadowFix (game bug fix): guards/dialogue_weapon_shadow.cpp, the end of a
                                       // conversation switches on only the weapon shadows its start switched off (in first person
                                       // the sheathed weapons cast none; start-up, then live)
    bool persuasionReturnLineFix = false;  // PersuasionReturnLineFix (game bug fix: the line said after a persuasion stays until Skip)
    bool mapTitleFix = true;          // MapTitleFix (maptitle, mapmargin 2026-12-15; game bug fix; default on
                                       // since 2.0.2): guards/map_title.cpp, the map's title line (area / date) sent again when
                                       // a map page follows the quest log (start-up, then live)
    bool switchLookRestoreFix = true;  // SwitchLookRestoreFix (S-120, GitHub #48 follow-up; game bug fix; gh48build 2026-12-07;
                                       // on since 2.0.1): guards/switch_look_restore.cpp, the Chameleon /
                                       // Invisibility look left on a character after two such effects overlapped is
                                       // restored to the materials it had before (start-up, then live)
    bool switchLookApplyFix = true;    // SwitchLookApplyFix (GitHub #107; game bug fix; on by default):
                                       // guards/switch_look_restore.cpp, a Chameleon / Invisibility fade-in that ended
                                       // without switching an actor's materials (one long frame during the fade: the
                                       // player's bow and arrows fully visible after a fast travel; or Invisibility
                                       // cast over Chameleon at some frame rates) makes the switch once while the
                                       // effect is on (live; needs SwitchLookRestoreFix's detours from start-up)
    bool worldSoundPositionFix = true;  // WorldSoundPositionFix (game bug fix GitHub #52; default off until it has been tested in play;
                                       // gh52build 2026-11-20): guards/world_sound_position.cpp, 15 sound containers the game's data
                                       // leaves without 3D panning (NPC torch lighting also without attenuation) get it at bank load
    bool swimSoundPositionFix = true;  // SwimSoundPositionFix (S-123, game bug fix found with GitHub #64; gh64build 2026-12-07; default 0
                                       // until a release): guards/swim_sound_position.cpp, a swimming NPC's strokes (char_fol_swim)
                                       // get the third-person 3D variant (switch default at bank load) instead of the player's 2D one
    bool waterVolumeDryGroundFix = true;  // WaterVolumeDryGroundFix (S-122, GitHub #64, PR #75 by luisAzcuaga; game bug fix; pr75fix
                                       // 2026-12-09; default 0 until a release): guards/water_volume_dry_ground.cpp, inside an inland
                                       // water volume of Tamriel with no water body around it a character is not in water (start-up, then live);
                                       // pr75fix2/3: characters only, and walking with under 2 uu of the capsule in the sea's volume is dry
    int waterVolumeDryGroundShallow = 0;  // lab key WaterVolumeDryGroundShallow: the sea-level band in tenths of a uu (0 = built-in 2.0), live
    int waterVolumeDryGroundBandBody = 0;  // lab key WaterVolumeDryGroundBandBody: 1 = the band also needs no water body around, live
    int waterVolumeDryGroundFoot = 1;     // lab key WaterVolumeDryGroundFoot: 0 = footsteps part off (2.0.1's answer), live (s122step)
    bool arrowHitSoundFix = true;     // ArrowHitSoundFix (game bug fix GitHub #52; default off until tested in
                                       // play): guards/arrow_hit_sound.cpp, an NPC's arrow hit is heard once, at
                                       // the hit (posted on the arrow, not on the shooter's weapon); player shots stock
    bool saveThumbLeftoverFix = true;  // SaveThumbLeftoverFix (game bug fix, on; user 2026-11-09, shot130q): saves/save_thumb_leftover.cpp,
                                       // a save's thumbnail binding on the menus' screenshot service removed once its callback ran
    bool menuShotRebindFix = true;    // MenuShotRebindFix (game bug fix, shotlistener 2026-12-11; public default 0 until the
                                       // release, lab ini 1): menus/menu_shot_rebind.cpp, the menus' screenshot service never
                                       // left bound twice to the engine's screenshot delegate (a container open did that)
    bool autosaveFollowsMenu = false;  // AutosaveFollowsMenu (game bug fix, OFF by default, user 2026-10-31: it removes the level-up
                                       // and quest autosaves while all four menu options are off): no level-up or scripted
                                       // autosave while every autosave option in the menu is off (game bug)
    bool havokPickWarningGuard = true; // HavokPickWarningGuard: the old engine's "Havok picks" warning box no longer stops the game (game bug)
    bool frameGenCrashGuard = true;    // FrameGenCrashGuard: FSR 3 frame generation waits for a free command list instead of crashing (AMD library)
    int objectReplaceGuard = 1;        // ObjectReplaceCrashGuard: an in-place object re-creation whose destroy kept its slot releases it instead of
                                       // the UObjectArray.cpp:234 fatal (game bug; start-up install, then live): 0 off, 1 on (lab: 2 log only)
    int psoCompileThreadPool = -1;     // PsoCompileThreadPool (default on since 1.2.0, user 2026-10-24): the PSO precompile and precache compile on UE's PSO thread pool, not the task
                                       // workers (game bug: with a cold driver cache the loading froze behind them; START-UP ONLY, and only
                                       // applied with TaskWaitDeadlockGuard=1 installed): 0 the game's (task workers), N threads,
                                       // -1 logical processors - 2 (at least 1)
    int psoCompileThreadPoolPriority = -1; // not in the shipped ini: the pool threads' EThreadPriority (-1 = UE's below normal, kept; 0 normal = the
                                           // task workers': with a cold cache the loading then competes with the pool, 21 s stalls instead of 4 s)
    int taskWaitDeadlockGuard = 1;     // TaskWaitDeadlockGuard (default on since 1.2.0): a task worker waiting for tasks is also woken by the reserve worker covering it,
                                       // not only by a trigger task that may never get a thread (game bug: the cold-cache deadlock; start-up
                                       // install, then live): 0 off, 1 on, 2 measure only (the game's wake-up timing, through the guard's own
                                       // wait; only 0 is the game's code). PsoCompileThreadPool keeps it at 1.
    bool frameGenAsyncCompute = true;  // FrameGenAsyncCompute: r.FidelityFX.FI.AllowAsyncWorkloads 1 at start-up (frame generation on its own GPU queue)
    bool frameGenCameraInfo = true;   // FrameGenCameraInfo: the camera desc for AMD's ML frame generation (SDK 2.x DLLs)
    int frameGenOffRaceFix = 2;        // FrameGenOffRaceFix (S-076): FG configures reach AMD one at a time; 1: an "on" overlapping the game's "off" is not passed on (live; on since 2.0.0); 2: also a late "on" (queued before the "off", run after it)
    int frameGenPacingTuning = 1;      // FrameGenPacingTuning: AMD's FG present pacing tuning (FSR 3.1.4 or SDK 2.x DLLs): 0 game's, 1 Set B but the driver's own swap chain left alone, 2 Set A, 3 Set B everywhere (1)
    bool displayModeCache = true;      // DisplayModeCache: GetMonitorsInfo reads each monitor's mode list once (checked each time)
    bool monitorNativeFromWindows = true;   // MonitorNativeFromWindows (game bug, on by default): a monitor's native
                                            // resolution from Windows' preferred mode, not the EDID's first timing (start-up only)
    bool fullscreenAllResolutions = false;  // FullscreenAllResolutions (OFF by default, user 2026-10-31: adds modes of other shapes and
                                            // above native; not needed for the reported bug): every mode of the monitor
                                            // in the fullscreen resolution list (start-up only)
    bool separableSkinAbove4K = true;   // SeparableSkinAbove4K (game bug fix, on; user 2026-10-31): r.SSS.Burley.Quality 0 while the
                                         // render is wider than 3840 (the magenta skin specks on ultrawides at DLAA); live
    bool screenshotFilterFast = true;  // MenuScreenshotFilter: the menu's same-size ImageResize of its screenshot, same bytes in SSE2
    int screenshotReadbackConvert = 1; // ScreenshotReadbackConvert: the screenshot readback's R10G10B10A2 -> FColor conversion in SSE2 (identical
                                       // bytes; start-up install, then live): 0 off, 1 on, 2 on + verify against the game's loop
    int screenshotParallel = 1;        // ScreenshotParallel: the menu screenshot's big copies (and MenuScreenshotFilter and ScreenshotReadbackConvert's loops) on helper threads,
                                       // ImageResize's zero fill skipped (same bytes; start-up install, then live): 0 off, 1 on
    int slotClickPayloadCopy = 1;      // SlotClickPayloadCopy (S-085): the Load / Save page's slot click copies the save's bytes 8 times;
                                       // 3 copies from dead vectors become moves, the copy into a no-op's capture chain an empty vector
                                       // (start-up install, then live): 0 off, 1 on (lab: 2 observe, 3 fix timed, 4 fix + helpers). Default 0 until the release
    bool restoreFsrAfterAltTab = true; // RestoreFsrAfterAltTab: FSR (and frame generation) back on when a menu up at focus gain closes
    bool questMenuGamepadAFix = true;  // QuestMenuGamepadAFix (game bug fix: the gamepad's A button works in both views of the Quests menu)
    bool hudWeaponIconFix = true;     // HudWeaponIconFix (game bug fix: the HUD's weapon slot shows the equipped weapon after a load, not the fist)
    bool waterReflectionFogFix = true;  // WaterReflectionFogFix (game bug fix, S-153, #123: a weaker dark copy of the bow in the water's reflection of far hills)
    int rayHitCloudShade = 1;          // RayHitCloudShade (game bug fix, S-153 / S-157): render/ray_hit_cloud_shade.cpp, 1 = the sun on what a ray hits is dimmed by the clouds as in the picture; start-up install, then live
    bool rayTracedLeavesFix = true;   // RayTracedLeavesFix (game bug fix, S-157: trees that lost their leaves for ray tracing get them back); read at start only
    // render/gpu_waste_skip.cpp (S-046): graphics card work without effect on the picture; all live
    int landscapeRtRefitSkip = 1;      // LandscapeRtRefitSkip: 1 = ground sections refitted for ray tracing only after a change (lab: 2, 3)
    int skyCaptureSpread = 0;          // SkyCaptureSpread: 1 = one face of the sky cube per frame (lab: 2 = also a rest after each finished cube)
    int engineAsyncComputeOff = 0;     // EngineAsyncComputeOff: 1 = no async compute passes while Lumen uses ray generation shaders (lab: 2 = always)
    int waterReflectionRayTraced = 0;  // WaterReflectionRayTraced (optional tweak; needs WaterReflectionFogFix): 0, 1 the water's whole reflection from ray tracing (2, not in the public texts: only beyond 280 m)
    bool fgCopySkip = true;           // FgCopySkip (S-046): framegen/fg_copy_skip.cpp, frame generation without two copies and a clear nobody reads; start-up install, then live
    int naniteReadbackTrim = 1;        // NaniteReadbackTrim (S-046): render/nanite_readback_trim.cpp, 1 = Nanite's page request list copied back only as far as it is used; start-up install, then live (lab: 4-255 = least size in 1,024 entries)
    int deepWaterBedSkip = 1;          // DeepWaterBedSkip (S-046): render/deep_water_bed.cpp, the bottom of deep lakes and rivers is not drawn; live
    int waterRaySortGroups = 0;        // WaterRaySortGroups (S-046): render/water_ray_sort.cpp, 1 = the sort of ray traced reflections' rays gets one group per 4,096 rays; start-up install, then live
    int rtDeadInstanceTrim = 1;        // RtDeadInstanceTrim (S-046): render/rt_dead_trim.cpp, 1 = plant groups in the ray tracing scene end after their last live plant, 2 = count only; start-up install, then live
    int lightShaftZeroSkip = 1;        // LightShaftZeroSkip (S-046): render/light_shaft_skip.cpp, 1 = light shaft passes without effect are left out, 2 = only log the lights' values; start-up install, then live
    // parts of the ray traced water (WaterReflectionRayTraced)
    int waterFarTrees = 1;             // WaterFarTrees (S-153 / S-157): render/far_list.cpp, 1 = far trees, buildings, rocks and far land for the ray traced water only; hooks only if the water is ray traced at start-up (render/water_far_start.cpp), then live
    int rayHitSunReach = 1;            // RayHitSunReach (S-153 / S-157): render/ray_hit_sun_reach.cpp, 1 = while the sun is low its rays at ray hits go up to 5 km; hook only as the line above, then live (lab: 2-10 = km)
    int waterFarLandFit = 0;           // WaterFarLandFit (S-153 / S-157; a part of WaterFarTrees, render/far_list.cpp): 1 = in ray traced water the far land also stands at its own height (a second
                                       // twin that only the water's far rays meet; the twin 1.5 m lower stays and shades), so far trees stand on it; 2 = that twin shades too; 0 = as before; live
    bool waterReflectionSkyLight = false;  // WaterReflectionSkyLight (S-153 / S-157): render/water_sky_light.cpp, 1 = the sky's light where the water's rays hit, in place of Lumen's stored light;
                                       // the hook only if the water is ray traced at start-up (render/water_far_start.cpp), then live
    bool lumenKeepArrayCapacity = true; // LumenKeepArrayCapacity: Lumen scene arrays keep their capacity instead of shrink/grow copies
    int lumenGroupsPrior = 2600000;     // LumenGroupsPrior (entries of 80 B; 0 = off): PrimitiveGroups grows straight to it from 1/32 of it (live)
    bool uploadMemoryKeep = true;      // UploadMemoryKeep: keep empty D3D12 upload pools/pages between streaming bursts
    int uploadMemoryKeepFrames = 0;    // not in the shipped ini: frames empty upload pools are kept; 0 = the whole session (game: 20)
    int uploadPagesToKeep = 24;        // not in the shipped ini: fast-allocator pages kept (4 MB each; game: 5)
    int uploadReleaseRampFrames = 900; // not in the shipped ini: UploadMemoryKeep switched off: kept pools handed back over this many frames (0 = at once)
    bool physicsTreeTimeSlicing = true; // PhysicsTreeTimeSlicing: Chaos rebuilds its trees time-sliced also after big streaming updates
    int physicsSliceIterations = 40000; // not in the shipped ini: PhysicsTreeTimeSlicing's rebuild slice, elements per frame (game: 4000)
    int physicsSliceCopyKB = 1000;     // not in the shipped ini: PhysicsTreeTimeSlicing's copy slice, KB per frame (game: 100)
    bool physicsSliceAdaptive = true;  // not in the shipped ini: PhysicsTreeTimeSlicing's copy slice only while a rebuild has a backlog
    bool physicsFlushParallel = true;  // PhysicsFlushParallel: the catch-up after a physics tree rebuild runs on two threads
    int physicsFlushMinChanges = 1024; // not in the shipped ini: PhysicsFlushParallel only for at least this many queued changes
    bool instanceClearReserve = true;  // InstanceClearReserve: clearing a big instanced mesh reserves its hide commands at once
    bool parallelStaticBodies = true;  // ParallelStaticBodies: instanced meshes' static bodies created on several threads (start-up
                                       // install, then live)
    int parallelStaticBodiesMin = 64;  // not in the shipped ini: ParallelStaticBodies only for components with at least this many bodies
    int parallelStaticBodiesThreads = 0; // not in the shipped ini: ParallelStaticBodies's helper threads (0 = logical processors / 4, max 8)
    int parallelMinProcessors = 8;     // not in the shipped ini: ParallelStaticBodies (with PipelinedSceneAdd/BodyCreation), PhysicsPushParallel and
                                       // AnimTeardownParallel stay off below this many usable logical processors (re-checked live;
                                       // PhysicsDestroyBatch's helper: checked once at start-up)
    bool pipelinedSceneAdd = true;     // PipelinedSceneAdd: InitStaticBodies' scene add, registration and inserts side by side (
                                       // start-up install with ParallelStaticBodies, then live)
    int pipelinedSceneAddMin = 64;     // not in the shipped ini
    bool dirtyTreeQuickInsert = true;  // DirtyTreeQuickInsert: greedy sibling choice for dirty-tree inserts of the collision index (
                                       // start-up install, then live; "equivalent" class:, user decision)
    bool helperThreadCaches = true;    // ParallelStaticBodies/22 helpers: the game allocator's per-thread caches on our helper threads
                                       // (live)
    bool bulkIndexInsert = true;       // BulkIndexInsert: a flush's dirty-tree inserts filed as one subtree, built at its end
                                       // (start-up install, then live; "equivalent" class:, user decision)
    int bulkIndexInsertMin = 256;      // not in the shipped ini: BulkIndexInsert only for passes of at least this many changes
    bool physicsInternalFlushParallel = true; // PhysicsInternalFlushParallel: a swap step's FlushInternal beside FlushAsync (identical; live)
    bool physicsQueueShrinkOnce = true;  // PhysicsQueueShrinkOnce: the game thread's catch-up shrinks its pending queue once, not per
                                         // removal (identical contents; installed with BulkIndexInsert at start-up, then live)
    int physicsDestroyBatch = 3;       // PhysicsDestroyBatch: physics/destroy_batch.cpp, the step's destruction of removed bodies:
                                       // 1 proxies deleted by a helper, 2 one UpdateViews, 3 both, 4 installed but off; 0 = not
                                       // installed (start-up), then live
    int physicsDestroyBatchMin = 256;  // not in the shipped ini: PhysicsDestroyBatch acts only from this many pending bodies
    int bodyRemovalSpread = 1;         // BodyRemovalSpread: physics/body_spread.cpp, a streamed-out level's instance bodies
                                       // terminated over <= MaxFrames frames at the post-actor tick (equivalent, user
                                       // 2026-11-07); start-up install when != 0 (needs NpcCreationPacing), then live 0/1
    int bodyRemovalSpreadPerFrame = 500;   // not in the shipped ini: at least this many bodies a frame
    int bodyRemovalSpreadMaxFrames = 30;   // not in the shipped ini: no body waits longer (public 2..120)
    int bodyRemovalSpreadMin = 1;          // not in the shipped ini: components with fewer bodies stay stock
    int bodyRemovalSpreadNearM = 50;       // not in the shipped ini: components nearer the player (m, bounds box) stay stock
    int instanceBufferFloor = 1;       // InstanceBufferFloor: render/buffer_floor.cpp, the GPU scene instance buffer made 192 MiB at the
                                       // session's first need of 2^21 slots (16 GB-class cards: budget >= 14000 MiB, 1 GiB free;
                                       // decided once a session; needs GpuSceneKeepCapacity); start-up only
    int streamRegisterGranularity = 1; // StreamRegisterGranularity: streaming/stream_granularity.cpp, 1..9 sets
                                       // s.LevelStreamingComponentsRegistrationGranularity (game 10) outside loading
                                       // screens (equivalent, user 2026-11-07); AddToWorld hook at start-up (key on), then live
    int streamInBudget = 1;            // StreamInBudget (gatefix 2026-11-12): streaming/stream_granularity.cpp, outside loading
                                       // screens s.AdaptiveAddToWorld.AddToWorldTimeSliceMax / s.AsyncLoadingTimeLimit (game 4 / 5 ms)
                                       // set to 1 / 3 (key 1) or 2 / 3 (key 2); shares StreamRegisterGranularity's AddToWorld
                                       // hook (installed at start-up when either key is on); live 0..2
    int streamInHeavySkipMs = 17;       // StreamInHeavySkipMs (heavyskip 2026-11-23, S-028): streaming/stream_granularity.cpp, 0 off,
                                       // 10..100 = the time-limited AddToWorld call of the level already being made visible is left
                                       // for the next frame when the game thread is already that long (or the recent median + 4 ms)
                                       // into the frame; needs StreamInBudget 1/2 and NpcCreationPacing's frame clock; never twice
                                       // in a row; live
    int streamInHeavySkipMax = 8;      // not in the shipped ini: at most this many skipped frames per level (1..30)
    int physicsSubstepCap = 1;         // PhysicsSubstepCap (physkey 2026-11-20): physics/physics_substep_cap.cpp, 1 = the physics
                                       // settings' MaxSubstepDeltaTime 0.02 -> 0.03 and MaxSubsteps 6 -> 4 (as the two Engine.ini lines;
                                       // not bit for bit); set on the game thread at AddToWorld (shares the StreamRegisterGranularity hook); live
    int navQueryPriority = 1;          // NavQueryPriority (navprio 2026-11-18): npcs/nav_query_priority.cpp, 1 = Epic's
                                       // TaskGraph.TaskPriorities.NavTriggerAsyncQueries set to "nnn" (game "bnn"); set on the game thread at
                                       // AddToWorld (shares the StreamRegisterGranularity hook: installed when any of the three keys is on); live
    int lumenCardsNarrow = 1;          // LumenCardsNarrow: render/lumen_cards_narrow.cpp, the Lumen mapping upload sends only the
                                       // instances whose mesh cards changed (identical); start-up install when != 0, then live 0/1
                                       // (lab: 2 = with proof, needs 2 at start-up)
    int lumenScanCull = 1;             // LumenScanCull: render/lumen_scan_cull.cpp, Lumen's CPU scan of its primitive groups reads only the
                                       // blocks of 64 groups that can emit a request (identical; Epic's UE 5.6.0 idea); on since 1.4.0;
                                       // start-up install when != 0, then live 0 / 1 / 2 (2 = proof)
    int waterInfoSkip = 1;             // WaterInfoSkip: render/water_info_skip.cpp, a water zone's water-info redraw skipped when its
                                       // inputs equal its last redraw's (equivalent); start-up install when != 0 (with the water-info
                                       // render's game-thread detour), then live 0/1 (lab: 2 proof)
    int waterInfoSpread = 3;           // WaterInfoSpread: render/water_spread.cpp, water-info updates spread (bit 1) and merged (bit 2)
                                       // within max(4 frames, 250 ms) (equivalent); start-up install when != 0, then live 0-3
                                       // (lab: bit 4 logs each request)
    int waterInfoSpreadNearM = -1;     // WaterInfoSpreadNearM: zones this close (m) are never deferred (0 = the player's own, -1 none)
    int waterInfoSpreadPerFrame = 1;   // WaterInfoSpreadPerFrame / MaxFrames / MergeMs (not in the shipped ini): its limits
    int waterInfoSpreadMaxFrames = 4;
    int waterInfoSpreadMergeMs = 250;
    int waterInfoAfterCrossing = 500;    // WaterInfoAfterCrossing: render/water_spread.cpp, a water zone's water-info request held while
                                       // levels are added / removed, at most this many ms from its first ask (0 = off; 500 suggested;
                                       // equivalent); installs WaterInfoSpread's call site when on, then live
    int waterInfoAfterCrossingQuietMs = 150;  // ...QuietMs (not in the shipped ini): a stream step within this time = still crossing
    int repathParallel = 1;            // RepathParallel: npcs/repath_parallel.cpp, a TickActor's queued path re-searches' A* on
                                       // helper threads, served only on identical inputs (identical); start-up install when != 0,
                                       // then live 0/1 (lab: 2 proof); off while ParallelHelpersAllowed is false
    int repathParallelMin = 2;         // not in the shipped ini: queued re-searches needed for a batch (live)
    int repathParallelThreads = 4;     // not in the shipped ini: helper threads, 0..8 (start-up)
    int repathEarly = 0;               // RepathEarly: npcs/repath_parallel.cpp, a navigation change's queued repaths start their A* on
                                       // RepathParallel's helpers at the change (navmesh writers fenced), served at TickActor only on
                                       // identical inputs; start-up install when != 0 (needs RepathParallel), then live 0/1
    int menuCloseCapSkip = 1;          // MenuCloseCapSkip: npcs/npc_pacing.cpp, no frame-rate-cap wait before the frame in which a closing
                                       // menu gives the world back (S-039); start-up install when != 0 (lab: always), then live
    int capSleepSkip = 0;              // CapSleepSkip: npcs/npc_pacing.cpp, the frame-rate cap's wait before a frame known to carry a
                                       // GC pass (1) or a cell removal step (2) is shortened by up to CapSleepSkipMaxMs (NOT exact cap
                                       // for that frame); start-up install when != 0 (needs NpcCreationPacing, GcPassAfterBusy), live
    int capSleepSkipMaxMs = 8;         // not in the shipped ini: the most the wait is shortened (ms, live)
    int capSleepSkipAddBack = 1;       // lab only (the public build always gives back): 1 the cut goes back into FApp::DeltaTime, 0 the
                                       // cut frame keeps its real, shorter step (the game clock stays with the real clock); live
    int repathDefer = 1;               // RepathDefer: npcs/repath_parallel.cpp, a TickActor's queued repaths start on RepathParallel's
                                       // helpers; what is not done after the grace is taken out of the queue and given back when done
                                       // (equivalent, not identical: start / end within the tolerance); start-up install, then live 0/1
    int repathDeferGraceUs = 500;      // not in the shipped ini: the game thread's wait for the helpers first (us, live)
    int repathDeferMaxFrames = 6;      // not in the shipped ini: frames a request may stay out; then the game thread waits (live)
    int repathDeferTolerance = 50;     // not in the shipped ini: start / end point distance (uu) a late result is served across (live)
    int farPawnMoveHalfRate = 1;       // FarPawnMoveHalfRate: npcs/far_pawn_move.cpp, a calm pawn >= 100 m away moves at FarPawnMoveHz
                                       // with the summed step (NOT identical: small steps far away): 1 at walking pace, 2 any speed,
                                       // 0 off; start-up install when this or FarHorseMove != 0 (needs NpcCreationPacing), then live
    int farPawnMoveHz = 30;            // FarPawnMoveHz: its movement rate, 1..59 (60 = every frame) (live)
    int farHorseMove = 2;              // FarHorseMove: 0 off, 1 far riderless calm horses, 2 also far horses with a calm NPC rider (live)
    int farPawnMoveMinDistance = 10000;  // not in the shipped ini: FarPawnMove's distance in UE units (>= 1000; start-up)
    int farPawnMoveMaxStepMs = 400;      // not in the shipped ini: the longest carried step, 20..1000 ms (start-up)
    int createPreload = 1;             // CreatePreload: npcs/create_preload.cpp, a far create whose form asset or actor class is not
                                       // loaded waits (pacing's deferral, bounded) while it loads asynchronously (equivalent);
                                       // start-up install when != 0 (needs NpcCreationPacing), then live 0/1
    int createPreloadNear = 12;        // CreatePreloadNear: with CreatePreload=1, a near create may also wait, at most this many
                                       // frames (0..30), while its spot is > 75 deg off the camera's forward (frame generation's
                                       // camera: no wait without frame generation); 0 = off; live
    int oldWindowNullShowSkip = 0;     // OldWindowNullShowSkip: npcs/old_window_show.cpp, the old engine's ShowWindow on its never-created window answered without Windows (identical); start-up, then live
    int otFrameTrim = 3;               // OtFrameTrim: npcs/ot_frame_trim.cpp, bit 1 the OT frame-start path-builder sleep wakes on
                                       // the path thread's completion (equivalent), bit 2 the node profiler timer off (identical by
                                       // audit); start-up install when != 0, then live 0..3
    bool furnitureStandUpFix = true;  // FurnitureStandUpFix (tpose1123 2026-11-23, S-074): guards/furniture_standup.cpp, a
                                       // character left seated with a pending stand-up is led through the game's own
                                       // stand-up (the T-pose after getting up); start-up install when on, then live
    bool armsAfterSwimFix = true;   // ArmsAfterSwimFix (arminertia3 2026-12-02, S-100, issue #37): guards/arms_after_swim.cpp, the
                                       // first-person arms' after-swim blend ends at the normal pose (game bug: it never ended, the
                                       // arms lagged on every upward look and snapped back); on in the public build since 2.0.0 (lab
                                       // builds: always installed); start-up install, then live
    bool sceneClockCarry = true;   // SceneClockCarry (sceneclock 2026-12-07, S-116, GitHub #66): guards/scene_clock_carry.cpp, the
                                       // old engine's float32 scene clock advanced in double precision from 2^17 s (game bug: doors
                                       // and other old-engine animations stop after ~145 h of in-world time); default off until a
                                       // release (lab builds: always installed); start-up install, then live
    bool listRowStaleHighlightFix = true;  // ListRowStaleHighlightFix (game bug fix): menus/list_row_release.cpp, a list row
                                       // reset while it is the selected one tells its entry "not selected" (the entry kept its
                                       // highlight for its next item: Alchemy's Filters reopened with a gamepad); start-up, then live
    int horseTurnDeadBand = 2;        // HorseTurnDeadBand (s105deadband 2026-12-02, S-105): guards/horse_turn_deadband.cpp, degrees
    int horseTurnDeadBandRead = 0;    // ... the value as read (outside 0-10 it is taken as 0, with a log line)
                                       // (0-10) of the ridden horse's turn dead band on the stick's angle (game bug: the horse
                                       // zigzagged with a gamepad's stick noise); public default 2 since 2.0.0 (lab builds:
                                       // always installed); live
    int crimeBlockOverflowFix = 1;     // CrimeBlockOverflowFix (crime89 2026-12-20, S-149, #89): guards/crime_block_overflow.cpp, a save with more
                                       // recorded crimes than the 16-bit length of its crime block can hold (game bug: overruns memory
                                       // when saved, crashes when loaded) (lab
                                       // builds: always installed); start-up install, then live
    bool noMonitorCrashFix = true;     // NoMonitorCrashFix (gh124 2026-12-21, #124 by BindiJr): guards/no_monitor_guard.cpp, the window
                                       // clamp and the windowed resolution limit check the monitor index (game bug: the game crashed at
                                       // start-up when Windows listed no monitor, e.g. a display asleep); start-up install, then live
    int cloudEmptyLayerFix = 1;        // CloudEmptyLayerFix (cloudfix 2026-12-16, S-118): guards/cloud_empty_layer.cpp, the clouds' empty
                                       // second layer stays empty (a veil, mostly NVIDIA + DLSS frame generation; untested there); 1 = on,
                                       // 2 = for tests: below 0 becomes 0 only; public default 0 until reviewed and tested (lab
                                       // builds: always installed); start-up install, then live
    bool compassMountedHeadingFix = true;  // CompassMountedHeadingFix (s105 2026-12-02, S-105): guards/compass_heading.cpp, mounted
                                       // in third person the compass heading from the camera at the offset's moment (game bug: it
                                       // shook with analog steering); public default 1 since 2.0.0 (lab builds: always
                                       // installed); start-up install, then live
    bool gamepadListHoverFix = true;   // GamepadListHoverFix (game bug fix: with a gamepad a list does not move to the row under the hidden cursor)
    bool weaponCameraStateFix = true; // WeaponCameraStateFix (horsecamfix 2026-11-24, S-078): guards/weapon_camera_state.cpp,
                                       // the camera state machine left in its weapon state with the weapon away (after a
                                       // save load: the horse camera too close) is restarted; start-up install when on, then live
    bool bowZoomReturnFix = true;      // BowZoomReturnFix (game bug fix: the bow's zoom eases back out after a finished zoom-in too)
    bool inventoryScriptWalkFix = true; // InventoryScriptWalkFix (fix-s080 2026-11-24, S-080, #53): guards/inventory_script_walk.cpp,
                                       // the inventory item-script walk restarts from the head when a script run freed the
                                       // list node or entry it keeps (game bug, crash); start-up install when on, then live
    int invWalkWatch = 0;              // [Fixes] InvWalkWatch (lab only): 1 = log the walk's stale
                                       // reads (and free-block nodes at walk entry; that check is start-up only)
    int invWalkRepro = 0;              // [Fixes] InvWalkRepro (lab, fix-s080): 1 = inside an item-script run of the chosen
                                       // reference, move an entry to the list tail (append, then the game's removal frees
                                       // the node the walk keeps), at most every InvWalkReproMs; live once installed
    int invWalkReproRef = 20;          // [Fixes] InvWalkReproRef (lab): the reference's form id in DECIMAL (20 = 0x14 the
                                       // player); 0 = any reference
    int invWalkReproMs = 2000;         // [Fixes] InvWalkReproMs (lab): at most one repro change per this many ms
    bool riderBindGuard = true;       // RiderBindGuard (crash1121r 2026-11-22, S-073): guards/rider_bind_guard.cpp, a horse's
                                       // animation items into a dying rider's animation data are cleared (game bug, crash);
                                       // start-up install when on, then live (the nulling)
    int looseMissCache = 1;            // LooseMissCache: npcs/loose_miss_cache.cpp, a missing loose voice file's failed check is
                                       // answered from memory (identical); start-up install when != 0, then live 0/1
    int menuFileCache = 1;             // MenuFileCache (menufile 2026-11-25, S-050 / S-051): menus/menu_file_cache.cpp, the old
                                       // engine's menu XML loader's output kept per path, a fresh game-heap copy per open
                                       // (identical); start-up install when != 0, then live 0/1 (lab 2 = verify)
    int oldRowsSlim = 1;               // OldRowsSlim (conts 2026-12-25, S-051): menus/old_rows_slim.cpp, the game's own container_menu.xml
                                       // reaches the old engine's parser without the ten inner tiles of an item row nobody sees
                                       // (known by length and hash, else left alone); in MenuFileCache's stub (start-up when either
                                       // key is on), live 0/1 (lab 2 = every other open cut, the rows compared)
    int prePlacedRecordGuard = 1;      // PrePlacedRecordGuard (crash072b 2026-11-21, recguard 2026-11-23, S-072):
                                       // guards/preplaced_record_guard.cpp, a pre-placed adoption whose GUID record is missing
                                       // or empty: 1 = the record is made by the game's Send_State and the adoption goes on,
                                       // 2 = it leaves as for a missing level (no crash either way); start-up only
    int headCancelNoWait = 1;          // HeadCancelNoWait (s057fix 2026-11-23, S-057): streaming/head_cancel_nowait.cpp, a
                                       // cancelled character load no longer waits for its running FaceGen head build (the
                                       // head task is finished later on the same thread); start-up only
    int flowOverlapsOnce = 1;          // FlowOverlapsOnce (otflows 2026-10-26, public tree flowport 2026-11-16, S-007):
                                       // streaming/flow_overlaps_once.cpp, a pre-placed actor's overlap updates inside the
                                       // level-flow adoption run once per component at its end; start-up install when != 0
                                       // (lab: always), then live 0/1
    int powerAttackAnimKeep = 1;       // PowerAttackAnimKeep (humananim 2026-11-15): npcs/power_attack_anim_keep.cpp, a power-attack
                                       // animation file whose last holder lets go stays in the old engine's animation map at
                                       // count 0 instead of being destroyed; start-up install when != 0, then live 0/1
    int npcBodiesOneLock = 1;          // NpcBodiesOneLock: npcs/npc_bodies.cpp, a character's physics bodies and constraints
                                       // (InitArticulated's InstantiatePhysicsAsset_Internal) made under one hold of the scene's
                                       // write lock (start-up install, then live): 0 off, 1 on
    int menuInputContextCache = 1;     // MenuInputContextCache (mapzero 2026-12-15; S-051; default on since 2.0.2):
                                       // menus/menu_load_keep.cpp, the menus' input-context list keeps what its soft pointers resolved
                                       // to (needs MenuLoadKeep on at the start; live; lab 2 = verify)
    int menuLoadPreload = 1;           // MenuLoadPreload (dlgedge 2026-11-26; S-050): menus/menu_load_keep.cpp, the first dialogue's and
                                       // persuasion's classes and the menus' input contexts loaded behind the session's first loading
                                       // screen and kept (needs MenuLoadKeep 1; live)
    int unfreezeClothSkip = 1;         // UnfreezeClothSkip (dlgedge 2026-11-26; S-050): menus/unfreeze_cloth_walk.cpp, the freeze
                                       // restore's walk over every level actor's skeletal meshes (RecreateClothingActors on each) left
                                       // out while no legacy clothing was ever seen (start-up install when != 0, then live; lab 2 verify)
    int unfreezeWalkProbe = 0;         // lab UnfreezeWalkProbe: a log line per freeze restore (walk time, actors, components)
    int unfreezeClothCarry = 1;        // UnfreezeClothCarry (dlgclose3 2026-12-03, S-050; public, on since 2.0.0): 1 = at the unfreeze after
                                       // an in-game menu or a conversation, legacy cloth whose actors exist and that nothing touched
                                       // since carries on instead of being rebuilt (installs with UnfreezeClothSkip or alone; live)
    int clothBuildFar = 0;             // ClothBuildFar (goblin 2026-12-24, S-005; public): npcs/cloth_far.cpp, 1 = the old mesh
                                       // cloth of a character created beyond 60 m is built later, one piece a frame when there is
                                       // room, all before 30 m or when it is seen moving (needs NpcCreationPacing; live when
                                       // UnfreezeClothSkip, UnfreezeClothCarry or this key was on at start-up)
    int equipRefreshKeepCloth = 0;     // EquipRefreshKeepCloth (dlgedge 2026-11-26; S-050): npcs/cloth_register.cpp, Blueprint cloth
                                       // rebuilds of the kept clothing: 0 game, 1 lite + identical completion, 2 (optional tweak) left
                                       // out (cloth continues); live, needs ClothRegisterLite installed
    int equipRefreshKeepActor = 0;     // EquipRefreshKeepActor (clothkeep 2026-11-26; S-050; optional tweak): the player's same-class
                                       // clothing actor kept at a first/third-person switch (start-up install when != 0, then live)
    int equipRefreshOneSpawn = 1;      // EquipRefreshOneSpawn (povkeep 2026-11-25; S-050): npcs/equip_refresh_one_spawn.cpp, a
                                       // same-class equipment-slot refresh builds its clothing actor once instead of twice
                                       // (start-up install when != 0, then live 0/1)
    int appearanceRefreshCloth = 0;    // AppearanceRefreshCloth (menucut 2026-12-11; S-051): npcs/cloth_register.cpp, the cloth builds
                                       // inside a Blueprint RefreshAppearance call (every player-menu open) under ClothRegisterLite's
                                       // rules: lite, the last completed in place (identical). Start-up install when
                                       // != 0 and ClothRegisterLite is installed, then live
    int clothRegisterLiteRefresh = 1;  // ClothRegisterLiteRefresh (play1125 2026-11-25; S-050): npcs/cloth_register.cpp, Altar's
                                       // equipment-slot refresh run inside ClothRegisterLite's dressing window (start-up install when
                                       // != 0 and ClothRegisterLite is installed, then live 0/1)
    int clothRegisterLite = 3;         // ClothRegisterLite: npcs/cloth_register.cpp, every cloth build of an EquipBodyPart call made
                                       // without its constraint rules, the one left at the call's end completed in place (start-up
                                       // install, then live): 0 off, 3 on (lab: 1 learned, 2 the registration build only; the
                                       // public build reads any value != 0 as 3)
    int rigVmHashMemo = 1;             // RigVmHashMemo: npcs/rig_setup.cpp, URigVM::ComputeVMHash memoised on its full inputs
                                       // (identical; start-up install, then live): 0 off, 1 on (lab: 2 verify; public reads 2 as 1)
    int rigLogicMapCache = 1;          // RigLogicMapCache: npcs/rig_setup.cpp, the head rig's DNA name -> hierarchy index maps
                                       // replayed per DNA content (identical; start-up install, then live): 0 off, 1 on (lab: 2 verify)
    int vramDemoteGiveBack = 0;        // lab-only VramDemoteGiveBack, live
    int rtSceneGrowToPeak = 1;         // RtSceneBufferGrowToPeak (s001load / s001port; S-001): streaming/rt_scene_keep.cpp, a TLAS
                                       // buffer growth inside a loading screen is made at the session's largest need (at most 2 x the
                                       // need); live, needs RtSceneBufferKeep=1 and the loading state (memory/load_peak_keeps.cpp)
    int loadPeakKeepsBack = 1;         // LoadPeakKeepsBack (s001fix / s001port; S-001): memory/load_peak_keeps.cpp, our video-memory
                                       // keeps are given back behind a loading screen near the budget; live
    int loadPeakKeepsBackMarginMB = 2560;  // hidden: "near" = within this many MB of the budget (512..8192)
    int loadPeakUploadPoolsStay = 0;   // LoadPeakUploadPoolsStay (loadspread; S-115): memory/load_peak_keeps.cpp, in a load into another
                                       // world the upload pools' hand-back is decided once the old world has gone; live, needs
                                       // loadPeakKeepsBack; 0 off, 1 on (lab: 2 never handed back at a load; public reads 2 as 1)
    int loadPeakHandBackInScreen = 1;  // LoadPeakHandBackInScreen (loadafter; S-115, S-081): memory/load_peak_keeps.cpp, LoadPeakKeepsBack's
                                       // hand-back begins with the loading screen; the upload pools' ends with its fade to the game; live,
                                       // needs loadPeakKeepsBack; 0 off, 1 both (lab: 2 only the end, 3 only the start)
    int loadPeakUploadPoolsStayReserveMB = 4096;  // hidden: kept if this much is left once the old world has gone (512..8192)
    int loadPeakUploadPoolsStayLateMB = 0;     // hidden: kept pools go back when no more than this is left (0..4096), before the fade
    int loadPeakDrain = 1;             // LoadPeakDrain (s001port; S-001): memory/load_peak_drain.cpp, behind a loading screen near the
                                       // budget the engine's emptied upload pages (up to LoadPeakDrainPages a frame) and RT pools (2-frame
                                       // lag) go back sooner, no spares made; start-up install when != 0, then live 0/1
    int loadPeakDrainPages = 4;        // hidden: page releases per frame while draining (1..16; the game: 1)
    int uploadPagePreGrow = 1;         // UploadPagePreGrow (s083build; S-083): memory/upload_page_ahead.cpp, the fast allocator's page
                                       // floor is UploadPagePreGrowTarget and missing pages are made on OPF-PoolAhead outside its lock;
                                       // start-up install when it or UploadPageScreenRelease != 0, then live 0/1; needs UploadMemoryKeep
    int uploadPagePreGrowTarget = 40;  // hidden: pages (24..64; 4 MB each)
    int uploadPagePreGrowQuietMs = 300;  // hidden: no page made ahead within this many ms of one the game made (0..2000)
    int uploadPageStats = 0;           // hidden: [upage] free pages and one line per burst of on-demand pages
    int uploadPageScreenRelease = 1;   // UploadPageScreenRelease (s083build; S-001): memory/load_peak_drain.cpp, behind a loading screen,
                                       // once no page was made for 100 ms, the engine's idle upload pages above the floor go back within
                                       // UploadPageScreenReleaseMs of RHI time a frame instead of one a frame (start-up install, then live)
    int uploadPageScreenReleaseMs = 24;  // hidden: RHI-thread time a frame for those releases (4..100 ms)
    int loadStagingRam = 1;            // LoadStagingRam (loadpeak 2026-12-03; S-106): memory/load_staging_ram.cpp, fast-allocator pages
                                       // made behind a loading screen live in system memory (lower load peak); live; needs UploadPagePreGrow
    int loadStagingRamGiveBack = 1;    // LoadStagingRamGiveBack (s126build 2026-12-08; S-126; public default 0 until a release): while video
                                       // memory is tight after a loading screen, LoadStagingRam's pages are served last and replaced by
                                       // video-memory pages made ahead (up to UploadPagesToKeep), so the clean-up gives them back; live
    int dfAtlasKeep = 0;               // DfAtlasKeep (dfatlas 2026-11-26; S-001): render/df_atlas_keep.cpp, the distance-field brick
                                       // atlas is not re-created smaller (power-of-two sizes up to BrickAtlasMaxSizeZ); start-up
                                       // install when != 0, then live 1 keep / 0, 2 the game's way (re-creations still logged)
    int dfObjectBufferKeep = 1;        // DfObjectBufferKeep (rasavafix 2026-11-27; S-087): render/df_scene_keep.cpp, the distance-field
                                       // object data / bounds buffers kept at the session's largest power of two (identical);
                                       // start-up install when != 0 (lab: always), then live
    int dfMappingReserve = 1;          // DfMappingReserve (rasavafix; S-087): the distance-field instance list's capacity raised behind
                                       // loading screens to the session's peak (identical, capacity only); start-up install, then live
    int dfAddSpread = 1;               // DfAddSpread (dfaddspread 2026-11-19 / rasavafix; S-087, S-004): a burst of distance-field adds
                                       // past DfAddSpreadBudget spread over up to 4 updates (equivalent: far objects' distance fields
                                       // 1-3 render frames late); start-up install when != 0 (lab: always), then live
    int dfAddSpreadBudget = 4096;      // DfAddSpreadBudget: instances added per distance-field update before primitives wait (256..1048576; live)
    int dfAddSpreadNearM = 60;         // DfAddSpreadNearM: primitives whose bounds come within this many metres of the player are never held (0..1000; live)
    int rtSceneBufferKeep = 1;         // RtSceneBufferKeep: streaming/rt_scene_keep.cpp, the ray tracing scene's TLAS buffer is not
                                       // re-created smaller (1), or installed but the game's way, creations timed (2); start-up
                                       // install when != 0, then live 1/2
    bool rayTracingBuildBatch = true;  // RayTracingBuildBatch: render/rt_build_batch.cpp, new meshes' ray-tracing builds as one
                                       // batch at the start of the frame's render instead of one at a time (same builds, same
                                       // frame; start-up install on the version.dll route, then live)
    bool waterCaptureFsrSkip = true;   // WaterCaptureFsrSkip: render/water_info.cpp, no FSR3 pre-alpha copy in water-info renderers
    bool waterCaptureNoRhiFlush = true;  // WaterCaptureNoRhiFlush: water-info renderers skip the RHI-thread flush
    bool waterCaptureNoOcclusionWait = true;  // WaterCaptureNoOcclusionWait: water-info renderers skip the occlusion-fence wait
    int waterCaptureFastMeshScan = 1;  // WaterCaptureFastMeshScan: FEnableWaterInfoMeshesScoped scans the packed component ids
                                       // (1; lab: 2 = and checks against the stock scan; the public build reads 2 as 1).
                                       // The four water keys: installed at start-up (version.dll route) when any is on, then live
    int naniteInitialRootPages = 3072; // NaniteInitialRootPages: streaming/nanite_stream_buffers.cpp, r.Nanite.Streaming.
                                       // NumInitialRootPages set at start-up (0 or up to 2048 = the game's 2048; 2049-8192):
                                       // ClusterPageData starts with that many root pages (3072: +32 MiB of video memory)
    int frameRateLimitAtStart = 1;     // FrameRateLimitAtStart: framegen/frame_cap_start.cpp (game bug): with frame generation on at
                                       // start-up, the saved Frame Rate Limit applied once after the game's switch zeroed it, as the
                                       // Graphics page does; since 1.2.2 only after FSR's switch on AMD/Intel GPUs (1; lab: 2 =
                                       // only logged; the public build reads 2 as 1); start-up install when != 0, 0 off
    int navLinkFast = 1;               // NavLinkFast: streaming/nav_link_fast.cpp, a streamed navmesh tile's border links with less
                                       // searching (calls that cannot make a link left out; the search looks only at the
                                       // neighbour's polygons with a border edge on that side; same links): 1 on (lab: 2 on +
                                       // checked against the game's, 3 installed but the game's calls and search, timed; the
                                       // public build reads 2 and 3 as 1); 0 = not installed (start-up), then live (0 at run
                                       // time = the game's calls and search)
    int saveBytesBulk = 1;             // SaveBytesBulk: saves/save_bytes.cpp, a save's byte arrays (the save list's thumbnails) written
                                       // in one piece (same bytes): 1 on (lab: 2 on + every save also written the game's way and
                                       // compared; the public build reads 2 as 1); 0 = not installed (start-up), then live
    int saveBytesBulkRead = 1;         // SaveBytesBulkRead: saves/save_bytes.cpp, a save's byte arrays read in one piece (the Load Game
                                       // click and its confirmation; same bytes): 1 on (lab: 2 on + each array also read the game's
                                       // way and compared; the public build reads 2 as 1); 0 = not installed (start-up), then live
    int saveInflateParallel = 1;       // SaveInflateParallel: saves/save_inflate.cpp, a save's compressed data unpacked on several
                                       // threads (the Load page's "load this save?" click and Yes; same bytes): 1 on (lab: 2 on +
                                       // each big read also done the game's way and compared; the public build reads 2 as 1);
                                       // 0 = not installed (start-up), then live
    int saveDataBulk = 1;              // SaveDataBulk: saves/save_data_bulk.cpp, the save-data objects written with the same bytes, less work (lab 2 = verify)
    int saveRefIdIndex = 1;            // SaveRefIdIndex: saves/save_refid.cpp, the old engine save's refID lookups through a hash
                                       // index (same refIDs): 1 on (lab: 2 on + compared with the linear search; public reads 2 as 1);
                                       // 0 = not installed (start-up), then live
    int saveThumbnailAsync = 1;        // SaveThumbnailAsync: saves/save_thumb.cpp, the save's thumbnail read back without the game
                                       // thread waiting (same picture): 1 on (lab: 2 on + compared with the game's read-back; public
                                       // reads 2 as 1); 0 = not installed (start-up), then live
    bool menuCloseExposureFix = true;   // MenuCloseExposureFix (issue #40, pull request #79 by luisAzcuaga, game bug; S-132): the
                                         // exposure the world had is put back on its first frame after the player menu, so it does
                                         // not start from the menu's background box (start-up install, then live)
    bool menuOpenFlashFix = true;        // MenuOpenFlashFix (issue #5, game bug): occlusion culling off for the player menu's open
                                         // frame, so the next frame (the menu's background "box") is not culled (installed only if on
                                         // at start-up, version.dll route; then live; the OBSE64 route logs it as not installed)
    bool physAnimNoEmptyLock = true;     // PhysAnimNoEmptyLock: physics/physanim_lock.cpp, a physical animation component that drives no
                                         // bodies skips UpdateTargetActors' scene write lock (identical; installed only if on at start-up,
                                         // version.dll route; then live)
    int rigTraceReuse = 1;               // RigTraceReuse: npcs/rig_trace_reuse.cpp, a Control Rig sphere trace repeated with identical
                                         // inputs inside one rig execution reuses its result (equivalent): 1 on, 2 verify (runs and
                                         // compares), 0 off; installed only if not 0 at start-up (version.dll route), then live
    int waterLineGate = 0;               // WaterLineGate: physics/water_line_gate.cpp, a character's water-line trace skipped when no
                                         // water volume's box touches its line (identical): 1 on, 2 check only, 0 off (default off
                                         // until a release); installed only if not 0 at start-up (lab: always), then live
    int perceptionLosPrefetch = 1;       // PerceptionLosPrefetch: npcs/perception_los_prefetch.cpp, a perception round's line-of-sight
                                         // checks precomputed on helper threads and served in the game's order (equivalent): 1 on,
                                         // 2 verify, 0 off (default off until reviewed); installed only if not 0 at start-up
                                         // (version.dll route), then live; off while ParallelHelpersAllowed is false
    int perceptionLosPrefetchMin = 4;    // not in the shipped ini: precomputed checks needed for a batch (live)
    int perceptionLosPrefetchThreads = 4;  // not in the shipped ini: helper threads, 0..8 (start-up)
    bool perceptionLosPrefetchOverlap = true;   // not in the shipped ini: the loop starts before the batch is done, a round-end
                                                // join waits for the rest (live; 2026-11-14 A-B-B-A x2: -24 % per round in
                                                // the battle, -10 % in the crowd, 0 differences in 1.1 M verified checks)
    bool perceptionLosIgnoreCache = false;      // lab builds only (no measured gain, 2026-11-16): the NPC's two ignore-list gathers once per batched round
                                                // (the helper's NPC calls get a copy; needs the round-end join; live)
    bool perceptionLosCrossRound = false;       // lab builds only (our review of PR #55: answers served across other game work of the
                                                // frame are not covered by the equivalence argument), experimental: the first round of a
                                                // frame also precomputes the NPCs expected later in that frame (live; needs
                                                // NpcCreationPacing's frame count)
    int rigImportTemplate = 1;           // RigImportTemplate: npcs/rig_import_template.cpp, the first bone import of a new rig is a copy
                                         // of a stored identical import (equivalent), RemoveElement guard; 1 on, 0 off (lab: 2 verify);
                                         // installed only if not 0 at start-up (version.dll route), then live
    int chaosMaxPayloadSize = 10000000;  // ChaosMaxPayloadSize: physics/chaos_payload.cpp, p.MaxPayloadSize raised (cm) at start-up so
                                         // the ~730 bodies over 1 km stay in the Chaos trees (equivalent); only over the game's 100000;
                                         // an Engine.ini value wins; 0 = the game's value; both routes; start-up only
    int osPageCache = 1;                 // OsPageCache: blocks the allocator releases to Windows are kept (exact size, bounded) and
                                         // handed out again for its own cache misses (identical; start-up install, then live)
    int osPageCacheAsyncRelease = 1;     // OsPageCacheAsyncRelease: the blocks OsPageCache hands back to Windows are released by one
                                         // background thread instead of the game's (identical; live, needs OsPageCache installed)
    int osPageCacheMB = 64;              // not in the shipped ini: OsPageCache's cap (MB, 4-1024)
    int osPageCacheTrimSeconds = 5;      // not in the shipped ini: OsPageCache releases blocks unused this long (s)
    int animTeardownParallel = 1;        // AnimTeardownParallel: dying NPC animation data's interpolators
                                         // destroyed on helper threads, joined before the actor's clean-up goes on (start-up
                                         // install when not 0, then live): 0 off, 1 on
    int cellBufferPacedEvict = 1;        // CellBufferPacedEvict: spare exterior cell buffer slots
                                         // (start-up install when not 0) and the overflow torn down one cell per OT frame
                                         // after a crossing (live): 0 in the crossing frame (as the game), 1 paced
    int cellBufferEvictDelayMs = 1500;   // CellBufferEvictDelayMs (otunload; public 1.3.0): the paced drain starts this many ms after
                                         // a crossing (live, 0..3000; 0 = right after it); needs CellBufferPacedEvict
    int cellEvictSplit = 2;              // CellEvictSplit (flightrest / evfix; public 1.5.0, 0 until the release flips it): a paced
                                         // unload's actors lose their 3D N per OT frame (0-8; 2 when on) before the cell's
                                         // teardown (live; needs CellBufferPacedEvict)
    bool psoPrecompileFast = true;       // PsoPrecompileFast: the start-up PSO precompile at UE's Fast pace outside play (identical: timing
                                         // only; start-up install, then live)
    int psoPrecompileFastBudgetMs = 4;   // PsoPrecompileFastBudgetMs: render-thread ms per frame at the faster pace (16 = UE's Fast,
                                         // the pace before 1.1.10; live)
    int psoPrecompileColdQueue = 1000;   // PsoPrecompileColdQueue: once this many pipelines wait (a cold driver cache), the game's own
                                         // pace for the rest of the precompile (0 = no cold-cache guard at all: no queue,
                                         // driver-thread or 60 s limit; live)
    bool psoPrecompileFastInGameMenus = false;  // PsoPrecompileFastInGameMenus: also Fast in menus once play has started
                                         // (inventory, map, dialogue, pause); 0 = the game's pace there (live)
    int physicsPushParallel = 1;       // PhysicsPushParallel: the physics side of the push of new static bodies: 0 off, 1 batch creation +
                                       // shapes set up on helper threads, 2 batch creation only, 3 = 1 + verify (start-up install, then live)
    int physicsPushMin = 32;           // not in the shipped ini: PhysicsPushParallel's helpers only for runs of at least this many proxies
    int physicsPushThreads = 0;        // not in the shipped ini: PhysicsPushParallel's helper threads (0 = logical processors / 4, max 8)
    bool pipelinedBodyCreation = true;  // PipelinedBodyCreation: one instanced mesh's body creation, registration and inserts side by side
                                        // (needs ParallelStaticBodies at start-up; live; identical)
    bool gpuSceneParallelUpload = true;  // GpuSceneParallelUpload: r.GPUScene.ParallelUpdate 1 (the GPU scene's instance upload of a
                                         // streamed area on all workers; identical; live)
    int indirectArgBufferPool = 1;     // IndirectArgBufferPool (poolargs 2026-11-14; off until played): d3d12.AllowPoolAllocateIndirectArgBuffers
                                       // 1 (Epic's UE 5.5 default): indirect-arg buffers from the D3D12 buffer pool, not committed one by
                                       // one; placement only; start-up only, version.dll route only
    int parallelFileReads = 8;         // ParallelFileReads (vtfix 2026-11-14; off until played): up to N reads of a game container
                                       // file in flight instead of the engine's one at a time (streaming/parallel_file_reads.cpp);
                                       // 0 / 1 = the engine's reader; 2..16; live once installed at start-up; identical data
    int foliageDetailTrim = 0;         // FoliageDetailTrim (optional tweak, off): 1 = r.Nanite.ViewMeshLODBias.Min 0.5; 2 or higher
                                       // act as 1, logged (level 2 dropped, S-114) (render/foliage_detail_trim.cpp; live)
    int vtStreamingUploads = 0;        // VtStreamingUploads (off by default): r.VT.MaxUploadsPerFrame.Streaming set to
                                       // this (streamed virtual texture pages uploaded per frame; the game's 4; 0 = the game's
                                       // value; live)
    bool hitchLedger = false;          // Diagnostic HitchLedger: slow game-thread frames' stage times to
                                       // OblivionPerfFix-ledger.csv (installed only if on at start-up, then switched live)
    int hitchLedgerMs = 25;            // ... a frame counts as slow from this period (ms, the cap's sleep included)
    bool doorDiag = false;             // diagnostic DoorDiag (not in the shipped ini): door/loading-screen timeline,
                                       // stream-all timing, render-target pool misses/flushes (installed only if on at start-up)
    bool doorDiagEarlyStream = false;  // ... experiment: stream-all once when the loading screen idles (live)
    bool fadeVtFlushSkip = false;      // FadeVtFlushSkip (off by default): the r.VT.Flush the game runs 1.5 s into a
                                       // transition's fade-in skipped (installed only if on at start-up, then live)
    bool streamBehindLoading = true;   // StreamBehindLoadingScreen: a new area's textures stream while its loading screen is still
                                       // up, so the fade-in is not held for them (installed only if on at start-up, then live)
    int unfreezeBehindLoading = 0;     // prototype UnfreezeBehindLoadingScreen (trade-off, off by default): after an
                                       // exit, ms the world runs behind the loading screen before the fade-in, as after an
                                       // interior entry (0 = off; live; needs StreamBehindLoadingScreen)
    int unfreezeBehindLoadingFastTravel = 0;  // the same after a fast travel, in ms (0 = UnfreezeBehindLoadingScreen's
                                              // value; on only while UnfreezeBehindLoadingScreen is on; live)
    int monitorNativeCache = 1;        // MonitorNativeCache (dmskip 2026-12-10; S-071): menus/display_native.cpp, Windows' preferred
                                       // mode per display target kept (MonitorNativeFromWindows' 6.5 ms query per monitor and display
                                       // metrics rebuild); live 0/1 (lab: 2 = verify, ask Windows every time and compare)
    int stringTableMemo = 1;           // StringTableMemo (ftextmemo 2026-11-25; S-051/S-050/S-071): menus/string_table_memo.cpp, the
                                       // string table asset path per table id remembered (GetAssetReference); start-up install when
                                       // != 0, then live 0/1 (lab: 2 = verify every remembered answer against the game's)
    int itemSortMemo = 1;              // ItemSortMemo (oldmenufix 2026-12-11; S-051): menus/item_sort_memo.cpp, the container item list
                                       // sort's condition (health %) per item worked out once per list build; start-up install when
                                       // != 0, then live 0/1 (lab: 2 = verify every remembered answer against the game's)
    int mapPopupSpreadMouseQuiet = 1;  // MapPopupSpreadMouseQuiet (mapspreadrace 2026-12-13; S-051; default on
                                       // since 2.0.2): with MapPopupSpread + 16, the open map's per-frame pointer events (no-op events,
                                       // the MapImage's two bound events of the audited shape, HandleMouseMove) leave a held list
                                       // reusable; live
    int mapIconBuildOnce = 1;          // MapIconBuildOnce (mapbuild4 2026-12-13; S-051; default on since 2.0.2):
                                       // menus/map_icon_build_once.cpp, the old engine's three world-map marker builds per map open
                                       // reduced to one (builds 2 and 3 keep build 1's tiles; mapfourth 2026-12-14: the fourth build of
                                       // the next old-engine frame too, under a tile hash and trait-write check); start-up install when
                                       // != 0, then live 0/1 (lab: 2 = verify, re-using builds run again as stock and are compared;
                                       // 3 = the block's builds only)
    int mapTileCarry = 1;              // MapTileCarry (tilecarry 2026-12-14; S-051; user decision D4; default on
                                       // since 2.0.2): menus/map_icon_build_once.cpp, the marker tiles kept after one map open's last
                                       // build serve the next open's first build and the page builds in between (the fourth build's
                                       // full check, no age limit); needs MapIconBuildOnce 1 (or lab 2) with its fourth-build pieces;
                                       // live 0/1 (lab: 2 = verify the carried re-uses as MapIconBuildOnce 2 does)
    int mapOpenSplit = 1;              // MapOpenSplit (mapopensplit 2026-12-14; S-051 D5; default on since 2.0.2):
                                       // menus/map_open_split.cpp, the map open's marker attach run at the next frame's start
                                       // (frame 1 = world without HUD as stock, frame 2 the same, frame 3 = the page) when that
                                       // removes a red frame; start-up install when != 0 (needs NpcCreationPacing), then live 0/1
                                       // (lab: 2 = every eligible open, 3 = verify, every other open)
    int mapPlayerTurnReuse = 1;        // MapPlayerTurnReuse (mapcold 2026-12-15; S-051; default on since 2.0.2): a second
                                       // marker list that differs only in the player marker's rotation keeps the icons
    int mapIconAhead = 7;              // MapIconAhead (mapcold 2026-12-15; S-051; default on since 2.0.2): marker icons
                                       // made behind loading screens for the next map open (needs MapIconKeep; start-up, then live)
                                       // 1 on; + 2 spares for the local list too, the split's test per page (mapsplitfirst L1);
                                       // + 4 the missing ones after the screen in frames with room, up to 4 short (C2)
    int mapHiddenListLater = 5;        // MapHiddenListLater (mapcold 2026-12-15; S-051; default 0 until reviewed and measured): the
                                       // markers of the map page that is not on screen are built a few frames after the open
    int mapShownListParts = 0;         // MapShownListParts (mapicons 2026-12-25; S-051; with it far markers appear a few frames later):
                                       // markers of the world map on screen that have to be made anew come in parts, nearest first
    int mapOpenSplitIcons = 1;         // MapOpenSplitIcons (mapzero 2026-12-15; S-051; default on since 2.0.2): a split
                                       // open's markers are built with the held marker attach (after frame 1's draw), not in frame 1
    int mapOpenSplitMarginMs = 2;      // MapOpenSplitMarginMs: a split that removes the red frame leaves both frames this far under 28 ms (0-10); live
    int menuPreviewRefreshOnce = 0;    // MenuPreviewRefreshOnce (mapplay 2026-12-15; S-051; default 0 until reviewed and measured):
                                       // menus/preview_refresh_once.cpp, the menu character's refreshes of one page opening: only
                                       // the last one run; start-up install when != 0 (needs NpcCreationPacing), then live 0/1
                                       // (lab: 2 = one line per menu activation)
    int menuFigureKeepCloth = 0;       // MenuFigureKeepCloth (menufigure 2026-12-23; S-051 / S-071):
                                       // menus/menu_figure.cpp, the menu character's unchanged cloth kept at a menu opening and started
                                       // again as a new one (lab 2: goes on as it hung); start-up install when != 0 (needs
                                       // ClothRegisterLite 3), then live 0/1
    int menuPreviewRefreshLater = 0;   // MenuPreviewRefreshLater (mapmargin 2026-12-15; S-051; default 0 until reviewed and measured):
                                       // that last refresh at the end of the open's frame when the page does not show the character;
                                       // needs MenuPreviewRefreshOnce; live 0/1
    int captureShadowPoolKeep = 1;     // CaptureShadowPoolKeep (maplocal 2026-12-15; S-051; default on since 2.0.2):
                                       // render/capture_shadow_pool.cpp, the world view's shadow page texture kept over a
                                       // scene capture (the local map's pictures); start-up install when != 0, then live 0/1
    int screenshotReadbackKeep = 0;    // ScreenshotReadbackKeep (maplocal3 2026-12-16; S-051; default 0 until reviewed and measured):
                                       // saves/save_thumb.cpp, the memory a menu's or save's screenshot is copied into kept for the next
                                       // one; needs SaveThumbnailAsync; live 0/1
    int captureFsrCopySkip = 0;        // CaptureFsrCopySkip (maplocal3; S-051; default 0 as above): render/capture_fsr_skip.cpp, no colour
                                       // copy for FSR 3 in scene captures it does not upscale; start-up install when != 0, then live 0/1
    int transientHeapKeepMB = 0;       // TransientHeapKeepMB (maplocal3; S-051; default 0 as above, 128 meant): memory/transient_heap_keep.cpp,
                                       // free transient heaps kept up to this; start-up install when > 0, then live 0..1024
    int mapCaptureAnimWakeFix = 1;     // MapCaptureAnimWakeFix (menuanim 2026-12-13; S-051; game bug; default on
                                       // since 2.0.2): menus/map_capture_anim.cpp, the local map's scene captures leave the drawn
                                       // components' render times as they were; start-up install when != 0, then live 0/1
    bool mapOpenPageFirst = true;     // MapOpenPageFirst (maptouch 2026-12-16; S-051; default on since 2.0.2):
                                       // menus/map_open_page.cpp, the map opened after another tab of the menu: its page is set
                                       // before the player menu is built, as on the game's other openings (start-up, then live)
    int pauseOpenPageFirst = 1;        // PauseOpenPageFirst (pauseopen 2026-12-23; S-051 / S-071):
                                       // menus/pause_open_page.cpp, Esc and Help: the menu is built on their page at once, not on the Character
                                       // page first; start-up install when != 0, then live 0/1 (lab: 2 = compare with the game's order)
    int mapLocalCaptureLazy = 1;       // MapLocalCaptureLazy (mapcapbuild 2026-12-13; S-051; default on since 2.0.2):
                                       // menus/map_local_capture.cpp, the local-map capture pairs of a map open (the map pages'
                                       // two set-up pairs and the map menu's own) run placement-only while the world page is
                                       // shown, one full pair run just before the local page's next read; start-up install when
                                       // != 0, then live 0/1
    int mapLocalCaptureOnce = 0;       // MapLocalCaptureOnce (maplocal2 2026-12-15; S-051; default 0 until reviewed and measured):
                                       // menus/map_local_capture.cpp, an open on the local page: one set-up pair instead of two,
                                       // the activation pair's depth picture a few frames later; needs MapPopupSpread and WaterInfoSkip
                                       // (its detour counts the water work; without it nothing is left out, one log line); start-up
                                       // install when != 0, then live 0/1 (lab: 2 set-up pairs only, 3 activation only)
    int mapLocalCaptureInsideLater = 1;  // MapLocalCaptureInsideLater (mapinframe 2026-12-16; S-051; default on since 2.0.2):
                                       // menus/map_local_capture.cpp, an open on the local page in an interior: the opening frame's two
                                       // set-up pairs without material swap and captures, one pair at that frame's end; needs
                                       // NpcCreationPacing, MapPopupSpread and WaterInfoSkip; start-up install when != 0, then live 0/1
    int mapLocalShadersAhead = 1;      // MapLocalShadersAhead (mapinframe 2026-12-17; S-051; default on since 2.0.2):
                                       // menus/map_local_capture.cpp, behind a loading screen into an interior the game's own map
                                       // Trigger (captures stubbed) + Quit once, so the pieces' shaders for the map's material are
                                       // asked for before the first map opening, never once the fade to the game has begun; needs
                                       // NpcCreationPacing (its frame hook) and PrepareCollisionBehindLoadingScreen (the fade hook); installs
                                       // the module's hooks; start-up install when != 0, then live 0/1
    int itemTileFast = 1;              // ItemTileFast (tilefastbuild 2026-12-11; S-051): menus/item_tile_fast.cpp, the container item list
                                       // build's re-use walk skipped when the list starts empty and its scroll-bar name search
                                       // remembered within one build; start-up install when != 0, then live 0/1 (lab: 2 = verify)
    int waterRebuildSkip = 1;          // WaterRebuildSkip (waterskip 2026-11-25; S-039): render/water_rebuild_skip.cpp, a water zone's
                                       // mesh rebuild asked only by the water visibility callback (every player-menu open / close) taken
                                       // back when the zone's mesh inputs equal its last rebuild's (Epic's UE 5.5 idea, narrower); start-up
                                       // install when != 0, then live 0/1 (lab: 2 = verify, the rebuild runs and its tree is compared)
    int menuGpuWarm = 3;               // MenuGpuWarm (S-108, gpuwarm 2026-12-10; default on since 2.0.2; the ini offers 3):
                                       // menus/menu_gpu_warm.cpp, r.AOGlobalDistanceFieldForceFullUpdate held while a player
                                       // menu is open, so the card's clock is up when the world returns (1 the whole menu,
                                       // resting after 5 s without input; 3 from the close press; lab 2 = from the old
                                       // engine's close request, measured too late); start-up, then live
    int menuPrebuildLoad = 0;          // MenuPrebuildLoad (S-051 P2, menuprebuild 2026-12-11; default 0 until reviewed and measured):
                                       // menus/menu_prebuild.cpp, the player menu's Slate built behind each loading screen so the
                                       // first open after it does not build it (1 on, 2 on + verify log); start-up, then live
    int menuPrebuildMB = 32;           // MenuPrebuildMB: the RAM cap of a tree built ahead (private bytes across the build)
    int menuPageAhead = 0;             // MenuPageAhead (S-051 stage 2, menupageahead 2026-12-11; default 0 until built, reviewed and
                                       // measured): menus/menu_pageahead.cpp, a spare inventory / magic / character page made behind
                                       // each loading screen and handed out at the open's CreateInstanceInternal (1 on, 2 on + verify
                                       // log); start-up (needs MenuPrebuildLoad's TakeWidget_Private detour, installed with it), then live
    int menuPageAheadMB = 32;          // MenuPageAheadMB: RAM cap of all spares together (log-only for the older keys; CharPageAhead keeps to it)
    int charPageAhead = 1;             // CharPageAhead (S-051, charpage 2026-12-23): the Character page and its skill rows made
                                       // ahead as objects (menus/char_page_ahead.h); start-up when != 0, then live. Lab: 2 verify, 3 timing log,
                                       // 4 timing log only, nothing made; the public build treats 2-4 as 1
    int tabPageAhead = 1;              // TabPageAhead (S-051, tabpage 2026-12-24): the Magic or Inventory page object made between the key press
                                       // (or click) and the page change (menus/tab_page_ahead.h); live when MapPageAhead's hook is installed (or this
                                       // key at start-up). Lab: 2 compare, 3 any class with times, 4 times only; the public build reads 2-4 as 1
    int menuPageAheadIdle = 0;         // lab MenuPageAheadIdle: also make spares in idle open-menu frames (user decision 1b; NOT built yet)
    int menuPageAheadTabs = 0;         // lab MenuPageAheadTabs: bit 1 hand out at tab switches too, bit 2 no G16 closing mark
    int mapPageAhead = 1;              // MapPageAhead (S-051 2b, mappageahead 2026-12-14; default on since 2.0.2): a
                                       // spare map page (MenuPageAhead's machinery, kind map) made behind loading screens and in idle
                                       // frames of the open map; binds held, fresh-image check, class allow-list; 2 = verify log
    int mapPageAheadIdle = 2;          // MapPageAheadIdle: 1 also in idle frames of the open map (user D2), 0 loading screens only
    int mapPageSlateAhead = 1;         // MapPageSlateAhead (S-051 2b P2, mappagep2 2026-12-14; default on since 2.0.2):
                                       // the held map spare's nested widgets get their Slate ahead (Construct held, replayed at the
                                       // open's take); needs MapPageAhead; 2 = verify log
    int menuOldHintDrop = 1;           // MenuOldHintDrop (S-051, mapmargin 2026-12-15; default on since 2.0.2): the button
                                       // hints the last menu left are taken out before the player menu is built (same detour); live 0/1
    int menuUnusedPageDrop = 1;        // MenuUnusedPageDrop (S-051, mapfirst 2026-12-15; default on since 2.0.2): the
                                       // session's first player-menu open does not build the unused character page the start of the
                                       // process left in the menu (menu_prebuild.cpp's TakeWidget_Private detour); 2 = log only (lab)
    int menuPrebuildMap = 0;           // lab MenuPrebuildMap (mapshell 2026-12-14): MenuPrebuildLoad also builds the shell with the map page (NOT equivalence-checked)
    int menuHintAhead = 1;             // MenuHintAhead (S-051, mapshell 2026-12-14; default on since 2.0.2): the player
                                       // menu's footer hints made ahead as objects in calm frames, handed out at the open's creates
                                       // (MenuPageAhead's CreateInstanceInternal detour); 2 = verify log, 3 = timing log (lab)
    int settingsPagesSpread = 1;       // SettingsPagesSpread (S-051 / S-071, setpages 2026-12-23): menus/settings_pages.cpp,
                                       // a settings page's rows made over several frames and the other pages filled in spare time;
                                       // start-up install when != 0, then live 0/1 (lab 2 = compare with the game's own rows)
    int slateCloseFast = 1;            // SlateCloseFast (S-051, setclose 2026-12-24): menus/slate_close.cpp, a closing menu's small
                                       // panels taken out of the application's lists by position instead of by a walk each; start-up
                                       // install when != 0 (lab: always, for its timing lines), then live 0/1 (lab 2 = compare with the walk)
    int slateCloseFastParts = 7;       // lab SlateCloseFastParts: 1 the two panel lists, 2 the object list, 4 the drawing data
    int settingsCloseSpread = 1;       // lab SettingsCloseSpread: 0 = SettingsPagesSpread leaves the closing pages' rows to the game
    bool qualityCustomFix = true;     // QualityCustomFix (game bug fix, S-051 / S-071): menus/quality_custom.cpp, the settings
                                       // menu's "Quality Level" row with "Custom" no longer sets all quality settings to Low and back;
                                       // start-up install, then live
    int menuPageAheadSlate = 0;        // lab MenuPageAheadSlate: stage 2b, the page's Slate / Construct ahead (needs the router hold; NOT built)
    int menuGpuWarmSignals = 3;        // lab MenuGpuWarmSignals: which close signals start mode 2 (1 player menu, 2 pause, 4 legacy)
    int gpuMenuShot = 1;               // GpuMenuShot (gpushot; public 1.3.0): menus/gpu_menu_shot.cpp, the menu backdrop's screenshot made
                                       // on the GPU; start-up install when != 0, then live 0/1; 3 = compare the next 4 with the
                                       // game's own picture (slow; lab: 2 = compute only + compare)
    int gpuMenuShotSpare = 1;          // [Fixes] GpuMenuShotSpare (menushotspare, S-051 stage 1d; public default on since 2.0.2): menus/gpu_menu_shot.cpp, the
                                       // takeover's zero placeholder texture is made ahead in a calm menu frame and handed out at the
                                       // next takeover (needs GpuMenuShot); live 0/1
    int gpuMenuShotSpareUploadAhead = 1;  // hidden [Fixes] GpuMenuShotSpareUploadAhead (spareup, S-051; default 1, live): the spare's
                                       // 32 MB upload pool made ahead on OPF-PoolAhead when its make is being prepared in a menu
                                       // (needs GpuPoolSpareAhead); 0 = as before (the render thread makes it at the make)
    int gpuMenuShotBuffersAhead = 1;   // [Fixes] GpuMenuShotBuffersAhead (firstbuild 2026-12-17, S-051; default 0, the lab ini too unless a test sets
                                       // it): menus/gpu_menu_shot.cpp, the takeover's two buffers (~63 MB at 4K) made behind a loading screen; live
    int gpuMenuShotProbeAhead = 0;     // [Fixes] GpuMenuShotProbeAhead (mapbuild13, S-051 design L1; public default 0): menus/gpu_menu_shot.cpp,
                                       // the back buffer's format learned during play by GpuMenuShot's own probe, so the session's first
                                       // menu screenshot is taken over too (needs GpuMenuShot); live 0/1
    int menuLoadKeep = 1;              // [Fixes] MenuLoadKeep (menus/menu_load_keep.cpp, menubuild): what a menu / dialogue loads synchronously
                                       // (widget classes, item classes, textures) stays loaded across garbage collections; start-up
                                       // install when != 0, then live 0 off / 1 keep (lab 2: observe, log each load, keep nothing)
    int menuLoadKeepMB = 64;           // [Fixes] MenuLoadKeepMB: cap of the kept set (estimated MB), 1..1024
    int mapPopupSpread = 21;            // MapPopupSpread (mapspread; public 1.3.0): menus/map_spread.cpp, the map's icon lists cleared
                                       // unseen are not built (1) and an equal rebuild keeps the icons (4); start-up install when
                                       // != 0 (needs NpcCreationPacing), then live 0, 1, 4, 5
    int mapIconKeep = 1;               // [Fixes] MapIconKeep (maponce; public, default off until a release): a closed map's icon
                                       // widgets, with their Slate trees, kept for the next open (1 = on; the lab's values: see
                                       // MapIconKeepMode). Start-up install when != 0 (needs MapPopupSpread != 0), then live
                                       // (applied at a frame end)
    int mapIconKeepInOpen = 1;         // MapIconKeepInOpen (maplocal 2026-12-15; S-051; default on since 2.0.2): the
                                       // same for markers the game clears and makes anew while the map is open (the local map's,
                                       // 0.1 s after its open); needs MapIconKeep; live
    int mapLocalListOnce = 0;          // MapLocalListOnce (maplocal2 2026-12-15; S-051; default 0 until reviewed and measured):
                                       // menus/map_spread.cpp, an open on the local map page: its markers wait while the game sets
                                       // up the other map and are built once, not twice; needs MapPopupSpread with 1 + 4 + 16
                                       // (the second part also MapLocalCaptureLazy or MapLocalCaptureOnce at the start); live
    int drawBehindLoading = 3;         // DrawBehindLoadingScreen (loadreveal; public 1.3.0): the still-frozen world is drawn for
                                       // this many frames behind the opaque loading screen from StreamBehindLoadingScreen's
                                       // start (no unfreeze, no gate hold; 0 off, 2..10; live; needs StreamBehindLoadingScreen,
                                       // PrepareCollisionBehindLoadingScreen's fade hook and NpcCreationPacing's frame hook)
    int loadingScreenKeepsMoving = 1;  // LoadingScreenKeepsMoving (loadmove 2026-12-23; S-115; 0 at start = nothing hooked):
                                       // loading/loading_redraw.cpp, the render thread draws the loading screen's last picture
                                       // again with a later time while the game thread is stuck in a long loading step;
                                       // start-up install, then live 0 / 1
    bool hdrMenuRows = false;          // HdrMenuRows (off by default): an HDR section on the PC Graphics page (HDR,
                                       // peak, paper white, black floor, mid-tone; start-up only; needs NpcCreationPacing)
    bool hudAspectRow = false;          // HudAspectRow (off by default): a "HUD Aspect Ratio" row (4:3 / 16:9 /
                                        // 21:9 / 32:9 / Wide) in the Graphics page's General section (start-up only)
    bool dlssRayReconstruction = false;  // DlssRayReconstruction (off by default, trade-off): a "DLSS - Ray
                                         // Reconstruction" row in the Graphics page's Advanced section (start-up only)
    bool hdrGamma22 = false;           // HdrGamma22 (TRADE-OFF, off by default: a look change, user 2026-10-31; HDR only): the HDR picture's darks as an SDR
                                       // monitor shows them (gamma 2.2), the curve refitted in memory (live; needs NpcCreationPacing)
    bool hdrMenuBackground = false;    // HdrMenuBackground (TRADE-OFF, off by default): the player menu's background
                                       // in HDR10 shown at the world's nits, not its PQ values as colour (start-up install, live)
    bool hdrSaveThumbnail = false;     // HdrSaveThumbnail (TRADE-OFF, off by default): a save's thumbnail made in
                                       // HDR10 converted the same way (start-up install, live)
    int hdrGamma22White = 95;         // not in the shipped ini: HdrGamma22's reference white = this / 10 x the Mid-Tone (live)
    bool hitchLedgerTickSplit = false; // HitchLedgerTickSplit (diagnostic, public since 1.2.3): diagnostics/tick_split.cpp, the
                                       // game thread's tick time by kind, class and group to OblivionPerfFix-ticksplit.csv
                                       // (needs HitchLedger=1; installed only if on at start-up, then live)
    bool vramCounterFix = true;        // VramCounterFix: the Graphics page's "Show VRAM" counter shows the game's video
                                       // memory use and budget instead of 0/0 (game bug; start-up install, live)
    bool shaderScreenAfterDriverChange = true;   // ShaderScreenAfterDriverChange (game bug): the game's first-launch
                                                 // shader screen at start-up after a driver/card change (start-up only)
    bool npcCreationPacing = true;    // NpcCreationPacing: far-away NPC creation spread over frames 
    int pacingBudgetMs = 4;           // not in the shipped ini: NPC unit time per frame before far units wait
    int pacingMinDistance = 4096;      // not in the shipped ini: only actors farther than this (game units) wait
    int pacingMaxLagFrames = 15;       // not in the shipped ini: work older than this many frames runs regardless
    bool clothBuildDefer = true;       // ClothBuildDefer: npcs/cloth_defer.cpp, a far, unseen NPC's first cloth simulation
                                       // build waits a few frames, repeated requests merge (needs NpcCreationPacing; timing
                                       // change; start-up install on the version.dll route, then live)
    int clothDeferQuietFrames = 6;     // not in the shipped ini: ... frames without a new request before it is built
    bool pacingUseSlack = true;        // not in the shipped ini: under a frame-rate cap, use the cap's sleep as budget
    bool pacingFlowWait = true;        // not in the shipped ini: a level flow waits for the main queue instead of draining it
    bool pacingOwnerWalk = true;       // PacingOwnerWalk (mkusm, first version of public PR #25): a non-actor in a delegate's owner
                                       // chain (equipment, hair) does not end the walk to its actor, so a far unseen character's
                                       // equipment / hair steps are paced like its other steps (live)
    bool pacingHairActor = true;      // PacingHairActor (npcunits 2026-11-12): a hair step is paced by its character (found through
                                       // the hair mesh component it sets), not counted as near because its owner is the hair asset
    bool pacingFlowProgress = true;   // PacingFlowProgress (drainfix 2026-11-12): a waiting level flow's 8-frame bound also counts
                                       // creates run with older OT frames owed and a head create waiting for its loads (live)
    int fadeInUnseen = 1;              // FadeInUnseen (stampfix 2026-11-13; Epic's idea, UE 5.5.0 8dd2cb4237): a far character in its
                                       // spawn fade-in whose meshes the renderer has not drawn for 200 ms no longer counts as
                                       // rendered, so it stops animating then instead of 1 s after its first frames' stamps
                                       // (start-up install, then live; needs NpcCreationPacing)
    int fadeInUnseenWindowMs = 200;    // not in the shipped ini (lab): FadeInUnseenWindowMs (50-900)
    int pacingBaseGate = 28;            // PacingBaseGate (basegate 2026-11-12): a far, unseen NPC's appearance / equipment / hair
                                       // step runs after the actor tick only if the frame stays within a target (0 = off, 1 = 25 ms,
                                       // 18-50 = that target in ms; live)
    int pacingGateBoundFrames = 45;    // PacingGateBoundFrames (gate2 2026-11-13): a unit PacingBaseGate holds runs by this age
                                       // (frames since it was queued) at the latest (10-180; live)
    int pacingGateFadeHoldMs = 0;      // lab PacingGateFadeHoldMs: the fade hold (0 = off; lab builds only; live)
    int pacingGateShownHoldMs = 1000;     // PacingGateShownHoldMs (hold2; public 1.5.0, 0 until the release flips it; 1000 when on):
                                       // visual-only hold of a held far character's spawn fade-in (0 = off, 1-2000 ms bound;
                                       // hook installed at start-up when > 0, not on the OBSE64 route; then live)
    int pacingGateShownHoldEnd = 10;   // PacingGateShownHoldEnd: tenths of the game's fade value (5 at the start, 0 at its end,
                                       // 4 per second) at which a held character's units are due now (soft from +0.5); the
                                       // visual hold ends at +0.5 at the latest (5-25; live)
    int pacingGateDueHold = 1;         // PacingGateDueHold (bhhold 2026-11-30, S-005; public, on since 2.0.0): a
                                       // soft-due unit the shown-hold spread has no slot for this frame keeps waiting while the
                                       // gate's own test would hold it, instead of running by today's rule / the fade rate; it
                                       // may still run in a spread slot, by room, calm, the bound or due now (0 = off; live)
    int pacingGateCalmMs = 17;         // PacingGateCalmMs: a held unit may also run on a frame whose own time stays below this
                                       // (0 = off, 10-30; live)
    int pacingGateNearM = 100;         // PacingGateNearM: PacingBaseGate never holds an actor nearer than this (m, 0-500; live)
    bool createPreloadEarly = true;   // CreatePreloadEarly (drainfix 2026-11-12): a far create held back by the pacing budget
                                       // requests its loads at once (live; needs CreatePreload)
    int impactPreload = 1;             // ImpactPreload (impactload 2026-11-12; 2 = log first uses only): the hit-effect classes of the game's impact table
                                       // (every surface) and its blood effect class are loaded in the background before the
                                       // first fight and kept (start-up install, then live; needs NpcCreationPacing)
    int createAhead = 1;               // CreateAhead (aheadport 2026-11-16; public, 0 until a release flips it): the SpawnActor
                                       // half of a character create is done seconds earlier in frames with frame-cap slack and
                                       // taken by the game's own create (start-up install, then live; needs NpcCreationPacing,
                                       // CreatePreload; RowPreload for the references of cells ahead)
    int createAheadSlackMs = 4;        // CreateAheadSlackMs: a build only follows a frame that slept at least this long in the
                                       // frame cap (1-14; live)
    int createAheadPool = 24;           // CreateAheadPool (aheadwide 2026-11-18): 0 = at most 12 actors held, spares while < 8;
                                       // 12-32 = at most N held, spares while < N - 4, a spare of a base form idle 20 s makes
                                       // room for a base form in use (live)
    int createAheadLevelled = 1;       // CreateAheadLevelled (rollahead 2026-11-18, S-005): 1 = the game's levelled spawns already
                                       // made (run-time references, ids FF......) in the cells RowPreload walks ahead are built
                                       // ahead as references, as placed characters are (live)
    int createAheadMenuKeep = 1;       // CreateAheadMenuKeep (dlgclose2 2026-12-03, S-050; public, on since 2.0.0): 1 = actors built
                                       // ahead are not destroyed when an in-game menu or a conversation opens (their physics
                                       // removals would all land in the first physics step after the close); they are never
                                       // taken by a create and are destroyed after the close, one per frame (live)
    int createAheadDueMs = 25;          // CreateAheadDueMs (gateahead 2026-11-27, S-005; public, default 0): 0 = builds only after
                                       // frames with cap slack; 18-33 = a reference noted in the row ahead may also be built after a
                                       // frame without slack when the next frame stays within this many ms with it (live)
    int cellObjectPreload = 1;         // CellObjectPreload (preload 2026-11-18, S-008; public, 0 until a release flips it): the
                                       // form asset and actor class of every object in a cell RowPreload loaded ahead are
                                       // requested in the background (start-up install, then live; needs CreatePreload, RowPreload)
    int cellObjectPreloadRelook = 1;   // CellObjectPreloadRelook (bookrelook 2026-11-23, S-008; public, default 0): with CellObjectPreload, the
                                       // cells it walked ahead are walked again at the grid change and their base forms looked up
                                       // again (live)
    int rowPreload = 1;                // RowPreload (rowpreload 2026-11-12): the next row of exterior cells the game asks for is loaded
                                       // ahead, one per calm old-engine frame, and parked in the cell buffer (the 2006 game's
                                       // preload; start-up install, then live; needs CellBufferPacedEvict and NpcCreationPacing)
    int streamOutEndPlaySlice = 4;     // StreamOutEndPlaySlice (epicport 2026-11-12; Epic UE 5.6.0 dfeb9ecce7): a streamed-out
                                       // level's actors get EndPlay in batches of this many actors inside RemoveFromWorld's own
                                       // time limit instead of all in the finishing call (0 = stock; start-up install, then live)
    int startupBarFinish = 2;          // StartupBarFinish (loader106 2026-11-16, S-058; 0 until the release flips it): the old
                                       // engine's loading-bar finish loop ends at its first step: 1 = the first loading menu of
                                       // the process (start-up), 2 = every loading menu (start-up install when != 0, then live)
    int pluginPrefetch = 1;            // PluginPrefetch (gapfix 2026-11-16, S-058; 0 until the release flips it): a low-priority
                                       // thread reads the active plugin files once at start-up into the file cache (start-up)
    int menuFilePrefetch = 1;          // MenuFilePrefetch (s050first 2026-12-09, S-050 / S-051; 0 until the release flips it): a
                                       // low-priority thread reads the loose menu files (Data\Menus) once at start-up (start-up)
    int topicSort = 1;                 // TopicSort (gapfix 2026-11-16, S-058; 0 until the release flips it): the old engine's
                                       // dialogue-topic list sort as a stable merge sort, same comparison, identical order
                                       // (start-up install when != 0, then live; lab: 2 = verify against the game's sort)
    int formCastCache = 1;             // FormCastCache (s058cut 2026-12-03, S-058; on since 2.0.0): the old engine's
                                       // per-form component table (26 dynamic_casts, exe+0x692E4D0) from a cache per form class
                                       // (start-up install when != 0, then live; lab: 2 = compare against the game's casts)
    int ownerScanHint = 1;             // OwnerScanHint (s058cut 2026-12-03, S-058; on since 2.0.0): the info reset's
                                       // topic-of-info walk (exe+0x684DB60) checks the previous answer's topic first
                                       // (start-up install when != 0, then live; lab: 2 = compare against the game's walk)
    bool resetLoadersNoFlush = true;  // ResetLoadersNoFlush (epicport 2026-11-12; Epic UE 5.4.0 0d790f0ba5): ResetLoaders of a
                                       // package without a loader linker returns without FlushAsyncLoading (start-up, then live)
    int gcMarkPriority = 1;            // GcMarkPriority (gc104 2026-11-15, gcprobe's design): a task worker below the level runs
                                       // its part of a GC pass's mark at normal (1) or above normal (2) priority, then goes back
                                       // (start-up install when != 0, then live; memory/gc_mark_priority.cpp)
    int gcPrepAhead = 1;               // GcPrepAhead (gcprepbuild 2026-11-19, S-041): pending streamed-out levels prepared for
                                       // the next GC pass (the engine's PrepareStreamedOutLevelForGC) in calm frames of the last
                                       // second before it, oldest first (start-up install, then live; memory/gc_prep_ahead.cpp)
    int gcPrepAheadMinAgeMs = 3000;    // not in the shipped ini: a level must have been pending this long
    int gcPrepAheadMaxPerFrame = 2;    // not in the shipped ini: levels a frame
    int gcPrepAheadBudgetUs = 500;     // not in the shipped ini: no further level once a frame's preparations took this long
    int gcPrepAheadWindowMs = 1000;    // not in the shipped ini: how long before the predicted pass
    int gcPassAfterBusy = 1;           // GcPassAfterBusy (gchold 2026-11-14): a due timer GC pass waits through busy frames
                                       // (cell added / removed, character steps run, frame >= 13 ms at the call) with the
                                       // engine's own one-frame delay, up to a bound (0 off, 1 = 500 ms, 100-1000 ms; start-up
                                       // install, then live; memory/gc_pass_after_busy.cpp)
    bool inventoryEffectsBoxFix = true; // InventoryEffectsBoxFix (issue #90): the inventory's Effects box shows after the inventory was closed on a row
    bool creatureAnimPreload = true;  // CreatureAnimPreload (kfbuild 2026-11-13): the creature queue step always queues the
                                       // skeleton folder's animation files, as summons do (one byte; live)
    int npcDeferAnimInit = 0;          // [Fixes] NpcDeferAnimInit (lab, deferanim 2026-11-13): far characters' units before the post-actor tick
                                       // init their animation with the reference pose, first pose by the engine's update or at
                                       // the post-actor tick (1; 2 = also the deferred layer links); start-up install, then live
    bool pacingLeanFlowDrain = true;  // PacingLeanFlowDrain: a level flow at its wait bound drains the owed main queue only;
                                       // the waiting delegates stay queued (live; PR #25)
    int pacingFlowWaitFrames = 8;      // not in the shipped ini: ... up to this many frames while the queue progresses (3 = 0.17)
    int pacingFadeAware = 1;           // not in the shipped ini: PacingFadeAware (npcjitter): 1 = a far NPC still fully invisible in
                                       // its spawn fade-in (dither >= 3) counts as unseen, so its appearance / equipment / hair may
                                       // wait like a hidden far NPC's (live); 0 = only fix 15's "rendered" test (1.2.2). Lab: 2 = near
                                       // ones too; 3 (fadenear) = far-seen and near, equipment and hair only, after the appearance
    bool memoryRelief = true;          // MemoryRelief: when Windows runs short of memory, LumenKeepArrayCapacity and UploadMemoryKeep (and 4 for VRAM) give theirs back
    int memoryReliefRamMB = 1024;      // not in the shipped ini: UploadMemoryKeep gives back while available RAM is under this (3 s)
    bool vramRelief = false;           // not in the shipped ini: MemoryRelief's video-memory stages (RAM/commit relief stays)
    bool vramReliefPauseTranslate = false; // not in the shipped ini: MemoryRelief's old stage 2 (pause parallel translate for VRAM)
    int memoryReliefCommitMB = 1024;   // not in the shipped ini: LumenKeepArrayCapacity and UploadMemoryKeep while available commit + page file growth room is under this
    int sharedMemoryGpu = 2;           // SharedMemoryGpu (memory_monitor.cpp): on a GPU that uses system RAM as its memory (D3D12 UMA:
                                       // integrated GPUs, APUs, handhelds) the memory-keeping fixes act as the game; 2 = when the
                                       // game's GPU is one, on Windows itself (not Wine/Proton/CrossOver) with under 20 GB of RAM
                                       // installed; 1 = always (test on any PC), 0 = never; live
    bool navmeshBuildNoBusyWait = true; // NavmeshBuildNoBusyWait: navmesh tile builds never run inside another task's busy wait
    bool busyWaitFlagCheck = true;      // BusyWaitFlagCheck: a busy-waiting worker checks every task it picks up (UE 5.3 checks only the
                                        // first): tasks that must not run inside busy waits (NavmeshBuildNoBusyWait's tiles) never do; live
    bool gpuSceneKeepCapacity = true;  // GpuSceneKeepCapacity: GPU scene buffers keep their capacity instead of shrink/grow re-creations
    bool commandAllocatorTrim = true;  // CommandAllocatorTrim: D3D12 command allocator pools shrink back to recent need
    int cmdMemPregrow = 1;             // CmdMemPregrow: direct allocators pre-grown before the first world: 0 off, 1 automatic size, else the size (start-up)
    int cmdMemGiveBackHeadroomMB = 512; // not in the shipped ini: CmdMemPregrow gives back what the session has not used, once, when within this much of the budget for 3 s; 0 = never (start-up)
    int allocatorTrimWindowSeconds = 20; // not in the shipped ini: the window whose peak of allocators in flight is kept
    int allocatorTrimHeadroomMB = 2048; // not in the shipped ini: CommandAllocatorTrim trims the copy pool only within this much of the budget (0 = always)
    bool gpuPoolSpareAhead = true;    // GpuPoolSpareAhead: memory/gpu_pool_spare.cpp, one spare D3D12 video-memory pool per growing
                                       // allocator made ahead on our thread (needs GpuPoolKeepMB; start-up install, then live). 0 until the release
    int residencyFreshNew = 1;         // ResidencyFreshNew: memory/residency_fresh.cpp, a newly tracked D3D12 heap / resource counts as
                                       // just used in UE's residency manager (start-up install, then live). 0 until the release
    int gpuPoolSpareQuietMs = 0;       // not in the shipped ini: GpuPoolSpareAhead makes a spare only once no video-memory pool was
                                       // made or taken for this many ms (0 = at once; 0..2000; live; review S3, for the A/B)
    int gpuPoolKeepIniMB = 0;          // GpuPoolKeepMB as written in the ini (before the 0..4096 clamp; for the start-up log line)
    int gpuPoolKeepMB = 384;             // GpuPoolKeepMB: memory/gpu_pool_keep.cpp, empty D3D12 texture/buffer pools kept up to this
                                       // many MB instead of destroyed 20 frames after going empty (start-up install when > 0, then
                                       // live; 0 later = given back one per allocator per frame). 0 until the release
    int allocatorTrimCopyFloor = 64;    // AllocatorTrimCopyFloor (live): CommandAllocatorTrim gives back no copy allocator below this many, counting those in use; it makes none (0 = no floor; not over budget). 0 until the release, which sets 64
    bool copyAllocatorShare = false;   // CopyAllocatorShare (S-106): memory/copy_allocator_share.h, up to 16 copies share one copy command
                                       // allocator while 64 or more are out (behind loading screens); live; 0: tried on one AMD card only
    int immediateAllocatorLists = 0;   // not in the shipped ini: CommandAllocatorTrim part 2, lists the immediate context records per allocator
    bool logFile = true;               // [General] LogFile: 0 = no OblivionPerfFix.log except a GPU crash report (start-up only; lab builds ignore it)
    bool gpuCrashReport = true;        // [General] GpuCrashReport: DRED + memory report in the log at a GPU crash
    bool gpuMemoryRecord = false;      // [General] GpuMemoryRecord: the D3D12 heaps / resources made and freed, for that report (start-up only)
    bool crashReport = true;           // [General] CrashReport: where a crash happened, to OblivionPerfFix-crash.txt (start-up only)
    bool hangReport = true;            // [General] HangReport: every thread's stack when a frame does not end (start-up only)
    int hangReportSeconds = 10;        // [General] HangReportSeconds: the hang record's time (5..120; live)
    int gpuPassMarkers = 0;            // [General] GpuPassMarkers: 1 pass names in DRED, 2 AMD markers (RGD/RGP), 3 both (installed at start-up when not 0, then live)
    int statsIntervalSeconds = 60;     // 0 = no periodic stats in the log
};
Config LoadConfig(const wchar_t* iniPath);

// ---- streaming/nav_link_fast.cpp (NavLinkFast) ----
bool InstallNavLinkFast(bool beforeGameCode, int mode);  // findConnectingPolys' and connectExtLinks' calls redirected (start-up only)
void SetNavLinkFast(int mode);                           // live, once installed: 1 fast, else the game's (lab: 2 checked)
void LogNavLinkFastStats();
int NavLinkFastTestFind(int mode, void* nav, const double* va, const double* vb, void* fromTile, int fromPolyIdx, uint8_t* tile, int side,
                        void* cons);  // self-test only
int NavLinkFastTestOriginal(void* nav, const double* va, const double* vb, void* fromTile, int fromPolyIdx, uint8_t* tile, int side,
                            void* cons);  // self-test only
int NavLinkFastTestSkip(const uint8_t* tile, const uint8_t* target, int side);  // self-test only: 0 = the call is made
uint8_t* NavLinkFastTestSite(int which);   // self-test only: -1 the findConnectingPolys call, 0-3 addTile's connectExtLinks calls
// ---- framegen/frame_cap_start.cpp (FrameRateLimitAtStart, game bug) ----
bool FindFrameCapStart();
uint8_t* AltarCommandSetter();  // Altar's command setter, bool (const {FString name, FString value}*, bool force); nullptr if not found
bool InstallFrameCapStart(bool beforeGameCode, int mode);  // start-up only (version.dll and OBSE64 routes, while T's state is off)
bool FrameCapStartTestPatched();                           // self-test: T's entry jump and trampoline
bool FrameCapStartTestRun(void* fakeOrig, void* fakeGetter, void* fakeHash, void* fakeFind, void* fakeSet, const void* name,
                          const uint8_t* state, int menu, int mode, bool on, bool reset, int caller, const uint8_t* reflex,
                          int32_t* const* valueSlot, const uint32_t* vendor);  // self-test: one hook call with fakes (caller 1 = FSR's sink)
const uint32_t* FrameCapStartTestVendor();                 // self-test: GRHIVendorId as found through T's vendor check
// ---- streaming/nanite_stream_buffers.cpp (NaniteInitialRootPages; the probe and minimums are lab-only) ----
bool FindNaniteStreamBuffers();                   // ProcessNewResources' three resizes (the root-page variable is checked against it)
int32_t* FindNaniteRootPagesVar();                // r.Nanite.Streaming.NumInitialRootPages' value (nullptr if not found)
bool SetNaniteInitialRootPages(int pages, bool beforeGameCode);  // NaniteInitialRootPages (start-up only, both routes)
// ---- render/water_info.cpp (WaterCaptureFsrSkip / NoRhiFlush / NoOcclusionWait / FastMeshScan) ----
bool InstallWaterCapture(bool beforeGameCode, bool gtDetour);  // start-up only; gtDetour = UpdateWaterInfoRendering too (WaterInfoSkip, lab WaterInfoProbe)
void SetWaterCaptureFsrSkip(bool on);
void SetWaterCaptureNoRhiFlush(bool on);
void SetWaterCaptureNoOcclusionWait(bool on);
void SetWaterCaptureFastMeshScan(int mode);
void LogWaterCaptureStats();
const char* WaterInfoTestScan();
bool WaterInfoTestOccTrampoline();
bool WaterInfoTestPatched();
const char* WaterInfoTestHooks();
bool WaterInfoTestTrampoline();
bool WaterInfoTestMismatch();
// ---- render/rt_build_batch.cpp (RayTracingBuildBatch) ----
// new meshes' ray-tracing builds (InitRHI's build requests on the render thread) queued in the engine's geometry manager
// instead of built one at a time, then all built as one batch at the start of the next scene render (Render's vtable
// slot wrapped). Same builds, same frame.
bool InstallRayTracingBuildBatch(bool beforeGameCode);   // start-up only
void SetRayTracingBuildBatch(bool on);                   // live
void LogRayTracingBuildBatchStats();
bool RayTracingBuildBatchDecide(bool on, int32_t priority, int32_t mode, bool fromInitRhi, bool renderThread, bool inRender,
                                int32_t budget, uint8_t fastBuild, uint8_t allowUpdate);   // true = queue (pure; self-test)
struct RayTracingBuildBatchInfoOut {
    uint8_t* callSite = nullptr;   // CreateRayTracingGeometry's call, now to the gate
    uint8_t* region = nullptr;     // [0] jmp to the gate, [16] the request function's queue path
    void** slot = nullptr;         // Render's vtable slot, now the wrapper
    void* hook = nullptr;          // the wrapper
    uint8_t* request = nullptr;    // the game's RequestBuildAccelerationStructure
    void* render = nullptr;        // the game's Render
    void* immediate = nullptr;     // the immediate command list (the early batches')
};
bool RayTracingBuildBatchInfo(RayTracingBuildBatchInfoOut* out);   // self-test
bool RayTracingBuildBatchFlushFirst(uint64_t queuedScratch, int32_t queued, uint64_t scratch);  // the cap's decision (pure)
bool RayTracingBuildBatchQueueForTest(const void* manager, int32_t* count, uint64_t* scratch);  // self-test: the queue reading


// ---- view_rename_guard.cpp (ViewRenameGuard: closes UE-217692, view creation vs pool defragmentation) ----
struct ViewRenameGuardInfoData {
    uint8_t* createView = nullptr;         // FD3D12View::CreateView
    uint8_t* onAllocationMoved = nullptr;  // FD3D12ResourceLocation::OnAllocationMoved
    uint64_t stale = 0, recentOnly = 0, repairs = 0, guarded = 0, moves = 0;
    uint8_t* uavUpdateDescriptor = nullptr;  // FD3D12UnorderedAccessView::UpdateDescriptor (identifies UAVs, slot 2)
    uint64_t counterLeft = 0;                // counter UAVs not repaired in mode 1
};
bool FindViewRenameGuard();
bool InstallViewRenameGuard(int mode);  // start-up only; 1 repair (not counter UAVs), 2 count only, 3 repair all
void SetViewRenameGuardMode(int mode);  // 0 = pass through (switchable while the game runs)
bool ViewRenameGuardRepairing();        // installed and repairing (mode 1 or 3): RdgParallelTranslate's frame fence may be used
void LogViewRenameGuardStats();
bool ViewRenameGuardInfo(ViewRenameGuardInfoData* out);
void ViewRenameGuardTestSetOriginals(void* createView, void* onAllocationMoved);  // self-test: fakes instead of the game

// ---- mem.cpp ----
struct Section {
    uint8_t* begin = nullptr;
    uint8_t* end = nullptr;
    bool Contains(const void* p) const { return p >= begin && p < end; }
};
struct GameModule {
    uint8_t* base = nullptr;
    Section text, rdata, data;
    uint32_t timeDateStamp = 0;
    uint32_t sizeOfImage = 0;
};
// module = nullptr: the process exe. Tests pass a mapped copy of the game exe.
bool InitGameModule(GameModule& out, HMODULE module = nullptr);
// Whether this exe is a build we know. An unknown one gets one plain log line; nothing is switched off because of it
// (each fix checks its own code).
bool NoteGameBuild(const GameModule& game);
bool ParseModule(GameModule& out, HMODULE module);  // another module's sections (Game unchanged)
const GameModule& Game();
// Whether [p, p + n) is committed readable memory now (no guard page): one VirtualQuery per region the range touches (S-103).
bool ReadableRange(const void* p, size_t n);
// The FNamePool in the exe's .data (address of its FNameEntryAllocator), or nullptr: one scan; false candidates are answered
// with readability checks instead of a caught access violation (S-103). tick_split, menu_load_keep and the lab name readers.
const uint8_t* FindFNamePool(const GameModule& game);
bool FNamePoolAt(const uint8_t* p, const uint8_t* regionEnd);  // one candidate {CurrentBlock, CurrentByteCursor} (self-test)
// Has the game started? (#128, found by MikalaiKryvusha.) Our set-up can be over seconds before the game's main thread has run
// at all (obse64_loader.exe with other loaders on a slow disk): then the exe's C runtime does not exist yet, and calling a
// function of the exe can crash. The game's name table is made by the main thread after the C runtime, and it can be looked for
// by reading memory only. FindFNamePool finds it once its first block is full (128 KB of names); its constructor stores about
// 3 KB, so a table that is found is a finished one. One look for all, once a round of the monitor thread (GameNamesTick).
// THE RULE for the monitor thread and for our other threads that no job of the game has woken: read the exe's memory at any
// time, call a function of the exe only once GameHasStarted() says so (or once something else that the game makes later proves
// it, e.g. its console manager or its D3D12 device).
struct GameNames {
    const uint8_t* pool = nullptr;  // FindFNamePool's answer, kept once it is there
    unsigned looks = 0;
};
constexpr unsigned kGameNamesLooks = 120;  // one look a round this often, then every tenth round, without an end
void GameNamesStep(GameNames& names, const GameModule& game);  // one round (self-test: its own state)
void GameNamesTick();            // monitor thread, once a round, before everything that asks below
const uint8_t* GameNamePool();   // the name table, nullptr = not there yet
unsigned GameNamesRound();       // monitor thread: the round that found it (1 = an ordinary start), 0 = not there yet
inline bool GameHasStarted() { return GameNamePool() != nullptr; }  // functions of the exe may be called
bool TakeGameNames(std::atomic<const uint8_t*>& slot);  // puts the table into an empty slot; true = done by this call
void GameNamesTestReset();       // self-test: as at start-up

// Byte pattern such as "C5 FC 28 1D ?? ?? ?? ?? 66 90".
struct Pattern {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> care;  // 1 = byte must match
    size_t size() const { return bytes.size(); }
};
Pattern ParsePattern(std::string_view text);
std::vector<uint8_t*> FindAll(const Section& s, const Pattern& p);
// The original search (memchr for the first byte): the same results as FindAll, slower.
std::vector<uint8_t*> FindAllReference(const Section& s, const Pattern& p);
// Start-up cost of the pattern searches (FindAll calls, their time, bytes searched, ScanVerify mismatches).
struct ScanStats {
    uint64_t calls, microseconds, bytes, mismatches;
};
ScanStats GetScanStats();
// 0 = fast search; 1 = also run FindAllReference on every search, log differences and use its result; 2 = only the
// reference search (the original start-up, for timing comparisons).
void SetScanMode(int mode);
using ScanObserver = void (*)(const Section& s, const Pattern& p, const std::vector<uint8_t*>& hits, uint64_t ticks);
void SetScanObserver(ScanObserver observe);  // self-test: sees every search
bool MatchesAt(const uint8_t* at, const Pattern& p);
// Absolute target of a RIP-relative operand: disp32 at insn+dispOffset, instruction length insnLen.
uint8_t* RipTarget(const uint8_t* insn, size_t dispOffset, size_t insnLen);
uint8_t* PrimaryFunction(const GameModule& game, const uint8_t* at);  // physics/bulk_insert.cpp: the .pdata function holding a code address (nullptr if none)
bool WriteCode(void* at, std::span<const uint8_t> bytes);
// A one-byte switch that is asked every second and whose write is refused (another mod's jump over the place): tried this many
// times, then left alone until its key goes back to the value in effect. Not once only: a page that another mod was patching
// at that moment can be written a second later.
inline constexpr int kLiveWriteTries = 5;
bool WritePointer(void** at, void* value);
void** FindImportSlot(uint8_t* base, const char* dll, const char* function);  // the import slot of dll!function
uint8_t* AllocNearGame(size_t size);  // read-write memory within rel32 reach of the game's code (nullptr if none)
uint8_t* AllocNear(const uint8_t* module, size_t sizeOfImage, size_t size);  // ... of another module's code
// ---- mem.cpp: other mods' hooks (obseparity, 2026-11-21) ----
// The OBSE64 route scans after other injected code ran (UE4SS, OBSE64 itself, other plugins), so a function may already
// start with another mod's jump. Forms recognised: E9 rel32, EB rel8, FF 25 [rip+d32] (an import thunk, whose slot lies
// in the module's own image with d32 != 0, is not counted), mov r64,imm64 + jmp r64 (also r8-r15), push imm32 + ret and
// push imm32 + mov [rsp+4],imm32 + ret.
struct JumpInfo {
    size_t length = 0;               // bytes of the jump instruction(s); 0 = not a jump
    const uint8_t* target = nullptr;  // its target (one hop)
    bool importThunk = false;         // FF 25 whose slot lies in the jump's own module image (d32 != 0): the module's own code
};
JumpInfo DecodeJump(const uint8_t* at);
// Follows jumps from `at` (at most 6 hops, readable memory only); the address where they end.
const uint8_t* FollowJumps(const uint8_t* at);
// "dwmapi.dll+0x1234", "anonymous executable memory", "unmapped memory" (for log lines).
void DescribeAddress(const void* p, char* out, size_t size);
// A foreign hook at `at`: a jump (not an import thunk) whose chain ends outside the module that holds `at`. finalTarget
// gets where it ends.
bool ForeignJumpAt(const uint8_t* at, const uint8_t** finalTarget = nullptr);
// Look-ups for functions we only CALL: FindAll; if it finds nothing, candidates whose first bytes are another mod's jump
// and whose remaining pattern bytes (from the end of the jump, at an instruction boundary within 15 bytes after it) match.
// readFrom = the lowest pattern offset the caller reads bytes at (a candidate whose overwritten bytes reach past it is not
// taken). One "[hook]" log line per hooked function found. Never use it for a function whose entry bytes we patch.
std::vector<uint8_t*> FindAllCallable(const Section& s, const Pattern& p, const char* tag, size_t readFrom = SIZE_MAX);
bool MatchesAtCallable(const uint8_t* at, const Pattern& p, const char* tag, size_t readFrom = SIZE_MAX);
// Patch sites: the description of a foreign hook whose jump covers any of [at, at + size) (a jump starting at most 13 bytes
// before), or nullptr when there is none. WriteCode refuses such a write with one "[hook]" line and returns false.
const char* ForeignHookOverlap(const void* at, size_t size, char* why, size_t whySize);
uint64_t ForeignHooksMet();  // [hook] lines so far (call-only look-ups through a hook + refused writes)
// A slot of the game's tables (not its import table) whose current value is another mod's code, or nullptr (WritePointer).
const char* ForeignPointerSlot(void* const* slot, char* why, size_t whySize);
// Our own code memory: AllocNear registers its regions; a stub allocated another way calls RegisterOwnCode (returns p).
void* RegisterOwnCode(void* p);
bool IsOwnCode(const void* p);
void UnregisterOwnCode(const void* base);
// Unwind info for a stub that has a stack frame and calls the game's code: without it a crash stack stops at the stub.
// PutStubFrame writes, into the stub's own memory block, the info (at infoAt, 4-byte aligned) and its RUNTIME_FUNCTION (at
// tableAt; several frames = consecutive entries, rising addresses) for the code [begin, end) of the block, which is the
// part with the frame: `prolog` bytes at its start set the frame up, codes = {offset, op | info << 4} pairs, last one
// first. Code outside the range counts as a leaf (return address at [rsp]). RegisterStubFrames after the block is final.
void PutStubFrame(uint8_t* block, size_t tableAt, size_t infoAt, size_t begin, size_t end, uint8_t prolog, std::span<const uint8_t> codes);
bool RegisterStubFrames(uint8_t* block, size_t tableAt, uint32_t count);
void UnregisterStubFrames(uint8_t* block, size_t tableAt);
BOOL FreeOwnCode(void* base);  // VirtualFree(base, 0, MEM_RELEASE) after taking it out of the registry
// Code ranges we wrote: writing there again (rollback, live switch) is never refused (WriteCode etc. record them).
void RecordOwnWrite(const void* at, size_t size);
bool OverlapsOwnWrite(const void* at, size_t size);
void ForgetOwnWritesForTest();
// CrashReport's owner registry (pubdiag): which key's install wrote an exe range or made a code region of ours. main.cpp wraps
// each install call in OPF_INSTALL("Key", call); RecordOwnWrite / RegisterOwnCode store that name and the installing function
// (an RVA in our DLL). TryOwnerOf: 1 = inside (or just past) a range we wrote, 2 = inside a code region of ours, 0 = neither,
// -1 = a registry lock was busy (try-locks only: safe in crash and hang reports).
struct InstallOwnerScope {
    explicit InstallOwnerScope(const char* name);
    ~InstallOwnerScope();
    InstallOwnerScope(const InstallOwnerScope&) = delete;
    InstallOwnerScope& operator=(const InstallOwnerScope&) = delete;
private:
    const char* prev_;
};
// Each install's result (1 true, 0 false, -1 no result) is noted for the crash / hang report's "installs" lines.
void NoteInstallResult(const char* name, int result);
template <class F> decltype(auto) InstallRun(const char* name, F&& call)
{
    InstallOwnerScope scope(name);
    using R = decltype(call());
    if constexpr (std::is_void_v<R>) {
        call();
        NoteInstallResult(name, -1);
    } else if constexpr (std::is_convertible_v<R, bool>) {
        R r = call();
        NoteInstallResult(name, static_cast<bool>(r) ? 1 : 0);
        return r;
    } else {
        NoteInstallResult(name, -1);
        return call();
    }
}
#define OPF_INSTALL(name, ...) (::opf::InstallRun(name, [&]() -> decltype(auto) { return __VA_ARGS__; }))
const char* CurrentInstallOwner();
int TryOwnerOf(const void* p, const char** owner, uint32_t* installerRva, const void** rangeBegin, bool returnAddress = true);
bool OsPageCacheTestPatchThunk(uint8_t* thunk, const uint8_t* stub);  // memory/os_page_cache.cpp, self-test  // self-test: refusal checks at a site it has written before
// VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, old) for the fixes that write code themselves (one compare-exchange):
// refuses (FALSE, one [hook] line) when another mod's jump covers or precedes the site as ForeignHookOverlap finds.
BOOL CodeSiteProtect(void* at, size_t size, DWORD* old);
// Code bytes that lie within one aligned 8-byte word, written with one compare-exchange (another thread sees either the old
// or the new bytes): for code other threads may run while we patch (before WinMain). False if they do not fit one word.
bool WriteCodeAtomicFits(const void* at, size_t size);
bool WriteCodeAtomic(void* at, std::span<const uint8_t> bytes);
uint64_t CodeWriteRetries();  // WriteCode copies retried because the page's protection changed under them
// ---- mem.cpp: load stage (obseparity, 2026-11-21) ----
// Where in the game's start OblivionPerfFix was initialised. InDllMain: as version.dll, from DllMain, before any game code
// (every start-up-only fix may install). BeforeWinMain: as an OBSE64 plugin, which OBSE64 calls on the main thread before
// WinMain. What is checked at run time is weaker: called on the process's first thread and no engine thread started in the
// exe yet (UE's crash-reporting thread from static init excepted). An OBSE64 that called plugins inside WinMain but before
// the engine starts its threads would pass too (review S5); the per-key audit assumed before WinMain. Late: anything else;
// the start-up-only fixes stay off then.
enum class LoadStage { InDllMain, BeforeWinMain, Late };
LoadStage CurrentLoadStage();
void SetLoadStage(LoadStage stage);  // Init
const char* LoadStageName(LoadStage stage);
// BeforeWinMain needs both: called on the process's first thread (its start address is the exe's entry point) and no other
// thread started in the exe yet (UE's engine threads, the task graph and the RHI threads all start in the exe).
LoadStage ClassifyLoadStage(bool onMainThread, int exeThreads);
struct ThreadCensus {
    bool ok = false;              // the snapshot worked
    bool currentIsEntry = false;  // the calling thread started at `entry`
    int threads = 0;              // all threads of the process
    int exeThreads = 0;           // threads started in [exeBase, exeBase + exeSize) other than at `entry`
    int crashThreads = 0;         // of those, UE's crash-reporting thread (started by the exe's static set-up; not counted)
    struct ExeThread { uint32_t rva; int64_t createdMs; bool crash; };  // start (exe offset), created ms after the process
    std::vector<ExeThread> exeStarts;
    std::vector<std::pair<std::string, int>> others;  // the other threads by the module they started in
};
ThreadCensus TakeThreadCensus(const uint8_t* exeBase, size_t exeSize, const uint8_t* entry);
// UE 5.3's FCrashReportingThread proc (WindowsPlatformCrashContext.cpp: the global GCrashReportingThread is constructed in
// static init and CreateThread()s CrashReportingThreadProc, which loops on WaitForMultipleObjects(IE_MAX, ..., false, 500)):
// recognised by that call (mov r9d,500 then a call through the exe's WaitForMultipleObjects import within its first bytes).
bool IsCrashReportingThreadStart(const uint8_t* exeBase, const uint8_t* start);

// ---- proxy.cpp ----
bool ResolveVersionProxy();

// ---- fixes ----
bool ApplyBoneUploadFix();      // bone_upload.cpp
bool ApplyAtmosphereDirtyFix(); // atmosphere.cpp
void SetAtmosphereDirtyFilterEnabled(bool enabled);  // atmosphere.cpp, switchable live
void SetAtmosphereLightFastPathEnabled(bool enabled);  // atmosphere.cpp, switchable live
bool AtmosphereLightFastPathInfo(uint8_t** ucab, int32_t* mobility, std::vector<uint32_t>* fields, size_t* thunks);
void SetAtmosphereLightCloudPathEnabled(bool enabled);  // atmosphere.cpp, switchable live
struct AtmosphereCloudPathInfoOut {
    uint8_t* setter = nullptr;  // FDirectionalLightSceneProxy::SetAtmosphereRelatedProperties
    void** vtable = nullptr;    // the proxy's vtable (the first of numVtables)
    int numVtables = 0, slot = -1;
    bool hooked = false;
    uint32_t compSurface = 0, compScale = 0, proxySurface = 0, proxyScale = 0;
    int32_t sceneProxy = -1;  // ULightComponent::SceneProxy, once found
    uint64_t posted = 0, applied = 0, late = 0;
    uint64_t inStep = 0, outOfStep = 0;  // before a change: the proxy held the light's previous values / other values
    uint64_t duringRebuild = 0, rebuilt = 0;  // checks skipped while a rebuild replaces the proxy; such rebuilds
    int pending = 0;
    struct Field { const char* name; uint32_t comp, size, dst; bool inLightInfo; };
    std::vector<Field> fields;  // what the path writes: component offset -> proxy (or its FLightSceneInfo) offset
    uint32_t lightInfo = 0;     // FLightSceneProxy::LightSceneInfo
    uint32_t component = 0;     // FLightSceneProxy::LightComponent (the sky-light check; 0: sky-only fields only)
    uint64_t notSky = 0;        // changes on directional lights the renderer did not draw as sky lights (rebuilt)
};
bool AtmosphereCloudPathInfo(AtmosphereCloudPathInfoOut* out);
// self-test: the game thread's part for a component (before = its bytes before the Set), without the class checks
bool AtmosphereCloudTestPost(const uint8_t* before, const uint8_t* component, int32_t size);
void AtmosphereCloudTestForget(const uint8_t* component, int32_t size);
bool AtmosphereSkyChoiceTest(const uint8_t* component, int32_t size);  // self-test: the sky light choice check
int32_t AtmosphereSunIndexOffset();
void AtmosphereCloudTestAge(uint64_t us);
void LogAtmosphereStats();      // atmosphere.cpp
// AtmosphereDirtyFilter's comparison with the last rebuild (S-118): self-test seams (fake objects).
struct AtmosphereSentInfoOut {
    uint64_t outside = 0, noCopy = 0, otherThread = 0;
    int classes = 0;
    bool reflected = false;  // the last class made: its property list was usable
    int properties = 0;
    uint64_t reused = 0, oldTest = 0, noClass = 0;  // class entries reused; Sets compared as in 2.0.0; Sets without a class entry
    uint64_t setChanged = 0;  // PostSets forwarded because their Set changed the object back to the copy's values
    bool layoutVerified = false;
    std::vector<uint32_t> tables[3];  // RelativeLocation / Rotation / Scale3D offsets from the property tables
};
bool AtmosphereSentTestSet(void* object, const uint8_t* pre);  // after a (fake) Set: true = PostSet skipped
void AtmosphereSentTestPostSet(void* object, void (*postSet)(void* object));  // a forwarded PostSet
void AtmosphereSentTestAge(uint64_t us);
void AtmosphereSentTestInfo(AtmosphereSentInfoOut* out);
void AtmosphereSentTestSetThread(DWORD tid);
void AtmosphereSentTestRelative(const uint64_t* names);  // the relative transform properties' FNames (fake)
void AtmosphereSentTestLayout(bool verified);           // the property layout verified (as by a light class)
void AtmosphereSentTestRelativeOffsets(const uint32_t* offs);  // the property tables' relative transform offsets (fake)
bool FindRdgParallelTranslateSite();               // parallel_translate.cpp
void SetRdgParallelTranslateEnabled(bool enabled); // parallel_translate.cpp, switchable live
uint8_t* RdgParallelTranslateSite();
bool RdgParallelTranslateActive();
void SetRdgParallelTranslateAllowed(bool allowed);  // false: the fix stays off whatever the ini says
// memory_monitor.cpp: the largest dedicated video memory of the PC's hardware GPUs in MB (0 = not known yet; asked once, from
// the monitor thread: loads dxgi.dll), and its name.
uint64_t LargestGpuMemoryMB(const char** name);
// translate_defrag_guard.cpp: D3D12 buffer-pool defragmentation paused while parallel translate is on
bool FindPoolDefragSwitch();
void SetPoolDefragPaused(bool paused);           // live; paused again if the engine's settings switch it back on
bool PoolDefragPausedFor(int ms);                // paused, and for at least ms milliseconds
bool PoolDefragSwitchFound();
void PoolDefragTestAddresses(uint8_t** defrag, uint8_t** maxCopy);
bool InstallDescriptorHeapGuard();               // parallel_translate.cpp; safe at any time (one vtable slot)
bool DescriptorHeapGuardInfo(void*** vtable, size_t* blockOffset, void** hook);
uint64_t DescriptorHeapGuardHits();

// submit_batch.cpp
struct RdgSubmitInfo {
    uint8_t* submitLists;
    uint8_t* submitCommands;
    uint8_t* submitPayloads;
    void** vtableSlot;
    void** rhiVtable;
    void** gDynamicRhi;
    uint32_t queueOffset;
    int numChecks;
    uint32_t checkOffset[16];
    uint8_t checkWidth[16];
    bool checkOnQueue[16];
};
// Must run before the game's renderer starts (it detours a function). rhiMayBeRunning: we were not
// loaded from DllMain, so only install if the exe shows that no RHI exists yet.
bool InstallRdgSubmitBatching(bool rhiMayBeRunning);
void SetRdgSubmitBatch(int maxLists, int maxAgeUs);  // switchable live; 0 = pass everything through
void CheckRdgSubmitBatching();                   // once a second
void LogRdgSubmitStats();
bool RdgSubmitBatchingInfo(RdgSubmitInfo* out);
void RdgSubmitBatchingTestHooks(void* fakeSubmitLists, void* fakeSubmitPayloads, void** hookLists, void** hookPayloads);

// cloth_config.cpp
struct ClothConfigInfo {
    uint8_t* callSite;    // the call in FClothSimulationProxy::InitializeConfigs' loop
    uint8_t* initialize;  // FClothingSimulationConfig::Initialize (the original target)
    uint8_t* stub;        // jmp to the hook, within rel32 reach of the call
    void* hook;
    uint32_t inputOffset, facadesOffset;           // UChaosClothComponent: PropertyCollections, CollectionPropertyFacades
    uint32_t configCollections, configProperties;  // FClothingSimulationConfig: PropertyCollections, Properties
};
struct ClothConfigStats {
    uint64_t calls, skipped, flags, values, shape, unverified, disabled, faults;
    uint64_t checked, checkFailed;  // copies re-compared afterwards: equal / not equal (the fix then switches off)
    uint64_t warmFaults;            // faults in the comparison's warm-up (ignored; the comparison then decides as before)
    uint64_t verified, verifyDiffs; // lab ClothConfigWarm=2: decisions compared without and with the warm-up, disagreements
};
// beforeGameCode: loaded from DllMain. Otherwise the call is only switched if that is one atomic write.
bool ApplyClothConfigFix(bool beforeGameCode);
void SetClothConfigCacheEnabled(bool enabled);  // switchable live; off = copy every frame as before
void LogClothConfigStats();
bool ClothConfigFixInfo(ClothConfigInfo* out);
ClothConfigStats GetClothConfigStats();
void ClothConfigTestOriginal(void* fakeInitialize);  // self-test only: replaces the original Initialize
// The comparison's warm-up (prefetch pass): 1 = on (shipped); lab ClothConfigWarm: 0 = off, 2 = verify. Live.
void SetClothConfigWarm(int mode);
int ClothConfigTestDecide(void* config, const void* propertyCollections, int warm);  // self-test only: 0 = would skip
// frozen_cloth_lod.cpp (FrozenClothStretchFix): a suspended cloth's zero-time LOD update uses the engine's per-cloth teleport
bool InstallFrozenClothStretchFix(bool beforeGameCode);  // one call redirected (only while the game starts)
void SetFrozenClothStretchFix(bool enabled);             // live, once installed
void LogFrozenClothStats();
void* FrozenClothTestCallSite();                         // self-test only
void FrozenClothTestOriginal(void* fn);                  // self-test only
void FrozenClothTestCall(uint8_t* solver, float dt, uint8_t* proxy);  // self-test only
// npc_fade_in.cpp (NpcFadeInNoRebuild): Altar's per-primitive dither value (characters fading in) updates the GPU scene
// instead of recreating the render state
struct NpcFadeInInfoOut {
    uint8_t *setter, *markDirty, *getWorld;
    uint32_t floatOff, boolOff, sceneOff, updateSlot, proxyBoolOff, proxyFloatOff;
};
bool InstallNpcFadeInNoRebuild(bool beforeGameCode);  // the float setter's entry redirected (only while the game starts)
void SetNpcFadeInNoRebuild(bool enabled);             // live, once installed
void LogNpcFadeInStats();
bool NpcFadeInInfo(NpcFadeInInfoOut* out);
void NpcFadeInTestSetup(void* fakeMarkDirty, void* fakeGetWorld, int32_t proxyOff);  // self-test only
void NpcFadeInTestCall(uint8_t* comp, float value);                                   // self-test only

// fade_hook.cpp (the end of a transition's loading screen; PrepareCollisionBehindLoadingScreen runs from it)
struct FadeHookSites {
    uint8_t* fadeToGame;     // VLevelChangeData fade-to-game (lambda body)
    uint8_t* unfreeze;       // the game's unfreeze timer body (read for offsets, never called)
    uint8_t* exec;           // fade-to-game delegate Execute / ExecuteIfSafe (original slot values)
    uint8_t* execIfSafe;
    void** execSlot;         // their vtable slots
    void** execIfSafeSlot;
    uint32_t flagOffset, flag2Offset, timerOffset, captureOffset, modeOffset, stackNumOffset;
    uint32_t getWorldSlot;   // UObject::GetWorld vtable offset used on the VLevelChangeData
    void* execHook;
    void* execIfSafeHook;
};
bool InstallFadeHook();                       // safe at any time (two vtable slots)
bool FadeHookInfo(FadeHookSites* out);
void FadeHookTestFunctions(void* fakeExec, void* fakeExecIfSafe, void* fakeGetFreeze);  // self-test only
bool FindFreezeSubsystem();                   // locates the freeze subsystem's getter and layout (start-up, no hook)
bool ReadMenuFreeze(int32_t* namedFreezes, int32_t* mode);  // game thread; false if not available
int GcPassAfterBusyNextUnits(uint64_t elapsedUs);  // gc_pass_after_busy.cpp: units the coming frame carries (1 GC pass, 2 removal)
bool GcPassAfterBusyAddRecent();                    // gc_pass_after_busy.cpp: an AddToWorld with work in the frame that just ended
double* GcPassAfterBusyDeltaTime();                // gc_pass_after_busy.cpp: FApp::DeltaTime (null when not installed)
bool InstallCapSleepSkip(bool beforeGameCode, int key);  // npc_pacing.cpp (CapSleepSkip): start-up, after InstallNpcPacing
void SetCapSleepSkip(int bits, int maxMs, int addBack);  // monitor thread, each second (live once installed; addBack: lab only)
void LogCapSleepSkipStats();                             // stats interval (no line when nothing ran)
bool CapSleepSkipTestSite(const GameModule& game);                             // self-test: the engine's GetMaxTickRate call it patches
int CapSleepSkipTest(int which);                         // self-test: rate hook and decision on fakes (1 = as expected)
bool InstallMenuCloseCapSkip(bool beforeGameCode);       // npc_pacing.cpp (MenuCloseCapSkip): start-up, after NpcPacing
void SetMenuCloseCapSkip(bool on);                       // monitor thread, each second (live once installed)
void LogMenuCloseCapSkipStats();                         // stats interval (no line without a new close message)
int MenuCloseCapSkipTest(int which);                     // self-test: the rules and the engine's clock on fakes (1 = as expected)
bool InstallMenuCloseMessages(bool beforeGameCode);      // menu_gpu_warm.cpp: the old engine's four close handlers counted (once, start-up)
uint64_t MenuCloseMessages();                            // the counters' sum: a change is a new close message (any thread)
int MenuCloseMessageSites();                             // 1 player menu, 2 pause, 4 container / barter, 8 book

// collision_prepare.cpp (PrepareCollisionBehindLoadingScreen; called from the fade-to-game hook in fade_hook.cpp)
struct CollisionPrepareFixInfo {
    uint8_t *dispatch, *copy, *recycle, *startFrame, *endFrame, *doWork, *cisa, *setupPhysics, *freezeApply;
    void* simEnable;
    const int32_t* forceDisableAsync;
    uint32_t sceneSolver, asyncDt, rewindCallback, rewindData, shuttingDown, evolution;
    uint32_t worldPhysicsByte, worldScene, refCount;
    uint8_t worldPhysicsBit, completeShift;
};
bool FindCollisionPrepare();                  // locate everything (no patching); false = fix unavailable
void SetCollisionPrepareEnabled(bool enabled);  // switchable live (needs the fade-to-game hook installed)
bool CollisionPrepareEnabled();
bool PrepareCollisionBegin(void* world);      // game thread, before the game's fade-to-game; true = physics work dispatched
void PrepareCollisionEnd();                   // game thread, after the game's fade-to-game
void LogCollisionPrepareStats();
bool CollisionPrepareInfo(CollisionPrepareFixInfo* out);
void CollisionPrepareTestFunctions(void* fakeDispatch, void* fakeCopy, void* fakeRecycle, const int32_t* fakeSimEnable,
                                   const int32_t* fakeForceDisableAsync);  // self-test only
uint32_t FadeToGameCalls(bool* hooked);       // fade_hook.cpp: fade-to-game calls seen so far (CmdMemPregrow, DrawBehindLoadingScreen)

// name_lookup_guard.cpp (NameLookupCrashGuard: crash guard for the old engine's name table)
struct EditorIdGuardInfo {
    uint8_t* map;                 // the NiTStringMap (name -> form)
    void** vtableSlot;            // its key-compare slot (now the guard)
    uint8_t* original;            // the game's compare: return _stricmp(a, b) == 0
    void* const* stricmpImport;   // the game's _stricmp import slot, called by the guard
    void* hook;
    uint64_t faults;              // compares that faulted on a freed key and were treated as "no match"
};
bool ApplyEditorIdLookupGuard();             // safe at any time (one vtable slot)
void SetEditorIdLookupGuardEnabled(bool enabled);  // switchable live; off = the game's compare unguarded
void LogEditorIdLookupGuardStats();
bool EditorIdLookupGuardInfo(EditorIdGuardInfo* out);
int EditorIdGuardFilter(const EXCEPTION_RECORD* rec, const char* key);  // the guard's exception filter
void EditorIdLookupGuardTestImport(void* const* fakeImport);  // self-test only: the import slot to call

// object_replace_guard.cpp (ObjectReplaceCrashGuard: StaticAllocateObject's replace-in-place destroy that keeps the slot)
struct ObjectReplaceGuardInfoOut {
    uint8_t* site;                  // the matched destroy sequence (lea rcx,[cs]; EnterCriticalSection; ...)
    uint8_t* call;                  // the patched 8 bytes (call stub; nop dword)
    uint8_t* stub;
    uint8_t* objectArray;           // GUObjectArray
    int32_t oldIndexOffset;         // OldIndex's place in StaticAllocateObject's frame ([rsp+off])
    const uint8_t* baseVtable;      // UObjectBase's vtable (written by ~UObjectBase)
    const uint8_t* objInitialized;  // GObjInitialized
    const uint8_t* criticalError;   // GIsCriticalError
    uint64_t replaced, kept, released;
};
bool ApplyObjectReplaceGuard();            // start-up (one call site in StaticAllocateObject)
void SetObjectReplaceGuardMode(int mode);  // live: 1 on; lab 2 = log only
void LogObjectReplaceGuardStats();
bool ObjectReplaceGuardInfo(ObjectReplaceGuardInfoOut* out);
uint8_t* FindObjectArrayFromDtor();                    // GUObjectArray from ~UObjectBase (no patching; nullptr if not exactly one match)
bool ObjectReplaceGuardTestPatched();                  // self-test only
void ObjectReplaceGuardTestArray(uint8_t* fakeArray);  // self-test only: a fake GUObjectArray

// pso_pool.cpp (PsoCompileThreadPool: r.pso.PrecompileThreadPoolSize set while the game starts)
bool FindPsoCompileThreadPool();           // no patching; false = unavailable (logged)
void SetPsoCompileThreadPool(int threads, int priority); // start-up, once, after InstallTaskWaitGuard: 0 = the game's, N, -1 = logical - 2;
                                                          // applied only with the guard installed in mode 1 (else logged);
                                                          // priority: the pool threads' EThreadPriority (-1 = UE's below normal)
void PsoCompileThreadPoolTick(int threads, int priority); // once a second: later ini changes are ignored (logged once), Engine.ini check
bool PsoCompileThreadPoolApplied();        // the pool size we wrote is in force (the guard must then stay in mode 1)
void PsoCompileThreadPoolTestReset();      // self-test only
bool PsoCompileThreadPoolInfo(int32_t** size, int32_t** percent, int32_t** priority = nullptr);

// indirect_args_pool.cpp (IndirectArgBufferPool: d3d12.AllowPoolAllocateIndirectArgBuffers 1 before the engine registers it)
bool FindIndirectArgBufferPool();          // no patching; false = unavailable (logged once)
void SetIndirectArgBufferPool(int key, bool beforeGameCode);  // start-up, once (Init): 1 written while the int holds the stock 0
void IndirectArgBufferPoolTick(int key);   // once a second: later ini changes only logged; a player's Engine.ini value reported
bool IndirectArgBufferPoolApplied();
int32_t* IndirectArgBufferPoolVar();       // the variable's int (nullptr if not found)
uint64_t* IndirectArgBufferPoolVtableSlot();  // its auto-object's vtable pointer (0 until registered; nullptr if not found)
void IndirectArgBufferPoolTestReset();     // self-test only

// parallel_file_reads.cpp (ParallelFileReads: several reads of a game container file in flight; the engine's reader's vtable slot)
struct ParallelFileReadsInfo {
    uint8_t* startRequests = nullptr;  // FGenericFileIoStoreImpl::StartRequests
    void** slot = nullptr;             // its vtable slot
    uint8_t* pop = nullptr;            // FFileIoStoreRequestQueue::Pop (the call the original makes)
    uint8_t* serviceNotify = nullptr;  // the generic backend's ServiceNotify (two slots after StartRequests)
};
bool FindParallelFileReads(const GameModule& game, ParallelFileReadsInfo* info);  // no patching
bool InstallParallelFileReads(int reads);  // start-up, either route: both slots replaced when reads >= 2
void SetParallelFileReads(int reads);      // live, once a second (no-op unless installed)
void LogParallelFileReadsStats();          // one line when blocks were read since the last
bool ParallelFileReadsTestStart(void* impl, void* queue, int reads, void* pop, void* original);  // self-test only
void ParallelFileReadsTestNotify();        // self-test only: our wake event set (what a ServiceNotify does)
bool ParallelFileReadsTestNotifyHook(void* impl, void* original);  // self-test only: the wrapped ServiceNotify itself
void ParallelFileReadsTestHooks(int failCompletions, int seekPenalty, bool anyFile);  // self-test only (-2 = ask Windows)
int ParallelFileReadsTestBusy();           // self-test only: reads in flight
int ParallelFileReadsTestSeekPenalty(void* file);  // self-test only: the real question to Windows (1 hard disk, 0 not, -1 unknown)
void ParallelFileReadsTestReset();         // self-test only
void ParallelFileReadsTestCounts(uint64_t* reads, uint64_t* inFlightMost, uint64_t* retried, uint64_t* failed, uint64_t* engineReads, int* state,
                                 uint64_t* seekQueries = nullptr);

// task_wait_guard.cpp (TaskWaitDeadlockGuard: the task graph's worker wait, woken by its reserve worker too)
struct TaskWaitGuardInfoOut {
    uint8_t* wait;                  // FTaskGraphCompatibilityImplementation::WaitUntilTasksComplete
    void** slot;                    // its vtable slot
    uint8_t* doReserve;             // FReserveScheduler::DoReserveWorkUntil
    uint8_t* trigger;               // TriggerEventWhenTasksComplete
    uint8_t* reserveScheduler;      // FReserveScheduler singleton
    uint8_t* scheduler;             // LowLevelTasks::FScheduler singleton
    const uint32_t* tlsIndex;       // the exe's TLS index (FSchedulerTls)
    uint32_t flagOffset;            // bReserveWorkersEnabled in the task graph object
    uint32_t triggerThread;         // the trigger task's thread (ENamedThreads value the game passes)
};
struct TaskWaitGuardCounters {
    uint64_t rescues = 0, lateTriggers = 0;
    int64_t orphans = 0;
};
bool FindTaskWaitGuard();                  // no patching; false = unavailable (logged)
bool InstallTaskWaitGuard(int mode);       // one vtable slot (start-up; afterwards the mode is live)
void SetTaskWaitGuardMode(int mode);       // 0 the game's wait, 1 on, 2 measure only (ignored while PsoCompileThreadPool runs: it needs 1)
int TaskWaitGuardMode();                   // the mode now; -1 = not installed
void TaskWaitGuardTick();                  // once a second: logs waiters left without a trigger task for 1 s or more
void LogTaskWaitGuardStats();
bool TaskWaitGuardInfo(TaskWaitGuardInfoOut* out);
void TaskWaitGuardTestSet(void* doReserve, void* trigger, uint8_t* reserveScheduler, uint32_t triggerThread);  // self-test only
bool TaskWaitGuardTestWait(void* self, const void* tasks, int mode);  // self-test only: the worker branch with the fakes
TaskWaitGuardCounters TaskWaitGuardTestCounters();                    // self-test only (resets the counters it returns)
bool TaskWaitGuardTestConditionCheck(uint8_t** call);                  // self-test only: the stock-condition layout check again (call: the stock Call)
int64_t TaskWaitGuardTestLiveWaits();                                 // self-test only: wait objects alive (0 when every wait is over)


// trap_guard.cpp (TrapCrashGuard: crash guard for the old engine's trap listener, a destroyed actor still in a trap's list)
struct TrapGuardInfo {
    uint8_t* update;            // TESTrapListener's update (the original)
    uint8_t* remove;            // the game's removal of one actor from a trap node
    void** slot;                // the listener vtable's update slot (now the guard)
    void* hook;
    const uint8_t* actorType;   // RTTI type descriptor of Actor
    uint32_t nodes, actors, target, next, nodeNext, hitSlot;
    uint64_t checked, removed;
};
bool ApplyTrapTargetGuard();                       // safe at any time (one vtable slot)
void SetTrapTargetGuardEnabled(bool enabled);      // switchable live; off = the game's update unguarded
void LogTrapTargetGuardStats();
// havok_pick_warning.cpp (HavokPickWarningGuard: the old engine's "Havok picks" warning box, a modal MessageBoxA on the OblivionThread
// that stops the game, is held back; the pick cap iMaxPicks stays)
struct HavokPickGuardInfo {
    void** slot;                // the warning handler pointer in .data (now the guard)
    void* original;             // the game's handler (MessageBoxA)
    void* hook;
    const uint8_t* callReturn;  // the pick warning's return address: the one caller held back
    const uint32_t* picks;      // the per-frame pick counter
    const uint32_t* max;        // iMaxPicks
    uint64_t heldBack, forwarded;
};
bool ApplyHavokPickWarningGuard();                    // safe at any time (one pointer)
void SetHavokPickWarningGuardEnabled(bool enabled);   // switchable live; off = the box as in the stock game
void LogHavokPickWarningGuardStats();
bool HavokPickWarningGuardInfo(HavokPickGuardInfo* out);
void HavokPickWarningGuardTestFunctions(void* fakeHandler, const void* returnAddress);  // self-test only
bool TrapTargetGuardInfo(TrapGuardInfo* out);
void TrapTargetGuardTestFunctions(void* fakeUpdate, void* fakeRemove);  // self-test only
bool TrapTargetGuardTestIsActor(const void* object);                   // self-test only: the guard's liveness check
// horse_fade_guard.cpp (HorseFadeCrashGuard: the third-person camera's faded-horse pointer is cleared when that horse is
// destroyed, so the camera no longer fades back a freed horse after a ride; game bug, issue #38)
struct GameModule;
struct HorseFadeGuardInfo {
    uint8_t* fade;              // the camera fade's horse branch (pattern start)
    void** faded;               // the camera's faded-horse pointer (a global in .data)
    uint8_t* alphaUpdate;       // the alpha update both camera calls go to
    uint8_t* dtor;              // TESObjectREFR's destructor (its entry jumps to the guard once installed)
    const void* const* vtable;  // TESObjectREFR's vtable (stored by the destructor, checked through RTTI)
    void* hook;                 // the guard (installed state only)
    uint8_t* trampoline;        // the destructor's first bytes and a jump back (installed state only)
};
bool HorseFadeGuardDiscover(const GameModule& game, HorseFadeGuardInfo* out);  // patterns and checks only, nothing written
bool ApplyHorseFadeGuard();                        // start-up only (an entry jump in a destructor every reference runs)
void SetHorseFadeGuardEnabled(bool enabled);       // switchable live; off = the game's pointer is left as it is
void LogHorseFadeGuardStats();
bool HorseFadeGuardState(HorseFadeGuardInfo* out, uint64_t* cleared, uint64_t* offOt = nullptr);  // offOt: clears off the OblivionThread
void HorseFadeGuardTestRedirect(void** faded, void* fakeDtor);  // self-test only: a test pointer and a fake destructor
void HorseFadeGuardTestOnOt(int onOt);  // self-test only: the calling thread counts as the OblivionThread (1), not (0), as is (-1)
// starlight_world_change.cpp (StarlightWorldChangeFix: the player's Light effect is sent to the Unreal side again when the
// player's pawn arrives in a new world after a door, gate or fast travel; game bug, issue #58)
struct StarlightFixInfo {
    uint8_t* handler;           // the old engine's Reverse_Post_Seamless_Pawn handler (its entry jumps to the hook once installed)
    uint8_t* remove;            // LightEffect vtable slot 15
    uint8_t* refresh;           // the actor's Light refresh
    uint8_t* destroy;           // LightEffect's light destroy (sends the stop)
    uint8_t* create;            // LightEffect's light creator (sends the start)
    uint8_t* startSite;         // the creator's Start_Light_Effect send (pattern start)
    uint8_t* stopSite;          // the destroy's stop send (pattern start)
    uint8_t* sendStart;         // the sender with type and value
    uint8_t* sendStop;          // the sender with the type only
    void* startHandler;         // the Unreal side's start handler
    void* stopHandler;          // ... and stop handler
    const char* name;           // "Start_Light_Effect"
    const void* const* vtable;  // LightEffect's vtable (RTTI-checked)
    void* const* player;        // the old engine's player pointer (.data)
    void* hook;                 // installed state only
    uint8_t* trampoline;        // installed state only
    // other characters (fix58npc): pair null = that part not found / not installed (the player's part still is)
    uint8_t* pair;              // the pawn creation, IVPairableItem slot 1 (Spawn_Paired_Actor; entry jumps to the hook once installed)
    uint8_t* pawnClass;         // the start handler's StaticClass (its pawn test)
    const void* const* actorVt;      // Actor's own table
    const void* const* characterVt;  // Character's
    const void* const* creatureVt;   // Creature's
    void* pairHook;             // installed state only
    uint8_t* pairTrampoline;    // installed state only
    void* startGuard;           // installed state only: the handler the other characters' starts are sent with
    void* creatorHook;          // installed state only: the creator's entry jump target (null: that part not patched)
    uint8_t* creatorTrampoline; // installed state only
    uint8_t* update;            // LightEffect slot 2 (the per-frame update), as the table holds it
    void* updateHook;           // installed state only: what the table's slot 2 now holds
    void** updateSlot;          // installed state only: LightEffect's table slot 2
};
struct StarlightFixCounters {
    uint64_t arrivals, withLight, resent, unpaired, offOt, repeats;  // repeats: player arrivals within 2 s of a send (not sent)
    uint64_t pairs, pairsLit, pairOffOt;              // other characters' new pawns (with a lit Light effect; off the OT)
    uint64_t handedNow, held, createHeld, createPaired;  // starts handed over at once / held (of them from the creator) / creator sent itself
    uint64_t heldHanded, heldStale, heldExpired, heldDropped;  // held starts: handed over when loaded / light made again / 60 s / other
    uint64_t guardRan, guardSkipped;                  // game thread: starts handed to the game's handler / dropped (no pawn it accepts)
    uint64_t npcArrivals;                             // carried non-player pawns with a Light effect (logged only)
};
// patterns and checks only, nothing written; the other characters' part is optional (out->pair null, *othersWhy says why)
bool StarlightFixDiscover(const GameModule& game, StarlightFixInfo* out, const char** othersWhy = nullptr);
bool ApplyStarlightWorldChangeFix();                   // start-up only (an entry jump in the old engine's pawn-arrival handler)
void SetStarlightWorldChangeFixEnabled(bool enabled);  // switchable live; off = the game's behaviour (nothing sent again)
void LogStarlightWorldChangeFixStats();
bool StarlightWorldChangeFixState(StarlightFixInfo* out, StarlightFixCounters* counters);
// self-test only: a fake game handler, fake senders and a test player pointer (null = keep)
void StarlightFixTestRedirect(void* fakeTramp, void* fakeStart, void* fakeStop, void* const* fakePlayer);
void StarlightFixTestOnOt(int onOt);  // self-test only: the calling thread counts as the OblivionThread (1), not (0), as is (-1)
void StarlightFixTestForgetLastSend();  // self-test only: as if the last send was long ago
void LogStarlightOthersStats();         // StarlightWorldChangeFix's other-characters part (pawns made again, carried pawns, guard)
// self-test only: a fake pawn-creation trampoline, a fake start handler behind the guard and a fake pawn class (null = keep)
void StarlightFixTestRedirectOthers(void* fakePairTramp, void* fakeStartHandler, void* fakePawnClass, void* fakeCreatorTramp = nullptr,
                                    void* fakeUpdateOrig = nullptr);
void StarlightFixTestOthersClock(uint64_t addMs);  // self-test only: added to the other-characters part's clock
void StarlightFixTestClearHeld();                  // self-test only: forget every held start
// starlight_load.cpp (StarlightLoadFix: a status-effect stop that finds nothing to stop and has no start on its way is not
// kept to switch off the next visual of that kind; game bug, issue #58: the Light spell dark after a save load)
struct StarlightLoadFixInfo {
    uint8_t* startHandler;  // the Unreal side's status-effect start handler (its entry jumps to the hook once installed)
    uint8_t* stopHandler;   // ... and stop handler
    uint8_t* stopTail;      // the stop handler's tail jump to the stop (redirected once installed)
    uint8_t* stop;          // the stop
    uint8_t* queue;         // the remove's queue of a stop for a later add (inside the remove the stop calls)
    uint8_t* addSite;       // the load callback's call of the add (redirected once installed)
    uint8_t* add;           // the add
    uint8_t* addEnd;        // the add's end check for queued stops
    uint8_t* trampoline;    // installed state only: the start handler's first 8 bytes, then a jump back
    void* startHook;        // installed state only
    void* addHook;
    void* stopHook;
    uint8_t* shaderTrigger;     // Trigger_Magic_Shader_Hit_Effect's handler (its entry jumps to the hook once installed)
    uint8_t* shaderRemove;      // Remove_Magic_Shader_Hit_Effect's handler
    uint8_t* shaderStopCall;    // ... its call of the stop (redirected once installed)
    uint8_t* shaderTrampoline;  // installed state only: the trigger handler's first 5 bytes, then a jump back
    void* shaderTriggerHook;    // installed state only
    void* shaderStopHook;
};
struct StarlightLoadFixCounters {
    uint64_t starts, adds, shaderAdds, queued, dropped, kept;  // adds: after counted starts; shaderAdds: hit-shader visuals (type -1,
                                                                // they release a trigger of their form); queued: stops that queued a
                                                                // record; dropped: taken off again; kept: a start was on its way
    uint64_t shaderTriggers, shaderQueued, shaderDropped, shaderKept;  // the same for magic hit shaders (by form id)
};
bool StarlightLoadFixDiscover(const GameModule& game, StarlightLoadFixInfo* out, const char** why = nullptr);  // patterns and checks only
bool ApplyStarlightLoadFix();                   // start-up only (two entry jumps, two calls and a jump redirected)
void SetStarlightLoadFixEnabled(bool enabled);  // switchable live; off = the game's behaviour (every such stop kept)
void LogStarlightLoadFixStats();
bool StarlightLoadFixState(StarlightLoadFixInfo* out, StarlightLoadFixCounters* counters);
void StarlightLoadFixTestRedirect(void* fakeStart, void* fakeAdd, void* fakeStop, void* fakeShaderTrigger = nullptr);  // self-test only: fake game functions (null = keep)
void StarlightLoadFixTestNow(uint64_t ms);  // self-test only: the clock (0 = GetTickCount64)
void StarlightLoadFixTestResetKinds();      // self-test only: forget the visual kinds seen per old-engine type
// ghost_remains.cpp (GhostRemainsFix: a dead ghost's remains effect started again where the body comes to rest; game
// bug). The engine's SpawnSystemAttached runs through the fix (its UFunction's Func, found by name); no game code patched.
struct GhostRemainsInfo {
    void* hook;             // the function set as SpawnSystemAttached's Func
    uint8_t* func;          // NiagaraFunctionLibrary.SpawnSystemAttached once found, else null
    uint8_t* processEvent;  // UObject::ProcessEvent
    int32_t assetOffset;    // UNiagaraComponent::Asset, -1 until the first attached effect was looked at
    bool namesReady;        // the names of the ghost's effect and of what is called on it
    uint64_t deaths, redrawn, unmoved, gaveUp;  // redrawn: restarts at rest; unmoved: effects that needed none there
    uint64_t evicted;                           // notes given up for a newer one
    uint64_t worldMs;                           // the fix's clock (stands still in menus and behind loading screens)
    uint32_t walks;
    bool broken;
};
bool ApplyGhostRemainsFix(bool frameHook);     // start-up only; frameHook: NpcCreationPacing's frame hook is installed
void GhostRemainsFrameEnd();                   // game thread, once per frame (NpcCreationPacing's frame hook)
void SetGhostRemainsFixEnabled(bool enabled);  // switchable live; off = the game's behaviour
void LogGhostRemainsFixStats();
bool GhostRemainsFixState(GhostRemainsInfo* out);
// self-test only: fake FName constructor, GUObjectArray, ProcessEvent, the range the exec thunk must be in, a clock and the
// freeze state's reader; all null = the real ones again. Resets the fix's state either way.
void GhostRemainsTestSetup(void* fakeFName, uint8_t* fakeArray, void* fakeProcessEvent, const void* textBegin,
                           const void* textEnd, uint64_t* clockMs, bool (*freeze)(int32_t*, int32_t*));
void GhostRemainsTestMode(int mode);  // self-test only: 2 = watch only, nothing restarted; anything else = as shipped

// subtitle_setting.cpp (the in-game Subtitle Visibility option: the cvar Altar.Subtitle.Visibility; PersuasionSubtitleFix)
bool DiscoverSubtitleOption(const GameModule& game, const uint8_t** slot, const uint8_t** read);  // patterns only (read may be null)
bool FindSubtitleOption();   // start-up, once (later calls return the first result)
int SubtitleOptionOn();      // 1 on, 0 off, -1 not found / not registered yet (the key stays the game's behaviour)
void SubtitleOptionTestSetup(const uint8_t* fakeSlot);  // self-test only: a fake value slot; null = the real one back
// persuasion_subtitle.cpp (PersuasionSubtitleFix: one copy of the NPC's reaction line while the persuasion wheel is open,
// the persuasion screen's, with the subtitle option on; game bug, issue #57)
struct PersuasionSubtitleInfo {
    uint8_t* gate;                 // HUDSubtitleMenu::Update's gate (pattern start; located and checked, not changed)
    uint8_t* menuTile;             // the old engine's menu look-up by type
    uint8_t* hide;                 // the gate's hide branch
    const uint8_t* optionSlot;     // Altar.Subtitle.Visibility's value slot
    void* widgetHook;              // the Func set on WBP_ModernHud_Subtitle_C "Update Subtitle Visibility"
    uint8_t* widgetFunc;           // that UFunction once set (installed state)
};
bool PersuasionSubtitleDiscover(const GameModule& game, PersuasionSubtitleInfo* out);  // patterns and checks only
bool ApplyPersuasionSubtitleFix(bool widgetPart);    // start-up only; widgetPart: NpcCreationPacing's frame hook is installed
                                                     // (without it the key is not installed)
void PersuasionSubtitleFrameEnd();                    // game thread, once per frame (NpcCreationPacing's frame hook)
void SetPersuasionSubtitleFixEnabled(bool enabled);   // switchable live; off = the game's two copies
void LogPersuasionSubtitleFixStats();
bool PersuasionSubtitleFixState(PersuasionSubtitleInfo* out, uint64_t* hudHidden);
// self-test only: fake menu look-up, FName constructor, GUObjectArray and the range ProcessInternal must be in;
// all null = the real ones back (both reset the widget state)
void PersuasionSubtitleTestSetup(void* fakeMenuTile, void* fakeFName, uint8_t* fakeArray, const void* textBegin,
                                 const void* textEnd);
void PersuasionSubtitleTestSlice(int32_t items, bool widgetPart);  // self-test only: items per walk slice (0 = default)
bool PersuasionSubtitleWalkState(uint32_t* walks, uint32_t* frames, bool* walking);  // self-test: walks so far; true = set
// guards/paired_ref.cpp (issue #65, S-096): PairedRefLoadedGuard (ten getter calls in the old engine's replies and pairing
// actions skip what needs a reference the old engine has already released, instead of crashing)
enum PairedRefSite : int {
    kPairedRefLoaded = 0,  // ReverseAltarRefLoadedState (exe+0x6554000): the "actor loaded" write
    kPairedRefPlaced = 1,  // NotifyPrePlacedActorLoadedOnAltar (exe+0x6553E40): the "placed actor loaded" note
    kPairedRefDoor = 2,    // ReverseDoorTeleportation (exe+0x6554080): a door teleport
    kPairedRefIdle = 3,    // PlaySpecialIdle (exe+0x6556490)
    kPairedRefDock = 4,    // RequestDockingToDockActor (exe+0x65567C0): the docking actor
    kPairedRefDock2 = 5,   // RequestDockingToDockActor: the dock actor (second entry; detour)
    kPairedRefUndock = 6,  // RequestUndockingFromDockActor (exe+0x6556CB0)
    kPairedRefGetUp = 7,   // SetKnockState_GetUp (exe+0x6558420)
    kPairedRefKnockedOut = 8,  // SetKnockState_KnockedOut (exe+0x65584C0)
    kPairedRefNormal = 9,  // SetKnockState_Normal (exe+0x65585C0)
    kPairedRefSites = 10,
};
struct PairedRefInfo {
    uint8_t* handler = nullptr;  // the handler function
    uint8_t* site = nullptr;     // the bytes we write (the getter call; detours: `mov rcx,rdi; call getter`)
    uint8_t* getter = nullptr;   // exe+0xEA20E0: mov rax,[rcx]; ret
    uint8_t* exit = nullptr;     // the handler's own exit (placed, door) / cast-failed branch (dock actor)
    uint8_t* stub = nullptr;     // installed only
    bool unwind = false;         // installed detours: the stub's unwind info registered
};
bool PairedRefDiscover(const GameModule& game, int which, PairedRefInfo* out);  // self-test (no writes)
// start-up only; sites = bit mask of PairedRefSite (the self-test installs one at a time); true = at least one of them guarded
bool InstallPairedRefLoadedGuard(bool beforeGameCode, unsigned sites = ~0u);
bool PairedRefState(int which, PairedRefInfo* out, uint64_t* skips);  // installed state, skipped replies
size_t PairedRefTestBuildStub(uint8_t* out, volatile uint64_t* counter, uint8_t* scratch);  // self-test: the getter stub's bytes
size_t PairedRefTestBuildDoorStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* back, const uint8_t* exit);  // self-test
uint8_t* PairedRefScratch();  // self-test: the scratch block the loaded site's stub returns
uint8_t* PairedRefStandIn();  // self-test: the zeroed block the other getter stubs return
size_t PairedRefStandInSize();
const char* PairedRefSiteName(int which);
bool PairedRefSiteIsDetour(int which);
size_t PairedRefTestUnwind(const uint8_t* base, const uint8_t* fnAt, uint8_t* out, size_t cap);  // self-test: a detour's unwind info
void LogPairedRefStats();  // a [pairedref] line when a skip count changed
// guards/gone_object_command.cpp (GitHub #67, S-125): GoneObjectCommandGuard (old-engine commands to the Unreal side that
// cast their object and use a failed cast unchecked; with the object gone the handler returns instead of crashing).
// Sites 0-3: the failed cast goes into a call (that call is skipped and the handler takes its own exit); sites 4+: it is
// dereferenced at once (a detour at the merge after the cast returns through the handler's own frame).
enum GoneCmdSite : int {
    kGoneCmdPreload = 0,       // Creature_/Character_RequestPreloadCreatureOrNPCActor (exe+0x476A890): the #67 crash
    kGoneCmdReleaseItems = 1,  // Character_ReleaseCachedCreatureOrNPCInventoryItems (exe+0x4769F20)
    kGoneCmdRemoveShader = 2,  // Remove_Magic_Shader_Hit_Effect (exe+0x476A410)
    kGoneCmdHideSubtitle = 3,  // Hide_Subtitle_Handler (exe+0x4766660)
    kGoneCmdCallSites = 4,     // the sites above: a call retargeted to a return-0 stub; below: a detour at the cast's merge
    kGoneCmdMovementMetrics = 4,  // Update_Character_Movement_Metrics (exe+0x473DA40)
    kGoneCmdWeaponDrawn = 5,      // Weapon_Drawn_Sync (exe+0x4730990)
    kGoneCmdActorValues = 6,      // Update_AllActorValues / Update_EquippedEncumbrance (exe+0x4731F70)
    kGoneCmdQuiver = 7,           // Character_WeaponsUpdate_Quiver / WeaponsPairing_MainWeaponUpdate_Unequip (exe+0x4742CC0)
    kGoneCmdAmmoCount = 8,        // Ammo_Count_Update_Removed (exe+0x4739B20)
    kGoneCmdCurrentSpell = 9,     // Update_Current_Spell / Pair_Selected_Spell_Update (exe+0x472D820)
    kGoneCmdKnockExplosion = 10,  // PairKnockExplosion (exe+0x47316D0; two casts)
    kGoneCmdStopTexture = 11,     // Force_Stop_Texture_Effect (exe+0x4763EB0)
    kGoneCmdFallTimer = 12,       // ResetFallTimer (exe+0x4731B20)
    kGoneCmdCureDisease = 13,     // Cure_All_Disease_Upon_Loading (exe+0x4727840)
    kGoneCmdResetSignal = 14,     // InitLoadGame_ResetActorSignal (exe+0x4732830)
    kGoneCmdBodyUpdate = 15,      // Character_Body_Update_* (their shared body exe+0x47386E0)
    kGoneCmdCombatSet = 16,       // Signal_Player_TargetedInCombat_* (exe+0x470BEB0; RiddenHorseRemovalFix's handler)
    // gh67sites (2026-12-08): the remaining pawn / character / actor commands of S-125 that use a failed cast on every path
    kGoneCmdShieldBashCancel = 17,  // Pair_ShieldBashAnimCancel (exe+0x472D740)
    kGoneCmdReceiveTrap = 18,  // PairReceiveTrap (exe+0x472F540)
    kGoneCmdAttackReach = 19,  // Send_Attack_Reach (exe+0x4730470)
    kGoneCmdKnockSourcePos = 20,  // PairKnockExplosion_SourcePos (exe+0x4731890)
    kGoneCmdActorValues2 = 21,  // Update_AllActorValues (second handler) (exe+0x4731D00)
    kGoneCmdGroundMaterial = 22,  // SendGroundMaterialType (exe+0x4732140)
    kGoneCmdOneActorValue = 23,  // Update_OneActorValue (exe+0x4732700)
    kGoneCmdVampirism = 24,  // Vampirism_level (exe+0x4742DF0)
    kGoneCmdEffectSettingMenu = 25,  // Destroy_EffectSetting_Menu_Handler (exe+0x4761000; a VEffectSettingsMenuViewModel)
    kGoneCmdComponentCmd = 26,  // a pawn component command (exe+0x47355B0; no registered name found)
    kGoneCmdAnimTransition = 27,  // Animation_Transition_Sync (exe+0x4735650)
    kGoneCmdGhost = 28,  // Update_Ghost (exe+0x4738610)
    kGoneCmdEmotion = 29,  // Emotion_Pairing (exe+0x4735A50)
    kGoneCmdEyeHeading = 30,  // Update_EyeHeadingAndPitch (exe+0x4739E20)
    kGoneCmdDespawnArrow = 31,  // Despawn_Arrow_Projectile (exe+0x4705850)
    kGoneCmdDoorCallback = 32,  // the door teleport callback (exe+0x4708700; the null path skips only its two teleport calls)
    kGoneCmdDisableControls = 33,  // Disable_Controls (exe+0x470A470)
    kGoneCmdDoorTeleportDoor = 34,  // Send_Door_Teleportation_Request (door) (exe+0x470AFE0)
    kGoneCmdDoorTeleportA = 35,  // Send_Door_Teleportation_Request (pawn, 1) (exe+0x470AFE0)
    kGoneCmdDoorTeleportB = 36,  // Send_Door_Teleportation_Request (pawn, 2) (exe+0x470AFE0)
    kGoneCmdContinuousTrap = 37,  // Notify_Continuous_Trap (exe+0x472D190)
    kGoneCmdForceStopCast = 38,  // Send_Force_Stop_Cast (exe+0x472D930)
    kGoneCmdShieldBashResponse = 39,  // Response_Shield_Bash_Request (exe+0x472F760)
    kGoneCmdSpellCastResponse = 40,  // Response_Spell_Cast_Request (exe+0x472F820)
    kGoneCmdIdleReverse = 41,  // Signal_Dynamic_Idle_Start_For_Reverse (exe+0x4731ED0)
    kGoneCmdLifeState = 42,  // Actor_Lifestate_Pairing (exe+0x473C7F0)
    kGoneCmdStopClairvoyance = 43,  // Stop_Clairvoyance_Effect (exe+0x4773F60)
    kGoneCmdSites = 44,
};
struct GoneCmdInfo {
    uint8_t* handler = nullptr;  // the handler function
    uint8_t* site = nullptr;     // call sites: the call we retarget (E8 rel32); detour sites: the merge after the cast (jmp)
    uint8_t* helper = nullptr;   // call sites: its target, AActor::GetWorld (exe+0x2DC0350) / the subtitle view model's test
    uint8_t* exit = nullptr;     // call sites: the handler's own exit (the je after the call); detour sites: the resume point
    uint8_t* stub = nullptr;     // installed only
    uint8_t move = 0;            // detour sites: the bytes moved into the stub (whole instructions, >= 5)
    uint8_t relocKind = 0;       // detour sites: 0 none, 1 a rel32 re-aimed, 2 a jcc rel8 widened to rel32 (in the stub)
    uint8_t relocAt = 0, relocEnd = 0;  // its offset in the moved bytes, and its instruction's end
    uint8_t stubMove = 0;        // the moved bytes' length in the stub (move, + 4 for a widened jcc)
    uint8_t* cont = nullptr;     // detour sites: where the null path goes on in the handler (nullptr = it leaves by the epilogue)
};
bool GoneCmdDiscover(const GameModule& game, int which, GoneCmdInfo* out);  // self-test (no writes)
// start-up only; sites = bit mask of GoneCmdSite (the self-test installs one at a time); true = at least one of them guarded
bool InstallGoneObjectCommandGuard(bool beforeGameCode, uint64_t sites = ~0ull);
bool GoneCmdState(int which, GoneCmdInfo* out, uint64_t* skips);  // installed state, skipped calls
size_t GoneCmdTestBuildStub(uint8_t* out, const uint8_t* at, const uint8_t* helper, volatile uint64_t* counter);  // the stub's bytes (at = where it runs)
size_t GoneCmdTestContinue(uint8_t* out, const uint8_t* at);  // a continuing null path's bytes: mov r11,at; jmp r11 (13)
// self-test: a detour site's way out, from the unwind codes of the game's .pdata entry at `at` (chained entries followed;
// the outermost must start at `handler`): the epilogue bytes (register restores, add rsp, pops, ret) and the stub's unwind
// info (the same codes, prolog size 0); 0 = refused (a frame register, an unknown code, a handler, `at` inside a prolog)
size_t GoneCmdTestNullExit(const uint8_t* base, const uint8_t* handler, const uint8_t* at, uint8_t* epilogue, size_t epiCap,
                           uint8_t* unwind, size_t unwindCap, size_t* unwindLen);
// self-test: a detour site's stub bytes at `out` (tests, `moved`, mov r11,resume; jmp r11, the count, `epi`)
// (origin: where `moved` sits in the game, for a re-aimed rel32 / widened jcc; nullptr = moved itself)
size_t GoneCmdTestBuildDetourStub(uint8_t* out, int which, const uint8_t* moved, const uint8_t* resume, volatile uint64_t* counter,
                                  const uint8_t* epi, size_t epiLen, const uint8_t* origin = nullptr);
const char* GoneCmdSiteName(int which);
void LogGoneCmdStats();  // a [gonecmd] line when a skip count changed
// guards/task_map_guard.cpp (S-109): TaskMapReadGuard (the old engine's lock-free task maps: the iterator and GetAt
// copy a node's task, and Insert with replace writes one, only while the node is not being removed)
struct TaskMapGuardInfo {
    static constexpr int kMaxCopies = 2;      // the template's copies: 64-bit keys (exe+0x67E0FA0), 32-bit keys
    static constexpr int kSitesPerCopy = 5;   // first-step call, found / next inline blocks, GetAt block, replace call
    static constexpr int kMaxSites = kSitesPerCopy * kMaxCopies;
    int copies = 0;
    uint8_t* assign = nullptr;                   // NiPointer assignment exe+0x65EF040
    uint8_t* callSite[kMaxCopies] = {};          // E8 at exe+0x67E105E (and the twin's)
    uint8_t* blockFound[kMaxCopies] = {};        // inline copy exe+0x67E1138 ([rbx+30h])
    uint8_t* blockNext[kMaxCopies] = {};         // inline copy exe+0x67E11C7 ([rbx+28h])
    uint8_t* blockGetAt[kMaxCopies] = {};        // GetAt's inline copy exe+0x67425BB ([rdi+28h] -> out r14)
    uint8_t* replaceSite[kMaxCopies] = {};       // E8 at exe+0x67488C8 (Insert with replace)
    uint8_t* thunk[kMaxCopies] = {};             // installed only
    uint8_t* thunkReplace[kMaxCopies] = {};
    uint8_t* stubFound[kMaxCopies] = {};
    uint8_t* stubNext[kMaxCopies] = {};
    uint8_t* stubGetAt[kMaxCopies] = {};
    uint8_t* stubs = nullptr;
    int unwindStubs = 0;                         // stubs with registered unwind info
};
bool TaskMapGuardDiscover(const GameModule& game, TaskMapGuardInfo* out);  // self-test (no writes)
bool InstallTaskMapReadGuard(bool beforeGameCode);                         // start-up only
bool TaskMapGuardState(TaskMapGuardInfo* out, int64_t* skips);             // installed state, skipped reads / writes
int64_t TaskMapGuardReplaceCalls();                                        // Insert-with-replace calls seen
void** TaskMapAssignIfLive(void** holder, void* const* src, uint32_t site);  // the reader guard (self-test calls it)
void** TaskMapReplaceIfLive(void** slot, void* const* src, uint32_t site);   // the replace guard (self-test calls it)
size_t TaskMapBuildCallThunk(uint8_t* out, uint32_t site, const void* fn);  // self-test: the stubs' bytes
size_t TaskMapBuildBlockStub(uint8_t* out, int kind, uint32_t site, const void* fn, const void* back);  // 0 found 1 next 2 GetAt
const RUNTIME_FUNCTION* TaskMapGameFunction(const uint8_t* base, const uint8_t* at);  // .pdata entry of a game address
size_t TaskMapStubUnwind(const uint8_t* base, const uint8_t* at, uint8_t* out, size_t cap);  // a stub's unwind info
void TaskMapGuardTestSetAssign(void* assign);  // self-test: the assignment the guard calls (before an install)
void LogTaskMapGuardStats();  // a [taskguard] line when the skip count changed
// guards/pad_bluetooth.cpp (S-104): PadBluetoothFix (a DualShock 4 over Bluetooth is shown to the game's Sony pad library
// as a wired one: HID imports, the library's read wrapper call and its WriteFile call)
struct PadValueCaps {
    uint8_t raw[0x48];  // HIDP_VALUE_CAPS
};
struct PadBtSites {
    uint8_t* readCall = nullptr;     // the pad reader's call of the read wrapper (exe+0x6AFACBF)
    uint8_t* readWrapper = nullptr;  // exe+0x6AFDFA0
    uint8_t* writeCall = nullptr;    // the output write's FF 15 [WriteFile] (exe+0x6AF8122)
    uint8_t* isDs4 = nullptr;        // the library's DS4 check (exe+0x6AF6BC0)
    uint32_t minVersion = 0;         // its minimum HID version (decimal of the BCD value; 23)
    const uint32_t* btFlag = nullptr;  // the DualSense Bluetooth switch (diagnostic; may be null)
    void** slots[8]{};               // HID.DLL imports: GetAttributes, GetPreparsedData, FreePreparsedData, GetCaps,
                                     // GetValueCaps, GetFeature, SetFeature, GetSerialNumberString
};
bool PadBtDiscover(const GameModule& game, PadBtSites* out);  // self-test (no writes)
bool InstallPadBluetoothFix(bool beforeGameCode);               // start-up only
bool PadBluetoothState(PadBtSites* out);
void LogPadBluetoothStats();  // a [padbt] line when an error count changed
// pure translations (self-test)
uint32_t PadBtCrc32(uint8_t seed, const uint8_t* p, size_t n);  // CRC-32 (IEEE) of {seed, p[0..n)}
int PadBtDs4InputToUsb(const uint8_t* bt, size_t n, uint8_t usb[64]);  // 1 = 0x11 (CRC ok), 2 = basic 0x01, 0 = CRC bad, -1 = other
bool PadBtDs4OutputToBt(const uint8_t* usb, size_t n, uint8_t* bt, size_t btLen);  // wired 0x05 -> Bluetooth 0x11 (+CRC)
bool PadBtDs4CalibrationToUsb(const uint8_t* bt, size_t n, uint8_t usb[37], bool report05);  // 0x05 (CRC) / BT 0x02 -> wired 0x02
void PadBtDs4PairingReport(const uint8_t mac[6], uint8_t out[16]);  // wired 0x12 from an address (display order)
size_t PadBtFilterFeatureValueCaps(const PadValueCaps* in, size_t n, PadValueCaps* out, size_t cap);
struct PadBtTestReal {  // fakes for the real functions (self-test)
    void *getAttributes, *getPreparsed, *freePreparsed, *getCaps, *getValueCaps, *getFeature, *setFeature, *getSerial,
        *readWrapper, *writeFile;
    bool (*handleValid)(HANDLE);  // null = the real check (GetHandleInformation)
};
struct PadBtTestHooks {
    void *getAttributes, *getPreparsed, *freePreparsed, *getCaps, *getValueCaps, *getFeature, *setFeature, *read, *write;
};
void PadBtTestSetReal(const PadBtTestReal& r);
PadBtTestHooks PadBtTestGetHooks();
void PadBtTestReset();
int PadBtTestSlotOf(HANDLE h);  // self-test: the pad table slot of a handle (-1 = not tracked)
// guards/ridden_horse_removal.cpp (S-066): RiddenHorseRemovalFix (Destroy_Actor on a horse the Unreal player controller still
// possesses: the game's undock request first; the player controller is never destroyed there)
struct RiddenHorseInfo {
    uint8_t* handler = nullptr;     // Destroy_Actor's handler (exe+0x47282D0)
    uint8_t* site = nullptr;        // its AActor::Destroy call (exe+0x47284F8), redirected to the stub
    uint8_t* destroy = nullptr;     // AActor::Destroy (the call's original target, shape checked)
    uint8_t* quick = nullptr;       // OTA_TriggerDismount_Quick's Unreal handler (exe+0x4736C80)
    uint8_t* dockClass = nullptr;   // the class getter it tests the character with
    uint8_t* weakValid = nullptr;   // FWeakObjectPtr::IsValid (its call)
    uint8_t* request = nullptr;     // the undock request (exe+0x48CAD40), called
    uint8_t* dockEnd = nullptr;     // the dock's end (exe+0x4854FE0): read only, for FWeakObjectPtr::Get
    uint8_t* weakGet = nullptr;     // FWeakObjectPtr::Get (the dock end's first call)
    uint8_t* undockSwap = nullptr;  // the undock's controller swap (exe+0x4853A30): read only, for the horse class getter
    uint8_t* horseClass = nullptr;  // the horse class getter (exe+0x46B3F20)
    uint8_t* travelSite = nullptr;  // FSeamlessTravelHandler::Tick's RouteEndPlay(actor, LevelTransition) call (exe+0x387176E)
    uint8_t* routeEndPlay = nullptr; // AActor::RouteEndPlay (exe+0x2DC7830)
    uint8_t* combatSite = nullptr;  // the combat-set handler's AActor::GetWorld call (exe+0x470BF1C)
    uint8_t* combatSite2 = nullptr; // its second GetWorld call, at its end (exe+0x470C050)
    uint8_t* getWorld = nullptr;    // AActor::GetWorld (exe+0x2DC0350)
    uint8_t* playWorld = nullptr;   // UEngine::GetCurrentPlayWorld (exe+0x37E3350)
    uint8_t* engine = nullptr;      // GEngine (exe+0x927E7D8)
    uint8_t* avSite = nullptr;      // Update_OneActorValue's call of the component's value set (exe+0x473276C; crash1211)
    uint8_t* avSite2 = nullptr;     // Update_AllActorValues' (second handler) call of it (exe+0x4731D6D)
    uint8_t* avSet = nullptr;       // the actor-value component's value set (exe+0x48D3D20)
    uint8_t* avSite3 = nullptr;     // Update_AllActorValues' (second handler) call after its loop (exe+0x4731D84; review S1-1)
    uint8_t* avChanged = nullptr;   // its target: the component's changed-delegate broadcast (exe+0x48C2830)
    uint8_t* avEncSite = nullptr;   // Update_EquippedEncumbrance's tail jump (exe+0x4731FC4)
    uint8_t* avEnc = nullptr;       // its target: the component's encumbrance set (exe+0x48D59F0)
    uint8_t* stub = nullptr;        // installed only
    uint32_t ctrlOff = 0, compOff = 0, stateOff = 0, weakOff = 0, pcPawnOff = 0;
    uint32_t avCompOff = 0;         // VPairedPawn's actor-value component (+0x7E8); 0 = the actor-value part not found
};
struct RiddenHorseStats {
    uint64_t calls, player, requested, swapped, kept, travelChecks, travelRequests, worldless, avSkipped;
};
struct RiddenHorseTestFakes {  // self-test: fakes instead of the game's functions
    void *destroy, *request, *weakGet, *dockClass, *horseClass, *fname, *routeEndPlay;
    uint32_t ctrlOff, compOff, weakOff, stateOff;
    bool on;
};
bool RiddenHorseRemovalDiscover(const GameModule& game, RiddenHorseInfo* out);  // self-test (no writes)
bool InstallRiddenHorseRemovalFix(bool beforeGameCode, bool enabled);          // start-up only, then live
void SetRiddenHorseRemovalFix(bool enabled);                                    // live: AActor::Destroy as stock when off
bool RiddenHorseRemovalState(RiddenHorseInfo* out, RiddenHorseStats* stats);
void LogRiddenHorseRemovalStats();                                              // a line when a ridden horse was removed
void RiddenHorseTestTravel(void* actor, uint32_t reason);                       // self-test: the travel site's hook
void RiddenHorseTestFailInstall(bool travelWrite, bool restore);                // self-test: force the install's failure paths
// guards/effect_shader_after_load.cpp (S-111): EffectShaderAfterLoadFix (the magic shader init's Trigger call redirected: a
// script's non-persistent shader whose timeline ended before the save is not restarted at the load)
struct EffectShaderAfterLoadInfo {
    uint8_t* site = nullptr;     // the init's Trigger call (exe+0x68ABD25)
    uint8_t* trigger = nullptr;  // Trigger_Magic_Shader_Hit_Effect's sender (exe+0x68AC0D0)
    uint8_t* gate = nullptr;     // the update's remove gate (exe+0x68AC3AE)
    uint8_t* saveFilter = nullptr;  // the save filter, vtB slot 22 (exe+0x68AB380)
    uint8_t* stub = nullptr;     // installed only
    void* hook = nullptr;        // installed only
    uint32_t ownerOff = 0, efshOff = 0, targetOff = 0, elapsedOff = 0, sentOff = 0;
    uint32_t unsavedOff = 0;     // byte the save filter requires 0 (+0x58; 1 = a process enchant-shader record, never saved)
    float k1 = 0, k2 = 0;        // the update's persistence constants (1e-5, 0.2)
    size_t tailMatches = 0, gateMatches = 0, filterMatches = 0;
};
bool EffectShaderAfterLoadDiscover(const GameModule& game, EffectShaderAfterLoadInfo* out);  // self-test (no writes)
bool InstallEffectShaderAfterLoadFix(bool beforeGameCode);  // start-up only, then live
void SetEffectShaderAfterLoadFix(bool on);                  // live: the game's call when off
void LogEffectShaderAfterLoadStats();                       // a line when a played-out shader was kept off
bool EffectShaderAfterLoadState(EffectShaderAfterLoadInfo* out, uint64_t* kept, uint64_t* started);
bool EffectShaderAfterLoadKeepOff(const uint8_t* effect, uint32_t ownerOff, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff,
                                  uint32_t unsavedOff, float k1, float k2);  // the decision (pure)
// ActiveEffectShaderAfterLoadFix: the same hook for a saved shader record that has an owning active effect (a worn
// enchantment's, a running spell's) and whose restored elapsed time is past its flash.
void SetActiveEffectShaderAfterLoadFix(bool on);                 // live; needs the hook above installed
bool ActiveEffectShaderAfterLoadKeepOff(const uint8_t* effect, uint32_t ownerOff, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff,
                                   uint32_t unsavedOff, float k1, float k2);  // the decision (pure)
uint64_t ActiveEffectShaderAfterLoadKept();                      // played-out shaders not restarted
void EffectShaderAfterLoadTestSetup(void* fakeTrigger);  // self-test: a fake Trigger (nullptr restores), counts reset
void EffectShaderAfterLoadTestCall(uint8_t* effect);     // self-test: the hook
void* RiddenHorseTestCombatWorld(void* actor, bool add);                        // self-test: the combat-set handler's world hook
size_t RiddenHorseTestBuildCombatStub(uint8_t* out, const void* target);        // self-test: its stub's bytes (17)
void RiddenHorseTestWorldFakes(void* getWorld, void* playWorld, void** engine); // self-test: fakes for that hook
void RiddenHorseTestUninstall();                                                // self-test: both calls back, not installed
const void* RiddenHorseTestTravelAddress();                                     // self-test: where the travel stub jumps
uint8_t RiddenHorseTestAvSet(void* comp, uint32_t av, const float* values);     // self-test: the actor-value calls' hook
void RiddenHorseTestAvFake(void* avSet);                                        // self-test: a fake value set (or the found one)
const void* RiddenHorseTestAvSetAddress();                                      // self-test: where the actor-value jump goes
void RiddenHorseTestAvChanged(void* comp);                                      // self-test: the post-loop call's hook
uint8_t RiddenHorseTestAvEnc(void* comp, float value);                          // self-test: the encumbrance jump's hook
void RiddenHorseTestAvFakes2(void* avChanged, void* avEnc);                     // self-test: fakes for those two (or the found ones)
const void* RiddenHorseTestAvChangedAddress();                                  // self-test: where the post-loop jump goes
const void* RiddenHorseTestAvEncAddress();                                      // self-test: where the encumbrance jump goes
void RiddenHorseTestSetup(const RiddenHorseTestFakes* f);                       // self-test only
bool RiddenHorseTestWrap(void* ctrl, void* pawn);                               // self-test: the stub's target
size_t RiddenHorseTestBuildStub(uint8_t* out, const void* target);              // self-test: the stub's bytes (17)
const void* RiddenHorseTestWrapAddress();                                       // self-test: where the stub jumps
// bow_sneak.cpp (BowSneakAttackFix: a player's arrow hits the old engine's hit function once, the old engine's own
// impact with the Unreal side's sneak multiplier instead of a fixed 1.0)
struct BowSneakInfo {
    uint8_t* queueCall;   // the Arrow_hit_Reverse_Pairing handler's call (now to the stub)
    uint8_t* impactCall;  // the old engine's projectile impact's call [r10+868h] (now call stub; nop)
    uint8_t* stub;
    void* thunk;          // the hit thunk the handler calls
    void* const* player;  // the old engine's player pointer
    void* queueHook;
    void* impactHook;
    uint64_t skipped, corrected, oneOnly;
};
bool ApplyBowSneakAttackFix();                     // start-up (two calls on the OblivionThread's code)
void SetBowSneakAttackFixEnabled(bool enabled);    // switchable live; off = both hits as in the stock game
void LogBowSneakAttackFixStats();
bool BowSneakAttackFixInfo(BowSneakInfo* out);
void BowSneakAttackFixTestSetup(void* fakeThunk, void* const* fakePlayer, uint64_t (*clock)());  // self-test only
// guards/persuasion_wheel_reset.cpp (PersuasionWheelResetFix, S-130: the persuasion wheel readied for the next round also
// after a round that left the wheel data unchanged; the handler's call to SetWheelInitializingData goes to a hook)
// ---- menus/map_open_page.cpp (MapOpenPageFirst) ----
struct MapOpenPageSites {
    uint8_t* refresh = nullptr;  // the open block's call of the map's on-show refresh (exe+0x65D95BD)
    uint8_t* post = nullptr;     // the post of Show_Map_Menu (exe+0x656333B)
    uint8_t* read = nullptr;     // its handler's GetCurrentPage call (exe+0x4734F6A)
    uint8_t* update = nullptr;   // Map_Update_Page's jump into SetCurrentPage with a quest page (exe+0x473928A)
    uint8_t* page = nullptr;     // Set_Map_Page's (exe+0x4733D46)
    uint8_t* set = nullptr;      // VMapMenuViewModel::SetCurrentPage (exe+0x492D0B0)
    uint8_t* handler = nullptr;  // exe+0x4734F00
    void** player = nullptr;     // the old engine's player (exe+0x941F708), asked for its cell as the open block does
    bool (*pause)() = nullptr;   // the pause menu is closing (exe+0x6727D50)
    int32_t pageOff = 0, lastOff = 0;
    // the map widget's RequestMapPositionUpdateWithGeometryValidation (exe+0x492A1D0) and its only call, in its exec thunk (exe+0x46A6E29);
    // from its code: the canvas container (+0x4D0), its SetVisibility slot (+0x2C8), the waiting flag (+0x780) and position (+0x770)
    uint8_t* request = nullptr;
    uint8_t* requestFn = nullptr;
    int32_t reqContainer = 0, reqVisSlot = 0, reqFlag = 0, reqPos = 0;
};
struct MapOpenPageInfo {
    uint8_t* mem;
    MapOpenPageSites s;
    uint64_t posts, early, right, unread, dropped;
    uint64_t notMap;  // the map asked for, but the open block would not go on to Set_Map_Page: left to the game
    uint64_t waited;  // map position requests made to wait behind an earlier one (the page set early)
    uint64_t lost;    // Set_Map_Page did not follow an early set
};
const char* MapOpenPageDiscover(const GameModule& game, MapOpenPageSites* out);  // patterns only; nullptr = all found, else what not
bool InstallMapOpenPageFirst(bool beforeGameCode);  // six call / jump sites, after MapIconBuildOnce (one site is shared: ours calls its hook)
void SetMapOpenPageFirst(bool enabled);             // live; off = the game's order
void LogMapOpenPageFirstStats();
bool MapOpenPageFirstInfo(MapOpenPageInfo* out);
void* MapOpenPageTestSwapRequest(void* fn);         // self-test: the position request hook's onward call (returns the one before)
uint64_t MenuClassPrint(const void* cls);           // map_open_split.cpp: a menu class's fingerprint (sizes, properties, script lengths; no names)
// ---- menus/pause_open_page.cpp (PauseOpenPageFirst) ----
struct PauseOpenPageSites {
    uint8_t* refresh = nullptr;     // the open block's call of the statistics menu's on-show refresh (exe+0x65D9590)
    uint8_t* all = nullptr;         // ... of the update of all player pages (exe+0x65D9779; also MapIconBuildOnce's)
    uint8_t* allFn = nullptr;       // what that call reaches (exe+0x656C200, or another hook)
    uint8_t* post = nullptr;        // the first call in the statistics menu's show post (exe+0x679894B)
    uint8_t* show = nullptr;        // the player menu's show: its SetCurrentPage call (exe+0x47296CA)
    uint8_t* pauseSet = nullptr;    // the pause handler's (exe+0x48C3888)
    uint8_t* helpSet = nullptr;     // the help handler's (exe+0x48C3748)
    uint8_t* set = nullptr;         // VPlayerMenuViewModel::SetCurrentPage (exe+0x492D130)
    uint8_t* handler = nullptr;     // Display_Stats_Menu_Handler's function (exe+0x47298E0)
    uint8_t* handlerCall = nullptr; // its call of the player menu's show / hide (exe+0x472995C; lab)
    uint8_t* ask = nullptr;         // the old engine's key question (exe+0x673EA30)
    uint8_t* top = nullptr;         // the open block's top-menu question (exe+0x65DC580)
    uint8_t* flag = nullptr;        // a flag it asks (exe+0x94831EC)
    uint8_t* pause = nullptr;       // the pause menu is closing (exe+0x6727D50)
    uint8_t* tileById = nullptr;    // a menu's tile by number (exe+0x66F1F80)
    uint8_t* menuOf = nullptr;      // a tile's menu (exe+0x66F1F30)
    uint8_t** player = nullptr;     // the old engine's player (exe+0x941F708)
    int32_t pageOff = 0, visibleOff = 0;  // the view model's page (+0x110) and visibility (+0x112)
    int32_t widgetsOff = 0;         // the subsystem's WidgetsMap: {native class, name} -> the live menu object (+0x90)
    uint8_t** nativeClass = nullptr;  // where the player menu's native class is kept (exe+0x92E8CA8)
};
constexpr uint32_t kPauseOpenTab = 0x3EB;  // the old engine's statistics tab, which the pause and help keys pick
enum : int {
    kPopEarly,       // the page set before the menu is shown
    kPopFollowed,    // ... and then set by the pause / help message, as expected
    kPopLost,        // ... and not: put back, out for the session
    kPopLeftOut,     // the second show of the same opening: its page 0 left out
    kPopGame,        // a pause / help message whose page was not set early
    kPopNotGoing,    // refused: the open block would not go on after the refresh
    kPopShown,       // refused: inventory, magic or map still marked shown
    kPopFlagUnread,  // refused: one of those marks not readable
    kPopVisible,     // refused: the menu is open already
    kPopNoClass,     // refused: the menu's class not known (no live menu object found under its name)
    kPopOtherClass,  // refused: not the game's own menu class
    kPopStock,       // lab verify: left to the game's order for the comparison
    kPopCounts
};
struct PauseOpenPageInfo {
    uint8_t* mem;
    PauseOpenPageSites s;
    uint64_t c[kPopCounts];
    int waiting;   // the early page not followed yet (0 = none)
    bool out;      // out for the session
    uint8_t* all;  // what the "all pages" call reaches after ours
};
int PauseOpenRule(uint32_t tab, uint32_t helpKey, bool pausePressed);  // the page the open block's next message sets: 5 help, 6 System, 0 none
const char* PauseOpenPageDiscover(const GameModule& game, PauseOpenPageSites* out);  // patterns only; nullptr = all found, else what not
bool InstallPauseOpenPageFirst(bool beforeGameCode);  // six call sites (one shared with MapIconBuildOnce, either order)
void SetPauseOpenPageFirst(int mode);                 // live; 0 = the game's order, 2 = lab verify
void LogPauseOpenPageFirstStats();
void PauseOpenPageFrameEnd();                         // game thread, NpcCreationPacing's frame end: an early page not followed
uint8_t* PauseOpenPageBehind(uint8_t* target);        // MapIconBuildOnce installed second: what our stub on the shared call reaches (else target)
void PauseOpenPageChain(void* hook);                  // ... and its hook handed to ours
bool PauseOpenPageInfoNow(PauseOpenPageInfo* out);
void PauseOpenPageTestSet(uint64_t print, uint8_t* objArray, bool backIn);  // self-test
void PauseOpenPageTestReset();
// ---- guards/map_title.cpp (MapTitleFix) ----
struct MapTitleSites {
    uint8_t* setPage;   // VMapMenuViewModel::SetCurrentPage
    uint8_t* setTitle;  // ... ::SetTitleProperties
    const uint8_t* id1; // the title's two field ids (the property, its getter function)
    const uint8_t* id2;
    int32_t pageOff;
    const uint8_t* menuRet[2];  // return addresses inside the open menu's two ways to the setter: the page change that asks for a new
                                // title right after it (RegisterSendCurrentPageUpdatedHandler), the Blueprint-callable setter
};
struct MapTitleInfo {
    uint8_t* fn;
    uint8_t* mem;
    void* hook;
    uint64_t changes, sent, unread, inMenu;
};
void MapTitleTestCallers(const uint8_t** inOut);  // self-test: swaps the two return addresses
const char* MapTitleDiscover(const GameModule& game, MapTitleSites* out);  // patterns only; nullptr = all found, else what not
bool ApplyMapTitleFix();             // start-up (one entry detour)
void SetMapTitleFix(bool enabled);   // switchable live; off = the game's call
void LogMapTitleFixStats();
bool MapTitleFixInfo(MapTitleInfo* out);

struct PersuasionWheelResetInfo {
    uint8_t* call;   // Send_Wheel_Initialize_Data_Handler's call (now to the stub)
    uint8_t* stub;
    void* setter;    // VPersuasionMenuViewModel::SetWheelInitializingData
    void* hook;
    float tolerance; // the setter's MaxAward tolerance
    uint64_t sends, resent, unread;
};
bool PersuasionWheelResetDiscover(const GameModule& game, uint8_t** site, uint8_t** setter, float* tolerance);  // patterns only
bool ApplyPersuasionWheelResetFix();                   // start-up (one call in the game's code)
void SetPersuasionWheelResetFixEnabled(bool enabled);  // switchable live; off = the game's call
void LogPersuasionWheelResetFixStats();
bool PersuasionWheelResetFixInfo(PersuasionWheelResetInfo* out);
void PersuasionWheelResetTestSetup(void* fakeSetter);  // self-test only (nullptr = the real setter back)
// guards/dialogue_weapon_shadow.cpp (DialogueWeaponShadowFix: a game bug; a conversation's end switched every weapon's
// shadow on, also those of the first-person body; the two functions' calls to SetCastShadow go to hooks)
struct DialogueWeaponShadowSites {
    uint8_t* activate;        // ActivateWeaponShadows / DeactivateWeaponShadows (native)
    uint8_t* deactivate;
    uint8_t* activateCall;    // their calls to SetCastShadow
    uint8_t* deactivateCall;
    uint8_t* setter;          // UPrimitiveComponent::SetCastShadow
    uint32_t flagByte;        // the cast-shadow flag: byte offset in the component, bit
    uint8_t flagBit;
};
struct DialogueWeaponShadowInfo {
    uint8_t* activateCall;    // now to the stub's second entry
    uint8_t* deactivateCall;  // now to the stub's first entry
    uint8_t* stub;
    void* setter;
    void* deactivateHook;
    void* activateHook;
    uint32_t flagByte;
    uint8_t flagBit;
    uint64_t starts, remembered, restored, leftOff, fullCalls;
    size_t capacity;          // meshes the table remembers
};
bool DialogueWeaponShadowDiscover(const GameModule& game, DialogueWeaponShadowSites* out, const char** why);  // names and patterns only
bool ApplyDialogueWeaponShadowFix();                   // start-up (two calls in the game's code)
void SetDialogueWeaponShadowFixEnabled(bool enabled);  // switchable live; off = the game's calls
void LogDialogueWeaponShadowFixStats();
bool DialogueWeaponShadowFixInfo(DialogueWeaponShadowInfo* out);
void DialogueWeaponShadowTestSetup(void* fakeSetter);  // self-test only (nullptr = the real setter back); empties the table

// guards/persuasion_return_line.cpp (PersuasionReturnLineFix: the line a character says when the persuasion screen is
// left never ended by itself, because the dialogue menu's routine for it leaves the topic tile visible and the menu's
// update advances a line only while that tile is hidden; the routine's text call now also hides the tile, as its three
// sibling routines do).
struct PersuasionReturnLineSites {
    uint8_t* site;        // the persuasion routine's `call SetString` (the line's text)
    uint8_t* setString;
    uint8_t* setFloat;    // the old menus' tile float setter, as the siblings call it
    const uint8_t* one;   // the siblings' 1.0 ("false") in .rdata
    uint8_t tile;         // the topic tile's offset in the dialogue menu, from the siblings
    int siblings;         // sibling routines found (3 in build 19115871)
};
struct PersuasionReturnLineInfo {
    uint8_t* site;
    uint8_t* stub;
    uint8_t* setFloat;
    uint8_t* setString;
    uint8_t tile;
    bool enabled;
    uint64_t lines;  // lines after a persuasion while on
};
bool PersuasionReturnLineDiscover(const GameModule& game, PersuasionReturnLineSites* out, const char** why = nullptr);  // patterns only
bool ApplyPersuasionReturnLineFix();                   // start-up (one call in the game's code)
void SetPersuasionReturnLineFixEnabled(bool enabled);  // switchable live; off = the game's call alone
void LogPersuasionReturnLineFixStats();
bool PersuasionReturnLineFixInfo(PersuasionReturnLineInfo* out);
// guards/gate_parent_state.cpp (S-113): GateParentStateFix (Oblivion-gate enable chains: SetDisabled replaced by the same
// steps plus notes, the HUD map-marker loop's disabled test, the HUD update's vtable slot for the corrections)
struct GateParentStateInfo {
    uint8_t* setDisabled = nullptr;  // exe+0x6612310
    uint8_t* sync = nullptr;         // the engine's enable-parent sync exe+0x658D8B0
    uint8_t* getExtra = nullptr;     // BaseExtraList::GetExtraData exe+0x6617370
    uint8_t* disable = nullptr;      // TESObjectREFR::Disable exe+0x657C050
    uint8_t* enable = nullptr;       // TESObjectREFR::Enable exe+0x657C3C0
    uint8_t* loopTest = nullptr;     // the HUD map-marker loop's disabled test exe+0x66FC5C8 (12 bytes)
    uint8_t* hud = nullptr;          // the HUD update exe+0x66FC120
    void** hudSlot = nullptr;        // its one vtable slot
    uint8_t* stubs = nullptr;        // installed only
    bool unwind = false;             // installed only: the loop stub's unwind info registered (crash stacks walk through it)
    size_t syncMatches = 0, setterMatches = 0, loopMatches = 0, slotMatches = 0;
};
bool GateParentStateDiscover(const GameModule& game, GateParentStateInfo* out);  // self-test (no writes)
bool InstallGateParentStateFix(bool beforeGameCode);  // start-up only, then live
void SetGateParentStateFix(bool on);                  // live: the game's handling when off
void LogGateParentStateStats();                       // a line when a gate chain was corrected
bool GateParentStateState(GateParentStateInfo* out, uint64_t* corrected, uint64_t* heldBack);
uint64_t GateParentStateGivenUp();  // references left to the game after repeated re-enabling (S2-1 budget)
void GateParentStateTestSetup(void* getExtra, void* disable, void* hudOriginal, uint64_t (*clock)(), int onOt);  // self-test
void GateParentStateTestSetDisabled(void* ref, uint8_t disabled);  // self-test: the SetDisabled hook
bool GateParentStateTestMarker(void* ref, const void* data);       // self-test: the loop test
void GateParentStateTestHud(void* hud);                            // self-test: the HUD wrapper
size_t GateParentStateTestLoopStub(uint8_t* out, const void* hook);  // self-test: the loop stub's bytes
// stuck_effect_look.cpp (StuckEffectLookFix, game bug #48): the stock status-effect blueprint puts its overlay material (a MID)
// on the owner's meshes and attached actors, weapons included, but its removal skips weapons (and cannot reach a rider that
// has dismounted): those keep the look. Every blueprint call of MeshComponent.SetOverlayMaterial is seen (its exec
// function, by name and shape); at the frame end a mesh whose overlay is still a status-effect MID whose blueprint shows no
// effect any more gets the newest look under it that is still showing, else none (as the stock removal does to the rest).
struct StuckEffectLookInfo {
    uint8_t* exec;           // MeshComponent.SetOverlayMaterial's exec function (detoured)
    uint8_t* rtExec;         // PrimitiveComponent.SetVisibleInRayTracing's exec function
    uint8_t* rtSetter;       // UPrimitiveComponent::SetVisibleInRayTracing (called from its exec)
    uint8_t* markDirty;      // UActorComponent::MarkRenderStateDirty (called from the inlined overlay setter)
    uint32_t overlayOffset;  // UMeshComponent::OverlayMaterial
    uint32_t precacheSlot;   // the vtable slot the setter calls (PrecachePSOs)
    uint8_t* objectArray;    // GUObjectArray
    uint8_t* fnameCtor;      // FName(const TCHAR*, EFindName)
    uint32_t registeredByte; // UActorComponent's bRegistered byte, from MarkRenderStateDirty's own test (0: not read)
};
bool FindStuckEffectLook(StuckEffectLookInfo* out);  // locate only; false = unavailable (logged once)
uint32_t StuckEffectLookRegisteredByteOf(const uint8_t* fn);  // self-test: the bRegistered byte read from MarkRenderStateDirty's code
bool InstallStuckEffectLook(bool beforeGameCode);    // start-up (an entry detour of the exec function); needs NpcCreationPacing's frame hook
void SetStuckEffectLookFix(bool on);                 // live
void StuckEffectLookFrameEnd();                      // game thread, once per frame (NpcCreationPacing's frame hook)
void LogStuckEffectLookStats();
int StuckEffectLookTestLogic();                      // self-test: the record / sweep rules on fake objects (0 = pass, else the failed check)
// guards/switch_look_restore.cpp (SwitchLookRestoreFix, S-120, GitHub #48 follow-up): the stock status-effect blueprint's
// material switch (Chameleon, Invisibility) re-snapshots a character's materials when a second switch effect starts over the
// first, so the last restore writes the first effect's instances back. Every blueprint call of PrimitiveComponent.SetMaterial
// is seen (its exec function, by name and shape); the blueprint's own two switch calls are followed per mesh slot and a
// restore about to write back that component's own instance writes the slot's remembered original instead.
struct SwitchLookRestoreInfo {
    uint8_t* exec;         // PrimitiveComponent.SetMaterial's exec function (detoured)
    uint8_t* getExec;      // PrimitiveComponent.GetMaterial's exec function (its virtual slot only)
    uint32_t setSlot;      // UPrimitiveComponent::SetMaterial's vtable slot
    uint32_t getSlot;      // UPrimitiveComponent::GetMaterial's vtable slot (setSlot - 0x10, checked)
    uint8_t* objectArray;  // GUObjectArray
    uint8_t* fnameCtor;    // FName(const TCHAR*, EFindName)
    uint8_t* preGcExit;    // the pre-collection delegate's exit, jumped to our sweep (set at install; null = not hooked)
    uint8_t* preGcStub;    // the stub it jumps to (`add rsp,20h; pop rbx; jmp [hook]`)
    void* preGcHook;       // the sweep's entry the stub jumps to
    // Phase B (gh48b): SetVisibleInRayTracing / SetRenderCustomDepth / SetDoDither's exec functions (by name and shape;
    // each piece found or not on its own, null = that piece off) and the native setters they call
    uint8_t* bitExec[3];
    uint8_t* bitSet[3];
};
uint64_t SwitchLookRestorePreGcCalls();                  // self-test: how often the pre-collection sweep was entered
bool FindSwitchLookRestore(SwitchLookRestoreInfo* out);  // locate only; false = unavailable (logged once)
bool InstallSwitchLookRestore(bool beforeGameCode);      // start-up (an entry detour of the exec function); needs NpcCreationPacing's frame hook (game thread id)
void SetSwitchLookRestoreFix(bool on);                   // live
void SwitchLookRestoreFrameEnd();                        // game thread, once per frame (NpcCreationPacing's frame hook): releases kept originals
void LogSwitchLookRestoreStats();
int SwitchLookRestoreAll();                              // game thread: every remembered slot and flag put back now (for a later
                                                         // world-restart trigger, S-124; not called yet); returns the writes
// SwitchLookApplyFix (GitHub #107, in the same file): a switch effect's fade-in that ended without "Apply All MID Data"
// (one long frame during the 0.2 s fade, or a fade that started past its middle) has that function called once at the end
// of the frame that ended the fade, if the effect is still on
struct SwitchLookApplyInfo {
    bool installed;
    uint8_t* processEvent;
    uint8_t* tickFn;   // the blueprint's ReceiveTick once hooked (the class is loaded and a component of it called)
    uint64_t fades, normal, calls, ended;
};
bool InstallSwitchLookApply();                          // start-up, after InstallSwitchLookRestore (no code patch of its own)
void SetSwitchLookApplyFix(bool on);                    // live
void LogSwitchLookApplyStats();
void SwitchLookApplyState(SwitchLookApplyInfo* out);
int SwitchLookRestoreTestLogic();                       // self-test: the rules on fake objects through the hook (0 = pass, else the failed check)
// guards/weapon_camera_state.cpp (WeaponCameraStateFix, S-078): the player camera's state machine (it lives through save
// loads) left in State.Camera.DrawingWeapon while the player's weapon is away (a load restores it put away without a
// sheathe action) keeps the on-foot weapon view, too close on a horse; after 1 s of that state's time its component's
// Reset UFunction (by name, ProcessEvent) restarts it from its initial state. No code patched.
bool InstallWeaponCameraStateFix();                  // start-up: ProcessEvent and FName's constructor by pattern; needs NpcCreationPacing's frame hook
void SetWeaponCameraStateFix(bool on);               // live
// menus/gamepad_list_hover.cpp (GamepadListHoverFix; game bug fix): a menu list moves its current row to the row that
// becomes hovered. With a gamepad the hidden cursor sits on the centre of the focused widget, so a list that gets the
// focus as a whole moves to its middle row (Alchemy's Filters: a second lit row). The move is left out while the
// gamepad is the input method in use; asked as the game's buttons ask it.
struct GamepadListHoverSites {
    uint8_t* cmp;          // the handler's `cmp navigateOnHover,0`
    uint8_t* subsystemOf;  // the widget's input subsystem
    uint8_t* inputType;    // the subsystem's current input type (1 = gamepad)
    uint32_t flagOff, listOff, hoveredOff;
};
struct GamepadListHoverInfo {
    uint8_t* site;   // the comparison, now `call stub` + a 2-byte nop
    uint8_t* stub;
    void* shared;    // the on flag and the counter the stub uses
    uint8_t* subsystemOf;
    uint8_t* inputType;
    uint32_t flagOff;
    bool enabled;
    uint64_t skipped;  // moves left out
};
bool GamepadListHoverDiscover(const GameModule& game, GamepadListHoverSites* out, const char** why = nullptr);  // patterns and checks only
bool ApplyGamepadListHoverFix();                     // start-up (one instruction in the game's code)
void SetGamepadListHoverFixEnabled(bool enabled);    // switchable live; off = the game's move, also with a gamepad
void LogGamepadListHoverFixStats();                  // one line when the count changed
bool GamepadListHoverFixInfo(GamepadListHoverInfo* out);
bool GamepadListHoverSetGettersForTest(void* subsystemOf, void* inputType);  // self-test: fake getters in the stub (nullptr = the game's)
void WeaponCameraStateFrameEnd();                    // game thread, once per frame (NpcCreationPacing's frame hook); a check every 16th
void LogWeaponCameraStateStats();                    // one line when a reset happened since the last one
int WeaponCameraStateTestLogic();                    // self-test: discovery by name and the decision on fake objects (0 = pass)
// guards/bow_zoom_return.cpp (BowZoomReturnFix; game bug fix): once a camera transition has finished, the camera update puts
// the current setting's field of view back to the base value each frame, also when the target setting has its own (the
// bow's zoom) and the value is not applied; the next transition then starts from a value that is not on screen and the
// view jumps. The store is left out when the target has its own field of view.
struct BowZoomReturnInfo {
    uint8_t* site;   // the store, now `call stub` + a 3-byte nop
    uint8_t* stub;
    void* shared;    // the on flag and the counter the stub uses
    uint32_t fovOff, targetFovOff;
    bool enabled;
    uint64_t kept;   // frames in which the store was left out
};
bool BowZoomReturnDiscover(const GameModule& game, uint8_t** store, uint32_t* fovOff, uint32_t* targetFovOff,
                           const char** why = nullptr);  // pattern and checks only
bool ApplyBowZoomReturnFix();                        // start-up (one instruction in the game's code)
void SetBowZoomReturnFixEnabled(bool enabled);       // switchable live; off = the game's store
void LogBowZoomReturnFixStats();                     // one line when the count changed
bool BowZoomReturnFixInfo(BowZoomReturnInfo* out);
// guards/inventory_script_walk.cpp (InventoryScriptWalkFix, S-080, GitHub #53; game bug fix): the old engine's walk over an
// inventory's scripted items keeps its outer node, entry and inner node across each item-script run and only recounts;
// the walk's script call goes to a stub that, after the script, makes the walk's own comparisons; only when the walk would
// follow a pointer that left the list -> its own count-changed restart (ESI = -1). Otherwise nothing is written.
// The walk would follow (outer count unchanged):
constexpr int kInvWalkOuterGone = 1;   // ... the outer node, no longer in the list (freed by the script's list change)
constexpr int kInvWalkEntryGone = 2;   // ... the kept entry, no longer in the list
constexpr int kInvWalkInnerGone = 3;   // ... the inner node (inner count unchanged), no longer in the entry's list
constexpr int kInvWalkTooLong = 4;     // a list of over 2^20 nodes: damaged, left to the stock walk
struct InventoryScriptWalkInfoOut {
    uint8_t* site;
    uint8_t* stub;
    void* scriptRun;
    void* hook;
    uint64_t runs, restarts;
};
bool InstallInventoryScriptWalkFix();               // start-up only (the walk's call site)
void SetInventoryScriptWalkFix(bool on);            // live, once installed
void LogInventoryScriptWalkStats();                 // a line only when a restart happened since the last one
bool InventoryScriptWalkInfo(InventoryScriptWalkInfoOut* out);
void InventoryScriptWalkTestSetup(void* fakeScriptRun);  // self-test: a fake item-script run
int InventoryScriptWalkLost(void* const* listField, const void* outer, const void* entry, const void* inner, uint32_t outerCount,
                            uint32_t innerCount);  // 0 = the stock walk would read nothing that left the list
// guards/world_sound_position.cpp (WorldSoundPositionFix, GitHub #52, a game bug fix; default off until it has been tested
// in play): while Wwise loads a SoundBank (the exported AK::SoundEngine::LoadBankMemoryView / Copy, 8 overloads, entry detours),
// listed sound containers whose positioning the game's data sets to "no 3D panning" (the NPC torch-lighting sound also without
// attenuation) get the 3D flags byte of their correctly set parents; each checked by id, type, parent, attenuation and old value
struct WorldSoundTarget {
    uint32_t id;           // the container's Wwise short id
    uint8_t type;          // HIRC object type (2 sound, 5 random/sequence container)
    uint32_t parent;       // its DirectParentID
    uint32_t attenuation;  // its AttenuationID property (the distance curve it keeps)
    uint8_t oldBits, newBits;  // uBits3d as the game ships it, and as set
    const char* what;
};
extern const WorldSoundTarget kWorldSoundTargets[];
extern const size_t kNumWorldSoundTargets;
struct WorldSoundBankResult {
    uint32_t toPatch = 0, patched = 0, already = 0, mismatch = 0;  // listed objects: to change / changed / already set / differ
    uint32_t touchedMask = 0, mismatchMask = 0, alreadyMask = 0;     // bit per kWorldSoundTargets entry
    bool otherVersion = false;                                       // BKHD names another bank version: nothing read further
};
void WorldSoundScanBank(const uint8_t* data, size_t size, WorldSoundBankResult* res, uint8_t* out);  // out = data to write, or null
bool InstallWorldSoundPosition(bool beforeGameCode);  // installed at start-up (either route), entry detours of the 8 exports
void SetWorldSoundPositionFix(bool on);               // live switch: affects banks loaded afterwards (loaded ones keep their state)
void LogWorldSoundPositionStats();
bool WorldSoundPositionInfo(uint8_t* const** fns, int* n);  // self-test: the 8 hooked exports (true = installed)
using LoadFn_t = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
void WorldSoundPositionTestCall(int which, void* data, uint32_t size, LoadFn_t fake, bool worldOn = true);  // self-test: one hook, fake original
bool WwiseBankWritable(const void* p, size_t n);  // every page of [p, p + n) committed and writable
// guards/swim_sound_position.cpp (SwimSoundPositionFix, S-123, found with GitHub #64, a game bug fix; default 0 until a release): in the
// bank-loader detours above (installed when either key is on), char_fol_swim's four Perspective switch containers get the
// default ThirdPerson instead of FirstPerson, so an NPC's swim strokes (no Perspective switch on its object) play the 3D
// variant; each checked by id, type, parent, one default run, its two children and its switch list
struct SwimSoundTarget {
    uint32_t id;        // the switch container's Wwise short id
    uint32_t parent;    // its DirectParentID
    uint32_t child1st;  // the FirstPerson child (2D)
    uint32_t child3rd;  // the ThirdPerson child (3D, 40 m)
};
extern const SwimSoundTarget kSwimSoundTargets[];
extern const size_t kNumSwimSoundTargets;
void SwimSoundScanBank(const uint8_t* data, size_t size, WorldSoundBankResult* res, uint8_t* out);  // masks: bit per kSwimSoundTargets entry
bool SwimSoundPositionOn();
void SwimSoundOnBank(const void* data, uint32_t size);  // from the bank-loader detours
void SetSwimSoundPositionFix(bool on);                  // live switch (needs the bank-loader hooks installed at start-up)
void LogSwimSoundPositionStats();
// guards/arrow_hit_sound.cpp (ArrowHitSoundFix, GitHub #52, a game bug fix; default off until tested in play): an NPC's
// arrow hit posts its impact sound on the shooter's weapon (once per engine that registers the hit) besides the arrow's own
// post at the hit; with the fix each NPC arrow hit's thud is posted once, on the arrow. Player shots unchanged.
struct ArrowHitSoundInfo {
    uint8_t* bowCall;    // the hit handler's weapon post (now to the stub)
    uint8_t* arrowCall;  // the arrow's own impact post (now to the stub + 32)
    uint8_t* stub;
    void* post;          // the post helper both calls reach
    void* setSwitches;   // the impact type / material switch setter both reach
    void* constant;      // their r9 argument
    void* weakGet;       // FWeakObjectPtr::Get
    void* arrowClass;    // the arrow's StaticClass
    uint32_t playerFlag; // the pawn's "is the player" byte (the Player sound switch)
    uint32_t compOffset; // the pawn's hit component (impact type and material)
    uint32_t ownerOffset; // a component's owner (as the switch setter reads it)
    void* bowHook;
    void* arrowHook;
    uint64_t skipped, moved, kept, player, arrowSkipped;
};
bool ApplyArrowHitSoundFix();                   // start-up (two calls in the game thread's hit code)
void SetArrowHitSoundFixEnabled(bool enabled);  // live; off = both posts as in the stock game
void LogArrowHitSoundFixStats();
bool ArrowHitSoundFixInfo(ArrowHitSoundInfo* out);
void ArrowHitSoundFixTestSetup(void* fakePost, void* fakeSwitches, void* fakeWeakGet, void* fakeClass, uint64_t (*clock)());  // self-test only
// autosave_menu.cpp (AutosaveFollowsMenu: the level-up's and the scripts' autosaves are not made while all four of the
// menu's autosave options are off)
struct AutosaveMenuInfo {
    uint8_t* levelUpCall;          // the level-up's call of the autosave (now to the stub)
    uint8_t* scriptedCall;         // the scripts' Autosave command's call (now to the stub + 16)
    uint8_t* stub;
    void* autosave;                // the old engine's autosave function
    const uint8_t* switches[4];    // bSaveOnInteriorExteriorSwitch, bSaveOnTravel, bSaveOnRest, bSaveOnWait
    void* levelUpHook;
    void* scriptedHook;
    uint64_t skippedLevelUp, skippedScripted, made;
};
// guards/water_volume_dry_ground.cpp (WaterVolumeDryGroundFix, S-122, GitHub #64, PR #75 by luisAzcuaga; a game bug fix): no
// swimming / splash on dry ground inside a water volume: the physics volumes' inside test answers "no" for a component of an
// inland Tamriel water volume that overlaps the volume but no water body
struct WaterVolumeDryGroundInfo {
    uint8_t* fn;       // APhysicsVolume::IsOverlapInVolume (pattern start)
    uint8_t* loop;     // GetOverlappingComponents' loop (pins the overlap list's layout)
    uint8_t* weakGet;  // FWeakObjectPtr::Get (the loop's call)
    uint8_t* bounds;   // USceneComponent::UpdateBounds' store (pins Bounds at +0x108)
    void* gravity;     // the GetGravityZ every hooked vtable holds 0x18 bytes before the slot (structure check)
    int numSlots;      // .rdata slots that hold fn (or the hook, once installed)
    void** firstSlot;
    void* hook;
    uint8_t* walkable = nullptr;   // CurrentFloor.IsWalkableFloor() in the movement code (pins +0x428 and its bits)
    // footsteps part (s122step): the movement component's +0xC80 / +0xC70, the surface picker's return address, the slots
    uint8_t* nearFn = nullptr;
    uint8_t* deepFn = nullptr;
    uint8_t* surfaceRet = nullptr;
    int numFootSlots = 0;
    void** firstFootSlot = nullptr;
    void* footHook = nullptr;
    uint64_t dryFoot = 0;          // footstep answers changed (State only)
};
bool WaterVolumeDryGroundDiscover(const GameModule& game, WaterVolumeDryGroundInfo* out);  // self-test (no writes, no log)
bool InstallWaterVolumeDryGroundFix();           // start-up (vtable slots; safe at any time)
void SetWaterVolumeDryGroundFix(bool enabled);   // switchable live; off = the game's answer
void SetWaterVolumeDryGroundShallow(int tenths); // lab key WaterVolumeDryGroundShallow: the sea-level band, tenths of a uu (0 = 2.0), live
void SetWaterVolumeDryGroundBandBody(bool needNoBody);  // lab key WaterVolumeDryGroundBandBody (default 0), live
void SetWaterVolumeDryGroundFoot(bool on);       // lab key WaterVolumeDryGroundFoot (default 1): the footsteps part, live
void WaterVolumeDryGroundNames();                // monitor thread, every second: the name table (until taken)
void WaterVolumeDryGroundTick();                 // monitor thread (stats interval): a [drywater] line when the count grew
bool WaterVolumeDryGroundState(WaterVolumeDryGroundInfo* out, uint64_t* dry, uint64_t* dryLow = nullptr);
bool WaterVolumeDryGroundTestTick();  // self-test: one round takes the name table
bool WaterVolumeDryGroundTestCall(void* fakeOrig, void* fakeWeakGet, const uint8_t* fakePool, const void* volume,
                                  const void* component);  // self-test only
bool WaterVolumeDryGroundFootTestCall(const void* mover, bool in, const void* ret);  // self-test: the footsteps rule (ret nullptr = the picker)
bool WaterVolumeDryGroundFootHookCall(void* fakeOrig, const void* mover);           // self-test: the hook, called from elsewhere
// saves/save_thumb_leftover.cpp (SaveThumbLeftoverFix, shot130q; a game bug fix, also without the mod)
struct SaveThumbLeftoverSites { uint8_t* serviceBind; uint8_t* addRawCall; uint8_t* callback; uint8_t* removeCall; uint8_t* engineDelegate; uint8_t* rawExec; };
const char* SaveThumbLeftoverDiscover(const GameModule& game, SaveThumbLeftoverSites* out);  // nullptr = all found (self-test too)
bool InstallSaveThumbLeftoverFix(bool beforeGameCode);  // start-up: two calls redirected
void SetSaveThumbLeftoverFix(bool on);                  // live once installed
void LogSaveThumbLeftoverStats();
uint8_t* SaveThumbLeftoverResolve(uint8_t* p);          // the game's Remove when p is our redirect (SaveThumbnailAsync's check)
uint8_t* SaveThumbLeftoverFind(const uint8_t* delegate, uint64_t handle);  // the bound instance with that handle, or nullptr
bool SaveThumbLeftoverShouldRemove(bool on, uint64_t handle, uint64_t boundHandle, DWORD boundThread, DWORD thread, bool foundRawExec);
void SaveThumbLeftoverTestSetup(void* addRaw, void* remove, const uint8_t* rawExec, bool on);  // self-test only (fakes)
uint64_t* SaveThumbLeftoverTestAddRaw(void* delegate, uint64_t* out, void* object, void* fn);  // self-test: the AddRaw hook
bool SaveThumbLeftoverTestRemove(void* delegate, uint64_t handle);                            // self-test: the Remove hook
uint64_t SaveThumbLeftoverTestNoted();                                                       // self-test: the noted handle
// menus/menu_shot_rebind.cpp (MenuShotRebindFix, shotlistener; a game bug fix, also without the mod)
struct MenuShotRebindSites { uint8_t* request; uint8_t* addCall; uint8_t* callback; uint8_t* remove; uint8_t* engineDelegate; };
const char* MenuShotRebindDiscover(const GameModule& game, MenuShotRebindSites* out);  // nullptr = all found (self-test too)
bool InstallMenuShotRebindFix(bool beforeGameCode);  // start-up: the request's AddUObject call redirected
void SetMenuShotRebindFix(bool on);                  // live once installed
void LogMenuShotRebindStats();
void MenuShotRebindTestSetup(void* add, void* remove, void* engineDelegate, bool on);  // self-test only (fakes)
void MenuShotRebindTestSwitch(bool on);                                               // self-test: the switch alone
uint64_t* MenuShotRebindTestAdd(void* delegate, uint64_t* out, void* object, void* method);  // self-test: the hook
int MenuShotRebindTestNoted();                                                        // self-test: handles noted while off
bool ApplyAutosaveFollowsMenu();                   // start-up (two calls on the OblivionThread's code)
void SetAutosaveFollowsMenuEnabled(bool enabled);  // switchable live; off = both autosaves as in the stock game
void LogAutosaveFollowsMenuStats();
bool AutosaveFollowsMenuInfo(AutosaveMenuInfo* out);
void AutosaveFollowsMenuTestSetup(void* fakeAutosave, const uint8_t* const* fakeSwitches);  // self-test only (nullptr: restore)
// FrameGenCrashGuard (framegen_guard.cpp): AMD FidelityFX frame generation's command list pool waits for a free list instead of
// crashing. Installed when amd_fidelityfx_dx12.dll loads (or at once if it is loaded before the game's code runs).
bool WatchFrameGenLibrary(bool beforeGameCode);
void SetFrameGenCrashGuardEnabled(bool enabled);  // switchable live
void LogFrameGenCrashGuardStats();
struct FrameGenGuardInfo {
    uint8_t* module = nullptr;   // amd_fidelityfx_dx12.dll
    uint8_t* acquire = nullptr;  // its command list pool function
    int calls = 0;               // calls redirected
    uint64_t waits = 0, gaveUp = 0;
};
bool FrameGenCrashGuardInfo(FrameGenGuardInfo* out);
void* FrameGenCrashGuardTestAcquire(void* pool, void* queue, const void* name);  // self-test: the wrapper
// FrameGenAsyncCompute (framegen_async.cpp): frame generation's GPU work on its own queue (r.FidelityFX.FI.AllowAsyncWorkloads 1),
// set as soon as the game registers the variable, before the renderer starts. Start-up only.
bool FindFrameGenAsyncCompute();                       // locate the registration (no change); false = unavailable (logged)
bool ApplyFrameGenAsyncCompute(bool beforeGameCode);   // the thread that sets it once registered
void LogFrameGenAsyncComputeState();                   // once: whether something set it back later
int32_t* FrameGenAsyncComputeValueForTest();           // self-test: the registered value (nullptr before registration)
// FrameGenCameraInfo (framegen_camera.cpp, optional): the camera desc AMD's ML frame generation needs (position, up/right/forward)
// linked to the game's frame generation prepare call. Installed at start-up only; afterwards the ini switches it live.
bool FindFrameGenCameraSite();                          // locate the site and the view layout (no change)
bool ApplyFrameGenCameraInfo(bool beforeGameCode);      // the stub, the call to it, the ffxDispatch counter
void SetFrameGenCameraInfoEnabled(bool enabled);        // switchable live
void LogFrameGenCameraInfoStats();
struct FrameGenCameraInfoOut {
    uint8_t* site = nullptr;  // the game's pNext store (now the call to the stub)
    uint8_t* stub = nullptr;
    int32_t descDisp = 0;     // the prepare desc at [rbp+descDisp]
    uint32_t scale = 0, location = 0, matrices = 0;  // FSceneView offsets
    uint64_t attached = 0, rejected = 0, prepares = 0, withCamera = 0, withOurs = 0;
};
bool FrameGenCameraInfoTestInfo(FrameGenCameraInfoOut* out);
bool FrameGenLastCamera(float pos[3], float fwd[3], uint64_t maxAgeMs);  // the last FG view's camera (FrameGenCameraInfo)
void FrameGenCameraInfoTestAttach(const void* view, void* desc);  // self-test: what the stub calls
// self-test: redirects the module's ffxDispatch export to the counter (once) and swaps in `original` as the function
// it passes calls to; returns the previous one (nullptr if the export could not be redirected)
void* FrameGenCameraInfoTestDispatch(void* module, uint32_t sizeOfImage, void* original);
// ---- framegen_pacing.cpp (FrameGenPacingTuning) ----
bool ApplyFrameGenPacingTuning(bool beforeGameCode, int mode);  // watches AMD's library load (start-up only)
void SetFrameGenPacingTuning(int mode);                          // switchable live (re-configures the swap chain)
void LogFrameGenPacingStats();
// S-060 (CmdMemPregrow): 1 = AMD's frame generation presenter can have no presents pending (generation configured off, or never
// configured, and no configure under way); 0 = it can; -1 = can't be seen (the library is loaded, its ffxConfigure not watched).
int FrameGenPresentsQuiet();
// MapOpenSplit: 0 = AMD's frame generation is on; 1 = off: AMD's seen off and no library of another maker's loaded; 2 = another maker's
// may be on (one of those libraries loaded, or AMD's not loaded: whether theirs is switched on is not known); -1 = not seen
int FrameGenState();
int FrameGenStateRule(bool watched, bool amdLoaded, bool quiet, bool otherLoaded, int layer);  // pure (self-tested); layer = GpuMenuShotLayerSeen()
uint32_t FrameGenSwitches();                 // changes of the configured frame generation state seen so far
// FrameGenOffRaceFix (S-076): frame generation configures reach AMD one at a time, and an "on" (RHI thread) that overlaps the
// game's "off" (render thread) returns OK without reaching AMD. Live; acts only once AMD's ffxConfigure is watched
// (FrameGenPacingTuning's start-up redirection, installed whatever that key's value).
// Mode 2 also keeps out a late "on": one the render thread queued before its "off" that the RHI thread runs after the "off"
// returned (an RHI thread fence queued at each "off" tells them apart); mode 1 counts those (stats line, hang record).
bool FrameGenOffRaceFixOn();
int FrameGenOffRaceFixMode();
bool FrameGenLateOnCheckAvailable();         // the late "on" check is usable (patterns found, the list not failed its check)
void SetFrameGenOffRaceFix(int mode);        // 0 off, 1 overlapping "on"s, 2 also late "on"s (needs FindImmediateCommandList)
void PrepareFrameGenLateOnCheck();           // start-up: finds the immediate command list and RHIThreadFence (pattern only)
void LogFrameGenOffRaceFixStats();
// Hang record: the last 16 frame generation configures (oldest first); compact = one line for the summary (the last 6)
size_t FrameGenConfigureRingText(char* out, size_t cap, uint64_t nowQpc, bool compact);
// For the hang record: the thread now inside AMD's frame generation configure (false = none), since when (QPC), the game's call
// site (return address) and whether it turns generation on.
bool FrameGenConfigureInside(uint32_t* tid, uint64_t* sinceQpc, uintptr_t* caller, int* on);
struct FrameGenRaceCounters { uint64_t offSeen = 0, overlap = 0, dropped = 0, changes = 0, late = 0, lateDropped = 0, fences = 0; int offPending = 0, waiters = 0; };
FrameGenRaceCounters FrameGenRaceTestCounters();  // self-test
void FrameGenRaceTestReset();                     // self-test: counters 0
void FrameGenConfigureTestInside(uint32_t tid, uint64_t sinceQpc, uintptr_t caller, int on);  // self-test: tid 0 = none
void FrameGenQuietTestReset(bool watched);   // self-test: the state as if the configure were (not) watched, none seen
int FrameGenQuietTestInConfigure();          // self-test: configures under way
bool FrameGenPacingTestRun(void* fakeCreate, void* fakeDestroy, void* fakeConfigure, bool supported, int mode, void** outContext);
void FrameGenPacingTestSwitch(int mode);
void FrameGenPacingTestQuery(void* fakeQuery);  // self-test: ffxQuery for the next contexts (nullptr = none)
void FrameGenPacingTestDestroy(void* context);
int FrameGenPacingTestApplied();
const char* FrameGenPacingTestProvider(void* fakeCreate, void* fakeQuery, uint64_t type);
// The frame generation call order (configure -> prepare -> generate per frameID) seen at AMD's exports (log only)
struct FrameGenOrderStats {
    uint64_t configures = 0, prepares = 0, dispatches = 0;          // calls seen
    uint64_t inOrder = 0, noPrepare = 0, noConfigure = 0, outOfOrder = 0;  // per generation dispatch
    uint64_t idJumps = 0;                                           // prepare frameIDs that did not step by one
};
// self-test: one call through the redirected ffxConfigure / ffxDispatch (passed on to the fakes); stats since reset
void FrameGenOrderTestReset(void* fakeConfigure, void* fakeDispatch);
uint32_t FrameGenOrderTestCall(bool configure, void* desc);
FrameGenOrderStats FrameGenOrderTestStats();
void* FrameGenPacingTestContext();
// Which AMD FidelityFX library the game loaded as amd_fidelityfx_dx12.dll, from its version resource. The
// game ships FSR 3.1.0 (1.0.0.36604); players may drop in AMD's FSR 3.1.4 DLL (1.0.1.41314, SDK 1.1.4) or the SDK 2.x
// loader (2.x) with its component DLLs.
enum class FsrLibrary { None, Game310, Sdk11Other, Sdk114, Sdk2 };
struct FsrLibraryInfo {
    FsrLibrary kind = FsrLibrary::None;
    uint16_t version[4] = {};
    bool pacingKey = false;      // the swap chain takes FRAMEPACINGTUNING (SDK 1.1.3+; known for 3.1.4 and 2.x)
    bool providerQuery = false;  // ffxQuery answers FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION (SDK 1.1.4+)
    char name[96] = {};
};
FsrLibraryInfo DescribeFsrLibrary(const void* module);  // module nullptr = the loaded amd_fidelityfx_dx12.dll

// menus/display_native.cpp (MonitorNativeFromWindows, FullscreenAllResolutions; on by default): a
// monitor's native resolution from Windows' preferred mode instead of its EDID's first timing; the fullscreen list
// without the native-aspect filter. Start-up only.
struct DisplayNativeInfoOut {
    uint8_t* callSite;         // RebuildDisplayMetrics' call to GetMonitorsInfo
    uint8_t* getMonitorsInfo;
    uint8_t* filterJump;       // the fullscreen filter's jnz
};
bool FindDisplayNative(DisplayNativeInfoOut* out);  // locate only (true if either site is found)
bool InstallMonitorNativeFromWindows();
bool InstallFullscreenAllResolutions();
void LogDisplayNativeStats();
// MonitorNativeCache (dmskip 2026-12-10, S-071): MonitorNativeFromWindows' preferred-mode answers kept per display target
// (key: the whole display path + its source / target modes, the target's monitor name record, every monitor device's
// registry values); live 0 = always ask Windows, 1 = keep, lab 2 = ask every time and compare with the kept answer.
struct MonitorNativeCacheStatsOut {
    uint64_t asked, kept, queried, verified, mismatch, hookCalls;
    double queryMs, keyMs, hookMs;
};
void SetMonitorNativeCache(int mode);
bool MonitorNativeCacheStats(MonitorNativeCacheStatsOut* out);
void MonitorNativeCacheTestSetup(void* sizes, void* query, void* info, void* registry);  // self-test: fakes (nullptr = real)
bool MonitorNativeCacheTestPreferred(int32_t x, int32_t y, uint32_t* w, uint32_t* h, const uint8_t* modeList = nullptr,
                                     size_t modeBytes = 0);  // self-test: one look-up
void MonitorNativeCacheTestHook(void* getMonitorsInfo, void* monitors);  // self-test: the redirected call with a fake GetMonitorsInfo
size_t MonitorNativeCacheTestEntries();  // self-test: kept answers
void SampleMonitorRegistry(std::vector<uint8_t>& out);  // menus/monitor_registry.cpp: every monitor device's id + registry values (empty = not all read)
void MonitorRegistryTestSetup(void* classDevs, void* enumInfo, void* openKey, void* destroy, void* deviceId, void* enumValue,
                              void* closeKey, void* openSubKey);  // self-test: fake setupapi/cfgmgr32/advapi32 calls (all nullptr = real)

// SeparableSkinAbove4K (trade-off): separable skin scattering while the render is wider than 4K (skin_separable.cpp).
void SetSeparableSkinAbove4K(bool on);            // once per second from the monitor; live
void LogSeparableSkinAbove4KStats();
void SeparableSkinTestSetup(int32_t* data, const float* percent, const int* windowWidth);  // self-test only: fakes
void** SeparableSkinConsoleManager();             // &GConsoleManager as found from the game's lookups (null: not found)

// display_modes.cpp (DisplayModeCache: the graphics settings page re-reads every monitor's display mode list 8 times)
struct DisplayModeCacheInfoOut {
    void** slot;            // the exe's import slot for USER32!EnumDisplaySettingsW (now the hook)
    uint8_t* edidRef;       // GetMonitorsInfo's reference to L"EDID"
    size_t numSites;        // its EnumDisplaySettingsW calls
    uint8_t* returns[8];    // their return addresses
    void* hook;
    uint64_t reads, fromCopy, fromWindows, modesAnswered;
};
// 1 = installed, 0 = not available (logged), -1 = the import slot is not filled yet (requireBound): call again later.
// Safe at any time (one pointer write).
int ApplyDisplayModeCache(bool requireBound);
void SetDisplayModeCacheEnabled(bool enabled);  // switchable live; off = every read goes to Windows (copies dropped)
void LogDisplayModeCacheStats();
bool DisplayModeCacheInfo(DisplayModeCacheInfoOut* out);
void* DisplayModeCacheTestSetup(void* fakeReal, bool anyCaller);  // self-test only: fake EnumDisplaySettingsW, any caller; returns the hook

// image_resize.cpp (MenuScreenshotFilter: the menu's screenshot goes through a same-size FImageUtils::ImageResize, pixel by pixel)
bool ApplyImageResizeFix(bool beforeGameCode);  // redirects one call (two bytes, atomic when they share a qword)
void SetImageResizeFixEnabled(bool enabled);    // switchable live; off = the game's own loop
void LogImageResizeStats();
bool ImageResizeFixInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook);
// vram_counter.cpp (VramCounterFix): the "Show VRAM" counter's query reads two adapter fields the shipping build
// never updates (0/0); with both 0, filled from the monitor thread's DXGI sample (memory_monitor.cpp)
uint8_t* FindVramQuery(size_t* hits);           // the query, whether or not the fix is on (game_device.cpp reads GDynamicRHI from it)
bool ApplyVramCounterFix(bool beforeGameCode);  // redirects the query's two calls (start-up)
void SetVramCounterFix(bool on);                // live
void LogVramCounterFixStats();
struct VramCounterInfo {
    uint8_t* query;    // the game's query (budget MB, used MB)
    uint8_t* calls[2]; // the overlay's call and GetUsedVRAMMB's exec thunk's call
    uint8_t* stub;
    void* hook;
    uint64_t filled, gameValues, unknown;
};
bool VramCounterFixInfo(VramCounterInfo* out);
void VramCounterFixTestSetup(void* original, bool (*latest)(uint64_t*, uint64_t*));  // self-test
bool LatestGameVram(uint64_t* used, uint64_t* budget);  // memory_monitor.cpp: last DXGI sample (bytes); false = none yet
// memory_monitor.cpp: the last sample's commit room (available commit + page file growth room) and available commit alone
// (bytes); false = no sample yet.
bool LatestCommitRoom(uint64_t* room, uint64_t* available);
// shader_screen.cpp (ShaderScreenAfterDriverChange, game bug): the start-up's Save_Settings check (which decides the
// game's first-launch shader screen) answers "no save" once after the graphics card or driver changed
bool ApplyShaderScreenAfterDriverChange(bool beforeGameCode, const wchar_t* dir);  // start-up only; dir: the DLL's folder
bool ShaderScreenInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook);
void ShaderScreenTestSetup(void* original, bool (*gpu)(char*, size_t), const wchar_t* recordPath);  // self-test
void ShaderScreenPrecompileFinished();  // pso_precompile.cpp: the start-up precompile ended (records a pending card/driver)
int ShaderScreenShownUnrecorded();      // self-test: the "shown N" count this start-up wrote (-1: the record not writable)
// menu_hdr_background.cpp (HdrMenuBackground, TRADE-OFF, off by default): in HDR10 the menu's background
// screenshot holds sRGB-encoded PQ values the UI shows as colour; remapped to sRGB at the same nits
bool ApplyHdrMenuBackground(bool beforeGameCode);  // redirects the handler's one ImageResize call (start-up)
void SetHdrMenuBackground(bool on);                // live
void LogHdrMenuBackgroundStats();
bool HdrMenuBackgroundInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook, void*** manager);
void HdrMenuBackgroundTable(float uiNits, uint8_t (&table)[256]);  // screenshot byte (sRGB-encoded PQ) -> sRGB at the same nits
bool HdrMenuBackgroundShotTable(uint8_t (&table)[256]);  // GpuMenuShot: the table the handler would apply now (false: none)
void HdrMenuBackgroundTestSetup(void* original, const int32_t* hdr, const int32_t* device, const float* uiNits);  // self-test
// (same file) HdrSaveThumbnail (TRADE-OFF, off by default): the save's screenshot callback's pixel copy
// through a wrapper that converts the holder's bytes with the same table in HDR10
bool ApplyHdrSaveThumbnail(bool beforeGameCode);   // redirects the callback's one copy call (start-up)
void SetHdrSaveThumbnail(bool on);                 // live
void LogHdrSaveThumbnailStats();
uint8_t* HdrSaveThumbnailResolve(uint8_t* p);      // the game's copy when p is the stub, else p (SaveThumbnailAsync's check)
bool HdrSaveThumbnailInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook);
void HdrSaveThumbnailTestSetup(void* original);    // self-test: the copy the wrapper calls
void** HdrConsoleManager();                        // &GConsoleManager (menu_hdr_background.cpp's lookup), or null; monitor thread
// UE's ImageResize for equal sizes (2x2 box filter, truncated, alpha 255 if forceOpaque) on 4-byte FColor pixels
void BoxFilter2x2(int32_t w, int32_t h, const uint32_t* src, uint32_t* dst, bool forceOpaque);

// readback_convert.cpp (ScreenshotReadbackConvert: the menu screenshot's readback converts R10G10B10A2 to FColor one pixel at a time)
bool ApplyReadbackConvertFix(bool beforeGameCode);  // redirects the one call in RHIReadSurfaceData (start-up only)
void SetReadbackConvertMode(int mode);              // live: 0 the game's loop, 1 fast, 2 fast + verify
void LogReadbackConvertStats();
bool ReadbackConvertFixInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook);
uint32_t ConvertR10G10B10A2Pixel(uint32_t p);  // FColor::MakeRequantizeFrom1010102 as UE's conversion uses it
void ConvertR10G10B10A2ToColor(uint32_t width, uint32_t height, const uint8_t* in, uint32_t srcPitch, uint32_t* out);

// screenshot_parallel.cpp (ScreenshotParallel: the menu screenshot's copies into fresh 33 MB arrays, one thread each)
bool InstallOsPageCache(bool beforeGameCode, const wchar_t* traceDir, int trace);  // os_page_cache.cpp: the OS thunks' detours (start-up)
void SetOsPageCache(int mode, int capMB, int trimSeconds, bool relief);  // OsPageCache, live (1-second tick): also trims unused blocks
void LogOsPageCacheStats();
struct OsPageCacheStatsOut {
    uint64_t hits, misses, kept, passed, evictCap, evictSize, trimmed, flushed, allocFails, held;
    uint32_t blocks;
};
// self-test: the cache core with fake OS functions
void OsPageCacheTestInit(void* (*osAlloc)(SIZE_T), BOOL (*osFree)(void*), uint64_t (*nowMs)());
void* OsPageCacheTestAlloc(size_t size, bool cachePath);
BOOL OsPageCacheTestFree(void* ptr, size_t size);
void OsPageCacheTestStats(OsPageCacheStatsOut* out);
// OsPageCacheAsyncRelease (os_page_cache.cpp): the cache's releases to Windows from one background thread
void SetOsPageCacheAsyncRelease(int mode);  // live (1-second tick, before SetOsPageCache, which applies it); needs OsPageCache installed
void OsPageCacheAsyncPause();               // a crash is being written: the thread stops, releases are made at once (any thread)
void OsPageCacheMemoryLow(bool low);        // memory_monitor.cpp, every sample: RAM or commit under 2x the relief thresholds
struct OsPageCacheAsyncStatsOut {
    uint64_t queued, released, drained, fullBlocks, fullBytes, busy, paused, drainBusy, maxBlocks, maxBytes, offWait, low, threadUs;
    uint32_t queuedNow;
};
BOOL OsPageCacheTestRelease(void* ptr, size_t bytes);  // self-test: a game thread's release through the queue
void OsPageCacheTestHold(bool hold);                   // self-test: the release thread takes nothing while held
void OsPageCacheTestResume();
bool OsPageCacheTestWaitIdle(uint32_t ms);
void OsPageCacheTestLockQueue(bool lock);
bool OsPageCacheTestAsyncOn();
void OsPageCacheTestAsyncStats(OsPageCacheAsyncStatsOut* out);
struct OsPageCacheInfoOut {
    uint8_t* allocFn;
    uint8_t* freeFn;
    const uint8_t* cacheRet[2];
};
bool OsPageCacheInfo(OsPageCacheInfoOut* out);
// pso_precompile.cpp (PsoPrecompileFast: the start-up PSO precompile at UE's Fast pace outside play)
bool InstallPsoPrecompileFast(bool beforeGameCode);  // SetBatchMode's entry detour (start-up)
void SetPsoPrecompileFast(bool enabled);             // live (the game thread's timer applies it at its next check)
// Rule R1 (user decision 2026-11-11, GitHub issue 51): the faster pace only while TaskWaitDeadlockGuard is installed and on
// (its mode 1); without it (the OBSE64 route, TaskWaitDeadlockGuard=0 or unavailable, mode 0 or 2) the game's own pace.
bool PsoPaceInstall(bool keyOn, int taskWaitGuardMode);  // start-up: detour SetBatchMode at all (key on, guard installed: mode >= 0)
bool PsoPaceAllowed(bool keyOn, int taskWaitGuardMode);  // the faster pace now (key on, guard in mode 1)
void ApplyPsoPrecompileFast(bool keyOn, int taskWaitGuardMode);  // live: SetPsoPrecompileFast(PsoPaceAllowed(..)), a log line
                                                                 // when the guard's mode turns the faster pace off or on again
void SetPsoPrecompileFastInGameMenus(bool enabled);  // live: Fast also in menus after play started (default: the game's pace)
void SetPsoPrecompileScreenHold(bool on);  // ShaderScreenAfterDriverChange: UE's Fast, no cold guard, until the main menu
bool PsoPrecompileScreenHold();
void LogPsoPrecompileStats();
struct PsoPrecompileInfoOut {
    uint8_t* setBatchMode;
    uint8_t* trampoline;
    void** singleton;          // static FShaderPipelineCache*
    uint32_t flagOffset;       // bHasShaderPipelineTask
    uint32_t* batchSize;
    float* batchTime;
    void* hook;
    void* timerProc;
    int requested, applied, inPlay;
    bool timerRunning;
    uint64_t switchesFast, handBacks, replaced, fastMs, doneMs;
    bool bounded;              // the faster pace runs with the bounded render-thread budget (not UE's Fast values)
    bool cold;                 // this precompile was found slow (cold driver cache): the game's own pace until it ends
    int64_t* active;           // TotalActiveTasks (null: not found)
    const char* coldWhy;       // which cold-cache guard tripped ("" while none)
    int driverThreads;         // the driver's compile threads held now (monitor thread)
    int driverSearches;        // searches for them in this precompile
    bool driverGaveUp;         // none found in three searches: no driver-thread guard for this precompile
    double driverSearchMs;     // the last search's duration
};
bool PsoPrecompileInfo(PsoPrecompileInfoOut* out);
void PsoPrecompileTestOriginal(void* fakeSetBatchMode);  // self-test: a fake instead of the game's SetBatchMode, state reset
void PsoPrecompileTestPlayMs(uint32_t ms);  // self-test: how long play must be seen before "play has started" (default 3000)
void PsoPrecompileTestTiming(uint32_t fastMaxMs, uint32_t driverRetryMs);  // self-test: the 60 s limit, the 10 s search interval
void SetPsoPrecompileFastBudget(float ms, int coldQueue);  // live: render-thread ms per frame at the faster pace; the queue that
                                                           // means a cold driver cache (0: no cold-cache guard at all)
void PsoPrecompileTestStatics(uint32_t* batchSize, float* batchTime, int64_t* active);  // self-test: fakes for the statics
void PsoPrecompileWatchDriver();               // monitor thread, once a second: the driver's compile threads (cold-cache guard)
void PsoPrecompileTestDriverBusy(double cores);  // self-test: one second's reading of the driver's compile threads
int PsoPrecompileTestOwnThreads(uint32_t* mainThread);  // self-test: this process's threads (NtQuerySystemInformation) and the first one
// anim_teardown.cpp (AnimTeardownParallel, lab prototype: dying NPC animation data's interpolators on helper threads; off by default)
bool FindAnimTeardownParallel();                         // locate and verify everything (no patching)
bool InstallAnimTeardownParallel(bool beforeGameCode);   // start-up only (three calls redirected)
void SetAnimTeardownParallel(int mode);                  // live: 0 off, 1 on
void LogAnimTeardownParallelStats();
struct AnimTeardownTest {  // self-test: fakes instead of the game's functions and classes
    void* iterator; void* free; void* blockDtor; void* animData; uintptr_t vt[8]; uint8_t* keyTable; uint8_t* empty;
};
bool AnimTeardownParallelTestSetup(const AnimTeardownTest& t, int helpers);
void AnimTeardownParallelTestIter(void* arr, uint64_t size, uint64_t count, void* dtor);  // the patched calls, as stubs
void AnimTeardownParallelTestFree(void* p, uint64_t size);
uint64_t AnimTeardownParallelTestAnimData(uint64_t ad);
struct AnimTeardownCounts { uint64_t actors, arrays, blocks, byHelper, byOwner, fallback, inlined; };
AnimTeardownCounts AnimTeardownParallelTestCounts();
bool AnimTeardownParallelTestKeyTables(uint8_t* table);  // KeyTablesOk on a given 18-slot table (after Find)
// cell_buffer.cpp (CellBufferPacedEvict CellBufferPacedEvict, lab prototype): spare exterior cell buffer slots, overflow evicted one
// cell per OT frame after a crossing
bool FindCellBufferPacedEvict();                          // locate and verify everything (no patching)
bool InstallCellBufferPacedEvict(bool beforeGameCode);   // start-up only (before the TES constructor; last: chains detours)
void SetCellBufferPacedEvict(int mode);                  // live: 0 crossing-frame teardown (as the game), 1 paced
void SetCellBufferEvictDelay(int ms);                    // CellBufferEvictDelayMs (live): the paced drain starts ms after a crossing
uint64_t CellBufferEvictDelayFrames();                   // OT frames a drain waited for that delay
void LogCellBufferPacedEvictStats();
// npcs/cell_evict_split.cpp (CellEvictSplit, flightrest / evfix 2026-11-13; public 1.5.0): a paced unload's actors' 3D first
struct GameModule;
bool CellEvictSplitFind(const GameModule& game, uint32_t out[4]);  // self-test: 3D removal, lock, unlock, player (RVAs)
bool CellEvictSplitFindGates(const GameModule& game, uint32_t out[3]);  // self-test (rev96f B1): arrow count, ProcessLists, MagicHitEffect RTTI
bool InstallCellEvictSplit();                          // start-up (pattern only, no code written); false: the key stays off
void SetCellEvictSplit(int perStep);                   // live: actors cleared per OT frame (0-8), 0 = off; 0 when not found
bool CellEvictSplitStep(uint8_t* cell);                // OT, cell_buffer.cpp's paced Trim: true = a step ran, the cell stays
bool CellEvictSplitTookFrame();                        // OT, cell_buffer.cpp: a step ran in this OT frame (clears it)
void CellEvictSplitForget();                           // OT, cell_buffer.cpp (fix102 N1): a non-paced Trim ran (budget reset)
// self-test (fix102, rev102b M1): fake lock / unlock / player / arrow count / ProcessLists / MagicHitEffect RTTI so that
// CellEvictSplitStep's decision runs on fake objects; nullptr restores the found (or not found) state
struct CellEvictSplitFakes {
    void (*lock)(void* lockObj, void* cell);
    void (*unlock)(void* lockObj, void* cell);
    void* lockObj;
    void** player;
    const volatile int32_t* arrows;
    uint8_t* const* processLists;
    const uint8_t* hitRtti;
};
void CellEvictSplitTestFakes(const CellEvictSplitFakes* f);
void CellEvictSplitTestCounts(uint64_t out[8]);  // self-test: steps, cleared, arrow skips, hit excluded, limit, empty, fallbacks, faults (zeroed)
void LogCellEvictSplitStats();
// settings/hdr_menu.cpp (HdrMenuRows, off by default): an HDR section on the game's PC Graphics page
// (a new settings table and category row, in memory; game thread): HDR, peak, paper white, black floor, mid-tone
struct HdrMenuInfoOut {
    uint8_t* fromString;   // FText::FromString(const FString&)
    uint8_t* fnameCtor;    // FName(const TCHAR*, EFindName)
    uint8_t* malloc;       // FMemory::Malloc
    uint8_t* free;         // FMemory::Free (checked: the same GMalloc)
    uint8_t* gmalloc;
    uint8_t* objectArray;  // GUObjectArray
    uint8_t* setter;       // Altar's command setter (the HDR variables synced to the shown state once)
    uint8_t* addOrUpdate;  // UAltarGameUserSetting::AddOrUpdateSettingsToSave
    uint8_t* saveWriter;   // the settings save's writer (Save_Settings slot)
    const uint8_t* saveSlot;  // its slot name FString
    uint8_t* spawnObject;  // UGameplayStatics::SpawnObject (NewObject for the HDR section's table)
};
bool FindHdrMenu(HdrMenuInfoOut* out);   // locate only; false = unavailable (logged)
bool InstallHdrMenu(bool hdrRows, bool rayReconstruction, bool hudAspect, bool beforeGameCode);  // start-up, the parts that are on (needs NpcCreationPacing's frame hook)
uint8_t* FindProcessEvent();                       // HudAspectRow: UObject::ProcessEvent by its prologue, or null
uint8_t* FindFNameCtor();                          // FName(const TCHAR*, EFindName) by its pattern, or null (StuckEffectLookFix)
void MenuLoadKeepFrame();                          // MenuLoadPreload (dlgedge): game thread, once per frame (NpcCreationPacing's frame hook)
void SetMenuLoadPreload(int on);                   // MenuLoadPreload: live
bool MenuLoadPreloadLocate(const GameModule& game, uint8_t** fn, uint8_t** freeFn);
int MenuLoadPreloadTestSteps();  // self-test (review S3-10): the step machine with fakes; 0 = all checks passed  // self-test / install: the input-context function
std::wstring GameUserFolder();                     // the game's own "...\Documents\My Games\Oblivion Remastered\" (via local AppData), or empty
bool HudAspectIntRegistrationFound();              // HudAspectRow: the console manager's int registration as expected (self-test)
float HudPadding(float w, float h, float scale, float aspect);  // HudAspectRow: Slate padding per side for a centred box (-1: no viewport)
constexpr float kHdrBlackFloorMin = -8.f, kHdrBlackFloorMax = -1.f;  // HdrMenuRows: Black Floor's range (log10 nits, whole steps)
bool HdrBlackFloorFromSaved(double saved, float* out);  // a saved Black Floor in range, rounded to a whole step; false outside it
bool RrLockInfo(uint8_t** call, uint8_t** original, uint8_t** stub, void** hook);  // self-test: the upscaler lock's lookup call (installs it)
void RrLockTestSetup(void* original);    // self-test: the lookup the wrapper calls
void HdrMenuFrameEnd();                  // game thread, once per frame (NpcCreationPacing's frame hook)
void HdrMenuMonitorTick();               // monitor thread, every second (its first tick reads Save_Settings.sav)
// render/hdr_gamma.cpp (HdrGamma22, TRADE-OFF, off by default): the HDR tone curve's darks re-decoded as
// gamma 2.2 (an SDR monitor's) instead of sRGB, by refitting the curve's spline in its parameter block (no code patched)
struct HdrGammaInfoOut {
    uint8_t* getter;   // the tone-curve block's getter (every pass copies the block through it)
    uint8_t* block;    // the block (20 floats, .data)
    uint8_t* builder;  // the tone-scale parameter build (its 4.8 / 1.55 mid-point stores)
};
bool FindHdrGamma(HdrGammaInfoOut* out);  // locate only
bool InstallHdrGamma();                   // start-up (needs NpcCreationPacing's frame hook); nothing written while off
void SetHdrGamma22(bool on, int whiteX10);  // monitor thread (live); W = whiteX10 / 10 x the Mid-Tone
void HdrGammaFrameEnd();                  // game thread, once per frame (NpcCreationPacing's frame hook)
void HdrGammaMonitorTick();               // monitor thread, every second: fits a pending curve
void LogHdrGammaStats();
bool HdrGammaSelfFit(const float* block, double factor, double* worst, float* out);  // self-test: the fit on a recorded block
double HdrGammaEval(const float* block, double x);  // self-test: the curve's output (nits) at input x

bool BuildCellBufferClampStub(uint8_t* mem, const void* grids, const void* bound, const void* back);  // mem: 2 pages
struct CellBufferInfoOut {
    uint8_t *clamp, *grids, *bound, *insert, *teardown, *dataHandler, *grid, *site1Ret, *site2Ret, *tesSlot, *flagsSlot,
        *writeSetting;
};
bool CellBufferTestInfo(CellBufferInfoOut* out);
struct CellBufferTest {
    void* grid;      // uint64_t(tes, pos, flag, r9): returns the shift flag
    void* teardown;  // uint64_t(dataHandler, cell)
    uint64_t* dataHandler;
    uint32_t* bound;
    volatile uint32_t* base;
    volatile uint32_t* cap;
    volatile uint8_t* done;
    uint64_t* flagsSlot;
    void* site1Ret;
    void* site2Ret;
};
void CellBufferTestSetup(const CellBufferTest& t);
uint64_t CellBufferTestGridHook(const void* caller, uint64_t tes, uint64_t pos, uint64_t flag);
struct CellBufferCounts { uint64_t trimmed, paced, immediate, blocked, crossings, maxOverflow, crossTail, insertTorn; };
CellBufferCounts CellBufferTestCounts();
bool ApplyScreenshotParallelFix(bool beforeGameCode);  // patches the copy calls, the readback row loop, the zero fill (start-up)
void SetScreenshotParallel(int mode);                  // live: 0 the game's way, 1 helpers + zero fill skipped
bool ScreenshotParallelOn();
void LogScreenshotParallelStats();
// string_table_memo.cpp (StringTableMemo, ftextmemo 2026-11-25): FStringTableEngineBridge::GetAssetReference's answers kept
uint8_t* StringTableMemoFind(const GameModule& game);  // the function by its byte pattern (nullptr unless found once)
bool InstallStringTableMemo(bool beforeGameCode);      // its entry detour (start-up; an aligned 5-byte jump, also safe late)
void SetStringTableMemo(int mode);                     // live: 0 off, 1 on (lab 2 verify)
void LogStringTableMemoStats();
int StringTableMemoTestLogic();                        // self-test: table + hook with a fake GetAssetReference; 0 = pass
// item_sort_memo.cpp (ItemSortMemo, oldmenufix 2026-12-11, S-051): the container item list sort's condition answers kept per entry
struct ItemSortMemoSites {
    uint8_t* function = nullptr;    // Update_Container_Menu_Item_List_Handler (the old engine's container list build)
    uint8_t* begin = nullptr;       // its call before the first entry (memory emptied)
    uint8_t* healthNew = nullptr;   // the insertion scan's condition call for the new item
    uint8_t* healthList = nullptr;  // ... for the list item
    uint8_t* end = nullptr;         // its call after the clean-up (memory emptied)
    uint8_t* health = nullptr;      // the condition function both calls reach
    uint8_t* beginTarget = nullptr;
    uint8_t* endTarget = nullptr;
};
bool ItemSortMemoFind(const GameModule& game, ItemSortMemoSites* out);  // all by byte pattern, in one function (false otherwise)
bool InstallItemSortMemo(bool beforeGameCode);  // the shared window + two call sites to a thunk (start-up only; late: refused)
void SetItemSortMemo(int mode);      // live (next list build): 0 off, 1 on (lab 2 verify)
void LogItemSortMemoStats();
int ItemSortMemoTestLogic();         // self-test: memory + hooks with a fake condition function; 0 = pass
void ItemSortMemoBuildBegins(DWORD tid);  // container_list_window.cpp's begin / end, on the build's thread
void ItemSortMemoBuildEnds();
// container_list_window.cpp (tilefastbuild 2026-12-11, S-051): the container list build's begin / end calls, shared by
// ItemSortMemo and ItemTileFast (written once; a nested build or a skipped end closes the window: both keys stock)
struct ContainerListWindowSites {
    uint8_t* function = nullptr;     // Update_Container_Menu_Item_List_Handler (exe+0x675C060 in build 19115871)
    uint8_t* begin = nullptr;        // its call of exe+0x6778B00 (exe+0x675C133)
    uint8_t* end = nullptr;          // its call of exe+0x6759970 (exe+0x675D20E)
    uint8_t* beginTarget = nullptr;
    uint8_t* endTarget = nullptr;
};
bool ContainerListWindowFind(const GameModule& game, ContainerListWindowSites* out);
bool InstallContainerListWindow(bool beforeGameCode);  // once (the second key gets the first one's result); late: refused
bool ContainerListWindowInstalled();
uint64_t ContainerListWindowsClosedEarly();
int ContainerListWindowTestLogic();  // self-test: the nesting policy with fakes; 0 = pass
// item_tile_fast.cpp (ItemTileFast, tilefastbuild 2026-12-11, S-051): the list build's re-use walk skipped when the list
// starts empty (L9) and the scroll-bar name search remembered inside one build (L2b)
struct ItemTileFastSites {
    uint8_t* listBuild = nullptr;  // the container list build (the window's function)
    uint8_t* count = nullptr;      // the stale-marking loop's call of has-trait 0xFB8 (exe+0x675C642), one per child at the start
    uint8_t* hasTrait = nullptr;   // exe+0x66F27F0
    uint8_t* marker = nullptr;     // the stale mark constant (-99.0f) the walk compares 0xFAA with
    uint8_t* walk = nullptr;       // the re-use walk's `mov r12,[rax+70h]; test r12,r12` (exe+0x675C85F, 7 bytes)
    uint8_t* create = nullptr;     // the new-tile call (exe+0x675C94E)
    uint8_t* tileMaker = nullptr;  // exe+0x675A2F0
    uint8_t* inst = nullptr;       // its item template call (exe+0x675A41E)
    uint8_t* instFn = nullptr;     // exe+0x66F9590
    uint8_t* dfs = nullptr;        // the name look-up's search call (exe+0x66F255A)
    uint8_t* dfsFn = nullptr;      // exe+0x66F5550
    uint8_t* lookup = nullptr;     // exe+0x66F2470
};
bool ItemTileFastFind(const GameModule& game, ItemTileFastSites* out);  // all by byte pattern, cross-checked (false otherwise)
bool InstallItemTileFast(bool beforeGameCode);  // the shared window + four sites (start-up only; late: refused)
void SetItemTileFast(int mode);       // live (next list build): 0 off, 1 on (lab 2 verify)
void LogItemTileFastStats();
void ItemTileFastBuildBegins(DWORD tid);
void ItemTileFastBuildEnds();
int ItemTileFastTestLogic();          // self-test: a fake tile tree, every look-up against the game's search re-written; 0 = pass
int ItemTileFastTestThunks();         // self-test: the two machine-code thunks run on real memory; 0 = pass
// map_icon_build_once.cpp (MapIconBuildOnce, mapbuild4 2026-12-13, S-051): the old engine's world-map marker build runs three
// times in one map open; builds 2 and 3 keep build 1's marker tiles (teardown skipped, template calls answered from build 1)
struct MapIconBuildOnceSites {
    uint8_t* ui = nullptr;         // the old interface update (exe+0x65D74D0): entry detour (7 bytes) = the window
    uint8_t* show = nullptr;       // its open block: the map's on-show refresh call (exe+0x65D95BD -> exe+0x66FB900)
    uint8_t* page2 = nullptr;      // Set_Map_Page calls (exe+0x65D96F8 / exe+0x65D9704 -> exe+0x6563550)
    uint8_t* page4 = nullptr;
    uint8_t* all = nullptr;        // "update all player pages" (exe+0x65D9779 -> exe+0x656C200)
    uint8_t* showFn = nullptr;
    uint8_t* pageFn = nullptr;
    uint8_t* allFn = nullptr;
    bool allBehind = false;        // PauseOpenPageFirst already holds that call (allFn = what it reaches): it calls our hook
    uint8_t* build = nullptr;      // the marker build exe+0x6565BC0
    uint8_t* buildPage = nullptr;  // its call in Set_Map_Page (exe+0x6563690)
    uint8_t* buildCur = nullptr;   // its call in Update_Current_Page (exe+0x65638A0)
    uint8_t* tear = nullptr;       // the teardown's `mov rbx,[rax+68h]; test rbx,rbx` (exe+0x65661C3, 7 bytes)
    uint8_t* resume = nullptr;     // past the teardown's list clear (exe+0x65661FE)
    uint8_t* inst[4] = {};         // the four map_world_icon template calls (exe+0x6566271, 0x65669FD, 0x6566D02, 0x65673D1)
    uint8_t* instFn = nullptr;     // exe+0x66F9590
    uint8_t* post = nullptr;       // the icon list's post call (exe+0x6567A37)
    uint8_t* postFn = nullptr;     // exe+0x655B3B0
    // phase b, the fourth build (mapfourth 2026-12-14): found when all of these are (else only the block's builds take part)
    bool fourth = false;
    const char* fourthWhy = nullptr;  // why not found (log line)
    uint8_t* upd = nullptr;        // the page update exe+0x65633B0 (VMapMenuHandlers::UpdatePage's callee)
    uint8_t* updBuild = nullptr;   // its call of the marker build (exe+0x65634ED)
    uint8_t* setF = nullptr;       // the float trait setter exe+0x66F55C0 (entry detour, 6 bytes)
    uint8_t* setS = nullptr;       // the string trait setter exe+0x66F5630 (entry detour, 6 bytes)
    uint8_t* buildEnd = nullptr;   // the build's .pdata end (its own trait writes' return addresses)
};
bool MapIconBuildOnceFind(const GameModule& game, MapIconBuildOnceSites* out);  // all by byte pattern, cross-checked
bool InstallMapIconBuildOnce(bool beforeGameCode);  // thirteen sites + four for the fourth build (start-up only; late: refused)
void SetMapIconBuildOnce(int mode);   // live (next interface update): 0 off, 1 on (lab 2 verify, lab 3 block builds only)
void SetMapTileCarry(int mode);       // MapTileCarry (tilecarry): live, 0 off, 1 on (lab 2 verify); no effect without the fourth build
int MapTileCarryTestLogic();          // self-test: MapTileCarry's carried re-use and refusals with the same fakes; 0 = pass
void LogMapIconBuildOnceStats();
int MapIconBuildOnceTestLogic();      // self-test: a fake menu and build through the hooks; 0 = pass
int MapIconBuildOnceTestThunk();      // self-test: the teardown thunk on real memory; 0 = pass
// map_open_split.cpp (MapOpenSplit, mapopensplit 2026-12-14, S-051 D5): the map open's marker attach (the shell show's UI
// context push) held to the next frame's start, the session ended at the open command, the shell's fades held one frame
struct MapIconWork {  // map icon lists built so far by MapPopupSpread's hooks (counts and time), and lists that reused their icons
    uint64_t lists = 0, entries = 0, us = 0, reused = 0;
};
struct MapIconCarry {  // MapOpenSplitIcons: what happened to the lists that waited for the replay
    int waiting = 0;             // lists still waiting when the replay began
    int readers = 0;             // calls let through without building (their answer does not depend on the icons)
    int early = 0, earlyWhy = 0;  // lists built before the replay, and the first reason
    int gone = 0;                // lists whose map widget was gone
};
struct MapOpenSplitSites {
    uint8_t* exec = nullptr;       // the handler-call command's Execute exe+0x4590DA0
    void** execSlot = nullptr;     // ... its vtable slot (exe+0x8613408)
    uint8_t* handler = nullptr;    // the map open handler exe+0x4734F00
    uint8_t* show = nullptr;       // the shell show it calls exe+0x470F320
    uint8_t* siteCall = nullptr;   // the push's call in it exe+0x470F4B8 (the held call; return address +5)
    uint8_t* push = nullptr;       // the UI context push exe+0x45B46C0 (entry detour, 6 bytes)
    uint8_t* pop = nullptr;        // the UI context pop exe+0x45B8950 (entry detour, 5 bytes)
    uint8_t* menuMode = nullptr;   // menu mode exe+0x48CE8E0
    uint8_t* set[3] = {};          // HUD / reticle IsMenuMode, menu visibility setters (entry detours, 10 bytes)
    uint32_t setOff[3] = {};       // ... their byte fields (+0x151 / +0x129 / +0x112)
    uint8_t* tick = nullptr;       // UUMGSequencePlayer::Tick exe+0x2B559E0 (entry detour, 6 bytes)
    uint32_t tickComp = 0, tickFlags = 0, tickStatus = 0;  // BlockedDeltaTimeCompensation, the flag byte, PlayerStatus
};
const char* MapOpenSplitFindSites(const GameModule& game, MapOpenSplitSites* out);  // nullptr = all found; else what not
bool InstallMapOpenSplit(bool beforeGameCode, bool pacingHooked);  // start-up only; needs NpcCreationPacing
void SetMapOpenSplit(int mode, int marginMs);  // live: 0 off, 1 on (lab 2 every eligible open, lab 3 verify)
void SetMapOpenSplitIcons(int on);             // MapOpenSplitIcons: live 0 / 1 (needs MapOpenSplit and MapPopupSpread with 1)
void LogMapOpenSplitStats();
void MapOpenSplitFrameEdge();      // npc_pacing.cpp: MaxTickRateHook's entry, game thread (frame bookkeeping)
void MapOpenSplitEdgeReplay(uint64_t movedUs = 0, uint64_t picturesUs = 0);  // npc_pacing.cpp: MaxTickRateHook, after LedgerSleepBegin, before the cap's wait (the
                                                   // replay; movedUs: the menu character's refresh that ran right before it)
const void* NpcPacingRunHookCode();   // npc_pacing.cpp: RunSessionHook (MapOpenSplit self-test: its call lines)
const void* NpcPacingFrameRunCode();  // npc_pacing.cpp: FrameRun
bool NpcPacingCapHooked();            // npc_pacing.cpp: the frame-rate cap hook (MaxTickRateHook) is installed
void MapOpenSplitFrameStart();     // npc_pacing.cpp: FrameRun's start (fallback replay)
void MapOpenSplitBeforeSession();  // npc_pacing.cpp: another pairing session runs on the game thread (replay first)
struct MapOpenSplitTestFakes {
    void* handler;                 // the value [cmd+18h] must hold
    void *exec, *push, *pop, *set[3], *tick;  // the "originals"
    uint32_t setOff[3], tickComp, tickFlags, tickStatus;
    int identity, input;           // -1 real; identity 0/1 = refuse / pass; input = keys held
    int (*frameClock)(uint64_t* elapsed);
};
struct MapOpenSplitTestState {
    bool held, disarmed;
    uint64_t fadeFrame;
    int fadeHeld, lastPoint;
    uint64_t opens;
    uint64_t iconsF1, iconsReplay;  // MapOpenSplitIcons: markers built in frame 1 / in the replay (the last held open)
    int iconsEarly;
};
void MapOpenSplitTestSetup(const MapOpenSplitTestFakes& f);  // self-test: fakes instead of the game (installed state)
void MapOpenSplitTestSetIdentity(int identity, int input);
void* MapOpenSplitTestHook(int which);  // 0 Execute, 1 push, 2 pop, 3-5 setters, 6 tick
MapOpenSplitTestState MapOpenSplitTestRead();
struct MapOpenSplitPrediction {
    uint64_t f1, f2, f3, f4, stock;  // the split's frames 1-4 and the stock open frame, us
};
MapOpenSplitPrediction MapOpenSplitTestPredict(uint64_t t1, bool afterLoad);
bool MapOpenSplitTestWorth(const MapOpenSplitPrediction& p, uint64_t marginUs, int fg);  // the arm rule on a prediction
uint64_t MapOpenSplitTestIconUsLoad(int need, int have, bool local);  // frame 2's icon estimate of a first open after a load (markers ready)
bool MapOpenSplitTestCounts(const MapOpenSplitPrediction& p, uint64_t marginUs, int fg);  // self-test: the refusal counts toward forgetting (review S2-3)
bool MapOpenSplitTestPrint(uint64_t shell, uint64_t page, uint64_t map);                 // the allow-list
uint64_t MapOpenSplitTestStockMapPrint();
void MapOpenSplitTestMoved(uint64_t* replayUs, uint64_t* movedUs);  // the last open's replay time and the character refresh in it
void MapOpenSplitTestMovedSample(uint64_t us);
void MapOpenSplitTestFg(int fg);  // what FrameGenState() is taken to say (-2 = ask it)
int MapOpenSplitTestWhy();        // the last open's refusal (0 = split)
void MapOpenSplitTestSample(bool split, uint64_t rest, uint64_t push, uint64_t icons);  // one measured kept open, us
void MapOpenSplitTestRefused(bool byPrediction);
void MapOpenSplitTestRefusedLoad(bool byPrediction);                    // the same for the first opens after a loading screen
void MapOpenSplitTestAfterLoad(int ready, int need, int have);          // the next open is the first after a load; ready -1 = ask MapIconsReady
void MapOpenSplitTestShown(int shown, bool local);                      // the map page the next first open shows (-2 = read it); local: its need is the local list's
const char* MapOpenSplitTestNotReady();                                 // the last open: why its markers were not ready (nullptr = ready)
void MapOpenSplitTestSampleLoad(uint64_t rest, uint64_t push, uint64_t icons, uint64_t b2);
// self-test: an entry detour built by the key's own builder on test memory (fn: the function, steal: whole instructions);
// returns the trampoline or nullptr
void* MapOpenSplitTestDetour(uint8_t* fn, size_t steal, void* hook, uint8_t* mem);
void MapOpenSplitTestOff();
// render/capture_shadow_pool.cpp (CaptureShadowPoolKeep, maplocal 2026-12-15, S-051)
struct CaptureShadowPoolSites {
    uint8_t* call = nullptr;        // the deferred renderer's call of the shadow map set-up (exe+0x1D5C07E)
    uint8_t* initialize = nullptr;  // ... its target, FVirtualShadowMapArray::Initialize (exe+0x242FB10)
    uint32_t field = 0;             // the cache manager's page texture (0xB0)
};
const char* CaptureShadowPoolFind(const GameModule& game, CaptureShadowPoolSites* out);  // nullptr = all found
bool InstallCaptureShadowPool(bool beforeGameCode);
void SetCaptureShadowPool(int mode);
void CaptureShadowPoolFrameEnd();  // GT, NpcCreationPacing's frame end: a texture no world view came back for
void LogCaptureShadowPoolStats();
int CaptureShadowPoolTestLogic();  // self-test: the wrapper on a fake texture pool; 0 = all passed
bool SceneCaptureFlagOffset(const GameModule& game, uint32_t* out);  // FSceneView::bIsSceneCapture's place in a view, from the same call
// render/gpu_waste_skip.cpp (S-046): SkyCaptureSpread, LandscapeRtRefitSkip, EngineAsyncComputeOff
void SetGpuWasteSkip(int skyCaptureSpread, int landscapeRtRefitSkip, int engineAsyncComputeOff);  // monitor thread, every second
void GpuWasteSkipFrame();                  // game thread, every frame (NpcCreationPacing's cap hook): the console variables
void LogGpuWasteSkipStats();
int GpuWasteSkipNamesInGame();             // self-test: 5
bool HeldCvarNameInGame(const wchar_t* name);  // self-test: a console variable's name is in the exe, once
bool GpuWasteSkipFindLumenRt(const GameModule& game, uint32_t out[4]);
void GpuWasteSkipTestSetup(void* const vars[5], bool (*enabled)(void*), const uint8_t* rt3);
void GpuWasteSkipTestKeys(int sky, int ground, int async, bool ready);
void GpuWasteSkipTestFrame();
// framegen/fg_copy_skip.cpp (FgCopySkip, S-046): hooks from the start, the key live
bool InstallFgCopySkip(bool beforeGameCode);
void SetFgCopySkip(bool on);               // monitor thread, every second
void LogFgCopySkipStats();
const char* FgCopySkipFind(const GameModule& game, uint32_t rva[4]);  // self-test: nullptr = found
const char* FgCopySkipTestRun();           // self-test: nullptr = pass
const char* FgCopySkipTestInstall();
// render/nanite_readback_trim.cpp (NaniteReadbackTrim, S-046): hooks from the start, the key live
struct NaniteReadbackSums {                // since the start
    uint64_t lists = 0, requests = 0, copies = 0, wholeCopies = 0, entries = 0, cut = 0, leftOut = 0;  // entries: copied
    uint32_t next = 0;                     // entries of the next copy
    bool tableFull = false;                // more staging buffers than known: those stay whole
};
bool InstallNaniteReadbackTrim(bool beforeGameCode);
void SetNaniteReadbackTrim(int trim);      // monitor thread, every second
void NaniteReadbackTrimSums(NaniteReadbackSums* out);
void LogNaniteReadbackTrimStats();
const char* NaniteReadbackTrimFind(const GameModule& game, uint32_t rva[3]);  // self-test: nullptr = found
const char* NaniteReadbackTrimTestRun();
const char* NaniteReadbackTrimTestInstall();
// render/water_ray_sort.cpp (WaterRaySortGroups, S-046): hooks from the start, the key live
bool InstallWaterRaySort(bool beforeGameCode);
void SetWaterRaySort(bool on);             // monitor thread, every second
void LogWaterRaySortStats();
const char* WaterRaySortFind(const GameModule& game, uint32_t rva[3]);  // self-test: nullptr = found
const char* WaterRaySortTestRun();         // self-test: nullptr = pass
const char* WaterRaySortTestInstall();
// render/ray_hit_cloud_shade.cpp (RayHitCloudShade, S-153 / S-157): hooks from the start, the key live
bool InstallRayHitCloudShade(bool beforeGameCode);
void SetRayHitCloudShade(bool on);         // monitor thread, every second
void LogRayHitCloudShadeStats();
const char* RayHitCloudShadeFind(const GameModule& game, uint32_t rva[10]);  // self-test: nullptr = found
const char* RayHitCloudShadeTestNumbers(); // self-test: nullptr = pass
const char* RayHitCloudShadeTestRun();
const char* RayHitCloudShadeTestInstall();
enum class RayLightListUser;               // render/ray_light_list.h
struct RayLightList;
const char* RayHitCloudShadeTestBeside(bool (*install)(), RayLightListUser user, void (*fn)(const RayLightList&));  // self-test: the real key with another one on the same hook
const char* RayHitCloudShadeTestWith(void (*other)(const RayLightList&));  // self-test: both change one list
// render/ray_hit_sun_reach.cpp (RayHitSunReach, S-153 / S-157): shares the light list's hook (render/ray_light_list.cpp) with RayHitCloudShade
bool InstallRayHitSunReach(bool beforeGameCode);
void SetRayHitSunReach(int km);            // monitor thread, every second (SetWaterFar); 0 = the game's 1 km
void LogRayHitSunReachStats();
const char* RayHitSunReachFind(const GameModule& game, uint32_t rva[2]);  // self-test: nullptr = found
const char* RayHitSunReachTestNumbers();   // self-test: nullptr = pass
const char* RayHitSunReachTestRun();
const char* RayHitSunReachTestInstall();
// render/rt_dead_trim.cpp (RtDeadInstanceTrim, S-046): hooks from the start, the key live
bool InstallRtDeadTrim(bool beforeGameCode);
void SetRtDeadTrim(int key);               // monitor thread, every second
void LogRtDeadTrimStats();
const char* RtDeadTrimFind(const GameModule& game, uint32_t rva[3]);
const char* RtDeadTrimTestRun();
const char* RtDeadTrimTestInstall();
// render/light_shaft_skip.cpp (LightShaftZeroSkip, S-046): hooks from the start, the key live
bool InstallLightShaftSkip(bool beforeGameCode);
void SetLightShaftSkip(int key);           // monitor thread, every second
void LogLightShaftSkipStats();
const char* LightShaftSkipFind(const GameModule& game, uint32_t rva[4]);
const char* LightShaftSkipTestRun();
const char* LightShaftSkipTestInstall();
// render/deep_water_bed.cpp (DeepWaterBedSkip, S-046): a black sheet under the water of deep lakes and rivers, so that the bottom is not drawn
void SetDeepWaterBed(int key);             // monitor thread, every second: installed at the first call with the key on, then live
void DeepWaterBedFrameEnd();               // game thread, every frame (NpcCreationPacing's cap hook)
void LogDeepWaterBedStats();
uint8_t* DeepWaterBedFind(const GameModule& game, uint8_t** chain);  // UWorld::SendAllEndOfFrameUpdates, or null
struct DeepWaterBedTestEnv {               // self-test: the engine's side, faked
    void* fname;
    void (*processEvent)(void*, void*, void*);
    uint8_t* objects;
    const void* (*resolve)(const void*);
    void (*free)(void*);
    void (*load)(const wchar_t*);
    void* (*player)();
    bool (*gameThread)();
    int (*loading)();
    uint64_t (*ms)();
    bool (*water)();
    const volatile uint64_t* frame;
};
struct DeepWaterBedTestInfo {
    int bodies = 0, covers = 0, shown = 0;
    bool failed = false, fault = false;
};
void DeepWaterBedTestSetup(const DeepWaterBedTestEnv* t);  // null: everything back to the start
void DeepWaterBedTestKey(int key);
void DeepWaterBedTestDraw(void* world);
bool DeepWaterBedTestState(DeepWaterBedTestInfo* out);     // true = the engine's names resolved
int DeepWaterBedTestBody(const void* comp, double* depth, bool* shown);
double DeepWaterBedTestDepth(double length, double wave);
int DeepWaterBedNamesMissing(const GameModule& game, char* first, size_t size);  // self-test: names that are not in the exe
// render/ground_refit.cpp (LandscapeRtRefitSkip): which nearest ground sections need a refit for ray tracing
struct GroundRefitSites {
    uint8_t* call = nullptr;       // GetDynamicRayTracingInstances' call of GetSectionLODValue (exe+0x275C4D1)
    uint8_t* level = nullptr;      // GetSectionLODValue (exe+0x275F0A0)
    const int32_t* everyFrame = nullptr;  // r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame (exe+0x9223A68)
    const float* threshold = nullptr;     // ...FractionalLODUpdateThreshold (exe+0x9223A6C)
    const int32_t* detect = nullptr;      // ...DetectTextureStreaming (exe+0x8DDBC64)
};
const char* GroundRefitFind(const GameModule& game, GroundRefitSites* out);  // nullptr = all found
bool SetGroundRefit(int mode);             // monitor thread, live; true = installed (at the first call with a mode)
void LogGroundRefitStats();
void GroundRefitTestSetup(void* level, const float* threshold, const int32_t* detect, int mode);
float GroundRefitTestAsk(const uint8_t* system, uint64_t place, const uint8_t* state);
// render/ray_traced_leaves.cpp (RayTracedLeavesFix, leafrepair 2026-12-23, S-157); its tests: ray_traced_leaves.h
bool InstallRayTracedLeaves(bool beforeGameCode, const wchar_t* iniPath);  // start-up only; iniPath: the lab's LeafDump
void LogRayTracedLeavesStats();                                            // stats interval (no line while no mesh was loaded)
// render/water_reflection_fog.cpp (WaterReflectionFogFix, waterfog 2026-12-21, S-153 / S-121, #123)
struct WaterReflectionFogSites {
    uint8_t* call = nullptr;       // TraceReflections' call of GetLumenCardTracingParameters (exe+0x1F92FB8)
    uint8_t* screenCompare = nullptr;        // TraceReflections' compare of r.Lumen.Reflections.ScreenTraces (exe+0x1F9304E; null: not found)
    const int32_t* screenTraces = nullptr;   // its value (exe+0x8DCF188)
    uint8_t* rangeCall = nullptr;    // WaterReflectionRayTraced=2 (null: not found): the ray generation's call of (exe+0x1F8A59F) ...
    uint8_t* maxDistance = nullptr;  // ... Lumen::GetMaxTraceDistance (exe+0x1F2ACA0)
    uint8_t* sampleColorRead = nullptr;     // TraceReflections' read of r.Lumen.Reflections.SampleSceneColorAtHit (exe+0x1F93067)
    const int32_t* sampleColor = nullptr;   // its value (exe+0x8DCF1A8)
    uint8_t* params = nullptr;     // GetLumenCardTracingParameters (exe+0x200F870)
    uint8_t* createFog = nullptr;  // CreateFogUniformBuffer (exe+0x1D82F50)
    uint8_t* hardware = nullptr;   // Lumen::UseHardwareRayTracing(const FSceneViewFamily&) (exe+0x1F4ABD0)
    const int32_t* const* hardwareVariable = nullptr;  // r.Lumen.Reflections.HardwareRayTracing's data (exe+0x9183780)
    uint8_t* shouldFog = nullptr;  // ShouldRenderFog(const FSceneViewFamily&) (exe+0x1DA60B0)
    const int32_t* volumetricFog = nullptr;  // GVolumetricFog, r.VolumetricFog (exe+0x8DD35B0)
    uint32_t viewFog = 0;          // FViewInfo::ExponentialFogParameters (0xAD60)
    uint32_t traceDistance = 0;    // the view's LumenMaxTraceDistance, before r.Lumen.TraceDistanceScale (0x1FF4; 0: not found)
    uint32_t sceneFogData = 0, sceneFogNum = 0;  // FScene::ExponentialFogs (0x3AD0, 0x3AD8)
};
const char* WaterReflectionFogFind(const GameModule& game, WaterReflectionFogSites* out);  // nullptr = all found
bool InstallWaterReflectionFog(bool beforeGameCode);
void SetWaterReflectionFog(bool on);
void SetWaterReflectionRayTraced(int level);  // WaterReflectionRayTraced 0 / 1 / 2: acts only while the haze fix is on, and outdoors
bool WaterTakesRayHits();           // the haze fix is in and on, and the water is ray traced (level 1 or 2; lab: or the border by hand)
// the far height for WaterFarTrees (render/water_reflection_fog.cpp), only from StartWaterFar; also installs the ray tracing scene's hook (render/rt_dead_trim.cpp)
bool InstallWaterFarWorld(bool beforeGameCode);
void WaterFarHeightSay();           // monitor thread, once a second: a line when the far height could not be written
bool WaterFarWorldTest(const GameModule& game);  // self-test: nothing patched by the haze fix alone; the patched read; the variable held and put back; bytes put back
float FarWorldScene();              // the ray tracing scene's hook, once per scene that render/far_list.cpp has not decided: gives the far height back (lab: or holds it for the copies); cm the scene is lifted, 0 = the game's
float FarWorldSceneOwn(float cm);   // render/far_list.cpp decides a scene's lift itself (its own far land twins): cm, 0 = the game's; returns the lift that holds
bool FarWorldWanted();              // does the water take ray hits at all, and is the far height ours to hold
float FarSceneShadeFirst(void* entries, int32_t num);  // render/rt_dead_trim.cpp, used by the lab's test 1 only: the copies' lift and WaterFarSunShade on the engine's own entries, before render/far_list.cpp adds twins
void FarSceneDone(bool done);       // render/rt_dead_trim.cpp, around the engine's function when a scene is decided: the scene's hook on this thread does not ask a second time
bool RtDeadTrimTestScene(void* entries, int32_t* num, int trim, int shade, float lifted);  // self-test: the scene's hook over a made-up list; true = it asked for the lift itself
// render/far_list.cpp (WaterFarTrees: far trees, buildings, rocks and far land written into the ray tracing scene list; the lab's WaterFarTreesCount: count only)
struct FarListParts { bool count, write, lift; };  // the scene init task's call; the gather task's call and the engine's allocator; the far height (InstallWaterFarWorld)
FarListParts FarListAtStart(int count, int trees, int world, int shade);  // what the keys' values at start-up put into the game (count, world, shade: the lab's)
bool InstallFarList(bool beforeGameCode, bool write);  // only from StartWaterFar
void SetFarList(int count, int dump, int trees, int test);  // monitor thread, once a second; count, dump, test: the lab's keys, else 0
void SetFarLandFit(int fit);               // WaterFarLandFit, a part of WaterFarTrees: monitor thread, once a second; the ini's value, whatever it is; no-op while WaterFarTrees is not in the game
const char* FarListTestWrite();            // self-test: the write part on made-up lists (run by FarListTestRun); nullptr = all good
const char* FarListFindWrite(const GameModule& game, uint32_t rva[4], uint32_t offs[3]);  // self-test: the write part's places; nullptr = found
const char* FarListFind(const GameModule& game, uint32_t rva[2], uint32_t offs[15]);  // self-test: nullptr = found
const char* FarListTestRun();              // self-test: the decide part and the whole pass on a made-up scene; nullptr = all good
const char* FarListTestInstall();          // self-test: the stub and the call on the mapped exe
// render/water_far_start.cpp: WaterFarTrees and RayHitSunReach go into the game only if its water is ray traced at start-up
struct Config;
void StartWaterFar(bool beforeGameCode, const Config& c);  // start-up, after WaterReflectionFogFix
void SetWaterFar(const Config& c);         // monitor thread, once a second, after SetWaterReflectionRayTraced
const char* WaterFarStartTest(const GameModule& game);     // self-test: nullptr = all good, else the failing case
uint64_t WaterReflectionRangeTestLogic();  // self-test: level 2's border, picture colour and haze together, and indoors, fakes; 0 = all passed
bool WaterReflectionRangeTestStub(const uint8_t* stub);  // self-test: the installed stub called with a fake frame of RenderLumenReflections
void LogWaterReflectionFogStats();
int WaterReflectionFogTestLogic();  // self-test: fake views, buffers and engine calls; 0 = all passed
bool WaterReflectionFogTestStub(const uint8_t* stub);  // self-test: the installed stub called with a fake frame of the tracer
// render/water_sky_light.cpp (WaterReflectionSkyLight, waterhaze 2026-12-26, S-153 / S-157)
struct WaterSkyLightSites {
    uint8_t* call = nullptr;    // DispatchRayGenOrComputeShader's call (exe+0x1F790E4) of ...
    uint8_t* mode = nullptr;    // ... Lumen::GetHardwareRayTracingLightingMode (exe+0x1F29380)
    uint8_t* skyAsk = nullptr;  // Lumen::ShouldHandleSkyLight (exe+0x1F3C550)
};
const char* WaterSkyLightFind(const GameModule& game, WaterSkyLightSites* out);  // nullptr = all found
bool InstallWaterSkyLight(bool beforeGameCode);  // only from StartWaterFar
void SetWaterSkyLight(bool on);                  // monitor thread, once a second (render/water_far_start.cpp)
void WaterSkyLightPass(bool hits, const uint8_t* view);  // render thread, before every reflection pass (the haze fix's hook); hits: a ray traced water pass outdoors
void LogWaterSkyLightStats();
void WaterSkyLightTestOn(bool on);              // self-test of the haze fix's hook: the key on and a sky light in every scene, nothing patched; off again
const uint8_t* WaterSkyLightTestScene();        // ... the scene whose water pass is running with the sky's light; nullptr = the pass is the game's
const char* WaterSkyLightTest(const GameModule& game);  // self-test: nullptr = all good, else the failing case; bytes put back
// render/capture_fsr_skip.cpp (CaptureFsrCopySkip, maplocal3 2026-12-16, S-051)
struct CaptureFsrSites {
    uint32_t capture = 0;           // FSceneView::bIsSceneCapture (0x1ABA)
    uint32_t viewInfo = 0;          // ... bIsViewInfo, right before it (0x1AB9)
    uint32_t family = 0;            // ... Family (0x10)
    uint32_t upscaler = 0;          // FSceneViewFamily::TemporalUpscalerInterface (0x118)
    uint8_t* passConfig = nullptr;  // GetMainTAAPassConfig (exe+0x21DA8B0)
};
const char* CaptureFsrFind(const GameModule& game, uint8_t* postRenderOpaque, CaptureFsrSites* out);  // nullptr = all found
bool InstallCaptureFsrSkip(uint8_t* postRenderOpaque, bool slotHooked);
void SetCaptureFsrSkip(int on);
bool CaptureFsrSkipNow(const void* views);  // render thread, from water_info.cpp's FsrHook
void LogCaptureFsrSkipStats();
int CaptureFsrSkipTestLogic();              // self-test: fake views; 0 = all passed
// memory/transient_heap_keep.cpp (TransientHeapKeepMB, maplocal3 2026-12-16, S-051)
struct TransientHeapKeepSites {
    uint8_t* collect = nullptr;  // FRHITransientHeapCache::GarbageCollect (exe+0x1CBFB00)
    uint8_t* acquire = nullptr;  // ... Acquire's walk over the free list (exe+0x1CBD632)
    void** slots[8] = {};        // the vtable slots that hold GarbageCollect
    int slotCount = 0;
};
const char* TransientHeapKeepFind(const GameModule& game, TransientHeapKeepSites* out);  // nullptr = all found
bool InstallTransientHeapKeep(bool beforeGameCode);
void SetTransientHeapKeep(int mb, bool relief);  // monitor thread, once a second
int TransientHeapKeepBudgetStep(int mb, bool relief, uint64_t vram, uint64_t vramBudget);
void LogTransientHeapKeepStats();
int TransientHeapKeepTestLogic();  // self-test: a fake cache and the engine's clean-up and Acquire; 0 = all passed
// menu_figure.cpp (worker menufigure 2026-12-23, S-051 / S-071): RefreshAppearance's refresh call, taken over once for MenuPreviewRefreshOnce,
// AppearanceRefreshCloth and MenuFigureKeepCloth; and the last one: unchanged cloth of the menu's character kept.
struct ClothInputs {  // what a cloth component's simulation is built from (cloth_register.cpp reads it)
    const uint8_t* comp;
    void *proxy, *ctrl, *asset, *phys, *collData;
    int32_t collNum;
    void* coll[4];
};
struct FigureClothFns {  // the cloth proxy's own functions
    void (*fill)(uint8_t* context, const uint8_t* comp, float dt, float maxDt, bool initial, const void* cache);
    void (*update)(uint8_t* solver, float dt);
    void (*place)(uint8_t* solver, const double* location, bool reset);
    void (*wait)(uint8_t* proxy);
    void (*empty)(uint8_t* map);
};
struct MenuFigureCounts { uint64_t refreshes, kept, waited, noRecord, changed, scale, again, refused; };
using FigureOuterFn = void (*)(void* self, uint32_t flags, const uint8_t* frame);
const char* FigureRefreshFind(const GameModule& game, uint8_t** call, uint32_t* slot);  // nullptr = found
size_t FigureRefreshStub(uint8_t* stub, void* hook);                                    // the call site's stub (self-test: run on test memory)
bool InstallFigureRefreshSite(bool beforeGameCode, const char* key);                    // patched once, for whichever key asks first
void SetFigureRefreshOuter(FigureOuterFn fn);                                           // MenuPreviewRefreshOnce's rule in front
void RunFigureRefresh(void* self, uint32_t flags);                                      // one refresh that really runs
// TabPageAhead's part here: the refresh of a change between Character and Inventory runs at that frame's end
bool InstallFigurePageLater(bool beforeGameCode);  // start-up (the frame end must be hooked)
void SetMenuFigurePageLater(bool on);              // live once installed
void MenuFigurePageForget();                       // GT: the menu is closed
uint64_t MenuFigurePageEdge();                     // GT, the frame is handed over (or the next one starts): the waiting refresh; its us
void MenuFigurePageTestSetup(bool (*mayWait)(), bool (*pageShow)(void*, const uint8_t*), int (*shown)(const void*), bool (*shieldSafe)(const void*), uint8_t* objArray);  // self-test, and the next two
bool MenuFigurePageTestWaiting();
void MenuFigurePageTestCounts(uint64_t out[4]);  // waited, run early, character gone, shield left as it is
const char* MenuFigureClothFind(const GameModule& game, FigureClothFns* out);           // nullptr = all found (nothing patched)
bool InstallMenuFigure(bool beforeGameCode, bool clothHooked);                          // start-up only
void SetMenuFigureKeepCloth(int mode);                                                  // live once installed: 0, 1 (lab 2)
bool MenuFigureWants();                                                                 // builds are to be reported
bool MenuFigureInRefresh();
bool MenuFigureKeeps(uint8_t* comp, const ClothInputs& now);                            // true = the rebuild is left out
void MenuFigureBuilt(uint8_t* comp, const ClothInputs* in, char path);                  // after every cloth build (in: nullptr = not readable)
void LogMenuFigureStats();
void FigureRefreshTestSite(uint8_t* call, uint32_t slot, bool patched);                 // self-test only, and the next four
void FigureRefreshTestEntry(void* self, uint32_t flags, const uint8_t* frame);
void MenuFigureTestSetup(const FigureClothFns& fns, void* fname, uint8_t* objArray);
MenuFigureCounts MenuFigureTestCounts();
// cloth_register.cpp, for menu_figure.cpp
bool AppearanceClothReady();   // ClothRegisterLite's hooks are in and it is at 3
bool ClothInputsReadable();
void AppearanceRefreshRun(void* character, uint32_t flags, void (*fn)(void*, uint32_t), bool window);

// preview_refresh_once.cpp (MenuPreviewRefreshOnce, mapplay 2026-12-15, S-051)
struct PreviewRefreshOnceSites {
    uint8_t* call = nullptr;         // the virtual call in RefreshAppearance's exec thunk (exe+0x46B2B7E)
    uint32_t slot = 0;               // its vtable offset (0xAA8)
    uint8_t* activated = nullptr;    // the player menu shell's NativeOnActivated (exe+0x48EBDD0)
    void** activatedSlot = nullptr;  // ... its vtable slot (exe+0x7C81E10)
    uint32_t effect = 0;             // the character's running status effect (0xCF0), from its texture-effect relay exe+0x484EA90
};
const char* PreviewRefreshOnceFind(const GameModule& game, PreviewRefreshOnceSites* out);  // nullptr = all found
bool InstallPreviewRefreshOnce(bool beforeGameCode, bool pacingHooked);
void SetPreviewRefreshOnce(int mode);
void SetPreviewRefreshLater(int mode);   // MenuPreviewRefreshLater (mapmargin, S-051): monitor thread, live once the key above is installed
bool PreviewRefreshPageShow(void* self, const uint8_t* stack);  // GT: the menu's figure, refreshed by a page that shows it, and nothing that a later refresh would undo
int PreviewRefreshShown(const void* self);      // GT: 1 = the menu's figure, shown; 0 = the figure, hidden; -1 = another object or not readable
bool PreviewRefreshShieldSafe(const void* self);  // GT: a refresh now cannot undo what the script chose for the worn shield
void PreviewRefreshNamesFrom(void* fname);      // start-up: for the three above without MenuPreviewRefreshOnce
uint64_t PreviewRefreshFrameEdge();         // npc_pacing.cpp, game thread: the frame is handed over (or the next one's first pairing run)
void LogPreviewRefreshOnceStats();
void PreviewRefreshOnceTestSetup(void (*(*pick)(void*))(void*, uint8_t), void (*activated)(void*), void* fname);
void PreviewRefreshOnceTestRefresh(void* self, uint8_t flags, const void* stack);
void PreviewRefreshOnceTestActivate(void* shell);
bool PreviewRefreshOnceTestDisarmed();
bool PreviewRefreshOnceTestWaiting();
void PreviewRefreshOnceTestController(void* pc);
bool PreviewRefreshLaterFind(const GameModule& game, uint8_t** owner, uint8_t** service);  // the screenshot service's two getters
void PreviewRefreshOnceTestService(uint8_t* (*owner)(), uint8_t* (*service)(uint8_t*));
void PreviewRefreshOnceTestOff();
// map_local_capture.cpp (MapLocalCaptureLazy, mapcapbuild 2026-12-13, S-051): the local map's two scene captures
// (ULocalMapManager TriggerLocalMapMode / QuitLocalMapMode)
struct MapLocalCaptureSites {
    void** trigEntry = nullptr;    // TriggerLocalMapMode's code slot in the manager's native table (exe+0x7B44D68)
    void** quitEntry = nullptr;    // QuitLocalMapMode's (exe+0x7B44D48; found for its impl, not written)
    void** readEntry[5] = {};      // the map widget's Load/Get texture natives (LoadSecondPassRenderTarget first)
    uint8_t* trigImpl = nullptr;   // exe+0x48445A0
    uint8_t* quitImpl = nullptr;   // exe+0x483A290
    void** initEntry = nullptr;    // the map widget's InitializeMapWidget_LocalMap code slot (exe+0x7CD4088)
    uint8_t* initTrigCall = nullptr;  // InitializeMapWidget_LocalMap's own call of the Trigger impl (exe+0x4920DF2)
    uint8_t* initQuitCall = nullptr;  // ... and of the Quit impl right after it (exe+0x4920DFA; checked, not written)
    uint8_t* swapCall = nullptr;   // Trigger's per-primitive material swap call (exe+0x48446FF -> exe+0x483FA40)
    uint8_t* capCall[2] = {};      // Trigger's CaptureScene calls on the depth / base-colour component (exe+0x4844930 / +0x4844984)
    uint8_t* swapFn = nullptr;     // exe+0x483FA40
    uint8_t* restoreFn = nullptr;  // exe+0x483FD40 (the swap's way back, also QuitLocalMapMode's; per map entry)
    uint8_t* captureFn = nullptr;  // USceneCaptureComponent2D::CaptureScene (exe+0x30691B0)
    float* posX = nullptr;         // the player position Trigger reads (exe+0x8FAA488 / +0x8FAA48C)
    float* posY = nullptr;
    uint8_t* angOn = nullptr;      // its angle flag and value (exe+0x941DA39 / +0x941DA3C)
    float* ang = nullptr;
    uint32_t pageOff = 0;          // VMapMenuViewModel's current page byte (+0xE0, from GetCurrentPage's getter)
    // how Trigger tells an interior: the manager's world +0xB0, its game instance +0x1B8, exe+0x4702970 of it, the level +0x78, its byte +0xBB
    uint32_t placeWorld = 0, placeGame = 0, placeLevel = 0, placeByte = 0;
    uint8_t* placeFn = nullptr;
    uint8_t* openRet = nullptr;    // the map key's open handler after its "show" call (exe+0x4735027)
};
// nullptr = all found, else what is missing; live = also accept table entries another fix already wrapped
const char* MapLocalCaptureFind(const GameModule& game, MapLocalCaptureSites* out, bool live);
bool InstallMapLocalCapture(bool beforeGameCode);  // seven native-table entries + four call sites (start-up only; late: refused)
void SetMapLocalCapture(int lazy);    // live once installed
void SetMapLocalCaptureOnce(int mode);  // MapLocalCaptureOnce (maplocal2): live once installed
void SetMapLocalCaptureInsideLater(int on);  // MapLocalCaptureInsideLater (mapinframe): live once installed
void SetMapLocalShadersAhead(int on);  // MapLocalShadersAhead (mapinframe 2026-12-17): live once installed
void MapLocalShadersAheadFrame();      // npc_pacing.cpp, game thread, each frame's end: behind a loading screen into an interior, the map's material asked for once
uint64_t MapLocalCaptureEdge(bool cap);        // npc_pacing.cpp: the frame is handed over, before its wait: the pair the opening frame left out; its time (us)
// MapPopupSpread's window around each main pairing run (game thread): MapLocalCaptureOnce settles there what it left out
void MapLocalCaptureStep(bool begin, uint64_t frame, double busyMs, bool room);
uint64_t MapLocalPlacement();  // what the local map's marker positions are projected through, as one number (0 = not known)
void LogMapLocalCaptureStats();
int MapLocalCaptureTestLogic();       // self-test: the decisions with fake objects; 0 = pass
int MapLocalCaptureTestInside();      // ... MapLocalCaptureInsideLater, run by it; 0 = pass
int MapLocalShadersAheadTest();       // ... MapLocalShadersAhead, run by it; 0 = pass
const char* MapLocalShadersAheadNaniteProbe(const GameModule& game, const uint8_t* const* collect, int n, int* calls, uint64_t out[4]);  // review4 S3-1
const char* MapLocalShadersAheadAuditProbe(const GameModule& game, const uint8_t* const* collect, int n, uint64_t* pick, uint64_t out[20]);  // nanite ask
const char* MapLocalShadersAheadImplProbe(const GameModule& game, const uint8_t* const* collect, int n, uint64_t* impl, uint64_t out[5]);  // nancover
int MapLocalShadersAheadDirectTest(); // ... its direct ask after the fade-in (firstbuild2): code reading and asks on fakes; 0 = pass
const char* MapLocalShadersAheadDirectProbe(const GameModule& game, const uint8_t* swapFn, const uint8_t* setFn, const uint8_t* preFn, uint64_t out[8]);  // self-test
int MapLocalCaptureTestStubs();       // self-test: the call-site stubs on executable memory; 0 = pass
// map_capture_anim.cpp (MapCaptureAnimWakeFix, menuanim 2026-12-13, S-051; game bug): the local map's scene captures do not
// mark the characters they draw as rendered (no 1 s animation burst behind the paused map)
struct MapCaptureAnimSites {
    uint8_t* lrt = nullptr;       // FPrimitiveSceneInfo::UpdateComponentLastRenderTime (exe+0x21E8EB0; entry -> our stub)
    uint8_t* rtCall = nullptr;    // UpdateSceneCaptureContent_RenderThread's call of the deferred path (exe+0x22EA96C)
    uint8_t* deferred = nullptr;  // UpdateSceneCaptureContentDeferred_RenderThread (exe+0x22E9BE0)
    uint8_t* capture = nullptr;   // USceneCaptureComponent2D::CaptureScene (exe+0x30691B0; entry detour)
    uint8_t* trigCall[2] = {};    // TriggerLocalMapMode's two CaptureScene calls (exe+0x4844930 / +0x4844984; read, not written)
    uint32_t worldOff = 0, timeOff = 0, lastOff = 0;  // component WorldPrivate +0xB0, UWorld::TimeSeconds +0x6C0, LastRenderTime +0x384
};
const char* MapCaptureAnimFind(const GameModule& game, MapCaptureAnimSites* out);  // nullptr = all found, else what is missing
bool InstallMapCaptureAnim(bool beforeGameCode);  // start-up only (three sites)
void SetMapCaptureAnim(int on);                   // live once installed
void LogMapCaptureAnimStats();
int MapCaptureAnimTestStub();                     // self-test: the entry stub on executable memory; 0 = pass
int MapCaptureAnimTestLogic();                    // self-test: CaptureScene's note and the render wrapper with fakes; 0 = pass
// water_rebuild_skip.cpp (WaterRebuildSkip, waterskip 2026-11-25, S-039): the visibility callback's needless water-mesh rebuilds
struct WaterRebuildSkipSites {
    uint8_t* notify = nullptr;   // UWaterSubsystem::NotifyWaterVisibilityChangedInternal (detoured)
    uint8_t* ucv = nullptr;      // UWaterBodyComponent::UpdateComponentVisibility (layout pins only)
    uint8_t* rebuild = nullptr;  // UWaterMeshComponent::RebuildWaterMesh (detoured)
    uint8_t* tickPin = nullptr;  // UWaterMeshComponent::Update inlined in UWaterSubsystem::Tick (layout pins)
    uint8_t* addPin = nullptr;   // AWaterZone::AddWaterBodyComponent (the zone's body list offset)
    uint8_t* weakGet = nullptr;  // FWeakObjectPtr::Get (called)
    uint8_t* lambda = nullptr;        // the rebuild's per-body lambda (layout pins: WaterMID, spline bounds, body type)
    uint8_t* shouldRender = nullptr;  // USceneComponent::ShouldRender (owner hidden byte +0x58)
    uint8_t* riverMids = nullptr;     // UWaterBodyRiverComponent's transition MID set-up (+0x1588, +0x1598)
    uint8_t* viewExtPin = nullptr;    // WaterViewExtension's push to the mesh's scene proxy (the anchor)
    uint32_t sceneProxyOff = 0;       // UPrimitiveComponent::SceneProxy read there (0x578)
    uint8_t* createProxy = nullptr;   // UWaterMeshComponent::CreateSceneProxy (detoured)
    bool lambdaCallsShouldRender = false;
    bool tickCallsRebuild = false;
    const char* why = nullptr;   // nullptr = all found
};
bool WaterRebuildSkipFind(const GameModule& game, WaterRebuildSkipSites* out);  // byte patterns (also on the mapped exe)
bool InstallWaterRebuildSkip(bool beforeGameCode);  // two entry detours (start-up; aligned 5-byte jumps)
void SetWaterRebuildSkip(int mode);                 // live: 0 off, 1 on (lab 2 verify); a change forgets the records
void LogWaterRebuildSkipStats();
int WaterRebuildSkipTestLogic();                    // self-test: the decision logic on fake objects; 0 = pass
// MenuScreenshotFilter and ScreenshotReadbackConvert: fn over row bands of an image on the helpers when ScreenshotParallel is on (else all rows on the caller)
bool ScreenshotParallelRows(uint32_t rows, size_t bytes, void (*fn)(const void* ctx, uint32_t y0, uint32_t y1), const void* ctx);
void* BigMemcpyHook(void* dst, const void* src, size_t bytes);
void RowCopyHook(uint8_t* dst, const uint8_t* src, uint64_t bytesPerLine, uint32_t pitch, uint64_t rows);
struct ScreenshotParallelSites {
    int copySites, helpers;
    uint8_t *rowSite, *rowStub, *memsetSite, *memsetStub;
    const uint64_t* zeroSkips;
};
bool ScreenshotParallelInfo(ScreenshotParallelSites* out);

// slot_click_copy.cpp (SlotClickPayloadCopy, S-085: the Load / Save page's slot click copies the save's bytes 8 times
// through std::vector<uint8_t>'s copy constructor; three copies from dead vectors become moves, the copy into a no-op's
// capture chain becomes an empty vector)
bool InstallSlotClickPayloadCopy(bool beforeGameCode);  // start-up only
void SetSlotClickPayloadCopy(int mode);                 // live: 0 the game's copies, 1 the fix (lab: 2 observe, 3 fix timed, 4 fix + helpers)
void LogSlotClickPayloadCopyStats();
struct SlotClickCopySites {
    uint8_t *copyCtor, *otherCopyCtor, *handler, *noop, *moveStub, *emptyStub;
    uint8_t* moveSites[3];  // the handler's, the bridge's and the command builder's copy (rel32 calls to moveStub)
    uint8_t* emptySite;     // the capture chain's first copy (rel32 call to emptyStub)
    // lab probe
    uint8_t *fillCall, *lookupCopyA, *lookupCopyB, *resizeFill, *ctorStub, *copyStubA, *copyStubB, *setStub;
    uint8_t* handlerSites[4];
    int handlerSiteCount, helpers;
    void** gamePaths[4];  // the lab stubs' jump targets for small fills: memmove (ctor), memcpy (A, B), memset
};
bool SlotClickPayloadCopyInfo(SlotClickCopySites* out);
void* SlotClickMoveHook(void* dst, void* src);   // dst, src: std::vector<uint8_t> (begin, end, capacity end); returns dst
void* SlotClickEmptyHook(void* dst, void* src);
void SlotClickTestSetCtor(void* ctor);           // self-test: a fake copy constructor in place of the game's
bool SlotClickTestFind();                       // self-test: every byte-shape check of the chain holds on the mapped exe
void BoxFilter2x2Rows(int32_t w, int32_t h, const uint32_t* src, uint32_t* dst, bool forceOpaque, int32_t y0, int32_t y1);

// focus_restore.cpp (RestoreFsrAfterAltTab: after an alt-tab, FSR and frame generation stay off until the upscaler is applied again)
struct FocusRestoreInfoOut {
    uint8_t* handler;          // Altar's focus handler (now jumps to handlerHook)
    uint8_t* setter;           // VAltarUISubsystem's menu-visibility function (now jumps to setterHook)
    void** fsrCvarSlot;        // the handler's static IConsoleVariable* r.FidelityFX.FSR3.Enabled
    void** altarFsrCvarSlot;   // IConsoleVariable* Altar.FSR3.Enabled
    uint32_t getBoolOffset;    // IConsoleVariable::GetBool vtable offset
    uint32_t getFlagsOffset;   // IConsoleVariable::GetFlags vtable offset (the handler keeps the set-by priority)
    uint32_t setOffset;        // IConsoleVariable::Set(const TCHAR*, EConsoleVariableFlags) vtable offset
    const wchar_t* one;        // the handler's own L"1"
    uint32_t menuFlagOffset;   // VAltarUISubsystem::bIsMenuVisible
    bool freezeAvailable;      // the freeze subsystem was found (fade_hook.cpp)
    void* handlerHook;
    void* setterHook;
    void* timerProc;           // the game-thread timer's callback (TIMERPROC)
    uint8_t* handlerTrampoline;
    uint8_t* setterTrampoline;
    uint64_t restored, restoreCalls, restoredDirect, timerChecks;
    bool pending, timerRunning;
};
bool ApplyFocusRestoreFix(bool beforeGameCode);  // two function entries, each one atomic 8-byte write
void SetFocusRestoreEnabled(bool enabled);       // switchable live; off = the game's behaviour
void LogFocusRestoreStats();
bool FocusRestoreInfo(FocusRestoreInfoOut* out);
void FocusRestoreTestOriginals(void* fakeHandler, void* fakeSetter);  // self-test only: fakes for the game's two functions

// menus/quest_pad_button.cpp (QuestMenuGamepadAFix: the Quests menu's key context is added with the same priority as the
// menus' common context and both map the gamepad's A button, so A reaches only one of "Activate Quest" / "Skip to Current
// Step", which one changing between visits; the quest context is now added after the common one by the quest list and
// before it by a quest's page).
struct QuestMenuGamepadAInfo {
    uint8_t* site;   // the activation's `mov r8d,[widget+priority]`, now `call stub`
    uint8_t* stub;
    void* hook;
    uint32_t priorityOff, mappingOff;
    bool enabled;
    uint64_t seen, raised, lowered, unknown;  // quest context added; by a quest's page (+1); by the list (-1); by another widget
};
bool QuestMenuGamepadADiscover(const GameModule& game, uint8_t** site, uint32_t* priorityOff, uint32_t* mappingOff,
                               const char** why = nullptr);  // pattern only
bool ApplyQuestMenuGamepadAFix();                   // start-up (one instruction in the game's code)
void SetQuestMenuGamepadAFixEnabled(bool enabled);  // switchable live; off = the game's priority
void LogQuestMenuGamepadAFixStats();
bool QuestMenuGamepadAFixInfo(QuestMenuGamepadAInfo* out);
void QuestMenuGamepadATestSetup(void* fakeFname);   // self-test only (nullptr = the game's FName constructor back)
int32_t QuestMenuGamepadATestPriority(uint8_t* widget);  // self-test only: the hook

// menus/hud_weapon_icon.cpp (HudWeaponIconFix: the old engine tells the HUD its weapon icon with a queued message; on a
// load it sends the fist and then the weapon, and the two handlers run in the other order, so the fist stays. A message
// older than one that was already applied is dropped.)
struct HudWeaponIconSites {
    uint8_t* sendCall;    // HUDMainMenu's call that queues "Set_New_Weapon_Status"
    uint8_t* handler;     // the message's handler
    uint8_t* iconCall;    // its call of the view model's weapon icon setter
    uint8_t* statusCall;  // its call of the weapon status setter
    uint8_t* queue;       // the three calls' targets
    uint8_t* setIcon;
    uint8_t* setStatus;
};
struct HudWeaponIconInfo {
    uint8_t* sendCall;
    uint8_t* iconCall;
    uint8_t* statusCall;
    uint8_t* stub;
    void* sendHook;
    void* iconHook;
    void* statusHook;
    bool enabled;
    uint64_t sent, applied, late, early;  // messages sent; handled and applied; dropped (older, after the newest); applied older ones that came before the newest
};
bool HudWeaponIconDiscover(const GameModule& game, HudWeaponIconSites* out, const char** why = nullptr);  // patterns and checks only
bool ApplyHudWeaponIconFix();                    // start-up (three calls in the game's code)
void SetHudWeaponIconFixEnabled(bool enabled);   // switchable live; off = every message is applied as the game does
void LogHudWeaponIconFixStats();
bool HudWeaponIconFixInfo(HudWeaponIconInfo* out);
void HudWeaponIconTestOriginals(void* fakeQueue, void* fakeSetIcon, void* fakeSetStatus);  // self-test only: fakes for the game's three functions (nullptr = the game's back); forgets the newest message
void HudWeaponIconTestSend(const char* path, int status);    // self-test only: the sender's hook
void HudWeaponIconTestHandle(const char* path, int status);  // self-test only: the handler's two hooks

// physanim_lock.cpp (PhysAnimNoEmptyLock, public since 1.2.3): a physical animation component with no driven body and no
// pending parallel animation task skips UpdateTargetActors' scene write lock (the game's code otherwise; identical)
bool InstallPhysAnimNoEmptyLock(bool beforeGameCode);  // the function's entry redirected (only while the game starts)
void SetPhysAnimNoEmptyLock(bool enabled);              // live, once installed
void LogPhysAnimNoEmptyLockStats();
void PhysAnimTestCall(uint8_t* self, uint8_t teleport, void* fakeGame);  // self-test only
const uint8_t* PhysAnimTestTrampoline();   // self-test only: the trampoline (prologue + absolute jump back)
uint32_t PhysAnimTestOffset(int which);     // self-test only: 0 DriveData.Num, 1 mesh, 2 pending task
// chaos_payload.cpp (ChaosMaxPayloadSize, public since 1.2.3): p.MaxPayloadSize raised at start-up so that the ~730 large
// elements stay in the Chaos acceleration trees instead of the GlobalPayloads list every scene query walks (equivalent)
float* FindChaosMaxPayloadVar();                      // p.MaxPayloadSize's bound value (nullptr if not found)
bool SetChaosMaxPayloadSize(int cm, bool beforeGameCode);  // start-up, both routes; only over the game's 100000
void LogChaosMaxPayloadSizeLive();                    // periodic report: the live value once, then on change
// rig_trace_reuse.cpp (RigTraceReuse, public since 1.2.3): a Control Rig sphere
// trace repeated with bit-identical inputs inside one UControlRig::Execute reuses that run's earlier result (equivalent)
bool InstallRigTraceReuse(bool beforeGameCode, const wchar_t* iniPath);  // start-up only
void SetRigTraceReuse(int mode);                                         // live, once installed: 0 off, 1 reuse, 2 verify
void LogRigTraceReuseStats();
uint32_t RigTraceUnitDiscover(const GameModule& game);     // self-test: the unit's RVA (0 = not found); no writes
uint32_t RigTraceExecuteDiscover(const GameModule& game);  // self-test: UControlRig::Execute's RVA (0 = not found)
// physics/water_line_gate.cpp (WaterLineGate, bhlever 2026-11-30, S-029 / S-012): a character's water-line trace (FindWaterLine)
// skipped when no water physics volume's bounds touch its line (identical: the trace could only report -1)
bool InstallWaterLineGate(bool beforeGameCode);  // start-up only (version.dll route)
void SetWaterLineGate(int mode);                 // live, once installed: 0 off, 1 on, 2 check only
void LogWaterLineGateStats();
uint8_t* WaterLineGateFind(const GameModule& game, char* why, size_t whySize);  // FindWaterLine and the engine sites (no writes)
void WaterLineGateTestSetup(void* fakeOrig, uint8_t* fakeObjArray, uint32_t pendingOffset);  // self-test: fakes (nullptr = reset)
void WaterLineGateTestSetMode(int mode);
void WaterLineGateTestCall(uint8_t* mc);
bool WaterLineGateTestSelfOff();
uint64_t WaterLineGateTestVerifyDiff();
void WaterLineGateTestSetFrame(uint64_t frame);
void WaterLineGateTestSetOffThread(bool off);
void WaterLineGateTestSetRanOnce(bool ran);
void RigTraceTestCall(uint8_t* ctx, const double* start, const double* end, const uint8_t* channel, float radius, uint8_t* hit,
                      double* loc, double* nrm, void* fakeUnit);  // self-test only
uint64_t RigTraceTestExecute(void* fakeExec, void* self);         // self-test only
void RigTraceTestSetReuse(bool on);                               // self-test only
uint64_t RigTraceTestReused();                                    // self-test only
void RigTraceTestSetMode(int mode);                               // self-test only: 0 off, 1 reuse, 2 verify
uint64_t RigTraceTestVerified(uint64_t* diff);                    // self-test only: verified repeats (and how many differed)
// perception_los_prefetch.cpp (PerceptionLosPrefetch, default off): a perception round's line-of-sight checks precomputed
// on helper threads at the round's start, served to the game's loop in its own order (equivalent)
bool InstallPerceptionLosPrefetch(bool beforeGameCode, int threads, bool ignoreCache);  // start-up only
void SetPerceptionLosPrefetch(int mode, int minJobs, bool helpersAllowed, bool overlap, bool ignoreCache, bool crossRound);  // live
void PerceptionLosTestSetCross(bool on, uint64_t (*frameFn)());                   // self-test only
int PerceptionLosTestSchedCount();                                                // self-test only
void PerceptionLosTestFlipCross(bool on);                                         // self-test only
void PerceptionLosTestCrossCounts(uint64_t* npcs, uint64_t* rounds, uint64_t* served);  // self-test only
void PerceptionLosTestGatherSites(const GameModule& game, uint32_t* att, uint32_t* child);  // self-test: the NPC gathers' RVAs
void PerceptionLosTestSetCache(void* fakeAttached, void* fakeChild, void* fakeMalloc, bool on);  // self-test only
void PerceptionLosTestGather(uint8_t* actor, void* out, bool child);                           // self-test only
void PerceptionLosTestCacheCounts(uint64_t* served, uint64_t* verified, uint64_t* diff);        // self-test only
void PerceptionLosTestSetOverlap(bool on);  // self-test only: the overlap with a stand-in round-end hook
bool PerceptionLosTestJoin();               // self-test only: the round-end join (true = a batch was open)
uint32_t PerceptionLosTestJoinSite(const GameModule& game);  // self-test: the round-end join's call site RVA (0 = not found)
void LogPerceptionLosPrefetchStats();
void PerceptionLosTestGuardSites(const GameModule& game, uint32_t* eye, uint32_t* lwiStatic);  // self-test: RVAs (0 = not found)
void PerceptionLosTestSetLwi(void* fakeStatic);  // self-test only: a stand-in subsystem static (nullptr = none)
uint64_t PerceptionLosTestLwiRounds();           // self-test only: rounds left to the game by the guard
void PerceptionLosTestSetEye(const void* fakeEye);  // self-test only: a stand-in eye point (nullptr = not checked)
uint64_t PerceptionLosTestOtherEyeRounds();      // self-test only: rounds left to the game by the eye check
const char* PerceptionLosTestDiscover(const GameModule& game, uint32_t* round, uint32_t* callSite, uint32_t* helper,
                                      uint32_t* fov);  // self-test: nullptr = found (fov 0 = the field-of-view filter not found)
void PerceptionLosTestSetup(void* fakeHelper, void* fakeClass, void* fakeFov, float rangeConst, int mode, int minJobs, int threads);  // self-test only
void PerceptionLosTestPrefetch(uint8_t* self, const uint8_t* list, const uint8_t* settings);                          // self-test only
uint8_t PerceptionLosTestCall(uint8_t* self, uint8_t* other, uint8_t* out, int tries, uint8_t flag);                 // self-test only
void PerceptionLosTestCounts(uint64_t* served, uint64_t* verified, uint64_t* diff, uint64_t* fallback, uint64_t* jobs);  // self-test only
// rig_import_template.cpp (RigImportTemplate, public since 1.3.0): the first bone import of a new rig is a copy of a stored
// identical import (equivalent); RemoveElement's DestroyElement call guarded so a copied block is never freed under live elements
bool InstallRigImportTemplate(bool beforeGameCode);  // start-up only; the guard first
void SetRigImportTemplate(int mode);                 // live, once installed: 0 off, 1 on (lab: 2 verify); stays off after the cap
void LogRigImportTemplateStats();                    // one line when a counter changed
bool RigImportTemplateDiscover(const GameModule& game, const char** missing, const char** detail);  // self-test: patterns, checks, offsets
struct RigTmplTestCounts {
    long long removesOnCopied = 0, blocksKept = 0, elemsKept = 0, stockOwnerRemoves = 0, copies = 0, marksFull = 0;
    int mode = 0;
    size_t marks = 0;
};
void RigTmplTestBegin(void* fakeDestroy, void* fakeCopy, size_t maxMarks);  // self-test only: fresh state, fakes for the game
void RigTmplTestEnd();                                                      // self-test only
void RigTmplTestDestroy(uint8_t* hier, uint8_t** pElem);  // self-test only: the guard (RemoveElement's DestroyElement call)
bool RigTmplTestCopy(uint8_t* hier, uint8_t* tmpl);       // self-test only: mark + copy (false: table full, no copy)
void RigTmplTestNewImport(const uint8_t* hier);           // self-test only: Altar's first import on an empty hierarchy (forget its mark)
RigTmplTestCounts RigTmplTestGet();                       // self-test only
// npcs/far_pawn_move.cpp (FarPawnMoveHalfRate / FarPawnMoveHz / FarHorseMove, public since 1.3.0): calm far pawns' and horses'
// movement tick at FarPawnMoveHz with the skipped frames' steps summed (not identical: small steps far away)
struct FarPawnStep {
    float acc = 0.f;   // carried time (s)
    float thr = -1.f;  // the next threshold of carried time; -1 = not qualifying last time
    int n = 0;         // frames skipped since the last tick
};
// One movement tick's decision (pure): true = tick now with *step; false = skip this frame (its time carried).
bool FarPawnDecide(FarPawnStep& s, float dt, float period, float maxStep, bool qualifies, bool rootMotion, float phase, float* step);
struct FarPawnMoveDiscovery {
    void** pawnVtable = nullptr;   // VPairedPawnMovementComponent's
    void** horseVtable = nullptr;  // VHorseMovementComponent's (nullptr: horses not covered)
    uint8_t* tick = nullptr;       // UCharacterMovementComponent::TickComponent (slot 127 of both)
    uint8_t* getProc = nullptr;    // Altar's GetCurrentProcedureType(pawn)
    uint8_t* isRootMotion = nullptr;  // ACharacter::IsPlayingRootMotion
    uint8_t* getAttachParent = nullptr;  // USceneComponent's execGetAttachParent (pins AttachParent's offset; FP-S1)
    const char* missing = nullptr;
};
bool FarPawnMoveDiscover(const GameModule& game, uint32_t rootOffset, FarPawnMoveDiscovery* out);  // self-test (no writes)
bool InstallFarPawnMove(bool beforeGameCode, int mode, int hz, int horseMode, int minDistance, int maxStepMs);  // start-up only (needs pacing)
void SetFarPawnMove(int mode, int hz, int horseMode);  // live, once installed
void LogFarPawnMoveStats();                            // one line when anything qualified
struct FarPawnMoveTestFakes {
    uint32_t rootOffset, locationOffset;
    void* getProc;       // uint8_t (const void* pawn)
    void* isRootMotion;  // bool (const void* character)
    bool (*playerPos)(double*, double*, double*);
    void* origTick;      // void (void* comp, float dt, int tickType, void* tf)
};
void FarPawnMoveTestSetup(const FarPawnMoveTestFakes& f);       // self-test only
void FarPawnMoveTestTick(void* comp, float dt, bool horse);      // self-test only: the hook's path
// npcs/create_ahead.cpp (CreateAhead, aheadport 2026-11-16): the SpawnActor half of character creates built ahead in frames
// with frame-cap slack and adopted at the spawner's SpawnActor call (equivalent)
struct CreateAheadSites {
    uint8_t *spawnCall, *spawnFn, *finishCall, *finishFn, *destroyFn, *destroyThunk, *walk, *pairedScale;
    uint8_t *preSpawnCall, *spawnedCall, *broadcastFn;  // UWorld::SpawnActor's two broadcasts and their target
    uint8_t *destroyedCall, *removedCall;               // UWorld::DestroyActor's two broadcasts (same target)
    uint32_t destroySlot, spawnedDelegate, preSpawnDelegate, destroyedDelegate, removedDelegate;
    uint32_t creationTimeOff, worldTimeOff;             // AActor::CreationTime, UWorld::TimeSeconds (PostSpawnInitialize's store)
    uint8_t* pawnBox;                                   // the pawn index's box of a pawn (its inlined GetActorLocation)
    uint32_t rootOff, locOff;                           // AActor::RootComponent, the root's ComponentToWorld translation
};
bool CreateAheadDiscover(const GameModule& game, CreateAheadSites* out, const char** missing);  // self-test (no writes)
bool InstallCreateAhead(bool beforeGameCode);       // start-up only (needs NpcCreationPacing, CreatePreload)
void SetCreateAhead(int mode, int slackMs);         // live: 0 off (held actors destroyed), 1 on
void SetCreateAheadPool(int pool);                  // live: CreateAheadPool (0 = 12 held, no eviction; 12-32 = cap + idle-spare eviction)
void SetCreateAheadLevelled(int levelled);          // live: CreateAheadLevelled (1 = run-time references in the cells ahead built ahead)
void SetCreateAheadMenuKeep(int keep);              // live: CreateAheadMenuKeep (1 = held actors kept through a menu, destroyed after)
bool CreateAheadHasKept();                          // game thread: any actor kept through a menu is still held
bool CreateAheadIsKept(const void* actor);          // game thread: actor is one CreateAhead kept through a menu (never handed over)
void SetCreateAheadDue(int ms);                     // live: CreateAheadDueMs (0 off; 18-33 = the target of a build after a frame without slack)
void CreateAheadCell(const uint8_t* cell);          // row_preload.cpp, old-engine thread: a cell loaded ahead
void CreateAheadCreateBegin(uint32_t ref, uint32_t base);  // npc_pacing.cpp CreateExecHook, before the game's create
bool CreateAheadCreateEnd();                        // ... after it; true = the create took an actor built ahead
void CreateAheadFrame(uint64_t sleepUs, bool busy, bool travel, double clothMs = 0.0, bool clothPiece = false);  // npc_pacing.cpp
                                                    // frame-end hook, after the cap's wait and ClothBuildFar's step (its time, its piece)
double CreateAheadCallBuildMs();                    // game thread: SpawnActor time of the last CreateAheadFrame
int CreateAheadBuilding();                          // != 0: inside a SpawnActor half built ahead, on this thread (2: a spare with
                                                    // room for its old mesh cloth too: ClothBuildFar does not hold it)
void CreateAheadDropAll(int why);                   // game thread: 0 a save starts, 1 a level change
void LogCreateAheadStats();                         // one line when something changed
void* CreatePreloadClassFor(uint32_t form, bool request);  // create_preload.cpp, GT: a base form's actor class, null while not resident
// streaming/cell_preload.cpp (CellObjectPreload, preload 2026-11-18, S-008): the objects of cells RowPreload loads ahead get
// their form asset and actor class packages requested in the background (create_preload.cpp's readers and request)
bool CreatePreloadAheadDiscover(const GameModule& game, const char** missing);  // StaticLoadObject's still-loading flag test
int CreatePreloadAheadStep(uint32_t form, uint32_t ask, uint32_t* requested);   // GT (ask bit 0 form, 1 class): -1 not ready, 0 nothing, 1 form loading, 2 class loading, 3 loaded
bool CreatePreloadInstalled();                                                  // create_preload.cpp
bool RowPreloadInstalled();                                                     // row_preload.cpp
uint64_t RowPreloadShifts();                                                    // row_preload.cpp: grid shifts seen (CreateAheadDueMs)
bool CellRefWalkFound(const GameModule& game, const char** missing);            // create_ahead.cpp: the cell reference walk's layout
bool CellObjectPreloadDiscover(const GameModule& game, const char** missing);   // self-test (no writes)
bool InstallCellObjectPreload(bool beforeGameCode, bool createPreloadOn, bool rowPreloadOn);  // start-up only
void SetCellObjectPreload(int mode);                // live: 0 off (queues emptied), 1 on
void SetCellObjectPreloadRelook(int mode);          // live: 1 = look the cells ahead's base forms up again at the grid change
void CellObjectPreloadCell(const uint8_t* cell, int32_t x = 0, int32_t y = 0);  // row_preload.cpp, old-engine thread: a cell loaded ahead (its grid x, y)
void CellObjectPreloadShift(uint8_t* const* grid, uint32_t n);  // row_preload.cpp, old-engine thread, after a grid shift: the grid's n cells
void CellObjectPreloadFrame(bool travel);           // npc_pacing.cpp frame-end hook, game thread
void LogCellObjectPreloadStats();                   // one line when something changed
struct CellObjectPreloadTestCounts {
    int queued, looks, formReqs, classReqs, gaveUp, resident, pending, todo, otQueue, walkFaults, statSkip;
    int relookCells, relookQueued, relookDropped, relookSkipped, relookLooks, relookReqs, relookUsMax, ahead, cells;
};
void CellObjectPreloadTestSetup(int (*step)(uint32_t, uint32_t, uint32_t*), uint64_t (*now)());  // self-test (null = clear)
CellObjectPreloadTestCounts CellObjectPreloadTestRead();
struct CreateAheadFakes {  // self-test: the game's functions and objects replaced
    uint8_t* (*spawn)(uint8_t* world, uint8_t* cls, const uint8_t* xf, const uint8_t* params);
    void* (*classOf)(uint32_t base, bool request);
    uint8_t* objArray;      // a fake GUObjectArray
    size_t destroySlot;     // the fake actors' vtable slot
    const double* clockS;   // seconds
    const int* freeze;      // != 0: a menu / loading screen
    const double* player;   // x, y, z (UE units)
    void (*broadcast)(void* delegate, uint8_t* actor);  // the two broadcasts at an adoption (world + 1, world + 2)
    uint32_t creationTimeOff, worldTimeOff;             // in the fake actor / world (0: not stamped)
    const int* purge;                                   // != 0: a garbage collection's purge is pending (null: never)
    uint32_t rootOff, locOff;                           // in the fake actor / its root (0: the announced place is not set)
    const uint64_t* shifts;                             // RowPreload's grid-shift count (null: 0)
    const int* gcBits;                                  // the coming frame's GC pass / removal / add bits (null: none)
    const int* uncapped;                                // != 0: no frame cap (null: capped)
};
void CreateAheadTestSetup(const CreateAheadFakes* f);  // self-test only (nullptr = clear)
uint8_t* CreateAheadTestSpawnCall(uint8_t* world, uint8_t* cls, const uint8_t* xf, const uint8_t* params);  // the redirected call
int CreateAheadTestParams(const uint8_t* tmpl, const uint8_t* p);   // -1 template not usable, 0 equal, else offset + 1
bool CreateAheadTestScale(const double* s, double built);           // the scale rule
struct CreateAheadTestCounts { int held, built, adopted, spareAdopted, rejected, rejScale, rejPlace, dropped, gone, queued, heldBack, destroyQuiet, mode, idleEvicted, runtimeNoted, runtimeTook, runtimeLate, rejBase, runtimeNever, runtimeNeverBuilt, dropOff, rejClass, purgeWait, classRenewed, classLost, offsetSkipped, dueBuilt, dueAdopted, dueNever, dueSkipFit, dueSkipGap, dueSkipCreate, dueSkipShift, dueSkipEdge, dueSkipPos, dueSkipRoom, dueSkipOld, dueFrames, dueFramesOver, dueWasted, dueSkipCap, dueSkipStream, dueExpired, dueHeld, roomSkipped, afterFrames, after22; };
double CreateAheadTestCost(uint32_t base, const void* cls);         // self-test: a form's expected SpawnActor time, ms
void CreateAheadTestBroadcast(void* delegate, uint8_t* actor);      // self-test: a redirected broadcast call
void CreateAheadTestFault();                                        // self-test: as a build's fault
CreateAheadTestCounts CreateAheadTestRead();                        // self-test only
// npcs/create_preload.cpp (CreatePreload / CreatePreloadNear, public since 1.3.0): a deferrable create waits while its form
// asset / class package loads asynchronously (equivalent)
bool InstallCreatePreload(bool beforeGameCode);  // start-up only (needs NpcCreationPacing)
void SetCreatePreload(int mode);                 // live: 0 off, 1 on
void SetCreatePreloadNear(int frames);           // live: 0..30
void SetCreatePreloadEarly(bool on);             // CreatePreloadEarly (live; drainfix 2026-11-12)
void CreatePreloadOnDefer(const void* cmd);      // npc_pacing.cpp, GT: a far create deferred for the budget (requests its loads)
int CreatePreloadTestFake(int waits);            // self-test (fakes): next n deferrable creates wait; returns OnDefer calls seen
bool CreatePreloadBefore(const void* cmd, bool mayWait, uint64_t lag, uint64_t maxLag, bool nearCreate);  // npc_pacing.cpp, GT
bool CreatePreloadNearMayWait(double x, double y, double z);  // npc_pacing.cpp, GT: a near create's spot is out of view
void LogCreatePreloadStats();                                 // one line when it waited or requested
bool CreatePreloadDiscover(const GameModule& game, const uint8_t* createExec, const char** missing);  // self-test (no writes)
const void* CreatePreloadTestCached(const void* holder, uint32_t form);                 // self-test: map 1 reader
int CreatePreloadTestPath(const void* holder, uint32_t form, wchar_t* buf, int cap);    // self-test: map 2 reader (a copy)
int CreatePreloadTestGetter(const uint8_t* fn);                                         // self-test: a class path getter's offset
int CreatePreloadTestHeads(const void* cmd, uint64_t frame, bool deferAgain);           // self-test: frames waited (null = clear)
struct SoftLoadApi {  // FSoftObjectPath::ResolveObject, ::ToString, FMemory::Free, LoadPackageAsync(FString) (create_preload.cpp's)
    uint8_t *resolve, *toString, *free, *loadAsync;
};
bool FindSoftLoadApi(const GameModule& game, SoftLoadApi* out);  // the same patterns as CreatePreload's; false = not found once
// loading/impact_preload.cpp (ImpactPreload, impactload 2026-11-12): the impact table's hit-effect classes (all surfaces) and the
// blood effect class are requested in the background as soon as the game's settings exist (at the main menu) and kept loaded,
// so the first hit of each surface no longer loads its effect synchronously (identical: the same classes, only loaded earlier)
bool InstallImpactPreload(bool beforeGameCode);  // start-up only (needs NpcCreationPacing's frame hook)
void SetImpactPreload(int mode);                 // live: 0 off, 1 preload, 2 log first uses only (lab watch)
void ImpactPreloadFrame();                       // npc_pacing.cpp, GT: every frame end
void LogImpactPreloadStats();                    // one line when something changed
struct ImpactPreloadSites {
    uint8_t *rowLookup, *classGetter, *pawnSparkLoad, *rowRead, *bloodRead;
    uint8_t **classGlobal;     // the settings class (StaticClass cache)
    uint8_t *rowList;          // TArray<row*> (data, num)
    int32_t *objNum;           // GUObjectArray NumElements
    uint8_t ***objChunks;      // GUObjectArray chunk table
    uint32_t cdo, table, rowClass, blood;  // 0x110, 0x240, 0x80, 0x78
};
bool ImpactPreloadDiscover(const GameModule& game, ImpactPreloadSites* out, const char** missing);  // self-test (no writes)
struct ImpactPreloadFakes {  // self-test: the game's functions and objects replaced
    const void* (*resolve)(const void* softPath);
    void (*request)(const void* softPath);
    void (*initRows)(void* arg);
    uint8_t** classGlobal;
    uint8_t* rowList;
    int32_t* objNum;
    uint8_t*** objChunks;
};
void ImpactPreloadTestSetup(const ImpactPreloadFakes* f);  // self-test only (nullptr = clear)
struct ImpactPreloadTestState { int state, requested, rooted, resident, rows, failed; };
ImpactPreloadTestState ImpactPreloadTestRead();           // self-test only
// streaming/row_preload.cpp (RowPreload, rowpreload 2026-11-12): the next row of exterior cells the game asks for is loaded
// ahead with the game's own cell load and parked in the cell buffer, one cell per calm old-engine frame (the 2006 game's
// background preload, which the remaster asks for but never runs); the crossing then only attaches them
bool InstallRowPreload(bool beforeGameCode);      // start-up only (needs CellBufferPacedEvict installed, NpcCreationPacing's frame hook)
void SetRowPreload(int mode);                     // live: 0 off (notes cleared), 1 on
void RowPreloadGtFrame();                         // npc_pacing.cpp, GT: every frame end (menu / loading freeze)
void RowPreloadGridCall(uint8_t* tes, bool shifted);                     // cell_buffer.cpp, OT: after every grid-change call
void RowPreloadOtStep(uint8_t* tes, bool busy, uint32_t tailFree);       // cell_buffer.cpp, OT: the per-frame call, no shift
uint32_t CellBufferTailFree(const uint8_t* tes);  // cell_buffer.cpp: free spare slots (0 when not installed / not made yet)
bool CellBufferPacedEvictInstalled();             // cell_buffer.cpp
void LogRowPreloadStats();                        // one line when something changed
struct RowPreloadSites {
    uint8_t *stub, *calls[3], *lookup, *isInterior, *inExtBuffer, *load, *insert, *loadingTest, *background, *tesSlot, *flagsSlot,
        *grids;
};
bool RowPreloadDiscover(const GameModule& game, RowPreloadSites* out, const char** missing);  // self-test (no writes; needs
                                                                                              // FindCellBufferPacedEvict first)
struct RowPreloadFakes {  // self-test: the game's functions and objects replaced
    void* stub;         // void(manager, world, x, y)
    void* lookup;       // uint8_t*(world, x, y)
    void* isInterior;   // uint8_t(cell)
    void* inExtBuffer;  // uint8_t(tes, cell)
    void* load;         // uint8_t*(world, x, y)
    void* insert;       // void(tes, cell)
    void* loadingTest;  // uint8_t(flags)
    const uint8_t* background;
    uint64_t* tesSlot;
    uint64_t* flagsSlot;
    const uint32_t* grids;
};
void RowPreloadTestSetup(const RowPreloadFakes* f);  // self-test only (nullptr = clear)
void RowPreloadTestGt(int state);                    // self-test only: 1 calm, 2 frozen, 0 unknown
void RowPreloadTestRequest(uint64_t manager, uint64_t world, int32_t x, int32_t y);  // self-test only: the redirected call
struct RowPreloadTestCounts {
    uint64_t requests, dupes, loaded, already, stale, noCell, attached, hits, unused, skipBusy, skipSettle, skipFrozen, skipTail,
        skipUnsafe, cleared;
    uint32_t pending;
};
RowPreloadTestCounts RowPreloadTestRead();  // self-test only
// npcs/ot_frame_trim.cpp (OtFrameTrim, public since 1.3.0): the OT frame's path-builder sleep wakes early (bit 1, equivalent)
// and the node profiler timer returns 0 (bit 2, identical by audit)
bool InstallOtFrameTrim(bool beforeGameCode, int mode);  // start-up only
void SetOtFrameTrim(int mode);                           // live 0..3, once installed
void LogOtFrameTrimStats();                              // one line when the frame-start sleep ran with bit 1
struct OtFrameTrimDiscovery {
    int consumers, requests, polls, lists, timers;  // pattern matches (1 each)
    uint8_t* consumer;      // exe+0x68D4090 frame-start deferred sleep
    uint8_t* timer;         // exe+0x694E170 QPC wrapper
    void** sleepSlot;       // the Sleep import slot
    void** pathObj;         // exe+0x948C200 PathBuilder object pointer
    int32_t* accumulator;   // exe+0x948D0A4 deferred sleep ms
};
bool OtFrameTrimDiscover(const GameModule& game, OtFrameTrimDiscovery* out);  // self-test (no writes)
bool OtFrameTrimTestInstall();                                                // self-test: install on Game()
void OtFrameTrimTestStats(uint64_t* sleeps, uint64_t* early, uint64_t* idle, uint64_t* full);
// npcs/old_window_show.cpp (OldWindowNullShowSkip, S-156): the old loop's ShowWindow(NULL, SW_SHOW) ~55 times a second
// answered as Windows does (FALSE, last error 1400) without entering win32k; other handles passed on unchanged
bool InstallOldWindowNullShowSkip(bool beforeGameCode, int on);  // start-up only
void SetOldWindowNullShowSkip(int on);                           // live 0 / 1, once installed
void LogOldWindowNullShowSkipStats();                            // after a minute, then every 15 minutes
bool OldWindowNullShowSkipDiscover(const GameModule& game, uint8_t** site);  // self-test (no writes): the call site
bool OldWindowNullShowSkipTestInstall();                                     // self-test: install on Game()
void OldWindowNullShowSkipTestStats(uint64_t* skipped, uint64_t* passed);
// npcs/loose_miss_cache.cpp (LooseMissCache, public since 1.3.0): the file finder's failed loose voice-file checks remembered
bool InstallLooseMissCache(bool beforeGameCode, int mode);  // start-up only
void SetLooseMissCache(int mode);                           // live 0/1, once installed
void LogLooseMissCacheStats();                              // one line when it answered from memory
struct LooseMissDiscovery {
    int finds;          // pattern matches (1)
    uint8_t* find;      // exe+0x68D0270 file finder's find
    void** slot;        // the _access import slot
};
bool LooseMissDiscover(const GameModule& game, LooseMissDiscovery* out);  // self-test (no writes)
bool LooseMissTestInstall();
bool LooseMissTestVoicePath(const char* path);  // the cached family (voice paths)
void LooseMissTestStats(uint64_t* cached, uint64_t* stored);
// menus/menu_file_cache.cpp (MenuFileCache, menufile 2026-11-25): the menu XML loader's output kept per path
bool InstallMenuFileCache(bool beforeGameCode, int mode);  // start-up only
void SetMenuFileCache(int mode);                           // live 0/1 (lab 0..2), once installed
void LogMenuFileCacheStats();                              // one line when files were read or copied
bool MenuFileCacheInstalled();                             // its stub is in (OldRowsSlim uses it too)
// menus/old_rows_slim.cpp (OldRowsSlim, conts 2026-12-25): the container menu's text without the rows' ten inner tiles
bool InstallOldRowsSlim(int mode);                         // start-up, after InstallMenuFileCache (its stub; nothing else is patched)
void SetOldRowsSlim(int mode);                             // live 0/1 (lab 0..2): the next open
void LogOldRowsSlimStats();                                // one line when a container menu's text was read
void OldRowsSlimText(const char* path, char* data, uint32_t* len);  // the stub: may shorten the text in place
void OldRowsSlimTestKnown(uint32_t len, uint64_t hash, uint32_t cutLen, uint64_t cutHash);  // self-test: one made-up text (len 0 = none)
uint64_t OldRowsSlimTestHash(const char* text, size_t len);
void OldRowsSlimTestGame(uint32_t* len, uint64_t* hash, uint32_t* cutLen, uint64_t* cutHash);  // the game's own file
void OldRowsSlimTestStats(uint64_t* cut, uint64_t* other);
struct MenuFileDiscovery {
    int sites;          // call-site pattern matches (1)
    uint8_t* call;      // exe+0x66F9024 the file get's call of the loader
    uint8_t* loader;    // exe+0x66F8950
    uint8_t* opNew;     // exe+0x4702CB0 the game's operator new
};
struct MenuFileStats {
    uint64_t hits, misses, stored, passed, compared, different;
    size_t bytes;
    bool full;
};
bool MenuFileDiscover(const GameModule& game, MenuFileDiscovery* out);  // self-test (no writes)
bool MenuFileTestInstall();
bool MenuFileTestPath(const char* path);      // the cached family (Data\Menus\..., Menus\...)
void* MenuFileTestHook();                     // the stub's target
void MenuFileTestSetFns(void* loader, void* opNew);  // self-test: fakes for the stock loader and operator new
void MenuFileTestStats(MenuFileStats* s);
// npcs/power_attack_anim_keep.cpp (PowerAttackAnimKeep): the animation release leaves a power-attack entry in the map at count 0
bool InstallPowerAttackAnimKeep(bool beforeGameCode, int mode);  // start-up only; the lab build installs at 0 too
void SetPowerAttackAnimKeep(int mode);                            // live 0/1, once installed
void LogPowerAttackAnimKeepStats();                               // one line when files were left loaded
struct PowerAttackAnimKeepDiscovery {
    int releases, purges;  // pattern matches (1 each)
    uint8_t* site;         // exe+0x67EC8E3: the release's re-read of the count (8 bytes)
    uint8_t* purge;        // exe+0x67E74E6: the loading purge's rule for a count-0 entry
    uint8_t* getter;       // exe+0x67E2580: the group of a sequence
    uint8_t* destroy;      // exe+0x67E51F0: an entry's destruction
};
bool PowerAttackAnimKeepDiscover(const GameModule& game, PowerAttackAnimKeepDiscovery* out);  // self-test (no writes)
bool PowerAttackAnimKeepTestInstall();
uint32_t PowerAttackAnimKeepTestCount(const uint8_t* entry);  // the hook, called directly
uint64_t PowerAttackAnimKeepKept();
// guards/preplaced_record_guard.cpp (PrePlacedRecordGuard, S-072): an adoption whose GUID record is missing or without value
// gets the record made by the game's own Send_State handler and goes on (mode 1); a cancelled pairing, or mode 2, leaves as
// for a missing level instead of spawning into no record (crash)
struct PrePlacedRecordGuardInfo {
    int matches;          // pattern matches (1)
    int sendStateMatches; // the record maker's pattern matches (1)
    int flowCmdMatches;   // flow commands that give the string copy and the cancel test (>= 1, all agreeing)
    int mode;             // installed: 1 recreate, 2 old exit only
    uint8_t* adopt;       // exe+0x472EFB0: the adoption
    uint8_t* site;        // exe+0x472F0EC: jz after the GUID lookup (patched to the first stub)
    uint8_t* nullSite;    // exe+0x472F112: jz when the found record has no value (patched to the second stub)
    uint8_t* recheck;     // exe+0x472F10C: the record checks, where a stub continues with r15 = the new slot
    uint8_t* restore;     // exe+0x472F4B0: the exit's r15 / r13 restores (the level-missing exit is 0x10 further)
    uint8_t* spawn;       // exe+0x472F1E8: the spawn branch with no record (xor r15d,r15d)
    uint8_t* hash;        // exe+0x0E1D570: the adoption's GUID hash
    uint8_t* findId;      // exe+0x1070E90: the adoption's record look-up
    uint8_t* sendState;   // exe+0x4732370: Send_Oblivion_State_Pre_Placed_Actors' handler (nullptr: not found)
    uint8_t* strCopy;     // exe+0x3F1D240: the game's std::string copy (nullptr: not found)
    uint32_t cancelOff;   // the pairing entry's cancel byte (0x12)
    uint8_t* stub;        // the first stub (installed only)
    uint8_t* nullStub;    // the second stub (installed only)
    uint64_t recreated;   // records made (installed only)
    uint64_t exits;       // adoptions sent to the exit (installed only)
};
bool InstallPrePlacedRecordGuard(bool beforeGameCode, int mode, int labDrop);  // start-up only; mode 0 off, 1, 2
void LogPrePlacedRecordGuardStats();                                           // one line when the counts changed
bool PrePlacedRecordGuardDiscover(const GameModule& game, PrePlacedRecordGuardInfo* out);  // self-test (no writes)
bool PrePlacedRecordGuardState(PrePlacedRecordGuardInfo* out);                              // installed state
// streaming/head_cancel_nowait.cpp (HeadCancelNoWait, S-057): the composite child loop's call of the task cancel goes
// through a stub; a running QueuedHead child of a cancelled character load is held and finished later on the same thread
constexpr int kHeadCancelMax = 16;  // children held at once (then the stock wait); held and finished on the OblivionThread only
struct HeadCancelCtx {
    using CancelFn = uint64_t (*)(uint64_t mgr, uint64_t task);
    CancelFn cancel = nullptr;           // the task cancel (exe+0x67E0E00): finishes a task in state 5
    const void* headVt = nullptr;        // QueuedHead's vtable
    const void* compositeVt[8] = {};     // the QueuedReference-family vtables (slot 3 = the composite cancel)
    int composites = 0;
    int mode = 0;                        // 0 = never hold (stock)
};
struct HeadCancelNoWaitInfo {
    int matches;                         // loop*100 + composite*10 + worker run (111)
    uint8_t* loop;                       // exe+0x67E6610: the child loop
    uint8_t* site;                       // exe+0x67E6658: its call of the task cancel (patched)
    uint8_t* cancel;                     // exe+0x67E0E00: the task cancel
    uint8_t* composite;                  // exe+0x67E66E0: the composite cancel
    uint8_t* workerRun;                  // exe+0x67E0F20: the worker's run step
    const void* headVt;                  // exe+0x8646C30
    const void* compositeVt[8];
    int composites;                      // QueuedReference / Tree / Character / Creature (4)
    int playerSkipped;                   // QueuedPlayer found and left out (1; review M1)
    uint8_t* stub;                       // installed only
};
bool InstallHeadCancelNoWait(bool beforeGameCode, int mode);  // start-up only
void LogHeadCancelNoWaitStats();                              // one line when the counts changed
bool HeadCancelNoWaitDiscover(const GameModule& game, HeadCancelNoWaitInfo* out);  // self-test (no writes)
bool HeadCancelNoWaitState(HeadCancelNoWaitInfo* out);                              // installed state
struct HeadCancelTest;                                        // self-test: the decision and the drain with fakes
HeadCancelTest* HeadCancelTestNew(HeadCancelCtx* api);
void HeadCancelTestFree(HeadCancelTest* t);
uint64_t HeadCancelTestStep(HeadCancelTest* t, uint64_t mgr, uint8_t* child, uint8_t* parent);  // the hook's body
int HeadCancelTestDrain(HeadCancelTest* t);
int HeadCancelTestHeld(HeadCancelTest* t);
uint64_t HeadCancelTestDeferred(HeadCancelTest* t);
uint64_t HeadCancelTestFull(HeadCancelTest* t);
void HeadCancelTestOnOt(HeadCancelTest* t, int onOt);      // the calling thread counts as the OblivionThread (1) or not (0)
uint64_t HeadCancelTestFaceCacheSet(HeadCancelTest* t);     // refused: the NPC's face cache was set
uint64_t HeadCancelTestOffOt(HeadCancelTest* t);            // refused: not on the OblivionThread
struct PrePlacedRecordGuardFakes {  // self-test: game functions and mode for PrePlacedRecordGuardTestRecreate
    void* sendState;
    void* strCopy;
    void* hash;
    void* findId;
    int mode;
};
void** PrePlacedRecordGuardTestRecreate(const PrePlacedRecordGuardFakes* f, const uint8_t* entry, const void* name,
                                        const uint8_t* guid, void* map, bool nullValue);
// streaming/flow_overlaps_once.cpp (FlowOverlapsOnce): overlap updates inside a pre-placed actor's adoption run once at its end
bool InstallFlowOverlapsOnce(bool beforeGameCode, int mode);  // start-up only; the lab build installs at 0 too
// guards/rider_bind_guard.cpp (RiderBindGuard, S-073): horse sequence items pointing into a dying rider controller's blend
// array are set to null (the game's unbound state) before the game frees it (its destructor or its reset; OT only); the
// nulled items hold a sentinel during later StoreTargets calls (stock's branch choice)
struct RiderBindGuardInfo {
    int matches;           // StoreTargets' rider step found (1)
    uint8_t* store;        // exe+0x67DB9C0: NiControllerSequence::StoreTargets
    uint8_t* riderStore;   // exe+0x67DC2BF: its store of the rider's blend pointer
    uint8_t* sites[16];    // its direct calls (4 in build 19115871)
    size_t nSites;
    void** mttVt;          // exe+0x86452D8: NiMultiTargetTransformController
    void** seqVt;          // exe+0x86478C0: BSAnimGroupSequence
    uint8_t* mttDtor;      // exe+0x67D7300: the controller's deleting destructor (original slot 0)
    uint8_t* seqDtor;      // exe+0x67EE5D0: BSAnimGroupSequence's deleting destructor (original slot 0)
    uint8_t* reset;        // exe+0x6853790: the controller's reset (frees and reallocates its blend array; nullptr: not found)
    uint8_t* resetSite;    // exe+0x67F0D17: its one direct call (in exe+0x67F0C90)
    uint8_t* stub;         // the call stub (installed only)
    uint64_t nulled;       // items cleared (installed only)
    uint32_t noted;        // sequences noted now (installed only)
};
bool InstallRiderBindGuard(bool beforeGameCode, bool enabled);  // start-up only
void SetRiderBindGuard(bool enabled);                             // live: the nulling on / off (sequences stay noted)
void LogRiderBindGuardStats();                                    // one line when the count changed
bool RiderBindGuardDiscover(const GameModule& game, RiderBindGuardInfo* out);  // self-test (no writes)
bool RiderBindGuardState(RiderBindGuardInfo* out);                              // installed state
void* RiderBindGuardGroupSeqDtor(void* const* vtable);  // BSAnimGroupSequence's slot 0 as the game has it (AnimTeardownParallel's check)
void RiderBindGuardTestSetup(void* mttVt, void* seqVt, void* fakeStore, void* fakeMttDtor, void* fakeSeqDtor, void* fakeReset);  // self-test
uint64_t RiderBindGuardTestStore(void* seq, void* root);
void* RiderBindGuardTestMttDtor(void* mtt, uint32_t flags);
void* RiderBindGuardTestSeqDtor(void* seq, uint32_t flags);
uint32_t RiderBindGuardTestNoted();
void RiderBindGuardTestReset(void* mtt);
void RiderBindGuardTestOnOt(bool onOt);   // the calling thread counts as the OblivionThread or not
uint64_t RiderBindGuardTestOffOt();       // items left off the OblivionThread
const void* RiderBindGuardTestSentinel();
// guards/arms_after_swim.cpp (ArmsAfterSwimFix, S-100, issue #37): the first-person arm pitch's after-swim blend (the
// player controller's rotation update) returns toward the normal pose and ends there (a 26-byte jump to a stub in that
// block), and looking down ends it (the down branch's jbe re-pointed to a small stub).
struct GameModule;
struct ArmsAfterSwimInfo {
    uint8_t* block = nullptr;   // the blend block (cmp byte [rdi+flag],0 ...)
    uint8_t* site = nullptr;    // +0x29: the test (26 bytes; the one patched)
    uint8_t* back = nullptr;    // +0x43: the blend step
    uint8_t* normal = nullptr;  // +0x85: the normal pose
    uint8_t* setter = nullptr;  // the block's jmp target after the game's step (the root's setter)
    uint8_t* downPose = nullptr;// +0xE5: the down-pose code (P <= 0)
    uint8_t* downJbe = nullptr; // the down branch's jbe (0F 86 rel32; rel32 re-pointed)
    uint8_t* getRoot = nullptr; // the first-person mesh root's getter
    uint8_t* k = nullptr;       // the game's 1/90
    double kValue = 0;
    uint32_t flagOff = 0, upOff = 0, speedOff = 0, rotOff = 0;
    size_t matches = 0, downMatches = 0;
};
bool InstallArmsAfterSwimFix(bool beforeGameCode);  // start-up only (installed off; SetArmsAfterSwimFix switches it)
void SetArmsAfterSwimFix(bool on);                  // live: off = the game's own test, bit for bit
void LogArmsAfterSwimStats();                       // one line when the counts changed
bool ArmsAfterSwimDiscover(const GameModule& game, ArmsAfterSwimInfo* out);  // self-test (no writes)
size_t ArmsAfterSwimBuildStub(uint8_t* code, void* data, const uint8_t* back, const uint8_t* normal, const uint8_t* setter,
                              uint32_t flagOff, uint32_t upOff, uint32_t speedOff);  // the blend stub's bytes (self-test: landing pads)
size_t ArmsAfterSwimBuildDownStub(uint8_t* code, void* data, const uint8_t* down, uint32_t flagOff);  // the down stub's bytes
bool ArmsAfterSwimInstalledInfo(uint8_t** site, uint8_t** stub, uint8_t** downJbe);
// guards/scene_clock_carry.cpp (SceneClockCarry, S-116, GitHub #66): the old engine's float32 scene clock (T += dt at two
// sites of its world update) is advanced in double precision from 2^17 s on (21-byte calls to a stub), so dt is no longer
// rounded away on long saves (doors stuck after ~145 h of in-world time).
struct GameModule;
struct SceneClockCarryInfo {
    uint8_t* sites[2] = {};     // movss xmm1,[T]; addss xmm1,xmm8; movss [T],xmm1 (21 bytes each; patched to call + nops)
    float* t = nullptr;         // the clock (a .data global)
    uint8_t* saveLoad[2] = {};  // mov r8d,4; lea rdx,[T]; call: the TES block's load read and save write (in address order)
    size_t siteMatches = 0, saveLoadMatches = 0;
};
bool InstallSceneClockCarry(bool beforeGameCode);  // start-up only (installed off; SetSceneClockCarry switches it)
void SetSceneClockCarry(bool on);                  // live: off = the game's own add, bit for bit
void LogSceneClockCarryStats();                    // one line when the clock was taken from the game's value (load, reset)
bool SceneClockCarryDiscover(const GameModule& game, SceneClockCarryInfo* out);  // self-test (no writes)
size_t SceneClockCarryBuildStub(uint8_t* code, void* data, float* t);  // a site's stub (131 bytes; called, ends in ret)
bool SceneClockCarryInstalledInfo(uint8_t** sites, uint8_t** stub, float** t, void** data);
// menus/list_row_release.cpp (ListRowStaleHighlightFix; game bug fix): the engine's list rows clear their "shown as
// selected" byte at a reset without telling the entry widget, so an entry put away while selected comes back lit for its
// next item (Alchemy's Filters reopened with a gamepad: stale lit rows). The reset now sends such an entry the engine's
// own "selection changed: no" first.
struct ListRowReleaseSites {
    uint8_t* clear;    // the reset's `mov byte ptr [row+shown],0`
    uint8_t* release;  // the engine's "entry released" notifier the reset goes on to
    uint8_t* notify;   // the engine's "selection changed" notifier (entry widget, selected)
    uint32_t shownOff, widgetOff;
};
struct ListRowReleaseInfo {
    uint8_t* site;     // the instruction, now `call stub` + a 2-byte nop
    uint8_t* stub;
    void* shared;      // the on flag and the counter the stub uses
    uint8_t* notify;
    uint32_t shownOff, widgetOff;
    bool enabled;
    uint64_t told;     // "not selected" sent at a reset
};
bool ListRowReleaseDiscover(const GameModule& game, ListRowReleaseSites* out, const char** why = nullptr);  // patterns and checks only
bool ApplyListRowStaleHighlightFix();                // start-up (one instruction in the rows' reset)
void SetListRowStaleHighlightFixEnabled(bool enabled);  // switchable live; off = the reset as the game has it
void LogListRowStaleHighlightFixStats();             // one line when the count changed
bool ListRowStaleHighlightFixInfo(ListRowReleaseInfo* out);
bool ListRowReleaseSetNotifierForTest(void* notify); // self-test: a fake notifier in the stub (nullptr = the engine's)
// guards/crime_block_overflow.cpp (CrimeBlockOverflowFix, S-149, #89): the save's crime block, whose length is 16 bits
struct CrimeBlockInfo {
    uint8_t *reader = nullptr, *length = nullptr, *writer = nullptr;             // the game's three functions
    uint8_t *loadCall = nullptr, *lengthCall = nullptr, *writeCall = nullptr;    // the calls that go through us
    uint8_t** saveLoad = nullptr;                                                // the global with the save / load object
    bool loadInstalled = false, saveInstalled = false;
};
struct CrimeBlockCounters {
    uint64_t cutLoads, exactSaves, cutSaves;  // blocks loaded without what is not in them; saved whole / without the oldest
};
struct CrimeBlockParse {
    bool fits;                    // everything the block claims is inside it
    int listsSeen;                // lists whose count is inside it
    uint32_t claimed[6], kept[6];  // crimes per list
    uint32_t bytes;               // of the corrected block
};
// guards/no_monitor_guard.cpp (NoMonitorCrashFix, #124): two reads of the engine's monitor list (FDisplayMetrics::MonitorInfo) that
// did not check the index: the window clamp (exe+0x475A337) and the windowed resolution limit (exe+0x31AE2A3)
struct NoMonitorSites {
    uint8_t *clampSite = nullptr, *clampResume = nullptr, *clampSkip = nullptr;  // the clamp's 11 replaced bytes, after them, "fits" branch
    int clampData = 0, clampNum = 0;                                              // frame offsets (rbp) of MonitorInfo.Data / Num
    uint8_t *limitFunction = nullptr, *limitSite = nullptr, *limitResume = nullptr;
    uint8_t* limitMetrics = nullptr;                                              // the limit's function-static FDisplayMetrics
};
struct NoMonitorInfo {
    uint8_t *clampSite, *clampStub, *limitSite, *limitStub;
    void* shared;
    bool on;
    uint64_t clampSkips, limitPrimary;
};
bool NoMonitorDiscover(const GameModule& game, NoMonitorSites* out, const char** whyClamp, const char** whyLimit);  // no writes
size_t NoMonitorBuildClampStub(uint8_t* buf, const NoMonitorSites& site, void* shared, const void* resume, const void* skip);
size_t NoMonitorBuildLimitStub(uint8_t* buf, const NoMonitorSites& site, void* shared, const void* resume, const void* metrics);
bool InstallNoMonitorCrashFix();                  // start-up (installed off; SetNoMonitorCrashFix switches it)
void SetNoMonitorCrashFix(bool on);               // live
void LogNoMonitorCrashFixStats();                 // a line when a check acted
bool NoMonitorCrashFixInfo(NoMonitorInfo* out);
bool InstallCrimeBlockOverflowFix(bool beforeGameCode);  // start-up only (installed off; SetCrimeBlockOverflowFix switches it)
void SetCrimeBlockOverflowFix(bool on);                  // live: off = the game's functions, called as they are
bool CrimeBlockDiscover(const GameModule& game, CrimeBlockInfo* out, const char** whyLoad, const char** whySave);  // no writes
bool CrimeBlockInstalledInfo(CrimeBlockInfo* out, CrimeBlockCounters* counters);  // true = both halves installed
void CrimeBlockTestSetup(void* read, void* length, void* write, void* saveLoad, bool on);  // self-test only: fakes
void CrimeBlockTestLoadReturn(const void* from);  // self-test only: the address the load call is taken to return to
void CrimeBlockTestRead(void* manager, uint32_t len);                                      // self-test only
uint16_t CrimeBlockTestLength(void* manager);                                              // self-test only
void CrimeBlockTestWrite(void* manager);                                                   // self-test only
CrimeBlockParse CrimeBlockTestParse(const uint8_t* block, uint32_t len, uint32_t extra, uint8_t* out);  // self-test only
// guards/cloud_empty_layer.cpp (CloudEmptyLayerFix, S-118): the clouds' second layer with a coverage of 0 stays empty
bool InstallCloudEmptyLayerFix(bool beforeGameCode);  // start-up only (installed off; SetCloudEmptyLayerFix switches it)
void SetCloudEmptyLayerFix(int mode);                 // live: 0 = the game's values, bit for bit; 1; 2 (for tests)
void CloudEmptyLayerTick();                           // monitor thread, every second: a few log lines per session
const char* CloudLayerFind(const GameModule& game, uint8_t** fill);  // nullptr = found (no writes)
uint64_t CloudLayerTestFingerprint();                 // self-test: of a set made in the test
int CloudLayerTestLogic();                            // self-test: the rule on that set; 0 = all passed
int CloudLayerTestTickCalls();                        // self-test: one round of the monitor thread; how often it called FName's constructor
// guards/compass_heading.cpp (CompassMountedHeadingFix, S-105): mounted in third person, the HUD compass's heading is taken
// from the camera at the moment the controller sets the compass offset (the game mixes the old engine's horse heading with
// the Unreal horse's yaw, two samples of a turning horse: the compass shook).
struct CompassHeadingInfo {
    uint8_t* setter = nullptr;        // VHUDMainViewModel's compass setter (value = H + offset)
    uint8_t* bridgeJmp = nullptr;     // the bridge's tail jmp to the setter (E9 rel32; re-pointed)
    uint8_t* offsetFn = nullptr;      // VAltarPlayerController's compass offset function
    uint8_t* tailCall = nullptr;      // its third-person call of the offset setter (E8 rel32; re-pointed)
    uint8_t* zeroCall = nullptr;      // its first-person call (offset 0; re-pointed)
    uint8_t* offsetSetter = nullptr;  // the offset setter
    uint8_t* isValid = nullptr;       // FWeakObjectPtr::IsValid (the function's call)
    uint8_t* weakGet = nullptr;       // FWeakObjectPtr::Get
    uint8_t* playerSlot = nullptr;    // the old engine's player singleton (.data)
    uint8_t* lookFn = nullptr;        // the player's heading-with-look vfunc
    uint32_t valueOff = 0, offsetOff = 0, povOff = 0, pawnOff = 0, camOff = 0, vmOff = 0, rootOff = 0, quatOff = 0;
    uint32_t cellOff = 0, interiorOff = 0, lookOff = 0, rotZOff = 0, vfOff = 0;
    size_t setterMatches = 0, offsetFnMatches = 0, hudMatches = 0;
};
struct CompassSample {                // one reading at the offset function (game thread)
    double pawnYaw = 0, camYaw = 0;   // the pawn's / camera's root world yaw (degrees, -180..180)
    float look = 0, rotZ = 0;         // the old engine player's look offset and heading (radians)
    uint8_t pov = 0, verdict = 0;     // POV (0 = first person); pawn class: 1 player character, 2 other, 0 not known
    bool vmOk = false, playerOk = false, interior = false;
};
bool InstallCompassMountedHeadingFix(bool beforeGameCode);  // start-up only (installed off; SetCompassMountedHeadingFix switches it)
void SetCompassMountedHeadingFix(bool on);                  // live: off = the game's values, bit for bit
void CompassMountedHeadingTick();                           // monitor thread, every second: the name pool (until found)
void LogCompassMountedHeadingStats();                       // monitor thread (stats interval): a line when the counts changed
bool CompassHeadingDiscover(const GameModule& game, CompassHeadingInfo* out);  // self-test (no writes)
bool CompassHeadingTestTick();                              // self-test: one round takes the name table
bool CompassHeadingInstalledInfo(uint8_t** stub);
double CompassYawFromQuat(double x, double y, double z, double w);  // FQuat::Rotator's yaw in degrees
float CompassTargetHeading(double camYaw, double lookRad, float offset);  // the heading passed to the setter, [0, 360)
// guards/horse_turn_deadband.cpp (HorseTurnDeadBand, S-105): the ridden horse's turn target (VHorseMovementComponent's
// ComputeOrientToMovementRotation, one vtable slot) gets play of the band's width around the horse, for the player's horse
// in gamepad mode only (a gamepad stick's small movements made the horse zigzag).
struct HorseTurnInfo {
    uint8_t* physRot = nullptr;   // UCharacterMovementComponent::PhysicsRotation
    uint8_t* horseCo = nullptr;   // VHorseMovementComponent::ComputeOrientToMovementRotation (the slot's original)
    uint8_t* horsePr = nullptr;   // VHorseMovementComponent::PhysicsRotation (calls physRot)
    uint8_t* horseAiv = nullptr;  // VHorseMovementComponent::AddInputVector (keeps the raw input vector; read only)
    void** slot = nullptr;        // the horse's vtable slot holding horseCo
    void** vtable = nullptr;      // slot - coDisp
    uint32_t ownerOff = 0, controllerOff = 0, coDisp = 0, gdrDisp = 0, accelOff = 0;
    uint32_t rawInputOff = 0;     // the component's copy of the raw input vector (X, Y, Z doubles)
    uint32_t inputTypeOff = 0;    // UCommonInputSubsystem::CurrentInputType (the band applies only in gamepad mode)
    uint32_t prDisp = 0;          // the horse's PhysicsRotation slot - vtable (== the base PhysicsRotation's slot elsewhere)
    size_t physRotMatches = 0;
    int horseCoMatches = 0, horsePrMatches = 0, slotHits = 0, horseAivMatches = 0, inputTypeMatches = 0;
    int vtableRefs = 0;           // code references (lea) to the table's start (the independent check of vtable)
    int baseTables = 0;           // other tables with the base PhysicsRotation at prDisp whose start code references
    double leaScanMs = 0;         // the time of that check's pass over .text
};
struct HorseTurnTrack {           // the player's horse (game thread)
    double trustUntil = 0;        // the raw input agreed with the game's own target; it counts until this time (seconds; 0 = no)
    double agreedAt = 0;          // when it last agreed exactly (seconds)
};
struct HorseTurnStep {
    bool changed = false;         // false = the game's value, untouched
    double turn = 0;              // changed: the turn to hand back, degrees from the horse's yaw (0 = no turn)
    int state = 0;                // 0 the game's turn, 1 held within the play, 2 stops the band short, 3 not known (the game's)
};
// the decision (self-test): e = the game's asked turn, rawErr = the raw input's angle from the horse's nose
HorseTurnStep HorseTurnDecide(HorseTurnTrack* t, double e, double rawErr, bool rawValid, double nowSec, int bandDeg);
bool HorseTurnDiscover(const GameModule& game, HorseTurnInfo* out);  // self-test (no writes)
bool InstallHorseTurnDeadBand();                     // one vtable slot (any time; start-up in practice)
void SetHorseTurnDeadBand(int degrees);              // live: 0 = the game's value, bit for bit
void HorseTurnDeadBandTick();                        // monitor thread, every second: the name pool (until found)
void LogHorseTurnDeadBandStats();                    // a line when the counts changed
bool HorseTurnTestTick();                                   // self-test: one round takes the name table
bool HorseTurnInstalledInfo(void*** slot, void** hook);
void NoteHorseTurnDeadBandIni(int read);             // a log line once per out-of-range value read from the ini (any thread)
// self-test only: the real hook on fake objects (HorseTurnTestBegin saves the state and sets the fakes; End restores it)
struct HorseTurnTestRig {
    HorseTurnInfo d;              // offsets the fakes use (ownerOff, controllerOff, gdrDisp, accelOff, rawInputOff, inputTypeOff)
    void* orig = nullptr;         // stands in for the game's ComputeOrientToMovementRotation
    const uint8_t* pool = nullptr;   // a fake name pool (nullptr: not found yet)
    const uint8_t* input = nullptr;  // a fake CommonInputSubsystem (nullptr: not found yet)
    int band = 0;
};
void* HorseTurnTestBegin(const HorseTurnTestRig& rig);  // returns the hook
void HorseTurnTestSet(const uint8_t* input, int band);  // between calls
void HorseTurnTestEnd();
double HorseTurnTestWrap(double x);                     // the file's Wrap180
// guards/furniture_standup.cpp (FurnitureStandUpFix, S-074): a character left seated with a pending stand-up (sit state 5,
// its state machine in the main state) is led through the game's own seated state to its stand-up.
struct GameModule;
struct FurnitureStandUpInfo {
    uint8_t* thunk = nullptr;       // VPairedCharacter.IsDocked's exec function
    uint8_t* site = nullptr;        // its call of the getter (E8, the one patched)
    uint8_t* getter = nullptr;      // VPairedCharacter::IsDocked (mov rcx,[rcx+dock]; jmp)
    uint8_t* dockGetter = nullptr;  // VDockingPairingComponent::IsDocked
    uint32_t dockOff = 0, weakOff = 0, stateOff = 0;
    int thunks = 0;                 // candidates of the thunk's shape
};
bool InstallFurnitureStandUpFix(bool beforeGameCode, bool enabled);  // start-up only
void SetFurnitureStandUpFix(bool enabled);                             // live: the game's answer again when off
void LogFurnitureStandUpStats();                                       // one line when the counts changed
bool FurnitureStandUpDiscover(const GameModule& game, FurnitureStandUpInfo* out);  // self-test (no writes)
void FurnitureStandUpTestSetup(void* fakeGetter, void* fakeFname, uint8_t* fakeArray, uint32_t dockOff, uint32_t weakOff,
                               uint32_t stateOff);  // self-test: fakes instead of the game's
uint8_t FurnitureStandUpTestAsk(void* pawn, void* frame);
uint64_t FurnitureStandUpTestApplied();
bool FurnitureStandUpTestResolved();
void SetFlowOverlapsOnce(int mode);                            // live 0/1, once installed
void LogFlowOverlapsOnceStats();                               // one line when adoptions batched since the last one
struct FlowOverlapsDiscovery {
    int adopts, changes, begins;  // pattern matches (1 each)
    uint8_t* adopt;               // exe+0x472EFB0: the level flow's pre-placed actor adoption
    uint8_t* site;                // exe+0x358850F: OnComponentCollisionSettingsChanged's call of UpdateOverlaps
    uint8_t* update;              // exe+0x3092010: USceneComponent::UpdateOverlaps
    uint32_t overlapList;         // UPrimitiveComponent::OverlappingComponents
};
using FlowOverlapsUpdateFn = uint64_t (*)(void* comp, const void* pending, uint64_t doNotifies, const void* atEnd);
using FlowOverlapsAdoptFn = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                         uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
bool FlowOverlapsDiscover(const GameModule& game, FlowOverlapsDiscovery* out);  // self-test (no writes)
bool FlowOverlapsTestInstall();
void FlowOverlapsTestSetFakes(FlowOverlapsAdoptFn adopt, FlowOverlapsUpdateFn update);  // self-test: fake adoption / update
uint64_t FlowOverlapsTestAdopt(uint64_t a1);    // the adoption hook, called directly
uint64_t FlowOverlapsTestRequest(void* comp);   // the patched call, called directly (UpdateOverlaps(comp, nullptr, true, nullptr))
void FlowOverlapsTestCounts(uint64_t* deferred, uint64_t* inPlace, uint64_t* flushed, uint64_t* skipped);
uint32_t FlowOverlapsListOffset();
const uint8_t* FlowOverlapsTestTrampoline();  // self-test: the adoption's first 6 bytes + jmp [rip] back to +6
uint64_t NpcPacingFrame();  // npc_pacing.cpp: its frame counter (counts while NpcCreationPacing's frame hook runs)
// tick_split.cpp (diagnostic TickSplit, [Fixes] HitchLedgerTickSplit, public since 1.2.3, needs HitchLedger=1): the game
// thread's tick time by tick-function kind, ticked class and tick group into OblivionPerfFix-ticksplit.csv.
struct TickSplitFrame {        // from LedgerFrameEnd, every frame
    bool recording, slow;
    uint64_t frame, endUs;
    uint32_t periodUs, actorUs, pairUs;
    uint32_t tgUs[8];
};
struct TickSplitInfoOut {
    bool installed;
    uint8_t *exec, *tickable, *setup, *coll, *latent, *timer, *tickObj, *stream, *region, *tNative, *tDynamic, *tCallback;
    void *execHook, *tickableHook;
};
bool InstallTickSplit(bool beforeGameCode, const wchar_t* dir);  // start-up only, after InstallHitchLedger
void SetTickSplit(bool on);                                      // monitor thread, live
void TickSplitGroup(int group, bool entering);                   // game thread: the ledger's tick-group hook
void TickSplitPreActor();                                        // game thread: OnWorldPreActorTick
void TickSplitFrameEnd(const TickSplitFrame& fr);                // game thread: every frame end
void TickSplitWindowEnd();                                       // game thread: hands a 2 s window to the monitor thread
void TickSplitDrain();                                           // monitor thread: windows and slow-frame rows -> csv
bool TickSplitInfo(TickSplitInfoOut* out);
void TickSplitTestSetup(uint64_t (*clock)(), const wchar_t* path);  // self-test only
void TickSplitTestClose();                                       // self-test only
// menu_open_flash.cpp (MenuOpenFlashFix, issue #5, game bug: the bright wrong frame when the player menu opens; occlusion
// culling off for the menu-open frame; start-up install after ApplyFocusRestoreFix, then live)
struct MenuOpenFlashInfoOut {
    uint8_t* jmpSite;     // RequestCapture's exec thunk jmp (now to requestHook)
    void* request;        // VBackgroundWidgetBase::RequestCapture
    void* processShots;   // UGameViewportClient::ProcessScreenShots (the restore point, every frame)
    void** shotSlots[4];  // its vtable slots (now shotsHook)
    int numShotSlots;
    void** cvarSlot;      // IConsoleVariable* r.AllowOcclusionQueries
    const bool* cvarRef;  // the bool it binds (GOcclusionCullEnabled)
    void* requestHook;
    void* shotsHook;
    bool armed, broken;
};
// menu_close_exposure.cpp (MenuCloseExposureFix, issue #40, game bug: the game view too dark or too bright after the player
// menu closes; from pull request #79 by luisAzcuaga: SetViewTarget's wrapper and the check for the menu's preview box): the
// exposure the world had is kept while the box is shown and put back on the world's first frame after it
struct MenuCloseExposureInfo {
    static constexpr int kChecked = 20;
    uint8_t* fn;         // APlayerCameraManager::SetViewTarget (pattern start)
    int numSlots;        // .rdata slots that hold fn (or the hook, once installed)
    void** firstSlot;
    uint32_t slotOffset; // SetViewTarget's offset in the camera manager's table (the controller's forwarder)
    void* hook;
    uint8_t* call;       // the render thread's call of FViewInfo::UpdatePreExposure, and that function
    uint8_t* update;
    uint32_t eyeState, manager, used, preExposure;  // offsets: view -> state; state -> exposure state, "in use", pre-exposure
    int numChecked;
    const uint8_t* checked[kChecked];  // every place compared with a pattern (self-test)
};
struct MenuCloseExposureCounts {
    uint64_t put = 0, left = 0;     // menu closes: put back; left to the game after all
    uint64_t notUsable = 0;         // menu opens without an exposure to keep (eye adaptation off)
    uint64_t stale = 0;             // frames with the world's view target and the camera still in the box
    uint64_t blind = 0;             // put back without knowing about loading screens
};
bool MenuCloseExposureDiscover(const GameModule& game, MenuCloseExposureInfo* out);  // self-test (no writes, no log)
bool InstallMenuCloseExposureFix(bool beforeGameCode);  // start-up only (one call in the game's code, vtable slots); installed off
void SetMenuCloseExposureFix(bool enabled);   // switchable live; off = the game's functions only
void MenuCloseExposureTick();                 // monitor thread: finds the name table, a [menuexp] line when the counts grew
bool MenuCloseExposureState(MenuCloseExposureInfo* out);
MenuCloseExposureCounts MenuCloseExposureCountsNow();
// self-test only
void MenuCloseExposureTestTarget(void* fakeOrig, const uint8_t* fakePool, void* manager, void* target);
const void* MenuCloseExposureTestBox();
void MenuCloseExposureTestFrame(void* fakeUpdate, void* view, int loading, uint32_t loads);
void* MenuCloseExposureTestHeld(int* phase);  // the buffer that is in no place of the engine's now (kept or spare)
void MenuCloseExposureTestReset(const MenuCloseExposureInfo* offsets);
void MenuCloseExposureTestOn(bool on);
uint64_t MenuCloseExposureTestLeft(int why);
bool InstallMenuOpenFlashFix(bool beforeGameCode);
void SetMenuOpenFlashFix(bool on);
void LogMenuOpenFlashStats();
bool MenuOpenFlashInfo(MenuOpenFlashInfoOut* out);
// self-test only: fakes for the variable (slot, bound bool), RequestCapture and ProcessScreenShots; the caller is the game thread
void MenuOpenFlashTestSetup(void** fakeCvarSlot, const bool* fakeRef, void* fakeRequest, void* fakeShots, uint32_t setOffset,
                            uint32_t getBoolOffset);
void MenuOpenFlashTestAgeRestorePoint(int64_t ms);  // self-test only: the last ProcessScreenShots seen this much earlier
const char* MenuOpenFlashLastBrokenLog();           // self-test only: the last "fix off for this session" line ("" = none)


// stream_churn.cpp (LumenKeepArrayCapacity and UploadMemoryKeep: memory churn while the world streams)
struct StreamChurnFixInfo {
    uint8_t* lumenCall[5];        // ResetAndConsolidate's shrinking calls
    uint8_t* lumenOriginal[5];    // RemoveAt / ResizeShrink
    bool lumenIsRemoveAt[5];
    uint8_t* uploadCall[3];       // EndFrame: small block, big block, fast constant clean-up
    uint8_t* buddyClean;          // FD3D12MultiBuddyAllocator::CleanUpAllocations
    uint8_t* poolClean;           // FD3D12PoolAllocator::CleanUpAllocations
    volatile LONG* minPages;      // d3d12.FastAllocator.MinPagesToRetain
    LONG minPagesOriginal;
    volatile LONG* chaosForce;    // p.Chaos.AccelerationStructureTimeSlicingMaxQueueSizeBeforeForce (PhysicsTreeTimeSlicing)
    LONG chaosForceOriginal;
    volatile LONG* chaosIterations;  // p.IterationsPerTimeSlice (PhysicsTreeTimeSlicing; nullptr if not found)
    LONG chaosIterationsOriginal;
    volatile LONG* chaosCopyBytes;   // p.Chaos.AccelerationStructureTimeSlicingMaxBytesCopy (PhysicsTreeTimeSlicing)
    LONG chaosCopyBytesOriginal;
    void *removeAtHook0, *shrinkHook1, *buddyHook, *poolHook;
    uint8_t* lumenGrowCall;       // PrimitiveGroups grow (nullptr if not found)
    uint8_t* lumenGrowOriginal;   // TArray<80-byte>::ResizeGrow
    void* growHook;
};
// GpuSceneKeepCapacity (GPU scene buffers keep their capacity)
struct GpuSceneFixInfo {
    uint8_t* strideCall[2];       // the instance reserve's first GetDataStrideInFloat4s call in each UpdateBufferState
    uint8_t* strideFn;            // FInstanceSceneShaderData::GetDataStrideInFloat4s
    uint8_t* resizeCall[4];       // ResizeStructuredBufferIfNeeded calls: PrimitiveData x2, InstancePayloadData x2
    uint8_t* resizeFn;            // ResizeStructuredBufferIfNeeded
    uint8_t* thunk;               // the reserve thunk (edi = policy(edi, rsi), then GetDataStrideInFloat4s)
    void* resizeHook;             // void* (void* graphBuilder, void** external, uint32_t numBytes, const wchar_t* name)
    const wchar_t* name[3];       // L"GPUScene.InstanceSceneData", L"GPUScene.PrimitiveData", L"GPUScene.InstancePayloadData"
};
bool ApplyGpuSceneKeepCapacityFix(bool beforeGameCode);
void SetGpuSceneKeepCapacityEnabled(bool enabled);  // switchable live
bool GpuSceneInfo(GpuSceneFixInfo* out);
void GpuSceneTestOriginals(void* stride, void* resize);  // self-test only: fakes for the game's two functions
// beforeGameCode: loaded from DllMain. Otherwise calls are only switched where that is one atomic write.
bool ApplyLumenKeepCapacityFix(bool beforeGameCode);
void SetLumenKeepCapacityEnabled(bool enabled);     // switchable live
// LumenGroupsPrior (part of LumenKeepArrayCapacity): PrimitiveGroups grows go straight to this many entries once a scene
// holds 1/32 of it, while Windows' commit room (available + page file growth, the memory monitor's last sample) stays at
// least minCommitRoomMB above the block; 0 entries = fix 12's doubling alone. Live.
void SetLumenGroupsPrior(int64_t entries, int minCommitRoomMB);
// Self-test only: pretend commit room and available commit (MB; free -1 = same as room); room -1 = the monitor's sample,
// -2 = not known. And set the grow policy's session peak (entries).
void LumenPriorTestCommitRoom(int64_t roomMB, int64_t freeMB);
void LumenGrowTestSetPeak(int32_t entries);
bool ApplyUploadMemoryKeepFix(bool beforeGameCode);
// switchable live; gateLag != 0 (LoadPeakKeepsBack): while off, frames whose game-thread state is not a loading screen keep that lag
void SetUploadMemoryKeep(bool enabled, int keepFrames, int keepPages, int releaseRampFrames, uint32_t gateLag = 0);
int UploadMinPagesNow();   // the fast allocator's page floor (d3d12.FastAllocator.MinPagesToRetain) now; -1 = not found
int UploadPagesKeptNow();  // UploadMemoryKeep's page floor in force (0 = the game's)
const volatile LONG* UploadMinPagesCell();  // the console variable's cell (self-test: the page release guard reads it)
uint32_t UploadKeepLagFor(int keepFrames);  // the frame lag UploadMemoryKeep keeps with this UploadMemoryKeepFrames (0 = the game's)
uint64_t UploadLagTest(uint64_t gameLag);   // self-test: this frame's clean-up lag (UploadLag, the RHI thread's rule)
bool FindChaosTimeSlicing();                      // PhysicsTreeTimeSlicing: locate the console variables (no patching)
void SetChaosTimeSlicing(bool enabled, int sliceIterations, int sliceCopyKB, bool adaptiveCopy);  // switchable live
void LogStreamChurnStats();

// ---- allocator_trim.cpp (CommandAllocatorTrim) ----
struct AllocatorTrimInfoOut {
    uint8_t *obtain, *release, *ctor, *pop, *freeLink, *linkBlocks;
    uint32_t queuesData, queuesInline, pool;
    uint8_t* finalize;
    uint32_t allocOff, queueTypeOff, defaultFlagOff;
};
bool FindAllocatorTrim();
bool InstallAllocatorTrim(bool beforeGameCode);       // three entry detours (counting is always on once installed)
void SetAllocatorTrim(bool enabled, int windowSeconds);  // switchable live
// ---- gpu_pool_keep.cpp (GpuPoolKeepMB): empty D3D12 texture and buffer pools kept up to a budget ----
bool InstallGpuPoolKeep(bool beforeGameCode);  // the 20-frame CleanUpAllocations call sites (start-up only)
void SetGpuPoolKeep(int mb);                    // live budget; 0 = give kept pools back (one per allocator per frame)
void LogGpuPoolKeepStats();
// the budget to apply now: 0 under MemoryRelief or while video memory + the budget is over the DXGI budget (512 MB hysteresis)
bool GameImportIsEnterCriticalSection(const GameModule& game, const uint8_t* slot);  // the exe's import entry of that name
int GpuPoolKeepBudgetNow(int mb, bool relief);  // monitor thread, once a second (LatestGameVram)
int GpuPoolKeepBudgetStep(int mb, bool relief, uint64_t vram, uint64_t vramBudget);  // the same step on given values (self-test)
bool GpuPoolKeepTestDefrag(const GameModule& game, uint32_t* entry, uint32_t* step);  // self-test only: Defrag's +24h / +60h checks
bool GpuPoolKeepTestLockImport(const GameModule& game, uint32_t fnRva);  // self-test only: the lock's import is EnterCriticalSection
uint64_t GpuPoolKeepTestCursorMoves();         // self-test only
bool GpuPoolKeepTestFailed();                  // self-test only: the frame-fence read failed (key off)
int GpuPoolKeepTestDiscover(const GameModule& game, uint32_t* fn, uint32_t* sites, int max);  // self-test only
uint64_t GpuPoolKeepTestDecide(const uint64_t* ages, const uint64_t* sizes, int n, uint64_t avail, uint64_t* keptBytes,
                               int* keptCount);  // self-test only: the frame lag passed to the game's clean-up
void GpuPoolKeepTestCall(void* allocator, uint64_t lag, bool force, void* fakeOrig);  // self-test only
void GpuPoolKeepTestReset();                    // self-test only
uint64_t GpuPoolKeepTestKept();                 // self-test only
uint64_t GpuPoolKeepTestReused();               // self-test only
bool GpuPoolKeepTestInstalled();                // self-test only
// ---- residency_fresh.cpp (ResidencyFreshNew, s089fix): new video memory counts as just used in the residency manager ----
bool InstallResidencyFresh(bool beforeGameCode, int key);  // BeginTrackingObject replaced (start-up only; key 0 = not installed)
void SetResidencyFresh(int key);                 // monitor thread: live switch (0 = the game's own head insert)
bool ResidencyFreshActive();
bool ResidencyFreshHeldRoom();                   // GpuPoolSpareAhead's wake (before its lock): may held spares be stamped now (room rule)
bool ResidencyFreshTouchPool(void* pool, bool held);  // GpuPoolSpareAhead: a spare's heap counts as used now (false: not stamped);
                                                 // held = a spare it holds (lock only tried), else one the game just took
void LogResidencyFreshStats();
bool ResidencyFreshTestFind(const GameModule& game, uint32_t rva[2]);  // self-test: BeginTrackingObject, BeginTrackingResidency
void ResidencyFreshTestTrack(void* mgr, void* obj, bool fresh);        // self-test: the replacement's work on fakes
bool ResidencyFreshTestTouch(void* mgr, void* obj, bool tryOnly);      // self-test
void ResidencyFreshTestSetOn(bool on);                                 // self-test: as if installed and on / not installed
void ResidencyFreshTestSetRoom(int room);                              // self-test: -1 real DXGI sample, 0 no room, 1 room
bool ResidencyFreshTestRoomFor(uint64_t lu, uint64_t lb, uint64_t nu, uint64_t nb, uint64_t size);  // self-test: the room rule
void ResidencyFreshTestHook(void* mgr, void* obj);                     // self-test: the hook's choice (on + room -> fresh)
int ResidencyFreshTestBurst(uint64_t lu, uint64_t lb, uint64_t nu, uint64_t nb, uint64_t size, int maxN);  // self-test: admitted
                                                                       // objects count against one cached sample
// ---- gpu_pool_spare.cpp (GpuPoolSpareAhead): spare D3D12 pools made ahead off the allocator's lock (Epic ue5-main 982b0cbcab) ----
bool InstallGpuPoolSpare(bool beforeGameCode);  // CreateNewPool's vtable slot + the OPF-PoolAhead thread (start-up only)
void SetGpuPoolSpare(bool on, int keepBudgetMB, int quietMs);  // monitor thread: live switch; spares up to half of the keep's
                                                               // budget now; quietMs = GpuPoolSpareQuietMs
uint64_t GpuPoolSpareBytes();                    // bytes the spares hold (GpuPoolKeepMB's budget is reduced by them)
// The OPF-PoolAhead thread and the pool allocators' end hook as a host for other work (s083build: UploadPagePreGrow)
using PoolAheadWorkFn = uint32_t (*)();  // one round on OPF-PoolAhead; returns the ms until it wants to run again
bool InstallPoolAheadHost(bool beforeGameCode, const char* who);  // start-up only; InstallGpuPoolSpare calls it too
void SetPoolAheadWork(PoolAheadWorkFn work);  // the work item (nullptr = none); wakes the thread
void PoolAheadWake();
bool PoolAheadEnterGame();  // our thread is about to call game code: false = the game's end began (call nothing); true: Leave after
void PoolAheadLeaveGame();
bool PoolAheadEnding();     // the device's teardown began (a pool allocator was deleted)
void LogGpuPoolSpareStats();
bool GpuPoolSpareTestDiscover(const GameModule& game, uint32_t* create, uint32_t* slot, uint32_t* poolVtbl, uint32_t* poolInit,
                              uint32_t* tryAlloc, uint32_t* dtor);  // self-test only
void GpuPoolSpareTestSetup(void* orig, const void* vtbl, void* origDtor);  // self-test only: fake CreateNewPool, pool vtable and
                                                                         // allocator destructor, no thread
void* GpuPoolSpareTestCall(void* allocator, uint16_t index, uint32_t minSize, uint32_t type);  // self-test only: the hook
bool GpuPoolSpareTestWork(uint32_t* retryMs = nullptr);  // self-test only: one round of the thread's work
void* GpuPoolSpareTestDtor(void* allocator, uint32_t flags);  // self-test only: the allocator destructor's hook
void GpuPoolSpareTestBusy(bool busy);            // self-test only: as if our thread were in a game call
bool GpuPoolSpareTestEnding();                   // self-test only
bool GpuPoolSpareTestEndTimedOut();              // self-test only: the end's wait ran out (latched)
void GpuPoolSpareTestEndWait(uint32_t ms);       // self-test only: the end's longest wait
bool GpuPoolSpareTestUntouched(void* pool, uint32_t size, uint32_t type);  // self-test only
void GpuPoolSpareTestCounts(uint64_t* taken, uint64_t* made, uint64_t* under, uint64_t* back, uint64_t* noRoom, bool* broken);
// spareup (S-051): the menu spare's 32 MB upload pool made ahead on OPF-PoolAhead (GpuMenuShotSpareUploadAhead, hidden, live)
void SetGpuPoolSpareUploadAhead(bool on, bool relief, bool loadPeak);  // monitor thread; relief = MemoryRelief's own (+ VramDemote);
                                                          // loadPeak = LoadPeakKeepsBack's episode (spareup2)
int GpuPoolSpareUploadBehindScreen(uint64_t bytes);       // spareup2, game thread: behind a loading screen after its load work; answers
                                                          // as below, 5 = UploadMemoryKeep does not keep pools for the session
int GpuPoolSpareUploadAhead(uint64_t bytes);              // game thread: 0 requested, 1 one pending/made, 2 size not seen yet, 3 off,
                                                          // 4 not needed (the game holds a pool of that size: review S2-1)
void GpuPoolSpareUploadDone();                            // game thread: the menu's make issued or its run ended (held one back 2 s later)
int GpuPoolSpareUploadState();                            // 0 none, 1 pending or being made, 2 ready
int GpuPoolSpareUploadScreenFade(double* madeBeforeMs);   // spareup2 fixes, game thread: the requesting screen's fade-in began (S2-1);
                                                          // 0 none, 1 pending (dropped), 2 being made, 3 ready (made that long before)
void GpuPoolSpareUploadScreenBack();                      // game thread: the use climbed back toward the screen's highest (S1-1)
void GpuPoolSpareUploadScreenBegan();                     // game thread: a new loading screen began (S2-2: our thread looks now)
void GpuPoolSpareTestUpCounts(uint64_t* taken, uint64_t* under, uint64_t* made, uint64_t* back);  // self-test only
void GpuPoolSpareTestUpAge(uint64_t ms);                  // self-test only
void GpuPoolSpareTestUpKeep(int hooked, uint32_t freeing);  // self-test only: UploadMemoryKeep's clean-up as if hooked; -1 real
void GpuPoolSpareTestUpMaking(bool making);              // self-test only: a pending upload spare as if being made
void GpuPoolSpareTestUpScreen(int64_t sinceMs, int keepSession);  // self-test only: loading screen up since (ms; 0 none; -1 real); keep 0/1/-1
uint64_t GpuPoolSpareTestUpScreenMade();                  // self-test only: pools made behind a loading screen
int GpuPoolSpareTestReady(const void* allocator);  // self-test only: ready spares (nullptr = all)
void GpuPoolSpareTestEnd();                      // self-test only
void SetAllocatorTrimCopyFloor(int floor);            // copy pool kept at >= floor outside over-budget mode; 0 = off; live
void SetImmediateAllocatorLists(int lists);           // part 2, switchable live; 0/1 = off
// CopyAllocatorShare: monitor thread, with every ini reload (always: lab, every copy). The rules: memory/copy_allocator_share.h
void SetCopyAllocatorShare(bool on, bool always, int copyFloor);
const char* CopyAllocatorShareHookSelfTest();         // self-test only: the three hooks with a made-up game (nullptr = ok)
void SetAllocatorTrimPressure(bool pressure, bool tight);  // over budget -> copy pool, short window; tight -> copy pool
void AllocatorTrimTick();                             // monitor thread, once a second
void LogAllocatorTrimStats();
bool AllocatorTrimInfo(AllocatorTrimInfoOut* out);
void* AllocatorTrimTestStub();                        // the stand-in allocator object (self-test; CmdMemPregrow never records on it)
// CmdMemPregrow (memory/cmd_pregrow.cpp): the direct pool brought to its working size with its command memory, before the first world
void SetCmdMemPregrow(int requested, bool poolsFound, bool beforeGameCode, int giveBackHeadroomMB, const wchar_t* iniPath);  // start-up: 0 off, 1 automatic size, else the size
void CmdMemPregrowTick(void* device, uint64_t deviceAgeMs);  // allocator_trim.cpp, once a second
void CmdMemPregrowFrame();  // game thread, once per frame (NpcCreationPacing's frame hook): sees the first loading screen for the pass
const void* NpcPacingMaxTickHookCode();  // npc_pacing.cpp: MaxTickRateHook (CmdMemPregrow self-test)
void CmdMemGiveBackTick(void* device);   // allocator_trim.cpp, once a second, on the trim's own thread: the one trim of the direct pool
struct CmdMemTrimOut {
    int swapped = 0, freeReal = 0;
    double releaseMs = 0, longestOneMs = 0;
};
int CmdMemTrimDirect(void* device, int64_t keepFree, int maxSwap, CmdMemTrimOut* out);  // allocator_trim.cpp: CommandAllocatorTrim's pass on the direct pool
void CmdMemDirectStats(int64_t* real, int64_t* inFlight, int64_t* peakEver);  // allocator_trim.cpp
bool AllocatorTrimFailed();              // allocator_trim.cpp: an exception in a trim pass: the pools are not to be touched again
const char* CmdPregrowSelfTest();                     // self-test of the pool handling and the gates (nullptr = ok)
void* CmdMemPopDirect(void* device);     // allocator_trim.cpp: a free direct allocator wrapper off the pool, nullptr if none
void* CmdMemObtainDirect(void* device);  // allocator_trim.cpp: the engine's obtain, uncounted
void CmdMemReleaseDirect(void* device, void* wrapper);  // allocator_trim.cpp: the engine's release (Reset, back to the pool), uncounted
void* CmdMemD3dOf(void* wrapper);        // allocator_trim.cpp: the wrapper's D3D12 allocator
int64_t CmdMemDirectCreated();           // allocator_trim.cpp: direct allocators the engine has made
uint64_t CmdMemLastObtainMs();           // allocator_trim.cpp: GetTickCount64 of the last obtain of any pool
uint64_t CmdMemDeviceAgeMs();            // allocator_trim.cpp
const char* AllocatorTrimSelfTest();                  // self-test of the give-back (obtain between passes) and the latch
bool StreamChurnInfo(StreamChurnFixInfo* out);
void StreamChurnTestOriginals(void* removeAt0, void* shrink1, void* buddy, void* pool, void* grow);  // self-test only

// physics_flush.cpp (PhysicsFlushParallel: the catch-up of collision changes after a physics tree rebuild on two threads)
struct PhysicsFlushInfoOut {
    uint8_t* flush;               // FPBDRigidsEvolutionBase::FlushAsyncAccelerationQueue
    uint32_t data, num, internalCopy, externalCopy, stamp;  // evolution offsets
    uint32_t removeSlot, updateSlot;                        // collection vtable slots
    uint32_t hasBounds, bounds, gtParticle, unique;         // particle container offsets
    const uint8_t* dynamicTreeFlag;                         // p.Chaos.AccelerationStructureUseDynamicTree
    const uint8_t *query, *sim;                             // the handle's filter helpers
    const uint8_t* step;                                    // ComputeIntermediateSpatialAcceleration (nullptr: not found)
};
bool FindPhysicsFlush();                          // locate the function (no patching); false = unavailable (logged)
bool InstallPhysicsFlush(bool beforeGameCode);    // entry detours (flush + physics step) and the helper thread, once
bool PhysicsStepHooked();                         // the step detour is in place (PhysicsTreeTimeSlicing's adaptive copy slice)
void SetPhysicsCopyAdaptive(volatile LONG* var, LONG normal, LONG boost, bool on);  // PhysicsTreeTimeSlicing: the step hook owns var
void SetPhysicsFlushParallel(bool enabled, int minChanges);  // switchable live
void LogPhysicsFlushStats();
bool PhysicsFlushInfo(PhysicsFlushInfoOut* out);
void PhysicsFlushTestSetup(void* fakeOriginal, void* fakeQuery, void* fakeSim, const int32_t* fakeFlag);  // self-test only
void PhysicsFlushTestCall(uint8_t* evolution);                                                         // self-test only
void PhysicsStepTestSetup(void* fakeStep);                                                             // self-test only
void PhysicsStepTestCall(uint8_t* evolution, uint8_t block);                                           // self-test only

// instance_clear.cpp (InstanceClearReserve: clearing a big instanced mesh reserves its hide commands at once)
struct InstanceClearInfoOut {
    uint8_t *site, *reset, *resize;
    uint32_t cmdOff, renderOff, bufferOff, numOff;
    uint8_t countOff;
    uint32_t elemSize, alignment;
};
bool FindInstanceClearReserve();                  // locate the call (no patching); false = unavailable (logged)
bool InstallInstanceClearReserve(bool beforeGameCode);  // the call redirected (only while the game starts)
void SetInstanceClearReserve(bool enabled);       // switchable live
void LogInstanceClearStats();
bool InstanceClearInfo(InstanceClearInfoOut* out);
void InstanceClearTestSetup(void* fakeReset, void* fakeResize);  // self-test only
void InstanceClearTestCall(uint8_t* cmdBuffer);                  // self-test only

// navmesh_wait.cpp (NavmeshBuildNoBusyWait: navmesh tile builds never run inside another task's busy wait)
bool FindNavmeshBuildNoBusyWait();                // locate the tile task's start (no patching); false = unavailable (logged)
void SetNavmeshBuildNoBusyWait(bool enabled);     // one byte, switchable live
uint8_t* NavmeshBuildNoBusyWaitSite();            // the flags byte (self-test)
// BusyWaitFlagCheck: the busy-wait put-back returns instead of running the next task unchecked (busywait_check.cpp).
bool FindBusyWaitFlagCheck();                      // the four put-back sites (no patching); false = unavailable (logged)
void SetBusyWaitFlagCheck(bool enabled);           // one byte per site, switchable live
size_t BusyWaitFlagCheckSites(uint8_t** out, size_t max);  // the patched bytes (self-test)
void LogBusyWaitStats();                           // lab: navmesh tile builds inside busy waits (no-op in public builds)
// menus/inventory_effects_box.cpp (InventoryEffectsBoxFix: a game bug; the list-hover setter notifies on every "true")
bool FindInventoryEffectsBoxFix();                 // locate the setter's compare (no patching); false = unavailable (logged)
void SetInventoryEffectsBoxFix(bool enabled);      // one byte, switchable live
uint8_t* InventoryEffectsBoxSite();                // the opcode byte (self-test)
uint8_t* InventoryEffectsBoxLocate(const GameModule& game, const char** why);  // locate only, any image (self-test)
// creature_anim_preload.cpp (CreatureAnimPreload: a returning creature's missing animation files load in the background)
bool FindCreatureAnimPreload();                    // locate the creature queue step's flag byte (no patching); false = unavailable (logged)
void SetCreatureAnimPreload(bool enabled);         // one byte, switchable live
uint8_t* CreatureAnimPreloadSite();                // the flag byte (self-test)
uint8_t* CreatureAnimPreloadLocate(const GameModule& game, const char** why);  // locate only, any image (self-test fakes)

// npc_pacing.cpp (NpcCreationPacing: far-away NPC creation spread over frames)
struct NpcPacingInfoOut {
    uint8_t *runSession, *handlerEnd, *createExec, *genericExec, *preTickReturn, *postTickReturn;
    void **runSessionSlot, **handlerEndSlot, **sessionVtable, **createSlot, **gEngine;
    int numGenericSlots;
    void *tes, *findSession, *weakGet, *getWorld, *getPc, *getPawn;
    void** delegateVtable[3];
    void* delegateExecIfSafe[3];
    size_t delegateSize[3];
    void* delegateCopyCtor[3];
    void* execIfSafeHook[3];
    uint32_t rootOffset, locationOffset;
    void *runHook, *endHook, *createHook, *genericHook;
    void* maxTickRate;
    int numMaxTickSlots;
    uint8_t* flowReturn[2];  // (c) the level flow runner's RunSession calls
    void* chooseWriter;
    uint32_t hairActorWeak;  // PacingHairActor: the hair delegate's mesh-component weak pointer in its instance (0 = not found)
};
struct NpcPacingTestFakes {
    uint64_t (*clock)();
    bool (*player)(double*, double*, double*);
    int guards;  // -1 real, 0 fail, 1 pass
    void *run, *end, *findSession, *create, *generic, *weakGet, *chooseWriter;
    void* execIfSafe[3];
    void* dtor[3];
    size_t sizeOverride[3];
    uint32_t rootOffset, locationOffset;
    uint32_t hairActorWeak;  // PacingHairActor: the fake hair instance's component weak pointer (0 = keep the found one)
};
struct NpcPacingTestState {
    uint64_t S, E, frame;
    size_t fifo;
    int units;
    bool inFrame;
    int heldFrames;
};
bool FindNpcPacing();                 // locate everything (no patching); false = fix unavailable (logged)
bool InstallNpcPacing();              // vtable slot writes, safe at any time
void SetNpcPacingFadeAware(int mode);  // PacingFadeAware (live; public 0/1, lab also 2/3); no effect if the fade tick was not found
bool InstallFadeInUnseen(bool beforeGameCode);  // FadeInUnseen: start-up only (one rel32 in the fade tick's caller); needs pacing installed
void SetFadeInUnseen(int mode, int windowMs);  // live (public 0/1; lab 2 = any distance, window)
bool FadeInUnseenInfo(uint32_t* jmpRva, uint32_t* bodyRva, uint32_t* list, uint32_t* compLast, uint32_t* staticClassRva);  // self-test
void FadeInUnseenTestSlack(double seconds);  // self-test: the last two frames' time (< 0: the frame clock)
int FadeInUnseenTestTick(uint8_t* comp, int mode, double (*now)(), const uint8_t* (*staticMesh)());  // self-test: the after-tick step
bool NpcPacingFadeInfo(uint32_t offsets[5], void** staticClass);  // self-test: state, value, owner, actor's component, floor
void NpcPacingTestFade(const uint8_t* (*staticClass)());           // self-test: a fake owner class
void NpcPacingTestRendered(bool (*rendered)(const void* actor));   // self-test: fake "recently rendered" (nullptr = fakes never are)
void NpcPacingTestFadeValue(float (*fade)(const void* actor));   // self-test: fake spawn fade-in dither (nullptr = the real one)
void NpcPacingTestGameValue(float (*value)(const void* actor));  // self-test: fake own fade value of the due rule (nullptr = real)
void SetNpcPacing(bool enabled, int budgetMs, int minDistance, int maxLagFrames, bool useSlack, bool flowWait = true,
                  int flowWaitFrames = 8);  // switchable live
void SetNpcPacingOwnerWalk(bool on);  // PacingOwnerWalk (live; mkusm, PR #25)
void SetNpcPacingHairActor(bool on);  // PacingHairActor (live; npcunits 2026-11-12)
void SetNpcPacingLeanFlowDrain(bool on);  // PacingLeanFlowDrain (live)
void SetNpcPacingFlowProgress(bool on);   // PacingFlowProgress (live; drainfix 2026-11-12)
float NpcPacingTestFadeHold(const void* actor, float* value, float floor, float rate, float dt);  // self-test (gate2 fade hold)
void SetNpcPacingGateBounds(int boundFrames, int calmMs, int nearM, int fadeHoldMs);  // PacingGateBoundFrames / CalmMs / NearM, lab FadeHoldMs (live; gate2)
void SetNpcPacingGateDueHold(int on);  // PacingGateDueHold (live; bhhold 2026-11-30)
void SetNpcPacingBaseGate(int value);     // PacingBaseGate (live; basegate 2026-11-12): 0 off, 1 = 25 ms, 18-50 = the target in ms
// PacingGateShownHoldMs (hold2 2026-11-13, npcs/shown_hold.cpp; public 1.5.0): the fade applier's entry hook
bool NpcGateHoldsActor(uintptr_t actor);  // game thread: the actor has held appearance / equipment units (gate's list, still queued)
bool NpcGateActorQueued(uintptr_t actor);  // game thread: a unit of the actor is still queued
bool NpcGateActorGated(uintptr_t actor);   // game thread: a unit of the actor that the gate holds is still queued (build97)
float ShownHoldEndValue();                 // PacingGateShownHoldEnd as a fade value
void ShownHoldCountDue(bool now);          // the gate ran a due unit (now / soft)
void ShownHoldCountDueReplay(int n);       // holdfix F2: due units run in one gate replay (the most is logged)
void ShownHoldNoteEquipFirst(uintptr_t owner);  // holdfix F4: equipment ran while the appearance is still queued
// holdfix F2: the deadline spread of the gate's due units (pure, npc_pacing.cpp): t[i] = the seconds until unit i is due
// now (its character's fade value reaches PacingGateShownHoldEnd), periodS the frame period, softS the soft window (s):
// due[i] = 1 when it must start running one a frame now so that one unit a frame clears all of them in time
// returns the soft-due units a frame needed (1 unless one a frame cannot meet the deadlines; at most 4; port102)
int ShownHoldDueSpread(const float* t, size_t n, float periodS, float softS, uint8_t* due);
bool NpcPacingFadeLayout(uint32_t out[5]);  // holdfix F8: pacing's fade layout (state, value, owner, floor, actor's comp)
bool InstallShownHold(bool beforeGameCode);  // start-up only
void SetShownHold(int ms, int endTenths);  // live: 0 off, else the hold's bound in ms; PacingGateShownHoldEnd
bool ShownHoldOn();
float ShownHoldLevel(const uint8_t* comp);  // game thread: the dither held on this fade component's meshes (0: none)
float ShownHoldSpeed(const uint8_t* comp);  // game thread: how much faster than the game's fade its shown level falls (1: as the game's)
// game thread (holdfix F4; fix102): live open holds whose equipment ran before the appearance, with the seconds left to
// their deadline (0.1 s after that unit; 0 = past it)
int ShownHoldUrgentOwners(uintptr_t* out, float* leftS, int max);
void LogShownHoldStats();
bool ShownHoldFind(uint32_t out[8]);      // self-test: applier RVA, state, value, rate, max, floor, owner, actor's component
void ShownHoldTestSetup(bool (*held)(uintptr_t), uint64_t (*now)(), int gt, int ms, int endTenths);  // self-test
float ShownHoldTestCall(uint8_t* comp, uint8_t* owner, float scale);  // self-test: what the applier would be handed
void ShownHoldTestCounts(uint64_t out[6]);  // self-test: opened, late, released by units / bound / clock, shown below
void ShownHoldTestQueued(bool (*queued)(uintptr_t));  // self-test: the actor still has queued units (AI-early count)
uint64_t ShownHoldTestAiEarly();          // self-test: fades that ended with the actor's units still queued
void ShownHoldTestDueCounts(uint64_t out[2]);  // self-test: due units run soft / now (zeroed)
int ShownHoldTestHold(uintptr_t comp, uintptr_t owner, bool touch);  // self-test (fix102): open / keep live a hold; slots held
float NpcPacingTestGatePeriodS();          // self-test (fix102 S2): the due spread's frame period now
void NpcPacingTestFrameEdge();            // self-test only: the frame-rate cap's sleep point (frame end / start) with no sleep
void LogNpcPacingStats();
bool NpcPacingInfo(NpcPacingInfoOut* out);
void NpcPacingTestSetup(const NpcPacingTestFakes& fakes);  // self-test only
NpcPacingTestState NpcPacingTestRead();                    // self-test only
bool NpcPacingPlayerPos(double* x, double* y, double* z);  // game thread: the player's position (UE units), if known
bool NpcPacingActorPos(const void* actor, double* x, double* y, double* z);  // game thread: an actor's position (UE units)
int NpcPacingState();                                      // game thread: 0 off, 1 on, 2 on and this frame may hold work back
double NpcPacingCapPeriodUs();                              // the engine's frame-rate cap period in us (0 = uncapped / not known)
uint64_t NpcPacingLastSleepUs();
int64_t NpcPacingSinceCapEndUs();  // this frame's game-thread time so far (since the cap's wait ended); -1 unknown                            // the frame-rate cap's last wait in us (0 = not installed / no wait)
const void* NpcPacingPlayWorld();                           // game thread: the current play world (to compare, not to read), or null
void* NpcPacingPlayerController();                          // game thread: the play world's first player controller, or null
bool NpcPacingOnGameThread();                              // this is NpcCreationPacing's game thread (known after its first frame)
uint32_t NpcPacingTestGameThread(uint32_t id);               // self-test: sets that thread id, returns the one it replaces
bool NpcPacingLastPlayerPos(double* x, double* y, double* z);  // any thread: the last one the game thread saw (crash report)
int NpcPacingActorLocationSelfTest(char* why, size_t cap);    // self-test: ActorLocation's class check against the old reads
// ClothBuildDefer (game thread): inside a unit of a far, unseen actor in a frame that defers: true, that unit's owner
// (its delegate's weak object pointer) and the pacing frame; and later, whether that owner is still far and unseen. Both
// walk past an owner chain's non-actors (an equipment unit's body pairing component), which pacing's own walk does not
bool NpcPacingDistantUnit(uint64_t* ownerWeak, uint64_t* frame);
bool NpcPacingStillDistant(uint64_t ownerWeak);
// NpcDeferAnimInit (deferanim): the running unit runs distant and BEFORE this frame's post-actor tick (frame-start replay
// or pairing run), on the game thread; *actorKey = its actor (0 = unknown)
bool NpcPacingEarlyDistantUnit(uintptr_t* actorKey);
// ---- NpcDeferAnimInit (defer_anim_init.cpp; experimental, lab builds only, as NpcPacingEarlyDistantUnit) ----
bool InstallNpcDeferAnimInit(bool beforeGameCode, int mode);  // start-up only; then live
void SetNpcDeferAnimInit(int mode);                           // live: 0 pass-through, 1 reference pose at init, 2 + deferred layer links
void NpcDeferAnimInitPostActorTick();                         // NpcCreationPacing's post-actor-tick handler (game thread)
void NpcDeferAnimInitFrameStart();                            // NpcCreationPacing's frame start (safety net, counted)
void LogNpcDeferAnimInitStats();                              // one line when a counter changed
bool NpcDeferAnimInitDiscover(const GameModule& game, const char** missing, uint32_t out[11]);  // self-test
void DeferAnimTestBegin(const uint32_t offsets[11], bool (*eligible)(uintptr_t*), void (*evaluate)(uint8_t*), bool (*handle)(uint8_t*),
                        void (*origInitAnim)(uint8_t*, uint64_t), void (*origOverlay)(uint8_t*, void*, void*, uint64_t));
void DeferAnimTestEnd();
void DeferAnimTestMode(int mode);
void DeferAnimTestInitAnim(uint8_t* comp, uint64_t force);
void DeferAnimTestOverlay(uint8_t* inst, uint64_t defer);
size_t DeferAnimTestPending();
void DeferAnimTestCounts(uint64_t out[6]);
void SetRigImportTemplateGameThreadOnly(bool on);  // rig_import_template.cpp: imports off the game thread go to the game (NpcDeferAnimInit 2)
// ---- npcs/cloth_defer.cpp (ClothBuildDefer) ----
// RecreateClothSimulationProxy asked for inside a far, unseen actor's NpcCreationPacing unit while the component has no
// simulation yet waits (later requests merge into it) and is made in a later frame, within the pacing budget
bool InstallClothBuildDefer(bool beforeGameCode);   // start-up only (version.dll route; after ClothRegisterLite)
void SetClothBuildDefer(bool on, int quietFrames);  // live
void LogClothBuildDeferStats();
uint64_t ClothDeferFrame(uint64_t frame, bool flushAll, uint64_t spentUs, uint64_t budgetUs, bool unitsRan,
                         int* built = nullptr);  // NpcCreationPacing's frame start (game thread): the builds due now; their time (us)
void* ClothDeferTestRecreate();                                           // self-test only: the detoured entry
void ClothDeferTestSetFakes(void* recreate, void* unregister, void* suspended);  // self-test only; this thread plays the game thread
void ClothDeferTestSetDistant(int mode, uint64_t frame);                  // self-test only: -1 = NpcCreationPacing decides, 0/1 forced
bool ClothDeferTestSites(void*** unregisterSlot, void** suspendedCall, void** enabledThunk);  // self-test only
void* ClothDeferTestUnregisterNext();                                     // self-test only: what OnUnregister's hook calls
void ClothDeferTestCallRecreate(uint8_t* component);                      // self-test only
void ClothDeferTestCallUnregister(uint8_t* component);                    // self-test only
bool ClothDeferTestCallSuspended(uint8_t* component);                     // self-test only
size_t ClothDeferTestPending();                                           // self-test only
bool ClothDeferTestBoundsSites(void** calcBounds, void** markTransform, void** clothVtable);  // self-test only
void ClothDeferTestSetBoundsFakes(void* calcBounds, void* markTransform);  // self-test only
void SetClothDeferBoundsLab(bool on);                                     // lab ClothDeferBounds (0 = the bounds refresh left out); live
// hitch_ledger.cpp (diagnostic HitchLedger): per slow game-thread frame, its stage times into
// OblivionPerfFix-ledger.csv (docs/stutter-ledger.md). NpcCreationPacing's frame hooks feed it.
struct LedgerPacing {          // NpcCreationPacing's cumulative game-thread counters at a frame end (us)
    uint64_t unitCumUs = 0, unitCumN = 0;  // NPC units (NpcCreationPacing's unit time)
    uint64_t pairCumUs = 0;    // the pre-actor-tick RunSession(-1) calls without their units: the wait for the old engine
    uint64_t flowCumUs = 0;    // old-engine level flows run by the game thread (without units)
    double capPeriodUs = 0;    // the engine's frame-rate cap (0 = none)
    bool travel = false;       // the old engine's fade travel pending
};
bool InstallHitchLedger(bool beforeGameCode, const wchar_t* dir, bool pacingInstalled);  // start-up only
bool InstallHitchLedgerGrid(bool beforeGameCode);  // start-up, last (after the lab's CellRowDiag)
void SetHitchLedger(bool on, int thresholdMs);     // monitor thread, live
void HitchLedgerDrain();                           // monitor thread, once a second: ring -> csv
void LedgerPreActorTick();                         // game thread (NpcCreationPacing's hooks and the fade hook)
void LedgerPostActorTick();
void LedgerSleepBegin();
void LedgerSleepWork(uint64_t us);  // ... this much after it was our own work (MapPageAheadIdle's build), not the cap's wait
void LedgerFrameEnd(const LedgerPacing& p);
void LedgerFadeToGame(uint64_t us);
uint64_t LedgerClockUs();                          // the ledger's clock (QPC in us; 0 when not installed)
uint64_t LedgerSyncUsNow();                        // game thread: the FFrameEndSync wait of the frame being recorded (~0 when not recording)
bool LedgerIsGameThread();                         // installed and on the game thread (its id from the first frame end)
const volatile uint32_t* FindGpuFrameTime();       // GGPUFrameTime (FPlatformTime cycles), nullptr if not found
bool LedgerFrameStats(uint32_t* frames, uint32_t* maxUs);  // game-thread frames and the longest since the last call (monitor thread)
uint64_t StaticBodiesGtUs();                       // static_bodies.cpp: cumulative game-thread us in body creation / scene add
struct HitchLedgerInfoOut {
    bool installed;
    uint8_t *tg, *syncCall, *sync, *grid;
    int64_t *psoTasks, *psoTime;
    uint8_t** psoSingleton;
    uint32_t psoFlag;
    uint32_t* gpu;
    void *tgHook, *syncHook, *gridHook;
    size_t recordSize;
};
bool HitchLedgerInfo(HitchLedgerInfoOut* out);
void HitchLedgerTestSetup(uint64_t (*clock)(), void* fakeTg, void* fakeSync, const wchar_t* path);  // self-test only
void HitchLedgerTestGridAdd(uint64_t us);          // self-test only: an OT grid change of this length
void HitchLedgerTestClose();                       // self-test only: closes the csv
// fade_vt_flush.cpp (FadeVtFlushSkip, off by default): the r.VT.Flush the game runs 1.5 s into a door's fade-in.
struct FadeVtFlushInfo {
    uint8_t* flush = nullptr;
    uint8_t* exec = nullptr;
    uint8_t* execIfSafe = nullptr;
    void** execSlot = nullptr;
    void** execIfSafeSlot = nullptr;
};
bool FindFadeVtFlush(FadeVtFlushInfo* out);        // locate only (no patching); false = unavailable (logged)
bool InstallFadeVtFlushSkip();                     // start-up only (two .rdata slots)
void SetFadeVtFlushSkip(bool on);                  // monitor thread, live
void LogFadeVtFlushStats();
void FadeVtFlushTestSetup(void** execSlot, void** execIfSafeSlot, void* origExec, void* origExecIfSafe, bool installed);  // self-test
void FadeVtFlushTestCall(void* delegateInstance, bool ifSafe);                                                         // self-test
uint32_t FadeVtFlushSkippedForTest();                                                                                  // self-test
// door_diag.cpp (diagnostic DoorDiag): door / loading-screen timeline, stream-all timing, render-target pool
// misses and flushes, and the DoorDiagEarlyStream experiment.
struct DoorDiagInfoOut {
    uint8_t* pool = nullptr;
    int32_t* flushFlag = nullptr;      // r.bFlushRenderTargetsOnWorldCleanup's int
    uint8_t* freeAll = nullptr;
    uint8_t* findFree = nullptr;
    uint8_t* elemSize = nullptr;
    uint8_t* streamAll = nullptr;
    void** streamAllSlot = nullptr;
};
bool FindDoorDiag(DoorDiagInfoOut* out);           // locate only (no patching); false = unavailable (logged)
bool InstallDoorDiag(bool beforeGameCode);         // start-up only
void SetDoorDiagEarlyStream(bool on);              // monitor thread, live
void DoorDiagFrameEnd();                           // game thread, once per frame (NpcCreationPacing's frame hook)
void LogDoorDiagStats();
// stream_behind_loading.cpp (StreamBehindLoadingScreen): a new area's textures stream while its loading screen is still up
// (the stored pool size set back + the streaming manager's non-blocking update, once the gate is armed and loading is idle).
struct StreamBehindLoadingInfo {
    uint8_t* gateBody = nullptr;
    uint8_t* arm = nullptr;
    void* platformGet = nullptr;  // IPlatformFeaturesModule::Get, from the settings save's writer (save loads: their save read)
    void** cvarStatic = nullptr;
    void** singleton = nullptr;
    void** asyncLoading = nullptr;
    uint8_t* travelPending = nullptr;
    uint8_t* update = nullptr;
    uint32_t poolOffset = 0, getWorldSlot = 0;
    void* armHook = nullptr;
    // the world drawing for UnfreezeBehindLoadingScreen (optional: nullptr / 0 when not found)
    void** execSlot = nullptr;
    void** execIfSafeSlot = nullptr;
    uint8_t* gameViewport = nullptr;
    uint32_t drawFlagOffset = 0;
    uint8_t* setLoadingFreeze = nullptr;  // prototype UnfreezeBehindLoadingScreen
};
bool FindStreamBehindLoading(StreamBehindLoadingInfo* out);  // locate only; false = unavailable (logged)
bool InstallStreamBehindLoading(bool beforeGameCode, bool tradeOffs);  // one entry detour (the gate-arming function); needs the fade hook
                                                            // found; tradeOffs: also UnfreezeBehindLoadingScreen's redirections
void SetStreamBehindLoading(bool on);                       // monitor thread, live
void SetUnfreezeBehindLoading(int ms);                      // monitor thread, live (0 = off); prototype, trade-off
void SetUnfreezeBehindLoadingFastTravel(int ms);            // ... its hold for fast travels (0 = UnfreezeBehindLoadingScreen's); live
void SetDrawBehindLoading(int mode);                        // DrawBehindLoadingScreen (0 = off, 2..10 frames); monitor thread, live
bool DrawBehindLoadingSelfTest(char* err, size_t n);         // self-test on a fake viewport field and transition (stream_behind_loading.cpp)
void StreamBehindLoadingFrameEnd();                         // game thread, once per frame (NpcCreationPacing's frame hook)
bool StreamBehindDestinationUp();                           // game thread: this loading screen's area is in (the fade gate is armed, no travel
                                                            // or async loading left) and the fade has not begun; false without the fix
void LogStreamBehindLoadingStats();
// an exec function (UFunction thunk) by its registered name, checked against a byte pattern (stream_behind_loading.cpp);
// nullptr unless the name, its native-table pair and the match are each exactly one
uint8_t* FindExecByName(const char* name, const char* shape);
// translate_frame_fence.cpp (RdgParallelTranslate guard): an RHI thread fence after every FRHICommandListImmediate::BeginFrame, as
// UE 5.5 orders its BeginFrame, so the buffer defragmentation can run while parallel translate is on.
bool FindFrameFence();                         // locate BeginFrame, RHIThreadFence, the event release (no patching)
bool InstallFrameFence(bool beforeGameCode);   // detour BeginFrame's entry (safe while the game runs)
bool FrameFenceAvailable();
void SetFrameFence(bool on);                   // monitor thread
bool FrameFenceReady();                        // on, and the first fence has run: every BeginFrame since is fenced
void LogFrameFenceStats();
struct FrameFenceInfoOut {
    uint8_t *beginFrame, *threadFence, *recycle, *commandVtable, *rhiThreadFlag;
    uint32_t refCount;
    uint8_t completeShift;
};
bool FrameFenceInfo(FrameFenceInfoOut* out);
void FrameFenceTestFakes(void* fakeThreadFence, void* fakeRecycle);  // self-test only
// FrameGenOffRaceFix's late "on" check (S-076): an RHI thread fence on the immediate command list, queued on the render thread
bool FindImmediateCommandList();               // pattern only (needs FindFrameFence's RHIThreadFence); logs once when not found
uint8_t* ImmediateCommandListForTest();        // self-test: the list found (nullptr = none)
size_t ImmediateCommandListSitesForTest();     // self-test: engine calls that agree on it (4 in build 19115871)
void ImmediateCommandListOffsetsForTest(uint32_t* top, uint32_t* end);  // self-test: memory stack top / end (BeginFrame's, +0x98 / +0xA0)
void ImmediateCommandListTestSet(uint8_t* list);  // self-test: use this list (not checked yet)
// the list from the lea rcx,[list] of each engine call of RHIThreadFence: >= 2 must agree, none differ (why: the reason if not)
uint8_t* PickImmediateCommandList(uint8_t* const* targets, size_t n, size_t* agreeing, const char** why);
// 1: a command list's memory stack (readable, top <= end, writable heap); 0: empty (top = end = null, no proof yet); -1: not one
int ImmediateCommandListPlausible(const uint8_t* list, uint32_t topOff, uint32_t endOff, const char** why);
bool ImmediateFenceUnavailable();              // the list failed its check: no fence is queued (logged once)
void* QueueImmediateFence();                   // render thread: RHIThreadFence(false) on the immediate list once checked; its event (one reference) or nullptr
bool FenceEventDone(void* ev);                 // the RHI thread has run that fence (nullptr = done)
void FenceEventRelease(void* ev);              // drops the reference QueueImmediateFence returned
int ImmediateFenceState();                     // 1 = the immediate list is checked (fences are queued), 0 not yet, -1 never
int RhiThreadSeparate();                       // 1 / 0 = the engine runs its RHI on a thread of its own; -1 = not known
uint8_t* FrameFenceEndFrame();                 // FRHICommandListImmediate::EndFrame once FindFrameFence has run (not patched there)
void SetFrameBeginObserver(void (*seen)());    // called on the render thread at every BeginFrame (LoadingScreenKeepsMoving)
// The immediate list's queued commands handed to the RHI thread, as the engine's ImmediateFlush(DispatchToRHIThread) does
// (ExecuteAndReset(false) + SwitchPipeline(Graphics)); found where the engine does it itself, EndFrame among them.
bool FindImmediateDispatch(const char** why);  // pattern only, after FindImmediateCommandList; false and *why when not found
bool DispatchImmediateList();                  // render thread; false = not found, or the list is not checked yet
void ImmediateDispatchForTest(uint8_t** executeAndReset, uint8_t** switchPipeline, uint8_t** dynamicRhi, size_t* sites, size_t* inEndFrame);
// ---- loading/loading_redraw.cpp (LoadingScreenKeepsMoving, S-115): the loading screen's last picture drawn again by the
// render thread while the game thread is stuck; rules in loading/loading_redraw_logic.h ----
struct LoadMoveSites {
    uint8_t *drawWindow, *unlock, *heartbeat, *redrawViewports, *drawWindowsPrivate, *worldSwitch, *pageHide, *flush, *endFrame;
    uint8_t *collectGarbage, *collectFull, *collectStep;  // CollectGarbage and the two entry thunks it calls
    uint8_t *compositeTest, *drawElements;                // called / read only
    uint8_t* buildBuffers;                                // BuildRenderingBuffers, read only: the vertices' and indices' buffers
    bool dataLayout;                                      // ... its write is as expected: an extra picture needs no upload (optional)
    uint8_t *pump, *pumpFlag;                             // PumpMessagesOutsideMainLoop (called) and the flag it sets around its PeekMessage
    uint8_t *suspended, *flushRunning, *objectArray;      // the engine's variables (read only)
    const uint8_t* dlssData;                              // r.Streamline.DLSSG.Enable's data pointer, or nullptr
    uint32_t viewportOffset;                              // UGameEngine::GameViewport
    const uint8_t* travelFlush;                           // where the travel handler's FlushRenderingCommands returns to, or nullptr
    const char* travelWhy;                                // ... and then why it was not found
};
bool FindLoadMove(const GameModule& game, LoadMoveSites* out, const char** why);  // patterns and layout checks (nothing patched)
const uint8_t* LoadMoveTestTravel(const GameModule& game, const uint8_t* flush, const char** why);  // self-test: only that one site
// probe (lab): 0 none, 1 = every rule runs, nothing is held or drawn, 2 = like 1 but the RHI fences are queued and handed over
bool InstallLoadMove(bool beforeGameCode, int mode, int probe);  // start-up only: 11 hooks, all or none
// monitor thread, live once installed; allowFlush (lab): exe offset of one return address whose flush is let through, 0 = none
void SetLoadMove(int mode, int probe, int fgFrames, int maxRunMs, int maxRunSlowMs, uint32_t allowFlush);
void LogLoadMoveStats();  // no line unless a loading screen came or a frame was taken
// self-test only
size_t LoadMoveTestTrampoline(const uint8_t* fn, size_t steal, int ripAt, size_t ripEnd, uint8_t* out, const uint8_t* runsAt);
void LoadMoveTestPump(void (*enginePump)());  // the stop barrier's wait step with this in place of the engine's message pump
void LoadMoveTestRedrawCall(void* fakeDraw, uint8_t* renderer, const uint8_t* params, double real, double world, void* list = nullptr, bool dataSent = false);
struct LoadMoveTestFakes {
    uint8_t *objectArray, *flushRunning, *suspended;
    const uint8_t* dlssData;
    uint32_t viewportOffset;
    void *draw, *unlock, *passThrough, *composite;
    void* (*queueFence)();
    bool (*fenceDone)(void*);
    void (*fenceRelease)(void*);
    int (*fenceState)();
    int (*rhiThread)();
    int (*fgQuiet)();
    uint32_t (*fgSwitches)();
    uint64_t (*clockUs)();
    bool (*dispatch)();  // in place of DispatchImmediateList
    void (*pump)();      // in place of the engine's PumpMessagesOutsideMainLoop
    bool (*moduleLoaded)(const wchar_t*);           // in place of GetModuleHandleW
    bool (*readLayers)(const char**, char*, size_t);  // in place of GpuMenuShotReadLayers
    int (*layerSeen)();                             // in place of GpuMenuShotLayerSeen
    int moduleWatch;                                // 1 = DLL loads are told (hook 15), -1 = Windows refused the notification
    const uint8_t* travelFlush;                     // as LoadMoveSites; nullptr = not found
    bool dataLayout;                                // as LoadMoveSites
    int mode;
    int probe;           // 0 / 1 / 2 as InstallLoadMove
};
void LoadMoveTestSetup(const LoadMoveTestFakes* fakes);  // nullptr = back to the real functions, not installed
// which: 1 draw (5 arguments), 2 unlock, 3 heartbeat, 4 RedrawViewports, 5 DrawWindows_Private, 6 switch, 7 hide, 8 flush,
// 9 EndFrame, 10 collection, 11 BeginFrame's observer, 12 a flush whose caller returns to exe+a (b = 1: seen, not over yet),
// 13 the key set live: SetLoadMove(mode a, probe b, ..., allowFlush c), 15 a DLL was loaded (a = 1) or unloaded (2),
// 16 ask Windows for the real notification (1 = it runs), 17 the render thread's id, 18 a redraw is in flight (1) / is over (0)
uint64_t LoadMoveTestHook(int which, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0, uint64_t e = 0);
struct LoadMoveTestCountsOut {
    uint64_t captures, redraws, dryRedraws, clamps, refused[32], blocked[32], dispatches, allowedFlushes;
    uint64_t gcCaptures, otherThread, earlyThread, longestGapUs, standUs, standWhyUs[32];
    uint64_t gaps28, stand28Us, mostRes, barrierLongestUs, barrierLate;
    uint64_t dataKept, dataSent, dataBytes;  // redraws from the buffers as they were / with the engine's write; the buffers' size
    int longestGapWhy;
    int off, pageUp, lists, inCollect;
    const void* heldList;
    bool captureValid;
    uint32_t flushSeq, gcEpoch;
    int layer, stayOut;    // the swap-chain layer (-1 not read, 0 none, 1 found); the reason last told in the log (-1 none)
    uint32_t moduleLoads;  // DLLs loaded since the notification runs
};
void LoadMoveTestCounts(LoadMoveTestCountsOut* out);
void SetRdgUseFrameFence(bool use);            // parallel_translate.cpp: [Fixes] RdgFrameFence
// memory/game_device.cpp: the game's own D3D12 device, read from its renderer; nothing here makes a device (S-160, #125)
void GameDeviceTick();         // monitor thread, once a second: looks until found, at most 30 times once the adapter is known
ID3D12Device* GameDevice();    // any thread, one atomic read; nullptr = not known. Our one reference is kept: don't Release it
bool GameDevicePending();      // not known yet, and still being looked for
const char* GameDeviceWhyNot();  // in plain words, while it is not known
void* GameDeviceTestLook(void** rhiGlobal, bool* direct, bool* never, const char** why);  // self-test
void GameDeviceTestSet(void* device, bool gaveUp);                                        // self-test
// memory_monitor.cpp (the GPU crash report and MemoryRelief MemoryRelief)
// D3D12_AUTO_BREADCRUMB_OP_BEGIN_COMMAND_LIST (46), missing in Windows SDK 10.0.22621.0.
constexpr int kAutoBreadcrumbOpBeginCommandList = 46;
bool InstallGpuCrashReport();         // a vectored exception handler (UE's GPU-crash exception 0x8000); safe at any time
// For CrashReport / HangReport (crash_report.cpp): the GPU report's parts, written through the log's sink into the report file
void GpuReportHistoryLines();         // memory_monitor's last 60 s, one line per second, and the extremes
void GpuReportKeyLines();             // the ini's keys as the monitor last read them
void GpuReportContextLines();         // process up time, player position, GpuPassMarkers
bool GpuReportDeviceState();          // the game's device's removed reason (+ DRED if removed); false: device not known
// The last GPU crash report's facts (memory_monitor.cpp fills them while it reads DRED) for CrashReport's summary, and the
// report's text as written to the log (the 0x8000 handler's report), for the crash file (pubdiagD; S-082)
struct GpuCrashFacts {
    bool valid = false, pageFault = false;
    uint32_t reason = 0;           // GetDeviceRemovedReason
    char reasonName[96] = "";      // "DXGI_ERROR_DEVICE_HUNG (...)"
    char state[24] = "";           // DRED device state ("page fault", "hung", ...; "" without DRED)
    uint64_t va = 0;               // the page-fault VA
    char dredThere[120] = "", dredFreed[120] = "";  // DRED's own lists at the VA: the first name of each ("none")
    unsigned lists = 0, partWay = 0, notStarted = 0;
    int passKind = 0;              // 1 a list stopped part-way, 2 a finished list next to a never-started one, 0 neither
    char passQueue[80] = "", passDone[240] = "", passNext[240] = "";  // the queue; done / open markers; the next operations
    char owner[480] = "";          // GpuMemoryRecord: what was at the VA
};
const GpuCrashFacts& GpuCrashFactsNow();
const char* GpuCrashReportText(size_t* len, DWORD* tid, int* state);  // state 0 none, 1 being written (by tid), 2 written
bool GpuCrashReportTestRecord(void* device, uint64_t injectVa);  // self-test: the 0x8000 handler's report on a known (removed) device
bool GpuMemoryRecordOwner(uint64_t va, char* out, size_t cap);  // gpu_memory_record.cpp: one line, what was at va
bool CrashReportTestGpuRecord(const wchar_t* dir);  // self-test: a GPU crash record (0x8000) written to dir\OblivionPerfFix-crash.txt
// diagnostics/gpu_memory_record.cpp: GpuMemoryRecord (pubdiagD; S-082). The D3D12 heaps and resources made and freed, for the
// GPU crash report's page-fault address. Off: nothing installed (the report still prints the GPU and its driver).
bool InstallGpuMemoryRecord(const wchar_t* iniPath);  // [General] GpuMemoryRecord (start-up): the device-creation routes, the table
void GpuMemoryRecordTick();                // monitor thread, every second: GPU / driver / libraries facts, the late route
void GpuMemoryRecordReport(uint64_t faultVa);  // memory_monitor's DRED part (0 = no page fault): [gpucrash] lines
bool GpuMemoryRecordTestInstall();         // self-test: the table only (no exe import patched)
void* GpuMemoryRecordTestWrap(void* realCreate);  // self-test: the GetProcAddress route's wrapper around realCreate
bool GpuMemoryRecordTestRoutes(uint8_t* exeBase, bool* delay, bool* gpa);  // self-test: both import slots found in the exe
int GpuMemoryRecordTestFind(const void* obj, uint64_t* va, uint64_t* size, char* name, size_t nameSize);  // 0 none, 1 alive, 2 freed
bool GpuMemoryRecordTestAttached();
void GpuMemoryRecordTestAdd(const void* obj, uint64_t va, uint64_t size, bool buffer, bool freeNow);  // a fake committed object
void GpuMemoryRecordTestBench(int n, double* createNs, double* releaseMissNs, double* releaseHitNs);  // bookkeeping ns per call
void GpuMemoryRecordTestReset();           // self-test: every patched slot back, the table empty

// ---- diagnostics/crash_report.cpp: CrashReport (crash record), HangReport (hang record), the event ring (pubdiag; S-076,
// S-077). OblivionPerfFix-crash.txt next to the DLL, written only when a record fires; never handles or changes an exception,
// never stops the game; kernel32 only (no dbghelp).
bool InstallCrashReport(const wchar_t* dir, bool beforeGameCode);  // [General] CrashReport (start-up): file, handler, watchdog
bool InstallHangReport(int seconds, bool pacingFrames);  // [General] HangReport (start-up; after InstallCrashReport, which runs
                                                         // its watchdog; pacingFrames: NpcCreationPacing's frame hook is installed)
void SetHangReportSeconds(int seconds);  // [General] HangReportSeconds (live, 5..120)
void CrashReportProcessExit(bool otherThreadsEnded);  // DLL_PROCESS_DETACH
void CrashReportFrame(const uint8_t* tes, bool travel);  // game thread: NpcCreationPacing's frame end (the TES object or null)
void CrashReportRenderFrame();  // render thread: BeginFrame (the frame fence's detour)
bool CrashReportFrameStats(uint32_t* frames, uint32_t* maxUs);  // monitor thread: frames and the longest since the last call
void CrashReportAlive();        // monitor thread, every 10 s: an "alive" event with the player's position
void CrashReportLogStats();     // the periodic stats line
void CrashReportSetGpuLine(const char* line);  // memory_monitor.cpp, once the game's adapter is known: the summary's GPU line
void CrashReportLogSystem();    // the summary's system line (Windows build, CPU, RAM) once to the log at start-up
void CrashReportNoteTestKey(const char* key);  // lab: a test key made this crash or hang (the summary says so)
void CrashReportSetSettingsNote(const char* line);  // game thread, once: a line about the game's settings for every summary (S-161)
void CrashReportThreadName(DWORD tid, char* out, size_t cap);  // the thread's name ("" without one); no lock, no heap
bool CrashReportRedirectImport(const char* dll, const char* fn, void* hook, void** real);  // one import slot of the exe; false: not bound
// diagnostics/message_box_record.cpp (S-160): the message boxes the game program opens, for the records above. Noted when a box
// opens (text, thread, callers, free memory, one log line); the box itself is as before.
struct MessageBoxNote {
    static constexpr int kDepth = 16;
    uint64_t id = 0, openQpc = 0, closeQpc = 0;  // closeQpc 0: still open
    DWORD tid = 0;
    bool named = false, failed = false;          // a record names it already; Windows could not show it
    int depth = 0;
    uint64_t pc[kDepth] = {};                    // the calls that led to it, the game's call first
    uint64_t vramFree = 0, vramBudget = 0, commitFree = 0, commitLimit = 0;  // bytes, when it opened (vramBudget 0: not known)
    char text[484] = "", title[84] = "", thread[48] = "";  // UTF-8, one line, names blanked
};
int InstallMessageBoxRecord();                    // from InstallCrashReport: the exe's three imports; how many were found
const void* MessageBoxRecordBehind(const void* fn);  // fn = one of our wrappers: the function behind it, else fn itself
void MessageBoxRecordTick();                      // watchdog, every 0.5 s: has the engine's dialog been closed?
int MessageBoxNotes(MessageBoxNote* out, int max, uint64_t nowQpc, double maxAgeS);  // open boxes, then those closed up to maxAgeS ago
void MessageBoxNamed(uint64_t id);                // a record names this box now
// The game is ending (on thread caller; quitQpc: when it was asked to quit, 0 = not): the box that is open, or was closed
// shortly before. False: no box has to do with it.
bool MessageBoxAtExit(DWORD caller, uint64_t quitQpc, uint64_t nowQpc, MessageBoxNote* out);
void MessageBoxSentence(const MessageBoxNote& n, bool ending, uint64_t nowQpc, char* out, size_t cap);  // in plain words
void MessageBoxMemoryText(const MessageBoxNote& n, char* out, size_t cap);
void MessageBoxRecordTestSetup(void* realW, void* realA, void* realDialog, void* windowThread);  // self-test: fakes, no note
void MessageBoxRecordTestHooks(void** w, void** a, void** dialog);
void MessageBoxRecordTestAge(double seconds);     // self-test: every note that much older
// The event ring: 512 recent events, printed by every record. ~20 ns, no lock; text: up to 15 characters (copied).
enum : uint16_t {
    kEvAlive = 1,    // a, b, c = player position (UE units, rounded)
    kEvTravel,       // a = 1 begins (door, gate, fast travel), 0 ends
    kEvCell,         // a = the interior cell's form id (0 = outside), b = its address
    kEvWorld,        // a = the worldspace's form id, b = its address
    kEvFreeze,       // a = named freezes (menus, loading screens), b = the freeze mode
    kEvException,    // a = code, b = RVA in its module, text = module
    kEvKey,          // a key's event: text = what, a / b / c = its numbers
    kEvFocus,        // a = 1 lost, 0 back
    kEvHang,         // a = stage (1, 2; 0 = the frame ended), b = seconds open
    kEvNote,         // text only
    kEvGpu,          // a = 1 the lab GPU fault drill (b = the freed buffer's VA, c = the VA written), 2 a GPU crash report (b = the
                     // device-removed reason, c = the page-fault VA or 0); printed in hex with their meaning
};
void CrashEvent(uint16_t kind, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, const char* text = nullptr);
int CrashReportSelfTest(const wchar_t* dir);  // self-test only: returns the failures (lines in the log)
const volatile uint64_t* FindGFrameCounter();           // memory/gc_pass_after_busy.cpp: the engine's GFrameCounter (locate only)
// Once a second: samples memory and decides MemoryRelief; RAM (12/13), VRAM (13 first, then also 4).
struct MemoryRelief {
    bool lumen = false;      // LumenKeepArrayCapacity as stock (commit short)
    bool upload = false;     // UploadMemoryKeep as stock (RAM/commit short or either VRAM stage)
    bool translate = false;  // RdgParallelTranslate paused (VRAM stage 2 only)
    bool osCache = false;    // OsPageCache as stock (RAM or commit short)
    bool shared = false;     // SharedMemoryGpu: the game's GPU uses system RAM (or the ini says to act so): every keep above as
                             // stock, also GpuSceneKeepCapacity and RtSceneBufferKeep, OsPageCache off, RdgParallelTranslate=2 off
};
void UpdateMemory(const Config& cfg, MemoryRelief* relief);
// SharedMemoryGpu: what the game's GPU is, asked once on the monitor thread after the game's device exists (the adapter on
// which the game uses the most video memory names it, GameDevice() is asked; D3D12_FEATURE_ARCHITECTURE1, else
// D3D12_FEATURE_ARCHITECTURE). Pending until asked.
enum class GpuMemoryKind { Pending, Unknown, Dedicated, Shared };
GpuMemoryKind GameGpuMemoryKind();
GpuMemoryKind QueryGpuMemoryKind(void* d3d12Device, bool* cacheCoherent);  // the feature query alone (self-test: a fake device)
void* GameAdapterTestSet(void* dxgiAdapter3);  // self-test: a made-up adapter as the game's; returns the one before
GpuMemoryKind GpuMemoryKindTestDetect();       // self-test: the start-up check on it; state put back
// The PC around the GPU, asked once: running under Wine (Proton, CrossOver: ntdll exports wine_get_version) and the RAM in
// MB (installed, from the firmware's table, which counts a GPU carve-out; else what Windows sees; 0 = not known).
struct SharedGpuHost {
    bool wine = false;
    uint64_t ramMB = 0;
    bool ramInstalled = false;  // ramMB is the installed RAM (GetPhysicallyInstalledSystemMemory), not Windows' total
};
SharedGpuHost SharedGpuHostFacts();
// Under Wine: ntdll's wine_get_version (the Wine version) and wine_get_host_version (the OS Wine runs on: sysname "Linux" =
// Proton / Steam Deck, "Darwin" = macOS = CrossOver). hostKnown = the export answered with a non-empty sysname.
struct WineHostInfo {
    bool wine = false;
    bool hostKnown = false;
    char version[32] = {};
    char sysname[32] = {};
    char release[64] = {};
};
WineHostInfo WineHostFacts();  // asked once from the real ntdll
// The same read from export addresses (nullptr = not exported; self-test: fakes). Never throws.
WineHostInfo ReadWineHost(const void* wineGetVersion, const void* wineGetHostVersion);
// RdgSubmitBatchMacOff's rule (S-128): true = RdgSubmitBatch acts as 0. Key 0 never; not Wine never (Windows);
// Wine on "Darwin" or with an unknown host yes; Wine on "Linux" (Proton) or any other known host no.
bool RdgSubmitBatchOffOnHost(int macOffKey, const WineHostInfo& host);
// The start-up "[host]" line (core/host_info.cpp): Windows version, or under Wine the Wine version, host OS and route.
struct HostEnv {
    bool proton = false;       // STEAM_COMPAT_TOOL_PATHS / STEAM_COMPAT_DATA_PATH / PROTON_VERSION set
    bool crossover = false;    // CX_ROOT / CX_BOTTLE set
    bool steamDeck = false;    // SteamDeck=1
    char protonName[48] = {};  // the Proton folder's or version's name only ("Proton 9.0", "GE-Proton9-20"); never a path
};
HostEnv ReadHostEnv();
void HostPlainText(const char* text, char* out, size_t size);  // printable ASCII kept, the rest "?", at most size-1 long
void HostNameTail(const char* text, char* out, size_t size);  // last path component if it is only name characters, else ""
void HostWindowsVersion(unsigned* major, unsigned* minor, unsigned* build);  // ntdll RtlGetVersion
void FormatHostLine(const WineHostInfo& h, unsigned osMajor, unsigned osMinor, unsigned osBuild, const HostEnv& env, char* out, size_t size);
int RdgSubmitBatchEffective(int configured, bool hostOff);  // 0 when hostOff, else the configured value
constexpr uint64_t kSharedGpuMaxRamMB = 20 * 1024;  // automatic mode only under this: 16 GB devices, not 24 GB+
// SharedMemoryGpu's rule: 0 never, 1 always, 2 (automatic) when the GPU is UMA, not under Wine, RAM known and under 20 GB.
bool SharedMemoryGpuWanted(int mode, GpuMemoryKind kind, bool wine, uint64_t ramMB);
// Could the automatic rule still apply while the GPU's answer is pending (mode 2, not Wine, RAM under 20 GB)?
bool SharedMemoryGpuPossible(int mode, bool wine, uint64_t ramMB);
bool SharedMemoryGpuWaitForAnswer(int mode);  // live: possible and the answer still pending (RdgParallelTranslate=2 waits)
// CommandAllocatorTrim's "tight" level, one second: within headroom of the budget (512 MB hysteresis), always with headroom 0
// or a shared-memory GPU (there the budget is a share of system RAM and does not see the CPU's use of it); unknown budget: as before.
bool AllocatorTrimTightStep(bool tight, uint64_t vram, uint64_t budget, uint64_t headroom, bool shared);
void MemoryReliefTestSharedGpu(GpuMemoryKind kind, int mode, bool wine, uint64_t ramMB, MemoryRelief* relief);  // self-test: the relief a detected kind gives
void LogMemoryStats();
void* GpuCrashReportTestFind(const void* words, size_t count);  // self-test: the device found among words (AddRef'd)
// MemoryRelief's video-memory level (VramRelief): what one step (one second) did. Self-test: one step of a test instance,
// reset = start a fresh one; relief = VRAM overrides after the step (RAM/commit handled independently).
enum class VramReliefEvent { None, Engaged, Escalated, Helped, NotHelping, NoLongerHelping, Cleared, SwitchedOff, BudgetUnknown };
VramReliefEvent MemoryReliefTestVramStep(bool reset, uint64_t vramMB, uint64_t budgetMB, bool enabled, MemoryRelief* relief);
void MemoryReliefTestAllowTranslate(bool allow);  // self-test: VramReliefPauseTranslate for the test state machine
bool MemoryReliefTestCommitStep(uint64_t commitRoomMB);  // self-test: one second of RAM/commit relief (the live state); commit relief on?
bool GpuCrashReportTestDred(void* device);                      // self-test: the DRED part of the report
// diagnostics/gpu_markers.cpp ([General] GpuPassMarkers): render pass names for DRED (bit 1) and AMD's markers (bit 2)
struct GameModule;
bool InstallGpuPassMarkers(int mode, const wchar_t* ctlPath);  // start-up (either route) when the key is not 0; ctlPath: lab control file
void GpuPassMarkersTick(int mode, bool deviceReady);           // monitor thread, once a second (live); deviceReady: the game's GPU in use
int GpuPassMarkersMode();                                       // the mode in effect (-1 = not installed / not applied yet)
void LogGpuPassMarkersStats();                                  // lab: pushes per second (with the statistics)
UINT GpuPassMarkersTestEncode(uint64_t* out, size_t words, const char* name, bool marker);  // self-test: the PIX3 blob
bool GpuPassMarkersTestDiscover(const GameModule& game, uint32_t* emitRva, uint32_t* pushRva, uint32_t* popRva);  // self-test
int GpuPassMarkersTestHooks(int mode, void* fakePush, void* fakePop, void* list, const char* name);  // self-test: the hooks
// memory_monitor.cpp: the GPU crash report's parts that the self-test feeds with fakes
void GpuCrashReportTestBreadcrumbs(const void* headNode1);  // D3D12_AUTO_BREADCRUMB_NODE1 chain -> the per-queue lines
void GpuCrashReportTestContext();                           // the context lines (uptime, position, keys, process VRAM, ring)
void SetGpuCrashIniPath(const wchar_t* path);               // the ini whose [Fixes]/[General] keys the report lists (start-up)
// saves/save_bytes.cpp (SaveBytesBulk; lab: SaveStallTimers): byte arrays inside SaveGameToMemory written in one piece
// start-up only: bulk = SaveGameToMemory's calls and FArrayProperty::SerializeItem's slots, thumb = the screenshot read-back call
// bulkRead = SaveBytesBulkRead: the same array function's vtable slots (the read side; four byte checks inside the function)
bool InstallSaveBytes(bool beforeGameCode, bool bulk, bool thumb, bool bulkRead);
void SetSaveBytes(int bulk, bool timers, int thumbAsync, int bulkRead);  // live, once installed (bulk / thumbAsync / bulkRead: 0 off, 1 on; lab 2 on + verify)
bool SaveBytesReadInstalled();                       // self-test: the bulk branch's byte checks held and the slots carry the hook
bool SaveBytesReadBranchOk(const uint8_t* arrayFn);  // the four byte checks of the array function's bulk branch (self-test uses it on a copy)
bool SaveCallSiteValid(const GameModule& game, const uint8_t* call);  // an E8 hit inside a .pdata function, 84 C0 within 8 bytes after
// saves/save_thumb.cpp (SaveThumbnailAsync): the save's thumbnail read back without the game / render thread waiting
bool InstallSaveThumbAsync(uint8_t* readBackCall, void* getViewportScreenShot);  // start-up, from InstallSaveBytes
void SetSaveThumbAsync(int mode, bool timers);
void SetScreenshotReadbackKeep(bool on, bool relief);    // ScreenshotReadbackKeep (S-051): monitor thread, live
bool SaveThumbTestReuse(const uint8_t* enqueueCopy);     // the engine's EnqueueCopy uses the staging texture it has (start-up check, self-test)
int SaveThumbTestReadbackKeep();                         // self-test only: the keep with a fake read-back class; 0 = all passed
bool SaveThumbTakeOver(void* viewport, const void* rect, bool hdr = false);  // game thread, in place of the read-back (hdr: the HDR route's); true = taken over
bool SaveThumbHdrInfo(uint8_t** readCall, void** toFColorSrgb);           // self-test: the HDR route's redirected read call and the quantiser (false: not installed)
void SaveThumbTestHdrConvert(const uint32_t* r10, uint32_t n, uint32_t* out);  // self-test: the HDR route's tables on R10G10B10A2 pixels
void LogSaveThumbStats();
int SaveThumbTestDeliverOrder(const bool* save, int n, int* order);  // self-test only: the helper's delivery order
// saves/save_refid.cpp (SaveRefIdIndex; lab: the SaveGame timer): the old engine save's formID -> refID lookups through a hash index
bool InstallSaveRefIdIndex(bool beforeGameCode);  // start-up only (SaveGame entry, two lookup blocks)
void SetSaveRefIdIndex(int mode, bool timers);    // live: 0 linear (the game's), 1 index, 2 index + verify
void LogSaveRefIdStats();
// saves/save_data_bulk.cpp (SaveDataBulk): the save-data objects' Serialize call reserves the writer's array to the previous
// save's size and the proxy archive's FName writer reuses the bytes of a name already written in this save (same bytes)
bool InstallSaveDataBulk(bool beforeGameCode);  // start-up only (the Serialize call site, the FName writer's vtable slot)
void SetSaveDataBulk(int mode, bool timers);    // live: 0 the game's way, 1 on, 2 (lab) on + verify against the game's way
void LogSaveDataBulkStats();
void SaveDataBulkTestSetup(void* writerVtable, void* nameOrig, void* resizeTo);  // self-test only
void SaveDataBulkTestCall(void* obj, void* proxy, int mode);                       // self-test only
void* SaveDataBulkTestNameHook();                                                  // self-test only
bool SaveDataBulkTestBroken();                                                     // self-test only
uint8_t* SaveDataBulkTestSite();                                                   // self-test only
void SaveDataBulkTestPeek(uint64_t& objects, uint64_t& hits, size_t& sizes);     // self-test only
void SaveDataBulkTestNewSave();                                                    // self-test only
void SaveDataBulkTestTimers(bool on);                                              // self-test only: counting on / off
// saves/save_inflate.cpp (SaveInflateParallel): FArchiveLoadCompressedProxy::Serialize's big reads unpack their 128 KB blocks on
// helper threads with the game's UncompressMemory (same bytes, the proxy left as the game leaves it)
bool SaveInflateFind(const GameModule& game, void*** slot, void** serialize, void** uncompress, void** fnameFromEName);  // byte patterns (also the mapped exe)
bool InstallSaveInflate(bool beforeGameCode);  // start-up only (the proxy's vtable slot)
void SetSaveInflate(int mode, bool timers);    // live: 0 the game's way, 1 on, 2 (lab) on + verify against the game's way
void LogSaveInflateStats();
void SaveInflateTestSetup(void* serialize, void* uncompress, uint64_t oodle);   // self-test only
void SaveInflateTestCall(void* ar, void* data, int64_t count, int mode);        // self-test only
void SaveInflateTestCounts(uint64_t& parallel, uint64_t& game, uint64_t& failed);  // self-test only
bool SaveInflateTestBroken();                                                  // self-test only
bool SaveInflateTestPlan(void* ar, int64_t count, int64_t& blocks, int64_t& endIndex);  // self-test only
void* SaveReaderCopyBegin(void* ar);  // SaveBytesBulkRead's read of one byte array: its big reader copy may be split (game thread)
void SaveReaderCopyEnd(void* prev);
void SaveReaderTestCall(void* ar, void* data, int64_t count, int mode);  // self-test only
uint64_t SaveReaderTestCopies();                                         // self-test only
void SaveReaderTestInstalled(bool on, bool gameThread);  // self-test: as installed or not, this thread the game thread or none; no reader type known
void* SaveReaderTestScope();            // self-test: the reader whose big copies this thread splits now
bool SaveReaderPatternAt(const uint8_t* fn);                             // self-test only
void SaveRefIdTestSetup(void* append, int mode);                       // self-test only
uint64_t SaveRefIdTestCall(void* saveLoad, uint32_t id, bool inSave);  // self-test only
void SaveRefIdTestNewSave();                                            // self-test only
void LogSaveBytesStats();
void SaveBytesTestSetup(void* arrayOrig, void* getArchive, void* byteSerialize, bool bulk, int bulkRead = 0);  // self-test only
void SaveBytesTestCall(void* self, void* slot, void* value, bool inSave);                    // self-test only
bool SaveBytesSeekableTest(const void* archive);  // self-test only: Tell / Seek recognised as a plain position member

// ---- cloth_register.cpp (ClothRegisterLite; lab: ClothRegisterSkip, ClothRegisterVerify) ----
struct ClothRegisterInfoOut {
    uint8_t* recreate; uint8_t* onRegisterCall; uint8_t* setAssetCall;
    void** execRecreateSlot; void** execSuspendedSlot; void** execEnabledSlot;
    void* clothVtable; void** requiresSyncSlot; void** calcBoundsSlot;
    uint8_t* equip; void** equipSlots[4]; int numEquipSlots; uint8_t* equipCall;
    uint32_t proxyOff, registeredOff;
    void* onRegisterHook; void* setAssetHook; void* execRecreateHook; void* execSuspendedHook; void* execEnabledHook;
    void* requiresSyncHook; void* calcBoundsHook; void* equipHook;
    uint8_t* addRulesCall; void* addRulesHook;  // ClothRegisterLite (npcspawn)
    uint8_t* ccUpdateCall; uint8_t* ccEnable; void* ccUpdateHook;  // identical completion (clothfinish)
    void** onUnregisterSlot; void* onUnregisterHook;
    void* calcBoundsOrig;  // the game's CalcBounds behind calcBoundsHook (ClothBuildDefer's bounds refresh)
    uint8_t* refresh; uint8_t* refreshCalls[4]; int numRefreshCalls; void* refreshHook;  // ClothRegisterLiteRefresh (play1125)
    uint8_t* getAsset; uint8_t* getPhys; uint32_t collOff;  // EquipRefreshKeepCloth 2's record (dlgedge review S2-3)
};
struct ClothRegisterStats {
    uint64_t registers, skipped, learning, kept, rebuiltAfterSkip, lateBuilds, fallbacks, readsSync, readsSuspended, readsEnabled;
    uint64_t liteBuilds, liteLearning, liteReplaced, liteFallbacks, rulesLeftOut;  // ClothRegisterLite
    uint64_t completed, completeFail, twins, verified, mismatches;              // identical completion / verify (clothfinish)
};
bool FindClothRegisterSkip();                        // locate every site (no patching); false = unavailable (logged)
bool InstallClothRegisterSkip(bool beforeGameCode);  // start-up only (version.dll): the native table is read at class registration;
                                                     // installs the hooks of ClothRegisterLite and of the lab's ClothRegisterSkip
void SetClothRegisterLite(int mode);                 // ClothRegisterLite: 0 off, 3 all lite + completion (lab: 1 all builds of a
                                                     // call but the last lite, learned; 2 only the registration build); live
bool ClothRegisterLiteAvailable();
void SetEquipRefreshKeepCloth(int mode);             // EquipRefreshKeepCloth (dlgedge): 0 off, 1 lite rebuilds, 2 kept cloth continues; live
int ClothKeepTestLogic();                            // self-test: EquipRefreshKeepCloth decisions with fake components
// ---- npcs/equip_refresh_one_spawn.cpp (EquipRefreshOneSpawn, povkeep 2026-11-25; S-050) ----
struct EquipOneSpawnSites {
    uint8_t* refresh;   // Altar's equipment-slot refresh
    uint8_t* call;      // its call of SetChildActorClass (redirected when installed)
    uint8_t* setClass;  // UChildActorComponent::SetChildActorClass
    uint32_t vslot, classOff, childOff, templateOff;  // CreateChildActor's vtable slot; ChildActorClass / ChildActor / template
    uint8_t* vcall;     // EquipRefreshKeepActor: the refresh's `call [rax+vslot]` (CreateChildActor) after SetChildActorClass
    uint8_t* switchPov; // EquipRefreshKeepActor: SwitchPOV (the player's view switch), nullptr if not found once
    uint32_t switchCur, switchSkip;  // SwitchPOV: the controller's view byte and skip flag (from its code)
    uint32_t meshOff;   // EquipRefreshKeepActor (fix102): the body part's mesh the refresh passes to SetCastShadow; 0 if not found
};
// ---- menus/unfreeze_cloth_walk.cpp (UnfreezeClothSkip, dlgedge 2026-11-26; S-050) ----
struct UnfreezeClothSites {
    uint8_t* gate;       // the restore's `test byte [world+bit],mask` before its cloth walk (7 bytes, patched)
    uint8_t* walkCall;   // the walk's call of RecreateClothingActors
    uint8_t* recreate;   // USkeletalMeshComponent::RecreateClothingActors (entry patched)
    uint8_t* getMesh;    // GetSkeletalMeshAsset (called by RecreateClothingActors)
    uint8_t* getLevels;  // the world's level array getter (lab probe)
    uint8_t* restore;    // the freeze restore function (lab probe)
    uint8_t* makeWeak;   // FWeakObjectPtr from a UObject (the walk's call)
    uint8_t* getWeak;    // FWeakObjectPtr::Get (the walk's call)
    uint8_t* getComps;   // the walk's GetComponents (read for the OwnedComponents offset)
    uint32_t bitOff, simOff, numOff, actorsOff, actorNumOff, ownedOff;
    uint8_t bitMask;
    // UnfreezeClothCarry (dlgclose3): RecreateClothingActors' own reads (0 = not found: no carry)
    uint32_t worldOff, sceneOff, allowOff, regFlagOff, ownerOff;  // WorldPrivate, PhysicsScene, bAllowClothActors (2),
                                                                   // bRegistered (1), OwnerPrivate
    uint32_t xfOff;  // USceneComponent::ComponentToWorld (dlgclose4: a piece moved or turned since its last set-up is rebuilt)
};
struct UnfreezeClothTestFns {  // self-test fakes
    void *recreate, *getMesh, *makeWeak, *getWeak, *getLevels;
    uint32_t simOff, numOff, bitOff, actorsOff, ownedOff;
    uint8_t mask;
    void* weakExists = nullptr;  // bool(const uint64_t* weak): the object behind a weak pointer still exists (garbage or not)
    uint32_t worldOff = 0, sceneOff = 0, allowOff = 0, regFlagOff = 0;  // UnfreezeClothCarry's reads (0: no carry)
    const uint32_t* fades = nullptr;  // the fade-to-game count (a loading screen's end)
    uint32_t xfOff = 0, ownerOff = 0;  // ComponentToWorld; OwnerPrivate (0: the kept-owner leave-out is not tested)
    void* hasKept = nullptr;           // bool(): fake CreateAheadHasKept (null = the real one)
    void* isKept = nullptr;            // bool(const void* actor): fake CreateAheadIsKept
};
bool UnfreezeClothLocate(const GameModule& game, UnfreezeClothSites* out, const char** why);  // also on the mapped exe
bool InstallUnfreezeClothSkip(bool beforeGameCode, int mode, bool probe, int carry,
                              bool clothFar = false);  // start-up when mode != 0, carry or ClothBuildFar (or the lab probe)
// ---- npcs/cloth_far.cpp (ClothBuildFar, goblin 2026-12-24; S-005): asked by that file's entry hook ----
struct ClothFarEnv {  // the entry hook's functions and RecreateClothingActors' own reads
    uint8_t* (*getMesh)(uint8_t* comp);
    void (*makeWeak)(uint64_t* weak, const void* obj);
    uint8_t* (*getWeak)(const uint64_t* weak);
    void (*build)(uint8_t* comp);  // the game's RecreateClothingActors + the registry's record
    uint32_t simOff, numOff, worldOff, sceneOff, bitOff, allowOff, regFlagOff, ownerOff, xfOff;
    uint8_t bitMask;
};
struct ClothFarSites {
    uint8_t *levelFn, *mark;                                      // the cloth level rule; MarkRenderTransformDirty
    uint32_t predictedOff, mapOff, mapNumOff, lodNumOff, lastOnScreenOff, sizeOff;
};
struct ClothFarFakes {  // self-test
    const double* clockS;
    const double* player;  // x, y, z
    const int *freeze, *pacing, *building;  // building null: CreateAhead's own answer
    const double* capMs;
    bool (*actorPos)(const uint8_t* actor, double* p);
};
struct ClothFarTestCounts { int held, holds, room, force, shown, jump, walk, off, gone, full, outside, rtOnly; };
bool ClothFarLocate(const GameModule& game, ClothFarSites* out, const char** why);  // also on the mapped exe
bool ClothFarInstall(const ClothFarEnv& env);       // from InstallUnfreezeClothSkip
void SetClothBuildFar(int on);                      // live once installed
bool ClothFarOn();
bool ClothFarHold(uint8_t* comp, bool legacy);      // before the game's function; true = held, not called
void ClothFarBuilt(uint8_t* comp, bool first, double ms);  // after it made the cloth
double ClothFarCreateBuildMs();                     // the time of all builds the entry hook passed on (game thread)
void ClothFarCreateBegin();                         // npc_pacing.cpp, around the game's character create
void ClothFarCreateEnd();
double ClothFarFrame(uint64_t sleepUs, bool travel, bool* piece);  // npc_pacing.cpp frame-end hook, before CreateAheadFrame
void LogClothFarStats();
void ClothFarTestSetup(const ClothFarEnv* env, const ClothFarSites* s, const ClothFarFakes* fakes);  // null env = put back
void ClothFarTestAny(bool any);
ClothFarTestCounts ClothFarTestRead();
uint8_t* FindMarkRenderTransformDirty(const GameModule& game);    // npcs/cloth_defer.cpp
uint32_t FindLastRenderTimeOnScreen(const GameModule& game);      // npcs/npc_pacing.cpp
void SetUnfreezeClothSkip(int mode, bool probe);  // live once installed
void SetUnfreezeClothCarry(int carry);            // UnfreezeClothCarry (dlgclose3): live once installed
void UnfreezeClothTestCarry(int carry);
uint64_t UnfreezeClothTestMoved();     // pieces rebuilt because they moved or turned since their last set-up
uint64_t UnfreezeClothTestKeptLeft();  // pieces of CreateAhead's kept actors left out
void UnfreezeClothTestWalkCall(uint8_t* comp);
uint64_t UnfreezeClothTestCarried();
void LogUnfreezeClothStats();
void UnfreezeClothTestSetup(const UnfreezeClothTestFns& f);
void UnfreezeClothTestReset();
void UnfreezeClothTestMode(int mode);
bool UnfreezeClothTestGate(uint8_t* world);
void UnfreezeClothTestRecreate(uint8_t* comp);
bool UnfreezeClothTestSeen();
int UnfreezeClothTestRegistry();
uint64_t UnfreezeClothTestFallbacks();
bool EquipRefreshOneSpawnLocate(const GameModule& game, EquipOneSpawnSites* out, const char** why);  // also on the mapped exe
bool InstallEquipRefreshOneSpawn(bool beforeGameCode, int mode, int keep = 0, bool labPov = false);  // start-up when either != 0
                                                                  // (labPov: lab PovSwitchProbe / verify), then live
void SetEquipRefreshKeepActor(int keep);                          // EquipRefreshKeepActor (clothkeep): live 0/1 once installed
bool EquipRefreshKeepIsOn();                                      // installed and on
bool EquipRefreshKeepMeshOk(const uint8_t* cac);                  // fix102: the component's child still has its body-part mesh
uint64_t EquipRefreshKeepTestNoMesh();                            // self-test: pieces not kept for a lost mesh (since start)
uint32_t EquipRefreshKeepTestMeshOff();                           // self-test: the body-part mesh offset read from the refresh
bool EquipRefreshKeepTestInstall(const EquipOneSpawnSites& s, const char** why);  // self-test: the keep install's refusals
bool EquipRefreshKeepLastScope();                                 // the last SwitchPOV entry was a real view change (lab)
void* EquipRefreshPovCaller();                                    // the game's caller of the last SwitchPOV call (lab)
void* EquipRefreshKeepTestSwitchHook();                           // self-test
void* EquipRefreshKeepTestSwitchOrig(void* fake);                 // self-test
uint32_t EquipRefreshKeepTestViewOff();                           // self-test
uint32_t EquipRefreshKeepTestSkipOff();                           // self-test
bool EquipRefreshKeepInViewSwitch();                              // inside SwitchPOV on this thread (keep installed)
bool EquipRefreshKeepIsKeptActor(const void* obj);                // EquipRefreshKeepCloth: obj = an actor kept by the current view switch
uint32_t EquipRefreshKeepSwitchSerial();                          // EquipRefreshKeepCloth: count of outermost view switches
void EquipRefreshKeepArmSkip(const uint8_t* cac);                 // lab verify: skip the refresh's next CreateChildActor for cac
bool EquipRefreshPovHooked();                                     // SwitchPOV's entry hook installed
void EquipRefreshSetPovLab(bool on);                              // lab: PovSwitchLab wraps SwitchPOV
uint64_t EquipRefreshPovGame(uint8_t* ctrl, uint64_t pov, uint64_t remember, uint64_t r9);  // the game's SwitchPOV
void EquipRefreshKeepTestScope(bool in);                          // self-test
void EquipRefreshKeepTestKept(const void* actor);                 // self-test: EquipRefreshKeepCloth's kept actor
void* EquipRefreshKeepTestVcallHook();                            // self-test
uint8_t* EquipRefreshKeepTestSwitchTrampoline();                  // self-test
void SetEquipRefreshOneSpawn(int mode);                           // live 0/1 once installed
bool EquipRefreshOneSpawnRedundant(const uint8_t* cac, const void* cls, const void* tmpl);  // the skip guard
bool EquipRefreshOneSpawnIsOn();                                   // installed and on
uint8_t* EquipRefreshOneSpawnSetClass();                          // the original SetChildActorClass when installed, else nullptr
void EquipRefreshOneSpawnGameCall(uint8_t* cac, void* cls, void* tmpl);  // the game's SetChildActorClass (lab verify)
void LogEquipRefreshOneSpawnStats();
void* EquipRefreshOneSpawnTestSetup(void* fakeSetClass, uint32_t classOff, uint32_t childOff, uint32_t tplOff);  // self-test
void* EquipRefreshOneSpawnTestHook();                             // self-test: the call-site hook
bool InstallClothRegisterRefresh();                  // ClothRegisterLiteRefresh: the equipment-slot refresh's calls in the window
                                                     // (after InstallClothRegisterSkip)
void SetClothRegisterRefresh(int mode);              // ClothRegisterLiteRefresh: 0 off, 1 on; live once installed
bool InstallAppearanceRefreshCloth(bool beforeGameCode);  // AppearanceRefreshCloth (menucut): RefreshAppearance's refresh call
void SetAppearanceRefreshCloth(int mode);            // AppearanceRefreshCloth: 0 off, 1 identical; live once installed
void LogAppearanceRefreshClothStats();
void AppearanceRefreshClothTestSetup();              // self-test: counts as installed
void ClothRegisterRefreshTestSetup(void* refresh);
void ClothKeepRecordTestSetup(void* getAsset, void* getPhys, uint32_t collOff);  // self-test only (EquipRefreshKeepCloth 2's record)   // self-test only
void** ClothRegisterUnregisterSlot();               // for ClothBuildDefer: OnUnregister's slot while this file's hook holds it
void ClothRegisterLiteTestSetup(void* addRules, void* ccEnable, void* ccUpdate);  // self-test only (after ClothRegisterTestSetup)
void LogClothRegisterStats();
bool ClothRegisterInfo(ClothRegisterInfoOut* out);
ClothRegisterStats GetClothRegisterStats();
void ClothRegisterTestSetup(void* recreate, void* execRecreate, void* execSuspended, void* execEnabled, void* requiresSync,
                            void* calcBounds, void* equip, void* clothVtable, uint32_t proxyOff, uint32_t registeredOff);  // self-test only

// ---- static_bodies.cpp (ParallelStaticBodies) ----
struct StaticBodiesInfoOut { uint8_t* call; uint8_t* create; uint32_t handleOff, staticOff; void* hook; int threads; };
bool FindParallelStaticBodies();                     // locate the call (no patching); false = unavailable (logged)
bool InstallParallelStaticBodies(bool beforeGameCode, int threads, int minBodies);  // start-up only (one call redirected)
void SetParallelStaticBodies(bool enabled, int minBodies);  // switchable live
void LogParallelStaticBodiesStats();
bool ParallelStaticBodiesInfo(StaticBodiesInfoOut* out);
void ParallelStaticBodiesTestJitter(bool on);  // self-test only: helper threads yield at random points
void ParallelStaticBodiesTestHold(int ms);     // self-test only: helper threads sleep this long after each wake
void ParallelStaticBodiesTestSetup(void* fakeCreate, uint32_t handleOff, uint32_t staticOff, int threads, int minBodies);  // self-test only
// The game allocator's per-thread caches on our helper threads (ParallelStaticBodies and PhysicsFlushParallel).
struct HelperCachesInfoOut { uint8_t* setup; uint32_t* slot; int refs; };
bool FindHelperThreadCaches();                       // locate FMallocBinned2's per-thread cache set-up (no patching)
void SetHelperThreadCaches(bool enabled);            // switchable live; takes effect at each helper's next job
void HelperThreadCache();                            // on a helper thread, between jobs: give it / take away its cache
bool HelperThreadCachesInfo(HelperCachesInfoOut* out);
void HelperThreadCachesTestSetup(void* fakeSetup, uint32_t* fakeSlot);  // self-test only
// PipelinedSceneAdd: InitStaticBodies' scene add with registration and query-structure inserts side by side.
bool FindPipelinedSceneAdd();
bool InstallPipelinedSceneAdd(bool beforeGameCode, int minBodies);  // start-up only (two calls redirected)
void SetPipelinedSceneAdd(bool enabled, int minBodies);            // switchable live
void LogPipelinedSceneAddStats();
void* PipelinedSceneAddTestSetup(void* add, void* toSolver, const volatile uint8_t* flag, uint32_t solverOff, uint32_t lockOff,
                                 uint32_t collOff, int minBodies);  // self-test only: returns the stub for the inner call
void* PipelinedSceneAddTestHook();                                   // self-test only: the hook of the outer call
bool PipelinedSceneAddInfo(uint8_t** sites, uint32_t* offsets);  // sites: call A, AddActorsToScene, call B, AddActorToSolver, flag
// PipelinedBodyCreation: one component's body creation, registration and inserts side by side (ParallelStaticBodies's and
// 28b's hooks; no patch of its own).
bool FindPipelinedBodyCreation();                  // ExecuteWrite, InitBodies' lambda, its body flag (no patching)
void SetPipelinedBodyCreation(bool enabled);       // switchable live (no-op unless found and ParallelStaticBodies installed)
void LogPipelinedBodyCreationStats();
bool PipelinedBodyCreationInfo(uint8_t** sites, uint32_t* offsets);  // sites: ExecuteWrite, lambda; offsets: flag off, bit
void PipelinedBodyCreationTestSetup(void* lambda, void* execWrite, uint32_t postOff, uint8_t postBit);  // self-test only
// GpuSceneParallelUpload: r.GPUScene.ParallelUpdate set to 1 (gpuscene_upload.cpp).
bool FindGpuSceneParallelUpload();                 // the console variable's registration and value pointer (no patching)
void SetGpuSceneParallelUpload(bool enabled);      // once per second from the monitor; switchable live
void GpuSceneParallelUploadTestSetup(int32_t* volatile* slot);  // self-test only: a fake value pointer slot
int32_t* volatile* GpuSceneParallelUploadSlotForTest();         // self-test only
// VtStreamingUploads : r.VT.MaxUploadsPerFrame.Streaming set to N (vt_streaming_uploads.cpp).
bool FindVtStreamingUploads();                     // the console variable's registration and value pointer (no patching)
void SetVtStreamingUploads(int uploads);           // once per second from the monitor; 0 = the game's value; live
void LogVtStreamingUploadsStats();
// FoliageDetailTrim (optional tweak): r.Nanite.ViewMeshLODBias.Min 0.5 (2+ act as 1) (render/foliage_detail_trim.cpp).
void SetFoliageDetailTrim(int level);              // monitor thread, every second: the key (0 = the game values); live once the AddToWorld hook is in
void FoliageDetailTrimTestSetup(void* minCvar);  // self-test only: fake console variables
void FoliageDetailTrimOnGameThread();              // game thread, every AddToWorld call (StreamGranBeforeAdd)
long FoliageDetailTrimSets();                      // self-test only
bool FoliageDetailTrimNamesInGame();               // self-test: both names in the exe's .rdata
void VtStreamingUploadsTestSetup(int32_t* volatile* slot);  // self-test only: a fake value pointer slot
int32_t* volatile* VtStreamingUploadsSlotForTest();         // self-test only
// DirtyTreeQuickInsert: greedy sibling choice for dirty-element-tree inserts ("equivalent" class).
bool InstallDirtyTreeQuickInsert(bool beforeGameCode);  // start-up only (three calls redirected)
void SetDirtyTreeQuickInsert(bool enabled);             // switchable live
void LogDirtyTreeQuickInsertStats();
int32_t QuickFindBestSibling(uint8_t* tree, const double* bounds, bool* addToLeaf, int32_t leafCapacity);  // self-test
// ... and what BulkIndexInsert uses of DirtyTreeQuickInsert's three call sites (static_bodies.cpp)
using DirtyInsertHookFn = int32_t* (*)(uint8_t* tree, int32_t* out, void* payload, const double* bounds);
bool DirtyTreeSitesInstalled();
void SetDirtyInsertHook(DirtyInsertHookFn hook);  // null: DirtyTreeQuickInsert's path
int32_t* DirtyInsertDefault(uint8_t* tree, int32_t* out, void* payload, const double* bounds);  // DirtyTreeQuickInsert's path for one insert
int32_t* InsertLeafForcedSibling(uint8_t* tree, int32_t* out, void* payload, const double* bounds, int32_t sibling);
void DirtyTreeTestSetup(void* insertLeaf, void* fbs, const int32_t* leafCap);                // self-test only
int32_t* DirtyTreeTestInsert(uint8_t* tree, int32_t* out, void* payload, const double* bounds);  // self-test only
int32_t DirtyTreeTestFbs(uint8_t* tree, const double* bounds, bool* addToLeaf);                  // self-test only

// ---- bulk_insert.cpp (BulkIndexInsert): batched dirty-tree inserts, FlushInternal beside FlushAsync ----
bool InstallBulkIndexInsert(bool beforeGameCode);  // start-up only (DirtyTreeQuickInsert's sites + entry detours)
void SetBulkIndexInsert(bool bulk, int minOps, bool internalParallel);  // switchable live
void LogBulkIndexInsertStats();
void BulkFlushAsyncBegin(uint8_t* evolution);  // PhysicsFlushParallel's FlushAsync hook, at its start (physics step's thread)
void BulkFlushAsyncEnd();                      // ... at its end
void BulkBatchBegin(int ops);                  // a pass on this thread files `ops` changes (batched if on and enough)
void BulkBatchEnd();                           // ... done: the batched trees get their final shape
struct BulkTestStats { uint64_t passes, inserts, rebuilt, broken, fallback; };
BulkTestStats BulkIndexInsertTestStats();       // self-test
void BulkIndexInsertTestSetup(bool bulk, int minOps);  // self-test: DirtyTreeQuickInsert's sites are models (DirtyTreeTestSetup)
void BulkParallelTestSetup(void* fakeFlushInternal, uint32_t numOffset, const int32_t* cvar, bool on);  // self-test
void BulkTestFlushInternal(uint8_t* evolution);        // self-test: FlushInternal's detour
void SetPhysicsQueueShrinkOnce(bool on);               // PhysicsQueueShrinkOnce, live (no-op unless installed with BulkIndexInsert)
struct ShrinkTestInfo { bool installed; uint8_t* site; void* hook; void* real; };
ShrinkTestInfo BulkShrinkTestInfo();                    // self-test: PhysicsQueueShrinkOnce's call site and functions
void BulkShrinkTestSetup(void* fakeExtOriginal, void* fakeShrink, bool on);  // self-test: fakes for the catch-up and shrink
void BulkTestCatchUp(uint8_t* evolution, void** structure, uint8_t* queue);  // self-test: the catch-up's detour
// ---- destroy_batch.cpp (PhysicsDestroyBatch): the step's destruction of removed bodies, same physics state ----
bool InstallPhysicsDestroyBatch(bool beforeGameCode, int minProcessors);  // start-up only; the helper from minProcessors on
void SetPhysicsDestroyBatch(int mode, int minPending);                    // live once installed (0/4 off, 1, 2, 3)
void LogPhysicsDestroyBatchStats();
// streaming/stream_granularity.cpp (StreamRegisterGranularity): smaller registration steps of streamed-in levels
int32_t* FindStreamRegisterGranularityVar();      // the cvar's bound int (also on the mapped exe)
uint8_t* FindAddToWorld(bool checkPrologue);      // UWorld::AddToWorld (the function of the int's only read)
bool InstallStreamRegisterGranularity(bool beforeGameCode, const uint8_t* probeAdd);  // start-up, key on: the AddToWorld hook
void StreamGranBeforeAdd(bool considerTimeLimit); // game thread, every AddToWorld call: sets the value it should see
void SetStreamRegisterGranularity(int value);     // monitor thread, every second: StreamRegisterGranularity (live)
void StreamGranLogStats();                        // stats interval (no-op unless active)
void StreamGranTestSetup(void* gran, void* limit);  // self-test: fake console variables
// self-test: the game's streaming settings check with fakes (s.AdaptiveAddToWorld.AddToWorldTimeSliceMax, .Enabled,
// p.Chaos.EnableAsyncInitBody, s.AllowIncrementalPreRegisterComponents), ready to run once; all null: back to not looked up
void StreamSettingsTestSetup(void* slice, void* enabled, void* asyncInit, void* preRegister);
int StreamSettingsState();                        // self-test: 0 not looked at yet, 1 the game's settings, 2 not in force, -1 not known
void SetStreamInBudget(int value);                // StreamInBudget (live; 0 off, 1 = slice 1 / async 3 ms, 2 = 2 / 3 ms)
void StreamBudgetTestSetup(void* slice, void* async);  // self-test: fake console variables
unsigned StreamBudgetLeftAlone(unsigned* lines);  // self-test: times a variable was left alone, and the log lines about it
// StreamInHeavySkipMs (heavyskip 2026-11-23, S-028): the AddToWorld call of the level already being made visible
// (UWorld::CurrentLevelPendingVisibility) left for the next frame when the frame is already long at the call (StreamInBudget 1
// or 2, outside the loading mode, only calls whose time limit stock keeps; needs NpcCreationPacing's clock)
struct StreamHeavySkipFields {  // UWorld offsets read from AddToWorld's own instructions
    uint32_t pending = 0, worldType = 0, matchStarted = 0;  // CurrentLevelPendingVisibility, WorldType, bMatchStarted's byte
    uint8_t matchMask = 0;                                   // bMatchStarted's bit
    bool ok = false;
};
bool StreamHeavySkipFindFields(const uint8_t* addToWorld, size_t searchBytes, StreamHeavySkipFields* out);  // each pattern once
void StreamHeavySkipInstallFields(const uint8_t* addToWorld);  // install: find them (one log line either way)
void SetStreamInHeavySkip(int ms, int maxPerLevel);  // monitor thread, every second (live; 0 off)
bool StreamHeavySkipBeforeAdd(const void* world, const void* level, bool considerTimeLimit);  // game thread, every AddToWorld call: true = skip
bool NpcPacingFrameClock(uint64_t* startUs, uint64_t* elapsedUs);  // npcs/npc_pacing.cpp, game thread: the frame start (cap sleep end) and time since
struct StreamHeavySkipTestStats {
    unsigned skipFrames, declinedInRow, declinedCap, declinedRepeat, noClockLogs, fromMedian, maxPerLevel, pendingSkips;
};
void StreamHeavySkipTestReset(int ms, int maxPerLevel);  // self-test: fresh state, key set
bool StreamHeavySkipTestCall(const void* level, const void* pending, bool timeLimit, bool loading, bool clockOk,
                             uint64_t frameStartUs, double elapsedMs);
void StreamHeavySkipTestFields(const StreamHeavySkipFields* f);  // self-test: the fields as if found (nullptr: none)
bool StreamHeavySkipTestReadWorld(const void* world, const void** pending, bool* timeLimit);  // self-test: the entry's world read
StreamHeavySkipTestStats StreamHeavySkipTestRead();
// npcs/nav_query_priority.cpp (NavQueryPriority): the navigation query task at normal priority
bool StreamGranHookActive();                     // the AddToWorld hook is in place (shared by StreamRegisterGranularity, StreamInBudget, NavQueryPriority)
void NavQueryPriorityOnGameThread();             // game thread, every AddToWorld call (StreamGranBeforeAdd)
void SetNavQueryPriority(int value);             // monitor thread, every second: the key (live; 1 on, else off)
bool NavQueryPriorityNameInGame();               // self-test: the name found once in .rdata and referenced from code
void NavQueryPriorityTestSetup(void* fakeCvar);  // self-test: a fake console variable
unsigned NavQueryPrioritySets();                 // self-test
// physics/physics_substep_cap.cpp (PhysicsSubstepCap): the physics settings' MaxSubstepDeltaTime 0.03 / MaxSubsteps 4
void PhysicsSubstepCapOnGameThread();            // game thread, every AddToWorld call (StreamGranBeforeAdd)
void PhysicsSubstepCapFindAtStart();             // start-up, key on: FName's constructor and GUObjectArray by pattern
void SetPhysicsSubstepCap(int value);            // monitor thread, every second: the key (live; 1 on, else off)
void PhysicsSubstepCapTestSetup(uint8_t* fakeArray, void* fakeFname, const wchar_t* fakeIni);  // self-test: fakes
unsigned PhysicsSubstepCapSets();                // self-test
bool PhysicsSubstepCapIniLines(const char* text);  // self-test: the Engine.ini check on a text
int NavQueryPriorityNameState();                 // self-test: 0 the name not checked yet, 1 found, 2 not (monitor thread checks it)
// physics/body_spread.cpp (BodyRemovalSpread): a streamed-out level's instance bodies terminated over frames
bool InstallBodyRemovalSpread(bool beforeGameCode, int key, int perFrame, int maxFrames, int min, int nearM, bool frameHooks,
                              const wchar_t* iniPath);  // start-up only (key != 0; lab: always); needs NpcCreationPacing's hooks
void SetBodyRemovalSpread(int key, int perFrame, int maxFrames, int min, int nearM);  // monitor thread, each second (live)
void LogBodyRemovalSpreadStats();                       // stats interval (nothing when nothing happened)
const uint8_t* BodyRemovalSpreadUnregStub();            // the stub RemoveFromWorld's unregister call was patched to (or nullptr)
// streaming/endplay_slice.cpp (StreamOutEndPlaySlice; Epic UE 5.6.0 dfeb9ecce7): a streamed-out level's EndPlay in batches
bool InstallStreamOutEndPlaySlice(bool beforeGameCode, int key);  // start-up only (key != 0; lab: always), after BodyRemovalSpread
void SetStreamOutEndPlaySlice(int key);                 // monitor thread (live once installed)
void LogStreamOutEndPlaySliceStats();                   // stats interval (nothing when no level was removed)
bool StreamOutEndPlaySliceHook(void* level, int32_t n); // the hook (self-test calls it with fakes)
bool StreamOutEndPlaySliceTestDiscover(const GameModule& game, uint32_t rva[4], uint32_t* dataOff, uint32_t* numOff);
void StreamOutEndPlaySliceTestSetup(void* next, void* route, uint32_t dataOff, uint32_t numOff, int gran);
void StreamOutEndPlaySliceTestAge(double ms);           // self-test: the pending level's last call that much earlier
// memory/gc_pass_after_busy.cpp (GcPassAfterBusy): a due timer GC pass waits through busy frames (engine's one-frame delay)
bool InstallGcPassAfterBusy(bool beforeGameCode, int key, bool sharedUse = false);  // start-up only (key != 0 or GcPrepAhead on; lab: always), then live
bool GcPassAfterBusyInstalled();                            // the timer-call hook is in place (GcPrepAhead runs from it)
bool GcTimerAsyncLoading();                                 // game thread: the engine's IsAsyncLoading (GcPrepAhead's gate)
int GcTimerBusy();                                          // game thread: GcPassAfterBusy's busy signals now (1 add, 2 remove, 4 units, 8 time)
void SetGcPassAfterBusy(int key, bool memoryShort);         // monitor thread, every second (MemoryRelief's RAM/commit signal)
void LogGcPassAfterBusyStats();                             // stats interval (nothing when no timer pass fell due)
uint8_t* FindIncrementalPurgePending(const GameModule& game);  // UE's IsIncrementalPurgePending (CreateAhead; no writes)
void GcPassAfterBusyNoteStream(int kind);                   // game thread: 0 a level's AddToWorld step, 1 its RemoveFromWorld step
void GcPassAfterBusyNoteAdd(int64_t qpcTicks);              // game thread: an AddToWorld call's own time (noted when it did work)
bool GcPassAfterBusyWatching();                             // installed (or under self-test): the AddToWorld hook times its calls
float GcPassAfterBusyInterval(void* engine, bool playersConnected);  // the hook (self-test calls it with fakes)
struct GcPassAfterBusyFakes {
    uint32_t slot, tslOff, flagOff;
    bool (*purgePending)();
    const double* deltaTime;
    const uint64_t* frameCounter;
    const int32_t* asyncVar;
    bool (**asyncFn)();
    uint64_t (*now)();
    bool (*frame)(uint64_t* elapsedUs, uint64_t* unitUs);
    bool (*menu)(int32_t* namedFreezes, int32_t* mode);
};
bool GcPassAfterBusyTestDiscover(const GameModule& game, uint32_t rva[7], uint32_t off[3]);  // self-test: on the mapped exe
bool GcPassAfterBusyTestFindOn(const GameModule& game);       // self-test: discovery on altered bytes
bool GcPassAfterBusyTestEntry(const uint8_t* entry);          // self-test: the entry check (game's prologue or a hook's jump)
const char* GcPassAfterBusyTestLayout(uint32_t full, uint32_t tsl, uint32_t slot, uint32_t flagCmp, uint32_t flagClear);  // nullptr = ok
bool GcPassAfterBusyTestCall(const uint8_t* site, const uint8_t* slot, uint8_t out[6]);  // self-test: the 6 bytes written
void GcPassAfterBusyTestSetup(const GcPassAfterBusyFakes& k);  // self-test: fakes, state and counters reset
void GcPassAfterBusyTestTeardown();                     // self-test: nothing installed, fakes cleared (after GcHoldRun)
void GcPassAfterBusyTestCounts(uint64_t out[16]);
// memory/gc_prep_ahead.cpp (GcPrepAhead): streamed-out levels prepared for the next GC pass in calm frames just before it
struct GcTimerFrame {
    float tsl;          // UEngine::TimeSinceLastPendingKillPurge, this frame's DeltaTime already added
    float interval;     // GetTimeBetweenGarbageCollectionPasses()
    bool purgePending;  // IsIncrementalPurgePending()
};
bool GcPrepAheadFindable();                                 // start-up: its code and the GC lock found (InstallGcPassAfterBusy's sharedUse)
bool InstallGcPrepAhead(bool beforeGameCode, int key);     // start-up only (key != 0; lab: always; needs GcPassAfterBusy's hook), then live
void SetGcPrepAhead(int key, int minAgeMs, int maxPerFrame, int budgetUs, int windowMs);  // monitor thread, every second
void LogGcPrepAheadStats();                                // stats interval (nothing when nothing happened)
bool GcPrepAheadActive();                                  // game thread: the hook should call the step
void GcPrepAheadFrame(const GcTimerFrame& f);              // game thread: the step (GcPassAfterBusy's hook, once per frame)
void GcPrepAheadNoteAdd(const void* level);                // game thread: AddToWorld's level (the "wanted again" counter)
struct GcPrepAheadFakes {
    int32_t* num;
    uint64_t** data;
    int32_t* prepared;
    void* (*get)(const void* weakPtr);
    void (*prep)(void* level);
    const int32_t* softCount;
    const uint8_t* lowMemory;
    void* const* engine;
    uint32_t worldList, worldNum, ctxWorld, inTickOff;
    uint8_t inTickMask;
    uint64_t (*now)();
    bool (*frame)(uint64_t* elapsedUs, uint64_t* unitUs);
    bool (*menu)(int32_t* namedFreezes, int32_t* mode);
    bool (*tryLock)();  // the engine's GC lock without blocking (true = held by us)
    void (*unlock)();
};
bool GcPrepAheadTestDiscover(const GameModule& game, uint32_t rva[16], uint32_t off[5], const char** why);  // self-test: mapped exe
bool GcPrepAheadTestTryLock(void* const* singleton, void (*release)(), bool unlockAfter);  // self-test: the real TryGCLock on a fake lock object
bool GcPrepAheadTestFindOn(const GameModule& game);        // self-test: discovery on altered bytes
void GcPrepAheadTestSetup(const GcPrepAheadFakes& k);      // self-test: fakes, state and counters reset (installed)
void GcPrepAheadTestTeardown();
void GcPrepAheadTestCounts(uint64_t out[32]);
bool GcPrepAheadTestRemove(uint64_t key);                  // self-test: remove-by-value on the fake list
// memory/gc_mark_priority.cpp (GcMarkPriority): a task worker runs its part of a GC pass's mark at least at normal priority
bool InstallGcMarkPriority(bool beforeGameCode, int key);  // start-up only (key != 0; lab: always), then live
void SetGcMarkPriority(int key);                           // monitor thread, every second: 0 off, 1 normal, 2 above normal
bool GcMarkPriorityInstalled();
void LogGcMarkPriorityStats();                             // stats interval (nothing when no pass ran)
bool GcMarkPriorityTestFind(const GameModule& game, uint32_t rva[5]);  // self-test: lea x2, thunk x2, ProcessAsync (RVAs)
const char* GcMarkPriorityTestPatch(const GameModule& game);  // self-test: find + patch a fake module (nullptr = done)
void* GcMarkPriorityTestWrapper(int i);                        // self-test: Wrap<i>
void GcMarkPriorityTestSetup(void* orig0, void* orig1, int key);  // self-test: fake thunks, the level, counters reset
void GcMarkPriorityTestCounts(uint64_t out[3]);                // self-test: parts run, raised, raise failed
// loading/startup_bar_finish.cpp (StartupBarFinish, loader106; S-058): the loading-bar finish loops end at their first step
bool InstallStartupBarFinish(bool beforeGameCode, int key);  // start-up only (key != 0; lab: always, timing the loops)
void SetStartupBarFinish(int key);                    // monitor thread (live once installed, from the next loop)
void LogStartupBarFinishStats();                      // stats interval (nothing when no loop ran)
void StartupBarFinishStep(uint64_t arg, uint8_t* data, uint64_t site);  // the hook (self-test calls it with a fake step)
uint64_t StartupBarFinishDtor(uint64_t menu, uint64_t flags);  // the destructor-call hook (spends key 1; self-test with a fake)
bool StartupBarFinishTestDiscover(const GameModule& game, uint32_t rva[5]);
void StartupBarFinishTestSetup(void* step, void* dtor, int mode, bool firstClosed);
bool StartupBarFinishTestFirstClosed();
// loading/topic_sort.cpp (TopicSort, gapfix; S-058): the dialogue-topic list sort (exe+0x684EC60) as a stable merge sort
bool InstallTopicSort(bool beforeGameCode, int key);  // start-up only (key != 0; lab: always, timing the sorts)
void SetTopicSort(int key);                          // monitor thread (live once installed)
void LogTopicSortStats();                            // stats interval (nothing when no sort ran)
void TopicSortEntry(void* list);                     // the entry's target (self-test calls it through the patched entry)
bool TopicSortTestDiscover(const GameModule& game, uint32_t rva[5], int32_t* listOffset);
bool TopicSortTestInstall(const GameModule& game, int mode);  // self-test: patches the mapped exe's entry
void TopicSortTestMode(int mode);
bool TopicSortTestSort(void* list, int (*cmp)(const char*, const char*));  // our sort alone on a fake list
// loading/form_cast_cache.cpp (FormCastCache, s058cut; S-058): the per-form component table exe+0x692E4D0 from a per-class cache
bool InstallFormCastCache(bool beforeGameCode, int key);  // start-up only (key != 0)
void SetFormCastCache(int key);                           // monitor thread (live once installed)
void LogFormCastCacheStats();                             // stats interval
uint64_t FormCastCacheFill(void** table, uint8_t* form);  // the entry's target
bool FormCastCacheTestInstall(const GameModule& game, int mode, uint32_t* fnRva, uint32_t* slotRva);  // self-test: patches the mapped exe
void FormCastCacheTestMode(int mode);
void FormCastCacheTestCompare(uint64_t* compared, uint64_t* mismatch);
bool FormCastCacheTestCacheable(const void* vptr);
void FormCastCacheTestCounts(uint64_t* hits, uint64_t* firsts, uint64_t* uncacheable);
// loading/owner_scan_hint.cpp (OwnerScanHint, s058cut; S-058): the info reset's topic-of-info walk exe+0x684DB60 with a last-topic hint
bool InstallOwnerScanHint(bool beforeGameCode, int key);  // start-up only (key != 0)
bool OwnerScanHintInstalled();
void SetOwnerScanHint(int key);                           // monitor thread (live once installed)
void LogOwnerScanHintStats();                             // stats interval
uint8_t* OwnerScanHintCall(uint8_t* info, void* returnAddress);  // the hook's body (self-test passes the return address)
bool OwnerScanHintTestDiscover(const GameModule& game, uint32_t rva[3]);
bool OwnerScanHintTestInstall(const GameModule& game, int mode, void** site);
uint8_t* OwnerScanHintTestOrig(uint8_t* info);
void OwnerScanHintTestReset(int mode);
void OwnerScanHintTestCounts(uint64_t* hits, uint64_t* misses, uint64_t* compared, uint64_t* mismatch);
bool OwnerScanHintTestOpen();
void OwnerScanHintTestAge(int64_t ticks);
// loading/plugin_prefetch.cpp (PluginPrefetch, gapfix; S-058): the active plugin files read once at start-up
void StartPluginPrefetch(int key);  // start-up (both routes); starts a thread that exits when done
void PluginPrefetchParse(const char* text, size_t len, std::vector<std::wstring>* out);  // Plugins.txt -> plain names
std::wstring PluginPrefetchDataDir(const std::wstring& exePath, const wchar_t* literal);   // "" when it does not fit
bool PluginPrefetchFindLiteral(const GameModule& game);  // the game's L"Dev/ObvData/Data/Plugins.txt" in .rdata
// menus/menu_file_prefetch.cpp (MenuFilePrefetch, s050first; S-050 / S-051): the loose menu files read once at start-up
struct MenuFilePrefetchResult {
    int files = 0;
    uint64_t bytes = 0;
    double slowestMs = 0;
    std::wstring slowest;
};
void StartMenuFilePrefetch(int key);  // start-up (both routes); starts a thread that exits when done
std::wstring MenuFilePrefetchDir(const std::wstring& exePath, const wchar_t* literal);  // <data folder>\Menus; "" when it does not fit
void MenuFilePrefetchRun(const std::wstring& dir, MenuFilePrefetchResult* r);  // the thread's work, synchronous (self-test)
// loading/reset_loaders.cpp (ResetLoadersNoFlush; Epic UE 5.4.0 0d790f0ba5): no flush for a package without a linker
bool InstallResetLoadersNoFlush(bool beforeGameCode, bool key);  // start-up only (key on; lab: always)
void SetResetLoadersNoFlush(bool on);                   // monitor thread (live once installed)
void LogResetLoadersNoFlushStats();                     // stats interval (nothing when not called)
void ResetLoadersNoFlushHook(void* obj);                // the hook (self-test calls it with fakes)
bool ResetLoadersNoFlushTestDiscover(const GameModule& game, uint32_t rva[5], uint32_t* linkerOff);
void ResetLoadersNoFlushTestSetup(void* game, void* getPackage, void* findLinker, void* isAsyncPtr, bool on);
void ResetLoadersNoFlushTestCounts(uint64_t* calls, uint64_t* skipped, uint64_t* linker);
// guards/pair_race.cpp (PairReleaseOnce, game bug fix; lab also PairRaceProbe): each pairing buffer released once
bool InstallPairRace(bool beforeGameCode, int fixKey, const wchar_t* iniPath);  // start-up only (lab: PairRaceProbe's own key)
void LogPairReleaseOnceStats();   // stats interval: the skipped early releases, when the count changed
struct PairRaceDiscovery {
    uint8_t* release, *acquire, *first, *dtor, *drain, *erase, *runSession;  // pool Release, Acquire (lab); early release; destructor; manager +8; erase; RunSession
    void** releaseSlot, **acquireSlot;  // the pool vtable (lab)
    uint8_t* runCall;                   // RunSession's call of the early release (exe+0x45910F0)
    uint8_t* firstRet, *dtorRet, *drainRet;  // where the pool Release returns to at the three teardown sites
    uint8_t* stepLoop, *preTickRet, *flowRet;  // exe+0x489C880 and its two callers' return addresses (lab; may stay null)
};
bool PairRaceDiscover(const GameModule& game, PairRaceDiscovery* out, const char** missing);  // self-test (no writes)
int PairReleaseOnceTestInstall(); // self-test: the fix's writes and stubs on the mapped exe; 0 = passed
// render/water_info_skip.cpp (WaterInfoSkip): a water zone's same-input water-info redraw skipped (equivalent)
bool InstallWaterInfoSkip(bool beforeGameCode, int key, uint8_t* gtFn, const wchar_t* iniPath);  // start-up, after InstallWaterCapture
bool WaterInfoSkipInstalled();
void SetWaterInfoSkip(int mode);                     // live: 0 off, 1 skip same-input redraws (lab: 2 proof)
bool WaterInfoSkipGt(const uint8_t* ctx);            // game thread, before UpdateWaterInfoRendering: true = skip the call
void LogWaterInfoSkipStats();
uint8_t* FsrPreAlphaHooked();                        // water_info.cpp: FSR3's PostRenderOpaque once its slot is hooked (CaptureFsrCopySkip)
uint8_t* WaterInfoGtSite();                          // water_info.cpp: UpdateWaterInfoRendering when its game-thread detour is in
uint64_t WaterInfoGtCalls();                         // ... and how often that detour was called (skipped calls too)
int WaterInfoSkipTestLogic();                        // self-test: 0 = all checks passed
const char* WaterInfoSkipTestPins(const GameModule& game, uint8_t* fn);  // self-test: nullptr = every layout read matches
// render/water_spread.cpp (WaterInfoSpread): water-info updates spread over frames / merged (equivalent; port130k)
bool InstallWaterInfoSpread(bool beforeGameCode, int mode, int nearM, int perFrame, int maxFrames, int mergeMs);  // start-up only
void SetWaterInfoSpread(int mode, int nearM, int perFrame, int maxFrames, int mergeMs);  // live once installed
void LogWaterInfoSpreadStats();
// WaterInfoAfterCrossing (waterlate, S-003): a zone's water-info request held while levels are added / removed, bounded
void SetWaterInfoAfterCrossing(int afterMs, int quietMs);  // before InstallWaterInfoSpread (installs the site when on), then live
void WaterCrossingNoteStream();                     // game thread: a level add / remove step (StreamOutEndPlaySlice's hook)
bool WaterCrossingWatching();                       // installed and on: the AddToWorld hook times its calls
void WaterCrossingNoteAdd(int64_t qpcTicks);        // StreamRegisterGranularity's AddToWorld hook: the call's own time (QPC ticks)
int StreamLoadingModeNow();                         // stream_granularity.cpp, game thread: Altar's loading mode 1 / 0, -1 unknown
int WaterSpreadTestLocalTess(const GameModule& game);  // self-test: bEnableLocalOnlyTessellation's offset as read from the code (0 = none)
int WaterSpreadTestCrossingBits();                  // self-test: failed checks of WaterSpreadTestLogic's cases 21-26 (0 = none)
int WaterSpreadTestDiscover(const GameModule& game, uint32_t* flag, uint32_t* tex, uint32_t* extents, uint32_t* groundZ);  // self-test
int WaterSpreadTestLogic();                                                           // self-test: 0 = all checks passed
// menus/map_spread.cpp (MapPopupSpread): the map menu's icon build (drop lists cleared unseen, reuse equal rebuilds; port130k)
bool InstallMenuLoadKeep(bool beforeGameCode);   // menus/menu_load_keep.cpp (menubuild): start-up only
void SetMenuLoadKeep(int mode, int capMB);       // live once installed: 0 off, 1 keep, (lab) 2 observe
void MenuLoadKeepTick();                         // monitor thread, about once a second (finds the FName pool)
void LogMenuLoadKeepStats();                     // stats interval
uint8_t* MenuLoadKeepFindTryLoad(const GameModule& game);  // self-test: FSoftObjectPath::TryLoad on the mapped exe
uint8_t* MenuLoadKeepFindLoopCall(const GameModule& game);  // the exe+0x491ED70 loop's LoadSynchronous call (fix1126)
void SetMenuInputContextCache(int mode);         // MenuInputContextCache: live 0 / 1 (lab 2 = on + compare)
int MenuInputContextCacheTestLogic();            // self-test: 0 = all checks passed
bool MenuLoadKeepTestTick();                     // self-test: one round takes the name table
int MenuLoadKeepTestLogic();                     // self-test: class names, root / cluster / cap / unroot logic with a fake GUObjectArray
bool InstallMapPopupSpread(bool beforeGameCode, int mode, bool pacingHooked);  // start-up only (native tables before registration)
void SetMapPopupSpread(int mode);                 // live once installed: 0, 1 drop, 4 reuse, 5 both, + 16 once (with 4)
void SetMapOnceShapeGuard(int on);               // lab maponce: 0 = ignore the hover Blueprint shape check
void SetMapLocalListOnce(int mode);                // MapLocalListOnce (maplocal2): live
void SetMapIconKeepInOpen(bool on);               // MapIconKeepInOpen (maplocal): live; acts only while MapIconKeep is on
void SetMapIconKeep(int mode);                    // MapIconKeep: 0 off, 1 on (install at start-up when != 0; a change applies at a frame end)
void SetMapColdKeys(int playerTurnReuse, int iconAhead, int hiddenListLater);  // mapcold (S-051): MapPlayerTurnReuse, MapIconAhead
                                                 // (start-up when != 0, then live), MapHiddenListLater (live)
// map_marker_count.cpp (S-051, mapfirst): how many markers the world map will show, read from the old engine's own lists, for
// the spares MapIconAhead makes before the session's first map opening. Reads only.
struct MapMarkerSites {
    uint8_t *tes = nullptr, *worlds = nullptr;  // globals: TES; the holder of the world list
    int32_t world = 0, parent = 0, refs = 0, extras = 0;  // TES's current world; a world's parent; a cell's reference list; a reference's extra data
    uint8_t name = 0, cell = 0, head = 0, type = 0, data = 0;  // a world's name and persistent cell; the list's first node; the marker's extra-data type, its data
    uint32_t fallback = 0;                       // the form id of the world the map shows without a current world
};
bool MapMarkerCountDiscover(const GameModule& game, MapMarkerSites* out);  // patterns and checks only, nothing written
const char* MapMarkerCountInstall();             // start-up (no code changed); nullptr, or what was not found
bool MapMarkerGameUp();                          // GT: a game is loaded (not the title screen)
int MapMarkerCount(const char** why);            // GT: the count; < 0 = not known (why)
int MapMarkerCountTestSteps();                   // self-test on fake worlds (0 = passed)
const char* MapIconsReady(int* need, int* have);  // the next map open's markers are ready (spares): nullptr, else why not (MapOpenSplit)
// the same for the map page the open shows (0 world, 1 local, -1 not known = the world list); *local: the local list's count was asked
// (MapIconAhead bit 2 with MapHiddenListLater on); MapIconAhead bit 4: up to 4 missing. usedByOpen: spares handed out since the open
// command began when a local list was built in it (they count as had on the local page)
const char* MapIconsReadyFor(int shown, int usedByOpen, int* need, int* have, bool* local);
bool MapHiddenListLaterPasses();   // MapHiddenListLater + 4 (L2) can act: bit 4, MapPopupSpread + 16, both natives' ids known (review revL2 S2-1)
uint64_t MapHiddenListOwedBuilt(); // L2: passed lists built before their clear so far ("owed")
uint64_t MapSpreadListsBuilt(int kind);          // GT: outermost map lists built so far: 0 world, 1 local (neither MapHiddenListLater's calm builds), 2 all
uint64_t MapSpreadSparesHanded();                // GT: MapIconAhead spares handed out so far
int MapIconsAhead();                             // GT: MapIconAhead spares held now or still to be made for this loading screen (CharPageAhead counts them)
int MapSpreadHiddenPage(const void* w);           // GT: 1 = w is on a widget switcher's page that is not the active one, 0 = not, -1 = not readable
void SetMapShownListParts(int on);               // MapShownListParts (mapicons): live
uint32_t MapIconAheadSettings();                 // self-test: the count MapIconAhead's spares are compared with, by the real rule
int MapShownPartsTestLogic();                    // self-test: MapShownListParts on fakes: 0, or the number of the first failed check
int MapColdTestLogic();                          // self-test: the three levers on fakes (0 = passed)
const char* MapIconAheadTestFind(const GameModule& game, uint8_t** create, uint8_t** take);  // self-test
int MapIconKeepMode(int raw);                     // the ini value -> internal mode (public: 0 / 21; lab bits, see map_spread.cpp)
bool MapIconKeepTestTick();                       // self-test: one round takes the name table
int MapIconKeepTestLogic();                       // self-test: keep / hand-out / drop on fakes (0 = passed)
int MapIconKeepPropCacheTest();                   // self-test (mapbuild13 L2): the property-offset cache on fake keys (0 = passed)
const char* MapIconKeepTestFind(const GameModule& game, uint8_t** rename, uint8_t** site, uint8_t** destructRet);  // self-test
const char* MapIconKeepTestSlateFind(const GameModule& game, int* gc, int* sync, int* rebuilt, int* destruct, int* wobj);  // self-test
uint8_t* MapIconKeepTestAddFind(const GameModule& game, uint8_t* createSite, int* canvasOff);  // self-test
void SetMapOnceQuiet(int mask);                   // lab maponce: bit 16's quiet readers (-1 = the built-in set)
void SetMapPopupSpreadMouseQuiet(int on);         // MapPopupSpreadMouseQuiet (mapspreadrace): 0 / 1, live (needs MapPopupSpread + 16)
void MapPopupSpreadFrameEnd(uint64_t frame);      // GT, NpcCreationPacing's frame end
void MapPopupSpreadPairing(bool begin);           // GT, NpcCreationPacing's FrameRun: its main pairing run begins / ended
void MapPopupSpreadPostTick();                    // GT, NpcCreationPacing's post-actor-tick end call
// MapOpenSplitIcons (mapzero 2026-12-15, S-051): a split open's kept icon lists wait for MapOpenSplit's replay. GT only.
void MapPopupSpreadCarryArm(const uint8_t* objArray);  // the open's push is held: this pairing run's end leaves the lists
MapIconCarry MapPopupSpreadCarryEnd(bool drop);        // the replay begins: kept work again (drop = none comes: let it go)
MapIconWork MapPopupSpreadWork();                      // every icon list built / reused so far
const char* MapPopupSpreadReaderName(int why);         // MapIconCarry::earlyWhy for the log
void LogMapPopupSpreadStats();
struct MapSpreadFound {
    int tableCounts[3];
    uint8_t* loop, *clear, *size, *hover, *copy, *rehash, *free, *thunkReturn, *filterTable, *iconTable;
    uint32_t peSlot;
    uint8_t* mapTable;       // {name, exec thunk} pairs of the map widget class
    bool mapAudited;         // the map widget's table is the audited one (only its icon natives are wrapped; mapshrink)
    bool wrapped[3][256];    // per table (map widget, icon filter, icon), per entry: gets a notification stub
    int codeSites, inlinePatches;   // code sites written at install (inline E9 entries + call sites; mapfix: 11 / 9)
    uint8_t* inlineAt[16];          // where the inline E9 patches go (none at UpdateOrCreateMapIcons' exec thunk: mapfix)
    uint8_t* iconsThunk;            // UpdateOrCreateMapIcons' exec thunk (from the native table)
};
const char* MapSpreadTestDiscover(const GameModule& game, MapSpreadFound* out);  // self-test: nullptr = every site found (no writes)
int MapSpreadTestLogic();                                                        // self-test: 0 = all checks passed
int MapSpreadCarryTestLogic();                                                   // self-test: MapOpenSplitIcons, 0 = all checks passed
int MapSpreadTestFinderRule(const GameModule& game);
bool MapSpreadTestHitFns(const GameModule& game, uint32_t rva[3]);  // self-test: the hover finder's helper and its three calls
void MapSpreadTestBegin(void (*built)(int entries));  // self-test seam for the pacing simulator: a fake map widget and its lists
void MapSpreadTestList(int entries);
void MapSpreadTestClear();
void MapSpreadTestReader(int id);
int MapSpreadTestPending();
void MapSpreadTestEnd();
// menus/gpu_menu_shot.cpp (GpuMenuShot, worker gpushot; public since 1.3.0, port130k): the menu backdrop made on the GPU
struct GpuMenuShotSites {
    uint8_t* copyTexture; void** copySlot; uint8_t* handler; uint8_t* createTexCall; uint8_t* createTex;
    uint8_t* transition; uint8_t* addBarrier; uint8_t* flush; uint8_t* residency; uint8_t* service;
    uint8_t* saveCallback; uint8_t* saveFunction; const char* leftoverWhy;  // leftover save bindings (nullptr why = handled)
};
const char* GpuMenuShotDiscover(const GameModule& game, GpuMenuShotSites* out);  // nullptr = all sites found (self-test too)
bool InstallGpuMenuShot();                                   // start-up (after SaveThumbnailAsync's and the resize hooks)
void SetGpuMenuShotSpare(int on);                            // live 0/1 once GpuMenuShot is installed (menushotspare)
bool GpuMenuShotViewBuildFound(const uint8_t* handler);         // the handler's FImageView construction (self-test too)
int GpuMenuShotSpareTestLogic();                             // self-test: rooting, liveness, hand-out and make rules on a fake GUObjectArray
// GpuMenuShotProbeAhead (mapbuild13, S-051 design L1): the back buffer's format learned ahead (game thread, every frame)
struct GpuMenuShotProbeAheadView {
    bool keyOn = false, installed = false;
    int mode = 0, setup = -1;          // GpuMenuShotMode(); gh54 setup: -1 not decided, 0 allowed, 1 not on this setup
    bool inTakeover = false, svcIdle = false, jobsIdle = false, formatKnown = false, wanted = false;
    double sinceLastMs = 0;            // since the last probe ahead
    bool playSeen = false;             // mapbuild13fix (review S2-1): the session's first loading screen has ended
};
const char* GpuMenuShotProbeAheadRule(const GpuMenuShotProbeAheadView& v);  // nullptr = probe now (self-tested)
void SetGpuMenuShotProbeAhead(int on);                       // live 0/1 (monitor thread)
// GpuMenuShotBuffersAhead (firstbuild 2026-12-17, S-051): the takeover's buffers made behind a loading screen (game thread, every frame)
struct GpuMenuShotBuffersAheadView {
    bool keyOn = false, installed = false, made = false, haveBuffers = false, loading = false, relief = false, inFlight = false;
    bool loadPeak = false;             // T5 fix: LoadPeakKeepsBack's episode now (relief = MemoryRelief / VramDemote only)
    bool laterScreen = false;          // a pair made ahead, and a later loading screen than the one that made it is up now
    double laterScreenMs = 0;          // review4 S3-7: how long that later screen has been up
    int mode = 0, setup = -1;          // GpuMenuShotMode(); gh54 setup: -1 not decided, 0 allowed, 1 not on this setup
    double sinceTryMs = 1e9;           // since the last probe or memory read of this key
    int format = -1, w = 0, h = 0;     // the back buffer as probed (-1 not seen)
    int vram = -1;                     // room for the pair + LoadPeakKeepsBack's margin: -1 not read, 0 no, 1 yes
};
struct GpuMenuShotBuffersCalmView {    // pauseopen: the pair made in a calm frame of play
    bool playing = false, tried = false, relief = false, loadPeak = false, layer = false, inFlight = false, vramRead = false;
    bool layerKnown = false;           // the loaded modules are read (or cannot be read ahead on this PC)
    double sinceLoadMs = -1;           // since the last loading screen ended (-1: none yet)
    bool setUp = false;                // the first-time set-up is there: only the pair is to be made
    int calm = 0, format = -1, w = 0, h = 0;
    double busyMs = 0, nowMs = -1;     // the last frames' largest work; this frame's so far (-1 not known)
    uint64_t freeBytes = 0, pairBytes = 0;
};
const char* GpuMenuShotBuffersCalmRule(const GpuMenuShotBuffersCalmView& v);  // nullptr = make it now
const char* GpuMenuShotBuffersAheadRule(const GpuMenuShotBuffersAheadView& v, int* act);  // act 0 none, 1 give back, 2 probe, 3 read memory, 4 make
void SetGpuMenuShotBuffersAhead(int on, bool relief, bool loadPeak, int marginMB);  // live (monitor thread); relief: MemoryRelief / VramDemote
void GpuMenuShotProbeAhead(void* viewport);                  // GT, every frame (menu_open_flash.cpp's ProcessScreenShots hook)
bool SaveThumbProbe(void* viewport, void* marker);           // saves/save_thumb.cpp: GetViewportScreenShot with a probe marker, no flush
void SetGpuMenuShot(int mode, bool hdrMenuBackground);       // live 0/1 (3 = the compare test; lab: 2)
int GpuMenuShotMode();
uint8_t* GpuMenuShotHandlerFn();
bool GpuMenuShotSkipResize(int32_t srcW, int32_t srcH, int32_t dstW, int32_t dstH, bool linear);  // image_resize.cpp
int GpuMenuShotPrepare(int32_t x0, int32_t y0, int32_t w, int32_t h, bool hdr, const char** why); // GT: job + 1, or 0
uint8_t* GpuMenuShotServiceFn();                // Altar's screenshot service (the engine delegate's listener)
const uint8_t* GpuMenuShotServiceDelegate();    // the engine delegate its code unbinds from (must be save_thumb's)
bool GpuMenuShotIsAdjustingExec(const uint8_t* exec);
// gh54 (GitHub issue #54): setups the takeover is not made on (self-tested rules). Layer rule: a reason, kGpuMenuShotLayerScan
// (a proxy DLL name outside the Windows system folder: its image is searched for OptiScaler's name) or nullptr.
extern const char* const kGpuMenuShotLayerScan;
const char* GpuMenuShotLayerRule(const wchar_t* moduleName, bool fromSystemFolder);
bool GpuMenuShotLayersDue(bool watched, bool have, uint64_t readAt, uint64_t lastLook, uint64_t now);  // the module list read ahead (self-tested)
bool GpuMenuShotLayersHold(bool watched, bool have, uint64_t readAt, uint64_t now);
void GpuMenuShotLayersAhead();   // monitor thread, each second
int GpuMenuShotLayersTest();     // self-test: failed checks as bits
int GpuMenuShotLayerSeen();  // game thread: 1 = a swap-chain layer (OptiScaler, a DXGI proxy ...) is loaded, 0 = none, -1 = not looked yet
bool GpuMenuShotReadLayers(const char** layer, char* detail, size_t detailSize);  // any thread, a few ms: reads the modules now; decides nothing here; false = not readable
const char* GpuMenuShotSetupRule(uint32_t vendorId, const char* layer);  // nullptr = the takeover may run
bool GpuMenuShotImageHolds(const uint8_t* base, size_t size, const char* text);  // a loaded module's image holds the text
// Leftover save-thumbnail bindings on the screenshot service (shot130q; the game's behaviour after a save made in a menu):
struct GpuMenuShotLeftoverView {
    bool callback, rawExec, holder, saveSystem; int32_t state; bool eventSlot, eventDone, handleOnEngine;
    int32_t resX, resY; float multiplier;
};
const char* GpuMenuShotLeftoverRule(const GpuMenuShotLeftoverView& v);  // nullptr = may be held out (self-test)
bool GpuMenuShotLeftover(const uint8_t* fn, uint8_t* holder, bool rawExec, const char** why);  // GT: may it be held out?
bool GpuMenuShotEventDone(const void* ev);                                   // the callback's own test (null = done)
bool GpuMenuShotHandleOnDelegate(const uint8_t* delegate, uint64_t handle);  // what the callback's Remove would find
struct GpuMenuShotHeld {                       // leftovers held out of one call (their raw delegate's function swapped)
    static constexpr int kMax = 16;
    int n = 0; uint8_t* inst[kMax] = {}; void* fn[kMax] = {};
};
bool GpuMenuShotHeldAdd(GpuMenuShotHeld& h, uint8_t* inst);   // false = full
void GpuMenuShotHeldSwap(GpuMenuShotHeld& h, bool hold);      // hold: function slots -> no-op; false: restored
void GpuMenuShotNoteLeftovers(int job, const GpuMenuShotHeld& h);  // GT: held out of the placeholder call
void GpuMenuShotBeginCapture(int job);         // GT: around the service delegate's call with an empty picture
int GpuMenuShotEndCapture();                    // -> textures made
uint32_t GpuMenuShotServiceArm(int job, uint64_t weak, int32_t adj, void* weakGet, int32_t w, int32_t h);  // -> generation
void GpuMenuShotSetHandlers(int job, const uint64_t* weak, const int32_t* adj, int n);  // GT: the checked backdrop handlers (fallback)
void GpuMenuShotServicePixels(uint32_t gen, const uint32_t* pixels, int32_t w, int32_t h);  // helper thread: the read-back picture (copied)
int GpuMenuShotDeliveryTest();                  // self-test: the service's picture on a made-up service; a bit per failed case
int GpuMenuShotUpScreenTest();                  // self-test (spareup2 review S3-4): the behind-the-screen upload pool decision; a bit per case
void GpuMenuShotGameThreadFrame();              // GT, every frame (menu_open_flash.cpp's ProcessScreenShots hook)
// menu_prebuild.cpp (MenuPrebuildLoad, S-051 P2): the player menu's Slate built behind a loading screen
struct GameModule;
const char* MenuPrebuildDiscover(const GameModule& game, uint8_t** take, uint8_t** priv, int* gcOff, uint8_t** getSub, uint8_t** getType);
bool InstallMenuPrebuildLoad(bool beforeGameCode, int mode, bool takeOwnedElsewhere);  // start-up (TakeWidget_Private's entry)
void SetMenuPrebuildLoad(int mode, int capMb);   // monitor thread, live once installed
bool MenuPrebuildOwnsTake();                     // installed: its TakeWidget_Private detour calls the lab's MenuHoldAfterTake
void MenuPrebuildFrameEnd();                     // GT, NpcCreationPacing's frame end
void LogMenuPrebuildStats();
void SetMenuOldHintDrop(int mode);                // MenuOldHintDrop (S-051): monitor thread, live once the detour above is installed
void LogMenuOldHintStats();
bool MenuOldHintFind(const GameModule& game);    // where a hint keeps its action and that action's own text (nothing patched)
int MenuOldHintTestSteps();                      // self-test: MenuOldHintDrop on a fake menu; 0 = all passed
void SetMenuUnusedPageDrop(int mode);             // MenuUnusedPageDrop (S-051): monitor thread, live once the detour above is installed
void LogMenuUnusedPageStats();
int MenuUnusedPageTestSteps();                   // self-test: MenuUnusedPageDrop on a fake menu; 0 = all passed
int MenuPrebuildTestSteps();                     // self-test: the loading-screen state machine with fakes; 0 = all passed
int MenuPrebuildGcOffset(uint8_t** getSub, uint8_t** getType);  // MyGCWidget offset + input getters from MenuPrebuildLoad's install; -1 if not installed
int MenuPrebuildShellTakeDepth();                // GT: > 0 inside the player menu's push take (MenuPageAhead's H3)
uint32_t MenuPrebuildSettingsEpoch();            // GT: pause / settings root takes seen (MenuPageAhead's H5)
void MenuPrebuildTestSettingsTake();             // self-test: as if the settings page was built once more
void* MenuPrebuildShellSeen();                   // GT: the player menu the game last built Slate for (alive), or nullptr
void MenuPrebuildTestShellSeen(void* shell);     // self-test: the answer (nullptr: the real one)
bool MenuPrebuildHoldsTree();                    // GT: a whole player-menu tree is held (MenuPageAhead makes no page then)
void MenuPrebuildServePageAhead(bool on);        // the TakeWidget_Private detour counts the two above (MenuPageAhead installed)
// menu_pageahead.cpp (MenuPageAhead, S-051 stage 2): spare player-menu pages made behind loading screens
const char* MenuPageAheadDiscover(const GameModule& game, uint8_t** create);
uint8_t* MenuPageAheadCreateAt();                // CreateInstanceInternal once its entry is detoured (else nullptr)
// menus/char_page_sites.cpp, char_page_ahead.h (CharPageAhead, S-051): the Character page and its skill rows made ahead
bool InstallCharPageAhead(bool beforeGameCode, const uint8_t* create);  // start-up only (create: CreateInstanceInternal, hooked), after MenuPageAhead's install and HdrMenuRows'
void SetCharPageAhead(int mode);                 // monitor thread, live once installed
void* CharPageRow(void* cls, void* outer);       // GT: a script spawns an object: a ready skill row, or nullptr = the game makes it
uint8_t* SpawnObjectCallSite(uint8_t** target);  // hdr_menu.cpp: SpawnObject's call in its exec function, and the game's function behind it
uint8_t* SpawnObjectBehind(uint8_t* target);     // what that call reaches behind CharPageAhead's stub (else target)
bool CharPageInstalled();                        // InstallCharPageAhead went through: without it the key stays off live too
int CharPageLiveSwitchTest(int mode);            // self-test: MenuPageAhead's hook there, the key switched on live: the mode it then has
bool SpawnObjectKnown();
void* SpawnObjectPlain(void* cls, void* outer);  // the game's SpawnObject, past our own redirect
int WidgetInitializeSlot();                      // UUserWidget::Initialize's offset in the function table (0 = not found)
int WidgetInitializeFind(const GameModule& game, const uint8_t* create);  // self-test: on the mapped exe
uint8_t* SettingsCommandCall(const GameModule& game);  // self-test: the settings setter's call that runs a command
bool InstallSettingsCount(bool beforeGameCode);  // that call alone, for MapIconAhead without CharPageAhead (start-up only; safe to call twice)
bool SettingsChangeCounted();                    // that call is ours
uint32_t SettingsChangeCount();                  // settings run so far that a waiting page could be out of date for
bool SettingsCommandMatters(const wchar_t* text, int len);  // the rule (remembers each setting's last value)
uint32_t SettingsMarkerChangeCount();            // those of them that a spare map marker could be out of date for (MapIconAhead)
bool SettingsCommandMattersToMarker(const wchar_t* text, int len);  // its rule: no memory, asked only of a setting that counts
void SettingsCommandTestReset();
void CharPageSitesTestFakes(void* (*spawn)(void*, void*), void* (*run)(void*, const void*, void*, uint8_t));  // self-test: behind the two calls
int CharPageAheadTestSteps();                    // self-test: 0 = all checks passed
// menus/tab_page_sites.cpp, tab_page_ahead.h (TabPageAhead, S-051): the Magic or Inventory page made between the press and the page change
struct TabPageSites {  // read and called, never patched
    using RemoveFn = void (*)(void* array, int index, int count, bool shrink);         // TArray<FInputKeyBinding>::RemoveAt
    using BindFn = void (*)(const void* cls, void* inputComponent, void* object);       // UInputDelegateBinding::BindInputDelegates
    int keys = 0;  // UInputComponent::KeyBindings; 0 = not found
    RemoveFn removeAt = nullptr;
    BindFn bind = nullptr;
};
bool TabPageFindSites(const GameModule& game, TabPageSites* out);  // false = not found (all 0)
void SetTabPageAhead(int mode);                  // monitor thread, live once MenuPageAhead's detour is installed
int TabPageAheadTestSteps();                     // self-test: 0 = all checks passed
int TabPagePartsTestSteps();                     // self-test: its key hints, item rows and the figure's frame; 0 = all checks passed
bool TabPageFigureMayWait();                     // GT: this frame goes from Character to Inventory or back in the open menu (menu_figure.cpp)
void SetTabPageSlateAhead(int value);            // lab key TabPageSlateAhead (tab_page_slate.h): monitor thread, live; a public build takes every value as 0
int TabPageSlateTestSteps();                     // self-test: its rules around the two-set Slate code; 0 = all passed
void SetContainerSlateAhead(int value, int parts);  // lab key ContainerSlateAhead (container_ahead.h): monitor thread, live; a public build takes every value as 0
int ContainerAheadTestSteps();                   // self-test: the container menu's parts made after a close, with fakes; 0 = all passed
int TabPageLiveSwitchTest(int mode, bool installed);  // self-test: the value in effect after a live switch
bool InstallMenuPageAhead(bool beforeGameCode, bool takeHooked, int mode);  // start-up (CreateInstanceInternal's entry)
void SetMenuPageAhead(int mode, int capMb, int idle, int tabs, int slate);  // monitor thread, live once installed
void SetMenuPrebuildMap(int on);
bool MenuPrebuildMapAllowed();  // MenuPrebuildMap in effect (always false in the public build; self-test)                 // lab MenuPrebuildMap (mapshell): the map page allowed for MenuPrebuildLoad
void SetMenuHintAhead(int mode);                  // MenuHintAhead (S-051): monitor thread, live once MenuPageAhead's detour is installed
int MenuHintAheadTestSteps();                    // self-test: MenuHintAhead's schedule and hand-out with fakes; 0 = all passed
void SetMapPageAhead(int mode, int idle, int slate);  // MapPageAhead (S-051 2b) + MapPageSlateAhead (P2): monitor thread, live once installed
const char* MapPageSlateDiscover(const GameModule& game, uint8_t** tail, int* sync, int* rebuilt, int* release, int* wobj);  // self-test
int MapPageSlateMyOff(const GameModule& game, int gc);  // self-test: UWidget::MyWidget from GetCachedWidget (-1: not confirmed)
int MapPageSlateTestSteps();                     // self-test: MapPageSlateAhead's selection, held calls, replay order, release; 0 = all passed
int MapPageAheadTestSteps();                     // self-test: bind hold, fresh image, idle rule, map hand-out with fakes; 0 = all passed
// the held spare map page while the session had no map opening yet (else nullptr), its local player and world (MapIconAhead's first spares)
void* MapPageAheadFirstSpare(void** lp, void** world);
bool MapOpenSplitMapStock(const void* questPage, void* fnameFind);  // GT: the map pages, their maps and marker classes are the game's own
uint64_t MenuPageAheadEndUs();                   // GT: what the newest MenuPageAheadFrameEnd took (a spare page made there)
void MenuPageAheadFrameEnd();                    // GT, NpcCreationPacing's frame end (the start of the next frame, before the world ticks)
uint64_t MenuPageAheadFrameEdge();               // GT (returns the us of a build it made, else 0), MaxTickRateHook before the cap's wait: the frame's picture is handed over; idle builds run here
void LogMenuPageAheadStats();
// settings_pages.cpp (SettingsPagesSpread, S-051 / S-071): needs NpcCreationPacing's frame end
struct SettingsPagesInfo {
    uint8_t *activated, *focus, *next, *prev, *setRow, *instance, *value, *setter, *getCommand, *free, *apply;
    uint8_t *listen, *revert;  // the key lists' two; nullptr = not found: only those lists stay the game's way
    uint32_t savedOff;
    uint8_t* clearChildren;    // a closing page's; nullptr, or gcOff (UWidget::MyGCWidget) 0: closing the menu stays the game's way
    uint32_t gcOff;
};
const char* SettingsPagesDiscover(const GameModule& game, SettingsPagesInfo* out);  // nullptr, or what was not found
bool InstallSettingsPages(bool beforeGameCode);  // start-up only: five entry detours, two more for the key lists
void SetSettingsPages(int mode);                 // monitor thread, live once installed: 0 off, 1 on (lab 2 compare)
uint64_t SettingsPagesFrameEdge();               // GT, MaxTickRateHook before the cap's wait; returns the us it worked
void LogSettingsPagesStats();
int SettingsPagesHeld();                         // GT: rows of closed pages not let go yet
bool SettingsPagesFits(int64_t work, int64_t spent, double period, double est, bool heavy);  // the time rule of rows made ahead
struct SettingsPagesTest {  // self-test: the engine's part, faked
    void *activated, *next, *prev, *setter, *getCommand, *free, *value, *instance, *fname, *processEvent, *focus, *apply, *listen, *revert;
    bool (*live)(void* obj);
    int32_t (*serial)(void* obj);  // another number = another object at the same address
    uint64_t (*now)();
    int64_t (*work)();
    double (*period)();
    void* clearChildren;    // with gcOff; none: closing is the game's
    uint32_t gcOff;
    bool (*loading)();
    bool (*mouse)();        // a mouse button is down
};
struct SettingsPagesCounts {
    int tracked, ahead, click, after, refilled, gameWays, held, finishes;
};
void SettingsPagesTestSetup(const SettingsPagesTest* t);  // nullptr = back to the real ones, state cleared
void SettingsPagesTestActivate(void* panel);
bool SettingsPagesTestNav(bool next, void* panel, int32_t* out, bool fromFocus);
bool SettingsPagesTestSetter(const void* pair, bool force);
void SettingsPagesTestApply(void* row, float value, bool init);
void SettingsPagesTestListen(void* subsystem, void* row);
void SettingsPagesTestRevert(void* row);
void SettingsPagesTestClearChildren(void* page);
bool SettingsPagesTestSame(const wchar_t* a, const wchar_t* b);
void SettingsPagesTestCounts(SettingsPagesCounts* c);
// quality_custom.cpp (QualityCustomFix, S-051 / S-071): the call of ApplyNewValue in SetSettingRow
const char* QualityCustomDiscover(const GameModule& game, uint8_t** call, uint8_t** apply);  // nullptr, or why not
float QualityCustomValue(const void* row, float value);        // the number a row being made hands to ApplyNewValue
uint8_t* QualityCustomBehind(const uint8_t* target);           // our stub in that call: the game's ApplyNewValue; any other address: nullptr
bool InstallQualityCustomFix(bool beforeGameCode);             // start-up only; before or after SettingsPagesSpread
void SetQualityCustomFix(bool on);                             // monitor thread, live once installed
void QualityCustomTestReset();                                 // self-test: the game's call back, state cleared
// slate_close.cpp (SlateCloseFast, S-051): needs NpcCreationPacing's frame end
struct SlateCloseInfo {
    uint8_t *removeAll, *swap, *shrink, *removeObject, *objShrink, *destroy;
    uint8_t **app, **referencer;
};
int SlateCloseDiscover(const GameModule& game, SlateCloseInfo* out);  // the parts found: 1 the two panel lists, 2 the object list, 4 the drawing data
bool InstallSlateCloseFast(bool beforeGameCode);                     // start-up only: up to three entry detours, each part on its own
void SetSlateCloseFast(int mode, int parts);                         // monitor thread, live once installed: 0 off, 1 on (lab 2 compare)
uint64_t SlateCloseFrameEdge();                                      // GT, MaxTickRateHook before the cap's wait; returns the us it worked
void LogSlateCloseStats();
struct SlateCloseTest {  // self-test: the engine's part, faked
    uint8_t **app, **referencer;
    void *removeAll, *swap, *shrink, *removeObject, *objShrink, *destroy;
    const int32_t* freeze;  // 1 = a loading screen
    const int64_t* work;
};
struct SlateCloseCounts {
    int byPosition, byGame, objects, waiting, differ;
};
void SlateCloseTestSetup(const SlateCloseTest* t);  // nullptr = back to the real ones, hooks taken out, state cleared
int32_t SlateCloseTestRemoveAll(void* list, const void* obj);
void SlateCloseTestRemoveObject(uint8_t* obj);
void SlateCloseTestDestroy(void* renderer, void* data);
void SlateCloseTestCounts(SlateCloseCounts* c);
int MenuPageAheadTestSteps();                    // self-test: the schedule and the hand-out rules with fakes; 0 = all passed
// menu_gpu_warm.cpp (MenuGpuWarm, S-108): the card kept busy while a player menu closes (needs MenuOpenFlashFix's hooks)
constexpr int kMenuGpuWarmSignals = 6;          // close signals: player menu, pause menu, legacy CloseMenu (lab stamp), close press,
                                                 // container exit, book close
struct GameModule;
bool MenuGpuWarmDiscover(const GameModule& game, uint8_t** closeAto, uint8_t** closePause, uint8_t** legacyClose);
bool InstallMenuGpuWarm(bool beforeGameCode, bool perFrameHook);  // start-up (two function entries -> counting stubs)
void SetMenuGpuWarm(int mode, int signalMask);  // monitor thread, live: 0 off, 1 whole menu (rests), 2 (lab) close signal, 3 close press
void MenuGpuWarmMenuOpened();                   // GT: RequestCapture (a player menu with the preview box opened)
void MenuGpuWarmGameThreadFrame();              // GT, every frame, after the frame's scene was sent
void LogMenuGpuWarmStats();
size_t MenuGpuWarmTestBuildStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* moved, size_t movedLen, const void* resume);
bool MenuGpuWarmTestPatch(uint8_t* fn, size_t patchLen, const uint8_t* moved, size_t movedLen, const void* resume,
                          volatile uint64_t* counter, uint8_t* stubMem);
void MenuGpuWarmTestSetup(void* fakeCvar);      // self-test: a fake IConsoleVariable, the state machine reset
void MenuGpuWarmTestStep(int64_t nowUs, int state, int named, const uint64_t* sig, uint64_t input, uint32_t boxOpens, float gpuMs,
                         int key, uint32_t mask);
// self-test: fn != null patches fn's 7-byte entry with the input stub (close name closeName) and returns the stub's size;
// fn == null reads the stub's press and input counters
size_t MenuGpuWarmTestPressPatch(uint8_t* fn, uint8_t* stubMem, uint64_t closeName, uint64_t* press, uint64_t* input);
uint8_t* MenuGpuWarmTestFindActionEvent(const GameModule& game);
void MenuGpuWarmTestFindHandlers(const GameModule& game, uint8_t** exitH, uint8_t** bookH);
uint64_t MenuGpuWarmTestRests();
bool MenuGpuWarmTestWarm();
void MenuGpuWarmTestCounts(uint64_t* closes, uint64_t* warmed, uint64_t* gated, uint64_t* aborted, uint64_t* leftAlone);
void MenuGpuWarmTestReset();
bool GpuMenuShotSkipping();                     // GT: inside the service call with a placeholder (menu_hdr_background.cpp)
void* GpuMenuShotMarker(int job);
void* GpuMenuShotProbeMarker();
bool GpuMenuShotIsMarker(const void* outData);
void GpuMenuShotRenderThread(void** ctx, void* cmdList);
bool GpuMenuShotVerify(int job, const uint32_t* ref, int32_t w, int32_t h);
void GpuMenuShotTaken(int job, uint64_t gtTicks);
void GpuMenuShotDeclined(const char* why);
void LogGpuMenuShotStats();
int GpuMenuShotTestSetupSteps();  // self-test: each step of the first-time set-up fails once (a fake device); 0 = passed
void GpuMenuShotTestReference(const uint32_t* r10, int32_t w, int32_t h, const uint32_t* lut, uint32_t* out);  // self-test (lut: 3072 + 256 entries)
size_t GpuMenuShotShaderSize();
const unsigned char* GpuMenuShotShaderBlob(size_t* size);  // self-test: the compiled compute shader (DXBC with its root signature)
struct SaveThumbRhi {
    void* readbackCtor; void* readbackVtable; void* executeAndReset; void* initContexts; void** rhiGlobal; bool hdrRoute;
    void* engineFree;  // FMemory::Free (any thread)
};
bool SaveThumbInternals(SaveThumbRhi* out);  // saves/save_thumb.cpp: its render-thread helpers, once installed (GpuMenuShot)
// npcs/repath_parallel.cpp (RepathParallel): a TickActor's queued re-searches' A* on helper threads, served on identical inputs
bool InstallRepathParallel(bool beforeGameCode, int key, int minQueued, int threads, bool helpersAllowed, bool labProbe,
                           int earlyKey, int deferKey);  // start-up only; earlyKey = RepathEarly, deferKey = RepathDefer
void SetRepathEarly(int key);                                          // monitor thread, each second (live once installed)
void SetRepathDefer(int key, int graceUs, int maxFrames, int toleranceUu);  // monitor thread, each second (live once installed)
int RepathDeferTestDiscover(const GameModule& game, uint32_t* rva, const char** why);  // self-test: 1 = found (ResizeGrow's RVA)
int RepathDeferTestKey(int which);     // self-test: the tolerant key (1 = as expected)
int RepathDeferTestQueue(int which);   // self-test: a request taken out of / put back into a fake RepathRequests (1 = as expected)
int RepathDeferTestResume(int which);  // self-test: the deferred batch at later TickActors on fakes (1 = as expected)
int RepathDeferTestHandBack(int which);  // self-test: S-067 hand-back to RepathParallel and the offered-path cover (1 = as expected)
int RepathDeferTestBurst(int which);     // self-test: S-067 five-search burst through DeferStart's grace / hand-back / take-out (1 = as expected)
int RepathDeferTestBeside();         // self-test: S-067 TickHook path: RepathParallel's batch beside an offer-only deferred batch (1 = as expected)
void SetRepathParallel(int mode, int minQueued, bool helpersAllowed);  // monitor thread, each second (live once installed)
void LogRepathParallelStats();                                         // stats interval (no line when nothing ran)
int RepathParallelTestDiscover(const GameModule& game, uint32_t* rvas, const char** why);  // self-test: 1 = found (21 RVAs)
bool RepathParallelTestKey();    // self-test: the input key on fake queries
bool RepathParallelTestHooks();  // self-test: the nav-edit counter and the link recorder with fake originals
int RepathParallelTestLinkServe(int which);  // self-test: serve / decline of a search that asked custom links (1 = as expected)
int RepathEarlyTestDiscover(const GameModule& game, uint32_t* rvas, const char** why);  // self-test: 1 = found (5 RVAs)
bool RepathEarlyTestCopies();         // self-test: the early filter / link filter copies (abort, drop, keys)
int RepathEarlyTestServe(int which);  // self-test: serve / decline of an early search (1 = as expected)
int RepathEarlyTestFence(int which);  // self-test: a navmesh writer's fence on an early batch (1 = as expected)
int RepathEarlyTestTick(int which);     // self-test: TickActor stops what it cannot serve before it waits (1 = as expected)
int RepathEarlyTestCovers(int which);   // self-test: EarlyCovers (1 = as expected)
int RepathEarlyTestWriters(int which);  // self-test: ReplaceAreaInTileBounds counter, a writer at the publish (1 = as expected)
// render/lumen_cards_narrow.cpp (LumenCardsNarrow): the Lumen mapping upload sends only the instances whose group changed (identical)
struct LumenCardsOffsets { uint32_t list, groupList, groupsData, bits, bitsNum, sceneData, primNumInst, primOffset, primGroupsNum, primIndices; };
bool LumenMeshCardsDiscover(const GameModule& game, uint8_t** call, uint8_t** fn, LumenCardsOffsets* o, const char** why);  // also the lab probe's
bool InstallLumenCardsNarrow(bool beforeGameCode, int key);  // start-up only (key != 0), then live
void SetLumenCardsNarrow(int value);                         // monitor thread, each second (live once installed)
void LogLumenCardsNarrowStats();                             // stats interval (no line when nothing ran)
int LumenNarrowTestDiscover(const GameModule& game, uint32_t* rvas, uint32_t* offs);  // self-test: 1 = found (no writes)
int LumenNarrowTestMismatch(const GameModule& game);  // self-test: on a private copy; 0 = passed
int LumenNarrowTestStub();                            // self-test: the stub executed; 0 = passed
int LumenNarrowTestLogic();                           // self-test: the decision with fakes; 0 = passed
int LumenNarrowTestUnwind(const GameModule& game);    // self-test: the stubs' unwind data, walked; 0 = passed
int LumenNarrowTestResetSite(const GameModule& game, uint32_t* foundRva);  // self-test: the lists' reset, refusal and patch on a copy; 0 = passed
// An observer called at the lists' reset (render thread, before they are emptied), through LumenCardsNarrow's reset patch, or a
// reset-only patch when that fix is not installed (start-up only). False (with why) = no reset hook.
bool LumenListsResetObserve(void (*observer)(const void* lumenSceneData), const char** why);
// render/lumen_scan_cull.cpp (LumenScanCull, lumenscan; public since 1.4.0): Lumen's CPU primitive scan reads only the blocks of groups that can emit a request
struct LumenScanBlock {   // one per 64 group indices (36 bytes): what the block's last scan saw
    float lo[3], hi[3];   // box over its candidates (MeshCardsIndex -1, valid mesh cards)
    float maxExt;         // the largest GetExtent().GetMax() of its near candidates (not far field)
    float maxExtFar;      // ... of its far-field candidates
    uint8_t flags;        // 1 empty, 2 emissive, 4 cards, 8 merged, 16 far-field candidates, 32 bad box, 64 added, 128 near candidates
    uint8_t pad[3];
};
bool InstallLumenScanCull(bool beforeGameCode, int key);  // start-up only (key != 0), then live 0 / 1 / 2
void SetLumenScanCull(int value);                         // monitor thread (live once installed)
void LogLumenScanCullStats(bool detailed);               // per stats interval (no line when nothing ran); lab: detailed = every 10 s (LumenScanCullStats=1)
LumenScanBlock* LumenScanBlocks(int32_t* count);          // the summaries (for a later GPU-side use)
void LumenScanCullTask(void* task);                       // the hooks (the self-test calls them directly)
void LumenScanCullPrep(void* lumenSceneData);
void LumenScanCullPost();
void LumenScanCullListsReset(const void* lumenSceneData);
int LumenScanCullTestDiscover(const GameModule& game, uint32_t rva[4], uint32_t* pgOff, uint32_t* viewSpecOff);  // self-test: 1 = found (no writes)
bool LumenScanCullTestInit(void* body, uint32_t pgOff, uint32_t listOff, uint32_t viewSpecOff);  // self-test: state with the given body, no patch
void LumenScanCullTestLegacyGap(bool on);  // self-test: the first version's mode handling (review finding 1)
void LumenScanCullTestMode(int mode);
void LumenScanCullTestCounts(uint64_t* scanned, uint64_t* skipped, uint64_t* verified, uint64_t* mismatches);
void LumenScanCullTestDone();
uint8_t* LumenScanCullTestStub(const void* prep, const void* original, const void* post);
void LumenScanCullTestFreeStub(uint8_t* mem);
// render/buffer_floor.cpp (InstanceBufferFloor; lab also SceneBufferFloorMiB): the GPU scene instance buffer at 192 MiB at its first large need
bool InstallBufferFloor(bool beforeGameCode, int instanceKey, bool gpuSceneKeep, const wchar_t* iniPath);  // start-up only
uint32_t BufferFloorGrow(int kind, uint32_t use, uint32_t need);        // GpuSceneKeep: the size a growth gets
bool BufferFloorHold(int kind, uint32_t need, uint32_t capacity);       // GpuSceneKeep: keep the capacity at this need
struct BufferFloorChoice { bool on; uint32_t instanceSlots; uint64_t sceneBytes; const char* why; };
BufferFloorChoice BufferFloorChoose(double budgetMB, double usedMB, int instanceKey, int sceneKey);  // the gate and the tiers
void BufferFloorTestKeys(int instanceKey, int sceneKey, double budgetMB, double usedMB);             // self-test: keys and a fake budget
void BufferFloorTestVram(double budgetMB, double usedMB);                                           // self-test: a later fake sample
void BodySpreadFrame();                                 // GT, every frame start (NpcCreationPacing's cap hook)
void BodySpreadPostTick();                              // GT, every post-actor tick (NpcCreationPacing)
int BodySpreadTestDiscover(const GameModule& game, uint32_t* arr, uint32_t* handle, uint32_t* weak);  // self-test: 1 = found
int BodySpreadTestLogic();                                                                           // self-test: 0 = passed
bool PhysicsDestroyBatchTestSites(const GameModule& game);  // self-test
const char* PhysicsDestroyBatchTestRun(int mode, int n, int gcNum, int cuNum);  // self-test: the wrapper with fakes
const char* PhysicsDestroyBatchTestConcurrent(int callers, int rounds, int n);    // self-test: concurrent solvers
const char* PhysicsDestroyBatchTestPaths();  // self-test: inline paths, no helper, sleeping helper, stall guard
// ---- npc_bodies.cpp (NpcBodiesOneLock): a character's physics bodies and constraints under one hold of the scene lock ----
bool InstallNpcBodiesOneLock(bool beforeGameCode);  // start-up only (one call redirected)
void SetNpcBodiesOneLock(int mode);                 // live once installed: 0 off, 1 on
void LogNpcBodiesOneLockStats();
void NpcBodiesTestSetup(void* fakeIpa, uint32_t solverOff, uint32_t lockOff);  // self-test
void* NpcBodiesTestHook();
bool NpcBodiesTestFind(void** site, void** fn, uint32_t* solverOff, uint32_t* lockOff);
// ---- rig_setup.cpp (RigVmHashMemo, RigLogicMapCache): identical shortcuts in an NPC's Control Rig set-up ----
bool InstallRigSetup(bool beforeGameCode);  // start-up only
void SetRigSetup(int vmHashMemo, int mapCache);  // live once installed: 0 off, 1 on, 2 verify
void LogRigSetupStats();
uint8_t* RigSetupTestSites(int which);  // self-test: 0 = ComputeVMHash
struct RigSetupTestFns {
    void *vmOrig, *staticClass, *memoryHash, *fnameCtor, *nameHash, *resizeTo, *grow32, *grow16, *empty16, *free;
    void* mapOrig[4];  // joints, controls, morph targets, mask multipliers
};
void RigSetupTestSetup(const RigSetupTestFns& f);  // also clears both caches
void* RigSetupTestNameHook();                      // the FName capture hook the fake map functions call
uint32_t RigSetupTestVm(const void* vm);
void RigSetupTestMap(int kind, void* data, void* hierarchy);
void RigSetupTestCounts(uint64_t* out);  // 23 counters, see rig_setup.cpp
int RigSetupTestReaderClasses(int state);  // reader classes in a state (1 usable, 0 unchecked, -1 refused)
bool RigSetupTestUnwrapShape(const uint8_t* fn);  // the IDNAReader::Unwrap code-shape check
// ---- render/df_atlas_keep.cpp (DfAtlasKeep, dfatlas 2026-11-26; S-001): the distance-field brick atlas is not re-created smaller ----
struct DfAtlasSites {
    const uint8_t* fn = nullptr;               // FDistanceFieldSceneData::ResizeBrickAtlasIfNeeded
    const uint8_t* registerTexture = nullptr;  // FRDGBuilder::RegisterExternalTexture (the function's own no-resize call)
    const void* xyCvar = nullptr;              // the globals it reads (cvar data pointers, the block size)
    const void* blockBricks = nullptr;
    const void* maxZCvar = nullptr;
    const void* everyCvar = nullptr;
};
bool DfAtlasKeepFind(const GameModule& game, DfAtlasSites* out);  // by byte pattern; false = not found once / a check failed
bool InstallDfAtlasKeep(bool beforeGameCode);  // entry detour (aligned 5-byte jump); start-up
void SetDfAtlasKeep(int mode);                 // live once installed: 1 keep, 0 / 2 the game's way (re-creations logged)
void LogDfAtlasKeepStats();
// render/df_scene_keep.cpp (DfObjectBufferKeep, DfMappingReserve, DfAddSpread; S-087): the distance-field scene's capacity and adds
bool InstallDfSceneKeep(bool beforeGameCode, int bufKey, int mapKey, int spreadKey, int budget, int nearM);  // start-up only
void SetDfSceneKeep(int bufKey, int mapKey, int spreadKey, int budget, int nearM);  // monitor thread (live once installed)
void LogDfSceneKeepStats();                                                         // stats interval (nothing when nothing happened)
void DfAddSpreadDfobHook(void* dfs, void* graph, void* queue, void* scene, void* assetAdds, void* assetRemoves);  // the hooks (self-test)
void DfAddSpreadAddHook(bool add, void* scene, void* prim, void* xforms, void* indices, void* assetAdds, void* assetRemoves);
struct DfSceneKeepTestFakes {
    void* dfob; void* ppu; void* emplace; void* resize; void* resizeAlloc; void* loading;
    void* camPos;          // bool (*)(void* scene, double*, double*, double*); null = the render-thread camera read
    void* rendererSlot;    // the slot the call's stub writes (the scene renderer), for the camera read
    uint32_t setOff, idxOff, proxyOff, radiusOff, mapOff, elemSize, sceneOff, viewsOff, locOff, originOff;
    int bufKey, mapKey, spreadKey, budget, nearM;
    double settleMs;
};
bool DfSceneKeepTestDiscover(const GameModule& game, uint32_t rva[9], uint32_t off[12]);
void DfSceneKeepTestSetup(const DfSceneKeepTestFakes& t);
void DfSceneKeepTestKeys(int bufKey, int mapKey, int spreadKey);
void* DfSceneKeepTestResize(int site, void* graph, void* ext, uint32_t bytes, const wchar_t* name);
bool DfSceneKeepTestCamera(void* scene, double* x, double* y, double* z);
void DfSceneKeepTestCounts(uint64_t c[8]);  // spread updates, held, through after 3, over 1024, most holds, near kept, older over budget, reserves
int32_t DfAtlasGameZ(int32_t maxSize, int32_t blockBricks, int32_t xy, int32_t maxZ);  // the game's atlas depth in bricks (self-test)
bool DfAtlasKeepDecide(int32_t gameZ, int32_t curZ, int32_t dimX, int32_t dimY, int32_t xy, int32_t maxZ, int32_t descX,
                       int32_t descY, int32_t descDepth, int32_t everyFrame);  // true = keep the atlas (self-test)
int DfAtlasKeepTestLogic();  // self-test: the hook with fakes; 0 = pass
// ---- rt_scene_keep.cpp (RtSceneBufferKeep): the ray tracing scene's TLAS buffer is not re-created smaller ----
bool FindRtSceneKeep();
bool InstallRtSceneKeep(bool beforeGameCode);  // start-up only
void SetRtSceneKeep(int mode);                 // live once installed: 1 keep, 0/2 the game's way
void LogRtSceneKeepStats();
bool RtSceneLogCreate(int site, uint32_t size, uint32_t was, uint64_t us);  // whether a buffer creation gets a log line (0 = TLAS)
uint32_t RtSceneGrowSize(uint32_t need, uint32_t last, uint32_t peak, int loading);  // RtSceneBufferGrowToPeak: the TLAS buffer size to make (loading 1 / 0 / -1 unknown)
void SetRtSceneGrowPeak(bool on);
// self-test only: one SceneBuffer creation through the hook with a fake RHI (loading forced to `loading`); returns the size the
// fake create was given and copies the desc it saw into seen[3] (size, stride, usage); -1 not installed
int64_t RtSceneTestGrowCreate(uint32_t size, uint32_t stride, uint32_t usage, int loading, uint32_t* seen);
void RtSceneTestGrowReset();  // self-test only: forget the session's peak / last sizes
// ---- memory/load_peak_keeps.cpp (LoadPeakKeepsBack, and the loading-screen state both S-001 keys read) ----
void LoadingStateFrame(bool travelPending);  // game thread, once per frame (NpcCreationPacing's frame hook)
int LoadingStateOf(int32_t named, int32_t mode, bool travel, bool known);  // 1 loading screen, 0 not, -1 unknown (self-test)
bool MenuFreezeOf(int32_t named, int32_t mode, int loading);  // a menu, the map or a dialogue holds the game (self-test)
bool MenuFreezeNow();  // any thread: ... in the last game-thread frame; false also when not known (not wanted, no frame hook)
uint32_t LoadingScreenCount();  // any thread: how many loading screens have come up while the state was read
int LoadingScreenNow();  // any thread: the last game-thread frame was a loading screen 1 / 0; -1 unknown (not wanted, no frame hook)
uint64_t LoadingScreenSince();  // spareup2, any thread: QPC of the game-thread frame the loading state turned 1; 0 = not 1 now
void SetLoadingStateWanted(bool on);  // monitor thread: a reader key is on (else the frame hook reads nothing)
bool LoadPeakKeepsTick(bool on, int marginMB);  // monitor thread: true = our video-memory keeps back now
bool LoadPeakKeepsDecide(bool on, int loading, uint64_t usedNow, uint64_t peakRecent, uint64_t budget, uint64_t marginMB);  // MB (self-test)
// LoadPeakUploadPoolsStay (S-115): what the game thread saw of the loading screen, and the upload pools' own decision
struct LoadScreenFacts {
    uint32_t screen = 0;        // counts the loading screens seen with the key on
    uint32_t frames = 0;        // game-thread frames ended in this one
    bool loading = false;       // it is up
    bool travelSeen = false;    // a travel to another world was pending in one of its frames
    bool travelNow = false;     // ... in the last one
    bool worldChanged = false;  // the play world is another one than at its start
    uint32_t sinceChange = 0;   // frames ended since that change
    bool fading = false;        // the fade to the game has started (or can't be seen)
};
enum class LoadPeakUploadVerdict { Undecided, Today, CalledOff, Small, Keep, HandBack, Late };
struct LoadPeakUploadState {
    uint32_t screen = 0;
    LoadPeakUploadVerdict verdict = LoadPeakUploadVerdict::Undecided;
    bool back = false;          // Today: handed back in this screen
    bool missed = false;        // Keep: video memory was short, but the travel ended first
};
struct LoadPeakUploadLook {
    int key = 0;
    bool on = false;            // LoadPeakKeepsBack
    bool today = false;         // LoadPeakKeepsBack's answer at this look
    LoadScreenFacts facts;
    uint32_t sinceMs = 0;       // since the screen's first frame ended
    uint64_t used = 0, budget = 0, reserve = 0, late = 0;  // MB; budget 0 = unknown
};
bool LoadPeakUploadStep(const LoadPeakUploadLook& in, LoadPeakUploadState* st);  // the decision alone (self-test); true = hand back
bool LoadPeakUploadHandBack(int key, bool on, int marginMB, int reserveMB, int lateMB, bool today);  // monitor thread, after LoadPeakKeepsTick
void LoadPeakUploadWait(uint32_t ms);                      // monitor thread: the wait between two ticks (both keys off: one Sleep)
void LoadPeakTestNear(bool near_, int lookLoading);         // self-test: the last tick was near the budget; the loading state it saw
void LoadPeakUploadTestVram(bool on, uint64_t usedMB);     // self-test: the video memory the looks in between see
void LoadPeakUploadTestLook(uint64_t budgetMB, uint64_t peakMB, uint64_t usedMB = 0);  // self-test: the last tick's figures
bool GameVramNow(uint64_t* used);                          // memory_monitor.cpp, monitor thread: asked now (bytes); false = no adapter yet
LoadScreenFacts LoadScreenFactsNow();                      // any thread
void LoadScreenTestWorld(bool on, const void* world, uint32_t fades = 0);  // self-test: the play world and fade calls the frame hook sees
uint64_t LoadPeakBudgetFloor(uint64_t windowMin, uint64_t sessionMax);  // MB: the budget the decision uses (self-test)
// LoadPeakHandBackInScreen: has the fade to the game begun in the loading state that is on now?
struct LoadScreenFade {
    bool in = false, travel = false, fading = false;
    uint32_t fades = 0;  // the fade-to-game calls when this screen began
};
bool LoadScreenFadeStep(int loading, bool travel, bool hooked, uint32_t fades, LoadScreenFade* st);  // game thread, one frame (self-test)
bool LoadPeakFadeTight(uint64_t usedMB, uint64_t budgetMB);  // no room at the fade: the hand-back goes on (self-test)
void SetLoadPeakHandBackInScreen(int value);  // monitor thread, live
bool LoadPeakEarlyHandBack();  // RHI thread: UploadMemoryKeep still keeps, but its pools go back in this frame (LoadPeakHandBackInScreen's start)
bool LoadPeakHandBackNow();  // RHI thread (UploadMemoryKeep's clean-up): the keep's hand-back happens only while the screen is up
void SetLoadPeakHandBackGate(bool on);  // monitor thread: UploadMemoryKeep is off for LoadPeakKeepsBack (hand back only in loading frames)
bool LoadPeakDrainNow();  // any thread: LoadPeakDrain on, the game within the margin of its budget, and the loading state is 1
void SetLoadPeakDrain(bool on);  // monitor thread
// ---- memory/load_peak_drain.cpp (LoadPeakDrain: the engine's emptied upload pages / pools go back sooner behind the screen) ----
bool FindLoadPeakDrain(const GameModule& game, uint32_t* callRva, uint32_t* guardRva);
bool InstallLoadPeakDrain(bool beforeGameCode);  // start-up only
bool LoadPeakDrainRepeatDecide(bool drain, uint32_t already, int pagesPerFrame);  // self-test
bool LoadPeakDrainTestPatched();  // self-test
void SetLoadPeakDrainPages(int pages);
void SetUploadPageScreenRelease(bool on, int capMs);  // monitor thread (live; the stub is LoadPeakDrain's)
bool UploadPageScreenReleaseDecide(bool on, int loading, uint64_t sinceCreateMs, uint64_t spentUs, uint64_t nextUs, uint64_t capUs);  // self-test
// ---- memory/upload_page_ahead.cpp (UploadPagePreGrow; S-083) ----
bool FindUploadPageAhead(const GameModule& game, uint32_t* callRva, uint32_t* requestRva, uint32_t* returnRva, uint32_t* csOff);
bool InstallUploadPageAhead(bool beforeGameCode, bool preGrow);  // start-up only: the probe; with preGrow the OPF-PoolAhead work too
// LoadStagingRam (loadpeak; S-106): memory/load_staging_ram.cpp (device hook) + the page probe in memory/upload_page_ahead.cpp
void LoadStagingRamTick(bool on);    // monitor thread: installs once the game renders, live on/off, one line per loading screen
bool LoadStagingRamActive();
void LoadStagingRamArm(bool arm);    // the probe (allocator lock held): this thread's next 4 MiB UPLOAD creation goes to system memory
bool LoadStagingRamTakeMoved();      // ... and did it? (disarms)
void LoadStagingRamSetPages(int n);  // our pages in the pool's list now
int LoadStagingRamPages();           // 0 while off
bool LoadStagingRamWants(bool armed, int heapType, int dimension, uint64_t width);  // self-test: the creation rule
void LoadStagingRamTestOrig(void* orig);  // self-test
int LoadStagingRamTestInstall();          // self-test: one try; 0 asks again later, 1 installed, 2 given up; state put back
void* LoadStagingRamTestHook();           // self-test
struct RamSet;
int StagingFront(void** list, int len, const RamSet& set);  // self-test
bool StagingTestPartition();  // self-test: the set + partition on a fake list
bool StagingTestProbe();      // self-test: the probe on a fake pool (hide above the floor with a free video-memory page, fences restored)
int StagingBack(void** list, int len, const RamSet& set);  // self-test: LoadStagingRamGiveBack's partition (ours last)
bool StagingTestGiveBack(char* why, size_t whyLen);  // self-test: 22 staging pages on a simulated pool, tight / not, screen / play
void SetLoadStagingRamGiveBack(bool on, int tightFloor);  // monitor thread, live: LoadStagingRamGiveBack (tightFloor = UploadPagesToKeep)
bool UploadPageAheadInstalled();
bool UploadPagePreGrowReady();  // probe + OPF-PoolAhead work item installed
uint32_t UploadPageAheadTestFenceOff();  // self-test
void SetUploadPagePreGrow(bool on, int target, int quietMs, bool stats, bool tight);  // monitor thread, live
int UploadPagePreGrowFloor(bool on, bool tight, int keepPages, int target);  // the page floor UploadMemoryKeep keeps
bool UploadPagePreGrowDecide(bool on, int keptPages, int minPages, int target, int poolNum, int loading, bool tight, uint64_t sinceCreateMs,
                             uint64_t sinceMadeMs, uint32_t quietMs, uint32_t* retryMs, int* why,
                             int replaceUpTo = 0);  // self-test; replaceUpTo: LoadStagingRamGiveBack's tight floor while our pages are in the list
uint64_t UploadPageLastCreateQpc();  // QPC of the last page the game made on demand (0 = none seen, or not installed)
void LogUploadPageStats();
extern "C" void* UploadPageRequestHook(void* pool);  // self-test: the probe
bool UploadPageAheadTestPatched();
void UploadPageAheadTestSetup(void* request, void* ret, uint32_t csOff);
uint32_t UploadPageAheadTestWork();
void UploadPageAheadTestFloor(int kept, int minPages);  // self-test: UploadMemoryKeep's floor as if set
void UploadPageAheadTestCounts(uint64_t* served, uint64_t* created, uint64_t* made, int* bursts, bool* broken);
void UploadPageAheadTestAge(uint64_t ms);
void LogLoadPeakDrainStats();
uint32_t UploadCleanupFrames();  // stream_churn.cpp: RHIEndFrame upload clean-ups so far (one a frame; 0 if UploadMemoryKeep is not installed)
// stream_churn.cpp (spareup, S-051): upload big-block clean-ups so far that ran with a lag other than UploadMemoryKeep's session keep
// (an empty kept pool may have been freed since); false = UploadMemoryKeep's clean-up is not hooked (the game's 20 frames: any may go)
bool UploadPoolFreeingCleanups(uint32_t* n);
bool UploadKeepIsSession();  // spareup2: UploadMemoryKeep keeps empty upload pools for the session in play now (stream_churn.cpp)
int RtSceneKeepTestDecide(uint64_t need, uint64_t size);  // self-test only: 1 keep, 0 re-create, -1 not installed
bool RtSceneKeepTestPatched();                    // self-test only
// ---- physics_push.cpp (PhysicsPushParallel, PhysicsPushParallel): batch creation and parallel shape set-up of new statics ----
bool FindPhysicsPush();                                                 // locate the sites (no patching)
bool InstallPhysicsPush(bool beforeGameCode, int threads, int minParallel);  // start-up only (five calls redirected)
void SetPhysicsPushParallel(int mode, int minParallel);                 // switchable live: 0 off, 1 batch + parallel, 2 batch
void LogPhysicsPushStats();
struct PhysicsPushInfoOut {
    uint8_t *pushCall, *createCall, *viewsCall, *snfdCall, *uwsCall;
    void *forEach, *create, *views, *snfd, *spt, *grow, *free, *uws;
    uint32_t offsets[8];  // buckets, numBuckets, frame, ignore, type, particles, rewind, evolution
};
bool PhysicsPushInfo(PhysicsPushInfoOut* out);
struct PhysicsPushTestFns { void *forEach, *create, *views, *snfd, *spt, *grow, *free, *uws, *jobUws; };
struct PhysicsPushTestHooks { void *forEach, *create, *views, *snfd, *uws; };
PhysicsPushTestHooks PhysicsPushTestSetup(const PhysicsPushTestFns& fns, int threads, int minParallel);  // self-test only
void PhysicsPushTestHold(int ms);  // self-test only: helper threads sleep this long after each wake
void PhysicsPushTestMode(int mode, bool jitter
);      // self-test only
uint64_t PhysicsPushTestAnomalies();                                    // self-test only

}  // namespace opf
