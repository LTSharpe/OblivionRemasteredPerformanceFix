// StarlightLoadFix: the player's Light spell (Starlight and other "Light" effects) goes dark a few seconds after a save made
// while it ran is loaded (game bug, issue #58).
//
// The Unreal side keeps each pawn's status-effect visuals (BPCI_StatusEffect_Light_C: the glow and the light around the
// player) in a list. The old engine starts one with a pairing message (`Start_Light_Effect`, type 7 and the magnitude); the
// start handler (build 19115871: exe+0x4773A70) loads the visual's class asynchronously, and the load's callback
// (exe+0x47730E0) adds the visual (exe+0x4773240). The stop message's handler (exe+0x4774690) ends in the stop
// (exe+0x4773FD0) with (pawn, kind 0, force, old-engine type), whose remove (exe+0x4863670) takes away the list entry made for
// that old-engine type (entry +0x64). When the list has no such entry, the remove instead queues a "to delete" record on the
// pawn (+0xCE0, count +0xCE8) with the visual kind the handler passed, always 0 (the Light visual's kind): this is for a stop
// that overtakes its own start (the start's visual is still loading); the end of the next add of a kind-0 visual
// (exe+0x4868860) finds the record and stops the visual it has just made. The record never expires and is queued also when
// no start is on its way.
// A save load does exactly that (lab probe StarlightProbe, runs fix58p-P and fix58sl-P2, 2026-12-01): the load first clears
// the player's list (no stop), then the old engine's reset of the player's effects destroys the running Light effect's light
// and sends its stop (no entry left: queued), then restores the effect and sends its start; the start's add consumes the
// queued record and switches the new glow off (it fades out over a few seconds).
//
// The fix keeps the record only when it can be meant for a start on its way. It counts, per pawn and old-engine type, the
// starts the start handler has taken whose visual has not been added yet (an entry jump in the start handler; the load
// callback's call of the add redirected; the callback is also used for magic hit-shader visuals, which pass type -1 and are
// not counted). From the adds it learns each type's visual kind ([class+0x28], what the add's end check compares); only
// starts of kind 0 (Light) or of a kind not seen yet count, since only kind-0 adds consume a record. When the stop handler's
// stop has just queued a record (the pawn's record count went up by exactly one) and no such start of the stop's own type is
// on its way for that pawn (a stop that overtakes its start has that start's type; review fix58rev2 N1), the record is taken off again (count back, slot cleared), as the add's own check takes a consumed record off: the
// stop then left the pawn as it found it. A start whose visual has not arrived after 30 s no longer counts (the add took
// 1.1 s at a load in the probe; a later add whose stop came after those 30 s would keep its glow until the next stop).
// Ordering: both senders append to the one global pairing command buffer (getter exe+0x4593DE0; the command thunk
// exe+0x4762E30 calls the handler; the two handlers are referenced only by old-engine send sites), so starts and stops are
// sent in one order; assumed (not shown from the consumer's code): handled in that order on the game thread (the probe saw the
// start's add and both stops on one thread, in send order). A stop handled before its own start would lose its record here,
// where the game keeps it.
// The add's other direct caller (exe+0x47739B0, call at exe+0x4773A51: an entry copied to the pawn's linked pawn +0xFE0,
// type -1) has no start and is not counted; its only callers (exe+0x48F5E10 / its stop sibling exe+0x48F5ED0) have no static
// references (review fix58setrev R2).
// Everything else is the game's own code: a stop that finds an entry removes it, and a stop that overtakes a start still
// cancels it. Found by byte pattern: the Start_Light_Effect send sites in the Light effect's creator and destroy name the two
// handlers; the handlers' message getter, the stop, the remove's queue (its count and array offsets), the add and its end
// check are checked; installed only before game code runs, then switched live.
// Magic hit shaders (worker fix58cast): Remove_Magic_Shader_Hit_Effect's handler (exe+0x476A410) calls the same stop with
// (actor, the shader's form id, force, -1); its record is consumed by the next add of that shader (kind = form id). The
// effect's update sends it at the shader's fade-out (force 1, often before its own add: the stock overtake, kept) and at the
// effect's end (force 0, nothing left: a record that never expires). Trigger_Magic_Shader_Hit_Effect's handler (exe+0x4775BA0)
// gets an entry jump that counts triggers per form id (any character), type -1 adds release them, and the remove handler's
// stop call is redirected: its record is taken off when no trigger of that shader is on its way.
#include "common.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace opf {
namespace {

// The Light effect's creator: its Start_Light_Effect send (exe+0x69A9574): the handler (lea r8, +82) and the name (+89).
// (The same bytes StarlightWorldChangeFix searches; this key only reads the two addresses.)
constexpr const char* kStartSend =
    "48 8B 4F 30 48 8B 01 FF 50 08 48 8D 48 38 48 8B 01 FF 10 84 C0 74 ?? F3 0F 10 47 28 F3 0F 11 84 24 ?? ?? ?? ?? "
    "C7 84 24 ?? ?? ?? ?? 07 00 00 00 48 8B 4F 30 48 8B 01 FF 50 08 48 8B C8 48 8D 84 24 ?? ?? ?? ?? 48 89 44 24 20 "
    "4C 8D 8C 24 ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ??";
constexpr size_t kStartSendHandler = 82, kStartSendName = 89;
// The Light effect's destroy: its stop send (exe+0x69A97E7): the handler (+55) and the name (+62).
constexpr const char* kStopSend =
    "48 8B 4B 30 48 8B 01 FF 50 08 48 8D 48 38 48 8B 40 38 FF 10 48 8B 74 24 ?? 84 C0 74 ?? 48 8B 4B 30 "
    "C7 44 24 ?? 07 00 00 00 48 8B 01 FF 50 08 48 8B C8 4C 8D 4C 24 ?? 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ??";
constexpr size_t kStopSendHandler = 55, kStopSendName = 62;
constexpr const char* kCommandName = "Start_Light_Effect";
// The start handler (exe+0x4773A70): mov rax,rsp; push rbp; lea rbp,[rax-5Fh] (the 8 bytes the entry jump replaces); sub
// rsp,100h; saves; mov r15d,edx (the type); movaps [rax-38h],xmm6; movaps xmm6,xmm2 (the magnitude); call getter (+41).
constexpr const char* kStartHandler =
    "48 8B C4 55 48 8D 68 A1 48 81 EC 00 01 00 00 48 89 58 08 48 89 70 10 48 89 78 18 4C 89 78 D8 44 8B FA 0F 29 70 C8 "
    "0F 28 F2 E8 ?? ?? ?? ??";
constexpr size_t kStartEntry = 8, kStartGetter = 41;
constexpr const char* kGetter = "48 8B 41 08 C3";  // mov rax,[rcx+8]; ret: the message's pawn
// The stop handler (exe+0x4774690): the getter (+12), the pawn class check, then the stop with (pawn, 0, force, type) as a
// tail jump (+0x7F): ... mov r9d,edi; xor edx,edx (kind 0); mov rcx,rbx; ...; jmp stop.
constexpr const char* kStopHandler =
    "48 89 5C 24 08 57 48 83 EC 20 8B FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 "
    "48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 74 ?? 33 DB E8 ?? ?? ?? ?? 48 83 B8 10 01 00 00 00 75 ?? "
    "48 8B C8 E8 ?? ?? ?? ?? 45 32 C0 8D 47 FE A9 FB FF FF FF 75 ?? 48 8B CB E8 ?? ?? ?? ?? 41 B0 01 44 8B CF 33 D2 48 8B CB "
    "48 8B 5C 24 30 48 83 C4 20 5F E9 ?? ?? ?? ??";
constexpr size_t kStopHandlerGetter = 12, kStopHandlerTail = 0x7F;
// The stop (exe+0x4773FD0): mov edi,r9d (type); movzx esi,r8b (force); mov r14d,edx (kind); mov r12,rcx (pawn).
constexpr const char* kStop =
    "48 89 5C 24 20 56 57 41 54 41 56 41 57 48 83 EC 50 41 8B F9 41 0F B6 F0 44 8B F2 4C 8B E1 E8 ?? ?? ?? ?? 49 8B 4C 24 10";
constexpr size_t kStopScan = 0x200;  // the stop calls the remove within its first bytes (exe+0x4774081)
// The remove's queue (exe+0x48637C1, in exe+0x4863670): the record's kind and force, then the pawn's record count +0xCE8
// (max +0xCEC) and array +0xCE0: mov [rsi+28h],r14d; mov [rsi+2Ch],r12b; movsxd rbx,[rdi+0CE8h]; lea eax,[rbx+1];
// mov [rdi+0CE8h],eax; cmp eax,[rdi+0CECh]; jbe; ...; mov rax,[rdi+0CE0h]; mov [rax+rbx*8],rsi
constexpr const char* kQueue =
    "44 89 76 28 44 88 66 2C 48 63 9F E8 0C 00 00 8D 43 01 89 87 E8 0C 00 00 3B 87 EC 0C 00 00 76 ?? 8B D3 48 8D 8F E0 0C 00 00 "
    "E8 ?? ?? ?? ?? 48 8B 87 E0 0C 00 00 48 89 34 D8 33 C0";
constexpr size_t kQueueMaxOffset = 0x300;  // the queue lies this close after the remove's entry
// The load callback's add (exe+0x4773171, the call at +42 to exe+0x4773240): (pawn, class, &array, magnitude xmm3, byte,
// byte 0, the old-engine type; -1 for a magic hit-shader visual).
constexpr const char* kAddSite =
    "8B 84 24 98 00 00 00 4C 8D 44 24 40 89 44 24 30 0F 28 DE 0F B6 84 24 90 00 00 00 48 8B D5 C6 44 24 28 00 48 8B CF 88 44 "
    "24 20 E8 ?? ?? ?? ??";
constexpr size_t kAddCall = 42;
// The add (exe+0x4773240): spills rdx (the visual's class: its kind at +0x28) and keeps it for its end check.
constexpr const char* kAdd =
    "48 89 54 24 10 55 57 41 54 41 57 48 83 EC 78 0F 29 74 24 60 4D 8B E0 0F 28 F3 48 8B EA 48 8B F9 E8";
constexpr size_t kAddScan = 0x800;  // the add's end check is called within its first bytes (exe+0x47737E4)
// The add's end check (exe+0x4868860): the pawn's records (+0xCE8 count, +0xCE0 array) of the added kind.
constexpr const char* kAddEnd =
    "48 8B C4 48 83 EC 58 48 89 58 08 45 33 C0 48 63 99 E8 0C 00 00 48 89 70 18 48 8B B1 E0 0C 00 00 48 89 78 F8 8B FA 4C 89 68 "
    "E8 4C 8B E9";
// The kind getter the add passes to its end check (exe+0xDC1D70): mov eax,[rcx+28h]; ret.
constexpr size_t kKind = 0x28;
// Magic hit shaders (fix58cast): Trigger_Magic_Shader_Hit_Effect's handler (exe+0x4775BA0; (msg, shader form id, part, ?)):
// mov [rsp+18h],rbp (the 5 bytes the entry jump replaces); pushes; sub rsp,60h; mov r14d,r9d; mov ebp,r8d; mov esi,edx;
// call getter (+21); its async class load ends in the load callback's add with type -1 and the shader's class (kind = the
// shader's form id).
constexpr const char* kShaderTrigger =
    "48 89 6C 24 18 56 57 41 56 48 83 EC 60 45 8B F1 41 8B E8 8B F2 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 0F 84 ?? ?? ?? ??";
constexpr size_t kShaderTriggerEntry = 5, kShaderTriggerGetter = 21;
// Remove_Magic_Shader_Hit_Effect's handler (exe+0x476A410; (msg, shader form id, part, force)): the getter (+29), the pawn
// check, the part's actor, then the stop (+0x94) with (actor, form id as the kind, force, type -1); a stop that finds no
// entry queues a record of that form id, which the next add of that shader consumes.
constexpr const char* kShaderRemove =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 41 0F B6 F1 41 8B F8 8B EA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 "
    "74 ?? E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F ?? 48 8B C8 49 8B 40 30 4C 39 0C C8 74 ?? 33 DB "
    "48 8B CB E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 85 DB 74 ?? 48 8B CB 85 FF 74 ?? "
    "8B D7 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B C8 41 B9 FF FF FF FF 44 0F B6 C6 8B D5 E8 ?? ?? ?? ??";
constexpr size_t kShaderRemoveGetter = 29, kShaderRemoveStop = 0x94;

constexpr size_t kRecords = 0xCE0, kRecordCount = 0xCE8;  // kQueue, kAddEnd
constexpr uint64_t kFlightMs = 30000;  // a start whose visual has not arrived after this no longer counts
constexpr int kSlots = 64;
constexpr int kTypes = 17;  // old-engine types 0..15 one each, 16 = any other
constexpr uint64_t kMaxEventLines = 20;
constexpr int kShaderSlots = 64;  // hit-shader triggers on their way, by shader form id (any character)

using StartFn = void (*)(void* msg, int type, float magnitude);
using AddFn = uint64_t (*)(void* pawn, void* cls, void* array, float magnitude, uint8_t a5, uint8_t a6, int type);
using StopFn = uint64_t (*)(void* pawn, int kind, uint8_t force, int type);
using ShaderTriggerFn = void (*)(void* msg, int form, int part, int a4);

struct Flight {
    void* pawn;
    int n[kTypes];
    uint64_t tick[kTypes];
};
Flight g_flight[kSlots]{};
uint64_t g_fullTick = 0;  // the table had no free slot then: every pawn counts as having a start on its way for kFlightMs
SRWLOCK g_lock = SRWLOCK_INIT;
std::atomic<int> g_kindOf[kTypes];  // visual kind seen for each old-engine type (-1 = not seen yet)
struct ShaderFlight {
    int form;
    int n;
    uint64_t tick;
};
ShaderFlight g_shaderFlight[kShaderSlots]{};
uint64_t g_shaderFullTick = 0;  // no free slot then: every hit shader counts as on its way for kFlightMs
ShaderTriggerFn g_shaderTramp = nullptr;

StartFn g_startTramp = nullptr;
AddFn g_add = nullptr;
StopFn g_stop = nullptr;
uint8_t* g_mem = nullptr;
StarlightLoadFixInfo g_info{};
bool g_installed = false;
std::atomic<bool> g_enabled{true};
std::atomic<uint64_t> g_starts{0}, g_adds{0}, g_shaderAdds{0}, g_queued{0}, g_dropped{0}, g_kept{0}, g_testNow{0};
std::atomic<uint64_t> g_shaderTriggers{0}, g_shaderQueued{0}, g_shaderDropped{0}, g_shaderKept{0};
uint64_t g_droppedLogged = 0, g_keptLogged = 0, g_shaderDroppedLogged = 0, g_shaderKeptLogged = 0;

uint64_t Now()
{
    const uint64_t t = g_testNow.load(std::memory_order_relaxed);
    return t ? t : GetTickCount64();
}

int Bucket(int type) { return type >= 0 && type < kTypes - 1 ? type : kTypes - 1; }

bool Fresh(const Flight& f, int b, uint64_t now) { return f.n[b] > 0 && now - f.tick[b] < kFlightMs; }

void NoteStart(void* pawn, int b)
{
    const uint64_t now = Now();
    AcquireSRWLockExclusive(&g_lock);
    Flight* hit = nullptr;
    Flight* spare = nullptr;
    for (Flight& f : g_flight) {
        if (f.pawn == pawn) { hit = &f; break; }
        if (!spare) {
            bool idle = true;
            for (int k = 0; k < kTypes && idle; ++k) idle = !Fresh(f, k, now);
            if (idle) spare = &f;
        }
    }
    if (!hit && spare) {
        *spare = Flight{};
        spare->pawn = pawn;
        hit = spare;
    }
    if (hit) {
        if (!Fresh(*hit, b, now)) hit->n[b] = 0;  // an earlier start that never arrived no longer counts
        ++hit->n[b];
        hit->tick[b] = now;
    } else {
        g_fullTick = now ? now : 1;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void NoteAdd(void* pawn, int b)
{
    AcquireSRWLockExclusive(&g_lock);
    for (Flight& f : g_flight)
        if (f.pawn == pawn) {
            if (f.n[b] > 0) --f.n[b];
            break;
        }
    ReleaseSRWLockExclusive(&g_lock);
}

// A start on its way whose visual could consume a kind-0 record: a type whose kind is 0 or not seen yet.
// A stop that overtakes its own start has that start's type (review fix58rev2 N1: a start of another type on its way cannot
// be what this stop was meant for, so it no longer keeps the record).
bool StartOnItsWay(void* pawn, int type)
{
    const uint64_t now = Now();
    const int b = Bucket(type);
    AcquireSRWLockShared(&g_lock);
    bool on = g_fullTick != 0 && now - g_fullTick < kFlightMs;
    for (const Flight& f : g_flight)
        if (f.pawn == pawn) {
            const int kind = g_kindOf[b].load(std::memory_order_relaxed);
            on = on || (Fresh(f, b, now) && (kind == 0 || kind == -1 || b == kTypes - 1));
            break;
        }
    ReleaseSRWLockShared(&g_lock);
    return on;
}

bool ShaderFresh(const ShaderFlight& f, uint64_t now) { return f.n > 0 && now - f.tick < kFlightMs; }

void NoteShaderTrigger(int form)
{
    const uint64_t now = Now();
    AcquireSRWLockExclusive(&g_lock);
    ShaderFlight* hit = nullptr;
    ShaderFlight* spare = nullptr;
    for (ShaderFlight& f : g_shaderFlight) {
        if (f.n > 0 && f.form == form) { hit = &f; break; }
        if (!spare && !ShaderFresh(f, now)) spare = &f;
    }
    if (!hit && spare) {
        *spare = ShaderFlight{form, 0, now};
        hit = spare;
    }
    if (hit) {
        if (!ShaderFresh(*hit, now)) hit->n = 0;  // an earlier trigger that never arrived no longer counts
        ++hit->n;
        hit->tick = now;
    } else {
        g_shaderFullTick = now ? now : 1;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void NoteShaderAdd(int form)
{
    AcquireSRWLockExclusive(&g_lock);
    for (ShaderFlight& f : g_shaderFlight)
        if (f.n > 0 && f.form == form) {
            --f.n;
            break;
        }
    ReleaseSRWLockExclusive(&g_lock);
}

// A trigger of this hit shader on its way (on any character: the add may go to the character's part actor).
bool ShaderOnItsWay(int form)
{
    const uint64_t now = Now();
    AcquireSRWLockShared(&g_lock);
    bool on = g_shaderFullTick != 0 && now - g_shaderFullTick < kFlightMs;
    for (const ShaderFlight& f : g_shaderFlight)
        if (!on && f.form == form && ShaderFresh(f, now)) on = true;
    ReleaseSRWLockShared(&g_lock);
    return on;
}

int RecordCount(const uint8_t* pawn)
{
    __try {
        return *reinterpret_cast<const int*>(pawn + kRecordCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

int KindOf(const uint8_t* cls)
{
    __try {
        return cls ? *reinterpret_cast<const int*>(cls + kKind) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Takes the record just queued off again: count back to `before`, its slot cleared (the add's check also only takes the
// record out of the array; the record object itself is left to the garbage collector, as there).
bool TakeOffRecord(uint8_t* pawn, int before)
{
    __try {
        void** const records = *reinterpret_cast<void***>(pawn + kRecords);
        if (records) records[before] = nullptr;
        *reinterpret_cast<int*>(pawn + kRecordCount) = before;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void StartHook(void* msg, int type, float magnitude)
{
    void* const pawn = msg ? *reinterpret_cast<void* const*>(static_cast<uint8_t*>(msg) + 8) : nullptr;
    if (pawn) {
        g_starts.fetch_add(1, std::memory_order_relaxed);
        NoteStart(pawn, Bucket(type));
    }
    g_startTramp(msg, type, magnitude);
}

uint64_t AddHook(void* pawn, void* cls, void* array, float magnitude, uint8_t a5, uint8_t a6, int type)
{
    const uint64_t r = g_add(pawn, cls, array, magnitude, a5, a6, type);
    if (type < 0) {  // a magic hit-shader visual (Trigger_Magic_Shader_Hit_Effect's callback): its kind is the shader's form id
        g_shaderAdds.fetch_add(1, std::memory_order_relaxed);
        const int form = KindOf(static_cast<const uint8_t*>(cls));
        if (form != -1) NoteShaderAdd(form);
        return r;
    }
    const int b = Bucket(type);
    const int kind = KindOf(static_cast<const uint8_t*>(cls));
    if (kind >= 0 && b != kTypes - 1) g_kindOf[b].store(kind, std::memory_order_relaxed);
    g_adds.fetch_add(1, std::memory_order_relaxed);
    NoteAdd(pawn, b);
    return r;
}

uint64_t StopHook(void* pawn, int kind, uint8_t force, int type)
{
    auto* const p = static_cast<uint8_t*>(pawn);
    const int before = p ? RecordCount(p) : -1;
    const uint64_t r = g_stop(pawn, kind, force, type);
    if (before < 0 || RecordCount(p) != before + 1) return r;
    g_queued.fetch_add(1, std::memory_order_relaxed);
    if (!g_enabled.load(std::memory_order_relaxed)) return r;
    if (StartOnItsWay(pawn, type)) {
        g_kept.fetch_add(1, std::memory_order_relaxed);
        return r;
    }
    if (!TakeOffRecord(p, before)) return r;
    const uint64_t n = g_dropped.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= kMaxEventLines)
        Log("[starlight-load] a status-effect stop (type %d) found nothing to stop and no start of its type on its way: not kept for the next "
            "cast%s",
            type, n == kMaxEventLines ? " (no more of these lines; see the stats line)" : "");
    return r;
}

void ShaderTriggerHook(void* msg, int form, int part, int a4)
{
    g_shaderTriggers.fetch_add(1, std::memory_order_relaxed);
    NoteShaderTrigger(form);
    g_shaderTramp(msg, form, part, a4);
}

// The hit-shader remove handler's stop: (actor, the shader's form id as the kind, force, -1).
uint64_t ShaderStopHook(void* pawn, int form, uint8_t force, int type)
{
    auto* const p = static_cast<uint8_t*>(pawn);
    const int before = p ? RecordCount(p) : -1;
    const uint64_t r = g_stop(pawn, form, force, type);
    if (before < 0 || RecordCount(p) != before + 1) return r;
    g_shaderQueued.fetch_add(1, std::memory_order_relaxed);
    if (!g_enabled.load(std::memory_order_relaxed)) return r;
    if (ShaderOnItsWay(form)) {
        g_shaderKept.fetch_add(1, std::memory_order_relaxed);
        return r;
    }
    if (!TakeOffRecord(p, before)) return r;
    const uint64_t n = g_shaderDropped.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= kMaxEventLines)
        Log("[starlight-load] a magic hit shader's stop (form %08X) found nothing to stop and none of it on its way: not kept "
            "for its next use%s",
            static_cast<unsigned>(form), n == kMaxEventLines ? " (no more of these lines; see the stats line)" : "");
    return r;
}

bool IsText(const GameModule& game, const char* text, const void* at)
{
    const size_t n = strlen(text) + 1;
    return at && game.rdata.Contains(at) && game.rdata.Contains(static_cast<const uint8_t*>(at) + n - 1) && memcmp(at, text, n) == 0;
}

const char* Count(size_t n, const char* none, const char* many) { return n == 0 ? none : many; }

bool Discover(const GameModule& game, StarlightLoadFixInfo* d, const char** why)
{
    const auto startSends = FindAll(game.text, ParsePattern(kStartSend));
    const auto stopSends = FindAll(game.text, ParsePattern(kStopSend));
    if (startSends.size() != 1 || stopSends.size() != 1) {
        *why = Count(startSends.size() == 1 ? stopSends.size() : startSends.size(),
                     "the Light effect's commands not found (changed by an update or by another mod)",
                     "the Light effect's commands found more than once");
        return false;
    }
    const char* const name = reinterpret_cast<const char*>(RipTarget(startSends[0] + kStartSendName, 3, 7));
    if (!IsText(game, kCommandName, name) || reinterpret_cast<const char*>(RipTarget(stopSends[0] + kStopSendName, 3, 7)) != name) {
        *why = "the Light effect's command name differs";
        return false;
    }
    uint8_t* const lightStart = RipTarget(startSends[0] + kStartSendHandler, 3, 7);
    uint8_t* const lightStop = RipTarget(stopSends[0] + kStopSendHandler, 3, 7);
    const Pattern getter = ParsePattern(kGetter);

    const auto starts = FindAll(game.text, ParsePattern(kStartHandler));
    if (starts.size() != 1) { *why = Count(starts.size(), "the status-effect start handler not found (changed by an update or by another mod)", "the status-effect start handler found more than once"); return false; }
    uint8_t* const start = starts[0];
    if (start != lightStart) { *why = "the start handler is not Start_Light_Effect's"; return false; }
    const uint8_t* const g1 = RipTarget(start + kStartGetter, 1, 5);
    if (!game.text.Contains(g1) || !MatchesAt(g1, getter)) { *why = "the start handler's message getter differs"; return false; }

    const auto stops = FindAll(game.text, ParsePattern(kStopHandler));
    if (stops.size() != 1) { *why = Count(stops.size(), "the status-effect stop handler not found (changed by an update or by another mod)", "the status-effect stop handler found more than once"); return false; }
    uint8_t* const stopHandler = stops[0];
    if (stopHandler != lightStop) { *why = "the stop handler is not Start_Light_Effect's"; return false; }
    if (RipTarget(stopHandler + kStopHandlerGetter, 1, 5) != g1) { *why = "the stop handler's message getter differs"; return false; }
    uint8_t* const tail = stopHandler + kStopHandlerTail;
    uint8_t* const stop = RipTarget(tail, 1, 5);
    // the jump's target is checked (its rel32 is not part of the search): another program's retarget fails here
    if (!game.text.Contains(stop) || !MatchesAt(stop, ParsePattern(kStop))) { *why = "the status-effect stop differs"; return false; }

    const auto queues = FindAll(game.text, ParsePattern(kQueue));
    if (queues.size() != 1) { *why = Count(queues.size(), "the stop's queue for a later add not found", "the stop's queue for a later add found more than once"); return false; }
    bool callsRemove = false;
    for (size_t i = 0; i + 5 <= kStopScan && !callsRemove; ++i) {
        if (stop[i] != 0xE8) continue;
        const uint8_t* const t = RipTarget(stop + i, 1, 5);
        callsRemove = game.text.Contains(t) && queues[0] > t && static_cast<size_t>(queues[0] - t) < kQueueMaxOffset;
    }
    if (!callsRemove) { *why = "the stop does not call the remove holding the queue"; return false; }

    const auto sites = FindAll(game.text, ParsePattern(kAddSite));
    if (sites.size() != 1) { *why = Count(sites.size(), "the visual's add after its load not found (changed by an update or by another mod)", "the visual's add after its load found more than once"); return false; }
    uint8_t* const addSite = sites[0] + kAddCall;
    uint8_t* const add = RipTarget(addSite, 1, 5);
    // the call's target is checked (its rel32 is not part of the search): another program's retarget fails here
    if (!game.text.Contains(add) || !MatchesAt(add, ParsePattern(kAdd))) { *why = "the visual's add differs"; return false; }
    const Pattern endPattern = ParsePattern(kAddEnd);
    uint8_t* addEnd = nullptr;
    for (size_t i = 0; i + 5 <= kAddScan && !addEnd; ++i) {
        if (add[i] != 0xE8) continue;
        uint8_t* const t = RipTarget(add + i, 1, 5);
        if (game.text.Contains(t) && MatchesAt(t, endPattern)) addEnd = t;
    }
    if (!addEnd) { *why = "the add's check for queued stops not found"; return false; }

    const auto triggers = FindAll(game.text, ParsePattern(kShaderTrigger));
    if (triggers.size() != 1) { *why = Count(triggers.size(), "the magic hit-shader trigger handler not found (changed by an update or by another mod)", "the magic hit-shader trigger handler found more than once"); return false; }
    if (RipTarget(triggers[0] + kShaderTriggerGetter, 1, 5) != g1) { *why = "the hit-shader trigger handler's message getter differs"; return false; }
    const auto removes = FindAll(game.text, ParsePattern(kShaderRemove));
    if (removes.size() != 1) { *why = Count(removes.size(), "the magic hit-shader remove handler not found (changed by an update or by another mod)", "the magic hit-shader remove handler found more than once"); return false; }
    if (RipTarget(removes[0] + kShaderRemoveGetter, 1, 5) != g1) { *why = "the hit-shader remove handler's message getter differs"; return false; }
    // the call's target is checked (its rel32 is not part of the search): another program's retarget fails here
    if (RipTarget(removes[0] + kShaderRemoveStop, 1, 5) != stop) { *why = "the hit-shader remove handler does not call the status-effect stop"; return false; }

    d->shaderTrigger = triggers[0];
    d->shaderRemove = removes[0];
    d->shaderStopCall = removes[0] + kShaderRemoveStop;
    d->startHandler = start;
    d->stopHandler = stopHandler;
    d->stopTail = tail;
    d->stop = stop;
    d->queue = queues[0];
    d->addSite = addSite;
    d->add = add;
    d->addEnd = addEnd;
    return true;
}

bool WriteRel(uint8_t* at, uint8_t op, const uint8_t* to, size_t len)
{
    const int64_t rel = to - (at + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t b[8] = {op, 0, 0, 0, 0, 0xCC, 0xCC, 0xCC};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(b + 1, &r32, 4);
    return WriteCode(at, std::span<const uint8_t>(b, len));
}

void StubJump(uint8_t* at, const void* to)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(at, jmpAbs, 6);
    memcpy(at + 6, &to, 8);
}

void ResetKinds()
{
    for (auto& k : g_kindOf) k.store(-1, std::memory_order_relaxed);
}

}  // namespace

bool StarlightLoadFixDiscover(const GameModule& game, StarlightLoadFixInfo* out, const char** why)
{
    const char* w = "";
    const bool ok = Discover(game, out, &w);
    if (why) *why = w;
    return ok;
}

bool ApplyStarlightLoadFix()
{
    const GameModule& game = Game();
    if (g_installed) { Log("[starlight-load] fix already installed"); return true; }
    StarlightLoadFixInfo d{};
    const char* why = "";
    // The start handler's pattern starts with its own first 8 bytes (the ones the entry jump replaces), so another program's
    // hook there fails the search; a retargeted tail jump or add call fails the target checks in Discover.
    if (!Discover(game, &d, &why)) { Log("[starlight-load] %s: fix not installed", why); return false; }
    uint8_t* const mem = AllocNearGame(160);
    if (!mem) { Log("[starlight-load] no memory near the game's code: fix not installed"); return false; }
    // mem+0: the start handler's first 8 bytes, then jmp [rip] back to start+8; +32 / +48 / +64: jmp [rip] to the hooks
    memcpy(mem, d.startHandler, kStartEntry);
    StubJump(mem + kStartEntry, d.startHandler + kStartEntry);
    StubJump(mem + 32, reinterpret_cast<const void*>(&StartHook));
    StubJump(mem + 48, reinterpret_cast<const void*>(&AddHook));
    StubJump(mem + 64, reinterpret_cast<const void*>(&StopHook));
    // +80: the hit-shader trigger handler's first 5 bytes, then jmp [rip] back; +112 / +128: jmp [rip] to its hooks
    memcpy(mem + 80, d.shaderTrigger, kShaderTriggerEntry);
    StubJump(mem + 80 + kShaderTriggerEntry, d.shaderTrigger + kShaderTriggerEntry);
    StubJump(mem + 112, reinterpret_cast<const void*>(&ShaderTriggerHook));
    StubJump(mem + 128, reinterpret_cast<const void*>(&ShaderStopHook));
    DWORD old;
    if (!VirtualProtect(mem, 160, PAGE_EXECUTE_READ, &old)) { FreeOwnCode(mem); Log("[starlight-load] could not make the stub executable: fix not installed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), mem, 160);
    ResetKinds();
    g_startTramp = reinterpret_cast<StartFn>(mem);
    g_shaderTramp = reinterpret_cast<ShaderTriggerFn>(mem + 80);
    g_add = reinterpret_cast<AddFn>(d.add);
    g_stop = reinterpret_cast<StopFn>(d.stop);
    g_mem = mem;
    // The add and the stop first (each a single call or jump: on its own the game's behaviour), the start handler last.
    uint8_t addBefore[5], tailBefore[5], shaderStopBefore[5], startBefore[kStartEntry];
    memcpy(addBefore, d.addSite, 5);
    memcpy(tailBefore, d.stopTail, 5);
    memcpy(shaderStopBefore, d.shaderStopCall, 5);
    memcpy(startBefore, d.startHandler, kStartEntry);
    bool ok = WriteRel(d.addSite, 0xE8, mem + 48, 5);
    ok = ok && WriteRel(d.stopTail, 0xE9, mem + 64, 5);
    ok = ok && WriteRel(d.shaderStopCall, 0xE8, mem + 128, 5);
    ok = ok && WriteRel(d.startHandler, 0xE9, mem + 32, kStartEntry);
    ok = ok && WriteRel(d.shaderTrigger, 0xE9, mem + 112, kShaderTriggerEntry);
    if (!ok) {
        WriteCode(d.addSite, std::span<const uint8_t>(addBefore, 5));
        WriteCode(d.stopTail, std::span<const uint8_t>(tailBefore, 5));
        WriteCode(d.shaderStopCall, std::span<const uint8_t>(shaderStopBefore, 5));
        WriteCode(d.startHandler, std::span<const uint8_t>(startBefore, kStartEntry));
        g_startTramp = nullptr;
        g_shaderTramp = nullptr;
        g_add = nullptr;
        g_stop = nullptr;
        g_mem = nullptr;
        FreeOwnCode(mem);
        Log("[starlight-load] could not patch the status-effect handlers: fix not installed");
        return false;
    }
    g_info = d;
    g_info.trampoline = mem;
    g_info.startHook = reinterpret_cast<void*>(&StartHook);
    g_info.addHook = reinterpret_cast<void*>(&AddHook);
    g_info.stopHook = reinterpret_cast<void*>(&StopHook);
    g_info.shaderTrampoline = mem + 80;
    g_info.shaderTriggerHook = reinterpret_cast<void*>(&ShaderTriggerHook);
    g_info.shaderStopHook = reinterpret_cast<void*>(&ShaderStopHook);
    g_installed = true;
    Log("[starlight-load] start handler exe+0x%llX, stop handler exe+0x%llX (stop exe+0x%llX, its queue exe+0x%llX), add exe+0x%llX "
        "(called at exe+0x%llX, end check exe+0x%llX), hit-shader trigger exe+0x%llX / remove exe+0x%llX (its stop at exe+0x%llX): "
        "fix installed",
        static_cast<unsigned long long>(d.startHandler - game.base), static_cast<unsigned long long>(d.stopHandler - game.base),
        static_cast<unsigned long long>(d.stop - game.base), static_cast<unsigned long long>(d.queue - game.base),
        static_cast<unsigned long long>(d.add - game.base), static_cast<unsigned long long>(d.addSite - game.base),
        static_cast<unsigned long long>(d.addEnd - game.base), static_cast<unsigned long long>(d.shaderTrigger - game.base),
        static_cast<unsigned long long>(d.shaderRemove - game.base), static_cast<unsigned long long>(d.shaderStopCall - game.base));
    return true;
}

// Live: a change is logged (installed only), so a switch made while the game runs can be confirmed from the log.
void SetStarlightLoadFixEnabled(bool enabled)
{
    const bool was = g_enabled.exchange(enabled);
    if (was != enabled && g_startTramp) Log("[starlight-load] StarlightLoadFix switched %s while the game runs", enabled ? "on" : "off");
}

void LogStarlightLoadFixStats()
{
    const uint64_t dr = g_dropped.load(), k = g_kept.load(), sdr = g_shaderDropped.load(), sk = g_shaderKept.load();
    if (!g_installed || (dr == g_droppedLogged && k == g_keptLogged && sdr == g_shaderDroppedLogged && sk == g_shaderKeptLogged)) return;
    Log("[starlight-load] status-effect stops that found nothing to stop: %llu not kept for the next cast, %llu kept (a start was "
        "on its way); %llu starts, %llu visuals added after them (%llu hit-shader visuals: see the hit-shader line)",
        static_cast<unsigned long long>(dr), static_cast<unsigned long long>(k), static_cast<unsigned long long>(g_starts.load()),
        static_cast<unsigned long long>(g_adds.load()), static_cast<unsigned long long>(g_shaderAdds.load()));
    if (sdr != g_shaderDroppedLogged || sk != g_shaderKeptLogged)
        Log("[starlight-load] magic hit-shader stops that found nothing to stop: %llu not kept for the shader's next use, %llu kept "
            "(that shader was on its way); %llu hit-shader triggers",
            static_cast<unsigned long long>(sdr), static_cast<unsigned long long>(sk), static_cast<unsigned long long>(g_shaderTriggers.load()));
    g_droppedLogged = dr;
    g_keptLogged = k;
    g_shaderDroppedLogged = sdr;
    g_shaderKeptLogged = sk;
}

bool StarlightLoadFixState(StarlightLoadFixInfo* out, StarlightLoadFixCounters* counters)
{
    if (!g_installed) return false;
    if (out) *out = g_info;
    if (counters) {
        counters->starts = g_starts.load();
        counters->adds = g_adds.load();
        counters->shaderAdds = g_shaderAdds.load();
        counters->queued = g_queued.load();
        counters->dropped = g_dropped.load();
        counters->kept = g_kept.load();
        counters->shaderTriggers = g_shaderTriggers.load();
        counters->shaderQueued = g_shaderQueued.load();
        counters->shaderDropped = g_shaderDropped.load();
        counters->shaderKept = g_shaderKept.load();
    }
    return true;
}

void StarlightLoadFixTestRedirect(void* fakeStart, void* fakeAdd, void* fakeStop, void* fakeShaderTrigger)
{
    if (fakeShaderTrigger) g_shaderTramp = reinterpret_cast<ShaderTriggerFn>(fakeShaderTrigger);
    if (fakeStart) g_startTramp = reinterpret_cast<StartFn>(fakeStart);
    if (fakeAdd) g_add = reinterpret_cast<AddFn>(fakeAdd);
    if (fakeStop) g_stop = reinterpret_cast<StopFn>(fakeStop);
}

void StarlightLoadFixTestNow(uint64_t ms) { g_testNow = ms; }

void StarlightLoadFixTestResetKinds() { ResetKinds(); }

}  // namespace opf
