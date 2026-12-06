// StarlightWorldChangeFix self-test (worker fix58, 2026-11-30; issue #58, S-095), included by selftest.cpp: the discovery
// on the mapped exe (build 19115871), fail-closed copies (one changed byte in the Light effect's start command, another
// program's entry jump at the pawn-arrival handler: not installed, nothing written, one log line), the install (entry jump,
// trampoline), then the hook with a fake game handler, fake senders and fake objects: only the player's arrival sends, and
// then for each running Light effect that holds its light the stop and the start (type 7, its magnitude, the game's name and
// handlers), in that order; nothing without a pairing, off the OblivionThread or switched off; the game's handler always runs
// once with the same arguments.
// Other characters (worker fix58npc, 2026-12-01): discovery of the pawn creation (exe+0x6587130), the start handler's pawn
// class and the Actor / Character / Creature tables; a jump at the pawn creation's entry: only the player's part; the
// installed entry jump; the pawn-creation hook with fakes (one start through the guard only when a NEW entry was made for a
// character other than the player whose Light effect holds its light), the guard (the game's handler only with a pawn of its
// class), a carried character's arrival (stop + start, 2 s repeat guard).
#pragma once
#include <vector>
namespace starlight {

struct Sent {
    int kind;  // 0 stop, 1 start
    void* ref;
    const char* name;
    void* handler;
    int type;
    float value;
};
inline std::vector<Sent> g_sent;
inline int g_gameCalls = 0;
inline void* g_gameArgs[4];
inline bool g_paired = true;
inline void* g_listHead = nullptr;
inline void* g_refOf = nullptr;  // what an effect's source returns
inline int g_pairCalls = 0;
inline void* g_newEntry = nullptr;  // what the fake pawn creation writes into the entry slot (null: nothing)
inline int g_handlerCalls = 0;
inline void* g_handlerEntry = nullptr;
inline int g_handlerType = 0;
inline float g_handlerValue = 0;
alignas(16) inline uint8_t g_cls[0x40];  // the fake pawn class (its ClassTreeIndex at +0x38)
inline int g_creatorCalls = 0;
inline int g_updateCalls = 0;
inline void* g_updateArg = nullptr;
inline float g_updateDt = 0;
inline void* g_creatorMakes = nullptr;  // what the fake creator writes as the effect's light (null: nothing)

struct Fakes {
    static void Game(void* msg, void* a2, void* a3, void* a4)
    {
        ++g_gameCalls;
        g_gameArgs[0] = msg; g_gameArgs[1] = a2; g_gameArgs[2] = a3; g_gameArgs[3] = a4;
    }
    static void Start(void* ref, const char* name, void* handler, int* type, float* value) { g_sent.push_back({1, ref, name, handler, *type, *value}); }
    static void Stop(void* ref, const char* name, void* handler, int* type) { g_sent.push_back({0, ref, name, handler, *type, 0}); }
    static bool Paired(void*) { return g_paired; }
    static void* List(void*) { return g_listHead; }
    static void* Ref(void*) { return g_refOf; }
    static void* None(void*) { return nullptr; }
    static void Pair(void* pairing)
    {
        ++g_pairCalls;
        if (g_newEntry) *reinterpret_cast<void**>(static_cast<uint8_t*>(pairing) + 0x10) = g_newEntry;
    }
    static void Handler(void* entry, int type, float value)
    {
        ++g_handlerCalls;
        g_handlerEntry = entry;
        g_handlerType = type;
        g_handlerValue = value;
    }
    static uint8_t* Class() { return g_cls; }
    static uint64_t Update(void* effect, float dt)
    {
        ++g_updateCalls;
        g_updateArg = effect;
        g_updateDt = dt;
        return 0x77;
    }
    static uint64_t Creator(void* effect, void*, void*, void*)
    {
        ++g_creatorCalls;
        if (g_creatorMakes) *reinterpret_cast<void**>(static_cast<uint8_t*>(effect) + 0x60) = g_creatorMakes;
        return 0x1234;
    }
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const handlerAt = game.base + 0x6554600;
    uint8_t* const startAt = game.base + 0x69A9574;

    // Discovery only (nothing written): the addresses the install will use.
    StarlightFixInfo d{};
    const bool discovered = StarlightFixDiscover(game, &d);
    Check(discovered, "starlight: discovery finds the pawn-arrival handler, the Light effect's code and the player pointer");
    if (discovered) {
        Check(d.handler == handlerAt && d.remove == game.base + 0x69A9840 && d.refresh == game.base + 0x69A9250 &&
                  d.destroy == game.base + 0x69A9720 && d.create == game.base + 0x69A9330,
              "starlight: handler exe+0x6554600, remove 0x69A9840, refresh 0x69A9250, destroy 0x69A9720, creator 0x69A9330");
        Check(d.startSite == startAt && d.stopSite == game.base + 0x69A97E7 && d.sendStart == game.base + 0x6928700 &&
                  d.sendStop == game.base + 0x6928420,
              "starlight: start site 0x69A9574 (sender 0x6928700), stop site 0x69A97E7 (sender 0x6928420)");
        Check(d.startHandler == game.base + 0x4773A70 && d.stopHandler == game.base + 0x4774690 &&
                  reinterpret_cast<const uint8_t*>(d.name) == game.base + 0x8688338 && strcmp(d.name, "Start_Light_Effect") == 0,
              "starlight: handlers exe+0x4773A70 / 0x4774690, name \"Start_Light_Effect\" exe+0x8688338");
        Check(reinterpret_cast<const uint8_t*>(d.vtable) == game.base + 0x86882B8 &&
                  reinterpret_cast<const uint8_t*>(d.player) == game.base + 0x941F708,
              "starlight: LightEffect vtable exe+0x86882B8, player pointer exe+0x941F708");
        Check(d.pair == game.base + 0x6587130 && d.pawnClass == game.base + 0x46B6FA0,
              "starlight others: pawn creation exe+0x6587130 (pairing slot 1), the start handler's pawn class exe+0x46B6FA0");
        Check(reinterpret_cast<const uint8_t*>(d.actorVt) == game.base + 0x86175D8 &&
                  reinterpret_cast<const uint8_t*>(d.characterVt) == game.base + 0x8649520 &&
                  reinterpret_cast<const uint8_t*>(d.creatureVt) == game.base + 0x8624380,
              "starlight others: Actor / Character / Creature tables exe+0x86175D8 / 0x8649520 / 0x8624380 (RTTI)");
    }

    // Fail closed, before the real install: the change is made in this mapped copy, then put back.
    uint8_t handlerBefore[5];
    memcpy(handlerBefore, handlerAt, sizeof handlerBefore);
    {
        // the start command's type 7 -> 8 (C7 84 24 ?? ?? ?? ?? 07: the byte at +44)
        const uint8_t orig[1] = {startAt[44]}, changed[1] = {8};
        const bool setUp = orig[0] == 7 && WriteCode(startAt + 44, changed);
        Check(setUp, "starlight: test set-up, the start command's type changed");
        if (setUp) {
            StarlightFixInfo x{};
            const bool found = StarlightFixDiscover(game, &x);
            const bool refused = !ApplyStarlightWorldChangeFix();
            WriteCode(startAt + 44, orig);
            Check(!found && refused && memcmp(handlerAt, handlerBefore, sizeof handlerBefore) == 0 && !StarlightWorldChangeFixState(nullptr, nullptr) &&
                      LogContains("[starlight] the Light effect's commands not found (changed by an update or by another mod): fix not installed"),
                  "starlight: a changed start command: not installed, nothing written, one log line");
        }
    }
    {
        // another program's entry jump at the handler (its first byte E9): the search no longer matches
        const uint8_t orig[1] = {handlerAt[0]}, changed[1] = {0xE9};
        const bool setUp = WriteCode(handlerAt, changed);
        Check(setUp, "starlight: test set-up, the handler's first byte changed to a jump");
        if (setUp) {
            StarlightFixInfo x{};
            const bool found = StarlightFixDiscover(game, &x);
            const bool refused = !ApplyStarlightWorldChangeFix();
            const bool untouched = handlerAt[0] == 0xE9 && memcmp(handlerAt + 1, handlerBefore + 1, 4) == 0;
            WriteCode(handlerAt, orig);
            Check(!found && refused && untouched && !StarlightWorldChangeFixState(nullptr, nullptr) &&
                      LogContains("[starlight] the pawn-arrival handler not found (changed by an update or by another mod): fix not installed"),
                  "starlight: a jump at the handler's entry (another mod's hook): not installed, nothing written, one log line");
        }
    }
    Check(memcmp(handlerAt, handlerBefore, sizeof handlerBefore) == 0, "starlight: the handler's first bytes are back as the exe has them");
    uint8_t* const pairAt = game.base + 0x6587130;
    uint8_t pairBefore[7];
    memcpy(pairBefore, pairAt, sizeof pairBefore);
    {
        // another program's entry jump at the pawn creation: the player's part is still found, the other characters' is not
        const uint8_t orig[1] = {pairAt[0]}, changed[1] = {0xE9};
        const bool setUp = WriteCode(pairAt, changed);
        Check(setUp, "starlight others: test set-up, the pawn creation's first byte changed to a jump");
        if (setUp) {
            StarlightFixInfo x{};
            const char* why = "";
            const bool found = StarlightFixDiscover(game, &x, &why);
            WriteCode(pairAt, orig);
            Check(found && x.handler == handlerAt && !x.pair &&
                      strcmp(why, "the pawn creation not found (changed by an update or by another mod)") == 0,
                  "starlight others: a jump at the pawn creation (another mod's hook): the player's part found, the other characters' not (why given)");
        }
    }
    Check(memcmp(pairAt, pairBefore, sizeof pairBefore) == 0, "starlight others: the pawn creation's first bytes are back as the exe has them");

    Check(ApplyStarlightWorldChangeFix(), "starlight fix installed");
    StarlightFixInfo s{};
    StarlightFixCounters c{};
    if (!Installed(StarlightWorldChangeFixState(&s, &c), "StarlightWorldChangeFix (Light sent again after a world change)")) return;
    Check(s.handler == handlerAt && s.handler[0] == 0xE9, "starlight: the handler's entry is a jump");
    const uint8_t* const stub = s.handler + 5 + *reinterpret_cast<const int32_t*>(s.handler + 1);
    Check(stub == s.trampoline + 32, "starlight: the entry jump goes to the fix's stub");
    Check(memcmp(s.trampoline, handlerBefore, 5) == 0, "starlight: the trampoline starts with the handler's own first 5 bytes");
    Check(*reinterpret_cast<uint8_t* const*>(s.trampoline + 5 + 6) == s.handler + 5, "starlight: the trampoline jumps back to exe+0x6554605");
    Check(ApplyStarlightWorldChangeFix(), "starlight: second installation finds the fix in place");
    Check(s.pair == pairAt && s.pairHook && s.pairTrampoline && s.startGuard && pairAt[0] == 0xE9 && pairAt[5] == 0x90 && pairAt[6] == 0x90,
          "starlight others: the pawn creation's entry is a jump (+2 nops), the part is installed");
    Check(pairAt + 5 + *reinterpret_cast<const int32_t*>(pairAt + 1) == s.pairTrampoline + 32 &&
              memcmp(s.pairTrampoline, pairBefore, 7) == 0 && *reinterpret_cast<uint8_t* const*>(s.pairTrampoline + 7 + 6) == pairAt + 7,
          "starlight others: jump to the stub; the trampoline holds the first 7 bytes and jumps back to exe+0x6587137");
    Check(LogContains("[starlight] other characters: pawn creation exe+0x6587130 (pairing slot 1)"), "starlight others: the install line");
    {
        uint8_t* const cr = game.base + 0x69A9330;
        const uint8_t crOrig[7] = {0x40, 0x53, 0x55, 0x56, 0x57, 0x41, 0x56};
        Check(s.creatorHook && s.creatorTrampoline && cr[0] == 0xE9 && cr[5] == 0x90 && cr[6] == 0x90 &&
                  cr + 5 + *reinterpret_cast<const int32_t*>(cr + 1) == s.creatorTrampoline + 32 && memcmp(s.creatorTrampoline, crOrig, 7) == 0 &&
                  *reinterpret_cast<uint8_t* const*>(s.creatorTrampoline + 7 + 6) == cr + 7,
              "starlight others: the creator's entry (exe+0x69A9330) jumps to its stub; the trampoline holds its 7 bytes and jumps back");
    }
    Check(s.update == game.base + 0x69A9970 && s.updateSlot == const_cast<void**>(&s.vtable[2]) && s.updateHook && *s.updateSlot == s.updateHook,
          "starlight others: LightEffect's table slot 2 (the update, exe+0x69A9970) now holds the fix's update hook");

    // The hook with fakes (the game's handler and senders are not run here).
    static void* playerSlot = nullptr;
    StarlightFixTestRedirect(reinterpret_cast<void*>(&Fakes::Game), reinterpret_cast<void*>(&Fakes::Start),
                             reinterpret_cast<void*>(&Fakes::Stop), &playerSlot);
    StarlightFixTestOnOt(1);
    static void* pairVt[1] = {reinterpret_cast<void*>(&Fakes::Paired)};
    static void* mtVt[3] = {reinterpret_cast<void*>(&Fakes::None), reinterpret_cast<void*>(&Fakes::None), reinterpret_cast<void*>(&Fakes::List)};
    static void* srcVt[2] = {reinterpret_cast<void*>(&Fakes::None), reinterpret_cast<void*>(&Fakes::Ref)};
    alignas(16) static uint8_t player[0x200], other[0x200];
    *reinterpret_cast<void**>(player + 0x38) = pairVt;
    *reinterpret_cast<void**>(player + 0x178) = mtVt;
    static void* source[1] = {srcVt};
    static uint64_t lightObj[4];
    static const void* otherVt[1] = {nullptr};
    alignas(16) static uint8_t light1[0x80], light2[0x80], notLight[0x80], ended[0x80];
    auto makeEffect = [&](uint8_t* e, const void* vt, uint8_t ending, float mag, bool hasLight) {
        memset(e, 0, 0x80);
        *reinterpret_cast<const void**>(e) = vt;
        e[0x21] = ending;
        *reinterpret_cast<float*>(e + 0x28) = mag;
        *reinterpret_cast<void**>(e + 0x30) = source;
        *reinterpret_cast<void**>(e + 0x60) = hasLight ? lightObj : nullptr;
    };
    makeEffect(light1, s.vtable, 0, 20.0f, true);    // the one holding the light
    makeEffect(light2, s.vtable, 0, 10.0f, false);   // a weaker Light effect: no light of its own
    makeEffect(notLight, otherVt, 0, 5.0f, true);    // another effect class
    makeEffect(ended, s.vtable, 1, 30.0f, true);     // ending
    struct Node { void* effect; Node* next; };
    static Node n4{ended, nullptr}, n3{notLight, &n4}, n2{light2, &n3}, n1{light1, &n2};
    g_listHead = &n1;
    g_refOf = player;
    using HookFn = void (*)(void*, void*, void*, void*);
    const auto hook = reinterpret_cast<HookFn>(s.hook);

    playerSlot = player;
    void* msgPlayer = player;
    void* msgOther = other;
    hook(&msgPlayer, reinterpret_cast<void*>(2), reinterpret_cast<void*>(3), reinterpret_cast<void*>(4));
    Check(g_gameCalls == 1 && g_gameArgs[0] == &msgPlayer && g_gameArgs[1] == reinterpret_cast<void*>(2) &&
              g_gameArgs[2] == reinterpret_cast<void*>(3) && g_gameArgs[3] == reinterpret_cast<void*>(4),
          "starlight: the game's handler runs once with the same arguments");
    Check(g_sent.size() == 2 && g_sent[0].kind == 0 && g_sent[1].kind == 1, "starlight: the player's arrival: one stop, then one start");
    if (g_sent.size() == 2) {
        Check(g_sent[0].ref == player && g_sent[1].ref == player && g_sent[0].name == s.name && g_sent[1].name == s.name &&
                  g_sent[0].handler == s.stopHandler && g_sent[1].handler == s.startHandler && g_sent[0].type == 7 && g_sent[1].type == 7 &&
                  g_sent[1].value == 20.0f,
              "starlight: to the player, the game's name and handlers, type 7, the magnitude of the effect holding the light");
    }
    g_sent.clear();

    hook(&msgOther, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 2 && g_sent.empty(), "starlight: another pawn's arrival: the game's handler only");
    playerSlot = nullptr;
    void* msgNull = nullptr;
    hook(&msgNull, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 3 && g_sent.empty(), "starlight: no reference / no player: the game's handler only");
    playerSlot = player;

    SetStarlightWorldChangeFixEnabled(false);
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 4 && g_sent.empty(), "starlight: switched off: nothing sent");
    SetStarlightWorldChangeFixEnabled(true);

    g_paired = false;
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 5 && g_sent.empty(), "starlight: the player without a pairing: nothing sent (as the game checks)");
    g_paired = true;

    StarlightFixTestOnOt(0);
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 6 && g_sent.empty(), "starlight: off the OblivionThread: nothing sent, counted");
    StarlightFixTestOnOt(1);

    *reinterpret_cast<void**>(light1 + 0x60) = nullptr;  // no Light effect holds a light
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 7 && g_sent.empty(), "starlight: no running Light effect with a light: nothing sent");
    *reinterpret_cast<void**>(light1 + 0x60) = lightObj;

    static Node empty{nullptr, nullptr};
    g_listHead = &empty;
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    Check(g_gameCalls == 8 && g_sent.empty(), "starlight: an empty effect list: nothing sent");
    g_listHead = &n1;

    StarlightWorldChangeFixState(&s, &c);
    Check(c.arrivals == 5 && c.withLight == 2 && c.resent == 1 && c.unpaired == 1 && c.offOt == 1,
          "starlight: counters: 5 player arrivals, 2 with a Light effect, 1 sent again, 1 without a pairing, 1 off the OblivionThread");
    Check(LogContains("[starlight] the player's pawn arrived after a world change: Light sent again (1 effect(s), magnitude 20.0)"),
          "starlight: the event line names the effect count and the magnitude");
    LogStarlightWorldChangeFixStats();
    Check(LogContains("[starlight] the player's pawn arrived after a world change 5 time(s), 2 with a Light effect; Light sent again 1 time(s), 1 not (no pairing); 1 arrival(s) off the OblivionThread (nothing done)"),
          "starlight: the stats line gives the counts");

    // review rev58: a second arrival right after a send sends nothing (the first start's entry is not on the pawn yet);
    // once the last send is long ago it sends again.
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    StarlightWorldChangeFixState(&s, &c);
    Check(g_gameCalls == 9 && g_sent.empty() && c.repeats == 1 && c.resent == 1,
          "starlight: a second player arrival within 2 s of a send: nothing sent, counted as a repeat");
    Check(LogContains("[starlight] the player's pawn arrived again "), "starlight: the repeat is logged");
    StarlightFixTestForgetLastSend();
    hook(&msgPlayer, nullptr, nullptr, nullptr);
    StarlightWorldChangeFixState(&s, &c);
    Check(g_gameCalls == 10 && g_sent.size() == 2 && g_sent[0].kind == 0 && g_sent[1].kind == 1 && c.resent == 2 && c.repeats == 1,
          "starlight: an arrival long after the last send: stop and start again");
    g_sent.clear();
    LogStarlightWorldChangeFixStats();
    Check(LogContains("1 arrival(s) off the OblivionThread (nothing done); 1 repeated arrival(s) within 2 s of a send (not sent again)"),
          "starlight: the stats line counts the repeats");

    // ---- other characters (fix58npc; review fix58rev2: held starts M2, carried path log-only S1, capped lines S4) ----
    StarlightFixTestRedirectOthers(reinterpret_cast<void*>(&Fakes::Pair), reinterpret_cast<void*>(&Fakes::Handler),
                                   reinterpret_cast<void*>(&Fakes::Class), reinterpret_cast<void*>(&Fakes::Creator),
                                   reinterpret_cast<void*>(&Fakes::Update));
    StarlightFixTestClearHeld();
    alignas(16) static uint8_t npc[0x200], pc[0x200], thing[0x200];
    static uint64_t entryObj[4];
    auto makeChar = [&](uint8_t* a, const void* vt, uint32_t id) {
        memset(a, 0, 0x200);
        *reinterpret_cast<const void**>(a) = vt;
        *reinterpret_cast<uint32_t*>(a + 0x10) = id;
        *reinterpret_cast<void**>(a + 0x38) = pairVt;
        *reinterpret_cast<void**>(a + 0x178) = mtVt;
    };
    makeChar(npc, s.creatureVt, 0xFF000ABC);
    makeChar(pc, game.base + 0x861CBA0, 0x14);  // PlayerCharacter's own table: not one of the three
    makeChar(thing, otherVt, 0x1234);
    g_refOf = npc;
    g_newEntry = entryObj;
    g_sent.clear();
    using PairHookFn = void (*)(void*);
    const auto pairHook = reinterpret_cast<PairHookFn>(s.pairHook);
    using UpdateHookFn = uint64_t (*)(void*, float);
    const auto update = reinterpret_cast<UpdateHookFn>(s.updateHook);
    auto again = [&](uint8_t* a) { *reinterpret_cast<void**>(a + 0x48) = nullptr; pairHook(a + 0x38); };
    auto counters = [&]() { StarlightWorldChangeFixState(&s, &c); };

    // A new pawn while the pairing test is false (as at a door): held, nothing sent; handed over by the effect's update
    // once the test is true.
    g_paired = false;
    pairHook(npc + 0x38);
    counters();
    Check(g_pairCalls == 1 && *reinterpret_cast<void**>(npc + 0x48) == entryObj && g_sent.empty() && c.pairs == 1 && c.pairsLit == 1 && c.held == 1,
          "starlight others: a new entry, pairing test false: the game's creation ran once, the start is held (nothing sent)");
    Check(LogContains("[starlight] a character's pawn was made again while its Light effect runs (reference FF000ABC): its Light start is held until the character is loaded"),
          "starlight others: the held line");
    uint64_t ur = update(light1, 0.016f);
    Check(ur == 0x77 && g_updateCalls == 1 && g_updateArg == light1 && g_updateDt == 0.016f && g_sent.empty(),
          "starlight others: the effect's update with the test still false: the game's update runs (same arguments, its result), nothing sent");
    g_paired = true;
    update(light1, 0.016f);
    counters();
    Check(g_updateCalls == 2 && g_sent.size() == 1 && g_sent[0].kind == 1 && g_sent[0].ref == npc && g_sent[0].name == s.name &&
              g_sent[0].handler == s.startGuard && g_sent[0].type == 7 && g_sent[0].value == 20.0f && c.heldHanded == 1,
          "starlight others: the update with the test true: one start (no stop), type 7, magnitude 20, through the guard");
    Check(LogContains("[starlight] a held Light start handed to the sender (reference FF000ABC, magnitude 20.0)"), "starlight others: the handed line");
    g_sent.clear();
    update(light1, 0.016f);
    Check(g_sent.empty(), "starlight others: the next update: nothing (handed once)");
    update(light2, 0.016f);
    Check(g_sent.empty(), "starlight others: an update of an effect with no light: nothing");

    // A new pawn whose test is already true: handed over at once.
    again(npc);
    counters();
    Check(g_sent.size() == 1 && g_sent[0].handler == s.startGuard && c.handedNow == 1, "starlight others: test already true: handed over at once");
    g_sent.clear();

    // Nothing for: an entry there before the call, no entry made, the player, a non-character, no lit effect, switched off,
    // off the OblivionThread.
    pairHook(npc + 0x38);
    *reinterpret_cast<void**>(npc + 0x48) = nullptr;
    g_newEntry = nullptr;
    pairHook(npc + 0x38);
    g_newEntry = entryObj;
    g_refOf = pc;
    again(pc);
    g_refOf = player;
    *reinterpret_cast<const void**>(player) = s.characterVt;  // even with a character table, the player pointer is not 'other'
    again(player);
    *reinterpret_cast<const void**>(player) = nullptr;
    g_refOf = thing;
    again(thing);
    g_refOf = npc;
    *reinterpret_cast<void**>(light1 + 0x60) = nullptr;
    again(npc);
    *reinterpret_cast<void**>(light1 + 0x60) = lightObj;
    SetStarlightWorldChangeFixEnabled(false);
    again(npc);
    SetStarlightWorldChangeFixEnabled(true);
    StarlightFixTestOnOt(0);
    again(npc);
    StarlightFixTestOnOt(1);
    counters();
    Check(g_sent.empty() && c.held == 1 && c.pairs == 4 && c.pairsLit == 2 && c.pairOffOt == 1,
          "starlight others: nothing for an existing entry, no new entry, the player, a non-character, no lit effect, switched off, off the OT");

    // Held starts that must not be handed over (review R2-1: the game does not update an ending effect, so an ended effect's
    // held start just stays): (a) a light made again at that address (the creator, any character) clears it, so it is never
    // handed over for the new light; (b) the 60 s sweep on any Light effect's update; (c) the age before the pairing test.
    static uint64_t newLight[2];
    using CreatorHookFn = uint64_t (*)(void*, void*, void*, void*);
    const auto creator = reinterpret_cast<CreatorHookFn>(s.creatorHook);
    g_paired = false;
    again(npc);  // held for light1's light (lightObj); the effect then ends and is no longer updated
    *reinterpret_cast<void**>(light1 + 0x60) = nullptr;  // its light freed ...
    g_creatorMakes = lightObj;                           // ... and a new light made at the same address
    g_refOf = thing;                                     // for any reference (here not even a character)
    creator(light1, nullptr, nullptr, nullptr);
    g_refOf = npc;
    g_creatorMakes = nullptr;
    g_paired = true;
    update(light1, 0.016f);
    counters();
    Check(g_sent.empty() && c.heldStale == 1 && g_creatorCalls == 1,
          "starlight others: a light made again at a held start's address: that start cleared, never handed over for the new light");
    g_paired = false;
    again(npc);
    StarlightFixTestOthersClock(61000);
    update(light2, 0.016f);  // another effect's update (no light): the sweep still runs
    StarlightFixTestOthersClock(0);
    g_paired = true;
    update(light1, 0.016f);
    counters();
    Check(g_sent.empty() && c.heldExpired == 1, "starlight others: 60 s with the test false: swept on any update, nothing sent");
    g_paired = false;
    again(npc);
    StarlightFixTestOthersClock(59500);
    update(light2, 0.016f);  // a sweep at 59.5 s: not old enough yet
    g_paired = true;
    StarlightFixTestOthersClock(60200);  // 0.7 s later (no sweep): the entry's own age check before the test
    update(light1, 0.016f);
    StarlightFixTestOthersClock(0);
    counters();
    Check(g_sent.empty() && c.heldExpired == 2, "starlight others: older than 60 s when the test turns true: dropped, not handed over late");
    g_paired = false;
    again(npc);
    *reinterpret_cast<void**>(npc + 0x48) = nullptr;
    g_paired = true;
    update(light1, 0.016f);
    counters();
    Check(g_sent.empty() && c.heldDropped == 1, "starlight others: the character's entry gone: dropped, nothing sent");
    g_paired = false;
    again(npc);
    g_refOf = thing;  // the light now read back as another reference's
    g_paired = true;
    update(light1, 0.016f);
    g_refOf = npc;
    counters();
    Check(g_sent.empty() && c.heldDropped == 2, "starlight others: the light's effect names another reference: dropped, nothing sent");

    // The creator: a light made while the entry exists and the test is false: held, handed over by the update; with the
    // test true the creator sent it (counted, an older held start of that character dropped).
    g_creatorMakes = newLight;
    *reinterpret_cast<void**>(npc + 0x48) = entryObj;
    *reinterpret_cast<void**>(light1 + 0x60) = nullptr;
    g_paired = false;
    const uint64_t cr1 = creator(light1, nullptr, nullptr, nullptr);
    counters();
    Check(g_creatorCalls == 2 && cr1 == 0x1234 && g_sent.empty() && c.createHeld == 1,
          "starlight others: creator made the light, entry there, test false: held (the game's result returned)");
    Check(LogContains("[starlight] a Light effect began on a character while its pawn was being made (reference FF000ABC): its Light start is held"),
          "starlight others: the creator's held line");
    g_paired = true;
    update(light1, 0.016f);
    Check(g_sent.size() == 1 && g_sent[0].handler == s.startGuard && g_sent[0].ref == npc, "starlight others: creator's held start handed over by the update");
    g_sent.clear();
    auto creatorAgain = [&]() { *reinterpret_cast<void**>(light1 + 0x60) = nullptr; creator(light1, nullptr, nullptr, nullptr); };
    g_paired = false;
    again(npc);  // a held start for the npc (light newLight)
    g_paired = true;
    creatorAgain();
    update(light1, 0.016f);
    counters();
    Check(g_sent.empty() && c.createPaired == 1,
          "starlight others: creator with the test true (the game sent it): nothing added, the character's older held start dropped");
    g_paired = false;
    creator(light1, nullptr, nullptr, nullptr);  // the light was there before the call
    *reinterpret_cast<void**>(npc + 0x48) = nullptr;
    creatorAgain();  // no entry yet
    *reinterpret_cast<void**>(npc + 0x48) = entryObj;
    g_creatorMakes = nullptr;
    creatorAgain();  // no light made
    g_creatorMakes = newLight;
    g_refOf = player;
    *reinterpret_cast<void**>(player + 0x48) = entryObj;
    creatorAgain();
    g_refOf = thing;
    *reinterpret_cast<void**>(thing + 0x48) = entryObj;
    creatorAgain();
    g_refOf = npc;
    SetStarlightWorldChangeFixEnabled(false);
    creatorAgain();
    SetStarlightWorldChangeFixEnabled(true);
    StarlightFixTestOnOt(0);
    creatorAgain();
    StarlightFixTestOnOt(1);
    g_paired = true;
    update(light1, 0.016f);
    counters();
    Check(g_sent.empty() && c.createHeld == 1 && g_creatorCalls == 10,
          "starlight others: creator: nothing held for a light there before, no entry, no light made, the player, a non-character, off, off the OT");
    g_creatorMakes = nullptr;
    *reinterpret_cast<void**>(light1 + 0x60) = lightObj;

    // The guard (game thread): the game's handler only with a pawn of the handler's class.
    using GuardFn = void (*)(void*, int, float);
    const auto guard = reinterpret_cast<GuardFn>(s.startGuard);
    alignas(16) static uint8_t pawn[0x40], pawnCls[0x40], badCls[0x40], gEntry[0x20];
    static const uint8_t* tree[4];
    memset(g_cls, 0, sizeof g_cls);
    *reinterpret_cast<int*>(g_cls + 0x38) = 2;
    tree[2] = g_cls + 0x30;
    *reinterpret_cast<const uint8_t***>(pawnCls + 0x30) = tree;
    *reinterpret_cast<int*>(pawnCls + 0x38) = 3;
    *reinterpret_cast<const uint8_t***>(badCls + 0x30) = tree;
    *reinterpret_cast<int*>(badCls + 0x38) = 1;  // a base class: its tree is shorter
    *reinterpret_cast<void**>(pawn + 0x10) = pawnCls;
    *reinterpret_cast<void**>(gEntry + 8) = pawn;
    guard(gEntry, 7, 17.0f);
    Check(g_handlerCalls == 1 && g_handlerEntry == gEntry && g_handlerType == 7 && g_handlerValue == 17.0f,
          "starlight others: guard: a pawn of the handler's class: the game's handler runs with the same arguments");
    guard(nullptr, 7, 17.0f);
    *reinterpret_cast<void**>(gEntry + 8) = nullptr;
    guard(gEntry, 7, 17.0f);
    *reinterpret_cast<void**>(gEntry + 8) = pawn;
    *reinterpret_cast<void**>(pawn + 0x10) = badCls;
    guard(gEntry, 7, 17.0f);
    tree[2] = nullptr;
    *reinterpret_cast<void**>(pawn + 0x10) = pawnCls;
    guard(gEntry, 7, 17.0f);
    tree[2] = g_cls + 0x30;
    counters();
    Check(g_handlerCalls == 1 && c.guardRan == 1 && c.guardSkipped == 4,
          "starlight others: guard: no entry, no pawn, a pawn of another class (short tree / other branch): the handler does not run");

    // A carried non-player pawn (review fix58rev2 S1): logged only, nothing sent.
    void* msgNpc = npc;
    hook(&msgNpc, nullptr, nullptr, nullptr);
    void* msgThing = thing;
    hook(&msgThing, nullptr, nullptr, nullptr);
    counters();
    Check(g_sent.empty() && c.npcArrivals == 1, "starlight others: a carried non-player character with Light: nothing sent, counted; a non-character: nothing");
    Check(LogContains("[starlight] a non-player character's pawn was carried through a world change with its Light effect running (reference FF000ABC): Light not re-sent"),
          "starlight others: the carried line");

    // A full held table (17 characters for 16 slots): the oldest is dropped, counted.
    alignas(16) static uint8_t many[17][0x200];
    g_paired = false;
    for (int k = 0; k < 17; ++k) {
        makeChar(many[k], s.characterVt, 0xFF100000u + k);
        g_refOf = many[k];
        again(many[k]);
    }
    g_refOf = npc;
    g_paired = true;
    counters();
    Check(c.heldDropped == 3 && g_sent.empty(), "starlight others: a full table: the oldest held start dropped, counted");
    StarlightFixTestClearHeld();

    // The event lines are capped at 20; the stats line keeps counting.
    LogStarlightOthersStats();
    Check(LogContains("[starlight] other characters: 27 pawn(s) made, 25 with a running Light effect (1 off the OblivionThread); starts held 25 (1 from "
                      "the creator; it sent 1 itself), handed to the sender 2 when the character was loaded + 1 at once; held ones dropped: 2 light "
                      "made again, 2 after 60 s, 3 other; 1 carried non-player pawn(s) with Light (logged only); on the game thread 1 start(s) "
                      "handled, 4 without"),
          "starlight others: the stats line");
    Check(LogContains("[starlight] other characters: 20 event lines written, further ones are not"), "starlight others: the event lines stop at 20");

    // put the real addresses back (the install stays in this mapped copy)
    StarlightFixTestRedirectOthers(s.pairTrampoline, s.startHandler, s.pawnClass, s.creatorTrampoline, s.update);
    g_newEntry = nullptr;
    g_paired = true;
    StarlightFixTestOnOt(-1);
}

}  // namespace starlight
