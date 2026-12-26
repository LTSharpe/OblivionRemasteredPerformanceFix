// OldRowsSlim self-test (worker conts 2026-12-25), included by selftest.cpp after selftest_menufile.h (its fake loader and fake
// operator new, its hook). The text comes from the installed game's container_menu.xml, run through the loader's OWN strip code
// (its bytes copied out of the mapped exe, the in-memory text branch, both allocations sent to the fake operator new): so a wrong
// length or hash in old_rows_slim.cpp fails here, not in the game. Then through the hook: the game's file gives exactly the
// expected cut (made a second way, in the unstripped file); the head's length is the text's, with a NUL there; one changed
// character anywhere, a longer, a shorter text, another file name and an in-memory text stay whole; key 0 changes nothing; with
// MenuFileCache every read is cut and the kept text stays whole. A made-up text tests the same rules without the game's file.
#pragma once

#include <string>
#include <vector>

namespace ors {
const char* const kPath = "Data\\Menus\\container_menu.xml";
using Hook = void* (*)(const char* path, const char* text);

std::string ReadAll(const std::wstring& path)
{
    std::string s;
    if (FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO)) {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
        fclose(f);
    }
    return s;
}

// The loader's machine code in memory of our own; only its in-memory text branch can run (no file, no free).
void* CopyLoader(const uint8_t* loader)
{
    constexpr size_t kSize = 0x2B1, kAlloc1 = 0xAB, kAlloc2 = 0x287, kThunk = 0x400;  // calls of operator new (menu_file_cache.cpp)
    if (loader[kAlloc1] != 0xE8 || loader[kAlloc2] != 0xE8 || loader[kSize - 1] != 0xC3) return nullptr;
    auto* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!mem) return nullptr;
    memcpy(mem, loader, kSize);
    for (const size_t at : {kAlloc1, kAlloc2}) {
        const int32_t rel = static_cast<int32_t>(kThunk - (at + 5));
        memcpy(mem + at + 1, &rel, 4);
    }
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const target = reinterpret_cast<void*>(&mfc::FakeNew);
    memcpy(mem + kThunk, jmp, 6);
    memcpy(mem + kThunk + 6, &target, 8);
    FlushInstructionCache(GetCurrentProcess(), mem, 0x1000);
    return mem;
}

// One read through the hook: the parser's view (head's length, text), checked for the NUL; the block is freed.
std::string Read(Hook hook, const char* path, const char* text = nullptr, bool* ok = nullptr, bool* loadersBlock = nullptr)
{
    void* const r = hook(path, text);
    if (!r) return "(nothing)";
    const auto* const b = static_cast<const mfc::Buf*>(r);
    std::string s(b->data, b->len);
    if (ok) *ok = b->data[b->len] == 0 && strlen(b->data) == b->len;
    if (loadersBlock) *loadersBlock = r == mfc::g_lastLoaded;
    mfc::Release(r);
    return s;
}

// Every opened tag is closed, in order.
bool Balanced(const std::string& t)
{
    std::vector<std::string> open;
    for (size_t i = t.find('<'); i != t.npos; i = t.find('<', i + 1)) {
        const size_t e = t.find('>', i);
        if (e == t.npos) return false;
        if (t[i + 1] == '/') {
            if (open.empty() || open.back() != t.substr(i + 2, e - i - 2)) return false;
            open.pop_back();
        } else if (t[e - 1] != '/') {
            const size_t w = t.find_first_of(" >", i);
            open.push_back(t.substr(i + 1, w - i - 1));
        }
    }
    return open.empty();
}

// The rules, on one text that is known and its expected cut.
void Rules(Hook hook, const std::string& whole, const std::string& cut, const char* what)
{
    char msg[256];
    const auto Say = [&](bool ok, const char* rule) {
        snprintf(msg, sizeof msg, "OldRowsSlim, %s: %s", what, rule);
        Check(ok, msg);
    };
    mfc::g_text = whole;
    SetMenuFileCache(0);
    SetOldRowsSlim(0);
    bool nul = false, own = false;
    uint64_t c0 = 0, o0 = 0, c1 = 0, o1 = 0;
    OldRowsSlimTestStats(&c0, &o0);
    Say(Read(hook, kPath, nullptr, &nul, &own) == whole && nul && own, "key 0 hands on the loader's own block, unchanged");
    OldRowsSlimTestStats(&c1, &o1);
    Say(c1 == c0 && o1 == o0, "key 0 does not even look at the text");

    SetOldRowsSlim(1);
    Say(Read(hook, kPath, nullptr, &nul, &own) == cut, "key 1 gives exactly the expected cut");
    Say(nul && own, "the head's length is the cut text's, NUL at its end, still the loader's own block");
    Say(Read(hook, "C:/Game/ObvData/Data/menus/Container_Menu.XML") == cut, "a longer path, other case and slashes");
    Say(Read(hook, "Data\\Menus\\inventory_menu.xml") == whole && Read(hook, "Data\\Menus\\xcontainer_menu.xml") == whole, "the same text under another name stays whole");
    Say(Read(hook, kPath, whole.c_str()) == whole, "an in-memory text stays whole");
    OldRowsSlimTestStats(&c0, &o0);
    size_t tried = 0, bad = 0;
    const size_t step = whole.size() / 400 + 1;
    for (size_t i = 0; i < whole.size(); i += step, ++tried) {
        mfc::g_text = whole;
        mfc::g_text[i] = static_cast<char>(mfc::g_text[i] ^ 1);
        const std::string changed = mfc::g_text;
        if (Read(hook, kPath) != changed) ++bad;
    }
    OldRowsSlimTestStats(&c1, &o1);
    Say(tried > 100 && bad == 0 && c1 == c0 && o1 == o0 + tried, "one changed character (hundreds of places, one at a time): the file stays whole");
    mfc::g_text = whole + " ";
    const bool longer = Read(hook, kPath) == whole + " ";
    mfc::g_text = whole.substr(0, whole.size() - 1);
    Say(longer && Read(hook, kPath) == whole.substr(0, whole.size() - 1), "one character more or less: the file stays whole");
    mfc::g_text = cut;
    Say(Read(hook, kPath) == cut, "an already cut text is not cut again");
    mfc::g_text = whole;
    mfc::g_fail = true;
    Say(hook(kPath, nullptr) == nullptr, "a failed read stays a failed read");
    mfc::g_fail = false;

    // with MenuFileCache: a path of its own per text (the cache keeps by path)
    const std::string kept = std::string("Data\\Menus\\") + what + "\\container_menu.xml";
    SetMenuFileCache(1);
    mfc::g_calls = 0;
    const bool a = Read(hook, kept.c_str()) == cut, b = Read(hook, kept.c_str()) == cut, c = Read(hook, kept.c_str(), nullptr, &nul) == cut;
    Say(a && b && c && nul && mfc::g_calls == 2, "with MenuFileCache the two reads before it keeps the text and the copy after are all cut");
    SetOldRowsSlim(0);
    Say(Read(hook, kept.c_str()) == whole && mfc::g_calls == 2, "the kept text is whole: live 0 gives the game's text from memory");
    SetOldRowsSlim(1);
    Say(Read(hook, kept.c_str()) == cut && mfc::g_calls == 2, "live 1 cuts again");
    SetOldRowsSlim(0);
    SetMenuFileCache(0);
}
}  // namespace ors

static void OldRowsSlimRun(const GameModule& game, const wchar_t* exe)
{
    {   // the key: its default when missing, read when set, the public build knows no 2
        const wchar_t* const ini = L".\\oldrows_t.ini";  // without a folder Windows looks in its own
        const auto Put = [&](const char* t) {
            if (FILE* f = _wfsopen(ini, L"wb", _SH_DENYNO)) { fputs(t, f); fclose(f); }
        };
        Put("[Fixes]\r\nOldRowsSlim=1\r\n");
        const int one = LoadConfig(ini).oldRowsSlim;
        Put("[Fixes]\r\nOldRowsSlim=2\r\n");
        const int two = LoadConfig(ini).oldRowsSlim;
        Put("[Fixes]\r\nOldRowsSlim=0\r\n");
        const int none = LoadConfig(ini).oldRowsSlim;
        Put("[Fixes]\r\n");
        const int want = 1;
        Check(LoadConfig(ini).oldRowsSlim == Config().oldRowsSlim && none == 0 && one == 1 && two == want, "OldRowsSlim: the default when missing, read when set");
        DeleteFileW(ini);
    }
    if (!mfc::g_loader) { Check(false, "OldRowsSlim: the menu file loader was found (MenuFileRun)"); return; }
    const auto hook = reinterpret_cast<ors::Hook>(MenuFileTestHook());
    const std::string keep = mfc::g_text;

    // a made-up menu: the same rules without the game's file
    {
        const std::string head = "<menu name=\"m\"><rect name=\"list\"><template name=\"cont_item_template\"><rect name=\"cont_item\"><user1>Item</user1><xlist>&xitem;</xlist>";
        const std::string inner = "<image name=\"cont_equiped_marker\"><x>7</x></image><text name=\"cont_item_name\"><string><copy src=\"parent()\" trait=\"user1\"/></string></text>";
        const std::string tail = "</rect></template></rect><image name=\"after\"><x>1</x></image>" + std::string(600, 'y') + "</menu>";
        const std::string whole = head + inner + tail, cut = head + tail;
        const uint64_t h = OldRowsSlimTestHash(whole.data(), whole.size()), ch = OldRowsSlimTestHash(cut.data(), cut.size());
        const uint32_t n = static_cast<uint32_t>(whole.size()), cn = static_cast<uint32_t>(cut.size());
        OldRowsSlimTestKnown(n, h, cn, ch);
        ors::Rules(hook, whole, cut, "made-up text");
        SetOldRowsSlim(1);
        mfc::g_text = whole;
        OldRowsSlimTestKnown(n, h, cn, ch + 1);
        const bool hashWrong = ors::Read(hook, ors::kPath) == whole;
        OldRowsSlimTestKnown(n, h, cn + 1, ch);
        const bool lenWrong = ors::Read(hook, ors::kPath) == whole;
        Check(hashWrong && lenWrong, "OldRowsSlim: a cut that would not come out as expected is not made");
        const std::string twice = head + inner + "</rect></template><template name=\"cont_item_template\">" + tail;
        OldRowsSlimTestKnown(static_cast<uint32_t>(twice.size()), OldRowsSlimTestHash(twice.data(), twice.size()), cn, ch);
        mfc::g_text = twice;
        Check(ors::Read(hook, ors::kPath) == twice, "OldRowsSlim: a text with the row's template twice stays whole");
        OldRowsSlimTestKnown(0, 0, 0, 0);
        SetOldRowsSlim(0);
    }

    // the installed game's own file: <project>\Binaries\Win64\x.exe -> <project>\Content\Dev\ObvData\Data\Menus
    std::wstring dir = exe;
    for (int i = 0; i < 3; ++i) dir.resize(dir.find_last_of(L"\\/") == dir.npos ? 0 : dir.find_last_of(L"\\/"));
    const std::string raw = dir.empty() ? std::string() : ors::ReadAll(dir + L"\\Content\\Dev\\ObvData\\Data\\Menus\\container_menu.xml");
    void* const strip = raw.empty() ? nullptr : ors::CopyLoader(mfc::g_loader);
    if (raw.empty()) printf("  (OldRowsSlim: no container_menu.xml next to this exe, the game's own file not tested)\n");
    else if (game.timeDateStamp != 0xF19077A4u) printf("  (OldRowsSlim: another game build, its container_menu.xml not tested)\n");
    else if (!strip) Check(false, "OldRowsSlim: the loader's strip code could be copied");
    else {
        const auto Strip = [&](const std::string& t) {
            void* const r = reinterpret_cast<ors::Hook>(strip)("", t.c_str());
            const auto* const b = static_cast<const mfc::Buf*>(r);
            const std::string s(b->data, b->len);
            mfc::Release(r);
            return s;
        };
        uint32_t len = 0, cutLen = 0;
        uint64_t hash = 0, cutHash = 0;
        OldRowsSlimTestGame(&len, &hash, &cutLen, &cutHash);
        const std::string whole = Strip(raw);
        Check(whole.size() == len && OldRowsSlimTestHash(whole.data(), whole.size()) == hash,
              "OldRowsSlim: the installed container_menu.xml through the loader's own code is the text it knows (fails also when a mod changed that file)");
        // the expected cut, made in the unstripped file: from the first inner tile to the outer tile's end tag
        const size_t t = raw.find("<template name=\"cont_item_template\">"), b = raw.find("<image name=\"cont_equiped_marker\">", t);
        const size_t e = raw.rfind("</rect>", raw.find("</template>", t));
        const bool found = t != raw.npos && b != raw.npos && e != raw.npos && t < b && b < e;
        Check(found, "OldRowsSlim: the row's template and its inner tiles are in the installed file");
        if (found && whole.size() == len) {
            const std::string cut = Strip(raw.substr(0, b) + raw.substr(e));
            Check(cut.size() == cutLen && OldRowsSlimTestHash(cut.data(), cut.size()) == cutHash, "OldRowsSlim: the cut made in the file on disk is the cut it knows");
            const char* const inner[10] = {"cont_equiped_marker", "cont_item_icon", "cont_item_over_icon", "cont_item_count", "cont_item_status",
                                           "cont_item_name", "cont_item_cost", "cont_item_weight", "cont_item_damage", "cont_item_health"};
            int before = 0, after = 0;
            for (const char* const name : inner) {
                before += whole.find(std::string("name=\"") + name + "\"") != whole.npos;
                after += cut.find(name) != cut.npos;  // no tile of that name and nothing that asks for one
            }
            Check(before == 10 && after == 0, "OldRowsSlim: the ten inner tiles are gone and nothing left in the file names one");
            const size_t outer = whole.find("<template name=\"cont_item_template\">"), firstInner = whole.find("<image name=\"cont_equiped_marker\">");
            Check(cut.compare(0, firstInner, whole, 0, firstInner) == 0 && cut.compare(firstInner, cut.npos, whole, firstInner + (len - cutLen)) == 0 && outer < firstInner,
                  "OldRowsSlim: everything before and after them is byte for byte the game's, the row's own tile included");
            Check(ors::Balanced(whole) && ors::Balanced(cut), "OldRowsSlim: every tag is closed, before and after");
            ors::Rules(hook, whole, cut, "the game's file");
        }
        VirtualFree(strip, 0, MEM_RELEASE);
    }
    mfc::g_text = keep;
    Check(mfc::g_newed.empty(), "OldRowsSlim: every block handed out was freed by its user (no leak in the test)");
    SetOldRowsSlim(0);
    SetMenuFileCache(0);
}
