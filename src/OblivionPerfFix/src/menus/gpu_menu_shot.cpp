// GpuMenuShot (worker gpushot 2026-11-02, findings "gpushot"; public since 1.3.0, port130k; review rev130f): the menu-open
// screenshot's backdrop made on the GPU, without the game thread waiting for it. [Fixes] GpuMenuShot = 0: not installed
// (start-up); 1 (default): on; then live 0/1. 3 (test value, not in the shipped ini): for the next 4 menu screenshots also
// lets the game make its own picture (slow: the game thread waits for it, as stock) and logs whether ours is the same
// ("[gpushot] compare ...": every byte in SDR; on the HDR10 route the largest colour-channel difference too), then works
// as 1. Lab builds: 2 = compute only and compare, the game's picture shown.
//
// What the game does (build 19115871, findings "menucost", "menus round 2", "gpushot"): when the player menu (inventory,
// magic, character, map, System page) opens, VBackgroundWidgetBase::RequestCapture binds Altar's screenshot service to the
// engine's screenshot delegate. In that frame N UGameViewportClient::ProcessScreenShots (exe+0x3222CE0) reads the back buffer
// back synchronously (the game thread flushes the render thread, which waits for the GPU; ~45 ms at 4K), converts it to 8-bit
// FColor (SDR: UE's requantize, fix 40; HDR: FLinearColor then ToFColorSRGB), sets alpha 255 and broadcasts it to the
// service (exe+0x48C2AF0: W/H, a copy of the picture into its cache +0x398, then its handlers' delegate +0x370 = the backdrop
// handler exe+0x4924EF0: same-size ImageResize = fix 10's 2x2 filter, CreateTexture2DFromImage, SetBrushFromTexture) and to
// the save system's screenshot cache. Later requests in the same menu get the service's cached picture at once.
//
// What this does instead, in the same frame and in the same order of GPU work:
//  1. game thread (save_thumb.cpp's takeover of the read-back, lab branch): only if the delegate's listeners are exactly the
//     service (+ the save cache) and every handler bound on the service is the backdrop handler (whitelist), the service's
//     delegate runs as the engine's broadcast runs it, with an empty picture: its cache stays empty, the handlers make their
//     textures with ImageResize skipped (GpuMenuShotSkipResize). The real picture comes from SaveThumbnailAsync's
//     asynchronous read-back of the same back buffer: the save cache from its helper, the service's cache on the game thread
//     (GpuMenuShotGameThreadFrame, MenuOpenFlashFix's per-frame hook), with the game's cached re-broadcast to handlers that
//     asked in between. The service's array is made on the helper with the game's own array copy (as the save cache's is); the
//     game thread only takes the pointer over (maptouch3: the copy into new memory and the release of ours, ~6 ms at 4K, fell
//     into whichever frame was open 40-70 ms after the menu key: with the map's split often its second, full one).
//  2. game thread: a second ReadSurfaceCommand is enqueued for a marker array (no flush; the render thread runs our code
//     in its place): after the texture's render-thread initialisation (enqueued by the handler), before the frame's present.
//  3. render thread: the back buffer and each new texture's RHI texture are checked (format, size, mips), the job is queued
//     for the RHI thread and a 1x1 FRHIGPUTextureReadback copy of the back buffer is enqueued (the trigger; its staging
//     texture is 1x1, made once).
//  4. RHI thread: FD3D12CommandContext::RHICopyTexture (its context vtable slot) runs the trigger copy (the engine does the
//     back buffer's barriers and flushes its batch), then records on the same D3D12 command list: the back buffer's pixels
//     copied into our buffer, our compute shader (each 10-bit channel through a 1024-entry table built with the game's own
//     conversion, then the 2x2 box filter of fix 10, HdrMenuBackground's byte table when on, alpha 255), and the result
//     copied into the textures (their barriers through the engine's own AddTransitionBarrier / FlushResourceBarriers, as
//     RHICopyTexture does). The engine's state cache is told that the compute PSO and root signature changed (as its own
//     TransitionComputeState does). The texture's initial upload ran earlier on the same (direct) context, and frame N+1's
//     draws come later in the same command stream.
// Fallback: a job that is not drawn (a check fails on the game, render or RHI thread; the lab build can force each) has its
// handlers called again with the real picture when the service's picture is delivered: the game's texture, a few frames late.
// One job at a time: a new one starts only when nothing of ours is in flight and the GPU finished the last one (the trigger's
// fence comes after our commands), so buffers and table blocks are never reused or released under the GPU.
// Bit identity: the requantize and the box filter are integer functions of the same back-buffer bits; GpuMenuShot=3 shows
// the GPU texture and reads it back to compare every byte with the game's picture (it also makes the game's synchronous
// read, so it is slow; the lab build's 2 computes on the GPU but shows the game's picture).
//
// Leftover save-thumbnail bindings (shot130q): a save made in a menu leaves the save's thumbnail callback bound on the
// service for the session (a game bug, also without the mod; see kLeftoverCallback); while the save system is idle they
// are held out of the placeholder call and get the real picture with the service's delivery (equivalent, not identical:
// the finished save's buffer they write gets the picture a few frames later, or keeps older bytes if the delivery drops).
// Not taken over (the game's way): another screenshot or save picture in flight, any other listener or handler, a back
// buffer that is not R10G10B10A2 (scRGB HDR), the first menu screenshot of a session (it records the back buffer), the GPU
// still busy with the last one. An unexpected state on the render or RHI thread switches the key off for the session; a
// back buffer or texture whose size changed between the game thread and the RHI thread (a resize) only declines that shot
// (rev130f G-S4). Device removed: our commands are no-ops, the trigger's fence never signals, every later open declines
// ("GPU has not finished") = the game's way; SaveThumbnailAsync's waits are bounded (10 s), the engine handles the crash.
// The command list and context offsets it writes on the RHI thread (+0xA8 list, +0x28 ID3D12GraphicsCommandList, +0x170
// NumCommands, +0x20 the ID3D12Resource) are pinned in RHICopyTexture's own code (G-S3).
// The texture's CPU-side copy (bulk data) holds the placeholder, not the picture: nothing reads it unless the texture's
// resource were re-created (UpdateResource), which the handler does not do.
// GpuMenuShotSpare (menushotspare, S-051 stage 1d; key default 0): the takeover's placeholder texture (zeros, 7 ms of copies on the game
// thread at 4K) is made ahead in a calm menu frame and handed out at the next takeover; see the block above CreateTexHook.
// Memory: two buffers of the screen's size in video memory (2 x 31.6 MB at 4K) from the first use, 53 KB of tables (upload
// heap), a 1x1 trigger staging texture; modes 2/3 also a 31.6 MB read-back buffer (system memory). SaveThumbnailAsync's
// read-back for the caches is a full-size staging texture per screenshot, released after its delivery (as for saves).
#include "common.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <atomic>
#include <cstring>
#include <cwchar>
#include <mutex>

#include "shaders/gpu_menu_shot_cs.h"
#include "idle_estimate.h"

namespace opf {
IDXGIAdapter3* GameAdapter();  // memory_monitor.cpp: the game's GPU once it renders (not AddRef'd, set once)
namespace {

// ---- patterns (build 19115871 addresses in the comments) ----
// FD3D12CommandContext::RHICopyTexture (exe+0x254BF50, IRHICommandContext subobject = context + 0xE8): its prologue, the
// source / destination RetrieveTexture (presentable back-buffer reference: +0x250 / +0x248, viewport +0x118 / +0x2A,
// +0x110 / +0x90; GetTextureBaseRHI vtable +0x30, linked object +0x130 + gpu * 8; FD3D12Resource at +0xB8, tracking bit
// +0xDF, default state +0xC0), then the scoped barriers: TransitionResource (+0x167), AddTransitionBarrier (+0x1A5) and
// FlushResourceBarriers (+0x22D).
constexpr char kCopyTexture[] =
    "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 48 FF FF FF 48 81 EC B8 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 "
    "85 A0 00 00 00 0F BC 81 18 01 00 00 BF 20 00 00 00 48 89 55 B0 8B F7 48 89 4D B8 0F 45 F0 4D 8B F1 4D 8B E0 4C 8B EA 4C "
    "8B F9 48 85 D2 74 5B 48 8B 02 48 8B CA 48 8B DA FF 50 08 8B 08 48 C1 E9 12 F6 C1 01 74 2C 80 BB 50 02 00 00 00 48 8B 8B "
    "48 02 00 00 74 15 0F B6 81 18 01 00 00 38 41 2A 74 09 48 8B 99 10 01 00 00 EB 07 48 8B 99 90 00 00 00 48 8B 03 48 8B CB "
    "FF 50 30 48 85 C0 74 0A 48 8B B4 F0 30 01 00 00 EB 02 33 F6 41 0F BC 87 18 01 00 00 48 89 75 80 0F 45 F8 4D 85 E4 74 5F "
    "49 8B 04 24 49 8B CC 49 8B DC FF 50 08 8B 08 48 C1 E9 12 F6 C1 01 74 2F 41 80 BC 24 50 02 00 00 00 49 8B 8C 24 48 02 00 "
    "00 74 15 0F B6 81 18 01 00 00 38 41 2A 74 09 48 8B 99 10 01 00 00 EB 07 48 8B 99 90 00 00 00 48 8B 03 48 8B CB FF 50 30 "
    "48 85 C0 74 0A 48 8B 9C F8 30 01 00 00 EB 02 33 DB 48 8B 8E B8 00 00 00 49 8D B7 18 FF FF FF 48 89 5D 88 48 89 4D D8 C6 "
    "44 24 51 00 F6 81 DF 00 00 00 01 74 21 48 8B D1 C7 44 24 20 FF FF FF FF 48 8B CE 41 B9 00 08 00 00 41 B8 FF FF FF 7F E8 "
    "?? ?? ?? ?? EB 41 44 8B 81 C0 00 00 00 41 81 F8 00 08 00 00 74 31 41 8B C0 C1 E8 0B A8 01 75 27 48 8B D1 48 C7 44 24 28 "
    "00 00 00 00 48 8B CE C7 44 24 20 FF FF FF FF 41 B9 00 08 00 00 E8 ?? ?? ?? ?? C6 44 24 51 01 48 8B 8B B8 00 00 00 48 89 "
    "4D D0 C6 44 24 50 00 F6 81 DF 00 00 00 01 74 21 48 8B D1 C7 44 24 20 FF FF FF FF 48 8B CE 41 B9 00 04 00 00 41 B8 FF FF "
    "FF 7F E8 ?? ?? ?? ?? EB 41 44 8B 81 C0 00 00 00 41 81 F8 00 04 00 00 74 31 41 8B C0 C1 E8 0A A8 01 75 27 48 8B D1 48 C7 "
    "44 24 28 00 00 00 00 48 8B CE C7 44 24 20 FF FF FF FF 41 B9 00 04 00 00 E8 ?? ?? ?? ?? C6 44 24 50 01 48 8B CE E8 ?? ?? "
    "?? ?? 49 8B 04 24 49 8B CC FF";
constexpr size_t kCopyAnchor = 0x2D;  // "0F BC 81 18 01 00 00 BF 20 ..." (rarer than the prologue)
constexpr size_t kCallTransition = 0x167, kCallAddBarrier = 0x1A5, kCallFlush = 0x22D;
// RHICopyTexture's own recording of the copy (+0x35B, rev130f G-S3): mov rax,[rsi+0A8h] (the context's command list); mov
// rdx,[rbp-80h]; mov rcx,[rax+28h] (its ID3D12GraphicsCommandList); inc dword [rax+170h] (NumCommands); mov r8,[rdx+0B8h];
// mov rdx,[rbp-78h]; mov rax,[rcx]; mov r8,[r8+20h] (the ID3D12Resource)
constexpr char kCopyPins[] =
    "48 8B 86 A8 00 00 00 48 8B 55 80 48 8B 48 28 FF 80 70 01 00 00 4C 8B 82 B8 00 00 00 48 8B 55 88 48 8B 01 4D 8B 40 20";
constexpr size_t kCopyPinsAt = 0x35B;
// Its end: UpdateResidency for source and destination (exe+0x250B1F0), then ConditionalSplitCommandList.
constexpr char kResidency[] =
    "48 8B 45 80 48 8B CE 48 8B 90 B8 00 00 00 E8 ?? ?? ?? ?? 48 8B 45 88 48 8B CE 48 8B 90 B8 00 00 00 E8";
constexpr size_t kResidencyCall = 14;
// The engine's TransitionComputeState (raytracing, inlined on the context, exe+0x25219DE): bNeedSetPSO (+0x3228) and the
// compute root signature's bNeedSetRootSignature (+0xA58), then the command list (+0xA8).
constexpr char kDirtyCompute[] = "C6 87 28 32 00 00 01 C6 87 58 0A 00 00 01 C6 87 A0 34 00 00 02 48 83 BF A8 00 00 00 00";
constexpr size_t kCtxNeedSetPso = 0x3228, kCtxNeedComputeRootSig = 0xA58, kCtxCommandList = 0xA8;
constexpr size_t kListD3D = 0x28, kListNumCommands = 0x170;   // FD3D12CommandList: ID3D12GraphicsCommandList*, NumCommands
constexpr size_t kContextFromIrhi = 0xE8, kIrhiGpuMask = 0x118;
// FD3D12DynamicRHI vtable: RHIGetDevice(index) (+0x560) and RHIGetGraphicsCommandList(index) (+0x570), which show the
// device -> default context (+0xAC0) -> command list (+0xA8) -> ID3D12GraphicsCommandList (+0x28) chain used above.
constexpr char kRhiGetDevice[] = "48 8B 81 C8 00 00 00 44 8B C2 48 8B 08 4A 8B 8C C1 F8 07 00 00 E9";
constexpr char kRhiGetCmdList[] =
    "40 53 48 83 EC 20 48 8B 81 C8 00 00 00 44 8B C2 48 8B 08 4A 8B 84 C1 F8 07 00 00 48 8B 98 C0 0A 00 00 48 83 BB A8 00 00 "
    "00 00 75 09 48 8B 03 48 8B CB FF 50 08 48 8B 8B A8 00 00 00 48 8B 41 28 FF 81 70 01 00 00";
constexpr size_t kRhiSlotGetDevice = 0x560, kRhiSlotGetCmdList = 0x570;
// Altar's screenshot handler (exe+0x4924EF0): unbind, ImageResize (same size, bForceOpaque), CreateTexture2DFromImage
// (+0xA4), the brush texture's release, SetBrushFromTexture (vtable +0x328 on widget +0x420).
constexpr char kHandler[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 70 49 8B E9 41 8B F8 8B F2 48 8B D9 E8 ?? ?? "
    "?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B 93 00 05 00 00 48 85 D2 74 0C 48 8D 88 70 03 00 00 E8 ?? ?? ?? ?? 45 33 F6 C6 44 24 "
    "38 01 48 8D 44 24 40 44 88 74 24 30 48 89 44 24 28 44 8B CE 4C 8B C5 89 7C 24 20 8B D7 4C 89 74 24 40 8B CE 4C 89 74 24 "
    "48 E8 ?? ?? ?? ?? 48 8B 44 24 40 48 8D 4C 24 50 48 89 44 24 60 89 74 24 50 89 7C 24 54 C7 44 24 58 01 00 00 00 66 C7 44 "
    "24 5C 01 02 E8 ?? ?? ?? ?? 48 8B 8B 20 04 00 00 48 8B F8 E8";
constexpr size_t kHandlerCreateTexCall = 0xA4;
// UTexture::SetResource (exe+0x37B3BF0): PrivateResource at +0x110 (the render thread's copy at +0x118).
constexpr char kSetResource[] = "48 89 5C 24 10 57 48 83 EC 50 48 8B DA 48 89 91 10 01 00 00 48 8B F9 48 89 4C 24 20 48 89 54 24 28";
// Altar's screenshot service, the engine delegate's listener (exe+0x48C2AF0): unbind (+0x3A8, the engine delegate lea at +0x31),
// W/H (+0x38C/+0x390), the picture copied into its cache (+0x398, TArray copy exe+0xF9DEB0 at +0x53), then a tail jump to the
// broadcast of its own handlers' delegate (+0x370, exe+0x31F5A20, at +0x85).
constexpr char kService[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 8B EA 4D 8B F1 48 8B 91 A8 03 00 00 41 8B F0 "
    "48 8B F9 48 85 D2 74 0C 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 49 8B D6 89 AF 8C 03 00 00 48 8D 8F 98 03 00 00 89 B7 90 03 00 "
    "00 E8 ?? ?? ?? ?? 48 8D 8F 70 03 00 00 44 8B C6 4C 8D 8F 98 03 00 00 8B D5 48 8B 5C 24 30 48 8B 6C 24 38 48 8B 74 24 40 48 "
    "8B 7C 24 48 48 83 C4 20 41 5E E9 ?? ?? ?? ??";
constexpr size_t kServiceDelegateLea = 0x31, kServiceCopy = 0x53, kServiceBroadcast = 0x85;
constexpr size_t kSvcHandlers = 0x370, kSvcCaptured = 0x388, kSvcW = 0x38C, kSvcH = 0x390, kSvcPicture = 0x398, kSvcHandle = 0x3A8;
// A UObject method delegate's ExecuteIfSafe with a this-adjustment (exe+0x48B7860): object = Get(+0x18) + [+0x28], fn [+0x20].
constexpr char kExecAdj[] =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B D9 49 8B F9 48 83 C1 18 41 8B F0 8B EA E8 ?? ?? ?? ?? 48 "
    "85 C0 74 2E 48 8D 54 24 30 48 89 44 24 30 48 8D 4C 24 30 E8 ?? ?? ?? ?? 48 8B C8 4C 8B CF 48 63 43 28 44 8B C6 48 03 C8 8B "
    "D5 48 8B 43 20 FF D0 B0";
// Leftover save-thumbnail bindings on the service (worker shot130q 2026-11-08, findings "shot130q"; a game bug, also
// without the mod). A save made while a menu's screenshot service holds a capture (UVAltarSaveSystem's save function
// exe+0x48CBAE0, its service branch: the fast travel's autosave, a save from the System page) binds the save's thumbnail
// callback (exe+0x48AF8A0, a raw delegate whose object is the save system's holder +0x180) on the service's handlers'
// delegate (+0x370) and stores that binding's handle in holder+0x18; the engine branch binds it on the engine's
// ScreenshotCapturedDelegate instead. The callback always removes holder+0x18 from the ENGINE delegate (its own lea at
// +0x55), so a service binding is never removed: it stays for the session, one more per such save, and the service calls
// it with every later menu screenshot (and every cached re-request): holder W/H, the picture copied into the holder under
// the save lock, Remove(engine delegate, holder+0x18) (finds nothing), GScreenshotResolutionX/Y = 0, the high-res
// screenshot config's multiplier = 1.0, the save's thumbnail event triggered unless already done (bit 26 of its state).
// While the save system is idle (+0x154 == 4: the save's tasks are done and the next save empties the holder before it
// binds) and those writes change nothing else (event done, resolution 0/0, multiplier 1.0, the handle not on the engine
// delegate), such a call only rewrites the idle holder. GpuMenuShot then holds these leftovers out of its placeholder call
// (an empty picture would empty the holder) and they get the real picture with the service's delivery on the game thread
// (the broadcast of the service's handlers' delegate, as the game's cached path calls them): the holder ends as in the
// game, a few frames later (a delivery that drops leaves older bytes in it, which nothing reads before the next save
// resets it): equivalent, not identical. At the delivery each is checked again (rev130s SF-1): one whose call is no longer
// a no-op there (a save began, a high-resolution screenshot was set up) is skipped, as the game called it before that.
// Not idle, or any of those writes not a no-op at the screenshot: the game's way.
// The callback, through its event check: holder W/H, the copy under the lock, Remove(engine delegate, holder+0x18) (lea
// +0x55, call +0x5C), GScreenshotResolutionX/Y = 0 (+0x63, +0x69), GetHighResScreenshotConfig (+0x6F) ->
// ResolutionMultiplier (+0x20) = 1.0, the save system through the holder's weak pointer (+0x20, Get at +0x7F), its event
// (+0x168) -> state (+0x58, atomic read), bit 26 set = done.
constexpr char kLeftoverCallback[] =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 89 54 24 30 48 8B F9 44 89 44 24 34 49 8B D9 48 8B 44 24 30 48 89 01 "
    "48 8D 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 8D 4F 08 48 8B D3 E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? "
    "48 8B 57 18 48 85 D2 74 0C 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 F6 89 35 ?? ?? ?? ?? 89 35 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8D 4F 20 C7 40 20 00 00 80 3F E8 ?? ?? ?? ?? 48 8B 98 68 01 00 00 48 8B 0B 48 85 C9 74 ?? 33 C0 F0 48 0F B1 71 58 "
    "48 C1 E8 1A A8 01 75";
constexpr size_t kLeftoverAnchor = 0x78;  // the store of 1.0f into the multiplier (rarer first byte)
constexpr size_t kLcDelegateLea = 0x55, kLcResX = 0x63, kLcResY = 0x69, kLcGetConfig = 0x6F, kLcWeakGet = 0x7F;
constexpr size_t kHolderHandle = 0x18, kHolderSaveSystem = 0x20, kConfigMultiplier = 0x20, kSaveEvent = 0x168, kEventState = 0x58;
constexpr uint64_t kEventDoneBit = uint64_t{1} << 26;
// The save function's start (exe+0x48CBAE0): mov eax,[rcx+154h] (the save state) ... cmp eax,4 / je (4 = idle; else it
// returns at once).
constexpr char kSaveFunction[] =
    "40 55 56 57 41 57 48 8D AC 24 E8 FE FF FF 48 81 EC 18 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F8 00 00 00 8B 81 "
    "54 01 00 00 49 8B F0 4C 8B FA 48 8B F9 90 83 F8 04 74";
constexpr size_t kSaveFunctionAnchor = 0x27;  // the state read's ModRM byte (rarer first byte)
constexpr size_t kSaveState = 0x154;
constexpr int32_t kSaveIdle = 4;
constexpr size_t kSaveFunctionRefs = 0x500;  // the save function's direct call and AddRaw leas of the callback lie within
constexpr size_t kInstanceHandle = 0x10, kInstanceObject = 0x18, kInstanceFn = 0x20;  // a raw delegate instance
constexpr size_t kTexResourceRT = 0x118, kTexResourceGT = 0x110, kResourceTextureRhi = 0x10;
// FRHITextureDesc (UE 5.3): Flags +0x00, Extent +0x24, NumMips +0x30, NumSamples +0x31, Dimension +0x32, Format +0x33.
constexpr size_t kDescExtent = 0x24, kDescMips = 0x30, kDescSamples = 0x31, kDescDimension = 0x32, kDescFormat = 0x33;
constexpr uint8_t kPfA2B10G10R10 = 18, kPfB8G8R8A8 = 2;
constexpr size_t kReadbackSize = 0x58, kReadbackStaging = 0x18;
constexpr D3D12_RESOURCE_STATES kStateTbd = static_cast<D3D12_RESOURCE_STATES>(0x7FFFFFFF);
constexpr uint32_t kAllSubresources = 0xFFFFFFFFu;

struct ScriptArray { void* data; int32_t num, max; };
struct IntVec { int32_t x, y, z; };

using CopyTextureFn = void (*)(void* ctx, void* src, void* dst, const void* info);
using TransitionFn = bool (*)(void* common, void* resource, uint32_t before, uint32_t after, uint32_t subresource);
using AddBarrierFn = void (*)(void* common, void* resource, uint32_t before, uint32_t after, uint32_t subresource, void* state);
using CommonFn = void (*)(void* common);
using ResidencyFn = void (*)(void* common, void* resource);
using CreateTexFn = void* (*)(const void* imageView);
using HandlerFn = void (*)(void* obj, int32_t w, int32_t h, const ScriptArray* pixels);
using CtorFn = void* (*)(void* self, uint64_t name);
using EnqueueCopyFn = void (*)(void* self, void* cmdList, void* texture, const IntVec* pos, uint32_t slice, const IntVec* size);
using CmdFn = void (*)(void* cmdList, int arg);
using CmdFn1 = void (*)(void* cmdList);
using RtTexFn = void** (*)(void* renderTarget);
using DescFn = const uint8_t* (*)(void* texture);
using BaseFn = uint8_t* (*)(void* texture);
using GetDeviceFn = ID3D12Device* (*)(void* rhi, uint32_t index);

template <class T> T VSlot(void* object, size_t offset) { return reinterpret_cast<T>((*reinterpret_cast<void***>(object))[offset / 8]); }

struct Sites {
    uint8_t* copyTexture = nullptr;
    void** copySlot = nullptr;     // the context vtable's RHICopyTexture slot
    uint8_t* transition = nullptr, *addBarrier = nullptr, *flush = nullptr, *residency = nullptr;
    uint8_t* handler = nullptr, *createTexCall = nullptr, *createTex = nullptr;
    uint8_t* service = nullptr, *serviceDelegate = nullptr, *arrayCopy = nullptr, *broadcast = nullptr, *execAdj = nullptr;
    // Leftover save-thumbnail bindings (optional: leftoverWhy != nullptr = not handled, those shots stay the game's).
    const char* leftoverWhy = "not looked for";
    uint8_t* saveCallback = nullptr, *saveFunction = nullptr;
    const int32_t* resX = nullptr, *resY = nullptr;
    uint8_t* getConfig = nullptr, *weakGet = nullptr;
};
Sites g_sites;
bool g_installed = false;
std::atomic<int> g_mode{0};
std::atomic<bool> g_hdrBackground{false};
CopyTextureFn g_origCopy = nullptr;
SaveThumbRhi g_st{};
constexpr uint64_t kCompareShots = 4;  // value 3: how many menu screenshots are compared before it works as 1

// ---- per-capture jobs (game thread -> render thread -> RHI thread) ----
constexpr int kJobs = 4;
struct Job {
    std::atomic<int> state{0};   // 0 free, 1 enqueued (GT), 2 armed (RT), 3 recorded (RHI), 4 failed
    void* textures[4] = {};      // the UTexture2Ds the handlers made (none in mode 2: compute only)
    int textureCount = 0;
    int32_t w = 0, h = 0, x0 = 0, y0 = 0;
    bool hdr = false;
    int mode = 0;
    bool post = false;           // HdrMenuBackground's table applied after the filter (as the handler would)
    uint8_t postTable[256] = {};
    void* bbTex = nullptr;       // FRHITexture* (render thread)
    void* outTex[4] = {};        // the textures' FRHITexture* (render thread)
    uint64_t tGt = 0, tRt = 0, tRhi = 0;
    double rhiMs = 0;
    // Snapshot of the buffers at Prepare (no resize while a job is in flight or the GPU may still use them).
    ID3D12Resource* inBuf = nullptr, *outBuf = nullptr, *readback = nullptr;
    uint8_t* readbackMap = nullptr;
    uint32_t pitchIn = 0, pitchOut = 0;
    // The service's handlers (their delegates' weak object + adjustment): re-served with the real picture if this job fails.
    int handlerCount = 0;
    uint64_t handlerWeak[4] = {};
    int32_t handlerAdj[4] = {};
    int leftovers = 0;           // leftover save-thumbnail bindings held out of the placeholder call (shot130q)
    uint8_t* leftoverInst[GpuMenuShotHeld::kMax] = {};  // their delegate instances (re-checked at the delivery)
};
Job g_jobs[kJobs];
ScriptArray g_markers[kJobs];    // the ReadSurfaceCommand's OutData for job k (never written: our command replaces the read)
std::atomic<uint32_t> g_nextJob{0};
// RHI-thread FIFO of armed jobs (pushed on the render thread before the trigger copy is enqueued)
std::atomic<uint32_t> g_fifoHead{0}, g_fifoTail{0};
Job* g_fifo[16];
std::atomic<void*> g_triggerStaging{nullptr};
std::atomic<void*> g_trigger{nullptr};  // our FRHIGPUTextureReadback (1x1 copies of the back buffer), made on the render thread
constexpr size_t kReadbackFence = 0x08, kFencePoll = 0x18, kFencePending = 0x10;

// ---- D3D12 objects (created on the game thread at first use) ----
std::mutex g_resLock;
ID3D12Device* g_device = nullptr;
ID3D12RootSignature* g_rootSig = nullptr;
ID3D12PipelineState* g_pso = nullptr;
ID3D12Resource* g_lut = nullptr;       // upload heap, one block per job: B, G, R tables (1024 uints each) + the byte table (256)
uint32_t* g_lutMap = nullptr;          // persistently mapped
constexpr uint32_t kLutUints = 3072 + 256, kLutBytes = kLutUints * 4;
uint32_t g_tabSdr[3072], g_tabHdr[3072];
ID3D12Resource* g_inBuf = nullptr;     // default heap, COMMON between uses
ID3D12Resource* g_outBuf = nullptr;    // default heap, UAV allowed, COMMON between uses
ID3D12Resource* g_readback = nullptr;  // readback heap (modes 2/3)
uint8_t* g_readbackMap = nullptr;
int32_t g_resW = 0, g_resH = 0;
uint32_t g_pitchIn = 0, g_pitchOut = 0;   // bytes
std::atomic<uint64_t> g_lastUseTicks{0};
bool g_hdrLut = false;
std::atomic<int32_t> g_bbW{0}, g_bbH{0};  // the back buffer last seen on the render thread (format R10G10B10A2)
std::atomic<int> g_bbFormat{-1};
std::atomic<bool> g_probeWanted{false};

// stats
std::atomic<uint64_t> s_taken{0}, s_recorded{0}, s_declined{0}, s_failed{0}, s_verifyOk{0}, s_verifyBad{0}, s_skipResize{0};
std::atomic<uint64_t> s_gtTicks{0};
std::atomic<uint64_t> s_leftoverShots{0};
std::atomic<uint64_t> s_compares{0};  // value 3: menu screenshots compared with the game's picture so far
thread_local bool t_active = false;
thread_local Job* t_job = nullptr;

// The service's picture, delivered on the game thread once the asynchronous read-back has it. word = generation << 8 | state
// (0 none, 1 armed: waiting for pixels, 2 pixels ready); the helper's hand-over and the game thread's drop use compare-exchange,
// and the pixel buffer has exactly one owner (exchange).
struct ServicePending {
    std::atomic<uint64_t> word{0};
    std::atomic<ScriptArray*> picture{nullptr};  // the game's array (its allocator), made by the helper; the holder is ours
    uint64_t weak = 0;           // FWeakObjectPtr of the delegate (object index + serial)
    int32_t adj = 0;
    void* weakGet = nullptr;
    int32_t w = 0, h = 0;
    uint64_t tArm = 0;
    uint64_t handle = 0;         // the service's engine-delegate handle of this capture (a new capture binds a new one)
    uint8_t* obj = nullptr;
    int job = 0;                 // 1-based
};
ServicePending g_svc;
uint32_t g_svcGen = 0;           // game thread
int SvcState() { return static_cast<int>(g_svc.word.load(std::memory_order_acquire) & 0xFF); }
std::atomic<uint64_t> s_svcDelivered{0}, s_svcDropped{0}, s_svcLate{0}, s_gtFrames{0};
std::atomic<uint64_t> g_lastGtFrameTicks{0};

uint64_t Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return static_cast<uint64_t>(t.QuadPart); }
double Ms(uint64_t ticks)
{
    static const double perMs = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart) / 1000.0; }();
    return static_cast<double>(ticks) / perMs;
}
uint32_t Align256(uint32_t v) { return (v + 255u) & ~255u; }

void SwitchOff(const char* why)
{
    if (g_mode.exchange(0) != 0) Log("[gpushot] %s: GpuMenuShot switched off for this session (menu screenshots the game's way)", why);
}

// ---- setups the takeover is not made on (gh54, GitHub issue #54) ----
// An Intel Arc B580 with OptiScaler (DLSS frame generation sent to XeFG) hung the GPU (DXGI_ERROR_DEVICE_HUNG, DRED page
// fault on a freed heap) at the session's first takeover, 1.4.0 and 1.5.0; GpuMenuShot=0 stopped it. Our recorded
// commands were checked (bounds, states, buffer lifetimes, fences) without finding the fault, and it does not happen on the
// AMD GPUs it was verified on. The takeover also drops the stock GPU drain of the menu-open frame (the game's synchronous
// read-back waits for the GPU), which a third-party swap-chain or frame-generation layer may rely on. So on an Intel GPU, or
// with such a layer loaded, menu screenshots stay the game's (as GpuMenuShot=0). Decided once a session, at the first menu
// screenshot at which it can be (a loaded layer at once; the vendor once the game's GPU is known); one log line.
const char* const kSetupWhy = "not on this setup (see the line above)";
int g_setupState = -1;          // game thread: -1 not decided, 0 the takeover may run, 1 not on this setup
char g_setupWhy[400] = {};

bool PathUnder(const wchar_t* path, const wchar_t* dir)
{
    const size_t n = wcslen(dir);
    return n && _wcsnicmp(path, dir, n) == 0 && (path[n] == L'\\' || path[n] == L'/');
}

}  // namespace
// The image of a loaded module holds the ASCII text (committed, readable pages only; self-tested).
bool GpuMenuShotImageHolds(const uint8_t* base, size_t size, const char* text)
{
    const size_t tn = strlen(text);
    const uint8_t* p = base;
    const uint8_t* const end = base + size;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(p, &mi, sizeof mi) || !mi.RegionSize) return false;
        const uint8_t* const r0 = static_cast<const uint8_t*>(mi.BaseAddress);
        const uint8_t* r1 = r0 + mi.RegionSize;
        if (r1 > end) r1 = end;
        const DWORD pr = mi.Protect & 0xFF;
        const bool readable = mi.State == MEM_COMMIT && !(mi.Protect & PAGE_GUARD) &&
                              (pr == PAGE_READONLY || pr == PAGE_READWRITE || pr == PAGE_WRITECOPY || pr == PAGE_EXECUTE_READ ||
                               pr == PAGE_EXECUTE_READWRITE || pr == PAGE_EXECUTE_WRITECOPY);
        if (readable && r1 - (p > r0 ? p : r0) >= static_cast<ptrdiff_t>(tn)) {
            const uint8_t* q = p > r0 ? p : r0;
            for (; q + tn <= r1; ++q)
                if (*q == static_cast<uint8_t>(text[0]) && memcmp(q, text, tn) == 0) return true;
        }
        p = r1;
    }
    return false;
}
namespace {

// The loaded modules' layer, read once (game thread; rev gh54 S1/S2/S4): g_layerScanned false until the module list was read.
bool g_layerScanned = false;
const char* g_layer = nullptr;  // the reason when a layer is loaded
char g_layerDetail[MAX_PATH + 8] = {};

// One pass over the loaded modules (Toolhelp32, KERNEL32; any thread). false = the list could not be read (tried again at the
// next screenshot).
bool ScanLayers(const char** out, char* detail, size_t detailSize)
{
    detail[0] = 0;
    wchar_t sys[MAX_PATH] = {};
    const UINT sn = GetSystemDirectoryW(sys, MAX_PATH);
    if (!sn || sn >= MAX_PATH) return false;  // without it every system DXGI would look like a proxy
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ScanLayers), &self);
    HANDLE snap = INVALID_HANDLE_VALUE;
    for (int tries = 0; tries < 4 && snap == INVALID_HANDLE_VALUE; ++tries) {
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
        if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) break;  // BAD_LENGTH: a module (un)loading, retry
    }
    if (snap == INVALID_HANDLE_VALUE) return false;
    const char* layer = nullptr;
    MODULEENTRY32W me{};
    me.dwSize = sizeof me;
    for (BOOL ok = Module32FirstW(snap, &me); ok && !layer; ok = Module32NextW(snap, &me)) {
        if (me.hModule == self) continue;
        const char* const why = GpuMenuShotLayerRule(me.szModule, PathUnder(me.szExePath, sys));
        if (why == kGpuMenuShotLayerScan) {
            // Held while its image is read, so it cannot be unloaded in between (the snapshot is only a copy of the list).
            HMODULE pin = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(me.modBaseAddr), &pin) && pin) {
                if (pin == me.hModule && GpuMenuShotImageHolds(me.modBaseAddr, me.modBaseSize, "OptiScaler")) layer = "OptiScaler";
                FreeLibrary(pin);
            }
        } else if (why) {
            layer = why;
        }
        if (layer) snprintf(detail, detailSize, " (%ls)", me.szModule);
    }
    CloseHandle(snap);
    *out = layer;
    return true;
}

// pauseopen (2026-12-23, S-051): the pass took 10.7 ms inside the session's first menu opening (a play log of 2026-12-22). It is made ahead on the
// monitor thread instead, and a counter of the modules loaded and unloaded since (LdrRegisterDllNotification) says at the first
// takeover whether it still holds: counter unmoved = the same list, the same verdict; moved, or no counter = read there as before.
// The callback runs under Windows' loader lock: it adds to the counter, nothing else.
struct LayersRead {
    bool have = false;
    uint64_t at = 0;  // the counter in front of the pass
    const char* layer = nullptr;
    char detail[MAX_PATH + 8] = {};
    double ms = 0;
};
std::mutex g_layersLock;
LayersRead g_layersRead;                 // under g_layersLock
std::atomic<uint64_t> g_moduleEvents{0};
std::atomic<int> g_moduleWatch{0};       // 0 not asked yet, 1 the counter runs, -1 Windows refused it
std::atomic<bool> g_layersDone{false};   // the first takeover has its verdict: nothing more to read ahead
uint64_t g_layersQuiet = ~0ull;          // monitor thread: the counter at its last look
void CALLBACK OnModuleEvent(ULONG, const void*, void*) { g_moduleEvents.fetch_add(1, std::memory_order_release); }

void LayersAheadStep()  // monitor thread
{
    if (g_moduleWatch.load(std::memory_order_relaxed) == 0) {
        using RegisterFn = LONG(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const void*, void*), void*, void**);
        static void* cookie = nullptr;
        const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        const auto reg = nt ? reinterpret_cast<RegisterFn>(GetProcAddress(nt, "LdrRegisterDllNotification")) : nullptr;
        const bool ok = reg && reg(0, &OnModuleEvent, nullptr, &cookie) == 0;
        g_moduleWatch.store(ok ? 1 : -1, std::memory_order_release);
        if (!ok) Log("[gpushot] no DLL load notification from Windows: the loaded modules are read at the first menu screenshot, as before");
    }
    const uint64_t now = g_moduleEvents.load(std::memory_order_acquire);
    LayersRead was;
    {
        std::lock_guard<std::mutex> lock(g_layersLock);
        was = g_layersRead;
    }
    const bool due = GpuMenuShotLayersDue(g_moduleWatch.load(std::memory_order_relaxed) == 1, was.have, was.at, g_layersQuiet, now);
    g_layersQuiet = now;
    if (!due) return;
    LayersRead n;
    n.at = now;
    const uint64_t t0 = Ticks();
    if (!ScanLayers(&n.layer, n.detail, sizeof n.detail)) return;
    n.ms = Ms(Ticks() - t0);
    n.have = true;
    std::lock_guard<std::mutex> lock(g_layersLock);
    g_layersRead = n;
}
// The reading made ahead, when it still holds
bool LayersAhead(LayersRead* out)
{
    std::lock_guard<std::mutex> lock(g_layersLock);
    if (!GpuMenuShotLayersHold(g_moduleWatch.load(std::memory_order_acquire) == 1, g_layersRead.have, g_layersRead.at, g_moduleEvents.load(std::memory_order_acquire))) return false;
    *out = g_layersRead;
    return true;
}

// What the first menu will say about the loaded modules, as far as it is known now (game thread). false = not known at the moment (a module was loaded
// or unloaded a moment ago): ask again later. Without Windows' notification nothing is read ahead: true, no layer.
bool LayerSoFar(const char** layer)
{
    LayersRead a;
    *layer = nullptr;
    if (g_layerScanned) return *layer = g_layer, true;
    if (LayersAhead(&a)) return *layer = a.layer, true;
    return g_moduleWatch.load(std::memory_order_acquire) == -1;
}

// true = decided (*verdict: nullptr = the takeover may run, else the reason; detail names the module when a layer is the
// reason). false = not yet: the GPU is not known and no layer was seen, or the module list could not be read.
// GameAdapter() is read once here, so a monitor-thread update in between cannot decide without a check (rev gh54 M1).
bool SetupCheck(const char** verdict, char* detail, size_t detailSize)
{
    detail[0] = 0;
    *verdict = nullptr;
    if (!g_layerScanned) {  // review S3-2: the first scan's cost logged once
        const uint64_t t0 = Ticks();
        LayersRead ahead;
        const bool held = LayersAhead(&ahead);
        if (held) {
            g_layer = ahead.layer;
            memcpy(g_layerDetail, ahead.detail, sizeof g_layerDetail);
        }
        g_layerScanned = held || ScanLayers(&g_layer, g_layerDetail, sizeof g_layerDetail);
        if (g_layerScanned) {  // once a session
            g_layersDone.store(true, std::memory_order_relaxed);
            if (held)
                Log("[gpushot] loaded modules checked for swap-chain layers (gh54): %.2f ms on the game thread (read ahead on the monitor thread in "
                    "%.2f ms, no module loaded or unloaded since)", Ms(Ticks() - t0), ahead.ms);
            else
                Log("[gpushot] loaded modules checked for swap-chain layers (gh54): %.2f ms on the game thread (%s)", Ms(Ticks() - t0),
                    g_moduleWatch.load(std::memory_order_relaxed) == 1 ? "a module was loaded or unloaded since the reading ahead, or there was none yet"
                                                                       : "not read ahead");
        }
    }
    IDXGIAdapter3* const ad = GameAdapter();
    if (!ad && !g_layer) return false;  // the vendor is not known yet: decided at a later screenshot
    uint32_t vendor = 0;
    if (ad) {
        DXGI_ADAPTER_DESC d{};
        if (SUCCEEDED(ad->GetDesc(&d))) vendor = d.VendorId;
    }
    *verdict = GpuMenuShotSetupRule(vendor, g_layer);
    if (!*verdict && !g_layerScanned) return false;  // no reason yet, but the modules are still unread
    if (*verdict && *verdict == g_layer) snprintf(detail, detailSize, "%s", g_layerDetail);  // the module named when it is the reason
    return true;
}
}  // namespace

// Self-tested: a reading made ahead is due (monitor thread) once the counter stood still from one look to the next (~1 s), and
// again whenever it moved; it holds at the takeover only while the counter is where it was in front of the reading.
bool GpuMenuShotLayersDue(bool watched, bool have, uint64_t readAt, uint64_t lastLook, uint64_t now)
{
    return watched && now == lastLook && (!have || readAt != now);
}
bool GpuMenuShotLayersHold(bool watched, bool have, uint64_t readAt, uint64_t now) { return watched && have && readAt == now; }
void GpuMenuShotLayersAhead()  // monitor thread, each second
{
    if (GpuMenuShotMode() != 0 && !g_layersDone.load(std::memory_order_relaxed)) LayersAheadStep();
}
// Self-test with real modules (failed checks as bits, 0 = all passed): read ahead after a quiet look; a library loaded in between, and one
// unloaded, make the reading void; the next reading says what a pass at that moment says.
int GpuMenuShotLayersTest()
{
    int bad = 0;
    LayersRead a;
    const auto same = [](const LayersRead& x) {
        const char* layer = nullptr;
        char detail[MAX_PATH + 8];
        return ScanLayers(&layer, detail, sizeof detail) && layer == x.layer && !strcmp(detail, x.detail);
    };
    for (int i = 0; i < 3; ++i) LayersAheadStep();
    if (g_moduleWatch.load() != 1) return 1;
    if (!LayersAhead(&a) || !same(a)) bad |= 2;
    const char* layer = nullptr;
    if (!g_layerScanned && (!LayerSoFar(&layer) || layer != a.layer)) bad |= 128;
    HMODULE lib = nullptr;
    for (const wchar_t* n : {L"mstask.dll", L"wmi.dll", L"hid.dll", L"traffic.dll"})
        if (!GetModuleHandleW(n) && (lib = LoadLibraryW(n)) != nullptr) break;
    if (!lib) return bad | 4;
    if (LayersAhead(&a)) bad |= 8;
    if (!g_layerScanned && LayerSoFar(&layer)) bad |= 256;  // the buffers wait: not "no layer"
    LayersAheadStep();  // the counter moved since the last look: not read yet
    if (LayersAhead(&a)) bad |= 16;
    LayersAheadStep();
    if (!LayersAhead(&a) || !same(a)) bad |= 32;
    FreeLibrary(lib);
    if (LayersAhead(&a)) bad |= 64;
    std::lock_guard<std::mutex> lock(g_layersLock);
    g_layersRead = {};
    g_layersQuiet = ~0ull;
    return bad;
}

// Self-tested rules. A module's name and whether it was loaded from the Windows system folder (the driver store is under it):
// a reason, kGpuMenuShotLayerScan (a proxy DLL name outside the system folder: its image is searched for OptiScaler's name),
// or nullptr. The game's own DLLs (UE4SS's dwmapi.dll, Streamline, FidelityFX, XeSS) are not layers here; dbghelp.dll is
// searched (an OptiScaler proxy name; the game's own copy sits in Engine\Binaries\ThirdParty\DbgHelp and lacks the text).
const char* const kGpuMenuShotLayerScan = "scan";
const char* GpuMenuShotLayerRule(const wchar_t* name, bool fromSystemFolder)
{
    wchar_t low[MAX_PATH] = {};
    size_t i = 0;
    for (; name[i] && i + 1 < MAX_PATH; ++i) low[i] = static_cast<wchar_t>(towlower(name[i]));
    if (wcsstr(low, L"optiscaler")) return "OptiScaler";
    if (wcsstr(low, L"dlss-enabler") || wcsstr(low, L"dlss_enabler")) return "DLSS Enabler";
    if (wcsstr(low, L"dlssg_to_fsr3")) return "a DLSS-G to FSR 3 frame generation replacement";
    if (fromSystemFolder) return nullptr;
    if (!wcscmp(low, L"dxgi.dll") || !wcscmp(low, L"d3d12.dll") || !wcscmp(low, L"d3d11.dll"))
        return "a DXGI / Direct3D proxy DLL (a third-party swap-chain layer)";
    static const wchar_t* const kProxyNames[] = {L"winmm.dll", L"version.dll", L"wininet.dll", L"winhttp.dll", L"dinput8.dll",
                                                 L"dbghelp.dll", L"nvngx.dll", L"nvapi64.dll", L"_nvngx.dll"};
    for (const wchar_t* p : kProxyNames)
        if (!wcscmp(low, p)) return kGpuMenuShotLayerScan;
    if (i > 4 && !wcscmp(low + i - 4, L".asi")) return kGpuMenuShotLayerScan;
    return nullptr;
}
// The setup's verdict: nullptr = the takeover may run.
const char* GpuMenuShotSetupRule(uint32_t vendorId, const char* layer)
{
    if (vendorId == 0x8086) return "an Intel GPU";
    if (layer) return layer;
    return nullptr;
}

void BufAheadGiveBack(const char* why);  // GpuMenuShotBuffersAhead (below): the arrival rule's watch gives its pair back
extern std::atomic<int> g_bufAheadKey;
namespace {

// ---- RHI thread ----
// RetrieveTexture as RHICopyTexture does it: the presentable back-buffer reference resolved, then the linked object for
// the context's GPU. Returns the FD3D12Resource*.
uint8_t* D3D12ResourceOf(void* texture, uint32_t gpu)
{
    uint8_t* t = static_cast<uint8_t*>(texture);
    if (!t) return nullptr;
    const uint8_t* desc = VSlot<DescFn>(t, 0x08)(t);
    if ((*reinterpret_cast<const uint32_t*>(desc) >> 18) & 1) {
        uint8_t* const vp = *reinterpret_cast<uint8_t**>(t + 0x248);
        if (!vp) return nullptr;
        if (t[0x250] != 0 && vp[0x2A] != vp[0x118]) t = *reinterpret_cast<uint8_t**>(vp + 0x110);
        else t = *reinterpret_cast<uint8_t**>(vp + 0x90);
        if (!t) return nullptr;
    }
    uint8_t* const base = VSlot<BaseFn>(t, 0x30)(t);
    if (!base) return nullptr;
    uint8_t* const linked = *reinterpret_cast<uint8_t**>(base + 0x130 + 8ull * gpu);
    return linked ? *reinterpret_cast<uint8_t**>(linked + 0xB8) : nullptr;
}

ID3D12Resource* NativeOf(uint8_t* d3d12Resource) { return d3d12Resource ? *reinterpret_cast<ID3D12Resource**>(d3d12Resource + 0x20) : nullptr; }

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

bool IsR10(DXGI_FORMAT f) { return f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS; }
bool IsBgra8(DXGI_FORMAT f)
{
    return f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_TYPELESS || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

// After the trigger's own copy (the engine's barriers done and its batch flushed): our commands on the same list.
// declineOnly (G-S4): set when the reason is a size that changed since the game thread (a resize): that shot is left to the
// game's picture, the key stays on.
const char* Record(uint8_t* irhi, Job* j, bool* declineOnly)
{
    uint8_t* const common = irhi - kContextFromIrhi;
    const uint32_t mask = *reinterpret_cast<uint32_t*>(irhi + kIrhiGpuMask);
    unsigned long gpu = 0;
    if (mask && !_BitScanForward(&gpu, mask)) gpu = 0;
    uint8_t* const list = *reinterpret_cast<uint8_t**>(common + kCtxCommandList);
    if (!list) return "no open command list";
    auto* const cl = *reinterpret_cast<ID3D12GraphicsCommandList**>(list + kListD3D);
    if (!cl) return "no D3D12 command list";
    ID3D12Resource* const bb = NativeOf(D3D12ResourceOf(j->bbTex, gpu));
    if (!bb) return "the back buffer's D3D12 resource not found";
    const D3D12_RESOURCE_DESC bd = bb->GetDesc();
    if (bd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !IsR10(bd.Format) || bd.SampleDesc.Count != 1)
        return "the back buffer is not as expected";
    if (bd.Width < static_cast<UINT64>(j->x0 + j->w) || bd.Height < static_cast<UINT>(j->y0 + j->h)) {
        *declineOnly = true;
        return "the back buffer is smaller than the shot (resized)";
    }
    uint8_t* outResList[4] = {};
    ID3D12Resource* outList[4] = {};
    {
        for (int k = 0; k < j->textureCount; ++k) {
            outResList[k] = D3D12ResourceOf(j->outTex[k], gpu);
            outList[k] = NativeOf(outResList[k]);
            if (!outList[k]) return "the texture's D3D12 resource not found";
            const D3D12_RESOURCE_DESC od = outList[k]->GetDesc();
            if (od.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !IsBgra8(od.Format) || od.MipLevels != 1 ||
                od.DepthOrArraySize != 1 || od.SampleDesc.Count != 1)
                return "the texture is not as expected";
            if (od.Width != static_cast<UINT64>(j->w) || od.Height != static_cast<UINT>(j->h)) {
                *declineOnly = true;
                return "the texture's size differs from the shot's";
            }
            if ((outResList[k][0xDF] & 1) == 0 &&
                *reinterpret_cast<uint32_t*>(outResList[k] + 0xC0) !=
                    static_cast<uint32_t>(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE))
                return "the texture's default state is not shader-read";
        }
    }
    ID3D12Resource* const inBuf = j->inBuf;
    ID3D12Resource* const outBuf = j->outBuf;
    ID3D12Resource* const readback = j->readback;
    const uint32_t pitchIn = j->pitchIn, pitchOut = j->pitchOut;
    if (!inBuf || !outBuf) return "buffers not ready";
    int commands = 0;
    // 1. The back buffer's pixels (in COPY_SOURCE since the trigger's copy) into our buffer.
    {
        D3D12_RESOURCE_BARRIER b[2] = {Transition(inBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST),
                                       Transition(outBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
        cl->ResourceBarrier(2, b);
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = inBuf;
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Offset = 0;
        dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R10G10B10A2_UNORM, static_cast<UINT>(j->w), static_cast<UINT>(j->h), 1, pitchIn};
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = bb;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.SubresourceIndex = 0;
        const D3D12_BOX box{static_cast<UINT>(j->x0), static_cast<UINT>(j->y0), 0, static_cast<UINT>(j->x0 + j->w),
                            static_cast<UINT>(j->y0 + j->h), 1};
        cl->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
        D3D12_RESOURCE_BARRIER b2 = Transition(inBuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &b2);
        commands += 3;
    }
    // 2. The compute pass.
    {
        const uint32_t consts[4] = {static_cast<uint32_t>(j->w), static_cast<uint32_t>(j->h), pitchIn / 4, pitchOut / 4};
        cl->SetComputeRootSignature(g_rootSig);
        cl->SetPipelineState(g_pso);
        cl->SetComputeRoot32BitConstants(0, 4, consts, 0);
        cl->SetComputeRootShaderResourceView(1, g_lut->GetGPUVirtualAddress() + static_cast<UINT64>(j - g_jobs) * kLutBytes);
        cl->SetComputeRootShaderResourceView(2, inBuf->GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(3, outBuf->GetGPUVirtualAddress());
        cl->Dispatch((static_cast<UINT>(j->w) + 7) / 8, (static_cast<UINT>(j->h) + 7) / 8, 1);
        D3D12_RESOURCE_BARRIER b[2] = {Transition(inBuf, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON),
                                       Transition(outBuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE)};
        cl->ResourceBarrier(2, b);
        commands += 8;
    }
    D3D12_TEXTURE_COPY_LOCATION outFoot{};
    outFoot.pResource = outBuf;
    outFoot.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    outFoot.PlacedFootprint.Offset = 0;
    outFoot.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<UINT>(j->w), static_cast<UINT>(j->h), 1, pitchOut};
    {
        // 3. Into each texture, with the engine's own barrier handling for it (as RHICopyTexture's destination).
        for (int k = 0; k < j->textureCount; ++k) {
            uint8_t* const outRes = outResList[k];
            ID3D12Resource* const out = outList[k];
            const bool tracked = (outRes[0xDF] & 1) != 0;
            const uint32_t def = *reinterpret_cast<uint32_t*>(outRes + 0xC0);
            if (tracked)
                reinterpret_cast<TransitionFn>(g_sites.transition)(common, outRes, kStateTbd, D3D12_RESOURCE_STATE_COPY_DEST, kAllSubresources);
            else
                reinterpret_cast<AddBarrierFn>(g_sites.addBarrier)(common, outRes, def, D3D12_RESOURCE_STATE_COPY_DEST, kAllSubresources, nullptr);
            reinterpret_cast<CommonFn>(g_sites.flush)(common);
            D3D12_TEXTURE_COPY_LOCATION texLoc{};
            texLoc.pResource = out;
            texLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            texLoc.SubresourceIndex = 0;
            outFoot.PlacedFootprint.Footprint.Format =
                out->GetDesc().Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM;
            cl->CopyTextureRegion(&texLoc, 0, 0, 0, &outFoot, nullptr);
            commands += 1;
            if (j->mode == 3 && k == 0 && readback) {
                // Verify: the (first) texture itself read back.
                if (tracked)
                    reinterpret_cast<TransitionFn>(g_sites.transition)(common, outRes, kStateTbd, D3D12_RESOURCE_STATE_COPY_SOURCE, kAllSubresources);
                else
                    reinterpret_cast<AddBarrierFn>(g_sites.addBarrier)(common, outRes, D3D12_RESOURCE_STATE_COPY_DEST,
                                                                         D3D12_RESOURCE_STATE_COPY_SOURCE, kAllSubresources, nullptr);
                reinterpret_cast<CommonFn>(g_sites.flush)(common);
                D3D12_TEXTURE_COPY_LOCATION rb{};
                rb.pResource = readback;
                rb.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                rb.PlacedFootprint = outFoot.PlacedFootprint;
                cl->CopyTextureRegion(&rb, 0, 0, 0, &texLoc, nullptr);
                commands += 1;
                if (!tracked)
                    reinterpret_cast<AddBarrierFn>(g_sites.addBarrier)(common, outRes, D3D12_RESOURCE_STATE_COPY_SOURCE, def, kAllSubresources, nullptr);
            } else if (!tracked) {
                reinterpret_cast<AddBarrierFn>(g_sites.addBarrier)(common, outRes, D3D12_RESOURCE_STATE_COPY_DEST, def, kAllSubresources, nullptr);
            }
            reinterpret_cast<ResidencyFn>(g_sites.residency)(common, outRes);
        }
    }
    {
        D3D12_RESOURCE_BARRIER b = Transition(outBuf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
        cl->ResourceBarrier(1, &b);
        commands += 1;
    }
    // The engine's state cache: the compute PSO and root signature on this list are ours now (as TransitionComputeState).
    common[kCtxNeedSetPso] = 1;
    common[kCtxNeedComputeRootSig] = 1;
    *reinterpret_cast<int32_t*>(list + kListNumCommands) += commands;
    return nullptr;
}

void CopyTextureHook(void* ctx, void* src, void* dst, const void* info)
{
    if (dst != g_triggerStaging.load(std::memory_order_acquire) || g_fifoHead.load(std::memory_order_acquire) == g_fifoTail.load(std::memory_order_relaxed)) {
        g_origCopy(ctx, src, dst, info);
        return;
    }
    const uint32_t tail = g_fifoTail.load(std::memory_order_relaxed);
    Job* const j = g_fifo[tail % 16];
    g_fifoTail.store(tail + 1, std::memory_order_release);
    g_origCopy(ctx, src, dst, info);  // the trigger: the engine's barriers for the back buffer, its batch flushed
    const uint64_t t0 = Ticks();
    bool declineOnly = false;
    const bool forced = false;
    const char* why =
                      (j->bbTex == src) ? Record(static_cast<uint8_t*>(ctx), j, &declineOnly)
                                        : "the trigger copy's source is not the job's back buffer";
    j->rhiMs = Ms(Ticks() - t0);
    j->tRhi = Ticks();
    g_lastUseTicks.store(j->tRhi, std::memory_order_relaxed);
    if (why) {
        Log("[gpushot] RHI thread: %s: this menu screenshot is not drawn by the GPU pass (its handlers get the read-back picture)", why);
        s_failed.fetch_add(1, std::memory_order_relaxed);
        j->state.store(4, std::memory_order_release);
        if (!declineOnly && !forced) SwitchOff("unexpected state on the RHI thread");
        return;
    }
    s_recorded.fetch_add(1, std::memory_order_relaxed);
    j->state.store(3, std::memory_order_release);
}

// ---- render thread ----
// 0 = armed; 1 = declined, expected (the back buffer changed format or size: the cache is refreshed); 2 = unexpected.
int RenderThreadJob(Job* j, void** ctx, void* cmdList)
{
    void* const rt = ctx[0];
    void** const ref = VSlot<RtTexFn>(rt, 0x10)(rt);
    void* const bbTex = ref ? *ref : nullptr;
    if (!bbTex) return 2;
    const uint8_t* const desc = VSlot<DescFn>(bbTex, 0x08)(bbTex);
    const int32_t ex = *reinterpret_cast<const int32_t*>(desc + kDescExtent), ey = *reinterpret_cast<const int32_t*>(desc + kDescExtent + 4);
    g_bbFormat.store(desc[kDescFormat], std::memory_order_relaxed);
    g_bbW.store(ex, std::memory_order_relaxed);
    g_bbH.store(ey, std::memory_order_relaxed);
    if (j->mode < 0) return 0;  // a probe: the back buffer recorded
    const int32_t* const rect = reinterpret_cast<const int32_t*>(ctx + 2);
    if (desc[kDescSamples] != 1 || desc[kDescDimension] != 0 || desc[kDescFormat] != kPfA2B10G10R10) return 1;
    if (rect[0] != j->x0 || rect[1] != j->y0 || rect[2] - rect[0] != j->w || rect[3] - rect[1] != j->h || rect[2] > ex || rect[3] > ey) return 1;
    j->bbTex = bbTex;
    {
        if (j->textureCount <= 0) return 2;
        for (int k = 0; k < j->textureCount; ++k) {
            auto* const tex = static_cast<uint8_t*>(j->textures[k]);
            if (!tex) return 2;
            uint8_t* const res = *reinterpret_cast<uint8_t**>(tex + kTexResourceRT);
            if (!res || res != *reinterpret_cast<uint8_t**>(tex + kTexResourceGT)) return 2;
            void* const outTex = *reinterpret_cast<void**>(res + kResourceTextureRhi);
            if (!outTex) return 2;
            const uint8_t* const od = VSlot<DescFn>(outTex, 0x08)(outTex);
            if (*reinterpret_cast<const int32_t*>(od + kDescExtent) != j->w || *reinterpret_cast<const int32_t*>(od + kDescExtent + 4) != j->h ||
                od[kDescFormat] != kPfB8G8R8A8 || od[kDescMips] != 1 || od[kDescSamples] != 1 || od[kDescDimension] != 0)
                return 2;
            j->outTex[k] = outTex;
        }
    }
    const IntVec pos{j->x0, j->y0, 0}, size{1, 1, 1};
    void* trigger = g_trigger.load(std::memory_order_acquire);
    if (!trigger) {
        void* const rb = _aligned_malloc(kReadbackSize, 16);
        if (!rb) return 2;
        memset(rb, 0, kReadbackSize);
        reinterpret_cast<CtorFn>(g_st.readbackCtor)(rb, 0);
        if (*reinterpret_cast<void**>(rb) != g_st.readbackVtable) { _aligned_free(rb); return 2; }
        // A first 1x1 copy, not armed, makes the staging texture, so every armed copy has a known destination.
        reinterpret_cast<EnqueueCopyFn>((*reinterpret_cast<void***>(rb))[1])(rb, cmdList, bbTex, &pos, 0, &size);
        void* const staging = *reinterpret_cast<void**>(static_cast<uint8_t*>(rb) + kReadbackStaging);
        if (!staging) return 2;
        const uint8_t* const sd = VSlot<DescFn>(staging, 0x08)(staging);
        Log("[gpushot] trigger read-back's staging texture: %dx%d (format %d)", *reinterpret_cast<const int32_t*>(sd + kDescExtent),
            *reinterpret_cast<const int32_t*>(sd + kDescExtent + 4), sd[kDescFormat]);
        g_triggerStaging.store(staging, std::memory_order_release);
        g_trigger.store(rb, std::memory_order_release);
        trigger = rb;
    }
    // Arm (before the copy is enqueued: with the RHI thread bypassed the copy runs inside EnqueueCopy).
    const uint32_t head = g_fifoHead.load(std::memory_order_relaxed);
    if (head - g_fifoTail.load(std::memory_order_acquire) >= 16) return 2;
    g_fifo[head % 16] = j;
    j->state.store(2, std::memory_order_release);
    g_fifoHead.store(head + 1, std::memory_order_release);
    reinterpret_cast<EnqueueCopyFn>((*reinterpret_cast<void***>(trigger))[1])(trigger, cmdList, bbTex, &pos, 0, &size);
    if (*reinterpret_cast<void**>(static_cast<uint8_t*>(trigger) + kReadbackStaging) != g_triggerStaging.load(std::memory_order_relaxed))
        Log("[gpushot] render thread: the trigger's staging texture changed (unexpected)");
    reinterpret_cast<CmdFn>(g_st.executeAndReset)(cmdList, 0);  // ImmediateFlush(DispatchToRHIThread), as save_thumb does
    reinterpret_cast<CmdFn1>(g_st.initContexts)(cmdList);
    return 0;
}

// ---- game thread ----
bool BuildTables()
{
    uint32_t* const t = g_tabSdr;
    // SDR: the read-back's requantize (fix 40's conversion = UE's), one channel at a time.
    for (uint32_t v = 0; v < 1024; ++v) {
        const uint32_t px[3] = {v << 20, v << 10, v};
        uint32_t c[3] = {};
        ConvertR10G10B10A2ToColor(3, 1, reinterpret_cast<const uint8_t*>(px), 12, c);
        t[v] = c[0] & 0xFF;
        t[1024 + v] = (c[1] >> 8) & 0xFF;
        t[2048 + v] = (c[2] >> 16) & 0xFF;
    }
    // Each byte depends on its own field only (fix 40's self-test proves it; checked again on mixed pixels here).
    uint32_t seed = 12345;
    for (int i = 0; i < 4096; ++i) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t c = 0;
        ConvertR10G10B10A2ToColor(1, 1, reinterpret_cast<const uint8_t*>(&seed), 4, &c);
        const uint32_t e = t[(seed >> 20) & 1023] | t[1024 + ((seed >> 10) & 1023)] << 8 | t[2048 + (seed & 1023)] << 16;
        if ((c & 0xFFFFFF) != e) return false;
    }
    // HDR: SaveThumbnailAsync's tables (the game's ToFColorSRGB of v / 1023), if its HDR route is installed.
    g_hdrLut = g_st.hdrRoute;
    if (g_hdrLut) {
        for (uint32_t v = 0; v < 1024; ++v) {
            const uint32_t px[3] = {v << 20, v << 10, v};
            uint32_t c[3] = {};
            SaveThumbTestHdrConvert(px, 3, c);
            g_tabHdr[v] = c[0] & 0xFF;
            g_tabHdr[1024 + v] = (c[1] >> 8) & 0xFF;
            g_tabHdr[2048 + v] = (c[2] >> 16) & 0xFF;
        }
    }
    void* p = nullptr;
    const D3D12_RANGE none{0, 0};
    if (FAILED(g_lut->Map(0, &none, &p)) || !p) return false;
    g_lutMap = static_cast<uint32_t*>(p);
    return true;
}

ID3D12Resource* MakeBuffer(D3D12_HEAP_TYPE heap, uint64_t bytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, const wchar_t* name)
{
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = heap;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    ID3D12Resource* r = nullptr;
    if (FAILED(g_device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r)))) return nullptr;
    r->SetName(name);
    return r;
}

const char* g_bufAheadNow = nullptr;  // GT: EnsureResources is running for GpuMenuShotBuffersAhead: where (its log line says so)
bool g_bufAheadMade = false; // GT: the pair was made ahead and no menu screenshot has used it yet
// firstbuild2 (review3 S2-5 / S2): GpuMenuShotBuffersAhead makes its pair only when spareup2's arrival rule (SpareUpScreenFrame) allows
// it, in ONE check together with the spare's upload pool on the same screen; the watch after it gives both back.
uint64_t g_upBufWant = 0;     // GT: the pair's bytes GpuMenuShotBuffersAhead wants made behind this loading screen (0 = none)
bool g_bufGo = false;         // GT: the arrival rule allowed the pair on this screen (made at BuffersAheadStep's next call)
// The first-time set-up: root signature, pipeline state, tables. It counts as done once the tables are mapped (g_lutMap). A step that
// fails gives everything back, so the next call starts again (our bug, 2.0.2 and before: after such a failure the next menu opening
// wrote to a null address).
const char* EnsureSetup()
{
    if (g_lutMap) return nullptr;
    const char* const why = [] {
        if (FAILED(g_device->CreateRootSignature(0, kGpuMenuShotCs, sizeof kGpuMenuShotCs, IID_PPV_ARGS(&g_rootSig)))) return "root signature";
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = g_rootSig;
        pd.CS = {kGpuMenuShotCs, sizeof kGpuMenuShotCs};
        if (FAILED(g_device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g_pso)))) return "pipeline state";
        g_lut = MakeBuffer(D3D12_HEAP_TYPE_UPLOAD, static_cast<uint64_t>(kJobs) * kLutBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ,
                           L"OPF GpuMenuShot tables");
        if (!g_lut) return "table buffer";
        return BuildTables() ? static_cast<const char*>(nullptr) : "the conversion tables did not check out";
    }();
    if (!why) return nullptr;
    if (g_lut) g_lut->Release();  // no job used any of it: a job needs the whole set-up
    if (g_pso) g_pso->Release();
    if (g_rootSig) g_rootSig->Release();
    g_lut = nullptr, g_pso = nullptr, g_rootSig = nullptr, g_lutMap = nullptr;
    return why;
}

// HDR has no tables for good: only the finished set-up can say so. After a failed one it is tried again.
bool NoHdrTables(bool hdr) { return hdr && !g_hdrLut && g_lutMap; }

const char* EnsureResources(int32_t w, int32_t h, int mode)
{
    std::lock_guard<std::mutex> lock(g_resLock);
    if (!g_device) {
        void* const rhi = g_st.rhiGlobal ? *g_st.rhiGlobal : nullptr;
        if (!rhi) return "no RHI";
        const GameModule& game = Game();
        uint8_t* const getDev = VSlot<uint8_t*>(rhi, kRhiSlotGetDevice);
        uint8_t* const getList = VSlot<uint8_t*>(rhi, kRhiSlotGetCmdList);
        if (!game.text.Contains(getDev) || !MatchesAt(getDev, ParsePattern(kRhiGetDevice)) || !game.text.Contains(getList) ||
            !MatchesAt(getList, ParsePattern(kRhiGetCmdList)))
            return "the D3D12 RHI's vtable is not as expected";
        g_device = reinterpret_cast<GetDeviceFn>(getDev)(rhi, 0);
        if (!g_device) return "no D3D12 device";
    }
    if (const char* const why = EnsureSetup()) return why;
    if (g_resW != w || g_resH != h || !g_inBuf) {
        if (g_inBuf) {
            // The old pair is released only once its last GPU use is long past.
            if (Ms(Ticks() - g_lastUseTicks.load(std::memory_order_relaxed)) < 2000.0) return "buffers of another size still in use";
            g_inBuf->Release();
            g_outBuf->Release();
            g_inBuf = g_outBuf = nullptr;
            if (g_readback) { g_readback->Release(); g_readback = nullptr; g_readbackMap = nullptr; }
        }
        const uint64_t makeT0 = Ticks();
        g_pitchIn = Align256(static_cast<uint32_t>(w) * 4);
        g_pitchOut = Align256(static_cast<uint32_t>(w) * 4);
        g_inBuf = MakeBuffer(D3D12_HEAP_TYPE_DEFAULT, static_cast<uint64_t>(g_pitchIn) * h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON,
                             L"OPF GpuMenuShot in");
        g_outBuf = MakeBuffer(D3D12_HEAP_TYPE_DEFAULT, static_cast<uint64_t>(g_pitchOut) * h, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COMMON, L"OPF GpuMenuShot out");
        if (!g_inBuf || !g_outBuf) {
            if (g_inBuf) g_inBuf->Release();
            if (g_outBuf) g_outBuf->Release();
            g_inBuf = g_outBuf = nullptr;
            return "no video memory for the buffers";
        }
        g_resW = w;
        g_resH = h;
        Log("[gpushot] buffers for %dx%d made (2 x %.1f MB of video memory; %.2f ms on %s)", w, h, static_cast<double>(g_pitchIn) * h / 1048576.0,
            Ms(Ticks() - makeT0), g_bufAheadNow ? g_bufAheadNow : "a menu screenshot's takeover");
    }
    if (mode >= 2 && !g_readback) {
        g_readback = MakeBuffer(D3D12_HEAP_TYPE_READBACK, static_cast<uint64_t>(g_pitchOut) * h, D3D12_RESOURCE_FLAG_NONE,
                                D3D12_RESOURCE_STATE_COPY_DEST, L"OPF GpuMenuShot verify");
        void* p = nullptr;
        if (!g_readback || FAILED(g_readback->Map(0, nullptr, &p))) return "no read-back buffer";
        g_readbackMap = static_cast<uint8_t*>(p);
    }
    return nullptr;
}

// gh54: decides once whether this setup gets the takeover (-1 not yet, 0 yes, 1 no; one log line when not). Called by
// GpuMenuShotPrepare (each menu screenshot until decided) and by the probe ahead (each frame until decided).
int SetupDecide()
{
    if (g_setupState < 0) {
        char detail[MAX_PATH + 8];
        const char* setup = nullptr;
        if (SetupCheck(&setup, detail, sizeof detail)) {
            g_setupState = setup ? 1 : 0;
            if (setup) {
                snprintf(g_setupWhy, sizeof g_setupWhy, "%s%s", setup, detail);
                Log("[gpushot] not taken over on this setup: %s: menu screenshots stay the game's (as GpuMenuShot=0; a GPU "
                    "crash at menu opens was reported there, GitHub issue #54)", g_setupWhy);
            }
        }
    }
    return g_setupState;
}

// ---- GpuMenuShotProbeAhead (mapbuild13, S-051 design L1; findings "mapdesign" F5, "mapbuild13") ----
// The takeover needs the back buffer's format and size, which our render-thread step records when it sees the back buffer.
// Without this key it first sees it at the first declined menu screenshot of the session: that screenshot is "left to the
// game" ("the back buffer not seen yet (probe queued)"), so the game reads it back on the game thread (55-68 ms in the menu's
// open frame), and the probe riding on that decline records the format for open 2. With this key the same probe (the same
// GetViewportScreenShot call with our probe marker and no flush; on the render thread our ReadSurfaceCommand only reads the
// back buffer's description, no copy, no read-back, nothing drawn) is made from the per-frame ProcessScreenShots hook during
// play (from the end of the session's first loading screen), before any menu: while the format is unknown or a menu
// screenshot asked for a probe (at most every 250 ms), and
// every 2 s after that (a resolution or HDR switch is then seen before the next menu instead of costing one more decline).
// Only when GpuMenuShot takes screenshots over, the setup was decided and allowed (gh54: never on an Intel GPU or with a
// third-party swap-chain layer), and nothing of ours is in flight. The pictures are the takeover's own (byte-identical, its
// compare mode 3); the render thread still checks format and size at the real job and declines safely on a change.
constexpr double kProbeAheadSoonMs = 250.0, kProbeAheadEveryMs = 2000.0;
std::atomic<int> g_probeAheadKey{0};   // GpuMenuShotProbeAhead, written by the monitor thread
uint64_t g_probeAheadLast = 0;         // game thread: Ticks of the last probe ahead
// mapbuild13fix (review S2-1): the gh54 gate reads the loaded modules once; at the main menu a frame-generation or swap-chain
// layer that loads with the world (or an injector that attaches later) is not loaded yet. So the probe ahead (and with it the
// gate's decision from this path) starts only once the session's first loading screen has ended; the first in-game menu always
// comes after that, so it is still taken over. S3-1: the undecided gate is tried at most every 250 ms from this path.
bool g_probeLoadSeen = false, g_probePlaySeen = false;
uint64_t g_probeSetupTry = 0;
std::atomic<uint64_t> s_probeAhead{0};

// ---- GpuMenuShotSpare (menushotspare, S-051 stage 1d; worker menushotspare 2026-12-11; findings "stage1m", "menushotspare") ----
// The takeover's placeholder texture made ahead. At every takeover the backdrop handler (inside the service call with an empty
// picture) calls FImageUtils::CreateTexture2DFromImage with a view of a w x h block that is zeros at 4K (the ImageResize wrapper's
// destination; the resize itself is skipped, and HdrMenuBackground's table is skipped for a placeholder too). The call
// is UTexture2D::CreateTransient (a 31.6 MB bulk block at 4K), FImageCore::CopyImage of the zeros into it, UpdateResource: on the
// game thread, 6.95-7.77 ms at 4K, of which two 31.6 MB copies are 6 ms (stage1m; UE 5.3 ImageUtils.cpp, Texture2D.cpp). Its
// result is a texture of zeros that the GPU pass overwrites a frame later (the fallback shows it, zeros, when the pass is not
// drawn). The same call, with the same arguments, is made AHEAD instead, on a block of fresh zero pages of the screen's size,
// (a) behind a loading screen (not play: from its 30th frame, with the texture's size plus 256 MB free in the GPU's budget), or
// (b) in a calm frame of an open menu with room for it (video memory as in (a), mapbuild13fix; this frame's own time so far plus the
// estimate within the budget too; the menu's freeze has been up for 30 frames, a backdrop was made in this
// very menu, 30 frames after the last backdrop handler call, nothing of ours in flight, the last 10 frame intervals all 20 ms or
// shorter, and the largest busy time of those 10 frames (interval minus the frame-rate cap's wait) plus the make's estimate
// (the largest effective cost of the last 4 menu makes; 12 ms at 4K before the first) is at most 25 ms) (mapbuild13: the make
// had landed in a 29-31 ms menu frame 2 times in 33, findings shotsparem). The zero block's pages are touched over the frames
// before the make, 2 MB a frame, so the make's own frame does not pay their first-touch faults. Before the session's first
// backdrop the size is the back buffer's (GpuMenuShotProbeAhead), behind a loading screen only. The texture is rooted (RootSet through GUObjectArray, as MenuLoadKeep does) and handed out by the next
// takeover's call (inside a takeover only, one per job) instead of a new one. Same function, same arguments, same bytes where the
// block is zeros (sampled at the hand-out; see the zero note below): only the moment of the call differs; its name number differs, nobody reads it. The hand-out clears
// the root; from there the texture lives as the game's own (the brush holds it, the next release lets the garbage collector
// have it). Not handed out (the game's call runs): no spare yet (the first open of a session or of a key switch, a menu that was
// shut before it was 30 frames old, containers / dialogues / books opened before a player menu), another size /
// format / gamma space than the spare (it is let go and made again), the object no longer ours (pointer, serial, class, root
// bit, not garbage), a placeholder that is not zeros (sampled), a call outside a takeover (a real picture), the key off. Key
// off (live) or GpuMenuShot off: the spare is let go on the next frame. Cost: one more screen-sized texture (31.6 MB of video
// memory and of system memory at 4K, 8 MB at 1080p) held from the first menu of the session. The ImageResize wrapper's own
// 33 MB destination stays as the game has it (measured at under 0.3 ms: not worth a second hook).
// The zero note (review shotsparerev S2-1): the game's placeholder is the wrapper's destination block. ScreenshotParallel replaces
// the wrapper's zero fill with a stub (the view resize is meant to write every pixel) and the takeover skips the resize, so the
// block is never written: it is zeros only where the allocator returns fresh OS pages, which is every block above 16 MB (CachedOS
// PageAllocator, UE 5.3), i.e. 4K (31.6 MB). At 1080p / 1440p (8.3 / 14.7 MB) a cached freed block with old bytes is possible: the
// 66-spot sample then refuses the spare (the game's call runs, as before), or, where the spots happen to be zero, hands out true zeros.
constexpr size_t kOaChunks = 0x10, kOaNum = 0x24;  // FUObjectArray (as menu_load_keep.cpp reads it)
struct OaItem {
    void* object;
    int32_t flags;
    int32_t clusterRootIndex;
    int32_t serialNumber;
    int32_t pad;
};
static_assert(sizeof(OaItem) == 24);
constexpr int32_t kOaGarbage = 1 << 21, kOaAsync = 1 << 26, kOaAsyncLoading = 1 << 27, kOaUnreachable = 1 << 28,
                  kOaPendingKill = 1 << 29, kOaRootSet = 1 << 30;
constexpr int32_t kOaBad = kOaGarbage | kOaUnreachable | kOaPendingKill | kOaAsync | kOaAsyncLoading;
constexpr size_t kObjIndex = 0xC, kObjClass = 0x10;  // UObjectBase: InternalIndex, ClassPrivate
// FImageView (UE 5.3 ImageCore.h): FImageInfo {SizeX, SizeY, NumSlices, Format (u8), GammaSpace (u8)} then RawData at +0x10; the
// handler builds it at [rsp+50h] (kViewBuild below pins this)
struct ImageViewPod {
    int32_t sizeX, sizeY, numSlices;
    uint8_t format, gamma, pad[2];
    void* rawData;
};
static_assert(sizeof(ImageViewPod) == 0x18 && offsetof(ImageViewPod, rawData) == 0x10 && offsetof(ImageViewPod, format) == 0xC);
constexpr uint8_t kRawBgra8 = 1, kGammaSrgb = 2;  // ERawImageFormat::BGRA8, EGammaSpace::sRGB (the handler's 66 C7 44 24 5C 01 02)
// The handler's view construction up to the CreateTexture2DFromImage call (handler + 0x7E .. + 0xA4): mov rax,[rsp+40h] (the
// ImageResize destination's data); lea rcx,[rsp+50h];
// mov [rsp+60h],rax (RawData); mov [rsp+50h],esi (w); mov [rsp+54h],edi (h); mov dword [rsp+58h],1; mov word [rsp+5Ch],201h
constexpr char kViewBuild[] =
    "48 8B 44 24 40 48 8D 4C 24 50 48 89 44 24 60 89 74 24 50 89 7C 24 54 C7 44 24 58 01 00 00 00 66 C7 44 24 5C 01 02 E8";
constexpr size_t kViewBuildAt = 0x7E;
constexpr uint64_t kSpareMinFrames = 30;   // frames after the last backdrop handler call before a spare is made
// Frames the menu's freeze has been up before a spare is made. 90 at first (review S1-1 / S2-3: the make had landed in the first frames of any
// pause); since then the 10 calm frames, the 25 ms budget with the measured estimate and the backdrop made in this very menu decide that, and 90
// left a map looked at for under 1.5 s without a spare: the next open then made its texture itself, 7-12 ms of the open's first frame
// (mapplay: 4 of 42 opens; worker mapmargin 2026-12-15). 30 = 0.5 s at 60 fps: past the menu's fades, with the zero block ready (from frame 12, 16 frames at 4K).
// At higher rates 30 frames are still inside the fades: 0.45 s as well (review mapmarginrev S3-4).
constexpr uint64_t kSpareMinRunFrames = 30;
constexpr double kSpareMinRunMs = 450.0;
constexpr int kSpareCalmFrames = 10;       // consecutive frame intervals of kSpareCalmMs or less before a spare is made
constexpr double kSpareCalmMs = 20.0;
constexpr uint64_t kSpareRetryFrames = 600;
constexpr int kSpareMaxFails = 3;
constexpr int32_t kSpareMaxSide = 16384;
// mapbuild13 (findings shotsparem: 2 of 33 makes in a 29-31 ms menu frame): where the make may land and what it costs there
constexpr double kSpareBudgetMs = 25.0;       // a menu frame with the make in it: its busy time + the make estimate stays under this
constexpr double kSpareOverMs = 28.0;         // a make frame this long or longer is counted (the yardstick's red line)
constexpr double kSpareInitEstMs = 12.0;      // the make's estimate at 3840x2160 before one was measured (scaled by pixels)
constexpr int kSpareEstN = IdleEstimate::kN;  // the estimate = the largest of the last 4 menu makes' effective costs (idleest: ageing rule)
constexpr int kSpareBusyN = 10;               // the busy time = the largest of the last 10 frames' (interval - cap wait)
constexpr uint64_t kSparePrepMenuFrames = 12; // a menu's zero block is prepared from this many frames into its freeze
constexpr uint64_t kSpareLoadMinFrames = 30;  // behind a loading screen: made from this many frames into it
constexpr size_t kSparePrefaultBytes = 2u << 20;  // the zero block's pages touched per frame (~512 first-touch faults)
constexpr uint64_t kSpareVramRoomBytes = 256ull << 20;  // behind a loading screen: free video memory needed besides the texture
// spareup (S-051, 2026-12-17): a menu make waits at most this many frames for its upload pool being made ahead (GpuPoolSpareUploadAhead)
constexpr uint64_t kSpareUploadWaitFrames = 60;
// spareup2 (S-051, 2026-12-17): the upload pool of the next menu make is requested behind the door's loading screen after its
// streaming started (StreamBehindDestinationUp: the fade gate armed, no travel or async loading left, the fade-in not begun), within
// kUpScreenWindowMs of that moment, and only once the new place's arrival is over by the samples (SpareUpScreenRule, review S1-1).
// spareup-S1 (VramWatch, 33 screens): the fade-in came 576-1692 ms after that moment; at exits the use
// then ROSE 2.1-3.4 GB (the new place's arrival, through to ~1 s after the fade-in; already +0.97 GB at +0.15 s), at interior entries
// it FELL 1.8-2.7 GB under the screen's highest (the old place going; one sample at +0.12 s already -2.16 GB). Before that moment exits
// sat 0.2-1.41 GB under their highest, interior entries 0-0.36 GB. So: a request needs the use not rising over the last 3 samples and
// the use + the pool at least 1.5 GB under the screen's highest (between the exits' 1.41 and the entries' 1.75); exits are refused and
// left to the in-menu path. After the request the use is sampled every frame until 1 s after the fade-in: back within the pool +
// 512 MB of the highest before the request -> the pool goes back (an arrival after all). Window 350 ms + our thread's 150 ms bound
// (gpu_pool_spare.cpp kUpScreenMakeMs) + the ~40 ms make end before the earliest fade-in seen (576 ms); a later or pending one is
// dropped at the fade-in, never made in play (review S2-1)
constexpr uint64_t kUpScreenWindowMs = 350;
constexpr uint64_t kUpScreenSampleFrames = 8;  // the screen's video memory sampled every 8 game-thread frames from its start, every
                                               // frame from the area's arrival to 1 s after the fade-in (17-60 ms frames there)
constexpr int kUpScreenFallN = 3;              // the last this many samples since the area was in not rising
constexpr uint64_t kUpScreenRiseTolBytes = 8ull << 20;      // ... by more than this (driver noise)
constexpr uint64_t kUpScreenFallBytes = 1536ull << 20;     // use + pool at least this far under the screen's highest
constexpr uint64_t kUpScreenGuardBytes = 512ull << 20;     // after the request: given back within the pool + this of that highest
constexpr uint64_t kUpScreenWatchAfterFadeMs = 1000;       // ... watched until this long after the fade-in
constexpr uint64_t kUpScreenWatchCapMs = 5000;             // ... and never longer than this after the request (spareup2 review3 S3-3:
                                                           // a transition never released keeps the area flag up; the per-frame
                                                           // sampling and the watch end here)
bool g_upSpareLive = false;  // game thread: GpuMenuShotSpare ran its frame this frame (its pool part of the rule is wanted)

std::atomic<int> g_spareKey{0};        // GpuMenuShotSpare, written by the monitor thread
std::atomic<uint8_t*> g_oaArray{nullptr};  // GUObjectArray (the fake one in the self-test); published (release) before the key is
// (mapbuild13fix, review S3-4: written by the monitor thread, read on the game thread with acquire)
std::atomic<bool> g_viewPinned{false}; // the handler's view layout checked (SetGpuMenuShotSpare; written before the key)
DWORD g_spareGt = 0;                   // the game thread (first frame hook)
struct SpareTex {
    void* obj = nullptr;
    int32_t index = 0, serial = 0;
    const void* cls = nullptr;
    int32_t w = 0, h = 0;
    uint8_t fmt = 0, gamma = 0;
    bool guessed = false;              // made for the back buffer's size before any backdrop call was seen (loading screens only)
};
SpareTex g_spare;                      // game thread
struct SpareWant {                     // the last backdrop handler call's view (taken over or not)
    int32_t w = 0, h = 0;
    uint8_t fmt = 0, gamma = 0;
    uint64_t frame = 0;
    bool known = false;
};
SpareWant g_want;                      // game thread
struct SpareRun {                      // the running menu freeze (named != 0, mode 0): since which frame, calm frames in a row
    bool active = false;
    uint64_t start = 0;
    int calm = 0;
    double ms = 0;                     // how long (a long frame counts as 50 ms)
};
SpareRun g_run;                        // game thread
uint64_t g_spareNextTry = 0;           // frame
int g_spareFails = 0;
bool g_spareDead = false;
bool g_lastGiven = false;              // the last takeover got the spare (read by GpuMenuShotTaken)
SpareRun g_loadRun;                    // game thread: the running loading screen (named 0, mode 1)
SpareRun g_upScreenRun;                // game thread (firstbuild2): the loading run the arrival rule follows, also with GpuMenuShotSpare off
uint64_t g_upScreenRunTicks = 0;       // game thread (review4 S3-7): Ticks() at that run's first frame
struct SparePrep {                     // game thread: the zero block of the coming make, its pages touched over several frames
    uint8_t* zero = nullptr;
    size_t bytes = 0, touched = 0;
};
SparePrep g_prep;
// spareup: the upload pool requested for this menu run's make (game thread)
uint64_t g_upRun = ~0ull;    // the menu run (its start frame) that requested
uint64_t g_upReqFrame = 0;
int g_upReq = -1;            // GpuPoolSpareUploadAhead's answer (-1 = not asked in this run)
volatile uint8_t g_prepSink = 0;
IdleEstimate g_spareEst;                // game thread: the last menu makes' effective costs (ms; 0 = none yet), idle_estimate.h
uint64_t g_spareBlockRun = ~0ull;      // game thread: the menu run (its start frame) already counted as refused by the estimate alone
double g_spareBusy[kSpareBusyN] = {};  // game thread: the last frames' busy times (ms)
int g_spareBusyAt = 0;
bool g_noGuess = false;                // a guessed size did not match the backdrop: no more guesses this session
struct SpareLastMake {                 // the make of the frame before (its frame's length is known one frame later)
    bool pending = false, loading = false;
    uint64_t frame = 0;
    double ms = 0, busy = 0, est = 0;
    bool probe = false;                // made after a set-aside (idle_estimate.h)
    IdleCause c0, c1;                  // around the make (the slow-make log)
};
SpareLastMake g_lastMake;
uint64_t g_vramFrame = 0;              // the last free video memory check (behind loading screens), every 30 frames
bool g_vramOk = false;
std::atomic<uint64_t> s_spareOver{0}, s_spareLoadMade{0}, s_spareMenuMade{0};
std::atomic<uint64_t> s_spareMade{0}, s_spareGiven{0}, s_spareLetGo{0}, s_spareMakeTicks{0}, s_spareNotZero{0}, s_spareNone{0};

OaItem* OaItemAt(int32_t index)
{
    const uint8_t* const oa = g_oaArray.load(std::memory_order_acquire);
    if (!oa || index < 0) return nullptr;
    int32_t num;
    memcpy(&num, oa + kOaNum, 4);
    if (index >= num) return nullptr;
    OaItem** chunks;
    memcpy(&chunks, oa + kOaChunks, 8);
    if (!chunks || !chunks[index >> 16]) return nullptr;
    return chunks[index >> 16] + (index & 0xFFFF);
}
const void* ObjClass(const void* obj) { return *reinterpret_cast<const void* const*>(static_cast<const uint8_t*>(obj) + kObjClass); }

// Is the item still our object (pointer, serial number [0 = none was assigned yet: any], class), rooted by us, and not garbage?
bool SpareLive(const SpareTex& s)
{
    const OaItem* const it = OaItemAt(s.index);
    return s.obj && it && it->object == s.obj && (s.serial == 0 || it->serialNumber == s.serial) && ObjClass(s.obj) == s.cls &&
           (it->flags & kOaRootSet) && !(it->flags & kOaBad);
}
// Takes our root off, only where the item still holds the same object.
void SpareUnroot(const SpareTex& s)
{
    OaItem* const it = OaItemAt(s.index);
    if (s.obj && it && it->object == s.obj && (s.serial == 0 || it->serialNumber == s.serial) && ObjClass(s.obj) == s.cls)
        _InterlockedAnd(reinterpret_cast<volatile long*>(&it->flags), ~kOaRootSet);
}
// Roots a fresh object (UObjectBase::AddToRoot: the RootSet bit of its FUObjectItem, set with an interlocked OR). Not an object
// that is garbage / loading, rooted by someone already, or in a cluster (a new transient texture is none of these).
bool SpareRoot(SpareTex& s, void* obj)
{
    if (!obj) return false;
    int32_t index;
    memcpy(&index, static_cast<uint8_t*>(obj) + kObjIndex, 4);
    OaItem* const it = OaItemAt(index);
    if (!it || it->object != obj) return false;
    if ((it->flags & (kOaBad | kOaRootSet)) || it->clusterRootIndex != 0) return false;
    _InterlockedOr(reinterpret_cast<volatile long*>(&it->flags), kOaRootSet);
    s.obj = obj;
    s.index = index;
    s.serial = it->serialNumber;
    s.cls = ObjClass(obj);
    return true;
}

// Pure rules (self-tested). nullptr = go.
struct SpareMakeView {
    bool keyOn = false, installed = false, viewPinned = false;
    int mode = 0;
    bool dead = false, haveSpare = false, wantKnown = false, svcIdle = false, jobsIdle = false, inMenu = false;
    uint64_t frame = 0, wantFrame = 0, nextTry = 0, runStart = 0;
    int calm = 0;
    int32_t w = 0, h = 0;
    // mapbuild13: behind a loading screen; the size only guessed from the back buffer; the zero block ready; the predicted
    // menu frame (busy + make estimate); free video memory behind the loading screen
    bool inLoading = false, guessed = false, prepReady = true, vramOk = true;
    uint64_t loadStart = 0;
    double runMs = 0;        // how long the menu's freeze has been up
    double predictedMs = 0;
    // mapbuild13fix (review S2-2): this frame's own game-thread time so far plus the estimate (-1 = not known)
    double nowPredictedMs = -1;
    // idleest (review S2-1): busy time + the make set aside (IdleEstimate::lastAside) reaches the 28 ms red line
    bool redRisk = false;
    // spareup: the make's upload pool is being made ahead on OPF-PoolAhead (bounded wait: kSpareUploadWaitFrames)
    bool uploadWait = false;
};
// The menu freeze's run: starts at the first frame the freeze is up, ends with it; counts the frames in a row that were calm.
void SpareRunStep(SpareRun& r, bool inMenu, uint64_t frame, double intervalMs)
{
    if (!inMenu) {
        r = SpareRun{};
        return;
    }
    if (!r.active) {
        r.active = true;
        r.start = frame;
        r.calm = 0;
        r.ms = 0;
    } else {
        r.ms += std::min(intervalMs, 50.0);
    }
    r.calm = intervalMs <= kSpareCalmMs ? r.calm + 1 : 0;
}
// spareup2: may the menu spare's upload pool (poolBytes) be made behind this loading screen now? nullptr = yes. used / budget = the
// game's video memory now (DXGI local); screenMax = the highest sample since this screen began; settled = the last kUpScreenFallN
// samples since the area was in did not rise (review S1-1). (a) the new place's arrival is over: settled, and use + the pool at least
// kUpScreenFallBytes under the screen's highest (an interior entry: the old place has gone; an exit's arrival is still to come, see
// above). (b) the pool + 256 MB stay free under the budget (the spare's own behind-the-screen room rule, kSpareVramRoomBytes).
// LoadPeakKeepsBack / LoadPeakDrain's "near" (2560 MB) does not refuse it: that is the very screen that took the game's own pool;
// (a) keeps the pool off the arrival peak, and the watch after the request gives it back if the use climbs again (findings loadpeak:
// the harm is crossing the budget at the arrival peak).
const char* SpareUpScreenRule(uint64_t used, uint64_t budget, uint64_t screenMax, uint64_t poolBytes, bool settled)
{
    if (!used || !budget) return "the video memory figures are not known";
    if (!settled) return "the use is still rising or not sampled 3 times yet (the new place's arrival may not be over)";
    if (used + poolBytes + kUpScreenFallBytes > screenMax)
        return "use + the pool not 1.5 GB under this screen's highest (the new place's arrival may still come: an exit)";
    if (budget < used + poolBytes + kSpareVramRoomBytes) return "too close to the video memory budget (less than the pool + 256 MB free)";
    return nullptr;
}
struct UpScreenState {
    uint64_t loadStart = ~0ull;  // the loading run this screen began with
    uint64_t maxUsed = 0;        // the highest sample of this screen before our request
    uint64_t lastSample = 0;     // frame
    uint64_t lastUsed = 0, lastBudget = 0;  // the newest sample
    double upAtMs = -1;          // the first frame the area was in (ms clock; -1 = not yet)
    double fadeAtMs = -1;        // the first frame after it that the area was no longer in (the fade-in began)
    uint64_t prev[kUpScreenFallN] = {};  // the newest samples since the area was in (prev[0] newest)
    int nPrev = 0;
    uint64_t minSinceUp = ~0ull;
    uint64_t pool = 0;           // the requested pool's bytes
    uint64_t maxAfter = 0;       // the highest sample since the request (the watch)
    int phase = 0;               // 0 waiting / trying, 1 requested (watching), 2 done
    const char* lastWhy = nullptr;
    double reqAtMs = -1;         // when the request was made (spareup2 review3 S3-3: the watch ends 5 s after it at the latest)
    bool spareAsked = false;     // firstbuild2: the spare's upload pool was requested at this screen's request
    bool bufGranted = false;     // ... GpuMenuShotBuffersAhead's pair was allowed in the same check
};
UpScreenState g_ups;           // game thread
// One frame of a running loading screen's upload-pool decision (pure: the self-test drives it). Inputs: the loading run (~0 none)
// and whether this frame is a loading frame, the area in (up), a sample this frame (used / budget; 0 = none), the pool's bytes (0 = no
// size known), the loading state tracked. Actions: what the caller does.
enum UpScreenAct { kUsNone, kUsNewScreen, kUsRequest, kUsRefused, kUsBack, kUsFade, kUsEnd };
struct UpScreenIn {
    double nowMs = 0;
    uint64_t loadStart = ~0ull;
    bool inLoading = false, up = false, tracked = true;
    uint64_t used = 0, budget = 0, pool = 0;
};
bool UpScreenWantsSample(const UpScreenState& s, uint64_t frame, bool up)
{
    if (s.loadStart == ~0ull || s.phase == 2) return false;
    return up || s.phase == 1 || s.lastSample == 0 || frame >= s.lastSample + kUpScreenSampleFrames;
}
UpScreenAct UpScreenStep(UpScreenState& s, const UpScreenIn& in, const char** why)
{
    *why = nullptr;
    if (in.inLoading && in.loadStart != s.loadStart) {  // a new loading screen
        s = UpScreenState{};
        s.loadStart = in.loadStart;
        if (in.used && in.used > s.maxUsed) s.maxUsed = in.used;
        return kUsNewScreen;
    }
    if (s.loadStart == ~0ull || s.phase == 2) return kUsNone;
    if (in.used) {
        s.lastUsed = in.used;
        s.lastBudget = in.budget;
        if (s.phase == 0 && in.used > s.maxUsed) s.maxUsed = in.used;
    }
    if (s.upAtMs < 0) {
        if (!in.up) return kUsNone;  // still loading (or a screen without StreamBehindLoadingScreen: nothing)
        s.upAtMs = in.nowMs;
    }
    if (!in.up && s.fadeAtMs < 0) {  // the fade-in began
        s.fadeAtMs = in.nowMs;
        if (s.phase == 0) {
            s.phase = 2;
            *why = s.lastWhy ? s.lastWhy : "the fade-in began";
            return kUsRefused;
        }
        return kUsFade;
    }
    if (s.phase == 1) {  // review S1-1: watched until 1 s after the fade-in
        if (s.reqAtMs >= 0 && in.nowMs > s.reqAtMs + static_cast<double>(kUpScreenWatchCapMs)) {  // review3 S3-3: never longer
            s.phase = 2;
            return kUsEnd;
        }
        if (in.used > s.maxAfter) s.maxAfter = in.used;
        if (in.used && in.used + s.pool + kUpScreenGuardBytes >= s.maxUsed) {
            s.phase = 2;
            return kUsBack;
        }
        if (s.fadeAtMs >= 0 && in.nowMs > s.fadeAtMs + static_cast<double>(kUpScreenWatchAfterFadeMs)) {
            s.phase = 2;
            return kUsEnd;
        }
        return kUsNone;
    }
    if (in.used) {
        for (int k = kUpScreenFallN - 1; k > 0; --k) s.prev[k] = s.prev[k - 1];
        s.prev[0] = in.used;
        if (s.nPrev < kUpScreenFallN) ++s.nPrev;
        if (in.used < s.minSinceUp) s.minSinceUp = in.used;
    }
    bool settled = s.nPrev >= kUpScreenFallN && s.prev[0] <= s.minSinceUp + kUpScreenRiseTolBytes;
    for (int k = 0; settled && k + 1 < kUpScreenFallN; ++k)
        if (s.prev[k] > s.prev[k + 1] + kUpScreenRiseTolBytes) settled = false;
    const char* w = nullptr;
    if (!in.pool) w = "no menu picture size known yet";
    else if (!in.tracked) w = "the loading state is not tracked (its next-screen bound needs it)";
    else w = SpareUpScreenRule(s.lastUsed, s.lastBudget, s.maxUsed, in.pool, settled);
    const bool over = in.nowMs - s.upAtMs > static_cast<double>(kUpScreenWindowMs);
    if (over || w) {
        if (w) s.lastWhy = w;
        if (!over) return kUsNone;  // try again next frame (review S2-1: never after the window)
        s.phase = 2;
        *why = w ? w : "the window after the area was in passed";
        return kUsRefused;
    }
    return kUsRequest;
}
constexpr const char* kSpareNoRoom = "no room in this frame (busy time + the make's estimate over the budget)";
constexpr const char* kSpareRedRisk = "a repeat of the slow make set aside would make a red frame (busy time + it 28 ms or more)";
const char* SpareMakeRule(const SpareMakeView& v)
{
    if (!v.keyOn) return "key off";
    if (!v.installed || !v.viewPinned) return "not available";
    if (v.mode != 1 && v.mode != 3) return "GpuMenuShot is not taking menu screenshots over";
    if (v.dead) return "given up for the session";
    if (v.haveSpare) return "a spare is held";
    if (!v.wantKnown || v.w < 16 || v.h < 16 || v.w > kSpareMaxSide || v.h > kSpareMaxSide) return "no usable size seen";
    if (!v.svcIdle || !v.jobsIdle) return "a screenshot of ours is in flight";
    if (v.frame < v.nextTry) return "waiting after a failure";
    if (v.inLoading) {  // mapbuild13: behind a loading screen (not play): no frame budget, but room in video memory
        if (v.frame < v.loadStart + kSpareLoadMinFrames) return "the loading screen is too young";
        if (!v.vramOk) return "not enough free video memory behind this loading screen";
        if (!v.prepReady) return "the zero block is still being prepared";
        return nullptr;
    }
    if (v.guessed) return "the size is only a guess (made behind a loading screen only)";
    if (v.frame < v.wantFrame + kSpareMinFrames) return "too soon after the last backdrop handler call";
    if (!v.inMenu) return "not in a menu or behind a loading screen";
    if (v.frame < v.runStart + kSpareMinRunFrames || v.runMs < kSpareMinRunMs) return "the menu's freeze is too young";
    if (v.wantFrame < v.runStart) return "no backdrop was made in this menu (a container, a dialogue, a book)";
    if (v.calm < kSpareCalmFrames) return "the last frames were not calm";
    if (v.predictedMs > kSpareBudgetMs) return kSpareNoRoom;
    if (v.nowPredictedMs > kSpareBudgetMs) return "no room left in this frame (its time so far + the make's estimate over the budget)";
    if (v.redRisk) return kSpareRedRisk;
    if (!v.vramOk) return "not enough free video memory";  // mapbuild13fix (review S2-1): the spare stays resident through play
    if (!v.prepReady) return "the zero block is still being prepared";
    if (v.uploadWait) return "its upload pool is being made ahead";
    return nullptr;
}
struct SpareGiveView {
    bool keyOn = false, active = false, room = false, haveSpare = false, live = false, shape = false, zero = false;
};
const char* SpareGiveRule(const SpareGiveView& v)
{
    if (!v.keyOn) return "key off";
    if (!v.active) return "not inside a takeover";
    if (!v.room) return "the job already holds 4 textures";
    if (!v.haveSpare) return "no spare ready";
    if (!v.live) return "the spare is no longer ours";
    if (!v.shape) return "another size or format than the spare";
    if (!v.zero) return "the placeholder is not zeros";
    return nullptr;
}
// 66 spots of 64 bytes (the first, the last, 64 spread over the block): all zero? The placeholder is the ImageResize wrapper's
// destination block, never written (see the zero note above): zeros from fresh OS pages at 4K, possibly old bytes below 16 MB. The
// sample decides at each hand-out (a block that fails it is refused; a block that passes by luck gets true zeros).
bool SampleZero(const void* data, size_t bytes)
{
    if (!data || bytes < 128) return false;
    const uint8_t* const p = static_cast<const uint8_t*>(data);
    auto zero64 = [&](size_t off) {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(p + off);
        uint64_t acc = 0;
        for (int i = 0; i < 8; ++i) acc |= q[i];
        return acc == 0;
    };
    if (!zero64(0) || !zero64((bytes - 64) & ~size_t{63})) return false;
    const size_t step = (bytes / 64) & ~size_t{63};
    for (size_t i = 1; i < 64 && step; ++i)
        if (!zero64(i * step)) return false;
    return true;
}

// Game thread: let the spare go (the root off; the garbage collector has it from here as it has the game's own).
void SpareRelease(const char* why)
{
    if (!g_spare.obj) return;
    SpareUnroot(g_spare);
    g_spare = {};
    s_spareLetGo.fetch_add(1, std::memory_order_relaxed);
    Log("[gpushot] spare placeholder texture let go: %s", why);
}

// Game thread: every backdrop handler call (taken over or not) tells the size to keep a spare for.
void SpareNoteWant(const ImageViewPod* v)
{
    if (!v || g_spareGt == 0 || GetCurrentThreadId() != g_spareGt) return;
    g_want.w = v->sizeX;
    g_want.h = v->sizeY;
    g_want.fmt = v->format;
    g_want.gamma = v->gamma;
    g_want.frame = s_gtFrames.load(std::memory_order_relaxed);
    g_want.known = v->numSlices == 1 && v->format == kRawBgra8 && v->gamma == kGammaSrgb;
}

// Game thread, inside a takeover's placeholder call: the spare, or nullptr (the game's call runs).
void* SpareTake(const ImageViewPod* v, int textureCount)
{
    SpareGiveView gv;
    gv.keyOn = g_spareKey.load(std::memory_order_relaxed) != 0 && g_oaArray.load(std::memory_order_acquire) != nullptr;
    gv.active = true;
    gv.room = textureCount < 4;
    gv.haveSpare = g_spare.obj != nullptr;
    if (gv.haveSpare) {
        gv.live = SpareLive(g_spare);
        gv.shape = v && v->rawData && v->numSlices == 1 && v->sizeX == g_spare.w && v->sizeY == g_spare.h && v->format == g_spare.fmt &&
                   v->gamma == g_spare.gamma;
        gv.zero = gv.shape && SampleZero(v->rawData, static_cast<size_t>(g_spare.w) * static_cast<size_t>(g_spare.h) * 4);
    }
    if (const char* why = SpareGiveRule(gv)) {
        if (!gv.haveSpare) s_spareNone.fetch_add(1, std::memory_order_relaxed);
        else if (gv.keyOn && gv.room && (!gv.live || !gv.shape)) {  // stale: made again in a calm frame
            if (!gv.shape && g_spare.guessed && !g_noGuess) {
                g_noGuess = true;  // the backdrop is not the back buffer's size: no more guesses this session
                Log("[gpushot] spare placeholder texture: the back buffer's size (%dx%d) was not the backdrop's; made for the backdrop's "
                    "size from now on", g_spare.w, g_spare.h);
            }
            SpareRelease(why);
        }
        else if (gv.keyOn && gv.room && !gv.zero) s_spareNotZero.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    void* const tex = g_spare.obj;
    SpareUnroot(g_spare);  // from here the texture lives as the game's own
    g_spare = {};
    s_spareGiven.fetch_add(1, std::memory_order_relaxed);
    g_lastGiven = true;
    return tex;
}

// mapbuild13: the zero block of the coming make. Its pages are touched over several frames (a read of each page: fresh pages
// read as zeros, the bytes do not change), so the make's own frame no longer pays their first-touch faults (a third of the make's
// faults; findings shotsparem: the make's copies were 4-5 + 3-4 ms, up to 9.6 / 13.9 ms). Freed at the make, or when the menu or
// loading screen ends without one (never held in play). Returns 1 ready, 0 not yet, -1 no memory.
void PrepFree()
{
    if (g_prep.zero) VirtualFree(g_prep.zero, 0, MEM_RELEASE);
    g_prep = {};
}
int PrepStep(size_t bytes, bool mayTouch)
{
    if (g_prep.zero && g_prep.bytes != bytes) PrepFree();
    if (!g_prep.zero) {
        g_prep.zero = static_cast<uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_prep.zero) return -1;
        g_prep.bytes = bytes;
        g_prep.touched = 0;
    }
    if (g_prep.touched >= bytes) return 1;
    if (mayTouch) {
        const size_t end = bytes - g_prep.touched > kSparePrefaultBytes ? g_prep.touched + kSparePrefaultBytes : bytes;
        uint8_t acc = 0;
        for (size_t o = g_prep.touched; o < end; o += 4096) acc |= reinterpret_cast<volatile const uint8_t*>(g_prep.zero)[o];
        g_prepSink = g_prepSink | acc;
        g_prep.touched = end;
    }
    return 0;  // the frame that touched pages makes nothing (one piece of work per frame)
}
// The make's estimate (ms) for a w x h spare: the largest of the last menu makes' effective costs, or the start value scaled by pixels.
double SpareStartEstMs(int32_t w, int32_t h)
{
    const double scaled = kSpareInitEstMs * (static_cast<double>(w) * static_cast<double>(h)) / (3840.0 * 2160.0);
    return scaled > 2.0 ? scaled : 2.0;
}
double SpareEstMs(int32_t w, int32_t h)
{
    const double e = g_spareEst.Max();
    return e > 0 ? e : SpareStartEstMs(w, h);
}
double SpareBusyMs()
{
    double b = 0;
    for (double x : g_spareBusy) b = x > b ? x : b;
    return b;
}

void SpareFail(uint64_t frame, const char* why)
{
    g_spareNextTry = frame + kSpareRetryFrames;
    if (++g_spareFails >= kSpareMaxFails) {
        g_spareDead = true;
        Log("[gpushot] spare placeholder texture: %d failures in a row (%s): not made again this session", g_spareFails, why);
    } else {
        Log("[gpushot] spare placeholder texture not made (%s): next try after %llu frames", why, static_cast<unsigned long long>(kSpareRetryFrames));
    }
}

// Game thread, a calm frame of an open menu with room for it, or behind a loading screen: the same call the handler makes, on
// the prepared block of zero pages (VirtualAlloc: zeros; only read since).
void SpareMake(uint64_t frame, const SpareMakeView& mv, int32_t w, int32_t h, uint8_t fmt, uint8_t gamma, bool guessed, double busy, double est)
{
    void* tex = nullptr;
    double ms = 0;
    IdleCause c0, c1;
    {
        ImageViewPod v{};
        v.sizeX = w;
        v.sizeY = h;
        v.numSlices = 1;
        v.format = fmt;
        v.gamma = gamma;
        v.rawData = g_prep.zero;
        c0 = IdleCauseNow();
        const uint64_t t0 = Ticks();
        tex = reinterpret_cast<CreateTexFn>(g_sites.createTex)(&v);  // the target itself: not through CreateTexHook
        const uint64_t dt = Ticks() - t0;
        c1 = IdleCauseNow();
        ms = Ms(dt);
        s_spareMakeTicks.fetch_add(dt, std::memory_order_relaxed);
    }
    PrepFree();
    SpareTex s;
    if (tex && SpareRoot(s, tex)) {
        s.w = w;
        s.h = h;
        s.fmt = fmt;
        s.gamma = gamma;
        s.guessed = guessed;
        g_spare = s;
        g_spareFails = 0;
        g_lastMake = SpareLastMake{true, mv.inLoading, frame, ms, busy, est, g_spareEst.asideSinceBuild > 0, c0, c1};
        (mv.inLoading ? s_spareLoadMade : s_spareMenuMade).fetch_add(1, std::memory_order_relaxed);
        const uint64_t n = s_spareMade.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 4 || n % 50 == 0) {
            if (mv.inLoading)
                Log("[gpushot] spare placeholder texture %dx%d made ahead behind a loading screen (%.2f ms; #%llu)%s: frame %llu = %llu "
                    "after the loading screen began; rooted, handed out at the next takeover", w, h, ms, static_cast<unsigned long long>(n),
                    guessed ? " for the back buffer's size" : "", static_cast<unsigned long long>(frame),
                    static_cast<unsigned long long>(frame - mv.loadStart));
            else
                Log("[gpushot] spare placeholder texture %dx%d made ahead in a menu frame (%.2f ms; #%llu): frame %llu = %llu after the "
                    "menu's freeze began, %llu after the last backdrop call, %d calm frames in a row, busy %.1f + estimate %.1f ms; rooted, "
                    "handed out at the next takeover", w, h, ms, static_cast<unsigned long long>(n), static_cast<unsigned long long>(frame),
                    static_cast<unsigned long long>(frame - mv.runStart), static_cast<unsigned long long>(frame - mv.wantFrame), mv.calm, busy, est);
        }
        return;
    }
    // Not kept (no texture, the object not rootable): whatever was made is garbage for the collector.
    SpareFail(frame, !tex ? "no texture" : "the texture could not be rooted");
}

// Game thread, the frame after a make: that frame's length (the interval that ended now holds the make). A menu make's effective
// cost (the frame minus the busy time it was predicted from, at least the make itself) feeds the estimate; a menu frame of 28 ms or
// more is counted and logged.
void SpareAfterMake(uint64_t frame, double intervalMs)
{
    if (!g_lastMake.pending) return;
    if (frame != g_lastMake.frame + 1) {  // a frame was missed: no reading
        g_lastMake.pending = false;
        return;
    }
    const SpareLastMake m = g_lastMake;
    g_lastMake.pending = false;
    if (m.loading) {
        if (s_spareLoadMade.load(std::memory_order_relaxed) <= 4)
            Log("[gpushot] spare make frame behind the loading screen: %.1f ms (make %.2f ms)", intervalMs, m.ms);
        return;
    }
    // the make frame's busy time (its interval minus the cap wait that ended it; mapbuild13fix, review S3-1) above the busy
    // time it was predicted with = the make's effective cost
    const double sleepMs = static_cast<double>(NpcPacingLastSleepUs()) / 1000.0;
    double eff = (intervalMs > sleepMs ? intervalMs - sleepMs : 0.0) - m.busy;
    if (eff < m.ms) eff = m.ms;
    const bool slow = m.busy + eff > kSpareBudgetMs;  // this cost alone would refuse the next try (admission)
    const bool over = intervalMs >= kSpareOverMs;     // the make's frame was red (back-off and guard)
    const bool grew = g_spareEst.Add(eff, slow, over);
    if (over) s_spareOver.fetch_add(1, std::memory_order_relaxed);
    if (over || s_spareMenuMade.load(std::memory_order_relaxed) <= 4)
        Log("[gpushot] spare make frame in the menu: %.1f ms%s (make %.2f ms, predicted %.1f = busy %.1f + estimate %.1f; next estimate %.1f)",
            intervalMs, over ? " (28 ms or more)" : "", m.ms, m.busy + m.est, m.busy, m.est, SpareEstMs(1, 1));
    if (slow && IdleEstimate::LogDue(g_spareEst.slowBuilds)) {  // idleest: what the slow make's frame was doing (capped)
        char why[200];
        IdleCauseText(m.c0, m.c1, m.ms, why, sizeof why);
        Log("[gpushot] slow spare make in the menu: effective %.1f ms (make itself %.2f; frame %.1f, busy before %.1f)%s, menu make #%llu: "
            "during the make %s; next estimate %.1f ms, set aside after %d refused menus%s", eff, m.ms, intervalMs, m.busy,
            m.probe ? " [probe after a set-aside]" : "", static_cast<unsigned long long>(s_spareMenuMade.load(std::memory_order_relaxed)),
            why, SpareEstMs(1, 1), g_spareEst.gap, grew ? " (gap doubled)" : "");
    }
}

// spareup2, game thread, every frame of a running GpuMenuShotSpare: behind a loading screen, sample its video memory; once the new
// place's area is in (StreamBehindDestinationUp), request the next menu make's upload pool if UpScreenStep allows (one line per screen)
// The upload's bytes of a w x h BGRA8 picture: rows padded to 256 bytes (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT; review S3-5: 3440x1440
// is 92 KB more than w * h * 4)
uint64_t UpScreenUploadBytes(uint64_t w, uint64_t h) { return ((w * 4 + 255) & ~255ull) * h; }
uint64_t UpScreenPoolBytes(uint64_t bytes)
{
    uint64_t p = 8ull << 20;  // the upload big-block allocator's default pool; above it the next power of two (UE 5.3 CreateNewPool)
    while (p < bytes && p < (64ull << 20)) p <<= 1;
    return p;
}
bool UpScreenVram(uint64_t* used, uint64_t* budget)
{
    *used = *budget = 0;
    IDXGIAdapter3* const ad = GameAdapter();
    DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
    if (!ad || FAILED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi))) return false;
    *used = mi.CurrentUsage;
    *budget = mi.Budget;
    return true;
}
// Game thread, every frame while GpuMenuShotSpare runs or GpuMenuShotBuffersAhead is on (UpScreenTick): the arrival rule for both
// behind-the-screen makes, one check for the spare's upload pool and the takeover's pair together (firstbuild2, review3 S2).
void SpareUpScreenFrame(uint64_t frame, bool inLoading)
{
    const bool up = StreamBehindDestinationUp();
    UpScreenIn in;
    in.nowMs = Ms(Ticks());
    in.loadStart = g_upScreenRun.active ? g_upScreenRun.start : ~0ull;
    in.inLoading = inLoading;
    in.up = up;
    in.tracked = LoadingScreenNow() >= 0;
    const bool newScreen = inLoading && in.loadStart != g_ups.loadStart;
    if (newScreen || UpScreenWantsSample(g_ups, frame, up)) {
        g_ups.lastSample = frame;
        if (!UpScreenVram(&in.used, &in.budget)) in.used = in.budget = 0;
    }
    uint64_t bytes = 0;
    if (!g_upSpareLive) bytes = 0;  // GpuMenuShotSpare not running: its pool is no part of the rule
    else if (g_want.known) bytes = UpScreenUploadBytes(static_cast<uint64_t>(g_want.w), static_cast<uint64_t>(g_want.h));
    else if (!g_noGuess && g_bbFormat.load(std::memory_order_relaxed) >= 0)
        bytes = UpScreenUploadBytes(static_cast<uint64_t>(g_bbW.load(std::memory_order_relaxed)), static_cast<uint64_t>(g_bbH.load(std::memory_order_relaxed)));
    const uint64_t spPool = bytes ? UpScreenPoolBytes(bytes) : 0;
    const uint64_t bufBytes = !g_bufGo && !g_bufAheadMade ? g_upBufWant : 0;  // GpuMenuShotBuffersAhead's pair, when it waits for the rule
    in.pool = spPool + bufBytes;  // ONE check for both makes on this screen (review3 S2)
    const char* why = nullptr;
    const double sinceUp = g_ups.upAtMs >= 0 ? in.nowMs - g_ups.upAtMs : 0.0;
    const UpScreenAct act = UpScreenStep(g_ups, in, &why);
    if (newScreen) g_ups.lastSample = frame;
    if (act == kUsNewScreen || act == kUsRefused) g_bufGo = false, g_upBufWant = 0;
    const auto mb = [](uint64_t b) { return static_cast<unsigned long long>(b >> 20); };
    switch (act) {
    case kUsNewScreen:
        GpuPoolSpareUploadScreenBegan();  // review S2-2: a screen pool of an earlier screen is looked at now
        break;
    case kUsRefused:
        Log("[gpushot] %s behind this loading screen: not requested, %s (%.0f ms after the area was in; video memory "
            "%llu MB, this screen's highest %llu MB, budget %llu MB, pool %llu MB, takeover pair %llu MB)",
            spPool && bufBytes ? "spare's upload pool and the takeover's pair" : bufBytes ? "the takeover's pair (GpuMenuShotBuffersAhead)" : "spare's upload pool",
            why, sinceUp, mb(g_ups.lastUsed), mb(g_ups.maxUsed), mb(g_ups.lastBudget), mb(spPool), mb(bufBytes));
        break;
    case kUsRequest: {
        static const char* const kAns[] = {"requested (made on OPF-PoolAhead now, held for the next menu make)", "one of ours already held",
                                           "no game call of that pool size seen yet", "off (switch, GpuPoolSpareAhead, MemoryRelief)",
                                           "not needed: the game holds a pool of that size (none given back since it made one)",
                                           "UploadMemoryKeep does not keep pools for the session"};
        const int r = spPool ? GpuPoolSpareUploadBehindScreen(bytes) : -2;
        if ((r == 1 || r == 4) && !bufBytes) {  // review S3-3: ours of an earlier screen not yet gone, or the hand-back still to come: try again
            g_ups.lastWhy = kAns[r];
            break;
        }
        g_ups.spareAsked = r == 0;
        if (bufBytes) g_ups.bufGranted = true, g_bufGo = true;  // the pair: made at BuffersAheadStep's next call, still behind the screen
        if (g_ups.spareAsked || g_ups.bufGranted) {
            g_ups.phase = 1;
            g_ups.pool = (g_ups.spareAsked ? spPool : 0) + (g_ups.bufGranted ? bufBytes : 0);
            g_ups.reqAtMs = in.nowMs;
        } else g_ups.phase = 2;
        Log("[gpushot] behind this loading screen, %.0f ms after the area was in: spare's upload pool %s; takeover pair %s (video memory "
            "%llu MB, this screen's highest %llu MB, lowest since the area was in %llu MB, budget %llu MB, pool %llu MB, pair %llu MB: one check)",
            sinceUp, r >= 0 && r < 6 ? kAns[r] : "not wanted", bufBytes ? "allowed (GpuMenuShotBuffersAhead)" : "not wanted", mb(g_ups.lastUsed),
            mb(g_ups.maxUsed), mb(g_ups.minSinceUp), mb(g_ups.lastBudget), mb(spPool), mb(bufBytes));
        break;
    }
    case kUsFade: {  // review S2-1: a pending request is dropped now; the make's time against the fade-in
        bool spareDone = true;
        if (g_ups.spareAsked) {
            double before = -1;
            const int s = GpuPoolSpareUploadScreenFade(&before);
            static const char* const kFade[] = {"none of ours held (given back or taken)", "still pending: dropped, never made",
                                                "still being made: it ends after the fade-in", "made"};
            Log("[gpushot] spare's upload pool behind this loading screen at the fade-in (%.0f ms after the area was in): %s; made %.0f ms "
                "before the fade-in began", sinceUp, kFade[s & 3], before);
            spareDone = s == 0 || s == 1;
        }
        if (g_bufGo && !g_bufAheadMade) {  // the pair allowed but not made yet: dropped, never made in the fade-in
            g_bufGo = false, g_upBufWant = 0;
            Log("[gpushot] GpuMenuShotBuffersAhead: the pair allowed behind this loading screen was not made before the fade-in: dropped");
        }
        if (spareDone && !(g_ups.bufGranted && g_bufAheadMade)) g_ups.phase = 2;
        break;
    }
    case kUsBack:
        if (g_ups.spareAsked) GpuPoolSpareUploadScreenBack();
        if (g_ups.bufGranted) {
            g_bufGo = false, g_upBufWant = 0;
            if (g_bufAheadMade) BufAheadGiveBack("the video memory use climbed back toward this loading screen's highest");
        }
        Log("[gpushot] behind this loading screen: %s given back, the video memory use climbed back toward this screen's "
            "highest (%llu MB now, highest before the request %llu MB, pool %llu MB; %s the fade-in)",
            g_ups.spareAsked && g_ups.bufGranted ? "spare's upload pool and the takeover's pair" : g_ups.bufGranted ? "the takeover's pair" : "spare's upload pool",
            mb(g_ups.lastUsed), mb(g_ups.maxUsed), mb(g_ups.pool), g_ups.fadeAtMs >= 0 ? "after" : "before");
        break;
    case kUsEnd:
        Log("[gpushot] spare's upload pool behind this loading screen: the watch ended 1 s after the fade-in, kept (highest since the "
            "request %llu MB, highest before it %llu MB, pool %llu MB)", mb(g_ups.maxAfter), mb(g_ups.maxUsed), mb(g_ups.pool));
        break;
    default:
        break;
    }
}

// Game thread, every frame after SpareFrame (firstbuild2): the arrival rule's screen, followed while GpuMenuShotSpare runs or
// GpuMenuShotBuffersAhead is on or its pair is watched; its own loading run, so that it works with either key alone.
void UpScreenTick()
{
    if (!g_upSpareLive && !g_bufAheadKey.load(std::memory_order_relaxed) && !g_bufAheadMade && !g_bufGo) {
        g_upScreenRun = SpareRun{};
        return;
    }
    const uint64_t frame = s_gtFrames.load(std::memory_order_relaxed);
    int32_t named = 0, fmode = 0;
    const bool inLoading = ReadMenuFreeze(&named, &fmode) && named == 0 && fmode == 1;
    const bool was = g_upScreenRun.active;
    SpareRunStep(g_upScreenRun, inLoading, frame, 0.0);
    if (g_upScreenRun.active && !was) g_upScreenRunTicks = Ticks();
    SpareUpScreenFrame(frame, inLoading);
}
// Game thread, every frame (GpuMenuShotGameThreadFrame): the spare is let go when it is switched off, made when a calm frame comes.
void SpareFrame(uint64_t intervalTicks)
{
    g_upSpareLive = false;
    if (!g_spareGt) g_spareGt = GetCurrentThreadId();
    const uint64_t frame = s_gtFrames.load(std::memory_order_relaxed);
    const double intervalMs = Ms(intervalTicks);
    SpareAfterMake(frame, intervalMs);
    SpareMakeView v;
    v.keyOn = g_spareKey.load(std::memory_order_relaxed) != 0 && g_oaArray.load(std::memory_order_acquire) != nullptr;
    v.installed = g_installed;
    v.viewPinned = g_viewPinned;
    v.mode = GpuMenuShotMode();
    if (g_spare.obj && (!v.keyOn || (v.mode != 1 && v.mode != 3))) {
        SpareRelease(!v.keyOn ? "GpuMenuShotSpare switched off" : "GpuMenuShot no longer takes the screenshots over");
        PrepFree();
        return;
    }
    if (g_spare.obj && (frame & 127) == 0 && !SpareLive(g_spare)) SpareRelease("the object is no longer ours");  // the garbage collector or someone else
    v.dead = g_spareDead;
    v.haveSpare = g_spare.obj != nullptr;
    if (!v.keyOn || !v.installed || v.dead || (v.mode != 1 && v.mode != 3)) {
        g_run = SpareRun{};
        g_loadRun = SpareRun{};
        PrepFree();
        return;
    }
    // The menu freeze's run (also while a spare is held: the open's own backdrop call must fall inside the run it is judged by),
    // the loading screen's run, and this frame's busy time (the interval minus the frame-rate cap's wait; NpcCreationPacing
    // measures the wait; without it the whole interval counts as busy, so a capped menu frame never has room).
    int32_t named = 0, fmode = 0;
    const bool known = ReadMenuFreeze(&named, &fmode);
    v.inMenu = known && named != 0 && fmode == 0;     // a menu or a dialogue
    v.inLoading = known && named == 0 && fmode == 1;  // a loading screen
    SpareRunStep(g_run, v.inMenu, frame, intervalMs);
    SpareRunStep(g_loadRun, v.inLoading, frame, intervalMs);
    {
        const double sleepMs = static_cast<double>(NpcPacingLastSleepUs()) / 1000.0;
        const double busy = intervalMs > sleepMs ? intervalMs - sleepMs : 0.0;
        g_spareBusy[g_spareBusyAt] = busy;
        g_spareBusyAt = (g_spareBusyAt + 1) % kSpareBusyN;
    }
    g_upSpareLive = true;  // spareup2: its pool asked behind the door's loading screen (UpScreenTick; also while a spare is held)
    if (g_upReq == 0 && !v.inMenu) {  // spareup (review S3-4): the menu run that asked ended without a make: ours goes back soon
        GpuPoolSpareUploadDone();
        g_upReq = -1;
    }
    if (v.haveSpare || (!v.inMenu && !v.inLoading)) {  // the cheap exits first (every frame)
        PrepFree();
        return;
    }
    // The size: the last backdrop handler call's; before the session's first one, behind a loading screen only, the back
    // buffer's (GpuMenuShotProbeAhead knows it; checked at the hand-out like any spare).
    int32_t w = 0, h = 0;
    uint8_t fmt = 0, gamma = 0;
    if (g_want.known) {
        w = g_want.w;
        h = g_want.h;
        fmt = g_want.fmt;
        gamma = g_want.gamma;
    } else if (v.inLoading && !g_noGuess && g_bbFormat.load(std::memory_order_relaxed) >= 0) {
        w = g_bbW.load(std::memory_order_relaxed);
        h = g_bbH.load(std::memory_order_relaxed);
        fmt = kRawBgra8;  // the handler's view is always BGRA8 / sRGB (kViewBuild pins it)
        gamma = kGammaSrgb;
        v.guessed = true;
    } else {
        PrepFree();
        return;
    }
    v.wantKnown = true;
    v.w = w;
    v.h = h;
    v.wantFrame = g_want.frame;
    v.frame = frame;
    v.nextTry = g_spareNextTry;
    v.runStart = g_run.start;
    v.loadStart = g_loadRun.start;
    v.calm = g_run.calm;
    v.runMs = g_run.ms;
    v.svcIdle = SvcState() == 0;
    v.jobsIdle = true;
    for (int i = 0; i < kJobs; ++i) {
        const int st = g_jobs[i].state.load(std::memory_order_acquire);
        if (st == 1 || st == 2) v.jobsIdle = false;
    }
    if (w < 16 || h < 16 || w > kSpareMaxSide || h > kSpareMaxSide || frame < g_spareNextTry) return;
    // The zero block: prepared behind a loading screen from its 10th frame, in a menu that made a backdrop from its 12th frame
    // (calm frames only: one 2 MB slice of first touches, ~0.3-0.6 ms, per frame).
    const bool prepWanted = v.inLoading ? frame >= g_loadRun.start + 10
                                        : (g_want.frame >= g_run.start && frame >= g_run.start + kSparePrepMenuFrames);
    if (!prepWanted) {
        PrepFree();
        return;
    }
    const int prep = PrepStep(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, v.inLoading || intervalMs <= kSpareCalmMs);
    if (prep < 0) {
        SpareFail(frame, "no memory for the zero block");
        return;
    }
    v.prepReady = prep > 0;
    // spareup (S-051): in a menu, the make's 32 MB upload pool is requested once per menu run when the zero block starts being
    // prepared (~18 frames before the earliest make), made on OPF-PoolAhead; the make waits for it at most kSpareUploadWaitFrames
    if (!v.inLoading && g_upRun != g_run.start) {
        g_upRun = g_run.start;
        g_upReqFrame = frame;
        g_upReq = GpuPoolSpareUploadAhead(static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4);
    }
    v.uploadWait = !v.inLoading && g_upRun == g_run.start && g_upReq == 0 && frame < g_upReqFrame + kSpareUploadWaitFrames &&
                   GpuPoolSpareUploadState() == 1;
    const double busy = SpareBusyMs(), est = SpareEstMs(w, h);
    v.predictedMs = busy + est;
    v.redRisk = g_spareEst.RedRisk(busy, kSpareOverMs);
    {
        const int64_t nowUs = NpcPacingSinceCapEndUs();
        if (nowUs >= 0) v.nowPredictedMs = static_cast<double>(nowUs) / 1000.0 + est;
    }
    // free video memory (cached: every 30 frames, and anew at each loading screen; behind loading screens and in menus alike,
    // mapbuild13fix review S2-1: a menu-made spare stays resident through play until the next menu)
    if (v.prepReady && (g_vramFrame == 0 || (v.inLoading && g_vramFrame < g_loadRun.start) || frame >= g_vramFrame + 30)) {
        g_vramFrame = frame;
        g_vramOk = false;
        if (IDXGIAdapter3* const ad = GameAdapter()) {
            DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
            if (SUCCEEDED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi)))
                g_vramOk = mi.Budget > mi.CurrentUsage && mi.Budget - mi.CurrentUsage >= static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4 + kSpareVramRoomBytes;
        }
    }
    v.vramOk = g_vramOk;
    if (const char* why = SpareMakeRule(v)) {
        // idleest: a menu refused by the estimate alone (its calm frames would fit a make at the start estimate), once per menu run
        if (why == kSpareNoRoom && g_spareBlockRun != g_run.start && busy + SpareStartEstMs(w, h) <= kSpareBudgetMs) {
            g_spareBlockRun = g_run.start;
            const double was = g_spareEst.NoteBlocked();
            if (was > 0 && IdleEstimate::LogDue(g_spareEst.asides))
                Log("[gpushot] spare make estimate: the %.1f ms make set aside after %d menus refused by it alone (busy %.1f ms); "
                    "estimate now %.1f ms (set-asides %llu)", was, g_spareEst.gap, busy, SpareEstMs(w, h),
                    static_cast<unsigned long long>(g_spareEst.asides));
        }
        return;
    }
    const int upState = v.inLoading ? -1 : GpuPoolSpareUploadState();
    SpareMake(frame, v, w, h, fmt, gamma, v.guessed, busy, est);
    if (!v.inLoading) {  // spareup: which path its upload pool takes (one line per menu make; the pool's own lines say the rest)
        static const char* const kReq[] = {"requested ahead", "one already held", "not requested: no upload of this size seen yet",
                                           "not requested: GpuMenuShotSpareUploadAhead or GpuPoolSpareAhead off, or our keeps given back now",
                                           "not requested: the game holds a pool of that size (none given back since it made one)"};
        Log("[gpushot] spare make in a menu, its upload pool: %s; %s at the make (%llu frames after the request)",
            g_upReq >= 0 && g_upReq < 5 ? kReq[g_upReq] : "-",
            upState == 2 ? "ours ready for the make's upload" : upState == 1 ? "ours still being made (the wait ran out)" :
                                                                "none ours (the render thread makes it if no kept pool fits)",
            static_cast<unsigned long long>(frame - g_upReqFrame));
        // review S3-4: held until 2 s after the make (the render thread takes it before); spareup2: also one made behind the screen
        if (g_upReq == 0 || upState == 2) GpuPoolSpareUploadDone();
        g_upReq = -1;
    }
}

void* CreateTexHook(const void* imageView)
{
    const ImageViewPod* const view = static_cast<const ImageViewPod*>(imageView);
    SpareNoteWant(view);
    if (t_active && t_job && g_spareGt != 0 && GetCurrentThreadId() == g_spareGt)
        if (void* const spare = SpareTake(view, t_job->textureCount)) {
            t_job->textures[t_job->textureCount++] = spare;
            return spare;
        }
    void* const t = reinterpret_cast<CreateTexFn>(g_sites.createTex)(imageView);
    if (t_active && t_job && t) {
        if (t_job->textureCount < 4) t_job->textures[t_job->textureCount++] = t;
        else t_job->textureCount = 5;  // too many: the job is not drawn (checked by the caller)
    }
    return t;
}

uint8_t* MakeThunk(void* target)
{
    uint8_t* const region = AllocNearGame(16);
    if (!region) return nullptr;
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(region, jmpAbs, sizeof jmpAbs);
    memcpy(region + sizeof jmpAbs, &target, sizeof target);
    DWORD old;
    VirtualProtect(region, 16, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 16);
    return region;
}

uint8_t* FindUnique(const Section& s, const char* pattern, size_t anchor, int* count)
{
    const Pattern full = ParsePattern(pattern);
    Pattern tail;
    tail.bytes.assign(full.bytes.begin() + static_cast<std::ptrdiff_t>(anchor), full.bytes.end());
    tail.care.assign(full.care.begin() + static_cast<std::ptrdiff_t>(anchor), full.care.end());
    uint8_t* hit = nullptr;
    *count = 0;
    for (uint8_t* h : FindAll(s, tail))
        if (h - anchor >= s.begin && MatchesAt(h - anchor, full)) { hit = h - anchor; ++*count; }
    return *count == 1 ? hit : nullptr;
}

}  // namespace

// The sites, on the running game or on a mapped exe (self-test). nullptr = all found.
const char* GpuMenuShotDiscover(const GameModule& game, GpuMenuShotSites* out)
{
    Sites s;
    int n = 0;
    s.copyTexture = FindUnique(game.text, kCopyTexture, kCopyAnchor, &n);
    if (!s.copyTexture) return "FD3D12CommandContext::RHICopyTexture";
    s.transition = RipTarget(s.copyTexture + kCallTransition, 1, 5);
    s.addBarrier = RipTarget(s.copyTexture + kCallAddBarrier, 1, 5);
    s.flush = RipTarget(s.copyTexture + kCallFlush, 1, 5);
    {
        const Pattern p = ParsePattern(kResidency);
        for (uint8_t* q = s.copyTexture + 0x300; q < s.copyTexture + 0xA00 && !s.residency; ++q)
            if (MatchesAt(q, p)) s.residency = RipTarget(q + kResidencyCall, 1, 5);
    }
    if (!game.text.Contains(s.transition) || !game.text.Contains(s.addBarrier) || !game.text.Contains(s.flush) ||
        !s.residency || !game.text.Contains(s.residency))
        return "RHICopyTexture's barrier / residency calls";
    // The context vtable slot: the one .rdata pointer to RHICopyTexture.
    {
        const uint64_t v = reinterpret_cast<uint64_t>(s.copyTexture);
        int refs = 0;
        for (uint8_t* q = game.rdata.begin; q + 8 <= game.rdata.end; q += 8)
            if (*reinterpret_cast<const uint64_t*>(q) == v) { s.copySlot = reinterpret_cast<void**>(q); ++refs; }
        if (refs != 1) return "the context vtable's RHICopyTexture slot";
    }
    if (!game.text.Contains(s.copyTexture + kCopyPinsAt + 40) || !MatchesAt(s.copyTexture + kCopyPinsAt, ParsePattern(kCopyPins)))
        return "RHICopyTexture's command list offsets (+0xA8, +0x28, +0x170, +0x20)";
    if (FindAll(game.text, ParsePattern(kDirtyCompute)).size() != 1) return "the context's state-cache flags (TransitionComputeState)";
    if (FindAll(game.text, ParsePattern(kSetResource)).size() != 1) return "UTexture::SetResource";
    s.handler = FindUnique(game.text, kHandler, 0x1A, &n);
    if (!s.handler) return "the backdrop's screenshot handler";
    s.createTexCall = s.handler + kHandlerCreateTexCall;
    s.createTex = RipTarget(s.createTexCall, 1, 5);
    if (s.createTexCall[0] != 0xE8 || !game.text.Contains(s.createTex)) return "the handler's CreateTexture2DFromImage call";
    s.service = FindUnique(game.text, kService, 0, &n);
    if (!s.service) return "Altar's screenshot service";
    s.serviceDelegate = RipTarget(s.service + kServiceDelegateLea, 3, 7);
    s.arrayCopy = RipTarget(s.service + kServiceCopy, 1, 5);
    s.broadcast = RipTarget(s.service + kServiceBroadcast, 1, 5);
    if (!game.text.Contains(s.arrayCopy) || !game.text.Contains(s.broadcast) || !game.data.Contains(s.serviceDelegate))
        return "the screenshot service's calls";
    s.execAdj = FindUnique(game.text, kExecAdj, 0, &n);
    if (!s.execAdj) return "the adjusting UObject delegate's ExecuteIfSafe";
    // Optional: the leftover save-thumbnail bindings (shot130q). The callback must remove itself from the engine delegate
    // the service binds to (the leftover's Remove then finds nothing there but a handle it checks at run time).
    s.leftoverWhy = nullptr;
    s.saveCallback = FindUnique(game.text, kLeftoverCallback, kLeftoverAnchor, &n);
    s.saveFunction = FindUnique(game.text, kSaveFunction, kSaveFunctionAnchor, &n);
    if (!s.saveCallback) s.leftoverWhy = "the save's thumbnail callback";
    else if (!s.saveFunction) s.leftoverWhy = "the save function's idle check";
    else if (RipTarget(s.saveCallback + kLcDelegateLea, 3, 7) != s.serviceDelegate) s.leftoverWhy = "the callback's delegate";
    else {
        s.resX = reinterpret_cast<const int32_t*>(RipTarget(s.saveCallback + kLcResX, 2, 6));
        s.resY = reinterpret_cast<const int32_t*>(RipTarget(s.saveCallback + kLcResY, 2, 6));
        s.getConfig = RipTarget(s.saveCallback + kLcGetConfig, 1, 5);
        s.weakGet = RipTarget(s.saveCallback + kLcWeakGet, 1, 5);
        if (!game.data.Contains(reinterpret_cast<const uint8_t*>(s.resX)) || !game.data.Contains(reinterpret_cast<const uint8_t*>(s.resY)) ||
            s.resX == s.resY || !game.text.Contains(s.getConfig) || !game.text.Contains(s.weakGet))
            s.leftoverWhy = "the callback's globals and calls";
    }
    if (!s.leftoverWhy) {
        // The save function must be the one that binds this callback (so its idle state is the callback's save system's):
        // its direct call (the cached-shot branch) and an AddRaw lea r9 of the callback, within its code.
        bool call = false, lea = false;
        for (uint8_t* q = s.saveFunction + 3; q < s.saveFunction + kSaveFunctionRefs && q + 4 <= game.text.end; ++q) {
            if (q + 4 + *reinterpret_cast<const int32_t*>(q) != s.saveCallback) continue;
            if (q[-1] == 0xE8) call = true;
            if (q[-3] == 0x4C && q[-2] == 0x8D && q[-1] == 0x0D) lea = true;
        }
        if (!call || !lea) s.leftoverWhy = "the save function's references to the callback";
    }
    if (s.leftoverWhy) s.saveCallback = s.saveFunction = nullptr;
    if (out) {
        out->saveCallback = s.saveCallback;
        out->saveFunction = s.saveFunction;
        out->leftoverWhy = s.leftoverWhy;
        out->service = s.service;
        out->copyTexture = s.copyTexture;
        out->copySlot = s.copySlot;
        out->handler = s.handler;
        out->createTexCall = s.createTexCall;
        out->createTex = s.createTex;
        out->transition = s.transition;
        out->addBarrier = s.addBarrier;
        out->flush = s.flush;
        out->residency = s.residency;
    }
    g_sites = s;
    return nullptr;
}

bool InstallGpuMenuShot()
{
    if (g_installed) return true;
    const GameModule& game = Game();
    if (!SaveThumbInternals(&g_st)) {
        Log("[gpushot] SaveThumbnailAsync's read-back hooks are not installed: GpuMenuShot unavailable");
        return false;
    }
    uint8_t* resizeCall = nullptr, *resizeOrig = nullptr, *resizeStub = nullptr;
    void* resizeHook = nullptr;
    if (!ImageResizeFixInfo(&resizeCall, &resizeOrig, &resizeStub, &resizeHook) || !resizeCall) {
        Log("[gpushot] MenuScreenshotFilter's ImageResize hook is not installed: GpuMenuShot unavailable");
        return false;
    }
    if (const char* why = GpuMenuShotDiscover(game, nullptr)) {
        Log("[gpushot] %s not found: GpuMenuShot unavailable", why);
        return false;
    }
    uint8_t* const thunk = MakeThunk(reinterpret_cast<void*>(&CreateTexHook));
    if (!thunk) { Log("[gpushot] no memory near the game's code: GpuMenuShot unavailable"); return false; }
    const int64_t rel = thunk - (g_sites.createTexCall + 5);
    if (rel != static_cast<int32_t>(rel)) { Log("[gpushot] thunk out of reach: GpuMenuShot unavailable"); return false; }
    for (int k = 0; k < kJobs; ++k) g_markers[k] = {nullptr, 0, 0};
    // The vtable slot: what is in it at the moment of the write is what we chain to, and it must be the engine's function
    // (another hook there: decline). One atomic compare-exchange of the aligned 8-byte slot.
    {
        void* const current = *g_sites.copySlot;
        if (current != g_sites.copyTexture) {
            Log("[gpushot] the context vtable's RHICopyTexture slot holds %p, not the engine's function (another hook?): GpuMenuShot unavailable", current);
            return false;
        }
        g_origCopy = reinterpret_cast<CopyTextureFn>(current);
        DWORD old = 0;
        if (!VirtualProtect(g_sites.copySlot, 8, PAGE_READWRITE, &old)) { Log("[gpushot] vtable slot not writable: GpuMenuShot unavailable"); return false; }
        void* const was = InterlockedCompareExchangePointer(g_sites.copySlot, reinterpret_cast<void*>(&CopyTextureHook), current);
        VirtualProtect(g_sites.copySlot, 8, old, &old);
        if (was != current) { Log("[gpushot] the vtable slot changed during the write: GpuMenuShot unavailable"); return false; }
    }
    const int32_t rel32 = static_cast<int32_t>(rel);
    if (!WriteCode(g_sites.createTexCall + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&rel32), 4))) {
        Log("[gpushot] the handler's texture call could not be redirected: GpuMenuShot unavailable (the vtable slot passes through)");
        return false;
    }
    g_installed = true;
    Log("[gpushot] installed: RHICopyTexture exe+0x%X (context vtable slot exe+0x%X), handler exe+0x%X (CreateTexture2DFromImage "
        "call exe+0x%X)", static_cast<unsigned>(g_sites.copyTexture - game.base), static_cast<unsigned>(reinterpret_cast<uint8_t*>(g_sites.copySlot) - game.base),
        static_cast<unsigned>(g_sites.handler - game.base), static_cast<unsigned>(g_sites.createTexCall - game.base));
    if (g_sites.leftoverWhy)
        Log("[gpushot] leftover save-thumbnail bindings: %s not found: menu screenshots with one stay the game's", g_sites.leftoverWhy);
    else
        Log("[gpushot] leftover save-thumbnail bindings (a save made in a menu leaves one on the screenshot service, a game "
            "bug): handled while the save system is idle (callback exe+0x%X, save function exe+0x%X)",
            static_cast<unsigned>(g_sites.saveCallback - game.base), static_cast<unsigned>(g_sites.saveFunction - game.base));
    return true;
}

// The leftover rule (shot130q): nullptr = the binding's call now would only rewrite the idle save system's holder.
const char* GpuMenuShotLeftoverRule(const GpuMenuShotLeftoverView& v)
{
    if (!v.callback) return "a handler on the screenshot service that is neither the menu backdrop's nor the save's callback";
    if (!v.rawExec) return "the save's callback bound with another delegate kind";
    if (!v.holder || !v.saveSystem) return "a save callback without its save system";
    if (v.state != kSaveIdle) return "a save callback on the screenshot service while a save is in progress";
    if (!v.eventSlot) return "a save callback without its event";
    if (!v.eventDone) return "a save callback whose thumbnail event is still to be triggered";
    if (v.handleOnEngine) return "a save callback whose handle is bound on the engine delegate";
    if (v.resX != 0 || v.resY != 0 || v.multiplier != 1.0f) return "a save callback while a high-resolution screenshot is set up";
    return nullptr;
}

// The callback's own read of its event (lock cmpxchg [ev+58h] with 0/0): done = no event or bit 26 set.
bool GpuMenuShotEventDone(const void* ev)
{
    if (!ev) return true;
    auto* const state = reinterpret_cast<volatile LONG64*>(static_cast<uint8_t*>(const_cast<void*>(ev)) + kEventState);
    return (static_cast<uint64_t>(InterlockedCompareExchange64(state, 0, 0)) & kEventDoneBit) != 0;
}

// Is a binding with this handle on the delegate (a multicast delegate: invocation list data +0, count +8; 16-byte
// entries: instance, size; the instance's handle at +0x10)? What the callback's Remove would find.
bool GpuMenuShotHandleOnDelegate(const uint8_t* delegate, uint64_t handle)
{
    if (!delegate || handle == 0) return false;
    const uint8_t* const list = *reinterpret_cast<uint8_t* const*>(delegate);
    const int32_t num = *reinterpret_cast<const int32_t*>(delegate + 8);
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const e = list + 16ll * i;
        const uint8_t* const inst = *reinterpret_cast<uint8_t* const*>(e);
        if (*reinterpret_cast<const int32_t*>(e + 8) != 0 && inst && *reinterpret_cast<const uint64_t*>(inst + kInstanceHandle) == handle)
            return true;
    }
    return false;
}

// In place of a held-out leftover's function (its raw ExecuteIfSafe calls [instance+20h] and returns 1).
void LeftoverHeldOut(void*, int32_t, int32_t, const void*) {}

bool GpuMenuShotHeldAdd(GpuMenuShotHeld& h, uint8_t* inst)
{
    if (h.n >= GpuMenuShotHeld::kMax) return false;
    h.inst[h.n] = inst;
    h.fn[h.n] = nullptr;
    ++h.n;
    return true;
}

// hold: each instance's function slot -> LeftoverHeldOut (the old value kept); !hold: the old values back. Game thread,
// around one call of the service's handlers' delegate (nothing else uses it meanwhile).
void GpuMenuShotHeldSwap(GpuMenuShotHeld& h, bool hold)
{
    for (int i = 0; i < h.n; ++i) {
        void** const slot = reinterpret_cast<void**>(h.inst[i] + kInstanceFn);
        if (hold) {
            h.fn[i] = *slot;
            *slot = reinterpret_cast<void*>(&LeftoverHeldOut);
        } else if (h.fn[i]) {
            *slot = h.fn[i];
            h.fn[i] = nullptr;
        }
    }
}

// GT: a handler on the service that is not the backdrop's (fn = its function, holder = its object): may it be held out?
bool GpuMenuShotLeftover(const uint8_t* fn, uint8_t* holder, bool rawExec, const char** why)
{
    GpuMenuShotLeftoverView v{};
    v.callback = g_installed && !g_sites.leftoverWhy && fn == g_sites.saveCallback;
    v.rawExec = rawExec;
    v.holder = holder != nullptr;
    v.state = -1;
    if (v.callback && v.rawExec && v.holder) {
        using WeakGet = uint8_t* (*)(const void* weak);
        uint8_t* const sys = reinterpret_cast<WeakGet>(g_sites.weakGet)(holder + kHolderSaveSystem);
        v.saveSystem = sys != nullptr;
        if (sys) {
            v.state = *reinterpret_cast<const volatile int32_t*>(sys + kSaveState);
            void* const* const slot = *reinterpret_cast<void* const* const*>(sys + kSaveEvent);
            v.eventSlot = slot != nullptr;
            if (slot) v.eventDone = GpuMenuShotEventDone(*slot);
        }
        v.handleOnEngine = GpuMenuShotHandleOnDelegate(g_sites.serviceDelegate, *reinterpret_cast<const uint64_t*>(holder + kHolderHandle));
        v.resX = *g_sites.resX;
        v.resY = *g_sites.resY;
        using GetConfig = uint8_t* (*)();
        v.multiplier = *reinterpret_cast<const float*>(reinterpret_cast<GetConfig>(g_sites.getConfig)() + kConfigMultiplier);
    }
    *why = GpuMenuShotLeftoverRule(v);
    return *why == nullptr;
}

// GT: the leftovers the job's placeholder call held out (re-checked at the delivery, which gives them the picture).
void GpuMenuShotNoteLeftovers(int job, const GpuMenuShotHeld& h)
{
    Job& j = g_jobs[job - 1];
    j.leftovers = h.n;
    for (int i = 0; i < h.n; ++i) j.leftoverInst[i] = h.inst[i];
    if (h.n) s_leftoverShots.fetch_add(1, std::memory_order_relaxed);
}

void SetGpuMenuShot(int mode, bool hdrMenuBackground)
{
    g_hdrBackground.store(hdrMenuBackground, std::memory_order_relaxed);
    mode = mode == 3 ? 3 : (mode != 0 ? 1 : 0);  // 3 = the compare test; anything else not 0 = on
    if (!g_installed) {
        if (mode) {
            static bool logged = false;
            if (!logged) Log("[gpushot] GpuMenuShot=%d but not installed (it installs at start-up when the key is not 0)", mode);
            logged = true;
        }
        return;
    }
    if (g_mode.exchange(mode) != mode)
        Log("[gpushot] GpuMenuShot %d: %s", mode,
            mode == 0 ? "menu screenshots the game's way"
            : mode == 1 ? "the menu backdrop made on the GPU, the save cache read back asynchronously"
                        : "compare: for the next 4 menu screenshots the GPU texture is shown, read back and compared with the game's "
                          "own picture (slow), then as 1");
}

// The handler's view construction up to its CreateTexture2DFromImage call is the pinned one (also self-tested on the mapped exe).
bool GpuMenuShotViewBuildFound(const uint8_t* handler)
{
    return handler && MatchesAt(handler + kViewBuildAt, ParsePattern(kViewBuild));
}

// menushotspare (S-051 stage 1d): live 0/1 (monitor thread, each second). Not available (key stays 0, logged once): GpuMenuShot is
// not installed, GUObjectArray is not found, or the handler's view construction is not the pinned one.
void SetGpuMenuShotSpare(int on)
{
    on = on != 0 ? 1 : 0;
    static bool unavailableLogged = false;
    if (on) {
        const char* why = nullptr;
        if (!g_installed) {
            // The monitor thread may call before the start-up install is through: quiet for the first ~30 calls (about 30 s).
            static int notInstalledCalls = 0;
            if (++notInstalledCalls < 30) return;
            why = "GpuMenuShot is not installed (it installs at start-up when its key is not 0)";
        } else {
            if (!g_oaArray.load(std::memory_order_acquire)) {
                static bool tried = false;
                if (!tried) { tried = true; g_oaArray.store(FindObjectArrayFromDtor(), std::memory_order_release); }
            }
            if (!g_oaArray.load(std::memory_order_acquire)) why = "GUObjectArray not found";
            else {
                g_viewPinned = GpuMenuShotViewBuildFound(g_sites.handler);
                if (!g_viewPinned) why = "the handler's image view is not built as expected";
            }
        }
        if (why) {
            if (!unavailableLogged) Log("[gpushot] GpuMenuShotSpare unavailable: %s", why);
            unavailableLogged = true;
            on = 0;
        }
    }
    if (g_spareKey.exchange(on) != on)
        Log("[gpushot] GpuMenuShotSpare %d: %s", on, on ? "a placeholder texture is made ahead in a calm menu frame and handed out at the "
                                                         "next takeover (about 32 MB of video and system memory at 4K)"
                                                       : "the takeover's placeholder texture is made by the game's call as before (a spare held is let go)");
}

// mapbuild13 (L1): the probe-ahead rule (self-tested). nullptr = probe now.
const char* GpuMenuShotProbeAheadRule(const GpuMenuShotProbeAheadView& v)
{
    if (!v.keyOn) return "key off";
    if (!v.installed || v.mode == 0) return "GpuMenuShot is not taking menu screenshots over";
    if (!v.playSeen) return "before the end of the session's first loading screen";
    if (v.setup < 0) return "the setup is not decided yet";
    if (v.setup > 0) return "not on this setup";
    if (v.inTakeover || !v.svcIdle || !v.jobsIdle) return "a screenshot of ours is in flight";
    if (v.sinceLastMs < kProbeAheadSoonMs) return "probed a moment ago";
    if (v.formatKnown && !v.wanted && v.sinceLastMs < kProbeAheadEveryMs) return "known and probed recently";
    return nullptr;
}


// ---- GpuMenuShotBuffersAhead (firstbuild 2026-12-17, S-051; findings "2026-12-17 firstrest": savestall 3.7-4.7 ms in the session's
// first map opening's frame-1 tail against 0.2-0.3 later, 2 x 31.6 MB made in it) ----
// The takeover's two conversion buffers (and its root signature, pipeline state and tables) are made the first time a menu screenshot is
// taken over, inside the session's first menu opening. With this key they are made behind a loading screen before it: the same
// EnsureResources call with the back buffer's size (learned there by the same probe GpuMenuShotProbeAhead makes in play: a 1x1
// GetViewportScreenShot with our marker and no flush; on the render thread only the back buffer's description is read). Identical
// result: the buffers are written by every job before they are read. Only behind a loading screen (no named freeze), only while no
// screenshot of ours is in flight, never on a setup the takeover is not made on (gh54), never under MemoryRelief / LoadPeakKeepsBack's
// give-back, and (firstbuild2, review3 S2-5) only when spareup2's arrival rule allows it (SpareUpScreenFrame: after the area is in, the
// use not rising and use + the pair (+ the spare's upload pool when that is asked on the same screen: one check) at least 1.5 GB under
// the screen's highest, the pool + 256 MB free under the budget: an interior entry after the old place has gone; exits are refused, the
// first menu makes the pair as before), watched to 1 s after the fade-in (5 s after the request at most) and given back if the use climbs
// back toward the highest. A pair made ahead and not used yet is given back when relief comes, when the setup turns out not to be taken
// over, when the key or GpuMenuShot is switched off. A
// screenshot at another size makes its own pair as before (after 2 s).
// pauseopen (2026-12-23, S-051): on screens out to the open world the arrival rule refuses the pair, so the session's first menu still made it
// (2.7 ms in a play log). It is now made in a calm frame of play as well (BuffersCalmStep), 5 s or more after a loading screen. User 2026-12-17: ~63 MB more video memory from the loading screen
// to the first menu is accepted for this (above the 32 MB of things built behind loading screens); its public default is decided at
// release prep from the test.
std::atomic<int> g_bufAheadKey{0};
std::atomic<bool> g_bufAheadRelief{false};   // MemoryRelief's own (RAM short) or VramDemote: never made, a made pair goes back
std::atomic<bool> g_bufAheadLoadPeak{false}; // T5 (firstbuild2): LoadPeakKeepsBack's episode: does not block the make on the screen the arrival
                                             // rule allowed (the fall rule and the watch guard the peak); a pair made on an EARLIER screen goes back
uint64_t g_bufMadeLoad = 0;                  // GT: g_upScreenRun.start of the loading screen that made the pair ahead
std::atomic<uint32_t> g_bufAheadMarginMB{2560};
uint64_t g_bufAheadTry = 0;     // GT: Ticks of the last probe or memory check
const char* g_bufAheadWhy = nullptr;  // GT: the last reason nothing was made (logged once per change)
std::atomic<uint64_t> s_bufAheadMade{0}, s_bufAheadBack{0};

void BufAheadNote(const char* why)
{
    if (why == g_bufAheadWhy) return;
    g_bufAheadWhy = why;
    if (why) Log("[gpushot] GpuMenuShotBuffersAhead: not made behind this loading screen: %s", why);
}

void BufAheadGiveBack(const char* why)
{
    std::lock_guard<std::mutex> lock(g_resLock);
    if (!g_inBuf) g_bufAheadMade = false;  // review3 S3-1: the pair went elsewhere (a failed make for another size): no flag left behind
    if (!g_bufAheadMade || !g_inBuf) return;
    g_inBuf->Release();
    g_outBuf->Release();
    g_inBuf = g_outBuf = nullptr;
    if (g_readback) { g_readback->Release(); g_readback = nullptr; g_readbackMap = nullptr; }
    g_resW = g_resH = 0;
    g_bufAheadMade = false;
    const uint64_t back = s_bufAheadBack.fetch_add(1, std::memory_order_relaxed) + 1;
    // review5 S3-7: screens without a menu make and give back the pair (behind the screens, by design: out before each arrival peak, in
    // after it); counted so that the churn is visible in a play log
    Log("[gpushot] GpuMenuShotBuffersAhead: the pair made ahead given back unused (%s); the first menu screenshot makes it as before "
        "(this session: made ahead %llu times, given back unused %llu)", why,
        static_cast<unsigned long long>(s_bufAheadMade.load(std::memory_order_relaxed)), static_cast<unsigned long long>(back));
}

// pauseopen: the pair made in play, when no loading screen's rule allowed it. Self-tested: nullptr = make it in this frame.
constexpr double kBufCalmAfterMs = 5000.0;  // since the loading screen ended: the fade-in and the arrival's streaming are over
constexpr double kBufCalmEstMs = 5.0;       // the pair alone (2.7 ms in a play log)
constexpr double kBufCalmFirstMs = 8.0;     // the pair with the first-time set-up (3.9 to 5.7 ms in five runs, three of them over 5)
constexpr double kBufCalmBudgetMs = 16.0;   // the frame's work with it stays under a 60 Hz frame
constexpr uint64_t kBufCalmRoomBytes = 1ull << 30;  // free video memory needed besides the pair
const char* GpuMenuShotBuffersCalmRule(const GpuMenuShotBuffersCalmView& v)
{
    if (!v.playing) return "not in play";
    if (v.sinceLoadMs < 0) return "no loading screen yet";
    if (v.sinceLoadMs < kBufCalmAfterMs) return "the arrival is not over";
    if (v.tried) return "tried already since the last loading screen";
    if (v.relief || v.loadPeak) return "the mod gives its keeps back now";
    if (!v.layerKnown) return "the loaded modules are not read yet";
    if (v.layer) return "menu screenshots are not taken over on this setup";
    if (v.inFlight) return "a screenshot of ours is in flight";
    if (v.format != kPfA2B10G10R10 || v.w < 16 || v.h < 16 || v.w > kSpareMaxSide || v.h > kSpareMaxSide) return "the back buffer is not seen yet or not R10G10B10A2";
    if (v.calm < kSpareCalmFrames) return "the frames are not calm";
    const double est = v.setUp ? kBufCalmEstMs : kBufCalmFirstMs;
    if (v.busyMs + est > kBufCalmBudgetMs || (v.nowMs >= 0 && v.nowMs + est > kBufCalmBudgetMs)) return "no room in the frame";
    if (!v.vramRead) return nullptr;  // everything else allows it: the caller reads the video memory and asks again
    return v.freeBytes >= v.pairBytes + kBufCalmRoomBytes ? nullptr : "too close to the video memory budget";
}

// The rule (self-tested): *act 0 nothing, 1 give the pair made ahead back, 2 probe the back buffer, 3 read video memory then ask again,
// 4 make; the return value says why nothing is made (nullptr with act 1-4)
const char* GpuMenuShotBuffersAheadRule(const GpuMenuShotBuffersAheadView& v, int* act)
{
    *act = 0;
    if (v.made) {
        *act = 1;
        if (!v.keyOn) return "the key was switched off";
        if (v.mode == 0) return "GpuMenuShot was switched off";  // review3 S3-2
        if (v.relief) return "MemoryRelief gives our keeps back";
        if (v.loadPeak && v.laterScreen) return "LoadPeakKeepsBack gives our keeps back behind a later loading screen";
        // review4 S3-7: unused through a whole visit, it goes back 200 ms into the next loading screen, before that screen's arrival peak
        // (as spareup2's pool, kUpNextScreenMs); that screen's own arrival rule may make it again
        if (v.laterScreen && v.laterScreenMs >= 200) return "a later loading screen began (given back before its arrival peak)";
        if (v.setup == 1) return "menu screenshots are not taken over on this setup";
        *act = 0;
        return "made already";
    }
    if (!v.keyOn || !v.installed || v.mode == 0) return "off";
    if (v.haveBuffers) return "made already";
    if (v.setup == 1) return "menu screenshots are not taken over on this setup";
    if (!v.loading) return "not behind a loading screen";
    if (v.sinceTryMs < kProbeAheadSoonMs) return "tried a moment ago";
    if (v.relief) return "MemoryRelief gives our keeps back now";  // LoadPeakKeepsBack's episode: no refusal here (the arrival rule decides)
    if (v.inFlight) return "a screenshot of ours is in flight";
    if (v.format < 0) return *act = 2, nullptr;
    if (v.format != kPfA2B10G10R10) return "the back buffer is not R10G10B10A2 (no takeover at this format)";
    if (v.w < 16 || v.h < 16 || v.w > kSpareMaxSide || v.h > kSpareMaxSide) return "the back buffer's size is out of range";
    if (v.vram < 0) return *act = 3, nullptr;
    if (v.vram == 0) return "waiting for the arrival rule (after the area is in: the use not rising, 1.5 GB under this screen's highest with "
                            "the spare's pool, if asked; exits and late screens: refused)";
    return *act = 4, nullptr;
}

// ---- pauseopen: the calm frames of play (game thread) ----
struct BufCalm {
    uint64_t loadEnd = 0;      // Ticks at the end of the last loading screen
    bool inLoading = false, tried = false;
    int calm = 0;              // frames of play in a row of kSpareCalmMs or less
    double busy[kSpareCalmFrames] = {};
    uint64_t lastRead = 0;     // Ticks of the last look at the video memory
};
BufCalm g_bufCalm;
void BufCalmFrame(uint64_t intervalTicks)  // every frame, from GpuMenuShotGameThreadFrame
{
    if (!g_bufAheadKey.load(std::memory_order_relaxed) || g_inBuf) return;
    int32_t named = 0, fmode = 0;
    const bool known = ReadMenuFreeze(&named, &fmode);
    const bool loading = known && named == 0 && fmode == 1;
    if (loading) g_bufCalm.inLoading = true, g_bufCalm.tried = false;
    else if (g_bufCalm.inLoading && known) g_bufCalm.inLoading = false, g_bufCalm.loadEnd = Ticks();
    const double ms = Ms(intervalTicks), sleep = static_cast<double>(NpcPacingLastSleepUs()) / 1000.0;
    if (!known || named != 0 || fmode != 0 || ms > kSpareCalmMs) return void(g_bufCalm.calm = 0);
    g_bufCalm.busy[g_bufCalm.calm++ % kSpareCalmFrames] = ms > sleep ? ms - sleep : 0.0;
}
void BuffersCalmStep(GpuMenuShotBuffersAheadView& a)  // a frame not behind a loading screen, no pair yet, the key on
{
    int32_t named = 0, fmode = 0;
    GpuMenuShotBuffersCalmView v;
    v.playing = ReadMenuFreeze(&named, &fmode) && named == 0 && fmode == 0;
    v.sinceLoadMs = g_bufCalm.loadEnd ? Ms(Ticks() - g_bufCalm.loadEnd) : -1;
    v.tried = g_bufCalm.tried;
    if (!v.playing || v.tried || v.sinceLoadMs < kBufCalmAfterMs || g_bufCalm.calm < kSpareCalmFrames) return;  // the cheap exits first
    if (g_bufCalm.lastRead && Ms(Ticks() - g_bufCalm.lastRead) < 1000.0) return;
    v.relief = a.relief, v.loadPeak = a.loadPeak;
    v.calm = g_bufCalm.calm;
    v.setUp = g_lutMap != nullptr;
    for (const double b : g_bufCalm.busy) v.busyMs = b > v.busyMs ? b : v.busyMs;
    if (const int64_t us = NpcPacingSinceCapEndUs(); us >= 0) v.nowMs = static_cast<double>(us) / 1000.0;
    v.inFlight = t_active || SvcState() != 0;
    for (int i = 0; i < kJobs; ++i) {
        const int st = g_jobs[i].state.load(std::memory_order_acquire);
        if (st == 1 || st == 2) v.inFlight = true;
    }
    v.format = g_bbFormat.load(std::memory_order_relaxed);
    v.w = g_bbW.load(std::memory_order_relaxed), v.h = g_bbH.load(std::memory_order_relaxed);
    IDXGIAdapter3* const ad = GameAdapter();
    DXGI_ADAPTER_DESC d{};
    const char* layer = nullptr;
    const bool vendor = ad && SUCCEEDED(ad->GetDesc(&d));
    v.layerKnown = LayerSoFar(&layer);
    v.layer = GpuMenuShotSetupRule(vendor ? d.VendorId : 0, layer) != nullptr;  // what the first menu will say (gh54)
    if (GpuMenuShotBuffersCalmRule(v)) return;
    g_bufCalm.lastRead = Ticks();
    DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
    v.vramRead = true;
    v.pairBytes = 2ull * Align256(static_cast<uint32_t>(v.w) * 4) * static_cast<uint64_t>(v.h);
    if (ad && SUCCEEDED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi)) && mi.Budget > mi.CurrentUsage) v.freeBytes = mi.Budget - mi.CurrentUsage;
    if (GpuMenuShotBuffersCalmRule(v)) return;  // asked again a second later
    g_bufCalm.tried = true;
    g_bufAheadNow = "GpuMenuShotBuffersAhead's step in a calm frame of play";
    const uint64_t t0 = Ticks();
    const char* const e = EnsureResources(v.w, v.h, a.mode);
    const double ms = Ms(Ticks() - t0);
    g_bufAheadNow = nullptr;
    if (e) return Log("[gpushot] GpuMenuShotBuffersAhead: not made in play: %s; the first menu screenshot makes them as before", e);
    g_bufAheadMade = true;
    g_bufMadeLoad = 0;  // any loading screen from here on is a later one
    g_bufAheadWhy = nullptr;
    const uint64_t made = s_bufAheadMade.fetch_add(1, std::memory_order_relaxed) + 1;
    Log("[gpushot] GpuMenuShotBuffersAhead: the takeover's buffers for %dx%d made in a calm frame of play, %.0f s after the loading screen (%.2f ms with the "
        "first-time set-up; the last %d frames' work at most %.1f ms; %llu MB of the video memory budget were free; made ahead %llu times this session, given back unused %llu)",
        v.w, v.h, v.sinceLoadMs / 1000.0, ms, kSpareCalmFrames, v.busyMs, static_cast<unsigned long long>(v.freeBytes >> 20), static_cast<unsigned long long>(made),
        static_cast<unsigned long long>(s_bufAheadBack.load(std::memory_order_relaxed)));
}

// Game thread, every frame (from GpuMenuShotProbeAhead's call in the ProcessScreenShots hook)
void BuffersAheadStep(void* viewport)
{
    GpuMenuShotBuffersAheadView v;
    if (g_bufAheadMade && !g_inBuf) g_bufAheadMade = false;  // review3 S3-1: a stuck "made ahead" flag with no pair (a failed Prepare)
    v.keyOn = g_bufAheadKey.load(std::memory_order_relaxed) != 0;
    v.made = g_bufAheadMade;
    if (!v.keyOn && !v.made) return;  // the cheap exit first
    v.installed = g_installed && viewport;
    v.mode = GpuMenuShotMode();
    v.setup = g_setupState;
    v.relief = g_bufAheadRelief.load(std::memory_order_relaxed);
    v.loadPeak = g_bufAheadLoadPeak.load(std::memory_order_relaxed);
    v.laterScreen = v.made && g_upScreenRun.active && g_upScreenRun.start != g_bufMadeLoad;
    v.laterScreenMs = v.laterScreen && g_upScreenRunTicks ? Ms(Ticks() - g_upScreenRunTicks) : 0;
    v.haveBuffers = g_inBuf != nullptr;
    int act = 0;
    const char* why = GpuMenuShotBuffersAheadRule(v, &act);  // the give-backs and the cheap refusals before any read
    if (act == 1) return BufAheadGiveBack(why);
    if (v.made || !v.keyOn || !v.installed || v.mode == 0 || v.haveBuffers || v.setup == 1) return void((g_upBufWant = 0, g_bufGo = false));
    int32_t named = 0, fmode = 0;
    v.loading = ReadMenuFreeze(&named, &fmode) && named == 0 && fmode == 1;
    if (!v.loading) {  // a loading screen's allowance is dropped; in play only a calm frame may make the pair
        g_upBufWant = 0, g_bufGo = false;
        return BuffersCalmStep(v);
    }
    const uint64_t now = Ticks();
    v.sinceTryMs = g_bufGo ? 1e9 : g_bufAheadTry ? Ms(now - g_bufAheadTry) : 1e9;  // allowed: at once (the window before the fade-in)
    v.inFlight = t_active || SvcState() != 0;
    for (int i = 0; i < kJobs; ++i) {
        const int st = g_jobs[i].state.load(std::memory_order_acquire);
        if (st == 1 || st == 2) v.inFlight = true;
    }
    v.format = g_bbFormat.load(std::memory_order_relaxed);
    v.w = g_bbW.load(std::memory_order_relaxed);
    v.h = g_bbH.load(std::memory_order_relaxed);
    why = GpuMenuShotBuffersAheadRule(v, &act);
    if (v.sinceTryMs < kProbeAheadSoonMs) return;
    g_bufAheadTry = now;
    if (act == 0) return BufAheadNote(why);
    if (act == 2) {  // the back buffer not seen yet: the probe (as GpuMenuShotProbeAhead's), the make at a later frame of the screen
        g_probeWanted.store(true, std::memory_order_relaxed);
        if (void* const probe = GpuMenuShotProbeMarker())
            if (SaveThumbProbe(viewport, probe)) s_probeAhead.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const uint64_t pair = 2ull * Align256(static_cast<uint32_t>(v.w) * 4) * static_cast<uint64_t>(v.h);
    // firstbuild2 (review3 S2-5 / S2): the arrival rule decides (SpareUpScreenFrame, one check together with the spare's upload pool)
    g_upBufWant = pair;
    v.vram = g_bufGo ? 1 : 0;
    why = GpuMenuShotBuffersAheadRule(v, &act);
    if (act != 4) return BufAheadNote(why);
    if (!StreamBehindDestinationUp()) {  // review4 S3-8: the fade-in began (this call can come before the arrival rule's frame): never made
        g_bufGo = false, g_upBufWant = 0;  // in a fade frame; a hard cut at the fade's begin, as the spare's pool
        return BufAheadNote("the fade-in began before the make: the allowance dropped");
    }
    uint64_t freeMB = 0;
    if (IDXGIAdapter3* const ad = GameAdapter()) {
        DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
        if (SUCCEEDED(ad->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi)) && mi.Budget > mi.CurrentUsage) freeMB = (mi.Budget - mi.CurrentUsage) >> 20;
    }
    g_bufGo = false, g_upBufWant = 0;
    g_bufAheadNow = "GpuMenuShotBuffersAhead's step behind a loading screen";
    const uint64_t t0 = Ticks();
    const char* const e = EnsureResources(v.w, v.h, v.mode);
    const double ms = Ms(Ticks() - t0);
    g_bufAheadNow = nullptr;
    if (e) return BufAheadNote(e);
    g_bufAheadMade = true;
    g_bufMadeLoad = g_upScreenRun.start;
    g_bufAheadWhy = nullptr;
    const uint64_t made = s_bufAheadMade.fetch_add(1, std::memory_order_relaxed) + 1;
    Log("[gpushot] GpuMenuShotBuffersAhead: the takeover's buffers for %dx%d made behind a loading screen (%.2f ms with the first-time set-up; "
        "%llu MB of the video memory budget were free; made ahead %llu times this session, given back unused %llu)", v.w, v.h, ms,
        static_cast<unsigned long long>(freeMB), static_cast<unsigned long long>(made),
        static_cast<unsigned long long>(s_bufAheadBack.load(std::memory_order_relaxed)));
}

// GpuMenuShotBuffersAhead (firstbuild): live (monitor thread, each second); relief = MemoryRelief / VramDemote give our keeps back;
// loadPeak = LoadPeakKeepsBack's episode (T5: it blocked every make; now as the spare's pool: only a pair of an earlier screen goes back)
void SetGpuMenuShotBuffersAhead(int on, bool relief, bool loadPeak, int marginMB)
{
    on = on != 0 ? 1 : 0;
    g_bufAheadRelief.store(relief, std::memory_order_relaxed);
    g_bufAheadLoadPeak.store(loadPeak, std::memory_order_relaxed);
    g_bufAheadMarginMB.store(static_cast<uint32_t>(marginMB < 512 ? 512 : marginMB > 8192 ? 8192 : marginMB), std::memory_order_relaxed);
    if (g_bufAheadKey.exchange(on) != on)
        Log("[gpushot] GpuMenuShotBuffersAhead %d: %s%s", on,
            on ? "the menu screenshot takeover's two buffers are made behind a loading screen or in a calm frame of play, before the first menu"
               : "the menu screenshot takeover's buffers are made at the first menu screenshot",
            on && GpuMenuShotMode() == 0 ? " (inactive: GpuMenuShot not installed or off)" : "");
}

// mapbuild13 (L1): live 0/1 (monitor thread, each second).
void SetGpuMenuShotProbeAhead(int on)
{
    on = on != 0 ? 1 : 0;
    if (g_probeAheadKey.exchange(on) != on)
        Log("[gpushot] GpuMenuShotProbeAhead %d: %s%s", on,
            on ? "the back buffer's format is learned during play, before the first menu screenshot (no first-open decline)"
               : "the back buffer's format is learned at the first menu screenshot, which is left to the game",
            on && GpuMenuShotMode() == 0 ? " (inactive: GpuMenuShot not installed or off)" : "");
}

// mapbuild13 (L1): game thread, every frame (menu_open_flash.cpp's ProcessScreenShots hook, before the game's function).
void GpuMenuShotProbeAhead(void* viewport)
{
    BuffersAheadStep(viewport);  // GpuMenuShotBuffersAhead (firstbuild): behind a loading screen, its own key
    if (!viewport || !g_probeAheadKey.load(std::memory_order_relaxed)) return;  // the cheap exit first
    GpuMenuShotProbeAheadView v;
    v.keyOn = true;
    v.installed = g_installed;
    v.mode = GpuMenuShotMode();
    const uint64_t now = Ticks();
    v.sinceLastMs = g_probeAheadLast ? Ms(now - g_probeAheadLast) : 1e9;
    if (!v.installed || v.mode == 0 || v.sinceLastMs < kProbeAheadSoonMs) return;
    if (!g_probePlaySeen) {  // review S2-1: not before the session's first loading screen has ended
        int32_t named = 0, fmode = 0;
        if (!ReadMenuFreeze(&named, &fmode)) return;  // not known: no probe ahead (the first menu is declined as without the key)
        if (named == 0 && fmode == 1) g_probeLoadSeen = true;
        else if (g_probeLoadSeen) g_probePlaySeen = true;
        if (!g_probePlaySeen) return;
    }
    v.playSeen = true;
    if (g_setupState < 0) {  // review S3-1: the undecided gate at most every 250 ms from here
        if (g_probeSetupTry && Ms(now - g_probeSetupTry) < kProbeAheadSoonMs) return;
        g_probeSetupTry = now;
    }
    v.setup = SetupDecide();
    v.inTakeover = t_active;
    v.svcIdle = SvcState() == 0;
    v.jobsIdle = true;
    for (int i = 0; i < kJobs; ++i) {
        const int st = g_jobs[i].state.load(std::memory_order_acquire);
        if (st == 1 || st == 2) v.jobsIdle = false;
    }
    v.formatKnown = g_bbFormat.load(std::memory_order_relaxed) >= 0;
    v.wanted = g_probeWanted.load(std::memory_order_relaxed);
    if (GpuMenuShotProbeAheadRule(v)) return;
    g_probeAheadLast = now;
    g_probeWanted.store(true, std::memory_order_relaxed);
    if (void* const probe = GpuMenuShotProbeMarker())
        if (SaveThumbProbe(viewport, probe)) s_probeAhead.fetch_add(1, std::memory_order_relaxed);
}

int GpuMenuShotMode()
{
    if (!g_installed) return 0;
    const int m = g_mode.load(std::memory_order_relaxed);
    return m == 3 && s_compares.load(std::memory_order_relaxed) >= kCompareShots ? 1 : m;
}

uint8_t* GpuMenuShotHandlerFn() { return g_installed ? g_sites.handler : nullptr; }

bool GpuMenuShotSkipResize(int32_t srcW, int32_t srcH, int32_t dstW, int32_t dstH, bool linear)
{
    if (!t_active || linear || srcW != dstW || srcH != dstH) return false;
    s_skipResize.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// Game thread, from save_thumb's takeover (the backdrop handler bound): 0 = not taken (the caller continues the game's
// way); otherwise the job index + 1, ready for GpuMenuShotEnqueue.
int GpuMenuShotPrepare(int32_t x0, int32_t y0, int32_t w, int32_t h, bool hdr, const char** why)
{
    const int mode = GpuMenuShotMode();
    *why = nullptr;
    if (!mode) { *why = "off"; return 0; }
    // gh54: not on an Intel GPU or with a third-party swap-chain / frame-generation layer (decided once, logged once).
    SetupDecide();
    if (g_setupState == 1) { *why = kSetupWhy; return 0; }
    if (g_bbFormat.load(std::memory_order_relaxed) != kPfA2B10G10R10 || g_bbW.load() < x0 + w || g_bbH.load() < y0 + h) {
        g_probeWanted.store(true, std::memory_order_relaxed);
        *why = g_bbFormat.load() < 0 ? "the back buffer not seen yet (probe queued)" : "the back buffer is not R10G10B10A2 at this size (probe queued)";
        return 0;
    }
    if (Ms(Ticks() - g_lastGtFrameTicks.load(std::memory_order_relaxed)) > 1000.0) {
        *why = "MenuOpenFlashFix's per-frame ProcessScreenShots hook is not running (the service's picture could not be delivered)";
        return 0;
    }
    // Gates, all before any resource is touched: nothing of ours in flight anywhere.
    if (SvcState() != 0) { *why = "the previous service picture is not delivered yet"; return 0; }
    for (int i = 0; i < kJobs; ++i) {
        const int st = g_jobs[i].state.load(std::memory_order_acquire);
        if (st == 1 || st == 2) {
            if (Ms(Ticks() - g_jobs[i].tGt) > 5000.0) SwitchOff("a job did not reach the RHI thread within 5 s");
            *why = "an earlier job still in flight";
            return 0;
        }
    }
    // The GPU has finished everything we recorded: the trigger's fence comes after our commands in the stream (EnqueueCopy:
    // copy (+ ours), transition, WriteGPUFence). So buffers and table blocks may be reused or released.
    if (void* const trigger = g_trigger.load(std::memory_order_acquire)) {
        void* const fence = *reinterpret_cast<void**>(static_cast<uint8_t*>(trigger) + kReadbackFence);
        if (fence && (*reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(fence) + kFencePending) != 0 ||
                      !VSlot<bool (*)(void*)>(fence, kFencePoll)(fence))) {
            *why = "the GPU has not finished the previous menu screenshot yet";
            return 0;
        }
    }
    if (NoHdrTables(hdr)) { *why = "no HDR tables"; return 0; }
    if (const char* e = EnsureResources(w, h, mode)) { *why = e; return 0; }
    g_bufAheadMade = false;  // GpuMenuShotBuffersAhead's pair (if any) is in use from here: the takeover's own
    if (NoHdrTables(hdr)) { *why = "no HDR tables"; return 0; }
    const uint32_t k = g_nextJob.fetch_add(1, std::memory_order_relaxed) % kJobs;
    Job& j = g_jobs[k];
    for (int i = 0; i < 4; ++i) j.textures[i] = j.outTex[i] = nullptr;
    j.textureCount = 0;
    j.handlerCount = 0;
    j.w = w; j.h = h; j.x0 = x0; j.y0 = y0;
    j.hdr = hdr;
    j.mode = mode;
    j.bbTex = nullptr;
    j.inBuf = g_inBuf;
    j.outBuf = g_outBuf;
    j.readback = g_readback;
    j.readbackMap = g_readbackMap;
    j.pitchIn = g_pitchIn;
    j.pitchOut = g_pitchOut;
    // The tables for this job's block (the GPU is idle, see above): the route's, then HdrMenuBackground's byte table if the
    // handler would apply it now.
    j.post = HdrMenuBackgroundShotTable(j.postTable);
    if (!j.post)
        for (int i = 0; i < 256; ++i) j.postTable[i] = static_cast<uint8_t>(i);
    uint32_t* const blk = g_lutMap + static_cast<size_t>(k) * kLutUints;
    memcpy(blk, hdr ? g_tabHdr : g_tabSdr, sizeof g_tabSdr);
    for (int i = 0; i < 256; ++i) blk[3072 + i] = j.postTable[i];
    j.tGt = Ticks();
    j.state.store(0, std::memory_order_relaxed);
    return static_cast<int>(k) + 1;
}


// Game thread: the service's handlers (checked by the caller to be the backdrop handler), kept for the fallback.
void GpuMenuShotSetHandlers(int job, const uint64_t* weak, const int32_t* adj, int n)
{
    Job& j = g_jobs[job - 1];
    j.handlerCount = n < 0 ? 0 : (n > 4 ? 4 : n);
    j.leftovers = 0;
    for (int i = 0; i < j.handlerCount; ++i) { j.handlerWeak[i] = weak[i]; j.handlerAdj[i] = adj[i]; }
}

int GpuMenuShotLayerSeen() { return !g_layerScanned ? -1 : g_layer ? 1 : 0; }
// A reading of its own for another fix (LoadingScreenKeepsMoving): the decision above is not made or changed by it.
bool GpuMenuShotReadLayers(const char** layer, char* detail, size_t detailSize) { return ScanLayers(layer, detail, detailSize); }
uint8_t* GpuMenuShotServiceFn() { return g_installed ? g_sites.service : nullptr; }
const uint8_t* GpuMenuShotServiceDelegate() { return g_installed ? g_sites.serviceDelegate : nullptr; }
bool GpuMenuShotIsAdjustingExec(const uint8_t* exec) { return g_installed && exec == g_sites.execAdj; }
bool GpuMenuShotSkipping() { return t_active; }

// Game thread: the service's handlers run inside (placeholder picture: ImageResize skipped); the textures they make are kept.
// Returns the number of textures (0: nothing to draw; > 4: too many, the job is not drawn).
void GpuMenuShotBeginCapture(int job)
{
    t_job = &g_jobs[job - 1];
    t_job->textureCount = 0;
    g_lastGiven = false;
    t_active = true;
}
int GpuMenuShotEndCapture()
{
    t_active = false;
    int n = t_job ? t_job->textureCount : 0;
    const bool forced = false;
    const char* const forcedWhy = "";
    if (t_job && (n > 4 || forced)) {
        // Not drawn by the GPU: the handlers get the read-back picture at its delivery (GpuMenuShotGameThreadFrame).
        Log("[gpushot] game thread: %s: the handlers get the read-back picture instead", n > 4 ? "more than 4 textures" : forcedWhy);
        t_job->textureCount = 0;
        t_job->state.store(4, std::memory_order_release);
        s_failed.fetch_add(1, std::memory_order_relaxed);
        n = 0;
    }
    t_job = nullptr;
    return n;
}

namespace {
using ArrayCopyFn = void (*)(void* dst, const void* src);
// Any thread: an array that was not taken over, its memory back to the game's allocator (FMemory::Free). The game's copy of an
// empty array would not do: it keeps the memory (exe+0xDE6340 only grows).
void FreePicture(ScriptArray* p)
{
    if (!p) return;
    if (p->data) reinterpret_cast<void (*)(void*)>(g_st.engineFree)(p->data);
    delete p;
}
}  // namespace

// Game thread: the service now waits for its picture (delivered by GpuMenuShotGameThreadFrame once read back). Returns the
// generation the helper hands the picture over with.
uint32_t GpuMenuShotServiceArm(int job, uint64_t weak, int32_t adj, void* weakGet, int32_t w, int32_t h)
{
    FreePicture(g_svc.picture.exchange(nullptr));
    g_svc.weak = weak;
    g_svc.adj = adj;
    g_svc.weakGet = weakGet;
    g_svc.w = w;
    g_svc.h = h;
    g_svc.job = job;
    g_svc.tArm = Ticks();
    g_svc.obj = nullptr;
    g_svc.handle = 0;
    if (uint8_t* const o = reinterpret_cast<uint8_t* (*)(const void*)>(weakGet)(&g_svc.weak)) {
        g_svc.obj = o + adj;
        g_svc.handle = *reinterpret_cast<uint64_t*>(g_svc.obj + kSvcHandle);
    }
    const uint32_t gen = ++g_svcGen & 0xFFFFFF;
    g_svc.word.store(static_cast<uint64_t>(gen) << 8 | 1, std::memory_order_release);
    return gen;
}

// SaveThumbnailAsync's helper: the read-back picture (unfiltered, alpha 255, what the game's broadcast would have passed),
// copied here into an array of the game's, by the game's own copy into an empty array (what the game thread did before, so the
// same bytes, count and capacity); pixels stay the caller's. Only for the armed generation.
void GpuMenuShotServicePixels(uint32_t gen, const uint32_t* pixels, int32_t w, int32_t h)
{
    if (!pixels) return;
    uint64_t expect = static_cast<uint64_t>(gen) << 8 | 1;
    if (g_svc.word.load(std::memory_order_acquire) != expect || w != g_svc.w || h != g_svc.h) return;
    ScriptArray* const own = new ScriptArray{nullptr, 0, 0};
    const ScriptArray arr{const_cast<uint32_t*>(pixels), w * h, w * h};
    reinterpret_cast<ArrayCopyFn>(g_sites.arrayCopy)(own, &arr);
    g_svc.picture.store(own, std::memory_order_release);
    if (!g_svc.word.compare_exchange_strong(expect, static_cast<uint64_t>(gen) << 8 | 2, std::memory_order_acq_rel)) {
        // Dropped meanwhile: whoever gets the pointer back frees it (exactly one owner).
        FreePicture(g_svc.picture.exchange(nullptr));
    }
}

namespace {
using WeakGetFn2 = uint8_t* (*)(const void* weak);
using BroadcastFn = void (*)(void* delegate, int32_t w, int32_t h, const void* pixels);
void ReleaseService()
{
    uint64_t cur = g_svc.word.load(std::memory_order_acquire);
    while (!g_svc.word.compare_exchange_weak(cur, cur & ~uint64_t{0xFF}, std::memory_order_acq_rel)) {}
    FreePicture(g_svc.picture.exchange(nullptr));
}
void DropService(const char* why)
{
    ReleaseService();
    s_svcDropped.fetch_add(1, std::memory_order_relaxed);
    Log("[gpushot] the service's picture not delivered: %s", why);
}
void DeliverService();
}  // namespace

// Game thread, every frame (MenuOpenFlashFix's ProcessScreenShots hook, before the game's): the service's picture, and the
// fallback for a job that was not drawn by the GPU (its handlers are called again with the real picture, as the game's
// handler is called: a stock texture, some frames later).
void GpuMenuShotGameThreadFrame()
{
    const uint64_t now = Ticks();
    const uint64_t prev = g_lastGtFrameTicks.exchange(now, std::memory_order_relaxed);
    s_gtFrames.fetch_add(1, std::memory_order_relaxed);
    SpareFrame(prev ? now - prev : 0);  // GpuMenuShotSpare: let go when off, made in a calm frame
    BufCalmFrame(prev ? now - prev : 0);  // GpuMenuShotBuffersAhead: the calm frames of play
    UpScreenTick();                     // the arrival rule behind a loading screen (spare's pool, GpuMenuShotBuffersAhead's pair)
    DeliverService();
}

namespace {
void DeliverService()
{
    const int st = SvcState();
    if (st == 0) return;
    const double age = Ms(Ticks() - g_svc.tArm);
    if (st == 1) {
        if (age > 3000.0) DropService("no read-back after 3 s");
        return;
    }
    // The job's own outcome first (the read-back can be ready before the RHI thread recorded the GPU pass).
    const Job& job = g_jobs[g_svc.job - 1];
    const int js = job.state.load(std::memory_order_acquire);
    if ((js == 1 || js == 2) && age <= 3000.0) return;
    const bool reServe = js == 4 || js == 1 || js == 2;
    const uint64_t weak = g_svc.weak;
    uint8_t* const o = reinterpret_cast<WeakGetFn2>(g_svc.weakGet)(&weak);
    if (!o) { DropService("the service object is gone"); return; }
    uint8_t* const svc = o + g_svc.adj;
    if (!svc[kSvcCaptured]) { DropService("the menu closed first (the game empties the picture then)"); return; }
    if (svc != g_svc.obj || *reinterpret_cast<uint64_t*>(svc + kSvcHandle) != g_svc.handle) { DropService("a new capture began"); return; }
    if (*reinterpret_cast<int32_t*>(svc + kSvcW) != g_svc.w || *reinterpret_cast<int32_t*>(svc + kSvcH) != g_svc.h ||
        *reinterpret_cast<int32_t*>(svc + kSvcPicture + 8) != 0) {
        DropService("the service holds another picture");
        return;
    }
    const uint64_t t0 = Ticks();
    ScriptArray* const own = g_svc.picture.load(std::memory_order_acquire);
    auto* const dst = reinterpret_cast<ScriptArray*>(svc + kSvcPicture);
    const bool taken = !dst->data && !dst->max;  // expected: the game empties the array when the menu closes
    if (taken) {
        *dst = *own;
        *own = {nullptr, 0, 0};
    } else {
        reinterpret_cast<ArrayCopyFn>(g_sites.arrayCopy)(dst, own);  // memory kept in it: the game's copy, as before
    }
    // Handlers that asked meanwhile (bound, not called: the game's cached path found no picture) get it now, as the
    // game's cached path gives it.
    int bound = 0;
    const uint8_t* const list = *reinterpret_cast<uint8_t* const*>(svc + kSvcHandlers);
    const int32_t num = *reinterpret_cast<const int32_t*>(svc + kSvcHandlers + 8);
    for (int32_t i = 0; i < num; ++i)
        if (*reinterpret_cast<const int32_t*>(list + 16ll * i + 8) != 0 && *reinterpret_cast<void* const*>(list + 16ll * i)) ++bound;
    // The leftover save bindings held out of the placeholder call (shot130q) are bound too: they get the picture here,
    // each only if the rule still holds (rev130s SF-1). One that fails now (a save began in between, a high-resolution
    // screenshot was set up) is held out of this call too: the game called it before that change, and the change
    // overwrites or keeps what that call did (a new save resets the holder; the setup's values stay).
    int leftovers = 0;
    GpuMenuShotHeld changed{};
    const char* changedWhy = nullptr;
    for (int32_t i = 0; i < num; ++i) {
        uint8_t* const inst = *reinterpret_cast<uint8_t* const*>(list + 16ll * i);
        if (*reinterpret_cast<const int32_t*>(list + 16ll * i + 8) == 0 || !inst) continue;
        bool held = false;
        for (int k = 0; k < job.leftovers && !held; ++k) held = job.leftoverInst[k] == inst;
        if (!held) continue;
        ++leftovers;
        const char* why = nullptr;
        if (!GpuMenuShotLeftover(*reinterpret_cast<uint8_t* const*>(inst + kInstanceFn),
                                 *reinterpret_cast<uint8_t* const*>(inst + kInstanceObject), true, &why)) {
            GpuMenuShotHeldAdd(changed, inst);  // never more than the takeover held
            changedWhy = why;
        }
    }
    if (bound) {
        GpuMenuShotHeldSwap(changed, true);
        reinterpret_cast<BroadcastFn>(g_sites.broadcast)(svc + kSvcHandlers, g_svc.w, g_svc.h, svc + kSvcPicture);
        GpuMenuShotHeldSwap(changed, false);
        s_svcLate.fetch_add(static_cast<uint64_t>(bound - leftovers), std::memory_order_relaxed);
    }
    int reServed = 0;
    if (reServe) {
        // The job was not drawn: its handlers (the backdrop handler, checked at the takeover) made a texture with the
        // placeholder; called again with the real picture they make the game's texture and set it, as at a cached request.
        using HandlerFn2 = void (*)(void* obj, int32_t w, int32_t h, const void* pixels);
        for (int i = 0; i < job.handlerCount; ++i) {
            const uint64_t hw = job.handlerWeak[i];
            uint8_t* const ho = reinterpret_cast<WeakGetFn2>(g_svc.weakGet)(&hw);
            if (!ho) continue;
            reinterpret_cast<HandlerFn2>(g_sites.handler)(ho + job.handlerAdj[i], g_svc.w, g_svc.h, svc + kSvcPicture);
            ++reServed;
        }
    }
    ReleaseService();
    s_svcDelivered.fetch_add(1, std::memory_order_relaxed);
    Log("[gpushot] the service's %dx%d picture delivered on the game thread %.1f ms after the screenshot (%.2f ms, %s)%s%s", g_svc.w,
        g_svc.h, Ms(t0 - g_svc.tArm), Ms(Ticks() - t0), taken ? "taken over" : "copied: the service kept memory", bound > leftovers ? ", late requesters served from it" : "",
        reServe ? ", FALLBACK: the job was not drawn by the GPU" : "");
    if (bound > leftovers) Log("[gpushot]   %d handler(s) had asked meanwhile (the game would have served them at once)", bound - leftovers);
    if (leftovers > changed.n)
        Log("[gpushot]   %d leftover save binding(s) given the picture (the game calls them with the screenshot)", leftovers - changed.n);
    if (changed.n) Log("[gpushot]   %d leftover save binding(s) not given it: %s since the screenshot", changed.n, changedWhy ? changedWhy : "?");
    if (reServe) Log("[gpushot]   fallback: %d of %d handler(s) called again with the real picture (job state %d)", reServed, job.handlerCount, js);
}
}  // namespace

// Self-test: the delivery with a made-up service, array copy and weak look-up (no game code runs). Returns a bit per failed case.
namespace {
uint8_t t_svcObj[0x3B0];
std::atomic<int> t_copies{0}, t_frees{0};
int t_casts = 0, t_handlerCalls = 0;
int t_inCopy = 0;  // what the game thread does while the copy runs (1 = drops the picture, 2 = a new capture is armed)
bool t_gone = false, t_heldOut = false, t_handlerRight = false;
uint32_t t_castFirst = 0;
uint8_t t_inst[0x28];  // a held-out save binding's delegate instance
void TestCopy(void* d, const void* s)
{
    auto* const a = static_cast<ScriptArray*>(d);  // as the game's: grows only
    const auto* const b = static_cast<const ScriptArray*>(s);
    a->num = b->num;
    if (b->num > a->max) { a->max = b->num + 3; a->data = realloc(a->data, static_cast<size_t>(a->max) * 4); }
    if (b->num) { memcpy(a->data, b->data, static_cast<size_t>(b->num) * 4); ++t_copies; }
    const int during = t_inCopy;
    t_inCopy = 0;
    if (during == 1) ReleaseService();
    if (during == 2) GpuMenuShotServiceArm(1, 0, 0, g_svc.weakGet, g_svc.w, g_svc.h);
}
void TestFree(void* p) { free(p); ++t_frees; }
uint8_t* TestWeak(const void*) { return t_gone ? nullptr : t_svcObj; }
void TestCast(void*, int32_t, int32_t, const void* picture)
{
    ++t_casts;
    t_castFirst = *static_cast<const uint32_t*>(static_cast<const ScriptArray*>(picture)->data);
    t_heldOut = *reinterpret_cast<void**>(t_inst + kInstanceFn) == reinterpret_cast<void*>(&LeftoverHeldOut);
}
void TestHandler(void* obj, int32_t w, int32_t h, const void* picture)
{
    ++t_handlerCalls;
    const auto* const a = static_cast<const ScriptArray*>(picture);
    t_handlerRight = obj == t_svcObj + 8 && a->data && a->num == w * h;
}
// Two threads: the helper hands a picture over while the game thread drops it.
struct TestRace { const uint32_t* px; int32_t w, h; std::atomic<uint32_t> gen{0}, done{0}; std::atomic<bool> stop{false}; };
DWORD WINAPI TestRaceHelper(void* p)
{
    auto* const r = static_cast<TestRace*>(p);
    for (uint32_t last = 0; !r->stop.load(std::memory_order_acquire);) {
        const uint32_t gen = r->gen.load(std::memory_order_acquire);
        if (gen == last) { YieldProcessor(); continue; }
        GpuMenuShotServicePixels(gen, r->px, r->w, r->h);
        last = gen;
        r->done.store(gen, std::memory_order_release);
    }
    return 0;
}
}  // namespace
int GpuMenuShotDeliveryTest()
{
    uint8_t* const copyWas = g_sites.arrayCopy;
    uint8_t* const castWas = g_sites.broadcast;
    g_sites.arrayCopy = reinterpret_cast<uint8_t*>(&TestCopy);
    g_sites.broadcast = reinterpret_cast<uint8_t*>(&TestCast);
    void* const freeWas = g_st.engineFree;
    g_st.engineFree = reinterpret_cast<void*>(&TestFree);
    uint8_t* const handlerWas = g_sites.handler;
    g_sites.handler = reinterpret_cast<uint8_t*>(&TestHandler);
    const int jobWas = g_jobs[0].state.load(), heldWas = g_jobs[0].leftovers, handlersWas = g_jobs[0].handlerCount;
    const int32_t adjWas = g_jobs[0].handlerAdj[0];
    uint8_t* const instWas = g_jobs[0].leftoverInst[0];
    g_jobs[0].state.store(3);
    g_jobs[0].leftovers = 0;
    constexpr int32_t w = 6, h = 4;
    uint32_t px[w * h];
    for (int i = 0; i < w * h; ++i) px[i] = 0xFF000000u | static_cast<uint32_t>(i * 77);
    auto* const pic = reinterpret_cast<ScriptArray*>(t_svcObj + kSvcPicture);
    uint64_t handler[2] = {1, 3};
    auto arm = [&] {
        if (pic->data) free(pic->data);
        memset(t_svcObj, 0, sizeof t_svcObj);
        t_svcObj[kSvcCaptured] = 1;
        *reinterpret_cast<int32_t*>(t_svcObj + kSvcW) = w;
        *reinterpret_cast<int32_t*>(t_svcObj + kSvcH) = h;
        *reinterpret_cast<uint64_t*>(t_svcObj + kSvcHandle) = 7;
        t_copies = 0;
        t_frees = 0;
        t_casts = t_handlerCalls = 0;
        return GpuMenuShotServiceArm(1, 0, 0, reinterpret_cast<void*>(&TestWeak), w, h);
    };
    auto same = [&] { return pic->num == w * h && pic->max == w * h + 3 && pic->data && memcmp(pic->data, px, sizeof px) == 0; };
    int bad = 0;
    uint32_t gen = arm();
    DeliverService();
    if (SvcState() != 1 || pic->data) bad |= 1;                                       // not read back yet: waits
    GpuMenuShotServicePixels(gen, px, w, h);
    void* const made = g_svc.picture.load() ? g_svc.picture.load()->data : nullptr;
    if (SvcState() != 2 || t_copies != 1 || pic->data) bad |= 2;                      // the copy is made in the helper's call, the service untouched
    DeliverService();
    if (!same() || pic->data != made || t_copies != 1 || t_frees || SvcState() || g_svc.picture.load()) bad |= 4;  // the pointer taken over, no copy
    gen = arm();
    GpuMenuShotServicePixels(gen - 1, px, w, h);
    if (SvcState() != 1 || t_copies) bad |= 8;                                        // another capture's picture: not even copied
    GpuMenuShotServicePixels(gen, px, w, h);
    t_svcObj[kSvcCaptured] = 0;
    DeliverService();
    if (pic->data || SvcState() || t_frees != 1 || g_svc.picture.load()) bad |= 16;   // the menu closed first: given back, nothing shown
    gen = arm();
    GpuMenuShotServicePixels(gen, px, w, h);
    *reinterpret_cast<uint64_t*>(t_svcObj + kSvcHandle) = 8;
    DeliverService();
    if (pic->data || t_frees != 1) bad |= 32;                                         // a new capture began
    gen = arm();
    GpuMenuShotServicePixels(gen, px, w, h);
    t_gone = true;
    DeliverService();
    t_gone = false;
    if (pic->data || t_frees != 1) bad |= 64;                                         // the service is gone
    gen = arm();
    GpuMenuShotServicePixels(gen, px, w, h);
    pic->data = malloc(4), pic->max = 1;
    DeliverService();
    if (!same() || t_copies != 2 || t_frees != 1) bad |= 128;                         // memory kept in the array: the game's copy, ours given back
    gen = arm();
    *reinterpret_cast<void**>(t_svcObj + kSvcHandlers) = handler;
    *reinterpret_cast<int32_t*>(t_svcObj + kSvcHandlers + 8) = 1;
    GpuMenuShotServicePixels(gen, px, w, h);
    DeliverService();
    if (!same() || t_casts != 1 || t_castFirst != px[0]) bad |= 256;                  // someone asked meanwhile: called with the picture in place
    gen = arm();
    GpuMenuShotServicePixels(gen, px, w, h);
    arm();
    if (SvcState() != 1 || g_svc.picture.load() || t_frees != 1) bad |= 512;          // armed again before the delivery: the old one given back
    ReleaseService();
    gen = arm();
    t_inCopy = 1;
    GpuMenuShotServicePixels(gen, px, w, h);
    DeliverService();
    if (SvcState() || pic->data || t_copies != 1 || t_frees != 1 || g_svc.picture.load()) bad |= 1024;  // dropped while the copy runs: the helper gives it back
    gen = arm();
    t_inCopy = 2;
    GpuMenuShotServicePixels(gen, px, w, h);
    if (SvcState() != 1 || t_copies != 1 || t_frees != 1 || g_svc.picture.load()) bad |= 2048;  // a new capture while the copy runs: still waits for its own
    ReleaseService();
    gen = arm();
    g_jobs[0].state.store(4);
    g_jobs[0].handlerCount = 1;
    g_jobs[0].handlerAdj[0] = 8;
    GpuMenuShotServicePixels(gen, px, w, h);
    DeliverService();
    if (!same() || t_handlerCalls != 1 || !t_handlerRight || SvcState()) bad |= 4096;  // not drawn by the GPU: the handler called again with the picture in place
    g_jobs[0].state.store(3);
    g_jobs[0].handlerCount = 0;
    gen = arm();
    memset(t_inst, 0, sizeof t_inst);
    void* const instFn = t_svcObj;  // any function that is not the game's save callback: the rule says no
    *reinterpret_cast<void**>(t_inst + kInstanceFn) = instFn;
    handler[0] = reinterpret_cast<uint64_t>(t_inst);
    *reinterpret_cast<void**>(t_svcObj + kSvcHandlers) = handler;
    *reinterpret_cast<int32_t*>(t_svcObj + kSvcHandlers + 8) = 1;
    g_jobs[0].leftovers = 1;
    g_jobs[0].leftoverInst[0] = t_inst;
    GpuMenuShotServicePixels(gen, px, w, h);
    DeliverService();
    if (!same() || t_casts != 1 || !t_heldOut || *reinterpret_cast<void**>(t_inst + kInstanceFn) != instFn) bad |= 8192;  // a save binding that changed: held out of the call, then as it was
    g_jobs[0].leftovers = 0;
    {
        TestRace race{px, w, h};
        arm();
        ReleaseService();
        int wrong = 0;
        if (HANDLE t = CreateThread(nullptr, 0, &TestRaceHelper, &race, 0, nullptr)) {
            for (int i = 0; i < 2000; ++i) {
                const uint32_t g = GpuMenuShotServiceArm(1, 0, 0, reinterpret_cast<void*>(&TestWeak), w, h);
                race.gen.store(g, std::memory_order_release);
                for (int k = i % 97; k > 0; --k) YieldProcessor();
                ReleaseService();
                while (race.done.load(std::memory_order_acquire) != g) SwitchToThread();
                if (SvcState() || g_svc.picture.load()) ++wrong;
            }
            race.stop.store(true, std::memory_order_release);
            WaitForSingleObject(t, INFINITE);
            CloseHandle(t);
        } else wrong = 1;
        if (wrong || t_copies == 0 || t_copies != t_frees) bad |= 16384;                                // dropped at any moment of the hand-over: copies were made, every one given back once
    }
    if (pic->data) free(pic->data);
    memset(t_svcObj, 0, sizeof t_svcObj);
    g_jobs[0].state.store(jobWas);
    g_jobs[0].leftovers = heldWas;
    g_jobs[0].handlerCount = handlersWas;
    g_jobs[0].handlerAdj[0] = adjWas;
    g_jobs[0].leftoverInst[0] = instWas;
    g_sites.handler = handlerWas;
    g_sites.arrayCopy = copyWas;
    g_sites.broadcast = castWas;
    g_st.engineFree = freeWas;
    return bad;
}

// Game thread, mode 2: after the game's own read (SDR FColor, before ProcessScreenShots' alpha loop), compare with the GPU result.

// Game thread: the marker for job (1-based) to pass to ReadPixels; the job is then in flight.
void* GpuMenuShotMarker(int job)
{
    g_jobs[job - 1].state.store(1, std::memory_order_release);
    return &g_markers[job - 1];
}

// A probe marker: the next ReadSurfaceCommand for it only records the back buffer's format and size.
ScriptArray g_probeMarker{nullptr, 0, 0};
Job g_probeJob;
void* GpuMenuShotProbeMarker()
{
    if (!g_probeWanted.exchange(false)) return nullptr;
    g_probeJob.mode = -1;
    return &g_probeMarker;
}

bool GpuMenuShotIsMarker(const void* outData)
{
    if (outData == &g_probeMarker) return true;
    for (int k = 0; k < kJobs; ++k)
        if (outData == &g_markers[k]) return true;
    return false;
}

// Render thread: our ReadSurfaceCommand (in place of the read).
void GpuMenuShotRenderThread(void** ctx, void* cmdList)
{
    if (ctx[1] == &g_probeMarker) {
        (void)RenderThreadJob(&g_probeJob, ctx, cmdList);
        // logged when it changes (the probe ahead repeats every 2 s; mapbuild13)
        static std::atomic<int64_t> lastLogged{INT64_MIN};
        const int64_t seen = (static_cast<int64_t>(g_bbFormat.load() & 0xFFFF) << 48) | (static_cast<int64_t>(g_bbW.load() & 0xFFFFFF) << 24) |
                             static_cast<int64_t>(g_bbH.load() & 0xFFFFFF);
        if (g_bbFormat.load() >= 0 && lastLogged.exchange(seen) != seen)  // not before a back buffer was read (main menu start)
            Log("[gpushot] back buffer: format %d, %dx%d", g_bbFormat.load(), g_bbW.load(), g_bbH.load());
        return;
    }
    Job* j = nullptr;
    for (int k = 0; k < kJobs; ++k)
        if (ctx[1] == &g_markers[k]) j = &g_jobs[k];
    if (!j) return;
    j->tRt = Ticks();
    const int r = RenderThreadJob(j, ctx, cmdList);
    if (r != 0) {
        Log("[gpushot] render thread: %s: this menu screenshot is not drawn by the GPU pass (its handlers get the read-back picture)",
            r == 1 ? "the back buffer changed (format / size)"
                   : "the back buffer or the new texture is not as expected");
        s_failed.fetch_add(1, std::memory_order_relaxed);
        j->state.store(4, std::memory_order_release);
        if (r == 2) SwitchOff("unexpected state on the render thread");
    }
}

// Game thread, modes 2/3, after the game's own synchronous read (which waited for the GPU): compare. ref = the game's
// FColor picture (alpha 255). Returns true when identical.
bool GpuMenuShotVerify(int job, const uint32_t* ref, int32_t w, int32_t h)
{
    Job& j = g_jobs[job - 1];
    if (j.state.load(std::memory_order_acquire) != 3 || !j.readbackMap) {
        Log("[gpushot] verify: the GPU pass did not run (state %d)", j.state.load());
        s_verifyBad.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    D3D12_RANGE all{0, static_cast<SIZE_T>(j.pitchOut) * h};
    D3D12_RANGE none{0, 0};
    void* p = nullptr;
    if (FAILED(j.readback->Map(0, &all, &p))) {
        Log("[gpushot] compare: the read-back buffer could not be mapped");
        s_verifyBad.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    const size_t n = static_cast<size_t>(w) * h;
    uint32_t* const expect = static_cast<uint32_t*>(VirtualAlloc(nullptr, n * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!expect) {
        j.readback->Unmap(0, &none);  // rev130n GN-3: every Map has its Unmap
        Log("[gpushot] compare: no memory for the expected picture");
        s_verifyBad.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    BoxFilter2x2(w, h, ref, expect, true);  // fix 10's filter (identical to the game's ImageResize at the same size)
    if (j.post)  // HdrMenuBackground's conversion of the resized picture, as its wrapper does it (colour bytes only)
        for (size_t i = 0; i < n; ++i) {
            uint8_t* const q = reinterpret_cast<uint8_t*>(expect + i);
            q[0] = j.postTable[q[0]];
            q[1] = j.postTable[q[1]];
            q[2] = j.postTable[q[2]];
        }
    size_t diffs = 0, first = n;
    uint32_t fe = 0, fg = 0;
    int maxDiff = 0;  // the largest difference of one colour (or alpha) byte between the game's picture and ours
    for (int32_t y = 0; y < h; ++y) {
        const uint32_t* const g = reinterpret_cast<const uint32_t*>(j.readbackMap + static_cast<size_t>(y) * j.pitchOut);
        const uint32_t* const e = expect + static_cast<size_t>(y) * w;
        if (memcmp(g, e, static_cast<size_t>(w) * 4) == 0) continue;
        for (int32_t x = 0; x < w; ++x)
            if (g[x] != e[x]) {
                if (first == n) { first = static_cast<size_t>(y) * w + x; fe = e[x]; fg = g[x]; }
                ++diffs;
                for (int c = 0; c < 4; ++c) {
                    const int d = static_cast<int>((g[x] >> (8 * c)) & 0xFF) - static_cast<int>((e[x] >> (8 * c)) & 0xFF);
                    if (d > maxDiff) maxDiff = d;
                    if (-d > maxDiff) maxDiff = -d;
                }
            }
    }
    const uint64_t done = s_compares.fetch_add(1, std::memory_order_relaxed) + 1;
    FreeOwnCode(expect);
    j.readback->Unmap(0, &none);
    if (diffs == 0) {
        s_verifyOk.fetch_add(1, std::memory_order_relaxed);
        Log("[gpushot] compare %llu (mode %d, %s%s): %dx%d backdrop identical to the game's (every byte; max channel difference 0)",
            static_cast<unsigned long long>(done), j.mode, j.hdr ? "HDR10" : "SDR", j.post ? ", HdrMenuBackground table" : "", w, h);
    } else {
        s_verifyBad.fetch_add(1, std::memory_order_relaxed);
        Log("[gpushot] COMPARE %llu MISMATCH (mode %d, %s%s): %dx%d, %zu pixels differ, max channel difference %d, first at (%zu, %zu): "
            "game %08X, GPU %08X", static_cast<unsigned long long>(done), j.mode, j.hdr ? "HDR10" : "SDR",
            j.post ? ", HdrMenuBackground table" : "", w, h, diffs, maxDiff, first % static_cast<size_t>(w), first / static_cast<size_t>(w),
            fe, fg);
    }
    if (j.mode == 3 && done == kCompareShots)
        Log("[gpushot] compare finished: %llu identical, %llu different (GpuMenuShot now works as 1)",
            static_cast<unsigned long long>(s_verifyOk.load()), static_cast<unsigned long long>(s_verifyBad.load()));
    return diffs == 0;
}

void GpuMenuShotTaken(int job, uint64_t gtTicks)
{
    s_taken.fetch_add(1, std::memory_order_relaxed);
    s_gtTicks.fetch_add(gtTicks, std::memory_order_relaxed);
    const Job& j = g_jobs[job - 1];
    const char* const given = g_lastGiven ? " (placeholder texture made ahead)" : "";
    g_lastGiven = false;
    Log("[gpushot] menu screenshot %dx%d (%s route%s, mode %d, %d texture(s)) taken over: game thread %.2f ms%s%s", j.w, j.h,
        j.hdr ? "HDR" : "SDR", j.post ? ", HdrMenuBackground table" : "", j.mode, j.textureCount, Ms(gtTicks), given,
        j.leftovers ? " (leftover save binding(s) on the service: they get the picture with its delivery)" : "");
}

void GpuMenuShotDeclined(const char* why)
{
    s_declined.fetch_add(1, std::memory_order_relaxed);
    if (why == kSetupWhy) return;  // logged once when decided (gh54)
    Log("[gpushot] menu screenshot left to the game: %s", why ? why : "?");
}

void LogGpuMenuShotStats()
{
    if (!g_installed) return;
    const uint64_t sd = s_svcDelivered.exchange(0), sx = s_svcDropped.exchange(0), sl = s_svcLate.exchange(0);
    if (sd || sx || sl)
        Log("[gpushot] service pictures: %llu delivered on the game thread, %llu dropped, %llu late requesters served",
            static_cast<unsigned long long>(sd), static_cast<unsigned long long>(sx), static_cast<unsigned long long>(sl));
    {
        const uint64_t made = s_spareMade.exchange(0), given = s_spareGiven.exchange(0), letGo = s_spareLetGo.exchange(0),
                       none = s_spareNone.exchange(0), notZero = s_spareNotZero.exchange(0), ticks = s_spareMakeTicks.exchange(0);
        const uint64_t over = s_spareOver.exchange(0), inLoad = s_spareLoadMade.load(), inMenu = s_spareMenuMade.load();
        if (made || given || letGo || none || notZero)
            Log("[gpushot] spare placeholder texture since last report: %llu made ahead (%.2f ms each; since start %llu behind loading "
                "screens, %llu in menu frames), %llu handed out at a takeover, %llu let go, %llu takeovers without a spare, %llu refused "
                "(not zeros), %llu menu make frame(s) of 28 ms or more", static_cast<unsigned long long>(made),
                made ? Ms(ticks) / static_cast<double>(made) : 0.0, static_cast<unsigned long long>(inLoad), static_cast<unsigned long long>(inMenu),
                static_cast<unsigned long long>(given), static_cast<unsigned long long>(letGo), static_cast<unsigned long long>(none),
                static_cast<unsigned long long>(notZero), static_cast<unsigned long long>(over));
    }
    const uint64_t t = s_taken.exchange(0), r = s_recorded.exchange(0), d = s_declined.exchange(0), f = s_failed.exchange(0),
                   ok = s_verifyOk.load(), bad = s_verifyBad.load(), sk = s_skipResize.exchange(0), gt = s_gtTicks.exchange(0),
                   lo = s_leftoverShots.exchange(0);
    // Only when something happened since the last report (rev130n GN-1: the cumulative compare counts kept it repeating).
    static uint64_t lastOk = 0, lastBad = 0;
    const bool compared = ok != lastOk || bad != lastBad;
    lastOk = ok;
    lastBad = bad;
    if (t || r || d || f || sk || compared)
        Log("[gpushot] since last report: %llu taken over (game thread %.2f ms each), %llu recorded on the RHI thread, %llu left to the "
            "game, %llu failed, %llu resizes skipped; compares since start %llu identical, %llu different; %llu taken over with "
            "leftover save bindings; back buffer probed ahead %llu time(s) since start",
            static_cast<unsigned long long>(t), t ? Ms(gt) / static_cast<double>(t) : 0.0, static_cast<unsigned long long>(r),
            static_cast<unsigned long long>(d), static_cast<unsigned long long>(f), static_cast<unsigned long long>(sk),
            static_cast<unsigned long long>(ok), static_cast<unsigned long long>(bad), static_cast<unsigned long long>(lo),
            static_cast<unsigned long long>(s_probeAhead.load(std::memory_order_relaxed)));
}

// Self-test (spareup2 review S3-4): UpScreenStep, the behind-the-screen decision, driven frame by frame on made-up samples (MB).
// A bit per failed case (0 = all passed). Pure: g_ups is not touched.
int GpuMenuShotUpScreenTest()
{
    int fail = 0;
    const uint64_t MB = 1ull << 20;
    const char* why = nullptr;
    struct Drive {
        UpScreenState s;
        UpScreenIn in;
        double t = 0;
        UpScreenAct step(bool loading, bool up, uint64_t usedMB, const char** w, double dt = 20)
        {
            t += dt;
            in.nowMs = t;
            in.inLoading = loading;
            in.up = up;
            in.used = usedMB << 20;
            in.budget = usedMB ? 12600ull << 20 : 0;
            return UpScreenStep(s, in, w);
        }
    };
    const auto fresh = [&](Drive& d, uint64_t loadStart, uint64_t startMB) {
        d.in.loadStart = loadStart;
        d.in.pool = 32 * MB;
        return d.step(true, false, startMB, &why);
    };
    // 0: an interior entry (spareup-S1: the old place 9.5-10 GB at the screen's start, down ~2 GB after the area is in): requested
    //    once 3 samples did not rise; then watched: kept to 1 s after the fade-in
    {
        Drive d;
        UpScreenAct a = fresh(d, 100, 10000);
        UpScreenAct b = d.step(true, false, 9900, &why), c = d.step(true, true, 9800, &why), e = d.step(true, true, 7600, &why);
        UpScreenAct f = d.step(true, true, 7500, &why);  // 3 samples since the area was in, not rising, 2.5 GB under: 40 ms after it
        if (a != kUsNewScreen || b != kUsNone || c != kUsNone || e != kUsNone || f != kUsRequest) fail |= 1 << 0;
        d.s.phase = 1;  // the caller's answer 0
        d.s.pool = 32 * MB;
        UpScreenAct h = d.step(true, true, 7600, &why), i = d.step(false, false, 7700, &why), j = d.step(false, false, 7900, &why, 500);
        UpScreenAct k = d.step(false, false, 8000, &why, 600), l = d.step(false, false, 8000, &why);
        if (h != kUsNone || i != kUsFade || j != kUsNone || k != kUsEnd || l != kUsNone || d.s.maxAfter != 8000 * MB) fail |= 1 << 1;
    }
    // 2: an exit (spareup-S1: 5.8-6.5 GB at the area's arrival, rising 2.5-3.4 GB through the fade-in): never requested, refused
    //    when the window passes (review S1-1)
    {
        Drive d;
        fresh(d, 200, 6800);
        UpScreenAct last = kUsNone;
        int requests = 0;
        uint64_t used = 5800;
        for (int n = 0; n < 30 && last != kUsRefused; ++n, used += 120) {
            last = d.step(true, true, used, &why);
            requests += last == kUsRequest;
        }
        if (requests || last != kUsRefused || d.s.phase != 2 || d.t > 400) fail |= 1 << 2;
    }
    // 3: an exit standing still 1.26 GB under its highest before the arrival (spareup-S1's largest gap): refused (not 1.5 GB under)
    {
        Drive d;
        fresh(d, 300, 6880);
        UpScreenAct last = kUsNone;
        int requests = 0;
        for (int n = 0; n < 30 && last != kUsRefused; ++n) requests += (last = d.step(true, true, 5622, &why)) == kUsRequest;
        if (requests || last != kUsRefused) fail |= 1 << 3;
    }
    // 4: an interior entry whose fall comes only after the window (350 ms): refused, never late (review S2-1)
    {
        Drive d;
        fresh(d, 400, 10000);
        UpScreenAct last = kUsNone;
        int requests = 0;
        for (int n = 0; n < 30 && last != kUsRefused; ++n) requests += (last = d.step(true, true, 9900, &why)) == kUsRequest;
        UpScreenAct after = d.step(true, true, 7000, &why);
        if (requests || last != kUsRefused || after != kUsNone) fail |= 1 << 4;
    }
    // 5: the fade-in before the window ends, nothing requested yet: refused at the fade-in, nothing after
    {
        Drive d;
        fresh(d, 500, 10000);
        UpScreenAct a = d.step(true, true, 9900, &why), b = d.step(false, false, 7000, &why), c = d.step(false, false, 7000, &why);
        if (a != kUsNone || b != kUsRefused || c != kUsNone) fail |= 1 << 5;
    }
    // 6: the watch: the use climbs back within the pool + 512 MB of the highest before the request (an arrival after all): given back
    {
        Drive d;
        fresh(d, 600, 10000);
        d.step(true, true, 7500, &why);
        d.step(true, true, 7500, &why);
        UpScreenAct r = d.step(true, true, 7500, &why);
        d.s.phase = 1;
        d.s.pool = 32 * MB;
        UpScreenAct a = d.step(true, true, 9000, &why), b = d.step(true, true, 9460, &why), c = d.step(true, true, 9900, &why);
        if (r != kUsRequest || a != kUsNone || b != kUsBack || c != kUsNone) fail |= 1 << 6;
    }
    // 7: a new loading screen while watching: starts over (the caller wakes our thread: review S2-2)
    {
        Drive d;
        fresh(d, 700, 10000);
        for (int n = 0; n < 3; ++n) d.step(true, true, 7500, &why);
        d.s.phase = 1;
        d.in.loadStart = 701;
        UpScreenAct a = d.step(true, false, 7600, &why);
        if (a != kUsNewScreen || d.s.phase != 0 || d.s.maxUsed != 7600 * MB || d.s.upAtMs >= 0) fail |= 1 << 7;
    }
    // 8: no picture size / the loading state not tracked: refused once the window passes; the caller's retry (answer 4) asks again
    {
        Drive d;
        fresh(d, 800, 10000);
        d.in.pool = 0;
        UpScreenAct last = kUsNone;
        for (int n = 0; n < 30 && last != kUsRefused; ++n) last = d.step(true, true, 7000, &why);
        Drive e;
        fresh(e, 801, 10000);
        e.in.tracked = false;
        UpScreenAct last2 = kUsNone;
        for (int n = 0; n < 30 && last2 != kUsRefused; ++n) last2 = e.step(true, true, 7000, &why);
        Drive f;
        fresh(f, 802, 10000);
        for (int n = 0; n < 2; ++n) f.step(true, true, 7000, &why);
        UpScreenAct r1 = f.step(true, true, 7000, &why), r2 = f.step(true, true, 7000, &why);  // the caller left phase 0 (answer 4)
        if (last != kUsRefused || last2 != kUsRefused || r1 != kUsRequest || r2 != kUsRequest) fail |= 1 << 8;
    }
    // 9 (firstbuild2, review3 S2): ONE check for both makes on a screen: 1.55 GB under the highest allows the spare's 32 MB pool alone,
    //    not the pool and the takeover's 63 MB pair together (use + both not 1.5 GB under): refused; the pair alone at 1.6 GB: allowed
    {
        Drive d;
        fresh(d, 900, 10000);
        UpScreenAct a = kUsNone;
        for (int n = 0; n < 3; ++n) a = d.step(true, true, 8418, &why);  // 10000 - 8418 = 1582 MB: 32 MB + 1536 fits (1568)
        Drive e;
        fresh(e, 901, 10000);
        e.in.pool = (32 + 63) * MB;                                        // 1631 MB needed
        UpScreenAct b = kUsNone, last = kUsNone;
        for (int n = 0; n < 3; ++n) b = e.step(true, true, 8418, &why);
        for (int n = 0; n < 30 && last != kUsRefused; ++n) last = e.step(true, true, 8418, &why);
        Drive f;
        fresh(f, 902, 10000);
        f.in.pool = 63 * MB;
        UpScreenAct c = kUsNone;
        for (int n = 0; n < 3; ++n) c = f.step(true, true, 8400, &why);
        if (a != kUsRequest || b != kUsNone || last != kUsRefused || c != kUsRequest) fail |= 1 << 9;
    }
    // 10 (spareup2 review3 S3-3): the area flag stuck up after a request: the watch ends 5 s after the request, sampling stops
    {
        Drive d;
        fresh(d, 1000, 10000);
        UpScreenAct a = kUsNone;
        for (int n = 0; n < 3; ++n) a = d.step(true, true, 7500, &why);
        d.s.phase = 1, d.s.pool = 32 * MB, d.s.reqAtMs = d.t;  // the caller's answer 0
        UpScreenAct before = d.step(true, true, 7500, &why, 4000), at = d.step(true, true, 7500, &why, 1100);
        const bool sampled = UpScreenWantsSample(d.s, 10, true);
        if (a != kUsRequest || before != kUsNone || at != kUsEnd || d.s.phase != 2 || sampled) fail |= 1 << 10;
    }
    return fail;
}

// Self-test (menushotspare): the spare's rooting, liveness, hand-out and make rules on a fake GUObjectArray and fake objects.
// Returns the failed checks as bits (0 = all passed). Saves and restores the module's state.
int GpuMenuShotSpareTestLogic()
{
    int fail = 0;
    static OaItem items[8];
    static OaItem* chunks[1] = {items};
    static uint8_t fakeArray[0x40];
    static uint8_t objs[8][0x30];
    memset(items, 0, sizeof items);
    memset(fakeArray, 0, sizeof fakeArray);
    OaItem** pc = chunks;
    memcpy(fakeArray + kOaChunks, &pc, 8);
    const int32_t num = 8;
    memcpy(fakeArray + kOaNum, &num, 4);
    for (int32_t i = 0; i < 8; ++i) {
        items[i].object = objs[i];
        items[i].serialNumber = 500 + i;
        memcpy(objs[i] + kObjIndex, &i, 4);
        const void* const cls = &objs[7];
        memcpy(objs[i] + kObjClass, &cls, 8);
    }
    uint8_t* const savedArray = g_oaArray.load();
    const SpareTex savedSpare = g_spare;
    const int savedKey = g_spareKey.load();
    const bool savedLast = g_lastGiven;
    const DWORD savedGt = g_spareGt;
    const SpareWant savedWant = g_want;
    g_oaArray.store(fakeArray);
    g_spare = {};
    g_spareKey.store(1);
    g_spareGt = GetCurrentThreadId();

    // rooting: a fresh object is rooted; garbage / loading / already rooted / cluster member / wrong slot are refused
    items[2].flags = kOaGarbage;
    items[3].flags = kOaAsyncLoading;
    items[4].flags = kOaRootSet;
    items[5].clusterRootIndex = 3;
    items[6].object = objs[7];
    SpareTex a;
    if (!SpareRoot(a, objs[0]) || !(items[0].flags & kOaRootSet) || a.serial != 500 || a.index != 0 || a.cls != &objs[7]) fail |= 1;
    SpareTex b;
    for (int i : {2, 3, 4, 5, 6})
        if (SpareRoot(b, objs[i])) fail |= 2;
    if (items[2].flags != kOaGarbage || items[3].flags != kOaAsyncLoading || items[4].flags != kOaRootSet || items[5].flags != 0) fail |= 2;
    if (SpareRoot(b, nullptr)) fail |= 2;
    // liveness: ours while pointer, serial, class and the root bit hold and it is not garbage
    if (!SpareLive(a)) fail |= 4;
    items[0].serialNumber = 999;
    if (SpareLive(a)) fail |= 4;
    items[0].serialNumber = 500;
    items[0].flags &= ~kOaRootSet;
    if (SpareLive(a)) fail |= 4;
    items[0].flags |= kOaRootSet;
    items[0].flags |= kOaUnreachable;
    if (SpareLive(a)) fail |= 4;
    items[0].flags &= ~kOaUnreachable;
    const void* const otherCls = &objs[6];
    const void* const myCls = &objs[7];
    memcpy(objs[0] + kObjClass, &otherCls, 8);
    if (SpareLive(a)) fail |= 4;
    memcpy(objs[0] + kObjClass, &myCls, 8);
    if (!SpareLive(a) || SpareLive(SpareTex{})) fail |= 4;
    // unroot: only where the item still holds our object (never somebody else's root)
    items[0].serialNumber = 999;
    SpareUnroot(a);
    if (!(items[0].flags & kOaRootSet)) fail |= 8;  // another object in the slot: its root stays
    items[0].serialNumber = 500;
    SpareUnroot(a);
    if (items[0].flags & kOaRootSet) fail |= 8;
    if (!SpareRoot(a, objs[0])) fail |= 8;

    // hand-out and release through the real functions
    static uint32_t zeros[64 * 40];
    ImageViewPod v{};
    v.sizeX = 64;
    v.sizeY = 40;
    v.numSlices = 1;
    v.format = kRawBgra8;
    v.gamma = kGammaSrgb;
    v.rawData = zeros;
    a.w = 64;
    a.h = 40;
    a.fmt = kRawBgra8;
    a.gamma = kGammaSrgb;
    g_spare = a;
    if (SpareTake(&v, 4) != nullptr || !g_spare.obj) fail |= 16;   // the job already holds 4: stock call, spare kept
    zeros[0] = 0x01000000u;
    if (SampleZero(zeros, sizeof zeros)) fail |= 32;               // the first block
    zeros[0] = 0;
    zeros[64 * 40 - 1] = 7;
    if (SampleZero(zeros, sizeof zeros)) fail |= 32;               // the last block
    zeros[64 * 40 - 1] = 0;
    if (!SampleZero(zeros, sizeof zeros)) fail |= 32;
    if (SampleZero(nullptr, 1 << 20) || SampleZero(zeros, 64)) fail |= 32;
    zeros[0] = 1;
    if (SpareTake(&v, 0) != nullptr || !g_spare.obj || !(items[0].flags & kOaRootSet)) fail |= 64;  // not zeros: stock call, spare kept
    zeros[0] = 0;
    ImageViewPod v2 = v;
    v2.sizeX = 63;
    if (SpareTake(&v2, 0) != nullptr || g_spare.obj || (items[0].flags & kOaRootSet)) fail |= 128;  // another size: let go, unrooted
    if (!SpareRoot(a, objs[0])) fail |= 128;
    g_spare = a;
    v2 = v;
    v2.format = 4;
    if (SpareTake(&v2, 0) != nullptr || g_spare.obj) fail |= 128;  // another format: let go
    if (!SpareRoot(a, objs[0])) fail |= 128;
    g_spare = a;
    items[0].serialNumber = 999;
    if (SpareTake(&v, 0) != nullptr || g_spare.obj) fail |= 256;   // no longer ours: let go (and its slot's root is not ours to clear)
    items[0].serialNumber = 500;
    items[0].flags &= ~kOaRootSet;
    if (!SpareRoot(a, objs[0])) fail |= 256;
    g_spare = a;
    g_lastGiven = false;
    void* const got = SpareTake(&v, 0);
    if (got != objs[0] || g_spare.obj || (items[0].flags & kOaRootSet) || !g_lastGiven) fail |= 512;  // handed out, root off, spare gone
    if (SpareTake(&v, 0) != nullptr) fail |= 512;                  // a second takeover without a new spare: stock call
    g_spareKey.store(0);
    if (!SpareRoot(a, objs[0])) fail |= 512;
    g_spare = a;
    if (SpareTake(&v, 0) != nullptr || !g_spare.obj) fail |= 1024;  // key off: stock call (the frame hook lets the spare go)
    SpareRelease("self-test");
    if (g_spare.obj || (items[0].flags & kOaRootSet)) fail |= 1024;
    g_spareKey.store(1);

    // the make rule: every condition on its own
    SpareMakeView m;
    m.keyOn = m.installed = m.viewPinned = true;
    m.mode = 1;
    m.wantKnown = m.svcIdle = m.jobsIdle = m.inMenu = true;
    m.w = 3840;
    m.h = 2160;
    m.nextTry = 0;
    m.runStart = 1000;                       // the menu's freeze began at frame 1000 ...
    m.wantFrame = 1001;                      // ... its open's backdrop call was in it
    m.frame = 1200;
    m.calm = kSpareCalmFrames;
    m.runMs = kSpareMinRunMs;
    if (SpareMakeRule(m) != nullptr) fail |= 1 << 11;
    m.mode = 3;
    if (SpareMakeRule(m) != nullptr) fail |= 1 << 11;
    auto refused = [&](SpareMakeView x) { return SpareMakeRule(x) != nullptr; };
    SpareMakeView x = m;
    int refusedN = 0, cases = 0;
    auto expect = [&](SpareMakeView y) { ++cases; if (refused(y)) ++refusedN; };
    x = m; x.keyOn = false; expect(x);
    x = m; x.installed = false; expect(x);
    x = m; x.viewPinned = false; expect(x);
    x = m; x.mode = 0; expect(x);
    x = m; x.mode = 2; expect(x);
    x = m; x.dead = true; expect(x);
    x = m; x.haveSpare = true; expect(x);
    x = m; x.wantKnown = false; expect(x);
    x = m; x.w = 0; expect(x);
    x = m; x.h = 100000; expect(x);
    x = m; x.svcIdle = false; expect(x);
    x = m; x.jobsIdle = false; expect(x);
    x = m; x.frame = m.wantFrame + kSpareMinFrames - 1; expect(x);
    x = m; x.nextTry = m.frame + 1; expect(x);
    x = m; x.inMenu = false; expect(x);
    x = m; x.calm = kSpareCalmFrames - 1; expect(x);
    x = m; x.calm = 0; expect(x);
    x = m; x.frame = m.runStart + kSpareMinRunFrames - 1; x.wantFrame = m.runStart; expect(x);  // the freeze is too young
    x = m; x.runMs = kSpareMinRunMs - 1; expect(x);        // ... in time (many frames at a high rate)
    x = m; x.wantFrame = m.runStart - 1; expect(x);        // the last backdrop call was before this menu: no spare (S1-1)
    x = m; x.wantFrame = 0; expect(x);
    if (refusedN != cases) fail |= 1 << 12;
    x = m; x.calm = kSpareCalmFrames; if (refused(x)) fail |= 1 << 12;                               // the limits themselves go
    x = m; x.frame = m.runStart + kSpareMinRunFrames; x.wantFrame = m.runStart; if (refused(x)) fail |= 1 << 12;
    x = m; x.nextTry = m.frame; if (refused(x)) fail |= 1 << 12;
    // mapbuild13: room in the menu frame, the zero block, a guessed size (loading screens only)
    x = m; x.predictedMs = kSpareBudgetMs + 0.1; if (!refused(x)) fail |= 1 << 16;
    x = m; x.predictedMs = kSpareBudgetMs; if (refused(x)) fail |= 1 << 16;
    x = m; x.prepReady = false; if (!refused(x)) fail |= 1 << 16;
    x = m; x.guessed = true; if (!refused(x)) fail |= 1 << 16;
    // mapbuild13fix: this frame's own time so far + the estimate (review S2-2), video memory in the menu too (review S2-1)
    x = m; x.nowPredictedMs = kSpareBudgetMs + 0.1; if (!refused(x)) fail |= 1 << 20;
    x = m; x.nowPredictedMs = kSpareBudgetMs; if (refused(x)) fail |= 1 << 20;
    x = m; x.nowPredictedMs = -1; if (refused(x)) fail |= 1 << 20;   // not known (pacing off): the history check alone
    x = m; x.vramOk = false; if (!refused(x)) fail |= 1 << 20;
    { SpareMakeView l = m; l.inMenu = false; l.inLoading = true; l.loadStart = 5000; l.frame = 5000 + kSpareLoadMinFrames;
      l.nowPredictedMs = 100; if (refused(l)) fail |= 1 << 20; }      // behind a loading screen: no frame budget
    // mapbuild13: behind a loading screen: no menu-run, calm, backdrop or budget conditions; its own age, video memory, zero block
    {
        SpareMakeView l = m;
        l.inMenu = false;
        l.inLoading = true;
        l.loadStart = 5000;
        l.frame = 5000 + kSpareLoadMinFrames;
        l.runStart = l.wantFrame = 0;
        l.calm = 0;
        l.predictedMs = 100;
        l.guessed = true;
        if (refused(l)) fail |= 1 << 17;
        int lr = 0, lc = 0;
        auto lexpect = [&](SpareMakeView y) { ++lc; if (refused(y)) ++lr; };
        SpareMakeView y = l;
        y.frame = l.loadStart + kSpareLoadMinFrames - 1; lexpect(y);
        y = l; y.vramOk = false; lexpect(y);
        y = l; y.prepReady = false; lexpect(y);
        y = l; y.svcIdle = false; lexpect(y);
        y = l; y.jobsIdle = false; lexpect(y);
        y = l; y.haveSpare = true; lexpect(y);
        y = l; y.nextTry = l.frame + 1; lexpect(y);
        y = l; y.keyOn = false; lexpect(y);
        y = l; y.mode = 0; lexpect(y);
        y = l; y.dead = true; lexpect(y);
        y = l; y.w = 8; lexpect(y);
        if (lr != lc) fail |= 1 << 17;
    }
    // spareup2: the rule for the upload pool behind a loading screen (peak not raised, pool + 256 MB under the budget) and the pool size
    {
        const uint64_t MB = 1ull << 20;
        if (SpareUpScreenRule(7000 * MB, 12600 * MB, 10500 * MB, 32 * MB, true) != nullptr) fail |= 1 << 21;   // an interior entry: the old place gone
        if (SpareUpScreenRule(7000 * MB, 12600 * MB, 10500 * MB, 32 * MB, false) == nullptr) fail |= 1 << 21;  // still rising (review S1-1)
        if (SpareUpScreenRule(9000 * MB, 12600 * MB, 10500 * MB, 32 * MB, true) == nullptr) fail |= 1 << 21;   // under, but not 1.5 GB under
        if (SpareUpScreenRule(8932 * MB, 12600 * MB, 10500 * MB, 32 * MB, true) != nullptr) fail |= 1 << 21;   // exactly 1.5 GB under: allowed
        if (SpareUpScreenRule(5600 * MB, 12600 * MB, 6880 * MB, 32 * MB, true) == nullptr) fail |= 1 << 21;    // spareup-S1's exit 1.26 GB under
        if (SpareUpScreenRule(7400 * MB, 7600 * MB, 10500 * MB, 32 * MB, true) == nullptr) fail |= 1 << 21;    // < pool + 256 MB free
        if (SpareUpScreenRule(0, 12600 * MB, 10500 * MB, 32 * MB, true) == nullptr || SpareUpScreenRule(7000 * MB, 0, 10500 * MB, 32 * MB, true) == nullptr)
            fail |= 1 << 21;  // figures not known
        if (UpScreenPoolBytes(3840ull * 2160 * 4) != 32 * MB || UpScreenPoolBytes(3440ull * 1440 * 4) != 32 * MB ||
            UpScreenPoolBytes(2560ull * 1440 * 4) != 16 * MB || UpScreenPoolBytes(1920ull * 1080 * 4) != 8 * MB ||
            UpScreenPoolBytes(7680ull * 4320 * 4) != 64 * MB)
            fail |= 1 << 21;
        // review S3-5: rows padded to 256 bytes (3440x1440: the game's 19,906,560-byte call; 4K rows are already aligned)
        if (UpScreenUploadBytes(3440, 1440) != 13824ull * 1440 || UpScreenUploadBytes(3840, 2160) != 3840ull * 2160 * 4 ||
            UpScreenPoolBytes(UpScreenUploadBytes(3440, 1440)) != 32 * MB)
            fail |= 1 << 21;
    }
    // mapbuild13: the zero block is touched 2 MB per frame and stays zeros; a frame that touched makes nothing; no touch, no progress
    {
        const SparePrep savedPrep = g_prep;
        g_prep = {};
        const size_t bytes = (5u << 20) + 4096;
        int r1 = PrepStep(bytes, true), r2 = PrepStep(bytes, false), r3 = PrepStep(bytes, true), r4 = PrepStep(bytes, true), r5 = PrepStep(bytes, true);
        bool zero = g_prep.zero != nullptr;
        for (size_t o = 0; zero && o < bytes; o += 8) zero = *reinterpret_cast<const uint64_t*>(g_prep.zero + o) == 0;
        if (r1 != 0 || r2 != 0 || r3 != 0 || r4 != 0 || r5 != 1 || !zero || g_prep.touched != bytes) fail |= 1 << 18;
        if (PrepStep(bytes - 4096, true) != 0 || g_prep.bytes != bytes - 4096 || g_prep.touched != kSparePrefaultBytes) fail |= 1 << 18;  // another size: a new block
        PrepFree();
        if (g_prep.zero || g_prep.bytes) fail |= 1 << 18;
        g_prep = savedPrep;
    }
    // mapbuild13: the make's estimate and the make frame's reading
    {
        const IdleEstimate savedEst = g_spareEst;
        const SpareLastMake savedMake = g_lastMake;
        const uint64_t savedOver = s_spareOver.load(), savedMenu = s_spareMenuMade.load();
        g_spareEst = IdleEstimate{};
        if (SpareEstMs(3840, 2160) != kSpareInitEstMs || SpareEstMs(1920, 1080) != kSpareInitEstMs / 4 || SpareEstMs(100, 100) != 2.0) fail |= 1 << 19;
        s_spareMenuMade.store(100);  // quiet
        g_lastMake = SpareLastMake{true, false, 50, 8.0, 10.0, 12.0};
        SpareAfterMake(52, 40.0);    // a frame missed: no reading
        if (g_lastMake.pending || SpareEstMs(3840, 2160) != kSpareInitEstMs || s_spareOver.load() != savedOver) fail |= 1 << 19;
        g_lastMake = SpareLastMake{true, false, 50, 8.0, 10.0, 12.0};
        SpareAfterMake(51, 30.0);    // 30 ms: counted; effective cost 30 - 10 = 20
        if (s_spareOver.load() != savedOver + 1 || SpareEstMs(3840, 2160) != 20.0) fail |= 1 << 19;
        g_lastMake = SpareLastMake{true, false, 60, 9.0, 12.0, 20.0};
        SpareAfterMake(61, 19.0);    // effective 7 < make 9: the make counts; the estimate stays the largest (20)
        if (s_spareOver.load() != savedOver + 1 || SpareEstMs(3840, 2160) != 20.0 || g_spareEst.s[1] != 9.0) fail |= 1 << 19;
        g_lastMake = SpareLastMake{true, true, 70, 15.0, 0, 0};
        SpareAfterMake(71, 60.0);    // behind a loading screen: not counted, not in the estimate
        if (s_spareOver.load() != savedOver + 1 || g_spareEst.s[2] != 0.0) fail |= 1 << 19;
        // idleest: the mapdrift lockout (one 24.1 ms make at busy 3: 27.1 > 25 alone) ages out after 3 refused menus
        g_spareEst = IdleEstimate{};
        g_lastMake = SpareLastMake{true, false, 80, 9.0, 3.0, 12.0};
        SpareAfterMake(81, 27.1);    // effective 24.1, slow
        if (SpareEstMs(3840, 2160) < 24.0 || g_spareEst.slowBuilds != 1) fail |= 1 << 19;
        g_spareEst.NoteBlocked(), g_spareEst.NoteBlocked();
        if (SpareEstMs(3840, 2160) < 24.0) fail |= 1 << 19;
        g_spareEst.NoteBlocked();
        if (SpareEstMs(3840, 2160) != kSpareInitEstMs || g_spareEst.asideSinceBuild != 1) fail |= 1 << 19;
        // review S2-1: the red guard (busy 3 + 24.1 = 27.1 makes, busy 4 does not); a make whose frame was red doubles the gap
        if (g_spareEst.RedRisk(3.0, kSpareOverMs) || !g_spareEst.RedRisk(4.0, kSpareOverMs)) fail |= 1 << 19;
        g_lastMake = SpareLastMake{true, false, 90, 9.0, 3.0, 12.0, true};
        SpareAfterMake(91, 30.0);    // effective 27, frame 30: red -> gap 6, the guard keeps 27
        if (g_spareEst.gap != 6 || g_spareEst.lastAside != 27.0 || g_spareEst.overs != 1) fail |= 1 << 19;
        g_lastMake = SpareLastMake{true, false, 95, 7.0, 3.0, 12.0};
        SpareAfterMake(96, 16.0);    // frame 16: under the red line -> gap 3, guard forgotten
        if (g_spareEst.gap != 3 || g_spareEst.lastAside != 0.0) fail |= 1 << 19;
        if (SpareMakeRule(SpareMakeView{}) == kSpareNoRoom) fail |= 1 << 19;
        g_spareEst = savedEst;
        g_lastMake = savedMake;
        s_spareOver.store(savedOver);
        s_spareMenuMade.store(savedMenu);
    }

    // the menu run (S1-1 / S2-3): a quick peek then a container never makes in the container's open frame
    {
        SpareRun r;
        for (uint64_t f = 10; f < 20; ++f) SpareRunStep(r, false, f, 16.7);     // gameplay
        if (r.active) fail |= 1 << 14;
        SpareRunStep(r, true, 20, 16.7);                                         // the player menu's open frame: freeze up
        if (!r.active || r.start != 20 || r.calm != 1) fail |= 1 << 14;
        SpareRunStep(r, true, 21, 40.0);                                         // a page switch
        if (r.start != 20 || r.calm != 0) fail |= 1 << 14;
        for (uint64_t f = 22; f < 32; ++f) SpareRunStep(r, true, f, 16.7);
        if (r.calm != 10) fail |= 1 << 14;
        SpareRunStep(r, false, 32, 16.7);                                        // closed
        if (r.active || r.calm != 0) fail |= 1 << 14;
        SpareRunStep(r, true, 40, 16.7);                                         // a container opened at once: a new run ...
        SpareMakeView c = m;
        c.runStart = r.start;
        c.wantFrame = 22;                                                        // ... the last backdrop call was the peek's
        c.frame = 40 + 200;
        c.calm = 50;
        if (!refused(c)) fail |= 1 << 14;
        c.wantFrame = 40;                                                        // a backdrop made in this run: allowed once calm
        if (refused(c)) fail |= 1 << 14;
    }
    // a serial number that was 0 at rooting and is assigned later: still ours (S3-1)
    items[1].serialNumber = 0;
    SpareTex z;
    if (!SpareRoot(z, objs[1]) || z.serial != 0 || !SpareLive(z)) fail |= 1 << 15;
    items[1].serialNumber = 77;
    if (!SpareLive(z)) fail |= 1 << 15;
    SpareUnroot(z);
    if (items[1].flags & kOaRootSet) fail |= 1 << 15;
    items[1].serialNumber = 501;

    // the give rule: every condition on its own
    SpareGiveView gv;
    gv.keyOn = gv.active = gv.room = gv.haveSpare = gv.live = gv.shape = gv.zero = true;
    if (SpareGiveRule(gv) != nullptr) fail |= 1 << 13;
    refusedN = cases = 0;
    for (int k = 0; k < 7; ++k) {
        SpareGiveView y = gv;
        bool* const f[7] = {&y.keyOn, &y.active, &y.room, &y.haveSpare, &y.live, &y.shape, &y.zero};
        *f[k] = false;
        ++cases;
        if (SpareGiveRule(y) != nullptr) ++refusedN;
    }
    if (refusedN != cases) fail |= 1 << 13;

    g_oaArray.store(savedArray);
    g_spare = savedSpare;
    g_spareKey.store(savedKey);
    g_lastGiven = savedLast;
    g_spareGt = savedGt;
    g_want = savedWant;
    return fail;
}

// Self-test: the shader's arithmetic on the CPU (the same integer steps, with the tables the game's conversion makes)
// against fix 40's conversion + fix 10's filter.
// Self-test of EnsureResources with a fake device (method tables by hand: d3d12.h's order): each step of the first-time set-up fails
// once; nothing is kept, the next call makes everything. 0 = passed, else a bit per failed check.
namespace {
int g_fdFail = -1, g_fdCalls = 0, g_fdLive = 0;  // the call that fails; calls so far; objects not released
uint32_t g_fdMap[kJobs * kLutUints];
struct FdObj { void** vt; } g_fdObj, g_fdDevice;
void* g_fdObjVt[16];
void* g_fdDeviceVt[48];
HRESULT FdMake(void** out)
{
    *out = nullptr;
    if (g_fdCalls++ == g_fdFail) return E_OUTOFMEMORY;
    ++g_fdLive;
    *out = &g_fdObj;
    return S_OK;
}
ULONG STDMETHODCALLTYPE FdRelease(void*) { return static_cast<ULONG>(--g_fdLive); }
HRESULT STDMETHODCALLTYPE FdSetName(void*, LPCWSTR) { return S_OK; }
HRESULT STDMETHODCALLTYPE FdMap(void*, UINT, const D3D12_RANGE*, void** out)
{
    *out = nullptr;
    if (g_fdCalls++ == g_fdFail) return E_OUTOFMEMORY;
    *out = g_fdMap;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE FdPipeline(void*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void** out) { return FdMake(out); }
HRESULT STDMETHODCALLTYPE FdRootSig(void*, UINT, const void*, SIZE_T, REFIID, void** out) { return FdMake(out); }
HRESULT STDMETHODCALLTYPE FdResource(void*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES,
                                     const D3D12_CLEAR_VALUE*, REFIID, void** out)
{
    return FdMake(out);
}
}  // namespace
int GpuMenuShotTestSetupSteps()
{
    if (g_device || g_rootSig || g_pso || g_lut || g_lutMap || g_inBuf || g_outBuf || g_readback) return 1;  // in use: not a self-test
    g_fdObjVt[2] = reinterpret_cast<void*>(&FdRelease);     // IUnknown
    g_fdObjVt[6] = reinterpret_cast<void*>(&FdSetName);     // ID3D12Object
    g_fdObjVt[8] = reinterpret_cast<void*>(&FdMap);         // ID3D12Resource
    g_fdDeviceVt[11] = reinterpret_cast<void*>(&FdPipeline);
    g_fdDeviceVt[16] = reinterpret_cast<void*>(&FdRootSig);
    g_fdDeviceVt[27] = reinterpret_cast<void*>(&FdResource);
    g_fdObj.vt = g_fdObjVt, g_fdDevice.vt = g_fdDeviceVt;
    const auto drop = [] {
        g_rootSig = nullptr, g_pso = nullptr, g_lut = nullptr, g_lutMap = nullptr, g_inBuf = g_outBuf = nullptr;
        g_resW = g_resH = 0;
        g_fdLive = g_fdCalls = 0;
    };
    const bool hdrWas = g_hdrLut;
    int bad = 0;
    for (int step = 0; step < 6; ++step) {  // root signature, pipeline, table buffer, its map, the pair's two buffers
        drop();
        g_device = reinterpret_cast<ID3D12Device*>(&g_fdDevice);
        g_fdFail = step;
        const char* const first = EnsureResources(640, 360, 1);
        if (!first || (step < 4 ? g_rootSig || g_pso || g_lut || g_lutMap || g_fdLive : !g_lutMap || g_fdLive != 3) || g_inBuf || g_outBuf) bad |= 2 << step;
        const char* const second = EnsureResources(640, 360, 1);  // fails no more
        if (second || !g_rootSig || !g_pso || !g_lut || g_lutMap != g_fdMap || !g_inBuf || !g_outBuf || g_fdLive != 5) bad |= 0x100 << step;
        const int calls = g_fdCalls;
        if (EnsureResources(640, 360, 1) || g_fdCalls != calls) bad |= 0x10000;  // done once
    }
    drop();  // the device is there, the set-up is not (it failed): HDR is tried; done without HDR tables: not
    g_hdrLut = false;
    if (NoHdrTables(true) || NoHdrTables(false)) bad |= 0x20000;
    g_lutMap = g_fdMap;
    if (!NoHdrTables(true) || NoHdrTables(false)) bad |= 0x40000;
    g_hdrLut = true;
    if (NoHdrTables(true) || NoHdrTables(false)) bad |= 0x80000;
    drop();
    g_device = nullptr, g_fdFail = -1;
    g_hdrLut = hdrWas;
    return bad;
}

void GpuMenuShotTestReference(const uint32_t* r10, int32_t w, int32_t h, const uint32_t* lut, uint32_t* out)
{
    for (int32_t y = 0; y < h; ++y)
        for (int32_t x = 0; x < w; ++x) {
            const bool right = x + 1 < w, down = y + 1 < h;
            uint32_t s[3] = {};
            auto add = [&](uint32_t p) {
                s[0] += lut[(p >> 20) & 1023];
                s[1] += lut[1024 + ((p >> 10) & 1023)];
                s[2] += lut[2048 + (p & 1023)];
            };
            add(r10[static_cast<size_t>(y) * w + x]);
            if (right) add(r10[static_cast<size_t>(y) * w + x + 1]);
            if (down) add(r10[static_cast<size_t>(y + 1) * w + x]);
            if (right && down) add(r10[static_cast<size_t>(y + 1) * w + x + 1]);
            const uint32_t sh = (right ? 1u : 0u) + (down ? 1u : 0u);
            out[static_cast<size_t>(y) * w + x] =
                lut[3072 + (s[0] >> sh)] | lut[3072 + (s[1] >> sh)] << 8 | lut[3072 + (s[2] >> sh)] << 16 | 0xFF000000u;
        }
}

size_t GpuMenuShotShaderSize() { return sizeof kGpuMenuShotCs; }

const unsigned char* GpuMenuShotShaderBlob(size_t* size)
{
    if (size) *size = sizeof kGpuMenuShotCs;
    return kGpuMenuShotCs;
}

}  // namespace opf
