// MenuCloseExposureFix self-test (issue #40), included by selftest.cpp. From pull request #79 by luisAzcuaga: the fake camera
// manager with a fake name table and the wrapper of SetViewTarget. Then: the discovery on the mapped exe (build 19115871), one
// byte changed at each place it compares (not found any more), the render thread's part on a made-up view, view state and
// exposure (switch, write, read back as the engine does), and the install.
//   The exposure of the made-up engine is a number that moves towards the scene's; "right" is a second one that never saw a menu.
#pragma once
namespace menuexp {

// the fake game function: assigns the target (or the manager's "owner" at +0x298 when none is given), as the game's
static int g_origCalls = 0;
static void FakeOrig(void* manager, void* target, void*)
{
    ++g_origCalls;
    uint8_t* const m = static_cast<uint8_t*>(manager);
    if (!target) memcpy(&target, m + 0x298, 8);
    memcpy(m + 0x330, &target, 8);
}

struct Fakes {
    uint64_t next = 2;
    uint64_t blockWords[64] = {}, poolWords[8] = {}, clsWords[2][9] = {}, objWords[4][8] = {}, managerWords[0x490] = {};
    uint8_t* const block = reinterpret_cast<uint8_t*>(blockWords);
    uint8_t* const pool = reinterpret_cast<uint8_t*>(poolWords);
    uint8_t* const manager = reinterpret_cast<uint8_t*>(managerWords);
    uint8_t* Obj(int i) { return reinterpret_cast<uint8_t*>(objWords[i]); }
    uint8_t* Class(int i, const char* name)
    {
        const uint32_t index = static_cast<uint32_t>(next);
        const uint16_t hdr = static_cast<uint16_t>(strlen(name) << 6);
        memcpy(block + next * 2, &hdr, 2);
        memcpy(block + next * 2 + 2, name, strlen(name));
        next += (2 + strlen(name) + 1) / 2;
        uint8_t* const c = reinterpret_cast<uint8_t*>(clsWords[i]);
        memcpy(c + 0x18, &index, 4);
        return c;
    }
    static void Set(uint8_t* at, size_t offset, const void* value) { memcpy(at + offset, &value, 8); }
};

// The engine's side of one player: a buffer is its number (1, 2, ...), its content one float.
struct Engine {
    static constexpr int kMost = 8;
    alignas(16) uint8_t view[0x2800] = {};
    alignas(16) uint8_t state[0x900] = {};
    alignas(16) uint8_t otherState[0x900] = {};
    MenuCloseExposureInfo at{};
    double content[kMost + 1] = {};
    int made = 0;
    double queue[4] = {};              // the read-backs' values, by place
    uint32_t write = 0;
    bool readEmpty = false;            // an empty place was read
    double read = 0;                   // the exposure this frame started from
    int updates = 0;
    template <class T> T& S(size_t o) { return *reinterpret_cast<T*>(state + o); }
    template <class T> T& V(size_t o) { return *reinterpret_cast<T*>(view + o); }
    int& Index() { return S<int>(at.manager); }
    float* Numbers() { return &S<float>(at.manager + 4); }
    uint64_t& Buffer(int i) { return S<uint64_t>(at.manager + 0x20 + 8 * static_cast<size_t>(i)); }
    uint32_t& Pending() { return S<uint32_t>(at.manager + 0x44); }
    bool eyes = true;                  // the eye adaptation show flag
    bool pass = true;                  // this frame has an exposure pass
    uint32_t loads = 0;
    int loading = 0;

    void Begin(const MenuCloseExposureInfo& info, uint32_t id)
    {
        at = info;
        void* const s = state;
        memcpy(view + 0x18, &s, 8);
        memcpy(view + at.eyeState, &s, 8);
        S<uint32_t>(0x20) = id;
        Numbers()[1] = 1.0f;
    }
    static Engine* now;
    static void Update(void*)          // UpdatePreExposure: the frame's pre-exposure from the last number
    {
        Engine& e = *now;
        ++e.updates;
        e.S<float>(e.at.preExposure) = e.Numbers()[0] > 0 ? e.Numbers()[0] : 1.0f;
        e.S<uint8_t>(e.at.used) = e.eyes;
    }
    // One frame: our hook and the update, then the exposure pass.
    void Frame(const void* target, double x, double scene)
    {
        now = this;
        memcpy(view + 0x310, &target, 8);
        V<double>(0xB30) = x;
        MenuCloseExposureTestFrame(reinterpret_cast<void*>(&Update), view, loading, loads);
        if (!eyes || !pass) return;
        uint64_t old = Buffer(Index());
        if (!old && !(S<uint8_t>(8) & 2)) old = Make(Index());  // the very first frame
        S<uint8_t>(8) |= 2;
        if (!old) readEmpty = true;
        read = content[old];
        while (Pending() > 2) {        // ready two frames after they were asked for
            const double v = queue[(write + 4 - Pending()) % 4];
            --Pending();
            Numbers()[0] = static_cast<float>(v);
            Numbers()[2] = static_cast<float>(v * 2);
        }
        Index() = (Index() + 1) % 2;
        uint64_t to = Buffer(Index());
        if (!to) to = Make(Index());
        content[to] = read + (scene - read) * 0.25;
        queue[write] = content[to];
        write = (write + 1) % 4;
        ++Pending();
    }
    uint64_t Make(int i)
    {
        if (made < kMost) ++made;
        Buffer(i) = static_cast<uint64_t>(made);
        content[made] = 1.0;
        return Buffer(i);
    }
    // every buffer that was made is in exactly one place: the engine's two or ours
    bool Whole()
    {
        int phase = 0;
        const uint64_t ours = reinterpret_cast<uint64_t>(MenuCloseExposureTestHeld(&phase));
        bool seen[kMost + 1] = {};
        int n = 0;
        for (const uint64_t b : {Buffer(0), Buffer(1), ours}) {
            if (!b) continue;
            if (b > static_cast<uint64_t>(made) || seen[b]) return false;
            seen[b] = true;
            ++n;
        }
        return n == made && made <= 3 && !readEmpty;
    }
};
Engine* Engine::now = nullptr;

// An engine that has never seen a menu: the exposure the same frames of the world lead to.
struct Right {
    double value = 1.0;
    void Frame(double scene) { value += (scene - value) * 0.25; }
};

static void Logic(const MenuCloseExposureInfo& info)
{
    static Fakes f;
    static bool made = false;
    static uint8_t *cBox, *cCamera;
    if (!made) {
        const uint8_t* const b = f.block;
        memcpy(f.pool + 16, &b, 8);
        cBox = f.Class(0, "BP_Box_Preview_Inventory_C");
        cCamera = f.Class(1, "VAltarCameraActor");
        made = true;
    }
    uint8_t *const box = f.Obj(0), *const camera = f.Obj(1), *const owner = f.Obj(2), *const box2 = f.Obj(3);
    Fakes::Set(box, 0x10, cBox);
    Fakes::Set(box2, 0x10, cBox);
    Fakes::Set(camera, 0x10, cCamera);
    Fakes::Set(owner, 0x10, cCamera);
    Fakes::Set(f.manager, 0x298, owner);
    const auto target = [&](void* to, bool pool = true) {
        const int calls = g_origCalls;
        MenuCloseExposureTestTarget(reinterpret_cast<void*>(&FakeOrig), pool ? f.pool : nullptr, f.manager, to);
        return g_origCalls == calls + 1;
    };
    constexpr double kWorld = 0.0, kFar = 33600000.0;  // cm
    static constexpr double kNight = 9.0, kBoxLight = 2.0;

    // the wrapper of SetViewTarget
    MenuCloseExposureTestReset(&info);
    Check(target(box, false) && MenuCloseExposureTestBox() == nullptr, "menuexp: no name table yet: the box is not known, the game's function ran");
    Check(target(box) && MenuCloseExposureTestBox() == box, "menuexp: the view goes to the menu's box: its address is kept");
    Check(target(camera) && MenuCloseExposureTestBox() == box, "menuexp: back to the camera: the address stays (frames of the box may still be drawn)");
    Check(target(nullptr) && MenuCloseExposureTestBox() == box, "menuexp: no target given (the owner): the address stays");
    Check(target(box2) && MenuCloseExposureTestBox() == box2, "menuexp: another box: its address");
    Fakes::Set(box2, 0x10, cCamera);
    Check(target(box2) && MenuCloseExposureTestBox() == nullptr, "menuexp: something else at that address: not the box any more");
    Fakes::Set(box2, 0x10, cBox);

    static Engine e;
    Right right;
    const auto start = [&](bool on, uint32_t id = 7) {
        e.~Engine();
        new (&e) Engine;
        right = Right{};
        e.Begin(info, id);
        MenuCloseExposureTestReset(&info);
        MenuCloseExposureTestOn(on);
        target(box);
        target(camera);
    };
    const auto world = [&](int n, double scene = kNight) {
        bool same = true;
        for (int i = 0; i < n; ++i) {
            e.Frame(camera, kWorld, scene);
            same = same && e.read == right.value;
            right.Frame(scene);
        }
        return same;                   // every frame started from the exposure of a world that never saw a menu
    };
    const auto menu = [&](int n) { for (int i = 0; i < n; ++i) e.Frame(box, kFar, kBoxLight); };
    const auto counts = [](uint64_t put, uint64_t left) {
        const MenuCloseExposureCounts c = MenuCloseExposureCountsNow();
        return c.put == put && c.left == left;
    };

    // every length of the menu, both buffers, the menu before and after a spare exists
    char what[200];
    for (int first = 6; first <= 7; ++first)
        for (int n = 1; n <= 6; ++n) {
            start(true);
            bool ok = world(first);
            const float number = e.Numbers()[0], light = e.Numbers()[2];
            for (int round = 0; round < 3; ++round) {
                float seen[3];
                memcpy(seen, e.Numbers(), sizeof seen);
                menu(n);
                e.Frame(camera, kWorld, kNight);
                ok = ok && e.read == right.value && e.S<float>(info.preExposure) == seen[0] && e.Pending() == 1 && memcmp(seen, e.Numbers(), sizeof seen) == 0;
                right.Frame(kNight);
                ok = world(4) && ok && e.Numbers()[0] >= number && e.Numbers()[2] >= light && e.Whole();  // the box's low values are never read
            }
            snprintf(what, sizeof what, "menuexp: %d frames of the world, a menu of %d frame(s), three times: the world goes on as if there had been none", first, n);
            Check(ok && counts(3, 0) && e.made == (n == 1 ? 2 : 3), what);
        }
    // the menu's own picture: the same exposure in every frame of the box with the key on and off
    {
        double seen[2][12] = {};
        for (int on = 0; on < 2; ++on) {
            start(on != 0);
            world(6);
            for (int k = 0; k < 12; ++k) {
                menu(1);
                seen[on][k] = e.read;
            }
        }
        Check(memcmp(seen[0], seen[1], sizeof seen[0]) == 0, "menuexp: every frame of the box starts from the same exposure with the key on and off");
        for (int on = 0; on < 2; ++on) {   // the same when the engine does not switch its buffers in every frame
            start(on != 0);
            world(6);
            for (int k = 0; k < 12; ++k) {
                e.pass = k != 0 && k != 1 && k != 4;
                menu(1);
                seen[on][k] = e.read;
            }
            e.pass = true;
        }
        Check(memcmp(seen[0], seen[1], sizeof seen[0]) == 0 && e.Whole(), "menuexp: ... also when a frame of the box has no exposure pass");
        const bool same = world(1);
        Check(same && counts(1, 0), "menuexp: ... and the world's comes back");
    }
    // off: the game's way
    start(false);
    world(6);
    menu(5);
    Check(!world(1) && counts(0, 0) && e.made == 2 && e.Whole() && e.updates == 12, "menuexp: switched off: nothing kept, nothing put back, the game's update ran each frame");
    // the world was still adapting
    start(true);
    world(2);
    menu(9);
    Check(world(8) && counts(1, 0), "menuexp: opened while the exposure was still moving: it goes on from there");
    // target and camera one frame apart, at the open and at the close
    start(true);
    world(6);
    e.Frame(box, kWorld, kNight);      // the target is the box, the camera still in the world: the world is drawn
    bool same = e.read == right.value;
    right.Frame(kNight);
    menu(5);
    e.Frame(camera, kFar, kBoxLight);  // the target is the world, the camera still in the box
    same = same && counts(0, 0);
    Check(world(4) && same && counts(1, 0) && MenuCloseExposureCountsNow().stale == 1 && e.Whole(), "menuexp: target and camera one frame apart at the open and at the close: put back one frame later");
    start(true);
    world(6);
    menu(1);
    e.Frame(camera, kFar, kBoxLight);
    e.Frame(camera, kFar, kBoxLight);
    Check(world(4) && counts(1, 0) && e.Whole(), "menuexp: one frame of the box and two of them: put back");
    // a page change: the world for one frame in between
    start(true);
    world(6);
    menu(3);
    same = world(1);
    menu(3);
    Check(world(3) && same && counts(2, 0) && e.Whole(), "menuexp: a frame of the world between two pages: put back, kept again");
    // the player turned or changed to third person: 9 m; 11 m is another place
    start(true);
    world(6);
    menu(3);
    e.Frame(camera, 900.0, kNight);
    Check(e.read == right.value && counts(1, 0), "menuexp: the camera 9 m from where it was: put back");
    // never put back: every reason
    start(true);
    world(6);
    menu(3);
    double boxValue = 0;
    for (int i = 0; i < 31; ++i) {
        e.Frame(camera, 1100.0, kNight);
        if (!i) boxValue = e.read;
    }
    Check(boxValue != right.value && counts(0, 1) && MenuCloseExposureTestLeft(3) == 1 && e.Whole(), "menuexp: the camera 11 m away for 31 frames: left to the game");
    world(3);
    menu(3);
    e.Frame(camera, kWorld, kNight);
    Check(counts(1, 1) && e.Whole(), "menuexp: ... and the next menu is put back again");
    start(true);
    world(6);
    menu(3);
    e.loading = 1;
    e.Frame(camera, kWorld, kNight);
    e.loading = 0;
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(1) == 1 && e.Whole(), "menuexp: a loading screen: left to the game");
    start(true);
    world(6);
    menu(3);
    ++e.loads;                         // came and went between two frames
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(1) == 1 && e.Whole(), "menuexp: a loading screen that no frame saw: left to the game");
    start(true);
    world(6);
    e.loading = -1;
    menu(3);
    Check(world(2) && counts(1, 0) && MenuCloseExposureCountsNow().blind == 1, "menuexp: loading screens can't be seen: put back, and counted");
    start(true);
    world(6);
    menu(3);
    e.S<uint32_t>(0x20) = 8;           // another view state at the same address
    for (int i = 0; i < 31; ++i) e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(2) == 1 && e.Whole(), "menuexp: another view state: left to the game");
    start(true);
    world(6);
    menu(3);
    e.S<uint8_t>(8) = 0;               // the engine gave its buffers up: places empty, index 0, not valid
    e.Buffer(0) = e.Buffer(1) = 0;
    e.Index() = 0;
    e.Numbers()[0] = 0;
    e.Pending() = 0;
    {
        MenuCloseExposureTestFrame(reinterpret_cast<void*>(&Engine::Update), e.view, 0, 0);  // e.view still names the box
        Check(counts(0, 1) && MenuCloseExposureTestLeft(4) == 1 && e.Buffer(0) == 0 && e.Buffer(1) == 0 && e.Index() == 0, "menuexp: the engine gave its exposure up: nothing written");
    }
    start(true);
    world(6);
    menu(3);
    e.Buffer(1 - e.Index()) = 5;       // somebody else changed a place
    e.content[5] = 3.0;
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(5) == 1, "menuexp: a place that is not as it was left: left to the game");
    start(true);
    world(6);
    menu(3);
    MenuCloseExposureTestOn(false);
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(0) == 1 && e.Whole(), "menuexp: switched off while the menu was open: left to the game");
    MenuCloseExposureTestOn(true);
    world(3);
    menu(2);
    MenuCloseExposureTestOn(false);
    menu(1);
    MenuCloseExposureTestOn(true);
    menu(3);
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 2) && e.Whole(), "menuexp: off and on again inside a menu: the box's exposure is not taken for the world's");
    // eye adaptation off in the menu's settings page, and off all the time
    start(true);
    world(6);
    menu(3);
    e.eyes = false;
    menu(3);
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureTestLeft(4) == 1 && e.Whole(), "menuexp: eye adaptation switched off in the menu: left to the game");
    e.Frame(camera, kWorld, kNight);
    menu(3);
    e.Frame(camera, kWorld, kNight);
    Check(counts(0, 1) && MenuCloseExposureCountsNow().notUsable == 1, "menuexp: opened without eye adaptation: nothing kept");
    e.eyes = true;
    e.Frame(camera, kWorld, kNight);
    // a box that never wrote an exposure
    start(true);
    world(6);
    e.eyes = false;                    // (the flag of the last frame is what is read)
    menu(1);
    e.eyes = true;
    e.S<uint8_t>(info.used) = 1;
    Check(world(3) && counts(1, 0) && e.Whole(), "menuexp: the box never wrote an exposure: the world's is still there");
    // views that are not the player's
    start(true);
    world(6);
    menu(3);
    {
        const uint32_t before = e.Pending();
        const int index = e.Index();
        void* const other = e.otherState;
        const void* const cam = camera;
        memcpy(e.view + 0x310, &cam, 8);
        e.V<double>(0xB30) = kWorld;
        e.V<int>(0x318) = -1;          // a scene capture
        MenuCloseExposureTestFrame(reinterpret_cast<void*>(&Engine::Update), e.view, 0, 0);
        e.V<int>(0x318) = 0;
        memcpy(e.view + 0x18, &other, 8);  // the exposure of another state
        MenuCloseExposureTestFrame(reinterpret_cast<void*>(&Engine::Update), e.view, 0, 0);
        void* const none = nullptr;
        memcpy(e.view + 0x18, &none, 8);
        MenuCloseExposureTestFrame(reinterpret_cast<void*>(&Engine::Update), e.view, 0, 0);
        void* const s = e.state;
        memcpy(e.view + 0x18, &s, 8);
        Check(counts(0, 0) && e.Pending() == before && e.Index() == index, "menuexp: scene captures and views without the player's state: nothing done");
        Check(world(3) && counts(1, 0), "menuexp: ... and the close is still put back");
    }
    // 1000 menus of every kind
    start(true);
    {
        uint32_t seed = 12345;
        const auto roll = [&](uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 16) % n; };
        bool whole = true, right1000 = true;
        uint64_t clean = 0;
        for (int i = 0; i < 1000 && whole; ++i) {
            bool good = true;
            for (uint32_t k = 1 + roll(5); k; --k) e.Frame(camera, kWorld, kNight);
            right.value = e.content[e.Buffer(e.Index())];
            if (roll(4) == 0) {
                e.Frame(box, kWorld, kNight);
                right.value = e.content[e.Buffer(e.Index())];
            }
            for (uint32_t k = 1 + roll(6); k; --k) menu(1), whole = whole && e.Whole();
            if (roll(4) == 0) e.Frame(camera, kFar, kBoxLight);
            switch (roll(10)) {
            case 0: ++e.loads; good = false; break;
            case 1: MenuCloseExposureTestOn(false); good = false; break;
            case 2: e.S<uint32_t>(0x20)++; good = false; for (int k = 0; k < 31; ++k) e.Frame(camera, kWorld, kNight); break;
            default: break;
            }
            e.Frame(camera, kWorld, kNight);
            if (good) ++clean, right1000 = right1000 && e.read == right.value;
            MenuCloseExposureTestOn(true);
            whole = whole && e.Whole();
        }
        Check(whole, "menuexp: 1000 menus, some left to the game: each buffer is in exactly one place, no empty place is read, never more than 3 buffers");
        Check(right1000 && MenuCloseExposureCountsNow().put == clean && clean > 500, "menuexp: ... and each one that could be put back was");
    }
    MenuCloseExposureTestReset(&info);
}

static void Run(const GameModule& game)
{
    MenuCloseExposureInfo d{};
    const bool discovered = MenuCloseExposureDiscover(game, &d);
    Check(discovered, "menuexp: discovery: SetViewTarget and its tables, the pre-exposure update and its call, the exposure state's places");
    if (!discovered) return;
    if (game.timeDateStamp == 0xF19077A4u) {
        Check(d.fn == game.base + 0x3592C60 && d.slotOffset == 0x860 && d.numSlots == 2 && d.call == game.base + 0x22FCCFD && d.update == game.base + 0x215E850 &&
                  d.eyeState == 0x2540 && d.manager == 0x670 && d.used == 0x66C && d.preExposure == 0x668,
              "menuexp: discovery: the places and offsets of build 19115871");
    }
    // one changed byte at each place
    MenuCloseExposureInfo x{};
    {
        int refused = 0, set = 0;
        for (int i = 0; i < d.numChecked; ++i) {
            uint8_t* const at = const_cast<uint8_t*>(d.checked[i]);
            const uint8_t was[1] = {at[0]}, changed[1] = {static_cast<uint8_t>(at[0] ^ 1)};
            if (!WriteCode(at, changed)) continue;
            ++set;
            if (!MenuCloseExposureDiscover(game, &x)) ++refused;
            if (i == 0)
                Check(!InstallMenuCloseExposureFix(true) && *d.firstSlot == d.fn && !MenuCloseExposureState(&x) &&
                          LogContains("[menuexp] the call of the pre-exposure update was not found once: MenuCloseExposureFix not installed"),
                      "menuexp: a changed byte: not installed, nothing written, one log line");
            WriteCode(at, was);
        }
        Check(d.numChecked == 17 && set == d.numChecked && refused == d.numChecked, "menuexp: one changed byte at any of the 17 places compared: refused");
    }
    Logic(d);
    Check(!MenuCloseExposureState(&x), "menuexp: not installed before the install");
    Check(!InstallMenuCloseExposureFix(false) && !MenuCloseExposureState(&x), "menuexp: loaded late: not installed");
    const bool installed = InstallMenuCloseExposureFix(true);
    if (!Installed(installed, "MenuCloseExposureFix (the game view's brightness after a menu closes)")) return;
    int hooked = 0, left = 0;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p == d.hook) ++hooked;
        if (*p == d.fn) ++left;
    }
    const uint8_t* const stub = RipTarget(d.call, 1, 5);
    Check(MenuCloseExposureState(&x) && hooked == d.numSlots && left == 0 && d.call[0] == 0xE8 && stub != d.update && IsOwnCode(stub) && !MenuCloseExposureDiscover(game, &x),
          "menuexp: every slot that held SetViewTarget holds the wrapper, the call goes to our stub");
    Check(InstallMenuCloseExposureFix(true), "menuexp: second installation finds the fix in place");
    Logic(d);
    SetMenuCloseExposureFix(true);
    SetMenuCloseExposureFix(false);
    Check(LogContains("[menuexp] MenuCloseExposureFix 0: the game's way"), "menuexp: switched live, one log line each way");
}

}  // namespace menuexp
