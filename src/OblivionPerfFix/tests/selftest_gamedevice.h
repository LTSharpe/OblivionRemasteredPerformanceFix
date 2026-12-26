// The game's own D3D12 device from its renderer (memory/game_device.cpp; S-160, GitHub issue 125) and what uses it, included by
// selftest.cpp: the chain of pointers with a made-up renderer that uses the mapped exe's own RHIGetDevice, the two start-up checks
// (GPU memory kind, LoadStagingRam) and the hang report's question with a made-up device. While they run, Windows'
// D3D12CreateDevice itself is replaced by a counter, and a made-up adapter stands for the game's (the old code stopped before the call
// without one): whoever calls it, by whatever way, fails the test.
#pragma once

namespace gamedev {

// A made-up adapter: only its description and its memory numbers are asked.
struct Adapter {
    void** vt;
    static HRESULT STDMETHODCALLTYPE Desc(void*, DXGI_ADAPTER_DESC* d) { *d = {}; return S_OK; }
    static HRESULT STDMETHODCALLTYPE Desc1(void*, DXGI_ADAPTER_DESC1* d) { *d = {}; return S_OK; }
    static HRESULT STDMETHODCALLTYPE Memory(void*, UINT, DXGI_MEMORY_SEGMENT_GROUP, DXGI_QUERY_VIDEO_MEMORY_INFO* i) { *i = {}; return S_OK; }
    static ULONG STDMETHODCALLTYPE Ref(void*) { return 1; }
    static void Trapped() { __debugbreak(); }
    static Adapter* Get()
    {
        static void* t[18];
        static Adapter a{t};
        for (void*& v : t) v = reinterpret_cast<void*>(&Trapped);
        t[1] = t[2] = reinterpret_cast<void*>(&Ref);
        t[8] = reinterpret_cast<void*>(&Desc);
        t[10] = reinterpret_cast<void*>(&Desc1);
        t[14] = reinterpret_cast<void*>(&Memory);
        return &a;
    }
};

// D3D12CreateDevice's first bytes replaced by a jump to a counter and the made-up adapter set, until End() (this test process only).
struct Trap {
    static inline std::atomic<int> calls{0};
    static HRESULT WINAPI Count(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void** out)
    {
        ++calls;
        if (out) *out = nullptr;
        return E_FAIL;
    }
    uint8_t* fn = nullptr;
    uint8_t saved[12] = {};
    void* adapterBefore = nullptr;
    static void Put(uint8_t* at, const uint8_t* bytes)
    {
        DWORD old = 0;
        VirtualProtect(at, 12, PAGE_EXECUTE_READWRITE, &old);
        memcpy(at, bytes, 12);
        VirtualProtect(at, 12, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 12);
    }
    Trap()
    {
        const HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
        fn = d3d12 ? reinterpret_cast<uint8_t*>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
        calls = 0;
        if (!fn) return;
        memcpy(saved, fn, 12);
        uint8_t jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};  // mov rax, Count; jmp rax
        const auto to = reinterpret_cast<uint64_t>(&Count);
        memcpy(jump + 2, &to, 8);
        Put(fn, jump);
        void* out = nullptr;  // the counter works: called the way the old code did
        reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(d3d12, "D3D12CreateDevice"))(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), &out);
        Check(calls == 1, "the stand-in for D3D12CreateDevice counts a call");
        calls = 0;
        adapterBefore = opf::GameAdapterTestSet(Adapter::Get());
    }
    int End()  // the calls since the start; the real function back
    {
        if (fn) {
            Put(fn, saved);
            opf::GameAdapterTestSet(adapterBefore);
        }
        const int n = fn ? calls.load() : -1;
        fn = nullptr;
        return n;
    }
    ~Trap() { End(); }
};

// A made-up device: a function table of our own. Everything but the calls below stops the test.
struct Device {
    void** vt;
    int refs = 1, asked = 0;
    BOOL uma = FALSE;
    static HRESULT STDMETHODCALLTYPE Query(Device* d, REFIID iid, void** out)
    {
        *out = nullptr;
        if (iid != __uuidof(ID3D12Device)) return E_NOINTERFACE;
        ++d->refs;
        *out = d;
        return S_OK;
    }
    static ULONG STDMETHODCALLTYPE AddRef(Device* d) { return static_cast<ULONG>(++d->refs); }
    static ULONG STDMETHODCALLTYPE Release(Device* d) { return static_cast<ULONG>(--d->refs); }
    static HRESULT STDMETHODCALLTYPE Feature(Device* d, D3D12_FEATURE f, void* data, UINT)
    {
        if (f != D3D12_FEATURE_ARCHITECTURE1) return E_INVALIDARG;
        auto* a = static_cast<D3D12_FEATURE_DATA_ARCHITECTURE1*>(data);
        a->UMA = d->uma;
        a->CacheCoherentUMA = d->uma;
        return S_OK;
    }
    static HRESULT STDMETHODCALLTYPE Reason(Device* d) { ++d->asked; return S_OK; }
    static void Trapped() { __debugbreak(); }
    static void Table(void** t)
    {
        for (int i = 0; i < 44; ++i) t[i] = reinterpret_cast<void*>(&Trapped);
        t[0] = reinterpret_cast<void*>(&Query);
        t[1] = reinterpret_cast<void*>(&AddRef);
        t[2] = reinterpret_cast<void*>(&Release);
        t[13] = reinterpret_cast<void*>(&Feature);
        t[37] = reinterpret_cast<void*>(&Reason);
    }
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    printf("\nThe game's own D3D12 device (S-160): from its renderer, never a new one\n");
    size_t hits = 0;
    uint8_t* const query = FindVramQuery(&hits);
    Check(hits == 1 && query && RipTarget(query + 0x16, 3, 7) == game.base + 0x9206108, "game device: GDynamicRHI (exe+0x9206108) found through the VRAM query");
    const auto getters = FindAll(game.text, ParsePattern("48 8B 81 C8 00 00 00 44 8B C2 48 8B 08 4A 8B 8C C1 F8 07 00 00 E9"));
    Check(getters.size() == 1 && getters[0] == game.base + 0x254DEE0, "game device: the renderer's RHIGetDevice found (exe+0x254DEE0)");
    const auto self = FindAll(game.text, ParsePattern("48 8B C1 C3"));  // mov rax,rcx; ret: what slot +30h does without a validation wrapper
    if (getters.size() != 1 || self.empty()) return;

    Trap trap;
    static void* deviceVt[44];
    Device::Table(deviceVt);
    Device dev{deviceVt};
    // renderer -> +C8h list -> adapter -> +8 root device, +7F8h per-GPU device -> +10h adapter
    static uint8_t rhiMem[0x100], adapterMem[0x900], perGpu[0x40];
    static void* rhiVt[0x600 / 8];
    void* list[1] = {adapterMem};
    void* rhi = nullptr;
    auto put = [](uint8_t* at, size_t off, void* p) { memcpy(at + off, &p, 8); };
    for (void*& v : rhiVt) v = reinterpret_cast<void*>(&Device::Trapped);
    rhiVt[0x30 / 8] = self[0];
    rhiVt[0x560 / 8] = getters[0];
    put(rhiMem, 0, rhiVt);
    put(perGpu, 0x10, adapterMem);
    bool direct = false, never = false;
    const char* why = "";
    Check(!GameDeviceTestLook(&rhi, &direct, &never, &why) && !never, "game device: no renderer yet: asked again later");
    rhi = rhiMem;
    Check(!GameDeviceTestLook(&rhi, &direct, &never, &why) && !never, "game device: a renderer without its adapter list: asked again later");
    put(rhiMem, 0xC8, list);
    Check(!GameDeviceTestLook(&rhi, &direct, &never, &why) && !never, "game device: an adapter without devices: asked again later, the game's getter not called");
    put(adapterMem, 0x7F8, perGpu);
    put(adapterMem, 8, &dev);
    Check(GameDeviceTestLook(&rhi, &direct, &never, &why) == &dev && !direct && dev.refs == 2, "game device: the game's own getter gives it; one reference taken");
    rhiVt[0x560 / 8] = self[0];
    Check(!GameDeviceTestLook(&rhi, &direct, &never, &why) && never && direct && dev.refs == 2,
          "game device: another getter and an object that is not Windows' D3D12 runtime's: never used");
    rhiVt[0x560 / 8] = getters[0];
    rhiVt[0x30 / 8] = reinterpret_cast<void*>(&Device::Trapped);
    Check(!GameDeviceTestLook(&rhi, &direct, &never, &why) && never, "game device: a renderer that is laid out differently is not called");
    void* bad = reinterpret_cast<void*>(0x10000);
    Check(!GameDeviceTestLook(&bad, &direct, &never, &why), "game device: an unreadable renderer is survived");

    // the start-up checks: wait while it is looked for, give up when it never comes, ask it when it is there
    GameDeviceTestSet(nullptr, false);
    Check(GameDevicePending() && GpuMemoryKindTestDetect() == GpuMemoryKind::Pending, "GPU memory kind: stays open while the device is looked for");
    Check(LoadStagingRamTestInstall() == 0 && Trap::calls == 0, "LoadStagingRam: asks again later while the device is looked for, makes none");
    Check(!GpuReportDeviceState() && Trap::calls == 0, "hang report: no device known: no question, none made");
    GameDeviceTestSet(nullptr, true);
    Check(!GameDevicePending() && GpuMemoryKindTestDetect() == GpuMemoryKind::Unknown && LogContains("not known (treated as a GPU with its own memory) (D3D12 architecture not asked)"),
          "GPU memory kind: not known once the device was given up");
    Check(LoadStagingRamTestInstall() == 2 && Trap::calls == 0, "LoadStagingRam: off once the device was given up, makes none");
    GameDeviceTestSet(&dev, false);
    Check(GpuMemoryKindTestDetect() == GpuMemoryKind::Dedicated, "GPU memory kind: the game's device asked, its own memory");
    dev.uma = TRUE;
    Check(GpuMemoryKindTestDetect() == GpuMemoryKind::Shared, "GPU memory kind: the game's device asked, system RAM");
    Check(LoadStagingRamTestInstall() == 1 && deviceVt[27] == LoadStagingRamTestHook(), "LoadStagingRam: installed on the game's device");
    Check(GpuReportDeviceState() && dev.asked == 1 && dev.refs == 2, "hang report: the game's device asked once; no reference taken or given back");
    GameDeviceTestSet(nullptr, false);
    Check(trap.End() == 0, "the start-up checks and the hang report's question never call D3D12CreateDevice");
}

}  // namespace gamedev
