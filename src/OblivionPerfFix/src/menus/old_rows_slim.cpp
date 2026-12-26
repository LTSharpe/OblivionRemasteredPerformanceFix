// OldRowsSlim (worker conts 2026-12-25; S-051 container opens):
// the old engine's container menu makes one part per row of its item list instead of eleven.
//
// Every container, corpse and merchant-container open builds the menu of the old engine from Data\Menus\container_menu.xml
// (Tile::ReadFile exe+0x66F4CA0 > file get exe+0x66F8F80 > loader exe+0x66F8950), then one copy of the template
// "cont_item_template" per item of the container and of the player's bag (exe+0x675C060 > row maker exe+0x675A2F0 >
// exe+0x66F9590). The template is one tile (rect "cont_item") with ten child tiles: four pictures and six texts. Nobody sees
// them: the player looks at the new menu, which gets its own records (made from the items, not from tiles). Making them, and
// the layout walk over all tiles after the list (exe+0x66F9060), is most of the old engine's share of an open, and the game
// thread waits for it.
//
// Here the parser gets the same text without those ten child tiles. The outer tile is untouched, byte for byte.
// Why the result is the same: the ten tiles read only the row, themselves and each other; nothing in the menu file reads them
// (the outer tile's values use only itself, the scroll bar and constants), and the exe does not hold any of their names. The
// list build, its passes, the click and the gamepad's search ask only for the row's own values, by the row's pointer. In a
// game test (the shorter text as a file beside the original, hidden run conttrial) both lists were byte for byte the same in
// five states: open, bag side, one thing taken, put back, all taken.
//
// Which text: only the game's own one, known by the length and the 64-bit FNV-1a hash of what the loader hands out (comments
// and blanks already stripped, so not the file's MD5). FNV-1a's step can be undone, so one changed character in a text of the
// same length always gives another hash. The result's length and hash are known too and checked before anything is written.
// Any other text (a UI mod's file, another game version, a read cut short) is left as it is, with one log line.
// Where: in MenuFileCache's stub at the loader's one call (menu_file_cache.cpp), after the cache has kept or copied the
// game's text: the cache always holds the whole text, and the reads before it keeps one are cut as well. The cut is made in
// place in the block the parser will free (the text only gets shorter; block and head are the game's own allocations). The
// parser and the include step read the head's length (exe+0x66F4165) and the text pointer, nothing else.
//
// Ini [Fixes] OldRowsSlim: 0 = off, 1 = on. Live: the next open reads the menu file again. It needs the stub, which is put in
// at start-up when MenuFileCache or OldRowsSlim is on. Lab 2 = compare: every other open is cut, and the first list of an
// open is compared, row by row and value by value, with the last list of the other kind of the same container.
#include "common.h"

#include <atomic>
#include <cstring>
#include <string_view>

namespace opf {
namespace {

struct KnownText {
    uint32_t len;       // what the loader hands out for the game's own file
    uint64_t hash;      // FNV-1a 64
    uint32_t cutLen;    // the same without the ten child tiles
    uint64_t cutHash;
};
// build 19115871; file MD5 2D1B2DEC..., 78,863 bytes on disk. Lengths and hashes: the loader's own strip code run on the file.
constexpr KnownText kKnown[] = {{50228, 0xCD22E02397E181A9ull, 45968, 0x861A57BAFA11B5E3ull}};

constexpr std::string_view kTemplate = "<template name=\"cont_item_template\">";
constexpr std::string_view kFirstInner = "<image name=\"cont_equiped_marker\">";  // the first of the ten child tiles
constexpr std::string_view kTemplateEnd = "</rect></template>";                    // the outer tile's end, after the last one

constexpr uint64_t kFnvStart = 0xCBF29CE484222325ull, kFnvPrime = 0x100000001B3ull;

std::atomic<int> g_mode{0};
std::atomic<uint64_t> g_cut{0}, g_other{0};
std::atomic<uint64_t> g_otherHash{0};  // the last unknown text that was logged
std::atomic<int> g_otherLogged{0};
std::atomic<bool> g_cutLogged{false}, g_oddLogged{false};
KnownText g_testKnown{};  // self-test only: a made-up text to recognise as well (len 0 = none)

uint64_t Fnv(std::string_view t, uint64_t h = kFnvStart)
{
    for (const char c : t) h = (h ^ static_cast<uint8_t>(c)) * kFnvPrime;
    return h;
}

// The last part of the path is container_menu.xml (any case, either slash).
bool IsContainerMenu(const char* path)
{
    const char* name = path;
    for (const char* p = path; *p; ++p)
        if (*p == 0x5C || *p == '/') name = p + 1;
    return _stricmp(name, "container_menu.xml") == 0;
}

const KnownText* Recognise(std::string_view t, uint64_t* hash)
{
    *hash = Fnv(t);
    for (const KnownText& k : kKnown)
        if (k.len == t.size() && k.hash == *hash) return &k;
    if (g_testKnown.len && g_testKnown.len == t.size() && g_testKnown.hash == *hash) return &g_testKnown;
    return nullptr;
}

// The ten child tiles: [*at, *at + *n), from the first one to the outer tile's end. The template must be there exactly once.
bool FindInner(std::string_view t, size_t* at, size_t* n)
{
    const size_t a = t.find(kTemplate);
    if (a == t.npos || t.find(kTemplate, a + 1) != t.npos) return false;
    const size_t b = t.find(kFirstInner, a);
    if (b == t.npos) return false;
    const size_t e = t.find(kTemplateEnd, b);
    if (e == t.npos) return false;
    *at = b;
    *n = e - b;
    return true;
}


}  // namespace

// The text the menu file's loader handed out for `path` (menu_file_cache.cpp's stub, on the thread that parses it).
void OldRowsSlimText(const char* path, char* data, uint32_t* len)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0 || !path || !data || !len || *len == 0 || !IsContainerMenu(path)) return;
    const std::string_view text(data, *len);
    uint64_t hash = 0;
    const KnownText* const k = Recognise(text, &hash);
    if (!k) {
        g_other.fetch_add(1, std::memory_order_relaxed);
        if (g_otherHash.exchange(hash, std::memory_order_relaxed) != hash && g_otherLogged.fetch_add(1, std::memory_order_relaxed) < 4)
            Log("[oldrows] OldRowsSlim: container_menu.xml is not the game's own file as I know it (%u characters, %016llX; a UI mod's "
                "file or another game version): left as it is",
                *len, static_cast<unsigned long long>(hash));
        return;
    }
    size_t at = 0, n = 0;
    const bool found = FindInner(text, &at, &n);
    if (!found || text.size() - n != k->cutLen || Fnv(text.substr(at + n), Fnv(text.substr(0, at))) != k->cutHash) {
        if (!g_oddLogged.exchange(true)) Log("[oldrows] OldRowsSlim: the shorter text did not come out as expected: the menu file is left as it is");
        return;
    }
    memmove(data + at, data + at + n, text.size() - at - n);
    data[k->cutLen] = 0;
    *len = k->cutLen;
    g_cut.fetch_add(1, std::memory_order_relaxed);
    if (!g_cutLogged.exchange(true))
        Log("[oldrows] OldRowsSlim: the game's own container_menu.xml recognised; the ten inner parts of a row are left out (%u -> %u "
            "characters)",
            static_cast<unsigned>(text.size()), k->cutLen);
}

// Start-up, after MenuFileCache's install: this key patches nothing of its own.
bool InstallOldRowsSlim(int mode)
{
    if (!MenuFileCacheInstalled()) {
        Log("[oldrows] OldRowsSlim: the call that reads the menu files could not be hooked (see the [menufile] line above), not in use");
        return false;
    }
    SetOldRowsSlim(mode);
    Log("[oldrows] OldRowsSlim=%d (cuts the game's own container_menu.xml in memory when a container opens)", g_mode.load());
    return true;
}

void SetOldRowsSlim(int mode)
{
    g_mode.store(mode ? 1 : 0, std::memory_order_relaxed);
    static std::atomic<bool> said{false};
    if (mode && !MenuFileCacheInstalled() && !said.exchange(true))
        Log("[oldrows] OldRowsSlim is on, but the call that reads the menu files is not hooked in this session (OldRowsSlim and MenuFileCache were "
            "both 0 when the game started, or its place was not found): nothing is cut before a restart");
}

void LogOldRowsSlimStats()
{
    static uint64_t lastCut = 0, lastOther = 0;
    const uint64_t cut = g_cut.load(std::memory_order_relaxed), other = g_other.load(std::memory_order_relaxed);
    if (cut == lastCut && other == lastOther) return;
    lastCut = cut;
    lastOther = other;
    Log("[oldrows] container menus with one part per row: %llu; left as they are (another menu file): %llu", static_cast<unsigned long long>(cut),
        static_cast<unsigned long long>(other));
}

void OldRowsSlimTestKnown(uint32_t len, uint64_t hash, uint32_t cutLen, uint64_t cutHash) { g_testKnown = {len, hash, cutLen, cutHash}; }
uint64_t OldRowsSlimTestHash(const char* text, size_t len) { return Fnv({text, len}); }
void OldRowsSlimTestGame(uint32_t* len, uint64_t* hash, uint32_t* cutLen, uint64_t* cutHash)
{
    *len = kKnown[0].len;
    *hash = kKnown[0].hash;
    *cutLen = kKnown[0].cutLen;
    *cutHash = kKnown[0].cutHash;
}
void OldRowsSlimTestStats(uint64_t* cut, uint64_t* other)
{
    *cut = g_cut.load();
    *other = g_other.load();
}


}  // namespace opf
