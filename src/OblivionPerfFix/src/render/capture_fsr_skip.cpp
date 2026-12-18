// CaptureFsrCopySkip (maplocal3 2026-12-16, S-051): no copy of the picture for FSR in scene captures that FSR does not upscale.
//
// AMD's FSR 3 plugin copies the scene colour of every rendered view family, before the translucent things are drawn, into one
// texture of its own (FFXFSR3FXSystem::PostRenderOpaque, see water_info.cpp, which hooks its vtable slot). If the size differs
// from the last time the texture is thrown away and made anew. A scene capture (the two pictures of the local map page) has
// its own size, so the texture is made for the capture (32 MB) and again for the world view right after it (16 MB): ~2.5 ms of
// the render thread in the frame that opens the local map (maplocal2, 2026-12-15).
//
// Why the copy of such a capture is never read. Its only reader is FSR's upscaler (AddPasses exe+0x4073060, the reactive mask;
// all accesses listed in the review of WaterCaptureFsrSkip). The engine calls an upscaler from another maker only when the main
// temporal pass of a view says so (UE 5.3 TemporalAA.cpp GetMainTAAPassConfig, exe+0x21DA8B0): the view's anti-aliasing is a temporal
// one AND its family holds such an upscaler (FSceneViewFamily::TemporalUpscalerInterface). This hook asks the engine's own second
// question: the copy is skipped only if every view of the family is a scene capture and the family holds no upscaler. The pointer
// is set on the game thread (ISceneViewExtension::BeginRenderViewFamily, for captures too) before the render command is queued, and
// stays until the family is gone. A capture with a view state of its own that FSR does upscale therefore keeps its copy.
// The world view makes its own copy of the whole texture before its upscaler runs, as before; so it reads the same bytes.
// What is gone is a pass nobody reads and the texture made twice. Every picture is the same.
//
// Found by bytes: the capture flag of a view (capture_shadow_pool.cpp's call), the walk over the views in PostRenderOpaque (the
// list's layout, the family's place in a view) and GetMainTAAPassConfig (the same place and the upscaler's place in the family).
// If one is missing the key does nothing and says so. Start-up install (the slot is shared with WaterCaptureFsrSkip), then live.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// in PostRenderOpaque: cmp edx,r11d; je; mov eax,edx; imul eax,[r10+8] (stride); movsxd rcx,eax; add rcx,[r10] (data);
// cmp [rcx+bIsViewInfo],r13b; je; test rbx,rbx; jne; mov rbx,[rcx+Family]
constexpr char kWalk[] = "41 3B D3 74 ?? 8B C2 41 0F AF 42 08 48 63 C8 49 03 0A 44 38 A9 ?? ?? 00 00 74 ?? 48 85 DB 75 ?? 48 8B 59 ??";
constexpr size_t kWalkViewInfo = 21, kWalkFamily = 35;
constexpr char kCount[] = "45 8B 58 0C 45 85 DB 0F 8E";  // mov r11d,[r8+0Ch] (num); test; jle
constexpr size_t kWalkSpan = 0x200;                       // both lie this close after the function's start
// GetMainTAAPassConfig: push rbx; sub rsp,20h; mov rbx,rcx; call IsPostProcessingEnabled; test al,al; je; mov ecx,[rbx+AntiAliasingMethod];
// lea eax,[rcx-2]; test eax,~2; jne; mov rax,[rbx+Family]; cmp qword [rax+TemporalUpscalerInterface],0; je; mov rax,[cvar];
// cmp dword [rax+4],0; je; mov al,3 (an upscaler from another maker)
constexpr char kPassConfig[] =
    "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 74 ?? 8B 8B ?? ?? 00 00 8D 41 FE A9 FD FF FF FF 75 ?? 48 8B 43 ?? "
    "48 83 B8 ?? ?? 00 00 00 74 ?? 48 8B 05 ?? ?? ?? ?? 83 78 04 00 74 ?? B0 03";
constexpr size_t kCfgFamily = 37, kCfgUpscaler = 41;

CaptureFsrSites g_s;
bool g_ready = false;
std::atomic<int> g_mode{0};
std::atomic<uint64_t> g_skipped{0}, g_upscaled{0};

// the views as the callback gets them (UE 5.3 TConstStridedView<FSceneView>)
struct Views {
    const uint8_t* data;
    int32_t stride, num;
};

// 0 = not a scene capture's, 1 = a capture FSR never reads a copy of, 2 = a capture with an upscaler of its own
int Kind(const Views* v)
{
    if (!v || !v->data || v->num < 1 || v->num > 64) return 0;
    int kind = 1;
    for (int32_t i = 0; i < v->num; ++i) {
        const uint8_t* const view = v->data + static_cast<int64_t>(v->stride) * i;
        if (view[g_s.capture] != 1) return 0;
        const uint8_t* const family = *reinterpret_cast<const uint8_t* const*>(view + g_s.family);
        if (!family || *reinterpret_cast<const void* const*>(family + g_s.upscaler)) kind = 2;
    }
    return kind;
}

}  // namespace

const char* CaptureFsrFind(const GameModule& game, uint8_t* postRenderOpaque, CaptureFsrSites* out)
{
    CaptureFsrSites s;
    if (!postRenderOpaque) return "FSR's PostRenderOpaque not found";
    uint8_t* walk = nullptr;
    bool count = false;
    const Pattern wp = ParsePattern(kWalk), cp = ParsePattern(kCount);
    for (uint8_t* p = postRenderOpaque; p < postRenderOpaque + kWalkSpan; ++p) {
        if (!walk && MatchesAt(p, wp)) walk = p;
        if (!count && MatchesAt(p, cp)) count = true;
    }
    if (!walk || !count) return "its walk over the views is not as expected";
    const auto cfg = FindAll(game.text, ParsePattern(kPassConfig));
    if (cfg.size() != 1) return "the engine's question for an upscaler (GetMainTAAPassConfig) not found once";
    s.passConfig = cfg[0];
    s.family = walk[kWalkFamily];
    if (cfg[0][kCfgFamily] != s.family) return "the family's place in a view differs between the two";
    s.upscaler = *reinterpret_cast<const uint32_t*>(cfg[0] + kCfgUpscaler);
    s.viewInfo = *reinterpret_cast<const uint32_t*>(walk + kWalkViewInfo);
    if (!SceneCaptureFlagOffset(game, &s.capture)) return "the scene capture flag of a view not found";
    if (s.capture != s.viewInfo + 1) return "the scene capture flag is not next to the view info flag";  // UE 5.3 SceneView.h
    *out = s;
    return nullptr;
}

// start-up; slotHooked: water_info.cpp has FSR's slot
bool InstallCaptureFsrSkip(uint8_t* postRenderOpaque, bool slotHooked)
{
    if (g_ready) return true;
    if (!slotHooked) { Log("[capfsr] CaptureFsrCopySkip: FSR's copy is not hooked: not installed"); return false; }
    if (const char* const why = CaptureFsrFind(Game(), postRenderOpaque, &g_s)) {
        Log("[capfsr] CaptureFsrCopySkip: %s: not installed", why);
        return false;
    }
    g_ready = true;
    Log("[capfsr] CaptureFsrCopySkip installed: capture flag +0x%X, family +0x%X, its upscaler +0x%X (GetMainTAAPassConfig exe+0x%X)",
        g_s.capture, g_s.family, g_s.upscaler, static_cast<unsigned>(g_s.passConfig - Game().base));
    return true;
}

void SetCaptureFsrSkip(int on)
{
    if (!g_ready) return;
    if (g_mode.exchange(on) != on)
        Log(on ? "[capfsr] CaptureFsrCopySkip=1: scene captures that FSR does not upscale make no copy for it"
               : "[capfsr] CaptureFsrCopySkip=0: every scene capture makes a copy for FSR, as the game does");
}

// render thread, in place of PostRenderOpaque (water_info.cpp's FsrHook): true = leave the copy out
bool CaptureFsrSkipNow(const void* views)
{
    if (!g_mode.load(std::memory_order_relaxed)) return false;
    const int kind = Kind(static_cast<const Views*>(views));
    if (kind == 1) g_skipped.fetch_add(1, std::memory_order_relaxed);
    else if (kind == 2) g_upscaled.fetch_add(1, std::memory_order_relaxed);
    return kind == 1;
}

void LogCaptureFsrSkipStats()
{
    const uint64_t s = g_skipped.exchange(0), u = g_upscaled.exchange(0);
    if (s || u)
        Log("[capfsr] since last report: %llu scene captures without FSR's copy, %llu left to the game (FSR upscales them)",
            static_cast<unsigned long long>(s), static_cast<unsigned long long>(u));
}

// self-test: fake views and families with the given layout. 0 = all passed, else a bit per failed case.
int CaptureFsrSkipTestLogic()
{
    const CaptureFsrSites keep = g_s;
    const int mode = g_mode.load();
    g_s = {};
    g_s.capture = 0x41;
    g_s.family = 0x10;
    g_s.upscaler = 0x118;
    alignas(8) uint8_t views[2][0x60] = {}, famA[0x120] = {}, famB[0x120] = {};
    const auto setView = [&](int i, bool capture, uint8_t* family) {
        views[i][0x41] = capture ? 1 : 0;
        memcpy(views[i] + 0x10, &family, sizeof family);
    };
    const auto setUpscaler = [](uint8_t* family, uint64_t v) { memcpy(family + 0x118, &v, sizeof v); };
    Views v{views[0], 0x60, 1};
    int bad = 0;
    const auto want = [&](int bit, bool skip) { if (CaptureFsrSkipNow(&v) != skip) bad |= 1 << bit; };
    setView(0, true, famA);
    g_mode = 0;
    want(0, false);  // key off: the game's copy
    g_mode = 1;
    want(1, true);   // a capture without an upscaler
    setView(0, false, famA);
    want(2, false);  // the world view without an upscaler (FSR off): the game's
    setView(0, true, famA);
    setUpscaler(famA, 0x1234);
    want(3, false);  // a capture that is upscaled
    setUpscaler(famA, 0);
    setView(1, false, famB);
    v.num = 2;
    want(4, false);  // two views, one no capture
    setView(1, true, famB);
    want(5, true);
    setUpscaler(famB, 1);
    want(6, false);  // two captures, the second upscaled
    setView(1, true, nullptr);
    want(7, false);  // no family
    v.num = 0;
    want(8, false);
    v.num = 1;
    v.data = nullptr;
    want(9, false);
    if (CaptureFsrSkipNow(nullptr)) bad |= 1 << 10;
    g_s = keep;
    g_mode = mode;
    g_skipped = 0;
    g_upscaled = 0;
    return bad;
}

}  // namespace opf
