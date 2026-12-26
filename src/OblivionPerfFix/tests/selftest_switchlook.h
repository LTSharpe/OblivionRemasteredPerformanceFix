// SwitchLookRestoreFix self-test (S-120, GitHub #48 follow-up), included by selftest.cpp: the rules on fake objects through
// the hook itself (a fake GUObjectArray, the status-effect blueprint class and a child class, its two switch functions with
// their argument locals, the call's bytecode, meshes with material slots), then PrimitiveComponent.SetMaterial's and
// GetMaterial's exec functions on the mapped exe (build 19115871) and the entry detour on the private copy.
#pragma once
namespace switchlook {

static void Run(const GameModule& game)
{
    const int logic = SwitchLookRestoreTestLogic();
    if (logic) printf("  SwitchLookRestoreFix: check %d failed\n", logic);
    Check(logic == 0, "SwitchLookRestoreFix: one clean effect written as is; the report's Chameleon -> Invisibility -> Chameleon "
                      "restore puts the originals back on every slot; a fade-out restore between two starts corrected and the "
                      "next start's own restore normal; a re-cast (same instances) normal; a slot changed by something else "
                      "during the effect and a new original after it left as the game does them; another component's instance "
                      "and entry never written over; a gone original or a reused instance address not substituted; an "
                      "unknown status-effect instance not followed; other blueprints, other functions and other arguments not "
                      "looked at; off, off and on again (entries and both rings forgotten), off the game thread pass through; "
                      "table full (counted, a sweep of gone meshes frees it); start-up order: the class name before the class, "
                      "another blueprint's call, a status-effect call with a name still missing: nothing done and nothing "
                      "kept, followed once the names exist; a local of another property class: left alone; a freed original, "
                      "mesh or former instance with a new object at its address and index (another name or outer, no "
                      "serial): not taken for it; a game-made original (MaterialInstanceDynamic) kept from garbage collection "
                      "while its entry exists (root-set bit), released at the restore, the off switch, a new generation and when "
                      "the mesh's owner goes (PendingKill), never past the cap, the game's own root and assets left alone, one "
                      "object in two slots handed over and cleared at the off switch, an original marked garbage released, a "
                      "slot the game changed releases the hold but keeps the entry, a torn-down world or a prepared level up "
                      "the outer chain released in the pre-collection hook (PendingKill), nothing rooted without that hook; one "
                      "object in two slots of a going character released before the collection (no hand-over to a going or "
                      "changed slot), two changed slots released once (no back and forth) and taken again once one shows its "
                      "instance, the key off seen by the pre-collection sweep, that sweep off the game thread does nothing; two "
                      "meshes with one saved list: each gets its own original back (either order, also after an overlap), not "
                      "when its original was taken anew mid-effect; an instance still in the saved list after a corrected restore "
                      "(the next start of the same effect reuses it) gives the original, not taken as an original itself, "
                      "never another component's; a second restore of a restored slot (re-cast, then the effect's end) "
                      "keeps each mesh's own original, a changed slot or another component's restore left to the game; a hold handed "
                      "to the fine slot of the same object in the sweep (forward and back), the going character's held entry "
                      "forgotten and its unheld sibling kept, the root count equal to the rooted entries; Phase B: the "
                      "first-person sword's ray tracing (off), custom depth and dither (off) back after one effect, the "
                      "third-person sword's ray tracing as the game writes it, an overlap and a stuck restore with a start "
                      "over it, a repeat restore, a first/third-person switch during the effect (ray tracing left to the game), "
                      "another blueprint's write and a flag changed meanwhile (left to the game), the key on mid-effect "
                      "(nothing remembered), an overlay or game-made instance told apart, everything put back at once, a "
                      "flag's name missing (that flag only left to the game), key off and off the game thread passed through, "
                      "a reused component address and a restore call of another form not used; a second start after a view "
                      "change forgets the value (the game's at the restore), a repeat restore after a flag changed since "
                      "leaves it to the game; an effect gone without the component's end (S-124): nothing while the effect "
                      "is listed, fading or starting, the originals and flags back on the third idle sweep, a late restore "
                      "of the instance corrected, a slot showing another material, a gone original or form, a missing name, "
                      "the key off and off the game thread: nothing written");
    Check(logic == 0 || logic < 110 || logic > 125,
          "SwitchLookApplyFix: the blueprint class's and a child class's ticks hooked at a component's first call and still "
          "run; a normal fade-in (the game's apply seen, no call); a fade-in ended without the apply = the component's own "
          "function called once through ProcessEvent at that frame's end, its SetMaterial call followed, then the fade "
          "value set to 1.0; the same when "
          "the first tick is the last; a fade-out, the switch not wanted, no form, a form or actor being destroyed = no "
          "call; a restore after an apply unmarks it; the start's sign watched, judged 0.5 s later when no fade was seen; "
          "other calls are no sign; the key switched on mid-fade and a full table: no watch; off the game thread and key "
          "off; another object at the component's address; 30 s of fading given up; the function with a parameter = "
          "nothing hooked or called; on a character the call only while its effect list holds an effect that switches "
          "materials (none, or not readable = no call), an owner without a list = called");
    SwitchLookRestoreInfo si{};
    const bool found = FindSwitchLookRestore(&si);
    Check(found, "SwitchLookRestoreFix: SetMaterial / GetMaterial exec functions (by name and shape), FName, GUObjectArray found");
    if (found && game.timeDateStamp == 0xF19077A4u) {
        Check(si.exec - game.base == 0x2D88850 && si.getExec - game.base == 0x2D840A0,
              "SwitchLookRestoreFix: the exec functions at exe+0x2D88850 / exe+0x2D840A0 (build 19115871)");
        Check(si.setSlot == 0x668 && si.getSlot == 0x658, "SwitchLookRestoreFix: SetMaterial's virtual +0x668, GetMaterial's +0x658");
        Check(si.bitExec[0] && si.bitExec[1] && si.bitExec[2] && si.bitExec[0] - game.base == 0x2D89C10 &&
                  si.bitExec[1] - game.base == 0x2D89350 && si.bitExec[2] - game.base == 0x2D87D90,
              "SwitchLookRestoreFix: SetVisibleInRayTracing / SetRenderCustomDepth / SetDoDither's exec functions at exe+0x2D89C10 / "
              "0x2D89350 / 0x2D87D90 (build 19115871)");
        Check(si.bitSet[0] && si.bitSet[1] && si.bitSet[2] && si.bitSet[0] - game.base == 0x30473F0 &&
                  si.bitSet[1] - game.base == 0x30460B0 && si.bitSet[2] - game.base == 0x3044B20,
              "SwitchLookRestoreFix: their native setters at exe+0x30473F0 / 0x30460B0 / 0x3044B20 (build 19115871)");
    }
    if (Installed(found && InstallSwitchLookRestore(true), "SwitchLookRestoreFix (switch look restore)")) {
        Check(si.exec[0] == 0xE9, "SwitchLookRestoreFix: SetMaterial's exec starts with the detour's jmp");
        Check(InstallSwitchLookRestore(true), "SwitchLookRestoreFix: a second install finds it in place");
        Check(si.bitExec[0] && si.bitExec[1] && si.bitExec[2] && si.bitExec[0][0] == 0xE9 && si.bitExec[1][0] == 0xE9 &&
                  si.bitExec[2][0] == 0xE9,
              "SwitchLookRestoreFix: the three flag setters' exec functions start with the detours' jmp");
        SwitchLookRestoreInfo s2{};
        FindSwitchLookRestore(&s2);
        Check(s2.preGcExit && s2.preGcExit[0] == 0xE9 && s2.preGcExit[5] == 0xC3,
              "SwitchLookRestoreFix: the pre-collection delegate's exit jumps to the sweep (its ret left behind the jmp)");
        if (game.timeDateStamp == 0xF19077A4u)
            Check(s2.preGcExit - game.base == 0x3326250, "SwitchLookRestoreFix: the pre-collection delegate's exit at exe+0x3326250 (build 19115871)");
        if (s2.preGcExit && s2.preGcStub) {
            int32_t rel = 0;
            memcpy(&rel, s2.preGcExit + 1, 4);
            void* to = nullptr;
            memcpy(&to, s2.preGcStub + 11, 8);
            const uint8_t stub[7] = {0x48, 0x83, 0xC4, 0x20, 0x5B, 0xFF, 0x25};
            Check(s2.preGcExit + 5 + rel == s2.preGcStub && !memcmp(s2.preGcStub, stub, 7) && to == s2.preGcHook,
                  "SwitchLookRestoreFix: the exit's jmp reaches the stub (`add rsp,20h; pop rbx; jmp [sweep]`)");
            // run the patched handler once on the private copy (its counters zero: no level is prepared, straight to the exit)
            uint8_t* const h = s2.preGcExit - 0x80;
            auto rip = [](uint8_t* ins, size_t dispAt, size_t len) {
                int32_t d = 0;
                memcpy(&d, ins + dispAt, 4);
                return ins + len + d;
            };
            uint32_t prepared = 1, num = 1, max = 1;
            memcpy(&prepared, rip(h + 0x06, 2, 6), 4);
            memcpy(&num, rip(h + 0x0C, 2, 6), 4);
            memcpy(&max, rip(h + 0x55, 2, 7), 4);
            if (!prepared && !num && !max) {
                const uint64_t before = SwitchLookRestorePreGcCalls();
                reinterpret_cast<void (*)()>(h)();
                Check(SwitchLookRestorePreGcCalls() == before + 1,
                      "SwitchLookRestoreFix: the patched pre-collection handler runs to its exit, the stub and the sweep, and returns");
            } else {
                Check(false, "SwitchLookRestoreFix: the private copy's level counters are not zero (handler not run)");
            }
        }
        // SwitchLookApplyFix: no code patch of its own (ProcessEvent found; the tick is hooked in game, once the class is loaded)
        if (Installed(InstallSwitchLookApply(), "SwitchLookApplyFix (a missed material switch applied)")) {
            SwitchLookApplyInfo ai{};
            SwitchLookApplyState(&ai);
            Check(ai.installed && ai.processEvent && ai.processEvent == FindProcessEvent() && game.text.Contains(ai.processEvent) &&
                      !ai.tickFn && !ai.fades,
                  "SwitchLookApplyFix: installed with UObject::ProcessEvent found in the game's code, nothing hooked yet");
            Check(InstallSwitchLookApply(), "SwitchLookApplyFix: a second install finds it in place");
            SetSwitchLookApplyFix(true);
            SetSwitchLookApplyFix(false);
        }
        SetSwitchLookRestoreFix(false);
    }
}

}  // namespace switchlook
