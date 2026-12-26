// CopyAllocatorShare (S-106), included by selftest.cpp: the rules and books of memory/copy_allocator_share.h on made-up allocators. No game
// code runs. The hooks themselves (allocator_trim.cpp) have their own cases: CopyAllocatorShareHookSelfTest.
#pragma once

#include "../src/memory/copy_allocator_share.h"

#include <memory>
#include <mutex>
#include <random>
#include <thread>

namespace copyshare_test {
using opf::CopyShare;

struct Batch {
    void* carried = nullptr;
};
// The game's Finalize as far as the allocator goes; the context is its one member here.
static void Finalize(void* context, void* payloads)
{
    void*& field = *static_cast<void**>(context);
    static_cast<Batch*>(payloads)->carried = field;
    field = nullptr;
}
static void FinalizeThatForgets(void*, void*) {}
static int g_said = 0;
static void Say(const char*) { ++g_said; }

// Only addresses: 16 bytes apart, as the allocator's own objects at the least.
struct alignas(16) Thing {
    int x[4];
};
static Thing g_things[CopyShare::kSlots + 8];

struct Rig {
    std::unique_ptr<CopyShare> s = std::make_unique<CopyShare>();
    std::atomic<int64_t> inFlight{0};
    void* field = nullptr;
    int next = 0;
    explicit Rig(bool on, int from = CopyShare::kFrom)
    {
        s->from = from;
        s->on = on;
        s->say = &Say;
    }
    bool Copy(Batch& b)  // one copy on the one context; false: the rules did nothing and the game's Finalize ran
    {
        if (!field) {
            field = &g_things[next++];
            if (!s->OnObtain(field)) return false;
            ++inFlight;
        }
        if (s->OnFinalize(&field, field, &b, &Finalize, inFlight)) return true;
        Finalize(&field, &b);
        return false;
    }
    CopyShare::Back Release(const Batch& b)
    {
        const auto r = s->OnRelease(b.carried);
        if (r != CopyShare::Back::Held) --inFlight;
        return r;
    }
};

static void Rules()
{
    constexpr auto kGame = CopyShare::Back::Game;
    constexpr auto kHeld = CopyShare::Back::Held;
    constexpr auto kKeepOut = CopyShare::Back::KeepOut;
    {
        Rig r(false);
        r.inFlight = 500;
        Batch b;
        const bool did = r.Copy(b);
        Check(!did && !r.field && b.carried && r.Release(b) == kGame && !r.s->ever.load() && r.s->OnObtain(b.carried) &&
                  !r.s->Find(b.carried, false),
              "copy share: key 0: the game's way for every copy, no books at all");
    }
    {
        Rig r(true);
        r.inFlight = 62;
        Batch b[3];
        const bool first = r.Copy(b[0]);   // 63 out with it
        const bool second = r.Copy(b[1]);  // 64
        Check(!first && second && r.field == b[1].carried, "copy share: 63 out: the game's way; 64 out: the context keeps its allocator");
        Rig f(true, 100);
        f.inFlight = 98;
        const bool at99 = f.Copy(b[0]), at100 = f.Copy(b[1]);
        Check(!at99 && at100, "copy share: the number needed follows a higher AllocatorTrimCopyFloor");
        Rig e(true);
        e.s->always = true;
        Check(e.Copy(b[2]) && e.field, "copy share: the lab's 'every copy' shares the only one out");
    }
    // The last of 16 releases, in any order.
    for (int order = 0; order < 4; ++order) {
        Rig r(true);
        r.inFlight = 63;
        Batch b[16];
        bool keptEach = true;
        for (int i = 0; i < 16; ++i) {
            keptEach &= r.Copy(b[i]);
            keptEach &= i < 15 ? r.field == b[0].carried : r.field == nullptr;
        }
        int at[16];
        for (int i = 0; i < 16; ++i) at[i] = order == 0 ? i : order == 1 ? 15 - i : (i * 7 + order) % 16;
        int held = 0;
        for (int i = 0; i < 15; ++i) held += r.Release(b[at[i]]) == kHeld ? 1 : 0;
        const bool last = r.Release(b[at[15]]) == kGame;
        Check(keptEach && held == 15 && last && r.inFlight.load() == 63 && r.s->kept.load() == 0 && !r.s->failed.load(),
              order == 0   ? "copy share: 16 copies in one, handed over with the 16th; only the last batch releases (in order)"
              : order == 1 ? "copy share: the same, batches back in reverse"
                           : "copy share: the same, batches back in mixed order");
    }
    {
        // Few out again: kept while an earlier batch of it is on its way, handed over when all are back.
        Rig r(true);
        r.inFlight = 63;
        Batch b[4];
        r.Copy(b[0]);
        r.inFlight = 1;
        r.Copy(b[1]);
        const bool stays = r.field != nullptr;
        r.Release(b[0]);
        r.Release(b[1]);
        r.Copy(b[2]);
        const bool handed = r.field == nullptr;
        Check(stays && handed && r.Release(b[2]) == kGame && r.s->kept.load() == 0, "copy share: after the burst the next copy of a context hands its allocator over");
        Check(r.inFlight.load() == 0 && r.s->Out(r.inFlight) == 0, "copy share: nothing counted as out when all are back");
        const bool alone = !r.Copy(b[3]);
        Check(alone && r.Release(b[3]) == kGame && !r.s->failed.load(), "copy share: then every copy goes the game's way again");
    }
    {
        // A resting context's allocator is not one in need.
        Rig r(true);
        r.inFlight = 63;
        Batch b;
        r.Copy(b);
        r.Release(b);
        Check(r.inFlight.load() == 64 && r.s->Out(r.inFlight) == 63, "copy share: an allocator a context only keeps does not count as out");
    }
    {
        Rig r(true);
        r.inFlight = 63;
        Batch b[2];
        r.Copy(b[0]);
        r.s->on = false;
        const bool did = r.Copy(b[1]);
        Check(did && !r.field && r.Release(b[1]) == kHeld && r.Release(b[0]) == kGame && r.s->kept.load() == 0,
              "copy share: switched off while a context keeps one: handed over with the next copy, released with the last batch");
    }
    {
        Rig r(true);
        for (int i = 0; i < CopyShare::kSlots; ++i) r.s->slots[i].key = &g_things[i + 8];
        r.inFlight = 63;
        Batch b;
        const bool did = r.Copy(b);
        Check(!did && !r.field && b.carried && r.s->tableFull.load() == 1 && r.Release(b) == kGame && !r.s->failed.load(),
              "copy share: table full: the game's way, counted");
    }
    // The checks.
    {
        g_said = 0;
        Rig r(true);
        r.inFlight = 63;
        Batch b[2];
        r.Copy(b[0]);
        void* const a = r.field;
        const int32_t refs = r.s->Find(a, false)->refs.load();
        const bool given = r.s->OnObtain(a);
        Check(!given && r.s->Find(a, false)->refs.load() == refs && r.s->failed.load() && g_said == 1,
              "copy share: an allocator in use that comes out of the pool is refused, its count left alone, one line said");
        r.Copy(b[1]);
        const bool off = r.field == nullptr;
        const auto x = r.Release(b[0]), y = r.Release(b[1]);
        Check(off && x == kKeepOut && y == kHeld && r.inFlight.load() == 63 && !r.s->OnObtain(a) && g_said == 1,
              "copy share: ... it is never reset or handed out again, and counted out once");
        r.s->on = true;
        r.field = nullptr;
        r.inFlight = 200;
        Check(!r.Copy(b[0]) && !r.field, "copy share: after a failed check the ini does not switch it on again");
    }
    {
        Rig r(true);
        r.inFlight = 63;
        Batch b;
        r.Copy(b);
        r.s->on = false;
        Batch c;
        r.Copy(c);
        r.s->Find(b.carried, false)->carried.fetch_add(1);  // a batch that the count does not know of
        const bool held = r.Release(b) == kHeld;
        Check(held && r.Release(c) == kKeepOut && r.s->failed.load() && r.s->keptOut.load() == 1,
              "copy share: count at its end but a batch missing in the books: not reset");
    }
    {
        Rig r(true);
        r.inFlight = 63;
        Batch b;
        r.Copy(b);
        r.s->Find(b.carried, false)->refs.fetch_sub(1);  // a reference lost: the count ends while the context still keeps it
        Check(r.Release(b) == kKeepOut && r.s->failed.load(), "copy share: count at its end but a context still keeps it: not reset");
    }
    {
        Rig r(true);
        r.inFlight = 63;
        Batch b[2];
        r.Copy(b[0]);
        r.s->on = false;
        r.Copy(b[1]);
        r.Release(b[0]);
        const bool once = r.Release(b[1]) == kGame;
        Check(once && r.s->OnRelease(b[1].carried) == kHeld && r.s->failed.load(), "copy share: a second release of one that is in the pool already: not given back twice");
    }
    {
        Rig r(true);
        r.inFlight = 64;
        void* const a = &g_things[0];
        r.field = a;
        Batch b;
        const bool did = r.s->OnFinalize(&r.field, r.field, &b, &FinalizeThatForgets, r.inFlight);
        Check(did && r.field == a && r.s->failed.load() && r.s->kept.load() == 0 && r.s->Find(a, false)->refs.load() == 0,
              "copy share: a batch that did not take the allocator along holds no reference");
    }
    {
        Rig r(true);
        opf::CopyShare::Burst u;
        r.inFlight = 63;
        Batch b[5];
        for (auto& x : b) r.Copy(x);
        const bool running = r.s->TakeBurst(r.inFlight, 1000.0, &u);
        for (auto& x : b) r.Release(x);
        const bool over = r.s->TakeBurst(r.inFlight, 1000.0, &u);
        Check(!running && over && u.copies == 5 && u.blocks == 1 && u.peak == 64 && u.firstBackMs >= 0 && u.lastBackMs >= u.firstBackMs &&
                  !r.s->TakeBurst(r.inFlight, 1000.0, &u),
              "copy share: one line for a burst, when it is over: 5 copies, 1 allocator, 64 out at once");
        // The context's next copy after that hands its allocator over; those batches come back before the next burst and are not part of it.
        r.inFlight = 1;
        Batch late, next;
        r.Copy(late);
        r.Release(late);
        r.inFlight = 63;
        r.Copy(next);
        const bool open = r.s->TakeBurst(r.inFlight, 1000.0, &u);
        r.inFlight = 10;
        Check(!open && r.s->TakeBurst(r.inFlight, 1000.0, &u) && u.firstBackMs == -1.0 && u.lastBackMs == -1.0 && !r.s->failed.load(),
              "copy share: batches that came back between two bursts are not counted as the next one's first");
    }
}

// Two threads make copies on whatever context is free, a third brings the batches back in random order, and the key is switched meanwhile. The
// made-up allocator knows by itself who uses it: a reset must find no batch and no context on it.
struct Truth {
    std::atomic<int> batches{0}, recording{0}, inContext{0}, inPool{0};
};
static void Threads()
{
    constexpr int kRounds = 50000, kContexts = 6, kMakers = 2;
    constexpr size_t kMost = 600;
    static Truth truth[2048];
    for (auto& t : truth) t.batches = t.recording = t.inContext = t.inPool = 0;
    struct Ctx {
        void* field = nullptr;
    };
    static Ctx contexts[kContexts];
    for (auto& c : contexts) c.field = nullptr;
    auto s = std::make_unique<CopyShare>();
    s->from = CopyShare::kFrom;
    s->on = true;
    s->say = &Say;
    std::atomic<int64_t> inFlight{0};
    std::mutex poolLock, contextLock, queueLock;
    std::vector<void*> pool;
    std::vector<Ctx*> freeContexts;
    for (auto& c : contexts) freeContexts.push_back(&c);
    std::vector<void*> queue;
    std::atomic<int> made{0}, makersLeft{kMakers};
    std::atomic<const char*> wrong{nullptr};
    auto say = [&](const char* w) {
        const char* none = nullptr;
        wrong.compare_exchange_strong(none, w);
    };
    auto of = [&](void* a) -> Truth& { return truth[static_cast<Thing*>(a) - g_things]; };
    auto obtain = [&]() -> void* {
        for (;;) {
            void* a = nullptr;
            {
                std::lock_guard<std::mutex> l(poolLock);
                if (!pool.empty()) {
                    a = pool.back();
                    pool.pop_back();
                }
            }
            if (!a) {
                const int n = made.fetch_add(1);
                if (n >= 2048) {
                    say("copy share (threads): allocators are lost");
                    return &g_things[2047];
                }
                a = &g_things[n];
            } else if (of(a).inPool.exchange(0) != 1) {
                say("copy share (threads): the pool held one twice");
            }
            if (s->OnObtain(a)) {
                ++inFlight;
                return a;
            }
        }
    };
    auto maker = [&](int id) {
        std::mt19937 rnd(static_cast<unsigned>(id) + 1u);
        for (int i = 0; i < kRounds; ++i) {
            Ctx* c = nullptr;
            while (!c) {
                std::lock_guard<std::mutex> l(contextLock);
                if (!freeContexts.empty()) {
                    c = freeContexts.back();
                    freeContexts.pop_back();
                }
            }
            if (!c->field) c->field = obtain();
            Truth& t = of(c->field);
            t.inContext = 1;
            if (t.recording.fetch_add(1) != 0) say("copy share (threads): two lists recorded into one allocator at a time");
            Batch b;
            void* const a = c->field;
            t.batches.fetch_add(1);
            if (!s->OnFinalize(&c->field, c->field, &b, &Finalize, inFlight)) Finalize(&c->field, &b);
            if (b.carried != a) say("copy share (threads): a batch without its allocator");
            t.recording.fetch_sub(1);  // the batch is not on its way yet: the allocator is still this copy's
            if (!c->field) t.inContext = 0;
            {
                std::lock_guard<std::mutex> l(contextLock);  // the context goes back before the batch is submitted, as in the game
                freeContexts.push_back(c);
            }
            size_t waiting = 0;
            {
                std::lock_guard<std::mutex> l(queueLock);
                queue.push_back(b.carried);
                waiting = queue.size();
            }
            if (rnd() % 4096 == 0) s->on = !s->on.load();
            while (waiting > kMost) {
                std::this_thread::yield();
                std::lock_guard<std::mutex> l(queueLock);
                waiting = queue.size();
            }
        }
        --makersLeft;
    };
    auto bringBack = [&](void* a) {
        of(a).batches.fetch_sub(1);
        const auto r = s->OnRelease(a);
        if (r != CopyShare::Back::Held) --inFlight;
        if (r != CopyShare::Back::Game) return;
        Truth& t = of(a);
        if (t.batches.load() != 0) say("copy share (threads): reset while a batch still uses it");
        if (t.inContext.load() != 0) say("copy share (threads): reset while a context keeps it");
        if (t.inPool.exchange(1) != 0) say("copy share (threads): given back twice");
        std::lock_guard<std::mutex> l(poolLock);
        pool.push_back(a);
    };
    auto card = [&]() {
        std::mt19937 rnd(99);
        size_t until = 300;
        for (;;) {
            void* a = nullptr;
            const bool last = makersLeft.load() == 0;
            {
                std::lock_guard<std::mutex> l(queueLock);
                if (last && queue.empty()) return;
                if (last || queue.size() > until) {
                    const size_t at = rnd() % queue.size();
                    a = queue[at];
                    queue[at] = queue.back();
                    queue.pop_back();
                } else {
                    until = rnd() % 500;  // the pile grows and shrinks across the threshold
                }
            }
            if (a) bringBack(a);
            else std::this_thread::yield();
        }
    };
    std::thread t0(maker, 0), t1(maker, 1), t2(card);
    t0.join();
    t1.join();
    t2.join();
    // Switched off: every context hands over what it keeps with its next copy.
    s->on = false;
    for (auto& c : contexts) {
        if (!c.field) continue;
        Batch b;
        void* const a = c.field;
        of(a).batches.fetch_add(1);
        if (!s->OnFinalize(&c.field, c.field, &b, &Finalize, inFlight)) Finalize(&c.field, &b);
        of(a).inContext = 0;
        bringBack(b.carried);
    }
    const char* const w = wrong.load();
    Check(w == nullptr, w ? w : "copy share (threads): 100,000 copies on two threads, batches back in random order, key switched meanwhile: never reset in use");
    Check(s->copies.load() > 1000 && s->blocks.load() > 0 && s->copies.load() > 3 * s->blocks.load(), "copy share (threads): it did share");
    Check(!s->failed.load() && s->checksFailed.load() == 0 && s->kept.load() == 0 && inFlight.load() == 0 &&
              static_cast<int>(pool.size()) == made.load(),
          "copy share (threads): at the end every allocator is in the pool once, no check failed");
}

static void Run()
{
    printf("\nCopyAllocatorShare (S-106): several copies in one command allocator\n");
    Check(!opf::Config().copyAllocatorShare, "CopyAllocatorShare: 0 by default");
    Rules();
    Threads();
    const char* const why = opf::CopyAllocatorShareHookSelfTest();
    Check(why == nullptr, why ? why : "copy share (hooks): key 0 changes no call; 159 copies at once take 69 allocators; one in use is never handed out or reset");
}
}  // namespace copyshare_test
