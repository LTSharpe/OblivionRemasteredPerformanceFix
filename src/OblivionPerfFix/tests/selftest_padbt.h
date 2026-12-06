// PadBluetoothFix self-test (S-104), included by selftest.cpp: discovery on the mapped exe (build 19115871); the pure
// translations with built Bluetooth reports (valid and broken CRCs) against the wired layout, the calibration converted from
// a Bluetooth 0x05 built from the wired pad's own 0x02 (captured 2026-12-02) back to those exact bytes; the install (call
// sites and import slots); then the hooks, reached through the patched import slots and stubs, with fake HID functions for
// four devices: a Bluetooth DS4 (translated), a wired DS4, an Xbox pad and a Bluetooth DualSense (all passed through as
// they came).
#pragma once
namespace padbt {

using namespace opf;

constexpr uint16_t kInBt = 547, kOutBt = 547;
HANDLE const kBtDs4 = reinterpret_cast<HANDLE>(0x1001);
HANDLE const kUsbDs4 = reinterpret_cast<HANDLE>(0x1002);
HANDLE const kXbox = reinterpret_cast<HANDLE>(0x1003);
HANDLE const kBtDualSense = reinterpret_cast<HANDLE>(0x1004);
// the wired pad's calibration report 0x02 (S-104 probe, 2026-12-02)
const uint8_t kUsbCal[37] = {0x02, 0x0C, 0x00, 0x04, 0x00, 0x04, 0x00, 0xAE, 0x22, 0xE6, 0xDD, 0xA7, 0x22, 0x62, 0xDD, 0xBC, 0x22, 0xD3, 0xDC,
                             0x1C, 0x02, 0x1C, 0x02, 0xDC, 0x20, 0xE7, 0xDE, 0x65, 0x20, 0x6F, 0xE0, 0xA3, 0x1F, 0x82, 0xE1, 0x0C, 0x00};
const uint8_t kMac[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};  // made up

struct Fake {
    int getAttributes = 0, reads = 0, writes = 0, setFeatures = 0;
    std::vector<uint8_t> lastWrite, lastSet;
    HANDLE lastWriteHandle = nullptr, lastReadHandle = nullptr;
    const void* lastWritePtr = nullptr;
    uint32_t lastReadLen = 0;
    bool refuseSet = false;
} g_f;

struct Dev {
    uint16_t vid, pid, ver, in, out, feat;
};
bool IsExtraBt(HANDLE h)  // more Bluetooth DS4s for the full-table case
{
    const uintptr_t v = reinterpret_cast<uintptr_t>(h);
    return v >= 0x2001 && v <= 0x2009;
}
Dev DevOf(HANDLE h)
{
    if (h == kBtDs4 || IsExtraBt(h)) return {0x054C, 0x09CC, 0x0000, kInBt, kOutBt, 64};
    if (h == kUsbDs4) return {0x054C, 0x09CC, 0x0100, 64, 32, 64};
    if (h == kXbox) return {0x045E, 0x02FF, 0x0000, 16, 0, 0};
    return {0x054C, 0x0CE6, 0x0100, 78, 78, 64};
}
// preparsed data = the handle value + 0x10000
void* PpOf(HANDLE h) { return reinterpret_cast<uint8_t*>(h) + 0x10000; }
HANDLE HandleOf(void* pp) { return reinterpret_cast<HANDLE>(reinterpret_cast<uint8_t*>(pp) - 0x10000); }

struct Attr {
    uint32_t size;
    uint16_t vendor, product, version;
};
uint8_t FakeGetAttributes(HANDLE h, Attr* a)
{
    ++g_f.getAttributes;
    const Dev d = DevOf(h);
    a->vendor = d.vid;
    a->product = d.pid;
    a->version = d.ver;
    return 1;
}
uint8_t FakeGetPreparsed(HANDLE h, void** pp)
{
    *pp = PpOf(h);
    return 1;
}
uint8_t FakeFreePreparsed(void*) { return 1; }
uint32_t FakeGetCaps(void* pp, uint16_t* caps)
{
    const Dev d = DevOf(HandleOf(pp));
    memset(caps, 0, 64);
    caps[0] = 5;
    caps[1] = 1;
    caps[2] = d.in;
    caps[3] = d.out;
    caps[4] = d.feat;
    caps[30] = (HandleOf(pp) == kBtDs4 || IsExtraBt(HandleOf(pp))) ? 3 : 2;  // NumberFeatureValueCaps
    return 0x00110000;
}
void PutCaps(uint8_t* r, uint16_t page, uint8_t id, uint16_t usage, uint16_t count)
{
    memset(r, 0, 0x48);
    r[0] = static_cast<uint8_t>(page);
    r[1] = static_cast<uint8_t>(page >> 8);
    r[2] = id;
    r[18] = 8;
    r[20] = static_cast<uint8_t>(count);
    r[56] = static_cast<uint8_t>(usage);
}
uint32_t FakeGetValueCaps(int type, uint8_t* out, uint16_t* len, void* pp)
{
    if (type != 2) {
        *len = 0;
        return 0x00110000;
    }
    const HANDLE h = HandleOf(pp);
    const uint16_t n = (h == kBtDs4 || IsExtraBt(h)) ? 3 : 2;
    if (*len < n) return 0xC0110007;
    if (h == kBtDs4 || IsExtraBt(h)) {
        PutCaps(out, 0xFF00, 0x05, 0x31, 40);
        PutCaps(out + 0x48, 0xFF04, 0x06, 0x27, 0x34);
        PutCaps(out + 0x90, 0xFF00, 0x08, 0x32, 47);
    } else {
        PutCaps(out, 0xFF00, 0x02, 0x24, 36);
        PutCaps(out + 0x48, 0xFF80, 0xA3, 0x43, 0x30);
    }
    *len = n;
    return 0x00110000;
}
void BtCalibration(uint8_t out[64])  // the Bluetooth 0x05 a pad with kUsbCal's values sends (gyro words in Bluetooth order)
{
    memset(out, 0, 64);
    memcpy(out, kUsbCal, 37);
    out[0] = 0x05;
    const int order[6] = {0, 2, 4, 1, 3, 5};  // Bluetooth word w = wired word order[w]
    for (int w = 0; w < 6; ++w) memcpy(out + 7 + 2 * w, kUsbCal + 7 + 2 * order[w], 2);
    const uint32_t crc = PadBtCrc32(0xA3, out, 37);
    memcpy(out + 37, &crc, 4);
}
uint8_t FakeGetFeature(HANDLE h, uint8_t* b, uint32_t len)
{
    const uint8_t id = b[0];
    memset(b, 0, len);
    if (h == kBtDs4 && id == 0x05 && len >= 41) {
        uint8_t cal[64];
        BtCalibration(cal);
        memcpy(b, cal, 41);
        return 1;
    }
    if (h == kUsbDs4 && id == 0x02 && len >= 37) {
        memcpy(b, kUsbCal, 37);
        return 1;
    }
    if (id == 0xA3 && len >= 49) {
        b[0] = 0xA3;
        b[0x23] = 0xB4;
        b[0x24] = 0x01;
        return 1;
    }
    SetLastError(87);
    return 0;
}
uint8_t FakeSetFeature(HANDLE, uint8_t* b, uint32_t len)
{
    ++g_f.setFeatures;
    g_f.lastSet.assign(b, b + len);
    if (g_f.refuseSet) {
        SetLastError(87);
        return 0;
    }
    return 1;
}
uint8_t FakeGetSerial(HANDLE h, wchar_t* s, uint32_t)
{
    if (h != kBtDs4) return 0;
    wcscpy_s(s, 32, L"123456789abc");
    return 1;
}
void BtInput(uint8_t* r, uint8_t seq)  // a Bluetooth 0x11 report (547 bytes) with valid CRC
{
    memset(r, 0, kInBt);
    r[0] = 0x11;
    r[1] = 0xC0;
    for (int i = 3; i < 74; ++i) r[i] = static_cast<uint8_t>(i * 7 + seq);
    const uint32_t crc = PadBtCrc32(0xA1, r, 74);
    memcpy(r + 74, &crc, 4);
}
int32_t FakeRead(HANDLE h, uint8_t* buf, uint32_t len, uint32_t* got, char)
{
    ++g_f.reads;
    g_f.lastReadHandle = h;
    g_f.lastReadLen = len;
    if (h != kBtDs4) {
        memset(buf, 0x5A, 64);
        *got = 64;
        return 0;
    }
    if (len < 4u * kInBt) return -0x7FFEFFD5;  // 0x8001002B
    BtInput(buf, 1);
    BtInput(buf + kInBt, 2);
    buf[kInBt + 10] ^= 1;  // the second report's CRC no longer matches
    memset(buf + 2 * kInBt, 0, kInBt);
    buf[2 * kInBt] = 0x12;  // an audio report: dropped
    BtInput(buf + 3 * kInBt, 4);
    *got = 4u * kInBt;
    return 0;
}
bool FakeHandleValid(HANDLE h) { return h != reinterpret_cast<HANDLE>(0x2003); }  // 0x2003 was closed
BOOL WINAPI FakeWrite(HANDLE h, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED)
{
    ++g_f.writes;
    g_f.lastWriteHandle = h;
    g_f.lastWritePtr = data;
    g_f.lastWrite.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    if (written) *written = size;
    return TRUE;
}

inline void Pure()
{
    // CRC-32 with a seed byte: the standard check value of "123456789"
    const uint8_t digits[] = "23456789";
    Check(PadBtCrc32('1', digits, 8) == 0xCBF43926u, "padbt: CRC-32 of \"123456789\" (seed '1') = CBF43926");

    // input: 0x11 -> wired 0x01 (+2 shift), the 12-02 Bluetooth sample's head, broken CRC, basic 0x01, other ids
    uint8_t bt[kInBt], usb[64];
    BtInput(bt, 9);
    Check(PadBtDs4InputToUsb(bt, kInBt, usb) == 1 && usb[0] == 0x01 && memcmp(usb + 1, bt + 3, 63) == 0,
          "padbt: Bluetooth 0x11 -> wired 0x01, bytes 1..63 = Bluetooth 3..65");
    {
        static const uint8_t head[] = {0x11, 0xC0, 0x00, 0x81, 0x81, 0x84, 0x7E, 0x08, 0x00, 0x34, 0x00, 0x00, 0x54, 0x13};
        uint8_t r[kInBt]{};
        memcpy(r, head, sizeof head);
        const uint32_t crc = PadBtCrc32(0xA1, r, 74);
        memcpy(r + 74, &crc, 4);
        static const uint8_t want[] = {0x01, 0x81, 0x81, 0x84, 0x7E, 0x08, 0x00, 0x34, 0x00, 0x00, 0x54, 0x13};
        Check(PadBtDs4InputToUsb(r, kInBt, usb) == 1 && memcmp(usb, want, sizeof want) == 0,
              "padbt: the pad's own Bluetooth report head (12-02) -> sticks 81 81 84 7E, d-pad neutral 08, counter, timestamp");
    }
    bt[40] ^= 0x80;
    Check(PadBtDs4InputToUsb(bt, kInBt, usb) == 0, "padbt: a 0x11 report with a broken CRC is dropped");
    {
        uint8_t basic[kInBt]{0x01, 0x80, 0x7F, 0x80, 0x80, 0x28, 0x01, 0x04, 0x10, 0x00};
        memset(usb, 0xEE, sizeof usb);
        Check(PadBtDs4InputToUsb(basic, kInBt, usb) == 2 && memcmp(usb, basic, 10) == 0 && usb[10] == 0 && usb[63] == 0 &&
                  usb[35] == 0x80 && usb[39] == 0x80 && usb[34] == 0 && usb[36] == 0,
              "padbt: a basic Bluetooth 0x01 report -> its 10 bytes, no finger on the touch pad (bytes 35 / 39 bit 7), the rest zero");
        basic[0] = 0x12;
        Check(PadBtDs4InputToUsb(basic, kInBt, usb) == -1, "padbt: other report ids are dropped");
    }

    // output: wired 0x05 -> Bluetooth 0x11 (the library's own header 11 C0 00, CRC seed 0xA2, 547-byte buffer)
    uint8_t out05[32]{0x05, 0xFF, 0x04, 0x00, 0x10, 0x20, 0x00, 0x00, 0xFF, 0x0A, 0x14};
    uint8_t o[kOutBt];
    memset(o, 0xEE, sizeof o);
    const bool okOut = PadBtDs4OutputToBt(out05, sizeof out05, o, sizeof o);
    bool zero = true;
    for (size_t i = 78; i < sizeof o; ++i) zero = zero && o[i] == 0;
    Check(okOut && o[0] == 0x11 && o[1] == 0xC0 && o[2] == 0 && memcmp(o + 3, out05 + 1, 31) == 0 && o[34] == 0 &&
              PadBtCrc32(0xA2, o, 74) == *reinterpret_cast<const uint32_t*>(o + 74) && zero,
          "padbt: wired 0x05 output -> Bluetooth 11 C0 00 + bytes 1..31, CRC at 74, the rest of 547 zero");
    out05[0] = 0x02;
    Check(!PadBtDs4OutputToBt(out05, sizeof out05, o, sizeof o), "padbt: an output that is not 0x05 is not translated");

    // calibration: Bluetooth 0x05 (built from the wired pad's 0x02) -> exactly the wired bytes; broken CRC refused
    uint8_t cal[64], u37[37];
    BtCalibration(cal);
    Check(PadBtDs4CalibrationToUsb(cal, 64, u37, true) && memcmp(u37, kUsbCal, 37) == 0,
          "padbt: Bluetooth calibration 0x05 -> the wired pad's 0x02, byte for byte (gyro words reordered)");
    cal[20] ^= 1;
    Check(!PadBtDs4CalibrationToUsb(cal, 64, u37, true), "padbt: a calibration with a broken CRC is refused");

    // pairing report: the address lowest byte first
    uint8_t pr[16];
    PadBtDs4PairingReport(kMac, pr);
    Check(pr[0] == 0x12 && pr[1] == 0xBC && pr[6] == 0x12 && pr[7] == 0x08 && pr[8] == 0x25 && pr[15] == 0,
          "padbt: pairing report 0x12 = the address reversed, then 08 25");

    // value caps: the Bluetooth firmware report 0x06 removed, the wired 0xA3 added once
    PadValueCaps in[3], outc[4];
    PutCaps(in[0].raw, 0xFF00, 0x05, 0x31, 40);
    PutCaps(in[1].raw, 0xFF04, 0x06, 0x27, 0x34);
    PutCaps(in[2].raw, 0xFF00, 0x08, 0x32, 47);
    const size_t m = PadBtFilterFeatureValueCaps(in, 3, outc, 4);
    Check(m == 3 && outc[0].raw[2] == 0x05 && outc[1].raw[2] == 0x08 && outc[2].raw[2] == 0xA3 && outc[2].raw[0] == 0x80 &&
              outc[2].raw[1] == 0xFF && outc[2].raw[20] == 0x30 && outc[2].raw[56] == 0x43,
          "padbt: feature caps without report 0x06, with the wired firmware report 0xA3 (FF80, usage 43, 48 bytes)");
    PutCaps(in[1].raw, 0xFF80, 0xA3, 0x43, 0x30);
    Check(PadBtFilterFeatureValueCaps(in, 3, outc, 4) == 3 && outc[1].raw[2] == 0xA3,
          "padbt: caps that already list 0xA3 are kept as they are");
}

inline void Run(const GameModule& game)
{
    Pure();

    PadBtSites s{};
    const bool found = PadBtDiscover(game, &s);
    Check(found && s.readCall == game.base + 0x6AFACBF && s.readWrapper == game.base + 0x6AFDFA0 &&
              s.writeCall == game.base + 0x6AF8122 && s.isDs4 == game.base + 0x6AF6BC0 && s.minVersion == 23 &&
              s.btFlag == reinterpret_cast<const uint32_t*>(game.base + 0x94DFE38),
          "padbt: read call exe+0x6AFACBF -> wrapper exe+0x6AFDFA0, WriteFile call exe+0x6AF8122, DS4 check exe+0x6AF6BC0 (23), "
          "flag exe+0x94DFE38");
    if (!found) return;
    bool slots = true;
    for (void** p : s.slots) slots = slots && p;
    Check(slots, "padbt: the 8 HID.DLL import slots");

    Check(InstallPadBluetoothFix(true) && PadBluetoothState(nullptr), "padbt: PadBluetoothFix installed");
    const int32_t relRead = *reinterpret_cast<const int32_t*>(s.readCall + 1);
    const uint8_t* stubRead = s.readCall + 5 + relRead;
    const int32_t relWrite = *reinterpret_cast<const int32_t*>(s.writeCall + 1);
    const uint8_t* stubWrite = s.writeCall + 5 + relWrite;
    const PadBtTestHooks hk = PadBtTestGetHooks();
    Check(s.readCall[0] == 0xE8 && stubRead[0] == 0xFF && stubRead[1] == 0x25 &&
              *reinterpret_cast<void* const*>(stubRead + 6) == hk.read && s.writeCall[0] == 0xE8 && s.writeCall[5] == 0x90 &&
              *reinterpret_cast<void* const*>(stubWrite + 6) == hk.write && *s.slots[0] == hk.getAttributes &&
              *s.slots[3] == hk.getCaps && *s.slots[6] == hk.setFeature && *s.slots[7] != hk.getAttributes,
          "padbt: read and write calls -> stubs -> our hooks, 7 HID imports -> our hooks (serial string not hooked)");

    PadBtTestReset();
    PadBtTestSetReal({reinterpret_cast<void*>(&FakeGetAttributes), reinterpret_cast<void*>(&FakeGetPreparsed),
                      reinterpret_cast<void*>(&FakeFreePreparsed), reinterpret_cast<void*>(&FakeGetCaps),
                      reinterpret_cast<void*>(&FakeGetValueCaps), reinterpret_cast<void*>(&FakeGetFeature),
                      reinterpret_cast<void*>(&FakeSetFeature), reinterpret_cast<void*>(&FakeGetSerial),
                      reinterpret_cast<void*>(&FakeRead), reinterpret_cast<void*>(&FakeWrite), &FakeHandleValid});
    using AttrFn = uint8_t (*)(HANDLE, Attr*);
    using PpFn = uint8_t (*)(HANDLE, void**);
    using FreeFn = uint8_t (*)(void*);
    using CapsFn = uint32_t (*)(void*, uint16_t*);
    using VcFn = uint32_t (*)(int, uint8_t*, uint16_t*, void*);
    using FeatFn = uint8_t (*)(HANDLE, uint8_t*, uint32_t);
    using ReadFn = int32_t (*)(HANDLE, uint8_t*, uint32_t, uint32_t*, char);
    using WriteFn = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
    const auto attr = reinterpret_cast<AttrFn>(*s.slots[0]);
    const auto prep = reinterpret_cast<PpFn>(*s.slots[1]);
    const auto freep = reinterpret_cast<FreeFn>(*s.slots[2]);
    const auto caps = reinterpret_cast<CapsFn>(*s.slots[3]);
    const auto vcaps = reinterpret_cast<VcFn>(*s.slots[4]);
    const auto getf = reinterpret_cast<FeatFn>(*s.slots[5]);
    const auto setf = reinterpret_cast<FeatFn>(*s.slots[6]);
    const auto read = reinterpret_cast<ReadFn>(*reinterpret_cast<void* const*>(stubRead + 6));
    const auto write = reinterpret_cast<WriteFn>(*reinterpret_cast<void* const*>(stubWrite + 6));

    // the library's enumeration: attributes of every device
    Attr a{12};
    Check(attr(kBtDs4, &a) && a.vendor == 0x054C && a.product == 0x09CC && a.version == 0x0100 &&
              LogContains("[padbt] DualShock 4 054C:09CC over Bluetooth (input report 547, output 547, feature 64 bytes; HID "
                          "version 0x0000 -> 0x0100; address from the pad)"),
          "padbt: a Bluetooth DS4 is recognised (version raised to the wired 0x0100, address from its serial string)");
    Attr u{12}, x{12}, d{12};
    Check(attr(kUsbDs4, &u) && u.version == 0x0100 && attr(kXbox, &x) && x.vendor == 0x045E && x.version == 0 &&
              attr(kBtDualSense, &d) && d.product == 0x0CE6 && d.version == 0x0100 &&
              LogContains("[padbt] DualSense 054C:0CE6 over Bluetooth (input report 78 bytes): left to the pad library's own Bluetooth path"),
          "padbt: wired DS4, Xbox pad and Bluetooth DualSense attributes unchanged");

    // caps and value caps: wired lengths for the Bluetooth DS4 only
    void *ppBt = nullptr, *ppUsb = nullptr, *ppDs = nullptr;
    uint16_t c[32], cu[32], cd[32], want[32];
    Check(prep(kBtDs4, &ppBt) && caps(ppBt, c) == 0x00110000 && c[2] == 64 && c[3] == 32 && c[4] == 64 && c[30] == 4,
          "padbt: Bluetooth DS4 caps = wired input 64, output 32 (feature 64; one more feature value cap)");
    FakeGetCaps(PpOf(kUsbDs4), want);
    Check(prep(kUsbDs4, &ppUsb) && caps(ppUsb, cu) == 0x00110000 && memcmp(cu, want, 64) == 0 && prep(kBtDualSense, &ppDs) &&
              caps(ppDs, cd) == 0x00110000 && cd[2] == 78 && cd[3] == 78,
          "padbt: wired DS4 and Bluetooth DualSense caps unchanged");
    uint8_t vc[0x48 * 8];
    uint16_t n = c[30];
    Check(vcaps(2, vc, &n, ppBt) == 0x00110000 && n == 3 && vc[2] == 0x05 && vc[0x48 + 2] == 0x08 && vc[0x90 + 2] == 0xA3,
          "padbt: Bluetooth DS4 feature caps: 0x06 gone, 0xA3 there (the library's probe now answers 'wired')");
    uint8_t vcu[0x48 * 4]{}, vcw[0x48 * 4]{};
    uint16_t nu = 2, nw = 2;
    FakeGetValueCaps(2, vcw, &nw, ppUsb);
    Check(vcaps(2, vcu, &nu, ppUsb) == 0x00110000 && nu == 2 && memcmp(vcu, vcw, 0x48 * 2) == 0,
          "padbt: wired DS4 feature caps unchanged");

    // feature reports
    uint8_t f[64]{0x02};
    Check(getf(kBtDs4, f, 37) && memcmp(f, kUsbCal, 37) == 0, "padbt: calibration 0x02 for the Bluetooth DS4 = its 0x05 in wired form");
    uint8_t fu[64]{0x02};
    Check(getf(kUsbDs4, fu, 37) && memcmp(fu, kUsbCal, 37) == 0, "padbt: the wired DS4's 0x02 passed through");
    uint8_t p12[16]{0x12};
    Check(getf(kBtDs4, p12, 16) && p12[0] == 0x12 && p12[1] == 0xBC && p12[2] == 0x9A && p12[6] == 0x12,
          "padbt: pairing report 0x12 for the Bluetooth DS4 from its address (serial string)");
    uint8_t a3[49]{0xA3};
    Check(getf(kBtDs4, a3, 49) && a3[0] == 0xA3 && a3[0x23] == 0xB4, "padbt: firmware report 0xA3 passed through");
    uint8_t s14[17]{0x14, 0x02};
    g_f = Fake{};
    Check(setf(kBtDs4, s14, 17) && g_f.setFeatures == 0,
          "padbt: set-up 0x14 for the Bluetooth DS4 not sent (its Bluetooth form 0x08 dropped the link), reported done");
    uint8_t s13[23]{0x13, 0x11, 0x22};
    Check(setf(kBtDs4, s13, 23) && g_f.setFeatures == 1 && g_f.lastSet.size() == 23 && memcmp(g_f.lastSet.data(), s13, 23) == 0,
          "padbt: another feature id (0x13) for the Bluetooth DS4 passed through as it came");
    HANDLE const unknown = reinterpret_cast<HANDLE>(0x1777);
    uint8_t sx[9]{0x14, 0x02, 0x33};
    Check(setf(unknown, sx, 9) && g_f.setFeatures == 2 && g_f.lastSet.size() == 9 && memcmp(g_f.lastSet.data(), sx, 9) == 0,
          "padbt: SetFeature on an unknown handle passed through as it came (even 0x14)");
    g_f.refuseSet = true;
    Check(!setf(kBtDs4, s13, 23) && g_f.setFeatures == 3 && GetLastError() == 87,
          "padbt: a refused other id on the Bluetooth DS4 passed on as a failure");
    Check(!setf(unknown, sx, 9) && g_f.setFeatures == 4, "padbt: a refused call on an unknown handle passed on as a failure");
    Check(!setf(kUsbDs4, s14, 17) && g_f.lastSet.size() == 17 && g_f.lastSet[0] == 0x14,
          "padbt: the wired DS4's 0x14 passed through as it came (and its failure too)");
    g_f.refuseSet = false;

    // input: four Bluetooth reports -> two wired ones (one CRC error, one audio report dropped)
    uint8_t buf[0x800];
    uint32_t got = 0;
    g_f = Fake{};
    uint8_t r1[kInBt], r4[kInBt];
    BtInput(r1, 1);
    BtInput(r4, 4);
    Check(read(kBtDs4, buf, sizeof buf, &got, 0) == 0 && g_f.reads == 1 && g_f.lastReadLen == 32u * kInBt && got == 128 &&
              buf[0] == 0x01 && memcmp(buf + 1, r1 + 3, 63) == 0 && buf[64] == 0x01 && memcmp(buf + 65, r4 + 3, 63) == 0,
          "padbt: a read for the Bluetooth DS4: 547-byte reports -> 64-byte wired reports (bad CRC and other ids dropped)");
    got = 0;
    Check(read(kUsbDs4, buf, sizeof buf, &got, 0) == 0 && g_f.lastReadHandle == kUsbDs4 && g_f.lastReadLen == sizeof buf &&
              got == 64 && buf[0] == 0x5A,
          "padbt: a read for the wired DS4 passed through as it came");

    // output: wired 0x05 -> Bluetooth 0x11 547 bytes; an unchanged report within a second is not sent again
    uint8_t o05[32]{0x05, 0xF7, 0x04, 0x00, 0x40, 0x80, 0x00, 0x20, 0xFF};
    DWORD w = 0;
    OVERLAPPED ov{};
    g_f = Fake{};
    Check(write(kBtDs4, o05, 32, &w, &ov) && w == 32 && g_f.writes == 1 && g_f.lastWrite.size() == kOutBt &&
              g_f.lastWrite[0] == 0x11 && g_f.lastWrite[1] == 0xC0 && memcmp(&g_f.lastWrite[3], o05 + 1, 31) == 0 &&
              PadBtCrc32(0xA2, g_f.lastWrite.data(), 74) == *reinterpret_cast<const uint32_t*>(&g_f.lastWrite[74]),
          "padbt: rumble / light bar for the Bluetooth DS4 sent as Bluetooth 0x11 (547 bytes, CRC)");
    Check(write(kBtDs4, o05, 32, &w, &ov) && w == 32 && g_f.writes == 1, "padbt: an unchanged output is not sent again at once");
    o05[4] = 0;
    Check(write(kBtDs4, o05, 32, &w, &ov) && g_f.writes == 2 && g_f.lastWrite[6] == 0, "padbt: a changed output is sent");
    Check(write(kUsbDs4, o05, 32, &w, &ov) && g_f.writes == 3 && g_f.lastWriteHandle == kUsbDs4 && g_f.lastWritePtr == o05 &&
              g_f.lastWrite.size() == 32,
          "padbt: the wired DS4's output passed through as it came");

    // a new connection (the library opens the device again: attributes asked again) is registered afresh: no output remembered
    Attr again{12};
    Check(attr(kBtDs4, &again) && write(kBtDs4, o05, 32, &w, &ov) && g_f.writes == 4 && g_f.lastWriteHandle == kBtDs4,
          "padbt: after a new connection the same output is sent again (nothing remembered from the old one)");
    freep(ppBt);
    freep(ppUsb);
    freep(ppDs);

    // a full pad table (8): a closed handle is given up first, else the least recently read pad; a live pad that reads stays
    PadBtTestReset();
    Attr e{12};
    attr(kBtDs4, &e);
    for (uintptr_t v = 0x2001; v <= 0x2007; ++v) attr(reinterpret_cast<HANDLE>(v), &e);
    const bool full = PadBtTestSlotOf(kBtDs4) >= 0 && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2007)) >= 0;
    got = 0;
    read(kBtDs4, buf, sizeof buf, &got, 0);  // the live pad reads
    attr(reinterpret_cast<HANDLE>(0x2008), &e);
    Check(full && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2008)) >= 0 && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2003)) < 0 &&
              PadBtTestSlotOf(kBtDs4) >= 0 && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2001)) >= 0 &&
              LogContains("(a stale entry of the pad table given up)"),
          "padbt: full table: the closed handle's entry is given up, the live pads stay");
    attr(reinterpret_cast<HANDLE>(0x2009), &e);
    Check(PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2009)) >= 0 && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2001)) < 0 &&
              PadBtTestSlotOf(kBtDs4) >= 0 && PadBtTestSlotOf(reinterpret_cast<HANDLE>(0x2002)) >= 0,
          "padbt: full table, all open: the least recently read pad is given up, the pad that reads stays");

    // an untracked handle
    PadBtTestReset();
    got = 0;
    g_f = Fake{};
    Check(read(kBtDs4, buf, sizeof buf, &got, 0) != 0 && g_f.lastReadLen == sizeof buf,
          "padbt: an untracked handle's read passes through as it came");
}

}  // namespace padbt
