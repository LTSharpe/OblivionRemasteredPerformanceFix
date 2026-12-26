// The game's own message boxes, noted for CrashReport / HangReport (worker boxrecord, 2026-12-23; S-160, GitHub issue 125,
// found and reported by MikalaiKryvusha). No key of its own: part of [General] CrashReport.
//
// The gap: when the engine cannot go on it opens a message box (its "Out of video memory" one, for example)
// on whatever thread asked, without an owner window, so the box is often hidden behind the game. While it is open the
// game may stand still, and our hang record did not say why; a click on it ends the game with exit code 0, and our crash
// record wrote nothing, because code 0 is also the normal end.
//
// What the game program can open a box with (build 19115871, its whole import table): MessageBoxW (four calls: window
// registration, OpenSSL, the console help), MessageBoxA (the old engine: its fatal error box, exe+0x65D27B1, followed by
// ExitProcess(0); its assert box, exe+0x67CA922; an "Error" box, exe+0x652ED72; its warning handler, exe+0x691B460, which
// HavokPickWarningGuard also knows) and CreateDialogParamW (one call, exe+0xF5678E: the engine's own dialog, UE 5.3
// WindowsPlatformMisc.cpp FWindowsDialog::Show, whose object is the call's last argument: text at +0x00, title at +0x10).
// The three imports of the exe are redirected to the wrappers below. A box that another module opens (a driver, an overlay,
// another mod, Windows itself, the C runtime's own abort box) does not come through here and stays unseen; so do boxes of
// ours, of which there are none.
//
// A wrapper notes the thread, title, text (bounded, the Windows user and computer name blanked), the calls that led to it and
// the free memory at that moment, writes one log line, then calls the function that was in the import slot before, with the
// same arguments, and returns its result; the thread's last error is kept both ways. The box looks and behaves as before.
//
// The text is taken when the box opens: nothing is asked of a window later. The engine's dialog returns to its own message
// loop at once, so its end is seen by the watchdog asking Windows which thread owns the window handle
// (GetWindowThreadProcessId: reads a table, sends no message, cannot hang).
//
// No heap, no lock (the log line through try-locks only): a box can come up while the game is in any state.
#include "common.h"

#include <intrin.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>

namespace opf {
namespace {

constexpr int kEntries = 8;          // the newest boxes; an open one is never replaced
constexpr size_t kWide = 1024;       // characters read of a text (what is kept is less: MessageBoxNote)
constexpr int kMaxLogLines = 40;
constexpr double kExitAfterS = 30;   // a box answered this long before the game's end is taken as its reason
constexpr double kQuitAfterS = 3;    // when the game was asked to quit after it: later than this it is the player's own quit

enum Kind : int { kBoxW = 0, kBoxA, kDialog };
enum State : int { kFree = 0, kFilling, kReady };

struct Entry {
    std::atomic<int> state;
    std::atomic<uint64_t> closeQpc;  // 0 while open
    std::atomic<uint64_t> window;    // kDialog: its handle
    std::atomic<bool> named;
    std::atomic<bool> failed;        // Windows could not open it
    int kind;
    MessageBoxNote n;
};
Entry g_entries[kEntries];
std::atomic<uint64_t> g_nextId{1};
std::atomic<int> g_logLines{0};

using BoxWFn = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
using BoxAFn = int(WINAPI*)(HWND, LPCSTR, LPCSTR, UINT);
using DialogFn = HWND(WINAPI*)(HINSTANCE, LPCWSTR, HWND, DLGPROC, LPARAM);
using WindowThreadFn = DWORD(WINAPI*)(HWND, LPDWORD);
BoxWFn g_realW = nullptr;
BoxAFn g_realA = nullptr;
DialogFn g_realDialog = nullptr;
WindowThreadFn g_windowThread = nullptr;

uint64_t Now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return static_cast<uint64_t>(q.QuadPart); }
double Seconds(uint64_t from, uint64_t to)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return to > from && f.QuadPart ? static_cast<double>(to - from) / static_cast<double>(f.QuadPart) : 0.0;
}

// ---- texts ----
// At most max characters from p that can be read now, up to a terminator; 0: none
template <class C> size_t CopyText(const C* p, size_t max, C* out)
{
    size_t n = 0;
    __try {
        while (n < max) {
            // a page at a time: a text may end right before memory that cannot be read
            const size_t inPage = (4096 - (reinterpret_cast<uintptr_t>(p + n) & 4095)) / sizeof(C);
            const size_t step = inPage ? inPage : 1;
            if (!ReadableRange(p + n, step * sizeof(C))) break;
            for (size_t k = 0; k < step && n < max; ++k, ++n)
                if (!(out[n] = p[n])) return n;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    out[n] = 0;
    return n;
}

// in -> one line of UTF-8 in out: line ends and runs of blanks as one blank, the PC's private names (log.cpp) and any name
// after "\Users\" replaced, cut with "..." when it is too long
void Clean(const wchar_t* in, char* out, size_t cap)
{
    static const wchar_t* const kUser = L"<user>";
    wchar_t w[kWide + 64];
    size_t o = 0;
    auto put = [&](const wchar_t* t) { while (*t && o < kWide) w[o++] = *t++; };
    for (size_t i = 0; in[i] && o < kWide;) {
        bool pc = false;
        if (const size_t len = i && iswalnum(in[i - 1]) ? 0 : PrivateNameAt(in + i, &pc)) {
            put(pc ? L"<pc>" : kUser);
            i += len;
            continue;
        }
        if (const size_t start = UserFolderStart(in + i)) {
            for (size_t k = 0; k < start && o < kWide; ++k) w[o++] = in[i++];
            const size_t len = UserFolderLength(in + i);
            if (len) put(kUser);
            i += len;
            continue;
        }
        const wchar_t c = in[i++];
        if (c <= 32) { if (o && w[o - 1] != L' ') w[o++] = L' '; }
        else w[o++] = c;
    }
    while (o && w[o - 1] == L' ') --o;
    // whole characters that fit, with room for "..."
    size_t n = 0;
    bool cut = false;
    for (size_t i = 0; i < o;) {
        const int units = w[i] >= 0xD800 && w[i] < 0xDC00 && i + 1 < o ? 2 : 1;
        char u[8];
        const int b = WideCharToMultiByte(CP_UTF8, 0, w + i, units, u, sizeof u, nullptr, nullptr);
        if (b <= 0 || n + static_cast<size_t>(b) + 4 > cap) { cut = b > 0; break; }
        memcpy(out + n, u, static_cast<size_t>(b));
        n += static_cast<size_t>(b);
        i += static_cast<size_t>(units);
    }
    if (cut) { memcpy(out + n, "...", 3); n += 3; }
    out[n] = 0;
}

// kind kBoxW: a wide text; kBoxA: one in the PC's code page; kDialog: an FString { wchar_t* data; int32 num, max }
void TakeText(int kind, const void* p, char* out, size_t cap)
{
    wchar_t w[kWide + 1];
    w[0] = 0;
    if (kind == kBoxA) {
        char a[kWide + 1];
        a[0] = 0;
        if (p && CopyText(static_cast<const char*>(p), kWide, a))
            w[MultiByteToWideChar(CP_ACP, 0, a, static_cast<int>(strlen(a)), w, kWide)] = 0;
    } else if (kind == kBoxW) {
        if (p) CopyText(static_cast<const wchar_t*>(p), kWide, w);
    } else if (ReadableRange(p, 16)) {
        const wchar_t* data;
        int32_t num, max;
        memcpy(&data, p, 8);
        memcpy(&num, static_cast<const uint8_t*>(p) + 8, 4);
        memcpy(&max, static_cast<const uint8_t*>(p) + 12, 4);
        if (data && num > 0 && num <= max && max < (1 << 24))
            CopyText(data, static_cast<size_t>(num) - 1 < kWide ? static_cast<size_t>(num) - 1 : kWide, w);
    }
    Clean(w, out, cap);
}

// ---- the notes ----
int TakeEntry()
{
    int best = -1;
    for (int i = 0; i < kEntries; ++i) {
        int st = kFree;
        if (g_entries[i].state.compare_exchange_strong(st, kFilling)) return i;
        if (st != kReady || !g_entries[i].closeQpc.load()) continue;
        if (best < 0 || g_entries[i].n.openQpc < g_entries[best].n.openQpc) best = i;
    }
    int st = kReady;
    return best >= 0 && g_entries[best].closeQpc.load() && g_entries[best].state.compare_exchange_strong(st, kFilling) ? best : -1;
}

void Place(uint64_t pc, char* out, size_t cap)
{
    const GameModule& g = Game();
    const uint64_t base = reinterpret_cast<uint64_t>(g.base);
    if (pc >= base && pc < base + g.sizeOfImage) snprintf(out, cap, "exe+0x%llX", static_cast<unsigned long long>(pc - base));
    else snprintf(out, cap, "other code");
}

void WriteLog(const char* line)
{
    if (g_logLines.fetch_add(1) < kMaxLogLines) LogCrashTry(line, false);
}

void MemoryText(const MessageBoxNote& n, char* out, size_t cap)
{
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    char v[96] = "free video memory not known yet";
    if (n.vramBudget)
        snprintf(v, sizeof v, "free video memory %.1f of %.1f GB", static_cast<double>(n.vramFree) / kGB, static_cast<double>(n.vramBudget) / kGB);
    snprintf(out, cap, "%s, free commit %.1f of %.1f GB", v, static_cast<double>(n.commitFree) / kGB, static_cast<double>(n.commitLimit) / kGB);
}

__declspec(noinline) int Opening(int kind, const void* text, const void* title, const void* caller)
{
    const int i = TakeEntry();
    if (i < 0) return -1;
    Entry& e = g_entries[i];
    MessageBoxNote& n = e.n;
    n = MessageBoxNote{};
    n.id = g_nextId.fetch_add(1);
    n.tid = GetCurrentThreadId();
    n.openQpc = Now();
    e.kind = kind;
    TakeText(kind, text, n.text, sizeof n.text);
    TakeText(kind, title, n.title, sizeof n.title);
    CrashReportThreadName(n.tid, n.thread, sizeof n.thread);
    // the calls that led here, from the game's call on (our own frames above it left out)
    void* pc[32];
    const int got = CaptureStackBackTrace(0, 32, pc, nullptr);
    int from = 0;
    while (from < got && pc[from] != caller) ++from;
    if (from == got) n.pc[n.depth++] = reinterpret_cast<uint64_t>(caller);
    for (int k = from; k < got && n.depth < MessageBoxNote::kDepth; ++k) n.pc[n.depth++] = reinterpret_cast<uint64_t>(pc[k]);
    // video memory: the monitor thread's last look (once a second), so that nothing here waits for a graphics driver
    uint64_t used = 0, budget = 0;
    if (LatestGameVram(&used, &budget)) {
        n.vramBudget = budget;
        n.vramFree = budget > used ? budget - used : 0;
    }
    MEMORYSTATUSEX ms{sizeof ms};
    if (GlobalMemoryStatusEx(&ms)) {
        n.commitFree = ms.ullAvailPageFile;
        n.commitLimit = ms.ullTotalPageFile;
    }
    e.closeQpc.store(0);
    e.window.store(0);
    e.named.store(false);
    e.failed.store(false);
    e.state.store(kReady, std::memory_order_release);

    char from5[160] = "";
    for (int k = 0, at = 0; k < n.depth && k < 5; ++k) {
        char f[32];
        Place(n.pc[k], f, sizeof f);
        at += snprintf(from5 + at, sizeof from5 - at, "%s%s", k ? " < " : "", f);
    }
    char mem[160], line[1000];
    MemoryText(n, mem, sizeof mem);
    snprintf(line, sizeof line, "[box] the game shows a message box: \"%s\" (title \"%s\"; thread %lu%s%s; called from %s; %s)", n.text, n.title,
             n.tid, n.thread[0] ? " " : "", n.thread, from5, mem);
    WriteLog(line);
    CrashEvent(kEvNote, 0, 0, 0, "box opened");
    return i;
}

void Closed(Entry& e, bool failed)
{
    if (failed) e.failed.store(true);
    uint64_t none = 0;
    const uint64_t now = Now();
    if (!e.closeQpc.compare_exchange_strong(none, now | 1)) return;
    char line[200];
    if (failed) snprintf(line, sizeof line, "[box] Windows could not show that message box (thread %lu)", e.n.tid);
    else snprintf(line, sizeof line, "[box] the message box of thread %lu was closed after %.0f s", e.n.tid, Seconds(e.n.openQpc, now));
    WriteLog(line);
    CrashEvent(kEvNote, 0, 0, 0, failed ? "box failed" : "box closed");
}

int WINAPI BoxWHook(HWND owner, LPCWSTR text, LPCWSTR title, UINT type)
{
    const DWORD before = GetLastError();
    const int i = Opening(kBoxW, text, title, _ReturnAddress());
    SetLastError(before);
    const int r = g_realW(owner, text, title, type);
    const DWORD after = GetLastError();
    if (i >= 0) Closed(g_entries[i], r == 0);
    SetLastError(after);
    return r;
}

int WINAPI BoxAHook(HWND owner, LPCSTR text, LPCSTR title, UINT type)
{
    const DWORD before = GetLastError();
    const int i = Opening(kBoxA, text, title, _ReturnAddress());
    SetLastError(before);
    const int r = g_realA(owner, text, title, type);
    const DWORD after = GetLastError();
    if (i >= 0) Closed(g_entries[i], r == 0);
    SetLastError(after);
    return r;
}

HWND WINAPI DialogHook(HINSTANCE module, LPCWSTR dialog, HWND owner, DLGPROC proc, LPARAM object)
{
    const DWORD before = GetLastError();
    const auto* o = reinterpret_cast<const uint8_t*>(object);
    const int i = Opening(kDialog, o, o ? o + 0x10 : nullptr, _ReturnAddress());
    SetLastError(before);
    const HWND h = g_realDialog(module, dialog, owner, proc, object);
    const DWORD after = GetLastError();
    if (i >= 0) {
        if (h) g_entries[i].window.store(reinterpret_cast<uint64_t>(h));
        else Closed(g_entries[i], true);
    }
    SetLastError(after);
    return h;
}

bool Copy(const Entry& e, MessageBoxNote* out)
{
    if (e.state.load(std::memory_order_acquire) != kReady) return false;
    const uint64_t id = e.n.id;
    *out = e.n;
    out->closeQpc = e.closeQpc.load();
    out->named = e.named.load();
    out->failed = e.failed.load();
    std::atomic_thread_fence(std::memory_order_acquire);
    return e.state.load(std::memory_order_relaxed) == kReady && e.n.id == id && out->id == id;
}

}  // namespace

int InstallMessageBoxRecord()
{
    if (const HMODULE u = GetModuleHandleW(L"user32.dll"))
        g_windowThread = reinterpret_cast<WindowThreadFn>(GetProcAddress(u, "GetWindowThreadProcessId"));
    int n = 0;
    n += CrashReportRedirectImport("USER32.dll", "MessageBoxW", reinterpret_cast<void*>(&BoxWHook), reinterpret_cast<void**>(&g_realW));
    n += CrashReportRedirectImport("USER32.dll", "MessageBoxA", reinterpret_cast<void*>(&BoxAHook), reinterpret_cast<void**>(&g_realA));
    n += CrashReportRedirectImport("USER32.dll", "CreateDialogParamW", reinterpret_cast<void*>(&DialogHook), reinterpret_cast<void**>(&g_realDialog));
    Log("[box] the game's own message boxes are noted here and in the crash report when one opens (%d of its 3 ways to open one found)", n);
    return n;
}

const void* MessageBoxRecordBehind(const void* fn)
{
    if (fn == reinterpret_cast<const void*>(&BoxAHook)) return reinterpret_cast<const void*>(g_realA);
    if (fn == reinterpret_cast<const void*>(&BoxWHook)) return reinterpret_cast<const void*>(g_realW);
    if (fn == reinterpret_cast<const void*>(&DialogHook)) return reinterpret_cast<const void*>(g_realDialog);
    return fn;
}

void MessageBoxRecordTick()
{
    if (!g_windowThread) return;
    for (Entry& e : g_entries) {
        if (e.state.load(std::memory_order_acquire) != kReady || e.kind != kDialog || e.closeQpc.load()) continue;
        const uint64_t h = e.window.load();
        if (h && g_windowThread(reinterpret_cast<HWND>(h), nullptr) != e.n.tid) Closed(e, false);
    }
}

int MessageBoxNotes(MessageBoxNote* out, int max, uint64_t nowQpc, double maxAgeS)
{
    int n = 0;
    for (const Entry& e : g_entries) {
        MessageBoxNote c;
        if (!Copy(e, &c) || (c.closeQpc && Seconds(c.closeQpc, nowQpc) > maxAgeS)) continue;
        // newest first; an open box before any answered one
        int at = 0;
        while (at < n && ((!out[at].closeQpc && c.closeQpc) || (!out[at].closeQpc == !c.closeQpc && out[at].openQpc >= c.openQpc))) ++at;
        if (at >= max) continue;
        for (int k = (n < max ? n : max - 1); k > at; --k) out[k] = out[k - 1];
        out[at] = c;
        if (n < max) ++n;
    }
    return n;
}

void MessageBoxNamed(uint64_t id)
{
    for (Entry& e : g_entries)
        if (e.state.load(std::memory_order_acquire) == kReady && e.n.id == id) e.named.store(true);
}

bool MessageBoxAtExit(DWORD caller, uint64_t quitQpc, uint64_t nowQpc, MessageBoxNote* out)
{
    // which one, if several count: the one the ending thread has just answered, then one still open, then the newest
    int best = -1;
    for (Entry& e : g_entries) {
        MessageBoxNote c;
        if (!Copy(e, &c)) continue;
        if (!c.closeQpc && c.tid == caller) {  // its own thread goes on (it ends the game): the box has just been answered
            uint64_t none = 0;
            e.closeQpc.compare_exchange_strong(none, nowQpc | 1);
            c.closeQpc = e.closeQpc.load();
        }
        if (c.closeQpc) {
            // asked to quit after the box: at once is the box's doing, later the player's (the shutdown itself can take ~10 s)
            const bool quit = quitQpc > c.closeQpc;
            if (Seconds(c.closeQpc, quit ? quitQpc : nowQpc) > (quit ? kQuitAfterS : kExitAfterS)) continue;
        }
        const int rank = !c.closeQpc ? 1 : c.tid == caller && Seconds(c.closeQpc, nowQpc) < 2 ? 2 : 0;
        if (rank < best || (rank == best && out->openQpc > c.openQpc)) continue;
        *out = c;
        best = rank;
    }
    return best >= 0;
}

void MessageBoxSentence(const MessageBoxNote& n, bool ending, uint64_t nowQpc, char* out, size_t cap)
{
    const char* const text = n.text[0] ? n.text : "(a message box without a readable text)";
    if (ending)
        snprintf(out, cap, "%s: \"%s\" (title \"%s\")", n.closeQpc ? "The game closed after this message" : "The game closed while this message was open",
                 text, n.title);
    else if (!n.closeQpc)
        snprintf(out, cap, "The game shows this message and waits for a click on it (it can be hidden behind the game window): \"%s\" (title \"%s\", "
                 "open for %.0f s, thread %lu%s%s)", text, n.title, Seconds(n.openQpc, nowQpc), n.tid, n.thread[0] ? " " : "", n.thread);
    else
        snprintf(out, cap, "The game showed this message %.0f s before this record%s: \"%s\" (title \"%s\")", Seconds(n.openQpc, nowQpc),
                 n.failed ? " (Windows could not show it)" : " (it was closed)", text, n.title);
}

void MessageBoxMemoryText(const MessageBoxNote& n, char* out, size_t cap) { MemoryText(n, out, cap); }

// ---- self-test ----
void MessageBoxRecordTestSetup(void* realW, void* realA, void* realDialog, void* windowThread)
{
    ReadPrivateNames();
    g_realW = reinterpret_cast<BoxWFn>(realW);
    g_realA = reinterpret_cast<BoxAFn>(realA);
    g_realDialog = reinterpret_cast<DialogFn>(realDialog);
    g_windowThread = reinterpret_cast<WindowThreadFn>(windowThread);
    for (Entry& e : g_entries) e.state.store(kFree);
    g_logLines.store(0);
}

void MessageBoxRecordTestHooks(void** w, void** a, void** dialog)
{
    *w = reinterpret_cast<void*>(&BoxWHook);
    *a = reinterpret_cast<void*>(&BoxAHook);
    *dialog = reinterpret_cast<void*>(&DialogHook);
}

void MessageBoxRecordTestAge(double seconds)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const uint64_t d = static_cast<uint64_t>(seconds * static_cast<double>(f.QuadPart));
    for (Entry& e : g_entries) {
        if (e.state.load() != kReady) continue;
        e.n.openQpc -= d;
        if (const uint64_t c = e.closeQpc.load()) e.closeQpc.store(c - d);
    }
}

}  // namespace opf
