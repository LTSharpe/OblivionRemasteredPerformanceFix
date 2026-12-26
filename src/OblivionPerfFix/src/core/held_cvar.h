// One console variable of the game held at our value while a key is on (game thread only; the caller guards with SEH).
// The rules of FoliageDetailTrim: it is set at its own priority (never raised), only while it reads the game's own value;
// the value and priority replaced are remembered and put back exactly, and only while the variable still holds ours at that
// priority. A value above the Engine.ini priority or another value than the game's is somebody's choice: left alone. When the
// game's settings are applied again (a change in the menu puts its value back) it is set again.
#pragma once
#include "common.h"

#include <cmath>
#include <cstdint>
#include <cwchar>

namespace opf {

struct HeldCvar {
    // EConsoleVariableFlags (UE 5.3): the priority is the top byte (4 = Engine.ini [SystemSettings]); RenderThreadSafe 0x20
    static constexpr uint32_t kPriorityMask = 0xFF000000u, kEngineIniPriority = 0x04000000u, kRenderThreadSafe = 0x20u;
    static constexpr int kMaxFailures = 3;

    const wchar_t* name;
    const char* tag;            // the log's [tag]
    double stock;               // the game's value: anything else is left alone
    bool isFloat;
    bool renderThreadSafe;      // the flag the registration sets (layout check)

    void* c = nullptr;
    bool ours = false;
    bool dead = false;          // does not look as expected: never touched
    double target = 0, replaced = 0;
    uint32_t priority = 0;      // of the value replaced (ours is set at the same one)
    int failures = 0;
    bool leftAlone = false;     // the last look found somebody else's value
    double leftAloneValue = 0;  // ... which one was logged
    uint32_t leftAlonePriority = 0;
    unsigned sets = 0;

    static void** Table(void* o) { return *static_cast<void***>(o); }
    uint32_t Flags() const { return reinterpret_cast<uint32_t (*)(void*)>(Table(c)[0x18 / 8])(c); }
    double Value() const
    {
        return isFloat ? static_cast<double>(reinterpret_cast<float (*)(void*)>(Table(c)[0x98 / 8])(c))
                       : static_cast<double>(reinterpret_cast<int32_t (*)(void*)>(Table(c)[0x90 / 8])(c));
    }
    void Write(double v, uint32_t pri)
    {
        wchar_t text[32];
        if (isFloat) swprintf(text, 32, L"%.9g", v);
        else swprintf(text, 32, L"%d", static_cast<int>(v));
        reinterpret_cast<void (*)(void*, const wchar_t*, uint32_t)>(Table(c)[0x80 / 8])(c, text, pri);
        ++sets;
    }
    static bool Same(double a, double b) { return std::fabs(a - b) < 1e-6; }

    // True once the variable is known. `manager`: the console manager object.
    bool Find(void* manager)
    {
        if (c) return true;
        if (dead || !manager) return false;
        void* const found = reinterpret_cast<void* (*)(void*, const wchar_t*, bool)>(Table(manager)[0xB8 / 8])(manager, name, false);
        if (!found) return false;
        c = found;
        const uint32_t flags = Flags();
        const double v = Value();
        if (((flags & kRenderThreadSafe) != 0) != renderThreadSafe || !std::isfinite(v) || std::fabs(v) > 1e6) {
            Log("[%s] %ls (flags %08X, %g) does not look as expected: left alone", tag, name, flags, v);
            c = nullptr;
            dead = true;
            return false;
        }
        Log("[%s] found %ls = %g (priority %u)", tag, name, v, flags >> 24);
        return true;
    }


    // Hold it at `value` (want) or let the game have its own again. quiet: no log line for this change (it is one of many).
    // Returns true while the variable holds our value.
    bool Step(bool want, double value, bool quiet = false)
    {
        if (!c) return false;
        const uint32_t pri = Flags() & kPriorityMask;
        const double now = Value();
        const double held = target;
        if (ours && (!Same(now, held) || pri != priority)) ours = false;  // the game's settings or somebody else set it since
        if (!want) {
            if (ours) {
                ours = false;
                Write(replaced, priority);
                if (!quiet) Log("[%s] %ls put back to %g", tag, name, replaced);
            }
            leftAlone = false;
            return false;
        }
        if (ours) {
            if (Same(target, value)) return true;
            Write(value, priority);
            if (!Same(Value(), value)) {  // no effect: ours no longer
                ours = false;
                return false;
            }
            target = value;
            return true;
        }
        if (failures >= kMaxFailures) return false;
        if (pri > kEngineIniPriority || !Same(now, stock)) {
            if (!leftAlone || !Same(now, leftAloneValue) || pri != leftAlonePriority) {
                Log("[%s] %ls is %g at priority %u, not the game's %g: left alone", tag, name, now, pri >> 24, stock);
                leftAloneValue = now;
                leftAlonePriority = pri;
            }
            leftAlone = true;
            return false;
        }
        leftAlone = false;
        replaced = now;
        priority = pri;
        Write(value, pri);
        const bool took = Same(Value(), value);
        if (!took) {
            if (++failures >= kMaxFailures)
                Log("[%s] %ls: setting it has no effect (reads %g, priority %u): not tried again", tag, name, Value(), pri >> 24);
            return false;
        }
        ours = true;
        target = value;
        if (!quiet) Log("[%s] %ls %g -> %g (priority %u kept)", tag, name, replaced, value, pri >> 24);
        return true;
    }
};

}  // namespace opf
