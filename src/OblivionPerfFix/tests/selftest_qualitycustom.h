// QualityCustomFix self-test (S-051 / S-071), included by selftest.cpp: the call on the mapped exe, the rule on fake rows, then the game's own
// ApplyNewValue run on a fake row through the patched call, installed before and after SettingsPagesSpread's jump on its entry.
#pragma once
#include <cstring>
#include <span>
namespace qualitycustom {

struct FakeRow {
    alignas(16) uint8_t b[0x700];
    alignas(16) uint8_t entries[8 * 0x30];
};
template <class T> static void Put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
template <class T> static T Get(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }
// a row as SetSettingRow leaves it before the call: `count` entries of `commands` commands each, the last with `last`
static void Fill(FakeRow& r, int kind, int custom, int count, int commands, int last)
{
    memset(&r, 0, sizeof r);
    r.b[0x560] = static_cast<uint8_t>(kind);
    Put<int32_t>(r.b, 0x5F8, custom), Put<uint8_t*>(r.b, 0x600, r.entries), Put<int32_t>(r.b, 0x608, count);
    for (int i = 0; i < count && i < 8; ++i) Put<int32_t>(r.entries, static_cast<size_t>(i) * 0x30 + 0x20, i == count - 1 ? last : commands);
}
using Fn = void (*)(void* row, float value, bool notify, bool init);
static const uint8_t* Target(const uint8_t* call)
{
    int32_t rel = 0;
    memcpy(&rel, call + 1, 4);
    return call + 5 + rel;
}
// the row's number after the patched call ran the game's ApplyNewValue on it (its entries have no commands: nothing is sent)
static int Through(const uint8_t* call, float value, int custom, int count)
{
    static FakeRow r;
    Fill(r, 4, custom, count, 0, 0);
    reinterpret_cast<Fn>(const_cast<uint8_t*>(Target(call)))(r.b, value, false, true);
    return Get<int32_t>(r.b, 0x5F0);
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    // --- the rule
    static FakeRow r;
    Fill(r, 4, 5, 5, 10, 0);
    Check(QualityCustomValue(r.b, 5.f) == 4.f, "qualitycustom: Custom asked for as 5 of 5 entries (0 to 4): 4");
    Check(QualityCustomValue(r.b, 0.f) == 0.f && QualityCustomValue(r.b, 3.f) == 3.f && QualityCustomValue(r.b, 4.f) == 4.f && QualityCustomValue(r.b, -1.f) == -1.f &&
              QualityCustomValue(r.b, 6.f) == 6.f,
          "qualitycustom: any other number stays (Low, Ultra, Custom's right one, nothing saved, one that is not the table's)");
    r.b[0x46B] = 1;
    Check(QualityCustomValue(r.b, 5.f) == 5.f, "qualitycustom: a row that has the focus is left alone");
    Fill(r, 4, 5, 5, 10, 10);
    Check(QualityCustomValue(r.b, 5.f) == 5.f, "qualitycustom: a last entry with commands is not Custom: left alone");
    Fill(r, 4, 4, 5, 10, 0);
    Check(QualityCustomValue(r.b, 4.f) == 4.f, "qualitycustom: a table with the right number: nothing to do");
    Fill(r, 4, 5, 6, 10, 0);
    Check(QualityCustomValue(r.b, 5.f) == 5.f, "qualitycustom: a mod's table with a sixth entry: 5 is right there");
    Fill(r, 4, 2, 5, 10, 0);  // Custom's number inside the entries, but not the last one: only the test "past the entries" keeps it
    Check(QualityCustomValue(r.b, 2.f) == 2.f, "qualitycustom: a table whose number for Custom is an entry in the middle: nothing to do");
    bool kinds = true;
    for (int k : {0, 1, 2, 3, 5}) Fill(r, k, 5, 5, 10, 0), kinds = kinds && QualityCustomValue(r.b, 5.f) == 5.f;
    Check(kinds, "qualitycustom: rows of the other kinds are left alone");
    Fill(r, 4, 5, 0, 0, 0);
    const bool none = QualityCustomValue(r.b, 5.f) == 5.f;
    Fill(r, 4, 5, -1, 0, 0);
    Check(none && QualityCustomValue(r.b, 5.f) == 5.f, "qualitycustom: a row without entries is left alone");
    Fill(r, 4, 5, 5, 10, 0);
    Put<uint64_t>(r.b, 0x600, 0x10);
    Check(QualityCustomValue(r.b, 5.f) == 5.f && QualityCustomValue(nullptr, 5.f) == 5.f, "qualitycustom: memory that cannot be read: the game's number");

    // --- the place
    uint8_t *call = nullptr, *apply = nullptr;
    const char* const why = QualityCustomDiscover(game, &call, &apply);
    if (why) Log("[qualitycustom] self-test: %s", why);
    if (!Installed(!why, "QualityCustomFix (the Quality Level row's Custom)")) return;
    Check(call == game.base + 0x48F529F && apply == game.base + 0x48DB1F0, "qualitycustom: SetSettingRow's call exe+0x48F529F of ApplyNewValue exe+0x48DB1F0");
    uint8_t stock[5];
    memcpy(stock, call, 5);
    {
        uint8_t other[5] = {0xE8};
        const int32_t rel = static_cast<int32_t>(game.base + 0x48F5220 - (call + 5));  // SetSettingRow itself
        memcpy(other + 1, &rel, 4);
        uint8_t *c = nullptr, *a = nullptr;
        WriteCode(call, other);
        const bool refused = QualityCustomDiscover(game, &c, &a) != nullptr && !InstallQualityCustomFix(true) && memcmp(call, other, 5) == 0;
        WriteCode(call, stock);
        Check(refused && LogContains("[qualitycustom] QualityCustomFix: SetSettingRow's call does not lead to ApplyNewValue as known: not installed, the game's own way"),
              "qualitycustom: a call that leads elsewhere: not installed, nothing written, one log line");
    }
    Check(!InstallQualityCustomFix(false) && memcmp(call, stock, 5) == 0, "qualitycustom: loaded late: not installed, nothing written");

    // --- both orders of installing, with SettingsPagesSpread's jump on ApplyNewValue's entry
    SettingsPagesInfo i{};
    if (!Installed(!SettingsPagesDiscover(game, &i) && i.listen && i.revert, "QualityCustomFix with SettingsPagesSpread (its places)")) return;
    // ApplyNewValue ends in a function that checks the stack's guard value; run it only if that value is one the check takes
    const bool run = (Get<uint64_t>(game.base, 0x8FD5FB8) >> 48) == 0;
    if (!run) printf("  (qualitycustom: the exe's stack guard value is not set up here: ApplyNewValue is not run)\n");
    constexpr int kN = 7;
    uint8_t* const at[kN] = {i.activated, i.next, i.prev, i.setter, i.apply, i.listen, i.revert};
    const size_t n[kN] = {6, 5, 5, 6, 5, 5, 8};
    uint8_t was[kN][8];
    for (int k = 0; k < kN; ++k) memcpy(was[k], at[k], 8);
    for (int order = 0; order < 2; ++order) {
        bool ours = false, pages = false;
        if (order == 0) {
            ours = InstallQualityCustomFix(true);
            SettingsPagesInfo j{};
            const char* const missing = SettingsPagesDiscover(game, &j);
            Check(ours && !missing && j.apply == i.apply, "qualitycustom: installed first: SettingsPagesSpread still finds ApplyNewValue behind the call");
            if (run) {
                SetQualityCustomFix(true);
                Check(Through(call, 5.f, 5, 5) == 4, "qualitycustom: ... alone: the game's ApplyNewValue ends at number 4");
            }
            pages = InstallSettingsPages(true);
        } else {
            pages = InstallSettingsPages(true);
            ours = InstallQualityCustomFix(true);
        }
        Check(ours && pages && call[0] == 0xE8 && Target(call) != apply && i.apply[0] == 0xE9 && QualityCustomBehind(Target(call)) == apply && !QualityCustomBehind(apply),
              order ? "qualitycustom: SettingsPagesSpread first, this fix after it: both installed" : "qualitycustom: this fix first, SettingsPagesSpread after it: both installed");
        if (ours && pages && run) {
            SetQualityCustomFix(true);
            const int on = Through(call, 5.f, 5, 5), right = Through(call, 4.f, 4, 5), third = Through(call, 3.f, 5, 5);
            SetQualityCustomFix(false);
            const int off = Through(call, 5.f, 5, 5);
            Check(on == 4 && right == 4 && third == 3 && off == 5,
                  order ? "qualitycustom: ... the same this way round" : "qualitycustom: ... the game's ApplyNewValue through both: Custom ends at 4, others as asked for; key 0: the game's 5");
            if (!order)
                Check(LogContains("[qualitycustom] the \"Quality Level\" row asked for entry 5, its entries are 0 to 4: \"Custom\" (4) taken"), "qualitycustom: the line that shows it acted");
        }
        for (int k = 0; k < kN; ++k)
            if (pages) WriteCode(at[k], std::span<const uint8_t>(was[k], n[k]));
        QualityCustomTestReset();
        SettingsPagesTestSetup(nullptr);
        Check(memcmp(call, stock, 5) == 0 && memcmp(i.apply, was[4], 8) == 0, "qualitycustom: the game's bytes back");
    }
}

}  // namespace qualitycustom
