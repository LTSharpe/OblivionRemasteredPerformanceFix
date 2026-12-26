// LoadingScreenKeepsMoving: the rules, without any engine call (loading_redraw.cpp uses them, the self-test runs them with
// fakes). What each rule is for is told at the top of loading_redraw.cpp.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <cstring>

namespace opf::loadmove {

// Why a frame was not captured or a redraw did not start. Go = nothing in the way.
enum class Why : uint8_t {
    Go,
    Off,           // key off, or switched off for the session
    NoCapture,     // no captured frame
    Hold,          // the RHI thread has not confirmed that the frame's draw buffer is kept
    Record,        // the game thread has started a newer frame (or the frame has no record)
    InPost,        // the game thread is inside the Slate draw call
    Flush,         // a FlushRenderingCommands by a caller we have not read
    Gc,            // a garbage collection runs, or ran between the frame's post and its draw
    Fence,         // the RHI thread has not finished the frame's (or the last redraw's) present
    Frame,         // the render thread is not inside a frame (after EndFrame)
    Suspended,     // the engine's own "flush running" / "rendering suspended"
    Fg,            // frame generation is on, changing, or was off for too few frames
    Minimised,
    Size,          // the viewport changed size
    Page,          // no loading page on screen
    Pace,          // too soon after the last present
    Slow,          // redraws were slow on this page: stopped until the next page
    Lost,          // a texture or material of the frame is gone or was replaced
    Kind,          // a batch of a kind we do not redraw
    FontMaterial,  // text drawn with a material (the kept buffer would root it)
    MultiDraw,     // more than one window, or the window drawn twice in one frame
    HdrComposite,  // HDR with UI composition
    Nested,        // a Slate draw with no viewport draw before it (the game's nested tick)
    World,         // the world was drawn behind the page in this frame
    Lists,         // (not used any more: the set of known element lists replaces its oldest entry instead of filling up)
    Dlss,          // DLSS frame generation on, or its library loaded and the setting not readable
    OtherFg,       // another maker's frame generation library or a swap-chain layer is loaded
    LayerUnread,   // the loaded modules have not been read for such a layer yet, or not since another DLL was loaded
    TooMany,       // more textures and materials (or batches) in the frame than are checked
    Busy,          // not a rule: the render thread was in one long piece of its own work, no heartbeat ran in between
    Count
};
inline const char* WhyName(Why w)
{
    static const char* const names[] = {"go",   "off",  "no-capture", "hold",  "record",    "in-post",       "flush",      "gc",
                                        "fence", "frame", "suspended",  "fg",    "minimised", "size",          "page",       "pace",
                                        "slow", "lost", "kind",       "font-material", "multi-draw", "hdr-composite", "nested", "world",
                                        "lists", "dlss", "other-fg", "layer-unread", "too-many-textures", "drawing-thread-busy"};
    return static_cast<size_t>(w) < std::size(names) ? names[static_cast<size_t>(w)] : "?";
}

// ---- frame records: the game thread writes one per frame it posts, the render thread reads ----
constexpr uint32_t kRecords = 8, kRecordLists = 4;

struct RecordView {
    uint32_t id = 0;
    bool posted = false, exited = false, viewportDrawn = false, hideBit = false, pageUp = false;
    uint32_t nLists = 0, flushAtPost = 0, flushAtExit = 0, gcEpoch = 0;
    const void* lists[kRecordLists] = {};
    bool Names(const void* list) const
    {
        for (uint32_t i = 0; i < nLists && i < kRecordLists; ++i)
            if (lists[i] == list) return true;
        return false;
    }
};

class Records {
    enum : uint32_t { kPosted = 1, kExited = 2, kViewport = 4, kHide = 8, kPage = 16 };
    struct Slot {
        std::atomic<uint32_t> id{0};  // 0 while it is rewritten
        std::atomic<uint32_t> bits{0}, nLists{0}, flushAtPost{0}, flushAtExit{0}, gcEpoch{0};
        std::atomic<const void*> lists[kRecordLists]{};
    };
    Slot slots_[kRecords];
    std::atomic<uint32_t> newest_{0};
    uint32_t open_ = 0;  // game thread: a viewport draw opened this record and no Slate draw has completed it
    uint32_t cur_ = 0;   // game thread: the record of the Slate draw in progress

    Slot& Fresh(uint32_t id, uint32_t bits)
    {
        Slot& s = slots_[id % kRecords];
        s.id.store(0);
        s.bits.store(bits);
        s.nLists.store(0);
        s.id.store(id);
        newest_.store(id);  // from here the gate is closed for every older frame
        return s;
    }

public:
    // game thread, UGameEngine::RedrawViewports entry: a viewport draw is coming for the frame that starts here
    uint32_t ViewportDraw(bool hideBit)
    {
        const uint32_t id = newest_.load() + 1;
        Fresh(id, kViewport | (hideBit ? kHide : 0u));
        open_ = id;
        return id;
    }
    // game thread, DrawWindows_Private entry: the frame's element lists (one per window drawn)
    uint32_t Post(const void* const* lists, uint32_t n, bool pageUp, uint32_t flushSeq, uint32_t gcEpoch)
    {
        uint32_t id = open_;
        Slot* s;
        if (id) s = &slots_[id % kRecords];
        else {
            id = newest_.load() + 1;
            s = &Fresh(id, 0);
        }
        open_ = 0;
        cur_ = id;
        for (uint32_t i = 0; i < kRecordLists; ++i) s->lists[i].store(i < n ? lists[i] : nullptr);
        s->nLists.store(n);
        s->flushAtPost.store(flushSeq);
        s->gcEpoch.store(gcEpoch);
        s->bits.fetch_or(kPosted | (pageUp ? kPage : 0u));  // last: a reader that sees "posted" sees the rest
        return id;
    }
    // game thread, DrawWindows_Private exit
    void Exit(uint32_t flushSeq)
    {
        if (!cur_) return;
        Slot& s = slots_[cur_ % kRecords];
        if (s.id.load() == cur_) {
            s.flushAtExit.store(flushSeq);
            s.bits.fetch_or(kExited);
        }
        cur_ = 0;
    }
    uint32_t Newest() const { return newest_.load(); }
    bool Read(uint32_t id, RecordView* out) const
    {
        if (!id) return false;
        const Slot& s = slots_[id % kRecords];
        if (s.id.load() != id) return false;
        const uint32_t bits = s.bits.load();
        RecordView v;
        v.id = id;
        v.posted = bits & kPosted;
        v.exited = bits & kExited;
        v.viewportDrawn = bits & kViewport;
        v.hideBit = bits & kHide;
        v.pageUp = bits & kPage;
        v.nLists = s.nLists.load();
        v.flushAtPost = s.flushAtPost.load();
        v.flushAtExit = s.flushAtExit.load();
        v.gcEpoch = s.gcEpoch.load();
        for (uint32_t i = 0; i < kRecordLists; ++i) v.lists[i] = s.lists[i].load();
        if (s.id.load() != id) return false;  // rewritten meanwhile
        *out = v;
        return true;
    }
    // render thread: the newest posted record that names this element list (a draw can be a frame or two behind)
    bool FindByList(const void* list, RecordView* out) const
    {
        const uint32_t newest = newest_.load();
        for (uint32_t k = 0; k < kRecords && k < newest; ++k) {
            RecordView v;
            if (Read(newest - k, &v) && v.posted && v.Names(list)) {
                *out = v;
                return true;
            }
        }
        return false;
    }
};

// ---- the gate: may a redraw of the captured frame start now? ----
struct GateIn {
    bool on = false, captureValid = false, holdConfirmed = false, pageUp = false;
    uint32_t captureRecord = 0, newestRecord = 0;
    bool inPost = false, recordExited = false;
    uint32_t flushSeq = 0, flushAtPost = 0, flushAtExit = 0;
    int gcPause = 0;
    bool fencesPassed = false, inFrame = false, engineFlush = false, suspended = false;
    bool minimised = false, sizeSame = true;
};
inline Why Gate(const GateIn& in)
{
    if (!in.on) return Why::Off;
    if (!in.captureValid) return Why::NoCapture;
    if (!in.pageUp) return Why::Page;
    if (in.captureRecord != in.newestRecord) return Why::Record;
    if (in.inPost || !in.recordExited) return Why::InPost;
    if (in.flushSeq != in.flushAtPost || in.flushSeq != in.flushAtExit) return Why::Flush;
    if (in.gcPause != 0) return Why::Gc;
    if (in.engineFlush || in.suspended) return Why::Suspended;
    if (!in.inFrame) return Why::Frame;
    if (!in.holdConfirmed) return Why::Hold;
    if (!in.fencesPassed) return Why::Fence;
    if (in.minimised) return Why::Minimised;
    if (!in.sizeSame) return Why::Size;
    return Why::Go;
}

// ---- the hold: "the render thread names, the RHI thread holds" ----
// A draw buffer stays locked (its element lists are not emptied) from its own unlock until the next unlock of a buffer of
// the game window. Buffers whose lists the render thread never drew (the 3D widget renderer's, the movie player's) pass.
struct Hold {
    static constexpr int kKnown = 16;
    std::atomic<const void*> known[kKnown]{};
    std::atomic<int> nKnown{0};
    std::atomic<const void*> named{nullptr};     // render thread: the list of the valid capture, or null
    std::atomic<const void*> heldList{nullptr};  // RHI thread: the list whose buffer is kept locked now
    std::atomic<bool> on{false};                 // off: nothing new is kept (a kept buffer goes at the next unlock)
    void* heldBuffer = nullptr;                  // RHI thread only
    std::atomic<uint32_t> kept{0}, released{0}, foreign{0}, faults{0};

    bool IsKnown(const void* list) const
    {
        const int n = std::min(nKnown.load(), kKnown);
        for (int i = 0; i < n; ++i)
            if (known[i].load() == list) return true;
        return false;
    }
    // Render thread, at every draw of a window. The set holds the last 16 different lists drawn and replaces its oldest
    // entry: the engine makes new lists at every world clean-up (its draw buffers empty their list pools when the
    // renderer's resource version goes up), so over a session any number of addresses comes by. A list in use is drawn,
    // and with that known again, before the unlock of its buffer. An address left in the set that later belongs to
    // another renderer's list can at worst end a hold early (that frame is then not redrawn). nKnown counts every entry made.
    void Know(const void* list)
    {
        if (IsKnown(list)) return;
        const int n = nKnown.load();
        known[n % kKnown].store(list);
        nKnown.store(n + 1);
    }
    // RHI thread (the render thread when there is none), in place of FSlateDrawBuffer::Unlock(buffer).
    // listsOf(buffer, out, cap) -> count; unlock(buffer) = the game's Unlock; locked(buffer) = its locked flag.
    template <class ListsOf, class Unlock, class Locked> void OnUnlock(void* buffer, ListsOf&& listsOf, Unlock&& unlock, Locked&& locked)
    {
        const void* lists[8];
        const uint32_t n = listsOf(buffer, lists, 8u);
        bool game = false;
        for (uint32_t i = 0; i < n && i < 8; ++i) game = game || IsKnown(lists[i]);
        if (!game) {  // not a buffer of the game window: never touches the hold
            foreign.fetch_add(1, std::memory_order_relaxed);
            unlock(buffer);
            return;
        }
        if (!locked(buffer)) {  // must not happen: stock only unlocks what it locked
            faults.fetch_add(1);
            on.store(false);
        }
        if (heldBuffer && heldBuffer != buffer) {  // the buffer kept before goes first, in RHI order
            void* const prev = heldBuffer;
            heldBuffer = nullptr;
            heldList.store(nullptr);
            released.fetch_add(1, std::memory_order_relaxed);
            unlock(prev);
        }
        const void* const want = on.load() ? named.load() : nullptr;
        bool owns = false;
        for (uint32_t i = 0; want && i < n && i < 8; ++i) owns = owns || lists[i] == want;
        if (owns) {
            heldBuffer = buffer;
            heldList.store(want);
            kept.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (heldBuffer == buffer) {
            heldBuffer = nullptr;
            heldList.store(nullptr);
        }
        unlock(buffer);
    }
};

// ---- the flush rule's one exception (lab): a flush whose caller returns to this exe offset does not end the redraws ----
// 0 on either side never matches: a caller outside the game's code has offset 0, and 0 is "no exception".
inline bool FlushAllowed(uint32_t callerRva, uint32_t allowedRva) { return allowedRva != 0 && callerRva == allowedRva; }

// ---- the stop barrier (garbage collection only) ----
struct Barrier {
    std::atomic<int> gcPause{0};
    std::atomic<int> inFlight{0};
    // render thread: before reading anything a collection can free. False = a collection is starting or running.
    bool Enter()
    {
        inFlight.store(1);
        if (gcPause.load() != 0) {
            inFlight.store(0);
            return false;
        }
        return true;
    }
    void Leave() { inFlight.store(0); }
    // game thread, before the collection: returns once no redraw or capture is in flight; none can start until Resume.
    // pump() waits about a millisecond and dispatches window messages sent to this thread.
    template <class Pump> uint32_t Stop(Pump&& pump)
    {
        gcPause.fetch_add(1);
        uint32_t waits = 0;
        while (inFlight.load() != 0) {
            pump();
            ++waits;
        }
        return waits;
    }
    void Resume() { gcPause.fetch_sub(1); }
};

// ---- what a redraw reads besides the kept list: checked before every redraw ----
constexpr uint32_t kResObject = 0x08, kResProxy = 0x10;  // FSlateUTextureResource / FSlateMaterialResource: UObject, render proxy
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
struct ResEntry {
    const uint8_t* res = nullptr;    // the resource struct (owned by the resource manager, never freed, reused)
    const uint8_t* obj = nullptr;    // its UTexture / UMaterialInterface at capture (null: the struct had none)
    const uint8_t* proxy = nullptr;  // material: its render proxy at capture
    int32_t index = -1, serial = 0;  // the object's slot in the object array and that slot's serial number at capture
    bool material = false;
};
struct ObjItem {
    const uint8_t* obj = nullptr;
    int32_t flags = 0, serial = 0;
    bool ok = false;
};
// itemOf(index) -> ObjItem. True = the struct still names the same live object (and proxy).
template <class ItemOf> bool ResStill(const ResEntry& e, ItemOf&& itemOf)
{
    const uint8_t* obj;
    memcpy(&obj, e.res + kResObject, sizeof obj);
    if (obj != e.obj) return false;
    if (e.material) {
        const uint8_t* proxy;
        memcpy(&proxy, e.res + kResProxy, sizeof proxy);
        if (proxy != e.proxy) return false;
    }
    if (!e.obj) return true;
    const ObjItem it = itemOf(e.index);
    return it.ok && it.obj == e.obj && it.serial == e.serial && !(it.flags & kItemDead);
}

// ---- the picture's vertices and indices, as the engine last sent them to the graphics card ----
// The engine's draw writes the list's vertices and indices into two buffers of the drawing policy, and D3D12 takes a new block of
// the whole buffer size for every such write (2.4 MB: 50000 vertices of 44 bytes and as many indices of 4), given back only when a
// frame of the game ends. An extra picture shows the same list, so what the last real draw sent is still there and right.
constexpr int64_t kVertexBytes = 0x2C, kIndexBytes = 4;
struct DrawData {
    const void *vertexBuffer = nullptr, *indexBuffer = nullptr;  // the policy's two buffers
    int32_t vertexSize = 0, indexSize = 0;                        // their sizes, bytes
    int32_t vertexUsed = 0, indexUsed = 0;                        // bytes the engine's last write put into them
    int32_t vertices = 0, indices = 0;                            // what the element list holds
};
// The two buffers hold as much as this list has: asked right after the list's own draw. False = nothing is known about them.
inline bool DrawDataSent(const DrawData& d)
{
    return d.vertexBuffer && d.indexBuffer && d.vertices > 0 && d.indices > 0 && d.vertexUsed == d.vertices * kVertexBytes &&
           d.indexUsed == d.indices * kIndexBytes && d.vertexSize >= d.vertexUsed && d.indexSize >= d.indexUsed;
}
// Nothing was written into them, and they were not made anew, since `sent` was read
inline bool DrawDataSame(const DrawData& sent, const DrawData& now)
{
    return sent.vertexBuffer == now.vertexBuffer && sent.indexBuffer == now.indexBuffer && sent.vertexSize == now.vertexSize &&
           sent.indexSize == now.indexSize && sent.vertexUsed == now.vertexUsed && sent.indexUsed == now.indexUsed &&
           sent.vertices == now.vertices && sent.indices == now.indices;
}

// ---- batch kinds: plain, object texture, material, font atlas; nothing else is redrawn ----
// ESlateShader: 2 GrayscaleFont, 3 ColorFont, 6 PostProcess. ESlateShaderResource: 0 NativeTexture, 1 TextureObject,
// 2 Material, 3 PostProcess, 4 Invalid; -1 here = the batch has no resource.
enum class BatchKind : uint8_t { Plain, Texture, Material, Font, Refused };
inline BatchKind ClassifyBatch(uint8_t shaderType, bool customDrawer, bool instanceData, int resourceType, bool materialMask, Why* why)
{
    *why = Why::Kind;
    if (customDrawer || instanceData || shaderType == 6 || shaderType > 7) return BatchKind::Refused;
    const bool font = shaderType == 2 || shaderType == 3;
    switch (resourceType) {
    case -1: *why = Why::Go; return BatchKind::Plain;
    case 0:  // a native texture: only the font cache's atlas pages (their owner frees them behind a flush we see)
        if (!font) return BatchKind::Refused;
        *why = Why::Go;
        return BatchKind::Font;
    case 1: *why = Why::Go; return BatchKind::Texture;
    case 2:
        if (font) {  // a kept buffer is a GC root for the materials of its text: not kept
            *why = Why::FontMaterial;
            return BatchKind::Refused;
        }
        if (materialMask) return BatchKind::Refused;
        *why = Why::Go;
        return BatchKind::Material;
    default: return BatchKind::Refused;
    }
}

// ---- frame generation ----
// Other makers' generation. Only what is loaded can be seen, not whether it generates right now, so for those that
// present through a swap chain of their own "loaded" is a no, whatever the game's DLSS setting says (XeSS frame generation,
// OptiScaler, DLSS Enabler, dlssg_to_fsr3, a DXGI proxy), and for NVIDIA Smooth Motion in the driver (NvPresent64.dll).
// DLSS's own library is loaded on every card that can run it, on or off: there the game's setting decides, and the library
// only when that setting cannot be read. "Not looked yet" is a no.
struct OtherFg {
    int key = 1;                    // 3 (lab): other makers' libraries and layers are ignored
    int dlssSetting = -1;           // r.Streamline.DLSSG.Enable: 0 / 1, -1 = not found
    bool foreignGenerator = false;  // libxess_fg.dll, dlssg_to_fsr3 or NvPresent64.dll loaded, or a swap-chain layer found
    bool layerLooked = false;       // the loaded modules were read for such a layer, and no DLL was loaded since
    bool dlssLibrary = false;       // sl.dlss_g.dll or nvngx_dlssg.dll loaded
};
inline Why OtherFgRule(const OtherFg& f)
{
    if (f.key == 3) return Why::Go;
    if (f.dlssSetting > 0) return Why::Dlss;
    if (f.foreignGenerator) return Why::OtherFg;
    if (!f.layerLooked) return Why::LayerUnread;
    if (f.dlssSetting < 0 && f.dlssLibrary) return Why::Dlss;  // cannot tell whether it is on
    return Why::Go;
}

enum class FgVerdict : uint8_t { Go, Pause, StopPage, OffSession };
struct FgIn : OtherFg {
    int quiet = 1;                   // FrameGenPresentsQuiet(): 1 = AMD's is configured off and no configure is under way
    uint32_t switchesNow = 0;        // FrameGenSwitches()
    uint32_t switchesAtCapture = 0;  // ... when the captured frame's draw returned
    bool pageHasCapture = false;     // a frame of this page was captured before
    uint32_t switchesAtPageFirst = 0;
    uint32_t offFrames = 0, need = 1;  // real frames in a row drawn with frame generation off, the last one fenced by the gate
};
inline FgVerdict FgRule(const FgIn& f)
{
    if (OtherFgRule(f) != Why::Go) return f.dlssSetting > 0 ? FgVerdict::OffSession : FgVerdict::Pause;
    if (f.pageHasCapture && f.switchesNow != f.switchesAtPageFirst) return FgVerdict::StopPage;  // an "on" after the first capture
    if (f.quiet != 1) return FgVerdict::Pause;
    if (f.switchesNow != f.switchesAtCapture) return FgVerdict::Pause;
    if (f.offFrames < f.need) return FgVerdict::Pause;
    return FgVerdict::Go;
}

// ---- pacing (times in microseconds) ----
struct PacerCfg {
    uint32_t maxRunMs = 8000, maxRunSlowMs = 30000;
};
struct Pacer {
    static constexpr uint32_t kStartFloorUs = 22000, kStepUs = 15500, kSlowStepUs = 100000, kSlowRedrawUs = 8000;
    uint64_t lastPresentUs = 0, lastRealUs = 0, lastSlotUs = 0, runStartUs = 0;
    uint32_t intervalsUs[8] = {};
    uint32_t nIntervals = 0, at = 0, skip = 0;
    uint32_t pageRedraws = 0, pageSlow = 0;
    bool pageStopped = false;

    void Page()
    {
        pageRedraws = pageSlow = 0;
        pageStopped = false;
    }
    // a real frame was drawn and presented: every run cap is re-armed
    void RealPresent(uint64_t nowUs)
    {
        if (lastRealUs && nowUs > lastRealUs) {
            intervalsUs[at] = static_cast<uint32_t>(std::min<uint64_t>(nowUs - lastRealUs, 1000000));
            at = (at + 1) % 8;
            if (nIntervals < 8) ++nIntervals;
        }
        lastRealUs = lastPresentUs = nowUs;
        runStartUs = 0;
        lastSlotUs = 0;
        skip = 0;
    }
    uint32_t MedianUs() const
    {
        if (nIntervals < 3) return 0;
        uint32_t v[8];
        memcpy(v, intervalsUs, sizeof v);
        std::sort(v, v + nIntervals);
        return v[nIntervals / 2];
    }
    // no present for this long: the game thread has missed its own frame, a redraw may fill in
    uint32_t StartUs() const { return std::max<uint32_t>(kStartFloorUs, MedianUs() + MedianUs() / 2); }
    Why Want(uint64_t nowUs, const PacerCfg& cfg)
    {
        if (pageStopped) return Why::Slow;
        if (!lastPresentUs || nowUs < lastPresentUs) return Why::Pace;
        const uint64_t since = nowUs - std::max(lastPresentUs, lastSlotUs);
        uint64_t need = runStartUs ? kStepUs : StartUs();
        if (runStartUs) {
            const uint64_t run = nowUs - runStartUs;
            if (run > uint64_t{cfg.maxRunSlowMs} * 1000) return Why::Pace;  // none until the next real frame
            if (run > uint64_t{cfg.maxRunMs} * 1000) need = kSlowStepUs;
        }
        if (nowUs < std::max(lastPresentUs, lastSlotUs) || since < need) return Why::Pace;
        if (skip) {  // after a slow redraw: this slot is left out
            --skip;
            lastSlotUs = nowUs;
            return Why::Pace;
        }
        return Why::Go;
    }
    void Redraw(uint64_t endUs, uint32_t tookUs)
    {
        lastPresentUs = endUs;
        if (!runStartUs) runStartUs = endUs;
        ++pageRedraws;
        if (tookUs > kSlowRedrawUs) {
            ++pageSlow;
            skip = 4;
        }
        if (pageRedraws >= 10 && pageSlow * 2 > pageRedraws) pageStopped = true;  // this page only, never the session
    }
};

// ---- what a stretch without a picture was made of ----
// Every heartbeat charges the time since the one before (or since the last picture) to the rule that said no in it. A longer
// silence of the heartbeat itself is the render thread's own work: the heartbeat is a render command and waits its turn.
struct StandTime {
    static constexpr uint32_t kBusyUs = 25000, kSeenUs = 28000, kStandUs = 50000;
    uint64_t us[static_cast<size_t>(Why::Count)] = {};
    uint64_t markUs = 0;  // charged up to here
    void Charge(uint64_t nowUs, Why why)
    {
        if (markUs && nowUs > markUs) us[static_cast<size_t>(nowUs - markUs > kBusyUs ? Why::Busy : why)] += nowUs - markUs;
        markUs = nowUs;
    }
    Why Most() const
    {
        size_t best = 0;
        for (size_t i = 1; i < std::size(us); ++i)
            if (us[i] > us[best]) best = i;
        return static_cast<Why>(best);
    }
    void Clear(uint64_t nowUs)
    {
        for (uint64_t& v : us) v = 0;
        markUs = nowUs;
    }
};

// ---- the time a material sees ("world time", seconds): it never steps back while a page is up ----
struct ShownTime {
    double shown = 0;
    bool has = false;
    double Redraw(double capturedWorld, double elapsed)
    {
        double w = capturedWorld + (elapsed > 0 ? elapsed : 0);
        if (has && w < shown) w = shown;
        shown = w;
        has = true;
        return w;
    }
    // a real frame while the page is up: true = drawn with the time already shown instead of its own, earlier one
    bool Clamp(double* world) const
    {
        if (!has || !(*world < shown)) return false;
        *world = shown;
        return true;
    }
    void PageDown() { has = false; }
};

}  // namespace opf::loadmove
