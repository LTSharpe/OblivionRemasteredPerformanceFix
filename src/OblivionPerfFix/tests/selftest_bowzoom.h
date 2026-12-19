// BowZoomReturnFix self-test, included by selftest.cpp: discovery on the mapped exe (build 19115871: the camera update's
// finished-transition field of view store at exe+0x489E7C8, current +0x2480, target +0x2AF0), fail closed (another
// branch distance after the store; offsets that are not laid out as known), the install (the store becomes `call stub`
// + a 3-byte nop, the branch and the apply call after it untouched), then the stub run from our own machine code that
// sets rdi, xmm7 and the comparison's flags as the game does: with the fix on and "above" (the target has its own field
// of view) nothing is stored and the flags come back as they went in; "not above" stores as the game does; switched
// off it always stores; the flags are kept in every case.
#pragma once
namespace bowzoom {

// int Caller(uint8_t* camera, float value, int above, void* stub): rdi = camera, xmm7 = value, flags of `cmp above,0`,
// call stub; returns whether "above" is still set afterwards.
static const uint8_t kCaller[] = {
    0x57,                                // push rdi
    0x48, 0x83, 0xEC, 0x30,              // sub rsp,30h
    0x0F, 0x29, 0x7C, 0x24, 0x20,        // movaps [rsp+20h],xmm7
    0x48, 0x8B, 0xF9,                    // mov rdi,rcx
    0x0F, 0x28, 0xF9,                    // movaps xmm7,xmm1
    0x41, 0x83, 0xF8, 0x00,              // cmp r8d,0
    0x41, 0xFF, 0xD1,                    // call r9
    0x0F, 0x97, 0xC0,                    // seta al
    0x0F, 0xB6, 0xC0,                    // movzx eax,al
    0x0F, 0x28, 0x7C, 0x24, 0x20,        // movaps xmm7,[rsp+20h]
    0x48, 0x83, 0xC4, 0x30,              // add rsp,30h
    0x5F,                                // pop rdi
    0xC3,                                // ret
};
using CallerFn = int (*)(uint8_t* camera, float value, int above, void* stub);

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* store = nullptr;
    uint32_t fov = 0, target = 0;
    const char* why = "";
    const bool found = BowZoomReturnDiscover(game, &store, &fov, &target, &why);
    Check(found && store == game.base + 0x489E7C8 && fov == 0x2480 && target == 0x2AF0,
          "bowzoom: the finished-transition field of view store at exe+0x489E7C8 (current +0x2480, target +0x2AF0)");
    if (!found) {
        Installed(false, "BowZoomReturnFix (the bow's zoom eases back out)");
        return;
    }
    uint8_t before[18];
    memcpy(before, store, sizeof before);
    BowZoomReturnInfo none{};
    {
        uint8_t* const b = store + 9;  // ja +8 -> ja +9
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x09};
        const bool setUp = orig[0] == 0x08 && b[-1] == 0x77 && WriteCode(b, changed);
        Check(setUp, "bowzoom: test set-up, the branch after the store changed");
        if (setUp) {
            const bool refused = !ApplyBowZoomReturnFix();
            WriteCode(b, orig);
            Check(refused && memcmp(store, before, sizeof before) == 0 && !BowZoomReturnFixInfo(&none) &&
                      LogContains("[bowzoom] the camera update's finished-transition field of view store was not found: BowZoomReturnFix not installed"),
                  "bowzoom: another branch after the store: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = store - 22 + 4;  // addss xmm7,[rdi+2484h] -> [rdi+2488h]: not right after the field of view
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x88};
        const bool setUp = orig[0] == 0x84 && WriteCode(b, changed);
        Check(setUp, "bowzoom: test set-up, the offset field moved");
        if (setUp) {
            const bool refused = !ApplyBowZoomReturnFix();
            WriteCode(b, orig);
            Check(refused && memcmp(store, before, sizeof before) == 0 &&
                      LogContains("[bowzoom] the camera settings' field of view offsets are not laid out as known"),
                  "bowzoom: offsets not laid out as known: not installed, nothing written, one log line");
        }
    }

    Check(ApplyBowZoomReturnFix(), "bow zoom return fix installed");
    BowZoomReturnInfo bi{};
    if (!Installed(BowZoomReturnFixInfo(&bi), "BowZoomReturnFix (the bow's zoom eases back out)")) return;
    Check(bi.site == store && store[0] == 0xE8 && RipTarget(store, 1, 5) == bi.stub && store[5] == 0x0F && store[6] == 0x1F &&
              store[7] == 0x00 && memcmp(store + 8, before + 8, 10) == 0,
          "bowzoom: the store is `call stub` + a 3-byte nop; the branch and the apply call after it are untouched");
    Check(memcmp(bi.stub + 18, before, 8) == 0 && memcmp(bi.stub + 44, before, 8) == 0 && bi.stub[0] == 0x9C && bi.stub[15] == 0x9D &&
              bi.stub[16] == 0x77 && bi.stub[17] == 0x09 && bi.stub[13] == 0x74 && bi.stub[14] == 0x1C &&
              RipTarget(bi.stub + 2, 3, 7) == bi.stub + 56 && RipTarget(bi.stub + 29, 3, 7) == bi.stub + 56 &&
              *reinterpret_cast<void* const*>(bi.stub + 56) == bi.shared,
          "bowzoom: the stub holds the game's store twice, saves the flags around its own tests and reads its switch through the slot");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(bi.stub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "bowzoom: the stub is execute-read");
    Check(ApplyBowZoomReturnFix() && RipTarget(store, 1, 5) == bi.stub, "bowzoom: second installation finds the fix in place");

    // the stub run from our own code
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    static uint8_t camera[0x3000];
    Check(code != nullptr, "bowzoom: test set-up, memory for the caller");
    if (!code) return;
    memcpy(code, kCaller, sizeof kCaller);
    FlushInstructionCache(GetCurrentProcess(), code, sizeof kCaller);
    const CallerFn caller = reinterpret_cast<CallerFn>(code);
    const auto field = [&] { float f; memcpy(&f, camera + fov, 4); return f; };
    const auto set = [&](float f) { memset(camera, 0, sizeof camera); memcpy(camera + fov, &f, 4); };
    const auto info = [] { BowZoomReturnInfo i{}; BowZoomReturnFixInfo(&i); return i; };
    const auto others = [&] {  // nothing but the field is written
        for (size_t i = 0; i < sizeof camera; ++i)
            if ((i < fov || i >= fov + 4) && camera[i]) return false;
        return true;
    };

    SetBowZoomReturnFixEnabled(true);
    const uint64_t kept0 = info().kept;
    set(50.0f);
    const int a1 = caller(camera, 75.0f, 1, bi.stub);
    Check(a1 == 1 && field() == 50.0f && info().kept == kept0 + 1 && others(),
          "bowzoom: on, the target has its own field of view: nothing stored, the flags kept, counted");
    set(50.0f);
    const int a2 = caller(camera, 75.0f, 0, bi.stub);
    Check(a2 == 0 && field() == 75.0f && info().kept == kept0 + 1 && others(),
          "bowzoom: on, the target has none: the game's store, the flags kept");
    SetBowZoomReturnFixEnabled(false);
    set(50.0f);
    const int a3 = caller(camera, 75.0f, 1, bi.stub);
    set(50.0f);
    const int a4 = caller(camera, 60.0f, 0, bi.stub);
    Check(a3 == 1 && a4 == 0 && field() == 60.0f && info().kept == kept0 + 1 && LogContains("[bowzoom] BowZoomReturnFix off"),
          "bowzoom: switched off: the game's store in both cases, the flags kept, one log line");
    set(50.0f);
    caller(camera, 75.0f, 1, bi.stub);
    Check(field() == 75.0f, "bowzoom: switched off, the target has its own field of view: stored as the game does");
    SetBowZoomReturnFixEnabled(true);
    set(50.0f);
    caller(camera, 75.0f, 1, bi.stub);
    Check(field() == 50.0f && info().kept == kept0 + 2, "bowzoom: switched on again: nothing stored");
    LogBowZoomReturnFixStats();
    Check(LogContains("[bowzoom] the current camera setting kept its own field of view in"), "bowzoom: the stats line");
    VirtualFree(code, 0, MEM_RELEASE);
}

}  // namespace bowzoom
