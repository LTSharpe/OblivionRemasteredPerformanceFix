// The game's own D3D12 device, taken from the game's renderer (S-160, GitHub issue 125). Nothing here makes a device.
//
// Why. HangReport and two start-up checks (which kind of memory the GPU has, LoadStagingRam) used to ask Windows for the device:
// D3D12CreateDevice on the game's adapter normally returns the device that exists already. On one player's PC it made a second,
// new one instead, while 18 threads compiled pipelines. Destroying that second device asked for a lock of the graphics driver
// exclusively, every compile stopped behind the request, and a slow load became an endless one. So: no D3D12CreateDevice beside
// the game. The device is read once from the game's renderer; where it can't be read, what needs it says "not asked".
//
// How (build 19115871). The "Show VRAM" query (vram_counter.cpp, FindVramQuery; one hit on Steam, found on Game Pass too) reads
// GDynamicRHI, calls its slot +0x30 (the renderer behind a validation wrapper, or itself) and takes the first entry of the
// adapter list at +0xC8. The adapter holds the root device at +8. The game's own RHIGetDevice (slot +0x560, exe+0x254DEE0) returns
// just that: adapter +0x7F8 (the per-GPU device) -> +0x10 (its adapter) -> +8. When that slot holds the known function it is
// called, after checking that nothing on the way is null (the game fills the list only once its devices exist). When it does
// not (Game Pass was never checked), adapter +8 is taken, but only if its function table lies in Windows' D3D12 runtime.
//
// When. Monitor thread, once a second from the moment the game's adapter is known (it uses 256 MB of video memory by then; that is
// looked at every 10 s), at most kTries times. One reference is taken and kept for the session. GameDevice() is one atomic read,
// from any thread.
#include "common.h"

#include <d3d12.h>
#include <dxgi1_4.h>

#include <atomic>
#include <cwchar>

namespace opf {
IDXGIAdapter3* GameAdapter();  // memory_monitor.cpp: the game's GPU once it renders (not AddRef'd)

namespace {
constexpr size_t kQueryRhi = 0x16;  // the query's mov rcx,[GDynamicRHI]
constexpr size_t kSlotReal = 0x30, kSlotGetDevice = 0x560;
constexpr size_t kAdapters = 0xC8, kDevices = 0x7F8, kDeviceAdapter = 0x10, kRootDevice = 8;
// RHIGetDevice: mov rax,[rcx+0C8h]; mov r8d,edx; mov rcx,[rax]; mov rcx,[rcx+r8*8+7F8h]; jmp (the device's own getter)
constexpr const char* kGetDevice = "48 8B 81 C8 00 00 00 44 8B C2 48 8B 08 4A 8B 8C C1 F8 07 00 00 E9";
constexpr int kTries = 30;

std::atomic<ID3D12Device*> g_device{nullptr};
std::atomic<const char*> g_why{"the graphics card the game uses has not been found yet"};
std::atomic<bool> g_gaveUp{false};
int g_tries = 0;             // monitor thread
void** g_rhiGlobal = nullptr;  // &GDynamicRHI

using RealFn = void* (*)(void* rhi);
using GetDeviceFn = ID3D12Device* (*)(void* rhi, uint32_t gpu);

template <class T>
T At(const void* p, size_t offset) { return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(p) + offset); }

// Does the object's function table lie in Windows' D3D12 runtime (or its debug layer)?
bool RuntimeObject(const void* object)
{
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = L"";
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            At<const wchar_t*>(object, 0), &m) || !GetModuleFileNameW(m, path, MAX_PATH))
        return false;
    const wchar_t* const slash = wcsrchr(path, L'\\');
    return _wcsnicmp(slash ? slash + 1 : path, L"d3d12", 5) == 0;
}

// One look. nullptr: *why says what is missing; *never: another look can't change it.
ID3D12Device* Look(void** rhiGlobal, const Section& text, const Pattern& getDevice, bool* direct, bool* never, const char** why)
{
    *direct = *never = false;
    __try {
        void* const rhi = *rhiGlobal;
        if (!rhi) { *why = "the game's renderer has not started"; return nullptr; }
        const auto real = At<RealFn>(At<void*>(rhi, 0), kSlotReal);
        if (!text.Contains(reinterpret_cast<const uint8_t*>(real))) {
            *never = true;
            *why = "the game's renderer is not laid out as expected";
            return nullptr;
        }
        void* const d3d = real(rhi);
        void* const list = d3d ? At<void*>(d3d, kAdapters) : nullptr;
        void* const adapter = list ? At<void*>(list, 0) : nullptr;
        if (!adapter) { *why = "the game's renderer has no adapter yet"; return nullptr; }
        const auto fn = At<const uint8_t*>(At<void*>(d3d, 0), kSlotGetDevice);
        ID3D12Device* found = nullptr;
        if (text.Contains(fn) && MatchesAt(fn, getDevice)) {
            void* const perGpu = At<void*>(adapter, kDevices);
            if (perGpu && At<void*>(perGpu, kDeviceAdapter)) found = reinterpret_cast<GetDeviceFn>(const_cast<uint8_t*>(fn))(d3d, 0);
        } else {
            *direct = true;
            found = At<ID3D12Device*>(adapter, kRootDevice);
            if (found && !RuntimeObject(found)) {
                *never = true;
                *why = "the game's renderer is not laid out as expected";
                return nullptr;
            }
        }
        ID3D12Device* kept = nullptr;
        if (!found || FAILED(found->QueryInterface(IID_PPV_ARGS(&kept))) || !kept) { *why = "the game's renderer has no device yet"; return nullptr; }
        return kept;  // with one reference of ours
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *why = "the game's renderer could not be read";
        return nullptr;
    }
}
}  // namespace

ID3D12Device* GameDevice() { return g_device.load(std::memory_order_acquire); }
bool GameDevicePending() { return !GameDevice() && !g_gaveUp.load(std::memory_order_acquire); }
const char* GameDeviceWhyNot() { return g_why.load(std::memory_order_acquire); }

void GameDeviceTick()
{
    if (!GameDevicePending() || !GameAdapter()) return;
    const GameModule& game = Game();
    const char* why = "";
    bool never = false, direct = false;
    if (!g_rhiGlobal) {
        size_t hits = 0;
        uint8_t* const query = FindVramQuery(&hits);
        uint8_t* const at = query ? RipTarget(query + kQueryRhi, 3, 7) : nullptr;
        if (at && game.data.Contains(at)) g_rhiGlobal = reinterpret_cast<void**>(at);
        else {
            never = true;
            why = "the game's renderer was not found in this version of the game";
        }
    }
    ID3D12Device* const d = g_rhiGlobal ? Look(g_rhiGlobal, game.text, ParsePattern(kGetDevice), &direct, &never, &why) : nullptr;
    if (d) {
        g_device.store(d, std::memory_order_release);
        Log("[mem] the game's D3D12 device: taken from the game's renderer%s", direct ? " (read directly, its getter is not the known one)" : "");
        return;
    }
    g_why.store(why, std::memory_order_release);
    if (!never && ++g_tries < kTries) return;
    g_gaveUp.store(true, std::memory_order_release);
    Log("[mem] the game's D3D12 device is not known (%s): LoadStagingRam and CmdMemPregrow stay off, the hang report does not ask the GPU, and "
        "SharedMemoryGpu=2 can't tell a GPU that uses the PC's RAM (on a Windows PC of that kind with under 20 GB of RAM set SharedMemoryGpu=1)", why);
}

// Self-test: one look at a made-up renderer; and a device (or none, given up or still pending) set by hand.
void* GameDeviceTestLook(void** rhiGlobal, bool* direct, bool* never, const char** why)
{
    return Look(rhiGlobal, Game().text, ParsePattern(kGetDevice), direct, never, why);
}
void GameDeviceTestSet(void* device, bool gaveUp)
{
    g_device.store(static_cast<ID3D12Device*>(device));
    g_gaveUp.store(gaveUp);
}

}  // namespace opf
