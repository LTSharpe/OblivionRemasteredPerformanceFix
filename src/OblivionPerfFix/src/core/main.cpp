// Entry points. The same DLL works two ways:
//  - as version.dll next to the game exe (a proxy: exports forward to System32\version.dll),
//    initialised from DllMain before the game's code runs;
//  - as an OBSE64 plugin (OBSE\Plugins\OblivionPerfFix.dll), initialised from OBSEPlugin_Load.
// If both are installed, only the first one to load applies the fixes.
#include "common.h"

#include <atomic>
#include <cwchar>
#include <string>

namespace opf {
namespace {

HMODULE g_self = nullptr;
// RdgSubmitBatchMacOff (S-128): decided once at start-up from the Wine host; RdgSubmitBatch then acts as 0 for the session.
bool g_rdgBatchHostOff = false;

std::wstring ModulePath(HMODULE module)
{
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(module, buf, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(buf, n) : std::wstring();
}

std::wstring FileName(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring Directory(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

std::wstring g_iniPath;
std::atomic<bool> g_frozenClothHooked{false};  // FrozenClothStretchFix installed at startup
std::atomic<bool> g_fadeInHooked{false};       // NpcFadeInNoRebuild installed at startup
std::atomic<bool> g_destroyBatch{false};       // PhysicsDestroyBatch installed at startup
std::atomic<bool> g_collisionHooked{false};  // PrepareCollisionBehindLoadingScreen found and its fade-to-game hook installed at startup
std::atomic<bool> g_displayHooked{false};    // DisplayModeCache installed
std::atomic<int> g_displayRetries{0};        // DisplayModeCache: the import slot was not filled yet at startup: tries left
std::atomic<bool> g_resizeHooked{false};     // MenuScreenshotFilter installed
std::atomic<bool> g_frameFenceTried{false};
std::atomic<bool> g_viewGuardHooked{false};  // ViewRenameGuard installed at start-up  // RdgParallelTranslate's frame fence (RdgFrameFence) looked for while the game runs
std::atomic<bool> g_focusHooked{false};      // RestoreFsrAfterAltTab installed
std::atomic<bool> g_lumenHooked{false};      // LumenKeepArrayCapacity installed
std::atomic<bool> g_poolKeepHooked{false};   // GpuPoolKeepMB installed
std::atomic<bool> g_poolSpareHooked{false};  // GpuPoolSpareAhead installed
std::atomic<bool> g_uploadHooked{false};     // UploadMemoryKeep installed
std::atomic<bool> g_chaosFound{false};       // PhysicsTreeTimeSlicing's console variable found
std::atomic<bool> g_pacingHooked{false};     // NpcCreationPacing installed
std::atomic<bool> g_clothRegHooked{false};   // ClothRegisterLite's hooks installed (lab: also ClothRegisterSkip's)
std::atomic<bool> g_npcBodies{false};        // NpcBodiesOneLock installed
std::atomic<bool> g_rigSetup{false};         // RigVmHashMemo / RigLogicMapCache installed
std::atomic<bool> g_bodiesHooked{false};     // ParallelStaticBodies installed
std::atomic<bool> g_sceneAddHooked{false};   // PipelinedSceneAdd installed
std::atomic<bool> g_navmeshFound{false};     // NavmeshBuildNoBusyWait's site found
std::atomic<bool> g_busyWaitFound{false};    // BusyWaitFlagCheck's sites found
std::atomic<bool> g_fxBoxFound{false};        // InventoryEffectsBoxFix's setter found
std::atomic<bool> g_creatureAnimFound{false}; // CreatureAnimPreload's flag byte found
std::atomic<bool> g_flushHooked{false};      // PhysicsFlushParallel installed
std::atomic<bool> g_flushTried{false};       // PhysicsFlushParallel looked for while the game runs (switched on after start-up)
std::atomic<bool> g_clearHooked{false};      // InstanceClearReserve installed
std::atomic<bool> g_gpuSceneHooked{false};   // GpuSceneKeepCapacity installed
std::atomic<bool> g_allocTrimHooked{false};  // CommandAllocatorTrim installed
std::atomic<bool> g_navLinkHooked{false};    // NavLinkFast installed
std::atomic<bool> g_lumenNarrowHooked{false}; // LumenCardsNarrow installed
std::atomic<bool> g_lumenScanHooked{false};   // LumenScanCull installed
std::atomic<bool> g_saveDataHooked{false};  // SaveDataBulk installed
std::atomic<bool> g_saveInflateHooked{false};  // SaveInflateParallel installed
std::atomic<bool> g_saveBytesHooked{false};  // SaveBytesBulk / SaveThumbnailAsync (lab: and SaveStallTimers) installed
std::atomic<bool> g_saveRefIdHooked{false};  // SaveRefIdIndex installed
std::atomic<bool> g_physAnimHooked{false};   // PhysAnimNoEmptyLock installed (start-up)

// Looks at the ini every second (and reads its keys again when it changed) so AtmosphereDirtyFilter, AtmosphereLightFastPath, AtmosphereLightCloudPath, RdgParallelTranslate,
// RdgSubmitBatch, ClothConfigCache, FrozenClothStretchFix, NpcFadeInNoRebuild, PrepareCollisionBehindLoadingScreen, NameLookupCrashGuard, TrapCrashGuard, HavokPickWarningGuard,
// FrameGenCrashGuard, FrameGenCameraInfo, DisplayModeCache,
// MenuScreenshotFilter, RestoreFsrAfterAltTab, LumenKeepArrayCapacity, UploadMemoryKeep, PhysicsTreeTimeSlicing (with its
// hidden PhysicsSliceIterations, PhysicsSliceCopyKB, PhysicsSliceAdaptive), PhysicsFlushParallel (hidden PhysicsFlushMinChanges), InstanceClearReserve and
// NpcCreationPacing (with its hidden PacingBudgetMs, PacingMinDistance, PacingMaxLagFrames, PacingUseSlack, PacingFlowWait,
// PacingFlowWaitFrames),
// NavmeshBuildNoBusyWait, GpuSceneKeepCapacity and MemoryRelief
// can be switched while the game runs, samples memory for MemoryRelief and writes the periodic statistics.
// RdgParallelTranslate's switch: 1 on, 0 off, 2 automatic: on unless the PC's biggest GPU has less than 9.5 GB of video memory. On such
// cards (8 GB) the game is over its video memory budget at 1080p/1440p High even without the fix, and parallel
// translation's command memory (0.4-1 GB) pushed it further over while its CPU gain did not show (2026-10-12, an
// ~8.2 GB budget: the road flight's frames over 50 ms 13-15 with it, 5-6 without; Rumare 37 vs 46 fps at 1440p).
// ViewRenameGuard's mode from the ini: the public key is 0 / 1; the lab build also takes 2 (count only) and 3 (repair all).
int ViewGuardMode(const Config& cfg)
{
    return cfg.viewRenameGuard != 0 ? 1 : 0;
}

// RdgParallelTranslate's frame fence lets buffer defragmentation run alongside parallel translate only while ViewRenameGuard closes
// the view-creation race that defragmentation brings (otherwise the defragmentation stays paused, as before). The lab
// build may use it without the guard (tests).
bool FrameFenceWanted(const Config& cfg)
{
    return cfg.rdgFrameFence && ViewRenameGuardRepairing();
}

// The helper-thread fixes measured on 16 logical processors only: off below ParallelMinProcessors usable ones (the
// process affinity counts, so Process Lasso or CCD parking lower it).
bool ParallelHelpersAllowed(const Config& cfg) { return UsableLogicalProcessors() >= static_cast<unsigned>(cfg.parallelMinProcessors); }

// The automatic mode is also off where SharedMemoryGpu applies (relief.shared). Only where it could apply (automatic, Windows
// itself, under 20 GB of RAM) it waits for the GPU's answer, at most a minute from start-up; elsewhere (PCs with 20 GB
// and more, Wine) nothing waits.
bool TranslateWanted(const Config& cfg, bool sharedGpu, unsigned seconds)
{
    if (cfg.rdgParallelTranslate != 2) return cfg.rdgParallelTranslate != 0;
    if (sharedGpu) {
        static bool loggedShared = false;
        if (!loggedShared) Log("[rdg] parallel translate automatic: off (the GPU uses system RAM: SharedMemoryGpu)");
        loggedShared = true;
        return false;
    }
    if (SharedMemoryGpuWaitForAnswer(cfg.sharedMemoryGpu) && seconds < 60) return false;
    const char* name = "";
    uint64_t mb = LargestGpuMemoryMB(&name);
    static int logged = -1;
    const unsigned processors = UsableLogicalProcessors();
    const bool on = processors >= 8 && (mb == 0 || mb >= 9728);  // unknown: on
    if (logged != static_cast<int>(on)) {
        logged = on;
        Log("[rdg] parallel translate automatic: %s, %.1f GB of video memory, %u usable logical processors (needs 8): %s",
            mb ? name : "no GPU found", mb / 1024.0, processors,
            on ? "on" : "off (needs 8 logical processors and 9.5 GB video memory when known; RdgParallelTranslate=1 forces it on)");
    }
    return on;
}

// LumenGroupsPrior's commit margin: twice MemoryReliefCommitMB (where MemoryRelief gives memory back again), kept within
// 1-64 GB so an odd hidden value can neither overflow nor take the margin away.
int LumenPriorSpareMB(const Config& cfg)
{
    const int mb = cfg.memoryReliefCommitMB < 512 ? 512 : cfg.memoryReliefCommitMB > 32768 ? 32768 : cfg.memoryReliefCommitMB;
    return 2 * mb;
}

// The two files are read once a round (IniRound); the keys are asked for again only when one of them changed. Everything below
// still runs every round with the settings as they are: much of it counts rounds, retries, or follows the memory reliefs.
DWORD WINAPI MonitorThread(LPVOID atStart)
{
    Config current = *static_cast<const Config*>(atStart);
    const Config& cfg = current;
    CustomIniCreateTemplate(g_iniPath.c_str());  // an empty, commented-out OblivionPerfFixCustom.ini if there is none
    for (unsigned seconds = 1;; ++seconds) {
        LoadPeakUploadWait(1000);  // a second, unless LoadPeakUploadPoolsStay has something to hand back now or a loading screen begins
                                   // (LoadPeakHandBackInScreen)
        if (IniRound(g_iniPath.c_str())) {
            const Config fresh = LoadConfig(g_iniPath.c_str());
            if (IniRoundConfirm()) current = fresh;
        }
        GameNamesTick();                              // has the game started? Before everything below that needs its names or calls it
        CustomIniReport(false);                       // OblivionPerfFixCustom.ini changed, added or removed: its lines again
        SetHangReportSeconds(cfg.hangReportSeconds);  // HangReportSeconds: live
        CrashReportAlive();                           // the event ring's "alive" event every 10 s
        GpuMemoryRecordTick();                        // GPU / driver facts for the GPU crash report; GpuMemoryRecord's late route
        // MemoryRelief: while Windows is short of memory, the fixes that keep memory on purpose give it back.
        MemoryRelief relief;
        UpdateMemory(cfg, &relief);
        // LoadPeakKeepsBack: our keeps given back behind a loading screen near the budget, at once (no release ramp; the
        // upload hand-back only in loading frames). The loading state is read by the frame hook only while a reader key is on.
        SetLoadingStateWanted(cfg.loadPeakKeepsBack != 0 || cfg.rtSceneGrowToPeak != 0 || cfg.loadPeakDrain != 0 ||
                              cfg.uploadPagePreGrow != 0 || cfg.uploadPageScreenRelease != 0 || cfg.dfMappingReserve != 0 ||
                              cfg.loadStagingRam != 0 || cfg.deepWaterBedSkip != 0 || cfg.menuCloseExposureFix ||
                              (cfg.waterFarTrees != 0 && WaterTakesRayHits()));  // WaterFarTrees: bigger shares per scene behind the loading screen
        SetLoadPeakDrain(cfg.loadPeakDrain != 0);  // LoadPeakDrain: live (the page part only does something once installed)
        // LoadingScreenKeepsMoving (S-115): live once installed at start-up (0 = nothing is taken, held or redrawn; the hooks
        // keep their marks of the game thread up to date, so that 1 can be set again at any moment)
        SetLoadMove(cfg.loadingScreenKeepsMoving == 1 ? 1 : 0, 0, 1, 8000, 30000, 0);
        SetLoadPeakDrainPages(cfg.loadPeakDrainPages);
        SetUploadPageScreenRelease(cfg.uploadPageScreenRelease != 0, cfg.uploadPageScreenReleaseMs);  // live once its stub is installed
        // UploadPagePreGrow (S-083): live; "tight" = the game's video memory within 1 GB of the DXGI budget (on), 1.5 GB below (off)
        static bool pageTight = false;
        {
            uint64_t vram = 0, budget = 0;
            if (LatestGameVram(&vram, &budget) && budget) pageTight = AllocatorTrimTightStep(pageTight, vram, budget, 1024ull << 20, false);
        }
        const bool pagePreGrow = cfg.uploadPagePreGrow != 0 && cfg.uploadMemoryKeep && UploadPagePreGrowReady();
        SetUploadPagePreGrow(pagePreGrow, cfg.uploadPagePreGrowTarget, cfg.uploadPagePreGrowQuietMs, cfg.uploadPageStats != 0, pageTight);
        // LoadStagingRam (S-106): needs UploadPagePreGrow's probe and floor (it counts only video-memory pages against it)
        {
            static bool told = false;
            if (cfg.loadStagingRam && !pagePreGrow && !told) {
                told = true;
                Log("[loadstaging] LoadStagingRam needs UploadPagePreGrow=1 and UploadMemoryKeep=1: not active");
            }
            LoadStagingRamTick(cfg.loadStagingRam != 0 && pagePreGrow && !relief.osCache && !relief.shared);  // review S3
            // LoadStagingRamGiveBack (S-126): acts only while our pages are in the list (also after a live LoadStagingRam off)
            SetLoadStagingRamGiveBack(cfg.loadStagingRamGiveBack != 0 && pagePreGrow, cfg.uploadPagesToKeep);
        }
        bool otherUploadRelief = relief.upload;  // MemoryRelief's own (RAM short): never gated
        SetLoadPeakHandBackInScreen(cfg.loadPeakHandBackInScreen);  // LoadPeakHandBackInScreen: live
        const bool loadPeakRelief = LoadPeakKeepsTick(cfg.loadPeakKeepsBack != 0, cfg.loadPeakKeepsBackMarginMB);
        if (loadPeakRelief) relief.upload = true;
        // LoadPeakUploadPoolsStay: UploadMemoryKeep's pools have their own answer (0 = loadPeakRelief); the other keeps follow relief.upload
        const bool loadPeakUpload = LoadPeakUploadHandBack(cfg.loadPeakUploadPoolsStay, cfg.loadPeakKeepsBack != 0, cfg.loadPeakKeepsBackMarginMB,
                                                           cfg.loadPeakUploadPoolsStayReserveMB, cfg.loadPeakUploadPoolsStayLateMB, loadPeakRelief);
        {
            // GPU crash report extras: pass markers once the game's device exists (lab: video memory per process)
            uint64_t vram = 0, budget = 0;
            const bool deviceReady = LatestGameVram(&vram, &budget);
            GpuPassMarkersTick(cfg.gpuPassMarkers, deviceReady);
        }
        SetAtmosphereDirtyFilterEnabled(cfg.atmosphereDirtyFilter);
        SetAtmosphereLightFastPathEnabled(cfg.atmosphereLightFastPath);
        SetAtmosphereLightCloudPathEnabled(cfg.atmosphereLightCloudPath);
        if (g_viewGuardHooked) SetViewRenameGuardMode(ViewGuardMode(cfg));
        if (FrameFenceWanted(cfg) && !FrameFenceAvailable() && !g_frameFenceTried.exchange(true) && FindFrameFence())
            OPF_INSTALL("RdgFrameFence", InstallFrameFence(false));  // switched on while the game runs (the detour is a single atomic write)
        SetRdgUseFrameFence(FrameFenceWanted(cfg));
        SetRdgParallelTranslateEnabled(TranslateWanted(cfg, relief.shared, seconds) && !relief.translate);
        // Submissions are only batched while parallel translate produces many of them.
        SetRdgSubmitBatch(RdgParallelTranslateActive() ? RdgSubmitBatchEffective(cfg.rdgSubmitBatch, g_rdgBatchHostOff) : 0, cfg.rdgSubmitMaxAgeUs);
        CheckRdgSubmitBatching();
        SetClothConfigCacheEnabled(cfg.clothConfigCache);
        if (g_frozenClothHooked) SetFrozenClothStretchFix(cfg.frozenClothStretchFix);
        if (g_fadeInHooked) SetNpcFadeInNoRebuild(cfg.npcFadeInNoRebuild);
        if (g_collisionHooked) SetCollisionPrepareEnabled(cfg.prepareCollisionBehindLoadingScreen);
        SetEditorIdLookupGuardEnabled(cfg.editorIdLookupGuard);
        SetRiderBindGuard(cfg.riderBindGuard);  // RiderBindGuard: no-op unless installed at start-up
        SetFurnitureStandUpFix(cfg.furnitureStandUpFix);  // FurnitureStandUpFix: no-op unless installed at start-up
        SetTrapTargetGuardEnabled(cfg.trapCrashGuard);
        SetHorseFadeGuardEnabled(cfg.horseFadeCrashGuard);  // HorseFadeCrashGuard: no-op unless installed at start-up
        SetStarlightWorldChangeFixEnabled(cfg.starlightWorldChangeFix);  // StarlightWorldChangeFix: no-op unless installed at start-up
        SetStarlightLoadFixEnabled(cfg.starlightLoadFix);  // StarlightLoadFix: no-op unless installed at start-up
        SetPersuasionSubtitleFixEnabled(cfg.persuasionSubtitleFix);  // PersuasionSubtitleFix: no-op unless installed at start-up
        SetGhostRemainsFixEnabled(cfg.ghostRemainsFix);  // GhostRemainsFix: no-op unless installed at start-up
        SetPersuasionWheelResetFixEnabled(cfg.persuasionWheelResetFix);  // PersuasionWheelResetFix: no-op unless installed at start-up
        SetDialogueWeaponShadowFixEnabled(cfg.dialogueWeaponShadowFix);  // DialogueWeaponShadowFix: no-op unless installed at start-up
        SetPersuasionReturnLineFixEnabled(cfg.persuasionReturnLineFix);  // PersuasionReturnLineFix: no-op unless installed at start-up
        SetMapTitleFix(cfg.mapTitleFix);  // MapTitleFix: no-op unless installed at start-up
        SetRiddenHorseRemovalFix(cfg.riddenHorseRemovalFix);  // RiddenHorseRemovalFix: no-op unless installed at start-up
        SetEffectShaderAfterLoadFix(cfg.effectShaderAfterLoadFix);  // EffectShaderAfterLoadFix: no-op unless installed at start-up
        SetActiveEffectShaderAfterLoadFix(cfg.activeEffectShaderAfterLoadFix);  // ActiveEffectShaderAfterLoadFix: the same hook
        SetBowSneakAttackFixEnabled(cfg.bowSneakAttackFix);  // BowSneakAttackFix: no-op unless installed at start-up
        SetStuckEffectLookFix(cfg.stuckEffectLookFix);  // StuckEffectLookFix: no-op unless installed at start-up
        SetSwitchLookRestoreFix(cfg.switchLookRestoreFix);  // SwitchLookRestoreFix: no-op unless installed at start-up
        SetSwitchLookApplyFix(cfg.switchLookApplyFix);  // SwitchLookApplyFix: no-op unless installed at start-up
        SetGateParentStateFix(cfg.gateParentStateFix);  // GateParentStateFix: no-op unless installed at start-up
        SetWeaponCameraStateFix(cfg.weaponCameraStateFix);  // WeaponCameraStateFix: no-op unless installed at start-up
        SetGamepadListHoverFixEnabled(cfg.gamepadListHoverFix);  // GamepadListHoverFix: no-op unless installed at start-up
        SetBowZoomReturnFixEnabled(cfg.bowZoomReturnFix);   // BowZoomReturnFix: no-op unless installed at start-up
        SetArmsAfterSwimFix(cfg.armsAfterSwimFix);  // ArmsAfterSwimFix: no-op unless installed at start-up
        SetSceneClockCarry(cfg.sceneClockCarry);  // SceneClockCarry: no-op unless installed at start-up
        SetListRowStaleHighlightFixEnabled(cfg.listRowStaleHighlightFix);  // ListRowStaleHighlightFix: no-op unless installed at start-up
        SetCrimeBlockOverflowFix(cfg.crimeBlockOverflowFix != 0);  // CrimeBlockOverflowFix: no-op unless installed at start-up
        SetNoMonitorCrashFix(cfg.noMonitorCrashFix);  // NoMonitorCrashFix: no-op unless installed at start-up
        SetCloudEmptyLayerFix(cfg.cloudEmptyLayerFix);  // CloudEmptyLayerFix: no-op unless installed at start-up
        CloudEmptyLayerTick();  // CloudEmptyLayerFix: a few log lines per session (not the stats interval)
        SetCompassMountedHeadingFix(cfg.compassMountedHeadingFix);  // CompassMountedHeadingFix: no-op unless installed at start-up
        CompassMountedHeadingTick();  // CompassMountedHeadingFix: the name pool, every second until found (not the stats interval)
        SetHorseTurnDeadBand(cfg.horseTurnDeadBand);  // HorseTurnDeadBand: no-op unless installed at start-up
        NoteHorseTurnDeadBandIni(cfg.horseTurnDeadBandRead);  // a line once per out-of-range value
        HorseTurnDeadBandTick();  // HorseTurnDeadBand: the name pool, every second until found
        MenuCloseExposureTick();  // MenuCloseExposureFix: the name table; a line when its counts grew
        WaterVolumeDryGroundNames();  // WaterVolumeDryGroundFix: the same (not the stats interval: with that at 0 it never had the names)
        SetInventoryScriptWalkFix(cfg.inventoryScriptWalkFix);  // InventoryScriptWalkFix: no-op unless installed at start-up
        SetWorldSoundPositionFix(cfg.worldSoundPositionFix);  // WorldSoundPositionFix: no-op unless installed at start-up
        SetSwimSoundPositionFix(cfg.swimSoundPositionFix);  // SwimSoundPositionFix: no-op unless the bank-loader hooks are installed
        SetArrowHitSoundFixEnabled(cfg.arrowHitSoundFix);  // ArrowHitSoundFix: no-op unless installed at start-up
        SetAutosaveFollowsMenuEnabled(cfg.autosaveFollowsMenu);  // AutosaveFollowsMenu: no-op unless installed at start-up
        SetSaveThumbLeftoverFix(cfg.saveThumbLeftoverFix);  // SaveThumbLeftoverFix: no-op unless installed at start-up
        SetMenuShotRebindFix(cfg.menuShotRebindFix);  // MenuShotRebindFix: no-op unless installed at start-up
        SetHavokPickWarningGuardEnabled(cfg.havokPickWarningGuard);
        SetWaterVolumeDryGroundFix(cfg.waterVolumeDryGroundFix);  // WaterVolumeDryGroundFix: no-op unless installed at start-up
        SetWaterVolumeDryGroundShallow(cfg.waterVolumeDryGroundShallow);  // its sea-level band (lab key; public: 2.0 uu)
        SetWaterVolumeDryGroundBandBody(cfg.waterVolumeDryGroundBandBody != 0);  // lab key; public: no water-body test
        SetWaterVolumeDryGroundFoot(cfg.waterVolumeDryGroundFoot != 0);  // lab key; public: the footsteps part always with the key
        SetFrameGenCrashGuardEnabled(cfg.frameGenCrashGuard);
        SetObjectReplaceGuardMode(cfg.objectReplaceGuard);
        SetTaskWaitGuardMode(cfg.taskWaitDeadlockGuard);  // no-op unless installed at start-up
        PsoCompileThreadPoolTick(cfg.psoCompileThreadPool, cfg.psoCompileThreadPoolPriority);  // start-up only: later changes are only logged
        IndirectArgBufferPoolTick(cfg.indirectArgBufferPool);  // start-up only: later changes are only logged
        SetParallelFileReads(cfg.parallelFileReads);  // ParallelFileReads: live once installed at start-up
        TaskWaitGuardTick();
        SetFrameGenCameraInfoEnabled(cfg.frameGenCameraInfo);
        SetFrameGenPacingTuning(cfg.frameGenPacingTuning);
        SetFrameGenOffRaceFix(cfg.frameGenOffRaceFix);  // FrameGenOffRaceFix: live (acts once AMD's ffxConfigure is watched)
        if (g_displayRetries > 0) {
            const int r = ApplyDisplayModeCache(true);
            if (r > 0) g_displayHooked = true;
            if (r >= 0 || --g_displayRetries == 0) g_displayRetries = 0;
        }
        if (g_displayHooked) SetDisplayModeCacheEnabled(cfg.displayModeCache);
        if (g_resizeHooked) SetImageResizeFixEnabled(cfg.screenshotFilterFast);
        SetVramCounterFix(cfg.vramCounterFix);                  // VramCounterFix: no-op unless installed
        SetReadbackConvertMode(cfg.screenshotReadbackConvert);  // ScreenshotReadbackConvert: no-op unless installed at start-up
        SetScreenshotParallel(cfg.screenshotParallel);          // ScreenshotParallel: no-op unless installed at start-up
        SetSlotClickPayloadCopy(cfg.slotClickPayloadCopy);      // SlotClickPayloadCopy: no-op unless installed at start-up
        if (g_focusHooked) SetFocusRestoreEnabled(cfg.restoreFsrAfterAltTab);
        SetQuestMenuGamepadAFixEnabled(cfg.questMenuGamepadAFix);  // QuestMenuGamepadAFix: no-op unless installed at start-up
        SetHudWeaponIconFixEnabled(cfg.hudWeaponIconFix);       // HudWeaponIconFix: no-op unless installed at start-up
        SetGpuWasteSkip(cfg.skyCaptureSpread, cfg.landscapeRtRefitSkip, cfg.engineAsyncComputeOff);  // SkyCaptureSpread, LandscapeRtRefitSkip, EngineAsyncComputeOff: live
        SetFgCopySkip(cfg.fgCopySkip);                          // FgCopySkip: no-op unless installed at start-up
        SetNaniteReadbackTrim(cfg.naniteReadbackTrim);          // NaniteReadbackTrim: no-op unless installed at start-up
        SetWaterRaySort(cfg.waterRaySortGroups > 0);            // WaterRaySortGroups: no-op unless installed at start-up
        SetRtDeadTrim(cfg.rtDeadInstanceTrim);                  // RtDeadInstanceTrim: no-op unless installed at start-up
        SetRayHitCloudShade(cfg.rayHitCloudShade > 0);          // RayHitCloudShade: no-op unless installed at start-up
        SetLightShaftSkip(cfg.lightShaftZeroSkip);              // LightShaftZeroSkip: no-op unless installed at start-up
        SetDeepWaterBed(cfg.deepWaterBedSkip);  // DeepWaterBedSkip: live (installed when first on)
        SetWaterReflectionFog(cfg.waterReflectionFogFix);       // WaterReflectionFogFix: no-op unless installed at start-up
        SetWaterReflectionRayTraced(cfg.waterReflectionRayTraced);  // WaterReflectionRayTraced: as the line above
        SetWaterFar(cfg);                                       // WaterFarTrees, RayHitSunReach, WaterReflectionSkyLight: only while the water is ray traced; no-op unless installed at start-up
        SetFarLandFit(cfg.waterFarLandFit);                     // WaterFarLandFit: a part of WaterFarTrees, no-op while that is not in the game; live
        SetHdrMenuBackground(cfg.hdrMenuBackground);            // HdrMenuBackground: no-op unless installed
        SetHdrSaveThumbnail(cfg.hdrSaveThumbnail);              // HdrSaveThumbnail: no-op unless installed
        SetMenuOpenFlashFix(cfg.menuOpenFlashFix);  // MenuOpenFlashFix: no-op unless installed at start-up
        SetMenuCloseExposureFix(cfg.menuCloseExposureFix);  // MenuCloseExposureFix: no-op unless installed at start-up
        if (g_physAnimHooked) SetPhysAnimNoEmptyLock(cfg.physAnimNoEmptyLock);
        SetRigTraceReuse(cfg.rigTraceReuse);  // RigTraceReuse: no-op unless installed at start-up
        SetWaterLineGate(cfg.waterLineGate);  // WaterLineGate: no-op unless installed at start-up
        SetRigImportTemplate(cfg.rigImportTemplate);  // RigImportTemplate: no-op unless installed at start-up
        SetPerceptionLosPrefetch(cfg.perceptionLosPrefetch, cfg.perceptionLosPrefetchMin, ParallelHelpersAllowed(cfg), cfg.perceptionLosPrefetchOverlap, cfg.perceptionLosIgnoreCache, cfg.perceptionLosCrossRound);  // no-op unless installed
        SetFarPawnMove(cfg.farPawnMoveHalfRate, cfg.farPawnMoveHz, cfg.farHorseMove);  // FarPawnMove: no effect unless installed
        SetCreatePreload(cfg.createPreload);          // CreatePreload: no effect unless installed at start-up
        SetCreatePreloadNear(cfg.createPreloadNear);
        SetCreatePreloadEarly(cfg.createPreloadEarly);  // CreatePreloadEarly: live
        SetImpactPreload(cfg.impactPreload);          // ImpactPreload: no effect unless installed at start-up
        SetRowPreload(cfg.rowPreload);                // RowPreload: no effect unless installed at start-up
        SetCreateAhead(cfg.createAhead, cfg.createAheadSlackMs);  // CreateAhead: no effect unless installed at start-up
        SetCreateAheadPool(cfg.createAheadPool);      // CreateAheadPool: live
        SetCreateAheadLevelled(cfg.createAheadLevelled);  // CreateAheadLevelled: live
        SetCreateAheadMenuKeep(cfg.createAheadMenuKeep);  // CreateAheadMenuKeep: live
        SetCreateAheadDue(cfg.createAheadDueMs);      // CreateAheadDueMs: live
        SetCellObjectPreload(cfg.cellObjectPreload);  // CellObjectPreload: no effect unless installed at start-up
        SetCellObjectPreloadRelook(cfg.cellObjectPreloadRelook);  // CellObjectPreloadRelook: live (a sub-option of CellObjectPreload)
        SetOldWindowNullShowSkip(cfg.oldWindowNullShowSkip);  // OldWindowNullShowSkip: no effect unless installed at start-up
        SetOtFrameTrim(cfg.otFrameTrim);              // OtFrameTrim: no effect unless installed at start-up
        SetLooseMissCache(cfg.looseMissCache);        // LooseMissCache: no effect unless installed at start-up
        SetMenuFileCache(cfg.menuFileCache);          // MenuFileCache: no effect unless installed at start-up
        SetOldRowsSlim(cfg.oldRowsSlim);              // OldRowsSlim: live (next open) while MenuFileCache's stub is in
        SetPowerAttackAnimKeep(cfg.powerAttackAnimKeep);  // PowerAttackAnimKeep: no effect unless installed at start-up
        SetFlowOverlapsOnce(cfg.flowOverlapsOnce);    // FlowOverlapsOnce: no effect unless installed at start-up
        if (g_lumenHooked) SetLumenKeepCapacityEnabled(cfg.lumenKeepArrayCapacity && !relief.lumen);
        if (g_lumenHooked) SetLumenGroupsPrior(cfg.lumenGroupsPrior, LumenPriorSpareMB(cfg));  // also logs its decisions
        if (g_uploadHooked) {
            // LoadPeakKeepsBack alone: no release ramp, and the keep's pools are handed back only in loading frames (review s001rev
            // S2-5: a screen that ends first keeps them, so the hand-back's long clean-up frame stays behind the screen)
            // (loadPeakUpload = loadPeakRelief unless LoadPeakUploadPoolsStay is on; relief.upload = either of the two reasons)
            const bool loadPeakOnly = loadPeakUpload && !otherUploadRelief && cfg.uploadMemoryKeep;
            if (loadPeakOnly) SetLoadPeakHandBackGate(true);
            // UploadPagePreGrow: its floor in play; UploadPagesToKeep during LoadPeakKeepsBack's episode or when tight
            const int pagesToKeep = loadPeakRelief ? cfg.uploadPagesToKeep
                                                   : UploadPagePreGrowFloor(pagePreGrow, pageTight, cfg.uploadPagesToKeep, cfg.uploadPagePreGrowTarget);
            SetUploadMemoryKeep(cfg.uploadMemoryKeep && !otherUploadRelief && !loadPeakUpload, cfg.uploadMemoryKeepFrames, pagesToKeep,
                               loadPeakOnly ? 0 : cfg.uploadReleaseRampFrames,
                               loadPeakOnly ? UploadKeepLagFor(cfg.uploadMemoryKeepFrames) : 0);
            if (!loadPeakOnly) SetLoadPeakHandBackGate(false);  // only now that the keep holds again (UploadLag)
        }
        if ((cfg.physicsFlushParallel || cfg.physicsTreeTimeSlicing) && !g_flushHooked && !g_flushTried.exchange(true))
            g_flushHooked = OPF_INSTALL("PhysicsInternalFlushParallel", InstallPhysicsFlush(false));  // switched on while the game runs (each detour is one atomic write)
        if (g_chaosFound)
            SetChaosTimeSlicing(cfg.physicsTreeTimeSlicing, cfg.physicsSliceIterations, cfg.physicsSliceCopyKB, cfg.physicsSliceAdaptive);
        if (g_flushHooked) SetPhysicsFlushParallel(cfg.physicsFlushParallel, cfg.physicsFlushMinChanges);
        if (g_clearHooked) SetInstanceClearReserve(cfg.instanceClearReserve);
        if (g_pacingHooked)
            SetNpcPacing(cfg.npcCreationPacing, cfg.pacingBudgetMs, cfg.pacingMinDistance, cfg.pacingMaxLagFrames, cfg.pacingUseSlack,
                         cfg.pacingFlowWait, cfg.pacingFlowWaitFrames);
        if (g_pacingHooked) SetNpcPacingFadeAware(cfg.pacingFadeAware);
        if (g_pacingHooked) SetNpcPacingOwnerWalk(cfg.pacingOwnerWalk);  // PacingOwnerWalk (mkusm, PR #25): live
        if (g_pacingHooked) SetNpcPacingHairActor(cfg.pacingHairActor);  // PacingHairActor: live
        if (g_pacingHooked) SetNpcPacingLeanFlowDrain(cfg.pacingLeanFlowDrain);  // PacingLeanFlowDrain: live
        if (g_pacingHooked) SetNpcPacingFlowProgress(cfg.pacingFlowProgress);  // PacingFlowProgress: live
        if (g_pacingHooked) SetNpcPacingGateBounds(cfg.pacingGateBoundFrames, cfg.pacingGateCalmMs, cfg.pacingGateNearM, cfg.pacingGateFadeHoldMs);
        if (g_pacingHooked) SetNpcPacingGateDueHold(cfg.pacingGateDueHold);  // PacingGateDueHold: live
        if (g_pacingHooked) SetNpcPacingBaseGate(cfg.pacingBaseGate);  // PacingBaseGate: live
        if (g_pacingHooked) SetFadeInUnseen(cfg.fadeInUnseen, cfg.fadeInUnseenWindowMs);  // FadeInUnseen: live
        if (g_pacingHooked) SetShownHold(cfg.pacingGateShownHoldMs, cfg.pacingGateShownHoldEnd);  // PacingGateShownHoldMs/End: live (0 when not installed)
        SetHitchLedger(cfg.hitchLedger, cfg.hitchLedgerMs);  // diagnostic: no-op unless installed at start-up
        SetTickSplit(cfg.hitchLedger && cfg.hitchLedgerTickSplit);  // diagnostic: no-op unless installed at start-up
        SetDoorDiagEarlyStream(cfg.doorDiagEarlyStream);     // diagnostic DoorDiag's experiment (no-op unless installed)
        SetFadeVtFlushSkip(cfg.fadeVtFlushSkip);             // FadeVtFlushSkip (no-op unless installed)
        SetStreamBehindLoading(cfg.streamBehindLoading);     // StreamBehindLoadingScreen: no-op unless installed at start-up
        SetUnfreezeBehindLoading(cfg.unfreezeBehindLoading); // prototype UnfreezeBehindLoadingScreen (trade-off; 0 = off)
        SetUnfreezeBehindLoadingFastTravel(cfg.unfreezeBehindLoadingFastTravel);  // ... its own hold after a fast travel (0 = the same)
        SetDrawBehindLoading(cfg.drawBehindLoading);  // DrawBehindLoadingScreen (loadreveal; public 1.3.0): live
        SetMapPopupSpread(cfg.mapPopupSpread);        // MapPopupSpread (mapspread; public 1.3.0): live once installed
        SetMapPopupSpreadMouseQuiet(cfg.mapPopupSpreadMouseQuiet);  // MapPopupSpreadMouseQuiet (mapspreadrace): live
        SetMapIconKeepInOpen(cfg.mapIconKeepInOpen != 0);  // MapIconKeepInOpen (maplocal): live
        SetMapLocalListOnce(cfg.mapLocalListOnce);    // MapLocalListOnce (maplocal2): live
        SetMapIconKeep(cfg.mapIconKeep);              // MapIconKeep (maponce): live once installed, applied at a frame end
        SetMapColdKeys(cfg.mapPlayerTurnReuse, cfg.mapIconAhead, cfg.mapHiddenListLater);  // mapcold (S-051)
        SetMapShownListParts(cfg.mapShownListParts);  // MapShownListParts (mapicons): live
        SetMenuLoadKeep(cfg.menuLoadKeep, cfg.menuLoadKeepMB);  // MenuLoadKeep (menubuild): live once installed
        MenuLoadKeepTick();                           // MenuLoadKeep: finds the FName pool once (monitor thread)
        SetGpuMenuShot(cfg.gpuMenuShot, cfg.hdrMenuBackground);  // GpuMenuShot (gpushot; public 1.3.0): live once installed
        GpuMenuShotLayersAhead();                                // the loaded modules read ahead of the first menu (pauseopen)
        SetGpuMenuShotSpare(cfg.gpuMenuShotSpare);               // GpuMenuShotSpare (menushotspare): live once GpuMenuShot is installed
        // spareup (S-051): live; review S2-4; spareup2: MemoryRelief's own (+ VramDemote) apart from LoadPeakKeepsBack's episode
        SetGpuPoolSpareUploadAhead(cfg.gpuMenuShotSpare != 0 && cfg.gpuMenuShotSpareUploadAhead != 0, otherUploadRelief, loadPeakRelief);
        SetGpuMenuShotProbeAhead(cfg.gpuMenuShotProbeAhead);     // GpuMenuShotProbeAhead (mapbuild13): live (does nothing unless GpuMenuShot runs)
        // GpuMenuShotBuffersAhead (firstbuild): live; T5 (firstbuild2): like the spare's pool, LoadPeakKeepsBack's episode apart from MemoryRelief's own
        SetGpuMenuShotBuffersAhead(cfg.gpuMenuShotBuffersAhead, otherUploadRelief, loadPeakRelief, cfg.loadPeakKeepsBackMarginMB);
        SetMenuGpuWarm(cfg.menuGpuWarm, cfg.menuGpuWarmSignals);  // MenuGpuWarm (S-108): no-op unless installed at start-up
        SetMenuPrebuildLoad(cfg.menuPrebuildLoad, cfg.menuPrebuildMB);  // MenuPrebuildLoad (S-051 P2): no-op unless installed at start-up
        SetMenuPageAhead(cfg.menuPageAhead, cfg.menuPageAheadMB, cfg.menuPageAheadIdle, cfg.menuPageAheadTabs, cfg.menuPageAheadSlate);  // MenuPageAhead (S-051 stage 2)
        SetMapPageAhead(cfg.mapPageAhead, cfg.mapPageAheadIdle, cfg.mapPageSlateAhead);  // MapPageAhead (S-051 2b): no-op unless installed at start-up
        SetMenuHintAhead(cfg.menuHintAhead);          // MenuHintAhead (S-051): no-op unless MenuPageAhead's detour is installed
        SetCharPageAhead(cfg.charPageAhead);  // CharPageAhead (S-051): no-op unless installed at start-up
        SetTabPageAhead(cfg.tabPageAhead);            // TabPageAhead (S-051): live while MenuPageAhead's detour is installed
        SetMenuOldHintDrop(cfg.menuOldHintDrop);        // MenuOldHintDrop (S-051): as the next one
        SetMenuUnusedPageDrop(cfg.menuUnusedPageDrop);  // MenuUnusedPageDrop (S-051): no-op unless MenuPrebuildLoad's detour is installed
        SetMenuPrebuildMap(cfg.menuPrebuildMap);      // lab MenuPrebuildMap (mapshell): the map page allowed for MenuPrebuildLoad
        SetStringTableMemo(cfg.stringTableMemo);      // StringTableMemo (ftextmemo): live once installed
        SetItemSortMemo(cfg.itemSortMemo);            // ItemSortMemo (oldmenufix): live once installed (next list build)
        SetItemTileFast(cfg.itemTileFast);            // ItemTileFast (tilefastbuild): live once installed (next list build)
        SetSettingsPages(cfg.settingsPagesSpread);    // SettingsPagesSpread (setpages): live once installed
        SetSlateCloseFast(cfg.slateCloseFast, cfg.slateCloseFastParts);  // SlateCloseFast (setclose): live once installed
        SetQualityCustomFix(cfg.qualityCustomFix);    // QualityCustomFix: live once installed
        SetMapIconBuildOnce(cfg.mapIconBuildOnce);    // MapIconBuildOnce (mapbuild4): live once installed (next interface update)
        SetMapTileCarry(cfg.mapTileCarry);            // MapTileCarry (tilecarry): live once MapIconBuildOnce is installed
        SetMapOpenSplitIcons(cfg.mapOpenSplitIcons);                  // MapOpenSplitIcons (mapzero): live
        SetMapOpenSplit(cfg.mapOpenSplit, cfg.mapOpenSplitMarginMs);  // MapOpenSplit (mapopensplit): live once installed
        SetPreviewRefreshOnce(cfg.menuPreviewRefreshOnce);  // MenuPreviewRefreshOnce (mapplay): live once installed
        SetPreviewRefreshLater(cfg.menuPreviewRefreshLater);  // MenuPreviewRefreshLater (mapmargin): live, on the same hooks
        SetMapOpenPageFirst(cfg.mapOpenPageFirst);    // MapOpenPageFirst (maptouch): live once installed
        SetPauseOpenPageFirst(cfg.pauseOpenPageFirst);  // PauseOpenPageFirst (pauseopen): live once installed
        SetMapLocalCapture(cfg.mapLocalCaptureLazy);  // MapLocalCaptureLazy (mapcapbuild): live once installed
        SetMapLocalCaptureOnce(cfg.mapLocalCaptureOnce);  // MapLocalCaptureOnce (maplocal2): live once installed
        SetMapLocalCaptureInsideLater(cfg.mapLocalCaptureInsideLater);  // MapLocalCaptureInsideLater (mapinframe): live once installed
        SetMapLocalShadersAhead(cfg.mapLocalShadersAhead);  // MapLocalShadersAhead (mapinframe): live once installed
        SetCaptureShadowPool(cfg.captureShadowPoolKeep);  // CaptureShadowPoolKeep (maplocal): live once installed
        SetCaptureFsrSkip(cfg.captureFsrCopySkip);        // CaptureFsrCopySkip (maplocal3): live once installed
        SetMapCaptureAnim(cfg.mapCaptureAnimWakeFix);  // MapCaptureAnimWakeFix (menuanim): live once installed
        SetMonitorNativeCache(cfg.monitorNativeCache);  // MonitorNativeCache (dmskip): live (no-op unless MonitorNativeFromWindows is installed)
        SetWaterRebuildSkip(cfg.waterRebuildSkip);    // WaterRebuildSkip (waterskip): live once installed
        HitchLedgerDrain();                                  // ... its slow-frame records into OblivionPerfFix-ledger.csv
        if (g_clothRegHooked) SetClothRegisterLite(cfg.clothRegisterLite);  // ClothRegisterLite: live once installed
        SetClothRegisterRefresh(cfg.clothRegisterLiteRefresh);  // ClothRegisterLiteRefresh: live once installed
        SetEquipRefreshOneSpawn(cfg.equipRefreshOneSpawn);       // EquipRefreshOneSpawn: live once installed
        SetEquipRefreshKeepActor(cfg.equipRefreshKeepActor);     // EquipRefreshKeepActor: live once installed
        SetEquipRefreshKeepCloth(cfg.equipRefreshKeepCloth);     // EquipRefreshKeepCloth (dlgedge): live
        SetAppearanceRefreshCloth(cfg.appearanceRefreshCloth);   // AppearanceRefreshCloth (menucut): live once installed
        SetMenuFigureKeepCloth(cfg.menuFigureKeepCloth);         // MenuFigureKeepCloth (menufigure): live once installed
        SetUnfreezeClothSkip(cfg.unfreezeClothSkip, cfg.unfreezeWalkProbe != 0);  // UnfreezeClothSkip (dlgedge): live once installed
        SetUnfreezeClothCarry(cfg.unfreezeClothCarry);  // UnfreezeClothCarry (dlgclose3): live once installed
        SetClothBuildFar(cfg.clothBuildFar && g_pacingHooked);  // ClothBuildFar (goblin): live once that hook is installed
        SetMenuLoadPreload(cfg.menuLoadPreload);                  // MenuLoadPreload (dlgedge): live
        SetMenuInputContextCache(cfg.menuInputContextCache);      // MenuInputContextCache (mapzero): live
        SetClothBuildDefer(cfg.clothBuildDefer, cfg.clothDeferQuietFrames);  // ClothBuildDefer: live once installed (no-op otherwise)
        if (g_bodiesHooked) SetParallelStaticBodies(ParallelHelpersAllowed(cfg) && cfg.parallelStaticBodies, cfg.parallelStaticBodiesMin);
        SetHelperThreadCaches(cfg.helperThreadCaches);  // no-op when the set-up was not found
        if (g_sceneAddHooked) SetPipelinedSceneAdd(ParallelHelpersAllowed(cfg) && cfg.pipelinedSceneAdd, cfg.pipelinedSceneAddMin);
        SetPipelinedBodyCreation(ParallelHelpersAllowed(cfg) && cfg.pipelinedBodyCreation);  // PipelinedBodyCreation: no-op unless found with ParallelStaticBodies installed
        SetGpuSceneParallelUpload(cfg.gpuSceneParallelUpload);  // GpuSceneParallelUpload: a console variable, set once registered
        SetSeparableSkinAbove4K(cfg.separableSkinAbove4K);    // SeparableSkinAbove4K: r.SSS.Burley.Quality 0 while wider than 4K (game bug fix)
        SetVtStreamingUploads(cfg.vtStreamingUploads);          // VtStreamingUploads: a console variable (0 = the game's)
        SetFoliageDetailTrim(cfg.foliageDetailTrim);            // FoliageDetailTrim: one console variable (0 = the game's)
        SetDirtyTreeQuickInsert(cfg.dirtyTreeQuickInsert);  // no-op unless installed at start-up
        SetBulkIndexInsert(cfg.bulkIndexInsert, cfg.bulkIndexInsertMin, cfg.physicsInternalFlushParallel);  // BulkIndexInsert: no-op unless installed
        SetPhysicsQueueShrinkOnce(cfg.physicsQueueShrinkOnce);  // PhysicsQueueShrinkOnce: no-op unless installed with BulkIndexInsert
        if (g_destroyBatch) SetPhysicsDestroyBatch(cfg.physicsDestroyBatch, cfg.physicsDestroyBatchMin);  // PhysicsDestroyBatch: live once installed
        SetBodyRemovalSpread(cfg.bodyRemovalSpread, cfg.bodyRemovalSpreadPerFrame, cfg.bodyRemovalSpreadMaxFrames,
                             cfg.bodyRemovalSpreadMin, cfg.bodyRemovalSpreadNearM);  // BodyRemovalSpread: no-op unless installed
        SetStreamOutEndPlaySlice(cfg.streamOutEndPlaySlice);  // StreamOutEndPlaySlice: no-op unless installed at start-up
        SetResetLoadersNoFlush(cfg.resetLoadersNoFlush);      // ResetLoadersNoFlush: no-op unless installed at start-up
        SetStartupBarFinish(cfg.startupBarFinish);            // StartupBarFinish: no-op unless installed at start-up
        SetTopicSort(cfg.topicSort);                          // TopicSort: no-op unless installed at start-up
        SetFormCastCache(cfg.formCastCache);                  // FormCastCache: no-op unless installed at start-up
        SetOwnerScanHint(cfg.ownerScanHint);                  // OwnerScanHint: no-op unless installed at start-up
        SetGcMarkPriority(cfg.gcMarkPriority);                // GcMarkPriority (live once installed)
        SetGcPassAfterBusy(cfg.gcPassAfterBusy, relief.osCache);  // GcPassAfterBusy (live once installed; RAM/commit short = never hold)
        SetGcPrepAhead(cfg.gcPrepAhead, cfg.gcPrepAheadMinAgeMs, cfg.gcPrepAheadMaxPerFrame, cfg.gcPrepAheadBudgetUs,
                       cfg.gcPrepAheadWindowMs);  // GcPrepAhead (live once installed)
        SetStreamRegisterGranularity(cfg.streamRegisterGranularity);  // the key (live); applied on the game thread at AddToWorld
        SetStreamInBudget(cfg.streamInBudget);  // StreamInBudget (live); applied on the game thread at AddToWorld
        SetStreamInHeavySkip(cfg.streamInHeavySkipMs, cfg.streamInHeavySkipMax);  // StreamInHeavySkipMs (live; needs StreamInBudget)
        SetNavQueryPriority(cfg.navQueryPriority);  // NavQueryPriority (live); applied on the game thread at AddToWorld
        SetPhysicsSubstepCap(cfg.physicsSubstepCap);  // PhysicsSubstepCap (live); applied on the game thread at AddToWorld
        if (g_lumenNarrowHooked) SetLumenCardsNarrow(cfg.lumenCardsNarrow);  // LumenCardsNarrow: live once installed (render thread forgets on a change)
        if (g_lumenScanHooked) SetLumenScanCull(cfg.lumenScanCull);  // LumenScanCull: live once installed (any change marks every block dirty)
        SetWaterInfoSkip(cfg.waterInfoSkip);  // WaterInfoSkip: live once installed (no-op otherwise)
        SetWaterInfoSpread(cfg.waterInfoSpread, cfg.waterInfoSpreadNearM, cfg.waterInfoSpreadPerFrame, cfg.waterInfoSpreadMaxFrames,
                           cfg.waterInfoSpreadMergeMs);  // WaterInfoSpread: live once installed (no-op otherwise)
        SetWaterInfoAfterCrossing(cfg.waterInfoAfterCrossing, cfg.waterInfoAfterCrossingQuietMs);  // WaterInfoAfterCrossing: live
        SetRepathParallel(cfg.repathParallel, cfg.repathParallelMin, ParallelHelpersAllowed(cfg));  // RepathParallel: live once installed
        SetRepathEarly(cfg.repathEarly);  // RepathEarly: live once installed (no-op otherwise)
        SetMenuCloseCapSkip(cfg.menuCloseCapSkip != 0);  // MenuCloseCapSkip: live once installed (no-op otherwise)
        SetCapSleepSkip(cfg.capSleepSkip, cfg.capSleepSkipMaxMs, cfg.capSleepSkipAddBack);  // CapSleepSkip: live once installed (no-op otherwise)
        SetRepathDefer(cfg.repathDefer, cfg.repathDeferGraceUs, cfg.repathDeferMaxFrames,
                       cfg.repathDeferTolerance);  // RepathDefer: live once installed (no-op otherwise)
        if (g_rigSetup) SetRigSetup(cfg.rigVmHashMemo, cfg.rigLogicMapCache);  // RigVmHashMemo / RigLogicMapCache: live once installed
        if (g_npcBodies) SetNpcBodiesOneLock(cfg.npcBodiesOneLock);  // NpcBodiesOneLock: live once installed
        SetDfAtlasKeep(relief.shared && cfg.dfAtlasKeep ? 2 : cfg.dfAtlasKeep);  // DfAtlasKeep: live once installed (no-op otherwise)
        SetDfSceneKeep(relief.shared ? 0 : cfg.dfObjectBufferKeep, relief.shared || relief.osCache ? 0 : cfg.dfMappingReserve,
                       cfg.dfAddSpread, cfg.dfAddSpreadBudget, cfg.dfAddSpreadNearM);  // S-087 keys: live once installed (no-op otherwise)
        SetRtSceneKeep(relief.shared && cfg.rtSceneBufferKeep ? 2 : cfg.rtSceneBufferKeep);  // RtSceneBufferKeep: live once installed (no-op otherwise); 2 = the game's way
        SetRayTracingBuildBatch(cfg.rayTracingBuildBatch);  // RayTracingBuildBatch: live once installed (no-op otherwise)
        SetOsPageCacheAsyncRelease(cfg.osPageCacheAsyncRelease);  // OsPageCacheAsyncRelease: applied by SetOsPageCache below
        SetOsPageCache(relief.shared ? 0 : cfg.osPageCache, cfg.osPageCacheMB, cfg.osPageCacheTrimSeconds, relief.osCache);  // OsPageCache: no-op unless installed
        // PsoPrecompileFast: no-op unless installed at start-up; faster only while TaskWaitDeadlockGuard is in mode 1 (rule R1,
        // its mode was set above in this same pass)
        ApplyPsoPrecompileFast(cfg.psoPrecompileFast, TaskWaitGuardMode());
        SetPsoPrecompileFastInGameMenus(cfg.psoPrecompileFastInGameMenus);
        SetPsoPrecompileFastBudget(static_cast<float>(cfg.psoPrecompileFastBudgetMs < 1 ? 1 : cfg.psoPrecompileFastBudgetMs),
                                   cfg.psoPrecompileColdQueue < 0 ? 0 : cfg.psoPrecompileColdQueue);
        PsoPrecompileWatchDriver();  // the cold-cache guard's driver-thread reading (no-op unless installed and precompiling)
        SetAnimTeardownParallel(ParallelHelpersAllowed(cfg) ? cfg.animTeardownParallel : 0);    // AnimTeardownParallel: no-op unless installed at start-up
        SetCellBufferPacedEvict(cfg.cellBufferPacedEvict);    // CellBufferPacedEvict: no-op unless installed at start-up
        SetCellBufferEvictDelay(cfg.cellBufferEvictDelayMs);  // CellBufferEvictDelayMs (otunload; public 1.3.0): live
        SetCellEvictSplit(cfg.cellEvictSplit);                // CellEvictSplit (public 1.5.0): live once found (0 when not)
        HdrMenuMonitorTick();                                 // HdrMenuRows: reads Save_Settings.sav once (no-op unless installed)
        SetHdrGamma22(cfg.hdrGamma22, cfg.hdrGamma22White);   // HdrGamma22 (trade-off): live (no-op unless installed)
        HdrGammaMonitorTick();                                // ... fits a curve the game thread asked for
        SetPhysicsPushParallel(ParallelHelpersAllowed(cfg) ? cfg.physicsPushParallel : 0, cfg.physicsPushMin);  // PhysicsPushParallel: no-op unless installed
        if (g_navmeshFound) SetNavmeshBuildNoBusyWait(cfg.navmeshBuildNoBusyWait);
        if (g_busyWaitFound) SetBusyWaitFlagCheck(cfg.busyWaitFlagCheck);
        if (g_creatureAnimFound) SetCreatureAnimPreload(cfg.creatureAnimPreload);
        if (g_fxBoxFound) SetInventoryEffectsBoxFix(cfg.inventoryEffectsBoxFix);
        if (g_gpuSceneHooked) SetGpuSceneKeepCapacityEnabled(cfg.gpuSceneKeepCapacity && !relief.shared);
        SetResidencyFresh(cfg.residencyFreshNew);  // ResidencyFreshNew (live once installed)
        SetTransientHeapKeep(cfg.transientHeapKeepMB, relief.upload);                 // TransientHeapKeepMB: live once installed, the same rule
        SetScreenshotReadbackKeep(cfg.screenshotReadbackKeep != 0, relief.upload);   // ScreenshotReadbackKeep: live
        if (g_poolKeepHooked) {  // GpuPoolKeepMB: live; MemoryRelief / VRAM tight = give back
            const int keepNow = GpuPoolKeepBudgetNow(cfg.gpuPoolKeepMB, relief.upload);
            SetGpuPoolKeep(keepNow);
            if (g_poolSpareHooked) SetGpuPoolSpare(cfg.gpuPoolSpareAhead, keepNow, cfg.gpuPoolSpareQuietMs);  // live, inside the keep's budget
        }
        if (g_allocTrimHooked) {
            SetAllocatorTrim(cfg.commandAllocatorTrim, cfg.allocatorTrimWindowSeconds);
            SetAllocatorTrimCopyFloor(cfg.allocatorTrimCopyFloor);
            SetImmediateAllocatorLists(cfg.commandAllocatorTrim ? cfg.immediateAllocatorLists : 0);
            SetCopyAllocatorShare(cfg.copyAllocatorShare, false, cfg.allocatorTrimCopyFloor);
            AllocatorTrimTick();
        }
        // WaterCapture* and NavLinkFast: live once installed (no-ops otherwise)
        SetWaterCaptureFsrSkip(cfg.waterCaptureFsrSkip);
        SetWaterCaptureNoRhiFlush(cfg.waterCaptureNoRhiFlush);
        SetWaterCaptureNoOcclusionWait(cfg.waterCaptureNoOcclusionWait);
        SetWaterCaptureFastMeshScan(cfg.waterCaptureFastMeshScan);
        if (g_navLinkHooked) SetNavLinkFast(cfg.navLinkFast);
        // SaveBytesBulk / SaveThumbnailAsync / SaveRefIdIndex: live once installed (lab: with SaveStallTimers)
        const bool saveTimers = false;
        if (g_saveBytesHooked) SetSaveBytes(cfg.saveBytesBulk, saveTimers, cfg.saveThumbnailAsync, cfg.saveBytesBulkRead);
        if (g_saveRefIdHooked) SetSaveRefIdIndex(cfg.saveRefIdIndex, saveTimers);
        if (g_saveDataHooked) SetSaveDataBulk(cfg.saveDataBulk, saveTimers);
        if (g_saveInflateHooked) SetSaveInflate(cfg.saveInflateParallel, saveTimers);
        // The stats lines read our own counters only: no call from here into a game function that takes a lock. A round can
        // come before the game's systems exist or after they are gone, and a call that faults inside a game lock leaves the
        // lock held for ever (statsfix, 2026-12-22: a lab line's Wwise query hung the game's start).
        if (cfg.statsIntervalSeconds > 0 && seconds % cfg.statsIntervalSeconds == 0) {
            LogAtmosphereStats();
            LogRdgSubmitStats();
            LogFrameFenceStats();
            LogClothConfigStats();
            if (g_frozenClothHooked) LogFrozenClothStats();
            if (g_fadeInHooked) LogNpcFadeInStats();
            LogCollisionPrepareStats();
            if (g_destroyBatch) LogPhysicsDestroyBatchStats();
            LogBodyRemovalSpreadStats();  // no-op unless installed (the lab logs every 5 s instead)
            LogStreamOutEndPlaySliceStats();  // StreamOutEndPlaySlice (no line when no level was removed)
            LogResetLoadersNoFlushStats();    // ResetLoadersNoFlush (no line when not called)
            LogStartupBarFinishStats();       // StartupBarFinish (no line when no finish loop ran)
            LogTopicSortStats();              // TopicSort (no line when no topic list was sorted)
            LogFormCastCacheStats();          // FormCastCache (no line when no table was filled)
            LogOwnerScanHintStats();          // OwnerScanHint (no line when no walk ran)
            LogParallelFileReadsStats();      // ParallelFileReads (no line when nothing was read since the last)
            LogGcPassAfterBusyStats();        // GcPassAfterBusy (no line when no timer pass fell due)
            LogGcPrepAheadStats();            // GcPrepAhead (no line when nothing happened)
            LogMenuCloseCapSkipStats();       // MenuCloseCapSkip (no line without a new close message)
            LogCapSleepSkipStats();           // CapSleepSkip (no line when no wait was shortened)
            LogGcMarkPriorityStats();         // GcMarkPriority (no line when no GC pass ran)
            StreamGranLogStats();         // StreamRegisterGranularity (no-op unless active)
            if (g_lumenNarrowHooked) LogLumenCardsNarrowStats();  // LumenCardsNarrow (no line when nothing ran)
            if (g_lumenScanHooked) LogLumenScanCullStats(false);  // LumenScanCull (no line when nothing ran; MISMATCH lines of the proof)
            LogRepathParallelStats();     // RepathParallel (no line when nothing ran)
            LogPairReleaseOnceStats();    // PairReleaseOnce (no line unless the count changed)
            if (g_rigSetup) LogRigSetupStats();
            if (g_npcBodies) LogNpcBodiesOneLockStats();
            LogRtSceneKeepStats();
            LogDfAtlasKeepStats();        // DfAtlasKeep (no line unless the atlas was re-created or kept)
            LogDfSceneKeepStats();        // DfObjectBufferKeep / DfMappingReserve / DfAddSpread (no line when nothing happened)
            LogGpuPoolKeepStats();        // GpuPoolKeepMB (no line when nothing was kept)
            LogLoadPeakDrainStats();      // LoadPeakDrain / UploadPageScreenRelease (no line unless pages were drained)
            LogLoadMoveStats();           // LoadingScreenKeepsMoving (no line unless a loading screen came)
            LogUploadPageStats();         // UploadPagePreGrow (no line unless a page was made, by the game or ahead)
            LogGpuPoolSpareStats();       // GpuPoolSpareAhead (no line when no pool was made)
            LogResidencyFreshStats();     // ResidencyFreshNew (no line when nothing was tracked)
            LogRayTracingBuildBatchStats();
            LogWaterCaptureStats();
            LogWaterInfoSkipStats();  // WaterInfoSkip (no line unless the count changed)
            LogWaterInfoSpreadStats();  // WaterInfoSpread (no line unless the count changed)
            LogMapPopupSpreadStats();   // MapPopupSpread (no line unless a map list was seen since the last one)
            LogMenuLoadKeepStats();     // MenuLoadKeep (no line unless a game-thread load was seen)
            LogGpuMenuShotStats();      // GpuMenuShot (no line unless something happened)
            LogMenuGpuWarmStats();      // MenuGpuWarm (no line unless something happened)
            LogMenuOldHintStats();      // MenuOldHintDrop (no line unless something happened)
            LogMenuUnusedPageStats();   // MenuUnusedPageDrop (no line unless something happened)
            LogMenuPrebuildStats();     // MenuPrebuildLoad (no line unless something happened)
            LogMenuPageAheadStats();    // MenuPageAhead (no line unless something happened)
            LogSettingsPagesStats();    // SettingsPagesSpread (no line unless a settings page was opened)
            LogSlateCloseStats();       // SlateCloseFast (no line unless panels went)
            if (g_navLinkHooked) LogNavLinkFastStats();
            LogEditorIdLookupGuardStats();
            LogTrapTargetGuardStats();
            LogHorseFadeGuardStats();
            LogStarlightWorldChangeFixStats();
            LogStarlightOthersStats();
            LogStarlightLoadFixStats();
            LogPersuasionSubtitleFixStats();
            LogGhostRemainsFixStats();
            LogPersuasionWheelResetFixStats();
            LogDialogueWeaponShadowFixStats();
            LogPersuasionReturnLineFixStats();
            LogMapTitleFixStats();
            LogBowSneakAttackFixStats();
            LogGateParentStateStats();  // GateParentStateFix (a line when a gate chain was corrected)
            LogStuckEffectLookStats();
            LogSwitchLookRestoreStats();  // SwitchLookRestoreFix (a line once a status-effect switch was seen)
            LogSwitchLookApplyStats();  // SwitchLookApplyFix (a line once a switch's start was watched)
            LogWorldSoundPositionStats();
            LogSwimSoundPositionStats();
            LogArrowHitSoundFixStats();
            LogAutosaveFollowsMenuStats();
            LogSaveThumbLeftoverStats();
            LogMenuShotRebindStats();
            LogHavokPickWarningGuardStats();
            WaterVolumeDryGroundTick();  // WaterVolumeDryGroundFix (a line when its count grew)
            LogFrameGenCrashGuardStats();
            LogObjectReplaceGuardStats();
            LogTaskWaitGuardStats();
            LogFrameGenAsyncComputeState();
            LogFrameGenCameraInfoStats();
            LogFrameGenPacingStats();
            LogFrameGenOffRaceFixStats();
            LogHdrGammaStats();       // HdrGamma22 (no-op unless it wrote)
            LogHdrMenuBackgroundStats();  // HdrMenuBackground (no-op unless it converted)
            LogHdrSaveThumbnailStats();   // HdrSaveThumbnail (no-op unless a save's picture passed)
            LogDisplayModeCacheStats();
            LogDisplayNativeStats();  // MonitorNativeFromWindows (no-op unless installed)
            LogImageResizeStats();
            LogVramCounterFixStats();  // VramCounterFix (no-op unless the counter was read)
            LogReadbackConvertStats();
            LogScreenshotParallelStats();
            LogStringTableMemoStats();  // StringTableMemo (no line unless a string table path was asked)
            LogItemSortMemoStats();     // ItemSortMemo (no line unless a container list was built)
            LogItemTileFastStats();     // ItemTileFast (no line unless a container list was built)
            LogMapIconBuildOnceStats();  // MapIconBuildOnce (no line unless a map marker build ran in an open block)
            LogPreviewRefreshOnceStats();  // MenuPreviewRefreshOnce (no line unless a menu page was opened with the key on)
            LogMapOpenSplitStats();      // MapOpenSplit (no line unless an open was split or decided with the key on)
            LogCaptureFsrSkipStats();     // CaptureFsrCopySkip (no line unless a scene capture was drawn)
            LogTransientHeapKeepStats();  // TransientHeapKeepMB (no line when nothing was kept)
            LogCaptureShadowPoolStats();  // CaptureShadowPoolKeep (no line unless a scene capture met the world view's shadow texture)
            LogMapOpenPageFirstStats();  // MapOpenPageFirst (no line unless the player menu was shown for the map or the quest log)
            LogPauseOpenPageFirstStats();  // PauseOpenPageFirst (no line unless the pause or help menu was opened)
            LogMapLocalCaptureStats();   // MapLocalCapture keys (no line unless a count changed)
            LogMapCaptureAnimStats();    // MapCaptureAnimWakeFix (no line unless a count changed)
            LogWaterRebuildSkipStats();  // WaterRebuildSkip (no line unless a visibility callback or a rebuild ran)
            LogSlotClickPayloadCopyStats();
            LogOsPageCacheStats();
            LogPsoPrecompileStats();
            LogAnimTeardownParallelStats();
            LogCellBufferPacedEvictStats();
            LogSeparableSkinAbove4KStats();
            LogVtStreamingUploadsStats();
            LogFocusRestoreStats();
            LogQuestMenuGamepadAFixStats();
            LogHudWeaponIconFixStats();
            LogGpuWasteSkipStats();        // SkyCaptureSpread, LandscapeRtRefitSkip, EngineAsyncComputeOff (nothing while all are 0)
            LogFgCopySkipStats();          // FgCopySkip (nothing while it is 0 or no frame is generated)
            LogNaniteReadbackTrimStats();  // NaniteReadbackTrim (nothing while it is 0)
            LogDeepWaterBedStats();        // DeepWaterBedSkip (nothing while it is 0)
            LogWaterRaySortStats();        // WaterRaySortGroups (nothing while it is 0 or no rays are sorted)
            LogRtDeadTrimStats();          // RtDeadInstanceTrim (nothing while it is 0 or without ray tracing)
            LogRayHitCloudShadeStats();    // RayHitCloudShade (nothing while it is 0 or without ray tracing)
            LogRayHitSunReachStats();      // RayHitSunReach (nothing while it is 0 or the water is not ray traced)
            LogLightShaftSkipStats();      // LightShaftZeroSkip (nothing while it is 0)
            LogRayTracedLeavesStats();     // RayTracedLeavesFix (no line unless meshes were loaded with the key on)
            LogWaterReflectionFogStats();  // WaterReflectionFogFix (no line unless water was reflected with the key on)
            LogMenuOpenFlashStats();
            if (g_physAnimHooked) LogPhysAnimNoEmptyLockStats();
            LogRigTraceReuseStats();
            LogWaterLineGateStats();
            LogRigImportTemplateStats();
            LogCellEvictSplitStats();  // CellEvictSplit (a line when steps ran)
            LogPerceptionLosPrefetchStats();  // PerceptionLosPrefetch (no line when no round ran)
            LogFarPawnMoveStats();  // FarPawnMoveHalfRate / FarHorseMove (no line when nothing qualified)
            LogCreatePreloadStats();  // CreatePreload (no line when nothing waited)
            LogRiddenHorseRemovalStats();  // RiddenHorseRemovalFix (a line when a ridden horse was removed)
            LogEffectShaderAfterLoadStats();  // EffectShaderAfterLoadFix (a line when a played-out shader was kept off)
            LogPairedRefStats();      // PairedRefLoadedGuard (a line when its skip count changed)
            LogGoneCmdStats();        // GoneObjectCommandGuard (a line when its skip count changed)
            LogTaskMapGuardStats();   // TaskMapReadGuard (a line when its skip count changed)
            LogPadBluetoothStats();   // PadBluetoothFix (a line when an error count changed)
            LogImpactPreloadStats();  // ImpactPreload (a line when its state or count changed)
            LogRowPreloadStats();     // RowPreload (a line when its counts changed)
            LogCreateAheadStats();    // CreateAhead (a line when its counts changed)
            LogCellObjectPreloadStats();  // CellObjectPreload (a line when its counts changed)
            LogOldWindowNullShowSkipStats();  // OldWindowNullShowSkip (after a minute, then every 15 minutes)
            LogOtFrameTrimStats();    // OtFrameTrim (no line when the frame-start sleep did not run)
            LogLooseMissCacheStats(); // LooseMissCache (no line when nothing was answered from memory)
            LogMenuFileCacheStats();  // MenuFileCache (no line when no menu file was read or copied)
            LogOldRowsSlimStats();    // OldRowsSlim (no line when no container menu was read)
            LogPowerAttackAnimKeepStats();  // PowerAttackAnimKeep (no line when no file was left loaded)
            LogRiderBindGuardStats();       // RiderBindGuard (no line unless a horse item was cleared)
            LogFurnitureStandUpStats();     // FurnitureStandUpFix (no line unless a character was asked about at sit state 5)
            LogWeaponCameraStateStats();    // WeaponCameraStateFix (no line unless the camera was reset)
            LogGamepadListHoverFixStats();  // GamepadListHoverFix (no line unless the count changed)
            LogBowZoomReturnFixStats();     // BowZoomReturnFix (no line unless the count changed)
            LogNoMonitorCrashFixStats();    // NoMonitorCrashFix (no line unless a check acted)
            LogArmsAfterSwimStats();        // ArmsAfterSwimFix (no line unless an after-swim arm blend ran)
            LogSceneClockCarryStats();      // SceneClockCarry (a line when the clock was taken from the game's value)
            LogListRowStaleHighlightFixStats();  // ListRowStaleHighlightFix (no line unless the count changed)
            LogCompassMountedHeadingStats();  // CompassMountedHeadingFix (a line when the counts changed)
            LogHorseTurnDeadBandStats();      // HorseTurnDeadBand (a line when the counts changed)
            LogInventoryScriptWalkStats();  // InventoryScriptWalkFix (no line unless a walk was restarted)
            LogFlowOverlapsOnceStats();      // FlowOverlapsOnce (no line when no adoption batched)
            LogHeadCancelNoWaitStats();       // HeadCancelNoWait (no line unless a head build was not waited for)
            LogPrePlacedRecordGuardStats();  // PrePlacedRecordGuard (no line unless an adoption met a missing record)
            LogChaosMaxPayloadSizeLive();
            LogStreamChurnStats();
            LogAllocatorTrimStats();
            LogNpcPacingStats();
            LogClothRegisterStats();
            LogAppearanceRefreshClothStats();
            LogMenuFigureStats();
            LogEquipRefreshOneSpawnStats();
            LogUnfreezeClothStats();
            LogClothFarStats();       // ClothBuildFar (a line when its counts changed)
            LogClothBuildDeferStats();
            LogParallelStaticBodiesStats();
            LogPipelinedSceneAddStats();
            LogPipelinedBodyCreationStats();
            LogBusyWaitStats();
            LogDirtyTreeQuickInsertStats();
            LogBulkIndexInsertStats();
            LogPhysicsPushStats();
            LogPhysicsFlushStats();
            LogInstanceClearStats();
            LogMemoryStats();
            CrashReportLogStats();
            LogGpuPassMarkersStats();
            LogViewRenameGuardStats();
            LogDoorDiagStats();
            LogFadeVtFlushStats();
            LogStreamBehindLoadingStats();
        }
    }
}

void Init(const char* loadedVia, bool proxyOk, LoadStage requested)
{
    static std::atomic<bool> done{false};
    if (done.exchange(true)) return;

    // version.dll may also be loaded by helper processes (crash reporter etc.): only patch the game. The Steam build is
    // the tested one; the Xbox / PC Game Pass build (Binaries\WinGDK) is compiled separately and supported
    // experimentally: every fix checks its own code and stays off where it does not match.
    const std::wstring exeName = FileName(ModulePath(nullptr));
    const bool steamExe = _wcsicmp(exeName.c_str(), L"OblivionRemastered-Win64-Shipping.exe") == 0;
    const bool gamePassExe = _wcsicmp(exeName.c_str(), L"OblivionRemastered-WinGDK-Shipping.exe") == 0;
    if (!steamExe && !gamePassExe) return;

    // One instance per process, even when installed both as version.dll and as an OBSE64 plugin.
    wchar_t mutexName[64];
    swprintf_s(mutexName, L"Local\\OblivionPerfFix.%lu", GetCurrentProcessId());
    if (CreateMutexW(nullptr, FALSE, mutexName) && GetLastError() == ERROR_ALREADY_EXISTS) return;

    const std::wstring dir = Directory(ModulePath(g_self));
    g_iniPath = dir + L"\\OblivionPerfFix.ini";
    const Config cfg = LoadConfig(g_iniPath.c_str());  // before the log opens: [General] LogFile decides whether it does
    LogOpen((dir + L"\\OblivionPerfFix.log").c_str(), 2, cfg.logFile);  // the last two sessions stay as .1.log and .2.log
    Log("OblivionPerfFix " OPF_VERSION OPF_RELEASE_SUFFIX " loaded as %s in %s", loadedVia,
        steamExe ? "the Steam build (OblivionRemastered-Win64-Shipping.exe)"
                 : "the Xbox / PC Game Pass build (OblivionRemastered-WinGDK-Shipping.exe, experimental)");
    if (!proxyOk) Log("warning: could not resolve all System32\\version.dll exports");
    CustomIniReport(true);  // OblivionPerfFixCustom.ini: found or not, and each setting it overrides

    {
        // How the game runs: Windows version, or Wine + host OS + route (Proton / CrossOver), so reports identify themselves. The
        // launch route (version.dll or OBSE, Steam or Game Pass) is the "loaded as" line above.
        const WineHostInfo host = WineHostFacts();
        unsigned osMajor, osMinor, osBuild;
        HostWindowsVersion(&osMajor, &osMinor, &osBuild);
        char hostLine[400];
        FormatHostLine(host, osMajor, osMinor, osBuild, ReadHostEnv(), hostLine, sizeof hostLine);
        Log("%s", hostLine);
        g_rdgBatchHostOff = RdgSubmitBatchOffOnHost(cfg.rdgSubmitBatchMacOff, host);
    }
    LARGE_INTEGER initStart;
    QueryPerformanceCounter(&initStart);

    GameModule game;
    if (!InitGameModule(game)) {
        Log("unexpected game module layout: nothing patched");
        return;
    }
    Log("game exe: TimeDateStamp 0x%08X, SizeOfImage 0x%X", game.timeDateStamp, game.sizeOfImage);
    NoteGameBuild(game);
    // The load stage (obseparity): version.dll = in DllMain; the OBSE64 route is checked here, before our own threads start:
    // before WinMain only on the process's first thread with no thread started in the exe yet (engine, task graph, RHI).
    LoadStage stage = requested;
    if (requested != LoadStage::InDllMain) {
        const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
            game.base + reinterpret_cast<const IMAGE_DOS_HEADER*>(game.base)->e_lfanew);
        const ThreadCensus c = TakeThreadCensus(game.base, game.sizeOfImage, game.base + nt->OptionalHeader.AddressOfEntryPoint);
        stage = c.ok ? ClassifyLoadStage(c.currentIsEntry, c.exeThreads) : LoadStage::Late;
        std::string others;
        for (const auto& o : c.others) others += (others.empty() ? "" : ", ") + std::to_string(o.second) + " " + o.first;
        Log("[stage] load stage: %s; %s, %d other engine thread(s) started in the exe, %d thread(s) in all (others by start module: %s)",
            LoadStageName(stage), !c.ok ? "thread snapshot failed" : c.currentIsEntry ? "called on the main thread" : "NOT called on the main thread",
            c.exeThreads, c.threads, others.empty() ? "none" : others.c_str());
        for (const auto& t : c.exeStarts)
            Log(t.rva ? "[stage] thread started in the exe at exe+0x%X, %lld ms after the process%s" : "[stage] a thread whose start could not be read (%X), %lld ms after the process%s: counted", t.rva, static_cast<long long>(t.createdMs),
                t.crash ? ": the engine's crash-reporting thread (made by the exe's static set-up; not counted)" : "");
    } else {
        Log("[stage] load stage: %s", LoadStageName(stage));
    }
    SetLoadStage(stage);
    // Start-up-only fixes install in DllMain and before WinMain (our audit of every start-up gate, 2026-11-21: every target they
    // patch first runs in PreInit or later; the two exceptions, IndirectArgBufferPool's already registered variable and
    // OsPageCache's live allocator thunks, check CurrentLoadStage() themselves). A late load keeps them off.
    const bool beforeGameCode = stage == LoadStage::InDllMain || stage == LoadStage::BeforeWinMain;
    if (!beforeGameCode)
        Log("[stage] loaded late: the start-up-only fixes stay off (each says so below; installed as version.dll they work)");
    // PluginPrefetch (gapfix; S-058): a low-priority thread reads the active plugin files once into the file cache (it runs
    // after DllMain returns, long before the old engine loads them). First, so it has the longest head start.
    StartPluginPrefetch(cfg.pluginPrefetch);
    // MenuFilePrefetch (s050first; S-050 / S-051): a low-priority thread reads the loose menu files (Data\Menus) once, so the
    // first open of each menu reads them from the file cache (start-up; its own thread, small: ~1.3 MB).
    StartMenuFilePrefetch(cfg.menuFilePrefetch);
    // Diagnostics only: an exception handler that writes UE's GPU crashes (DRED and memory) to the log.
    if (cfg.gpuCrashReport) OPF_INSTALL("GpuCrashReport", InstallGpuCrashReport());
    else if (LogEnabled()) Log("[gpucrash] GPU crash report disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    SetGpuCrashIniPath(g_iniPath.c_str());
    // GpuMemoryRecord (diagnostics, default off): the D3D12 heaps and resources made and freed, for the GPU crash report's
    // page-fault address; set before the game's code runs (its device is made later, through the exe's imports).
    if (cfg.gpuMemoryRecord) OPF_INSTALL("GpuMemoryRecord", InstallGpuMemoryRecord(g_iniPath.c_str()));
    {
        // GpuPassMarkers: render pass names for DRED / AMD's tools (two call sites; the variable is set once the device exists)
        wchar_t ctl[MAX_PATH] = L"";
        if (cfg.gpuPassMarkers || ctl[0]) OPF_INSTALL("GpuPassMarkers", InstallGpuPassMarkers(cfg.gpuPassMarkers ? cfg.gpuPassMarkers : 1, ctl));
    }
    const bool waterProbe = false;
    // CrashReport: where a crash happens, to OblivionPerfFix-crash.txt (an exception handler first in the list, which never
    // handles anything; the exe's TerminateProcess and PostQuitMessage imports; a watchdog thread). After the handlers above,
    // so that it sees every exception first. HangReport installs at the end of Init (it needs NpcCreationPacing's state).
    if (cfg.crashReport) OPF_INSTALL("CrashReport", InstallCrashReport(dir.c_str(), beforeGameCode));
    else Log("[crash] CrashReport off in OblivionPerfFix.ini (takes a restart to switch on)");
    CrashReportLogSystem();  // the report summary's system line, once (Windows build, CPU, RAM; the GPU line follows when known)
    // WaterInfoSkip (and the lab's WaterInfoProbe) need the water-info render's game-thread detour.
    const bool waterGt = waterProbe || cfg.waterInfoSkip != 0;
    // WaterCaptureFsrSkip / NoRhiFlush / NoOcclusionWait / FastMeshScan: the water-info render's entry and the four sites,
    // written only before game code runs, when any key is on (lab: or WaterInfoProbe); then live.
    // CaptureFsrCopySkip shares the FSR slot's hook.
    if (waterGt || cfg.waterCaptureFsrSkip || cfg.waterCaptureNoRhiFlush || cfg.waterCaptureNoOcclusionWait || cfg.waterCaptureFastMeshScan || cfg.captureFsrCopySkip) {
        if (OPF_INSTALL("WaterCaptureFsrSkip", InstallWaterCapture(beforeGameCode, waterGt))) {
            // WaterInfoSkip (waterinfo; public 1.3.0): checks its layout reads in the detoured UpdateWaterInfoRendering; then live.
            OPF_INSTALL("WaterInfoSkip", InstallWaterInfoSkip(beforeGameCode, cfg.waterInfoSkip, WaterInfoGtSite(), g_iniPath.c_str()));
            SetWaterCaptureFsrSkip(cfg.waterCaptureFsrSkip);
            SetWaterCaptureNoRhiFlush(cfg.waterCaptureNoRhiFlush);
            SetWaterCaptureNoOcclusionWait(cfg.waterCaptureNoOcclusionWait);
            SetWaterCaptureFastMeshScan(cfg.waterCaptureFastMeshScan);
        }
    } else Log("[water] water-info capture keys off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CaptureFsrCopySkip (maplocal3, S-051): no colour copy for FSR 3 in scene captures it does not upscale; start-up only, then live.
    if (cfg.captureFsrCopySkip) {
        if (OPF_INSTALL("CaptureFsrCopySkip", InstallCaptureFsrSkip(FsrPreAlphaHooked(), FsrPreAlphaHooked() != nullptr))) SetCaptureFsrSkip(cfg.captureFsrCopySkip);
    } else Log("[capfsr] CaptureFsrCopySkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterInfoSpread (waterspread; public 1.3.0, port130k): water-info updates spread over frames / merged (its own call site in
    // UWaterSubsystem::Tick, independent of the capture keys); start-up only, then live.
    // WaterInfoAfterCrossing (waterlate, S-003) shares that call site: set first, so the site is installed when only it is on.
    SetWaterInfoAfterCrossing(cfg.waterInfoAfterCrossing, cfg.waterInfoAfterCrossingQuietMs);
    OPF_INSTALL("WaterInfoSpread", InstallWaterInfoSpread(beforeGameCode, cfg.waterInfoSpread, cfg.waterInfoSpreadNearM, cfg.waterInfoSpreadPerFrame,
                           cfg.waterInfoSpreadMaxFrames, cfg.waterInfoSpreadMergeMs));
    // ViewRenameGuard: the view rename guard (UE-217692). Placed before the game's code runs (two entry detours), then switched
    // live by the ini; RdgParallelTranslate's frame fence is only used while it repairs.
    if (const int mode = ViewGuardMode(cfg); mode > 0) {
        if (!beforeGameCode) Log("[view] view rename guard: can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("ViewRenameGuard", InstallViewRenameGuard(mode))) {
            g_viewGuardHooked = true;
        }
    } else Log("[view] view rename guard disabled in OblivionPerfFix.ini (switch it on before starting the game)");

    if (cfg.boneUploadStores) ApplyBoneUploadFix();
    else Log("[bone] disabled in OblivionPerfFix.ini");
    // Installed only if enabled at startup; afterwards the ini switches it on and off live.
    if (cfg.atmosphereDirtyFilter) {
        ApplyAtmosphereDirtyFix();
        SetAtmosphereLightFastPathEnabled(cfg.atmosphereLightFastPath);
        SetAtmosphereLightCloudPathEnabled(cfg.atmosphereLightCloudPath);
    } else Log("[atm] disabled in OblivionPerfFix.ini");
    // The site is always located so the ini can switch the fix live.
    if (FindRdgParallelTranslateSite()) {
        // Parallel translate needs the descriptor heap guard (an early build crashed without it).
        if (!OPF_INSTALL("RdgParallelTranslate", InstallDescriptorHeapGuard())) SetRdgParallelTranslateAllowed(false);
        // ... and, the buffer-pool defragmentation pause (translate_defrag_guard.cpp).
        if (!FindPoolDefragSwitch()) SetRdgParallelTranslateAllowed(false);
        // RdgFrameFence: with the frame fence, buffer defragmentation keeps running
        // while parallel translate is on, only while ViewRenameGuard is installed and on. The detour is only placed when wanted.
        if (FrameFenceWanted(cfg) && FindFrameFence()) OPF_INSTALL("RdgFrameFence", InstallFrameFence(beforeGameCode));
        else if (cfg.rdgFrameFence && !FrameFenceWanted(cfg))
            Log("[rdg] frame fence not used: ViewRenameGuard (ViewRenameGuard) is off or not installed, so buffer defragmentation "
                "stays paused while translating");
        SetRdgUseFrameFence(FrameFenceWanted(cfg));
        // The submission hooks can only be installed now; afterwards the ini switches batching live.
        if (g_rdgBatchHostOff && cfg.rdgSubmitBatch > 0)
            Log("[rdg] submit batching off: running under Wine on %s (a Mac report showed full-screen colour flashes with batching): "
                "one submission per command list, as the game does; RdgSubmitBatchMacOff=0 keeps batching",
                WineHostFacts().hostKnown ? "macOS (Darwin)" : "a host system that could not be read, so on the safe side");
        else if (cfg.rdgSubmitBatch <= 0) Log("[rdg] submit batching disabled in OblivionPerfFix.ini (takes a restart to enable)");
        else if (!OPF_INSTALL("RdgSubmitBatch", InstallRdgSubmitBatching(!beforeGameCode))) Log("[rdg] submit batching not available: parallel translate keeps its GPU cost");
        // Automatic mode (2) waits for the monitor thread's first look at the GPU (dxgi.dll cannot be loaded here).
        SetRdgParallelTranslateEnabled(cfg.rdgParallelTranslate == 1);
        SetRdgSubmitBatch(RdgParallelTranslateActive() ? RdgSubmitBatchEffective(cfg.rdgSubmitBatch, g_rdgBatchHostOff) : 0, cfg.rdgSubmitMaxAgeUs);
    }
    // Installed only if enabled at startup; afterwards the ini switches it on and off live.
    if (cfg.clothConfigCache) ApplyClothConfigFix(beforeGameCode);
    else Log("[cloth] disabled in OblivionPerfFix.ini");
    // FrozenClothStretchFix (a game bug fix) and NpcFadeInNoRebuild: one call / one function entry each, written only
    // before game code runs, and only if enabled at startup; afterwards the ini switches them on and off live.
    if (cfg.frozenClothStretchFix) {
        g_frozenClothHooked = OPF_INSTALL("FrozenClothStretchFix", InstallFrozenClothStretchFix(beforeGameCode));
        if (g_frozenClothHooked) SetFrozenClothStretchFix(true);
    } else Log("[frozencloth] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.npcFadeInNoRebuild) {
        g_fadeInHooked = OPF_INSTALL("NpcFadeInNoRebuild", InstallNpcFadeInNoRebuild(beforeGameCode));
        if (g_fadeInHooked) SetNpcFadeInNoRebuild(true);
    } else Log("[fadein] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // PrepareCollisionBehindLoadingScreen runs from the fade-to-game hook (two vtable slots), installed only if the fix is enabled at startup and its
    // game code is found; afterwards the ini switches it on and off live.
    if (cfg.prepareCollisionBehindLoadingScreen) {
        if (FindCollisionPrepare() && OPF_INSTALL("PrepareCollisionBehindLoadingScreen", InstallFadeHook())) {
            g_collisionHooked = true;
            SetCollisionPrepareEnabled(true);
        }
    } else Log("[collision] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // NameLookupCrashGuard (a crash guard, not a speed-up): installed only if enabled at startup; afterwards the ini switches it live.
    if (cfg.editorIdLookupGuard) ApplyEditorIdLookupGuard();
    else Log("[edid] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // TrapCrashGuard (a crash guard, not a speed-up): installed only if enabled at startup; afterwards the ini switches it live.
    if (cfg.trapCrashGuard) ApplyTrapTargetGuard();
    else Log("[trap] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // HorseFadeCrashGuard (a crash guard for a game bug, not a speed-up): an entry jump in the reference destructor, written
    // only before game code runs and only if on at start-up; afterwards the ini switches it live.
    if (cfg.horseFadeCrashGuard) {
        if (!beforeGameCode) Log("[horsefade] crash guard: can only be installed at start-up (loaded late here), not installed");
        else OPF_INSTALL("HorseFadeCrashGuard", ApplyHorseFadeGuard());
    } else Log("[horsefade] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // StarlightWorldChangeFix (a game bug fix: the player's Light spell shines again after a door or world change): an entry
    // jump in the old engine's pawn-arrival handler, written only before game code runs and only if on at start-up; then live.
    if (cfg.starlightWorldChangeFix) {
        if (!beforeGameCode) Log("[starlight] can only be installed at start-up (loaded late here), not installed");
        else OPF_INSTALL("StarlightWorldChangeFix", ApplyStarlightWorldChangeFix());
    } else Log("[starlight] StarlightWorldChangeFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // StarlightLoadFix (a game bug fix: the player's Light spell stays lit after a save load): an entry jump in the status-effect
    // start handler, the stop handler's tail jump and the load callback's add call, written only before game code runs and only if
    // on at start-up; then live.
    if (cfg.starlightLoadFix) {
        if (!beforeGameCode) Log("[starlight-load] can only be installed at start-up (loaded late here), not installed");
        else OPF_INSTALL("StarlightLoadFix", ApplyStarlightLoadFix());
    } else Log("[starlight-load] StarlightLoadFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // DialogueSubtitlesSettingFix was removed after 2.0.0 (#57: it followed the old engine's Oblivion.ini bool
    // bDialogueSubtitles instead of the in-game Subtitle Visibility option, which the game already obeys): an old ini that
    // still holds the key gets one log line, nothing is installed.
    if (cfg.dialogueSubtitlesSettingFixObsolete >= 0)
        Log("[dlgsub] DialogueSubtitlesSettingFix=%d in OblivionPerfFix.ini is obsolete and ignored (removed: the game follows "
            "its own Subtitle Visibility option); nothing installed",
            cfg.dialogueSubtitlesSettingFixObsolete);
    // BowSneakAttackFix (a game bug fix that changes damage back to the intended value): two calls in the OblivionThread's
    // code, written only before game code runs and only if on at start-up; afterwards the ini switches it live.
    if (cfg.bowSneakAttackFix) {
        if (!beforeGameCode) Log("[bowsneak] can only be installed at start-up (loaded late here), not installed");
        else if (ApplyBowSneakAttackFix()) SetBowSneakAttackFixEnabled(true);
    } else Log("[bowsneak] BowSneakAttackFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // GateParentStateFix (S-113: an Oblivion gate or its map marker enabled although the main quest has not opened it): SetDisabled's
    // entry, the HUD map-marker loop's disabled test and the HUD update's vtable slot, written only before game code runs and
    // only if on at start-up; then live.
    if (cfg.gateParentStateFix) {
        if (OPF_INSTALL("GateParentStateFix", InstallGateParentStateFix(beforeGameCode))) SetGateParentStateFix(true);
    } else Log("[gateparent] GateParentStateFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // AutosaveFollowsMenu (a game bug fix: no autosave the menu's options say not to make): two calls in the
    // OblivionThread's code, written only before game code runs and only if on at start-up; afterwards the ini switches it live.
    if (cfg.autosaveFollowsMenu) {
        if (!beforeGameCode) Log("[autosave] can only be installed at start-up (loaded late here), not installed");
        else if (ApplyAutosaveFollowsMenu()) SetAutosaveFollowsMenuEnabled(true);
    } else Log("[autosave] AutosaveFollowsMenu off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SaveThumbLeftoverFix (a game bug fix: a save made in a menu leaves its thumbnail binding on the menus' screenshot
    // service): two calls redirected, only before game code runs and only if on at start-up; afterwards the ini switches it live.
    if (cfg.saveThumbLeftoverFix) {
        if (OPF_INSTALL("SaveThumbLeftoverFix", InstallSaveThumbLeftoverFix(beforeGameCode))) SetSaveThumbLeftoverFix(true);
    } else Log("[thumbleft] SaveThumbLeftoverFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuShotRebindFix (a game bug fix: opening a container leaves the menus' screenshot service bound twice to the engine's
    // screenshot delegate): one call redirected, only before game code runs and only if on at start-up; then live.
    if (cfg.menuShotRebindFix) {
        if (OPF_INSTALL("MenuShotRebindFix", InstallMenuShotRebindFix(beforeGameCode))) SetMenuShotRebindFix(true);
    } else Log("[shotrebind] MenuShotRebindFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MonitorNativeFromWindows / FullscreenAllResolutions: one call redirected / one jump changed, only if on at
    // startup (before the game first reads its display metrics on the version.dll route).
    SetMonitorNativeCache(cfg.monitorNativeCache);  // before the first rebuild (start-up's ~29 rebuilds use it too)
    if (cfg.monitorNativeFromWindows) OPF_INSTALL("MonitorNativeFromWindows", InstallMonitorNativeFromWindows());
    else Log("[display] MonitorNativeFromWindows off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.fullscreenAllResolutions) OPF_INSTALL("FullscreenAllResolutions", InstallFullscreenAllResolutions());
    else Log("[display] FullscreenAllResolutions off in OblivionPerfFix.ini (takes a restart to switch on)");
    // HavokPickWarningGuard (a freeze guard, not a speed-up): installed only if enabled at startup; afterwards the ini switches it live.
    if (cfg.havokPickWarningGuard) ApplyHavokPickWarningGuard();
    else Log("[picks] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterVolumeDryGroundFix (S-122, #64, PR #75: swimming and splashes on dry ground inside a water volume): the physics
    // volumes' inside test in their vtable slots. Installed only if enabled at start-up; afterwards the ini switches it live.
    if (cfg.waterVolumeDryGroundFix) {
        if (OPF_INSTALL("WaterVolumeDryGroundFix", InstallWaterVolumeDryGroundFix())) SetWaterVolumeDryGroundFix(true);
    } else Log("[drywater] WaterVolumeDryGroundFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // FrameGenCrashGuard (a crash guard in AMD's FidelityFX library, not a speed-up): installed when the game loads the library, if
    // enabled at startup; afterwards the ini switches it live.
    if (cfg.frameGenCrashGuard) WatchFrameGenLibrary(beforeGameCode);
    else Log("[fg] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // ObjectReplaceCrashGuard (a crash guard for a game bug, not a speed-up): installed only if enabled at startup; afterwards the ini
    // switches it live (0 = the game's way: the fatal error).
    if (cfg.objectReplaceGuard && !beforeGameCode) Log("[replace] crash guard: can only be installed at start-up (loaded late here), not installed");
    else if (cfg.objectReplaceGuard) {
        SetObjectReplaceGuardMode(cfg.objectReplaceGuard);
        ApplyObjectReplaceGuard();
    } else Log("[replace] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // TaskWaitDeadlockGuard (a guard against a game deadlock, not a speed-up): one vtable slot of the task graph, written only
    // before game code runs (the task graph starts early); afterwards the ini switches the mode live (0 = the game's wait).
    // OBSE64 calls the plugin before WinMain (from its hook of the CRT's command-line call, findings promote2 / boottriage): the
    // task graph starts later (FEngineLoop::PreInit), so the guard installs there as in DllMain (obseparity); only a late load
    // (the stage check above) keeps the game's own wait, and then PsoCompileThreadPool is not applied either.
    if (cfg.taskWaitDeadlockGuard && !beforeGameCode)
        Log("[taskwait] TaskWaitDeadlockGuard not installed: it can only be installed at start-up; loaded late, the game's own "
            "wait is kept, and PsoCompileThreadPool is not applied either");
    else if (cfg.taskWaitDeadlockGuard) OPF_INSTALL("TaskWaitDeadlockGuard", InstallTaskWaitGuard(cfg.taskWaitDeadlockGuard));
    else Log("[taskwait] TaskWaitDeadlockGuard off (takes a restart to switch on)");
    // PsoCompileThreadPool: two console variables located always (no patching); the pool size is written once, here, and only
    // with the guard above installed in mode 1 (UE treats the size as constant; the pool alone runs into the deadlock).
    if (FindPsoCompileThreadPool()) SetPsoCompileThreadPool(cfg.psoCompileThreadPool, cfg.psoCompileThreadPoolPriority);
    // IndirectArgBufferPool: one console variable's int, written here (before the exe's static initialisers register it, long
    // before the RHI starts); version.dll route only.
    SetIndirectArgBufferPool(cfg.indirectArgBufferPool, beforeGameCode);
    // ParallelFileReads: the engine's container reader (one vtable slot, and its ServiceNotify) replaced when the key is >= 2 at
    // start-up; either route (the reader thread fetches the slot at every call). Live afterwards.
    OPF_INSTALL("ParallelFileReads", InstallParallelFileReads(cfg.parallelFileReads));
    // FrameGenAsyncCompute: a console variable the game registers during its start-up, set by a short-lived thread as soon as it exists
    // (before the renderer and frame generation start). Start-up only.
    if (cfg.frameGenAsyncCompute) ApplyFrameGenAsyncCompute(beforeGameCode);
    else Log("[fgasync] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // FrameGenCameraInfo (optional, for AMD's ML frame generation: SDK 2.x DLLs, or the driver's with AMD's 3.1.4 DLL): installed at
    // start-up only if enabled; afterwards the ini switches it live.
    if (cfg.frameGenCameraInfo) ApplyFrameGenCameraInfo(beforeGameCode);
    else Log("[fgcam] off in OblivionPerfFix.ini (optional; takes a restart to switch on)");
    // FrameGenPacingTuning (optional, for AMD's 3.1.4 or SDK 2.x DLLs): watches the library's load at start-up whatever the setting (the hook
    // remembers the swap chain context and logs each context's provider), so the ini can switch the tuning live; 0 leaves the
    // game's pacing untouched.
    ApplyFrameGenPacingTuning(beforeGameCode, cfg.frameGenPacingTuning);
    // FrameGenOffRaceFix (S-076): acts in the same ffxConfigure redirection; live from here on
    PrepareFrameGenLateOnCheck();  // the late "on" check's RHI thread fence (pattern only; mode 2 and the counts need it)
    SetFrameGenOffRaceFix(cfg.frameGenOffRaceFix);
    if (!cfg.frameGenOffRaceFix) Log("[fgrace] FrameGenOffRaceFix off in OblivionPerfFix.ini (live)");
    // DisplayModeCache: installed only if enabled at startup (one import-slot write, safe at any time); afterwards the ini
    // switches it live. If the loader has not filled the slot yet, the monitor thread installs it a little later.
    if (cfg.displayModeCache) {
        const int r = ApplyDisplayModeCache(true);
        if (r > 0) g_displayHooked = true;
        else if (r < 0) g_displayRetries = 30;
    } else Log("[display] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuScreenshotFilter: installed only if enabled at startup; afterwards the ini switches it live.
    if (cfg.screenshotFilterFast) g_resizeHooked = ApplyImageResizeFix(beforeGameCode);
    else Log("[resize] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // VramCounterFix (game bug): the "Show VRAM" counter's two query calls redirected, only if on at start-up (as the
    // other fixes: 0 at start-up leaves the game's code untouched); afterwards the ini switches it live.
    if (cfg.vramCounterFix) {
        if (ApplyVramCounterFix(beforeGameCode)) SetVramCounterFix(true);
    } else Log("[vram] VramCounterFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ScreenshotReadbackConvert: installed only if enabled at startup; afterwards the ini switches it live (0 / 1 / 2 = verify).
    if (cfg.screenshotReadbackConvert) {
        if (ApplyReadbackConvertFix(beforeGameCode)) SetReadbackConvertMode(cfg.screenshotReadbackConvert);
    } else Log("[readback] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // OsPageCache: installed only if enabled at startup (the lab trace installs it too); afterwards the ini switches it live.
    const int osTrace = 0;
    if (cfg.osPageCache || osTrace) {
        if (OPF_INSTALL("OsPageCache", InstallOsPageCache(beforeGameCode, Directory(g_iniPath).c_str(), osTrace)))
        {
            SetOsPageCacheAsyncRelease(cfg.osPageCacheAsyncRelease);
            SetOsPageCache(cfg.osPageCache, cfg.osPageCacheMB, cfg.osPageCacheTrimSeconds, false);
        }
    } else Log("[oscache] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // PsoPrecompileFast: SetBatchMode's entry detour, installed only if enabled at startup and only with TaskWaitDeadlockGuard
    // installed above (rule R1, user decision 2026-11-11, issue 51: without the guard the game's own pace); afterwards the
    // ini switches it live, and the guard's mode decides too (faster only in mode 1).
    if (cfg.psoPrecompileFast && !PsoPaceInstall(true, TaskWaitGuardMode()))
        Log("[pso] PsoPrecompileFast not installed: the game's own shader precompile pace, because TaskWaitDeadlockGuard is not "
            "installed (%s) and the faster pace without it can run into the game's task-wait freeze (issue 51)",
            !beforeGameCode ? "loaded late, after the game's threads started" : !cfg.taskWaitDeadlockGuard ? "TaskWaitDeadlockGuard=0"
                                                                             : "unavailable, see the [taskwait] line");
    else if (cfg.psoPrecompileFast) {
        SetPsoPrecompileFastBudget(static_cast<float>(cfg.psoPrecompileFastBudgetMs < 1 ? 1 : cfg.psoPrecompileFastBudgetMs),
                                   cfg.psoPrecompileColdQueue < 0 ? 0 : cfg.psoPrecompileColdQueue);
        if (OPF_INSTALL("PsoPrecompileFast", InstallPsoPrecompileFast(beforeGameCode))) ApplyPsoPrecompileFast(true, TaskWaitGuardMode());
    } else Log("[pso] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ScreenshotParallel: installed only if enabled at startup; afterwards the ini switches it live.
    if (cfg.screenshotParallel) {
        if (ApplyScreenshotParallelFix(beforeGameCode)) SetScreenshotParallel(cfg.screenshotParallel);
    } else Log("[shotpar] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // SlotClickPayloadCopy (S-085): installed only if enabled at startup (after ScreenshotParallel: the lab mode 4 uses its pool);
    // afterwards the ini switches it live.
    if (cfg.slotClickPayloadCopy) {
        if (OPF_INSTALL("SlotClickPayloadCopy", InstallSlotClickPayloadCopy(beforeGameCode))) SetSlotClickPayloadCopy(cfg.slotClickPayloadCopy);
    } else Log("[slotclick] SlotClickPayloadCopy off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RestoreFsrAfterAltTab (a bug fix, not a speed-up): installed only if enabled at startup; afterwards the ini switches it live.
    // HudWeaponIconFix (a game bug fix: after a load with a weapon equipped the HUD's weapon slot showed the fist, because
    // the old engine's two icon messages are handled in the other order). Three calls in the game's code, start-up only;
    // then live.
    if (cfg.hudWeaponIconFix) {
        if (!beforeGameCode) Log("[hudweapon] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("HudWeaponIconFix", ApplyHudWeaponIconFix())) SetHudWeaponIconFixEnabled(cfg.hudWeaponIconFix);
    } else Log("[hudweapon] HudWeaponIconFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterReflectionFogFix (waterfog, S-153, #123; a game bug fix): the distance haze on the water's ray-traced reflections, so the bow
    // and trees leave no dark copies in the reflection of far hills. One call in Lumen's reflection tracer, start-up only; then live.
    if (cfg.waterReflectionFogFix) {
        if (OPF_INSTALL("WaterReflectionFogFix", InstallWaterReflectionFog(beforeGameCode))) {
            SetWaterReflectionFog(cfg.waterReflectionFogFix);
            SetWaterReflectionRayTraced(cfg.waterReflectionRayTraced);
        }
    } else Log("[waterfog] WaterReflectionFogFix off in OblivionPerfFix.ini (takes a restart to switch on)%s", cfg.waterReflectionRayTraced ? ": WaterReflectionRayTraced does nothing without it" : "");
    // WaterFarTrees, RayHitSunReach and WaterReflectionSkyLight (S-153 / S-157): far trees and far land for the ray traced water, hills farther
    // than 1 km that shade it, and the sky's light where its rays hit. Only with WaterReflectionFogFix on and WaterReflectionRayTraced not 0 at this point: else not one byte of the game is
    // changed for them (render/water_far_start.cpp). Then live, both ways.
    StartWaterFar(beforeGameCode, cfg);
    // RayTracedLeavesFix (leafrepair, S-157; a game bug fix): the ray tracing copies of about two dozen kinds of trees get leaves again as
    // they load. One instruction in UStaticMesh::Serialize; read at start only: a mesh that is loaded keeps what it got.
    if (cfg.rayTracedLeavesFix) OPF_INSTALL("RayTracedLeavesFix", InstallRayTracedLeaves(beforeGameCode, g_iniPath.c_str()));
    else Log("[leaves] RayTracedLeavesFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.restoreFsrAfterAltTab) g_focusHooked = ApplyFocusRestoreFix(beforeGameCode);
    else Log("[focus] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // QuestMenuGamepadAFix (a game bug fix: in the Quests menu the gamepad's A button reached only one of "Activate Quest"
    // and "Skip to Current Step", which one changing between visits). One instruction in the game's code, start-up only;
    // then live.
    if (cfg.questMenuGamepadAFix) {
        if (!beforeGameCode) Log("[questpad] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("QuestMenuGamepadAFix", ApplyQuestMenuGamepadAFix()))
            SetQuestMenuGamepadAFixEnabled(cfg.questMenuGamepadAFix);
    } else Log("[questpad] QuestMenuGamepadAFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuOpenFlashFix (issue #5, game bug): installed only if enabled at start-up (after RestoreFsrAfterAltTab, whose
    // console-variable offsets it reuses); afterwards the ini switches it live. A late load logs it as not installed.
    bool menuFlashHooked = false;
    if (cfg.menuOpenFlashFix) {
        menuFlashHooked = OPF_INSTALL("MenuOpenFlashFix", InstallMenuOpenFlashFix(beforeGameCode));
        if (menuFlashHooked) SetMenuOpenFlashFix(true);
    } else Log("[menuflash] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuCloseExposureFix (issue #40, pull request #79, game bug): the camera manager's SetViewTarget in its vtable slots and
    // the call of the view's pre-exposure update. Lab builds install it always (live A/B); public: only if on at start-up; then live.
    const bool menuExposureInstall = cfg.menuCloseExposureFix;
    if (menuExposureInstall) {
        if (OPF_INSTALL("MenuCloseExposureFix", InstallMenuCloseExposureFix(beforeGameCode))) SetMenuCloseExposureFix(cfg.menuCloseExposureFix);
    } else Log("[menuexp] MenuCloseExposureFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuGpuWarm (S-108): the card kept busy while a player menu closes, so its clock is up when the world returns. Uses
    // MenuOpenFlashFix's per-frame hook. Lab builds install it always (live A/B); public: only if on at start-up; then live.
    const bool gpuWarmInstall = cfg.menuGpuWarm != 0;
    if (gpuWarmInstall) {
        if (OPF_INSTALL("MenuGpuWarm", InstallMenuGpuWarm(beforeGameCode, menuFlashHooked))) SetMenuGpuWarm(cfg.menuGpuWarm, cfg.menuGpuWarmSignals);
    } else Log("[gpuwarm] MenuGpuWarm off in OblivionPerfFix.ini (takes a restart to switch on)");
    // LumenKeepArrayCapacity and UploadMemoryKeep (traversal stutter): installed only if enabled at startup; afterwards the ini switches them live.
    if (cfg.lumenKeepArrayCapacity) {
        g_lumenHooked = ApplyLumenKeepCapacityFix(beforeGameCode);
        if (g_lumenHooked) {
            SetLumenKeepCapacityEnabled(true);
            SetLumenGroupsPrior(cfg.lumenGroupsPrior, LumenPriorSpareMB(cfg));
        }
    } else Log("[lumen] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.uploadMemoryKeep) {
        g_uploadHooked = ApplyUploadMemoryKeepFix(beforeGameCode);
        if (g_uploadHooked) SetUploadMemoryKeep(true, cfg.uploadMemoryKeepFrames, cfg.uploadPagesToKeep, cfg.uploadReleaseRampFrames);  // UploadPagePreGrow raises the floor at the first monitor tick
    } else Log("[upload] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // GpuPoolKeepMB: the texture and buffer pools' 20-frame clean-up calls, only if > 0 at start-up; then the budget is live.
    if (cfg.gpuPoolKeepIniMB != cfg.gpuPoolKeepMB)
        Log("[poolkeep] GpuPoolKeepMB=%d in OblivionPerfFix.ini is outside 0..4096: using %d", cfg.gpuPoolKeepIniMB, cfg.gpuPoolKeepMB);
    if (cfg.gpuPoolKeepMB > 0) {
        g_poolKeepHooked = OPF_INSTALL("GpuPoolKeepMB", InstallGpuPoolKeep(beforeGameCode));
        if (g_poolKeepHooked) SetGpuPoolKeep(cfg.gpuPoolKeepMB);
    } else Log("[poolkeep] GpuPoolKeepMB=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    // TransientHeapKeepMB (maplocal3, S-051): the transient heaps' clean-up, only if > 0 at start-up; then the size is live.
    if (cfg.transientHeapKeepMB) OPF_INSTALL("TransientHeapKeepMB", InstallTransientHeapKeep(beforeGameCode));
    else Log("[heapkeep] TransientHeapKeepMB=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    // ResidencyFreshNew (s089fix): BeginTrackingObject replaced before the D3D12 device exists (start-up only, then live).
    OPF_INSTALL("ResidencyFreshNew", InstallResidencyFresh(beforeGameCode, cfg.residencyFreshNew));
    // GpuPoolSpareAhead: CreateNewPool's vtable slot, only if on at start-up and GpuPoolKeepMB is installed (its budget); then live.
    if (cfg.gpuPoolSpareAhead && g_poolKeepHooked) {
        g_poolSpareHooked = OPF_INSTALL("GpuPoolSpareAhead", InstallGpuPoolSpare(beforeGameCode));
        if (g_poolSpareHooked) SetGpuPoolSpare(true, cfg.gpuPoolKeepMB, cfg.gpuPoolSpareQuietMs);
    } else if (cfg.gpuPoolSpareAhead) Log("[poolspare] GpuPoolSpareAhead needs GpuPoolKeepMB (its budget): not installed");
    else Log("[poolspare] GpuPoolSpareAhead=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    // LoadPeakDrain / UploadPageScreenRelease: the fast allocator's page release in RHIEndFrame, only if on at start-up (then live)
    if (cfg.loadPeakDrain || cfg.uploadPageScreenRelease) OPF_INSTALL("LoadPeakDrain", InstallLoadPeakDrain(beforeGameCode));
    else Log("[loaddrain] LoadPeakDrain=0 and UploadPageScreenRelease=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    // UploadPagePreGrow (and the probe UploadPageScreenRelease reads): the fast allocator's page request, only if on at start-up
    if (cfg.uploadPagePreGrow || cfg.uploadPageScreenRelease) {
        if (g_uploadHooked) {
            if (OPF_INSTALL("UploadPagePreGrow", InstallUploadPageAhead(beforeGameCode, cfg.uploadPagePreGrow != 0)) && cfg.uploadPagePreGrow)
                SetUploadPagePreGrow(true, cfg.uploadPagePreGrowTarget, cfg.uploadPagePreGrowQuietMs, cfg.uploadPageStats != 0, false);
        } else Log("[upage] UploadPagePreGrow / UploadPageScreenRelease need UploadMemoryKeep (its page floor): not installed");
    } else Log("[upage] UploadPagePreGrow=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    // GpuSceneKeepCapacity: installed always (the policy logs the game's own resizes too); the ini switches the keeping live.
    g_gpuSceneHooked = ApplyGpuSceneKeepCapacityFix(beforeGameCode);
    if (g_gpuSceneHooked) SetGpuSceneKeepCapacityEnabled(cfg.gpuSceneKeepCapacity);
    // CommandAllocatorTrim: installed always (it counts the allocators in flight); the ini switches the trimming live.
    g_allocTrimHooked = OPF_INSTALL("CommandAllocatorTrim", InstallAllocatorTrim(beforeGameCode));
    if (g_allocTrimHooked) {
        SetAllocatorTrim(cfg.commandAllocatorTrim, cfg.allocatorTrimWindowSeconds);
        SetAllocatorTrimCopyFloor(cfg.allocatorTrimCopyFloor);
        SetImmediateAllocatorLists(cfg.commandAllocatorTrim ? cfg.immediateAllocatorLists : 0);
        SetCopyAllocatorShare(cfg.copyAllocatorShare, false, cfg.allocatorTrimCopyFloor);
    }
    // CmdMemPregrow: uses those hooks' pool access; runs later, from their once-a-second tick (the key: start-up only).
    SetCmdMemPregrow(cfg.cmdMemPregrow, g_allocTrimHooked, beforeGameCode, cfg.cmdMemGiveBackHeadroomMB, g_iniPath.c_str());
    // PhysicsFlushParallel and PhysicsTreeTimeSlicing's adaptive copy slice: two entry detours (the flush and the physics step), placed if either fix is
    // enabled at startup (or when switched on later); the ini switches both live.
    if (cfg.physicsFlushParallel || cfg.physicsTreeTimeSlicing) {
        g_flushTried = true;
        g_flushHooked = OPF_INSTALL("PhysicsInternalFlushParallel", InstallPhysicsFlush(beforeGameCode));
        if (g_flushHooked) SetPhysicsFlushParallel(cfg.physicsFlushParallel, cfg.physicsFlushMinChanges);
    }
    // InstanceClearReserve: one call redirected if enabled at startup (four bytes, written only before the game's code runs); live after.
    if (cfg.instanceClearReserve) {
        g_clearHooked = OPF_INSTALL("InstanceClearReserve", InstallInstanceClearReserve(beforeGameCode));
        if (g_clearHooked) SetInstanceClearReserve(true);
    } else Log("[instances] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // PhysicsTreeTimeSlicing: console variables, located always, set while the ini switch is on (the copy slice through the step hook).
    if (FindChaosTimeSlicing()) {
        g_chaosFound = true;
        SetChaosTimeSlicing(cfg.physicsTreeTimeSlicing, cfg.physicsSliceIterations, cfg.physicsSliceCopyKB, cfg.physicsSliceAdaptive);
    }

    // NpcCreationPacing: installed only if enabled at startup (vtable slots); afterwards the ini switches it live (switching it off
    // runs the backlog at once).
    if (cfg.npcCreationPacing) {
        g_pacingHooked = OPF_INSTALL("NpcCreationPacing", InstallNpcPacing());
        if (g_pacingHooked)
            SetNpcPacing(true, cfg.pacingBudgetMs, cfg.pacingMinDistance, cfg.pacingMaxLagFrames, cfg.pacingUseSlack, cfg.pacingFlowWait,
                         cfg.pacingFlowWaitFrames);
        if (g_pacingHooked) SetNpcPacingFadeAware(cfg.pacingFadeAware);
        if (g_pacingHooked) SetNpcPacingOwnerWalk(cfg.pacingOwnerWalk);  // PacingOwnerWalk (mkusm, PR #25): live
        if (g_pacingHooked) SetNpcPacingHairActor(cfg.pacingHairActor);  // PacingHairActor: live
        if (g_pacingHooked) SetNpcPacingLeanFlowDrain(cfg.pacingLeanFlowDrain);  // PacingLeanFlowDrain: live
        if (g_pacingHooked) SetNpcPacingFlowProgress(cfg.pacingFlowProgress);  // PacingFlowProgress: live
        if (g_pacingHooked) SetNpcPacingGateBounds(cfg.pacingGateBoundFrames, cfg.pacingGateCalmMs, cfg.pacingGateNearM, cfg.pacingGateFadeHoldMs);
        if (g_pacingHooked) SetNpcPacingGateDueHold(cfg.pacingGateDueHold);  // PacingGateDueHold: live
        if (g_pacingHooked) SetNpcPacingBaseGate(cfg.pacingBaseGate);  // PacingBaseGate: live
        // FadeInUnseen: one rel32 in the fade tick's caller, written at start-up only when != 0; then live. The same hook
        // carries the lab fade hold of PacingBaseGate (PacingGateFadeHoldMs, gate2; rev96e F10: installed for it only when
        // the key is set at start-up).
        const bool fadeHook = cfg.fadeInUnseen != 0;
        if (g_pacingHooked && fadeHook && OPF_INSTALL("FadeInUnseen", InstallFadeInUnseen(beforeGameCode)))
            SetFadeInUnseen(cfg.fadeInUnseen, cfg.fadeInUnseenWindowMs);
        // PacingGateShownHoldMs (hold2; public 1.5.0): the fade applier's entry, start-up only when > 0 (not after a late load:
        // the log says so), then live
        if (g_pacingHooked && cfg.pacingGateShownHoldMs > 0) {
            if (OPF_INSTALL("PacingGateShownHoldMs", InstallShownHold(beforeGameCode))) SetShownHold(cfg.pacingGateShownHoldMs, cfg.pacingGateShownHoldEnd);
        } else if (g_pacingHooked) {
            Log("[shownhold] PacingGateShownHoldMs off in OblivionPerfFix.ini (takes a restart to switch on)");
        }
    } else Log("[pacing] disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // ClothRegisterLite: installed only if != 0 at startup and only as version.dll (the cloth component's native function table is
    // read when the engine registers the class); afterwards the ini switches it live. The lab's ClothRegisterSkip uses the same
    // hooks: either key installs them.
    const bool clothHooks = cfg.clothRegisterLite != 0;
    if (clothHooks) {
        g_clothRegHooked = OPF_INSTALL("ClothRegisterSkip", InstallClothRegisterSkip(beforeGameCode));
        if (g_clothRegHooked) SetClothRegisterLite(cfg.clothRegisterLite);
        if (g_clothRegHooked) SetEquipRefreshKeepCloth(cfg.equipRefreshKeepCloth);  // EquipRefreshKeepCloth (dlgedge): then live
        // ClothRegisterLiteRefresh: the equipment-slot refresh's calls redirected, only if on at start-up; then live.
        if (cfg.clothRegisterLiteRefresh) {
            if (g_clothRegHooked && OPF_INSTALL("ClothRegisterLiteRefresh", InstallClothRegisterRefresh())) SetClothRegisterRefresh(cfg.clothRegisterLiteRefresh);
        } else Log("[clothreg] ClothRegisterLiteRefresh off in OblivionPerfFix.ini (takes a restart to switch on)");
        // AppearanceRefreshCloth (menucut, S-051): RefreshAppearance's refresh call patched, only if on at start-up; then live.
        if (cfg.appearanceRefreshCloth) {
            if (g_clothRegHooked && OPF_INSTALL("AppearanceRefreshCloth", InstallAppearanceRefreshCloth(beforeGameCode)))
                SetAppearanceRefreshCloth(cfg.appearanceRefreshCloth);
        } else Log("[clothreg] AppearanceRefreshCloth off in OblivionPerfFix.ini (takes a restart to switch on)");
        // MenuFigureKeepCloth (menufigure, S-051 / S-071): the same call, and the cloth proxy's own functions; only if on at start-up.
        const bool figureWanted = cfg.menuFigureKeepCloth != 0;
        if (figureWanted) {
            if (OPF_INSTALL("MenuFigureKeepCloth", InstallMenuFigure(beforeGameCode, g_clothRegHooked))) {
                SetMenuFigureKeepCloth(cfg.menuFigureKeepCloth);
            }
        } else Log("[menufigure] MenuFigureKeepCloth off in OblivionPerfFix.ini (takes a restart to switch on)");
    } else {
        Log("[clothreg] off in OblivionPerfFix.ini (takes a restart to switch on)");
        if (cfg.menuFigureKeepCloth) Log("[menufigure] MenuFigureKeepCloth off: needs ClothRegisterLite=3");
    }
    // ClothBuildDefer: RecreateClothSimulationProxy's entry, OnUnregister's vtable slot (in front of ClothRegisterLite's hook,
    // installed above) and the two Blueprint readers, only if on at start-up (version.dll route); then live. It defers
    // only while NpcCreationPacing runs.
    if (cfg.clothBuildDefer) {
        if (OPF_INSTALL("ClothBuildDefer", InstallClothBuildDefer(beforeGameCode))) SetClothBuildDefer(true, cfg.clothDeferQuietFrames);
    } else Log("[clothdefer] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ParallelStaticBodies: one call redirected and its helper threads started, only if enabled at startup (as version.dll); afterwards
    // the ini switches it live.
    if (cfg.parallelStaticBodies && ParallelHelpersAllowed(cfg)) {
        g_bodiesHooked = OPF_INSTALL("ParallelStaticBodies", InstallParallelStaticBodies(beforeGameCode, cfg.parallelStaticBodiesThreads, cfg.parallelStaticBodiesMin));
        if (g_bodiesHooked) SetParallelStaticBodies(true, cfg.parallelStaticBodiesMin);
    } else if (cfg.parallelStaticBodies)
        Log("[bodies] ParallelStaticBodies with PipelinedSceneAdd and PipelinedBodyCreation kept off: %u usable logical processors (needs %d, ParallelMinProcessors)", UsableLogicalProcessors(), cfg.parallelMinProcessors);
    else Log("[bodies] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ParallelStaticBodies and PhysicsFlushParallel's helper threads: the game allocator's per-thread caches (located always; the ini switches it live).
    if (FindHelperThreadCaches()) SetHelperThreadCaches(cfg.helperThreadCaches);
    // DirtyTreeQuickInsert: three calls redirected, only if enabled at startup; afterwards the ini switches it live.
    if (cfg.dirtyTreeQuickInsert) {
        if (OPF_INSTALL("DirtyTreeQuickInsert", InstallDirtyTreeQuickInsert(beforeGameCode))) SetDirtyTreeQuickInsert(true);
    } else Log("[bodies] dirty-tree quick insert off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PhysicsPushParallel: five calls redirected and its helper threads started, only if on at startup; afterwards the ini switches it
    // live (0 off, 1 batch + parallel, 2 batch only). Before BulkIndexInsert,
    // whose lab timer detours ForEachProxy's entry (PhysicsPushParallel checks that entry and calls it through the call site).
    if (cfg.physicsPushParallel && ParallelHelpersAllowed(cfg)) {
        if (OPF_INSTALL("PhysicsPushThreads", InstallPhysicsPush(beforeGameCode, cfg.physicsPushThreads, cfg.physicsPushMin))) {
            SetPhysicsPushParallel(ParallelHelpersAllowed(cfg) ? cfg.physicsPushParallel : 0, cfg.physicsPushMin);
        }
    } else if (cfg.physicsPushParallel)
        Log("[push] PhysicsPushParallel kept off: %u usable logical processors (needs %d, ParallelMinProcessors)", UsableLogicalProcessors(), cfg.parallelMinProcessors);
    else Log("[push] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ShaderScreenAfterDriverChange (game bug): installed only if on at start-up (the decision is made once, early).
    if (cfg.shaderScreenAfterDriverChange) ApplyShaderScreenAfterDriverChange(beforeGameCode, dir.c_str());
    else Log("[shaderscreen] ShaderScreenAfterDriverChange off in OblivionPerfFix.ini (takes a restart to switch on)");
    // Diagnostic HitchLedger: installed only if on at startup (the tick-group entry detour, before BulkIndexInsert, whose lab
    // probe times the same entry; the frame-end sync call; read-only counters); afterwards the ini switches recording live.
    if (cfg.hitchLedger) {
        if (OPF_INSTALL("HitchLedger", InstallHitchLedger(beforeGameCode, dir.c_str(), g_pacingHooked))) SetHitchLedger(true, cfg.hitchLedgerMs);
        // Diagnostic TickSplit (HitchLedgerTickSplit): the tick task's ExecuteTick call, the tickables' Tick call and
        // UWorld::Tick's calls, installed only if on at start-up (then the ini switches it live; off = nothing installed).
        const bool tickHooks = cfg.hitchLedgerTickSplit;
        if (tickHooks && OPF_INSTALL("HitchLedgerTickSplit", InstallTickSplit(beforeGameCode, dir.c_str()))) SetTickSplit(cfg.hitchLedgerTickSplit);
    }
    // Diagnostic DoorDiag: installed only if on at startup (two entry detours, one vtable slot); its timeline needs
    // NpcCreationPacing's frame hook.
    if (cfg.doorDiag) {
        if (!g_pacingHooked) Log("[doordiag] NpcCreationPacing's frame hook is not installed: no loading-screen timeline");
        if (OPF_INSTALL("DoorDiag", InstallDoorDiag(beforeGameCode))) SetDoorDiagEarlyStream(cfg.doorDiagEarlyStream);
    }
    // FadeVtFlushSkip (off by default): installed only if on at startup (two .rdata slots of the fade-in's flush timer
    // delegate); afterwards the ini switches it live.
    if (cfg.fadeVtFlushSkip) {
        if (OPF_INSTALL("FadeVtFlushSkip", InstallFadeVtFlushSkip())) SetFadeVtFlushSkip(true);
    }
    // StreamBehindLoadingScreen: the gate-arming detour, only if on at startup (it also needs the fade-to-game hook's search and
    // NpcCreationPacing's frame hook); afterwards the ini switches it live.
    if (cfg.streamBehindLoading) {
        if (!g_pacingHooked) Log("[streamload] NpcCreationPacing's frame hook is not installed: not installed");
        else if (OPF_INSTALL("StreamBehindLoadingScreen", InstallStreamBehindLoading(beforeGameCode, cfg.unfreezeBehindLoading != 0))) {
            SetStreamBehindLoading(true);
            SetDrawBehindLoading(cfg.drawBehindLoading);  // DrawBehindLoadingScreen: from the first transition (then live)
        }
    } else Log("[streamload] StreamBehindLoadingScreen off in OblivionPerfFix.ini (takes a restart to switch on)");
    // AnimTeardownParallel: three calls redirected, only if not 0 at startup; afterwards the ini switches it live.
    if (cfg.animTeardownParallel && ParallelHelpersAllowed(cfg)) {
        if (OPF_INSTALL("AnimTeardownParallel", InstallAnimTeardownParallel(beforeGameCode))) SetAnimTeardownParallel(ParallelHelpersAllowed(cfg) ? cfg.animTeardownParallel : 0);
    } else if (cfg.animTeardownParallel)
        Log("[anim] AnimTeardownParallel kept off: %u usable logical processors (needs %d, ParallelMinProcessors)", UsableLogicalProcessors(), cfg.parallelMinProcessors);
    // BulkIndexInsert (and 31b): DirtyTreeQuickInsert's three call sites (installed here also when DirtyTreeQuickInsert is off) and entry detours, only if
    // either key is on at startup; afterwards the ini switches both live.
    // PhysicsQueueShrinkOnce rides on the same catch-up detour (installed with it when its key is on at startup).
    if (cfg.bulkIndexInsert || cfg.physicsInternalFlushParallel || cfg.physicsQueueShrinkOnce
    ) {
        if (OPF_INSTALL("BulkIndexInsert", InstallBulkIndexInsert(beforeGameCode))) {
            SetBulkIndexInsert(cfg.bulkIndexInsert, cfg.bulkIndexInsertMin, cfg.physicsInternalFlushParallel);
            SetPhysicsQueueShrinkOnce(cfg.physicsQueueShrinkOnce);
        }
    } else Log("[bulk] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PipelinedSceneAdd: installed with ParallelStaticBodies (start-up), then the ini switches it live.
    if (cfg.parallelStaticBodies && ParallelHelpersAllowed(cfg)) {
        g_sceneAddHooked = OPF_INSTALL("PipelinedSceneAdd", InstallPipelinedSceneAdd(beforeGameCode, cfg.pipelinedSceneAddMin));
        if (g_sceneAddHooked) SetPipelinedSceneAdd(ParallelHelpersAllowed(cfg) && cfg.pipelinedSceneAdd, cfg.pipelinedSceneAddMin);
        // PipelinedBodyCreation: rides on ParallelStaticBodies's (and 28b's) hooks; located with them, then the ini switches it live.
        if (g_bodiesHooked && FindPipelinedBodyCreation()) SetPipelinedBodyCreation(ParallelHelpersAllowed(cfg) && cfg.pipelinedBodyCreation);
    }
    // NavmeshBuildNoBusyWait: one byte, located always; the ini switches it live.
    if (FindNavmeshBuildNoBusyWait()) {
        g_navmeshFound = true;
        SetNavmeshBuildNoBusyWait(cfg.navmeshBuildNoBusyWait);
    }
    // BusyWaitFlagCheck: one byte per busy-wait put-back, located always; the ini switches it live.
    if (FindBusyWaitFlagCheck()) {
        g_busyWaitFound = true;
        SetBusyWaitFlagCheck(cfg.busyWaitFlagCheck);
    }
    // InventoryEffectsBoxFix: one byte in the inventory's list-hover setter, located always; the ini switches it live.
    if (FindInventoryEffectsBoxFix()) {
        g_fxBoxFound = true;
        SetInventoryEffectsBoxFix(cfg.inventoryEffectsBoxFix);
    }
    // CreatureAnimPreload: one byte in the creature queue step, located always; the ini switches it live.
    if (FindCreatureAnimPreload()) {
        g_creatureAnimFound = true;
        SetCreatureAnimPreload(cfg.creatureAnimPreload);
    }
    // NavLinkFast: findConnectingPolys' and addTile's connectExtLinks calls, written only before game code runs and only when
    // the key is not 0 at start-up (then live: 1 fast, 0 the game's search, timed; lab: 2 fast + compared, 3 = 0).
    if (cfg.navLinkFast != 0) {
        g_navLinkHooked = OPF_INSTALL("NavLinkFast", InstallNavLinkFast(beforeGameCode, cfg.navLinkFast < 1 || cfg.navLinkFast > 3 ? 3 : cfg.navLinkFast));
        if (g_navLinkHooked) SetNavLinkFast(cfg.navLinkFast);
    } else Log("[navlink] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SaveBytesBulk / SaveThumbnailAsync: SaveGameToMemory's call sites and FArrayProperty::SerializeItem's vtable slots, and
    // ProcessScreenShots' read-back call, written only before game code runs and only for a key that is on at start-up
    // (lab builds: always, with SaveStallTimers, so all can be switched live). SaveRefIdIndex: SaveGame's entry and two
    // lookup blocks, the same way. Then live.
    // CreateAhead needs SaveGameToMemory's hook (its save-start drop) whatever SaveBytesBulk says (0 = byte by byte, as stock)
    const bool saveBytesWanted = cfg.saveBytesBulk != 0 || cfg.createAhead != 0, saveThumbWanted = cfg.saveThumbnailAsync != 0,
               saveRefIdWanted = cfg.saveRefIdIndex != 0;
    const bool saveReadWanted = cfg.saveBytesBulkRead != 0;
    const bool saveTimers = false;
    if (saveBytesWanted || saveThumbWanted || saveReadWanted) {
        g_saveBytesHooked = OPF_INSTALL("SaveBytesBulk", InstallSaveBytes(beforeGameCode, saveBytesWanted, saveThumbWanted, saveReadWanted));
        if (g_saveBytesHooked) SetSaveBytes(cfg.saveBytesBulk, saveTimers, cfg.saveThumbnailAsync, cfg.saveBytesBulkRead);
    }
    if (!saveBytesWanted) Log("[savestall] SaveBytesBulk off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (!saveReadWanted) Log("[savestall] SaveBytesBulkRead off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (!saveThumbWanted) Log("[savethumb] SaveThumbnailAsync off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (saveRefIdWanted) {
        g_saveRefIdHooked = OPF_INSTALL("SaveRefIdIndex", InstallSaveRefIdIndex(beforeGameCode));
        if (g_saveRefIdHooked) SetSaveRefIdIndex(cfg.saveRefIdIndex, saveTimers);
    } else Log("[saverefid] SaveRefIdIndex off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SaveDataBulk: the save-data Serialize call site and the proxy archive's FName writer slot, written only before game code
    // runs and only when the key is on (lab builds: always, so it can be switched live); then live.
    const bool saveDataWanted = cfg.saveDataBulk != 0;
    if (saveDataWanted) {
        g_saveDataHooked = OPF_INSTALL("SaveDataBulk", InstallSaveDataBulk(beforeGameCode));
        if (g_saveDataHooked) SetSaveDataBulk(cfg.saveDataBulk, saveTimers);
    } else Log("[savedata] SaveDataBulk off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SaveInflateParallel: the compressed-data proxy's vtable slot, written only before game code runs and only when the key is on
    // (lab builds: always, so it can be switched live); then live.
    const bool saveInflateWanted = cfg.saveInflateParallel != 0;
    if (saveInflateWanted) {
        g_saveInflateHooked = OPF_INSTALL("SaveInflateParallel", InstallSaveInflate(beforeGameCode));
        if (g_saveInflateHooked) SetSaveInflate(cfg.saveInflateParallel, saveTimers);
    } else Log("[inflate] SaveInflateParallel off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RigVmHashMemo / RigLogicMapCache: ComputeVMHash's entry and InitializeRigLogic's map calls, written only before game
    // code runs, when either key is on (lab builds: always, so both can be switched on live from 0); then live. Before the
    // lab's AnimInitProbe, whose entry detours of the map functions would fail this code's byte checks.
    const bool rigWanted = cfg.rigVmHashMemo || cfg.rigLogicMapCache, bodiesWanted = cfg.npcBodiesOneLock != 0;
    if (rigWanted) g_rigSetup = OPF_INSTALL("RigVmHashMemo", InstallRigSetup(beforeGameCode));
    else Log("[rigsetup] RigVmHashMemo and RigLogicMapCache off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (g_rigSetup) SetRigSetup(cfg.rigVmHashMemo, cfg.rigLogicMapCache);
    // NpcBodiesOneLock: InitArticulated's call of InstantiatePhysicsAsset_Internal, redirected only before game code runs,
    // when the key is on (lab builds: always); then live. The lab's SceneLockWaitProbe (start-up only) below.
    if (bodiesWanted) g_npcBodies = OPF_INSTALL("NpcBodiesOneLock", InstallNpcBodiesOneLock(beforeGameCode));
    else Log("[npcbodies] off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (g_npcBodies) SetNpcBodiesOneLock(cfg.npcBodiesOneLock);
    // DfAtlasKeep (dfatlas): ResizeBrickAtlasIfNeeded's entry detour, start-up when != 0, then live.
    {
        bool dfWanted = cfg.dfAtlasKeep != 0;
        if (dfWanted) {
            if (OPF_INSTALL("DfAtlasKeep", InstallDfAtlasKeep(beforeGameCode))) SetDfAtlasKeep(cfg.dfAtlasKeep);
        } else Log("[dfatlas] DfAtlasKeep off in OblivionPerfFix.ini (takes a restart to switch on)");
    }
    // DfObjectBufferKeep / DfMappingReserve / DfAddSpread (rasavafix, S-087): call-site hooks in the render thread's
    // distance-field update; start-up when any is != 0 (lab: always), then live.
    OPF_INSTALL("DfObjectBufferKeep", InstallDfSceneKeep(beforeGameCode, cfg.dfObjectBufferKeep, cfg.dfMappingReserve, cfg.dfAddSpread, cfg.dfAddSpreadBudget,
                       cfg.dfAddSpreadNearM));
    // RtSceneBufferKeep: the TLAS buffer's size check and its creations, only if != 0 at start-up; then live.
    if (cfg.rtSceneBufferKeep && OPF_INSTALL("RtSceneBufferKeep", InstallRtSceneKeep(beforeGameCode))) SetRtSceneKeep(cfg.rtSceneBufferKeep);
    else if (!cfg.rtSceneBufferKeep) Log("[rtscene] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // NaniteInitialRootPages: r.Nanite.Streaming.NumInitialRootPages before the ini and the renderer (start-up only; on the OBSE64
    // route the plugin's start-up also runs before WinMain).
    if (cfg.naniteInitialRootPages) SetNaniteInitialRootPages(cfg.naniteInitialRootPages, beforeGameCode);
    else Log("[nanite] NaniteInitialRootPages=0: the game's 2048 root pages");
    // HdrMenuBackground (optional tweak): the menu screenshot handler's ImageResize call redirected only if on at start-up
    // (the wrapper passes through while off or not HDR10); afterwards the ini switches it live.
    if (!cfg.hdrMenuBackground) Log("[hdrbg] HdrMenuBackground off in OblivionPerfFix.ini (takes a restart to switch on)");
    else if (ApplyHdrMenuBackground(beforeGameCode)) SetHdrMenuBackground(true);
    // HdrSaveThumbnail (optional tweak): the save's screenshot callback's copy redirected only if on at start-up (the
    // wrapper only copies while off or not HDR10); afterwards the ini switches it live.
    if (!cfg.hdrSaveThumbnail) Log("[hdrthumb] HdrSaveThumbnail off in OblivionPerfFix.ini (takes a restart to switch on)");
    else if (ApplyHdrSaveThumbnail(beforeGameCode)) SetHdrSaveThumbnail(true);
    // HdrMenuRows, HudAspectRow and DlssRayReconstruction: before FrameRateLimitAtStart, whose detour of frame generation's
    // switch hides the pattern Altar's command setter is found by. No code patched; the Graphics page's rows are made from
    // NpcCreationPacing's frame hook once the settings tables exist. Only if on at startup.
    // StuckEffectLookFix (game bug #48: a status effect's look left on weapons, the quiver or a rider): an entry detour of
    // MeshComponent.SetOverlayMaterial's exec function, only if on at start-up (it needs NpcCreationPacing's frame hook for
    // its once-a-frame pass); afterwards the ini switches it live.
    if (cfg.stuckEffectLookFix) {
        if (!g_pacingHooked) Log("[stuckfx] NpcCreationPacing's frame hook is not installed: StuckEffectLookFix not installed");
        else if (OPF_INSTALL("StuckEffectLookFix", InstallStuckEffectLook(beforeGameCode))) SetStuckEffectLookFix(true);
    } else Log("[stuckfx] StuckEffectLookFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SwitchLookRestoreFix (S-120, GitHub #48 follow-up; game bug; on by default since 2.0.1): an entry detour of
    // PrimitiveComponent.SetMaterial's exec function (it needs NpcCreationPacing's frame hook for the game thread's id);
    // installed off, then switched (live) by the key. Lab builds install it always (live A/B).
    const bool switchLookInstall = cfg.switchLookRestoreFix;
    if (switchLookInstall) {
        if (!g_pacingHooked) Log("[switchlook] NpcCreationPacing's frame hook is not installed: SwitchLookRestoreFix not installed");
        else if (OPF_INSTALL("SwitchLookRestoreFix", InstallSwitchLookRestore(beforeGameCode))) SetSwitchLookRestoreFix(cfg.switchLookRestoreFix);
    } else Log("[switchlook] SwitchLookRestoreFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SwitchLookApplyFix (GitHub #107; game bug; on by default): a switch effect's fade-in that ended without
    // its material switch (one long frame during the 0.2 s fade, or one effect cast over another at some frame rates) gets
    // the blueprint's own "Apply All MID Data" called once.
    // No patch of its own: it reads what SwitchLookRestoreFix's detours see, so it is installed with them and switched live.
    if (switchLookInstall && g_pacingHooked && OPF_INSTALL("SwitchLookApplyFix", InstallSwitchLookApply())) {
        SetSwitchLookApplyFix(cfg.switchLookApplyFix);
        if (!cfg.switchLookApplyFix) Log("[switchapply] SwitchLookApplyFix off in OblivionPerfFix.ini (can be switched on live)");
    } else if (cfg.switchLookApplyFix) Log("[switchapply] SwitchLookApplyFix needs SwitchLookRestoreFix installed at start-up: not installed");
    // PersuasionSubtitleFix (a game bug fix, #57: the persuasion reaction line shown once, the persuasion screen's, while the
    // in-game Subtitle Visibility option is on): nothing is written in the game's code; the HUD layer's widget function is
    // found from NpcCreationPacing's frame hook (a walk in slices once the HUD is loaded; without that hook the key is not
    // installed) and its Func set. Only if on at start-up; then live.
    if (cfg.persuasionSubtitleFix) {
        if (!beforeGameCode) Log("[persub] can only be installed at start-up (loaded late here), not installed");
        else OPF_INSTALL("PersuasionSubtitleFix", ApplyPersuasionSubtitleFix(g_pacingHooked));
    } else Log("[persub] PersuasionSubtitleFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // GhostRemainsFix (a game bug fix: a dead ghost's ectoplasm puddle drawn beside its remains until a menu was opened):
    // the engine's SpawnSystemAttached runs through the fix (its UFunction's Func), which starts the remains effect again
    // where the body comes to rest. Needs NpcCreationPacing's frame hook; no game code is patched.
    if (cfg.ghostRemainsFix) OPF_INSTALL("GhostRemainsFix", ApplyGhostRemainsFix(g_pacingHooked));
    else Log("[ghostfx] GhostRemainsFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PersuasionWheelResetFix (S-130, a game bug fix: the persuasion wheel stuck grey after a round that left the disposition
    // unchanged): Send_Wheel_Initialize_Data_Handler's call to the view model's setter goes to a hook that lets unchanged
    // round data take the setter's own "changed" path. Lab builds install it always (live A/B); public: only if on at
    // start-up; then live.
    const bool persWheelInstall = cfg.persuasionWheelResetFix;
    if (persWheelInstall) {
        if (!beforeGameCode) Log("[perswheel] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("PersuasionWheelResetFix", ApplyPersuasionWheelResetFix()))
            SetPersuasionWheelResetFixEnabled(cfg.persuasionWheelResetFix);
    } else Log("[perswheel] PersuasionWheelResetFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // DialogueWeaponShadowFix (a game bug fix: after a conversation in first person the sheathed weapons cast shadows): the
    // calls to SetCastShadow in DeactivateWeaponShadows / ActivateWeaponShadows go to hooks, so that a conversation's end
    // switches on only the shadows its start switched off. Only if on at start-up; then live.
    if (cfg.dialogueWeaponShadowFix) {
        if (!beforeGameCode) Log("[wshadow] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("DialogueWeaponShadowFix", ApplyDialogueWeaponShadowFix()))
            SetDialogueWeaponShadowFixEnabled(cfg.dialogueWeaponShadowFix);
    } else Log("[wshadow] DialogueWeaponShadowFix off in OblivionPerfFix.ini (takes a restart to switch on)");

    // PersuasionReturnLineFix (a game bug fix: the line a character says when the persuasion screen is left stays until
    // Skip; the dialogue menu's routine for that line now also hides the topic tile, as its sibling routines do, so the
    // menu's update ends the line). One call in the game's code, start-up only; then live.
    if (cfg.persuasionReturnLineFix) {
        if (!beforeGameCode) Log("[persline] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("PersuasionReturnLineFix", ApplyPersuasionReturnLineFix()))
            SetPersuasionReturnLineFixEnabled(cfg.persuasionReturnLineFix);
    } else Log("[persline] PersuasionReturnLineFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MapTitleFix (maptitle, a game bug fix: the map's title line showing the page's design-time text after a walk through the menu's
    // tabs): an entry detour on the map view model's page setter. Lab builds install it always (live A/B); public: only if on at start-up.
    const bool mapTitleInstall = cfg.mapTitleFix;
    if (mapTitleInstall) {
        if (!beforeGameCode) Log("[maptitle] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("MapTitleFix", ApplyMapTitleFix())) SetMapTitleFix(cfg.mapTitleFix);
    } else Log("[maptitle] MapTitleFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PairedRefLoadedGuard (#65: the crash after an arrest's jail transfer): the old engine's
    // ReverseAltarRefLoadedState calls its reference getter through a stub that returns a scratch block of ours for a
    // released (null) reference, so its one write cannot crash; NotifyPrePlacedActorLoadedOnAltar's getter call gets a
    // zeroed stand-in (its own "nothing to do" branch) and ReverseDoorTeleportation's goes through a jump stub to its own
    // exit; six pairing actions (special idle, docking, undocking, knock states) get the stand-in (their own cast-failed
    // branch) and docking's second entry a jump stub. Ten sites, each installed on its own, written only before game code
    // runs.
    // TaskMapReadGuard (S-109: the loader thread's crash in the old engine's task map): its iterator's three copies of a
    // node's task (per copy of the template) go through TaskMapAssignIfLive, which skips a node being removed. Written only
    // before game code runs.
    if (cfg.taskMapReadGuard) OPF_INSTALL("TaskMapReadGuard", InstallTaskMapReadGuard(beforeGameCode));
    else Log("[taskguard] TaskMapReadGuard off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.pairedRefLoadedGuard) OPF_INSTALL("PairedRefLoadedGuard", InstallPairedRefLoadedGuard(beforeGameCode));
    else Log("[pairedref] PairedRefLoadedGuard off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PadBluetoothFix (S-104: a DualShock 4 over Bluetooth gave no input): the Sony pad library's HID imports, its read
    // wrapper call and its WriteFile call; a Bluetooth DS4 is shown to it as a wired one, everything else passes through.
    if (cfg.padBluetoothFix) OPF_INSTALL("PadBluetoothFix", InstallPadBluetoothFix(beforeGameCode));
    else Log("[padbt] PadBluetoothFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RiddenHorseRemovalFix (S-066: the crash after the game removed the horse the player still rode on the Unreal side):
    // Destroy_Actor's AActor::Destroy call goes through a stub; for a player controller the dismount is done first and the
    // player controller is never destroyed there. Its actor-value part (sites 5-8) skips the three actor-value handlers'
    // component calls for a pawn whose component is gone. Call targets written only before game code runs; then live.
    // Install order: before GoneObjectCommandGuard. Its combat-set pattern spans GoneObjectCommandGuard's merge there (see
    // below); its actor-value patterns wildcard GoneObjectCommandGuard's three windows in those handlers, so they also
    // match after it (the lab PcDestroyProbe's later discovery), and the encumbrance handler's component offset, inside that
    // window, is then taken from the other three.
    if (cfg.riddenHorseRemovalFix) OPF_INSTALL("RiddenHorseRemovalFix", InstallRiddenHorseRemovalFix(beforeGameCode, true));
    else Log("[riddenhorse] RiddenHorseRemovalFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // GoneObjectCommandGuard (#67, S-125: the crash at exe+0x2DC0356): command handlers on the Unreal side that cast
    // their object and use a failed cast unchecked. Four pass it to AActor::GetWorld / the subtitle view model's test:
    // that call goes through a stub that returns 0 for a null object, so the handler's own null check takes its exit.
    // Thirteen pawn / character commands dereference it at once: a detour at the cast's merge returns through the
    // handler's own frame for a null object. Each site installed on its own, written only before game code runs; after
    // RiddenHorseRemovalFix, whose pattern spans the combat-set handler's merge (our window ends before its call).
    if (cfg.goneObjectCommandGuard) OPF_INSTALL("GoneObjectCommandGuard", InstallGoneObjectCommandGuard(beforeGameCode));
    else Log("[gonecmd] GoneObjectCommandGuard off in OblivionPerfFix.ini (takes a restart to switch on)");
    // EffectShaderAfterLoadFix (S-111: a script's magic shader that had played out, e.g. the Mages Guild portal's lightning,
    // restarted for ever by a load): the magic shader init's one Trigger call goes to a hook, written only before game code
    // runs and only if on at start-up; then live.
    // ActiveEffectShaderAfterLoadFix (an active effect's flash, e.g. a Fire Shield ring's, stuck on after a load) uses the same
    // hook: it is installed when either key is on, and each key is then switched live.
    if (cfg.effectShaderAfterLoadFix || cfg.activeEffectShaderAfterLoadFix) {
        if (OPF_INSTALL("EffectShaderAfterLoadFix", InstallEffectShaderAfterLoadFix(beforeGameCode))) {
            SetEffectShaderAfterLoadFix(cfg.effectShaderAfterLoadFix);
            SetActiveEffectShaderAfterLoadFix(cfg.activeEffectShaderAfterLoadFix);
        }
    } else Log("[fxload] EffectShaderAfterLoadFix and ActiveEffectShaderAfterLoadFix off in OblivionPerfFix.ini (take a restart to switch on)");
    // WeaponCameraStateFix (S-078: the horse camera too close after a load): no code patched; a check every 16th frame from
    // NpcCreationPacing's frame hook, only if on at start-up; afterwards the ini switches it live.
    if (cfg.weaponCameraStateFix) {
        if (!g_pacingHooked) Log("[weapcam] NpcCreationPacing's frame hook is not installed: WeaponCameraStateFix not installed");
        else if (OPF_INSTALL("WeaponCameraStateFix", InstallWeaponCameraStateFix())) SetWeaponCameraStateFix(true);
    } else Log("[weapcam] WeaponCameraStateFix off in OblivionPerfFix.ini (takes a restart to switch on)");

    // GamepadListHoverFix (a game bug fix: with a gamepad, a menu list moved to the row under the hidden cursor, e.g. a
    // second lit row in Alchemy's Filters). One instruction in the game's code, start-up only; then live.
    if (cfg.gamepadListHoverFix) {
        if (!beforeGameCode) Log("[padhover] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("GamepadListHoverFix", ApplyGamepadListHoverFix())) SetGamepadListHoverFixEnabled(cfg.gamepadListHoverFix);
    } else Log("[padhover] GamepadListHoverFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // BowZoomReturnFix (a game bug fix: the bow's zoom jumped back when Block was released after the zoom-in had finished).
    // One instruction in the game's code, start-up only; then live.
    if (cfg.bowZoomReturnFix) {
        if (!beforeGameCode) Log("[bowzoom] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("BowZoomReturnFix", ApplyBowZoomReturnFix())) SetBowZoomReturnFixEnabled(cfg.bowZoomReturnFix);
    } else Log("[bowzoom] BowZoomReturnFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ArmsAfterSwimFix (S-100, issue #37; game bug; default 0 until a release): a 26-byte jump in the player controller's arm
    // pitch to a stub, written only before the game's code runs; installed off, then switched (live) by the key. Lab builds
    // install it always, for live A/B.
    const bool armsSwimInstall = cfg.armsAfterSwimFix;
    if (armsSwimInstall) {
        if (OPF_INSTALL("ArmsAfterSwimFix", InstallArmsAfterSwimFix(beforeGameCode))) SetArmsAfterSwimFix(cfg.armsAfterSwimFix);
    } else Log("[armswim] ArmsAfterSwimFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SceneClockCarry (S-116, GitHub #66; game bug; default 0 until a release): the old engine's two scene-clock adds (21 bytes
    // each) become a call to one stub, written only before the game's code runs; installed off, then switched (live) by the key. Lab builds install
    // it always (live A/B).
    const bool sceneClockInstall = cfg.sceneClockCarry;
    if (sceneClockInstall) {
        if (OPF_INSTALL("SceneClockCarry", InstallSceneClockCarry(beforeGameCode))) SetSceneClockCarry(cfg.sceneClockCarry);
    } else Log("[sceneclock] SceneClockCarry off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ListRowStaleHighlightFix (a game bug fix: a list entry put away while selected kept its highlight for its next item,
    // e.g. stale lit rows in Alchemy's Filters reopened with a gamepad). One instruction in the engine's list row
    // reset, start-up only; then live.
    if (cfg.listRowStaleHighlightFix) {
        if (!beforeGameCode) Log("[rowsel] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("ListRowStaleHighlightFix", ApplyListRowStaleHighlightFix())) SetListRowStaleHighlightFixEnabled(cfg.listRowStaleHighlightFix);
    } else Log("[rowsel] ListRowStaleHighlightFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // NoMonitorCrashFix (#124; game bug): the window clamp's and the windowed resolution limit's reads of the monitor list get
    // the index check the game left out; jumps written only before the game's code runs (the clamp runs once, early in start-up);
    // installed off, then switched (live) by the key.
    if (cfg.noMonitorCrashFix) {
        if (!beforeGameCode) Log("[nomonitor] can only be installed at start-up (loaded late here), not installed");
        else if (OPF_INSTALL("NoMonitorCrashFix", InstallNoMonitorCrashFix())) SetNoMonitorCrashFix(true);
    } else Log("[nomonitor] NoMonitorCrashFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CrimeBlockOverflowFix (S-149, #89; game bug; default 0 until a release): the three calls of the old engine's save / load
    // that size, write and read the crime block, re-aimed only before the game's code runs; installed off, then switched
    // (live) by the key. Lab builds install it always (the test key needs the game's behaviour too).
    const bool crimeBlockInstall = cfg.crimeBlockOverflowFix != 0;
    if (crimeBlockInstall) {
        if (OPF_INSTALL("CrimeBlockOverflowFix", InstallCrimeBlockOverflowFix(beforeGameCode))) {
            SetCrimeBlockOverflowFix(cfg.crimeBlockOverflowFix != 0);
        }
    } else Log("[crimeblock] CrimeBlockOverflowFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CloudEmptyLayerFix (S-118; game bug; default 0 until a release): an entry jump in the engine's function that fills a
    // material's parameter block, written only before the game's code runs; installed off, then switched (live) by the key.
    // Lab builds install it always (live A/B).
    const bool cloudLayerInstall = cfg.cloudEmptyLayerFix != 0;
    if (cloudLayerInstall) {
        if (OPF_INSTALL("CloudEmptyLayerFix", InstallCloudEmptyLayerFix(beforeGameCode))) SetCloudEmptyLayerFix(cfg.cloudEmptyLayerFix);
    } else Log("[clouds] CloudEmptyLayerFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CompassMountedHeadingFix (S-105; game bug; default 0 until a release): three rel32 re-points (the compass bridge's tail
    // jump, the controller's two offset-setter calls) to small stubs, written only before the game's code runs; installed
    // off, then switched (live) by the key. Lab builds install it always (live A/B).
    const bool compassInstall = cfg.compassMountedHeadingFix;
    if (compassInstall) {
        if (OPF_INSTALL("CompassMountedHeadingFix", InstallCompassMountedHeadingFix(beforeGameCode)))
            SetCompassMountedHeadingFix(cfg.compassMountedHeadingFix);
    } else Log("[compass] CompassMountedHeadingFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // HorseTurnDeadBand (S-105; game bug; default 0 until a release): one vtable slot (VHorseMovementComponent's
    // ComputeOrientToMovementRotation), installed off and then switched (live) by the key. Lab builds install it always.
    const bool horseTurnInstall = cfg.horseTurnDeadBand > 0;
    NoteHorseTurnDeadBandIni(cfg.horseTurnDeadBandRead);  // outside 0-10: a log line (taken as 0)
    if (horseTurnInstall) {
        if (OPF_INSTALL("HorseTurnDeadBand", InstallHorseTurnDeadBand())) SetHorseTurnDeadBand(cfg.horseTurnDeadBand);
    } else Log("[horseturn] HorseTurnDeadBand off in OblivionPerfFix.ini (takes a restart to switch on)");
    // InventoryScriptWalkFix (S-080, GitHub #53: a crash in the inventory item-script walk; game bug): the walk's script
    // call redirected to a stub, written only before game code runs and only if on at start-up (the lab watch / repro
    // need the same stub); afterwards the ini switches it live.
    {
        const bool invWalkLab = false;
        if (cfg.inventoryScriptWalkFix || invWalkLab) {
            if (!beforeGameCode) Log("[invwalk] can only be installed at start-up (loaded late here), not installed");
            else if (OPF_INSTALL("InventoryScriptWalkFix", InstallInventoryScriptWalkFix())) {
                SetInventoryScriptWalkFix(cfg.inventoryScriptWalkFix);
            }
        } else Log("[invwalk] InventoryScriptWalkFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    }
    // WorldSoundPositionFix (GitHub #52: NPC torch lighting heard at full volume anywhere; creature footsteps and traps without
    // direction): entry detours of the Wwise bank loaders, only if on at start-up (banks load from the start); then live.
    // SwimSoundPositionFix (S-123, found with #64: a swimming NPC's strokes heard in both ears at any distance) uses the same detours,
    // so they are installed when either key is on.
    bool bankHooks = false;
    if (cfg.worldSoundPositionFix || cfg.swimSoundPositionFix) {
        const char* const owner = !cfg.swimSoundPositionFix    ? "WorldSoundPositionFix"
                                  : !cfg.worldSoundPositionFix ? "SwimSoundPositionFix"
                                                               : "WorldSoundPositionFix+SwimSoundPositionFix";
        bankHooks = OPF_INSTALL(owner, InstallWorldSoundPosition(beforeGameCode));
        if (bankHooks) {
            SetWorldSoundPositionFix(cfg.worldSoundPositionFix);
            SetSwimSoundPositionFix(cfg.swimSoundPositionFix);
        } else if (cfg.swimSoundPositionFix) {
            Log("[swimpos] the Wwise bank-loader hooks are not available: SwimSoundPositionFix not installed");
        }
    }
    const char* const later = bankHooks ? "can be switched on live: the bank-loader hooks are installed for the other sound key"
                                        : "takes a restart to switch on";
    if (!cfg.worldSoundPositionFix) Log("[worldpos] WorldSoundPositionFix off in OblivionPerfFix.ini (%s)", later);
    if (!cfg.swimSoundPositionFix) Log("[swimpos] SwimSoundPositionFix off in OblivionPerfFix.ini (%s)", later);
    // ArrowHitSoundFix (GitHub #52: an NPC's arrow hit heard twice, once at the shooter's bow): two calls in the hit code,
    // only if on at start-up; then live.
    if (cfg.arrowHitSoundFix) {
        if (!beforeGameCode) Log("[arrowhit] can only be installed at start-up (loaded late here), not installed");
        else if (ApplyArrowHitSoundFix()) SetArrowHitSoundFixEnabled(true);
    } else Log("[arrowhit] ArrowHitSoundFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.hdrMenuRows || cfg.dlssRayReconstruction || cfg.hudAspectRow) {
        if (!g_pacingHooked) Log("[hdrmenu] NpcCreationPacing's frame hook is not installed: HdrMenuRows / DlssRayReconstruction / HudAspectRow not installed");
        else OPF_INSTALL("HdrMenuRows", InstallHdrMenu(cfg.hdrMenuRows, cfg.dlssRayReconstruction, cfg.hudAspectRow, beforeGameCode));
    }
    if (!cfg.hdrMenuRows) Log("[hdrmenu] HdrMenuRows off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (!cfg.dlssRayReconstruction) Log("[rrrow] DlssRayReconstruction off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (!cfg.hudAspectRow) Log("[hudaspect] HudAspectRow off in OblivionPerfFix.ini (takes a restart to switch on)");
    // HdrGamma22 (trade-off): no code patched; the HDR tone curve's block is found here and refitted from
    // NpcCreationPacing's frame hook while the ini switch is on (live, also when off at startup).
    if (!g_pacingHooked) Log("[hdrgamma] NpcCreationPacing's frame hook is not installed: HdrGamma22 not installed");
    else if (OPF_INSTALL("HdrGamma22", InstallHdrGamma())) SetHdrGamma22(cfg.hdrGamma22, cfg.hdrGamma22White);
    // FrameRateLimitAtStart (game bug): frame generation's switch, detoured only if != 0 at start-up and while it is still off
    // (acts once, at its first switch on).
    if (cfg.frameRateLimitAtStart) OPF_INSTALL("FrameRateLimitAtStart", InstallFrameCapStart(beforeGameCode, cfg.frameRateLimitAtStart));
    else Log("[fpscap] FrameRateLimitAtStart off in OblivionPerfFix.ini (takes a restart to switch on)");
    const uint8_t* labAddHook = nullptr;  // lab: BodyAddProbe's AddToWorld hook, shared by StreamRegisterGranularity
    // RepathParallel (repathfix; public 1.3.0): a TickActor's queued path re-searches' A* on helper threads, served only on
    // identical inputs; start-up install when != 0, then live. Lab: RepathProbe rides on its detours (installed for it too).
    OPF_INSTALL("RepathParallel", InstallRepathParallel(beforeGameCode, cfg.repathParallel, cfg.repathParallelMin, cfg.repathParallelThreads, ParallelHelpersAllowed(cfg),
                          false, cfg.repathEarly, cfg.repathDefer));
    // MenuPrebuildLoad (S-051 P2): the player menu's Slate built behind loading screens (needs NpcCreationPacing's frame end)
    SetMenuOldHintDrop(cfg.menuOldHintDrop);        // MenuOldHintDrop (S-051): on the same detour
    SetMenuUnusedPageDrop(cfg.menuUnusedPageDrop);  // MenuUnusedPageDrop (S-051): on the same detour
    if (cfg.menuPrebuildLoad || cfg.menuPageAhead || cfg.mapPageAhead || cfg.menuHintAhead || cfg.charPageAhead || cfg.tabPageAhead || cfg.menuUnusedPageDrop || cfg.menuOldHintDrop) OPF_INSTALL("MenuPrebuildLoad", InstallMenuPrebuildLoad(beforeGameCode && g_pacingHooked, cfg.menuPrebuildLoad, false));
    // MenuPageAhead (S-051 stage 2): spare player-menu pages made behind loading screens (reads MenuPrebuildLoad's detour)
    if ((cfg.menuPageAhead || cfg.mapPageAhead || cfg.menuHintAhead || cfg.charPageAhead || cfg.tabPageAhead) &&
        OPF_INSTALL("MenuPageAhead", InstallMenuPageAhead(beforeGameCode && g_pacingHooked, MenuPrebuildOwnsTake(), cfg.menuPageAhead))) {
        MenuPrebuildServePageAhead(true);
        SetMapPageAhead(cfg.mapPageAhead, cfg.mapPageAheadIdle, cfg.mapPageSlateAhead);  // MapPageAhead (S-051 2b): the map kind of the same hook
        SetMenuHintAhead(cfg.menuHintAhead);  // MenuHintAhead (S-051): the footer hints, same hook
        // CharPageAhead (S-051): the Character page and its skill rows, same hook + two call sites (after HdrMenuRows, which reads one of them)
        if (cfg.charPageAhead && OPF_INSTALL("CharPageAhead", InstallCharPageAhead(beforeGameCode, MenuPageAheadCreateAt())))
            SetCharPageAhead(cfg.charPageAhead);
        // TabPageAhead (S-051): the Magic or Inventory page between press and page change, same hook; the figure's refresh is another one's call (menu_figure.cpp)
        if (cfg.tabPageAhead) InstallFigurePageLater(beforeGameCode && g_pacingHooked);
        SetTabPageAhead(cfg.tabPageAhead);
    }
    // MapPopupSpread (mapspread; public 1.3.0): the map menu's icon build (its native tables are patched before the classes
    // register them, so start-up only; needs NpcCreationPacing's pairing hooks); then live. After the lab's menu probes.
    SetMapIconKeepInOpen(cfg.mapIconKeepInOpen != 0);
    SetMapLocalListOnce(cfg.mapLocalListOnce);
    SetMapIconKeep(cfg.mapIconKeep);  // MapIconKeep (maponce): installed with MapPopupSpread when != 0
    // mapfirst (S-051): the spares before the session's first map opening (nothing patched; before MapIconBuildOnce's patches nearby)
    if (cfg.mapPageAhead || cfg.charPageAhead)
        if (const char* const no = MapMarkerCountInstall()) Log("[mapkeep] before the session's first map opening nothing is made ahead: %s not found", no);
    SetMapColdKeys(cfg.mapPlayerTurnReuse, cfg.mapIconAhead, cfg.mapHiddenListLater);  // mapcold (S-051): before the install
    SetMapShownListParts(cfg.mapShownListParts);
    // mapicondrop (S-051): the spare markers go when a setting changed, not when the settings page was only looked at
    if (cfg.mapIconAhead && cfg.mapIconKeep && cfg.mapPopupSpread) OPF_INSTALL("MapIconAhead settings", InstallSettingsCount(beforeGameCode));
    OPF_INSTALL("MapPopupSpread", InstallMapPopupSpread(beforeGameCode, cfg.mapPopupSpread, g_pacingHooked));
    // MenuLoadKeep (menubuild): FSoftObjectPath::TryLoad's entry (start-up only), then live
    const bool loadKeepWanted = cfg.menuLoadKeep != 0;
    if (loadKeepWanted) {
        if (OPF_INSTALL("MenuLoadKeep", InstallMenuLoadKeep(beforeGameCode))) SetMenuLoadKeep(cfg.menuLoadKeep, cfg.menuLoadKeepMB);
        SetMenuInputContextCache(cfg.menuInputContextCache);
    } else Log("[menuloadkeep] MenuLoadKeep off in OblivionPerfFix.ini (takes a restart to switch on)");
    // GpuMenuShot (gpushot; public 1.3.0): the menu backdrop's screenshot on the GPU; after SaveThumbnailAsync's read-back hooks
    // and MenuScreenshotFilter's resize hook (it needs both, and MenuOpenFlashFix's per-frame hook); start-up when != 0, then live.
    if (cfg.gpuMenuShot) {
        if (OPF_INSTALL("GpuMenuShot", InstallGpuMenuShot())) SetGpuMenuShot(cfg.gpuMenuShot, cfg.hdrMenuBackground);
    } else Log("[gpushot] GpuMenuShot off in OblivionPerfFix.ini (takes a restart to switch on)");
    // StringTableMemo (ftextmemo): GetAssetReference's entry detour, start-up when != 0, then live.
    if (cfg.stringTableMemo) {
        if (OPF_INSTALL("StringTableMemo", InstallStringTableMemo(beforeGameCode))) SetStringTableMemo(cfg.stringTableMemo);
    } else Log("[stmemo] StringTableMemo off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ItemSortMemo / ItemTileFast (oldmenufix / tilefastbuild): call sites in the old engine's container list build, sharing
    // its begin / end calls (container_list_window.cpp, written once by the first of the two); start-up only, then live.
    if (cfg.itemSortMemo) {
        if (OPF_INSTALL("ItemSortMemo", InstallItemSortMemo(beforeGameCode))) SetItemSortMemo(cfg.itemSortMemo);
    } else Log("[sortmemo] ItemSortMemo off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.itemTileFast) {
        if (OPF_INSTALL("ItemTileFast", InstallItemTileFast(beforeGameCode))) SetItemTileFast(cfg.itemTileFast);
    } else Log("[tilefast] ItemTileFast off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SettingsPagesSpread (setpages): entry detours of the settings pages' activation, row searches, a row's new value and the command setter
    // (HdrMenuRows and FrameRateLimitAtStart find that setter by its callers and call it through its entry: not affected)
    if (cfg.settingsPagesSpread) {
        if (OPF_INSTALL("SettingsPagesSpread", InstallSettingsPages(beforeGameCode && g_pacingHooked))) SetSettingsPages(cfg.settingsPagesSpread);
    } else Log("[setpages] SettingsPagesSpread off in OblivionPerfFix.ini (takes a restart to switch on)");
    // SlateCloseFast (setclose): three entry detours in the engine's Slate and garbage collector code, no menu knowledge; no other key hooks them.
    // Lab builds install it with the key at 0 too: everything passes through, only the closing frames' timing lines are written
    constexpr bool slateTimed = false;
    if (cfg.slateCloseFast || slateTimed) {
        if (OPF_INSTALL("SlateCloseFast", InstallSlateCloseFast(beforeGameCode && g_pacingHooked))) SetSlateCloseFast(cfg.slateCloseFast, cfg.slateCloseFastParts);
    } else Log("[slateclose] SlateCloseFast off in OblivionPerfFix.ini (takes a restart to switch on)");
    // QualityCustomFix (a game bug fix): SetSettingRow's call of ApplyNewValue. SettingsPagesSpread puts a jump on ApplyNewValue's entry and
    // checks that same call: either order works (each looks past the other), this one leaves its check as it was.
    if (cfg.qualityCustomFix) {
        if (OPF_INSTALL("QualityCustomFix", InstallQualityCustomFix(beforeGameCode))) SetQualityCustomFix(true);
    } else Log("[qualitycustom] QualityCustomFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MapIconBuildOnce (mapbuild4): the old interface update's entry, its open block's calls and the map marker build's
    // teardown / template / post call sites; start-up only, then live.
    if (cfg.mapIconBuildOnce) {
        if (OPF_INSTALL("MapIconBuildOnce", InstallMapIconBuildOnce(beforeGameCode))) {
            SetMapIconBuildOnce(cfg.mapIconBuildOnce);
            SetMapTileCarry(cfg.mapTileCarry);  // MapTileCarry (tilecarry): logs when the fourth build's pieces are missing
        } else if (cfg.mapTileCarry) Log("[mapbuild] MapTileCarry %d has no effect: MapIconBuildOnce is not installed", cfg.mapTileCarry);
    } else {
        Log("[mapbuild] MapIconBuildOnce off in OblivionPerfFix.ini (takes a restart to switch on)");
        if (cfg.mapTileCarry) Log("[mapbuild] MapTileCarry %d has no effect: it needs MapIconBuildOnce", cfg.mapTileCarry);
    }
    // MapOpenPageFirst (maptouch, S-051): six call and jump sites, one of them also MapIconBuildOnce's, so after it. Lab builds install it
    // always (live A/B); public: only if on at start-up.
    const bool mapPageWanted = cfg.mapOpenPageFirst;
    if (mapPageWanted) {
        if (OPF_INSTALL("MapOpenPageFirst", InstallMapOpenPageFirst(beforeGameCode))) SetMapOpenPageFirst(cfg.mapOpenPageFirst);
    } else Log("[mappage] MapOpenPageFirst off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PauseOpenPageFirst (pauseopen, S-051 / S-071): six call sites, one of them also MapIconBuildOnce's (either order works; after it here).
    if (cfg.pauseOpenPageFirst) {
        if (OPF_INSTALL("PauseOpenPageFirst", InstallPauseOpenPageFirst(beforeGameCode))) SetPauseOpenPageFirst(cfg.pauseOpenPageFirst);
    } else Log("[pausepage] PauseOpenPageFirst off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MapOpenSplit (mapopensplit, S-051 D5): the handler-call command's vtable slot and six entry detours (the UI context push
    // and pop, three view-model setters, the UMG player tick); needs NpcCreationPacing's pairing and frame hooks; start-up
    // only, then live.
    if (cfg.mapOpenSplit) {
        if (OPF_INSTALL("MapOpenSplit", InstallMapOpenSplit(beforeGameCode, g_pacingHooked))) {
            SetMapOpenSplitIcons(cfg.mapOpenSplitIcons);
            SetMapOpenSplit(cfg.mapOpenSplit, cfg.mapOpenSplitMarginMs);
        }
    } else Log("[mapsplit] MapOpenSplit off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuPreviewRefreshOnce (mapplay, S-051): the virtual call in RefreshAppearance's exec thunk and the player menu shell's
    // activation slot; start-up only, then live.
    if (cfg.menuPreviewRefreshOnce) {
        if (OPF_INSTALL("MenuPreviewRefreshOnce", InstallPreviewRefreshOnce(beforeGameCode, g_pacingHooked)))
            SetPreviewRefreshOnce(cfg.menuPreviewRefreshOnce), SetPreviewRefreshLater(cfg.menuPreviewRefreshLater);
    } else Log("[prevonce] MenuPreviewRefreshOnce off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MapLocalCaptureLazy (mapcapbuild): seven native-table entries (the local map manager's Trigger, the map widget's
    // InitializeMapWidget_LocalMap and five texture natives), InitializeMapWidget_LocalMap's Trigger impl call and Trigger's
    // material swap and two CaptureScene calls; after MapPopupSpread, which may wrap the same map widget table; start-up only.
    const bool mapCapWanted = cfg.mapLocalCaptureLazy || cfg.mapLocalCaptureOnce || cfg.mapLocalCaptureInsideLater || cfg.mapLocalShadersAhead;
    if (mapCapWanted) {
        if (OPF_INSTALL("MapLocalCapture", InstallMapLocalCapture(beforeGameCode))) {
            SetMapLocalCapture(cfg.mapLocalCaptureLazy);
            SetMapLocalCaptureOnce(cfg.mapLocalCaptureOnce);
            SetMapLocalCaptureInsideLater(cfg.mapLocalCaptureInsideLater);
            SetMapLocalShadersAhead(cfg.mapLocalShadersAhead);
        }
    } else Log("[mapcap] MapLocalCaptureLazy, MapLocalCaptureOnce, MapLocalCaptureInsideLater and MapLocalShadersAhead off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CaptureShadowPoolKeep (maplocal, S-051): the deferred renderer's one call of the shadow map set-up; start-up only, then live.
    if (cfg.captureShadowPoolKeep) {
        if (OPF_INSTALL("CaptureShadowPoolKeep", InstallCaptureShadowPool(beforeGameCode))) SetCaptureShadowPool(cfg.captureShadowPoolKeep);
    } else Log("[capshadow] CaptureShadowPoolKeep off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MapCaptureAnimWakeFix (menuanim): UpdateComponentLastRenderTime's entry, the render thread's scene capture call and
    // CaptureScene's entry; start-up only, then live (independent of MapLocalCapture, whose stubs call CaptureScene's entry).
    if (cfg.mapCaptureAnimWakeFix) {
        if (OPF_INSTALL("MapCaptureAnimWakeFix", InstallMapCaptureAnim(beforeGameCode))) SetMapCaptureAnim(cfg.mapCaptureAnimWakeFix);
    } else Log("[mapanim] MapCaptureAnimWakeFix off in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterRebuildSkip (waterskip): NotifyWaterVisibilityChangedInternal's and RebuildWaterMesh's entry detours, start-up when
    // != 0, then live.
    if (cfg.waterRebuildSkip) {
        if (OPF_INSTALL("WaterRebuildSkip", InstallWaterRebuildSkip(beforeGameCode))) SetWaterRebuildSkip(cfg.waterRebuildSkip);
    } else Log("[waterskip] WaterRebuildSkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    // StreamRegisterGranularity: an AddToWorld entry detour (found from the console variable's only read), only if != 0 at
    // start-up, then live 0..9 (after the lab's BodyAddProbe: shares its hook when both are on).
    // StreamInBudget (gatefix 2026-11-12) and NavQueryPriority (navprio 2026-11-18: sets its console variable on the game
    // thread at AddToWorld) share that hook: installed when any of the three keys is on.
    // PhysicsSubstepCap (physkey 2026-11-20: writes the physics settings object on the game thread at AddToWorld) too; its
    // two pattern searches run whenever the hook is installed (13 ms measured), before anything patches the FName
    // constructor, so switching the key on live works.
    if (cfg.streamRegisterGranularity || cfg.streamInBudget || cfg.navQueryPriority || cfg.physicsSubstepCap || cfg.foliageDetailTrim) {
        PhysicsSubstepCapFindAtStart();
        OPF_INSTALL("StreamRegisterGranularity", InstallStreamRegisterGranularity(beforeGameCode, labAddHook));
    }
    else Log("[streamgran] StreamRegisterGranularity, StreamInBudget, NavQueryPriority, PhysicsSubstepCap and FoliageDetailTrim off in OblivionPerfFix.ini (takes a restart to switch on)");
    // HitchLedger's OblivionThread grid-change timer: last (the lab's CellRowDiag times the same entry and wins there).
    if (cfg.hitchLedger) OPF_INSTALL("HitchLedger", InstallHitchLedgerGrid(beforeGameCode));
    // CellBufferPacedEvict: the TES constructor's buffer clamp, the grid change's entry (chained after CellRowDiag's and
    // HitchLedger's detours of the same entry, so last) and the ini writer, only if not 0 at startup; then live.
    if (cfg.cellBufferPacedEvict) {
        if (OPF_INSTALL("CellBufferPacedEvict", InstallCellBufferPacedEvict(beforeGameCode))) {
            SetCellBufferPacedEvict(cfg.cellBufferPacedEvict);
            SetCellBufferEvictDelay(cfg.cellBufferEvictDelayMs);  // CellBufferEvictDelayMs: from the first crossing (then live)
            // CellEvictSplit (public 1.5.0): finds only (no code written); runs inside the paced unload, so a late load,
            // where CellBufferPacedEvict stays off, never splits
            if (OPF_INSTALL("CellEvictSplit", InstallCellEvictSplit())) SetCellEvictSplit(cfg.cellEvictSplit);
        } else if (cfg.cellEvictSplit) {
            Log("[evictsplit] CellEvictSplit=%d not available: it needs CellBufferPacedEvict, which is not installed",
                cfg.cellEvictSplit);
        }
    } else if (cfg.cellEvictSplit) {
        Log("[evictsplit] CellEvictSplit=%d not available: it needs CellBufferPacedEvict (0 in OblivionPerfFix.ini)",
            cfg.cellEvictSplit);
    }
    // PhysicsDestroyBatch: three call sites in the step's DestroyPendingProxies path, only if != 0 at start-up (then
    // live); before the lab's PhysWaitProbe, whose entry detours would fail this code's entry check.
    if (cfg.physicsDestroyBatch) {
        if (OPF_INSTALL("PhysicsDestroyBatch", InstallPhysicsDestroyBatch(beforeGameCode, cfg.parallelMinProcessors))) {
            g_destroyBatch = true;
            SetPhysicsDestroyBatch(cfg.physicsDestroyBatch, cfg.physicsDestroyBatchMin);
        }
    } else Log("[destroybatch] off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RayTracingBuildBatch: CreateRayTracingGeometry's build request and Render's vtable slot, only if on at start-up
    // (a late load logs why not); then live.
    if (cfg.rayTracingBuildBatch) {
        if (OPF_INSTALL("RayTracingBuildBatch", InstallRayTracingBuildBatch(beforeGameCode))) SetRayTracingBuildBatch(true);
    } else Log("[rtbatch] RayTracingBuildBatch off in OblivionPerfFix.ini (takes a restart to switch on)");
    // FgCopySkip and NaniteReadbackTrim (S-046): two copies and a clear of AMD's frame generation plugin nobody reads; Nanite's page
    // request list copied back only as far as it is used. Calls and jumps written only before the game's code runs. Lab builds
    // install them always (live A/B from 0, the counter); public: only if on at start-up; then live.
    const bool fgCopyInstall = cfg.fgCopySkip, naniteTrimInstall = cfg.naniteReadbackTrim > 0;
    if (fgCopyInstall) {
        if (OPF_INSTALL("FgCopySkip", InstallFgCopySkip(beforeGameCode))) SetFgCopySkip(cfg.fgCopySkip);
    } else Log("[fgcopy] FgCopySkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (naniteTrimInstall) {
        if (OPF_INSTALL("NaniteReadbackTrim", InstallNaniteReadbackTrim(beforeGameCode))) SetNaniteReadbackTrim(cfg.naniteReadbackTrim);
    } else Log("[nanitereq] NaniteReadbackTrim off in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterRaySortGroups, RtDeadInstanceTrim and LightShaftZeroSkip (S-046): graphics card work without effect on the picture. Calls
    // written only before the game's code runs and only if the key is on at start-up (lab builds too: 0 = nothing patched); then live.
    if (cfg.waterRaySortGroups > 0) {
        if (OPF_INSTALL("WaterRaySortGroups", InstallWaterRaySort(beforeGameCode))) SetWaterRaySort(true);
    } else Log("[raysort] WaterRaySortGroups off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.rtDeadInstanceTrim > 0) {
        if (OPF_INSTALL("RtDeadInstanceTrim", InstallRtDeadTrim(beforeGameCode))) SetRtDeadTrim(cfg.rtDeadInstanceTrim);
    } else Log("[rtdead] RtDeadInstanceTrim off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (cfg.lightShaftZeroSkip > 0) {
        if (OPF_INSTALL("LightShaftZeroSkip", InstallLightShaftSkip(beforeGameCode))) SetLightShaftSkip(cfg.lightShaftZeroSkip);
    } else Log("[shafts] LightShaftZeroSkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RayHitCloudShade (S-153 / S-157, game bug): three calls written only before the game's code runs and only if the key is on at
    // start-up (0 = nothing patched), then live.
    if (cfg.rayHitCloudShade > 0) {
        if (OPF_INSTALL("RayHitCloudShade", InstallRayHitCloudShade(beforeGameCode))) SetRayHitCloudShade(true);
    } else Log("[rayhitcloud] RayHitCloudShade off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PhysAnimNoEmptyLock and RigTraceReuse (the Brindle Home corral's horses): entry detours written only before the game's
    // code runs (a late load logs them as not installed), installed only if on at start-up, then
    // live.
    const bool physAnimInstall = cfg.physAnimNoEmptyLock, rigTraceInstall = cfg.rigTraceReuse != 0;
    if (physAnimInstall) {
        g_physAnimHooked = OPF_INSTALL("PhysAnimNoEmptyLock", InstallPhysAnimNoEmptyLock(beforeGameCode));
        if (g_physAnimHooked) SetPhysAnimNoEmptyLock(cfg.physAnimNoEmptyLock);
    } else Log("[physanim] PhysAnimNoEmptyLock disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    if (rigTraceInstall) {
        if (OPF_INSTALL("RigTraceReuse", InstallRigTraceReuse(beforeGameCode, g_iniPath.c_str()))) SetRigTraceReuse(cfg.rigTraceReuse);
    } else Log("[rigtrace] RigTraceReuse disabled in OblivionPerfFix.ini (takes a restart to switch on)");
    // WaterLineGate (default 0 until a release): FindWaterLine's entry detour, written only before the game's code runs,
    // installed only if not 0 at start-up (lab builds: always, for live A/B and the check mode), then live.
    const bool waterLineInstall = cfg.waterLineGate != 0;
    if (waterLineInstall) {
        if (OPF_INSTALL("WaterLineGate", InstallWaterLineGate(beforeGameCode))) SetWaterLineGate(cfg.waterLineGate);
    } else Log("[waterline] WaterLineGate off in OblivionPerfFix.ini (takes a restart to switch on)");
    // PerceptionLosPrefetch (default off): two call redirections in the NPC perception round, written only before the
    // game's code runs (version.dll route), installed only if not 0 at start-up, then live.
    if (cfg.perceptionLosPrefetch != 0) {
        if (OPF_INSTALL("PerceptionLosPrefetch", InstallPerceptionLosPrefetch(beforeGameCode, cfg.perceptionLosPrefetchThreads, cfg.perceptionLosIgnoreCache)))
            SetPerceptionLosPrefetch(cfg.perceptionLosPrefetch, cfg.perceptionLosPrefetchMin, ParallelHelpersAllowed(cfg), cfg.perceptionLosPrefetchOverlap, cfg.perceptionLosIgnoreCache, cfg.perceptionLosCrossRound);
    } else Log("[perclos] PerceptionLosPrefetch off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RigImportTemplate (Altar's Control Rig: the first bone import of a new rig): the RemoveElement guard, then entry detours
    // of the node's CacheBones and ImportBones; written only before the game's code runs (version.dll route), installed only if
    // on at start-up, then live.
    bool rigTmplHooked = false;
    const bool rigTmplInstall = cfg.rigImportTemplate != 0;
    if (rigTmplInstall) {
        rigTmplHooked = OPF_INSTALL("RigImportTemplate", InstallRigImportTemplate(beforeGameCode));
        if (rigTmplHooked) SetRigImportTemplate(cfg.rigImportTemplate);
    } else if (!cfg.rigImportTemplate) Log("[rigtmpl] RigImportTemplate off in OblivionPerfFix.ini (takes a restart to switch on)");
    (void)rigTmplHooked;
    // ChaosMaxPayloadSize: p.MaxPayloadSize before the engine reads its settings and before any physics scene (start-up,
    // both routes; only over the game's 100000; an Engine.ini value applied later wins).
    SetChaosMaxPayloadSize(cfg.chaosMaxPayloadSize, beforeGameCode);
    // FlowOverlapsOnce (otflows; public tree flowport): a pre-placed actor's overlap updates inside the level flow's adoption
    // run once per component at its end (the adoption's entry and one call in OnComponentCollisionSettingsChanged). Before
    // the lab's stream zones (whose adoption zone then stays off). Start-up install when != 0 (lab: always), then live.
    OPF_INSTALL("FlowOverlapsOnce", InstallFlowOverlapsOnce(beforeGameCode, cfg.flowOverlapsOnce));
    // PrePlacedRecordGuard (crash guard, S-072): the adoption's "GUID not found" and "record without value" branches get the
    // record made by the game's Send_State and go on (1), or leave as for a missing level (2, or a cancelled pairing)
    // (start-up only; independent of FlowOverlapsOnce, which patches the same function's entry).
    OPF_INSTALL("PrePlacedRecordGuard", InstallPrePlacedRecordGuard(beforeGameCode, cfg.prePlacedRecordGuard, 0));
    // HeadCancelNoWait (S-057): one call inside the old engine's composite child loop (exe+0x67E6658; the lab's
    // CancelWaitProbe patches the task cancel's entry, which this call then still reaches). Start-up only.
    OPF_INSTALL("HeadCancelNoWait", InstallHeadCancelNoWait(beforeGameCode, cfg.headCancelNoWait));
    // RiderBindGuard (crash guard, S-073): two vtable slots (the multi-target controller's and BSAnimGroupSequence's
    // destructors), StoreTargets' calls and the controller reset's call; after AnimTeardownParallel, which checks
    // BSAnimGroupSequence's destructor.
    // Start-up install when on, then live.
    OPF_INSTALL("RiderBindGuard", InstallRiderBindGuard(beforeGameCode, cfg.riderBindGuard));
    // FurnitureStandUpFix (S-074; whose bug not settled yet): VPairedCharacter.IsDocked's exec function calls through our stub (one call
    // retargeted); start-up install when on, then live.
    OPF_INSTALL("FurnitureStandUpFix", InstallFurnitureStandUpFix(beforeGameCode, cfg.furnitureStandUpFix));
    // FarPawnMoveHalfRate / FarHorseMove (farmove; public 1.3.0): calm far pawns' and horses' movement tick at FarPawnMoveHz with
    // the summed step (not identical); slot 127 of both movement components' vtables, start-up install when either key != 0
    // (needs NpcCreationPacing), then live. After the lab's HorseMoveProbe (same horse slot: horses then not covered).
    if (cfg.farPawnMoveHalfRate || cfg.farHorseMove) {
        if (g_pacingHooked)
            OPF_INSTALL("FarPawnMoveHalfRate", InstallFarPawnMove(beforeGameCode, cfg.farPawnMoveHalfRate, cfg.farPawnMoveHz, cfg.farHorseMove, cfg.farPawnMoveMinDistance,
                               cfg.farPawnMoveMaxStepMs));
        else Log("[farmove] FarPawnMoveHalfRate: needs NpcCreationPacing, not installed");
    } else Log("[farmove] FarPawnMoveHalfRate and FarHorseMove off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CreatePreload (bigcreate; public 1.3.0): deferrable creates wait while their form asset / class loads asynchronously;
    // the form-asset lookup's entry detour, start-up install when != 0 (needs NpcCreationPacing: asked from its create hook).
    if (cfg.createPreload) {
        if (g_pacingHooked && OPF_INSTALL("CreatePreload", InstallCreatePreload(beforeGameCode))) {
            SetCreatePreload(cfg.createPreload);
            SetCreatePreloadNear(cfg.createPreloadNear);
            SetCreatePreloadEarly(cfg.createPreloadEarly);
        } else if (!g_pacingHooked) Log("[createpreload] CreatePreload: needs NpcCreationPacing, not installed");
    } else Log("[createpreload] CreatePreload off in OblivionPerfFix.ini (takes a restart to switch on)");
    // ImpactPreload (impactload): the impact table's hit-effect classes and the blood effect class loaded in the background
    // and kept; start-up install when != 0 (runs from NpcCreationPacing's frame-end hook), then live 0/1.
    if (cfg.impactPreload) {
        if (g_pacingHooked && OPF_INSTALL("ImpactPreload", InstallImpactPreload(beforeGameCode))) SetImpactPreload(cfg.impactPreload);
        else if (!g_pacingHooked) Log("[impactpreload] ImpactPreload: needs NpcCreationPacing, not installed");
    } else Log("[impactpreload] ImpactPreload off in OblivionPerfFix.ini (takes a restart to switch on)");
    // RowPreload (rowpreload): the grid change's three cell-request calls redirected; runs from CellBufferPacedEvict's grid hook
    // (installed above) and reads the menu state from NpcCreationPacing's frame-end hook; start-up when != 0, then live 0/1.
    if (cfg.rowPreload) {
        if (!g_pacingHooked) Log("[rowpreload] RowPreload: needs NpcCreationPacing, not installed");
        else if (!CellBufferPacedEvictInstalled()) Log("[rowpreload] RowPreload: needs CellBufferPacedEvict, not installed");
        else if (OPF_INSTALL("RowPreload", InstallRowPreload(beforeGameCode))) SetRowPreload(cfg.rowPreload);
    } else Log("[rowpreload] RowPreload off in OblivionPerfFix.ini (takes a restart to switch on)");
    // CellObjectPreload (preload, S-008): no patch of its own; RowPreload feeds it the cells loaded ahead (old-engine thread),
    // NpcCreationPacing's frame-end hook runs its requests, CreatePreload's readers find what is missing; start-up when != 0,
    // then live 0/1.
    bool cellObjectPreloadOn = false;
    if (cfg.cellObjectPreload) {
        if (!g_pacingHooked) Log("[cellpreload] CellObjectPreload: needs NpcCreationPacing, not installed");
        else if (OPF_INSTALL("CellObjectPreload", InstallCellObjectPreload(beforeGameCode, CreatePreloadInstalled() && cfg.createPreload != 0, RowPreloadInstalled()))) {
            cellObjectPreloadOn = true;
            SetCellObjectPreload(cfg.cellObjectPreload);
            SetCellObjectPreloadRelook(cfg.cellObjectPreloadRelook);
        }
    }
    if (cfg.cellObjectPreloadRelook && !cellObjectPreloadOn)  // review revbookrelook S4: say why the sub-option does nothing
        Log("[cellpreload] CellObjectPreloadRelook 1 has no effect: it needs CellObjectPreload, which is %s",
            cfg.cellObjectPreload ? "not installed (see the line above)" : "0 (takes a restart to switch on)");
    // CreateAhead (aheadport): the spawner's SpawnActor call redirected; runs from NpcCreationPacing's create and frame-end
    // hooks, asks CreatePreload for classes, RowPreload feeds it the cells loaded ahead; start-up when != 0, then live 0/1.
    if (cfg.createAhead) {
        if (!g_pacingHooked) Log("[createahead] CreateAhead: needs NpcCreationPacing, not installed");
        else if (!cfg.createPreload) Log("[createahead] CreateAhead: needs CreatePreload, not installed");
        else if (!g_saveBytesHooked) Log("[createahead] CreateAhead: needs the save-start hook (SaveGameToMemory's call sites), not installed");
        else {
            SetCreateAheadPool(cfg.createAheadPool);  // before the install, so its log line names the pool size (rev-pool N1)
            SetCreateAheadLevelled(cfg.createAheadLevelled);
            SetCreateAheadMenuKeep(cfg.createAheadMenuKeep);
            SetCreateAheadDue(cfg.createAheadDueMs);
            if (OPF_INSTALL("CreateAhead", InstallCreateAhead(beforeGameCode))) SetCreateAhead(cfg.createAhead, cfg.createAheadSlackMs);
        }
    }
    // OldWindowNullShowSkip (S-156): the old engine loop's ShowWindow call on its never-created window; start-up
    // install when != 0, then live. Before the lab ShowWindowProbe, which chains behind it (selftest_installorder.h).
    if (cfg.oldWindowNullShowSkip)
        OPF_INSTALL("OldWindowNullShowSkip", InstallOldWindowNullShowSkip(beforeGameCode, cfg.oldWindowNullShowSkip));
    else Log("[oldwinshow] OldWindowNullShowSkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    // OtFrameTrim (fightcost; public 1.3.0): the OT frame-start sleep's call and the node profiler timer's entry; start-up
    // install when != 0, then live 0..3.
    if (cfg.otFrameTrim) OPF_INSTALL("OtFrameTrim", InstallOtFrameTrim(beforeGameCode, cfg.otFrameTrim));
    else Log("[otframe] OtFrameTrim off in OblivionPerfFix.ini (takes a restart to switch on)");
    // LooseMissCache (fightot2; public 1.3.0): the file finder's two _access calls; start-up install when != 0, then live.
    if (cfg.looseMissCache) OPF_INSTALL("LooseMissCache", InstallLooseMissCache(beforeGameCode, cfg.looseMissCache));
    else Log("[loosemiss] LooseMissCache off in OblivionPerfFix.ini (takes a restart to switch on)");
    // MenuFileCache (menufile, S-050 / S-051): the file get's one call of the menu XML loader (exe+0x66F9024); start-up
    // install when != 0, then live.
    if (cfg.menuFileCache || cfg.oldRowsSlim)
        OPF_INSTALL(cfg.menuFileCache ? "MenuFileCache" : "OldRowsSlim", InstallMenuFileCache(beforeGameCode, cfg.menuFileCache));
    else Log("[menufile] MenuFileCache off in OblivionPerfFix.ini (takes a restart to switch on)");
    // OldRowsSlim (conts, S-051): works in that stub, patches nothing itself; so it must come after it (selftest_installorder.h).
    if (cfg.oldRowsSlim) OPF_INSTALL("OldRowsSlim", InstallOldRowsSlim(cfg.oldRowsSlim));
    // LumenCardsNarrow (lumenfixa; public 1.3.0): the Lumen mapping upload narrowed to the changed instances (identical); start-up
    // install when != 0, then live. Before the lab's LumenCardsProbe: it reads the call the probe redirects.
    if (OPF_INSTALL("LumenCardsNarrow", InstallLumenCardsNarrow(beforeGameCode, cfg.lumenCardsNarrow))) g_lumenNarrowHooked = true;
    // LumenScanCull (lumenscan; public since 1.4.0): Lumen's CPU primitive scan reads only the blocks of groups that can emit a
    // request (identical; the idea is Epic's, UE 5.6.0); after LumenCardsNarrow (shares its lists' reset hook; without it, a
    // reset-only patch at the same site); start-up install when != 0, then live 0 / 1 / 2.
    if (OPF_INSTALL("LumenScanCull", InstallLumenScanCull(beforeGameCode, cfg.lumenScanCull))) g_lumenScanHooked = true;
    // PowerAttackAnimKeep (humananim): the old engine's animation release leaves a power-attack file in its map at count 0
    // when the last holder lets go (8 bytes in the release's tail); start-up install when != 0 (lab: always), then live.
    OPF_INSTALL("PowerAttackAnimKeep", InstallPowerAttackAnimKeep(beforeGameCode, cfg.powerAttackAnimKeep));
    // GcPassAfterBusy (gchold): a due timer GC pass waits through busy frames with the engine's own one-frame delay, up to
    // a bound; one 6-byte call on ConditionalCollectGarbage's timer path. Start-up when != 0 (lab: always), then live.
    // Before the lab's SpikeStages, which puts a jump on the function's entry (rev98c M1; the discovery also accepts that jump).
    // GcPrepAhead (gcprepbuild) runs from the same hook, so it is installed when either key is on (for GcPrepAhead only
    // once its own code and the GC lock were found: no hook with nothing to do; review N2).
    OPF_INSTALL("GcPassAfterBusy", InstallGcPassAfterBusy(beforeGameCode, cfg.gcPassAfterBusy, cfg.gcPrepAhead != 0 && beforeGameCode && GcPrepAheadFindable()));
    // GcPrepAhead (gcprepbuild, S-041): the engine's PrepareStreamedOutLevelForGC for the oldest pending levels in calm frames
    // of the last second before a GC pass, from GcPassAfterBusy's hook (no code patched of its own). Start-up when != 0 (lab:
    // always), then live.
    OPF_INSTALL("GcPrepAhead", InstallGcPrepAhead(beforeGameCode, cfg.gcPrepAhead));
    // CapSleepSkip (repathdefer): the cap's wait before a frame known to carry a GC pass or a cell-removal step is shortened;
    // one 6-byte call in UpdateTimeAndHandleMaxTickRate, written at start-up only when != 0; then live. After NpcCreationPacing
    // (its cap hook decides) and GcPassAfterBusy (its readings: the GC timer, FApp::DeltaTime) are installed (repathdefertest:
    // installed before GcPassAfterBusy it always found it missing and was never installed).
    if (g_pacingHooked && OPF_INSTALL("CapSleepSkip", InstallCapSleepSkip(beforeGameCode, cfg.capSleepSkip))) SetCapSleepSkip(cfg.capSleepSkip, cfg.capSleepSkipMaxMs, cfg.capSleepSkipAddBack);
    // MenuCloseCapSkip (menuclosecap, S-039): no cap wait before the frame in which a closing menu gives the world back. The same
    // call site as CapSleepSkip (NpcCreationPacing's cap hook), plus the old engine's close messages (shared with MenuGpuWarm).
    // Lab builds install it always (live A/B); public: only if on at start-up; then live.
    const bool menuCapInstall = cfg.menuCloseCapSkip != 0;
    if (!menuCapInstall) Log("[menucap] MenuCloseCapSkip off in OblivionPerfFix.ini (takes a restart to switch on)");
    else if (!g_pacingHooked) Log("[menucap] MenuCloseCapSkip needs NpcCreationPacing: not installed");
    else if (OPF_INSTALL("MenuCloseCapSkip", InstallMenuCloseCapSkip(beforeGameCode))) SetMenuCloseCapSkip(cfg.menuCloseCapSkip != 0);
    // GcMarkPriority (gc104): ProcessAsync's two ProcessSync pointers (4-byte lea displacements) go through our wrapper, which
    // raises a below-normal task worker for its mark part. Start-up when != 0 (lab: always, the lab GcMarkProbe watches it).
    OPF_INSTALL("GcMarkPriority", InstallGcMarkPriority(beforeGameCode, cfg.gcMarkPriority));
    // BodyRemovalSpread: a streamed-out level's instance bodies terminated over frames; three call sites and the physics
    // scene's deleting-destructor slot, installed at start-up when != 0 (lab: always) and NpcCreationPacing's frame hooks
    // are in (it drains at their post-actor tick), then live. After the lab's probes (as in the lab, where it was first run).
    OPF_INSTALL("BodyRemovalSpread", InstallBodyRemovalSpread(beforeGameCode, cfg.bodyRemovalSpread, cfg.bodyRemovalSpreadPerFrame, cfg.bodyRemovalSpreadMaxFrames,
                             cfg.bodyRemovalSpreadMin, cfg.bodyRemovalSpreadNearM, g_pacingHooked, g_iniPath.c_str()));
    // StreamOutEndPlaySlice (epicport; Epic UE 5.6.0 dfeb9ecce7): a streamed-out level's EndPlay in batches inside
    // RemoveFromWorld's time limit; chained after BodyRemovalSpread on the same call, so installed after it. Start-up when
    // != 0 (lab: always), then live.
    OPF_INSTALL("StreamOutEndPlaySlice", InstallStreamOutEndPlaySlice(beforeGameCode, cfg.streamOutEndPlaySlice));
    // ResetLoadersNoFlush (epicport; Epic UE 5.4.0 0d790f0ba5): ResetLoaders of a package without a loader linker does not
    // wait for every load in flight (the bow-draw rename). Start-up when on (lab: always, counting), then live.
    OPF_INSTALL("ResetLoadersNoFlush", InstallResetLoadersNoFlush(beforeGameCode, cfg.resetLoadersNoFlush));
    // StartupBarFinish (loader106; S-058): the old engine's loading-bar finish loops (LoadingMenu's destructor, the load's
    // finish) through a stub at their step call; key 1 ends the first loading menu's loop (start-up) at its first step.
    // Start-up when != 0 (lab: always, timing the loops), then live.
    OPF_INSTALL("StartupBarFinish", InstallStartupBarFinish(beforeGameCode, cfg.startupBarFinish));
    // TopicSort (gapfix; S-058): the old engine's dialogue-topic list sort (a bubble sort) runs as a stable merge sort with
    // the game's own _stricmp (identical order). Start-up when != 0 (lab: always, timing the sorts), then live.
    OPF_INSTALL("TopicSort", InstallTopicSort(beforeGameCode, cfg.topicSort));
    // FormCastCache (s058cut; S-058): the old engine's per-form component table (26 dynamic_casts, exe+0x692E4D0) written
    // from a cache per form class (classes whose RTTI makes every cast a constant offset). Start-up when != 0, then live.
    OPF_INSTALL("FormCastCache", InstallFormCastCache(beforeGameCode, cfg.formCastCache));
    // OwnerScanHint (s058cut; S-058): the info reset's topic-of-info walk (exe+0x684DB60) checks the topic of the previous
    // answer first (the start-up burst only). Start-up when != 0, then live.
    OPF_INSTALL("OwnerScanHint", InstallOwnerScanHint(beforeGameCode, cfg.ownerScanHint));
    // EquipRefreshOneSpawn (povkeep; S-050): the equipment-slot refresh's redundant SetChildActorClass skipped for a same-class
    // slot (its own CreateChildActor right after builds the clothing actor once). After ClothRegisterLiteRefresh's search and the
    // lab EquipRefreshProbe (both read the call this redirects; ClothRegister also accepts EquipRefreshOneSpawnSetClass()).
    // Start-up when != 0, then live.
    // EquipRefreshKeepActor (clothkeep; S-050; optional tweak): inside SwitchPOV the same-class refresh also skips its own
    // CreateChildActor (the player's clothing actor stays); same call-site hook plus SwitchPOV's entry and the CreateChildActor call.
    const bool labPov = false;
    OPF_INSTALL("EquipRefreshOneSpawn", InstallEquipRefreshOneSpawn(beforeGameCode, cfg.equipRefreshOneSpawn, cfg.equipRefreshKeepActor, labPov));
    // UnfreezeClothSkip (dlgedge; S-050): the freeze restore's cloth walk (every level actor's skeletal meshes) replaced by the
    // RecreateClothingActors calls of the registered legacy-clothing components the walk would reach (design B); the entry is
    // watched from the start to keep the registry. Start-up when != 0, then live.
    // UnfreezeClothCarry (dlgclose3; S-050) uses the same hooks (installed when either key is on at start-up).
    OPF_INSTALL("UnfreezeClothSkip", InstallUnfreezeClothSkip(beforeGameCode, cfg.unfreezeClothSkip, cfg.unfreezeWalkProbe != 0,
                                                              cfg.unfreezeClothCarry, cfg.clothBuildFar != 0));
    // ClothBuildFar (goblin; S-005): asked by the same entry hook; needs NpcCreationPacing (its create and frame-end hooks)
    if (cfg.clothBuildFar && !g_pacingHooked) Log("[clothfar] ClothBuildFar: needs NpcCreationPacing: off");
    SetClothBuildFar(cfg.clothBuildFar && g_pacingHooked);
    // InstanceBufferFloor: the GPU scene instance buffer at 192 MiB at its first large need (inside GpuSceneKeepCapacity's reserve;
    // no patch of its own; the lab build also patches lab SceneBufferFloorMiB and times the buffer's creations); start-up only.
    OPF_INSTALL("InstanceBufferFloor", InstallBufferFloor(beforeGameCode, cfg.instanceBufferFloor, g_gpuSceneHooked, g_iniPath.c_str()));
    // PairReleaseOnce (game bug fix): RunSession's and the drain's early release of a pairing session's buffer ids go to
    // counting stubs (each id released once, by the destructor); start-up only. Lab: also PairRaceProbe (own key).
    OPF_INSTALL("PairReleaseOnce", InstallPairRace(beforeGameCode, cfg.pairReleaseOnce, g_iniPath.c_str()));
    // LoadingScreenKeepsMoving (S-115): eleven entry detours, so after every other fix (their pattern searches still see the
    // game's own first bytes); it reads the frame generation watch and the RHI fence set up above. Start-up only.
    // Default 0: nothing is searched for, hooked or patched.
    {
        int loadMove = cfg.loadingScreenKeepsMoving == 1 ? 1 : 0;
        int loadMoveProbe = 0;
        if (loadMove) OPF_INSTALL("LoadingScreenKeepsMoving", InstallLoadMove(beforeGameCode, loadMove, loadMoveProbe));
        else Log("[loadmove] LoadingScreenKeepsMoving=0 in OblivionPerfFix.ini (takes a restart to switch on)");
    }

    {
        // Start-up cost: the whole Init and its pattern searches (OBSE route: the game's main thread waits for it).
        LARGE_INTEGER now, freq;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);
        const ScanStats scan = GetScanStats();
        FILETIME created, exited, kernel, user, wall;
        unsigned long long sinceStart = 0;  // ms since the process was created
        if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
            GetSystemTimePreciseAsFileTime(&wall);
            const auto u64 = [](const FILETIME& f) { return static_cast<unsigned long long>(f.dwHighDateTime) << 32 | f.dwLowDateTime; };
            if (u64(wall) > u64(created)) sinceStart = (u64(wall) - u64(created)) / 10000;
        }
        Log("[startup] fixes set up in %llu ms (%llu ms after the process started): %llu pattern searches over %llu MB took %llu ms%s",
            QpcToMicroseconds(static_cast<uint64_t>(now.QuadPart - initStart.QuadPart), static_cast<uint64_t>(freq.QuadPart)) / 1000,
            sinceStart, scan.calls, scan.bytes >> 20, scan.microseconds / 1000,
            scan.mismatches ? " (ScanVerify: MISMATCHES, see above)" : "");
        if (const uint64_t hooks = ForeignHooksMet())
            Log("[hook] %llu other mods' hook(s) met while setting up (the [hook] lines above)", static_cast<unsigned long long>(hooks));
        if (const uint64_t retries = CodeWriteRetries())
            Log("[hook] %llu code write(s) retried: the page's protection changed under them (another mod patching at the same time)", static_cast<unsigned long long>(retries));
    }
    // From here on a background thread writes the log (before: the thread that logged, often the game thread, waited for
    // each line's disk write); start-up above stays synchronous. Also guards the exe's TerminateProcess import.
    LogGoAsync(game.base);
    // HangReport: the watchdog's frame clock (the engine's GFrameCounter, else NpcCreationPacing's frames)
    if (cfg.crashReport && cfg.hangReport) OPF_INSTALL("HangReport", InstallHangReport(cfg.hangReportSeconds, g_pacingHooked));
    else if (!cfg.hangReport) Log("[hang] HangReport off in OblivionPerfFix.ini (takes a restart to switch on)");
    CustomIniWarnUnknown();  // OblivionPerfFixCustom.ini keys / sections this build has not read (typos, removed keys)
    static Config atStart;  // MonitorThread's settings until its first look at the files
    atStart = cfg;
    if (HANDLE t = CreateThread(nullptr, 0, MonitorThread, &atStart, 0, nullptr)) CloseHandle(t);
}

}  // namespace
}  // namespace opf

// ---- OBSE64 plugin interface (declared here to avoid depending on OBSE64 headers) ----
struct OBSEInterface {
    uint32_t obse64Version;
    uint32_t runtimeVersion;
    uint32_t editorVersion;
    uint32_t isEditor;
    // further members unused
};

struct OBSEPluginVersionData {
    enum { kVersion = 1 };
    enum { kAddressIndependence_Signatures = 1 << 0 };
    enum { kStructureIndependence_NoStructs = 1 << 0 };
    uint32_t dataVersion;
    uint32_t pluginVersion;
    char name[256];
    char author[256];
    uint32_t addressIndependence;
    uint32_t structureIndependence;
    uint32_t compatibleVersions[16];
    uint32_t seVersionRequired;
    uint32_t reservedNonBreaking;
    uint32_t reservedBreaking;
    uint8_t reserved[512];
};

extern "C" {
__declspec(dllexport) OBSEPluginVersionData OBSEPlugin_Version = {
    OBSEPluginVersionData::kVersion,
    0x020100,  // plugin version 2.1.0
    "OblivionPerfFix",
    "OblivionPerfFix",
    // Addresses come from byte-pattern scans and we use no OBSE game structures,
    // so the plugin is version independent: OBSE64 loads it on any game version.
    OBSEPluginVersionData::kAddressIndependence_Signatures,
    OBSEPluginVersionData::kStructureIndependence_NoStructs,
    {0},
    0,
    0,
    0,
    {},
};

__declspec(dllexport) bool OBSEPlugin_Load(const OBSEInterface* obse)
{
    if (obse && obse->isEditor) return false;
    opf::Init("OBSE64 plugin", true, opf::LoadStage::BeforeWinMain);  // checked in Init
    return true;
}
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_DETACH) {
        // the game's normal end (ExitProcess, reserved != null: every other thread has ended): a crash record still pending
        // (CrashReport), then the log's last lines
        opf::CrashReportProcessExit(reserved != nullptr);
        opf::LogProcessExit(reserved != nullptr);
        return TRUE;
    }
    if (reason == DLL_PROCESS_ATTACH) {
        opf::g_self = module;
        DisableThreadLibraryCalls(module);
        if (_wcsicmp(opf::FileName(opf::ModulePath(module)).c_str(), L"version.dll") == 0) {
            const bool proxyOk = opf::ResolveVersionProxy();
            // Runs before the game's own code: the patches are plain code/vtable writes with no
            // dependency on game state, so they are safe to apply here.
            opf::Init("version.dll proxy", proxyOk, opf::LoadStage::InDllMain);
        }
    }
    return TRUE;
}
