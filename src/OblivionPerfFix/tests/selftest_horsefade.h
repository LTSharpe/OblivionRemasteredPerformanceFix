// HorseFadeCrashGuard self-test (PR #62 by luisAzcuaga; moved here and extended by our review, 2026-11-29), included
// by selftest.cpp: the discovery on the mapped exe (build 19115871), fail-closed copies (one changed byte in the camera fade or
// another program's entry jump at the reference destructor: not installed, nothing written, one log line), the install (entry
// jump, trampoline), then the guard on a test pointer and a fake destructor: only the remembered horse clears the pointer, the
// arguments and the result pass through, the live switch, and clears off the OblivionThread are counted and logged.
#pragma once
namespace hfade {

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* const fadeAt = game.base + 0x660C347;
    uint8_t* const dtorAt = game.base + 0x65785C0;

    // Discovery only (nothing written): the addresses the install will use.
    HorseFadeGuardInfo d{};
    const bool discovered = HorseFadeGuardDiscover(game, &d);
    Check(discovered, "horsefade: discovery finds the camera fade and the reference destructor");
    if (discovered) {
        Check(d.fade == fadeAt && reinterpret_cast<uint8_t*>(d.faded) == game.base + 0x947FB08 && d.dtor == dtorAt,
              "horsefade: discovery: fade exe+0x660C347, faded-horse pointer exe+0x947FB08, destructor exe+0x65785C0");
    }

    // Fail closed, before the real install: the change is made in this mapped copy, then put back.
    uint8_t dtorBefore[5];
    memcpy(dtorBefore, dtorAt, sizeof dtorBefore);
    {
        // one changed byte in the camera fade (`mov rcx,rbx` 48 8B CB -> 49 8B CB at +8)
        const uint8_t orig[1] = {fadeAt[8]}, changed[1] = {static_cast<uint8_t>(fadeAt[8] ^ 0x01)};
        const bool setUp = WriteCode(fadeAt + 8, changed);
        Check(setUp, "horsefade: test set-up, one byte of the camera fade changed");
        if (setUp) {
            HorseFadeGuardInfo x{};
            const bool found = HorseFadeGuardDiscover(game, &x);
            const bool refused = !ApplyHorseFadeGuard();
            WriteCode(fadeAt + 8, orig);
            Check(!found && refused && memcmp(dtorAt, dtorBefore, sizeof dtorBefore) == 0 && !HorseFadeGuardState(&x, nullptr) &&
                      LogContains("[horsefade] camera fade code not found (changed by an update or by another mod): crash guard not installed"),
                  "horsefade: a changed byte in the camera fade: not installed, nothing written, one log line");
        }
    }
    {
        // another program's entry jump at the reference destructor (its first byte E9): the search no longer matches
        const uint8_t orig[1] = {dtorAt[0]}, changed[1] = {0xE9};
        const bool setUp = WriteCode(dtorAt, changed);
        Check(setUp, "horsefade: test set-up, the destructor's first byte changed to a jump");
        if (setUp) {
            HorseFadeGuardInfo x{};
            const bool found = HorseFadeGuardDiscover(game, &x);
            const bool refused = !ApplyHorseFadeGuard();
            const bool untouched = dtorAt[0] == 0xE9 && memcmp(dtorAt + 1, dtorBefore + 1, 4) == 0;
            WriteCode(dtorAt, orig);
            Check(!found && refused && untouched && !HorseFadeGuardState(&x, nullptr) &&
                      LogContains("[horsefade] reference destructor not found (changed by an update or by another mod): crash guard not installed"),
                  "horsefade: a jump at the destructor's entry (another mod's hook): not installed, nothing written, one log line");
        }
    }
    Check(memcmp(dtorAt, dtorBefore, sizeof dtorBefore) == 0, "horsefade: the destructor's first bytes are back as the exe has them");

    Check(ApplyHorseFadeGuard(), "horse fade crash guard installed");
    HorseFadeGuardInfo hf{};
    uint64_t cleared = 0, offOt = 0;
    if (!Installed(HorseFadeGuardState(&hf, &cleared, &offOt), "HorseFadeCrashGuard (faded-horse pointer guard)")) return;
    Check(hf.fade == fadeAt, "camera fade's horse branch at exe+0x660C347");
    Check(reinterpret_cast<uint8_t*>(hf.faded) == game.base + 0x947FB08, "faded-horse pointer exe+0x947FB08");
    Check(hf.dtor == dtorAt, "TESObjectREFR destructor at exe+0x65785C0");
    Check(hf.dtor[0] == 0xE9, "the destructor's entry is a jump");
    const uint8_t* const stub = hf.dtor + 5 + *reinterpret_cast<const int32_t*>(hf.dtor + 1);
    Check(stub == hf.trampoline + 32, "the entry jump goes to the guard's stub");
    static const uint8_t first[5] = {0x48, 0x89, 0x5C, 0x24, 0x08};
    Check(memcmp(hf.trampoline, first, 5) == 0, "the trampoline starts with the destructor's own first 5 bytes");
    Check(*reinterpret_cast<uint8_t* const*>(hf.trampoline + 5 + 6) == hf.dtor + 5, "the trampoline jumps back to exe+0x65785C5");
    Check(ApplyHorseFadeGuard(), "second installation finds the guard in place");

    // The guard with a test pointer and a fake destructor (the game's is not run here).
    static void* faded = nullptr;
    static void* lastDestroyed = nullptr;
    static void* lastArgs[3];
    static int destroyed = 0;
    struct Fakes {
        static void* Dtor(void* ref, void* a2, void* a3, void* a4)
        {
            ++destroyed;
            lastDestroyed = ref;
            lastArgs[0] = a2; lastArgs[1] = a3; lastArgs[2] = a4;
            return reinterpret_cast<void*>(0x1234);
        }
    };
    HorseFadeGuardTestRedirect(&faded, reinterpret_cast<void*>(&Fakes::Dtor));
    HorseFadeGuardTestOnOt(1);  // as on the OblivionThread
    using DtorFn = void* (*)(void*, void*, void*, void*);
    const auto guarded = reinterpret_cast<DtorFn>(hf.hook);
    static uintptr_t horse[8], other[8];
    faded = horse;
    void* r = guarded(other, reinterpret_cast<void*>(2), reinterpret_cast<void*>(3), reinterpret_cast<void*>(4));
    Check(faded == horse && destroyed == 1 && lastDestroyed == other, "another reference destroyed: the faded horse is kept");
    Check(r == reinterpret_cast<void*>(0x1234) && lastArgs[0] == reinterpret_cast<void*>(2) &&
              lastArgs[1] == reinterpret_cast<void*>(3) && lastArgs[2] == reinterpret_cast<void*>(4),
          "the game's destructor gets the same arguments and its result is returned");
    SetHorseFadeGuardEnabled(false);
    guarded(horse, nullptr, nullptr, nullptr);
    Check(faded == horse && destroyed == 2, "switched off: the pointer is left as the game leaves it");
    SetHorseFadeGuardEnabled(true);
    guarded(horse, nullptr, nullptr, nullptr);
    Check(faded == nullptr && destroyed == 3 && lastDestroyed == horse, "the faded horse destroyed: pointer cleared, destructor run");
    guarded(horse, nullptr, nullptr, nullptr);
    Check(faded == nullptr && destroyed == 4, "nothing faded: the destructor runs as before");
    guarded(nullptr, nullptr, nullptr, nullptr);
    Check(destroyed == 5, "a null reference passes through");
    HorseFadeGuardState(&hf, &cleared, &offOt);
    Check(cleared == 1 && offOt == 0, "one clear counted, on the OblivionThread");

    // Off the OblivionThread: the clear is the same and is counted (forced, then this test thread as it is: not named so).
    HorseFadeGuardTestOnOt(0);
    faded = horse;
    guarded(other, nullptr, nullptr, nullptr);
    HorseFadeGuardState(&hf, &cleared, &offOt);
    Check(faded == horse && cleared == 1 && offOt == 0, "horsefade: off the OblivionThread, no match: nothing counted");
    guarded(horse, nullptr, nullptr, nullptr);
    HorseFadeGuardState(&hf, &cleared, &offOt);
    Check(faded == nullptr && destroyed == 7 && cleared == 2 && offOt == 1, "horsefade: a clear off the OblivionThread is made and counted");
    HorseFadeGuardTestOnOt(-1);
    faded = horse;
    guarded(horse, nullptr, nullptr, nullptr);
    HorseFadeGuardState(&hf, &cleared, &offOt);
    Check(faded == nullptr && cleared == 3 && offOt == 2, "horsefade: the self-test's own thread (not the OblivionThread) counts as off it");
    LogHorseFadeGuardStats();
    Check(LogContains("[horsefade] the camera's faded horse was destroyed before its fade-in: pointer cleared 3 time(s) so far, 2 of them off the OblivionThread"),
          "horsefade: the stats line gives the clears and those off the OblivionThread");
}

}  // namespace hfade
