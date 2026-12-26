// DialogueWeaponShadowFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871:
// ActivateWeaponShadows exe+0x484B770, DeactivateWeaponShadows exe+0x4850C90, their calls to SetCastShadow exe+0x3043CA0,
// flag byte +0x2EE bit 4), fail closed on a changed setter byte (not installed, nothing written, one log line), the install
// (two calls -> stub -> hooks), then the hooks with a fake setter and fake meshes: a mesh without a shadow at a
// conversation's start has none at its end (first person); a mesh with one gets it back (third person, other characters);
// the switch-off, a switch-on in the middle of a conversation, an end without a start, two starts before one end, a new
// conversation after a camera change, a full table, a null mesh, nested conversations, a mesh made between start and end,
// and a conversation cut off by a load whose mesh address comes back as another mesh.
#pragma once
#include <vector>
namespace wshadow {

static int g_setCalls = 0;
static uint8_t* g_lastMesh = nullptr;
static int g_lastOn = -1;
static void FakeSetter(uint8_t* mesh, uint8_t on)
{
    ++g_setCalls;
    g_lastMesh = mesh;
    g_lastOn = on;
    if (mesh) mesh[0x2EE] = static_cast<uint8_t>((mesh[0x2EE] & 0xEF) | (on << 4));
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    DialogueWeaponShadowSites s{};
    const char* why = "";
    const bool found = DialogueWeaponShadowDiscover(game, &s, &why);
    Check(found && s.activate == game.base + 0x484B770 && s.deactivate == game.base + 0x4850C90 &&
              s.activateCall == game.base + 0x484B7B6 && s.deactivateCall == game.base + 0x4850CD6 &&
              s.setter == game.base + 0x3043CA0 && s.flagByte == 0x2EE && s.flagBit == 4,
          "wshadow: ActivateWeaponShadows exe+0x484B770 and DeactivateWeaponShadows exe+0x4850C90 call SetCastShadow exe+0x3043CA0 (flag +0x2EE bit 4)");
    if (!found) return;
    uint8_t beforeAct[5], beforeDeact[5];
    memcpy(beforeAct, s.activateCall, sizeof beforeAct);
    memcpy(beforeDeact, s.deactivateCall, sizeof beforeDeact);
    {
        uint8_t* const b = s.setter + 14;  // shr al,4 -> shr al,5: the flag's bit no longer agrees with the mask
        const uint8_t orig[1] = {b[0]}, changed[1] = {5};
        const bool setUp = orig[0] == 4 && b[-1] == 0xE8 && WriteCode(b, changed);
        Check(setUp, "wshadow: test set-up, the setter's bit changed");
        if (setUp) {
            DialogueWeaponShadowInfo x{};
            const bool refused = !ApplyDialogueWeaponShadowFix();
            WriteCode(b, orig);
            Check(refused && memcmp(s.activateCall, beforeAct, 5) == 0 && memcmp(s.deactivateCall, beforeDeact, 5) == 0 &&
                      !DialogueWeaponShadowFixInfo(&x) &&
                      LogContains("[wshadow] the shadow setter's flag is not read as known: DialogueWeaponShadowFix not installed"),
                  "wshadow: a changed setter byte: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = s.deactivate + 65;  // xor edx,edx (33 D2) -> mov dl,1: no longer the "off" function
        const uint8_t orig[2] = {b[0], b[1]}, changed[2] = {0xB2, 0x01};
        const bool setUp = orig[0] == 0x33 && orig[1] == 0xD2 && WriteCode(b, changed);
        Check(setUp, "wshadow: test set-up, the deactivate function's value changed");
        if (setUp) {
            const bool refused = !ApplyDialogueWeaponShadowFix();
            WriteCode(b, orig);
            Check(refused && memcmp(s.activateCall, beforeAct, 5) == 0 && memcmp(s.deactivateCall, beforeDeact, 5) == 0,
                  "wshadow: a changed function: not installed, nothing written");
        }
    }

    Check(ApplyDialogueWeaponShadowFix(), "dialogue weapon shadow fix installed");
    DialogueWeaponShadowInfo wi{};
    if (!Installed(DialogueWeaponShadowFixInfo(&wi), "DialogueWeaponShadowFix (weapon shadows after a conversation)")) return;
    Check(wi.deactivateCall == s.deactivateCall && wi.activateCall == s.activateCall && s.deactivateCall[0] == 0xE8 &&
              s.activateCall[0] == 0xE8 && RipTarget(s.deactivateCall, 1, 5) == wi.stub &&
              RipTarget(s.activateCall, 1, 5) == wi.stub + 16 && wi.stub[0] == 0xFF && wi.stub[1] == 0x25 && wi.stub[16] == 0xFF &&
              wi.stub[17] == 0x25 && *reinterpret_cast<void* const*>(wi.stub + 6) == wi.deactivateHook &&
              *reinterpret_cast<void* const*>(wi.stub + 22) == wi.activateHook && wi.setter == s.setter && wi.flagByte == 0x2EE &&
              wi.flagBit == 4,
          "wshadow: the two calls go to the stub's entries, the entries to the hooks, the hooks keep the setter");
    Check(ApplyDialogueWeaponShadowFix(), "wshadow: second installation finds the fix in place");

    // ---- the hooks with fakes ----
    using HookFn = void (*)(uint8_t*, uint8_t);
    const auto start = reinterpret_cast<HookFn>(wi.deactivateHook);
    const auto end = reinterpret_cast<HookFn>(wi.activateHook);
    constexpr size_t kMesh = 0x2F0;
    static uint8_t a[kMesh], b[kMesh];
    auto isOn = [](const uint8_t* m) { return (m[0x2EE] >> 4 & 1) != 0; };
    auto fresh = [&](bool aOn, bool bOn) {
        DialogueWeaponShadowTestSetup(reinterpret_cast<void*>(&FakeSetter));
        memset(a, 0xFF, sizeof a);
        memset(b, 0xFF, sizeof b);
        a[0x2EE] = static_cast<uint8_t>(aOn ? 0xFF : 0xEF);
        b[0x2EE] = static_cast<uint8_t>(bOn ? 0xFF : 0xEF);
        g_setCalls = 0;
        g_lastMesh = nullptr;
        g_lastOn = -1;
    };
    SetDialogueWeaponShadowFixEnabled(true);

    fresh(false, true);  // a: a first-person weapon (no shadow); b: another character's weapon (shadow)
    start(a, 0);
    start(b, 0);
    Check(g_setCalls == 2 && !isOn(a) && !isOn(b), "wshadow: a conversation's start: the game's call for every mesh (shadows off)");
    end(a, 1);
    DialogueWeaponShadowFixInfo(&wi);
    Check(g_setCalls == 2 && !isOn(a) && a[0x2EE] == 0xEF && wi.leftOff == 1,
          "wshadow: its end: a mesh without a shadow before the conversation is left without one (first person)");
    end(b, 1);
    DialogueWeaponShadowFixInfo(&wi);
    Check(g_setCalls == 3 && g_lastMesh == b && g_lastOn == 1 && isOn(b) && wi.remembered == 1 && wi.restored == 1,
          "wshadow: its end: a mesh with a shadow before the conversation gets the game's call (shadow on again)");
    end(b, 1);
    Check(g_setCalls == 4 && isOn(b), "wshadow: a second end for a mesh whose shadow is on: the game's call (no change)");

    fresh(false, true);
    SetDialogueWeaponShadowFixEnabled(false);
    start(a, 0);
    start(b, 0);
    end(a, 1);
    end(b, 1);
    DialogueWeaponShadowFixInfo(&wi);
    Check(g_setCalls == 4 && isOn(a) && isOn(b) && wi.leftOff == 0, "wshadow off: every call is the game's (both shadows on at the end)");

    fresh(false, true);
    start(a, 0);
    start(b, 0);  // remembered while off
    SetDialogueWeaponShadowFixEnabled(true);
    end(a, 1);
    end(b, 1);
    Check(!isOn(a) && isOn(b), "wshadow: switched on in the middle of a conversation: the start was remembered, no shadow is lost");

    fresh(false, true);
    end(a, 1);
    end(b, 1);
    Check(g_setCalls == 1 && g_lastMesh == b && !isOn(a) && isOn(b), "wshadow: an end without a start: a mesh without a shadow is left without one");

    fresh(false, true);
    start(b, 0);
    start(b, 0);  // a second start before an end: the shadow is off by now
    end(b, 1);
    Check(isOn(b), "wshadow: two starts, one end: the first start is still remembered");

    fresh(true, true);  // third person: a conversation, then first person (the camera switch takes a's shadow), another one
    start(a, 0);
    end(a, 1);
    Check(isOn(a), "wshadow: third person: the shadow is back after the conversation");
    a[0x2EE] = 0xEF;
    start(a, 0);
    end(a, 1);
    DialogueWeaponShadowFixInfo(&wi);
    Check(!isOn(a) && wi.starts == 1 && wi.leftOff == 1,
          "wshadow: the next conversation, now in first person: the earlier one is forgotten, the mesh is left without a shadow");

    fresh(false, false);
    {
        std::vector<uint8_t> many((wi.capacity + 1) * kMesh, 0xFF);  // every mesh with a shadow; one more than the table takes
        for (size_t i = 0; i <= wi.capacity; ++i) start(many.data() + i * kMesh, 0);
        start(a, 0);  // a: no shadow, same conversation
        size_t back = 0;
        for (size_t i = 0; i <= wi.capacity; ++i) {
            end(many.data() + i * kMesh, 1);
            back += isOn(many.data() + i * kMesh);
        }
        end(a, 1);
        DialogueWeaponShadowFixInfo(&wi);
        Check(back == wi.capacity + 1 && wi.remembered == wi.capacity && wi.restored == wi.capacity && wi.fullCalls == 2 && isOn(a),
              "wshadow: a full table: every remembered mesh gets its shadow back, the others the game's behaviour");
        start(b, 0);  // the next conversation starts an empty table
        end(a, 1);
        a[0x2EE] = 0xEF;
        start(a, 0);
        end(a, 1);
        Check(!isOn(a), "wshadow: after a full table the next conversation remembers again");
    }

    fresh(false, false);
    start(nullptr, 0);
    end(nullptr, 1);
    Check(g_setCalls == 2 && g_lastMesh == nullptr, "wshadow: a null mesh goes to the game's call unchanged");

    // another object at a mesh's address: its index, name and outer differ; its shadow is as given
    const auto remade = [](uint8_t* m, uint8_t tag, bool on) {
        memset(m, tag, 0x40);
        m[0x2EE] = static_cast<uint8_t>(on ? 0xFF : 0xEF);
    };
    fresh(false, true);
    start(a, 0);
    start(b, 0);
    start(a, 0);  // nested: a second start, then both ends
    start(b, 0);
    end(a, 1);
    end(b, 1);
    const bool innerA = isOn(a), innerB = isOn(b);
    end(a, 1);
    end(b, 1);
    Check(!innerA && innerB && !isOn(a) && isOn(b),
          "wshadow: nested conversations (start, start, end, end): the shadow comes back once, a mesh without one stays without");

    fresh(false, false);
    start(a, 0);
    remade(b, 0x22, true);  // made during the conversation, with a shadow: the game's call, as it is on already
    end(b, 1);
    const bool madeOn = isOn(b);
    fresh(false, false);
    start(a, 0);
    remade(b, 0x22, false);  // made during the conversation, without a shadow (a first-person weapon)
    end(b, 1);
    Check(madeOn && !isOn(b), "wshadow: a mesh made between start and end keeps the shadow it was made with");

    fresh(true, true);
    start(a, 0);
    start(b, 0);            // remembered, then the conversation is cut off by a load: no end
    remade(a, 0x33, false);  // a first-person weapon of the new game at the same address
    start(a, 0);
    end(a, 1);
    Check(!isOn(a), "wshadow: after a conversation cut off by a load, a new mesh without a shadow at an old address is left without one");
    remade(b, 0x44, false);  // the same, but made after the start
    end(b, 1);
    Check(!isOn(b), "wshadow: the same for a mesh the new conversation's start did not see");
    fresh(true, false);
    start(a, 0);
    remade(a, 0x33, true);   // a new mesh with a shadow at the old address
    start(a, 0);
    end(a, 1);
    Check(isOn(a), "wshadow: a new mesh with a shadow at an old address gets it back");

    SetDialogueWeaponShadowFixEnabled(false);
    DialogueWeaponShadowTestSetup(nullptr);
    DialogueWeaponShadowFixInfo(&wi);
    Check(wi.setter == s.setter, "wshadow: the real setter is back after the tests");
}

}  // namespace wshadow
