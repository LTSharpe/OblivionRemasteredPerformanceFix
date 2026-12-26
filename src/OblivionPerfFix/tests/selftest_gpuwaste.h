// LandscapeRtRefitSkip, EngineAsyncComputeOff, SkyCaptureSpread (render/gpu_waste_skip.cpp, render/ground_refit.cpp, S-046),
// included by selftest.cpp: names, code places and the patch site on the mapped exe; the rules of the held variables on fakes; the
// ground's question on a fake map, compared with what the engine's shader reads; the call's patch on the mapped exe (it stays) and
// its stub run with the caller's registers. Nothing else is installed.
#pragma once

struct GpuWasteVar { void** vt; double v; uint32_t flags; bool refuse; unsigned sets; };

// A fake FLandscapeRenderSystem: Min +4, Size +0Ch; the levels of a 6 x 5 map whose first section is (-2, 3).
struct GroundFakeMap {
    alignas(16) uint8_t system[0x20];
    float level[5][6];
    int asked = 0, outside = 0;
};
static GroundFakeMap g_groundMap;
static float GroundFakeLevel(const uint8_t* system, const void*, uint64_t place)
{
    GroundFakeMap& m = g_groundMap;
    const int x = static_cast<int32_t>(place) + 2, y = static_cast<int32_t>(place >> 32) - 3;
    ++m.asked;
    if (system != m.system || x < 0 || y < 0 || x >= 6 || y >= 5) { ++m.outside; return 0.f; }
    return m.level[y][x];
}
static uint64_t GroundPlace(int x, int y)  // indices in the fake map -> the engine's packed coordinate
{
    return static_cast<uint32_t>(x - 2) | static_cast<uint64_t>(static_cast<uint32_t>(y + 3)) << 32;
}

static void GroundRefitRun(const GameModule& game)
{
    const bool known = game.timeDateStamp == 0xF19077A4u;
    GroundRefitSites s;
    const char* const missing = GroundRefitFind(game, &s);
    Check(!missing, missing ? missing : "LandscapeRtRefitSkip: the ground's question for a section's level, its answer and its variables");
    if (!missing) {
        Check(WriteCodeAtomicFits(s.call, 5) && s.call[0] == 0xE8, "LandscapeRtRefitSkip: the call can be written in one step");
        if (known)
            Check(s.call == game.base + 0x275C4D1 && s.level == game.base + 0x275F0A0 && reinterpret_cast<const uint8_t*>(s.everyFrame) == game.base + 0x9223A68 &&
                      reinterpret_cast<const uint8_t*>(s.threshold) == game.base + 0x9223A6C && reinterpret_cast<const uint8_t*>(s.detect) == game.base + 0x8DDBC64,
                  "LandscapeRtRefitSkip: at the known places");
    }

    GroundFakeMap& m = g_groundMap;
    static float threshold;
    static int32_t detect;
    struct State { uint8_t bytes[0x40]; };
    static State state[5][6];
    const auto put = [](uint8_t* p, size_t off, auto v) { memcpy(p + off, &v, sizeof v); };
    const auto stored = [](const State& st) { float f; memcpy(&f, st.bytes + 0x24, 4); return f; };
    const auto reset = [&](int mode) {
        m = GroundFakeMap{};
        const int32_t place[4] = {-2, 3, 6, 5};
        memcpy(m.system + 4, place, sizeof place);
        threshold = 0.f;
        detect = 1;
        for (auto& row : state)
            for (State& st : row) {
                memset(st.bytes, 0, sizeof st.bytes);
                put(st.bytes, 0x24, -1000.f);
            }
        GroundRefitTestSetup(reinterpret_cast<void*>(&GroundFakeLevel), &threshold, &detect, mode);
    };
    // one frame of the engine's check with the variable at -1: true = the section is refitted
    const auto frame = [&](int x, int y) {
        const float now = GroundRefitTestAsk(m.system, GroundPlace(x, y), state[y][x].bytes);
        const float d = std::fabs(stored(state[y][x]) - now);
        if (!(d > threshold)) return false;
        put(state[y][x].bytes, 0x24, now);
        return true;
    };
    // what the shader makes the section from
    const auto shader = [&](int x, int y, float out[5]) {
        out[0] = m.level[y][x];
        const int next[4][2] = {{x, y - 1}, {x - 1, y}, {x + 1, y}, {x, y + 1}};
        for (int i = 0; i < 4; ++i) {
            const int nx = (std::min)((std::max)(next[i][0], 0), 5), ny = (std::min)((std::max)(next[i][1], 0), 4);
            out[i + 1] = (std::max)(m.level[ny][nx], out[0]);
        }
    };

    reset(0);
    m.level[2][2] = 0.25f;
    Check(GroundRefitTestAsk(m.system, GroundPlace(2, 2), state[2][2].bytes) == 0.25f && m.asked == 1, "LandscapeRtRefitSkip: 0 = the game's answer, asked once");
    reset(1);
    m.level[2][2] = 1.5f;
    Check(GroundRefitTestAsk(m.system, GroundPlace(2, 2), state[2][2].bytes) == 1.5f && m.asked == 1, "LandscapeRtRefitSkip: the other detail levels get the game's answer");
    m.level[2][2] = 0.f;
    Check(frame(2, 2), "LandscapeRtRefitSkip: a new section is made");
    bool still = true;
    for (int i = 0; i < 50; ++i) still = still && !frame(2, 2);
    Check(still, "LandscapeRtRefitSkip: nothing changed, no refit");
    m.level[2][3] = 0.125f;
    Check(frame(2, 2) && !frame(2, 2), "LandscapeRtRefitSkip: a neighbour's level changed: one refit, in that frame");
    m.level[1][1] = 3.f;
    Check(!frame(2, 2), "LandscapeRtRefitSkip: a section it does not touch: none");
    m.level[2][2] = 0.5f;
    Check(frame(2, 2) && !frame(2, 2), "LandscapeRtRefitSkip: its own level changed: one refit");
    m.level[2][3] = 0.25f;
    Check(!frame(2, 2), "LandscapeRtRefitSkip: a neighbour finer than itself does not count, as in the shader");
    m.level[1][2] = m.level[3][2] = m.level[2][1] = m.level[2][3] = 2.f;
    frame(2, 2);
    m.level[2][2] = 0.75f;
    Check(frame(2, 2) && !frame(2, 2), "LandscapeRtRefitSkip: its own level changed among four coarser neighbours: one refit");

    // a camera that moves, jumps and stands: refitted exactly when what the shader reads changed, at every section
    reset(1);
    static float last[5][6][5];
    memset(last, 0xFF, sizeof last);
    int wrong = 0, refits = 0, frames = 0;
    uint32_t seed = 12345;
    const auto random = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    double cx = 1, cy = 1;
    for (int f = 0; f < 4000; ++f) {
        const uint32_t what = random() % 16;
        if (what == 0) { cx = random() % 60 / 10.0; cy = random() % 50 / 10.0; }           // a jump
        else if (what < 8) { cx += 0.004; cy += 0.001 * (what - 4); }                      // moving
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 6; ++x) {
                const double d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
                m.level[y][x] = d < 1.5 ? 0.f : static_cast<float>((d - 1.5) / 0.7);
            }
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 6; ++x) {
                float now[5];
                shader(x, y, now);
                const bool did = frame(x, y);
                if (now[0] < 1.f) {
                    const bool changed = memcmp(now, last[y][x], sizeof now) != 0;
                    wrong += did != changed;
                    refits += did;
                    ++frames;
                    memcpy(last[y][x], now, sizeof now);
                } else {
                    memset(last[y][x], 0xFF, sizeof last[y][x]);  // another level: the engine makes the mesh again on the way back
                }
            }
    }
    Check(wrong == 0 && refits > 1000 && frames > refits * 3 / 2, "LandscapeRtRefitSkip: refitted exactly when a level the shader reads changed (4000 frames, 30 sections)");
    Check(m.outside == 0, "LandscapeRtRefitSkip: never asks for a section outside the map");

    // as in the game, every frame: a material that moves vertices, another threshold, no texture check, a map not as expected
    reset(1);
    put(state[2][2].bytes, 0x2C, 0x1234u);
    Check(frame(2, 2) && frame(2, 2) && frame(2, 2), "LandscapeRtRefitSkip: ground whose material moves its vertices is refitted every frame");
    reset(1);
    detect = 0;
    Check(frame(2, 2) && frame(2, 2) && frame(2, 2), "LandscapeRtRefitSkip: with the engine's texture check off: every frame");
    reset(1);
    threshold = 0.5f;
    Check(frame(2, 2) && frame(2, 2) && frame(2, 2), "LandscapeRtRefitSkip: with another threshold: every frame");
    reset(1);
    put(m.system, 0x0C, int32_t{0});
    Check(frame(2, 2) && frame(2, 2) && frame(2, 2), "LandscapeRtRefitSkip: a map that does not look as expected: every frame");
    GroundRefitTestSetup(nullptr, nullptr, nullptr, 0);
}

// The patch itself, on the mapped exe: the call goes to the stub, and the stub hands our function the section's state from the
// caller's own registers ([r15+rsi], as the instructions right after the call address it) and leaves the other arguments alone.
static void GroundRefitInstallRun(const GameModule& game)
{
    GroundRefitSites s;
    if (GroundRefitFind(game, &s)) return;  // counted above
    uint8_t before[13];
    memcpy(before, s.call - 4, sizeof before);
    const bool installed = SetGroundRefit(1);
    const uint8_t* const stub = s.call + 5 + *reinterpret_cast<const int32_t*>(s.call + 1);
    const bool redirected = installed && s.call[0] == 0xE8 && stub != s.level && !memcmp(before, s.call - 4, 4) && !memcmp(before + 9, s.call + 5, 4);
    Check(redirected, "LandscapeRtRefitSkip: installed on the mapped exe, only the call's target changed");
    const char* const again = GroundRefitFind(game, &s);
    Check(again != nullptr, "LandscapeRtRefitSkip: a call that already goes elsewhere is not taken for the engine's");
    uint8_t* const thunk = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!redirected || !thunk) return;
    // push rsi; push r15; sub rsp,28h; lea rsi,[r9-10h]; mov r15d,10h; xor r9d,r9d; mov rax,stub; call rax; add rsp,28h; pop r15; pop rsi; ret
    uint8_t code[] = {0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x49, 0x8D, 0x71, 0xF0, 0x41, 0xBF, 0x10, 0, 0, 0, 0x45, 0x31, 0xC9, 0x48, 0xB8,
                      0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5E, 0xC3};
    memcpy(code + 22, &stub, 8);
    memcpy(thunk, code, sizeof code);
    const auto ask = reinterpret_cast<float (*)(const uint8_t*, const void*, uint64_t, const uint8_t*)>(thunk);
    GroundFakeMap& m = g_groundMap;
    m = GroundFakeMap{};
    const int32_t place[4] = {-2, 3, 6, 5};
    memcpy(m.system + 4, place, sizeof place);
    m.level[2][3] = 0.5f;
    static const float threshold = 0.f;
    static const int32_t detect = 1;
    GroundRefitTestSetup(reinterpret_cast<void*>(&GroundFakeLevel), &threshold, &detect, 1);
    uint8_t still[0x40] = {}, moving[0x40] = {};
    moving[0x2C] = 1;                    // a material that moves vertices: another answer, so the state must have arrived
    const float a = ask(m.system, nullptr, GroundPlace(2, 2), still), b = ask(m.system, nullptr, GroundPlace(2, 2), moving);
    Check(a == GroundRefitTestAsk(m.system, GroundPlace(2, 2), still) && b == GroundRefitTestAsk(m.system, GroundPlace(2, 2), moving) && a != b && !m.outside,
          "LandscapeRtRefitSkip: the stub passes the section's state and the caller's arguments");
    GroundRefitTestSetup(nullptr, nullptr, nullptr, 0);
    VirtualFree(thunk, 0, MEM_RELEASE);
}

static void GpuWasteRun(const GameModule& game)
{
    const bool known = game.timeDateStamp == 0xF19077A4u;
    Check(GpuWasteSkipNamesInGame() == 5, "S-046 keys: the five console variables' names are in the exe, once each");
    uint32_t rt[4] = {};
    const bool found = GpuWasteSkipFindLumenRt(game, rt);
    Check(found && (!known || (rt[0] == 0x26E3100 && rt[1] == 0x9206D82 && rt[2] == 0x9206D7D && rt[3] == 0x9206D7F)),
          "EngineAsyncComputeOff: Lumen's hardware ray tracing question and what it reads");
    GroundRefitRun(game);
    GroundRefitInstallRun(game);

    static void* vt[32];
    vt[0x18 / 8] = reinterpret_cast<void*>(+[](void* c) -> uint32_t { return static_cast<GpuWasteVar*>(c)->flags; });
    vt[0x90 / 8] = reinterpret_cast<void*>(+[](void* c) -> int32_t { return static_cast<int32_t>(static_cast<GpuWasteVar*>(c)->v); });
    vt[0x80 / 8] = reinterpret_cast<void*>(+[](void* c, const wchar_t* s, uint32_t by) {
        GpuWasteVar* const f = static_cast<GpuWasteVar*>(c);
        ++f->sets;
        if (f->refuse || (by & 0xFF000000u) < (f->flags & 0xFF000000u)) return;
        f->v = wcstod(s, nullptr);
        f->flags = (f->flags & 0x00FFFFFFu) | (by & 0xFF000000u);
    });
    enum { faces, ground, async, lumenRt, lumenInline, kNum };
    static GpuWasteVar v[kNum];
    static bool enabled;
    static uint8_t caps[3];              // inline ray tracing, ray tracing, ray generation shaders
    const auto reset = [&](int missing = -1) {
        const double value[kNum] = {6, 0, 1, 1, 1};
        const uint32_t flags[kNum] = {0x20, 0, 0x20, 0x01000020, 0x20};
        void* p[kNum];
        for (int i = 0; i < kNum; ++i) {
            v[i] = GpuWasteVar{vt, value[i], flags[i], false, 0};
            p[i] = i == missing ? nullptr : &v[i];
        }
        enabled = true;
        caps[0] = 0;
        caps[1] = caps[2] = 1;
        GpuWasteSkipTestSetup(p, +[](void*) { return enabled; }, caps);
    };
    const auto frames = [](int n) { for (int i = 0; i < n; ++i) GpuWasteSkipTestFrame(); };
    const auto untouched = [&] {
        for (const GpuWasteVar& x : v)
            if (x.sets) return false;
        return true;
    };
    reset();
    frames(100);
    Check(untouched(), "S-046 keys: all 0 sets nothing");
    GpuWasteSkipTestKeys(1, 1, 1, true);
    Check(untouched(), "S-046 keys: the monitor thread's keys alone set nothing");
    frames(1);
    Check(v[faces].v == 1 && v[ground].v == -1 && v[async].v == 0, "S-046 keys: faces 1, ground -1, async compute 0");
    Check(v[faces].flags == 0x20 && v[ground].flags == 0 && v[async].flags == 0x20, "S-046 keys: priorities not raised");
    frames(200);
    Check(v[faces].sets == 1 && v[async].sets == 1 && v[ground].sets == 1 && !v[lumenRt].sets && !v[lumenInline].sets, "S-046 keys: set once, then only looked at");
    v[ground].v = 0;                     // the game applies its settings again
    frames(17);
    Check(v[ground].v == -1, "S-046 keys: set again after the game's value came back");
    v[faces].v = 3;                      // somebody else's value
    frames(40);
    Check(v[faces].v == 3 && v[faces].sets == 1, "S-046 keys: another value than the game's is left alone");
    GpuWasteSkipTestKeys(0, 0, 0, true);
    frames(1);
    Check(v[faces].v == 3 && v[ground].v == 0 && v[async].v == 1 && v[ground].flags == 0 && v[async].flags == 0x20,
          "S-046 keys: 0 puts the game's exact values and priorities back at once, and not over somebody else's");
    reset();
    v[faces].flags = 0x0B000020;         // the console, with the game's value
    v[async].v = 0;                      // the player's own line in Engine.ini
    v[async].flags = 0x04000020;
    v[ground].refuse = true;
    GpuWasteSkipTestKeys(1, 1, 1, true);
    frames(300);
    Check(!v[faces].sets && !v[async].sets, "S-046 keys: a console value and the player's own value are left alone");
    Check(v[ground].sets <= 3, "S-046 keys: a Set without effect is tried at most 3 times");
    reset(faces);
    GpuWasteSkipTestKeys(1, 1, 1, true);
    frames(50);
    Check(v[ground].v == -1 && v[async].v == 0, "S-046 keys: one variable missing in the game: the other keys still work");
    reset();
    GpuWasteSkipTestKeys(0, 1, 0, false);
    frames(50);
    Check(untouched(), "LandscapeRtRefitSkip: without its own check in place the variable is not touched");
    GpuWasteSkipTestKeys(0, 1, 0, true);
    frames(1);
    Check(v[ground].v == -1, "LandscapeRtRefitSkip: with it, it is");

    // EngineAsyncComputeOff follows what Lumen traces with
    reset();
    GpuWasteSkipTestKeys(0, 0, 1, true);
    v[lumenRt].v = 0;
    frames(20);
    Check(v[async].v == 1, "EngineAsyncComputeOff: software Lumen keeps async compute");
    v[lumenRt].v = 1;
    frames(20);
    Check(v[async].v == 0, "EngineAsyncComputeOff: hardware ray traced Lumen: off");
    v[lumenRt].v = 0;
    frames(20);
    Check(v[async].v == 1, "EngineAsyncComputeOff: back when the player switches to software Lumen");
    v[lumenRt].v = 1;
    caps[0] = 1;
    frames(20);
    Check(v[async].v == 1, "EngineAsyncComputeOff: inline ray tracing uses the async queue: kept");
    caps[0] = 0;
    enabled = false;
    frames(20);
    Check(v[async].v == 1, "EngineAsyncComputeOff: ray tracing off: kept");
    GpuWasteSkipTestSetup(nullptr, nullptr, nullptr);
}
