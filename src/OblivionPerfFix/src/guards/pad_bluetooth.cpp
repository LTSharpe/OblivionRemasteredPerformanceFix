// PadBluetoothFix (S-104; worker ds4bt 2026-12-02): a DualShock 4 connected over Bluetooth works in the game, with the
// game's PlayStation button prompts, as a wired one does. Public default 0 until release prep.
//
// The bug (findings "S-104 ds4bt", build 19115871). The game reads PlayStation pads through Sony's pad library, linked into
// the exe (exe+0x6AF2000..0x6B00000) and started by UE's WinDualShock plugin. Its per-pad reader thread (exe+0x6AFA520)
// first asks a connection probe (exe+0x6AF88A0) how the pad is connected, from the pad's HID feature value caps: a DS4
// whose caps list the Bluetooth-only feature report 0x06 (page FF04) gets -1, and the reader thread ends: the pad is
// ignored. (The library holds DS4 Bluetooth code behind that probe, but it could not work on Windows either: it parses
// reads only in multiples of 78 bytes and writes 78-byte outputs, while Windows reports 547-byte input and output reports
// for a Bluetooth DS4.) A DualSense has its own Bluetooth path in the same library (78-byte reports), gated by the
// engine-ini bool [SonyController] bAllowBluetoothConnectionOnPC (code default true); this fix leaves DualSense pads alone.
//
// The fix: the library sees a Bluetooth DS4 exactly as a wired one, so its proven USB path runs unchanged.
// - HID imports (used only by that library, through jmp [IAT] thunks): HidD_GetAttributes (a Bluetooth DS4 = VID 054C,
//   PID 05C4/09CC, input report longer than 64 bytes; its HID version is raised to the wired 0x0100 if below the library's
//   DS4 minimum), HidD_GetPreparsedData / HidD_FreePreparsedData (which preparsed data belongs to such a pad), HidP_GetCaps
//   (the wired lengths: input 64, output 32), HidP_GetValueCaps (feature caps without the Bluetooth report 0x06, with the
//   wired firmware report 0xA3), HidD_GetFeature (0x02 calibration <- Bluetooth 0x05, CRC checked, gyro words reordered to
//   the wired order; 0x12 pairing info <- the pad's address; others passed through) and HidD_SetFeature (the wired-only
//   0x14 command not sent to a Bluetooth pad, answered as done: as report 0x08 it dropped the DS4's link in play).
// - The library's read wrapper (exe+0x6AFDFA0), called from the pad reader (exe+0x6AFACBF), reads 547-byte reports for
//   such a pad and hands on 64-byte wired reports: an extended report 0x11 (CRC checked) shifted by two bytes to the wired
//   0x01 layout, a basic report 0x01 copied; anything else dropped.
// - The library's output write (WriteFile call at exe+0x6AF8122): a wired 0x05 report (rumble, light bar) is sent as the
//   Bluetooth report 0x11 with the library's own header (11 C0 00) and CRC, in a 547-byte buffer; an unchanged report within
//   a second is not sent again.
// Every other device (Xbox / XInput pads, a wired DS4 or DualSense, a Bluetooth DualSense, keyboards, mice) goes through
// untouched: the hooks pass the call on as it came. Start-up only; any pattern or import not found = not installed (log).
// Report layouts (input +2 shift, output header, CRC-32 with a one-byte seed 0xA1/0xA2/0xA3, calibration order) are
// public protocol knowledge, checked against the library's own Bluetooth branches and the wired pad's reports (S-104).
#include "common.h"

#include <algorithm>

namespace opf {
namespace {

// ---- patterns (Sony's pad library inside the exe, build 19115871) ----
// the pad reader's call of the read wrapper: mov [rsp+20h],r14b; lea r9,[rsp+68h]; mov r8d,[rsp+6Ch]; mov rdx,r12;
// mov rcx,[rdi+10h]; call readWrapper; cmp eax,8001002Bh; je; cmp eax,80010041h
constexpr const char* kReadSite =
    "44 88 74 24 20 4C 8D 4C 24 68 44 8B 44 24 6C 49 8B D4 48 8B 4F 10 E8 ?? ?? ?? ?? 3D 2B 00 01 80 0F 84 ?? ?? ?? ?? "
    "3D 41 00 01 80";
constexpr size_t kReadCall = 0x16;
// the read wrapper's head (handle, buffer, length, *read, long wait) and its ReadFile call at +0x75
constexpr const char* kReadWrapper =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 60 45 33 FF 4D 8B F1 41 8B F0 4C 89 7C 24 38 "
    "48 8B EA 48 8B F9";
constexpr size_t kReadWrapperReadFile = 0x75;  // FF 15 [ReadFile]
// the output write's WriteFile call, followed by the library's 5 s / 100 ms overlapped wait
constexpr const char* kWriteSite =
    "4C 8D 4D 97 33 C0 45 8B C6 89 45 97 48 8B D7 89 45 A7 49 8B CF 48 8D 45 B7 48 89 44 24 20 FF 15 ?? ?? ?? ?? 85 C0 "
    "75 ?? FF 15 ?? ?? ?? ?? 3D E5 03 00 00 75 ?? B8 88 13 00 00";
constexpr size_t kWriteCall = 0x1E;  // FF 15 [WriteFile] (6 bytes)
// the library's DS4 check: VID 054C, PID 05C4 / 09CC, HID version (decimal of its BCD) >= imm8
constexpr const char* kIsDs4 =
    "32 C0 41 B9 4C 05 00 00 66 44 3B C9 75 ?? B9 C4 05 00 00 66 3B CA 74 ?? B9 CC 09 00 00 66 3B CA 75 ?? 41 83 F8 ?? "
    "0F B6 C0";
constexpr size_t kIsDs4MinVersion = 0x25;
// the library's init: mov ecx,[rbx+10h]; call setBluetoothAllowed; mov ebx,1 (diagnostic: the DualSense Bluetooth flag)
constexpr const char* kInitBt = "8B 4B 10 E8 ?? ?? ?? ?? BB 01 00 00 00";

constexpr uint16_t kSony = 0x054C;
constexpr uint32_t kHidpSuccess = 0x00110000;
constexpr uint32_t kHidpBufferTooSmall = 0xC0110007;
constexpr uint32_t kWiredIn = 64, kWiredOut = 32;
constexpr size_t kMaxPads = 8, kMaxPreparsed = 32;

struct HidAttributes {
    uint32_t size;
    uint16_t vendor, product, version;
};
struct HidCaps {  // HIDP_CAPS
    uint16_t usage, usagePage, inputLen, outputLen, featureLen;
    uint16_t reserved[17];
    uint16_t linkNodes, inButtonCaps, inValueCaps, inDataIndices, outButtonCaps, outValueCaps, outDataIndices,
        featButtonCaps, featValueCaps, featDataIndices;
};
static_assert(sizeof(HidCaps) == 64);

using GetAttributesFn = uint8_t(__stdcall*)(HANDLE, HidAttributes*);
using GetPreparsedFn = uint8_t(__stdcall*)(HANDLE, void**);
using FreePreparsedFn = uint8_t(__stdcall*)(void*);
using GetCapsFn = uint32_t(__stdcall*)(void*, HidCaps*);
using GetValueCapsFn = uint32_t(__stdcall*)(int, void*, uint16_t*, void*);
using FeatureFn = uint8_t(__stdcall*)(HANDLE, void*, uint32_t);
using SerialFn = uint8_t(__stdcall*)(HANDLE, void*, uint32_t);
using ReadWrapperFn = int32_t (*)(HANDLE, void*, uint32_t, uint32_t*, char);
using WriteFileFn = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);

struct Real {
    GetAttributesFn getAttributes = nullptr;
    GetPreparsedFn getPreparsed = nullptr;
    FreePreparsedFn freePreparsed = nullptr;
    GetCapsFn getCaps = nullptr;
    GetValueCapsFn getValueCaps = nullptr;
    FeatureFn getFeature = nullptr;
    FeatureFn setFeature = nullptr;
    SerialFn getSerial = nullptr;
    ReadWrapperFn readWrapper = nullptr;
    WriteFileFn writeFile = nullptr;
    bool (*handleValid)(HANDLE) = nullptr;
} g_real;

bool HandleValidReal(HANDLE h)
{
    DWORD flags = 0;
    return GetHandleInformation(h, &flags) != FALSE;
}

struct Pad {
    HANDLE handle = nullptr;
    uint16_t product = 0, realIn = 0, realOut = 0, realFeature = 0;
    uint8_t mac[6]{};  // display order
    bool macFromSerial = false;
    uint8_t last[78]{};
    uint64_t lastSentMs = 0;
    bool sentOnce = false;
    uint64_t lastUse = 0;  // g_useSeq when registered or last read: the least recent one is evicted from a full table
};
SRWLOCK g_lock = SRWLOCK_INIT;
Pad g_pads[kMaxPads];
struct Preparsed {
    void* pp;
    HANDLE handle;
    uint64_t seq;
} g_preparsed[kMaxPreparsed];
std::atomic<uint64_t> g_useSeq{0};
uint32_t g_minVersion = 23;              // the library's DS4 minimum (decimal of the BCD version)
const volatile uint32_t* g_btFlag = nullptr;  // [SonyController] bAllowBluetoothConnectionOnPC as the library holds it
uint8_t* g_readSite = nullptr;
uint8_t* g_writeSite = nullptr;
uint8_t* g_stubs = nullptr;
bool g_installed = false;
std::atomic<uint32_t> g_fallbackMac{0};

std::atomic<uint64_t> g_inReports{0}, g_inBasic{0}, g_inCrcBad{0}, g_inOther{0}, g_outSent{0}, g_outSame{0}, g_outFailed{0},
    g_featTranslated{0}, g_featFailed{0};
std::atomic<bool> g_loggedFirstIn{false}, g_loggedFirstOut{false}, g_loggedFlag{false}, g_loggedDualSense{false},
    g_loggedSetFeature{false}, g_loggedA3{false}, g_loggedWiredIn{false}, g_loggedWiredOut{false};
uint64_t g_statsLogged[4]{};

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
void PutLe32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}
bool IsDs4(uint16_t vendor, uint16_t product) { return vendor == kSony && (product == 0x05C4 || product == 0x09CC); }
bool IsDualSense(uint16_t vendor, uint16_t product) { return vendor == kSony && (product == 0x0CE6 || product == 0x0DF2); }
uint32_t BcdDecimal(uint16_t v)  // as the library reads the HID version: each nibble a digit, above 9 = 9
{
    uint32_t r = 0;
    for (int s = 12; s >= 0; s -= 4) r = r * 10 + std::min<uint32_t>((v >> s) & 0xF, 9);
    return r;
}

Pad* FindPadLocked(HANDLE h)
{
    if (!h) return nullptr;
    for (Pad& p : g_pads)
        if (p.handle == h) return &p;
    return nullptr;
}
bool LookupPad(HANDLE h, Pad* out)
{
    AcquireSRWLockShared(&g_lock);
    const Pad* p = FindPadLocked(h);
    if (p && out) *out = *p;
    ReleaseSRWLockShared(&g_lock);
    return p != nullptr;
}
bool PreparsedTracked(void* pp)
{
    if (!pp) return false;
    AcquireSRWLockShared(&g_lock);
    bool found = false;
    for (const Preparsed& e : g_preparsed)
        if (e.pp == pp) found = true;
    ReleaseSRWLockShared(&g_lock);
    return found;
}
void Untrack(HANDLE h)
{
    AcquireSRWLockExclusive(&g_lock);
    if (Pad* p = FindPadLocked(h)) *p = Pad{};
    for (Preparsed& e : g_preparsed)
        if (e.handle == h) e = Preparsed{};
    ReleaseSRWLockExclusive(&g_lock);
}

// the pad's address from its serial string (Bluetooth HID: often the address in hex), else a made-up local address
bool MacFromSerial(HANDLE h, uint8_t mac[6])
{
    if (!g_real.getSerial) return false;
    wchar_t s[128]{};
    if (!g_real.getSerial(h, s, static_cast<uint32_t>(sizeof s - sizeof(wchar_t)))) return false;
    int nibbles = 0;
    uint8_t out[6]{};
    for (const wchar_t* c = s; *c && nibbles < 13; ++c) {
        int v = -1;
        if (*c >= L'0' && *c <= L'9') v = *c - L'0';
        else if (*c >= L'a' && *c <= L'f') v = *c - L'a' + 10;
        else if (*c >= L'A' && *c <= L'F') v = *c - L'A' + 10;
        else if (*c == L':' || *c == L'-') continue;
        else return false;
        if (nibbles < 12) out[nibbles / 2] = static_cast<uint8_t>(out[nibbles / 2] << 4 | v);
        ++nibbles;
    }
    if (nibbles != 12) return false;
    memcpy(mac, out, 6);
    return true;
}

void LogFlagOnce()
{
    if (g_loggedFlag.exchange(true)) return;
    if (g_btFlag)
        Log("[padbt] the pad library's Bluetooth switch for DualSense pads ([SonyController] bAllowBluetoothConnectionOnPC) is %s",
            *g_btFlag ? "on" : "off");
}

// ---- hooks: HID imports ----

uint8_t __stdcall GetAttributesHook(HANDLE h, HidAttributes* a)
{
    const uint8_t ok = g_real.getAttributes(h, a);
    if (!ok || !a || a->vendor != kSony) {
        if (ok && a && LookupPad(h, nullptr)) Untrack(h);  // a reused handle value
        return ok;
    }
    LogFlagOnce();
    HidCaps caps{};
    void* pp = nullptr;
    bool bluetooth = false;
    if (g_real.getPreparsed(h, &pp)) {
        if (g_real.getCaps(pp, &caps) == kHidpSuccess) bluetooth = caps.inputLen > kWiredIn;
        g_real.freePreparsed(pp);
    }
    if (IsDualSense(a->vendor, a->product) && bluetooth && !g_loggedDualSense.exchange(true))
        Log("[padbt] DualSense %04X:%04X over Bluetooth (input report %u bytes): left to the pad library's own Bluetooth path",
            a->vendor, a->product, caps.inputLen);
    if (!IsDs4(a->vendor, a->product) || !bluetooth) {
        Untrack(h);
        return ok;
    }
    Pad pad;
    pad.handle = h;
    pad.product = a->product;
    pad.realIn = caps.inputLen;
    pad.realOut = caps.outputLen;
    pad.realFeature = caps.featureLen;
    pad.macFromSerial = MacFromSerial(h, pad.mac);
    if (!pad.macFromSerial) {
        const uint32_t n = g_fallbackMac.fetch_add(1) + 1;
        const uint8_t made[6] = {0x02, 0x00, 0x00, 0x00, static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)};
        memcpy(pad.mac, made, 6);
    }
    const uint16_t version = a->version;
    if (BcdDecimal(version) < g_minVersion) a->version = 0x0100;
    pad.lastUse = g_useSeq.fetch_add(1) + 1;
    // the library calls HidD_GetAttributes once per device it opens: each call here is a new connection, registered afresh
    // (no output remembered). A full table gives up a stale entry: a handle that is no longer open, else the least recently
    // read pad.
    const auto valid = g_real.handleValid ? g_real.handleValid : &HandleValidReal;
    AcquireSRWLockExclusive(&g_lock);
    Pad* slot = FindPadLocked(h);
    for (Pad& e : g_pads)
        if (!slot && !e.handle) slot = &e;
    if (!slot)
        for (Pad& e : g_pads)
            if (!slot && !valid(e.handle)) slot = &e;
    if (!slot) {
        slot = &g_pads[0];
        for (Pad& e : g_pads)
            if (e.lastUse < slot->lastUse) slot = &e;
    }
    const HANDLE evicted = slot->handle != h ? slot->handle : nullptr;
    if (evicted)
        for (Preparsed& e : g_preparsed)
            if (e.handle == evicted) e = Preparsed{};
    *slot = pad;
    ReleaseSRWLockExclusive(&g_lock);
    Log("[padbt] DualShock 4 %04X:%04X over Bluetooth (input report %u, output %u, feature %u bytes; HID version 0x%04X%s; "
        "address %s): shown to the pad library as a wired pad%s",
        a->vendor, a->product, caps.inputLen, caps.outputLen, caps.featureLen, version, a->version != version ? " -> 0x0100" : "",
        pad.macFromSerial ? "from the pad" : "made up (no serial string)", evicted ? " (a stale entry of the pad table given up)" : "");
    return ok;
}

uint8_t __stdcall GetPreparsedHook(HANDLE h, void** pp)
{
    const uint8_t ok = g_real.getPreparsed(h, pp);
    if (!ok || !pp || !*pp || !LookupPad(h, nullptr)) return ok;
    // still the pad we know (a closed handle's value may have been reused for another device)
    HidAttributes a{sizeof(HidAttributes), 0, 0, 0};
    HidCaps caps{};
    if (!g_real.getAttributes(h, &a) || !IsDs4(a.vendor, a.product) || g_real.getCaps(*pp, &caps) != kHidpSuccess ||
        caps.inputLen <= kWiredIn) {
        Untrack(h);
        return ok;
    }
    const uint64_t seq = g_useSeq.fetch_add(1) + 1;
    AcquireSRWLockExclusive(&g_lock);
    Preparsed* slot = nullptr;
    for (Preparsed& e : g_preparsed)
        if (!slot && (!e.pp || e.pp == *pp)) slot = &e;
    for (Preparsed& e : g_preparsed)
        if (!slot && !FindPadLocked(e.handle)) slot = &e;
    if (!slot) {
        slot = &g_preparsed[0];
        for (Preparsed& e : g_preparsed)
            if (e.seq < slot->seq) slot = &e;
    }
    *slot = Preparsed{*pp, h, seq};
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

uint8_t __stdcall FreePreparsedHook(void* pp)
{
    if (pp) {
        AcquireSRWLockExclusive(&g_lock);
        for (Preparsed& e : g_preparsed)
            if (e.pp == pp) e = Preparsed{};
        ReleaseSRWLockExclusive(&g_lock);
    }
    return g_real.freePreparsed(pp);
}

uint32_t __stdcall GetCapsHook(void* pp, HidCaps* caps)
{
    const uint32_t st = g_real.getCaps(pp, caps);
    if (st != kHidpSuccess || !caps || !PreparsedTracked(pp)) return st;
    caps->inputLen = static_cast<uint16_t>(kWiredIn);
    caps->outputLen = static_cast<uint16_t>(kWiredOut);
    caps->featValueCaps = static_cast<uint16_t>(caps->featValueCaps + 1);  // room for the wired firmware report's caps
    return st;
}

uint32_t __stdcall GetValueCapsHook(int type, void* out, uint16_t* len, void* pp)
{
    if (type != 2 || !out || !len || !PreparsedTracked(pp)) return g_real.getValueCaps(type, out, len, pp);
    HidCaps caps{};
    if (g_real.getCaps(pp, &caps) != kHidpSuccess) return g_real.getValueCaps(type, out, len, pp);
    const size_t n = caps.featValueCaps;
    std::vector<PadValueCaps> real(n + 1), filtered(n + 1);
    uint16_t got = static_cast<uint16_t>(n);
    const uint32_t st = n ? g_real.getValueCaps(type, real.data(), &got, pp) : kHidpSuccess;
    if (st != kHidpSuccess) return st;
    const size_t m = PadBtFilterFeatureValueCaps(real.data(), got, filtered.data(), filtered.size());
    const size_t copy = std::min<size_t>(m, *len);
    memcpy(out, filtered.data(), copy * sizeof(PadValueCaps));
    *len = static_cast<uint16_t>(copy);
    return copy < m ? kHidpBufferTooSmall : kHidpSuccess;
}

uint8_t __stdcall GetFeatureHook(HANDLE h, void* buffer, uint32_t len)
{
    Pad pad;
    if (!buffer || !len || !LookupPad(h, &pad)) return g_real.getFeature(h, buffer, len);
    uint8_t* const dst = static_cast<uint8_t*>(buffer);
    const uint8_t id = dst[0];
    const uint32_t size = std::max<uint32_t>(pad.realFeature, 64);
    std::vector<uint8_t> tmp(size);
    auto real = [&](uint8_t rid) {
        std::fill(tmp.begin(), tmp.end(), uint8_t{0});
        tmp[0] = rid;
        return g_real.getFeature(h, tmp.data(), size) != 0;
    };
    if (id == 0x12) {  // pairing info: the pad's address (the wired report's other bytes are not read by the library)
        uint8_t report[16];
        PadBtDs4PairingReport(pad.mac, report);
        memset(dst, 0, len);
        memcpy(dst, report, std::min<uint32_t>(len, static_cast<uint32_t>(sizeof report)));
        g_featTranslated.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }
    if (id == 0x02) {  // calibration: Bluetooth 0x05 (CRC), else the pad's 0x02 in Bluetooth order
        uint8_t usb[37];
        bool ok = real(0x05) && PadBtDs4CalibrationToUsb(tmp.data(), size, usb, true);
        if (!ok) ok = real(0x02) && PadBtDs4CalibrationToUsb(tmp.data(), size, usb, false);
        if (!ok) {
            g_featFailed.fetch_add(1, std::memory_order_relaxed);
            Log("[padbt] calibration read failed over Bluetooth (error %lu)", GetLastError());
            return 0;
        }
        memset(dst, 0, len);
        memcpy(dst, usb, std::min<uint32_t>(len, static_cast<uint32_t>(sizeof usb)));
        g_featTranslated.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }
    if (!real(id)) {
        const DWORD err = GetLastError();
        g_featFailed.fetch_add(1, std::memory_order_relaxed);
        if (id == 0xA3 && !g_loggedA3.exchange(true)) {
            Log("[padbt] firmware report 0xA3 failed over Bluetooth (error %lu): the library will not use this pad", err);
            if (real(0x06)) {  // what the Bluetooth firmware report looks like, for a follow-up
                char hex[64 * 3 + 1]{};
                for (size_t i = 0; i < 53 && i < size; ++i) snprintf(hex + i * 3, 4, "%02X ", tmp[i]);
                Log("[padbt] Bluetooth feature 0x06: %s", hex);
            }
        }
        SetLastError(err);
        return 0;
    }
    memcpy(dst, tmp.data(), std::min<uint32_t>(len, size));
    return 1;
}

uint8_t __stdcall SetFeatureHook(HANDLE h, void* buffer, uint32_t len)
{
    Pad pad;
    if (!buffer || !len || !LookupPad(h, &pad) || static_cast<uint8_t*>(buffer)[0] != 0x14)
        return g_real.setFeature(h, buffer, len);
    // the wired-only command 0x14: NOT sent to a Bluetooth pad. Sent as Bluetooth 0x08 it made the DS4 drop its Bluetooth
    // link at once (user play 2026-12-02 16:54: "accepted", then the next output failed with 995 and the light bar went out).
    // The library only needs the call to succeed to go on (fail -> 0x8001002B), so it is answered as done.
    if (!g_loggedSetFeature.exchange(true))
        Log("[padbt] the wired set-up command 0x14 [%02X ...] not sent to the Bluetooth pad "
            "(its Bluetooth form 0x08 dropped the link); reported done",
            len > 1 ? static_cast<uint8_t*>(buffer)[1] : 0);
    return 1;
}

// ---- hooks: the library's read wrapper and its WriteFile ----

int32_t ReadHook(HANDLE h, void* buffer, uint32_t len, uint32_t* got, char longWait)
{
    Pad pad;
    if (!LookupPad(h, &pad) || !buffer || !got || pad.realIn <= kWiredIn) {
        const int32_t st = g_real.readWrapper(h, buffer, len, got, longWait);
        if (st == 0 && got && *got >= kWiredIn && !g_loggedWiredIn.exchange(true))  // one line: a pad the library reads as it is
            Log("[padbt] a pad the library reads directly (wired, or a DualSense): its first %u bytes passed through unchanged", *got);
        return st;
    }
    const uint32_t reports = std::clamp<uint32_t>(len / kWiredIn, 1, 32);
    thread_local std::vector<uint8_t> tmp;  // the library's reader thread (one per pad) reuses it; freed when the thread ends
    const size_t need = static_cast<size_t>(reports) * pad.realIn;
    if (tmp.size() < need) tmp.resize(need);
    uint32_t n = 0;
    const int32_t st = g_real.readWrapper(h, tmp.data(), static_cast<uint32_t>(need), &n, longWait);
    if (st != 0) return st;
    if (pad.lastUse != g_useSeq.load(std::memory_order_relaxed)) {  // not while this pad is already the most recent
        AcquireSRWLockExclusive(&g_lock);
        if (Pad* p = FindPadLocked(h)) p->lastUse = g_useSeq.fetch_add(1) + 1;
        ReleaseSRWLockExclusive(&g_lock);
    }
    uint32_t out = 0;
    uint8_t* const dst = static_cast<uint8_t*>(buffer);
    for (uint32_t off = 0; off + pad.realIn <= n && out + kWiredIn <= len; off += pad.realIn) {
        const uint8_t* const r = tmp.data() + off;
        const int kind = PadBtDs4InputToUsb(r, pad.realIn, dst + out);
        if (kind > 0) {
            out += kWiredIn;
            (kind == 1 ? g_inReports : g_inBasic).fetch_add(1, std::memory_order_relaxed);
            if (!g_loggedFirstIn.exchange(true))
                Log("[padbt] first Bluetooth input report 0x%02X (%u bytes) passed on as a wired 0x01 report", r[0], pad.realIn);
        } else (kind == 0 ? g_inCrcBad : g_inOther).fetch_add(1, std::memory_order_relaxed);
    }
    *got = out;
    return 0;
}

BOOL WINAPI WriteHook(HANDLE h, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED ovl)
{
    Pad pad;
    if (!LookupPad(h, &pad) || !data || pad.realOut < 78) {
        const BOOL ok = g_real.writeFile(h, data, size, written, ovl);
        if (!g_loggedWiredOut.exchange(true)) {  // one line: the library's first output to a pad it drives directly
            const DWORD err = GetLastError();
            Log("[padbt] the library's first output to a pad it drives directly (report 0x%02X, %lu bytes) passed through unchanged",
                size && data ? static_cast<const uint8_t*>(data)[0] : 0, size);
            SetLastError(err);
        }
        return ok;
    }
    std::vector<uint8_t> bt(pad.realOut);
    if (!PadBtDs4OutputToBt(static_cast<const uint8_t*>(data), size, bt.data(), bt.size()))
        return g_real.writeFile(h, data, size, written, ovl);
    const uint64_t now = GetTickCount64();
    if (pad.sentOnce && memcmp(pad.last, bt.data(), sizeof pad.last) == 0 && now - pad.lastSentMs < 1000) {
        g_outSame.fetch_add(1, std::memory_order_relaxed);
        if (written) *written = size;
        return TRUE;
    }
    // our own overlapped write, waited for here (the library waits up to 100 ms for its own as well)
    const HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event) return FALSE;
    OVERLAPPED o{};
    o.hEvent = event;
    DWORD done = 0;
    BOOL ok = g_real.writeFile(h, bt.data(), static_cast<DWORD>(bt.size()), &done, &o);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        ok = GetOverlappedResultEx(h, &o, &done, 100, FALSE);
        if (!ok) {
            const DWORD err = GetLastError();
            if (CancelIoEx(h, &o) || GetLastError() != ERROR_NOT_FOUND) GetOverlappedResult(h, &o, &done, TRUE);
            SetLastError(err);
        }
    }
    {
        const DWORD err = GetLastError();
        CloseHandle(event);
        SetLastError(err);
    }
    if (!ok) {
        const DWORD err = GetLastError();
        if (g_outFailed.fetch_add(1, std::memory_order_relaxed) == 0)
            Log("[padbt] Bluetooth output report refused (error %lu): rumble / light bar not sent", err);
        SetLastError(err);
        return FALSE;
    }
    AcquireSRWLockExclusive(&g_lock);
    if (Pad* p = FindPadLocked(h)) {
        memcpy(p->last, bt.data(), sizeof p->last);
        p->lastSentMs = now;
        p->sentOnce = true;
    }
    ReleaseSRWLockExclusive(&g_lock);
    g_outSent.fetch_add(1, std::memory_order_relaxed);
    if (!g_loggedFirstOut.exchange(true)) Log("[padbt] first output report (rumble / light bar) sent as Bluetooth 0x11");
    if (written) *written = size;
    return TRUE;
}

bool Fail(const char* why)
{
    Log("[padbt] %s: PadBluetoothFix not installed", why);
    return false;
}

// a stub near the game's code: jmp [rip+0]; dq target
uint8_t* PutJump(uint8_t* at, const void* target)
{
    static const uint8_t jmp[] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    memcpy(at, jmp, sizeof jmp);
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(at + sizeof jmp, &t, 8);
    return at;
}

}  // namespace

// ---- pure translations (self-tested) ----

uint32_t PadBtCrc32(uint8_t seed, const uint8_t* p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    auto step = [&](uint8_t b) {
        crc ^= b;
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    };
    step(seed);
    for (size_t i = 0; i < n; ++i) step(p[i]);
    return ~crc;
}

int PadBtDs4InputToUsb(const uint8_t* bt, size_t n, uint8_t usb[64])
{
    if (n >= 78 && bt[0] == 0x11) {
        if (PadBtCrc32(0xA1, bt, 74) != Le32(bt + 74)) return 0;
        usb[0] = 0x01;
        memcpy(usb + 1, bt + 3, 63);
        return 1;
    }
    if (n >= 10 && bt[0] == 0x01) {  // the basic report a pad sends before it is switched to the extended one
        memset(usb, 0, 64);
        memcpy(usb, bt, 10);
        usb[35] = 0x80;  // touch points 1 and 2: not touching (bit 7), as in a wired report with no finger on the pad
        usb[39] = 0x80;
        return 2;
    }
    return -1;
}

bool PadBtDs4OutputToBt(const uint8_t* usb, size_t n, uint8_t* bt, size_t btLen)
{
    if (!usb || n < 2 || n > 76 || usb[0] != 0x05 || btLen < 78) return false;
    memset(bt, 0, btLen);
    bt[0] = 0x11;
    bt[1] = 0xC0;
    bt[2] = 0x00;
    memcpy(bt + 3, usb + 1, n - 1);
    memset(bt + 74, 0, 4);
    PutLe32(bt + 74, PadBtCrc32(0xA2, bt, 74));
    return true;
}

bool PadBtDs4CalibrationToUsb(const uint8_t* bt, size_t n, uint8_t usb[37], bool report05)
{
    if (report05) {
        if (n < 41 || bt[0] != 0x05 || PadBtCrc32(0xA3, bt, 37) != Le32(bt + 37)) return false;
    } else if (n < 37 || bt[0] != 0x02)
        return false;
    memcpy(usb, bt, 37);
    usb[0] = 0x02;
    // Bluetooth: pitch+ yaw+ roll+ pitch- yaw- roll- ; wired: pitch+ pitch- yaw+ yaw- roll+ roll- (16-bit words from byte 7)
    static const int from[6] = {0, 3, 1, 4, 2, 5};
    for (int w = 0; w < 6; ++w) memcpy(usb + 7 + 2 * w, bt + 7 + 2 * from[w], 2);
    return true;
}

void PadBtDs4PairingReport(const uint8_t mac[6], uint8_t out[16])
{
    memset(out, 0, 16);
    out[0] = 0x12;
    for (int i = 0; i < 6; ++i) out[1 + i] = mac[5 - i];  // the wired report holds the address lowest byte first
    out[7] = 0x08;
    out[8] = 0x25;
}

size_t PadBtFilterFeatureValueCaps(const PadValueCaps* in, size_t n, PadValueCaps* out, size_t cap)
{
    size_t m = 0;
    bool firmware = false;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* r = in[i].raw;
        const uint16_t page = Le16(r), usage = Le16(r + 56), count = Le16(r + 20);
        const uint8_t id = r[2];
        if (id == 0x06 && page == 0xFF04) continue;  // the Bluetooth firmware report the library refuses a DS4 for
        if (id == 0xA3 && page == 0xFF80 && usage == 0x43 && count == 0x30) firmware = true;
        if (m < cap) out[m] = in[i];
        ++m;
    }
    if (!firmware) {  // the wired pad's firmware report caps (report 0xA3, page FF80, usage 0x43, 48 bytes)
        if (m < cap) {
            uint8_t* r = out[m].raw;
            memset(r, 0, sizeof out[m].raw);
            r[0] = 0x80;
            r[1] = 0xFF;
            r[2] = 0xA3;
            r[15] = 1;  // IsAbsolute
            r[18] = 8;  // BitSize
            r[20] = 0x30;
            r[44] = 0xFF;  // LogicalMax 255
            r[56] = 0x43;
        }
        ++m;
    }
    return std::min(m, cap);
}

// ---- discovery and install ----

bool PadBtDiscover(const GameModule& game, PadBtSites* out)
{
    const auto reads = FindAll(game.text, ParsePattern(kReadSite));
    if (reads.size() != 1) {
        Log("[padbt] the pad reader's read call not found (%zu matches; changed by an update or by another mod)", reads.size());
        return false;
    }
    uint8_t* const readCall = reads[0] + kReadCall;
    uint8_t* const wrapper = RipTarget(readCall, 1, 5);
    if (!game.text.Contains(wrapper) || !MatchesAt(wrapper, ParsePattern(kReadWrapper)) || wrapper[kReadWrapperReadFile] != 0xFF ||
        wrapper[kReadWrapperReadFile + 1] != 0x15) {
        Log("[padbt] the pad library's read wrapper differs");
        return false;
    }
    const auto writes = FindAll(game.text, ParsePattern(kWriteSite));
    if (writes.size() != 1) {
        Log("[padbt] the pad library's output write not found (%zu matches)", writes.size());
        return false;
    }
    uint8_t* const writeCall = writes[0] + kWriteCall;
    void** const readSlot = reinterpret_cast<void**>(RipTarget(wrapper + kReadWrapperReadFile, 2, 6));
    void** const writeSlot = reinterpret_cast<void**>(RipTarget(writeCall, 2, 6));
    if (readSlot != FindImportSlot(game.base, "KERNEL32.dll", "ReadFile") ||
        writeSlot != FindImportSlot(game.base, "KERNEL32.dll", "WriteFile")) {
        Log("[padbt] the pad library's ReadFile / WriteFile calls go elsewhere");
        return false;
    }
    const auto ds4 = FindAll(game.text, ParsePattern(kIsDs4));
    if (ds4.size() != 1) {
        Log("[padbt] the pad library's DS4 check not found (%zu matches)", ds4.size());
        return false;
    }
    static const char* const names[8] = {"HidD_GetAttributes", "HidD_GetPreparsedData", "HidD_FreePreparsedData",
                                         "HidP_GetCaps",       "HidP_GetValueCaps",     "HidD_GetFeature",
                                         "HidD_SetFeature",    "HidD_GetSerialNumberString"};
    for (int i = 0; i < 8; ++i) {
        out->slots[i] = FindImportSlot(game.base, "HID.DLL", names[i]);
        if (!out->slots[i]) {
            Log("[padbt] the game's import of %s not found", names[i]);
            return false;
        }
    }
    out->readCall = readCall;
    out->readWrapper = wrapper;
    out->writeCall = writeCall;
    out->isDs4 = ds4[0];
    out->minVersion = ds4[0][kIsDs4MinVersion];
    out->btFlag = nullptr;
    const auto init = FindAll(game.text, ParsePattern(kInitBt));
    if (init.size() == 1) {
        const uint8_t* setter = RipTarget(init[0] + 3, 1, 5);
        if (game.text.Contains(setter) && setter[0] == 0x89 && setter[1] == 0x0D && setter[6] == 0xC3) {
            const uint8_t* flag = RipTarget(setter, 2, 6);
            if (flag >= game.base && flag < game.base + game.sizeOfImage && !game.text.Contains(flag))
                out->btFlag = reinterpret_cast<const uint32_t*>(flag);
        }
    }
    return true;
}

bool InstallPadBluetoothFix(bool beforeGameCode)
{
    if (g_installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    PadBtSites s{};
    if (!PadBtDiscover(Game(), &s)) return Fail("code not found");
    uint8_t* const stubs = AllocNearGame(64);
    if (!stubs) return Fail("no memory near the game's code");
    PutJump(stubs, reinterpret_cast<const void*>(&ReadHook));
    PutJump(stubs + 16, reinterpret_cast<const void*>(&WriteHook));
    DWORD old;
    if (!VirtualProtect(stubs, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stubs);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stubs, 64);
    const int64_t relRead = stubs - (s.readCall + 5), relWrite = (stubs + 16) - (s.writeCall + 5);
    if (relRead != static_cast<int32_t>(relRead) || relWrite != static_cast<int32_t>(relWrite)) {
        FreeOwnCode(stubs);
        return Fail("stub out of reach");
    }
    // the real functions, before anything is redirected
    g_real.getAttributes = reinterpret_cast<GetAttributesFn>(*s.slots[0]);
    g_real.getPreparsed = reinterpret_cast<GetPreparsedFn>(*s.slots[1]);
    g_real.freePreparsed = reinterpret_cast<FreePreparsedFn>(*s.slots[2]);
    g_real.getCaps = reinterpret_cast<GetCapsFn>(*s.slots[3]);
    g_real.getValueCaps = reinterpret_cast<GetValueCapsFn>(*s.slots[4]);
    g_real.getFeature = reinterpret_cast<FeatureFn>(*s.slots[5]);
    g_real.setFeature = reinterpret_cast<FeatureFn>(*s.slots[6]);
    g_real.getSerial = reinterpret_cast<SerialFn>(*s.slots[7]);
    g_real.readWrapper = reinterpret_cast<ReadWrapperFn>(s.readWrapper);
    g_real.writeFile = &::WriteFile;
    g_minVersion = s.minVersion;
    g_btFlag = s.btFlag;
    // code first (both call sites), then the import slots; a failure undoes what was written
    uint8_t readPatch[5]{0xE8}, writePatch[6]{0xE8, 0, 0, 0, 0, 0x90};
    const int32_t r1 = static_cast<int32_t>(relRead), r2 = static_cast<int32_t>(relWrite);
    memcpy(readPatch + 1, &r1, 4);
    memcpy(writePatch + 1, &r2, 4);
    uint8_t readOld[5], writeOld[6];
    memcpy(readOld, s.readCall, 5);
    memcpy(writeOld, s.writeCall, 6);
    if (!WriteCode(s.readCall, readPatch)) {
        FreeOwnCode(stubs);
        return Fail("could not write the pad reader's read call");
    }
    if (!WriteCode(s.writeCall, writePatch)) {
        WriteCode(s.readCall, readOld);
        FreeOwnCode(stubs);
        return Fail("could not write the output write's call");
    }
    void* const hooks[7] = {reinterpret_cast<void*>(&GetAttributesHook), reinterpret_cast<void*>(&GetPreparsedHook),
                            reinterpret_cast<void*>(&FreePreparsedHook), reinterpret_cast<void*>(&GetCapsHook),
                            reinterpret_cast<void*>(&GetValueCapsHook),  reinterpret_cast<void*>(&GetFeatureHook),
                            reinterpret_cast<void*>(&SetFeatureHook)};
    void* saved[7];
    for (int i = 0; i < 7; ++i) {
        saved[i] = *s.slots[i];
        if (!WritePointer(s.slots[i], hooks[i])) {
            for (int k = 0; k < i; ++k) WritePointer(s.slots[k], saved[k]);
            WriteCode(s.writeCall, writeOld);
            WriteCode(s.readCall, readOld);
            FreeOwnCode(stubs);
            return Fail("could not redirect the HID imports");
        }
    }
    g_readSite = s.readCall;
    g_writeSite = s.writeCall;
    g_stubs = stubs;
    g_installed = true;
    Log("[padbt] Sony pad library: read call exe+0x%llX, output write exe+0x%llX, DS4 check exe+0x%llX (minimum HID version "
        "%u), 7 HID imports: a DualShock 4 over Bluetooth is shown to it as a wired pad; installed",
        static_cast<unsigned long long>(s.readCall - Game().base), static_cast<unsigned long long>(s.writeCall - Game().base),
        static_cast<unsigned long long>(s.isDs4 - Game().base), s.minVersion);
    return true;
}

bool PadBluetoothState(PadBtSites* out)
{
    if (out) {
        out->readCall = g_readSite;
        out->writeCall = g_writeSite;
    }
    return g_installed;
}

void LogPadBluetoothStats()
{
    if (!g_installed) return;
    const uint64_t now[4] = {g_inCrcBad.load(), g_outFailed.load(), g_featFailed.load(), g_inOther.load()};
    if (memcmp(now, g_statsLogged, sizeof now) == 0) return;
    Log("[padbt] Bluetooth DS4: %llu input reports (%llu basic), %llu CRC errors, %llu other reports dropped; outputs %llu sent, "
        "%llu unchanged not resent, %llu refused; features %llu translated, %llu failed",
        static_cast<unsigned long long>(g_inReports.load()), static_cast<unsigned long long>(g_inBasic.load()),
        static_cast<unsigned long long>(now[0]), static_cast<unsigned long long>(now[3]),
        static_cast<unsigned long long>(g_outSent.load()), static_cast<unsigned long long>(g_outSame.load()),
        static_cast<unsigned long long>(now[1]), static_cast<unsigned long long>(g_featTranslated.load()),
        static_cast<unsigned long long>(now[2]));
    memcpy(g_statsLogged, now, sizeof now);
}

// ---- self-test access ----

void PadBtTestSetReal(const PadBtTestReal& r)
{
    g_real.getAttributes = reinterpret_cast<GetAttributesFn>(r.getAttributes);
    g_real.getPreparsed = reinterpret_cast<GetPreparsedFn>(r.getPreparsed);
    g_real.freePreparsed = reinterpret_cast<FreePreparsedFn>(r.freePreparsed);
    g_real.getCaps = reinterpret_cast<GetCapsFn>(r.getCaps);
    g_real.getValueCaps = reinterpret_cast<GetValueCapsFn>(r.getValueCaps);
    g_real.getFeature = reinterpret_cast<FeatureFn>(r.getFeature);
    g_real.setFeature = reinterpret_cast<FeatureFn>(r.setFeature);
    g_real.getSerial = reinterpret_cast<SerialFn>(r.getSerial);
    g_real.readWrapper = reinterpret_cast<ReadWrapperFn>(r.readWrapper);
    g_real.writeFile = reinterpret_cast<WriteFileFn>(r.writeFile);
    g_real.handleValid = r.handleValid;
}

int PadBtTestSlotOf(HANDLE h)
{
    AcquireSRWLockShared(&g_lock);
    int slot = -1;
    for (size_t i = 0; i < kMaxPads; ++i)
        if (h && g_pads[i].handle == h) slot = static_cast<int>(i);
    ReleaseSRWLockShared(&g_lock);
    return slot;
}

PadBtTestHooks PadBtTestGetHooks()
{
    PadBtTestHooks h;
    h.getAttributes = reinterpret_cast<void*>(&GetAttributesHook);
    h.getPreparsed = reinterpret_cast<void*>(&GetPreparsedHook);
    h.freePreparsed = reinterpret_cast<void*>(&FreePreparsedHook);
    h.getCaps = reinterpret_cast<void*>(&GetCapsHook);
    h.getValueCaps = reinterpret_cast<void*>(&GetValueCapsHook);
    h.getFeature = reinterpret_cast<void*>(&GetFeatureHook);
    h.setFeature = reinterpret_cast<void*>(&SetFeatureHook);
    h.read = reinterpret_cast<void*>(&ReadHook);
    h.write = reinterpret_cast<void*>(&WriteHook);
    return h;
}

void PadBtTestReset()
{
    AcquireSRWLockExclusive(&g_lock);
    for (Pad& p : g_pads) p = Pad{};
    for (Preparsed& e : g_preparsed) e = Preparsed{};
    ReleaseSRWLockExclusive(&g_lock);
    g_minVersion = 23;
}

}  // namespace opf
