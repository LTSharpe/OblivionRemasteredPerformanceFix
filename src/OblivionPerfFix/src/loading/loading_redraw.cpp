// LoadingScreenKeepsMoving (S-115; on by default; 0 = nothing hooked): while a loading screen is up and the game is stuck in one
// long step, the last picture of the loading screen is drawn and shown again with a later time, so the loading icon's rings
// and its centre keep moving and the picture does not stand still. The game's own problem: its loading steps (the old
// engine's cell load, the level change, a flush of the loader) run for up to 2.5 s on the game thread without a frame.
//
// How. The render thread calls the engine's own FSlateRHIRenderer::DrawWindow_RenderThread again with the element list of
// the last real frame, a copy of that frame's parameters with later times and "clear" set. That function draws and
// presents the whole window through the engine's normal render thread -> RHI thread path. It is called from Epic's
// render-thread heartbeat (FRenderingThreadTickHeartbeat, UE 5.3.2 RenderingThread.cpp: a command that reaches the render
// thread about every 6 ms, also while the game thread is stuck; the engine's movie player presents from the same tick).
// The pattern is Epic's; nothing newer exists in 5.4-5.7. No game, Blueprint, widget or UObject code runs for a redraw,
// nothing is ticked, no time passes in the world: only what the loading icon's material derives from its time moves.
//
// The engine protects what the render thread reads by its frame protocol, not by references. A redraw runs outside that
// protocol, so this file has to see itself when a redraw is unsafe, and says no whenever it cannot tell:
//  - the element list is emptied by FSlateDrawBuffer::Unlock on the RHI thread right after the frame: that unlock is held
//    back until the next unlock of a buffer of the game window ("the render thread names, the RHI thread holds");
//  - a garbage collection can free the textures and materials of the list: every collection passes a stop barrier, and
//    every stored pointer is checked against the object array before every redraw;
//  - the game thread deletes or resets things directly after a FlushRenderingCommands (font atlases, the swap chain at a
//    resize or an HDR change): any flush outside a collection ends the redraws until the next real frame. One flush is let
//    through: the game's own travel handler (save load, fast travel, door) flushes in the middle of its long step, and nothing
//    behind it frees what a redraw reads (its code was read to the end, in Steam build 19115871 only). It is known by its return
//    address, found by pattern; another build or not found = it ends the redraws like any other, with one log line, and the second part of that step stands still;
//  - a present between the frame's viewport draw and its Slate draw would throw the viewport's picture away: no redraw from
//    the moment the game thread starts a new frame's draw (frame records);
//  - AMD's frame generation crashes on presents next to a change of its state (S-060, S-076): a redraw needs it configured
//    off, unchanged since the frame, and that frame's present passed on the RHI thread. DLSS frame generation on: off for
//    the session. Another maker's generation library, or a swap-chain layer (OptiScaler, DLSS Enabler, a DXGI proxy: they
//    generate behind AMD's "off"), is a no while it is loaded; the loaded modules are read for one by this file itself at
//    the first loading screen (game thread) and again after every DLL that is loaded later (Windows' load notification;
//    monitor thread); until that reading has been done the answer is no as well. A log line names it. Generation by the
//    graphics driver: NVIDIA Smooth Motion's library (NvPresent64.dll) is in the same list, whether it is on cannot be read.
//    AMD Fluid Motion Frames and Lossless Scaling cannot be seen from here: a redraw is one more ordinary present to them.
// A redraw has no EndFrame behind it, so after each one its RHI thread fence is handed over with the engine's own dispatch of
// the immediate command list (what ImmediateFlush(DispatchToRHIThread) does; translate_frame_fence.cpp); without that the
// fence, and with it the next redraw, would wait until the game thread comes back. While a collection waits at the barrier
// for a redraw in flight it pumps window messages with the engine's own PumpMessagesOutsideMainLoop, which sets the flag
// that makes the engine queue those messages instead of handling them inside the collection.
// A redraw sends no vertices: the engine's draw would write the list's vertices and indices again, into 2.4 MB of new upload memory
// each time, and that memory comes back only when a frame of the game ends. A long step with 100 redraws took 230 MB (28 blocks of 8
// MB) that way; they were all released together 20 frames later, 0.2-0.5 s after the loading screen, and the game stood still for
// 150-400 ms at the moment the world appeared (loads3 .. loads3g, 19 screens; 44-117 ms without redraws). The buffers still hold what
// the last real draw wrote (same list, no other draw of this renderer in between: every one of them drops the frame), so the list
// says "no vertices" for the length of the call and the engine's write is not made (RedrawCall). When the buffers are not
// exactly as after the real draw, the engine writes them again as before.
// Only frames that are "cleared back buffer + loading page" are redrawn (the game hides the world), with one window, drawn
// once, and only batches of four kinds (plain, object texture, material, font atlas). HDR with UI composition: not yet.
//
// Hooks (all found by byte pattern, each exactly once; installed only at start-up and only when the key is not 0). Once
// installed, the marks of the game thread (frame records, loading screen up / down, flush count, collection barrier and
// count) and the set of known element lists are kept whatever the key's value is now, so a live 0 -> 1, or a switch-off
// while a redraw is in flight, never works from a stale state; only taking, holding, clamping and redrawing follow the key.
//  H1 DrawWindow_RenderThread (render thread)   capture after a real draw; time clamp; our redraw calls the trampoline
//  H2 FSlateDrawBuffer::Unlock (RHI thread)      the hold
//  H3 the heartbeat command's body (render)      the redraw step
//  H4 UGameEngine::RedrawViewports (game)        a frame record opens: "a viewport draw is coming", the game's hide bit
//  H5 FSlateRHIRenderer::DrawWindows_Private     the record gets the frame's element lists; flush count at exit
//  H6 the loading screen's world-drawing switch and its hide function (game)  page up / page down
//  H7 the two garbage-collection entry thunks (game)  stop barrier before, epoch after
//  H8 FlushRenderingCommands (game)              the flush count
//  H9 FRHICommandListImmediate::EndFrame         "inside a frame" off (BeginFrame's existing detour sets it on)
// Build 19115871 addresses are in the self-test (tests/selftest_loadmove.h). The rules themselves are in
// loading_redraw_logic.h and are tested there without the engine.
#include "common.h"
#include "loading_redraw_logic.h"

#include <intrin.h>

#include <atomic>
#include <cstring>
#include <new>

namespace opf {
namespace {
using namespace loadmove;

// ---- patterns ----
constexpr char kDrawWindow[] =
    "4C 8B DC 55 53 57 41 54 41 55 41 56 49 8D AB 58 F4 FF FF 48 81 EC 78 0C 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 10 0B 00 00";
constexpr char kUnlock[] =  // +0x58 locked, +0x30 its lock, +0x10 / +0x18 the lists (16 bytes each)
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 0F B6 41 58 48 8D 59 30 48 8B E9 90 48 8B CB FF 15 ?? ?? ?? ?? "
    "48 8B 7D 10 48 63 75 18 48 C1 E6 04 48 03 F7";
constexpr char kHeartbeat[] =  // sub rsp,78h; lock dec [waiting]; mov eax,[suspended]; ..; mov eax,[flush running]; ..
    "48 83 EC 78 F0 FF 0D ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 85 C0 0F 85 ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 85 C0 0F 85 ?? ?? ?? ??";
constexpr char kRedrawViewports[] =  // mov rcx,[rcx+GameViewport]
    "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 0F B6 FA 48 8B 89 ?? ?? 00 00 48 85 C9 74 25 48 8B 01 FF 90 68 03 00 00";
constexpr char kDrawWindowsPrivate[] =
    "4C 8B DC 55 53 41 54 49 8D AB A8 FD FF FF 48 81 EC 40 03 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 C0 01 00 00 80 B9 CA 03 00 00 00";
constexpr char kSwitch[] =  // the viewport's +0x6C bit 1 (bDisableWorldRendering) = dl
    "40 53 48 83 EC 30 0F B6 DA E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 44 8B C3 45 03 C0 8B 48 6C 48 8B 10 83 E1 FD 44 0B C1 48 8B C8 "
    "44 89 40 6C FF 92 88 01 00 00";
constexpr char kHide[] =  // cmp byte [rcx+0A9h],0 (showing); ...; xor edx,edx; mov rcx,rbx; call the switch
    "40 53 48 83 EC 20 80 B9 A9 00 00 00 00 48 8B D9 74 60 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 0C 48 8B C8 E8 ?? ?? ?? ?? 84 C0 75 33";
constexpr size_t kHideSwitchCall = 0x48;
constexpr char kFlush[] =  // sub rsp,78h; cmp byte [RHI ready],0; je; ..; lock inc [flush running]
    "48 83 EC 78 80 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 48 89 5C 24 70 48 8D 0D ?? ?? ?? ?? 48 89 6C 24 68 48 89 74 24 60 48 89 7C 24 58 "
    "E8 ?? ?? ?? ?? F0 FF 05 ?? ?? ?? ??";
constexpr size_t kFlushCounter = 0x31;
constexpr char kCollectGarbage[] =  // CollectGarbage(KeepFlags, bFullPurge): ..; test dil,dil; je; call full; jmp; call step
    "48 89 5C 24 08 57 48 83 EC 30 80 3D ?? ?? ?? ?? 00 0F B6 FA 8B D9 75 ?? 0F 29 74 24 20 E8 ?? ?? ?? ?? 48 8D 4C 24 50 FF 15 ?? ?? ?? ?? "
    "0F 57 F6 8B CB F2 48 0F 2A 74 24 50 F2 0F 59 35 ?? ?? ?? ?? 40 84 FF 74 07 E8 ?? ?? ?? ?? EB 05 E8 ?? ?? ?? ??";
constexpr size_t kCollectFullCall = 0x46, kCollectStepCall = 0x4D;
constexpr uint8_t kEndFramePrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x18};
// FWindowsPlatformMisc::PumpMessagesOutsideMainLoop (called, not patched): movzx ebx,[flag]; mov byte [flag],1;
// PeekMessageW(&msg, 0, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE); mov [flag],bl. The flag is GPumpingMessagesOutsideOfMainLoop.
constexpr char kPump[] =
    "40 53 48 83 EC 60 0F B6 1D ?? ?? ?? ?? 48 8D 4C 24 30 45 33 C9 C6 05 ?? ?? ?? ?? 01 45 33 C0 C7 44 24 20 00 00 40 00 33 D2 "
    "FF 15 ?? ?? ?? ?? 88 1D ?? ?? ?? ?? 48 83 C4 60 5B C3";
constexpr size_t kPumpRead = 0x06, kPumpSet = 0x15, kPumpRestore = 0x2F;
// layout anchors (nothing patched): each carries offsets this file uses
constexpr char kCompositeTest[] = "48 89 74 24 10 57 48 83 EC 20 65 48 8B 04 25 58 00 00 00 48 8B F1 8B 15 ?? ?? ?? ?? 33 FF B9 78 14 00 00";
constexpr char kViewportSize[] =  // DrawWindow: call composite test(viewport info); the four size fields +0xB8 / BC / DC / E0
    "48 8B CF E8 ?? ?? ?? ?? 88 44 24 72 48 8D 8F BC 00 00 00 48 8D 87 E0 00 00 00 44 8B 00 48 89 45 18 48 8D 87 DC 00 00 00 8B 10 "
    "48 89 45 20 44 89 45 A0 44 39 87 B8 00 00 00";
constexpr char kPolicyBatch[] = "48 8B 5D E0 48 8B 88 F0 02 00 00 4C 8D 43 48 E8";  // renderer +0x2F0 policy; list +0x48 batch data
constexpr size_t kPolicyBatchCall = 0x0F;
constexpr char kBuildBuffers[] = "40 53 56 57 48 83 EC 50 48 8B F1 49 8B D8 49 8B C8 48 8B FA E8 ?? ?? ?? ?? 83 7B 08 00 0F 8E";  // batches: num +8
// Optional, the same function further on: what an extra picture without a new upload needs (DrawDataSent). Not as expected = the extra
// pictures send their vertices themselves, as the engine does it; the key works all the same. The final vertices' count +38h and indices' count +48h (nothing is written when one is 0);
// vertices x 2Ch and indices x 4 bytes; policy: vertex buffer +20h (its RHI buffer +30h, size +38h, used +40h), index buffer +48h (+58h,
// +60h, +68h)
constexpr char kBuildBuffersData[] =
    "40 53 56 57 48 83 EC 50 48 8B F1 49 8B D8 49 8B C8 48 8B FA E8 ?? ?? ?? ?? 83 7B 08 00 0F 8E ?? ?? ?? ?? 8B 4B 38 85 C9 0F 8E ?? ?? ?? ?? "
    "4C 89 7C 24 40 44 8B 7B 48 45 85 FF 0F 8E ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 89 6C 24 70 4C 89 64 24 78 4C 89 74 24 48 83 78 04 00 "
    "41 0F 95 C4 44 6B F1 2C 44 3B 76 38 7E 0C 41 8B D6 48 8D 4E 20 E8 ?? ?? ?? ?? 44 89 76 40 46 8D 34 BD 00 00 00 00 44 3B 76 60 7E 0C "
    "41 8B D6 48 8D 4E 48 E8 ?? ?? ?? ?? 48 8B 6C 24 70 44 89 76 68 80 BF 84 00 00 00 00 48 8B 46 30 4C 8B 74 24 48 48 89 44 24 20 "
    "48 8B 46 58";
constexpr char kClearRead[] = "48 8B 4D F8 0F B6 59 31";  // params +0x31 clear
constexpr char kParamsWrite[] =  // DrawWindows_Private fills the params block: +0 renderer, +8 list, +10 window, +18 / +20 times, +30, +31
    "4C 89 7D 80 4C 89 75 88 48 89 75 90 88 5D B0 C6 45 B1 00 FF 15 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 0F 57 C0 F2 48 0F 2A 44 24 58 "
    "41 0F B6 87 C9 03 00 00 88 44 24 30 F2 0F 11 75 A0 F2 0F 59 05 ?? ?? ?? ?? F3 0F 11 7D A8 F3 0F 11 7D AC F2 41 0F 58 C2 "
    "F2 0F 5C 05 ?? ?? ?? ?? F2 0F 11 45 98";
constexpr char kDrawElements[] =
    "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 40 EC FF FF B8 C0 14 00 00 E8 ?? ?? ?? ?? 48 2B E0 44 0F 29 8C 24 80 14 00 00";
constexpr char kSceneCount[] = "49 8B 87 98 00 00 00 F3 44 0F 10 35 ?? ?? ?? ?? 8B 80 48 02 00 00";  // policy +0x98 manager; +0x248 scenes
constexpr char kBatchLoop[] =  // batches of 0x90 bytes: +7C next, +40 resource, +8C effects, +8A shader, +89 flags, +60 custom drawer
    "49 63 C4 4C 8D 24 C0 48 8B 45 68 49 C1 E4 04 4C 03 20 4C 89 65 A0 41 8B 44 24 7C 49 8B 5C 24 40 41 0F B6 8C 24 8C 00 00 00 "
    "45 0F B6 BC 24 8A 00 00 00 89 45 E0 41 0F B6 84 24 89 00 00 00 44 0F B6 E8 88 44 24 70 48 8B 05 ?? ?? ?? ?? 41 80 E5 10 48 89 5D 80 "
    "48 0F 45 05 ?? ?? ?? ?? 48 89 85 28 07 00 00 49 8B 74 24 60";
constexpr char kGetType[] = "48 8B 03 48 8B CB FF 50 10 44 8B E0 83 F8 02";  // resource->GetType() (vtable +0x10) == Material
// MergeRenderBatches' "may these two be merged" test: the other batch is not merged yet (+0x8D bit 2), same resource (+0x40),
// same flags, shader, primitive type and effects (+0x89..+0x8C), same shader parameters (a call), same instance data (+0x48)
constexpr char kBatchMerge[] =
    "F6 83 8D 00 00 00 02 0F 85 ?? ?? ?? ?? 48 8B 43 40 48 39 47 40 0F 85 ?? ?? ?? ?? 0F B6 83 89 00 00 00 38 87 89 00 00 00 0F 85 ?? ?? ?? ?? "
    "0F B6 83 8A 00 00 00 38 87 8A 00 00 00 0F 85 ?? ?? ?? ?? 0F B6 83 8B 00 00 00 38 87 8B 00 00 00 0F 85 ?? ?? ?? ?? "
    "0F B6 83 8C 00 00 00 38 87 8C 00 00 00 0F 85 ?? ?? ?? ?? 48 8B D3 48 8B CF E8 ?? ?? ?? ?? 84 C0 74 ?? 48 8B 43 48 48 39 47 48";
constexpr char kTextureObject[] = "48 8B 71 08 48 85 F6 74 1C 48 8B 06 48 8B CE FF 90 40 03 00 00";  // texture resource +8: the UTexture
constexpr char kMaterialProxy[] = "4C 8B 6B 10 4C 89 6D F0 4D 85 ED";  // material resource +0x10: the render proxy
// TAutoConsoleVariable<int32> registration; the one whose name is r.Streamline.DLSSG.Enable gives the setting's data pointer
constexpr char kCvarRegister[] =
    "48 83 EC 38 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 0C E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 01 4C 8D 0D ?? ?? ?? ?? 48 89 5C 24 40 "
    "48 8D 15 ?? ?? ?? ?? 45 33 C0 48 89 7C 24 30 C7 44 24 20 00 00 00 00 FF 50 18";
constexpr size_t kCvarName = 0x2B;
constexpr char kCvarData[] = "48 8B 01 FF 50 58 48 8D 0D ?? ?? ?? ?? 48 89 05 ?? ?? ?? ??";
constexpr wchar_t kDlssCvar[] = L"r.Streamline.DLSSG.Enable";
// The game's travel handler (exe+0x4899B50), its one flush: cmp byte [state+0BAh],r12b (a travel is pending); je; a virtual
// call; cmp [GDynamicRHI],r12; je +5; call FlushRenderingCommands; <- the return address; then the text "SeamlessTravelHandlers"
constexpr char kTravelFlush[] =
    "44 38 A1 BA 00 00 00 0F 84 ?? ?? ?? ?? 4C 8B 06 33 D2 48 8B CE 41 FF 90 98 00 00 00 4C 39 25 ?? ?? ?? ?? 74 05 E8 ?? ?? ?? ?? "
    "BA 20 00 00 00 4C 89 64 24 48 48 8D 4C 24 40 E8 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ??";
constexpr size_t kTravelFlushCall = 0x25, kTravelFlushReturn = 0x2A, kTravelFlushText = 0x3E;
constexpr char kTravelText[] = "SeamlessTravelHandlers";

// ---- offsets (each is carried by one of the patterns above unless marked) ----
constexpr uint32_t kParamsSize = 0x38, kParamReal = 0x18, kParamWorld = 0x20, kParamClear = 0x31;
constexpr uint32_t kRendererPolicy = 0x2F0, kPolicyManager = 0x98, kManagerSceneCount = 0x248;
constexpr uint32_t kListBatchData = 0x48, kBatchesNum = 0x08, kBatchSize = 0x90;
constexpr uint32_t kFinalVertices = 0x38, kFinalIndices = 0x48;  // batch data: the two counts (kBuildBuffersData), as the policy's fields:
constexpr uint32_t kPolicyVertexBuffer = 0x30, kPolicyVertexSize = 0x38, kPolicyVertexUsed = 0x40, kPolicyIndexBuffer = 0x58,
                   kPolicyIndexSize = 0x60, kPolicyIndexUsed = 0x68;
constexpr uint32_t kBatchResource = 0x40, kBatchInstance = 0x48 /* kBatchMerge */, kBatchCustom = 0x60, kBatchShader = 0x8A,
                   kBatchBits = 0x8D /* kBatchMerge */;
constexpr uint8_t kBatchMerged = 2;
constexpr uint32_t kMaterialMask = 0x20;  // FSlateMaterialResource::TextureMaskResource, by the class layout
constexpr uint32_t kBufferLists = 0x10, kBufferNum = 0x18, kBufferLocked = 0x58;
constexpr uint32_t kViewportSize4[4] = {0xB8, 0xBC, 0xDC, 0xE0};
constexpr uint32_t kHideOffset = 0x6C, kHideBit = 2, kPageShowing = 0xA9;
constexpr uint32_t kObjIndex = 0x0C, kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr uint32_t kMaxRes = 128, kMaxBatches = 20000;

using Fn4 = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
using DrawFn = void (*)(void* renderer, void* cmdList, void* viewport, void* list, const uint8_t* params);
using CompositeFn = bool (*)(void* viewport);

LoadMoveSites g{};
bool g_found = false, g_installed = false, g_testing = false;
DrawFn o_draw = nullptr;
Fn4 o_unlock = nullptr, o_heartbeat = nullptr, o_redrawViewports = nullptr, o_drawWindows = nullptr, o_switch = nullptr, o_hide = nullptr,
    o_flush = nullptr, o_endFrame = nullptr, o_collectFull = nullptr, o_collectStep = nullptr;
CompositeFn o_composite = nullptr;
void (*o_pump)() = nullptr;                      // the engine's PumpMessagesOutsideMainLoop
bool (*f_dispatch)() = &DispatchImmediateList;   // the immediate list's queued commands go to the RHI thread
void* (*f_queueFence)() = &QueueImmediateFence;
bool (*f_fenceDone)(void*) = &FenceEventDone;
void (*f_fenceRelease)(void*) = &FenceEventRelease;
int (*f_fenceState)() = &ImmediateFenceState;
int (*f_rhiThread)() = &RhiThreadSeparate;
int (*f_fgQuiet)() = &FrameGenPresentsQuiet;
uint32_t (*f_fgSwitches)() = &FrameGenSwitches;
uint64_t (*f_clockUs)() = nullptr;  // self-test: a fake clock
bool ModuleLoaded(const wchar_t* name) { return GetModuleHandleW(name) != nullptr; }
bool (*f_moduleLoaded)(const wchar_t*) = &ModuleLoaded;
bool (*f_readLayers)(const char**, char*, size_t) = &GpuMenuShotReadLayers;
int (*f_layerSeen)() = &GpuMenuShotLayerSeen;

// ---- shared state ----
Records g_records;
Barrier g_barrier;
Hold g_hold;
std::atomic<int> g_mode{0};        // 0 = nothing is taken, held, clamped or redrawn; 1 on; 3 (lab) other makers' libraries ignored
std::atomic<bool> g_dry{false};    // lab probe: every rule runs, nothing is held, nothing is drawn
std::atomic<bool> g_dryFence{false};  // lab probe 2: ... but the fences are queued and dispatched as value 1 would
std::atomic<int> g_off{0};         // a Why: switched off for the session
std::atomic<uint32_t> g_modeSerial{0};  // goes up at every change of the three above: a frame taken before it is not redrawn
std::atomic<int> g_inCollect{0};   // the game's collection function itself is running (not: waiting at the barrier before it)
std::atomic<uint32_t> g_allowFlush{0};  // lab: the exe offset of one return address whose flush does not end the redraws
std::atomic<uint32_t> g_travelFlush{0};  // the travel handler's return address (exe offset): its flush does not end the redraws; 0 = not found
std::atomic<uint32_t> g_flushSeq{0}, g_gcEpoch{0}, g_pageSerial{0};
std::atomic<int> g_inPost{0}, g_pageUp{0}, g_inFrame{0};
std::atomic<DWORD> g_renderThread{0};
std::atomic<HWND> g_window{nullptr};
std::atomic<const wchar_t*> g_foreignLibrary{nullptr};  // another maker's generation library that is loaded (XeSS, dlssg_to_fsr3, Smooth Motion)
std::atomic<bool> g_dlssLibrary{false};                 // DLSS frame generation's library is loaded
// The swap-chain layer: -1 the loaded modules were not read yet (counts as "there is one"), 0 none, 1 found (stays). Written by
// the game thread at a loading screen's start and by the monitor thread, one at a time (g_layerReading); its name is written
// before the 1 and never after it. A 0 holds only while no further DLL has been loaded since the reading (LayerReadHolds).
std::atomic<int> g_layer{-1};
std::atomic<bool> g_layerReading{false};
std::atomic<int> g_moduleWatch{0};       // 1 = Windows tells every DLL load (OnModuleEvent), -1 = it refused, 0 = not asked yet
std::atomic<uint32_t> g_moduleLoads{0};  // DLLs loaded since then
std::atomic<uint32_t> g_layerAt{0};      // that count in front of the last reading
const char* g_layerName = nullptr;
char g_layerModule[MAX_PATH + 8] = {};
std::atomic<uint64_t> g_layerReadUs{0};
std::atomic<int> g_stayOut{-1};  // monitor thread: the Why last told in the log, -1 none yet
std::atomic<uint32_t> g_fgFrames{1}, g_maxRunMs{8000}, g_maxRunSlowMs{30000};

// counters (read by the monitor thread)
constexpr int kWhys = static_cast<int>(Why::Count);
std::atomic<uint64_t> s_captures{0}, s_redraws{0}, s_dryRedraws{0}, s_clamps{0}, s_collections{0}, s_barrierWaits{0}, s_flushes{0},
    s_longestGapUs{0}, s_gaps50{0}, s_redrawUs{0}, s_slowRedraws{0}, s_otherThread{0}, s_heartbeatGapUs{0}, s_dispatches{0},
    s_dispatchFails{0}, s_allowedFlushes{0}, s_earlyThread{0}, s_pageUs{0}, s_standUs{0}, s_gcCaptures{0},
    s_gaps28{0}, s_stand28Us{0}, s_mostRes{0}, s_barrierLongestUs{0}, s_dataKept{0}, s_dataSent{0}, s_dataBytes{0};
std::atomic<uint64_t> s_barrierLate{0};  // collections that waited longer than kBarrierLateUs for a redraw
constexpr uint64_t kBarrierLateUs = 250000;
std::atomic<int> s_longestGapWhy{0};
std::atomic<uint64_t> s_refused[kWhys]{}, s_blocked[kWhys]{}, s_standWhyUs[kWhys]{};
std::atomic<bool> s_firstCaptureLogged{false};

// user32 through GetProcAddress: the DLL imports kernel32 only
struct User32 {
    DWORD(WINAPI* msgWait)(DWORD, const HANDLE*, DWORD, DWORD, DWORD) = nullptr;
    BOOL(WINAPI* isIconic)(HWND) = nullptr;
    BOOL(WINAPI* enumWindows)(WNDENUMPROC, LPARAM) = nullptr;
    DWORD(WINAPI* threadProcess)(HWND, DWORD*) = nullptr;
    HWND(WINAPI* getWindow)(HWND, UINT) = nullptr;
    int(WINAPI* className)(HWND, wchar_t*, int) = nullptr;
};
User32 g_user;
bool LoadUser32(bool load)
{
    if (g_user.msgWait && g_user.isIconic) return true;
    const HMODULE u = load ? LoadLibraryW(L"user32.dll") : GetModuleHandleW(L"user32.dll");
    if (!u) return false;
    User32 t;
    t.msgWait = reinterpret_cast<decltype(t.msgWait)>(GetProcAddress(u, "MsgWaitForMultipleObjectsEx"));
    t.isIconic = reinterpret_cast<decltype(t.isIconic)>(GetProcAddress(u, "IsIconic"));
    t.enumWindows = reinterpret_cast<decltype(t.enumWindows)>(GetProcAddress(u, "EnumWindows"));
    t.threadProcess = reinterpret_cast<decltype(t.threadProcess)>(GetProcAddress(u, "GetWindowThreadProcessId"));
    t.getWindow = reinterpret_cast<decltype(t.getWindow)>(GetProcAddress(u, "GetWindow"));
    t.className = reinterpret_cast<decltype(t.className)>(GetProcAddress(u, "GetClassNameW"));
    if (!t.msgWait || !t.isIconic || !t.enumWindows || !t.threadProcess || !t.getWindow || !t.className) return false;
    g_user = t;
    return true;
}

uint64_t QpcUs()
{
    if (f_clockUs) return f_clockUs();
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return QpcToMicroseconds(static_cast<uint64_t>(now.QuadPart), static_cast<uint64_t>(freq.QuadPart));
}
void AtomicMax(std::atomic<uint64_t>& a, uint64_t v)
{
    uint64_t seen = a.load(std::memory_order_relaxed);
    while (v > seen && !a.compare_exchange_weak(seen, v, std::memory_order_relaxed)) {}
}

bool Active() { return g_installed && g_mode.load(std::memory_order_relaxed) != 0 && g_off.load(std::memory_order_relaxed) == 0; }

// Off for the session: nothing is taken, held, clamped or redrawn from here; a buffer still held goes at the next unlock.
// (The game thread's marks and the collection barrier go on: a redraw can be in flight on the render thread right now.)
void SetOff(Why why, const char* detail = "")
{
    int none = 0;
    if (!g_off.compare_exchange_strong(none, static_cast<int>(why))) return;
    g_modeSerial.fetch_add(1);
    g_hold.on.store(false);
    CrashEvent(kEvKey, static_cast<uint64_t>(why), 0, 0, "loadmove off");
    Log("[loadmove] switched off until the game is started again: %s%s%s (the loading screen stands still in long steps, as without this key)",
        WhyName(why), *detail ? ": " : "", detail);
}

// ---- the engine's objects ----
uint32_t ListsOf(const void* buffer, const void** out, uint32_t cap)
{
    const auto* b = static_cast<const uint8_t*>(buffer);
    const uint8_t* data;
    int32_t num;
    memcpy(&data, b + kBufferLists, sizeof data);
    memcpy(&num, b + kBufferNum, sizeof num);
    if (!data || num <= 0 || num > 64) return 0;
    for (int32_t i = 0; i < num && static_cast<uint32_t>(i) < cap; ++i) memcpy(&out[i], data + 16 * i, sizeof(void*));
    return static_cast<uint32_t>(num);
}

ObjItem ItemOf(int32_t index)
{
    ObjItem it;
    const uint8_t* const arr = g.objectArray;
    if (!arr || index < 0) return it;
    int32_t num;
    memcpy(&num, arr + kArrayNum, sizeof num);
    if (index >= num) return it;
    const uint8_t* const* chunks;
    memcpy(&chunks, arr + kArrayChunks, sizeof chunks);
    const uint8_t* const chunk = chunks ? chunks[index >> 16] : nullptr;
    if (!chunk) return it;
    const uint8_t* const item = chunk + kItemSize * (index & 0xFFFF);
    memcpy(&it.obj, item, sizeof it.obj);
    memcpy(&it.flags, item + kItemFlags, sizeof it.flags);
    memcpy(&it.serial, item + kItemSerial, sizeof it.serial);
    it.ok = true;
    return it;
}

int32_t* SceneCount(uint8_t* renderer)
{
    uint8_t* policy;
    memcpy(&policy, renderer + kRendererPolicy, sizeof policy);
    if (!policy) return nullptr;
    uint8_t* manager;
    memcpy(&manager, policy + kPolicyManager, sizeof manager);
    return manager ? reinterpret_cast<int32_t*>(manager + kManagerSceneCount) : nullptr;
}

// The policy's two buffers and the list's counts, as they are now (render thread; the list is ours while the frame is kept)
DrawData ReadDrawData(uint8_t* renderer, const void* list)
{
    DrawData d;
    const uint8_t* policy;
    memcpy(&policy, renderer + kRendererPolicy, sizeof policy);
    if (!policy || !list) return d;
    const auto read = [](const uint8_t* at, auto* out) { memcpy(out, at, sizeof *out); };
    read(policy + kPolicyVertexBuffer, &d.vertexBuffer);
    read(policy + kPolicyIndexBuffer, &d.indexBuffer);
    read(policy + kPolicyVertexSize, &d.vertexSize);
    read(policy + kPolicyIndexSize, &d.indexSize);
    read(policy + kPolicyVertexUsed, &d.vertexUsed);
    read(policy + kPolicyIndexUsed, &d.indexUsed);
    const uint8_t* const batchData = static_cast<const uint8_t*>(list) + kListBatchData;
    read(batchData + kFinalVertices, &d.vertices);
    read(batchData + kFinalIndices, &d.indices);
    return d;
}

// The redraw itself: the frame's parameters with later times and "clear", no scenes for the length of the call (a level's
// scene can be gone while the list still names it; with none the engine uses its own "no scene" view for every batch).
// dataSent: the two buffers still hold this list's vertices and indices. The list then says "no vertices" for the length of the
// call, so BuildRenderingBuffers returns before its write. Nothing else in the draw reads that count (UE 5.3.2: only that function
// and its command on the RHI thread, which the real draw queued and which has run: the redraw waited for its fence).
void RedrawCall(DrawFn draw, uint8_t* renderer, void* cmdList, void* viewport, void* list, const uint8_t* captured, double real, double world,
                bool dataSent)
{
    alignas(8) uint8_t params[kParamsSize];
    memcpy(params, captured, kParamsSize);
    memcpy(params + kParamReal, &real, sizeof real);
    memcpy(params + kParamWorld, &world, sizeof world);
    params[kParamClear] = 1;
    int32_t* const count = SceneCount(renderer);
    const int32_t saved = count ? *count : 0;
    if (count) *count = 0;
    int32_t* const vertices = dataSent && list ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(list) + kListBatchData + kFinalVertices) : nullptr;
    const int32_t savedVertices = vertices ? *vertices : 0;
    if (vertices) *vertices = 0;
    draw(renderer, cmdList, viewport, list, params);
    if (vertices) *vertices = savedVertices;
    if (count) *count = saved;
}

// ---- render thread ----
struct Capture {
    bool valid = false;
    uint8_t* renderer = nullptr;
    void *cmdList = nullptr, *viewport = nullptr, *list = nullptr;
    uint8_t params[kParamsSize] = {};  // copied into an aligned block for every call
    uint32_t recordId = 0, page = 0, gcEpoch = 0, fgSwitches = 0, nRes = 0, modeSerial = 0;
    uint32_t size[4] = {};
    uint64_t atUs = 0;
    void* fence = nullptr;
    bool fenceQueued = false;
    DrawData data;          // the policy's buffers right after this frame's own draw
    bool dataSent = false;  // ... and they hold this list's vertices; false for the rest of the frame once they were found changed
    ResEntry res[kMaxRes];
};
struct RenderState {
    Capture cap;
    Pacer pacer;
    ShownTime shown;
    void* redrawFence = nullptr;
    bool redrawFenceQueued = false;
    uint32_t page = 0, lastRecord = 0, drawsForRecord = 0, offFrames = 0, pageFirstSwitches = 0;
    bool multiPrev = false, pageHasCapture = false;
    Why pageStop = Why::Go;
    uint64_t fenceLateSinceUs = 0, lastPresentUs = 0, lastHeartbeatUs = 0;
    uint32_t blockedMask = 0;
    StandTime stand;              // the stretch without a picture that runs now
    Why notTaken = Why::NoCapture;  // why the last real frame is not kept (any more)
};
RenderState rt;


bool FencePassed(void* event, bool queued)
{
    if (!queued) return false;
    if (event) return f_fenceDone(event);
    return f_fenceState() == 1 && f_rhiThread() == 0;  // no event: only "passed" when there is no RHI thread at all
}

void DropCapture(RenderState& r)
{
    Capture& c = r.cap;
    c.valid = false;
    if (c.fence) f_fenceRelease(c.fence);
    c.fence = nullptr;
    c.fenceQueued = false;
    g_hold.named.store(nullptr);
}

void NotePresent(RenderState& r, uint64_t nowUs)
{
    if (r.lastPresentUs && g_pageUp.load(std::memory_order_relaxed) != 0 && nowUs > r.lastPresentUs) {
        const uint64_t gap = nowUs - r.lastPresentUs;
        r.stand.Charge(nowUs, Why::Frame);  // what is left since the last heartbeat: a frame is being drawn
        s_pageUs.fetch_add(gap, std::memory_order_relaxed);
        if (gap >= StandTime::kSeenUs) {  // a stop that can be seen
            s_gaps28.fetch_add(1, std::memory_order_relaxed);
            s_stand28Us.fetch_add(gap, std::memory_order_relaxed);
        }
        if (gap >= StandTime::kStandUs) {
            s_gaps50.fetch_add(1, std::memory_order_relaxed);
            s_standUs.fetch_add(gap, std::memory_order_relaxed);
            for (int i = 0; i < kWhys; ++i)
                if (r.stand.us[i]) s_standWhyUs[i].fetch_add(r.stand.us[i], std::memory_order_relaxed);
        }
        if (gap > s_longestGapUs.load(std::memory_order_relaxed)) {
            AtomicMax(s_longestGapUs, gap);
            s_longestGapWhy.store(static_cast<int>(r.stand.Most()), std::memory_order_relaxed);
        }
    }
    r.lastPresentUs = nowUs;
    r.blockedMask = 0;
    r.stand.Clear(nowUs);
}

void NoteBlocked(RenderState& r, Why why)
{
    const uint32_t bit = 1u << static_cast<uint32_t>(why);
    r.stand.Charge(QpcUs(), why == Why::NoCapture ? r.notTaken : why);  // no frame kept: the reason is why the last one was not
    if (r.blockedMask & bit) return;  // once per stretch without a picture
    r.blockedMask |= bit;
    s_blocked[static_cast<int>(why)].fetch_add(1, std::memory_order_relaxed);
}

int ResourceType(const uint8_t* res)
{
    void* const* vtable;
    memcpy(&vtable, res, sizeof vtable);
    void* const fn = vtable ? vtable[2] : nullptr;  // FSlateShaderResource::GetType
    if (!fn || (!g_testing && !Game().text.Contains(fn))) return 99;
    return reinterpret_cast<int (*)(const void*)>(fn)(res);
}

int DlssSetting()
{
    if (!g.dlssData) return -1;
    const int32_t* data;
    memcpy(&data, g.dlssData, sizeof data);
    return data ? (*data != 0 ? 1 : 0) : -1;
}

// Windows' DLL load notification, under the loader lock, before the DLL's own code runs: a count, nothing else. So from the
// moment a layer is in the process the last reading no longer holds and no frame is taken or redrawn until the next one.
void CALLBACK OnModuleEvent(ULONG reason, const void*, void*)
{
    if (reason == 1) g_moduleLoads.fetch_add(1, std::memory_order_release);  // LDR_DLL_NOTIFICATION_REASON_LOADED
}
void WatchModules()
{
    using RegisterFn = LONG(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const void*, void*), void*, void**);
    static void* cookie = nullptr;
    if (!cookie) {
        const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        const auto reg = nt ? reinterpret_cast<RegisterFn>(GetProcAddress(nt, "LdrRegisterDllNotification")) : nullptr;
        if (!reg || reg(0, &OnModuleEvent, nullptr, &cookie) != 0) cookie = nullptr;
    }
    g_moduleWatch.store(cookie ? 1 : -1, std::memory_order_release);
}
// No DLL has been loaded since the last reading of the modules. Without the notification that is not known: then the modules
// are read again at every loading screen's start, and a reading counts until the next one.
bool LayerReadHolds()
{
    return g_moduleWatch.load(std::memory_order_acquire) != 1 ||
           g_layerAt.load(std::memory_order_relaxed) == g_moduleLoads.load(std::memory_order_acquire);
}

OtherFg OthersNow()
{
    OtherFg o;
    o.key = g_mode.load(std::memory_order_relaxed);
    o.dlssSetting = DlssSetting();
    const int layer = g_layer.load(std::memory_order_acquire);
    o.foreignGenerator = g_foreignLibrary.load(std::memory_order_relaxed) != nullptr || layer == 1;
    o.layerLooked = layer == 1 || (layer == 0 && LayerReadHolds());
    o.dlssLibrary = g_dlssLibrary.load(std::memory_order_relaxed);
    return o;
}

// Every batch of the frame is of a kind we redraw, and every texture and material it names is alive: Go, with the resources
// stored. Runs in the real draw's own render command, so nothing it reads can be freed meanwhile, whatever the game thread
// collects: a texture or a material that dies after the frame was posted waits, before it is destroyed, for a render command
// queued behind this draw (UTexture and UMaterial(Instance)::IsReadyForFinishDestroy, UE 5.3.2). That is what the engine's
// own draw relies on, too. collecting: a collection runs right now, its marks are not final and are not looked at. crossed:
// one ran since the frame was posted, so a struct without an object may have lost it since. Every redraw checks all of it again,
// inside the barrier, with no collection running (ResStill).
Why Analyse(uint8_t* list, Capture& c, bool mark, bool collecting, bool crossed)
{
    uint8_t* const batchData = list + kListBatchData;
    uint8_t* batches;
    int32_t num;
    memcpy(&batches, batchData, sizeof batches);
    memcpy(&num, batchData + kBatchesNum, sizeof num);
    if (num < 0 || (num && !batches)) return Why::Kind;
    if (static_cast<uint32_t>(num) > kMaxBatches) return Why::TooMany;
    c.nRes = 0;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const b = batches + size_t{kBatchSize} * i;
        const uint8_t* res;
        const void *custom, *instance;
        memcpy(&res, b + kBatchResource, sizeof res);
        memcpy(&custom, b + kBatchCustom, sizeof custom);
        memcpy(&instance, b + kBatchInstance, sizeof instance);
        const uint8_t shader = b[kBatchShader];
        const int type = res ? ResourceType(res) : -1;
        bool mask = false;
        if (type == 2) {
            const void* m;
            memcpy(&m, res + kMaterialMask, sizeof m);
            mask = m != nullptr;
        }
        Why why;
        const BatchKind kind = ClassifyBatch(shader, custom != nullptr, instance != nullptr, type, mask, &why);
        if (kind == BatchKind::Refused) return why;
        if (kind != BatchKind::Texture && kind != BatchKind::Material) continue;
        bool known = false;
        for (uint32_t k = 0; k < c.nRes; ++k) known = known || c.res[k].res == res;
        if (known) continue;
        if (c.nRes >= kMaxRes) {
            AtomicMax(s_mostRes, kMaxRes + 1);
            return Why::TooMany;
        }
        ResEntry e;
        e.res = res;
        e.material = kind == BatchKind::Material;
        memcpy(&e.obj, res + kResObject, sizeof e.obj);
        if (e.material) {
            memcpy(&e.proxy, res + kResProxy, sizeof e.proxy);
            if (!e.obj || !e.proxy) return Why::Lost;
        }
        if (!e.obj && crossed) return Why::Lost;
        if (e.obj) {
            memcpy(&e.index, e.obj + kObjIndex, sizeof e.index);
            const ObjItem it = ItemOf(e.index);
            // serial 0 = nobody holds a weak pointer to it: a reused slot could not be told apart, so it is not taken
            if (!it.ok || it.obj != e.obj || (!collecting && (it.flags & kItemDead)) || it.serial == 0) return Why::Lost;
            e.serial = it.serial;
        }
        c.res[c.nRes++] = e;
    }
    AtomicMax(s_mostRes, c.nRes);
    if (mark)  // a second MergeRenderBatches then appends nothing and the vertex upload repeats the same data
        for (int32_t i = 0; i < num; ++i) batches[size_t{kBatchSize} * i + kBatchBits] |= kBatchMerged;
    return Why::Go;
}

Why DecideCapture(RenderState& r, const RecordView* rec, bool pageUp, uint8_t* renderer, void* cmdList, void* viewport, void* list,
                  const uint8_t* params, uint64_t nowUs)
{
    if (!rec) return Why::Record;
    if (rec->id != r.lastRecord) {
        r.multiPrev = r.drawsForRecord > 1;
        r.lastRecord = rec->id;
        r.drawsForRecord = 0;
    }
    ++r.drawsForRecord;
    if (!pageUp || !rec->pageUp) return Why::Page;
    if (!rec->viewportDrawn) return Why::Nested;
    if (!rec->hideBit) return Why::World;
    if (rec->nLists != 1 || r.drawsForRecord != 1 || r.multiPrev) return Why::MultiDraw;
    const bool dry = g_dry.load(std::memory_order_relaxed);
    const uint32_t modeSerial = g_modeSerial.load();  // before the mode is read below: a change after this drops the frame
    const uint32_t switches = f_fgSwitches();
    const int quiet = f_fgQuiet();
    r.offFrames = quiet == 1 ? r.offFrames + 1 : 0;
    const OtherFg others = OthersNow();
    if (const Why other = OtherFgRule(others); other != Why::Go) {
        if (others.dlssSetting > 0) SetOff(Why::Dlss, "DLSS frame generation is on");
        return other;
    }
    if (r.pageStop != Why::Go) return r.pageStop;
    if (quiet != 1) return Why::Fg;  // a frame is only taken when it was drawn with frame generation already off
    if (o_composite(viewport)) return Why::HdrComposite;
    Capture& c = r.cap;
    // The travel step begins with a collection, often before the render thread has drawn the frame posted just before it.
    // Refusing that frame would leave the whole step, the longest of a load, without a redraw (probe 1: 4 of 10 loading screens).
    const bool quietGc = g_barrier.Enter();
    const bool crossed = !quietGc || rec->gcEpoch != g_gcEpoch.load();
    const Why why = Analyse(static_cast<uint8_t*>(list), c, !dry, !quietGc, crossed);
    if (quietGc) g_barrier.Leave();
    if (why != Why::Go) return why;
    if (crossed) s_gcCaptures.fetch_add(1, std::memory_order_relaxed);
    c.renderer = renderer;
    c.data = g.dataLayout ? ReadDrawData(renderer, list) : DrawData{};  // the frame's own draw, just now, was the last to write these buffers
    c.dataSent = DrawDataSent(c.data);
    c.cmdList = cmdList;
    c.viewport = viewport;
    c.list = list;
    memcpy(c.params, params, kParamsSize);
    c.recordId = rec->id;
    c.page = r.page;
    c.gcEpoch = rec->gcEpoch;
    c.fgSwitches = switches;
    c.modeSerial = modeSerial;
    c.atUs = nowUs;
    for (int i = 0; i < 4; ++i) memcpy(&c.size[i], static_cast<const uint8_t*>(viewport) + kViewportSize4[i], sizeof c.size[i]);
    if (!r.pageHasCapture) {
        r.pageHasCapture = true;
        r.pageFirstSwitches = switches;
    }
    c.valid = true;
    if (!dry) g_hold.named.store(list);  // the RHI thread keeps this list's buffer at its unlock
    if (!dry || g_dryFence.load(std::memory_order_relaxed)) {
        // This frame's present must have passed the RHI thread before the first redraw. No dispatch of our own here: the
        // frame's EndFrame hands this fence over together with the buffer's unlock, which the hold needs as well.
        c.fence = f_queueFence();
        c.fenceQueued = true;
    }
    return Why::Go;
}

// H1, render thread: a real draw of a window (our redraws call the trampoline, never this)
void DrawWindowHook(void* renderer, void* cmdList, void* viewport, void* list, const uint8_t* params)
{
    // Every list drawn is known, also while the key is 0 or the fix is off: the unlock hook tells the game window's buffers
    // by it, and a buffer still kept from before must be released by the next of them.
    if (g_installed && list) g_hold.Know(list);
    if (!Active() || !params || !list) {
        if (g_installed && rt.cap.valid) DropCapture(rt);  // switched off live: the frame taken before is not kept for later
        rt.lastPresentUs = 0;                              // ... and the time until the key comes back is not a stretch without a picture
        o_draw(renderer, cmdList, viewport, list, params);
        return;
    }
    RenderState& r = rt;
    DropCapture(r);  // redraws of the frame before are over: none is in flight, this is the render thread
    const uint32_t page = g_pageSerial.load();
    const bool pageUp = g_pageUp.load() != 0;
    if (page != r.page) {
        r.page = page;
        r.pacer.Page();
        r.pageHasCapture = false;
        r.pageStop = Why::Go;
        r.fenceLateSinceUs = 0;
        r.shown.PageDown();
    }
    if (!pageUp) r.shown.PageDown();
    RecordView rec;
    const bool haveRec = g_records.FindByList(list, &rec);
    alignas(8) uint8_t clamped[kParamsSize];
    const uint8_t* use = params;
    if (pageUp && !g_dry.load(std::memory_order_relaxed)) {
        double world;
        memcpy(&world, params + kParamWorld, sizeof world);
        if (r.shown.Clamp(&world)) {  // this frame's own time lies before what a redraw already showed: no step back
            memcpy(clamped, params, kParamsSize);
            memcpy(clamped + kParamWorld, &world, sizeof world);
            use = clamped;
            s_clamps.fetch_add(1, std::memory_order_relaxed);
        }
    }
    o_draw(renderer, cmdList, viewport, list, use);
    const uint64_t now = QpcUs();
    NotePresent(r, now);
    r.pacer.RealPresent(now);
    const Why why = DecideCapture(r, haveRec ? &rec : nullptr, pageUp, static_cast<uint8_t*>(renderer), cmdList, viewport, list, use, now);
    r.notTaken = why == Why::Go ? Why::NoCapture : why;
    if (why == Why::Go) {
        s_captures.fetch_add(1, std::memory_order_relaxed);
        if (!s_firstCaptureLogged.exchange(true))
            Log("[loadmove] first loading-screen frame taken: %u textures and materials, RHI thread %s%s", r.cap.nRes,
                f_rhiThread() == 1 ? "yes" : f_rhiThread() == 0 ? "no" : "not known", g_dry.load() ? " (probe: nothing is held or drawn)" : "");
    } else if (why != Why::Page) {
        s_refused[static_cast<int>(why)].fetch_add(1, std::memory_order_relaxed);
    }
}

// H3, render thread, after the heartbeat command: one redraw if every rule allows it
void RedrawStep()
{
    if (!Active()) return;
    RenderState& r = rt;
    const uint64_t now = QpcUs();
    const bool pageUp = g_pageUp.load() != 0;
    if (pageUp && r.lastHeartbeatUs && now > r.lastHeartbeatUs) AtomicMax(s_heartbeatGapUs, now - r.lastHeartbeatUs);
    r.lastHeartbeatUs = now;
    Capture& c = r.cap;
    const bool dry = g_dry.load(std::memory_order_relaxed);
    const bool fences = !dry || g_dryFence.load(std::memory_order_relaxed);
    // the key, the probe or the session switch changed since the frame was taken (0 -> 1 live, probe -> real): not this frame
    if (c.valid && c.modeSerial != g_modeSerial.load()) DropCapture(r);
    Why why = Why::NoCapture;
    RecordView rec;
    if (c.valid && r.pageStop != Why::Go) why = r.pageStop;
    else if (c.valid) {
        const bool haveRec = g_records.Read(c.recordId, &rec);
        GateIn in;
        in.on = true;
        in.captureValid = true;
        in.pageUp = pageUp && c.page == g_pageSerial.load();
        in.captureRecord = c.recordId;
        in.newestRecord = g_records.Newest();
        in.inPost = g_inPost.load() != 0;
        in.recordExited = haveRec && rec.exited;
        in.flushSeq = g_flushSeq.load();
        in.flushAtPost = haveRec ? rec.flushAtPost : in.flushSeq + 1;
        in.flushAtExit = haveRec ? rec.flushAtExit : in.flushSeq + 1;
        in.gcPause = g_barrier.gcPause.load();
        in.inFrame = g_inFrame.load() != 0;
        in.engineFlush = g.flushRunning && *reinterpret_cast<const volatile int32_t*>(g.flushRunning) != 0;
        in.suspended = g.suspended && *reinterpret_cast<const volatile int32_t*>(g.suspended) != 0;
        in.holdConfirmed = dry || g_hold.heldList.load() == c.list;
        in.fencesPassed = !fences || (FencePassed(c.fence, c.fenceQueued) && (!r.redrawFenceQueued || FencePassed(r.redrawFence, true)));
        why = Gate(in);
        if (why == Why::Go) {
            // Only now the viewport's own memory: the flush count was read above and has not moved, so the game thread has
            // not passed a flush since the frame, and what it deletes behind a flush lives until this command returns.
            const HWND window = g_window.load(std::memory_order_relaxed);
            in.minimised = window && g_user.isIconic && g_user.isIconic(window);
            for (int i = 0; i < 4; ++i) {
                uint32_t v;
                memcpy(&v, static_cast<const uint8_t*>(c.viewport) + kViewportSize4[i], sizeof v);
                in.sizeSame = in.sizeSame && v == c.size[i];
            }
            why = Gate(in);
        }
        if (why == Why::Go) {
            FgIn f;
            static_cast<OtherFg&>(f) = OthersNow();
            f.quiet = f_fgQuiet();
            f.switchesNow = f_fgSwitches();
            f.switchesAtCapture = c.fgSwitches;
            f.pageHasCapture = r.pageHasCapture;
            f.switchesAtPageFirst = r.pageFirstSwitches;
            f.offFrames = r.offFrames;
            f.need = g_fgFrames.load(std::memory_order_relaxed);
            switch (FgRule(f)) {
            case FgVerdict::Go: break;
            case FgVerdict::Pause:
                why = OtherFgRule(f);
                if (why == Why::Go) why = Why::Fg;
                break;
            case FgVerdict::StopPage:  // frame generation came on after this page's first frame: nothing more on this page
                r.pageStop = why = Why::Fg;
                break;
            case FgVerdict::OffSession:
                SetOff(Why::Dlss, "DLSS frame generation is on");
                why = Why::Dlss;
                break;
            }
        }
        if (why == Why::Fence) {  // the RHI thread is behind: wait; two seconds of it ends the redraws of this page
            if (!r.fenceLateSinceUs) r.fenceLateSinceUs = now;
            else if (now - r.fenceLateSinceUs > 2000000) r.pageStop = Why::Fence;
        } else r.fenceLateSinceUs = 0;
        if (why == Why::Go) {
            PacerCfg cfg;
            cfg.maxRunMs = g_maxRunMs.load(std::memory_order_relaxed);
            cfg.maxRunSlowMs = g_maxRunSlowMs.load(std::memory_order_relaxed);
            why = r.pacer.Want(now, cfg);
            if (why == Why::Slow) r.pageStop = Why::Slow;
        }
    }
    if (why != Why::Go) {
        NoteBlocked(r, why);
        return;
    }
    // In flight from here: a collection waits at its barrier until we leave. Read again what may have moved meanwhile.
    if (!g_barrier.Enter()) {
        NoteBlocked(r, Why::Gc);
        return;
    }
    if (g_flushSeq.load() != rec.flushAtPost || g_records.Newest() != c.recordId || g_inPost.load() != 0 || g_pageUp.load() == 0) {
        g_barrier.Leave();
        NoteBlocked(r, Why::Record);
        return;
    }
    for (uint32_t i = 0; i < c.nRes; ++i) {
        if (ResStill(c.res[i], &ItemOf)) continue;
        c.valid = false;  // dead until the next real frame
        r.notTaken = Why::Lost;
        g_barrier.Leave();
        NoteBlocked(r, Why::Lost);
        return;
    }
    c.gcEpoch = g_gcEpoch.load();
    // After a redraw (the probe: where one would have run): one fence outstanding, so the next redraw waits until the RHI
    // thread has presented this one. The fence goes to the RHI thread at once: nothing else dispatches the immediate list
    // before the game thread's next EndFrame. Without an RHI thread there is no event and nothing to hand over.
    const auto fenceAndDispatch = [&r] {
        if (r.redrawFence) f_fenceRelease(r.redrawFence);
        r.redrawFence = f_queueFence();
        r.redrawFenceQueued = true;
        if (!r.redrawFence) return;
        if (f_dispatch()) s_dispatches.fetch_add(1, std::memory_order_relaxed);
        else s_dispatchFails.fetch_add(1, std::memory_order_relaxed);  // then the fence rule stops this loading screen after 2 s
    };
    if (dry) {  // probe: this is where a redraw would have run
        if (fences) fenceAndDispatch();
        g_barrier.Leave();
        r.pacer.Redraw(now, 0);
        NotePresent(r, now);
        s_dryRedraws.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const double elapsed = static_cast<double>(now - c.atUs) / 1e6;
    double real, world;
    memcpy(&real, c.params + kParamReal, sizeof real);
    memcpy(&world, c.params + kParamWorld, sizeof world);
    const double shown = r.shown.Redraw(world, elapsed);
    if (c.dataSent && !DrawDataSame(c.data, ReadDrawData(c.renderer, c.list))) c.dataSent = false;
    RedrawCall(o_draw, c.renderer, c.cmdList, c.viewport, c.list, c.params, real + elapsed, shown, c.dataSent);
    if (c.dataSent) {
        s_dataKept.fetch_add(1, std::memory_order_relaxed);
        s_dataBytes.store(static_cast<uint64_t>(c.data.vertexSize) + static_cast<uint64_t>(c.data.indexSize), std::memory_order_relaxed);
    } else if (c.data.vertices > 0) s_dataSent.fetch_add(1, std::memory_order_relaxed);
    fenceAndDispatch();
    g_barrier.Leave();
    const uint64_t end = QpcUs();
    const uint32_t took = static_cast<uint32_t>(end - now);
    r.pacer.Redraw(end, took);
    NotePresent(r, end);
    s_redraws.fetch_add(1, std::memory_order_relaxed);
    s_redrawUs.fetch_add(took, std::memory_order_relaxed);
    if (took > Pacer::kSlowRedrawUs) s_slowRedraws.fetch_add(1, std::memory_order_relaxed);
}

uint64_t HeartbeatHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const uint64_t result = o_heartbeat(a, b, c, d);
    if (g_installed) {
        // without threaded rendering the heartbeat thread runs this body itself: only the thread that begins frames may draw
        const DWORD renderThread = g_renderThread.load(std::memory_order_relaxed);
        if (GetCurrentThreadId() == renderThread) RedrawStep();
        else if (!renderThread) s_earlyThread.fetch_add(1, std::memory_order_relaxed);  // start-up: no frame has begun yet, so it is not known
        else if (Active()) s_otherThread.fetch_add(1, std::memory_order_relaxed);
    }
    return result;
}

void RenderFrameBegun()  // BeginFrame's detour (translate_frame_fence.cpp), render thread
{
    g_renderThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    g_inFrame.store(1);
}

uint64_t EndFrameHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    g_inFrame.store(0);
    return o_endFrame(a, b, c, d);
}

// H2, RHI thread (the render thread when there is none): atomics only, never a lock, never a wait
uint64_t UnlockHook(uint64_t buffer, uint64_t, uint64_t, uint64_t)
{
    if (!g_installed || !buffer) return o_unlock(buffer, 0, 0, 0);
    const uint32_t faults = g_hold.faults.load();
    g_hold.OnUnlock(
        reinterpret_cast<void*>(buffer), &ListsOf, [](void* b) { o_unlock(reinterpret_cast<uint64_t>(b), 0, 0, 0); },
        [](void* b) { return static_cast<const uint8_t*>(b)[kBufferLocked] != 0; });
    if (g_hold.faults.load() != faults) SetOff(Why::Hold, "an unlock came for a draw buffer that was not locked");
    return 0;
}

// ---- game thread ----
uint64_t RedrawViewportsHook(uint64_t engine, uint64_t b, uint64_t c, uint64_t d)
{
    if (g_installed && engine) {
        const uint8_t* viewport;
        memcpy(&viewport, reinterpret_cast<const uint8_t*>(engine) + g.viewportOffset, sizeof viewport);
        uint32_t bits = 0;
        if (viewport) memcpy(&bits, viewport + kHideOffset, sizeof bits);
        g_records.ViewportDraw((bits & kHideBit) != 0);  // from here no redraw of the frame before
    }
    return o_redrawViewports(engine, b, c, d);
}

uint64_t DrawWindowsHook(uint64_t renderer, uint64_t buffer, uint64_t c, uint64_t d)
{
    if (!g_installed || !buffer) return o_drawWindows(renderer, buffer, c, d);
    const void* lists[kRecordLists] = {};
    const uint32_t n = ListsOf(reinterpret_cast<const void*>(buffer), lists, kRecordLists);
    g_inPost.fetch_add(1);
    g_records.Post(lists, n, g_pageUp.load() != 0, g_flushSeq.load(), g_gcEpoch.load());
    const uint64_t result = o_drawWindows(renderer, buffer, c, d);
    g_records.Exit(g_flushSeq.load());  // a flush inside (a screenshot, the font cache's) leaves the two counts apart
    g_inPost.fetch_sub(1);
    return result;
}

// The libraries that are told by name: at every loading screen's start (game thread) and once a second (monitor thread).
void LookAtLibraries()
{
    const wchar_t* foreign = nullptr;
    // NvPresent64.dll: NVIDIA Smooth Motion, frame generation in the driver. Whether it is on cannot be read, so loaded counts.
    for (const wchar_t* lib : {L"libxess_fg.dll", L"dlssg_to_fsr3_amd_is_better.dll", L"NvPresent64.dll"})
        if (!foreign && f_moduleLoaded(lib)) foreign = lib;
    g_foreignLibrary.store(foreign, std::memory_order_relaxed);
    g_dlssLibrary.store(f_moduleLoaded(L"sl.dlss_g.dll") || f_moduleLoaded(L"nvngx_dlssg.dll"), std::memory_order_relaxed);
}
// The loaded modules are read for a swap-chain layer (a few milliseconds). Game thread, at a loading screen's start (pageStart):
// the first time, again while the list could not be read, and when a DLL was loaded since the last reading. Monitor thread,
// once a second: only that last case, so that a layer that loads with the world or attaches during play is known within about
// a second (and is refused from its load on, see LayerReadHolds). What GpuMenuShot has found for itself counts as well.
// Never two readings at once: whoever comes second leaves it to the other one, and the answer stays "not read" until then.
void LookAtLayers(bool pageStart)
{
    const int seen = g_layer.load(std::memory_order_acquire);
    if (seen == 1 || (!pageStart && (seen < 0 || LayerReadHolds()))) return;
    if (g_layerReading.exchange(true, std::memory_order_acquire)) return;
    if (g_layer.load(std::memory_order_acquire) != 1) {
        if (seen < 0 || !LayerReadHolds() || g_moduleWatch.load(std::memory_order_relaxed) != 1) {
            const uint32_t at = g_moduleLoads.load(std::memory_order_acquire);  // in front of the reading: a DLL loaded meanwhile makes it void
            const uint64_t t0 = QpcUs();
            const char* name = nullptr;
            if (f_readLayers(&name, g_layerModule, sizeof g_layerModule)) {
                g_layerName = name;
                g_layerReadUs.store(QpcUs() - t0, std::memory_order_relaxed);
                if (!name) g_layerAt.store(at, std::memory_order_relaxed);  // with a layer found the old 0 must not hold again for a moment
                g_layer.store(name ? 1 : 0, std::memory_order_release);
            }
        }
        if (pageStart && g_layer.load(std::memory_order_relaxed) != 1 && f_layerSeen() == 1) {  // GpuMenuShot's answer is the game thread's
            g_layerModule[0] = 0;
            g_layerName = "a swap-chain layer (see the [gpushot] line)";
            g_layer.store(1, std::memory_order_release);
        }
    }
    g_layerReading.store(false, std::memory_order_release);
}


uint64_t g_dataSentAtUp = 0;  // game thread
void PageUp()
{
    if (g_pageUp.load() == 0) {  // before the page counts as up, so that its first frame already has the answer
        LookAtLibraries();
        LookAtLayers(true);
    }
    if (g_pageUp.exchange(1) == 0) {
        g_pageSerial.fetch_add(1);
        g_dataSentAtUp = s_dataSent.load();
        CrashEvent(kEvKey, g_pageSerial.load(), g_flushSeq.load(), g_records.Newest(), "loadmove page up");
    }
}
void PageDown()
{
    if (g_pageUp.exchange(0) == 0) return;
    CrashEvent(kEvKey, g_pageSerial.load(), s_redraws.load(), g_records.Newest(), "loadmove page down");
    if (const uint64_t sent = s_dataSent.load() - g_dataSentAtUp)  // should never be: named at the loading screen it belongs to
        Log("[loadmove] loading screen %u: %llu extra pictures found the vertices of the game's own picture changed and sent them again (about 2.3 MB of upload "
            "memory each)",
            g_pageSerial.load(), sent);
}

uint64_t SwitchHook(uint64_t self, uint64_t off, uint64_t c, uint64_t d)
{
    if (g_installed) {
        if (off & 0xFF) PageUp();  // world drawing off: the loading page is shown
        else PageDown();
    }
    return o_switch(self, off, c, d);
}

uint64_t HideHook(uint64_t self, uint64_t b, uint64_t c, uint64_t d)
{
    if (g_installed && self && reinterpret_cast<const uint8_t*>(self)[kPageShowing] != 0) PageDown();  // the page is taken down in this call
    return o_hide(self, b, c, d);
}

// One millisecond at most, and window messages sent to this thread are dispatched: without an RHI thread a present runs
// inside the redraw we wait for, and DXGI may send this thread's window a message from it (Epic's own waits pump for that).
// The pump is the engine's own PumpMessagesOutsideMainLoop: it sets GPumpingMessagesOutsideOfMainLoop around its
// PeekMessage, and with that flag the engine's window procedure queues what arrives (an activation after alt-tab, a resize)
// for its next normal message pump instead of running Slate and game handlers here, inside CollectGarbage with the
// collection lock held (UE 5.3.2 WindowsPlatformMisc.cpp, FWindowsApplication::DeferMessage).
void BarrierPump()
{
    if (!g_user.msgWait || !o_pump) {
        Sleep(1);
        return;
    }
    g_user.msgWait(0, nullptr, 1, QS_SENDMESSAGE, 0);
    o_pump();
}

// Whatever the key's value: a redraw can still be in flight when the key goes to 0 or the fix switches itself off.
uint64_t Collect(Fn4 original, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    if (!g_installed) return original(a, b, c, d);
    // Without a limit on purpose: going on while a redraw still reads would be a use after free. A wait that is not over after
    // a quarter of a second is told once, while it lasts, so that a hang here names itself in the log.
    const uint64_t t0 = QpcUs();
    bool told = false;
    const uint32_t waits = g_barrier.Stop([&] {
        BarrierPump();
        if (told || QpcUs() - t0 < kBarrierLateUs) return;
        told = true;
        s_barrierLate.fetch_add(1, std::memory_order_relaxed);
        Log("[loadmove] a garbage collection has waited %llu ms for a loading-screen picture that is still being drawn; it goes on waiting",
            static_cast<unsigned long long>((QpcUs() - t0) / 1000));
    });  // no redraw and no capture is in flight from here
    if (waits) AtomicMax(s_barrierLongestUs, QpcUs() - t0);
    s_collections.fetch_add(1, std::memory_order_relaxed);
    if (waits) s_barrierWaits.fetch_add(waits, std::memory_order_relaxed);
    g_inCollect.fetch_add(1);
    const uint64_t result = original(a, b, c, d);  // the whole collection, its broadcasts before and after included
    g_inCollect.fetch_sub(1);
    g_gcEpoch.fetch_add(1);
    g_barrier.Resume();
    return result;
}
uint64_t CollectFullHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return Collect(o_collectFull, a, b, c, d); }
uint64_t CollectStepHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return Collect(o_collectStep, a, b, c, d); }

// A flush inside the game's collection function is the collection's own (the per-redraw checks answer for what it frees);
// one made while the collection still waits at the barrier is not (a window message handled there could have made it). Any
// other caller may delete or reset something a redraw reads right after it: the captured frame is dead from here.
// callerRva: the return address as an exe offset, 0 = not in the game's code. true = this flush was let through (the travel handler's own, or the one a lab key names).
bool FlushSeen(uint32_t callerRva, bool inCollection)
{
    if (inCollection) return false;
    if (FlushAllowed(callerRva, g_travelFlush.load(std::memory_order_relaxed)) || FlushAllowed(callerRva, g_allowFlush.load(std::memory_order_relaxed))) {
        s_allowedFlushes.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    g_flushSeq.fetch_add(1);
    s_flushes.fetch_add(1, std::memory_order_relaxed);
    return false;
}
// The flush itself is over: only from here is a redraw "behind" it. One that was under way, or began before the engine marked
// its flush as running, ended inside the flush and belongs in front of it.
void FlushReturned(bool letThrough)
{
    (void)letThrough;  // only counted in the lab
}

uint64_t FlushHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    bool letThrough = false;
    if (g_installed) {
        const void* const caller = _ReturnAddress();
        const GameModule& game = Game();
        const bool inCollection = g_inCollect.load() != 0;
        letThrough = FlushSeen(game.text.Contains(caller) ? static_cast<uint32_t>(static_cast<const uint8_t*>(caller) - game.base) : 0, inCollection);
    }
    const uint64_t result = o_flush(a, b, c, d);
    FlushReturned(letThrough);
    return result;
}

// ---- finding ----
uint8_t* One(const GameModule& game, const char* pattern, const char* what, const char** why)
{
    const auto hits = FindAll(game.text, ParsePattern(pattern));
    if (hits.size() == 1) return hits[0];
    *why = what;
    return nullptr;
}
bool InRange(const uint8_t* p, const uint8_t* begin, size_t size) { return p >= begin && p < begin + size; }

const uint8_t* FindDlssData(const GameModule& game)
{
    const Pattern tail = ParsePattern(kCvarData);
    const uint8_t* found = nullptr;
    for (uint8_t* at : FindAll(game.text, ParsePattern(kCvarRegister))) {
        const uint8_t* const name = RipTarget(at + kCvarName, 3, 7);
        if (!game.rdata.Contains(name) || !game.rdata.Contains(name + sizeof kDlssCvar - 1) || memcmp(name, kDlssCvar, sizeof kDlssCvar) != 0) continue;
        for (size_t off = 0x40; off < 0x140; ++off) {
            if (!MatchesAt(at + off, tail)) continue;
            const uint8_t* const data = RipTarget(at + off + 13, 3, 7);
            if (!game.data.Contains(data) || (found && found != data)) return nullptr;
            found = data;
            break;
        }
    }
    return found;
}

// The return address of the travel handler's flush, or nullptr with the reason: the one build whose code BEHIND the flush was
// read to its end (Steam 19115871; that code makes the exception safe, and the pattern says nothing about it), one hit, the call
// goes to FlushRenderingCommands, and the text read right after it is the handler's own. Optional: without it the rest of the key works.
constexpr uint32_t kTravelBuildStamp = 0xF19077A4u, kTravelBuildSize = 0x9E1E000u;
const uint8_t* FindTravelFlush(const GameModule& game, const uint8_t* flush, const char** why)
{
    if (game.timeDateStamp != kTravelBuildStamp || game.sizeOfImage != kTravelBuildSize) {
        *why = "what this build of the game does after it was not checked";
        return nullptr;
    }
    const uint8_t* const at = One(game, kTravelFlush, "its flush was not found exactly once", why);
    if (!at) return nullptr;
    if (RipTarget(at + kTravelFlushCall, 1, 5) != flush) {
        *why = "the call found does not go to FlushRenderingCommands";
        return nullptr;
    }
    const uint8_t* const text = RipTarget(at + kTravelFlushText, 3, 7);
    if (!game.rdata.Contains(text) || !game.rdata.Contains(text + sizeof kTravelText - 1) || memcmp(text, kTravelText, sizeof kTravelText - 1) != 0) {
        *why = "the call found is not the travel handler's";
        return nullptr;
    }
    return at + kTravelFlushReturn;
}
// At the end of the installation: that flush no longer ends the redraws. Not found = one line, and value 1 works without it.
void AllowTravelFlush(const char* why)
{
    g_travelFlush.store(g.travelFlush ? static_cast<uint32_t>(g.travelFlush - Game().base) : 0);
    if (!g.travelFlush)
        Log("[loadmove] the game's travel handler is not taken (%s): its flush ends the extra pictures like any other, so the second "
            "part of a save load's, fast travel's or door's long step stands still; everything else of LoadingScreenKeepsMoving works", why);
}

// ---- detours ----
struct Spot {
    const char* name;
    uint8_t* at;
    uint8_t steal;     // whole instructions at the entry; 0 = `at` is a jmp rel32 thunk that is pointed at us instead
    int8_t ripAt;      // offset of a RIP-relative disp32 inside the stolen bytes, or -1
    uint8_t ripEnd;    // end of that instruction
    void* hook;
    void** original;
    uint8_t saved[5];
    bool placed;
};

size_t BuildTrampoline(const uint8_t* fn, size_t steal, int ripAt, size_t ripEnd, uint8_t* out, const uint8_t* runsAt)
{
    memcpy(out, fn, steal);
    if (ripAt >= 0) {
        int32_t disp;
        memcpy(&disp, fn + ripAt, sizeof disp);
        const int64_t moved = (fn + ripEnd + disp) - (runsAt + ripEnd);
        if (moved != static_cast<int32_t>(moved)) return 0;
        disp = static_cast<int32_t>(moved);
        memcpy(out + ripAt, &disp, sizeof disp);
    }
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint8_t* const resume = fn + steal;
    memcpy(out + steal, jmpAbs, sizeof jmpAbs);
    memcpy(out + steal + sizeof jmpAbs, &resume, sizeof resume);
    return steal + sizeof jmpAbs + sizeof resume;
}

bool Refuse(const char* why)
{
    Log("[loadmove] off: %s (nothing is changed; the loading screen behaves as without this key)", why);
    return false;
}

}  // namespace

bool FindLoadMove(const GameModule& game, LoadMoveSites* out, const char** why)
{
    static const char* none = "";
    if (!why) why = &none;
    LoadMoveSites s{};
    if (!(s.drawWindow = One(game, kDrawWindow, "the window draw function (DrawWindow_RenderThread) was not found exactly once", why))) return false;
    if (!(s.unlock = One(game, kUnlock, "the draw buffer's Unlock was not found exactly once", why))) return false;
    if (!(s.heartbeat = One(game, kHeartbeat, "the render-thread heartbeat command was not found exactly once", why))) return false;
    if (!(s.redrawViewports = One(game, kRedrawViewports, "RedrawViewports was not found exactly once", why))) return false;
    if (!(s.drawWindowsPrivate = One(game, kDrawWindowsPrivate, "DrawWindows_Private was not found exactly once", why))) return false;
    if (!(s.worldSwitch = One(game, kSwitch, "the loading screen's world-drawing switch was not found exactly once", why))) return false;
    if (!(s.pageHide = One(game, kHide, "the loading screen's hide function was not found exactly once", why))) return false;
    if (!(s.flush = One(game, kFlush, "FlushRenderingCommands was not found exactly once", why))) return false;
    if (!(s.collectGarbage = One(game, kCollectGarbage, "CollectGarbage was not found exactly once", why))) return false;
    if (RipTarget(s.pageHide + kHideSwitchCall, 1, 5) != s.worldSwitch || s.pageHide[kHideSwitchCall] != 0xE8) {
        *why = "the hide function does not call the world-drawing switch where expected";
        return false;
    }
    s.suspended = RipTarget(s.heartbeat + 11, 2, 6);
    s.flushRunning = RipTarget(s.heartbeat + 25, 2, 6);
    if (!game.data.Contains(s.suspended) || !game.data.Contains(s.flushRunning) || RipTarget(s.flush + kFlushCounter, 3, 7) != s.flushRunning) {
        *why = "the heartbeat's \"flush running\" counter is not the one FlushRenderingCommands raises";
        return false;
    }
    memcpy(&s.viewportOffset, s.redrawViewports + 19, sizeof s.viewportOffset);
    if (s.viewportOffset < 0x100 || s.viewportOffset > 0x4000 || (s.viewportOffset & 7)) {
        *why = "the engine's game viewport offset is not plausible";
        return false;
    }
    s.collectFull = RipTarget(s.collectGarbage + kCollectFullCall, 1, 5);
    s.collectStep = RipTarget(s.collectGarbage + kCollectStepCall, 1, 5);
    for (const uint8_t* thunk : {s.collectFull, s.collectStep})
        if (!game.text.Contains(thunk) || thunk[0] != 0xE9 || !game.text.Contains(RipTarget(thunk, 1, 5)) || s.collectFull == s.collectStep) {
            *why = "the garbage collection's two entry thunks are not as expected (or already redirected)";
            return false;
        }
    s.endFrame = FrameFenceEndFrame();
    if (!s.endFrame && FindFrameFence()) s.endFrame = FrameFenceEndFrame();
    if (!s.endFrame || !game.text.Contains(s.endFrame) || memcmp(s.endFrame, kEndFramePrologue, sizeof kEndFramePrologue) != 0) {
        *why = "the render thread's EndFrame was not found";
        return false;
    }
    // layout: the offsets this file reads, each carried by code that must be where it is expected
    s.compositeTest = One(game, kCompositeTest, "the HDR composition test was not found exactly once", why);
    s.drawElements = s.compositeTest ? One(game, kDrawElements, "the batch draw function was not found exactly once", why) : nullptr;
    if (!s.drawElements) return false;
    const uint8_t* const sizeAt = One(game, kViewportSize, "layout: the viewport's size fields", why);
    const uint8_t* const policyAt = sizeAt ? One(game, kPolicyBatch, "layout: the renderer's policy and the list's batch data", why) : nullptr;
    const uint8_t* const clearAt = policyAt ? One(game, kClearRead, "layout: the draw parameters' clear flag", why) : nullptr;
    const uint8_t* const paramsAt = clearAt ? One(game, kParamsWrite, "layout: the draw parameters", why) : nullptr;
    s.buildBuffers = paramsAt ? One(game, kBuildBuffers, "layout: the picture's vertex and index buffers (BuildRenderingBuffers)", why) : nullptr;
    s.dataLayout = s.buildBuffers && MatchesAt(s.buildBuffers, ParsePattern(kBuildBuffersData));
    const uint8_t* const sceneAt = s.buildBuffers ? One(game, kSceneCount, "layout: the resource manager's scene count", why) : nullptr;
    const uint8_t* const loopAt = sceneAt ? One(game, kBatchLoop, "layout: the render batch's fields", why) : nullptr;
    const uint8_t* const typeAt = loopAt ? One(game, kGetType, "layout: the resource's type call", why) : nullptr;
    const uint8_t* const textureAt = typeAt ? One(game, kTextureObject, "layout: the texture resource's object", why) : nullptr;
    const uint8_t* const proxyAt = textureAt ? One(game, kMaterialProxy, "layout: the material resource's proxy", why) : nullptr;
    const uint8_t* const mergeAt = proxyAt ? One(game, kBatchMerge, "layout: the render batch's merged bit and instance data", why) : nullptr;
    if (!mergeAt) return false;
    constexpr size_t kDrawWindowSize = 0x2AA0, kDrawElementsSize = 0x3C00, kDrawWindowsSize = 0x800;
    if (!InRange(sizeAt, s.drawWindow, kDrawWindowSize) || RipTarget(sizeAt + 3, 1, 5) != s.compositeTest ||
        !InRange(policyAt, s.drawWindow, kDrawWindowSize) || RipTarget(policyAt + kPolicyBatchCall, 1, 5) != s.buildBuffers ||
        !InRange(clearAt, s.drawWindow, kDrawWindowSize) || !InRange(paramsAt, s.drawWindowsPrivate, kDrawWindowsSize) ||
        !InRange(sceneAt, s.drawElements, kDrawElementsSize) || !InRange(loopAt, s.drawElements, kDrawElementsSize) ||
        !InRange(typeAt, s.drawElements, kDrawElementsSize) || !InRange(textureAt, s.drawElements, kDrawElementsSize) ||
        !InRange(proxyAt, s.drawElements, kDrawElementsSize)) {
        *why = "layout: an offset's code is not inside the function it belongs to";
        return false;
    }
    s.objectArray = FindObjectArrayFromDtor();
    if (!s.objectArray || !game.data.Contains(s.objectArray)) {
        *why = "the engine's object array was not found";
        return false;
    }
    // the engine's own message pump for waits outside its main loop, and the flag it sets around its PeekMessage
    if (!(s.pump = One(game, kPump, "the engine's message pump for waits (PumpMessagesOutsideMainLoop) was not found exactly once", why))) return false;
    s.pumpFlag = RipTarget(s.pump + kPumpRead, 3, 7);
    if (!game.data.Contains(s.pumpFlag) || RipTarget(s.pump + kPumpSet, 2, 7) != s.pumpFlag || RipTarget(s.pump + kPumpRestore, 2, 6) != s.pumpFlag) {
        *why = "the engine's message pump does not set and restore one flag as expected";
        return false;
    }
    s.dlssData = FindDlssData(game);  // optional: without it a loaded DLSS frame generation library counts as "on"
    s.travelFlush = FindTravelFlush(game, s.flush, &s.travelWhy);  // optional: AllowTravelFlush tells when it is missing
    *out = s;
    return true;
}

bool InstallLoadMove(bool beforeGameCode, int mode, int probe)
{
    const bool dry = probe != 0;
    if (g_installed) return true;
    if (!beforeGameCode) return Refuse("it can only be installed while the game starts");
    const GameModule& game = Game();
    const char* why = "";
    if (!LoadUser32(false)) return Refuse("user32's functions were not found");
    if (!g_found && !FindLoadMove(game, &g, &why)) return Refuse(why);
    g_found = true;
    if (!FindFrameFence() || !InstallFrameFence(beforeGameCode)) return Refuse("the render thread's frame start could not be hooked");
    // The RHI thread fences and their hand-over to the RHI thread. Without them no redraw could ever pass its gate (and the
    // second one would wait for the first one's fence until the game thread comes back), so then nothing is installed.
    if (!FindImmediateCommandList()) return Refuse("the render thread's immediate command list was not found (see the [fgrace] line)");
    if (!FindImmediateDispatch(&why)) return Refuse(why);

    Spot spots[] = {
        {"DrawWindow_RenderThread", g.drawWindow, 5, -1, 0, reinterpret_cast<void*>(&DrawWindowHook), reinterpret_cast<void**>(&o_draw)},
        {"FSlateDrawBuffer::Unlock", g.unlock, 5, -1, 0, reinterpret_cast<void*>(&UnlockHook), reinterpret_cast<void**>(&o_unlock)},
        {"heartbeat command", g.heartbeat, 11, 7, 11, reinterpret_cast<void*>(&HeartbeatHook), reinterpret_cast<void**>(&o_heartbeat)},
        {"RedrawViewports", g.redrawViewports, 5, -1, 0, reinterpret_cast<void*>(&RedrawViewportsHook), reinterpret_cast<void**>(&o_redrawViewports)},
        {"DrawWindows_Private", g.drawWindowsPrivate, 5, -1, 0, reinterpret_cast<void*>(&DrawWindowsHook), reinterpret_cast<void**>(&o_drawWindows)},
        {"world-drawing switch", g.worldSwitch, 6, -1, 0, reinterpret_cast<void*>(&SwitchHook), reinterpret_cast<void**>(&o_switch)},
        {"loading screen hide", g.pageHide, 6, -1, 0, reinterpret_cast<void*>(&HideHook), reinterpret_cast<void**>(&o_hide)},
        {"FlushRenderingCommands", g.flush, 11, 6, 11, reinterpret_cast<void*>(&FlushHook), reinterpret_cast<void**>(&o_flush)},
        {"EndFrame", g.endFrame, 5, -1, 0, reinterpret_cast<void*>(&EndFrameHook), reinterpret_cast<void**>(&o_endFrame)},
        {"collection (full)", g.collectFull, 0, -1, 0, reinterpret_cast<void*>(&CollectFullHook), reinterpret_cast<void**>(&o_collectFull)},
        {"collection (step)", g.collectStep, 0, -1, 0, reinterpret_cast<void*>(&CollectStepHook), reinterpret_cast<void**>(&o_collectStep)},
    };
    constexpr size_t kSlot = 64, kStubAt = 40;
    uint8_t* const region = AllocNearGame(0x1000);
    if (!region) return Refuse("no free memory near the game's code");
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    size_t n = 0;
    for (Spot& s : spots) {
        uint8_t* const slot = region + kSlot * n++;
        if (s.steal) {
            if (!BuildTrampoline(s.at, s.steal, s.ripAt, s.ripEnd, slot, slot)) return Refuse("a hook's code is out of reach");
            *s.original = slot;
        } else *s.original = RipTarget(s.at, 1, 5);
        memcpy(slot + kStubAt, jmpAbs, sizeof jmpAbs);
        memcpy(slot + kStubAt + sizeof jmpAbs, &s.hook, sizeof s.hook);
        if ((slot + kStubAt) - (s.at + 5) != static_cast<int32_t>((slot + kStubAt) - (s.at + 5))) return Refuse("a hook's code is out of reach");
    }
    o_composite = reinterpret_cast<CompositeFn>(g.compositeTest);
    o_pump = reinterpret_cast<void (*)()>(g.pump);
    DWORD old;
    VirtualProtect(region, 0x1000, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 0x1000);
    // The hooks pass straight through until "installed" is set at the end, so their order does not matter; a write that is
    // refused (another mod's hook at the site) takes all of ours out again.
    n = 0;
    const char* failed = nullptr;
    for (Spot& s : spots) {
        uint8_t* const stub = region + kSlot * n++ + kStubAt;
        memcpy(s.saved, s.at, sizeof s.saved);
        uint8_t jmp[5] = {0xE9};
        const int32_t rel = static_cast<int32_t>(stub - (s.at + 5));
        memcpy(jmp + 1, &rel, sizeof rel);
        s.placed = WriteCode(s.at, jmp);
        if (!s.placed) {
            failed = s.name;
            break;
        }
    }
    if (failed) {
        for (Spot& s : spots)
            if (s.placed) WriteCode(s.at, s.saved);
        static char text[96];
        snprintf(text, sizeof text, "the hook at %s could not be placed", failed);
        return Refuse(text);
    }
    SetFrameBeginObserver(&RenderFrameBegun);
    WatchModules();
    AllowTravelFlush(g.travelWhy);
    if (!g.dataLayout)
        Log("[loadmove] the engine's write of the picture's vertices is not as expected: each extra picture sends them again (about 2.3 MB of upload "
            "memory), so the game can stop for a moment just after a long loading screen; everything else of LoadingScreenKeepsMoving works");
    g_installed = true;
    g_dry.store(dry);
    g_dryFence.store(probe == 2);
    g_hold.on.store(mode != 0 && !dry);
    g_modeSerial.fetch_add(1);
    g_mode.store(mode);
    uint8_t *exec = nullptr, *sw = nullptr, *rhi = nullptr;
    size_t dispatchSites = 0, inEndFrame = 0;
    ImmediateDispatchForTest(&exec, &sw, &rhi, &dispatchSites, &inEndFrame);
    Log("[loadmove] on: %zu hooks; DrawWindow exe+0x%X, Unlock exe+0x%X, heartbeat exe+0x%X, FlushRenderingCommands exe+0x%X, collection "
        "exe+0x%X / exe+0x%X; fence hand-over exe+0x%X + exe+0x%X (%zu engine sites agree), message pump exe+0x%X; DLSS frame "
        "generation setting %s; travel handler's flush returns to exe+0x%X%s",
        std::size(spots), static_cast<unsigned>(g.drawWindow - game.base), static_cast<unsigned>(g.unlock - game.base),
        static_cast<unsigned>(g.heartbeat - game.base), static_cast<unsigned>(g.flush - game.base), static_cast<unsigned>(g.collectFull - game.base),
        static_cast<unsigned>(g.collectStep - game.base), static_cast<unsigned>(exec - game.base), static_cast<unsigned>(sw - game.base), dispatchSites,
        static_cast<unsigned>(g.pump - game.base), g.dlssData ? "found" : "not found (its library loaded = no redraws)", g_travelFlush.load(),
        probe == 2   ? "; PROBE 2: every rule runs, nothing is held and nothing is drawn, the fences are queued and handed over"
        : dry        ? "; PROBE: every rule runs, nothing is held and nothing is drawn"
                     : "");
    if (g_moduleWatch.load() != 1)
        Log("[loadmove] no DLL load notification from Windows: the loaded modules are read for swap-chain layers at every loading screen's start");
    return true;
}

namespace {
// Monitor thread: once a loading screen has come, why this key draws nothing on this setup, for a player's report. One line per
// change. What comes and goes within a loading screen (frame generation on, a flush) is in the five-second line instead.
void TellStayOut()
{
    if (g_pageSerial.load() == 0 || !Active()) return;
    const OtherFg others = OthersNow();
    Why why = OtherFgRule(others);
    if (others.dlssSetting > 0 && why != Why::Go) return;  // the next loading-screen frame switches the fix off and says so
    if (why == Why::Go && f_fgQuiet() < 0) why = Why::Fg;
    const int before = g_stayOut.exchange(static_cast<int>(why));
    if (before == static_cast<int>(why)) return;
    const double ms = static_cast<double>(g_layerReadUs.load(std::memory_order_relaxed)) / 1000.0;
    constexpr char kEffect[] = "no extra pictures while that is so: the loading screen stands still in long steps, as without this key";
    switch (why) {
    case Why::OtherFg:
        if (const wchar_t* const lib = g_foreignLibrary.load())
            Log("[loadmove] stays out (%s): %ls is loaded, another maker's frame generation whose state cannot be read; %s", WhyName(why), lib, kEffect);
        else
            Log("[loadmove] stays out (%s): %s%s is loaded and may generate frames of its own; %s", WhyName(why), g_layerName ? g_layerName : "a swap-chain layer",
                g_layerModule, kEffect);
        break;
    case Why::LayerUnread:
        Log("[loadmove] stays out (%s): the game's loaded modules could not be read for frame generation layers yet, or not since another DLL was "
            "loaded; tried again; %s", WhyName(why), kEffect);
        break;
    case Why::Dlss:
        Log("[loadmove] stays out (%s): DLSS frame generation's library is loaded and the game's setting for it could not be read; %s", WhyName(why), kEffect);
        break;
    case Why::Fg:
        Log("[loadmove] stays out (%s): AMD's frame generation library is loaded and whether it is on cannot be seen; %s", WhyName(why), kEffect);
        break;
    default:
        Log("[loadmove] %s (loaded modules read in %.2f ms, read again when a DLL is loaded; DLSS frame generation setting %s%s); AMD "
            "Fluid Motion Frames and Lossless Scaling cannot be seen from here",
            others.key == 3 ? "lab value 3: other makers' frame generation is not looked at" : "no other maker's frame generation and no swap-chain layer is in the way", ms,
            others.dlssSetting < 0 ? "not found" : "off", others.dlssLibrary ? ", its library is loaded" : "");
        break;
    }
}
BOOL CALLBACK FindWindowProc(HWND window, LPARAM out)
{
    DWORD pid = 0;
    g_user.threadProcess(window, &pid);
    wchar_t name[32] = {};
    if (pid != GetCurrentProcessId() || g_user.getWindow(window, GW_OWNER) || !g_user.className(window, name, 32) || wcscmp(name, L"UnrealWindow") != 0)
        return TRUE;
    *reinterpret_cast<HWND*>(out) = window;
    return FALSE;
}
}  // namespace

// Monitor thread: the key's value now (live once installed), the lab values, and what is cheap to look up here.
void SetLoadMove(int mode, int probe, int fgFrames, int maxRunMs, int maxRunSlowMs, uint32_t allowFlush)
{
    if (!g_installed) return;
    const bool dry = probe != 0, dryFence = probe == 2;
    g_fgFrames.store(static_cast<uint32_t>(fgFrames < 1 ? 1 : fgFrames > 8 ? 8 : fgFrames));
    g_maxRunMs.store(static_cast<uint32_t>(maxRunMs < 100 ? 100 : maxRunMs));
    g_maxRunSlowMs.store(static_cast<uint32_t>(maxRunSlowMs < maxRunMs ? maxRunMs : maxRunSlowMs));
    (void)allowFlush;  // lab only: the public build lets no caller through
    // A frame taken under the old values is not redrawn under the new ones: the serial goes up before the values change, so
    // a redraw step that has seen the new mode has seen the new serial too.
    const bool changed = g_mode.load() != mode || g_dry.load() != dry || g_dryFence.load() != dryFence;
    if (changed) g_modeSerial.fetch_add(1);
    g_dry.store(dry);
    g_dryFence.store(dryFence);
    g_hold.on.store(mode != 0 && !dry && g_off.load() == 0);
    if (g_mode.exchange(mode) != mode) Log("[loadmove] LoadingScreenKeepsMoving=%d%s", mode, dry ? " (probe)" : "");
    LookAtLibraries();
    if (Active()) LookAtLayers(false);
    TellStayOut();
    if (!g_window.load()) {
        HWND window = nullptr;
        if (g_user.enumWindows) g_user.enumWindows(&FindWindowProc, reinterpret_cast<LPARAM>(&window));
        if (window) g_window.store(window);
    }
}


void LogLoadMoveStats()
{
    if (!g_installed) return;
    static uint64_t last[8] = {};
    const uint64_t now[8] = {g_pageSerial.load(), s_captures.load(), s_redraws.load(), s_dryRedraws.load(), s_collections.load(),
                             s_flushes.load(), s_clamps.load(), s_gaps50.load()};
    if (now[0] == last[0] && now[1] == last[1] && now[2] == last[2] && now[3] == last[3]) return;
    char stops[512] = "";
    size_t at = 0;
    static uint64_t lastRefused[kWhys] = {}, lastBlocked[kWhys] = {};
    for (int i = 1; i < kWhys && at + 48 < sizeof stops; ++i) {
        const uint64_t refused = s_refused[i].load(), blocked = s_blocked[i].load();
        if (refused != lastRefused[i] || blocked != lastBlocked[i])
            at += snprintf(stops + at, sizeof stops - at, " %s %llu/%llu", WhyName(static_cast<Why>(i)), refused - lastRefused[i], blocked - lastBlocked[i]);
        lastRefused[i] = refused;
        lastBlocked[i] = blocked;
    }
    const uint64_t redraws = now[2] - last[2];
    Log("[loadmove] since last report: %llu loading screens, %llu frames taken, %llu redraws%s; longest time without a picture while a "
        "loading screen was up %.0f ms (%s), %llu times 50 ms or more; time kept from stepping back %llu times; %llu collections waited "
        "for, %llu flushes; not taken / not redrawn by rule:%s",
        now[0] - last[0], now[1] - last[1], redraws, g_dry.load() ? " (probe: none drawn)" : "", static_cast<double>(s_longestGapUs.exchange(0)) / 1000.0,
        WhyName(static_cast<Why>(s_longestGapWhy.load())), now[7] - last[7], now[6] - last[6], now[4] - last[4], now[5] - last[5], at ? stops : " none");
    static uint64_t lastKept = 0, lastSent = 0;
    const uint64_t kept = s_dataKept.load(), sent = s_dataSent.load();
    if (kept != lastKept || sent != lastSent)
        Log("[loadmove] extra pictures since last report: %llu drawn from the vertices the game's own picture had sent (%.2f MB of upload memory each "
            "not taken), %llu sent them again",
            kept - lastKept, static_cast<double>(s_dataBytes.load()) / (1024.0 * 1024.0), sent - lastSent);
    lastKept = kept;
    lastSent = sent;
    memcpy(last, now, sizeof last);
}

// ---- self-test ----
const uint8_t* LoadMoveTestTravel(const GameModule& game, const uint8_t* flush, const char** why) { return FindTravelFlush(game, flush, why); }
size_t LoadMoveTestTrampoline(const uint8_t* fn, size_t steal, int ripAt, size_t ripEnd, uint8_t* out, const uint8_t* runsAt)
{
    return BuildTrampoline(fn, steal, ripAt, ripEnd, out, runsAt);
}
void LoadMoveTestPump(void (*enginePump)())
{
    LoadUser32(true);
    void (*const saved)() = o_pump;
    o_pump = enginePump;
    BarrierPump();
    o_pump = saved;
}
void LoadMoveTestRedrawCall(void* fakeDraw, uint8_t* renderer, const uint8_t* params, double real, double world, void* list, bool dataSent)
{
    RedrawCall(reinterpret_cast<DrawFn>(fakeDraw), renderer, nullptr, nullptr, list, params, real, world, dataSent);
}
// Fakes in place of the game's functions (nothing is patched): the hooks then run as they would in the game.
void LoadMoveTestSetup(const LoadMoveTestFakes* f)
{
    g_records.~Records();
    new (&g_records) Records();
    g_hold.~Hold();
    new (&g_hold) Hold();
    rt = RenderState{};
    g_barrier.gcPause.store(0);
    g_barrier.inFlight.store(0);
    g_flushSeq = 0, g_gcEpoch = 0, g_pageSerial = 0, g_inPost = 0, g_pageUp = 0, g_inFrame = 0, g_off = 0;
    g_inCollect = 0, g_allowFlush = 0, g_dryFence = false;
    s_captures = 0, s_redraws = 0, s_dryRedraws = 0, s_clamps = 0, s_dispatches = 0, s_dispatchFails = 0, s_allowedFlushes = 0;
    s_gcCaptures = 0, s_otherThread = 0, s_earlyThread = 0, s_longestGapUs = 0, s_longestGapWhy = 0, s_pageUs = 0, s_standUs = 0, s_gaps50 = 0;
    s_gaps28 = 0, s_stand28Us = 0, s_mostRes = 0, s_barrierLongestUs = 0, s_barrierLate = 0;
    s_dataKept = 0, s_dataSent = 0, s_dataBytes = 0;
    for (auto& a : s_standWhyUs) a = 0;
    for (auto& a : s_refused) a = 0;
    for (auto& a : s_blocked) a = 0;
    s_firstCaptureLogged = true;
    g_foreignLibrary.store(nullptr);
    g_dlssLibrary = false, g_layer = -1, g_layerName = nullptr, g_layerModule[0] = 0, g_stayOut = -1;
    g_layerReading = false, g_layerAt = 0, g_moduleLoads = 0;
    g_moduleWatch = f ? f->moduleWatch : 0;
    g_travelFlush = 0;
    if (!f) {
        g_installed = g_testing = false;
        g_mode = 0;
        g = LoadMoveSites{};
        g_found = false;
        f_queueFence = &QueueImmediateFence, f_fenceDone = &FenceEventDone, f_fenceRelease = &FenceEventRelease;
        f_fenceState = &ImmediateFenceState, f_rhiThread = &RhiThreadSeparate, f_fgQuiet = &FrameGenPresentsQuiet, f_fgSwitches = &FrameGenSwitches;
        f_dispatch = &DispatchImmediateList;
        f_moduleLoaded = &ModuleLoaded, f_readLayers = &GpuMenuShotReadLayers, f_layerSeen = &GpuMenuShotLayerSeen;
        o_pump = nullptr;
        f_clockUs = nullptr;
        return;
    }
    g = LoadMoveSites{};
    g.objectArray = f->objectArray;
    g.viewportOffset = f->viewportOffset;
    g.flushRunning = f->flushRunning;
    g.suspended = f->suspended;
    g.dlssData = f->dlssData;
    f_moduleLoaded = f->moduleLoaded, f_readLayers = f->readLayers, f_layerSeen = f->layerSeen;
    g.travelFlush = f->travelFlush;
    g.dataLayout = f->dataLayout;
    AllowTravelFlush("a self-test");
    o_draw = reinterpret_cast<DrawFn>(f->draw);
    o_unlock = reinterpret_cast<Fn4>(f->unlock);
    o_heartbeat = o_redrawViewports = o_drawWindows = o_switch = o_hide = o_flush = o_endFrame = o_collectFull = o_collectStep =
        reinterpret_cast<Fn4>(f->passThrough);
    o_composite = reinterpret_cast<CompositeFn>(f->composite);
    f_queueFence = f->queueFence, f_fenceDone = f->fenceDone, f_fenceRelease = f->fenceRelease;
    f_fenceState = f->fenceState, f_rhiThread = f->rhiThread, f_fgQuiet = f->fgQuiet, f_fgSwitches = f->fgSwitches;
    f_dispatch = f->dispatch;
    o_pump = f->pump;
    f_clockUs = f->clockUs;
    g_testing = g_installed = true;
    g_dry.store(f->probe != 0);
    g_dryFence.store(f->probe == 2);
    g_hold.on.store(f->mode != 0 && f->probe == 0);
    g_modeSerial.fetch_add(1);
    g_mode.store(f->mode);
    g_renderThread.store(GetCurrentThreadId());
}
uint64_t LoadMoveTestHook(int which, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e)
{
    switch (which) {
    case 1: DrawWindowHook(reinterpret_cast<void*>(a), reinterpret_cast<void*>(b), reinterpret_cast<void*>(c), reinterpret_cast<void*>(d),
                           reinterpret_cast<const uint8_t*>(e)); return 0;
    case 2: return UnlockHook(a, b, c, d);
    case 3: return HeartbeatHook(a, b, c, d);
    case 4: return RedrawViewportsHook(a, b, c, d);
    case 5: return DrawWindowsHook(a, b, c, d);
    case 6: return SwitchHook(a, b, c, d);
    case 7: return HideHook(a, b, c, d);
    case 8: return FlushHook(a, b, c, d);
    case 9: return EndFrameHook(a, b, c, d);
    case 10: return CollectFullHook(a, b, c, d);
    case 11: RenderFrameBegun(); return 0;
    case 12: {  // a flush whose caller returns to exe+a; b = 1: seen, but not over yet
        const bool letThrough = FlushSeen(static_cast<uint32_t>(a), g_inCollect.load() != 0);
        if (b == 0) FlushReturned(letThrough);
        return 0;
    }
    case 13: SetLoadMove(static_cast<int>(a), static_cast<int>(b), 1, 8000, 30000, static_cast<uint32_t>(c)); return 0;  // the key, live
    case 15: OnModuleEvent(static_cast<ULONG>(a), nullptr, nullptr); return 0;  // Windows says: a DLL was loaded (1) / unloaded (2)
    case 16: WatchModules(); return g_moduleWatch.load() == 1 ? 1 : 0;          // the real notification
    case 17: g_renderThread.store(static_cast<DWORD>(a)); return 0;              // 0 = no frame of the game has begun yet
    case 18: return a ? g_barrier.Enter() : (g_barrier.Leave(), 0);              // a redraw is in flight (1) / is over (0)
    default: return 0;
    }
}
void LoadMoveTestCounts(LoadMoveTestCountsOut* out)
{
    out->captures = s_captures.load();
    out->redraws = s_redraws.load();
    out->dryRedraws = s_dryRedraws.load();
    out->clamps = s_clamps.load();
    out->off = g_off.load();
    out->heldList = g_hold.heldList.load();
    out->captureValid = rt.cap.valid;
    out->flushSeq = g_flushSeq.load();
    out->gcEpoch = g_gcEpoch.load();
    out->pageUp = g_pageUp.load();
    out->lists = g_hold.nKnown.load();
    out->dispatches = s_dispatches.load();
    out->allowedFlushes = s_allowedFlushes.load();
    out->gcCaptures = s_gcCaptures.load();
    out->otherThread = s_otherThread.load();
    out->earlyThread = s_earlyThread.load();
    out->longestGapUs = s_longestGapUs.load();
    out->longestGapWhy = s_longestGapWhy.load();
    out->standUs = s_standUs.load();
    out->gaps28 = s_gaps28.load();
    out->stand28Us = s_stand28Us.load();
    out->mostRes = s_mostRes.load();
    out->barrierLongestUs = s_barrierLongestUs.load();
    out->barrierLate = s_barrierLate.load();
    out->dataKept = s_dataKept.load();
    out->dataSent = s_dataSent.load();
    out->dataBytes = s_dataBytes.load();
    for (int i = 0; i < kWhys && i < 32; ++i) out->standWhyUs[i] = s_standWhyUs[i].load();
    out->inCollect = g_inCollect.load();
    out->layer = g_layer.load();
    out->stayOut = g_stayOut.load();
    out->moduleLoads = g_moduleLoads.load();
    for (int i = 0; i < kWhys && i < 32; ++i) {
        out->refused[i] = s_refused[i].load();
        out->blocked[i] = s_blocked[i].load();
    }
}

}  // namespace opf
