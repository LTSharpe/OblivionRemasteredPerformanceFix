// SwimSoundPositionFix self-test (S-123, found with GitHub #64), included by selftest.cpp: the bank walk on synthetic banks laid out like
// char_fol_swim.bnk (our own bytes: a bank header, a HIRC chunk with the four listed switch containers and others), every
// refusal, a second pass, another bank version, truncated banks, then one call through WorldSoundPositionFix's bank-loader
// hook with a fake original (writable and read-only bank). Needs the hooks installed by the WorldSoundPositionFix block.
#pragma once
namespace swimsound {

constexpr uint32_t kGroup = 0xE4CE6EB1, k1st = 0x47C78432, k3rd = 0xA4B0480F;

struct Builder {
    std::vector<uint8_t> hirc;
    int nobj = 0;
    void U8(uint8_t v) { hirc.push_back(v); }
    void U32(uint32_t v)
    {
        for (int k = 0; k < 4; ++k) hirc.push_back(static_cast<uint8_t>(v >> (8 * k)));
    }
    Builder() { U32(0); }
    // one switch container: node header with `parent`, node-base filler (optionally holding a stray run), the run with
    // `def`, continuous-validation byte, children, switch list, params; returns the offset of the default within hirc
    size_t Container(uint8_t type, uint32_t id, uint32_t parent, uint32_t def, uint32_t c1, uint32_t c3, uint32_t map3 = 0,
                     bool strayRun = false, int extraTail = 0, int nfx = 0, int nmeta = 0, bool child1First = false,
                     bool list3First = false)
    {
        U8(type);
        const size_t sizeAt = hirc.size();
        U32(0);
        U32(id);
        U8(nfx ? 1 : 0);
        U8(static_cast<uint8_t>(nfx));
        if (nfx) {
            U8(0);
            for (int k = 0; k < nfx; ++k) { U8(static_cast<uint8_t>(k)); U32(0x29DCEA45); U8(0); }
        }
        U8(nmeta ? 1 : 0);  // metadata
        U8(static_cast<uint8_t>(nmeta));
        for (int k = 0; k < nmeta; ++k) { U8(static_cast<uint8_t>(k)); U32(0x0BADF00D); U8(0); }
        U32(0);  // bus
        U32(parent);
        for (int k = 0; k < 18; ++k) U8(static_cast<uint8_t>(0x10 + k));  // rest of the node base (props, positioning, ...)
        if (strayRun) { U8(0); U32(kGroup); U32(k1st); }
        U8(0);
        U32(kGroup);
        const size_t defAt = hirc.size();
        U32(def);
        U8(0);  // continuous validation
        U32(2);
        U32(child1First ? c1 : c3);
        U32(child1First ? c3 : c1);
        U32(2);
        if (list3First) { U32(k3rd); U32(1); U32(map3 ? map3 : c3); }
        U32(k1st); U32(1); U32(c1);
        if (!list3First) { U32(k3rd); U32(1); U32(map3 ? map3 : c3); }
        U32(2);
        for (int k = 0; k < 28; ++k) U8(k % 14 == 4 ? 1 : 0);
        for (int k = 0; k < extraTail; ++k) U8(0x77);
        const uint32_t osz = static_cast<uint32_t>(hirc.size() - sizeAt - 4);
        memcpy(hirc.data() + sizeAt, &osz, 4);
        ++nobj;
        return defAt;
    }
    std::vector<uint8_t> Bank(uint32_t version)
    {
        const uint32_t count = static_cast<uint32_t>(nobj);
        memcpy(hirc.data(), &count, 4);
        std::vector<uint8_t> b = {'B', 'K', 'H', 'D', 8, 0, 0, 0};
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(version >> (8 * k)));
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(0x93381462u >> (8 * k)));
        const uint32_t n = static_cast<uint32_t>(hirc.size());
        b.insert(b.end(), {'H', 'I', 'R', 'C'});
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(n >> (8 * k)));
        b.insert(b.end(), hirc.begin(), hirc.end());
        return b;
    }
};
constexpr size_t kBase = 16 + 8;  // BKHD chunk, HIRC header

static void Put3rd(std::vector<uint8_t>& b, size_t at)
{
    memcpy(b.data() + kBase + at, &k3rd, 4);
}

static void Run()
{
    Check(kNumSwimSoundTargets == 4 && kSwimSoundTargets[0].id == 0x3C09A90E && kSwimSoundTargets[3].child3rd == 0x05395805,
          "SwimSoundPositionFix: 4 containers listed (char_fol_swim's Perspective switch containers)");
    const SwimSoundTarget* const t = kSwimSoundTargets;
    WorldSoundBankResult r{};

    // the game's layout: all four as shipped (one with an effect slot), plus an unlisted container of the same shape
    Builder g;
    size_t at[4];
    at[0] = g.Container(6, t[0].id, t[0].parent, k1st, t[0].child1st, t[0].child3rd);
    at[1] = g.Container(6, t[1].id, t[1].parent, k1st, t[1].child1st, t[1].child3rd, 0, false, 0, 1);
    const size_t unlistedAt = g.Container(6, 0x12345678, t[0].parent, k1st, t[0].child1st, t[0].child3rd);
    at[2] = g.Container(6, t[2].id, t[2].parent, k1st, t[2].child1st, t[2].child3rd);
    at[3] = g.Container(6, t[3].id, t[3].parent, k1st, t[3].child1st, t[3].child3rd);
    (void)unlistedAt;
    std::vector<uint8_t> b = g.Bank(150);
    const std::vector<uint8_t> orig = b;
    SwimSoundScanBank(b.data(), b.size(), &r, nullptr);
    Check(r.toPatch == 4 && r.mismatch == 0 && r.already == 0 && b == orig,
          "SwimSoundPositionFix: a read-only scan finds the 4 containers to change and writes nothing");
    SwimSoundScanBank(b.data(), b.size(), &r, b.data());
    std::vector<uint8_t> want = orig;
    for (size_t a : at) Put3rd(want, a);
    Check(r.patched == 4 && b == want,
          "SwimSoundPositionFix: exactly the 4 default values change (FirstPerson -> ThirdPerson); the unlisted container of the "
          "same shape and every other byte stay");
    SwimSoundScanBank(b.data(), b.size(), &r, b.data());
    Check(r.patched == 0 && r.already == 4 && r.mismatch == 0 && b == want,
          "SwimSoundPositionFix: a second pass finds all 4 already ThirdPerson and changes nothing");
    std::vector<uint8_t> other = g.Bank(149);
    const std::vector<uint8_t> otherOrig = other;
    SwimSoundScanBank(other.data(), other.size(), &r, other.data());
    Check(r.otherVersion && r.patched == 0 && other == otherOrig, "SwimSoundPositionFix: another bank version is left unchanged");
    bool cutOk = true;
    for (size_t cut = 0; cut < orig.size(); cut += 3) {  // truncated banks (heap copies of exact size): only listed defaults change
        std::vector<uint8_t> c(orig.begin(), orig.begin() + static_cast<std::ptrdiff_t>(cut));
        SwimSoundScanBank(c.data(), c.size(), &r, c.data());
        for (size_t k = 0; k < c.size(); ++k) {
            bool inDefault = false;
            for (size_t a : at) inDefault = inDefault || (k >= kBase + a && k < kBase + a + 4);
            if (c[k] != orig[k] && !inDefault) cutOk = false;
        }
    }
    Check(cutOk, "SwimSoundPositionFix: truncated banks: no byte outside the listed containers' default values changes");

    // refusals: each fails closed for its container only, the valid one in the same bank is still changed
    Builder f;
    const size_t okAt = f.Container(6, t[0].id, t[0].parent, k1st, t[0].child1st, t[0].child3rd);
    f.Container(6, t[1].id, 0x11111111, k1st, t[1].child1st, t[1].child3rd);                              // another parent
    f.Container(6, t[2].id, t[2].parent, k1st, t[2].child1st, t[2].child3rd, 0, true);                    // the run twice
    f.Container(6, t[3].id, t[3].parent, k1st, t[3].child1st, t[3].child3rd, t[0].child3rd);              // ThirdPerson -> wrong child
    std::vector<uint8_t> fb = f.Bank(150);
    const std::vector<uint8_t> fbOrig = fb;
    SwimSoundScanBank(fb.data(), fb.size(), &r, fb.data());
    std::vector<uint8_t> fbWant = fbOrig;
    Put3rd(fbWant, okAt);
    Check(r.patched == 1 && r.mismatch == 3 && r.mismatchMask == 0xE && fb == fbWant,
          "SwimSoundPositionFix: another parent, the default run twice and ThirdPerson leading to another child each leave "
          "their container unchanged; the valid one is changed");
    Builder f2;
    f2.Container(5, t[0].id, t[0].parent, k1st, t[0].child1st, t[0].child3rd);                    // another object type
    f2.Container(6, t[1].id, t[1].parent, k1st, t[1].child1st, 0x0DA3F8F8);                       // another 3D child
    f2.Container(6, t[2].id, t[2].parent, k1st, t[2].child1st, t[2].child3rd, 0, false, 1);       // a byte more at the end
    f2.Container(6, t[3].id, t[3].parent, 0x11223344, t[3].child1st, t[3].child3rd);              // another default value
    std::vector<uint8_t> f2b = f2.Bank(150);
    const std::vector<uint8_t> f2Orig = f2b;
    SwimSoundScanBank(f2b.data(), f2b.size(), &r, f2b.data());
    Check(r.patched == 0 && r.mismatch == 4 && r.mismatchMask == 0xF && f2b == f2Orig,
          "SwimSoundPositionFix: another object type, another child, a longer object and another default value: nothing changes");

    // other layouts the parser must accept: metadata entries, children 1st-before-3rd, the switch list 3rd-before-1st, and an
    // already-ThirdPerson container next to ones to change
    Builder v;
    const size_t vAt0 = v.Container(6, t[0].id, t[0].parent, k1st, t[0].child1st, t[0].child3rd, 0, false, 0, 0, 2);
    const size_t vAt1 = v.Container(6, t[1].id, t[1].parent, k1st, t[1].child1st, t[1].child3rd, 0, false, 0, 0, 0, true);
    v.Container(6, t[2].id, t[2].parent, k3rd, t[2].child1st, t[2].child3rd);
    const size_t vAt3 = v.Container(6, t[3].id, t[3].parent, k1st, t[3].child1st, t[3].child3rd, 0, false, 0, 1, 1, true, true);
    std::vector<uint8_t> vb = v.Bank(150);
    std::vector<uint8_t> vWant = vb;
    Put3rd(vWant, vAt0);
    Put3rd(vWant, vAt1);
    Put3rd(vWant, vAt3);
    SwimSoundScanBank(vb.data(), vb.size(), &r, vb.data());
    Check(r.patched == 3 && r.already == 1 && r.mismatch == 0 && r.alreadyMask == 0x4 && vb == vWant,
          "SwimSoundPositionFix: metadata entries, children and switch list in the other order, an effect slot: changed; an "
          "already-ThirdPerson container in the same bank: left");

    // every shorter body of a listed container (the object size shrunk inside a consistent chunk): refused, no byte changes
    {
        Builder one;
        one.Container(6, t[0].id, t[0].parent, k1st, t[0].child1st, t[0].child3rd);
        const std::vector<uint8_t> full = one.hirc;  // count, type, size, id, body
        const size_t bodyLen = full.size() - 4 - 9;
        bool shortOk = true;
        for (size_t nb = 0; nb <= bodyLen; ++nb) {
            Builder c;
            c.U8(6);
            c.U32(static_cast<uint32_t>(4 + nb));
            c.U32(t[0].id);
            c.hirc.insert(c.hirc.end(), full.begin() + 13, full.begin() + 13 + static_cast<std::ptrdiff_t>(nb));
            c.nobj = 1;
            std::vector<uint8_t> cb = c.Bank(150);
            const std::vector<uint8_t> cOrig = cb;
            SwimSoundScanBank(cb.data(), cb.size(), &r, cb.data());
            const bool whole = nb == bodyLen;
            if (whole ? !(r.patched == 1 && cb != cOrig) : !(r.patched == 0 && r.mismatch == 1 && cb == cOrig)) shortOk = false;
        }
        Check(shortOk, "SwimSoundPositionFix: a listed container cut to any shorter body (0 .. full - 1 bytes) is refused and "
                       "nothing changes; the full body is changed");
    }

    // through WorldSoundPositionFix's hook (installed by its block above), the swim key alone
    uint8_t* const* fns = nullptr;
    int n = 0;
    if (!WorldSoundPositionInfo(&fns, &n)) {
        Check(false, "SwimSoundPositionFix: the bank-loader hooks are installed (WorldSoundPositionFix block)");
        return;
    }
    SetSwimSoundPositionFix(true);
    Check(SwimSoundPositionOn(), "SwimSoundPositionFix: switched on once the bank-loader hooks are installed");
    static int fakeCalls;
    fakeCalls = 0;
    LoadFn_t fake = [](uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) -> uint64_t {
        ++fakeCalls;
        return 1;
    };
    std::vector<uint8_t> h = orig;
    WorldSoundPositionTestCall(2, h.data(), static_cast<uint32_t>(h.size()), fake);
    Check(fakeCalls == 1 && h == want, "SwimSoundPositionFix: the bank-loader hook changes a writable bank, then loads it");
    uint8_t* const ro = static_cast<uint8_t*>(VirtualAlloc(nullptr, orig.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (ro) {
        DWORD oldp = 0;
        memcpy(ro, orig.data(), orig.size());
        VirtualProtect(ro, orig.size(), PAGE_READONLY, &oldp);
        WorldSoundPositionTestCall(5, ro, static_cast<uint32_t>(orig.size()), fake);
        Check(fakeCalls == 2 && memcmp(ro, orig.data(), orig.size()) == 0,
              "SwimSoundPositionFix: a read-only bank is loaded unchanged (no write, no fault)");
        VirtualFree(ro, 0, MEM_RELEASE);
    }
    // the hook with WorldSoundPositionFix off and the swim key on (a possible player ini): the swim scan still runs
    h = orig;
    WorldSoundPositionTestCall(3, h.data(), static_cast<uint32_t>(h.size()), fake, false);
    Check(fakeCalls == 3 && h == want, "SwimSoundPositionFix: with WorldSoundPositionFix off the hook still changes the swim bank");
    SetSwimSoundPositionFix(false);
    h = orig;
    WorldSoundPositionTestCall(4, h.data(), static_cast<uint32_t>(h.size()), fake, false);
    Check(fakeCalls == 4 && h == orig, "SwimSoundPositionFix: both keys off: a bank passes through unchanged");
    h = orig;
    WorldSoundPositionTestCall(0, h.data(), static_cast<uint32_t>(h.size()), fake);
    Check(!SwimSoundPositionOn() && fakeCalls == 5 && h == orig, "SwimSoundPositionFix: off: a bank passes through unchanged");
}

}  // namespace swimsound
