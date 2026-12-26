// TabPageAhead's two places in the game's code (S-051, worker tabpage 2026-12-24; the key itself: tab_page_ahead.h). Found by their bytes,
// read and called, never patched.
//
// Why they are needed: part of the Inventory page (its item preview) binds 16 old-style key events (debug functions) when it is made. They
// go into the player's input component, into UInputComponent::KeyBindings, not into the list the Enhanced Input events go to (UE 5.3
// InputKeyDelegateBinding.cpp). While the page waits they must not be there, and at the hand-out they must be bound as the game binds them.
//
//  1. UInputKeyDelegateBinding::BindToInputComponent (exe+0x3242A70): its loop over the component's earlier entries gives the array's offset
//     (+0xB8), the size of an entry (0x60) and TArray::RemoveAt for such entries (exe+0x3259DF0), which destroys them as the game does.
//  2. UUserWidget::NativeOnInitialized (exe+0x2BEAE20) calls UInputDelegateBinding::BindInputDelegates(class, component, object)
//     (exe+0x3241880): the game's own bind of everything a widget class has.
#include "common.h"

#include <cstring>

namespace opf {
namespace {
// mov rdx,[r13+keys] / cmp [rdx+r15+8],rdi / jne / the four modifier bits / cmp [rdx+r15+1],bl / jne / mov r9b,1 / lea rcx,[r13+keys] /
// mov r8d,1 / mov edx,esi / call RemoveAt / sub r15,60h
constexpr char kKeyLoop[] =
    "49 8B 95 ?? ?? 00 00 4A 39 7C 3A 08 75 47 42 8B 4C 3A 20 41 8B C6 33 C1 A8 01 75 39 41 8B C6 33 C1 A8 02 75 30 41 8B C6 33 C1 A8 04 75 27 "
    "41 8B C6 33 C1 A8 08 75 1E 42 38 5C 3A 01 75 17 41 B1 01 49 8D 8D ?? ?? 00 00 41 B8 01 00 00 00 8B D6 E8 ?? ?? ?? ?? 49 83 EF 60";
constexpr size_t kKeysOff1 = 3, kKeysOff2 = 68, kRemoveCall = 80;
// mov rax,[rcx] / mov rdi,rcx / call GetOwningPlayer / test / jz / mov rdx,[rax+InputComponent] / mov r8,rdi / mov rcx,[rdi+10h] / call / mov rsi,[rdi+10h]
constexpr char kBindCall[] = "48 8B 01 48 8B F9 FF 90 ?? ?? 00 00 48 85 C0 74 13 48 8B 90 ?? ?? 00 00 4C 8B C7 48 8B 4F 10 E8 ?? ?? ?? ?? 48 8B 77 10";
constexpr size_t kBindAt = 31;
}  // namespace

bool TabPageFindSites(const GameModule& game, TabPageSites* out)
{
    *out = TabPageSites{};
    const auto loop = FindAll(game.text, ParsePattern(kKeyLoop));
    const auto bind = FindAll(game.text, ParsePattern(kBindCall));
    if (loop.size() != 1 || bind.size() != 1) return false;
    int32_t a = 0, b = 0;
    memcpy(&a, loop[0] + kKeysOff1, 4), memcpy(&b, loop[0] + kKeysOff2, 4);
    uint8_t* const remove = RipTarget(loop[0] + kRemoveCall, 1, 5);
    uint8_t* const fn = RipTarget(bind[0] + kBindAt, 1, 5);
    if (a != b || a < 0x28 || a > 0xFF0 || a % 8 || !game.text.Contains(remove) || !game.text.Contains(fn)) return false;
    out->keys = a;
    out->removeAt = reinterpret_cast<TabPageSites::RemoveFn>(remove);
    out->bind = reinterpret_cast<TabPageSites::BindFn>(fn);
    return true;
}

}  // namespace opf
