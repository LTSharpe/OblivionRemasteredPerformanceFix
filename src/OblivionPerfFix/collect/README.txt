OblivionPerfFix report tool
===========================

You only need this when we ask for a report (a crash, a hang or a bug). It is not needed to use the fix.

How to run it
  1. Extract this zip anywhere (your Desktop is fine). It does not have to go into the game folder.
  2. Double-click OblivionPerfFix-CollectReport.bat.
     (Or right-click OblivionPerfFix-CollectReport.ps1 > Run with PowerShell.)
  3. It makes ONE zip, OblivionPerfFix-report-<date>.zip, next to itself (at most 10 MB), opens the folder with it
     selected, and copies a short summary to the clipboard. Paste the summary into your bug report and attach the zip
     (or share it as a link when asked).

It finds the game by itself: Steam (also other library folders), Xbox / PC Game Pass (XboxGames on any drive) and the
OBSE\Plugins folder. If it cannot, give it the folder that holds version.dll as an argument, for example
  OblivionPerfFix-CollectReport.bat "D:\Games\Oblivion Remastered\OblivionRemastered\Binaries\Win64"
It also still works when it sits next to the DLL, as in OblivionPerfFix 2.0.1 and earlier.

What it reads
  - the mod's OblivionPerfFix.log, OblivionPerfFix-crash.txt, OblivionPerfFix.ini
    and OblivionPerfFixCustom.ini (your own settings);
  - the game's Engine.ini and GameUserSettings.ini, and the text files of the game's newest crash folders
    (Documents\My Games\Oblivion Remastered\Saved\Crashes) and the game's own
    log (Saved\Logs\OblivionRemastered.log);
  - names, sizes and dates (not contents) of the files in the game's program folder, and the ini / end of the log of
    OptiScaler, ReShade, Special K and UE4SS when present;
  - a few Windows event-log entries about the game and graphics-driver resets, your Windows version, processor, memory,
    graphics card and driver version;
  - the game's crash dump (UEMinidump.dmp) only if you answer yes when it asks.
Your Windows user name and computer name are replaced by <user> and <pc>, and the account and machine ids in the game's
crash context are blanked.

What it does not do
  It changes no game file, setting or registry entry, needs no administrator rights, and sends nothing anywhere: the
  script has no network code. Both files are plain text; open them in Notepad and read them. The only thing it deletes
  is an older OblivionPerfFix-report-<date>.zip in its own folder.

Without the tool
  Attach these by hand instead:
  1. OblivionPerfFix.log, next to version.dll
     (Steam: OblivionRemastered\Binaries\Win64; Game Pass: OblivionRemastered\Binaries\WinGDK; OBSE route:
     OblivionRemastered\Binaries\Win64\OBSE\Plugins), and OblivionPerfFix-crash.txt in the same folder if it exists.
  2. The game's own log: %USERPROFILE%\Documents\My Games\Oblivion Remastered\Saved\Logs\OblivionRemastered.log
  3. After a crash: the newest folder in %USERPROFILE%\Documents\My Games\Oblivion Remastered\Saved\Crashes (zip it).
  (Paste %USERPROFILE%\Documents\... into the Explorer address bar. On Game Pass the Saved folder may be under
  %LOCALAPPDATA%\Packages\ instead: search there for a folder called Saved.)

Source and issues: https://github.com/LTSharpe/OblivionRemasteredPerformanceFix
