// CrashReport's message box note (diagnostics/message_box_record.cpp, S-160) and HavokPickWarningGuard use the exe's
// MessageBoxA import: the note redirects its slot, the guard checks that the game's warning handler calls through that slot.
// Both orders on the mapped exe. Included by selftest.cpp inside its test body, after the guard's own test. Slots hold
// pointers only: no box function is called here, so no window can open. The behaviour with fakes is in CrashReportSelfTest.
{
    printf("\nMessage box note (CrashReport) with HavokPickWarningGuard\n");
    void** const slot = FindImportSlot(game.base, "USER32.dll", "MessageBoxA");
    void** const slotW = FindImportSlot(game.base, "USER32.dll", "MessageBoxW");
    void** const slotD = FindImportSlot(game.base, "USER32.dll", "CreateDialogParamW");
    Check(slot && slotW && slotD, "the exe's MessageBoxA, MessageBoxW and CreateDialogParamW imports found");
    const HMODULE u32 = LoadLibraryW(L"user32.dll");
    void* const realA = u32 ? reinterpret_cast<void*>(GetProcAddress(u32, "MessageBoxA")) : nullptr;
    if (slot && slotW && slotD && realA) {
        void *hookW, *hookA, *hookD;
        MessageBoxRecordTestHooks(&hookW, &hookA, &hookD);
        void* const saved[3] = {*slot, *slotW, *slotD};
        WritePointer(slot, realA);
        WritePointer(slotW, reinterpret_cast<void*>(GetProcAddress(u32, "MessageBoxW")));
        WritePointer(slotD, reinterpret_cast<void*>(GetProcAddress(u32, "CreateDialogParamW")));
        // the guard first (it is in place from the test above), then the note: both stay
        HavokPickGuardInfo before{}, after{};
        const bool had = HavokPickWarningGuardInfo(&before);
        void* const handler = game.base + 0x691B460;  // the game's own (the test above left its fake as the guard's original)
        Check(InstallMessageBoxRecord() == 3 && *slot == hookA && *slotW == hookW && *slotD == hookD, "message box note: the three imports redirected");
        Check(MessageBoxRecordBehind(*slot) == realA, "message box note: user32's MessageBoxA is behind it");
        Check(!had || (HavokPickWarningGuardInfo(&after) && *after.slot == before.hook), "pick warning guard first, then the note: the guard stays in place");
        // the note first, then the guard (the order in the game): the guard still knows the handler
        if (had) {
            WritePointer(before.slot, handler);
            Check(ApplyHavokPickWarningGuard() && HavokPickWarningGuardInfo(&after) && *after.slot == after.hook && after.original == handler,
                  "the note first, then the pick warning guard: the guard installs behind it");
        }
        // somebody else's function in the slot is still refused
        if (had) {
            WritePointer(before.slot, handler);
            WritePointer(slot, hookW);
            Check(!ApplyHavokPickWarningGuard(), "another function in the MessageBoxA slot: guard not installed");
            WritePointer(slot, hookA);
            Check(ApplyHavokPickWarningGuard(), "pick warning guard back in place");
        }
        WritePointer(slot, saved[0]);
        WritePointer(slotW, saved[1]);
        WritePointer(slotD, saved[2]);
        MessageBoxRecordTestSetup(nullptr, nullptr, nullptr, nullptr);
    }
}
