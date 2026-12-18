// The local map's two scene captures (worker mapcapbuild 2026-12-13; S-051 map part; findings "mapcapture", "mapcapbuild").
//
// What the game does. The local map page shows two 2048 x 2048 render targets that two scene capture components on the
// player controller's ULocalMapManager fill: RT_LocalMapSceneDepth (read by the page's Sobel outline pass) and
// RT_LocalMapBaseColor (read by the page's picture material). They are filled only by ULocalMapManager::TriggerLocalMapMode
// (build 19115871 exe+0x48445A0): it swaps the materials of every registered map primitive, places both components over
// the player's position (the old engine's player x / y; the pawn's height; a north angle) and calls
// CaptureScene on each (two full scene renders); QuitLocalMapMode (exe+0x483A290) swaps the materials back. Callers: the
// map menu's Blueprint (WBP_Modern_MapQuestMenu): one Trigger + Quit pair three ticks after the menu is activated
// (BP_OnActivated), and one pair two ticks after each page switch (to the local page, to the world page); and the map
// widget's native InitializeMapWidget_LocalMap (impl exe+0x4920D70), which calls the Trigger and Quit impls itself
// (exe+0x4920DF2 / +0x4920DFA) and then lays the widget out; WBP_Modern_MapPage_C.InitializeMap calls it twice per open in
// the opening frame (worker mapa1). So every open takes three pairs of the same place: two in frame A (A+1 33-37 ms vs
// 15-17 with all captures off), the BP's 0.35-0.43 s later (game thread +9 ms, GPU 35 ms vs 5-9, then the game thread
// waits 42-55 ms for the render thread; mapcapture addendum, 17 opens).
// The textures are drawn by the local map page (its OnFocus runs MapPart: LoadSecondPassRenderTarget, then the Sobel
// material reads the depth texture into the second-pass texture; its picture material shows base colour + second pass).
// Trigger also PLACES both components (the player x / y, the pawn's height, OrthoWidth +0x380, the manager's
// yaw +0xC8, SetWorldLocation / SetWorldRotation) and Quit does not move them back; GetLocalMapCoordinates projects world
// positions through them (the local page's icons, laid out in the opening frame of every open; GetPlayerPosition;
// LocalMapToOblivionWorld; mods), so the placement is part of what a pair leaves behind (review mapcapbuildrev S1-1).
//
// MapLocalCaptureLazy (performance). While the map menu's current page is the world page, every pair of the map screen
// runs as a PLACEMENT-ONLY pair and the skip is remembered ("pending"): the game's own Trigger runs (components placed,
// made visible, +0x100 set) with its two CaptureScene calls and its per-primitive material swap going to stubs of ours that
// return at once while our game-thread flag holds this thread's id (the swap only for a primitive whose swap state +0xD9 is
// already set: then stock's swap restores the saved materials, saves those and the Quit restores them again, a net no-op;
// a primitive never swapped yet is swapped as in the game); then the game's Quit runs as usual (it restores and hides).
// So the manager, its components and the primitives end each pair as in the game; only the two textures are pending.
// That covers the map pages' two set-up pairs (InitializeMapWidget_LocalMap's table entry is wrapped to identify the
// caller, WBP_Modern_MapPage_C.InitializeMap at Stack.Code 955; its Trigger impl call goes to our stub), the activation
// pair and the world-switch pair. One full pair runs just before the next read: the map widget's
// LoadSecondPassRenderTarget (the Sobel read, at the local page's focus: a switch to the local page) or a mod's call of
// Load/Get SceneDepth/BaseColor RenderTarget (stock Blueprints never call those). The game is paused while the map is
// open, so that pair has the inputs the skipped pairs had. The BP's switch-to-local pair two ticks later then also runs
// placement-only when our pair ran at this switch's read with no pair in between (same manager, local page, within 2 s),
// so a switch takes one capture as in the game, two ticks earlier (and has one more slow frame: the 1 s animation burst below
// then covers the switch's busy frame; findings mapcapbuildfix2). EQUIVALENT: same place, old engine paused; wind, flames and
// sprites keep moving (base colour vs stock: Cheydinhal 2577 px vs a floor of 2915 and 80k vs 10-31k, outdoors 187-244k vs
// 141k, of 4.19M; max per-pixel difference 25 in all, as in the floors). Also: every rendered capture makes the skinned
// meshes in its view "recently rendered" for 1 s (UE 5.3 SceneVisibility.cpp, SkinnedMeshComponent.cpp:1359), so after a
// stock pair nearby characters animate ~1 s behind the map; with no capture on a world-page open they do not (unseen; the
// world does less, never more). Local-page opens run every pair as in the
// game: captures in the opening frame differ from later ones (the set-up pairs show the river at Cheydinhal, the
// activation pair two frames later does not), so no pair is ever skipped as "the same scene".
// Identification: the call must come from the exact class WBP_Modern_MapQuestMenu_C, from its ExecuteUbergraph at one of the
// three Trigger call sites (Stack.Code offsets 398 / 1169 / 1940, with the bytes there being EX_FinalFunction + a UFunction
// named TriggerLocalMapMode + EX_EndFunctionParms); the page is read from that menu's (or map page's) VMapMenuViewModel
// property (byte +0xE0, from GetCurrentPage's getter by pattern). Anything else (another caller, a mod's menu class, a
// changed Blueprint, a manager or view model that cannot be read, a UE4SS Lua hook on these functions, which calls them
// with another frame) passes through unchanged. A mod that shows the textures through the local map material (not the five
// natives) shows the last full capture until the next one. Game thread: NpcCreationPacing's, else the thread of the first identified
// map-menu call; calls from other threads pass.
//
// MapLocalCaptureOnce (maplocal2 2026-12-15; performance, S-051): an open that lands on the LOCAL page. The game takes six
// pictures then: the two set-up pairs (WBP_Modern_MapPage_C.InitializeMap runs twice in the opening frame, nothing reads the textures
// in between: the second pair paints over the first), then the activation pair three ticks later. With 1 it takes four, two of
// them at another time:
//   - the first of the two set-up pairs runs without its two captures (its material swap stays, it asks for shaders not used before);
//     the second runs in full. If no second one comes, the pair is taken at the end of the same pairing run (MapLocalCaptureStep),
//     or at a read before that: never an old picture.
//   - the activation pair takes its colour picture, which the page shows at once; its depth picture is owed. Only the Sobel
//     pass reads that one, and the page runs that pass at its next focus, not after the activation pair. It is taken in a calm
//     frame a few frames later (the map still open: the game stands still, same place), or right before a read. A full
//     pair before that, or the map's close, settles it.
//   - if queued water work ran inside the kept capture (WaterWork), the pair is taken as often as in the game.
// Why there is an activation pair at all: the set-up pairs run from a native of the map widget, before the menu is activated; the
// menu's own Blueprint asks for a pair after the activation and at every page switch. The colour pictures of the two are not the same
// (Cheydinhal: the set-up pair shows the river, the activation pair does not), so the last one is never left out.
//
// MapLocalCaptureInsideLater (interiors, the local page): Trigger and Quit each change the material of every map piece there, which looks up
// the piece's physics material and remakes its proxy; twice in the opening frame. With the key both set-up pairs place the cameras only (no
// swap, no captures), and the game's own pair runs once at that frame's end (MapLocalCaptureEdge, in the frame-rate cap hook, before the held
// push of MapOpenSplit).
//   - when the key opens the menu its page starts its fade at 0 in that frame: the page draws its outlines there, unseen, and again in the next frame (8 of 8 openings hooked
//     2026-12-16). The second pass comes from the menu's activation. If it does not come, the page's own pass is run here after three frames.
//   - only while the map key opens the menu (OpeningByKey): on a tab inside an open menu the page is in view in the set-up's frame and draws
//     its outlines only there, so that one runs as in the game (review mapinframerev S2-1).
//   - any other read of the textures before the frame's end gets the pair at once. The pair never waits longer than that frame.
//   - a piece whose shaders are still being compiled has no proxy (UE 5.3, r.PSOPrecache.ProxyCreationWhenPSOReady 1) and is missing in the
//     picture, in the game too; the game's second set-up pair comes a little later than its first and has more of them. So the pieces are
//     looked at after our pair (PiecesMissing); if one is missing, the pair is taken again right before the page's next outline pass (twice
//     at most; the page draws its outlines in two frames, so as a rule one repeat reaches them). Ruin, chapel, house, 2 launches each way
//     (2026-12-16): no more holes than the game, colour and outlines, by a rule set after that data: TO BE CONFIRMED by ck/first.py under the
//     rule fixed 2026-12-17. What is still missing then stays in the outlines, as in the game.
//   - not outdoors or in interiors that count as outdoors, not with water in the pictures' list, not when any of it cannot be read.
//
// MapLocalShadersAhead (interiors, behind the loading screen; 2026-12-17, review2 worked in): the pieces' shaders for the map's material asked
// for before any map opening. Behind a loading screen (freeze mode 1, no named freeze) BEFORE its fade to the game has begun (FadeToGameCalls
// unchanged since the screen's first frame; no ask at all without that hook, PrepareCollisionBehindLoadingScreen), in an interior
// (InteriorPlace) that is not the place the screen started in (or the screen has run 60 frames: the same place loaded again), with no water
// in the pictures' list (ListWithoutWater; kept so that the key acts only where MapLocalCaptureInsideLater acts), the list's piece count and
// Trigger's own list (the manager's +0xF0) unchanged for 10 frames, every entry of Trigger's list and the pawn alive, the game's own Trigger
// runs once with both CaptureScene calls stubbed and its Quit right after (MapLocalShadersAheadFrame, at the frame's end in
// NpcCreationPacing's cap hook). The swap and back is the one a map opening makes, so each piece issues the same pipeline-state requests
// (UE 5.3 SetMaterial -> PrecachePSOs; keyed by material, vertex factory and the component's precache flags); they compile in the background
// and are not cancelled by the swap back. No picture is taken. Up to 3 asks a screen, each later one only if the list changed after the last.
// A piece whose request was still open gets its proxy made again once when it completes (UE's FMarkRenderStateDirtyTask); that remake
// should land behind the screen: the lab DLL counts proxy changes up to the fade's start, up to the screen's end and in the 5 s after it
// (aim 0 from the fade on). Trigger going
// back at its first checks: tried again, 3 times a screen; the game's exterior way after all: nothing was swapped, its Quit at once, off for
// the session. The opening's "N of M pieces are missing" line is the measure. UI mods: acts without any menu, through the manager's own
// Trigger/Quit (class name checked as for the other keys); a mod that changes the manager's material is followed; one that replaces the
// local map's capture altogether makes the ask cost its swap for nothing.
//
// Hooks: the natives' entries in the classes' native tables (Trigger, InitializeMapWidget_LocalMap, the five texture reads),
// InitializeMapWidget_LocalMap's Trigger impl call and Trigger's material swap and two CaptureScene calls (written before
// the classes register, as MapPopupSpread does for its entries; start-up only). Ini [Fixes] MapLocalCaptureLazy: 0 = off
// (nothing installed), 1 = on; installed at start-up if on, then live (a pending pair still runs at the next read after a
// live switch to 0). MapLocalCaptureOnce: the same hooks, installed if either key is on at the start, then live.
#include "common.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <intrin.h>
#include <string_view>
#include <thread>
#include <vector>

namespace opf {
uint64_t NpcPacingNowUs();  // npc_pacing.cpp

namespace {

// ---- UE 5.3 layouts (as guards/switch_look_restore.cpp; checked on the stuckfx dump) ----
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructProps = 0x50, kStructScript = 0x60;
constexpr size_t kFieldClass = 0x08, kFieldNext = 0x18, kFieldName = 0x20, kPropOffset = 0x44;
constexpr size_t kFrameNode = 0x10, kFrameObject = 0x18, kFrameCode = 0x20;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
// ULocalMapManager (TriggerLocalMapMode / QuitLocalMapMode, build 19115871): depth component +0xD0, base-colour component
// +0xD8, ortho width +0xE8, registered map components TArray +0xF0 (data) / +0xF8 (count), the pawn +0x108 (-> root
// component +0x1A0 -> location +0x280, three doubles)
constexpr size_t kMgrOn = 0x100;  // the manager's "on the local map" byte, set by Trigger, cleared by Quit
constexpr size_t kMgrDepth = 0xD0, kMgrBase = 0xD8, kMgrOrtho = 0xE8, kMgrComps = 0xF0, kMgrCompNum = 0xF8, kMgrPawn = 0x108;
constexpr size_t kPawnRoot = 0x1A0, kRootLoc = 0x280;
constexpr size_t kCompProxy = 0x578, kCompScale = 0x2A0;  // UPrimitiveComponent::SceneProxy (as render/water_rebuild_skip.cpp finds it), ComponentToWorld's scale
// USceneComponent::ComponentToWorld (FTransform: rotation +0x260, translation = kRootLoc, scale +0x2A0); USceneCaptureComponent2D::OrthoWidth
constexpr size_t kCompToWorld = kRootLoc - 0x20, kCompOrtho = 0x380;
// Stack.Code at the exec functions' entry in WBP_Modern_MapQuestMenu's ExecuteUbergraph (our kismet dump, mapcapture):
// activation, switch to the local page, switch to the world page
constexpr int32_t kTrigAt[3] = {398, 1169, 1940};
constexpr int32_t kQuitAt[3] = {505, 1276, 2047};
constexpr uint8_t kExFinalFunction = 0x1C, kExEndParms = 0x16, kExLocalVariable = 0x00;
// WBP_Modern_MapPage_C.InitializeMap's call of the map widget's InitializeMapWidget_LocalMap: Stack.Code at the native's
// entry points at its one parameter (EX_LocalVariable K2Node_MakeStruct_LegacyMapMenuLocalMapProperties), then
// EX_EndFunctionParms; the script is 968 bytes long
constexpr int32_t kInitAt = 955, kInitScript = 968;
constexpr int32_t kMapPartScript = 450;  // WBP_Modern_MapPage_C.MapPart: loads the second pass's texture, draws the outlines into it
constexpr uint8_t kPageWorld = 1;   // EMapPage: 0 local, 1 world (the Blueprint's RequestSwitchPage(0) shows the local page)

// ---- byte patterns ----
// a UFunction exec thunk with no parameters: Stack.Code += !!Stack.Code; jmp impl
constexpr char kThunk[] = "48 8B 42 20 45 33 C0 48 85 C0 41 0F 95 C0 4C 03 C0 4C 89 42 20 E9";
constexpr size_t kThunkJmp = 0x15;
// TriggerLocalMapMode (exe+0x48445A0): prologue, the depth / base / pawn checks
constexpr char kTrigFn[] =
    "48 89 5C 24 20 55 48 8D 6C 24 A9 48 81 EC B0 00 00 00 48 8B D9 E8 ?? ?? ?? ?? 48 83 BB D0 00 00 00 00 0F 84 ?? ?? ?? ?? "
    "48 83 BB D8 00 00 00 00 0F 84 ?? ?? ?? ?? 48 8B 83 08 01 00 00 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 80 A0 01 00 00";
// ... the player position reads (exe+0x48447D6): movss xmm3,[x]; movss xmm4,[y]; movaps xmm0,xmm4; roundps xmm0,xmm0,1
constexpr char kTrigPos[] = "F3 0F 10 1D ?? ?? ?? ?? F3 0F 10 25 ?? ?? ?? ?? 0F 28 C4 66 0F 3A 08 C0 01";
constexpr size_t kTrigPosAt = 0x236;
// ... the angle (exe+0x48448A7): cmp byte [on],0; movaps xmm8/7/6 restores; je; movss xmm0,[angle]
constexpr char kTrigAng[] =
    "80 3D ?? ?? ?? ?? 00 44 0F 28 84 24 80 00 00 00 0F 28 BC 24 90 00 00 00 0F 28 B4 24 A0 00 00 00 74 ?? F3 0F 10 05";
constexpr size_t kTrigAngAt = 0x307;
// QuitLocalMapMode (exe+0x483A290): prologue, the depth / base / pawn checks
constexpr char kQuitFn[] =
    "40 53 48 83 EC 60 48 8B D9 E8 ?? ?? ?? ?? 48 83 BB D0 00 00 00 00 0F 84 ?? ?? ?? ?? 48 83 BB D8 00 00 00 00 0F 84 ?? ?? ?? ?? "
    "48 83 BB 08 01 00 00 00";
// VMapMenuViewModel::GetCurrentPage's exec thunk (exe+0x468AF40): ... call getter; mov [rbx],al
constexpr char kPageThunk[] =
    "40 53 48 83 EC 20 48 8B 42 20 45 33 C9 48 85 C0 49 8B D8 41 0F 95 C1 4C 03 C8 4C 89 4A 20 E8 ?? ?? ?? ?? 88 03";
constexpr size_t kPageThunkCall = 0x1E;
constexpr char kPageGetter[] = "0F B6 81 ?? ?? ?? ?? C3";  // movzx eax,byte [rcx+d32]; ret (exe+0x491C870, +0xE0)
// Z_Construct_UFunction_* (a native-table look-alike pair in the reflection data): skipped
constexpr char kConstructPro[] = "48 83 EC 28 48 8B 05";
// InitializeMapWidget_LocalMap's impl (exe+0x4920D70): its prologue, and its own Trigger + Quit impl calls on the manager it
// got from the owning player's GetComponentByClass(ULocalMapManager) (+0x7F: test rax / jz / IsValid flags / mov rcx,rbx;
// call Trigger; mov rcx,rbx; call Quit)
constexpr char kInitFn[] = "48 89 5C 24 10 56 48 83 EC 20 4C 8D 42 08 48 8B F1 48 8B 12 E8";
constexpr char kInitCalls[] = "48 85 C0 74 1A 8B 40 08 A9 00 00 00 60 75 10 48 8B CB E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ??";
constexpr size_t kInitCallsAt = 0x70, kInitTrigIn = 0x12, kInitQuitIn = 0x1A;
// TriggerLocalMapMode's per-primitive material swap call (exe+0x48446F4: mov rcx,[rbx+0xF0]; mov rcx,[rdi+rcx]; call swap;
// jmp) and its two CaptureScene calls (exe+0x4844914 / +0x4844968: mov rcx,[rbx+0xD0 / 0xD8]; SetVisibility(true) through the
// vtable +0x2D0; mov rcx,[rbx+...]; call CaptureScene; the second followed by mov byte [rbx+0x100],1), each once in its first
// 0x500 bytes
constexpr char kTrigSwap[] = "48 8B 8B F0 00 00 00 48 8B 0C 0F E8 ?? ?? ?? ?? EB";
constexpr size_t kTrigSwapCall = 0x0B;
constexpr char kTrigCapD[] = "48 8B 8B D0 00 00 00 45 33 C0 B2 01 48 8B 01 FF 90 D0 02 00 00 48 8B 8B D0 00 00 00 E8";
constexpr char kTrigCapB[] =
    "48 8B 8B D8 00 00 00 45 33 C0 B2 01 48 8B 01 FF 90 D0 02 00 00 48 8B 8B D8 00 00 00 E8 ?? ?? ?? ?? C6 83 00 01 00 00 01";
constexpr size_t kTrigCapCall = 0x1C, kTrigScan = 0x500;
// ... how it tells an interior (exe+0x4844656): the world of the manager (+0xB0; GetWorld if not there yet); its game instance (+0x1B8);
// call the current level's subsystem; mov rcx,[rax+0x78] (the level); cmp byte [rcx+0xBB],0; je interior
constexpr char kTrigPlace[] =
    "48 8B 83 ?? ?? 00 00 48 85 C0 75 08 48 8B CB E8 ?? ?? ?? ?? 48 8B 88 ?? ?? 00 00 E8 ?? ?? ?? ?? F3 0F 10 35 ?? ?? ?? ?? "
    "48 8B 48 ?? 80 B9 ?? ?? 00 00 00 74";
// The map key's open handler (exe+0x4734FEB): page 3; shown already? else show (exe+0x4735022), whose return address is on the stack of
// everything the menu makes while it opens. A tab inside an open player menu, or the map key with the menu open, does not come through it
constexpr char kOpenMap[] =
    "C6 83 E2 00 00 00 01 E8 ?? ?? ?? ?? B2 03 48 8B C8 E8 ?? ?? ?? ?? 48 8D 4D 20 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? "
    "84 C0 75 ?? 4C 8D 05 ?? ?? ?? ?? B2 01 48 8B CB E8";
constexpr size_t kOpenMapRet = 0x3C;  // exe+0x4735027
constexpr int kOpenDepth = 200;  // frames looked through (95 in all 1346 recorded stacks that reach the handler)
constexpr size_t kPlaceWorld = 0x03, kPlaceGame = 0x17, kPlaceCall = 0x1B, kPlaceLevel = 0x2B, kPlaceByte = 0x2E;
// the swap (exe+0x483FA40): prologue, its call of the restore, then the primitive's "swapped" byte +0xD9 = 1
constexpr char kSwapFn[] =
    "40 55 41 56 48 8B EC 48 83 EC 78 83 B9 F8 00 00 00 00 4C 8B F1 0F 8E ?? ?? ?? ?? 48 83 B9 D0 00 00 00 00 0F 84 ?? ?? ?? ?? "
    "48 89 74 24 70 4C 89 6C 24 58 4C 89 7C 24 50 E8 ?? ?? ?? ?? 49 8D B6 E0 00 00 00 41 C6 86 D9 00 00 00 01";
constexpr size_t kSwapRestoreCall = 0x38;
// the restore (exe+0x483FD40, also called by QuitLocalMapMode): returns at once unless the "swapped" byte is set
constexpr char kRestoreFn[] = "40 55 48 83 EC 30 80 B9 D9 00 00 00 00 48 8B E9 0F 84";
constexpr uint8_t kSwappedAt = 0xD9;

// the map widget's natives that read the two textures (index 0 = the Sobel read the game makes)
constexpr const char* kReadNames[5] = {"LoadSecondPassRenderTarget", "LoadSceneDepthRenderTarget", "LoadBaseColorRenderTarget",
                                       "GetSceneDepthRenderTarget", "GetBaseColorRenderTarget"};
constexpr int kReads = 5;

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool operator!=(const NameId& o) const { return !(*this == o); }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using ExecFn = void (*)(uint8_t* context, uint8_t* stack, void* result);
using MgrFn = void (*)(uint8_t* mgr);

struct State {
    bool found = false, searched = false, installed = false;
    MapLocalCaptureSites s;
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    ExecFn origTrig = nullptr, origRead[kReads] = {}, origInit = nullptr;
    MgrFn trigImpl = nullptr, quitImpl = nullptr;
    int (*askEntry)(uint8_t* e) = nullptr;  // one map entry asked directly (MapLocalShadersAhead after the fade-in; DaAskEntry or a test fake)
    void* (*getPc)() = nullptr;  // the play world's player controller (NpcCreationPacing's), or a test fake
    uint64_t (*now)() = nullptr;
    volatile uint32_t* placeFlag = nullptr;  // [0] read by the swap stub: the thread id of a placement-only Trigger, else 0; [3]: no swap at all
                                             // [1] / [2]: the same for the depth / the base-colour component's CaptureScene call
    // names (FNAME_Find; looked up when first needed, a failure looked up again next time)
    bool namesOk = false;
    NameId menuCls, uber, trigName, quitName, vmName, vmCls, mgrName, mgrCls, objProp;
    bool initNamesOk = false;
    NameId pageCls, initMap, initName;  // WBP_Modern_MapPage_C, its InitializeMap, InitializeMapWidget_LocalMap
    // game thread state
    uint8_t* mgr = nullptr;  // the manager seen last (checked alive before use)
    const uint8_t* mgrCls_ = nullptr;
    const uint8_t* mgrOuter = nullptr;
    int32_t mgrIndex = -1;
    NameId mgrObjName;
    uint8_t* initPage = nullptr;    // the map page whose InitializeMap -> InitializeMapWidget_LocalMap is running (identified)
    uint8_t* readRunMgr = nullptr;  // our pair ran at a read with this manager and no pair ran since (the switch pair's skip)
    uint64_t readRunAt = 0;
    // MapLocalCaptureOnce
    bool setupSkipped = false;      // the first set-up pair of this open ran placement-only: the second one runs in full
    bool setupDone = false;         // ... and did, or none was left out, in this pairing run: a further one runs in full too
    uint64_t stepAt = 0;            // MapLocalCaptureStep ran last (it settles what was left out; without it nothing is left out)
    bool inRun = false;             // inside a pairing run (MapPopupSpread's window): its end settles a set-up pair left out
    bool freezeKnown = false;       // ReadMenuFreeze works (else the depth picture is never left for later)
    uint64_t frame = 0, owedAt = 0;  // the frame of the last step, of the activation
    bool (*water)(uint64_t* n) = nullptr;  // the water view extension's work so far (WaterWork), or a test fake
    // MapLocalCaptureInsideLater
    bool moved = false;             // the set-up's pair of this opening frame is to be taken at the frame's end (then g_pending is set too)
    bool movedRead = false;         // ... and the page drew its outlines before that (an opening that is not split)
    uint8_t* movedMgr = nullptr;
    uint64_t edgeAt = 0;            // MapLocalCaptureEdge ran last
    bool insideOff = false;         // something was not as read: off for the session
    bool capEdge = false;           // the last MapLocalCaptureEdge was the frame-rate cap hook's: the next FrameRun is the same frame's
    uint8_t* movedPage = nullptr;   // the map page of the opening, and its MapPart (a UFunction), for the outlines
    uint8_t* movedPart = nullptr;
    bool (*opening)() = nullptr;    // OpeningByKey, or a test fake
    void (*processEvent)(void* obj, void* fn, void* parms) = nullptr;
    const uint8_t* listCls = nullptr;  // the capture component's class the three offsets are for
    uint32_t listComps = 0, listActors = 0, listMode = 0;
    uint8_t* (*weak)(int32_t index, int32_t serial) = nullptr;  // a weak pointer's object, or a test fake
    int bare = 0;                   // pieces without a proxy before the swap: not waited for, only told in the log
    int again = 0;                  // pairs taken again in this opening because pieces were missing
    uint8_t* piecesMgr = nullptr;   // the manager g_pieces was read from; null = nothing to look at
    Section text;                   // the game's code (a proxy's first virtual function lies there)
    int (*drawn)(const uint8_t* comp) = nullptr;  // DrawnNow, or a test fake
    // property offset caches (per class)
    const uint8_t* vmPropCls = nullptr;
    uint32_t vmPropOff = 0;
    const uint8_t* mgrPropCls = nullptr;
    uint32_t mgrPropOff = 0;
    const uint8_t* pagePropCls = nullptr;
    uint32_t pagePropOff = 0;
};
State g;
struct Piece {  // a map piece of the opening: the component (weak)
    int32_t weak[2];
};
std::vector<Piece> g_pieces;  // those that had a proxy before the material swap (game thread)
std::atomic<int> g_lazy{0};
std::atomic<int> g_once{0};  // MapLocalCaptureOnce: bit 1 the set-up pairs, bit 2 the activation pair's depth picture
std::atomic<int> g_inside{0};        // MapLocalCaptureInsideLater
constexpr int kRedrawFrames = 3;
std::atomic<int> g_redraw{0};        // ... the outlines drawn too early are to be drawn again: frames left to wait for it
std::atomic<bool> g_pending{false};  // a capture was skipped and no full pair ran since (game thread writes; reads may poll)
std::atomic<bool> g_owed{false};     // MapLocalCaptureOnce: the activation pair's depth picture is still to be taken
std::atomic<uint32_t> g_gt{0};       // the game thread (Thread())
bool g_testing = false;
bool g_testFrozen = true;  // self-test: the menu holds the game
constexpr uint64_t kSwitchMs = 2000;  // our pair at the switch's read and the BP's switch pair two ticks later

struct Stats {
    std::atomic<uint64_t> skipWorld{0}, placeOnly{0}, ranLazy{0}, passBp{0}, passOther{0}, flagRuns{0}, noMgr{0}, notOnGt{0},
        unknownSite{0}, noPage{0}, readsSeen{0}, skipInitWorld{0}, passInit{0}, passInitOther{0}, skipSwitch{0}, nested{0},
        onceSetup{0}, onceSetupLate{0}, onceOwed{0}, onceCalm{0}, onceRead{0}, onceClosed{0},
        onceWaterSetup{0}, onceWaterOpen{0}, onceFull{0},
        inside{0}, insideUs{0}, insideRead{0}, insideEarly{0}, insideGone{0}, insideWater{0}, insideStock{0}, insideOther{0}, insideTab{0}, insideLeft{0}, insideRedrawn{0}, insideNull{0},
        insideAgain{0}, insideMissing{0};
} g_st;
uint64_t g_logged[39] = {};
std::atomic<int> g_onceUnknown{0}, g_onceNoPage{0}, g_onceNoMgr{0}, g_onceInitUnknown{0};
int g_events = 0;  // one line per decision, the first 300 of a session (one or two per map open)
constexpr const char* kBlockName[4] = {"activation", "switch to the local page", "switch to the world page", "map page set-up"};

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const void* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : nullptr;
}
NameId NameOf(const void* obj)
{
    NameId n;
    if (obj) Rd(static_cast<const uint8_t*>(obj) + kObjName, &n);
    return n;
}
NameId Lookup(const wchar_t* text)
{
    NameId n;
    if (g.fname) g.fname(&n, text, 0);  // FNAME_Find: none until the name exists
    return n;
}
bool ResolveNames()
{
    if (g.namesOk) return true;
    g.menuCls = Lookup(L"WBP_Modern_MapQuestMenu_C");
    g.uber = Lookup(L"ExecuteUbergraph_WBP_Modern_MapQuestMenu");
    g.trigName = Lookup(L"TriggerLocalMapMode");
    g.quitName = Lookup(L"QuitLocalMapMode");
    g.vmName = Lookup(L"VMapMenuViewModel");  // the menu's property and the view model's class have the same name
    g.vmCls = g.vmName;
    g.mgrName = Lookup(L"LocalMapManager");  // the player controller's property and the manager's class
    g.mgrCls = g.mgrName;
    g.objProp = Lookup(L"ObjectProperty");
    g.namesOk = g.menuCls.valid() && g.uber.valid() && g.trigName.valid() && g.quitName.valid() && g.vmName.valid() &&
                g.mgrName.valid() && g.objProp.valid();
    return g.namesOk;
}
bool ResolveInitNames()
{
    if (g.initNamesOk) return true;
    if (!ResolveNames()) return false;
    g.pageCls = Lookup(L"WBP_Modern_MapPage_C");
    g.initMap = Lookup(L"InitializeMap");
    g.initName = Lookup(L"InitializeMapWidget_LocalMap");
    g.initNamesOk = g.pageCls.valid() && g.initMap.valid() && g.initName.valid();
    return g.initNamesOk;
}
const uint8_t* ClassNamed(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 24; ++depth) {
        if (NameOf(cls) == name) return cls;
        cls = Ptr(cls, kStructSuper);
    }
    return nullptr;
}
// An object property of the class chain by name: its offset, or 0
uint32_t ObjectPropOffset(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 24; ++depth, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFieldNext)) {
            NameId n;
            if (!Rd(f + kFieldName, &n) || n != name) continue;
            NameId fc;
            const uint8_t* const fcls = Ptr(f, kFieldClass);
            int32_t off = -1;
            if (!fcls || !Rd(fcls, &fc) || fc != g.objProp || !Rd(f + kPropOffset, &off) || off <= 0 || off >= 0x4000) return 0;
            return static_cast<uint32_t>(off);
        }
    }
    return 0;
}
// Any property of the class chain by name: its offset, or 0
uint32_t PropOffset(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; name.valid() && cls && depth < 24; ++depth, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFieldNext)) {
            NameId n;
            int32_t off = -1;
            if (!Rd(f + kFieldName, &n) || n != name) continue;
            return Rd(f + kPropOffset, &off) && off > 0 && off < 0x4000 ? static_cast<uint32_t>(off) : 0;
        }
    }
    return 0;
}
// A weak pointer's object, if it is alive
uint8_t* WeakObject(int32_t index, int32_t serial)
{
    int32_t num = 0, flags = 0, has = 0;
    if (!g.objArray || index < 0 || !Rd(g.objArray + kArrayNum, &num) || index >= num) return nullptr;
    uint8_t* const chunk = Ptr(Ptr(g.objArray, kArrayChunks), static_cast<size_t>(index >> 16) * 8);
    const uint8_t* const item = chunk ? chunk + kItemSize * (index & 0xFFFF) : nullptr;
    return item && Rd(item + 16, &has) && has == serial && Rd(item + kItemFlags, &flags) && !(flags & kItemDead) ? Ptr(item, 0) : nullptr;
}
bool ItemAlive(const uint8_t* p)
{
    if (!g.objArray) return g_testing;  // no GUObjectArray: never trusted outside the self-test
    int32_t index = -1, num = 0, flags = 0;
    uint8_t* const* chunks = nullptr;
    uint8_t* chunk = nullptr;
    uint8_t* obj = nullptr;
    if (!Rd(p + kObjIndex, &index) || index < 0 || !Rd(g.objArray + kArrayNum, &num) || index >= num ||
        !Rd(g.objArray + kArrayChunks, &chunks) || !chunks || !Rd(chunks + (index >> 16), &chunk) || !chunk)
        return false;
    const uint8_t* const item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, &obj) && obj == p && Rd(item + kItemFlags, &flags) && !(flags & kItemDead);
}

// ---- the manager ----
void RememberMgr(uint8_t* mgr)
{
    if (!mgr || mgr == g.mgr) return;
    g.mgr = mgr;
    g.mgrCls_ = Ptr(mgr, kObjClass);
    g.mgrOuter = Ptr(mgr, kObjOuter);
    g.mgrObjName = NameOf(mgr);
    Rd(mgr + kObjIndex, &g.mgrIndex);
}
bool MgrAlive(uint8_t* mgr)
{
    if (!mgr || !ItemAlive(mgr)) return false;
    const uint8_t* const cls = Ptr(mgr, kObjClass);
    if (!ClassNamed(cls, g.mgrCls)) return false;
    // the two capture components and the pawn the game's Trigger checks itself
    uint8_t* const depth = Ptr(mgr, kMgrDepth);
    uint8_t* const base = Ptr(mgr, kMgrBase);
    return depth && base && Ptr(mgr, kMgrPawn);
}
// The manager to capture with: the one the Blueprint called last if still the same object, else the player controller's
// LocalMapManager property (a new session's first open on the local page: no Trigger seen yet)
uint8_t* CurrentMgr()
{
    if (g.mgr) {
        int32_t index = -1;
        if (Rd(g.mgr + kObjIndex, &index) && index == g.mgrIndex && Ptr(g.mgr, kObjClass) == g.mgrCls_ &&
            Ptr(g.mgr, kObjOuter) == g.mgrOuter && NameOf(g.mgr) == g.mgrObjName && MgrAlive(g.mgr))
            return g.mgr;
        g.mgr = nullptr;
    }
    uint8_t* const pc = g.getPc ? static_cast<uint8_t*>(g.getPc()) : nullptr;
    if (!pc || !ItemAlive(pc)) return nullptr;
    const uint8_t* const cls = Ptr(pc, kObjClass);
    if (cls != g.mgrPropCls) {
        g.mgrPropCls = cls;
        g.mgrPropOff = ObjectPropOffset(cls, g.mgrName);
    }
    uint8_t* const mgr = g.mgrPropOff ? Ptr(pc, g.mgrPropOff) : nullptr;
    if (!MgrAlive(mgr)) return nullptr;
    RememberMgr(mgr);
    return mgr;
}

// A full pair ran: nothing is pending any more, and the next switch pair is not ours to skip
void NoteRan()
{
    g_pending.store(false, std::memory_order_relaxed);
    if (g_owed.exchange(false, std::memory_order_relaxed)) g_st.onceFull.fetch_add(1, std::memory_order_relaxed);
    g.readRunMgr = nullptr;
    g.moved = false;
}
// MapLocalCaptureOnce and water (review maplocalrev2 S2-2). CaptureScene sends the pending render-state updates first; then the
// engine's water view extension, in the SetupView of the frame's first view, works off what is queued (the water bodies' material
// values, a zone's water-info redraw). What that changes shows in the NEXT capture. With two pairs the second one has it; a single
// pair whose own capture did that work would not. So the calls are counted around the kept capture, and if there was one the pair
// is taken as often as the game takes it. Without the detour that counts them (WaterInfoSkip 0) nothing is left out.
bool WaterWork(uint64_t* n)
{
    if (!WaterInfoGtSite()) return false;
    *n = WaterInfoGtCalls();
    return true;
}
std::atomic<int> g_onceNoWater{0};
bool OnceOn(int bit)
{
    uint64_t n;
    if ((g_once.load(std::memory_order_relaxed) & bit) == 0) return false;
    if (g.water && g.water(&n)) return true;
    if (!g_testing && !g_onceNoWater.exchange(1))
        Log("[mapcap] MapLocalCaptureOnce does nothing in this session: water updates cannot be told without WaterInfoSkip's step (its key was "
            "0 when the game started, or the step was not found): the map's pictures are taken as in the game");
    return false;
}
uint64_t WaterNow()
{
    uint64_t n = 0;
    return g.water && g.water(&n) ? n : 0;
}
// The stubs of Trigger's calls return at once for this thread while f runs: which = bit 0 the material swap of primitives that are
// swapped already, bit 1 the depth capture, bit 2 the base-colour capture, bit 3 the material swap of all primitives
template <class F> void Stubbed(int which, F&& f)
{
    const uint32_t outer[4] = {g.placeFlag[0], g.placeFlag[1], g.placeFlag[2], g.placeFlag[3]}, me = GetCurrentThreadId();
    for (int k = 0; k < 4; ++k) g.placeFlag[k] = (which >> k) & 1 ? me : 0;
    f();
    for (int k = 0; k < 4; ++k) g.placeFlag[k] = outer[k];
}
// ---- MapLocalCaptureInsideLater: are the shaders there? ----
// Has the component a scene proxy now? 1 yes, 0 no, -1 not readable (the field does not hold what it should)
int DrawnNow(const uint8_t* comp)
{
    uint8_t* proxy = nullptr;
    if (!comp || !Rd(comp + kCompProxy, &proxy)) return -1;
    if (!proxy) return 0;
    const uint8_t* const fn = Ptr(Ptr(proxy, 0), 0);
    return fn && g.text.Contains(fn) ? 1 : -1;
}
// The map pieces of this opening that have a proxy, read before the material swap (after ListWithoutWater: its offsets). false = not readable
bool ReadPieces(const uint8_t* mgr)
{
    g_pieces.clear();
    g.piecesMgr = nullptr;
    g.again = g.bare = 0;
    static std::vector<Piece> all;  // the depth picture's list, to compare with
    for (const size_t at : {kMgrDepth, kMgrBase}) {
        const uint8_t* const comp = Ptr(mgr, at);
        const uint8_t* const list = comp && g.listComps ? Ptr(comp, g.listComps) : nullptr;
        int32_t n = -1;
        if (!list || !Rd(comp + g.listComps + 8, &n) || n <= 0 || n > 65536) return false;
        if (at == kMgrDepth) all.assign(static_cast<size_t>(n), Piece{});
        else if (static_cast<size_t>(n) == all.size()) {  // the same list, as a rule
            bool same = true;
            for (int32_t i = 0; same && i < n; ++i) {
                Piece p{};
                same = Rd(list + static_cast<size_t>(i) * 8, &p.weak) && memcmp(&all[i], &p, sizeof p) == 0;
            }
            if (same) break;
        }
        for (int32_t i = 0; i < n; ++i) {
            Piece p{};
            if (!Rd(list + static_cast<size_t>(i) * 8, &p.weak)) return false;
            if (at == kMgrDepth) all[i] = p;
            const uint8_t* const c = g.weak(p.weak[0], p.weak[1]);
            if (!c) continue;
            const int d = g.drawn ? g.drawn(c) : -1;
            if (d < 0) return false;
            if (d == 1) g_pieces.push_back(p);
            else ++g.bare;
        }
    }
    g.piecesMgr = const_cast<uint8_t*>(mgr);
    return true;
}
char g_lastAsk[768] = {};    // the nanite ask (2026-12-17): the last after-fade ask's own counts (DirectCounts), for the opening's line
bool g_lastAskShown = true;
// After a pair's captures, before the swap back: CaptureScene has sent the render-state updates, so a piece with a proxy now is in the picture.
// Returns the pieces that had one before the swap and have none now: their shaders are not there yet
int PiecesMissing(const uint8_t* mgr)
{
    int missing = 0;
    if (!g.piecesMgr || g.piecesMgr != mgr) return 0;
    for (const Piece& p : g_pieces)
        if (const uint8_t* const c = g.weak(p.weak[0], p.weak[1])) missing += g.drawn(c) == 0;
    return missing;
}
constexpr int kAgainMax = 2;
// This module's own pair (the game's Trigger and Quit, called directly)
void RunPair(uint8_t* mgr)
{
    g.trigImpl(mgr);
    const int missing = PiecesMissing(mgr);
    g.quitImpl(mgr);
    NoteRan();
    const bool askNote = false;  // review5 S3-3: the per-ask counts are lab only
    g_lastAskShown = true;
    if (!missing) {
        return;
    }
    g_st.insideMissing.fetch_add(static_cast<uint64_t>(missing), std::memory_order_relaxed);
    const bool more = g.again < kAgainMax;
    if (more) ++g.again, g_pending.store(true, std::memory_order_relaxed);  // the next read takes the pair once more
    if (g_events < 300 && !g_testing)
        ++g_events, Log("[mapcap] interior set-up: %d of %d pieces are missing in the pair's pictures, their shaders are not there yet%s%s%s", missing,
                        static_cast<int>(g_pieces.size()), more ? "; once more at the next outline pass" : "", askNote ? "; the last after-fade ask: " : "",
                        askNote ? g_lastAsk : "");
}
// The depth picture the activation pair left out (MapLocalCaptureOnce): the game's Trigger and Quit with the colour capture stubbed
bool RunOwedDepth(uint8_t* mgr)  // false: not taken (lab fault 6), so it counts nowhere
{
    Stubbed(4, [&] { g.trigImpl(mgr); });
    g.quitImpl(mgr);
    g_owed.store(false, std::memory_order_relaxed);
    return true;
}
// Why a call was not taken for the map screen's own (the first 8 per session; ids of the names compared, so a game update
// that renamed something shows which check failed)
std::atomic<int> g_diag{0};
void Diag(const char* what, const uint8_t* obj, const uint8_t* node, const uint8_t* code, const NameId& wantCls, const NameId& wantNode)
{
    if (g_testing || g_diag.fetch_add(1) >= 8) return;
    const uint8_t* const cls = Ptr(obj, kObjClass);
    const uint8_t* const script = Ptr(node, kStructScript);
    int32_t num = -1;
    if (node) Rd(node + kStructScript + 8, &num);
    Log("[mapcap] %s not identified: class name %u (want %u), node name %u (want %u), node outer %s the class, script %d bytes, "
        "code %+lld", what, NameOf(cls).index, wantCls.index, NameOf(node).index, wantNode.index,
        Ptr(node, kObjOuter) == cls ? "is" : "is not", num, script && code ? static_cast<long long>(code - script) : -1LL);
}

// Which of the map menu Blueprint's three blocks this Trigger / Quit call is (0 activation, 1 switch to the local page,
// 2 switch to the world page), or -1 (another caller, or a Blueprint that is not the one read)
int BlockOf(uint8_t* stack, bool trig, uint8_t** menu)
{
    uint8_t* const obj = Ptr(stack, kFrameObject);
    const uint8_t* const node = Ptr(stack, kFrameNode);
    const uint8_t* const code = Ptr(stack, kFrameCode);
    if (!obj || !node || !code || !ResolveNames()) {
        if (!g_testing && g_diag.fetch_add(1) < 8)
            Log("[mapcap] a %s call not identified: frame object %p node %p code %p, names %s", trig ? "Trigger" : "Quit", obj, node, code,
                g.namesOk ? "found" : "not found");
        return -1;
    }
    const uint8_t* const cls = Ptr(obj, kObjClass);
    if (!cls || NameOf(cls) != g.menuCls || NameOf(node) != g.uber || Ptr(node, kObjOuter) != cls) {
        Diag(trig ? "a Trigger call" : "a Quit call", obj, node, code, g.menuCls, g.uber);
        return -1;
    }
    const uint8_t* const script = Ptr(node, kStructScript);
    int32_t num = 0;
    if (!script || !Rd(node + kStructScript + 8, &num) || code < script + 9 || code >= script + num) {
        Diag(trig ? "a Trigger call (code outside the script)" : "a Quit call (code outside the script)", obj, node, code, g.menuCls, g.uber);
        return -1;
    }
    const int32_t off = static_cast<int32_t>(code - script);
    uint8_t b0 = 0, b9 = 0;
    const uint8_t* fn = nullptr;
    if (!Rd(code, &b0) || !Rd(code - 9, &b9) || !Rd(code - 8, &fn) || b0 != kExEndParms || b9 != kExFinalFunction ||
        NameOf(fn) != (trig ? g.trigName : g.quitName)) {
        if (!g_testing && g_diag.fetch_add(1) < 8)
            Log("[mapcap] a map menu %s call at +%d: bytes %02X .. %02X, function name %u (want %u): passed through", trig ? "Trigger" : "Quit",
                off, b9, b0, NameOf(fn).index, (trig ? g.trigName : g.quitName).index);
        return -1;
    }
    const int32_t* const at = trig ? kTrigAt : kQuitAt;
    for (int k = 0; k < 3; ++k)
        if (off == at[k]) {
            *menu = obj;
            return k;
        }
    if (!g_onceUnknown.exchange(1)) Log("[mapcap] a map menu %s call at an unknown place (+%d): passed through", trig ? "Trigger" : "Quit", off);
    g_st.unknownSite.fetch_add(1, std::memory_order_relaxed);
    return -1;
}
// The map menu's current page: 1 world, 0 local, -1 not readable
int PageOf(uint8_t* menu, bool isPage = false)
{
    // the map menu and its map pages each have a VMapMenuViewModel property (the same view model)
    const uint8_t*& pc = isPage ? g.pagePropCls : g.vmPropCls;
    uint32_t& po = isPage ? g.pagePropOff : g.vmPropOff;
    const uint8_t* const cls = Ptr(menu, kObjClass);
    if (cls != pc) {
        pc = cls;
        po = ObjectPropOffset(cls, g.vmName);
    }
    uint8_t* const vm = po ? Ptr(menu, po) : nullptr;
    uint8_t page = 0xFF;
    if (!vm || !ItemAlive(vm) || !ClassNamed(Ptr(vm, kObjClass), g.vmCls) || !Rd(vm + g.s.pageOff, &page) || page > 1) return -1;
    return page;
}
void Finish(uint8_t* stack)
{
    // P_FINISH of a function with no parameters: Stack.Code += !!Stack.Code (what the game's thunk does first)
    uint8_t* code = Ptr(stack, kFrameCode);
    if (code) {
        ++code;
        memcpy(stack + kFrameCode, &code, 8);
    }
}
// 1 = the game thread, 0 = another thread, -1 = not known yet. The game thread is NpcCreationPacing's when it knows it, else
// the thread of the first identified map-menu call (the Blueprint VM runs on the game thread; Latch). Only an identified call
// may latch, so a first call from another thread (a mod's async loop) cannot turn the key off for the session.
int Thread()
{
    const uint32_t t = GetCurrentThreadId();
    if (!g_testing && NpcPacingOnGameThread()) {
        g_gt.store(t, std::memory_order_relaxed);
        return 1;
    }
    const uint32_t gt = g_gt.load(std::memory_order_relaxed);
    if (!gt) return -1;
    if (gt == t) return 1;
    g_st.notOnGt.fetch_add(1, std::memory_order_relaxed);
    return 0;
}
void Latch()
{
    uint32_t none = 0;
    g_gt.compare_exchange_strong(none, GetCurrentThreadId(), std::memory_order_relaxed);
}
// The game's Trigger with its material swap (of already swapped primitives) and its two CaptureScene calls stubbed: the
// components are placed as in the game, the textures are left as they are
template <class F> void PlaceOnly(F&& trigger)
{
    Stubbed(7, trigger);
    g_st.placeOnly.fetch_add(1, std::memory_order_relaxed);
}
// Inside a placement-only Trigger on this thread (something re-entered Trigger or a read from inside it: no such path is
// known). Such a call runs as in the game with our flag cleared for it (its captures are taken) and changes no state of ours;
// the outer placement-only Trigger then remembers its own skip as usual.
bool Nested()
{
    if (!g.placeFlag) return false;
    const uint32_t me = GetCurrentThreadId();
    return g.placeFlag[0] == me || g.placeFlag[1] == me || g.placeFlag[2] == me;
}
template <class F> void AsGame(F&& call)
{
    Stubbed(0, call);
    g_st.nested.fetch_add(1, std::memory_order_relaxed);
}
// A full Trigger of the game ran on the game thread with the keys off (after a live switch from 1 to 0): it took the
// pictures, so a pair still pending from before the switch is not owed any more (review mapcapbuildrev2 S3-1)
void NoteRanKeysOff(uint8_t* mgr)
{
    if ((g_pending.load(std::memory_order_relaxed) || g_owed.load(std::memory_order_relaxed)) && Thread() == 1 && ResolveNames() && MgrAlive(mgr)) NoteRan();
}
void Skipped(int blk)
{
    g_pending.store(true, std::memory_order_relaxed);
    g.readRunMgr = nullptr;
    if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] capture skipped, components placed (world page, %s): pending", kBlockName[blk]);
}

// MapLocalCaptureStep settles what MapLocalCaptureOnce left out: nothing is left out unless it runs every frame (MapPopupSpread on)
bool StepRuns() { return g.now && g.stepAt && g.now() - g.stepAt < 1000; }

void TrigExec(uint8_t* ctx, uint8_t* stack, void* result)
{
    if (Nested()) {
        AsGame([&] { g.origTrig(ctx, stack, result); });
        return;
    }
    const bool lazy = g_lazy.load(std::memory_order_relaxed) != 0, once = OnceOn(2);
    const bool keys = lazy || g_once.load(std::memory_order_relaxed) || g_inside.load(std::memory_order_relaxed);
    if (!keys) {
        g.origTrig(ctx, stack, result);
        NoteRanKeysOff(ctx);
        return;
    }
    const int th = Thread();
    if (th == 0) {
        g.origTrig(ctx, stack, result);
        return;
    }
    uint8_t* menu = nullptr;
    const int blk = ResolveNames() ? BlockOf(stack, true, &menu) : -1;
    if (th < 0) {
        if (blk < 0) {  // not known to be the game thread and not the map menu's call: untouched
            g.origTrig(ctx, stack, result);
            return;
        }
        Latch();
    }
    const bool mgrOk = ResolveNames() && MgrAlive(ctx);
    if (mgrOk) RememberMgr(ctx);
    if ((lazy || once) && blk >= 0 && mgrOk) {
        const int page = PageOf(menu);
        if (page < 0) {
            g_st.noPage.fetch_add(1, std::memory_order_relaxed);
            if (!g_onceNoPage.exchange(1)) Log("[mapcap] the map menu's page could not be read: its capture runs as before");
        } else if (once && blk == 0 && page != kPageWorld && g.freezeKnown && StepRuns()) {  // MapLocalCaptureOnce: the colour picture now, the depth one later
            const uint64_t water = WaterNow();
            Stubbed(2, [&] { g.origTrig(ctx, stack, result); });
            g_st.passBp.fetch_add(1, std::memory_order_relaxed);
            if (WaterNow() != water) {  // queued water work ran in that capture: the whole pair now (the game's Quit follows)
                g.quitImpl(ctx);
                g.trigImpl(ctx);
                g_st.onceWaterOpen.fetch_add(1, std::memory_order_relaxed);
                g.piecesMgr = nullptr;
                NoteRan();
                if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] activation on the local page: water work ran in the capture, both pictures taken");
                return;
            }
            g_st.onceOwed.fetch_add(1, std::memory_order_relaxed);
            g.piecesMgr = nullptr;
            NoteRan();
            g_owed.store(true, std::memory_order_relaxed);
            g.owedAt = g.frame;
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] activation on the local page: the colour picture taken, the depth picture follows");
            return;
        } else if (!lazy) {  // MapLocalCaptureOnce alone: every other pair as in the game
        } else if (blk != 1 && page == kPageWorld) {
            PlaceOnly([&] { g.origTrig(ctx, stack, result); });
            g_st.skipWorld.fetch_add(1, std::memory_order_relaxed);
            Skipped(blk);
            return;
        } else if (blk == 1 && page != kPageWorld && g.readRunMgr == ctx && g.now && g.now() - g.readRunAt <= kSwitchMs) {
            // the switch to the local page: our pair ran at this switch's Sobel read, no pair since
            g.readRunMgr = nullptr;
            PlaceOnly([&] { g.origTrig(ctx, stack, result); });
            g_st.skipSwitch.fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] switch capture skipped, components placed: our pair ran at the read");
            return;
        }
    }
    if (blk >= 0) g_st.passBp.fetch_add(1, std::memory_order_relaxed);
    else g_st.passOther.fetch_add(1, std::memory_order_relaxed);
    g.origTrig(ctx, stack, result);
    if (blk >= 0) g.piecesMgr = nullptr;
    if (mgrOk) NoteRan();
}
// ---- the map page's set-up pairs (InitializeMapWidget_LocalMap calls the Trigger / Quit impls itself) ----
// Is this InitializeMapWidget_LocalMap call the map page's own (WBP_Modern_MapPage_C.InitializeMap at its one call site)?
uint8_t* InitPageOf(uint8_t* stack)
{
    uint8_t* const obj = Ptr(stack, kFrameObject);
    const uint8_t* const node = Ptr(stack, kFrameNode);
    const uint8_t* const code = Ptr(stack, kFrameCode);
    if (!obj || !node || !code || !ResolveInitNames()) {
        if (!g_testing && g_diag.fetch_add(1) < 8)
            Log("[mapcap] a map page set-up call not identified: frame object %p node %p code %p, names %s", obj, node, code,
                g.initNamesOk ? "found" : "not found");
        return nullptr;
    }
    const uint8_t* const cls = Ptr(obj, kObjClass);
    if (!cls || NameOf(cls) != g.pageCls || NameOf(node) != g.initMap || Ptr(node, kObjOuter) != cls) {
        Diag("a map page set-up call", obj, node, code, g.pageCls, g.initMap);
        return nullptr;
    }
    const uint8_t* const script = Ptr(node, kStructScript);
    int32_t num = 0;
    if (!script || !Rd(node + kStructScript + 8, &num) || num != kInitScript || code != script + kInitAt) {
        if (!g_onceInitUnknown.exchange(1))
            Log("[mapcap] a map page set-up call at an unknown place (script %d bytes, +%lld): passed through", num,
                script ? static_cast<long long>(code - script) : -1LL);
        return nullptr;
    }
    uint8_t b0 = 0xFF, b9 = 0, e = 0;
    const uint8_t* fn = nullptr;
    if (!Rd(code, &b0) || !Rd(code - 9, &b9) || !Rd(code - 8, &fn) || !Rd(code + 9, &e) || b0 != kExLocalVariable ||
        b9 != kExFinalFunction || e != kExEndParms || NameOf(fn) != g.initName) {
        if (!g_testing && g_diag.fetch_add(1) < 8)
            Log("[mapcap] a map page set-up call: bytes %02X %02X .. %02X, function name %u (want %u): passed through", b9, b0, e,
                NameOf(fn).index, g.initName.index);
        return nullptr;
    }
    return obj;
}
void InitExecBody(uint8_t* ctx, uint8_t* stack, void* result);
void InitExec(uint8_t* ctx, uint8_t* stack, void* result)
{
    InitExecBody(ctx, stack, result);
}
void InitExecBody(uint8_t* ctx, uint8_t* stack, void* result)
{
    const int th = g_lazy.load(std::memory_order_relaxed) || OnceOn(1) || g_inside.load(std::memory_order_relaxed) ? Thread() : 0;
    if (th == 0) {
        g.origInit(ctx, stack, result);
        return;
    }
    uint8_t* const page = InitPageOf(stack);
    if (th < 0) {
        if (!page) {
            g.origInit(ctx, stack, result);
            return;
        }
        Latch();
    }
    uint8_t* const outer = g.initPage;
    g.initPage = page;
    g.origInit(ctx, stack, result);
    g.initPage = outer;
}
// ---- MapLocalCaptureInsideLater ----
// Is the manager's place an interior, asked the way Trigger asks? 1 yes, 0 no (also the interiors that count as exteriors), -1 cannot tell
int InteriorPlace(const uint8_t* mgr)
{
    uint8_t* const game = Ptr(Ptr(mgr, g.s.placeWorld), g.s.placeGame);
    if (!game || !g.s.placeFn) return -1;
    uint8_t* sub = nullptr;
    __try {
        sub = reinterpret_cast<uint8_t* (*)(uint8_t*)>(g.s.placeFn)(game);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    uint8_t* const level = Ptr(sub, g.s.placeLevel);
    uint8_t ext = 0;
    return level && Rd(level + g.s.placeByte, &ext) ? (ext ? 0 : 1) : -1;
}
// What the interior's pictures may draw (both components' ShowOnlyComponents): 1 = no water in it, 0 = water, -1 = the list cannot be
// read or is another kind of list. Water is a class chain with one of the water plugin's component classes, or an owner that is a water body
int ListWithoutWater(const uint8_t* mgr, int* count, int* other)
{
    static constexpr const wchar_t* kWater[] = {L"WaterBodyComponent", L"WaterMeshComponent", L"WaterBodyMeshComponent", L"WaterBodyInfoMeshComponent",
                                                L"WaterBodyStaticMeshComponent", L"WaterBody", L"WaterZone"};
    constexpr int kWaterN = static_cast<int>(sizeof kWater / sizeof kWater[0]);
    NameId water[kWaterN];
    for (int i = 0; i < kWaterN; ++i) water[i] = Lookup(kWater[i]);
    const NameId mesh = Lookup(L"StaticMeshComponent");
    *count = *other = 0;
    for (const size_t at : {kMgrDepth, kMgrBase}) {
        const uint8_t* const comp = Ptr(mgr, at);
        const uint8_t* const cls = Ptr(comp, kObjClass);
        if (!cls) return -1;
        if (cls != g.listCls) {
            g.listComps = PropOffset(cls, Lookup(L"ShowOnlyComponents"));
            g.listActors = PropOffset(cls, Lookup(L"ShowOnlyActors"));
            g.listMode = PropOffset(cls, Lookup(L"PrimitiveRenderMode"));
            g.listCls = cls;
        }
        int32_t n = -1, actors = -1;
        const uint8_t* const list = Ptr(comp, g.listComps);
        if (!g.listComps || !g.listActors || !g.listMode || !Rd(comp + g.listComps + 8, &n) || !Rd(comp + g.listActors + 8, &actors) || actors != 0 || n <= 0 ||
            n > 65536 || !list)
            return -1;
        const uint8_t *lastCls = nullptr, *lastOwner = nullptr;  // (nearly all have the same classes)
        bool isMesh = true;
        for (int32_t i = 0; i < n; ++i) {
            int32_t w[2] = {};
            if (!Rd(list + static_cast<size_t>(i) * 8, &w)) return -1;
            const uint8_t* const p = g.weak(w[0], w[1]);
            const uint8_t* const pc = Ptr(p, kObjClass);
            if (!pc) continue;  // gone: the game draws nothing for it
            if (at == kMgrDepth) ++*count;
            const uint8_t* const owner = Ptr(Ptr(p, kObjOuter), kObjClass);
            for (int k = 0; k < kWaterN; ++k)
                if (water[k].valid() && ((pc != lastCls && ClassNamed(pc, water[k])) || (owner != lastOwner && ClassNamed(owner, water[k])))) return 0;
            if (pc != lastCls) isMesh = ClassNamed(pc, mesh) != nullptr;
            if (at == kMgrDepth && !isMesh) ++*other;
            lastCls = pc, lastOwner = owner;
        }
    }
    return 1;
}
// Is the menu being made by the map key's opening right now (its "show" call on this thread's stack)? About 95 frames, some 50 us
bool OpeningByKey()
{
    if (!g.s.openRet) return false;
    bool hit = false;
    __try {
        CONTEXT c;
        RtlCaptureContext(&c);
        for (int i = 0, bare = 0; i < kOpenDepth && c.Rip && !hit; ++i) {
            DWORD64 image = 0;
            if (PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &image, nullptr)) {
                bare = 0;
                void* handler = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, fe, &c, &handler, &frame, nullptr);
            } else {
                if (++bare > 2) break;  // a stub without unwind data: the return address at [rsp], twice at most
                c.Rip = *reinterpret_cast<const DWORD64*>(c.Rsp);
                c.Rsp += 8;
            }
            hit = reinterpret_cast<const uint8_t*>(c.Rip) == g.s.openRet;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return hit;
}
bool ModeIs(const uint8_t* mgr, uint8_t want)
{
    uint8_t a = 0xFF, b = 0xFF;
    return g.listMode && Rd(Ptr(mgr, kMgrDepth) + g.listMode, &a) && Rd(Ptr(mgr, kMgrBase) + g.listMode, &b) && a == want && b == want;
}
void InsideOff(const char* why)
{
    g.insideOff = true;
    if (!g_testing) Log("[mapcap] MapLocalCaptureInsideLater off for this session: %s; the map's pictures are taken as in the game", why);
}
// A set-up pair of an open on the local page in an interior: the game's Trigger without its material swap and its two captures (the
// components are placed as in the game), the pair is taken at this frame's end. false = not this one: as in the game
bool MovePair(uint8_t* mgr)
{
    uint64_t n = 0;
    if (g.insideOff || !g.inRun || !g.now || !g.edgeAt || g.now() - g.edgeAt > 1000) return false;
    if (!g.moved) {  // the second pair of the same frame: the same place
        if (!g.water || !g.water(&n)) {
            if (!g_testing && !g_onceNoWater.exchange(1)) Log("[mapcap] MapLocalCaptureInsideLater does nothing in this session: water updates cannot be told without WaterInfoSkip's step");
            return false;
        }
        const int in = InteriorPlace(mgr);
        if (in <= 0) {
            if (in < 0) g_st.insideStock.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (!g.opening || !g.opening()) {  // a tab inside an open menu: its page is in view already and draws its outlines only once
            g_st.insideTab.fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior, the set-up pair as in the game: the map page was not made by the map key's opening (a tab?)");
            return false;
        }
        int count = 0, other = 0;
        const int dry = ListWithoutWater(mgr, &count, &other);
        if (dry != 1) {
            (dry ? g_st.insideStock : g_st.insideWater).fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior, the set-up pair as in the game: %s", dry ? "the list of what the picture draws was not readable" : "water is in the picture");
            return false;
        }
        if (!ReadPieces(mgr)) {
            g_st.insideStock.fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior, the set-up pair as in the game: the map pieces were not readable");
            return false;
        }
        if (other) g_st.insideOther.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior set-up: both pairs' material swap and captures left out, one pair at the frame's end (%d meshes in the picture, %d of other kinds, %d not drawn in the world yet)", count, other, g.bare);
    } else if (mgr != g.movedMgr) {
        return false;  // another manager in the same frame (not seen): its own pair; NoteRan then settles the first
    }
    Stubbed(15, [&] { g.trigImpl(mgr); });
    uint8_t on = 0;
    if (!Rd(mgr + kMgrOn, &on) || !on) {  // Trigger went back at its own first checks (no pawn): nothing was placed; the game's own call does the same
        g_st.insideNull.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior, the set-up pair as in the game: the game has no place for the cameras at this moment");
        return false;
    }
    if (!ModeIs(mgr, 2)) {  // the game did not take the interior's way after all
        g.quitImpl(mgr);
        InsideOff("the game took the place for an exterior");
        return false;
    }
    if (!g.moved) g.movedRead = false, g.movedPage = g.initPage, g.movedPart = nullptr, g_redraw.store(0, std::memory_order_relaxed);
    g.moved = true;
    g.movedMgr = mgr;
    g_pending.store(true, std::memory_order_relaxed);
    g.readRunMgr = nullptr;
    g_st.inside.fetch_add(1, std::memory_order_relaxed);
    return true;
}
// Is this read the map page's own outline pass (WBP_Modern_MapPage_C.MapPart, 450 bytes, the stock script)?
bool OwnOutlines(int i, const uint8_t* stack)
{
    const uint8_t* const node = i == 0 ? Ptr(stack, kFrameNode) : nullptr;
    const uint8_t* const cls = Ptr(Ptr(stack, kFrameObject), kObjClass);
    int32_t num = 0;
    return node && cls && ResolveInitNames() && NameOf(cls) == g.pageCls && NameOf(node) == Lookup(L"MapPart") && Ptr(node, kObjOuter) == cls &&
           Rd(node + kStructScript + 8, &num) && num == kMapPartScript;
}
// The patched Trigger call inside InitializeMapWidget_LocalMap (the game's code passes the manager it validated; its Quit
// call right after runs as in the game)
void InitTrig(uint8_t* mgr)
{
    if (Nested()) {
        AsGame([&] { g.trigImpl(mgr); });
        return;
    }
    const bool keys = g_lazy.load(std::memory_order_relaxed) || g_once.load(std::memory_order_relaxed) || g_inside.load(std::memory_order_relaxed);
    if (!keys) {
        g.trigImpl(mgr);
        NoteRanKeysOff(mgr);
        return;
    }
    if (Thread() != 1) {
        g.trigImpl(mgr);
        return;
    }
    const bool mgrOk = ResolveNames() && MgrAlive(mgr);
    if (mgrOk) RememberMgr(mgr);
    if (g.initPage && mgrOk) {
        const int page = PageOf(g.initPage, true);
        if (page >= 0 && page != kPageWorld && g_inside.load(std::memory_order_relaxed) && MovePair(mgr)) return;
        if (page >= 0 && page != kPageWorld && OnceOn(1) && !g.setupSkipped && !g.setupDone && g.inRun) {
            // MapLocalCaptureOnce: the first of the two set-up pairs: without its two captures. Its material swap stays: it is what asks
            // for the shaders of materials not used before, which the second pair then may find ready (review maplocalrev2 S2-1)
            Stubbed(6, [&] { g.trigImpl(mgr); });
            g_pending.store(true, std::memory_order_relaxed);
            g.readRunMgr = nullptr;
            g.setupSkipped = true;
            g_st.onceSetup.fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] local page set-up: the first pair's captures left out (the second one follows)");
            return;
        }
        if (page == kPageWorld && g_lazy.load(std::memory_order_relaxed)) {
            PlaceOnly([&] { g.trigImpl(mgr); });
            g_st.skipInitWorld.fetch_add(1, std::memory_order_relaxed);
            Skipped(3);
            return;
        }
        if (page < 0) {
            g_st.noPage.fetch_add(1, std::memory_order_relaxed);
            if (!g_onceNoPage.exchange(1)) Log("[mapcap] the map menu's page could not be read: its capture runs as before");
        }
    }
    g.piecesMgr = nullptr;  // a set-up pair as in the game: nothing of ours is counted
    (g.initPage ? g_st.passInit : g_st.passInitOther).fetch_add(1, std::memory_order_relaxed);
    const bool single = mgrOk && g.initPage && g.setupSkipped;
    const uint64_t water = single ? WaterNow() : 0;
    g.trigImpl(mgr);
    if (single && WaterNow() != water) {  // queued water work ran in this pair's captures: the second pair after all (the game's Quit follows)
        g.quitImpl(mgr);
        g.trigImpl(mgr);
        g_st.onceWaterSetup.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] local page set-up: water work ran in the capture, two pairs taken");
    }
    if (mgrOk) NoteRan();
    if (g.initPage) g.setupSkipped = false, g.setupDone = true;
}
void BeforeRead(int i, const uint8_t* stack)
{
    if (Nested() || Thread() != 1 || !ResolveNames()) return;  // nested: the pair stays owed (its captures would be stubbed)
    g_st.readsSeen.fetch_add(1, std::memory_order_relaxed);
    const bool owed = g_owed.load(std::memory_order_relaxed);
    if (g_redraw.load(std::memory_order_relaxed) && !g.moved && OwnOutlines(i, stack)) g_redraw.store(0, std::memory_order_relaxed);  // drawn again, from the pair at the frame's end
    if (!g_pending.load(std::memory_order_relaxed) && !owed) return;
    if (g.moved && OwnOutlines(i, stack)) {
        // the menu is only just opening: its fade starts at 0 in this frame, and the page draws the outlines again in the next one
        if (!g.movedRead) g_st.insideEarly.fetch_add(1, std::memory_order_relaxed);
        g.movedRead = true;
        g.movedPart = Ptr(stack, kFrameNode);
        return;
    }
    const bool moved = g.moved;  // someone else's read before the frame's end: the pair right here
    uint8_t* const mgr = CurrentMgr();
    if (!mgr) {
        g_st.noMgr.fetch_add(1, std::memory_order_relaxed);
        if (!g_onceNoMgr.exchange(1)) Log("[mapcap] the local map manager was not found at a local-page read: the page draws as before");
        return;
    }
    if (!g_pending.load(std::memory_order_relaxed)) {  // MapLocalCaptureOnce: only the activation pair's depth picture is owed
        if (!RunOwedDepth(mgr)) return;
        g_st.onceRead.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] the depth picture taken at a texture read (%s)", kReadNames[i]);
        return;
    }
    const int again = g.again;
    const uint64_t pairT0 = NpcPacingNowUs();
    RunPair(mgr);
    const uint64_t pairUs = NpcPacingNowUs() - pairT0;
    if (!moved && again && g.piecesMgr == mgr) {
        g_st.insideAgain.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior set-up: the pair taken again before the outline pass (%.2f ms)", pairUs / 1000.0);
        return;
    }
    if (moved) {
        if (g.movedRead) g.movedRead = false, g_redraw.store(kRedrawFrames, std::memory_order_relaxed);  // the outlines were drawn before it
        g_st.insideRead.fetch_add(1, std::memory_order_relaxed);
        if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior set-up: the pair taken at a texture read (%s)", kReadNames[i]);
        return;
    }
    g.readRunMgr = mgr;
    g.readRunAt = g.now ? g.now() : 0;
    g_st.ranLazy.fetch_add(1, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] pair run at a texture read (%s): pending", kReadNames[i]);
}
template <int I> void ReadExec(uint8_t* ctx, uint8_t* stack, void* result)
{
    // also after a live switch to 0 while a pair is pending (pending is only ever set while the key was on)
    if (g_lazy.load(std::memory_order_relaxed) || g_pending.load(std::memory_order_relaxed) || g_owed.load(std::memory_order_relaxed) ||
        g_redraw.load(std::memory_order_relaxed))
        BeforeRead(I, stack);
    g.origRead[I](ctx, stack, result);
}
constexpr ExecFn kReadHook[kReads] = {&ReadExec<0>, &ReadExec<1>, &ReadExec<2>, &ReadExec<3>, &ReadExec<4>};

constexpr uint64_t kOwedMin = 4;           // frames after the activation: those are the busy ones (findings maplocal2)
constexpr double kOwedCalmMs = 18;    // the last frame's busy time that leaves room for one picture (game thread ~1 ms, render thread ~7, GPU ~5-6)

uint64_t NowMs() { return GetTickCount64(); }
void* GamePc() { return NpcPacingPlayerController(); }

// ---- discovery ----
bool IdentifierAt(const GameModule& game, const char* s)
{
    if (!s || !game.rdata.Contains(reinterpret_cast<const uint8_t*>(s))) return false;
    int n = 0;
    for (; n < 100 && game.rdata.Contains(reinterpret_cast<const uint8_t*>(s + n)) && s[n]; ++n) {
        const char c = s[n];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return n > 0 && n < 100 && !s[n];
}
// A table entry's code pointer: the game's thunk, or (live, once another fix wrapped it, e.g. MapPopupSpread's notification
// stub) executable memory outside the exe
bool CodeOk(const GameModule& game, const uint8_t* code, bool allowForeign)
{
    if (!code) return false;
    if (game.text.Contains(code)) return !MatchesAt(code, ParsePattern(kConstructPro));
    if (!allowForeign || (code >= game.base && code < game.base + game.sizeOfImage)) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(code, &mbi, sizeof mbi) == sizeof mbi && mbi.State == MEM_COMMIT &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE));
}
const uint8_t* UniqueString(const GameModule& game, const char* text)
{
    // "\0text\0" in .rdata, exactly once
    std::string pat(1, '\0');
    pat += text;
    pat += '\0';
    const std::string_view all(reinterpret_cast<const char*>(game.rdata.begin), static_cast<size_t>(game.rdata.end - game.rdata.begin));
    const size_t at = all.find(pat);
    if (at == std::string_view::npos || all.find(pat, at + 1) != std::string_view::npos) return nullptr;
    return game.rdata.begin + at + 1;
}
// The start of the native table whose first entry is `first` (the only table starting with that name), or null
uint8_t* FindTable(const GameModule& game, const char* first, bool allowForeign)
{
    const uint8_t* const str = UniqueString(game, first);
    if (!str) return nullptr;
    uint8_t* start = nullptr;
    int tables = 0;
    for (const Section* sec : {&game.rdata, &game.data})
        for (uint8_t* q = sec->begin; q + 16 <= sec->end; q += 8) {
            if (*reinterpret_cast<const uint8_t* const*>(q) != str) continue;
            if (!CodeOk(game, *reinterpret_cast<uint8_t* const*>(q + 8), allowForeign)) continue;
            start = q;
            ++tables;
        }
    return tables == 1 && game.rdata.Contains(start) ? start : nullptr;
}
// The code-pointer slot of `name` in the table at `start` (in it once), or null
void** FindEntry(const GameModule& game, uint8_t* start, const char* name, bool allowForeign)
{
    if (!start) return nullptr;
    void** slot = nullptr;
    int hits = 0;
    for (int i = 0; i < 256 && game.rdata.Contains(start + i * 16 + 16); ++i) {
        const char* const n = *reinterpret_cast<const char* const*>(start + i * 16);
        uint8_t* const code = *reinterpret_cast<uint8_t* const*>(start + i * 16 + 8);
        if (!IdentifierAt(game, n) || !CodeOk(game, code, allowForeign)) break;
        if (strcmp(n, name) == 0) {
            slot = reinterpret_cast<void**>(start + i * 16 + 8);
            ++hits;
        }
    }
    return hits == 1 ? slot : nullptr;
}
void AbsJmp(uint8_t* p, const void* target)
{
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; the 8-byte target follows
    memcpy(p, jmp, 6);
    memcpy(p + 6, &target, 8);
}
// Points the call rel32 at `call` (E8 xx xx xx xx) to `to`
bool PatchCall(uint8_t* call, const uint8_t* to)
{
    const int64_t rel = to - (call + 5);
    if (call[0] != 0xE8 || rel != static_cast<int32_t>(rel)) return false;
    const int32_t r = static_cast<int32_t>(rel);
    return WriteCode(call + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&r), 4));
}
uint8_t* ThunkImpl(const GameModule& game, void** slot)
{
    uint8_t* const thunk = slot ? static_cast<uint8_t*>(*slot) : nullptr;
    if (!thunk || !game.text.Contains(thunk) || !MatchesAt(thunk, ParsePattern(kThunk))) return nullptr;
    uint8_t* const impl = RipTarget(thunk + kThunkJmp, 1, 5);
    return game.text.Contains(impl) ? impl : nullptr;
}
// The one match of `pat` in [fn, fn + len), or null (none or more than one)
uint8_t* OneIn(const GameModule& game, uint8_t* fn, size_t len, const char* pat)
{
    const auto bytes = ParsePattern(pat);
    uint8_t* hit = nullptr;
    for (size_t k = 0; k + bytes.size() <= len; ++k) {
        if (!game.text.Contains(fn + k + bytes.size() - 1)) break;
        if (!MatchesAt(fn + k, bytes)) continue;
        if (hit) return nullptr;
        hit = fn + k;
    }
    return hit;
}
// A stub for one of Trigger's calls: while *flag holds this thread's id, return at once (the swap: only for a primitive whose
// "swapped" byte is set), else jump to the game's function. r11 / rax are free at a call (volatile, not arguments).
// The swap's stub also returns while flag[3] holds this thread's id (MapLocalCaptureInsideLater: no swap at all).
size_t BuildStub(uint8_t* p, const volatile uint32_t* flag, const void* orig, bool swap)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) {
        for (uint8_t x : b) p[n++] = x;
    };
    put({0x49, 0xBB});  // mov r11, imm64 (the flag)
    memcpy(p + n, &flag, 8);
    n += 8;
    put({0x65, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00});  // mov eax, gs:[0x48] (TEB ClientId.UniqueThread)
    if (swap) put({0x41, 0x3B, 0x43, 0x0C, 0x75, 0x01, 0xC3});  // cmp eax, [r11+12]; jne +1; ret
    put({0x41, 0x3B, 0x03});                                // cmp eax, [r11]
    if (swap) {
        put({0x75, 0x0A});                                         // jne -> the game's function
        put({0x80, 0xB9, kSwappedAt, 0x00, 0x00, 0x00, 0x00});     // cmp byte [rcx+0xD9], 0
        put({0x74, 0x01});                                         // je -> the game's function (never swapped: swap as stock)
    } else {
        put({0x75, 0x01});  // jne -> the game's function
    }
    put({0xC3});  // ret
    AbsJmp(p + n, orig);
    return n + 14;
}

// ---- MapLocalShadersAhead after the fade-in: the direct ask (firstbuild2 2026-12-17; S-051; review3 S1-1/S1-2/S2-1/S2-2/S2-3) ----
// No world component's material is changed (the first after-fade design swapped and restored them, which remade every asked piece's
// scene proxy in visible frames: review3 S1-1). For each piece of a map entry this asks what the entry's swap would make the piece ask
// for, directly: the piece's own SetupPrecachePSOParams and CollectPSOPrecacheData (its virtual slots, read in UE 5.3's
// UPrimitiveComponent::PrecachePSOs, PrimitiveComponent.cpp:4515-4535: the same params, vertex factories and priority the swap's
// SetMaterial -> PrecachePSOs would collect; they do not depend on the materials for a piece drawn without Nanite), each collected
// element's material replaced by the one the swap sets on its slot, and the material's own PrecachePSOs (virtual) called with them.
// The pipeline-state requests land in the same FMaterialPSORequestManager as the swap's; nothing else happens: no SetMaterial, no
// MarkRenderStateDirty, no FMarkRenderStateDirtyTask (so no proxy remade, now or when the compile ends), no physics / streamer / saved-
// list / "swapped" byte change. The returned graph events are released at once (as PrecachePSOs's own array going out of scope does
// when no recreate task is wanted), the request ids freed. Only requests the map's opening would make are asked (never one it would
// not make); some it would make are left to the opening:
//  - the entry's first way only (the game's +0xB8 byte set: the map's own material on every slot, as the swap's loop exe+0x483FAD0);
//    the second way (per-slot rules that may make a dynamic material instance) is left to the opening (counted);
//  - a piece whose class's SetMaterial has UE's shape (UMeshComponent::SetMaterial: PrecachePSOs right before MarkRenderStateDirty;
//    decided per class, review4 S3-4) and whose PrecachePSOs is UE's (UPrimitiveComponent::PrecachePSOs), and every collected vertex
//    factory is FLocalVertexFactory;
//  - not a piece with Nanite data (review4 S3-1): UStaticMeshComponent::CollectPSOPrecacheData picks Nanite's vertex factory when
//    ShouldCreateNaniteProxy() passes, and that audits the component's materials (UE 5.3 StaticMeshRender.cpp:2534-2572): a piece with
//    Nanite data whose world material fails the audit is collected with FLocalVertexFactory now but would get Nanite's with the map's
//    material. So a piece whose class's CollectPSOPrecacheData calls ShouldCreateNaniteProxy (directly or through one wrapper), that
//    does not opt out of Nanite (the flags it tests first) and whose HasValidNaniteData() is true is left to the opening (counted);
//  - a collected element whose material is the world material of one or more slots gets the map's material; an element matching no
//    slot (an overlay material, a slot's default material) is left as the world asked it (its request is the world's own); a piece
//    with two elements of the same material is left; the last element is left as the world's when it may be the overlay (review4
//    S3-3: UE appends the overlay last, with element 0's vertex factories and element 0's params without bCastShadow, so an overlay
//    equal to the material of a slot without a section would otherwise be asked with the map's material, a request the opening never
//    makes): its vertex factories equal element 0's and its params are element 0's without bCastShadow, or equal to them when element
//    0's have no bCastShadow;
//  - the vertex factory list's second field (FPSOPrecacheVertexFactoryData::CustomDefaultVertexDeclaration) is a raw pointer in UE 5.3
//    (PSOPrecache.h:143, the declaration cache owns it), and stock PrecachePSOs's own clean-up frees only the lists' blocks (exe+0x3040563
//    .. +0x304059F): the same clean-up here releases what stock releases (review4 S3-2: no reference to give back);
//  - only when UE's own gate in PrecachePSOs passes (FApp::CanEverRender's two bytes, the command-line byte, IsComponentPSOPrecaching-
//    Enabled), read from that function's code.
// Every piece and the map's material are checked alive (GUObjectArray) before use (review3 S2-3).
using DaNumFn = int32_t (*)(uint8_t* comp);
using DaGetFn = uint8_t* (*)(uint8_t* comp, int32_t slot);
using DaSetupFn = void (*)(uint8_t* comp, void* params);
using DaCollectFn = void (*)(uint8_t* comp, const void* params, void* list);
using DaMatPreFn = void* (*)(uint8_t* mat, void* ret, const void* vfs, const void* params, uint8_t prio, void* ids);
using DaGateFn = bool (*)();
using DaFreeFn = void (*)(void* p);
using DaRecycleFn = void (*)(void* ev);
// the swap's own loop (exe+0x483FAD0 = swap + 0x90) and its SetMaterial call (exe+0x483FB6B = swap + 0x12B)
constexpr char kDaSwapLoop[] =
    "41 80 BE ?? ?? ?? ?? 00 49 8B 9E ?? ?? ?? ?? 48 8B 1C 18 0F 84 ?? ?? ?? ?? 48 8B 03 48 8B CB FF 90 ?? ?? ?? ?? 44 8B E0 41 8B FF "
    "85 C0 0F 8E ?? ?? ?? ?? 48 8B 0B 8B D7 4C 89 7D B8 48 C7 45 C4 00 00 00 00 89 7D C0 4C 8B 81 ?? ?? ?? ??";
constexpr size_t kDaSwapLoopAt = 0x90, kDaSwapSetAt = 0x12B;
constexpr char kDaSwapSet[] = "48 8B CB 4D 8B 86 ?? ?? ?? ?? 48 8B 03 4D 8B 80 ?? ?? ?? ?? FF 90 ?? ?? ?? ??";
// UMeshComponent::SetMaterial (exe+0x3045AB0): the PrecachePSOs call right before MarkRenderStateDirty
constexpr char kDaSetPre[] = "48 8B 03 FF 90 ?? ?? ?? ?? 48 8B CB E8";
// UPrimitiveComponent::PrecachePSOs (exe+0x3040200)
constexpr char kDaPreGate[] = "80 3D ?? ?? ?? ?? 00 74 0D 80 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 0F 85 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 0F 84";
constexpr char kDaPreRelease[] = "F0 0F C1 41 ?? 83 F8 01 75 05 E8";
constexpr char kDaPreSetup[] = "C7 44 24 ?? ?? ?? ?? ?? FF 90 ?? ?? ?? ??";
constexpr char kDaPreCollect[] = "C7 45 ?? ?? 00 00 00 FF 90 ?? ?? ?? ??";
constexpr char kDaPreStride[] = "48 8D 0C C0 48 8D 04 CE";
constexpr char kDaPreCall[] = "48 8B 4E ?? 4C 8D 4E ?? 4C 8D 46 ?? 4C 89 7C 24 28 48 8D 55 ?? 48 8B 01 4C 8B 90 ?? ?? ?? ?? 0F B6 06 88 44 24 20 41 FF D2 48 63 58";
constexpr char kDaPreFree[] = "48 83 C3 ?? 0F 1F 00 48 8B 0B 48 85 C9 74 05 E8 ?? ?? ?? ?? 48 83 C3";
// UStaticMeshComponent::ShouldCreateNaniteProxy (exe+0x378C470; review4 S3-1): its first test (bDisallowNanite | bForceDisableNanite,
// exe+0x378C492) and its HasValidNaniteData() call (exe+0x378C4DF, slot +0xA60). One match in the game's code.
constexpr char kDaNanTest[] = "F6 81 ?? ?? ?? ?? 06 48 8B FA 48 8B F1 0F 85 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B CE E8";
constexpr char kDaNanValid[] = "48 8B 06 48 8B CE FF 90 ?? ?? ?? ?? 84 C0 0F 84";
// The nanite ask (S-051 2026-12-17): ShouldCreateNaniteProxy's own steps after that test, read from its code: exe+0x378C4A5 (GetScene,
// the scene's shader platform or GMaxRHIShaderPlatform, UseNanite(platform, true, true)) and exe+0x378C51B (Nanite::AuditMaterials
// exe+0x35BBD20, the component's cached world +0xB0 or GetWorld, Nanite::IsMaskingAllowed(world, bForceNaniteForMasked)); and from
// AuditMaterials's per-slot steps (UE 5.3 NaniteResources.cpp:2226-2330): GetMaterialSlotNames / GetMaterialIndex, the audit's material
// (UStaticMeshComponent::GetMaterial(index, true) exe+0x30BDC10: GEnableNaniteMaterialOverrides, GetNaniteOverride), the material's
// GetMaterial_Concurrent and GetBlendMode, IsOpaqueOrMaskedBlendMode, the base material's GetShadingModels (MSM_SingleLayerWater's bit),
// CheckMaterialUsage_Concurrent(MATUSAGE_Nanite), bIsSky, and BLEND_Masked's test.
constexpr char kDaNanPre[] = "E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B CE E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? EB ?? 0F B7 05 ?? ?? ?? ?? 41 B0 01 0F B7 C8 "
                             "41 0F B6 D0 E8 ?? ?? ?? ?? 84 C0 0F 84";
constexpr size_t kDaNanPreAt = 0x13;  // from the first test
constexpr char kDaNanAudit[] = "C7 45 ?? 04 00 00 00 E8 ?? ?? ?? ?? 44 0F B6 B6 ?? ?? ?? ?? 48 8B 86 ?? ?? ?? ?? 41 80 E6 01 48 85 C0 75 08 48 8B CE E8 "
                               "?? ?? ?? ?? 41 0F B6 D6 48 8B C8 E8 ?? ?? ?? ?? 0F B6 55";
constexpr char kDaAudNames[] = "49 8B 04 24 48 8D 54 24 ?? 49 8B CC FF 90 ?? ?? ?? ?? 4C 8B 7C 24";
constexpr char kDaAudIndex[] = "49 8B 04 24 49 8B 17 FF 90 ?? ?? ?? ?? 8B D0 89 44 DF ?? 49 8B CC E8";
constexpr char kDaAudBase[] = "48 8B 01 F3 0F 7F 44 24 ?? FF 90 ?? ?? ?? ?? 48 8B 0C DF 4C 8B E8 48 8B 11 FF 92 ?? ?? ?? ??";
constexpr char kDaAudOpaque[] = "8B CE C0 E0 06 08 44 DF 14 E8 ?? ?? ?? ?? 33 C9";
constexpr char kDaAudShade[] = "49 8B 45 00 FF 90 ?? ?? ?? ?? BA ?? 00 00 00 0F B7 08 66 C1 E9 ?? F6 D1";
constexpr char kDaAudUsage[] = "49 8B CD 49 8B 45 00 FF 90 ?? ?? ?? ?? 33 C9 84 C0 B8 04 00 00 00 0F 44 C8";
constexpr char kDaAudMasked[] = "83 FE 01 75 ?? 0C 02";  // BlendMode == BLEND_Masked (1): bHasMasked
constexpr char kDaAudSky[] = "41 F6 85 ?? ?? ?? ?? ?? 74 ?? 0C 04";
constexpr char kDaAudOver[] = "E8 ?? ?? ?? ?? 84 C0 74 ?? 83 3D ?? ?? ?? ?? 00 74 ?? 48 8B 03 48 8D 54 24 ?? 0F 57 C0 48 8B CB F3 0F 7F 44 24 ?? "
                              "FF 90 ?? ?? ?? ??";
using DaSceneFn = void* (*)(uint8_t* comp);
using DaPlatFn = uint16_t (*)(void* scene);
using DaUseNaniteFn = bool (*)(uint32_t platform, bool atomics, bool projectSetting);
using DaWorldFn = void* (*)(uint8_t* comp);
using DaMaskFn = bool (*)(void* world, bool forceForMasked);
using DaNamesFn = void* (*)(uint8_t* comp, void* out);
using DaIndexFn = int32_t (*)(uint8_t* comp, uint64_t name);
using DaMatGuardFn = uint8_t* (*)(uint8_t* mat, void* guard);
using DaBlendFn = int32_t (*)(uint8_t* mat);
using DaShadeFn = const uint16_t* (*)(uint8_t* base, void* out);
using DaUsageFn = bool (*)(uint8_t* base, int32_t usage);
using DaOpaqueFn = bool (*)(int32_t blend);
struct DaAudit {  // the nanite ask: ShouldCreateNaniteProxy's steps for the map's material (read at install; ok = all read)
    bool ok = false;
    DaSceneFn getScene = nullptr;
    DaPlatFn scenePlat = nullptr;
    const uint16_t* platWord = nullptr;
    DaUseNaniteFn useNanite = nullptr;
    uint32_t worldOff = 0, namesSlot = 0, indexSlot = 0, concSlot = 0, blendSlot = 0, shadeSlot = 0, usageSlot = 0, overSlot = 0, skyOff = 0;
    DaWorldFn getWorld = nullptr;
    DaMaskFn maskAllowed = nullptr;
    DaOpaqueFn opaqueOrMasked = nullptr;
    const int32_t* enableOverrides = nullptr;
    int32_t usageId = 0;
    uint8_t slwBit = 0, skyMask = 0;
};
// cls 1: reaches ShouldCreateNaniteProxy; its two types and the CollectPSOPrecacheDataImpl it calls; -1: not cached (the cache full: left)
struct DaClass { const void* fn; int cls; const void* nanVf; const void* fbVf; const void* impl; };
using DaMvfCheckFn = bool (*)(int32_t featureLevel);  // FVertexFactoryType::CheckManualVertexFetchSupport
constexpr uint32_t kDaCastShadow = 1u << 10;  // FPSOPrecacheParams::bCastShadow (PSOPrecache.h: 6 + 1 + 1 + 1 + 1 bits before it)
struct DirectAsk {
    int state = 0;  // the piece side: 0 = not read yet, 1 = ready, -1 = off for the session (logged once)
    bool swapOk = false;
    uint32_t wayOff = 0, listOff = 0, numSlot = 0, getSlot = 0, mapObjOff = 0, mapMatOff = 0, setSlot = 0;
    const uint8_t* setFn = nullptr;  // UMeshComponent::SetMaterial
    const uint8_t* preFn = nullptr;  // UPrimitiveComponent::PrecachePSOs
    uint32_t preSlot = 0, setupSlot = 0, collectSlot = 0, matPreSlot = 0, paramsInit = 0, inlineN = 0, stride = 0, matOff = 0, vfOff = 0,
             paramsOff = 0, vfSec = 0, retNum = 0, refOff = 0;
    DaFreeFn freeFn = nullptr;
    DaRecycleFn recycle = nullptr;
    const uint8_t *g1 = nullptr, *g2 = nullptr, *g3 = nullptr;
    DaGateFn gate = nullptr;
    const void* localVf[4] = {};  // vertex factory types found to be FLocalVertexFactory (by name) / found to be other
    const void* otherVf[8] = {};
    // review4 S3-4: SetMaterial decided per class: functions found of UE's shape / not
    const uint8_t* okSet[4] = {};
    const uint8_t* badSet[8] = {};
    int badSets = 0;  // distinct SetMaterial functions that did not read (DaReady: off for the session from kDaBadSetsOff)
    // review4 S3-1: ShouldCreateNaniteProxy's first test (its address range), its flags byte and HasValidNaniteData's slot
    const uint8_t* nanTest = nullptr;
    uint32_t nanFlagsOff = 0, nanValidSlot = 0;
    DaClass collectCls[12] = {};  // per CollectPSOPrecacheData: 1 calls ShouldCreateNaniteProxy, 0 not; the nanite ask: its two types
    DaAudit au;                   // the nanite ask (2026-12-17)
    // nancover (2026-12-17): FVertexFactoryType's layout and SupportsManualVertexFetch(GMaxRHIFeatureLevel), read from UStaticMeshComponent::
    // CollectPSOPrecacheDataImpl (`mov eax, [type+Flags]; shr eax, 14; test al, 1; je; mov ecx, [GMaxRHIFeatureLevel]; call Check...`).
    // The type has a vtable (virtual destructor): Name lies 0x20 before Flags (Name, ShaderFilename, FName TypeName, FHashedName, Flags);
    // vfNameOff 0 = not read (no type is then recognised by name: left)
    const void* impl = nullptr;
    uint32_t vfNameOff = 0, vfFlagsOff = 0;
    uint8_t mvfShift = 0;
    const int32_t* maxFl = nullptr;
    DaMvfCheckFn mvfCheck = nullptr;
} g_da;
constexpr int kDaBadSetsOff = 4;
struct DirectCounts {
    uint64_t pieces = 0, asks = 0, wayB = 0, otherKind = 0, otherVf = 0, shared = 0, dead = 0, kept = 0, gateOff = 0;
    uint64_t nanite = 0, overlay = 0, entries = 0, objDead = 0;  // review4 S3-1 / S3-3 / S3-5
    // the nanite ask (2026-12-17): pieces asked; of the pieces with Nanite data: asked, with the world's vertex factory / converted to the
    // fallback, left: no audit read or a slot outside the swap's, no type choice read, Nanite's declaration needed, fallback not known
    // to need no declaration
    uint64_t askedPieces = 0, nanAsked = 0, nanSame = 0, nanToFb = 0, nanNoAudit = 0, nanNoPick = 0, nanNeedDecl = 0, nanNoMvf = 0;
    uint64_t reasked = 0;  // review5 S3-3: entries asked again after the list changed
} g_dac;
std::atomic<uint64_t> g_daPieces{0}, g_daAsks{0}, g_daLeft{0};
// self-test: the code read from fakes
const uint8_t* DaNear(const uint8_t* from, size_t len, const char* pat)
{
    const Pattern p = ParsePattern(pat);
    for (size_t k = 0; k + p.size() <= len; ++k)
        if (MatchesAt(from + k, p)) return from + k;
    return nullptr;
}
uint32_t U32(const uint8_t* p) { uint32_t v = 0; memcpy(&v, p, 4); return v; }
// The swap's offsets (install): its first way's flag, the entry's piece list, GetNumMaterials / GetMaterial / SetMaterial slots, the map
// object and its material
bool DaReadSwap(const uint8_t* swap)
{
    const uint8_t* const a = swap + kDaSwapLoopAt;
    const uint8_t* const b = swap + kDaSwapSetAt;
    if (!MatchesAt(a, ParsePattern(kDaSwapLoop)) || !MatchesAt(b, ParsePattern(kDaSwapSet))) return false;
    g_da.wayOff = U32(a + 3), g_da.listOff = U32(a + 0xB), g_da.numSlot = U32(a + 0x21), g_da.getSlot = U32(a + 0x4A);
    g_da.mapObjOff = U32(b + 6), g_da.mapMatOff = U32(b + 0x10), g_da.setSlot = U32(b + 0x16);
    g_da.swapOk = g_da.wayOff < 0x400 && g_da.listOff == kMgrComps && g_da.numSlot < 0x2000 && g_da.getSlot < 0x2000 && g_da.setSlot < 0x2000 &&
                  g_da.mapObjOff < 0x400 && g_da.mapMatOff < 0x1000 && !(g_da.numSlot & 7) && !(g_da.getSlot & 7) && !(g_da.setSlot & 7);
    return g_da.swapOk;
}
// A class's SetMaterial of UE's shape (UMeshComponent::SetMaterial: PrecachePSOs's virtual call right before MarkRenderStateDirty):
// that call's slot, or 0
uint32_t DaSetShape(const uint8_t* setFn, const Section& text)
{
    if (!setFn || !text.Contains(setFn) || !text.Contains(setFn + 0x180)) return 0;
    const uint8_t* const sp = DaNear(setFn, 0x180, kDaSetPre);
    const uint32_t preSlot = sp ? U32(sp + 5) : 0;
    return preSlot && preSlot < 0x2000 && !(preSlot & 7) ? preSlot : 0;
}
// review4 S3-4: a piece's SetMaterial, per class (cached): true = UE's shape calling PrecachePSOs at the slot read
bool DaSetOk(const uint8_t* set, const Section& text)
{
    for (const uint8_t* s : g_da.okSet) if (s && s == set) return true;
    for (const uint8_t* s : g_da.badSet) if (s && s == set) return false;
    const bool ok = DaSetShape(set, text) == g_da.preSlot;
    if (ok) { for (const uint8_t*& s : g_da.okSet) if (!s) { s = set; break; } }
    else {
        for (const uint8_t*& s : g_da.badSet) if (!s) { s = set; break; }
        ++g_da.badSets;
    }
    return ok;
}
// review4 S3-1: ShouldCreateNaniteProxy's first test and HasValidNaniteData's slot (install; one match in the game's code). nullptr = read.
const char* DaReadNanite(const uint8_t* test)
{
    if (!test) return "ShouldCreateNaniteProxy";
    const uint8_t* const hv = DaNear(test, 0x80, kDaNanValid);
    if (!hv) return "ShouldCreateNaniteProxy's HasValidNaniteData call";
    const uint32_t flagsOff = U32(test + 2), slot = U32(hv + 8);
    if (flagsOff < 0x100 || flagsOff >= 0x2000 || slot < 0x100 || slot >= 0x2000 || (slot & 7)) return "ShouldCreateNaniteProxy's layout";
    g_da.nanTest = test, g_da.nanFlagsOff = flagsOff, g_da.nanValidSlot = slot;
    return nullptr;
}
// Does a call in [fn, fn + len) go to ShouldCreateNaniteProxy (its first test lies within 0x40 bytes of the call's target)?
bool DaCallsNanite(const uint8_t* fn, size_t len, const Section& text, int depth)
{
    if (!fn || !text.Contains(fn) || !text.Contains(fn + len + 5)) return false;
    int followed = 0;
    for (size_t k = 0; k + 5 <= len; ++k) {
        if (fn[k] != 0xE8) continue;
        int32_t rel = 0;
        memcpy(&rel, fn + k + 1, 4);
        const uint8_t* const t = fn + k + 5 + rel;
        if (!text.Contains(t)) continue;
        if (t <= g_da.nanTest && g_da.nanTest - t < 0x40) return true;
        if (depth > 0 && k < 0x40 && followed < 4 && (++followed, DaCallsNanite(t, 0x100, text, depth - 1))) return true;
    }
    return false;
}
// The vertex factory type by its name (FVertexFactoryType::Name, g_da.vfNameOff: after the vtable; nancover 2026-12-17: firstbuild2..l6
// read the first field, which is the vtable, so no type ever matched)
bool DaVfIs(const void* type, const wchar_t* want)
{
    const wchar_t* name = nullptr;
    wchar_t buf[36] = {};
    const size_t n = wcslen(want) + 1;
    return type && g_da.vfNameOff && n <= 36 && Rd(static_cast<const uint8_t*>(type) + g_da.vfNameOff, &name) && name && Rd(name, &buf) &&
           wcsncmp(buf, want, n) == 0;
}
// nancover: UStaticMeshComponent::CollectPSOPrecacheDataImpl's SupportsManualVertexFetch(GMaxRHIFeatureLevel) (UE 5.3
// StaticMeshComponent.cpp:1565, VertexFactory.h:385): the type's Flags offset and bit, GMaxRHIFeatureLevel and CheckManualVertexFetchSupport.
// Read once from the first Impl a class's pick leads to; nullptr = read
constexpr char kDaImplMvf[] = "8B ?? ?? C1 E8 ?? A8 01 74 ?? 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0";
const char* DaReadImpl(const uint8_t* impl, const Section& text)
{
    if (!impl || !text.Contains(impl) || !text.Contains(impl + 0x100)) return "CollectPSOPrecacheDataImpl";
    const uint8_t* const m = DaNear(impl, 0x80, kDaImplMvf);
    if (!m || (m[1] & 0xC0) != 0x40) return "CollectPSOPrecacheDataImpl's manual vertex fetch test";  // mov eax, [reg+disp8]
    const uint32_t flagsOff = m[2], shift = m[5];
    const auto* const fl = reinterpret_cast<const int32_t*>(RipTarget(m + 10, 2, 6));
    const auto check = reinterpret_cast<DaMvfCheckFn>(RipTarget(m + 16, 1, 5));
    if (flagsOff < 0x28 || flagsOff > 0x40 || (flagsOff & 7) || shift >= 32 || !text.Contains(reinterpret_cast<const void*>(check)))
        return "CollectPSOPrecacheDataImpl's layout";
    g_da.impl = impl, g_da.vfFlagsOff = flagsOff, g_da.vfNameOff = flagsOff - 0x20, g_da.mvfShift = static_cast<uint8_t>(shift);
    g_da.maxFl = fl, g_da.mvfCheck = check;
    return nullptr;
}
// The type supports manual vertex fetch here: the Impl then builds no declaration (one {type, nullptr} entry per material index)
bool DaSupportsMvf(const void* type)
{
    uint32_t flags = 0;
    int32_t fl = 0;
    if (!type || !g_da.mvfCheck || !Rd(static_cast<const uint8_t*>(type) + g_da.vfFlagsOff, &flags) || !Rd(g_da.maxFl, &fl)) return false;
    return ((flags >> g_da.mvfShift) & 1) && fl >= 0 && fl < 8 && g_da.mvfCheck(fl);
}
// The nanite ask: the class's vertex factory choice (UE 5.3 UStaticMeshComponent::CollectPSOPrecacheData, StaticMeshComponent.cpp:1646;
// exe+0x30B11C7: the ShouldCreateNaniteProxy call, then lea rcx, Nanite::FVertexFactory's type; lea rdx, the fallback's type; cmovne
// rdx, rcx). Both types, or false (another shape: left). A wrapper is followed once when it calls such a function first and then
// makes no other call before its ret (the game's exe+0x27579C0: UStaticMeshComponent's, then each element's priority byte set to 1; the
// vertex factories untouched)
bool DaReadPick(const uint8_t* fn, const Section& text, const void** nan, const void** fb, const void** impl, int depth = 1)
{
    if (!fn || !g_da.nanTest || !text.Contains(fn) || !text.Contains(fn + 0x140)) return false;
    if (depth > 0) {
        for (size_t k = 0; k + 5 <= 0x10; ++k) {
            if (fn[k] != 0xE8) continue;
            const uint8_t* const t = RipTarget(fn + k, 1, 5);
            bool tail = false;
            for (size_t j = k + 5; j < 0x60 && !tail; ++j) {
                if (fn[j] == 0xE8 || fn[j] == 0xE9 || (fn[j] == 0xFF && (fn[j + 1] == 0x15 || fn[j + 1] == 0x90 || fn[j + 1] == 0x92))) break;
                tail = fn[j] == 0xC3 && fn[j + 1] == 0xCC;  // ret, then the padding (a byte scan: a call-like byte stops it: left)
            }
            if (tail && text.Contains(t) && DaReadPick(t, text, nan, fb, impl, 0)) return true;
            break;
        }
    }
    for (size_t k = 0; k + 5 <= 0x100; ++k) {
        if (fn[k] == 0xC3 && fn[k + 1] == 0xCC) return false;  // the function's end (ret, padding): not in this function
        if (fn[k] != 0xE8) continue;
        const uint8_t* const t = RipTarget(fn + k, 1, 5);
        if (!(t <= g_da.nanTest && g_da.nanTest - t < 0x40)) continue;
        const uint8_t* const a = fn + k + 5;
        const uint8_t *lc = nullptr, *ld = nullptr;
        for (size_t j = 0; j + 4 <= 0x30; ++j) {
            if (!lc && a[j] == 0x48 && a[j + 1] == 0x8D && a[j + 2] == 0x0D) lc = a + j, j += 6;
            else if (lc && !ld && a[j] == 0x48 && a[j + 1] == 0x8D && a[j + 2] == 0x15) ld = a + j, j += 6;
            else if (ld && a[j] == 0x48 && a[j + 1] == 0x0F && a[j + 2] == 0x45 && a[j + 3] == 0xD1) {
                *nan = RipTarget(lc, 3, 7), *fb = RipTarget(ld, 3, 7);
                // nancover: the next call within 0x80 bytes is CollectPSOPrecacheDataImpl (both classes pass the chosen type to it)
                *impl = nullptr;
                for (size_t q = j + 4; q + 5 <= 0x80 && !*impl; ++q)
                    if (a[q] == 0xE8) *impl = RipTarget(a + q, 1, 5);
                return true;
            }
        }
        return false;
    }
    return false;
}
// The class's CollectPSOPrecacheData calls ShouldCreateNaniteProxy (cached per function): its entry, nullptr = not; unknown and the cache
// full: cls -1 (review5 S3-1: its pieces are left with no call into them)
const DaClass* DaNaniteClass(const void* collect, const Section& text)
{
    static const DaClass unknown{nullptr, -1, nullptr, nullptr, nullptr};
    for (const auto& c : g_da.collectCls) if (c.fn == collect) return c.cls ? &c : nullptr;
    const bool yes = DaCallsNanite(static_cast<const uint8_t*>(collect), 0x100, text, 1);
    for (auto& c : g_da.collectCls)
        if (!c.fn) {
            c.fn = collect, c.cls = yes ? 1 : 0;
            const void *nan = nullptr, *fb = nullptr, *impl = nullptr;
            if (yes && DaReadPick(static_cast<const uint8_t*>(collect), text, &nan, &fb, &impl)) {
                // nancover: the type layout comes from the first Impl read (the name check needs it); a miss is logged once
                if (!g_da.impl && impl && !g_testing) {
                    static bool said = false;
                    if (const char* const why = DaReadImpl(static_cast<const uint8_t*>(impl), text); why && !said && g_events < 300)
                        said = true, ++g_events, Log("[mapcap] MapLocalShadersAhead: %s not found; pieces with Nanite data are left", why);
                }
                if (DaVfIs(nan, L"Nanite::FVertexFactory") && fb && fb != nan) c.nanVf = nan, c.fbVf = fb, c.impl = impl;
            }
            return yes ? &c : nullptr;
        }
    return &unknown;
}
// The nanite ask: ShouldCreateNaniteProxy's steps read from its code and AuditMaterials's (install; after DaReadNanite). nullptr = read.
const char* DaReadAudit(const Section& text)
{
    g_da.au = DaAudit{};
    const uint8_t* const t = g_da.nanTest;
    if (!t || !text.Contains(t + 0x100)) return "ShouldCreateNaniteProxy";
    const uint8_t* const pre = t + kDaNanPreAt;
    if (!MatchesAt(pre, ParsePattern(kDaNanPre))) return "ShouldCreateNaniteProxy's platform test";
    const uint8_t* const ad = DaNear(t, 0x100, kDaNanAudit);
    if (!ad) return "ShouldCreateNaniteProxy's audit call";
    DaAudit a;
    a.getScene = reinterpret_cast<DaSceneFn>(RipTarget(pre, 1, 5));
    a.scenePlat = reinterpret_cast<DaPlatFn>(RipTarget(pre + 0x15, 1, 5));
    a.platWord = reinterpret_cast<const uint16_t*>(RipTarget(pre + 0x1C, 3, 7));
    a.useNanite = reinterpret_cast<DaUseNaniteFn>(RipTarget(pre + 0x2D, 1, 5));
    const uint8_t* const audit = RipTarget(ad + 7, 1, 5);
    const uint32_t forceOff = U32(ad + 0x10);
    a.worldOff = U32(ad + 0x17);
    a.getWorld = reinterpret_cast<DaWorldFn>(RipTarget(ad + 0x27, 1, 5));
    a.maskAllowed = reinterpret_cast<DaMaskFn>(RipTarget(ad + 0x33, 1, 5));
    if (RipTarget(pre + 0xD, 1, 5) != reinterpret_cast<uint8_t*>(a.getScene) || forceOff != g_da.nanFlagsOff || a.worldOff >= 0x400)
        return "ShouldCreateNaniteProxy's layout";
    if (!text.Contains(audit) || !text.Contains(audit + 0x400)) return "AuditMaterials";
    const uint8_t* const nm = DaNear(audit, 0x100, kDaAudNames);
    const uint8_t* const ix = nm ? DaNear(nm, 0x100, kDaAudIndex) : nullptr;
    const uint8_t* const bs = ix ? DaNear(ix, 0x80, kDaAudBase) : nullptr;
    const uint8_t* const op = bs ? DaNear(bs, 0x100, kDaAudOpaque) : nullptr;
    const uint8_t* const sh = op ? DaNear(op, 0x80, kDaAudShade) : nullptr;
    const uint8_t* const us = sh ? DaNear(sh, 0x80, kDaAudUsage) : nullptr;
    const uint8_t* const mk = us ? DaNear(us, 0x80, kDaAudMasked) : nullptr;
    const uint8_t* const sk = mk ? DaNear(mk, 0x60, kDaAudSky) : nullptr;
    if (!sk) return "AuditMaterials's steps";
    a.namesSlot = U32(nm + 0xE), a.indexSlot = U32(ix + 9), a.concSlot = U32(bs + 0xB), a.blendSlot = U32(bs + 0x1B);
    a.opaqueOrMasked = reinterpret_cast<DaOpaqueFn>(RipTarget(op + 9, 1, 5));
    a.shadeSlot = U32(sh + 6), a.usageId = sh[0xB], a.slwBit = sh[0x15], a.usageSlot = U32(us + 9);
    a.skyOff = U32(sk + 3), a.skyMask = sk[7];
    // the audit's material: GetMaterial(index, true) (mov r8b, 1; jmp)
    const uint8_t* const gm = RipTarget(ix + 0x16, 1, 5);
    if (!text.Contains(gm) || gm[0] != 0x41 || gm[1] != 0xB0 || gm[2] != 0x01 || gm[3] != 0xE9) return "the audit's GetMaterial";
    const uint8_t* const gmBody = RipTarget(gm + 3, 1, 5);
    const uint8_t* const ov = text.Contains(gmBody) ? DaNear(gmBody, 0xC0, kDaAudOver) : nullptr;
    if (!ov || RipTarget(ov, 1, 5) != g_da.nanTest - 0x22) return "the audit's GetMaterial's Nanite override";
    a.enableOverrides = reinterpret_cast<const int32_t*>(RipTarget(ov + 9, 2, 7));  // cmp dword [rip+d], 0 (7 bytes with its imm8)
    a.overSlot = U32(ov + 0x28);
    const uint32_t slots[] = {a.namesSlot, a.indexSlot, a.concSlot, a.blendSlot, a.shadeSlot, a.usageSlot, a.overSlot};
    for (uint32_t v : slots) if (v < 0x100 || v >= 0x2000 || (v & 7)) return "AuditMaterials's layout";
    if (a.usageId <= 0 || a.usageId > 0x40 || a.slwBit >= 16 || !a.skyMask || a.skyOff >= 0x1000) return "AuditMaterials's layout";
    for (const void* f : {reinterpret_cast<const void*>(a.getScene), reinterpret_cast<const void*>(a.scenePlat), reinterpret_cast<const void*>(a.useNanite),
                          reinterpret_cast<const void*>(a.getWorld), reinterpret_cast<const void*>(a.maskAllowed), reinterpret_cast<const void*>(a.opaqueOrMasked)})
        if (!text.Contains(f)) return "ShouldCreateNaniteProxy's calls";
    a.ok = true;
    g_da.au = a;
    return nullptr;
}
// The nanite ask, for a piece with Nanite data (not opted out, HasValidNaniteData() true): would ShouldCreateNaniteProxy pass once the swap
// has set the map's material `mat` on every slot 0..n-1? The engine's own steps (UE 5.3 StaticMeshRender.cpp:2534-2572 and Nanite::
// AuditMaterials), called for the material the audit would read; nothing written. 1 = passes (then *askMat = the material the opening's
// GetMaterial returns: its Nanite override when overrides are on and it has one), 0 = fails (*askMat = mat), -1 = cannot tell (left).
int DaNaniteAfter(uint8_t* p, const uint8_t* const* vt, uint8_t* mat, int32_t n, uint8_t flags, uint8_t** askMat)
{
    *askMat = mat;
    const DaAudit& a = g_da.au;
    if (!a.ok) return -1;
    void* const scene = a.getScene(p);
    uint16_t plat = 0;
    if (scene) plat = a.scenePlat(scene);
    else if (!Rd(a.platWord, &plat)) return -1;
    if (!a.useNanite(plat, true, true)) return 0;
    // the audit's slots: each slot name's index must be one the swap sets (0..n-1), else it reads a material the swap leaves
    struct { uint64_t* data; int32_t num, max; } names = {nullptr, 0, 0};
    reinterpret_cast<DaNamesFn>(vt[a.namesSlot / 8])(p, &names);
    bool inRange = names.num >= 0 && names.num <= 256 && (names.num == 0 || names.data);
    for (int32_t i = 0; inRange && i < names.num; ++i) {
        const int32_t idx = reinterpret_cast<DaIndexFn>(vt[a.indexSlot / 8])(p, names.data[i]);
        inRange = idx >= 0 && idx < n;
    }
    const int32_t slots = names.num;
    if (names.data) g_da.freeFn(names.data);
    if (!inRange) return -1;
    int32_t on = 0;
    if (!Rd(a.enableOverrides, &on)) return -1;
    uint8_t* over = nullptr;
    alignas(16) uint8_t guard[16] = {};
    const uint8_t* const* mvt = nullptr;
    if (!Rd(mat, &mvt) || !mvt) return -1;
    if (on) over = reinterpret_cast<DaMatGuardFn>(mvt[a.overSlot / 8])(mat, guard);
    if (over && !ItemAlive(over)) return -1;
    if (slots > 0) {  // every entry of the audit is this one material
        uint8_t* const am = over ? over : mat;
        const uint8_t* const* avt = nullptr;
        if (!Rd(am, &avt) || !avt) return -1;
        memset(guard, 0, sizeof guard);
        uint8_t* const base = reinterpret_cast<DaMatGuardFn>(avt[a.concSlot / 8])(am, guard);
        const uint8_t* const* bvt = nullptr;
        if (!base || !ItemAlive(base) || !Rd(base, &bvt) || !bvt) return -1;
        const int32_t blend = reinterpret_cast<DaBlendFn>(avt[a.blendSlot / 8])(am);
        alignas(16) uint8_t out[16] = {};
        const uint16_t* const sm = reinterpret_cast<DaShadeFn>(bvt[a.shadeSlot / 8])(base, out);
        uint16_t models = 0;
        uint8_t sky = 0;
        if (!sm || !Rd(sm, &models) || !Rd(base + a.skyOff, &sky)) return -1;
        const bool usage = reinterpret_cast<DaUsageFn>(bvt[a.usageSlot / 8])(base, a.usageId);
        const bool error = !a.opaqueOrMasked(blend) || ((models >> a.slwBit) & 1) || !usage;
        if (error || (sky & a.skyMask)) return 0;
        if (blend == 1) {  // BLEND_Masked: allowed by r.Nanite.AllowMaskedMaterials and the world's settings or the component's force flag
            void* world = nullptr;
            if (!Rd(p + a.worldOff, &world)) return -1;
            if (!world) world = a.getWorld(p);
            if (!a.maskAllowed(world, (flags & 1) != 0)) return 0;
        }
    }
    if (over) *askMat = over;
    return 1;
}
// The piece side, from one piece's SetMaterial (its vtable at the swap's slot) and the PrecachePSOs it calls. nullptr = read.
const char* DaReadPiece(const uint8_t* setFn, const uint8_t* const* vt, const Section& text)
{
    if (!text.Contains(setFn)) return "SetMaterial not in the game's code";
    const uint8_t* const sp = DaNear(setFn, 0x180, kDaSetPre);
    if (!sp) return "SetMaterial's PrecachePSOs call";
    const uint32_t preSlot = U32(sp + 5);
    if (preSlot >= 0x2000 || (preSlot & 7)) return "PrecachePSOs's slot";
    const uint8_t* preFn = nullptr;
    if (!Rd(vt + preSlot / 8, &preFn) || !text.Contains(preFn)) return "PrecachePSOs not in the game's code";
    const uint8_t* const gt = DaNear(preFn, 0x100, kDaPreGate);
    const uint8_t* const rl = gt ? DaNear(gt, 0x140, kDaPreRelease) : nullptr;
    const uint8_t* const su = rl ? DaNear(rl, 0x100, kDaPreSetup) : nullptr;
    const uint8_t* const co = su ? DaNear(su, 0x80, kDaPreCollect) : nullptr;
    const uint8_t* const st = co ? DaNear(co, 0x80, kDaPreStride) : nullptr;
    const uint8_t* const ca = st ? DaNear(st, 0x80, kDaPreCall) : nullptr;
    const uint8_t* const fr = ca ? DaNear(ca, 0x340, kDaPreFree) : nullptr;
    if (!fr) return "PrecachePSOs's shape";
    DirectAsk d = g_da;
    d.setFn = setFn, d.preFn = preFn, d.preSlot = preSlot;
    d.g1 = RipTarget(gt, 2, 7), d.g2 = RipTarget(gt + 9, 2, 7), d.g3 = RipTarget(gt + 0x16, 2, 7);
    d.gate = reinterpret_cast<DaGateFn>(RipTarget(gt + 0x23, 1, 5));
    d.refOff = rl[4], d.recycle = reinterpret_cast<DaRecycleFn>(RipTarget(rl + 10, 1, 5));
    d.paramsInit = U32(su + 4), d.setupSlot = U32(su + 10);
    d.inlineN = co[3], d.collectSlot = U32(co + 9);
    d.stride = 0x48;  // lea rcx,[rax+rax*8]; lea rax,[rsi+rcx*8]
    d.matOff = ca[3], d.paramsOff = ca[7], d.vfOff = ca[11], d.matPreSlot = U32(ca + 27), d.retNum = ca[ParsePattern(kDaPreCall).size()];  // movsxd rbx, [rax+disp8]: the returned array's count
    d.vfSec = fr[3], d.freeFn = reinterpret_cast<DaFreeFn>(RipTarget(fr + 15, 1, 5));
    const uint8_t strideByte = fr[23];
    if (!text.Contains(reinterpret_cast<const void*>(d.gate)) || !text.Contains(reinterpret_cast<const void*>(d.recycle)) ||
        !text.Contains(reinterpret_cast<const void*>(d.freeFn)))
        return "PrecachePSOs's calls";
    if (d.inlineN < 1 || d.inlineN > 4 || strideByte != d.stride || d.matOff != 8 || d.vfOff >= d.paramsOff || d.paramsOff + 4 > d.stride ||
        d.vfSec <= d.vfOff || d.vfSec + 16 > d.paramsOff || d.retNum < 0x10 || d.retNum > 0x48 || d.refOff == 0 || d.refOff > 0x80 ||
        d.setupSlot >= 0x2000 || d.collectSlot >= 0x2000 || d.matPreSlot >= 0x1000 || ((d.setupSlot | d.collectSlot | d.matPreSlot) & 7))
        return "PrecachePSOs's layout";
    d.state = 1;
    for (const uint8_t*& s : d.okSet) if (!s) { s = setFn; break; }
    g_da = d;
    return nullptr;
}
bool DaGateOpen()
{
    uint8_t a = 0, b = 0, c = 0;
    if (!Rd(g_da.g1, &a) || !Rd(g_da.g2, &b) || !Rd(g_da.g3, &c)) return false;
    return (a == 0 || b != 0) && c == 0 && g_da.gate();
}
// FLocalVertexFactory (by its type's name, the first field of FVertexFactoryType), cached per type pointer
bool DaLocalVf(const void* type)
{
    if (!type) return false;
    for (const void* t : g_da.localVf) if (t == type) return true;
    for (const void* t : g_da.otherVf) if (t == type) return false;
    if (!g_da.vfNameOff) return false;  // nancover: the layout not read yet: not cached
    const bool local = DaVfIs(type, L"FLocalVertexFactory");
    if (local) { for (const void*& t : g_da.localVf) if (!t) { t = type; break; } }
    else for (const void*& t : g_da.otherVf) if (!t) { t = type; break; }
    return local;
}
void DaRelease(uint8_t* ret)
{
    int32_t n = 0;
    uint8_t* sec = nullptr;
    memcpy(&n, ret + g_da.retNum, 4), memcpy(&sec, ret + g_da.retNum - 8, 8);
    uint8_t* const* ev = reinterpret_cast<uint8_t* const*>(sec ? sec : ret);
    for (int32_t i = 0; i < n && i < 4096; ++i)
        if (uint8_t* const e = ev[i]; e && InterlockedDecrement(reinterpret_cast<volatile LONG*>(e + g_da.refOff)) == 0) g_da.recycle(e);
    if (sec) g_da.freeFn(sec);
}
// One piece of a first-way entry: the requests its swap to `mat` would make. Returns the requests made.
int DaAskPiece(uint8_t* p, uint8_t* mat)
{
    ++g_dac.pieces;
    const uint8_t* const* vt = nullptr;
    const uint8_t* set = nullptr;
    const uint8_t* pre = nullptr;
    if (!Rd(p, &vt) || !vt || !Rd(vt + g_da.setSlot / 8, &set) || !Rd(vt + g_da.preSlot / 8, &pre)) return ++g_dac.dead, 0;
    if (pre != g_da.preFn || !DaSetOk(set, g.text)) return ++g_dac.otherKind, 0;  // a class with its own SetMaterial / PrecachePSOs
    const int32_t n = reinterpret_cast<DaNumFn>(vt[g_da.numSlot / 8])(p);
    if (n <= 0) return 0;  // the swap's slot loop does nothing for it
    if (n > 64) return ++g_dac.otherKind, 0;
    // review4 S3-1 / the nanite ask (2026-12-17): a piece with Nanite data: its vertex factory follows ShouldCreateNaniteProxy, which
    // audits the materials; the map's material's result is worked out with the engine's own steps (DaNaniteAfter)
    int nanAfter = -1;  // -1: no Nanite data (every vertex factory must be FLocalVertexFactory, as before); 0 / 1: the check with the map's material
    const void *nanVf = nullptr, *fbVf = nullptr;
    uint8_t* askMat = mat;
    const DaClass* ci = nullptr;
    {
        const void* collect = nullptr;
        if (!Rd(vt + g_da.collectSlot / 8, &collect)) return ++g_dac.dead, 0;
        ci = DaNaniteClass(collect, g.text);
        if (ci && ci->cls < 0) return ++g_dac.otherKind, 0;  // review5 S3-1: a class not cached (the cache full): no call into it
        if (ci) {  // a UStaticMeshComponent kind: its flags and HasValidNaniteData()
            uint8_t flags = 0;
            if (!Rd(p + g_da.nanFlagsOff, &flags)) return ++g_dac.dead, 0;
            using DaValidFn = bool (*)(uint8_t* comp);
            if (!(flags & 6) && reinterpret_cast<DaValidFn>(vt[g_da.nanValidSlot / 8])(p)) {
                ++g_dac.nanite;
                if (!ci->nanVf || !ci->fbVf) return ++g_dac.nanNoPick, 0;
                nanAfter = DaNaniteAfter(p, vt, mat, n, flags, &askMat);
                if (nanAfter < 0) return ++g_dac.nanNoAudit, 0;
                nanVf = ci->nanVf, fbVf = ci->fbVf;
            }
        }
    }
    uint8_t* world[64];
    for (int32_t i = 0; i < n; ++i) world[i] = reinterpret_cast<DaGetFn>(vt[g_da.getSlot / 8])(p, i);
    uint64_t params = g_da.paramsInit;
    reinterpret_cast<DaSetupFn>(vt[g_da.setupSlot / 8])(p, &params);
    alignas(16) uint8_t list[4 * 0x48 + 16] = {};
    const uint32_t inl = g_da.inlineN * g_da.stride;
    const int32_t maxInit = static_cast<int32_t>(g_da.inlineN);
    memcpy(list + inl + 12, &maxInit, 4);
    reinterpret_cast<DaCollectFn>(vt[g_da.collectSlot / 8])(p, &params, list);
    int32_t num = 0;
    uint8_t* sec = nullptr;
    memcpy(&num, list + inl + 8, 4), memcpy(&sec, list + inl, 8);
    uint8_t* const el = sec ? sec : list;
    int asks = 0;
    bool usable = num > 0 && num <= 64;
    int worldNan = -1;  // a piece with Nanite data: the world's lists hold Nanite's type (1) or the fallback (0)
    for (int32_t k = 0; usable && k < num; ++k) {  // every vertex factory FLocalVertexFactory (with Nanite data: all Nanite's or all the
                                                   // fallback); no two elements of the same material
        uint8_t* const e = el + static_cast<size_t>(k) * g_da.stride;
        int32_t vn = 0;
        uint8_t* vsec = nullptr;
        memcpy(&vn, e + g_da.vfSec + 8, 4), memcpy(&vsec, e + g_da.vfSec, 8);
        const uint8_t* const vf = vsec ? vsec : e + g_da.vfOff;
        if (vn < 0 || vn > 64) usable = false, ++g_dac.otherVf;
        for (int32_t v = 0; v < vn && usable; ++v) {
            const void* type = nullptr;
            memcpy(&type, vf + 16 * v, 8);
            if (nanAfter < 0) {  // nancover: a piece of a Nanite class without Nanite data keeps its fallback whatever the material
                if (!DaLocalVf(type) && !(ci && ci->fbVf && type == ci->fbVf)) usable = false, ++g_dac.otherVf;
            } else {
                const int w = type == nanVf ? 1 : type == fbVf ? 0 : -1;
                if (w < 0 || (worldNan >= 0 && w != worldNan)) usable = false, ++g_dac.otherVf;
                else worldNan = w;
            }
        }
        for (int32_t j = 0; j < k && usable; ++j)
            if (memcmp(e + g_da.matOff, el + static_cast<size_t>(j) * g_da.stride + g_da.matOff, 8) == 0) usable = false, ++g_dac.shared;
    }
    // review4 S3-3: the last element may be the overlay (UE 5.3 StaticMeshComponent.cpp:1625-1634: appended last, element 0's vertex
    // factories, element 0's params without bCastShadow): then left as the world asked it
    const auto vfList = [&](int32_t k, int32_t* vn) {
        uint8_t* const e = el + static_cast<size_t>(k) * g_da.stride;
        uint8_t* vsec = nullptr;
        memcpy(vn, e + g_da.vfSec + 8, 4), memcpy(&vsec, e + g_da.vfSec, 8);
        return static_cast<const uint8_t*>(vsec ? vsec : e + g_da.vfOff);
    };
    // the nanite ask: the vertex factory list the opening's last SetMaterial collects with: the world's when the check gives the same
    // type; Nanite's -> the fallback: one entry {fallback, no declaration} (UE 5.3 CollectPSOPrecacheDataImpl: per material index the
    // LODs' entries AddUnique'd, all equal when the type needs no declaration: SupportsManualVertexFetch(GMaxRHIFeatureLevel), read with
    // the engine's own test from the Impl the class calls (nancover; FLocalVertexFactory for UStaticMeshComponent,
    // FInstancedStaticMeshVertexFactory for the instanced class, both with the flag in UE 5.3)); the fallback -> Nanite's would need
    // Nanite's declaration: left
    alignas(16) uint8_t conv[0x40] = {};
    bool convert = false;
    if (usable && nanAfter >= 0) {
        const uint32_t span = g_da.vfSec - g_da.vfOff;
        if (worldNan < 0) usable = false, ++g_dac.otherVf;
        else if (nanAfter == worldNan) ++g_dac.nanSame;
        else if (worldNan == 1 && span + 16 <= sizeof conv && span >= 16 && ci && ci->impl && ci->impl == g_da.impl && DaSupportsMvf(fbVf)) {
            const int32_t one = 1, cap = static_cast<int32_t>(span / 16);
            memcpy(conv, &fbVf, 8), memcpy(conv + span + 8, &one, 4), memcpy(conv + span + 12, &cap, 4);
            convert = true, ++g_dac.nanToFb;
        } else {
            usable = false;
            ++(worldNan == 1 ? g_dac.nanNoMvf : g_dac.nanNeedDecl);
        }
    }
    bool lastMayBeOverlay = false;
    if (usable && num >= 2) {
        int32_t n0 = 0, nl = 0;
        const uint8_t* const v0 = vfList(0, &n0);
        const uint8_t* const vl = vfList(num - 1, &nl);
        uint32_t p0 = 0, pl = 0;
        memcpy(&p0, el + g_da.paramsOff, 4), memcpy(&pl, el + static_cast<size_t>(num - 1) * g_da.stride + g_da.paramsOff, 4);
        lastMayBeOverlay = n0 == nl && n0 >= 0 && n0 <= 64 && memcmp(v0, vl, static_cast<size_t>(n0) * 16) == 0 && pl == (p0 & ~kDaCastShadow);
    }
    for (int32_t k = 0; usable && k < num; ++k) {
        uint8_t* const e = el + static_cast<size_t>(k) * g_da.stride;
        uint8_t* m = nullptr;
        memcpy(&m, e + g_da.matOff, 8);
        bool slot = false;
        for (int32_t i = 0; i < n && !slot; ++i) slot = m && world[i] == m;
        if (!slot) {  // an overlay or a slot's default material: the world's own request
            ++g_dac.kept;
            continue;
        }
        if (k == num - 1 && lastMayBeOverlay) {  // review4 S3-3: may be the overlay (equal to a slot's material): the world's own request
            ++g_dac.overlay;
            continue;
        }
        if (m == askMat && !convert) continue;  // already the map's material: the world's own request
        alignas(16) uint8_t ret[0x50] = {};
        struct { void* data; int32_t num, max; } ids = {nullptr, 0, 0};
        uint8_t prio = e[0];
        const uint8_t* const* mvt = nullptr;
        if (!Rd(askMat, &mvt) || !mvt) break;
        reinterpret_cast<DaMatPreFn>(mvt[g_da.matPreSlot / 8])(askMat, ret, convert ? conv : e + g_da.vfOff, e + g_da.paramsOff, prio, &ids);
        DaRelease(ret);
        if (ids.data) g_da.freeFn(ids.data);
        ++asks;
    }
    for (int32_t k = 0; k < num && k < 4096; ++k) {  // the list's own clean-up, as PrecachePSOs's
        uint8_t* vsec = nullptr;
        memcpy(&vsec, el + static_cast<size_t>(k) * g_da.stride + g_da.vfSec, 8);
        if (vsec) g_da.freeFn(vsec);
    }
    if (sec) g_da.freeFn(sec);
    g_dac.asks += asks;
    if (asks) {
        ++g_dac.askedPieces;
        if (nanAfter >= 0) ++g_dac.nanAsked;
    }
    return asks;
}
// One map entry (the game's own list, the manager's +0xF0): its first way's pieces asked; false = left (counted)
int DaAskEntry(uint8_t* e)
{
    if (g_da.state != 1 || !g_da.swapOk) return -1;
    uint8_t way = 0;
    int32_t n = 0;
    uint8_t* const* prims = nullptr;
    if (!Rd(e + g_da.wayOff, &way) || !Rd(e + g_da.listOff + 8, &n) || !Rd(e + g_da.listOff, &prims) || n < 0 || n > 65536 || (n && !prims)) return -1;
    uint8_t* const obj = Ptr(e, g_da.mapObjOff);
    uint8_t* const mat = obj ? Ptr(obj, g_da.mapMatOff) : nullptr;
    if (n <= 0 || !obj) return 0;  // the swap returns at once
    ++g_dac.entries;
    if (!way) return ++g_dac.wayB, -1;
    if (!mat || !ItemAlive(obj) || !ItemAlive(mat)) return ++g_dac.objDead, -1;  // review4 S3-5: counted apart (its own log line)
    if (!DaGateOpen()) return ++g_dac.gateOff, -1;
    int asks = 0;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t* p = nullptr;
        if (!Rd(prims + i, &p) || !p || !ItemAlive(p)) {
            ++g_dac.dead;
            continue;
        }
        asks += DaAskPiece(p, mat);
    }
    return asks;
}
// The piece side read from the first alive piece whose class's SetMaterial has UE's shape (once a session; review4 S3-4: a piece of a
// class with its own SetMaterial is passed over, cached as such; off for the session only when kDaBadSetsOff classes did not read, or
// PrecachePSOs's own layout did not); false = not ready
bool DaReady(uint8_t* const* arr, int32_t n)
{
    if (g_da.state) return g_da.state == 1;
    if (!g_da.swapOk || !g_da.nanTest) return g_da.state = -1, false;
    const char* why = nullptr;
    int looked = 0;
    for (int32_t i = 0; i < n && i < 64 && looked < 256; ++i) {
        uint8_t* e = nullptr;
        if (!Rd(arr + i, &e) || !e || !ItemAlive(e)) continue;
        int32_t pn = 0;
        uint8_t* const* prims = nullptr;
        if (!Rd(e + g_da.listOff + 8, &pn) || !Rd(e + g_da.listOff, &prims) || pn <= 0 || !prims) continue;
        for (int32_t j = 0; j < pn && j < 64 && looked < 256; ++j) {
        uint8_t* p = nullptr;
        const uint8_t* const* vt = nullptr;
        const uint8_t* set = nullptr;
        if (!Rd(prims + j, &p) || !p || !ItemAlive(p) || !Rd(p, &vt) || !vt || !Rd(vt + g_da.setSlot / 8, &set)) continue;
        ++looked;
        bool known = false;
        for (const uint8_t* s : g_da.badSet) known = known || (s && s == set);
        if (known) continue;
        if (!DaSetShape(set, g.text)) {  // a class with its own SetMaterial: another piece decides
            for (const uint8_t*& s : g_da.badSet) if (!s) { s = set; break; }
            if (++g_da.badSets >= kDaBadSetsOff) { why = "SetMaterial (no piece class of UE's shape)"; break; }
            continue;
        }
        why = DaReadPiece(set, vt, g.text);
        if (!why) {
            if (!g_testing)
                Log("[mapcap] MapLocalShadersAhead's direct ask: SetMaterial exe+0x%llX, PrecachePSOs exe+0x%llX (slots: set-up +0x%X, collect +0x%X, "
                    "the material's +0x%X; element %u bytes, %u inline)",
                    static_cast<unsigned long long>(g_da.setFn - Game().base), static_cast<unsigned long long>(g_da.preFn - Game().base), g_da.setupSlot,
                    g_da.collectSlot, g_da.matPreSlot, g_da.stride, g_da.inlineN);
            return true;
        }
        break;  // UE's SetMaterial shape but PrecachePSOs not as known: the shared side, off
        }
        if (why) break;
    }
    if (!why) return false;  // no piece to read yet: tried again
    g_da.state = -1;
    if (!g_testing) Log("[mapcap] MapLocalShadersAhead after the fade-in does nothing: %s not as known (game update?)", why);
    return false;
}
}  // namespace

const char* MapLocalCaptureFind(const GameModule& game, MapLocalCaptureSites* out, bool live)
{
    MapLocalCaptureSites s{};
    uint8_t* const mgrTable = FindTable(game, "GetLocalMapCoordinates", live);
    s.trigEntry = FindEntry(game, mgrTable, "TriggerLocalMapMode", live);
    s.quitEntry = FindEntry(game, mgrTable, "QuitLocalMapMode", live);
    if (!s.trigEntry || !s.quitEntry) return "the local map manager's native table";
    s.trigImpl = ThunkImpl(game, s.trigEntry);
    s.quitImpl = ThunkImpl(game, s.quitEntry);
    if (!s.trigImpl || !s.quitImpl) return "TriggerLocalMapMode / QuitLocalMapMode's exec thunks";
    if (!MatchesAtCallable(s.trigImpl, ParsePattern(kTrigFn), "mapcap TriggerLocalMapMode", 0x16))
        return "TriggerLocalMapMode";
    if (!MatchesAtCallable(s.quitImpl, ParsePattern(kQuitFn), "mapcap QuitLocalMapMode", 0x09)) return "QuitLocalMapMode";
    if (!MatchesAt(s.trigImpl + kTrigPosAt, ParsePattern(kTrigPos)) || !MatchesAt(s.trigImpl + kTrigAngAt, ParsePattern(kTrigAng)))
        return "TriggerLocalMapMode's position / angle reads";
    s.posX = reinterpret_cast<float*>(RipTarget(s.trigImpl + kTrigPosAt, 4, 8));
    s.posY = reinterpret_cast<float*>(RipTarget(s.trigImpl + kTrigPosAt + 8, 4, 8));
    s.angOn = RipTarget(s.trigImpl + kTrigAngAt, 2, 7);
    s.ang = reinterpret_cast<float*>(RipTarget(s.trigImpl + kTrigAngAt + 0x22, 4, 8));
    for (const void* p : {static_cast<const void*>(s.posX), static_cast<const void*>(s.posY), static_cast<const void*>(s.angOn),
                          static_cast<const void*>(s.ang)})
        if (!game.data.Contains(p)) return "TriggerLocalMapMode's globals (not in .data)";
    void** const page = FindEntry(game, FindTable(game, "DelayFastTravelRequestUntilFadeEnd", live), "GetCurrentPage", live);
    uint8_t* const pt = page ? static_cast<uint8_t*>(*page) : nullptr;
    if (!pt || !game.text.Contains(pt) || !MatchesAt(pt, ParsePattern(kPageThunk))) return "VMapMenuViewModel::GetCurrentPage's thunk";
    uint8_t* const getter = RipTarget(pt + kPageThunkCall, 1, 5);
    int32_t off = 0;
    if (!game.text.Contains(getter) || !MatchesAt(getter, ParsePattern(kPageGetter))) return "VMapMenuViewModel::GetCurrentPage";
    memcpy(&off, getter + 3, 4);
    if (off <= 0 || off >= 0x1000) return "VMapMenuViewModel's page offset";
    s.pageOff = static_cast<uint32_t>(off);
    uint8_t* const mapTable = FindTable(game, "AbsoluteSpaceToMapSpace", live);
    for (int i = 0; i < kReads; ++i) {
        s.readEntry[i] = FindEntry(game, mapTable, kReadNames[i], live);
        if (!s.readEntry[i]) return kReadNames[i];
    }
    s.initEntry = FindEntry(game, mapTable, "InitializeMapWidget_LocalMap", live);
    if (!s.initEntry) return "the map widget's InitializeMapWidget_LocalMap";
    // the one place in the exe that calls the Trigger impl and then the Quit impl on rbx, inside a function with
    // InitializeMapWidget_LocalMap's prologue
    int calls = 0;
    for (uint8_t* at : FindAll(game.text, ParsePattern(kInitCalls))) {
        if (RipTarget(at + kInitTrigIn, 1, 5) != s.trigImpl || RipTarget(at + kInitQuitIn, 1, 5) != s.quitImpl) continue;
        ++calls;
        if (!MatchesAt(at - kInitCallsAt, ParsePattern(kInitFn))) return "InitializeMapWidget_LocalMap's function";
        s.initTrigCall = at + kInitTrigIn;
        s.initQuitCall = at + kInitQuitIn;
    }
    if (calls != 1) return "InitializeMapWidget_LocalMap's Trigger / Quit calls";
    // when the table still holds the game's own thunk (the mapped exe, or no other fix wrapped it), it calls that function
    uint8_t* const it = static_cast<uint8_t*>(*s.initEntry);
    if (game.text.Contains(it)) {
        bool calls2 = false;
        for (int k = 0; k < 0x100 && !calls2; ++k)
            calls2 = it[k] == 0xE8 && RipTarget(it + k, 1, 5) == s.initTrigCall - kInitTrigIn - kInitCallsAt;
        if (!calls2) return "InitializeMapWidget_LocalMap's exec thunk";
    }
    // Trigger's material swap call and its two CaptureScene calls (the same function); the swap's restore is the one
    // QuitLocalMapMode calls, gated by the primitive's "swapped" byte
    uint8_t* const sw = OneIn(game, s.trigImpl, kTrigScan, kTrigSwap);
    uint8_t* const cd = OneIn(game, s.trigImpl, kTrigScan, kTrigCapD);
    uint8_t* const cb = OneIn(game, s.trigImpl, kTrigScan, kTrigCapB);
    if (!sw || !cd || !cb || cd > cb) return "TriggerLocalMapMode's material swap / CaptureScene calls";
    s.swapCall = sw + kTrigSwapCall;
    uint8_t* const pl = OneIn(game, s.trigImpl, kTrigScan, kTrigPlace);
    if (pl && pl < sw && game.text.Contains(RipTarget(pl + kPlaceCall, 1, 5))) {  // MapLocalCaptureInsideLater's two: not there = only that key does nothing
        memcpy(&s.placeWorld, pl + kPlaceWorld, 4);
        memcpy(&s.placeGame, pl + kPlaceGame, 4);
        s.placeLevel = pl[kPlaceLevel];
        memcpy(&s.placeByte, pl + kPlaceByte, 4);
        s.placeFn = RipTarget(pl + kPlaceCall, 1, 5);
    }
    if (const auto open = FindAll(game.text, ParsePattern(kOpenMap)); open.size() == 1) s.openRet = open[0] + kOpenMapRet;
    s.capCall[0] = cd + kTrigCapCall;
    s.capCall[1] = cb + kTrigCapCall;
    s.swapFn = RipTarget(s.swapCall, 1, 5);
    s.captureFn = RipTarget(s.capCall[0], 1, 5);
    if (!game.text.Contains(s.captureFn) || RipTarget(s.capCall[1], 1, 5) != s.captureFn) return "TriggerLocalMapMode's CaptureScene calls";
    if (!game.text.Contains(s.swapFn) || !MatchesAt(s.swapFn, ParsePattern(kSwapFn))) return "the local map's material swap";
    uint8_t* const restore = RipTarget(s.swapFn + kSwapRestoreCall, 1, 5);
    if (!game.text.Contains(restore) || !MatchesAt(restore, ParsePattern(kRestoreFn))) return "the local map's material restore";
    s.restoreFn = restore;
    bool quitRestores = false;
    for (int k = 0; k < 0x140 && !quitRestores; ++k)
        quitRestores = s.quitImpl[k] == 0xE8 && RipTarget(s.quitImpl + k, 1, 5) == restore;
    if (!quitRestores) return "QuitLocalMapMode's material restore";
    if (out) *out = s;
    return nullptr;
}

bool InstallMapLocalCapture(bool beforeGameCode)
{
    if (g.installed) return true;
    if (!beforeGameCode) {
        Log("[mapcap] MapLocalCaptureLazy / MapLocalCaptureOnce / MapLocalCaptureInsideLater: start-up only (loaded late here), not installed");
        return false;
    }
    const char* const miss = MapLocalCaptureFind(Game(), &g.s, true);
    if (miss) {
        Log("[mapcap] not installed: %s not found (game update?); the map's captures run as the game makes them", miss);
        return false;
    }
    uint8_t* const fname = FindFNameCtor();
    g.objArray = FindObjectArrayFromDtor();
    if (!fname || !g.objArray) {
        Log("[mapcap] not installed: %s not found", !fname ? "FName's constructor" : "GUObjectArray");
        return false;
    }
    g.fname = reinterpret_cast<FNameFn>(fname);
    g.trigImpl = reinterpret_cast<MgrFn>(g.s.trigImpl);
    g.quitImpl = reinterpret_cast<MgrFn>(g.s.quitImpl);
    if (!DaReadSwap(g.s.swapFn))
        Log("[mapcap] MapLocalShadersAhead after the fade-in does nothing: the map swap's own loop not as known (game update?)");
    else {
        const std::vector<uint8_t*> nan = FindAll(Game().text, ParsePattern(kDaNanTest));
        if (const char* const w = DaReadNanite(nan.size() == 1 ? nan[0] : nullptr))
            Log("[mapcap] MapLocalShadersAhead after the fade-in does nothing: %s not as known (%zu matches; game update?)", w, nan.size());
        else {
            g.askEntry = &DaAskEntry;
            if (const char* const wa = DaReadAudit(Game().text))  // the nanite ask: without it pieces with Nanite data are left (as before)
                Log("[mapcap] MapLocalShadersAhead after the fade-in: pieces with Nanite data left to the opening: %s not as known (game update?)", wa);
        }
    }
    g.getPc = &GamePc;
    g.now = &NowMs;
    g.freezeKnown = FindFreezeSubsystem();
    g.water = &WaterWork;
    g.weak = &WeakObject;
    g.drawn = &DrawnNow;
    g.text = Game().text;
    g.opening = &OpeningByKey;
    g.processEvent = reinterpret_cast<void (*)(void*, void*, void*)>(FindProcessEvent());
    if (!g.s.placeFn || !g.s.openRet || !g.processEvent) {
        g.insideOff = true;
        Log("[mapcap] MapLocalCaptureInsideLater does nothing: %s not found (game update?)", !g.s.placeFn ? "the game's interior test" : !g.s.openRet ? "the map key's opening" : "ProcessEvent");
    }
    static volatile uint32_t placeFlag[4] = {};
    g.placeFlag = placeFlag;
    g.origTrig = reinterpret_cast<ExecFn>(*g.s.trigEntry);
    for (int i = 0; i < kReads; ++i) g.origRead[i] = reinterpret_cast<ExecFn>(*g.s.readEntry[i]);
    g.origInit = reinterpret_cast<ExecFn>(*g.s.initEntry);
    // the call sites go to stubs near the game's code (rel32 reach): InitializeMapWidget_LocalMap's Trigger call -> InitTrig;
    // Trigger's swap and CaptureScene calls -> the flag-checking stubs
    uint8_t* const stubs = AllocNearGame(256);
    if (!stubs) {
        Log("[mapcap] not installed: no memory near the game's code");
        return false;
    }
    AbsJmp(stubs, reinterpret_cast<const void*>(&InitTrig));
    BuildStub(stubs + 32, g.placeFlag, g.s.swapFn, true);
    BuildStub(stubs + 96, g.placeFlag + 1, g.s.captureFn, false);   // the depth component's
    BuildStub(stubs + 160, g.placeFlag + 2, g.s.captureFn, false);  // the base-colour component's
    DWORD old;
    VirtualProtect(stubs, 256, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), stubs, 256);
    // all or nothing: the read hooks first (harmless alone), Trigger's inner calls (inert while the flag is 0), the set-up
    // call, then the Init and Trigger entries
    int done = 0;
    for (int i = 0; i < kReads && done == i; ++i)
        if (WritePointer(g.s.readEntry[i], reinterpret_cast<void*>(kReadHook[i]))) ++done;
    const bool c0 = done == kReads && PatchCall(g.s.swapCall, stubs + 32);
    const bool c1 = c0 && PatchCall(g.s.capCall[0], stubs + 96);
    const bool c2 = c1 && PatchCall(g.s.capCall[1], stubs + 160);
    const bool c3 = c2 && PatchCall(g.s.initTrigCall, stubs);
    const bool ini = c3 && WritePointer(g.s.initEntry, reinterpret_cast<void*>(&InitExec));
    const bool ok = ini && WritePointer(g.s.trigEntry, reinterpret_cast<void*>(&TrigExec));
    if (!ok) {
        for (int i = 0; i < done; ++i) WritePointer(g.s.readEntry[i], reinterpret_cast<void*>(g.origRead[i]));
        if (c0) PatchCall(g.s.swapCall, g.s.swapFn);
        if (c1) PatchCall(g.s.capCall[0], g.s.captureFn);
        if (c2) PatchCall(g.s.capCall[1], g.s.captureFn);
        if (c3) PatchCall(g.s.initTrigCall, g.s.trigImpl);
        if (ini) WritePointer(g.s.initEntry, reinterpret_cast<void*>(g.origInit));
        Log("[mapcap] not installed: a native table entry or call site could not be written");
        return false;
    }
    g.installed = true;
    const uint8_t* const b = Game().base;
    auto rel = [&](const uint8_t* p) { return static_cast<unsigned long long>(p - b); };
    Log("[mapcap] installed: TriggerLocalMapMode exe+0x%llX (swap call exe+0x%llX, CaptureScene calls exe+0x%llX / exe+0x%llX), "
        "QuitLocalMapMode exe+0x%llX, the map page set-up's Trigger call exe+0x%llX, page byte +0x%X, %d texture reads",
        rel(g.s.trigImpl), rel(g.s.swapCall), rel(g.s.capCall[0]), rel(g.s.capCall[1]), rel(g.s.quitImpl), rel(g.s.initTrigCall),
        g.s.pageOff, kReads);
    return true;
}

void SetMapLocalCapture(int lazy)
{
    if (!g.installed && !g_testing) return;
    g_lazy.store(lazy ? 1 : 0);
}
void SetMapLocalCaptureOnce(int mode)
{
    if (!g.installed && !g_testing) return;
    const int bits = mode ? 3 : 0;
    if (g_once.exchange(bits) != bits && !g_testing) Log("[mapcap] MapLocalCaptureOnce %d", mode);
}
void SetMapLocalCaptureInsideLater(int on)
{
    if (!g.installed && !g_testing) return;
    if (g_inside.exchange(on ? 1 : 0) != (on ? 1 : 0) && !g_testing) Log("[mapcap] MapLocalCaptureInsideLater %d", on ? 1 : 0);
}
// A frame's end while the page's second outline pass is awaited (it comes in the frame after the opening one). Not needed any more: the menu
// closed, or the map turned out to open on the world page (a switch to the local page draws the outlines anew). Not come after three whole
// frames (the player went to another tab at once, or a UI mod's menu): the page's own pass is run here, so the outlines are never the old ones.
static void RedrawWait()
{
    int32_t named = 0, mode = 0;
    const bool open = g_testing ? g_testFrozen : ReadMenuFreeze(&named, &mode) && named != 0 && mode == 0;
    const bool alive = open && g.movedPage && ItemAlive(g.movedPage) && Thread() == 1 && ResolveNames();
    if (!alive || PageOf(g.movedPage, true) == kPageWorld) {
        g_redraw.store(0, std::memory_order_relaxed);
        g_st.insideLeft.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (g_redraw.fetch_sub(1, std::memory_order_relaxed) > 1) return;
    g_st.insideRedrawn.fetch_add(1, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior: the page did not draw its outlines again after the opening: drawn now");
    uint8_t* const cls = Ptr(g.movedPage, kObjClass);
    if (!g.processEvent || !g.movedPart || !ItemAlive(g.movedPart) || Ptr(g.movedPart, kObjOuter) != cls || NameOf(g.movedPart) != Lookup(L"MapPart")) return;
    alignas(16) uint8_t parms[256] = {};  // (it takes none)
    g.processEvent(g.movedPage, g.movedPart, parms);
}
// MapLocalCaptureInsideLater: the frame is handed to the renderer (npc_pacing.cpp's frame-rate cap hook, before the cap's wait and before
// MapOpenSplit's held push; FrameRun's start as the fallback). The pair the opening frame left out is taken here, whatever the key says
// by now, so nothing is ever owed into a later frame. Returns its time in microseconds.
// cap = the cap hook's call; FrameRun's is the same frame's end once more, unless the cap hook did not run.
__declspec(noinline) uint64_t MapLocalCaptureEdge(bool cap)  // not inlined: the self-test finds its calls
{
    if (!g.installed && !g_testing) return 0;
    if (g.now) g.edgeAt = g.now();
    const bool frameEnd = cap || !g.capEdge;
    g.capEdge = cap;
    if (frameEnd && g_redraw.load(std::memory_order_relaxed)) RedrawWait();
    if (frameEnd && !g.moved && (g.again || g.piecesMgr)) {  // the map closed before the pair was taken again: nothing is left for a later opening
        int32_t named = 0, mode = 0;
        if (!(g_testing ? g_testFrozen : ReadMenuFreeze(&named, &mode) && named != 0 && mode == 0)) {
            if (g.again && g.piecesMgr) g_pending.store(false, std::memory_order_relaxed);
            g.piecesMgr = nullptr;
            g.again = 0;
        }
    }
    if (!g.moved) return 0;
    const bool early = g.movedRead;
    g.moved = g.movedRead = false;
    uint8_t* const mgr = !Nested() && Thread() == 1 && ResolveNames() ? CurrentMgr() : nullptr;
    if (!mgr || mgr != g.movedMgr) {  // the world is gone, and the map with it; the next open takes its own pictures
        g_pending.store(false, std::memory_order_relaxed);
        g_st.insideGone.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const uint64_t t0 = NpcPacingNowUs(), water = WaterNow();
    RunPair(mgr);
    if (WaterNow() != water) {  // queued water work ran in that pair's captures: once more, as with the game's two pairs
        RunPair(mgr);
        g_st.insideWater.fetch_add(1, std::memory_order_relaxed);
    }
    if (early) g_redraw.store(kRedrawFrames, std::memory_order_relaxed);
    const uint64_t us = NpcPacingNowUs() - t0;
    g_st.insideUs.fetch_add(us, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] interior set-up: the pair taken at the frame's end (%.1f ms)%s", us / 1000.0, early ? "; the outlines were drawn before it, the next frame's are to follow" : "");
    return us;
}
// MapPopupSpread's window around a pairing run: begin, and end (the same place in the frame as the set-up pairs themselves). busyMs = the last
// whole frame without the cap's wait (< 0 unknown), room = no other late map work in this frame. What MapLocalCaptureOnce left out
// is settled here, also after a live switch to 0.
void MapLocalCaptureStep(bool begin, uint64_t frame, double busyMs, bool room)
{
    if (!g.installed && !g_testing) return;
    g.inRun = begin;
    g.frame = frame;
    if (begin) return;
    g.stepAt = g.now ? g.now() : 0;
    g.setupDone = false;
    if (g.setupSkipped) {  // no second set-up pair came (not seen: InitializeMap runs twice): the pair now, in the same frame
        g.setupSkipped = false;
        uint8_t* const mgr = g_pending.load(std::memory_order_relaxed) && !Nested() && Thread() == 1 && ResolveNames() ? CurrentMgr() : nullptr;
        if (mgr) {
            RunPair(mgr);
            g_st.onceSetupLate.fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] no second set-up pair came: the pair taken at the run's end");
        }
        return;
    }
    if (!g_owed.load(std::memory_order_relaxed)) return;
    int32_t named = 0, mode = 0;
    const bool frozen = g_testing ? g_testFrozen : ReadMenuFreeze(&named, &mode) && named != 0 && mode == 0;
    if (!frozen) {  // the map is closed (or a loading screen came): every open takes its own set-up pictures
        g_owed.store(false, std::memory_order_relaxed);
        g_st.onceClosed.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (frame - g.owedAt < kOwedMin || !room || busyMs < 0 || busyMs > kOwedCalmMs || Nested() || Thread() != 1 || !ResolveNames()) return;
    uint8_t* const mgr = CurrentMgr();
    if (!mgr) return;
    if (!RunOwedDepth(mgr)) return;
    g_st.onceCalm.fetch_add(1, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing) ++g_events, Log("[mapcap] the depth picture taken %llu frames after the activation", static_cast<unsigned long long>(frame - g.owedAt));
}
// ---- MapLocalShadersAhead (mapinframe 2026-12-17; S-051) ----
// Behind a loading screen into an interior the game's own Trigger runs once with both CaptureScene calls stubbed, and its Quit right
// after: the same material swap and back as a map opening, so every map piece asks for its pipeline states with the map's material
// (UE 5.3 UMeshComponent::SetMaterial -> PrecachePSOs; the request is not cancelled by the swap back) while nobody looks. The next map
// opening then finds them compiled and draws every piece. No picture is taken; the textures and every state of the opening keys stay.
namespace {
std::atomic<int> g_ahead{0};
constexpr int kAheadStable = 10;  // frames the picture's list and Trigger's list must keep their counts before they are asked for
constexpr int kAheadMax = 3;      // asks per loading screen: each later one only when the list changed after the last (interior to
                                  // interior the old place's list may be the first to hold still: review2 S3-1)
constexpr int kAheadTries = 3;    // Trigger going back at its own first checks (no pawn yet): tries per loading screen
int g_aheadSamePlace = 60;        // frames of a screen after which the place may be the one the screen started in (the same place loaded
                                  // again); before that the ask waits for the place to change. The self-test sets it.
struct AheadState {
    bool inLoad = false, off = false, check = false, interior = false, faded = false, fadeHooked = false, placeKnown = false;
    int frames = 0, stable = 0, count = -1, comps = -1, askedCount = -1, asked = 0, tries = 0;
    int bareBefore = -1, total = 0;
    uint32_t fadeAtStart = 0;          // the fade-to-game calls at the screen's first frame (FadeToGameCalls): no ask once they changed
    const uint8_t* placeAtStart = nullptr;  // the place (InteriorPlace's level) at the screen's first frame
    const char* why = "";
} g_ahs;
struct AheadStats {
    std::atomic<uint64_t> asked{0}, us{0}, none{0}, unsettled{0}, again{0}, faded{0};
} g_ahst;
int g_testLoad = -1, g_testNamed = 0;  // self-test: loading screen 1 / 0, a named freeze (a menu); -1 = the game's state
uint32_t g_testFade = 0;               // self-test: the fade-to-game calls, and whether that hook is in
bool g_testFadeHooked = true;
uint32_t AheadFade(bool* hooked)
{
    if (!g_testing) return FadeToGameCalls(hooked);
    *hooked = g_testFadeHooked;
    return g_testFade;
}
// The place InteriorPlace reads (its level object; only the pointer is compared). nullptr = not readable
const uint8_t* PlaceLevel(const uint8_t* mgr)
{
    uint8_t* const game = Ptr(Ptr(mgr, g.s.placeWorld), g.s.placeGame);
    if (!game || !g.s.placeFn) return nullptr;
    uint8_t* sub = nullptr;
    __try {
        sub = reinterpret_cast<uint8_t* (*)(uint8_t*)>(g.s.placeFn)(game);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return Ptr(sub, g.s.placeLevel);
}
// Trigger's own list (the manager's +0xF0 array, which its swap loop walks): the entry count; -1 = not readable, or an entry that is not
// alive (an old place's piece still listed during the load: Trigger would walk it; stock never calls Trigger during a load)
int TriggerListAlive(const uint8_t* mgr)
{
    int32_t n = -1;
    uint8_t* const* arr = nullptr;
    if (!Rd(mgr + kMgrCompNum, &n) || n < 0 || n > 65536 || !Rd(mgr + kMgrComps, &arr) || (n && !arr)) return -1;
    for (int32_t i = 0; i < n; ++i) {
        const uint8_t* c = nullptr;
        if (!Rd(arr + i, &c)) return -1;
        if (c && !ItemAlive(c)) return -1;
    }
    return n;
}
// The picture's list (the depth component's ShowOnlyComponents, as ListWithoutWater reads it): pieces alive, and of those the ones
// without a scene proxy now. false = not readable (the log then says so; nothing depends on it)
bool CountBare(const uint8_t* mgr, int* alive, int* bare)
{
    *alive = *bare = 0;
    const uint8_t* const comp = Ptr(mgr, kMgrDepth);
    const uint8_t* const list = comp && g.listComps ? Ptr(comp, g.listComps) : nullptr;
    int32_t n = -1;
    if (!list || !g.drawn || !Rd(comp + g.listComps + 8, &n) || n <= 0 || n > 65536) return false;
    for (int32_t i = 0; i < n; ++i) {
        int32_t w[2] = {};
        if (!Rd(list + static_cast<size_t>(i) * 8, &w)) return false;
        const uint8_t* const c = g.weak(w[0], w[1]);
        if (!c) continue;
        const int d = g.drawn(c);
        if (d < 0) return false;
        ++*alive;
        *bare += d == 0;
    }
    return true;
}
void AheadWait(const char* why)
{
    g_ahs.stable = 0, g_ahs.count = -1, g_ahs.comps = -1, g_ahs.why = why;
}
// ---- MapLocalShadersAhead after the fade-in (firstbuild 2026-12-17; S-051) ----
// The ask behind the screen found no settled list before the fade began on the bench's route (after-fade run: 0 asks of 22 screens), so
// a screen that asked nothing asks after it: from kAfterWait play frames after the screen's freeze ended (about half a second; the fade-in's
// end is not tested), in calm frames only (the frame that just ended had at most kAfterCalmMs of game-thread work besides the cap's wait;
// with the cap off a GPU-bound game has no calm frames and the ask runs out at its bound: no harm, no gain), never while a menu, a
// dialogue or any freeze is on (paused, no work), a few map entries a frame: each entry of Trigger's own list (the manager's +0xF0) is
// asked directly (DaAskEntry, firstbuild2: the material requests its swap would make, without touching any material, so no proxy is
// made again; review3 S1-1); until kAfterChunkUs of ask time a frame. Bounded: not done within kAfterMaxFrames calm-or-not play frames =
// left (the next opening is as without the key). The place changed (another manager or level), outdoors, water in the list: left.
// A changed list starts again from its first entry (requests already made are complete or in flight: asked again they add nothing).
constexpr int kAfterWait = 30;             // play frames after the screen's freeze ended before the first entries
constexpr int kAfterMaxFrames = 1800;      // play frames (menus not counted) after which an unfinished ask is left
constexpr uint64_t kAfterChunkUs = 1500;   // ask time a frame (at least one entry)
constexpr double kAfterCalmMs = 11.0;      // the ended frame's game-thread work (interval minus the cap's wait) at most this
struct AfterState {
    bool armed = false, watchNext = false;
    int since = 0, played = 0, at = 0, n = -1, entries = 0, frames = 0, menuFrames = 0, busyFrames = 0, firstAt = -1, leftEntries = 0, asks = 0;
    uint64_t us = 0, maxUs = 0, lastUs = 0;
    DirectCounts base;  // the counts when this ask began (its own line: this ask's pieces)
    const uint8_t* mgr = nullptr;
    const uint8_t* place = nullptr;
} g_aft;
uint64_t g_testSleepUs = 0, g_testNowUs = 0;  // self-test: the cap's wait and the clock (0 = the real ones)
std::atomic<uint64_t> g_aftDone{0}, g_aftLeft{0}, g_aftUs{0};
uint64_t AfterNowUs() { return g_testing ? g_testNowUs : NpcPacingNowUs(); }
uint64_t AfterSleepUs() { return g_testing ? g_testSleepUs : NpcPacingLastSleepUs(); }
void AfterLeave(const char* why, bool quiet = false)
{
    if (!quiet) g_aftLeft.fetch_add(1, std::memory_order_relaxed);
    if (!quiet && g_events < 300 && !g_testing)
        ++g_events, Log("[mapcap] MapLocalShadersAhead after the fade-in: left (%s) after %d of %d entries in %d frames (%.1f ms)", why, g_aft.at,
                        g_aft.n, g_aft.frames, g_aft.us / 1000.0);
    g_aft = AfterState{};
}
void AfterArm()
{
    g_aft = AfterState{};
    g_aft.armed = true;
    g_aft.lastUs = AfterNowUs();
}
// Game thread, each play frame's end while armed (named / mode: the menu freeze as read; read: it could be read)
void AfterStep(bool key, bool read, int32_t named, int32_t mode)
{
    const uint64_t now = AfterNowUs(), interval = now - g_aft.lastUs;
    g_aft.lastUs = now;
    if (!key) return AfterLeave("the key was switched off");
    if (!read || named != 0 || mode != 0) {  // a menu, a dialogue, a freeze: no work (no load while a menu is in use)
        ++g_aft.menuFrames;
        return;
    }
    if (++g_aft.played > kAfterMaxFrames) return AfterLeave("not done within its bound");
    if (++g_aft.since < kAfterWait) return;
    const uint64_t sleep = AfterSleepUs();
    const double busyMs = interval > sleep ? (interval - sleep) / 1000.0 : 0.0;
    if (busyMs > kAfterCalmMs) {
        ++g_aft.busyFrames;
        return;
    }
    if (Nested() || Thread() != 1 || !ResolveNames() || g.moved || g_redraw.load(std::memory_order_relaxed)) return;
    uint8_t* const mgr = CurrentMgr();
    if (!mgr) return;
    uint8_t on = 0;
    if (!Rd(mgr + kMgrOn, &on) || on) return;  // the local map's own mode is on (an opening in this frame)
    const uint8_t* const place = PlaceLevel(mgr);
    if (!g_aft.mgr) {  // the first chunk: what the screen's ask would have checked
        if (InteriorPlace(mgr) != 1) return AfterLeave("outdoors, or the place could not be read", true);
        int count = 0, other = 0;
        if (ListWithoutWater(mgr, &count, &other) != 1) return AfterLeave("water in the picture, or its list not readable");
        int32_t n0 = -1;
        uint8_t* const* arr0 = nullptr;
        if (!Rd(mgr + kMgrCompNum, &n0) || n0 < 0 || n0 > 65536 || !Rd(mgr + kMgrComps, &arr0) || (n0 && !arr0)) return AfterLeave("the map's own list not readable");
        if (!DaReady(arr0, n0)) return g_da.state < 0 ? AfterLeave("the direct ask's code not as known") : void();  // no piece to read yet: next frame
        g_aft.mgr = mgr, g_aft.place = place, g_aft.firstAt = g_aft.played, g_aft.base = g_dac;
    } else if (mgr != g_aft.mgr || place != g_aft.place) {
        return AfterLeave("the place changed");
    }
    int32_t n = -1;
    uint8_t* const* arr = nullptr;
    if (!Rd(mgr + kMgrCompNum, &n) || n < 0 || n > 65536 || !Rd(mgr + kMgrComps, &arr) || (n && !arr)) return AfterLeave("the map's own list not readable");
    if (g_aft.n >= 0 && n != g_aft.n) g_dac.reasked += static_cast<uint64_t>(g_aft.at), g_aft.at = 0;  // the list changed: from its start again
                                                                                                  // (entries asked already add no request; counted)
    g_aft.n = n;
    const uint64_t t0 = AfterNowUs();
    uint64_t took = 0;
    while (g_aft.at < n) {
        uint8_t* e = nullptr;
        if (!Rd(arr + g_aft.at, &e)) return AfterLeave("an entry not readable");
        ++g_aft.at;
        if (!e || !ItemAlive(e)) continue;  // as Trigger's and Quit's own IsValid test
        const int asks = g.askEntry(e);
        if (asks < 0) ++g_aft.leftEntries;
        else g_aft.asks += asks;
        ++g_aft.entries;
        took = AfterNowUs() - t0;
        if (took >= kAfterChunkUs) break;
    }
    ++g_aft.frames;
    g_aft.us += took;
    if (took > g_aft.maxUs) g_aft.maxUs = took;
    if (g_aft.at < n) return;
    g_aftDone.fetch_add(1, std::memory_order_relaxed);
    g_aftUs.fetch_add(g_aft.us, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing)
        ++g_events, Log("[mapcap] MapLocalShadersAhead: the map's material asked for after the fade-in (direct, no material changed): %d entries "
                        "(%d left to the opening), %d requests, in %d frames (%.1f ms in all, the longest frame %.2f ms), from play frame %d after the "
                        "screen's end; frames waited: %d busy, %d in a menu; pieces so far: %llu seen, %llu asked; with Nanite data %llu (%llu of "
                        "them asked); pieces left for: other kind %llu, other vertex factory %llu, shared material %llu, not alive %llu; elements left "
                        "as maybe the overlay %llu; %llu entries of the second way",
                        g_aft.entries, g_aft.leftEntries, g_aft.asks, g_aft.frames, g_aft.us / 1000.0, g_aft.maxUs / 1000.0, g_aft.firstAt,
                        g_aft.busyFrames, g_aft.menuFrames, static_cast<unsigned long long>(g_dac.pieces), static_cast<unsigned long long>(g_dac.askedPieces),
                        static_cast<unsigned long long>(g_dac.nanite), static_cast<unsigned long long>(g_dac.nanAsked), static_cast<unsigned long long>(g_dac.otherKind),
                        static_cast<unsigned long long>(g_dac.otherVf), static_cast<unsigned long long>(g_dac.shared), static_cast<unsigned long long>(g_dac.dead),
                        static_cast<unsigned long long>(g_dac.overlay), static_cast<unsigned long long>(g_dac.wayB));
    {  // the nanite ask (2026-12-17): this ask's own counts (the line above counts the session), kept for the opening's missing line
        const DirectCounts& b = g_aft.base;
        const auto d = [](uint64_t now, uint64_t was) { return static_cast<unsigned long long>(now - was); };
        // review5 S3-3: Nanite-data pieces left = the four named reasons + "other" (shared material, mixed types, nothing to ask: every
        // element already the map's material or the overlay); the counts include entries asked again after a list change (given)
        const unsigned long long nanSeen = d(g_dac.nanite, b.nanite), nanAsk = d(g_dac.nanAsked, b.nanAsked), nanLeft = nanSeen - nanAsk;
        const unsigned long long nanNamed = d(g_dac.nanNoAudit, b.nanNoAudit) + d(g_dac.nanNoPick, b.nanNoPick) + d(g_dac.nanNeedDecl, b.nanNeedDecl) +
                                         d(g_dac.nanNoMvf, b.nanNoMvf);
        snprintf(g_lastAsk, sizeof g_lastAsk,
                 "%llu pieces (%llu entries again after a list change), %llu asked; left: %llu other kind, %llu other vertex factory, %llu shared "
                 "material, %llu not alive (elements: %llu maybe the overlay); Nanite data %llu: %llu asked (%llu same vertex factory, %llu to the "
                 "fallback), left %llu (no check %llu, no type choice %llu, Nanite's declaration needed %llu, fallback needs a declaration %llu, "
                 "other %llu)",
                 d(g_dac.pieces, b.pieces), d(g_dac.reasked, b.reasked), d(g_dac.askedPieces, b.askedPieces), d(g_dac.otherKind, b.otherKind),
                 d(g_dac.otherVf, b.otherVf), d(g_dac.shared, b.shared), d(g_dac.dead, b.dead), d(g_dac.overlay, b.overlay), nanSeen, nanAsk,
                 d(g_dac.nanSame, b.nanSame), d(g_dac.nanToFb, b.nanToFb), nanLeft, d(g_dac.nanNoAudit, b.nanNoAudit), d(g_dac.nanNoPick, b.nanNoPick),
                 d(g_dac.nanNeedDecl, b.nanNeedDecl), d(g_dac.nanNoMvf, b.nanNoMvf), nanLeft >= nanNamed ? nanLeft - nanNamed : 0ull);
        g_lastAskShown = false;
    }
    if (g_events < 300 && !g_testing)  // review4 S3-5: the map object (entry +0xD0) checked in GUObjectArray; all "not alive" = the check is wrong here
        ++g_events, Log("[mapcap] MapLocalShadersAhead: map objects not alive (GUObjectArray): %llu of %llu entries so far%s",
                        static_cast<unsigned long long>(g_dac.objDead), static_cast<unsigned long long>(g_dac.entries),
                        g_dac.entries && g_dac.objDead == g_dac.entries ? " (ALL: the direct ask did nothing)" : "");
    g_aft = AfterState{};
}
}  // namespace

void SetMapLocalShadersAhead(int on)
{
    if (!g.installed && !g_testing) return;
    if (g_ahead.exchange(on ? 1 : 0) != (on ? 1 : 0) && !g_testing) Log("[mapcap] MapLocalShadersAhead %d", on ? 1 : 0);
}
// Game thread, once per frame at its end (NpcCreationPacing's frame-rate cap hook, after the cap's wait; next to MenuLoadPreload). Acts only
// behind a loading screen (freeze mode 1, no named freeze) before its fade to the game has begun, in an interior (asked as Trigger asks) that is
// not the place the screen started in (or after 60 frames), with no water in the picture's list, the list's piece count and Trigger's own list
// unchanged for kAheadStable frames, that list's entries and the pawn alive; up to kAheadMax asks a screen, each later one only if the list
// changed after the last.
void MapLocalShadersAheadFrame()
{
    if (!g.installed && !g_testing) return;
    const bool key = g_ahead.load(std::memory_order_relaxed) != 0;
    const bool watching = false;
    if (!key && !g_ahs.inLoad && !g_ahs.check && !watching && !g_aft.armed && !g_aft.watchNext) return;
    int32_t named = 0, mode = 0;
    const bool read = g_testing ? (named = g_testNamed, mode = g_testLoad, g_testLoad >= 0) : ReadMenuFreeze(&named, &mode);
    const bool loading = read && mode == 1;
    if (g_ahs.check && Thread() == 1 && !Nested()) {  // one frame after the ask: the world's materials are back, the proxies made again
        g_ahs.check = false;
        uint8_t* const mgr = ResolveNames() ? CurrentMgr() : nullptr;
        int alive = 0, bare = 0;
        if (mgr && CountBare(mgr, &alive, &bare) && g_events < 300 && !g_testing)
            ++g_events, Log("[mapcap] MapLocalShadersAhead: one frame later %d of %d pieces have no proxy in the world (%d before the ask)", bare, alive, g_ahs.bareBefore);
    }
    if (!loading) {
        if (g_ahs.inLoad && key && g_ahs.interior && !g_ahs.asked && !g_ahs.off) {
            (g_ahs.faded ? g_ahst.faded : g_ahst.unsettled).fetch_add(1, std::memory_order_relaxed);
            if (g_events < 300 && !g_testing)
                ++g_events, Log("[mapcap] MapLocalShadersAhead: nothing asked at this loading screen (%d frames): %s; asked after the fade-in instead", g_ahs.frames, *g_ahs.why ? g_ahs.why : "the list did not settle");
        }
        if (g_ahs.inLoad) {
            g_ahs.inLoad = false;
            if (key && !g_ahs.asked && !g_ahs.off && g.s.placeFn && g.askEntry && g_da.state >= 0) AfterArm();  // the screen asked nothing: after the fade-in
            return;
        }
        if (g_aft.armed) AfterStep(key, read, named, mode);
        return;
    }
    if (!g_ahs.inLoad) {  // the screen's first frame
        if (g_aft.armed) AfterLeave(g_aft.mgr ? "a new loading screen" : "a new loading screen before it began", !g_aft.mgr);
        g_ahs.inLoad = true;
        g_ahs.frames = g_ahs.asked = g_ahs.tries = 0;
        g_ahs.interior = g_ahs.faded = false;
        g_ahs.askedCount = -1;
        g_ahs.fadeHooked = false;
        g_ahs.fadeAtStart = AheadFade(&g_ahs.fadeHooked);
        uint8_t* const mgr0 = key && Thread() == 1 && !Nested() && ResolveNames() ? CurrentMgr() : nullptr;
        g_ahs.placeKnown = mgr0 != nullptr;
        g_ahs.placeAtStart = mgr0 ? PlaceLevel(mgr0) : nullptr;
        AheadWait("");
    }
    ++g_ahs.frames;
    if (!key || g_ahs.off || g_ahs.faded || g_ahs.asked >= kAheadMax || g_ahs.tries >= kAheadTries) return;
    if (!g.s.placeFn) {
        g_ahs.off = true;
        if (!g_testing) Log("[mapcap] MapLocalShadersAhead does nothing: the game's interior test was not found (game update?)");
        return;
    }
    if (!g_ahs.fadeHooked) {  // the start of the fade cannot be seen (its hook is installed at start-up only): never asked
        g_ahs.off = true;
        if (!g_testing) Log("[mapcap] MapLocalShadersAhead does nothing: the fade-to-game hook is not in (PrepareCollisionBehindLoadingScreen=0 at start-up)");
        return;
    }
    {
        bool hooked = false;
        if (AheadFade(&hooked) != g_ahs.fadeAtStart) {  // the fade to the game has begun: the frames are on screen from here (review2 S2-1)
            g_ahs.faded = true;
            return AheadWait("the fade had begun");
        }
    }
    if (named != 0) return AheadWait("a menu was open");  // (a fast travel's map, before it closes)
    if (Nested() || Thread() != 1 || !ResolveNames() || g.moved || g_redraw.load(std::memory_order_relaxed)) return AheadWait("not on the game thread");
    uint8_t* const mgr = CurrentMgr();
    if (!mgr) return AheadWait("no local map manager or player yet");
    const uint8_t* const pawn = Ptr(mgr, kMgrPawn);
    if (!pawn || !ItemAlive(pawn)) return AheadWait("the player's pawn is not alive");  // Trigger reads it (review2 S3-2)
    const int in = InteriorPlace(mgr);
    if (in != 1) return AheadWait(in == 0 ? "outdoors" : "the place could not be read");
    g_ahs.interior = true;
    int count = 0, other = 0;
    const int dry = ListWithoutWater(mgr, &count, &other);
    if (dry != 1) return AheadWait(dry == 0 ? "water is in the picture" : "the list of what the picture draws was not readable");
    const int comps = TriggerListAlive(mgr);
    if (comps < 0) return AheadWait("an entry of the map's own list is gone or not readable (the old place's pieces?)");
    if (count != g_ahs.count || comps != g_ahs.comps) {
        g_ahs.count = count, g_ahs.comps = comps, g_ahs.stable = 0, g_ahs.why = "the list did not settle";
        return;
    }
    if (++g_ahs.stable < kAheadStable || (g_ahs.asked && count == g_ahs.askedCount)) return;
    const uint8_t* const place = PlaceLevel(mgr);
    const bool samePlace = g_ahs.placeKnown && place == g_ahs.placeAtStart;
    if (samePlace && g_ahs.frames < g_aheadSamePlace) {  // still the place the screen started in (interior to interior: the old one; review2 S3-1)
        g_ahs.why = "the place was still the one the screen started in";
        return;
    }
    int alive = 0, bare = -1;
    if (!CountBare(mgr, &alive, &bare)) bare = -1;
    const uint64_t t0 = NpcPacingNowUs();
    Stubbed(6, [&] { g.trigImpl(mgr); });
    uint8_t on = 0;
    if (!Rd(mgr + kMgrOn, &on) || !on) {  // Trigger went back at its own first checks: nothing was swapped; tried again later
        ++g_ahs.tries;
        g_ahst.none.fetch_add(1, std::memory_order_relaxed);
        AheadWait("the game had no place for the map's cameras");
        return;
    }
    const bool asInside = ModeIs(mgr, 2);
    g.quitImpl(mgr);
    const uint64_t us = NpcPacingNowUs() - t0;
    if (!asInside) {  // the game took the place for an exterior although its own test said interior: its exterior way swaps nothing
        g_ahs.off = true;
        if (!g_testing) Log("[mapcap] MapLocalShadersAhead off for this session: the game took the place for an exterior (nothing was swapped; its Quit ran at once)");
        return;
    }
    if (g_ahs.asked) g_ahst.again.fetch_add(1, std::memory_order_relaxed);
    ++g_ahs.asked;
    g_ahs.askedCount = count;
    g_ahs.bareBefore = bare, g_ahs.total = alive;
    g_ahs.check = true;
    g_ahst.asked.fetch_add(1, std::memory_order_relaxed);
    g_ahst.us.fetch_add(us, std::memory_order_relaxed);
    if (g_events < 300 && !g_testing)
        ++g_events, Log("[mapcap] MapLocalShadersAhead: the map's material asked for behind the loading screen: %d pieces in the picture (%d of other kinds), "
                        "%d without a proxy in the world before, %d in the game's own list, %.1f ms, at frame %d of the screen, %s%s",
                        count, other, bare, comps, us / 1000.0, g_ahs.frames, samePlace ? "the same place as at the screen's start" : "a new place",
                        g_ahs.asked > 1 ? " (the list changed after the last ask)" : "");
}
// What the local map's marker positions are projected through (GetLocalMapCoordinates): both components' world transform and
// orthographic width, as one number. 0 = not known.
uint64_t MapLocalPlacement()
{
    if ((!g.installed && !g_testing) || Thread() != 1 || !ResolveNames()) return 0;
    uint8_t* const mgr = CurrentMgr();
    if (!mgr) return 0;
    uint64_t h = 0xCBF29CE484222325ull;
    for (const size_t k : {kMgrDepth, kMgrBase}) {
        const uint8_t* const c = Ptr(mgr, k);
        uint64_t w[(kCompOrtho + 8 - kCompToWorld) / 8];
        if (!c || !Rd(c + kCompToWorld, &w)) return 0;
        const size_t n = 12;  // FTransform: rotation, translation, scale (four doubles each)
        for (size_t i = 0; i < n; ++i) h = (h ^ w[i]) * 0x100000001B3ull;
        h = (h ^ (w[(kCompOrtho - kCompToWorld) / 8] & 0xFFFFFFFFull)) * 0x100000001B3ull;
    }
    return h ? h : 1;
}

void LogMapLocalCaptureStats()
{
    if (!g.installed) return;
    {
        static uint64_t last[8] = {};
        const uint64_t a[8] = {g_ahst.asked.load(), g_ahst.us.load(), g_ahst.none.load(), g_ahst.unsettled.load(), g_ahst.again.load(), g_ahst.faded.load(),
                               g_aftDone.load(), g_aftLeft.load()};
        if (memcmp(a, last, sizeof a) != 0) {
            memcpy(last, a, sizeof a);
            Log("[mapcap] MapLocalShadersAhead %d: asked behind a loading screen %llu times (%.1f ms in all; %llu of them again after the list changed); "
                "no place for the cameras %llu; interior screens with nothing asked: the fade had begun first %llu, other reasons (in the log) %llu%s",
                g_ahead.load(), static_cast<unsigned long long>(a[0]), a[1] / 1000.0, static_cast<unsigned long long>(a[4]),
                static_cast<unsigned long long>(a[2]), static_cast<unsigned long long>(a[5]), static_cast<unsigned long long>(a[3]),
                g_ahs.off ? "; OFF for this session" : "");
            Log("[mapcap] MapLocalShadersAhead after the fade-in: asked %llu times (%.1f ms in all, spread over frames), left unfinished %llu",
                static_cast<unsigned long long>(g_aftDone.load()), g_aftUs.load() / 1000.0, static_cast<unsigned long long>(g_aftLeft.load()));
        }
    }
    const uint64_t v[39] = {g_st.skipWorld.load(), g_st.placeOnly.load(), g_st.ranLazy.load(), g_st.passBp.load(), g_st.passOther.load(),
                            g_st.flagRuns.load(), g_st.noMgr.load(), g_st.notOnGt.load(), g_st.unknownSite.load(), g_st.noPage.load(),
                            g_st.readsSeen.load(), g_st.skipInitWorld.load(), g_st.passInit.load(), g_st.passInitOther.load(),
                            g_st.skipSwitch.load(), g_st.nested.load(), g_st.onceSetup.load(), g_st.onceSetupLate.load(),
                            g_st.onceOwed.load(), g_st.onceCalm.load(), g_st.onceRead.load(), g_st.onceClosed.load(),
                            g_st.onceWaterSetup.load(), g_st.onceWaterOpen.load(), g_st.onceFull.load(),
                            g_st.inside.load(), g_st.insideUs.load(), g_st.insideRead.load(), g_st.insideEarly.load(), g_st.insideGone.load(),
                            g_st.insideWater.load(), g_st.insideStock.load(), g_st.insideOther.load(), g_st.insideTab.load(), g_st.insideLeft.load(),
                            g_st.insideRedrawn.load(), g_st.insideNull.load(), g_st.insideAgain.load(), g_st.insideMissing.load()};
    if (memcmp(v, g_logged, sizeof v) == 0) return;
    memcpy(g_logged, v, sizeof v);
    auto u = [&](int k) { return static_cast<unsigned long long>(v[k]); };
    Log("[mapcap] lazy %d: captures skipped on the world page %llu (map menu) / %llu (map page set-up), at a switch after our "
        "pair %llu (placement-only Triggers %llu); pairs run at a read %llu; passed %llu (map menu) / %llu (map page set-up) / "
        "%llu (other callers); local-page reads %llu; manager not found %llu, page unreadable %llu, unknown place %llu, off "
        "thread %llu, nested %llu",
        g_lazy.load(), u(0), u(11), u(14), u(1), u(2), u(3), u(12), u(4) + u(13), u(10), u(6), u(9), u(8), u(7), u(15));
    if (u(16) + u(18) + u(23))
        Log("[mapcap] MapLocalCaptureOnce: set-up pairs left out %llu (taken late, no second one came: %llu); activation pairs with the depth "
            "picture later %llu: taken in a calm frame %llu, at a read %llu, with the game's next pair %llu, map closed first %llu; taken in full because water work ran: set-up "
            "%llu, activation %llu",
            u(16), u(17), u(18), u(19), u(20), u(24), u(21), u(22), u(23));
    if (u(25) + u(30) + u(31) + u(33) + u(36))
        Log("[mapcap] MapLocalCaptureInsideLater %d: interior set-up pairs left out %llu; taken at the frame's end (%.1f ms in all), at a read %llu, the world "
            "gone first %llu; outlines drawn before it %llu; as in the game or twice because of water %llu, not readable %llu; lists with other than "
            "static meshes %llu; as in the game because of a tab %llu, no place %llu; second outline pass not needed %llu, run by us %llu; pieces missing in a pair of ours %llu, pairs taken again for them %llu%s",
            g_inside.load(), u(25), v[26] / 1000.0, u(27), u(29), u(28), u(30), u(31), u(32), u(33), u(36), u(34), u(35), u(38), u(37), g.insideOff ? "; OFF for this session" : "");
}

// ---- self-test: the decision logic with fake objects, names, functions and a fake clock ----
namespace {
struct Fake {
    alignas(16) uint8_t mem[0x400];
};
// Trigger counts: all, placement-only (our flag holds this thread), with captures; Quit; the original exec thunks; reads
int g_tTrig = 0, g_tPlace = 0, g_tCap = 0, g_tQuit = 0, g_tOrigTrig = 0, g_tRead = 0;
uint64_t g_tNow = 0;
void* g_tPc = nullptr;
volatile uint32_t g_tFlags[4] = {};
int g_tBare = 0;            // placement only, without any material swap (MapLocalCaptureInsideLater)
uint8_t g_tMode[2] = {};    // what Trigger writes as both components' render mode
uint8_t* g_tSub = nullptr;  // the level subsystem, and what weak pointers lead to
uint8_t* g_tObj[4] = {};
uint8_t* TPlace(uint8_t*) { return g_tSub; }
uint8_t* TWeak(int32_t i, int32_t) { return i >= 0 && i < 4 ? g_tObj[i] : nullptr; }
int g_tDrawn = 1, g_tDrawnSwapped = 1;  // has a piece a proxy: as the game draws it, and while the map's material is on
int TDrawn(const uint8_t* comp);
int g_insideFails = -1;
int g_aheadFails = -1;  // MapLocalShadersAhead (MapLocalShadersAheadTest)
int g_tSwapE = 0, g_tRestE = 0;  // one entry's swap / way back (MapLocalShadersAhead after the fade-in)
uint64_t g_tSwapCost = 0;        // ... the clock moves this much per swap
void TSwapE(uint8_t* e)
{
    ++g_tSwapE, e[0xD9] = 1;
    g_testNowUs += g_tSwapCost;
}
void TRestE(uint8_t* e)
{
    if (e[0xD9]) ++g_tRestE;
}
// ---- MapLocalShadersAhead's direct ask (firstbuild2): its code reading and its asks, on fakes ----
namespace dat {
uint8_t g_code[0x800];
int g_alloc = 0, g_freed = 0, g_recycled = 0, g_gateCalls = 0;
bool g_gateOn = true;
uint8_t g_b1 = 0, g_b2 = 0, g_b3 = 0;
struct Ev { uint8_t pad[0x38]; volatile LONG ref; };
struct Mat { void** vt; int calls; const uint8_t* lastVf; uint32_t lastParams; uint8_t lastPrio; Ev ev[8][2];
             const void* lastType; const void* lastDecl; int32_t lastVn;                   // the nanite ask: the asked list's first entry, count
             int32_t blend; bool usage; uint8_t sky; uint16_t models; uint8_t* over; };  // the nanite ask: the audit's answers
struct DPiece { void** vt; int nSlots; uint8_t* world[4]; int nEl; uint8_t* elMat[4]; const void* vf[4]; uint8_t prio;
                uint8_t flags; bool nanite, ovl, noShadow;  // review4: Nanite opt-out flags / HasValidNaniteData / last = overlay / no section casts
                void* worldObj; int nNames; bool badIdx; };  // the nanite ask: cached world, slot names, a slot name outside the swap's slots
const wchar_t kLocalName[] = L"FLocalVertexFactory";
const wchar_t kNaniteName[] = L"Nanite::FVertexFactory";
const wchar_t kIsmName[] = L"FInstancedStaticMeshVertexFactory";
// nancover: FVertexFactoryType's layout in the exe: a vtable, Name at +8, Flags at +0x28 (bit 14: SupportsManualVertexFetch)
const void* g_tVfVt[2] = {};
struct VfType { const void* vt; const wchar_t* name; uint8_t pad[0x18]; uint32_t flags; };
static_assert(offsetof(VfType, name) == 8 && offsetof(VfType, flags) == 0x28, "the exe's FVertexFactoryType layout");
VfType g_local{g_tVfVt, kLocalName, {}, 1u << 14}, g_nanite{g_tVfVt, kNaniteName, {}, 0}, g_ism{g_tVfVt, kIsmName, {}, 1u << 14};
int32_t g_tFl = 3;               // GMaxRHIFeatureLevel (SM5)
bool g_tMvfOk = true;            // CheckManualVertexFetchSupport's answer
const uint8_t g_tImpl[1] = {};   // the class's CollectPSOPrecacheDataImpl (the one read)
bool FMvfCheck(int32_t fl) { return fl > 2 && g_tMvfOk; }
void* Alloc(size_t n) { ++g_alloc; return calloc(1, n); }
void Free(void* p) { ++g_freed, free(p); }
void Recycle(void*) { ++g_recycled; }
bool Gate() { ++g_gateCalls; return g_gateOn; }
int32_t Num(uint8_t* c) { return reinterpret_cast<DPiece*>(c)->nSlots; }
uint8_t* Get(uint8_t* c, int32_t i) { return reinterpret_cast<DPiece*>(c)->world[i]; }
void Setup(uint8_t* c, void* params)
{
    *static_cast<uint32_t*>(params) |= 1;
    if (reinterpret_cast<DPiece*>(c)->noShadow) *static_cast<uint32_t*>(params) &= ~kDaCastShadow;
}
bool Valid(uint8_t* c) { return reinterpret_cast<DPiece*>(c)->nanite; }
void CollectN(uint8_t* c, const void* params, void* list);
void Collect(uint8_t* c, const void* params, void* list)
{
    const DPiece* const p = reinterpret_cast<DPiece*>(c);
    uint8_t* const l = static_cast<uint8_t*>(list);
    uint8_t* el = l;
    if (p->nEl > 2) {  // TInlineAllocator<2>: all elements in the secondary block once there are more
        el = static_cast<uint8_t*>(Alloc(static_cast<size_t>(p->nEl) * 0x48));
        memcpy(l + 0x90, &el, 8);
    }
    for (int k = 0; k < p->nEl; ++k) {
        uint8_t* const e = el + k * 0x48;
        e[0] = p->prio;
        memcpy(e + 8, &p->elMat[k], 8);
        const int32_t one = 1;
        if (k == 1) {  // this element's vertex factory list in a block of its own
            uint8_t* const vs = static_cast<uint8_t*>(Alloc(16));
            memcpy(vs, &p->vf[k], 8), memcpy(e + 0x30, &vs, 8);
        } else {
            memcpy(e + 0x10, &p->vf[k], 8);
        }
        memcpy(e + 0x38, &one, 4);
        memcpy(e + 0x40, params, 4);
        if (p->ovl && k == p->nEl - 1) {  // UE: the overlay last, element 0's vertex factories, no bCastShadow
            uint32_t v = 0;
            memcpy(&v, params, 4), v &= ~kDaCastShadow, memcpy(e + 0x40, &v, 4);
        }
    }
    memcpy(l + 0x98, &p->nEl, 4);
}
void CollectN(uint8_t* c, const void* params, void* list) { Collect(c, params, list); }  // a UStaticMeshComponent kind (seeded as such)
void* MatPre(uint8_t* m, void* ret, const void* vfs, const void* params, uint8_t prio, void* ids)
{
    Mat* const mt = reinterpret_cast<Mat*>(m);
    const int c = mt->calls++ & 7;
    mt->lastVf = static_cast<const uint8_t*>(vfs);
    memcpy(&mt->lastParams, params, 4);
    mt->lastPrio = prio;
    {  // the nanite ask: the list's first entry (inline at +0, its secondary block at +0x20, count at +0x28) and count
        const uint8_t* const v = static_cast<const uint8_t*>(vfs);
        const uint8_t* sec = nullptr;
        memcpy(&sec, v + 0x20, 8), memcpy(&mt->lastVn, v + 0x28, 4);
        const uint8_t* const d = sec ? sec : v;
        memcpy(&mt->lastType, d, 8), memcpy(&mt->lastDecl, d + 8, 8);
    }
    mt->ev[c][0].ref = 2, mt->ev[c][1].ref = 1;  // one still held by the request manager, one only by the answer
    uint8_t* const r = static_cast<uint8_t*>(ret);
    Ev* const e0 = &mt->ev[c][0];
    Ev* const e1 = &mt->ev[c][1];
    memcpy(r, &e0, 8), memcpy(r + 8, &e1, 8);
    const int32_t two = 2, four = 4;
    memcpy(r + 0x28, &two, 4), memcpy(r + 0x2C, &four, 4);
    struct Ids { void* data; int32_t num, max; }* const id = static_cast<Ids*>(ids);
    id->data = Alloc(4), id->num = 1, id->max = 1;
    return ret;
}
// the nanite ask's engine steps, faked
uint16_t g_platWord = 5;
bool g_useNan = true, g_maskOk = false;
int32_t g_overOn = 0;
int g_worldCalls = 0;
void* FScene(uint8_t*) { return nullptr; }
uint16_t FPlat(void*) { return 0; }
bool FUseNanite(uint32_t, bool, bool) { return g_useNan; }
void* FWorld(uint8_t*) { static int w; ++g_worldCalls; return &w; }
bool FMask(void*, bool force) { return g_maskOk || force; }
void* FNames(uint8_t* c, void* out)
{
    const DPiece* const p = reinterpret_cast<DPiece*>(c);
    struct Arr { uint64_t* d; int32_t n, m; }* const o = static_cast<Arr*>(out);
    o->d = p->nNames ? static_cast<uint64_t*>(Alloc(8 * static_cast<size_t>(p->nNames))) : nullptr;
    for (int i = 0; i < p->nNames; ++i) o->d[i] = static_cast<uint64_t>(i);
    o->n = o->m = p->nNames;
    return out;
}
int32_t FIndex(uint8_t* c, uint64_t name) { return reinterpret_cast<DPiece*>(c)->badIdx ? 7 : static_cast<int32_t>(name); }
uint8_t* FConc(uint8_t* m, void*) { return m; }
int32_t FBlend(uint8_t* m) { return reinterpret_cast<Mat*>(m)->blend; }
const uint16_t* FShade(uint8_t* m, void*) { return &reinterpret_cast<Mat*>(m)->models; }
bool FUsage(uint8_t* m, int32_t u) { return u == 0x12 && reinterpret_cast<Mat*>(m)->usage; }
uint8_t* FOver(uint8_t* m, void*) { return reinterpret_cast<Mat*>(m)->over; }
bool FOpaque(int32_t b) { return b == 0 || b == 1; }
void Put(size_t at, const char* hex)
{
    const Pattern p = ParsePattern(hex);
    memcpy(g_code + at, p.bytes.data(), p.size());
}
void Rel(size_t insn, size_t disp, size_t len, size_t target)
{
    const int32_t d = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(insn + len));
    memcpy(g_code + insn + disp, &d, 4);
}
}  // namespace dat
int g_daFails = -1;
void DaSelfTest()
{
    using namespace dat;
    int fails = 0, n = 0;
    auto check = [&](bool ok) { if (!ok) fails |= 1 << n; ++n; };
    const DirectAsk savedDa = g_da;
    const DirectCounts savedDac = g_dac;
    g_da = DirectAsk{}, g_dac = DirectCounts{};
    g_da.vfNameOff = 8, g_da.vfFlagsOff = 0x28, g_da.mvfShift = 14, g_da.maxFl = &g_tFl, g_da.mvfCheck = &FMvfCheck, g_da.impl = g_tImpl;  // nancover
    memset(g_code, 0xCC, sizeof g_code);
    // the game's bytes as found in build 19115871 (swap exe+0x483FAD0 / +0x483FB6B, SetMaterial exe+0x3045BA3, PrecachePSOs exe+0x3040200)
    Put(0x90, "41 80 BE B8 00 00 00 00 49 8B 9E F0 00 00 00 48 8B 1C 18 0F 84 B2 00 00 00 48 8B 03 48 8B CB FF 90 C0 07 00 00 44 8B E0 41 8B FF "
              "85 C0 0F 8E E6 01 00 00 48 8B 0B 8B D7 4C 89 7D B8 48 C7 45 C4 00 00 00 00 89 7D C0 4C 8B 81 58 06 00 00");
    Put(0x12B, "48 8B CB 4D 8B 86 D0 00 00 00 48 8B 03 4D 8B 80 E0 00 00 00 FF 90 68 06 00 00");
    Put(0x210, "48 8B 03 FF 90 40 06 00 00 48 8B CB E8 00 00 00 00");
    Put(0x34B, "80 3D 00 00 00 00 00 74 0D 80 3D 00 00 00 00 00 0F 84 00 00 00 00 80 3D 00 00 00 00 00 0F 85 00 00 00 00 E8 00 00 00 00 84 C0 0F 84 00 00 00 00");
    Rel(0x34B, 2, 7, 0x7C0), Rel(0x34B + 9, 2, 7, 0x7C1), Rel(0x34B + 0x16, 2, 7, 0x7C2), Rel(0x34B + 0x23, 1, 5, 0x780);
    Put(0x3D3, "F0 0F C1 41 38 83 F8 01 75 05 E8 00 00 00 00"), Rel(0x3D3 + 10, 1, 5, 0x790);
    Put(0x407, "C7 44 24 34 80 17 00 00 FF 90 30 06 00 00");
    Put(0x42C, "C7 45 5C 02 00 00 00 FF 90 38 06 00 00");
    Put(0x45A, "48 8D 0C C0 48 8D 04 CE");
    Put(0x470, "48 8B 4E 08 4C 8D 4E 40 4C 8D 46 10 4C 89 7C 24 28 48 8D 55 90 48 8B 01 4C 8B 90 70 03 00 00 0F B6 06 88 44 24 20 41 FF D2 48 63 58 28");
    Put(0x679, "48 83 C3 30 0F 1F 00 48 8B 0B 48 85 C9 74 05 E8 00 00 00 00 48 83 C3 48"), Rel(0x679 + 15, 1, 5, 0x7A0);
    Section text;
    text.begin = g_code, text.end = g_code + sizeof g_code;
    static void* vt[512];
    static void* vt2[512];
    static void* vt3[512];
    static void* vt4[512];
    static void* mvt[128];
    const Section savedText = g.text;
    g.text = text;
    vt[0x7C0 / 8] = reinterpret_cast<void*>(&Num), vt[0x658 / 8] = reinterpret_cast<void*>(&Get), vt[0x668 / 8] = g_code + 0x200;
    vt[0x640 / 8] = g_code + 0x300, vt[0x630 / 8] = reinterpret_cast<void*>(&Setup), vt[0x638 / 8] = reinterpret_cast<void*>(&Collect);
    memcpy(vt2, vt, sizeof vt);
    vt2[0x668 / 8] = g_code + 0x600;  // a class with its own SetMaterial (not UE's shape)
    memcpy(vt3, vt, sizeof vt);
    vt3[0x638 / 8] = reinterpret_cast<void*>(&CollectN), vt3[0xA60 / 8] = reinterpret_cast<void*>(&Valid);  // a UStaticMeshComponent kind
    memcpy(vt4, vt, sizeof vt);
    vt4[0x668 / 8] = g_code + 0x1F0;  // another class's SetMaterial of UE's shape (review4 S3-4)
    // ShouldCreateNaniteProxy's bytes (exe+0x378C492 / +0x378C4DF), a CollectPSOPrecacheData calling it (+0x580), a wrapper calling that
    // (+0x5C0), a function calling neither (+0x5E0)
    Put(0x500, "F6 81 F4 05 00 00 06 48 8B FA 48 8B F1 0F 85 F1 01 00 00 E8 C6 88 85 FF 48 85 C0 74 12 48 8B CE E8 B9 88 85 FF");
    Put(0x54D, "48 8B 06 48 8B CE FF 90 60 0A 00 00 84 C0 0F 84");
    Put(0x580, "E8 00 00 00 00"), Rel(0x580, 1, 5, 0x500 - 0x22);
    Put(0x5C0, "E8 00 00 00 00"), Rel(0x5C0, 1, 5, 0x580);
    Put(0x5E0, "90 90 C3");
    mvt[0x370 / 8] = reinterpret_cast<void*>(&MatPre);
    // 0: the swap's offsets and the piece side read from the code; a changed byte: not read
    const bool swapOk = DaReadSwap(g_code);
    check(swapOk && g_da.wayOff == 0xB8 && g_da.listOff == 0xF0 && g_da.numSlot == 0x7C0 && g_da.getSlot == 0x658 && g_da.mapObjOff == 0xD0 &&
          g_da.mapMatOff == 0xE0 && g_da.setSlot == 0x668);
    const char* const why = DaReadPiece(g_code + 0x200, reinterpret_cast<const uint8_t* const*>(vt), text);
    // 1
    check(!why && g_da.state == 1 && g_da.preSlot == 0x640 && g_da.preFn == g_code + 0x300 && g_da.setupSlot == 0x630 && g_da.collectSlot == 0x638 &&
          g_da.matPreSlot == 0x370 && g_da.paramsInit == 0x1780 && g_da.inlineN == 2 && g_da.stride == 0x48 && g_da.matOff == 8 && g_da.vfOff == 0x10 &&
          g_da.paramsOff == 0x40 && g_da.vfSec == 0x30 && g_da.retNum == 0x28 && g_da.refOff == 0x38 && g_da.g1 == g_code + 0x7C0 &&
          g_da.g2 == g_code + 0x7C1 && g_da.g3 == g_code + 0x7C2 && reinterpret_cast<uint8_t*>(g_da.gate) == g_code + 0x780 &&
          reinterpret_cast<uint8_t*>(g_da.recycle) == g_code + 0x790 && reinterpret_cast<uint8_t*>(g_da.freeFn) == g_code + 0x7A0);
    {  // 2: a changed layout byte (the element's stride in the clean-up loop): not taken
        const DirectAsk ok = g_da;
        g_code[0x679 + 23] = 0x50;
        const char* const w2 = DaReadPiece(g_code + 0x200, reinterpret_cast<const uint8_t* const*>(vt), text);
        g_code[0x679 + 23] = 0x48;
        check(w2 != nullptr && g_da.preFn == ok.preFn);
        g_da = ok;
    }
    {  // review4 S3-1: ShouldCreateNaniteProxy read (flags +0x5F4, HasValidNaniteData +0xA60); calls found directly and through one wrapper
        const char* const nw = DaReadNanite(g_code + 0x500);
        const bool nanOk = !nw && g_da.nanFlagsOff == 0x5F4 && g_da.nanValidSlot == 0xA60 && DaCallsNanite(g_code + 0x580, 0x40, text, 1) &&
                           DaCallsNanite(g_code + 0x5C0, 0x40, text, 1) && !DaCallsNanite(g_code + 0x5C0, 0x40, text, 0) &&
                           !DaCallsNanite(g_code + 0x5E0, 0x40, text, 1);
        g_code[0x54D + 6] = 0x90;
        const DirectAsk ok = g_da;
        const bool changed = DaReadNanite(g_code + 0x500) != nullptr;
        g_code[0x54D + 6] = 0xFF;
        g_da = ok;
        check(nanOk && changed);  // 3
    }
    g_da.nanFlagsOff = static_cast<uint32_t>(offsetof(DPiece, flags));
    g_da.collectCls[0] = {reinterpret_cast<const void*>(&CollectN), 1};
    g_da.gate = &Gate, g_da.recycle = &Recycle, g_da.freeFn = &Free, g_da.g1 = &g_b1, g_da.g2 = &g_b2, g_da.g3 = &g_b3;
    static Mat M, A, B, C, O;
    for (Mat* m : {&M, &A, &B, &C, &O}) memset(m, 0, sizeof *m), m->vt = mvt;
    uint8_t* const pm = reinterpret_cast<uint8_t*>(&M);
    uint8_t* const pa = reinterpret_cast<uint8_t*>(&A);
    uint8_t* const pb = reinterpret_cast<uint8_t*>(&B);
    uint8_t* const pc = reinterpret_cast<uint8_t*>(&C);
    uint8_t* const po = reinterpret_cast<uint8_t*>(&O);
    static uint8_t obj[0x100];
    memcpy(obj + 0xE0, &pm, 8);
    static uint8_t entry[0x200];
    static uint8_t* prims[8];
    auto setEntry = [&](uint8_t way, int np) {
        memset(entry, 0, sizeof entry);
        entry[0xB8] = way;
        uint8_t* const o = obj;
        uint8_t** const pr = prims;
        memcpy(entry + 0xD0, &o, 8), memcpy(entry + 0xF0, &pr, 8), memcpy(entry + 0xF8, &np, 4);
    };
    auto piece = [&](DPiece& p, void** v, int slots, std::initializer_list<uint8_t*> world, std::initializer_list<uint8_t*> els, const void* vf) {
        p = DPiece{};
        p.vt = v, p.nSlots = slots, p.prio = 1;
        int i = 0;
        for (uint8_t* w : world) p.world[i++] = w;
        i = 0;
        for (uint8_t* e : els) p.vf[i] = vf, p.elMat[i++] = e;
        p.nEl = i;
    };
    static DPiece P1, P2, P3, P4, P5, P6, P7;
    // 3: a first-way entry: P1 (two slots, two elements) -> 2 asks with the map's material, the collected vertex factories, params and
    //    priority; P2 (one slot, an overlay element matching no slot) -> 1 ask, the overlay kept; P3 (Nanite's vertex factory) and P4 (its
    //    own SetMaterial) -> none; a null piece -> none; the world materials never asked for, every event released (the last reference
    //    recycled), every block freed
    piece(P1, vt, 2, {pa, pb}, {pa, pb}, &g_local);
    piece(P2, vt, 1, {pa}, {pa, po}, &g_local);
    piece(P3, vt, 1, {pa}, {pa}, &g_nanite);
    piece(P4, vt2, 1, {pa}, {pa}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&P1), prims[1] = reinterpret_cast<uint8_t*>(&P2), prims[2] = reinterpret_cast<uint8_t*>(&P3);
    prims[3] = reinterpret_cast<uint8_t*>(&P4), prims[4] = nullptr;
    setEntry(1, 5);
    g_alloc = g_freed = g_recycled = 0;
    const int asks3 = DaAskEntry(entry);
    check(asks3 == 3 && M.calls == 3 && A.calls + B.calls + C.calls + O.calls == 0 && M.lastPrio == 1 && M.lastParams == 0x1781 &&
          g_recycled == 3 && g_alloc == g_freed && g_alloc > 3 && g_dac.otherVf == 1 && g_dac.otherKind == 1 && g_dac.dead == 1 && g_dac.kept == 1 &&
          P1.world[0] == pa && P1.world[1] == pb);
    // 4: two elements of one material: left (an overlay equal to a slot's material could not be told apart)
    piece(P5, vt, 2, {pa, pa}, {pa, pa}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&P5);
    setEntry(1, 1);
    M.calls = 0, g_alloc = g_freed = 0;
    check(DaAskEntry(entry) == 0 && M.calls == 0 && g_dac.shared == 1 && g_alloc == g_freed);
    // 5: the second way (per-slot rules): left, nothing asked; UE's gate closed: nothing; an element already of the map's material: no ask
    prims[0] = reinterpret_cast<uint8_t*>(&P1);
    setEntry(0, 1);
    const int wayB = DaAskEntry(entry);
    setEntry(1, 1);
    g_b3 = 1;
    const int gated = DaAskEntry(entry);
    g_b3 = 0;
    piece(P6, vt, 1, {pm}, {pm}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&P6);
    const int same = DaAskEntry(entry);
    check(wayB < 0 && gated < 0 && same == 0 && M.calls == 0 && g_dac.wayB == 1 && g_dac.gateOff == 1);
    // 6: three elements (the list's secondary block): three asks, all blocks freed
    piece(P7, vt, 3, {pa, pb, pc}, {pa, pb, pc}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&P7);
    g_alloc = g_freed = g_recycled = 0;
    check(DaAskEntry(entry) == 3 && M.calls == 3 && g_alloc == g_freed && g_alloc == 5 && g_recycled == 3);
    // 8 (review4 S3-1): a UStaticMeshComponent kind with Nanite data: nothing asked (counted); opted out of Nanite (flags 2): asked;
    //    no Nanite data: asked
    static DPiece N1;
    piece(N1, vt3, 1, {pa}, {pa}, &g_local);
    N1.nanite = true;
    prims[0] = reinterpret_cast<uint8_t*>(&N1);
    setEntry(1, 1);
    M.calls = 0;
    const int nan8 = DaAskEntry(entry);
    const uint64_t nanN = g_dac.nanite;
    N1.flags = 2;
    const int opt8 = DaAskEntry(entry);
    N1.flags = 0, N1.nanite = false;
    const int none8 = DaAskEntry(entry);
    check(nan8 == 0 && nanN == 1 && opt8 == 1 && none8 == 1 && M.calls == 2 && g_dac.nanite == 1);
    // 9 (review4 S3-3): an overlay equal to the material of a slot without a section (last, element 0's vertex factories, params
    //    without bCastShadow): only the section's element asked; no section casts (params equal): the last left too; a normal second
    //    element (params with bCastShadow as element 0's): asked (test 3's P1)
    static DPiece O1;
    piece(O1, vt, 2, {pa, pb}, {pa, pb}, &g_local);
    O1.ovl = true;
    prims[0] = reinterpret_cast<uint8_t*>(&O1);
    M.calls = 0, g_dac.overlay = 0;
    const int ovl9 = DaAskEntry(entry);
    O1.ovl = false, O1.noShadow = true;
    const int amb9 = DaAskEntry(entry);
    O1.noShadow = false;
    const int two9 = DaAskEntry(entry);
    check(ovl9 == 1 && amb9 == 1 && two9 == 2 && M.calls == 4 && g_dac.overlay == 2);
    // 10 (review4 S3-4): another class with UE's SetMaterial shape is asked; the ready read passes over a first piece of a class with its
    //    own SetMaterial and reads from the next piece; four such classes and no UE one: off
    static DPiece S1, S2;
    piece(S1, vt4, 1, {pa}, {pa}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&S1);
    M.calls = 0;
    const int other10 = DaAskEntry(entry);
    piece(S2, vt2, 1, {pa}, {pa}, &g_local);
    prims[0] = reinterpret_cast<uint8_t*>(&S2), prims[1] = reinterpret_cast<uint8_t*>(&P1);
    setEntry(1, 2);
    uint8_t* const ents[1] = {entry};
    const DirectAsk keep = g_da;
    g_da.state = 0, g_da.badSets = 0;
    for (auto& s : g_da.okSet) s = nullptr;
    for (auto& s : g_da.badSet) s = nullptr;
    const bool ready10 = DaReady(ents, 1) && g_da.state == 1 && g_da.badSets == 1;
    g_da.state = 0, g_da.badSets = kDaBadSetsOff - 1;
    for (auto& s : g_da.badSet) s = nullptr;
    prims[1] = reinterpret_cast<uint8_t*>(&S2);
    const bool off10 = !DaReady(ents, 1) && g_da.state == -1;
    g_da = keep;
    check(other10 == 1 && M.calls == 1 && ready10 && off10);
    // 11 (the nanite ask, 2026-12-17): a piece with Nanite data (one slot, one slot name) of a class whose two types are known
    {
        DaAudit au;
        au.ok = true, au.getScene = &FScene, au.scenePlat = &FPlat, au.platWord = &g_platWord, au.useNanite = &FUseNanite;
        au.worldOff = static_cast<uint32_t>(offsetof(DPiece, worldObj)), au.getWorld = &FWorld, au.maskAllowed = &FMask, au.opaqueOrMasked = &FOpaque;
        au.enableOverrides = &g_overOn, au.namesSlot = 0x9F0, au.indexSlot = 0x9E8, au.concSlot = 0x2C8, au.blendSlot = 0x3F0, au.shadeSlot = 0x3F8;
        au.usageSlot = 0x348, au.overSlot = 0x368, au.skyOff = static_cast<uint32_t>(offsetof(Mat, sky)), au.usageId = 0x12, au.slwBit = 10, au.skyMask = 4;
        const DaAudit keepAu = g_da.au;
        g_da.au = au;
        vt3[0x9F0 / 8] = reinterpret_cast<void*>(&FNames), vt3[0x9E8 / 8] = reinterpret_cast<void*>(&FIndex);
        mvt[0x2C8 / 8] = reinterpret_cast<void*>(&FConc), mvt[0x3F0 / 8] = reinterpret_cast<void*>(&FBlend), mvt[0x3F8 / 8] = reinterpret_cast<void*>(&FShade);
        mvt[0x348 / 8] = reinterpret_cast<void*>(&FUsage), mvt[0x368 / 8] = reinterpret_cast<void*>(&FOver);
        g_da.collectCls[0] = {reinterpret_cast<const void*>(&CollectN), 1, &g_nanite, &g_local, g_tImpl};
        static DPiece X, L;
        static Mat O2;
        memset(&O2, 0, sizeof O2), O2.vt = mvt, O2.usage = true;
        piece(X, vt3, 1, {pa}, {pa}, &g_nanite);
        X.nanite = true, X.nNames = 1;
        piece(L, vt, 1, {pa}, {pa}, &g_local);  // a piece without Nanite data: its list shows FLocalVertexFactory with no declaration
        setEntry(1, 1);
        g_dac = DirectCounts{};
        g_alloc = g_freed = 0;
        const auto ask = [&](DPiece& p) {
            prims[0] = reinterpret_cast<uint8_t*>(&p);
            M.calls = 0, M.lastType = nullptr, M.lastDecl = &M, M.lastVn = 0, O2.calls = 0;
            return DaAskEntry(entry);
        };
        // a: the map's material passes the check: asked with the world's Nanite list as it is
        M.usage = true, M.blend = 0;
        const bool a = ask(X) == 1 && M.calls == 1 && M.lastType == &g_nanite && g_dac.nanSame == 1 && g_dac.nanAsked == 1;
        // b (nancover): it fails (no Nanite usage): asked with one entry {fallback, no declaration} when the fallback supports manual
        //    vertex fetch (its flag and the engine's check); the engine's check false, the flag clear or the class's Impl not the one read:
        //    left (fallback needs a declaration); a piece without Nanite data of the class: its world list as it is
        M.usage = false;
        g_tMvfOk = false;
        const bool b1 = ask(X) == 0 && M.calls == 0 && g_dac.nanNoMvf == 1;
        g_tMvfOk = true, g_local.flags = 0;
        const bool b1f = ask(X) == 0 && M.calls == 0 && g_dac.nanNoMvf == 2;
        g_local.flags = 1u << 14, g_da.collectCls[0].impl = &g_tFl;
        const bool b1i = ask(X) == 0 && M.calls == 0 && g_dac.nanNoMvf == 3;
        g_da.collectCls[0].impl = g_tImpl;
        const bool b2 = ask(L) == 1;
        const bool b3 = ask(X) == 1 && M.lastType == &g_local && M.lastDecl == nullptr && M.lastVn == 1 && g_dac.nanToFb == 1;
        // b4: the instanced class's fallback (FInstancedStaticMeshVertexFactory, the flag set): converted the same way; a piece of it without
        //     Nanite data keeps its own list (no FLocalVertexFactory needed)
        g_da.collectCls[0].fbVf = &g_ism;
        X.vf[0] = &g_nanite;
        const bool b4 = ask(X) == 1 && M.lastType == &g_ism && M.lastDecl == nullptr && g_dac.nanToFb == 2;
        static DPiece I;
        piece(I, vt3, 1, {pa}, {pa}, &g_ism);  // vt3: the Nanite class; no Nanite data
        const bool b5 = ask(I) == 1 && M.lastType == &g_ism;
        g_da.collectCls[0].fbVf = &g_local;
        // b6 (review5 S3-1): a class not cached (the cache full): left as another kind, HasValidNaniteData not called
        const DaClass keepCls = g_da.collectCls[0];
        for (int c = 0; c < 12; ++c) g_da.collectCls[c] = {reinterpret_cast<const void*>(static_cast<uintptr_t>(c + 1)), 0, nullptr, nullptr, nullptr};
        const uint64_t ok0 = g_dac.otherKind;
        const bool b6 = ask(X) == 0 && M.calls == 0 && g_dac.otherKind == ok0 + 1;
        for (auto& c : g_da.collectCls) c = {};
        g_da.collectCls[0] = keepCls;
        // b7 (nancover): the name read after the vtable: Nanite's / FLocalVertexFactory's names found; not read (offset 0): nothing matches
        const bool b7 = DaVfIs(&g_nanite, L"Nanite::FVertexFactory") && !DaVfIs(&g_local, L"Nanite::FVertexFactory") && DaVfIs(&g_ism, kIsmName);
        g_da.vfNameOff = 0;
        const bool b7z = !DaVfIs(&g_nanite, L"Nanite::FVertexFactory");
        g_da.vfNameOff = 8;
        // c: the world's list holds the fallback and the map's material passes: Nanite's declaration needed: left
        X.vf[0] = &g_local, M.usage = true;
        const bool c = ask(X) == 0 && M.calls == 0 && g_dac.nanNeedDecl == 1;
        X.vf[0] = &g_nanite;
        // d: masked: not allowed -> fails (converted); allowed through the component's force flag (bit 0) -> passes; the cached world read
        M.blend = 1, g_maskOk = false, g_worldCalls = 0;
        const bool d1 = ask(X) == 1 && M.lastType == &g_local && g_worldCalls == 1;
        X.flags = 1;
        const bool d2 = ask(X) == 1 && M.lastType == &g_nanite;
        X.flags = 0, M.blend = 0;
        // e: Nanite overrides on and the material has one: the audit reads the override, which is asked for (not the map's material)
        g_overOn = 1, M.over = reinterpret_cast<uint8_t*>(&O2), M.usage = false;
        const bool e = ask(X) == 1 && O2.calls == 1 && M.calls == 0 && O2.lastType == &g_nanite;
        g_overOn = 0, M.over = nullptr, M.usage = true;
        // f: a translucent blend, the single-layer-water model or the sky: fails (converted)
        M.blend = 2;
        const bool f1 = ask(X) == 1 && M.lastType == &g_local;
        M.blend = 0, M.models = 1u << 10;
        const bool f2 = ask(X) == 1 && M.lastType == &g_local;
        M.models = 0, M.sky = 4;
        const bool f3 = ask(X) == 1 && M.lastType == &g_local;
        M.sky = 0;
        // g: no slot names: passes whatever the material; UseNanite false: fails
        X.nNames = 0, M.usage = false;
        const bool g1 = ask(X) == 1 && M.lastType == &g_nanite;
        X.nNames = 1, M.usage = true, g_useNan = false;
        const bool g2 = ask(X) == 1 && M.lastType == &g_local;
        g_useNan = true;
        // h: left: a slot name outside the swap's slots; the steps not read; the class's types not read
        X.badIdx = true;
        const uint64_t na0 = g_dac.nanNoAudit;
        const bool h1 = ask(X) == 0 && g_dac.nanNoAudit == na0 + 1;
        X.badIdx = false, g_da.au.ok = false;
        const bool h2 = ask(X) == 0 && g_dac.nanNoAudit == na0 + 2;
        g_da.au.ok = true;
        g_da.collectCls[0] = {reinterpret_cast<const void*>(&CollectN), 1, nullptr, nullptr};
        const bool h3 = ask(X) == 0 && g_dac.nanNoPick == 1 && M.calls == 0;
        check(a && b1 && b1f && b1i && b2 && b3 && b4 && b5 && b6 && b7 && b7z && c && d1 && d2 && e && f1 && f2 && f3 && g1 && g2 && h1 && h2 && h3 && g_alloc == g_freed);
        if (!(a && b1 && b1f && b1i && b2 && b3 && b4 && b5 && b6 && b7 && b7z && c && d1 && d2 && e && f1 && f2 && f3 && g1 && g2 && h1 && h2 && h3 && g_alloc == g_freed))
            printf("    nanite ask cases: b+ %d%d%d%d%d%d%d; a%d b%d%d%d c%d d%d%d e%d f%d%d%d g%d%d h%d%d%d alloc %d/%d\n", b1f, b1i, b4, b5, b6, b7, b7z, a, b1, b2, b3, c, d1, d2, e, f1, f2, f3, g1, g2,
                   h1, h2, h3, g_alloc, g_freed);
        g_da.au = keepAu;
        g_da.collectCls[0] = {reinterpret_cast<const void*>(&CollectN), 1, nullptr, nullptr};
    }
    // 7: not ready (the piece side not read): nothing
    prims[0] = reinterpret_cast<uint8_t*>(&P1);
    setEntry(1, 1);
    g_da.state = -1;
    M.calls = 0;
    check(DaAskEntry(entry) < 0 && M.calls == 0);
    g_daFails = fails;
    g_da = savedDa, g_dac = savedDac;
    g.text = savedText;
}
int TAskE(uint8_t* e)  // the direct ask of one entry, as a fake: counted as a swap and its way back (the scheduler tests 11-16)
{
    TSwapE(e), TRestE(e);
    return 1;
}
volatile uint32_t& g_tFlag = g_tFlags[0];
int g_tBaseOnly = 0, g_tDepthOnly = 0, g_tSwapOnly = 0;  // one picture; no picture but the material swap
int g_tWaterQueued = 0, g_tWaterOff = 0;  // queued water work: done by the first capture; 1 = the count is not known
uint64_t g_tWater = 0;
bool TWater(uint64_t* n)
{
    *n = g_tWater;
    return !g_tWaterOff;
}
const wchar_t* const kTNames[] = {L"", L"WBP_Modern_MapQuestMenu_C", L"ExecuteUbergraph_WBP_Modern_MapQuestMenu", L"TriggerLocalMapMode",
                                  L"QuitLocalMapMode", L"VMapMenuViewModel", L"LocalMapManager", L"ObjectProperty",
                                  L"SceneCaptureComponent2D", L"OtherMenu_C", L"SomeFunction", L"WBP_Modern_MapPage_C",
                                  L"InitializeMap", L"InitializeMapWidget_LocalMap", L"ShowOnlyComponents", L"ShowOnlyActors", L"PrimitiveRenderMode",
                                  L"StaticMeshComponent", L"WaterBodyComponent", L"WaterBody", L"MapPart"};
NameId* TName(NameId* out, const wchar_t* name, int)
{
    *out = NameId{};
    for (uint32_t i = 1; i < sizeof kTNames / sizeof kTNames[0]; ++i)
        if (wcscmp(kTNames[i], name) == 0) out->index = i;
    return out;
}
uint32_t TId(const wchar_t* n)
{
    NameId id;
    return TName(&id, n, 0)->index;
}
void SetName(uint8_t* p, const wchar_t* n)
{
    const NameId id{TId(n), 0};
    memcpy(p + kObjName, &id, 8);
}
void SetPtr(uint8_t* p, size_t off, const void* v) { memcpy(p + off, &v, 8); }
bool g_tNull = false, g_tOpening = true;  // Trigger goes back at its first checks; the map key is opening the menu
int g_tRedrawn = 0;
bool TOpening() { return g_tOpening; }
void TProcess(void*, void*, void*) { ++g_tRedrawn; }
__declspec(noinline) bool TUnder(bool here)  // OpeningByKey with this function's own return address as the "show" call's, or one that is not on the stack
{
    uint8_t* const was = g.s.openRet;
    g.s.openRet = static_cast<uint8_t*>(_ReturnAddress()) + (here ? 0 : 1);
    const bool r = OpeningByKey();
    g.s.openRet = was;
    return r;
}
void TTrigImpl(uint8_t* mgr)
{
    // the game's Trigger: places the components (always), captures unless the stubs see our flag
    if (g_tNull) return;
    ++g_tTrig;
    mgr[0x100] = 1;
    ++mgr[0x101];  // placement counter
    if (uint8_t* const c = Ptr(mgr, kMgrDepth)) c[0x2C0] = g_tMode[0];
    if (uint8_t* const c = Ptr(mgr, kMgrBase)) c[0x2C0] = g_tMode[1];
    const bool d = g_tFlags[1] != GetCurrentThreadId(), b = g_tFlags[2] != GetCurrentThreadId();
    if ((d || b) && g_tWaterQueued) g_tWaterQueued = 0, ++g_tWater;
    if (d && b) ++g_tCap;
    else if (d) ++g_tDepthOnly;
    else if (b) ++g_tBaseOnly;
    else if (g_tFlags[3] == GetCurrentThreadId()) ++g_tBare;
    else if (g_tFlag == GetCurrentThreadId()) ++g_tPlace;
    else ++g_tSwapOnly;
}
int TDrawn(const uint8_t* comp) { return !comp ? -1 : g.piecesMgr && g.piecesMgr[0x100] ? g_tDrawnSwapped : g_tDrawn; }
void TQuitImpl(uint8_t* mgr)
{
    ++g_tQuit;
    mgr[0x100] = 0;
}
void TOrigTrig(uint8_t* ctx, uint8_t* stack, void*)
{
    ++g_tOrigTrig;
    Finish(stack);
    TTrigImpl(ctx);
}
void TOrigQuit(uint8_t* ctx, uint8_t* stack, void*)
{
    Finish(stack);
    TQuitImpl(ctx);
}
void TOrigRead(uint8_t*, uint8_t*, void*) { ++g_tRead; }
int g_tInit = 0;
void TOrigInit(uint8_t* ctx, uint8_t*, void*)
{
    // the game's InitializeMapWidget_LocalMap: lay-out work, the manager's Trigger through the patched call, its Quit as is
    ++g_tInit;
    InitTrig(ctx);
    TQuitImpl(ctx);
}
uint64_t TNow() { return g_tNow; }
void* TPc() { return g_tPc; }
// the stub test's game functions
int g_sSwap = 0, g_sCap = 0;
void SSwap(uint8_t*) { ++g_sSwap; }
void SCap(uint8_t*) { ++g_sCap; }
}  // namespace

int MapLocalCaptureTestStubs()
{
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!mem) return 1;
    static volatile uint32_t flags[4] = {};
    volatile uint32_t& flag = flags[0];
    const size_t a = BuildStub(mem, &flag, reinterpret_cast<const void*>(&SSwap), true);
    const size_t b = BuildStub(mem + 64, &flag, reinterpret_cast<const void*>(&SCap), false);
    DWORD old;
    VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    using Fn = void (*)(uint8_t*);
    const Fn swap = reinterpret_cast<Fn>(mem), cap = reinterpret_cast<Fn>(mem + 64);
    alignas(16) uint8_t prim[0x100] = {};
    int fails = 0, step = 0;
    auto check = [&](bool ok) {
        if (!ok) fails |= 1 << step;
        ++step;
    };
    check(a <= 64 && b <= 64);
    g_sSwap = g_sCap = 0;
    flag = 0;  // 1: no flag: both go to the game's functions
    swap(prim);
    cap(prim);
    check(g_sSwap == 1 && g_sCap == 1);
    flag = GetCurrentThreadId();  // 2: our flag, this thread: CaptureScene returns; a never-swapped primitive is swapped
    swap(prim);
    cap(prim);
    check(g_sSwap == 2 && g_sCap == 1);
    prim[kSwappedAt] = 1;  // 3: ... an already swapped one returns
    swap(prim);
    check(g_sSwap == 2);
    flag = GetCurrentThreadId() + 4;  // 4: the flag of another thread: both go to the game's functions
    swap(prim);
    cap(prim);
    check(g_sSwap == 3 && g_sCap == 2);
    flag = 0;
    flags[3] = GetCurrentThreadId();  // 5: no swap at all for this thread, swapped before or not; the captures do not look at it
    swap(prim);
    prim[kSwappedAt] = 0;
    swap(prim);
    cap(prim);
    const bool none = g_sSwap == 3 && g_sCap == 3;
    flags[3] = GetCurrentThreadId() + 4;
    swap(prim);
    check(none && g_sSwap == 4);
    flags[3] = 0;
    VirtualFree(mem, 0, MEM_RELEASE);
    return fails;
}
int MapLocalCaptureTestLogic()
{
    int fails = 0, step = 0;
    auto check = [&](bool ok) {
        if (!ok) fails |= 1 << (step < 30 ? step : 30);
        ++step;
    };
    // objects: menu class, ubergraph function (+ script), the menu, the view model (+ its class), the manager (+ class),
    // two capture components (+ class), the pawn and its root, a player controller (+ class) and the FProperties
    static Fake menuCls, uber, menu, vmCls, vm, mgrCls, mgr, capCls, depth, base, pawn, root, pcCls, pc, trigFn, quitFn, otherCls, other,
        pageCls, initMap, page, initFn;
    static uint8_t propPage[0x60];
    static uint8_t initScript[kInitScript];
    static uint8_t propVm[0x60], propMgr[0x60], objPropCls[16];
    static uint8_t script[2100];
    static float posX = 1000.0f, posY = 2000.0f, ang = 0.0f;
    static uint8_t angOn = 0;
    static uint8_t stack[0x40];
    static uint8_t* comps[4] = {};  // Trigger's own list (the manager's +0xF0): four empty entries
    for (Fake* f : {&menuCls, &uber, &menu, &vmCls, &vm, &mgrCls, &mgr, &capCls, &depth, &base, &pawn, &root, &pcCls, &pc, &trigFn, &quitFn,
                    &otherCls, &other, &pageCls, &initMap, &page, &initFn})
        memset(f->mem, 0, sizeof f->mem);
    memset(initScript, 0x0B, sizeof initScript);  // EX_Nothing filler
    memset(script, 0, sizeof script);
    SetName(menuCls.mem, L"WBP_Modern_MapQuestMenu_C");
    SetName(uber.mem, L"ExecuteUbergraph_WBP_Modern_MapQuestMenu");
    SetPtr(uber.mem, kObjOuter, menuCls.mem);
    SetPtr(uber.mem, kStructScript, script);
    const int32_t sn = sizeof script;
    memcpy(uber.mem + kStructScript + 8, &sn, 4);
    SetPtr(menu.mem, kObjClass, menuCls.mem);
    SetName(trigFn.mem, L"TriggerLocalMapMode");
    SetName(quitFn.mem, L"QuitLocalMapMode");
    for (int k = 0; k < 3; ++k) {
        for (int t = 0; t < 2; ++t) {
            const int32_t at = t ? kQuitAt[k] : kTrigAt[k];
            script[at - 9] = kExFinalFunction;
            const void* fn = t ? quitFn.mem : trigFn.mem;
            memcpy(script + at - 8, &fn, 8);
            script[at] = kExEndParms;
        }
    }
    // properties: VMapMenuViewModel on the menu class at +0x300, LocalMapManager on the PC class at +0x310
    memset(propVm, 0, sizeof propVm);
    memset(propMgr, 0, sizeof propMgr);
    const NameId objPropName{TId(L"ObjectProperty"), 0};
    memcpy(objPropCls, &objPropName, 8);
    SetPtr(propVm, kFieldClass, objPropCls);
    SetPtr(propMgr, kFieldClass, objPropCls);
    const NameId vmn{TId(L"VMapMenuViewModel"), 0}, mgn{TId(L"LocalMapManager"), 0};
    memcpy(propVm + kFieldName, &vmn, 8);
    memcpy(propMgr + kFieldName, &mgn, 8);
    const int32_t vmOff = 0x300, mgrOff = 0x310;
    memcpy(propVm + kPropOffset, &vmOff, 4);
    memcpy(propMgr + kPropOffset, &mgrOff, 4);
    SetPtr(menuCls.mem, kStructProps, propVm);
    SetName(vmCls.mem, L"VMapMenuViewModel");
    SetPtr(vm.mem, kObjClass, vmCls.mem);
    SetPtr(menu.mem, vmOff, vm.mem);
    SetName(mgrCls.mem, L"LocalMapManager");
    SetPtr(mgr.mem, kObjClass, mgrCls.mem);
    SetName(mgr.mem, L"LocalMapManager");
    SetName(capCls.mem, L"SceneCaptureComponent2D");
    SetPtr(depth.mem, kObjClass, capCls.mem);
    SetPtr(base.mem, kObjClass, capCls.mem);
    SetPtr(mgr.mem, kMgrDepth, depth.mem);
    SetPtr(mgr.mem, kMgrBase, base.mem);
    SetPtr(mgr.mem, kMgrComps, comps);
    const int32_t nc = 4;
    memcpy(mgr.mem + kMgrCompNum, &nc, 4);
    SetPtr(mgr.mem, kMgrPawn, pawn.mem);
    SetPtr(pawn.mem, kPawnRoot, root.mem);
    SetPtr(pcCls.mem, kStructProps, propMgr);
    SetPtr(pc.mem, kObjClass, pcCls.mem);
    SetPtr(pc.mem, mgrOff, mgr.mem);
    SetName(otherCls.mem, L"OtherMenu_C");
    SetPtr(other.mem, kObjClass, otherCls.mem);
    // the map page: class with its own VMapMenuViewModel property (+0x320, the same view model), InitializeMap's script with
    // the InitializeMapWidget_LocalMap call at +955
    SetName(pageCls.mem, L"WBP_Modern_MapPage_C");
    memset(propPage, 0, sizeof propPage);
    SetPtr(propPage, kFieldClass, objPropCls);
    memcpy(propPage + kFieldName, &vmn, 8);
    const int32_t pageVmOff = 0x320;
    memcpy(propPage + kPropOffset, &pageVmOff, 4);
    SetPtr(pageCls.mem, kStructProps, propPage);
    SetPtr(page.mem, kObjClass, pageCls.mem);
    SetPtr(page.mem, pageVmOff, vm.mem);
    SetName(initMap.mem, L"InitializeMap");
    SetPtr(initMap.mem, kObjOuter, pageCls.mem);
    SetPtr(initMap.mem, kStructScript, initScript);
    const int32_t isn = kInitScript;
    memcpy(initMap.mem + kStructScript + 8, &isn, 4);
    SetName(initFn.mem, L"InitializeMapWidget_LocalMap");
    initScript[kInitAt - 9] = kExFinalFunction;
    const void* inf = initFn.mem;
    memcpy(initScript + kInitAt - 8, &inf, 8);
    initScript[kInitAt] = kExLocalVariable;
    initScript[kInitAt + 9] = kExEndParms;

    // the module's state, faked
    const State saved = g;
    const uint32_t savedGt = g_gt.load();
    g = State{};
    g_testing = true;
    g_gt.store(0);
    g_pending.store(false);
    g.fname = &TName;
    g.trigImpl = &TTrigImpl;
    g.quitImpl = &TQuitImpl;
    g.askEntry = &TAskE;
    g.origTrig = &TOrigTrig;
    for (int i = 0; i < kReads; ++i) g.origRead[i] = &TOrigRead;
    g.origInit = &TOrigInit;
    g.getPc = &TPc;
    g.now = &TNow;
    g.water = &TWater;
    g.placeFlag = g_tFlags;
    g.s.posX = &posX;
    g.s.posY = &posY;
    g.s.angOn = &angOn;
    g.s.ang = &ang;
    g.s.pageOff = 0xE0;
    g_tPc = pc.mem;
    g_tNow = 1000;
    auto call = [&](bool trig, uint8_t* obj, const Fake& node, int32_t at) {
        memset(stack, 0, sizeof stack);
        SetPtr(stack, kFrameObject, obj);
        SetPtr(stack, kFrameNode, node.mem);
        SetPtr(stack, kFrameCode, script + at);
        if (trig) TrigExec(mgr.mem, stack, nullptr);
        else TOrigQuit(mgr.mem, stack, nullptr);  // Quit is not hooked: the game's runs
        return Ptr(stack, kFrameCode) == script + at + 1;  // P_FINISH done (by the original)
    };
    auto read = [&](int i) { kReadHook[i](nullptr, stack, nullptr); };
    auto reset = [&]() { g_tTrig = g_tPlace = g_tCap = g_tQuit = g_tOrigTrig = g_tRead = 0; };
    auto pairOpen = [&](int k) { return call(true, menu.mem, uber, kTrigAt[k]) && call(false, menu.mem, uber, kQuitAt[k]); };
    auto init = [&](uint8_t* obj, int32_t at) {
        memset(stack, 0, sizeof stack);
        SetPtr(stack, kFrameObject, obj);
        SetPtr(stack, kFrameNode, initMap.mem);
        SetPtr(stack, kFrameCode, initScript + at);
        InitExec(mgr.mem, stack, nullptr);
    };
    auto openWith = [&](int k) {  // a map open: the two set-up pairs (frame A), then the BP's pair
        init(page.mem, kInitAt);
        init(page.mem, kInitAt);
        return pairOpen(k);
    };
    auto pending = [] { return g_pending.load(); };

    // 1: keys off: everything passes through (set-up pairs and BP pairs), a read runs nothing
    SetMapLocalCapture(0);
    vm.mem[0xE0] = kPageWorld;
    reset();
    g_tInit = 0;
    check(openWith(0) && g_tInit == 2 && g_tTrig == 3 && g_tCap == 3 && g_tQuit == 3 && g_tOrigTrig == 1);
    read(0);
    check(g_tRead == 1 && g_tTrig == 3);
    // 2: lazy, world page: every Trigger of the open places the components without capturing; every Quit runs; pending
    SetMapLocalCapture(1);
    reset();
    mgr.mem[0x101] = 0;
    check(openWith(0) && g_tTrig == 3 && g_tPlace == 3 && g_tCap == 0 && g_tQuit == 3 && g_tOrigTrig == 1 && pending() &&
          mgr.mem[0x100] == 0 && mgr.mem[0x101] == 3 && g_tFlag == 0);
    check(g_gt.load() == GetCurrentThreadId());  // latched by the identified call
    // 3: the menu closes without the local page; the next world open: placement-only again, still one pending
    check(openWith(0) && g_tCap == 0 && g_tPlace == 6 && pending());
    // 4: switch to the local page: the Sobel read runs one full pair first; the BP's switch pair then places only (S2-1)
    vm.mem[0xE0] = 0;
    reset();
    read(0);
    check(g_tCap == 1 && g_tQuit == 1 && g_tRead == 1 && !pending() && g.readRunMgr == mgr.mem);
    g_tNow += 400;
    check(pairOpen(1) && g_tOrigTrig == 1 && g_tPlace == 1 && g_tCap == 1 && g_tQuit == 2 && !g.readRunMgr);
    read(0);
    check(g_tTrig == 2 && g_tRead == 2);  // nothing pending: the read alone
    // 5: a second switch pair without our pair at its read runs in full
    check(pairOpen(1) && g_tCap == 2);
    // 6: a switch to the world page: placement-only, pending again; a mod's read of the base colour: our pair first
    vm.mem[0xE0] = kPageWorld;
    reset();
    check(pairOpen(2) && g_tPlace == 1 && g_tCap == 0 && pending());
    read(4);
    check(g_tCap == 1 && !pending());
    // 7: the switch pair long after our pair at the read (over 2 s): runs in full
    vm.mem[0xE0] = kPageWorld;
    check(pairOpen(2) && pending());
    vm.mem[0xE0] = 0;
    reset();
    read(0);
    g_tNow += kSwitchMs + 1;
    check(pairOpen(1) && g_tCap == 2 && g_tPlace == 0);
    // 8: lazy, an open on the local page: every pair runs as in the game, a read runs nothing
    reset();
    check(openWith(0) && g_tCap == 3 && g_tPlace == 0 && g_tQuit == 3);
    read(0);
    check(g_tCap == 3 && g_tRead == 1);
    // 9: another caller of Trigger (a mod's menu class) and an unknown place pass through, also on the world page
    vm.mem[0xE0] = kPageWorld;
    reset();
    check(call(true, other.mem, uber, kTrigAt[0]) && call(false, other.mem, uber, kQuitAt[0]) && g_tCap == 1);
    script[700 - 9] = kExFinalFunction;
    const void* tf = trigFn.mem;
    memcpy(script + 700 - 8, &tf, 8);
    script[700] = kExEndParms;
    check(call(true, menu.mem, uber, 700) && g_tCap == 2 && !pending());
    // 10: another caller of InitializeMapWidget_LocalMap (another class, another place): its pairs run on the world page
    reset();
    init(other.mem, kInitAt);
    init(page.mem, kInitAt + 1);
    check(g_tCap == 2 && g_tQuit == 2 && !pending());
    // 11: an unreadable page (no view model on the menu or the page) passes through
    SetPtr(menu.mem, vmOff, nullptr);
    SetPtr(page.mem, pageVmOff, nullptr);
    reset();
    check(openWith(0) && g_tCap == 3 && !pending());
    SetPtr(menu.mem, vmOff, vm.mem);
    SetPtr(page.mem, pageVmOff, vm.mem);
    // 12: pending, no manager known and no player controller: no pair, the read passes; the controller's property finds it
    reset();
    check(openWith(0) && pending());
    g.mgr = nullptr;
    g_tPc = nullptr;
    read(0);
    check(g_tCap == 0 && g_tRead == 1 && pending());
    g_tPc = pc.mem;
    read(0);
    check(g_tCap == 1 && g.mgr == mgr.mem && !pending());
    // 13: a live switch to 0 while pending: the next read still runs the pair
    reset();
    check(openWith(0) && pending());
    SetMapLocalCapture(0);
    read(0);
    check(g_tCap == 1 && !pending());
    // 14: threads: once latched, a call from another thread passes (full pair); before a latch, an unidentified call from
    // another thread passes without latching, and the first identified call latches its own thread
    SetMapLocalCapture(1);
    reset();
    {
        std::thread t([&] { call(true, menu.mem, uber, kTrigAt[0]); });
        t.join();
    }
    check(g_tCap == 1 && g_tPlace == 0 && !pending());
    g_gt.store(0);
    {
        std::thread t([&] { call(true, other.mem, uber, kTrigAt[0]); });
        t.join();
    }
    check(g_tCap == 2 && g_gt.load() == 0);
    check(call(true, menu.mem, uber, kTrigAt[0]) && g_tPlace == 1 && g_gt.load() == GetCurrentThreadId() && pending());
    read(0);
    // 16: a live switch to 0 while pending, then the game's own full pairs (a local-page open): they clear pending, so the
    // read runs no extra pair (review 2 S3-1)
    vm.mem[0xE0] = kPageWorld;
    check(openWith(0) && pending());
    SetMapLocalCapture(0);
    vm.mem[0xE0] = 0;
    reset();
    check(openWith(0) && g_tCap == 3 && !pending());
    read(0);
    check(g_tCap == 3 && g_tRead == 1);
    SetMapLocalCapture(0);
    vm.mem[0xE0] = kPageWorld;
    check(pairOpen(0) && !pending());  // keys off, nothing pending: pass
    // 17: a Trigger or read re-entered from inside a placement-only Trigger runs as in the game (captures taken, flag
    // cleared for it and put back after, no state change); the outer one stays placement-only (review 2 S3-2)
    SetMapLocalCapture(1);
    reset();
    {
        const uint64_t nested0 = g_st.nested.load();
        int innerCap = -1;
        PlaceOnly([&] {
            TTrigImpl(mgr.mem);                                   // the outer Trigger's body: placement only
            call(true, menu.mem, uber, kTrigAt[0]);               // re-entered BP Trigger
            innerCap = g_tCap;
            check(g_tFlag == GetCurrentThreadId());               // flag put back for the rest of the outer Trigger
            InitTrig(mgr.mem);                                    // re-entered set-up Trigger
            g_pending.store(true);
            read(0);                                              // re-entered read: the pair stays owed
            check(g_pending.load() && g_tQuit == 0);
            g_pending.store(false);
        });
        check(innerCap == 1 && g_tCap == 2 && g_tPlace == 1 && g_tFlag == 0 && g_st.nested.load() == nested0 + 2);
    }
    // 18: MapLocalCaptureOnce, an open on the local page: the first set-up pair places only, the second runs in full, the activation
    // pair takes the colour picture alone; its depth picture comes in the first calm frame from the fourth on, once
    {
        SetMapLocalCapture(0);
        SetMapLocalCaptureOnce(1);
        vm.mem[0xE0] = 0;
        g.freezeKnown = true;
        auto owed = [] { return g_owed.load(); };
        auto zero = [&] { reset(), g_tBaseOnly = g_tDepthOnly = g_tSwapOnly = 0; };
        auto settle = [&] { g_pending.store(false), g_owed.store(false), g.setupSkipped = g.setupDone = false; };
        auto setup = [&](int n, uint64_t f) {
            MapLocalCaptureStep(true, f, 10, true);
            for (int i = 0; i < n; ++i) init(page.mem, kInitAt);
        };
        auto end = [&](uint64_t f, double busy = 10, bool room = true) { MapLocalCaptureStep(false, f, busy, room); };
        settle(), zero();
        setup(2, 500);
        check(g_tSwapOnly == 1 && g_tPlace == 0 && g_tCap == 1 && g_tQuit == 2 && !pending() && g_tFlags[0] + g_tFlags[1] + g_tFlags[2] == 0);
        end(500);
        check(g_tCap == 1 && pairOpen(0) && g_tBaseOnly == 1 && g_tCap == 1 && owed() && !pending());
        end(501), end(502), end(503);
        const bool early = g_tDepthOnly == 0;
        end(504, 19), end(505, 10, false), end(506, -1);
        const bool busy = g_tDepthOnly == 0 && owed();
        end(507), end(508);
        check(early && busy && g_tDepthOnly == 1 && g_tBaseOnly == 1 && g_tCap == 1 && !owed() && g_tQuit == 4 &&
              g_tFlags[0] + g_tFlags[1] + g_tFlags[2] == 0);
        // 19: a third set-up pair in the same run runs in full; a single one: the pair at the run's end; a read in between: the pair first
        settle(), zero();
        setup(3, 600), end(600);
        const bool three = g_tSwapOnly == 1 && g_tCap == 2 && !pending();
        zero();
        setup(1, 601);
        const bool waits = g_tSwapOnly == 1 && g_tCap == 0 && pending();
        end(601);
        const bool late = g_tCap == 1 && !pending() && !g.setupSkipped;
        zero();
        setup(1, 602), read(0);
        const bool first = g_tCap == 1 && !pending();
        init(page.mem, kInitAt), end(602);
        check(three && waits && late && first && g_tCap == 2);
        // 20: the owed depth picture at a read, once; the map closed first: dropped; a full pair (the switch pair) settles it
        settle(), zero();
        check(pairOpen(0) && owed());
        read(0), read(0);
        const bool atRead = g_tDepthOnly == 1 && !owed() && g_tCap == 0;
        check(pairOpen(0) && owed());
        g_testFrozen = false;
        end(700);
        g_testFrozen = true;
        const bool closed = !owed() && g_tDepthOnly == 1;
        check(pairOpen(0) && owed() && pairOpen(1) && !owed() && g_tCap == 1);
        // 21: not left out: outside a pairing run, the step not running, the menu freeze not readable, the world page, the key off
        settle(), zero();
        end(800), init(page.mem, kInitAt);
        const bool outside = g_tCap == 1 && g_tPlace + g_tSwapOnly == 0;
        g_tNow += 2000;
        bool full = pairOpen(0) && g_tCap == 2 && !owed();
        end(801);
        g.freezeKnown = false;
        full = full && pairOpen(0) && g_tCap == 3 && !owed();
        g.freezeKnown = true;
        vm.mem[0xE0] = kPageWorld;
        setup(2, 802), end(802);
        full = full && pairOpen(0) && g_tCap == 6 && g_tPlace + g_tSwapOnly == 0;
        vm.mem[0xE0] = 0;
        SetMapLocalCaptureOnce(0);
        setup(2, 803), end(803);
        full = full && pairOpen(0) && g_tCap == 9 && g_tBaseOnly == 0;
        check(atRead && closed && outside && full);
        // 22: together with MapLocalCaptureLazy: the world page as there, the local page as here; switched off while owed: still taken
        SetMapLocalCapture(1), SetMapLocalCaptureOnce(1);
        settle(), zero();
        vm.mem[0xE0] = kPageWorld;
        setup(2, 900), end(900);
        const bool world = pairOpen(0) && g_tPlace == 3 && g_tCap == 0 && pending();
        vm.mem[0xE0] = 0;
        read(0);
        settle(), zero();
        setup(2, 901), end(901);
        const bool local = pairOpen(0) && g_tSwapOnly == 1 && g_tPlace == 0 && g_tCap == 1 && g_tBaseOnly == 1 && owed();
        SetMapLocalCapture(0), SetMapLocalCaptureOnce(0);
        end(910);
        check(world && local && g_tDepthOnly == 1 && !owed());
        // 23: the placement number: the same placement, a moved component, another width, no manager
        const uint64_t p0 = MapLocalPlacement();
        const bool same = p0 && p0 == MapLocalPlacement();
        base.mem[kCompToWorld + 0x28] ^= 1;
        const bool moved = MapLocalPlacement() != p0;
        base.mem[kCompToWorld + 0x28] ^= 1;
        depth.mem[kCompOrtho] ^= 1;
        const bool width = MapLocalPlacement() != p0;
        depth.mem[kCompOrtho] ^= 1;
        g.mgr = nullptr, g_tPc = nullptr;
        const bool none = MapLocalPlacement() == 0;
        g_tPc = pc.mem;
        check(same && moved && width && none && MapLocalPlacement() == p0);
        // 24: queued water work ran in the kept capture: the set-up gets its two pairs, the activation both pictures at once and nothing is
        // owed; work done elsewhere (no capture of ours) changes nothing; its count not known: every pair as in the game
        SetMapLocalCapture(0), SetMapLocalCaptureOnce(1);
        settle(), zero();
        g_tWaterQueued = 1;
        setup(2, 950), end(950);
        const bool twoPairs = g_tSwapOnly == 1 && g_tCap == 2 && g_tQuit == 3 && !pending();
        g_tWaterQueued = 1;
        const bool both = pairOpen(0) && g_tBaseOnly == 1 && g_tCap == 3 && g_tQuit == 5 && !owed() && !pending();
        settle(), zero();
        ++g_tWater;
        setup(2, 951), end(951);
        ++g_tWater;
        const bool none2 = pairOpen(0) && g_tCap == 1 && g_tBaseOnly == 1 && owed();
        settle(), zero();
        g_tWaterOff = 1;
        setup(2, 952), end(952);
        const bool unknown = pairOpen(0) && g_tCap == 3 && g_tSwapOnly + g_tBaseOnly == 0 && !owed();
        g_tWaterOff = 0;
        SetMapLocalCaptureOnce(0);
        check(twoPairs && both && none2 && unknown);
        // MapLocalCaptureInsideLater: its own result (MapLocalCaptureTestInside)
        g_insideFails = 0;
        {
            int in = 0;
            auto icheck = [&](bool ok) {
                if (!ok) g_insideFails |= 1 << in;
                ++in;
            };
            static Fake inWorld, game, sub, level, meshCls, waterCls, bodyCls, mesh, water, body, mapPart;
            for (Fake* f : {&inWorld, &game, &sub, &level, &meshCls, &waterCls, &bodyCls, &mesh, &water, &body, &mapPart}) memset(f->mem, 0, sizeof f->mem);
            static uint8_t props[3][0x60];
            static int32_t list[3][2];
            memset(props, 0, sizeof props);
            const wchar_t* const pn[3] = {L"ShowOnlyComponents", L"ShowOnlyActors", L"PrimitiveRenderMode"};
            const int32_t po[3] = {0x2E8, 0x2F8, 0x2C0};
            for (int i = 0; i < 3; ++i) {
                const NameId n{TId(pn[i]), 0};
                memcpy(props[i] + kFieldName, &n, 8);
                memcpy(props[i] + kPropOffset, &po[i], 4);
                if (i < 2) SetPtr(props[i], kFieldNext, props[i + 1]);
            }
            SetPtr(capCls.mem, kStructProps, props[0]);
            SetName(meshCls.mem, L"StaticMeshComponent"), SetName(waterCls.mem, L"WaterBodyComponent"), SetName(bodyCls.mem, L"WaterBody");
            SetPtr(mesh.mem, kObjClass, meshCls.mem), SetPtr(water.mem, kObjClass, waterCls.mem), SetPtr(body.mem, kObjClass, bodyCls.mem);
            g_tObj[0] = mesh.mem, g_tObj[1] = nullptr, g_tObj[2] = water.mem, g_tObj[3] = nullptr;
            list[0][0] = 0, list[1][0] = 1, list[2][0] = 0;  // a mesh, one that is gone, a mesh
            const int32_t three3 = 3, zeroN = 0, oneN = 1;
            for (Fake* c : {&depth, &base}) SetPtr(c->mem, 0x2E8, list), memcpy(c->mem + 0x2F0, &three3, 4), memcpy(c->mem + 0x300, &zeroN, 4);
            g.drawn = &TDrawn, g_tDrawn = g_tDrawnSwapped = 1;
            g_pieces.clear();
            SetName(mapPart.mem, L"MapPart"), SetPtr(mapPart.mem, kObjOuter, pageCls.mem);
            memcpy(mapPart.mem + kStructScript + 8, &kMapPartScript, 4);
            g_tSub = sub.mem;
            g.s.placeWorld = 0xB0, g.s.placeGame = 0x1B8, g.s.placeLevel = 0x78, g.s.placeByte = 0xBB;
            g.s.placeFn = reinterpret_cast<uint8_t*>(&TPlace);
            SetPtr(mgr.mem, 0xB0, inWorld.mem), SetPtr(inWorld.mem, 0x1B8, game.mem), SetPtr(sub.mem, 0x78, level.mem);
            g.weak = &TWeak;
            g.opening = &TOpening, g.processEvent = &TProcess, g_tRedrawn = 0;
            g.listCls = nullptr;
            g_tMode[0] = g_tMode[1] = 2;
            g_testFrozen = true;
            vm.mem[0xE0] = 0;
            SetMapLocalCapture(0), SetMapLocalCaptureInsideLater(1);
            auto clear = [&] { settle(), zero(), g_tBare = 0, g.moved = g.movedRead = false, g_redraw.store(0), g_tTrig = 0; };
            auto noFlags = [] { return g_tFlags[0] + g_tFlags[1] + g_tFlags[2] + g_tFlags[3] == 0; };
            auto ownRead = [&] {
                memset(stack, 0, sizeof stack);
                SetPtr(stack, kFrameObject, page.mem), SetPtr(stack, kFrameNode, mapPart.mem);
                read(0);
            };
            auto stock = [&](uint64_t f) {  // an open whose set-up runs as in the game, nothing left for the frame's end
                clear(), MapLocalCaptureEdge(true), setup(2, f), end(f);
                return g_tBare == 0 && g_tCap == 2 && g_tQuit == 2 && !g.moved && !pending() && MapLocalCaptureEdge(true) == 0 && g_tCap == 2;
            };
            // 1: no edge seen yet: as in the game; then both set-up Triggers place only, the one pair comes at the frame's end, once; the
            // activation pair as in the game
            clear(), setup(2, 1000), end(1000);
            const bool first2 = g_tCap == 2 && g_tBare == 0;
            MapLocalCaptureEdge(true), clear();
            setup(2, 1001);
            const bool bare = g_tBare == 2 && g_tCap == 0 && g_tQuit == 2 && pending() && g.moved && mgr.mem[0x100] == 0;
            end(1001);
            icheck(first2 && bare && g_tCap == 0 && noFlags());
            MapLocalCaptureEdge(true);
            const bool one = g_tCap == 1 && g_tQuit == 3 && g_tBare == 2 && !pending() && !g.moved;
            MapLocalCaptureEdge(true), ownRead();
            icheck(one && g_tCap == 1 && pairOpen(0) && g_tCap == 2 && g_tQuit == 4 && noFlags());
            // 2: an exterior, a level that cannot be read, no subsystem: as in the game
            level.mem[0xBB] = 1;
            bool same2 = stock(1010);
            level.mem[0xBB] = 0;
            SetPtr(sub.mem, 0x78, nullptr), same2 = stock(1011) && same2, SetPtr(sub.mem, 0x78, level.mem);
            g_tSub = nullptr, same2 = stock(1012) && same2, g_tSub = sub.mem;
            icheck(same2);
            // 3: water in the list (by its class, by its owner), a list of actors, an empty one: as in the game
            const uint64_t wet = g_st.insideWater.load(), odd = g_st.insideStock.load();
            list[2][0] = 2;
            bool water2 = stock(1020);
            list[2][0] = 0;
            SetPtr(mesh.mem, kObjOuter, body.mem), water2 = stock(1021) && water2, SetPtr(mesh.mem, kObjOuter, nullptr);
            const bool counted = g_st.insideWater.load() == wet + 4;
            memcpy(base.mem + 0x300, &oneN, 4), water2 = stock(1022) && water2, memcpy(base.mem + 0x300, &zeroN, 4);
            memcpy(depth.mem + 0x2F0, &zeroN, 4), water2 = stock(1023) && water2, memcpy(depth.mem + 0x2F0, &three3, 4);
            icheck(water2 && counted && g_st.insideStock.load() == odd + 4);
            // 4: outside a pairing run, the frame's end not seen for a second, the water count not known, the world page, the key off
            clear(), MapLocalCaptureEdge(true), end(1030), init(page.mem, kInitAt);
            bool not4 = g_tCap == 1 && g_tBare == 0;
            g_tNow += 1001;
            clear(), setup(2, 1031), end(1031);
            not4 = not4 && g_tCap == 2 && g_tBare == 0;
            g_tWaterOff = 1, not4 = stock(1032) && not4, g_tWaterOff = 0;
            vm.mem[0xE0] = kPageWorld, not4 = stock(1033) && not4, vm.mem[0xE0] = 0;
            SetMapLocalCaptureInsideLater(0), not4 = stock(1034) && not4, SetMapLocalCaptureInsideLater(1);
            icheck(not4);
            // 5: an opening that is not split: the page's own outline pass before the frame's end waits for nothing and is drawn again after it
            clear(), MapLocalCaptureEdge(true), setup(2, 1040), ownRead(), end(1040);
            const bool waits5 = g_tCap == 0 && g.movedRead && g_tRead == 1;
            MapLocalCaptureEdge(true);
            const bool pair5 = g_tCap == 1 && g_redraw.load() > 0;
            ownRead();
            icheck(waits5 && pair5 && g_redraw.load() == 0 && g_tCap == 1 && !g.insideOff);
            // 6: ... someone else's read before it: the pair right there, none at the frame's end
            clear(), setup(2, 1050), memset(stack, 0, sizeof stack), read(0);
            const bool there = g_tCap == 1 && !g.moved && !pending();
            end(1050), MapLocalCaptureEdge(true);
            clear(), setup(2, 1051), ownRead(), read(3);  // ... after the page's own pass: that one is awaited again too
            const bool again6 = g_redraw.load() > 0 && !g.movedRead;
            MapLocalCaptureEdge(true), ownRead();
            icheck(there && again6 && g_tCap == 1 && g_redraw.load() == 0 && !g.readRunMgr);
            // 7: the key switched off in between: still taken; another or no manager: nothing taken, nothing owed
            clear(), setup(2, 1060), SetMapLocalCaptureInsideLater(0), end(1060), MapLocalCaptureEdge(true), SetMapLocalCaptureInsideLater(1);
            const bool off7 = g_tCap == 1 && !pending();
            clear(), setup(2, 1061), end(1061);
            g.mgr = nullptr, g_tPc = nullptr;
            MapLocalCaptureEdge(true);
            g_tPc = pc.mem;
            icheck(off7 && g_tCap == 0 && !pending() && !g.moved);
            // 8: queued water work in the moved pair: once more
            clear(), setup(2, 1070), end(1070), g_tWaterQueued = 1, MapLocalCaptureEdge(true);
            icheck(g_tCap == 2 && g_tQuit == 4 && !pending());
            // 9: with MapLocalCaptureOnce and MapLocalCaptureLazy on: the set-up as here, the activation's depth picture as there
            SetMapLocalCapture(1), SetMapLocalCaptureOnce(1);
            clear(), setup(2, 1080), end(1080), MapLocalCaptureEdge(true);
            const bool both9 = g_tBare == 2 && g_tCap == 1 && g_tSwapOnly == 0 && pairOpen(0) && g_tBaseOnly == 1 && owed();
            end(1090);
            SetMapLocalCapture(0), SetMapLocalCaptureOnce(0);
            icheck(both9 && g_tDepthOnly == 1 && !owed() && noFlags());
            // 10: two opens one after the other: one pair each
            clear(), setup(2, 1100), end(1100), MapLocalCaptureEdge(true), setup(2, 1101), end(1101), MapLocalCaptureEdge(true);
            icheck(g_tCap == 2 && g_tBare == 4 && !pending() && !g.moved);
            // 11: the outlines not drawn again: the map closed meanwhile, or on the world page in the end: nothing to do; still open: after three
            // whole frames (each the cap hook's call and FrameRun's) the page's own pass is run, once; the key stays on in all of them
            auto frame = [] { MapLocalCaptureEdge(false), MapLocalCaptureEdge(true); };
            clear(), setup(2, 1110), ownRead(), MapLocalCaptureEdge(true);
            g_testFrozen = false, frame(), g_testFrozen = true;
            bool fine = g_redraw.load() == 0;
            clear(), setup(2, 1111), ownRead(), MapLocalCaptureEdge(true);
            vm.mem[0xE0] = kPageWorld, frame(), vm.mem[0xE0] = 0;
            fine = fine && g_redraw.load() == 0;
            frame(), frame(), frame();
            fine = fine && g_tRedrawn == 0 && !g.insideOff;
            clear(), setup(2, 1112), ownRead(), MapLocalCaptureEdge(true), frame(), frame(), MapLocalCaptureEdge(false);
            const bool stillWaits = g_redraw.load() == 1 && g_tRedrawn == 0;
            MapLocalCaptureEdge(true);
            const bool ours = g_tRedrawn == 1 && g_redraw.load() == 0;
            frame(), clear(), setup(2, 1113), end(1113);
            icheck(fine && stillWaits && ours && g_tRedrawn == 1 && !g.insideOff && g_tBare == 2);
            clear(), MapLocalCaptureEdge(true);
            for (int k = 0; k < 4; ++k) MapLocalCaptureEdge(false);  // no cap hook: FrameRun's calls count then
            // 12: a tab inside an open menu: as in the game, both pairs; the stack walk finds its own caller and nothing else
            g_tOpening = false;
            const uint64_t tabs = g_st.insideTab.load();
            const bool tab = stock(1114) && g_st.insideTab.load() == tabs + 2 && !g.insideOff;
            g_tOpening = true;
            icheck(tab && TUnder(true) && !TUnder(false));
            // 13: Trigger goes back at its own first checks: nothing owed, the key stays on
            g_tNull = true;
            clear(), MapLocalCaptureEdge(true), setup(2, 1115), end(1115);
            const bool none13 = !g.moved && !g.insideOff && g_tCap == 0;
            g_tNull = false;
            clear(), setup(2, 1116), end(1116);
            icheck(none13 && g_tBare == 2);
            // 14: the game takes the place for an exterior after all (its render mode): the game's pairs, off for the session
            g.insideOff = false;
            g_tMode[1] = 0;
            clear(), MapLocalCaptureEdge(true), setup(2, 1120), end(1120);
            const bool wrong = g_tBare == 1 && g_tCap == 2 && g_tQuit == 3 && !pending() && !g.moved && g.insideOff;
            g_tMode[0] = g_tMode[1] = 0;
            g.insideOff = false;
            icheck(wrong && noFlags());
            // 15: the shaders: pieces missing in our pair: once more at the page's next pass, and at the one after it, not a third time; there by then:
            // once; without a proxy before the swap too: not waited for; the activation pair settles it; unreadable: as in the game
            g_tMode[0] = g_tMode[1] = 2;
            const uint64_t miss15 = g_st.insideMissing.load(), again15 = g_st.insideAgain.load(), stock15 = g_st.insideStock.load();
            auto open15 = [&](uint64_t f) { clear(), MapLocalCaptureEdge(true), setup(2, f), end(f), MapLocalCaptureEdge(true); };
            g_tDrawnSwapped = 0;
            open15(1130);
            bool more15 = g_tCap == 1 && pending() && g_pieces.size() == 2;
            ownRead(), more15 = more15 && g_tCap == 2 && pending();
            ownRead(), more15 = more15 && g_tCap == 3 && !pending();
            ownRead(), more15 = more15 && g_tCap == 3 && g_st.insideMissing.load() == miss15 + 6 && g_st.insideAgain.load() == again15 + 2;
            open15(1131), g_tDrawnSwapped = 1, ownRead(), ownRead();
            const bool once15 = g_tCap == 2 && !pending() && g_st.insideAgain.load() == again15 + 3 && !g.readRunMgr;
            g_tDrawn = g_tDrawnSwapped = 0;
            open15(1132), ownRead();
            const bool none15 = g_tCap == 1 && !pending() && g_pieces.empty();
            g_tDrawn = 1;
            open15(1133);
            const bool settled = pending() && pairOpen(0) && g_tCap == 2 && !pending();
            ownRead();
            const bool after15 = settled && g_tCap == 2;
            open15(1136), g_testFrozen = false;
            const bool owing15 = pending() && g.again == 1;
            MapLocalCaptureEdge(false), MapLocalCaptureEdge(true), g_testFrozen = true;  // closed before the next pass
            const bool closed15 = owing15 && !pending() && g.again == 0 && !g.piecesMgr && g_tCap == 1;
            g_tDrawn = -1;
            const bool odd15 = stock(1134) && g_st.insideStock.load() == stock15 + 2;
            g_tDrawn = g_tDrawnSwapped = 1;
            open15(1135);
            icheck(more15 && once15 && none15 && after15 && closed15 && odd15 && g_tCap == 1 && !pending() && !g.insideOff);
            // MapLocalShadersAhead: its own result (MapLocalShadersAheadTest), on the same fake place
            g_aheadFails = 0;
            const DirectAsk savedDa = g_da;
            g_da.state = 1, g_da.swapOk = true;  // the scheduler tests 11-16 ask through TAskE (the direct ask has its own test)
            {
                int an = 0;
                auto acheck = [&](bool ok) {
                    if (!ok) g_aheadFails |= 1 << an;
                    ++an;
                };
                g_pieces.clear(), g.piecesMgr = nullptr;
                SetMapLocalCaptureInsideLater(0);
                g_tMode[0] = g_tMode[1] = 2;
                g_ahs = AheadState{};
                g_aheadSamePlace = 0, g_testFade = 0, g_testFadeHooked = true;  // the place rule is test 9's, the fade test 10's
                auto frames = [&](int load, int n) {
                    g_testLoad = load;
                    for (int k = 0; k < n; ++k) MapLocalShadersAheadFrame();
                };
                auto aclear = [&] { clear(), g_tSwapOnly = g_tBaseOnly = g_tDepthOnly = 0, g_tPlace = 0; };
                // 1: the key off: nothing, at a loading screen in an interior either
                SetMapLocalShadersAhead(0), aclear(), frames(0, 3), frames(1, 40), frames(0, 2);
                acheck(g_tTrig == 0 && g_tQuit == 0);
                // 2: on, no loading screen (play, a menu's freeze): nothing
                SetMapLocalShadersAhead(1), aclear(), frames(0, 40), frames(-1, 5);
                acheck(g_tTrig == 0 && g_tQuit == 0);
                // 3: a loading screen into an interior, the list settled: one Trigger with both captures stubbed and its Quit, after the list kept
                // its count for 10 frames (frame 1 reads it, frames 2-11 count), none before; nothing else of the module changed; once per screen
                aclear(), frames(1, 10);
                const bool early3 = g_tTrig == 0;
                frames(1, 1);
                const bool one3 = g_tTrig == 1 && g_tSwapOnly == 1 && g_tCap == 0 && g_tBare == 0 && g_tPlace == 0 && g_tQuit == 1 && mgr.mem[0x100] == 0 && noFlags();
                frames(1, 50);
                acheck(early3 && one3 && g_tTrig == 1 && g_tQuit == 1 && !g.moved && !pending() && !g.piecesMgr && g_ahs.asked == 1);
                // 4: the next screen asks again; a screen that ends before the list settled asks nothing
                frames(0, 1), aclear(), frames(1, 11);
                const bool again4 = g_tTrig == 1 && g_tSwapOnly == 1;
                frames(0, 1), aclear(), frames(1, 9), frames(0, 1);
                acheck(again4 && g_tTrig == 0);
                // 5: outdoors, water in the list, a menu's named freeze, the place not readable: nothing
                level.mem[0xBB] = 1, aclear(), frames(1, 30), frames(0, 1), level.mem[0xBB] = 0;
                bool none5 = g_tTrig == 0;
                list[2][0] = 2, aclear(), frames(1, 30), frames(0, 1), list[2][0] = 0;
                none5 = none5 && g_tTrig == 0;
                g_testNamed = 1, aclear(), frames(1, 30), frames(0, 1), g_testNamed = 0;
                none5 = none5 && g_tTrig == 0;
                g_tSub = nullptr, aclear(), frames(1, 30), frames(0, 1), g_tSub = sub.mem;
                acheck(none5 && g_tTrig == 0);
                // 6: the list changes after the ask and settles again: asked once more, and a third time after a further change; a fourth change:
                // not again (3 a screen); the count is what the list holds alive (2 of 3 entries here, then 1 of 2)
                const int32_t two2 = 2;
                aclear(), frames(1, 11);
                bool more6 = g_tTrig == 1;
                memcpy(depth.mem + 0x2F0, &two2, 4), frames(1, 10);
                more6 = more6 && g_tTrig == 1;
                frames(1, 1), more6 = more6 && g_tTrig == 2;
                memcpy(depth.mem + 0x2F0, &three3, 4), frames(1, 30);
                more6 = more6 && g_tTrig == 3;
                memcpy(depth.mem + 0x2F0, &two2, 4), frames(1, 30), frames(0, 1);
                memcpy(depth.mem + 0x2F0, &three3, 4);
                acheck(more6 && g_tTrig == 3 && g_tQuit == 3 && g_ahs.asked == 3);
                // 7: Trigger goes back at its first checks: no Quit, tried again after 10 more frames, 3 times a screen at most
                g_tNull = true, aclear(), frames(1, 11);
                bool null7 = g_tQuit == 0 && g_ahs.tries == 1 && g_ahs.asked == 0;
                frames(1, 10), null7 = null7 && g_ahs.tries == 1;
                frames(1, 1), null7 = null7 && g_ahs.tries == 2;
                frames(1, 60), frames(0, 1), g_tNull = false;
                acheck(null7 && g_ahs.tries == 3 && g_tQuit == 0 && mgr.mem[0x100] == 0);
                // 8: the game takes the place for an exterior after all: its Quit at once, off for the session, the next screens ask nothing
                g_tMode[1] = 0, aclear(), frames(1, 11);
                const bool off8 = g_tTrig == 1 && g_tQuit == 1 && g_ahs.off && mgr.mem[0x100] == 0;
                g_tMode[1] = 2, frames(0, 1), frames(1, 30), frames(0, 1);
                acheck(off8 && g_tTrig == 1 && g_tQuit == 1);
                // 9: still the place the screen started in: no ask before g_aheadSamePlace frames of the screen (interior to interior the old place
                // may be the one that holds still), then asked (the same place loaded again); a new place: asked once the list held for 10 frames
                static Fake level2;
                memset(level2.mem, 0, sizeof level2.mem);
                g_ahs = AheadState{}, g_aheadSamePlace = 30;
                aclear(), frames(1, 29);
                bool place9 = g_tTrig == 0;
                frames(1, 1), place9 = place9 && g_tTrig == 1;
                frames(0, 1), aclear(), frames(1, 1), SetPtr(sub.mem, 0x78, level2.mem), frames(1, 10);
                place9 = place9 && g_tTrig == 1 && g_tQuit == 1;
                SetPtr(sub.mem, 0x78, level.mem), frames(0, 1);
                acheck(place9);
                // 10: the fade to the game begins before the list held: nothing asked at that screen; the next screen asks; without the fade
                // hook: never
                g_ahs = AheadState{}, g_aheadSamePlace = 0;
                aclear(), frames(1, 5), ++g_testFade, frames(1, 30);
                bool fade10 = g_tTrig == 0 && g_ahs.faded;
                frames(0, 1), frames(1, 11), fade10 = fade10 && g_tTrig == 1;
                frames(0, 1), g_testFadeHooked = false, aclear(), frames(1, 30), frames(0, 1), g_testFadeHooked = true;
                acheck(fade10 && g_tTrig == 0);
                // 11-16: after the fade-in (firstbuild). Four live entries in Trigger's list; a screen whose fade began before the list held
                // asks nothing there, so from the 30th play frame after it, in calm frames, every entry gets the swap and its way back
                // (no Trigger, no Quit, no picture), spread by the per-frame time; paused in menus; left on a busy bound, the key off, a new
                // screen, the place changing; outdoors nothing
                static Fake ent[4];
                for (int k = 0; k < 4; ++k) memset(ent[k].mem, 0, sizeof ent[k].mem), comps[k] = ent[k].mem;
                auto play = [&](int n, uint64_t stepUs, uint64_t sleepUs) {  // n play frames, each stepUs long with sleepUs of the cap's wait
                    g_testLoad = 0, g_testSleepUs = sleepUs;
                    for (int k = 0; k < n; ++k) g_testNowUs += stepUs, MapLocalShadersAheadFrame();
                };
                auto fadedScreen = [&] {  // a loading screen that asks nothing (its fade begins first), then its first play frame
                    g_ahs = AheadState{}, frames(1, 3), ++g_testFade, frames(1, 20), frames(0, 1);
                };
                auto eclear = [&] { aclear(), g_tSwapE = g_tRestE = 0, g_tSwapCost = 0; for (Fake& f : ent) f.mem[0xD9] = 0; };
                // 11: calm play: nothing in play frames 1-29, all four at the 30th, swap and way back paired, no Trigger, then nothing more
                const uint64_t done11 = g_aftDone.load();
                eclear(), fadedScreen();
                bool after11 = g_aft.armed && g_tTrig == 0 && g_tSwapE == 0;
                play(29, 16700, 8000), after11 = after11 && g_tSwapE == 0;
                play(1, 16700, 8000), after11 = after11 && g_tSwapE == 4 && g_tRestE == 4 && !g_aft.armed;
                play(60, 16700, 8000);
                acheck(after11 && g_tSwapE == 4 && g_tTrig == 0 && g_tQuit == 0 && g_tCap == 0 && mgr.mem[0x100] == 0 && g_aftDone.load() == done11 + 1);
                // 12: spread: each swap takes 1 ms of the clock: two entries a frame (the 1.5 ms chunk), so two frames
                eclear(), fadedScreen(), play(29, 16700, 8000), g_tSwapCost = 1000;
                play(1, 16700, 8000);
                bool spread12 = g_tSwapE == 2 && g_aft.armed;
                play(1, 16700, 8000), spread12 = spread12 && g_tSwapE == 4 && g_tRestE == 4 && !g_aft.armed;
                acheck(spread12);
                // 13: busy frames (14 ms of work) wait; a menu pauses (no work, not counted against the bound); calm again: done
                eclear(), fadedScreen(), play(40, 16700, 2700);
                bool busy13 = g_tSwapE == 0 && g_aft.armed;
                g_testNamed = 1, play(40, 16700, 8000), busy13 = busy13 && g_tSwapE == 0 && g_aft.armed;
                g_testNamed = 0, play(1, 16700, 8000);
                acheck(busy13 && g_tSwapE == 4 && !g_aft.armed);
                // 14: the key switched off while it waits: left, nothing done; a new loading screen: left
                const uint64_t left14 = g_aftLeft.load();
                eclear(), fadedScreen(), play(5, 16700, 8000), SetMapLocalShadersAhead(0), play(40, 16700, 8000), SetMapLocalShadersAhead(1);
                bool left14ok = g_tSwapE == 0 && !g_aft.armed;
                fadedScreen(), play(5, 16700, 8000), frames(1, 2);
                acheck(left14ok && g_tSwapE == 0 && !g_aft.armed && g_aftLeft.load() == left14 + 1);
                // 15: outdoors: nothing (left quietly); always busy: left at the bound
                eclear(), fadedScreen(), level.mem[0xBB] = 1, play(40, 16700, 8000), level.mem[0xBB] = 0;
                bool out15 = g_tSwapE == 0 && !g_aft.armed;
                fadedScreen(), play(kAfterMaxFrames + 2, 16700, 0);
                acheck(out15 && g_tSwapE == 0 && !g_aft.armed);
                // 16: a screen that asked behind itself does not ask again after it
                eclear(), g_ahs = AheadState{}, frames(1, 11);
                const bool asked16 = g_tTrig == 1;
                frames(0, 1), play(60, 16700, 8000);
                acheck(asked16 && !g_aft.armed && g_tSwapE == 0);
                for (int k = 0; k < 4; ++k) comps[k] = nullptr;
                g_aft = AfterState{}, g_testSleepUs = g_testNowUs = 0;
                SetMapLocalShadersAhead(0);
                g_ahs = AheadState{};
                g_aheadSamePlace = 60, g_testFade = 0, g_testFadeHooked = true;
                g_testLoad = -1, g_testNamed = 0;
                clear();
                g_da = savedDa;
            }
            g_pieces.clear(), g.piecesMgr = nullptr;
            SetMapLocalCaptureInsideLater(0);
            SetPtr(capCls.mem, kStructProps, nullptr);
            for (Fake* c : {&depth, &base}) SetPtr(c->mem, 0x2E8, nullptr);
            clear();
        }
        settle();
    }

    g = saved;
    g_gt.store(savedGt);
    g_pending.store(false);
    g_testing = false;
    g_lazy.store(0);
    g_once.store(0);
    g_owed.store(false);
    g_inside.store(0), g_redraw.store(0);
    return fails;
}
int MapLocalCaptureTestInside() { return g_insideFails; }
int MapLocalShadersAheadTest() { return g_aheadFails; }
// Self-test on the mapped exe: the direct ask's code reading from the real swap, SetMaterial and PrecachePSOs (a fake vtable holding
// PrecachePSOs at the slot SetMaterial calls). out: preSlot, setupSlot, collectSlot, matPreSlot, gate, free, recycle (rva), refOff
const char* MapLocalShadersAheadDirectProbe(const GameModule& game, const uint8_t* swapFn, const uint8_t* setFn, const uint8_t* preFn, uint64_t out[8])
{
    const DirectAsk saved = g_da;
    g_da = DirectAsk{};
    const char* why = DaReadSwap(swapFn) ? nullptr : "the swap's loop";
    static const uint8_t* vt[0x2000 / 8];
    if (!why && g_da.setSlot < 0x2000) {
        vt[0x640 / 8] = preFn;  // the slot is read from SetMaterial's code; the probe puts PrecachePSOs at every plausible one
        for (size_t i = 0; i < 0x2000 / 8; ++i) vt[i] = preFn;
        why = DaReadPiece(setFn, vt, game.text);
    }
    if (!why) {
        const uint64_t v[8] = {g_da.preSlot, g_da.setupSlot, g_da.collectSlot, g_da.matPreSlot,
                               static_cast<uint64_t>(reinterpret_cast<const uint8_t*>(g_da.gate) - game.base),
                               static_cast<uint64_t>(reinterpret_cast<const uint8_t*>(g_da.freeFn) - game.base),
                               static_cast<uint64_t>(reinterpret_cast<const uint8_t*>(g_da.recycle) - game.base), g_da.refOff};
        memcpy(out, v, sizeof v);
    }
    g_da = saved;
    return why;
}
// review4 S3-1, on the mapped exe: ShouldCreateNaniteProxy's test found once, its flags byte and HasValidNaniteData's slot; which of
// the given CollectPSOPrecacheData functions reach it. out: matches, flags offset, slot, test rva; calls[i] = 1 reaches it
const char* MapLocalShadersAheadNaniteProbe(const GameModule& game, const uint8_t* const* collect, int n, int* calls, uint64_t out[4])
{
    const DirectAsk saved = g_da;
    g_da = DirectAsk{};
    const std::vector<uint8_t*> nan = FindAll(game.text, ParsePattern(kDaNanTest));
    const char* const why = DaReadNanite(nan.size() == 1 ? nan[0] : nullptr);
    out[0] = nan.size(), out[1] = g_da.nanFlagsOff, out[2] = g_da.nanValidSlot, out[3] = g_da.nanTest ? static_cast<uint64_t>(g_da.nanTest - game.base) : 0;
    for (int i = 0; i < n; ++i) calls[i] = !why && DaCallsNanite(collect[i], 0x100, game.text, 1) ? 1 : 0;
    g_da = saved;
    return why;
}
// The nanite ask, on the mapped exe: ShouldCreateNaniteProxy's steps and AuditMaterials's read; the vertex factory choice of the given
// CollectPSOPrecacheData functions (nan / fb rva, 0 = not read). out: getScene, scenePlat, platWord, useNanite, getWorld, maskAllowed,
// opaqueOrMasked, enableOverrides (rva); worldOff, namesSlot, indexSlot, concSlot, blendSlot, shadeSlot, usageSlot, overSlot, skyOff,
// usageId, slwBit, skyMask
const char* MapLocalShadersAheadAuditProbe(const GameModule& game, const uint8_t* const* collect, int n, uint64_t* pick, uint64_t out[20])
{
    const DirectAsk saved = g_da;
    g_da = DirectAsk{};
    const std::vector<uint8_t*> nan = FindAll(game.text, ParsePattern(kDaNanTest));
    const char* why = DaReadNanite(nan.size() == 1 ? nan[0] : nullptr);
    if (!why) why = DaReadAudit(game.text);
    if (!why) {
        const DaAudit& a = g_da.au;
        const auto r = [&](const void* f) { return static_cast<uint64_t>(static_cast<const uint8_t*>(f) - game.base); };
        const uint64_t v[20] = {r(reinterpret_cast<const void*>(a.getScene)), r(reinterpret_cast<const void*>(a.scenePlat)), r(a.platWord),
                                r(reinterpret_cast<const void*>(a.useNanite)), r(reinterpret_cast<const void*>(a.getWorld)),
                                r(reinterpret_cast<const void*>(a.maskAllowed)), r(reinterpret_cast<const void*>(a.opaqueOrMasked)), r(a.enableOverrides),
                                a.worldOff, a.namesSlot, a.indexSlot, a.concSlot, a.blendSlot, a.shadeSlot, a.usageSlot, a.overSlot, a.skyOff,
                                static_cast<uint64_t>(a.usageId), a.slwBit, a.skyMask};
        memcpy(out, v, sizeof v);
        for (int i = 0; i < n; ++i) {
            const void *nv = nullptr, *fv = nullptr, *iv = nullptr;
            const bool ok = DaReadPick(collect[i], game.text, &nv, &fv, &iv);
            pick[2 * i] = ok ? r(nv) : 0, pick[2 * i + 1] = ok ? r(fv) : 0;
        }
    }
    g_da = saved;
    return why;
}
// nancover, on the mapped exe: the Impl each given CollectPSOPrecacheData passes its type to (rva, 0 = not read) and, from the first,
// FVertexFactoryType's Flags offset, the manual vertex fetch bit, GMaxRHIFeatureLevel and CheckManualVertexFetchSupport (rva), Name's offset
const char* MapLocalShadersAheadImplProbe(const GameModule& game, const uint8_t* const* collect, int n, uint64_t* impl, uint64_t out[5])
{
    const DirectAsk saved = g_da;
    g_da = DirectAsk{};
    const std::vector<uint8_t*> nan = FindAll(game.text, ParsePattern(kDaNanTest));
    const char* why = DaReadNanite(nan.size() == 1 ? nan[0] : nullptr);
    const void* first = nullptr;
    for (int i = 0; i < n && !why; ++i) {
        const void *nv = nullptr, *fv = nullptr, *iv = nullptr;
        impl[i] = DaReadPick(collect[i], game.text, &nv, &fv, &iv) && iv ? static_cast<uint64_t>(static_cast<const uint8_t*>(iv) - game.base) : 0;
        if (!first && iv) first = iv;
    }
    if (!why) why = DaReadImpl(static_cast<const uint8_t*>(first), game.text);
    if (!why) {
        const uint64_t v[5] = {g_da.vfFlagsOff, g_da.mvfShift, static_cast<uint64_t>(reinterpret_cast<const uint8_t*>(g_da.maxFl) - game.base),
                               static_cast<uint64_t>(reinterpret_cast<const uint8_t*>(g_da.mvfCheck) - game.base), g_da.vfNameOff};
        memcpy(out, v, sizeof v);
    }
    g_da = saved;
    return why;
}
int MapLocalShadersAheadDirectTest()
{
    const bool wasTesting = g_testing;
    uint8_t* const objArray = g.objArray;
    g_testing = true, g.objArray = nullptr;  // every fake object counts as alive
    DaSelfTest();
    g_testing = wasTesting, g.objArray = objArray;
    return g_daFails;
}

}  // namespace opf
