// CrimeBlockOverflowFix self-test (S-149, #89), included by selftest.cpp: discovery on the mapped exe and fail closed on changed
// bytes; then crime lists of every size through the hooks' logic, with fakes that do what the game's length function, writer
// and reader do (16-bit sum 37 + 4 per witness; 33 + 4 per witness written and read without any limit).
#pragma once

namespace crimeblock {

using namespace opf;

struct Node {
    uint8_t* item;
    Node* next;
};
constexpr size_t kCrime = 0x50;
static uint8_t g_object[0x200];  // the save / load object: +28h position, +F8h version
static uint8_t*& Pos() { return *reinterpret_cast<uint8_t**>(g_object + 0x28); }
static int g_reads, g_writes;
static void* g_lastManager;
static const uint8_t* g_lastBlock;
static uint32_t g_readCrimes[6];
static std::vector<uint32_t> g_readNumbers[6];
static uint32_t Extra() { return g_object[0xF8] >= 0x1F && g_object[0xF8] <= 0x59 ? 6u : 0u; }

static uint32_t Witnesses(const uint8_t* c)
{
    uint32_t n = 0;
    for (auto* w = reinterpret_cast<const Node*>(c + 0x30); w && w->item; w = w->next) ++n;
    return n;
}
static uint16_t FakeLength(void* m)
{
    uint16_t len = 4;
    for (int i = 0; i < 6; ++i) {
        len = static_cast<uint16_t>(len + 2);
        for (auto* n = reinterpret_cast<Node**>(static_cast<uint8_t*>(m) + 0x50)[i]; n && n->item; n = n->next)
            len = static_cast<uint16_t>(len + 37 + Extra() + 4 * Witnesses(n->item));
    }
    return len;
}
static void Put(const void* p, size_t n) { memcpy(Pos(), p, n); Pos() += n; }
static void FakeWrite(void* m)
{
    ++g_writes;
    g_lastManager = m;
    const uint8_t zero[64] = {};
    Put(zero, 4);
    for (int i = 0; i < 6; ++i) {
        uint8_t* const countAt = Pos();
        Put(zero, 2);
        uint16_t count = 0;
        for (auto* n = reinterpret_cast<Node**>(static_cast<uint8_t*>(m) + 0x50)[i]; n && n->item; n = n->next, ++count) {
            Put("BLOKxx", Extra());
            Put(zero, 11);
            Put(n->item + 0x48, 4);  // the number
            Put(zero, 16);
            const uint32_t w = Witnesses(n->item);
            Put(&w, 2);
            for (uint32_t k = 0; k < w; ++k) Put(zero, 4);
        }
        memcpy(countAt, &count, 2);
    }
}
static void FakeRead(void*)
{
    ++g_reads;
    g_lastBlock = Pos();
    const uint8_t* p = Pos() + 4;
    for (int i = 0; i < 6; ++i) {
        uint16_t count = 0, w = 0;
        memcpy(&count, p, 2);
        p += 2;
        g_readCrimes[i] = count;
        g_readNumbers[i].clear();
        for (int k = 0; k < count; ++k) {
            uint32_t number = 0;
            memcpy(&number, p + Extra() + 11, 4);
            g_readNumbers[i].push_back(number);
            memcpy(&w, p + Extra() + 31, 2);
            p += Extra() + 33 + 4u * w;
        }
    }
    Pos() = const_cast<uint8_t*>(p);
}

// Six lists; crime k of list i has wit(i, k) witnesses; numbers fall from the head (newest) to the tail (oldest).
struct Lists {
    std::vector<uint8_t> crimes[6];
    std::vector<Node> nodes[6], seen;
    uint8_t form[0x20] = {};
    alignas(8) uint8_t manager[0x80] = {};
    template <class W> Lists(const uint32_t (&count)[6], W wit)
    {
        uint32_t total = 0;
        for (int i = 0; i < 6; ++i) for (uint32_t k = 0; k < count[i]; ++k) total += wit(i, k);
        seen.resize(total);
        size_t s = 0;
        for (int i = 0; i < 6; ++i) {
            crimes[i].resize(kCrime * count[i]);
            nodes[i].resize(count[i]);
            for (uint32_t k = 0; k < count[i]; ++k) {
                uint8_t* const c = crimes[i].data() + kCrime * k;
                const uint32_t number = count[i] - k, w = wit(i, k);
                memcpy(c + 0x48, &number, 4);
                Node* at = reinterpret_cast<Node*>(c + 0x30);
                for (uint32_t j = 0; j < w; ++j) {
                    if (j) { at->next = &seen[s++]; at = at->next; }
                    at->item = form;
                }
                nodes[i][k] = {c, k + 1 < count[i] ? &nodes[i][k + 1] : nullptr};
            }
            if (count[i]) reinterpret_cast<Node**>(manager + 0x50)[i] = nodes[i].data();
        }
    }
    uint64_t Hash() const
    {
        uint64_t h = HashWords(1, manager, sizeof manager);
        for (int i = 0; i < 6; ++i) {
            h = HashWords(h, nodes[i].data(), nodes[i].size() * sizeof(Node));
            h = HashWords(h, crimes[i].data(), crimes[i].size());
        }
        return HashWords(h, seen.data(), seen.size() * sizeof(Node));
    }
};

struct Saved {
    uint32_t length = 0;             // what the length call answered
    size_t written = 0;              // what the writer wrote
    bool live = false;               // the writer got the game's own manager
    bool unchanged = false;          // the live lists are bit for bit the same afterwards
    std::vector<uint8_t> block;      // exactly `length` bytes, as the file gets them
};
static Saved Save(Lists& l)
{
    Saved s;
    const uint64_t before = l.Hash();
    s.length = CrimeBlockTestLength(l.manager);
    std::vector<uint8_t> big(1 << 20, 0xEE);
    Pos() = big.data();
    CrimeBlockTestWrite(l.manager);
    s.written = static_cast<size_t>(Pos() - big.data());
    s.live = g_lastManager == l.manager;
    s.unchanged = l.Hash() == before;
    s.block.assign(big.begin(), big.begin() + s.length);
    return s;
}
// Loads a block with garbage behind it; true = the game's buffer itself was read.
static bool Load(const std::vector<uint8_t>& block)
{
    std::vector<uint8_t> mem(block);
    mem.resize(block.size() + 64);
    uint8_t manager[0x80] = {};
    Pos() = mem.data();
    CrimeBlockTestRead(manager, static_cast<uint32_t>(block.size()));
    return g_lastBlock == mem.data();
}
static uint32_t ReadTotal()
{
    uint32_t n = 0;
    for (uint32_t c : g_readCrimes) n += c;
    return n;
}

inline void Run(const GameModule& game)
{
    CrimeBlockInfo d{};
    const char *whyLoad = nullptr, *whySave = nullptr;
    const bool found = CrimeBlockDiscover(game, &d, &whyLoad, &whySave);
    Check(found, "crimeblock: the reader, the length function, the writer and their three calls found, the layout as expected");
    if (!found) {
        printf("      (load: %s; save: %s)\n", whyLoad ? whyLoad : "found", whySave ? whySave : "found");
        return;
    }
    if (game.timeDateStamp == 0xF19077A4u)
        Check(d.loadCall == game.base + 0x6712BEF && d.lengthCall == game.base + 0x671A9DA && d.writeCall == game.base + 0x671AACD &&
                  d.reader == game.base + 0x6744040 && d.length == game.base + 0x6743040 && d.writer == game.base + 0x6747700,
              "crimeblock: calls exe+0x6712BEF, 0x671A9DA, 0x671AACD (Steam 19115871)");

    // fail closed: one changed byte in each part; nothing may be found for that half
    const auto refused = [&](uint8_t* at, uint8_t value, bool loadHalf, const char* what) {
        const uint8_t orig[1] = {*at}, changed[1] = {value};
        if (!WriteCode(at, changed)) return Check(false, what);
        CrimeBlockInfo x{};
        const char *a = nullptr, *b = nullptr;
        CrimeBlockDiscover(game, &x, &a, &b);
        WriteCode(at, orig);
        Check((loadHalf ? a : b) != nullptr && (loadHalf ? b : a) == nullptr, what);
    };
    uint8_t* const readCrime = RipTarget(d.reader + 0xC9, 1, 5);
    uint8_t* const writeCrime = RipTarget(d.writer + 0x82, 1, 5);
    uint8_t* const crimeLength = RipTarget(d.length + 0x44, 1, 5);
    refused(d.reader, 0xE9, true, "crimeblock: a jump at the reader's entry (another mod): load half refused, save half still found");
    refused(readCrime + 0xCD + 10, 0x1C, true, "crimeblock: another place for a field in the read crime: load half refused");
    refused(d.loadCall, 0xE9, true, "crimeblock: the load's call changed: load half refused");
    refused(d.length, 0xE9, false, "crimeblock: a jump at the length function's entry: save half refused, load half still found");
    refused(crimeLength + 0x4B, 0x29, false, "crimeblock: 41 instead of 37 bytes per crime: save half refused");
    refused(d.writer, 0xE9, false, "crimeblock: a jump at the writer's entry: save half refused");
    refused(writeCrime + 0x5A + 10, 0x1C, false, "crimeblock: another place for a field in the written crime: save half refused");
    refused(RipTarget(d.writer + 0x29, 1, 5), 0xE9, false, "crimeblock: a jump at the entry of the save's byte writer: save half refused");
    refused(RipTarget(writeCrime + 0x5A + 0xAA, 1, 5), 0xE9, false, "crimeblock: a jump at the entry of the save's id writer: save half refused");
    refused(writeCrime + 0x5A + 0x14B + 1, static_cast<uint8_t>(writeCrime[0x5A + 0x14B + 1] ^ 0x10), false,
            "crimeblock: the witness count written by another function: save half refused");

    // install (the calls only; the mapped exe is not run)
    if (!Installed(InstallCrimeBlockOverflowFix(true), "CrimeBlockOverflowFix (installs on the mapped exe)")) return;
    CrimeBlockCounters c0{}, c{};
    Check(CrimeBlockInstalledInfo(&d, &c0), "crimeblock: both halves installed");
    bool stubs = true;
    for (uint8_t* call : {d.loadCall, d.lengthCall, d.writeCall}) {
        const uint8_t* const stub = RipTarget(call, 1, 5);
        stubs &= call[0] == 0xE8 && !game.text.Contains(stub) && stub[0] == 0xFF && stub[1] == 0x25;
    }
    Check(stubs, "crimeblock: the three calls go to jump stubs");
    Check(InstallCrimeBlockOverflowFix(true), "crimeblock: a second install finds it in place");

    const auto none = [](int, uint32_t) { return 0u; };
    const auto setup = [](bool on, uint8_t version = 0x7D) {
        memset(g_object, 0, sizeof g_object);
        g_object[0xF8] = version;
        CrimeBlockTestSetup(reinterpret_cast<void*>(&FakeRead), reinterpret_cast<void*>(&FakeLength), reinterpret_cast<void*>(&FakeWrite), g_object, on);
    };
    setup(true);

    // save: blocks that fit take the game's path
    for (uint8_t version : {uint8_t{0x7D}, uint8_t{0x59}, uint8_t{0x1F}, uint8_t{0x1E}}) {
        setup(true, version);
        Lists l({3, 0, 7, 1, 107, 2}, [](int i, uint32_t k) { return (k + static_cast<uint32_t>(i)) % 4; });
        const Saved s = Save(l);
        Check(s.length == FakeLength(l.manager) && s.live && s.unchanged && s.written <= s.length && Load(s.block) && ReadTotal() == 120,
              "crimeblock: a normal block (and the old versions with 6 more bytes per crime): the game's length, writer and reader, unchanged");
    }
    setup(true);
    {
        Lists l({0, 0, 0, 0, 0, 0}, none);
        const Saved s = Save(l);
        Check(s.length == 16 && s.live && s.written == 16 && Load(s.block) && ReadTotal() == 0, "crimeblock: empty lists: 16 bytes, the game's path");
    }
    // 65,535 = 16 + 37 N + 4 W with N = 1767 and W = 35
    {
        Lists l({0, 0, 0, 0, 1767, 0}, [](int, uint32_t k) { return k < 35 ? 1u : 0u; });
        const Saved s = Save(l);
        Check(s.length == 65535 && s.live && s.unchanged && Load(s.block) && ReadTotal() == 1767, "crimeblock: exactly 65,535 bytes by the game's sum: the game's path");
    }
    {
        // 65,536 = 16 + 37 * 1768 + 4 * 26: wraps to 0, the game would save no crimes at all
        Lists l({0, 0, 0, 0, 1768, 0}, [](int, uint32_t k) { return k < 26 ? 1u : 0u; });
        const Saved s = Save(l);
        Check(FakeLength(l.manager) == 0 && s.length == 16 + 33 * 1768 + 4 * 26 && s.written == s.length && s.unchanged && Load(s.block) && ReadTotal() == 1768,
              "crimeblock: one byte over (the game's length wraps to 0): the exact length, all 1,768 crimes saved and read back");
    }
    {
        Lists l({0, 0, 0, 0, 1876, 0}, [](int, uint32_t k) { return k < 308 ? 1u : 0u; });
        const Saved s = Save(l);
        Check(FakeLength(l.manager) == 5124 && s.length == 63156 && s.written == 63156 && s.live && s.unchanged && Load(s.block) && ReadTotal() == 1876,
              "crimeblock: the reporter's case, 1,876 crimes / 308 witnesses (the game's length 5,124): 63,156 bytes, every crime saved and read back");
    }
    {
        // exact length 65,535 (16 + 33 * 1983 + 4 * 20 = 65,535) and one crime more
        Lists l({0, 0, 0, 0, 1983, 0}, [](int, uint32_t k) { return k < 20 ? 1u : 0u; });
        const Saved s = Save(l);
        Check(s.length == 65535 && s.live && s.written == 65535 && Load(s.block) && ReadTotal() == 1983, "crimeblock: exact length 65,535: every crime saved");
        Lists m({0, 0, 0, 0, 1984, 0}, [](int, uint32_t k) { return k < 20 ? 1u : 0u; });
        const Saved t = Save(m);
        Check(t.length <= 65535 && t.written == t.length && !t.live && t.unchanged && Load(t.block) && ReadTotal() == 1983 &&
                  g_readNumbers[4].front() == 1984 && g_readNumbers[4].back() == 2,
              "crimeblock: one crime too many for the exact length: only the oldest one is left out, the live lists unchanged");
    }
    {
        Lists l({40, 3000, 0, 12, 9000, 5}, [](int i, uint32_t k) { return i == 1 ? k % 3 : k % 2; });
        const Saved s = Save(l);
        const bool read = Load(s.block);
        bool prefix = true;
        for (int i : {1, 4})
            for (size_t k = 0; k < g_readNumbers[i].size(); ++k) prefix &= g_readNumbers[i][k] == (i == 1 ? 3000 : 9000) - k;
        Check(s.length <= 65535 && s.length > 65400 && s.written == s.length && !s.live && s.unchanged && read && prefix && g_readCrimes[0] == 40 &&
                  g_readCrimes[3] == 12 && g_readCrimes[5] == 5 && g_readCrimes[1] > 500 && g_readCrimes[4] > 500,
              "crimeblock: 12,057 crimes in five lists: short lists whole, the two long ones keep their newest crimes in their places");
        const Saved again = Save(l);
        Check(again.block == s.block, "crimeblock: saved again: the same block");
    }
    {
        Lists l({0, 0, 0, 0, 2500, 0}, [](int, uint32_t k) { return k == 3 ? 20000u : 0u; });
        const Saved s = Save(l);
        Check(s.length == 16 + 33 * 3 && s.written == s.length && s.unchanged && Load(s.block) && ReadTotal() == 3,
              "crimeblock: one crime larger than the whole block: what is newer than it is saved, nothing overruns");
    }
    {
        // lists that change between the length call and the write (not expected): never more than the length
        Lists l({0, 0, 0, 0, 1900, 0}, none);
        const uint32_t len = CrimeBlockTestLength(l.manager);
        Lists more({0, 0, 0, 0, 1960, 0}, none);
        Node* const keep = reinterpret_cast<Node**>(l.manager + 0x50)[4];
        reinterpret_cast<Node**>(l.manager + 0x50)[4] = more.nodes[4].data();
        std::vector<uint8_t> big(1 << 20);
        Pos() = big.data();
        CrimeBlockTestWrite(l.manager);
        reinterpret_cast<Node**>(l.manager + 0x50)[4] = keep;
        Check(static_cast<size_t>(Pos() - big.data()) <= len, "crimeblock: lists that grew after the length call: no more than that length is written");
        // a length answer of ours is used once
        Pos() = big.data();
        CrimeBlockTestWrite(l.manager);
        Check(g_lastManager == l.manager, "crimeblock: a write without a length call before it: the game's path");
    }
    {
        // a broken list ({0, next}): the game's path, as it is
        Lists l({0, 0, 0, 0, 2000, 0}, none);
        Node broken = {nullptr, l.nodes[4].data()};
        reinterpret_cast<Node**>(l.manager + 0x50)[4] = &broken;
        Check(CrimeBlockTestLength(l.manager) == FakeLength(l.manager), "crimeblock: a list that cannot be followed: the game's length");
        Check(LogContains("not laid out as expected"), "crimeblock: and told in the log");
    }

    // load: damaged blocks
    {
        Lists l({0, 0, 0, 0, 1876, 0}, [](int, uint32_t k) { return k < 308 ? 1u : 0u; });
        std::vector<uint8_t> big(1 << 20);
        Pos() = big.data();
        FakeWrite(l.manager);
        const std::vector<uint8_t> cut(big.begin(), big.begin() + 5124);  // what the game saved
        const bool own = Load(cut);
        Check(!own && g_readCrimes[4] == 138 && g_readNumbers[4].front() == 1876 && g_readNumbers[4].back() == 1739 && g_readCrimes[5] == 0,
              "crimeblock: the reporter's save (5,124 bytes, 1,876 crimes claimed): the 138 whole crimes are read, nothing past the block");
        bool all = true;
        uint8_t out[70000];
        for (uint32_t n = 0; n <= 5124; ++n) {  // every possible cut, in memory of exactly that size
            std::vector<uint8_t> b(big.begin(), big.begin() + n);
            const CrimeBlockParse r = CrimeBlockTestParse(b.data(), n, 0, out);
            const CrimeBlockParse again = CrimeBlockTestParse(out, r.bytes, 0, nullptr);
            all &= !r.fits && again.fits && again.bytes == r.bytes && again.kept[4] == r.kept[4] && r.bytes <= n + 16;
        }
        Check(all, "crimeblock: the block cut at every length from 0 to 5,124: the corrected copy is always whole");
        std::vector<uint8_t> bad(cut);
        bad[4 + 8 + 2 + 37 * 10 + 31] = 0x00;
        bad[4 + 8 + 2 + 37 * 10 + 32] = 0xFF;  // crime 10 claims 65,280 witnesses
        Check(!Load(bad) && g_readCrimes[4] == 10, "crimeblock: a claimed witness count of 65,280: the crimes before it are read");
        std::vector<uint8_t> counts(16, 0xFF);
        Check(!Load(counts) && ReadTotal() == 0, "crimeblock: damaged counts in a short block: no crimes, nothing past the block");
        Check(!Load(std::vector<uint8_t>(3, 1)) && ReadTotal() == 0, "crimeblock: a block of 3 bytes: no crimes");
        Check(Load(std::vector<uint8_t>(16, 0)) && ReadTotal() == 0, "crimeblock: an empty block: the game's path");
        setup(true, 0x40);
        Pos() = big.data();
        FakeWrite(l.manager);
        const std::vector<uint8_t> old(big.begin(), big.begin() + 5124);
        Check(!Load(old) && g_readCrimes[4] == 118 && g_readNumbers[4].back() == 1759, "crimeblock: a cut-off block of an old save version (6 more bytes per crime)");
        setup(true);
    }
    {
        // the real stub and hook, called as the load does: from a made-up caller with the length at its [rsp+60h]
        //   sub rsp,88h; mov [rsp+60h],r8w; call rdx; (+0Fh) add rsp,88h; ret
        const uint8_t code[] = {0x48, 0x81, 0xEC, 0x88, 0, 0, 0, 0x66, 0x44, 0x89, 0x44, 0x24, 0x60, 0xFF, 0xD2, 0x48, 0x81, 0xC4, 0x88, 0, 0, 0, 0xC3};
        uint8_t* const caller = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD old;
        const bool made = caller && (memcpy(caller, code, sizeof code), VirtualProtect(caller, 4096, PAGE_EXECUTE_READ, &old));
        Check(made, "crimeblock: a made-up caller for the load's stub");
        if (made) {
            FlushInstructionCache(GetCurrentProcess(), caller, sizeof code);
            const auto call = reinterpret_cast<void (*)(void* manager, const void* stub, uint32_t len)>(caller);
            const uint8_t* const stub = RipTarget(d.loadCall, 1, 5);
            uint8_t manager[0x80] = {};
            Lists good({3, 0, 7, 1, 107, 2}, [](int, uint32_t k) { return k % 3; });
            std::vector<uint8_t> whole(1 << 20);
            Pos() = whole.data();
            FakeWrite(good.manager);
            const uint32_t goodLen = static_cast<uint32_t>(Pos() - whole.data());
            CrimeBlockCounters a{}, b{};
            CrimeBlockInstalledInfo(nullptr, &a);
            CrimeBlockTestLoadReturn(caller + 0x0F);
            int reads = g_reads;
            Pos() = whole.data();
            call(manager, stub, goodLen);
            CrimeBlockInstalledInfo(nullptr, &b);
            Check(g_reads == reads + 1 && g_lastBlock == whole.data() && ReadTotal() == 120 && b.cutLoads == a.cutLoads,
                  "crimeblock: through the stub, a good block: the game's reader on the game's buffer");
            Pos() = whole.data();
            call(manager, stub, goodLen - 1);
            Check(g_lastBlock != whole.data() && ReadTotal() < 120, "crimeblock: through the stub, one byte less in [rsp+60h]: seen as cut off");
            Lists l({0, 0, 0, 0, 1876, 0}, [](int, uint32_t k) { return k < 308 ? 1u : 0u; });
            Pos() = whole.data();
            FakeWrite(l.manager);
            Pos() = whole.data();
            call(manager, stub, 5124);
            CrimeBlockInstalledInfo(nullptr, &b);
            Check(g_lastBlock != whole.data() && g_readCrimes[4] == 138 && b.cutLoads == a.cutLoads + 2 && Pos() == whole.data(),
                  "crimeblock: through the stub, the reporter's block: the 138 whole crimes, the game's position put back");
            // another caller: the same block and length, but the game's reader as it is
            CrimeBlockTestLoadReturn(d.loadCall + 5);
            reads = g_reads;
            Pos() = whole.data();
            call(manager, stub, 5124);
            CrimeBlockInstalledInfo(nullptr, &a);
            Check(g_reads == reads + 1 && g_lastBlock == whole.data() && g_readCrimes[4] == 1876 && a.cutLoads == b.cutLoads &&
                      LogContains("was called from another place than the game's load"),
                  "crimeblock: called from another place: the game's reader on the game's buffer, told once");
            VirtualFree(caller, 0, MEM_RELEASE);
        }
    }
    CrimeBlockInstalledInfo(nullptr, &c);
    Check(c.cutLoads > c0.cutLoads && c.exactSaves > c0.exactSaves && c.cutSaves > c0.cutSaves &&
              LogContains("[crimeblock] this save's crime list is cut off") && LogContains("oldest crimes left out of the save"),
          "crimeblock: counted and logged");

    // off: the game's functions with the game's answers
    setup(false);
    {
        Lists l({0, 0, 0, 0, 1876, 0}, [](int, uint32_t k) { return k < 308 ? 1u : 0u; });
        const Saved s = Save(l);
        Check(s.length == 5124 && s.live && s.written == 63156, "crimeblock: off: the game's wrapped length and its full write");
        const int reads = g_reads;
        std::vector<uint8_t> whole(1 << 20);
        Pos() = whole.data();
        FakeWrite(l.manager);
        Pos() = whole.data();
        uint8_t manager[0x80] = {};
        CrimeBlockTestRead(manager, 5124);
        Check(g_reads == reads + 1 && g_lastBlock == whole.data() && g_readCrimes[4] == 1876, "crimeblock: off: the game's reader on the game's buffer");
    }
    {
        // switched off between the length call and the write: the block still fits its length
        setup(true);
        Lists l({0, 0, 0, 0, 4000, 0}, none);
        const uint32_t len = CrimeBlockTestLength(l.manager);
        SetCrimeBlockOverflowFix(false);
        std::vector<uint8_t> big(1 << 20);
        Pos() = big.data();
        CrimeBlockTestWrite(l.manager);
        Check(static_cast<size_t>(Pos() - big.data()) == len, "crimeblock: switched off between the length and the write: the write still fits the length");
        setup(false);
    }
}

}  // namespace crimeblock
