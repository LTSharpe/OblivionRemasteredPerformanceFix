// GpuMenuShot self-test (worker gpushot; public since 1.3.0, port130k), included by selftest.cpp:
//  - every site is found by pattern on the mapped exe (RHICopyTexture and its barrier / residency calls, its command-list
//    offsets (G-S3), its one context vtable slot, the state-cache flags, UTexture::SetResource, the backdrop handler and its
//    CreateTexture2DFromImage call); on build 19115871 at the known addresses;
//  - the shader's integer arithmetic (gpu_menu_shot.cpp's CPU twin) equals fix 40's conversion + fix 10's 2x2 filter on random
//    pictures of many sizes (edges: 1x1, one row, one column, odd sizes);
//  - the real compute shader on this PC's GPU (D3D12, a few small dispatches) gives the same bytes as the CPU twin, with the
//    game's SDR tables and with random tables (the HDR route uses other tables through the same code). Skipped without D3D12.
#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

namespace gpushot_test {

inline uint32_t Rnd(uint32_t& s) { s = s * 1664525u + 1013904223u; return s ^ (s >> 13); }

inline void SdrTables(std::vector<uint32_t>& lut)
{
    lut.assign(3328, 0);
    for (uint32_t i = 0; i < 256; ++i) lut[3072 + i] = i;  // identity byte table
    for (uint32_t v = 0; v < 1024; ++v) {
        const uint32_t px[3] = {v << 20, v << 10, v};
        uint32_t c[3] = {};
        ConvertR10G10B10A2ToColor(3, 1, reinterpret_cast<const uint8_t*>(px), 12, c);
        lut[v] = c[0] & 0xFF;
        lut[1024 + v] = (c[1] >> 8) & 0xFF;
        lut[2048 + v] = (c[2] >> 16) & 0xFF;
    }
}

// The real shader on a D3D12 device: returns -1 when no device (skipped), else the number of mismatching pictures.
inline int GpuRun(const std::vector<uint32_t>& lutSdr)
{
    HMODULE d3d = LoadLibraryW(L"d3d12.dll");
    if (!d3d) return -1;
    using CreateFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    auto create = reinterpret_cast<CreateFn>(GetProcAddress(d3d, "D3D12CreateDevice"));
    ID3D12Device* dev = nullptr;
    if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) return -1;
    ID3D12CommandQueue* q = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cl = nullptr;
    ID3D12Fence* fence = nullptr;
    ID3D12RootSignature* rs = nullptr;
    ID3D12PipelineState* pso = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    int bad = 0;
    if (FAILED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))) || FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
        FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) {
        dev->Release();
        return -1;
    }
    size_t blobSize = 0;
    const unsigned char* blob = GpuMenuShotShaderBlob(&blobSize);
    if (FAILED(dev->CreateRootSignature(0, blob, blobSize, IID_PPV_ARGS(&rs)))) { printf("    root signature failed\n"); return 99; }
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = rs;
    pd.CS = {blob, blobSize};
    if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso)))) { printf("    pipeline failed\n"); return 99; }
    auto buffer = [&](D3D12_HEAP_TYPE heap, uint64_t bytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES st) {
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
        dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, IID_PPV_ARGS(&r));
        return r;
    };
    const int sizes[][2] = {{1, 1}, {1, 7}, {9, 1}, {2, 2}, {3, 5}, {64, 64}, {257, 129}, {333, 77}, {1280, 720}};
    uint32_t seed = 777;
    UINT64 fv = 0;
    for (int pass = 0; pass < 3; ++pass) {
        std::vector<uint32_t> lut = lutSdr;
        if (pass == 1)
            for (auto& v : lut) v = Rnd(seed) & 0xFF;
        if (pass == 2) {  // HdrMenuBackground's byte table (UI white 200 nits) after the SDR tables
            uint8_t t[256];
            HdrMenuBackgroundTable(200.0f, t);
            for (int i = 0; i < 256; ++i) lut[3072 + i] = t[i];
        }
        for (const auto& sz : sizes) {
            const int w = sz[0], h = sz[1];
            const uint32_t pitch = (static_cast<uint32_t>(w) * 4 + 255) & ~255u;
            std::vector<uint32_t> src(static_cast<size_t>(w) * h), ref(src.size());
            for (auto& p : src) p = Rnd(seed);
            GpuMenuShotTestReference(src.data(), w, h, lut.data(), ref.data());
            ID3D12Resource* up = buffer(D3D12_HEAP_TYPE_UPLOAD, 3328 * 4 + static_cast<uint64_t>(pitch) * h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
            ID3D12Resource* out = buffer(D3D12_HEAP_TYPE_DEFAULT, static_cast<uint64_t>(pitch) * h, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
            ID3D12Resource* rb = buffer(D3D12_HEAP_TYPE_READBACK, static_cast<uint64_t>(pitch) * h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
            if (!up || !out || !rb) { ++bad; continue; }
            uint8_t* m = nullptr;
            up->Map(0, nullptr, reinterpret_cast<void**>(&m));
            memcpy(m, lut.data(), 3328 * 4);
            for (int y = 0; y < h; ++y) memcpy(m + 3328 * 4 + static_cast<size_t>(y) * pitch, src.data() + static_cast<size_t>(y) * w, static_cast<size_t>(w) * 4);
            up->Unmap(0, nullptr);
            alloc->Reset();
            if (!cl) dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&cl));
            else cl->Reset(alloc, nullptr);
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = out;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
            b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            cl->ResourceBarrier(1, &b);
            const uint32_t consts[4] = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), pitch / 4, pitch / 4};
            cl->SetComputeRootSignature(rs);
            cl->SetPipelineState(pso);
            cl->SetComputeRoot32BitConstants(0, 4, consts, 0);
            cl->SetComputeRootShaderResourceView(1, up->GetGPUVirtualAddress());
            cl->SetComputeRootShaderResourceView(2, up->GetGPUVirtualAddress() + 3328 * 4);
            cl->SetComputeRootUnorderedAccessView(3, out->GetGPUVirtualAddress());
            cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            cl->ResourceBarrier(1, &b);
            cl->CopyBufferRegion(rb, 0, out, 0, static_cast<uint64_t>(pitch) * h);
            cl->Close();
            ID3D12CommandList* lists[] = {cl};
            q->ExecuteCommandLists(1, lists);
            q->Signal(fence, ++fv);
            while (fence->GetCompletedValue() < fv) Sleep(1);
            uint8_t* r = nullptr;
            rb->Map(0, nullptr, reinterpret_cast<void**>(&r));
            bool same = r != nullptr;
            for (int y = 0; same && y < h; ++y)
                same = memcmp(r + static_cast<size_t>(y) * pitch, ref.data() + static_cast<size_t>(y) * w, static_cast<size_t>(w) * 4) == 0;
            rb->Unmap(0, nullptr);
            if (!same) {
                ++bad;
                printf("    GPU shader differs at %dx%d (%s tables)\n", w, h, pass == 0 ? "SDR" : pass == 1 ? "random" : "SDR + HDR background");
            }
            up->Release();
            out->Release();
            rb->Release();
        }
    }
    if (cl) cl->Release();
    pso->Release();
    rs->Release();
    fence->Release();
    alloc->Release();
    q->Release();
    dev->Release();
    return bad;
}

}  // namespace gpushot_test

static void GpuShotRun(const GameModule& game)
{
    {
        GpuMenuShotSites s{};
        const char* why = GpuMenuShotDiscover(game, &s);
        Check(why == nullptr, "GpuMenuShot: every site found by pattern on the mapped exe (incl. RHICopyTexture's list offsets)");
        if (why) printf("    missing: %s\n", why);
        else Check(*s.copySlot == s.copyTexture && s.createTexCall == s.handler + 0xA4, "GpuMenuShot: the vtable slot holds RHICopyTexture");
        if (!why && game.timeDateStamp == 0xF19077A4u)
            Check(s.copyTexture - game.base == 0x254BF50 && s.handler - game.base == 0x4924EF0 && s.service - game.base == 0x48C2AF0,
                  "GpuMenuShot: build 19115871's RHICopyTexture exe+0x254BF50, handler exe+0x4924EF0, service exe+0x48C2AF0");
        // GpuMenuShotSpare (menushotspare): the handler builds the image view it passes to CreateTexture2DFromImage as the spare's
        // call assumes (SizeX = w, SizeY = h, 1 slice, BGRA8, sRGB, RawData at +0x10), and the spare's logic works on a fake GUObjectArray.
        if (!why) Check(GpuMenuShotViewBuildFound(s.handler), "GpuMenuShotSpare: the handler's image view is built as the spare's call assumes");
        {
            const int bad = GpuMenuShotSpareTestLogic();
            Check(bad == 0, "GpuMenuShotSpare: rooting, liveness, hand-out and make rules (estimate ageing included) on a fake GUObjectArray");
            if (bad) printf("    spare logic failed bits: 0x%X\n", bad);
        }
        {   // spareup2 review S3-4: the upload pool behind the loading screen, decided frame by frame (UpScreenStep)
            const int bad = GpuMenuShotUpScreenTest();
            Check(bad == 0, "GpuMenuShotSpareUploadAhead (spareup2): behind the loading screen, an interior entry requests once its use fell "
                            "and settled, an exit (rising, or under 1.5 GB below its highest) never does, nothing after the 350 ms window "
                            "or the fade-in, the watch gives it back when the use climbs back, a new screen starts over; firstbuild2: one check for the "
                            "spare's pool and GpuMenuShotBuffersAhead's pair together, the watch ends 5 s after the request with the area flag stuck (11 cases)");
            if (bad) printf("    behind-the-screen decision failed bits: 0x%X\n", bad);
        }
        {   // maptouch3: the service's picture, made on the helper and taken over on the game thread
            const int bad = GpuMenuShotDeliveryTest();
            Check(bad == 0, "GpuMenuShot: the service's picture is copied off the game thread, taken over or given back (15 cases)");
            if (bad) printf("    delivery failed bits: 0x%X\n", bad);
        }
        {   // GpuMenuShotProbeAhead (mapbuild13, L1): the probe-ahead rule
            GpuMenuShotProbeAheadView v;
            v.keyOn = v.installed = true;
            v.mode = 1;
            v.setup = 0;
            v.svcIdle = v.jobsIdle = true;
            v.sinceLastMs = 1e9;
            v.playSeen = true;
            int bad = 0;
            if (GpuMenuShotProbeAheadRule(v) != nullptr) bad |= 1;           // unknown format, never probed: go
            GpuMenuShotProbeAheadView w = v;
            w.keyOn = false;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 2;                      // key off
            w = v; w.mode = 0;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 4;                      // GpuMenuShot 0
            w = v; w.setup = -1;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 8;                      // gh54 setup not decided
            w = v; w.setup = 1;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 16;                     // gh54: not on this setup (Intel, layer)
            w = v; w.inTakeover = true;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 32;                     // inside a takeover
            w = v; w.svcIdle = false;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 64;                     // service picture in flight
            w = v; w.jobsIdle = false;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 128;                    // job in flight
            w = v; w.sinceLastMs = 100;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 256;                    // under 250 ms since the last probe
            w = v; w.formatKnown = true; w.sinceLastMs = 1000;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 512;                    // known: every 2 s only
            w.wanted = true;
            if (GpuMenuShotProbeAheadRule(w)) bad |= 1024;                    // known but a decline asked for a probe: go
            w = v; w.formatKnown = true; w.sinceLastMs = 2500;
            if (GpuMenuShotProbeAheadRule(w)) bad |= 2048;                    // known, 2.5 s: the periodic re-probe
            w = v; w.playSeen = false;
            if (!GpuMenuShotProbeAheadRule(w)) bad |= 4096;                   // before the first loading screen ended (review S2-1)
            Check(bad == 0, "GpuMenuShotProbeAhead: probe rule (key, GpuMenuShot mode, first loading screen ended, gh54 setup gate, nothing in flight, 250 ms / 2 s rate)");
            if (bad) printf("    probe-ahead rule failed bits: 0x%X\n", bad);
        }
        {  // GpuMenuShotBuffersAhead (firstbuild 2026-12-17): the rule
            GpuMenuShotBuffersAheadView v;
            v.keyOn = v.installed = v.loading = true;
            v.mode = 1, v.setup = -1, v.format = 18, v.w = 3840, v.h = 2160, v.vram = 1;
            int bad = 0, act = -1;
            if (GpuMenuShotBuffersAheadRule(v, &act) || act != 4) bad |= 1;                    // all fine, setup undecided: make
            GpuMenuShotBuffersAheadView w = v; w.keyOn = false;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 2;                   // key off
            w = v; w.loading = false;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 4;                   // not behind a loading screen
            w = v; w.relief = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 8;                   // relief: none made
            w = v; w.setup = 1;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 16;                  // gh54: not on this setup
            w = v; w.inFlight = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 32;                  // ours in flight
            w = v; w.format = -1;
            if (GpuMenuShotBuffersAheadRule(w, &act) || act != 2) bad |= 64;                   // not seen: probe
            w = v; w.format = 2;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 128;                 // another format
            w = v; w.vram = -1;
            if (GpuMenuShotBuffersAheadRule(w, &act) || act != 3) bad |= 256;                  // memory not read yet
            w = v; w.vram = 0;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 512;                 // near the budget
            w = v; w.haveBuffers = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 1024;                // made already (by a menu)
            w = v; w.made = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 2048;                // made ahead, all fine: kept
            w.relief = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 4096;                // ... relief: given back
            w.relief = false, w.setup = 1;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 8192;                // ... not on this setup: given back
            w.setup = 0, w.keyOn = false;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 16384;               // ... key off: given back
            w.keyOn = true, w.mode = 0;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 65536;               // ... GpuMenuShot off: given back (review3 S3-2)
            w = v; w.sinceTryMs = 100;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 32768;               // 250 ms between tries
            w = v; w.loadPeak = true;
            if (GpuMenuShotBuffersAheadRule(w, &act) || act != 4) bad |= 0x20000;              // T5: LoadPeakKeepsBack's episode: still made
            w = v; w.made = true, w.loadPeak = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 0x40000;             // ... made on this screen: kept
            w.laterScreen = true;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 0x80000;             // ... behind a later screen: given back
            w = v; w.made = true, w.laterScreen = true, w.laterScreenMs = 100;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 0) bad |= 0x100000;            // review4 S3-7: a later screen 100 ms up: kept
            w.laterScreenMs = 250;
            if (!GpuMenuShotBuffersAheadRule(w, &act) || act != 1) bad |= 0x200000;            // ... 200 ms up: given back before its arrival peak
            Check(bad == 0, "GpuMenuShotBuffersAhead: rule (behind a loading screen only, probe first, the arrival rule's allowance, LoadPeakKeepsBack's episode no block, relief / later screen's LoadPeakKeepsBack / any later screen 200 ms up (review4 S3-7) / setup / key / GpuMenuShot off give back)");
            if (bad) printf("    buffers-ahead rule failed bits: 0x%X\n", bad);
        }
        {  // pauseopen: the pair in a calm frame of play
            GpuMenuShotBuffersCalmView v;
            v.playing = v.vramRead = v.layerKnown = v.setUp = true;
            v.sinceLoadMs = 6000, v.calm = 10, v.format = 18, v.w = 3840, v.h = 2160, v.busyMs = 9, v.nowMs = 8;
            v.pairBytes = 2ull * 3840 * 4 * 2160, v.freeBytes = v.pairBytes + (1ull << 30);
            int bad = GpuMenuShotBuffersCalmRule(v) ? 1 : 0, bit = 1;
            const auto no = [&](auto change) {
                GpuMenuShotBuffersCalmView w = v;
                change(w);
                bit <<= 1;
                if (!GpuMenuShotBuffersCalmRule(w)) bad |= bit;
            };
            no([](auto& w) { w.playing = false; });         // a menu or a loading screen
            no([](auto& w) { w.sinceLoadMs = -1; });        // before the first loading screen
            no([](auto& w) { w.sinceLoadMs = 4999; });      // the arrival
            no([](auto& w) { w.tried = true; });            // once per visit
            no([](auto& w) { w.relief = true; });
            no([](auto& w) { w.loadPeak = true; });
            no([](auto& w) { w.layer = true; });            // gh54
            no([](auto& w) { w.layerKnown = false; });      // a module came or went a moment ago
            no([](auto& w) { w.inFlight = true; });
            no([](auto& w) { w.format = 2; });
            no([](auto& w) { w.w = 0; });
            no([](auto& w) { w.calm = 9; });                // one long frame among the last ten
            no([](auto& w) { w.busyMs = 11.5; });           // no room for it
            no([](auto& w) { w.nowMs = 11.5; });            // this frame is already long
            no([](auto& w) { --w.freeBytes; });             // under the pair + 1 GB
            no([](auto& w) { w.setUp = false; });           // 9 ms of work: room for the pair, not for the first-time set-up too (8 ms)
            {
                GpuMenuShotBuffersCalmView w = v;
                w.setUp = false, w.busyMs = 8, w.nowMs = 7.9;
                if (GpuMenuShotBuffersCalmRule(w)) bad |= 1 << 21;
            }
            GpuMenuShotBuffersCalmView w = v;
            w.vramRead = false, w.freeBytes = 0, w.nowMs = -1;
            if (GpuMenuShotBuffersCalmRule(w)) bad |= 1 << 20;  // the memory is read only once all the rest allows it
            Check(bad == 0, "GpuMenuShotBuffersAhead: rule in play (5 s after a loading screen, ten calm frames, room in the frame, 1 GB free besides the pair, once per visit)");
            if (bad) printf("    buffers in play, failed bits: 0x%X\n", bad);
        }
        {
            const int bad = GpuMenuShotTestSetupSteps();
            Check(bad == 0, "GpuMenuShot: a step of the first-time set-up that fails (root signature, pipeline, tables, their map) gives everything back, and the next menu makes it anew, in HDR too");
            if (bad) printf("    first-time set-up, failed bits: 0x%X\n", bad);
        }
        {  // pauseopen: the module list read ahead
            const bool due = !GpuMenuShotLayersDue(false, false, 0, 5, 5) && !GpuMenuShotLayersDue(true, false, 0, 4, 5) && GpuMenuShotLayersDue(true, false, 0, 5, 5) &&
                             !GpuMenuShotLayersDue(true, true, 5, 5, 5) && GpuMenuShotLayersDue(true, true, 4, 5, 5);
            const bool hold = GpuMenuShotLayersHold(true, true, 5, 5) && !GpuMenuShotLayersHold(true, true, 5, 6) && !GpuMenuShotLayersHold(true, false, 5, 5) &&
                              !GpuMenuShotLayersHold(false, true, 5, 5);
            const int bad = GpuMenuShotLayersTest();
            Check(due && hold && bad == 0, "GpuMenuShot setup gate: the modules read ahead count only while none was loaded or unloaded since (tried with a real library), and say what a reading at that moment says");
            if (bad) printf("    module list read ahead, failed bits: 0x%X\n", bad);
        }
        // Leftover save-thumbnail bindings (shot130q): the save's callback (removes itself from the engine delegate the
        // service binds to) and the save function's idle check, by pattern.
        if (!why) {
            Check(s.leftoverWhy == nullptr && s.saveCallback && s.saveFunction,
                  "GpuMenuShot: the save's thumbnail callback (through its event check) and the save function's idle check found");
            if (s.leftoverWhy) printf("    missing: %s\n", s.leftoverWhy);
            if (!s.leftoverWhy && game.timeDateStamp == 0xF19077A4u)
                Check(s.saveCallback - game.base == 0x48AF8A0 && s.saveFunction - game.base == 0x48CBAE0,
                      "GpuMenuShot: build 19115871's save callback exe+0x48AF8A0, save function exe+0x48CBAE0");
        }
    }
    // The leftover rule: held out only when its call would just rewrite the idle save system's holder.
    {
        GpuMenuShotLeftoverView ok{};
        ok.callback = ok.rawExec = ok.holder = ok.saveSystem = ok.eventSlot = ok.eventDone = true;
        ok.state = 4;
        ok.multiplier = 1.0f;
        Check(GpuMenuShotLeftoverRule(ok) == nullptr, "GpuMenuShot leftover: idle save system, event done, no high-res setup -> held out");
        GpuMenuShotLeftoverView v = ok;
        int refused = 0, cases = 0;
        auto expectRefused = [&](GpuMenuShotLeftoverView x) { ++cases; if (GpuMenuShotLeftoverRule(x) != nullptr) ++refused; };
        v = ok; v.callback = false; expectRefused(v);          // another function: the game's way
        v = ok; v.rawExec = false; expectRefused(v);           // another delegate kind
        v = ok; v.holder = false; expectRefused(v);
        v = ok; v.saveSystem = false; expectRefused(v);        // the save system gone
        for (int st : {0, 1, 2, 3, 5, -1}) { v = ok; v.state = st; expectRefused(v); }  // a save in progress
        v = ok; v.eventSlot = false; expectRefused(v);
        v = ok; v.eventDone = false; expectRefused(v);         // its call would trigger a save's thumbnail event
        v = ok; v.handleOnEngine = true; expectRefused(v);     // its Remove would unbind something on the engine delegate
        v = ok; v.resX = 3840; expectRefused(v);               // its call would reset a high-resolution screenshot's setup
        v = ok; v.resY = 2160; expectRefused(v);
        v = ok; v.multiplier = 2.0f; expectRefused(v);
        Check(refused == cases, "GpuMenuShot leftover: refused (the game's way) for a save in progress, a pending event, another "
                                "function or delegate kind, a handle on the engine delegate or a high-res setup");
    }
    // The leftover helpers on fake memory (rev130s nits): the event test, the engine-delegate handle match, the held set's
    // limit and the function-slot swap with its restore.
    {
        alignas(8) uint8_t ev[0x60] = {};
        const bool nullDone = GpuMenuShotEventDone(nullptr);
        const bool clearPending = !GpuMenuShotEventDone(ev);
        *reinterpret_cast<uint64_t*>(ev + 0x58) = uint64_t{1} << 26;
        const bool setDone = GpuMenuShotEventDone(ev);
        *reinterpret_cast<uint64_t*>(ev + 0x58) = ~(uint64_t{1} << 26);
        const bool otherBitsPending = !GpuMenuShotEventDone(ev);
        Check(nullDone && clearPending && setDone && otherBitsPending,
              "GpuMenuShot leftover: event done = no event or bit 26 of +0x58 (the callback's own test)");

        alignas(8) uint8_t a[0x28] = {}, b[0x28] = {}, c[0x28] = {};
        *reinterpret_cast<uint64_t*>(a + 0x10) = 101;
        *reinterpret_cast<uint64_t*>(b + 0x10) = 202;
        *reinterpret_cast<uint64_t*>(c + 0x10) = 303;
        struct Entry { void* inst; int32_t size, pad; };
        Entry list[4] = {{a, 0x28, 0}, {b, 0, 0}, {nullptr, 0x28, 0}, {c, 0x28, 0}};  // b unbound (size 0), one empty slot
        struct Delegate { Entry* data; int32_t num, max; } del{list, 4, 4};
        const auto* const d = reinterpret_cast<const uint8_t*>(&del);
        Check(GpuMenuShotHandleOnDelegate(d, 101) && GpuMenuShotHandleOnDelegate(d, 303) && !GpuMenuShotHandleOnDelegate(d, 202) &&
                  !GpuMenuShotHandleOnDelegate(d, 404) && !GpuMenuShotHandleOnDelegate(d, 0) && !GpuMenuShotHandleOnDelegate(nullptr, 101),
              "GpuMenuShot leftover: a handle on the engine delegate is found only among its bound entries (handle 0 never)");

        alignas(8) static uint8_t insts[GpuMenuShotHeld::kMax + 1][0x28];
        GpuMenuShotHeld h{};
        bool allAdded = true;
        for (int i = 0; i < GpuMenuShotHeld::kMax; ++i) {
            *reinterpret_cast<uintptr_t*>(insts[i] + 0x20) = 0x1000 + i;  // the "function" slot
            allAdded = GpuMenuShotHeldAdd(h, insts[i]) && allAdded;
        }
        const bool full = !GpuMenuShotHeldAdd(h, insts[GpuMenuShotHeld::kMax]) && h.n == GpuMenuShotHeld::kMax;
        Check(allAdded && full, "GpuMenuShot leftover: 16 held at most; a 17th is refused (the takeover then declines, logged once)");
        GpuMenuShotHeldSwap(h, true);
        bool swapped = true;
        const uintptr_t stub = *reinterpret_cast<uintptr_t*>(insts[0] + 0x20);
        for (int i = 0; i < h.n; ++i) swapped = swapped && *reinterpret_cast<uintptr_t*>(insts[i] + 0x20) == stub && stub >= 0x10000;
        GpuMenuShotHeldSwap(h, false);
        bool restored = true;
        for (int i = 0; i < h.n; ++i) restored = restored && *reinterpret_cast<uintptr_t*>(insts[i] + 0x20) == 0x1000u + i;
        GpuMenuShotHeldSwap(h, false);  // a second restore changes nothing
        for (int i = 0; i < h.n; ++i) restored = restored && *reinterpret_cast<uintptr_t*>(insts[i] + 0x20) == 0x1000u + i;
        GpuMenuShotHeld none{};
        GpuMenuShotHeldSwap(none, true);
        GpuMenuShotHeldSwap(none, false);
        Check(swapped && restored, "GpuMenuShot leftover: the held bindings' function slots point to the no-op for the call, then "
                                   "hold their own functions again (a second restore and an empty set change nothing)");
    }
    std::vector<uint32_t> lut;
    gpushot_test::SdrTables(lut);
    // The CPU twin against fix 40's conversion (+ alpha 255, as ProcessScreenShots' loop) and fix 10's filter.
    {
        const int sizes[][2] = {{1, 1}, {1, 5}, {6, 1}, {2, 2}, {3, 3}, {17, 9}, {64, 31}, {255, 254}, {640, 360}};
        uint32_t seed = 4242;
        int bad = 0;
        for (const auto& sz : sizes) {
            const int w = sz[0], h = sz[1];
            std::vector<uint32_t> src(static_cast<size_t>(w) * h), conv(src.size()), a(src.size()), b(src.size());
            for (auto& p : src) p = gpushot_test::Rnd(seed);
            GpuMenuShotTestReference(src.data(), w, h, lut.data(), a.data());
            ConvertR10G10B10A2ToColor(static_cast<uint32_t>(w), static_cast<uint32_t>(h), reinterpret_cast<const uint8_t*>(src.data()),
                                      static_cast<uint32_t>(w) * 4, conv.data());
            for (auto& c : conv) c |= 0xFF000000u;
            BoxFilter2x2(w, h, conv.data(), b.data(), true);
            if (a != b) ++bad;
        }
        Check(bad == 0, "GpuMenuShot: the shader's arithmetic (CPU twin) equals fix 40 + fix 10 on random pictures");
    }
    // gh54 (issue #54): the setups the takeover is not made on.
    {
        const bool vendors = GpuMenuShotSetupRule(0x8086, nullptr) != nullptr && GpuMenuShotSetupRule(0x1002, nullptr) == nullptr &&
                             GpuMenuShotSetupRule(0x10DE, nullptr) == nullptr && GpuMenuShotSetupRule(0, nullptr) == nullptr &&
                             GpuMenuShotSetupRule(0x1002, "OptiScaler") != nullptr && GpuMenuShotSetupRule(0x10DE, "x") != nullptr;
        Check(vendors, "GpuMenuShot setup gate: Intel GPU or a detected layer -> the game's way; AMD / NVIDIA without a layer -> takeover");
        const auto L = [](const wchar_t* n, bool sys) { return GpuMenuShotLayerRule(n, sys); };
        const bool named = L(L"OptiScaler.dll", false) && L(L"OptiScaler.asi", false) && L(L"optiscaler.dll", true) &&
                           L(L"dlss-enabler.dll", false) && L(L"dlssg_to_fsr3_amd_is_better.dll", false) &&
                           L(L"OptiScaler.dll", false) != kGpuMenuShotLayerScan;
        const bool proxies = L(L"dxgi.dll", false) && L(L"DXGI.DLL", false) && L(L"d3d12.dll", false) && L(L"d3d11.dll", false) &&
                             L(L"dxgi.dll", true) == nullptr && L(L"d3d12.dll", true) == nullptr &&
                             L(L"dxgi.dll", false) != kGpuMenuShotLayerScan;
        const bool scans = L(L"winmm.dll", false) == kGpuMenuShotLayerScan && L(L"version.dll", false) == kGpuMenuShotLayerScan &&
                           L(L"nvngx.dll", false) == kGpuMenuShotLayerScan && L(L"something.asi", false) == kGpuMenuShotLayerScan &&
                           L(L"winmm.dll", true) == nullptr && L(L"nvngx.dll", true) == nullptr &&
                           L(L"dbghelp.dll", false) == kGpuMenuShotLayerScan && L(L"dbghelp.dll", true) == nullptr;
        // The game's own DLLs and UE4SS's proxy are not layers.
        const bool gameDlls = !L(L"dwmapi.dll", false) && !L(L"sl.interposer.dll", false) &&
                          !L(L"sl.dlss_g.dll", false) && !L(L"nvngx_dlssg.dll", false) && !L(L"amd_fidelityfx_dx12.dll", false) &&
                          !L(L"amd_fidelityfx_framegeneration_dx12.dll", false) && !L(L"libxess.dll", false) &&
                          !L(L"D3D12Core.dll", false) && !L(L"UE4SS.dll", false) && !L(L"OblivionRemastered-Win64-Shipping.exe", false);
        Check(named && proxies && scans && gameDlls,
              "GpuMenuShot setup gate: OptiScaler / DLSS Enabler / DLSS-G replacements by name, DXGI/D3D proxies outside the system "
              "folder, other proxy names searched; the game's own DLLs and UE4SS's dwmapi.dll are not layers");
    }
    {
        // The image search used for proxy-named DLLs: the self-test's own image holds its KERNEL32 import name; kernel32.dll
        // does not hold OptiScaler's name.
        const auto* const self = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
        const auto* const k32 = reinterpret_cast<const uint8_t*>(GetModuleHandleW(L"kernel32.dll"));
        const auto imageSize = [](const uint8_t* b) {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
            return static_cast<size_t>(reinterpret_cast<const IMAGE_NT_HEADERS64*>(b + dos->e_lfanew)->OptionalHeader.SizeOfImage);
        };
        const bool found = self && GpuMenuShotImageHolds(self, imageSize(self), "KERNEL32");
        const bool absent = k32 && !GpuMenuShotImageHolds(k32, imageSize(k32), "OptiScaler");
        Check(found && absent, "GpuMenuShot setup gate: a module image search finds a text it holds and not one it lacks");
    }
    Check(GpuMenuShotShaderSize() > 64 && GpuMenuShotShaderBlob(nullptr) != nullptr, "GpuMenuShot: the compute shader is compiled in");
    const int gpu = gpushot_test::GpuRun(lut);
    if (gpu < 0) printf("  (GpuMenuShot: no D3D12 device here: the GPU shader check skipped)\n");
    else Check(gpu == 0, "GpuMenuShot: the compute shader on this GPU gives the CPU twin's bytes (SDR, random, HdrMenuBackground tables)");
}
