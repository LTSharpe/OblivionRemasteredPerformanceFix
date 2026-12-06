// GateParentStateFix self-test (worker s113fix 2026-12-05, S-113), included by selftest.cpp: the discovery on the mapped exe
// (SetDisabled, the engine's enable-parent sync and the functions it calls, the HUD map-marker loop's test, the HUD update and
// its one vtable slot), fail closed on a changed byte, the install (SetDisabled's entry, the loop's test, the slot), the
// loop stub's bytes, then the hooks on fake references with a fake GetExtraData, Disable and HUD update: SetDisabled's
// replacement gives the game's flags and MarkChanged call for every input (fix on and off); a gate chain with an enabled
// member under a disabled parent (also via the opposite flag) has its marker held back and the topmost member disabled
// with Disable (which passes it down); consistent chains, a disabled-under-enabled member, other marker types and the fix
// off are left alone; off the OblivionThread nothing is disabled; a break written outside SetDisabled is found on the next
// frame when it enables the marker (cached chain, rev-s113fix S3-2) and within the one-second full pass otherwise, one
// through SetDisabled on the next frame; a reference re-enabled after 3 corrections within 60 s is left to the game with its
// marker held back (S2-1); the loop stub's unwind info walks back to its caller from every prolog state and the call (S4-1).
#pragma once
namespace gateparent {

struct FakeRef {
    void* vtable;
    uint8_t pad0[4];
    uint32_t flags;      // +0x0C
    uint32_t formId;     // +0x10
    uint8_t pad1[0x3C];
    FakeRef* base;       // +0x50
    uint8_t pad2[0x30];
    uint8_t extra[0x10]; // +0x88 (the list the fakes look up by address)
};
static_assert(offsetof(FakeRef, flags) == 0x0C && offsetof(FakeRef, formId) == 0x10 && offsetof(FakeRef, base) == 0x50 &&
              offsetof(FakeRef, extra) == 0x88);

struct ParentExtra {
    uint8_t pad[0x18];
    FakeRef* parent;  // +0x18
    uint8_t flags;    // +0x20 (bit 0 opposite)
    uint8_t pad2[7];
};
struct Node {
    FakeRef* item;
    Node* next;
};
struct ChildrenExtra {
    uint8_t pad[0x18];
    Node head;  // +0x18
};

constexpr int kRefs = 8;
static FakeRef g_refs[kRefs];
static ParentExtra g_parent[kRefs];
static ChildrenExtra g_children[kRefs];
static Node g_more[kRefs];
static bool g_hasParent[kRefs], g_hasChildren[kRefs];
static int g_marks = 0, g_disables = 0;
static uint32_t g_lastMark = 0;
static void* g_vtable[0x20];
static uint64_t g_clock = 100000;
static uint64_t Clock() { return g_clock; }

static int Index(const FakeRef* r) { return static_cast<int>(r - g_refs); }
static void FakeMark(void*, uint32_t what)
{
    ++g_marks;
    g_lastMark = what;
}
static uint8_t* FakeGetExtra(void* list, uint8_t type)
{
    auto* const ref = reinterpret_cast<FakeRef*>(static_cast<uint8_t*>(list) - 0x88);
    const int i = Index(ref);
    if (i < 0 || i >= kRefs) return nullptr;
    if (type == 0x3F) return g_hasParent[i] ? reinterpret_cast<uint8_t*>(&g_parent[i]) : nullptr;
    if (type == 0x40) return g_hasChildren[i] ? reinterpret_cast<uint8_t*>(&g_children[i]) : nullptr;
    return nullptr;
}
// The game's Disable as far as the fix relies on it: nothing when already disabled; SetDisabled; then every child gets
// Disable (Enable for an opposite child: these tests have none below a corrected member).
static void FakeDisable(void* p)
{
    auto* const ref = static_cast<FakeRef*>(p);
    if (ref->flags & 0x800) return;
    ++g_disables;
    opf::GateParentStateTestSetDisabled(ref, 1);
    const int i = Index(ref);
    if (!g_hasChildren[i]) return;
    for (Node* n = &g_children[i].head; n && n->item; n = n->next) FakeDisable(n->item);
}

// HUD update: the marker loop over these entries {marker data, reference}
struct Entry {
    const uint8_t* data;
    FakeRef* ref;
};
static Entry g_entries[4];
static int g_entryCount = 0;
static bool g_skipped[4];
static void FakeHud(void*)
{
    for (int i = 0; i < g_entryCount; ++i) g_skipped[i] = opf::GateParentStateTestMarker(g_entries[i].ref, g_entries[i].data);
}

static uint8_t g_gateData[0x20], g_cityData[0x20];

static void Reset()
{
    memset(g_refs, 0, sizeof g_refs);
    memset(g_parent, 0, sizeof g_parent);
    memset(g_children, 0, sizeof g_children);
    memset(g_more, 0, sizeof g_more);
    memset(g_hasParent, 0, sizeof g_hasParent);
    memset(g_hasChildren, 0, sizeof g_hasChildren);
    for (int i = 0; i < kRefs; ++i) {
        g_refs[i].vtable = g_vtable;
        g_refs[i].formId = 0x00100000u + i;
    }
    g_marks = g_disables = 0;
    g_entryCount = 0;
    memset(g_skipped, 0, sizeof g_skipped);
}
static void Link(int child, int parent, bool opposite = false)
{
    g_hasParent[child] = true;
    g_parent[child].parent = &g_refs[parent];
    g_parent[child].flags = opposite ? 1 : 0;
    g_hasChildren[parent] = true;
    if (!g_children[parent].head.item) g_children[parent].head.item = &g_refs[child];
    else {
        g_more[child].item = &g_refs[child];
        g_children[parent].head.next = &g_more[child];
    }
}
// root 0 -> gate 1 -> marker 2 (type `type`), flags as given (true = disabled)
static void Chain(bool root, bool gate, bool marker, uint16_t type = 11, bool opposite = false)
{
    Reset();
    Link(1, 0, opposite);
    Link(2, 1);
    g_refs[0].flags = root ? 0x800 : 0;
    g_refs[1].flags = gate ? 0x800 : 0;
    g_refs[2].flags = marker ? 0x800 : 0;
    g_entries[0] = {type == 11 ? g_gateData : g_cityData, &g_refs[2]};
    g_entryCount = 1;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    g_vtable[0x80 / 8] = reinterpret_cast<void*>(&FakeMark);
    const uint16_t gateType = 11, cityType = 3;
    memcpy(g_gateData + 0x1A, &gateType, 2);
    memcpy(g_cityData + 0x1A, &cityType, 2);

    GateParentStateInfo d{};
    const bool found = GateParentStateDiscover(game, &d);
    Check(found && d.syncMatches == 1 && d.setterMatches == 1 && d.loopMatches == 1 && d.slotMatches == 1,
          "GateParentStateFix: SetDisabled, the enable-parent sync, the HUD map-marker loop and the HUD update's vtable slot found once");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(found && d.setDisabled - game.base == 0x6612310 && d.sync - game.base == 0x658D8B0 && d.getExtra - game.base == 0x6617370 &&
                  d.disable - game.base == 0x657C050 && d.enable - game.base == 0x657C3C0 && d.loopTest - game.base == 0x66FC5C8 &&
                  d.hud - game.base == 0x66FC120 && reinterpret_cast<uint8_t*>(d.hudSlot) - game.base == 0x86380D8,
              "GateParentStateFix: SetDisabled exe+0x6612310, sync exe+0x658D8B0, GetExtraData exe+0x6617370, Disable exe+0x657C050, "
              "Enable exe+0x657C3C0, loop test exe+0x66FC5C8, HUD update exe+0x66FC120, slot exe+0x86380D8 (build 19115871)");
    if (!found) return;

    // ---- the loop stub's bytes ----
    {
        uint8_t buf[256] = {};
        const void* hook = reinterpret_cast<void*>(0x1122334455667788ull);
        const size_t n = GateParentStateTestLoopStub(buf, hook);
        int32_t disp = 0;
        memcpy(&disp, buf + 55, 4);
        const uint8_t tail[] = {0x49, 0x8B, 0x4E, 0x08, 0xA8, 0x01, 0xC3};
        Check(n == 120 && buf[53] == 0xFF && buf[54] == 0x15 && 59 + disp == 112 && memcmp(buf + 112, &hook, 8) == 0 &&
                  memcmp(buf + 105, tail, sizeof tail) == 0,
              "GateParentStateFix: the loop stub calls the hook through its pointer and ends with mov rcx,[r14+8]; test al,1; ret");
    }

    // ---- fail closed: one byte of the sync changed (add rcx,88h -> 89h) ----
    uint8_t setBefore[5], loopBefore[12];
    memcpy(setBefore, d.setDisabled, 5);
    memcpy(loopBefore, d.loopTest, 12);
    void* const slotBefore = *d.hudSlot;
    {
        uint8_t* const b = d.sync + 0x16;
        const uint8_t orig[1] = {b[0]}, changed[1] = {static_cast<uint8_t>(b[0] + 1)};
        const bool setUp = orig[0] == 0x88 && WriteCode(b, changed);
        Check(setUp, "GateParentStateFix: test set-up, one byte of the sync changed");
        if (setUp) {
            GateParentStateInfo x{};
            const bool f2 = GateParentStateDiscover(game, &x);
            const bool refused = !InstallGateParentStateFix(true);
            WriteCode(b, orig);
            Check(!f2 && refused && memcmp(d.setDisabled, setBefore, 5) == 0 && memcmp(d.loopTest, loopBefore, 12) == 0 &&
                      *d.hudSlot == slotBefore && !GateParentStateState(nullptr, nullptr, nullptr) &&
                      LogContains("[gateparent] code not found: GateParentStateFix not installed"),
                  "GateParentStateFix: a changed byte: not installed, nothing written, one log line");
        }
    }
    Check(!InstallGateParentStateFix(false) && LogContains("[gateparent] only installed while the game starts"),
          "GateParentStateFix: not installed once game code runs");

    // ---- install ----
    if (!Installed(InstallGateParentStateFix(true), "GateParentStateFix (installs on the mapped exe)")) return;
    GateParentStateInfo st{};
    Check(GateParentStateState(&st, nullptr, nullptr) && d.setDisabled[0] == 0xE9 && d.loopTest[0] == 0xE8 && d.loopTest[5] == 0x0F &&
              d.loopTest[6] == 0x1F && d.loopTest[7] == 0x80 && *d.hudSlot != slotBefore && st.stubs &&
              RipTarget(d.setDisabled, 1, 5) == st.stubs && RipTarget(d.loopTest, 1, 5) == st.stubs + 16,
          "GateParentStateFix: SetDisabled's entry jumps to its stub, the loop's 12-byte test is call stub + 7-byte nop, the slot is ours");
    Check(InstallGateParentStateFix(true), "GateParentStateFix: a second install finds it in place");
    {  // the loop stub's unwind info: a virtual unwind from each prolog state and from the hook call's return lands on the
       // caller (the HUD update) with rsp past the return address and the pushed registers restored
        DWORD64 base = 0;
        uint8_t* const stub = st.stubs + 16;
        const RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(stub + 59), &base, nullptr);
        bool ok = st.unwind && rf && base == reinterpret_cast<DWORD64>(st.stubs) && rf->BeginAddress == 16 && rf->EndAddress == 128;
        static const int kPcs[] = {0, 1, 3, 5, 7, 9, 16, 59};
        static const DWORD64 kPushed[5] = {0x0202, 0x0808, 0x0909, 0x1010, 0x1111};  // rdx, r8, r9, r10, r11 in push order
        alignas(16) static uint64_t stack[64];
        const DWORD64 ret = reinterpret_cast<DWORD64>(d.loopTest + 5);
        for (int pc : kPcs) {
            if (!ok) break;
            const int pushes = pc >= 9 ? 5 : (pc + 1) / 2;
            const int alloc = pc >= 16 ? 0x80 / 8 : 0;
            for (auto& q : stack) q = 0x3333000000000000ull;
            for (int j = 0; j < pushes; ++j) stack[alloc + j] = kPushed[pushes - 1 - j];
            stack[alloc + pushes] = ret;
            CONTEXT c{};
            c.Rip = reinterpret_cast<DWORD64>(stub + pc);
            c.Rsp = reinterpret_cast<DWORD64>(stack);
            const PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
            void* hd = nullptr;
            DWORD64 est = 0;
            ok = f != nullptr;
            if (ok) RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &hd, &est, nullptr);
            ok = ok && c.Rip == ret && c.Rsp == reinterpret_cast<DWORD64>(&stack[alloc + pushes + 1]) &&
                 (pushes < 1 || c.Rdx == 0x0202) && (pushes < 2 || c.R8 == 0x0808) && (pushes < 5 || c.R11 == 0x1111);
        }
        Check(ok && LogContains("(loop stub unwind info registered)"),
              "GateParentStateFix: the loop stub's unwind info is registered and walks back to the HUD update from every prolog "
              "state and from the hook call");
    }

    GateParentStateTestSetup(reinterpret_cast<void*>(&FakeGetExtra), reinterpret_cast<void*>(&FakeDisable),
                             reinterpret_cast<void*>(&FakeHud), &Clock, 1);

    // ---- SetDisabled's replacement: the game's flags and MarkChanged call for every input, fix on and off ----
    {
        bool ok = true;
        const uint32_t flags[] = {0, 0x800, 0xFFFFFFFFu, 0x1234, 0x40000800u, 0x8, 0x7FF, 0xFFFFF7FFu};
        const uint8_t dls[] = {0, 1, 2, 0x80, 0xFF};
        for (int on = 0; on < 2; ++on) {
            SetGateParentStateFix(on != 0);
            for (uint32_t f : flags)
                for (uint8_t dl : dls) {
                    Reset();
                    Link(1, 0);
                    g_refs[0].flags = 0x800;
                    g_refs[1].flags = f;
                    GateParentStateTestSetDisabled(&g_refs[1], dl);
                    const uint32_t want = dl ? (f | 0x800) : (f & ~0x800u);
                    ok = ok && g_refs[1].flags == want && g_marks == 1 && g_lastMark == 0x40000001 && g_refs[0].flags == 0x800;
                }
        }
        Check(ok, "GateParentStateFix: SetDisabled's replacement sets or clears 0x800 and calls MarkChanged(0x40000001) as the game, on and off");
    }
    SetGateParentStateFix(true);

    // ---- a broken chain: gate enabled under its disabled root ----
    {
        GateParentStateTestSetup(reinterpret_cast<void*>(&FakeGetExtra), reinterpret_cast<void*>(&FakeDisable),
                                 reinterpret_cast<void*>(&FakeHud), &Clock, 1);
        Chain(true, false, false);
        GateParentStateTestSetDisabled(&g_refs[1], 0);  // the enabling call (noted: under a disabled parent)
        g_marks = 0;
        GateParentStateTestHud(nullptr);
        uint64_t corrected = 0, held = 0;
        GateParentStateState(nullptr, &corrected, &held);
        Check(g_skipped[0] && g_disables == 2 && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800) && corrected == 1 && held == 1 &&
                  LogContains("[gateparent] corrected: 00100001 (base 00000000) was enabled under its disabled enable parent 00100000") &&
                  LogContains("Its last state change: enabled"),
              "GateParentStateFix: a gate enabled under its disabled root: marker held back, the gate disabled with Disable (passed "
              "down to the marker), one log line naming its last enabling call");
        g_clock += 16;
        g_disables = 0;
        GateParentStateTestHud(nullptr);
        Check(g_skipped[0] && g_disables == 0, "GateParentStateFix: the next pass sees a consistent, disabled chain (the game's own skip)");
    }
    // the marker enabled under a disabled gate (Anvil case), opposite flag, mid-chain
    {
        Chain(true, true, false);
        g_clock += 2000;
        GateParentStateTestHud(nullptr);
        Check(g_skipped[0] && g_disables == 1 && (g_refs[2].flags & 0x800) && (g_refs[0].flags & 0x800),
              "GateParentStateFix: a marker enabled under its disabled gate: held back and disabled");
        Chain(false, false, false, 11, true);  // root enabled, gate opposite: the gate should be disabled
        g_clock += 2000;
        GateParentStateTestHud(nullptr);
        Check(g_skipped[0] && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800) && !(g_refs[0].flags & 0x800),
              "GateParentStateFix: an opposite-linked gate enabled under its enabled parent: disabled");
        // the gate enabled in the world under its disabled root while its marker stayed disabled (written outside Enable)
        uint64_t heldBefore = 0, heldAfter = 0;
        GateParentStateState(nullptr, nullptr, &heldBefore);
        Chain(true, false, true);
        g_clock += 2000;
        g_disables = 0;
        GateParentStateTestHud(nullptr);
        GateParentStateState(nullptr, nullptr, &heldAfter);
        Check(g_skipped[0] && g_disables == 1 && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800) && heldAfter == heldBefore,
              "GateParentStateFix: a gate enabled under its disabled root with its marker disabled: the marker skipped as by the "
              "game, the gate disabled (not counted as held back)");
    }
    // left alone: consistent open chain, a disabled member under an enabled parent, another marker type, fix off
    {
        Chain(false, false, false);
        g_clock += 2000;
        GateParentStateTestHud(nullptr);
        const bool open = !g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0 && g_refs[2].flags == 0;
        Chain(false, true, true);
        g_clock += 2000;
        GateParentStateTestHud(nullptr);
        const bool reverse = g_skipped[0] && g_disables == 0 && (g_refs[1].flags & 0x800) && !(g_refs[0].flags & 0x800);
        Chain(true, false, false, 3);
        g_clock += 2000;
        GateParentStateTestHud(nullptr);
        const bool other = !g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0;
        SetGateParentStateFix(false);
        Chain(true, false, false);
        g_clock += 2000;
        GateParentStateTestSetDisabled(&g_refs[1], 0);
        GateParentStateTestHud(nullptr);
        const bool off = !g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0 && g_refs[2].flags == 0;
        SetGateParentStateFix(true);
        Check(open && reverse && other && off,
              "GateParentStateFix: an opened chain, a member disabled under an enabled parent, another marker type and the fix off: "
              "the game's behaviour");
    }
    // off the OblivionThread: held back, not disabled
    {
        GateParentStateTestSetup(reinterpret_cast<void*>(&FakeGetExtra), reinterpret_cast<void*>(&FakeDisable),
                                 reinterpret_cast<void*>(&FakeHud), &Clock, 2);
        Chain(true, false, false);
        GateParentStateTestHud(nullptr);
        Check(g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0 && LogContains("[gateparent] the HUD update ran off the OblivionThread"),
              "GateParentStateFix: off the OblivionThread the marker is held back and nothing is disabled");
        GateParentStateTestSetup(reinterpret_cast<void*>(&FakeGetExtra), reinterpret_cast<void*>(&FakeDisable),
                                 reinterpret_cast<void*>(&FakeHud), &Clock, 1);
    }
    // the full pass and the cached chains (S3-2)
    auto fresh = [] {
        GateParentStateTestSetup(reinterpret_cast<void*>(&FakeGetExtra), reinterpret_cast<void*>(&FakeDisable),
                                 reinterpret_cast<void*>(&FakeHud), &Clock, 1);
    };
    {
        // a gate written enabled outside SetDisabled while its marker stays disabled: found by the one-second full pass
        fresh();
        Chain(true, true, true);
        GateParentStateTestHud(nullptr);  // full pass (first after set-up): consistent
        g_clock += 16;
        GateParentStateTestHud(nullptr);  // not dirty, under 1 s: no full pass
        g_refs[1].flags = 0;              // written outside SetDisabled
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        const bool notYet = g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0;
        g_clock += 1000;
        GateParentStateTestHud(nullptr);
        const bool second = g_skipped[0] && g_disables == 1 && (g_refs[1].flags & 0x800);
        // gate and marker written enabled outside SetDisabled: the enabled marker's cached chain finds it on the next frame
        fresh();
        Chain(true, true, true);
        GateParentStateTestHud(nullptr);  // full pass: the chain cached
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        g_refs[1].flags = 0;
        g_refs[2].flags = 0;
        g_clock += 16;
        GateParentStateTestHud(nullptr);  // not a full pass
        uint64_t held = 0;
        GateParentStateState(nullptr, nullptr, &held);
        const bool atOnce = g_skipped[0] && g_disables == 2 && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800) && held == 1;
        // a gate marker never walked (not cached) that is enabled over a broken chain: walked at once, not shown
        fresh();
        Chain(true, true, true);
        g_entryCount = 0;
        GateParentStateTestHud(nullptr);  // the full pass sees no entries
        g_entries[0] = {g_gateData, &g_refs[2]};
        g_entryCount = 1;
        g_refs[1].flags = 0;
        g_refs[2].flags = 0;
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        const bool miss = g_skipped[0] && g_disables == 2 && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800);
        // an opened chain stays shown between full passes (cached, consistent)
        fresh();
        Chain(false, false, false);
        GateParentStateTestHud(nullptr);
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        const bool openShown = !g_skipped[0] && g_disables == 0;
        // through SetDisabled: dirty, the next frame is a full pass
        fresh();
        Chain(true, true, true);
        GateParentStateTestHud(nullptr);
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        GateParentStateTestSetDisabled(&g_refs[1], 0);
        GateParentStateTestSetDisabled(&g_refs[2], 0);
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        const bool nextFrame = g_skipped[0] && (g_refs[1].flags & 0x800) && (g_refs[2].flags & 0x800);
        Check(notYet && second, "GateParentStateFix: a gate written enabled outside SetDisabled (marker still disabled) is found "
                                "within a second");
        Check(atOnce && miss && openShown && nextFrame,
              "GateParentStateFix: an enabled gate marker over a broken chain is held back on the next frame (cached chain, or "
              "walked when not cached), a break through SetDisabled on the next frame; an opened chain stays shown");
    }
    // the budget (S2-1): 3 corrections of one reference within 60 s, then it is left to the game with its marker held back
    {
        fresh();
        Chain(true, true, true);
        GateParentStateTestHud(nullptr);
        int corrected = 0;
        for (int k = 0; k < 3; ++k) {
            g_clock += 10000;
            g_disables = 0;
            GateParentStateTestSetDisabled(&g_refs[1], 0);
            GateParentStateTestSetDisabled(&g_refs[2], 0);
            GateParentStateTestHud(nullptr);
            corrected += g_skipped[0] && g_disables == 2 && (g_refs[1].flags & 0x800) ? 1 : 0;
        }
        g_clock += 10000;  // the 4th within 60 s of the first
        g_disables = 0;
        GateParentStateTestSetDisabled(&g_refs[1], 0);
        GateParentStateTestSetDisabled(&g_refs[2], 0);
        GateParentStateTestHud(nullptr);
        const bool left = g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0 && g_refs[2].flags == 0 &&
                          GateParentStateGivenUp() == 1 && LogContains("left to the game for the rest of the session");
        g_clock += 16;
        GateParentStateTestHud(nullptr);
        const bool between = g_skipped[0] && g_disables == 0;
        g_clock += 2000;
        GateParentStateTestHud(nullptr);  // full pass
        const bool stays = between && g_skipped[0] && g_disables == 0 && g_refs[1].flags == 0 && GateParentStateGivenUp() == 1;
        // corrections more than 60 s apart never spend the budget
        fresh();
        Chain(true, true, true);
        GateParentStateTestHud(nullptr);
        int spaced = 0;
        for (int k = 0; k < 5; ++k) {
            g_clock += 61000;
            g_disables = 0;
            GateParentStateTestSetDisabled(&g_refs[1], 0);
            GateParentStateTestSetDisabled(&g_refs[2], 0);
            GateParentStateTestHud(nullptr);
            spaced += g_disables == 2 ? 1 : 0;
        }
        Check(corrected == 3 && left && stays && spaced == 5 && GateParentStateGivenUp() == 0,
              "GateParentStateFix: a reference corrected 3 times within 60 s is left to the game on the 4th (one log line, marker "
              "held back, no more Disable); corrections more than 60 s apart are all made");
    }
    SetGateParentStateFix(false);
    GateParentStateTestSetup(nullptr, nullptr, nullptr, nullptr, 0);
}

}  // namespace gateparent
