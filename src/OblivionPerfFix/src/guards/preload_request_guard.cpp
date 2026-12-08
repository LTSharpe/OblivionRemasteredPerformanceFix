// PreloadRequestGuard (issue #67; from the reporter's two crash reports of 2026-12-07, OblivionPerfFix 2.0.0 as an OBSE64
// plugin, build 19115871).
//
// The crash. Both reports: game thread, access violation reading address 8, the same stack both times (321 s and 1287 s
// after start):
//   exe+0x2DC0356   the actor's world getter (exe+0x2DC0350), at its first read: mov eax,[rcx+8] with rcx = 0
//   exe+0x476A8D7   the Unreal-side handler of the old engine's Creature_ / Character_RequestPreloadCreatureOrNPCActor
//                   message (exe+0x476A890; the four send sites exe+0x666CCA2 / 0x666CD0E / 0x6808822 / 0x68088AB name it)
//   exe+0x665A3B1   the pairing command's Execute (exe+0x665A370: skips a cancelled entry, then call [cmd+18h])
//   exe+0x4590FFA <- exe+0x459109F (RunSession) <- our RunSession wrapper <- exe+0x4899E17 (the pre-tick call)
// The handler reads the pairing entry's Unreal actor (getter exe+0xD890E0 = `mov rax,[rcx+8]; ret`), casts it (class
// compare against the entry's class chain), and on "no actor" or "another class" clears rdi and goes on:
//   xor edi,edi; mov rcx,rdi; call world getter; mov rbx,rax; test rax,rax; jz exit
// The world getter is a member function and reads its object at once, so an entry without a (matching) actor crashes
// the game; the `test rax,rax; jz exit` after the call shows the handler means to leave when there is no world. Four
// more handlers pass a failed cast to the same getter (same bytes: exe+0x4769F5D in exe+0x4769F20, exe+0x476A45E in
// Remove_Magic_Shader_Hit_Effect's exe+0x476A410, both followed by a null check; exe+0x4772B10 in Start_Clairvoyance_Effect's
// exe+0x4772A90 and exe+0x5245EE3, without one). No crash report names those; they are left alone here.
// Not reproduced here, and not known whether the stock game can reach it: the entry's actor is null while its create is
// still owed (NpcCreationPacing / CreatePreload hold creates back for frames) or after the actor is gone, so our pacing may
// widen a window the game has anyway (as in #65). The guard does not depend on which.
//
// The guard: the handler's call of the world getter goes to a 34-byte stub near the exe:
//   test rcx,rcx; jz +0C; mov rax,getter; jmp rax          an actor: the game's getter, as before (a tail jump)
//   mov rcx,&skips; lock inc qword [rcx]; xor eax,eax; ret  no actor: "no world"
// so a request for an entry without an actor takes the handler's own exit (exe+0x476AAB8: add rsp,40h; pops; ret) instead
// of crashing: that one preload request is dropped, as the handler itself drops the request of an actor that is in no
// world. Every request with an actor runs the same code as before. Counted and logged ([preloadreq]).
// Found by byte pattern (the handler's first 0x53 bytes, 1 hit); the entry getter's bytes, the world getter's first read
// and the exit's bytes are checked. Written only before game code runs.
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// The handler up to the jz after the world getter's call (exe+0x476A890):
//   push rbx; push rdi; push r14; sub rsp,40h; mov r14,rdx; call entry getter (+0Ch); mov rdi,rax; test rax,rax; jz +3Dh
//   call class (+19h); mov r8,[rdi+10h]; lea r9,[rax+30h]; movsxd rax,[rax+38h]; cmp eax,[r8+38h]; jg +3Dh; mov rcx,rax
//   mov rax,[r8+30h]; cmp [rax+rcx*8],r9; jz +3Fh; xor edi,edi (+3Dh); mov rcx,rdi; call world getter (+42h)
//   mov rbx,rax; test rax,rax; jz exit (+4Dh)
constexpr const char* kHandler =
    "40 53 57 41 56 48 83 EC 40 4C 8B F2 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 47 10 4C 8D 48 30 48 63 "
    "40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 FF 48 8B CF E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 0F 84 "
    "?? ?? ?? ??";
constexpr size_t kEntryGetterCall = 0x0C, kSite = 0x42, kExitJz = 0x4D;
// The entry's actor getter: mov rax,[rcx+8]; ret
constexpr const char* kEntryGetter = "48 8B 41 08 C3";
// The world getter's start: push rbx; sub rsp,20h; mov eax,[rcx+8] (its object read before any check)
constexpr const char* kWorldGetter = "40 53 48 83 EC 20 8B 41 08 48 8B D9";
// The handler's exit: add rsp,40h; pop r14; pop rdi; pop rbx; ret
constexpr const char* kExit = "48 83 C4 40 41 5E 5F 5B C3";

constexpr size_t kStubLen = 34, kStubMem = 64;

struct Counter {
    volatile uint64_t n = 0;
};
alignas(64) Counter g_skips;
uint64_t g_skipsLogged = 0;
PreloadRequestGuardInfo g_state{};  // installed: site != nullptr

size_t BuildStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* target)
{
    static const uint8_t head[] = {0x48, 0x85, 0xC9, 0x74, 0x0C, 0x48, 0xB8};
    static const uint8_t mid[] = {0xFF, 0xE0, 0x48, 0xB9};
    static const uint8_t tail[] = {0xF0, 0x48, 0xFF, 0x01, 0x33, 0xC0, 0xC3};
    size_t n = 0;
    memcpy(out + n, head, sizeof head);
    n += sizeof head;
    memcpy(out + n, &target, 8);
    n += 8;
    memcpy(out + n, mid, sizeof mid);
    n += sizeof mid;
    const uint64_t c = reinterpret_cast<uint64_t>(counter);
    memcpy(out + n, &c, 8);
    n += 8;
    memcpy(out + n, tail, sizeof tail);
    n += sizeof tail;
    return n;  // 34
}

bool Discover(const GameModule& game, PreloadRequestGuardInfo* d, const char** why)
{
    const auto hits = FindAll(game.text, ParsePattern(kHandler));
    if (hits.size() != 1) {
        *why = hits.empty() ? "preload request handler not found (changed by an update or by another mod)"
                            : "preload request handler found more than once";
        return false;
    }
    uint8_t* const fn = hits[0];
    uint8_t* const entryGetter = RipTarget(fn + kEntryGetterCall, 1, 5);
    if (!game.text.Contains(entryGetter) || !MatchesAt(entryGetter, ParsePattern(kEntryGetter))) {
        *why = "the handler's actor getter differs";
        return false;
    }
    uint8_t* const worldGetter = RipTarget(fn + kSite, 1, 5);
    if (!game.text.Contains(worldGetter) || !MatchesAt(worldGetter, ParsePattern(kWorldGetter))) {
        *why = "the handler's world getter differs";
        return false;
    }
    uint8_t* const exit = fn + kExitJz + 6 + *reinterpret_cast<const int32_t*>(fn + kExitJz + 2);
    if (!game.text.Contains(exit) || !MatchesAt(exit, ParsePattern(kExit))) {
        *why = "the handler's check after the world getter does not go to its exit";
        return false;
    }
    d->handler = fn;
    d->site = fn + kSite;
    d->entryGetter = entryGetter;
    d->worldGetter = worldGetter;
    d->exit = exit;
    d->stub = nullptr;
    return true;
}

}  // namespace

bool PreloadRequestGuardDiscover(const GameModule& game, PreloadRequestGuardInfo* out)
{
    const char* why = "";
    return Discover(game, out, &why);
}

bool InstallPreloadRequestGuard(bool beforeGameCode)
{
    if (g_state.site) return true;
    if (!beforeGameCode) {
        Log("[preloadreq] only installed while the game starts: PreloadRequestGuard not installed");
        return false;
    }
    const GameModule& game = Game();
    PreloadRequestGuardInfo d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) {
        Log("[preloadreq] %s: PreloadRequestGuard not installed", why);
        return false;
    }
    uint8_t* const mem = AllocNearGame(kStubMem);
    if (!mem) {
        Log("[preloadreq] no memory near the game's code: PreloadRequestGuard not installed");
        return false;
    }
    BuildStub(mem, &g_skips.n, d.worldGetter);
    DWORD old;
    if (!VirtualProtect(mem, kStubMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        Log("[preloadreq] could not make the stub executable: PreloadRequestGuard not installed");
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kStubMem);
    const int64_t rel = mem - (d.site + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(mem);
        Log("[preloadreq] stub out of reach: PreloadRequestGuard not installed");
        return false;
    }
    uint8_t patch[5] = {0xE8};  // the call stays a call: world getter -> the stub
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(d.site, std::span<const uint8_t>(patch, sizeof patch))) {
        FreeOwnCode(mem);
        Log("[preloadreq] could not write the handler's code: PreloadRequestGuard not installed");
        return false;
    }
    d.stub = mem;
    g_state = d;
    const auto rva = [&game](const uint8_t* p) { return static_cast<unsigned long long>(p - game.base); };
    Log("[preloadreq] preload request handler exe+0x%llX (actor getter exe+0x%llX, world getter call exe+0x%llX -> exe+0x%llX, "
        "exit exe+0x%llX): a request for an entry without an actor takes the handler's own exit (counted); installed",
        rva(d.handler), rva(d.entryGetter), rva(d.site), rva(d.worldGetter), rva(d.exit));
    return true;
}

void LogPreloadRequestGuardStats()
{
    const uint64_t n = g_skips.n;
    if (!g_state.site || n == g_skipsLogged) return;
    Log("[preloadreq] preload requests for an entry without an actor, dropped instead of crashing: %llu so far",
        static_cast<unsigned long long>(n));
    g_skipsLogged = n;
}

bool PreloadRequestGuardState(PreloadRequestGuardInfo* out, uint64_t* skips)
{
    if (!g_state.site) return false;
    *out = g_state;
    if (skips) *skips = g_skips.n;
    return true;
}

size_t PreloadRequestGuardTestBuildStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* target)
{
    return BuildStub(out, counter, target);
}

}  // namespace opf
