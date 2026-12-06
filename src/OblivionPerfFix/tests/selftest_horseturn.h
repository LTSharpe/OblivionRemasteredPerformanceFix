// HorseTurnDeadBand self-test (S-105; 2026-12-02, third design), included by selftest.cpp: the discovery on the mapped exe
// (PhysicsRotation's owner / controller offsets and its two virtual calls, the horse's ComputeOrientToMovementRotation with its
// acceleration offset, the horse's PhysicsRotation that calls the base, the one vtable slot, the horse's AddInputVector and the
// raw input vector it keeps), the decision on a model of the game's turning (a held noisy stick: no turn; slow sweeps both
// ways: followed, no reversal, never locked; flicks: the game's frames; +-180; a missing, disagreeing or stale raw input: the
// game's turn), the decision against a copy of the ride build's (bit for bit), Wrap180, the hook's glue on fake objects
// (gating, the yaw write), and the install (the slot holds the hook).
#pragma once
namespace hturn {

// The decision as built in the ride's lab DLL 65C78CE2 (commit 1d3a71a), copied verbatim with its Wrap180 (a loop by
// 360) and its constants: the s105fix changes must leave every output of HorseTurnDecide bit for bit as this one.
constexpr double kRefRawTolerance = 0.05, kRefTrustSeconds = 0.15, kRefTrustMaxSeconds = 1.0;
static double RefWrap(double x)
{
    if (!std::isfinite(x)) return 0.0;
    while (x > 180.0) x -= 360.0;
    while (x <= -180.0) x += 360.0;
    return x;
}
static HorseTurnStep RefDecide(HorseTurnTrack* t, double e, double rawErr, bool rawValid, double nowSec, int bandDeg)
{
    HorseTurnStep r{};
    const double band = static_cast<double>(bandDeg);
    if (!(band > 0.0) || !std::isfinite(e)) return r;  // the game's value
    if (!rawValid || !std::isfinite(rawErr)) {
        *t = {};
        r.state = 3;  // no raw input: the game's value
        return r;
    }
    const double ae = std::fabs(e);
    double d = e;  // the stick's direction, as an angle from the horse's nose
    if (std::fabs(RefWrap(rawErr - e)) <= kRefRawTolerance) {
        // the game's own target points at the raw input's direction: it is the stick's direction, exactly
        t->trustUntil = nowSec + kRefTrustSeconds;
        t->agreedAt = nowSec;
    } else if (e != 0.0 && t->trustUntil > 0.0 && nowSec <= t->trustUntil && nowSec > t->trustUntil - 2.0 * kRefTrustSeconds &&
               ((rawErr > 0.0) == (e > 0.0)) && std::fabs(rawErr) > ae) {
        // the game's target is the nose turned by the frame's limit toward a direction further away: how far, from the raw
        // input. It goes on counting while it fits like this (the band can be more than one frame's limit, and the horse
        // then rests or follows further away than the game's target ever agrees), for a bounded time
        d = rawErr;
        if (nowSec >= t->agreedAt && nowSec - t->agreedAt <= kRefTrustMaxSeconds) t->trustUntil = nowSec + kRefTrustSeconds;
    } else {
        r.state = 3;  // the two do not fit together: the game's value
        return r;
    }
    if (std::fabs(d) <= band) {
        r.state = 1;  // within the play: no turn
        r.changed = e != 0.0;
        return r;
    }
    const double turn = d - (d > 0.0 ? band : -band);  // stops the band short of the stick's direction
    if (std::fabs(turn) >= ae) return r;  // the game's own step or more: the game's value
    r.state = 2;
    r.changed = true;
    r.turn = turn;
    return r;
}
static bool SameStep(const HorseTurnStep& a, const HorseTurnStep& b)
{
    return a.changed == b.changed && a.state == b.state && memcmp(&a.turn, &b.turn, sizeof a.turn) == 0;
}
static bool SameTrack(const HorseTurnTrack& a, const HorseTurnTrack& b) { return memcmp(&a, &b, sizeof a) == 0; }
static uint64_t g_digNew = 1469598103934665603ull, g_digRef = 1469598103934665603ull;
static int g_refMismatch = 0;
static void Dig(uint64_t& h, const HorseTurnStep& st, const HorseTurnTrack& t)
{
    const auto add = [&h](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull;
    };
    const uint8_t c = st.changed ? 1 : 0;
    add(&c, 1);
    add(&st.turn, 8);
    add(&st.state, 4);
    add(&t, sizeof t);
}
// HorseTurnDecide, checked against the reference on the same inputs and a twin track; both feed a digest
static HorseTurnStep DecideChecked(HorseTurnTrack* t, HorseTurnTrack* rt, double e, double rawErr, bool rawValid, double now, int band)
{
    const HorseTurnStep a = HorseTurnDecide(t, e, rawErr, rawValid, now, band);
    const HorseTurnStep b = RefDecide(rt, e, rawErr, rawValid, now, band);
    if (!SameStep(a, b) || !SameTrack(*t, *rt)) ++g_refMismatch;
    Dig(g_digNew, a, *t);
    Dig(g_digRef, b, *rt);
    return a;
}

// ---- the hook's glue on fake objects (no game memory): a fake movement component, its owner and a controller with a
// class chain and a name pool, a fake input subsystem, and a stub for the game's function; called through a fake vtable
// slot as the game calls it ----
struct TRot {
    double pitch, yaw, roll;
};
static TRot g_fakeOrigOut{};
static int g_fakeOrigCalls = 0;
static TRot* FakeOrig(void*, TRot* ret, const TRot*, float, TRot*)
{
    ++g_fakeOrigCalls;
    *ret = g_fakeOrigOut;
    return ret;
}
static TRot* FakeGdr(const void*, TRot* ret)
{
    *ret = TRot{0.0, 33.0, 0.0};
    return ret;
}
static void GlueRun()
{
    using CoFnT = TRot* (*)(void*, TRot*, const TRot*, float, TRot*);
    constexpr uint32_t kOwner = 0x180, kCtl = 0x2D0, kGdr = 0x7A0, kAcc = 0x318, kRaw = 0x12D8, kInType = 0x91, kSlot = 0x768;
    // name pool: block 0 at pool+16; an entry = uint16 (length << 6) then the characters, at index * 2
    alignas(8) static uint8_t block[256];
    alignas(8) static uint8_t pool[64];
    memset(block, 0, sizeof block);
    memset(pool, 0, sizeof pool);
    const auto put = [](uint32_t index, const char* name) {
        const uint16_t hdr = static_cast<uint16_t>(strlen(name) << 6);
        memcpy(block + index * 2, &hdr, 2);
        memcpy(block + index * 2 + 2, name, strlen(name));
    };
    put(0, "PlayerController");
    put(12, "VAltarPlayerController");
    put(28, "AIController");
    const uint8_t* bp = block;
    memcpy(pool + 16, &bp, 8);
    alignas(16) static uint8_t clsPc[0x48], clsSub[0x48], clsAi[0x48];
    const auto cls = [](uint8_t* c, uint32_t index, const uint8_t* super) {
        memset(c, 0, 0x48);
        memcpy(c + 0x18, &index, 4);
        memcpy(c + 0x40, &super, 8);
    };
    cls(clsPc, 0, nullptr);
    cls(clsSub, 12, clsPc);
    cls(clsAi, 28, nullptr);
    static void* ctlTable[kGdr / 8 + 1];
    ctlTable[kGdr / 8] = reinterpret_cast<void*>(&FakeGdr);
    alignas(16) static uint8_t ctl[0x20], owner[0x300], cmc[0x1400], input[0x100];
    memset(ctl, 0, sizeof ctl);
    memset(owner, 0, sizeof owner);
    memset(cmc, 0, sizeof cmc);
    memset(input, 0, sizeof input);
    void** const ct = ctlTable;
    memcpy(ctl, &ct, 8);
    const uint8_t* const sub = clsSub;
    memcpy(ctl + 0x10, &sub, 8);
    const uint8_t* const cp = ctl;
    memcpy(owner + kCtl, &cp, 8);
    const uint8_t* const op = owner;
    memcpy(cmc + kOwner, &op, 8);
    input[kInType] = 1;  // gamepad
    const auto setAcc = [&](double x, double y) {
        const double a[3] = {x, y, 0.0};
        memcpy(cmc + kAcc, a, sizeof a);
    };
    const double kD = 3.14159265358979323846 / 180.0;
    const auto setRaw = [&](double yawDeg) {
        const double v[3] = {std::cos(yawDeg * kD), std::sin(yawDeg * kD), 0.0};
        memcpy(cmc + kRaw, v, sizeof v);
    };
    HorseTurnTestRig rig{};
    rig.d.ownerOff = kOwner;
    rig.d.controllerOff = kCtl;
    rig.d.gdrDisp = kGdr;
    rig.d.accelOff = kAcc;
    rig.d.rawInputOff = kRaw;
    rig.d.inputTypeOff = kInType;
    rig.orig = reinterpret_cast<void*>(&FakeOrig);
    rig.pool = pool;
    rig.input = input;
    rig.band = 2;
    void* const hook = HorseTurnTestBegin(rig);
    if (!hook) {
        Check(false, "HorseTurnDeadBand glue: the test rig");
        return;
    }
    static void* cmcTable[kSlot / 8 + 1];
    cmcTable[kSlot / 8] = hook;
    const CoFnT call = reinterpret_cast<CoFnT>(cmcTable[kSlot / 8]);  // as the game: call [vtable+0x768]
    // one call: cur yaw, the stub's answer (pitch and roll set too); returns the bytes handed back
    TRot delta{0, 0.5, 0};
    const auto run = [&](double curYaw, double origYaw, TRot* out) {
        g_fakeOrigOut = TRot{1.25, origYaw, -3.5};
        const TRot cur{0.0, curYaw, 0.0};
        TRot ret{};
        TRot* const r = call(cmc, &ret, &cur, 1.0f / 60.0f, &delta);
        *out = ret;
        return r == &ret;
    };
    const auto untouched = [&](double curYaw, double origYaw) {
        TRot o{};
        const bool ok = run(curYaw, origYaw, &o);
        return ok && memcmp(&o, &g_fakeOrigOut, sizeof o) == 0;
    };
    setAcc(100.0, 0.0);
    const int callsBefore = g_fakeOrigCalls;
    bool ok = true;
    // held: the raw input agrees with the game's small turn (10 -> 10.5): the horse's own yaw, bit for bit
    setRaw(10.5);
    TRot o{};
    ok = run(10.0, 10.5, &o) && o.yaw == 10.0 && o.pitch == 1.25 && o.roll == -3.5;
    Check(ok, "HorseTurnDeadBand glue: gamepad, the player's horse, within the play: the yaw handed back is the horse's own (pitch and roll the game's)");
    // stops the band short: the game asks its limit 1.2 toward a stick 2.9 away (the raw input counts): a turn of 0.9
    setRaw(12.9);
    ok = run(10.0, 11.2, &o) && std::fabs(o.yaw - 10.9) < 1e-9 && o.pitch == 1.25 && o.roll == -3.5;
    Check(ok, "HorseTurnDeadBand glue: beyond the play: the turn stops the band short (10 + 0.9), pitch and roll the game's");
    // a turn bigger than the game's step: the game's value
    setRaw(40.0);
    Check(untouched(10.0, 11.2), "HorseTurnDeadBand glue: a stick 30 degrees away: the game's value, bit for bit");
    // across +-180: the horse at 179.5, the game asks 0.6 to -179.9, the raw input agrees: held at 179.5
    setRaw(-179.9);
    ok = run(179.5, -179.9, &o) && o.yaw == 179.5;
    Check(ok, "HorseTurnDeadBand glue: the play across +-180 (held at the horse's yaw)");
    // the stick released (no acceleration): the game's value, and the trust is gone afterwards
    setAcc(0.0, 0.0);
    setRaw(12.9);
    const bool rel = untouched(10.0, 11.2);
    setAcc(100.0, 0.0);
    Check(rel && untouched(10.0, 11.2), "HorseTurnDeadBand glue: the stick released: the game's value; then a limited turn without a fresh agreement: the game's");
    // no raw input vector: the game's value
    memset(cmc + kRaw, 0, 24);
    Check(untouched(10.0, 10.5), "HorseTurnDeadBand glue: no raw input: the game's value");
    // keyboard and mouse mode, the input mode not known yet, band 0: the game's value, bit for bit
    setRaw(10.5);
    input[kInType] = 0;
    const bool kb = untouched(10.0, 10.5);
    input[kInType] = 1;
    HorseTurnTestSet(nullptr, 2);
    const bool unknownMode = untouched(10.0, 10.5);
    HorseTurnTestSet(input, 0);
    const bool off = untouched(10.0, 10.5);
    HorseTurnTestSet(input, 2);
    Check(kb && unknownMode && off, "HorseTurnDeadBand glue: keyboard/mouse mode, the input mode not known, band 0: the game's value, bit for bit");
    // another character's controller (AIController), a controller class without PlayerController: the game's value
    const uint8_t* const ai = clsAi;
    memcpy(ctl + 0x10, &ai, 8);
    const bool other = untouched(10.0, 10.5);
    memcpy(ctl + 0x10, &sub, 8);
    // no owner, no controller: the game's value
    const uint8_t* const none = nullptr;
    memcpy(cmc + kOwner, &none, 8);
    const bool noOwner = untouched(10.0, 10.5);
    memcpy(cmc + kOwner, &op, 8);
    memcpy(owner + kCtl, &none, 8);
    const bool noCtl = untouched(10.0, 10.5);
    memcpy(owner + kCtl, &cp, 8);
    Check(other && noOwner && noCtl, "HorseTurnDeadBand glue: an NPC's controller, no owner, no controller: the game's value, bit for bit");
    // the player's controller again (cached verdicts), and the game's function was called once per call
    ok = run(10.0, 10.5, &o) && o.yaw == 10.0;
    Check(ok && g_fakeOrigCalls - callsBefore == 14, "HorseTurnDeadBand glue: the player's horse again after other classes (verdict cache); the game's function called once per call");
    HorseTurnTestEnd();
}

static void WrapRun()
{
    // the bounded Wrap180 against the loop it replaced, bit for bit over (-720, 720] and the edges; a huge value returns
    uint32_t r = 777;
    int diff = 0;
    const auto cmp = [&](double x) {
        const double a = HorseTurnTestWrap(x), b = RefWrap(x);
        if (memcmp(&a, &b, 8) != 0) ++diff;
    };
    for (double x : {0.0, -0.0, 180.0, -180.0, 360.0, -360.0, 540.0, -540.0, 720.0, -720.0, 179.99999999999997, -179.99999999999997,
                     180.00000000000003, -180.00000000000003, 1e-300, -1e-300, 359.9, -359.9})
        cmp(x);
    for (int i = 0; i < 200000; ++i) {
        r = r * 1664525u + 1013904223u;
        const double u = (static_cast<double>(r) / 4294967296.0) * 1440.0 - 720.0;
        cmp(u);
        cmp(u * 0.25);
    }
    const double big = HorseTurnTestWrap(1e300), inf = HorseTurnTestWrap(std::numeric_limits<double>::infinity());
    Check(diff == 0 && big > -180.0 && big <= 180.0 && inf == 0.0,
          "HorseTurnDeadBand: Wrap180 by remainder gives the old loop's bits over (-720, 720], and a huge value returns at once");
}

static void Run(const GameModule& game)
{
    HorseTurnInfo d{};
    LARGE_INTEGER q0, q1, qf;
    QueryPerformanceCounter(&q0);
    const bool found = HorseTurnDiscover(game, &d);
    QueryPerformanceCounter(&q1);
    QueryPerformanceFrequency(&qf);
    printf("      HorseTurnDiscover %.1f ms\n", 1000.0 * static_cast<double>(q1.QuadPart - q0.QuadPart) / static_cast<double>(qf.QuadPart));
    Check(found && d.physRotMatches == 1 && d.horseCoMatches == 1 && d.horsePrMatches == 1 && d.slotHits == 1,
          "HorseTurnDeadBand: PhysicsRotation, the horse's ComputeOrientToMovementRotation and PhysicsRotation, one vtable slot");
    Check(d.ownerOff == 0x180 && d.controllerOff == 0x2D0 && d.coDisp == 0x768 && d.gdrDisp == 0x7A0 && d.accelOff == 0x318,
          "HorseTurnDeadBand: CharacterOwner +0x180, Controller +0x2D0, ComputeOrientToMovementRotation slot +0x768, "
          "GetDesiredRotation slot +0x7A0, Acceleration +0x318");
    Check(d.inputTypeMatches == 1 && d.inputTypeOff == 0x91, "HorseTurnDeadBand: CommonInputSubsystem.CurrentInputType +0x91 (the gamepad gate)");
    Check(d.horseAivMatches == 1 && d.rawInputOff == 0x12D8,
          "HorseTurnDeadBand: the horse's AddInputVector (one, in the same vtable) keeps the raw input vector at +0x12D8");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(d.physRot - game.base == 0x2FEF550 && d.horseCo - game.base == 0x47F6860 && d.horsePr - game.base == 0x480D020 &&
                  reinterpret_cast<uint8_t*>(d.slot) - game.base == 0x7C582A8 && reinterpret_cast<uint8_t*>(d.vtable) - game.base == 0x7C57B40 &&
                  d.horseAiv - game.base == 0x47F0FE0 && d.vtable[0x648 / 8] == d.horseAiv,
              "HorseTurnDeadBand: exe+0x2FEF550 / +0x47F6860 / +0x480D020, slot exe+0x7C582A8 in the vtable at exe+0x7C57B40, AddInputVector "
              "exe+0x47F0FE0 in slot +0x648 (build 19115871)");
    Check(found && d.vtableRefs >= 1 && d.baseTables >= 1 && d.prDisp == 0x8B8,
          "HorseTurnDeadBand: the table's start is checked on its own (code stores it; the horse's PhysicsRotation at +0x8B8 as the base "
          "PhysicsRotation in another table whose start code stores)");
    if (found) printf("      table start code references %d, other tables %d (pass over .text %.1f ms)\n", d.vtableRefs, d.baseTables, d.leaScanMs);
    if (found)
        Check(d.vtable[0x8B8 / 8] == d.horsePr,
              "HorseTurnDeadBand: the same table's PhysicsRotation slot (+0x8B8) holds the horse's PhysicsRotation");

    // ---- the decision, on a model of the game's turning (measured 2026-12-02): the frame's step s = atan(rate x dt); the game
    // asks for e = the true direction's angle from the horse clamped to +-s; the horse lands on what is handed back ----
    struct Model {
        double h = 0;  // the horse's yaw
        HorseTurnTrack t{}, rt{};  // rt: the reference decision's twin
        double now = 100.0, prev = 0, path = 0;
        int reversals = 0, held = 0, changed = 0, away = 0;
    };
    const double kPi = 3.14159265358979323846;
    const auto wrap = [](double x) {
        while (x > 180.0) x -= 360.0;
        while (x <= -180.0) x += 360.0;
        return x;
    };
    // one frame: T = the stick's true direction; raw: 0 = no raw input, 1 = the true one, 2 = a stale one (rawErr given)
    const auto frame = [&](Model& m, double T, double fps, int band, int raw = 1, double staleErr = 0.0) {
        const double s = std::atan(100.0 / fps * kPi / 180.0) * 180.0 / kPi;
        const double dTrue = wrap(T - m.h);
        double e = dTrue > s ? s : dTrue < -s ? -s : dTrue;
        if (std::fabs(e) < 1e-3) e = 0.0;  // the engine's tolerance
        double mv = e;
        const HorseTurnStep st = DecideChecked(&m.t, &m.rt, e, raw == 2 ? staleErr : dTrue, raw != 0, m.now, band);
        if (st.changed) {
            mv = st.turn;
            ++m.changed;
            if (st.turn == 0.0) ++m.held;
            if (st.turn * e < 0.0 || std::fabs(st.turn) > std::fabs(e)) ++m.away;  // never against or past the game's own turn
        }
        if (std::fabs(mv) < 1e-3) mv = 0.0;
        if (mv != 0.0) {
            if (mv * m.prev < 0.0) ++m.reversals;
            m.prev = mv;
            m.path += std::fabs(mv);
        }
        m.h = wrap(m.h + mv);
        m.now += 1.0 / fps;
        return st;
    };
    uint32_t rng = 12345;
    const auto counts = [&](int k) {  // a stick reading's noise: -k..k counts of 0.525 degrees
        rng = rng * 1664525u + 1013904223u;
        return 0.525 * (static_cast<int>((rng >> 16) % static_cast<uint32_t>(2 * k + 1)) - k);
    };
    {
        // off: the game's value in every case
        Model m;
        int changed = 0;
        for (int i = 0; i < 200; ++i) changed += frame(m, 13.0 + counts(2), 60.0, 0).changed ? 1 : 0;
        Check(changed == 0 && m.t.trustUntil == 0.0, "HorseTurnDeadBand: band 0 never changes the game's value");
    }
    {
        // a held noisy stick (13 degrees, +-2 counts every frame) at 30 / 60 / 144 / 500 fps: after the first second no turn at all
        bool ok = true;
        for (double fps : {30.0, 60.0, 144.0, 500.0}) {
            Model m;
            m.h = 13.0;
            for (int i = 0; i < static_cast<int>(fps); ++i) frame(m, 13.0 + counts(2), fps, 2);
            m.reversals = 0;
            m.path = 0;
            for (int i = 0; i < static_cast<int>(20 * fps); ++i) frame(m, 13.0 + counts(2), fps, 2);
            if (m.reversals != 0 || m.path != 0.0 || std::fabs(wrap(13.0 - m.h)) > 2.0 || m.away) ok = false;
        }
        Check(ok, "HorseTurnDeadBand: a held stick with +-2 counts of noise: no turn after the first second (30 / 60 / 144 / 500 fps)");
    }
    {
        // slow clean sweeps, both directions, also across +-180: followed without a reversal, never more than the band (plus a
        // frame of the sweep) behind, the whole turn made but for the band
        bool ok = true;
        for (double fps : {30.0, 60.0, 144.0})
            for (double rate : {5.0, 10.0, 20.0, 40.0})
                for (double sign : {1.0, -1.0})
                    for (double base : {0.0, 170.0 * sign}) {
                        Model m;
                        m.h = wrap(base);
                        double worst = 0;
                        const int n = static_cast<int>(60.0 / rate * fps);
                        for (int i = 0; i <= n; ++i) {
                            const double T = wrap(base + sign * rate * i / fps);
                            frame(m, T, fps, 2);
                            worst = std::fmax(worst, std::fabs(wrap(T - m.h)));
                        }
                        const double end = std::fabs(wrap(base + sign * 60.0 - m.h));
                        if (m.reversals != 0 || worst > 2.0 + rate / fps + 1e-6 || end > 2.05 + 1e-6 || m.away) ok = false;
                    }
        Check(ok, "HorseTurnDeadBand: clean stick sweeps of 5-40 deg/s both ways (also across +-180) are followed: no reversal, at most the "
                  "band behind");
    }
    {
        // noisy sweeps (10 and 20 deg/s, +-2 counts), both directions: the horse makes the turn, no reversal (the game: 20 and more)
        bool ok = true;
        for (double fps : {30.0, 60.0, 144.0})
            for (double rate : {10.0, 20.0})
                for (double sign : {1.0, -1.0}) {
                    Model m, g;
                    const int n = static_cast<int>(60.0 / rate * fps);
                    for (int i = 0; i <= n; ++i) {
                        const double T = sign * rate * i / fps + counts(2);
                        frame(m, T, fps, 2);
                        frame(g, T, fps, 0);
                        if (i == static_cast<int>(0.25 * fps)) m.reversals = 0;  // the first frames, until one confirms the raw input: the game's
                    }
                    if (std::fabs(wrap(sign * 60.0 - m.h)) > 2.0 + 1.05 + 1e-6 || m.reversals != 0 || g.reversals < 20 || m.away) ok = false;
                }
        Check(ok, "HorseTurnDeadBand: noisy stick sweeps both ways: the turn is made (within the band and the noise), no reversal after the first 0.25 s");
    }
    {
        // a flick to 90 degrees and back: the same frames as the game until within the band, one reversal
        bool ok = true;
        for (double fps : {30.0, 60.0, 144.0}) {
            Model m, g;
            int fm = -1, fg = -1;
            for (int i = 0; i < static_cast<int>(3 * fps); ++i) {
                const double T = i < static_cast<int>(1.5 * fps) ? 90.0 : 0.0;
                frame(m, T, fps, 2);
                frame(g, T, fps, 0);
                if (fm < 0 && std::fabs(wrap(90.0 - m.h)) <= 2.0) fm = i;
                if (fg < 0 && std::fabs(wrap(90.0 - g.h)) <= 2.0) fg = i;
            }
            if (fm < 0 || fm != fg || m.reversals != 1 || std::fabs(m.h) > 2.0 + 1e-6 || m.away) ok = false;
        }
        Check(ok, "HorseTurnDeadBand: a flick to 90 degrees and back turns in the same frames as the game, one reversal");
    }
    {
        // no raw input at all: the game's turn in every frame (noise, then a sweep)
        Model m, g;
        bool same = true;
        for (int i = 0; i <= 480; ++i) {
            const double T = (i < 120 ? 0.0 : 10.0 * (i - 120) / 60.0) + counts(2);
            frame(m, T, 60.0, 2, 0);
            frame(g, T, 60.0, 0);
            if (m.h != g.h) same = false;
        }
        Check(m.changed == 0 && same, "HorseTurnDeadBand: without the raw input every frame is the game's turn");
    }
    {
        // a raw input that never agreed with the game (says 1.8 degrees while the stick is 50 away): never used
        Model m, g;
        bool same = true;
        for (int i = 0; i < 25; ++i) {
            frame(m, 50.0, 60.0, 2, 2, 1.8);
            frame(g, 50.0, 60.0, 0);
            if (m.h != g.h) same = false;
        }
        Check(m.changed == 0 && same, "HorseTurnDeadBand: a raw input that does not agree with the game's target is not used (the game's turn)");
    }
    {
        // a raw input that agreed and then went stale (stays 1.8 degrees while the stick went 50 away): the horse is held for
        // 1.15 s at most, then turns as the game (no lock)
        Model m;
        for (int i = 0; i < 30; ++i) frame(m, 0.5, 60.0, 2);  // agrees (a turn smaller than the step: held)
        const int heldBefore = m.held;
        for (int i = 0; i < 90; ++i) frame(m, 50.0, 60.0, 2, 2, 1.8);
        const int heldStale = m.held - heldBefore;
        for (int i = 0; i < 60; ++i) frame(m, 50.0, 60.0, 2, 2, 1.8);
        Check(heldStale >= 1 && heldStale <= 70 && std::fabs(50.0 - m.h) <= 1.7, "HorseTurnDeadBand: a raw input gone stale holds the horse for 1.15 s at most");
    }
    {
        // a raw input that agreed once and then stays inside the play without ever agreeing again, while the game asks for a
        // full step every frame (not this frame's stick): held for 1.15 s at the very most, then the game's turn
        HorseTurnTrack t{}, rt{};
        DecideChecked(&t, &rt, 0.5, 0.5, true, 50.0, 2);
        int heldFrames = 0, lastHeld = -1;
        for (int i = 0; i < 240; ++i) {
            const HorseTurnStep st = DecideChecked(&t, &rt, 1.2, 1.5 + 0.001 * (i % 7), true, 50.0 + (i + 1) / 60.0, 2);
            if (st.changed) {
                ++heldFrames;
                lastHeld = i;
            }
        }
        Check(heldFrames >= 30 && lastHeld <= 70, "HorseTurnDeadBand: a raw input that never agrees again holds the horse for 1.15 s at most");
    }
    {
        // a steady turn of the stick's direction (the camera turning, 15 deg/s) with the band above one frame's limit (60 and
        // 144 fps): followed smoothly from the band's distance: no reversal, and after the first second at most 4 frames in a
        // second (the catch-up when the 1 s runs out) turn by more than 1.5 times the direction's own movement
        bool ok = true;
        for (double fps : {60.0, 144.0}) {
            for (double sg : {1.0, -1.0}) {
                Model m;
                int big = 0;
                const int n = static_cast<int>(8 * fps);
                for (int i = 0; i < n; ++i) {
                    const double before = m.h;
                    frame(m, wrap(sg * 15.0 * i / fps), fps, 2);
                    if (i > static_cast<int>(fps) && std::fabs(wrap(m.h - before)) > 1.5 * 15.0 / fps + 1e-9) ++big;
                }
                const double left = std::fabs(wrap(sg * 15.0 * (n - 1) / fps - m.h));
                if (m.reversals != 0 || big > 28 || left > 2.0 + 1e-6) ok = false;
            }
        }
        Check(ok, "HorseTurnDeadBand: a steady 15 deg/s turn is followed smoothly from the band's distance (60 and 144 fps, both ways)");
    }
    {
        // the game's asked turn alone is no proof of the stick's direction: asked 1.2 degrees every frame (a limit) while the raw
        // input is 30 degrees away: never held, also right after the two had agreed
        HorseTurnTrack t{}, rt{};
        int changed = 0;
        DecideChecked(&t, &rt, 0.5, 0.5, true, 50.0, 2);  // agreed
        for (int i = 0; i < 60; ++i) changed += DecideChecked(&t, &rt, 1.2, 30.0, true, 50.0 + (i + 1) / 60.0, 2).changed ? 1 : 0;
        Check(changed == 0, "HorseTurnDeadBand: a limited asked turn toward a far stick direction is never held");
    }
    {
        // across +-180: 1 degree away over the seam is within the play; 5.5 degrees away turns the short way and stops short
        Model m;
        m.h = 179.5;
        for (int i = 0; i < 30; ++i) frame(m, -179.5, 60.0, 2);
        const bool heldOver = m.h == 179.5;
        for (int i = 0; i < 30; ++i) frame(m, -175.0, 60.0, 2);
        const double left = wrap(-175.0 - m.h);
        Check(heldOver && left > 1.0 && left <= 2.0 + 1e-6 && m.reversals == 0, "HorseTurnDeadBand: the play is measured across +-180");
    }
    {
        // 6000 frames of noise, flicks and sweeps with the raw input sometimes missing or stale: a changed turn is never against
        // the game's own turn nor bigger than it
        Model m;
        double T = 0;
        for (int i = 0; i < 6000; ++i) {
            if (i % 500 == 0) T = wrap(T + 77.0);
            if (i % 500 > 300) T = wrap(T + 0.2);
            const int raw = (i / 250) % 4 == 3 ? 2 : (i / 250) % 4 == 2 ? 0 : 1;
            frame(m, T + counts(3), i % 1000 < 500 ? 60.0 : 144.0, 3, raw, counts(3));
        }
        Check(m.away == 0 && m.changed > 100, "HorseTurnDeadBand: a changed turn is never against the game's own turn nor bigger than it");
    }
    {
        // the decision unchanged (s105fix): 400000 random calls (asked turns and raw angles over the whole circle and near each
        // other, agreements, limits, missing / non-finite inputs, time steps from 0.5 ms to 2 s, bands 0-5) against the
        // reference, on twin tracks; with every call of the model tests above, the two digests must be equal
        HorseTurnTrack t{}, rt{};
        uint32_t r = 4242;
        const auto u01 = [&r]() {
            r = r * 1664525u + 1013904223u;
            return static_cast<double>(r >> 8) / 16777216.0;
        };
        double now = 10.0;
        for (int i = 0; i < 400000; ++i) {
            const double kind = u01();
            double e = (u01() * 2.0 - 1.0) * (kind < 0.3 ? 180.0 : 3.0);
            double raw = kind < 0.5 ? e + (u01() * 2.0 - 1.0) * 0.08 : kind < 0.8 ? e * (1.0 + u01() * 4.0) : (u01() * 2.0 - 1.0) * 180.0;
            if (u01() < 0.05) e = std::floor(e);
            if (u01() < 0.01) raw = std::numeric_limits<double>::quiet_NaN();
            if (u01() < 0.005) e = std::numeric_limits<double>::infinity();
            if (u01() < 0.02) e = 0.0;
            const bool valid = u01() > 0.03;
            now += u01() < 0.01 ? 2.0 * u01() : 0.0005 + 0.05 * u01();
            DecideChecked(&t, &rt, e, raw, valid, now, static_cast<int>(u01() * 6.0));
        }
        printf("      HorseTurnDecide digest %016llX, reference (65C78CE2) %016llX, mismatching calls %d\n",
               static_cast<unsigned long long>(g_digNew), static_cast<unsigned long long>(g_digRef), g_refMismatch);
        Check(g_refMismatch == 0 && g_digNew == g_digRef,
              "HorseTurnDeadBand: the decision gives the ride build's outputs bit for bit (every model call above and 400000 random calls)");
    }
    WrapRun();
    GlueRun();
    if (!found) return;

    // ---- the install on the mapped exe ----
    if (!Installed(InstallHorseTurnDeadBand(), "HorseTurnDeadBand (installs on the mapped exe)")) return;
    void** slot = nullptr;
    void* hook = nullptr;
    Check(HorseTurnInstalledInfo(&slot, &hook) && slot == d.slot && *slot == hook, "HorseTurnDeadBand: the vtable slot holds the hook");
    Check(InstallHorseTurnDeadBand(), "HorseTurnDeadBand: a second install finds it in place");
}

}  // namespace hturn
