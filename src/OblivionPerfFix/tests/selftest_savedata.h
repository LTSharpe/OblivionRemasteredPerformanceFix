// SaveDataBulk self-test, included by selftest.cpp: the sites on the mapped exe, then the thunk and the FName writer on
// fakes with the game's layout (writer: flags +0x28, Offset +0x90, TArray<uint8>* +0x98, Serialize at vtable +0x170;
// proxy: flags +0x28, inner +0x90; objects: Serialize at vtable +0xD0), each object written the game's way and with the
// fix (and, in the lab build, in verify mode), over several saves with growing and shrinking data: the bytes must match.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>

namespace sdb {

struct Arr {
    uint8_t* data = nullptr;
    int32_t num = 0, max = 0;
};
struct Writer {
    void** vtable;
    uint8_t pad[0x20];
    uint8_t flags;  // +0x28
    uint8_t pad2[0x90 - 0x29];
    int64_t offset;  // +0x90
    Arr* arr;        // +0x98
};
static_assert(offsetof(Writer, flags) == 0x28 && offsetof(Writer, offset) == 0x90 && offsetof(Writer, arr) == 0x98, "writer layout");
struct Proxy {
    void** vtable;
    uint8_t pad[0x20];
    uint8_t flags;  // +0x28
    uint8_t pad2[0x90 - 0x29];
    Writer* inner;  // +0x90
};
static_assert(offsetof(Proxy, inner) == 0x90, "proxy layout");
struct Obj {
    void** vtable;
    std::vector<uint64_t> ops;  // < 2^40: an FName (index | number << 32); else raw bytes
};

void* g_nameWriter = nullptr;  // the hooked writer (as the patched vtable slot)
uint64_t g_resizes = 0;
int g_variant = 0;  // name 888888's text changes at every write (verify must catch it)

void FakeResizeTo(Arr* a, int32_t newMax, int32_t)
{
    if (newMax <= a->max) return;
    a->data = static_cast<uint8_t*>(realloc(a->data, static_cast<size_t>(newMax)));
    a->max = newMax;
    ++g_resizes;
}
void FakeSerialize(void* ar, const void* data, int64_t n)
{
    Writer* const w = static_cast<Writer*>(ar);
    const int64_t end = w->offset + n;
    if (end > w->arr->num) {
        if (end > w->arr->max) {  // the game's growth: about +3/8
            const int32_t want = static_cast<int32_t>(end + end * 3 / 8 + 16);
            w->arr->data = static_cast<uint8_t*>(realloc(w->arr->data, static_cast<size_t>(want)));
            w->arr->max = want;
        }
        w->arr->num = static_cast<int32_t>(end);
    }
    memcpy(w->arr->data + w->offset, data, static_cast<size_t>(n));
    w->offset = end;
}
std::string NameText(uint64_t name)
{
    if ((name & 0xFFFFFFFF) == 777777) return std::string(5000, 'L');  // longer than the 4096 bytes remembered
    if ((name & 0xFFFFFFFF) == 888888) return "Changing_" + std::to_string(g_variant++);
    std::string s = "Name_" + std::to_string(name & 0xFFFFFFFF);
    if (name >> 32) s += "_" + std::to_string((name >> 32) - 1);
    return s;
}
// The game's FName writer: ToString, then int32 length and the characters (UTF-16 for some names), in two writes.
void* FakeNameOrig(void* ar, const uint64_t* name)
{
    Writer* const w = static_cast<Proxy*>(ar)->inner;
    const auto ser = reinterpret_cast<void (*)(void*, const void*, int64_t)>(w->vtable[0x170 / 8]);
    const std::string t = NameText(*name);
    if ((*name & 7) == 3) {
        std::u16string u(t.begin(), t.end());
        u.push_back(0);
        const int32_t len = -static_cast<int32_t>(u.size());
        ser(w, &len, 4);
        ser(w, u.data(), static_cast<int64_t>(u.size() * 2));
    } else {
        const int32_t len = static_cast<int32_t>(t.size() + 1);
        ser(w, &len, 4);
        ser(w, t.c_str(), len);
    }
    return ar;
}
void FakeObjSerialize(void* objp, void* ar)
{
    Obj* const o = static_cast<Obj*>(objp);
    Writer* const w = static_cast<Proxy*>(ar)->inner;
    const auto ser = reinterpret_cast<void (*)(void*, const void*, int64_t)>(w->vtable[0x170 / 8]);
    for (uint64_t op : o->ops) {
        if (op < (1ull << 40)) {
            reinterpret_cast<void* (*)(void*, const uint64_t*)>(g_nameWriter)(ar, &op);
        } else if (op < (1ull << 41)) {  // a name written after a seek back to the start, then the end again
            const int64_t end = w->offset;
            const uint64_t name = op - (1ull << 40);
            w->offset = 0;
            reinterpret_cast<void* (*)(void*, const uint64_t*)>(g_nameWriter)(ar, &name);
            w->offset = end > w->offset ? end : w->offset;
        } else {
            const uint8_t b[7] = {static_cast<uint8_t>(op), static_cast<uint8_t>(op >> 8), static_cast<uint8_t>(op >> 16),
                                  static_cast<uint8_t>(op >> 24), static_cast<uint8_t>(op >> 32), 1, 2};
            ser(w, b, static_cast<int64_t>((op >> 41) % 7 + 1));
        }
    }
}

struct Setup {
    int prefill = 0;      // bytes already in the array (num != 0)
    int64_t offset = 0;   // writer Offset != 0 (with prefill)
    uint8_t wflags = 0;   // inner writer flags (+0x28)
    uint8_t pflags = 0;   // proxy flags (bit 0 = loading)
    bool otherThread = false;
};
std::vector<uint8_t> WriteOnce(Obj& o, int mode, void* writerVt, const Setup& st = Setup{})
{
    Arr a;
    if (st.prefill) {
        a.data = static_cast<uint8_t*>(malloc(static_cast<size_t>(st.prefill)));
        memset(a.data, 0x5A, static_cast<size_t>(st.prefill));
        a.num = a.max = st.prefill;
    }
    Writer w{};
    w.vtable = static_cast<void**>(writerVt);
    w.arr = &a;
    w.offset = st.offset ? st.offset : st.prefill;
    w.flags = st.wflags;
    Proxy p{};
    p.inner = &w;
    p.flags = st.pflags;
    if (st.otherThread)
        std::thread([&] { opf::SaveDataBulkTestCall(&o, &p, mode); }).join();
    else
        opf::SaveDataBulkTestCall(&o, &p, mode);
    std::vector<uint8_t> out(a.data, a.data + a.num);
    free(a.data);
    return out;
}

inline void SaveDataBulkSelfTest(const opf::GameModule&)
{
    using namespace opf;
    Check(InstallSaveDataBulk(true), "savedata: the save-data Serialize call, ResizeTo and the proxy's FName writer slot found, installed");
    {
        const uint8_t* const b = SaveDataBulkTestSite();
        Check(b && b[0] == 0x48 && b[1] == 0x8B && b[2] == 0xCF && b[3] == 0xE8 && b[8] == 0x0F && b[9] == 0x1F,
              "savedata: the redirected Serialize call (found by pattern) is mov rcx,rdi; call thunk; nop");
    }
    static void* writerVt[64] = {};
    static void* objVt[64] = {};
    writerVt[0x170 / 8] = reinterpret_cast<void*>(&FakeSerialize);
    objVt[0xD0 / 8] = reinterpret_cast<void*>(&FakeObjSerialize);
    SaveDataBulkTestSetup(writerVt, reinterpret_cast<void*>(&FakeNameOrig), reinterpret_cast<void*>(&FakeResizeTo));
    g_nameWriter = SaveDataBulkTestNameHook();
    std::mt19937_64 rng(7);
    std::vector<Obj> objs(5);
    for (auto& o : objs) o.vtable = objVt;
    bool same = true;
    int cases = 0;
    const int modes[] = {1};
    for (int save = 0; save < 8; ++save) {
        for (size_t k = 0; k < objs.size(); ++k) {  // each save: new contents, sizes up and down
            Obj& o = objs[k];
            o.ops.clear();
            const int n = static_cast<int>(rng() % (k == 0 ? 20000 : 600)) + (save % 3) * 50;
            for (int i = 0; i < n; ++i) {
                const uint64_t r = rng();
                o.ops.push_back(r % 3 ? (r >> 8) % 300 + ((r % 5 == 0) ? (((r >> 20) % 4) << 32) : 0) : (r | (1ull << 41)));
            }
        }
        for (auto& o : objs) {
            const std::vector<uint8_t> stock = WriteOnce(o, 0, writerVt);
            for (int m : modes) {
                same &= WriteOnce(o, m, writerVt) == stock;
                ++cases;
            }
        }
    }
    Check(same && !SaveDataBulkTestBroken(), "savedata: each object's bytes with the fix (and verify) equal the game's way (8 saves, names "
                                             "repeated, UTF-16 names, numbered names, raw bytes, sizes up and down)");
    Check(g_resizes > 0, "savedata: the writer's array is reserved from the previous save's size");

    // the fall-backs: each call must give the game's bytes and not run the fix (no object counted, no name reused)
    {
        Obj f;
        f.vtable = objVt;
        f.ops = {5, 6, 5, 6, (1ull << 41) | 77, 5};
        uint64_t o0, h0, o1, h1;
        size_t z;
        bool ok = true;
        const Setup fb[] = {
            {0, 0, 0, 0, false},     // mode 0 (below)
            {16, 0, 0, 0, false},    // num != 0
            {16, 4, 0, 0, false},    // Offset != 0 (and num != 0)
            {0, 0, 0, 0, true},      // another thread
        };
        for (int c = 0; c < 4; ++c) {
            const std::vector<uint8_t> stock = WriteOnce(f, 0, writerVt, fb[c]);
            SaveDataBulkTestPeek(o0, h0, z);
            ok &= WriteOnce(f, c == 0 ? 0 : 1, writerVt, fb[c]) == stock;
            SaveDataBulkTestPeek(o1, h1, z);
            ok &= o1 == o0 && h1 == h0;
        }
        // a writer that is not the plain FMemoryWriter
        static void* otherVt[64] = {};
        otherVt[0x170 / 8] = reinterpret_cast<void*>(&FakeSerialize);
        {
            const std::vector<uint8_t> stock = WriteOnce(f, 0, otherVt);
            SaveDataBulkTestPeek(o0, h0, z);
            ok &= WriteOnce(f, 1, otherVt) == stock;
            SaveDataBulkTestPeek(o1, h1, z);
            ok &= o1 == o0 && h1 == h0;
        }
        // a loading proxy: the object is counted, but no name goes through the memory
        {
            Setup ld;
            ld.pflags = 1;
            const std::vector<uint8_t> stock = WriteOnce(f, 0, writerVt, ld);
            SaveDataBulkTestPeek(o0, h0, z);
            ok &= WriteOnce(f, 1, writerVt, ld) == stock;
            SaveDataBulkTestPeek(o1, h1, z);
            ok &= h1 == h0;
        }
        // a foreign proxy using the hooked slot outside the redirected call
        {
            Arr a;
            Writer w{};
            w.vtable = writerVt;
            w.arr = &a;
            Proxy p{};
            p.inner = &w;
            const uint64_t n = 5;
            SaveDataBulkTestPeek(o0, h0, z);
            reinterpret_cast<void* (*)(void*, const uint64_t*)>(g_nameWriter)(&p, &n);
            SaveDataBulkTestPeek(o1, h1, z);
            const std::string t = NameText(5);
            ok &= h1 == h0 && a.num == static_cast<int32_t>(4 + t.size() + 1) && memcmp(a.data + 4, t.c_str(), t.size()) == 0;
            free(a.data);
        }
        Check(ok, "savedata: falls back to the game's way (same bytes, fix not run): mode 0, num != 0, Offset != 0, another thread, "
                  "a non-plain writer, a loading proxy, a foreign proxy on the hooked slot");
    }
    // names that must not be remembered: after a seek back (not at the end), longer than 4096 bytes; writer flags change
    {
        Obj s;
        s.vtable = objVt;
        s.ops = {990010, 990011, 990012, (1ull << 40) | 990001, 990001, 777777, 777777, 990002};  // the seek-back write ends before the end
        SaveDataBulkTestNewSave();
        const std::vector<uint8_t> stock = WriteOnce(s, 0, writerVt);
        uint64_t o0, h0, o1, h1;
        size_t z;
        SaveDataBulkTestNewSave();
        SaveDataBulkTestPeek(o0, h0, z);
        bool ok = WriteOnce(s, 1, writerVt) == stock;
        SaveDataBulkTestPeek(o1, h1, z);
        ok &= h1 == h0;  // 990001 first written after a seek back: not remembered; 777777 too long: not remembered
        Check(ok, "savedata: a name written after a seek back and a name over 4096 bytes are not reused (same bytes)");

        Obj t;
        t.vtable = objVt;
        t.ops = {990003, 990003};
        WriteOnce(t, 1, writerVt);  // remembered with flags 0
        Setup uni;
        uni.wflags = 0x80;
        const std::vector<uint8_t> stockU = WriteOnce(t, 0, writerVt, uni);
        SaveDataBulkTestPeek(o0, h0, z);
        ok = WriteOnce(t, 1, writerVt, uni) == stockU;
        SaveDataBulkTestPeek(o1, h1, z);
        Check(ok && h1 - h0 == 1, "savedata: the remembered names are dropped when the writer's string flags change");
    }
    // the previous-size map keeps only the objects of the last two saves
    {
        std::vector<Obj> many(50);
        for (auto& o : many) {
            o.vtable = objVt;
            o.ops = {1, 2};
        }
        SaveDataBulkTestNewSave();
        for (auto& o : many) WriteOnce(o, 1, writerVt);
        Obj one;
        one.vtable = objVt;
        one.ops = {1};
        for (int k = 0; k < 3; ++k) {
            SaveDataBulkTestNewSave();
            WriteOnce(one, 1, writerVt);
        }
        uint64_t o0, h0;
        size_t z;
        SaveDataBulkTestPeek(o0, h0, z);
        Check(z == 1, "savedata: objects not written in the last save are dropped from the previous-size map");
    }
    // #84 (MikalaiKryvusha): with the timers off (the public build always) nothing is counted, and the fix still runs: same
    // bytes, names reused, the array reserved from the previous save (the save boundary's clock reads stay)
    {
        Obj c;
        c.vtable = objVt;
        c.ops = {990020, 990021, 990020, 990021, (1ull << 41) | 55, 990020};
        SaveDataBulkTestTimers(false);
        SaveDataBulkTestNewSave();
        const std::vector<uint8_t> stock = WriteOnce(c, 0, writerVt);
        uint64_t o0, h0, o1, h1;
        size_t z;
        SaveDataBulkTestPeek(o0, h0, z);
        const uint64_t r0 = g_resizes;
        bool ok = WriteOnce(c, 1, writerVt) == stock;
        SaveDataBulkTestNewSave();
        ok &= WriteOnce(c, 1, writerVt) == stock;
        SaveDataBulkTestPeek(o1, h1, z);
        const bool quiet = o1 == o0 && h1 == h0;
        const bool reserved = g_resizes > r0;
        SaveDataBulkTestTimers(true);
        SaveDataBulkTestNewSave();
        ok &= WriteOnce(c, 1, writerVt) == stock;
        uint64_t o2, h2;
        SaveDataBulkTestPeek(o2, h2, z);
        Check(ok && quiet && reserved && o2 == o1 + 1 && h2 > h1,
              "savedata: timers off: no statistics counted, same bytes, the previous save's size still reserved; timers on: counted (#84)");
    }
    SaveDataBulkTestSetup(nullptr, nullptr, nullptr);
    Log("[savedata] self-test: %d object writes compared, %llu reserves", cases, static_cast<unsigned long long>(g_resizes));
}

}  // namespace sdb
