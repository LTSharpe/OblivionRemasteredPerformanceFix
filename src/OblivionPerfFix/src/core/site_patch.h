// Small helpers for hooks at one instruction of the game: a stub near the game's code, a call or a jump to it.
#pragma once
#include "common.h"

#include <cstring>
#include <initializer_list>

namespace opf {

struct StubWriter {
    uint8_t code[256] = {};
    size_t n = 0;
    void B(std::initializer_list<uint8_t> b) { for (const uint8_t x : b) if (n < sizeof code) code[n++] = x; }
    void Q(const void* p) { const auto v = reinterpret_cast<uint64_t>(p); for (int i = 0; i < 8; ++i) B({static_cast<uint8_t>(v >> (8 * i))}); }
    void Jump(const void* to) { B({0xFF, 0x25, 0, 0, 0, 0}); Q(to); }  // no register changed
    size_t Short(uint8_t opcode) { B({opcode, 0}); return n; }         // a short forward jump, filled in by Here
    void Here(size_t from) { code[from - 1] = static_cast<uint8_t>(n - from); }
};

// The stub's code in executable memory within reach of the game, or nullptr.
inline uint8_t* MakeStub(const StubWriter& w)
{
    if (w.n >= sizeof w.code) return nullptr;
    uint8_t* const p = AllocNearGame(sizeof w.code);
    if (!p) return nullptr;
    memcpy(p, w.code, w.n);
    DWORD old;
    if (!VirtualProtect(p, sizeof w.code, PAGE_EXECUTE_READ, &old)) { FreeOwnCode(p); return nullptr; }
    FlushInstructionCache(GetCurrentProcess(), p, sizeof w.code);
    return p;
}

// Writes a 5-byte call (0xE8) or jump (0xE9) to the stub.
inline bool PointSite(uint8_t* site, uint8_t opcode, const uint8_t* stub)
{
    const int64_t rel = stub - (site + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t patch[5] = {opcode};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    return WriteCode(site, patch);
}

// The one place where a pattern matches in a section, or nullptr.
inline uint8_t* OneMatch(const Section& s, const char* pattern)
{
    const auto hits = FindAll(s, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] : nullptr;
}

}  // namespace opf
