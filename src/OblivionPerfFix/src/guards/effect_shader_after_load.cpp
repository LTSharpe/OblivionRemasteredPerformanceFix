// EffectShaderAfterLoadFix: a script's magic shader that had already played out comes back after a load and never ends
// (game bug, S-111: the Mages Guild portal's blue lightning stuck on the player after loading a save).
//
// How the old engine and the Unreal side share a magic shader (build 19115871; our own analysis, findings s111fix):
//  - `PlayMagicShaderVisuals` (pms, command 0x1123) with no duration makes a MagicShaderHitEffect whose duration is FLT_MAX:
//    the old engine never ends it (scripts such as ArcaneUniversityTeleportSCRIPT play `pms effectShockShield` on the
//    player at every portal ride and never stop it). In 2006 that was harmless: the shader's own alpha timeline (fill and
//    edge fade-in, full, fade-out) fades to its persistent level, 0 for a flash, so it was drawn invisible for ever.
//  - The remaster draws it on the Unreal side. The effect's init (exe+0x68AB9F0) sends "Trigger_Magic_Shader_Hit_Effect"
//    (exe+0x68AC0D0) and the effect's update (exe+0x68AC260) ends the Unreal look of a NON-PERSISTENT shader (fill and edge
//    persistent/full alpha <= 0.2) by sending "Remove_Magic_Shader_Hit_Effect" once and setting a byte (+0x98, "remove
//    sent"), but only while the shader's timeline is still running (elapsed +0x70 inside fade-in + full + fade-out of both
//    fill and edge). In play that is the first update after the start: a flash; the old-engine record lives on unseen.
//  - Effects without an owning active effect are saved with their elapsed time (+0x70), not with the "remove sent" byte.
//    At a load the init sends the Trigger again; the restored elapsed time is already past the timeline, so the remove
//    can never be sent: the look runs for ever, and every later save carries the record again.
//
// The fix: the init's one Trigger call (exe+0x68ABD25) goes to a hook. For an effect with no owning active effect that the
// game saves (the save filter's byte +0x58 is 0: a load restores only such records; the process's enchant-shader records
// that reach the same init live have it set), whose shader the update treats as non-persistent (the game's own test and constants), whose fill and edge timelines both last
// at least 0.1 s (so in play the remove came at the first update) and whose elapsed time is past either of them (so the
// update can never remove it), the Unreal look is not started and "remove sent" is set: the state the same record has in
// play after its flash (no look, nothing pending, the record kept as the game keeps it). Every other effect gets the
// game's call unchanged; a running shader (inside its timeline) starts and ends as in play. Off (live): the game's call.
//
// ActiveEffectShaderAfterLoadFix (GitHub #105; found and fixed by luisAzcuaga, pull request #106, the measurements of this part are
// theirs; default 0 in the ini until a release): the same for a shader that belongs to an active magic effect (a worn
// enchantment's, a running spell's). Such a record has an owner (+0x40) and is saved with it, elapsed time included; the
// "remove sent" byte is not. In play the Trigger and the update's remove go out in the same frame (trace: a ring of Fire
// Shield put on: Trigger, remove 0 ms later): a flash. At a load the init sends the Trigger again (the owner's flag 0x10
// is clear), the restored elapsed time (14.7 s in the trace) is past the 1.35 s timeline, and the update never sends the
// remove: the Fire Shield look stays on the body, the first-person arms and the weapon until the ring is taken off and
// put on again (a spell's: until the spell ends). With this key the hook treats such a record as the ownerless ones
// above: the update's non-persistent test, both timelines at least 0.1 s, elapsed past either of them: the look is not
// started and "remove sent" is set, the state the record has in play after its flash. A record saved while its flash was
// still playing starts and ends as in play; a persistent shader always gets the game's call; records the game does not
// save (+0x58 set) are not touched by either key.
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// The init's tail (build 19115871 exe+0x68ABD06, in exe+0x68AB9F0): the geometry call, then the Trigger for an effect
// without an owner (or whose owner's effect flag 0x10 is clear):
//   48 8B 03 48 8B CB FF 50 48   mov rax,[rbx]; mov rcx,rbx; call [rax+48h]
//   48 8B 43 [owner]             mov rax,[rbx+40h]           the owning active effect
//   48 85 C0 74 0A 8B 40 24 C1 E8 04 A8 01 75 08
//   48 8B CB E8 [trigger]        mov rcx,rbx; call Trigger   <- redirected (the call at +0x1F)
//   B0 01                        mov al,1
constexpr const char* kInitTail =
    "48 8B 03 48 8B CB FF 50 48 48 8B 43 ?? 48 85 C0 74 0A 8B 40 24 C1 E8 04 A8 01 75 08 48 8B CB E8 ?? ?? ?? ?? B0 01";
constexpr size_t kInitOwner = 0xC, kInitCall = 0x1F;
// The Trigger (exe+0x68AC0D0): its first tests read the effect shader and the target.
//   40 57 48 83 EC 40 48 83 79 [efsh] 00 48 8B F9 0F 84 ..  48 8B 49 [target] 48 85 C9 0F 84 .. 48 8B 41 38 48 83 C1 38 FF 10 84 C0
constexpr const char* kTrigger =
    "40 57 48 83 EC 40 48 83 79 ?? 00 48 8B F9 0F 84 ?? ?? ?? ?? 48 8B 49 ?? 48 85 C9 0F 84 ?? ?? ?? ?? 48 8B 41 38 "
    "48 83 C1 38 FF 10 84 C0";
constexpr size_t kTrigEfsh = 9, kTrigTarget = 0x17;
// The update's remove gate (exe+0x68AC3AE), rbx = the effect's second base (+0x18 in the object):
//   48 39 73 [efsh]  0F 84 ..           cmp [rbx+50h],rsi; je
//   40 38 B3 [sent]  0F 85 ..           cmp [rbx+80h],sil; jne         remove already sent
//   48 8B 4B [target] 48 83 C1 38 48 8B 01 FF 10 84 C0 0F 84 ..         target paired
//   48 8B 43 [efsh]  F3 0F 10 53 [el]   rax = shader; xmm2 = elapsed (+58h)
//   F3 0F 10 2D [1e-5]  0F 28 CA  F3 0F 10 25 [0.2]
//   F3 0F 5C 48 44  F3 0F 10 40 4C  F3 0F 10 98 84 00 00 00  F3 0F 5C 48 48  0F 2F C1  41 0F 97 C0
//                                       fill: fadeOut > elapsed - fadeIn - full  -> r8b
//   0F 2F EB 77 ..  F3 0F 10 40 50  F3 0F 5E C3  0F 2F C4 77 ..  32 C9 EB ..
//                                       fill persistent: fullRatio < 1e-5 or persist/fullRatio > 0.2 -> cl
constexpr const char* kGate =
    "48 39 73 ?? 0F 84 ?? ?? ?? ?? 40 38 B3 ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? 48 8B 4B ?? 48 83 C1 38 48 8B 01 FF 10 84 C0 "
    "0F 84 ?? ?? ?? ?? 48 8B 43 ?? F3 0F 10 53 ?? F3 0F 10 2D ?? ?? ?? ?? 0F 28 CA F3 0F 10 25 ?? ?? ?? ?? "
    "F3 0F 5C 48 44 F3 0F 10 40 4C F3 0F 10 98 84 00 00 00 F3 0F 5C 48 48 0F 2F C1 41 0F 97 C0 0F 2F EB 77 ?? "
    "F3 0F 10 40 50 F3 0F 5E C3 0F 2F C4 77 ?? 32 C9 EB";
constexpr size_t kGateEfsh = 3, kGateSent = 0xD, kGateTarget = 0x1A, kGateEfsh2 = 0x2F, kGateEl = 0x34, kGateK1 = 0x35,
                 kGateK2 = 0x40, kGateJa1 = 0x69, kGateJa2 = 0x77;
// ... the edge half and the decision (the JA targets of the gate, exe+0x68AC438):
//   B1 01  F3 0F 5C 50 6C  F3 0F 10 40 74  F3 0F 10 88 88 00 00 00  F3 0F 5C 50 70  0F 2F C2  0F 97 C2   edge within -> dl
//   0F 2F E9 77 ..  F3 0F 10 40 78  F3 0F 5E C1  0F 2F C4 77 ..  32 C0 EB 02 B0 01                      edge persistent -> al
//   45 84 C0 0F 84 ..  84 C9 0F 85 ..  84 D2 0F 84 ..  84 C0 0F 85 ..   remove only if r8b && !cl && dl && !al
constexpr const char* kEdge =
    "B1 01 F3 0F 5C 50 6C F3 0F 10 40 74 F3 0F 10 88 88 00 00 00 F3 0F 5C 50 70 0F 2F C2 0F 97 C2 0F 2F E9 77 ?? "
    "F3 0F 10 40 78 F3 0F 5E C1 0F 2F C4 77 ?? 32 C0 EB 02 B0 01 45 84 C0 0F 84 ?? ?? ?? ?? 84 C9 0F 85 ?? ?? ?? ?? "
    "84 D2 0F 84 ?? ?? ?? ?? 84 C0 0F 85";
// The save filter (vtB slot 22, exe+0x68AB380; rcx = the second base): only these records go into a save, and a load
// restores their byte +0x58 (0) from it. The process's enchant-shader records (exe+0x6679863 / exe+0x6679934) set +0x58 = 1
// and may preset elapsed = 100 s before the same init, live: the fix acts only on records the filter lets into a save.
//   40 53 48 83 EC 20  48 83 79 [owner] 00 48 8B D9 75 ..  48 83 79 [target] 00 74 ..  48 83 79 [efsh] 00 74 ..
//   80 79 [unsaved] 00 75 ..            cmp byte [rcx+40h],0; jne -> not saved
//   E8 [default shader] 48 39 43 [efsh] 0F 95 C0
constexpr const char* kSaveFilter =
    "40 53 48 83 EC 20 48 83 79 ?? 00 48 8B D9 75 ?? 48 83 79 ?? 00 74 ?? 48 83 79 ?? 00 74 ?? 80 79 ?? 00 75 ?? "
    "E8 ?? ?? ?? ?? 48 39 43 ?? 0F 95 C0";
constexpr size_t kFiltOwner = 9, kFiltTarget = 0x13, kFiltEfsh = 0x1A, kFiltUnsaved = 0x20, kFiltEfsh2 = 0x2C;
// The shader's timeline fields (TESEffectShader, offsets in the gate's literal bytes): fill fade-in/full/fade-out/persistent,
// edge fade-in/full/fade-out/persistent, fill and edge full alpha ratio; the form id at +0x10.
constexpr uint32_t kFillIn = 0x44, kFillFull = 0x48, kFillOut = 0x4C, kFillPersist = 0x50, kEdgeIn = 0x6C, kEdgeFull = 0x70,
                   kEdgeOut = 0x74, kEdgePersist = 0x78, kFillRatio = 0x84, kEdgeRatio = 0x88, kFormId = 0x10;
constexpr uint32_t kSecondBase = 0x18;  // the update's base inside the object (the Trigger's offsets minus the gate's)
constexpr float kMinTimeline = 0.1f;    // both timelines at least this long: in play the remove came at the first update
constexpr int kLogLines = 16;           // lines per session (then the count only)

using TriggerFn = void (*)(uint8_t* effect);

struct State {
    uint8_t* site = nullptr;     // the init's Trigger call (E8)
    uint8_t* stub = nullptr;     // jmp [rip]; dq hook
    TriggerFn trigger = nullptr; // the game's Trigger
    uint32_t ownerOff = 0, efshOff = 0, targetOff = 0, elapsedOff = 0, sentOff = 0, unsavedOff = 0;
    float k1 = 1e-5f, k2 = 0.2f; // the update's constants (copied)
    bool installed = false;
} s;
std::atomic<bool> g_on{false}, g_enchantOn{false};
std::atomic<uint64_t> g_kept{0}, g_started{0}, g_keptEnchant{0};
std::atomic<int> g_lines{0}, g_enchantLines{0};
uint64_t g_loggedKept = 0, g_loggedKeptEnchant = 0;

bool Fail(const char* why)
{
    Log("[fxload] %s: EffectShaderAfterLoadFix not installed (nor ActiveEffectShaderAfterLoadFix, the same hook)", why);
    return false;
}

float F(const uint8_t* p, uint32_t off)
{
    float v;
    memcpy(&v, p + off, 4);
    return v;
}

}  // namespace

// The decision (pure; the self-test calls it on fake objects): true = the game's update can never end this effect's Unreal
// look although in play it was ended at the first update, so the Trigger is not sent. Only records the game saves (byte
// unsavedOff 0) qualify, so a live enchant-shader record (byte 1, elapsed maybe preset to 100 s) always gets the Trigger.
namespace {
bool PlayedOutFlash(const uint8_t* effect, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff, float k1, float k2);
}

bool EffectShaderAfterLoadKeepOff(const uint8_t* effect, uint32_t ownerOff, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff,
                                  uint32_t unsavedOff, float k1, float k2)
{
    const void* owner;
    memcpy(&owner, effect + ownerOff, 8);
    return !owner && !effect[unsavedOff] && PlayedOutFlash(effect, efshOff, elapsedOff, sentOff, k1, k2);
}

// ActiveEffectShaderAfterLoadFix's decision (pure): the same test for a saved record that has an owning active effect.
bool ActiveEffectShaderAfterLoadKeepOff(const uint8_t* effect, uint32_t ownerOff, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff,
                                        uint32_t unsavedOff, float k1, float k2)
{
    const void* owner;
    memcpy(&owner, effect + ownerOff, 8);
    return owner && !effect[unsavedOff] && PlayedOutFlash(effect, efshOff, elapsedOff, sentOff, k1, k2);
}

namespace {

bool PlayedOutFlash(const uint8_t* effect, uint32_t efshOff, uint32_t elapsedOff, uint32_t sentOff, float k1, float k2)
{
    const uint8_t* sh;
    memcpy(&sh, effect + efshOff, 8);
    if (!sh || effect[sentOff]) return false;
    // the update's persistence tests (the same operations and constants: unordered compares count as "not persistent")
    const float fr = F(sh, kFillRatio), er = F(sh, kEdgeRatio);
    const bool fillPersistent = k1 > fr || F(sh, kFillPersist) / fr > k2;
    const bool edgePersistent = k1 > er || F(sh, kEdgePersist) / er > k2;
    if (fillPersistent || edgePersistent) return false;
    // the update's "still inside the timeline" tests, at the effect's elapsed time and at the first update of play
    const float el = F(effect, elapsedOff);
    const bool fillWithin = F(sh, kFillOut) > el - F(sh, kFillIn) - F(sh, kFillFull);
    const bool edgeWithin = F(sh, kEdgeOut) > el - F(sh, kEdgeIn) - F(sh, kEdgeFull);
    const bool fillAtStart = F(sh, kFillOut) > kMinTimeline - F(sh, kFillIn) - F(sh, kFillFull);
    const bool edgeAtStart = F(sh, kEdgeOut) > kMinTimeline - F(sh, kEdgeIn) - F(sh, kEdgeFull);
    return fillAtStart && edgeAtStart && !(fillWithin && edgeWithin);
}

void TriggerHook(uint8_t* effect)
{
    const bool script = g_on.load(std::memory_order_relaxed) && effect &&
                        EffectShaderAfterLoadKeepOff(effect, s.ownerOff, s.efshOff, s.elapsedOff, s.sentOff, s.unsavedOff, s.k1, s.k2);
    const bool enchant = !script && g_enchantOn.load(std::memory_order_relaxed) && effect &&
                         ActiveEffectShaderAfterLoadKeepOff(effect, s.ownerOff, s.efshOff, s.elapsedOff, s.sentOff, s.unsavedOff, s.k1, s.k2);
    if (enchant) {
        effect[s.sentOff] = 1;  // as after the update's remove in play; the effect's end sends its remove as in play
        g_keptEnchant.fetch_add(1, std::memory_order_relaxed);
        if (g_enchantLines.fetch_add(1, std::memory_order_relaxed) < kLogLines) {
            const uint8_t* sh;
            const uint8_t* target;
            memcpy(&sh, effect + s.efshOff, 8);
            memcpy(&target, effect + s.targetOff, 8);
            uint32_t sid = 0, tid = 0;
            memcpy(&sid, sh + kFormId, 4);
            if (target) memcpy(&tid, target + kFormId, 4);
            Log("[fxload] active effect's shader %08X on %08X: %.1f s into a %.2f s flash, restarted by the game's init (a load): "
                "its look is not started again (its flash had played out)",
                sid, tid, F(effect, s.elapsedOff),
                std::max(F(sh, kFillIn) + F(sh, kFillFull) + F(sh, kFillOut), F(sh, kEdgeIn) + F(sh, kEdgeFull) + F(sh, kEdgeOut)));
        }
        return;
    }
    if (script) {
        effect[s.sentOff] = 1;  // as after the update's remove in play: none from the destructor; an end (sms) sends one, as in play
        g_kept.fetch_add(1, std::memory_order_relaxed);
        if (g_lines.fetch_add(1, std::memory_order_relaxed) < kLogLines) {
            const uint8_t* sh;
            const uint8_t* target;
            memcpy(&sh, effect + s.efshOff, 8);
            memcpy(&target, effect + s.targetOff, 8);
            uint32_t sid = 0, tid = 0;
            memcpy(&sid, sh + kFormId, 4);
            if (target) memcpy(&tid, target + kFormId, 4);
            Log("[fxload] effect shader %08X on %08X: %.1f s into a %.2f s flash, restarted by the game's init (a load): "
                "its look is not started again (its flash had played out)",
                sid, tid, F(effect, s.elapsedOff),
                std::max(F(sh, kFillIn) + F(sh, kFillFull) + F(sh, kFillOut), F(sh, kEdgeIn) + F(sh, kEdgeFull) + F(sh, kEdgeOut)));
        }
        return;
    }
    g_started.fetch_add(1, std::memory_order_relaxed);
    s.trigger(effect);
}

}  // namespace

bool EffectShaderAfterLoadDiscover(const GameModule& game, EffectShaderAfterLoadInfo* out)
{
    *out = {};
    const auto tails = FindAll(game.text, ParsePattern(kInitTail));
    const auto gates = FindAll(game.text, ParsePattern(kGate));
    const auto filters = FindAll(game.text, ParsePattern(kSaveFilter));
    out->tailMatches = tails.size();
    out->gateMatches = gates.size();
    out->filterMatches = filters.size();
    if (tails.size() != 1 || gates.size() != 1 || filters.size() != 1) return false;
    uint8_t* const site = tails[0] + kInitCall;
    uint8_t* const trigger = RipTarget(site, 1, 5);
    if (!game.text.Contains(trigger) || !MatchesAt(trigger, ParsePattern(kTrigger))) return false;
    uint8_t* const gate = gates[0];
    // both of the gate's persistence jumps land on the edge half, which has the expected shape
    uint8_t* const edge = gate + kGateJa1 + 2 + static_cast<int8_t>(gate[kGateJa1 + 1]);
    if (edge != gate + kGateJa2 + 2 + static_cast<int8_t>(gate[kGateJa2 + 1]) || !MatchesAt(edge, ParsePattern(kEdge))) return false;
    // the remove: "Remove_Magic_Shader_Hit_Effect" named, then "remove sent" set (mov byte [rbx+sent],1), after the edge half
    const uint8_t sentOffGate = gate[kGateSent];
    bool named = false, setsSent = false;
    for (uint8_t* p = edge; p < edge + 0x200 && game.text.Contains(p + 16); ++p) {
        if (p[0] == 0x48 && p[1] == 0x8D && p[2] == 0x15) {  // lea rdx,[name]
            const char* n = reinterpret_cast<const char*>(RipTarget(p, 3, 7));
            if (game.rdata.Contains(n) && game.rdata.Contains(n + 30) && memcmp(n, "Remove_Magic_Shader_Hit_Effect", 31) == 0) named = true;
        }
        if (named && p[0] == 0xC6 && p[1] == 0x83 && p[2] == sentOffGate && p[3] == 0 && p[4] == 0 && p[5] == 0 && p[6] == 1) {
            setsSent = true;
            break;
        }
    }
    if (!named || !setsSent) return false;
    // the Trigger names its message
    bool trigNamed = false;
    for (uint8_t* p = trigger; p < trigger + 0x200 && game.text.Contains(p + 16) && !trigNamed; ++p)
        if (p[0] == 0x48 && p[1] == 0x8D && p[2] == 0x15) {
            const char* n = reinterpret_cast<const char*>(RipTarget(p, 3, 7));
            trigNamed = game.rdata.Contains(n) && game.rdata.Contains(n + 31) && memcmp(n, "Trigger_Magic_Shader_Hit_Effect", 32) == 0;
        }
    if (!trigNamed) return false;
    // the two views of the object agree: the Trigger's shader / target = the gate's + the second base's offset
    const uint32_t efsh = trigger[kTrigEfsh], target = trigger[kTrigTarget];
    if (gate[kGateEfsh] != gate[kGateEfsh2] || efsh != gate[kGateEfsh] + kSecondBase || target != gate[kGateTarget] + kSecondBase)
        return false;
    // the save filter reads the same owner / target / shader (second base): its +0x58 byte is the "saved" test
    uint8_t* const filt = filters[0];
    if (filt[kFiltEfsh] != filt[kFiltEfsh2] || filt[kFiltOwner] + kSecondBase != tails[0][kInitOwner] ||
        filt[kFiltTarget] + kSecondBase != target || filt[kFiltEfsh] + kSecondBase != efsh)
        return false;
    const float* const k1 = reinterpret_cast<const float*>(RipTarget(gate + kGateK1, 4, 8));
    const float* const k2 = reinterpret_cast<const float*>(RipTarget(gate + kGateK2, 4, 8));
    if (!game.rdata.Contains(k1) || !game.rdata.Contains(k2) || !(*k1 > 0.f && *k1 < 1e-4f) || *k2 != 0.2f) return false;
    out->site = site;
    out->trigger = trigger;
    out->gate = gate;
    out->saveFilter = filt;
    out->unsavedOff = filt[kFiltUnsaved] + kSecondBase;
    out->ownerOff = tails[0][kInitOwner];
    out->efshOff = efsh;
    out->targetOff = target;
    out->elapsedOff = gate[kGateEl] + kSecondBase;
    out->sentOff = sentOffGate + kSecondBase;
    out->k1 = *k1;
    out->k2 = *k2;
    // the object's layout as known: owner +0x40, shader +0x68, target +0x48, elapsed +0x70, remove sent +0x98, unsaved +0x58
    return out->ownerOff == 0x40 && out->efshOff == 0x68 && out->targetOff == 0x48 && out->elapsedOff == 0x70 && out->sentOff == 0x98 &&
           out->unsavedOff == 0x58;
}

bool InstallEffectShaderAfterLoadFix(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    const GameModule& game = Game();
    EffectShaderAfterLoadInfo d{};
    if (!EffectShaderAfterLoadDiscover(game, &d)) {
        Log("[fxload] the magic shader's init, update or save filter not found as expected (%zu / %zu / %zu matches; changed by an "
            "update or by another mod)", d.tailMatches, d.gateMatches, d.filterMatches);
        return Fail("code not found");
    }
    if (d.site[0] != 0xE8) return Fail("the init's Trigger is not a call (another mod's hook?)");
    uint8_t* const stub = AllocNearGame(16);
    if (!stub) return Fail("no memory near the game's code");
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    void* hook = reinterpret_cast<void*>(&TriggerHook);
    memcpy(stub, jmp, sizeof jmp);
    memcpy(stub + 6, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 16, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    const int64_t rel = stub - (d.site + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    s.trigger = reinterpret_cast<TriggerFn>(d.trigger);
    s.ownerOff = d.ownerOff;
    s.efshOff = d.efshOff;
    s.targetOff = d.targetOff;
    s.elapsedOff = d.elapsedOff;
    s.sentOff = d.sentOff;
    s.unsavedOff = d.unsavedOff;
    s.k1 = d.k1;
    s.k2 = d.k2;
    uint8_t patch[5]{0xE8};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(d.site, patch)) {
        FreeOwnCode(stub);
        return Fail("could not write the init's call");
    }
    s.site = d.site;
    s.stub = stub;
    s.installed = true;
    Log("[fxload] magic shader init's Trigger call exe+0x%llX (Trigger exe+0x%llX, update gate exe+0x%llX; owner +0x%X, shader "
        "+0x%X, elapsed +0x%X, remove sent +0x%X, saved only if +0x%X is 0): fix installed",
        static_cast<unsigned long long>(d.site - game.base), static_cast<unsigned long long>(d.trigger - game.base),
        static_cast<unsigned long long>(d.gate - game.base), d.ownerOff, d.efshOff, d.elapsedOff, d.sentOff, d.unsavedOff);
    return true;
}

void SetEffectShaderAfterLoadFix(bool on)
{
    if (!s.installed) return;
    if (g_on.exchange(on) != on)
        Log("[fxload] %s", on ? "a script's magic shader that already played out is not started again by a load"
                              : "the game's own restart of magic shaders at a load");
}

void SetActiveEffectShaderAfterLoadFix(bool on)
{
    if (!s.installed) return;
    if (g_enchantOn.exchange(on) != on)
        Log("[fxload] %s", on ? "an active effect's magic shader that already played out is not started again by a load"
                              : "the game's own restart of active effects' magic shaders at a load");
}

uint64_t ActiveEffectShaderAfterLoadKept() { return g_keptEnchant.load(); }

void LogEffectShaderAfterLoadStats()
{
    if (!s.installed) return;
    const uint64_t e = g_keptEnchant.load();
    if (e != g_loggedKeptEnchant) {
        g_loggedKeptEnchant = e;
        Log("[fxload] active effects' played-out magic shaders not restarted: %llu", static_cast<unsigned long long>(e));
    }
    const uint64_t k = g_kept.load();
    if (k == g_loggedKept) return;
    g_loggedKept = k;
    Log("[fxload] played-out magic shaders not restarted: %llu (game's starts passed on: %llu)", static_cast<unsigned long long>(k),
        static_cast<unsigned long long>(g_started.load()));
}

bool EffectShaderAfterLoadState(EffectShaderAfterLoadInfo* out, uint64_t* kept, uint64_t* started)
{
    if (!s.installed) return false;
    if (out) {
        *out = {};
        out->site = s.site;
        out->stub = s.stub;
        out->trigger = reinterpret_cast<uint8_t*>(s.trigger);
        out->hook = reinterpret_cast<void*>(&TriggerHook);
        out->ownerOff = s.ownerOff;
        out->efshOff = s.efshOff;
        out->targetOff = s.targetOff;
        out->elapsedOff = s.elapsedOff;
        out->sentOff = s.sentOff;
        out->unsavedOff = s.unsavedOff;
        out->k1 = s.k1;
        out->k2 = s.k2;
    }
    if (kept) *kept = g_kept.load();
    if (started) *started = g_started.load();
    return true;
}

void EffectShaderAfterLoadTestSetup(void* fakeTrigger)
{
    static TriggerFn real = nullptr;
    static bool saved = false;
    if (fakeTrigger) {
        if (!saved) {
            real = s.trigger;
            saved = true;
        }
        s.trigger = reinterpret_cast<TriggerFn>(fakeTrigger);
    } else if (saved) {
        s.trigger = real;
        saved = false;
    }
    g_kept = 0;
    g_started = 0;
    g_lines = 0;
    g_loggedKept = 0;
}

void EffectShaderAfterLoadTestCall(uint8_t* effect) { TriggerHook(effect); }

}  // namespace opf
