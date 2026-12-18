// IdleEstimate (S-051, worker idleest 2026-12-14): the estimate of an idle build (MapPageAhead's spare map page,
// GpuMenuShotSpare's placeholder texture) = the largest of the last 4 builds' costs. Both rules refuse a build when busy time
// + the estimate is over their 25 ms budget. Before this, one slow build (17.1 ms page, 24.1 ms placeholder in the mapdrift
// session) pushed the estimate over the budget, nothing was built again, so the slow sample never left the window and the
// spares were off for the rest of the session (findings "mapdrift").
//
// The ageing rule: an open (map open, menu run) whose calm frames would fit a normal build (the caller's test) but which is
// refused by the estimate counts as one blocked try. After `gap` blocked tries the largest sample is set aside, so the
// estimate falls to the next-largest one (or the start value when none is left) and the next calm open may build again
// (a set-aside slot stays empty until the ring reaches it: "the last 4" is then "up to 4"). With an empty window the caller
// may pass its start value (MapPageAhead: the last loading-screen build, which includes streaming) to be set aside the same way.
// That build is a probe. The red-frame guard (user: idle builds never cause a red frame): while a set-aside sample is
// remembered (`lastAside`, the largest since the last build that fitted), a build is refused when busy time + that sample
// reaches 28 ms (the yardstick's red line; no margin). So after a set-aside a build is made only where even a repeat of the
// worst cost seen would stay under 28 ms; a machine whose builds are always that slow stays at stock (no idle builds).
// If a build still over-runs (busy + cost >= 28 ms: the cost grew) the gap doubles (3, 6, 12, 24, 48 opens) and the sample is
// remembered for the guard; a build under 28 ms brings the gap back to 3 and forgets the guard sample. The callers' comfort
// margin (MapPageAhead 1.25 x the estimate) decides admission only, never the back-off.
// One outlier among normal builds (mapplay 2026-12-15): a single 16.2 ms page build (normal: ~8-10 ms) refused the next two map opens'
// builds, and each of those opens then built its page inside the open frame (+12 ms: 42.4 instead of 30.4). `Est` therefore
// leaves the largest sample out of the estimate when at least two other builds are in the window and a repeat of that
// largest one now would still end under the red line. The caller's 25 ms budget then judges the next-largest one.
// Only the moment of the build changes: the same object is made, so the result is identical to stock (the spare is the page
// or texture the game's own call would make at the open).
#pragma once
#include <cstdint>
#include <cstdio>

namespace opf {

struct IdleEstimate {
    static constexpr int kN = 4;
    static constexpr int kGapStart = 3;
    static constexpr int kGapMax = 48;
    double s[kN] = {};       // the last builds' costs (ms; 0 = none)
    int at = 0;
    int blocked = 0;         // opens refused only by the estimate since the last build or set-aside
    int gap = kGapStart;     // blocked opens before the largest sample is set aside
    int asideSinceBuild = 0; // samples set aside since the last build (> 0: the next build is a probe)
    double lastAside = 0;    // the largest sample set aside (or over-run) since the last build under the red line (the guard)
    uint64_t asides = 0, backoffs = 0, slowBuilds = 0, overs = 0;

    double Max() const
    {
        double m = 0;
        for (double x : s) m = x > m ? x : m;
        return m;
    }
    // The estimate for a build after `busyMs` of work: the largest sample, or the next-largest when the largest is a single
    // outlier (two or more others) whose repeat would not make a red frame now.
    double Est(double busyMs, double redMs) const
    {
        double a = 0, b = 0;
        int n = 0;
        for (double x : s) {
            if (x <= 0) continue;
            ++n;
            if (x > a) b = a, a = x;
            else if (x > b) b = x;
        }
        return n >= 3 && busyMs + a < redMs ? b : a;
    }
    // The red-frame guard: a build now could repeat the worst cost set aside and end over `redMs`.
    bool RedRisk(double busyMs, double redMs) const { return lastAside > 0 && busyMs + lastAside >= redMs; }
    // An open refused by the estimate while its frames would fit a build at the start estimate: counts toward the set-aside.
    // `start` (optional): the caller's measured start value, set aside (zeroed) when the window is empty. Returns the value
    // set aside now (ms), or 0 when none was.
    double NoteBlocked(double* start = nullptr)
    {
        if (++blocked < gap) return 0;
        int k = -1;
        for (int i = 0; i < kN; ++i)
            if (s[i] > 0 && (k < 0 || s[i] > s[k])) k = i;
        blocked = 0;
        double was = 0;
        if (k >= 0) {
            was = s[k];
            s[k] = 0;
            lastAside = was > lastAside ? was : lastAside;
        } else if (start && *start > 0) {
            was = *start;  // a loading-screen build (streaming included): not a guard sample
            *start = 0;
        } else {
            return 0;
        }
        ++asideSinceBuild;
        ++asides;
        return was;
    }
    // A build of `ms`; `slow` = this cost alone would refuse the next try (the caller's admission test, margin included);
    // `over` = it over-ran the red line (busy + cost >= 28 ms). Returns true when the gap grew (a probe over-ran).
    bool Add(double ms, bool slow, bool over)
    {
        s[at] = ms;
        at = (at + 1) % kN;
        blocked = 0;
        bool grew = false;
        if (slow) ++slowBuilds;
        if (over) {
            ++overs;
            lastAside = ms > lastAside ? ms : lastAside;
            if (asideSinceBuild > 0 && gap < kGapMax) {
                gap = gap * 2 > kGapMax ? kGapMax : gap * 2;
                ++backoffs;
                grew = true;
            }
        } else {
            gap = kGapStart;
            lastAside = 0;
        }
        asideSinceBuild = 0;
        return grew;
    }
    // log lines about slow builds / set-asides: the first 10, then every 10th (the stats line keeps the totals)
    static bool LogDue(uint64_t n) { return n <= 10 || n % 10 == 0; }
};

// What the frame of a slow idle build was doing (logged with the slow build, so the logs tell whether slow builds are rare
// outliers and of what kind): page faults and private bytes across the build, the game thread's CPU cycles in it (the same
// work at fewer cycles per ms = the thread waited or was preempted), async loading and a level added to the world in this frame.
// Needs common.h and psapi.h before it (opf's GcPassAfterBusy* declarations).
struct IdleCause {
    uint64_t faults = 0, privBytes = 0, cycles = 0;
};
inline IdleCause IdleCauseNow()
{
    IdleCause c;
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm)) {
        c.faults = pm.PageFaultCount;
        c.privBytes = pm.PrivateUsage;
    }
    ULONG64 cy = 0;
    if (QueryThreadCycleTime(GetCurrentThread(), &cy)) c.cycles = cy;
    return c;
}
inline void IdleCauseText(const IdleCause& a, const IdleCause& b, double ms, char* out, size_t n)
{
    const bool gc = GcPassAfterBusyInstalled();
    const double mcyc = static_cast<double>(b.cycles - a.cycles) / 1e6;
    snprintf(out, n, "%llu page faults, %+.1f MB private, %.1f M game-thread cycles (%.0f per us), async loading %s, a level added %s",
             static_cast<unsigned long long>(b.faults - a.faults),
             (static_cast<double>(b.privBytes) - static_cast<double>(a.privBytes)) / (1024.0 * 1024.0), mcyc,
             ms > 0 ? mcyc * 1000.0 / ms : 0.0, !gc ? "unknown" : GcTimerAsyncLoading() ? "yes" : "no",
             !gc ? "unknown" : GcPassAfterBusyAddRecent() ? "this or the last frame" : "no");
}

}  // namespace opf
