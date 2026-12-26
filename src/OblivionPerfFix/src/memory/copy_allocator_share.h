// CopyAllocatorShare (S-106): the rules and the books, apart from the hooks (allocator_trim.cpp calls them; the self-test runs them on
// made-up allocators). Included after common.h.
//
// Why (measured 2026-12-25, in test runs and in normal play): every texture or buffer that is made with contents gets a command
// allocator of its own from the copy queue's pool (UE 5.3.2: FD3D12CopyScope, D3D12CommandContext.cpp), and on AMD each takes 1 MB of
// video memory. When a loading screen comes up the game makes hundreds of such copies in one go (streamed textures are made
// smaller), and those allocators stay out for several tenths of a second (the last one 0.4 to 1.3 s): 413 to 645 of them, +0.39 GB within
// 0.1 s in one of the test runs.
//
// What: while many are out, a copy context keeps its allocator and records its next copy into it, up to 16 lists. Every batch
// (payload) that carries the allocator holds a reference, the context holds one while it keeps it; the game's own release (Reset, back
// to the pool) runs only with the last one. D3D12 allows several lists one after another in one allocator, one recording at a
// time, and a Reset only after all of them have finished on the card; the engine does the same with its barrier allocator. 16: on
// AMD an allocator took its next 1 MB at the 17th list (measured with empty lists on the direct queue; with real copies, 244 to 502
// shared behind a loading screen, video memory use did not jump any more).
//
// Nobody waits here, so nothing can hang. Whatever is odd ends in the game's own path: key off, table full, Finalize not found.
//
// Threads: OnFinalize and OnObtain run on whatever thread makes the texture or buffer. A context, and with it the allocator it keeps,
// belongs to one thread at a time and is handed on through the engine's lock-free list. OnRelease runs on the RHI interrupt thread (the
// payload's destructor, once its fence has passed). The references are raised before the game's Finalize, and so before the
// batch can be submitted.
//
// The checks. The reference count alone cannot show its own mistake (an allocator reset while the card still reads it gives no error
// without the debug layer), so a second set of books runs beside it: batches carried, batches returned, kept by a context or not,
// out of the pool or not. They must agree before the game may reset a shared allocator. If they do not, that allocator is left out of
// the pool for good (1 MB lost), sharing is off until the game is started again, and one ERROR line is written.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace opf {

struct CopyShare {
    static constexpr int kLists = 16;    // copies in one allocator at most
    static constexpr int kFrom = 64;     // only from this many copy allocators out (95 % of the no-load minutes stay below)
    static constexpr int kSlots = 4096;  // allocator -> books; the largest load seen had about 930 copy allocators
    static constexpr int kProbe = 64;

    using GameFinalize = void (*)(void* context, void* payloads);
    enum class Back { Game, Held, KeepOut };  // the game's own release / still used / never again into the pool

    struct Slot {
        std::atomic<void*> key{nullptr};
        std::atomic<int32_t> refs{0};      // batches that carry it, plus one while a context keeps it; 0: the game's own one-batch use
        std::atomic<int32_t> uses{0};      // lists recorded into it since it left the pool (its context's thread only)
        std::atomic<int32_t> held{0};      // 1: a context keeps it
        std::atomic<int32_t> out{0};       // 1: out of the pool
        std::atomic<int32_t> bad{0};       // 1: its books did not agree: never again into the pool
        std::atomic<int64_t> carried{0};   // batches that took it along while shared, ever
        std::atomic<int64_t> returned{0};  // of these the ones that came back, ever
    };

    // set by the monitor thread
    std::atomic<bool> on{false};
    std::atomic<bool> always{false};  // lab CopyAllocatorShareAlways: share every copy, the stress case
    std::atomic<int> from{0};         // kFrom or more (SetCopyAllocatorShare). All members start as zero: no room in the DLL file for the table
    // state
    std::atomic<bool> ever{false};    // something was shared in this session: the pool's traffic is looked at from then on
    std::atomic<bool> failed{false};  // the books did not agree: off until the game is started again
    std::atomic<int64_t> kept{0};     // allocators a context keeps now (counted as out by the pool, but not in need)
    Slot slots[kSlots];
    // counts since the start
    std::atomic<int64_t> copies{0}, blocks{0}, handed{0}, heldBack{0}, tableFull{0}, checksFailed{0}, keptOut{0};
    // the burst that runs now
    std::atomic<int64_t> burstStart{0}, burstFirstBack{0}, burstLastBack{0}, burstPeak{0};
    int64_t tickCopies = 0, burstCopies0 = 0, burstBlocks0 = 0;  // monitor thread only
    void (*say)(const char* why) = nullptr;  // the one ERROR line (allocator_trim.cpp)

    static int64_t Now()
    {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return t.QuadPart;
    }

    void Fail(const char* why)
    {
        checksFailed.fetch_add(1, std::memory_order_relaxed);
        if (!failed.exchange(true) && say) say(why);
    }

    Slot* Find(void* a, bool insert)
    {
        const size_t h = static_cast<size_t>((reinterpret_cast<uintptr_t>(a) >> 4) * 0x9E3779B97F4A7C15ull >> 52);
        for (int i = 0; i < kProbe; ++i) {
            Slot& s = slots[(h + static_cast<size_t>(i)) & (kSlots - 1)];
            void* k = s.key.load(std::memory_order_acquire);
            if (k == a) return &s;
            if (!k) {
                if (!insert) return nullptr;
                if (s.key.compare_exchange_strong(k, a, std::memory_order_acq_rel) || k == a) return &s;
            }
        }
        if (insert) tableFull.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }

    // Copy allocators in need now: out of the pool, less those a resting context only keeps.
    int64_t Out(const std::atomic<int64_t>& inFlight) const
    {
        return inFlight.load(std::memory_order_relaxed) - kept.load(std::memory_order_relaxed);
    }

    void NoteBurst(int64_t inFlight)
    {
        int64_t zero = 0;
        if (burstStart.load(std::memory_order_relaxed) == 0 && burstStart.compare_exchange_strong(zero, Now(), std::memory_order_relaxed)) {
            burstFirstBack.store(0, std::memory_order_relaxed);  // nothing of an earlier burst
            burstLastBack.store(0, std::memory_order_relaxed);
        }
        int64_t p = burstPeak.load(std::memory_order_relaxed);
        while (inFlight > p && !burstPeak.compare_exchange_weak(p, inFlight, std::memory_order_relaxed)) {
        }
    }

    // FinalizeHook, a copy context whose allocator member is `field`. True: handled (the game's Finalize has run); false: nothing done.
    bool OnFinalize(void* context, void*& field, void* payloads, GameFinalize game, const std::atomic<int64_t>& inFlight)
    {
        void* const a = field;
        const bool active = on.load(std::memory_order_relaxed) && !failed.load(std::memory_order_relaxed);
        if (!a || (!active && !ever.load(std::memory_order_acquire))) return false;
        const bool busy = active && (always.load(std::memory_order_relaxed) || Out(inFlight) >= from.load(std::memory_order_relaxed));
        Slot* const s = Find(a, busy);
        if (!s) return false;

        if (s->held.load(std::memory_order_acquire) != 0) {
            // Kept from an earlier copy: one more batch carries it.
            const int32_t before = s->refs.fetch_add(1, std::memory_order_acq_rel);
            s->carried.fetch_add(1, std::memory_order_acq_rel);
            game(context, payloads);  // adds it to the batch and clears the context's member
            if (field) {              // it did not (never seen, and checked in its code at the start): the batch does not carry it
                s->carried.fetch_sub(1, std::memory_order_acq_rel);
                s->refs.fetch_sub(1, std::memory_order_acq_rel);
                Fail("a batch did not take the allocator along");
                return true;
            }
            copies.fetch_add(1, std::memory_order_relaxed);
            const int32_t uses = s->uses.load(std::memory_order_relaxed) + 1;
            // On with it while it has room and copies still pile up: many are out, or an earlier batch of this one is not back yet
            // (before counts the context and those batches).
            if (active && !s->bad.load(std::memory_order_relaxed) && uses < kLists && (busy || before > 1)) {
                s->uses.store(uses, std::memory_order_relaxed);
                field = a;
            } else {
                // Handed over: from here on only the batches hold it. The one just made is not submitted yet, so this is never the last.
                s->uses.store(0, std::memory_order_relaxed);
                s->held.store(0, std::memory_order_release);
                kept.fetch_sub(1, std::memory_order_relaxed);
                s->refs.fetch_sub(1, std::memory_order_acq_rel);
                handed.fetch_add(1, std::memory_order_relaxed);
            }
            return true;
        }

        if (!busy || s->bad.load(std::memory_order_relaxed)) return false;
        if (s->refs.load(std::memory_order_acquire) != 0 ||
            s->carried.load(std::memory_order_acquire) != s->returned.load(std::memory_order_acquire)) {
            s->bad.store(1);
            keptOut.fetch_add(1, std::memory_order_relaxed);
            Fail("an allocator came with batches of an earlier use still open");
            return false;
        }
        // The first copy of an allocator this context obtained: one reference for the batch, one for the context. All of it stands
        // before the game's Finalize, so before the batch exists for any other thread.
        s->out.store(1, std::memory_order_relaxed);
        s->uses.store(1, std::memory_order_relaxed);
        s->carried.fetch_add(1, std::memory_order_acq_rel);
        s->held.store(1, std::memory_order_relaxed);
        kept.fetch_add(1, std::memory_order_relaxed);
        ever.store(true, std::memory_order_release);
        s->refs.store(2, std::memory_order_release);
        game(context, payloads);
        if (field) {  // as above: it stays the context's, unshared
            s->refs.store(0, std::memory_order_release);
            s->carried.fetch_sub(1, std::memory_order_acq_rel);
            s->held.store(0, std::memory_order_release);
            kept.fetch_sub(1, std::memory_order_relaxed);
            Fail("a batch did not take the allocator along");
            return true;
        }
        field = a;
        copies.fetch_add(1, std::memory_order_relaxed);
        blocks.fetch_add(1, std::memory_order_relaxed);
        NoteBurst(inFlight.load(std::memory_order_relaxed));
        return true;
    }

    // ReleaseHook, a copy allocator: one batch that carried it is done.
    Back OnRelease(void* a)
    {
        if (!ever.load(std::memory_order_acquire)) return Back::Game;
        Slot* const s = Find(a, false);
        if (!s) return Back::Game;  // never shared
        if (s->bad.load(std::memory_order_acquire)) {
            // counted out of the pool once, however many batches still bring it
            return s->out.exchange(0, std::memory_order_acq_rel) != 0 ? Back::KeepOut : Back::Held;
        }
        if (s->refs.load(std::memory_order_acquire) == 0) {
            // The game's own use, one batch. It must be out of the pool: in it twice, two contexts would get it.
            if (s->out.exchange(0, std::memory_order_acq_rel) == 1) return Back::Game;
            s->bad.store(1);
            keptOut.fetch_add(1, std::memory_order_relaxed);
            Fail("an allocator came back that was in the pool already");
            return Back::Held;  // it has been counted back before
        }
        if (burstStart.load(std::memory_order_relaxed) != 0) {  // for the log line only; batches that come back between two bursts belong to none
            const int64_t now = Now();
            int64_t zero = 0;
            if (burstFirstBack.load(std::memory_order_relaxed) == 0) burstFirstBack.compare_exchange_strong(zero, now, std::memory_order_relaxed);
            burstLastBack.store(now, std::memory_order_relaxed);
        }
        s->returned.fetch_add(1, std::memory_order_acq_rel);
        if (s->refs.fetch_sub(1, std::memory_order_acq_rel) - 1 > 0) {
            heldBack.fetch_add(1, std::memory_order_relaxed);
            return Back::Held;
        }
        // The last reference. The other books must say so too before the game resets it.
        const bool agree = s->held.load(std::memory_order_acquire) == 0 &&
                           s->carried.load(std::memory_order_acquire) == s->returned.load(std::memory_order_acquire) &&
                           s->out.load(std::memory_order_acquire) == 1;
        s->out.store(0, std::memory_order_release);
        if (agree) return Back::Game;
        s->bad.store(1);
        keptOut.fetch_add(1, std::memory_order_relaxed);
        Fail("the last batch of a shared allocator is back, but its books do not agree");
        return Back::KeepOut;
    }

    // ObtainHook, a copy allocator that came out of the pool or was just made. False: do not use it, take another one. Its count is left
    // as it is: whoever still holds it would else reset it in use. Refused ones never go back to the pool, so the caller's loop ends.
    bool OnObtain(void* a)
    {
        if (!ever.load(std::memory_order_acquire)) return true;
        Slot* const s = Find(a, false);
        if (!s) return true;
        if (!s->bad.load(std::memory_order_acquire) && s->refs.load(std::memory_order_acquire) == 0 &&
            s->held.load(std::memory_order_acquire) == 0 && s->out.exchange(1, std::memory_order_acq_rel) == 0)
            return true;
        if (s->bad.exchange(1) == 0) keptOut.fetch_add(1, std::memory_order_relaxed);
        Fail("the pool handed out an allocator that is still in use");
        return false;
    }

    struct Burst {
        int64_t copies = 0, blocks = 0, peak = 0;
        double firstBackMs = -1, lastBackMs = -1;
    };
    // Monitor thread, once a second. True once a burst is over (no new shared copy for a second, fewer out than the threshold), or after
    // maxSeconds of one (CopyAllocatorShareAlways never pauses).
    bool TakeBurst(const std::atomic<int64_t>& inFlight, double ticksPerMs, Burst* b, double maxSeconds = 20)
    {
        const int64_t start = burstStart.load(std::memory_order_relaxed);
        const int64_t c = copies.load(std::memory_order_relaxed);
        const bool quiet = c == tickCopies;
        tickCopies = c;
        if (start == 0 || ticksPerMs <= 0) return false;
        const bool over = quiet && Out(inFlight) < from.load(std::memory_order_relaxed);
        if (!over && static_cast<double>(Now() - start) / ticksPerMs < maxSeconds * 1000.0) return false;
        const int64_t n = blocks.load(std::memory_order_relaxed);
        const int64_t first = burstFirstBack.exchange(0, std::memory_order_relaxed), last = burstLastBack.exchange(0, std::memory_order_relaxed);
        b->copies = c - burstCopies0;
        b->blocks = n - burstBlocks0;
        b->peak = burstPeak.exchange(0, std::memory_order_relaxed);
        b->firstBackMs = first ? static_cast<double>(first - start) / ticksPerMs : -1.0;
        b->lastBackMs = last ? static_cast<double>(last - start) / ticksPerMs : -1.0;
        burstCopies0 = c;
        burstBlocks0 = n;
        burstStart.store(0, std::memory_order_relaxed);
        return true;
    }
};

}  // namespace opf
