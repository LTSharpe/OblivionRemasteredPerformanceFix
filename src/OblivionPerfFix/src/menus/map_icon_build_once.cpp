// MapIconBuildOnce (worker mapbuild4 2026-12-13; S-051 map open; lever L3 of the map-open design, built as tile
// re-use): the old engine makes the world map's marker tiles once per map open instead of three times.
//
// Opening the map runs the old engine's interface update (build 19115871 exe+0x65D74D0, the old-engine thread). Its
// open-player-menu block calls, in this order: the map's on-show refresh (exe+0x66FB900 > 0x656B460 > 0x65637A0), the page
// switch Set_Map_Page (exe+0x6563550, page 2 = world) and "update all player pages" (exe+0x656C200 > 0x656B460 >
// 0x65637A0). On the world page each of the three runs the marker build exe+0x6565BC0, which tears down every child of the
// marker parent tile ([menu+0xB0]: one tile per marker, quest target and player marker, made from the menu's
// map_world_icon template by exe+0x66F9590) and makes them all again, then posts the game thread its handlers (title,
// map position, the icon list; quest data when a quest is active). That is ~20 ms of old-engine work per build at 363
// markers (our profile of the map open; template instantiation 52 %, the teardown 20 %, the trait sets 10 %).
//
// What runs between the three builds inside the one interface-update call is fixed code (read 2026-12-13): trait sets on
// other tiles of the menu (page number, visibility, the interface manager's menu id), the show / hide calls of the player
// menus, two UI sounds, the menu-stack slot writes and the player's animation refresh (exe+0x65F5F10). No world update,
// script, time step or input runs there, and nothing touches the marker parent's children. So build 2 and build 3 make
// the same tiles with the same values as build 1.
//
// With the key on, build 2 and build 3 keep build 1's marker tiles: the teardown loop and its list clear are skipped, and
// each map_world_icon template call returns the tile build 1 got from the same call (same sequence index, same parent,
// same template name, same menu). Everything else in the build runs as stock: every trait set and name write on the
// tiles (they write the values the tiles already hold), the marker list, the menu fields, and every post to the game thread
// (the icon list's IconAddress then names build 1's tiles, which stay alive; the game thread's map code compares lists
// without IconAddress). EQUIVALENT, not identical: the tiles are build 1's objects instead of new ones with equal
// contents; nothing holds a marker tile across a stock rebuild (each build destroys the previous one's tiles).
//
// Guards (all O(1) per build, plus one walk of the children after build 1): the window is one interface-update call (an
// entry detour counts calls; anything kept is dropped at its entry and exit), only builds made inside one of the three
// block calls take part (four call sites redirected), build 1 must leave exactly one child per template call in call
// order (else nothing is kept: a menu file or template mod that makes more tiles keeps the stock path), and a later build
// re-uses only when the same menu, the same parent and the same child count, first and last child are found. A template
// call that does not match the kept sequence (other parent, template name, flag, or more calls), fewer calls than kept, or
// a changed child list at the end make that build fall back: the build is run again as stock (all children torn down and
// made anew, its posts sent once more) and one log line names the open. Any build outside the block drops what is kept.
// The fourth build (phase b, worker mapfourth 2026-12-14, map-open design section 5.1): the game thread's UpdatePage
// command (VMapMenuHandlers::UpdatePage exe+0x656D880 > exe+0x65633B0, page 2 > the build at exe+0x65634ED) runs the build
// once more one old-engine frame after the open block. With the key on, the record of the block's builds outlives the
// interface update and serves that build too, under more guards, because an old-engine frame (menu-mode scripts, the game
// thread's commands) lies between:
//   - the record is used only by the thread that made it, only if made in the last 8 interface updates and 1 s, and only
//     once (the fourth build uses it or not, then it is dropped); a build outside ours on that thread, a new open's block
//     build (it records anew) and a mismatch end it too;
//   - before the re-use (in the teardown's decision): same menu, parent, child count, first and last child; the live child
//     list holds exactly the recorded tiles in their order; and a hash of every kept tile's subtree (name, child count, every
//     trait's id, number and text, the same of every descendant; the flag word apart) taken right after the block's last
//     build (its "all pages" call; only that build's record is kept for the fourth build: one hash per open) is unchanged,
//     so nothing but the build has written them since; and none of the interface manager's three tile pointers that a
//     tile's destructor clears (hover, focus, active) lies under the marker parent (stock's teardown would clear it; an
//     unknown interface manager refuses too), and no kept tile holds a non-zero picture size (see Derived below). The
//     record is never read through its own pointers before this walk of the list the build itself hands over, so a closed
//     menu (tiles freed) cannot be touched;
//   - during the re-use: each template call as in the block (parent, name, flag, menu, and now also the call site), and
//     the build's own trait writes on the marker tiles (every call of the two trait setters exe+0x66F55C0 / exe+0x66F5630
//     whose caller is the build and whose tile is a marker tile or its child; the template's own sets inside the
//     instantiation are not the build's) give the same sequence of (tile index, depth, child index, setter kind, trait id)
//     as the build that made the tiles. "The fourth build" is whichever page-2 build through exe+0x65633B0 comes first
//     (its four callers; normally UpdatePage's).
//     A trait the build writes only under a condition (template call 3 skips x/y for a marker without a position) would
//     otherwise stay from the earlier build where a fresh tile has the template's value. Any difference: the build runs
//     again as stock (the existing mid-build fallback). The sequence check applies to the block's re-using builds as well.
// So a re-used tile is "template instance + this build's trait sets", as a fresh one, except a template `rand` value (random
// either way). The fourth build's posts then name the kept tiles (IconAddress), which stay the menu's live tiles until the
// next stock build, as in the block.
//
// MapTileCarry (worker tilecarry 2026-12-14, map-open design section 5.2, user decision 2026-12-14: tiles carried across a close count
// as equivalent): the record's age limit (8 updates / 1 s) goes, so the tiles kept after one open's last build serve the next
// open's first block build (and the page builds in between), under the fourth build's full check above (same menu and parent,
// the live list part for part, the interface manager's tile pointers, no non-zero picture size, the tile hash taken right after
// our last build of them) and the same per-call template and write-sequence checks during the build. A refused or failing build
// runs as stock, as before. The old engine never frees these tiles at a close: the map's close only hides the menu (Menu::Hide
// exe+0x66F9BC0 through MapMenu's slot +0xB0 exe+0x6563350), the MapMenu lives on, and its marker tiles are freed only by the
// next build's teardown or by the menu's re-creation (exe+0x655E010: after the title menu, by ForcePreLoadMenus, or when missing; an in-game load keeps the menu), which gives a new menu or
// parent: refused (kNoMenu). Every page-update build (exe+0x65633B0) then records, hashes and keeps its tiles for the next
// build (re-used or stock); a block build re-uses an earlier update's record only through this check (never the plain one:
// Kept::page). A build that is not ours on the record's thread ends the record, as before. Nothing is held alive and no tile
// is read before the live-list walk has found the same tiles under the same parent. Lab 2 = verify the carried re-uses as
// mode 2 below (stock re-run, element compare; a changed hash logs the differing traits).
//
// Lab mode 2 (verify, review mapbuild4rev S3-1): a build that mode 1 re-uses (block or fourth) runs as in mode 1; then its
// marker tree is read (every tile in order: name, child count, flag word; every trait: id, number, text) and the same build is
// run again as stock (teardown, new tiles, its posts sent once more), the tree read again, and the two are compared element
// by element; the template call sequences, the trait-write sequences and the posted icon lists (every field of every record;
// the IconAddress text is counted apart: it must differ) are compared too. The stock re-run is what stays. A fourth build
// refused for a changed tile hash logs the first differing items against the tree read when the hash was taken.
//
// Ini [Fixes] MapIconBuildOnce: 0 = off (not installed), 1 = on (block and fourth build); lab 2 = verify, lab 3 = the block's
// builds only (the fourth stays stock). Installed at start-up only (a late load refuses with a log line), then live (a
// switch takes effect at the next interface update). When the fourth build's sites are not found, only the block's builds
// take part (one log line); a phase-b site that cannot be written is rolled back alone (phase a stays).
#include "common.h"

#include <intrin.h>
#include <map>

#include <atomic>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace opf {
namespace {

// ---- byte patterns (build 19115871 addresses in comments) ----
// The open-player-menu block's on-show refreshes (exe+0x65D9588): cmp edi,3EBh; jne; call stats; jmp; cmp edi,3EAh; jne;
// call inventory; jmp; cmp edi,3FEh; jne; call magic; jmp; cmp edi,3FFh; jne; call map (exe+0x65D95BD -> exe+0x66FB900);
// mov edx,0Fh
constexpr char kShowP[] =
    "81 FF EB 03 00 00 75 07 E8 ?? ?? ?? ?? EB ?? 81 FF EA 03 00 00 75 07 E8 ?? ?? ?? ?? EB ?? 81 FF FE 03 00 00 75 07 E8 ?? "
    "?? ?? ?? EB ?? 81 FF FF 03 00 00 75 05 E8 ?? ?? ?? ?? BA 0F 00 00 00";
constexpr size_t kShowSite = 0x35;
// The page switch (exe+0x65D96E0): mov ecx,[r15+98h]; shr ecx,1; xor r8d,r8d; test cl,1; mov rcx,rax; je; lea edx,[r8+2];
// call Set_Map_Page (exe+0x65D96F8); jmp; mov edx,4; call Set_Map_Page (exe+0x65D9704); jmp
constexpr char kPageP[] =
    "41 8B 8F 98 00 00 00 D1 E9 45 33 C0 F6 C1 01 48 8B C8 74 0B 41 8D 50 02 E8 ?? ?? ?? ?? EB ?? BA 04 00 00 00 E8 ?? ?? ?? ?? EB";
constexpr size_t kPageSite2 = 0x18, kPageSite4 = 0x24;
// "Update all player pages" (exe+0x65D9764): mov dword [r14+rax*4+178h],1; test ecx,ecx; jne; mov byte [r14+10h],3;
// call exe+0x656C200 (exe+0x65D9779); test edi,edi; jne
constexpr char kAllP[] = "41 C7 84 86 78 01 00 00 01 00 00 00 85 C9 75 05 41 C6 46 10 03 E8 ?? ?? ?? ?? 85 FF 75";
constexpr size_t kAllSite = 0x15;
// The interface update's start (exe+0x65D74D0): mov rax,rsp; mov [rax+10h],rbx (the 7 moved bytes); mov [rax+18h],rsi;
// mov [rax+20h],rdi; push rbp; push r12-r15; lea rbp,[rax-1E8h]; sub rsp,2C0h
constexpr char kUiFn[] =
    "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 54 41 55 41 56 41 57 48 8D A8 18 FE FF FF 48 81 EC C0 02 00 00";
constexpr uint8_t kUiOrig[7] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10};
// The marker build's call in Set_Map_Page (exe+0x656368A): cmp r15d,2; jne; call build (exe+0x6563690); jmp; cmp r15d,1
constexpr char kBuildPageP[] = "41 83 FF 02 75 07 E8 ?? ?? ?? ?? EB ?? 41 83 FF 01";
// ... and in Update_Current_Page exe+0x65637A0 (exe+0x656389A): cmp r14d,2; jne; call build (exe+0x65638A0); jmp; cmp r14d,1
constexpr char kBuildCurP[] = "41 83 FE 02 75 07 E8 ?? ?? ?? ?? EB ?? 41 83 FE 01";
constexpr size_t kBuildSite = 6;
// The marker build's start (exe+0x6565BC0)
constexpr char kBuildFn[] = "48 8B C4 48 89 58 08 48 89 70 10 48 89 78 18 55 41 54 41 55 41 56 41 57 48 8D A8 E8 F9 FF FF";
// The teardown (exe+0x65661BC): mov rax,[r15+0B0h]; mov rbx,[rax+68h]; test rbx,rbx (+7, the 7 replaced bytes); je; nop;
// lea rax,[rbx+10h]; mov rbx,[rbx]; mov rcx,[rax]; test rcx,rcx; je; mov rax,[rcx]; mov edx,1; call [rax] (deleting
// destructor); test rbx,rbx; jne; mov rcx,[r15+0B0h]; add rcx,60h; call list clear (+0x3D); mov rax,[r15+158h] (+0x42 resume)
constexpr char kTearP[] =
    "49 8B 87 B0 00 00 00 48 8B 58 68 48 85 DB 74 ?? 0F 1F 40 00 48 8D 43 10 48 8B 1B 48 8B 08 48 85 C9 74 ?? 48 8B 01 BA 01 "
    "00 00 00 FF 10 48 85 DB 75 ?? 49 8B 8F B0 00 00 00 48 83 C1 60 E8 ?? ?? ?? ?? 49 8B 87 58 01 00 00";
constexpr size_t kTearSite = 7, kTearResume = 0x42;
constexpr uint8_t kTearOrig[7] = {0x48, 0x8B, 0x58, 0x68, 0x48, 0x85, 0xDB};
// The four template calls (exe+0x6566271, 0x65669FD, 0x6566D02, 0x65673D1): xor r9d,r9d; lea r8,"map_world_icon";
// mov rdx,[r15+0B0h]; mov rcx,r15; call exe+0x66F9590
constexpr char kInstP[] = "45 33 C9 4C 8D 05 ?? ?? ?? ?? 49 8B 97 B0 00 00 00 49 8B CF E8 ?? ?? ?? ??";
constexpr size_t kInstName = 3, kInstSite = 0x14;
constexpr char kInstFn[] = "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 20 49 8B F0 4C 8B F2";  // exe+0x66F9590
// The icon list's post (exe+0x65679F1): lea rdx,[rbp-58h]; lea rcx,[rsp+78h]; call copy; mov rbx,rax; mov edi,[id];
// call queue; mov rcx,rax; mov [rsp+30h],rbx; mov dword [rsp+28h],2; lea rax,handler; mov [rsp+20h],rax;
// lea r9,"UpdateMapIconsHandler" (+0x38); mov r8d,edi; mov rdx,[r15+10h]; call post (+0x46, exe+0x6567A37)
constexpr char kPostP[] =
    "48 8D 55 A8 48 8D 4C 24 78 E8 ?? ?? ?? ?? 48 8B D8 8B 3D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 48 89 5C 24 30 C7 44 24 28 "
    "02 00 00 00 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 0D ?? ?? ?? ?? 44 8B C7 49 8B 57 10 E8 ?? ?? ?? ??";
constexpr size_t kPostName = 0x38, kPostSite = 0x46;
// The called functions' starts (checked with MatchesAtCallable: we only call them, so another mod's detour on one is
// followed; our own lab OldMenuProbe detours the build's start)
constexpr char kShowFn[] = "40 53 48 83 EC 20 B9 EC 03 00 00 E8";  // exe+0x66FB900
constexpr char kPageFn[] = "48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 48 83 EC 40";  // exe+0x6563550
constexpr char kAllFn[] = "48 83 EC 38 B2 01 33 C9 E8";  // exe+0x656C200
constexpr char kCurFn[] = "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 30 B9 FF 03 00 00 E8";  // exe+0x65637A0
// ---- the fourth build (phase b) ----
// The page update exe+0x65633B0 (called by VMapMenuHandlers::UpdatePage exe+0x656D880): its start sets page traits through
// both trait setters: call float set (+0x39, +0x4E, +0x6F: exe+0x66F55C0) and call string set (+0x87: exe+0x66F5630).
//   mov [rsp+8],rbx; mov [rsp+10h],rsi; push rdi; sub rsp,30h; cmp edx,3; movaps [rsp+20h],xmm6; movss xmm6,[rip]; mov rbx,rcx;
//   mov rcx,[rcx+98h]; mov edi,4; cmovne edi,edx; movaps xmm2,xmm6; mov edx,0FA1h; call; mov rcx,[rbx+50h]; mov edx,0FAEh;
//   movd xmm2,edi; cvtdq2ps xmm2,xmm2; call; mov dl,1; xor ecx,ecx; call; movaps xmm2,xmm6; mov edx,0FA1h; mov [rax+1Ch],dil;
//   mov rcx,[rbx+0B8h]; call; mov rcx,[rbx+0B8h]; lea r8,[rip]; mov edx,0FDEh; call
constexpr char kUpdFn[] =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 83 FA 03 0F 29 74 24 20 F3 0F 10 35 ?? ?? ?? ?? 48 8B D9 48 8B 89 98 00 00 00 "
    "BF 04 00 00 00 0F 45 FA 0F 28 D6 BA A1 0F 00 00 E8 ?? ?? ?? ?? 48 8B 4B 50 BA AE 0F 00 00 66 0F 6E D7 0F 5B D2 E8 ?? ?? ?? "
    "?? B2 01 33 C9 E8 ?? ?? ?? ?? 0F 28 D6 BA A1 0F 00 00 40 88 78 1C 48 8B 8B B8 00 00 00 E8 ?? ?? ?? ?? 48 8B 8B B8 00 00 00 "
    "4C 8D 05 ?? ?? ?? ?? BA DE 0F 00 00 E8 ?? ?? ?? ??";
constexpr size_t kUpdSetF1 = 0x39, kUpdSetF2 = 0x4E, kUpdSetF3 = 0x6F, kUpdSetS = 0x87;
// ... its page-2 branch (exe+0x65634E8): cmp edi,2; jne; call build (exe+0x65634ED); jmp; cmp edi,1; jne; movzx ecx,dil;
// call the local map's build
constexpr char kUpdBuildP[] = "83 FF 02 75 07 E8 ?? ?? ?? ?? EB ?? 83 FF 01 75 09 40 0F B6 CF E8";
constexpr size_t kUpdBuildSite = 5;
// The two trait setters' starts (entry detours: the first 6 bytes, push rbx; sub rsp,imm8, go to a trampoline). Both begin
// with the get-or-create look-up exe+0x66F1FD0 on (rcx tile, edx trait id), the float one with the value in xmm2, the string
// one with the text in r8.
constexpr char kSetFFn[] = "40 53 48 83 EC 30 0F 29 74 24 20 0F 28 F2 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 ?? F3 0F 10 40 08 0F 2E C6 C6 40 32 01";
constexpr char kSetSFn[] = "40 53 48 83 EC 20 49 8B D8 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B D3 48 8B C8";
constexpr uint8_t kSetFOrig[6] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30};
constexpr uint8_t kSetSOrig[6] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20};

// Tile layout (old engine; as ItemTileFast): name char* +10h, parent +20h, trait list +30h (node: next +0, trait +10h;
// trait: number +8, text char* +10h, id word +30h), flag word +58h, child list +60h (head node +68h, tail node +70h,
// count dword +78h; node: next +0, previous +8, tile +10h).
constexpr size_t kName = 0x10, kParent = 0x20, kTraits = 0x30, kFlags = 0x58, kHead = 0x68, kTail = 0x70, kCount = 0x78, kNodeTile = 0x10;
// The interface manager's tile pointers that a tile's destructor clears when they name it (exe+0x66F4F90 / 0x66EE390, build 19115871)
constexpr size_t kImActive = 0xE0, kImHover = 0xF8, kImFocus = 0x108;
constexpr size_t kTraitNum = 8, kTraitText = 0x10, kTraitId = 0x30;
// Traits the old engine derives after a build and the build never writes: an image tile's file width / height (0xFE7 /
// 0xFE8). Only the tile update (exe+0x66F6410) writes them, from the texture of the tile's file name (trait 0xFE6) divided by
// the tile's scale, and only while the tile's "image changed" flag (+0x58 bit 0x20) is set; the trait-change step
// (exe+0x66F03D0) sets that flag whenever 0xFE6's text changes on an image tile, also from none to the first name on a new
// tile. So a kept tile and a fresh one get them from the same file name through the same code; a name the build changes
// re-runs it for the kept tile as for a fresh one. They are left out of the tile hash, the verify compare and its item diff.
// Re-review mapfourthrev2 S3-a: two of the update's paths clear the flag without writing a size (texture not made, 0xFD2 < 0),
// so after a name change a kept tile could keep an old size where a fresh one has none; the old-engine textures report size 0
// here (all 728 values seen in the game were 0), and a kept tile holding a non-zero size is not re-used (kNoSize). The tile's
// scale +0x80 is a further input that is not hashed; it matters only with a non-zero size.
bool Derived(uint16_t id) { return id == 0xFE7 || id == 0xFE8; }

using Fn4 = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
using PostFn = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using SetFFn = uint64_t (*)(uint8_t*, uint64_t, float);
using SetSFn = uint64_t (*)(uint8_t*, uint64_t, const char*);
Fn4 g_uiTramp = nullptr, g_showFn = nullptr, g_pageFn = nullptr, g_allFn = nullptr, g_buildFn = nullptr, g_instFn = nullptr;
PostFn g_postFn = nullptr;
SetFFn g_setF = nullptr;  // the float trait setter's trampoline (phase b)
SetSFn g_setS = nullptr;  // the string trait setter's trampoline (phase b)
uint8_t* g_mem = nullptr;
bool g_installed = false, g_searched = false, g_testing = false;
bool g_fourthOn = false;                     // phase b installed: both setters hooked, the fourth build's call redirected
const uint8_t* g_buildLo = nullptr;          // the build's main body [lo, hi): its own trait writes' return addresses
const uint8_t* g_buildHi = nullptr;
std::atomic<int> g_mode{0};
std::atomic<int> g_carry{0};  // MapTileCarry: 0 off, 1 on, lab 2 verify (the carried re-uses run again as stock and are compared)
std::atomic<uint32_t> g_owner{0};  // the thread inside the interface update now (0 = none): only it runs the block logic
std::atomic<uint32_t> g_recTid{0};  // the thread whose record g_kept / g_rec is (0 = none): only it reads or writes them
std::atomic<uint32_t> g_ctxTid{0};  // the thread running one of our builds now (0 = none): only it reads or writes g_ctx
std::atomic<bool> g_seqOn{false};    // one of our builds runs: the trait-set hooks look at its writes
std::atomic<uint32_t> g_uiSerial{0};  // outer interface updates so far (old-engine frames)
constexpr uint32_t kMaxAge = 8;          // the fourth build must come within 8 interface updates ...
constexpr uint64_t kMaxAgeUs = 1000000;  // ... and 1 s of our last build of the tiles

// ---- the old-engine thread's state (only the owner threads above read or write it) ----
uint32_t g_depth = 0, g_gen = 0, g_inBlock = 0, g_inAll = 0, g_failGen = 0xFFFFFFFFu;  // g_inAll: inside the block's last call
uint8_t* g_im = nullptr;  // the interface manager (the interface update's this): its hover / focus tile pointers
struct Rec {
    uint8_t* parent;
    const char* name;
    uint64_t r9;
    uint8_t* tile;
    const uint8_t* site;  // the template call's return address (which of the four call sites)
};
constexpr uint32_t kMaxRec = 4096;
std::vector<Rec> g_rec, g_recPrev;
struct Kept {
    bool valid;
    uint32_t gen;
    uint8_t* menu;
    uint8_t* parent;
    uint32_t count;
    uint8_t* head;
    uint8_t* tail;
    bool fwd;           // the children run in template-call order from the head (else reversed)
    bool fourth;        // phase b may use it (hash taken); with MapTileCarry also a later open or page build
    bool page;          // made or renewed by a page-update build (MapTileCarry): never matched by the block's plain check
    uint32_t ui;       // g_uiSerial of the update that made or last renewed it
    uint64_t t;         // NowUs() then
    uint64_t hash;      // the kept tiles' subtrees right after our last build of them
    uint64_t seqHash;   // the build's own trait writes on the marker tiles (tile index, depth, kind, id) ...
    uint32_t seqLen;    // ... and their count, of the build that made the tiles
    uint32_t hops;      // MapTileCarry: opens these tiles were carried into since a build made them (lab verify reads it)
    uint32_t pages;     // ... and page-update builds that re-used them since then
};
Kept g_kept{};
struct Ctx {
    bool active, record, reuse, verify, mismatch, broken, forced;  // forced: verify's stock re-run (teardown, new tiles)
    bool fourth;   // the fourth build (phase b): re-use only with the record's full check; recorded only with MapTileCarry
    bool carried;  // MapTileCarry: a block build re-using an earlier update's record (the full check passed)
    bool inInst;  // inside a template instantiation: its own trait sets are not the build's
    int mode;
    uint32_t k;
    uint8_t* menu;
    uint8_t* parent;
    uint8_t* lastTile;  // the tile the last template call returned, and its index
    uint32_t lastOrd;
    uint64_t seq;       // running hash of the build's own trait writes on the marker tiles
    uint32_t seqN;
    uint32_t seqOther;  // trait writes on marker tiles from other code during the build (not compared)
};
Ctx g_ctx{};

// verify (lab mode 2): the marker tree before / after, the posted icon lists
struct Item {
    uint8_t kind;  // 1 tile, 2 trait
    uint16_t depth;
    uint32_t id;     // trait id / tile child count
    uint32_t bits;   // trait number bits / tile flag word
    std::string text;  // trait text / tile name
};
std::vector<Item> g_snapA, g_snapB;
struct IconRec {
    uint32_t f0, f4, f28, f30, f38;  // +0, +4 numbers, +0x28 / +0x30 dwords, +0x38 number (bits)
    uint8_t b2c, b34, b35;          // +0x2C, +0x34, +0x35 bytes (padding is not compared: the game writes field by field)
    std::string s8, s40;            // the two texts (+8, +0x40 = IconAddress)
    bool Same(const IconRec& o) const
    {
        return f0 == o.f0 && f4 == o.f4 && f28 == o.f28 && f30 == o.f30 && f38 == o.f38 && b2c == o.b2c && b34 == o.b34 && b35 == o.b35 &&
               s8 == o.s8;
    }
};
std::vector<IconRec> g_vecCur, g_vecPrev;
bool g_vecCurSet = false, g_vecPrevSet = false;
std::vector<Item> g_snapH;  // lab mode 2: the kept tiles when their hash was taken (a refused fourth build names the change)
uint64_t g_seqPrev = 0;     // verify: the re-use pass's trait-write sequence (the stock re-run's is compared with it)
uint32_t g_seqPrevN = 0;

std::atomic<uint64_t> g_records{0}, g_reused{0}, g_tilesReused{0}, g_fallbacks{0}, g_shapeRefused{0}, g_outside{0}, g_seqRefused{0};
std::atomic<uint64_t> g_verifyBuilds{0}, g_verifyItems{0}, g_verifyDiffs{0}, g_verifySeqDiffs{0}, g_verifyIcons{0}, g_verifyIconDiffs{0},
    g_verifyAddrDiffs{0}, g_verifyFlagDiffs{0}, g_verifyWriteDiffs{0};
std::atomic<uint64_t> g_stockUs{0}, g_stockN{0}, g_reuseUs{0}, g_reuseN{0}, g_hashUs{0}, g_hashN{0};
// the fourth build: re-used, refused before the build (by reason), built again as stock after a mismatch, its time
enum FourthNo { kNoRecord, kNoAged, kNoMenu, kNoList, kNoTiles, kNoHash, kNoHover, kNoMode, kNoSize, kNoCount };
std::atomic<uint64_t> g_fourthReused{0}, g_fourthFallbacks{0}, g_fourthUs{0}, g_fourthStockUs{0}, g_fourthStockN{0};
std::atomic<uint64_t> g_fourthNo[kNoCount] = {};
// MapTileCarry: block builds that re-used an earlier update's tiles, refused before the build (by reason), built again as
// stock after a mismatch, their time; page-update builds whose result was kept (recorded or renewed) for a later build
std::atomic<uint64_t> g_carryReused{0}, g_carryFallbacks{0}, g_carryUs{0}, g_pageKept{0};
std::atomic<uint64_t> g_carryNo[kNoCount] = {};
// lab verify of carried tiles (MapTileCarry 2, review tilecarryrev S2-1): compares, those at >= kCarryVerifyHop opens carried,
// the most opens carried at a compare, differences (tree, template calls, writes, icons)
std::atomic<uint64_t> g_carryVerifies{0}, g_carryVerifyDeep{0}, g_carryVerifyDiffs{0};
std::atomic<uint32_t> g_carryVerifyMaxHop{0};
std::atomic<uint32_t> g_uiTid{0};  // the thread of the last outer interface update (page builds record only on it, S3-1)
bool g_carryVerifyPage = false;    // lab verify alternates: a carried block build, then a page build, each at kCarryVerifyHop
bool g_pageRecLogged = false;
constexpr uint32_t kCarryVerifyHop = 3;
uint64_t g_logged = 0, g_fallbackLogged = 0, g_shapeLogged = 0;

uint8_t* At(const uint8_t* p, size_t off) { return *reinterpret_cast<uint8_t* const*>(p + off); }
uint32_t Count(const uint8_t* parent) { return *reinterpret_cast<const uint32_t*>(parent + kCount); }
bool SameName(const char* a, const char* b) { return a == b || (a && b && strcmp(a, b) == 0); }
uint64_t NowUs()
{
    static const uint64_t f = [] {
        LARGE_INTEGER q;
        QueryPerformanceFrequency(&q);
        return static_cast<uint64_t>(q.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return QpcToMicroseconds(static_cast<uint64_t>(c.QuadPart), f);
}

uint32_t Tid() { return GetCurrentThreadId(); }
bool CtxMine() { return g_ctxTid.load(std::memory_order_relaxed) == Tid(); }
bool RecMine() { return g_recTid.load(std::memory_order_acquire) == Tid(); }
bool RecFree()
{
    const uint32_t t = g_recTid.load(std::memory_order_acquire);
    return t == 0 || t == Tid();
}
// Ends the record (only its own thread, or nobody's record: another thread's record is never touched).
void Drop()
{
    if (!RecFree()) return;
    g_kept.valid = false;
    g_kept.fourth = false;
    g_kept.page = false;
    g_recTid.store(0, std::memory_order_release);
}
// MapTileCarry is on (it needs phase b's pieces: the trait setters' hooks and the page update's build call); its lab verify.
bool CarryOn() { return g_fourthOn && g_carry.load(std::memory_order_relaxed) != 0; }
bool CarryVerify() { return g_fourthOn && g_carry.load(std::memory_order_relaxed) == 2; }
// Lab verify (MapTileCarry 2) checks only some carried builds, so the tiles compared have been carried over several opens
// (a verified build keeps the stock re-run's new tiles): a carried block build when this open is the kCarryVerifyHop-th the
// tiles are carried into, and a page build once they have been carried into kCarryVerifyHop opens, in turn. The others run
// as with MapTileCarry 1. MapIconBuildOnce 2 still verifies every build.
bool CarryVerifyThis(bool page)
{
    if (!CarryVerify() || g_carryVerifyPage != page) return false;
    return page ? g_kept.hops >= kCarryVerifyHop : g_kept.hops + 1 >= kCarryVerifyHop;
}

// Same menu, parent, child count and first / last child node as build 1 left them. The node addresses could only come back
// as different nodes (freed and allocated again) if another thread rebuilt the children in between: that would already be a
// data race in the game itself (the marker tiles belong to the old-engine thread), so the check is not built against it.
bool KeptMatches(uint8_t* menu, uint8_t* parent)
{
    return RecMine() && g_kept.valid && !g_kept.page && g_kept.gen == g_gen && g_depth == 1 && menu == g_kept.menu && parent == g_kept.parent && parent &&
           Count(parent) == g_kept.count && At(parent, kHead) == g_kept.head && At(parent, kTail) == g_kept.tail;
}

// After build 1: the parent's children must be exactly the template calls' tiles, one each, in call order (the attach
// puts each new tile at the head: newest first) or the reverse; then the build is kept.
bool ShapeIsOurs(uint8_t* parent, bool* fwdOut)
{
    if (!parent) return false;
    uint32_t made = 0;
    for (const Rec& r : g_rec) {
        if (r.parent != parent || !r.tile) return false;  // a call that made no tile: not kept (stock tries again)
        if (At(r.tile, kParent) != parent) return false;
        ++made;
    }
    if (made == 0 || Count(parent) != made) return false;
    std::vector<uint8_t*> kids;
    kids.reserve(made);
    uint8_t* node = At(parent, kHead);
    for (uint32_t i = 0; node && i <= made; ++i, node = At(node, 0)) kids.push_back(At(node, kNodeTile));
    if (node || kids.size() != made) return false;
    bool fwd = true, rev = true;
    size_t j = 0;
    for (const Rec& r : g_rec) {
        if (!r.tile) continue;
        if (kids[j] != r.tile) fwd = false;
        if (kids[made - 1 - j] != r.tile) rev = false;
        ++j;
    }
    *fwdOut = fwd;
    return fwd || rev;
}

// ---- verify helpers (lab mode 2; the code is in the public build too, but mode 2 reads as 1 there) ----
std::string ReadText(const char* s)
{
    if (!s) return std::string("\x01" "null", 5);
    size_t n = 0;
    while (n < 512 && s[n]) ++n;
    return std::string(s, n);
}
uint32_t g_snapDerived = 0, g_snapDerivedNz = 0;  // the derived traits the last Snap left out (and how many were not 0)
void SnapTile(std::vector<Item>& out, uint8_t* t, uint16_t depth)
{
    if (!t || depth > 24 || out.size() > 400000) return;
    Item ti{};
    ti.kind = 1;
    ti.depth = depth;
    ti.id = Count(t);
    ti.bits = *reinterpret_cast<const uint32_t*>(t + kFlags);
    ti.text = ReadText(reinterpret_cast<const char*>(At(t, kName)));
    out.push_back(std::move(ti));
    uint32_t n = 0;
    for (uint8_t* node = At(t, kTraits); node && n < 4096; node = At(node, 0), ++n) {
        uint8_t* const tr = At(node, kNodeTile);
        if (!tr) continue;
        Item it{};
        it.kind = 2;
        it.depth = depth;
        it.id = *reinterpret_cast<const uint16_t*>(tr + kTraitId);
        memcpy(&it.bits, tr + kTraitNum, 4);
        if (Derived(static_cast<uint16_t>(it.id))) {
            ++g_snapDerived;
            if (it.bits) ++g_snapDerivedNz;
            continue;
        }
        it.text = ReadText(reinterpret_cast<const char*>(At(tr, kTraitText)));
        out.push_back(std::move(it));
    }
    n = 0;
    for (uint8_t* node = At(t, kHead); node && n < 8192; node = At(node, 0), ++n) SnapTile(out, At(node, kNodeTile), depth + 1);
}
void Snap(std::vector<Item>& out, uint8_t* parent)
{
    out.clear();
    g_snapDerived = g_snapDerivedNz = 0;
    SnapTile(out, parent, 0);
}
// MSVC std::string: 16-byte buffer or pointer, size +10h, capacity +18h
std::string ReadStd(const uint8_t* s)
{
    const uint64_t size = *reinterpret_cast<const uint64_t*>(s + 0x10), cap = *reinterpret_cast<const uint64_t*>(s + 0x18);
    if (size > 4096 || cap < size) return std::string("\x01" "bad", 4);
    const char* p = cap >= 16 ? *reinterpret_cast<const char* const*>(s) : reinterpret_cast<const char*>(s);
    return p ? std::string(p, size) : std::string();
}
void ReadIcons(const uint8_t* vec, std::vector<IconRec>& out)
{
    out.clear();
    const uint8_t* b = At(vec, 0);
    const uint8_t* e = At(vec, 8);
    if (!b || e < b || (e - b) % 0x60 != 0 || (e - b) > 0x60 * 8192) return;
    for (const uint8_t* r = b; r < e; r += 0x60) {
        IconRec x;
        memcpy(&x.f0, r, 4);
        memcpy(&x.f4, r + 4, 4);
        memcpy(&x.f28, r + 0x28, 4);
        memcpy(&x.f30, r + 0x30, 4);
        memcpy(&x.f38, r + 0x38, 4);
        x.b2c = r[0x2C], x.b34 = r[0x34], x.b35 = r[0x35];
        x.s8 = ReadStd(r + 8);
        x.s40 = ReadStd(r + 0x40);
        out.push_back(std::move(x));
    }
}
uint32_t g_derA = 0, g_derANz = 0, g_derB = 0;  // derived traits left out of the re-use / stock trees
// Returns the differences found (tree items, template calls, the trait-write sequence, icon records).
uint64_t CompareVerify(bool fourth, uint64_t seqRun, uint32_t seqRunN, const char* what = nullptr, uint32_t hops = 0, uint32_t pages = 0)
{
    g_verifyBuilds.fetch_add(1, std::memory_order_relaxed);
    const uint64_t writeDiff = (seqRun != g_seqPrev || seqRunN != g_seqPrevN) ? 1 : 0;  // the build's own trait writes
    (void)fourth, (void)hops, (void)pages;
    if (!what) what = fourth ? "fourth" : "block";
    g_verifyWriteDiffs.fetch_add(writeDiff, std::memory_order_relaxed);
    uint64_t diffs = 0, flagDiffs = 0;
    int shown = 0;
    const size_t n = g_snapA.size() < g_snapB.size() ? g_snapA.size() : g_snapB.size();
    if (g_snapA.size() != g_snapB.size()) ++diffs;
    for (size_t i = 0; i < n; ++i) {
        const Item& a = g_snapA[i];
        const Item& b = g_snapB[i];
        const bool structural = a.kind != b.kind || a.depth != b.depth || a.id != b.id || a.text != b.text ||
                                (a.kind == 2 && a.bits != b.bits);
        if (structural) {
            ++diffs;
            if (shown++ < 4)
                Log("[mapbuild] verify: item %zu differs: %s %u depth %u '%.40s' %08X vs %s %u depth %u '%.40s' %08X", i,
                    a.kind == 1 ? "tile" : "trait", a.id, a.depth, a.text.c_str(), a.bits, b.kind == 1 ? "tile" : "trait", b.id, b.depth,
                    b.text.c_str(), b.bits);
        } else if (a.kind == 1 && a.bits != b.bits) ++flagDiffs;
    }
    g_verifyItems.fetch_add(n, std::memory_order_relaxed);
    g_verifyDiffs.fetch_add(diffs, std::memory_order_relaxed);
    g_verifyFlagDiffs.fetch_add(flagDiffs, std::memory_order_relaxed);
    uint64_t seq = g_recPrev.size() != g_rec.size() ? 1 : 0;
    for (size_t i = 0; !seq && i < g_rec.size(); ++i)
        if (g_rec[i].parent != g_recPrev[i].parent || g_rec[i].r9 != g_recPrev[i].r9 || !SameName(g_rec[i].name, g_recPrev[i].name) ||
            !g_rec[i].tile != !g_recPrev[i].tile || g_rec[i].site != g_recPrev[i].site)
            ++seq;
    g_verifySeqDiffs.fetch_add(seq, std::memory_order_relaxed);
    uint64_t iconDiffs = 0, addrDiffs = 0;
    if (g_vecCurSet && g_vecPrevSet) {
        if (g_vecCur.size() != g_vecPrev.size()) ++iconDiffs;
        const size_t m = g_vecCur.size() < g_vecPrev.size() ? g_vecCur.size() : g_vecPrev.size();
        for (size_t i = 0; i < m; ++i) {
            const IconRec& a = g_vecPrev[i];
            const IconRec& b = g_vecCur[i];
            if (!a.Same(b)) {
                ++iconDiffs;
                if (shown++ < 6) Log("[mapbuild] verify: icon %zu differs ('%.40s' vs '%.40s')", i, a.s8.c_str(), b.s8.c_str());
            }
            if (a.s40 != b.s40) ++addrDiffs;
        }
        g_verifyIcons.fetch_add(m, std::memory_order_relaxed);
    } else ++iconDiffs;  // a build that posted no icon list where the kept one did
    g_verifyIconDiffs.fetch_add(iconDiffs, std::memory_order_relaxed);
    g_verifyAddrDiffs.fetch_add(addrDiffs, std::memory_order_relaxed);
    return diffs + writeDiff + seq + iconDiffs;
}

// ---- phase b: the kept tiles' hash, the record's check before the fourth build ----
inline uint64_t Mix(uint64_t h, uint64_t v)
{
    h ^= v;
    h *= 0x100000001B3ull;
    return h ^ (h >> 29);
}
uint64_t MixText(uint64_t h, const char* s)
{
    if (!s) return Mix(h, 0x9E3779B97F4A7C15ull);
    size_t n = 0;
    uint64_t w = 0;
    for (; n < 512 && s[n]; ++n) {
        w = (w << 8) | static_cast<uint8_t>(s[n]);
        if ((n & 7) == 7) h = Mix(h, w), w = 0;
    }
    return Mix(Mix(h, w), n);
}
uint32_t g_hashSizeNz = 0;  // the last HashTiles: derived picture sizes (0xFE7 / 0xFE8) that were not 0
// One tile's subtree: its address, name, child count, every trait (id, number bits, text), then each child the same way
// (the flag word is left out: the tile system's own update changes it, as verify counts it apart).
uint64_t HashTile(uint64_t h, uint8_t* t, uint32_t depth, uint32_t* budget)
{
    if (!t || depth > 24 || *budget == 0) return Mix(h, 0xDEAD);
    --*budget;
    uint32_t skipped = 0;
    h = Mix(h, reinterpret_cast<uintptr_t>(t));
    h = MixText(h, reinterpret_cast<const char*>(At(t, kName)));
    h = Mix(h, Count(t));
    uint32_t n = 0;
    for (uint8_t* node = At(t, kTraits); node && n < 4096; node = At(node, 0), ++n) {
        uint8_t* const tr = At(node, kNodeTile);
        if (!tr) {
            h = Mix(h, 1);
            continue;
        }
        const uint16_t id = *reinterpret_cast<const uint16_t*>(tr + kTraitId);
        uint32_t bits;
        memcpy(&bits, tr + kTraitNum, 4);
        if (Derived(id)) {
            ++skipped;
            if (bits & 0x7FFFFFFFu) ++g_hashSizeNz;  // a non-zero picture size (re-review S3-a: such tiles are not kept)
            continue;
        }
        h = Mix(h, (static_cast<uint64_t>(id) << 32) | bits);
        h = MixText(h, reinterpret_cast<const char*>(At(tr, kTraitText)));
    }
    h = Mix(h, 0x7A11 + n - skipped);
    n = 0;
    for (uint8_t* node = At(t, kHead); node && n < 8192; node = At(node, 0), ++n) h = HashTile(h, At(node, kNodeTile), depth + 1, budget);
    return Mix(h, 0xC41D + n);
}
// Every child of the marker parent through the live list (the parent comes from the game's own code at the teardown).
uint64_t HashTiles(uint8_t* parent)
{
    const uint64_t t0 = NowUs();
    g_hashSizeNz = 0;
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t budget = 400000;
    uint32_t n = 0;
    for (uint8_t* node = parent ? At(parent, kHead) : nullptr; node && n <= kMaxRec; node = At(node, 0), ++n) h = HashTile(h, At(node, kNodeTile), 0, &budget);
    h = Mix(h, n);
    g_hashUs.fetch_add(NowUs() - t0, std::memory_order_relaxed);
    g_hashN.fetch_add(1, std::memory_order_relaxed);
    return h;
}

// Keeps the build just made (or re-used): the record's thread is this one. Only the block's last build (from its "all pages"
// call) can serve the fourth build, so only then is the record marked for it and the hash taken, right after that build.
// MapTileCarry: a page-update build (page = true; the fourth or a later page switch) is kept and hashed too, so the next
// page build or the next open's first block build can use it.
void Keep(uint8_t* menu, uint8_t* parent, bool fwd, uint64_t seq, uint32_t seqN, int mode, bool page = false, uint32_t hops = 0,
          uint32_t pages = 0)
{
    g_kept = Kept{};
    g_kept.valid = true;
    g_kept.gen = g_gen;
    g_kept.menu = menu;
    g_kept.parent = parent;
    g_kept.count = Count(parent);
    g_kept.head = At(parent, kHead);
    g_kept.tail = At(parent, kTail);
    g_kept.fwd = fwd;
    g_kept.ui = g_uiSerial.load(std::memory_order_relaxed);
    g_kept.t = NowUs();
    g_kept.seqHash = seq;
    g_kept.seqLen = seqN;
    g_kept.page = page;
    g_kept.hops = hops;
    g_kept.pages = pages;
    g_kept.fourth = g_fourthOn && (mode == 1 || mode == 2) && (g_inAll > 0 || (page && CarryOn()));
    if (g_kept.fourth) {
        g_kept.hash = HashTiles(parent);
    }
    if (page) g_pageKept.fetch_add(1, std::memory_order_relaxed);
    g_recTid.store(Tid(), std::memory_order_release);
}

// Before the fourth build's re-use (in the teardown's decision, menu and parent from the game's registers): the record is
// this thread's, same menu and parent, the live child list is exactly the recorded tiles in their order, and the tiles'
// hash is the one taken right after our last build of them. Nothing of the record is read through its own pointers before
// the list walk has found the same tiles live.
// MapTileCarry uses the same check for the next open's first block build and for every later page build (no age limit:
// the record is only pointer values until this walk has found them live).
int FourthCheck(uint8_t* menu, uint8_t* parent, const char* what = "fourth build")
{
    (void)what;  // the lab's diff label
    if (!RecMine() || !g_kept.valid || !g_kept.fourth) return kNoRecord;
    if (menu != g_kept.menu || parent != g_kept.parent || !parent) return kNoMenu;
    if (Count(parent) != g_kept.count || At(parent, kHead) != g_kept.head || At(parent, kTail) != g_kept.tail || g_kept.count != g_rec.size())
        return kNoList;
    const size_t n = g_rec.size();
    size_t j = 0;
    uint8_t* node = At(parent, kHead);
    for (; node && j < n; node = At(node, 0), ++j)
        if (At(node, kNodeTile) != g_rec[g_kept.fwd ? j : n - 1 - j].tile) return kNoTiles;
    if (node || j != n) return kNoTiles;
    // The interface manager's hover / focus tiles: stock's teardown destroys the marker tiles, and their destructor clears
    // these pointers when they name one of them. A kept tile stays named, so a re-use is refused when any of them lies under
    // the marker parent (the pointers are live tiles or null: the destructors clear them).
    // Without the interface manager the check cannot be made: refused (re-review S3-c).
    if (!g_im) return kNoHover;
    for (const size_t off : {kImHover, kImFocus, kImActive}) {
        int up = 0;
        for (uint8_t* t = At(g_im, off); t && up < 64; t = At(t, kParent), ++up)
            if (t == parent) return kNoHover;
    }
    const uint64_t h = HashTiles(parent);
    // A kept tile that already holds a non-zero picture size (0xFE7 / 0xFE8): two of the tile update's paths clear the
    // "file name changed" mark without writing a size (texture not made, 0xFD2 < 0), so after a name change in this build
    // the old size would stay where a fresh tile has none. All sizes seen in the game are 0 (the remaster draws the map
    // on the UE side); a non-zero one refuses the re-use (re-review S3-a). The tile scale +0x80, a further input of the
    // size, is not hashed: it matters only together with a non-zero texture size, which refuses here.
    if (g_hashSizeNz) return kNoSize;
    if (h != g_kept.hash) {
        return kNoHash;
    }
    return -1;
}

// ---- hooks (the old-engine thread) ----
bool Mine() { return GetCurrentThreadId() == g_owner.load(std::memory_order_relaxed); }

int Mode() { return g_installed || g_testing ? g_mode.load(std::memory_order_relaxed) : 0; }

// The interface update (entry detour): one call = one window for the block. The record lives on past it only for the
// fourth build (phase b), within its age.
uint64_t UiHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const uint32_t tid = Tid();
    const bool outer = g_owner.load(std::memory_order_relaxed) != tid;
    if (outer) {
        uint32_t none = 0;
        if (!g_owner.compare_exchange_strong(none, tid, std::memory_order_acquire, std::memory_order_relaxed))
            return g_uiTramp(a, b, c, d);  // another thread is inside: stock
        g_im = reinterpret_cast<uint8_t*>(a);  // the interface manager (its update's this)
        g_uiTid.store(tid, std::memory_order_relaxed);
    }
    ++g_depth;
    ++g_gen;
    if (outer) {
        const uint32_t serial = g_uiSerial.fetch_add(1, std::memory_order_relaxed) + 1;
        // MapTileCarry: a hashed record has no age (the next open's first build or a later page build checks it in full)
        if (RecMine() && g_kept.valid && (!g_kept.fourth || (!CarryOn() && (serial - g_kept.ui > kMaxAge || NowUs() - g_kept.t > kMaxAgeUs)))) {
            if (g_kept.fourth) g_fourthNo[kNoAged].fetch_add(1, std::memory_order_relaxed);
            Drop();
        }
    } else Drop();  // a nested update: nothing kept across it
    const uint64_t r = g_uiTramp(a, b, c, d);
    --g_depth;
    ++g_gen;
    if (outer) {
        const int mode = Mode();
        if (RecMine() && g_kept.valid && (!g_kept.fourth || !(mode == 1 || mode == 2)))
            Drop();  // only the fourth build may use it after this update
    } else Drop();
    if (outer) g_owner.store(0, std::memory_order_release);  // after the state writes above
    return r;
}
uint64_t InBlock(Fn4 fn, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    if (!Mine()) return fn(a, b, c, d);
    ++g_inBlock;
    const uint64_t r = fn(a, b, c, d);
    --g_inBlock;
    return r;
}
uint64_t ShowHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return InBlock(g_showFn, a, b, c, d); }
uint64_t PageHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return InBlock(g_pageFn, a, b, c, d); }
uint64_t AllHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    if (!Mine()) return g_allFn(a, b, c, d);
    ++g_inAll;
    const uint64_t r = InBlock(g_allFn, a, b, c, d);
    --g_inAll;
    return r;
}

// The teardown's decision (called by the machine-code thunk at the 7 replaced bytes, with the parent tile and the menu):
// 1 = keep the children (skip the teardown and its list clear), 0 = the game's teardown.
int Decide(uint8_t* parent, uint8_t* menu)
{
    if (!CtxMine()) {  // a build that is not ours (outside the block, or a stock re-run): on the record's thread it ends the record
        if (RecMine() && g_kept.valid) {
            g_outside.fetch_add(1, std::memory_order_relaxed);
            Drop();
        }
        return 0;
    }
    g_ctx.menu = menu;
    g_ctx.parent = parent;
    if (g_ctx.fourth) {  // phase b: the record's full check; refused = stock and (without MapTileCarry) nothing recorded
        const int why = FourthCheck(menu, parent);
        if (why < 0) {
            g_ctx.reuse = true;
            g_ctx.verify = g_ctx.mode == 2 || (CarryOn() && CarryVerifyThis(true));
            g_ctx.k = 0;
            g_vecCurSet = false;
            return 1;
        }
        g_fourthNo[why].fetch_add(1, std::memory_order_relaxed);
        Drop();
        if (CarryOn()) {  // MapTileCarry: this stock build is recorded, for the next page build or the next open
            g_ctx.record = true;
            g_ctx.broken = false;
            g_rec.clear();
            g_vecCurSet = false;
        }
        return 0;
    }
    if (!g_ctx.forced && KeptMatches(menu, parent)) {  // modes 1 and 2 re-use; verify then re-runs the build stock (RunBuild)
        g_ctx.reuse = true;
        g_ctx.verify = g_ctx.mode == 2;
        g_ctx.k = 0;
        g_vecCurSet = false;
        return 1;
    }
    // MapTileCarry: the first block build of a later open (or after a page build) may re-use the tiles an earlier update
    // kept, under the fourth build's full check (live list, interface manager's tile pointers, tile hash).
    if (!g_ctx.forced && CarryOn() && g_ctx.mode != 3 && g_depth == 1 && RecMine() && g_kept.valid && g_kept.fourth && (g_kept.gen != g_gen || g_kept.page)) {
        const int why = FourthCheck(menu, parent, "carried tiles");
        if (why < 0) {
            g_ctx.reuse = true;
            g_ctx.carried = true;
            g_ctx.verify = g_ctx.mode == 2 || CarryVerifyThis(false);
            g_ctx.k = 0;
            g_vecCurSet = false;
            return 1;
        }
        g_carryNo[why].fetch_add(1, std::memory_order_relaxed);
    }
    Drop();
    g_ctx.record = true;
    g_ctx.broken = false;
    g_rec.clear();
    g_vecCurSet = false;
    return 0;
}

// The four map_world_icon template calls in the build (reached through a jmp stub: the return address is the game's call site).
__declspec(noinline) uint64_t InstHook(uint64_t menu, uint64_t parent, uint64_t name, uint64_t r9)
{
    if (!CtxMine() || !g_ctx.active) return g_instFn(menu, parent, name, r9);
    const uint8_t* const site = static_cast<const uint8_t*>(_ReturnAddress());
    if (g_ctx.reuse) {
        if (!g_ctx.mismatch && g_ctx.k < g_rec.size()) {
            const Rec& r = g_rec[g_ctx.k];
            if (r.parent == reinterpret_cast<uint8_t*>(parent) && r.r9 == r9 && SameName(r.name, reinterpret_cast<const char*>(name)) &&
                reinterpret_cast<uint8_t*>(menu) == g_kept.menu && r.site == site && At(r.tile, kParent) == r.parent) {
                g_ctx.lastTile = r.tile;
                g_ctx.lastOrd = g_ctx.k++;
                return reinterpret_cast<uint64_t>(r.tile);
            }
        }
        g_ctx.mismatch = true;  // not the kept sequence: new tiles from here on, and the build runs again as stock at its end
        g_ctx.inInst = true;
        const uint64_t t = g_instFn(menu, parent, name, r9);
        g_ctx.inInst = false;
        g_ctx.lastTile = reinterpret_cast<uint8_t*>(t);
        g_ctx.lastOrd = 0xFFFFFFFFu;
        return t;
    }
    g_ctx.inInst = true;  // the template's own trait sets on the new tile are not the build's writes
    const uint64_t t = g_instFn(menu, parent, name, r9);
    g_ctx.inInst = false;
    g_ctx.lastTile = reinterpret_cast<uint8_t*>(t);
    g_ctx.lastOrd = 0xFFFFFFFFu;
    if (g_ctx.record) {
        if (g_rec.size() < kMaxRec) {
            g_rec.push_back({reinterpret_cast<uint8_t*>(parent), reinterpret_cast<const char*>(name), r9, reinterpret_cast<uint8_t*>(t), site});
            g_ctx.lastOrd = static_cast<uint32_t>(g_rec.size() - 1);
        } else g_ctx.broken = true;
    }
    return t;
}

// The icon list's post: verify reads the list (every mode passes it on unchanged).
uint64_t PostHook(uint64_t q, uint64_t h, uint64_t id, uint64_t name, uint64_t fn, uint64_t two, uint64_t vec)
{
    if (vec && CtxMine() && g_ctx.active && (g_ctx.mode == 2 || CarryVerify()) && (g_ctx.record || g_ctx.reuse)) {
        ReadIcons(reinterpret_cast<const uint8_t*>(vec), g_vecCur);
        g_vecCurSet = true;
    }
    return g_postFn(q, h, id, name, fn, two, vec);
}

// ---- phase b: the build's own trait writes (both trait setters, entry detours) ----
bool InBuild(const uint8_t* ret)
{
    if (g_testing) return true;
    if (ret >= g_buildLo && ret < g_buildHi) return true;
    return g_buildLo && PrimaryFunction(Game(), ret) == g_buildLo;  // a separated chunk of the build
}
// A trait write during one of our builds: kept in the build's sequence when it is the build's own (caller in the build, not
// inside a template instantiation) and lands on a marker tile (a child of the marker parent) or a child of one.
void NoteWrite(uint8_t* tile, uint64_t id, const uint8_t* ret, uint32_t kind)
{
    if (!CtxMine() || !g_ctx.active || g_ctx.inInst || !tile || !g_ctx.parent) return;
    uint8_t* const up = At(tile, kParent);
    uint8_t* marker = nullptr;
    uint32_t depth = 0;
    if (up == g_ctx.parent) marker = tile;
    else if (up && At(up, kParent) == g_ctx.parent) marker = up, depth = 1;
    else return;  // the parent, the menu, other tiles: the same objects in stock, no tile re-use question
    if (!InBuild(ret)) {
        ++g_ctx.seqOther;
        return;
    }
    uint32_t ord = 0xFFFFFFFFu;
    if (marker == g_ctx.lastTile) ord = g_ctx.lastOrd;
    else
        for (size_t i = g_rec.size(); i-- > 0;)
            if (g_rec[i].tile == marker) {
                ord = static_cast<uint32_t>(i);
                break;
            }
    g_ctx.seq = Mix(g_ctx.seq, (static_cast<uint64_t>(ord) << 32) | (static_cast<uint64_t>(depth) << 24) | (static_cast<uint64_t>(kind) << 16) |
                                   (id & 0xFFFF));
    if (depth == 1) {  // a marker's child: which one (by its place in the marker's list); the map's build writes none today
        uint32_t idx = 0;
        for (uint8_t* node = At(marker, kHead); node && At(node, kNodeTile) != tile && idx < 4096; node = At(node, 0)) ++idx;
        g_ctx.seq = Mix(g_ctx.seq, idx);
    }
    ++g_ctx.seqN;
}
__declspec(noinline) uint64_t SetFHook(uint8_t* tile, uint64_t id, float v)
{
    if (g_seqOn.load(std::memory_order_relaxed)) NoteWrite(tile, id, static_cast<const uint8_t*>(_ReturnAddress()), 0);
    return g_setF(tile, id, v);
}
__declspec(noinline) uint64_t SetSHook(uint8_t* tile, uint64_t id, const char* text)
{
    if (g_seqOn.load(std::memory_order_relaxed)) NoteWrite(tile, id, static_cast<const uint8_t*>(_ReturnAddress()), 1);
    return g_setS(tile, id, text);
}

void BeginCtx(int mode, bool fourth, bool forced)
{
    g_ctx = Ctx{};
    g_ctx.active = true;
    g_ctx.mode = mode;
    g_ctx.fourth = fourth;
    g_ctx.forced = forced;
    g_ctx.lastOrd = 0xFFFFFFFFu;
    g_ctx.seq = 0xCBF29CE484222325ull;
    g_ctxTid.store(Tid(), std::memory_order_relaxed);
    g_seqOn.store(true, std::memory_order_relaxed);
}
Ctx EndCtx()
{
    const Ctx c = g_ctx;
    g_ctx = Ctx{};
    g_seqOn.store(false, std::memory_order_relaxed);
    g_ctxTid.store(0, std::memory_order_relaxed);
    return c;
}

// One build of ours (the block's, or the fourth): run it, then check and keep, or run it again as stock.
uint64_t RunBuild(bool fourth, int mode, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    BeginCtx(mode, fourth, false);
    const uint64_t t0 = NowUs();
    uint64_t r = g_buildFn(a, b, c, d);
    const uint64_t us = NowUs() - t0;
    const Ctx c0 = EndCtx();
    if (c0.reuse) {
        uint8_t* const p = c0.parent;
        const bool listOk = !c0.mismatch && c0.k == g_rec.size() && Count(p) == g_kept.count && At(p, kHead) == g_kept.head &&
                            At(p, kTail) == g_kept.tail;
        const bool writesOk = c0.seq == g_kept.seqHash && c0.seqN == g_kept.seqLen;
        if (listOk && writesOk) {
            g_tilesReused.fetch_add(c0.k, std::memory_order_relaxed);
            if (fourth) {
                g_fourthReused.fetch_add(1, std::memory_order_relaxed);
                g_fourthUs.fetch_add(us, std::memory_order_relaxed);
            } else if (c0.carried) {
                g_carryReused.fetch_add(1, std::memory_order_relaxed);
                g_carryUs.fetch_add(us, std::memory_order_relaxed);
            } else {
                g_reused.fetch_add(1, std::memory_order_relaxed);
                g_reuseUs.fetch_add(us, std::memory_order_relaxed);
                g_reuseN.fetch_add(1, std::memory_order_relaxed);
            }
            // MapTileCarry: how far these tiles have come (opens carried into, page builds) once this build is counted
            const uint32_t hops = g_kept.hops + (c0.carried ? 1u : 0u), pages = g_kept.pages + (fourth ? 1u : 0u);
            if (c0.verify) {  // lab: the re-use result, then the same build run again stock (teardown, new tiles), compared
                Snap(g_snapA, p);
                g_derA = g_snapDerived, g_derANz = g_snapDerivedNz;
                g_vecPrev.swap(g_vecCur);
                g_vecPrevSet = g_vecCurSet;
                g_vecCurSet = false;
                g_rec.swap(g_recPrev);  // the kept sequence; the re-run records its own
                g_seqPrev = c0.seq;
                g_seqPrevN = c0.seqN;
                BeginCtx(mode, false, true);
                r = g_buildFn(a, b, c, d);
                const Ctx c1 = EndCtx();
                Snap(g_snapB, c1.parent);
                g_derB = g_snapDerived;
                const bool carriedCmp = CarryOn() && (c0.carried || fourth);
                const uint64_t found = CompareVerify(fourth, c1.seq, c1.seqN,
                                                     fourth ? (CarryOn() ? "page-update" : "fourth") : c0.carried ? "carried block" : "block", hops, pages);
                if (carriedCmp) {
                    g_carryVerifies.fetch_add(1, std::memory_order_relaxed);
                    if (hops >= kCarryVerifyHop) g_carryVerifyDeep.fetch_add(1, std::memory_order_relaxed);
                    g_carryVerifyDiffs.fetch_add(found, std::memory_order_relaxed);
                    if (hops > g_carryVerifyMaxHop.load(std::memory_order_relaxed)) g_carryVerifyMaxHop.store(hops, std::memory_order_relaxed);
                    if (CarryVerify() && mode != 2) g_carryVerifyPage = !fourth;  // the other kind next
                }
                bool fwd = true;
                // the stock re-run is what stays (and is kept; after a page build only with MapTileCarry)
                if ((!fourth || CarryOn()) && c1.record && !c1.broken && ShapeIsOurs(c1.parent, &fwd))
                    Keep(c1.menu, c1.parent, fwd, c1.seq, c1.seqN, mode, fourth);
                else Drop();
            } else if (fourth && !CarryOn()) Drop();  // used
            else Keep(c0.menu, p, g_kept.fwd, g_kept.seqHash, g_kept.seqLen, mode, fourth, hops, pages);  // renewed: the hash right after this build
        } else {
            const uint64_t n = (fourth ? g_fourthFallbacks : c0.carried ? g_carryFallbacks : g_fallbacks).fetch_add(1, std::memory_order_relaxed) + 1;
            if (listOk) g_seqRefused.fetch_add(1, std::memory_order_relaxed);
            if (n <= 3 || (n & (n - 1)) == 0)
                Log("[mapbuild] a %s map marker build did not match the kept one (%s at template call %u of %zu, %u / %u trait writes): "
                    "built again as stock (%llu so far)",
                    fourth ? "fourth" : c0.carried ? "carried block" : "block", c0.mismatch ? "a different template call" : !listOk ? "fewer calls or a changed list" : "other trait writes",
                    c0.k, g_rec.size(), c0.seqN, g_kept.seqLen, static_cast<unsigned long long>(n));
            Drop();
            if (!fourth) g_failGen = g_gen;  // nothing is kept for the rest of this interface update
            r = g_buildFn(a, b, c, d);      // no build of ours now: the teardown runs, every tile is made anew, its posts go out again
        }
        return r;
    }
    if (fourth) {  // refused before the build (FourthCheck): it ran stock; recorded only with MapTileCarry (Decide)
        g_fourthStockUs.fetch_add(us, std::memory_order_relaxed);
        g_fourthStockN.fetch_add(1, std::memory_order_relaxed);
        if (!c0.record) {
            Drop();
            return r;
        }
    } else {
        g_stockUs.fetch_add(us, std::memory_order_relaxed);
        g_stockN.fetch_add(1, std::memory_order_relaxed);
    }
    if (c0.record) {
        g_records.fetch_add(1, std::memory_order_relaxed);
        bool fwd = true;
        if (!c0.broken && ShapeIsOurs(c0.parent, &fwd)) {
            Keep(c0.menu, c0.parent, fwd, c0.seq, c0.seqN, mode, fourth);
            if (fourth && !g_pageRecLogged) {  // review S3-1: page builds record only on the interface update's thread
                g_pageRecLogged = true;
                Log("[mapbuild] carry: a page-update build recorded its tiles on thread %u (interface update's thread %u)", Tid(),
                    g_uiTid.load(std::memory_order_relaxed));
            }
        } else {
            Drop();
            const uint64_t n = g_shapeRefused.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n == 1)
                Log("[mapbuild] the map's marker tiles are not one per template call (%zu calls, %u children; a menu or template "
                    "mod?): those builds stay stock",
                    g_rec.size(), c0.parent ? Count(c0.parent) : 0u);
        }
    }
    return r;
}

// The marker build's two calls inside the block (Set_Map_Page's and Update_Current_Page's).
uint64_t BuildHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const int mode = Mode();
    if (mode == 0 || !Mine() || g_inBlock == 0 || g_depth != 1 || g_ctxTid.load(std::memory_order_relaxed) != 0 || g_failGen == g_gen ||
        !RecFree())
        return g_buildFn(a, b, c, d);
    return RunBuild(false, mode, a, b, c, d);
}

// The fourth build's call (phase b, exe+0x65634ED in the page update exe+0x65633B0): the record's thread, a record for it,
// within its age; it uses the record once (re-used or not, the record ends). MapTileCarry: no age, the record is renewed
// after the build (re-used or recorded anew), and a page build with no record is recorded for the next page build or open.
uint64_t UpdHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const int mode = Mode();
    if (mode == 0 || g_ctxTid.load(std::memory_order_relaxed) != 0) return g_buildFn(a, b, c, d);
    const bool carry = CarryOn() && (mode == 1 || mode == 2);
    if (!RecMine() || !g_kept.valid) {  // nothing kept by this thread (another thread's record is never touched)
        // records only on the interface update's thread (review S3-1: a record of another thread would keep the block stock)
        if (carry && RecFree() && Tid() == g_uiTid.load(std::memory_order_relaxed)) return RunBuild(true, mode, a, b, c, d);  // Decide counts "no record" and records this build
        g_fourthNo[kNoRecord].fetch_add(1, std::memory_order_relaxed);
        return g_buildFn(a, b, c, d);
    }
    int why = -1;
    if (mode == 3 || !g_fourthOn) why = kNoMode;
    else if (!g_kept.fourth) why = kNoRecord;
    else if (!carry && (g_uiSerial.load(std::memory_order_relaxed) - g_kept.ui > kMaxAge || NowUs() - g_kept.t > kMaxAgeUs)) why = kNoAged;
    if (why == kNoRecord && carry) return RunBuild(true, mode, a, b, c, d);  // Decide refuses (counted there) and records anew
    if (why >= 0) {
        g_fourthNo[why].fetch_add(1, std::memory_order_relaxed);
        Drop();
        return g_buildFn(a, b, c, d);  // no build of ours: its teardown runs as stock
    }
    return RunBuild(true, mode, a, b, c, d);
}

// ---- the teardown thunk (called from the 7 replaced bytes `mov rbx,[rax+68h]; test rbx,rbx`; rax = the parent tile,
// r15 = the menu). Volatile registers are dead there on every path (the game's next instructions call a function first).
//   push rax; sub rsp,20h; mov rcx,rax; mov rdx,r15; call [rip+1Fh] (Decide); add rsp,20h; test eax,eax; pop rax; jne R;
//   mov rbx,[rax+68h]; test rbx,rbx; ret                      ; the game's bytes, flags for its je
//   R: add rsp,8; xor ebx,ebx; jmp [rip+0Ah] (resume)          ; past the teardown and its list clear, rbx = 0 as there
//   dq Decide; dq resume
size_t BuildTearThunk(uint8_t* out, const void* decide, const void* resume)
{
    const uint8_t code[0x30] = {0x50, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xC8, 0x49, 0x8B, 0xD7, 0xFF, 0x15, 0x1F, 0x00, 0x00,
                                0x00, 0x48, 0x83, 0xC4, 0x20, 0x85, 0xC0, 0x58, 0x75, 0x08, 0x48, 0x8B, 0x58, 0x68, 0x48, 0x85,
                                0xDB, 0xC3, 0x48, 0x83, 0xC4, 0x08, 0x33, 0xDB, 0xFF, 0x25, 0x0A, 0x00, 0x00, 0x00, 0xCC, 0xCC};
    memcpy(out, code, sizeof code);
    memcpy(out + 0x30, &decide, 8);
    memcpy(out + 0x38, &resume, 8);
    return 0x40;
}

bool Fail(const char* why)
{
    Log("[mapbuild] MapIconBuildOnce not installed: %s", why);
    return false;
}

uint8_t* One(const GameModule& game, const char* pattern, uint8_t* fn = nullptr)
{
    uint8_t* hit = nullptr;
    for (uint8_t* p : FindAll(game.text, ParsePattern(pattern))) {
        if (fn && PrimaryFunction(game, p) != fn) continue;
        if (hit) return nullptr;
        hit = p;
    }
    return hit;
}
bool IsText(const char* s, const char* want)
{
    return s && strcmp(s, want) == 0;
}

bool Callable(const uint8_t* fn, const char* pattern) { return fn && MatchesAtCallable(fn, ParsePattern(pattern), "mapbuild"); }

// Phase b's sites (the page update's start gives the function and both trait setters; its page-2 branch the fourth build's
// call). nullptr = all found; else why not (the block's builds still take part).
const char* FindFourth(const GameModule& game, MapIconBuildOnceSites* out)
{
    uint8_t* const upd = One(game, kUpdFn);
    if (!upd || PrimaryFunction(game, upd) != upd) return "the map page update exe+0x65633B0 not found by its byte pattern";
    uint8_t* const f1 = RipTarget(upd + kUpdSetF1, 1, 5);
    if (RipTarget(upd + kUpdSetF2, 1, 5) != f1 || RipTarget(upd + kUpdSetF3, 1, 5) != f1) return "the page update's three float trait sets differ";
    uint8_t* const fs = RipTarget(upd + kUpdSetS, 1, 5);
    if (!game.text.Contains(f1) || !game.text.Contains(fs) || f1 == fs) return "the trait setters are not in the game's code";
    if (!MatchesAt(f1, ParsePattern(kSetFFn)) || memcmp(f1, kSetFOrig, sizeof kSetFOrig) != 0)
        return "the float trait setter exe+0x66F55C0 does not start as expected (another mod's hook there?)";
    if (!MatchesAt(fs, ParsePattern(kSetSFn)) || memcmp(fs, kSetSOrig, sizeof kSetSOrig) != 0)
        return "the string trait setter exe+0x66F5630 does not start as expected (another mod's hook there?)";
    // both setters begin with the same get-or-create look-up (the trait list of the tile)
    if (RipTarget(f1 + 14, 1, 5) != RipTarget(fs + 9, 1, 5)) return "the two trait setters call different look-ups";
    uint8_t* site = nullptr;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kUpdBuildP))) {
        if (PrimaryFunction(game, p) != upd || RipTarget(p + kUpdBuildSite, 1, 5) != out->build) continue;
        if (site) return "the page update calls the marker build twice";
        site = p + kUpdBuildSite;
    }
    if (!site) return "the page update's call of the marker build not found by its byte pattern";
    const RUNTIME_FUNCTION* const rf = TaskMapGameFunction(game.base, out->build);
    if (!rf || game.base + rf->BeginAddress != out->build) return "the marker build's .pdata entry not found";
    uint8_t* const end = game.base + rf->EndAddress;
    if (!(out->post < end && out->inst[3] < end)) return "the marker build's .pdata end lies before its post";
    out->upd = upd;
    out->updBuild = site;
    out->setF = f1;
    out->setS = fs;
    out->buildEnd = end;
    return nullptr;
}

}  // namespace

bool MapIconBuildOnceFind(const GameModule& game, MapIconBuildOnceSites* out)
{
    *out = {};
    uint8_t* const show = One(game, kShowP);
    if (!show) return false;
    uint8_t* const ui = PrimaryFunction(game, show);
    if (!ui || !MatchesAt(ui, ParsePattern(kUiFn))) return false;
    uint8_t* const page = One(game, kPageP, ui);
    uint8_t* const all = One(game, kAllP, ui);
    if (!page || !all || !(show < page && page < all)) return false;
    out->ui = ui;
    out->show = show + kShowSite;
    out->page2 = page + kPageSite2;
    out->page4 = page + kPageSite4;
    out->all = all + kAllSite;
    out->showFn = RipTarget(out->show, 1, 5);
    out->pageFn = RipTarget(out->page2, 1, 5);
    out->allFn = RipTarget(out->all, 1, 5);
    if (uint8_t* const behind = PauseOpenPageBehind(out->allFn); behind != out->allFn) out->allFn = behind, out->allBehind = true;  // PauseOpenPageFirst holds the call
    if (RipTarget(out->page4, 1, 5) != out->pageFn) return false;
    if (!Callable(out->showFn, kShowFn) || !Callable(out->pageFn, kPageFn) || !Callable(out->allFn, kAllFn)) return false;
    // the build: its teardown, its function, the two block call sites
    uint8_t* const tear = One(game, kTearP);
    if (!tear) return false;
    out->build = PrimaryFunction(game, tear);
    if (!Callable(out->build, kBuildFn)) return false;
    out->tear = tear + kTearSite;
    out->resume = tear + kTearResume;
    uint8_t* bp = nullptr;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kBuildPageP)))
        if (PrimaryFunction(game, p) == out->pageFn && RipTarget(p + kBuildSite, 1, 5) == out->build) {
            if (bp) return false;
            bp = p;
        }
    uint8_t* bc = nullptr;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kBuildCurP)))
        if (RipTarget(p + kBuildSite, 1, 5) == out->build) {
            uint8_t* const f = PrimaryFunction(game, p);
            if (!Callable(f, kCurFn)) continue;
            if (bc) return false;
            bc = p;
        }
    if (!bp || !bc) return false;
    out->buildPage = bp + kBuildSite;
    out->buildCur = bc + kBuildSite;
    // the four template calls (one template name, one function)
    int n = 0;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kInstP))) {
        if (PrimaryFunction(game, p) != out->build) continue;
        if (n == 4) return false;
        const char* const name = reinterpret_cast<const char*>(RipTarget(p + kInstName, 3, 7));
        if (!(game.rdata.Contains(name) || game.data.Contains(name)) || !IsText(name, "map_world_icon")) return false;
        uint8_t* const target = RipTarget(p + kInstSite, 1, 5);
        if (out->instFn && target != out->instFn) return false;
        out->instFn = target;
        out->inst[n++] = p + kInstSite;
    }
    if (n != 4 || !Callable(out->instFn, kInstFn)) return false;
    // the icon list's post
    uint8_t* const post = One(game, kPostP, out->build);
    if (!post) return false;
    const char* const postName = reinterpret_cast<const char*>(RipTarget(post + kPostName, 3, 7));
    if (!(game.rdata.Contains(postName) || game.data.Contains(postName)) || !IsText(postName, "UpdateMapIconsHandler")) return false;
    out->post = post + kPostSite;
    out->postFn = RipTarget(out->post, 1, 5);
    // order inside the build: teardown, template calls, post
    if (!(out->tear < out->inst[0] && out->inst[3] < out->post)) return false;
    if (!game.text.Contains(out->postFn) || !game.text.Contains(out->instFn)) return false;
    if (memcmp(out->tear, kTearOrig, sizeof kTearOrig) != 0 || memcmp(out->ui, kUiOrig, sizeof kUiOrig) != 0) return false;
    out->fourthWhy = FindFourth(game, out);
    out->fourth = out->fourthWhy == nullptr;
    return true;
}

bool InstallMapIconBuildOnce(bool beforeGameCode)
{
    if (g_installed) return true;
    if (g_searched) return false;
    g_searched = true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    const GameModule& game = Game();
    MapIconBuildOnceSites s;
    if (!MapIconBuildOnceFind(game, &s))
        return Fail("the old engine's map marker build / interface update not found by their byte patterns (another game version?)");
    // memory: +0 tear thunk (64), +64 UI trampoline (7 + 14), +96 jmp [rip] stubs, 16 each: UiHook, ShowHook, PageHook,
    // AllHook, BuildHook, InstHook, PostHook; phase b: +208 float setter trampoline (6 + 14), +240 string setter trampoline,
    // +272 stubs UpdHook, SetFHook, SetSHook
    constexpr size_t kSize = 96 + 16 * 7 + 64 + 16 * 3;
    uint8_t* const t = AllocNearGame(kSize);
    if (!t) return Fail("no free memory near the game's code");
    BuildTearThunk(t, reinterpret_cast<const void*>(&Decide), s.resume);
    uint8_t* const tramp = t + 64;
    memcpy(tramp, s.ui, 7);
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(tramp + 7, jmpAbs, 6);
    uint8_t* const back = s.ui + 7;
    memcpy(tramp + 13, &back, 8);
    void* const hooks[7] = {reinterpret_cast<void*>(&UiHook),    reinterpret_cast<void*>(&ShowHook), reinterpret_cast<void*>(&PageHook),
                            reinterpret_cast<void*>(&AllHook),   reinterpret_cast<void*>(&BuildHook), reinterpret_cast<void*>(&InstHook),
                            reinterpret_cast<void*>(&PostHook)};
    for (int i = 0; i < 7; ++i) {
        memcpy(t + 96 + 16 * i, jmpAbs, 6);
        memcpy(t + 96 + 16 * i + 6, &hooks[i], 8);
    }
    bool fourth = s.fourth;  // false again if a phase-b site cannot be written
    if (fourth) {
        uint8_t* const fn[2] = {s.setF, s.setS};
        for (int i = 0; i < 2; ++i) {  // the setters' first 6 bytes (push rbx; sub rsp,imm8: no rip-relative operand), then back
            uint8_t* const tr = t + 208 + 32 * i;
            memcpy(tr, fn[i], 6);
            memcpy(tr + 6, jmpAbs, 6);
            uint8_t* const ret = fn[i] + 6;
            memcpy(tr + 12, &ret, 8);
        }
        void* const hooksB[3] = {reinterpret_cast<void*>(&UpdHook), reinterpret_cast<void*>(&SetFHook), reinterpret_cast<void*>(&SetSHook)};
        for (int i = 0; i < 3; ++i) {
            memcpy(t + 272 + 16 * i, jmpAbs, 6);
            memcpy(t + 272 + 16 * i + 6, &hooksB[i], 8);
        }
    }
    DWORD old;
    if (!VirtualProtect(t, kSize, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(t);
        return Fail("thunk protection");
    }
    FlushInstructionCache(GetCurrentProcess(), t, kSize);
    g_uiTramp = reinterpret_cast<Fn4>(tramp);
    g_showFn = reinterpret_cast<Fn4>(s.showFn);
    g_pageFn = reinterpret_cast<Fn4>(s.pageFn);
    g_allFn = reinterpret_cast<Fn4>(s.allFn);
    g_buildFn = reinterpret_cast<Fn4>(s.build);
    g_instFn = reinterpret_cast<Fn4>(s.instFn);
    g_postFn = reinterpret_cast<PostFn>(s.postFn);
    if (fourth) {
        g_setF = reinterpret_cast<SetFFn>(t + 208);
        g_setS = reinterpret_cast<SetSFn>(t + 240);
        g_buildLo = s.build;
        g_buildHi = s.buildEnd;
    }
    g_rec.reserve(1024);
    g_recPrev.reserve(1024);
    struct Site {
        uint8_t* at;
        uint8_t bytes[7];
        size_t len;
    } sites[17]{};
    auto rel = [&](Site& x, uint8_t* at, uint8_t* to, uint8_t op, size_t len) {
        x.at = at;
        x.len = len;
        const int64_t d = to - (at + 5);
        if (d != static_cast<int32_t>(d)) return false;
        x.bytes[0] = op;
        const int32_t r = static_cast<int32_t>(d);
        memcpy(x.bytes + 1, &r, 4);
        if (len == 7) x.bytes[5] = 0x66, x.bytes[6] = 0x90;  // nop
        if (len == 6) x.bytes[5] = 0x90;
        return true;
    };
    // Order: the call sites inside the build and the block first (inert until a window opens), the teardown thunk, the
    // window's entry last.
    bool ok = true;
    int ns = 0;
    for (int i = 0; i < 4; ++i) ok = ok && rel(sites[ns++], s.inst[i], t + 96 + 16 * 5, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.post, t + 96 + 16 * 6, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.buildPage, t + 96 + 16 * 4, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.buildCur, t + 96 + 16 * 4, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.show, t + 96 + 16 * 1, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.page2, t + 96 + 16 * 2, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.page4, t + 96 + 16 * 2, 0xE8, 5);
    ok = ok && rel(sites[ns++], s.all, t + 96 + 16 * 3, 0xE8, 5);
    if (s.allBehind) memcpy(sites[ns - 1].bytes, s.all, 5);  // PauseOpenPageFirst keeps the call (it needs the block's registers) and calls ours below
    ok = ok && rel(sites[ns++], s.tear, t, 0xE8, 7);
    ok = ok && rel(sites[ns++], s.ui, t + 96, 0xE9, 7);
    const int nBase = ns;
    if (fourth) {  // phase b, written after the rest: the fourth build's call, then the setters' entries (inert until one of our builds runs)
        ok = ok && rel(sites[ns++], s.updBuild, t + 272, 0xE8, 5);
        ok = ok && rel(sites[ns++], s.setF, t + 272 + 16, 0xE9, 6);
        ok = ok && rel(sites[ns++], s.setS, t + 272 + 32, 0xE9, 6);
    }
    if (!ok || ns != (fourth ? 16 : 13)) {
        FreeOwnCode(t);
        return Fail("thunk out of reach");
    }
    uint8_t saved[17][7];
    for (int i = 0; i < ns; ++i) {
        memcpy(saved[i], sites[i].at, sites[i].len);
        if (!WriteCode(sites[i].at, std::span<const uint8_t>(sites[i].bytes, sites[i].len))) {
            if (i >= nBase) {  // a phase-b site: only phase b goes back to the game's bytes; the block's builds keep theirs
                for (int j = nBase; j < i; ++j) WriteCode(sites[j].at, std::span<const uint8_t>(saved[j], sites[j].len));
                fourth = false;
                s.fourthWhy = "could not write its call site or a setter's entry (another mod's hook there?)";
                break;
            }
            for (int j = 0; j < i; ++j) WriteCode(sites[j].at, std::span<const uint8_t>(saved[j], sites[j].len));
            FreeOwnCode(t);  // start-up: nothing runs it, every site holds the game's bytes again
            return Fail("could not write a call site (another mod's hook there?)");
        }
    }
    if (s.allBehind) PauseOpenPageChain(t + 96 + 16 * 3);
    g_mem = t;
    g_installed = true;
    g_fourthOn = fourth;
    Log("[mapbuild] installed: map marker build exe+0x%llX (teardown exe+0x%llX, template calls exe+0x%llX..0x%llX), kept within one "
        "interface update exe+0x%llX for its open block (exe+0x%llX / 0x%llX / 0x%llX / 0x%llX)",
        static_cast<unsigned long long>(s.build - game.base), static_cast<unsigned long long>(s.tear - game.base),
        static_cast<unsigned long long>(s.inst[0] - game.base), static_cast<unsigned long long>(s.inst[3] - game.base),
        static_cast<unsigned long long>(s.ui - game.base), static_cast<unsigned long long>(s.show - game.base),
        static_cast<unsigned long long>(s.page2 - game.base), static_cast<unsigned long long>(s.page4 - game.base),
        static_cast<unsigned long long>(s.all - game.base));
    if (fourth)
        Log("[mapbuild] the fourth build (page update exe+0x%llX, its call exe+0x%llX) may re-use them too; the build's trait writes are "
            "followed in the setters exe+0x%llX / 0x%llX",
            static_cast<unsigned long long>(s.upd - game.base), static_cast<unsigned long long>(s.updBuild - game.base),
            static_cast<unsigned long long>(s.setF - game.base), static_cast<unsigned long long>(s.setS - game.base));
    else Log("[mapbuild] the fourth marker build stays stock: %s", s.fourthWhy ? s.fourthWhy : "?");
    return true;
}

void SetMapIconBuildOnce(int mode)
{
    if (!g_installed && !g_testing) return;
    if (mode > 1) mode = 1;
    if (mode < 0 || mode > 3) mode = 1;
    if (g_mode.exchange(mode) != mode && g_installed) Log("[mapbuild] MapIconBuildOnce %d", mode);
}

void SetMapTileCarry(int mode)
{
    if (mode > 1) mode = 1;
    if (mode < 0 || mode > 2) mode = 0;  // a default-off key: an unknown value reads as off (review S3-11)
    const int was = g_carry.exchange(mode);
    if (!g_installed || was == mode) return;
    if (mode && !g_fourthOn)
        Log("[mapbuild] MapTileCarry %d has no effect: it needs MapIconBuildOnce's fourth-build pieces, which are not installed", mode);
    else Log("[mapbuild] MapTileCarry %d", mode);
}

void LogMapIconBuildOnceStats()
{
    if (!g_installed) return;
    uint64_t no[kNoCount];
    uint64_t noSum = 0;
    for (int i = 0; i < kNoCount; ++i) noSum += no[i] = g_fourthNo[i].load();
    uint64_t cno[kNoCount];
    uint64_t cnoSum = 0;
    for (int i = 0; i < kNoCount; ++i) cnoSum += cno[i] = g_carryNo[i].load();
    const uint64_t cr = g_carryReused.load();
    const uint64_t n = g_records.load() + g_reused.load() + g_fallbacks.load() + g_fourthReused.load() + g_fourthFallbacks.load() + noSum +
                       cr + g_carryFallbacks.load() + cnoSum + g_pageKept.load();
    if (n == g_logged) return;
    g_logged = n;
    const uint64_t sn = g_stockN.load(), rn = g_reuseN.load(), fr = g_fourthReused.load(), fs = g_fourthStockN.load(), hn = g_hashN.load();
    Log("[mapbuild] stats: %llu marker builds kept, %llu re-used them (%llu tiles; %.2f ms per re-using build vs %.2f ms per full "
        "build), %llu built again as stock (%llu for other trait writes), %llu refused (tile shape), %llu kept builds ended by a "
        "build outside ours; fourth build: %llu re-used (%.2f ms each), %llu built again as stock, refused before it: %llu no "
        "record, %llu aged, %llu menu, %llu list, %llu tiles, %llu tile hash, %llu hover, %llu image size, %llu off "
        "(%.2f ms each); %llu tile hashes %.3f ms each; verify %llu builds, %llu tree items compared, %llu different (%llu tile "
        "flag words apart), %llu template-call sequences different, %llu trait-write sequences different, %llu icons compared, "
        "%llu different, %llu IconAddress texts different",
        static_cast<unsigned long long>(g_records.load()), static_cast<unsigned long long>(g_reused.load()),
        static_cast<unsigned long long>(g_tilesReused.load()), rn ? g_reuseUs.load() / 1000.0 / rn : 0.0,
        sn ? g_stockUs.load() / 1000.0 / sn : 0.0, static_cast<unsigned long long>(g_fallbacks.load()),
        static_cast<unsigned long long>(g_seqRefused.load()), static_cast<unsigned long long>(g_shapeRefused.load()),
        static_cast<unsigned long long>(g_outside.load()), static_cast<unsigned long long>(fr), fr ? g_fourthUs.load() / 1000.0 / fr : 0.0,
        static_cast<unsigned long long>(g_fourthFallbacks.load()), static_cast<unsigned long long>(no[kNoRecord]),
        static_cast<unsigned long long>(no[kNoAged]), static_cast<unsigned long long>(no[kNoMenu]), static_cast<unsigned long long>(no[kNoList]),
        static_cast<unsigned long long>(no[kNoTiles]), static_cast<unsigned long long>(no[kNoHash]),
        static_cast<unsigned long long>(no[kNoHover]), static_cast<unsigned long long>(no[kNoSize]),
        static_cast<unsigned long long>(no[kNoMode]),
        fs ? g_fourthStockUs.load() / 1000.0 / fs : 0.0, static_cast<unsigned long long>(hn), hn ? g_hashUs.load() / 1000.0 / hn : 0.0,
        static_cast<unsigned long long>(g_verifyBuilds.load()), static_cast<unsigned long long>(g_verifyItems.load()),
        static_cast<unsigned long long>(g_verifyDiffs.load()), static_cast<unsigned long long>(g_verifyFlagDiffs.load()),
        static_cast<unsigned long long>(g_verifySeqDiffs.load()), static_cast<unsigned long long>(g_verifyWriteDiffs.load()),
        static_cast<unsigned long long>(g_verifyIcons.load()), static_cast<unsigned long long>(g_verifyIconDiffs.load()),
        static_cast<unsigned long long>(g_verifyAddrDiffs.load()));
    if (g_carry.load() || cr || cnoSum || g_pageKept.load())
        Log("[mapbuild] carry: %llu first block builds re-used tiles kept from an earlier update (%.2f ms each), %llu built again as "
            "stock, refused before it: %llu menu, %llu list, %llu tiles, %llu tile hash, %llu hover, %llu image size; %llu page-update builds kept for "
            "a later build",
            static_cast<unsigned long long>(cr), cr ? g_carryUs.load() / 1000.0 / cr : 0.0,
            static_cast<unsigned long long>(g_carryFallbacks.load()), static_cast<unsigned long long>(cno[kNoMenu]),
            static_cast<unsigned long long>(cno[kNoList]), static_cast<unsigned long long>(cno[kNoTiles]),
            static_cast<unsigned long long>(cno[kNoHash]), static_cast<unsigned long long>(cno[kNoHover]),
            static_cast<unsigned long long>(cno[kNoSize]), static_cast<unsigned long long>(g_pageKept.load()));
    if (g_carryVerifies.load())
        Log("[mapbuild] carry verify: %llu carried builds compared with their stock re-runs (%llu with tiles carried into >= %u opens, "
            "at most %u), %llu different",
            static_cast<unsigned long long>(g_carryVerifies.load()), static_cast<unsigned long long>(g_carryVerifyDeep.load()), kCarryVerifyHop,
            g_carryVerifyMaxHop.load(), static_cast<unsigned long long>(g_carryVerifyDiffs.load()));
}

// ---------------------------------------------------------------------------------------------------------------------------
// Self-test: a fake menu with a fake marker build that does what the game's does (teardown unless Decide says keep,
// template calls through InstHook, the icon list through PostHook), driven through the hooks as the old engine calls them.
namespace {
struct FakeTile {
    alignas(16) uint8_t raw[0x80];
};
struct FakeNode {
    FakeNode* next;
    FakeNode* prev;
    FakeTile* tile;
};
struct FakeTrait {
    alignas(16) uint8_t raw[0x40];
};
struct FakeTraitNode {
    FakeTraitNode* next;
    void* unused;
    FakeTrait* trait;
};
alignas(16) uint8_t t_imBuf[0x120] = {};  // a fake interface manager: no hover, focus or active tile
uint64_t TIm() { return reinterpret_cast<uint64_t>(t_imBuf); }
std::vector<FakeTile*> t_tiles;
std::vector<FakeNode*> t_nodes;
std::vector<FakeTrait*> t_traits;
std::vector<FakeTraitNode*> t_tnodes;
uint64_t t_made = 0, t_destroyed = 0, t_posts = 0, t_builds = 0;
int t_markers = 3, t_twoPerCall = 0, t_extra = 0, t_nullAt = -1, t_skipAt = -1, t_altAt = -1;
float t_value = 1.0f;
const char* t_tmpl = "map_world_icon";
FakeTile* t_menu = nullptr;
FakeTile* t_parent = nullptr;
std::vector<char*> t_names;

void SetP(FakeTile* t, size_t off, const void* v) { memcpy(t->raw + off, &v, 8); }
FakeTile* NewFake(const char* name)
{
    FakeTile* t = new FakeTile{};
    t_tiles.push_back(t);
    char* n = _strdup(name);
    t_names.push_back(n);
    SetP(t, kName, n);
    return t;
}
void Attach(FakeTile* parent, FakeTile* t)  // at the head, as the game's attach
{
    FakeNode* nd = new FakeNode{};
    t_nodes.push_back(nd);
    nd->tile = t;
    FakeNode* const head = reinterpret_cast<FakeNode*>(At(parent->raw, kHead));
    nd->next = head;
    if (head) head->prev = nd;
    SetP(parent, kHead, nd);
    if (!head) SetP(parent, kTail, nd);
    ++*reinterpret_cast<uint32_t*>(parent->raw + kCount);
    SetP(t, kParent, parent);
}
void SetTrait(FakeTile* t, uint16_t id, float v)
{
    FakeTraitNode* node = reinterpret_cast<FakeTraitNode*>(At(t->raw, kTraits));
    for (; node; node = node->next)
        if (*reinterpret_cast<uint16_t*>(node->trait->raw + kTraitId) == id) break;
    if (!node) {
        node = new FakeTraitNode{};
        t_tnodes.push_back(node);
        node->trait = new FakeTrait{};
        t_traits.push_back(node->trait);
        memcpy(node->trait->raw + kTraitId, &id, 2);
        node->next = reinterpret_cast<FakeTraitNode*>(At(t->raw, kTraits));
        SetP(t, kTraits, node);
    }
    memcpy(node->trait->raw + kTraitNum, &v, 4);
}
int t_instIdx = 0;
uint64_t FakeInst(uint64_t, uint64_t parent, uint64_t name, uint64_t)
{
    if (t_instIdx++ == t_nullAt) return 0;  // a call that makes no tile
    ++t_made;
    FakeTile* const t = NewFake(reinterpret_cast<const char*>(name));
    Attach(reinterpret_cast<FakeTile*>(parent), t);
    if (t_twoPerCall) Attach(reinterpret_cast<FakeTile*>(parent), NewFake("extra"));
    FakeTile* const child = NewFake("icon_child");  // one child tile under each marker, as the template's
    Attach(t, child);
    SetFHook(t->raw, 0xF00, 3.0f);  // the template's own value, set inside the instantiation (not the build's write)
    return reinterpret_cast<uint64_t>(t);
}
uint64_t FakeSetF(uint8_t* tile, uint64_t id, float v)
{
    SetTrait(reinterpret_cast<FakeTile*>(tile), static_cast<uint16_t>(id), v);
    return 0;
}
uint64_t FakeSetS(uint8_t* tile, uint64_t id, const char*)
{
    SetTrait(reinterpret_cast<FakeTile*>(tile), static_cast<uint16_t>(id), 7.0f);
    return 0;
}
// Two template call sites (the game's build has four): the return address InstHook sees differs.
volatile int t_sink = 0;
__declspec(noinline) uint64_t FakeSite1(uint64_t m, uint64_t p, uint64_t n)
{
    t_sink = 1;
    return InstHook(m, p, n, 0);
}
__declspec(noinline) uint64_t FakeSite2(uint64_t m, uint64_t p, uint64_t n)
{
    t_sink = 2;
    const uint64_t r = InstHook(m, p, n, 0);
    t_sink = 3;
    return r;
}
uint64_t FakePost(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)
{
    ++t_posts;
    return 0;
}
void Teardown(FakeTile* parent)
{
    for (FakeNode* nd = reinterpret_cast<FakeNode*>(At(parent->raw, kHead)); nd; nd = nd->next) ++t_destroyed;
    SetP(parent, kHead, nullptr);
    SetP(parent, kTail, nullptr);
    *reinterpret_cast<uint32_t*>(parent->raw + kCount) = 0;
}
// The fake build: what exe+0x6565BC0 does, in the same order of the patched points.
uint64_t FakeBuild(uint64_t, uint64_t, uint64_t, uint64_t)
{
    ++t_builds;
    t_instIdx = 0;
    if (!Decide(t_parent->raw, t_menu->raw)) Teardown(t_parent);
    std::vector<uint8_t> vec(0x60 * (t_markers + 1));
    for (int i = 0; i < t_markers; ++i) {
        const uint64_t m = reinterpret_cast<uint64_t>(t_menu->raw), pa = reinterpret_cast<uint64_t>(t_parent->raw),
                       nm = reinterpret_cast<uint64_t>(i == 1 ? t_tmpl : "map_world_icon");
        FakeTile* const tile = reinterpret_cast<FakeTile*>(i == t_altAt ? FakeSite2(m, pa, nm) : FakeSite1(m, pa, nm));
        if (!tile) continue;
        SetFHook(tile->raw, 0xFAE, static_cast<float>(i));
        if (i != t_skipAt) SetFHook(tile->raw, 0xFAF, t_value);  // a write the build makes only under a condition
        SetSHook(tile->raw, 0xFB2, "name");
        if (t_extra) SetFHook(tile->raw, 0xABC, 5.0f);
        uint8_t* const r = vec.data() + 0x60 * i;
        const float x = static_cast<float>(i);
        memcpy(r, &x, 4);
        // the IconAddress text (+0x40): the tile pointer in hex, short string in the 16-byte buffer
        char buf[17];
        snprintf(buf, sizeof buf, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(tile) & 0xFFFFFFFFFFFull));
        const uint64_t len = strlen(buf), cap = 15;
        memcpy(r + 0x40, buf, len + 1);
        memcpy(r + 0x50, &len, 8);
        memcpy(r + 0x58, &cap, 8);
        memcpy(r + 0x20, &cap, 8);  // the name text (+8): empty, size +0x18 = 0, capacity +0x20
    }
    uint8_t* const vb[3] = {vec.data(), vec.data() + 0x60 * t_markers, vec.data() + 0x60 * t_markers};
    PostHook(0, 0, 0, 0, 0, 2, reinterpret_cast<uint64_t>(vb));
    return reinterpret_cast<uint64_t>(t_parent->raw);
}
// The interface update's open block, through the hooks: show (build 1), page (build 2), all pages (build 3).
uint64_t FakeShow(uint64_t, uint64_t, uint64_t, uint64_t) { return BuildHook(0, 0, 0, 0); }
uint64_t FakePage(uint64_t, uint64_t, uint64_t, uint64_t) { return BuildHook(0, 0, 0, 0); }
uint64_t FakeAll(uint64_t, uint64_t, uint64_t, uint64_t) { return BuildHook(0, 0, 0, 0); }
int t_blockKind = 0;  // 0 the open block; 1 a build outside the block between build 1 and 2; 2 an extra child between builds;
                      // 3 another writer sets a trait on a kept tile between builds; 9 an update without the map's open block
uint64_t FakeUi(uint64_t, uint64_t, uint64_t, uint64_t)
{
    if (t_blockKind == 9) return 0;
    ShowHook(0, 0, 0, 0);
    if (t_blockKind == 3) SetTrait(reinterpret_cast<FakeTile*>(reinterpret_cast<FakeNode*>(At(t_parent->raw, kHead))->tile), 0xABC, 9.0f);
    if (t_blockKind == 1) BuildHook(0, 0, 0, 0);  // not in a block: stock, drops what was kept
    if (t_blockKind == 2) Attach(t_parent, NewFake("stranger"));
    PageHook(0, 0, 0, 0);
    AllHook(0, 0, 0, 0);
    return 0;
}
void ResetForTest()
{
    for (FakeTile* t : t_tiles) delete t;
    for (FakeNode* n : t_nodes) delete n;
    for (FakeTrait* t : t_traits) delete t;
    for (FakeTraitNode* n : t_tnodes) delete n;
    for (char* n : t_names) free(n);
    t_tiles.clear(), t_nodes.clear(), t_traits.clear(), t_tnodes.clear(), t_names.clear();
    t_made = t_destroyed = t_posts = t_builds = 0;
    t_markers = 3, t_twoPerCall = 0, t_value = 1.0f, t_tmpl = "map_world_icon", t_blockKind = 0, t_extra = 0, t_nullAt = -1;
    t_skipAt = -1, t_altAt = -1;
    t_menu = NewFake("MapMenu");
    t_parent = NewFake("map_world_icons");
    SetP(t_parent, kParent, t_menu);
    g_depth = g_gen = g_inBlock = g_inAll = 0;
    g_im = nullptr;
    g_failGen = 0xFFFFFFFFu;
    g_kept = Kept{};
    g_ctx = Ctx{};
    g_rec.clear(), g_recPrev.clear();
    g_vecCurSet = g_vecPrevSet = false;
    g_records = g_reused = g_tilesReused = g_fallbacks = g_shapeRefused = g_outside = g_seqRefused = 0;
    g_verifyBuilds = g_verifyItems = g_verifyDiffs = g_verifySeqDiffs = g_verifyIcons = g_verifyIconDiffs = g_verifyAddrDiffs = g_verifyFlagDiffs = 0;
    g_verifyWriteDiffs = 0;
    g_fourthReused = g_fourthFallbacks = g_fourthUs = g_fourthStockUs = g_fourthStockN = 0;
    for (auto& x : g_fourthNo) x = 0;
    g_carryReused = g_carryFallbacks = g_carryUs = g_pageKept = g_carryVerifies = g_carryVerifyDeep = g_carryVerifyDiffs = 0;
    g_carryVerifyMaxHop = 0;
    g_carryVerifyPage = false;
    g_uiTid = 0;
    for (auto& x : g_carryNo) x = 0;
    g_carry = 0;
    g_owner = 0;
    g_recTid = 0;
    g_ctxTid = 0;
    g_seqOn = false;
    g_uiSerial = 0;
    g_snapH.clear();
}
std::vector<uint8_t*> Kids()
{
    std::vector<uint8_t*> k;
    for (FakeNode* nd = reinterpret_cast<FakeNode*>(At(t_parent->raw, kHead)); nd; nd = nd->next) k.push_back(nd->tile->raw);
    return k;
}
}  // namespace

namespace {
bool HasTrait(const uint8_t* t, uint16_t id)
{
    for (uint8_t* node = At(t, kTraits); node; node = At(node, 0))
        if (*reinterpret_cast<const uint16_t*>(At(node, kNodeTile) + kTraitId) == id) return true;
    return false;
}
// Phase b: the fourth build (the page update's call, outside the interface update or inside a later one).
int FourthTests()
{
    int fail = 0;
    // 15: mode 1: the fourth build after the open re-uses build 1's tiles (no teardown, no new tile, its posts go out); then
    // nothing is kept
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    std::vector<uint8_t*> k1 = Kids();
    UpdHook(0, 0, 0, 0);
    if (g_fourthReused != 1 || t_made != 3 || t_destroyed != 0 || t_posts != 4 || Kids() != k1 || g_kept.valid || g_fourthFallbacks != 0)
        fail |= 0x8000;
    // a second page update (the player switches pages later): stock, nothing to re-use
    UpdHook(0, 0, 0, 0);
    if (g_fourthReused != 1 || t_made != 6 || t_destroyed != 3 || g_fourthNo[kNoRecord] != 1) fail |= 0x8000;
    // 16: within 8 interface updates: re-used; after 9: dropped (aged), the fourth build runs stock
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    t_blockKind = 9;
    for (int i = 0; i < 8; ++i) UiHook(TIm(), 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    const bool at8 = g_fourthReused == 1 && t_made == 3;
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    t_blockKind = 9;
    for (int i = 0; i < 9; ++i) UiHook(TIm(), 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    if (!at8 || g_fourthReused != 0 || g_fourthNo[kNoAged] != 1 || t_made != 6 || t_destroyed != 3) fail |= 0x10000;
    // 17: another writer changed a kept tile's trait (or its children) after our build: the tile hash differs, stock
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFAE, 99.0f);
    UpdHook(0, 0, 0, 0);
    const bool hash1 = g_fourthNo[kNoHash] == 1 && g_fourthReused == 0 && t_made == 6 && t_destroyed == 3 && !g_kept.valid;
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    Attach(reinterpret_cast<FakeTile*>(Kids()[2]), NewFake("stranger"));
    UpdHook(0, 0, 0, 0);
    if (!hash1 || g_fourthNo[kNoHash] != 1 || g_fourthReused != 0) fail |= 0x20000;
    // 18: the fourth build skips a write build 1 made (a conditional trait): other trait writes -> built again as stock; the
    // new tile lacks the trait, as stock
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    k1 = Kids();
    t_skipAt = 2;
    UpdHook(0, 0, 0, 0);
    {
        const std::vector<uint8_t*> k = Kids();
        bool overlap = false;
        for (uint8_t* x : k)
            for (uint8_t* y : k1) overlap |= x == y;
        if (g_fourthFallbacks != 1 || g_seqRefused != 1 || t_made != 6 || t_destroyed != 3 || overlap || k.size() != 3 || HasTrait(k[0], 0xFAF) ||
            !HasTrait(k[1], 0xFAF) || g_kept.valid)
            fail |= 0x40000;
    }
    // 19: a build that is not ours between the open and the fourth build ends the record
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    FakeBuild(0, 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    if (g_outside != 1 || g_fourthReused != 0 || g_fourthNo[kNoRecord] != 1 || t_made != 9) fail |= 0x80000;
    // 20: the fourth build on another thread: stock, the record untouched (then the record's thread finds the list changed)
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    std::thread([] { UpdHook(0, 0, 0, 0); }).join();
    const bool other = g_fourthNo[kNoRecord] == 1 && g_kept.valid && t_made == 6;
    UpdHook(0, 0, 0, 0);
    if (!other || g_fourthReused != 0 || g_fourthNo[kNoList] != 1 || g_kept.valid) fail |= 0x100000;
    // 21: verify (mode 2): the block's two re-using builds and the fourth build compared with their stock re-runs: equal
    ResetForTest();
    g_mode = 2;
    UiHook(TIm(), 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    if (g_verifyBuilds != 3 || g_verifyDiffs != 0 || g_verifySeqDiffs != 0 || g_verifyWriteDiffs != 0 || g_verifyIconDiffs != 0 ||
        g_verifyAddrDiffs != 9 || g_fourthReused != 1 || g_kept.valid || Kids().size() != 3)
        fail |= 0x200000;
    // 22: a second open before the fourth build: its own record serves the fourth build
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    UiHook(TIm(), 0, 0, 0);
    const std::vector<uint8_t*> k2 = Kids();
    UpdHook(0, 0, 0, 0);
    if (g_fourthReused != 1 || Kids() != k2 || t_made != 6) fail |= 0x400000;
    // 23: lab mode 3 (the block's builds only): nothing kept after the update, the fourth build stock
    ResetForTest();
    g_mode = 3;
    UiHook(TIm(), 0, 0, 0);
    const bool dropped = !g_kept.valid && g_reused == 2;
    UpdHook(0, 0, 0, 0);
    if (!dropped || g_fourthReused != 0 || t_made != 6) fail |= 0x800000;
    // 24: a marker comes through another template call site in the fourth build: different call -> stock again
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    t_altAt = 1;
    UpdHook(0, 0, 0, 0);
    if (g_fourthFallbacks != 1 || g_seqRefused != 0 || g_fourthReused != 0 || t_made != 3 + 2 + 3 || Kids().size() != 3) fail |= 0x1000000;
    // 25: fewer markers in the fourth build: stock again, no stale tile left
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    t_markers = 2;
    UpdHook(0, 0, 0, 0);
    if (g_fourthFallbacks != 1 || Kids().size() != 2 || t_destroyed != 3) fail |= 0x2000000;
    // 26: phase b not installed: nothing kept after the update
    ResetForTest();
    g_mode = 1;
    g_fourthOn = false;
    UiHook(TIm(), 0, 0, 0);
    const bool off = !g_kept.valid;
    UpdHook(0, 0, 0, 0);
    g_fourthOn = true;
    if (!off || g_fourthReused != 0 || t_made != 6) fail |= 0x4000000;
    // 27: the block's build 2 makes other trait writes than build 1 (phase a, now checked too): stock again
    ResetForTest();
    g_mode = 1;
    struct Skip {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_skipAt = 0;
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_pageFn = &Skip::Page;
    UiHook(TIm(), 0, 0, 0);
    g_pageFn = &FakePage;
    if (g_fallbacks != 1 || g_seqRefused != 1 || g_reused != 0) fail |= 0x8000000;
    // 28: the fourth build inside the same interface update as the block (after it): re-used
    ResetForTest();
    g_mode = 1;
    struct Same {
        static uint64_t Ui(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            ShowHook(0, 0, 0, 0);
            PageHook(0, 0, 0, 0);
            AllHook(0, 0, 0, 0);
            UpdHook(0, 0, 0, 0);
            return 0;
        }
    };
    g_uiTramp = &Same::Ui;
    UiHook(TIm(), 0, 0, 0);
    g_uiTramp = &FakeUi;
    if (g_fourthReused != 1 || t_made != 3 || g_kept.valid) fail |= 0x10000000;
    // 29: one tile hash per open (after the block's last build), one at the fourth build's check
    ResetForTest();
    g_mode = 1;
    g_hashN = 0;
    UiHook(TIm(), 0, 0, 0);
    const bool oneHash = g_hashN == 1 && g_kept.fourth;
    UpdHook(0, 0, 0, 0);
    if (!oneHash || g_hashN != 2 || g_fourthReused != 1) fail |= 0x20000000;
    // a block without its "all pages" call: builds 1-2 kept within the update, nothing for the fourth build (stock)
    ResetForTest();
    g_mode = 1;
    struct NoAll {
        static uint64_t Ui(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            ShowHook(0, 0, 0, 0);
            PageHook(0, 0, 0, 0);
            return 0;
        }
    };
    g_uiTramp = &NoAll::Ui;
    UiHook(TIm(), 0, 0, 0);
    g_uiTramp = &FakeUi;
    const bool noAll = g_reused == 1 && !g_kept.valid;
    UpdHook(0, 0, 0, 0);
    if (!noAll || g_fourthReused != 0 || g_fourthNo[kNoRecord] != 1 || t_made != 6) fail |= 0x20000000;
    // the interface manager's hover tile is a kept marker's child (or the marker): stock, which clears it through the
    // destructor; a hover tile elsewhere (the menu) does not refuse
    {
        std::vector<uint8_t> im(0x120, 0);
        ResetForTest();
        g_mode = 1;
        UiHook(reinterpret_cast<uint64_t>(im.data()), 0, 0, 0);
        FakeTile* const kid = NewFake("icon_child");
        Attach(reinterpret_cast<FakeTile*>(Kids()[1]), kid);
        g_kept.hash = HashTiles(t_parent->raw);  // the child stands for one the template made (part of the kept tree)
        *reinterpret_cast<uint8_t**>(im.data() + kImFocus) = kid->raw;
        UpdHook(0, 0, 0, 0);
        const bool hover = g_fourthNo[kNoHover] == 1 && g_fourthReused == 0 && t_destroyed == 3 && t_made == 6;
        ResetForTest();
        g_mode = 1;
        UiHook(reinterpret_cast<uint64_t>(im.data()), 0, 0, 0);
        *reinterpret_cast<uint8_t**>(im.data() + kImFocus) = nullptr;
        *reinterpret_cast<uint8_t**>(im.data() + kImHover) = t_menu->raw;
        *reinterpret_cast<uint8_t**>(im.data() + kImActive) = Kids()[0];
        UpdHook(0, 0, 0, 0);
        const bool active = g_fourthNo[kNoHover] == 1 && g_fourthReused == 0;
        ResetForTest();
        g_mode = 1;
        std::fill(im.begin(), im.end(), uint8_t{0});
        UiHook(reinterpret_cast<uint64_t>(im.data()), 0, 0, 0);
        *reinterpret_cast<uint8_t**>(im.data() + kImHover) = t_menu->raw;
        UpdHook(0, 0, 0, 0);
        if (!hover || !active || g_fourthNo[kNoHover] != 0 || g_fourthReused != 1) fail |= 0x20000000;
        g_im = nullptr;
    }
    // 30: the tile update adds an image tile's file width / height (0xFE7 / 0xFE8, 0 as in the game) after our build: still
    // re-used; verify (mode 2) leaves them out (0 differences); a non-zero size refuses (re-review S3-a); a neighbouring id
    // (0xFE9) or a changed file name still refuses
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFE7, 0.0f);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[2]), 0xFE8, 0.0f);
    UpdHook(0, 0, 0, 0);
    const bool derived1 = g_fourthReused == 1 && g_fourthNo[kNoHash] == 0 && t_made == 3;
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[2]), 0xFE8, 16.0f);
    UpdHook(0, 0, 0, 0);
    const bool sizeNz = g_fourthReused == 0 && g_fourthNo[kNoSize] == 1 && t_made == 6 && t_destroyed == 3;
    ResetForTest();
    g_mode = 2;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[0]), 0xFE7, 0.0f);
    UpdHook(0, 0, 0, 0);
    const bool derived2 = g_fourthReused == 1 && g_verifyBuilds == 3 && g_verifyDiffs == 0;
    // no interface manager known (re-review S3-c): refused, stock
    ResetForTest();
    g_mode = 1;
    UiHook(0, 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    const bool noIm = g_fourthReused == 0 && g_fourthNo[kNoHover] == 1 && t_made == 6;
    if (!sizeNz || !noIm) fail |= 0x20000000;
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFE9, 0.0f);
    UpdHook(0, 0, 0, 0);
    const bool neighbour = g_fourthReused == 0 && g_fourthNo[kNoHash] == 1;
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFE6, 3.0f);
    UpdHook(0, 0, 0, 0);
    if (!derived1 || !derived2 || !neighbour || g_fourthReused != 0 || g_fourthNo[kNoHash] != 1) fail |= 0x20000000;
    return fail;
}
}  // namespace

int MapIconBuildOnceTestLogic()
{
    if (g_installed) return 0x40000000;
    int fail = 0;
    g_testing = true;
    g_uiTramp = &FakeUi;
    g_showFn = &FakeShow;
    g_pageFn = &FakePage;
    g_allFn = &FakeAll;
    g_buildFn = &FakeBuild;
    g_instFn = &FakeInst;
    g_postFn = &FakePost;
    g_setF = &FakeSetF;
    g_setS = &FakeSetS;
    g_fourthOn = true;
    // 1: mode 1, one open: build 1 makes 3 tiles, builds 2 and 3 keep them (no teardown, no new tile), 3 posts
    ResetForTest();
    g_mode = 1;
    UiHook(TIm(), 0, 0, 0);
    std::vector<uint8_t*> k1 = Kids();
    if (t_builds != 3 || t_made != 3 || t_destroyed != 0 || t_posts != 3 || k1.size() != 3 || g_records != 1 || g_reused != 2 ||
        g_tilesReused != 6 || g_fallbacks != 0)
        fail |= 1;
    // 2: the next interface update: nothing carried over (build 1 tears down and makes new tiles, 2 and 3 keep those)
    UiHook(TIm(), 0, 0, 0);
    std::vector<uint8_t*> k2 = Kids();
    // (the record of the last update waits for the fourth build: kept, for that build only)
    if (t_made != 6 || t_destroyed != 3 || k2.size() != 3 || k2 == k1 || g_records != 2 || g_reused != 4 || !g_kept.valid || !g_kept.fourth)
        fail |= 2;
    // 3: a different marker count in build 2 (inputs changed): built again as stock, the tree is the stock one
    ResetForTest();
    g_mode = 1;
    struct Bump {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_markers = 4;
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_pageFn = &Bump::Page;
    UiHook(TIm(), 0, 0, 0);
    // build 1: 3 made; build 2 (4 markers): 3 kept + 1 new, mismatch at call 3 -> stock again: 3+1 torn down, 4 made;
    // build 3: stock (nothing kept after a fallback in the same update): 4 torn down, 4 made
    if (g_fallbacks != 1 || t_made != 3 + 1 + 4 + 4 || t_destroyed != 8 || Kids().size() != 4 || g_reused != 0 || t_posts != 4) fail |= 4;
    g_pageFn = &FakePage;
    // 4: fewer markers in build 2: k != kept -> stock again (no stale tile left)
    ResetForTest();
    g_mode = 1;
    struct Drop1 {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_markers = 2;
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_pageFn = &Drop1::Page;
    UiHook(TIm(), 0, 0, 0);
    if (g_fallbacks != 1 || Kids().size() != 2 || t_destroyed != 3 + 2) fail |= 8;
    g_pageFn = &FakePage;
    // 5: another template name at call 2: mismatch -> stock again
    ResetForTest();
    g_mode = 1;
    struct Tmpl {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_tmpl = "modded_icon";
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_pageFn = &Tmpl::Page;
    UiHook(TIm(), 0, 0, 0);
    if (g_fallbacks != 1 || Kids().size() != 3) fail |= 16;
    g_pageFn = &FakePage;
    // 6: a build outside the block between build 1 and 2: stock, ends the kept build; builds 2 records, 3 keeps
    ResetForTest();
    g_mode = 1;
    t_blockKind = 1;
    UiHook(TIm(), 0, 0, 0);
    if (g_outside != 1 || g_records != 2 || g_reused != 1 || t_made != 9 || Kids().size() != 3) fail |= 32;
    // 7: a stranger child added between builds: the kept build no longer matches (stock)
    ResetForTest();
    g_mode = 1;
    t_blockKind = 2;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 1 || g_records != 2 || Kids().size() != 3) fail |= 64;
    // 8: two children per template call (a modded template): never kept
    ResetForTest();
    g_mode = 1;
    t_twoPerCall = 1;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 0 || g_shapeRefused != 3 || g_records != 3) fail |= 128;
    // 9: mode 0: all stock; another thread: all stock
    ResetForTest();
    g_mode = 0;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 0 || g_records != 0 || t_made != 9) fail |= 256;
    ResetForTest();
    g_mode = 1;
    g_owner = GetCurrentThreadId() ^ 0x5A5A;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 0 || g_records != 0 || t_made != 9) fail |= 512;
    // 10: verify (mode 2): builds 2 and 3 re-use, then run again stock and compare: equal (only the IconAddress texts
    // differ); 3 made by build 1 + 3 by each stock re-run; posts: 1 + 2 per verified build
    ResetForTest();
    g_mode = 2;
    UiHook(TIm(), 0, 0, 0);
    if (g_verifyBuilds != 2 || g_verifyDiffs != 0 || g_verifySeqDiffs != 0 || g_verifyIconDiffs != 0 || g_verifyAddrDiffs != 6 ||
        g_verifyItems == 0 || t_made != 9 || t_destroyed != 6 || g_reused != 2 || t_posts != 5 || Kids().size() != 3)
        fail |= 1024;
    // a trait only build 1 sets (a re-used tile would keep it, a new tile has none): build 2's trait writes differ from build
    // 1's, so build 2 runs again as stock (no verify for it; build 3 stock too after the fallback)
    ResetForTest();
    g_mode = 2;
    t_extra = 1;
    struct Val {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_extra = 0;
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_pageFn = &Val::Page;
    UiHook(TIm(), 0, 0, 0);
    if (g_fallbacks != 1 || g_seqRefused != 1 || g_verifyBuilds != 0) fail |= 2048;
    g_pageFn = &FakePage;
    // another writer sets a trait on a kept tile between build 1 and 2 (not the build's write): verify finds it in build 2
    // (the stock re-run's new tile lacks it), not in build 3 (it re-uses the re-run's tiles)
    ResetForTest();
    g_mode = 2;
    t_blockKind = 3;
    UiHook(TIm(), 0, 0, 0);
    if (g_verifyBuilds != 2 || g_verifyDiffs == 0 || g_verifyWriteDiffs != 0) fail |= 2048;
    // a value changed between builds is written into the re-used tiles and the new ones alike: equal
    ResetForTest();
    g_mode = 2;
    struct Val2 {
        static uint64_t All(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            t_value = 2.0f;
            return BuildHook(0, 0, 0, 0);
        }
    };
    g_allFn = &Val2::All;
    UiHook(TIm(), 0, 0, 0);
    if (g_verifyBuilds != 2 || g_verifyDiffs != 0) fail |= 8192;
    g_allFn = &FakeAll;
    // a template call that makes no tile in build 1: nothing kept (stock tries again)
    ResetForTest();
    g_mode = 1;
    t_nullAt = 1;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 0 || g_shapeRefused != 3) fail |= 16384;
    // 11: nested interface update: nothing kept across it
    ResetForTest();
    g_mode = 1;
    struct Nest {
        static uint64_t Page(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            UiHook(TIm(), 0, 0, 0);  // re-entered: drops what was kept (and its own block keeps nothing at depth 2)
            return BuildHook(0, 0, 0, 0);
        }
    };
    struct NestUi {
        static uint64_t Ui(uint64_t, uint64_t, uint64_t, uint64_t) { return 0; }
    };
    // the inner update must not run the fake block again: swap the trampoline while nested
    g_pageFn = &Nest::Page;
    struct Outer {
        static uint64_t Ui(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            ShowHook(0, 0, 0, 0);
            g_uiTramp = &NestUi::Ui;
            PageHook(0, 0, 0, 0);
            g_uiTramp = &Outer::Ui;
            AllHook(0, 0, 0, 0);
            return 0;
        }
    };
    g_uiTramp = &Outer::Ui;
    UiHook(TIm(), 0, 0, 0);
    if (g_reused != 1 || g_records != 2) fail |= 4096;  // build 2 records after the nested call, build 3 keeps it
    g_uiTramp = &FakeUi;
    g_pageFn = &FakePage;
    fail |= FourthTests();
    ResetForTest();
    for (FakeTile* t : t_tiles) delete t;
    for (char* n : t_names) free(n);
    t_tiles.clear(), t_names.clear();
    g_mode = 0;
    g_owner = 0;
    g_testing = false;
    g_uiTramp = g_showFn = g_pageFn = g_allFn = g_buildFn = g_instFn = nullptr;
    g_postFn = nullptr;
    g_setF = nullptr;
    g_setS = nullptr;
    g_fourthOn = false;
    g_records = g_reused = g_tilesReused = g_fallbacks = g_shapeRefused = g_outside = g_seqRefused = 0;
    g_fourthReused = g_fourthFallbacks = 0;
    for (auto& x : g_fourthNo) x = 0;
    return fail;
}

// MapTileCarry (plan 7.1-7.9): the record of one open serves the next open's first build and the page builds in between.
namespace {
bool NoOverlap(const std::vector<uint8_t*>& a, const std::vector<uint8_t*>& b)
{
    for (uint8_t* x : a)
        for (uint8_t* y : b)
            if (x == y) return false;
    return true;
}
// One open, then `idle` interface updates without the map's block (the map closed; more than the 8-update age), carry on.
std::vector<uint8_t*> CarryOpen(int carry, int idle)
{
    ResetForTest();
    g_mode = 1;
    g_carry = carry;
    UiHook(TIm(), 0, 0, 0);
    std::vector<uint8_t*> k = Kids();
    t_blockKind = 9;
    for (int i = 0; i < idle; ++i) UiHook(TIm(), 0, 0, 0);
    t_blockKind = 0;
    return k;
}
int CarryTests()
{
    int fail = 0;
    // 1 (7.1, 7.2): the record outlives 9 updates without the block; the next open's first build re-uses build 1's tiles (no
    // teardown, no new tile, its posts go out), builds 2 and 3 re-use them as before, and the record waits again
    std::vector<uint8_t*> k1 = CarryOpen(1, 9);
    const bool alive = g_kept.valid && g_kept.fourth;
    UiHook(TIm(), 0, 0, 0);
    if (!alive || g_carryReused != 1 || g_reused != 4 || t_made != 3 || t_destroyed != 0 || t_posts != 6 || Kids() != k1 || !g_kept.valid ||
        !g_kept.fourth || g_carryFallbacks != 0)
        fail |= 1;
    // 2 (7.4, 7.7): page builds re-use and renew the record (twice), then the next open re-uses through the page build's record
    UpdHook(0, 0, 0, 0);
    const bool page1 = g_fourthReused == 1 && g_kept.valid && g_kept.page && g_kept.fourth && g_pageKept == 1;
    UpdHook(0, 0, 0, 0);
    const bool page2 = g_fourthReused == 2 && g_pageKept == 2 && t_made == 3;
    t_blockKind = 9;
    for (int i = 0; i < 9; ++i) UiHook(TIm(), 0, 0, 0);
    t_blockKind = 0;
    UiHook(TIm(), 0, 0, 0);
    if (!page1 || !page2 || g_carryReused != 2 || t_made != 3 || t_destroyed != 0 || Kids() != k1 || g_kept.page) fail |= 2;
    // 3 (7.3): refusals before the carried build: another writer's trait (hash), a non-zero picture size, an extra child
    // (list), the hover tile under the parent, a new menu, a new parent: each a stock build, recorded anew
    {
        int bad = 0;
        k1 = CarryOpen(1, 2);
        SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFAE, 99.0f);
        UiHook(TIm(), 0, 0, 0);
        if (g_carryNo[kNoHash] != 1 || g_carryReused != 0 || t_made != 6 || t_destroyed != 3 || !NoOverlap(Kids(), k1) || g_reused != 4 ||
            g_records != 2 || !g_kept.valid)
            bad |= 1;
        k1 = CarryOpen(1, 2);
        SetTrait(reinterpret_cast<FakeTile*>(Kids()[0]), 0xFE7, 4.0f);
        UiHook(TIm(), 0, 0, 0);
        if (g_carryNo[kNoSize] != 1 || g_carryReused != 0 || t_made != 6) bad |= 2;
        k1 = CarryOpen(1, 2);
        SetTrait(reinterpret_cast<FakeTile*>(Kids()[0]), 0xFE7, 0.0f);  // a picture size of 0 (as in the game): re-used
        SetTrait(reinterpret_cast<FakeTile*>(Kids()[2]), 0xFE8, 0.0f);
        UiHook(TIm(), 0, 0, 0);
        if (g_carryReused != 1 || t_made != 3) bad |= 4;
        k1 = CarryOpen(1, 2);
        Attach(t_parent, NewFake("stranger"));
        UiHook(TIm(), 0, 0, 0);
        if (g_carryNo[kNoList] != 1 || g_carryReused != 0 || t_made != 6) bad |= 8;
        k1 = CarryOpen(1, 2);
        {
            std::vector<uint8_t> im(0x120, 0);
            uint8_t* const hov = reinterpret_cast<uint8_t*>(reinterpret_cast<FakeNode*>(At(Kids()[1], kHead))->tile->raw);
            memcpy(im.data() + kImHover, &hov, 8);
            UiHook(reinterpret_cast<uint64_t>(im.data()), 0, 0, 0);
        }
        if (g_carryNo[kNoHover] != 1 || g_carryReused != 0 || t_made != 6) bad |= 16;
        k1 = CarryOpen(1, 2);
        t_menu = NewFake("MapMenu");  // the menu made again (exe+0x655E010): a new menu and its new marker parent
        t_parent = NewFake("map_world_icons");
        SetP(t_parent, kParent, t_menu);
        UiHook(TIm(), 0, 0, 0);
        if (g_carryNo[kNoMenu] != 1 || g_carryReused != 0 || t_made != 6 || t_destroyed != 0 || Kids().size() != 3) bad |= 32;
        k1 = CarryOpen(1, 2);
        t_parent = NewFake("map_world_icons");  // the same menu, a fresh parent
        SetP(t_parent, kParent, t_menu);
        UiHook(TIm(), 0, 0, 0);
        if (g_carryNo[kNoMenu] != 1 || g_carryReused != 0 || t_made != 6) bad |= 64;
        if (bad) fail |= 4 | (bad << 16);
    }
    // 4 (7.5): a build that is not ours while the map is closed ends the record: the next open builds as stock
    k1 = CarryOpen(1, 2);
    FakeBuild(0, 0, 0, 0);
    const bool ended = g_outside == 1 && !g_kept.valid;
    UiHook(TIm(), 0, 0, 0);
    if (!ended || g_carryReused != 0 || g_records != 2 || t_made != 9) fail |= 8;
    // 5 (7.7): a refused page build (hash) runs stock and records: the next page build and the next open re-use its tiles;
    // a page build with no record at all records too
    k1 = CarryOpen(1, 0);
    SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFAE, 99.0f);
    UpdHook(0, 0, 0, 0);
    const bool rec1 = g_fourthNo[kNoHash] == 1 && g_fourthReused == 0 && t_made == 6 && g_kept.valid && g_kept.page && g_kept.fourth;
    std::vector<uint8_t*> k2 = Kids();
    UpdHook(0, 0, 0, 0);
    const bool rec2 = g_fourthReused == 1 && t_made == 6 && Kids() == k2;
    UiHook(TIm(), 0, 0, 0);
    const bool rec3 = g_carryReused == 1 && t_made == 6 && Kids() == k2;
    ResetForTest();
    g_mode = 1;
    g_carry = 1;
    g_im = reinterpret_cast<uint8_t*>(TIm());  // an interface update ran before (the game's g_im stays set after one)
    g_uiTid = Tid();                           // ... on this thread
    UpdHook(0, 0, 0, 0);
    const bool rec4 = g_fourthNo[kNoRecord] == 1 && t_made == 3 && g_kept.valid && g_kept.page;
    k2 = Kids();
    UpdHook(0, 0, 0, 0);
    if (!rec1 || !rec2 || !rec3 || !rec4 || g_fourthReused != 1 || t_made != 3 || Kids() != k2) fail |= 16;
    // 6 (7.8): the carried build skips a write the kept build made (a conditional trait): built again as stock, nothing kept
    // for the rest of that update (builds 2 and 3 stock), no kept tile survives
    k1 = CarryOpen(1, 2);
    t_skipAt = 2;
    UiHook(TIm(), 0, 0, 0);
    if (g_carryFallbacks != 1 || g_seqRefused != 1 || g_carryReused != 0 || !NoOverlap(Kids(), k1) || Kids().size() != 3 || HasTrait(Kids()[0], 0xFAF))
        fail |= 32;
    t_skipAt = -1;
    // 7 (7.9): MapTileCarry 0 (and MapTileCarry 1 with mode 3): the record is aged out as before, the next open builds anew
    k1 = CarryOpen(0, 9);
    UiHook(TIm(), 0, 0, 0);
    const bool off0 = g_carryReused == 0 && t_made == 6 && NoOverlap(Kids(), k1) && g_carryNo[kNoHash] == 0;
    ResetForTest();
    g_mode = 3;
    g_carry = 1;
    UiHook(TIm(), 0, 0, 0);
    UiHook(TIm(), 0, 0, 0);
    if (!off0 || g_carryReused != 0 || t_made != 6) fail |= 64;
    // 8: lab verify (MapTileCarry 2, review S2-1): only a carried build whose tiles have come through 3 opens is re-run as
    // stock and compared, a block build and then a page build in turn; the others run as MapTileCarry 1; equal; the re-run's
    // tiles are kept (their count starts again)
    k1 = CarryOpen(2, 2);
    UiHook(TIm(), 0, 0, 0);
    UiHook(TIm(), 0, 0, 0);
    const bool notYet = g_verifyBuilds == 0 && g_carryReused == 2 && t_made == 3 && g_kept.hops == 2;
    UiHook(TIm(), 0, 0, 0);
    const bool blk = g_verifyBuilds == 1 && g_carryVerifies == 1 && g_carryVerifyDeep == 1 && g_carryVerifyMaxHop == 3 && g_carryVerifyDiffs == 0 &&
                     t_made == 6 && g_kept.valid && g_kept.hops == 0;
    for (int i = 0; i < 3; ++i) {
        UpdHook(0, 0, 0, 0);
        UiHook(TIm(), 0, 0, 0);
    }
    const bool pgNot = g_verifyBuilds == 1 && g_kept.hops == 3 && g_kept.pages == 3;
    UpdHook(0, 0, 0, 0);
    if (!notYet || !blk || !pgNot || g_verifyBuilds != 2 || g_carryVerifyDeep != 2 || g_carryVerifyDiffs != 0 || g_verifyDiffs != 0 ||
        g_verifySeqDiffs != 0 || g_verifyIconDiffs != 0 || g_verifyIcons == 0 || g_carryReused != 6 || t_made != 9 || !g_kept.valid || g_kept.hops != 0)
        fail |= 128;
    // 9: one page build after the open within the same update's age (phase b's own case) is unchanged with carry on: re-used,
    // and the record now stays (for the next page build or open)
    k1 = CarryOpen(1, 0);
    UpdHook(0, 0, 0, 0);
    if (g_fourthReused != 1 || t_made != 3 || !g_kept.valid || !g_kept.page) fail |= 256;
    // 10: a page build inside an interface update, then the block: the block's build 1 takes the full check (page record),
    // carried; with a write on a kept tile in between, refused for the hash
    struct PageFirst {
        static uint64_t Ui(uint64_t, uint64_t, uint64_t, uint64_t)
        {
            UpdHook(0, 0, 0, 0);
            if (t_blockKind == 7) SetTrait(reinterpret_cast<FakeTile*>(Kids()[1]), 0xFAE, 42.0f);
            ShowHook(0, 0, 0, 0);
            PageHook(0, 0, 0, 0);
            AllHook(0, 0, 0, 0);
            return 0;
        }
    };
    k1 = CarryOpen(1, 0);
    g_uiTramp = &PageFirst::Ui;
    UiHook(TIm(), 0, 0, 0);
    const bool pf1 = g_fourthReused == 1 && g_carryReused == 1 && t_made == 3 && Kids() == k1;
    g_uiTramp = &FakeUi;  // CarryOpen's own open runs the plain block
    k1 = CarryOpen(1, 0);
    g_uiTramp = &PageFirst::Ui;
    t_blockKind = 7;  // (FakeUi is not used here)
    UiHook(TIm(), 0, 0, 0);
    t_blockKind = 0;
    g_uiTramp = &FakeUi;
    if (!pf1 || g_fourthReused != 1 || g_carryNo[kNoHash] != 1 || g_carryReused != 0 || t_made != 6) fail |= 512;
    // 11: a record of this update's own block that the plain check refuses (an extra child between builds): recorded anew,
    // no carry check
    k1 = CarryOpen(1, 0);
    t_blockKind = 2;
    UiHook(TIm(), 0, 0, 0);
    t_blockKind = 0;
    uint64_t cnoSum = 0;
    for (auto& x : g_carryNo) cnoSum += x;
    if (g_carryReused != 1 || cnoSum != 0 || g_records != 2 || t_made != 6) fail |= 1024;
    // 12: MapTileCarry 1 -> 0 live with a young page record: the next page build re-uses it once (phase b), then nothing is
    // kept and the next open builds anew
    k1 = CarryOpen(1, 0);
    UpdHook(0, 0, 0, 0);
    g_carry = 0;
    UpdHook(0, 0, 0, 0);
    const bool off1 = g_fourthReused == 2 && !g_kept.valid && t_made == 3;
    UiHook(TIm(), 0, 0, 0);
    if (!off1 || g_carryReused != 0 || t_made != 6) fail |= 2048;
    // 13: a page build on another thread with no record: stock, nothing recorded (review S3-1); the open then records as usual
    ResetForTest();
    g_mode = 1;
    g_carry = 1;
    g_im = reinterpret_cast<uint8_t*>(TIm());
    g_uiTid = Tid();
    std::thread([] { UpdHook(0, 0, 0, 0); }).join();
    const bool other = !g_kept.valid && g_recTid == 0 && g_fourthNo[kNoRecord] == 1 && t_made == 3;
    UiHook(TIm(), 0, 0, 0);
    if (!other || g_records != 1 || g_reused != 2 || t_made != 6) fail |= 4096;
    // 14: MapIconBuildOnce 1 -> 3 live with a carried record: the block builds as mode 3 (no carry, review S3-5)
    k1 = CarryOpen(1, 2);
    g_mode = 3;
    UiHook(TIm(), 0, 0, 0);
    if (g_carryReused != 0 || t_made != 6 || !NoOverlap(Kids(), k1)) fail |= 8192;
    // 15: a three-open chain (open, page, open, page, open) whose third carried build changes its write sequence: stock
    k1 = CarryOpen(1, 0);
    UpdHook(0, 0, 0, 0);
    UiHook(TIm(), 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    UiHook(TIm(), 0, 0, 0);
    UpdHook(0, 0, 0, 0);
    const bool chain = g_carryReused == 2 && g_fourthReused == 3 && t_made == 3 && g_kept.hops == 2 && g_kept.pages == 3;
    t_skipAt = 2;
    UiHook(TIm(), 0, 0, 0);
    t_skipAt = -1;
    if (!chain || g_carryFallbacks != 1 || g_seqRefused != 1 || g_carryReused != 2 || !NoOverlap(Kids(), k1)) fail |= 16384;
    return fail;
}
}  // namespace

int MapTileCarryTestLogic()
{
    if (g_installed) return 0x40000000;
    g_testing = true;
    g_uiTramp = &FakeUi;
    g_showFn = &FakeShow;
    g_pageFn = &FakePage;
    g_allFn = &FakeAll;
    g_buildFn = &FakeBuild;
    g_instFn = &FakeInst;
    g_postFn = &FakePost;
    g_setF = &FakeSetF;
    g_setS = &FakeSetS;
    g_fourthOn = true;
    const int fail = CarryTests();
    ResetForTest();
    for (FakeTile* t : t_tiles) delete t;
    for (char* n : t_names) free(n);
    t_tiles.clear(), t_names.clear();
    g_mode = 0;
    g_carry = 0;
    g_owner = 0;
    g_testing = false;
    g_uiTramp = g_showFn = g_pageFn = g_allFn = g_buildFn = g_instFn = nullptr;
    g_postFn = nullptr;
    g_setF = nullptr;
    g_setS = nullptr;
    g_fourthOn = false;
    return fail;
}

// The teardown thunk's bytes on real memory, through a small caller that sets rax (parent) and r15 (menu) as the game
// does and reports the path: 0/1 = the game's teardown (ZF of test rbx), 2 = resumed past the teardown (rbx = 0).
namespace {
int t_decide = 0;
uint8_t* t_gotParent = nullptr;
uint8_t* t_gotMenu = nullptr;
int TestDecide(uint8_t* parent, uint8_t* menu)
{
    t_gotParent = parent;
    t_gotMenu = menu;
    return t_decide;
}
}  // namespace

int MapIconBuildOnceTestThunk()
{
    int fail = 0;
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!mem) return 0x40000000;
    uint8_t* const caller = mem + 128;
    // caller(parent rcx, menu rdx, out r8): push rbx; push r15; push r12; mov r12,r8; mov r15,rdx; mov rax,rcx;
    // mov rbx,5555h; call thunk; setz [r12]; mov rax,rbx; jmp D; R: mov byte [r12],2; mov rax,rbx; D: pop r12; pop r15;
    // pop rbx; ret
    const uint8_t c[] = {0x53, 0x41, 0x57, 0x41, 0x54, 0x4D, 0x8B, 0xE0, 0x4C, 0x8B, 0xFA, 0x48, 0x8B, 0xC1, 0x48, 0xC7, 0xC3, 0x55,
                         0x55, 0x00, 0x00, 0xE8, 0, 0, 0, 0, 0x41, 0x0F, 0x94, 0x04, 0x24, 0x48, 0x8B, 0xC3, 0xEB, 0x08, 0x41, 0xC6,
                         0x04, 0x24, 0x02, 0x48, 0x8B, 0xC3, 0x41, 0x5C, 0x41, 0x5F, 0x5B, 0xC3};
    memcpy(caller, c, sizeof c);
    const int32_t rel = static_cast<int32_t>(mem - (caller + 0x1A));
    memcpy(caller + 0x16, &rel, 4);
    if (BuildTearThunk(mem, reinterpret_cast<const void*>(&TestDecide), caller + 0x24) != 0x40) fail |= 1;
    DWORD old;
    VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    using Caller = uint64_t (*)(uint8_t* parent, uint8_t* menu, uint8_t* out);
    const auto run = reinterpret_cast<Caller>(caller);
    alignas(16) uint8_t parent[0x80] = {};
    uint8_t menu[16] = {};
    uint8_t* const head = reinterpret_cast<uint8_t*>(uintptr_t{0x7777000});
    memcpy(parent + kHead, &head, 8);
    uint8_t out = 9;
    t_decide = 0;
    if (run(parent, menu, &out) != reinterpret_cast<uint64_t>(head) || out != 0 || t_gotParent != parent || t_gotMenu != menu) fail |= 2;
    uint8_t* const none = nullptr;
    memcpy(parent + kHead, &none, 8);
    if (run(parent, menu, &out) != 0 || out != 1) fail |= 4;  // empty list: ZF set, the game's je
    memcpy(parent + kHead, &head, 8);
    t_decide = 1;
    if (run(parent, menu, &out) != 0 || out != 2) fail |= 8;  // keep: resumed past the teardown with rbx = 0
    VirtualFree(mem, 0, MEM_RELEASE);
    return fail;
}

}  // namespace opf
