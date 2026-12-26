// RtSceneBufferKeep self-test, included by selftest.cpp: FRayTracingScene::Create's TLAS size
// check and its three buffer creations on the mapped exe, the patch, and the stub's decisions run through a thunk that
// does the game's "cmp need,size" first: the game's way in mode 2, no re-creation for a smaller need in mode 1.
#pragma once

namespace rts {

// LoadPeakUploadPoolsStay (S-115): the upload pools' own decision, as a series of looks at one loading screen
inline void LoadPeakUploadSelfTest()
{
    using namespace opf;
    using V = LoadPeakUploadVerdict;
    struct Screen {
        LoadPeakUploadLook in;
        LoadPeakUploadState st;
        uint64_t peak;
        Screen(int key, uint64_t budget, uint64_t before) : peak(before)
        {
            in.key = key;
            in.on = true;
            in.budget = budget;
            in.reserve = 4096;
            in.late = 0;
            in.facts.screen = 7;
            in.facts.loading = true;
        }
        // travel: 0 none, 1 pending, 2 was pending; since: frames since the play world changed, -1 = it has not
        bool Look(uint32_t ms, uint32_t frames, int travel, int since, uint64_t used)
        {
            in.sinceMs = ms;
            in.facts.frames = frames;
            in.facts.travelSeen = travel != 0;
            in.facts.travelNow = travel == 1;
            in.facts.worldChanged = since >= 0;
            in.facts.sinceChange = since >= 0 ? static_cast<uint32_t>(since) : 0;
            in.used = used;
            in.today = LoadPeakKeepsDecide(in.on, in.facts.loading ? 1 : 0, used, peak, in.budget, 2560);
            if (used > peak) peak = used;
            return LoadPeakUploadStep(in, &st);
        }
    };
    {   // the load of 2026-12-22 (budget 12581 MB)
        Screen s(1, 12581, 11812);
        const bool a = s.Look(700, 1, 1, -1, 11812), b = s.Look(1800, 40, 1, 32, 7923), c = s.Look(4300, 45, 2, 34, 9900),
                   d = s.Look(6500, 90, 2, 80, 10236);
        Check(!a && !b && !c && !d && s.st.verdict == V::Keep && !s.st.missed,
              "loadstay: 11812 -> 7923 -> 10236 of 12581 MB with a travel: the pools stay");
        Screen o(0, 12581, 11812);
        Check(o.Look(700, 1, 1, -1, 11812) && o.Look(1800, 40, 1, 32, 7923) && o.Look(6500, 90, 2, 80, 10236),
              "loadstay: the same load with the key off: handed back from the first look on");
        Screen n(1, 12581, 11812);
        Check(!n.Look(300, 1, 0, -1, 11812) && n.Look(1300, 12, 0, -1, 7923) && n.Look(2300, 60, 0, -1, 10236) && n.st.verdict == V::Today,
              "loadstay: the same series without a travel: the rule as without the key");
    }
    {   // a door: the travel flag comes up only after a first frame of 628 ms
        Screen s(1, 12581, 11812);
        Check(!s.Look(600, 1, 0, -1, 11812) && s.st.verdict == V::Undecided && !s.Look(1600, 12, 1, 5, 8000) && s.st.verdict == V::Keep,
              "loadstay: a door whose travel flag comes late is not taken for a load inside one world");
        Screen r(1, 12581, 9000);
        Check(!r.Look(900, 8, 0, -1, 9000) && r.st.verdict == V::Today && !r.Look(1900, 40, 1, -1, 11900) && r.st.verdict == V::Undecided,
              "loadstay: a travel after \"no travel\" with nothing handed back: its rule from then on");
        Screen h(1, 12581, 11812);
        Check(h.Look(900, 8, 0, -1, 11812) && h.Look(1900, 40, 1, -1, 11812) && h.Look(2900, 60, 1, 10, 7900) && h.st.verdict == V::Today,
              "loadstay: once handed back in a screen, the rule as without the key until it ends");
    }
    {   // a look before the old place's memory is gone does not decide (play 2026-12-11, door exit at 21:32:09, budget 13760 MB)
        Screen s(1, 13760, 12754);
        const bool a = s.Look(300, 6, 1, 4, 10161);
        const bool open = s.st.verdict == V::Undecided;
        Check(!a && open && !s.Look(700, 26, 1, 20, 9082) && s.st.verdict == V::Keep && !s.Look(3400, 60, 2, 40, 10525),
              "loadstay: 10161 MB four frames after the change is no verdict, 9082 MB is: the pools stay");
        Screen h(1, 12581, 11812);
        Check(!h.Look(300, 6, 1, 21, 9500) && h.st.verdict == V::Undecided && h.Look(320, 7, 1, 22, 9500) && h.st.verdict == V::HandBack &&
                  h.Look(1300, 9, 2, 24, 9500),
              "loadstay: still short 22 frames after the change: the rule as without the key, until the screen ends");
    }
    {   // the time between the change and the last travel step: 15 (256 ms), 25 (436 ms) and 36 frames (686 ms) of recorded travels
        for (const int window : {15, 25, 36}) {
            Screen s(1, 12581, 11812);
            bool back = false;
            int at = -1;
            for (int f = 0; f <= window; f += 2)  // a look every 20-30 ms
                if (s.Look(300 + 17 * f, 10 + f, 1, f, 9500) && !back) {
                    back = true;
                    at = f;
                }
            const bool after = s.Look(3000, 11 + window, 2, window + 1, 9500);
            if (window < 22) Check(!back && !after && s.st.verdict == V::Keep && s.st.missed, "loadstay: 15 frames to the last travel step: no hand-back after it");
            else Check(back && at == 22 && s.st.verdict == V::HandBack, "loadstay: 25 / 36 frames to the last travel step: handed back before it");
        }
    }
    {   // small budgets (bench 2026-12-03, a simulated 8 GB card, budget 7400 MB): the rule as without the key at every look
        const uint64_t series[] = {7106, 6859, 4434, 6153, 7300, 12188};
        Screen s(1, 7400, 7106), o(0, 7400, 7106);
        int bad = 0, back = 0;
        for (int i = 0; i < 6; ++i) {
            const int travel = i < 3 ? 1 : 2, since = i < 2 ? -1 : i * 20 - 20;
            const bool a = s.Look(200 + i * 1100, 3 + i * 20, travel, since, series[i]), b = o.Look(200 + i * 1100, 3 + i * 20, travel, since, series[i]);
            bad += a != b;
            back += a;
        }
        Check(!bad && back == 6 && s.st.verdict == V::Small, "loadstay: 7106 .. 4434 .. 12188 of 7400 MB: handed back from the first look on, as without the key");
        // the S-001 repro (IC Market to Kvatch): 6663 MB after the old place went, 11993 MB at the arrival, budget 11859 MB
        Screen m(1, 11859, 10391);
        Check(m.Look(300, 5, 1, -1, 10391) && m.Look(1300, 30, 1, 22, 6663) && m.Look(5000, 60, 2, 40, 11993) && m.st.verdict == V::Small,
              "loadstay: 6663 -> 11993 of 11859 MB: handed back from the first look on, as without the key");
        Screen t(1, 12287, 12000), u(1, 12288, 12000);
        Check(t.Look(100, 1, 1, -1, 12000) && !u.Look(100, 1, 1, -1, 12000), "loadstay: a budget under 12288 MB is a small one");
    }
    {   // the late rule (bench 2026-12-03, IC Market to Kvatch: 7048 -> 12262 of 12873 MB fits)
        Screen k(1, 12873, 9482);
        Check(!k.Look(1300, 30, 1, 20, 7048) && !k.Look(5000, 60, 2, 40, 12262) && k.st.verdict == V::Keep, "loadstay: 7048 -> 12262 of 12873 MB: the pools stay");
        Screen s(1, 12581, 11812);
        const bool a = s.Look(1800, 20, 1, 12, 7923), b = s.Look(2800, 22, 2, 14, 12580), c = s.Look(3800, 30, 2, 20, 12581);
        const bool late = s.st.verdict == V::Late, d = s.Look(4800, 60, 2, 50, 12600);
        s.in.facts.fading = true;
        Check(!a && !b && c && late && d && !s.Look(5800, 90, 2, 80, 12600), "loadstay: the budget reached: handed back late, until the fade to the game");
        Screen f(1, 12581, 11812);
        f.Look(1800, 20, 1, 12, 7923);
        f.in.facts.fading = true;
        Check(!f.Look(2800, 60, 2, 50, 13000) && f.st.verdict == V::Keep, "loadstay: the budget reached in the fade: the pools stay");
    }
    {
        Screen s(1, 12581, 11812);
        s.Look(1800, 20, 1, 12, 7923);
        s.in.facts.loading = false;
        Check(!s.Look(3800, 0, 0, -1, 11900), "loadstay: the screen is over: kept");
        s.in.facts.loading = true;
        s.in.facts.screen = 8;
        Check(!s.Look(100, 1, 0, -1, 11900) && s.st.screen == 8 && s.st.verdict == V::Undecided, "loadstay: the next screen starts undecided");
    }
    {
        Screen s(1, 12581, 11812);
        Check(!s.Look(1800, 20, 1, -1, 11812) && s.Look(2800, 40, 2, -1, 11812) && s.st.verdict == V::CalledOff,
              "loadstay: a travel that ends in the same world: the rule as without the key");
        Screen u(1, 0, 11812);
        Check(!u.Look(1800, 20, 1, 30, 7923) && u.st.verdict == V::Undecided, "loadstay: budget unknown: as without the key (nothing handed back)");
        Screen k(1, 12581, 11812);
        k.in.on = false;
        Check(!k.Look(1800, 20, 0, -1, 11812), "loadstay: LoadPeakKeepsBack off: nothing handed back");
        Screen t(2, 12581, 11812);
        Check(!t.Look(1800, 20, 0, -1, 12500) && !t.Look(2800, 30, 1, 30, 12500), "loadstay: value 2 never hands back");
    }
    {   // key 0 gives today's answer for every input; key 1 and 2 never hand back when today's rule does not
        int bad = 0, added = 0;
        for (int i = 0; i < 1 << 11; ++i)
            for (int v = 0; v <= static_cast<int>(V::Late); ++v) {
                LoadPeakUploadLook in;
                in.on = (i & 1) != 0;
                in.today = (i & 2) != 0;
                in.facts.loading = (i & 4) != 0;
                in.facts.travelSeen = (i & 8) != 0;
                in.facts.travelNow = (i & 16) != 0;
                in.facts.worldChanged = (i & 32) != 0;
                in.facts.frames = in.facts.sinceChange = (i & 64) ? 40 : 1;
                in.sinceMs = in.facts.frames * 20;
                in.used = (i & 128) ? 13000 : 7000;
                in.budget = (i & 256) ? 12581 : (i & 1024) ? 7400 : 0;
                in.reserve = 4096;
                in.facts.fading = (i & 512) != 0;
                for (in.key = 0; in.key <= 2; ++in.key) {
                    LoadPeakUploadState st;
                    st.verdict = static_cast<V>(v);
                    const bool back = LoadPeakUploadStep(in, &st);
                    if (in.key == 0 && back != in.today) ++bad;
                    if (back && !in.today) ++added;
                }
            }
        Check(bad == 0, "loadstay: key 0 is LoadPeakKeepsBack's answer for every input");
        Check(added == 0, "loadstay: no key value ever hands back when LoadPeakKeepsBack does not");
    }
    {   // the game thread's side: the latches of one screen, with a fake play world
        const int w1 = 0, w2 = 0;
        LoadScreenTestWorld(true, &w1);
        SetLoadingStateWanted(true);
        LoadPeakUploadHandBack(1, true, 2560, 4096, 0, false);  // the key on: the frame hook takes the facts from now on
        LoadingStateFrame(true);
        const LoadScreenFacts a = LoadScreenFactsNow();
        LoadScreenTestWorld(true, nullptr);  // no play world for a frame (inside the travel): not a change
        LoadingStateFrame(true);
        const LoadScreenFacts b = LoadScreenFactsNow();
        LoadScreenTestWorld(true, &w2);
        LoadingStateFrame(true);
        const LoadScreenFacts c = LoadScreenFactsNow();
        LoadScreenTestWorld(true, &w1, 1);  // latched; and the fade to the game starts
        LoadingStateFrame(true);
        const LoadScreenFacts d = LoadScreenFactsNow();
        Check(a.loading && a.frames == 1 && a.travelSeen && a.travelNow && !a.worldChanged && !a.fading && b.frames == 2 && !b.worldChanged,
              "loadstay facts: the first frame, and a frame without a play world is no change");
        Check(c.worldChanged && c.frames == 3 && c.sinceChange == 0 && !c.fading && d.worldChanged && d.frames == 4 && d.sinceChange == 1 && d.fading &&
                  d.screen == a.screen,
              "loadstay facts: another play world, latched, its frames counted, and the fade");
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
        const LoadScreenFacts e = LoadScreenFactsNow();
        SetLoadingStateWanted(true);
        LoadingStateFrame(true);
        const LoadScreenFacts f = LoadScreenFactsNow();
        Check(!e.loading && !e.travelSeen && f.loading && f.screen == a.screen + 1 && f.frames == 1 && !f.worldChanged && !f.fading,
              "loadstay facts: the screen's end clears them, the next one counts anew");
        LoadPeakUploadHandBack(0, true, 2560, 4096, 0, false);  // the key off: nothing taken any more
        LoadingStateFrame(true);
        Check(!LoadScreenFactsNow().loading, "loadstay facts: key 0: none taken");
        LoadScreenTestWorld(false, nullptr);
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
    }
}

// The looks between two monitor ticks, with the real clock; the budget is what the ticks before left (LoadPeakUploadTestLook)
inline void LoadPeakUploadWaitSelfTest()
{
    using namespace opf;
    const int w1 = 0, w2 = 0;
    const auto screen = [&](int framesAfter) {  // a new loading screen into another world, this many frames after the change
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
        SetLoadingStateWanted(true);
        LoadScreenTestWorld(true, &w1);
        LoadingStateFrame(true);
        LoadScreenTestWorld(true, &w2);
        for (int i = 0; i <= framesAfter; ++i) LoadingStateFrame(true);
    };
    const auto waited = [](uint32_t ms) {
        const ULONGLONG t = GetTickCount64();
        LoadPeakUploadWait(ms);
        return GetTickCount64() - t;
    };
    LoadScreenTestWorld(true, &w1);
    SetLoadingStateWanted(true);
    LoadPeakUploadTestLook(12581, 11812);
    LoadPeakUploadHandBack(1, true, 2560, 4096, 0, false);
    LoadPeakUploadTestVram(true, 9500);
    screen(22);
    const ULONGLONG early = waited(2000);
    Check(early < 1000, "loadstay wait: short of memory 22 frames after the change: the monitor's tick comes at once");
    // the last tick saw 11000 MB, the minute before it 9000, now 9000: near the budget, as that tick's rule says
    LoadPeakUploadTestLook(12581, 9000, 11000);
    LoadPeakUploadTestVram(true, 9000);
    screen(22);
    Check(waited(2000) < 1000, "loadstay wait: the last tick's own sample counts in the looks after it");
    LoadPeakUploadTestLook(12581, 11812);
    LoadPeakUploadTestVram(true, 9500);
    screen(10);
    const ULONGLONG open = waited(200);
    LoadPeakUploadTestVram(true, 7923);
    const ULONGLONG kept = waited(200);
    LoadPeakUploadTestVram(true, 12000);  // decided: not looked at again before the tick
    const ULONGLONG decided = waited(200);
    Check(open >= 180 && kept >= 180 && decided >= 180, "loadstay wait: undecided, or kept: the full wait");
    LoadPeakUploadTestLook(12581, 11812, 12000);
    Check(!LoadPeakUploadHandBack(1, true, 2560, 4096, 0, true), "loadstay wait: what a look between the ticks decided holds at the tick");
    // the clean-up's gate: a late hand-back stops at the fade
    LoadPeakUploadTestLook(12581, 11812, 12700);
    const bool late = LoadPeakUploadHandBack(1, true, 2560, 4096, 0, true);
    SetLoadPeakHandBackGate(true);
    const bool before = LoadPeakHandBackNow();
    LoadScreenTestWorld(true, &w2, 1);
    LoadingStateFrame(true);
    Check(late && before && !LoadPeakHandBackNow(), "loadstay gate: a late hand-back ends when the fade to the game starts");
    SetLoadPeakHandBackGate(false);
    LoadPeakUploadHandBack(0, true, 2560, 4096, 0, false);
    Check(waited(120) >= 100, "loadstay wait: key 0: one sleep");
    LoadPeakUploadTestVram(false, 0);
    LoadPeakUploadTestLook(0, 0);
    LoadScreenTestWorld(false, nullptr);
    SetLoadingStateWanted(false);
    LoadingStateFrame(false);
}

// LoadPeakHandBackInScreen (S-115, S-081; loadafter): the hand-back ends with the fade to the game and begins with the screen
inline void LoadPeakInScreenSelfTest()
{
    using namespace opf;
    {   // the fade alone, frame by frame
        LoadScreenFade st;
        const bool a = LoadScreenFadeStep(1, false, true, 5, &st), b = LoadScreenFadeStep(1, true, true, 5, &st), c = LoadScreenFadeStep(1, true, true, 5, &st);
        const bool d = LoadScreenFadeStep(1, false, true, 6, &st), e = LoadScreenFadeStep(1, false, true, 6, &st);
        Check(!a && !b && !c && d && e, "loadinscreen fade: seen from the frame in which the fade-to-game count has moved, until the state ends");
        const bool f = LoadScreenFadeStep(1, true, true, 6, &st), g = LoadScreenFadeStep(1, true, true, 6, &st), h = LoadScreenFadeStep(1, true, true, 7, &st);
        Check(!f && !g && h, "loadinscreen fade: a travel that comes up after the fade, the state still on, is a new screen");
        const bool i = LoadScreenFadeStep(0, false, true, 7, &st), j = LoadScreenFadeStep(1, false, true, 7, &st);
        Check(!i && !j, "loadinscreen fade: the state's end clears it, the next screen starts at the count of its own first frame");
        LoadScreenFade off;
        LoadScreenFadeStep(1, true, false, 0, &off);
        Check(!LoadScreenFadeStep(1, false, false, 9, &off), "loadinscreen fade: without the fade hook it is never seen (as before)");
    }
    const int w1 = 0;
    const auto frame = [&](bool loading, uint32_t fades) {
        LoadScreenTestWorld(true, &w1, fades);
        LoadingStateFrame(loading);  // a travel pending is the loading state
    };
    const auto newScreen = [&](uint32_t fades) {
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
        SetLoadingStateWanted(true);
        frame(true, fades);
    };
    // the clean-up's lag as the render thread gets it: 20 = the game's rule (pools go), else the keep's
    SetUploadMemoryKeep(false, 0, 0, 0, UploadKeepLagFor(0));
    SetLoadPeakHandBackGate(true);
    for (const int value : {0, 1, 2, 3}) {
        SetLoadPeakHandBackInScreen(value);
        newScreen(3);
        const uint64_t in = UploadLagTest(20);
        frame(true, 4);  // the page goes, the fade begins; the loading state stays on for about a second
        const uint64_t after = UploadLagTest(20), wanted = value == 1 || value == 2 ? UploadKeepLagFor(0) : 20;
        Check(in == 20 && after == wanted && LoadingScreenNow() == 1,
              value == 0   ? "loadinscreen end: key 0: the pools go on being freed after the fade, as before"
              : value == 1 ? "loadinscreen end: key 1: handed back behind the screen, kept from the fade on"
              : value == 2 ? "loadinscreen end: lab 2: the same end"
                           : "loadinscreen end: lab 3: only the start is changed, the end is as before");
    }
    {   // no room at the fade: the hand-back goes on, for that fade only
        Check(LoadPeakFadeTight(11400, 12400) && LoadPeakFadeTight(11376, 12400) && !LoadPeakFadeTight(11375, 12400) && !LoadPeakFadeTight(20000, 0),
              "loadinscreen room: tight within 1024 MB of the budget; a budget that is not known says nothing");
        SetLoadPeakHandBackInScreen(1);
        LoadPeakUploadHandBack(0, true, 2560, 4096, 0, false);
        const auto fade = [&](uint64_t usedMB, uint32_t from) {  // the lag 60 ms after the fade, the monitor in its wait
            newScreen(from);
            LoadPeakUploadTestLook(12400, 11900);
            LoadPeakUploadTestVram(true, usedMB);
            LoadPeakTestNear(true, 1);
            frame(true, from + 1);
            LoadPeakUploadWait(60);
            return UploadLagTest(20);
        };
        const uint64_t tight = fade(11600, 10), room = fade(10000, 20);
        Check(tight == 20, "loadinscreen room: 11600 of 12400 MB at the fade: the pools go back as before");
        Check(room == UploadKeepLagFor(0), "loadinscreen room: the next screen, 10000 MB at its fade: kept (the answer holds for one fade)");
        SetLoadPeakDrain(true);
        newScreen(50);
        LoadPeakTestNear(true, 1);
        const bool behind = LoadPeakDrainNow();
        frame(true, 51);
        Check(behind && LoadPeakDrainNow() && LoadingScreenNow() == 1 && UploadLagTest(20) == UploadKeepLagFor(0),
              "loadinscreen end: only the upload pools stop at the fade; LoadPeakDrain goes on to the loading state's end, as before");
        SetLoadPeakDrain(false);
        LoadPeakUploadTestVram(false, 0);
        LoadPeakUploadTestLook(0, 0);
        LoadPeakTestNear(false, -1);
    }
    {   // the end of the loading state against clean-ups on another thread: after the fade no clean-up may free the pools
        SetLoadPeakHandBackInScreen(1);
        newScreen(0);
        std::atomic<bool> stop{false}, ready{false};
        std::atomic<uint32_t> window{0};  // odd: between a fade and its state's end; a number of its own each time, so that two of them are never taken for one
        std::atomic<int> freed{0}, looked{0};
        std::thread cleanups([&] {
            while (!stop.load()) {
                const uint32_t before = window.load();
                const uint64_t lag = UploadLagTest(20);
                if ((before & 1) && window.load() == before) {
                    ++looked;
                    if (lag != UploadKeepLagFor(0)) ++freed;
                }
                ready.store(true);
            }
        });
        while (!ready.load()) std::this_thread::yield();
        for (uint32_t i = 1; i <= 20000; ++i) {
            frame(true, i);  // the fade
            window.fetch_add(1);
            if (!(i & 15)) std::this_thread::yield();  // so that the other thread also looks in between
            SetLoadingStateWanted(false);
            LoadingStateFrame(false);  // the state ends
            SetLoadingStateWanted(true);
            window.fetch_add(1);
            frame(true, i);  // the next screen
        }
        stop.store(true);
        cleanups.join();
        Check(freed.load() == 0 && looked.load() > 0, "loadinscreen end: no clean-up between the fade and the loading state's end frees the pools");
    }
    SetLoadPeakHandBackGate(false);
    SetUploadMemoryKeep(false, 0, 0, 0, 0);

    // the start: the pools' hand-back is open from the loading state's first frame, with UploadMemoryKeep still on (no tick yet)
    SetUploadMemoryKeep(true, 0, 0, 0, 0);
    const auto early = [&](int value, int poolsStay, bool on, bool nearBudget, uint32_t from, uint64_t* play, uint64_t* faded) {
        SetLoadPeakHandBackInScreen(value);
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
        LoadPeakTestNear(nearBudget, 0);
        LoadPeakUploadHandBack(poolsStay, on, 2560, 4096, 0, false);  // the last tick before the screen
        *play = UploadLagTest(20);
        newScreen(from);
        const uint64_t first = UploadLagTest(20);
        frame(true, from + 1);
        *faded = UploadLagTest(20);
        LoadPeakUploadHandBack(0, false, 2560, 4096, 0, false);
        return first;
    };
    {
        const uint64_t keep = UploadKeepLagFor(0);
        uint64_t play = 0, faded = 0, x = 0, y = 0;
        const uint64_t first = early(1, 0, true, true, 70, &play, &faded);
        Check(play == keep && first == 20 && faded == keep, "loadinscreen start: near the budget the pools go back from the state's first frame, without a tick; kept in play and from the fade on");
        Check(early(0, 0, true, true, 72, &x, &y) == keep && early(2, 0, true, true, 74, &x, &y) == keep && early(1, 0, true, false, 76, &x, &y) == keep &&
                  early(1, 0, false, true, 78, &x, &y) == keep && early(1, 1, true, true, 80, &x, &y) == keep,
              "loadinscreen start: not with the key at 0 or lab 2, with room, with LoadPeakKeepsBack off, or when LoadPeakUploadPoolsStay decides");
        Check(early(3, 0, true, true, 82, &x, &faded) == 20 && faded == 20, "loadinscreen start: lab 3: from the first frame, and on after the fade");
    }
    SetUploadMemoryKeep(false, 0, 0, 0, 0);

    // the start: the wait between two ticks
    const auto waited = [](uint32_t ms) {
        const ULONGLONG t = GetTickCount64();
        LoadPeakUploadWait(ms);
        return GetTickCount64() - t;
    };
    const auto wait = [&](int value, bool on, bool nearBudget, int lastSaw) {  // a screen that comes up right after the last tick
        SetLoadPeakHandBackInScreen(value);
        LoadPeakUploadHandBack(0, on, 2560, 4096, 0, false);
        LoadPeakTestNear(nearBudget, lastSaw);
        newScreen(0);
        return waited(300);
    };
    Check(wait(1, true, true, 0) < 150 && wait(3, true, true, 0) < 150, "loadinscreen start: near the budget, a new screen: the tick comes at once");
    Check(wait(0, true, true, 0) >= 280 && wait(2, true, true, 0) >= 280, "loadinscreen start: key 0 and lab 2: the full wait, as before");
    Check(wait(1, true, false, 0) >= 280 && wait(1, false, true, 0) >= 280, "loadinscreen start: with room left, or LoadPeakKeepsBack off: the full wait");
    Check(wait(1, true, true, 1) >= 280, "loadinscreen start: a screen the last tick saw already is not looked at again (once per screen)");
    {   // it comes up in the middle of the wait
        SetLoadPeakHandBackInScreen(1);
        LoadPeakTestNear(true, 0);
        SetLoadingStateWanted(false);
        LoadingStateFrame(false);
        std::thread gameThread([&] {
            Sleep(200);
            SetLoadingStateWanted(true);
            frame(true, 0);
        });
        const ULONGLONG t = waited(3000);
        gameThread.join();
        Check(t >= 150 && t < 1000, "loadinscreen start: a screen that comes up during the wait ends it within a slice of 50 ms");
        int atOnce = 0;  // the game thread wakes the monitor: a look every 50 ms alone would be this fast in one of five
        for (int i = 0; i < 10; ++i) {
            SetLoadPeakHandBackInScreen(1);
            LoadPeakTestNear(true, 0);
            SetLoadingStateWanted(false);
            LoadingStateFrame(false);
            LARGE_INTEGER began{}, back, freq;
            QueryPerformanceFrequency(&freq);
            std::thread game([&] {
                Sleep(60 + 7 * i);
                SetLoadingStateWanted(true);
                QueryPerformanceCounter(&began);
                frame(true, 0);
            });
            LoadPeakUploadWait(3000);
            QueryPerformanceCounter(&back);
            game.join();
            if ((back.QuadPart - began.QuadPart) * 1000 < 10 * freq.QuadPart) ++atOnce;
        }
        Check(atOnce >= 6, "loadinscreen start: the loading state's first frame ends the monitor's wait at once, not at its next look");
        LoadPeakTestNear(true, 0);
        frame(true, 1);  // only the fade is left of it
        Check(waited(200) >= 180, "loadinscreen start: after the fade the state still on is no screen to look at");
    }
    SetLoadPeakHandBackInScreen(0);
    LoadPeakTestNear(false, -1);
    LoadPeakUploadHandBack(0, false, 2560, 4096, 0, false);
    LoadScreenTestWorld(false, nullptr);
    SetLoadingStateWanted(false);
    LoadingStateFrame(false);
}

inline void RtSceneSelfTest(const opf::GameModule& game)
{
    using namespace opf;
    (void)game;
    constexpr uint32_t MiB = 1u << 20;
    Check(!RtSceneLogCreate(0, 32 * MiB, 32 * MiB, 400), "rtscene log: a quick same-size TLAS re-creation (menu, loading) is only counted");
    // s001load: RtSceneBufferGrowToPeak's size
    Check(RtSceneGrowSize(64 * MiB, 16 * MiB, 112 * MiB, 1) == 112 * MiB, "rtscene grow: a growth in a loading screen goes to the session's peak");
    Check(RtSceneGrowSize(64 * MiB, 16 * MiB, 112 * MiB, 0) == 64 * MiB, "rtscene grow: a growth in play is the game's step (review S2-1)");
    Check(RtSceneGrowSize(64 * MiB, 16 * MiB, 112 * MiB, -1) == 64 * MiB, "rtscene grow: unknown state (no HitchLedger): the game's step");
    Check(RtSceneGrowSize(32 * MiB, 16 * MiB, 112 * MiB, 1) == 64 * MiB, "rtscene grow: at most twice the need (review S2-2)");
    Check(RtSceneGrowSize(16 * MiB, 112 * MiB, 112 * MiB, 1) == 16 * MiB, "rtscene grow: a smaller first need (new scene) is made at the need");
    Check(RtSceneGrowSize(128 * MiB, 112 * MiB, 112 * MiB, 1) == 128 * MiB, "rtscene grow: a need above the peak is made at the need");
    Check(RtSceneGrowSize(32 * MiB, 32 * MiB, 112 * MiB, 1) == 32 * MiB, "rtscene grow: a same-size re-creation (menu) stays at its size");
    Check(RtSceneGrowSize(64 * MiB, 16 * MiB, 0, 1) == 64 * MiB, "rtscene grow: no peak yet, the need");
    Check(RtSceneGrowSize(80 * MiB, 64 * MiB, 112 * MiB, 1) % (16 * MiB) == 0, "rtscene grow: the size stays on the game's 16 MiB granularity");
    // LoadPeakKeepsBack's decision (MB): within the margin of the budget, only in a loading screen
    Check(LoadPeakKeepsDecide(true, 1, 9700, 11200, 12950, 2560), "loadkeeps: a loading screen after play near the budget: keeps back");
    Check(LoadPeakKeepsDecide(true, 1, 12100, 9900, 12950, 2560), "loadkeeps: the load itself climbs near the budget: keeps back");
    Check(!LoadPeakKeepsDecide(true, 1, 8400, 9900, 12950, 2560), "loadkeeps: a low-memory loading screen (interior, plane): keeps stay");
    Check(!LoadPeakKeepsDecide(true, 0, 12100, 12400, 12950, 2560), "loadkeeps: in play: keeps stay");
    Check(!LoadPeakKeepsDecide(true, -1, 12100, 12400, 12950, 2560), "loadkeeps: loading state unknown: keeps stay");
    Check(!LoadPeakKeepsDecide(false, 1, 12100, 12400, 12950, 2560) && !LoadPeakKeepsDecide(true, 1, 12100, 12400, 0, 2560),
          "loadkeeps: key off or no budget yet: keeps stay");
    Check(LoadPeakKeepsDecide(true, 1, 4600, 0, 7000, 2560) && !LoadPeakKeepsDecide(true, 1, 4300, 0, 7000, 2560),
          "loadkeeps: an 8 GB card: the margin is a size (most outdoor loads act)");
    Check(!LoadPeakKeepsDecide(true, 1, 12000, 0, 12950, 100) && LoadPeakKeepsDecide(true, 1, 12500, 0, 12950, 100) &&
              !LoadPeakKeepsDecide(true, 1, 4000, 0, 12950, 99999) && LoadPeakKeepsDecide(true, 1, 4800, 0, 12950, 99999),
          "loadkeeps: the margin is held within 512..8192 MB");
    Check(LoadPeakBudgetFloor(11800, 15419) == 11800, "loadkeeps budget: the lowest of the window above the floor is used");
    Check(LoadPeakBudgetFloor(8000, 15419) == 15419 * 7 / 10, "loadkeeps budget: one low sample is floored at 70 % of the session's highest");
    Check(LoadPeakBudgetFloor(12950, 12950) == 12950, "loadkeeps budget: a steady budget is used as it is");
    LoadPeakUploadSelfTest();
    LoadPeakUploadWaitSelfTest();
    LoadPeakInScreenSelfTest();
    // the loading-screen state both S-001 keys read (the hitch ledger's rule)
    Check(LoadingStateOf(0, 1, false, true) == 1, "loading state: the freeze's loading mode, no named freeze: a loading screen");
    Check(LoadingStateOf(-1, -1, true, false) == 1 && LoadingStateOf(2, 1, true, true) == 1, "loading state: a travel pending is a loading screen");
    Check(LoadingStateOf(0, 0, false, true) == 0, "loading state: play");
    Check(LoadingStateOf(1, 1, false, true) == 0 && LoadingStateOf(2, 0, false, true) == 0, "loading state: a menu (named freeze, e.g. the map) is not");
    Check(LoadingStateOf(-1, -1, false, false) == -1, "loading state: freeze state unknown: unknown");
    Check(MenuFreezeOf(1, 0, 0) && MenuFreezeOf(2, 0, 0) && !MenuFreezeOf(0, 0, 0) && !MenuFreezeOf(1, 1, 0) && !MenuFreezeOf(1, 0, 1) && !MenuFreezeOf(-1, -1, -1),
          "loading state: a menu holds the game: a named freeze, no loading, not while a travel is pending, not when unknown");
    SetLoadingStateWanted(false);
    LoadingStateFrame(true);
    Check(LoadingScreenNow() == -1, "loading state: nothing read while no reader key is on (-1)");
    SetLoadingStateWanted(true);
    LoadingStateFrame(true);
    Check(LoadingScreenNow() == 1, "loading state: written by the frame hook while wanted");
    // UploadMemoryKeep's hand-back gate (review s001rev S2-5): only in loading frames
    SetUploadMemoryKeep(false, 0, 0, 0, UploadKeepLagFor(0));
    SetLoadPeakHandBackGate(true);
    Check(UploadLagTest(20) == 20, "upload gate: in a loading frame the game's 20-frame lag (hand back)");
    SetLoadingStateWanted(false);
    LoadingStateFrame(false);  // -> -1: not a loading screen
    Check(UploadLagTest(20) == UploadKeepLagFor(0), "upload gate: the screen is over before the hand-back: kept as configured");
    {   // the hand-back's start and end as the monitor thread makes them, against clean-ups on another thread: never the game's lag
        std::atomic<bool> stop{false}, ready{false};
        std::atomic<int> freed{0};
        std::thread cleanups([&] {
            while (!stop.load()) {
                if (UploadLagTest(20) != UploadKeepLagFor(0)) ++freed;
                ready.store(true);
            }
        });
        while (!ready.load()) std::this_thread::yield();
        for (int i = 0; i < 100; ++i) {
            SetUploadMemoryKeep(true, 0, 0, 0, 0);
            SetLoadPeakHandBackGate(false);
            SetLoadPeakHandBackGate(true);
            SetUploadMemoryKeep(false, 0, 0, 0, UploadKeepLagFor(0));
        }
        stop.store(true);
        cleanups.join();
        Check(freed.load() == 0, "upload gate: no clean-up between a hand-back's end and the keep frees the pools");
    }
    SetLoadPeakHandBackGate(false);
    Check(UploadLagTest(20) == 20, "upload gate: without LoadPeakKeepsBack the off key is the game's 20 frames everywhere");
    SetUploadMemoryKeep(false, 0, 0, 0, 0);
    Check(UploadLagTest(20) == 20, "upload gate: no gate lag: the game's");
    Check(UploadKeepLagFor(10) == 0 && UploadKeepLagFor(60) == 60, "upload: keep frames 1..20 are the game's, more are kept");
    // LoadPeakDrain: the repeat decision and the page-release site
    Check(!LoadPeakDrainRepeatDecide(false, 0, 4), "loaddrain: not draining: the game's one page a frame");
    Check(LoadPeakDrainRepeatDecide(true, 0, 4) && LoadPeakDrainRepeatDecide(true, 2, 4) && !LoadPeakDrainRepeatDecide(true, 3, 4),
          "loaddrain: draining: up to LoadPeakDrainPages releases in one frame (the game's first included)");
    Check(!LoadPeakDrainRepeatDecide(true, 0, 0) && LoadPeakDrainRepeatDecide(true, 14, 99) && !LoadPeakDrainRepeatDecide(true, 15, 99),
          "loaddrain: the page count is held within 1..16");
    SetLoadPeakDrain(true);
    SetLoadingStateWanted(true);
    LoadingStateFrame(true);
    Check(!LoadPeakDrainNow(), "loaddrain: a loading screen without a near-budget tick: not draining");
    SetLoadPeakDrain(false);
    SetLoadingStateWanted(false);
    LoadingStateFrame(false);
    {
        uint32_t callRva = 0, guardRva = 0;
        if (Installed(FindLoadPeakDrain(game, &callRva, &guardRva), "loaddrain: the fast allocator's page release and its guard found")) {
            Check(callRva > guardRva && callRva - guardRva < 0x140, "loaddrain: the guard sits just before the page release");
            Check(!InstallLoadPeakDrain(false), "loaddrain: refuses to install after game code started");
            Check(InstallLoadPeakDrain(true) && LoadPeakDrainTestPatched(), "loaddrain: call operator delete -> call stub (delete, repeat, guard slots)");
        }
    }
    Check(RtSceneLogCreate(0, 48 * MiB, 32 * MiB, 400), "rtscene log: a TLAS size change is logged");
    Check(RtSceneLogCreate(0, 32 * MiB, 32 * MiB, 1000), "rtscene log: a TLAS creation >= 1 ms is logged");
    Check(!RtSceneLogCreate(1, 8 * MiB, 4 * MiB, 4999), "rtscene log: an upload buffer under 5 ms is only counted");
    Check(RtSceneLogCreate(2, 8 * MiB, 8 * MiB, 5000), "rtscene log: any creation >= 5 ms is logged");
    if (!Installed(FindRtSceneKeep(), "rtscene: FRayTracingScene::Create's TLAS size check and buffer creations found")) return;
    Check(!InstallRtSceneKeep(false), "rtscene: refuses to install after game code started");
    Check(InstallRtSceneKeep(true), "rtscene: installs before game code");
    Check(RtSceneKeepTestPatched(), "rtscene: check -> call stub + nop, jae kept; the three creations -> call [rip+slot]");
    constexpr uint64_t M = 1ull << 20;
    SetRtSceneKeep(2);  // the game's way
    Check(RtSceneKeepTestDecide(64 * M, 32 * M) == 0, "rtscene (2): need > size re-creates");
    Check(RtSceneKeepTestDecide(32 * M, 32 * M) == 1, "rtscene (2): need == size keeps");
    Check(RtSceneKeepTestDecide(16 * M, 32 * M) == 1, "rtscene (2): need == size / 2 keeps");
    Check(RtSceneKeepTestDecide(16 * M, 48 * M) == 0, "rtscene (2): need < size / 2 re-creates");
    SetRtSceneKeep(1);  // keep
    Check(RtSceneKeepTestDecide(64 * M, 32 * M) == 0, "rtscene (1): need > size still re-creates");
    Check(RtSceneKeepTestDecide(16 * M, 48 * M) == 1, "rtscene (1): need < size / 2 keeps the buffer");
    Check(RtSceneKeepTestDecide(16 * M, 256 * M) == 1, "rtscene (1): a much smaller need keeps the buffer");
    Check(RtSceneKeepTestDecide(32 * M, 32 * M) == 1, "rtscene (1): need == size keeps");
    SetRtSceneKeep(2);
    Check(RtSceneKeepTestDecide(16 * M, 256 * M) == 0, "rtscene: back to 2, the game's way again");
    // RtSceneBufferGrowToPeak through the hook (review s001rev S2-2 / revgrowpeak S3-8): a fake RHI records the desc it is given
    {
        uint32_t seen[3] = {};
        SetRtSceneKeep(1);
        SetRtSceneGrowPeak(true);
        RtSceneTestGrowReset();
        Check(RtSceneTestGrowCreate(112 * MiB, 0, 0x4321, 0, seen) == 112 * MiB, "rtscene grow hook: a creation in play is made at its need");
        Check(RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen) == 16 * MiB, "rtscene grow hook: a smaller first need is made at the need");
        Check(RtSceneTestGrowCreate(64 * MiB, 0, 0x4321, 1, seen) == 112 * MiB, "rtscene grow hook: a growth in a loading screen goes to the peak");
        Check(seen[1] == 0 && seen[2] == 0x4321, "rtscene grow hook: the passed desc is a copy with only Size changed");
        RtSceneTestGrowReset();
        RtSceneTestGrowCreate(112 * MiB, 0, 0x4321, 0, seen);
        RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen);
        Check(RtSceneTestGrowCreate(80 * MiB, 0, 0x4321, 1, seen) == 112 * MiB, "rtscene grow hook: a later growth goes to the same peak (min(peak, 2 x need))");
        RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen);
        Check(RtSceneTestGrowCreate(64 * MiB, 0, 0x4321, 0, seen) == 64 * MiB, "rtscene grow hook: loading 0: the game's step");
        RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen);
        Check(RtSceneTestGrowCreate(64 * MiB, 0, 0x4321, -1, seen) == 64 * MiB, "rtscene grow hook: loading unknown: the game's step");
        RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen);
        SetRtSceneKeep(2);
        SetRtSceneGrowPeak(true);
        Check(RtSceneTestGrowCreate(64 * MiB, 0, 0x4321, 1, seen) == 64 * MiB, "rtscene grow hook: the keep not in mode 1: the game's step");
        SetRtSceneKeep(1);
        SetRtSceneGrowPeak(false);
        RtSceneTestGrowCreate(16 * MiB, 0, 0x4321, 1, seen);
        Check(RtSceneTestGrowCreate(64 * MiB, 0, 0x4321, 1, seen) == 64 * MiB, "rtscene grow hook: key off: the game's step");
        RtSceneTestGrowReset();
        SetRtSceneKeep(2);
    }
}

}  // namespace rts
