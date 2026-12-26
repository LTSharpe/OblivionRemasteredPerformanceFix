# Changelog

Downloads, checksums and build attestations: https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases

<!-- Each release has a section named after its tag without the "v" (tag v1.0.0-beta -> "## 1.0.0-beta"); the build
     refuses to publish a tag that has no section here, and uses the section as the release notes. Put changes that
     are not released yet under "## Unreleased" and rename it when tagging. -->

Bug fixes say whose bug it was: **game bug** = also happens without OblivionPerfFix (in the game, its engine or a
driver library); **our bug** = caused by an earlier version of OblivionPerfFix.

## 2.1.0
2026-12-26. For Oblivion Remastered, Steam build 19115871 (also Xbox / PC Game Pass; a few fixes switch themselves off there).

**In short:** 2.0.2 could crash at start-up when the game itself begins late, for example through `obse64_loader.exe` on a
slow disk; that was my bug and is fixed (#128, thanks to MikalaiKryvusha). Water: the dark copy of your bow in a lake with
hazy hills is much weaker, and with hardware ray tracing trees keep their leaves in ray traced water and clouds take the
sun off what you see in it. These three are on. Having the whole reflection ray traced (`WaterReflectionRayTraced`) is a
setting and off: it removes nearly all of the dark traces, but changes the look and costs the graphics card about 1 to
2.5 ms per rendered frame in views with water. With it, the bigger trees, rocks and buildings up to about 1 km away are
in the water too. As trees have their leaves back for ray tracing, some dense forests get 6 to 8 % darker. Also new:
less work for the graphics card for the same picture (or the same a few frames later), shorter stops when you open and
close the menu, the settings and chests, a shorter stop after long loading screens, and fixes for bugs of the game,
most of them found and fixed by luisAzcuaga.
With Chameleon on, the bow, quiver and arrows no longer stay visible after a fast travel (#107, a fix by luisAzcuaga, pull
request #127), and I repaired two mistakes of my own there since 2.0.1.
Also on: the right brightness after you close the player menu (`MenuCloseExposureFix`, after an idea by luisAzcuaga; not
tried with DLSS, XeSS, HDR, conversations or trading). I have played with it with FSR upscaling and AMD's frame
generation on, but did not measure the brightness there.
Also on: a loading screen whose icon keeps turning during most of the loading (`LoadingScreenKeepsMoving`), tested on one
PC with an AMD card only. It stays out while NVIDIA Smooth Motion's library (`NvPresent64.dll`) is loaded. It cannot see
AMD Fluid Motion Frames or Lossless Scaling, and I have not tried them: set `LoadingScreenKeepsMoving=0` if you use one,
or if loading screens flicker, hang or take longer.
Most numbers below come from one PC (RX 9070 XT, 4K); other PCs can differ. Each entry names its key and says whether it
is on.
Two gaps stay open: a sneak shot with a bow can still count 1x at the start of a session, and after loading a save made on
horseback the camera can still stay too close to the horse.

**Thank you** to everyone whose work is in 2.1.0. Code: luisAzcuaga (13 pull requests: #79, #91, #93, #95, #97, #102, #104,
#106, #109, #113, #114, #117, #127), BindiJr (#120, #121, #122) and MikalaiKryvusha (#129). Findings and reports that led to
fixes: luisAzcuaga, BindiJr (#124), MikalaiKryvusha (#125, #128), viktor2097 (kernel0010 on Nexus), nantr0nic (#89),
CraigularB (#118), Mofkos (#119) and avimmer (#126). Each entry below says who did what.

What the water settings do, from left to right: the game without the mod, 2.1.0 as installed, and 2.1.0 with the optional
`WaterReflectionRayTraced=1`. Same places, time of day and weather, one PC, hardware ray tracing on; the clouds can differ a little.

![Lake and bridge reflections in three columns: stock game, mod 2.1 as installed, mod 2.1 with WaterReflectionRayTraced=1](https://raw.githubusercontent.com/LTSharpe/OblivionRemasteredPerformanceFix/v2.1.0/docs/images/water-2.1.0.jpg)

### Still open in 2.1.0
- **A sneak shot with a bow can still count 1x at the start of a session** (`BowSneakAttackFix`, on by default). The 1x is a
  **game bug**, but this gap is in my fix: it learns your multiplier from the first arrow hit the new engine reports after
  each start of the game, and until then an arrow the old engine reports keeps its 1x. If both engines report that arrow,
  my fix keeps the 1x hit and leaves out the right one that follows, so this one shot does less damage than without the
  mod. `BowSneakAttackFix=0` switches the fix off; the game's 1x hits and double hits are then back.
- **After loading a save made on horseback, the camera can still stay too close to the horse** (`WeaponCameraStateFix`, on by
  default; **game bug**). My fix acts only while your character's weapon counts as put away. I have seen the view stay too
  close once more with the fix on: it did nothing, and I do not know yet which state the camera was in. Getting off the horse
  and on again brought it right. `WeaponCameraStateFix=0` switches the fix off.

### If something got worse
Put these lines into `OblivionPerfFixCustom.ini`, next to `OblivionPerfFix.ini`, and start the game again. They switch off
everything 2.1.0 switched on, except two fixes for crashes of the game (`NoMonitorCrashFix`, `CrimeBlockOverflowFix`). If that helps, take lines out
again until you find the one it was, and please tell me which.

```ini
; Everything 2.1.0 switched on, off again (except the crash guards)
[Fixes]
LandscapeRtRefitSkip=0
DeepWaterBedSkip=0
FgCopySkip=0
NaniteReadbackTrim=0
RtDeadInstanceTrim=0
LightShaftZeroSkip=0
LoadPeakHandBackInScreen=0
SettingsPagesSpread=0
SlateCloseFast=0
OldRowsSlim=0
PauseOpenPageFirst=0
CharPageAhead=0
TabPageAhead=0
SaveInflateParallel=0
QuestMenuGamepadAFix=0
HudWeaponIconFix=0
QualityCustomFix=0
WaterReflectionFogFix=0
RayTracedLeavesFix=0
RayHitCloudShade=0
ActiveEffectShaderAfterLoadFix=0
ListRowStaleHighlightFix=0
InventoryEffectsBoxFix=0
GamepadListHoverFix=0
BowZoomReturnFix=0
GhostRemainsFix=0
DialogueWeaponShadowFix=0
SwitchLookApplyFix=0
WaterFarTrees=0
RayHitSunReach=0
MenuCloseExposureFix=0
LoadingScreenKeepsMoving=0
```

I have not tried the menu settings (`PauseOpenPageFirst`, `CharPageAhead`, `TabPageAhead`, `SettingsPagesSpread`,
`SlateCloseFast`, `OldRowsSlim`) together with UI mods. They check for the game's own menu and are meant to leave a mod's pages alone; if a
menu misbehaves with a UI mod, set these six to 0 first.

### Game bug fixes
- **No crash at start-up when Windows lists no monitor** (`NoMonitorCrashFix`, on by default; **game bug**, also without
  the mod, #124, found and reported by BindiJr, who traced it to the exact instruction, thank you). When the game started
  in a window while Windows listed no monitor, for example with the display asleep or switched off, it crashed during its
  start: it reads the entry of the monitor the window is on to fit the window, without checking that there is one. The
  Graphics page's resolution list made the same read in windowed mode. Both reads now check first (the first one was tried
  in the game with the monitor list made empty; the second only in the mod's self-test, not in the game); with no monitor
  listed the window keeps its size and the windowed resolutions go up to the primary display's size. While the window's
  monitor is in the list, the game's own instructions run unchanged. Installed when the game starts, then live.
- **A much weaker dark copy of your bow in a lake's reflection** (`WaterReflectionFogFix`, on by default; **game
  bug**, also without the mod, #123). On a lake with hazy hills behind it, the water showed a dark band next to the
  bow in first person and a dark, leafy smear beside a tree on the shore. Where something near you hides the hills'
  reflection from the game, it works that part out with ray tracing, and that picture had no distance haze. Now it
  has. Measured at Lake Rumare (4K, FSR Performance), the dark band beside the bow is nearly gone: about 50 % darker
  than the water beside it before, 5 to 17 % now; in fog 19 % before, nothing now. The bow string's thin line and most
  of a tree's trace stay. Water near the shore that reflects hills above your picture gets the haze too. Only water
  changes, and only outdoors: in caves, sewers and houses it stays as the game makes it. No frame time difference I
  could measure. The idea of haze on reflection rays is Epic's (Unreal Engine's development version of October 2025,
  after 5.7). `WaterReflectionFogFix=0`: as before. Installed when the game starts, then live. What is left of the
  traces goes with `WaterReflectionRayTraced`, off by default, an **optional tweak**; it needs
  `WaterReflectionFogFix=1` when the game starts, and hardware ray tracing. With it the water's whole reflection comes
  from ray tracing instead of from your picture and ray tracing mixed. Hardly any trace is left, but the look of water
  changes a little. Its haze starts some way behind the water: after 0.4 of the distance the game's near mist reaches
  (40 m, less in fog weather), a middle value I chose by comparing pictures. In my test at one lake in the morning
  mirrored trees had 94 % of the light they should have (81 % with the whole distance left out), under clouds 106 %
  (101 %); a bridge and a swamp pond came nearer to right too, a river did not. A dark pond under trees can come out paler than it should,
  and a test at places drawn by lot gave no answer yet (too few of them could be judged). Some trees are mirrored without their
  leaves unless `RayTracedLeavesFix` (next entry) is on, and small things more than about 300 m away from you are
  missing in the water (the game's ray tracing knows only the bare land out there; `WaterFarTrees`, below, puts the
  bigger trees, rocks and buildings back, up to about 1 km away). It cost about 1 to 2.5 ms of graphics card time per
  rendered frame in standing views with water, the far trees included (one PC: RX 9070 XT, 4K; with frame generation
  on, half of that per shown frame). Tested at four lakes, a river and the Waterfront with hardware ray tracing at
  High, not at its other levels. Indoors the water stays the game's: ray tracing does not know the haze in there, and
  the water would be too dark.
- **Trees keep their leaves in ray traced water** (`RayTracedLeavesFix`, on by default; **game bug**, also without the
  mod). For ray tracing the game uses a simplified copy of every tree, and on about two dozen kinds (sugar maples, pines,
  birches, willows and others) most or all leaves were lost when these copies were made. Where water is ray traced, such
  trees were mirrored as bare trunks. Now the copy gets leaves again while the tree is loaded, made from the coarse
  version of the same tree that the game draws in the distance. There is no list of trees, so trees of mods with the same
  fault can be repaired too (I tried none). The shape of the trees you see does not change, but their light does, with
  every water setting: ray traced light no longer passes through these crowns, so dense forests of these trees get darker.
  In a test in the game a pine forest was about 6 to 8 % darker as a whole, depending on the ray tracing lighting mode;
  its shaded trees about 9 % on average, in some spots up to about 25 %. Only with hardware ray tracing; in water it shows
  most with `WaterReflectionRayTraced=1`. In the same test there was no clear difference in graphics card time at four
  places, where two starts of the game differ by up to about 0.25 ms per rendered frame anyway; an earlier test with five
  kinds of trees gave 0.1 to 0.3 ms at Lake Rumare (RX 9070 XT, 4K, FSR Performance). Repairing such a tree takes 1 to 3
  ms each time it loads; other meshes are let go early. The page format of Nanite is Epic's (Unreal Engine 5.3), and so is
  the idea of shrinking groups of leaves to keep a crown's density (5.6). `RayTracedLeavesFix=0`: as before, nothing is
  installed. A change needs a restart.
- **Clouds take the sun off what you see in ray traced water** (`RayHitCloudShade`, on by default; **game bug**, also
  without the mod, and in Unreal Engine itself). Under clouds the trees and hills in the water had sunlit leaves while the
  real ones above them stood in the clouds' shadow: the shadow was never put on things that a ray hits. Now the sun there
  is dimmed by what the clouds' own shadow map says about the land in front of you. It is one number for the whole
  picture. Under broken clouds, as long as about a quarter of the land in front of you has sun, the reflection stays as in
  the game; a mirrored tree in a small sunny gap can be too dark, and turning around can make reflections brighter or
  darker within about a second. In my tests at one lake the mirrored trees lost their sunlit leaves on a cloudy evening,
  as the real ones have none; under broken clouds the light on them was closer to the real trees (0.14 of the sun's light
  too dark instead of 0.45 too bright), and two directions of view were at most a tenth of the sun's light apart. The
  graphics card took about 0.15 ms more per frame, a small cost, from one test. In clear weather nothing changes, and
  by design nothing changes indoors. It also counts for other ray traced reflections (armour, wet stone). Only with
  hardware ray tracing at High or Ultra. The way of doing it, one factor on the sun's colour in the light list for
  rays, is Epic's (Unreal Engine 5.6 does it for the air). `RayHitCloudShade=0`: as before. Set it before the game
  starts, then live.
- **Far trees, rocks and buildings in ray traced water** (`WaterFarTrees`, on by default; acts only with
  `WaterReflectionRayTraced=1`). The game's ray tracing knows only the bare land beyond about 300 m from you, so ray traced
  water showed a bare far shore. Now the bigger trees, rocks and buildings up to about 1 km from you are in the water
  too, with the sun's shadow, and nothing is added to the world or your saves. Things smaller than about 5 m, measured
  at their longest (a tree's height counts), are always left out. Where there are very many (more than about 12,000)
  the limit rises, in my logs to between 6 and 20 m depending on the place, so smaller trees and rocks can still be
  missing there. Needs a restart if you switch the water to ray traced while playing; with the game's own water at the
  start nothing is installed. About 0.3 ms of graphics card time per rendered frame (one PC: RX 9070 XT, 4K, one
  lake). Known: after a loading screen most are there at once, a few may still come in the first seconds; the trees
  come back in portions over 5 to 10 seconds after ray tracing is switched off and on in play; and a dark arch can
  show in the water around the Imperial City.
- **Mirrored hills no longer glow at a low sun** (`RayHitSunReach`, on by default; acts only with
  `WaterReflectionRayTraced=1`; **game bug**, seen in ray traced water). From a reflection the game looks only 1 km towards
  the sun, so a hill farther away gave no shade. Now it looks up to 5 km in the morning and evening. No cost I could
  measure. Manes, fur and thatched roofs may shade themselves a little more in a mirror; I have not been able to check that.
  Installed as the setting above.

- **The HUD's weapon slot shows your weapon after a load, not the fist** (`HudWeaponIconFix`, on by default; **game bug**,
  also without the mod, #101, pull request #102 by luisAzcuaga, who found and fixed it and made the measurements below,
  thank you). After loading a save with a weapon equipped, the weapon slot at the bottom right could show the fist until
  the weapon was unequipped and equipped again. While a save loads the old engine takes the weapon off and puts it on
  again and sends the HUD a message for each (the fist's icon, then the weapon's); the two handlers ran in the other order
  (in their trace the weapon's about 30 ms after it was sent, the fist's about 1.3 s after it was sent), so the fist was
  applied last. Now a message that is older than one the HUD already applied is dropped; every other message is applied as
  the game does. Their measurement in Cheydinhal with a bow equipped, the icon read from the HUD after each quickload:
  without the mod and with 2.0.1 the fist on 7 of 7 loads; with the fix the bow on 4 of 4, and the fist again on the one
  load made with `HudWeaponIconFix=0` set live. My own test did not show the fist after a load (the bow every time, also
  with the key at 0; in a second test four loads at key 0, with the bow sheathed and drawn), so these numbers are theirs.
  Installed when the game starts, then live.

- **A worn enchantment's or a spell's flash no longer stays on you after a load** (`ActiveEffectShaderAfterLoadFix`, on by
  default; **game bug**, also without the mod, #105, pull request #106 by luisAzcuaga, who found and fixed it and made the
  measurements below, thank you). With a ring of Fire Shield on, loading a save left the Fire Shield look on the body, on
  the arms in first person and on the weapon until the ring was taken off and put on again (in play the ring only flashes
  when it is put on). It is `EffectShaderAfterLoadFix`'s case for a shader that belongs to an active effect: the save
  keeps the shader's elapsed time but not that its remove was sent, the load starts the look again, and the game's update
  only ends it while the flash is still playing. Now a flash that had played out before the save is not started again
  (their measurement: the overlay on 7 of 7 of the player's meshes after a load, 0 of 7 with the fix; my own test also saw
  the overlay on the hand and the bow after a load without the fix and none with it; in a second test with pictures, a
  ring worn for 14 s and a named save, the fire overlay was there 2 s and still partly 15 s after the load without the
  fix, none with it, and putting the ring on again gave the normal flash). A flash saved while playing, a newly applied
  effect and persistent looks (Chameleon) are the game's. Same hook as `EffectShaderAfterLoadFix`, installed when either
  key is on, each switched live.

- **The right brightness after a menu closes** (`MenuCloseExposureFix`, on by default; **game bug**, also without the
  mod, #40, pull request #79 by luisAzcuaga, who found the cause and made the first fix, thank you). After you closed
  the inventory, the map or another page of the player menu, the game view could be too dark or too bright and settle
  over a second or more. The menu's background is a small scene of its own with its own light, and the engine, which
  sets the picture's brightness the way eyes get used to light, went on from there when the view returned to the world.
  The pull request told the engine to set the brightness anew at that moment. That was right on the dark road, but too
  dark for most of a second in a chapel and too bright at first in a town at night. So now nothing is set anew: the
  brightness setting the world had when the menu opened is kept and put back on the first frame after it. In two test
  runs on one PC (the inventory, 3 closes with and 3 without in each place in each run): without the fix the exposure of
  the menu's room stayed for the first frames of the world (chapel 0.29 instead of 0.16), and 0.4 s after the close the
  view was 9 to 10 % too bright in a chapel (up to 23 % in single pictures), 20 % too dark on an open road at night (8 %
  still after two seconds) and 7 to 9 % too dark in a town at night (about 3 % after two seconds); at 5 pictures a
  second the chapel was 55 % too dark (one close in each run). With the fix it was on average within 2.4 % of the view
  before the menu 0.4 s after the close and within 1.2 % from 0.5 s on. At noon it was the same with and without, and
  the picture in the open menu was unchanged. Neither run met the limit I had set for the first pictures after the
  menu's fade (in the second, one close in a town was up to 6.5 % off for 0.07 s). For a moment after a menu closes (a
  few tenths of a second at most) the picture can still be grainy and a few percent too bright or too dark while the
  game rebuilds its lighting; the game does that without the mod too. The waiting page does not use the menu's room, and
  after a fast travel nothing is put back. A third run on the road at night tried more cases: no bright flash with a
  torch lit inside the menu, no more than 10 % off at a 30 fps cap (1.4 s without the fix), little difference at the
  map page and pause menu, and a quick close or reopen looked right with the fix in the one close that counted for
  each (too few to count). It failed my limit for a menu opened while the picture was still adjusting: the picture
  then goes on from where it was before the menu, and was more than 10 % off the settled view for 1.3 s with the fix
  against 1.0 s without. Not tried: conversations, trading, chests, cutscenes, mods with a menu room of their own, a
  light spell or night-eye switched on inside the menu, DLSS, XeSS and HDR. I have played with it with FSR
  upscaling and AMD's frame generation on, but did not measure the brightness there. `MenuCloseExposureFix=0`: as before.
  Installed when the game starts if on, then live.

- **Persuasion: the line said when you leave the minigame ends by itself** (`PersuasionReturnLineFix`, off by default;
  **game bug**, #94, pull request #95 by luisAzcuaga, who found and fixed it and made the measurements below, thank you):
  after a round of the persuasion minigame, the character's line when you leave the persuasion screen ("Are you serious?",
  "I like you" ...) stayed on screen with the "Skip" prompt until you pressed Skip, however long you waited; every other
  line of a conversation ends by itself and gives the topic list back. The old engine's dialogue menu advances a line only
  while its topic list is hidden; the routine that starts this line is the only one of four that does not hide it. It now
  does what the other three do. In their measurement with one persuasion round and no input afterwards: the line was still
  there after 29 s without the mod and after 40 s with 2.0.1; with the fix it ends with its voice (about 2 s on screen for
  this short line, three rounds) and the topics are back. I only opened and closed the persuasion screen, without a round,
  so I have not seen this fix at work myself; these numbers are theirs. That is why it stays off: tell me if you try it.
  `PersuasionReturnLineFix=0`: as before. Installed when the game starts, then live.

- **The inventory's small "Effects" box shows again after the inventory was closed with the pointer on an item**
  (`InventoryEffectsBoxFix`, on by default; **game bug**, #90, pull request #91 by luisAzcuaga, who found and fixed it and
  made the measurements below, thank you): with the item details hidden, pointing at a potion or an ingredient shows a
  small "Effects" box. When the inventory was closed with the pointer on an item, the box did not appear the next time,
  for any item, until the pointer left the list, the list was scrolled or the tab was changed. The game keeps a "the
  pointer is on the list" flag from before, and setting it to the value it already has told the new menu nothing; now
  entering the list always tells it. Their measurement with the real pointer, inventory closed on an item: box missing 12
  of 12 times without the mod and 30 of 30 with 2.0.1; shown 12 of 12 with the fix, missing again 4 of 4 with the key
  switched off in the same game. My own test read the box's flag in the game and agreed: not set without the fix, set with
  it. `InventoryEffectsBoxFix=0`: as before. Live.

- **First person: no shadows of your sheathed weapons after a conversation** (`DialogueWeaponShadowFix`, on by default;
  **game bug**, #92, pull request #93 by luisAzcuaga, who found and fixed it and made the measurements below, thank you):
  after talking to someone in first person, the shadows of the bow, the quiver with its arrows or a sword appeared on the
  ground next to you, with no body between them (in first person the game draws no shadow of you), and stayed until you
  went to third person and back. The game switches every weapon's shadow off when a conversation starts and on again when
  it ends, also for the first-person weapons that had none. Now a conversation's end switches on only the shadows its
  start switched off. Their measurement in first person with a bow and a quiver sheathed, one conversation: 8 of 8 weapon
  meshes cast a shadow afterwards without the mod and with 2.0.1, 0 of 8 with the fix; started in third person, 8 of 8
  cast one afterwards with the fix, as before. My own test, which called the game's start and end of the shadow switching
  directly (no real conversation), found the same 8 meshes switched on without the fix and none with it.
  `DialogueWeaponShadowFix=0`: as before. Installed when the game starts, then live.

- **The bow's zoom eases back out after a finished zoom-in too** (`BowZoomReturnFix`, on by default; **game bug**, also
  without the mod, #103, pull request #104 by luisAzcuaga, who found and fixed it and made the measurements below, thank
  you). With a bow drawn, holding Block zooms in (Marksman 50 and up). Released while still zooming, the view eased back;
  released after the zoom had settled, it jumped back in one frame. Once a camera transition has finished, the game's
  camera update puts its current setting's field of view back to the normal value every frame, also when the target
  setting has its own (the zoom) and the value is not shown; the transition back then starts from the normal value and has
  nothing to blend. Now that store is left out in the case in which the game does not show it either, so the way back
  starts from what is on screen (their measurement: 50 to 75 over 0.60 s, before: one frame). The zoom-in and its amount
  are unchanged. The fix is in the camera, not in the bow: the close-ups of a conversation and of the persuasion minigame
  use the same value, so the way out of them can ease where the game jumps (my own test showed this: at the end of a
  first-person conversation the view went from about 86 to 75 degrees in one step with the fix off and over about 0.36 s
  with it on, to the same end value. My own test of the bow zoom itself, with a bow drawn and Marksman 60, Block held for
  3 s: the view went from 50 to 75 degrees in one frame at the release with the fix off and eased over about 0.6 s with it
  on (twice); a hold of 0.8 s, released while still zooming, eased at both settings). Start-up install, then live.

- **Quests menu with a gamepad: the A button works in both views** (`QuestMenuGamepadAFix`, on by default; **game bug**,
  #96, pull request #97 by luisAzcuaga, who found and fixed it and made the measurements below, thank you):
  in the Quests menu A is "Activate Quest" in the quest list and "Skip to Current Step" in a quest's page, but only one of
  the two worked at a time, and which one changed from one visit of the menu to the next (Enter and F on the keyboard
  always worked). The game adds the Quests menu's buttons with the same priority as the menus' common buttons, both lists
  want A, and the engine gives it to whichever it reads first. Now the quest list adds its buttons after the common ones
  (A activates) and a quest's page before them (A skips to the current step). Their measurement with a gamepad's buttons
  fed through XInput: the player's key table after 5 visits of the list and 3 of a page had the right action every time, A
  activated a quest in the list and skipped to the current step in a page; the menu's other buttons and the map, magic and
  inventory pages are unchanged. My own test read the same key table in the game (one press of A in a quest's page skipped
  to the current step with the fix, not without it) but did not try every way of reaching the page.
  `QuestMenuGamepadAFix=0`: as before. Installed when the game starts, then live.

- **With a gamepad, a menu list no longer jumps to the row under the hidden mouse cursor** (`GamepadListHoverFix`, on by
  default; **game bug**, also with every fix of the mod switched off, #108, pull request #109 by luisAzcuaga, who found
  and fixed it and made the measurements below, thank you). Seen in the Alchemy menu's ingredient Filters: going up to the
  button above the list lit that button and the fifth row as well, and Down then went on from that row. The menus' lists
  follow the mouse (the row under the cursor becomes the current one); with a gamepad the cursor is hidden and rests on
  the centre of whatever has the focus, so a list that gets the focus as a whole took the row in its middle for one the
  player pointed at. Now the list's hover handler leaves that move out while the gamepad is the input method in use (asked
  the way the game's own buttons ask it). With mouse and keyboard the handler runs as before; stick and D-pad navigation
  are the game's. My own test (a virtual gamepad, the Alchemy menu's Filters) showed the jump: going up to the button
  above the list lit the button and the fifth row with the fix off, and Down stayed on that row; with it on only the
  button was lit and Down went to the first row, then the second. Start-up install, then live.

- **A list no longer shows leftover lit rows when it is opened again** (`ListRowStaleHighlightFix`, on by default; **game
  bug**, in the list widgets of the engine, Unreal, also with every fix of the mod switched off, #112, pull request #113
  by luisAzcuaga, who found and fixed it and made the measurements below, thank you). Seen with a gamepad in the Alchemy
  menu's ingredient Filters: close the panel on a row further down, open it again, and besides the first row other rows
  were lit, each until the selection had passed over it. A list reuses the widgets that draw its rows; when it is emptied,
  the engine puts the current row's widget away without telling it that it no longer is the current row, so it kept its
  highlight for whichever entry it drew next. Now a row that is put away while it is the current one gets that message
  first (the engine's own, the one it gets when you move off it). This happens whenever a list puts its rows away: when it
  is closed or opened again, and also each time the inventory refreshes its list (equip, drop, take); the current row is
  lit again right after (in my test one row was lit after equipping and dropping). Other rows are put away as before.
  My own test (a virtual gamepad, the Alchemy menu's Filters opened, Down four times, closed and opened again) showed
  the leftover rows: two lit rows with the fix off, one with it on. Start-up install, then live.

- **A dead ghost's puddle is where its remains are** (`GhostRemainsFix`, on by default; **game bug**, also without the
  mod, #116, pull request #117 by luisAzcuaga, thank you). After a ghost died from a hit that pushed it (an arrow, say),
  its green ectoplasm puddle was drawn about a metre beside the rising mist, and the "Search" prompt was at the mist:
  aiming at the puddle did nothing. Opening and closing the inventory put the puddle right. The game starts the remains
  effect at the moment of death, while the body is still being pushed back and dropping to the ground; the mist is made
  all the time and follows the body, the puddle is a single particle that gets its place once. Now the effect is started
  again, with the engine's own restart, when the body has come to rest away from where the effect was made (a second time
  if it then slides on by more than about a third of a metre). In my test the puddle then formed where the remains came to
  rest: with the fix off it was 45 to 89 units away (7 of 7 kills), with it on within about 5 units (12 of 12, this
  version and a test version with one more, earlier restart). The restart can be seen: the mist begins again at that
  moment, a pale old puddle goes and a small bright one grows over about a second and a half. Remains met again after
  loading a save (the corpse is thrown up and moves again after a load; one load tested) are put right by the same
  restart. Start-up install, then live.

- **Chameleon: the bow and arrows no longer stay fully visible after a fast travel** (`SwitchLookApplyFix`, on by default;
  **game bug**, also without the mod, #107, pull request #127 by luisAzcuaga, who found and fixed it and made the
  measurements below, thank you). A Chameleon or Invisibility effect fades in over 0.2 s, and the game swaps the materials
  for the effect's in only one step of that fade: the one that passes its middle. Two things can skip that step, and then
  the swap is never made. One is a frame longer than the rest of the fade, as on the arrival of a fast travel: the bow and
  the arrows in the quiver kept their own look until the ring was taken off and on. The other needs no long frame and
  depends on the frame rate: when Invisibility is cast while Chameleon is on, the fade on your body can start past its
  middle. Seen at 60 fps: your weapons then show Invisibility while your body keeps the Chameleon look. With 1, a fade-in
  that ended without the swap gets it once, by the game's own two calls, if the effect is still on. So your body changes
  its look in the second case too: it shows Invisibility, as your weapons do. Nothing is called when the game made the
  swap. In their test (60 fps limit, Chameleon ring, bow and arrows) every fast travel left pieces without the look with
  the fix off (4 of 4), and none did with its final version (6 of 6). I added the check that a character's effect is still
  on after that. In my test (Chameleon ring on, bow and arrows put on again with a forced frame of a quarter second),
  all 8 of their material slots missed the look with the fix off and none did with it on. It has been tried on the
  player only. Needs `SwitchLookRestoreFix` on when the game starts, then live.

- **A save with very many recorded crimes can be saved and loaded again** (`CrimeBlockOverflowFix`, on by default; **game
  bug**, issue #89, reported by nantr0nic, whose crash dump showed it, thank you). Each hit in a fight can count as a
  crime, and the save stores the length of its crime list in 16 bits. With about 1,700 crimes or more the length wrapped
  around: the game wrote past the end of its memory while saving, kept only a piece of the list in the file, and read past
  the end of that piece when the save was loaded, usually a crash. With 1 such a list is written without the unused filler
  bytes the game counts in, which makes room for about 1,900 crimes; beyond that the oldest crimes of the longest lists
  are left out of the save (the running game keeps them). A save that is already damaged should load, with the crimes that
  are really in it; the others are not in the file. Saves with a normal crime list are written and read by the game
  exactly as before. `CrimeBlockOverflowFix=0`: as before. My own test: 1,876 made-up crimes
  were saved whole (61,924 bytes of crimes, where the game's own sum is 69,428), the save loaded with 1,876 crimes and the
  world ran on; a made-up cut-off crime block (it claims 1,876 crimes, holds 138; the test build hands it to the reader in
  place of the save's own) loaded the 138 that are whole; with the fix off, the same made-up block crashed the game in the
  reader named in the crash dump of the report (exe+0x6711AE2, called from exe+0x6955A25). A real overrun at saving in the
  unfixed game was not made.

- **The Graphics page no longer sets your quality settings to Low and back** (`QualityCustomFix`, on by default; **game
  bug**, also without the mod). With "Quality Level" on Custom, the game set all ten quality settings to Low when it made
  the Graphics page (your first look at it after opening the settings menu), and the rows below put your values back. The
  row has five choices, numbered 0 to 4, but the game's own table gives Custom the number 5, which does not exist and
  counts as Low. On a PC your settings were normally right again afterwards; on a Steam Deck, by the game's code, a
  setting on Lowest stayed at Low (I have no Deck to try it on). In a loaded game it also made your character's clothes
  anew, about half of that click's time. Now the row gets the right number, nothing is set to Low, and Lowest stays Lowest
  if the other settings are a mixture (if they are all equal it does not: "Not covered" in docs/how-it-works.md). A test
  on my PC (one start of the game without and one with the fix, five clicks on Graphics in a loaded game each): the
  longest frame of the click went from 108-118 to 50-60 ms, with the same rows and settings afterwards. With
  `SettingsPagesSpread=1` as well, no frame after these clicks reached 18 ms. In the main menu the fix alone saves next to
  nothing. If the settings menu opens on Graphics, that frame stays long (in a loaded game 180 ms before, 118 with the
  fix, 93 with both; one opening each). With a real preset (Low to Ultra) nothing changes. `QualityCustomFix=0`: as
  before. Installed when the game starts, then live.

### Fixes of our own bugs
- **Esc no longer throws the prepared map markers away** (`MapIconAhead`; **our bug**, since 2.0.2). The markers made behind the
  loading screen were let go whenever the settings page was built, and Esc always builds it. If you pressed Esc after a load and then
  went to the map, all markers were made in one frame (176 ms for 362 markers in one test). Now they go only when a setting they
  could depend on is changed, and are then made again in quiet frames. In a test with 362 markers, Esc and then the first
  map opening found 359 of them ready, and the longest gap between two pictures was 39 ms (one opening).
- **A crash at start-up when the game itself begins late** (`CloudEmptyLayerFix`; **our bug**, in 2.0.2; #128, found, traced to
  the exact call and first repaired by MikalaiKryvusha (pull request #129), thank you). Started through `obse64_loader.exe`
  together with other mod loaders on a slow disk, the game can begin seconds after this fix is ready. One second after it was
  ready, the fix already looked up names inside the game, which was not possible yet, and the game crashed, at almost every
  start for one player. Now it waits until the game has made its table of names, which it can see
  without calling the game. I made the crash happen on purpose by holding the game back for 8 seconds: without the repair
  it crashed, with it it started. The clouds' repair itself is unchanged. All parts of the fix that need these names now
  wait on the same check. Two of them gave up after 5 seconds (**our bug**; `MapIconKeep` since 2.0.1, `MenuLoadKeep`
  since 1.7.0): when the game began later than that, they did nothing for the whole session. Now they wait as long as it
  takes. In an ordinary start nothing changes.
- **Chameleon and Invisibility together: two mistakes in my own fix repaired** (`SwitchLookRestoreFix`, on by default;
  **our bug**, since 2.0.1; found while testing pull request #127 by luisAzcuaga, whose counts showed pieces left
  over, thank you).
  First, sleeves and gloves could keep the effect's look. The game makes the first-person clothes anew whenever a ring or a
  weapon is put on or taken off, and my fix remembered what a piece wore before the effect by the very object it was on, so
  it forgot. With a Chameleon ring on, Invisibility cast over it and the ring taken off after Invisibility had ended, 16
  material slots of the shirt and the gloves kept the look in my tests: 8 on the first-person pieces and 8 on their
  third-person copies. Now a piece is remembered by its place on the character, which stays when the game makes it anew.
  A fast travel with the ring on is covered too: the first-person pieces' own materials go with the old map there, and the
  fix then goes back to the material files they were made from. I have tried this in the game with one fast travel; a door
  to another map is handled by the same code, which I have only tried on a made-up character.
  Second, bow and arrows lost the ring's look: when Invisibility ends while the Chameleon ring is still on, the game itself
  gives them the ring's look back, and my fix took that for a leftover and put their own materials there (8 of 8 slots in
  my tests, 0 of 8 with the fix off). Now it asks the character's list of effects first, and an effect that is still on
  keeps its look until it ends. Pieces that already kept the look before the fix was on stay as they are until the next
  load. The game without the mod leaves nearly every piece with the look after such an overlap.
- **The dry ground under water volumes was not repaired in the first minute** (`WaterVolumeDryGroundFix`; **our bug**, since 2.0.1).
  The fix got the game's names only together with the statistics in the log, which come every 60 seconds. With `StatsIntervalSeconds=0`
  it did nothing for the whole session. Now it gets them within a second of their being there. I found this by reading the code.
- **A possible crash when a menu opens** (`GpuMenuShot`, on; **our bug**, also in 2.0.2). If the first set-up of this fix on the graphics card failed
  half-way, for example with no graphics memory left, the next menu could crash the game. Now a failed set-up is cleared away and tried again
  at the next menu. I found this by reading the code; I have never seen it happen, and nobody has reported it.
- **`MenuLoadKeep` and `MenuLoadKeepMB` can now be changed** (**our bug**, since 1.7.0). The published versions never read these two
  settings from the ini, so `MenuLoadKeep=0` did not switch the fix off and another size limit did nothing. Both always worked with
  the values they ship with (1 and 64), so nothing changes if you left them alone. My check of the ini now finds this kind of mistake.
- **The settings file is no longer read hundreds of times a second** (**our bug**, since the first version; it grew with every
  new setting; found by viktor2097 (kernel0010 on Nexus), who described it in the release notes of his version of this fix, thank you; the
  repair here is my own). So that you can change settings while the game runs, the fix asks for each of them once a second, and Windows
  opens and reads the whole of `OblivionPerfFix.ini` again for every single one. In my own test builds, which have more
  settings than the download, that took 70 to 200 thousandths of a second every second. Now the file, and your
  `OblivionPerfFixCustom.ini`, is read once a second in one go, and the settings are looked at again only when something in
  it has changed. Changes still take effect within about a second. While a file is being saved or can't be read, or when
  `OblivionPerfFix.ini` is empty or gone, your settings now stay as they are; before, a file caught half-way through saving could switch
  settings to their defaults for a moment. If `OblivionPerfFix.ini` was saved in a form only Windows can read (UTF-16) and then can't
  be used any more, changes in `OblivionPerfFixCustom.ini` wait until it can, and the log says so.
- **A slow loading screen could become an endless one** (`HangReport`; **our bug**, since 1.7.0; #125, found with the files and the
  careful analysis of MikalaiKryvusha, thank you). When one frame takes longer than 10 seconds, the hang report asks whether the
  graphics card has stopped working. For that it asked Windows for the graphics device, and Windows normally hands over the one the
  game uses. On the reporter's PC (NVIDIA) it made a second one. The report then removed that second device while 18 threads were
  compiling shaders. For that it had to wait for a lock inside the graphics driver, which one failed compile had very likely left
  taken, and the other 17 threads got stuck in line behind it. The hang report now asks only the device the game itself uses, with
  one short question to Windows, and never makes one. If the game's device is not known the report says "not asked". Two checks at
  the start of the game used the same way (`LoadStagingRam`, and the one that finds out whether the graphics card uses the PC's
  RAM, `SharedMemoryGpu`); they were not seen to do harm, and they now take the game's own device too. If Windows gave a second
  device on your PC, `LoadStagingRam` had switched itself off there and is now on. The driver error in #125 that opened the "Out
  of video memory" message is not fixed by this: that message can still appear, and a load can still wait for the shader that
  failed.
- **`CreateAhead` could switch itself off for a whole session** (**our bug**, since 1.6.0). Before it builds a character
  ahead, the fix checks the spawn settings of the first character the game makes. One of the places it checked is an unused
  gap between two settings, which the game never fills in and which holds whatever was in memory there before. If that was
  not zero, the fix took it for a setting it must not copy and built nothing ahead until the game was restarted (its log
  then says "nothing is built ahead"); characters arrived as without the key. None of the logs I checked (my own and one
  tester's) shows it, so I cannot say how often it happens. The gap is no longer looked at. Found first by
  viktor2097 (kernel0010 on Nexus), who described it in the release notes of his version of this fix, thank you; the check
  and the repair here are my own.
- **`CreateAhead` could cause a small stutter itself** (**our bug**, since 1.6.0). It built a character ahead in any frame with
  4 ms to spare, whatever that kind of character costs. Most take 3 to 4 ms, but a goblin shaman takes about 9, so one built in such
  a frame made that frame 25 ms long. Now the fix remembers how long each kind took and builds one only when it fits; until then the
  next one that fits goes first. With `CreateAheadDueMs`, one costly build no longer holds the cheap ones back. The
  characters are the same. Checked against my play logs and played with on my PC.

### Performance
- **Less work for the graphics card, for the same picture or the same a few frames later: three new keys** (measured
  on one PC: RX 9070 XT, 4K, FSR Performance; all live).
  - `LandscapeRtRefitSkip`, on by default: the ground near you is rebuilt for ray tracing only when something about it changed, no longer in every
    frame. 0.60 to 0.75 ms less per rendered frame in three heavy views with the camera standing still; less while you move (not measured). The switch for it is Epic's (Unreal 5.6); the check that keeps the pieces' borders right is my own.
  - `EngineAsyncComputeOff`, off by default: with hardware ray traced lighting the engine's few jobs for the graphics card's second queue stay in the
    main one. 0.2 to 0.4 ms less per rendered frame on that one AMD card; other cards may gain nothing or lose a little,
    and so may TSR, which uses that queue itself. That is why it stays off.
  - `SkyCaptureSpread`, off by default: the small sky picture behind the light in the shade is drawn one side per frame instead of six. The average
    stays, the regular peaks shrink by 0.5 to 0.95 ms; shade follows a change of the sky about 10 frames later. In a thunderstorm a flash could light the shade from one side for a moment; I did not try that, so it stays off.
- **The bottom of deep water is no longer drawn** (`DeepWaterBedSkip`, on by default; live). The game drew, lit, shadowed
  and ray traced the bottom of lakes and rivers in full, also where the water is too deep to see it. Now a black sheet
  lies under the water at least 6.4 m deep, where less than 0.2 % of the light gets through, and what is below it is
  skipped. Measured with a test sheet of the same kind (one PC: RX 9070 XT, 4K, FSR Performance, camera standing still):
  1.0 ms less per frame at Lake Rumare, 0.8 ms at a pond in the woods in rain, same picture. With the key itself, over and
  into deep water at Lake Rumare: 0.7 to 3.7 ms less per rendered frame. Only with the camera above the water, only for
  the game's own lake and river water; other water, also from mods, stays as it is.
- **Two small savings for the graphics card** (set them before you start the game, then live). One short test at Lake
  Rumare with the camera standing still (one PC: RX 9070 XT, 4K, FSR Performance): about 0.35 ms less per rendered frame
  with both.
  - `FgCopySkip`, on by default: AMD's FSR 3 frame generation copies and clears whole pictures that nobody reads in the mode it runs in here. Two
    copies and one clear per generated frame are left out, about 0.2 ms. Same picture. Only with FSR frame generation.
  - `NaniteReadbackTrim`, on by default: the graphics card's list of missing pieces of trees, rocks and houses is copied back only as far as it is
    used, no longer in full (0.75 instead of 3 MB per frame), about 0.1 ms. After a sudden jump to another place some pieces can
    arrive a few frames later. The rule for the size is Epic's (Unreal Engine 5.5).
- **Less stutter when characters with cloth appear in the distance** (`ClothBuildFar`, off by default; a waste in the
  **game**, also without the mod). Some creatures (goblin shamans and warlords) wear cloth of the older kind. The game
  sets that cloth up in full in the frame in which it makes the character, about 13 ms for one shaman, also more than 100
  m away, where the cloth does not move yet. With `1` the cloth of a character made more than 60 m from you waits and is
  set up by the game's own code, one piece per frame: when there is room between 60 and 30 m, nearer than 30 m in any
  case, and at once when it is seen at a level of detail whose cloth moves. In a test with goblins close by (four of each,
  with and without the key) the frame that makes a shaman took 5.9 ms instead of 17.4 and a warlord 6.6 instead of 10.1;
  the cloth followed in later frames, one piece each, 7.4 ms at most. A spare character that `CreateAhead` builds keeps
  its cloth when the frame has room for both. I have not yet seen the case it is made for, goblins made far away whose
  cloth is set up as you walk up to them, so it stays off. Needs `NpcCreationPacing`. Live if `UnfreezeClothSkip`,
  `UnfreezeClothCarry` or this key was on when the game started.
- **Three more places where the graphics card works for nothing** (the picture is the same but for one small thing,
  named below; set them before you start the game, then live). The numbers are graphics card time per rendered frame
  from one test with the camera standing still (one PC: RX 9070 XT, 4K).
  - `WaterRaySortGroups`, off by default: before ray traced reflections are lit, the graphics card sorts their rays with 64 times as many work groups as it
    needs; now it starts as many as there are rays for. No sure gain in my test: the difference was too small to tell from chance.
  - `RtDeadInstanceTrim`, on by default: plants beyond the ray tracing distance no longer take a place at the end of their group's list. 0.46 ms
    less at Lake Rumare, 0.15 ms in a forest in rain. `2` changes nothing and writes into the log how many places there are and how many could go.
  - `LightShaftZeroSkip`, on by default: the glow and the fog streaks of a sun that has none (in rain, or far outside the picture) are no longer worked
    out. 0.14 ms less in a forest in rain, no sure difference at Lake Rumare. When the streaks come back, the fog around fine edges can differ by a trace
    for a few seconds. `2` changes nothing and writes the lights' values into the log.

- **Chests, bodies and traders open faster with a full bag** (`OldRowsSlim`, on by default; a waste in the **game**, also
  without the mod). Behind the new menu the old engine still makes its own list from 2006, eleven parts for every thing in
  the chest and in your bag, and nobody sees it. With this key it makes one part per thing, the only one it ever asks for.
  In a test on my PC (4K, frame generation on, 174 things in chest and bag, 18 openings without and 12 with the key) the
  longest gap between two pictures when opening went from 34 to 26 ms in the middle and from 41 to 29 at worst. With about
  370 things, and the shorter list put in place by hand, it went from 73 to 41. Lists, order, taking and giving were the
  same. At a trader the lists were the same too, and buying and selling one thing worked. With a
  gamepad I took a thing from a chest and only moved through a trader's lists. I have not checked the mark on stolen things. Only the game's own menu file is shortened, in
  memory; a UI mod's version of it is used as it is. Live from the next opening.
- **Closing a menu without long searches** (`SlateCloseFast`, on by default; a waste in the **game**, also without the
  mod). Closing the settings after a look at every tab took frames of 55 to 73 ms on my PC. In samples of such frames half
  of the time or more went into searching long lists, once for every small panel that goes. With this key each panel's
  place in its lists is known, a second list is searched from its new end, and the messages to the rendering side go out a
  few per frame (Epic lets those go together since Unreal Engine 5.5). It helps every menu; for the settings use it
  together with `SettingsPagesSpread=1`. In my test with both keys on (one PC, middle values), the frame that closes the
  settings in a loaded game took 12 ms instead of 62 after a look at every tab and 12 instead of 36 after one tab, and in
  the main menu 7 instead of 68 and 37; the lists were the same as in the game. I have not measured what each key does
  alone. Needs `NpcCreationPacing`. Installed when the game starts if on, then live.
- **Tabs of the settings menu open faster** (`SettingsPagesSpread`, on by default; a waste in the **game**, also without
  the mod). The first time you open a tab, the game makes every row of its page in the frame of your click (from about 25
  ms on small pages to about 120 ms on Graphics in a loaded game). With this key only the rows you see come with the
  click, the rows below them follow over the next few frames, and the other pages are filled in spare time while you look
  at the first one. Same rows, same values, made by the game's own functions. The key lists of Keyboard & Mouse and
  Controller come in parts too: the lines you see with the click, the rest right after it. A test on my PC (one start of
  the game without and one with the key, two to four calm first clicks a tab), longest frame of the click: Keyboard &
  Mouse 60-97 ms before, 23-26 with the key; Controller 29-33 before, 20 or less; Gameplay 31-36 before, under 18; Sound
  and Interface up to 24 before, under 18. If a row changes a setting while an opened page is being made, the rest of the
  page comes in that same frame, as in the game. **On Graphics with "Quality Level" on Custom that is always so, unless
  `QualityCustomFix=1`:** the click then took 68-76 ms in a loaded game (108-118 without this key), and no frame reached
  18 ms with both keys on. So use the two together. Opening the menu itself stays a slow frame. The rows of a closed page
  are let go over the next frames instead of all in one; together with `SlateCloseFast=1` the closing frame took 12 ms
  instead of 36 to 62 (see that key). Needs `NpcCreationPacing`. Installed when the game starts, then live.

- **Less cloth work when a player menu opens** (`AppearanceRefreshCloth`, off by default; a performance improvement, not a
  bug fix): each time a player menu opens, the game refreshes the character it shows 3 to 5 times, and each refresh builds
  the cloth of what it wears (a robe, for example) again, for some pieces more than once. The copies thrown away within a
  refresh are now built without their constraint rules, and the one that stays gets them added exactly as the game builds
  it. Same cloth, same look. In my test the refreshes took 16 instead of 24 ms per opening with one character; with
  another, whose pieces are built only once in each refresh, no time was saved. As it helps only some clothes, it stays
  off. `AppearanceRefreshCloth=0`: as before.
- **Optional tweak: unchanged clothes kept when a menu opens** (`MenuFigureKeepCloth`, off by default; a performance
  improvement, not a bug fix): each time a player menu opens, the game builds the cloth movement of what your character
  wears again, even if nothing has changed. With `1`, unchanged cloth is kept and started again as if newly built; changed
  clothes are built as in the game. In a test with one character, dressing it again took 2 ms instead of 6 each time; how
  much it saves depends on the clothes. I have not compared pictures of the cloth's first moments, so it is listed under
  the optional tweaks. Needs `ClothRegisterLite=3`; a change from 0 at game start takes a restart.

- **The loading screen keeps moving while the game loads** (`LoadingScreenKeepsMoving`, on by default; an improvement to
  the game's own behaviour, not a bug fix; measured on one PC). While a loading screen is up the game loads in a few
  long steps and draws no picture during them, so the turning loading icon freezes and jumps. With 1 the last picture of
  the loading screen is drawn again with a later time while such a step runs, so the icon's rings keep turning through
  most of it. In my test (one PC, frame generation off, 16 loading screens each way: loads, doors and fast travels) the
  picture stood still for 1277 instead of 2750 ms per loading screen. In a later one with AMD's frame generation on in
  the settings the longest stop during a loading screen was 628 instead of 1678 ms. That test showed no sure difference
  in loading time (25 loads); in two earlier ones loads were about 0.2 seconds longer. In three loads the first picture
  of the game after the screen came about 25 ms later (too few to be sure). It touches every loading screen. These
  numbers are with the Steam version of the game (build 19115871); in another version (Game Pass, or after a game
  update) the icon stands still for more of the longest step (2048 ms, longest stop 1609 ms in the same test). The icon
  still stops at times, mostly while the drawing thread has long work of its own. Nothing of the game runs for these
  pictures, no time passes in the world, and the game's own loading work is not changed. The letters of the loading text
  still move only with the game's own pictures, and a frame-rate counter can still show the drop. No extra pictures with
  HDR menu composition, while frame generation is on or has just changed (the game itself switches it off for most of a
  loading screen), with DLSS frame generation, or while XeSS frame generation, OptiScaler, DLSS Enabler, dlssg_to_fsr3,
  another add-on in front of DirectX or NVIDIA Smooth Motion's library (`NvPresent64.dll`) is loaded (the log then names
  it: "[loadmove] stays out"). AMD Fluid Motion Frames and Lossless Scaling cannot be seen by the mod, and I did not try
  them with this key: set it to 0 if you use one. I have tested it on one PC with an AMD card only. If loading screens
  flicker, hang or take longer (I did not measure it with VSync or frame limiters), set it to 0. The way it presents
  from the render thread's heartbeat follows Unreal Engine 5.3.2's own movie player (Epic Games). Takes a restart to
  switch on, then live.
- **A shorter pause when you pick a save on the Load page** (`SaveInflateParallel`, on by default; an improvement, not a
  bug fix). The game unpacks the save and copies its biggest parts on one thread when you click it, to show the "load this
  save?" box (and again, behind the loading screen, when you confirm). With 1 this is done on several threads at once,
  with the game's own code, into the same places: the same data is loaded. In my test (a 6 MB save) the work of the click
  that opens the box went from 26-32 ms to 10-13 ms, and the frame that opens it from 42-48 ms to 24-36 ms (under 28 ms in
  some of the clicks; the other costs of that frame stay). Confirming with Yes was not measured faster. Damaged or unusual
  files are read the game's way. Needs `SaveBytesBulkRead=1` for the copies. `SaveInflateParallel=0`: as before.

- **No stop just after the loading screen from the mod's own clean-up** (`LoadPeakHandBackInScreen`, on by default; **our
  bug**, in `LoadPeakKeepsBack` since 2.0.0). Near the video memory limit the mod gives the memory it keeps back behind a
  loading screen. It took the screen for still there about a second after its picture had gone, so the last of that memory
  was freed when the new place could already be seen: the game stood still for 47 to 117 ms in most of my long loads, and
  for 30 to 44 ms in four loads in which that memory was kept. With 1 the giving back of the upload memory ends when the
  picture fades to the game. It also begins with the first moment of the load; until now the moment was left to chance,
  and right before the longest step of a load it made that step about 0.2 seconds longer. What is still empty at the fade
  stays until the next loading screen (about 0.13 GB of upload memory, for the first five or six seconds). In a test on my
  PC (12 long loads without, 13 with the key) the longest stop after the screen went from 110 to 63 ms, the middle one
  from 64 to 49, and there was no sure difference in loading time; one of the four kinds of load took about 0.25 seconds
  longer (only a few loads). With less than 1 GB left to the limit at the fade the giving back goes on and the stop stays
  as it was: that was so in 5 of my 93 loading screens, the one with the longest stop (657 ms) among them, and is probably
  the usual case on cards with 8 GB. The picture is the same. `LoadPeakHandBackInScreen=0`: as before. Needs
  `LoadPeakKeepsBack=1`. Live.

- **The mod's upload memory can stay when a load goes to another place** (`LoadPeakUploadPoolsStay`, off by default; **our
  own behaviour**, a side effect of `LoadPeakKeepsBack`). Near the video memory limit the mod gives the memory it keeps
  back behind a loading screen. It judged "near the limit" by the last minute, which in a load of a save from play, a door
  or a fast travel to another world is the old place, already gone by then. In one load I looked at closely, the graphics
  thread stood still for up to 1.4 of the 7.2 stalled seconds because of it: all blocks were given back at once, the game
  made some of them again for the new place, and those went back as well while the new place faded in. With 1 the mod
  waits in such a load until the old place is gone and keeps its upload blocks if at least 4 GB of the video memory
  Windows allows is free then, which is what a new place can need. Blocks it kept go back later only if the limit is
  reached before the picture fades in. Where Windows allows the game less than 12 GB (cards of 12 GB and less, or other
  programs using video memory), and in a fast travel inside one world, `LoadPeakKeepsBack` works as before; in the fast
  travel up to about a second later. Where the blocks stay, about 0.3 to 0.5 GB more video memory is in use at the end of
  the load (estimated). I have no measurement that shows a gain, so it stays off. The picture is the same.
  `LoadPeakUploadPoolsStay=0`: as before. Needs `LoadPeakKeepsBack=1`. Live.

- **A smaller jump in video memory use when a loading screen comes up** (`CopyAllocatorShare`, off by default; a waste in
  the **game**, also without the mod). The game sends several hundred small copies to the graphics card at that moment, each
  with a block of about 1 MB of its own (AMD). In my loads during play the jump was 0.3 to 0.6 GB in about a third of
  them. With 1 up to 16 copies share one block while 64 or more are in use. Nothing waits, and the picture is the same.
  Loading a save from the pause menu, two loads each way on one PC (RX 9070 XT, 16 GB, 4K), video memory use jumped by 376
  and 251 MB without the key. With it the use never went above that of the game just before the load (roughly 0.45 GB
  lower at the highest), and the loading screen came no later. At a house door the jump was 222 and 225 MB without and 0
  and 4 MB with it. What stays is the other high point, at the end of a load while the new place's data comes in: 0.7 to
  0.8 GB above the level a few seconds later. It may help cards with little video memory; with memory to spare you will
  notice nothing. Off, because I could only try it on one AMD card, not on NVIDIA or Intel. `CopyAllocatorShare=0`: as
  before. Live.

- **Esc opens System without building the Character page first** (`PauseOpenPageFirst`, on by default; new; a waste in the
  game itself, also without the mod). Pressing Esc or the help key during the game built the whole Character page with the
  skill list, which you never see, and then System or Help, all in one frame (about 75 ms at 4K on my PC). With 1 the menu
  is told its page before it is built, with the game's own function and value. In a test on my PC the frame that opens the
  menu went from 72 to 38 ms (median of ten openings each; one of the ten with the key still took 78 ms), and from 78 to
  41 ms when the inventory was the last page. That is still a long frame. Part of the work moves: the first click on
  Character after Esc took 39 ms instead of 14. Different: the highlight in the top bar starts on System instead of
  sliding over from Character, a soft sound of the unseen page may be missing, and the first click on Character after Esc
  builds that page then, so it takes longer. If a UI mod has changed the scripts or variables of the menu's frame, the
  menu opens in the game's order; a mod that only changes its look or replaces one page gets the quick opening too (I have
  not tried it with a UI mod). `PauseOpenPageFirst=0`: as before. Installed when the game starts, then live.

- **The Character page and its skill rows made ahead** (`CharPageAhead`, on by default; new). The game makes this page new
  each time you go to it, with a row for every skill. With 1 an empty page and empty rows are made before you need them,
  behind loading screens and in quiet moments, and the game takes and fills them itself, so everything you see is current.
  In my test the first click on Character took a frame of about 28 ms instead of 42, and about 24 together with
  `MenuFigureKeepCloth` (off by default). A page made in the open menu costs one frame of about 17 to 21 ms there (an estimate). A UI mod's
  page is made the game's way. `CharPageAhead=0`: as before. Installed when the game starts, then live.

- **The Inventory and Magic pages made while the game waits** (`TabPageAhead`, on by default; new). The first time you go
  to one of these pages in the open menu, the game makes the whole page in one frame. After a key press it waits 0.2
  seconds first. With 1 the empty page is made in that wait, when a frame has room for it, and the game takes and fills it
  itself, so everything you see is current. On my PC the longest gap between two pictures on the way to the inventory went
  from about 51 to 41 ms, after a click as after a key press (4 or 5 changes each); for magic the gain was 0 to 3 ms. The
  rest of that frame stays. Pages you pass over quickly (within 0.1 seconds) are not made. A UI mod's page is made the
  game's way. The same key now also takes three smaller parts out of that frame. The key hints at the bottom are made
  ahead one at a time in quiet moments of the open menu, only as many as the game asked for before. Between Character and
  Inventory the figure, which stands there dressed already, is refreshed one frame later. The empty rows of the item list
  are made ahead together with the page. In one test these parts did their work at every change, but none of them alone
  gave a gain I can tell from chance. With UE4SS installed, hints and rows are left to the game, so that Lua mods see them
  made at the usual moment. `TabPageAhead=0`: as before. Live (the figure's part needs a restart when the key was 0 at the
  start of the game).

- **Less work of this mod in the first menu of a session** (an improvement of `GpuMenuShot` and `GpuMenuShotBuffersAhead`, a cost of
  this mod, both on; no new key). At the first menu the mod looked through the libraries loaded into the game for tools it does not work with (10.7 ms
  in a play log of mine) and, after a loading screen out to the open world, made its two working buffers on the graphics card (2.7 ms). The list
  is now read in the background, and read again only if a library was loaded or unloaded since, so the answer is the same;
  the buffers are made in a quiet frame of play that has room for it, otherwise by the first menu as before (with VSync, or when the
  graphics card is the limit, waiting counts as work, so there is often no such frame at 60 fps). The 13 ms are the sum of
  the two logged times. In a play of mine the buffers were made in a quiet frame as meant; the menu's frame itself is not
  measured.

- **The old engine no longer asks Windows to show a window it never made** (`OldWindowNullShowSkip`, off by default; a
  waste in the game itself). The old engine asked Windows about 55 times a second to show its 2006 game window, which the
  remaster never creates; Windows answered "no such window" each time, and each request briefly locked Windows' window
  manager, which every program and the game's own input code also use. With 1 the game gets the same answer without asking
  Windows; every other window request is made as before, so nothing the game does or shows changes. Not shown to remove
  the rare short stall a few seconds into the main menu (that comes from another holder of the same lock), and no change
  in frame times was measured, so it stays off. Installed when the game starts if on, then live.

- **Map markers in parts when they all have to be made** (`MapShownListParts`, off by default; new; a performance option,
  not a bug fix). When no markers are kept or prepared, the game makes all markers of the world map in one frame. With 1
  your own marker and those nearest to you come first and the rest over the next frames, so distant markers appear a
  moment later. With the other map settings on, markers are nearly always kept or prepared, so there is seldom anything to
  split; it stays off. `MapShownListParts=0`: as before.

### Settings
- **Your own settings survive updates: `OblivionPerfFixCustom.ini`** (a new feature, always available; with no
  settings in it nothing changes). The file appears next to `OblivionPerfFix.ini` after the first game start, with every
  line commented out; put only the keys you change into it, under the same section names. Its keys take priority, every
  other key comes from `OblivionPerfFix.ini`. Updates can then replace `OblivionPerfFix.ini` and `version.dll` as they are;
  the fix never writes to the file once it exists, and deleting it gives you the defaults. The log lists each setting the
  file changes and warns about unknown keys (typos, or keys a new version removed). Idea: a suggestion from a player on
  Nexus Mods, thank you. The benchmark tools set the file aside (as `OblivionPerfFixCustom.ini.benchmark-aside`) while they
  measure at fixed settings and rename it back afterwards; runs at your own settings keep it.

### Optional tweaks (off by default, may change the look)
- **Shadows of far trees in ray traced water lie closer to the trunks** (`WaterFarLandFit`, off by default; a part of `WaterFarTrees`; without
  ray traced water it does nothing; live). `WaterFarTrees` gives ray tracing the game's far land 1.5 m lower than it lies, so that this
  coarse land does not hide the real ground near you. The far trees stand at the far land's own height, so in the water their
  shadows lay beside them. `1`: ray tracing gets the far land a second time at its own height, only for what is seen in the water;
  the shade still comes from the lower land. In my test at Lake Rumare, at noon in sunshine, the shadows of two trees 340 and
  355 m away then started at the trunks, as on the real slope; the shore line, the morning light and the picture outside the
  water stayed as they were, and the evening glints hardly changed (0.06 against 0.03 to 0.04 % of a hill). What it does not do:
  the far land in the water stays smooth, without grass, so trees there can still look a little lost, and a single trunk can
  still stand clear of the land. The visible ends of the trunks lie a little further from the grass of the near slope than
  before, so without sunshine it may look no better, or worse. The price: up to about 2 % of the far land in the water can
  turn from shade to light, at the edges of a hill's shade (worked out; my morning pictures showed no gain in light). About
  0.06 ms of graphics card time per rendered frame (between 0.02 and 0.10; one place, one PC: RX 9070 XT, 4K, frame rate cap
  off). `2`: the second land shades too (graphics card time not measured; looked at in one morning and one evening scene only).
  `WaterFarLandFit=0`: as before.
- **The sky's light on what ray traced water shows** (`WaterReflectionSkyLight`, off by default; a part of
  `WaterReflectionRayTraced`; with the game's own water, and indoors, it does nothing; live). It acts only while the
  game's hardware ray tracing is at High: at Ultra the game does the same for all its ray traced reflections, and at
  the lower levels nothing changes. Under clouds pale boulders on a far green slope could stand in the water as sharp
  dark shapes, because the sky light the game has stored for them is too little. `1`: the sky's light is worked out
  where the ray hits. In my test at one lake two such boulders had 0.97 and 1.02 times the light of the grass around
  them, instead of 0.84 and 0.85 (right: 0.95 and 1.06; the clouds' light moved a little during that test, so take it
  as a hint). In the morning mirrored trees had 98 % of the light they should have, without it 94 %. The price: this
  light knows no shade, so what lies under cover comes out too bright in the water; in my test the trees round a swamp
  pond and the underside of a bridge's arches were clearly too pale. Graphics card time: not measured reliably yet.
  Epic made this light a switch of its own in Unreal Engine 5.5.

### Crash report and report tool
- **The crash report now names the game's own message boxes** (`CrashReport`, on; #125, reported by MikalaiKryvusha, who
  found out how the "Out of video memory" message ends the game, thank you). When the game gives up it can open a message box that
  stays hidden behind the game window; a click on it closes the game without an error, and the report stayed empty. The text
  of such a box now goes into `OblivionPerfFix.log` at once, with the free memory at that moment. If the game then stands
  still or closes, `OblivionPerfFix-crash.txt` starts with it, for example "The game closed after this message: ...". The box
  itself is not changed. The text of boxes opened by Windows, a driver or another mod is not recorded (for those see the next entry).
- **The hang report says more precisely what waits** (`HangReport`, on; from the same files, #125). It gives the measured time over
  which it counted each thread's work (it always said 0.25 s, on a busy PC it was over a second), says so when its own question
  waits inside the graphics driver instead of suspecting the graphics card, and tells how many threads wait for a lock at the same
  place in the code. If the game stands still while a message box of Windows, a driver or another mod is open, it names the
  thread and the program part that opened the box. If the answer about the graphics card comes late, the second look says after
  how many seconds. On Linux (Proton) the report's summary now also names the place where the main thread stands; that line was missing there.
- **A slow start of the game is no longer reported as a hang** (`HangReport`, on; **our bug**, since 1.7.0; seen in the files of
  #126, reported by avimmer, thank you). While the game loads its main menu, one single frame can take longer than 10 seconds on a slower PC (14 seconds
  on a Steam Deck). The report called that a hang. Only the last two reports are kept, so two such starts could also push out the
  report of a real crash. A report from the first 60 frames of a session is now called "hang at start-up, or a very slow start", and it
  is removed again if the frame ends in under 30 seconds: a slow start leaves only lines in `OblivionPerfFix.log`. If the start takes
  longer, never goes on, or a message box was open (the game's own, or one of Windows, a driver or another mod that the report
  names), the report stays. It is also removed if you ask the game to close during such a start and the frame then
  ends. After any hang report the log also goes back to
  its normal way of writing; before, every later line of that session was written to the disk at once, often by the game's main
  thread.
- **A crash after a hang report is now recorded too** (`CrashReport`, on; **our bug**, since 1.7.0). If the game had stood still for
  more than 10 seconds and crashed later in the same session, the file could end with one line, "the game ended", and say nothing
  about the crash. The crash now gets its own report behind the first one. The same goes for a crash after an earlier error that the
  game got over, if the part of the game that had the error has ended since. And while a crash is being
  handled, no hang report is written behind it any more, so the summary you paste is the crash.
- **One clear line when the game's own streaming settings are missing.** On one player's PC the game ran with the engine's
  values instead of its own, probably because a mod brings its own `DefaultEngine.ini`. Parts of this fix
  (`StreamInBudget`, `PipelinedBodyCreation`, `PipelinedSceneAdd`) can then do little or nothing. The log now says so once, in
  plain words, and so does the report's summary; before, it was 20 technical lines.
- **A Windows user name of two words is now blanked whole** (**our bug**, earlier versions). The log and the crash report
  replace the name in a path such as `C:\Users\John Smith\...`, but stopped at the first blank, so "Smith" stayed.
- **Names in Linux folders are blanked too** (**our bug**, earlier versions). In `/home/<name>/` and `/run/media/<name>/` the name stayed in
  the log and the report. A few log lines also no longer show the folders the game is installed in.
- **Crashes late in a long session are recorded again** (`CrashReport`, on; **our bug**). After 16 errors that the game had got over, the report had no
  place left for another one, so a real crash after that was missing. Such errors now give their place back.
- **A very long line in the settings file no longer spoils the crash report** (**our bug**, earlier versions). A line of 160 characters or more in `OblivionPerfFix.ini`
  could bring stray characters into the report. It is now cut.
- **The report says so when the game's crash folder was empty** (seen in #118, reported by CraigularB, thank you). The game sometimes leaves a crash folder
  without any of the files the tool collects (`CrashContext.runtime-xml`, a `.log` file, `UEMinidump.dmp`); the zip's
  `manifest.txt` still called that folder "INCLUDED". It now says that the folder held none of them, and so does the screen.
- **Your own settings file goes into the report too**: `OblivionPerfFixCustom.ini`, if there is one, next to `OblivionPerfFix.ini`.

### Other
- **`LumenScanCull`: the summary of a block stops reading the block's groups once that block must be scanned anyway** (pull
  request #120 by BindiJr, thank you). What the fix decides and what the game gets are unchanged; no setting changes.
- **Safer pattern searches**: three fixes' searches for the game's code (`TransientHeapKeepMB`, `DfAtlasKeep`,
  `GpuSceneKeepCapacity` and the keys that share its file) no longer read past the end of the game's code section, and `DfAtlasKeep` stays off if it
  cannot make its jump executable (pull request #121 by BindiJr, thank you). No change on the current game version.
- **Build:** the source builds again with Windows SDK 10.0.22621 and older, which do not declare
  `D3D12_AUTO_BREADCRUMB_OP_BEGIN_COMMAND_LIST` (pull request #122 by BindiJr, thank you). No change to the fix itself.
- **Self-test:** it makes its fake command chunk writable before it uses it (pull request #114 by luisAzcuaga, thank you). Its check of the log
  file should no longer fail now and then on a busy PC.
- **A switch whose place in the game's code another mod has taken is tried five times, no longer every second** (**our bug**, very rare: two log lines
  a second for `InventoryEffectsBoxFix`, `NavmeshBuildNoBusyWait`, `BusyWaitFlagCheck` and `CreatureAnimPreload`).

### Benchmark kit
- **The benchmark finds the Xbox / PC Game Pass game** (**our bug** in the kit, since it was first published; #119,
  reported by Mofkos, thank you). The scripts looked for the game only in `OblivionRemastered\Binaries\Win64` under the
  name `OblivionRemastered-Win64-Shipping.exe`, so on Game Pass (`Binaries\WinGDK`,
  `OblivionRemastered-WinGDK-Shipping.exe`) they stopped at the start, and `OBLIVION_GAME_DIR` could not help because the
  folder was appended to whatever it held. Now both builds are found in one place (`tools\GamePaths.ps1`): the Steam copy
  first, then `XboxGames` on every drive; `OBLIVION_GAME_DIR` may be the game folder, its `Content` folder on Game Pass,
  the `Binaries\Win64` / `Binaries\WinGDK` folder or the exe itself. The checks for a running game, closing it and the
  game's config folder (`Config\WinGDK` on Game Pass) use the right names too. Steam installs get the same paths as
  before. I have not tried it on a real Game Pass install: the benchmark starts that game's exe directly (not through the
  Xbox app) and says so at the start; if the install refuses to start that way the run stops with a message. A report
  would help. `tools\Test-GamePaths.ps1` tests the path finding with made-up folders, without the game.
- **`-Close` is no longer refused because of the benchmark's own recording** (**our bug** in the kit). `Run-Benchmark.ps1 -Close`
  took a PresentMon that was still running for another program's measurement and left the game open. It now ends the kit's own
  recording first.

## 2.0.2
2026-12-18. For Oblivion Remastered, Steam build 19115871 (also Xbox / PC Game Pass; a few fixes switch themselves off there).

**In short:** mostly about the map and menus: shorter pauses when you open the map, switch between the world map and the
local map, and close a menu (some map openings still drop a frame or two, most with many discovered places). Fixes for
game bugs: wading footsteps on the dry road beside Skingrad's pond, a wrong area name and date on the map, people
animating unseen behind the open map, and a fix still being tested for clouds that jump in and out (reports welcome, most
of all from NVIDIA players). Fixes for our own bugs: the local map could open on empty parchment after loading a save
made indoors, and the map could lose its kept markers. The report tool is now a separate download. Each entry below names
its key and says whether it is on; keys marked off are still being tested.

### Performance
- **The menu placeholder's upload memory block is made on our background thread** (`GpuMenuShotSpare`, our fix's
  behaviour; default on in this build, as the key; hidden `GpuMenuShotSpareUploadAhead=0`: as before). When the menu's
  placeholder was made ahead in an open map right after a door near the video memory budget, the render thread first had to
  make a 32 MB upload memory block for it (the block had been given back at the door by `LoadPeakKeepsBack`): in our tests
  a 35-40 ms frame half a second into 24 of 24 indoor first opens. Now, only when the game no longer holds such a block, it
  is made ahead on our own background thread with the game's own function and handed to the game only for a block of
  exactly that size: behind the loading screen of a door into a smaller place (mostly entering an interior), within 0.35 s
  of the screen's streaming start and only once the video memory use has stopped falling well under that screen's highest
  (an exit's new place arrives later, so exits are left out); if the use climbs back toward that highest before 1 s after
  the fade-in, the block is given back. It is kept until a menu uses it or the next loading screen; otherwise it is made
  while the menu prepares the placeholder, as before. It is given back when the PC runs short of memory, and 2 s after a
  menu's make if unused. The picture is the same.
- **Opening the map: the split's "short enough" test counts what comes after the main thread** (`MapOpenSplit`, our fix's
  behaviour; default on in this build). An open is now left unsplit only when its predicted main-thread time plus about 7 ms (the
  render thread, graphics card and frame generation after it; 3.4-8.7 ms in our 4K tests) stays under 28 ms; before, opens
  of 21-28 ms counted as short although they reached the screen 26-29 ms apart. The per-open log line no longer repeats an
  earlier split's "fades held" count on unsplit opens.
- **Opening the map: no more occasional 200 ms frame right after it opens** (`MapPopupSpreadMouseQuiet`, our fix's
  behaviour; on in this build; needs `MapPopupSpread`). While the map is open,
  the game sends it a mouse-pointer event every frame, also when the mouse is not touched. When the first of these came
  before the map's last marker rebuild of an opening (at random, up to about 5 of every 16 openings, varying by session, in our tests),
  `MapPopupSpread` counted it as a possible change and every marker was built anew (a frame of about 170-220 ms instead
  of about 35). These events change no marker (most do nothing at all; checked in the game's code), so they no longer
  count; a pointer moving over a marker, dragging, zooming and filters still do. `MapPopupSpreadMouseQuiet=0`: as before.
- **Opening the map: its markers made once instead of up to four times** (`MapIconBuildOnce`, game behaviour; default
  on in this build). When the map opens, the old engine makes the world map's markers
  (one small part per marker, quest target and your own marker) two or three times within the same moment (three the
  first time in a session), each time throwing the previous set away and making the same set again. The later times now
  keep the first set: every step that fills the markers in and every update sent to the map screen still runs as
  before, so the map shows the same markers in the same places. A marker that does not match the first set (for example a different marker layout from
  a map mod) makes that time run as before. The map screen's request one moment later (the fourth time, which made the
  opening's next frame wait about 13 ms with a few hundred markers) keeps them too, but only when every marker part is still
  exactly as the old engine left it and the old engine fills them in with the same steps; otherwise it runs as before.
  `MapIconBuildOnce=0`: as before.
- **Opening the map again: the markers from the last time kept** (`MapTileCarry`, needs `MapIconBuildOnce`; on in this build). Closing the map only hides it, and the old engine keeps its markers;
  but the next time the map opens, it threw them away and made them all again first thing (about 27 ms of its work with
  about 360 markers, against about 3.6 ms for a kept set), and again at each page switch to the world map. These now keep the markers already there, under
  the same checks as the fourth time above: every marker part still exactly as the old engine left it, the same steps to
  fill them in with today's values, nothing under the pointer; a marker added or removed, or any other difference, makes
  that time run as before. Works with UI and map mods: it checks that the map's marker parts are exactly the ones it
  kept, and otherwise lets the game make them as usual. `MapTileCarry=0`: as before.
- **Opening the map: one long frame becomes two shorter ones** (`MapOpenSplit`, new; default on in this build;
  measured, reviewed and played; needs `NpcCreationPacing`). Opening the map made the whole map screen in one game frame,
  the menu and then its markers, and that frame was long enough to show as a sudden drop. The game already shows that
  frame as the world without the HUD; the map itself only appears in the next one. With `MapOpenSplit=1` the markers are
  attached at the start of the next frame instead, so the map page appears one frame later, behind one more frame of the
  world without the HUD, and never half-built: the page stays fully transparent until its markers are attached, and its
  fade-in then plays from the moment of the open as before. It only does this when the one long frame would be a sudden drop
  (28 ms or more) and both shorter frames stay under that; with AMD's frame generation on, which hides slightly longer frames,
  also when the first one gets at least 4 ms shorter than the long one (at most 44 ms for each). Otherwise the map
  opens as before, also the first time after a loading screen unless its markers were already made behind that screen
  (`MapIconAhead`, with `MapIconKeep`, `MapOpenSplitIcons` and `MapHiddenListLater`). `MapOpenSplitMarginMs` (2) is
  how far under 28 ms both frames must stay. Works with UI and map mods: it checks the classes of the menu, the
  map pages and the markers and otherwise opens the map as usual (a mod that only makes the menu appear without its fade can show
  the map one frame before its markers); a mod that changes the menu state while the markers are
  attached makes it put the usual state back and switch itself off until the next start. `MapOpenSplit=0`: as before.
- **Opening the map in two frames: the markers really in the second one** (`MapOpenSplitIcons`, new; part of
  `MapOpenSplit` above, also new in 2.0.2; on in this build; needs
  `MapOpenSplit` and `MapPopupSpread`). The menu asks for markers once by itself while it is made; with the open split, that
  first set was made in the first frame after all (about 10 ms with about 110 known places). It now waits for the second frame,
  where the game replaces it anyway. It waits for one frame only, and whatever could look at a marker before that has them
  made first. What you see is the same. Works with UI and map mods (a changed message or function has the markers made
  first). `MapOpenSplitIcons=0`: as before.
- **Markers cleared while the map is open are used again** (`MapIconKeepInOpen`, new; reviewed and measured, on in this build; a performance improvement, not a bug fix; needs `MapIconKeep`). On the local map page the game clears all
  markers about 0.1 s after the opening and makes the same ones again, about 20 ms in one frame with some 30 markers. They are now
  kept and set up again, as from one opening to the next; also when the game clears the markers of an open map for another
  reason (world map filters). Maps and markers of UI mods keep working; a mod's marker with variables of its own may keep their
  values from one list to the next. `MapIconKeepInOpen=0`: as before.
- **The local map's pictures no longer cost the world its shadow texture** (`CaptureShadowPoolKeep`, new; reviewed and measured,
  default on in this build; a performance improvement for an engine weakness (Unreal Engine 5.3), also without the
  mod). For each set of local map pictures the engine destroyed the world's 256 MB shadow texture and made it again right after:
  about 23 ms of the render thread, twice when the map opens on the local map page. It is now kept meanwhile and taken
  back; shadows are worked out as before, and the peak of the video memory while the map opens is about 240 MB lower. With both
  keys the longest wait between two pictures when the map opens on the local map page went from 69 to 37 ms (median of 20 opens each, 4K,
  frame generation; our lab PC); the opening frame itself stays noticeable. Epic dropped the separate, smaller shadow size for such pictures in 5.4. `CaptureShadowPoolKeep=0`: as before.
- **The local map's pictures make no copy for FSR 3 that nobody reads** (`CaptureFsrCopySkip`, new; default off until it has been
  measured and played; a performance improvement for a weakness of AMD's FSR 3 plugin as the game uses it, also
  without the mod). The plugin copies every rendered view into a texture of its own, also small extra renderings that FSR never upscales.
  The pictures of the local map have another size than the screen, so that texture was destroyed and made again twice per
  opening. Renderings the engine does not hand to FSR now make no copy; your own view and its picture are not touched. `CaptureFsrCopySkip=0`: as before.
- **A spare block of video memory kept for the local map's pictures** (`TransientHeapKeepMB`, new; default 0 = off until it has
  been measured and played; a performance improvement for an engine weakness (Unreal Engine 5.3), also without the mod). The
  engine gives a 128 MB block of memory for short-lived textures back after 16 frames without use; the local map's pictures need one more than
  the world. After a door or travel nearly every opening on that page made one anew and waited 4 to 5 ms for Windows (right after loading
  a game, before the first door: none). With 128 one such block is kept: up to 128 MB
  more video memory, given back while video memory is short. `TransientHeapKeepMB=0`: as before.
- **Screenshots for menus and saves use the same memory again** (`ScreenshotReadbackKeep`, new; default off until it has been
  measured and played; a performance improvement, not a bug fix; needs `SaveThumbnailAsync`). Opening a menu and saving each copy a picture of the
  screen into a piece of memory made for it (32 MB at 4K), which held up the frame by 3 to 10 ms. It is now kept
  for the next picture of the same size. The pictures are the same. `ScreenshotReadbackKeep=0`: as before.
- **The character in the menu is dressed once when a page opens** (`MenuPreviewRefreshOnce`, new; default off until it has
  been measured, reviewed and played; a performance improvement, not a bug fix; needs `NpcCreationPacing`). Opening a page
  of the player menu, the map included, refreshed the character shown in it two to five times in one frame, each time making
  all clothes anew; the last time sets everything again. Only the last one now runs (about 3 ms less in that frame,
  estimated). The character looks the same. Works with UI mods: a changed menu or character script keeps the game's way, and so does a spell
  effect shown on that character (only with a mod).
  `MenuPreviewRefreshOnce=0`: as before.
- **On pages without your character, that refresh comes after the picture** (`MenuPreviewRefreshLater`, new; default off until it
  has been measured, reviewed and played; needs `MenuPreviewRefreshOnce`). Opening the map, quests or magic also refreshed the
  hidden character, inside the long frame that opens the menu. It now runs right after that frame's picture is done, before the
  next frame. The inventory and the character page are not changed, and nothing is moved when the menu already has its
  background picture and could show its own camera at once. Estimated about 1.5 ms less in the opening frame (moved, not saved).
  `MenuPreviewRefreshLater=0`: as before.
- **The menu no longer builds button hints it throws away** (`MenuOldHintDrop`, new; on in this build). Every opening of the player menu built the hints the last menu had left at the bottom of the screen,
  and threw them away in the same frame to make the right ones. They are now cleared out first, with the game's own function.
  Estimated about 3 ms less in the opening frame. `MenuOldHintDrop=0`: as before.
- **Map opens: the map page is already made** (`MapPageAhead`, `MapPageAheadIdle`, new; default on in this build; a performance improvement, not a
  bug fix): the game makes the map and journal page anew at every map open, inside the open's long frame. A spare page is now
  made the same way behind loading screens and in quiet frames of the open map, and handed to the game at the next map open;
  the game sets it up as a new page, so the map opens fresh as before. The game's own map only: a UI mod that replaces it
  gets the normal page. `MapPageAheadIdle` is the part in quiet frames and does
  nothing alone. `MapPageAhead=0`: as before.
- **Map opens: the spare map page's inner parts are already built** (`MapPageSlateAhead`, new; on in this build; a
  performance improvement, not a bug fix; needs `MapPageAhead`): the spare page's on-screen building blocks are now made
  ahead too, while each part's setup still runs at the open, in the game's order. In our tests about
  2.3 ms less in the opening frame (4.4 against 6.6 ms for the page, 6 openings each). `MapPageSlateAhead=0`: as before.
- **Smaller costs when the map opens** (`MapPageAhead`, `GpuMenuShotSpare`). The check that a map page made ahead is still untouched
  is faster (the same check, about 0.7 ms less in the opening frame, estimated), and the screen-sized placeholder for the menu's
  backdrop is made ahead after about half a second in a menu instead of one and a half, so a short look at the map no longer makes
  the next opening slower (7-12 ms).
- **The spare map page is also made on the menu's other pages** (`MapPageAhead`, `MapPageAheadIdle`). A look at the System page lets
  the spare go, because settings can change there, and the next one was only made in an open map or behind a loading screen. It is now made on
  any page but System. In long sessions it was also refused once a list of the game's was full; that list is now made
  longer, as the game does for its own page. The spare is made after a frame's picture is handed over, in the frame-rate limit's wait,
  no longer in front of the next picture. Closing the menu from the System page still leaves the next map opening without one.
- **The spare map page is made again sooner after one slow time** (`MapPageAheadIdle`): making the next map page ahead while
  the map is open was skipped at the next two openings after a single slow build, and each of those openings then
  took about 12 ms longer. One slow build among normal ones no longer counts, as long as a repeat would stay under 28 ms.
- **Menu opens: the footer key hints are already made** (`MenuHintAhead`, new; default on in this build; a performance
  improvement, not a bug fix): the game makes the footer's key hints anew at every player menu open (map, inventory, magic,
  character). Spare hint objects are now made the same way in quiet frames and handed to the game at the next open, which
  builds and fills them as its own. The game's own hint only. In our tests about 2.5 ms less in each such open's slow
  frame. `MenuHintAhead=0`: as before.
- **The first menu open of a session no longer builds a page nobody sees** (`MenuUnusedPageDrop`, new; on in this build; a performance improvement, not a bug fix): the game leaves an unused character page in the player menu at the
  title screen, and the first map, inventory or magic open built it along. It is now taken out first, with the menu's own
  clean-up that runs at every close, so the first open builds the same pages as every later one; the character page is made
  when you go to it, as in every later open. It does its work once per session; the gain
  was not measured by itself. `MenuUnusedPageDrop=0`: as before.
- **Closing a menu: a shorter drop when the world comes back** (`MenuCloseCapSkip`, new; default on in this build;
  a performance improvement, not a bug fix; needs `NpcCreationPacing`).
  With a Frame Rate Limit the game waits about 10 ms before every picture of a menu at 60 fps, also right before the first
  picture of the world, which takes longest to make. The menu's last one or two waits are now left out when the map, inventory,
  magic, quests, character, the pause menu, a container, barter or a book closes. The world is back about 10 ms earlier, and the
  longest gap between two pictures at a close fell by about 20 ms: map 45 to 25 ms (12 closes each way), inventory 42 to 23
  (10 each), measured outdoors at 4K with a 60 fps limit and AMD frame generation. A
  wait that is left out is also left out of the real time: the step of the first world frame is the real time since the last
  frame began, so the game's clock stays the real clock; every later step is as before. Only for the game's own Frame
  Rate Limit (one set only in the driver or RTSS changes nothing); tested with AMD frame generation, not with NVIDIA Reflex.
  `MenuCloseCapSkip=0`: as before.
- **Closing a menu: the graphics card already at speed when the world comes back** (`MenuGpuWarm=3`; game and driver
  behaviour, also without the mod; its code was already in 2.0.1, off and without a line in the ini or in these notes; it now
  has its ini line; default on in this build; a performance improvement, not a bug fix; needs `MenuOpenFlashFix`). While a player menu is open the graphics card has little to draw, and its driver lowers the card's clock within
  about two seconds; the world's first pictures were then drawn by a card that was still speeding up. From the moment you press the menu's
  close key until the menu has faded out, about 0.3 s, the card now gets extra work that draws nothing (the engine's full rebuild
  of a lighting cache with the same contents). Nothing runs while the menu sits open. Meant to go with `MenuCloseCapSkip`: the longest gap between two
  pictures at a close was 20 ms for the map (25 with `MenuCloseCapSkip` alone, 45 with neither; 12 closes each) and 18 for the
  inventory (23 and 42; 10 each), measured outdoors at 4K with a 60 fps limit and AMD frame generation on one graphics card
  (RX 9070 XT). The picture is the same. The card works a little more in that 0.3 s; we did not measure its power draw. `MenuGpuWarm=0`: as before.
- **Key hints in menus no longer look up the input files again and again** (`MenuInputContextCache`, new; on in this build; a performance improvement, not a bug fix; needs `MenuLoadKeep`). For every key
  hint the game looked up the same 29 input-mapping files by name, about 5 ms in the frame the map opens. The list now
  remembers what it found, as the engine does elsewhere; a file that has left memory is looked up and loaded as before.
  `MenuInputContextCache=0`: as before.
- **The map after another page of the menu: built as the map from the start** (`MapOpenPageFirst`, new; default on in this build;
  a performance improvement, not a bug fix). After a look at the quest log and then at your character,
  inventory or magic, the next map opening was built with the quest log in front and turned to the map in the same frame. The
  first map opening after starting the game began on the local map in the same way. Parts of the menu were made twice, and
  pictures of the local map were taken that nobody saw. The menu is now told which page it shows before it is built, as the
  game does after the other pages, and the map is placed where the game puts it (centred on you or on the place it should
  show). `MapOpenPageFirst=0`: as before.
- **The first map opening after a door, fast travel or loaded game: markers prepared behind the loading screen**
  (`MapIconAhead`, new; default on in this build; a performance improvement, not a bug fix;
  needs `MapPopupSpread` and `MapIconKeep`). After every such travel the map made all its markers anew, about 0.4 ms each (42 ms
  for 112 known places). Now as many empty ones as the last opening of the world map used are made behind that loading screen, in small steps,
  and the map fills them in. The first marker of each opening is still made by the game and compared with them; any
  difference (UI scale, a changed setting) lets them all go. `MapIconAhead=0`: as before.
- **The first local map opening after a door: split like the others** (part of `MapIconAhead`: add 2 / add 4 to its value;
  off in this build, not measured yet; a performance improvement, not a bug fix). Indoors, the first opening of the local map
  after a door was never split into two shorter frames: the few markers of the local map took some of the markers prepared for
  the world map, so the check found "too few" although the world map's markers are made later anyway on that page. With add 2
  markers are prepared for both maps and the check looks at the map that is shown; with add 4 markers the loading screen had no
  time for are made just after it (while it is still up, then only in quiet frames), and an opening may go ahead with up to four
  not prepared yet, which the game makes itself as without the key. The same markers; only when they are made changes.
  `MapIconAhead=1`: as before.
- **The first map opening of a session: page and markers prepared too** (part of `MapPageAhead` and `MapIconAhead`; on in this
  build; a performance improvement, not a bug fix). Both used to learn from a map opening what to prepare,
  so the first one was always as slow as in the game. Now they read it behind the loading screen: the page's type from
  the game's own menu, the number of markers from the places known in the loaded game. With a UI mod's menu, map or marker
  nothing is prepared; opened no map for half an hour: they are let go until the next loading screen.
- **The local map's pictures taken once when the map opens on it** (`MapLocalCaptureOnce`, new; default off until it has been
  measured, reviewed and played; a performance improvement for a game cost). Opening the map on the local map page, the game takes
  its two pictures of the place three times, the first time only to paint over them at once. That first set is left out, and the
  one picture of the last set that the page does not look at again is taken a few frames later. The page shows the same pictures.
  Where water near you is just being updated, all are taken as before.
  `MapLocalCaptureOnce=0`: as before.
- **Inside: the local map's pictures taken after the opening frame** (`MapLocalCaptureInsideLater`, new; default on in this build;
  measured, reviewed and played; a performance improvement for a game cost). In houses, caves and ruins the game changes the material of
  every piece of the place and back again to take the local map's pictures, twice in the frame that opens the map. Now one set is taken
  right after that frame, before anything of the page can be seen. Outdoors, where water would be in the picture, and when you come to
  the map from another page of an open menu, nothing changes. If a piece is missing in that set because its
  shaders are still compiling, the set is taken again in the next frame.
  `MapLocalCaptureInsideLater=0`: as before.
- **Inside: the local map's shaders prepared behind the loading screen** (`MapLocalShadersAhead`, new; default on in this build;
  measured, reviewed and played). The first time the map opens in a house, cave or ruin, the pieces of the place need the map's
  plain material prepared, and the game starts that only when the map opens: pieces not ready yet are missing in the map's pictures
  (in the game too). Now the game's own map step runs once during the loading screen into such a place, before the screen's fade to
  the game and without taking a picture, so the preparing starts there. If the place was not settled before the fade began (the
  usual case in our tests), the preparing is asked for after the fade-in instead, without touching any piece of the place: from
  30 play frames in (half a second at 60 frames a second), a few pieces a frame, only in quiet frames and never while a menu or dialogue is open, the map's
  material is asked directly for part of what each piece would ask when the map puts it on (the map's usual way of colouring;
  pieces with Nanite geometry after the game's own Nanite checks for the map's material; the rest is left to the map's opening;
  nothing the opening would not ask). Meant to leave fewer gaps in the first map of a place and to take the
  repeated map pictures out of the session's first map opening; not measured yet. `MapLocalShadersAhead=0`: as before.
- **The first menu's screenshot buffers made behind the loading screen** (`GpuMenuShotBuffersAhead`, new; default on). With `GpuMenuShot`, the session's first menu also made the two working buffers on the graphics card (about
  63 MB at 4K) and their set-up, about 4 ms inside that opening. Now they can be made behind a loading screen before it. The same
  pictures; the memory is held from the loading screen on instead of from the first menu. Made only on a loading screen into an
  interior once the old place's video memory has gone (one check together with `GpuMenuShotSpare`'s upload memory), never in play;
  given back if video memory climbs back up right after, early in the next loading screen if no menu used it, and when the mod
  gives its other keeps back.
  `GpuMenuShotBuffersAhead=0`: as before.
- **The local map's markers made once when the map opens on it** (`MapLocalListOnce`, new; default off until it has been
  measured, reviewed and played; a performance improvement for a game cost). The game makes them in the opening frame, throws them
  away two frames later and makes the same ones again. Now they are made once, just before the page is first drawn, and the second
  time only if one of them is different. `MapLocalListOnce=0`: as before.
- **The markers of the map page you do not see are made a little later** (`MapHiddenListLater`, new; default on (5); a performance improvement, not a bug fix; needs `MapPopupSpread`). Once you had looked
  at the local map, every later opening of the world map also made the local map's markers in its first frame (3 to 10 ms), and an
  opening on the local map made the world map's (about 11 ms for 112 places). They now wait for frames with room, a long list in
  parts, and the rest are made at once when that page comes up; a map closed before that makes none of them, or only some.
  Add 4 (not measured yet): at the session's first opening on the local map, the game's zoom and position steps for the hidden
  world map no longer make its markers (about 11 ms) just before the game removes them again in the same frame.
  `MapHiddenListLater=0`: as before.
- **The first map opening of a session, and some after a loading screen, made every marker twice** (`MapPlayerTurnReuse`, new; on in this build; a performance improvement, not a bug fix; needs `MapPopupSpread`). The game sends the list of markers
  a second time, and only the direction of your own marker differs. The markers are now kept and only yours is turned.
  `MapPlayerTurnReuse=0`: as before.
- **First menu open after a loading screen: the menu is already built** (`MenuPrebuildLoad`, new; off, still being
  tested; a performance improvement, not a bug fix): the inventory, magic and character pages used to build the menu's
  whole screen in the frame you opened them. Behind each loading screen the menu is now built once ahead (on the page your
  menu key opens) and the first open after the load uses it; it opens fresh as before. `MenuPrebuildLoad=0`: as before.
- **The inventory, magic and character pages ready for their first open after a loading screen** (`MenuPageAhead`, new; off,
  still being tested; a performance improvement, not a bug fix): the game throws the inventory, magic and character pages away
  at every close and makes the open page anew at the next open. Behind each loading screen one spare of each page you have
  opened is now made the same way and handed to the game at that page's next open; the game sets it up as a new page, so
  it opens fresh as before. In our tests the inventory opened about 8 ms faster, but the work came back two frames
  later, so it stays off for now. `MenuPageAhead=0`: as before.
- **`MapIconKeep`: a mod's map marker could stay in memory for the rest of the session** (**our bug**, since 2.0.1; found by
  reading the code, not seen in play). It cannot happen with the game's own markers, only with a map mod that brings its own
  marker type: if the engine numbered such a marker only after we had noted it, we did not let it go. Memory only; the map
  looked and worked as it should.
- **The first menu of a session no longer waits for the graphics card** (`GpuMenuShotProbeAhead`; default off in this
  build; a performance improvement, not a bug fix; needs `GpuMenuShot`): `GpuMenuShot` draws the menu's background
  picture on the graphics card, but it learned the screen's format only at the first menu of each session, so that one
  menu's picture was left to the game, which waits for the card (about 60 ms longer than the next openings at 4K). The
  format is now learned during play by the same small check (it reads the screen's description and copies nothing), so
  the first menu is drawn on the card too. The same pictures. `GpuMenuShotProbeAhead=0`: as before.
- **The menu backdrop's placeholder made ahead** (`GpuMenuShotSpare`; default on in this build; a performance improvement,
  not a bug fix; needs `GpuMenuShot`): each time a menu opens, the game first makes a screen-sized picture of zeros for the
  backdrop and copies it twice on the main thread (about 7 ms of the open frame at 4K) before the real picture is drawn over
  it a frame later. It is now made ahead and handed out at the next opening: the same zeros, the same game call, only made
  earlier. It is made behind a loading screen, or in a calm moment while a player menu (inventory, magic, character, pause)
  has been open for 90 frames (1.5 seconds at 60 fps), only when the graphics card has room for it and only when the frame
  has room for the extra work (judged from the last frames and from the current frame's time so far). Costs one more
  screen-sized picture in memory (about 32 MB of video and of system memory at 4K). In our tests the inventory opened about
  6 ms faster (4K), and no frame of 28 ms or more came from making it. An opening with no
  loading screen and no calm menu before it, and containers, dialogues and books opened before a player menu, are as
  before. `GpuMenuShotSpare=0`: as before.
- **`MapIconKeep` finds the map markers' fields faster** (no new setting; our own code): the kept markers' fields were found
  by name through a list that every look-up searched from the start, a few milliseconds of each map opening and closing with
  a few hundred markers. It now uses a hash table with the same entries, so the results are the same.
- **Opening the map on the world page: the local map's pictures taken only when the local map page needs them**
  (`MapLocalCaptureLazy`, game behaviour; default on in this build). Each time
  the map opens, the map screen has the game photograph the area around you from above (a depth and a colour picture)
  for the local map page three times, all of the same place: twice in the opening frame and once about 0.4 s later,
  which made those frames slow. While the world map page is shown, the game still places its map cameras over you as
  before (the local map's markers are laid out against them), but the pictures are not taken; they are taken once when
  you switch to the local map page, and the map screen's own set at that switch is then not taken again. That first
  switch after such an opening has one more short slow frame than before (in our test 27-35 ms, 3 switches) unless
  `MapCaptureAnimWakeFix` (game bug fixes, below) is on too, which removes it (preliminary, 3 switches); the opening
  and the switch together still have fewer slow frames (2-3 of 28 ms or more against 4). The old game stands still while
  the map is open (wind, flames and light effects keep moving), so the local map shows the same place in the same state.
  Openings on the local map page are as before. A map mod that reads the pictures through the map's own functions gets
  them taken first; a mod that shows them some other way (for example through the local map's material on the world map
  page or outside the map) shows the last pictures taken until the next set, possibly of another place.
  `MapLocalCaptureLazy=0`: as before.

- **Opening any menu: about 6 ms less main-thread work at 4K, two or three frames after the key** (`GpuMenuShot`, no new
  setting; our own code since 1.3.0). The game keeps a copy of the menu's background picture for pages that ask for it later
  (33 MB at 4K). Our fix made that copy, and gave the memory it came from back to Windows, on the main thread (median 5.9 ms
  at 4K, 88 openings); with the map opened in two frames that often fell into the second one. Both are now done in the
  background and the main thread only takes the finished copy over (0.00 ms in 39 of 39). We have not shown yet that a frame
  gets shorter by it. The picture you see is made by the graphics card in the first frame, as before.

### Game bug fixes
- **People behind the open map rest instead of animating** (`MapCaptureAnimWakeFix`; **game bug**, also without the mod;
  default on in this build). The game stops animating characters about a second after they were
  last drawn, and the world is not drawn while the map is open. But each picture the map takes of the area around you for
  its local map page (when it opens, and at each page switch) counted as drawing the people in it, so they went on
  animating fully, unseen, for one more second each time: several milliseconds of work per frame for most of a second
  (in our test about 3-5 ms more on the main thread and 5-18 ms more on helper threads). Those pictures no longer count:
  the people rest behind the map as the game meant, the local map pictures look the same (one taken at a page switch may
  show people in the pose of about the map's opening instead of a moment later), and the world looks the same when you
  close the map. With `MapLocalCaptureLazy` on, this also removes the one extra slow frame that key adds to the first
  switch to the local map (preliminary: 0 of 3 switches instead of 2 of 3). A map mod that uses the game's map screen or
  takes its pictures in a paused menu keeps the fix; a minimap mod that takes them during play, and a mod's own
  pictures, are not changed. `MapCaptureAnimWakeFix=0`: as before.
- **The map's title line names your area and date every time** (`MapTitleFix`; **game bug**, very likely also without the mod: seen
  with all of this mod's menu settings off; default on in this build). After you had walked forward through the
  menu's tabs from the map past the quest log to another page and closed the menu there, the next map opening showed "The Colovian Highlands"
  and a made-up date. The map page is now told its title again when it turns from the quest log to a map. `MapTitleFix=0`: as before.
- **Clouds that jump in and out: a fix being tested** (`CloudEmptyLayerFix`, new; **cause found and first fixed by
  [viktor2097](https://github.com/viktor2097/CloudCoverageFix)** (kernel0010 on Nexus) with the ReShade add-on
  CloudCoverageFix, thank you; the division behind it is in **the game's own shaders**, and viktor2097 saw the flicker on a
  clean install too; default on; **not yet tested on a PC that has the problem**). The game's clouds have two layers,
  and in most weathers the second one is empty. The cloud shaders then divide by zero, and depending on the graphics driver, or on a value a hair below zero, the
  empty layer could come out as a full one: a veil over the whole sky, reported mostly with NVIDIA cards and DLSS frame
  generation. With `CloudEmptyLayerFix=1` the empty layer reaches the graphics card with harmless numbers; no shader is
  changed, and weathers with a second layer are left as they are. Not covered: storm weathers (thunderstorms and
  the Shivering Isles' storms): the fix does not help there. To try it, start the game with the key at
  1: switched on from 0 it needs a restart. It builds on viktor2097's finding, works in another way than their add-on,
  needs no ReShade and contains none of its code. It does not explain sunlight on the ground
  that switches on and off. The log (lines with `[clouds]`) says which values the game used: please send it with a
  report. `CloudEmptyLayerFix=0`: as before.
- **Wading footsteps on the dry road beside Skingrad's pond: fixed** (`WaterVolumeDryGroundFix`, extended; **game bug**,
  also without the mod; reported by Hexaae in the thread of pull request #75 after 2.0.1, thank you). 2.0.1's fix of
  this key stopped the swimming and the splashes on dry ground inside the game's water boxes but missed the footsteps:
  the game picks a footstep's sound partly from a second water reading, how far the feet are above the nearest water
  box, which says "in water" when the feet are inside a box. So on the dips of that road your own steps still sounded
  like wading (in our test 17 of about 45 steps of a walk along the road, with and without 2.0.1). A footstep now takes
  the ground's sound and foot effect when every water box around the feet is dry ground by the same two rules as 2.0.1's
  fix (2-3 of those steps remain, where the box's top lies within 2 units over the road). Wading into the pond, swimming
  and splashes are as before, and a ridden horse's steps are unchanged in our test. Only the footstep's surface changes:
  its sound and the small effect at the foot follow the ground. `[drywater]` in the log.
  `WaterVolumeDryGroundFix=0`: as before.

### Fixes of our own bugs
- **The local map could open on empty parchment** (**our bug**, shown for 2.0.1; `MapPopupSpread`). After loading a save
  made inside a building, the first opening of the map did not move to where you are: the name and the date were there, the
  map was not, until you pressed "Center On Player" or opened it again. `MapPopupSpread` kept the map's markers aside
  at the moment the game looks for yours to centre the map. The markers are now made at once in that case, as in the game.
- **The map kept no markers after an opening without any mouse event** (**our bug**, since 2.0.1; `MapIconKeep` with
  `MapPopupSpread`). When the map was opened and closed with no mouse movement reaching it before closing (we have not
  tested whether a gamepad session does this), the marker clear at the close could be put off and then run without `MapIconKeep`'s
  keep, so the next opening built every marker anew (an opening frame of about 190-220 ms instead of about 110 in our
  tests). The clear at the close now always runs at once, as in the game itself.
- **`MenuFilePrefetch` could read a little past its 64 MB limit** (**our bug**, since 2.0.1; issue #84, reported by
  MikalaiKryvusha, thank you). When less than one read buffer (256 KB) of the limit was left, the last read still asked
  for a whole buffer, so up to 256 KB more could be read in a folder of very large menu files. The game's own menu
  folder is about 1 MB, so nothing changed in practice. The last read now asks only for what is left.
- **`MonitorNativeCache`: a monitor whose device ID cannot be read is asked for afresh every time** (**our bug**, since
  2.0.1, latent; issue #84, reported by MikalaiKryvusha, thank you). The key keeps Windows' preferred screen mode while
  the monitor's registry data stays the same. When Windows failed to give a monitor's device ID, the rest of that data
  was still used as the key, so a kept answer could be reused although the monitor could not be identified. Such a
  monitor now counts as unreadable: Windows is asked, as for any data that cannot be read.
- **`MapIconKeep` switched off while the game runs no longer keeps the marker templates** (**our bug**, since 2.0.1;
  issue #84, reported by MikalaiKryvusha, thank you). With the key switched from 1 to 0 in game, the fix still noted the
  state of every new map marker. It now drops what it noted at the switch and notes nothing while off; switched on
  again, the first marker of each kind the game makes notes it anew. No change while the key stays on.
- **`SaveDataBulk` no longer counts statistics nobody reads** (**our bug**, since 2.0.1; issue #84, reported by
  MikalaiKryvusha, thank you). The fix counted every reused name and written object although the public build never
  reports these numbers; the public build now counts nothing. Same save bytes.

### Benchmark kit
- **The benchmark report shows the game's window size and refuses to compare different sizes** (**our bug** in the kit, since the report's first version;
  issue #84, reported by MikalaiKryvusha, thank you). A stock run at 1920x1080 against a fix run at 3840x2160 gave
  `REPORT-RESULT ok` and a 16 % change between two different window sizes. `report.md` now lists each window size
  with its runs; when the sizes differ (between the sides or within one side) it says **Not comparable**, and
  `Bench-Report.ps1` ends with `REPORT-RESULT not-comparable`. The kit then says so instead of offering the report for
  sharing. `tools\Test-BenchReportWindow.ps1` tests it with made-up runs, without the game.

### Install
- **The report tool is now a separate, optional download** (`OblivionPerfFix-<version>-ReportTool.zip`). Some antivirus
  programs flagged its PowerShell script (`OblivionPerfFix-CollectReport.ps1`, started by the `.bat`) as a false
  positive and blocked the whole download. The main zips now hold only `version.dll` (`OblivionPerfFix.dll` on the OBSE64
  route) and `OblivionPerfFix.ini`. The report tool is only needed when we ask for a crash or hang report: extract its zip
  anywhere and double-click the `.bat`; it finds the game itself. The guide also lists the three files to attach by hand.
  Nothing else changed: the tool collects the same things as before. If you still have the old `.bat` and `.ps1` next to
  the DLL, you may delete them.
- **Xbox / PC Game Pass: no longer marked experimental, and the folder named right.** Players confirm the fix works on
  Game Pass. The guide named the game folder `C:\XboxGames\The Elder Scrolls IV - Oblivion Remastered\`; the Xbox app
  makes `C:\XboxGames\The Elder Scrolls IV- Oblivion Remastered\Content\` (the files go into
  `OblivionRemastered\Binaries\WinGDK\` under it, next to `OblivionRemastered-WinGDK-Shipping.exe`). A few fixes cannot
  find their code in the Xbox build and switch themselves off; the log lists them. Thanks to Thorinas and PoshMrTeatime
  on Nexus.
- **NVIDIA DLSS ghosting: a tip in the README and the guide's FAQ.** Trails behind moving things with DLSS (most in rain,
  by water, in the dark, and with newer DLSS models put in by the NVIDIA app or an override tool) come from DLSS, with or
  without the fix. Adding `r.NGX.DLSS.AutoExposure=1` under `[ConsoleVariables]` in the game's `Engine.ini` lets DLSS
  measure the brightness itself and cures it for players. Thanks to deadman666zx3 and XxDeexX on Nexus.

## 2.0.1
2026-12-12. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental).

**In short:** faster container, map and save frames, fixes for game bugs (menus
and saves slowing down after a container, doors that stop responding on very long saves, the Chameleon look staying
after Invisibility, swim sounds and splashes in the wrong place, stuck persuasion cones, a crash after a move in the
saddle and one when a command arrives for a character that is gone) and fixes for our own bugs (a black-screen freeze
with frame generation still possible in 2.0.0, colour flashes on a Mac, upload pages kept in system memory on 8 GB
cards, dialogue subtitles gone for some players). Everything below is on by default; each entry names the key that
switches it off (an `.ini` from an earlier version without these keys gets the same defaults).

### Performance
- **Opening a container: shorter pause, most for players who carry a lot** (`ItemSortMemo`; a
  performance improvement, not a bug fix): the list of a chest's, body's or shop container's items and everything you
  carry was sorted by working out both items' condition again for every comparison. Each item's condition is now worked
  out once per list. In our lab test the condition work went from about 7 ms to nothing per open with about 170 items and
  from about 24 ms with about 320 items. The list is exactly the same. `ItemSortMemo=0`: as before.
- **Opening a container: the list's rows made without two searches through every earlier row** (`ItemTileFast`;
  a performance improvement, not a bug fix): for each item the game looked through every row made so
  far for one to re-use (there are none when a container opens) and looked up the list's scroll bar by a name search that
  also went through every row made so far, so both grew with the square of the number of items. The first is skipped when
  the list starts empty, the second is remembered while one list is built (new rows' names are checked first). The rows,
  their order and everything shown are exactly the same. `ItemTileFast=0`: as before.
- **Shorter pause when the game saves** (`SaveDataBulk`; a performance improvement, not a bug
  fix): the game's own save data (mostly the physics state of every movable object) is written without converting the
  same names to text again and again and without growing its buffer step by step. In our lab test with two long games'
  saves the save's frame went from about 203 to 140 ms (5.9 MB save) and from 111 to 82 ms (2.8 MB save). The saves are
  byte for byte the same. `SaveDataBulk=0`: as before.
- **Map opens and closes faster** (`MapIconKeep`; a performance improvement, not a bug fix):
  the map's markers are kept when you close it and used again by the next open, after being set up as new ones, instead
  of being made anew each time. In our lab test the opening frame went from about 190 to 111 ms and the closing frame from
  about 50 to 32 ms. Same markers; every open still shows them as the game builds them. `MapIconKeep=0`: as before.
- **Map, one marker rebuild less per open** (`MapPopupSpread` + 16, so `21`, the new default;
  a performance improvement, not a bug fix): the second full rebuild of the map's markers two frames after opening is skipped when its
  list equals the markers shown; that frame about 180 -> 30 ms in our lab test. Same markers; each open still starts fresh.
- **First conversation of a session after a virus-definition update or a restart: should no longer wait on slow menu file
  reads** (`MenuFilePrefetch`, game behaviour). The first time a menu opens, the game reads its
  layout files from disk while the frame waits; right after Windows has updated its virus definitions (a few times a day)
  or after a restart those first reads can be slow (3-5 ms per file in our start-ups); in one of our play sessions that
  began right after such an update, the first conversation took about 17 ms longer than the next one. A low-priority
  helper now reads the game's menu layout files (about 80 files, 1.1 MB) once right after the game starts, so those
  first reads should come from memory. It covers an update before the game starts, not one during a session. It only
  reads (files deployed as symbolic links are skipped); every menu is built as before. All our test runs had the files
  already cached, so the gain in a slow start-up is not yet measured. Tested on an NVMe disk only. `MenuFilePrefetch=0`:
  as before.
- **Game start, Graphics settings page and display changes: a slow question to Windows asked once instead of every
  time** (`MonitorNativeCache`; **our cost**, added in 1.2.4 by `MonitorNativeFromWindows`).
  Since 1.2.4 the mod asks Windows for each monitor's preferred resolution every time the game re-reads your monitors
  (about 12 times while the game starts, four times the first time the Graphics page is built, and after display
  changes such as the safe-zone setting), and Windows takes about 6.5 ms to answer each time on our test PC. The answer
  is now kept per monitor and asked again whenever anything we can read that it depends on changes (the monitor, its
  data or EDID override, the connection, a driver restart, its resolution list, the resolution or the refresh rate), so
  the game sees the same resolutions as before. On our test PC a monitor re-read went from 12.1 to 5.7 ms, and the two
  frames of a safe-zone change from 52-56 to 21-28 ms. `MonitorNativeCache=0`: as before.

### Game bug fixes
- **Menus and saves no longer slow down after you open a container** (`MenuShotRebindFix`; **game bug**, also
  without the mod). Opening a chest, a body or a shelf asks for the menu's background picture twice, and the game forgot the
  first request in between without letting go of it. From then on, until you quit, every menu's background picture and
  every save's thumbnail was copied once more per container you had opened (about 3 ms each at 4K), and `GpuMenuShot` and
  `SaveThumbnailAsync` stepped aside for the rest of the session, so each later menu opened about 45 ms slower at 4K. The
  forgotten request is now let go when the game asks again, as the game itself lets go of an answered one. Pictures,
  saves and gameplay stay the same. `MenuShotRebindFix=0`: as before.
- **No crash shortly after a move to another world in the saddle** (`RiddenHorseRemovalFix`, a third part; **game bug**,
  reachable only with this fix's first two parts on (since 2.0.0): without OblivionPerfFix the game already crashes at the
  move itself). After a script or the
  console moved you to another world while riding, the game could still crash a moment later when the horse left behind
  in the old world had a health, fatigue or other value change: the game sent the value (and then the horse's carried
  weight) to the horse's Unreal-side store, which was already cleaned away. Such an update is now dropped (it has nowhere
  to go). Nothing else changes.
- **Persuasion: the cones no longer get stuck grey and stop turning** (`PersuasionWheelResetFix`; **game bug**, also
  without the mod; described on the UESP wiki's Persuasion page, thank you). Sometimes the
  four cones of the persuasion minigame stopped turning and all showed the same grey, with no likes or dislikes, although
  it was not the first persuasion with that person; picking each cone once still finished the round, and reopening the
  persuasion screen cleared it until the next time. The game readies the wheel for the next round only when the round's
  data changed, and that data follows the disposition, so a round that ended with the disposition where it started (or
  nearly, common at high disposition and at 0) left the wheel as it was. The wheel is now readied after every round, as
  it already was after every round that moved the disposition. `PersuasionWheelResetFix=0`: as before.
- **Doors that stop responding after about 210 to 500 hours of play: fixed** (`SceneClockCarry`; **game bug**, also without
  the mod; issue #66, reported by Shevvv, thank you). On a character with a very long life in the world, a door opens or
  closes once and then ignores you until the next loading screen; gates, levers and traps stop the same way. The old
  engine times those animations on one clock saved with the game; it is stored with too few digits, so on a long save a
  short frame no longer adds anything and the clock stands still above about 32 fps. The fix adds each frame's time to the
  clock with full precision from 36 hours of that clock on; below that nothing changes, and the save format is unchanged (a save made with the fix loads normally without it).
- **Nearly invisible after Chameleon and Invisibility overlap: fixed** (`SwitchLookRestoreFix`; **game bug**, also
  without the mod; issue #48, reported with a save-free repro by luisAzcuaga, thank you). When a Chameleon and an
  Invisibility effect overlapped on a character (either order) and both had ended, the character kept the Chameleon look
  until the next load: the second effect saved the first one's look as "what was there before" and put it back at the
  end. The effect's clean-up now puts back the materials the character wore before the first effect. One effect alone,
  a re-cast and effects that do not overlap look as before; the only material difference there is that a piece worn in
  first and third person now gets its own material back instead of the other copy's (no visible change in our tests).
  The same clean-up, after any Chameleon or Invisibility, also made the first-person weapon and shield show up in ray
  tracing and left custom depth and dithering on for the character; after a single effect those three now return to
  what they were before it (after overlapping effects a few pieces can still show the game's own dithering, and when the
  view was switched between two overlapping effects all three are left as the game sets them). Quitting to the main menu
  (then starting a new game) or loading a save while one of these effects was on left 17 of the player's 38 material
  slots with the effect's materials (still so a minute later in our tests); they are now put back once the game has
  shown no such effect running for about a second.
- **Other swimming characters heard in your ears from any distance: fixed** (`SwimSoundPositionFix`; **game bug**, also
  without the mod; found while looking into issue #64, split from #52 reported by Hexaae, with the sound-bank investigation
  of #64 by luisAzcuaga, thank you; the animal splash reported in #64 is not reproduced yet and stays open). Another
  swimming character's strokes played in both ears at full loudness wherever they were. The game's sound data has a third-person
  version of the swim sound that comes from the swimmer and fades out over 40 m, but falls back to the player's own
  "in your head" version for everyone the game sets no camera view for, which is everyone but you. The fall-back is now
  the third-person version, changed in memory while the game loads its sounds. Your own swimming sounds as before in
  first and third person.
- **Swimming on grass and a water splash on a dry road: fixed** (`WaterVolumeDryGroundFix`; **game bug**, also without
  the mod; issue #64, pull request #75 by luisAzcuaga with the cause, the survey of the water boxes and the fix, the
  Skingrad place found by Hexaae, thank you). The game marks water for gameplay with invisible boxes and draws the water
  separately; in a few places a box reaches over dry ground. On a meadow by the lake east of the Imperial City you swam
  on the grass after a fall; on the road beside Skingrad's north-west pond a jump, or your horse's step, made a water
  splash right beside you; and on the shore road from Water's Edge towards the Wayshrine of Stendarr a galloping horse
  splashed on a dry stretch where the sea's box lies a few units above the road (also on the grass by Water's Edge). A
  character now counts as in such a box only where water is really around it: inside the box of a pond or lake above
  sea level only where the lake's own collision shape is around it too; in the sea's box (the sea, Lake Rumare and the
  rivers) a walking character whose body dips less than 2 units (about 2 cm) into it is not in water. So at the very
  edge of sea-level water, where it is thinner than that under a walking character, there is no splash either; it comes
  a step further in. Checked unchanged: swimming and diving in the lake by the Imperial City and in the deepest inland
  lake, falling into that lake, a horse, a mud crab, slaughterfish and a swimming NPC in it, riding and walking from the
  meadow into the lake and out, the ford at Water's Edge (horse splashes in the water), jumps on that road, and gallops
  along the shores at Water's Edge, Leyawiin, the Imperial City Waterfront, Sideways Cave and Anvil's bay. Water Walking
  was not tested in the game (argued from the code). Arrows, spells and objects are not affected.
  `[drywater]` in the log. `WaterVolumeDryGroundFix=0`: as before.

- **A crash in the open world when a command arrives for a character that is gone: fixed** (`GoneObjectCommandGuard`;
  **game bug**, at a check the game's own code lacks; issues #67 and #83, reported with four crash reports by Gobzyara, thank you).
  The old engine sends the Unreal side short commands about characters (for example "load this character's files ahead of
  time"); when one ran after the character's Unreal object was gone, the game's code asked that missing object which world
  it was in and closed. Such a command now does nothing and is counted in the log (`[gonecmd]`). 38 more commands with
  the same missing check are covered too (among them a drawn weapon, quiver and ammo, the current spell, actor values,
  combat targets, a magic hit effect, a subtitle, a shield bash, traps, attack reach, arrows, closing a spell-effect menu,
  a ghost state, emotions, where a character looks, a character's life state, a door teleport, stopping a spell), and
  three that would crash the same way for an object of an unexpected type (the fall timer, body parts, disabling
  controls). Other commands about menus and a few other kinds of objects have not been checked yet. Characters that exist are handled exactly as
  before. Our character pacing may make that moment more frequent; we have not seen the crash ourselves.
  `GoneObjectCommandGuard=0`: as before.

### Fixes of our own bugs
- **Map markers: a change made while the fix still held a marker list could be missed** (`MapPopupSpread`; **our bug**,
  latent, in every version since 1.3.0; not seen in our tests). If a map function ran on a map whose own marker list the
  fix was still holding, the fix built the list first and then forgot that the function had run, so a later rebuild from
  an equal list could keep markers that function had changed. The call now counts after the list is built.
- **Sky, fog or sunlight settings changed by another mod could fail to show until the weather changed them: fixed in
  `AtmosphereDirtyFilter`** (**our bug**, in every version since the key came in; it affects setups where something
  other than the game's weather system writes these settings, such as weather, lighting or sky mods and script mods;
  flicker reports from players on Nexus Mods led us here, thank you). The key skips the sun, moon, fog, sky and sky
  light rebuilds that the weather asks for when nothing changed. Up to 2.0.0 it judged "nothing changed" by looking only
  at the weather's own write, so a value another mod had written directly stayed off screen until the weather next
  changed that object itself: usually within a moment while time runs (the weather keeps adjusting the sun and sky), but
  possibly not at all while time stands still or the weather holds that object steady. It now also compares each object
  with its settings at its last rebuild, so any change shows at the next request, whoever made it, and it skips only
  when both checks agree, so it never skips a rebuild that 2.0.0 made; the speed gain stays the same. In our test, with
  time stopped, a sky setting written directly by a script 39 times showed every time without the key and with the new
  comparison (re-checked on the final build), and not once with the 2.0.0 one. Whether this is the cause of the reported
  flicker is not known yet.
- **Black-screen freeze when leaving a building with FSR frame generation, still possible in 2.0.0: fixed
  (`FrameGenOffRaceFix=2`, the new default)** (**our bug**: the 2.0.0 fix, `FrameGenOffRaceFix=1`, missed a case; reported on Reddit with a
  CollectReport zip, thank you). The game switches frame generation off from one thread and on from another; 2.0.0 stopped
  an "on" that came in while the "off" was being applied, but an "on" the game had sent for an earlier frame could also
  arrive just after the "off" had finished, when the thread that hands frames to the graphics card runs a little behind,
  and the next "off" then waited for ever. Setting 2 drops such an "on" as well; the "on"s of the frames after the "off"
  pass as before, so frame generation comes back after loading screens as usual. In our tests with the game's own FSR
  3.1.0 DLL, when we made that late "on" happen with a test setting, the game froze 5 of 5 times with 1 and 0 of 5 times
  with 2. The log's `[fgrace]` line now counts these late "on"s (also with 1), and a hang record lists the last 16 frame
  generation switches.
- **Colour flashes on a Mac (CrossOver): fixed** (`RdgSubmitBatchMacOff`, on by default; **our
  bug**: our `RdgSubmitBatch`, on by default since 1.0.0, misbehaves under CrossOver's translation layer; reported by a
  Nexus user, thank you). On CrossOver (Wine on macOS) some places flashed violet, white or rainbow colours over the whole
  screen, and `RdgSubmitBatch=0` cured it. With the new key at 1 (the default), `RdgSubmitBatch` is treated as 0 when the game runs
  under Wine on a Mac, or on a Wine whose host system can't be read; Windows and Linux (Proton, Steam Deck) are unchanged.
  Start-up only; with the key at 0, `RdgSubmitBatch` stays as the ini says, so set it to 0 to try batching on a Mac. We have no Mac,
  so this is built from the report and not yet confirmed there. The log's first lines now include one `[host]` line:
  the Windows version, or under Wine the Wine version, the host system (Darwin or Linux) and the route (Proton with its
  name, or CrossOver), so Mac and Linux reports identify themselves. It holds names and versions only, never a path.
- **Upload copies left in system memory on 8 GB graphics cards: fixed** (`LoadStagingRamGiveBack`, on by default;
  `LoadStagingRamGiveBack=0` keeps 2.0.0's behaviour; **our bug** in 2.0.0). `LoadStagingRam` makes the game's upload pages in system memory while a loading screen is up
  and should give them back in the first seconds of play. When video memory was nearly full after the screen, as it usually
  is on 8 GB cards, about 20 of them stayed in use for the rest of the session. Now video-memory pages are made
  again ahead of time (no more than the game keeps without `LoadStagingRam`), and the system-memory pages go back within
  about 2 seconds of every loading screen. The lower video memory peak during loads stays. On our card (PCIe 4.0 x16, with an
  8 GB card's limit simulated) we measured no difference in GPU time. Cards with a narrower PCIe link may gain, but we have
  not measured that. Where upload memory is system memory anyway (no Smart Access Memory / Resizable BAR), nothing changes.
  The key can be switched off again while the game runs.
- **Dialogue subtitles gone for some players: fixed** (`PersuasionSubtitleFix` reads the game's option;
  `DialogueSubtitlesSettingFix` removed; **our bug** in 2.0.0; issue #57, reported by Hexaae, thank you). Our 2.0.0 keys for
  the persuasion line and for the dialogue window followed a hidden old-engine value in `Oblivion.ini` (`bDialogueSubtitles`,
  on no options page) instead of the game's own Subtitle Visibility option (Settings > Interface). Where that hidden value
  was 0, dialogue subtitles disappeared completely, also with the option on. The game always followed its own option, so the
  2.0.0 note that it ignored the "Dialogue Subtitles" option was wrong. `DialogueSubtitlesSettingFix` is removed (an `.ini`
  that still has it gets one `[dlgsub]` line in the log; nothing else happens). `PersuasionSubtitleFix` now reads the in-game
  option: on = the persuasion reaction shown once; off = no subtitles, as the game does everywhere. It now needs
  `NpcCreationPacing` (on by default).
- **Diagnostics: the tick split no longer causes one "handled" access violation per launch** (**our bug** since 1.2.3, only
  with `HitchLedger=1` and `HitchLedgerTickSplit=1`, both off by default; nothing the player could see). When it first
  meets a kind of game tick, the tick split checks whether the tick's target is a game object. For a few kinds the target
  is not one, and the check read the memory, hit the error and caught it itself, so a crash record's "first-chance
  fatal-type exceptions" count showed one "handled" entry (`OPF+0x...` in the places list) in every session with the tick
  split on. It now checks that the memory can be read first and gives the same answer; the counter stays at 0.
- **Sight-line helper: a bookkeeping table that filled up in long sessions** (`PerceptionLosPrefetch`; **our
  bug**, in every version since 1.6.0-beta; nothing the player could see; found by Necroseed, #63, thank you). The key
  noted every character's perception round in a table that only an experimental option, never part of the release, ever
  reads. The table was never emptied in play, so once about a thousand characters had passed through a session, each
  round of a character new to it searched the whole table: about 1 microsecond each, far below what a frame can show (not
  measurable in play). The rounds are now noted only while that option is on, and its table no longer fills up.

### Benchmark kit
- **The 1% and 0.1% lows explained** (docs; pull request #80 by Necroseed, thank you). `docs/benchmark.md` now says
  how the lows are computed (`1000 / p99` and `1000 / p99.9` frame time, not the mean of the slowest frames), where
  each is reported, and why numbers from other tools may not be comparable.
- **A game copy that Steam does not start can be measured: `$env:OBLIVION_LAUNCH_METHOD`.** With `$env:OBLIVION_GAME_DIR`
  pointing at a copy that has `steam_api64.dll` (a second, separately modded copy next to the Steam one, for example),
  the benchmark asked Steam to start the game, and Steam started its own copy instead. `OBLIVION_LAUNCH_METHOD=Direct`
  starts the exe of that folder (`Steam` keeps the Steam launch); without the variable nothing changes.
  `tools\GamePaths.ps1` shows the choice on its `launch:` line and refuses any other value; the benchmark runner stops
  with that message instead of falling back to the Steam copy (pull request #69 by MikalaiKryvusha, thank you).
- **The benchmark keeps the DLL's crash record of every failed attempt** (issue #70, reported by MikalaiKryvusha, thank you).
  When a run stalled or the game crashed, the kit kept the DLL log but not `OblivionPerfFix-crash.txt`, which the next
  game start overwrites. It now copies that file (and the OBSE-plugin copy) into the attempt's `crash-N` folder before
  the game is ended, and notes in `problem.txt` when the record says the stalled frame finished by itself.
- **The benchmark report's `result-*.json` files no longer carry the game folder** (our bug in the kit; issue #70, reported by
  MikalaiKryvusha, thank you). The kit's README says the files hold no folder names, but a result kept the first lines of the
  fix's log, and one of them (`PluginPrefetch: reading the active plugin files of ...`) names the game folder. The report's
  clean-up also missed that folder (it only knew your profile, `AppData`, user name and PC name) and could not find any folder
  in a `.json` file at all, because JSON writes every backslash twice. The runner now replaces folders in the log lines it keeps,
  and `Bench-Report.ps1` replaces, string by string in the `.json` files and in `report.md`, the game folder, Steam library,
  Saved folder, the kit's folder, your profile and any other drive or network path with placeholders such as `<game folder>`
  and `<path>`. `tools\Test-PathScrub.ps1` tests it without the game. Files you made with 2.0.0 still hold the folder: edit
  or regenerate them before you share them.
- **Benchmark: the spectator camera drew a 16:9 picture on screens that are not 16:9** (**our bug** in the benchmark kit since it
  first shipped; reported on Reddit by a player at 5120x1440). The camera the spectator mode spawns is an engine `CameraActor`,
  which is born locked to 16:9, and the kit copied the game camera's field of view and post-process settings but not that lock.
  On a 32:9 screen the 3D view was 2560x1440 with black bars left and right, half the pixels of the window; on 21:9 it was
  about three quarters. Runs on such screens therefore rendered fewer pixels than normal play, so absolute fps there was too
  high. Comparisons inside one run, and everything on 16:9 screens, are not affected. The kit now copies the game camera's
  aspect settings, so the view fills the window; the field of view is the game's own. Re-run on a wide screen to get numbers that
  match your play.


## 2.0.0
2026-12-06. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental).

**In short:** OblivionPerfFix leaves beta. It started as 1.0.0-beta on 2026-10-17; the last beta was 1.7.0-beta. 2.0.0
is the same fix with more of it switched on and the beta label dropped. What it brings over 1.7.0-beta: fixes for
several crashes and freezes (a black screen with frame generation at the main menu, doors and fast travels; a crash
after a ride, after a script moved you to another world in the saddle, one after an arrest's jail transfer, and a rare one on the old engine's loading
thread), fixes for game bugs (the Light spell going dark after a door or a save load, the persuasion line shown twice,
the Dialogue Subtitles option, arms after a swim, the compass and the horse's line with a gamepad, a DualShock 4 over
Bluetooth, a spell flash stuck on you after a load, Oblivion gates showing up before the main quest opens them),
shorter frames when a conversation or menu closes, a shorter black screen at start-up, and a lower video memory peak
at the end of a loading screen. Everything above is on by default, each entry below names the key that switches it off
(an `.ini` from an earlier version without these keys gets the same defaults). Some tweaks stay off by
default: `WaterLineGate` (it gains little), `FoliageDetailTrim` (it may change the look) and the two optional
`EquipRefreshKeep` keys from 1.7.0. The benchmark kit has two fixes of its own (last section).

### Performance
- **Shorter black screen at start-up: two new keys, on by default, `FormCastCache` and
  `OwnerScanHint` (game behaviour).** While the game's old engine loads its plugins before the first logo, it fills a
  table of 25 C++ type casts for every form it reads, and for each of about 20,000 repeated dialogue lines it walks its
  whole topic list from the start to find the line's topic. `FormCastCache=1` keeps the casts' results per form class
  (only for classes whose casts cannot depend on anything but the class) and `OwnerScanHint=1` checks the topic of the
  previous line first, with the game's own test, and walks the list only when that topic does not hold the line. Both
  give exactly the game's results (a check mode in our lab build compared them on 123,320 tables and 17,009 topic
  answers of a real start-up: no difference). In our 4K start-ups (two each way) the stop that holds the old engine's
  data load went from about 0.75 s to 0.3 s (`FormCastCache` alone: about 0.17 s of that, `OwnerScanHint` the rest),
  and the frame rate counter's drop before the logos (the pauses between the
  first frames) from about 2.5 s of pauses to 2.1 s. `FormCastCache=0` and `OwnerScanHint=0` switch them off (a restart
  switches either way).

- **New, on by default: `LoadStagingRam` (lower video memory peak at the end of a loading
  screen).** The game already frees the old place first; the peak at the end of a load (often within a few percent of
  the card's budget) is the new place plus 0.6-0.9 GB of the engine's upload copies of its textures, which sit in video
  memory on AMD cards with Smart Access Memory (the engine's frame-by-frame reuse of those pages, also without the mod).
  With the key on, upload pages made while a loading screen is up live in system memory and are given back first after
  it. Kvatch fast travels in our test: peak 0.24-1.66 GB lower, loads not longer, no new drops after it. Where upload
  memory already is system memory (no Smart Access Memory / Resizable BAR) nothing changes. Same data copied, same
  picture. `LoadStagingRam=0` switches it off (live).
- **New optional tweak, off by default: `FoliageDetailTrim` (may change the look).** For foliage-heavy places such as
  Aleswell where the graphics card sets the frame time, 1 makes the game's Nanite geometry in the main view about 2.1
  times coarser (`r.Nanite.ViewMeshLODBias.Min 0.5`: the simplification error may reach about 2.8 screen pixels instead
  of about 1.35 at FSR Performance; the shadows' own limit is not touched). Measured at 4K, FSR Performance, hardware
  ray tracing mode 3 on an RX 9070 XT: about 1.4 to 1.7 ms less graphics-card time in dense foliage (preliminary: two
  measurements in one session). Distant and fine geometry (leaves, branches, rock edges) is slightly simpler; settled
  stills stayed within the difference between two identical frames and no popping was seen in motion. A setting of 2
  or higher acts as 1 (logged): a level 2 of our test builds also set `r.Nanite.MinPixelsPerEdgeHW 128`, which left
  black holes on some large stone walls (our bug, never in a release), so it was dropped. Takes a restart to switch on,
  then live.

- **New, off by default: `WaterLineGate`.** Every character, creature and horse looks below its
  feet for water with a collision test every frame, also far from any water. With 1 the test is skipped when none of
  the world's water volumes is anywhere near that spot: the answer is the same "no water" the test would give. Near
  water the game's own test runs. Same results as the game; saves a little main-thread time in crowds (measured: about 0.07-0.08 ms of a frame at a
  crowd and 0.01-0.05 ms in Cheydinhal, which is why it stays off). 2 = check only (every test runs and is compared). Needs `NpcCreationPacing`. Takes a restart
  to switch on, then live.

- **New, on by default: `CreateAheadMenuKeep` (shorter frame when a conversation or menu
  closes).** This was a cost of our own key CreateAhead, not of the game: it threw away the characters it had built
  ahead the moment a conversation or an in-game menu opened (10 to 24 of them in our play logs, 1-4 ms in that frame).
  Their physics bodies could not be removed while the world is paused, so all the removals landed in the first physics
  step after the close: 3.4-4.6 ms more on that frame in our tests with 12-17 such characters (the Steam overlay's
  interval at a conversation close reached 28 ms in the bench). With the key on they are kept through the conversation
  or menu and thrown away after it, one per frame and not in the first frames after the close (if no frame has room
  for 20 seconds after the close, they may also go in frames that keep within 25 ms; this needs a frame cap, without
  one they stay until the next loading screen, fast travel or save); in our first tests (two closes) that step's extra
  work fell from 3.4-4.6 ms to 0.3-0.8 ms. They are never handed to the game after a menu, so
  what the game makes is the same as before. A loading screen, a fast travel or a save still throws them away at once.
  `CreateAheadMenuKeep=0` switches it off (live).
- **New, on by default: `UnfreezeClothCarry` (shorter frame when a conversation or menu closes; cloth
  carries on).** After every conversation and in-game menu the game sets up the older kind of cloth again on every
  piece that has it (in Cheydinhal the guild and town banners), even pieces whose cloth was fine, which makes that cloth
  start again from a still pose (a game inefficiency, also without the mod: 13 banners and 3.4-4.1 ms at Cheydinhal's
  canal). With 1 a piece whose cloth
  was made while the world ran and has not changed or moved since carries on instead; pieces that appeared, changed,
  moved or turned, and everything after a loading screen, are set up as in the game. In our test at the canal (six
  closes each way) the set-up at the close took 0.6 ms instead of 4.0-5.2 ms. The cloth may move slightly differently
  for a moment after the close (it carries on instead of starting again from a still pose). `UnfreezeClothCarry=0`
  switches it off: the game's set-up runs as before. Live when `UnfreezeClothSkip` (on by default) or this key was on
  when the game started; otherwise a restart switches it.

- **Changed default: `PacingBaseGate` 28 (was 25).** The target in milliseconds a far character's build step may take a
  frame to (part of `NpcCreationPacing`). 28 is the value we have played with since 2026-11-30; in a comparison at two
  spots, 28 and 26 made no measurable difference. An `.ini` that still says `PacingBaseGate=25` keeps 25.

### Game bug fixes
- **PlayStation 4 controller over Bluetooth, on by default** (`PadBluetoothFix`; **game bug**,
  also without this mod). A DualShock 4 connected over Bluetooth did nothing in the game, while the same controller
  worked on a cable with PlayStation button prompts. The game reads PlayStation controllers through Sony's controller
  library inside the game, and that library turns a DualShock 4 away when it is connected over Bluetooth. With 1 the
  library is shown a Bluetooth DualShock 4 as a wired one, so it reads it through its usual wired path, with PlayStation
  prompts and without Steam Input; rumble and light-bar commands are sent in the Bluetooth form. Xbox and other
  controllers, wired controllers and the PlayStation 5 DualSense (which the library handles over Bluetooth itself) are
  left alone. Checked so far against the library's own code, a wired DualShock 4 v2 and a first play session with a DualShock 4 v2 on
  Bluetooth (menus and play work; rumble is not confirmed yet), so please report how it works for you. The wired-only
  set-up command the library sends at start is not passed on to a Bluetooth controller (it made the controller drop its
  connection). `PadBluetoothFix=0`: as before. Start-up only.
- **First-person arms keep up with the view after a swim, on by default**
  (`ArmsAfterSwimFix`; **game bug**: also happens without OblivionPerfFix; issue #37, reported with videos by
  KUPOinyourWINDOW, thank you). Once you had looked up while swimming, your arms and weapon in first person trailed behind
  every later upward look or sprint and jumped back into place when the view came down past level, for the rest of the
  session. The game slowly brings the arms back after a swim but never finishes doing so. With 1 the arms come back at the
  game's own speed to where they normally are for your view and stop there (if you look down first, they are already
  there and the return ends at once); after that they follow the view as they did before the swim. The arms in the
  water and play without a swim are unchanged. `[armswim]` in the log. `ArmsAfterSwimFix=0`: as before.
- **The likely cause of the compass shaking while you ride in third person removed, on by default**
  (`CompassMountedHeadingFix`; **game bug**: reported with a gamepad; the shake has not been reproduced on our
  side yet). The game builds the compass from two readings of the horse's direction taken at different moments of the
  frame, so the compass can move while the camera does not.
  With 1 the compass shows where the camera faces from one reading while you ride in third person; standing still it
  shows the same value as before, and on foot, in first person and indoors nothing changes. `[compass]` in the log.
  `CompassMountedHeadingFix=0`: as before.
- **The horse you ride holds its line with a gamepad, on by default** (`HorseTurnDeadBand`;
  **game bug**: the game turns the horse for every tiny change of the stick's direction, so it wobbles left and right while
  you ride straight, and the compass shakes with it). With a number of degrees (2 by default), the horse's turning gets that
  much play: while the stick points within it of the horse's heading the horse is not turned; further out it turns as
  before, in the same frame, and stops a little short of the stick's direction. Slow turns are followed that little bit
  behind. The horse may rest up to that many degrees from the stick's exact direction, and after a turn one way a small
  correction back is ignored until the stick has moved back by up to twice that many degrees. Only in gamepad mode:
  keyboard and mouse riding is unchanged. `[horseturn]` in the log. `HorseTurnDeadBand=0`: as before.
- **Crash fixed, on by default: the game could close after a script or the console moved you
  to another world while you were in the saddle** (`RiddenHorseRemovalFix`; **game bug**: also happens without
  OblivionPerfFix). The game's Unreal side still had you steering the horse, the move left the horse behind, and the horse
  took your controls with it: a few seconds later the game crashed. With 1 the game's own dismount is started just before
  the horse is left behind, so you arrive on foot with your controls, as after a normal dismount. The same is done when the
  game removes the horse under you while you ride (seen in our benchmark runs only, with our other settings on). Behind the
  first crash the game had a second one of its own, reached only once the first is gone: a later "no longer in combat"
  note for the horse left behind looked for your controls through a world that no longer existed; such a note now uses
  the world you are in. Nothing else changes (`[riddenhorse]` in the log). `RiddenHorseRemovalFix=0`: as before.
- **Crash fixed, on by default: the game could close after a ride** (`HorseFadeCrashGuard`;
  **game bug**: also happens without OblivionPerfFix; issue #38; pull request #62 by luisAzcuaga, thank you). When the
  camera came close enough to fade you and your horse, and you got off and were in first person before the horse had
  faded back in, the camera kept the horse's address to fade it in later. Once that horse was gone (a save loaded, a new
  game started), the next switch to third person on foot made the camera fade in memory the game had already freed, and
  the game crashed (`exe+0x65CEC86`). With 1 the camera forgets the horse when the horse is removed, as after a finished
  fade-in. A horse that still exists fades back in as in the game; nothing you see changes. `[horsefade]` in the log.
  `HorseFadeCrashGuard=0`: as before.
- **The Light spell shines again after a door, on by default** (`StarlightWorldChangeFix`;
  **game bug**: the game's own code; issue #58, reported by Hexaae, thank you). Starlight and other Light spells on
  you went dark after a door, a city gate or a fast travel to another world although the spell was still running, and
  casting it again did not bring the light back until the first cast had run out. The game makes the glow once, when the
  spell starts; the glow travels with you, but its light no longer shines in the new world. With 1 the glow is made
  again, the same as at the cast, when you arrive. Other characters lit by a Light effect (a summoned creature or a
  companion you cast a Light spell on, also a game bug) lost their glow in the same way when they followed you through a
  door; with 1 theirs is made again too, as soon as the game has them fully loaded in the new place. `[starlight]` in
  the log. `StarlightWorldChangeFix=0`: as before.
- **The Light spell stays lit after loading a save, on by default** (`StarlightLoadFix`;
  **game bug**: the game's own code; issue #58, reported by Hexaae, thank you). Starlight and other Light spells on you
  went dark a few seconds after you loaded a save made while the spell was running. At a load the game clears the glow
  and then still sends a "stop the glow" for the old spell; with nothing left to stop, that stop waited and switched off
  the next glow made, the loaded spell's own. With 1 such a stop is dropped when no glow is on its way, so the loaded
  spell keeps shining, and casting it again after the load lights you up as it should. The same left-over stop could
  also switch off another spell's look (Night-Eye cast after such a load stayed dark), and a spell's flash on a
  character (a fire shield's flames, for example) left one behind when it ended; those are dropped too.
  `[starlight-load]` in the log. `StarlightLoadFix=0`: as before.
- **Persuasion: the reaction line shown once, on by default** (`PersuasionSubtitleFix`;
  **game bug**: also happens without OblivionPerfFix; issue #57, reported by Hexaae, thank you). While the persuasion wheel
  was open, the person's reaction line was drawn twice, two copies on top of each other: the persuasion screen shows it
  under the person's name, and the subtitle used outside conversations showed it again, partly behind the name. The
  reaction also ignored the "Dialogue Subtitles" option. With 1 only the persuasion screen's line is shown, and none with
  Dialogue Subtitles off (the voice is unchanged; while the wheel is open other people's remarks are then not written
  either, as during the rest of a conversation); barter, training, repair and spell menus are unchanged. `[persub]` in
  the log. `PersuasionSubtitleFix=0`: as before.
- **Dialogue: the "Dialogue Subtitles" option works in the dialogue window, on by default**
  (`DialogueSubtitlesSettingFix`; **game bug**: also happens without OblivionPerfFix; found while fixing issue #57). The
  dialogue window wrote every line even with Dialogue Subtitles off. With 1 it follows the option as the original game
  did: off = the lines are spoken but not written (name, topics and answers stay); on = unchanged. `[dlgsub]` in the log.
  `DialogueSubtitlesSettingFix=0`: as before.
- **A very rare crash in the game's old engine, on by default** (`TaskMapReadGuard`; **game
  bug**: the race is in the game's own code and can also happen without OblivionPerfFix; we saw it once, in one of our own
  test runs, shortly after places were unloaded). The old engine keeps queued work, such as the files it still has to
  load, in lists that several threads change at once. When one thread took an entry off such a list at the very moment
  another thread was reading the same entry, the reader could pick up a leftover pointer from the entry and the game
  closed (seen on the loading thread, "BSTaskManagerThread"). With 1 every reader checks, right after reading an entry,
  whether it is being taken off the list, and if so does what the game already did a moment later in that case (it reads
  the list again, or treats the entry as gone); a thread that replaces an entry's work leaves such an entry alone.
  Nothing else changes; `[taskguard]` in the log counts how often it happened. `TaskMapReadGuard=0`: as before.
- **A spell flash's lightning or fire no longer sticks on you after loading a save, on by default**
  (`EffectShaderAfterLoadFix`; **game bug**: also happens without OblivionPerfFix). The blue lightning of the Mages
  Guild portals or the Frostcrag Spire travel pad, or the fire flash of an Oblivion gate's sigil stone, is kept by the
  game in every later save; loading such a save started the look again and nothing ended it. A flash that had already
  played out is no longer started again at a load, which also cures saves that already have it: they load without the
  look (the game's own unseen record of the flash stays in the save, as in play). New flashes still play and end as
  before. `[fxload]` in the log. `EffectShaderAfterLoadFix=0`: as before.
- **Oblivion gates and their map markers no longer show up before the main quest opens them, on by default**
  (`GateParentStateFix`; **game bug**: also happens without OblivionPerfFix). A gate is switched on by the quest through
  the top of a short chain (a hidden marker, the gate, its map marker); in play a gate or its marker could end up
  switched on while the top of its chain was still off, so the gate stood in the world and its marker was shown and
  discovered long before the quest allowed it (seen at three gates near Leyawiin and at the Anvil gate's marker), until
  the area was loaded again. Such a gate or marker is now switched off again at once, with the game's own switch-off,
  and its marker is not discovered meanwhile; the log names the code that switched it on (`[gateparent]`). Gates the
  quest has opened are not touched. A mod that opens gates on its own (not through the top of the chain) needs
  `GateParentStateFix=0`: as before.

### Fixes of our own bugs
- **Freeze fixed, on by default: black screen with music playing at the main menu, a door or a
  fast travel, with FSR frame generation on** (`FrameGenOffRaceFix`; **our bug**: our `FrameGenAsyncCompute`, on by
  default since 0.19.0, makes it happen; the same setting in your own `Engine.ini`, `r.FidelityFX.FI.AllowAsyncWorkloads=1`,
  does too; thanks to the players who reported it and sent their logs). The game switches frame generation off from one of
  its threads and on, every frame, from another; when an "on" came in while AMD's library was still switching it off, AMD
  switched it back on afterwards and the game's next "off" waited for ever inside AMD's library. With 1 these switches
  reach AMD one at a time and such an "on" is dropped: the "off" stays (at most the last generated frame before it is not
  made), and the game's next frame switches generation on again if it still wants it. In our tests with the game's own FSR
  3.1.0 DLL: 5 of 5 returns to the main menu froze without it, none with it; the players' freezes at doors and fast
  travels stopped at the same place in AMD's code. The crash and hang record now also names the render thread when the game waits for it (here:
  inside AMD's frame generation call). `[fgrace]` in the log. `FrameGenOffRaceFix=0`: as before.
- **Fix of our bug, on by default: several far characters' build steps could run in one slow
  frame** (`PacingGateDueHold`, part of `NpcCreationPacing`; **our bug**: an earlier version of OblivionPerfFix, since
  1.5.0's `PacingGateShownHoldMs`). The steps of far characters held faded out are meant to run one a frame before their
  fade-ins end; when frames got slower, for example at a cell crossing, the steps without a turn in that frame ran at
  once, several in one frame. With 1 they keep waiting for their turn or a frame with room while the character is still
  far and faded out, and still run before it shows and, as before, before its AI starts. Timing only. On our 4K flights
  over a crossing near Battlehorn Castle the frames of 28 ms or more went from 8.5 to 5.0 a ride
  (two rides each, preliminary).
  `PacingGateDueHold=0`: as before.
- **Crash fixed, on by default: the game could close right after an arrest's jail transfer**
  (`PairedRefLoadedGuard`; **our bug** since 1.3.0-beta: our `CreatePreload` made it happen, at a check the game's own
  code lacks; issue #65, reported by pablo-frk, who also narrowed it down to `CreatePreload`, thank you). When a place's
  object is unloaded, the game tells its old engine so; if the old engine had already let go of that object, the game's
  code wrote through an empty pointer. With 1 such a note is ignored and counted (`[pairedref]` in the log): the object
  keeps its mark, as after the game's own releases of a loaded object. Two more notes that can arrive at the same moment
  without the same check (a placed object "finished loading" and a door teleport) and a few more of the old engine's
  pairing actions (docking, knock-down states, special idles) are covered too (no crash reported there): for an object the
  old engine has let go of they do nothing, as the game's other notes and actions do. `PairedRefLoadedGuard=0`: as before.
- **Crash fixed: switching the view after putting on a ring could close the game with the optional
  `EquipRefreshKeepActor` on** (**our bug** in 1.7.0-beta; only with `EquipRefreshKeepActor=1`, which is off by default;
  found in the maintainers' tests, first with the Grand Ring of Light). When you put on a ring, the game itself removes
  one part of the ring's pieces (the mesh its re-dressing step sets the shadow on; 32 of the 33 ring models we tried,
  no amulet). The game never trips over this because it makes every piece anew at a view switch, but
  `EquipRefreshKeepActor` kept such a ring piece, and the next step then used the missing part (`exe+0x3043CA0`). A
  piece is now kept only while that part is there; otherwise it is made anew as in the game (counted in the `[onespawn]`
  line). Nothing else changes for pieces that are kept.
- **Crash records no longer list up to nine harmless "handled" access violations from every start** (**our bug** in
  1.7.0-beta; nothing the player could see, and nothing changes in play). Two of our own look-ups tried memory that
  was not there and caught the error themselves: the search for the game's name table at start-up (`MenuLoadKeep`,
  about eight times) and, at most once a session, the first check whether an object is a character
  (`NpcCreationPacing`). Both now check the memory first and give the same answers. A crash record's "first-chance
  fatal-type exceptions" count and a debugger attached to the game are quiet again.

### Benchmark kit
- **Benchmark setup works with UE4SS 4.0 (a fix to the benchmark kit, not to the fix itself).** UE4SS 4.0.0
  (2026-11-12) renamed its download files and moved the old numbered builds to another release, so
  `tools\Setup-Bench.ps1` could no longer find a UE4SS to download. It now takes the newest stable UE4SS release (4.0.0
  or newer; `-UE4SSExperimental` for the newest experimental build), checks it against the SHA-256 GitHub lists, checks
  the zip's folder layout and says what is missing if upstream changes it again. UE4SS 4.0.0 has the Lua memory fix the
  benchmark needs (UE4SS issue #1446). `-UE4SSZip <path>` did not work in earlier versions either (the script discarded
  the path it was given; **our bug**); it works now. Thanks to the player who reported the setup problem.
- **Benchmark: the spectator mode could crash the game in some fights** (**our bug** in the benchmark kit, a fix to
  the benchmark tool, not to the fix itself; normal play with OblivionPerfFix was never affected). So that no character
  walks up to the invisible camera, the benchmark tells the game's AI that nobody is its target where the player would
  be. A far character fighting the player in the game's simplified distant combat looks for its target and then starts
  the fight without checking that it found one, so in rare runs the game closed (`exe+0x65C83C0`; twice in our own
  runs, at Kvatch and Aleswell). The benchmark now ends such a distant fight the way the game itself does when it has
  no target (the character stops fighting), as it already did for characters a little closer. Nothing else changes:
  characters among themselves behave and cost as before. The run log counts these as "far low-detail fights against
  the player ended".

### Documentation
- **A short README.** The README is now a one-page overview (results, what you get, install, safety, links) with
  the promo video; everything it had before, unchanged, is in [docs/guide.md](docs/guide.md): all results, every
  install route (Game Pass, OBSE64, mod managers, Linux, Mac), AMD ML frame generation, crashes, compatibility and
  the FAQ.

## 1.7.0-beta
2026-11-28. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental).

**In short:** a crash and hang report for bug reports (on by default; it costs nothing while you play) and a one-click
`OblivionPerfFix-CollectReport.bat` that gathers what a report needs; GPU crash reports can say what graphics memory a
crash touched (off by default, for reports). New performance keys for the first seconds after a load, for crossings and for
menus are on by default, as are the fixes for the bugs below (each entry names the key that switches it off; a `.ini` from
an earlier version without these keys gets the same defaults). Five game or mod bugs are fixed (crashes while travelling, near a rider on a
horse and with an item script, a character left in a T-pose, the camera on horseback), and the benchmark has two
additions from contributors (pull requests #60 and #61).

- **New (on by default): a crash and hang report** (`CrashReport`, `HangReport`, `HangReportSeconds`). If the game
  crashes, `OblivionPerfFix-crash.txt` next to the log says where: the program part and offset, the thread and its call
  stack, whether any of this mod's code was on it (and which setting's), and what the game did in the last minute
  (doors and fast travel, cells, menus and loading screens). If the game's main thread does not finish a frame for 10 s
  (the picture freezes or goes black), the same file gets every thread's call stack and the graphics device's state, and
  the game goes on. Nothing is written in a session without a crash or hang, the report changes nothing in how the game
  handles a crash, and it costs nothing while the game runs. Each report starts with a short summary between two `----`
  lines (version, game build, Windows, CPU, RAM, graphics card and driver, upscaler versions, what happened and where):
  paste it into a bug report as it is. The GPU crash report's per-second lines now show the longest
  frame without HitchLedger too (they said 0.0 ms before: our bug, report only).

- **New (off by default): a graphics memory record for GPU crash reports** (`GpuMemoryRecord=1`). Some GPU crashes are a
  "page fault": the graphics card read or wrote memory at an address that no longer belonged to anything. With this
  setting on, the mod keeps a list of the graphics memory the game and its upscalers make and free, and the GPU crash
  report then says what was at that address (what kind of memory, its size and name, when it was made and when it was
  freed) and which upscaler, frame generation and overlay libraries were loaded, with their versions. It changes nothing
  in the game; it costs about 9 MB of memory and a little CPU time while graphics memory is made (mostly loading). Every
  GPU crash report now also names the graphics card and its driver version.

- Crash reports are easier to send: new `OblivionPerfFix-CollectReport.bat` (next to the DLL in every zip) gathers the mod's logs and crash report, the game's `Engine.ini` / `GameUserSettings.ini`, the newest crash folders, a few Windows event-log entries, your hardware / driver versions, a list of the files in the game's folder and the `.ini` / `.log` of OptiScaler, ReShade, Special K and UE4SS into one zip of at most 10 MB, and copies a short summary of the newest crash or hang record to the clipboard. Say what you were doing, then paste the summary into a Nexus bug report (Nexus takes no files) or a GitHub issue (new "Crash or hang" form, where the zip goes too); if we need the zip and you have no GitHub account, a share link from any file-sharing service (OneDrive, Google Drive, Dropbox, MEGA ...) does. It takes the game's crash folders of the same game session as the newest record, lists the file dates and the mod DLL's size and short hash, warns when started from a folder without the mod, and keeps only the newest zip in its folder. Apart from deleting its own older zips it only reads files, changes nothing, sends nothing; your Windows user name is blanked in the text files, and the game's crash dump is added only if you say yes (and fits).

- **Benchmark: `ride-track-gallop`, the riding track on a horse at a gallop** (the galloping challenge, save-free; pull
  request #61 by luisAzcuaga, thanks). After the teleport the player mounts a new black horse (`placeatme`, then the
  activate key, as a player does) and the walk presses the gallop toggle once: about 670 units/s on the straights (a
  recorded play session: 633-658), the 80 s track in about 83 s. A walk scene can now say `"mount"` and `"press"`
  (docs/benchmark.md, the challenge scenes); the mod has `press` and `pawn` verbs. On an i7-12700, profile `small`, 3
  fresh games: game thread 7.77 ms per frame galloping vs 7.34 running and 6.90 flying the same track; the ridden
  horse's movement component takes about 220 us per call (a character's: 30-50 us).

- **New (on by default, not yet measured): fewer townspeople made in one piece at a crossing when the frames before it
  had no time to spare** (`CreateAheadDueMs`). Riding up to Anvil's gate at 4K with the 60 cap, the frames before the
  crossing were all a little over the cap after the people and horses at the main gate arrived, so the actors the fix
  builds ahead were not built (it waited for a frame with time to spare), and the harbour people were made at the
  crossing at 7-11 ms each. With `CreateAheadDueMs=25` such a character may also be built in the seconds before the
  crossing on a frame that stays within 25 ms with it (at most four a second; not just before or after the world's
  cell grid moves, not right after a character was made, not before the game's memory clean-up; only with a frame
  cap). The actor built and its hand-over are the same as before; only which frame pays the ~3 ms changes. A game
  behaviour (also without the mod). On by default; `CreateAheadDueMs=0` switches it off.

- **New (on by default): slower play after a fast travel or a load, near the video memory limit** (`LoadPeakKeepsBack`,
  `RtSceneBufferGrowToPeak`; the slowdown is the game's engine and Windows, also without the mod, but OblivionPerfFix's own
  memory keeps added to it). At the end of a load the new area is in video memory together with the blocks its data
  came through for about a second; when that passes what Windows gives the game, Windows moves part of it to system RAM and brings it back over
  the next minute or two, and every new block of video memory waits for that (36-175 ms, several times on a ride after a
  fast travel in the maintainers' tests). `LoadPeakKeepsBack=1` makes the mod's memory keeps work as the game does while a
  loading screen is up near the limit (slow new blocks on the ride after a fast travel 20 against 7 in 4 + 4 test cycles,
  drops of 50 ms or more 11 against 3, loading screens not longer). `RtSceneBufferGrowToPeak=1` grows the ray-traced
  scene's list to the session's size behind the loading screen instead of in steps in the first minute of play. Same
  picture. On by default; `LoadPeakKeepsBack=0` and `RtSceneBufferGrowToPeak=0` switch them off.
- **New (off by default, not yet measured): a 150-180 ms drop about a second after crossing into a new area after a fast
  travel near the video memory limit** (`DfAtlasKeep`; the game's engine, also without the mod). The engine makes its store
  of object shapes for lighting (the distance-field brick atlas, 64-256 MB) smaller when an area unloads and larger again on
  the next stream-in; near the limit each new store makes the graphics thread wait for Windows. `DfAtlasKeep=1` keeps the
  store at its size (at most the largest this session already had, 256 MB at the game's settings) and lets it grow as
  before. The same entries are looked up the same way: same picture. Off by default (`DfAtlasKeep=1` switches it on).
- **New (on by default, preliminary): a sudden drop a few seconds before some cell crossings, for example on the road at
  Ra'sava Camp between Skingrad and Anvil** (`DfObjectBufferKeep`, `DfMappingReserve`, `DfAddSpread`; the game's engine, also
  without the mod). When a far cell's plants come in, the engine adds about 17 000 lighting shapes in one frame and in the same
  frame moves its 117 000-entry list to a bigger place and re-makes two video-memory buffers (28-43 ms frame intervals in our
  tests). `DfObjectBufferKeep=1` makes the buffers with room to spare from the start and keeps them at the session's largest size (+26 MB of video memory; same picture), `DfMappingReserve=1` makes room
  for the list behind the loading screen (same picture), `DfAddSpread=1` lets far shapes beyond `DfAddSpreadBudget` come in over
  the next 1-3 frames (equivalent: far lighting shapes up to 3 frames late). On by default; `DfObjectBufferKeep=0`, `DfMappingReserve=0` and `DfAddSpread=0` switch them off.
- **New (on by default, preliminary): the engine's own short-lived load memory goes back sooner behind a loading screen
  near the limit** (`LoadPeakDrain`; the one-page-a-frame rule is the game's engine, also without the mod). Up to 4 empty
  upload pages a frame instead of one, emptied ray-tracing memory blocks after 2 frames instead of 20, and no spare blocks
  made there; the 24 pages `UploadMemoryKeep` keeps stay. Only empty memory goes back sooner: same picture. In the
  maintainers' first test (3 fast-travel cycles per setting) the rides after the travel had fewer paging waits (2 against 7-10). On by default; `LoadPeakDrain=0` switches it off.
- **New (on by default, not yet measured): a drop a second after crossing into a new area on the road**
  (`UploadPagePreGrow`; the game's engine, also without the mod: it keeps 5 upload pages, `UploadMemoryKeep` 24). The new
  area's textures need 30-36 of the engine's 4 MB upload pages at once; each missing one is made while the engine holds a
  lock the other streaming threads and the graphics thread wait on (3-4 ms each, in series: 43-98 ms frames on the road to
  Fort Empire and three other spots in the maintainers' play). With it on, up to 40 pages are kept (64 MB more; back to 24
  near the video memory limit) and a missing page is made ahead on a background thread, outside the lock, by the engine's
  own code. Same picture. On by default; `UploadPagePreGrow=0` switches it off.
- **New (on by default, not yet measured): fewer of the engine's leftover load pages given back in the first seconds of play**
  (`UploadPageScreenRelease`; the engine's one-page-a-frame rule, also without the mod). After every loading screen the
  engine still holds 70-230 upload pages it no longer needs and gives them back one a frame in the first 1-4 seconds of play
  (4-7 ms of graphics-thread time each). With it on they go back several a frame behind the screen, once the load has
  stopped making pages (at most about 24 ms extra a frame, behind the screen only). Same pages, same rules, same picture. On by default; `UploadPageScreenRelease=0` switches it off.
- **New (on by default, not yet measured): closing a menu in the open world need not rebuild all water**
  (`WaterRebuildSkip`). Every time the inventory, pause menu, magic menu or map opened or closed, the game (in its Unreal
  Engine 5.3 water code) told every loaded water zone to build its water surface again, although nothing had changed:
  about 9 ms of the frame the menu closes, in the maintainers' test with 8 zones loaded outside a city. The game also
  switches the water surface off while the menu is open; the kept surface is used when the renderer still holds it. The surface is now kept when the things the
  fix checks (the water bodies, their positions, sizes, visibility and materials) are what its last build used, the idea
  of Epic's own fix in Unreal Engine 5.5; any other rebuild request still rebuilds it. Equivalent to the game's result.
  A game behaviour (also without the mod). On by default; `WaterRebuildSkip=0` switches it off.

- **New (on by default): menu layout files are read once** (`MenuFileCache`). Each time a conversation, the pause
  menu, the journal or another menu from the original game opened, the old engine read its layout file from disk again,
  with every file it includes, and cleaned it up before building the menu: part of the short stall when a conversation
  or menu opens. Each file is now read once and the cleaned-up text kept (a few hundred KB); menus are built from the
  same bytes exactly as before and still open fresh each time. A menu file edited while the game runs is seen after a
  restart. Not measured in play yet. On by default; `MenuFileCache=0` switches it off.
- **`StuckEffectLookFix` made more careful around loading** (one report of a crash opening doors in an Oblivion gate
  with 1.6.0-beta on the Game Pass version; not reproduced, and no fault found in this fix, which is the newest one
  active in that log). The fix now leaves alone a weapon or character whose actor, area or world is being unloaded,
  changes only the stored setting of one that is not in the world at that moment (no calls into the engine for it),
  and puts a look back only while its material is still the one it saw. Nothing changes in play. Its log lines now also
  show later events (one every 5 seconds after the first 20).
- **New (on by default): a cancelled character load no longer waits for the character's face** (`HeadCancelNoWait`).
  When the game cancels a character's model load while the old engine is building the character's face on a loader
  thread, it waited for that face to be finished only to throw it away: a 64-68 ms frame (seen twice at Robber's Glen,
  a traveller at the edge of the loaded area as you ride past). The face is now finished in the background and put away
  a moment later by the same thread (not for the player's own face); the same characters load and cancel as before,
  nothing on screen changes. On by default; `HeadCancelNoWait=0` switches it off.
- **New (on by default): video memory the game has just made is no longer sent out of video memory at once** (`ResidencyFreshNew`; the
  behaviour is the game's engine's, also without OblivionPerfFix). Above 70 % of its video-memory budget the engine sends
  memory it has not used for a while to system RAM and brings it back at its next use; memory it had just made counted as
  never used, so it went out at once and the GPU waited for it to come back at its first use: 80-96 ms frames on the road
  up to the Kvatch Oblivion gate in our play, each one next to a new 64 MB block (and every spare block of
  `GpuPoolSpareAhead` went this way). Now a block counts as used when it is made, as if a frame had used it; the rest of
  the engine's rules for staying inside the budget are unchanged (right at the limit the engine's own order applies), and so
  is the picture. Not measured in play yet.
  On by default; `ResidencyFreshNew=0` switches it off.
- **New (on by default): a spare video-memory block is made ahead for the next new one** (`GpuPoolSpareAhead`; the stall is the game's
  engine's, also without OblivionPerfFix). When a new area needs another 64 MB texture block (or 32 MB buffer block), the
  engine made it while every thread that wanted that memory waited: 35-43 ms in one play at Kvatch and Shetcombe Farm,
  three red drops. Now one spare block per list that grew is made ahead on a thread of ours and usually handed over at once, the
  design Epic added to its newest engine for buffers, here also for textures. Same block, same picture; the spares count
  inside `GpuPoolKeepMB`. Not measured in play yet. On by default; `GpuPoolSpareAhead=0` switches it off.
- **New (on by default): files of objects asked for again when the row of cells is switched on** (`CellObjectPreloadRelook`;
  needs `CellObjectPreload`). The in-frame load is the game's own; this widens `CellObjectPreload`'s cover. The files
  `CellObjectPreload` loads ahead of time are used by nothing until the cell is switched on, so the game's memory clean-up
  can free them again in between (a forced clean-up in a test ride did, 4 of 4); the object is then made with its files
  read from disk inside that frame (seen once in play: a book at Dasek Moor, a 0.24 s frame).
  With this on, the objects of the cells looked at ahead are looked up again when the grid shifts, and a file that has gone
  is asked for again, from a few frames to a few tenths of a second before the object is made, behind the game's own
  loads. Nothing is made earlier or later. The gain is not yet shown in the game: our test rides did not reproduce the
  in-frame load with or without it. On by default; `CellObjectPreloadRelook=0` switches it off.
- **New (on by default): no 0.2 s freeze when you pick a save on the main menu** (`SaveBytesBulkRead`; an improvement, not a bug fix).
  Clicking a save on the Load Game page, and confirming it, froze the game for about 0.2 s (201 ms and 176 ms in our play log, 175 ms in
  our test) because the game read the save's data one byte at a time. With the key on (1) each block of the file is read in one piece:
  reading the save took 12 to 22 ms at the click in our test. The same bytes are read; short or damaged files are read the game's way. On by default; `SaveBytesBulkRead=0` switches it off.

- **New (on by default): a conversation, the Credits or a menu opened after the game's memory clean-up no longer waits for loads**
  (`MenuLoadKeep`, `MenuLoadKeepMB`; an improvement, not a bug fix). The game loaded the conversation screen, item classes, icons and the
  menus' 29 small input-mapping files (not the ones you can rebind keys in) from
  disk again at each such open (5 to 25 ms in our logs) because its clean-up, about once a minute, had dropped them. With the key on
  (1) what a menu or conversation loads stays in memory (at most `MenuLoadKeepMB`, 64 by default): in our play it kept 81 such objects (about 11 MB), which are then not loaded again at the next open. On by default; `MenuLoadKeep=0` switches it off.
- **New (on by default): putting on a robe yourself no longer builds its cloth several times in full**
  (`ClothRegisterLiteRefresh`). When a piece is put on by itself (by you in the inventory, or when a scene is set up),
  the game takes it off and makes it anew, and a robe's cloth was then built several times (5 to 8 in our test), all
  but the last thrown away. `ClothRegisterLite`'s treatment now covers this too: in the maintainers' test a robe put on took 9.5 ms instead of
  20.2 ms in its frame. The cloth that stays is exactly the game's. On by default; `ClothRegisterLiteRefresh=0` switches it off.
- **New (on by default): starting and ending a conversation in third person, and switching the view, stutter less**
  (`EquipRefreshOneSpawn`; an improvement, not a bug fix: the game's own inefficiency). At each first/third-person switch
  the game made every piece you wear anew twice, throwing the first one away at once. The first make is now left out when
  the piece is the same kind: in the maintainers' test a switch took 8.4 instead of 13.6 ms when a conversation started
  and 10.7 instead of 16.0 ms when it ended. The piece is still made new by the game, so it looks and moves the same. On by default; `EquipRefreshOneSpawn=0` switches it off.
- **New (off by default, optional tweak): your clothing is kept at a first/third-person switch**
  (`EquipRefreshKeepActor`). At a conversation's start and end in third person, and when you switch the view, the game
  made every piece you wear anew even though it is the same piece. With the switch on the piece you wear is kept and only
  set up for the new view, which took a further 0.5 to 1 ms off each switch in our test. A piece whose cloth the game does not set up again
  may keep swinging instead of starting from a still pose, which is why it is optional.
- **New (on by default): the frame after a conversation, a menu or a loading screen is shorter** (`UnfreezeClothSkip`;
  an improvement, not a bug fix: the game's own inefficiency). When the world un-pauses, the game goes through every
  object of every loaded place (3 to 4 ms in Cheydinhal's street, 6 to 7 ms at its canal in the maintainers' test) to
  set up the few pieces with an older kind of cloth again. The game's own set-ups now note those pieces, and the pass sets
  up just those: 1.3-2.5 instead of 3.4-5.5 ms in the street, 4.8-5.4 instead of 6.3-8.3 ms at the canal. Nothing you see or play changes. On by default; `UnfreezeClothSkip=0` switches it off.
- **New (on by default): the first conversation and the first persuasion of a session no longer load while you wait**
  (`MenuLoadPreload`, with `MenuLoadKeep`). Their screens and the menus' input files are loaded behind the first loading
  screen instead: in the maintainers' test the first conversation's opening frames took 23.8 instead of 37.1 ms and the
  first persuasion's 27.2 instead of 32.6 ms, with no load of 2 ms or more left at any opening. The same files, only
  loaded earlier; they then stay loaded for the session. On by default; `MenuLoadPreload=0` switches it off.
- **New (off by default): a kept robe's cloth set up faster at a view switch** (`EquipRefreshKeepCloth`, goes with
  `EquipRefreshKeepActor`). 1 builds the robe's repeated cloth set-ups the way `ClothRegisterLite` does (the same result as
  the game's; it needs `ClothRegisterLite=3` and `ClothRegisterLiteRefresh=1`); 2 (optional tweak) leaves them out, so
  the kept robe's cloth keeps swinging instead of starting again, but only while the robe, its collision shapes and its
  cloth settings are the same as when its cloth was built. In the maintainers' test 1 made one of the robe's two repeated set-ups per switch the fast way, and 2
  left the robe's own set-up out with no visible difference in frame grabs; the time this key saves on its own has not
  been measured yet.

- **New (on by default): menus open a few milliseconds faster** (`StringTableMemo`). Every menu text that comes from the
  game's text tables made the engine look up its table in the game's file index, twice per text, on every open (in the
  maintainers' samples of play up to about 7 ms of an inventory open, 9 of the pause menu, 20 of the map, 5-10 of a
  Settings tab). The answer is now remembered per table; the texts are made exactly as before. On by default; `StringTableMemo=0` switches it off.
- **New (on by default): a shorter hitch when you click a save on the Load page** (`SlotClickPayloadCopy`; the game's own
  cost, also without OblivionPerfFix). Clicking a save made the game copy the save's bytes eight times in one frame
  before the "Are you sure?" box appears: 9-13 ms with 4-6 MB saves on our test PC.
  Three of those copies were made from lists thrown away right after, and five only fed a step that does nothing with
  them; they are now skipped (that work is now 1-2 ms), and the step that keeps the save's bytes gets exactly the same
  bytes. On by default; `SlotClickPayloadCopy=0` switches it off.

- **New (on by default): when a frame is already long, the next piece of the cell being streamed in waits one frame**
  (`StreamInHeavySkipMs`, part of `StreamInBudget`). Riding past a cave or a fort, a frame made long by a physics step
  or a crowd could also get the next slice of a newly streamed-in cell on top. With the key set (17 is the default), that
  slice moves to the next frame. Equivalent to the game's own result, not identical: the cell is paused for one frame and
  finished a few frames later (at most 8 pauses per cell, a few frames more with `StreamInBudget=2`); never before a cell
  has started, never two frames in a row, never behind a loading screen, and a wait for streaming is not held up. On our
  test ride past Memorial Cave (4 rides each way) the burst's frames of 20 ms or more fell from 73 to 21 and its slowest
  frame was about 2 ms shorter. On by default; `StreamInHeavySkipMs=0` switches it off.

- **Fixed: the log's count of loaded saves was always 0** (our bug in 1.6.0-beta; a log line only, the game is not affected).
  `StreamBehindLoadingScreen`'s statistics line (`[streamload] ... N save loads`) recognises a loaded save by the save system's
  read of it, and that was only watched when `UnfreezeBehindLoadingScreen` was on at start-up, which it is not by default. The
  read is now always noted (it only records the time). Fast travels are still counted only with that key on, and the line
  now says so.

- **Fixed: the game could freeze on the first loading screen after Load** (our bug in 1.6.0-beta; with AMD frame generation
  on). The screen stayed black while the music played on. `CmdMemPregrow`'s work behind the first loading screen fell on
  the moment the game turns frame generation off there, where a race in AMD's frame generation can go wrong: AMD's count
  of the frames shown stayed one short and the game waited for it for ever. The race is AMD's, but our work there made it
  likely: in every launch that froze, that work was running at that moment. It now starts only once frame generation is
  off and pauses its driver work whenever it is on. Without frame generation nothing changes.

- **Crash fixed: "access violation reading address 0" while travelling** (`PrePlacedRecordGuard`; one report on
  1.6.0-beta; game bug: the missing check is the game's own, so it can also happen without OblivionPerfFix; 1.6.0-beta's
  character pacing made its window a few frames wider). When the game switches on a cell, it looks up each placed
  object's Unreal object in a list kept per cell. An object missing from that list crashed the game. That can happen when
  two objects in one cell share an id (the game's own files have about 30 such pairs) and one is switched off just
  before the other is switched on. The missing entry is now made again by the game's own code, as when the object was
  paired, and the object appears as usual. Only an object whose pairing the game has already cancelled is left out until
  its cell is switched on again. Nothing changes while the entry is there. We never saw the real case in our own runs
  (about 4,800 hand-overs), so we tested the fix by removing entries on purpose: 81 times the entry was made again, with
  no crash and no visible difference, at about 0.5 ms each time it acts.
  On by default; `PrePlacedRecordGuard=0` goes back to the game's behaviour.

- **Crash fixed: the game could close while riding past a rider on a horse** (`RiderBindGuard`; game bug: also
  happens without OblivionPerfFix). A horse's animations also move its rider's bones, through the rider's own
  animation data. When the rider is unloaded and loaded again (riders travelling along a road are, as the cell behind
  the player is unloaded), the horse kept the old links and wrote into memory the game had already freed; once Windows
  took that memory back, the game crashed (seen once, near Bruma). Those links are now cleared at the moment the
  rider's animation data goes; the game links the horse to the rider again the next time it binds the horse's
  animations (at the latest when the rider gets back on it), as it always does. Nothing you see changes. On by default; `RiderBindGuard=0` goes back to the game's behaviour.

- **Fixed: a character getting up from a chair could be left in a T-pose** (`FurnitureStandUpFix`; whose bug is not
  settled yet). Seen in two sessions at Five Riders Stables in Leyawiin after a fast travel: the stable owner stood with
  her arms out and could not be talked to. Her state machine had missed the moment she sat, and only its seated state
  leads to the stand-up that gives back walking and ends the old engine's "getting up". In exactly that state the game
  is now told she is still seated once more, so its own seated state and stand-up run as they do when nothing is missed.
  On by default; `FurnitureStandUpFix=0` goes back to the game's behaviour.
- **Fixed: after loading a save, the camera on horseback could stay far too close to the horse**
  (`WeaponCameraStateFix`; game bug: also happens without OblivionPerfFix). Reloading or getting off and on again did not
  help; seen once, after a bow fight.
  The camera keeps a "weapon out" state of its own and leaves it only when it sees you put the weapon away. A save loads
  you with the weapon already away, so a camera that was in that state at the load stayed in it: on foot that view looks
  like the normal one, on a horse it is the on-foot distance. Now, when the camera has stayed in that state for a second
  while your weapon is away, its state machine is restarted from its first state, and the game's own rules then pick
  the horse view (in our test within a tenth of a second).
  On by default; `WeaponCameraStateFix=0` goes back to the game's behaviour.

- **Crash fixed: the game could crash when an item's script swapped one item for another in an inventory**
  (`InventoryScriptWalkFix`; crash data shared by Necroseed in issue #53; game bug: also happens without OblivionPerfFix). Every frame the game
  runs the scripts of the scripted items an inventory holds, going down the inventory's list. While a script runs, the
  game keeps its place in the list, and afterwards only checks whether the number of items changed. A script that adds
  one item and removes another keeps that number, and the removal can free the very part of the list the game is
  standing on; the game then read freed memory and could crash. Now, after each item script, the game checks whether the
  next step it is about to take would go through a part of the list the script took away; only then does it take its
  own "list changed" path (back to the start of the list, as it already does whenever the number of items changes).
  Nothing changes otherwise. We made this happen on purpose in a test (a deliberate change in the middle of an item
  script): without the fix the game crashed with the same error as in issue #53, with it the game kept running. What
  triggered the crash in issue #53's fight is not known; this is the one way to that crash we have found.
  On by default; `InventoryScriptWalkFix=0` goes back to the game's behaviour.

- **Benchmark: `-Scenes` runs the scenes in the order you list them** (our bug in the benchmark, not in the fix or the
  game; pull request #60 by luisAzcuaga, thanks). Until now every selection ran in the scenario's order, without a word, so
  `-Scenes ic-waterfront-pass,brindle-control-hold,brindle-corral-hold` (challenge #32's "via the control spot")
  measured the corral before the control spot. A pattern such as `canal-*` keeps the scenario's order within it. A run
  without `-Scenes` is unchanged.

- **Benchmark: `-LiveFixIni`** (pull request #60 by luisAzcuaga, thanks) switches a fix key in a kept game for an A-B-B-A:
  with `-Session reuse` the run writes its `-FixIni` keys into the installed `OblivionPerfFix.ini`, reads them back and
  waits 2.5 s (the fix re-reads its ini every second). Until now a reused game only got a warning that `-FixIni` was not
  applied, and the key had to be written by hand. The run's warnings name the keys written; a key the fix reads only at
  start-up still needs a new game. `-Close` puts the ini back as it was before the first live write.

## 1.6.0-beta
2026-11-21. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Numbers marked "ours" are from our
test PC (Ryzen 7 5800X, RX 9070 XT: one PC with an AMD graphics card; nothing here was tested on an NVIDIA card).

**In short:** fewer sudden drops on the roads and where characters arrive. Characters are half built before they arrive
and the loose objects of the cells ahead have their files loaded first; a long route search and the path-search task no
longer hold up a frame; a frame of 20-30 ms takes one physics step instead of two (Epic's own settings; not bit for bit);
the memory clean-up that runs about once a minute waits for a calm frame and is prepared ahead; the black screen at
start-up and every loading screen are shorter. Three game bugs are fixed: NPC torches heard at full volume from anywhere and other characters'
arrow hits heard at the shooter's bow (issue #52), and a spell's colour left on your weapons (issue #48). The OBSE64
package now gets almost every fix, and the HDR section's Black Floor slider goes down to -8. Everything is on by default
except where a line says otherwise; every key has its own switch (`<Key>=0` goes back to 1.5.0's behaviour).

**What was tested.** On our test PC only: the exported source builds and passes its self-test against the game's exe;
hidden smoke runs with the shipped ini and with 1.5.0's ini; our crash repro (8 far teleports, each followed by mounting a
horse; `bench/scenarios/east-crash.json`) 8 of 8 clean with the public build; the keys were played on lab builds during
the week before the release (our own play, no crash seen); and the release candidate's code with these defaults (a lab
build of the same source with diagnostics added; with ours, the HDR options and the diagnostics, which ship off, were on) was played by us
on 2026-11-21, about 12 minutes: no crash and no stutter we noticed. The OBSE64 route was started once with OBSE64 0.2.2,
hidden: every fix in place before the game's main code, the world reached, no crash. Not tested: NVIDIA or Intel cards,
the Game Pass build, Linux/Proton.

- **Performance, new:** a water zone that the game asks to redraw several times during one cell
  crossing is redrawn once, after the crossing (`WaterInfoAfterCrossing`, game behaviour: Unreal Engine's Water plugin
  redraws a zone's water picture on the render thread for every cell removed or added near it). With a time in milliseconds (500 by default), a redraw asked for while cells are still being added or removed waits until none
  has been for 150 ms, or until that time has passed, and then goes one zone per frame as with `WaterInfoSpread`. The
  picture is drawn with the water and ground of that moment; only the in-between pictures are left out, so water next to
  newly loaded ground can show its shore up to that time later. Nothing waits while a loading screen is up, every redraw
  still waiting goes during the first second after it, and water that follows the camera never waits. Our look check (a pinned camera, eight sequences, 500 against 0) found no difference above noise; doors and fast
  travel were not part of it. `WaterInfoAfterCrossing=0`:
  as before.
- **Performance, new:** no frame waits for one long route search after the navigation data changes
  (`RepathDefer`, game behaviour, equivalent). When cells stream in or out, the routes of the characters around are
  searched again in one frame; most take a few hundredths of a millisecond, but a far character's route across a large
  area can take 10-15 ms on its own (in our Imperial City flights it made the same 22-37 ms frame at the Talos bridge
  every time). With 1 these searches run on `RepathParallel`'s helper threads; what is not done after half a
  millisecond finishes in the background while the character keeps following its old route, as it already does in the
  game while a route waits for its search, and is used in the next frame or a few frames later if the character and its
  goal are still within half a metre of where the search started; otherwise the game searches again as before. A search
  that reaches a navigation link the game must decide on (for example a door) stops in the background; when every search
  of the frame has ended within the half millisecond and one of them stopped at such a link, the frame runs as with
  `RepathDefer=0` (`RepathParallel` searches them side by side). Needs `RepathParallel`. `RepathDefer=0`: as before.
- **OBSE64 route: almost every fix now works there too** (our limitation since the OBSE package exists): OBSE64 calls the plugin before the game's engine starts its threads, and the DLL now checks that at start-up (`[stage]` line) and then puts the start-up-only fixes in place as the `version.dll` install does. Only when the plugin is loaded later than that (or AMD's frame-generation library was already loaded by another program) do those fixes stay off, and the log says so. Also on that route: functions another mod (e.g. UE4SS) has already hooked are now still found (`[hook]` line naming the other mod; this was "FName's TCHAR constructor: 0 matches", which left `HdrMenuRows`, `StuckEffectLookFix`, `PhysicsSubstepCap` and the map pop-up fix off). On both routes the DLL no longer writes a patch where another mod's hook already sits in the game's code (its jump at or just before that place) or in one of the game's function tables: that fix stays off, with a `[hook]` line.
- **Game bug fixed: other characters' arrow hits heard at the shooter's bow**
  (`ArrowHitSoundFix`; **game bug**, issue #52, also without the mod): when an NPC's arrow hits someone, the game plays
  the hit sound at the shooter's bow (once or twice), often besides once where the arrow hits, so a hunter near you can
  make a hit on a deer 100 m away sound right beside you at full volume. With `ArrowHitSoundFix=1` such a hit is heard
  once, where the arrow hits, like a sword's hit, with the sound the game gives that hit; if it cannot be played there, the bow's plays as
  before, so no hit goes silent. Your own arrows are unchanged. `ArrowHitSoundFix=0`: as before.
- **Game bug fixed: NPC torches heard at full volume from anywhere**
  (`WorldSoundPositionFix`; **game bug**, issue #52, also without the mod): the game's sound data plays an NPC lighting a
  torch in both ears at full volume however far away the NPC is (often 100 m or more ahead, before you see anyone), and
  deer, daedra-spider and ogre footsteps and eleven dungeon traps always sound centred. With 1 these 15 sound entries get
  3D sound as the game's other world sounds have: the torch is heard from where it is and fades out within 20 m (the fade
  the game's data sets up for it), the footsteps and traps come from their side with their own fade. Each entry is changed
  only if it is exactly as the game ships it; no files change. `WorldSoundPositionFix=0`: as before.
- **Game bug fixed: a spell's colour stuck on your weapons** (`StuckEffectLookFix`;
  **game bug**, issue #48): after an effect with a look (fire, frost, shock, a drain, an enchanted weapon's hit) ended,
  your sword, bow, staff or quiver and arrows kept its colour until you equipped them again, because the game's clean-up
  skipped weapons; a rider who got off a horse during the horse's effect kept the horse's colour. With 1 the leftover
  colour is taken off once the effect has ended (a look under it that is still on and still belongs to the item, such
  as the item's own, stays). Nothing changes while an
  effect is on. `StuckEffectLookFix=0`: as before.
- **Performance, new:** the path-search task no longer waits behind ray-tracing builds
  (`NavQueryPriority`, game behaviour; equivalent). Every frame the game hands its characters' queued path searches to one
  task and later waits for it; the engine runs that task on background threads only, and while the world is busy those
  are all inside ray-tracing pipeline builds of 20-200 ms, so the 1-10 ms search waited in line and the game with it
  (frames of 116 and 161 ms in 2 of 2 of our test flights along the public `showcase` route over the Imperial City
  waterfront). With 1 the DLL sets
  Epic's own setting `TaskGraph.TaskPriorities.NavTriggerAsyncQueries` to `nnn` (normal priority), so an idle normal
  thread takes the task at once (the same line in your Engine.ini does the same and wins over this key). Only the thread
  that runs the task changes: same searches, same order, the game still waits for them at the same place (the task now
  usually gets through more searches before the game asks it to stop, so results arrive the same frame or earlier). The
  setting is Epic's own (credit: Epic Games, Unreal Engine 5.3). In the same flights with the key on those frames were
  gone. Live once its hook is in place (it shares the one `StreamRegisterGranularity` / `StreamInBudget` install at
  start-up, on by default).
  `NavQueryPriority=0`: as before.
- **Performance, new:** one physics step for frames of up to 30 ms (`PhysicsSubstepCap`, game
  behaviour; not bit for bit). The game moves loose objects, corpses and ragdolls in physics steps of at most 20 ms, so
  a frame over 20 ms gets a second step and the game waits for both (about 2 ms more); with riders, creatures or a fight
  around, that makes slow frames come in runs. With 1 the DLL sets the engine's physics settings `MaxSubstepDeltaTime`
  to 0.03 and `MaxSubsteps` to 4 (the same as those two lines under `[/Script/Engine.PhysicsSettings]` in Engine.ini;
  a line of your own there wins): one step up to 30 ms, two up to 60 ms, the longest stretch a frame simulates stays
  120 ms as in the game. Frames of up to 20 ms (nearly all at a 60 fps cap) do not change; in a frame of 20-30 ms a
  falling object or ragdoll moves in one step instead of two half steps (the same motion in a coarser step; characters
  and horses walk and ride with their own movement code). The settings and their rule are Epic's (credit: Epic Games,
  Unreal Engine 5.3). In our first 4K test rides along the east road (two rides each, measured with steps of up to
  33 ms) frames over 28 ms went from 25 and 29 to 11 and 14; on our Imperial City flight we could measure no
  difference. Live once its hook is in place (it shares the one `StreamRegisterGranularity` / `StreamInBudget` install
  at start-up, on by default). `PhysicsSubstepCap=0`: as before.
- **Performance, new:** loose objects in the cells ahead have their files loaded before you get there
  (`CellObjectPreload`, game behaviour). When a cell is switched on, the game makes the books, food, quills, alchemy sets
  and other things placed in it, and an object whose files were not loaded yet made the game stop and read them from
  disk in that frame (1-5 ms each). With 1, when `RowPreload` has loaded the next row of cells a few seconds ahead, the
  files of the objects (and characters) placed there are asked for in the background, with the game's own loader; the
  objects are then made when and as the game makes them and find their files loaded. In our 4K test rides the objects'
  loads from disk inside a frame went from 5-7 per ride to none (one left at the ride's start, before any cell was loaded
  ahead), and at the bend before Aleswell the cell's 13 objects took 6 ms instead of 14-20 ms and the longest frame there
  went from 26.6 ms to 16.7 ms. Nothing is made earlier or later and nothing is kept: files of cells you turn away from
  are freed by the game's next memory clean-up. Needs `NpcCreationPacing`, `RowPreload` and `CreatePreload`.
  `CellObjectPreload=0`: as before.
- **Performance, new:** empty blocks of video memory for textures and buffers are kept for the next
  streaming burst instead of being destroyed 20 frames (a third of a second at 60 fps) after they went empty and made again (`GpuPoolKeepMB`,
  game behaviour: the engine's fixed 20-frame rule). Making a block waits for Windows with a lock held that the render
  thread needs (1-9 ms in a frame; once 17 ms at an Imperial City bridge in our flights). Up to the number of MB set (384
  by default; any value from 1 to 4096 works), the most recently used first; above it, when Windows runs short of memory, or when the game's video memory
  plus that number would pass what Windows gives the game, blocks are given back one per frame. Same picture: only where a texture sits in video memory differs. In our first test rides it cut the number of
  blocks made by about half and the time the render thread spent waiting for them by about half, for about 60 MB more
  video memory in use; we could not yet measure a change in sudden drops, so treat it as a trial. `GpuPoolKeepMB=0`: as before.
- **Performance, new:** the black screen at start-up, before the first logo, is shorter again: the game's
  old engine sorts its list of dialogue topics by name with a bubble sort (millions of name comparisons) while it loads
  its plugins (`TopicSort`, game behaviour); with 1 it uses a merge sort with the game's own name comparison: exactly the
  same order; the sort went from about 0.4 s to 1-2 ms, the stop from 1.2-1.3 s to 0.9 s in our 4K start-ups. When you learn a new topic the same sort runs (a list of 1-28 items: no slower). Needs a restart to switch on. `TopicSort=0`: as before.
- **Performance, new:** the game's plugin files (Oblivion.esm and the others in Data\Plugins.txt, about
  340 MB) are read once into Windows' file cache by a low-priority helper right after the game starts, 7-9 s before
  the old engine loads them on the black start-up screen (`PluginPrefetch`, game behaviour). In three of our slow
  start-ups those reads took about 2 s longer; we think the files were no longer cached then, but could not force that
  case, so this is a hypothesis and not yet a measured gain. Reads only; tested on an NVMe disk only (on a hard disk, if
  start-ups get slower, set it to 0). `PluginPrefetch=0`: as before.
- **Performance, new:** characters are half built before they arrive (`CreateAhead`, game behaviour).
  The game makes a character in one piece on the game thread (6-7 ms for a person) when its cell is switched on, so a
  crowd arrives as a run of long frames. With 1 the first half of that work (Unreal's SpawnActor) is done a few seconds
  earlier, one character per frame and only in frames with time to spare in the frame-rate cap; the game's own create
  then takes the waiting actor and does the rest as before. In our tests such a create took about half the time
  (2.9-3.4 ms instead of 6.1-6.9 ms), and at a crowd the frames that hold a create were 20 ms or longer about a quarter
  of the time instead of about half; the longest frames there (28 ms and more) did not change. A frame that builds an
  actor ahead averaged 16.7-16.8 ms and reached 18.5-21.75 ms at most. The characters ended at the same place, rotation,
  scale and age. An actor is taken only when the game asks for exactly what was built; nothing is kept across a menu,
  loading screen, door, fast travel or save. Needs a frame-rate cap, `NpcCreationPacing` and `CreatePreload`.
  `CreateAheadPool` (24 by default; 0 = 12 waiting actors, as described) lets 12 to 32 wait and lets a spare of a kind not made for
  20 seconds make room for a kind the game made in the last 20 seconds, so more of the road's levelled creatures find
  an actor waiting; the cost is more actors built ahead and thrown away unused, and more memory.
  `CreateAheadLevelled=1` (on by default) also builds ahead the levelled creatures and people the game already placed in a cell at an
  earlier visit (they come back at the crossing when you return), for that very character instead of a spare of its
  kind; the game's own pick is only read, never made or changed. `CreateAhead=0`: as before.
  Fixed before this release (our bug in a test build, not in any release): a character could be built ahead from a
  class the game's garbage collection was removing at that moment, and the game crashed later when it read that class.
  Nothing is built ahead now while the garbage collection is clearing memory, and each build looks the class up again.
  Also fixed before this release (our bug in a test build, not in any release): a character built ahead was announced to
  the game while it still stood 500 m below its place, so the game's index of where characters stand (which other
  characters use to walk around them) could miss a character that stood still for up to 5 minutes. The game is now told
  of it at its own place, as without the fix.
- **Performance, new:** the stop on the black screen at start-up, before the first logo, is about 1.5 s
  shorter, and so is every loading screen (`StartupBarFinish`, game behaviour; 2.8 s -> 1.2 s in our 4K start-ups). In those 1.5 s the game's old
  engine, its data already loaded, filled a loading bar nobody sees, one percent per tick of the Windows clock, stopping
  its loading threads and redrawing the menu at each percent. With 1 that first bar goes to 100 at once, the state the bar
  ends in anyway. Every loading screen ends with the same 1.5 s; the default, 2, also ends those at once (each loading screen about
  1.5 s shorter: a change you can see, the end of every loading screen comes sooner; `StartupBarFinish=1` keeps the
  game's loading screens and shortens only the black screen at start-up). `StartupBarFinish=0`: as before.
- **Performance, new:** an object placed in a cell (plants, rocks, chests, doors, clutter) is checked for what it touches once,
  at the end of its set-up, instead of after each of the four collision switches the game makes in that set-up
  (`FlowOverlapsOnce`), the way Unreal Engine checks once at the end of a grouped move. Objects that already touch
  something are checked as before. The same contacts afterwards; in our test rides the set-ups of a new cell's objects
  took 13 to 33 % less time, with no change in frame rate measured. `FlowOverlapsOnce=0`: as before.
- **Our bug, fixed (issue #54):** on an Intel Arc card with OptiScaler (DLSS frame generation sent to XeFG), opening a
  menu for the second time could freeze the game and end it with a GPU crash (`GpuMenuShot`, our bug since
  1.3.0-beta; `GpuMenuShot=0` was the workaround). We could not reproduce it on the AMD cards the key was tested on and
  found no fault in its own GPU commands, so the menu picture is now made the game's way, as with `GpuMenuShot=0`, on
  Intel GPUs and whenever a third-party swap-chain or frame-generation layer is loaded (OptiScaler, DLSS Enabler, a
  DLSS-G to FSR 3 replacement, or a dxgi.dll / d3d12.dll / d3d11.dll proxy in the game's folder, which includes ReShade
  or Special K installed that way). The log says so once
  per session ("[gpushot] not taken over on this setup: ..."). Other setups keep the faster menu opening. Nothing drawn
  changes.
- **Our bug, fixed:** the start-up logos stuttered for about 1.5 seconds on every start on AMD cards of 16 GB and up.
  `CmdMemPregrow` made its command allocators about 5 seconds after the graphics device was made, which fell on the
  first second of the logos, and the frames being shown waited behind the driver's queue for their memory (in our test 19
  frames of 30 ms or more in the first 2.5 seconds, 3 without it). It now waits for the first loading screen and does
  the same work there in small steps, at most one per frame, still finishing before the first area fades in (needs
  `NpcCreationPacing`, on by default; without it, as before). Nothing drawn changes.
- **Our bug, fixed:** `CommandAllocatorTrim` no longer gives back the copy queue's command allocators below 64,
  counting those in use (`AllocatorTrimCopyFloor`, new ini key, live; 64 by default, about 64 MB of video memory;
  0 = as before). Earlier versions could trim this pool to
  12-20 after a load; when texture streaming on a ride then needed 15-24 at once, they were made again in one go, and
  their first driver memory queued in front of a new texture pool the render thread was waiting for. We saw that hold
  up the picture for 30-50 ms in one of our plays and expect the floor to prevent it; that is not shown yet. The floor
  only stops give-backs and never makes allocators. The stock game never gives any back; nothing drawn changes.
- **New: `PerceptionLosPrefetch`** (pull request #55 by bpodwinski, thank you; an improvement, not a bug
  fix). Five times a second every character checks the line of sight to
  each character in front of it and in range (up to three sight lines per pair), one after the other on the game's main
  thread; in crowds and battles that is the largest single item of that thread. This works the round's sight lines out on
  4 helper threads first (with the game's own field-of-view test, so nothing is traced for nothing) and hands each answer
  to the game's own loop, in its own order, when it asks; the loop starts before all are done. Equivalent: nothing the
  round does between the two can move anyone or change what a sight line sees. `PerceptionLosPrefetch=2` checks only
  (the game's check runs too; differences are counted in the `[perclos]` line): 0 differences in over 1.1 million
  checked sight lines in the contributor's runs. A round is left to the game as before while the engine lists lightweight-instance managers (a
  UE feature whose sight-line hits must be handled on the main thread) or when a character's eye point is not the one
  checked (both added in our review). Measured by the contributor on one PC (Ryzen 7 5800X3D, RTX 5080), `-Scenario actors -Scenes actors-crowd,actors-battle`,
  A-B-B-A in one game: at 4K (`native-nofg`: FSR Performance, no frame generation) the main thread's work per frame
  60.3 / 59.5 -> 39.6 / 42.2 ms in the 76-character battle (13.7-14.2 -> 19.0-20.8 fps) and 19.4 / 19.6 -> 17.2 / 18.5 ms
  in the 40-soldier crowd; a soldier's perception round 750-900 -> 205-230 us (battle) and 400-450 -> 135-150 us (crowd)
  in the `small` profile. Ours (Ryzen 7 5800X, RX 9070 XT, `small` profile, one game, key switched live): 458,097
  precomputed sight lines compared with the game's own in `actors-battle`, `actors-crowd` and a fight of wolves and a
  troll at a farm, 0 different; in `actors-battle` (off, on, on, off) a soldier's round 424-439 -> 133-142 us, the main
  thread's work per frame 29.6 / 30.4 -> 28.3 / 28.2 ms. Off below 8 usable logical processors.
- **Game behaviour, new:** a power-attack animation file stays loaded when the last character that
  holds it lets go (`PowerAttackAnimKeep`; **game behaviour**, also without this mod). The game keeps these files
  loaded while nobody uses them, but threw one away at that moment, and the next person built then loaded it again in
  the foreground, pausing its background loaders for each file: five times in about an hour of our play, four of them
  1-2 ms, one 75 ms in a single frame (the worst frame of that half hour, 86 ms). With the key the file is left as the
  game leaves the ones nobody held. Nothing is loaded differently and the animations are the same; at most 6 MB of
  animation files (on disk; 1.4 MB for people) stay loaded until the game closes. `PowerAttackAnimKeep=0`: as before.
- **Engine behaviour, new:** the engine's garbage collection pass, which runs about once a minute, waits
  for the first calm frame when it falls due on a busy one (a cell being added to or removed from the world, characters
  being set up, an already slow frame), with the engine's own one-frame delay and for at most 500 ms by default
  (`GcPassAfterBusy`). The same pass runs; only its moment moves, by at most the bound, and a later pass also collects
  what became garbage in the wait. Forced and full collections, menus, loading screens and low memory (as `MemoryRelief`
  sees it; none with `MemoryRelief=0`) are never delayed.
- **Engine behaviour, new:** the cells you leave behind are prepared for the garbage collection pass in
  calm frames of the last second before it, instead of all at once inside the pass (`GcPrepAhead`). The pass, about once
  a minute, first prepares every cell that has been waiting since the last pass (about 0.05-0.1 ms each); after a long
  ride that is a large part of a long pass (at a camp after a ride in our play, 57 cells and a 14.5 ms pass, about 5 ms of
  it this preparation). With 1, the engine's own preparation is run for the oldest waiting cells (waiting at least 3 s),
  at most two cells or 0.5 ms a frame, holding the engine's garbage-collection lock as the pass does, and the pass
  prepares only the rest. Nothing is freed earlier: the
  same pass frees the same things. A cell prepared this way and wanted back before the pass is loaded again instead of
  being taken back as it was (the engine's own behaviour with `LevelStreaming.ShouldReuseUnloadedButStillAroundLevels=0`);
  the window of one second keeps that rare, and the log counts it. Never in a menu, dialogue or loading screen, while
  files load in the background, or in a busy or already slow frame. Needs `NpcCreationPacing`. The gain in the game is
  not measured yet.
- **Engine behaviour, new:** the engine's worker threads that help with a garbage collection pass run
  their part at normal priority while they do it (`GcMarkPriority`), the level of the game's own threads, so that on a
  busy PC a helper is less likely to lose its core while the game thread waits for it (one pass of ours took 16.5 ms where
  our model of passes of that size predicts about 7 ms, with other programs busy; the gain in the game is not measured
  yet). The same work is done; only which thread gets a core first changes. The value 2 (above normal) also raises the
  game thread above the render and RHI threads and is not recommended.
- **Engine behaviour, new:** the large memory blocks the game gives back to Windows are handed back by
  a background thread (`OsPageCacheAsyncRelease`), so the clean-up after a garbage collection pass waits less for
  Windows on the main thread (on the road to Bravil these calls added up to several milliseconds in one frame, ours).
  The memory goes back to Windows a little later; what the game does doesn't change.
- **Menu, changed:** the HDR section's **Black Floor** slider (`HdrMenuRows`) now goes down to -8 (it stopped at -4);
  the default stays -4. On displays with deep blacks (OLED) lower values make the shadows darker while mid-grey and
  everything brighter stay as they were; from about -6 the darkest shadows turn fully black. A saved value of -5 to -8
  is kept.

**Also new in this version, off by default** (not yet played; `<Key>=1` or a value switches one on):
- **Performance, new, off by default:** no frame-rate-limit wait before a frame that is about to be long (`CapSleepSkip`,
  game behaviour). With a frame-rate limit the game waits before each frame, also before a frame that is about to run a
  garbage-collection pass or the next step of removing a cell from the world, and the wait and the long frame add up to
  one sudden drop (an 8 ms wait before a 25 ms frame shows as 33 ms). With 1 (GC pass), 2 (cell removal) or 3 (both) that
  wait is cut by up to 8 ms; the frame starts and is shown earlier, and the game still moves on by the time step it would
  have taken after the full wait, so that frame simulates the same step. The game's clock ends up ahead of the real clock
  by each cut (up to 8 ms, for good), and when the shortened frame then waits for the render thread and the next frame
  does not wait, that next frame takes a step longer by up to the cut. At most one frame in four, never in menus or
  loading screens. Needs `NpcCreationPacing` and `GcPassAfterBusy`. Off by default in this version (not yet tested in
  play). `CapSleepSkip=0`: as before.
- **Performance, new, off by default:** usually no single long route search in the frame after the navigation data
  changes (`RepathEarly`, identical). When a cell's navigation data is loaded, unloaded or rebuilt, the engine searches
  the affected characters' routes again at its next step, and one long search can hold up that frame by itself, which
  `RepathParallel` cannot split. With 1 those searches start on `RepathParallel`'s helper threads at the moment of the
  change, with the engine's own search code; a result is handed over only when every input of the engine's own search
  is byte for byte the same and the navigation data has not changed since; anything else is searched as before, and a
  search that can no longer be handed over (the character has moved on, for example) is stopped instead of waited for.
  Needs `RepathParallel`. `RepathEarly=0`: as before.

## 1.5.0-beta
2026-11-15. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Numbers marked "ours" are from our
test PC (Ryzen 7 5800X, RX 9070 XT: one PC with an AMD graphics card; nothing here was tested on an NVIDIA card).

**In short:** fewer sudden drops while characters arrive and while you travel, mostly in towns, at city gates and on
roads. Three of our own timing problems in the character pacing are fixed (our bug, there since 1.0.0-beta), three waits
the game makes for the disk or for itself are removed (the first weapon hit on each surface, a returning creature's
animations, the next row of cells), and a cell you leave, a bow draw and a new row of cells cost less in one frame
(ideas from Epic's later engine versions, credited). Everything is on by default except where a line says otherwise;
every key has its own switch (`<Key>=0` goes back to 1.4.0's behaviour).
- **Our bug, fixed:** hair steps of far characters piling up into one long frame (`PacingHairActor`); the area set-up
  giving up on far characters too early (`PacingFlowProgress`, `CreatePreloadEarly`); the far characters' steps landing on
  frames that were already slow (`PacingBaseGate`, an improvement of our pacing).
- **Game bug, fixed:** the first weapon hit on each kind of surface froze the game for a moment (`ImpactPreload`).
- **Game behaviour, restored from the 2006 game:** the next row of cells is loaded ahead (`RowPreload`); a returning
  creature's animations load in the background (`CreatureAnimPreload`).
- **Engine behaviour, as Epic changed it in later Unreal Engine versions:** a cell behind you leaves the world over a few
  frames (`StreamOutEndPlaySlice`, UE 5.6); a bow draw no longer waits for every background load (`ResetLoadersNoFlush`,
  UE 5.4); far characters hidden behind buildings do not animate in their first second (`FadeInUnseen`, UE 5.5); a
  smaller streaming budget per frame while riding (`StreamInBudget`, UE 5.6's idea).
- **New in the same spirit:** several file reads at once (`ParallelFileReads`), indirect argument buffers from the shared
  buffer memory (`IndirectArgBufferPool`, UE 5.5's setting), a busy cell you left unloaded in steps (`CellEvictSplit`) and a
  far character kept faded out until it is built (`PacingGateShownHoldMs`).

**What was tested.** On our test PC only: the exported source builds and passes its self-test against the game's exe;
hidden smoke runs with the shipped ini and with 1.4.0's ini; our crash repro (8 far teleports, each followed by mounting a
horse; `bench/scenarios/east-crash.json`) 8 of 8 clean, with the public and with the lab build; the keys were played before
the release on lab builds (our own play, no crash seen); the last review fixes of the shown-hold key and the cell-unload
key were checked in one hidden Imperial City flight and the crash repro; and the release candidate itself (this build with
these defaults) was played by us on 2026-11-15, about 13 minutes on the roads from the Old Bridge to Bravil and from the
Old Bridge to the Fort Alessia bridge: no crash, and three short stutters we noticed (approaching Vilverin, the Ayleid
wall approaching Sercen, approaching Aleswell); the two roads named ran without a stutter we noticed. Not tested: NVIDIA or Intel cards, the Game
Pass build, the OBSE64 route (these keys install only with the `version.dll` package, see the README list), Linux/Proton.
This is a beta: please report what you see, with `OblivionPerfFix.log`.

Details:

- **New: far characters arriving out of sight no longer animate for their first second**
  (`FadeInUnseen`, part of `NpcCreationPacing`; **engine behaviour**, also without OblivionPerfFix): the engine counts a
  new character as seen when it is drawn in its first frames, before it knows whether something hides it, and then
  animates it at full rate for a whole second; a crowd arriving behind the Imperial City Waterfront's buildings did that
  every time (up to 15 animation updates a frame instead of 4). Now a far character that is still fading in and has not
  been drawn for 0.2 s no longer counts as seen; one that is drawn animates exactly as before. In our Waterfront test the
  arrival's animation work ended after 0.3 s instead of 1.0 s and the frames' time over 16.7 ms in it fell by about half
  (cold start, 4K, frame generation, 60 fps cap; ours); on the whole Imperial City flight (warm) the Waterfront's frames of
  25 ms or more went from 20 to 15 per flight, while its two short drops remain (other work of the arriving characters).
  Its animation starts when it is first seen, as for any hidden character in the game. Equivalent, not identical: what is
  drawn differs in one way, the pose of such a character when it first comes into view (the game would have animated it
  unseen for up to a second, here it starts when seen; in our tests we saw no odd pose, and nothing jumps once it is
  seen). The idea is Epic's (credit: Epic Games, UE 5.5.0, commit
  8dd2cb4237: a new object counts as drawn only once that is known), done here for far characters only.
  `FadeInUnseen=0`: as in 1.4.0 (live after a start with 1).
- **New: a smaller per-frame streaming budget while riding** (`StreamInBudget`, 0 / 1 / 2): when a new
  row of cells streams in, the engine's own two budgets (adding objects 4 ms, reading files 5 ms per frame) are lowered to
  1 / 3 ms (1) or 2 / 3 ms (2) while you play, so the burst's slowest frame at Memorial Cave went from 28.8 to 22.4 ms
  (ours, 4K, frame generation, 60 fps cap). Far cells finish up to about 0.8 s later (we measured 0.4-0.8 s; 0.15 s with 2); loading screens
  keep the game's budgets; your own Engine.ini or console values are kept. The idea is Epic's (Unreal Engine 5.6's shared
  streaming budget), done with 5.3's own settings. Equivalent: the same work in the same order. On at 1; `StreamInBudget=0`: the game's budgets (live).
- **New: indirect argument buffers from the engine's shared buffer memory** (`IndirectArgBufferPool`; **engine
  behaviour**, also without OblivionPerfFix): the engine made each of the small buffers that tell the graphics card how
  much to draw as a separate block of video memory, each with its own driver call on the render thread. With 1 they come
  from the shared buffer memory like every other buffer: separate blocks per ride 401 -> 11 on the road to Bravil, and the
  indirect-argument ones 188 / 102 -> 0 on the Imperial City flight and 496 -> 0 in our crash test of 16 far teleports
  (ours). Less memory-creation work on the render thread, a small gain: in our tests it removed no drop you would see by
  itself. Only where the buffers sit in memory changes: our crash test ran clean, 7 views compared equal and video memory
  stayed within 0.1 GB. This is Unreal Engine's own setting `d3d12.AllowPoolAllocateIndirectArgBuffers`, on by default
  since UE 5.5 (credit: Epic Games, UE 5.5, commit 97aba58adb); your own Engine.ini line for it still wins.
  On by default; `IndirectArgBufferPool=0` switches it off (start-up only; `version.dll` package only).
- **New: several file reads at once** (`ParallelFileReads`; **engine behaviour**, also without
  OblivionPerfFix): the engine reads the game's container file with one reader that handles a single 256 KB block at a
  time, so blocks wanted at the same moment wait behind each other. The case you can see: when a newly loaded area first
  uses its textures, the render thread waits for the lowest-detail piece of each (23-28 blocks), 8-9 ms on a fast NVMe
  drive, and that frame takes about 31 ms: a hitch at the same place on the first visit in every session (we measured it
  at the waterfall on the road to Bravil). With `ParallelFileReads=8` up to 8 blocks are read at the same time, with the
  engine's own queue order, buffers and hand-over: that wait went from 8.1-9.1 ms to 0.7-4.7 ms and the frame from
  30-33 ms to 23-29 ms (25 ms in the middle of our runs); over the whole ride to Bravil a world piece's block waited 9 ms instead of 19 ms (median) (ours, 4K, frame
  generation, 60 fps cap; 282,000 blocks per ride, none failed). The same bytes are read; nothing else changes. On a hard
  disk, or with the engine's own block cache switched on, the game's reader is kept. Unreal Engine 5.7 replaces this
  backend with a new one; this is our own change to the 5.3 reader. On by default (`ParallelFileReads=8`; 0 = the game's reader); the setting
  is read at start-up, then live. Works with both packages (tested with the `version.dll` package).
- **New: a busy cell you left is unloaded in steps** (`CellEvictSplit`, part of `CellBufferPacedEvict`;
  **game behaviour**, also without OblivionPerfFix, where such a cell is unloaded inside the crossing frame): the old
  engine unloads a cell you left in one step, and a cell with many people in it made that one frame long (about
  20 ms for one cell of the Imperial City Waterfront with ten characters, ours). With `CellEvictSplit=2` the bodies of
  two of its characters are unloaded per frame, with the game's own call for each and in the game's order, before the
  rest of the cell and the cell itself are unloaded: 5-6 steps of 3-5 ms instead of one of 21 ms. The game thread's
  longest frame at that unload went from about 24 ms to 17-18 ms (ours, two hidden runs, 4K, frame generation, 60 fps
  cap, game thread only); what you see on screen at that spot did not change measurably in the flight we watched. While
  any arrow is in the world, and for a character that a spell effect is on, the
  game's own unload is used (taking those out early would remove the arrows or end the effect differently from the game).
  The same cells and characters are unloaded, a few frames apart, far behind you. A small gain: in our tests it removed no
  drop you would see by itself. Live; `version.dll` package only (it needs `CellBufferPacedEvict`).
- **New: a far character stays faded out until it is built** (`PacingGateShownHoldMs` with
  `PacingGateShownHoldEnd`, part of `NpcCreationPacing`; improves our own `PacingBaseGate`, new in this release): while
  the gate makes a far character's body or clothes step wait for a frame with room, that character's fade-in already
  runs, so its unfinished body can start to show faintly (**our side effect** of `PacingBaseGate`; with this key off it
  still can), and the steps the end of its fade-in forces out land on slow frames. With
  `PacingGateShownHoldMs=1000` (and `PacingGateShownHoldEnd=10`) such a character stays fully faded out until its steps
  have run (at most 1 s), and those steps run before its fade-in ends, one a frame (a few a frame only at low frame rates
  when one a frame cannot make it); it then fades in a little faster (up to about 3 times when the hold lasted its full
  window) and is fully visible when the game's own fade-in ends. On the Imperial City flight fewer steps were forced into slow frames (3-5 per flight against 6-10, ours; measured on the
  build before this release's review fixes, which changed the rule that picks when each step runs);
  the frames of 28 ms or more did not differ clearly in our few flights. This changes what you see in one way: when such a
  character becomes visible (later in its fade-in, then faster; never earlier or more visible than in the game); one whose
  weapon was made before its body can show the weapon without the body, usually for about 0.1-0.2 s (at most until the
  hold ends, under a second). Its fade-in timing, its AI and
  everything the game reads are the game's. On by default (`PacingGateShownHoldMs=0` = the game's fade); the setting is
  read at start-up, then live; `version.dll` package only.

- **Fixed: hair steps of far-away characters could pile up into one long frame** (`PacingHairActor`, part of
  `NpcCreationPacing`; **our bug**, there since 1.0.0-beta): a character's hair step was never matched to its character, so
  it counted as near; behind a row of far characters waiting their turn it waited too and then ran at once with all the
  others (14 hair steps on top of a character's other steps, one 43 ms frame at the Imperial City Waterfront, ours). Hair
  steps now wait or run like their character's other steps; once a waiting character starts to fade in, its steps and
  the ones queued before it run at the pace that normally finishes them before it shows (hair landing late was seen on
  our 4K Waterfront flights before this), never more than 2 steps in one frame and, besides the first step, about 16 ms
  of them, so the catching up adds little to any one frame (the first step runs at its real cost). With a very deep
  queue of large steps a character can still begin to show a little before its last step. Timing only, in the game's order.
  `PacingHairActor=0`: as in 1.4.0 (live).
- **Fixed: a far-away character could still make the game wait for the disk when an area finished loading**
  (`PacingFlowProgress` and `CreatePreloadEarly`, parts of `NpcCreationPacing` / `CreatePreload`; **our gaps**, since
  1.0.0-beta and 1.3.0-beta): an area's set-up waits for far characters still owed to it, but gave up after three frames
  while one of them was waiting for its files to load in the background, or while they came one per frame from earlier
  frames; the rest was then created at once (24-28 ms waiting for the disk, or two creations in one frame, at the Imperial
  City Waterfront; ours). The set-up now keeps waiting while the line moves (still at most eight frames; the world logic
  pauses for those frames, as during the one long frame before), which removed those waits. In addition, a character held
  back for the frame's budget now asks for its files at once, a head start of a frame or more (no gain we could measure
  on its own). Timing only, in the game's order. `PacingFlowProgress=0` / `CreatePreloadEarly=0`: as in 1.4.0 (live).
- **Improved: the next row of cells is loaded ahead again while you travel** (`RowPreload`; **game behaviour**, also
  without OblivionPerfFix): the original 2006 game loaded the row of cells you were heading into on a background thread;
  the remaster still asks for that row but never loads it, so every cell-row crossing read the whole row from the game
  files in one frame while the game waited. The cells the game asks for are now loaded with its own loader, one per quiet
  frame before the crossing, and kept with the cells you have just left; the crossing only switches them on. The same cells
  with the same contents; nothing appears earlier. `RowPreload=0`: as in 1.4.0 (start-up, then live).
- **Fixed: the first weapon hit on each kind of surface froze the game for a moment** (`ImpactPreload`; **game bug**,
  also without OblivionPerfFix): the first hit on metal, cloth, stone and so on in a session made the game load that hit's
  effect and the blood effect from disk while it waited (65 ms of an 84 ms frame near Mortal Camp; ours). The game's own
  list of these effects, for every surface, is now loaded in the background when the game's settings are ready (at the
  main menu) and kept loaded, so each hit shows the same effect without the wait. Costs some memory for the session.
  `ImpactPreload=0`: as in 1.4.0 (start-up, then live).
- **Improved: fewer sudden drops while new characters arrive** (`PacingBaseGate`, part of `NpcCreationPacing`, with
  `PacingGateBoundFrames`, `PacingGateCalmMs`, `PacingGateNearM`; improves **our own pacing**, there since 1.0.0-beta): a
  far-away character's body, clothes and hair steps (7-14 ms each) waited only for the frame's time budget, which is
  decided before the frame's own work is known, so while characters arrived (frames of 16-26 ms) one often landed on a
  frame that was already slow and the frame took 25-36 ms (the Imperial City Waterfront, in our tests). Each waiting step
  is now decided on its own: a step of a character that is at least 100 m away and either out of sight or still at the
  faint first stage of its fade-in runs only after the frame's world update and only if the frame then stays within
  25 ms, or on a calm frame (one a frame, so such a frame can go over 25 ms); at most one large step a frame, oldest
  first, and none waits longer than `PacingGateBoundFrames` (45 frames: 0.75 s at 60 fps, 1.5 s at 30 fps). A character
  that comes near, or whose fade-in goes on,
  has its steps run as before, ahead of the waiting ones. So a far character may be finished up to 45 frames later; one
  drawn at that faint first stage shows it that much longer. On the Imperial City flight in our tests (4K, frame
  generation, 60 fps cap; three flights each way in one game) the Waterfront's frames of 28 ms or more went from 19 to
  10 per flight on average (10-24 without, 7-14 with); its short drops remain. Timing only (our own steps; each character's
  steps keep the game's order). `PacingBaseGate=0`: as in 1.4.0 (live).
- **Improved: a cell behind you leaves the world over a few frames instead of in one long one**
  (`StreamOutEndPlaySlice`; engine behaviour, changed by Epic in Unreal Engine 5.6): when a cell is streamed out, the
  engine tells all its objects at once that they are leaving, and in this game each of them then unhooks itself from
  lists the whole world shares: one frame of 4-14 ms per cell on a ride (3 of the 9 slowest frames of a 15-minute ride;
  ours). As Epic's Unreal Engine 5.6 can do it (credit: Epic Games, UE 5.6.0, commit dfeb9ecce7), that step now goes a
  few objects at a time within the engine's own limit of 1 ms per frame. The same objects in the same order; the hidden
  cell leaves the world's list a few frames later. `StreamOutEndPlaySlice=0`: as in 1.4.0 (start-up, then live).
- **Fixed: drawing a bow could freeze the game while something loaded in the background** (`ResetLoadersNoFlush`;
  engine behaviour, fixed by Epic in Unreal Engine 5.4): renaming an object (the bow draw renames the arrow) made the
  game wait for every background load in flight, up to about 20 ms (ours), though the rename needs none of them. As in
  Unreal Engine 5.4 (credit: Epic Games, UE 5.4.0, commit 0d790f0ba5), it now waits only for a package with an
  old-style loader attached, which this game's packages do not have. `ResetLoadersNoFlush=0`: as in 1.4.0 (start-up,
  then live).
- **Improved: a creature that comes back no longer loads its animations while the game waits** (`CreatureAnimPreload`;
  **game behaviour**, also without this mod and the same in the 2006 game): when a kind of creature returned after all
  of its kind had unloaded (a horse, a mudcrab, a deer by a road you rode before), the game found its skeleton still
  loaded, did not ask for its animation files ahead, and then loaded them one by one in the foreground, pausing its
  background loaders for each: up to 64 ms in one frame of a recorded ride (ours). The creature's loading step now asks
  for them the way the game already does for summoned creatures, so the background loader reads them first; same
  files, same animations, and in our tests the creature was ready as soon as or sooner than before.
  `CreatureAnimPreload=0`: as in 1.4.0 (live).

## 1.4.0-beta
2026-11-11. For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Numbers marked "ours" are from our
test PC (Ryzen 7 5800X, RX 9070 XT: one PC with an AMD graphics card; nothing here was tested on an NVIDIA card).
Thanks to AngusHades for the log and details in issue #51, and to the player on Nexus whose map mod made us look at what
our map fix hooks.

**In short:** a crash that 1.3.0-beta can cause is fixed (our bug); Lumen's per-frame check is cheaper (on by default;
a first measurement, below); the map fix hooks fewer functions; and on the OBSE64 package the start-up shaders are
built at the game's own pace.
- **Our bug, fixed: a crash when riding or travelling far** (`BodyRemovalSpread`, since 1.3.0-beta; not the game's). On
  1.3.0-beta, if you cannot update yet: `BodyRemovalSpread=0`.
- **New, on by default: `LumenScanCull`.** Switch off: `LumenScanCull=0` (also while the game runs).
- **`MapPopupSpread`** leaves 37 of the map's 83 functions as the game has them. Switch off: `MapPopupSpread=0` and restart.
- **OBSE64 package: `PsoPrecompileFast`** keeps the game's own shader pace (issue #51). The `version.dll` package is unchanged.

**What was tested.** On our test PC only: the exported source builds and passes its self-test against the game's exe;
hidden smoke runs with the shipped ini and with 1.3.0-beta's ini; our crash repro (8 far teleports, each followed by
mounting a horse; `bench/scenarios/east-crash.json`) 8 of 8 clean. Not tested: NVIDIA or Intel cards, the Game Pass
build, the OBSE64 route (OBSE64 is not installed on our PC; the reporter of issue #51 is asked to confirm), Linux/Proton.
This is a beta: please report what you see, with `OblivionPerfFix.log`.

Details, in the order of the list:
- **New: Lumen's per-frame object check reads only what can change** (`LumenScanCull`, on; not a bug: the engine's
  own cost). Every frame, Lumen (the game's global lighting) checked, on the game's helper threads, whether each of
  its 1.5-2 million object groups in the open world should get or lose its surface cards, although almost none can
  change in a given frame; besides the processor time, reading all of them pushed what the other threads needed out of
  the processor's caches. Epic solved this cost in Unreal Engine 5.6.0 (testing a whole block of groups before reading its groups);
  this fix brings that approach to the game's Unreal Engine 5.3 as our own code: blocks of 64 groups that provably
  can't change this frame are skipped, every other block is checked by the game's own code, so the engine gets the
  same requests in the same order: the fix only removes work whose result is unchanged (`LumenScanCull=2` runs both
  ways side by side and logs any difference).
  **What we checked about the picture.** In that check mode (the game's own scan and the fix run side by side, the game
  gets its own result) the two agreed in every one of more than 170 million compared tasks (91 million in one run, 80
  million in another, at a close-up test view). Screenshots of six of our seven test views match the stock game within
  run-to-run variation. At the seventh, a close-up of a gate in shadow, our test screenshots differ between key on and
  key off. We traced this to our test camera, not to the fix: the camera follows the player character, which settles a
  fraction of a centimetre differently after each teleport (0.2-0.5 cm sideways; at that view 1 cm is about 3.6 pixels
  on the near ground), and the differences grow across the picture the way a sideways camera move does; camera rotation
  and field of view were identical in every shot. A fresh key-on run that happened to stand where a key-off run had
  stood matched it as closely as two key-off runs match each other (mean difference 2.6 against 2.1 within one state),
  while it differed from the two earlier key-on runs. We found no difference attributable to the fix, and none was
  noticed in play. We do not claim identical pictures. `LumenScanCull=0` switches the fix off.
  **What we measured** (ours, one PC: Ryzen 7 5800X, RX 9070 XT; a first measurement, and the size of the effect depends
  on the place: the public, save-free benchmark scenario `bravil-road` with profile `native-cap60`: 4K, FSR
  performance, frame generation, 60 fps cap, Lumen hardware ray tracing; one game, the key switched while it runs; one
  run with the key off, three with it on): Lumen's check took 37-44 ms of processor time per frame with the key off and
  3.0-3.7 ms with it on (summed over the helper threads); the helper threads' load went from 4.2 to 2.7 cores; frames of
  18 ms or more were 13.8 % of all frames with the key off and 10.7-11.4 % with it on. Tested on one PC only; with Global Illumination at Low, Lumen does
  not run this check and nothing changes. Installed at game start with the `version.dll` package (not on the OBSE64
  route); `LumenScanCull=0` switches it off (also while the game runs; set it before starting the game to have it not
  installed at all). A game update that changes this part of the engine switches it off by itself, with a line in the
  log.
- **Fixed: our bug, a crash when riding or travelling far** (`BodyRemovalSpread`, on; **our bug since 1.3.0-beta**,
  not the game's; an access violation on the game thread, at `exe+0x487CBE1` in the crash report): the collision bodies
  of an area you had left wait up to 30 frames to be taken down, and in that time the game's own collision checks could
  still find them; when the object they belonged to was already cleaned up, the game's horse and creature physics code
  got a hit without an object and crashed. Waiting bodies are now hidden from the game's collision checks (line traces,
  sweeps, overlaps) from the moment they are queued, so those checks answer as without the mod; the spread and its gain
  stay. Ours, one PC, lab: our crash repro (8 far teleports, each followed by mounting a horse) crashed 1.3.0-beta in
  the second cycle every time; with the fix 8 of 8 cycles clean, with the public build and with the lab build. Workaround
  on 1.3.0-beta: `BodyRemovalSpread=0`.
- **Changed: without `TaskWaitDeadlockGuard` the start-up shaders are built at the game's own pace**
  (`PsoPrecompileFast`; a precaution after issue #51: on the OBSE64 route under Linux/Proton the game froze at the main
  menu about 40 s after launch, while the start-up shaders were being built). `PsoPrecompileFast` hands the engine more
  pipelines to build at once, and the stock engine's task threads can then all end up waiting for each other (the game
  bug `TaskWaitDeadlockGuard` fixes). That guard can only be put in place by the `version.dll` package; loaded as an
  OBSE64 plugin the fix comes too late for it. From this release the faster pace runs only while
  `TaskWaitDeadlockGuard` is installed and on; without it (the OBSE64 package, `TaskWaitDeadlockGuard=0` at start-up,
  or a game build where the guard is not found) the start-up shaders are built exactly as in the game, and the log says
  why. With the `version.dll` package and the default ini nothing changes. To get the game's own pace with the
  `version.dll` package, set `PsoPrecompileFast=0` (works while the game runs) or `TaskWaitDeadlockGuard=0` before
  starting the game. Setting `TaskWaitDeadlockGuard=0` while the game runs does not do it with the default ini: the
  shader thread pool (`PsoCompileThreadPool`, on) needs the guard, so the game refuses the switch, logs that, and keeps
  the guard and the faster pace. Whose bug: not
  confirmed; if the freeze is the suspected one, it is the game's task-thread freeze, made likelier by our faster pace,
  which has run without the guard on the OBSE64 route since 1.1.0-beta (the first OBSE64 package). What OBSE64 players
  lose (ours, one PC, lab, warm shader cache): the build runs in the background until ~110-150 s after launch instead of
  ~40 s, and while it runs the game holds doors and fast-travel loading screens up to 5 s longer, as in the stock game.
  The same on 1.3.0-beta: `PsoPrecompileFast=0`.
- **Map fix, smaller footprint for other map mods** (`MapPopupSpread`, on; a compatibility improvement of ours): after a
  Nexus report that our map hooks get in the way of a minimap mod, we read each of the map functions it wrapped in the
  game's code. The 37 that read and write none of the marker fields (the local map's texture and material loads and
  unloads, the getters of zoom, sizes, DPI and textures, the coordinate helpers) are now left exactly as the game has
  them; 46 of the 83 keep the small step that first finishes the marker work the fix holds back. The marker-list
  function itself is still patched as before. What is gone is the patch on the small stub that Blueprint calls go
  through to reach it (its Blueprint exec thunk; the small step in front of it always runs first, so that patch had
  nothing left to do): nine such patches are left instead of ten. In our lab tests the map functions ran in the same order as
  before, outdoors (world map) and in an interior (local map, with identical pictures). The map opens as fast as before
  (ours, the lab menu test of 1.3.0, small window, later opens: open frame 212 ms before and after this change, 340-345
  ms with the switch off). The ini comment, the README's compatibility table and the
  how-it-works page now say what the fix touches; `MapPopupSpread=0` plus a restart installs none of it.
- Version 1.4.0 in the DLL's version resource and the OBSE64 plugin version.

## 1.3.0-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). 1.2.5 was announced but never released: its
changes are in this version. Thanks to luisAzcuaga for pull request #45 (issue #44), to mkusm for the code behind
`PacingOwnerWalk` (from their pull request #25), and to everyone who reported results and problems. Numbers marked "ours"
are from our test PC (Ryzen 7 5800X, RX 9070 XT); the contributors' own measurements are in their pull requests.

**Against 1.2.4**, all switches at their defaults (ours: 4K, FSR Performance, frame generation, ray tracing, Ultra with
Shadows High, 60 cap before frame generation; the public save-free flights `showcase` and `bravil-road`, profile
`native-cap60`, 3 fresh games each, 1.2.4 and 1.3.0 taken in turn; frame times from the fix's own `HitchLedger` with
`HitchLedgerMs=1`, read with `tools/stutter_ledger.py`): Imperial City flight frames of 33 ms or more 23 -> 8 per
flight, time over 16.7 ms -14 % (7.5 -> 6.5 s per flight), 99th percentile frame 27.7 -> 26.3 ms; road to Bravil time
over 16.7 ms -30 % (4.6 -> 3.2 s per run), 99th percentile frame 21.4 -> 20.0 ms (its frames of 33 ms or more are too
few to compare: 2.0 and 1.7 per run). The numbers below are each for that switch alone; each says where it comes from:
a public scenario of the benchmark (re-measurable), a lab measurement (a route or tool not in the public benchmark),
or play.

**In short:** fewer stutters while travelling (land loading and unloading around you, route searches, water, the
graphics driver's command memory), less main-thread work when characters appear and in big fights, faster menus and
loading screens, one rare crash fixed, and menus no longer slower after every fast travel. Every new fix is on by
default, and setting it to 0 in `OblivionPerfFix.ini` gives 1.2.4's behaviour (most of them live, while the game runs).
Most do the same work more cheaply with the same result. These are **equivalent, not identical** (the same result a
little later or reached another way; each paragraph says how): `BodyRemovalSpread`, `StreamRegisterGranularity`,
`WaterInfoSpread`, `CellBufferEvictDelayMs`, `RigImportTemplate`, `CreatePreload`, `PacingOwnerWalk`, `OtFrameTrim`,
`WaterInfoSkip`, `DrawBehindLoadingScreen`, `MapPopupSpread` and, in one detail, `GpuMenuShot`. `FarPawnMoveHalfRate`
and `FarHorseMove` are **not identical**: far-away calm characters and horses move in 30 steps a second. If you keep
your own ini from an earlier version, the new switches take their defaults (on).

### Performance improvements

#### Travelling
- **New: on AMD graphics cards with 16 GB of video memory or more, fewer stutters when a busy moment needs new command
  memory** (`CmdMemPregrow`, on by default; a performance improvement, not a bug fix): AMD's driver gives each of the
  game's command allocators its memory on first use, and when the game's stock of them runs out at a busy moment, tens
  of new ones take their memory in one go and the frame waits on the driver (the stock game too). Now the stock is made
  once before the first area is up, on its own thread, in about 3 s: lists are recorded and never sent to the card, so
  the picture can't change, and no game logic runs. Ours, on one PC (RX 9070 XT, 4K, FSR Performance, frame generation,
  60 cap), fresh games, scripted flights: Imperial City bridge slice (lab: a cut of the public `showcase` flight; 6 runs
  each) frames >= 33 ms 21 -> 5, ms over 16.7 per run 607 -> 437; road to Bravil (the public `bravil-road`; 3 runs each)
  frames >= 33 ms 13 -> 1, ms over 16.7 per run 789 -> 524. Other stutters stay, and one bridge run with it on had a 133
  ms game-thread frame we can't explain (no driver wait in it). Costs: up to about 0.8 GB of video memory from the start
  of the session (ours: the session's peak 0.2-0.3 GB higher in those flights); the shader precompile in the background
  finishes about 6 s later, with no slower frames. **The risk:** that memory is taken early, nothing at the start can
  tell that another program will fill the card later, and going over the video memory Windows gives the game is what
  came before the rare graphics driver hangs on our test PC. If the game gets within 0.5 GB of that memory for 3 s, it
  hands back once what the session has not used so far (ours, lab: about 0.4 GB, no slow frame while it does in a test
  that only pretends the card is full; a really full card is untested); a card that fills up quickly can get there
  first, and a busy moment right after it stutters more than in the stock game. Not tested on any other PC. It runs only
  on an AMD card with its own memory and at least 16 GB of it (no handhelds, no Wine or Proton); it stays off, with a
  log line saying why, on other cards, without `RdgParallelTranslate`, under 6 GB of RAM or 4 GB of commit free, or once
  the first area is up, and it stops if memory gets short. Smaller cards may gain too, but going over their video memory
  would cost more, and we have not tried them. If another program fills your card while you play, or you get graphics
  driver hangs, set `CmdMemPregrow=0`: as in 1.2.4.

- **New: fewer red frames when the area behind you unloads** (`BodyRemovalSpread`, on; a performance improvement, not a
  bug fix; the engine's behaviour, also without the mod): when you ride away from a stretch of land, the game removes
  its rock and plant fields' invisible collision bodies (7,000-26,000 at one place on the Bravil and Kvatch roads) in a
  few frames, and the physics step then takes them apart while the main thread waits. Now they are taken down over the
  next frames instead, with the game's own code, at the end of a frame: at least 500 a frame, every one within 30 frames
  (half a second at 60 fps); only those at least 50 m from you, only while you play (loading screens as before). Ours,
  one PC, lab measurement (the Kvatch road from a play session and cuts of `bravil-road`, not in the public benchmark),
  scripted rides at low resolution, the moments of removal only: Kvatch road frames >= 30 ms about 2 per pass ->
  0, worst 35-36 -> 20-24 ms, ms over 16.7 -62..-88 %; Bravil road places 72 -> 15-33, 69 -> 27-41 and 30 -> 12-16 ms
  over 16.7; after a teleport no worse than the game. **Equivalent, not identical:** nothing you see changes, but for up
  to half a second those far, out-of-reach bodies are still in the physics world (something far away could still touch
  one in that time). Costs: none we could measure (the same work, ~1 us of main thread per body, spread out). Needs
  `NpcCreationPacing`. `BodyRemovalSpread=0`: the game's way (live).

- **New: fewer red frames when a wooded slope or rock field streams in** (`StreamRegisterGranularity`, on with 1; a
  performance improvement, not a bug fix; the engine's behaviour, also without the mod): the engine adds a new area's
  objects a few ms per frame but checks the time only after every 10 objects, and 4-5 of those can be grass or rock
  fields of ~1,000 collision bodies each: one 9-14 ms piece of work, then a slow physics step. Now it checks after every
  object (the engine's own `s.LevelStreamingComponentsRegistrationGranularity` 10 -> 1, while you play; loading screens
  keep the game's 10). Ours, one PC, lab measurement (the Kvatch road from a play session, not in the public benchmark),
  its arrivals: frames >= 30 ms 8 -> 0, ms over 16.7 -42 % at your kind of settings and -50 % at low resolution; door
  loading screens as before. **Equivalent, not identical:** the same objects in the same order, but a newly streamed-in
  cell appears about 0.1-0.3 s later than in the game (what the game itself shows at about 40 fps). If your Engine.ini
  or the console sets that variable, yours is kept. `StreamRegisterGranularity=0`: the game's 10 (live).

- **New: no route-search spikes when the navigation data changes around you** (`RepathParallel`, on; a performance
  improvement, not a bug fix; the engine's behaviour, also without the mod): when cells stream in on a road, the engine
  searches the routes of every walking character again, one after another on the game thread (from play: 29-34 ms in one
  frame near Skingrad in a ride). Now those searches run at the start of that frame on four helper threads with the
  engine's own search, and a result is handed over only when every input of the engine's own search is byte for byte the
  same, every door, ladder or jump link the helper's search asked about still gives the same answer, and nothing in the
  navigation data changed in between; otherwise the game searches as before. **Identical:** the same routes (lab proof
  build: 27 of 27 compared results identical, 13 of them searches through door, ladder or jump links; 0 mismatches; two
  play sessions: 47 and 38 searches served). Ours, one PC, from play (not re-measurable with the benchmark): the
  Skingrad bursts 29-34 ms -> 8-9 ms. Costs four idle helper threads; off below 8 usable logical processors
  (`ParallelMinProcessors`). `RepathParallel=0`: as in 1.2.4 (live once installed; installed at start-up).

- **New: no hitch from Lumen's object list in the first outdoor area after starting the game** (`LumenGroupsPrior`, part
  of `LumenKeepArrayCapacity`, on; a performance improvement, not a bug fix): Lumen's list of every tree and grass
  instance (1 to 2.4 million entries outdoors) grew in steps, each a copy of the whole list while the frame waited. The
  stock game makes these copies too, more of them in smaller steps (+37.5 % each, and again after every shrink);
  `LumenKeepArrayCapacity` (since 0.12.0) made them one series of doublings per session, but the last doublings in the
  first big outdoor area still copied 50-100 MB at once (20-63 ms, the worst frame of our Imperial City flight, under
  the stone bridge; rarely a second one much later in a denser area). Now the list gets room for 2.6 million entries in
  one small step as soon as it holds 1/32 of that. Ours, the public `showcase` flight, 8 fresh games at 4K with frame
  generation: that frame 33-86 ms (mean 57) -> 30-42 ms (mean 36). Same entries, same picture. Cost: 198 MiB counted
  against Windows' commit (RAM plus page file) from the first outdoor area on, taking RAM only as the list fills
  (outdoors it ends near that size anyway); it is only done while Windows has that much commit available and 2 GB more
  to spare, never while `MemoryRelief` is giving memory back, and never on graphics that share system RAM.
  `LumenGroupsPrior=0`: as in 1.2.4.

- **New: on graphics cards with 16 GB or more, one fewer driver wait on a first ride** (`InstanceBufferFloor`, on; a
  performance improvement, not a bug fix; the engine's behaviour, also without the mod): the graphics card's list of
  object instances grows from 96 to 192 MB once in most sessions, and making that block waited on the driver mid-ride
  (lab traces: median about 5 ms, up to 24 ms; one 14.7 ms render-thread wait in a ride trace from play). Now the first
  time it needs 96 MB (mostly while a load ends) it is made 192 MB at once. The same picture. Small: once per session at
  most. Costs up to 96 MB of video memory in a session that would have stayed at 96 MB. Only when Windows' video memory
  budget for the game is at least 14000 MB with 1 GB free at that moment (decided once per session); needs
  `GpuSceneKeepCapacity`. `InstanceBufferFloor=0`: as in 1.2.4 (start-up).

- **New: water redraws while you travel are spread over frames** (`WaterInfoSpread=3`, `WaterInfoSpreadNearM=-1`, on; a
  performance improvement, not a bug fix; the game's behaviour, also without the mod): when areas stream in or out the
  game redraws the water picture of the lakes and rivers they touch, often several in the same frame or a few frames
  apart (5 ms or more of the render thread each at 4K, lab traces). Now at most one is redrawn per frame, oldest first,
  and a water redrawn less than a quarter of a second ago waits out that time so the requests in between become one
  redraw. Every redraw still happens, with the ground and water of the moment it is drawn, at most 4 frames or 250 ms
  after it was asked for. **Equivalent, not identical:** a lake's water picture can follow a change of the ground around
  it that much later. Ours, one PC, lab measurements: in a scripted bridge slice (a cut of `showcase`) the render-thread
  excess from water updates went down 28 % with peaks unchanged within noise; at cuts of `bravil-road` at the spots the
  maintainer marked in play no difference was measurable; from play, in the maintainer's own rides the longest wait was
  15 frames / 249 ms. On by the maintainer's choice although the gain is small. `WaterInfoSpread=0`: as in 1.2.4 (live
  once installed; installed at start-up).

- **New: the cells behind you are unloaded a little later after a crossing** (`CellBufferEvictDelayMs=1500`, on; part of
  `CellBufferPacedEvict`; a performance improvement, not a bug fix): `CellBufferPacedEvict` unloads the cells that fall
  out of the old engine's cell buffer one per frame right after a crossing, when the game is busiest bringing in the new
  row. Now that starts 1.5 seconds after the crossing. **Equivalent:** the same cells, in the same order, on the same
  thread; until then the cells about 150 m behind you stay loaded, as with a bigger `uExterior Cell Buffer`. A second
  crossing within those 1.5 s (moving diagonally near a cell corner) can make the game unload some of them inside that
  crossing frame, as the game always does; the log counts it. Ours, lab analysis of play rides: the cell unload is about
  1.5-2 % of a ride's time over 16.7 ms; no frame-level gain was measurable. On by the maintainer's choice.
  `CellBufferEvictDelayMs=0`: as in 1.2.4 (live).

#### Characters and crowds
- **New: less main-thread work when characters appear** (`RigImportTemplate`, on; a performance improvement, not a bug
  fix): each new character's, creature's or horse's Control Rig (the animation rig that, among other things, places the
  feet) first builds its bone list from the skeleton, one bone at a time: 0.75-1.5 ms per rig (lab timings). Now the
  first rig of each kind with a given skeleton is built by the game as before and kept as a template; later rigs of that
  kind with exactly the same skeleton (bone names, parents and reference pose compared) get a copy of it in about 0.2
  ms, and only while the same listeners are attached as when the template was made. **Equivalent, not identical:** a lab
  build compared the copy with the game's own build over the whole bone data: 33 of 33 rigs the same, apart from how the
  memory is laid out (a copy's bones sit in one block instead of one block each). Ours, one PC, the public `ic-spots`
  Waterfront pass with lab counters: the main-thread time of character creation -1.0 to -1.1 ms (-14 %; 8 fresh passes,
  ABBA). **Whose bug the guard prevents: ours.** Because a copy's bones share one block, removing the first bone of a
  copied rig later would free the block under the bones still in use (the game's own build allocates each bone alone, so
  without our copy there is no such block). The game never did that in our tests (0 times in all our lab sessions, up to
  3,752 later re-imports per session); if it ever does, that block is kept instead of freed (about 0.3 MB at most per
  rig; after 8 such blocks the copies switch off until the game restarts) and the log counts it. The stock engine has
  the same latent weakness for rigs that copy their hierarchy themselves (an engine bug that also exists without the
  mod, not seen to fire); the fix leaves those as they are and only counts them (`stock batch-owner removes`). Costs:
  one stored copy per kind of rig and skeleton (at most 64, a few hundred KB each). `RigImportTemplate=0`: as in 1.2.4
  (live once installed; installed at start-up).

- **New: far-away calm characters and horses move in 30 steps a second** (`FarPawnMoveHalfRate=1`, `FarPawnMoveHz=30`,
  `FarHorseMove=2`, on; a performance improvement, not a bug fix). **Not identical to the game:** a calm character or
  horse at least 100 m from you (walking, wandering, travelling, eating, sleeping, waiting; at walking pace) runs its
  movement update every second frame at 60 fps, with both frames' time in one step: what every character gets on a PC
  that runs the game at 30 fps. Far away such characters move in small steps; routes, speeds and arrival points stay the
  same. Everyone near you, and anyone fighting, fleeing, following, talking, swimming, running, mounted, or playing an
  animation that moves the character (root motion), moves every frame as before. Inputs added in the skipped frame reach
  the next step as their average, and a character that stops qualifying (comes near, starts a fight) moves at once with
  all its waiting time. Ours, one PC, lab routes not in the public benchmark: the movement update of far calm characters
  on a gallop route 64 -> 52 us per character and frame (-0.17 ms per frame in total); a first held-game pair on a
  walking route with many far wanderers: game-thread ms 12.75 -> 11.82 (-7 %, one pair, small profile). Also: a far
  character standing on or pushing a loose physics object pushes it with about half the force. `FarPawnMoveHalfRate=0`
  and `FarHorseMove=0`: as in 1.2.4 (live once installed; installed at start-up when either is on; needs
  `NpcCreationPacing`).

- **New: no hitch when the first horse, creature or item of its kind is created far away** (`CreatePreload`,
  `CreatePreloadNear=12`, on; a performance improvement, not a bug fix): creating a character, creature or object whose
  model or kind is not loaded yet (the first horse, rat or skeleton of a trip, a book next to a ruin, or one the game
  has unloaded since) made the main thread wait for the disk: 4-72 ms for a horse at 4K, up to 160 ms next to a ruin
  (lab traces). A far one that `NpcCreationPacing` may let wait now waits at the head of the queue while the same files
  load in the background, then is created as before. **Equivalent, not identical:** the same files, loaded by the same
  loader, a few frames earlier; the character is created a few frames later, far away, in the same order; at most as
  long as `PacingMaxLagFrames` (then the game loads the rest itself, as in 1.2.4). Ours, one PC, lab routes not in the
  public benchmark, 4K traversal (ABBA): the synchronous loads inside creates 4 / 42 ms -> 0 / 0, no create over 25 ms
  (about one frame of 33 ms or more less per pass by the Chorrol stable); cold Imperial City Waterfront (480p): 39 ms ->
  0. `CreatePreloadNear`: a character created near you may also wait, at most 12 frames, while its spot is more than 75
  degrees off the camera's view direction (a fixed angle, not tied to the field of view); created at once when it comes
  into view; only with frame generation (it needs its camera). Ours, lab: the Crucible dog's create 40-47 ms -> 6.6-8.1
  ms. `CreatePreload=0`: as in 1.2.4 (live once installed; installed at start-up; needs `NpcCreationPacing`).

- **New: far characters' equipment and hair wait their turn** (`PacingOwnerWalk`, on; part of `NpcCreationPacing`; pull
  request #25 by mkusm, thank you): equipment and hair steps of a character far away and out of view now wait their turn
  like its other steps; before, a read fault on a small object in the owner chain made them count as near (so they ran
  at once, as in the stock game: a gap in our pacing, not a game bug). mkusm wrote it in the first version of pull
  request #25 and later left it out after their NVIDIA runs showed no measurable gain; we kept it after testing it on AMD
  (lab counters on the public `ic-spots` Waterfront pass: equipment steps with an unknown owner 12 -> 2 per pass, now
  paced; whole passes within our noise). Timing only, in the game's order. `PacingOwnerWalk=0`: as in 1.2.4 (live).

#### Fights
- **New: less waiting for the old engine in big fights** (`OtFrameTrim=3`, on; a performance improvement, not a bug
  fix): in a big fight the main thread waits each frame for the old engine's own thread. Bit 1: that thread started each
  frame with a 1-2 ms sleep so its path finder could run; the sleep now ends as soon as the path finder is done (or at
  once when it has nothing to do), never later than before, and the old engine sees the same result (**equivalent**:
  thread timing only). Bit 2: a timer the old engine reads only for its own profiling (66 calls, nothing reads the
  result: checked in the code and with hardware watches in fights; not covered: menus, saving and loading, the console)
  is no longer read (**identical** by that audit). Ours, one PC, the public `actors` scenario's 36-character fight
  (`actors-battle`) at 4K with frame generation, 3 fresh games, 6 ABBA pairs: -1.2 ms per rendered frame (the main
  thread's wait for the old engine 6.6 -> 4.9 ms), about -5 % of the time over 16.7 ms. `OtFrameTrim=0`: as in 1.2.4
  (live once installed; installed at start-up).

- **New: no disk checks for missing voice files in fights** (`LooseMissCache`, on; a performance improvement, not a bug
  fix): every spoken combat line made the old engine check twice whether a loose voice file exists on disk (it never
  does: the voices are in the game's archives), on the thread the game waits for. A voice path found missing once is now
  answered from memory as missing. **Identical** while no loose voice file appears under `Data\Sound\Voice` while the
  game runs; anything else, and anything found, is checked as before. Ours: ~0.24 ms of that thread per rendered frame
  in the `actors-battle` fight (lab timers; too small to show in whole-frame numbers). Costs: the remembered paths (a
  few thousand, at most 65,536). `LooseMissCache=0`: as in 1.2.4 (live once installed; installed at start-up).

#### Menus and loading screens
- **New: no water redraws when you open or close a menu** (`WaterInfoSkip`, on; a performance improvement, not a bug
  fix; the game's behaviour, also without the mod): opening or closing the map, the inventory or saving makes the game
  redraw the water picture of every loaded lake and river (8 at once, 20-40 ms of the render thread, lab traces) with
  nothing changed. Now a redraw whose inputs (the water, the ground pieces, their positions and sizes, the picture's
  height) are exactly those of that water's last redraw, and whose inputs last changed at least 2 seconds ago, is
  skipped. **Equivalent, not identical:** in our checks the skipped redraws were bit for bit the same picture (32 of 32
  after map opens, map closes and saves; 144 of 144 in three test sessions), but content the inputs can't show (finer
  ground detail or a river's own data arriving after its last redraw) is refreshed at the water's next real change, not
  at the next menu as in the game. One such case was seen in testing: right after a teleport a zone redrew with the same
  inputs 0.15 s later and 138 of its 65,536 pixels differed; the 2-second wait keeps such redraws. Ours, one PC, lab
  menu test (not in the public benchmark), small profile: the 26-40 ms frame after closing the map is gone (7 of 9 below
  18 ms). It does nothing for riding: those redraws really change the picture. `WaterInfoSkip=0`: as in 1.2.4 (live once
  installed; installed at start-up).

- **New: the area you arrive in appears sooner after a loading screen** (`DrawBehindLoadingScreen=3`, on; a performance
  improvement, not a bug fix; the game's behaviour, also without the mod): after a door, gate, fast travel or save load
  the game draws nothing of the new area until the loading screen fades out, so its first frame does all the first-time
  work at once while the loading picture stays on screen. Now, once the area has loaded, the frozen area is drawn for 3
  frames behind the opaque loading screen (nothing moves or runs; only drawing), then hidden again until the game's own
  fade-in. Ours, one PC, lab door and fast-travel tests (not in the public benchmark): 55-72 % of what was left after a
  load removed; the loading picture went away 76 ms (small window) to 350-500 ms (4K) sooner on average. **Equivalent:**
  the first visible frame builds on those frames' image history instead of starting fresh. Cost: rarely the loading
  screen stays up one more half second (1 of 28 test arrivals at 4K). Needs `StreamBehindLoadingScreen`,
  `PrepareCollisionBehindLoadingScreen` and `NpcCreationPacing`. `DrawBehindLoadingScreen=0`: as in 1.2.4 (live).

- **New: the map opens faster** (`MapPopupSpread=5`, on; a performance improvement, not a bug fix; the game's behaviour,
  also without the mod): opening the map, the game builds all its markers (a few hundred small widgets) three to five
  times in the same frame, each time removing the ones it built before anything has drawn or looked at them, and builds
  them again from an equal list in the next frames. Now the lists removed unseen are not built, and an equal rebuild
  keeps the markers already there with the new list's data. **Equivalent:** the markers shown come from the same final
  list; any marker that is shown, hovered or looked up is built first; every map open starts fresh. Ours, one PC, a lab
  menu test at Cheydinhal's chapel square (the map opened by a lab script, not in the public benchmark), small window
  (854x480), this release's DLL: later map opens 338 -> 207 ms for the open frame and 179 -> 61 ms for the next (the
  time over 16.7 ms around an open 549 -> 279 ms, -49 %); a session's first map open 413 -> 297 ms (one launch each).
  `MapPopupSpread=0`: as in 1.2.4 (live once installed; installed at start-up).

- **New: menus open without waiting for the screen picture** (`GpuMenuShot`, on; a performance improvement, not a bug
  fix): the picture behind an open menu (inventory, magic, map, pause, character) is a filtered copy of the screen, and
  even with `ScreenshotReadbackConvert` and `ScreenshotParallel` the game stopped until that copy came back from the
  graphics card. Now the same picture is made on the graphics card itself, in the same frame, with the game's own colour
  conversion and filter. **Identical:** the same bytes (every byte compared in our lab tests, SDR). Ours, one PC (RX
  9070 XT), 4K, a lab menu test (the menus opened by a lab script, not in the public benchmark): inventory, magic, pause
  and character open frames 42-56 ms (31-45 %) shorter. Costs: two screen-sized buffers in video memory from the first
  menu on (about 63 MB at 4K). Tested on AMD only; any picture it can't make (another screenshot in flight, an unusual
  screen format) is left to the game. It also keeps working after fast travels: a save made while a menu is open (the
  fast-travel autosave, a save from the System menu) leaves its thumbnail handler bound to the menus' screenshot for the
  rest of the session (a game bug, also without the mod; `SaveThumbLeftoverFix` below removes them, so they remain only
  with `SaveThumbLeftoverFix=0` or with the OBSE package). Those handlers only copy each menu picture into the finished
  save's buffer, which nothing reads before the next save resets it; they now get the same picture a few frames later
  (or, if that picture is dropped, keep the older one): **equivalent** for this part, not identical. While a save is in
  progress the shot is left to the game. `GpuMenuShot=0`: as in 1.2.4 (live once installed; installed at start-up).

#### Rendering
- **New: less render-thread work when Lumen's object table changes** (`LumenCardsNarrow`, on; a performance improvement,
  not a bug fix; the engine's behaviour, also without the mod): when one instance of a big object (a tree of a forest
  object) gets or loses its Lumen surface cards, the engine sends the Lumen table entries of every instance of that
  object to the graphics card again. Now only the changed entries are sent; the table on the card holds the same values
  in the same frame. **Identical:** checked against the game's own values in a lab proof build, 0 differences in 272.5
  million instances. Ours, one PC, a 37 s lab cut of `bravil-road` (the cut is not in the public benchmark): the step
  took 0.85 ms per rendered frame before and 0.08 ms after (about 0.8 ms of the render thread a frame; 0.23 ms on a
  second pass of the same road); at a 60 fps cap the frame times don't show it on their own. Costs up to about 35 MB of
  memory (bookkeeping, used only as far as the table goes). `LumenCardsNarrow=0`: as in 1.2.4 (live once installed;
  installed at start-up).

### Game bug fixes
- **A rare crash when arriving somewhere new** (`PairReleaseOnce`, on; a game bug that our `NpcCreationPacing` exposes):
  the game hands each buffer of its old engine's "pairing" sessions back twice, which is harmless on its own; but when
  another session takes the buffer in between, the second hand-back frees it under that session and two sessions share
  one buffer (the crash at `exe+0x4590F5C`). The double release is the game's own code; in our tests it only collided
  with our NPC pacing on (a lab stress test: 10 of 44 widened teardowns with it on, 0 of 44 with it off), and we have
  not seen it without the mod. Now each buffer is handed back once, by the game's own last release; the log counts the
  skipped early ones (`[pairrace] PairReleaseOnce: N early releases skipped`). Nothing else changes.
  `PairReleaseOnce=0`: as in 1.2.4 (start-up). What it does not do: our pacing still lets the end of a pairing session
  overlap with the old engine starting another one; a second, unlocked look-up of the session table in that overlap
  could in theory still fail (not seen in any test or play session; a review finding we are still working on).
- **Game bug fixed: menus open slower after every fast travel** (`SaveThumbLeftoverFix`, on; a game bug, also without
  the mod): a save made while a menu is open (the fast-travel autosave, a save from the System menu) attaches its
  thumbnail handler to the menus' screenshot; the game meant to remove it once the save had its picture, but removes it
  from the wrong list, so it stays until you quit, one more per such save. Every later menu then copies its background
  picture once more per leftover handler (our estimate from timing a 33 MB copy on one PC: about 1.5-3.5 ms each at 4K,
  so after ten fast travels a menu would open 15-35 ms slower). Now each handler is removed once its save has the picture, as the game intended. Saves,
  thumbnails and gameplay stay the same. `SaveThumbLeftoverFix=0`: as in 1.2.4 (installed at start-up, then live).

### Other
- **Writing the log no longer holds up the game** (our bug, in every version since 1.0.0-beta; not a game bug): each
  line of `OblivionPerfFix.log` was written to disk by the thread that logged it, so a slow disk write (Windows
  sometimes takes tens of ms) stopped that thread, which can be the game's own; in our test build, which logs a lot
  more, one such write made a 50 ms frame. Lines are now handed to a background thread that writes them in order: the
  same lines, order and time stamps. At a crash, and when the game ends, every waiting line is written first, so crash
  reports stay complete. `LogFile=0` is unchanged.

- **The fix no longer runs without a log and without saying so** (our bug, in every version since 1.0.0-beta): if
  `OblivionPerfFix.log` could not be opened (a game process that did not fully close still holding it, a folder the game
  may not write to), nothing was logged at all while the fix kept running, and the README's "no log means the fix was
  not loaded" was wrong for that case. The log now falls back to `OblivionPerfFix.<process id>.log` in the same folder,
  then to the same name in `%TEMP%`; its first lines say which file failed and why. These are new file names you may
  see, only when the normal log fails. At most three stay in each folder (the new one and the two newest others; older
  ones are deleted when a new one is created); a normal start touches none of them. `LogFile=0` still writes nothing,
  except a GPU crash report as before, which takes the same fallback.

- **The log now says when the game's exe is not a build we know** (not a bug; a message that was missing; issue #43):
  one plain start-up line, `game build not recognised`, with the exe's TimeDateStamp and SizeOfImage, saying that fixes
  that can't find their code stay off, which is safe. The line switches nothing off.

- **A fuller report when the game dies with "GPU crashed or D3D device removed"** (diagnostics, not a bug fix;
  `GpuCrashReport`, on): besides what each graphics queue had reached (now per queue, with the passes still open and the
  memory page a fault hit), the log holds the last minute of memory use and frame times, one line per second (video
  memory against its budget, free RAM and commit, the game thread's longest frame and the GPU's frame time), the
  settings of this fix in effect and where in the world the player was (coordinates). The report names no other program.
  Nothing is drawn or paced differently. Please include that part of the log in a crash report. One new key under
  `[General]`:
  - `GpuPassMarkers` (**0**; 1 = pass names in the crash report, 2 = AMD's own markers for Radeon GPU Detective and
    Profiler, 3 = both; AMD graphics cards only, nothing changes elsewhere): names the render pass the GPU stopped in.
    It costs a little CPU time on the threads that record the GPU's work (about 0.25-0.5 ms per presented frame on the
    render hardware thread in our lab test with frame generation on, only while on), and draws nothing differently. For
    people who are asked to switch it on when hunting a crash.

- **Save pictures can no longer wait forever on a crashed graphics card** (our own `SaveThumbnailAsync` code, not a game
  bug; not seen in play): the helper's wait for the graphics card's copy of the save picture and the screenshot
  broadcast's wait for the helper stop after 10 seconds (the picture is then black, a line is logged) instead of never,
  so a crash cannot turn into a freeze there. No change while the graphics card works.

- **A narrower safety window when the game quits** (`CommandAllocatorTrim`; our bug, latent: not seen in any log): the
  once-a-second trim of the copy queue's spare command memory runs only while the game has asked for that memory
  recently. "Recently" was 2 seconds, but when the game quits it deletes its graphics device 0.84-1.22 s after its last
  request (ours, lab, 6 quits), so a trim in that gap could have touched freed memory (it also needs video memory to be
  tight at that moment). The window is now 250 ms. The game asks every frame, so play is unaffected; a trim that misses
  the window waits for the next second.

- **Benchmark report: the upscaler was named wrongly** (our bug in the report, not in the fix; issues #24 and #28): the
  value 3 of the game's upscaling method is XeSS and 1 is DLSS, but the "settings (the player's)" line printed 3 as DLSS
  and 1 as TSR (an Arc B580 with XeSS showed "DLSS"). Only the text of the report changed.

- **Benchmark:** a run now says when your own `Engine.ini` (`Documents\My Games\Oblivion
  Remastered\Saved\Config\Windows`) holds settings the game does not write itself, usually an engine-tweak mod's file,
  which stays there after an uninstall: a warning in the report (and the stock-vs-fix report) with how many settings, in
  which sections, and the file's first comment, and `engineIni` in `result.json`. Every benchmark game runs with those
  settings, so such results are not the stock game's. With a read-only `Engine.ini`, `-IniCvars` now stops with a clear
  message instead of "access denied". Pull request #45 by luisAzcuaga, thanks (issue #44).

- **Benchmark: a run that stopped during its set-up could leave your saved resolution changed** (our bug in the
  benchmark, not in the fix or the game): with a fixed profile such as the default `small`, a stop while the run
  prepared its config (for example `-IniCvars` with a read-only `Engine.ini`) left the 854x480 window in
  `GameUserSettings.ini` and `AltarGameUserSetting.ini`, and `-Close` reported them as restored. What can refuse is now
  checked before anything is written, every file is on record before it changes, so any later stop restores it, and
  `-Close` says what it really did. A run with your own settings (`-Profile own`, `user`) warns if the saved size is
  that of the small window.

## 1.2.4-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Thanks to Mishu117 for pull requests #33, #34,
#35 and #36, to mkusm for pull request #31, to solir2 for the ROG Ally report, and to everyone who reported results and
problems. Numbers marked "ours" are from our test PC (Ryzen 7 5800X, RX 9070 XT); the contributors' own measurements are
in their pull requests.

- **The ini now has three parts** (`OblivionPerfFix.ini`): **performance improvements** (the game's own work done in a
  cheaper way; all on), **game bug fixes** (the game does what it was meant to; on, except `AutosaveFollowsMenu` and
  `FullscreenAllResolutions`, which say why they are off; set any of them to 0 to stay closer to the stock game; the
  crash and freeze guards moved here, with a note to leave them on) and **optional tweaks** (they may change the look or
  how the game plays; all off). Then the diagnostics and `[General]`, as before. Every key keeps its name, value and
  text, and all of them are still read from `[Fixes]`: an ini from an earlier version still works (new keys then have
  their defaults).

### Performance improvements
- **New: fewer hitches where robed characters appear in the distance** (`ClothBuildDefer`, on; a timing change of
  `NpcCreationPacing`'s kind, not a bug fix; pull request #31 by mkusm, thank you): a far-away character you cannot see
  built its robe's or cape's cloth simulation in the middle of its creation, often two or three times. That first build
  now waits a few frames and the repeated requests become one build; it is made at once when the character comes near
  or into view, and after at most 60 frames. Right after that build the robe's bounding box is computed from the new
  cloth and handed to the renderer, as the game does when the robe is put on (without it the robe kept an empty box,
  which the renderer uses for shadows; our addition, which mkusm asked for). The build comes at the latest in the frame
  after the character is first drawn (1-2 frames, like `NpcCreationPacing`'s own steps, mostly inside the spawn
  fade-in). Peryite's Shrine, where five robed worshippers appear (ours): the NPC work in those creation frames 181 ->
  110 ms, frames over 25 ms there 1-2 -> 0-1. Installed at start-up with the version.dll route; needs
  `NpcCreationPacing`. New key `ClothBuildDefer` (1; 0 = off).
- **The world appears sooner after a door, a city gate or a fast travel** (`StreamBehindLoadingScreen`, on; pull
  request #34 by Mishu117, thank you): during a transition the game empties its texture memory, and once the new area
  has loaded it held the last loading-screen image until that area's textures were streamed back in. They now stream
  in while the loading screen is still idling (the same pool size set back with the same call, earlier, and the
  streaming update the game's own wait runs first), so that wait is mostly over when the loading screen ends. The game's
  own wait still runs, so the first picture is the fully textured one (a texture not drawn for half a second gets no mip
  fade in the engine, so textures streamed earlier come in as the game's own wait brings them), and the world does not
  run longer than before. Their measurements: pull request #34. Ours (our PC, small profile (854x480), Cheydinhal inn
  door, switched live A B B A A B: the fade-in's texture wait 0.3-1.9 ms with it against 99-710 ms without; the
  loading screen a little shorter at every transition (arriving outside 6325 -> 5977 ms, entering the inn 89 ms
  shorter, leaving it 4402 -> 3949 ms); hitch time after the exit -29 %; the end pictures within the run-to-run
  difference of two runs without it; 2.1-2.7 ms more main-thread work per loading-screen frame, behind the loading
  screen). New key `StreamBehindLoadingScreen` (1). Our
  review change: the hooks only the optional `UnfreezeBehindLoadingScreen` needs are installed only when it is on.
- **HDR autosaves: the long frame taken off the main thread** (`SaveThumbnailAsync`; pull request #33 by Mishu117, thank
  you): with HDR output
  the game reads the save's picture a second way (as high-precision colour, then converted on the main thread), which
  the takeover did not cover, so every autosave in HDR still stopped the game's main thread. That read is now copied and
  converted off the main thread too, with tables built from the game's own conversion (the self-test runs the game's
  converter and quantiser on every 10-bit value and 8,192 random pixels: identical). The gain in HDR is his
  measurement (pull request #33): our benchmark game runs hidden in SDR, where we checked that nothing changes.
- **`ClothConfigCache`: a cheaper identical check.** The byte-for-byte comparison is unchanged; the data it reads is now
  fetched ahead in one pass instead of one cache miss after another, so the check takes about 28 % less time (ours;
  what is skipped is exactly what was skipped before).
- **Changed: less memory kept on handhelds and PCs with integrated graphics** (`SharedMemoryGpu`, 2; after a report of
  hard freezes on a ROG Ally by solir2, thank you; **whose bug that freeze is, ours or also the game's, is not known
  yet**): on graphics without memory of their own (integrated graphics, APUs, handhelds such as the ROG Ally, Legion Go
  or Steam Deck) the graphics use the PC's RAM, and several of our fixes keep memory on purpose to avoid re-allocation
  stutter (upload memory, spare buffer and list capacity: a few hundred MB, up to about 0.5 GB). On a 16 GB handheld,
  where the game already uses nearly all of the RAM, that memory is missing for the game and Windows, and our memory
  safety net looked at video memory, which on such a PC does not show RAM running out. The DLL now asks the game's
  graphics at start-up whether they use system RAM; if so, and the PC runs Windows itself (not Proton, CrossOver or Wine:
  Steam Deck and Mac players are unaffected, nothing changes there) with less than 20 GB of RAM (16 GB handhelds such
  as the ROG Ally, Legion Go or MSI Claw; the 24 GB ROG Xbox Ally X, where players report the fixes working well, and
  PCs with 20 GB or more keep everything; `SharedMemoryGpu=1` turns it on there, for example if a 24 GB handheld
  freezes), `UploadMemoryKeep`, `LumenKeepArrayCapacity`, `GpuSceneKeepCapacity`,
  `RtSceneBufferKeep` and `OsPageCache` behave as the game does, the automatic `RdgParallelTranslate` stays off, and
  `CommandAllocatorTrim` hands spare command memory back after every load (less than the game keeps). The log says what
  was found and why (`[mem] the game's GPU memory: ... UMA yes, Wine no, RAM 16.0 GB installed: SharedMemoryGpu=2
  (automatic) applies`). Nothing you see changes; on such PCs the travel stutter those fixes remove comes back, the
  other fixes stay. New key `SharedMemoryGpu` (2 = automatic; 1 = always; 0 = never, as on a graphics card with its own
  memory). Not tested on a handheld yet.

### Game bug fixes
- **Our bug fixed: a rare start-up crash in `PsoPrecompileFast`'s driver-thread check** (our bug since 1.2.0-beta, both
  the version.dll and the OBSE64 route; found and fixed in pull request #33 by Mishu117): the cold-cache guard found the
  driver's compile threads with a Windows thread snapshot, which maps memory once for every thread on the PC. The game's
  built-in web browser (CEF) hooks that call while it starts, and a call at the wrong moment jumped to address 0 (the
  monitor thread in the crash report). The OBSE64 route's look-up of the game's main thread used the same kind of
  snapshot (since 1.0.0-beta, before the game's code starts). Both now list the threads with one
  `NtQuerySystemInformation` call, which maps nothing; the same threads are found. This may also explain some start-up
  failures reported since 1.2.0, on both routes.
- **Game bug fixed: the shader screen after a driver update** (`ShaderScreenAfterDriverChange`, on; pull request #33 by
  Mishu117): the game waits for its shader building only on its very first start, so after a new graphics driver it
  builds everything while you play. Now a changed card or driver brings back the game's own first-start shader screen,
  at the engine's fast pace (a few minutes once, after a driver update); your settings are kept, and the first start
  with the fix only notes the card. Their measurements: pull request #33. New key `ShaderScreenAfterDriverChange` (1). It
  notes the card in a new small file, `OblivionPerfFix-gpu.txt`, next to the DLL. Our review change: the card is also
  recorded when the main menu is reached with no precompile running. version.dll route only. Good to know (stock
  behaviour, with or without the fix): after a graphics driver update the first game session also rebuilds the
  driver's own shader cache, so expect higher CPU and memory use and lower fps for its first minutes; once you restart
  the game, sessions run as before.
- **Game bug fixed: "Show VRAM" showed 0/0** (`VramCounterFix`, on; pull request #33 by Mishu117): the counter reads two
  numbers the engine never fills in, so it said "VRAM: 0/0" on every PC. When both are 0 it now shows the game's video
  memory use and the budget Windows gives it, from the DXGI reading the DLL already makes once a second. New key
  `VramCounterFix` (1).
- **Game bug fixed: the real resolution of wide monitors** (`MonitorNativeFromWindows`, on; pull request #35 by
  Mishu117, thank you): monitors wider than 4095 pixels can name a smaller resolution first in their EDID (an Alienware
  AW3926QW says 3440x1440 for its 5120x2160), and the game took that as native: borderless showed it, and fullscreen
  listed only resolutions of exactly its shape. The native resolution now comes from Windows' preferred mode. New key
  `MonitorNativeFromWindows` (1). Start-up only.
- **New, off: every fullscreen resolution** (`FullscreenAllResolutions`, **0**; pull request #35): the fullscreen list
  shows every mode Windows offers (other shapes, and modes above native such as DSR/VSR). Off by default because
  `MonitorNativeFromWindows` already fixes the wide-monitor bug; this only adds choices. Start-up only.
- **Game bug fixed: bow sneak attacks at 1x** (`BowSneakAttackFix`, on; pull request #35 by Mishu117): both engines check
  where a player's arrow lands; the new one uses the bow's sneak multiplier, the old one always 1x, and whichever sees
  the hit first wins (sometimes both: the target is hit twice). With 1 each arrow hits once, with the sneak multiplier.
  It changes damage, back to what the game intends; 0 = the game's behaviour. New key `BowSneakAttackFix` (1).
- **Game bug fixed: magenta specks on skin** (`SeparableSkinAbove4K`, on; pull request #35 by Mishu117): with Effects
  Quality Ultra and a render wider than 3840 pixels (an ultrawide at DLAA or FSR Native AA), sunlit skin and cloth edges
  show glowing magenta specks (a game bug, also without this DLL). With 1 skin scattering uses the engine's separable
  method (`r.SSS.Burley.Quality 0`) while the render is that wide, which shades skin a little differently; at 3840 or
  less nothing changes. New key `SeparableSkinAbove4K` (1). Live.
- **New, off: autosaves that follow the menu** (`AutosaveFollowsMenu`, **0**; pull request #35 by Mishu117): with all four
  autosave options of the Gameplay menu off, the game still autosaves after every level-up and when a quest's script
  asks for a save, two autosaves the menu has no option for. With 1 they follow the menu too. Off by default because it
  also takes away those two automatic saves, which you may want to go back to.

### Optional tweaks (all off by default)
Switches that may change the look or how the game plays, on purpose: not speed-ups and not game-bug fixes; switch one on
only if you want its change. From pull requests #34 and #36 by Mishu117, thank you:
- `UnfreezeBehindLoadingScreen` (+ `UnfreezeBehindLoadingScreenFastTravel`): exits, city gates and fast travel work
  like entering an interior: the world is unfrozen and drawn behind the loading screen for N ms (e.g. 500-1000) before
  the fade-in, so your character already stands normally when the picture comes in. The loading screen is that much
  longer and the world runs that long unseen. Takes a restart to switch on.
- `FadeVtFlushSkip`: 1.5 s into every fade-in the game empties its streamed ("virtual") texture cache (`r.VT.Flush`),
  so walls and roofs go blurry and reload in view; with 1 that flush is skipped. Why the game flushes is not known.
- `VtStreamingUploads`: streamed ("virtual") texture pages uploaded per frame (the game's 4); e.g. 64 makes walls
  reach full detail sooner after stepping outdoors, for more upload work per frame.
- `HdrGamma22`: in HDR the tone curve is refitted so darks and mid-tones match the SDR picture on a monitor
  (gamma 2.2); nothing changes in SDR.
- `HdrMenuBackground`, `HdrSaveThumbnail`: in HDR10 the menu's background and a save's thumbnail hold PQ values that
  the UI shows as colour (grey, washed out); with 1 they are converted to the brightness the world had. Take a restart
  to switch on.
- `HdrMenuRows`: an HDR section on the PC Graphics page (HDR, Peak Brightness, Paper White, Black Floor, Mid-Tone),
  made from the game's own rows and saved like them; with HDR on the saved peak brightness is also used from the start
  (the game used 1000 nits after every launch until the value was changed). Our review changes: the settings save is
  found where the game keeps it (also when Documents is redirected, e.g. to OneDrive), and it is written only after the
  game has written it itself.
- `HudAspectRow`: a "HUD Aspect Ratio" row (Wide, 4:3, 16:9, 21:9, 32:9) that keeps the HUD in a centred area on wide
  screens.
- `DlssRayReconstruction`: a "DLSS - Ray Reconstruction" row (a ray-tracing denoiser mode the game's DLSS plugin has but
  never offers); NVIDIA only, needs nvngx_dlssd.dll (not included).

### Other
- **New diagnostic** `DoorDiag` (off, not in the shipped ini; pull request #34): per transition, the loading-screen
  timeline, each texture stream-all's wait and render-target pool misses, in the log.
- Version 1.2.4 in the DLL's version resource and the OBSE64 plugin version.
- **Benchmark (our bug in the benchmark, not in the fix):** after a graphics driver update the benchmark's first game start
  shows the game's shader screen (`ShaderScreenAfterDriverChange`), and the runner took the still start-up for a hang
  and restarted the game. It now waits for the screen (at most 6 minutes from the launch), and the in-game mod starts
  its per-frame driver once the screen is gone; after a fresh start the runner also waits (up to 90 s) until that
  driver runs before the first scene, and its watchdog notes now appear in the run output and `result.json`.

## 1.2.3-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Thanks to MitochondriaOverlords for issue #5,
to mkusm for pull request #25, to cgisquet for pull request #19, to Hexaae for issue #27, and to everyone who reported
results and problems. Numbers below: our test PC (Ryzen 7 5800X, RX 9070 XT), 4K, FSR Performance, frame generation on,
frame rate capped at 60, unless a line says otherwise; the scenes are public (`bench/scenarios/`).

- **New: horses no longer slow the game's main thread** (`PhysAnimNoEmptyLock`, `RigTraceReuse`, both on; improvements,
  not bug fixes). Near horses (the corral at Brindle Home, west of the Imperial City) the game's main thread was slower
  than anywhere else nearby, for two reasons. Every character, creature and horse has a physical-animation part that the
  game updated every frame under the physics world's exclusive lock although it had nothing to move: that update is now
  skipped when there is nothing to move (the skipped code changes nothing). And a horse checks the ground about 106
  times a frame, 9 in 10 of them exact repeats of a check it made microseconds earlier in the same animation step: such a
  repeat now gets the earlier answer (it could only differ by a split-second race between threads that the game leaves
  to chance; in 2.6 million checked repeats, standing, riding and with a fight among the horses, it never did;
  `RigTraceReuse=2` checks instead of reusing). Together, at the corral (`playlog-spots`, scene `brindle-corral-hold`):
  the main thread's work per frame 10.6 -> 9.2 ms, the time over the 16.7 ms frame budget 87 % lower. Installed at start-up with the version.dll route; with OBSE64 they are not
  available and the log says so. New keys `PhysAnimNoEmptyLock` (1) and `RigTraceReuse` (1; 2 = check only; 0 = off).
- **New: collision checks no longer go through a list of the whole map first** (`ChaosMaxPayloadSize`, 10000000; an
  improvement, not a bug fix). Every collision check (walking, sight lines, horses' ground checks, falling objects) first
  went through about 730 very large shapes spread over the whole map (most of them 1.6 km tall columns), one by one,
  before looking at what is nearby: the engine keeps shapes over 1 km (`p.MaxPayloadSize`, 100000 cm) out of its search
  tree. The fix raises that setting at start-up, so a check tests about 14 shapes instead of 385. Every check finds the
  same objects; only the order in which they are looked at changes, which could settle an exact tie differently (the
  tree's shape already varies in the game). The main thread's tick work per frame at the Skingrad forest (`skingrad-spots`,
  `sk-d`) 9.7 -> 8.5 ms and at Vilverin (`ic-spots`, `ic-vilverin-pass`) 8.8 -> 7.6 ms; the time over 16.7 ms 50 % and
  32 % lower. No added hitch at doors. Both routes, also OBSE64. A `p.MaxPayloadSize` line in your Engine.ini wins. New
  key `ChaosMaxPayloadSize` (10000000; 0 = the game's value).
- **Changed: an area's set-up no longer pulls waiting characters' clothes into one frame** (`NpcCreationPacing`,
  `PacingLeanFlowDrain`, on; pull request #25 by mkusm, thanks; an improvement, not a bug fix): when a newly loaded
  area's set-up has waited its three frames for far-away characters, their creation runs first, as before, but their
  clothes, hair and body steps now stay paced instead of all running in that frame. At the Imperial City Waterfront
  (`ic-spots`, `ic-waterfront-pass`) that frame was shorter in our tests; over whole passes within the noise.
  New key `PacingLeanFlowDrain` (1; 0 = as before).
- **The DLL now carries version information** (issue #27, thanks to Hexaae): Explorer's Properties > Details shows the
  product name, version (1.2.3-beta) and copyright, so you can check which build is installed as `version.dll` or in
  `OBSE\Plugins`. The log's first line says `1.2.3-beta` too.

- **Game bug fixed: a bright flash when opening the menu** (`MenuOpenFlashFix`, on; issue #5, thanks to
  MitochondriaOverlords; happens without OblivionPerfFix too): when you opened the pause menu, inventory or map after a
  while without one, one frame could show a bright, washed-out view of a far-away landscape behind the menu. The menu's
  background is a small scene far outside the world, filmed by its own camera. On the frame the menu opens, the
  engine's visibility check (occlusion culling) still judges that scene from your old camera, and on the next frame it
  hides the scene's walls and backdrop, so the world around it shows through. That one opening frame is now drawn
  without occlusion culling, which is switched back on right after; the frame looks the same (only things hidden behind
  others are drawn and then covered), it is one longer frame at menu open, and the menu opens straight onto its normal
  background. In our tests the wrong frame went from every time to never. Installed at start-up with the version.dll
  route; with OBSE64 it is not available and the log says so. New key `MenuOpenFlashFix` (1; 0 = the game's way).
- **Changed: far characters still invisible in their fade-in count as out of sight** (`NpcCreationPacing`; not a bug
  fix): every character that appears fades in, and for its first part it cannot be seen at all. The pacing builds
  far-away characters a piece per frame only while they are out of sight, and its "seen" test counted a character as
  seen as soon as the engine drew it, even fully faded out (and, behind trees or buildings, only drawn because the
  engine had not yet learnt that it is hidden). Such characters are now treated as out of sight until they become
  visible, so a crowd appearing far away (the worshippers at a shrine on the Bruma night route) no longer builds all at
  once. On that route about 28 % less of the frame-time jitter from building characters (4K, FSR Performance, frame
  generation, RX 9070 XT); no change at the Imperial City Waterfront, and no frame in which a waiting character was
  visible. Hidden key `PacingFadeAware` (1; 0 = the 1.2.2 test).
- **Benchmark: copies of the game outside Steam** (pull request #19 by cgisquet, thanks): with `$env:OBLIVION_GAME_DIR`
  set to a game folder that has no Steam library the benchmark starts the game's exe directly; a Steam install keeps
  its Steam launch (we fixed one detail: Steam keeps `steam_api64.dll` under `Engine\Binaries\ThirdParty\Steamworks\`,
  not next to the exe). PresentMon's permission (administrator or *Performance Log Users*) is now checked before a run,
  with the command that fixes it, instead of showing up later as "PresentMon got no frames".
- **New diagnostic: the tick split** (`HitchLedgerTickSplit`, off): with `HitchLedger=1` it times the game's main-thread
  updates by what they update (characters, horses, their animation and physics parts, timers) and writes them every 2 s
  to `OblivionPerfFix-ticksplit.csv` (about 0.3 MB a minute); `tools/tick_split.py` ranks it. It helped us confirm where
  the horses' time went, and it is there for anyone who wants to find what makes a place slow. Nothing is installed while it is
  0 at start-up; when on, well under a microsecond per update. Only with the version.dll install (with OBSE64 it stays
  off); `tools/tick_split.py` is in the GitHub repository, not in the mod's zips.
- **Benchmark:** three mini-scenarios are public, so the numbers above can be measured again: `ic-spots` (the Imperial
  City flight's hitch spots), `skingrad-spots` (the Skingrad forest's) and `playlog-spots` (the Brindle Home corral and
  three cell crossings).
- **Building from source:** `build.ps1` compiles at below-normal priority and refuses to build while Oblivion
  Remastered is running (a compile next to the game made it stutter in our tests); `-WaitForGame` waits until it is
  closed, `-IgnoreRunningGame` builds anyway.

## 1.2.2-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Thanks to mkusm for pull requests #20 and #21,
to luisAzcuaga for pull request #11, to hexaae for the frame-rate report and ScorpioKing for a similar one, and to
everyone who reported results and problems.

- **Our bug fixed (since 1.2.0-beta): a much lower frame rate with `FrameRateLimitAtStart` on** (reported by hexaae with
  NVIDIA DLSS frame generation; thanks also to ScorpioKing for a similar report). With DLSS frame generation the game
  switches NVIDIA Reflex on, and the frame-rate limit we put back then goes to Reflex's own frame limiter instead of the
  game's usual wait: a path we could not test on our AMD PC. The key now acts only with FSR frame generation on AMD and
  Intel graphics cards (the case we measured: the saved limit in effect from the start, as before); with DLSS frame
  generation, and on NVIDIA cards (where the game can turn Reflex on), it leaves the limit to the game, as without the
  mod, and the log says so. No change to the key's name or default.
- **New: fewer GPU spikes where many objects appear at once with ray tracing on** (`RayTracingBuildBatch`, on; an
  improvement, not a bug fix; pull request #21 by mkusm, thanks): the game built each newly loaded object's ray-tracing
  structure on its own, one after another, about a quarter of a millisecond each; where 100-150 arrive together (the
  climb above the Niben on the Imperial City flight) that frame took 30-40 ms longer on the graphics card. They are now
  built together at the start of that same frame, before anything uses them; the picture is the same. Those frames'
  graphics card time on the Imperial City flight: 32-67 -> 19-24 ms (4K, DLSS Performance, RTX 4090); at a Skingrad
  forest spot with 134 new objects 44 -> 15-16 ms (4K, FSR Performance, frame generation, RX 9070 XT). Installed at
  start-up with the version.dll route. During loading screens the builds are made in parts of at most 64 MiB of build
  memory. New key `RayTracingBuildBatch` (1; 0 = off).
- **Game bug fixed: the game stopping in big fights behind a "Havok picks" box** (`HavokPickWarningGuard`, on; happens
  without OblivionPerfFix too; pull request #11 by luisAzcuaga, thanks): in fights with many characters the game's old
  engine can pop up a leftover debug message, "42 Havok picks (6 path, 36 LOS, 0 ViewCaster) used this frame.", on its
  own thread. The whole game then stands still, often behind its own window, until someone finds and closes the box
  (in our own battle tests it stopped 3 of about 14 runs on one day). The box only reports that the engine skipped some sight and path
  checks that frame, which it does with or without the box, so the message now goes to the log instead and the game
  keeps running. Nothing else changes: the engine's limit on those checks (`iMaxPicks` in Oblivion.ini) is left alone.
  New key `HavokPickWarningGuard` (1; 0 = the box as before).
- **Changed: frame pacing with frame generation on the newest AMD drivers** (`FrameGenPacingTuning`; not a bug fix):
  recent Adrenalin drivers (26.10.x) can run frame generation's swap chain, the part that decides when each frame is
  shown, inside the driver. AMD's recommended setting that the fix applies (Tuning Set B) made the shown frames less even
  there in our tests (about twice as many gaps over 25 ms, 40 % more frame-to-frame timing error on the Imperial City
  flight), while the driver's own pacing kept them even. `FrameGenPacingTuning=1` (the default) now sets Set B only on
  AMD's own FSR files' swap chain and leaves the driver's swap chain at its own pacing; the log says which. New value 3 =
  Set B everywhere (what 1 did up to 1.2.1). Only when frames are shown changes, not what is drawn.
- **Benchmark kit:** the report's "Frame cap" and "Stock" lines no longer claim that both sides ran at your saved cap
  (issue #23, thanks to brad1138): with no cap in effect they now say it can be either no limit saved or the game's
  start-up bug, and that `FrameRateLimitAtStart` applies it only with FSR frame generation.
- **Benchmark:** stack timelines are public: `tools/Sample-Timeline.ps1` with its two samplers and the reader
  `tools/Analyze-Hitch.ps1`, so `Run-Benchmark.ps1 -Stacks` works outside our lab (promised in issue #18; how to use it in
  `docs/benchmark.md`). Two new scenarios from pull request #21: `showcase-climb` (the Imperial City flight's climb,
  28 s) and `water-visual` (image check along the Niben).
- **Self-test:** builds with Windows SDKs before 10.0.26100 (10.0.22621 and older), which do not declare
  `ID3D12DeviceRemovedExtendedDataSettings2`; the crash-report check's DRED set-up is then skipped with a `SKIP` line
  and the rest of that check runs as before (pull request #20 by mkusm, thanks). No change to the fix itself.

## 1.2.1-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Thanks to luisAzcuaga for pull requests #6-#8,
and to everyone who reported results and problems.

- **New: a switch for the log file** (`[General] LogFile`, 1 = as before; requested in issue #4): `LogFile=0` writes no
  `OblivionPerfFix.log`. Nothing is created, renamed or deleted at start-up, and logs from earlier sessions are left
  alone. The one exception is a GPU crash ("GPU crashed or D3D device removed"): the log is then created and holds just
  the crash report, so a crash still leaves what we need to look into it. Read at start-up only. The log's size caps are
  unchanged (8 MB per file, the last two sessions kept, 24 MB at most).
- **Fixed: game bug, freezes and "GameThread timed out waiting for RenderThread" crashes, mostly after a driver update
  or on a new install, and on 4-core CPUs** (`TaskWaitDeadlockGuard=1`, `PsoCompileThreadPool=-1`, both on; also without
  the mod). (1) The engine's task threads could all end up waiting for wake-up calls that nobody was left to send; after
  2 minutes the game ended itself. It happens with nothing in the driver's shader cache, and on 4-core CPUs also with
  everything cached (the stock game froze at the first teleport). With `TaskWaitDeadlockGuard=1` a waiting task thread is
  also woken by the helper thread that covers for it. (2) With nothing in the driver's cache, every task thread was busy
  preparing graphics pipelines and loading waited behind them: on 6 cores the first teleport froze for 30 s and more, on
  4 cores the game did not get into the world. With `PsoCompileThreadPool=-1` they are prepared on the engine's own
  pipeline thread pool instead (read at start-up only, and used only together with `TaskWaitDeadlockGuard=1`: the pool
  alone can run into the first freeze). Same picture, same play. Not installed when the mod is loaded as an OBSE64
  plugin (too late at that point; the log says so). Tested on AMD (RX 9070 XT) with 4, 6 and 8 cores; untested on
  NVIDIA.
- **New: less waiting for physics when an area unloads** (`PhysicsDestroyBatch`, on; an improvement on the stock game's
  own behaviour, not a bug fix): when the cells behind you unload, the physics step takes up to 2,500 collision bodies
  apart in one frame while the main thread waits. Their leftover objects are now deleted on a helper thread during the
  step, and the physics lists' indexes are rebuilt once instead of after every body; the physics world afterwards is the
  same. About 45 % less time per removed body; on the Imperial City flight at 4K with frame generation and a 60 fps cap,
  the physics part of slow frames is about 30 % smaller (the stone bridge's worst frame 41 -> 32 ms). New key
  `PhysicsDestroyBatch` (3; 0 = off).
- **Our bug fixed: a rare crash after video memory was tidied** (`CommandAllocatorTrim`; caused by 0.17.0 to 1.1.0-beta,
  not by the game): when video memory was tight, the fix that gives spare GPU command memory back could, in a rare
  timing, hand the game a block that was already in use. That could crash the game (an access violation, or a graphics
  error when the game reused the block for a second batch of copy work). Each block's place is now decided before any
  of them is handed back, and if anything goes wrong the trim stays off until the game is restarted. How much memory it
  gives back is unchanged.
- **Our bug fixed: menus lagged for a few minutes after a graphics driver update** (`PsoPrecompileFast`; caused by
  0.30.0 to 1.1.0-beta, not by the game): the fix ran the game's start-up shader build at full speed whenever a menu was
  open, including the inventory, map and dialogue while playing. After a driver update that build takes several
  minutes, so those menus lagged (reported after NVIDIA 621.01). Menus opened while playing now keep the game's own
  pace; start-up, the main menu and loading screens stay fast. New key `PsoPrecompileFastInGameMenus` (0; 1 = as before).
- **Our bug fixed: a slow main menu, and long or frozen loading screens, on a new install or after a graphics driver
  update** (`PsoPrecompileFast`; caused by 0.30.0 to 1.1.0-beta, not by the game): the fast shader build used the engine's
  full fast pace, which made the main menu stutter for its first seconds even normally (frames up to 30 ms and more,
  "700 -> 15 fps" on slower PCs). When the graphics driver has no shader cache yet (a new install, a driver update) the
  driver has to compile everything for real, and pushing it faster only queued work in front of what the game needed:
  the main menu lagged and the first doors took up to a minute or froze. Now the main menu gets a small, fixed share of
  each frame (smooth while the build runs; it still finishes about three times sooner than without the fix), and as
  soon as the build turns out to be slow (an empty driver cache) the game's own pace is kept until it ends, as without
  the fix. New keys `PsoPrecompileFastBudgetMs` (4; 16 = as before) and `PsoPrecompileColdQueue` (1000; 0 = none of these checks, as before).
- **New: robed characters dressed more cheaply** (`ClothRegisterLite`, on; an improvement on the stock game's own
  behaviour, not a bug fix): when a character puts on a robe, tabard or cape, the game built its cloth simulation up to
  three times in a row and threw all but the last build away. The builds that are thrown away are now made without
  their most expensive part (the cloth's constraint rules), and the one that stays gets those rules added from the same
  values, so it ends up exactly as the game builds it. The cloth looks and moves the same. New key `ClothRegisterLite`
  (3; 0 = off).
- **New: a new character's animation rigs set up with less repeated work** (`RigVmHashMemo`, `RigLogicMapCache`, both
  on; an improvement, not a bug fix): each rig worked out the same checksum of its animation program four times, and
  the face rig built every name in its face data as text again before looking it up on the skeleton. The checksum is
  now remembered for exactly the same program, and the face rig reuses the names the game made for the same face data
  (every lookup is still made on the new skeleton). Same results as the game's. New keys `RigVmHashMemo` (1) and
  `RigLogicMapCache` (1; 0 = off).
- **New: a character's physics bodies made under one lock** (`NpcBodiesOneLock`, on; an improvement, not a bug fix): a
  new person's physics bodies and joints (about 37) each took the physics world's lock on their own, and the main thread
  waited behind other threads every time. The lock is now taken once for all of them; the same bodies and joints are
  made in the same order. New key `NpcBodiesOneLock` (1; 0 = off). Together with the two entries above this makes
  creating characters cheaper where many appear at once (towns, shrines, chapels); measured on routes that are not in
  the public benchmark yet, so no numbers here.
- **New: fewer ray tracing freezes when video memory is nearly full** (`RtSceneBufferKeep`, on; an improvement, not a
  bug fix): with ray tracing on, the graphics card's list of the ray-traced scene moved to a smaller block of video
  memory whenever it needed less than half of its block, and to a bigger one again when it grew back, at the same
  places on every ride. At 4K with video memory nearly full, each new block could freeze the game for a fraction of a
  second while Windows made room. The block is now kept when it is big enough (at most the largest size already needed
  in the session); it still grows as before, and the picture is the same. New key `RtSceneBufferKeep` (1; 0 = off).
- **New: a guard against a rare "UObjectArray.cpp:234" crash** (`ObjectReplaceCrashGuard`, on): the game could stop with
  "LowLevelFatalError UObjectArray.cpp:234 Attempting to add ... but another object exists at that index" when its AI
  made a helper object again in the place of an old one with the same name. The guard clears the old object's entry the
  way the engine itself does in every other case, and writes a line to the log; nothing else changes. Most likely a
  **game bug**: it happens in the engine's own code with none of ours involved, but both crashes we know of were on PCs
  with OblivionPerfFix installed, so a cause on our side is not ruled out. New key `ObjectReplaceCrashGuard` (1; 0 = off).
- **Game bug fixed: the saved frame-rate cap did nothing after a start with frame generation on**
  (`FrameRateLimitAtStart`, on; also without the mod): with frame generation on, the Frame Rate Limit saved in the
  Graphics settings was not in effect after the game started. The game ran uncapped although the settings page showed
  the limit, until that page was opened. The fix applies the saved limit once at start-up, as opening the page does;
  later changes in the settings are left to the game. Works on both routes (version.dll and OBSE64). New key
  `FrameRateLimitAtStart` (1; 0 = off).
- **Our bug fixed: a freeze past the Talos bridge** (`NaniteInitialRootPages`, on; in effect caused by 1.0.0-beta to
  1.1.0-beta): the first time a session needs more room for Nanite's detailed geometry, the engine makes a new, bigger
  block of video memory and copies the old one over in one frame. On the Imperial City flight that is always just past
  the Talos bridge. The stock game takes that step too, but the video memory our earlier fixes keep made it wait for
  Windows to make room: at 4K with video memory nearly full it froze the game for up to about 1.7 seconds (the stock
  game's worst frame there: about 0.3 s).
  The block now starts at that bigger size (the engine's own setting `r.Nanite.Streaming.NumInitialRootPages`, 2048 ->
  3072; a line in your own Engine.ini still wins), so the step is never taken. It costs 32 MB of video memory from the
  first area on, the size a session reaches anyway at the bridge. Same picture. Works on both routes. New key
  `NaniteInitialRootPages` (3072; 0 = the game's size).
- **New: shorter render-thread waits near lakes and rivers** (`WaterCaptureFsrSkip`, `WaterCaptureNoRhiFlush`,
  `WaterCaptureNoOcclusionWait`, `WaterCaptureFastMeshScan`, all on; an improvement, not a bug fix): whenever an area
  streams in or out next to a lake or river, the game redraws that water's small "water info" picture with three extra
  renders, and the frame often waited for them. Inside those renders, FSR no longer re-creates its full-screen copy,
  the render thread no longer waits for the graphics driver thread or for visibility results these renders never read,
  and the few water meshes are found from the scene's compact id list instead of by looking through every object. The
  water pictures come out bit for bit the same. On the Imperial City flight at 4K with frame generation and a 60 fps
  cap, the frames that waited for the render thread lost about half of their time over 16.7 ms, and frames of 33 ms or
  more went from 67 / 37 to 37 / 28 per flight. Installed at start-up with the version.dll route (they stay off on the
  OBSE64 route). New keys, each 1 (0 = off).
- **New: navigation pieces fitted together with less searching** (`NavLinkFast`, on; an improvement, not a bug fix):
  when a piece of the navigation map streams in, the game links its tiles to the tiles around it in one frame, and
  looked through every polygon of every neighbouring tile, also where two tiles share no border at all. It now skips
  the pairs that cannot be linked and looks only at the polygons on the shared border; the game's own code makes every
  link, so the links are exactly the same. A small gain on roads where much streams in; measured on routes that are
  not in the public benchmark yet, so no numbers here. Installed at start-up with the version.dll route. New key
  `NavLinkFast` (1; 0 = off).
- **New: shorter save hitches** (`SaveBytesBulk`, `SaveThumbnailAsync`, `SaveRefIdIndex`, on; improvements, not bug
  fixes): a quicksave or autosave no longer stops the game while the save's picture is copied back from the graphics
  card (it is copied in the background and handed to the save a few frames later), the list of saves is written in one
  piece instead of byte by byte, and the old engine's part of the save finds object references through an index instead
  of reading a list from the start each time. Saves hold exactly the same bytes and pictures. With all three, a
  quicksave's frame at 4K with frame generation and a 60 fps cap went from about 110 ms plus a second slow frame to
  about 28 ms. Installed at start-up with the version.dll route (they stay off on the OBSE64 route). New keys, each 1
  (0 = off).
- **Benchmark kit:** a fourth release file, `OblivionPerfFix-<version>-Benchmark.zip`, for checking the fix on your own
  PC without Build Tools, git or Python: extract it, double-click `Benchmark.cmd` (the Imperial City flight straight away,
  stock vs fix, at your own settings, on screen and with your sound so you can see and feel the difference, about 15-20
  minutes, then the report; don't touch the mouse or keyboard or switch windows meanwhile: the report marks runs where
  the game was not in front "not comparable"). `Benchmark-Hidden.cmd` runs the same hidden and muted, to keep using the
  PC. `Check-GPU.cmd` (new scene `gpu-check`: the pond by Fort Doublecross in the rain) says whether your graphics card
  or your CPU is the limit. It installs this version of the fix only after asking, backing up what it replaces and
  keeping your ini values. Built, checksummed, attested and VirusTotal-scanned like the fix zips.
- **UE4SS: the official build.** The benchmark now uses the official UE4SS experimental build 1181 or newer (it has the
  Lua memory-leak fix we contributed upstream, PR #1452), downloaded from the UE4SS project; the report records its build
  and SHA-256 ("tested build" for 1181). Our own UE4SS build (`bench-tools-v1`, `tools/ue4ss-build/`) is retired.
- **Benchmark:** each run can wait at the main menu until the game's start-up shader precompile is done
  (`-MenuPsoWait`), so stock and fix runs start flying in the same state with no warm-up scene. Reports at your own
  settings list them.
- **Benchmark:** `-Profile user` now runs with your own settings as they are (like `own`). The fixed 4K settings it used
  before (Shadows High, the rest Ultra, 60 fps cap before frame generation) are now `-Profile native-cap60`, which the
  README's 4K numbers use.
- Self-test: the `PhysicsInternalFlushParallel` overlap check no longer fails when the freshly created helper thread
  is scheduled more than 5 ms late (2 of 6 runs on a 20-thread PC); the simulated FlushAsync now lasts until the
  helper has started. No change to the fix itself (PR #6).
- Benchmark: `result.json` recorded the previous run's `OblivionPerfFix.ini` when that run's game was still parked
  (a "fix" run's record showed every switch at 0, as in issue #2's attachment); the ini is now read after the passes,
  with this run's settings in place. The measurement itself was right (PR #7).
- Benchmark: `Bench-Report.ps1` left "Fix version" blank when the first run had no fix-log excerpt; it now looks at
  every fix run, then at the installed fix's own log, and says "unknown" otherwise. The log is also found when the fix
  runs as an OBSE64 plugin (`OBSE\Plugins`) (PR #7).
- Benchmark: the profile's ray-tracing switches get 60 s for the game's answer instead of 8 s. The first time a PC
  enabled hardware ray tracing (fresh install, Radeon RX 9070) the game took 11 s to apply it, and the run ended at
  the main menu with "no answer ... within 8000 ms" (PR #7).
- Benchmark: `Bench-Report.ps1` keeps each run's runner output as `runner.log` in the run's folder (it was discarded;
  a warning such as "chapel-door/enter: no arrival detected" could not be traced afterwards) (PR #7).
- Benchmark: the `chapel-door` scene (cheydinhal, full, transitions) never entered the chapel ("no arrival detected",
  90 s arrival in issue #2's report and on two more PCs): from `chapel-square`'s heading the Activate ray met the
  porch column. The scene now starts from its own `chapel-door` spot, the same place turned to face the door. Benchmark
  mod: `flytest doors [radius]` lists the door refs around the player with the heading to each (PR #8).
- README: reordered (Results, Install, What it does, then Check it on your PC), clearer that the fix works on any PC,
  how to find graphics settings your card can carry, and the compatibility table from players' reports.

## 1.1.0-beta
For Oblivion Remastered, Steam build 19115871 (Game Pass experimental). Thanks to everyone who reported results on
NVIDIA, Linux and Mac.

- **Characters fading in no longer use extra video memory** (`NpcFadeInNoRebuild`): each character that appears fades in
  over about a second, and the game rebuilt every piece of it for the graphics card on every frame of that fade. Where
  many appear at once, as on Anvil's docks, that briefly took more than a gigabyte of extra video memory and could
  freeze the game for 2-3 seconds. Now only the fade value is sent. Anvil docks at 4K: video memory peak at a dock exit
  13.0 -> 11.3 GB, no freeze, about three times the frame rate in the seconds after stepping out, +22 % fps walking the
  docks. The fade looks the same.
- **Game bug fixed: stretched robes and capes** (`FrozenClothStretchFix`; happens without OblivionPerfFix too): a
  character's robe, tabard or cape could be left stretched into a long strip back to where they had stood. Frozen cloth now moves fully with its wearer when it
  changes detail level.
- **Our bug fixed: clouds vanishing after lightning** (caused by 1.0.0-beta, not by the game; issue #1, thanks to the
  reporter's video and log from the Great Forest):
  after a lightning flash the sky and the cloud layer could go dark for a while and come back, flickering in and out
  through a storm. Our fix had stopped the game from choosing again, every frame, which light lights the sky, so the
  fading lightning light kept that role. While two lights compete for the sky, the fix now leaves them to the game as
  before. A rare case where old cloud values could reach a newly made sun or moon is fixed too.
- **New download for OBSE64 users:** `OblivionPerfFix-1.1.0-beta-OBSE.zip` puts the fix into `OBSE\Plugins`, ready to
  use, for anyone whose `version.dll` is taken by another mod. No renaming needed.
- Updates now also reach Nexus Mods automatically when a release is published.

## 1.0.0-beta
First public release (beta: tested on one PC so far, an AMD Ryzen 7 5800X with a Radeon RX 9070 XT; reports from other
hardware are very welcome). For Oblivion Remastered, Steam build 19115871; the Game Pass build is supported
experimentally.

- **Rendering:** the frame's drawing work is translated on all CPU cores, the bone upload, weather and cloth updates do
  only the work that changed, and the graphics card's scene data for newly streamed areas is written by all helper
  threads. +22-25% fps where the CPU is the limit.
- **Travel:** memory the game kept handing back and asking for again is kept; the physics engine takes in new areas
  over several frames and on helper threads; far-away characters are built a piece per frame; at a cell-row crossing,
  characters' animation data is taken apart on helper threads and the cells behind you are unloaded one per frame;
  navigation-map builds no longer stall the frame. On the Imperial City flight at 4K with frame generation: 72 -> 102
  fps, hitches of 50 ms or more 19.5 -> 4.8 per flight.
- **Doors and start-up:** the new area's physics is prepared behind the loading screen (the first frame after a door
  about half as long); the start-up shader build runs at full speed while you are in menus.
- **Menus:** menu opens about 0.15-0.3 s quicker at 4K.
- **Frame generation:** +22-29% rendered fps with FSR frame generation on; AMD's ML frame generation (FSR 3.1.4 file,
  Radeon RX 9000) gets the camera data it needs and AMD's recommended pacing.
- **Game bugs fixed (crashes and more):** the game's name table and trap code, Unreal Engine's video-memory tidying
  (UE-217692), AMD's frame generation library; FSR and frame generation come back after an alt-tab.
- **Safety:** memory kept on purpose is handed back when Windows runs short; spare GPU command memory is given back when
  video memory gets tight; parallel translation stays off on graphics cards under 9.5 GB; a GPU crash writes a report
  into the log.
