// Reads OblivionPerfFix.ini (next to the DLL) into a Config. A missing key keeps its default from common.h.
// main.cpp calls this at start-up and then whenever the ini or the custom ini changed (MonitorThread looks once a second:
// IniRound in ini_round.cpp), so most fixes can be switched live. The result must depend on the two files alone.
#include "common.h"

#include <algorithm>

namespace opf {

Config LoadConfig(const wchar_t* iniPath)
{
    Config c;
    auto get = [&](const wchar_t* section, const wchar_t* key, int def) {
        return static_cast<int>(GetPrivateProfileIntW(section, key, def, iniPath));
    };
    c.boneUploadStores = get(L"Fixes", L"BoneUploadStores", c.boneUploadStores) != 0;
    c.atmosphereDirtyFilter = get(L"Fixes", L"AtmosphereDirtyFilter", c.atmosphereDirtyFilter) != 0;
    c.atmosphereLightFastPath = get(L"Fixes", L"AtmosphereLightFastPath", c.atmosphereLightFastPath) != 0;
    c.atmosphereLightCloudPath = get(L"Fixes", L"AtmosphereLightCloudPath", c.atmosphereLightCloudPath) != 0;
    c.rdgParallelTranslate = get(L"Fixes", L"RdgParallelTranslate", c.rdgParallelTranslate);
    c.rdgFrameFence = get(L"Fixes", L"RdgFrameFence", c.rdgFrameFence) != 0;
    c.viewRenameGuard = get(L"Fixes", L"ViewRenameGuard", c.viewRenameGuard);
    c.rdgSubmitBatch = get(L"Fixes", L"RdgSubmitBatch", c.rdgSubmitBatch);
    c.rdgSubmitMaxAgeUs = get(L"Fixes", L"RdgSubmitMaxAgeUs", c.rdgSubmitMaxAgeUs);
    c.rdgSubmitBatchMacOff = get(L"Fixes", L"RdgSubmitBatchMacOff", c.rdgSubmitBatchMacOff);
    c.clothConfigCache = get(L"Fixes", L"ClothConfigCache", c.clothConfigCache) != 0;
    c.frozenClothStretchFix = get(L"Fixes", L"FrozenClothStretchFix", c.frozenClothStretchFix) != 0;
    c.npcFadeInNoRebuild = get(L"Fixes", L"NpcFadeInNoRebuild", c.npcFadeInNoRebuild) != 0;
    c.prepareCollisionBehindLoadingScreen =
        get(L"Fixes", L"PrepareCollisionBehindLoadingScreen", c.prepareCollisionBehindLoadingScreen) != 0;
    c.editorIdLookupGuard = get(L"Fixes", L"NameLookupCrashGuard", c.editorIdLookupGuard) != 0;
    c.trapCrashGuard = get(L"Fixes", L"TrapCrashGuard", c.trapCrashGuard) != 0;
    c.horseFadeCrashGuard = get(L"Fixes", L"HorseFadeCrashGuard", c.horseFadeCrashGuard) != 0;
    c.starlightWorldChangeFix = get(L"Fixes", L"StarlightWorldChangeFix", c.starlightWorldChangeFix) != 0;
    c.starlightLoadFix = get(L"Fixes", L"StarlightLoadFix", c.starlightLoadFix) != 0;
    c.persuasionSubtitleFix = get(L"Fixes", L"PersuasionSubtitleFix", c.persuasionSubtitleFix) != 0;
    c.ghostRemainsFix = get(L"Fixes", L"GhostRemainsFix", c.ghostRemainsFix) != 0;
    c.taskMapReadGuard = get(L"Fixes", L"TaskMapReadGuard", c.taskMapReadGuard) != 0;
    c.pairedRefLoadedGuard = get(L"Fixes", L"PairedRefLoadedGuard", c.pairedRefLoadedGuard) != 0;
    c.goneObjectCommandGuard = get(L"Fixes", L"GoneObjectCommandGuard", c.goneObjectCommandGuard) != 0;
    c.padBluetoothFix = get(L"Fixes", L"PadBluetoothFix", c.padBluetoothFix) != 0;
    c.riddenHorseRemovalFix = get(L"Fixes", L"RiddenHorseRemovalFix", c.riddenHorseRemovalFix) != 0;
    c.dialogueSubtitlesSettingFixObsolete = get(L"Fixes", L"DialogueSubtitlesSettingFix", -1);  // removed key: logged only
    c.effectShaderAfterLoadFix = get(L"Fixes", L"EffectShaderAfterLoadFix", c.effectShaderAfterLoadFix) != 0;
    c.activeEffectShaderAfterLoadFix = get(L"Fixes", L"ActiveEffectShaderAfterLoadFix", c.activeEffectShaderAfterLoadFix) != 0;
    c.bowSneakAttackFix = get(L"Fixes", L"BowSneakAttackFix", c.bowSneakAttackFix) != 0;
    c.stuckEffectLookFix = get(L"Fixes", L"StuckEffectLookFix", c.stuckEffectLookFix) != 0;
    c.switchLookRestoreFix = get(L"Fixes", L"SwitchLookRestoreFix", c.switchLookRestoreFix) != 0;
    c.switchLookApplyFix = get(L"Fixes", L"SwitchLookApplyFix", c.switchLookApplyFix) != 0;
    c.mapTitleFix = get(L"Fixes", L"MapTitleFix", c.mapTitleFix) != 0;
    c.persuasionWheelResetFix = get(L"Fixes", L"PersuasionWheelResetFix", c.persuasionWheelResetFix) != 0;
    c.dialogueWeaponShadowFix = get(L"Fixes", L"DialogueWeaponShadowFix", c.dialogueWeaponShadowFix) != 0;
    c.persuasionReturnLineFix = get(L"Fixes", L"PersuasionReturnLineFix", c.persuasionReturnLineFix) != 0;
    c.gateParentStateFix = get(L"Fixes", L"GateParentStateFix", c.gateParentStateFix) != 0;
    c.worldSoundPositionFix = get(L"Fixes", L"WorldSoundPositionFix", c.worldSoundPositionFix) != 0;
    c.swimSoundPositionFix = get(L"Fixes", L"SwimSoundPositionFix", c.swimSoundPositionFix) != 0;
    c.waterVolumeDryGroundFix = get(L"Fixes", L"WaterVolumeDryGroundFix", c.waterVolumeDryGroundFix) != 0;
    c.arrowHitSoundFix = get(L"Fixes", L"ArrowHitSoundFix", c.arrowHitSoundFix) != 0;
    c.pairReleaseOnce = get(L"Fixes", L"PairReleaseOnce", c.pairReleaseOnce);
    c.autosaveFollowsMenu = get(L"Fixes", L"AutosaveFollowsMenu", c.autosaveFollowsMenu) != 0;
    c.saveThumbLeftoverFix = get(L"Fixes", L"SaveThumbLeftoverFix", c.saveThumbLeftoverFix) != 0;
    c.menuShotRebindFix = get(L"Fixes", L"MenuShotRebindFix", c.menuShotRebindFix) != 0;
    c.havokPickWarningGuard = get(L"Fixes", L"HavokPickWarningGuard", c.havokPickWarningGuard) != 0;
    c.frameGenCrashGuard = get(L"Fixes", L"FrameGenCrashGuard", c.frameGenCrashGuard) != 0;
    c.objectReplaceGuard = get(L"Fixes", L"ObjectReplaceCrashGuard", c.objectReplaceGuard);
    c.taskWaitDeadlockGuard = get(L"Fixes", L"TaskWaitDeadlockGuard", c.taskWaitDeadlockGuard);
    c.psoCompileThreadPool = get(L"Fixes", L"PsoCompileThreadPool", c.psoCompileThreadPool);
    c.psoCompileThreadPoolPriority = get(L"Fixes", L"PsoCompileThreadPoolPriority", c.psoCompileThreadPoolPriority);
    c.frameGenAsyncCompute = get(L"Fixes", L"FrameGenAsyncCompute", c.frameGenAsyncCompute) != 0;
    c.frameGenCameraInfo = get(L"Fixes", L"FrameGenCameraInfo", c.frameGenCameraInfo) != 0;
    c.frameGenPacingTuning = get(L"Fixes", L"FrameGenPacingTuning", c.frameGenPacingTuning);
    c.frameGenOffRaceFix = get(L"Fixes", L"FrameGenOffRaceFix", c.frameGenOffRaceFix);
    if (c.frameGenOffRaceFix < 0 || c.frameGenOffRaceFix > 2) c.frameGenOffRaceFix = 1;
    c.displayModeCache = get(L"Fixes", L"DisplayModeCache", c.displayModeCache) != 0;
    c.monitorNativeFromWindows = get(L"Fixes", L"MonitorNativeFromWindows", c.monitorNativeFromWindows) != 0;
    c.fullscreenAllResolutions = get(L"Fixes", L"FullscreenAllResolutions", c.fullscreenAllResolutions) != 0;
    c.separableSkinAbove4K = get(L"Fixes", L"SeparableSkinAbove4K", c.separableSkinAbove4K) != 0;
    c.screenshotFilterFast = get(L"Fixes", L"MenuScreenshotFilter", c.screenshotFilterFast) != 0;
    c.screenshotReadbackConvert = get(L"Fixes", L"ScreenshotReadbackConvert", c.screenshotReadbackConvert);
    c.screenshotParallel = get(L"Fixes", L"ScreenshotParallel", c.screenshotParallel);
    c.slotClickPayloadCopy = get(L"Fixes", L"SlotClickPayloadCopy", c.slotClickPayloadCopy);
    c.hdrMenuRows = get(L"Fixes", L"HdrMenuRows", c.hdrMenuRows) != 0;
    c.dlssRayReconstruction = get(L"Fixes", L"DlssRayReconstruction", c.dlssRayReconstruction) != 0;
    c.hudAspectRow = get(L"Fixes", L"HudAspectRow", c.hudAspectRow) != 0;
    c.hdrGamma22 = get(L"Fixes", L"HdrGamma22", c.hdrGamma22) != 0;
    c.hdrGamma22White = get(L"Fixes", L"HdrGamma22White", c.hdrGamma22White);
    c.hdrMenuBackground = get(L"Fixes", L"HdrMenuBackground", c.hdrMenuBackground) != 0;
    c.hdrSaveThumbnail = get(L"Fixes", L"HdrSaveThumbnail", c.hdrSaveThumbnail) != 0;
    c.restoreFsrAfterAltTab = get(L"Fixes", L"RestoreFsrAfterAltTab", c.restoreFsrAfterAltTab) != 0;
    c.questMenuGamepadAFix = get(L"Fixes", L"QuestMenuGamepadAFix", c.questMenuGamepadAFix) != 0;
    c.hudWeaponIconFix = get(L"Fixes", L"HudWeaponIconFix", c.hudWeaponIconFix) != 0;
    c.waterReflectionFogFix = get(L"Fixes", L"WaterReflectionFogFix", c.waterReflectionFogFix) != 0;
    c.rayHitCloudShade = get(L"Fixes", L"RayHitCloudShade", c.rayHitCloudShade);
    c.rayTracedLeavesFix = get(L"Fixes", L"RayTracedLeavesFix", c.rayTracedLeavesFix) != 0;
    c.landscapeRtRefitSkip = get(L"Fixes", L"LandscapeRtRefitSkip", c.landscapeRtRefitSkip);
    c.skyCaptureSpread = get(L"Fixes", L"SkyCaptureSpread", c.skyCaptureSpread);
    c.engineAsyncComputeOff = get(L"Fixes", L"EngineAsyncComputeOff", c.engineAsyncComputeOff);
    c.waterReflectionRayTraced = get(L"Fixes", L"WaterReflectionRayTraced", c.waterReflectionRayTraced);
    if (c.waterReflectionRayTraced != 2) c.waterReflectionRayTraced = c.waterReflectionRayTraced != 0;  // any other value: as 1, as before there was a 2
    c.fgCopySkip = get(L"Fixes", L"FgCopySkip", c.fgCopySkip) != 0;
    c.naniteReadbackTrim = get(L"Fixes", L"NaniteReadbackTrim", c.naniteReadbackTrim);
    c.deepWaterBedSkip = get(L"Fixes", L"DeepWaterBedSkip", c.deepWaterBedSkip);
    c.waterRaySortGroups = get(L"Fixes", L"WaterRaySortGroups", c.waterRaySortGroups);
    c.rtDeadInstanceTrim = get(L"Fixes", L"RtDeadInstanceTrim", c.rtDeadInstanceTrim);
    c.lightShaftZeroSkip = get(L"Fixes", L"LightShaftZeroSkip", c.lightShaftZeroSkip);
    c.waterFarTrees = get(L"Fixes", L"WaterFarTrees", c.waterFarTrees) == 1;
    c.rayHitSunReach = std::clamp(get(L"Fixes", L"RayHitSunReach", c.rayHitSunReach), 0, 10);
    c.waterFarLandFit = get(L"Fixes", L"WaterFarLandFit", c.waterFarLandFit);  // 0, 1, 2; the far list takes anything else as 0 and says so
    c.waterReflectionSkyLight = get(L"Fixes", L"WaterReflectionSkyLight", c.waterReflectionSkyLight) != 0;
    c.lumenKeepArrayCapacity = get(L"Fixes", L"LumenKeepArrayCapacity", c.lumenKeepArrayCapacity) != 0;
    c.lumenGroupsPrior = get(L"Fixes", L"LumenGroupsPrior", c.lumenGroupsPrior);
    if (c.lumenGroupsPrior < 0) c.lumenGroupsPrior = 0;
    if (c.lumenGroupsPrior > 16 * 1024 * 1024) c.lumenGroupsPrior = 16 * 1024 * 1024;  // the grow policy's sanity cap
    c.uploadMemoryKeep = get(L"Fixes", L"UploadMemoryKeep", c.uploadMemoryKeep) != 0;
    c.uploadMemoryKeepFrames = get(L"Fixes", L"UploadMemoryKeepFrames", c.uploadMemoryKeepFrames);
    c.uploadPagesToKeep = get(L"Fixes", L"UploadPagesToKeep", c.uploadPagesToKeep);
    c.uploadReleaseRampFrames = get(L"Fixes", L"UploadReleaseRampFrames", c.uploadReleaseRampFrames);
    c.physicsTreeTimeSlicing = get(L"Fixes", L"PhysicsTreeTimeSlicing", c.physicsTreeTimeSlicing) != 0;
    c.physicsSliceIterations = get(L"Fixes", L"PhysicsSliceIterations", c.physicsSliceIterations);
    c.physicsSliceCopyKB = get(L"Fixes", L"PhysicsSliceCopyKB", c.physicsSliceCopyKB);
    c.physicsSliceAdaptive = get(L"Fixes", L"PhysicsSliceAdaptive", c.physicsSliceAdaptive) != 0;
    c.physicsFlushParallel = get(L"Fixes", L"PhysicsFlushParallel", c.physicsFlushParallel) != 0;
    c.physicsFlushMinChanges = get(L"Fixes", L"PhysicsFlushMinChanges", c.physicsFlushMinChanges);
    c.instanceClearReserve = get(L"Fixes", L"InstanceClearReserve", c.instanceClearReserve) != 0;
    c.parallelStaticBodies = get(L"Fixes", L"ParallelStaticBodies", c.parallelStaticBodies) != 0;
    c.parallelStaticBodiesMin = get(L"Fixes", L"ParallelStaticBodiesMin", c.parallelStaticBodiesMin);
    c.parallelStaticBodiesThreads = get(L"Fixes", L"ParallelStaticBodiesThreads", c.parallelStaticBodiesThreads);
    c.parallelMinProcessors = get(L"Fixes", L"ParallelMinProcessors", c.parallelMinProcessors);
    c.pipelinedSceneAdd = get(L"Fixes", L"PipelinedSceneAdd", c.pipelinedSceneAdd) != 0;
    c.pipelinedSceneAddMin = get(L"Fixes", L"PipelinedSceneAddMin", c.pipelinedSceneAddMin);
    c.dirtyTreeQuickInsert = get(L"Fixes", L"DirtyTreeQuickInsert", c.dirtyTreeQuickInsert) != 0;
    c.helperThreadCaches = get(L"Fixes", L"HelperThreadCaches", c.helperThreadCaches) != 0;
    c.bulkIndexInsert = get(L"Fixes", L"BulkIndexInsert", c.bulkIndexInsert) != 0;
    c.bulkIndexInsertMin = get(L"Fixes", L"BulkIndexInsertMin", c.bulkIndexInsertMin);
    c.physicsInternalFlushParallel = get(L"Fixes", L"PhysicsInternalFlushParallel", c.physicsInternalFlushParallel) != 0;
    c.physicsQueueShrinkOnce = get(L"Fixes", L"PhysicsQueueShrinkOnce", c.physicsQueueShrinkOnce) != 0;
    c.physicsDestroyBatch = get(L"Fixes", L"PhysicsDestroyBatch", c.physicsDestroyBatch);
    c.physicsDestroyBatchMin = get(L"Fixes", L"PhysicsDestroyBatchMin", c.physicsDestroyBatchMin);
    c.bodyRemovalSpread = get(L"Fixes", L"BodyRemovalSpread", c.bodyRemovalSpread);
    c.bodyRemovalSpreadPerFrame = get(L"Fixes", L"BodyRemovalSpreadPerFrame", c.bodyRemovalSpreadPerFrame);
    c.bodyRemovalSpreadMaxFrames = get(L"Fixes", L"BodyRemovalSpreadMaxFrames", c.bodyRemovalSpreadMaxFrames);
    c.bodyRemovalSpreadMin = get(L"Fixes", L"BodyRemovalSpreadMin", c.bodyRemovalSpreadMin);
    c.bodyRemovalSpreadNearM = get(L"Fixes", L"BodyRemovalSpreadNearM", c.bodyRemovalSpreadNearM);
    c.streamRegisterGranularity = get(L"Fixes", L"StreamRegisterGranularity", c.streamRegisterGranularity);
    c.streamInBudget = get(L"Fixes", L"StreamInBudget", c.streamInBudget);
    c.streamInHeavySkipMs = get(L"Fixes", L"StreamInHeavySkipMs", c.streamInHeavySkipMs);
    c.streamInHeavySkipMax = get(L"Fixes", L"StreamInHeavySkipMax", c.streamInHeavySkipMax);
    c.navQueryPriority = get(L"Fixes", L"NavQueryPriority", c.navQueryPriority);
    c.physicsSubstepCap = get(L"Fixes", L"PhysicsSubstepCap", c.physicsSubstepCap);
    c.lumenCardsNarrow = get(L"Fixes", L"LumenCardsNarrow", c.lumenCardsNarrow);
    c.lumenScanCull = get(L"Fixes", L"LumenScanCull", c.lumenScanCull);
    c.repathParallel = get(L"Fixes", L"RepathParallel", c.repathParallel);
    c.waterInfoSkip = get(L"Fixes", L"WaterInfoSkip", c.waterInfoSkip);
    c.waterInfoSpread = get(L"Fixes", L"WaterInfoSpread", c.waterInfoSpread);
    c.waterInfoSpreadNearM = get(L"Fixes", L"WaterInfoSpreadNearM", c.waterInfoSpreadNearM);
    c.waterInfoSpreadPerFrame = get(L"Fixes", L"WaterInfoSpreadPerFrame", c.waterInfoSpreadPerFrame);
    c.waterInfoSpreadMaxFrames = get(L"Fixes", L"WaterInfoSpreadMaxFrames", c.waterInfoSpreadMaxFrames);
    c.waterInfoSpreadMergeMs = get(L"Fixes", L"WaterInfoSpreadMergeMs", c.waterInfoSpreadMergeMs);
    c.waterInfoAfterCrossing = get(L"Fixes", L"WaterInfoAfterCrossing", c.waterInfoAfterCrossing);
    c.waterInfoAfterCrossingQuietMs = get(L"Fixes", L"WaterInfoAfterCrossingQuietMs", c.waterInfoAfterCrossingQuietMs);
    c.repathParallelMin = get(L"Fixes", L"RepathParallelMin", c.repathParallelMin);
    c.repathParallelThreads = get(L"Fixes", L"RepathParallelThreads", c.repathParallelThreads);
    c.repathEarly = get(L"Fixes", L"RepathEarly", c.repathEarly);
    c.repathDefer = get(L"Fixes", L"RepathDefer", c.repathDefer);
    c.menuCloseCapSkip = get(L"Fixes", L"MenuCloseCapSkip", c.menuCloseCapSkip);
    c.capSleepSkip = get(L"Fixes", L"CapSleepSkip", c.capSleepSkip);
    c.capSleepSkipMaxMs = get(L"Fixes", L"CapSleepSkipMaxMs", c.capSleepSkipMaxMs);
    c.capSleepSkipAddBack = get(L"Fixes", L"CapSleepSkipAddBack", c.capSleepSkipAddBack);
    c.repathDeferGraceUs = get(L"Fixes", L"RepathDeferGraceUs", c.repathDeferGraceUs);
    c.repathDeferMaxFrames = get(L"Fixes", L"RepathDeferMaxFrames", c.repathDeferMaxFrames);
    c.repathDeferTolerance = get(L"Fixes", L"RepathDeferTolerance", c.repathDeferTolerance);
    c.farPawnMoveHalfRate = get(L"Fixes", L"FarPawnMoveHalfRate", c.farPawnMoveHalfRate);
    c.farPawnMoveHz = get(L"Fixes", L"FarPawnMoveHz", c.farPawnMoveHz);
    c.farHorseMove = get(L"Fixes", L"FarHorseMove", c.farHorseMove);
    c.farPawnMoveMinDistance = get(L"Fixes", L"FarPawnMoveMinDistance", c.farPawnMoveMinDistance);
    c.farPawnMoveMaxStepMs = get(L"Fixes", L"FarPawnMoveMaxStepMs", c.farPawnMoveMaxStepMs);
    c.createPreload = get(L"Fixes", L"CreatePreload", c.createPreload);
    c.createPreloadNear = get(L"Fixes", L"CreatePreloadNear", c.createPreloadNear);
    c.oldWindowNullShowSkip = get(L"Fixes", L"OldWindowNullShowSkip", c.oldWindowNullShowSkip);
    c.otFrameTrim = get(L"Fixes", L"OtFrameTrim", c.otFrameTrim);
    c.looseMissCache = get(L"Fixes", L"LooseMissCache", c.looseMissCache);
    c.menuFileCache = get(L"Fixes", L"MenuFileCache", c.menuFileCache);
    c.menuFileCache = c.menuFileCache != 0 ? 1 : 0;
    c.oldRowsSlim = get(L"Fixes", L"OldRowsSlim", c.oldRowsSlim);
    if (c.oldRowsSlim) c.oldRowsSlim = 1;  // the public build has no compare mode: 2 reads as on
    c.prePlacedRecordGuard = get(L"Fixes", L"PrePlacedRecordGuard", c.prePlacedRecordGuard);
    if (c.prePlacedRecordGuard < 0 || c.prePlacedRecordGuard > 2) c.prePlacedRecordGuard = 1;  // 0 off, 1 on, 2 old exit; else on
    c.headCancelNoWait = get(L"Fixes", L"HeadCancelNoWait", c.headCancelNoWait) != 0 ? 1 : 0;
    c.riderBindGuard = get(L"Fixes", L"RiderBindGuard", c.riderBindGuard) != 0;
    c.furnitureStandUpFix = get(L"Fixes", L"FurnitureStandUpFix", c.furnitureStandUpFix) != 0;
    c.armsAfterSwimFix = get(L"Fixes", L"ArmsAfterSwimFix", c.armsAfterSwimFix) != 0;
    c.sceneClockCarry = get(L"Fixes", L"SceneClockCarry", c.sceneClockCarry) != 0;
    c.listRowStaleHighlightFix = get(L"Fixes", L"ListRowStaleHighlightFix", c.listRowStaleHighlightFix) != 0;
    c.weaponCameraStateFix = get(L"Fixes", L"WeaponCameraStateFix", c.weaponCameraStateFix) != 0;
    c.gamepadListHoverFix = get(L"Fixes", L"GamepadListHoverFix", c.gamepadListHoverFix) != 0;
    c.bowZoomReturnFix = get(L"Fixes", L"BowZoomReturnFix", c.bowZoomReturnFix) != 0;
    c.compassMountedHeadingFix = get(L"Fixes", L"CompassMountedHeadingFix", c.compassMountedHeadingFix) != 0;
    c.crimeBlockOverflowFix = get(L"Fixes", L"CrimeBlockOverflowFix", c.crimeBlockOverflowFix) != 0;
    c.noMonitorCrashFix = get(L"Fixes", L"NoMonitorCrashFix", c.noMonitorCrashFix) != 0;
    c.cloudEmptyLayerFix = get(L"Fixes", L"CloudEmptyLayerFix", c.cloudEmptyLayerFix);
    if (c.cloudEmptyLayerFix < 0 || c.cloudEmptyLayerFix > 2) c.cloudEmptyLayerFix = 0;
    c.horseTurnDeadBand = get(L"Fixes", L"HorseTurnDeadBand", c.horseTurnDeadBand);
    c.horseTurnDeadBandRead = c.horseTurnDeadBand;  // logged by NoteHorseTurnDeadBandIni when out of range
    if (c.horseTurnDeadBand < 0 || c.horseTurnDeadBand > 10) c.horseTurnDeadBand = 0;
    c.inventoryScriptWalkFix = get(L"Fixes", L"InventoryScriptWalkFix", c.inventoryScriptWalkFix) != 0;
    c.invWalkWatch = get(L"Fixes", L"InvWalkWatch", c.invWalkWatch);
    c.invWalkRepro = get(L"Fixes", L"InvWalkRepro", c.invWalkRepro);
    c.invWalkReproRef = get(L"Fixes", L"InvWalkReproRef", c.invWalkReproRef);
    c.invWalkReproMs = get(L"Fixes", L"InvWalkReproMs", c.invWalkReproMs);
    c.flowOverlapsOnce = get(L"Fixes", L"FlowOverlapsOnce", c.flowOverlapsOnce) == 1 ? 1 : 0;
    {
        const int v = get(L"Fixes", L"StartupBarFinish", c.startupBarFinish);
        c.startupBarFinish = v == 1 || v == 2 ? v : 0;
    }
    c.pluginPrefetch = get(L"Fixes", L"PluginPrefetch", c.pluginPrefetch) == 1 ? 1 : 0;
    c.menuFilePrefetch = get(L"Fixes", L"MenuFilePrefetch", c.menuFilePrefetch) == 1 ? 1 : 0;
    {
        const int v = get(L"Fixes", L"TopicSort", c.topicSort);
        c.topicSort = v == 1 ? 1 : 0;
    }
    {
        const int a = get(L"Fixes", L"FormCastCache", c.formCastCache), b = get(L"Fixes", L"OwnerScanHint", c.ownerScanHint);
        c.formCastCache = a == 1 ? 1 : 0;
        c.ownerScanHint = b == 1 ? 1 : 0;
    }
    c.powerAttackAnimKeep = get(L"Fixes", L"PowerAttackAnimKeep", c.powerAttackAnimKeep) != 0 ? 1 : 0;
    c.instanceBufferFloor = get(L"Fixes", L"InstanceBufferFloor", c.instanceBufferFloor);
    c.npcBodiesOneLock = get(L"Fixes", L"NpcBodiesOneLock", c.npcBodiesOneLock);
    c.clothRegisterLite = get(L"Fixes", L"ClothRegisterLite", c.clothRegisterLite);
    c.menuLoadPreload = get(L"Fixes", L"MenuLoadPreload", c.menuLoadPreload) != 0 ? 1 : 0;
    c.menuInputContextCache = get(L"Fixes", L"MenuInputContextCache", c.menuInputContextCache);
    {
        const int v = get(L"Fixes", L"UnfreezeClothSkip", c.unfreezeClothSkip);
        c.unfreezeClothSkip = v != 0 ? 1 : 0;
    }
    c.unfreezeClothCarry = get(L"Fixes", L"UnfreezeClothCarry", c.unfreezeClothCarry) != 0 ? 1 : 0;
    c.clothBuildFar = get(L"Fixes", L"ClothBuildFar", c.clothBuildFar) != 0 ? 1 : 0;
    c.equipRefreshOneSpawn = get(L"Fixes", L"EquipRefreshOneSpawn", c.equipRefreshOneSpawn) != 0 ? 1 : 0;
    c.equipRefreshKeepActor = get(L"Fixes", L"EquipRefreshKeepActor", c.equipRefreshKeepActor) != 0 ? 1 : 0;
    {
        const int v = get(L"Fixes", L"EquipRefreshKeepCloth", c.equipRefreshKeepCloth);
        c.equipRefreshKeepCloth = v == 1 || v == 2 ? v : 0;
    }
    c.clothRegisterLiteRefresh = get(L"Fixes", L"ClothRegisterLiteRefresh", c.clothRegisterLiteRefresh) != 0 ? 1 : 0;
    c.appearanceRefreshCloth = get(L"Fixes", L"AppearanceRefreshCloth", c.appearanceRefreshCloth);  // any value but 0 is 1 (the setter)
    c.menuFigureKeepCloth = get(L"Fixes", L"MenuFigureKeepCloth", c.menuFigureKeepCloth);
    if (c.menuFigureKeepCloth) c.menuFigureKeepCloth = 1;  // the public build has no lab value: 2 reads as on
    c.rigVmHashMemo = get(L"Fixes", L"RigVmHashMemo", c.rigVmHashMemo);
    c.rigLogicMapCache = get(L"Fixes", L"RigLogicMapCache", c.rigLogicMapCache);
    c.rtSceneBufferKeep = get(L"Fixes", L"RtSceneBufferKeep", c.rtSceneBufferKeep);
    c.dfAtlasKeep = get(L"Fixes", L"DfAtlasKeep", c.dfAtlasKeep);  // dfatlas
    if (c.dfAtlasKeep < 0 || c.dfAtlasKeep > 2) c.dfAtlasKeep = 1;
    c.dfObjectBufferKeep = get(L"Fixes", L"DfObjectBufferKeep", c.dfObjectBufferKeep) != 0 ? 1 : 0;  // rasavafix
    c.dfMappingReserve = get(L"Fixes", L"DfMappingReserve", c.dfMappingReserve) != 0 ? 1 : 0;
    c.dfAddSpread = get(L"Fixes", L"DfAddSpread", c.dfAddSpread) != 0 ? 1 : 0;
    c.dfAddSpreadBudget = get(L"Fixes", L"DfAddSpreadBudget", c.dfAddSpreadBudget);
    if (c.dfAddSpreadBudget < 256) c.dfAddSpreadBudget = 256;
    if (c.dfAddSpreadBudget > 1048576) c.dfAddSpreadBudget = 1048576;
    c.dfAddSpreadNearM = get(L"Fixes", L"DfAddSpreadNearM", c.dfAddSpreadNearM);
    if (c.dfAddSpreadNearM < 0) c.dfAddSpreadNearM = 0;
    if (c.dfAddSpreadNearM > 1000) c.dfAddSpreadNearM = 1000;
    c.rtSceneGrowToPeak = get(L"Fixes", L"RtSceneBufferGrowToPeak", c.rtSceneGrowToPeak) != 0 ? 1 : 0;  // s001load / s001port
    c.loadPeakKeepsBack = get(L"Fixes", L"LoadPeakKeepsBack", c.loadPeakKeepsBack) != 0 ? 1 : 0;  // s001fix / s001port
    c.loadPeakKeepsBackMarginMB = get(L"Fixes", L"LoadPeakKeepsBackMarginMB", c.loadPeakKeepsBackMarginMB);  // hidden
    c.loadPeakHandBackInScreen = get(L"Fixes", L"LoadPeakHandBackInScreen", c.loadPeakHandBackInScreen);  // loadafter
    c.loadPeakHandBackInScreen = c.loadPeakHandBackInScreen != 0 ? 1 : 0;
    c.loadPeakUploadPoolsStay = get(L"Fixes", L"LoadPeakUploadPoolsStay", c.loadPeakUploadPoolsStay);  // loadspread
    if (c.loadPeakUploadPoolsStay) c.loadPeakUploadPoolsStay = 1;
    c.loadPeakUploadPoolsStayReserveMB = get(L"Fixes", L"LoadPeakUploadPoolsStayReserveMB", c.loadPeakUploadPoolsStayReserveMB);  // hidden
    c.loadPeakUploadPoolsStayLateMB = get(L"Fixes", L"LoadPeakUploadPoolsStayLateMB", c.loadPeakUploadPoolsStayLateMB);  // hidden
    c.loadPeakDrain = get(L"Fixes", L"LoadPeakDrain", c.loadPeakDrain) != 0 ? 1 : 0;  // s001port
    c.loadPeakDrainPages = get(L"Fixes", L"LoadPeakDrainPages", c.loadPeakDrainPages);  // hidden
    c.uploadPagePreGrow = get(L"Fixes", L"UploadPagePreGrow", c.uploadPagePreGrow) != 0 ? 1 : 0;  // s083build
    c.uploadPagePreGrowTarget = get(L"Fixes", L"UploadPagePreGrowTarget", c.uploadPagePreGrowTarget);  // hidden
    c.uploadPagePreGrowQuietMs = get(L"Fixes", L"UploadPagePreGrowQuietMs", c.uploadPagePreGrowQuietMs);  // hidden
    c.uploadPageStats = get(L"Fixes", L"UploadPageStats", c.uploadPageStats) != 0 ? 1 : 0;  // hidden
    c.uploadPageScreenRelease = get(L"Fixes", L"UploadPageScreenRelease", c.uploadPageScreenRelease) != 0 ? 1 : 0;  // s083build
    c.uploadPageScreenReleaseMs = get(L"Fixes", L"UploadPageScreenReleaseMs", c.uploadPageScreenReleaseMs);  // hidden
    c.loadStagingRam = get(L"Fixes", L"LoadStagingRam", c.loadStagingRam) != 0 ? 1 : 0;  // loadpeak
    c.loadStagingRamGiveBack = get(L"Fixes", L"LoadStagingRamGiveBack", c.loadStagingRamGiveBack) != 0 ? 1 : 0;  // s126build
    c.rayTracingBuildBatch = get(L"Fixes", L"RayTracingBuildBatch", c.rayTracingBuildBatch) != 0;
    c.waterCaptureFsrSkip = get(L"Fixes", L"WaterCaptureFsrSkip", c.waterCaptureFsrSkip) != 0;
    c.waterCaptureNoRhiFlush = get(L"Fixes", L"WaterCaptureNoRhiFlush", c.waterCaptureNoRhiFlush) != 0;
    c.waterCaptureNoOcclusionWait = get(L"Fixes", L"WaterCaptureNoOcclusionWait", c.waterCaptureNoOcclusionWait) != 0;
    c.waterCaptureFastMeshScan = get(L"Fixes", L"WaterCaptureFastMeshScan", c.waterCaptureFastMeshScan);
    c.naniteInitialRootPages = get(L"Fixes", L"NaniteInitialRootPages", c.naniteInitialRootPages);
    c.frameRateLimitAtStart = get(L"Fixes", L"FrameRateLimitAtStart", c.frameRateLimitAtStart);
    c.navLinkFast = get(L"Fixes", L"NavLinkFast", c.navLinkFast);
    c.saveBytesBulk = get(L"Fixes", L"SaveBytesBulk", c.saveBytesBulk);
    c.saveBytesBulkRead = get(L"Fixes", L"SaveBytesBulkRead", c.saveBytesBulkRead);
    c.saveDataBulk = get(L"Fixes", L"SaveDataBulk", c.saveDataBulk);
    c.saveInflateParallel = get(L"Fixes", L"SaveInflateParallel", c.saveInflateParallel);
    c.saveRefIdIndex = get(L"Fixes", L"SaveRefIdIndex", c.saveRefIdIndex);
    c.saveThumbnailAsync = get(L"Fixes", L"SaveThumbnailAsync", c.saveThumbnailAsync);
    // The public build has one ClothRegisterLite mode (3) and no verify / check / log-only modes (lab 2 and NavLinkFast's 3):
    // other values read as on.
    if (c.clothRegisterLite) c.clothRegisterLite = 3;
    if (c.rigVmHashMemo) c.rigVmHashMemo = 1;
    if (c.rigLogicMapCache) c.rigLogicMapCache = 1;
    if (c.rtSceneBufferKeep != 0 && c.rtSceneBufferKeep != 2) c.rtSceneBufferKeep = 1;
    if (c.waterCaptureFastMeshScan) c.waterCaptureFastMeshScan = 1;
    if (c.frameRateLimitAtStart) c.frameRateLimitAtStart = 1;
    if (c.navLinkFast) c.navLinkFast = 1;
    if (c.saveBytesBulk) c.saveBytesBulk = 1;
    if (c.saveBytesBulkRead) c.saveBytesBulkRead = 1;
    if (c.saveRefIdIndex) c.saveRefIdIndex = 1;
    if (c.saveDataBulk) c.saveDataBulk = 1;
    if (c.saveInflateParallel) c.saveInflateParallel = 1;
    if (c.saveThumbnailAsync) c.saveThumbnailAsync = 1;
    if (c.taskWaitDeadlockGuard) c.taskWaitDeadlockGuard = 1;          // lab 2 (measure only) reads as on
    if (c.psoCompileThreadPool < -1) c.psoCompileThreadPool = -1;      // 0 the game's, N threads, -1 automatic
    c.menuCloseExposureFix = get(L"Fixes", L"MenuCloseExposureFix", c.menuCloseExposureFix) != 0;
    c.menuOpenFlashFix = get(L"Fixes", L"MenuOpenFlashFix", c.menuOpenFlashFix) != 0;
    c.vramCounterFix = get(L"Fixes", L"VramCounterFix", c.vramCounterFix) != 0;
    c.shaderScreenAfterDriverChange = get(L"Fixes", L"ShaderScreenAfterDriverChange", c.shaderScreenAfterDriverChange) != 0;
    c.physAnimNoEmptyLock = get(L"Fixes", L"PhysAnimNoEmptyLock", c.physAnimNoEmptyLock) != 0;
    c.rigTraceReuse = get(L"Fixes", L"RigTraceReuse", c.rigTraceReuse);
    if (c.rigTraceReuse < 0 || c.rigTraceReuse > 2) c.rigTraceReuse = 1;  // 0 off, 1 on, 2 verify; anything else = on
    c.waterLineGate = get(L"Fixes", L"WaterLineGate", c.waterLineGate);
    if (c.waterLineGate < 0 || c.waterLineGate > 2) c.waterLineGate = 0;  // 0 off, 1 on, 2 check only; anything else = off
    c.rigImportTemplate = get(L"Fixes", L"RigImportTemplate", c.rigImportTemplate);  // 0 off, else on (lab: 2 verify)
    c.perceptionLosPrefetch = get(L"Fixes", L"PerceptionLosPrefetch", c.perceptionLosPrefetch);
    if (c.perceptionLosPrefetch < 0 || c.perceptionLosPrefetch > 2) c.perceptionLosPrefetch = 0;  // 0 off, 1 on, 2 verify; else off
    c.perceptionLosPrefetchMin = get(L"Fixes", L"PerceptionLosPrefetchMin", c.perceptionLosPrefetchMin);
    c.perceptionLosPrefetchThreads = get(L"Fixes", L"PerceptionLosPrefetchThreads", c.perceptionLosPrefetchThreads);
    c.perceptionLosPrefetchOverlap = get(L"Fixes", L"PerceptionLosPrefetchOverlap", c.perceptionLosPrefetchOverlap) != 0;
    c.chaosMaxPayloadSize = get(L"Fixes", L"ChaosMaxPayloadSize", c.chaosMaxPayloadSize);
    c.osPageCache = get(L"Fixes", L"OsPageCache", c.osPageCache);
    c.osPageCacheAsyncRelease = get(L"Fixes", L"OsPageCacheAsyncRelease", c.osPageCacheAsyncRelease);
    c.osPageCacheMB = get(L"Fixes", L"OsPageCacheMB", c.osPageCacheMB);
    c.osPageCacheTrimSeconds = get(L"Fixes", L"OsPageCacheTrimSeconds", c.osPageCacheTrimSeconds);
    c.psoPrecompileFast = get(L"Fixes", L"PsoPrecompileFast", c.psoPrecompileFast) != 0;
    c.psoPrecompileFastInGameMenus = get(L"Fixes", L"PsoPrecompileFastInGameMenus", c.psoPrecompileFastInGameMenus) != 0;
    c.psoPrecompileFastBudgetMs = get(L"Fixes", L"PsoPrecompileFastBudgetMs", c.psoPrecompileFastBudgetMs);
    c.psoPrecompileColdQueue = get(L"Fixes", L"PsoPrecompileColdQueue", c.psoPrecompileColdQueue);
    c.animTeardownParallel = get(L"Fixes", L"AnimTeardownParallel", c.animTeardownParallel);
    c.cellBufferPacedEvict = get(L"Fixes", L"CellBufferPacedEvict", c.cellBufferPacedEvict);
    c.cellBufferEvictDelayMs = get(L"Fixes", L"CellBufferEvictDelayMs", c.cellBufferEvictDelayMs);
    c.cellEvictSplit = get(L"Fixes", L"CellEvictSplit", c.cellEvictSplit);
    c.physicsPushParallel = get(L"Fixes", L"PhysicsPushParallel", c.physicsPushParallel);
    c.physicsPushMin = get(L"Fixes", L"PhysicsPushMin", c.physicsPushMin);
    c.physicsPushThreads = get(L"Fixes", L"PhysicsPushThreads", c.physicsPushThreads);
    c.pipelinedBodyCreation = get(L"Fixes", L"PipelinedBodyCreation", c.pipelinedBodyCreation) != 0;
    c.gpuSceneParallelUpload = get(L"Fixes", L"GpuSceneParallelUpload", c.gpuSceneParallelUpload) != 0;
    c.indirectArgBufferPool = get(L"Fixes", L"IndirectArgBufferPool", c.indirectArgBufferPool) != 0 ? 1 : 0;
    c.parallelFileReads = get(L"Fixes", L"ParallelFileReads", c.parallelFileReads);
    if (c.parallelFileReads < 0) c.parallelFileReads = 0;
    if (c.parallelFileReads > 16) c.parallelFileReads = 16;
    c.hitchLedger = get(L"Fixes", L"HitchLedger", c.hitchLedger) != 0;
    c.hitchLedgerMs = get(L"Fixes", L"HitchLedgerMs", c.hitchLedgerMs);
    c.hitchLedgerTickSplit = get(L"Fixes", L"HitchLedgerTickSplit", c.hitchLedgerTickSplit) != 0;
    c.vtStreamingUploads = get(L"Fixes", L"VtStreamingUploads", c.vtStreamingUploads);
    c.foliageDetailTrim = get(L"Fixes", L"FoliageDetailTrim", c.foliageDetailTrim);
    c.doorDiag = get(L"Fixes", L"DoorDiag", c.doorDiag) != 0;
    c.doorDiagEarlyStream = get(L"Fixes", L"DoorDiagEarlyStream", c.doorDiagEarlyStream) != 0;
    c.fadeVtFlushSkip = get(L"Fixes", L"FadeVtFlushSkip", c.fadeVtFlushSkip) != 0;
    c.streamBehindLoading = get(L"Fixes", L"StreamBehindLoadingScreen", c.streamBehindLoading) != 0;
    c.unfreezeBehindLoading = get(L"Fixes", L"UnfreezeBehindLoadingScreen", c.unfreezeBehindLoading);
    c.unfreezeBehindLoadingFastTravel = get(L"Fixes", L"UnfreezeBehindLoadingScreenFastTravel", c.unfreezeBehindLoadingFastTravel);
    c.drawBehindLoading = get(L"Fixes", L"DrawBehindLoadingScreen", c.drawBehindLoading);
    c.loadingScreenKeepsMoving = get(L"Fixes", L"LoadingScreenKeepsMoving", c.loadingScreenKeepsMoving);  // loadmove, S-115
    c.mapPopupSpread = get(L"Fixes", L"MapPopupSpread", c.mapPopupSpread);
    c.mapIconKeep = get(L"Fixes", L"MapIconKeep", c.mapIconKeep);
    c.mapLocalListOnce = get(L"Fixes", L"MapLocalListOnce", c.mapLocalListOnce) != 0 ? 1 : 0;
    c.mapLocalCaptureOnce = get(L"Fixes", L"MapLocalCaptureOnce", c.mapLocalCaptureOnce) != 0 ? 1 : 0;
    c.mapIconKeepInOpen = get(L"Fixes", L"MapIconKeepInOpen", c.mapIconKeepInOpen) != 0 ? 1 : 0;
    c.mapPlayerTurnReuse = get(L"Fixes", L"MapPlayerTurnReuse", c.mapPlayerTurnReuse) != 0 ? 1 : 0;
    {  // MapIconAhead: 0 off, 1 on; + 2 (L1) and + 4 (C2), see map_spread.cpp; any other value counts as on with its bits 2 and 4
        const int v = get(L"Fixes", L"MapIconAhead", c.mapIconAhead);
        c.mapIconAhead = v > 0 ? (v & 7) | 1 : v != 0 ? 1 : 0;
    }
    c.mapHiddenListLater = get(L"Fixes", L"MapHiddenListLater", c.mapHiddenListLater);  // 2 is a lab value (SetMapColdKeys)
    c.mapShownListParts = get(L"Fixes", L"MapShownListParts", c.mapShownListParts) != 0 ? 1 : 0;
    c.gpuMenuShot = get(L"Fixes", L"GpuMenuShot", c.gpuMenuShot);
    c.gpuMenuShotSpare = get(L"Fixes", L"GpuMenuShotSpare", c.gpuMenuShotSpare) != 0 ? 1 : 0;
    c.gpuMenuShotSpareUploadAhead = get(L"Fixes", L"GpuMenuShotSpareUploadAhead", c.gpuMenuShotSpareUploadAhead) != 0 ? 1 : 0;  // hidden (spareup)
    c.gpuMenuShotProbeAhead = get(L"Fixes", L"GpuMenuShotProbeAhead", c.gpuMenuShotProbeAhead) != 0 ? 1 : 0;
    c.gpuMenuShotBuffersAhead = get(L"Fixes", L"GpuMenuShotBuffersAhead", c.gpuMenuShotBuffersAhead) != 0 ? 1 : 0;
    c.menuGpuWarm = get(L"Fixes", L"MenuGpuWarm", c.menuGpuWarm);
    c.menuPrebuildLoad = get(L"Fixes", L"MenuPrebuildLoad", c.menuPrebuildLoad);
    c.menuPrebuildMB = get(L"Fixes", L"MenuPrebuildMB", c.menuPrebuildMB);
    c.menuPageAhead = get(L"Fixes", L"MenuPageAhead", c.menuPageAhead);
    c.menuPageAheadMB = get(L"Fixes", L"MenuPageAheadMB", c.menuPageAheadMB);
    c.charPageAhead = std::clamp(get(L"Fixes", L"CharPageAhead", c.charPageAhead), 0, 4);
    if (c.charPageAhead) c.charPageAhead = 1;  // the public build has no verify or timing mode: 2 to 4 read as on
    c.tabPageAhead = std::clamp(get(L"Fixes", L"TabPageAhead", c.tabPageAhead), 0, 4);
    if (c.tabPageAhead) c.tabPageAhead = 1;  // as CharPageAhead
    c.menuPageAheadIdle = get(L"Fixes", L"MenuPageAheadIdle", c.menuPageAheadIdle);
    c.menuPageAheadTabs = get(L"Fixes", L"MenuPageAheadTabs", c.menuPageAheadTabs);
    c.menuPageAheadSlate = get(L"Fixes", L"MenuPageAheadSlate", c.menuPageAheadSlate);
    c.mapPageAhead = get(L"Fixes", L"MapPageAhead", c.mapPageAhead);
    c.mapPageAheadIdle = get(L"Fixes", L"MapPageAheadIdle", c.mapPageAheadIdle);
    c.mapPageSlateAhead = get(L"Fixes", L"MapPageSlateAhead", c.mapPageSlateAhead);
    c.menuHintAhead = get(L"Fixes", L"MenuHintAhead", c.menuHintAhead);
    c.menuUnusedPageDrop = get(L"Fixes", L"MenuUnusedPageDrop", c.menuUnusedPageDrop);
    c.menuOldHintDrop = get(L"Fixes", L"MenuOldHintDrop", c.menuOldHintDrop) != 0 ? 1 : 0;
    c.menuPrebuildMap = get(L"Fixes", L"MenuPrebuildMap", c.menuPrebuildMap);
    c.menuGpuWarmSignals = get(L"Fixes", L"MenuGpuWarmSignals", c.menuGpuWarmSignals);
    c.monitorNativeCache = get(L"Fixes", L"MonitorNativeCache", c.monitorNativeCache);
    if (c.monitorNativeCache) c.monitorNativeCache = 1;  // the public build has no verify mode: 2 reads as on
    c.stringTableMemo = get(L"Fixes", L"StringTableMemo", c.stringTableMemo);
    if (c.stringTableMemo) c.stringTableMemo = 1;  // the public build has no verify mode: 2 reads as on
    c.itemSortMemo = get(L"Fixes", L"ItemSortMemo", c.itemSortMemo);
    if (c.itemSortMemo) c.itemSortMemo = 1;  // the public build has no verify mode: 2 reads as on
    c.settingsPagesSpread = get(L"Fixes", L"SettingsPagesSpread", c.settingsPagesSpread);
    if (c.settingsPagesSpread) c.settingsPagesSpread = 1;  // the public build has no compare mode: 2 reads as on
    c.slateCloseFast = get(L"Fixes", L"SlateCloseFast", c.slateCloseFast);
    if (c.slateCloseFast) c.slateCloseFast = 1;  // the public build has no compare mode: 2 reads as on
    c.qualityCustomFix = get(L"Fixes", L"QualityCustomFix", c.qualityCustomFix) != 0;
    c.itemTileFast = get(L"Fixes", L"ItemTileFast", c.itemTileFast);
    if (c.itemTileFast) c.itemTileFast = 1;  // the public build has no verify mode: 2 reads as on
    c.mapIconBuildOnce = get(L"Fixes", L"MapIconBuildOnce", c.mapIconBuildOnce);
    if (c.mapIconBuildOnce) c.mapIconBuildOnce = 1;  // the public build has no verify mode: 2 reads as on
    c.mapTileCarry = get(L"Fixes", L"MapTileCarry", c.mapTileCarry);
    if (c.mapTileCarry == 2) c.mapTileCarry = 1;  // the public build has no verify mode: 2 reads as on (other values: off)
    c.mapOpenSplit = get(L"Fixes", L"MapOpenSplit", c.mapOpenSplit);
    if (c.mapOpenSplit) c.mapOpenSplit = 1;  // the public build has no lab modes: 2 / 3 read as on
    c.mapOpenSplitMarginMs = get(L"Fixes", L"MapOpenSplitMarginMs", c.mapOpenSplitMarginMs);
    c.screenshotReadbackKeep = get(L"Fixes", L"ScreenshotReadbackKeep", c.screenshotReadbackKeep) != 0 ? 1 : 0;
    c.captureFsrCopySkip = get(L"Fixes", L"CaptureFsrCopySkip", c.captureFsrCopySkip) != 0 ? 1 : 0;
    c.transientHeapKeepMB = get(L"Fixes", L"TransientHeapKeepMB", c.transientHeapKeepMB);
    if (c.transientHeapKeepMB < 0) c.transientHeapKeepMB = 0;
    if (c.transientHeapKeepMB > 1024) c.transientHeapKeepMB = 1024;
    c.captureShadowPoolKeep = get(L"Fixes", L"CaptureShadowPoolKeep", c.captureShadowPoolKeep) != 0 ? 1 : 0;
    c.menuPreviewRefreshOnce = get(L"Fixes", L"MenuPreviewRefreshOnce", c.menuPreviewRefreshOnce);
    if (c.menuPreviewRefreshOnce) c.menuPreviewRefreshOnce = 1;  // the public build has no lab log mode: 2 reads as on
    c.menuPreviewRefreshLater = get(L"Fixes", L"MenuPreviewRefreshLater", c.menuPreviewRefreshLater) != 0 ? 1 : 0;
    c.mapOpenSplitIcons = get(L"Fixes", L"MapOpenSplitIcons", c.mapOpenSplitIcons) != 0 ? 1 : 0;
    c.mapOpenPageFirst = get(L"Fixes", L"MapOpenPageFirst", c.mapOpenPageFirst) != 0;
    c.pauseOpenPageFirst = std::clamp(get(L"Fixes", L"PauseOpenPageFirst", c.pauseOpenPageFirst), 0, 2);
    if (c.pauseOpenPageFirst) c.pauseOpenPageFirst = 1;  // the public build has no comparison mode: 2 reads as on
    c.mapLocalCaptureLazy = get(L"Fixes", L"MapLocalCaptureLazy", c.mapLocalCaptureLazy) != 0;
    c.mapLocalCaptureInsideLater = get(L"Fixes", L"MapLocalCaptureInsideLater", c.mapLocalCaptureInsideLater) != 0 ? 1 : 0;
    c.mapLocalShadersAhead = get(L"Fixes", L"MapLocalShadersAhead", c.mapLocalShadersAhead) != 0 ? 1 : 0;
    c.mapCaptureAnimWakeFix = get(L"Fixes", L"MapCaptureAnimWakeFix", c.mapCaptureAnimWakeFix) != 0;
    c.mapPopupSpreadMouseQuiet = get(L"Fixes", L"MapPopupSpreadMouseQuiet", c.mapPopupSpreadMouseQuiet);
    c.waterRebuildSkip = get(L"Fixes", L"WaterRebuildSkip", c.waterRebuildSkip);
    if (c.waterRebuildSkip) c.waterRebuildSkip = 1;  // the public build has no verify mode: 2 reads as on
    c.npcCreationPacing = get(L"Fixes", L"NpcCreationPacing", c.npcCreationPacing) != 0;
    c.pacingBudgetMs = get(L"Fixes", L"PacingBudgetMs", c.pacingBudgetMs);
    c.pacingMinDistance = get(L"Fixes", L"PacingMinDistance", c.pacingMinDistance);
    c.pacingMaxLagFrames = get(L"Fixes", L"PacingMaxLagFrames", c.pacingMaxLagFrames);
    c.clothBuildDefer = get(L"Fixes", L"ClothBuildDefer", c.clothBuildDefer) != 0;
    c.clothDeferQuietFrames = get(L"Fixes", L"ClothDeferQuietFrames", c.clothDeferQuietFrames);
    c.pacingUseSlack = get(L"Fixes", L"PacingUseSlack", c.pacingUseSlack) != 0;
    c.pacingFlowWait = get(L"Fixes", L"PacingFlowWait", c.pacingFlowWait) != 0;
    c.pacingFlowWaitFrames = get(L"Fixes", L"PacingFlowWaitFrames", c.pacingFlowWaitFrames);
    c.pacingOwnerWalk = get(L"Fixes", L"PacingOwnerWalk", c.pacingOwnerWalk) != 0;
    c.pacingHairActor = get(L"Fixes", L"PacingHairActor", c.pacingHairActor) != 0;
    c.pacingLeanFlowDrain = get(L"Fixes", L"PacingLeanFlowDrain", c.pacingLeanFlowDrain) != 0;
    c.pacingFlowProgress = get(L"Fixes", L"PacingFlowProgress", c.pacingFlowProgress) != 0;
    c.pacingBaseGate = get(L"Fixes", L"PacingBaseGate", c.pacingBaseGate);
    c.pacingGateBoundFrames = get(L"Fixes", L"PacingGateBoundFrames", c.pacingGateBoundFrames);
    c.pacingGateFadeHoldMs = get(L"Fixes", L"PacingGateFadeHoldMs", c.pacingGateFadeHoldMs);
    c.pacingGateShownHoldMs = get(L"Fixes", L"PacingGateShownHoldMs", c.pacingGateShownHoldMs);
    c.pacingGateShownHoldEnd = get(L"Fixes", L"PacingGateShownHoldEnd", c.pacingGateShownHoldEnd);
    c.pacingGateDueHold = get(L"Fixes", L"PacingGateDueHold", c.pacingGateDueHold);
    c.pacingGateCalmMs = get(L"Fixes", L"PacingGateCalmMs", c.pacingGateCalmMs);
    c.pacingGateNearM = get(L"Fixes", L"PacingGateNearM", c.pacingGateNearM);
    c.fadeInUnseen = get(L"Fixes", L"FadeInUnseen", c.fadeInUnseen);
    c.fadeInUnseenWindowMs = get(L"Fixes", L"FadeInUnseenWindowMs", c.fadeInUnseenWindowMs);
    c.createPreloadEarly = get(L"Fixes", L"CreatePreloadEarly", c.createPreloadEarly) != 0;
    c.impactPreload = get(L"Fixes", L"ImpactPreload", c.impactPreload);
    c.rowPreload = get(L"Fixes", L"RowPreload", c.rowPreload) != 0 ? 1 : 0;
    c.cellObjectPreload = get(L"Fixes", L"CellObjectPreload", c.cellObjectPreload) != 0 ? 1 : 0;
    c.cellObjectPreloadRelook = get(L"Fixes", L"CellObjectPreloadRelook", c.cellObjectPreloadRelook) != 0 ? 1 : 0;
    c.createAhead = get(L"Fixes", L"CreateAhead", c.createAhead) != 0 ? 1 : 0;
    c.createAheadSlackMs = get(L"Fixes", L"CreateAheadSlackMs", c.createAheadSlackMs);
    if (c.createAheadSlackMs < 1) c.createAheadSlackMs = 1;
    if (c.createAheadSlackMs > 14) c.createAheadSlackMs = 14;
    c.createAheadPool = get(L"Fixes", L"CreateAheadPool", c.createAheadPool);
    if (c.createAheadPool < 0) c.createAheadPool = 0;
    if (c.createAheadPool > 32) c.createAheadPool = 32;
    if (c.createAheadPool > 0 && c.createAheadPool < 12) c.createAheadPool = 12;
    c.createAheadLevelled = get(L"Fixes", L"CreateAheadLevelled", c.createAheadLevelled) != 0 ? 1 : 0;
    c.createAheadMenuKeep = get(L"Fixes", L"CreateAheadMenuKeep", c.createAheadMenuKeep) != 0 ? 1 : 0;
    c.createAheadDueMs = get(L"Fixes", L"CreateAheadDueMs", c.createAheadDueMs);
    if (c.createAheadDueMs < 0) c.createAheadDueMs = 0;
    if (c.createAheadDueMs > 0 && c.createAheadDueMs < 18) c.createAheadDueMs = 18;
    if (c.createAheadDueMs > 33) c.createAheadDueMs = 33;
    c.streamOutEndPlaySlice = get(L"Fixes", L"StreamOutEndPlaySlice", c.streamOutEndPlaySlice);
    if (c.streamOutEndPlaySlice < 0) c.streamOutEndPlaySlice = 0;
    if (c.streamOutEndPlaySlice > 1000) c.streamOutEndPlaySlice = 1000;
    c.resetLoadersNoFlush = get(L"Fixes", L"ResetLoadersNoFlush", c.resetLoadersNoFlush) != 0;
    c.gcMarkPriority = get(L"Fixes", L"GcMarkPriority", c.gcMarkPriority);
    if (c.gcMarkPriority < 0 || c.gcMarkPriority > 2) c.gcMarkPriority = c.gcMarkPriority > 2 ? 2 : 0;
    c.gcPassAfterBusy = get(L"Fixes", L"GcPassAfterBusy", c.gcPassAfterBusy);
    if (c.gcPassAfterBusy < 0) c.gcPassAfterBusy = 0;
    if (c.gcPassAfterBusy > 1000) c.gcPassAfterBusy = 1000;
    if (c.gcPassAfterBusy > 1 && c.gcPassAfterBusy < 100) c.gcPassAfterBusy = 100;
    c.gcPrepAhead = get(L"Fixes", L"GcPrepAhead", c.gcPrepAhead) != 0 ? 1 : 0;
    c.gcPrepAheadMinAgeMs = get(L"Fixes", L"GcPrepAheadMinAgeMs", c.gcPrepAheadMinAgeMs);    // clamped 1000-30000 where used
    c.gcPrepAheadMaxPerFrame = get(L"Fixes", L"GcPrepAheadMaxPerFrame", c.gcPrepAheadMaxPerFrame);  // 1-8
    c.gcPrepAheadBudgetUs = get(L"Fixes", L"GcPrepAheadBudgetUs", c.gcPrepAheadBudgetUs);    // 100-2000
    c.gcPrepAheadWindowMs = get(L"Fixes", L"GcPrepAheadWindowMs", c.gcPrepAheadWindowMs);    // 200-2000
    c.creatureAnimPreload = get(L"Fixes", L"CreatureAnimPreload", c.creatureAnimPreload) != 0;
    c.inventoryEffectsBoxFix = get(L"Fixes", L"InventoryEffectsBoxFix", c.inventoryEffectsBoxFix) != 0;
    c.npcDeferAnimInit = get(L"Fixes", L"NpcDeferAnimInit", c.npcDeferAnimInit);
    if (c.npcDeferAnimInit < 0 || c.npcDeferAnimInit > 2) c.npcDeferAnimInit = 0;
    c.pacingFadeAware = get(L"Fixes", L"PacingFadeAware", c.pacingFadeAware);
    if (c.pacingFadeAware > 1) c.pacingFadeAware = 1;  // lab modes 2 / 3 read as on
    c.memoryRelief = get(L"Fixes", L"MemoryRelief", c.memoryRelief) != 0;
    c.memoryReliefRamMB = get(L"Fixes", L"MemoryReliefRamMB", c.memoryReliefRamMB);
    c.memoryReliefCommitMB = get(L"Fixes", L"MemoryReliefCommitMB", c.memoryReliefCommitMB);
    c.sharedMemoryGpu = get(L"Fixes", L"SharedMemoryGpu", c.sharedMemoryGpu);
    c.vramRelief = get(L"Fixes", L"VramRelief", c.vramRelief) != 0;
    c.vramReliefPauseTranslate = get(L"Fixes", L"VramReliefPauseTranslate", c.vramReliefPauseTranslate) != 0;
    c.navmeshBuildNoBusyWait = get(L"Fixes", L"NavmeshBuildNoBusyWait", c.navmeshBuildNoBusyWait) != 0;
    c.busyWaitFlagCheck = get(L"Fixes", L"BusyWaitFlagCheck", c.busyWaitFlagCheck) != 0;
    c.gpuSceneKeepCapacity = get(L"Fixes", L"GpuSceneKeepCapacity", c.gpuSceneKeepCapacity) != 0;
    c.commandAllocatorTrim = get(L"Fixes", L"CommandAllocatorTrim", c.commandAllocatorTrim) != 0;
    c.cmdMemPregrow = get(L"Fixes", L"CmdMemPregrow", c.cmdMemPregrow);
    if (c.cmdMemPregrow < 0) c.cmdMemPregrow = 0;
    if (c.cmdMemPregrow > 1024) c.cmdMemPregrow = 1024;
    c.cmdMemGiveBackHeadroomMB = get(L"Fixes", L"CmdMemGiveBackHeadroomMB", c.cmdMemGiveBackHeadroomMB);
    if (c.cmdMemGiveBackHeadroomMB < 0) c.cmdMemGiveBackHeadroomMB = 0;
    if (c.cmdMemGiveBackHeadroomMB > 8192) c.cmdMemGiveBackHeadroomMB = 8192;
    c.allocatorTrimWindowSeconds = get(L"Fixes", L"AllocatorTrimWindowSeconds", c.allocatorTrimWindowSeconds);
    c.immediateAllocatorLists = get(L"Fixes", L"ImmediateAllocatorLists", c.immediateAllocatorLists);
    c.allocatorTrimHeadroomMB = get(L"Fixes", L"AllocatorTrimHeadroomMB", c.allocatorTrimHeadroomMB);
    c.gpuPoolKeepMB = get(L"Fixes", L"GpuPoolKeepMB", c.gpuPoolKeepMB);
    c.gpuPoolKeepIniMB = c.gpuPoolKeepMB;
    if (c.gpuPoolKeepMB < 0) c.gpuPoolKeepMB = 0;
    if (c.gpuPoolKeepMB > 4096) c.gpuPoolKeepMB = 4096;
    c.residencyFreshNew = get(L"Fixes", L"ResidencyFreshNew", c.residencyFreshNew) != 0 ? 1 : 0;
    c.gpuPoolSpareAhead = get(L"Fixes", L"GpuPoolSpareAhead", c.gpuPoolSpareAhead ? 1 : 0) != 0;
    c.gpuPoolSpareQuietMs = get(L"Fixes", L"GpuPoolSpareQuietMs", c.gpuPoolSpareQuietMs);
    if (c.gpuPoolSpareQuietMs < 0) c.gpuPoolSpareQuietMs = 0;
    if (c.gpuPoolSpareQuietMs > 2000) c.gpuPoolSpareQuietMs = 2000;
    c.allocatorTrimCopyFloor = get(L"Fixes", L"AllocatorTrimCopyFloor", c.allocatorTrimCopyFloor);
    if (c.allocatorTrimCopyFloor < 0) c.allocatorTrimCopyFloor = 0;
    if (c.allocatorTrimCopyFloor > 512) c.allocatorTrimCopyFloor = 512;
    c.copyAllocatorShare = get(L"Fixes", L"CopyAllocatorShare", c.copyAllocatorShare ? 1 : 0) != 0;
    c.logFile = get(L"General", L"LogFile", c.logFile) != 0;
    c.gpuCrashReport = get(L"General", L"GpuCrashReport", c.gpuCrashReport) != 0;
    c.gpuMemoryRecord = get(L"General", L"GpuMemoryRecord", c.gpuMemoryRecord) != 0;
    c.crashReport = get(L"General", L"CrashReport", c.crashReport) != 0;
    c.hangReport = get(L"General", L"HangReport", c.hangReport) != 0;
    c.hangReportSeconds = get(L"General", L"HangReportSeconds", c.hangReportSeconds);
    if (c.hangReportSeconds < 5) c.hangReportSeconds = 5;
    if (c.hangReportSeconds > 120) c.hangReportSeconds = 120;
    c.gpuPassMarkers = get(L"General", L"GpuPassMarkers", c.gpuPassMarkers);
    c.statsIntervalSeconds = get(L"General", L"StatsIntervalSeconds", c.statsIntervalSeconds);
    c.menuLoadKeep = get(L"Fixes", L"MenuLoadKeep", c.menuLoadKeep);
    c.menuLoadKeepMB = get(L"Fixes", L"MenuLoadKeepMB", c.menuLoadKeepMB);
    if (c.menuLoadKeepMB < 1) c.menuLoadKeepMB = 1;
    if (c.menuLoadKeepMB > 1024) c.menuLoadKeepMB = 1024;
    if (c.menuLoadKeep) c.menuLoadKeep = 1;  // the public build has no observe mode: 2 reads as on
    return c;
}

}  // namespace opf
