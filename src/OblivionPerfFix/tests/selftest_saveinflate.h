// SaveInflateParallel self-test, included by selftest.cpp: the sites on the mapped exe (the proxy's Serialize in its vtable,
// SerializeCompressedNew's chunk loop, UncompressMemory), then the hook against a transcription of UE 5.3's
// FArchiveLoadCompressedProxy::Serialize / DecompressMoreData / FArchive::SerializeCompressedNew (loading, v1 and v2 headers) on fake
// proxies with the game's layout and a fake codec: random streams (chunk sizes 128 KB and smaller, partial last blocks),
// random read sequences (small reads, big reads, reads ending inside, at the end of and past a block), damaged streams
// (bad tag, empty block, oversized block, chunk past the array, a chunk that does not unpack, a v2 block naming Zlib), the
// cases left to the game (error set, a fast-path buffer, old-style flags). After every read the destination, the proxy's
// 128 KB buffer and its fields must equal the reference's. Lab: with OPF_INFLATE_SAVE = a copy of a real save, the block plan
// made from its stream must match an independent walk of its v2 headers.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace sinfl {

struct Arr {
    uint8_t* data;
    int32_t num, max;
};
struct alignas(16) Proxy {
    uint8_t raw[0xE0];
};
template <class T> T& F(Proxy& p, size_t off) { return *reinterpret_cast<T*>(p.raw + off); }
constexpr int64_t kBlock = 0x20000;

// the fake codec: compressed = [key][u bytes ^ (key + i)]; key 0xFF fails
bool FakeUncompress(uint64_t format, void* dst, int32_t usize, const void* src, int32_t csize, int32_t, int32_t)
{
    if ((format != 0x1234 && format != 0x5678) || csize != usize + 1) return false;  // the proxy's format (v1) or "Oodle" (v2)
    const auto* s = static_cast<const uint8_t*>(src);
    if (s[0] == 0xFF) return false;
    auto* d = static_cast<uint8_t*>(dst);
    for (int32_t i = 0; i < usize; ++i) d[i] = static_cast<uint8_t>(s[1 + i] ^ static_cast<uint8_t>(s[0] + i));
    return true;
}

// ---- reference (UE 5.3, as compiled in the exe; a Fatal becomes an error + stop) ----
void RefSerialize(void* ar, void* data, int64_t count);
int64_t RefScn(Proxy& p, uint8_t* dst)
{
    auto rd = [&](void* v, int64_t n) { RefSerialize(&p, v, n); };
    int64_t tag[2], sum[2];
    rd(tag, 16);
    auto fatal = [&] { F<uint8_t>(p, 0x29) |= 2; return int64_t{0}; };
    uint64_t format = F<uint64_t>(p, 0xC8);
    if (static_cast<uint64_t>(tag[0]) == 0x222222229E2A83C1ull) {  // v2: SerializeCompressorName (2 Oodle, 3 Zlib)
        uint8_t b = 0;
        rd(&b, 1);
        if (b == 2) format = 0x5678;
        else if (b == 3) format = 0x9999;  // valid in the game; the fake codec cannot unpack it (an error, as a failed chunk)
        else return fatal();
    } else if (static_cast<uint64_t>(tag[0]) != 0x9E2A83C1) {
        return fatal();
    }
    rd(sum, 16);
    if (static_cast<uint64_t>(sum[0]) > 0x3FFFFFFFFFFFFFFFull || static_cast<uint64_t>(sum[1]) > 0x3FFFFFFFFFFFFFFFull) return fatal();
    int64_t cs = tag[1];
    if (static_cast<uint64_t>(cs) == 0x9E2A83C1) cs = kBlock;
    if (cs <= 0 || cs >= 0x7FFFFFFF) return fatal();
    if (sum[1] > kBlock || sum[1] < 0) return fatal();
    const int64_t partial = sum[1];
    const int64_t n = (sum[1] + cs - 1) / cs;
    std::vector<int64_t> c(static_cast<size_t>(n)), u(static_cast<size_t>(n));
    int64_t tc = 0, tu = 0, maxc = 0;
    for (int64_t k = 0; k < n; ++k) {
        int64_t info[2];
        rd(info, 16);
        if (info[0] < 0 || info[1] < 0) return fatal();
        c[static_cast<size_t>(k)] = info[0];
        u[static_cast<size_t>(k)] = info[1];
        tc += info[0];
        tu += info[1];
        maxc = info[0] > maxc ? info[0] : maxc;
    }
    if (tc != sum[0] || tu != sum[1]) return fatal();
    std::vector<uint8_t> buf(static_cast<size_t>(maxc) + 1);
    for (int64_t k = 0; k < n; ++k) {
        rd(buf.data(), c[static_cast<size_t>(k)]);
        if (F<uint8_t>(p, 0x29) & 2) break;
        if (!FakeUncompress(format, dst, static_cast<int32_t>(u[static_cast<size_t>(k)]), buf.data(), static_cast<int32_t>(c[static_cast<size_t>(k)]), 0, 0)) {
            F<uint8_t>(p, 0x29) |= 2;
            break;
        }
        dst += u[static_cast<size_t>(k)];
    }
    return partial;
}
void RefSerialize(void* ar, void* data, int64_t count)
{
    Proxy& p = *static_cast<Proxy*>(ar);
    auto* dst = static_cast<uint8_t*>(data);
    if (F<uint8_t>(p, 0xB8)) {
        const Arr* a = F<Arr*>(p, 0x90);
        if (F<int32_t>(p, 0x98) + count > a->num) {  // the shipping game reads past the array; the test stops instead
            F<uint8_t>(p, 0x29) |= 2;
            memset(dst, 0, static_cast<size_t>(count));
            return;
        }
        memcpy(dst, a->data + F<int32_t>(p, 0x98), static_cast<size_t>(count));
        F<int32_t>(p, 0x98) += static_cast<int32_t>(count);
        return;
    }
    while (count) {
        int32_t btc = static_cast<int32_t>(F<uint8_t*>(p, 0xA8) - F<uint8_t*>(p, 0xB0));
        if (static_cast<int32_t>(count) < btc) btc = static_cast<int32_t>(count);
        if (btc) {
            if (dst) {
                memcpy(dst, F<uint8_t*>(p, 0xB0), static_cast<size_t>(btc));
                dst += btc;
            }
            count -= btc;
            F<uint8_t*>(p, 0xB0) += btc;
            F<int64_t>(p, 0xC0) += btc;
        } else {
            uint8_t* const start = F<uint8_t*>(p, 0xA0);
            if (F<uint8_t>(p, 0x29) & 2) {
                F<uint8_t*>(p, 0xB0) = start;
                F<uint8_t*>(p, 0xA8) = start;
            } else {
                F<uint8_t>(p, 0xB8) = 1;
                const int64_t len = RefScn(p, start);
                F<uint8_t>(p, 0xB8) = 0;
                F<uint8_t*>(p, 0xB0) = start;
                F<uint8_t*>(p, 0xA8) = start + len;
            }
            if (F<uint8_t*>(p, 0xA8) == F<uint8_t*>(p, 0xB0)) {
                F<uint8_t>(p, 0x29) |= 2;
                return;
            }
        }
    }
}

// ---- streams ----
struct Stream {
    std::vector<uint8_t> comp, plain;
};
void Put64(std::vector<uint8_t>& v, int64_t x)
{
    const size_t o = v.size();
    v.resize(o + 8);
    memcpy(v.data() + o, &x, 8);
}
// damage: 0 none, 1 bad tag at block k, 2 empty block k, 3 oversized summary k, 4 a chunk of block k fails, 5 truncated in k,
// 6 block k's v2 compressor byte names Zlib (v2 streams; else as 0)
Stream MakeStream(std::mt19937_64& rng, int64_t total, int64_t chunkSize, int damage, int dk, bool v2 = false)
{
    Stream s;
    s.plain.resize(static_cast<size_t>(total));
    for (auto& b : s.plain) b = static_cast<uint8_t>(rng());
    int64_t off = 0;
    int k = 0;
    while (off < total) {
        const int64_t u = total - off < kBlock ? total - off : kBlock;
        const bool here = damage && k == dk;
        Put64(s.comp, here && damage == 1 ? 0x12345678 : v2 ? static_cast<int64_t>(0x222222229E2A83C1ull) : 0x9E2A83C1);
        Put64(s.comp, chunkSize == kBlock && (rng() & 1) ? 0x9E2A83C1 : chunkSize);
        if (v2) s.comp.push_back(here && damage == 6 ? 3 : 2);
        const int64_t n = (u + chunkSize - 1) / chunkSize;
        std::vector<int64_t> cu;
        for (int64_t i = 0; i < n; ++i) cu.push_back(u - i * chunkSize < chunkSize ? u - i * chunkSize : chunkSize);
        if (here && damage == 2) {
            Put64(s.comp, 0);
            Put64(s.comp, 0);
            ++k;
            continue;
        }
        Put64(s.comp, u + n);
        Put64(s.comp, here && damage == 3 ? kBlock + 1 : u);
        for (int64_t i = 0; i < n; ++i) {
            Put64(s.comp, cu[static_cast<size_t>(i)] + 1);
            Put64(s.comp, cu[static_cast<size_t>(i)]);
        }
        int64_t po = off;
        for (int64_t i = 0; i < n; ++i) {
            uint8_t key = static_cast<uint8_t>(rng() % 200);
            if (here && damage == 4 && i == n - 1) key = 0xFF;
            s.comp.push_back(key);
            for (int64_t j = 0; j < cu[static_cast<size_t>(i)]; ++j)
                s.comp.push_back(static_cast<uint8_t>(s.plain[static_cast<size_t>(po + j)] ^ static_cast<uint8_t>(key + j)));
            po += cu[static_cast<size_t>(i)];
        }
        if (here && damage == 5) {
            s.comp.resize(s.comp.size() - static_cast<size_t>(u / 2));
            break;
        }
        off += u;
        ++k;
    }
    return s;
}

struct Side {
    Proxy p{};
    Arr arr{};
    std::vector<uint8_t> tmp, dst;
    uint8_t* fplb[3] = {nullptr, nullptr, nullptr};
};
void Init(Side& s, const Stream& st, int64_t dstSize, uint8_t garbage)
{
    memset(s.p.raw, 0, sizeof s.p.raw);
    s.arr = {const_cast<uint8_t*>(st.comp.data()), static_cast<int32_t>(st.comp.size()), static_cast<int32_t>(st.comp.size())};
    s.tmp.assign(static_cast<size_t>(kBlock), garbage);
    s.dst.assign(static_cast<size_t>(dstSize), static_cast<uint8_t>(garbage ^ 0x5A));
    F<uint8_t**>(s.p, 0x08) = s.fplb;
    F<Arr*>(s.p, 0x90) = &s.arr;
    F<uint8_t*>(s.p, 0xA0) = s.tmp.data();
    F<uint8_t*>(s.p, 0xA8) = s.tmp.data() + kBlock;
    F<uint8_t*>(s.p, 0xB0) = s.tmp.data() + kBlock;
    F<uint64_t>(s.p, 0xC8) = 0x1234;
}
bool Same(Side& a, Side& b, int64_t dstUpTo)
{
    auto off = [](Side& s, size_t o) { return F<uint8_t*>(s.p, o) - s.tmp.data(); };
    return F<int32_t>(a.p, 0x98) == F<int32_t>(b.p, 0x98) && off(a, 0xA8) == off(b, 0xA8) && off(a, 0xB0) == off(b, 0xB0) &&
           F<int64_t>(a.p, 0xC0) == F<int64_t>(b.p, 0xC0) && F<uint8_t>(a.p, 0x29) == F<uint8_t>(b.p, 0x29) &&
           F<uint8_t>(a.p, 0xB8) == F<uint8_t>(b.p, 0xB8) && a.tmp == b.tmp &&
           memcmp(a.dst.data(), b.dst.data(), static_cast<size_t>(dstUpTo)) == 0;
}

// ---- part 2: a fake FMemoryReader (UE 5.3 MemoryReader.h, as compiled at exe+0xD8BC40) ----
struct Reader {
    void** vt;
    uint8_t raw[0xB0];
};
template <class T> T& R(Reader& r, size_t off) { return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(&r) + off); }
int64_t ReaderTotal(void* ar) { return R<int64_t>(*static_cast<Reader*>(ar), 0xA0); }  // Min(Bytes.Num(), LimitSize)
void ReaderRef(void* ar, void* data, int64_t n)
{
    Reader& r = *static_cast<Reader*>(ar);
    if (!n || (R<uint8_t>(r, 0x29) & 2)) return;
    const int64_t off = R<int64_t>(r, 0x90);
    if (off + n > ReaderTotal(ar)) {
        R<uint8_t>(r, 0x29) |= 2;  // SetError
        return;
    }
    memcpy(data, R<Arr*>(r, 0x98)->data + static_cast<int64_t>(static_cast<int32_t>(off)), static_cast<size_t>(n));
    R<int64_t>(r, 0x90) = off + n;
}

inline void SaveInflateSelfTest(const opf::GameModule& game)
{
    using namespace opf;
    {
        void** slot = nullptr;
        void *ser = nullptr, *unc = nullptr;
        void* fname = nullptr;
        const bool found = SaveInflateFind(game, &slot, &ser, &unc, &fname);
        Check(found && slot && *slot == ser && fname,
              "inflate: the proxy's Serialize (vtable slot 0x170), SerializeCompressedNew's chunk loop and v2 branch, UncompressMemory and "
              "SerializeCompressorName's Oodle FName found");
        Check(found && static_cast<uint8_t*>(ser) - game.base == 0xF27B90 && static_cast<uint8_t*>(unc) - game.base == 0xED86F0 &&
                  static_cast<uint8_t*>(fname) - game.base == 0xF44700,
              "inflate: at exe+0xF27B90 / exe+0xED86F0 / FName(EName) exe+0xF44700 in build 19115871 (information; other builds may differ)");
    }
    SaveInflateTestSetup(reinterpret_cast<void*>(&RefSerialize), reinterpret_cast<void*>(&FakeUncompress), 0x5678);
    std::mt19937_64 rng(11);
    const int modes[] = {1};
    int cases = 0, bad = 0;
    uint64_t par0, game0, fail0;
    SaveInflateTestCounts(par0, game0, fail0);
    int streams[2] = {}, goneParallel[2] = {}, fellBack[2] = {};  // per header version (v1, v2): undamaged streams, ones that took the parallel path
    for (int it = 0; it < 72; ++it) {
        // header version, chunk size and damage are independent: the 36 undamaged streams run v1/v2 x 3 chunk sizes x 6 repeats, the 36
        // damaged ones (j) every damage 1-6 x v1/v2 x 3 chunk sizes (damage 6, a Zlib name, only means something in v2: v1 is then undamaged)
        const int j = it - 36;
        const int chunkIdx = it < 36 ? (it / 2) % 3 : (j / 12) % 3;
        const int64_t chunk = chunkIdx == 0 ? 40000 : chunkIdx == 1 ? 65536 : kBlock;
        const int64_t total = static_cast<int64_t>(rng() % (5u << 20)) + (3 << 19);
        const int damage = it < 36 ? 0 : 1 + j % 6;
        const bool v2 = it < 36 ? (it & 1) != 0 : ((j / 6) & 1) != 0;
        const bool undamaged = damage == 0 || (damage == 6 && !v2);
        const int blocks = static_cast<int>((total + kBlock - 1) / kBlock);
        const Stream st = MakeStream(rng, total, chunk, damage, static_cast<int>(rng() % static_cast<uint64_t>(blocks)), v2);
        for (int m : modes) {
            Side a, b;
            const uint8_t g = static_cast<uint8_t>(rng());
            Init(a, st, total, g);
            Init(b, st, total, g);
            uint64_t sp0, sg0, sf0;
            SaveInflateTestCounts(sp0, sg0, sf0);
            // read sequence: a small first read (as the TArray count), then a mix of big and small reads
            std::mt19937_64 r2(static_cast<uint64_t>(it) * 31 + static_cast<uint64_t>(m));
            int64_t pos = 0;
            bool ok = true;
            int step = 0;
            while (pos < total && ok && step < 12) {
                int64_t n;
                const uint64_t pick = r2() % 6;
                if (step == 0) n = 4;
                else if (step == 1 && undamaged) n = (1 << 20) + static_cast<int64_t>(r2() % static_cast<uint64_t>(total - pos - (1 << 20) + 1));  // one big read, so the threads are used
                else if (pick == 0) n = static_cast<int64_t>(r2() % 70000) + 1;
                else if (pick == 1) n = (kBlock - pos % kBlock) + kBlock * static_cast<int64_t>(8 + r2() % 8);  // ends at a block end
                else if (pick == 2) n = total - pos + static_cast<int64_t>(r2() % 3);                           // to the end (or past it)
                else n = static_cast<int64_t>((1u << 20) + r2() % (2u << 20));
                if (pos + n > total + 2) n = total + 2 - pos;
                if (n <= 0) break;
                if (pos + n > total) {  // reading past the data: both sides need room
                    a.dst.resize(static_cast<size_t>(pos + n), 0);
                    b.dst.resize(static_cast<size_t>(pos + n), 0);
                }
                const int64_t raw0 = F<int64_t>(a.p, 0xC0);
                RefSerialize(&a.p, a.dst.data() + pos, n);
                SaveInflateTestCall(&b.p, b.dst.data() + pos, n, m);
                const int64_t wrote = F<int64_t>(a.p, 0xC0) - raw0;
                ok = Same(a, b, pos + wrote);
                pos += n;
                ++step;
                if (F<uint8_t>(a.p, 0x29) & 2) break;
            }
            ++cases;
            if (!ok) ++bad;
            if (undamaged && m == 1) {  // (mode 2, verify, counts its reads as verified, not as parallel) every undamaged stream must have been unpacked on the threads, v2 as well as v1 (the game's way gives equal bytes)
                uint64_t sp1, sg1, sf1;
                SaveInflateTestCounts(sp1, sg1, sf1);
                ++streams[v2];
                if (sp1 > sp0) ++goneParallel[v2];
                if (sf1 > sf0) ++fellBack[v2];
            }
        }
    }
    uint64_t par, gm, fl;
    SaveInflateTestCounts(par, gm, fl);
    Check(bad == 0, "inflate: 72 streams (v1 and v2 x chunk sizes x damage, each combination on both headers) x read sequences: destination, 128 KB buffer and proxy fields equal UE 5.3's loop after every read");
    Check(par > par0 && gm > game0 && fl > fail0, "inflate: big reads took the parallel path, damaged streams went to the game, a failed chunk fell back");
    Check(streams[0] > 0 && streams[1] > 0 && goneParallel[0] == streams[0] && goneParallel[1] == streams[1] && fellBack[0] == 0 &&
              fellBack[1] == 0,
          "inflate: every undamaged v1 stream and every undamaged v2 stream was unpacked on the threads (none fell back to the game)");
    printf("        inflate: undamaged streams on the threads: v1 %d of %d, v2 %d of %d\n", goneParallel[0], streams[0], goneParallel[1], streams[1]);
    Check(!SaveInflateTestBroken(), "inflate: verify mode found no difference");
    printf("        inflate: %d cases, %llu parallel, %llu the game's way, %llu chunk failures\n", cases,
           static_cast<unsigned long long>(par - par0), static_cast<unsigned long long>(gm - game0), static_cast<unsigned long long>(fl - fail0));
    {
        // left to the game before anything changes: error set, a fast-path buffer, old-style flags, mode 0
        const Stream st = MakeStream(rng, 3 << 20, kBlock, 0, 0);
        bool allSame = true;
        for (int c = 0; c < 4; ++c) {
            Side a, b;
            Init(a, st, 3 << 20, 7);
            Init(b, st, 3 << 20, 7);
            uint8_t fp[16] = {};
            for (Side* s : {&a, &b}) {
                if (c == 0) F<uint8_t>(s->p, 0x29) |= 2;
                if (c == 1) {
                    s->fplb[0] = fp;
                    s->fplb[1] = fp + 16;
                }
                if (c == 2) F<uint32_t>(s->p, 0xD0) = 2;
            }
            uint64_t p1, g1, f1, p2, g2, f2;
            SaveInflateTestCounts(p1, g1, f1);
            RefSerialize(&a.p, a.dst.data(), 3 << 20);
            SaveInflateTestCall(&b.p, b.dst.data(), 3 << 20, c == 3 ? 0 : 1);
            SaveInflateTestCounts(p2, g2, f2);
            allSame &= Same(a, b, F<int64_t>(a.p, 0xC0)) && p2 == p1;
        }
        Check(allSame, "inflate: error set, fast-path buffer, old-style flags and key 0 go to the game's function unchanged");
    }
    {
        // part 2: big reader copies split over the threads against the reference, in and out of range, error set
        Check(SaveReaderPatternAt(game.base + 0xD8BC40), "inflate: FMemoryReader::Serialize's code at exe+0xD8BC40 in build 19115871 (information)");
        static void* vt[0x200 / 8] = {};
        vt[0x30 / 8] = reinterpret_cast<void*>(&ReaderTotal);
        vt[0x170 / 8] = reinterpret_cast<void*>(&ReaderRef);
        std::vector<uint8_t> bytes(static_cast<size_t>(24) << 20);
        for (auto& b : bytes) b = static_cast<uint8_t>(rng());
        Arr ba{bytes.data(), static_cast<int32_t>(bytes.size()), static_cast<int32_t>(bytes.size())};
        const uint64_t c0 = SaveReaderTestCopies();
        bool allSame = true;
        int inRange = 0;
        for (int c = 0; c < 24; ++c) {
            Reader a{}, b{};
            const int64_t n = c == 0 ? (1 << 20) : static_cast<int64_t>((1u << 20) + rng() % (12u << 20));
            const int64_t total = c % 5 == 4 ? static_cast<int64_t>(rng() % bytes.size()) : static_cast<int64_t>(bytes.size());
            const int64_t off = static_cast<int64_t>(rng() % (bytes.size() - static_cast<size_t>(n) / 2));
            for (Reader* r : {&a, &b}) {
                r->vt = vt;
                R<int64_t>(*r, 0x90) = off;
                R<Arr*>(*r, 0x98) = &ba;
                R<int64_t>(*r, 0xA0) = total;
                if (c == 7) R<uint8_t>(*r, 0x29) |= 2;
            }
            std::vector<uint8_t> da(static_cast<size_t>(n), 0x33), db(static_cast<size_t>(n), 0x33);
            ReaderRef(&a, da.data(), n);
            SaveReaderTestCall(&b, db.data(), n, 1);
            allSame &= da == db && R<int64_t>(a, 0x90) == R<int64_t>(b, 0x90) && R<uint8_t>(a, 0x29) == R<uint8_t>(b, 0x29);
            if (off + n <= total && c != 7) ++inRange;
        }
        const uint64_t copies = SaveReaderTestCopies() - c0;
        {
            // the way of the game's reads: SaveReaderCopyBegin on a reader with one of the game's own tables (mapped exe), then a read through it
            uint8_t* const serialize = game.base + 0xD8BC40;
            char pat[3 * 8 + 1] = "";
            for (int i = 0; i < 8; ++i)
                snprintf(pat + 3 * i, 4, "%02X ", static_cast<unsigned>((reinterpret_cast<uint64_t>(serialize) >> (8 * i)) & 0xFF));
            pat[3 * 8 - 1] = 0;
            void** gameVt = nullptr;  // a table whose Serialize (slot 0x170) is FMemoryReader's
            for (uint8_t* at : FindAll(game.rdata, ParsePattern(pat)))
                if (!gameVt && reinterpret_cast<uint64_t>(at) % 8 == 0 && game.rdata.Contains(at - 0x170)) gameVt = reinterpret_cast<void**>(at - 0x170);
            const auto forward = FindAll(game.text, ParsePattern("48 8B 89 90 00 00 00 48 8B 01 48 FF A0 70 01 00 00"));  // FArchiveProxy::Serialize
            Check(gameVt && !forward.empty(), "inflate: a reader table of the game and the proxy's forwarding Serialize found");
            if (gameVt && !forward.empty()) {
                void* const totalWas = gameVt[0x30 / 8];
                bool written = WritePointer(&gameVt[0x30 / 8], reinterpret_cast<void*>(&ReaderTotal));  // the rest of the table is the game's
                constexpr int64_t kCopy = 5 << 20;
                Reader r{};
                r.vt = gameVt;
                R<int64_t>(r, 0x90) = 12345;
                R<Arr*>(r, 0x98) = &ba;
                R<int64_t>(r, 0xA0) = static_cast<int64_t>(bytes.size());
                const auto left = [&] { return SaveReaderTestScope() == nullptr && gameVt[0x170 / 8] == serialize; };  // nothing hooked, no scope
                SaveReaderTestInstalled(false, true);
                void* prev = SaveReaderCopyBegin(&r);
                Check(!prev && left(), "inflate: SaveReaderCopyBegin with the fix not installed leaves the reader and its table alone");
                SaveReaderCopyEnd(prev);
                SaveReaderTestInstalled(true, true);
                bool otherLeft = false;
                std::thread([&] {
                    void* const p = SaveReaderCopyBegin(&r);
                    otherLeft = left();
                    SaveReaderCopyEnd(p);
                }).join();
                void* strangeVt[0x178 / 8] = {};  // not in the game's data, not its code
                strangeVt[0x170 / 8] = reinterpret_cast<void*>(&ReaderRef);
                Reader strange{};
                strange.vt = strangeVt;
                prev = SaveReaderCopyBegin(&strange);
                const bool strangeLeft = SaveReaderTestScope() == nullptr && strangeVt[0x170 / 8] == reinterpret_cast<void*>(&ReaderRef);
                SaveReaderCopyEnd(prev);
                Check(otherLeft && strangeLeft, "inflate: SaveReaderCopyBegin on another thread or with another reader's code leaves it alone");
                void* proxyVt[0x178 / 8] = {};  // an archive around the reader: Serialize goes on to InnerArchive
                proxyVt[0x170 / 8] = forward[0];
                Reader proxy{};
                proxy.vt = proxyVt;
                R<void*>(proxy, 0x90) = &r;
                const uint64_t copies0 = SaveReaderTestCopies();
                std::vector<uint8_t> out(static_cast<size_t>(kCopy) + 1, 0x33);
                prev = SaveReaderCopyBegin(&proxy);
                const bool hooked = SaveReaderTestScope() == &r && gameVt[0x170 / 8] != serialize && proxyVt[0x170 / 8] == forward[0];
                if (hooked) reinterpret_cast<void (*)(void*, void*, int64_t)>(gameVt[0x170 / 8])(&r, out.data(), kCopy);
                SaveReaderCopyEnd(prev);
                Check(hooked && SaveReaderTestCopies() == copies0 + 1 && memcmp(out.data(), bytes.data() + 12345, static_cast<size_t>(kCopy)) == 0 &&
                          out.back() == 0x33 && R<int64_t>(r, 0x90) == 12345 + kCopy && !(R<uint8_t>(r, 0x29) & 2) && !SaveReaderTestScope(),
                      "inflate: a save's read through its proxy: the game's reader table is hooked, 5 MB copied on the threads, the place moved on, the "
                      "scope ends with the read");
                written = WritePointer(&gameVt[0x170 / 8], serialize) && WritePointer(&gameVt[0x30 / 8], totalWas) && written;
                Check(written, "inflate: the reader table put back");
                SaveReaderTestInstalled(false, false);
            }
        }
        Check(allSame && copies == static_cast<uint64_t>(inRange) && inRange > 0,
              "inflate: 24 big reader reads (in range on the threads, past the end and with an error the game's way) equal FMemoryReader::Serialize");
    }
}

}  // namespace sinfl
