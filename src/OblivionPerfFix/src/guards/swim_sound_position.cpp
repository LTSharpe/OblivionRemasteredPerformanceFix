// SwimSoundPositionFix (S-123, found while looking into GitHub #64, a game bug, also without the mod; worker gh64build 2026-12-07; default 0 until a
// release). Evidence: findings tags gh64water (design), gh64game (in-game proof), gh64build (this key in the game).
//
// What the player hears: a swimming NPC's strokes (`char_fol_swim`, posted by the swim animations of every humanoid) play
// at the same loudness and centred in both ears at any distance: a guard swimming 50 or 100 m away sounds as if he swam beside
// the player.
//
// The cause is in the game's Wwise data (char_fol_swim.bnk, read with our own parser): the event's four switch containers
// choose their variant by the switch group "Perspective". The FirstPerson variant is the player's own 2D sound (no position,
// no attenuation); the ThirdPerson variant is a 3D sound with a 40 m distance curve. The game sets Perspective only on the
// player's sound object (FirstPerson or ThirdPerson with the camera); an NPC's object never gets it, so Wwise takes the
// container's default, and in char_fol_swim that default is FirstPerson. All six other Perspective containers in the game's
// banks (torch equip / hold / unequip, footsteps) default to ThirdPerson: an authoring slip in this one event.
//
// The fix: in the Wwise bank-loader detours of WorldSoundPositionFix (guards/world_sound_position.cpp; installed when either
// key is on), each of the four containers is checked by id, type (switch container), parent, exactly one (switch, Perspective,
// FirstPerson) default run, its two children and its switch list (FirstPerson -> the 2D child, ThirdPerson -> the 3D child),
// and then only the default switch value changes to ThirdPerson (4 bytes). An NPC's strokes come from the NPC and fade out by
// 40 m like the designers' third-person sound. The player keeps the Perspective value the game sets (FirstPerson at the sound
// init when in first person, exe+0x4826454; FirstPerson / ThirdPerson at every camera change, exe+0x4881FE0) and hears what it
// heard before, also after loading a save made in third person with no camera change (gh64fix: Perspective = ThirdPerson
// on every player swim post after such a load; the init alone writes none in third person, so something later sets it).
// Anything else (other bytes, another bank version, a read-only bank) leaves that container as the game ships it; per
// container, not all-or-nothing (each container is an independent variant choice; a mixed result is never worse than stock).
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {

// The four Perspective switch containers of char_fol_swim (Wwise short ids of the game's objects)
const SwimSoundTarget kSwimSoundTargets[] = {
    {0x3C09A90E, 0x05F281CD, 0x3A1B1FD2, 0x0DA3F8F8},
    {0x3C48FE63, 0x05F281CD, 0x2A85DD45, 0x193412F4},
    {0x11C6470A, 0x30E335DA, 0x358B4B7B, 0x1275095F},
    {0x3421A5DE, 0x30E335DA, 0x0B6860D9, 0x05395805},
};
const size_t kNumSwimSoundTargets = sizeof kSwimSoundTargets / sizeof kSwimSoundTargets[0];

namespace {

constexpr uint32_t kBankVersion = 150;  // BKHD dwBankGeneratorVersion of the game's banks (Wwise 2023.1)
constexpr uint8_t kSwitchContainer = 6;  // HIRC object type
constexpr uint32_t kGroupPerspective = 0xE4CE6EB1, kFirstPerson = 0x47C78432, kThirdPerson = 0xA4B0480F;

uint32_t Rd32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

// One listed container's body (after its id): 1 = default FirstPerson (to change), 2 = already ThirdPerson, 0 = differs.
// *at = the offset of the default switch value within the body.
int CheckContainer(const uint8_t* body, size_t len, const SwimSoundTarget& t, size_t* at)
{
    // node header up to DirectParentID: bIsOverrideParentFX, effect count (+ bypass bits + 6 bytes each),
    // bIsOverrideParentMetadata, metadata count (6 bytes each), OverrideBusId
    size_t o = 1;
    if (len < 2) return 0;
    const uint8_t nfx = body[o++];
    if (nfx) o += 1 + 6u * nfx;
    if (o + 2 > len) return 0;
    ++o;
    const uint8_t nmeta = body[o++];
    o += 6u * nmeta;
    if (o + 8 > len || Rd32(body + o + 4) != t.parent) return 0;
    o += 8;
    // exactly one run (group type 0 = switch, group Perspective, default FirstPerson or ThirdPerson) after it
    size_t run = 0;
    int runs = 0;
    for (size_t k = o; k + 9 <= len; ++k) {
        if (body[k] != 0 || Rd32(body + k + 1) != kGroupPerspective) continue;
        const uint32_t d = Rd32(body + k + 5);
        if (d == kFirstPerson || d == kThirdPerson) { ++runs; run = k; }
    }
    if (runs != 1) return 0;
    // then the continuous-validation byte, the two children (the variants, any order), the switch list (FirstPerson -> the
    // 2D child, ThirdPerson -> the 3D child, one child each, any order) and 14 bytes of playback settings per child to the end
    size_t p = run + 9;
    if (p + 1 + 4 + 8 + 4 > len || body[p] > 1) return 0;
    ++p;
    if (Rd32(body + p) != 2) return 0;
    const uint32_t c0 = Rd32(body + p + 4), c1 = Rd32(body + p + 8);
    p += 12;
    if (!((c0 == t.child1st && c1 == t.child3rd) || (c0 == t.child3rd && c1 == t.child1st))) return 0;
    if (Rd32(body + p) != 2) return 0;
    p += 4;
    bool saw1 = false, saw3 = false;
    for (int i = 0; i < 2; ++i) {
        if (p + 12 > len || Rd32(body + p + 4) != 1) return 0;
        const uint32_t sw = Rd32(body + p), child = Rd32(body + p + 8);
        p += 12;
        if (sw == kFirstPerson && child == t.child1st && !saw1) saw1 = true;
        else if (sw == kThirdPerson && child == t.child3rd && !saw3) saw3 = true;
        else return 0;
    }
    if (p + 4 > len) return 0;
    const uint32_t nparams = Rd32(body + p);
    p += 4;
    if (nparams > 2 || p + 14u * nparams != len) return 0;
    *at = run + 5;
    return Rd32(body + run + 5) == kFirstPerson ? 1 : 2;
}

std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_patched{0}, g_already{0}, g_mismatch{0}, g_readOnly{0}, g_otherVersion{0};
std::atomic<bool> g_otherVersionLogged{false}, g_noHooksLogged{false};
std::atomic<uint32_t> g_seen{0};     // bit per target: logged once
std::atomic<int> g_bankLines{0};     // per-bank summary lines (the first few)

}  // namespace

// Walks a bank's chunks; for every listed container checks its bytes and, with `out` (the same buffer, writable), sets its
// default switch to ThirdPerson. Never reads outside [data, data + size).
void SwimSoundScanBank(const uint8_t* data, size_t size, WorldSoundBankResult* res, uint8_t* out)
{
    WorldSoundBankResult r{};
    size_t o = 0;
    bool versionOk = false;
    while (o + 8 <= size) {
        uint32_t len = 0;
        memcpy(&len, data + o + 4, 4);
        const uint8_t* const c = data + o + 8;
        if (len > size - o - 8) break;
        if (!memcmp(data + o, "BKHD", 4)) {
            uint32_t v = 0;
            if (len >= 4) memcpy(&v, c, 4);
            versionOk = v == kBankVersion;
            if (!versionOk) { r.otherVersion = true; break; }
        } else if (!memcmp(data + o, "HIRC", 4) && versionOk && len >= 4) {
            uint32_t count = 0;
            memcpy(&count, c, 4);
            size_t p = 4;
            for (uint32_t k = 0; k < count && p + 9 <= len; ++k) {
                const uint8_t type = c[p];
                uint32_t osz = 0, id = 0;
                memcpy(&osz, c + p + 1, 4);
                if (osz < 4 || osz > len - p - 5) break;
                memcpy(&id, c + p + 5, 4);
                for (size_t i = 0; i < kNumSwimSoundTargets; ++i) {
                    const SwimSoundTarget& t = kSwimSoundTargets[i];
                    if (t.id != id) continue;
                    const uint32_t bit = 1u << i;
                    const uint8_t* const body = c + p + 9;
                    size_t at = 0;
                    const int how = type == kSwitchContainer ? CheckContainer(body, osz - 4, t, &at) : 0;
                    r.touchedMask |= bit;
                    if (how == 2) { ++r.already; r.alreadyMask |= bit; }
                    else if (how == 1) {
                        ++r.toPatch;
                        if (out) {
                            memcpy(out + ((body - data) + at), &kThirdPerson, 4);
                            ++r.patched;
                        }
                    } else { ++r.mismatch; r.mismatchMask |= bit; }
                }
                p += 5 + osz;
            }
        }
        o += 8 + static_cast<size_t>(len);
    }
    if (out) r.toPatch = 0;
    *res = r;
}

bool SwimSoundPositionOn() { return g_on.load(std::memory_order_relaxed); }

// From the bank-loader detours (guards/world_sound_position.cpp), before Wwise reads the bank
void SwimSoundOnBank(const void* data, uint32_t size)
{
    WorldSoundBankResult r{};
    bool readOnly = false;
    __try {
        SwimSoundScanBank(static_cast<const uint8_t*>(data), size, &r, nullptr);  // read only
        if (r.toPatch && !WwiseBankWritable(data, size)) {
            g_readOnly.fetch_add(1, std::memory_order_relaxed);
            readOnly = true;
        } else if (r.toPatch) {
            SwimSoundScanBank(static_cast<const uint8_t*>(data), size, &r, static_cast<uint8_t*>(const_cast<void*>(data)));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (r.otherVersion) {
        g_otherVersion.fetch_add(1, std::memory_order_relaxed);
        uint32_t v = 0;
        if (size >= 12) memcpy(&v, static_cast<const uint8_t*>(data) + 8, 4);
        if (!g_otherVersionLogged.exchange(true))
            Log("[swimpos] a sound bank of another Wwise bank version (%u, expected %u): not looked at, its swim sounds stay as the "
                "game ships them", v, kBankVersion);
        return;
    }
    if (!r.touchedMask) return;
    g_patched.fetch_add(r.patched, std::memory_order_relaxed);
    g_already.fetch_add(r.already, std::memory_order_relaxed);
    g_mismatch.fetch_add(r.mismatch, std::memory_order_relaxed);
    for (size_t i = 0; i < kNumSwimSoundTargets; ++i) {
        const uint32_t bit = 1u << i;
        if (!(r.touchedMask & bit) || (g_seen.fetch_or(bit) & bit)) continue;
        const char* const how = (r.mismatchMask & bit) ? "NOT changed: its bytes differ from what the game ships"
                                : readOnly             ? "NOT changed: the game loaded its sound data read-only"
                                : (r.alreadyMask & bit) ? "already ThirdPerson in the game's data, nothing to change"
                                                        : "default Perspective FirstPerson -> ThirdPerson";
        Log("[swimpos] swim strokes container %08X: %s", kSwimSoundTargets[i].id, how);
    }
    if (g_bankLines.fetch_add(1) < 4)
        Log("[swimpos] char_fol_swim bank: %u of %zu swim containers changed (already %u, bytes differ %u%s)", r.patched,
            kNumSwimSoundTargets, r.already, r.mismatch, readOnly ? ", read-only bank" : "");
}

void SetSwimSoundPositionFix(bool on)
{
    uint8_t* const* fns = nullptr;
    int n = 0;
    if (on && !WorldSoundPositionInfo(&fns, &n)) {  // the bank-loader hooks were not installed at start-up
        if (!g_noHooksLogged.exchange(true))
            Log("[swimpos] SwimSoundPositionFix=1 needs the bank-loader hooks installed at start-up: takes a restart");
        return;
    }
    if (g_on.exchange(on) != on) Log("[swimpos] SwimSoundPositionFix %s (banks loaded from now on)", on ? "on" : "off");
}

void LogSwimSoundPositionStats()
{
    static uint64_t last = 0;
    const uint64_t sum = g_patched + g_already + g_mismatch + g_readOnly + g_otherVersion;
    if (sum == last) return;
    last = sum;
    Log("[swimpos] stats: swim containers changed %llu (already %llu), bytes differ %llu, read-only banks %llu, other Wwise "
        "version %llu",
        static_cast<unsigned long long>(g_patched.load()), static_cast<unsigned long long>(g_already.load()),
        static_cast<unsigned long long>(g_mismatch.load()), static_cast<unsigned long long>(g_readOnly.load()),
        static_cast<unsigned long long>(g_otherVersion.load()));
}

}  // namespace opf
