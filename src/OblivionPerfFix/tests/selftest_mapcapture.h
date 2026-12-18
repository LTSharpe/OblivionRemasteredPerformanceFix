// MapLocalCaptureLazy self-test (mapcapbuild 2026-12-13, S-051), included by selftest.cpp after selftest_mapbuildonce.h:
// the native-table entries, InitializeMapWidget_LocalMap's two impl calls, Trigger's material swap and two CaptureScene calls,
// the swap's restore (also Quit's), the two impls, the globals Trigger reads and the view model's page byte are found on the
// mapped exe (build 19115871 places checked); the call-site stubs work on executable memory; the decision logic works with
// fakes. Nothing is installed.
#pragma once

static void MapCaptureRun(const GameModule& game)
{
    MapLocalCaptureSites s;
    const char* const miss = MapLocalCaptureFind(game, &s, false);
    Check(!miss, "MapLocalCapture: the local map manager's Trigger / Quit entries, impls, swap / CaptureScene calls, position / "
                 "angle globals, the page byte and the map widget's five texture natives found by name and pattern");
    if (miss) printf("    missing: %s\n", miss);
    if (!miss && game.timeDateStamp == 0xF19077A4u) {
        uint8_t* const b = game.base;
        Check(reinterpret_cast<uint8_t*>(s.trigEntry) == b + 0x7B44D68 && reinterpret_cast<uint8_t*>(s.quitEntry) == b + 0x7B44D48 &&
                  s.trigImpl == b + 0x48445A0 && s.quitImpl == b + 0x483A290,
              "MapLocalCapture: Trigger entry exe+0x7B44D68 -> exe+0x48445A0, Quit entry exe+0x7B44D48 -> exe+0x483A290");
        {  // MapLocalShadersAhead's direct ask (firstbuild2): the slots and calls read from UMeshComponent::SetMaterial exe+0x3045AB0 and
           // UPrimitiveComponent::PrecachePSOs exe+0x3040200 (read 2026-12-17 from vtables holding SetMaterial at +0x668)
            uint64_t o[8] = {};
            const char* const dw = MapLocalShadersAheadDirectProbe(game, s.swapFn, b + 0x3045AB0, b + 0x3040200, o);
            Check(!dw && o[0] == 0x640 && o[1] == 0x630 && o[2] == 0x638 && o[3] == 0x370 && o[4] == 0x35CE140 && o[5] == 0xE26500 && o[6] == 0xDD03A0 && o[7] == 0x38,
                  "MapLocalShadersAhead's direct ask: the swap's loop read; SetMaterial exe+0x3045AB0 calls PrecachePSOs at +0x640 (exe+0x3040200: "
                  "set-up +0x630, collect +0x638, the material's PrecachePSOs +0x370, IsComponentPSOPrecachingEnabled exe+0x35CE140, "
                  "FMemory::Free exe+0xE26500, FGraphEvent::Recycle exe+0xDD03A0, reference count +0x38)");
            if (dw) printf("    missing: %s\n", dw);
            // review4 S3-1: ShouldCreateNaniteProxy exe+0x378C470 (its test +0x22), flags +0x5F4, HasValidNaniteData +0xA60; reached from
            // UStaticMeshComponent's CollectPSOPrecacheData exe+0x30B1190, a game wrapper exe+0x27579C0 and the instanced one exe+0x3245110,
            // not from UPrimitiveComponent's empty one exe+0xD4A910 (all read 2026-12-17 from vtables holding SetMaterial at +0x668)
            const uint8_t* const col[4] = {b + 0x30B1190, b + 0x27579C0, b + 0x3245110, b + 0xD4A910};
            int calls[4] = {};
            uint64_t no[4] = {};
            const char* const nw = MapLocalShadersAheadNaniteProbe(game, col, 4, calls, no);
            Check(!nw && no[0] == 1 && no[1] == 0x5F4 && no[2] == 0xA60 && no[3] == 0x378C492 && calls[0] == 1 && calls[1] == 1 && calls[2] == 1 && calls[3] == 0,
                  "MapLocalShadersAhead's direct ask (review4): ShouldCreateNaniteProxy's test exe+0x378C492 found once (flags +0x5F4, "
                  "HasValidNaniteData +0xA60); reached from CollectPSOPrecacheData exe+0x30B1190, exe+0x27579C0 (wrapper), exe+0x3245110, not "
                  "from exe+0xD4A910");
            if (nw) printf("    missing: %s\n", nw);
            // the nanite ask (2026-12-17): ShouldCreateNaniteProxy's steps (exe+0x378C4A5 / +0x378C51B) and AuditMaterials's (exe+0x35BBD20),
            // the audit's GetMaterial(index, true) exe+0x30BDC10; the vertex factory choice of exe+0x30B1190 (Nanite exe+0x9273030, fallback
            // exe+0x925FDD0), the wrapper exe+0x27579C0 (followed), exe+0x3245110 (fallback exe+0x925BA20), none in exe+0xD4A910
            uint64_t ao[20] = {}, pk[8] = {};
            const char* const aw = MapLocalShadersAheadAuditProbe(game, col, 4, pk, ao);
            const uint64_t want[20] = {0x2FE4D70, 0x36373B0, 0x92070F8, 0x26EE300, 0x2FE58E0, 0x35CE1F0, 0x33BD550, 0x8E7A738,
                                       0xB0, 0x9F0, 0x9E8, 0x2C8, 0x3F0, 0x3F8, 0x348, 0x368, 0x1AB, 0x12, 0x0A, 4};
            const uint64_t wantPk[8] = {0x9273030, 0x925FDD0, 0x9273030, 0x925FDD0, 0x9273030, 0x925BA20, 0, 0};
            const bool auOk = !aw && memcmp(ao, want, sizeof want) == 0 && memcmp(pk, wantPk, sizeof wantPk) == 0;
            Check(auOk, "MapLocalShadersAhead's nanite ask: ShouldCreateNaniteProxy's GetScene exe+0x2FE4D70, platform exe+0x36373B0 / "
                        "exe+0x92070F8, UseNanite exe+0x26EE300, GetWorld exe+0x2FE58E0 (cached +0xB0), IsMaskingAllowed exe+0x35CE1F0; "
                        "AuditMaterials's slot names +0x9F0, index +0x9E8, GetMaterial_Concurrent +0x2C8, GetBlendMode +0x3F0, IsOpaqueOrMasked "
                        "exe+0x33BD550, GetShadingModels +0x3F8 (bit 10), CheckMaterialUsage_Concurrent +0x348 (usage 0x12), bIsSky +0x1AB & 4, "
                        "Nanite overrides exe+0x8E7A738 / GetNaniteOverride +0x368; vertex factory choices read");
            if (!auOk) {
                printf("    %s; read:", aw ? aw : "values");
                for (uint64_t v : ao) printf(" %llX", static_cast<unsigned long long>(v));
                printf(" picks:");
                for (uint64_t v : pk) printf(" %llX", static_cast<unsigned long long>(v));
                printf("\n");
            }
            // nancover (2026-12-17): the three classes pass their type to CollectPSOPrecacheDataImpl exe+0x30B1250, whose
            // SupportsManualVertexFetch test reads FVertexFactoryType's Flags at +0x28 (bit 14; constructor exe+0x2706FF0: vtable at +0,
            // Name +8), GMaxRHIFeatureLevel exe+0x8DD8174 and calls CheckManualVertexFetchSupport exe+0x27083D0
            uint64_t im[4] = {}, io[5] = {};
            const char* const iw = MapLocalShadersAheadImplProbe(game, col, 4, im, io);
            const bool imOk = !iw && im[0] == 0x30B1250 && im[1] == 0x30B1250 && im[2] == 0x30B1250 && im[3] == 0 && io[0] == 0x28 && io[1] == 14 &&
                              io[2] == 0x8DD8174 && io[3] == 0x27083D0 && io[4] == 8;
            Check(imOk, "MapLocalShadersAhead's nanite ask (nancover): CollectPSOPrecacheDataImpl exe+0x30B1250 from all three classes; vertex "
                        "factory type Flags +0x28 bit 14, Name +8, GMaxRHIFeatureLevel exe+0x8DD8174, CheckManualVertexFetchSupport exe+0x27083D0");
            if (!imOk)
                printf("    %s; impls %llX %llX %llX %llX; read %llX %llX %llX %llX %llX\n", iw ? iw : "values", static_cast<unsigned long long>(im[0]),
                       static_cast<unsigned long long>(im[1]), static_cast<unsigned long long>(im[2]), static_cast<unsigned long long>(im[3]),
                       static_cast<unsigned long long>(io[0]), static_cast<unsigned long long>(io[1]), static_cast<unsigned long long>(io[2]),
                       static_cast<unsigned long long>(io[3]), static_cast<unsigned long long>(io[4]));
        }
        Check(s.swapCall == b + 0x48446FF && s.swapFn == b + 0x483FA40 && s.capCall[0] == b + 0x4844930 &&
                  s.capCall[1] == b + 0x4844984 && s.captureFn == b + 0x30691B0,
              "MapLocalCapture: Trigger's swap call exe+0x48446FF -> exe+0x483FA40, CaptureScene calls exe+0x4844930 / "
              "exe+0x4844984 -> exe+0x30691B0");
        Check(reinterpret_cast<uint8_t*>(s.posX) == b + 0x8FAA488 && reinterpret_cast<uint8_t*>(s.posY) == b + 0x8FAA48C &&
                  s.angOn == b + 0x941DA39 && reinterpret_cast<uint8_t*>(s.ang) == b + 0x941DA3C && s.pageOff == 0xE0,
              "MapLocalCapture: position exe+0x8FAA488 / +0x8FAA48C, angle exe+0x941DA39 / +0x941DA3C, page byte +0xE0");
        bool names = true;
        const char* const want[5] = {"LoadSecondPassRenderTarget", "LoadSceneDepthRenderTarget", "LoadBaseColorRenderTarget",
                                     "GetSceneDepthRenderTarget", "GetBaseColorRenderTarget"};
        for (int i = 0; i < 5; ++i) {
            const char* const n = *reinterpret_cast<const char* const*>(reinterpret_cast<uint8_t*>(s.readEntry[i]) - 8);
            if (strcmp(n, want[i]) != 0 || !game.text.Contains(static_cast<uint8_t*>(*s.readEntry[i]))) names = false;
        }
        Check(names, "MapLocalCapture: the five read entries carry their names and point into the exe's code");
        const char* const in = *reinterpret_cast<const char* const*>(reinterpret_cast<uint8_t*>(s.initEntry) - 8);
        Check(reinterpret_cast<uint8_t*>(s.initEntry) == b + 0x7CD4088 && strcmp(in, "InitializeMapWidget_LocalMap") == 0 &&
                  s.initTrigCall == b + 0x4920DF2 && s.initQuitCall == b + 0x4920DFA,
              "MapLocalCapture: InitializeMapWidget_LocalMap entry exe+0x7CD4088 (impl exe+0x4920D70 calls Trigger at exe+0x4920DF2, "
              "Quit at exe+0x4920DFA)");
        Check(s.placeWorld == 0xB0 && s.placeGame == 0x1B8 && s.placeFn == b + 0x4702970 && s.placeLevel == 0x78 && s.placeByte == 0xBB && s.openRet == b + 0x4735027,
              "MapLocalCaptureInsideLater: Trigger's interior test: world +0xB0, game instance +0x1B8, exe+0x4702970, level +0x78, byte +0xBB; the map key's opening exe+0x4735027");
    } else if (!miss) {
        Check(true, "MapLocalCapture: unknown build, pattern search only");
    }
    const int stubs = MapLocalCaptureTestStubs();
    Check(stubs == 0, "MapLocalCapture: the call-site stubs return only while the flag holds this thread's id (the swap stub only "
                      "for an already swapped primitive), else reach the game's function");
    if (stubs) printf("    failed checks (bits): 0x%X\n", stubs);
    const int logic = MapLocalCaptureTestLogic();
    Check(logic == 0, "MapLocalCapture: keys off pass; lazy runs the map pages' two set-up Triggers and the map menu's Trigger "
                      "placement-only (Quits as in the game) while the world page is shown and one full pair at the next read "
                      "(the Sobel read or a mod's texture read, also after a live switch to 0); the BP's switch pair right after "
                      "our pair places only, later or a second one runs in full; local-page opens run every pair; other callers, "
                      "unknown places, other threads and an unreadable page pass; game thread latched only by an identified call; "
                      "manager from the player controller; after a live switch to 0 the game's own full pairs clear the pending pair; a Trigger or read "
                      "re-entered inside a placement-only Trigger runs as in the game; MapLocalCaptureOnce: on the local page the first set-up pair "
                      "places only and the second runs in full (one alone: the pair at the run's end or at a read), the activation pair takes "
                      "the colour picture and its depth picture follows once in a calm frame or at a read, dropped at the map's close; the "
                      "placement number follows both components' transform and width");
    if (logic) printf("    failed checks (bits): 0x%X\n", logic);
    const int inside = MapLocalCaptureTestInside();
    Check(inside == 0, "MapLocalCaptureInsideLater: in an interior both set-up pairs of a local-page open place only (no material swap, no capture) and one "
                       "pair follows at the frame's end, once; exteriors, an unreadable place, water or actors in the picture's list, no pairing run, no "
                       "frame end seen, the world page and the key off: as in the game; the page's own outline pass before that end is drawn again after it, "
                       "another read gets the pair at once; the key switched off in between: still taken; the world gone: nothing owed; water work: twice; "
                       "with MapLocalCaptureOnce / Lazy; outlines not drawn again within three frames: the page's own pass is run once, not after a close or on the world "
                       "page; a tab inside an open menu: as in the game; the game's exterior way after all: off for the session");
    if (inside) printf("    failed checks (bits): 0x%X\n", inside);
    const int ahead = MapLocalShadersAheadTest();
    Check(ahead == 0, "MapLocalShadersAhead: behind a loading screen into an interior with a dry list whose piece count held for 10 frames, the game's Trigger "
                      "runs once with both captures stubbed (the material swap kept) and its Quit right after, nothing else of the module changed; once "
                      "per screen, again only if the list changed after the last ask (3 at most); the key off, no screen, a screen that ends first, outdoors, "
                      "water, a menu's freeze, an unreadable place: nothing; Trigger going back at its first checks: no Quit, 3 tries a screen; the "
                      "game's exterior way: Quit at once, off for the session; still the place the screen started in: only after the set frames; "
                      "the fade to the game begun first: nothing at that screen; no fade hook: never; a screen that asked nothing: after the fade-in "
                      "each entry asked (no Trigger / Quit) from play frame 30, calm frames only, 1.5 ms a frame, paused in menus, "
                      "left on its bound, key off, a new screen; outdoors nothing; a screen that asked: not again");
    if (ahead) printf("    failed checks (bits): 0x%X\n", ahead);
    const int direct = MapLocalShadersAheadDirectTest();
    Check(direct == 0, "MapLocalShadersAhead's direct ask (firstbuild2): the swap's offsets and UE's PrecachePSOs layout read from build 19115871's "
                       "bytes (a changed byte: not taken); a first-way entry asks the map's material once per collected element of a world slot, "
                       "with the piece's own params, vertex factories and priority, never for the world's materials; an overlay element kept, "
                       "Nanite or other vertex factories, another SetMaterial, a null piece, two elements of one material, the second way, UE's gate "
                       "closed, an element already of the map's material: nothing asked; every returned event released, every block freed; no "
                       "material set on any piece");
    if (direct) printf("    failed checks (bits): 0x%X\n", direct);
}
