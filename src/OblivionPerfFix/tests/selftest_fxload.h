// EffectShaderAfterLoadFix self-test (worker s111fix 2026-12-05, S-111), included by selftest.cpp: the discovery on the mapped
// exe (the magic shader init's Trigger call, the Trigger, the update's remove gate and its edge half, the object offsets and
// the two persistence constants), fail closed on a changed byte (not installed, nothing written, one log line), the install
// (the call -> a stub -> the hook), then the hook on fake effects and shaders with a fake Trigger: a played-out
// non-persistent shader without an owner is kept off ("remove sent" set, the Trigger not called); a running one (inside its
// timeline), an owned one, a persistent one, one whose remove was already sent, one with a too short timeline, one with
// no shader and a live enchant-shader record (+0x58 = 1, elapsed preset 100 s: never saved, so never from a load; review
// rev-s111fix S2-1) all reach the Trigger unchanged; off: every call reaches the Trigger.
#pragma once
namespace fxload {

static int g_calls = 0;
static uint8_t* g_last = nullptr;
static void FakeTrigger(uint8_t* effect)
{
    ++g_calls;
    g_last = effect;
}

// a TESEffectShader's timeline (the fields the update reads)
static void SetShader(uint8_t* sh, uint32_t id, float fin, float ffull, float fout, float fpers, float ein, float efull, float eout,
                      float epers, float fratio, float eratio)
{
    memset(sh, 0, 0x100);
    memcpy(sh + 0x10, &id, 4);
    const struct { uint32_t off; float v; } f[] = {{0x44, fin}, {0x48, ffull}, {0x4C, fout}, {0x50, fpers}, {0x6C, ein},
                                                   {0x70, efull}, {0x74, eout}, {0x78, epers}, {0x84, fratio}, {0x88, eratio}};
    for (const auto& x : f) memcpy(sh + x.off, &x.v, 4);
}
static void SetEffect(uint8_t* e, const void* owner, const void* sh, const void* target, float elapsed, uint8_t sent,
                      uint8_t unsaved = 0)
{
    memset(e, 0, 0xA0);
    memcpy(e + 0x40, &owner, 8);
    memcpy(e + 0x48, &target, 8);
    memcpy(e + 0x68, &sh, 8);
    memcpy(e + 0x70, &elapsed, 4);
    e[0x98] = sent;
    e[0x58] = unsaved;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    EffectShaderAfterLoadInfo d{};
    const bool found = EffectShaderAfterLoadDiscover(game, &d);
    Check(found && d.tailMatches == 1 && d.gateMatches == 1 && d.filterMatches == 1,
          "EffectShaderAfterLoadFix: the magic shader init's Trigger call, the update's remove gate and the save filter found once");
    Check(found && d.ownerOff == 0x40 && d.efshOff == 0x68 && d.targetOff == 0x48 && d.elapsedOff == 0x70 && d.sentOff == 0x98 &&
              d.unsavedOff == 0x58 && d.k1 == 1e-5f && d.k2 == 0.2f,
          "EffectShaderAfterLoadFix: owner +0x40, shader +0x68, target +0x48, elapsed +0x70, remove sent +0x98, saved only if +0x58 "
          "is 0; constants 1e-5, 0.2");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(d.site - game.base == 0x68ABD25 && d.trigger - game.base == 0x68AC0D0 && d.gate - game.base == 0x68AC3AE &&
                  d.saveFilter - game.base == 0x68AB380,
              "EffectShaderAfterLoadFix: call exe+0x68ABD25 -> Trigger exe+0x68AC0D0, gate exe+0x68AC3AE, save filter exe+0x68AB380 "
              "(build 19115871)");
    if (!found) return;

    // ---- fail closed: one byte of the gate changed (cmp [rbx+80h],sil -> [rbx+81h]) ----
    uint8_t before[5];
    memcpy(before, d.site, sizeof before);
    {
        uint8_t* const b = d.gate + 0xD;
        const uint8_t orig[1] = {b[0]}, changed[1] = {static_cast<uint8_t>(b[0] + 1)};
        const bool setUp = orig[0] == 0x80 && WriteCode(b, changed);
        Check(setUp, "EffectShaderAfterLoadFix: test set-up, one byte of the gate changed");
        if (setUp) {
            EffectShaderAfterLoadInfo x{};
            const bool f2 = EffectShaderAfterLoadDiscover(game, &x);
            const bool refused = !InstallEffectShaderAfterLoadFix(true);
            WriteCode(b, orig);
            Check(!f2 && refused && memcmp(d.site, before, sizeof before) == 0 && !EffectShaderAfterLoadState(nullptr, nullptr, nullptr) &&
                      LogContains("[fxload] code not found: EffectShaderAfterLoadFix not installed"),
                  "EffectShaderAfterLoadFix: a changed gate byte: not installed, nothing written, one log line");
        }
    }

    // ---- install ----
    if (!Installed(InstallEffectShaderAfterLoadFix(true), "EffectShaderAfterLoadFix (installs on the mapped exe)")) return;
    EffectShaderAfterLoadInfo s{};
    Check(EffectShaderAfterLoadState(&s, nullptr, nullptr) && s.site == d.site && s.trigger == d.trigger,
          "EffectShaderAfterLoadFix: installed at the found call");
    const uint8_t* const stub = RipTarget(d.site, 1, 5);
    Check(d.site[0] == 0xE8 && stub == s.stub && stub[0] == 0xFF && stub[1] == 0x25 && *reinterpret_cast<void* const*>(stub + 6) == s.hook,
          "EffectShaderAfterLoadFix: the init's call goes to the stub, the stub jumps to the hook");
    Check(InstallEffectShaderAfterLoadFix(true), "EffectShaderAfterLoadFix: a second install finds it in place");

    // ---- the hook on fakes ----
    EffectShaderAfterLoadTestSetup(reinterpret_cast<void*>(&FakeTrigger));
    alignas(16) static uint8_t shock[0x100], persistent[0x100], shortFlash[0x100], target[0x100], owner[0x100], e[0xA0];
    // effectShockShield 00185E00 as in Oblivion.esm: fill 0.25/0.1/1.0 persist 0, edge 0.25/0.1/1.0 persist 0.1, ratios 0.4 / 0.8
    SetShader(shock, 0x00185E00, 0.25f, 0.1f, 1.0f, 0.0f, 0.25f, 0.1f, 1.0f, 0.1f, 0.4f, 0.8f);
    // effectShockDamage 00090664: edge persistent 0.2/0.5 = 0.4 > 0.2 -> persistent
    SetShader(persistent, 0x00090664, 0.1f, 1.0f, 2.0f, 0.6f, 0.1f, 1.0f, 2.0f, 0.2f, 1.0f, 0.5f);
    SetShader(shortFlash, 0x00001234, 0.02f, 0.0f, 0.03f, 0.0f, 0.02f, 0.0f, 0.03f, 0.0f, 0.5f, 0.5f);
    memset(target, 0, sizeof target);
    const uint32_t player = 0x14;
    memcpy(target + 0x10, &player, 4);
    auto call = [&](const void* own, const void* sh, float el, uint8_t sent, uint8_t unsaved = 0) {
        SetEffect(e, own, sh, target, el, sent, unsaved);
        g_calls = 0;
        g_last = nullptr;
        EffectShaderAfterLoadTestCall(e);
        return g_calls == 1 && g_last == e;  // true = the game's Trigger was called
    };
    SetEffectShaderAfterLoadFix(true);
    Check(!call(nullptr, shock, 312.5f, 0) && e[0x98] == 1 && LogContains("[fxload] effect shader 00185E00 on 00000014"),
          "EffectShaderAfterLoadFix on: Shock Shield flash restored 312 s in -> not started, remove sent set, one log line");
    Check(!call(nullptr, shock, 1.36f, 0) && e[0x98] == 1, "EffectShaderAfterLoadFix on: just past its 1.35 s timeline -> kept off");
    Check(call(nullptr, shock, 0.0f, 0) && e[0x98] == 0, "EffectShaderAfterLoadFix on: a new flash (elapsed 0) -> the game's Trigger");
    Check(call(nullptr, shock, 1.2f, 0) && e[0x98] == 0,
          "EffectShaderAfterLoadFix on: a flash saved while playing (1.2 s) -> the game's Trigger (its update ends it)");
    Check(call(owner, shock, 312.5f, 0), "EffectShaderAfterLoadFix on: an effect with an owning active effect -> the game's Trigger");
    Check(call(nullptr, persistent, 312.5f, 0) && e[0x98] == 0, "EffectShaderAfterLoadFix on: a persistent shader -> the game's Trigger");
    Check(call(nullptr, shock, 312.5f, 1), "EffectShaderAfterLoadFix on: remove already sent -> the game's Trigger (as stock)");
    Check(call(nullptr, shortFlash, 312.5f, 0), "EffectShaderAfterLoadFix on: a timeline under 0.1 s -> the game's Trigger");
    Check(call(nullptr, nullptr, 312.5f, 0), "EffectShaderAfterLoadFix on: no shader -> the game's Trigger");
    Check(call(nullptr, shock, 100.0f, 0, 1) && e[0x98] == 0 && e[0x58] == 1,
          "EffectShaderAfterLoadFix on: a live enchant-shader record (+0x58 = 1, elapsed preset 100 s, never saved) -> the game's Trigger");
    uint64_t kept = 0, started = 0;
    Check(EffectShaderAfterLoadState(nullptr, &kept, &started) && kept == 2 && started == 8, "EffectShaderAfterLoadFix: counts 2 kept, 8 passed on");
    SetEffectShaderAfterLoadFix(false);
    Check(call(nullptr, shock, 312.5f, 0) && e[0x98] == 0, "EffectShaderAfterLoadFix off: the game's Trigger, nothing changed");
    // ActiveEffectShaderAfterLoadFix: the same hook for a saved record with an owning active effect
    const uint64_t act0 = ActiveEffectShaderAfterLoadKept();
    Check(call(owner, shock, 14.66f, 0) && e[0x98] == 0, "ActiveEffectShaderAfterLoadFix off: an owned record past its flash -> the game's Trigger");
    SetActiveEffectShaderAfterLoadFix(true);
    Check(!call(owner, shock, 14.66f, 0) && e[0x98] == 1 && ActiveEffectShaderAfterLoadKept() == act0 + 1 &&
              LogContains("[fxload] active effect's shader 00185E00 on 00000014"),
          "ActiveEffectShaderAfterLoadFix on: a ring's flash restored 14.7 s in -> not started, remove sent set, one log line");
    Check(!call(owner, shock, 1.36f, 0) && e[0x98] == 1, "ActiveEffectShaderAfterLoadFix on: just past its 1.35 s timeline -> kept off");
    Check(call(owner, shock, 0.0f, 0) && e[0x98] == 0, "ActiveEffectShaderAfterLoadFix on: a new flash (elapsed 0) -> the game's Trigger");
    Check(call(owner, shock, 1.2f, 0) && e[0x98] == 0, "ActiveEffectShaderAfterLoadFix on: saved while the flash played (1.2 s) -> the game's Trigger");
    Check(call(owner, persistent, 14.66f, 0) && e[0x98] == 0, "ActiveEffectShaderAfterLoadFix on: a persistent shader -> the game's Trigger");
    Check(call(owner, shock, 14.66f, 1), "ActiveEffectShaderAfterLoadFix on: remove already sent -> the game's Trigger");
    Check(call(owner, shortFlash, 14.66f, 0), "ActiveEffectShaderAfterLoadFix on: a timeline under 0.1 s -> the game's Trigger");
    Check(call(owner, shock, 100.0f, 0, 1) && e[0x98] == 0, "ActiveEffectShaderAfterLoadFix on: a record the game does not save -> the game's Trigger");
    Check(call(nullptr, shock, 312.5f, 0) && e[0x98] == 0,
          "ActiveEffectShaderAfterLoadFix on, EffectShaderAfterLoadFix off: an ownerless record -> the game's Trigger (that key's case)");
    SetEffectShaderAfterLoadFix(true);
    Check(!call(nullptr, shock, 312.5f, 0) && !call(owner, shock, 14.66f, 0) && ActiveEffectShaderAfterLoadKept() == act0 + 3,
          "both keys on: each record is kept off by its own key");
    SetActiveEffectShaderAfterLoadFix(false);
    Check(call(owner, shock, 14.66f, 0) && e[0x98] == 0 && ActiveEffectShaderAfterLoadKept() == act0 + 3,
          "ActiveEffectShaderAfterLoadFix switched off: the game's Trigger again");
    SetEffectShaderAfterLoadFix(false);
    EffectShaderAfterLoadTestSetup(nullptr);
}

}  // namespace fxload
