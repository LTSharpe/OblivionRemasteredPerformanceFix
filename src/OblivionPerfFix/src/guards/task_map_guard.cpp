// TaskMapReadGuard (S-109; worker taskguard 2026-12-04; root cause by worker crash65ef; review rev-taskguard). Game bug:
// also without OblivionPerfFix, very rare. Public default 0 until release prep.
//
// The crash (findings crash65ef, build 19115871): an access violation reading -1 at exe+0x65EF074 on the old engine's
// "BSTaskManagerThread". The old engine keeps its queued tasks in lock-free hash maps (LockFreeMap<K, NiPointer<T>>, e.g.
// the IOManager's, vtable exe+0x8646128): nodes {key +0, task NiPointer +8, next +0x10 with bit 0 = "being removed"}. Its
// remove (Michael's lock-free list: mark next|1 with a locked CAS, unlink, then retire, exe+0x6740F00 and the same code
// inlined in the find exe+0x6741310) releases the node's task AT ONCE and reuses node+8 as the link of the remover's
// retired-node list; the hazard pointer protects the node's memory only, not node+8. Readers copy node+8 BEFORE they test
// the mark:
//  - the iterator (10 callers in 9 functions, the loader thread's task loop among them): exe+0x67E0FA0 (a bucket's first
//    node) calls the NiPointer assignment exe+0x65EF040 with src = node+8 at exe+0x67E105E; exe+0x67E10B0 (the next node)
//    has the same assignment inlined twice (exe+0x67E1138..0x67E1177 for the found node [rbx+30h], exe+0x67E11C7..0x67E1206
//    for the following one [rbx+28h]);
//  - GetAt (vtable slot 2 of every map of this kind): exe+0x6742570 inlines it at exe+0x67425BB..0x67425F8 (node [rdi+28h],
//    the caller's out NiPointer r14), then returns false if the node was marked: with the stale pointer, +1, left in the
//    caller's out.
// When another thread removes that very node in between, the copy takes the retired-list link (another retired node) for
// a task and "adds a ref" to it; releasing that "task" later calls the node's key as a vtable. If the read comes after the
// retire's release but before its link write, the copy also adds a ref to a task that may just have been freed.
// The writer side has a cousin: Insert with its replace flag (exe+0x6748770) assigns the new task into a found node's +8
// (call exe+0x65EF040 at exe+0x67488C8) without looking at the mark; if the node was removed and retired meanwhile, that
// releases the retired-list link as a task and overwrites the link (the remover's retired list is damaged).
// The same template code exists a second time for maps with 32-bit keys (exe+0x6925810 / 0x6925950 / 0x69256F0 /
// 0x6926550: byte-identical sites, the same node layout): guarded the same way.
//
// The fix: each reader copy goes through TaskMapAssignIfLive: read node+8 (the task), THEN node+0x10 (the mark). Marked =
// the node is being removed: the copy is skipped (counted); the caller tests the mark right after the copy and takes its
// own path for a removed node (the iterator retries from the bucket, GetAt returns false with its out unchanged, exactly
// as its own "not found" path leaves it). Unmarked = the game's own assignment exe+0x65EF040 with the value read (compare,
// release the old one, store, add a ref): bit-identical to stock. x86 keeps two loads in program order and the remover
// sets the mark (locked CAS) before it writes node+8, so an unmarked mark read after the value proves the value was the
// node's own task. The mark stays set once set (the node cannot be reused while the caller's hazard pointer holds it), so
// the caller's own mark test always sees it after a skip. The replace write goes through TaskMapReplaceIfLive: a marked
// node gets no write (an insert-replace that lands on a node being removed is the same as the replace just before the
// remove: the remove drops the value either way; the caller still releases its own reference as before); unmarked = the
// game's assignment. The window between the mark test and the write stays as in stock (a remover that starts there still
// races the write), but it shrinks from the whole find-and-allocate path to a few instructions.
// Sites per template copy: the first-step call and the replace call (call rel32 -> a near thunk: mov r8d,site; jmp ours);
// the three inline blocks (a 5-byte jmp at the block start -> a near stub that sets the block's registers as the block
// does, calls ours and jumps to the block end; rsp is 16-byte aligned there, the block's volatile registers are dead after
// it, the registers it sets are saved by the function). The stubs carry unwind info (the game function's own unwind codes,
// as the stub runs in its frame) so crash stacks walk through them. Found by byte patterns (1 or 2 copies each, the same
// count for all five kinds, every call to the same assignment, whose bytes are checked; the two next-step blocks in one
// function; with 2 copies every site of the first copy before every site of the second); else not installed, one log line.
// Start-up only (before game code runs; nothing executes these sites then).
#include "common.h"

namespace opf {
namespace {

// exe+0x67E104F in the first-step function: mov rcx,rbp; mov rdx,[rbx+28h]; and rdx,-2; add rdx,8; call [assign];
// mov rax,[rbx+28h]; mov dl,1; and rax,-2; mov rax,[rax+10h]; test dl,al; jne
constexpr const char* kFirstStep =
    "48 8B CD 48 8B 53 28 48 83 E2 FE 48 83 C2 08 E8 ?? ?? ?? ?? 48 8B 43 28 B2 01 48 83 E0 FE 48 8B 40 10 84 C2 0F 85";
constexpr size_t kFirstStepCall = 15;  // E8 rel32
// the inline copy of the next-step function for the found node ([rbx+30h]): exe+0x67E1138, 63 bytes, then mov rax,[rbx+30h]
constexpr const char* kBlockFound =
    "48 8B 73 30 48 8B 0F 48 83 E6 FE 48 3B 4E 08 74 2E 48 85 C9 74 19 B8 FF FF FF FF F0 0F C1 41 08 83 F8 01 75 0A "
    "48 8B 01 BA 01 00 00 00 FF 10 48 8B 46 08 48 89 07 48 85 C0 74 04 F0 FF 40 08 48 8B 43 30";
// the same for the following node ([rbx+28h]): exe+0x67E11C7, then mov rax,[rbx+28h]; and rax,-2
constexpr const char* kBlockNext =
    "48 8B 73 28 48 8B 0F 48 83 E6 FE 48 3B 4E 08 74 2E 48 85 C9 74 19 B8 FF FF FF FF F0 0F C1 41 08 83 F8 01 75 0A "
    "48 8B 01 BA 01 00 00 00 FF 10 48 8B 46 08 48 89 07 48 85 C0 74 04 F0 FF 40 08 48 8B 43 28 48 83 E0 FE";
constexpr size_t kBlockLen = 0x3F;  // the block's end: mov rax,[rbx+30h|28h]
// GetAt (exe+0x67425B2): xor ebp,ebp; movzx esi,al; test al,al; je <end>; then the 61-byte inline copy into the out
// NiPointer r14 from [rdi+28h] (exe+0x67425BB), then the mark test: mov rax,[rdi+28h]; and rax,-2; mov rax,[rax+10h];
// test al,1; cmovne esi,ebp
constexpr const char* kGetAt =
    "33 ED 0F B6 F0 84 C0 74 ?? 48 8B 5F 28 49 8B 0E 48 83 E3 FE 48 3B 4B 08 74 2C 48 85 C9 74 17 B8 FF FF FF FF F0 0F C1 "
    "41 08 83 F8 01 75 08 48 8B 01 8D 55 01 FF 10 48 8B 43 08 49 89 06 48 85 C0 74 04 F0 FF 40 08 48 8B 47 28 48 83 E0 FE "
    "48 8B 40 10 A8 01 0F 45 F5";
constexpr size_t kGetAtBlock = 9, kGetAtLen = 0x3D;
// Insert's replace path (exe+0x67488AF): cmp byte ptr [rsp+80h],0 (replace); je; mov rcx,[rdi+28h]; and rcx,-2;
// add rcx,8; mov rdx,r14; call [assign]; jmp; (the CAS-failed path:) mov rcx,[rdi]; mov rax,[rcx]; call [rax+68h]
constexpr const char* kReplace =
    "80 BC 24 80 00 00 00 00 74 ?? 48 8B 4F 28 48 83 E1 FE 48 83 C1 08 49 8B D6 E8 ?? ?? ?? ?? EB ?? 48 8B 0F 48 8B 01 FF 50 68";
constexpr size_t kReplaceCall = 25;
// NiPointer<T>::operator= (exe+0x65EF040): if (*this != *src) { release *this; *this = *src; add a ref }
constexpr const char* kAssign =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 8B FA 48 8B 09 48 3B 0A 74 ?? 48 85 C9 74 ?? B8 FF FF FF FF F0 0F C1 41 08 "
    "83 F8 01 75 ?? 48 8B 01 BA 01 00 00 00 FF 10 48 8B 07 48 89 03 48 85 C0 74 ?? F0 FF 40 08 48 8B C3";

using AssignFn = void** (*)(void** holder, void* const* src);

// memory near the exe (one allocation): per copy 0x100 bytes of code (first-step thunk +0, replace thunk +0x20, block
// stubs +0x40 / +0x80 / +0xC0), then the stubs' unwind infos (64 bytes each), then their RUNTIME_FUNCTION table
constexpr size_t kCodePer = 0x100, kUnwindAt = 0x200, kUnwindSize = 64, kTableAt = 0x380, kMemSize = 0x400;
constexpr int kStubsPerCopy = 3;
constexpr size_t kStubCallEnd = 27;  // the stub's return address (after its call)

AssignFn g_assign = nullptr;
bool g_installed = false;
TaskMapGuardInfo g_info{};
alignas(64) volatile int64_t g_skips[TaskMapGuardInfo::kMaxSites] = {};
alignas(64) volatile int64_t g_replaces = 0;
int64_t g_skipsLogged = 0;
bool g_replaceLogged = false;

bool Fail(const char* why)
{
    Log("[taskguard] %s: TaskMapReadGuard not installed", why);
    return false;
}

void Put(uint8_t* out, size_t& n, std::initializer_list<uint8_t> bytes)
{
    for (const uint8_t b : bytes) out[n++] = b;
}
void Put32(uint8_t* out, size_t& n, uint32_t v)
{
    memcpy(out + n, &v, 4);
    n += 4;
}
void Put64(uint8_t* out, size_t& n, uint64_t v)
{
    memcpy(out + n, &v, 8);
    n += 8;
}

}  // namespace

// The .pdata entry of the game function holding `at` (from the image's own exception directory).
const RUNTIME_FUNCTION* TaskMapGameFunction(const uint8_t* base, const uint8_t* at)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!dir.VirtualAddress || dir.Size < sizeof(RUNTIME_FUNCTION) || at < base) return nullptr;
    const auto* f = reinterpret_cast<const RUNTIME_FUNCTION*>(base + dir.VirtualAddress);
    const uint64_t rva = static_cast<uint64_t>(at - base);
    size_t lo = 0, hi = dir.Size / sizeof(RUNTIME_FUNCTION);
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (rva < f[mid].BeginAddress) hi = mid;
        else if (rva >= f[mid].EndAddress) lo = mid + 1;
        else return &f[mid];
    }
    return nullptr;
}

// Unwind info for a stub that runs inside the frame of the game function holding `at` (after its prolog): that
// function's own unwind codes with SizeOfProlog 0 and every code's CodeOffset 0, so all of them apply at every pc of the
// stub. SizeOfProlog 0 alone is not enough: the unwinder skips a code whose CodeOffset lies beyond the pc's offset in the
// function whatever SizeOfProlog says, so a pc in the stub's first bytes (below the game function's prolog length) unwound
// as a leaf (taskguard-unwind 2026-12-04). Plain unwind info only (no handler, no chain);
// an unknown code: none (0).
size_t TaskMapStubUnwind(const uint8_t* base, const uint8_t* at, uint8_t* out, size_t cap)
{
    const RUNTIME_FUNCTION* const f = TaskMapGameFunction(base, at);
    if (!f) return 0;
    const uint8_t* const ui = base + f->UnwindData;
    if ((ui[0] & 7) != 1 || (ui[0] >> 3) != 0) return 0;
    const size_t n = 4 + 2 * static_cast<size_t>((ui[2] + 1) & ~1);
    if (n > cap) return 0;
    memcpy(out, ui, n);
    out[1] = 0;  // SizeOfProlog
    for (size_t k = 0; k < ui[2];) {  // each code: CodeOffset 0; slots per code by its operation
        const uint8_t op = ui[5 + 2 * k] & 0xF, info = ui[5 + 2 * k] >> 4;
        size_t slots = 0;
        switch (op) {
        case 0: case 2: case 3: case 10: slots = 1; break;  // push, alloc small, set frame, machine frame
        case 1: slots = info ? 3 : 2; break;                // alloc large
        case 4: case 8: slots = 2; break;                   // save nonvol, save xmm128
        case 5: case 9: slots = 3; break;                   // the far forms
        default: return 0;
        }
        out[4 + 2 * k] = 0;
        k += slots;
        if (k > ui[2]) return 0;
    }
    return n;
}

// The reader guard (iterator and GetAt sites). holder: the caller's NiPointer; src: node+8; site: index for the counter.
void** TaskMapAssignIfLive(void** holder, void* const* src, uint32_t site)
{
    // value first, then the mark (two volatile loads: the compiler keeps their order, x86 keeps load order)
    void* const value = *reinterpret_cast<void* const volatile*>(src);
    const uintptr_t next = *reinterpret_cast<const volatile uintptr_t*>(src + 1);
    if (next & 1) {
        _InterlockedIncrement64(&g_skips[site < TaskMapGuardInfo::kMaxSites ? site : 0]);
        return holder;  // the node is being removed: no copy; the caller sees the mark and takes its removed-node path
    }
    void* const copy = value;
    return g_assign(holder, &copy);
}

// The replace guard (Insert with replace). slot: node+8 of the found node; src: the caller's new task.
void** TaskMapReplaceIfLive(void** slot, void* const* src, uint32_t site)
{
    _InterlockedIncrement64(&g_replaces);
    const uintptr_t next = *reinterpret_cast<const volatile uintptr_t*>(slot + 1);
    if (next & 1) {
        _InterlockedIncrement64(&g_skips[site < TaskMapGuardInfo::kMaxSites ? site : 0]);
        return slot;  // the node is being removed: its +8 may already be the remover's retired-list link
    }
    return g_assign(slot, src);
}

// thunk for a retargeted call (rcx, rdx: the call's own arguments): mov r8d,site; jmp [rip+0]; dq fn (20 bytes)
size_t TaskMapBuildCallThunk(uint8_t* out, uint32_t site, const void* fn)
{
    size_t n = 0;
    Put(out, n, {0x41, 0xB8});
    Put32(out, n, site);
    Put(out, n, {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00});
    Put64(out, n, reinterpret_cast<uint64_t>(fn));
    return n;
}

// stub for an inline block (kind 0 found, 1 next, 2 GetAt): the block's own register set-up (found / next: mov rsi,
// [rbx+30h|28h]; and rsi,-2; mov rcx,rdi; lea rdx,[rsi+8]; GetAt: mov rbx,[rdi+28h]; and rbx,-2; mov rcx,r14;
// lea rdx,[rbx+8]), mov r8d,site; call [rip+12] (fn); mov rax,back; jmp rax; dq fn (47 bytes). The return address is
// followed by mov rax,imm64 (no epilogue shape for the unwinder); rax is dead after every block.
size_t TaskMapBuildBlockStub(uint8_t* out, int kind, uint32_t site, const void* fn, const void* back)
{
    size_t n = 0;
    if (kind == 2) {
        Put(out, n, {0x48, 0x8B, 0x5F, 0x28});  // mov rbx,[rdi+28h]
        Put(out, n, {0x48, 0x83, 0xE3, 0xFE});  // and rbx,-2
        Put(out, n, {0x49, 0x8B, 0xCE});        // mov rcx,r14
        Put(out, n, {0x48, 0x8D, 0x53, 0x08});  // lea rdx,[rbx+8]
    } else {
        Put(out, n, {0x48, 0x8B, 0x73, static_cast<uint8_t>(kind == 0 ? 0x30 : 0x28)});  // mov rsi,[rbx+disp]
        Put(out, n, {0x48, 0x83, 0xE6, 0xFE});  // and rsi,-2
        Put(out, n, {0x48, 0x8B, 0xCF});        // mov rcx,rdi
        Put(out, n, {0x48, 0x8D, 0x56, 0x08});  // lea rdx,[rsi+8]
    }
    Put(out, n, {0x41, 0xB8});  // mov r8d,site
    Put32(out, n, site);
    Put(out, n, {0xFF, 0x15, 0x0C, 0x00, 0x00, 0x00});  // call [rip+12] -> fn
    Put(out, n, {0x48, 0xB8});                          // mov rax,back
    Put64(out, n, reinterpret_cast<uint64_t>(back));
    Put(out, n, {0xFF, 0xE0});  // jmp rax
    Put64(out, n, reinterpret_cast<uint64_t>(fn));
    return n;
}

bool TaskMapGuardDiscover(const GameModule& game, TaskMapGuardInfo* out)
{
    const auto calls = FindAll(game.text, ParsePattern(kFirstStep));
    const auto found = FindAll(game.text, ParsePattern(kBlockFound));
    const auto next = FindAll(game.text, ParsePattern(kBlockNext));
    const auto getAt = FindAll(game.text, ParsePattern(kGetAt));
    const auto repl = FindAll(game.text, ParsePattern(kReplace));
    const size_t n = calls.size();
    if (n == 0 || n > static_cast<size_t>(TaskMapGuardInfo::kMaxCopies) || found.size() != n || next.size() != n ||
        getAt.size() != n || repl.size() != n) {
        Log("[taskguard] the task map's copy sites not found (%zu / %zu / %zu / %zu / %zu matches; changed by an update or "
            "by another mod)",
            calls.size(), found.size(), next.size(), getAt.size(), repl.size());
        return false;
    }
    TaskMapGuardInfo d{};
    const Pattern assign = ParsePattern(kAssign);
    for (size_t i = 0; i < n; ++i) {
        uint8_t* const call = calls[i] + kFirstStepCall;
        uint8_t* const rcall = repl[i] + kReplaceCall;
        for (uint8_t* const c : {call, rcall}) {
            uint8_t* const target = RipTarget(c, 1, 5);
            if (!game.text.Contains(target) || !MatchesAt(target, assign) || (d.assign && target != d.assign)) {
                Log("[taskguard] the task map's copy call does not go to the game's NiPointer assignment");
                return false;
            }
            d.assign = target;
        }
        // the found and next blocks: one next-step function, "found" first, "next" within 0x100 bytes after it
        const RUNTIME_FUNCTION* const ff = TaskMapGameFunction(game.base, found[i]);
        if (next[i] <= found[i] || next[i] - found[i] > 0x100 || !ff || ff != TaskMapGameFunction(game.base, next[i])) {
            Log("[taskguard] the task map's inline copies are not where expected");
            return false;
        }
        d.callSite[i] = call;
        d.blockFound[i] = found[i];
        d.blockNext[i] = next[i];
        d.blockGetAt[i] = getAt[i] + kGetAtBlock;
        d.replaceSite[i] = rcall;
    }
    if (n == 2) {  // the copies, by address: every site of the first template copy lies before every site of the second
        const uint8_t* const first[] = {d.callSite[0], d.blockFound[0], d.blockNext[0], d.blockGetAt[0], d.replaceSite[0]};
        const uint8_t* const second[] = {d.callSite[1], d.blockFound[1], d.blockNext[1], d.blockGetAt[1], d.replaceSite[1]};
        for (const uint8_t* a : first)
            for (const uint8_t* b : second)
                if (a >= b) {
                    Log("[taskguard] the task map's two template copies are not apart as expected");
                    return false;
                }
    }
    d.copies = static_cast<int>(n);
    *out = d;
    return true;
}

bool InstallTaskMapReadGuard(bool beforeGameCode)
{
    if (g_installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    TaskMapGuardInfo d{};
    if (!TaskMapGuardDiscover(Game(), &d)) return Fail("code not found");
    uint8_t* const mem = AllocNearGame(kMemSize);
    if (!mem) return Fail("no memory near the game's code");
    memset(mem, 0xCC, kMemSize);
    g_assign = reinterpret_cast<AssignFn>(d.assign);  // before any site can reach the guard
    const void* const fn = reinterpret_cast<const void*>(&TaskMapAssignIfLive);
    const void* const fnReplace = reinterpret_cast<const void*>(&TaskMapReplaceIfLive);
    auto* const table = reinterpret_cast<RUNTIME_FUNCTION*>(mem + kTableAt);
    int nt = 0, unwindMissing = 0;
    for (int i = 0; i < d.copies; ++i) {
        uint8_t* const p = mem + kCodePer * i;
        const uint32_t s = static_cast<uint32_t>(TaskMapGuardInfo::kSitesPerCopy * i);
        TaskMapBuildCallThunk(p, s + 0, fn);
        TaskMapBuildCallThunk(p + 0x20, s + 4, fnReplace);
        uint8_t* const blocks[kStubsPerCopy] = {d.blockFound[i], d.blockNext[i], d.blockGetAt[i]};
        uint8_t** const stubs[kStubsPerCopy] = {&d.stubFound[i], &d.stubNext[i], &d.stubGetAt[i]};
        for (int k = 0; k < kStubsPerCopy; ++k) {
            uint8_t* const stub = p + 0x40 + 0x40 * k;
            const size_t len = TaskMapBuildBlockStub(stub, k, s + 1 + k, fn, blocks[k] + (k == 2 ? kGetAtLen : kBlockLen));
            *stubs[k] = stub;
            const size_t ui = kUnwindAt + kUnwindSize * static_cast<size_t>(kStubsPerCopy * i + k);
            if (TaskMapStubUnwind(Game().base, blocks[k], mem + ui, kUnwindSize)) {
                table[nt].BeginAddress = static_cast<DWORD>(stub - mem);
                table[nt].EndAddress = static_cast<DWORD>(stub - mem + len);
                table[nt].UnwindData = static_cast<DWORD>(ui);
                ++nt;
            } else {
                ++unwindMissing;
            }
        }
        d.thunk[i] = p;
        d.thunkReplace[i] = p + 0x20;
    }
    DWORD old;
    if (!VirtualProtect(mem, kMemSize, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kMemSize);
    // crash stacks walk through the stubs (a crash inside the assignment's release)
    const bool unwind = nt > 0 && RtlAddFunctionTable(table, static_cast<DWORD>(nt), reinterpret_cast<DWORD64>(mem));
    if (!unwind || unwindMissing)
        Log("[taskguard] unwind info for %d of %d stubs (stacks through the others will not walk)", unwind ? nt : 0,
            nt + unwindMissing);
    auto undo = [&](const char* why) {
        if (unwind) RtlDeleteFunctionTable(table);
        FreeOwnCode(mem);
        return Fail(why);
    };
    // the patches: every rel32 in reach first, then the writes (all or nothing)
    struct Patch { uint8_t* at; uint8_t bytes[5]; uint8_t old[5]; };
    Patch patches[TaskMapGuardInfo::kMaxSites];
    int np = 0;
    auto add = [&](uint8_t* at, uint8_t op, const uint8_t* to) {
        const int64_t rel = to - (at + 5);
        if (rel != static_cast<int32_t>(rel)) return false;
        Patch& p = patches[np++];
        p.at = at;
        p.bytes[0] = op;
        const int32_t r32 = static_cast<int32_t>(rel);
        memcpy(p.bytes + 1, &r32, 4);
        memcpy(p.old, at, 5);
        return true;
    };
    for (int i = 0; i < d.copies; ++i)
        if (!add(d.callSite[i], 0xE8, d.thunk[i]) || !add(d.blockFound[i], 0xE9, d.stubFound[i]) ||
            !add(d.blockNext[i], 0xE9, d.stubNext[i]) || !add(d.blockGetAt[i], 0xE9, d.stubGetAt[i]) ||
            !add(d.replaceSite[i], 0xE8, d.thunkReplace[i]))
            return undo("stub out of reach");
    for (int k = 0; k < np; ++k)
        if (!WriteCode(patches[k].at, patches[k].bytes)) {
            for (int j = 0; j < k; ++j) WriteCode(patches[j].at, patches[j].old);  // put back what was written
            return undo("could not write a copy site");
        }
    d.stubs = mem;
    d.unwindStubs = unwind ? nt : 0;
    g_info = d;
    g_installed = true;
    const uint8_t* const b = Game().base;
    Log("[taskguard] the old engine's lock-free task maps copy a node's task only while the node is not being removed (%d "
        "template copies: iterator copy call exe+0x%llX, inline copies exe+0x%llX / exe+0x%llX, GetAt exe+0x%llX, Insert's "
        "replace exe+0x%llX%s; assignment exe+0x%llX; our thunks and stubs at %p-%p, no module in a minidump); installed",
        d.copies, static_cast<unsigned long long>(d.callSite[0] - b), static_cast<unsigned long long>(d.blockFound[0] - b),
        static_cast<unsigned long long>(d.blockNext[0] - b), static_cast<unsigned long long>(d.blockGetAt[0] - b),
        static_cast<unsigned long long>(d.replaceSite[0] - b), d.copies > 1 ? ", and the 32-bit-key maps' twins" : "",
        static_cast<unsigned long long>(d.assign - b), static_cast<void*>(mem), static_cast<void*>(mem + kMemSize));
    return true;
}

bool TaskMapGuardState(TaskMapGuardInfo* out, int64_t* skips)
{
    if (out) *out = g_info;
    if (skips) {
        int64_t s = 0;
        for (const volatile int64_t& v : g_skips) s += v;
        *skips = s;
    }
    return g_installed;
}

int64_t TaskMapGuardReplaceCalls() { return g_replaces; }

void TaskMapGuardTestSetAssign(void* assign) { g_assign = reinterpret_cast<AssignFn>(assign); }

void LogTaskMapGuardStats()
{
    if (!g_installed) return;
    const int64_t replaces = g_replaces;
    if (replaces && !g_replaceLogged) {
        Log("[taskguard] Insert with replace used by the game (%lld calls so far)", static_cast<long long>(replaces));
        g_replaceLogged = true;
    }
    int64_t s = 0;
    for (const volatile int64_t& v : g_skips) s += v;
    if (s != g_skipsLogged) {
        auto kind = [](int k) { return g_skips[k] + g_skips[TaskMapGuardInfo::kSitesPerCopy + k]; };
        Log("[taskguard] reads of a task whose map node was being removed skipped: %lld (iterator first step %lld, found "
            "%lld, next %lld; GetAt %lld; replace writes %lld of %lld; the 32-bit-key maps' share %lld); the game would have "
            "taken a stale pointer there",
            static_cast<long long>(s), static_cast<long long>(kind(0)), static_cast<long long>(kind(1)),
            static_cast<long long>(kind(2)), static_cast<long long>(kind(3)), static_cast<long long>(kind(4)),
            static_cast<long long>(replaces),
            static_cast<long long>(g_skips[5] + g_skips[6] + g_skips[7] + g_skips[8] + g_skips[9]));
        g_skipsLogged = s;
    }
}

}  // namespace opf
