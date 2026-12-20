# How OblivionPerfFix works, in plain words

## The big picture

Oblivion Remastered runs two engines at once. The original 2006 engine still runs the game itself (quests, characters,
cells), and Unreal Engine 5 draws the picture on top. Several jobs in that pipeline run on **a single CPU thread**. When
one of those threads is full, the whole game waits for it. That's why the game can run at 30-40 fps in Cheydinhal while
Task Manager shows the CPU only about 30% busy: one maxed-out thread out of 16 barely shows in the total. And every time
a new part of the world streams in, a burst of work lands on those same threads at once: the hitches you feel while
travelling.

Each fix below does **the same work in a cheaper way**: it skips work whose result would be identical, keeps memory the
game would ask for again a moment later, moves work to threads that would otherwise wait, or uses the engine's own
cheaper path. None of them changes *what* is drawn: no lower settings, no shorter view distance, no simplified
lighting. Two of them change only *when* something happens, in the game's own order: far-away characters you can't see
are built a few frames later (`NpcCreationPacing`), and the cells behind you are unloaded a few frames later
(`CellBufferPacedEvict`).

Every fix has a switch in `OblivionPerfFix.ini` (the name in brackets after each heading), all on by default in 1.0.0-beta, and the
DLL turns a fix off by itself if it can't find the exact code it expects (for example after a game update). The fixes
are grouped by what they help with.

Since 1.2.4 the ini has three parts, and this page follows the same groups:
1. **Performance improvements** (all on): every section below up to "Frame generation", and "Memory safety". Same
   picture, same play.
2. **Game bug fixes** (on, except `AutosaveFollowsMenu` and `FullscreenAllResolutions`): the fixes marked "game bug" in
   any section, and "Crash and bug fixes". The result is not the stock game's: the bug is gone. Set them to 0 to stay
   closer to the stock game; leave the crash and freeze guards on.
3. **Optional tweaks** (all off): the fixes marked "trade-off" or "optional". They may change the look or how the game
   plays, on purpose, and do nothing unless you switch them on.

`RdgParallelTranslate=2` selects automatically (off on cards under 9.5 GB);
`FrameGenPacingTuning=1` selects Tuning Set B (except on Adrenalin's own swap chain, see that section). `HitchLedger` is a diagnostic and is off by default. The evidence for every
measurement below, and the ideas we tested and rejected, are in [research.md](research.md).

The test PC's own play settings are 4K, FSR Performance, frame generation, a 60 fps cap, hardware ray tracing and
Ultra with Shadows High. Individual measurements below state any changes to those settings.

## Rendering: the CPU side of each frame

<a id="boneuploadstores"></a>

### Bone upload (`BoneUploadStores`)

[Evidence](research.md#boneuploadstores).

**The problem.** Every animated character (NPCs, creatures, the player) has a skeleton. Each frame the CPU copies all bone positions into a buffer the graphics card reads. In Cheydinhal that's about 7,200 bones per frame. The copy used a CPU instruction called a *masked store*, which is fine for normal memory. This buffer, though, lives in a special kind of memory meant for sending data to the GPU ("write-combined" memory), and masked stores are extremely slow there.

*Analogy:* a delivery van is meant to leave only when it's full. The masked store makes it drive off with every single parcel.

**What we did.** In every case the game used it, the mask said "write exactly the first 16 bytes". We swapped that instruction for a plain 16-byte write, which is a different instruction that writes the same bytes.

**Why the image can't change.** The GPU receives **byte-for-byte identical data**. Only the way the CPU writes it changed.

**Effect.** This copy was 33% of the render thread's time. After the fix it's 1%.

---

<a id="atmospheredirtyfilter"></a>

### Atmosphere dirty filter (`AtmosphereDirtyFilter`)

[Evidence](research.md#atmospheredirtyfilter).

**The problem.** The game's weather and time-of-day system pushes about 40 settings every frame to the sun, the moon, the fog, the sky and the sky light (brightness, colour, fog density...). After every push it tells Unreal "this object changed, rebuild it", **even when the value is the same as last frame**. That came to about 3,700 rebuild requests per second. Rebuilding the sun is especially expensive: Unreal removes it from the scene and adds it back, and checks it against all ~13,000 objects in view each time.

*Analogy:* repainting a wall every morning because someone asked "is the wall still white?" and the answer was yes.

**What we did.** We skip the weather's "rebuild" request only when two things hold: the weather's write changed nothing (the test up to 2.0.0), and the object's settings still equal a copy we keep of them as they were at its last rebuild. If either fails, the request goes through as before (or, for a light's brightness and colour, the engine's own quick light update carries the new values) and the copy is updated. The settings compared are the object's own declared properties (Unreal lists them for every class): what the weather and other mods can change through the engine's property system. Left out are the engine's bookkeeping for the rebuild itself and the object's place in the world, which reaches the picture through the engine's own transform update. Unreal's own setters already work this way: they ask for a rebuild only when the value actually changes.

Up to 2.0.0 the filter used only the first test. A setting changed in another way (by another mod, for example) then stayed unseen until the weather changed something on that object itself, which while time stands still may not happen. The second test catches such a change at the next request, whoever made it. Because both tests must pass, we never skip a rebuild that 2.0.0 would have made.

**Why the image can't change.** We skip only when the weather's write changed nothing and the object still has the settings it had at its last rebuild, so the skipped rebuild would have produced the same light, fog and sky as the last rebuild; we never skip one that 2.0.0 made. Every real change still triggers a rebuild. Anything we can't be sure of (an object we have no copy of yet, a copy not used for half a second) lets the request through, so a doubt costs an extra rebuild. A class whose property list can't be read safely (after a game update, say) is compared as in 2.0.0, so it is never slower than 2.0.0.

**Effect.** Rebuild requests dropped from ~3,700/s to ~10/s, and the sun stopped being rebuilt every frame. The render thread became about 13-20 percentage points less busy.

---

<a id="atmospherelightfastpath"></a>

### Light updates (`AtmosphereLightFastPath`, `AtmosphereLightCloudPath`)

[Evidence](research.md#atmospherelightfastpath).

**The problem.** `AtmosphereDirtyFilter` only helps when nothing changes. For long stretches of the day, though, the sun's brightness and colour temperature really do change a tiny bit every frame (the sun slowly setting, a weather blend). So the sun was still being torn down and rebuilt every frame for most of the day.

*Analogy:* to dim a lamp, you unplug it, take it apart and put it back together, when there's a dimmer switch right there.

**What we did.** When only brightness, colour temperature, indirect lighting strength or volumetric scattering changed, we call Unreal's own "update colour and brightness" function, the dimmer switch. Unreal's standard light setters use exactly this call for exactly these four values. The light's colour goes the same way: the game's own "set light colour" makes exactly this call too (a thunderstorm tints the sun several times a second). Any other kind of change still takes the full rebuild.

**Why the image can't change.** The new values reach the renderer in the same frame through the official route. We checked with screenshots taken while switching the fix on and off during a sunset: the brightness changes smoothly with no step, and the difference maps show only water ripples and swaying plants.

**Effect.** Full sun rebuilds dropped from ~50/s to 0, and the render thread became another ~11 percentage points less busy.

**The clouds (`AtmosphereLightCloudPath`).** On some routes the weather also moves two cloud settings of the sun and moon a little every few frames: how strongly clouds shade the ground under the sun, and how bright the clouds look in its light (walking down from Echo Mine: ~2,000 changes a minute). Unreal has no dimmer switch for these two, so each change still tore the sun down and rebuilt it, about 9% of the render thread's time there. Every frame, before it draws anything that uses them, the renderer itself writes the sun's other sky values into the sun's render-side copy. The fix now hands it the two new cloud values at that same moment, instead of the rebuild. A moon that is hidden (by day) has no render-side copy at all, so there is nothing to update for it; when it shows again, it is built from the values it has then.

*Why the image can't change.* The renderer gets the same two numbers, before the frame that uses them is drawn (at most one frame earlier than the rebuild would have delivered them). The DLL checks this as it goes: before each change it compares the sun's render-side copy with the values the sun had; on the walk they matched every time (2,021 of 2,021 in one minute at 480p; at the test PC's 4K settings, where the values change every frame, every change too). Values the renderer has not picked up within a quarter of a second (no frame drawn, as behind a loading screen) go the old way, by a rebuild.

*Effect.* On that walk (480p, uncapped, one game, runs taken in turn): the render thread's time per frame 8.3-10.1 -> 6.3-8.2 ms (medians 8.6 -> 7.0), and the share of its time spent re-adding the sun ~9% -> 0. The game thread is unchanged. Where the clouds hold still (a static view at noon in clear weather) the fix has nothing to do: switching it on and off every 10 seconds there gave the same frame rate (67.7 vs 67.4 fps).


**Weather changes.** When the weather itself changes (rain clearing up, a storm coming in), the blend moves more of the sun's settings every frame for half a minute or so: how wide the sun's disc is and how soft its shadows are, how much it lights water and shiny surfaces, how dark its light shafts get behind clouds, and how much it glows (bloom). Unreal has no dimmer switch for these either, and the renderer also reads all of them from the sun's render-side copy every frame, so the fix hands them over at the same moment as the cloud values: twelve settings in all, each one only where the game's own code shows that plain copy, under the name the game itself gives it. The sun and moon get this; any other light, such as the thunderstorm's lightning light, is rebuilt as before, because the renderer only makes that per-frame call for the sun and moon (the DLL checks that the renderer drew the light as a sun or moon in the last quarter of a second).

*Effect.* A rain-to-clear change below Echo Mine (480p, 60 fps cap, three runs each, taken in turn): during the blend, the render thread's time per frame 6.9-7.9 -> 5.5-6.4 ms, and the sun is no longer rebuilt at all (without the fix: about 270 rebuilds every 5 seconds). The DLL's check held for every change: before each one, the sun the renderer draws had exactly the values the game had given it.

**Which light lights the sky (1.1.0, issue #1: a bug in our fix as shipped in 1.0.0-beta, not in the game).** The sky, the sun's disc and the clouds are lit by one chosen light (per "atmosphere slot"). Unreal chooses it only when a light is added to the scene: the brightest one for that slot. The game rebuilds every weather light every frame, so in the stock game the choice is made again every frame. The sun and the thunderstorm's lightning light share a slot. With the fixes above as they were in 1.0.0-beta, a lightning flash took the slot when it began and kept it while it faded, so the sky and the cloud layer went dark until the lightning light was fully off: the clouds flickered in and out through a storm. Now, while two lit lights share a slot (or a lit sun has not been drawn as the sky's light for a tenth of a second), their updates go the game's way and they are rebuilt every frame, so the brightest one is chosen again every frame, exactly as in the game. That happens only during flashes; the rest of the time nothing changes.

*Checked:* lightning made by hand at Hircine's Shrine (cloudy noon, the lightning light switched on bright, then dimmed, then off): with 1.1.0 as first built the clouds disappeared while it was dim (screen brightness 75 -> 22-27); with this change, and in the stock game, they stay (73/70 vs 73/70). During normal play the new check never triggered.

*A second, rarer case:* cloud values left for the sun or moon are now dropped when that light loses its render-side copy, and only ever written into the copy of the light they were left for, so a copy made later at the same memory address cannot get old values.
---

<a id="rdgparalleltranslate"></a>

### Parallel command translation (`RdgParallelTranslate`)

[Evidence](research.md#rdgparalleltranslate).

**The problem.** After `BoneUploadStores`, `AtmosphereDirtyFilter` and `AtmosphereLightFastPath` the render thread was no longer the bottleneck. The next one was the **RHI thread**, which turns Unreal's drawing instructions into DirectX 12 commands for the graphics card. Unreal already *records* most of a frame on many CPU cores. In this engine version (UE 5.3), though, it then *translates* almost all of that work on the single RHI thread. Only Nanite's passes are allowed to translate in parallel. The RHI thread sat at 90-95% busy while the other cores were 60-88% idle.

*Analogy:* ten writers write the chapters of a book at the same time, then one translator translates the whole book alone.

**What we did.** We allow every recorded chunk to be translated in parallel, on the cores that were idle. Unreal 5.5 made this the default, so this is the engine's own newer behaviour. Ray-tracing commands still run on the RHI thread in their original order, because they share data and must not be split. This fix also includes a guard against a start-up crash we found (an Unreal 5.3 bug where a new command context could ask for memory before it had any).

**Why the image can't change.** The graphics card receives the same commands in the same order. Only which CPU core prepares them changed. Reference images with the fix on and off match (SSIM 0.99, brightness within 0.6%).

**Keeping buffers safe.** At the start of each frame the RHI thread tidies video memory: it moves up to 32 MB of live buffers into fuller pools, copies their contents and frees the old copy a frame later. A view created during a move can miss the move notice and keep pointing at freed memory (UE-217692, fixed in Unreal Engine 5.5). We saw this once on 2026-10-07, about two seconds after leaving the chapel for Cheydinhal. Parallel translation also needs the frame's moves to finish before its commands are prepared, or a command could write into the old copy after it was copied.

With `ViewRenameGuard` on, the guard closes the view race and a frame fence orders the start of each frame before its translation, as Unreal Engine 5.5 does. Buffer tidying can therefore run alongside translation, saving about 0.2 GB. If `ViewRenameGuard` is off or cannot be installed, the DLL pauses buffer tidying while translation runs, and restores it a second after translation stops. If the required safety checks cannot be installed, parallel translation stays off. Moving a buffer preserves its contents, so the image cannot change.

**Memory measurements (2026-10-07, 720p, six places in four regions, two fresh launches per variant).** Measured with an earlier build, the total increase over stock was about 0.65 GB: about 0.37 GB for paused tidying and 0.3-0.4 GB for parallel translation's command allocators, upload pages and descriptor heaps. The pause kept partly used pools; empty pools were still released. Reference images in a dark Rumare view matched stock with the safety guard; without it they varied 2-7% darker. The guard's frame-rate cost was within noise across six places. Letting tidying run only behind loading screens saved no memory: pools fragment during play.

**Effect.** The RHI thread went from ~90% to ~55% busy, for **+22-25% fps** in CPU-bound spots on its own.

**On 8 GB cards.** The extra command buffers cost 0.4-1 GB of video memory. On a card with less than 9.5 GB the game is already over the memory Windows gives it at 1080p/1440p High, and with the graphics card as the limit the CPU gain does not show; with an 8 GB card's budget (about 7 GB) and translation on, most scenes ran slower than the stock game (1440p FSR Performance High, Rumare 30 vs 39 fps, road walk 39 vs 46), while with it off every scene ran faster than stock (48 and 55 fps) at the same video memory. So the default `RdgParallelTranslate=2` switches it on only for cards with 9.5 GB or more (`1` always on, `0` off).

---

<a id="rdgsubmitbatch"></a>

### Submission batching (`RdgSubmitBatch`)

[Evidence](research.md#rdgsubmitbatch).

**The problem.** `RdgParallelTranslate` created a side cost. Each parallel chunk was sent to the GPU as its own package: about 115 submissions per frame instead of about 5. The AMD driver adds a small pause at every package boundary, which added ~2-3 ms of GPU time per frame. That doesn't matter at 720p, but at 4K (where the GPU is the limit) `RdgParallelTranslate` alone lost about 5% fps.

*Analogy:* mailing 115 separate envelopes instead of a few boxes.

**What we did.** We hold the finished chunks back briefly (never longer than 1 ms) and hand them over in groups of up to 32. Unreal's own existing merge then sends each group as one package. The order is always kept: a group is sent before anything else reaches the GPU, and anything that can't be merged safely goes out on its own, exactly as before.

**Why the image can't change.** Same commands, same order, just in fewer packages. The GPU does identical work.

**On a Mac (`RdgSubmitBatchMacOff`).** One Nexus user on CrossOver (Wine on macOS, which translates DirectX 12 to Apple's Metal) saw full-screen violet, white and rainbow flashes in some places, and `RdgSubmitBatch=0` stopped them. Our grouping is legal DirectX 12 (same commands, same order, same barriers), and Windows drivers have no problem with it. Our best guess is that the translation layer keeps the GPU's steps apart at every hand-over to the GPU, but not always inside one group. We have no Mac to test on. With `RdgSubmitBatchMacOff=1` the DLL asks Wine which system it runs on and, on macOS (or when Wine does not say), does not install the grouping at all, so the game sends the pieces one at a time as it always did. Windows and Linux (Proton, Steam Deck) are not touched. The key is read when the game starts. Set it to 0 if you want to try grouping on a Mac.

**Effect.** About 25 submissions per frame instead of ~115, and GPU time per frame dropped ~3 ms (canal noon 15.7 → 12.2-12.6 ms). Parallel translation no longer costs anything on a busy GPU, and in a GPU-limited test (render scale 200) it was even faster than with parallel translation off (38.5 vs 34.0 fps, one run each).

---

<a id="gpusceneparallelupload"></a>

### Scene data uploaded on helper threads (`GpuSceneParallelUpload`)

[Evidence](research.md#gpusceneparallelupload).

**The problem.** When a wood or rock field streams in, its trees and rocks are added to the renderer, and in the next
frame Unreal writes each new tree's and rock's data for the graphics card (where it stands, how it is turned, how big
it is) into an upload buffer. Unreal already cuts that job into small batches of up to 127 objects so that many helper
threads can share it, but in the engine version the game uses (5.3) it then runs all the batches on one helper thread,
one after the other, unless a setting (`r.GPUScene.ParallelUpdate`) says otherwise, and its default is off. At Kvatch's
spot C that one thread works for about 50 ms; the render thread waits for it and the main thread waits for the render
thread: the longest frame of the arrival (50-53 ms at 480p and at the test PC's 4K play settings, with every physics fix on).
Later Unreal versions (5.8) run it in parallel by default once there is enough work.

*Analogy:* the foreman has already sorted the bricks into 300 small piles for the crew, then lets one bricklayer carry
all of them.

**What we did.** The fix switches Unreal's own setting on, so the batches go to all helper threads. It finds the setting
in the game the way Unreal registers it (its name, its default 0, then where the game keeps its value) and writes 1
into it once the game has registered it; switching the fix off puts the 0 back. A value the player set for that
setting (in Engine.ini or the console) is left alone.

**Why the game can't change.** Nothing that is drawn: each batch writes its objects into its
own place in the upload buffer, places that are worked out before the batches start, so the buffer holds the same bytes
whichever thread writes which batch and in which order. The upload is still finished in the same frame, at the same
point, as before. Only the time it takes changes. The self-test finds the setting in the game file and checks the
switch on a stand-in value (on, off, a player's own value).
`GpuSceneParallelUpload=1`; it can be switched while the game runs.

**Measured:** Kvatch C, the arrival's worst frame 50-55 -> 38-43 ms (480p and 4K FSR Performance with frame generation); Imperial City flight -5.5 % ms over budget; same images.

---

<a id="clothconfigcache"></a>

### Cloth config cache (`ClothConfigCache`)

[Evidence](research.md#clothconfigcache).

**The problem.** Many clothes are simulated as cloth: shirts, skirts, the town guards' tabards. Each cloth piece has a settings list (stiffness, damping, wind, collision thickness and so on, about 40 entries per level of detail). Every frame, for every cloth piece, Unreal 5.3 throws away the simulation's copy of that list and copies it again from the original, even though the game never changes it. At the Cheydinhal chapel square that was about 2,000 copies per second, which took 5-7% of the game thread. The game thread is the one that limits the frame rate there. Unreal 5.6 still works this way.

*Analogy:* reprinting the whole recipe book every time you cook, in case a recipe changed.

**What we did.** Before each copy we compare the simulation's copy with the original, byte by byte. If they're identical we skip the copy, because it would produce exactly what is already there. If anything differs, even a single flag, the copy is made as before. After every copy we check that the copy now matches the original. If that check ever fails, the fix switches itself off.

**Why the image can't change.** The cloth simulation reads the same settings either way: the copy we skip would have been byte-for-byte identical to the one in place. Reference images with the fix on and off match (SSIM 0.99, brightness within 0.3%, the same as two runs with it off). A clothed character also looked the same in screenshot sequences taken while the fix was switched on, off and on again.

**Effect.** At the chapel square the copies dropped from about 2,000 to under 1 per second (99.98% skipped). Cloth went from 8-11% of the game thread to 3.4-4.7%, which includes the comparison itself. The game thread's CPU time dropped by about 0.5-0.6 ms per frame (about 4-5%). The fps gain was small and within the run-to-run noise (+1% to +10%).

---

<a id="watercapture"></a>

### Water pictures redrawn without work nobody sees (`WaterCaptureFsrSkip`, `WaterCaptureNoRhiFlush`, `WaterCaptureNoOcclusionWait`, `WaterCaptureFastMeshScan`)

[Evidence](research.md#watercapture).

**The problem.** Every lake and river zone keeps a small "water info" picture: the height of the ground and the water seen from above, which the water's shading reads (shore depth, flow). Whenever an area with land or water streams in or out next to such a zone, the engine's Water plugin redraws that picture with three small extra renders on the render thread. Riding through the world that happens more than once a second, several zones at once near the Imperial City's lakes, and every redraw has new contents (a piece of land came or went), so it cannot simply be skipped. But each small render also did work that only makes sense for the main picture, and the render thread often made the frame wait for it:
- AMD's FSR copies every render's scene into a full-screen texture of its own. For a 256 x 256 water render it re-created that texture at the tiny size, and the next main frame re-created it at full size again. FSR never upscales these renders and never reads that copy.
- Each small render counted as "the first render of a frame", so the render thread waited for the graphics driver thread to catch up with everything queued, as the main render does once per frame.
- Each one then waited for the previous render's visibility tests (occlusion queries) to be sent to the graphics card. These renders never read such results: only views with their own visibility history do, and the water renders have none.
- Twice per redraw the plugin looked through every object in the scene (thousands of them) to switch on the few water meshes it draws.

*Analogy:* sketching a small map of the lake on a notepad, and each time reprinting the full-size poster frame for it, waiting for the print shop to empty its queue, and walking through the whole warehouse to find three pencils.

**What we did.** The DLL marks the time the render thread spends inside the water-info redraw. Inside it, and only there: FSR's copy step is left out (`WaterCaptureFsrSkip`), the driver-thread catch-up is left out as the engine already does for every render after a frame's first (`WaterCaptureNoRhiFlush`), and the wait for the visibility tests is left out (`WaterCaptureNoOcclusionWait`; the main view still waits on the latest one, as before). The mesh search (`WaterCaptureFastMeshScan`) uses the scene's compact list of object ids, which the engine keeps in the same order as its object list, and hands the matching objects to the game's own code, which switches them on exactly as before; if the two lists ever do not line up, the game's own search runs.

**Why the image can't change.** The FSR copy is never read for these renders, and the main view copies its own scene over the whole texture before FSR reads it. The catch-up and the visibility wait only make the render thread wait; no drawing depends on them, and the main render still does both. The mesh search finds the same meshes in the same order. The water pictures were compared bit for bit: with and without the keys, every zone's picture had the same raw values. Each key can be switched on and off while the game runs.

**Measured (2026-10-22, the Imperial City showcase flight at the test PC's own play settings: 4K, FSR Performance, frame generation, 60 fps cap; one held game, keys switched live):** with `WaterCaptureFsrSkip` and `WaterCaptureNoRhiFlush` (four flights, alternating): the time over 16.7 ms of the frames that waited for the render thread 889 / 588 -> 411 / 368 ms per flight, frames of 33 ms or more 67 / 37 -> 37 / 28, all frames' time over 16.7 ms 3,731 / 2,958 -> 2,886 / 2,558 ms. `WaterCaptureNoOcclusionWait` on top (five flights): the render thread's time per water redraw 7.5 -> 5.1 ms (1.2 -> 0.8 s per flight), render-thread-bound time over 16.7 ms 318 -> 223 ms; the frame totals moved within the run-to-run noise. `WaterCaptureFastMeshScan` saves a little more render-thread time per redraw, too little to show in frame times.

<a id="raytracingbuildbatch"></a>

### Water pictures not redrawn when nothing changed (`WaterInfoSkip`, equivalent)

**The problem.** Each lake, river or sea area ("water zone") keeps a picture of itself seen from above: water depth,
ground height and flow. The game redraws a zone's picture with three small extra renders whenever something marks it.
Most marks are real (a piece of ground or water streamed in or out), but opening or closing a menu and saving mark
every loaded zone at once with nothing changed: 8 redraws in one frame, 20-40 ms of the render thread (lab traces).

**What we did.** Before a redraw, the fix compares everything the redraw is made from with what the zone's last redraw
was made from: the zone, its picture and the picture's memory, the capture height, the zone's size, flow blur, local
area and centre (or the zone's position), its water and ground height limits; every water body's bounds and its two
water meshes; every ground piece's position and size. When all of it is the same, and the zone's inputs last changed at
least 2 seconds ago, the redraw is skipped and the picture stays as last drawn (right after a change, such as a
teleport, a river's own data can still arrive a frame later, which these inputs don't show: we saw one such redraw
differ in 138 pixels 0.15 s after a change, so those are always made). Every place the fix reads is first checked in the game's own redraw code; anything unexpected
leaves it off with a log line. Switching the key on or off makes it forget every zone.

**Why it is equivalent, not identical.** In our checks every skipped redraw would have drawn the same picture bit for
bit (32 of 32 read back after map opens, map closes and saves). What the comparison can't see is content inside the
same objects, for example finer ground detail that streamed in after the zone's last redraw. The game would pick that
up at the next menu; with the fix the zone picks it up at its next real change. `WaterInfoSkip=0` turns it off (live).

### Water surfaces not rebuilt when a menu closes (`WaterRebuildSkip`, on)

**The problem.** The water surface of each lake, river or sea area ("water zone") is a grid of tiles the game builds from
the zone's water bodies. Opening or closing the inventory, the pause menu, the magic menu or the map switches one of the
engine's water display settings, and the engine (Unreal Engine 5.3's water code; a game behaviour, also without the mod)
then tells every water body to refresh its visibility, which marks its zone's surface to be built again "in case it
changed", without checking. So the first frame after the menu closes builds every loaded zone's surface again: in the
open world 8 zones, about 9 ms of that frame (8.6-11.4 ms in the maintainers' test), plus new copies for the renderer.
In 96 of 96 such rebuilds we logged, nothing the build reads had changed and it made the same surface.

**What we did.** Each time a zone's surface is really built, the fix notes the things it checks: the zone's position,
size and detail settings, its list of water bodies, and each body's position, size, outline, visibility and materials. When only the
menu's visibility refresh marks a zone (no other change asked for a rebuild) and all of that is still the same, the mark
is taken back and the surface built last time is kept, as long as the renderer still holds that surface (the game
switches the water surface off while the menu is open; switching it off and on again leaves the renderer's copy in place,
and if the renderer ever dropped it, the game's rebuild runs as usual). Any other reason for a rebuild (a water body added, removed,
moved, hidden or shown by the game, the water level changing) is left alone, and the water picture the same refresh asks
for is still made. Epic made the same change in Unreal Engine 5.5 (a body now marks its zone only when its visibility
actually changed); ours is narrower: it only touches the marks of this one refresh, and only when the things it checks
are those of the last build.

**Why it is equivalent, not identical.** The same inputs build the same surface (the maintainers' test build rebuilds
anyway and compares the result: 96 of 96 identical). If the renderer drops its copy before the surface is used again,
the fix hands the rebuild back to the game. A few things the build reads are not checked (for example the exact points of a lake's
outline beyond its bounds, or the wave height); in normal play they only change together with a rebuild request of their
own, and if one ever changed without one, the game itself would pick it up at the next menu, the fix at the next real
rebuild. The rebuild's other effects happen anyway: the water materials' settings are set again by the water picture
update in that same frame; the renderer keeps its copy of the unchanged surface rather than making a new one.
`WaterRebuildSkip=0` is the game's behaviour; switchable live.

### The player menu built ahead behind loading screens (`MenuPrebuildLoad`, off until released)

**The problem.** The inventory, magic, character, map and journal are one menu with pages. When it closes, the game takes its
whole screen apart; when it opens, the game builds it again, page included, in that one frame (on a large save about
30-40 ms of an 80-100 ms opening frame). The first open after a door or a fast travel costs as much as any other.

**The fix.** While a loading screen is up (the world is frozen and hidden), the mod asks the game to build the menu's screen
once, the same way the game's own open does, on the page your menu key would open, and keeps it. The next open finds the
screen already built and shows it; the game's open does everything else as before (the page's contents, the character
preview, the background picture). It is only done when the menu was opened once before in the session, for the
inventory, magic and character pages; if something changed before you open it (another page, keyboard <-> pad, the pause
menu's settings, a loaded save), the screen is dropped and the game builds it at the open as usual. A screen that is never
used is dropped at the next loading screen. The character preview is set up at the open exactly as the game does it (that
part is not built ahead).
`MenuPrebuildLoad=0` is the game's behaviour; switchable live.

### Spare menu pages made behind loading screens (`MenuPageAhead`, off until released)

**The problem.** The player menu throws its pages (inventory, magic, character) away every time it closes. At the next
open, the game makes the open page anew in that same frame: one call that creates the page's whole set of parts, on a
large save about 15-20 ms of the open's slow frame, at every open.

**The fix.** While a loading screen is up (the world is frozen and hidden), the mod makes one spare of each of these pages
that was opened before in the session, with the same call the game's own open uses, for the world being loaded, and keeps it out
of sight: it is not put on screen, laid out, filled or connected to the menu. When the menu next opens that page, the
game's request for a new page gets the spare instead, and the game then does everything it always does with a new page
(puts it on screen, fills the list, sets selection, tabs and preview). Tab switches inside an open menu still make their
page as before, and a spare is let go as soon as the game makes a page of its kind itself. If something changed since the spare was made (the pause menu's settings, keyboard <-> pad, another
world after a load), the game makes the page itself and the spare is left to the game's normal memory clean-up, which
costs nothing in a played frame. Spares are made again behind every loading screen. Every door, fast travel or save load
goes to a new world: a spare is only made once the new world is there, and let go if the world changes. While an inventory
spare waits it is marked the way the game marks the pages of a closed menu, so its item actions are refused; the mark is
taken off when it is handed out.
`MenuPageAhead=0` is the game's behaviour; switchable live.

### A spare map page ready for the next map open (`MapPageAhead`, on in 2.0.2)

**The problem.** Like the player menu's other pages, the map and journal page is thrown away at every close and made anew
at every map open, inside the open's one long frame: about 9-10 ms of it on the maintainers' PC.

**The fix.** One spare map page is made the way the game makes it (the same engine call with the same arguments) at a
moment when nobody is waiting: behind a loading screen, and while the map or another page of the player menu is open and quiet
(from 0.3 s after that page came up, only in a frame that stays well below 28 ms with the work in it, once per page shown). It is made at
the end of a frame, after the frame's picture has been handed over and before the wait of the frame-rate limit, so that wait takes most of it. Not on the
System page: settings can change there, so a spare is let go as soon as that page shows and made again on the next one. If you close
the menu from the System page, the next map opening makes its page as the game does. At the next map open the game asks for a new page and
gets the spare; everything after that (layout, markers, zoom, the data from the game) runs as always, so the map opens
fresh. A new page ties some of the game's key and pad actions to itself when it is made; the fix takes those ties off the
spare right after making it and gives them back at the hand-out, at the end of the list where the game's own new page
would put them, so a waiting spare never reacts to input. Before the hand-out the spare is checked against how it was
made (every part of its own widgets); any difference, another world, the settings opened or a switch between keyboard and pad, and the game makes
the page as before. It is used only for the game's own map classes, recognised by a fingerprint of their layout and code:
a UI mod that replaces the map gets the game's normal page and one line in the log.
Before the first map opening of a session there is no earlier call to copy. The type of the page is then read from the game's
own menu, which the game makes once at the title screen and which names the page it will make; owner and player are those of
the page the menu already has. They are remembered for the next loading screen as long as they exist, because closing the menu
(after a look at the inventory, say) empties it. Menu and page type must be the game's own. If you do not open the map for half an hour that
first spare is let go, and made again behind the next loading screen.
While UE4SS is loaded the spare is made behind loading screens only (a Lua mod that watches for new map pages would
otherwise see a second one while the menu is open); `MapPageAheadIdle=2` makes it in the open menu anyway.
The list those ties go into is never shortened by the game, so it fills up in long sessions. Where the game's own page would make it
longer at the opening, the hand-out does the same, with the game's own memory functions.
`MapPageAhead=0` is the game's behaviour; `MapPageAheadIdle=0` makes the spare behind loading screens only. Switchable
live once either `MapPageAhead` or `MenuPageAhead` was on at start-up.

**The spare's inner parts built too (`MapPageSlateAhead`, on in 2.0.2).** Making a page is two steps: the page's
objects (what `MapPageAhead` makes ahead) and, when the page is first shown, the engine's on-screen building blocks for each
part of it (Slate widgets), after which each part's setup runs (what it shows, its start-up code). With this key the spare's
inner parts get their building blocks ahead too, in a later quiet frame or behind the same loading screen, while their setup
is held back: the engine's two setup calls are noted instead of run. At the map open, when the game reaches each of those
parts, the engine finds its blocks already made and the noted setup calls run right there, in the same order as the game
runs them, so nothing the parts do or show starts earlier than before. Parts that announce themselves to the rest of the
game when their blocks are made (the menu input router's pages, key icons, lists, render-target boxes) are left to the open.
Parts the open does not use are given back at once; a spare that is let go gives its blocks back over the next frames.
`MapPageSlateAhead=0` is the game's behaviour; switchable live.

### The footer's key hints ready for the next menu open (`MenuHintAhead`, on in 2.0.2)
At the bottom of the player menu (map, inventory, magic, character) a row of key hints shows what each key does. The game
makes these hint objects anew at every open (seven at a map open), inside the open's slow frame, and throws the old ones
away (in our tests about 2.5 ms of the open's slow frame). With this key, after the game has shown the hints once, spare
hint objects are made the same way in quiet frames of the world (one per frame, about 0.4 ms, never behind a loading screen,
in a menu or on the title screen) and kept. The session's first opening makes its own hints as before: how many a page shows is
only known once one has been shown. At the next open, when the game asks for a new hint
with exactly the same owner and settings, it gets a spare instead; it then builds its on-screen parts, fills in the key and
text and shows it exactly as its own new hint. Spares are let go at every loading screen, settings visit or change between
keyboard and pad, and are made again afterwards. A UI mod that replaces the hint gets the normal hints. `MenuHintAhead=0` is
the game's behaviour; set at start-up, then switchable live.

### The first menu open without a page nobody sees (`MenuUnusedPageDrop`, on in 2.0.2)
At the title screen the game prepares the player menu once, off screen. That first preparation puts the menu's start page,
the character page, into it. Every time you close the menu, the game empties it again, but this preparation is never
closed, so the character page stays inside. The first menu you open in the session, the map for example, then builds that
hidden page as well, with all its labels and lists, and the first close throws it away unseen; later opens never pay it.
With this key, right before the first open is built, the menu's own clean-up (the one every close runs) takes the unused page
out, so the first open builds the same pages as every later one. If you then go to the character page, it is made at that
moment, as in every later open. How much this saves has not been measured yet. If the character page is the page you open first, it stays and is used. A UI mod's own player menu
is left alone unless it has the same parts under the same names, and then its own clean-up is the one that runs.
`MenuUnusedPageDrop=0` is the game's behaviour; set at start-up, then switchable live.

### No button hints built for nothing (`MenuOldHintDrop`, on in 2.0.2)

**What the game does.** The row of button hints at the bottom of the player menu belongs to the page you are on. While a menu
closes, the game fills that row once more, and the hints stay in it. The next opening builds the whole menu, these old hints
included, and a few milliseconds later, still in the same frame, its scripts clear the row and make the hints of the page that
opens. The old ones are never on screen, but they cost about as much as the new ones, on every opening.

**What we change.** Right before the menu is built, the row is cleared with the game's own function for that, the same one the
opening calls itself a moment later. The rest of the opening is untouched and fills the row as always. If, against expectation, an
opening left the row empty, the menu's own refresh function fills it at once and the key switches itself off with a log line.

One thing is checked first. A hint can carry a page's own name for a button ("Activate quest"); the game writes that name into the
button's shared description and puts the old one back when the hint is taken off the screen. Hints are only cleared out if each has
done that, so no name can stay behind on other pages.

**When it does not.** If that function or the hints are not the game's own (a UI mod changed them), or a part of the row is not found,
the menu opens as usual. `MenuOldHintDrop=0` is the game's behaviour; set at start-up, then switchable live.

### Water pictures redrawn one per frame while you travel (`WaterInfoSpread`, equivalent)

**The problem.** While you travel, areas stream in and out, and each marks the water zones it touches for a redraw
(above). Often several zones ask in the same frame, or the same zone again a few frames later: two to four redraws of
5 ms or more of the render thread each, close together.

**What we did.** When a zone asks, the fix may let it wait instead of redrawing at once: at most one zone is redrawn per
frame, the one that waited longest first, and a zone redrawn less than a quarter of a second ago waits until that time
is up, so the requests in between become one redraw. A waiting zone keeps the game's own "redraw me" mark and asks again
every frame, so no redraw is lost; it is made at the latest 4 frames or 250 ms after the first ask. Never made to wait:
a zone's first picture, a zone near you (`WaterInfoSpreadNearM`, default -1 = none), anything while your position is
unknown, a redraw forced by a console command, and everything right after a loading screen or a pause in the game's
ticking. The places the fix reads in the water zone are checked in the game's code and must be the ones `WaterInfoSkip`
checks; anything unexpected leaves it off with a log line.

**Why it is equivalent, not identical.** A redraw that is made later gathers the water and ground of the moment it is
made, so it is the picture the game draws for those inputs; the redraw's other results only set material parameters (no
gameplay). What changes is when: a lake's picture can follow a change of the ground around it up to 4 frames or a
quarter of a second later. The gain we measured was small (lab: a scripted cut of the `showcase` flight, not in the public benchmark: 28 % less
render-thread excess from water, peaks unchanged); it is on by the maintainer's choice. `WaterInfoSpread=0` turns it off (live).

### One water redraw per cell crossing (`WaterInfoAfterCrossing`, equivalent)

**The problem.** A cell crossing marks the same water zone several times: once when the cells behind you are removed,
and again each time a cell ahead finishes being added, a few frames to about a third of a second apart. The game redraws
the zone's water picture for each mark (above), and the first redraw falls into the frame that is already busy removing
cells. In the engine (Unreal Engine 5.3's Water plugin, and unchanged in 5.4 to 5.7) a mark only sets a "redraw me" flag
that the zone checks every frame; nothing waits for a crossing to finish.

**What we did.** With `WaterInfoAfterCrossing` set to a time in milliseconds (500 by default since 1.6.0), a zone that asks for a
redraw while cells are still being added or removed waits, keeping the game's own mark, until no cell has been added or
removed for 150 ms, or until that time has passed since its first request. Then it goes through `WaterInfoSpread` as
usual (one zone per frame). The marks of one crossing so become one redraw per zone, made in the calm frames after the
crossing. The crossing is seen by the fix's own hooks in the game's cell removal (`StreamOutEndPlaySlice`) and cell
add (`StreamRegisterGranularity` or `StreamInBudget`); without the add hook (from either key) nothing waits. Nothing
waits while the game is in its loading mode (behind a door's or a fast travel's loading screen, where the world keeps
ticking) or when that mode cannot be read, and every redraw still waiting goes during the first second after the loading
mode ends. Water zones whose mesh follows the camera (local-only tessellation) never wait: their redraws
come from the camera moving, not from cells; the place of that setting in the zone is checked in the game's code, else
nothing waits. What `WaterInfoSpread` never makes wait (a zone's first picture, a zone near you, an unknown position, a
forced redraw, the second after a pause in the game's ticking) does not wait here either.

**Why it is equivalent, not identical.** The redraw that is made gathers the water and ground of that moment, so it is
the picture the game draws for the crossing's final state; only the in-between pictures, which the game showed for a few
frames each, are left out. The water picture and its heights are read only by the water's materials, not by the game's
swimming or physics. What changes is when: water next to ground that was just added or removed can show its new shore up
to the set time (plus up to 4 frames) later; such cells are at the edge of the loaded area. Our look check (a pinned
camera, eight sequences, 500 against 0) found no difference above noise; doors and fast travel were not part of it.
`WaterInfoAfterCrossing=0` is the game's behaviour; switchable live.

### Lumen's instance table sent only where it changed (`LumenCardsNarrow`)

**The problem.** Lumen keeps a table on the graphics card that says, for every object instance, which of its surface
"cards" to use. When one instance of a big object (one tree of a forest object) gets or loses cards, the engine queues
the object and sends the table entries of all its instances again. On a ride that was about 0.8 ms of the render thread
in every frame where something changed (lab: a cut of `bravil-road`, not in the public benchmark).

**What we did.** The engine also lists exactly which instance entries changed. For an object with one entry per
instance that the fix has seen sent in full before, at the same place, with the same size, and whose part of the table
no other object has written since, only the listed entries are sent; everything else (new or moved objects, merged
instances, anything the fix doesn't recognise) is sent in full, as the game does. A change the engine lists for an
object it didn't queue makes the fix forget that object, so its next send is a full one, as the game's would be.

**Why the picture can't change.** The table on the graphics card gets the same values in the same frame. In a lab proof
build every upload was compared with what the game would have sent: 0 differences in 272.5 million instances.
`LumenCardsNarrow=0` turns it off (live; installed at start-up).

<a id="lumenscancull"></a>

### Lumen's object check reads only what can change (`LumenScanCull`)

[Evidence](research.md#lumenscancull).

**The problem.** Every frame, Lumen checks on the processor, for every object group it tracks, whether the group should
get its surface "cards" (it is near and large enough on screen) or lose them (it no longer is). With the game's settings
every instance of a forest or rock object is its own group: about 1.5-2 million groups in the open world, about 80 bytes
each, read one after the other every frame. On the game's helper threads that is tens of milliseconds of processor time per frame (37-44 ms summed on our `bravil-road` run, a first measurement; the size depends on the place), and streaming 120-170 MB
through the processor's caches slows the other threads that run at the same moment (the game's own engine thread among
them). In nearly every frame almost none of those groups can change state: the far ones fail the test, most near ones
already have their cards.

**What we did.** Epic solved this cost in Unreal Engine 5.6.0 by testing a whole block of groups first and reading the
groups only when the block can matter (the two-level culling of the surface cache's primitive update, Epic's commit
3e5ff8e28f). The game runs on Unreal Engine 5.3, so this fix brings the same approach to it as our own hook code: for
every run of 64 groups it remembers a box around the groups that could get cards, their largest size and a few flags
(whether any of them has cards, or got them in the last check, or is of a kind the summary can't describe). A run is
skipped only when the engine has not changed any of its groups since it was last read and the summary proves that every
group in it fails this frame's test (too far, or too small for the distance), with a safety margin larger than the
engine's own rounding. Every other run is checked by the game's own code, unchanged. Changes are known from the
engine's own list of changed groups, the same list it uses to keep the graphics card's copy of the groups current; any
case the summaries can't follow (a switch of the key, another Lumen scene, a scene capture's own copy) makes every run
count as changed, or runs the check as the game does.

**Why it should not change anything.** The fix only skips work whose result is unchanged: the engine gets the same
requests (which groups get cards, in which order, at which distance, and which lose them) as without the fix.
`LumenScanCull=2` runs both ways in every frame, gives the game its own result and writes any difference into the log:
in our tests (one PC, AMD graphics card) 0 differences in several hundred million checked tasks, outdoors, in towns,
interiors, after fast travel, loading a save and graphics changes (more than 170 million of them with the released
build). Screenshots of six of our seven test views match the stock game within run-to-run variation. At the seventh, a close-up of a gate in shadow, our test screenshots differ between key on and
key off. We traced this to our test camera, not to the fix: the camera follows the player character, which settles a
fraction of a centimetre differently after each teleport (0.2-0.5 cm sideways; at that view 1 cm is about 3.6 pixels
on the near ground), and the differences grow across the picture the way a sideways camera move does; camera rotation
and field of view were identical in every shot. A fresh key-on run that happened to stand where a key-off run had
stood matched it as closely as two key-off runs match each other (mean difference 2.6 against 2.1 within one state),
while it differed from the two earlier key-on runs. We found no difference attributable to the fix, and none was
noticed in play. We do not claim identical pictures. The self-test runs the game's own check code on test data
against the fix. Lumen at Low global illumination does not run this check at all, so the fix does nothing there.
`LumenScanCull=0` turns it off (live; installed at start-up). A game update that changes this
part of the engine switches it off by itself, with a line in the log.

### New objects' ray-tracing structures built together (`RayTracingBuildBatch`)

[Evidence](research.md#raytracingbuildbatch).

**The problem.** With ray tracing on, every object needs a ray-tracing structure on the graphics card before ray tracing can see it. When an object's render data is set up (an area streams in, characters appear), the engine built that structure right away: it uploaded the object's buffers, recorded one build, and then made the graphics card finish that build before anything else could use it. A build takes about a quarter of a millisecond whatever the object's size, and none of them overlap: when 100-150 objects arrive in one frame (the climb above the Niben on the Imperial City flight), the graphics card spends 30-40 ms on builds one after another, and the frame waits for it.

*Analogy:* a printer that prints every page as a job of its own, warming up and cooling down each time, instead of one job of 145 pages.

**What we did.** The engine already has a way to build many structures at once: its geometry manager can queue build requests and build all queued ones together at the start of the frame's scene render. The game never uses it for these objects: it builds at once whenever no per-frame build budget is set, and setting one makes the graphics card hang in this game. The DLL sends just these requests (new objects' first builds, from the render thread between frames, for objects that are never updated in place) down the queue path, and the scene render builds the whole queue in one batch before it does anything else. Everything else (characters' refits, builds during a render, builds from other threads) is built at once, as before. During a loading screen, when no frame is drawn, the queue is built whenever it reaches 64 MiB of build memory, so it never holds a whole area's worth at once.

**Why the image can't change.** The same structures are built from the same data with the same settings, in the same frame, before the frame's ray-traced scene is gathered: no part of the frame can see an object without its structure. Only their place in the graphics card's work moves, from one by one before the frame to one batch at its start. An object removed while its request waits takes the request with it (the engine's own clean-up). Frozen screenshots with the switch on and off match within the run-to-run variation. Installed when the game starts, then live.

**Measured (2026-10-25, the Imperial City flight, 4K, DLSS Performance, ray tracing on, RTX 4090; a fresh game per run, off and on in turn, three rounds):** the two frames that waited for the builds, graphics card busy: at 97.6 s 37.1 / 45.1 / 31.9 -> 18.8 / 20.0 / 21.0 ms, at 41.2 s 52.1 / 67.3 / 62.6 -> 22.1 / 20.4 / 23.9 ms. Frames of 33 ms or more on the flight 158 -> 133.

---

<a id="separableskinabove4k"></a>

### Magenta specks on skin on wide renders (`SeparableSkinAbove4K`, game bug)

[Evidence](research.md#separableskinabove4k).

**The problem.** With Effects Quality at Ultra and the game rendering at 100 % (DLSS DLAA or FSR Native AA), sunlit
characters show small glowing magenta specks on the edges of skin and cloth: a skirt's metal studs, a hand. It is a bug
in the game itself (it happens without this DLL, with FSR as well as DLSS), and players reported it in 2025. It comes from
the engine's "Burley" skin scattering, the way it spreads light under skin, when it runs at full resolution.

**What we did.** With `SeparableSkinAbove4K=1`, while the game renders more than 3840 pixels across (wider than a 4K
screen: an ultrawide like 5120x2160 at DLSS DLAA or FSR Native AA) the DLL switches skin scattering to the engine's other
method, "separable" (`r.SSS.Burley.Quality 0`). At 3840 or less (a 4K screen, or DLSS Quality on the ultrawide) the game's
own method comes back within a second. Every case with specks so far rendered 5120 wide; none showed at 3413 wide,
nor on a 4K 16:9 screen at DLAA (3840 wide).

**What changes.** Skin is shaded by the separable method on wide renders. On the test character at play distance the
contributor saw the same skin and a slightly cheaper frame (their measurements: pull request #35); close-ups in dialogue
were not compared, and we have no display that wide to check it ourselves. The specks are gone. On by default since 1.2.4, in the ini's "Game bug fixes"; `SeparableSkinAbove4K=0` keeps the game's skin
everywhere (live). Pull request #35 by Mishu117.
<a id="hdrgamma22"></a>

### HDR shadows as on an SDR monitor (`HdrGamma22`, trade-off, on)

[Evidence](research.md#hdrgamma22).

**The problem.** In HDR the game looks washed out next to its own SDR picture. The contributor measured it (pull request
#36): the HDR picture copies the SDR picture as Windows decodes SDR content, with the sRGB curve. A normal SDR monitor decodes with gamma 2.2, which makes
the darks deeper. So next to SDR on a monitor, the HDR darks sit about 1.7 to 2.7 times higher compared with the
mid-tones. No game setting changes that shape: not Mid-Tone, Black Floor from -4 to -1, the output device, the
film-curve settings or a colour-grading LUT (the game's HDR path does not use the last two). A Black Floor below -4
does change the shape of the lower part (deeper shadows); the fit below still applies there.

**What we did.** The HDR tone curve is a small table of 20 numbers that the game computes when an HDR setting changes:
the curve's black floor, mid point and peak, and two smooth pieces of 5 numbers each. Every pass that draws with the
curve reads it from that one table. With the switch on, the fix computes new numbers for the two pieces, on a
background thread. The result is the same curve, with every value below a reference white re-decoded as gamma 2.2
instead of sRGB. The reference white is 9.5 times the Mid-Tone, where the curve matches SDR white. The fix then
writes the new numbers into the table. Highlights above the reference white, the peak and the black floor stay the
game's. When the game recomputes the table (any HDR setting change), the fix computes again. Switched off, it puts the
game's numbers back.

**What changes.** On purpose, the picture: in HDR, darks and mid-tones below the reference white get SDR-on-a-monitor's
shadow depth (in the contributor's measurements the shape then matches SDR at gamma 2.2 across the dark and middle
range, and the HUD pixels are identical: pull request #36). The HUD and menus are unchanged. Frame generation sees the corrected picture. Nothing changes in SDR.
An **optional tweak**, off by default (it changes the picture on purpose; the contributor ships it on in his fork
because without it the HDR picture's shadows do not match the game's own SDR picture on a monitor); `HdrGamma22=1`
switches it on. Switches live.

## Horses and collision checks: work the game repeated every frame

These three are new in 1.2.3. They came from one spot: the horse corral at Brindle Home, west of the Imperial City, where the game's main thread ran slower than anywhere else on the route with only a farmer and four horses in view.

<a id="physanimnoemptylock"></a>

### No exclusive physics lock for animation parts with nothing to move (`PhysAnimNoEmptyLock`)

[Evidence](research.md#physanimnoemptylock).

**The problem.** Every character, creature and horse has a "physical animation" part. Each frame the game updates it: it takes the physics world's exclusive lock, copies the skeleton's pose and then sets the targets of the bodies it drives. In every case we measured it drove none, so the update did nothing, but the exclusive lock still had to wait until every other thread reading the physics world had finished. Next to horses, whose animation reads the physics world on helper threads every frame, that wait came to 0.6-0.9 ms of the main thread's frame for about 23 such parts, and while it waited, the helpers' next reads waited for it.

*Analogy:* closing a shop to take stock of an empty shelf.

**What we did.** When the part drives no body and its skeleton has no animation step still running, the update returns at once. With a driven body, or an animation step still running (which the update would finish first), the game's own update runs as before.

**Why the game can't change.** With nothing to drive, the skipped update only takes and releases the lock, fills a temporary copy that is thrown away and runs a loop zero times: nothing in the game's state changes. The animation-step case, which would change something, is left to the game.

**Measured** (1.2.3 candidate, together with `RigTraceReuse`; 4K, FSR Performance, frame generation, 60 fps cap, Ryzen 7 5800X + RX 9070 XT; scenario `playlog-spots`, scene `brindle-corral-hold`, switched live in one game, off/on/on/off twice): the main thread's work per frame at the corral 10.6 -> 9.2 ms, and the time over the 16.7 ms frame budget 87 % lower (0.29 -> 0.04 ms per frame).

<a id="rigtracereuse"></a>

### A horse's repeated ground checks answered once (`RigTraceReuse`)

[Evidence](research.md#rigtracereuse).

**The problem.** A horse's animation rig checks the ground under it with small sweep tests: about 106 of them per horse per frame. The rig's program runs a test again each time a later step uses its result (about 12 times each), so 9 in 10 of those tests repeat one the same rig made a few microseconds earlier in the same step, with exactly the same position, size, direction and pose. Each test holds the physics world's read lock and costs helper-thread time (6-10 ms of it per frame at the corral, with four horses).

*Analogy:* looking out of the window to check the weather each time someone asks, ten times a minute.

**What we did.** Within one run of a rig's program (one animation step on one thread), a test whose inputs are bit for bit the same as an earlier one of that run gets that test's answer. Anything different (another position, another rig, another step) runs the game's own test.

**Why the game can't change.** The repeat asks the same physics world the same question on the same thread microseconds later. Its answer could only differ if another thread moved something in between, and when exactly the game's main thread moves bodies relative to the helpers' tests is left to chance in the game itself; the reused answer is one the game could have given. We checked it with a mode that runs every repeat anyway and compares: 0 differences in 2.6 million repeats, standing among the horses, riding through them, and with wolves and a troll fighting by them. `RigTraceReuse=2` runs that check (results in the log).

**Measured.** See `PhysAnimNoEmptyLock` above (both together). On their own in a small-window test at the corral: the main thread's pre-physics work -0.5 ms per frame, the main thread's waits for the physics lock 0.6-0.9 -> about 0.1 ms per frame.

<a id="waterlinegate"></a>

### Looking for water only where there is water (`WaterLineGate`)

**The problem.** Every frame, every character, creature and horse that ticks (walking or standing) asks the physics world whether there is water just below its feet: a line test straight down, then a look through what the line touched for a water volume. Almost everywhere the answer is "no water", and in a crowd those tests add up on the game's main thread (a few microseconds each, 20 to 40 of them a frame).

*Analogy:* checking for puddles before every step while walking down a dry street.

**What we did.** Before the test, a look at the world's own list of water volumes: for each one, the box that surely contains it is compared with the short line under the character's feet. If none of the boxes touches the line, the answer is already known: "no water", which is exactly what the test would have said, so it is given without the test. Near water, while a new area is still being added to the world, or whenever anything is uncertain, the game's own test runs as before.

**Why the game can't change.** A line test can only report something the line actually crosses, and a water volume's shape lies inside its box, so a line that misses every box cannot find water. The list is the engine's own: a volume joins it when it starts and leaves it when it ends; the only moment a new volume's shape is in the world before it is on the list (while a new area is being added) is covered by running the game's test then. Every 64th skipped test is still run and compared, and a difference would switch the gate off for the session. `WaterLineGate=2` runs every test and compares it with the gate's answer (results in the log). Needs `NpcCreationPacing`. Off by default, because it saves little: about 0.07-0.08 ms of the main thread's frame at a crowd and 0.01-0.05 ms in Cheydinhal (`WaterLineGate=1` switches it on; live).

<a id="chaosmaxpayloadsize"></a>

### Collision checks no longer walk a list of the whole map first (`ChaosMaxPayloadSize`)

[Evidence](research.md#chaosmaxpayloadsize).

**The problem.** Every collision check (characters walking, sight lines, horses' ground checks, objects landing; hundreds per frame on the main thread alone) asks the physics world's search trees what is near. Before using a tree, each check went through the tree's list of shapes "too big for the tree", one by one: shapes larger than 1 km (the engine's setting `p.MaxPayloadSize`, 100000 cm). This game's world has about 730 of them, most of them 1.6 km tall columns 4-50 m wide spread over the whole map. So every check tested about 730 shapes from all over the map before the tree found the 10-20 that are actually close.

*Analogy:* a library that keeps its oversized atlases on a cart by the door, and makes everyone look through the whole cart before going to the shelves.

**What we did.** At start-up, before the engine reads its settings, the setting is raised to 10000000 cm (100 km), so those shapes are filed in the trees like everything else. The same as the line `p.MaxPayloadSize=10000000` in Engine.ini; a line of your own there still wins.

**Why the game can't change.** The list and the tree run the same test on the same shapes, and the tree only skips shapes that cannot touch the check. So every check finds the same objects, and a sweep or a sight line the same nearest one. Only the order in which shapes are looked at changes: before, the big shapes always came first. That order could only matter for an exact tie, a sight line starting inside two shapes at once; in our scenes the share of such stops on the columns stayed the same (0.28 % vs 0.29 % of sight-line tests), and ties among other shapes already depend on the tree's shape, which the game varies as areas load. Nothing drawn uses these trees.

**Measured** (1.2.3 candidate; 4K, FSR Performance, frame generation, 60 fps cap, Ryzen 7 5800X + RX 9070 XT; on/off/on over three game starts): the main thread's tick work per frame at the Skingrad forest spot (`skingrad-spots`, scene `sk-d`) 9.7 -> 8.5 ms and in Vilverin's flight slice (`ic-spots`, scene `ic-vilverin-pass`) 8.8 -> 7.6 ms; the time over the 16.7 ms frame budget 50 % and 32 % lower. Shapes tested per check 385 -> 14. No added hitch at doors (loading builds the trees). Works on both routes, also with OBSE64.

<a id="physicssubstepcap"></a>

### One physics step for frames of up to 30 ms (`PhysicsSubstepCap`, not bit for bit)

**The problem.** The engine moves loose objects, corpses and ragdolls in physics steps. This game's settings allow at most 20 ms per step (the engine's physics settings `MaxSubstepDeltaTime` 0.02, `MaxSubsteps` 6), so every frame that takes longer than 20 ms is simulated as two steps, one after the other, and the game's main thread waits for both before the frame can finish: about 2 ms more in such a frame. With riders, creatures or a fight around, a frame just over 20 ms then makes the next frame slow too, and slow frames come in runs. On our 4K test rides along the east road (public scenario `east-road`), three quarters of the long physics waits in its slow stretches were these second steps.

*Analogy:* a courier who must stop at a checkpoint every 20 km: a trip of 21 km costs a second stop, and the delay makes the next trip longer too.

**What we did.** The DLL sets the two settings to 0.03 and 4, the same as the two lines `MaxSubstepDeltaTime=0.03` and `MaxSubsteps=4` under `[/Script/Engine.PhysicsSettings]` in Engine.ini: one step for a frame of up to 30 ms, two for up to 60 ms, and the longest stretch one frame simulates stays 120 ms (4 x 30 ms, as the game's 6 x 20 ms), so a very long frame is clamped exactly as before. The settings have no console variable; they live in the engine's physics settings object, which the engine reads every frame (credit for the settings and their rule: Epic Games, Unreal Engine 5.3; unchanged in 5.4-5.7). The DLL finds that object and its two values by name in the engine's own type information and writes them on the main thread, between two frames, when the first area loads. It writes only while the object still holds the game's values (substepping on, 0.02, 6): a `MaxSubstepDeltaTime` or `MaxSubsteps` line of your own in Engine.ini wins, and the log says so. Switching the key off puts the game's values back if they are still ours.

**What changes (not bit for bit).** Frames of up to 20 ms, nearly every frame at a 60 fps cap, are simulated exactly as before. In a frame of 20-30 ms a falling object, a corpse or a ragdoll is moved in one step of the frame's length instead of two half steps (in a frame of 40-60 ms in two steps instead of three): the same motion, integrated in coarser steps. Steps of this length are the engine's own norm (without substepping its default is one step of up to 1/30 s). Walking and riding are not affected (characters and horses move with their own movement code); characters' physically simulated parts (ragdolls, physical hit reactions) are stepped like loose objects.

**Measured** (4K, FSR Performance, frame generation, Ryzen 7 5800X + RX 9070 XT; two rides each, order A B B A, a first measurement taken with steps of up to 33 ms): on the east road past riders and creatures, frames over 28 ms 25 and 29 in the stock rides, 11 and 14 with the longer step; frames of the main thread over 25 ms 30 and 39 -> 6 and 11. On our Imperial City flight we could measure no difference either way. On by default. Switching it on live works when its hook was installed at start-up (this key, `StreamRegisterGranularity` or `StreamInBudget` on; the last two are on by default).

## Travelling: memory and threads

<a id="lumenkeeparraycapacity"></a>

### Lumen's object lists keep their memory (`LumenKeepArrayCapacity`)

[Evidence](research.md#lumenkeeparraycapacity).

**The problem.** Lumen, the game's lighting, keeps lists of everything it lights: one entry for every tree, rock and wall piece near you (tens of thousands of entries), plus their cards and pages. Once per frame, after objects stream in and out, it tidies those lists. When the entries at the end of a list were removed, the tidy-up gives the unused memory back by moving the whole list into a smaller block; when the next objects stream in, the list no longer fits and is moved into a bigger block again. Each move copies the whole list into fresh memory, 25-40 ms, and the frame waits for it. While you travel, areas stream in and out every few hundred metres, so this happened again and again (four times on our 1.5-minute test route through the Blackwood forest, each one a visible hitch).

*Analogy:* moving house every time you throw out a few boxes, and again every time you buy a few new ones.

**What we did.** The tidy-up still runs; it just keeps the list's memory. The list holds exactly the same entries in the same order; only its unused space stays reserved, up to the most it has ever needed. The biggest list (one entry per tracked object: 1.5 million entries, 120 MB, on our forest route) also grows in bigger steps (double instead of +37.5%), and when a new area's lighting starts from scratch after a door or a fast travel, its list goes straight to the size this session has needed before once it is an eighth of the way there, instead of being copied again and again as it fills up. So the lists move rarely: on our route not once while travelling, and at a door exit once instead of four times.

**The first outdoor area after starting the game** (`LumenGroupsPrior`, part of this fix since 1.3.0). Right after the game starts there is no "size this session has needed before" yet, so in the first big outdoor area the biggest list still doubled its way up, about 15 times in the first minute, and the last doublings copied 50 and 100 MB at once. The frame waits for that copy: 20-63 ms, the worst frame of the public `showcase` flight (out under the stone bridge). The game without the fix makes the same kind of copies, more of them in smaller steps (+37.5% each, and again after every shrink). Now, once the list holds 1/32 of 2.6 million entries (about 81,000), it gets room for 2.6 million in one step, a copy of a few MB instead of the later 50-100 MB ones; outdoors it ends close to that size anyway (1 to 2.4 million entries in our logs). That room, 198 MiB, is counted against Windows' commit (RAM plus page file) from then on, but takes RAM only as entries are written. It is only taken while Windows has that much commit available (without growing the page file) and 2 GB more to spare, never while `MemoryRelief` is giving memory back, and never on graphics that share system RAM; otherwise the list grows as before; `LumenGroupsPrior=0` turns it off. Measured: in 8 fresh games through the bridge scene, the copy's wait was gone in every run with it and the bridge frame went from 33-86 ms (mean 57) to 30-42 ms (mean 36).

**Why the image can't change.** Lumen reads the entries, never the size of the block they live in.

**Effect:** measured with `UploadMemoryKeep` below.

---

<a id="uploadmemorykeep"></a>

### Upload memory kept between streaming bursts (`UploadMemoryKeep`)

[Evidence](research.md#uploadmemorykeep).

**The problem.** New textures, meshes and lighting data reach the graphics card through "upload" memory: the CPU writes them there and the card copies them out. The game gives that memory back to Windows 20 frames (a third of a second) after a burst of streaming, and keeps only 5 of its 4 MB blocks for small uploads. While you travel, the next burst comes a few seconds later and has to ask Windows for the memory again. Getting a block from the graphics driver takes several milliseconds (up to 30 ms for a large one), and the game holds a lock while it does, so texture streaming, the renderer's setup work and the render thread all wait for it.

*Analogy:* returning the moving van after every trip and renting it again an hour later.

**What we did.** Empty upload blocks are kept for the rest of the session instead of 20 frames, and the next bursts reuse them; up to 24 of the small-upload blocks are kept instead of 5 (travel never needed more than 24 at 480p or 4K; keeping 64 cost an extra 160 MB of video memory). Memory is only kept, never added: the game still asks for exactly what it asked for before, and what is kept is at most what the game needed at its busiest moment . A time limit (about a minute) was tried first and dropped: after a big burst such as loading a save, all its blocks then expired together a minute later and were handed back in one go, which itself caused a hitch.

**Why the image can't change.** The graphics card receives the same data at the same time; only where it is staged in memory differs.

**Effect** (`LumenKeepArrayCapacity` and `UploadMemoryKeep` together; the Blackwood forest route north to the Wayshrine of Stendarr and back south past Water's Edge at running speed, 854x480, CPU-limited, three runs each, game time over the median spent in frames of 2x the median or more):

| | As the game ships | With `LumenKeepArrayCapacity` and `UploadMemoryKeep` |
|---|---|---|
| South leg, hitch time | 459-686 ms | 226-249 ms |
| South leg, worst frame | 68-71 ms | 40-55 ms |
| North leg (without the NPC spawn spot), hitch time | 393-513 ms | 299-337 ms |
| At 4K, FSR Performance, frame generation, 60 fps cap (two runs each): south leg, hitch time | 183-200 ms | 0-84 ms |
| Same, north leg without the NPC spawn spot | 193-232 ms | 122-211 ms |
| Cheydinhal road at running speed (854x480, two runs each) | 218 ms, 1% low 27 fps | 142 ms, 1% low 30 fps |
| After leaving the inn / the west gate in Cheydinhal | 2.9 s / 2.5 s, 1% low 11 / 19 fps | 2.6 s / 2.1 s, 1% low 15 / 27 fps |

The cost is a little more memory (+0.04-0.46 GB committed in a route plus four doors and fast travels; the memory actually in use, the working set, did not change), and it does not grow over time. On our AMD test card it is video memory (+0.32-0.39 GB at 4K), because the driver puts upload memory there for Unreal Engine 5 games; other cards may differ (not tested).

---

<a id="gpuscenekeepcapacity"></a>

### The GPU's object lists keep their size (`GpuSceneKeepCapacity`)

[Evidence](research.md#gpuscenekeepcapacity).

**The problem.** The graphics card keeps a list of every object in view range and one of every instance (each tree, bush and grass clump): in a forest 2-4 million instances, 100-250 MB. The engine sizes each list to the next power of two of what it holds and, whenever that changes, in either direction, makes a new list and copies the old one over. A new list of that size is a fresh block of video memory from Windows, made while the frame waits: on the Roxey Inn road at night it was a 118 ms frame in one run and 22-34 ms in others (the cost depends on the state of video memory). After a fast travel or a door the scene refills in several doublings, each a new list. And one small list (per-instance extra data) flips between two sizes every frame, because two parts of the engine disagree on its size: about 2,000 new lists a minute.

*Analogy:* a shop that moves into a bigger warehouse each time stock passes a round number, and into a smaller one each time it drops below, packing everything every move.

**What we did.** A list keeps its size when what it needs drops by one step, and only shrinks when the need falls to a quarter (for example when you go indoors). Lists under 4 MB never shrink, which ends the per-frame flip. And when a list grows again past an eighth of the largest it has been this session (after a fast travel or a door), it goes straight to that size instead of doubling several times. For the instance list the size is also how far apart its columns lie for the shaders, so the fix changes the size where the engine computes it, before both are taken from it; checked in the game by making every list twice its size: the pictures matched the unmodified game.

**Why the image can't change.** Nothing you see: the same data in a list with room to spare. The cost is at most one step of extra video memory for these lists (typically 50-100 MB). **What it does not fix:** the first time in a session that a list grows to a size it never had, which is what the 118 ms frame on the Roxey road was. Every size change is written to the log.

<a id="instancebufferfloor"></a>

### The instance list made large early (`InstanceBufferFloor`, cards of 16 GB and up)

**The problem.** What `GpuSceneKeepCapacity` does not fix: the first time in a session that the instance list grows to
a size it never had. In most sessions on a first ride it grows once from 96 to 192 MB; making that block waits on the
graphics driver (median about 5 ms, up to 24 ms in our lab logs; one 14.7 ms render-thread wait in a ride from play that we traced), and it
can come in the middle of the ride.

**What we did.** The first time the list needs 96 MB in a session (88 % of the time at or within a second of a loading
screen ending, in our lab logs), it is made 192 MB at once, the size most sessions reach later anyway; it then keeps that
size down to a need of a quarter, and shrinks as before below that. It is decided once a session, at that moment, from
the video memory Windows gives the game: only with a budget of at least 14000 MB and 1 GB of it free (cards of 16 GB
and up); otherwise the session keeps the game's sizes. There is no code patch of its own: it is a decision inside
`GpuSceneKeepCapacity`'s sizing, so it needs that fix.

**Why the image can't change.** The same data in a list with more room: the columns' spacing is taken from the same
size value by every reader, a size the game itself reaches. **What it costs.** Up to 96 MB more video memory in a
session that would have stayed at 96 MB. **The gain is small:** one wait of a few ms once a session, under 1 % of the
time slow frames cost. `InstanceBufferFloor=0` turns it off (at start-up).

---

<a id="rtscenebufferkeep"></a>

### The ray-traced scene's list keeps its memory (`RtSceneBufferKeep`)

[Evidence](research.md#rtscenebufferkeep).

**The problem.** With ray tracing on, the engine builds a list of everything in the ray-traced scene every frame (the "top-level acceleration structure") into a block of video memory sized in 16 MB steps. When the scene needs more than the block holds, or less than half of it, the engine makes a new block of the right size. Riding through the world the number of objects goes up and down, so the block shrank and grew again at the same places on every pass, and after a fast travel or a door it grows back in several steps. A new block normally takes a few milliseconds, but with video memory nearly full (4K) Windows first has to make room, and the render thread waits for it: a freeze of a fraction of a second, usually followed by a second slow frame.

*Analogy:* moving into a smaller flat every time half the rooms are empty, and back into a bigger one a few days later.

**What we did.** The "less than half" case keeps the block: a block that is big enough stays. Growing works as before.

**Why the image can't change.** The engine builds the list into the start of whatever block it is given, and everything that reads it uses the list's own offsets, so it is the same list; only the spare room behind it differs. The cost is video memory: at most the largest size this session already needed. **What it does not fix:** on a loading screen the engine drops the block altogether, so the first growth after a door or a fast travel still happens (in one step instead of several). Each change of the block's size is written to the log.


### Empty texture and buffer memory blocks are kept for the next burst (`GpuPoolKeepMB`)

**The problem.** The engine places streamed textures and new buffers in big blocks of video memory (64 MB for textures, 32 MB for buffers). Twenty frames (a third of a second) after a block goes empty, the engine destroys it, and at the next burst it makes a new one. Riding through the world that happens every few seconds: in one of our Imperial City flights about 70 blocks were made in two minutes of riding while the game's video memory use stayed flat, so almost all of them were the same memory made again. Making one waits for Windows to create the memory and make it resident, with the block list's lock held: 1-9 ms on the render thread in a frame, and once 17 ms on a texture streaming thread while the render thread waited behind that lock (a stutter at a bridge). Destroying one holds the same lock at the end of a frame. This is the engine's behaviour (also without the mod); the 20 frames are fixed in its code, up to the newest Unreal Engine.

*Analogy:* returning the moving boxes the moment they are empty, then ordering new ones for the next move.

**What we did.** At that 20-frame clean-up, empty blocks are kept, the most recently used first, up to `GpuPoolKeepMB` MB for all block lists together; the next burst puts its textures and buffers into them instead of new blocks. Only the block lists the engine keeps tidy (the big texture blocks and the video-memory buffer blocks) keep blocks: there a new texture goes into the fullest block with room, so a kept empty block is used only where the engine would have made a new one. The engine's tidying, which empties a part-used block into fuller ones block by block, is told to move on past a kept block, just as it moves past a block the engine has destroyed. Above the budget, when Windows runs short of memory (MemoryRelief), or when the game's video memory plus the budget would pass what Windows gives the game, blocks are given back one per list per frame, never more at once than the engine itself would, and never earlier than it would. The upload memory blocks are left to `UploadMemoryKeep`. Epic's newer engine (the `ue5-main` branch, after 5.7) goes at the same wait from the other side, by making a spare block ahead of time on a background thread; this key does not do that.

**Why the image can't change.** An empty block holds nothing. A texture or buffer placed into a kept block instead of a new one has the same contents and is used the same way; only where it sits in video memory differs. The cost is video memory: at most `GpuPoolKeepMB` of empty blocks (the suggested 384 MB; in our rides the empty blocks wanted 128-576 MB at once, over 384 in 0-20 % of the checks), plus, while they are given back one at a time, blocks the engine would have released together. 0 = as the game.

---

### A spare memory block made ahead for the next new one (`GpuPoolSpareAhead`)

**The problem.** When a new area needs more texture or buffer blocks than exist, the engine makes a new block (64 MB for textures, 32 MB for buffers) with the block list's lock held, and making one waits for Windows to create the memory and make it resident. Every other thread that wants memory from that list waits behind the lock: the engine's end-of-frame clean-up, then the render thread, then the game thread. In one of our test plays the four new 64 MB texture blocks at Kvatch and Shetcombe Farm each waited 35-43 ms, and three of them were red drops on the frame-time graph. Keeping empty blocks (`GpuPoolKeepMB`) does not help here: these are new blocks, not ones made again. This is the engine's behaviour (also without the mod), unchanged up to Unreal Engine 5.7.

*Analogy:* a shop that only orders the next shelf when the last one is full, while the queue at the counter waits for the delivery.

**What we did.** We use the design Epic added to its newest engine (the `ue5-main` branch, February 2026, for buffer blocks): once a block list has grown, one spare block of its usual size is made on a thread of ours, outside the lock, with the engine's own code. The next time the engine would make a new block of the usual size for that list, it usually gets the spare instead, at once (a list's first new block, a larger one, or one needed while the spare is still being made is made as before). Epic's version covers buffers only; ours also covers the texture blocks, which are the ones that stalled in our data. Then the next spare is made. The spare counts inside `GpuPoolKeepMB`'s video memory (at most half of it), and when Windows runs short of memory, or video memory gets tight, the spares are given back. When the game quits, the mod stops making spares as soon as the engine starts taking its graphics memory down, and each spare goes with its block list.

**Why the image can't change.** The engine gets exactly the block it would have made for that request: the same size, for the same kind of resource, empty, with its free space set up the way the engine sets up a new block, and with the number in the list the engine chose for it. Before handing a spare over, the mod checks that it still looks exactly like that; if not, the key switches itself off and the engine makes its block as before. What sits in the block and where is decided by the engine's own code, as before. What changes: the block's memory was made a little earlier, on another thread, and up to one extra block per growing list is held. 0 = as the game.

---

### Video memory that was just made is not sent away at once (`ResidencyFreshNew`)

**The problem.** When the game's video memory is above 70 % of what Windows gives it, the engine's residency manager sends memory that has not been used for a while out of video memory (Windows may move it to system RAM) and brings it back when a frame uses it again; how long "a while" is depends on how full video memory is (60 seconds at 70 %, 1 second at the limit, about 17 seconds at the 92 % of our Kvatch ride). Memory the engine had just made was entered in that list as never used: unless the very next frame's work used it, it was sent out at once, and its first real use had to bring it back while the GPU waited. On the road up to the Kvatch Oblivion gate that wait sat behind the paging of a new 64 MB texture block (55-60 ms) and the whole frame stopped: 80-96 ms frames, two "surprise stutters" in one play, with the CPU threads only waiting for the GPU. The spare blocks `GpuPoolSpareAhead` makes ahead, which wait unused until the game needs one, always went this way. This is the engine's behaviour (also without the mod), unchanged up to Unreal Engine 5.7.

*Analogy:* a librarian who sends every book that arrives today straight to the off-site store because nobody has borrowed it yet, and makes the first reader wait while it is fetched back.

**What we did.** The engine's own step that enters new memory in the residency manager's list is replaced by the same step, under the same lock, with one change: new memory counts as used at the moment it is made (the same clock and the same place in the list as memory a frame has just used). It is sent out only once it has really gone unused for the engine's own waiting time. The spare blocks of `GpuPoolSpareAhead` count as used while they wait for the game, and when the game takes one. Everything else the engine does to stay inside its budget is unchanged: memory nobody uses still goes out after the waiting time. Near the limit the change steps aside: the engine has a second, harder step for when memory would go over its budget, which sends out what the GPU has finished with, oldest first, and there new memory marked as used would be kept while memory a frame needed moments ago went instead. So when new memory would reach the video-memory budget, or when less than 256 MB more than the new block is left in the engine's own over-budget test, new memory is entered as the engine does it and the waiting spare blocks are not marked; in that step they go first, as without the mod. Marks given earlier fade within a few frames, because memory a frame uses moves behind them in the list.

**Why the image can't change.** Where a block of memory lives (in video memory or sent out) decides only whether the GPU has to wait for it, never what is drawn: every frame gets the same memory with the same contents. What changes: a new block stays in video memory up to one waiting time (1-60 seconds) longer if nothing uses it. 0 = as the game.

---

### The mod's memory keeps step aside behind loading screens near the limit (`LoadPeakKeepsBack`, on)

**The problem.** After a fast travel or a save load the game could stay slower for a minute or two than after a fresh start. At the end of a load the old and the new area are both in video memory for about a second (in our tests 1.6 GB more than five seconds later). When that second passes what Windows gives the game, Windows moves part of the game's video memory to system RAM and brings it back over the next one or two minutes, and every new block of video memory made in that time waits in the same queue: 36-175 ms each, several times on a ride after a fast travel, none on the same ride after a fresh start. A fresh start's first load begins with an empty card and never passes the limit. Part of that peak is our own: the empty blocks `UploadMemoryKeep`, `GpuPoolKeepMB` and `GpuPoolSpareAhead` keep so that the next burst in play does not have to make them (0.4-0.5 GB in the peak second). This is the engine's and Windows' behaviour (also without the mod); the mod's keeps made it worse.

*Analogy:* moving house with the spare boxes still stacked in the hall: the hall is fullest exactly on moving day.

**What we did.** While a loading screen is up and the game's video memory (now, or its highest in the last minute) is within about 2.5 GB of what Windows gives it, those three keys work as the game does: their empty blocks are given back (the upload blocks only in frames that are still behind the screen, so the clean-up never lands in the first frame of play). After the screen they keep again and fill up by themselves. "Near the limit" is a size, not a share, because what a load holds twice is an area plus our keeps, whatever the card; the limit used is the lowest Windows gave the game in the last ten minutes, never less than 70 % of its highest. In our tests (4 + 4 fast-travel cycles): slow new blocks on the ride after the travel 20 against 7, drops of 50 ms or more 11 against 3; the loading screens were not longer.

**Why the image can't change.** The keeps only decide whether an empty block of video memory is kept or given back; nothing drawn ever sits in it. Going back to the game's own rule for the length of a loading screen is, by definition, what the game does. 0 = as before.

### The engine's own load memory goes back sooner behind the loading screen (`LoadPeakDrain`, on)

**The problem.** The biggest part of a load's peak is not the mod's: the engine makes 190-250 upload pages of 4 MB for the new area's textures (0.8-1 GB) and gives them back one a frame once they have been unused for 10 frames, so 120-230 of them (0.5-0.9 GB) are still held when the screen lifts, and are given back during the first ten seconds of play (each takes the graphics thread about 4-7 ms). Emptied ray-tracing blocks are kept 20 frames.

**What we did.** While a loading screen is up near the limit (as `LoadPeakKeepsBack`), the engine's own page clean-up runs up to four times a frame instead of once, with its own rules (only pages unused for 10 frames, never below the 24 pages `UploadMemoryKeep` keeps, so the first area after the screen still finds them); emptied ray-tracing blocks go after 2 frames; `GpuPoolSpareAhead` makes no spare there.

**Why the image can't change.** Only memory that holds nothing (an upload page the graphics card has finished with, an empty block) is given back earlier; which ones is decided by the engine's own rules. 0 = as before.

### Enough upload pages for a new area's textures, made ahead (`UploadPagePreGrow`, on)

**The problem.** When you ride into a new area, the new textures' data goes to the graphics card through the engine's 4 MB upload pages. A page can be used again only once the card has finished the frame it was last used in; when none is free the engine makes a new one, while it holds the lock every other streaming thread and the graphics thread need (3-4 ms a page in the driver). The engine keeps 5 pages (`UploadMemoryKeep` 24), a crossing needs 30-36 at once, so 6-18 are made in a row: one frame of 43-98 ms about a second after the crossing (the road to Fort Empire from Aleswell and three other spots in our play). Afterwards the engine trims the pool back within half a second, so the next crossing pays again.

**What we did.** The engine keeps up to 40 pages (24 while a loading screen is up near the video memory limit, and whenever video memory is tight), and when it holds fewer (a fresh session, after the mod gave memory back) a background thread makes the missing ones, one at a time, never during a loading screen or right after the engine made one itself. The page is made by the engine's own page function, run on a private copy of the pool's description with an empty page list (so it touches nothing the game uses), and handed to the pool with the engine's own "page finished" function under the pool's lock, a few microseconds. Epic made the same move (make it ahead, outside the lock) for its buffer pools in a later engine version.

**Why the image can't change.** The data the game writes and the card copies is the same; only which 4 MB page holds it can differ, and nothing drawn or simulated depends on that. 0 = as before.

### The engine's leftover load pages go back behind the screen (`UploadPageScreenRelease`, on)

**The problem.** A load makes about 180-250 upload pages in its last seconds (the new area's textures); the engine gives them back one a frame once unused for 10 frames, so 70-230 are still held when the screen lifts and go one a frame in the first 1-4 seconds of play, 4-7 ms of graphics-thread time each. Almost all of that (94-97 % in our measurement) is the driver's own release call, so it cannot be made cheaper, only moved; moving it to another thread made the first seconds of play worse in our tests.

**What we did.** Behind every loading screen, once the load has stopped making pages for 100 ms, the engine's own page clean-up runs several times a frame (within about 24 ms of extra graphics-thread time a frame) instead of once, with its own rules (only pages unused for 10 frames, never below the pages kept).

**Why the image can't change.** Only pages the graphics card has finished with go back, chosen by the engine's own rules; they go a few frames earlier, behind the screen. 0 = as before.

### The load's upload copies in system memory (`LoadStagingRam`, on)

**The problem.** At the end of a loading screen video memory peaks well above where it settles a few seconds later. The game has already freed the old place by then; most of the extra is the engine's upload pages: the new place's textures and buffers are first written to 4 MB upload pages and copied to the graphics card from there, and a page can only be reused once the frame it was used in is finished, so a long loading frame takes a new page per 4 MB (0.6-0.9 GB at the peak in our measurements). On AMD cards with Smart Access Memory these pages are video memory.

**What we did.** While a loading screen is up, a page the engine makes is made in system memory (CPU-cached, read by the graphics card over PCIe) instead. After the screen those pages are kept out of the engine's page choice while a video-memory page is free and the list is above its usual size, and given back first; the pages play needs are made in video memory ahead of time on our background thread (`UploadPagePreGrow`, when video memory is not tight). Where upload memory already is system memory (no Smart Access Memory / Resizable BAR) nothing changes.

**Why the image can't change.** The bytes written to a page and copied out of it are the same; only where the page lives differs. 0 = as before.

### LoadStagingRam's pages go back also when video memory is tight (`LoadStagingRamGiveBack`, our bug in 2.0.0)

**The problem.** `LoadStagingRam`'s pages are meant to go back in the first seconds after the screen, replaced by video-memory pages that `UploadPagePreGrow` makes ahead. When video memory is nearly full (an 8 GB card after most loads, or an emulated 8 GB budget in our tests), the engine keeps only its usual 24 pages and we make none ahead, so about 22 of the system-memory pages stayed for the rest of the session and served most of play's uploads over PCIe. On our PCIe 4.0 x16 card this made no measurable difference in GPU time (two runs each way with an 8 GB card's limit simulated); on a card with a narrower link it may cost GPU time, which we have not measured. Where upload memory is system memory anyway (no Smart Access Memory / Resizable BAR) it makes no difference.

**What we did.** In that case only (after a loading screen, video memory tight, some of those pages still there), our background thread makes the video-memory pages play needs, up to the 24 the engine keeps without `LoadStagingRam` (counted from a list that can be up to 2 pages stale, so briefly up to 2 pages more, trimmed again by the clean-up), and until there are enough of them the system-memory pages are placed behind the video-memory pages, so the engine picks a free video-memory page first. The engine's own clean-up then gives the system-memory pages back, one a frame. During a loading screen, and whenever video memory has room, nothing changes, so the lower peak during loads stays (all but the ~0.1 GB of pages the game keeps anyway: later loads start with 24 video-memory pages instead of about 2, which can put their peak up to about 88 MB above what it is without this key). While tight the replacement pages are made when an 8 GB card is already at or over its video-memory budget; on a real card that may make Windows demote other resources, which we could not test because our simulated budget has no such demotion.

**Why the image can't change.** As for `LoadStagingRam`: the bytes written to a page and copied out of it are the same; only which page is used and where it lives differ. 0 = as in 2.0.0.

### The ray-traced scene's list grows behind the loading screen (`RtSceneBufferGrowToPeak`, on)

**The problem.** On a loading screen the engine drops the ray-traced scene's list (see `RtSceneBufferKeep`), and the next area grows it back in 16 MB steps: one inside the screen, then two or three more in the first minute of play. After a load near the video memory limit each step can make the render thread wait 100-150 ms for Windows.

**What we did.** A growth while a loading screen is up is made at the largest size this session has already needed, at most twice what is needed (64 needed: 112 made), so one step behind the screen replaces the steps in play. In play the list grows as the game grows it.

**Why the image can't change.** The same argument as `RtSceneBufferKeep`: the engine builds the list into the start of whatever block it is given and everything that reads it uses the list's own offsets; only the spare room behind it differs (at most the needed size again, until the next door). 0 = as before.


### The distance-field brick atlas is not made smaller again (`DfAtlasKeep`, off)

**The problem.** The engine keeps the shapes of nearby objects for its distance-field lighting and shadows in one large 3D
texture (the brick atlas; 8 MB per layer, 64-256 MB in the world). Its size follows the highest slot in use, in both
directions: when an area unloads (a fast travel, a load) the engine makes a smaller atlas, and when the next area streams in
on the road it makes a larger one again and copies the old one over. Each new atlas is one block of video memory that the
render thread waits for; with video memory nearly full Windows has to make room first, and in our Fort Empire test that wait
was 140-176 ms a second after crossing into the new area (3-6 ms with room to spare), followed by a few slow frames.

**What we did.** When the engine would make the atlas smaller, the one it has is kept (at most the largest size this session
already had, and never above the engine's own target of 32 layers, 256 MB); the engine then takes its usual path for an
atlas of the right size. Growth is the engine's own step, as before.

**Why the image can't change.** Which shapes are in the atlas and where is decided by the engine's slot allocator, which
never looks at the texture's depth; a slot's position in the texture depends only on its width and height (128 x 128 slots,
unchanged). The depth only enters the texture coordinate as one over the depth, and both depths are powers of two, so the
lookup lands on the same texels bit for bit. Slots above what the engine would keep are never read. 0 = as before.

---

<a id="dfscenekeep"></a>

### The distance-field scene grows without a stall (`DfObjectBufferKeep`, `DfMappingReserve`, `DfAddSpread`, on)

**The problem.** The engine keeps a list of every object shape it uses for distance-field lighting and shadows (about 117 000
entries in the open world around Skingrad). When a far cell's grass and plants come in, one frame adds about 17 000 entries
at once (on the road at Ra'sava Camp, about 3 s before the cell crossing). In that frame the render thread also moves the
117 000-entry list in memory to a bigger place (4.5-9 ms) and makes the list's two video-memory buffers the next power of two
bigger (1.8-2.5 ms; the engine also makes them smaller again when the count falls, so a later pass pays it again), on top of
the work for the new entries. The frame then reaches the screen 28-43 ms after the one before: one sudden drop.

**What we did.** Three switches, each on its own. `DfObjectBufferKeep=1`: the two buffers are not made smaller again, and a
new area starts with room for at least 262 144 shapes (52 MB), or the largest size this session has needed (at most about
100 MB; about +26 MB in our rides), so even a fresh session does not re-make them at its first big step. The engine only
ever reads the entries below its count, which are written the same way: the picture is the same. `DfMappingReserve=1`:
behind a loading screen the list gets room for the largest count this session has had (plus an eighth) or a quarter more than
the area just loaded, with the engine's own reallocation, so it is not moved in a play frame later (+3.3 MB in our test; the
load itself also skips its 25 growth steps). Only the room changes: the picture is the same. `DfAddSpread=1`: when one update
would add more than `DfAddSpreadBudget` entries, the far ones (more than `DfAddSpreadNearM` metres from the camera) wait in the
engine's own queue for the next one to three frames, oldest first. Equivalent, not identical: far plants' or a far view's
lighting shapes arrive up to 3 frames later; where a far view replaces a cell, that far spot can have neither for those frames.
Our frame grabs across the Ra'sava step and a far-view swap showed no difference beyond the ride's own frame-to-frame change.

**Result (ours, 2026-11-27, 4K with frame generation, n = 2 per arm).** Ra'sava step: the frame interval was 41-43 ms in a fresh
game and 31-36 ms on a repeat pass; with `DfMappingReserve` 28-30 ms (fresh), with `DfObjectBufferKeep` 28-32 ms (repeat), with
`DfAddSpread` 24-26 ms (repeat; its largest update 1.9-4.1 ms instead of 6-17 ms). 0 = as before.

---

<a id="indirectargbufferpool"></a>

### Indirect argument buffers from the shared buffer memory (`IndirectArgBufferPool`)

**The problem.** Many draws and compute passes get their size from a small buffer the graphics card writes itself (an
"indirect argument" buffer). In the engine version the game uses (5.3) each such buffer is made as a separate block of
video memory with its own call into the graphics driver on the render thread, while every other buffer comes from the
engine's shared buffer memory. A ride makes hundreds of them: 401 on one ride to Bravil (ours).

**What we did.** The fix switches on the engine's own setting `d3d12.AllowPoolAllocateIndirectArgBuffers`, so these
buffers come from the shared buffer memory like the others. The setting can only be set while the game starts (the engine
then reads it at every allocation), so the fix sets it before the engine registers it: then it is the setting's starting
value, as in Unreal Engine 5.5 and later, where it is on by default (credit: Epic Games, UE 5.5, commit 97aba58adb). If the
engine has already registered it, the fix leaves it alone. A line for that setting in your own Engine.ini is applied after
it and wins. Epic had made these buffers separate in 2021 as a precaution against graphics card crashes; a fix for the same
problem in the engine's command handling followed the next day, years before the version the game uses.

**Why the image can't change.** The same buffers with the same contents are used by the same commands; only where they
sit in video memory differs. In our tests the separate blocks per ride went from 401 to 11 on the road to Bravil, and the
indirect-argument ones from 188 / 102 to 0 on the Imperial City flight and from 496 to 0 in our crash test (16 far
teleports), which ran clean; 7 views compared equal and video memory stayed within 0.1 GB. The gain is small: less
memory-creation work on the render thread; it removed no drop you would see by itself. The self-test finds the setting in
the game file (its name, how it is registered, its one use) and checks the start-up rules on it.
On by default; `IndirectArgBufferPool=0` switches it off (start-up only).

---

<a id="parallelfilereads"></a>

### Several file reads at once (`ParallelFileReads`)

**The problem.** Everything the game streams in comes out of its container file through the engine's file backend. On
Windows the engine version the game uses (5.3) has one reader for it: a thread that takes one queued 256 KB block, reads
it, waits for it, hands it on, and only then takes the next. A block that Windows does not have in memory takes
0.3-0.5 ms on a fast NVMe drive, so a burst of blocks costs that many times in a row, whatever the drive could do at once.
You see it where the render thread has to wait for such a burst: when a newly loaded area's materials first use their
virtual textures, the engine asks for the lowest-detail piece of each texture and waits until all have arrived, so that no
texture is ever drawn as a flat colour. At the waterfall on the road to Bravil that is 23-28 blocks, all requested within
0.2 ms; the reader needs 8-9 ms for them, and the render thread waits exactly that long (ours, with a probe that logs
every request and every read). The frame takes 30-33 ms instead of 17. It happens on the first visit in every game
session, because the blocks are read once and Windows has dropped them again by the next session.

**What we did.** The game opens the container in a mode that lets Windows take several reads at once. The fix replaces
the reader's one function with a version that starts up to N reads before it waits and then waits for the first one to
finish (or for a new request). Everything else is the engine's own and unchanged: the queue decides the order as before,
the blocks land in the engine's own read buffers, and finished blocks go to the same list the original puts them on, with
the same wake-up of the thread that unpacks them. A block that fails is tried ten times in all, like the original does.
The engine's own reader is called instead when its block cache is switched on (it is off in the game), when the drive
reports that it has to seek (a hard disk: several reads at once could keep an urgent block waiting there), or when the
file is not what the fix expects.

**Why nothing else can change.** The same bytes are read from the same places into the same buffers; the code that
unpacks and uses them is untouched. Blocks of one burst can reach that code in another order than they were started in;
it handles each block on its own (a piece that is spread over two blocks is put together by its position and counted
off), so the order does not matter. Like the original, the reader only returns to its caller when none of its reads is
still running. The fix checks the reader's whole function byte for byte before it replaces it: every position in the
engine's objects it uses appears in that code, except two (the file's size and its Windows handle), and those two are
checked against Windows the first time each container file is read (a disk file of exactly the size the engine
recorded). The self-test runs the replacement against stand-ins for the engine's objects and a real file: every block's
bytes, each request handed on exactly once, no read left running at a return, several reads really running at once, a
cancelled request, a read error, a failed read tried again, too few buffers, a request that arrives during a slow read,
and the cases that go back to the engine's reader.
With 8 in flight (ours; 16 was no better): the wait at the waterfall 8.1-9.1 ms -> 0.7-4.7 ms (it follows how many
blocks that moment needs), that frame 30-33 -> 23-29 ms (25 ms in the middle of our runs); over the whole ride to Bravil a world piece's block waited 9 ms instead of 19 ms (median) and a texture
piece's block at most 13 ms instead of 217 ms in 99 of 100 cases; 282,000 blocks, none failed. What is left of that
frame is other work (memory the graphics driver sets up for the new area). An urgent block that arrives while all 8 are
busy can wait a little longer than with the game's reader (about 1.6 ms instead of 0.9 ms by our reckoning); in our
measurements every kind of block arrived sooner. Unreal Engine 5.7 replaces this backend with a new one; ours is a
change to the 5.3 reader.
On by default (`ParallelFileReads=8`; a restart to change it from 0, then the number is live, 0 = the game's reader). Tested with the `version.dll` package; with OBSE64 it is installed the same way.

---

<a id="naniteinitialrootpages"></a>

### Nanite's page block starts big enough (`NaniteInitialRootPages`)

[Evidence](research.md#naniteinitialrootpages).

**The problem.** Nanite (the engine's detailed geometry) keeps the pieces it streams in one block of video memory, 576 MB at the start: a 512 MB pool plus room for 2,048 "root pages" that stay loaded. The first time a session needs more root pages, the engine makes a new, bigger block (608 MB) beside the old one, copies everything over in one frame and lets the old one go. On the Imperial City flight that happens at the same place every time, just past the Talos bridge. With video memory nearly full (4K) the new block has to wait until Windows has made room, and the game froze for up to about 1.7 seconds there.

*Analogy:* a library that, the first time it runs out of shelf space, builds a new hall next door and moves every book across in one night, while the doors stay shut.

**What we did.** At start-up the DLL sets the engine's own starting size, `r.Nanite.Streaming.NumInitialRootPages`, from 2,048 to 3,072 root pages: exactly the size of that first step. The block starts at 608 MB, so the step is never taken; if a session needs even more, the engine grows it as before. It is the same as the line `r.Nanite.Streaming.NumInitialRootPages=3072` under `[SystemSettings]` in Engine.ini, and such a line in your own Engine.ini still wins. It works on both routes (`version.dll` and OBSE64: both run before the engine reads its settings).

**Why the image can't change.** Where each page lies in the block depends only on the pool's size, not on the block's size; the bigger block only has unused room at its end, which nothing reads. Screenshots with and without the change matched. **The cost:** 32 MB more video memory from the first area on (the size a session reaches anyway past the bridge). `4096` would also cover the next step, for 64 MB.

**Measured (2026-10-22, the Imperial City showcase flight at the test PC's own play settings, each run a fresh game):** without the change, four of five runs froze past the bridge (long frames adding up to 121, 952, 1,333 and 1,739 ms; in the fifth the new block took 19 ms); with it (two runs, 4,096 and 3,072) the block was never re-made and there was no freeze (the worst frames of those flights 119 and 66 ms).

---

<a id="instanceclearreserve"></a>

### Clearing grass without re-copying its list (`InstanceClearReserve`)

[Evidence](research.md#instanceclearreserve).

**The problem.** Grass and other mass-placed plants are drawn as "instanced" meshes: one object holding thousands of
copies. When the game clears one as you move on, it writes a "hide" order for every copy into a list, growing the list a
little at a time. For a clump of 29,000 blades that list is moved to a bigger place in memory and copied some 30 times
in that one frame. Below Echo Mine 15 such clears happen in a 20-second walk, and the biggest stalled the game thread for
about 20 ms (56-64 ms frames under a 60 fps cap).

*Analogy:* writing a 30,000-line list on index cards and moving to a bigger box every time the box is full, instead of
taking the right box first.

**What we did.** Right after the game empties the list, the DLL makes room for exactly as many orders as the game is
about to write (the same count the game's loop uses), with the engine's own memory function. The game then fills it
without moving it.

**Why the image can't change.** Nothing you see: the same orders, in the same order. The list just has no spare room left over.
**Measured.** On that walk under a 60 fps cap (three runs each, taken in turn): time lost to frames over 25 ms 69-131 -> 46-57
ms, frames of 25 ms or more 17-22 -> 12-14.

---

<a id="ospagecache"></a>

### Spare memory blocks reused (`OsPageCache`)

[Evidence](research.md#ospagecache).

**The problem.** Unreal's memory manager gets its memory from Windows in blocks (64 KB pages for small objects, and
blocks of up to 16 MB for bigger arrays). When a block is no longer needed it goes onto a short list of spare blocks,
and the next request of exactly that size takes one from the list. The list holds only 64 blocks. With many threads and
many different sizes it is always full, so most blocks go back to Windows and fresh ones are requested a moment later:
in a town about 1,700 times a second each way (~450 MB/s), even at 480p. Each round trip costs two system calls
(9 and 19 microseconds on average in the game, because many threads do it at once) and, worse, every fresh block
arrives empty: the first write to each of its 4 KB pages is a page fault (about 60,000-110,000 a second in Cheydinhal,
and up to 16,000 in one frame when Kvatch's woods arrive). This "first write into fresh memory" was the floor every
optimisation of the collision work reached.

*Analogy:* a workshop that returns every empty box to the warehouse and orders a new one a minute later; each new box
has to be unfolded before use.

**What we did.** The two tiny functions through which the manager asks Windows for a block and gives one back are
redirected. A block it gives back is kept in a second, bigger list (up to 64 MB, at most half of it one size), and when
the manager's own list has no block of the size it needs, it gets a kept one of exactly that size (the most recently
kept first). Blocks unused for 5 seconds go back to Windows; all of them go back at once while Windows is short of RAM
or commit (`MemoryRelief`), when a request to Windows fails (then it is retried), or when the switch is turned off.

**Why the game can't change.** Only which addresses the blocks have and how much memory the
game keeps committed (at most 64 MB more). A recycled block still holds old bytes; it is handed only to the two
places where the manager would itself have handed out a spare block of the same exact size with old bytes, so no code
can depend on getting zeroed memory there. Everything else that asks Windows directly (the manager's own tables, the
per-thread caches, the 32 MB emergency reserve, blocks over 16 MB) still gets fresh memory, and the emergency reserve
is still given back for real. The fix checks both functions' code and that they go through the game's own
VirtualAlloc/VirtualFree imports, finds the manager's two calls by their shape, and stays out with a log line
otherwise. The self-test runs the cache with fake Windows functions: exact-size reuse, the cap, the per-size limit,
the 5-second trim, the low-memory flush, a failed request, the off switch, and eight threads at once (no block given
to two owners, every block back to Windows at the end).

**Measured (2026-10-16, with every call traced, Kvatch spot C flight in a new world, 480p, one running game,
ABBA):** page faults during the flight halved (19,000 -> 9,800 a second); in the 7.2 s around spot C the collision
index passes took 14-16 ms instead of 24-26, the trees' growth 9-12 ms instead of 17-19, the time over 16.7 ms
319-326 ms instead of 526-547, frames over 25 ms 7-9 instead of 12-15, the worst frame 38-41 ms instead of 48-49.
Cheydinhal canal at noon: page faults 4,800-5,000 a second instead of 105,000-116,000, but no measurable change in
frame rate or thread times there. At 4K with the test PC's own play settings (60 cap, frame generation) the index passes and tree
growth were again shorter (cisa 16-19 vs 19-23 ms, growth 10-13 vs 13-21 ms) but the frame counts stayed within noise.
Memory: the game's private bytes and working set rose by about the cap (0-60 MB) or less.

<a id="ospagecacheasyncrelease"></a>

### Large blocks handed back to Windows from a background thread (`OsPageCacheAsyncRelease`)

**The problem.** The blocks `OsPageCache` does not keep (those over its keep size, and the oldest ones it lets go when
it is full) are handed back to Windows by the thread that freed them, and for large blocks that call takes Windows
noticeable time. After a garbage collection pass the game destroys the objects it found unused a few milliseconds per
frame on the main thread, and their destructors free large arrays: in the slowest frames of our test plays and rides more than
a third of the main thread's samples in that clean-up were inside this call (in one 27 ms frame on the road to Bravil
these calls added up to several milliseconds).

**What we did.** With the key on, such a block goes into a queue instead, and one background thread hands the queued
blocks back with the same call, in the order they came. At most 4,096 blocks or 64 MB wait at a time; a block that does
not fit, or that finds the queue busy for more than a few microseconds, is handed back at once, as the game does, and
so is every block while Windows has less than twice `MemoryRelief`'s limits of RAM or commit free (checked every
second). The whole queue is handed back at once when the memory manager's request to Windows fails (then the request is
retried), while Windows is
short of RAM or commit (`MemoryRelief`), and when this key or `OsPageCache` is switched off. The thread runs at normal
priority, because Windows holds a lock of the game's address space during the call that the game's own threads need too.

**Why the game can't change.** The game has finished with a block before it hands it back, and its memory manager has
already taken it out of its own counts. Until the thread's call, Windows keeps the range reserved, so it cannot give the
same addresses to anything else, and nothing reads or writes it. What can differ is when the memory leaves the game's
committed memory and working set (by at most 64 MB, for as long as the thread takes to get to them), and that a new block gets
different addresses than it might have got; which addresses Windows hands out already varies from run to run.

<a id="navmeshbuildnobusywait"></a>

### Navigation tiles built only by free threads (`NavmeshBuildNoBusyWait`)

[Evidence](research.md#navmeshbuildnobusywait).

**The problem.** While the world streams in, the game builds the map its characters walk on (the navigation mesh) in the background, one tile at a time, 20-110 ms each. The engine's helper threads share one job list. When a helper has to wait for another job, it does not sit idle: it takes other jobs from the list and runs them meanwhile, and it cannot stop waiting until the job it took is finished. The characters' movement (Altar's steering, which runs on the helpers every frame) does such a wait, for a navigation query. If the helper happens to pick up a tile build while waiting, that character's movement for the frame is stuck until the tile is built, and the game thread, which needs all characters moved before it can go on, waits too. On the Silver Road at 4K this made an 84 ms frame while every other helper was idle. It is rare (about 4% of the tile-building time ran inside such a wait in a 4K run, far less at small sizes) but each time it is a long frame.

*Analogy:* a cashier waiting a moment for a price check starts unpacking a whole delivery pallet meanwhile, and the queue waits for the pallet.

**What we did.** The engine has a flag for jobs that must not be picked up while waiting ("do not run inside a busy wait"); the navigation tiles are started without it (in UE 5.3, and still in 5.5). The fix sets that flag where the tile job is started: one byte. The tiles are then built only by helpers that have nothing else to do.

**Why the image can't change.** Nothing you see or play: the same tiles from the same data, so the same paths. Only which helper builds a tile, and when within the frame, changes. In a test run all ~1,860 tile-building samples ran on free helpers, none inside a wait.

---

<a id="busywaitflagcheck"></a>

### The navigation wait check completed (`BusyWaitFlagCheck`)

[Evidence](research.md#busywaitflagcheck).

**The problem.** `NavmeshBuildNoBusyWait` marks the navigation-mesh tiles (the map the characters walk on, built in the background while the
world streams in; one tile takes 0.1-0.8 s) as "do not run me inside someone else's wait". A thread that waits for a job
may run other queued jobs meanwhile, and Unreal 5.3 checks that mark there, but only on the first job it takes: when that
one is marked, it puts it back, takes the next one from the queue and runs it without looking at its mark. When a
streaming burst has queued dozens of tiles, the next one is often another tile. In the Imperial City flight the thread
that was waiting was working on the characters' steering for the current frame, so the whole frame waited for the tile:
2.6 s once and 0.25 s once in four sampled flights, and the 75-130 ms "tick group 0" waits seen there before look the same.

*Analogy:* the rule says "a cook waiting for the oven may help with small jobs, but not with the big roast". The cook
checks the first ticket, sees "roast", puts it back, grabs the next ticket without reading it, and it is the next roast.

**What we did.** After putting a marked job back, the waiting thread now stops there and reports "nothing done", exactly
as when the queue is empty; its waiting loop then looks at what it is waiting for and tries again, and the next try
checks the next job properly. In the game file that is one byte in each of the four places where Unreal puts a job back
(a jump that was taken only when something had already run becomes a jump that is always taken, to the same place).

**Why the game can't change.** Every job still runs, with the same code and the same inputs; a
marked job runs on a thread that is free instead of inside a wait, which is what the mark asks for and what Unreal
already does for the first job it takes. Which thread runs a background job, and when, already varies from run to run
with thread timing. The tiles come out the same; the frame no longer waits for one. The self-test finds the four places
and switches them on and off.
`BusyWaitFlagCheck=1` in the shipped ini; it can be switched while the game runs.

**Measured:** Imperial City flight, small profile: tiles built inside a wait 6 in 10 flights without the fix (frame stalls of 82 ms to 2.6 s), 0 in 7 with it (largest tick-group-0 wait 29 ms); 4K FG test completed without a crash.

---

<a id="vtstreaminguploads"></a>

### Walls and roofs sharp sooner after a door (`VtStreamingUploads`, trade-off, off)

[Evidence](research.md#vtstreaminguploads). **A trade-off**: off by default (`VtStreamingUploads=0`), switched on only by
choice.

**The problem.** Walls, roofs and stairs of the open world use streamed ("virtual") textures: the picture is split into
small pages, and each frame the graphics card reports which pages it needs at which detail; those pages are read and
uploaded. The game uploads at most 4 streamed pages per frame. After stepping out of a door into a wide view that was
not loaded before (the Imperial City Waterfront from its lighthouse), hundreds of pages are wanted at once: walls 40 m
away come in blotchy, without mortar lines, and reach full detail seconds after the picture fades in (pull request
#34).

*Analogy:* a delivery van that may carry only four boxes per trip, with a whole street waiting for its furniture.

**What we did.** With `VtStreamingUploads=N` the number of streamed pages uploaded per frame is N (Unreal's own setting
`r.VT.MaxUploadsPerFrame.Streaming`, normally 4 in this game). No Engine.ini line can change it: the game's own
graphics settings set it after every ini file is read. So the fix finds where Unreal keeps the value and writes N,
and writes it again if the game's settings put the 4 back (that happens once, a few seconds after start-up, and when
you change graphics settings).

**What it changes.** The same pages are uploaded, sooner; once everything has arrived the picture is the same. What
you see during the first seconds after a door is sharper sooner, so this is not "same image" frame for frame. The cost
is more upload work in the frames that stream (see the measurements).

---

### Coarser foliage detail in dense places (`FoliageDetailTrim`, trade-off, off)

**A trade-off**: off by default (`FoliageDetailTrim=0`), switched on only by choice. It changes the picture slightly, on purpose.

**The problem.** In foliage-heavy places such as Aleswell the graphics card, not the main thread, sets the frame time. Trees, grass and rocks are drawn as Nanite geometry (Unreal's detailed meshes), which the engine simplifies as they get farther or smaller: a piece is drawn with fewer triangles once the error that simplification would add stays under a limit measured in screen pixels. At FSR Performance that limit was about 1.35 pixels of the upscaled picture, a lot of triangles for a forest of leaves.

*Analogy:* a map drawn with a finer pen than your eye can follow at that distance.

**What we did.** With `FoliageDetailTrim=1` the DLL sets the engine's own variable `r.Nanite.ViewMeshLODBias.Min` to 0.5, so the main view simplifies about 2.1 times more coarsely at FSR Performance, Balanced and Quality (the simplification error may reach about 2.8 pixels; 1.4 times at Native AA; no effect without FSR or DLSS upscaling). The shadows' own limit is not touched. A setting of 2 or higher acts as 1: a level 2 of our test builds also set `r.Nanite.MinPixelsPerEdgeHW` to 128, which left black holes on some large wall triangles (our bug, found before this key was first released), so it was dropped and the log says when it sees such a value. The variable is set at its own priority, so a line in your Engine.ini for it is overridden while this is on (a console command still wins); if the game's graphics settings put its value back, it is set again at the next area-streaming step. 0 puts the game's value back (a restart switches it on, then live).

**What it changes.** Distant and fine geometry (leaves, branches, rock edges) is slightly simpler. In our test settled stills stayed within the difference between two identical frames and no popping was seen in motion, but this is a look decision, which is why it is optional. Measured at 4K, FSR Performance, hardware ray tracing mode 3 on an RX 9070 XT: about 1.4 to 1.7 ms less graphics-card time per frame in dense foliage (preliminary: two measurements in one session; a smaller saving is expected elsewhere, not measured).

---

<a id="navlinkfast"></a>

### Navigation tiles linked with less searching (`NavLinkFast`)

[Evidence](research.md#navlinkfast).

**The problem.** The navigation map streams in as chunks; each chunk's tiles are fitted to their neighbours in one go, inside one frame. For every pair of neighbouring tiles (the other layers in its cell and the tiles of the four cells around it, both ways) the engine walks the tile's border edges, and for each one looks through all the polygons of the other tile for the ones that touch it. Most pairs have no border between them at all, and of the other tile's polygons only the few on the shared border can match. On roads where many chunks stream in, one chunk took several milliseconds, at the same places every time.

*Analogy:* checking every house on the next street for a shared garden wall, including the streets that are not next to yours.

**What we did.** For each tile the DLL notes once per chunk which sides its border edges face and which of its polygons lie on each side. A pair that cannot make a link (no border edge facing the other tile, or no polygon of the other tile facing back) is left out. For the other pairs, the game's own search runs once for each polygon on the shared border instead of over the whole tile, and the links it makes are numbered exactly as the game numbers them.

**Why the game can't change.** The game's own code makes every link, in the same order and with the same values, so the navigation map is the same and characters walk the same paths. The left-out pairs are exactly the ones where the game's search finds nothing. The maintainers' test build compared every search with the game's own one, byte for byte, in the game on long rides (no difference); the self-test does the same on random tiles. It changes nothing you see.

<a id="navquerypriority"></a>

### The path-search task no longer queues behind ray-tracing builds (`NavQueryPriority`, equivalent)

**The problem.** Every frame the engine's navigation system hands the characters' queued path searches to one task and,
later in the same frame, the game waits for that task to finish before it moves anything the searches read. Epic's
setting for that task (`TaskGraph.TaskPriorities.NavTriggerAsyncQueries`, default `bnn`) makes it a background task: it
may only run on the engine's background worker threads (11 of them on our 16-thread PC). While the world is busy those threads are all inside
ray-tracing pipeline builds, which the graphics driver runs one at a time and which take 20-200 ms each. The path search
(1-10 ms of work) waits in line behind them with idle normal worker threads beside it, and the game waits with it: on
our test flights along the public `showcase` route over the Imperial City waterfront, frames of 116 and 161 ms in 2 of
2 stock runs.

*Analogy:* a one-minute errand queued at the counter that serves only slow orders, while the express counter stands empty.

**What we did.** The setting is Epic's own (credit: Epic Games, Unreal Engine 5.3, `TaskGraph.TaskPriorities.NavTriggerAsyncQueries`; the same default in 5.4-5.7); the DLL sets it to `nnn` (normal thread priority, normal task priority), the
same as `TaskGraph.TaskPriorities.NavTriggerAsyncQueries=nnn` in your Engine.ini, through the engine's own console
variable call, on the game thread, when the first cell is added to the world (the same entry the streaming budget keys
use). A value you set yourself (Engine.ini, console) is kept; switching the key off puts back `bnn` only if the value is
still ours. The engine reads the priority every time it dispatches the task, so nothing needs to restart.

**Why the game can't change (equivalent, not bit for bit).** Only the worker thread that runs the task differs. It is the
same task over the same queued searches in the same order, each search is the same code on the same inputs, the game
still waits for the task to finish at the same place before it uses or changes anything the searches read, and the
results are handed back as before. One timing detail: when the game starts waiting it asks the task to stop after the
search in hand and the rest wait for the next frame; the task now usually starts before that, so it gets through more
searches in the frame (results arrive on the same frame or an earlier one, never later). The stock game already varied
here with thread timing. In the same flights with the key on those frames were gone and the per-thread costs and the
ray-tracing builds were unchanged. On by default since 1.6.0. Switching it on live works when its hook was
installed at start-up (this key, `StreamRegisterGranularity` or `StreamInBudget` on; the last two are on by default).

## Travelling: physics, when a new area arrives

<a id="physicstreetimeslicing"></a>

### Physics search tree rebuilt a little at a time (`PhysicsTreeTimeSlicing`)

[Evidence](research.md#physicstreetimeslicing).

**The problem.** The physics engine keeps a search tree of every solid object, so collisions and line-of-sight checks only look at objects nearby. When objects are added it rebuilds the tree in the background, a little each frame. But when more than 1000 changes are waiting (a whole newly loaded area), it rebuilds everything in one go, and the game waits for that at the end of the physics step: about 30 ms, a hitch.

*Analogy:* a library that re-shelves a few returned books every hour, but closes for the afternoon when a big donation arrives.

**What we did.** The limit goes from 1000 to 100000 waiting changes, so big updates are spread over frames like small ones. It is one of the engine's own settings (`p.Chaos.AccelerationStructureTimeSlicingMaxQueueSizeBeforeForce`); the DLL sets it and puts the game's value back when switched off.

**Why the game can't change.** The same tree is built either way, just over more frames. Until it is done, the engine looks up the new objects in a separate small tree of recent changes, so every collision and every line-of-sight check finds exactly the objects it found before.

**Effect:** at the spot on the test route where this happened, hitch time 48 -> 21 ms (two runs each).

**Bigger steps.** The tree is still rebuilt a little at a time, but "a little" was very little: 4000 objects per
frame, and the finished tree is copied to the game's side 100 KB per frame. When a forest streams in that takes one to
two seconds, and every object that arrives meanwhile has to be added to the new tree in the one frame the rebuild
finishes (`PhysicsFlushParallel`): the 25-45 ms hitch below Echo Mine. Each step now does ten times more of the work, in the
background, so a rebuild is done in a few frames. The bigger copy step is only used while a rebuild has a backlog
(it has run eight frames, or two thousand objects are waiting); in a quiet world the rebuilds swap at the game's own
pace, so nothing changes there. The same trees are built.

---

<a id="physicsflushparallel"></a>

### Collision catch-up on two threads (`PhysicsFlushParallel`)

[Evidence](research.md#physicsflushparallel).

**The problem.** The physics engine keeps two copies of its collision search tree (`PhysicsTreeTimeSlicing`): one for the physics
itself, one for the game's own checks (line of sight, the camera, footsteps). When a background rebuild finishes, every
object that arrived while it ran is added to both new copies before they are swapped in, first to one, then to the
other, while the game waits for that physics step. Walking down from Echo Mine towards Brotch Camp a whole forest
streams in at once, and that catch-up held 9,000-13,000 objects: 25-45 ms in one frame, the worst hitch of the walk.

*Analogy:* two clerks who must file the same pile of new cards into two card catalogues, and only one of them works while
the other watches.

**What we did.** When at least a thousand objects are waiting, the DLL lets a helper thread fill the game's copy while the
game's own code fills the physics copy (the two copies share nothing). The helper makes exactly the calls the game makes
for its copy, in the same order with the same values. Together with the shorter rebuilds of `PhysicsTreeTimeSlicing`, the largest
catch-up on that walk went from 32-36 ms to 7-8 ms, and the walk's worst frame from 56-57 ms to 33-36 ms
(480p, three runs each).

**Why the image can't change.** Nothing you see: both copies end up exactly as they would have, at the same moment. Only the wait is
shorter.

---

<a id="parallelstaticbodies"></a>

### Collision for woods and rock fields on several threads (`ParallelStaticBodies`)

[Evidence](research.md#parallelstaticbodies).

**The problem.** Forests, bushes and rock fields are "instanced" meshes: one object with hundreds of copies. When such
an area streams in, every copy that has collision gets its own physics body. The game makes them one after the other on
its main thread: for each copy it creates the physics object and its collision shapes, then adds them all to the
physics world. Below Kvatch's north cliff that is about 170 ms of main-thread time per pass, spread over a few frames,
and part of the drop to 30-40 fps there (2026-10-14).

*Analogy:* a builder who cuts every stone of a wall himself before laying them, while three helpers stand by.

**What we did.** The cutting is shared out: the game's own "create the bodies" step runs on a few helper threads, each
on its own share of the copies, while the laying (adding them to the physics world, which numbers them and files them
into the collision search tree) stays on the main thread, in the game's order. The first body of each group is still
made first and alone, as the game does, because that one also sets up things that are made only once (the physics
material). Groups with fewer than 64 bodies, and groups where some bodies already exist, are left to the game.

**Why the game can't change.** Nothing in the world: the same bodies with the same shapes, numbered and filed in the same order;
only where in memory they sit differs, which also varies from run to run in the game itself. The reasoning from
Unreal's source and the game's code is in the code's header. On by default (it installs when the game starts with `ParallelStaticBodies=1`; afterwards it can be switched off and on while it runs). The log
shows the time per body with and without it.

**Measured (2026-10-14, 4K with frame generation, three fresh games, Kvatch walls flight):** below the north cliff
37.4 rendered fps with it against 35.2 / 35.6 without, frames of 25 ms or more 126 against 158 / 154, the same image
(visual comparison "same"); on the Brotch walk no measurable change. No crash in any run.

**Two parts of this fix:**

- *The helpers' own tool boxes.* The game's memory manager gives each of its own threads a
  private stock of small memory blocks; a thread without one has to queue at a shared counter for every block. `ParallelStaticBodies`'s helper threads (and `PhysicsFlushParallel`'s) are the DLL's own threads, so they queued there for every one of the many small
  pieces a physics body is made of, and mostly waited for each other: four helpers made the bodies only about 1.3 times
  as fast as the main thread alone. Each helper first asks the game for its own stock, exactly as the
  game's threads do. Only where in memory the pieces sit changes. *Analogy:* the helpers each get their own box of
  nails instead of lining up at the one box the foreman keeps.

- *Filing while numbering.* After the bodies are made, the game numbers each one in the physics
  world and then files it into the collision search index, body by body. Now the main thread numbers them while one
  helper files them, in the same order, each one only after it has its number; the physics world is locked against
  everyone else until both are done, so nothing can look at a half-filed index. The game's own code does both jobs.

Measured (2026-10-14, 480p, Kvatch flight past the north cliff, one fresh game per run, 2 runs each way): making the
bodies 2.6-2.8 -> 1.5 microseconds each (95-102 -> 54-56 ms per flight), adding them to the physics world 2.2-2.3 ->
1.8-1.9 microseconds each (70-75 -> 58-61 ms): about 55 ms less main-thread time per pass below the cliff. The same
bodies in the same order in every run (36,475 made, 32,482 filed, no order mismatch). The frames there are still
held up by the physics step that follows (inserting the same bodies on the physics side).

---

<a id="pipelinedbodycreation"></a>

### Collision bodies handed over in batches (`PipelinedBodyCreation`)

[Evidence](research.md#pipelinedbodycreation).

**The problem.** When a wood or rock field streams in (Kvatch's north cliff, the Brotch walk, the Imperial City's stone
bridge and Waterfront), the frames in which its area is added to the world are mostly the main thread setting up the
collision of instanced meshes (trees, rocks, bushes): at Kvatch's spot C about 120 of the 140 ms that area costs the
main thread there. With `ParallelStaticBodies` that happens in three steps per mesh, one after the other: all its bodies are made (on
the helpers and the main thread), then all of them are numbered and filed into the physics world (`ParallelStaticBodies`), then all of
them are entered into the physics world's lists of which object owns which body.

*Analogy:* the bricklayer waits until the whole pallet of bricks is cut before laying the first one, and only starts
the paperwork when the last brick is laid.

**What we did.** The helpers now cut the bricks in small batches in wall order, and the main thread lays each group of
64 as soon as it is cut, does that group's paperwork, and goes on, while `ParallelStaticBodies`'s helper files the laid ones into the
search index right behind it. When the main thread gets ahead of the helpers, it cuts the next batch itself instead of
waiting. All of it runs with the game's own code: the game's step that hands the bodies over is simply run once per
group instead of once for the whole mesh, inside the same lock of the physics world that the game takes for it.

**Why the game can't change.** Nothing the game can see: every body is made the same way, gets
the same number, is filed and listed in the same order, and all of it happens in the same frame, inside one lock of the
physics world, so nobody sees a half-finished state (the reasoning, step by step against Unreal's source and the game's
code, is in the code's header). Only where in memory the pieces sit differs, as with `ParallelStaticBodies`. The self-test runs the
game's flow on stand-ins both ways for 300 random meshes and compares every body's numbering, filing and listing.
`PipelinedBodyCreation=1` (needs `ParallelStaticBodies=1` at start-up; filing runs on
the helper as part of `ParallelStaticBodies`); it can be switched while the game runs.

**Evidence.** The self-test checks ordering and results for 300 random meshes. An isolated timing measurement for this part is not available.

---

<a id="dirtytreequickinsert"></a>

### A quicker filing rule for new collision (`DirtyTreeQuickInsert`)

[Evidence](research.md#dirtytreequickinsert).

**The problem.** The physics world keeps a search index of everything that can be collided with, so that a footstep,
a line of sight or a falling object only tests what is nearby. Rebuilding that index takes a while, so the game does it
in the background; anything new or moved in the meantime goes into a small second tree of "recent changes", which
every search also looks in. When a wood or a rock field streams in, thousands of trees and rocks arrive at once
(below Kvatch's north cliff: 5,000-11,000 per physics step). For each one the game picks its place in that tree with
a thorough search over the whole tree (Unreal's "best sibling" branch and bound), and the main thread waits for the
physics step to finish those inserts: 13-22 ms in single frames there.

*Analogy:* a librarian who, for every returned book, walks the whole "returns" trolley to find the perfect gap, while
the queue grows; the books go to the real shelves at the next re-shelving anyway.

**What we did.** For that tree of recent changes only, the place is picked with the usual quick rule (walk down from
the top, always into the branch that grows least; stop where pairing is cheaper, as in Box2D's dynamic tree). After
that, the game's own code does the insert as before (new branch, bounds, its own rebalancing). The main tree, the
tree of moving objects and everything else keep the game's own search.

**Why the game can't change.** The tree holds exactly the same entries with exactly the same
sizes; only how they are grouped differs. Every collision search visits every entry whose box touches what is
searched, whatever the grouping, so it finds the same things; the grouping only decides in what order they are
visited, which matters only between two hits at exactly the same distance or for the order of an unsorted list. The
game already varies this grouping from run to run: it checks whether the background rebuild has finished without
waiting for it, so which entries sit in the main tree and which in the recent-changes tree, and how both are shaped,
depends on thread timing. The next rebuild is made from the full list of entries, not from this tree, so the
difference ends there. The old engine (quests, AI, scripts) does not use this index at all.
Checked in the game: on foot down the slope through the streaming area, the character's path is the same with and
without it. Byte patterns check the tree's layout in the game's code; if anything does not match, the
fix stays off and says so in the log. `DirtyTreeQuickInsert=1` before the game starts; afterwards it can be switched off
and on while it runs.

**Measured (2026-10-14, 480p, Kvatch flight past the north cliff, one held game, 3 runs each way interleaved):** the
physics step's index work below the cliff 51-58 ms instead of 88-96 ms, its longest step 23-29 ms instead of 38-41 ms,
adding the bodies on the main thread 1.0 instead of 1.8 microseconds each (the main thread waited 20 instead of 44 ms
for the inserts, with pipelined scene addition); below the cliff the worst frame 52-54 ms instead of 56-59 ms, frames of
33 ms or more 6-7 instead of 9-10, time over 16.7 ms 303-387 ms instead of 400-438 ms. Whole flight: time over 16.7 ms
363-471 instead of 490-504 ms.

---

<a id="bulkindexinsert"></a>

### New collision filed as one branch (`BulkIndexInsert`, `PhysicsInternalFlushParallel`)

[Evidence](research.md#bulkindexinsert).

**The problem.** `DirtyTreeQuickInsert` made the "recent changes" tree of the physics search index quicker to file into, but each new
entry still goes in on its own: find a place, add a branch, then walk up to the top of the tree refitting and
re-balancing every level. When a wood streams in below Kvatch's north cliff, the physics step does this 4,500-5,300
times per frame, and 8,000-11,000 times in a frame where a rebuilt index is swapped in; the same happens on the main
thread when it takes over a new copy of the index, and on `ParallelStaticBodies`'s helper while the main thread adds bodies.

*Analogy:* the librarian files every returned book on its own, walking to the shelf end each time; instead the whole
trolley is wheeled to one spot and sorted there in one go.

**What we did.** During one such pass (the step's filing of new bodies, its two catch-up passes after a rebuild, the
main thread's catch-up, `ParallelStaticBodies`'s adds), each new entry is hung on one branch that belongs to the pass, with the game's
own code (the game's leaf, the game's free lists, the entry's bookkeeping exactly as the game makes it), without the
walk to the top. At the end of the pass that branch is re-linked into a balanced shape (entries sorted along a
space-filling curve, split in halves), still inside the same call. Separately, `PhysicsInternalFlushParallel` acts in a frame that swaps in a rebuilt
index, the game files the frame's new bodies into the old index only after catching the new one up, one after the
other although the two passes touch different trees; this runs them side by side.

**Why the game can't change.** Exactly the same entries with exactly the same sizes, each in the
same leaf the game made for it; only how they are grouped differs, as with `DirtyTreeQuickInsert`, which the game itself varies from run
to run and only until the next background rebuild. The tree is complete and valid after every single entry, also in the
middle of a pass, and every change is made inside the same call (and lock) as the game's own changes, so nobody can see
a half-finished tree. The old engine does not use this index. `PhysicsInternalFlushParallel` preserves identical results: the two passes write different
structures and only read the bodies. Checks of the tree's layout run before every entry and before the re-link; on any
surprise that tree goes the game's way for the rest of the pass. Self-test: a model of Unreal's tree on the game's
layout, 400 random passes filed both ways: the same entries and sizes, valid in mid-pass, no lost or doubled nodes.

**Measured (2026-10-15, 480p, Kvatch flight to the north cliff, one held game, 3 + 2 runs interleaved):** the physics step's index work below the cliff 33-42 ms instead of 55-58 ms (filing the new
bodies 0.55 instead of 0.95 microseconds per change; the largest catch-up step 7.5-11.8 instead of 12.7-13.5 ms). The
frames there do not get measurably better at 480p (time over 16.7 ms 257-310 vs 262-321 ms, worst frame 52-55 vs
50-51 ms): the main thread's wait for the physics step in those frames is now mostly an earlier, single-threaded part
of the step (the physics side of handing the new bodies over, 70-82 ms per arrival, single frames up to 13-16 ms),
which runs before the index work. `PhysicsPushParallel` targets that intake. At the test PC's own play settings
(4K, frame generation, 60 fps cap, one run each) the same: no change beyond noise. No regression on the Brotch and
Imperial City flights, the same path on foot through the streaming area, and the same image (SSIM 0.98).

---

<a id="physicspushparallel"></a>

### New collision taken in by the physics side in one go (`PhysicsPushParallel`)

[Evidence](research.md#physicspushparallel).

**The problem.** When a wood or rock field streams in (Kvatch's north cliff, the Brotch walk, the Imperial City's stone
bridge and Waterfront), the main thread registers thousands of new collision bodies and hands them to the physics side.
The next physics step starts by taking them in, on one thread, one body at a time: make the body's slot in the physics
world (every one of the world's ~50 per-body lists grows by one, and ~12 overviews of those lists are rebuilt), copy its
shape and position in and work out its bounds, then file it. Below Kvatch's north cliff that is 4,000-5,000 bodies in a
frame, 12-14 ms (60-83 ms over the whole arrival), and the main thread waits for it while the other cores are idle.
`DirtyTreeQuickInsert` and `BulkIndexInsert` made the later part of that physics step quicker; this is the part before it.

*Analogy:* the clerk who books in a delivery opens a new page in every ledger for each parcel separately, and unpacks
each parcel himself; now he opens the pages for the whole delivery at once and has helpers unpack while he writes.

**What we did.** For each run of new static bodies in a hand-over: (1) the game's own code makes all their slots in one
call instead of one call per body, and the overviews are rebuilt once; (2) helper threads copy each body's shape and
position in and work out its bounds, with the game's own functions, while the physics thread goes through the bodies
in the game's order and does everything else exactly as before (filing into the search index, registration, the
physics world's lists); it waits for a body's helper work (or does it itself) when it reaches that body, and skips the
calls the helper already made.

**Why the game can't change.** Nothing the game can see: the slots, numbers and ids come out in
the same order with the same values (the game's own function makes them, just for several bodies at once; in between,
the game's code only works on the bodies already made and reads none of what the batch changes), each body's shape,
position and bounds are computed by the same game functions from the same data (a helper touches only its own body;
the shapes themselves are shared read-only), and everything that is filed, listed or numbered is done by the physics
thread in the game's order, in the same step. Only where in memory things sit and how much spare room the lists keep
differ, which the game does not keep the same from run to run either. A verification test ran the
game's own bounds update again after the helper's and compared the results bit for bit: 35,000 bodies at Kvatch,
0 differences. The self-test runs the game's hand-over loop on stand-ins (new, existing, skipped and moving bodies mixed)
400 times both ways and compares every body and the order of every filing. `PhysicsPushParallel=1` before the game
starts (2 = only the one-call slot making); afterwards it can be switched off and on while it runs.

**Measured (2026-10-15, 480p, Kvatch flight to the north cliff, one running game per comparison, on/off interleaved):**
the physics side's intake below the cliff 26-28 ms instead of 59-60 ms per arrival (the biggest single frame's 6.2-6.5
instead of 12.6-13.6 ms; batching alone, without bounds on the helpers: 33-45 vs 69-83 ms). Frames below the cliff over
five on and five off runs: time over 16.7 ms 272 vs 323 ms (-16 %), frames of 33 ms or more 4.8 vs 6.6 per flight, worst
frame about the same (51-55 ms: what is left there is other work). No regression on the Brotch and Imperial City
flights; the same image (only the animated night sky differs between two captures).
At the test PC's own play settings (4K, FSR Performance, frame generation, 60 fps cap; one fresh game per run, two on, one off):
below the cliff time over 16.7 ms 369 / 374 vs 427 ms, frames of 33 ms or more 4 / 4 vs 6, the intake 30 ms per arrival
(biggest frame 7 ms).


<a id="physicsqueueshrinkonce"></a>

### Collision change list shrunk once (`PhysicsQueueShrinkOnce`)

[Evidence](research.md#physicsqueueshrinkonce).

**The problem.** The main thread keeps a list of every collision change it has made (a body added, moved or removed)
until the physics side has taken it into its search index. Every few frames the physics side hands over a freshly built
index, and the main thread, at the end of its frame, goes through its list: changes the new index already contains are
dropped, the rest are applied. Dropping an entry calls Unreal's "give back unused room" rule for lists, which, once
about 228 entries have been dropped, copies the whole remaining list into a new, smaller block. When a forest streams in
the list holds 9,000-12,000 changes and nearly all of them are dropped: some 45 copies of a list of up to 0.8 MB, each
into fresh memory from Windows. At Kvatch's wood (spot C) that took 4-7 ms of the main thread in each of two or three
frames.

*Analogy:* clearing 10,000 finished tickets off a board, and after every 228 moving the rest onto a smaller board.

**What we did.** While the main thread goes through its list, dropping an entry no longer shrinks the list; when it is
done, the game's own shrink is called once, which gives back the unused room in one step.

**Why the game can't change.** The list holds the same changes in the same order and the same
count at every moment, and the main thread applies the same changes in the same order; only the list's spare room
differs while it is being gone through, and afterwards the game's rule has been applied to the final count. Nothing
keeps a pointer into the list across a drop (the game reads it again each time). The fix finds the one call by its
code shape, checks that it belongs to the function the main thread's hand-over jumps to (the program's own unwind
tables) and that the shrink is the expected one (entries of 72 bytes, the 16 KB rule), else it stays off with a log
line. The self-test runs 300 random hand-overs with and without the fix and compares the applied changes and the list
after every drop. It rides on `BulkIndexInsert`'s hook of the hand-over, so it is installed when the game starts.
`PhysicsQueueShrinkOnce=1` turns it on; it can then be switched while the game runs.

**Measured (2026-10-15, Kvatch flight over spot C, 480p, one held game, five runs each way):** the main thread's
hand-overs at C 1-4 ms in all instead of 11-20 ms; each big one (10,000 changes) under 1-2.6 ms instead of 4-6.7 ms. The
frames that carry them 21-27 ms instead of 24-32 ms. At the test PC's own play settings (4K, FSR Performance, frame generation, two
runs each way) the main thread's hand-overs at C 1.3-1.4 ms in all instead of 9.5-15.1 ms; the frame totals there are
within the run-to-run noise. No change on the Brotch walk.

<a id="physicsdestroybatch"></a>

### Removed collision taken apart faster (`PhysicsDestroyBatch`)

[Evidence](research.md#physicsdestroybatch).

**The problem.** When the cells behind the player unload, World Partition takes their big instanced meshes (fields of
rocks and trees with 1,000-2,500 collision bodies each) out of the physics world, one mesh per frame. The physics side
removes each body in two pieces: the next physics step first disables it, and at the end of that step the engine's
`DestroyPendingProxies` takes it apart, about 3.4 microseconds per body. The main thread waits for that step before it
can finish its frame, so where a lot unloads at once (the Imperial City's stone bridge) several frames in a row wait
8-14 ms for physics. Of those 3.4 microseconds, 1.4 go to deleting the body's leftover objects (its main-thread copy,
shapes and physics object) and 0.35 to rebuilding the physics lists' indexes ("views") after every single removal.

*Analogy:* a removal crew that, after taking out each shelf, also carries the packing to the bin and re-prints the
floor plan, one shelf at a time.

**What we did.** Only inside that function, and only when 256 or more bodies are waiting: the leftover objects are
deleted by one helper thread while the step goes on with the next body, and all of them are gone before the function
returns (still inside the physics step); the indexes are rebuilt once after the loop instead of after every body. With
fewer than 8 logical processors there is no helper (only the single rebuild), and if the helper ever holds the step up
(three waits over 1 ms, e.g. on a PC busy with something else) its part switches itself off for the session.

**Why the game can't change.** The objects handed to the helper can no longer be reached by anything: the main thread
dropped them when it unregistered the bodies, the physics command cleared their handles, and the stock game deletes
them at exactly this point, so nothing later can touch them. Deleting one touches only its own parts, thread-safe
reference counts and, in one place, the physics side's list of changed bodies, which it leaves at once when the body is
no longer on it (checked before handing it over; otherwise it is deleted as before) and which is guarded by the game's
own lock, as for the stock deletion. The indexes are rebuilt from the physics lists alone and nothing in the loop reads
them, so one rebuild at the end gives the same indexes as the last of the stock rebuilds. Not used when other kinds of
physics objects (geometry collections, cluster unions) are waiting, whose clean-up reads them. Only the order and the
thread of the memory frees change, which already vary from run to run. The fix finds its three call sites, the offsets
it reads and the destructor it hands over by their code shape; anything unexpected leaves it off with a log line. The
self-test runs the function with fake bodies in every mode, with two and three physics scenes at once, a sleeping and a
missing helper and the switch-off: every object deleted exactly once, before the function returns.
`PhysicsDestroyBatch=3` turns it on (2 = the single rebuild only, 1 = the helper only); installed when the game starts,
then it can be switched while the game runs.

**Measured (2026-10-23, the Imperial City showcase flight at the test PC's own play settings: 4K, FSR Performance,
frame generation, 60 fps cap; one held game, switched live, four flights each way in two A-B-B-A blocks):** taking a
body apart 3.7 -> 2.0 microseconds; the longest single call 12 -> 6 ms; the main thread's waits for physics 950 -> 770 ms
per flight, and their part in frames of 25 ms or more 365 -> 260 ms (every run with the fix below every run without). At
the stone bridge (outbound) frames of 25 ms or more 14 -> 11.5 per flight, the worst one 41 -> 32 ms. Over the whole
flight that is about 5 % of the time slow frames cost; the frame totals (time over 16.7 ms, frames of 25 ms or more)
moved the same way but stay within the run-to-run noise. The same image: the change is inside the physics step and
leaves the same physics state.

<a id="bodyremovalspread"></a>

### Collision of the area behind you taken down over a few frames (`BodyRemovalSpread`, equivalent)

**The problem.** When you ride away from a stretch of land, World Partition removes its fields of rocks and plants. Each
holds hundreds of small instanced meshes with invisible collision bodies, and the engine's unit of work is one whole
object with all its meshes, so 7,000-26,000 bodies at one place (Bravil and Kvatch roads) go in a few frames; the next
physics steps take them apart while the main thread waits for them (frames up to about 40 ms in lab rides). The engine's own
settings for this (`s.LevelStreamingComponentsUnregistrationGranularity`, the unregister time limit) do not split it.

**What we did.** When those bodies are removed during the level's removal, their entries in the physics scene's
component maps are removed at once (the first thing the game's own removal does), and the bodies wait in a queue; at the
end of each following frame (after the actors' tick, where the game removes bodies too) the game's own code takes them
down: at least 500 a frame, and each one within 30 frames (half a second at 60 fps); bodies of an object that no longer
exists go first. Only bodies at least 50 m from you (all those we saw were 96 m or more away), and only while you play:
behind loading screens it is the game's way. When a world is torn down (a load), its queued bodies are taken down first,
while the physics scene is still whole. It needs `NpcCreationPacing`'s frame hooks; every place in the game's code is
found by its byte pattern, and anything unexpected leaves it off with a log line.

**What changes (equivalent, not identical).** Nothing you see: the meshes leave as before. For up to half a second the
far, out-of-reach collision of an area you left is still in the physics world; something far away could still touch it
in that time (a hit on it then names no object, as a hit can in the game). The same bodies are taken down by the same
code, only in later frames. `BodyRemovalSpread=0` is the game's way (live).

**Measured (lab: one PC, scripted rides at low resolution on routes not in the public benchmark, the Kvatch road from a
play session and cuts of `bravil-road`; the moments of removal only):** Kvatch road frames of 30 ms or
more about 2 per pass -> 0, the worst 35-36 -> 20-24 ms, time over 16.7 ms -62..-88 %; the Bravil road's three places
72 -> 15-33, 69 -> 27-41 and 30 -> 12-16 ms over 16.7 ms; after a teleport no worse than the game.

<a id="streamregistergranularity"></a>

### A new area's objects added one at a time between time checks (`StreamRegisterGranularity`, equivalent)

**The problem.** When a new area streams in, the engine adds its objects a few milliseconds per frame, but it looks at
the clock only after every 10 objects (`s.LevelStreamingComponentsRegistrationGranularity` 10). On a wooded slope 4-5 of
those 10 can be grass or rock fields with about 1,000 collision bodies each: one 9-14 ms piece of work, and a slow
physics step in the next frame (frames of about 44 ms on the Kvatch road, lab rides).

**What we did.** While you play, that setting is 1 (the engine's own variable, set the way the game sets its own value),
so the engine looks at the clock after every object and the same work goes into more, shorter frames. Loading screens
keep the game's 10 (there the engine adds everything in one go anyway, and a smaller step only costs time). If your
Engine.ini or the console sets the variable, yours is kept.

**What changes (equivalent, not identical).** The same objects are added in the same order by the engine's own code. An
area is drawn only once all its objects are in, so a newly streamed-in area appears about 0.1-0.3 s later (what the
game itself shows at about 40 fps). Measured in the lab on the Kvatch road's arrivals (a route from a play session, not in the public benchmark): frames of 30 ms or more 8 -> 0, time over
16.7 ms -42 % at your kind of settings, -50 % at low resolution; door loading screens as before.
`StreamRegisterGranularity=0` is the game's 10 (live).

<a id="streaminbudget"></a>

### A smaller per-frame budget for a new row of cells (`StreamInBudget`, equivalent)

**The problem.** Riding across the land, a whole row of cells streams in at once. The engine reads their files up to
5 ms per frame (`s.AsyncLoadingTimeLimit`) and then adds their objects to the world up to 4 ms per frame
(`s.AdaptiveAddToWorld.AddToWorldTimeSliceMax`, the game's own values), and the next physics step takes the new
collision bodies at the same rate. On top of the frame's own work that gives a burst of 22-29 ms frames (Memorial Cave on
the east road, `bench/scenarios/east-memorial.json`; ours).

**What we did.** While you play, the two budgets are lower: 1 = 1 ms for adding objects and 3 ms for reading files,
2 = 2 ms and 3 ms (the engine's own variables, set the way the game sets its own values; loading screens keep the game's
4 and 5 ms; if your Engine.ini or the console sets either variable, yours is kept). The idea is Epic's: Unreal Engine 5.6
gives streaming one shared time budget per frame (`s.UseUnifiedTimeBudgetForStreaming`); this does the same with 5.3's
own two settings.

**What changes (equivalent, not identical).** The same files and objects, in the same order, by the engine's own code,
spread over more frames: in our runs at 4K with frame generation (60 fps cap) the burst's slowest frame went from 28.8 to
22.4 ms with 1 (22.6 with 2), and the time over 16.7 ms in the burst from 118 to 21 ms. The price: the far cells of the
row finish later, by about 0.8 s with 1 and 0.15 s with 2 (they stream in from hundreds of metres away); door loading
screens took as long as before. Over a longer ride the total streaming work is the same and every backlog drains.
`StreamInBudget=0` is the game's budgets (live).

**When the frame is already long (`StreamInHeavySkipMs`, part of `StreamInBudget`, on by default at 17).** The budget above is
the same in every frame, but some frames are already long when the next piece of a cell is due: a big physics step, or
a crowd, used the time. With `StreamInHeavySkipMs=17`, when the main thread is already 17 ms into the frame (and at
least 4 ms over its usual time at that point) at the moment the game would add the next piece of the cell it is
building, that piece waits one frame. Only a cell the game has already started is paused, and only that one: the game
works on one cell at a time, and the others wait for it in the stock game too; the cell that follows is picked by the
game when this one finishes, as in the stock game. The
result is equivalent, not identical: the cell is paused for a frame, then goes on as the game would and is complete a
few frames later (with `StreamInBudget=2` a few frames more, because the engine's adaptive slice starts small again after
a frame without work). Never two frames in a row, at most 8 pauses per cell, never behind a loading screen, and a wait
for streaming to finish is never held up (the game calls again within the same frame, and that call goes through). Nothing
is half built and nothing is skipped for good. It reads the cell in progress from the engine's own world object, at the
place the game's code reads it (found by byte pattern; without it the key does nothing, with a log line), and needs
`NpcCreationPacing` for its frame clock (off without it, with a log line). It only moves work out of frames that are
already slow, so it cannot make the frame with the physics step itself shorter. Measured on our test ride past Memorial
Cave (4K, the player's settings, 4 rides with the key at 17 and 4 without, alternating): in the stream-in burst the frames
of 20 ms or more fell from 73 to 21 and those of 25 ms or more from 6 to 0; the slowest frame of the burst was about 2 ms
shorter (23.0 vs 25.3 ms on average), because what is left in it is the game's package loading, which this key does not
touch. Our test rides had no sudden drop in the burst with or without the key; the drops it is meant for happen in play,
where the frame is busier.

<a id="streamoutendplayslice"></a>

### A cell behind you leaves the world over a few frames, as in Unreal Engine 5.6 (`StreamOutEndPlaySlice`, engine behaviour)

**The problem.** When a cell behind you is streamed out, the engine (`UWorld::RemoveFromWorld`) takes its objects'
parts out of the world over a few frames, within its own limit of 1 ms per frame. The call that takes out the last part
then tells every object of the cell that it is leaving (`AActor::RouteEndPlay`), all of them at once, with no limit. In
this game many of those objects unhook themselves there from lists the whole world shares (the game mode's and the game
instance's event lists); each unhooking walks the whole list, so the more is loaded, the longer it takes: one frame of
4-14 ms per cell on a 15-minute ride (16 slow frames, 3 of the ride's 9 frames of 33 ms or more; ours). Epic added a way
to spread exactly this step in Unreal Engine 5.6.0 (commit dfeb9ecce7, `s.LevelStreamingRouteActorEndPlayForRemove-
FromWorldGranularity`, off by default there); this game's engine (5.3) does not have it.

**What we did.** Epic's design, written as one hook on the engine's call that takes out the cell's parts: once the last
part is out, the "leaving" calls are made N objects at a time (`StreamOutEndPlaySlice=N`), and the engine's own 1 ms
check runs between those batches, as in 5.6. When every object has been told, the engine's own finishing code runs as
before (it finds them all done), in the same order.

**What changes (equivalent, not identical).** The same objects get the same call in the same order, and nothing else is
moved. The cell is already hidden and its objects stopped updating at the start of the removal (the engine does this for
streamed cells), so nothing you see changes; the cell leaves the world's list a few frames later, and the next cell
behind you waits for it as it always waits for the one before. Loading screens: the game lifts the engine's limit there,
so everything still happens in one frame. A blocking removal (the engine waiting for streaming to finish) goes the
engine's way. `StreamOutEndPlaySlice=0` is the engine's way (live; installed at start-up).

### Placed objects checked for what they touch once, at the end of their set-up (`FlowOverlapsOnce`)

**The problem.** When a cell is added to the world, the game sets up each object placed in it (plants, rocks, chests,
doors, clutter) in one call. Inside that call it switches each of the object's collision settings four times and back
to where it started (a pickable plant: its own setting, "block everything", its own setting, "no collision", its own
setting). After each switch the engine (UE 5.3, `UPrimitiveComponent::SetCollisionProfileName` with its default "update
overlaps") asks the physics scene what the object now touches: four full checks per object part, and only the last one
decides what it touches afterwards. These checks take most of the time of the set-ups.

**What we did.** While that set-up call runs, an object part that touched nothing when the call first asked to check it
is not checked after each switch; it is noted (once, in the order of its last switch), and when the call returns each
noted part that is still in the world gets that same check once, with its final setting. A part that already touched
something is checked after every switch, exactly as before. This is the engine's own rule for grouped moves: inside an
`FScopedMovementUpdate` Unreal Engine (5.3, and still in 5.7) does not check after each change but once when the group
ends; the game's set-up call was not wrapped in one.

**What changes (equivalent, not identical).** What every object touches afterwards (and what touches it) is what the
game's last check computes: nothing else runs on the game thread inside that call, so the final check sees the same
world. In our state checks on two rides, the objects' contacts after each set-up were the same as the game's (on the
longer ride in every one of its set-ups). What disappears are the "started touching / stopped touching" notices for
contacts that existed only between two switches inside the call. We read the game's listeners to those notices (every
one in the game's own code, and the Blueprints we met on our test rides): the weather and sound boxes, door and light
volumes, the butterflies and the crawling insects react only to the player, the trap and character listeners only to characters, and the rest
(a placed object's water state, a trap's target list) is set by the first notice and undone by the second. In our test
rides the set-ups took 13 to 33 % less time; we measured no change in frame rate. `FlowOverlapsOnce=0` is the game's way
(live; installed at start-up).

## Travelling: characters and cells

<a id="npcfadeinnorebuild"></a>

### Characters fade in without being rebuilt every frame (`NpcFadeInNoRebuild`)

[Evidence](research.md#npcfadeinnorebuild).

**The problem.** Every character the game spawns (arriving in a town, stepping out of a door, a guard on patrol coming into range) fades in over about 1.25 seconds with a screen-door "dither" pattern. The remaster stores the fade amount on every piece of the character (body, head, clothes, armour, weapons) and, whenever it changes, tells the engine that piece's whole drawing setup is out of date. The engine then throws that setup away and builds a new one, including a fresh ray tracing copy of the animated mesh. During a fade the amount changes every frame, so every piece of every fading character was rebuilt every frame. On Anvil's docks, where dozens of characters appear when you step outside, that came to about 160 pieces rebuilt some 50 times each and more than a gigabyte of extra video memory for a few seconds; on a 16 GB card it went over the budget Windows gives the game. Unreal then shuffled memory in and out every frame and the game froze for 2-3 seconds.

*Analogy:* repainting a whole wall every time you want it one shade lighter, instead of turning the dimmer.

**What we did.** When the fade amount changes on a piece that is already drawn and has nothing else pending, the DLL writes the new amount into the copy the renderer reads and asks the engine to re-send that piece's per-object data to the graphics card: the route the engine uses for other per-object values a material can read. Anything else (the piece isn't drawn yet, it is already being rebuilt for another reason, the fade switches on or off) goes the game's way, as before.

**Why the image can't change.** The graphics card receives the same fade amount in the same frame; only the needless rebuild is skipped. Held side by side at every fade amount from none to fully invisible, with the fix on and off, the pictures are the same, and a memory trace shows the renderer's copy follows the game's value every frame.

**Effect** (Anvil docks, 4K, FSR Performance, frame generation; four runs off/on/on/off):

| | Off | On |
|---|---|---|
| Game video memory at a dock exit (peak) | 12.9-13.1 GB | 11.2-11.5 GB |
| Seconds over the video memory budget per exit | 2.0-2.75 | 0 |
| Frame rate in the seconds after stepping out | 18.5 / 46.3 fps | 52.3 / 66.9 fps |
| Walking the docks | 78.1 fps | 95.4 fps |

---

<a id="npccreationpacing"></a>

### Far-away characters created a piece per frame (`NpcCreationPacing`)

[Evidence](research.md#npccreationpacing).

**The problem.** The game's world logic (the original Oblivion engine, on its own thread) decides which characters exist; the Unreal side builds them. When you travel and a new strip of land loads, every character in it is created at once: for each one the game thread spawns the Unreal character (body, animation setup, AI), then its head and headwear, and one frame later swaps in the real body and head meshes (a second animation setup), adds each piece of clothing (a robe alone is 14 ms) and the hair. That is 20-40 ms per character, in pieces of 1-15 ms, and all pieces that are due run in the same frame. A shrine with five worshippers 11000 units away (Sheogorath's on the road to the Wayshrine of Stendarr, Peryite's further east) gives 3-6 frames of 45-110 ms.

*Analogy:* a delivery of five flat-pack wardrobes; the shop builds them all in one go while the till queue waits, instead of one between customers.

**What we did.** The pieces get a time budget per frame (by default the time a 60 fps cap would otherwise sleep, else 4 ms). The first piece of a frame always runs; a further piece that does not fit waits for the next frame, but only if its character is far from you (more than one cell, 4096 units). Nothing is skipped and the order is kept: the world logic's messages to the Unreal side are a queue, and when a creation waits, the whole queue waits behind it (usually a few frames: the budget grows once work has waited 8 frames and triples at 15, and anything that has waited 30 frames, half a second at 60 fps, runs at once). The clothing, mesh and hair steps wait in one queue of their own, in their original order. During loading screens, menus, fast travel and doors, and whenever anything does not look as expected, everything runs immediately as before; switching the option off runs whatever waits at once.

**Why the game can't change.** Characters far away (out of sight on our test routes: there were trees and hills in between) are completed a few frames later; for that short time the rest of the world logic's updates to the Unreal side also arrive a few frames late, as they do during the one long frame this replaces. No character near you waits. Like `CellBufferPacedEvict`, this changes timing only; it changes nothing in what is drawn or in what happens in the game (nothing is skipped or reordered, and the quest and script state lives in the world logic, which is not touched). It is on by default and has been used in ordinary play without a problem. If the game ever freezes while travelling, switch it off and report it.

**Effect** (the five-worshipper bursts at Sheogorath's and Peryite's shrines; interleaved runs, option off -> on):

| | Off | On |
|---|---|---|
| Sheogorath's shrine, 854x480: worst frame | 61-68 ms | 36-43 ms |
| same, frames of 33 ms or more | 4-5 | 1-2 |
| Peryite's shrine, 854x480: worst frame | 89-98 ms | 41-51 ms |
| same, frames of 33 ms or more | 4-5 | 4-5 |
| Sheogorath's shrine at 4K, FSR Performance, frame generation, 60 fps cap: worst frame | 79 ms | 25-53 ms |

**What it does not fix (yet).** Some single steps cannot be split: applying a character's real body and head (18-20 ms) or putting on a robe (13-21 ms) still take one frame each, so a burst becomes a series of shorter hitches rather than none.

**In view but not visible yet** (since 1.2.3). Every character that appears fades in, and for the first part of the fade it cannot be seen at all. The "out of sight" test used to count a far character as seen as soon as the engine drew it, even fully faded out, so a crowd appearing far away in front of you (the worshippers at Namira's Shrine on the Bruma night route, also behind trees) was still built all at once. Such a character now counts as out of sight until its fade makes it visible, and the first waiting piece is checked again every frame so it runs as soon as the character could be seen. On that route this removed about 28 % of the frame-time jitter from building characters; no waiting character was visible. `PacingFadeAware=0` goes back to the old test.

**Keeping area loading in order.** Each newly loaded area's set-up must wait for all earlier world-logic messages. It waits up to three frames rather than forcing the waiting characters through at once. While each held frame completes a create or head unit from the same world-logic frame, it may wait up to eight frames; without that progress the three-frame limit applies. The game thread's frame-done message waits too, pausing the old engine just as the long frame would. Every message stays in order. On the Silver Road the shorter wait avoided 2-3 creates in a single 25-40 ms frame; on the Echo Mine walk at 4K, allowing continued progress avoided two creates being drained into one ~30 ms frame instead of ~20 ms frames.

**... and only what it needs** (`PacingLeanFlowDrain`, since 1.2.3, pull request #25 by mkusm). When an area's set-up has waited its three frames, the waiting characters' create steps run before it, as in the game. Until now their clothes, hair and body steps ran in that same frame too (13-21 of them on the Imperial City flight). In the game those steps come after an area's set-up anyway, so they now stay queued and run in the frames after it, paced like the rest, as they already did when the set-up met a complete queue. mkusm measured it on an NVIDIA card (see pull request #25 and issue #18), and we checked it on our RX 9070 XT (4K, FSR Performance, frame generation, 60 fps cap; the Waterfront slice of that flight, `ic-spots`): where an area's set-up reaches its three frames, that frame is shorter. Over a whole flight it makes no measurable difference (slowest frame, hitches, 1% low).

---

<a id="clothregisterlite"></a>

### Robes built once instead of up to three times (`ClothRegisterLite`)

[Evidence](research.md#clothregisterlite).

**The problem.** When a character puts on a robe, tabard or cape, the engine builds the piece's cloth simulation as soon as the piece is registered: its own solver, the cloth's particles, its constraint rules (how each particle is held to its neighbours: stretch, bending, tethers, distance limits) and a collision tree. Then the robe's own set-up (its Blueprint) asks for the cloth simulation to be built again, in the same dressing call and often twice. Each earlier build is thrown away without ever having been simulated or drawn. Most of a build is the constraint rules, all on the main thread, and where many robed characters are dressed at once (a town, a shrine, a chapel) it was a large part of each character's dressing.

*Analogy:* a tailor who fully sews a robe, has it unpicked and sewn again, sometimes twice, while the customer waits.

**What we did.** Every cloth build inside one dressing call is made without its constraint rules ("lite"). The DLL records what the rules would have been built from: the arguments of the rule-building call and the particles' positions and masses at that moment, plus the later update calls the build makes. When the dressing call ends, the build that is left gets its rules added in place from those records: the particle positions are put back to their recorded values while the rules are made, the rules are added level of detail by level of detail in the game's order, switched on for the particles that are active, the update calls are replayed, and the positions are restored. If anything is not as recorded (the masses changed, the rules are no longer empty, the cloth was replaced or unregistered), that cloth is built again in full, the game's way.

**Why the image can't change.** Everything a thrown-away build shows before it is thrown away is the same without rules: that a simulation exists, its bounds (the box around its particles, which come before the rules), and its empty simulation data; a lite build is never simulated. The build that stays ends up with rules made from the same inputs in the same order, so with the same constraint data as in the game. The maintainers' test build can also make a full build beside each lite one and compare the two bit for bit: on several routes with many robed characters, no difference.

<a id="clothregisterliterefresh"></a>

### The same for a piece put on again on its own (`ClothRegisterLiteRefresh`, on)

**The problem.** Besides dressing a character, the game has a second path that re-dresses a single piece: when you put on a shirt, gloves or a robe yourself, and when a scene is set up, it takes the piece off and puts it on again (the piece is made anew even when it is the same one). For a robe that means several cloth builds in one call, as above (5 to 8 in the maintainers' test), and that path was not covered: in the maintainers' test a robe put on by the player cost about 20 ms in its frame, about half of it the cloth builds that are thrown away.

**What we did.** Each call of that re-dressing now runs inside the same window as the dressing call above, so `ClothRegisterLite`'s rules apply to it unchanged: the builds that are thrown away are made without their constraint rules, and the one that stays gets them added in place from the same inputs in the same order. In the maintainers' test the robe's frame took 9.5 ms instead of 20.2 ms, and 52 such re-dressings took 27.5 ms instead of 44.7 ms in all.

**Why the image can't change.** Nothing else in the call changes: the piece is still taken off and made anew as in the game. The cloth that stays has the game's own constraint data; the maintainers' test build compared each completed one with a full build made beside it (108 compared, no difference). It needs `ClothRegisterLite`.

### A re-dressed piece made once instead of twice (`EquipRefreshOneSpawn`, on)

**The problem.** When the game re-dresses a piece on its own (above), it makes the piece anew twice in a row: it first tells the piece's holder which kind of piece belongs there, which already throws the old piece away and makes a new one, and then asks the holder to make the piece again, which throws that new one away at once and makes it a second time. This is the game's own inefficiency (it happens without OblivionPerfFix too). It runs for every piece you wear each time the view switches between first and third person: when a conversation starts and when it ends while you play in third person, and when you switch the view yourself. With a robe and gloves that was 14 to 16 ms on the main thread at each switch in the maintainers' test, the dip players notice when a conversation opens and closes.

**What we did.** When the piece is the same kind as the one already there, the first of the two makes is left out; the second one runs exactly as in the game. Anything else (another kind of piece, a special set-up, a piece that is being removed) is left to the game. In the maintainers' test a switch took 8.4 instead of 13.6 ms when a conversation started, 10.7 instead of 16.0 ms when it ended, and about 9 instead of 14.5 ms when the view was switched by hand.

**Why the image can't change.** The piece is still made new by the game's own code, from the same piece and the same settings, as the game's second make is: its cloth starts again as in the game. Only the make that the game throws away at once is left out. The maintainers' test build ran both ways for each re-dressed piece and compared the results value by value (73 re-dressed pieces at conversations, view switches, world entry, equipping and a load: no difference), and pictures taken after a conversation closed show the same robe and cloth.


### Your clothing kept at a view switch (`EquipRefreshKeepActor`, off, optional tweak)

**The problem.** Even with the change above, each first/third-person switch (a conversation's start and end while you play in third person, and switching the view yourself) still throws away every piece you wear and makes it anew, the same piece again: the piece's set-up script runs, its cloth is built from a still pose, and the frame pays for it at both edges of every conversation.

**What we did.** With the switch on, a piece you already wear is kept when the game re-dresses the same piece during a view switch: it is shown or hidden for the new view and set up for it by the game's own steps (which body it follows, its skin materials), but not made anew. Anything else (another piece, putting a piece on, scene set-up, other characters) is left to the game. In our test this took a further 0.5 to 1 ms off each switch on top of `EquipRefreshOneSpawn`; the robe's own set-up still builds its cloth again.

**Why it is optional.** The kept piece is the same piece with the same settings, attached the same way, but it is not reset: a piece whose cloth the game does not set up again may keep swinging from where it was instead of starting again from a still pose (a robe's own set-up starts its cloth again either way), and anything the piece shows that the game set while you wore it stays as it was instead of being set up again. That can look slightly different for a moment after the switch, so it is off by default.

**A piece that has lost part of itself is not kept.** The game's re-dressing step ends by setting the shadow on the piece's main mesh. A piece the game has just made always has that mesh, but when you put on a ring the game itself removes it from the ring's pieces (32 of the 33 ring models we tried; no amulet), and keeping such a ring made the step use a missing mesh and the game closed (our bug in 1.7.0-beta, only with this switch on). A piece is now kept only while that mesh is there; otherwise it is made anew as without this switch.

### A kept robe's cloth set up faster (`EquipRefreshKeepCloth`, off; 2 is an optional tweak)

**The problem.** With `EquipRefreshKeepActor` the robe you wear is kept at a view switch, but the robe's own set-up still builds its cloth again, three times in a row in our test, in full each time: 3.6 to 5 ms at each conversation start and end, which ate most of what keeping the piece saved.

**What we did.** With 1 those repeated builds are made the way `ClothRegisterLite` makes a robe's builds when it is put on: the copies that are thrown away right after are built without their most expensive part, and the one that stays gets that part added in place from the same values, so it ends up exactly as the game builds it. With 2 the kept robe's cloth is not built again at all when it is the same robe on the same character with the cloth it already had (nothing else rebuilt it in this switch): the cloth simply carries on. Mode 2 checks that first: it notes, whenever a robe's cloth is built, which robe, which collision shapes and which cloth settings it was built from, and leaves a rebuild out only when the robe still has that same cloth and all three are unchanged. Mode 1 works inside the windows `ClothRegisterLite` opens around a dressing and an equipment refresh, so it needs `ClothRegisterLite=3` and `ClothRegisterLiteRefresh=1`. In the maintainers' test the robe set up its cloth twice per view switch with the kept piece (the gauntlets once): 1 made one of the two the fast way, and 2 left the robe's own set-up out, with no visible difference in frame grabs of the robe after the switch. The time this key saves on its own has not been measured yet.

**Why 2 is optional.** With 2 the robe's cloth keeps swinging from where it was instead of starting again from a still pose, as the game would make it. That can look slightly different for a moment after the switch.

### Only the pieces that need it set up after a conversation or menu (`UnfreezeClothSkip`, on)

**The problem.** When a conversation ends, a menu closes or a loading screen goes away, the game un-pauses the world, and then goes through every object of every loaded place (buildings, rocks, plants, characters and what they wear) to find the pieces whose older kind of cloth must be set up again now that physics runs again, and sets it up on each one. Almost everything it goes through has no such cloth (in our test 2 pieces among 4,300 objects in Cheydinhal's street, 13 among 9,500 at the canal), but going through everything took most of the 3 to 7 ms the pass cost in that frame.

**What we did.** The game sets up that kind of cloth for a piece whenever the piece appears or changes; we note each piece it does it for. After an un-pause we check that every noted piece is still there, belongs to its character and that this character is in one of the loaded places, and set up just those pieces, with the game's own function, instead of going through everything. Each piece's cloth is its own, so doing them in another order (and a piece on a worn item once instead of twice) gives the same result. If anything about a noted piece is unusual (it is marked for removal but not yet removed, its character is not in a loaded place, the list is full), the game's own pass runs that time. In the maintainers' test the pass took 1.3-2.5 instead of 3.4-5.5 ms in Cheydinhal's street and 4.8-5.4 instead of 6.3-8.3 ms at its canal; a check that runs the game's pass beside ours found no piece the game set up that ours would have missed, and none extra.

### Cloth carries on through a conversation or menu (`UnfreezeClothCarry`, on)

**The problem.** After every conversation and in-game menu the game sets up again the older kind of cloth on every piece that has it: in Cheydinhal these are the guild and town banners (the clothes people wear use a newer kind of cloth and are not part of this). At Cheydinhal's canal 13 banners took 3.4 to 4.1 ms in the frame the conversation or menu closed. `UnfreezeClothSkip` already stopped the game from going through everything else; these set-ups are what is left.

**Why the game does it.** That kind of cloth can only be made while the world's physics runs, and a conversation or menu pauses it. A piece that appeared or changed during the pause (a character made, a robe put on) has no cloth yet, and the set-up after the pause gives it its cloth. Pieces that already had their cloth before the pause lose nothing during it, but the game sets them up again anyway, which only makes their cloth start again from a still pose.

**What we did.** With 1, whenever the game sets up a piece's cloth we note whether the cloth was really made then (physics running), with which mesh and simulation, and where the piece stood and how it was turned. After a conversation or menu (not after a loading screen), a piece whose cloth was made that way and has not changed, moved or turned since is left as it is; every other piece is set up as in the game. The cloth of a piece left as it is carries on from where it was, as if there had been no pause. A piece that moved or turned is set up again as in the game: the cloth's own teleport rule only resets it after a move of more than 3 m and ignores turns, so carrying it on would let it take the whole move as one frame's swing. In practice the pieces that carry on are the placed banners and flags, which never move; anything that walks is set up as in the game. In the maintainers' test at Cheydinhal's canal (six closes each way) the set-up at the close took 0.6 ms instead of 4.0-5.2 ms.

**What can look different.** The cloth continues instead of starting again from a still pose, which can look slightly different for a moment after the close. On by default (`UnfreezeClothCarry=0` switches it off). It can be switched on while the game runs if `UnfreezeClothSkip` (on by default) or this key was on when the game started; otherwise it takes a restart.

### The first conversation and persuasion find their screens ready (`MenuLoadPreload`, on)

**The problem.** The first conversation of a session loaded the conversation screen and the menus' input files from disk in the frame it opened (about 14 ms), and the first persuasion its screen and the tutorial box shown over it (about 9 ms over two frames). Later ones did not, because `MenuLoadKeep` keeps them.

**What we did.** Once per session, while the first loading screen is up and the world is hidden, the same files are loaded through the game's own loading functions, one per frame, and kept by `MenuLoadKeep`. The first conversation and persuasion then find them ready. In the maintainers' test the first conversation's opening frames took 23.8 instead of 37.1 ms and the first persuasion's 27.2 instead of 32.6 ms, with no load of 2 ms or more left at any opening; what remains at the first persuasion is the game building that screen for the first time. The files stay loaded for the rest of the session.
---

<a id="clothbuilddefer"></a>

### A far-away robe's cloth built a few frames later (`ClothBuildDefer`)

[Evidence](research.md#clothbuilddefer).

**The problem.** A robed character created in the distance (`NpcCreationPacing` spreads such characters over frames) still built its robe's cloth simulation in the middle of its creation step, often more than once: the robe's own set-up asks for it again a few milliseconds later, and again after the cloth has run a frame or two. Each build is a few milliseconds on the main thread, and where several robed characters appear at once (a shrine's worshippers, a chapel) those steps were the frames that went over the budget.

*Analogy:* tailoring each customer's robe while they are still a mile away and walking towards you, three times over, instead of once when they are about to arrive.

**What we did.** When a far-away character that nobody can see asks for its robe's first cloth build (the robe has no simulation yet), the build waits. Further requests while it waits become part of the same build. It is made a few frames later, with the game's own function and the robe as it is at that moment, as a piece of the frame's pacing budget, like the character's other creation steps. It is made at once when the character comes near or into view, when the character's own logic asks whether its cloth is simulating, on a loading screen or in a menu, when the switch goes off, and after at most 60 frames. A robe whose character is removed while its build waits is never built.

**Why the picture is the same.** Only the moment of the build moves, and only while the character is far away and unseen: the same robe is built from the same state by the game's own code. Until then the robe behaves as one that was just put on: no cloth movement yet, drawn as the plain skinned mesh, which nobody sees at that distance. When the character comes into view the cloth is built in the frame after it is first drawn (1-2 frames, like `NpcCreationPacing`'s own steps, mostly inside the spawn fade-in); until then the renderer has the empty box described below. One thing the game does right after a robe's first build is redone after the delayed one: the robe's bounding box (the box around its cloth that the renderer uses, for example to decide which shadow areas it touches) is computed from the new cloth and handed to the renderer, as the game does when the robe is put on; without that the robe would keep the empty box it got while it had no cloth. Screenshots of the shrine's robed worshippers after they come near match within the run-to-run variation (the grass in the wind and the characters' poses vary between any two runs). A timing change of the same kind as `NpcCreationPacing`'s, with the same bounds: a few frames, off-screen, an off switch. Installed when the game starts, then live; it needs `NpcCreationPacing`.

---

<a id="rigvmhashmemo"></a>

### Animation rig set-up remembered (`RigVmHashMemo`, `RigLogicMapCache`)

[Evidence](research.md#rigvmhashmemo).

**The problem.** Each character has two or three animation rigs (body, head, hair), small programs the engine runs to move the skeleton. (1) When a rig is created the engine works out a checksum of its program four times: it turns the program's function names into text and walks every instruction, its variables and its memory layout. Characters of a kind run the same programs, so the result is the same every time. (2) The head's face rig, the first time it runs, matches every name in the character's face data (joints, controls, expressions, animated maps) to the skeleton: per name it builds a piece of text, turns it into an engine name (behind a lock all threads share) and looks it up. This runs on a helper thread that the main thread waits for while the character is created.

*Analogy:* re-reading the whole recipe book to check it is the same edition, every time you cook from it.

**What we did.** (1) The checksum is remembered together with everything it reads, compared in full; an exact match gives back the remembered result. (2) For the face rig the DLL keeps the engine names the game itself made for a given face data content, with everything the game read from the face data as the key. A later head whose face data reads the same replays the game's steps: the same list operations in the same order (with the game's own functions), and every name looked up on this head's own skeleton, exactly as the game does it.

**Why the image can't change.** (1) The checksum depends only on what is compared, so the same inputs give the same result. (2) An engine name for a given text never changes once it exists, and the lookups are still made live, so every head gets the same indices as without the fix. A face data reader whose text does not match what the game reads through it is left to the game. The maintainers' test build can run the game's code beside both and compare: thousands of checksums and hundreds of heads, beast races included, with no difference.

---

<a id="rigimporttemplate"></a>

### A new rig's bone list copied from an identical one (`RigImportTemplate`, equivalent)

**The problem.** Each character's, creature's or horse's Control Rig (the animation rig that, among other things, places the feet) starts with an empty bone list. The first time the character is animated, the game fills that list from the skeleton, one bone at a time: for a person about 385 bones, 0.75-1.5 ms of the main thread per character (lab timings). Characters of a kind share their skeleton, so the result is the same list every time.

*Analogy:* copying out a long class register by hand for every new pupil, when the register of the class next door is word for word the same.

**What we did.** The first rig of a kind with a given skeleton is built by the game as before, and the DLL keeps a copy of the finished list (one per kind of rig and skeleton, at most 64). A later rig of the same kind, whose skeleton has exactly the same bone names, parents and resting pose (all compared), and whose list is still empty and untouched, gets a copy of it with the engine's own copy function instead: about 0.2 ms. Only at that one call, only when the rig's listeners are the ones seen when the copy was kept; anything else is built by the game.

**Why the image can't change.** The copy is the list the game itself built for the same skeleton. The maintainers' test build compared the copy with the game's own build for 33 rigs over all of their bone data: the same in every case. What differs is only how the memory is laid out: the engine's copy function puts all bones in one block, the game's build gives each bone its own.

**The one risk, and the guard (whose bug: it would be ours).** Because a copied list's bones share one block owned by its first bone, removing that first bone later would free the whole block while the other bones are still in use. The game's own build has no such block, so without our copy this could not happen to these rigs. The game never removed such a bone in our tests (0 times in all lab sessions); the DLL still watches the one place where the engine frees a single bone, and if it is a block's first bone in a list the DLL copied, the block is kept instead of freed: a small, counted leak (about 0.3 MB at most per rig); after 8 such blocks no more copies are made until the game restarts. The engine itself copies some rigs' lists too (rigs that reset from their class before each set-up); there the same weakness is the engine's own, also without the mod; the DLL leaves those alone and only counts them in its log line. `RigImportTemplate=0` builds every list the game's way.

---

<a id="npcbodiesonelock"></a>

### A character's physics bodies made under one lock (`NpcBodiesOneLock`)

[Evidence](research.md#npcbodiesonelock).

**The problem.** A new person brings about 37 physics bodies (one per body part) and the joints between them. The engine adds them to the physics world one by one, and each one takes the physics world's lock on its own: several hundred lock calls per person. Whenever another thread is reading the physics world at that moment (traces, line-of-sight checks), the main thread waits for it, again and again for the same character.

*Analogy:* signing a visitor's book once per item when you bring a whole box into an office.

**What we did.** The lock is taken once, the game's way, around the step that makes all of a character's bodies and joints, and released right after it. Inside, the game's own locking of each body just counts up (the lock lets the thread that holds it take it again). The checks before that step and the work after it run as before, outside the lock.

**Why the game can't change.** The game's own code makes the same bodies and joints in the same order with the same values; the physics world ends in the same state. Another thread now sees the physics world either before the character's first body or after its last joint, never in between; both are states it could see in the game, which never fixes who gets the lock first. Nothing inside that step waits for another thread, so holding the lock cannot cause a deadlock. Readers wait a little longer at those moments (the hold also covers making the bodies' shapes); the log reports the longest hold every minute. The code it relies on is pinned to this game build by a checksum of four whole functions: after a game update it switches itself off with a log line.

---

<a id="animteardownparallel"></a>

### Animation data taken apart on helper threads (`AnimTeardownParallel`)

[Evidence](research.md#animteardownparallel).

**The problem.** Every ~4,100 units of travel the old engine unloads the row of cells behind you and loads the one ahead,
and the game thread waits for it: the short hitch you feel when crossing open country. A large part of the unloading
is the animation data of the NPCs that are left behind: each NPC carries around a hundred animation sequences, each with
up to a few hundred small pieces ("interpolators", the per-bone curves of one animation), all taken apart one after
another on one thread. At the worst crossing measured, 8-10 NPCs' animation data took 14-16 ms of a 37-41 ms row change,
and two thirds of that was destroying those interpolators.

*Analogy:* a removal crew clearing a house where one person carries out every box while four colleagues stand at the van.

**What we did.** When the old engine takes an NPC's animation data apart, each sequence's list of interpolators is
handed to four helper threads instead of being destroyed in place; the old engine carries on with the rest of the
sequence. Before the animation data's destruction returns, the old engine waits until the helpers are done, so every
piece of that NPC is gone before its clean-up goes on, exactly as before. The helpers run the game's own destruction code
on the lists. Only lists the fix has positively recognised are handed over: every interpolator must be one of the four
kinds checked in the game's code (transform, compressed transform curve, float, compressed float curve), held by nothing
else, with no controller attached; anything else is destroyed in place as the game does it.

**Why the game can't change.** Which thread frees the interpolators, and that they are freed
just after the rest of their sequence instead of just before it. Nothing else refers to them (their reference count is
1); their key data, which can be shared with the game's animation cache, is released with the game's own atomic
counters, so whichever release comes last frees it, as in the game. Their destruction touches only their own memory and
the game's thread-safe allocator. The fix finds its three call sites, the classes (by their type information) and their
destruction code by shape and stays out if any one differs.

**Measured (2026-10-17, 480p `small`, Kvatch wall flight, on/off/off/on in one game):** at the heaviest crossing the
NPCs' animation teardown 9.4-10.0 -> 4.9 ms, the row change 30-32 -> 26 ms and the game thread's wait 33-35 -> 28 ms; at
the next one 7.2 -> 4.2 ms of animation teardown; light crossings unchanged. About 1 million interpolators went through
the helpers with no fallback and no crash. It shortens the worst crossings by ~5-7 ms; it does not remove them (the rest
of the row change is other unloading and loading). `AnimTeardownParallel=1` is on by default.

<a id="cellbufferpacedevict"></a>

### Characters' routes searched on helper threads (`RepathParallel`)

**The problem.** When the navigation data around you changes (cells streaming in on a road), the engine re-searches the
route of every character walking somewhere, one after another on the game thread, in the same frame: near Skingrad,
in play, 29-34 ms in one frame.

**What we did.** At the start of that step the fix runs the same searches on four helper threads, each with its own
search object and the engine's own search code, fed exactly as the engine will feed its own search. Then the engine's
step runs as always. Each time it starts a search, the fix hands it the precomputed result only if every input of that
search is byte for byte the same as the helper's (the navigation mesh, the start and goal, the search limits and the
whole filter) and nothing in the navigation data changed in between (new or removed tiles, a door-like link switched).
Special links (doors, ladders, jumps) are game objects the search asks whether they may be used; the helper writes down
every link its search asked and the answer. When the engine's search starts, the fix asks the game again about each of
those links, the same way the engine's search would at that moment, and hands the result over only if every answer is
the same. With the same answers the engine's search takes the same steps as the helper's, so it finds the same route; a
link the search never reached doesn't matter. A search with a custom filter is never handed over. Everything else
searches on the game thread as before. Off on PCs with fewer than 8 usable logical processors.

**Why the game can't change.** The engine's own search code with the same inputs gives the same route; the engine
already runs such searches on other threads for its background path finding. In a proof build 11 of 11 compared
results were identical. `RepathParallel=0` turns it off (live; installed at start-up).

### Characters' routes searched as soon as the navigation changes (`RepathEarly`, off by default)

**The problem.** Whenever the navigation data changes (a cell's navigation loaded or unloaded, or a piece of it rebuilt
while the game runs), the engine marks the routes that crossed it and searches them again at its next navigation step,
at the start of the next frame. `RepathParallel` spreads several such searches over helper threads, but one long search
still holds the game thread for its whole length, and a single route across a large area can take a large part of a
frame by itself.

**What we did.** At the moment of the change, right after the engine has marked the routes, the fix prepares each
search exactly as the engine's next step will (the same start, goal, limits and filter, and the engine's own projection
of start and goal onto the navigation mesh) and lets RepathParallel's helper threads run the engine's own search code
while the game goes on with the rest of the frame. At the engine's step the results are handed over under
RepathParallel's rule: only when every input of the engine's own search is byte for byte the same, and only if the
navigation data has not changed since the helpers started. A helper's search never calls into the game: it reads only
the navigation mesh and its own copies of the inputs; a search that reaches a special link (a door, a ladder), whose
answer would come from the game, is dropped and done by the engine as before. A change to the navigation mesh's memory
while a helper reads it (tiles added or removed, the mesh freed) first stops that helper and waits for it, so the mesh's
memory never changes under a search; any other edit of the mesh (an area or a link's state changed in place) makes the
helper's result unusable, and the engine searches again. At the engine's step, a helper's search that can no longer be
handed over (the character has moved since, the route is no longer waiting, or the navigation data has changed) is
stopped instead of waited for, so the frame does not wait for work it already knows it cannot use.

**Why the game can't change.** The engine's search code with the same inputs on the same navigation mesh gives the same
route, and the hand-over checks both. Otherwise the engine searches as before, at the same moment; the route is ready at
the same step as without the fix (no added delay). `RepathEarly=0` turns it off (live; installed at start-up; needs
`RepathParallel`).

### A long route search finished in the background (`RepathDefer`, equivalent)

**The problem.** When the navigation data changes (cells streaming in or out on a road), the engine searches the routes
that crossed it again at its next navigation step, all in one frame. Most of these searches take a few hundredths of a
millisecond, but now and then one is long: a far character whose goal lies across a large area, 10-15 ms on its own. In
our Imperial City flights that one search made the same 22-37 ms frame at the Talos bridge in every flight, and in a
real play at Mortal Camp it made a 33 ms frame. `RepathParallel` runs several searches side by side, but the frame still
waits for the longest; `RepathEarly` starts them a few milliseconds sooner, which helps only when the character has not
moved in between.

**What we did.** At the navigation step every waiting search is prepared as the engine would prepare it and handed to
`RepathParallel`'s helper threads, with the engine's own search code. The frame waits half a millisecond; the short
searches are done by then and used at once, under `RepathParallel`'s rule (every input byte for byte the same). A search
still running is taken off the engine's list of routes waiting for a search and left to finish in the background; the
frame goes on. In the first frame after it is done (usually the next one), the route goes back at the head of that list
and the engine's step uses the background result if the character and its goal are still within half a metre of where
they were when the search began and nothing else about the search changed (the same navigation polygons, limits and
filter); otherwise the engine searches again then, as before. A route is never kept out for more than 6 frames: then
the frame waits for its search. While a background search runs, a change to the navigation mesh's memory first stops it
and waits for it (as for `RepathEarly`), and any change to the navigation data drops the result: the engine searches the
route again with the data as it is.

A search that reaches a navigation link the game must decide on (for example a door) cannot go on in the background:
whether the link may be used is a question to the game, and the game is running meanwhile. Such a search stops at once.
If every search of the frame has ended within the half millisecond and one of them stopped at such a link, nothing is
put aside, not even the results already found in that half millisecond: the frame runs exactly as with `RepathDefer=0`,
so `RepathParallel` searches them all side by side while the frame waits, asking the links as it always does. (Before this, those searches ran one after another in the frame: on the road west of the Cursed Mine after
a fast travel, five searches of about 7 ms each made frames of 30-50 ms.) `RepathParallel` also searches whatever else
is waiting in any frame in which no background search is running, leaving out only the routes a background result is
being handed to.

**Why the game plays the same.** A route that is waiting for its search is an ordinary state in the engine: the character
keeps walking along its old route until the new one arrives (the engine itself keeps routes waiting while a character
uses a door or a ladder, for as long as that takes). The route arrives one or a few frames later, as if the navigation
change had come that much later, and is the route from a point up to half a metre behind the character: its first
metres are drawn from where the character is now, as always, so only a near-tie between two ways across the whole area
could pick the other one. This is equivalent, not identical (on by default since 1.6.0). `RepathDefer=0` turns it
off (live; installed at start-up; needs `RepathParallel`).

### Characters' sight lines worked out on helper threads (`PerceptionLosPrefetch`, equivalent)

Contributed by bpodwinski (pull request #55); the two guards described under "Why the game can't change" were added
in our review.

**The problem.** Five times a second every character looks around: for each character in front of it and within its
range, the game checks whether it can see it, with up to three sight lines (to the body, then to two points of the
skeleton), one after the other on the game's main thread. In a crowd of 40 soldiers or a battle of 76 characters this is
the largest single item of that thread: a soldier's round takes 0.4 to 0.9 ms, and several rounds run in each frame.

*Analogy:* a guard who checks each window of a corridor one by one, when three colleagues could look through them at
the same time and just tell him what they saw.

**What it does.** When a round starts, right after the game has listed the characters around, the fix picks the ones the
round's loop will check, with the same tests the loop makes (the kind of character, not itself, within range computed
from the same values in the same order, in front of it with the game's own field-of-view test), and works out their sight
lines on four helper threads with the game's own sight-line code. Then the game's loop runs as always, in its own order;
each time it asks for a sight line, it gets the answer already worked out for that pair, or waits for that one answer
if it is not ready yet. Anything the fix did not prepare (another kind of round, other arguments) runs the game's own
code. Rounds of the player (which look along the camera) are left as they are.

**Why the game can't change.** The sight-line code only reads the world. Between the moment the fix works an answer out
and the moment the loop asks for it, the round itself only sorts characters, notes who it saw in its own list and sends
messages to the old engine; none of that moves anyone or changes what a sight line sees. Other threads (animation,
physics) run during the game's own round too, so an answer worked out a moment earlier can only differ by a race the
game itself does not order (the same reasoning as `RigTraceReuse`). Two cases are left to the game: while the engine
lists any lightweight-instance manager (a UE feature: asking such a hit for its actor can create one, which only the
main thread may do), and for a character whose eye point is not the game's usual one. The helpers also use the main
thread's floating-point settings. The contributor checked it with a mode that runs the game's own check anyway and
compares: 0 differences in over 1.1 million sight lines, in the crowd and in the battle.
`PerceptionLosPrefetch=2` runs that check (results in the `[perclos]` log line).

**Measured by the contributor** (one PC: Ryzen 7 5800X3D, RTX 5080; `-Scenario actors -Scenes actors-crowd,actors-battle`, A-B-B-A in one
game). 4K with FSR Performance, no frame generation: the main thread's work per frame 60 -> 41 ms in the battle (14 -> 20
fps) and 19.5 -> 17.8 ms in the crowd. In the small window, a soldier's round 750-900 -> 205-230 us in the battle and
400-450 -> 135-150 us in the crowd. Ours (Ryzen 7 5800X, RX 9070 XT, small window, one game, the key switched live):
458,097 sight lines checked against the game's own in the crowd, the battle and a fight of ours, 0 different; in the
battle a soldier's round 424-439 -> 133-142 us and the main thread's work per frame 30.0 -> 28.2 ms (two runs each).
On by default since 1.6.0; off on PCs with fewer than 8 usable logical
processors.

### Far-away calm characters and horses move in 30 steps a second (`FarPawnMoveHalfRate`, `FarHorseMove`, not identical)

**The problem.** Every character's movement update (walking along its route, staying on the ground) runs every frame,
also for the dozens of characters far away in a town or along a road, on the game thread.

**What we did.** A calm character at least 100 m from you (walking, wandering, travelling, eating, sleeping, waiting; at
walking pace with `FarPawnMoveHalfRate=1`, any speed with 2) runs its movement update at `FarPawnMoveHz` (30): every
second frame at 60 fps, with both frames' time in one step, which is what every character gets on a PC that runs the
game at 30 fps. Characters that start at the same moment are spread over the two frames. Inputs added in the skipped
frame (the route's push in a direction) reach the next step as their average. `FarHorseMove`: the same for far horses
without a rider (1) and also with a calm character riding them (2). Not for anyone near you, fighting, fleeing,
following, talking, swimming, running (at 1), mounted, or playing an animation that moves the character itself (root
motion: there the animation and the movement would get the skipped time twice); such a character, and one that comes
near or starts something, moves at once with all the time it has waiting.

**What changes.** Far away, calm characters move in small steps: their positions are those of a 30 fps game; their
routes, speeds and arrival points stay the same. A far character standing on or pushing a loose physics object pushes
it with about half the force (forces are applied per update). This is a trade-off the maintainer chose (on by default):
`FarPawnMoveHalfRate=0` and `FarHorseMove=0` turn it off (live; installed at start-up; needs `NpcCreationPacing`, whose
player position it uses).

### Far-away characters wait for their files instead of the game waiting (`CreatePreload`, `CreatePreloadNear`)

**The problem.** Creating a character, creature or object whose model or kind is not loaded yet (the first horse, rat or
skeleton of a trip, a book next to a ruin, or one the game unloaded since) makes the game thread stop and wait for the
disk inside the create: 4-72 ms for a horse at 4K, up to 160 ms next to a ruin (lab traces).

**What we did.** Before such a create, when `NpcCreationPacing` may let it wait anyway (far away, not forced), the fix
looks up the files the create is going to load, the same way the create looks them up, and if they are not loaded asks
the engine's background loader for them, with the priority the create's own load would have had. The create then waits
at the head of the queue for a few frames, and runs as before once the files are in. `CreatePreloadNear` (12 frames): a
character created near you may also wait, while its spot is more than 75 degrees off where the camera looks (a fixed
angle, not tied to the field of view); it is created at once when the spot comes into view. That part uses frame
generation's camera, so without frame generation near creates never wait.

**Why the game can't change.** The same files are loaded by the same loader with the same contents, only earlier and
without the game thread waiting; the create runs a few frames later, in the same order. It never waits longer than
`PacingMaxLagFrames` (then the game loads the rest itself, as before) and gives up on a load after 3 s. `CreatePreload=0`
turns it off (live; installed at start-up).

**`CreatePreloadEarly` (our gap since 1.3.0-beta).** A far character that `NpcCreationPacing` held back because the
frame's budget was spent asked for its files only once it was its turn again, a frame or more later; when an area's
set-up then needed it at once, it could still be loading, and the game would wait for the disk in that frame. With the
key the same files are asked for at the moment it is held back, which gives them a head start of a frame or more;
nothing else changes (the same files, the same loader, a frame earlier). The Imperial City Waterfront's 24-28 ms waits
for the disk were removed by `PacingFlowProgress` (below); this key's own gain there was too small to measure (it made 0
and 1 extra requests in our two test passes). `CreatePreloadEarly=0` is the old behaviour (live).

### A returning creature's animations load in the background (`CreatureAnimPreload`, game behaviour)

**The problem.** The game's old engine keeps two caches for a creature: its skeleton model and its animation files
(`.kf`, one per move). When a creature is queued for loading, the queue step asks the background loader for the
animation files of the creature's folder only when the skeleton is not cached yet, guessing that a cached skeleton means
cached animations. But an animation file is dropped as soon as no creature uses it, while the skeleton stays longer. So
a kind of creature that comes back after all of its kind had unloaded (the horse you left, the mudcrabs and deer by a
road you rode before) finds its skeleton, asks for nothing, and when it is finished the game loads each of its
animation files in the foreground: it pauses its background loaders, waits for them to finish what they are doing,
reads the file, and lets them go, about 20 times for a horse, while the game waits. In a recorded ride this made the
session's worst frame (64 ms, the loaders were busy with a new row of cells); on our test road each return of the horse
cost the old engine 23-87 ms, mostly waiting for the loaders. The 2006 game has the same code.

**What we did.** Summoned creatures already go the other way: their queue step tells the same function to queue the
folder's animations anyway. With `CreatureAnimPreload=1` the creature queue step passes the same "anyway" (one byte of the
game's code), so missing animation files are read by the background loader, by the game's own loading task, before the
creature is finished; files that are cached become requests that are done at once.

**Why the game can't change.** The same files are read by the same code and put into the same cache by the game's own
step (when two creatures of a kind ask at once, both may read a file and the second copy is dropped, as on that kind's
first load). The creature is finished once its files are in, behind whatever the loader is doing; in our tests a
returning creature was finished 50-130 ms after it was queued, as soon as or sooner than without the key (the game also
waited for the loader then, and then read the files in the foreground). Nothing is shown half-built: the creature
appears when it is finished, as before. `CreatureAnimPreload=0` is the game's way (live).

### Power-attack animations stay loaded when their last user leaves (`PowerAttackAnimKeep`, game behaviour)

**The problem.** The game's old engine keeps its animation files (`.kf`, one per move) in a table with a use count
each. When a person (not a creature) is built, the old engine asks for every animation file of the people's folder by
name. A file that is not in the table is loaded on the spot, in the foreground: the old engine pauses its background
loaders, waits for them to finish what they are doing, reads the file, and lets them go, while the game waits. Nearly
all files are always there, because every person in the world, the player included, keeps the animations it uses. The
power attacks are handled differently. A person asks for those files with the rest and lets go of them at once, and the
game leaves them in the table with a use count of 0; its clean-up of unused files on loading screens skips exactly
these animations. We read that as: they may stay loaded while nobody uses them. But a character that holds one of
these files keeps it in use (which characters do, we have not established), and when the last one lets go, the step
that counts the use down sees 0 and throws the file away. The next person built then loads it again in the
foreground. In about an
hour of our play this happened five times, 17 files in all. Four times the loaders were idle and it cost 1-2 ms; once
the one loader thread was in the middle of a long task (a new row of cells) and six files cost 75 ms in one frame, 72 ms
of it waiting, the worst frame of that half hour (86 ms).

**What we did.** With `PowerAttackAnimKeep=1`, when that count-down brings a power-attack animation's use count to 0,
the file is not thrown away: it stays in the table at 0, exactly as the game leaves the power-attack files that people
only asked for. One read of the count in the game's code is replaced by a call that answers "still in use" for these
files; everything else in that step is the game's.

**Why the game can't change.** No file is loaded earlier, later or from anywhere else; a later request finds the file
in the table and counts it up again, which is what the game already does for a file at 0. Other animations are thrown
away as before. The cost is memory: a power-attack file that would have been thrown away stays until the game closes.
That is at most the power-attack files of the kinds of character met since the game started: 33 files, 1.4 MB on disk,
for people; 259 files, 6.0 MB on disk, if every kind of creature in the game were met as well (we did not measure
their size in memory). `PowerAttackAnimKeep=0` is the game's way (read at start-up, then live).

### Far characters' equipment and hair wait their turn (`PacingOwnerWalk`, part of `NpcCreationPacing`)

First written by mkusm in pull request #25; reviewed, measured and kept here. **The problem.** `NpcCreationPacing` asks
each piece of a character's set-up which character it belongs to, by walking from the piece's owner to the character.
For equipment and hair the owner is a smaller object whose memory at the place where a character keeps its position
holds something that is not a pointer; reading it failed, and the piece counted as near, so it ran at once even for a
character far away and out of view. **What we did.** That read is guarded, so the walk goes on to the next owner, the
character, and the piece waits like the character's other pieces. Timing only, in the game's order.
`PacingOwnerWalk=0` turns it off (live).

### Hair steps belong to their character (`PacingHairActor`, part of `NpcCreationPacing`; our bug since 1.0.0-beta)

**The problem.** Hair is put on by its own step, and that step belongs to the hair's model file, not to the character, so
`NpcCreationPacing` could never tell whose hair it was (the walk above does not help: a model file has no character
above it). An unknown step counts as near. Behind a row of far-away characters waiting their turn, such a step waited in
line, and when the row had gone through, every waiting hair step ran at once, whatever the frame's budget: at the
Imperial City Waterfront 14 of them ran in the frame after the last of a row of far characters, on top of one
character's look and three equipment steps, a 43 ms frame (ours, the public flight on screen, 4K with frame generation,
60 fps cap). **What we did.** The step's own data names the hair it puts
on (the hair part of the character's mesh), and that part belongs to the character, so the step is now matched to its
character and waits or runs like the character's other steps: far and out of view, it waits within the budget; near or
in view, it runs at once. Before using it, the fix checks in the game's code that the step really reads and changes that
part; otherwise nothing changes. With the key, a step that finishes inside another of the same character's steps and has
to wait is also queued as that character's (before, as nobody's), so a later step of the same character cannot run ahead
of it. A character fades in over about a second and counts as visible half a second after its fade starts; a queue
of other far characters' steps (25 deep at the Waterfront on our 4K flights) could hold its hair past that point, so it
appeared without hair for a few frames. Now, once a waiting character's fade has started, the queue runs at the pace that
finishes that character's steps (and, keeping the order, the ones before them) before it shows: from the time left, the
last frame's own time and the queued steps' sizes, but never more than 2 steps and about 16 ms of them (by their usual
size) in one frame, so the catching up does not make a slow frame of its own (the first version allowed 4, which could
add 32-40 ms to a frame). With a very deep queue of large steps that cap can let a character begin to show a little
before its last step, so this is "normally before it shows", not a guarantee. Timing only, in the game's order.
`PacingHairActor=0` is the old behaviour (live).

### An area's set-up keeps waiting while its characters still come (`PacingFlowProgress`, part of `NpcCreationPacing`; our gap since 1.0.0-beta)

**The problem.** When a newly loaded area's own objects are set up, everything the world logic sent before has to be done
first, as in the game; with `NpcCreationPacing` some far-away characters may still be waiting their turn then. The set-up
waits (the world logic pauses for those frames, as it does during one long frame): up to eight frames while one of the
waiting characters is created in every frame, otherwise three, after which all that is still owed is created at once.
Two cases were counted as "nothing happening" although the line was moving: characters still owed from earlier frames
(created one per frame, but older than the area's own frame), and a character waiting at the head of the line for its
files to finish loading in the background (`CreatePreload`). At the Imperial City Waterfront the first gave two creations
in one frame (15-24 ms of work), the second created the character with its files still loading, so the game stopped for
the disk in that frame (24-28 ms, in two of six passes; ours, 4K with frame generation, 60 fps cap). **What we did.** Both
now count as progress: the set-up keeps waiting, still at most eight frames, and the characters arrive one per frame or
once their files are there. A character waiting for its files counts whether it is far away or a near one waiting out of
the camera's view (`CreatePreloadNear`, at most its own 12 frames). The order of everything between the world logic and
the Unreal side stays the game's. While the set-up waits, the old engine's world logic (AI, scripts, combat) pauses: with
the key that pause can now last up to eight frames (130-200 ms at 40-60 fps) where the game, at the same spot, had one
long frame of about 40-60 ms; the longest we saw in our test passes was five frames. Timing only.
`PacingFlowProgress=0` is the old behaviour (live).

### A far character's step waits for a frame with room (`PacingBaseGate`, part of `NpcCreationPacing`)

**The problem.** While new characters arrive (a town gate, the Imperial City Waterfront), the game's own work per frame
rises to 16-26 ms for a few seconds: the newcomers' first updates. `NpcCreationPacing` gives a far, unseen character's
steps (body and head, clothes, hair: 7-14 ms for the body and head) a time budget per frame, but that budget is decided
at the start of the frame, before the frame's own work is known. So one such step often landed on a frame that was
already slow, and the frame took 25-36 ms: a sudden drop on the frame-rate counter (two of them on the Imperial City
flight in our tests, 4K with frame generation, 60 fps cap). **What we did.** Each waiting step is decided on its own. A
step of a character that is at least `PacingGateNearM` (100 m) away and either out of sight or still at the faint first
stage of its fade-in (the game holds far characters there) runs only after the frame's world update (all characters
and objects ticked), where the frame's time so far is known, and only if the frame then stays within a target (28 ms by default; the measurements below used 25 ms):
time so far + what the rest of the frame took in the last frames + the step's size (a high estimate from the last eight
steps of its kind) must fit; or on a calm frame (one whose own time stays below `PacingGateCalmMs`, 17 ms), one a frame,
whatever its size, so such a frame can go over the target. At most one large step runs a frame this way, the oldest
first. No step waits longer than `PacingGateBoundFrames` (45 frames: 0.75 s at 60 fps, 1.5 s at 30 fps): before that
limit the waiting steps run anyway at the
slowest even pace that keeps each one within it, so the limit never releases a pile at once. A character that comes
near, or whose fade-in goes on past that first stage, has its steps run as without the gate, ahead of the waiting ones
(each character's own steps keep their order; steps of different characters do not depend on each other); a step that
cannot be tied to a character lets everything queued before it run as before. Nothing waits during loading screens,
menus or fast travel, and character creation itself is not touched. A far character may therefore be finished up to
45 frames later than without the gate; one that is drawn at that faint first stage shows it that much longer.
On the Imperial City flight in our tests (4K, frame generation, 60 fps cap, three flights each way in one game, alternating)
the Waterfront's frames of 28 ms or more went from 19 to 10 per flight on average (10-24 without the gate, 7-14 with it);
its short drops remain: part of them is the frames' own work, part are waiting steps released when their character's
fade-in goes on (10-15 per flight). Timing only (our own steps, in each character's order). `PacingBaseGate=0` is the old behaviour; a number
from 18 to 50 sets the target in ms (28 by default, 1 = 25; live).

### A held far character stays faded out until it is built (`PacingGateShownHoldMs`, part of `NpcCreationPacing`)

**The problem.** With `PacingBaseGate` a far character's body or clothes step can wait for a frame with room while its
fade-in (1.25 s, by dither) already runs. So the unfinished body (the stand-in the game shows until the body step has
run) can start to show faintly (our side effect of `PacingBaseGate`, which this key removes; with the key off it can
still happen), and when the fade-in goes on past its faint first stage the waiting steps are forced out
at once, often on slow frames. **What we did.** Every character's dither reaches its meshes through one game function;
the fix raises only the number handed to it, for one character at a time. While a far character that has not started
to show (its fade-in in its first quarter unit) has steps held by the gate, what reaches its meshes stays at "fully
faded out", the state of the first frame of every fade-in. The hold ends when its steps have run, after
`PacingGateShownHoldMs` (1000 ms) at most, or when the game's own fade-in is 0.375 s from its end
(`PacingGateShownHoldEnd`, 10 = the last quarter second, plus a small window), whichever is first. Then the shown dither
falls with the game's own value, a little faster (up to about 3 times when the hold lasted its full window; about
1.05 times after the 40-85 ms holds typical in our play), and reaches zero exactly when the game's fade-in ends, so
the character is left exactly as the game leaves it, at the game's time. The game's own fade value, its end, and the
switch-on of the character's AI that the end makes are not touched; the dither is only ever raised, never lowered, so a
character is never more visible than in the game. The gate makes the held steps run before the fade-in ends: from the
deadlines of all waiting characters it works out when they must start, one step a frame (more a frame only when one a
frame can no longer make it, at low frame rates; at most four), so the steps are spread out instead of forced out
together at the end. If a character's weapon or shield step ran before its body step while it is held (or just before
its hold began), its remaining steps get a deadline 0.1 s later: until then they may still wait for a frame with room,
then they run in the spread (one a frame, not all at once), so the weapon (which the game never fades) usually shows
without the body for about 0.1-0.2 s, at most until the hold ends (under a second). What
changes on screen is when a held far character becomes visible: later in its fade-in (up to about 0.9 s), then faster.
On the Imperial City flight fewer steps were forced into slow frames (3-5 per flight against 6-10, ours, 4K with frame
generation, 60 fps cap; measured on the build before this release's review fixes, which changed the rule that picks when
each step runs); the frames of 28 ms or more did not differ clearly in our few flights.
On by default (`PacingGateShownHoldMs=1000`; a restart to change it from 0, then live, 0 = the game's fade).

### A held far character's steps wait their turn in slow frames (`PacingGateDueHold`, part of `NpcCreationPacing`; our bug since 1.5.0)

**The problem.** With `PacingGateShownHoldMs` the steps of far characters that are held faded out get deadlines before
their fade-ins end, and the gate works out how many of them must run each frame to meet them all: one a frame, more
only when one a frame can no longer make it. When frames got slower (a cell crossing's busy second) or several
characters arrived with deadlines close together, more steps became due than the frame's turn allowed, and the ones
without a turn were treated as no longer held: they ran at once, by the ordinary budget or to help another character's
fade-in, often several in one frame. That is a slow frame made by our own pacing (an earlier version of this mod, not
the game). On a road crossing near Battlehorn Castle on our 4K flights (frame generation, 60 fps cap), 18-23 steps a
ride ran this way. **What we did.** Such a step now keeps waiting, exactly as a held step does, as long as the gate's
own test would still hold it (its character found, far, out of sight or still fully faded out, and at least
`PacingGateNearM` away) and it is not queued before a step whose character is unknown. It still runs in a later frame's
turn, in a frame with room, by `PacingGateBoundFrames`, or at the latest when the game's fade-in reaches the point set by
`PacingGateShownHoldEnd`, so it runs before the character shows and before its AI starts, as before. A character's steps
keep their order: if any of them is free to run, none of them waits. Timing only, the same steps in the game's order;
such a far character can start to show a little later in its fade-in, within the same bounds. In our first flights
(two per setting, preliminary) the frames of 28 ms or more around that crossing went from 8.5 to 5.0 a ride; the gaps
between shown frames that you can see with frame generation on were 0-1 a ride either way.
`PacingGateDueHold=0` is the old behaviour (live; on by default).

### Far characters arriving out of sight do not animate for their first second (`FadeInUnseen`, part of `NpcCreationPacing`; engine behaviour, idea from Epic's Unreal Engine 5.5)

**The problem.** The engine animates a character only while it has been drawn within the last second. Whether something
hides an object is only known a frame or two after the object first appears, so in its first frames a new character is
drawn and counted as seen even when a building is in front of it, and that one stamp keeps it animating at full rate for
a whole second. In this game every new character also fades in over 1.25 s, so nobody can see it in those frames
anyway. At the Imperial City Waterfront a crowd of six to nine citizens is created 120-150 m away behind the buildings as
you approach, and for that second the game evaluated up to 15 animation poses a frame instead of 4, while the game thread
waited for them (ours: 6-7 ms a frame in a cold start, 4K with frame generation, 60 fps cap). **What we did.** Epic changed
the engine in Unreal Engine 5.5 (commit 8dd2cb4237): an object counts as drawn only once its hidden-or-not state is
known. We do the same where it matters, without touching the renderer: right after a far character's fade-in step each
frame, any of its animated meshes that has not been drawn for 0.2 s (counted from the last two frames, so a single slow
frame does not count as time unseen) is marked as not seen any more (as the engine itself would after one second). A character that is drawn, in view or through its shadow, is never touched and animates exactly
as before, at every stage of its fade-in; a hidden one stops animating 0.2 s after its first frames instead of a second
after. Its animation then starts when it is first seen, the same as for every hidden character in the game after its
first second, so this is equivalent, not identical. Weapons and shields, the textures' own streaming time and the
character's own "seen" time are left alone. In our cold-start Waterfront test (four runs, alternating) the arrival's
animation work ended 0.3 s after the last character was created instead of 1.0 s, the game thread's wait for it fell from
6-7 to 1.5 ms a frame, and the frames' time over 16.7 ms in the arrival roughly halved (342-357 against 135-181 ms). On
the full Imperial City flight in a warm game (four flights, alternating) the Waterfront's frames of 25 ms or more went from
20 to 15 per flight and its time over 16.7 ms from 729 to 603 ms; the two short drops there remain, made by the arriving
characters' other work (their creation steps, movement and the frame's wait for the render thread), which this does not touch.
`FadeInUnseen=0` is the old behaviour (live after a start with 1).

### The old engine's frame in fights: no sleep for a finished path finder, no profiling timer (`OtFrameTrim`)

**The problem.** In a big fight the game thread waits each frame for the old engine's own thread. That thread starts
each frame with a short sleep (1-2 ms) whenever its path finder is busy, a yield from the single-core days so the path
finder gets the CPU, and it reads a high-resolution timer 66 times per scene-graph update only to store profiling times
nothing reads (about 0.9 ms per frame in the public `actors` scenario's fight, `actors-battle`, lab timers).

**What we did.** Bit 1 (`OtFrameTrim` 1 or 3): instead of sleeping, the thread waits on the path finder's own "done"
signal with the same timeout, so it goes on as soon as the path finder is done, at once when it has nothing to do, and
after the full time otherwise (the signal is handed back, so the old engine picks it up as before). Bit 2 (2 or 3): the
timer answers 0 without asking Windows.

**Why the game can't change.** Bit 1: the old engine then sees the same "done / not done" as after the original sleep;
only its frame starts earlier (thread timing, as varies anyway). Bit 2: the stored times are read by nothing but the
profiling code itself: checked in the code and with hardware watches on those values in fights (not covered: menus,
saving and loading, the console). `OtFrameTrim=0` turns it off (live; installed at start-up).

### Missing voice files answered from memory (`LooseMissCache`)

**The problem.** For every spoken combat line the old engine checks twice on disk whether a loose voice file exists;
it never does (the remaster keeps its voices in its archives), and these checks run on the thread the game waits for.

**What we did.** A voice file path found missing once is answered "missing" from memory afterwards (exact path; only
"does not exist" answers are remembered). Every other path, and every file that exists, is checked on disk as before.

**Why the game can't change.** The answer is the same as long as no loose voice file is added to the game folder while
the game runs; a mod manager's virtual file is found on the first check and never remembered. `LooseMissCache=0` turns
it off (live; installed at start-up).

### Old cells unloaded over a few frames (`CellBufferPacedEvict`)

[Evidence](research.md#cellbufferpacedevict).

**The problem.** Every ~4,100 units of travel the old engine shifts its 5 x 5 grid of loaded cells, and the game thread
waits for that frame (the short hitch when crossing open country). About half of that frame is unloading: not the row
you just left (it stays loaded), but the oldest of the cells the engine keeps around "just in case" behind the grid
(its exterior cell buffer, 36 slots for the default 5 x 5 grid, set by `uExterior Cell Buffer` in Oblivion.ini). The
buffer is kept in "most recently used" order; when the new row's 5 cells (9 on a diagonal) come in, the 5-9 oldest
buffered cells fall off its end and are taken apart on the spot: their buildings, NPCs and animation, all inside the
crossing frame. At Kvatch that is 5-20 ms of a 17-34 ms frame.

*Analogy:* a shelf that holds exactly 36 boxes. To put 5 new boxes on it, someone has to empty and fold 5 old boxes first,
while everyone waits. Give the shelf 9 spare places and the old boxes can be emptied one at a time over the next moments.

**What we did.** When the game makes the buffer at start-up, the fix gives it 2 x uGridsToLoad - 1 spare slots (9 for
the default grid: as many as one grid shift can bring in), the same as a player who sets a bigger `uExterior Cell
Buffer` in Oblivion.ini, a setting the old engine has always had. A crossing now pushes the oldest cells into the spare
slots instead of off the end. Then, in each of the old engine's following frames that do not shift the grid, the fix
unloads one cell from the end of the buffer with the game's own unload call, exactly as the game unloads a cell that falls
off the end: oldest first, on the same thread, at the point of the frame where the game itself shifts and unloads cells.
After 5-9 frames (a tenth of a second) the buffer is as the game would have it. Doors, coc, fast travel, loading a
save and any jump of more than one cell unload the overflow in their own call, as before. The game writes Oblivion.ini
back when it quits; the fix makes it write your own value, so the spare slots are never saved.

**Why the game can't change.** The first 36 slots hold the same cells in the same order as
in the game at every moment (each new cell is inserted the same way; only what falls off goes to a spare slot instead of
being unloaded); the cells the game would unload are unloaded a few frames later, in the game's order. A cell you
turn back to before it was unloaded is found in a spare slot and used again instead of being unloaded and loaded
again, as with a bigger buffer setting. Every part of the old engine that reads the buffer loops over the setting's
value and skips empty slots; nothing assumes a smaller count. The world simulation, the threads and the hand-over
between the game thread and the old engine are unchanged; no frame waits longer. Found by shape (the buffer's
construction, the insert and its unload, the two per-frame grid-change calls, the ini writer); if any one differs the
fix stays out.

**Measured (2026-10-17, Kvatch wall flight, `AnimTeardownParallel` on in every comparison, the fix switched live in one game):**

| | 480p `small`, on/off/off/on | 4K play settings (60 cap, FG), off/on/off |
|---|---|---|
| crossing frame (old engine), mean of 7 crossings | 24.9 / 26.2 -> 13.2 / 14.3 ms | 27.6 -> 13.7 ms |
| game thread's wait in it, mean | 21.9 / 22.6 -> 10.6 / 11.7 ms | 19.9 -> under 4 to 9 ms |
| worst crossing's wait | 31 / 29 -> 12 / 13 ms | 28 -> 9 ms |
| each later unloading frame | +3.5 ms old-engine frame on average (1.2 ms median per cell, one heavy cell 10-13 ms); the game thread's wait in it 6.8 ms mean, 17 ms worst | worst wait 16 ms |
| slow game-thread frames (>= 25 ms) with a wait >= 8 ms | | 7 (worst 46 ms) -> 2 (26, 32 ms) |

What is left of the crossing frame is the incoming row (temporary data load ~3.5 ms, attaching the cells ~3.5 ms) and the
old engine's ordinary frame work. `CellBufferPacedEvict=1` is on by default.

**A little later (`CellBufferEvictDelayMs`, 1500).** In the first second after a crossing the game is busiest bringing in
the new row's people and things. Since 1.3.0 the one-per-frame unloading starts 1.5 seconds after the crossing instead of
right after it. The same cells are unloaded in the same order on the same thread, only later; until then the cells about
150 m behind you stay loaded, as with a bigger buffer. If a second crossing comes within those 1.5 s (moving diagonally
near a cell corner) and the spare slots are still full, the game unloads the extra cells inside that crossing frame, as
it always does; the log counts how often. We measured no frame-level gain (lab analysis of play rides: the unload is about 1.5-2 % of a ride's time
over 16.7 ms); it is on by the maintainer's choice. `CellBufferEvictDelayMs=0` starts right after the crossing (live).

### A busy cell unloaded in steps (`CellEvictSplit`, part of `CellBufferPacedEvict`)

**The problem.** `CellBufferPacedEvict` unloads one cell per old-engine frame, with the game's own unload. A cell with
many people in it makes that one frame long: for one cell of the Imperial City Waterfront (187 objects, ten characters)
about 20 ms, of which the characters' clean-up (mostly their animation) is 17 ms; the game thread waits for that frame
(24-33 ms frames in our flights). **What we did.** Before the cell's own unload, the fix takes `CellEvictSplit` (2) of
its characters' bodies (their 3D) per frame with exactly the call the game's unload makes for each of them, under the same
lock, on the same thread, at the same point of the frame, in the game's order among the characters (ahead of the
cell's other references); the cell stays in its spare slot
meanwhile, and once fewer than two characters are left the game's own unload takes the rest, finding the cleared
characters without their 3D, as it finds any reference that has none. In our flights that cell went from one step of
20.7 ms to 5-6 steps of 3-5 ms, and the game thread's longest frame at that unload from about 24 to 17-18 ms (two
hidden runs, game thread only); what you see on screen at that spot did not change measurably in the flight we
watched. **Why the game can't change.** The cell is already out of the loaded grid, about 150 m behind you (nothing in
it is drawn), its references are cleared by the same calls, only spread over 2-5 more old-engine frames (about 35-85 ms), and the unload itself is the game's. Two
calls in that clean-up behave differently for a cell that is not being unloaded (they remove arrows stuck in the
character and notify spell effects aimed at it), so a step runs only where both do nothing: not while any arrow is in the
world, and never for a character that a spell effect is aimed at; those cells get the game's own unload. A cell you turn
back to within that tenth of a second reloads its characters as it reloads any reference without 3D: later than
without this key, never later than in the game itself, which had already unloaded the whole cell. The cell's decals stay until its unload, a few frames after its characters went. A small gain: in our
tests it removed no drop you would see by itself. On by default (`CellEvictSplit=2`; live, 0 = the game's unload in one
step); it needs `CellBufferPacedEvict`, which works on both routes.

### A cancelled character load no longer waits for the character's face (`HeadCancelNoWait`, equivalent)

**The problem.** The old engine loads a character's model in parts; the face is built on one of its loader threads (the
character's FaceGen head: tens of milliseconds for one face). When the game cancels such a load before it is finished
(we saw it with a traveller walking along a road at the edge of the area around you, while you ride past Robber's
Glen), the cancel cannot stop a face that is already being built: the old engine's thread waits until the loader thread
has finished it, and then throws it away. The game thread waits for the old engine's thread meanwhile: one frame of
64-68 ms (two plays, the same character and the same bend). **What we did.** When the old engine's thread cancels or
finishes a character's load and that character's face is still being built (in both cases nothing uses that face any
more), it no longer waits for it. The fix keeps a reference to the face's task and to the character's load, so neither
can go away early; the loader thread finishes the face exactly as before, finds the load already done with and leaves it
alone, as it does in the game when the cancel waits. The next time the old engine's thread comes to the same step (many
times a second), the finished face is put away with the game's own call, and the two references are let go on that
thread, as the game would have done right after its wait. **Why the game can't change.** The same loads are started and
cancelled at the same moments; the character's face is built and thrown away as before and never shown; the rest of the
cancel (the other parts of the load, the loader's list) runs as it did, only without the wait. The face build reads the
character's base record, never the character in the world. It also writes the base record's cached face, which other
face code of the game uses without a lock; the game already lets that overlap a face build whenever two characters share
one base record. To keep a character with a record of its own as close to the game as that, the fix only skips the wait
while that record holds no cached face (so the build in progress has nothing to put away that is there now), never for
the player's own face (which the game rewrites when you edit your face, change race or load a save), and only on the old
engine's own thread. Up to 16 such faces are kept at once; past that, and for every other kind of load, the game waits as
before. On by default (`HeadCancelNoWait=0` switches it off; start-up only).

### The next row of cells loaded ahead (`RowPreload`, game behaviour)

The old engine keeps a 5 x 5 grid of cells around you loaded. When you ride half a cell into the next one, the grid moves
by a row: five new cells (nine at a corner) are read from the game files, set up and switched on, all in one frame of the
old engine's thread, and the game waits for that frame (a few milliseconds at every crossing, more in towns and forests).
The original 2006 game did not wait for the reading part: as soon as you passed the edge of the centre cell it asked for
the row that would come next and loaded it on a background thread, so the crossing only had to switch it on. The
remaster still asks for that row at the same moment, but nothing loads it any more.

With `RowPreload=1` the cells the game asks for are loaded with the game's own cell loader, one cell per quiet frame of
the old engine's thread (not in the frames right after a crossing, not while a menu or loading screen is up, not in
interiors), and kept in the old engine's cell buffer, where the cells you have just left are kept. At the crossing the
game finds them loaded and only switches them on. The cells and their contents are the same; nothing appears earlier,
because switching a cell on still happens at the crossing. The cell's loader also hands the cell the references that
belong to it (the persistent ones and any that lie inside it), a few seconds earlier than before: the 2006 game did the
same ahead of the crossing. A row you never enter stays in the buffer and is unloaded
like any cell you left behind. The 2006 game also loaded the cells' 3D ahead; that part is not restored, because in the
remaster it would switch on a cell's lights for the game's logic before the cell itself. Needs `CellBufferPacedEvict`
and `NpcCreationPacing`. Start-up, then live.

### Objects in the cells ahead have their files loaded first (`CellObjectPreload`, game behaviour)

**The problem.** When the old engine switches a cell on, it makes an Unreal actor for every object placed there that
can move or be taken: books, food, quills, alchemy sets, chests, clutter. Each create looks up the object's two Unreal
packages (its form asset, then its actor class, as for characters: see `CreatePreload`), and when one of them is not
loaded yet it loads it on the spot: the game thread waits for the disk inside that frame, 1-5 ms per object. A cell with
a few new kinds of objects (an alchemist's table, a bookshelf) adds them up: at the bend before Aleswell 12 ms of a
27 ms frame were such loads. `CreatePreload` cannot help there, because a cell's objects are made at once as part of the
cell's set-up, not one by one by the characters' queue.

**What we did.** `RowPreload` loads the next row of cells a few seconds before you reach it. At that moment the fix
reads each of those cells' list of placed references and notes the base form of every reference that has no Unreal actor
yet (objects and characters alike; static objects such as rocks, walls and houses are left out, because the cell's level
already loads those in the background). At the end of a frame it looks each one up as the create will (the same lookup
`CreatePreload` uses) and asks Unreal's background loader for whatever is missing: the form asset first (once), then,
once that has loaded, the actor class it names. The requests go in just below the game's own background loads, so the
level files of the cells you are entering are not held up; if a create needs one of these files before it has arrived,
the create's own load raises it to the top, as the loader does for any request made twice. The loads take about 0.07 s.
When the crossing then switches the cell on, the game makes its objects as before and they find their files loaded. At
most 16 requests per frame; a kind of object is asked for again only after 20 s; the requests stop at a menu, a loading
screen or a pending fast travel.

**Why the game can't change.** No create is moved, held back or reordered; the only difference is when the same
packages are loaded, by the same loader, with the same contents. A create whose file is still loading waits only for the
rest; one whose file is not there loads it as before. Nothing is kept: a file loaded for a cell you then turn away from is
used by nothing and is freed by the game's next garbage collection, like any other unused file. One side effect in
timing: Unreal's timed garbage collection does not start while files are loading, so a pass can come up to the tens of
milliseconds a batch of these loads takes later, as with any load the game makes.

**What it gives.** In our 4K test rides (two with and two without, interleaved) the objects' loads from disk inside a
frame went from 5-7 per ride (10-11 ms in all) to none, apart from one at the start of a ride, before any cell had been
loaded ahead. At the bend before Aleswell the cell's 13 objects took 6 ms instead of 14-20 ms and the longest frame went
from 26.6 ms to 16.7 ms. At the exit from Fort Urasek the frame stays long (27-32 ms): there most of the time is spent
making people, not loading files. The work at the frame's end averaged 0.06 ms in the frames that had some, 0.5 ms at most.
Needs `NpcCreationPacing`, `RowPreload` and `CreatePreload`. `CellObjectPreload=0` turns it off (live; installed at
start-up).

**Asking again when the row is switched on (`CellObjectPreloadRelook`, on by default).** A file loaded ahead is
used by nothing until the crossing switches its cell on, so the game's timed memory clean-up (about once a minute) can
free it again in the few seconds in between, as it frees anything else that nothing uses. We saw one case in a play: a
book at Dasek Moor was read from disk inside the frame while the game loaded the new cells around it, and the frame took
0.24 s. In a test ride we forced a clean-up pass between the look-up and the switch-on: it freed the book's file every
time (4 of 4). With `CellObjectPreloadRelook=1` the fix remembers the cells it looked at ahead of time (at most 24) and
the kinds of object it found in them. When the game then shifts its grid, those of the remembered cells that came into
the grid are looked up again as at the first time, without the 20-second wait, and a file that has gone since is asked
for again. That happens when the row is switched on, from a few frames to a few tenths of a second before the object is
made, and the request waits behind the game's own loads of the new row until the object's own load raises it. So it can
shorten such an in-frame load, not remove a wait on a busy loader. In the test the book's file was back in memory 78 to
94 ms after the new request, but the in-frame load itself did not happen in any of our rides, with or without the
option, so the gain is not yet shown in the game. A file whose earlier request the fix still follows is not asked for
again; other files still on their way may get a second low-priority request, which the engine's loader merges into the
load already running. At most 256 kinds of object per grid change, and the usual cap of 16 requests per frame. The grid
change itself reads no cell again (it uses the list from the first look); in the test ride the earlier version, which
did read them, took 25 microseconds on average and 54 at most per grid change. Only when a file is loaded changes, never
which objects are made or when, so it needs no look-changing trade-off; it is on by default.

### Characters half built before they arrive (`CreateAhead`, game behaviour)

When the old engine switches a cell on, every character in it is created on the game thread in one piece: Unreal's
`SpawnActor` (the actor, its components, the body's first animation set-up, its physics: about 3.8 ms for a person) and
then `FinishSpawning` with everything after it (the construction script, the start of play, the looks, the tie to the
old engine's reference: about 2.5 ms). The pieces of a crowd come one per frame, in frames that are busy with the new
cell anyway: a run of long frames where people appear.

With `CreateAhead=1` the first half is done a few seconds earlier. Who will come is known ahead of time in two ways.
`RowPreload` loads the next row of cells before the crossing, and a loaded cell holds its references; the fix reads each
character or creature reference that has no actor yet (its id, its base form, its place and the scale the game will ask
for, read with the reference's own function). Creatures and people that the game places from its levelled lists are in no
cell ahead; for those, up to three spare actors are kept for a base form the game has created in the last 90 seconds.
At the end of a frame, after the frame-rate cap's wait, at most one such actor is built with the game's own
`UWorld::SpawnActor` and the game's own spawn settings (copied from one of its creates), and only when the frame that
just ended waited at least `CreateAheadSlackMs` in the cap, when `NpcCreationPacing` holds no work back, and when the
character's class is loaded (`CreatePreload` asks for it). The actor is made 500 m below its place in Unreal's
"deferred" state: it has not begun play, does not tick, has no controller and does not think. Its parts are registered
as for any spawned actor (the render and physics scenes hold them, 500 m below, and the level's actor list holds the
actor), but the game is not told of it: Unreal normally tells everyone who asked to hear of new actors (two notices
inside `SpawnActor`); for an actor built ahead those two notices are held back.

The game's create then runs as always. Where it would call `SpawnActor`, it gets the actor that is waiting, but only
when it asks for exactly what was built: the same class, the same spawn settings field by field, and the same scale to
the last bit, and only while it still stands exactly where it was built. At that moment the actor's creation time is set to the world's time (so its age is the same as without
the fix), and the two held-back notices are made, in Unreal's order, so everyone hears of the character at the same
point of the create as without the fix. For the two notices the actor's place is the one it asked for (where Unreal's
own `SpawnActor` would have put it by then), and right after them it goes back to 500 m below until the next step moves
it, because that step works out the final place from where the actor was built. This matters: the game keeps an index of
where every character stands, which the other characters' steering uses to walk around them; it files a character by
its place at the notice and files it again only when it moves (or when the whole index is rebuilt, every 5 minutes). An
earlier test build announced the actor while it was still 500 m below, so a character that stood still was missing from
that index at its real place for up to 5 minutes. What still differs for the listeners: the first notice ("about to be
initialised") comes after the actor's parts were already set up, and at the notices the actor's rotation and parts are
still the ones it was built with (none of the game's listeners reads them). An actor that is thrown away unused is never announced, and its removal is not announced
either (Unreal's two "destroyed" notices are not made for it). Its own
`FinishSpawning` call, with the transform it asked for, puts the actor at its place (Unreal does
this for any deferred actor whose final transform differs from the first), and everything after that is the game's code
as before: the character is started, dressed, tied to its reference and faded in. If anything differs, the waiting
actor is destroyed and the game spawns its own, as without the fix. (A kind of character whose actors turn out to have a place of their own relative to where they are built is then no longer built ahead; the log says so once.) In our tests a create that found its actor took
2.9-3.4 ms instead of 6.1-6.9 ms, the characters ended at the same position, rotation and scale as without the fix, and
their first visible poses stayed within the differences between two runs of the game itself. What that does to the
frames: at the Waterfront (five flights each way) the frames that hold a character create were 20 ms or longer 25 % of
the time instead of 55 %; the longest frames there (28 ms and more) did not change, they are mostly not creates. The
build itself is not free: a frame that builds an actor ahead averaged 16.7-16.8 ms, at most 18.5 ms on the Waterfront
flight and 21.75 ms on a 4K route with long jumps.

An actor is never built from a class the game's garbage collection is taking away. Who will come is noted a few
seconds before the build, and the character's class (its blueprint) may by then be in memory only because it was loaded
early: nothing refers to it yet, so a garbage-collection pass in between may find it unused and free it. So nothing is
built while a garbage collection is still clearing memory, and every build looks the class up again at that moment and
uses only what it finds then (Unreal's lookup never returns an object that collection has already given up). Once an
actor of it exists, the class stays in memory as long as the actor does, as in the game. (A lab build of ours before
this release missed this and crashed; no release had it.)

Nothing built ahead is kept across anything that may change the world: when a menu or a loading screen stops the game
(doors and fast travel included), when a fast travel is pending, when a save starts (any save, whatever
`SaveBytesBulk` says), or when the key is switched off, every waiting actor is destroyed with the game's own destroy
call. One whose create has not come after 20 seconds is destroyed too, one per frame and only in frames with time to
spare; at most 12 wait at a time, and each is tracked the way the engine tracks weak references, so an actor the
engine removed by itself is never touched. If Unreal's `SpawnActor` ever fails while building ahead, the fix switches
itself off until the game is restarted. Without a frame-rate cap no frame has spare time and nothing is built ahead.
Needs `NpcCreationPacing` and `CreatePreload`; `RowPreload` supplies the cells ahead. Start-up, then live.

`CreateAheadPool` sizes the spares (24 by default since 1.6.0). With 0 at most 12 actors wait and spares are only built while fewer than
8 wait, and a spare waits until its kind has not been made for 90 seconds. In four of our plays that kept the waiting
spares on the kinds of the last town or fast travel while the road's creatures came without one: about half of the
creates that found no actor found the pool full of other kinds. With 12-32 up to that many wait (spares while four fewer
wait), and when the pool is full and a kind the game made in the last 20 seconds has fewer than three spares (and its
spare could be built at once), one spare of a kind not made for 20 seconds (and made longer ago than the kind that wants
the room) is destroyed, in a frame with time to spare and as that frame's only work, so the next such frame can build
the wanted spare. More of the levelled creates then find an actor waiting; the price is more actors built in quiet
frames that end up thrown away unused (each build is a frame of about 17 ms, as above), a little more garbage for the
next clean-up, and more memory. Live.

`CreateAheadLevelled` is about the levelled creatures and people the game has already placed. When a cell is switched on
for the first time, the game picks each levelled spawn from its list and makes a run-time reference (an id starting with
FF) for the one it picked; that reference stays in the cell's list while the cell is switched off again behind you,
with its kind and place kept. When you come back, the cell's switch-on makes its character again, at the crossing, one
per frame, like a placed character. With 1 the cell walk that reads the placed characters of the cells ahead also reads
these references, so the first half of their creates is built ahead in the same way, for that very reference, instead
of waiting for a spare of its kind. The game's pick is never made or changed by the fix: it only reads references the
game made earlier. A create takes such an actor only when it asks for the same base form as the one read (a run-time id
could in principle have been given to another reference since); a create that comes before its actor was built finds a
spare of its kind as before. The price is more builds in quiet frames when you turn away before reaching the cell (each
is thrown away after 20 seconds, one per quiet frame). 0 = run-time references get spares only. Live.

`CreateAheadDueMs` is for crossings that come after a stretch with no quiet frame. Riding up to a town gate at 4K with
the frame cap at 60, the frames before the crossing are often all a little over the cap (17-18 ms) because of the people
and horses that arrived a few seconds earlier, so CreateAhead, which only builds in frames that slept in the cap, builds
nothing, and the townspeople it noted in the row ahead are created in one piece at the crossing (7-11 ms each, on frames
that are already full). With a target set (25 = the frame budget the fix's other pacing uses), a character noted in the
row ahead may also be built after a frame without that sleep, when the next frame stays within the target with the
build in it: the largest of the last four frames plus the largest of the last eight builds must fit. At most four such
builds a second and at most 8 such characters waiting at once, only for characters noted within the last 6 seconds,
never within a second of a character create, within 2.5 seconds after the world's cell grid moved, just before it
moves (the grid moves when you pass the middle of a cell; the fix looks at your current speed and direction), or before
a frame the fix already knows will run the game's memory clean-up or load or unload a cell. The build and the later
hand-over are exactly CreateAhead's; what changes is only that about 3 ms of a crossing move to a frame or two in the
seconds before it (a 17-18 ms frame becomes 20-22 ms, so that one frame starts about 3 ms later). When you turn away
before the crossing, the builds are thrown away like CreateAhead's other unused ones, also in frames without time to
spare under the same rules, so a long ride does not fill the waiting room. The key needs a frame-rate cap; without one
it does nothing. 0 = only frames with time to spare, as before. Live.

`CreateAheadMenuKeep` is about the moment a conversation or an in-game menu closes. The characters CreateAhead has
built and is holding for the game were thrown away the moment a conversation or a menu opened, 10 to 24 of them in our
play logs. Throwing one away also removes its physics bodies, but while a menu is open the world's physics does not run,
so those removals wait and are all done in the first physics step after the close: with 15 held characters that step
spent about 4 ms on them, on the frame that is already the busiest of the close. With 1 the characters are kept through
the conversation or menu instead and thrown away after it, one per frame and only in frames that have room for it, not in
the first frames after the close. They are never handed to the game after a menu (the game makes those characters
itself, as without the key), so what the game gets is the same; only when the unused ones are thrown away changes. In
the first frames after the close nothing of them is thrown away at all, and when room is needed later the kept ones go
first. With a frame-rate cap, if no frame has room for 20 seconds after the close, they may also go in frames that keep
within 25 ms (the 20 seconds start again at every menu); without a cap, or otherwise, they stay until the next loading
screen, fast travel or save. Nothing is built ahead in those first frames either. The cloth pass after the close leaves the kept characters'
pieces out, so they add nothing there. A loading screen, a fast travel or a save still throws them away at once, as
before. 0 = thrown away when a menu opens. Live.

## Doors, loading screens and start-up

<a id="preparecollisionbehindloadingscreen"></a>

### Collision prepared behind the loading screen (`PrepareCollisionBehindLoadingScreen`)

[Evidence](research.md#preparecollisionbehindloadingscreen).

**The problem.** After a door into another area, a city gate or a fast travel, the picture comes back with one long frame (120-230 ms) about a tenth of a second into the fade-in. While the new area loads behind the loading screen, the game keeps the world frozen, and freezing also switches off the physics engine's tick. So the physics engine is never told about the thousands of collision objects the new area brings (walls, rocks, furniture, trees). When the world starts again, the first physics step has to take all of them in at once: create each one and sort it, one by one, into the lookup structure that finds what touches what. The game waits for that, in a single frame, while you watch the fade-in.

*Analogy:* a librarian who isn't allowed to shelve anything while the delivery trucks unload, and then has to shelve the whole delivery before the library can open.

**What we did.** Just before the game starts the fade-in, while the world is still frozen behind the loading screen, we ask the physics engine for a "flush": a tick with a time step of zero. That's the engine's own way of saying "take all pending changes and update your lookup structures, but don't move time forward". Unreal uses the same zero-time tick in its editor every frame and to flush a physics scene. The work runs on spare CPU cores while the game is still busy behind the loading screen, and when the game's own last loading step is done we also refresh the copy of the lookup structure that the game uses for line-of-sight and collision checks, just as the end of every physics frame does.

**Why the game can't change.** With a time step of zero nothing is simulated: the engine's step loop needs time to pass, and the engine itself skips all physics callbacks for a zero tick. Nothing moves, falls, collides or wakes up, no collision or hit event fires, and nothing is reported back to the game. The world, the fade-in and your controls start at exactly the same moment as before, because the fix doesn't touch the freeze, the timers or the fade. It only runs for a frozen door, gate or fast-travel transition (not for menus, interiors that are already running, or loading a save), and only with the engine's normal (synchronous) physics. The DLL checks every piece of game code it relies on, including that the freeze really is what switches physics off. The objects and views after arriving looked the same in screenshots with the fix on and off.

**Effect** (wawnet inn exits, Cheydinhal city gate, fast travel; same game session, fix switched on and off):

| Setting | Frame as the world starts, before | After |
|---|---|---|
| 720p, FSR Performance | 144-199 ms (median 164) | 29-60 ms (median 37-41) |
| 4K, FSR Performance + frame generation | 123-136 ms (median 132) | 18-26 ms (median 21), no slow frame left in the fade-in |
| Fast travel (720p / 4K) | 86-147 / 77-129 ms | 36-59 / 19-36 ms |

The extra work behind the loading screen takes 2-14 ms of game-thread time plus 3-12 ms for the refresh, so the picture comes back as early as before.

---

<a id="streambehindloadingscreen"></a>

### Textures streamed behind the loading screen (`StreamBehindLoadingScreen`)

[Evidence](research.md#streambehindloadingscreen).

**The problem.** When a door, a city gate or a fast travel starts, the game empties its texture memory: it sets the
texture pool to 1 MB, so every sharp texture level is dropped while the new area loads, and keeps the real size aside.
Once the new area has loaded, a timer on the loading screen checks twice a second whether it is ready and then starts
the fade-in. The first thing the fade-in does is put the pool size back and wait until the new view's textures are
streamed in again, so that the world never appears blurry. That wait is the long, frozen last image of every loading
screen: a tenth of a second to more than half a second after every door, longer after stepping outside (measured on our
PC; the contributor's measurements: pull request #34). Meanwhile the loading screen had been sitting idle, the area already loaded.

*Analogy:* a shop that clears its shelves while the delivery is unloaded, and only starts restocking when the first
customer is at the door, although the stockroom had been ready for a while.

**What we did.** As soon as the game has armed that fade-in timer and its loading has gone quiet (the same checks the
timer itself uses: no files still loading, no travel pending), the fix puts the stored pool size back, with the same
call and the same value the fade-in would use, and asks the texture streamer for its normal update once per frame
until the fade-in. Those updates only queue the texture loads and return; nothing waits for them. When the game's
fade-in then makes its own wait, the textures are already in and it is over in a few milliseconds.

**Why the game can't change.** The game's own steps all still happen, in the same order: its timer, its fade-in, its
pool-size call and its wait for the textures. The fix only does part of that work earlier, behind the loading screen.
The freeze, the fade and the moment you get control are not touched, so the world never runs while you can't see it.
The first picture is the one the game's own wait produces, fully textured, just sooner. Starting even earlier (right
when the timer is armed) was tried: it competed with the area's last file loads and sometimes cost the timer one more
check, half a second more loading screen, so the fix waits until the loading has gone quiet. The fix finds its game code
by byte patterns (the timer and its checks, the function that arms it, the stored pool size, the texture streamer) and
stays out with a log line if anything differs.

**Effect.** The contributor's measurements (the Cheydinhal inn door, a city gate and fast travel, at two resolutions):
pull request #34. Ours: our PC, small profile (854x480), Cheydinhal inn door, switched live A B B A A B: the fade-in's
texture wait 0.3-1.9 ms with it against 99-710 ms without; the loading screen a little shorter at every transition
(arriving outside 6325 -> 5977 ms, entering the inn 89 ms shorter, leaving it 4402 -> 3949 ms); hitch time after the
exit -29 %; the end pictures within the run-to-run difference of two runs without it; 2.1-2.7 ms more main-thread work
per loading-screen frame, behind the loading screen.

### The new area drawn a few times behind the loading screen (`DrawBehindLoadingScreen`, equivalent)

**The problem.** After a door, gate, fast travel or save load, the game keeps the new area frozen and hidden behind the
loading screen and draws nothing of it until the loading screen fades out. The first frame then does all the first-time
work at once (graphics structures, shadows, lighting history), while the last loading picture stays on screen.

**What we did.** At the moment textures start streaming behind the loading screen (above), the fix switches on the
drawing of the still-frozen area for 3 frames, behind the opaque loading screen, and then hides it again with the
game's own setting until the game's own fade-in shows it. Nothing moves or runs for it: only drawing, the same switch the
game itself uses. It only starts while the game still holds the area frozen, and it never hides the area again once the
game has shown it itself (an interior the game unfreezes on its own, or the game's fade-in). Without the fade-in hook of
`PrepareCollisionBehindLoadingScreen` it does nothing.

**Why it is equivalent, not identical.** The area, the camera and the time are the game's; only the first-time work moves
into frames nobody sees. The first visible frame continues the image history of those frames at the same camera, where
the game would start fresh (if the camera moved in between, it starts fresh as in the game). Rarely the loading screen
stays one more half second (1 of 28 test arrivals at 4K); on average the loading picture went away 76 ms (small window)
to 350-500 ms (4K) sooner (lab door and fast-travel tests, not in the public benchmark). `DrawBehindLoadingScreen=0` turns it off (live).

---

<a id="unfreezebehindloadingscreen"></a>

### Exits settle behind the loading screen, like entries (`UnfreezeBehindLoadingScreen`, trade-off, off)

[Evidence](research.md#unfreezebehindloadingscreen). **A trade-off**: off by default, switched on only by choice. It
keeps the world running behind the loading screen for longer than the stock game does after an exit, which this
project's rules do not accept as a default.

**The problem.** Step into an inn and the picture fades in on your character standing normally in a room that is
already lit and textured. Step out of it and you see your character drop into place, the shadows and lighting of the
street settle and textures sharpen as the picture comes in. The game treats the two differently: once an interior has
loaded, the game lets the world run behind the loading screen for the second or so before the fade-in; after an exit,
a city gate or a fast travel, it keeps the world frozen (and not even drawn) until the fade-in has started, so all of
that settling happens in view.

**What we did.** With `UnfreezeBehindLoadingScreen=N`, when the new outdoor area has loaded and the world is still
frozen, the fix calls the game's own "loading over" step, the one the game itself calls for interiors, and lets the
world be drawn behind the loading screen. The loading screen then stays up until the world has run N ms of real frames
(at most 3 s more): the game's twice-a-second check that starts the fade-in is skipped until then. After that the
game's own fade-in runs as before. Drawing the world behind the loading screen while it stayed frozen was tried on its
own and was not enough (the character still dropped into place).

**What it changes.** This is not "same gameplay": like after entering an interior, the world runs for about a second
before you see it, so nearby NPCs and creatures can move, and the loading screen is about 1 s longer. Entries are left
alone (the game already does this for them).

**Effect.** With N = 1000 the exits leave their freeze about a second before the fade-in, and the loading screen is
about that much longer; entries are as before. The contributor's measurements: pull request #34 (we have not measured
this optional key).

**Fast travel and save loads on their own** (`UnfreezeBehindLoadingScreenFastTravel=N`, 0 = the same as above). After
a fast travel the grass of the new area is still filling in during the first second or two of the fade-in (it needs
longer with the world running than after a door; pull request #34). With this set, a fast travel holds the loading
screen N ms instead, and doors and gates keep `UnfreezeBehindLoadingScreen`'s value. The fix recognises a fast travel
by the map's own fast-travel request, which runs once for each fast travel from the map (and never for doors).
Loading a save (Continue, the Load menu, quickload) gets the same value
as fast travel: its textures need as long. The fix tells it from a door by what the game did: a load reads its save
file through the engine's save system, a door or a gate reads none. A loading screen with a save read since the
previous one ended gets the longer hold (the contributor's checks: pull request #34).

---

<a id="fadevtflushskip"></a>

### No texture flush in the middle of the fade-in (`FadeVtFlushSkip`, trade-off, off)

[Evidence](research.md#fadevtflushskip). **A trade-off**: off by default (`FadeVtFlushSkip=0`), switched on only by
choice.

**The problem.** After a door, a city gate or a fast travel the picture fades in over 2.5 seconds. 1.5 seconds into
that fade the game empties its whole cache of streamed ("virtual") textures. Walls, roofs and stairs that had already
loaded behind the loading screen go blurry while the picture is still coming in, then load again: about 8 seconds with
the game's upload rate, about 2 seconds with `VtStreamingUploads=64`. It looks like a flash of blur right as you arrive.

*Analogy:* a stage crew finishes setting the scene, the curtain starts to rise, and halfway up someone clears the props
off the stage and the crew has to put them back while the audience watches.

**What we did.** The flush is run by a timer the game starts with the fade-in. With `FadeVtFlushSkip=1` the timer still
starts and fires, but what it would run (the console command `r.VT.Flush`) is skipped, so the textures loaded behind the
loading screen stay. Needs a restart to switch on; afterwards it can be switched while the game runs.

**What it changes.** The picture during the fade no longer loses detail, so it is not "same image" during the fade. Why
the game flushes is not known; in tests the picture a few seconds after arriving was the same with and without the
flush (within run-to-run differences). If ground or walls ever look wrong after arriving and only fix themselves when
you walk away, switch it off.

---

<a id="psoprecompilefast"></a>

### Start-up shaders built faster in menus (`PsoPrecompileFast`)

[Evidence](research.md#psoprecompilefast).

**The problem.** After every start the game builds about 18,000 graphics pipelines (each a combination of shaders and
render states it will draw with: 15,551 from the game's own list, then 2,536 from a second list, most likely the one the
game records on each PC). Unreal
does this in the background a few per frame, at a pace set by a "batch mode": Fast (up to 50 per frame, 16 ms of
render-thread time) or Background (here 5 per frame, 1 ms). The game asks for Fast only while it loads a map the old
way and for Background after every map load; since the main menu, loading a save, doors and fast travel all use the
seamless kind of travel, the whole precompile runs in Background: from ~10 s to ~110-150 s after launch, through the
main menu, the first load and the first one to two minutes of play. While it runs, the game holds every door and
fast-travel loading screen up to 5 seconds longer (its `FadeInExtraDurationPSOCompilation`).

*Analogy:* a restaurant that preps the whole menu only in the quiet minutes between orders, even while the dining room
is still closed, so the first guests wait at the door until prep is finished.

**What we did.** The fix wraps Unreal's `SetBatchMode`. It remembers what the game asks for, and while the precompile
runs and the player is not playing (start-up videos, main menu, loading screens, menus: the game's own freeze state,
which every menu and loading screen sets) it gives Unreal Fast instead of Background. A timer on the game thread looks
four times a second and hands the game's own Background back the moment play starts or the precompile ends. Fast and
Precompile requests of the game pass unchanged, and pausing or resuming stays the game's. Menus opened while playing
(inventory, map, dialogue, pause) keep the game's pace (since 1.1.5; `PsoPrecompileFastInGameMenus=1` = Fast there
too): after a driver update the precompile runs for minutes into play, and the Fast pace made those menus lag.
Since the release after 1.1.0-beta the faster pace is bounded in menus: Unreal's Fast gives the render thread 16 ms per frame for handing out
pipelines, which made the main menu stutter (p99 26 ms frames, up to 168 ms), so in the main menu it gets 4 ms per frame
(`PsoPrecompileFastBudgetMs`) and starts with small batches (p99 6 ms; the build still ends ~40 s after launch instead
of ~120 s); loading screens keep Unreal's Fast. And when the graphics driver has no shader cache (a new install, a driver
update) it must compile every pipeline for real, so going faster only queues work in front of what the game needs right
now (measured: the first door 52 s instead of 6 s, freezes of 15-30 s). The fix watches Unreal's queue of fetched,
not yet handed-out pipelines (20-200 when the cache is warm, thousands when it is cold) and how busy the driver's
compile threads are (D3D12's background threads, which the AMD driver compiles on: idle when the cache is warm); at 1,000
queued (`PsoPrecompileColdQueue`), half a core of driver compiling for 2 s, or after 60 s at the faster pace in that
build, it keeps the game's own pace until the build ends (`PsoPrecompileColdQueue=0` turns all three checks off). The
driver's threads are looked up once per build; where there are none (likely NVIDIA and Intel) the search is tried three
times, 10 s apart, and the log says which it was.

**Only with the task-thread guard (since 1.4.0).** The faster pace hands the engine's task threads more pipelines at
once, and the stock engine's task threads can then all end up waiting for wake-up calls nobody sends (the game bug that
`TaskWaitDeadlockGuard` fixes, see its section). That guard can only be put in place when the fix loads as
`version.dll` or before WinMain as an OBSE64 plugin (since the next version; before, it stayed off there). After a report of a freeze at
the main menu during the start-up build on the OBSE64 route (issue #51, Linux/Proton; cause not confirmed), the faster
pace now runs only while the guard is installed and on (1). Without it (a late load as an OBSE64 plugin; `TaskWaitDeadlockGuard=0`
at start-up; a game build where the guard is not found) `SetBatchMode` is not wrapped at all and the log says why
(`[pso] PsoPrecompileFast not installed: ...`). While the game runs, `PsoPrecompileFast=0` hands the pace back to the
game's own at once (the wrapper passes its requests on unchanged). Switching `TaskWaitDeadlockGuard` to 0 while the game
runs does the same only when `PsoCompileThreadPool` is not running: with that pool on (the default) the guard refuses to
leave 1, logs it, and the faster pace stays; to turn the guard off, set `TaskWaitDeadlockGuard=0` before starting the
game (then the pool and the faster pace are not installed either). What a player without the guard gives up is
the time measured below: the build runs until ~110-150 s after launch, and doors and fast travel in that time are held
up to 5 s longer, as in the stock game.

**Why the game can't change.** Only when the pipelines are built: the same ones, by the same
code, sooner. Nothing else is touched. In play the pace is the game's own; with a cold driver cache (after a driver
update) the precompile takes much longer, and then only the parts behind menus and loading screens go faster. The fix
finds `SetBatchMode` by its code (its three cases checked to store the same batch size), the precompile flag through
Unreal's `IsPrecompiling`, and the freeze state through the loading-screen hook's search; it stays out with a log line
if any of them does not match. The self-test runs the moved entry instructions on the game's code and drives the
wrapper and the timer through every case with fakes (menu, play, loading screen, start-up, the game's own Fast and
Precompile, a request from another thread, the switch, the end of the precompile), and the guard rule for every key
and guard state, including either switch changed while the game runs.

**Measured (2026-10-16, 480p `small`, fresh launches, scenes right after arriving, ABBA on/off/off/on plus stock after
its own precompile):** the precompile finished at 22-25 s after launch instead of 110-148 s (8 s of it at the Fast
pace, during the main menu). The first doors after arriving: the world appeared 0.7 s (inn entry) and 1.6-1.7 s (inn
exit) after arrival, as in stock once its precompile is done, instead of 5.7-5.8 s and 6.6-6.7 s while stock's
precompile was still running. Frame rate in Cheydinhal right after arriving: 42.7-44.5 fps with the fix, 45.0 in stock
after its precompile; stock during its precompile was a little faster (46-47.5 fps; it has not finished building yet),
so the fix costs nothing lasting. Cost: for those ~8 seconds in the main menu, menu frames of up to ~30 ms (p99)
instead of ~4 ms. At 4K with the test PC's play settings (frame generation, 60 fps cap) it finished 27 s after launch (10 s
at the Fast pace), menu frames p99 31 ms meanwhile, and the first doors showed the world 0.7 s / 1.6 s after arrival.
With a cold driver cache (the AMD cache moved away, as after a driver update) the Fast pace ran in the main menu and
during the first load (3,400 pipelines in 27 s, against ~45 in the 15 s at the game's pace before the menu appeared),
the game's pace came back in play, and the precompile ended after ~6 minutes, about as long as a cold start took
without the fix. Start-up videos before the main menu count as play for the fix (no menu freeze yet), so
those seconds keep the game's pace.

**Our bug fixed in 1.2.4** (since 1.2.0-beta, both routes; found and fixed by Mishu117 in pull request #33): the check
for the driver's compile threads used a Windows thread snapshot, which maps memory once for every thread on the PC, and
the game's built-in web browser (CEF) hooks that mapping while it starts: a rare start-up crash. The threads are now
listed with one `NtQuerySystemInformation` call, which maps nothing. The OBSE64 route's look-up of the game's main
thread used the same kind of snapshot (since 1.0.0-beta) and was changed the same way.

### The first hit on each surface without a wait (`ImpactPreload`, game bug)

**The problem.** When a weapon hits a character, the game shows two effects a moment later: blood, and a "pawn impact"
effect chosen by the surface that was hit (metal, cloth, stone and so on). It finds each effect through a reference that is only
loaded when needed, and it loads it right there, with the game thread waiting. So the first hit on each surface in a
session (and again after the game unloaded the effect) froze the game while the effect and everything it uses came from
disk: 65 ms of an 84 ms frame near Mortal Camp in a ride with a fight on the road (ours; the worst frame of that ride).

**What we did.** The game keeps the list of these effects in its own settings: the blood effect, and a table with one row
per surface naming its impact effect. As soon as those settings exist (at the main menu), the fix asks the engine's
background loader for the table, lets the game set up its list of rows exactly as the first hit would, then asks for
every row's impact effect and the blood effect, and keeps each one loaded once it is in (the same way the game keeps its
table). Every row of the game's own table is covered, so no effect name is written into the fix.

**Why the game can't change.** The hit finds the same effect, already loaded, and shows it at the same moment; nothing
else is touched. The effects stay in memory for the session instead of being unloaded and loaded again later. If a load
does not finish within 60 s, the game loads that effect itself, as before. `ImpactPreload=0` stops asking for more
(live; installed at start-up; needs `NpcCreationPacing`).

<a id="startupbarfinish"></a>

### The black screen at start-up no longer fills an unseen loading bar (`StartupBarFinish`, game behaviour)

**The problem.** After you start the game the screen stays black for a while, and then everything stops before the
first logo: about 3 s in our 4K start-ups, also without OblivionPerfFix. About 1.5 s of that is the game's old engine
filling its own loading bar from 0 to 100 after its data has finished loading: it moves the bar one percent each time
the Windows clock (GetTickCount, 15.6 ms per tick) has moved on, calling its step function in a busy loop in between, and
at each percent it stops all of its loading threads (waiting until each one is idle), updates its menus, draws the
loading menu and starts the threads again. Nothing of that is shown at start-up, and the rest of the game waits for it.
Every loading screen in play ends with the same 1.5 s (the loading screen's picture stands still meanwhile).

**What we did.** The bar's finish loop asks a small step function to move the bar until it reaches 100. For the first
loading menu after the game starts, we set the bar's target to 99 before the loop's first step; the game's own step adds
the last percent and does what its last step always does (the bar at 100, the menu told 100, no pause and no drawing),
and the loop ends. The other steps are skipped. Once that first loading menu is gone, the key has nothing more to do, so
no loading screen in play is touched. Every other use of the bar (the bar moving while a load runs) is untouched.

**Why the game can't change.** The loop starts only after the load is done, so nothing that was loaded changes; the bar
ends in the state the loop always leaves it in. The only difference is the 99 pauses and redraws of a menu nobody sees.
In our 4K start-ups the stop before the first logo went from 2.8 s to 1.2 s (two launches each); the rest of it is other
start-up work. `StartupBarFinish=2`, the default since 1.6.0, does the same at the end of every loading screen (each one
about 1.5 s shorter): a change you can see, which also shortens the loading screen's idle time that
`DrawBehindLoadingScreen` and `StreamBehindLoadingScreen` use; `StartupBarFinish=1` keeps the game's loading screens. `StartupBarFinish=0` is the game's way (installed at
start-up). The log has one line
per finish loop: when, from which value, how many step calls and how long.

<a id="topicsort"></a>

### The start-up sorts its dialogue topics with a fast method (`TopicSort`, game behaviour)

**The problem.** While the game's old engine loads its plugins on the black screen before the first logo, it sorts its
list of dialogue topics by name (also without OblivionPerfFix). It uses a bubble sort that always makes as many passes as
there are topics, comparing every pair of neighbours in each pass, even when the list is already in order: with the few
thousand topics of the game's plugins that is millions of name comparisons, about 0.4 s in our start-ups (4,182 topics), while the rest of the
game waits for the old engine. The same sort also runs on your known topics whenever you learn a new one (a short list, 1-28
items, about 0.003-0.017 ms either way).

**What we did.** The sort function now jumps to our own sort of the same list: a merge sort, which needs a few tens of
thousands of comparisons for the same list. It reads the list the way the game does, compares two names with the game's
own comparison function (the C runtime's case-insensitive `_stricmp`, called through the game's own import), and writes the
topics back into the same list entries in the new order.

**Why the game can't change.** The bubble sort only ever swaps two neighbours when the right one comes strictly first, so
topics with names that compare equal never pass each other, and it ends with the list in order. There is exactly one
ordering that is sorted and keeps such topics in their previous order, and a stable merge sort with the same comparison
produces exactly that one. Our self-test runs the game's own sort function from the game's exe and ours on the same lists
(hundreds of random lists with ties, names differing only in case, missing names, and a topic-shaped list of 4,000 names)
and checks that every entry ends up the same; in our lab build a check mode ran both on the real topic list in the game and compared them.
The proof needs one comparison order, so the hook is only installed when both of the game's default-name pointers (for a topic
with no name) point at an empty string.
In our 4K start-ups the sort went from about 0.4 s to 1-2 ms and the stop before the first logo from 1.2-1.3 s to
0.9 s (with `StartupBarFinish=1`; two start-ups each). When you learn a topic the game sorts only your own short list of
known topics, which was already quick, and ours is no slower. `TopicSort=0` is the game's sort. The hook is written when the game
starts, so switching the key on needs a restart.

<a id="formcastcache"></a>

### The start-up fills each form's component table from a per-class copy (`FormCastCache`, game behaviour)

**The problem.** While the game's old engine loads its plugins on the black screen before the first logo, it fills a
small table for each form it reads (tens of thousands of forms; also without OblivionPerfFix): the form itself and 25
C++ type casts of it (`dynamic_cast`) to the component types a form may have (AI data, model, name, script and so on).
Each such cast searches the form's class description by type name, so the 25 casts cost microseconds per form, while
the rest of the game waits for the old engine.

**What we did.** The table function now jumps to ours. The first form of each class (recognised by its vtable, the
pointer every C++ object of that class starts with) still runs the game's own function, and we keep its 26 results as
distances from the form (or "none"). Every later form of that class gets the same 26 entries written from those
distances, without any casts.

**Why the game can't change.** A cast's result depends on the object only through its class, unless the class uses
virtual inheritance: Microsoft's cast function finds the whole object at a fixed distance written in the class
description, picks the target part from the class's list of base classes (read-only data in the exe) and adds that
part's fixed distance; only with virtual inheritance does it read a table out of the object itself. We keep a class
only when its description says there is no virtual inheritance and no such table (all others, and a form that is not
there, still run the game's casts), so the kept distances are exactly what the casts would give for every form of the
class. The fix checks the whole function when it installs (the table size, all 26 cases, one source type and the one
cast function), so its meaning is checked, not assumed. Our self-test runs the game's own function from the game's exe
and ours for every form class in the exe, at two object addresses, and compares every entry; in our lab build a compare
mode ran both on every form of a real start-up (123,320 tables of 52 form classes: no difference). Measured with
`FormCastCache` alone (two 4K start-ups each way), the saving shows in the last stop before the logos, the one that holds
the old engine's data load: its part that is not the topic walk of `OwnerScanHint` below went from about 0.37 s to
0.2 s (the stop itself from about 0.75 s to 0.56-0.67 s; the two earlier stops did not get shorter). With both keys
that stop went from about 0.75 s to 0.3 s. `FormCastCache=0` is the game's casts. The hook is written when the game
starts, so switching the key on needs a restart.

<a id="ownerscanhint"></a>

### The start-up finds a dialogue line's topic by checking the previous one first (`OwnerScanHint`, game behaviour)

**The problem.** The game's plugins repeat most of the old game's dialogue lines (topic infos): each line a later
plugin repeats is first taken out of the topic that holds it and then read again. To find that topic the old engine
walks its whole list of dialogue topics and every line in each, from the start, until it reaches the line (also without
OblivionPerfFix). With about 20,000 repeated lines and 4,000 topics that is hundreds of millions of steps, about 0.4 s
of the black screen before the first logo in our start-ups.

**What we did.** The lines of one topic come one after another in a plugin. For these calls (and only these: the call
in the line's reset is recognised by where it comes from) we first test the topic of the previous answer, with the
game's own test for one topic (its line lists in the same order; the first entry with the line's form id must be the
line itself). If that topic holds the line it is the answer; if not, the game's full walk runs and its answer becomes
the next first guess. This works only during the start-up load: after the first pause of more than 2 s between two
such calls (or once the key is changed while the game runs), every call runs the game's walk again.

**Why the game can't change.** The game's walk returns the first topic in its list that holds the line, so a first
guess gives the same answer whenever no earlier topic also holds it. The game keeps each line in one topic: a line is
taken out of its topic (found by this same walk) before it is added again, and it stores just one position in one
list. So the topic that holds the line is the only one that can pass the test, and our answer is the game's. Our
self-test runs the game's own walk from the game's exe and ours on hundreds of random topic lists and compares every
answer; in our lab build a compare mode ran the game's walk on every call of a real start-up and compared the guess with
it (20,252 calls: the first guess passed 17,009 times and always matched the walk). The walks' time at start-up went
from about 0.37 s to 0.11 s (the rest is the first line of each topic, where the guess fails and the full walk runs).
`OwnerScanHint=0` is the game's walk. The hook is written when the game starts, so switching the key on needs a
restart.

<a id="pluginprefetch"></a>

### The plugin files are read into the file cache early (`PluginPrefetch`, game behaviour)

**The problem.** On the black screen before the first logo the game's old engine reads its plugin files (Oblivion.esm,
277 MB, and the DLC and Altar plugins, about 340 MB in all) record by record. When Windows still has them in its file
cache from an earlier start, this is quick; when it does not (some time after the last start, or after other programs
used the memory), the reads come from the disk in small pieces, and in our start-ups that made the stop up to about 2 s
longer (3.4-4.1 s instead of 1.4 s for the same work).

**What we did.** Right after the game starts (about 5 s in, 7-9 s before the old engine needs them), a helper thread at the lowest
priority reads `Data\Plugins.txt` and each plugin file listed there once from start to end in large pieces, and then ends.
Windows keeps what was read in its file cache (memory it gives back whenever anything else needs it), so the old engine's
reads find the data there. The helper uses one 1 MB buffer, asks Windows for low disk priority, skips missing files and
anything that is not a disk file, and never blocks the game from opening them. The folder is the game's own (`Content\Dev\ObvData\Data` of the game's install,
from the path the game itself uses).

**Why the game can't change.** It only reads the files; the game reads the same bytes, from memory instead of the disk.
The read takes 0.05-0.2 s about 5 s after the start and did not slow the game's own start-up in our tests, which ran on an
NVMe disk only; on a hard disk the extra sequential read could compete with the game's own start-up reads, so if start-ups
get slower there, set the key to 0. When the files were already cached it changes nothing. Whether it gains anything is a hypothesis: three of our
start-ups without it had the stop 2-2.4 s longer (3.4-4.1 s instead of 1.3-1.4 s) and we think the files were not cached
then, but we did not record the cache state and could not force that case, and the start-ups with the key on followed
other start-ups, so their files were cached anyway. The log shows each large file's read speed (a few GB/s when it was already cached). `PluginPrefetch=0` is
off.

<a id="resetloadersnoflush"></a>

### Renaming an object no longer waits for every background load (`ResetLoadersNoFlush`, engine behaviour)

**The problem.** When the game renames an object (drawing a bow renames the arrow you nock), the engine's
`UObject::Rename` calls `ResetLoaders` for the object's package, and in Unreal Engine 5.3 that first waits until every
file the game is loading in the background has finished (`FlushAsyncLoading`), whatever it is: up to about 20 ms when a
load was in flight (a bow draw in one of our recorded plays). The wait only protects the package's old-style loader
(`FLinkerLoad`), which is then detached; this game loads its packages without one.

**What we did.** Epic changed this in Unreal Engine 5.4.0 (commit 0d790f0ba5): no loader attached, no wait and nothing to
detach. Our hook asks the game's own functions the same question the engine asks first (the object's package, and that
package's loader); with no loader it returns, with a loader (or no package) the engine's code runs unchanged.

**Why the game can't change.** For a package without a loader the engine's reset finds nothing to do; only the wait is
gone. The background loads finish when the loader finishes them, as they would have without the rename.
`ResetLoadersNoFlush=0` is the engine's way (live; installed at start-up). The log counts the
calls, how many found loads in flight, and any package that had a loader.

### No frame-rate-limit wait right before a closing menu shows the world (`MenuCloseCapSkip`, on in 2.0.2)

**The problem.** Every time you close a menu there is one short drop, about 45 ms between two pictures in our tests, on a fast
PC and also without the mod. Nothing is computed for 45 ms. A menu is drawn quickly, so its pictures reach the screen about
11 ms after the game starts making them; a picture of the world takes 30 to 47 ms. At the close the game changes from one to the
other in a single step, and the screen has nothing new to show in between. On top of that comes a plain wait: menu frames are so
short that the game sleeps about 10 ms in each of them to keep to the Frame Rate Limit, and it does so in the very last one too,
although the world is the next thing to draw.

*Analogy:* the cook is slower with the main course than with the soup, and before starting on it looks at the clock for a while,
because that is what was done after every spoonful of soup.

**What we did.** The game's old engine says "close" when the menu has faded out, whichever key or button you used. The mod counts
these messages (player menu, pause menu, containers and barter, books). When a new one is there at the end of a menu frame, the
Frame Rate Limit's wait is left out that one time, and once more if the menu is still there one frame later. The way to do it is
that of `CapSleepSkip` below: the engine asks once for the limit before it waits, and for that one question the answer is "none".
It does so at most twice in a quarter of a second, whatever happens. In our tests both waits were left out at every ordinary close:
the world was back about 10 ms earlier, with one more menu picture before it, and the longest gap between two pictures fell by
about 20 ms, from 45 to 25 ms for the map (12 closes each way) and from 42 to 23 ms for the inventory (10 each), measured outdoors at
4K with a 60 fps limit and AMD frame generation. The rest of the jump is still there. If a menu is closed again within about a
second of opening, its frames are often still too long to leave a wait; then there is nothing to leave out and nothing is gained.

**Why the game plays the same.** The game moves the world by the real time that has passed since the last frame began. A wait that
is left out is also left out of the real time: the step of the first world frame is the real time since the last frame began
(about 6 ms instead of 17), so the game's clock stays the real clock; every later step is as before, as in a game without a
limit. Because the world is back about 10 ms earlier, it can be that much further than without the fix, never beyond the
real time. The old engine inside the game reads the computer's clock itself and sees the same time. Nothing is drawn differently. If the menu closes into something
else (fast travel, a loaded game, a conversation, or you open it again at once), one or two pictures of the menu follow each other
a little faster and that is all. Without a Frame Rate Limit, or with one that is set only in the graphics driver or RTSS, the game
itself does not wait and the fix does nothing. Tested with the game's own limit and AMD frame generation, not with NVIDIA Reflex
or DLSS frame generation. `MenuCloseCapSkip=1` switches it on
(installed when the game starts, then live; needs `NpcCreationPacing`).

### The graphics card at speed when a menu closes (`MenuGpuWarm=3`, on in 2.0.2)

**The problem.** The inventory, magic, map and pause menus are drawn in front of a small scene of their own (a box far
outside the world that shows a copy of the last frame). That scene costs the graphics card much less than the world, so
while such a menu is open the card is only about half busy, and its driver lowers the card's clock: on the maintainers'
RX 9070 XT from about 3100 to 1500-1900 MHz within two seconds (a driver behaviour; the game does the same without the
mod). When the menu closes the world is drawn by that slow card: its first frame took 1.7-1.9 times its usual time, and the
driver needed 0.6-1.2 s to raise the clock again.

*Analogy:* the engine of a car waiting at the lights is turned off. This starts it when the lights change to amber, not at green.

**What we did.** When you press the menu's close key (Tab, Esc, the pad's B or Menu button, read from the engine's input
system), the fix switches on an Unreal Engine 5.3 setting that makes the engine rebuild its global distance field (a lighting
cache of the world's shapes) in full every frame instead of only the parts that are due. That is work the card really does, so
its clock comes up, but it draws nothing that is seen: inside the menu's box scene, which does not change, a full rebuild produces
the same field the partial update keeps. The setting goes back to its old value when the game's old engine is told the menu
has closed, 1-4 frames before the world is drawn again, so the world's first frame updates the field as it does without
the fix. All this lasts about 0.3 s, the menu's own closing fade; while the menu sits open nothing runs. If no close follows
the key (Esc inside a sub-page goes back one step), it ends after 1.5 s at the latest. It is not used when the card is already
busy in menus (the menu's GPU time at 80 % of the frame time or more: a slow card, or an uncapped frame rate), nor
without the engine's GPU frame time, which that check needs. A menu that closes back into a conversation gets nothing from then
on. A value you set yourself in the console is left alone.

**What it gives and costs.** It is meant to go with `MenuCloseCapSkip` above. The longest gap between two pictures at a close, median, outdoors
at 4K with FSR Performance, AMD frame generation and a 60 fps limit:

| menu | neither | `MenuCloseCapSkip=1` | with `MenuGpuWarm=3` too |
|---|---|---|---|
| map (12 closes each) | 45 ms | 25 ms | 20 ms |
| inventory (10 each) | 42 ms | 23 ms | 18 ms |

Alone it took about 7 ms off a map close, which then was still a noticeable drop. After the inventory the card is back at its
clock in about 0.2 s; after the pause menu and the map the driver has lowered the clock further and 0.3 s is not enough to
bring it all the way back, so some of the frames that follow still miss the limit (4-8 instead of 32 after the pause menu, about
22 instead of 45-52 after the map, measured without `MenuCloseCapSkip`). Pictures of the menu and of the world after the close differed no more than two
pictures taken the same way. The card works a little more during the 0.3 s; its power draw was not measured. Measured on one graphics card only (AMD);
another driver may lower its clock less, and then there is less to gain. `MenuGpuWarm=3` switches it on (installed when the
game starts, then live; needs `MenuOpenFlashFix`); `MenuGpuWarm=0` is the game's behaviour.

### No frame-rate-limit wait before a frame that is about to be long (`CapSleepSkip`, off by default)

**The problem.** With a frame-rate limit, the game waits before each frame until the limit's time is up. A frame that
follows a quick one therefore starts with a wait of up to 8-10 ms at 60 fps, and if that frame is long, the wait and the
long frame add up: in our measurements of real play the gap between two shown frames was always the wait before the frame,
plus the frame's own work, plus how late the render thread got to it. Two of the drops at one camp were exactly that: an
8.4 ms wait before a garbage-collection pass of 14.5 ms, and a 4.9 ms wait before a frame removing a cell from the world.

**What we did.** At the end of each frame, before the wait, the mod already knows two kinds of long frame that come next:
a garbage-collection pass whose timer is up (the engine's own tests, read as `GcPassAfterBusy` reads them, and none of the
signals for which that fix would put the pass off), and a cell whose removal from the world is under way (its next step
runs in the coming frame). Only then the engine's own wait is cut by up to 8 ms: the engine asks once for the limit before
it waits, and for that one question the mod answers with a limit that ends the wait sooner. Right after, the time the wait
did not take is added back to the frame's time step, so the game moves on by exactly the step it would have taken after
the full wait. At most one frame in four, never in menus or loading screens, never without a limit.

**Why the game plays the same.** The frame simulates the same step as without the fix; the next frame's step is its own
length, as always. The moment the frame starts and is shown moves: its input is read earlier and it reaches the screen
earlier, so nothing is added to the delay between your input and the screen. Two things are not exactly as before. Every
later frame also starts that much earlier, so the game's clock stays ahead of the real clock by the sum of the cuts (up to
8 ms each; over a stretch with a cut in every fourth frame the world runs that much faster than real time while it lasts).
And when the shortened frame then has to wait for the render thread and the frame after it does not wait, the head start
is spent in that wait and the next frame's step is longer by up to the cut. Both are far below what can be seen, but the
fix is "the same steps in almost all frames", not "identical". `CapSleepSkip=0` turns it off (live;
installed at start-up; needs `NpcCreationPacing` and `GcPassAfterBusy`).

<a id="gcpassafterbusy"></a>

### The timer's garbage collection waits for a calm frame (`GcPassAfterBusy`, engine behaviour)

**The problem.** About once a minute the engine collects garbage on a timer: one pass on the game thread of 7-17 ms in our
recorded plays, on whatever frame the timer runs out. When that frame is already busy (a cell being added to or removed
from the world, characters being set up, or simply a slow frame) the two add up to a sudden drop. In three of our
recorded plays the pass was in 9 of 77 counted sudden drops.

**What we did.** The engine already has a one-frame delay for this pass (`UEngine::DelayGarbageCollection`, checked just
before the timer pass runs). On a frame where the pass would run and the game is busy, we set that same flag, so the
engine's own code puts the pass off by one frame; the next frame asks again. The pass runs on the first calm frame, or
when the bound is over (`GcPassAfterBusy=1`: 500 ms; 100-1000 = the bound in ms). Busy means: a cell was added to the world (a step that took
at least 50 microseconds) or removed from it in this or the last frame, at least 1 ms of character set-up steps ran in
this frame, or the frame has already taken 13 ms when the pass would start (a 25 ms frame minus a typical 10 ms pass and
a little room).

**Why the game can't change.** The same pass runs; only its moment moves, by at most the bound, and a later pass also
collects what became garbage in the wait (stock collects it one pass later). The pass resets the timer when it runs, so the next pass follows the usual interval after this one: it moves by the
same few frames, and nothing piles up. The garbage of those frames stays in
memory that much longer (the pass grows by about 0.07 ms per ms of cell removal in the wait, ours: well under 1 ms).
Never delayed: collections something forced (the game, loading screens, the engine's own triggers such as many unloaded
cells), full purges, any frame with a menu, dialogue or loading screen up, and while Windows is short of memory (as `MemoryRelief` sees it; with
`MemoryRelief=0` there is no memory check). The purge that follows a pass runs in its time slices as before. `GcPassAfterBusy=0` is the engine's way (live; installed at
start-up). The log says for each delayed pass how many frames and milliseconds it waited and why it ran.

<a id="gcprepahead"></a>

### The cells you left are prepared for the garbage collection pass just before it (`GcPrepAhead`, engine behaviour)

**The problem.** A cell you leave behind is removed from the world but kept in memory, in a list, until the next
garbage collection pass, so that it can be taken back as it is if you turn round. The pass (about once a minute) first
prepares every cell on that list for collection: it tells the cell's streaming object that the cell is gone, cleans the
level up, marks every object of the cell as garbage and renames its packages. That costs about 0.05-0.1 ms a cell, all in
the pass's frame. After a long ride the list is long: at a camp after a ride in one of our plays, 57 cells waited and the
pass took 14.5 ms (a red second on the frame-rate overlay), about 5 ms of it this preparation.

**What we did.** In the last second before the pass is due (from the engine's own timer, or from the number of waiting
cells at which World Partition asks for a pass), in calm frames, we call the engine's own preparation
(`FLevelStreamingGCHelper::PrepareStreamedOutLevelForGC`) for the oldest waiting cells, at most two cells or 0.5 ms a
frame, and take each prepared cell off the list. Each preparation holds the engine's garbage-collection lock, taken without
waiting, as the pass holds it while it prepares: other threads that use the engine's objects under that lock (the game's
own Oblivion thread does) are kept out exactly as during the pass; if one of them holds it, we leave that frame. The
engine counts prepared cells itself, so the number of cells waiting for collection, which its triggers read, does not
change. The pass then prepares only the rest. The window for World Partition's count opens only when the pass is at most
two cells away and they are coming now; if prepared cells then wait more than 2 s for their pass, that window stays shut
until the pass after next (the log counts such late passes).

**Why the game can't change.** Nothing is freed earlier: the same pass collects the same objects, and its purge runs as
before. A cell prepared and waiting for the pass is a state the engine has a setting for:
`LevelStreaming.ShouldReuseUnloadedButStillAroundLevels` 0 (it then prepares every cell as soon as it leaves the
world, outside the world's update). The game itself runs with 1, so before this can be on by default the game is
tested with that setting at 0, the longest exposure to the state (every cell, up to a minute before its pass). The one difference you could meet: a cell we prepared and that is wanted
back before the pass is loaded again instead of being taken back as it was (as with that setting, and as after any
pass); the window of one second before the pass keeps that rare, and the log counts it. Only cells waiting at least 3 s
are prepared, the preparation runs where the pass would run it (after the world's update, no world in its update, the
same check as the engine's), and never in a menu, dialogue or loading screen, while files load in the background (the
pass's own rule), while a collection is still being purged, when memory is low, or in a frame that is busy (a cell added
or removed, characters being set up) or already 12 ms long. Needs `NpcCreationPacing` (the frame's time); the
"cell added or removed" signals come from `StreamRegisterGranularity` and `StreamOutEndPlaySlice` (on by default).
`GcPrepAhead=0` is the engine's way (live; installed at start-up). The log says for each pass how many cells were
prepared early, in how many frames and milliseconds, how many were left for the pass, how long the prepared cells
waited, and how many prepared cells were wanted back.

<a id="gcmarkpriority"></a>

### Garbage collection's helpers get a core when the pass waits for them (`GcMarkPriority`, engine behaviour)

**The problem.** The first part of a garbage-collection pass (finding every object that is still in use) is split across
the engine's worker threads, and the game thread stops until all of it is done. The game thread takes over any part no
worker has started yet, but a part a worker has started stays with that worker. Some of the engine's workers run below
normal priority, so when other programs keep the processor busy, Windows can take the core away from such a worker in
the middle of its part, and the game thread, out of work of its own, waits for it. In one of our runs with other
programs busy, a pass took 16.5 ms where our model of passes of that size predicts about 7 ms, with the game thread
waiting for a worker at the end (the cause is inferred; the gain in the game is not measured yet).

**What we did.** The engine starts these parts through one function address, handed to every thread that works on the
pass. We point it at a small function of ours that calls the engine's own: if the thread running a part is below normal
priority, it runs that part at normal priority (`GcMarkPriority=1`; `2` = above normal) and goes back to its own
priority when the part is done. Threads at or above that level are not touched. In the engine's Windows setup the game,
render and RHI threads run at normal priority, so at 1 a raised worker is level with the threads that make the frame; it
does not outrank them. At 2 the game thread is raised to above normal for its part too and the raised workers outrank
the render and RHI threads: 2 is not recommended. A raised worker that has finished its part keeps spinning at that
priority until the last part of the pass is done. Only the two places that hand out this address are
changed, once at start-up.

**Why the game can't change.** The same parts, the same work and the same objects found; the engine already lets any of
its workers or the game thread do any part, in any order, and the result does not depend on who does it. Only which
thread Windows runs first, for the length of one part, changes. `GcMarkPriority=0` is the engine's way (live; installed
at start-up). The log counts the parts and how many were raised.

## Menus

<a id="displaymodecache"></a>

### Display modes kept for the Graphics page (`DisplayModeCache`)

[Evidence](research.md#displaymodecache).

**The problem.** Opening the menu on the Graphics settings page froze the game for about three quarters of a second at 4K. The menu reopens on the page you used last, so if you adjust graphics, that was every press of Esc. A good part of it: to fill its "Select Monitor" and "Display Resolution" lists, the page has the engine rebuild its picture of your monitors four times, and each rebuild asks Windows for every display mode of every monitor, twice. A 4K monitor reports hundreds of modes (683 on our test PC: every resolution at every refresh rate and colour depth), and Windows answers each one separately, about a tenth of a millisecond each. That's 20-30 ms per list, eight lists per page, more with several monitors.

*Analogy:* reading the whole phone book aloud eight times to find out which towns are in it.

**What we did.** The first time the game reads a monitor's mode list, the DLL keeps a copy. Every later read still starts with Windows: the DLL asks for the monitor's current mode and for a handful of entries spread across the list (the first, a quarter of the way, half way, three quarters, the last, and "is there one more?"), compares them byte for byte with the copy, and only then hands the game the rest from the copy. If anything differs (a new monitor, another resolution, a driver setting that adds modes), the list is read from Windows again, as before. Only the game's monitor-list function gets copies; every other caller asks Windows as before.

**Why the game can't change.** The game receives exactly the bytes Windows gave it: Windows writes the same 188 bytes for a mode whatever was in the buffer before (the DLL checks this the first time and stays off if not). The monitor list, the resolution list and every other value the engine keeps about your displays were read from memory with the fix off and on: identical.

**Effect.** At 4K with frame generation, the open on the Graphics page went from 720-724 ms to 530-554 ms with this fix alone (with `MenuScreenshotFilter` too: below). Each check costs 0.7 ms. The game also rebuilds these lists about 30 times while it starts, which gets quicker too.

---

<a id="monitornativefromwindows"></a>

### Display resolutions for wide monitors (`MonitorNativeFromWindows`, `FullscreenAllResolutions`, game bug)

[Evidence](research.md#monitornativefromwindows).

**The problem.** The game takes a monitor's native resolution from the first timing in its EDID (the description the
monitor sends). That field cannot hold a width above 4095, so wide monitors put a smaller resolution there: on an
Alienware AW3926QW (5120x2160) it says 3440x1440. The game then shows 3440x1440 as the borderless resolution and, in
fullscreen, lists only resolutions with exactly that aspect ratio and no wider: 3440x1440 alone.

**What we did.** `MonitorNativeFromWindows`: right after the engine reads the monitors, each monitor's native resolution
is replaced by the one Windows calls the monitor's preferred mode, when that is one of the monitor's own modes.
`FullscreenAllResolutions`: the fullscreen list keeps every mode Windows offers for the monitor (720 lines and up),
instead of only the native aspect ratio.

**What changes.** The resolutions the Graphics page offers. In borderless the game draws at the desktop's size either
way (the contributor checked it on their monitor: pull request #35). Other aspect ratios in fullscreen are stretched or
letterboxed by the display or the graphics driver. `MonitorNativeFromWindows` is on by default;
`FullscreenAllResolutions` is off by default since the first fixes the reported bug and the second only adds choices.
Both take a restart.
**Its cost, and the answer kept (`MonitorNativeCache`).** Asking Windows for a monitor's preferred mode takes about
6.5 ms on our test PC, and the game re-reads its monitors about 12 times while it starts, four times the first time the
Graphics page is built, and after display changes (for example the safe-zone setting), so this fix added that much per
monitor each time (our cost, since 1.2.4). With `MonitorNativeCache=1` the answer is kept per display target, together
with everything we can read that it depends on: the display path as Windows reports it (the adapter's id, which a
driver restart changes, the connector, the current resolution and refresh rate), the monitor's name record (its device
path and EDID ids), the resolution list the game just built for it, and every monitor's registry data, including the
EDID and any EDID override. Reading those takes about 0.15 ms. When any of them differs, or one cannot be read whole,
Windows is asked again, as before. Measured on our test PC: a monitor re-read went from 12.1 to 5.7 ms (start-up about
145 to 69 ms), and the two frames of a safe-zone change from 52-56 to 21-28 ms. A test mode of the lab build asks
Windows every time and compares: no difference in our runs.

<a id="menufilecache"></a>

### Menu layout files read once (`MenuFileCache`, identical)

**The problem.** The menus that come from the original game (conversations, the pause menu, the journal's pages,
containers, trading, messages, the loading screen's texts) are built at each open from layout files, XML files in the
game's folder. Each time a menu opened, the old engine looked for its file on disk again (twice), opened and read it,
read every file it includes again as well (the pause menu includes one button file five times; the journal reads the
layouts of four pages in one frame), and stripped comments and spaces from it before building the menu. The game waits
for that thread while a conversation opens: in our measurements this reading and cleaning was about a third of the time
the old engine spends on the menu file at a conversation, and about 40 % across all menus. **What we did.** Once two reads
of a layout file give the same text, the DLL keeps the cleaned-up text the old engine made from it (a few hundred KB for
all menus; a read that was cut short is not kept). At later opens the old engine gets a new copy of exactly those bytes, made with
the game's own memory allocator, and frees it as it frees its own; it then builds the menu from them as before. A file
that could not be read is asked for again each time; nothing else is kept (at most 8 MB). **Why the game can't change.**
What the old engine builds a menu from depends only on the bytes of the file (we checked its code: the cleaning is a pass
over those bytes alone), so it gets the same text, builds the same menu and frees the same blocks. Nothing about the menu
itself is kept: it opens fresh every time, on its first page, as before. Only if a menu file is changed on disk while the
game runs, the change is seen after a restart. On by default (`MenuFileCache=0` switches it off; start-up, then live).

<a id="menufileprefetch"></a>
### Menu layout files read once at start-up (`MenuFilePrefetch`, game behaviour, identical)

**The problem.** The first time a menu from the original game opens in a session (in our logs most often the first
conversation), the old engine reads its layout files from disk while the frame waits for it (`MenuFileCache` keeps a
file only once two reads of it agreed, so the first open always reads). Usually that takes well under a millisecond per
file. But right after Windows has updated its virus definitions (a few times a day) the virus scanner checks every file
again the next time it is opened, and after a restart the files are no longer in Windows' file cache: then each first
read took 3.4-5.0 ms in our start-ups (0.3-0.6 ms otherwise). A conversation reads two files at its first open; in one
play session that started a minute after such an update, the first conversation's frame was 34 ms, about 17 ms longer
than the next one, and the time went to the thread that reads those files.

**What we did.** Right after the game starts, a helper thread at the lowest priority reads every file in the game's
`Data\Menus` folder (about 80 files, 1.1 MB) once from start to end and then ends. Windows keeps what was read in its file
cache, and the scanner remembers that the unchanged files were checked, so the old engine's first reads should find them
ready. The helper uses one 256 KB buffer, asks Windows for low disk priority, skips files deployed as symbolic links and
never blocks the game from opening a file. The folder is the game's own (`Content\Dev\ObvData\Data\Menus` of the game's
install, from the path the game itself uses); a menu mod's extra files there are read too, unless deployed as symbolic
links (at most 4096 files, 64 MB).

**Why the game can't change.** It only reads the files; the game reads and builds every menu itself from the same bytes,
from memory instead of the disk. In our runs the read took 6-8 ms when the files were already cached (109 ms once, when
one file had never been read), about 9 s after the start, before the game's own first menu reads; start-ups were not
slower. All our test runs had the files already cached, so the gain in a slow start-up is not yet measured: it should
help, not proven. It covers a virus-definition update before the game starts, not one during a session. Tested on an NVMe
disk only; on a hard disk the extra sequential read could compete with the game's own start-up reads, so if start-ups get
slower, set `MenuFilePrefetch=0`. When the files are already cached it changes nothing, which is the usual case.
`MenuFilePrefetch=0` is off (start-up only).

<a id="hdrmenurows"></a>

### HDR section in the game's Graphics menu (`HdrMenuRows`, off)

[Evidence](research.md#hdrmenurows).

**The problem.** The PC version has HDR, but no menu option for it. It can only be switched in the settings file, along
with its peak brightness in nits. There was also a launch bug: with HDR on at, say, 1300 nits, the game's tone mapping
still used a 1000-nit maximum after every start, until the nits value was changed.

**What we did.** The game's menu is data: each page lists sections ("General", "Quality", ...), and each section is a
table of rows. Once those tables have loaded, the fix adds a section **HDR** between General and Quality. It builds the
section's table with the engine's own object creation, and fills it with copies of the game's own rows:
- **HDR** (On/Off; default Off, so the player switches it on);
- **Peak Brightness**, 400 to 4000 nits (default 1000): the brightest highlight; match it to your display's peak;
- **Paper White**, 80 to 400 nits (default 200): how bright menus, subtitles and the HUD are;
- **Black Floor**, -8 to -1 in whole steps (log10 nits: -4 = 0.0001 nits; default -4): -4 recommended for OLED, -2 for
  LED/LCD. Lower values darken the shadows: below -4 the start of the engine's HDR tone curve stays where it is, but
  its darkest output keeps falling with the setting, and the curve's lower part bends down from mid-grey to it, so
  the shadows get darker over a wide band while mid-grey and everything brighter stay as they were (the curve
  set-up of Epic's Unreal Engine 5.3; computed at Mid-Tone 15 and peak 1000: four stops below mid-grey, -6 gives about
  half and -8 under a third of -4's brightness). From about -6 the deepest shadows turn fully black;
- **Mid-Tone**, 5 to 50 nits (default 15, the game's): the scene's mid-tones, so the overall brightness of the picture.

Each row has a short description, shows its current value (your saved one where there is one), and works, applies and
saves like the game's own rows. At start-up the fix also sets the game's HDR switches to the values the rows show, so
the saved nits are what the tone mapping uses, and paper white to 200 when none is saved (the engine's is 300).

The rows also lock the way the game's own rows do. The game greys a row out by its kind: Display Resolution in
borderless mode, for example. It has two kinds for HDR, "HDR options" (usable only with HDR on) and "SDR options"
(usable only with it off), that no PC row used. The four sliders are made HDR options, and General's Brightness
Intensity an SDR option, since it does nothing with HDR on (the contributor's check). The game then greys the sliders out while HDR is
off and Brightness while it is on, and switches them as soon as HDR changes.

The game keeps only the saved options of rows that exist when it loads its settings save, and these rows are made a
moment later. So the fix reads the save when the game starts. When it holds HDR options, the fix puts them back and
lets the game write its settings save once with its own writer.

**What changes.** A fourth section on the Graphics page, and Brightness Intensity greyed out while HDR is on. With HDR
on, the tone mapping uses your saved peak brightness from the start, instead of 1000 nits until you change it, and
paper white is 200 unless you saved another value.
Nothing else changes until you use the rows. Off by default (`HdrMenuRows=1`); takes a restart.
---

<a id="hudaspectrow"></a>

### HUD Aspect Ratio in the Graphics menu (`HudAspectRow`, off)

[Evidence](research.md#hudaspectrow).

**The problem.** On an ultrawide or super-ultrawide screen the HUD spreads to the far edges: the compass in the middle,
the health and magicka icons in the bottom corner, far from where you look. The game has no option to keep it closer.

**What we did.** With `HudAspectRow=1`, a "HUD Aspect Ratio" row appears in the Graphics page's General section, after
Frame Rate Limit and before Show FPS: Wide, 4:3, 16:9, 21:9 or 32:9. Wide (the default) is the game's own HUD. The other
choices keep the HUD inside a centred area of that shape: on an ultrawide screen, 16:9 places the HUD as on a 16:9
monitor in the middle of the screen. Only the HUD moves; full-screen effects such as the low-health vignette, menus, the
map, loading screens and fades stay full width. A
shape wider than your screen is the same as Wide (32:9 on a 21:9 screen, for example). Your choice is saved with the
other settings.

**What changes.** Nothing until you pick something other than Wide; then the HUD's position. Off by default
(`HudAspectRow=1`); installed when the game starts.

---

<a id="dlssrayreconstruction"></a>

### DLSS Ray Reconstruction in the Graphics menu (`DlssRayReconstruction`, trade-off, off)

[Evidence](research.md#dlssrayreconstruction).

**The problem.** The game's DLSS plugin includes NVIDIA's Ray Reconstruction, an AI denoiser for ray-traced lighting and
reflections, but the game never offers it in its menu. The only way to turn it on was a console variable.

**What we did.** With `DlssRayReconstruction=1`, a "DLSS - Ray Reconstruction" row (Off / On) appears in the Graphics
page's Advanced section, right below DLSS - Frame Generation. It is a copy of the Frame Generation row with its own name,
description and switch, and it behaves like the other DLSS rows: greyed out when DLSS is not the upscaler (the game's own
lock, which looks each row up in a fixed list of its settings; for this one row the DLL answers "DLSS"). Your choice is
saved with the game's other settings and applied at every launch. The row only appears when NVIDIA's Ray Reconstruction
file is present: `nvngx_dlssd.dll` in the game's DLSS folder. The game does not include it, and neither does this DLL
(it is NVIDIA's file); a model the NVIDIA driver downloads does not count, as Ray Reconstruction was only tested with the
file.

**What changes.** Nothing until you pick On. Then the picture changes (ray-traced lighting and reflections are denoised
by DLSS instead of the engine) and it costs GPU time. It only acts on hardware ray tracing: with Lumen Hardware RT off it
has nothing to work on. Its GPU cost: the contributor's measurements, pull request #36 (we have no NVIDIA card to
measure it). The engine's own reflection and shadow denoisers stay as they are (in the contributor's tests switching
them off as well made no difference). A **trade-off**: off by default
(`DlssRayReconstruction=1`); installed when the game starts.

---

<a id="menuscreenshotfilter"></a>

### The menu's screenshot filtered in one go (`MenuScreenshotFilter`)

[Evidence](research.md#menuscreenshotfilter).

**The problem.** Every time the menu opens (any page), the game takes a picture of the screen, probably for the save-game picture, and runs it through Unreal's image "resize" function with the target as large as the picture. At the same size that function is a small blur: every pixel becomes the average of itself and its right, lower and lower-right neighbours. Unreal computes it one pixel at a time in high-precision floating point: 139 ms for a 4K picture, on the game's main thread, while the game stands still.

*Analogy:* repainting a wall with a fine brush one tile at a time, instead of with a roller.

**What we did.** The DLL computes the same average with whole numbers, 4 pixels per instruction: 3 ms for a 4K picture. Every other use of the function (a real change of size, or the "linear colour" variant) is left to the game.

**Why the image can't change.** Averaging 1, 2 or 4 colour values of 0-255 and dropping the fraction gives exactly the same number whichever way it's computed, and the DLL's version was checked against the game's own function on 120 test images of 20 sizes (and a 4K one): identical bytes.

**Effect** (4K, FSR Performance, frame generation, opening the menu on the Graphics page; same game session, switched on and off):

| Fixes | Frame as the menu opens |
|---|---|
| neither (as the game ships) | 720-724 ms |
| `DisplayModeCache` only | 530-554 ms |
| `MenuScreenshotFilter` only | 550-573 ms |
| both | 390-426 ms |

What is left is the game's own work: it rebuilds the cloth of your character for the menu view, waits for the graphics card to hand over the screenshot, and builds the menu's widgets.

---

<a id="screenshotreadbackconvert"></a>

### Screenshot colours converted four pixels at a time (`ScreenshotReadbackConvert`)

[Evidence](research.md#screenshotreadbackconvert).

**The problem.** Every time the player menu opens (inventory, map, magic, ...) the game takes a picture of the screen.
The picture is read back from the graphics card and turned into ordinary 8-bit colours by Unreal, one pixel at a time:
the game's screen stores each colour with 10 bits, and for every pixel Unreal scales the three 10-bit values down to 8
bits and looks up the alpha, writing the four bytes one by one and then reading them back as one number, which the
processor handles badly (it has to wait for the four small writes before it can read the whole). At 4K that is 8.3
million pixels and ~45 ms, while the game waits for the picture: about a quarter of the ~0.18 s freeze when the
inventory opens (`MenuScreenshotFilter` already sped up what the game does with the picture afterwards).

*Analogy:* copying a phone book by writing each digit on its own sticky note and then reading the four notes back as
one number before moving on.

**What we did.** The same arithmetic (multiply by 255, add 512, fold and shift, exactly as Unreal does it) on four
pixels at once with the processor's vector instructions, writing each pixel's four bytes in one go. Only this screen
format is taken over; any other format, and anything unusual (empty or overlapping pictures, sizes beyond what the game's
own loop can index), is left to the game's code.

**Why the game can't change.** Nothing the game can see: every byte of the picture is the same.
Each output byte depends on one 10-bit (or 2-bit) value of the input pixel, and the self-test runs the game's own
conversion and the fix on every possible value of every field (with random other fields), on random pictures of many
sizes and row layouts, and at 4K: identical. In the game, the check mode (`2`) also runs the game's conversion on every
real screenshot and compares: no difference in any. When the game starts, the fix finds the one call by its code shape
and checks, through the function's own tables, that the case for this format is exactly the loop described above;
otherwise it stays off with a log line. `ScreenshotReadbackConvert=1` turns it on (installed when the game starts; then
it can be switched while the game runs); `2` = on and checks itself (slower).

**Measured (2026-10-15, 4K, the test PC's own play settings, inventory opened at the Cheydinhal canal, one held game, switched live
on/off/off/on, four opens each, plus one more off block):** the frame that opens the inventory 130-148 ms (median 134.5)
instead of 166-195 ms (median 170): -35 ms; the time the screen stood still 78-99 ms (median 80.5) instead of 114-145 ms
(median 115). The conversion itself 40 ms -> 9-10 ms in the game (5 ms offline; the rest is fresh memory being touched for
the first time). Containers open without a screenshot, so they are not affected; nothing changes while a menu is open or
when it closes. Pictures of the inventory and of the world after closing look the same with and without.

<a id="screenshotparallel"></a>

### Screenshots copied on helper threads (`ScreenshotParallel`)

[Evidence](research.md#screenshotparallel).

**The problem.** After `MenuScreenshotFilter` and `ScreenshotReadbackConvert`, most of what is left of the inventory picture's cost is plain copying: at 4K the
picture is 33 MB, and on its way from the graphics card to the menu it is copied about six times (out of the card's
readback buffer, into colours, into a copy the game keeps, through the resize filter, into a texture, and once more when
the texture is set up). Unreal's memory manager gets blocks that big fresh from Windows every time, and Windows hands
out fresh memory one 4 KB page at a time, on first touch: each copy stops ~8,000 times to have a page mapped in. One
thread does all of it while the game waits: 6-9 ms per copy. The resize step also fills its 33 MB output with zeros
first, only to overwrite every pixel right after.

*Analogy:* moving into a new house where every drawer has to be unlocked by the caretaker before you can put anything in
it; one person unpacking waits for the caretaker at every drawer, four people unpacking keep him busy.

**What we did.** A few helper threads (a quarter of the processor's threads, at most four) share these copies: the
thread that needs the copy cuts it into pieces, works on them together with the helpers and only carries on when all
pieces are done, so nothing finishes later than before. The same goes for `MenuScreenshotFilter`'s filter and `ScreenshotReadbackConvert`'s colour
conversion (bands of rows). Only copies of at least 4 MB use the helpers; everything smaller goes straight on as before.
The zero fill before the resize is skipped: Unreal's resize writes every pixel of its output, whatever the sizes, so the
zeros are never seen (it is kept in the two odd cases where that would not hold).

**Why the game can't change.** Nothing the game can see: a copy cut into pieces is the same copy,
and each row of the filtered or converted picture is computed from the same input rows as before. The self-test runs the
patched code paths (including the two small machine-code pieces that replace the readback's row loop and the zero fill)
against the plain versions: the same bytes, nothing written beyond the end. When the game starts, the fix finds each of
its places by its code shape and checks that each call really goes to Windows' memcpy / memset; if anything is not as
expected it stays off with a log line. `ScreenshotParallel=1` turns it on (installed when the game starts; then it can
be switched while the game runs).

**Measured (2026-10-15, 4K, the test PC's own play settings, inventory opened at the Cheydinhal canal, one held game with `ScreenshotReadbackConvert` on,
switched live on/off/off/on, four opens each):** the frame that opens the inventory ~121 ms instead of ~140 ms (median,
-19 ms); the time the screen stood still ~70 ms instead of ~88 ms. Each 33 MB copy now ~3 ms (was 6-9). With `ScreenshotReadbackConvert`:
170 ms -> ~121 ms, screen still ~115 ms -> ~70 ms. Pictures of the inventory and of the world after closing look the
same with and without. Closing the menu is not affected (that hitch is the world's first frame being drawn again).

<a id="slotclickpayloadcopy"></a>

### Fewer copies of the save when you click a save (`SlotClickPayloadCopy`)

**The problem.** The game's own cost (it happens without OblivionPerfFix too): when you click a save on the Load page
(and probably an old save on the Save page), the frame before the "Are you sure?" box appears is longer, and the bigger the save
the longer the frame. The click handler gets the save's bytes (4-6 MB for a played character) as a list and hands that
list down a chain of steps, each of which takes its own full copy: eight copies in one frame. Three of these steps copy
from a list that is thrown away right after the copy; the other five copies only feed a step that does nothing with
them. Each copy goes into memory that Windows hands out fresh, one 4 KB page at a time on first touch, on the game's
thread: on our test PC 6-8 ms per click with a 4 MB save and 8.5-13 ms with a 5.7 MB save.

**What we did.** The three steps whose source list is only thrown away afterwards now take over that list instead of
copying it (what C++ calls a move: the step gets the same bytes in the same memory, the old list is left empty, so
throwing it away later frees nothing). The step that starts the do-nothing chain gets an empty list, so the four copies
after it copy nothing. What is left is the save system's own copy of the save into the first list.

**Why the game can't change.** The step that keeps the bytes (the "Are you sure?" command) gets exactly the bytes it
got before, in a list of the same size. The lists that are now empty were never read: the fix checks, by the shape of
the game's code, that each of them is only destroyed after the copy, and that the do-nothing step consists of copies and
frees only. If any part of the code is not exactly as expected, the fix stays off with a log line. The self-test checks
every place on the game's file and runs the hooks on a model of the chain: with the fix the kept list has the same bytes
and size, no byte is copied, and nothing is freed twice. It is on by default; `SlotClickPayloadCopy=0` turns it off (installed when the game
starts; then it can be switched while the game runs).

**Measured (2026-11-26, our test PC, 480p test window, one held game, the key switched off / on / on / off, two clicks per
save and setting, each answered "No"):** the click handler's own work besides reading the save fell from 9-13 ms to
1-1.8 ms with 4.0-5.7 MB saves (1.8-2.6 ms to 0.3 ms with a 1.1 MB save), so the click frame's work fell from 24-34 ms
to 13-22 ms. What is left is the game reading the save file itself.

<a id="menuopenflashfix"></a>

### No bright flash when the menu opens (`MenuOpenFlashFix`)

[Evidence](research.md#menuopenflashfix).

**The problem.** A game bug (GitHub issue #5): when you opened the pause menu, the inventory or the map after a while without one, one frame could show a bright, washed-out landscape behind the menu. The menu's background is not a flat picture: the game switches the camera to a small room placed far outside the map, which shows a blurred screenshot of your view, with the menu on top. On the frame the menu opens, that room has just appeared, and if its far-away place happened to be in your view, the engine's "what can be seen" check (occlusion culling) judged it from your old camera, where it is hidden behind the landscape. On the next frame, inside the room, the check left out its walls and the screenshot, and you saw the world around that far-away place. The check trusts recent results for about eight seconds, so it happened at the first menu after some play, not at a quick second one.

*Analogy:* a stage set built behind the curtain; on opening night the stagehands' list still says the set is hidden behind the theatre, so the curtain rises on the empty street behind it.

**What we did.** The frame on which the menu opens is drawn without the "what can be seen" check, and the check is switched back on right after that frame has been handed to the graphics side. So on the next frame the room is known to be there, and the menu opens straight onto its normal blurred background.

**Why the game can't change.** Without the check a frame draws more, never less: whatever the check would have left out lies behind something solid and is covered anyway, so the opening frame looks the same; effects such as outlines are never subject to the check. The check is the engine's own setting, switched with its own priority, and nothing is switched unless every part was found and checked. It costs one longer frame at menu open. `MenuOpenFlashFix=0` keeps the game's way. With OBSE64 the fix is not available (the log says so).

**Measured.** Hidden game, frame rate capped low so that every frame is captured, camera facing the room's direction: without the fix the wrong frame came in 6 of 6 opens (854x480 and 4K, FSR and frame generation), with it in 0 of 7.

### Map markers built once (`MapPopupSpread`, equivalent)

**The problem.** Opening the map, the game builds all its markers (a few hundred small widgets, about 0.3 ms each)
three to five times in the same frame, each time removing the ones it built the time before, before anything has drawn
or looked at them; in the next frames it rebuilds them again from an equal list.

**What we did.** While the game's pass that makes these lists runs, a new list is kept aside instead of being built. If
the game's "remove all markers" comes next, the kept list is thrown away: nothing was built, nothing has to be removed.
Anything that could look at the markers first (every function of the map, its marker filter and its markers, the mouse
hover, the zoom, your position and marker, any other event of the map) builds the kept list first, in the game's order,
and the end of that pass always builds the last one, long before anything is drawn. And when the game rebuilds the
markers from a list equal to what they show, the markers stay and take the new list's data. Each time you open the map
it starts fresh.

**Why it is equivalent.** The markers you see come from the same final list as in the game; markers that were removed
unseen never existed for anything to see. Ours, a lab menu test (the map opened by a lab script at Cheydinhal's chapel square, not in the public benchmark),
small window, this release's DLL: later map opens 338 -> 207 ms for the
open frame and 179 -> 61 ms for the next; a session's first map open 413 -> 297 ms. `MapPopupSpread=0` turns it off
(live).

**What it changes in the game, and other map mods.** At start-up it puts a small step in front of the map's functions
that can touch the markers (the map widget's, the marker filter's and the markers' own functions that read or change
them, the zoom, the hover or the map's size: 46 of the 83 in this game build), detours the game's "build", "size" and
"remove all" marker functions, patches the first bytes of six more marker readers and two calls, and watches the map
widget's events. Each step first finishes what the fix is holding back (it builds a kept list, runs a held "remove all",
and stops the next list from reusing the markers); it never changes what the function itself does. The local map's
texture and material loads and unloads (`Load*` / `Unload*`), the getters of zoom, sizes, DPI and textures, and the pure
coordinate helpers are left exactly as the game has them: each was read in the game's code, and none of them reads a
field the marker work writes or writes a field it reads. In the game, the map functions ran in the same order with and
without this narrowing when the world map was opened outdoors, and in the same order and with identical pictures when
the local map was opened in an interior (ours, lab tests, small window). If a game update changes the map
widget's list of functions, every one of them gets the step again (the safe way it worked in 1.3.0). UE4SS `RegisterHook`
hooks on these functions still run (tested with our own test mod hooking 17 of them); a mod that checks or patches the
same functions' first bytes may not work beside it. `MapPopupSpread=0` plus a restart installs nothing of it.

**The local map's first list (after 2.0.1; our bug).** Right after the local map gets its markers, the map's script
moves the map so that you are in the middle, but only if it already knows your marker. It looks that up in its own data,
which no step of ours can see. In the first map opening after loading a save inside a building, the list with your marker
was still kept aside at that moment, so the map stayed where it was and showed empty parchment, until you pressed "Center
On Player" or opened it again. While a local map does not know your marker yet, its list is now built at once, as in the
game. After that the script's look-up finds it, and asking for your position already builds a kept list first.

**Once per open (`MapPopupSpread` + 16, on by default: 21).** Two frames after the map opens,
the game rebuilds every marker once more, usually from a list equal to the one it just built. The markers were not kept because, right after opening, the map
checks which marker is under the mouse pointer and reads your position, and the pointer event that follows names no
marker; the fix counted each of these as a possible change, and a change on the page's small local map counted for the
world map too. With 16, the pointer check and the two position readers (each read in the game's code: they write no
marker data), and a pointer event that names no marker (its Blueprint code stops at once when there is no marker), no
longer count, and a change on one map widget counts only for that widget; marker, filter and every other map function
still do; so does every call on a map whose own list the fix still holds (that list is built first). If a game update
changes the pointer events' Blueprint, they count as changes again (checked at start-up, with a log line). When the
list is equal, the rebuild can then keep the markers with the new list's data, as the reuse above. Ours, a lab menu test
(the map opened by a lab script in Cheydinhal and on a real save, small window): that frame 174-198 ms -> 23-39 ms in
every one of 10 opens; the opening frame itself is unchanged (about 190-200 ms); every marker's look, place and text, and
each filter button's effect, were the same as without it.

**Pointer events after the open (`MapPopupSpreadMouseQuiet`, needs `MapPopupSpread` + 16; on in 2.0.2).** While the map is open, Unreal sends the widget under the mouse pointer a pointer event every frame, also when
the mouse is not touched (about 40 a second in our tests, starting 0.2-0.6 s after each open). With 16 alone each of
them counted as a possible change, so when the first one came before the map's last marker rebuild of an opening (at
random, up to about 5 of every 16 openings, varying by session, in our tests), that rebuild could not keep the markers and made all of them anew
(a frame of about 170-220 ms instead of about 35). Read in the game's code and in Unreal 5.3: most of these events have
no code at all (Unreal returns at once for an event with no Blueprint code and no C++ function); one passes the pointer
to the map's own mouse-move function, which moves the map picture's zoom pivot (keeping the picture in place) and the
pointer graphic, and touches no marker, filter or marker list (the markers are placed on the map picture in map
coordinates, so the pivot does not move them); and one tells the marker filter row to give up the focus, which does
nothing unless that row had the keyboard or controller focus (then the filter's own focus event still counts as a
change). With the key on, these no longer count. A pointer that moves over a marker, a drag, a zoom, a filter change
and every other map call still count, and the rebuild still keeps the markers only when the new list is equal to the
markers shown. The two events with code are recognised by their Blueprint code (checked once each, instruction by
instruction for the filter one): if a game update or a map mod changes them, they count again. `MapPopupSpreadMouseQuiet=0`:
as before.

### Map markers kept for the next open (`MapIconKeep`, equivalent, default off)

**The problem.** Closing the map, the game throws away every map marker (about 360 small widgets on the world map) and
the next open makes each of them anew: the widget object, its parts, and its picture parts (Slate). That is most of the
opening frame (about 190 ms in our lab test) and the drawn-parts teardown is much of the closing frame (about 50 ms).

**What we did.** At the close the game's own "remove all markers" runs as before; the markers it removed are then kept
instead of being left for the next memory clean-up, with their picture parts, the way Unreal's own widget pool keeps a
widget for reuse (`FUserWidgetPool`, Epic, UE 5.3). The next open asks for its markers by name; a kept marker of that
name and map is handed back instead of a new one. Before the game sees it, it is set back to how a new marker starts
(its fields as on a marker the game just made, its old click and hover links emptied), and the steps a marker's picture
parts run when they are taken down and built are run on it, in the game's order, right after the game adds it to the
map. Then the game sets it up exactly as it does a new marker (its data, picture, colour, size). Markers you pointed at
during that visit are not kept; a marker that is focused, pressed or listens to input is kept but gets new picture
parts. Markers the next open does not ask for are let go, and all kept markers are let go when a loading screen shows
(all at once, behind it) or has ended, or when you switch the key off (then a few per frame, never while a map is being
built); their picture parts are taken down a few per frame. Switching the key changes nothing in the middle of a frame:
it takes effect between two frames.

**Why it is equivalent.** A kept marker goes through every step a new one does, with the same data and in the same
order; only making the object and its parts again is skipped. In a lab check every marker of an open built from kept
markers was compared field by field, its size box included (and its picture parts' visible and hovered state), with the
same open built fresh: no difference in 14 of 14 opens (plain, zoomed, filtered, turned and hovered maps); screenshots
and frame grabs of the open map were the same in an earlier check. Ours, a lab menu test (the
world map opened by a lab script in Cheydinhal, small window, with `MapPopupSpread`): the opening frame 190 -> 111 ms,
the closing frame 50 -> 32 ms; about 15 MB more video memory while the map is closed. If a game update moves one of the
places it needs, it logs a line and keeps the markers without their picture parts, or installs nothing.
`MapIconKeep=0` turns it off (live); it needs `MapPopupSpread`.

Our own part of it got cheaper in the next version (no new setting): the fields the fix reads on each kept marker and its
widgets are found by name on the marker's class, and each answer was remembered in a list that every later look-up searched
from the start, a few milliseconds of every opening and closing with a few hundred markers. The answers are now kept in a
hash table with the same entries, so they are found at once and are the same.

### The menu's background made on the graphics card (`GpuMenuShot`)

**The problem.** The picture behind an open menu is a filtered copy of the screen. Even with the three fixes above, the
game stopped until that copy had come back from the graphics card (about 45 ms at 4K).

**What we did.** The same picture is made on the graphics card, in the same frame: the screen is copied into a buffer,
a small program of ours converts each colour with tables built by the game's own conversion and applies the same 2x2
filter as `MenuScreenshotFilter`, and the result goes straight into the menu's background texture. The game's other
users of the screenshot (the save system's cache, the menus' copy) get the picture from `SaveThumbnailAsync`'s
background copy a few frames later. The menus' copy (33 MB at 4K) is also made in the background: the main thread only
takes over the finished one. (Until now it made that copy itself, about 6 ms at 4K two or three frames after the menu key.)
Anything unusual (another screenshot in flight, an unusual screen format, a window resized in between) leaves that picture
to the game.

A save made while a menu is open (the fast-travel autosave, a save from the System menu) binds its thumbnail handler to
the menus' screenshot service and later removes it from a different list, so the handler stays bound for the rest of the
session, one more per such save (a game bug, also without the mod; `SaveThumbLeftoverFix`, below, removes them, so
this applies only with it off). The game then gives each of them every later menu
picture, which only copies it into the finished save's buffer; nothing reads that buffer before the next save resets
it. We give them the same picture when our copy arrives, a few frames later, and none if our copy is dropped (the menu
closed first): so this part is equivalent rather than identical, as the buffer holds the picture later or keeps an older
one. While a save is in progress, or if that call could change anything else (checked again when our copy arrives),
the picture is left to the game.

**Why the game can't change.** The conversion and the filter are whole-number steps on the same screen pixels, so the
bytes are the same; in our tests every byte was compared (SDR). `GpuMenuShot=3` compares the next 4 menu pictures with
the game's own (slow, for testing; it also covers HDR10). Costs two screen-sized buffers in video memory from the first
menu on (about 63 MB at 4K). Ours, 4K, a lab menu test (the menus opened by a lab script, not in the public benchmark): inventory, magic, pause and
character open frames 42-56 ms (31-45 %) shorter.
`GpuMenuShot=0` turns it off (live).

Not on every PC: on an Intel Arc card with OptiScaler (DLSS frame generation sent to XeFG) the game froze with a GPU
crash at the second menu opening (issue #54, our bug since 1.3.0-beta). We could not reproduce it and found no fault in
our own commands; the stock game waits for the graphics card at every menu opening, which a third-party layer may rely
on. So on Intel GPUs, and whenever OptiScaler or a similar swap-chain or frame-generation layer is loaded (DLSS Enabler,
a DLSS-G to FSR 3 replacement, a dxgi.dll / d3d12.dll / d3d11.dll proxy in the game's folder, which includes ReShade or
Special K installed that way), the game makes the picture as with `GpuMenuShot=0`; the log says so once per session.

**The first menu of a session (`GpuMenuShotProbeAhead`, off in this build).** To draw the picture, `GpuMenuShot` must know the
screen's format and size. It used to learn them only at the first menu of each session, by a small check made when it had to
leave that menu's picture to the game, so the first menu (often the map) always waited for the graphics card, about 60 ms
longer than the next ones at 4K. With the key on, the same check is made during play (from the end of the session's first
loading screen, so that layers loaded with the world are seen first), before any menu: it asks for the
screen's description and copies nothing, and it is repeated every two seconds so that a change of resolution or HDR is known
before the next menu too. It runs only where `GpuMenuShot` itself may run (not on Intel GPUs or with the layers named
above) and never while a picture of ours is being made. The pictures are `GpuMenuShot`'s own, from the first menu on.

**The placeholder made ahead (`GpuMenuShotSpare`, off in this build).** Even with the picture drawn on the graphics card, the
menu's backdrop handler first makes a texture from a screen-sized block of zeros (the game's `CreateTexture2DFromImage`: a new
texture, two copies of the 31.6 MB block at 4K, and its upload), about 7 ms of the open frame on the main thread; the drawn
picture then overwrites the texture a frame later, and the zeros are only ever seen if a picture could not be drawn. With the
key on, that same call is made ahead instead, on a fresh block of zeros of the screen's size, in one of two places: behind a
loading screen, or in a player menu that has been open for 30 frames (0.5 s at 60 fps; nothing of ours in flight, the last ten
frames not long), and in both only when the graphics card has room for one more screen-sized texture. In a menu it is made
only when that frame has room for the extra work: the time the last frames took to work plus what the last makes cost, and the
current frame's own time so far plus that cost, must both stay under 25 ms. The block's memory is prepared over the frames before (a small slice per frame), so the frame
of the make carries less. The texture is kept alive (the engine's root flag) and the next opening's call returns it instead of
making a new one. Same function, same arguments, same bytes where the game's block is zeros (at 4K it is; at lower resolutions
the hand-out is checked against the block and refused if it is not): only the moment of the call differs, and only inside our
own takeover of the picture, never for a picture the game takes itself. It is checked again at the hand-out (still our texture,
the same size and format, the zeros sampled); after a change of the screen size it is let go at the next opening (and made
again at the new size), and at once when the key is switched off. An opening with
no loading screen and no calm menu before it, and a container, dialogue or book opened before a player menu, make it the game's
way. It holds one more screen-sized texture (about 32 MB of video memory and 32 MB of system memory at 4K). Ours, an earlier
version (made in menus only), 4K, a lab menu test: the inventory opened in 67 instead of 75 ms; this version, 4K: about 6 ms
faster, and none of 33 makes made a frame of 28 ms or more.
The texture's zeros reach the graphics card through upload memory: at 4K a 32 MB block that the upload allocator only makes
for this one size (the game's own D3D12 code: a new block of the next power of two, made and mapped while the caller waits).
At a door near the video memory budget our keeps are given back (`LoadPeakKeepsBack`), that block with them, so the next make
in a menu had the render thread make it again: one 35-40 ms frame half a second into the first map open after every such door
in our tests (24 of 24 indoor first opens). Now our background thread (`GpuPoolSpareAhead`'s) makes that block with the game's
own function and the size the game's own call used before, but only when the game may no longer hold such a block (it was
given back, or the game's own clean-up may have freed it since the game last made one); the game's next request of a block of
exactly that size (same allocator, same kind) gets it, set up as its own call would have set it up. Making it in the open
menu, about 0.3 s before the placeholder (the first version), could still hold up the render thread for one 25-40 ms frame
(2 of 7 first opens in our test), so it is now made behind the door's loading screen where it can be: the game thread asks
for it within 0.35 s of the moment the screen starts streaming the new place, and our thread makes it within 0.15 s of the
request or not at all (in our tests the picture faded in 0.6-1.7 s after that moment; a request still waiting when the fade
begins is dropped, never made in play). It must not sit on the load's video memory peak. In our tests that peak comes at
different times: entering an interior, the use falls about 2 GB under the screen's highest (the old place goes); leaving one,
it rises 2-3.4 GB through the fade-in as the outside arrives. So the game thread samples the use every frame after that
moment and asks only when the last three samples did not rise and the use plus the block is at least 1.5 GB under the
screen's highest (in our tests exits stood at most 1.4 GB under before their rise, interior entries 1.75 GB or more after their
fall), with the block plus 256 MB still free under the budget. Exits therefore keep the menu fallback below. After asking it
keeps sampling until 1 s after the fade-in: if the use comes back within the block plus 512 MB of the screen's highest, the
block is given back. That block is kept until the menu's placeholder (or any upload of that size) uses it, 2 s after a menu's
make that did not, or until the next loading screen has been up for 0.2 s (at once if that screen gives our keeps back near
the budget), and only while `UploadMemoryKeep` keeps such blocks for the session (it would have kept the game's own block
through play); it goes back at once when the PC runs short of memory. If none was made behind the screen, the menu still
asks for one while it prepares the placeholder, as before (given back when the menu closes, when our memory keeps are given
back, or behind a loading screen near the video memory budget): upload memory may sit in video memory.
Hidden `GpuMenuShotSpareUploadAhead=0`: as before.

<a id="stringtablememo"></a>

### Menu texts no longer look up their text table's file every time (`StringTableMemo`, on)

**The problem.** Most names and labels in the menus (item names, the Settings pages' rows, map and quest texts, parts of
a conversation) come from the game's text tables. Each such text is made fresh every time a menu opens, and each time
the engine asks twice whether the text table is a file of the game and whether that file exists: a look-up in the
game's file index with several path conversions. A menu shows hundreds of texts and the game tries several tables per
text, so in the maintainers' samples of play this look-up made up about 7 ms of an inventory open, 9 ms of the pause
menu, 20 ms of the map and 5-10 ms of a Settings tab, on every open: the fix saves up to that much.

**What we did.** The answer to that one question (the table's file path, and that it exists) is remembered per text
table the first time it is asked; later texts of the same table get the same answer without the look-up. Only
answers "this file exists" are remembered. Such an answer could only change if the game took one of its own files away
while it runs, which it is not seen to do (the maintainers' test build compares every remembered answer with the
game's own over whole sessions); a file that is missing could in principle be added later, so that answer is still
asked every time.

**Why the game can't change.** Everything else runs as before: each text is still made fresh, from the same table and
key, finds the table and its entry the same way and shows the same words; switching the language works as before,
because the remembered answer is a file name, not a text. The maintainers' test build can compare every remembered answer
with the game's own (a lab-only value 2; the public build reads 2 as 1).

<a id="itemsortmemo"></a>

### Container lists: each item's condition worked out once (`ItemSortMemo`)

**The problem.** Opening a chest, a body or a shop's container makes the old engine build the menu's item list: the
container's items and everything the player carries, sorted. It sorts by putting each item into an already sorted list,
comparing it with the items there one after the other, and for every comparison it works out both items' condition (in
percent) again, which is a chain of type checks on the item. With about 170 items that is about 15,000 condition checks
per open, with about 320 items 45,000: in the maintainers' tests about 7 ms of the open's pause, 24 ms with 200 more
items carried, on every open, while the game waits for the list.

**What we did.** While one list is being built, the condition of each item is worked out once, the first time the sort
asks, and remembered for the rest of that list; the memory is emptied when the list build starts and when it ends.

**Why the game can't change.** An item that the sort compares stays in the list until the list is finished, and nothing
changes an item's condition while the list is built, so the remembered answer is exactly what the game would work out: the sort
makes the same decisions, and the list, its order and every item shown are the same. The maintainers' test build can ask
the game on every remembered answer and compare (a lab-only value 2; the public build reads 2 as 1): 0 differences in
163,966 answers.

<a id="itemtilefast"></a>

### Container lists: the rows made without two searches through every earlier row (`ItemTileFast`)

**The problem.** After sorting, the old engine makes the container menu's rows, one per item, from the menu's row
template. Two steps of that work look through every row made so far. Before making an item's row, the game looks through
the existing rows for one left over from the previous time the list was built, to re-use it; but a container's menu is new
each time it opens, so when it opens there are no left-over rows, and the look through the rows made so far can never find
one. And each new row links some of its parts to the list's scroll bar, which it finds by name: the name search goes
through the menu's parts in an order where all the rows made so far come before the scroll bar. Both grow with the square
of the number of items: with a few hundred items they visit hundreds of thousands to over a million row parts per open.

**What we did.** The look for a re-usable row is skipped when the list started empty, by starting it at an empty list,
which is what the game itself does for an empty list. Builds that start with rows (refreshing the list after taking or
giving an item) look as before. While one list is built, the result of a name search that lies outside the list's rows
(the scroll bar) is remembered for the rest of that list.

**Why the game can't change.** The look for a re-usable row only reads, and only a row marked as left over (a mark the
game puts on old rows at the start, and no new row has) can be taken: with no row at the start, it can only end without a
match, which is the path the game then takes. While the list is built, the menu changes only inside the list: new rows,
and each new row renamed to its item's name. A remembered search result can only change if one of those has a name the
search looks for, so before every row and on every remembered answer the newest row's parts are searched with the game's
own search, and on a match the game's full search runs, as before (this keeps even an item the player named like the
scroll bar exact). If anything else changes the list while it is built, remembering stops for that list. The rows, their
order, what they show and how they behave are the same. The maintainers' test build can run the game's search next to
every remembered answer and compare (a lab-only value 2; the public build reads 2 as 1).

<a id="mapiconbuildonce"></a>

### The map's markers made once per open (`MapIconBuildOnce`)

**The problem.** When the map opens, the old engine's interface update runs three steps one after the other: the map's
own refresh when it is shown, the switch to the world page, and an update of all the player's pages. On the world page
each of the three builds the map's markers (at later opens in a session only two of the three steps build them): it throws away every marker part (one per map marker, quest target and the
player's own marker, each made from the menu's marker template) and makes them all again, fills them in, and sends the
marker list, the map's title and its position to the map screen. With a few hundred markers one build is about 20 ms of
the old engine's work, and the opening frame waits for part of it. Nothing between the three steps can change a marker:
no world update, script or clock step runs there.

**What we did.** The first build runs as before and we note which part each template call made. The later builds keep
those parts: the throw-away step is skipped, and each template call is answered with the part the first
build got from the same call. Everything else runs as before: every value is written again (the same values, which the
game recognises as unchanged), and every update goes to the map screen as before. If a call does not match the first
build (another template, another parent, more or fewer markers, or a changed list of parts), that build runs again in
full as stock, and nothing is kept until the next update. A menu or template mod that makes more than one part per
marker is never kept.

**The fourth build.** One frame of the old engine later, the map screen asks for its page once more, and the old engine
builds the markers a fourth time; the opening's next long frame (about 31-43 ms at 4K with 363 markers in our tests)
waits about 13 ms for it. A whole frame of the game lies in between (scripts can run), so this build keeps the parts only
under more checks. Before it: the same menu and the same list of parts, part for part, and a fingerprint of every part
(its name, its values, its own parts) taken right after our last build of them is unchanged, so nothing else has touched
them (two values are left out: a picture's width and height, which the old engine's own part update fills in from the
picture's file for a new part, and again whenever the file name changes; parts that already hold a non-zero size are
not kept), and no part of them is the one the interface has under the pointer or in focus (if that cannot be checked, the build runs in full as stock). During it: every template call
matches as above, and the build sets the same kinds of value, in the same order, on the same parts as the build that made
them (with today's values), so a value the old engine sets only in some cases (for example a marker's place, which it
skips for a marker without one) cannot stay behind from the earlier build. Any difference, a build that is not ours in
between, more than eight frames or a second since the open, or a new open: that build runs in full as stock. Kept parts
are only ever looked at through the list the build itself hands over, so a closed menu is never touched. Only the next
page build after the open (normally this fourth one) can use them, once; later page switches build in full as before.

**The next open (`MapTileCarry`).** Closing the map does not end its markers: the old engine only hides the map menu, and
the marker parts stay as they are until the menu next makes them, which is the first thing it does at the next open (a full
build takes the old engine 27-28 ms with 363 markers in our tests, a build that keeps the parts 3.6 ms), and again at each page switch to the world map.
With `MapTileCarry` (it needs `MapIconBuildOnce`) the parts left after the last build of one open are kept for the next
open's first build and for the page builds in between, with no time limit, under the same checks as the fourth build: the
same menu and the same list of parts, part for part; the same fingerprint of every part as right after our last build of
them (so nothing else changed their values while the map was closed: a script, a mod or the old engine itself); no part under the
pointer or in focus; and during the build the same template calls and the same kinds of value set in the same order, with
today's values (places, names, quest targets). A marker that was added or removed, or any other difference, makes that
build run in full as stock. When the old engine makes the map menu anew (after a return to the title menu, for example), the
menu and its parts are new, and nothing is kept. Each page build then keeps its own parts for the next one. Nothing is held alive that the old
engine would free: the parts are the ones it keeps itself, and they are only ever looked at through the list the build
hands over. Works with UI and map mods: it checks that the map's old-engine marker parts are exactly the ones it kept
(same menu, same list, nothing else written on them) and otherwise lets the game rebuild them as usual.

**Result.** In our test with 363 markers, a build that keeps the first build's parts takes 3.3 ms of the old engine's work
instead of 27 ms (the search for each door marker's place stays); a map open that is not the first saves about 24 ms of
that work, the first one about 48 ms. The opening frame itself did not get shorter yet in that test: at the moment it waits
for the game thread's own icon work. A comparison mode built against a full rebuild found 0 differences in 73,920 compared
marker values and 2,541 marker records.

### The map open split over two frames (`MapOpenSplit`, default off)

**What the game does.** Opening the map is one job the old engine hands to the game thread. It picks the map page,
makes the player menu (a CommonUI widget push, 31-34 ms with about 110 known places in our tests), then pushes the menu's
UI context, whose activation attaches the map markers (8-9 ms with kept markers, 31-34 ms the first time after a loading
screen), and finally switches the HUD and the reticle to menu mode and makes the menu visible. All of that happens in one
frame. In that frame the menu's open fades are evaluated at their start, so the frame shows the world without the HUD and
no page; the page appears in the frame after it, its fades advanced by the whole long frame.

**What we change.** With `MapOpenSplit` the open job runs as before except that the context push is held: its two
arguments are copied and the call returns at once (nothing reads its result). The rest of the job runs (menu mode and
visibility are set before the push instead of after it; no read or write of them was found in the push's code and
Blueprints, and writes are checked at run time: one puts the open's values back and switches the key off). At the end of the job the game thread's
command run ends at that job's boundary, the same way `NpcCreationPacing` ends it for its own spreading, so the rest of
the queue waits for the next frame in its order. The first frame is drawn as in the game: world, no HUD, page fully
transparent. At the start of the next engine tick, before input and the world tick, the held push runs with the same
arguments; then the waiting queue runs in its order. In that second frame's widget tick the menu's fades (and the
background blur's own fade, nothing else of the layout) take Unreal's own "blocked" path (UE 5.3 `UUMGSequencePlayer::Tick` adds the frame's time to
`BlockedDeltaTimeCompensation` and returns; credit: Epic Games, Unreal Engine 5.3; 5.4-5.7 keep the path), so the
second frame looks like the first; in the third frame the fades go on with the carried time, as the game's first map
frame. The map page counts some of its own first steps in frames, starting in the open's frame either way; so its
local-map picture, which the game takes in the second visible map frame, is taken in the first visible one here (the
key's estimate counts that work in the third frame). The held push runs earlier, before anything could see the difference, if any other context push or pop or any
other old-engine job run comes first. If the menu or its UI subsystem is gone by then (a world teardown), the push is
dropped: the game would have pushed and popped it with the menu.

**When it splits.** Only when it helps: the key estimates this open's long frame and both shorter frames from the time the
frame has taken so far and the last few opens. It splits only if the long one would reach 28 ms with the about 7 ms that the
picture takes after the main thread's frame (render thread, graphics card, frame generation; our 4K tests: 3.4-8.7 ms), so from
21 ms of main-thread work, and then in two cases: both
shorter ones stay under 28 ms minus `MapOpenSplitMarginMs` (2), or, only while AMD's frame generation is on (as the game
itself switches it), the first of them is at least 4 ms shorter than the long one, with at most 44 ms for each. Without frame
generation every long frame is a gap of its own, and shortening it a little did not take the visible drop away in our tests, so
only the first case counts there, as with another maker's frame generation or when AMD's state was not seen. The second case is the usual one today: in our tests (4K, frame generation, 60 fps cap)
51 ms became 31 and 28, and a frame of 31 ms still reaches the screen without a visible gap most of the time, because the
frame generation's queue covers a few ms; one of 51 does not. The second frame's estimate includes the menu character's refresh
that `MenuPreviewRefreshLater` moves there. If a slow spell makes it refuse twice in a row, it forgets its
own samples and estimates from the last openings of the game's way. It needs
`NpcCreationPacing`'s frame-rate cap hook (the replay point before input); without it the key does not install. The first open after a loading screen stays as
before when its markers have to be made new (about 40 ms at once). With `MapIconAhead` they were made behind the loading screen; then
it is split by the same rule, if the spare markers belong to the world and the player now in the game and are no more than one short
of what the last world map needed. Such openings have estimates of their own. It also stays as before while more than one key or button is held.
Works with UI and map mods: the held widget must be the game's player menu shell, and the class layouts of the shell, the map
page, both maps in it and the markers must be the ones we checked; anything else opens as before. What a mod changes only in
the menu's data is not seen: if it makes the menu appear at once instead of fading in, the map can show for one frame before its
markers. Every opening that is not split says why in the log.

### Markers cleared while the map is open, used again (`MapIconKeepInOpen`, on in 2.0.2)

**The problem.** The local map centres on you shortly after the map has opened. For that the game clears every marker of the page
and makes the list again, with the same markers: about 5 ms to take them apart and 15 ms to make some 30 new ones, in one
frame. `MapPopupSpread` leaves a marker list alone if nothing touched the map in between, but here the game does move the map.

**What we change.** The cleared markers are kept for the list that follows right after, by the same steps `MapIconKeep` uses
from one opening to the next: the game's own clear runs, the markers are put aside, and when the game asks for a marker of the
same name it gets the old one, set back to how a new marker starts and set up by the game's own calls. A marker whose popup shows is
made anew; one you point at, or that is focused or pressed, is kept but gets new picture parts. The same goes for any other
time the game clears the markers of an open map, the world map's included (for example when a filter changes).

**Other mods.** It works on the game's own "clear" and "make the list" steps and only hands back a marker of exactly the kind the
map asks for, so a UI mod with its own map or markers keeps them. If a mod's marker remembers something of its own, that
can survive from one list to the next, as it can with `MapIconKeep`; if you see that, switch it off. `MapIconKeepInOpen=0` is the game's
behaviour; switchable while playing.

### The world's shadow texture kept while the local map's pictures are made (`CaptureShadowPoolKeep`, on in 2.0.2)

**What the engine does.** Unreal Engine 5.3 keeps the shadows of the world in pieces ("pages") of one large texture, 256 MB
here. The local map's two pictures are extra renderings of the scene from above. They use the same shadow storage as the
world, but ask for a smaller size, so the engine destroys the large texture, makes a 16 MB one for the pictures, and makes the
large one again for the world right after, in the same frame. The graphics driver hands the memory out in 16 pieces and the game waits
for each: about 23 ms. Opening the map on the local map page does this twice. This is the engine's, not the game's or
ours; Unreal Engine 5.4 no longer has a separate size for such pictures.

**What we change.** Just before a picture is made, we take one more reference to the world's texture, so the engine lets go
of it without destroying it. Just before the world is drawn next we give that reference back. The texture is then a free one in
the engine's own collection, and the engine, which looks there first for a texture of the wanted size, takes it instead of
making one. The sizes, the order and the engine's own bookkeeping stay: it still forgets all shadows it had, and it clears
every piece before its next use, as it does in any frame when a piece changes hands. So the shadows are the same.

**Memory.** For that moment the 16 MB texture exists next to the large one. Without the key the old large texture is still in memory
while the new one is made, so the peak during the opening is about 240 MB lower with it (+235 against +475 MB, measured at 4K). If the world then wants another size (a changed
setting), the engine frees the old texture by itself once its collection of spare textures is over its limit (400 MB by default), as any other. If
the world is not drawn after the pictures, we give the texture back by ourselves: at once when a loading screen shows, or
after four frames. `CaptureShadowPoolKeep=0` is the engine's behaviour; switchable
while playing once it was on at start-up.

### No FSR copy for pictures that FSR does not upscale (`CaptureFsrCopySkip`, default off)

**What the game does.** Before the see-through things of a view are drawn, AMD's FSR 3 plugin copies the picture into a texture of
its own. Its upscaler later compares the two to find out where see-through things are. The plugin does this for every rendered
view, also for the small extra renderings the game makes of the scene from above for the local map. FSR never upscales those,
so nobody reads their copy. Their size is not the screen's, so the texture is destroyed and made anew for the picture, and again
for your own view right after it: about 2 ms of waiting for Windows in the frame that opens the local map.

**What we change.** Before the copy we ask what the engine itself asks later when it decides who upscales a view: is an
upscaler set for this rendering? If the rendering is a picture of the scene for a texture and no upscaler is set, the copy is left
out. Your own view always makes its copy as before, whole and right before its upscaler runs, so the upscaler reads the same
bytes. With other upscalers, or with FSR off, nothing else changes. `CaptureFsrCopySkip=0` is the game's behaviour; switchable while playing
once it was on at start-up.

### A spare memory block for short-lived textures (`TransientHeapKeepMB`, default off)

**What the engine does.** Textures that are needed only within one frame share large blocks of video memory, 128 MB each. A block
that no frame has used for 16 frames is given back to Windows. The local map's pictures need one block more than the
world alone. Once you have gone through a door or travelled, nearly every opening on that page makes a new one, and the game
waits 4 to 5 ms for it; a moment later it is given back again, and closing the map nearly always makes one, too. Right after loading a
game, before the first door, we saw none in ten openings (we don't know why), so the key has nothing to save there.

**What we change.** Right before the engine clears out its unused blocks we make the ones it would give back now look one
frame too young, as long as they fit into the size you set. The engine's own function does the rest. Because it always looks for a
free block from the end of its list, where the latest ones are, a kept block is used only when the engine would have
made a new one. Nothing in these blocks is read in a later frame: the engine fills every such texture before it reads it, as it
must anyway when it uses a block again. So the picture is the same.

**Memory.** Up to the size you set (128 = one block) more video memory than without the key. While Windows reports that video
memory is short, or our fix is in its low-memory mode, nothing is kept. `TransientHeapKeepMB=0` is the engine's behaviour; the
size can be changed while playing if it was not 0 at start-up.

### The memory for screenshots kept (`ScreenshotReadbackKeep`, default off)

**What the game does.** When a menu opens, the game takes a picture of the screen, and when it saves, one for the thumbnail. With
`SaveThumbnailAsync` the picture is copied on the graphics card into a piece of system memory, and a helper thread reads it from there. That
memory (32 MB at 4K) was made for every picture and thrown away after it; making it held up the frame by 3 to 10 ms.

**What we change.** The helper puts the memory aside when it is done reading, and the next picture of the same size is copied into
it. The engine's own copy function is made for being used again: it resets its "finished" mark first and the helper waits for that
mark before it reads, and every copy covers the whole picture. Another size, a failed copy, the key set to 0 or
short memory: the old one is thrown away and the next picture makes its own, as before. The first picture after the
start always makes one. `ScreenshotReadbackKeep=0` is the behaviour without it; switchable while playing.

### The menu's character dressed once per opening (`MenuPreviewRefreshOnce`, default off)

**What the game does.** Opening a page of the player menu (inventory, magic, character, map) shows your character in the
menu, and the menu's scripts refresh that character's appearance several times within the same frame: when its camera is
switched on, after hiding each of a readied weapon, quiver and torch, and when the character is set to be shown or not. Every
refresh sets the body, head and clothing models and their materials, makes the simulated cloth of every piece anew and sets
which parts are visible, always from what the character wears at that moment. Nothing is drawn between them, and nothing in
between looks at the result.

**What we change.** Inside the menu's opening, the first of these refreshes is held back, each following one takes its
place, and the last one runs where the game runs it. The result is the same because the last one sets everything again (except
while a spell effect's look, such as Chameleon, runs on that character: the effect keeps a state of its own, so nothing is held
then; the unmodded game shows no such effect there); it
is also the only one that knows whether the character is shown. A refresh of anything else, or with other options, has the
held one run first, in the game's order. The game's own refreshes from outside these scripts (putting on an item, for one)
are not touched.

**When it does not.** The key holds a refresh only if the scripts involved are the game's (it compares their lengths), so a UI
mod that changes them keeps the game's way. If no later refresh came, the held one would run at the end of the opening and the
key would switch itself off with a log line. `MenuPreviewRefreshOnce=0` is the game's behaviour; switchable while playing.

### The menu's character refreshed after the picture (`MenuPreviewRefreshLater`, default off)

**What the game does.** Also on pages that do not show your character (map, quests, magic) the opening refreshes it, to set it to
"not shown". That refresh, the one `MenuPreviewRefreshOnce` leaves, is part of the long frame that opens the menu.

**What we change.** On those pages it waits until the same frame's picture has been handed over and runs right then, before the
next frame begins. The work is moved, not saved. In that first frame the view is still the game world's: the menu's own camera is
switched on one step after the menu has got the picture of the world behind it, and that picture is taken from this very frame, when
it is drawn. So no picture shows the character in between. Sometimes the game still has such a picture from just before; the menu
then gets it at once and its camera could be on before the frame is drawn. The key asks the game for that (when the menu asks for
the picture and again at the refresh) and leaves the refresh where the game has it, as it does when the menu's camera is on already,
when the page shows the character, or when any of this cannot be read. Any other refresh, or another menu opening in the same frame, has the waiting one
run first. Switching to the inventory or the character page refreshes the character as always, before it is shown.
`MenuPreviewRefreshLater=0` is the former behaviour; it needs `MenuPreviewRefreshOnce` and is switchable while playing.

### The split open's markers wait with the rest (`MapOpenSplitIcons`, on in 2.0.2)

**The problem.** With `MapOpenSplit` the markers were meant to move to the second frame, and the step that attaches them did.
But the menu also asks for markers by itself while it is being made. The game throws those away again a moment later and
makes the final ones; our own `MapPopupSpread` already skips the first set when both requests come in the same stretch of
work. The split moved the second request into the next frame, so the first set was made after all, in the frame that was
supposed to get shorter (about 10 ms with about 110 known places), and the second frame then found its markers ready.

**What we change.** When, and only when, an open was split, the first request waits for the next frame too. There the
held step throws it away and brings the final one, as in the game, and the markers are made once. It waits for exactly one
frame: if the second step does not come, the markers are made at that point.

**Why nothing changes on screen or in play.** The map page is fully transparent in that frame, and no input is read before
the markers are there. Everything in the game that can look at a marker (the pointer's search for a marker under it, sizes,
filters, the player's place, every other function and event of the map screen) is watched, and has the markers made first,
in the order the game would have made them. A few calls are let through, because their answer is the same without markers:
the pointer's search when no marker could be under the pointer (computed the way the game does), the message "no marker
under the pointer", and the messages about the input device and the first selection whose code never looks at a marker. If
the map screen is gone by then, the waiting request is dropped with it. Works with UI and map mods: a changed message or
function counts as one that looks. The one thing it cannot see is a mod that searches the map for markers from another screen of its
own during that single frame: it finds none yet.

### Map markers prepared behind the loading screen (`MapIconAhead`, default off)

**The problem.** `MapIconKeep` keeps the markers of a closed map for the next opening. Every door, fast travel and loaded
game builds a new world and a new player controller, and markers made for the old ones must not be used there, so they are let
go when the loading screen begins. The first opening afterwards makes every marker anew: its parts, and then the pieces that
draw it, about 0.4 ms each, 42 ms with 112 known places.

**What we change.** Behind that same loading screen, once the player is in the new place, we
make as many empty markers as the last opening of the world map used, at most 8 ms of work per frame, with the same two engine functions the game uses
itself. If the picture starts to fade in before all are made, the rest follow during the fade, at most 2 ms per frame. When the map then asks for a marker, it gets one of these under the name it asked for, and goes on exactly as with a
marker it had just made: it fills in place, picture and state.

**Why the result is the same.** A prepared marker holds no data of the world; it is what the game's own function returns. In
every opening the first marker is still made by the game, and its starting values (sizes, scale, colours, state) are compared
with those of the prepared ones. Any difference, for example after a change of the UI scale, lets them all go, and the game
makes its own. They also go at the next loading screen, when the settings were opened, and when the player controller or
world is another than the one they were made for. Before the first map opening of a session there is no last opening: the number is
then the places known on the map right now, counted in the loaded game's own lists the way the game does it for the map
(only read, until two counts agree, and then again and again while the world behind the loading screen stands still, because the save's places may
be read in late: missing markers are then added), and the marker type is the one of the spare map page (`MapPageAhead`). Without
that page, or with a map or marker that is not the game's own, nothing is prepared. A count that is off costs a few
markers made as before, or a few unused ones; nothing is shown differently. UI and map mods: the marker class the game uses is the one prepared; if it listens to input
or is built in a way we do not know, none are prepared.

**Both maps, and the rest after the screen (`MapIconAhead` + 2, + 4).** The map screen holds a world map and a local map. Indoors
you mostly open the local map, which lists a handful of places; the world map's long list is then set aside and built in quiet
frames (`MapHiddenListLater`). With + 2, markers are also prepared for the local map's list (as many as its last list had), and
`MapOpenSplit` asks whether the markers of the map that is actually shown are ready: it reads which page the map screen's page
switcher has open at that moment (through the menu's own `MapQuestMenu`, `WorldMapPage`, `LocalMapPage` and `MapWidget` parts;
anything it cannot read counts as the world map, as before). Without this, the local list took a few of the world map's prepared
markers just before the question, and every first local map opening after a door was told "too few" and opened in one long frame.
With + 4, markers that the loading screen ended too early for are made afterwards: at most 2 ms per frame, freely while the
screen is still up (indoors it stays about half a second after the world starts again), after it only once three frames in a row
left room (the room rule of the hidden list, judged on the frame that has just ended), and only until any map list is built after
the screen; and an opening may go ahead with up to four not prepared yet, which the game then makes itself (counted at 0.4 ms each
in the estimate of the second frame). If the page reading ever turns out wrong (a page read as the local map whose opening built
the world map's list), it is logged and the world map's test is used for the rest of the session. The markers are the
same objects made by the same calls in either case; only when they are made changes.

### The local map opened directly: pictures and markers made once (`MapLocalCaptureOnce`, `MapLocalListOnce`, default off)

When you last looked at the local map, the map opens on that page. The game then prepares it twice in one frame: two pictures of the place from
above (colours, and depth for the drawn outlines), then the same two again over them; and after the menu has come up, a third time. Each picture is a
small scene render of its own. With `MapLocalCaptureOnce` the first two are not taken (the rest of that step still runs: the cameras are put in place
and the map's materials asked for), and the last depth picture
is taken a few frames later: the outlines have been drawn by then, and it is only needed if the page is opened again while the map stays open, which makes it at once.
The last colour picture is always taken when the game takes it, because it is the one you see. Water is the exception: the engine updates water
bodies while it prepares a picture, and the change shows only in the next one. If that happens in one of these pictures, all are taken as in the game.

The page's markers are also made twice. With `MapLocalListOnce` they are made once, right before the page is first drawn, and the second
list takes the markers that are there if every value in it is the same and the map's cameras have not moved; otherwise it is made anew as in the game.
Both work with UI mods: a mod that asks for the pictures or markers gets them at that moment. `=0`: the game's way; switchable while the game runs.

### The local map's pictures inside (`MapLocalCaptureInsideLater`, default off)

**The problem.** In an interior the local map is drawn from pictures in which every wall and floor has one plain colour. For that the game puts
another material on each piece of the place (a few hundred in a ruin), takes the two pictures, and puts the old materials back. Each of
those changes makes the engine look up the surface type of the piece for its collision again and make the piece's drawing data anew. When the map
opens on the local map page, all of that is done twice in the opening frame, and that is its longest part in a large ruin.

**What we change.** In the opening frame the map cameras are put in place, but the materials stay and no picture is taken. As soon as
that frame has been handed to the graphics side, and before anything of the next one, the game's own function takes one set. The set the menu
itself asks for a few frames later is taken as before.

**Why you see the same map.** The menu is made in the opening frame and its fade starts there, at fully transparent. Pictures and outlines are both new before
the next frame is drawn, the first one in which anything of the page can be seen. The old game stands still as soon as the map opens, so they show the same place. The materials are changed
and put back in one go, before the world moves on. If anything else asks for one of the pictures before that (a map mod, for example),
they are taken at that moment.

**When it does nothing.** Outdoors, in interiors the game itself treats as outdoors, when a water surface would be in the picture, when the world
map page is shown, when you come to the map from another page of an open menu (that page is in view at once), or when any of this cannot be read.
The page draws its outlines a second time in the frame after the opening; should that not happen within three frames, we ask the page for it.

**Pieces whose shaders are not ready.** A piece whose shaders are still being compiled is not drawn, so it is missing in the map's
pictures. That happens in the game without this mod too: in our test the first map of a session inside a ruin had gaps, and its outlines kept them until the map was
opened again. The game's second set of pictures comes a moment later than its first and has fewer gaps, so a single set would show more of them.
We therefore count the pieces that are missing in our set. If there are any, the set is taken again right before the page draws its outlines in the next
frame. In a first test (a ruin, a chapel and a house) the first map of a session then had no more gaps than in the game, judged by a rule set after that
test's data: still to be confirmed under the rule fixed before the next run. A piece that is still missing at that
point stays missing in the outlines until the map is opened again, as in the game. The log counts the missing pieces and the sets taken again.

If the game takes a place for outdoors after all, the key switches itself off until the next start and the log says why. `MapLocalCaptureInsideLater=0`: the game's way; switchable while playing.

### The first menu's screenshot buffers made behind the loading screen (`GpuMenuShotBuffersAhead`, default off)

**The problem.** `GpuMenuShot` converts menu screenshots on the graphics card in two working buffers (about 32 MB each at 4K). They
and their set-up are made the first time a menu screenshot is taken in a session, inside that menu's opening: about 4 ms more in the
session's first map or menu opening than in later ones.

**What we change.** Behind a loading screen, the same make is done ahead: the screen's size and format are learned there by the
same small check `GpuMenuShotProbeAhead` makes in play (it reads only the screen's description), and the buffers are made at that
size. The first menu then finds them ready. Nothing is drawn differently: the buffers are only storage, written before they are read.

**When.** Only behind a loading screen, and only at the moment `GpuMenuShotSpare`'s upload memory may be made there (the same rule,
one check for both): after the new place's streaming is in, once the video memory use has stopped rising and the use plus what is to
be made is at least 1.5 GB under that screen's highest. That is a door into an interior after the old place has gone; on a screen
out to the open world the new area is still arriving through the fade-in, so nothing is made there (the first menu makes the buffers
as before). After the make the use is watched until 1 s after the fade-in (5 s at most): if it climbs back toward the screen's highest,
the buffers are given back. Never made in play.

**Limits.** The video memory (about 63 MB at 4K) is held from the loading screen on instead of from the first menu. Not made while
MemoryRelief gives the mod's keeps back, nor on setups where `GpuMenuShot` does not take menu screenshots over. `LoadPeakKeepsBack`
on the screen that makes them does not stop the make (as for `GpuMenuShotSpare`'s upload memory: the 1.5 GB fall and the watch guard
that screen's peak). Buffers still unused when the next loading screen comes are given back 0.2 s into it, before that screen's new
place arrives (that screen may make them again by the same rule). Buffers made ahead and not used yet are also given
back on MemoryRelief, a setup that is not taken over and when `GpuMenuShot` is switched off, and the first menu makes them as before. `GpuMenuShotBuffersAhead=0`: as before; switchable while playing.

### The local map's shaders prepared behind the loading screen (`MapLocalShadersAhead`, default off)

**The problem.** Inside, the local map's pictures are taken with one plain material on every piece of the place. The graphics card
needs that material prepared (its shaders compiled) for each kind of piece, and the engine starts that only when the material is put
on, which the game does only when the map opens. A piece whose shaders are not ready yet is left out of the picture. So the first map
of a place often has gaps (in the game without this mod too); `MapLocalCaptureInsideLater` then takes its pictures again.

**What we change.** During the loading screen into an interior, once the new place is there and the list of pieces the map draws has
stayed the same for 10 frames (a rule of thumb for "loaded", not a signal from the game), and before the screen starts its fade to the
game, the game's own map step runs once: it puts the plain material on every piece and, at once, the old one back, as a map opening
does, but takes no picture. Putting the material on is what asks for the shaders (Unreal Engine 5.3 starts the compiling in the
background when a material is set and does not cancel it when the material is changed back), so the compiling starts behind the
loading screen instead of at the first map opening.

**After the fade-in.** In our tests the place's list was never settled before the fade to the game began, so the step above
never ran. A loading screen that asked nothing therefore asks after its fade-in, in another way: no material is put on any piece.
For each piece of the map's own list, the engine's own description of what the piece needs prepared (Unreal Engine 5.3's
`CollectPSOPrecacheData`: its kinds of vertex data, its drawing settings) is read from the piece, the piece's own material in that
description is replaced by the map's plain material, as the map's step would set it, and the plain material is asked to prepare
itself for it (`PrecachePSOs`). These are requests the map opening would make for that piece (never one it would not make; some are
left to the opening, see below); nothing else happens: the piece is
not set up for drawing again, now or when the compiling ends, and nothing about collision, sound or saving is touched. For a piece
with Nanite geometry the kind of vertex data depends on whether its materials suit Nanite, so the game's own checks are run for the
map's material first (the same calls the map's opening makes: blend mode, shading model, the material's Nanite use, masked materials
allowed, the material's Nanite override); the piece is asked for with the kind they pick when that is exact (its current kind, or the
plain kind when the material does not suit Nanite), and left to the opening when it is not (the plain kind's Nanite counterpart would
need vertex data built for it). Only the map's usual way of colouring (the map's per-piece colour rules are left to the opening) is
asked; everything else is left to the map's opening, as in the game.
From half a second (30 frames) into play, only in quiet frames (the frame before had at most 11 ms of work on the game's main thread
besides the frame-rate cap's wait; with the cap off a game that is held up by the graphics card has none, and the ask runs out
unused) and never while a menu, a dialogue or any other pause is on, a few map entries a frame (up to 1.5 ms of work). If it has not
finished after about half a minute of play, a new loading screen comes, or the place changes, it stops and the next map opening is as
in the game. The engine's functions are found by their code and checked; if one is not as known, this part does nothing (one log line).

**What it should not change (to be confirmed).** Behind the screen: no picture is taken and the materials are back in the same step, in
a frame the loading screen hides; the loading screen does not wait for the compiling. A piece whose shaders were still being compiled
is set up for drawing once more when they are done, as after a map opening in the game; this should happen behind the loading screen
too. After the fade-in: nothing in the world is touched (by the engine's source; the before/after picture check confirms it). That
the first map of a place has fewer gaps is what the next tests measure.

**When it does nothing.** Outdoors, in places the game treats as outdoors, where water would be in the map's picture (kept to act only
where `MapLocalCaptureInsideLater` acts), while a menu is still open, once the screen's fade to the game has begun, while the place is
still the one the screen started in (for a few frames; the same place loaded again is asked after that), while a piece of the map's own
list is gone, and when any of this cannot be read. At most three times per loading screen, each later time only if the place's list
changed after the last. If the game takes the place for outdoors after all, nothing is swapped, its map step is closed at once and the
key switches itself off until the next start. The log names each place: pieces, time, and how many pieces had nothing to draw before
and one frame after. It uses the game's own map step and no menu, so map and UI mods that keep the game's local map work with it; a mod
that replaces the local map's pictures altogether only makes this step extra work. `MapLocalShadersAhead=0`: the game's way;
switchable while playing.

### The markers of the map page that is not shown (`MapHiddenListLater`, default off)

**The problem.** The map screen holds the world map and the local map on two pages. Once the local map has been shown, the game fills
in its markers at every later opening too, and they were made in the opening's first, longest frame (3 to 4 ms, about 10 after a travel).
The other way round, an opening on the local map makes the world map's markers (about 11 ms for 112 places).

**What we change.** That page's first set of markers waits, together with the step that sets their size. From the third frame on it is made in
frames that have room for it, a long list in parts of about 4 ms; and the whole rest at once when the page comes up or when anything (a key, the
pointer, a filter, any function or event of that map) could look at a marker. Closing the map first means they are not made at all, or only some of
them; `MapIconKeep`'s kept markers that had not been used by then stay for the next opening.

**Why nothing changes.** Nobody sees a marker on a page that is not shown, and everything that can ask for one has them made first. If we
cannot tell which page is shown, nothing waits.

**Add 4 (not measured yet).** At the session's first opening on the local map, right after the local map gets the focus, the game sets the
zoom and asks for a new position on the hidden world map. Those two functions counted as "anything that could look at a marker", so the 112
waiting markers were made (about 11 ms in the opening's second frame), and the very next thing the game does to that map is remove all of
them, before anything is drawn. With + 4 these two functions, found by name on the game version we checked, run without the waiting markers
while none of them is made yet, the map has no markers and its page is hidden. They write the map's own zoom, hover and position fields and
read no marker themselves; everything inside them that does read the markers (the size step, the hover search, the map's events) still has
them made first, with the zoom the two functions found, the way the game had them. The removal then drops the waiting list, and the game's
next list waits as described above. On another game version, or when a map or UI mod changes the map, nothing passes: as with 1. On
another game version `MapOpenSplit` also judges such an opening as with 1 (it counts the world map's markers that are then made in the
second frame); before, it took + 4 alone as a sign that they would not be. 4 alone counts as 5.

### Only the player's marker turned (`MapPlayerTurnReuse`, on in 2.0.2)

**The problem.** At the first map opening of a session, and at some after a loading screen, the game sends the list of markers twice, one or two
frames apart; the first one still has the direction from before. Every entry is the
same except the direction of the player's own marker. `MapPopupSpread` keeps markers only for an equal list, so all were removed
and made again (about 50 ms with 112 places).

**What we change.** When the direction of the player's marker is the only difference, all markers stay, and the player's marker gets
its new entry from the same function of the game that gives a new marker its entry. Any other difference: made anew, as before.

### The local map's pictures taken when the local map page needs them (`MapLocalCaptureLazy`)

**The problem.** Each time the map opens, the map screen asks the game to photograph the area around the player from
above: a depth picture (for the outlines of buildings and walls) and a colour picture, each a full rendering of the
scene. It does so three times per opening, all of the same place: twice while it sets up its pages in the opening frame
(the map widget's own set-up code calls the game's capture directly), and once more about 0.4 s later. The same game
function also moves its two map cameras over the player and leaves them there; the local map's markers, the player
marker and clicks on the local map are worked out through where those cameras stand. In our tests the later set made
the next two frames slow (the GPU needed 35 ms instead of 5-9, and the frame after it waited 42-55 ms for the renderer),
and the two set-up sets add to the opening frame and the frame after it.

**What we did.** The game's calls that take the pictures go through small wrappers (the map menu's own calls and the map
pages' own set-up calls, recognised by the class, the place in the script and the called function's name; anything else,
or a call from another thread, passes as it is). While the map menu shows the world map page, the game's function still
runs and places its cameras exactly as before, but its two "take the picture" calls return at once, and so does its
material swap for the parts of the scene it has swapped before (for those, swapping and swapping back again changes
nothing); the function that undoes the swap and hides the cameras runs as before. That a picture is still owed is
remembered. The pictures are taken the moment the local map page is about to read them: when you switch to it (a map mod
that reads the pictures gets them taken first too). The map screen's own set right after that switch then places the
cameras only, so a switch takes one set of pictures as before, two frames earlier. That switch is not quicker than in the game:
in our test it had one slow frame as in the game (59-74 ms against 62-63 ms), and the frame two later took 27-35 ms instead
of 19-21 ms. Taking a picture of the scene makes the characters in it count as recently seen for one second, so their
animations keep updating for that second (Unreal's rule; the game's own set does the same), and that second now covers the
map screen's busy frame right after the switch. With `MapCaptureAnimWakeFix` on (a game bug fix, below) the pictures no
longer keep the characters animating, and that extra slow frame was gone (preliminary: 0 of 3 switches). No earlier moment helps: the outlines are drawn from the depth picture when
the page appears, two frames before that busy frame. An opening on the world map page followed by a switch to the local
page still had fewer slow frames than in the game: 2-3 frames of 28 ms or more against 4. Openings on the local map page are
left as they are: the pictures taken in the opening frame are not the same as the ones taken two frames later (in our
test of Cheydinhal the river shows in the first and not in the later ones), so none of them is left out there.

**Why the map can't change.** The cameras, the map materials and everything else the game's function leaves behind end
up as in the game after every opening and switch; only the two pictures are taken later. They are taken at the same place
while the old game stands still (no one moves, no time of day passes); wind, flames, light sprites and similar effects
keep moving, so the pictures are equivalent, not byte for byte the same. The pictures the local map page shows after a
switch are late pictures in the game too (the opening frame's pictures are replaced before the page is shown). Our colour
picture compared with the game's own (4.19 million pixels each): at Cheydinhal 2577 pixels differed against 2915 between
two of the game's own sets 1.5 s apart (torch and light sprites); in an earlier run there 80,000 against 10,000-31,000;
outdoors 187,000-244,000 against 141,000 (two of ours: 97,000). The largest difference of any pixel was the same in every
compare as between two of the game's own sets (25 of 255).

One more thing changes, out of sight: each set of pictures makes the characters around you count as recently seen for one
second, so the game keeps animating them behind the map for that second (Unreal's rule). On an opening on the world map
page no picture is taken, so they stay still behind the map instead. The map covers the world and the old game is paused,
so nothing of it can be seen, and the world never does more than in the game, only less.

## Saving

<a id="savebytesbulk"></a>

### The save list's pictures written in one piece (`SaveBytesBulk`)

[Evidence](research.md#savebytesbulk).

**The problem.** Every save (quicksave, an autosave at a door, on fast travel, resting or waiting, a save from the menu) also rewrites the list of saves, on the game's main thread, twice: when the save starts and when it has been written. The list holds a small picture of every save, and Unreal writes each picture one byte at a time: one trip through its property code and one into the file buffer per byte. With 60 saves that is about 1.5 MB, 14-17 ms per list write, so about 30 ms of a save's frames.

*Analogy:* copying a page by photocopying each letter on its own.

**What we did.** Only while the list is being turned into bytes (`SaveGameToMemory`), and only for a plain byte array written to an ordinary saving archive, the DLL writes the array the way Unreal writes it, but the bytes in one call: the count, the size note, then the whole array. Anything else (other arrays, other archives, loading) goes to the game's own code. The calls of `SaveGameToMemory` are found by one pass over the game's code; each hit must lie inside a function of the exe's unwind table and be followed by the game's check of the result, or it is left alone.

**Why the game can't change.** The archive appends what it is given, so one call with the whole array writes exactly the bytes the per-byte loop wrote: the same file. The self-test runs the game's own function and the DLL's on the same arrays (0 to a million bytes) and compares every byte and call; the maintainers' test build also wrote every save both ways in the game and compared them (identical). Installed while the game starts, only when the key is on.

---

<a id="menuloadkeep"></a>

### What a menu loads stays loaded (`MenuLoadKeep`)

**The problem.** Opening a conversation, the Credits or the first inventory after one of the game's memory clean-ups made the game load
screens, item classes, icons and 29 small input-mapping files (the menus' key-binding lists) from disk while the frame waited (5 to 25 ms). The game forgets them at its next clean-up (about every
minute), so the next menu of that kind loads them again.

*Analogy:* taking a tool back to the shed after every single use.

**What we did.** The one function the game uses to load such things on demand (`FSoftObjectPath::TryLoad`) is watched. When a menu or
a conversation is open and what it just loaded is a widget class, an item class or a texture, the object is marked as one the clean-up
must leave alone. The menus' input mapping contexts are loaded by one routine of the game just before the menu counts as open, so
for them the test is not the menu state but that routine: only what it loads is kept (its call is marked), not the contexts you
can rebind keys in (gameplay, quick keys, lockpicking), which stay the game's (the same mark the game's own always-loaded objects carry); an object stored in a group is marked itself, which the
engine handles by keeping the whole group. A cap (`MenuLoadKeepMB`, 64 MB, counted per object, not measured) bounds it; the kept set stays for the
session, and switching the key off releases it.

**Why the game can't change.** These are the same cooked files the game would load again; the game then finds them where it finds them in
stock whenever no clean-up ran between two menus. Nothing drawn or played differs, with two timing notes: the load no longer waits for other background loads
that were in flight (they finish when they finish, as they do in stock when nothing had been dropped), and a class whose defaults the game
changed while running keeps the change instead of going back to the file's defaults (the menu input contexts kept are not among the
ones the game's key remapping writes to). Installed while the game starts, only when the key is on.
Credit: Epic Games, Unreal Engine 5.3, the object array's root-set mark and its cluster handling.

### The menus' input files found once, not at every key hint (`MenuInputContextCache`, on in 2.0.2)

**The problem.** To show a key hint, the game asks which key belongs to an action, and for that it goes through a list of 29
small input-mapping files, once for every question. Each entry of the list is a name plus room for a note "this is the object
I found last time", so the name has to be looked up only once. But the routine copies each entry before it uses it: the note
is written on the copy, and the copy is thrown away. So all 29 names are looked up again for every key hint, about 5 ms in the
frame in which the map opens, even though all the files are in memory.

*Analogy:* looking up a phone number, writing it on a scrap of paper, and throwing the paper away after every call.

**What we did.** After the engine has written the note on the copy, the same note is written on the entry it was copied from.
The next copy brings it along and the engine answers from it.

**Why the game can't change.** It is the note the engine itself would write on the entry if the routine did not copy it
first, and the engine checks it at every use: when the object has been cleaned out of memory, the note is void and the name is
looked up (and the file loaded) as before. Only entries found under the very same name get one. The lab build can compare
every remembered answer with a fresh look-up. Uses the call `MenuLoadKeep` already marks; needs it on when the game starts.
Credit: Epic Games, Unreal Engine 5.3, the soft pointer's own cached weak pointer (`TPersistentObjectPtr::Get`).

---

<a id="savebytesbulkread"></a>

### A save's data read in one piece (`SaveBytesBulkRead`)

**The problem.** Picking a save on the main menu's Load Game page makes the game read it twice: when you click the save (the "load this
save?" pop-up) and when you confirm. A save file is one Unreal object whose data is a list of bytes a few MB long (the list of saves
holds the 60-odd small pictures, 1.6 MB). Unreal reads such a list from a save file one byte at a time: one trip through its property
code and one into the file buffer per byte. That froze the game for about 0.2 s at the click.

*Analogy:* reading a letter by asking the postman to hand over one character at a time.

**What we did.** Unreal already has a fast branch that reads a whole byte list with one call, but only for its newer "unversioned"
data. The DLL runs the game's own function for a plain byte list read from an ordinary file archive with that branch switched on for
that one call (a flag on the archive, put back straight after), and tells the archive the size afterwards, as the per-byte code does.
Before that it looks at the count in the file and checks that the data is really there: short or damaged data, text archives, lists of
named values and everything else go to the game's per-byte code. It only looks ahead where it can certainly go back: in archives
whose position code is Unreal's plain memory-reader kind (one stored position, set and read directly), which it checks from the game's
machine code before reading a single byte; any other archive is left to the game's code untouched.

**Why the game can't change.** The archive hands out the file's bytes in order, so one read of n bytes gives the same n bytes and leaves
the file position in the same place as n reads of one byte. The self-test runs the game's own function and the DLL's on the same data
(512 bytes to 1 MB, cut-short data, and archives that cannot go back or only go forward) and compares the list, its size, the position and the byte counts; the maintainers' test build also
read every list both ways in the game and compared them. Installed while the game starts, only when the key is on.
Credit: Epic Games, Unreal Engine 5.3, `FArrayProperty::SerializeItem` (the bulk branch).

---

<a id="savethumbnailasync"></a>

### The save's picture copied back without stopping the game (`SaveThumbnailAsync`)

[Evidence](research.md#savethumbnailasync).

**The problem.** A quicksave or autosave takes a screenshot for the save's picture. To read it, the game's main thread waited for the render thread, and the render thread waited until the graphics card had finished all its work and the picture was copied back: 40-50 ms at 4K, inside the save's frame. Only then did the save continue.

*Analogy:* stopping the whole kitchen until one plate has been photographed.

**What we did.** When the only ones waiting for that screenshot are the save and the save system's own picture store (a save from the pause menu, or while resting or waiting, has other listeners: the game's way runs there), the DLL asks for the same copy of the same frame, at the same point of the frame's work, but without waiting for it. A helper thread waits for the graphics card's signal, converts the picture with the same conversion as the game (byte for byte) and hands it to the save system's picture store first and then to the save, which writes its file after it as before. The picture arrives one to four frames later. If the copy could not be read (never seen), the save gets a black picture instead of waiting forever; if memory for the picture is short, the helper waits until there is.

**Why the game can't change.** The same frame is copied and converted the same way: the maintainers' test build read every picture the game's way as well and compared every pixel (identical in all saves checked: quicksaves, autosaves, door autosaves; 480p and 4K with frame generation). Saves load back to the saved spot. The save system's store gets the picture before the save is allowed to go on, as in the game, where both happen before anything else runs. Installed while the game starts, only when the key is on.

**If the graphics card never answers.** The helper's wait for the graphics card's copy, and the screenshot broadcast's wait for the helper, used to have no limit. Both now give up after 10 seconds (the picture is black, the unfinished copy is left alone, a line is logged), so a removed device cannot make the save wait for ever. Not seen in play; no change while the card works.

**On an HDR screen.** With HDR on, the game reads the screenshot another way: as high-precision colour, 16
bytes a pixel (several times the ordinary picture's size), which the main thread then turns into the save's ordinary
picture one pixel at a time. The fix above only knew the first way, so in HDR every autosave still stopped the game
for one long frame, a few seconds after each door or fast travel. The DLL now handles this way too. It takes the same copy without waiting, and
a helper thread turns it into the same picture with tables made at start-up from the game's own conversion code (1,024
entries per colour). The self-test runs the game's own conversion on all 1,024 values of every colour and on 8,192
random pixels: same bytes. The gain was measured by the contributor in HDR (pull request #33); our benchmark runs the
game hidden in SDR, so we could only check that the SDR route is unchanged.

---

<a id="hdrmenubackground"></a>

### The menu's background in HDR as in SDR (`HdrMenuBackground`, trade-off, off)

[Evidence](research.md#hdrmenubackground).

**The problem.** In HDR the menu (inventory, map, System, ...) looks grey and washed out behind its buttons. The world
behind the menu is that same screenshot (the menu shows it blurred). In SDR the screenshot holds ordinary colours. In
HDR it holds the HDR signal's values (PQ, the curve HDR10 sends to the monitor), and the menu shows those values as if
they were ordinary colours. Something 3.5 nits bright in the world is shown at about a fifth of the menu's white, and
the bright parts are pulled down: everything ends up a flat grey.

**What we did.** The fix wraps the one step where the game resizes that screenshot for the menu. When the switch is on
and the output is HDR10, it turns each colour value back into the brightness the world had (in nits), then into the
ordinary colour the menu shows at that brightness. The menu's white is the Paper White setting (`r.HDR.UI.Luminance`),
and anything above 80 % of it is rolled off softly instead of clipped. It does nothing in SDR or with any other HDR
output, and the game's two other uses of the resize step are left alone.

**What changes.** On purpose, the picture: the menu's background in HDR, which then follows the SDR menu closely (the
contributor's comparison and timing: pull request #36). The conversion runs in bands on helper threads, inside the
menu-opening frame. A **trade-off**: off by default (`HdrMenuBackground=1`); installed
when the game starts, then switches live.
---

<a id="hdrsavethumbnail"></a>

### Save thumbnails in HDR (`HdrSaveThumbnail`, trade-off, off)

[Evidence](research.md#hdrsavethumbnail).

**The problem.** A save's thumbnail is the same kind of screenshot as the menu's background, so a save made in HDR
stores the HDR values as if they were ordinary colour. The Load and Save menus then show a grey, washed-out picture.

**What we did.** Every save's picture is copied once, inside the game's own screenshot callback, before the save turns
it into a JPEG. That one copy now goes through the DLL, which converts the copied picture with the same table as
`HdrMenuBackground` (HDR10 only). A save made from a menu uses the picture the game cached when the menu opened; the
cache itself is left as it is and is converted on its way into the save, so no picture is converted twice.

**What changes.** On purpose, the picture: thumbnails of saves made in HDR from now on. Saves already made keep the
thumbnail they have. In SDR nothing changes. A **trade-off**: off by default (`HdrSaveThumbnail=1`); installed when the game
starts, then switches live.

---

<a id="saverefidindex"></a>

### The old engine's save looks references up in an index (`SaveRefIdIndex`)

[Evidence](research.md#saverefidindex).

**The problem.** The old engine part of a save (on its own thread, while the game's main thread waits for it) writes every reference to another object as a number: that object's place in a list. It found the place by reading the list from the start every time, and appended the object when it was not there. A new game has about 4,000 entries and 30,000-40,000 lookups per save; the list only grows, so a long game pays more.

*Analogy:* finding a name in a guest book by reading it from the first page each time.

**What we did.** During a save the DLL keeps an index of that list (each object's first place), updated as the list grows; a lookup asks the index and checks the list entry it points to. Not found: the game's own append, as before. Outside a save the game's search runs.

**Why the game can't change.** The index returns the first place, which is what reading from the start returns, so the save holds the same numbers. The self-test compares the two on over a million random lookups; the maintainers' test build compared every lookup in the game (no difference in about 300,000). Installed while the game starts, only when the key is on.

**Effect (all three together).** Quicksaves in a held, save-free scene at 4K with frame generation and a 60 fps cap: the save's frame went from 90-113 ms (median 110) plus a second frame of 30-43 ms to 25-32 ms (median 28), with no second slow frame; at 480p from 70-77 ms (median 75) to 27-30 ms.

---

<a id="savedatabulk"></a>

### The save's own data written with the same bytes and less work (`SaveDataBulk`)

[Evidence](research.md#savedatabulk).

**The problem.** A save holds the game for one frame. About two thirds of that frame is the game's save system writing its own save-data objects (about 7-20 of them) into the new save, on the game's main thread. One of them dominates: the physics state of every movable object in the world (8,155 entries in a 2.8 MB save, 15,249 in a 5.9 MB one). It is written in a form in which every name is converted to text, copied and written again each time it appears (about 2.8 million name writes in five saves, of 564 different names), into an array that grows step by step.

*Analogy:* writing out the same few hundred words by hand millions of times instead of using a stamp per word.

**What we did.** Each object's array is made as large as that object's data was at the previous save, once, before it is written. While an object is written, the first time a name appears its written bytes are kept; the next time the same name appears, those bytes are appended again instead of converting the name once more. The kept names are dropped at each new save, and whenever the writer's text settings differ. Anything other than this one writing step (another thread, another kind of archive, a writer not at its end) goes the game's way.

**Why the game can't change.** The bytes kept for a name are exactly the bytes the game wrote for it, in the same save, with the same settings; the array's size only changes its capacity. The self-test compares both ways on fakes with the game's layouts, including the cases that must go the game's way; the maintainers' test build wrote each object both ways in the game and compared them byte for byte: 27 of 27 identical. Installed while the game starts, only when the key is on.

**Effect.** In a held save-free scene with two players' saves loaded (small window): the save's frame went from 199-218 ms (median 203) to 137-143 ms (median 140) with the 5.9 MB save, and from 110-114 ms (median 111) to 77-82 ms (median 82) with the 2.8 MB one. The save still costs a slow frame; the old engine's own part of it is unchanged.

---

<a id="autosavefollowsmenu"></a>

### No autosaves with every autosave option off (`AutosaveFollowsMenu`, game bug)

[Evidence](research.md#autosavefollowsmenu).

**The problem.** A bug in the game. The Gameplay menu has four autosave options: on rest, on wait, on travel, and on entering or leaving an interior. Players who switch all four off still get autosaves, because the old engine has two more that the menu has no option for: one after every level-up, and one whenever a quest's script asks for a save. Both stay on whatever you pick.

*Analogy:* a light panel with four switches all set to off, and two more lights wired straight to the mains.

**What we did.** The game's code calls its autosave from six places. The DLL sends the two without a menu option (after a level-up and the quests' save command) through a small wrapper, found by their code and checked. While all four of the menu's autosave options are off, the wrapper does not make the save; with any one of them on, it saves as before. The other four places (rest, wait, travel, doors) are unchanged.

**What changes.** Only whether those two autosaves are written. The level-up and the quest go on as before, and your own saves and quicksaves are untouched (checked in play by the contributor). With all four options off there is then no automatic save to go back to after a level-up or at a quest's save point, so it is **off by default** (`AutosaveFollowsMenu=0`, in the ini's "Game bug fixes"); set it to 1 if you want no autosaves at all (installed at start-up, then live). Each autosave it holds back is one `[autosave]` line in the log. Pull request #35 by Mishu117.

## Frame generation

<a id="framegenasynccompute"></a>

### Frame generation's GPU work beside the next frame (`FrameGenAsyncCompute`)

[Evidence](research.md#framegenasynccompute).

**The problem.** With frame generation on, the frame rate the game actually renders (before the generated frames are
added) dropped much more than the extra work explains: in Cheydinhal at 4K (FSR Performance, ray tracing, Shadows High,
RX 9070 XT) from 56-59 / 62-68 / 75-80 fps to 45-47 / 48-50 / 57-60 in three town views. The game uses AMD's own FSR 3
frame generation (version 3.1.0). Two things in it add up. The generated frame is computed on the same GPU queue as the
game's frames, in a line between one rendered frame and the next. And AMD's swap chain lets the game run only about one
frame ahead of the graphics card: every frame the game hands over waits until the previous generated frame is finished.
So the card often sits idle waiting for the CPU part of the next frame, and the generated frame's work comes on top.
AMD's plugin has a setting for exactly this, `r.FidelityFX.FI.AllowAsyncWorkloads`, which puts that work on a second
GPU queue where it runs beside the next frame; the game leaves it off, and it can only be set before the game starts its
renderer.

*Analogy:* a kitchen where the dessert for table 1 is plated at the same counter, after the main course for table 1 and
before the main course for table 2 may start, while a second counter stands empty.

**What we did.** The DLL switches that setting on while the game starts: it finds where the game registers the setting
and writes "on" into it as soon as it exists, a few seconds before the renderer and frame generation start. A line
`r.FidelityFX.FI.AllowAsyncWorkloads=0` under `[SystemSettings]` in your own `Engine.ini` still turns it off.

**Effect.** With frame generation on, the same three views rendered 54.6 / 63.5 / 74.7 fps instead of 44.6 / 49.5 /
58.0 (+22-29 %), with better 1% lows and the same frame pacing. The images are the same: the same passes, only on
another queue of the graphics card. Without frame generation nothing changes.

---

<a id="framegenpacingtuning"></a>

### Frame generation pacing after a slow moment (`FrameGenPacingTuning`)

[Evidence](research.md#framegenpacingtuning).

**The problem.** This acts with AMD's FSR 3.1.4 DLL (see [Optional: AMD ML frame generation](guide.md#optional-amd-ml-frame-generation-radeon-rx-9000)); with the game's own FSR 3.1.0 DLL it does nothing.
With frame generation
on, AMD's swap chain holds each rendered frame back a little so that real and generated frames go out evenly. How long
it waits is worked out from the last frames: about half their average time, minus their variance times a "variance
factor", minus a safety margin. After a few long frames, such as arriving below Kvatch's walls while a new area streams
in, that target stays too long for seconds: at Kvatch the game's render thread then waited 17-20 ms per frame inside
AMD's present for about 4 s, and the rendered frame rate stayed near 40 fps, although the game thread and the graphics
card (17-19 ms per frame throughout) were fast again. AMD's own header describes this ("default tuning gets stuck" after
panning to a complex scene) and recommends two other settings, Tuning Set A and Set B. The game's FSR 3.1.0 plugin
never sets them.

*Analogy:* a conductor who sets the tempo from the last few bars keeps the orchestra slow for a while after one
musician stumbled, although everybody is back on time.

**What we did.** When the game creates AMD's frame generation swap chain, the DLL remembers it and passes AMD's
recommended setting through AMD's own configuration call (`ffxConfigure`, key "frame pacing tuning"): 1 = Set B
(safety margin 0.01 ms, variance factor 0.3), 2 = Set A (0.75 ms, 0.1), 0 = left as the game has it (switched back while
running: AMD's defaults, 0.1 ms and 0.1). AMD added that configuration key in SDK 1.1.3. The fix recognises AMD's FSR 3.1.4 DLL by its version; with the game's own FSR 3.1.0 DLL it logs "not supported" and does nothing. It can be
switched while the game runs. The same hook also writes into the log which version runs upscaling and frame
generation (AMD's own query, with the 3.1.4 DLL), so the log shows whether the driver's ML frame
generation is in use.

**Adrenalin's own swap chain (since 1.2.2).** Recent AMD drivers can run the frame generation swap chain themselves; the
log names it "Adrenalin's driver provider" (AMD's provider query, id bit 31). There Set B made the shown frames less
even in our tests (about twice as many gaps over 25 ms, 40 % more frame-to-frame timing error), while the driver's own
pacing kept them even, so `FrameGenPacingTuning=1` leaves that swap chain at its own pacing and sets Set B only on AMD's
DLL swap chains. `FrameGenPacingTuning=3` sets Set B on every swap chain (what 1 did up to 1.2.1).

**Why the image can't change.** Nothing that is drawn; only when the frames are shown. `FrameGenPacingTuning=1` selects Set B by default
(not on Adrenalin's own swap chain); `FrameGenPacingTuning=0` selects the game's own pacing.

**Measured (2026-10-14, 4K, FSR Performance, ML frame generation with the SDK 2.3.0 DLLs, 60 fps cap, Kvatch walls
flight, two games, the key switched while running):** below the walls (spot C) the rendered frame rate stayed at
48 fps instead of 39-45 and was back to normal within 0.5-1 s instead of 3-5 s. The spacing of the frames on screen
was not worse: standing still the same (95th percentile 9.5-9.7 ms against 9.9-11.2 ms), over the whole flight a
little more even (95th percentile 11.0 against 11.7-11.9 ms). The one difference: a hitch the game itself makes (a
rendered frame of 33 ms or more, as often with and without) more often shows as one longer gap instead of being
spread over a few frames, about five more gaps over 25 ms in a two-minute flight.

---

<a id="framegencamerainfo"></a>

### The camera for AMD's ML frame generation (`FrameGenCameraInfo`)

[Evidence](research.md#framegencamerainfo).

**The problem.** This acts with AMD's FSR 3.1.4 DLL on a Radeon RX 9000, as described in [Optional: AMD ML frame generation](guide.md#optional-amd-ml-frame-generation-radeon-rx-9000). Adrenalin's driver upgrade provides ML frame generation (its overlay shows "AMD FSR Frame Generation: Active"). ML frame generation also uses
the camera's position and its up, right and forward directions, which AMD's Unreal plugin sends from version 3.1.4 on.
The game's plugin is 3.1.0 and never sends them, so AMD's library runs ML frame generation with the camera at zero (it
logs "Camera view matrix data is a prerequisite for MLFI provider enablement" and carries on).

*Analogy:* someone asked to draw the in-between picture of a film is told how every point moved, but not where the
camera stood or which way it looked.

**What we did.** Where the game fills in its frame generation call, the DLL attaches that frame's camera, taken from the
same view the game uses and in the same form as AMD's own newer plugin (the view's location and the columns of its view
matrix, in Unreal's units). Every frame it first checks that the view's matrices look like a camera; if not, nothing is
attached, as without the fix. With the game's own FSR 3.1.0 DLL nothing reads it. `FrameGenCameraInfo=1` is on by default
(before the game starts; afterwards it can be switched off and on while it runs). The log counts how
many frame generation calls reached AMD's library with the camera attached.

**What changes.** AMD's ML frame generation gets the inputs it was designed for. How much the generated frames look
different is not measured yet; nothing changes for the frames the game renders itself. With the game's own FSR 3.1.0 DLL this has no effect.

## Crash and bug fixes

Bugs in the game itself, its engine or AMD's library: they also happen without OblivionPerfFix. (Bugs in our own
fixes are fixed in the fix's own section and marked "our bug" in the changelog.)

<a id="preplacedrecordguard"></a>

### A crash when a cell's placed objects are handed their Unreal objects (`PrePlacedRecordGuard`)

**The problem.** Many objects in a cell (plants, clutter, doors, containers) already exist in the Unreal level before the
original engine switches the cell on. When it does, the game finds each object's Unreal object by the object's id in a
list it keeps per cell, and hands it over. The original engine first tells the Unreal side that the object is coming (an
entry in that list), then queues the hand-over; Unreal objects that load add themselves to the same list, and entries no
one claims are taken out again when their level unloads. The hand-over does not check that the entry is there: when the
cell's whole list is missing it just does nothing, but when the list is there without this object's entry it builds a
new Unreal object and writes it into the entry it did not find, which crashes the game (reported once on 1.6.0-beta,
while travelling). An entry found empty ends the same way. One way to get there: two objects in one cell that share an
id (the game's own files have about 30 such pairs). When one of them is switched off just before the other's hand-over,
it takes the shared entry with it. 1.6.0-beta's character pacing can hold a cell's hand-overs back a few frames, which
makes that window wider than in the game alone.

**The fix.** When the hand-over finds the list but not the object's entry (or finds it empty), the entry is now made
again by the game's own code: the same call the original engine queued when it paired the object, with the same id,
cell name and "claimed" mark. The hand-over then goes on as the game's own code does after that call. It builds the
object's Unreal object and fills in the entry, and every later step (unloading, unpairing) sees an entry the game made.
The object appears as it would have with the entry there. If the original engine has cancelled that object's hand-over
in the meantime, nothing is made: the object is left without an Unreal object, as the game does when a cell's whole list
is missing, until its cell is switched on again. Hand-overs whose entry exists run exactly as before, so the fix costs
nothing in normal play; when it acts it costs about the time the game takes to make that object (about 0.5 ms, once).
The log counts each outcome (`[preplaced]`).

**Whose bug, and how it was tested.** The missing check is the game's own, so the crash can also happen without
OblivionPerfFix; our character pacing only made its window wider. We never saw the real case in our own runs (about
4,800 hand-overs, every entry already there), so the fix was tested by removing or emptying entries on purpose just
before their hand-over: in 81 such cases the entry was made again, the object got its Unreal object, the game did not
crash and screenshots showed no difference. The simpler alternative, leaving the object without its Unreal object
(`PrePlacedRecordGuard=2`, kept for testing only), crashed in that test at the next step of the cell's hand-over, which
expects the object.

<a id="riderbindguard"></a>

### A crash while riding past a rider on a horse (`RiderBindGuard`)

**The problem.** In Oblivion a horse's animation files also move its rider: walking, trotting or standing still, the
horse's animation tells the rider's spine, arms and legs where to be. The game wires this up when the horse's
animations are bound: for each of the rider's bones it stores a direct link into the rider's own animation data. It
never takes those links back. When the rider's 3D goes away (a rider travelling along a road is unloaded together with
the cell behind the player, then loaded again a few moments later) the horse keeps the old links. A horse animation
that is playing then writes into memory the game has already freed, every frame; once Windows has taken that memory
back the game crashes (seen once, riding towards Bruma), and a horse animation that starts later can write into
whatever the game has put at that address since.

*Analogy:* a puppeteer whose strings stay tied to a puppet that has been put back in the box and replaced by a new one:
pulling them now tugs at whatever lies in the box.

**The fix.** At the moment a rider's animation data is destroyed or replaced, every horse animation link that points
into it is cleared (on the game's old-engine thread, where this happens). A cleared link is the state the game already
knows as "not linked yet": the horse's animation skips it, and the game links it again the next time it binds the horse's
animations (at the latest when a rider next gets on the horse). When the game binds the horse's animations again, a
cleared link looks to it exactly as the old one did, so it makes the same choices as without the fix. Only links into the
data being destroyed are touched, and only at that moment, so an address the game reuses later cannot be mistaken for the
old one. The log counts the cleared links (`[riderbind]`).

**Why the image can't change.** A cleared link belongs to a rider who no longer has 3D at that moment; the horse's own
bones keep all of their animation, and the rider who comes back is linked by the game as before.

<a id="furniturestandupfix"></a>

### A T-pose after getting up from a chair (`FurnitureStandUpFix`)

**The problem.** When a character sits on a chair, three parts of the game take part: the old engine decides when the
character sits and when it gets up, the character's state machine (the Unreal side's list of what the character is
doing: walking, in the air, seated, getting up...) follows it, and an animation layer shows the seated pose. The state
machine enters its "seated" state only when it sees the old engine say "sitting", and only from that state does it go on
to "getting up", whose end gives the character back gravity and walking, puts it at its standing spot and tells the old
engine the stand-up is done. Seen in two sessions at Five Riders Stables after a fast travel: the stable owner's state
machine never saw "sitting" (she was made while already seated), so when the old engine said "getting up" nothing led to
the stand-up. She kept the seated movement (no gravity, so she counted as in the air for ever), the seated layer had no
seated animation left after the getting-up animation (which draws the reference pose: arms out), and the old engine
waited in "getting up", so she could not be talked to.

*Analogy:* a relay runner who has to be handed the baton before she may start; the hand-over was missed, so she waits on
the line for ever while everyone else thinks she has already gone.

**The fix.** The state machine asks "is the character seated?" before it enters the seated state. Only in exactly the
stuck state (the old engine says "getting up" from a chair, the state machine is in its ordinary state, the character
still has its "get up" request waiting and no "sit down" request, and the question comes from that very check) the
answer is "yes" once more. The state machine then goes through its own seated state and its own stand-up, as it does
whenever the moment is not missed: every step after that answer is the game's own code. Every other question gets the
game's answer, and the log counts the stand-ups that were led through (`[standup]`).

**Why the image can't change otherwise.** Characters who sit, sleep, ride or get up normally never reach that state (the
state machine is in its seated state when "getting up" arrives), so they get the game's answer every time. A character
told to get up while it is still on its way to sit down (a "sit down" request still waiting) also gets the game's
answer: the game itself takes it through sitting down and then up. Getting up from a bed is a different step of the old
engine and is not covered. Should the fix ever act late (switched on while a character is already stuck), the stand-up
may end at once and place the character at its standing spot in one step: a jump, but out of the T-pose.

<a id="gateparentstatefix"></a>

### No Oblivion gates or gate markers before the main quest opens them (`GateParentStateFix`, game bug)

On by default (`GateParentStateFix=0` switches it off; installed when the game starts, then switched live).

**The problem.** The Oblivion gates are in the game world from the start, switched off until the main quest opens them.
Each gate hangs in a short chain: at the top a hidden marker that starts switched off, below it the gate itself, and
below the gate its map marker. A quest opens a gate only by switching on the top of its chain (the gates at the cities, the first random gates
after Kvatch, and more random gates around the land once the quest lets them open; the Kvatch gate itself stands from the
start), and the game then passes the new state down to the gate and its marker. In a player's saves we found gates switched on in the
world, with their map markers shown and discovered, while the top of their chain was still switched off: three gates
near Leyawiin long before the quest allowed any, and the marker of the Anvil gate discovered early in the main quest. The
game repairs such a chain only when it loads the area again (for example after a save load), and in play it can stay
broken for weeks of game time. The step that breaks the chain is not known yet. This is the game's own behaviour; it
happens without OblivionPerfFix.

*Analogy:* a row of lights on one wall switch: the switch is off, but one bulb was screwed in while lit and stays on
until somebody flips the switch again.

**What we did.** When the game draws the map markers, it now also looks up the chain of each Oblivion gate marker. If a
gate or marker is switched on while the part above it is switched off, the marker is not shown or discovered, and right
after, the topmost wrongly lit part is switched off with the game's own switch-off, which passes the state down to the
gate and its marker as the game does when it loads the area. Each correction is written to the log (`[gateparent]`),
with the code that last switched that part on, so that the step that breaks the chain can be found and fixed at its
source later. A gate marker that is shown is checked every frame (a few flag reads); the full check of every chain runs
when something in the game switched a part on or off, and otherwise once a second. If the same part is switched on again
and again (three corrections within a minute), the fix stops correcting it for the rest of the session and leaves it as
the game has it, its marker still hidden, so that it never fights an unknown game step every frame; the log says so.

**Why nothing else changes.** A gate the quest has opened has its whole chain switched on and is never touched; a closed
gate whose chain is consistent is not touched either. Only the Oblivion gate chains are checked (other objects that
scripts switch on and off on their own, such as Shivering Isles map markers, are left alone), and only in one direction:
a part switched on under a part that is off. The same correction is what the game itself makes the next time it loads
the area, only sooner. A gate switched on by the console under a closed chain is switched off again, and so would
be a gate that a mod opens on its own by switching on the gate or its marker rather than the top of its chain (none of the
game's own plugins does); such a mod needs `GateParentStateFix=0`, which gives the game's behaviour back.

<a id="armsafterswimfix"></a>

### The arms keep up with the view after a swim (`ArmsAfterSwimFix`, game bug)

**The problem.** In first person the game tilts your arms (and the weapon in your hand) with your view: when you look up
they rise a little less than the view, when you look down they follow it. While you swim and look up, the game holds the
arms back so they don't swing up out of the water, and remembers to bring them back once you stop. That return is where
the game goes wrong: it moves the arms a little closer every frame and stops only when they line up exactly with the view,
but the arms are meant to stop a bit below the view, so they never get there while you move the mouse. The game never
leaves this "returning" mode, for the rest of the session: every upward look, sprint or swing of the view makes the arms
trail behind, and when the view comes back below level they jump into place in a single frame. That is the "broken
inertia, arms teleport" of issue #37, reported with videos by KUPOinyourWINDOW. Looking up while swimming is enough; you
don't have to go under water. Without OblivionPerfFix it happens the same way.

*Analogy:* a lift told to stop "exactly at the floor" while the floor keeps moving: it never arrives, so it never opens
its doors.

**The fix.** The return keeps the game's own speed, but it heads for the place where the arms normally are for your
view (from below, or from above if you look down while it runs) and stops within a quarter of a degree of it; the game's
normal code then takes over, the same code that places the arms when you have never swum, so nothing jumps. Looking down
also ends the return at once: there the game already puts the arms where they belong, so nothing is left to bring back.
The log counts the returns that ended (`[armswim]`).

**Why nothing else changes.** Only the "returning after a swim" mode is touched; it can only start by looking up while
swimming. The arms while you swim, when you look down, and in a game where you never swim are placed by the game's code as
before. With `ArmsAfterSwimFix=0` the game's own check runs again.

### One reading for the compass while you ride (`CompassMountedHeadingFix`, game bug)

**The problem.** In third person the compass at the top of the screen shows where the camera faces. The game does not
read that directly: it takes the player's heading from the old Oblivion engine (on horseback, the horse's heading),
sends it over to the Unreal side, and adds the angle between the camera and the Unreal horse, measured at another
moment in the frame. That only gives the camera's direction when both readings of the horse agree. While the horse
turns, even slightly, they are two snapshots of a moving thing, and the compass shows their difference. Players with a
gamepad saw the compass shake while riding, with the view itself steady; this is the likely cause, not yet confirmed
(we have not reproduced the shake ourselves).

*Analogy:* reading the time from two clocks a second apart and adding the difference: right only while nothing moves.

**The fix.** When the game measures the camera-to-horse angle, the fix also notes the camera's own direction at that
same moment, and when the old engine's heading arrives it is replaced by the value that makes the game's sum equal that
direction (plus the old engine's look offset, as the game adds it). The compass is then built from one reading. With
the horse standing still the result is the game's own value (measured: the same to 0.00002 degrees). The log counts
the headings replaced (`[compass]`).

**Why nothing else changes.** Only third person on a mount outdoors is touched; on foot, in first person and indoors the
game's heading is passed on untouched, and the compass widget, markers and the camera are not changed. With
`CompassMountedHeadingFix=0` the game's values go through bit for bit.

### The ridden horse holds its line with a gamepad (`HorseTurnDeadBand`, game bug)

**The problem.** A horse turns toward where you push the stick, relative to the camera, and the game turns it for any
difference above a thousandth of a degree. A gamepad's stick is never perfectly still: held by a hand, its direction
wanders by a few degrees within a second and jumps by half a degree and more from one frame to the next. The horse
follows that, a little left, a little right, frame after frame: a fine zigzag while riding straight, and the compass
shakes with it. Keyboard directions are exact, so riding with keys does not show it. (Measured on our own gamepad ride:
the horse's heading changed direction about eleven times a second, by up to 1.4 degrees a frame.)

*Analogy:* a steering wheel with no free play at all, so every tremor of the driver's hands reaches the wheels.

**How the game turns the horse.** The horse keeps the stick's raw direction, but it never lets the turn target get more
than one frame's turn ahead of the horse's nose: each frame the target is the nose, turned toward the stick's direction
by at most that much, and the horse lands on it.

**The fix.** For the horse you ride, the turning gets a little free play. While the stick's direction is within the set
number of degrees of where the horse is heading, the horse is not turned at all. When the stick points further away
than that, the horse turns exactly as the game turns it, in the same frame and at the game's speed, and stops the set
number of degrees short of the stick's direction. A slow, steady turn of the stick is therefore followed at the stick's
own speed, that little bit behind, and a quick turn runs as in the game. Each frame decides from where the horse points
and where the stick points in that frame; no heading is remembered, so the fix cannot lock the horse: a stick direction
more than the set number of degrees away from the horse always turns it toward the stick. To know how far away the
stick's direction is when it is a whole frame's turn or more away, the fix reads the raw direction the horse keeps. It
relies on it for 0.15 seconds after it has matched the game's own target exactly, and on while it keeps fitting the
game's target, for at most one second after the last exact match; otherwise the game's turn is passed on untouched. This
trust is the one thing the fix keeps from frame to frame. So even a wrong reading could not hold the horse for more than
about a second; none was seen: in our runs the raw direction matched the game's target on every frame where the two can
be compared. The log counts the frames (`[horseturn]`).

**What can differ.** The horse can rest up to the set number of degrees away from the stick's exact direction, and
after a turn one way a correction back is ignored until the stick has moved back by up to twice that (with 2: a nudge
back of 4 degrees does not turn the horse, one of 5 degrees turns it by 1). Turning the camera steers through the same
play. On a pad whose stick wanders a lot a larger number may be steadier. For the first few frames after you push the
stick, until one frame has confirmed the raw direction, the horse turns as in the game. When the stick has been so
steady for a second that no frame could confirm the raw direction (the horse resting, or following an even turn,
further from the stick's direction than one frame's turn), the horse closes up toward the stick's direction and the
play builds up again. How big that catch-up is depends on the frame rate, because the game's own turn per frame does:
at 30 fps there is none (one frame's turn is then larger than a play of 2); at 60 fps it is one frame's turn, about
1.7 degrees, about once every 1.2 seconds in a very steady turn; at 144 fps a resting horse can close in by up to the
set number of degrees over a few frames. Where the game's own target and the raw direction do not fit together
(seen in some test runs after the stick had been let go and pushed again; probably the game's handling of a horse backing
up), the game's turn is passed on. All of this only happens while the game is in
gamepad mode (the mode that shows the pad's button prompts); with keyboard and mouse the game's turn is passed on
untouched. (While the camera turns, the direction a keyboard rider's horse is asked to go trails the camera, and the
play would have changed keyboard riding, so the fix is limited to the gamepad.)

**Why nothing else changes.** Other horses, horses ridden by other characters, you on foot, and the moment you let go of
the stick are passed through untouched. With `HorseTurnDeadBand=0` the game's turn goes through bit for bit.

<a id="namelookupcrashguard"></a>

### A crash in the game's name table (`NameLookupCrashGuard`)

[Evidence](research.md#namelookupcrashguard).

**The problem.** This one is not about speed. The original engine keeps a table that turns names into game objects:
places, sounds, quests, dialogue topics (about 9,500 entries). The console uses it, and so do a few game systems, for
example to find the sound of an object hitting the ground or of opening a body. The table doesn't keep its own copy of
each name: it points at the object's own name text. Indoor cells throw that text away and create it again whenever they
are reloaded, but the table keeps pointing at the old place. After the game starts there are about 1,500 such stale
entries, after a new game about 3,400. Looking one up reads memory the game has already given back, and if Windows has
taken it back by then, the game crashes. In our testing that happened three times in one day.

*Analogy:* an address book that still lists the old address of everyone who moved. Usually the old house is still
standing and empty, so the visit just finds nobody; sometimes it has been demolished, and the visitor falls into the hole.

**What we did.** The table's name comparison is the same comparison as before, but wrapped in a guard: if reading the
stored name fails because that memory is gone, the entry counts as "not this one", which is exactly what such an entry
gives while its old memory still exists. Every other comparison, and every other kind of error, behaves as before.

**Why the image can't change.** A stale entry never matched anything (its text is gone), so skipping it can't change which
object a name finds. The guard only acts in the moment the game would otherwise crash.

**Effect.** With a stale entry deliberately pointed at memory Windows had taken back, the game without the guard crashed
with exactly the recorded crash; with the guard it carried on, and the log counted two lookups kept from crashing.

---

<a id="trapcrashguard"></a>

### Traps let go of characters that no longer exist (`TrapCrashGuard`)

[Evidence](research.md#trapcrashguard).

**The problem.** A crash in the game's own code, not a slowdown. A trap (falling rocks, a swinging log, spikes) keeps a list of the characters it is touching, and after every physics step it hurts and pushes each of them. A character leaves that list when it steps away from the trap, when its body leaves the physics world, or when the character is removed from the game. That last clean-up looks for the trap's list through the place the character is in at that moment, so it can miss: in our report a clannfear was hit by the falling rocks on a bridge in the Kvatch Oblivion gate, thrown far by their push-back (that part is how traps work in Oblivion), and later removed from the game while the rocks' list still held it. The next physics step tried to hurt a character whose memory had been given back, and the game crashed.

*Analogy:* a doorman with a guest list who is told when a guest leaves through the front door, but not when one leaves through the back. He keeps calling the name of someone who has already gone home.

**What we did.** Just before each trap update, the DLL checks every character on each trap's list: is its memory still there, and is it still a character (the game's own type information says so)? One that isn't is taken off the list with the game's own function for "this character stepped away from the trap", and the update runs as before. Characters that are there are never touched.

**Why the image can't change.** Nothing you see: traps hit, hurt and push every character that is there exactly as before. The guard only acts at the moment the game would otherwise crash, and then writes a line to the log naming the trap.

---

<a id="horsefadecrashguard"></a>

### The camera forgets a faded horse that is gone (`HorseFadeCrashGuard`, game bug)

[Issue #38](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/38). From
[pull request #62](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/pull/62) by luisAzcuaga, thank you. On by
default (`HorseFadeCrashGuard=0` switches it off; installed when the game starts, then live).

**The problem.** A crash in the game's own code, not a slowdown. In third person, the camera fades you (and the horse you
ride) when it comes very close, for example zoomed in or pushed in by a wall or a tree. To fade the horse back in after you
get off, the camera keeps the horse's address. It lets go of it when the fade-in has finished, when you are in first
person while still mounted, and when the player is removed, but not when the horse is removed. So: ride with the camera
close enough to fade, get off and be in first person before the horse has faded back in, then let the horse go from memory
(load a save, start a new game). The next time you switch to third person on foot, the camera tries to fade in a horse
whose memory has been given back, and the game crashes. It also happens without OblivionPerfFix.

*Analogy:* a stage hand told to bring the lights back up on a performer after the scene, who is never told that the
performer has gone home. When the next show starts, he reaches for someone who is not there.

**What we did.** Every object of the old engine that is placed in the world (a horse, a character, a door) ends its
removal in one function of the game. The DLL looks there first: if the object being removed is the horse the camera is
waiting to fade in, the camera's note is cleared, as it is when the fade-in has finished. Then the game's removal runs
unchanged.

**Why the image can't change.** A horse that still exists is never touched, so every fade-in you can see is the game's.
The only change is for a horse that no longer exists: the camera no longer tries to fade it in. The log says how often
that happened, and how often of those the horse was removed on another thread than the camera's (we expect never: every
removal we found runs on the camera's thread; a count above 0 would tell us otherwise).

---

<a id="starlightworldchangefix"></a>

### The Light spell shines again after a door (`StarlightWorldChangeFix`, game bug)

[Issue #58](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/58), reported by Hexaae, thank you. On by
default (`StarlightWorldChangeFix=0` switches it off; installed when the game starts, then live).

**The problem.** A bug in the game's own code, not a slowdown. When you cast Starlight (or another Light spell) on
yourself, the old engine starts the effect and asks the new engine once, at the cast, to make the glow around you. A door,
a city gate or a fast travel to another world moves you into a new world: the glow travels with you, but its light no
longer shines there. The old engine still runs the spell and never asks again, so you walk on in the dark
until the spell ends. Casting it again does not help either: the game keeps the first cast's light as long as the new one
is not stronger, and that light already exists in the old engine. For Invisibility and Chameleon the game does ask again
when you arrive; the Light spell was left out. The cause is in the game's own code.

*Analogy:* a hotel guest asks the porter for a lamp when checking in. When the guest moves to another wing, the lamp
goes along but is no longer plugged in, and the desk still has "lamp delivered" in its book, so nobody brings a new one.

**What we did.** When you arrive in the new world, the game's old engine handles the "player has arrived" message. Right
after it, the DLL looks through your running effects the way the game's own Light code does, and for the Light effect that
holds your light it sends the new engine the same two messages the game itself sends when it makes that light again: take
the old glow away, make it new, with the spell's own strength. Nothing in the old engine changes.

**Other characters.** A summoned creature or a companion lit by a Light spell (say, Illuminate cast on it) lost its glow
the same way when it followed you through a door, also a bug in the game's own code. Such a character does not travel
with you: the game removes its body in the room you leave and makes a new one in the room you enter. The old engine still
runs the Light effect, but asks for the glow only when the effect starts, so the new body never gets one. The game does
ask again for Invisibility and Chameleon when a body is made; the Light spell was left out here as well. When the game
has made a new body for a character other than you, the DLL looks through that character's running effects the same way,
and when a Light effect holds its light it keeps the one message the game sends at the cast, make the glow with the
spell's own strength, and sends it as soon as the old engine has that character fully loaded: the same moment and the
same condition under which the game itself sends its glow messages, so the later "stop the glow" always comes after it.
If the spell ends before that, nothing is sent, as in the game. The new body has no glow yet, so there is nothing to take
away first. Before the new engine handles that message, the DLL checks that the body is there and of the kind the game's
own handler expects, as that handler would otherwise read it without looking; if not, nothing is done. The game's own
Light code could in principle meet the same gap from the other side, a Light effect that starts on a character while its
new body is still being set up; this has not been seen in play, but the DLL holds and sends that message in the same way.

**What changes.** Your Light spell keeps shining through doors, gates and fast travel for as long as it runs, with the
same glow and reach as when you cast it, and so does the glow of a summon or companion you lit that follows you. The log
counts each arrival with a Light effect running, and each new body that got its glow back (the first 20 such events are
also written as single lines).

---

<a id="starlightloadfix"></a>

### The Light spell stays lit after loading a save (`StarlightLoadFix`, game bug)

[Issue #58](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/58), reported by Hexaae, thank you. On by
default (`StarlightLoadFix=0` switches it off; installed when the game starts, then live).

**The problem.** A bug in the game's own code, not a slowdown. Load a save made while Starlight (or another Light spell)
was running on you: the glow is there for a moment, then fades out within a few seconds although the spell still runs.
The new engine keeps the glows of spells like this in a list per character, and a "stop" message takes a glow off the
list. If a stop arrives while the glow it is meant for is still being made (its look is still loading), the new engine
notes the stop and applies it to that glow as soon as it is made. That note never expires, and it is also made when no
glow is on its way at all. A save load does exactly that: the load first clears your glows, then the old engine, while
resetting your spells, sends a stop for the old Light glow. Nothing is left to stop, so the stop is noted, and the next
glow made is switched off: the loaded spell's own, a moment later.

*Analogy:* a delivery driver is told to cancel "the next lamp". The lamp ordered earlier was already taken away, so the
note waits in the van, and the next lamp anybody orders is cancelled at the door.

**What we did.** The DLL counts, for each character, the glows the new engine has been asked to make and has not finished
yet. When a stop has just been noted for later and no glow of the same kind of spell is on its way for that character,
the note is taken off again,
in the same way the game takes a note off when it applies it. A stop that finds a glow still removes it, and a stop that
overtakes a glow still being made still cancels it, as in the game. A glow that has not arrived after 30 seconds stops
counting (at a load it takes about a second).

**What changes.** Your Light spell keeps shining after a save is loaded, for as long as it runs, and casting it again
after the load (once it has run out, after a dispel, or while it still runs) lights you up as it should. The DLL drops such
stray stops for every character and every kind of spell look, not only Light at a load: a stray stop (one that finds
nothing and has no glow on its way) no longer switches off a later glow on any character either (for example after
another spell's effect ended while its look was already gone). A stop that finds its glow, or overtakes a glow still being
made, works as in the game. The log counts the stops that were not kept.

A spell's short flash on a character (the "hit shader", for example the flames of a fire shield at the cast) has the same
kind of note: when the flash ends, the old engine sends "stop this flash"; if the flash was already gone, the note waits
and could cut the next flash of that kind short (the note is seen in the log; a shortened flash was not caught on
screen). The DLL also counts the flashes on their way, by kind, and
takes such a note off when none of that kind is on its way.

---

<a id="ghostremainsfix"></a>

### A dead ghost's puddle is where its remains are (`GhostRemainsFix`, game bug, GitHub #116)

**What you saw.** Kill a ghost with an arrow. Where it comes to rest there is a rising green mist with sparks, and that
is where the "Search" prompt is. The flat green puddle, the thing that looks like the remains, lies about a metre to
the side, and aiming at it does nothing. Open the inventory and close it, and the puddle is under the mist. The same
happens without the mod (3 of 3 arrow kills in the plain game).

**Why.** At the moment of death the ghost's blueprint starts one effect, attached to the ghost: the mist, which is fed
all the time and so follows the body, and the puddle, which is drawn once. But at that moment the body is not at rest:
the hit pushes it back, and ghosts float about waist high, so it also drops to the ground. It lies still about a second
later; the puddle stays where it was put on the way. A kill without a hit (the console's) leaves it almost in place,
which is why it is easy to miss.

**What the fix does.** It watches for that one effect being made (the engine function every blueprint uses to attach an
effect runs through the fix, which looks only at the result and only keeps an effect named `NS_Ghost_DeadBody_01`).
For such an effect it reads its place a few times a second. Once the effect is 2.5 seconds old and has not moved for a
second, and that place is not the one it started at, it asks the engine to start the effect again from nothing
(`ReinitializeSystem`, a function the engine offers to blueprints): mist and puddle are made anew, at the remains. That
happens once per death. Remains that never moved, such as those you meet again after loading a save, are left alone.

**What was tried.** On ghosts with the puddle in the wrong place, one remedy each: the engine's `ResetSystem` and a
deactivate plus activate leave the old puddle and add a second one; hiding and showing the effect within one frame does
nothing; `ReinitializeSystem` leaves exactly one puddle, under the mist. With the fix, three arrow kills out of three
had the puddle under the mist three seconds after the death, looking the same as after an inventory visit.

**Limits.** The effect restarts visibly once, about three seconds after the death (the mist begins again). Nothing in
the game's code is changed; if the engine function, the effect's name or anything else it relies on is not found, the
fix does nothing and says so in the log (`[ghostfx]`). `GhostRemainsFix=0` switches it off, also while playing.

---

<a id="persuasion-subtitle"></a>

### The persuasion reaction line shown once (`PersuasionSubtitleFix`, game bug)

[Issue #57](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/57), reported by Hexaae, thank you. On by
default (`PersuasionSubtitleFix=0` switches it off; installed when the game starts, then live; it needs `NpcCreationPacing`,
which is on by default).

**The problem.** A display bug in the game, not a slowdown. While the persuasion wheel is open, the person's reaction
line appears twice, two copies on top of each other. The game's old engine hands the line to the subtitle used when people
talk outside a conversation whenever the dialogue window is hidden behind another menu, as it is behind the wheel; in the
original 2006 game that subtitle was the only text on screen. The remaster's persuasion screen added its own line under
the person's name, fed from the same subtitle, so both show it, and the outside subtitle sits partly behind the name. It
also happens without OblivionPerfFix.

*Analogy:* one announcement played on two loudspeakers at once, one of them half covered.

**What we did.** While the persuasion wheel is open and the game's own Subtitle Visibility option (Settings > Interface) is
on, the outside subtitle is told "hide" instead of "show"; the persuasion screen's own line, laid out with the name, stays.
With the option off the game already shows no subtitles, the persuasion screen included, and the DLL does nothing. Barter,
training, repair and spell menus are not touched.

**Why nothing else changes.** The line's text, timing and fade are the game's own, and the subtitle queue runs exactly as
before. The only difference is the hidden second copy.

**Our bug in 2.0.0.** 2.0.0 asked the wrong setting whether subtitles were on: an old-engine value in `Oblivion.ini`
(`bDialogueSubtitles`) that no options page of the remaster shows, instead of the Subtitle Visibility option. That hidden
line can be 0 or 1; where it was 0, 2.0.0 hid the reaction line, and its
`DialogueSubtitlesSettingFix` hid every dialogue line, even with subtitles on. The key now reads the in-game option, and
`DialogueSubtitlesSettingFix` is removed (its own section below).

---

### The map screen built as the map from the start (`MapOpenPageFirst`, on in 2.0.2)

**The problem.** The map, the local map and the quest log are one page of the menu, and that page remembers which of the three it
showed last. The game has two ways to open it. If the map or the quest log was the last page you looked at, it first says "you
are the map now" and then builds the menu. After any other page, for example the inventory, it builds the menu first and says it
afterwards. If the quest log was the part left in front, the menu is built on its Quests tab and turned to the map tab right
after, in the same frame: the key hints at the bottom are made again, your character's picture is asked for again, and the local
map's pictures are taken although nobody will see them. The first opening after starting the game is the same, with the local
map in front.

*Analogy:* laying the table for breakfast and being told, when it is done, that it is dinner.

**The fix.** The game already knows at that moment whether you asked for the map or the quest log. That answer travels along
with the order to show the menu, and the page is set just before the menu is built, with the game's own function and the value it
would set a moment later. One old message ("the quest log was in front"), which does nothing in the game's order because the quest log still is, is
left out, or it would turn the menu back for a moment. From there on it is the same order of steps the game itself uses on its other openings. When the
game then sets the page, it is already right and nothing happens. Opening the quest log is untouched, and so is the rare case in which
the game shows the menu but will not turn it to the map afterwards (for example a map key pressed while the menu is opening on
another page): the fix asks the same questions as the game first.

One more step keeps the map where the game puts it. The map is placed by a function that, while the map has never been drawn and
so has no size, hides it and keeps the place it should show; the map's next frame puts it there. In the game's order the page
is not shown before its turn, so every place asked for during the opening waits and the newest one is used. With the page set
early the map is drawn one frame sooner: the place left over from the last opening (or the map's corner, in a new game session)
waits, the right place comes a frame later and is put at once, and then the waiting old one would win. So while a place waits in
such an opening, a newer one waits too, in the same way the game's function does it, and the map opens centred as in the game's
order. `MapOpenPageFirst=1` switches it on (installed when the game starts, then live); 0 = the game's order.

---

### The map's title line (`MapTitleFix`, game bug, on in 2.0.2)

**The problem.** A display bug in the game, not a slowdown. The line at the top of the map names the area and the date. Open the map,
walk forward through the menu's tabs past the quest log to your character or inventory, close the menu there and open the map again: the line
then shows "The Colovian Highlands / Second Seed 12", text the page was designed with, until you open the map once more. The map, the local
map and the quest log are one page. It passes a new title on to the map only while the map is the part that shows, and it sends
a title only when the text changed. After such a walk the page still stands on the quest log when its title arrives; then it turns to the map,
and nobody sends the title again.

*Analogy:* a nameplate that is only updated when somebody is in the room. The visitor comes in a second later, and the old plate stays.

**The fix.** When the page turns from the quest log to a map, the title it already has is announced once more, in the way the game
announces a changed title. The page's own code does the rest. When you switch from the quest log to the map inside the open menu the
game sends the map's title by itself right after the switch, so the fix stays out of it. No text of ours, nothing else changes, and a changed map page of a UI mod gets
the same announcement. `MapTitleFix=1` switches it on (installed when the game starts, then live); 0 = the game's behaviour.

---

### An empty cloud layer stays empty (`CloudEmptyLayerFix`, off by default, not yet tested on an affected PC)

The game draws its clouds from two layers, each with a coverage between 0 and 1. In clear, cloudy, overcast, rainy, foggy and snowy
weather the second layer's coverage is 0. For each layer the shader works out `saturate((m - 1 + 1.5 * coverage) / (1.5 * coverage))`,
with m a texture value between 0 and 1. At a coverage of exactly +0 that is a negative number divided by zero, minus infinity, which
becomes 0: no cloud. But if the zero in the divisor has the other sign, which a graphics driver may choose because the shader is
compiled with "the sign of zero does not matter", or if the coverage is a tiny bit below 0, the result is a large positive number and
becomes 1: the empty layer is full, a veil over the whole sky. Which of the two happens on the affected PCs, if it is one of them, is
not known yet: the fix is made for both, but nobody with the flicker has tried it. The division is in the game's own shaders, and
another mod author reports the flicker on a clean install too. viktor2097 found the division and corrected it first, with changed
shaders in a ReShade add-on ([CloudCoverageFix](https://github.com/viktor2097/CloudCoverageFix), kernel0010 on Nexus).

This fix leaves the shaders alone and changes what they are given. All cloud passes (the sky and the clouds' shadow map) read the
coverage from one small block of numbers per material, and one engine function writes that block. Right after it has written the
clouds' block, and before the graphics card gets it, an empty second layer is written as coverage 0.000001 at an altitude far above the
clouds. The divisor is then a positive number whatever the driver does, and the layer's height shape is 0 everywhere, which alone makes
the layer 0: every point of the sky takes the same path as a point above or below the layer does in the unchanged game. So on a card
that already gets it right the picture should be the same (to be confirmed by a test).

Any coverage above 0 is left alone: a layer that fades in during a weather change starts with the game's own first value, and
thunderstorms and the Shivering Isles weathers keep theirs. In a storm the second layer's coverage depends on the distance from the
storm, so there the altitude is never touched; only a value below 0 (or no number at all) becomes 0. One weather is therefore not fully
covered: storm weathers, thunderstorms and the Shivering Isles' storms alike (the gloom storm has a storm and a coverage of exactly 0, so the
sky outside the storm itself still has the division by zero there), so there a driver that gives that zero the wrong sign would still show the veil. The fix does not help in storm weathers.

The clouds' material is recognised by a fingerprint of its parameter list and by the names of the parameters, not by fixed places, and
every other material passes after a few comparisons. A mod that brings its own cloud material, or a later game version with a changed
one, is not recognised: then nothing is changed, and the log says so once. It also says when the game's cloud material was found, and a
few times per session how often the coverage was above 0, exactly 0, below 0 or not a number, also for the cloud pattern in the sun's
light. It does not repair anything in that sunlight pattern. `CloudEmptyLayerFix=2` is for tests: a value below 0 becomes 0 and nothing
else, which tells the two causes apart.

`CloudEmptyLayerFix=1` switches it on. Start the game with 1 or 2: from 0 it needs a restart (the log says so); after that all three
values are live (a change shows when the game next writes the clouds' values); 0 = the game's behaviour.

---

### The persuasion wheel ready for every round (`PersuasionWheelResetFix`, game bug)

The bug is described on the [UESP wiki's Persuasion page](https://en.uesp.net/wiki/Oblivion:Persuasion) (Bugs), thank
you. On by default (`PersuasionWheelResetFix=0` switches it off; installed when the game starts, then live).

**The problem.** A display and control bug in the game, not a slowdown. In the persuasion minigame the four cones
(Admire, Boast, Coerce, Joke) sometimes stop turning and all show the same grey, with no likes or dislikes shown, although
it is not your first persuasion with that person. Picking each cone once still finishes the round, and leaving and
reopening the persuasion screen clears it until it happens again. It also happens without OblivionPerfFix. The cause:
after each round the game sends the wheel the data for the next one (the cones' shares and the most a pick can change the
disposition, which follows the current disposition), and the wheel is readied for a new round only when that data
changed. After a round that ends with the disposition where it started, or so close that the data comes out the same, nothing is
sent and the wheel stays as the finished round left it. This is common at high disposition, where a round moves the
disposition by very little, and at 0.

*Analogy:* a scoreboard that is only reset when the score changed, so after a drawn game it still shows the last match.

**What we did.** When the data for the next round is the same as the last, the game's own "it changed" path is taken
anyway, so the wheel is readied exactly as after any round that moved the disposition. When the data differs, nothing is
done.

**Why nothing else changes.** The data, the disposition, the rewards and the order of the cones are the game's own; the
only difference is that a round which left the disposition unchanged is followed by a normal wheel. Tested in two games
with the key switched live: with 0, rounds with unchanged data left the wheel stuck at low, middle and high disposition
(around 75-79) and at the lowest value our test character reached; with 1 every such round was followed by a normal
wheel, and ordinary rounds and reopened persuasion screens looked and played the same with 0 and 1.

---

### No crash after an arrest's jail transfer (`PairedRefLoadedGuard`; our bug since 1.3.0-beta)

[Issue #65](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/65), reported by pablo-frk, who also found
that `CreatePreload=0` avoided it, thank you. On by default (`PairedRefLoadedGuard=0` switches it
off; installed when the game starts).

**The problem.** A crash, not a slowdown. The remaster runs two engines side by side: the 2006 game's old engine (the
world's rules) and Unreal (what you see). Each object of a place exists in both, joined by a small record. When Unreal
unloads a place's object it sends the old engine an "unloaded" note, and the old engine marks its object. If the old
engine had already let go of that object, the record points nowhere and the game's code writes through it: the game
closes. Most of the game's similar notes check for this; this one does not. It needs Unreal to be a few frames behind the
old engine at the moment a place is torn down. Our `CreatePreload` holds a character back while its files load, and while
it waits the old engine most likely runs ahead (up to the frames `PacingMaxLagFrames` allows): right after a jail
transfer, the first time the jail's people are loaded, that was often enough to crash (9 of 17 arrests for the reporter;
not once in 11 tries with `CreatePreload=0`). So this is our bug, since 1.3.0-beta, at a check the game's own code lacks.

*Analogy:* a delivery note for a parcel whose addressee has already moved out, and the courier tries to hand it over
anyway.

Two more of these level notes read the record the same way without a check, and the same moment can reach them: Unreal's
"this placed object has finished loading" note and its "a door teleport happened" note. So do a few of the old engine's
pairing actions (docking, knock-down states, special idles), which look up the object's Unreal side through the record.
No crash in any of them has been reported; the fix covers them too.

**What we did.** The "unloaded" note's one read of the old engine's object goes through a few bytes of ours that return the
object as before, or, when the record points nowhere, a spare block of our own memory for the note's one write. The
"finished loading" note gets the same few bytes with an empty block of ours: the note finds nothing to do and ends where
it ends for an object that has nothing to update. The pairing actions get the same empty block: they find no Unreal side
for the object and take their own "not found" path, which they already have for an object without one. The door note's
read (and the docking action's read of its second object) is replaced by the same read followed by a check: when the
record points nowhere, the step ends where it ends when the game finds the record already cut (for docking: its own "not
found" path), so no teleport or docking is started for an object the old engine has already let go of. Each skip is
counted in the log (`[pairedref]`, one number per place).

**Why nothing else changes.** With the old engine's object present, every one of these steps runs exactly as before. With
it gone from the record, the game would have crashed; with the fix the "unloaded" object keeps its mark, as after the
game's own releases of a loaded object (which we saw the game do on its own in our tests), and the other steps do nothing,
which is what the game's other notes and actions do when they find the record empty or the object's Unreal side missing.


---

### No crash when a command arrives for a character that is gone (`GoneObjectCommandGuard`; game bug)

[Issue #67](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/67) and
[issue #83](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/83), reported by Gobzyara with four crash
reports, thank you. On by default (`GoneObjectCommandGuard=0` switches it off; installed when the game starts).

**The problem.** A crash, not a slowdown: the game closed in the open world, twice within a quarter of an hour. The old
engine (the 2006 game's rules) sends the Unreal side (what you see) short commands about a character, for example "load
this character's files ahead of time, it is this far from you". Such a command waits in a queue and runs a moment later.
If the character's Unreal object is gone by then (it was unloaded or removed in between), the command's code turns the
missing object into an empty pointer and then asks that empty pointer which world it belongs to, without checking it
first: the game closes. The code already handles a character that has no world (it then does nothing); it only lacks the
check for no character at all. That missing check is the game's. Our character pacing (`NpcCreationPacing`,
`CreatePreload`) lets some of the old engine's work wait a little while the Unreal side goes on, which may make that moment
more frequent; we have not seen the crash ourselves.

*Analogy:* a note to call someone back, found after they have moved away, and the caller dials the empty line anyway.

A search of the game's code for the same pattern found fourteen more commands about characters with the same missing
check: handing back a character's cached inventory items, removing a magic hit effect, hiding a subtitle, and eleven that
use the missing object at once (a drawn weapon, the quiver, ammo, the current spell, actor values, movement figures, a
knock-down explosion, a texture effect, curing diseases after a load, a reset after a load, and the list of characters
fighting you). Two more (the fall timer and body parts) check for a missing object but would crash the same way for an
object of an unexpected type. A second pass followed every remaining command of this kind along each of its paths and
found 24 more that use the missing object on every path, a little later in their work (a shield bash, two kinds of trap,
attack reach, the source of a knock-down explosion, actor values, the ground's material, vampirism, closing a
spell-effect menu, an arrow, animation changes, a ghost state, emotions, where a character looks, a character's life
state, a door teleport and its follow-up, stopping a spell, answers to a shield bash and to a spell cast, a reversed idle,
clairvoyance, and one more without a name), and one more of the unexpected-type kind (disabling controls). The door
teleport uses the character only in its last step, the teleport itself (one path hands that step to the follow-up, which
first lets the old engine go on again and afterwards removes itself), so both are checked only right before that step.
No crash in any of them has been reported; the fix covers them too. Other commands about menus and a few other kinds of
objects have not been checked yet; we add them as they are checked.

**What we did.** In three of the commands (and in the reported one), the one call that would read through the empty
pointer goes to a few bytes of ours first. If the object is there, they continue straight into the game's own code, exactly
as before. If it is not, they answer "no world" (for the subtitle: "not shown") without reading anything, and the command
takes the exit it already takes in that case, so it does nothing. In the others, the few instructions right after
the check of the object's type move into a few bytes of ours: if the object is there, those same instructions run and the
command goes on in the game's own code; if it is not, the command returns at once to where it was called from, restoring
everything it had saved on entry (worked out from the game's own records of how each command sets up its work space). At
that point the command has only looked up its object, so returning does nothing else. (In a few, those instructions
refer to a place by its distance from themselves, a call or a short jump; ours refer to the same place from their new
spot. Where the instructions right after the check cannot move, the few bytes sit a little later, at a point every way
to the crash passes; there the command has not used the object yet. In the door teleport and its follow-up the check
sits right before the teleport itself; the follow-up then goes on with the rest of its own work, letting the old engine
go on and removing itself, as it does after a teleport.) Each such skip is counted in the log
(`[gonecmd]`, one number per command). Found by byte pattern; a command whose code differs (after a game update, or another
mod's hook there) is left as it is and named in the log, and the others are still covered.

**Why nothing else changes.** For a character that exists, every command runs exactly as before. For one that is gone, the
game would have crashed; with the fix the command does nothing.


---

### No rare crash when the old engine's work lists change (`TaskMapReadGuard`; game bug)

On by default (`TaskMapReadGuard=0` switches it off; installed when the game starts).

**The problem.** A crash, not a slowdown, and a very rare one: we saw it once in our own test runs, never in play. The
game's old engine keeps queued work, such as the files its loading thread ("BSTaskManagerThread") still has to load, in
lists that several threads change at once without stopping each other. When an entry is taken off a list (for example
because the place a load was for is unloaded before it ran), it is first marked as "being removed" and then recycled at
once: a field that held the work is reused for the engine's own housekeeping. The threads that read these lists (the
loading thread among them) read that field first and looked at the mark only afterwards. If the removal happened in
between, the reader took the housekeeping pointer for a piece of work and the game closed. This is the game's own code;
it can happen without OblivionPerfFix. Places being unloaded while loads are pending make it a little more likely, and
the game does that whenever you travel.

*Analogy:* reading the address off a parcel and only then noticing the "returned to sender" sticker, after the label has
already been replaced.

**What we did.** At every place where the old engine copies an entry's work out of such a list (walking the list, and
looking one entry up), it now reads the work, then the mark. If the entry is being removed it skips the copy and does what
the game's code already does a moment later in that case: a walk reads the list again, a lookup reports the entry as gone,
with the caller's result left exactly as for an entry that is not there. A thread that replaces an entry's work also
checks the mark first and leaves an entry that is being removed alone (its work is about to be dropped anyway). Each skip
is counted in the log (`[taskguard]`). The same list code exists a second time for lists with shorter keys; it gets the
same checks.

**Why nothing else changes.** When the entry is not being removed (all but a vanishingly rare moment), the copy or the
replacement is made exactly as before, by the game's own code. When it is, the game would have treated the entry as gone
anyway; it now does so without first taking the wrong pointer.

---

### PlayStation 4 controller over Bluetooth (`PadBluetoothFix`; game bug)

On by default (`PadBluetoothFix=0` switches it off; installed when the game starts).

**The problem.** A DualShock 4 connected over Bluetooth did nothing in the game, also without this mod: no menu, no
movement. The same controller on a cable works, with PlayStation button prompts. The game does not use Windows' generic controller support for
PlayStation controllers; it reads them through Sony's own controller library, built into the game. Before that library
uses a controller, it asks how it is connected, from the list of reports the controller says it supports. A DualShock 4
on Bluetooth lists a report a wired one does not have, and for that answer the library gives up on the controller. (The
library holds some unfinished Bluetooth code for the DualShock 4 behind that check; it could not have worked either,
because Windows describes a Bluetooth DualShock 4's reports with other lengths than the library expects.) Steam Input
can make the controller work, but then the game sees an Xbox controller and shows Xbox prompts.

**The fix.** The library is shown a Bluetooth DualShock 4 exactly as a wired one, so its tested wired path runs
unchanged. The controller sends the same data over Bluetooth as on a cable, only packed differently: each Bluetooth
report starts two bytes later and ends with a checksum. The fix sits between the library and Windows for this one
controller: it answers the library's questions as a wired controller would (report lengths, the report list, the
version), unpacks each Bluetooth report into the wired layout after checking its checksum, reads the motion-sensor
calibration from the Bluetooth report that carries it (the same values, some in another order) and sends rumble and
light-bar commands in the Bluetooth form with their checksum. The layouts are the controller's public protocol; the
Bluetooth header and checksums are the ones Sony's library itself uses in its Bluetooth code. The one wired-only set-up
command the library sends at start is not passed on to a Bluetooth controller (sent in Bluetooth form it made a
DualShock 4 drop its connection); the library only needs the call to succeed, so it is answered as done.

**What it leaves alone.** Every other device goes through untouched: Xbox and other controllers keep their own buttons
and prompts, wired PlayStation controllers use the library as before, and a PlayStation 5 DualSense over Bluetooth is
left to the library's own Bluetooth support for it. The log says which controller it found (`[padbt]`).

---

<a id="dialogue-subtitles-setting"></a>

### `DialogueSubtitlesSettingFix` removed (our bug in 2.0.0)

2.0.0 had a key that was meant to make the dialogue window follow the "Dialogue Subtitles" option. The premise was wrong:
the remaster's subtitle option is Settings > Interface > Subtitle Visibility, and the game already follows it everywhere
(the dialogue window, the persuasion screen, the subtitle outside conversations). The key read a different, hidden value
(`bDialogueSubtitles` in the old engine's `Oblivion.ini`, on no options page), and where that value was 0 it hid every
dialogue line even with subtitles on ([issue #57](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/57),
reported by Hexaae, thank you). The key is gone: an `.ini` that still has `DialogueSubtitlesSettingFix` gets one `[dlgsub]`
line in the log saying it is ignored, and nothing is installed.

---

<a id="bow-sneak-1x"></a>

### Bow sneak attacks hit once, with the bow's multiplier (`BowSneakAttackFix`, game bug)

[Evidence](research.md#bow-sneak-1x).

**The problem.** A bug in the game's own code that changes damage. When your arrow lands, both of the game's engines check the hit. The new engine looks up your bow's sneak multiplier (2x, or 3x at higher Sneak) and sends the hit to the old engine, which deals the damage and shows "Sneak attack for 2X damage". But the old engine also runs its own arrow-impact code, and that code always uses 1x. Whichever engine notices the hit first wins: often it is the old one, so the shot says "Sneak attack for 1X damage" and does 1x. When both notice the same arrow, the target is hit twice (1x, then 2x a few milliseconds later). In one measured session of 23 sneak shots, 10 did 2x, 9 did 1x and 4 hit twice.

*Analogy:* two cashiers ring up the same customer. One knows about today's discount, the other never does, and whoever gets there first sets the price; sometimes both charge.

**What we did.** Both hits pass through two calls in the old engine's code, which the DLL sends through small wrappers (found by their code and checked). Each of your arrows now hits once: the second hit of the same arrow on the same target within a quarter of a second is not made (the two hits come a few milliseconds apart). When the old engine's own impact is the first, it uses the multiplier the new engine worked out for your last arrow hit instead of 1x (with a bow that only changes with your Sneak skill). Until your first arrow hit in a session there is no such value yet, and that hit keeps the old engine's 1x, as in the stock game. Hits by other characters are unchanged.

**What changes.** Damage, back to what the game intends: a sneak shot with a bow does your sneak multiplier, once. Checked in play by the contributor (pull request #35): every sneak shot hit once, at the bow's multiplier. On by default since 1.2.4, in the ini's "Game bug fixes"; `BowSneakAttackFix=0` brings back the stock game's damage (start-up, then live). Pull request #35 by Mishu117. Nothing you see changes apart from the damage and the "Sneak attack for ..." message.

---

<a id="stuckeffectlookfix"></a>

### Torches and footsteps heard from where they are (`WorldSoundPositionFix`, game bug)

**The problem.** A bug in the game's own sound data (issue #52). When an NPC lights a torch, you hear it at full volume in
both ears, no matter where the NPC is: the game creates NPCs well ahead of you, so you often hear a guard light a torch
100 m or more away, before you can see anyone, and louder than your own torch. A few other sounds have half of the same
problem: deer, daedra-spider and ogre footsteps and eleven dungeon traps get quieter with distance as they should, but
always sound as if they were straight in front of you. The game's sounds are set up in Wwise (the audio engine the game
uses) as a tree: each sound inherits "where it is and how it fades" from the group above it, or overrides it. For these
15 entries the override says "no 3D sound"; for the NPC torch it also switches off the fade with distance, although a
20 m fade is attached to it. The player's own torch in third person, every other torch sound and the sounds around them
are set up as 3D sounds; we read all of the game's 136,707 sound files to find the entries that differ.

*Analogy:* one loudspeaker in a concert hall that someone wired straight into the headphones.

**What we did.** The game hands each sound file to Wwise when it loads it. Just before Wwise reads it, the DLL looks for
the 15 listed entries and, only if each one is exactly as the game ships it, switches 3D sound on for it, as for the
sounds around it (for the NPC torch also its own 20 m fade). The files on disk are not changed.

**What changes.** An NPC lighting a torch is heard from where the torch is and fades out within 20 m; the footsteps and
traps come from their side and fade as before. Nothing else: every other sound, voices and your own sounds are as in the
game. On by default since 1.6.0; in the ini's "Game bug fixes" as `WorldSoundPositionFix` (takes a restart). Reported by
Hexaae (issue #52), thank you.

---

<a id="swimsoundpositionfix"></a>

### Other swimming characters heard from where they are (`SwimSoundPositionFix`, game bug)

**The problem.** A bug in the game's own sound data, found while looking into issue #64 (the animal splash reported there is
not reproduced yet and stays open). When another character swims, you hear their strokes in
both ears at the same loudness wherever they are: a guard swimming 50 or 100 m away sounds as if he swam beside you. The
swim sound has two versions in the game's data: yours (played "in your head", like your own breathing) and a
third-person one that comes from the swimmer and fades out over 40 m. Which one plays is chosen by a setting the game
gives only to you (first or third person, with the camera). Everyone else has no such setting, so the sound engine takes
the fall-back, and for this one sound the fall-back is your version. The six other sounds that make the same choice
(torches, footsteps) fall back to the third-person version.

*Analogy:* a radio set to "headphones" unless told otherwise, and only you ever tell it.

**What we did.** In the same place as `WorldSoundPositionFix` (just before the sound engine reads a sound file), the DLL
finds the four entries of the swim sound that make this choice and, only if each one is exactly as the game ships it,
changes its fall-back to the third-person version. The files on disk are not changed.

**What changes.** Other swimming characters are heard from where they are and fade out over 40 m (in our test: as loud as before at
3 m, a fifth or less at 25 m, silent at 50 and 100 m, where the game played them at full loudness). Your own swimming sounds as
before in first and third person, also right after loading a save made in third person (the game tells the sound engine
which version is yours; checked in our tests); no other sound changes. On by default; in the ini's "Game bug fixes" as `SwimSoundPositionFix` (takes a restart). Thanks to Hexaae, who reported the
sounds in your ears (issue #52), and to luisAzcuaga for the sound-bank investigation of #64.

---

<a id="watervolumedrygroundfix"></a>

### No swimming on grass, no splash on a dry road (`WaterVolumeDryGroundFix`, game bug)

This fix comes from pull request #75 by luisAzcuaga (the cause, the survey of Tamriel's water boxes, the design and the
code of the first rule), adopted with changes after our reviews and our own repro; Hexaae found the Skingrad place
(issue #64). We added a second rule for a place at sea level.

**The problem.** The remaster keeps two separate things for water. What you see is drawn by water actors (a lake, a
river, the sea), each with its own collision shape. What the gameplay uses is an invisible box, a "water volume". Every
movement step the game measures how deep the character's body reaches into the water box it is in; above zero it posts
a water splash when the character moves fast enough, and deeper it switches to swimming. In most places the box is
fitted to the drawn water. In a few it is not:
- By the lake east of the Imperial City the box reaches far south of the lake, over a meadow about 100 units lower than
  the lake's surface. After a fall onto it the character swims on the grass there.
- North-west of Skingrad the pond's box covers its whole map cell, and the road beside the town wall and the one east
  of the pond lie a little lower than the pond's surface. Nobody swims there, but a jump ends with the player's own
  water splash, and a ridden horse splashes on the dry road.
- On the shore road from Water's Edge towards the Wayshrine of Stendarr the sea's box (its top is the sea's level) lies
  a few units above the ground on a stretch of about 75 units where no water is drawn. A galloping horse's body dips
  into it by a hair, and each such frame posts a splash.

All three happen without OblivionPerfFix.

*Analogy:* a "wet floor" sign that covers the whole hall, not just the puddle.

**What the fix does.** When a character moves, the engine asks each water box it touches "is this character inside
you?" through one function that all box types share, and the answer decides which box's water the character is in. The
fix puts a check behind the game's answer, for characters only (the player, people, creatures, horses). A "yes" becomes
a "no" when one of two things holds:
1. the box belongs to a pond or lake above sea level and nothing the character touches belongs to drawn water (in a real
   lake the character's body overlaps the lake's own collision shape; on the meadow and the road only the box);
2. the box is the sea's (its top is at sea level: the sea, Lake Rumare and the rivers), the character is walking on firm
   ground, and the lowest point of its body is less than 2 units (about 2 cm) under the box's top. This is the depth the
   game itself measures for the splash. On the grass by Water's Edge and on the road to the wayshrine a horse's body
   dipped up to 1.9 units into the box with no water drawn there; at the Sideways Cave shore, where water is drawn, the
   splashes came at 2.2 units and more. A test for the drawn water's collision, as in 1., does not tell these apart
   there: the river's collision shape reaches over the dry bank too.
Then the character is not in water: it walks, and no splash is posted. The game's other water reading, the distance
down to the nearest water box, is not changed: Water Walking and the master acrobat's jump off water read it as before.

**Footsteps (added after 2.0.1, from Hexaae's report).** That other reading has a third reader we missed in 2.0.1: the
footstep's surface, which picks both its sound and the small effect at the foot. For each step the game asks which surface the foot is on, and it answers "water" if the character is in
water, or if the player's feet are less than 3 units above a water box (or already inside one), before it looks at the
ground itself. On the dips of Skingrad's pond road the feet are inside the box while the body's centre is above it, so
2.0.1's rule did not apply and the steps sounded like wading. Now, for that question only, a "water" that came from the
distance reading becomes "no" when every water box the character's body touches is dry ground for it by rule 1 or 2
above; the game then takes the ground's own sound and foot effect (the same surface answer picks both). Each of
those boxes must act on contact, as the road's box and the sea's do (for those the game's own test already looks at the
feet); otherwise the game's answer stays. The check runs when the step is played, after the move. In drawn water
the character is in the water box for the game, which the footstep asks first, so wading and swimming sound as before. A
few steps remain where the box's top lies in the 2-unit gap the game keeps between a walking body and the ground: there
the body touches no box at all, and a thin film of real water at a lake's edge looks the same, so the game's answer is
kept. At a gentle sea-level shore, in water thinner than 2 units, the steps take the ground's sound as well (as the
splash, it comes a step further in). In our walk along the road 17 of about 45 steps sounded like water with and without
2.0.1, and 2-3 with this.

**What else changes, and what does not.** The game's own code still runs first, and every case the check does not
recognise keeps the game's answer: a swimming, diving, jumping or falling character, a walking character deeper than 2
units in the sea's box or on the shore of an inland lake, anything
that is not a character (arrows, spells, objects), volumes that are not water, and every other world (towns behind
walls, interiors, the planes of Oblivion, the Shivering Isles). In our tests the player swam and dived to the bottom of
the deepest inland lake and of the lake by the Imperial City, fell into that lake, and rode and walked from the meadow
into it and out; a horse, a mud crab, slaughterfish and a swimming NPC in that lake, the ford at Water's Edge, jumps on
the road there and gallops along the shores at Water's Edge, Leyawiin, the Imperial City Waterfront, Sideways Cave and
Anvil's bay gave the same splashes and swimming as without the fix where the horse was in the water. Water Walking was
not tested in the game (our runs could not switch it on, with or without the fix); from the code it reads the
character's "in water" state, which the fix leaves as the game's over real water. Not identical to the stock game on
purpose: in the places where a box covers dry ground, and at the very edge of sea-level water, where less than 2 units
of a walking character's body are in it (no splash there; it comes a step further in). The log counts the changed
answers per rule (`[drywater]`). In the ini's "Game bug fixes" as `WaterVolumeDryGroundFix` (installed when the game
starts if on, then switchable live); with 0 the game's answers are passed on again. Thanks to luisAzcuaga for the
analysis and the pull request, and to Hexaae for the report.

---

<a id="arrowhitsoundfix"></a>

### Other characters' arrow hits heard once, where they hit (`ArrowHitSoundFix`, game bug)

**The problem.** A bug in the game's code (issue #52). When an arrow hits someone, two parts of the game play the hit's
thud. The arrow's own hit code plays it on the arrow, where it hit, with the right sound for what it hit. The shooter's "I hit something" code plays the same sound on the shooter's weapon. That second part is the one
that makes a sword's hit sound, and for a sword it is right: the sword is at the victim. A bow is in the shooter's hands,
10 to 30 m or more from where the arrow lands. The game runs both of its engines on each arrow hit, and each that
registers the hit runs the shooter's code once, so a hit is heard at the shooter once or twice, and at the target once
or not at all. A hunter near you shooting a deer 100 m away sounds like a full-volume hit right next to you; a hunter far
away and a deer close by sound almost silent. This is the "sometimes very loud, sometimes not" arrow hit.

*Analogy:* a referee who blows the whistle where the foul happened, and an assistant who blows another whistle from the
bench, sometimes twice.

**What we did.** When the shooter's code is about to play the hit on the bow, the DLL checks whether that arrow hit's
sound is already playing on the arrow. If it is, the bow's copy is left out. If not, the sound is played on the arrow
instead, set up exactly as the arrow's own hit code sets it up (the same sound, chosen for what was hit), and when the
arrow's own code then comes to play it, it is not played a second time. If the arrow is gone or the sound cannot be played
on it, the bow's plays as in the game, so a hit is never silent. Sword hits, spells and anything else are not touched.

**What changes.** Another character's arrow hit is heard once, where the arrow hits, like a sword's hit: it fades with
distance from the hit, not from the shooter. Your own arrows are unchanged (you keep hearing your hits as the game makes
them). On by default since 1.6.0; in the ini's "Game bug fixes" as `ArrowHitSoundFix` (installed at start-up,
then switchable live).

---
<a id="sceneclockcarry"></a>

### Doors, gates and levers keep working on a very long save (`SceneClockCarry`, game bug)

**The problem.** A bug in the game's own old engine (issue #66, reported by Shevvv; it also happens without this mod).
On a character with a very long life in the world (roughly 210 to 500 hours of play), a door opens or closes once and then
ignores every further activation until the next loading screen. Gates, levers, traps and other moving parts of the world
that the old engine runs stop responding the same way. Capping the frame rate at 30 hides it, because longer frames still
move the clock (see below).

**Why.** The old engine keeps one world clock, a number with only about seven digits of precision (a 32-bit float) that is
saved with the game and keeps counting up. The Unreal side animates the door, but the old engine times those animations
on this clock: it decides when an opening or closing counts as finished and so when the next activation is accepted. Once
the clock has passed about 146 hours (a long life of play), the step between two neighbouring numbers is larger than what
one short frame adds, so the addition rounds to nothing and the clock stands still at any frame rate above about 32 fps; a
door's animation then never finishes, and the game refuses the next activation while it is "still opening". From about
73 hours of clock on the clock already runs a quarter too fast.

*Analogy:* a stopwatch that shows the time in a few digits: once it reads a very large number, a fraction of a second no
longer changes the last digit, so it seems to stop.

**What we did.** From 36 hours of clock on, the DLL keeps the clock in a second, more precise number beside the game's
and adds each frame's time to that, then hands the game the nearest value it can store. Below 36 hours of clock (roughly the first
50 to 125 hours of play) the game's own addition runs, unchanged, bit for bit. The clock is saved and loaded in the same format as
before, so the save format is unchanged (a save made with the fix loads normally without it), and the key can be switched off at any time. Found by byte pattern
(two places that add to one clock, which the game's save and load code must also touch); if the code differs after a
game update it stays off and says so in the log.

**What changes.** On a very long save the clock moves again at the speed the game means, and doors, gates, levers and
traps respond again. Nothing changes below 36 hours of clock. The game stores the clock as a 32-bit number, so on the
very longest characters it still moves in steps (an eighth of a second from about 291 hours of clock, a quarter second
from about 583): a door or trap sequence may then be recognised as finished up to one step late, where without the fix
it never finishes. The door's motion on screen is drawn by the Unreal side and is not affected. In the ini's "Game bug
fixes" as `SceneClockCarry` (installed when the game starts, then switchable live).

---
### Chameleon and Invisibility together no longer leave you invisible (`SwitchLookRestoreFix`, game bug)

**The problem.** A bug in the game's own effect code (issue #48, reported with a save-free repro by luisAzcuaga; it also
happens without this mod). When a Chameleon and an Invisibility effect overlap on a character (in either order, for
example a Chameleon potion while an Invisibility spell is still on) and both have ended, the character keeps the
Chameleon look, nearly invisible, until the next load. A smaller relative, not visible in our tests: after any single
Chameleon or Invisibility the clean-up gives a few meshes the materials of their first-person copy (or the reverse),
because it keeps one list of "what was there before" per mesh name, and the first- and third-person meshes share a name.

**Why.** These two effects replace every material of the character's meshes and keep what was there before so they can
put it back at the end. The second effect, starting while the first is still on, takes its own "before" picture of a
character that already wears the first effect's look, and that is what the last clean-up puts back.

*Analogy:* two decorators each photograph the room before covering it; the second photographs the first one's dust
sheets, and at the end puts the dust sheets back as "the original".

**What we did.** The DLL watches the game's own calls that put such a material on a mesh slot and take it off again
(found by name, checked by their code; only calls from the game's status-effect component). For each slot it remembers
what was there before that component's first change. When a clean-up is about to put back a material one of these
effects itself put on, or another mesh's material of the same slot, the remembered material of that slot is put back
instead: the same single call the game makes when the effects do not overlap. A material the game made for one character
(not one from the game's files) is kept from Unreal's memory clean-up until it has been put back, since the game's own list
no longer holds it after the second effect starts (at most 256 at once; released as soon as it is back, the slot shows
something else, the fix is switched off, or the character, its area or the whole world is being unloaded: checked every
16 frames and again just before each of Unreal's clean-ups, so that a held material does not keep an area being unloaded
in memory past the clean-up meant to free it; the game itself keeps its world at the main menu, and what is held stays with
it there).

**What changes.** The leftover look after an overlap. One effect alone, a re-cast of the same spell and effects that do
not overlap end as before, with one exception: a piece worn in first and third person now gets its own material back
instead of the other copy's (the smaller relative above; no visible change in our tests). The shimmer while an effect is
on and its fade are the game's own. Per frame only a check while a material is held.

The same clean-up also gets three render settings of the meshes wrong after every such effect, even a single one: it
makes every solid piece visible to ray tracing (so the first-person weapon and shield, which the game keeps out of ray
tracing, show up in it afterwards), and it leaves custom depth and dithering on, because the effect switches those on
before it notes what they were. The DLL also watches the game's own calls that set these three (again by name and code,
only from the status-effect component): when an effect starts on a piece that shows no effect yet, it notes the three
settings as they were, and when the clean-up writes them back it puts those values back instead. After an effect's own
start, custom depth and dithering get their earlier value (the game's clean-up would write the effect's own value over
anything set meanwhile anyway); a repeat clean-up (the same spell cast again, whose start does not set them) and ray
tracing put the earlier value back only while the piece still shows what the clean-up or the effect last set, and ray
tracing only while it is seen from the same view and attached to the same mesh (the game moves a held weapon between the
first- and third-person body itself); otherwise the game's own value is written, and when the view changed between two
overlapping effects all three are left to the game. The game also switches dithering on some third-person pieces by itself (not part of the effect),
so after overlapping effects a few pieces can still show dithering at a given moment; that is the game's own state.
After an Invisibility the game itself also leaves a "custom depth" flag (and dithering) switched on the character's pieces; the fix clears that custom-depth leftover as well, while a few pieces can still show the game's own dithering.

Quitting to the main menu (then starting a new game, which keeps the character) or loading a save while a Chameleon or
Invisibility is on ends the effect without its clean-up: in our tests 17 of the player's 38 material slots kept the
effect's materials (still so a minute later), with custom depth and dithering on a few pieces. The DLL looks every 16
frames at each status-effect component it holds remembered materials or settings for; once the component is neither
starting nor fading an effect and the character lists no running effect of these kinds, three looks in a row and for at
least a second, it puts back the remembered materials on slots
that still show the instance that effect put there, and the remembered settings that still show the effect's value:
what the component's own clean-up would have written. Anything that changed since is left as the game has it. In the
ini's "Game bug fixes" as `SwitchLookRestoreFix` (installed when the game starts, then switchable live; needs
`NpcCreationPacing`).

---
### A spell's look no longer stays on your weapons (`StuckEffectLookFix`, game bug)

**The problem.** A bug in the game's own effect code (issue #48). When an effect with a look hits a character (fire,
frost, shock, a drain, the red of an enchanted weapon's hit), the game colours everything the character carries: body,
armour, shield, weapons, bow, staff, quiver and arrows. When the effect ends, its clean-up takes the colour off the body,
the armour and the shield, but skips the weapons. So your sword, bow, staff or quiver keeps the colour of the last such
effect until you equip it again (fast travel or a cell change do not help, because the same weapon stays in your
hands). The same happens to a rider who gets off a horse while the horse's effect is still on: the horse's
clean-up no longer reaches the rider, who keeps the horse's colour.

*Analogy:* a decorator who paints the room and the furniture but, when told to strip it, only does the walls.

**What we did.** The DLL watches the game's own calls that put such a colour on a mesh or take it off (found by name,
checked by their code), and remembers for each mesh which effect put it there and what was there before. Once a frame,
a mesh that still shows the colour of an effect whose clean-up has already run has that colour taken off. If a look
underneath is still on and would still be put on that mesh now (an effect of the weapon itself, or of the character or
horse it is attached to at that moment), that look is shown instead; a rider who has got off never gets the horse's
colour back this way.

**What changes.** Only the leftover colour: nothing is done while an effect is still on (including its fade-out), and
nothing to a colour any other part of the game put there. It also keeps out of the way while a
character, its weapons or the place they are in are being unloaded: a mesh that is going away is left alone, and one
that is no longer part of the world gets only its own setting changed, for the game to use when it shows the mesh again.
On by default since 1.6.0; in the ini's "Game
bug fixes" as `StuckEffectLookFix` (start-up, then live). Other stuck looks reported by players (Chameleon or
Invisibility that stays, a colour stuck on the body) come from other paths of the same code and are not changed by this
fix yet.

---

<a id="effectshaderafterloadfix"></a>

### A spell flash's look no longer stays on you after loading a save (`EffectShaderAfterLoadFix`, game bug)

On by default (`EffectShaderAfterLoadFix=0` switches it off; installed when the game starts, then switched live).

**The problem.** A bug in the game's old engine. Some places play a short magic flash on you from a script: the blue
lightning of the Mages Guild portals at the Arcane University and of the Frostcrag Spire travel pad, or the flash of fire
when you take an Oblivion gate's sigil stone. The flash plays for about a second and fades out, but the game keeps an
invisible note of it for ever, and that note is written into every save you make afterwards. When such a save is loaded,
the game starts the flash's look again from that note, but the part of its code that would end the look only does so
while the flash is still playing (its first second and a half). So the lightning (or fire) stays on your character, and
every later save carries it on. This happens without the mod too.

*Analogy:* a stage light that is switched off by a timer, but only if the timer is running; after a power cut the light
comes back on and the timer does not.

**What we did.** When a save is loaded and the game is about to start such a look again, the DLL checks the note: a
flash that belongs to no spell, whose shader the game itself treats as one that ends, and whose time had already run
out before the save, is not started again; the game's note is marked as already ended, as play had left it.
Everything else (a running spell's look, a flash saved while it was still playing, looks that are meant to stay) is
started as before.

**What changes.** Saves that already carry a stuck flash load without its look; the game's unseen note of the flash
stays in the save as before, only its look is not started again. Nothing changes in play: the portal, sigil stone and
spell flashes look as before, and a new flash of the same kind after such a load plays and ends as usual. Only a note the
game itself would write into a save is looked at. In the ini's "Game bug fixes" as `EffectShaderAfterLoadFix` (installed at start-up, then
switchable live).

---

<a id="weaponcamerastatefix"></a>

### The horse camera no longer stays too close after a load (`WeaponCameraStateFix`, game bug)

**The problem.** The third-person camera has a small state machine of its own: standing, sneaking, swimming, weapon out,
aiming a bow, on a horse, in dialogue, and so on, each with its own distance and height. It changes state when it sees
what your character does. The "weapon out" state is left only when the camera sees you put the weapon away (or sprint,
sneak or aim a bow), and the horse view can only be reached from the plain standing state. The camera and its state
machine are made once per game session and are kept through save loads. A save, though, loads you with the weapon
already away, without the putting-away the camera waits for (we reproduced this without the mod: weapon drawn on foot,
then a save made on horseback loaded, and the camera was still in its "weapon out" state on the horse). So if the camera was in its "weapon out" state when you loaded (for
example right after a bow fight), it stays there: on foot that state has the same distance as standing, so nothing shows,
but on a horse the view keeps the on-foot distance, about half the usual one and higher. Reloading or getting off and on
again does not change it; drawing and putting away a weapon on foot does.

*Analogy:* a doorman who lets you back in only after he has seen you leave; if you come in by another door, he keeps you
on the list of people outside.

**What we did.** A few times a second the DLL reads the camera's current state and your character's state, found by their
names in the game's own type information (no code is changed). When the camera has been in its "weapon out" state for one
second of play while your character's weapon is away and you are neither drawing nor putting it away, the DLL calls the
state machine's own Reset function, by name: the camera starts again from its first state (standing), and the game's
own rules then take it to the horse view (in our test on a horse, within a tenth of a second) or keep the standing view
on foot. A few seconds after a reset the DLL checks that a rider got the horse view and writes the result to its log; it
resets at most once every 10 seconds.

**What changes.** Only a camera left in that state: nothing is done while a weapon is out, while one is being drawn or put
away, in dialogue or the vanity camera. If the reset should not take the camera out of that state, it is not tried again
until the camera has left it. On by default; in the ini's "Game bug fixes" as `WeaponCameraStateFix`
(start-up, then live).

---

<a id="inventoryscriptwalkfix"></a>

### A crash in the walk over an inventory's scripted items (`InventoryScriptWalkFix`, game bug, GitHub #53)

**The problem.** Some items carry a small script of their own (quest items, some weapons and amulets). Every frame, for
each character, creature or container that holds such items, the game goes down the inventory's list and runs those
scripts. The list is a chain of small links, one per kind of item. While an item's script runs, the game keeps three
pointers: the link it is on, that link's item entry, and its place inside that entry. When the script is done, the game
only checks whether the NUMBER of entries changed: if it did, it goes back to the start of the list (and carries on from
its second link, as it always does there); if not, it follows the pointers it kept. A script that adds one item and removes another leaves the number the same. But the game's list
removes its first entry by copying the second link into the first and freeing the second, so if the game was standing
on that second link, it now follows a link that has been freed, reads the memory allocator's bookkeeping as if it were
an item, and crashes. Issue #53's crash (in a long bow fight) had exactly this signature: the crash address is in this
walk, and the link's memory held the allocator's "free block" header.

*Analogy:* reading a list of names on cards while someone swaps two cards and throws one away; you check only that the
pile still has as many cards, then reach for the next card behind the one that was thrown away.

**What we did.** The game's call that runs the item script goes through a small piece of our code. After the script has
run exactly as before, it makes the same comparisons the game is about to make and looks at where the game would go
next: through the link it is on, that link's entry, or its place inside that entry. Only if the game would go through
one of them and the script took it out of the list does it tell the game that the number of entries changed, so the
game takes its own path for that case (back to the start of the list with a fresh count). If a count really changed,
the game already takes that path by itself and nothing is touched; if nothing the game would use is gone, nothing
changes at all. To prove it, a lab-only switch makes exactly this change in the middle of an item script (an entry
appended, then removed again with the game's own list code, which frees the link the game is standing on): without the
fix the game read the freed link and crashed with issue #53's error, with the fix it took its own path every time and
kept running. What triggered the crash in issue #53's fight is not known: this is the one way to that crash we found.
Crash data shared by Necroseed in issue #53.

**What changes.** Only the moment when the game would otherwise read freed memory: it then takes the path it already
takes whenever the number of items changes. The cost is one short walk along the list after each item script, about
what the game's own recount after each script already does. On by default; in the ini's "Game bug fixes" as `InventoryScriptWalkFix` (start-up, then live).

---

<a id="objectreplacecrashguard"></a>

### A rare object-list crash turned into a log line (`ObjectReplaceCrashGuard`)

[Evidence](research.md#objectreplacecrashguard).

**The problem.** A crash, not a slowdown: the game stops with "LowLevelFatalError UObjectArray.cpp:234 Attempting to add ... at index ... but another object exists at that index". The game's AI makes small helper objects with fixed names (a combat movement mode, a procedure) many times a minute; when an old one with the same name still exists, the engine destroys it and makes the new one in the same memory and the same slot of its object list. Destroying it should free that slot. In the two crash dumps we have, it had not been freed: at that moment the old object's class pointer read empty, so the engine's clean-up skipped the free, and the engine then stopped because the slot was taken. Why the pointer read empty is not known. The crash happens in the engine's own code with none of ours involved, so it is most likely a game bug, but both crashes were on PCs with OblivionPerfFix installed.

*Analogy:* a hotel that re-lets a room to a guest of the same name and finds the old key was never handed in.

**What we did.** The DLL makes that one clean-up call itself (the same call), then looks at the slot. If the game freed it, as in every normal case, nothing else happens. If the slot still holds the destroyed object, it is cleared the way the engine's own free clears it at that point, and the log gets a line describing the object.

**Why the game can't change.** The normal path is exactly the game's (thousands of these re-creations a minute in a fight). In the rare case the game would stop; instead the new object gets the slot as if the free had run. In a test that forced the empty class pointer, the game played on; with the guard only watching, the same test reproduced the crash message exactly.

---

<a id="pairreleaseonce"></a>

### Menu screenshot handlers of finished saves removed (`SaveThumbLeftoverFix`, game bug)

**The problem.** A game bug, also without the mod. When you save while a menu is open (the autosave of a fast travel,
a save from the System menu), the game takes the save's thumbnail from the menu's screenshot and attaches a small
handler to the menus' screenshot service to receive it. When the handler has its picture it is meant to remove itself,
but it removes itself from a different list (the one used when no menu is open), so it stays attached until you quit,
one more per such save. Each later menu's background picture is then copied once more per leftover handler into the
finished save's buffer, which nothing reads: at 4K about 1.5-3.5 ms per handler, so after ten fast travels a menu would
open 15-35 ms slower (our estimate from timing a 33 MB copy on one PC; at 854x480 we measured ~0.08 ms per handler).

**What we did.** Two calls in the game's code go through small wrappers (found by their code and checked): the save's
binding to the screenshot service is noted, and when the handler removes itself, the noted binding of that same save is
removed from the service too, from inside its own call, the same way the menus' own handlers remove themselves there.
A handler is only removed after its save has its picture.

**Why the game can't change.** The handler has done its one job when it is removed; what it would have done later only
wrote menu pictures into a buffer nothing reads before the next save resets it. Saves, thumbnails and gameplay stay the
same. `SaveThumbLeftoverFix=0` keeps the game's way (installed at start-up, then live).

### The menus' screenshot request let go when the game asks again (`MenuShotRebindFix`, game bug)

**The problem.** A game bug, also without the mod. When a menu opens, its background asks the game's screenshot service
for a picture of the world; the service signs up for the next screenshot and signs off when it has the picture. Opening
a container (a chest, a body, a shelf) asks twice, and between the two requests the game switches its input mode, which
marks the first request as done without signing it off. The second request signs up again, and the first sign-up is
never removed. From then on, until you quit, every screenshot (each menu's background, each save's thumbnail) runs the
service once more per container you have opened: the whole picture copied again (about 3 ms at 4K on the main thread).
`GpuMenuShot` and `SaveThumbnailAsync` only take over a screenshot whose receivers they know, so after the first container
of a session they stepped aside and every later menu waited for the game's own picture (about 45 ms more per opening at
4K; in our test an inventory opened in 107-128 ms instead of 66-75 ms).

**What we did.** One call in the service's request goes through a small wrapper (found by its code and checked): just
before the service signs up again, the sign-up it is about to lose track of is removed, with the game's own removal, the
same one the service uses when its picture arrives. Nothing is removed while the screenshot is being handed out.

**Why the game can't change.** A forgotten sign-up can only run the service a second time for a screenshot the current
one already receives: the same picture into the same place, the same size, and the menus' own receivers have already
signed off by then. Pictures, saves and gameplay stay the same. `MenuShotRebindFix=0` keeps the game's way (installed at
start-up, then live).

### People behind the open map rest instead of animating (`MapCaptureAnimWakeFix`, game bug)

**The problem.** A game bug, also without the mod. The engine (Unreal Engine 5.3) animates a character fully only while
it has been drawn within the last second; after that it stops refreshing its pose until it is seen again. While the map
is open the world is not drawn on screen and the game is paused, so the people around you should stop animating a second
after the map opens. But the map takes pictures of the area around you for its local map page (several when it opens,
one more each time you switch pages), and the engine counted each picture as "drawing" every character in it. So the
people nearby went on animating fully, unseen, for one more second after each picture: in our test about 3-5 ms more
main thread work and 5-18 ms more helper-thread work per frame for most of a second. (The extra slow frame of 30-34 ms
on the first switch to the local map is not the game's: `MapLocalCaptureLazy` moves a picture to that switch, where the
burst then falls on it.)

**What we did.** Three small hooks, each found by its code and checked. When the map screen asks for one of the local map's
two pictures (or a menu that pauses the game asks for them by name), its game time is noted. While the engine renders such a picture, the step that stamps "drawn now" on each
character it draws skips the stamp when the time is that picture's time; the engine's own rendering records are left as
they are. Pictures of anything else, the world on screen and a mod's own scene pictures are stamped as before (unless taken in the
same frame as a local map picture), and so are the local map's pictures taken while no menu pauses the game (a minimap
mod).

**Why the game can't change.** Nothing the picture draws reads these stamps, so each local map picture draws its scene
the same way and looks the same; one taken at a page switch more than a second after the opening shows the people in the
pose of about the opening, as the game does for any picture taken more than a second after the one before.
The characters are in the state the game itself puts them in a second after the map opens, and the world on screen when
the map closes is drawn as before: with the map open for more than a second, the game had stopped animating them by then
anyway. In our test (3 switches and 3 openings per setting, preliminary) the animation work after each picture was gone
(kinematic updates 6 instead of about 300 per frame after a switch), and with `MapLocalCaptureLazy` on the switch's extra
slow frame with it (frames of 28 ms or more right after a switch: 0 of 3 instead of 2 of 3); openings with the game's own
three picture sets keep their slow frames (the pictures themselves).
`MapCaptureAnimWakeFix=0` keeps the game's way (installed at start-up, then live).

### A pairing buffer handed back once (`PairReleaseOnce`, game bug that our NPC pacing exposes)

**The problem.** A crash when arriving somewhere new (in the game's code at `0x4590F5C`). The game's old engine and the
Unreal side exchange work through "pairing" sessions, each with 128 KB buffers taken from a shared pool. When a session
ends, the game hands each of its buffers back twice: once early, without the pool's owner lock, and again when the
session is destroyed. Harmless on its own; but when another session takes the buffer between the two, the second
hand-back frees it under that session, and two sessions end up sharing one buffer. The double hand-back is the game's
own code. In our lab stress tests the other session only came in between with our `NpcCreationPacing` on (10 of 44 slowed-down
test teardowns with it on, 0 of 44 with it off); we have not seen it without the mod.

**What we did.** The two early hand-backs are skipped, so each buffer is handed back once, by the session's own
destruction, under the lock that also covers making new sessions. Between the two the game only updates two counters
of the session, so nothing can see the buffer live a few microseconds longer. The skipped hand-backs are counted in the
log (`[pairrace] PairReleaseOnce: N early releases skipped`). Every place is found by its byte pattern; anything
unexpected leaves it off with a log line.

**Why the game can't change.** The same buffers are handed back, once instead of twice; the second time used to clear
an already clear entry. `PairReleaseOnce=0` turns it off (at start-up).

**What it doesn't fix.** The overlap itself stays: our pacing still lets a session's end run while the old engine
starts another session. Both the end and its clean-up look the session up in the session table without the lock the
old engine holds while it adds one; if the table grows at that moment, that look-up could miss or read freed memory.
Never seen in a test or in play; it is the same kind of exposure, found by a review, and still open.

---

<a id="taskwaitdeadlockguard"></a>

### Task threads that wait for each other woken up (`TaskWaitDeadlockGuard`)

[Evidence](research.md#taskwaitdeadlockguard).

**The problem.** A freeze of the stock game that ends after 2 minutes with "GameThread timed out waiting for RenderThread". When a task thread has to wait for other tasks, the engine puts a helper ("reserve") thread to work in its place and sends the waiting thread a wake-up call as a small task of its own once the tasks are done. The helper goes back to sleep the moment the tasks are done, which is exactly when that wake-up task becomes ready to run. If every task thread is waiting like this at once, nobody is left to run the wake-up tasks and all of them sleep for good. It happens when the game builds ray-tracing pipelines on several task threads at the same time: after a graphics driver update or on a new install (nothing in the driver's shader cache), and on 4-core CPUs even with everything cached (the stock game on 4 cores froze at the first teleport and ended itself 2 minutes later).

*Analogy:* everybody in an office waits for a note saying "your papers are ready", and the temp who covers for them leaves as soon as the papers are done, before anyone has carried the notes round.

**What we did.** The DLL replaces the engine's waiting step for task threads with the same steps plus one: the helper thread, when it sees the tasks done, also wakes the waiting thread itself. Whichever wake-up comes first ends the wait; the other one finds nothing left to do.

**Why the game can't change.** The same tasks run in the same way; only a thread that would have slept forever (or a few milliseconds too long) wakes up when its tasks are done. It is installed at start-up, with `version.dll` and with OBSE64 (which loads plugins before the task system starts; only a late load leaves it off, and then the log says so and the game's own wait is kept).

**Measured (2026-10-24, the test PC limited to 4 cores, everything cached):** the stock game froze at the first teleport and ended itself 120 s later; with the mod but the guard off it froze at the main menu; with the guard on there was no freeze, also with the driver's cache emptied (4 and 6 cores). The log counts how often the guard woke a thread first.

---

<a id="psocompilethreadpool"></a>

### Graphics pipelines prepared on the engine's own pipeline threads (`PsoCompileThreadPool`)

[Evidence](research.md#psocompilethreadpool).

**The problem.** Before it draws something new, the game prepares a "pipeline" for it, and the graphics driver compiles it. With nothing in the driver's shader cache (after a driver update, a new install) each one takes from a tenth of a second to seconds. The game does this on the same task threads that loading needs, so loading waits behind a queue of compiles: on a 6-core CPU the first teleport froze for over 30 s, on a 4-core CPU the game did not get from the main menu into the world at all within several minutes.

*Analogy:* the kitchen's cooks all busy sharpening knives for next week while the plates for tonight wait.

**What we did.** The engine has its own thread pool for exactly this work, switched off in this game. At start-up the DLL switches it on (`r.pso.PrecompileThreadPoolSize`, the number of logical processors minus 2, at the engine's own lower priority), so the pipelines prepared ahead of use are compiled there and the task threads stay free for loading. It is only switched on together with `TaskWaitDeadlockGuard` (with more task threads free, the freeze above becomes more likely), and only at start-up (the engine treats the size as fixed). Your own Engine.ini setting for the pool wins.

**Why the image can't change.** The same pipelines are created from the same inputs; only the threads that compile them change. Pipelines needed right now are compiled where they always were.

**Measured (2026-10-23/24, driver shader cache emptied):** 6-core: the first teleport's longest frame 6-18 s instead of a freeze of over 30 s; 4-core: into the world, teleport and door done (longest frame 26 s) instead of never reaching the world. With everything cached no difference: at 4K with frame generation and a 60 fps cap in the Imperial City, main-thread and render-thread time and stutter were the same with and without it (four alternating runs). Untested on NVIDIA.

---

<a id="havokpickwarningguard"></a>

### The game no longer stops behind a "Havok picks" box (`HavokPickWarningGuard`)

[Evidence](research.md#havokpickwarningguard).

**The problem.** A freeze in the game's own code, not a slowdown. The old engine counts the "picks" it asks its physics for every frame: the short rays and shape casts that path finding, line of sight and the view caster use. It allows 40 a frame (the `iMaxPicks` setting; any more are skipped that frame, with "nothing hit"). At the end of its physics update, when the count went past 40, it formats a leftover debug message, "42 Havok picks (6 path, 36 LOS, 0 ViewCaster) used this frame.", and shows it as a Windows message box on its own thread. That thread waits for the box to be closed, the main thread waits for that thread at its next frame, and the whole game stands still, often behind its own full-screen window, until someone finds the box. It happens in fights with many characters; in our own battle tests it stopped 3 of about 14 runs on one day.

*Analogy:* a kitchen whose head cook stops the whole service to walk out and tell the manager "we skipped a few orders this minute", and waits by the manager's door until told "noted".

**What we did.** The engine reaches its message box through one pointer, which the DLL points at a small wrapper. A call that comes from the pick warning (the one place that formats this text; found by its code and checked) is counted and written to the log instead of shown. Any other message the engine sends through that pointer still shows as before. The count itself, its reset after the message and the limit of 40 are the game's code and stay exactly as they are.

**Why the image can't change.** Nothing you see: the limit on picks is applied where it always was, so the engine skips the same checks it skipped before, with or without the box. The only difference is that the game keeps running instead of standing still behind a box.

---

<a id="viewrenameguard"></a>

### Views kept up to date when the graphics card's memory is tidied (`ViewRenameGuard`)

[Evidence](research.md#viewrenameguard).

**The problem.** A crash in the game's engine, not a slowdown: Epic's bug UE-217692 ("reproduces very rarely with a crash in residency"), fixed in Unreal Engine 5.5. At the start of every frame the engine tidies the graphics card's memory: it moves live buffers and textures closer together and frees the old place a frame later. Every "view" of a buffer (how a shader sees it) is told about such a move and updated. But a view is created in two steps: it first reads where its buffer is, and only then signs up to be told about moves. A move that happens between the two steps is missed, and the view keeps pointing at the old place; the next time a shader uses it after that memory was freed, the game crashes. The stock game has this race whenever the tidying runs (always, for buffers and textures). We saw it once, on 2026-10-07, during parallel translation.

*Analogy:* a delivery driver writes down your address, and only then subscribes to your change-of-address notices. If you move in between, the parcel goes to your old house for good.

**What we did.** When a new view signs up, the DLL holds the same lock the engine's own "this buffer moved" notice takes, for the whole sign-up, so a notice can no longer slip in between. Before letting go it checks the view against where its buffer is now (and whether the buffer moved within the last second), and if they differ it updates the view exactly the way the engine updates views that were already signed up. Views with a hidden counter (rare) are left as the stock game handles them, as a precaution. Nothing else changes: views that are re-created or have no buffer go straight through.

**Why the image can't change.** Nothing you see (frame-averaged reference images the same as without it). With it on, `RdgParallelTranslate` lets the tidying run alongside parallel translation again (its "frame fence", which orders each frame's start before that frame's translation, as Unreal Engine 5.5 does), so partly used memory pools are compacted again: about 0.2 GB less video memory (720p 8.18-8.35 instead of 8.42-8.54 GB in three fresh launches each; 1440p at a 12 GB card's budget 8.87-8.90 instead of 9.05-9.14 GB). If `ViewRenameGuard` is off or can't be installed, `RdgParallelTranslate` pauses the tidying as before. Measured cost: none (fps and thread times within noise). In 12 test launches, with the tidying forced to move up to 1 GB a frame and an artificial delay to widen the race, the DLL repaired over 56,000 freshly made views of recently moved buffers and the game never crashed; a view actually left stale was never produced, so the crash it removes is rare in this game.

---

<a id="framegencrashguard"></a>

### Frame generation waits for the graphics card instead of crashing (`FrameGenCrashGuard`)

[Evidence](research.md#framegencrashguard).

**The problem.** A crash in AMD's FidelityFX library, which the game ships for FSR 3 frame generation, not a slowdown.
For its work on the graphics card the library keeps 8 command lists per GPU queue and, for every generated frame, takes
one the card has already finished with. It never waits: when the card is still busy with all 8, it uses a list that
isn't there and the game crashes. That needs a long stall on the card, which we saw at 4K with frame generation on and
video memory full, at the moment the world was unloaded (our benchmark's return to the main menu): three crashes, all
at the same instruction (`amd_fidelityfx_dx12.dll+0x1D9BF`). The library is the game's own copy; the stock game has the
same code.

*Analogy:* a cook with 8 plates who takes a clean one for every dish, and when all 8 are still at the tables, serves
the next dish onto the counter.

**What we did.** When the game loads the library, the DLL routes the library's "give me a free command list" calls
through a check: is one of the 8 finished? If yes (every time in normal play), the library's own code runs as before.
If not, the game waits a millisecond at a time until the card has finished one (at most 3 seconds), and then the
library carries on. We reproduced the crash outside the game with the library itself (a GPU queue held back, 8 lists
taken, the 9th crashes at that same instruction), and with the check the 9th waited a fifth of a second and carried on.
AMD's FSR 3.1.4 DLL, which some players drop in to get Adrenalin's ML frame generation upgrade, has the same 8-list pool
(AMD only raised it to 32 in the later SDK 2.x DLLs, which need no check) and the same code compiled a little
differently; the check finds it there too (the crash reproduced at `+0x2016A` in that DLL, and avoided).

**Why the image can't change.** Nothing you see while the card keeps up. During such a stall the game pauses for the moment it takes
the card to catch up instead of crashing, and the log says how long it waited. Only matters with frame generation on.

---

<a id="framegenoffracefix"></a>
### No crash after the game takes away the horse you ride (`RiddenHorseRemovalFix`, game bug)

On by default (`RiddenHorseRemovalFix=0` switches it off; installed when the game starts, then live).

**The problem.** A crash. The move to another world is the game's own bug: it also happens without OblivionPerfFix. The
removal of the horse under you was seen only in our benchmark runs, with our other settings on. While you ride, the game's
Unreal side lets your controls (the player controller) steer the horse, and the horse's own controller holds your character.
Getting off swaps them back. Two things can take the horse away without that swap: a script or the console moving you to
another world while you are in the saddle (the old engine keeps you riding and never tells Unreal to get you off; the move
to the new world leaves the horse behind), or the game removing the horse under you. Unreal then throws away your
controls with the horse, and a few seconds later the camera, which needs them, crashes the game. Once that first crash is gone,
a second weakness in the game's own code shows: the horse left behind in the old world later gets a "no longer in combat
with you" note, and the game's handler looks for your controls through the horse's world without checking that it still
exists. A third one shows when that horse's health, fatigue or another value changes after the move: the game passes the
new value (and then the horse's carried weight) to the horse's value store on the Unreal side, which was cleaned away with
the old world, without checking that it is still there.

**The fix.** At exactly those two moments, and only for the horse you ride, the fix starts the game's own dismount (the
same step the game's "get off the horse" message makes), so your controls are back on your character before the horse
goes, as after a normal dismount, and such a note for a horse without a world is handled with the world you are in. A
value or carried-weight update for a horse whose value store is gone is dropped (it has nowhere to go; the game would have crashed). If
that cannot be done when the horse is removed under you, your controls are at least
not thrown away at that moment; if it cannot be done when you are moved to another world, the game goes on as it would
without the fix. Either way a WARNING line goes to the log. A fast travel within the same world, or travelling on foot,
is never touched; horses ridden by other characters are left as they are. The part for a horse removed under you is a
precaution: we could not make that happen on purpose in a test game, so it has been checked only in our self-tests.

### No freeze when frame generation switches off (`FrameGenOffRaceFix`, our bug)

**The problem.** With FSR frame generation on, the game could freeze on a black screen with the music still playing, at the
return to the main menu, a door or a fast travel. This is our bug: our `FrameGenAsyncCompute` (on by default since 0.19.0) makes
it happen, and the same setting in your own `Engine.ini` (`r.FidelityFX.FI.AllowAsyncWorkloads=1`) does too. The game
switches AMD's frame generation on and off from two of its threads: the thread that hands frames to the graphics card sends
"on" with every frame, the render thread sends "off" when the game stops generating (loading screens, doors, the main menu).
AMD's library takes these one after the other. When an "on" arrived while the render thread's "off" was still being applied,
AMD applied the "on" afterwards and switched generation back on behind the game's back; the game's next "off" then waited for
ever inside AMD's library. In our tests with the game's own FSR 3.1.0 DLL this happened at 5 of 5 returns to the main menu; each
time one "on" had overlapped the "off" a few milliseconds before. With the game's own setting (the second queue off) we never saw
the overlap (0 of 5 returns). The players' freezes at doors and fast travels stopped at the same place in AMD's code.

*Analogy:* one waiter shouts "kitchen closed", another, who did not hear it, shouts "next order"; the cook reopens, and the
first waiter waits for the kitchen to close for good.

**What we did.** The DLL already passes the game's frame generation calls on to AMD's library (`FrameGenPacingTuning`). With
`FrameGenOffRaceFix=1` these calls reach AMD one at a time, and an "on" that came in while an "off" was being applied is
answered "done" without reaching AMD: the "off" stays, as the render thread meant. In the same tests the main menu came up
every time (one "on" dropped each time). On the way through doors the overlap never occurred in our test runs. With AMD's newer
FSR DLLs on a Radeon (frame generation run by Adrenalin's driver) the same overlap happened at the main menu but did not freeze
the game in our tries; the fix drops it there too.

**The case 2.0.0 missed (`FrameGenOffRaceFix=2`).** A player on 2.0.0 still froze when leaving a building, and their log showed
no "on" overlapping the "off". The thread that hands frames to the graphics card runs the game's "on" calls for frames the
render thread built earlier; when it runs further behind than the "off" takes inside AMD's library (a few to 20 milliseconds),
an "on" the game sent before its "off" arrives just after the "off" has finished. It is not overlapping, so 1 lets it through,
and AMD ends up switched on again exactly as before. With 2, at every "off" the render thread sends, the DLL also places a
marker (an engine fence, `RHIThreadFence`) in the queue of work for that thread. Every "on" the game queued before the "off"
reaches AMD before the marker has been passed; every "on" of a later frame after it. An "on" that arrives while the marker has
not been passed is therefore one the game had already overruled with its "off", and it is answered "done" without reaching AMD.
This follows the order of the game's own queue, so it does not depend on how fast the graphics card or the game's threads are.
In our tests with the game's own FSR 3.1.0 DLL, making that late "on" happen (at the main menu, and at doors with a slowed
hand-over thread) froze the game 5 of 5 times with 1 and never with 2 (0 of 5); frame generation came back after each loading
screen as usual. With 1 the log still counts these late "on"s, and the hang record lists the last 16 switches, so a report shows
which case it was. The marker goes into the engine's own work queue, found where the engine itself places such markers (at
least two of those places must agree), and that queue is checked to be one before the first marker; if anything does not
match, no marker is ever placed, one `[fgrace]` line says so and 2 acts as 1. Without a separate thread for that work (the
game started with `-norhithread`) there is nothing to mark and nothing arrives late; a stale "on" the render thread itself
runs after its "off" in that set-up is caught by neither 1 nor 2 (not seen, and the game does not start that way by default).

**Why the image can't change.** The fix acts only at the moment the game switches generation off, and then at most the last
generated frame before the "off" is not made. If the game still wants frame generation after that, it sends "on" again with
its next frame. Frame pacing was the same with and without it (a frame shown every 8.24 ms in the middle, the same share of long
gaps).

---

<a id="restorefsrafteralttab"></a>

### FSR and frame generation back after alt-tab (`RestoreFsrAfterAltTab`)

[Evidence](research.md#restorefsrafteralttab).

**The problem.** When the game window loses the focus, the game switches FSR off. It then renders at native resolution, and frame generation stops. When the window gets the focus back, the game switches FSR on again, but only if it thinks no menu is open. Two things go wrong:
- **The game's "a menu is open" flag is wrong most of the time.** It is set when any menu opens, but cleared only when the menu closes from its System (pause) page, or when you go to the main menu or through a loading screen. Open the inventory, the map, the character sheet or the wait menu and close it again, and the game keeps thinking a menu is open. Every alt-tab after that, in plain play, leaves FSR and frame generation off. This is what players usually hit.

- If a menu, or a conversation, really is open when you come back, FSR stays off, and nothing switches it on when you close it.

Either way the game runs at native resolution without frame generation until you change the upscaler in the settings.

*Analogy:* a light that switches itself off when you leave the room and back on when you return, unless a "do not disturb" sign hangs on the door. The trouble is that the sign is only taken down when you leave by one particular door.

**What we did.** The DLL doesn't trust that flag. It uses a signal the game does keep right: every menu, every conversation and the main menu "hold" the world (the game's freeze system keeps a list of who holds it), and let go when they close. After an alt-tab that switched FSR off, the DLL waits until the window has the focus again and nothing holds the world, then switches FSR back on. It changes the same setting, in the same way, as the game does when you come back. Usually that is the moment you come back; with a menu open, it is the moment you close it (checked when a menu closes, and ten times a second while it waits; nothing runs otherwise).

- If you picked another upscaler in the menu meanwhile, the DLL leaves it alone. If you changed the FSR quality or switched frame generation off, your choice stays (the DLL only switches FSR on; frame generation follows your option).
- Esc, Tab, a controller's button, closing from another page of the menu, leaving a conversation, the wait menu, a loading screen, the main menu: all were tested. The game has no "Resume" button (Esc or Tab closes the pause menu).

**Why the image can't change.** It only restores what your settings say: FSR with your quality (50% render scale for Performance), and frame generation if you have it on. The game's own flag is left as it is. Nothing is written to your settings file (`Save_Settings.sav` was byte-identical before and after every test). A check takes about 3 microseconds and only runs while FSR is waiting to come back.

**Effect** (4K, FSR Performance, frame generation, 60 fps cap; Cheydinhal canal):

| | Shown fps / rendered fps |
|---|---|
| alt-tab in play after opening the inventory once, as the game ships | native resolution, no frame generation, until the upscaler is applied again |
| the same with `RestoreFsrAfterAltTab` | 87.8 / 43.7 (FSR and frame generation back at once) |
| pause menu open after the alt-tab (FSR off, as the game ships) | 60 / 60 |
| pause menu closed, with the fix | 82.6 / 39.8 (frame generation back) |

<a id="frameratelimitatstart"></a>

### The saved frame-rate cap works from the start with frame generation (`FrameRateLimitAtStart`)

[Evidence](research.md#frameratelimitatstart).

**The problem.** A game bug, also without the DLL: with frame generation on, the Frame Rate Limit you saved in the Graphics settings is not in effect after the game starts. The frame rate is uncapped, although the Graphics page shows your limit; it comes into effect only when you open that page, and is gone again after the next start. Switching frame generation on puts the game's limit to "none" (and back when you switch it off). At start-up the game applies your saved settings, which replays that switch after your limit was set.

*Analogy:* a thermostat that is set back to "off" every morning because the heating switch is flipped after the dial is set; looking at the dial puts it right again.

**What we did.** Right after that first switch at start-up (and only if no menu is open), the DLL applies your saved Frame Rate Limit once, through the same setting and in the same way as opening the Graphics page does. Later switches of frame generation (in the settings) are left to the game. Your saved settings are not changed.

Since 1.2.2 it does this only with FSR frame generation on AMD and Intel graphics cards, the case we measured. With DLSS
frame generation, and on NVIDIA cards (where the switch can also turn NVIDIA Reflex on), the limit is no longer a pause in
the engine but goes to Reflex's own frame limiter, which we could not test; players with DLSS frame generation reported a
much lower frame rate with the key on. There it is left to the game, as without the DLL.

**Why the game can't change.** It only puts in effect what your settings already say and what the game shows; the game reaches the same state as soon as you open the Graphics page. It works on both routes (`version.dll` and OBSE64).

<a id="frozenclothstretchfix"></a>

### Frozen cloth keeps its shape (`FrozenClothStretchFix`)

[Evidence](research.md#frozenclothstretchfix).

**The problem.** A game bug, also without the DLL: now and then a character's robe, tabard or cape is stretched into a long flat strip that reaches back to where the character stood earlier. Cloth that is out of sight or not needed is "frozen": it isn't simulated, it just keeps its shape relative to the body. When such a character is moved and its cloth then switches level of detail (a simpler or finer version of the same cloth), the engine runs one zero-length update that moves the frozen cloth along with the body. That update treats the move like ordinary motion and lets the cloth lag behind by its usual inertia (half the distance for a robe), and with no simulation running afterwards nothing pulls it back. A grey robe moved 10 metres was left 5 metres behind.

*Analogy:* carrying a coat on its hanger across the room, but only the hanger arrives; the coat stays stretched between the two places.

**What we did.** For exactly that update, and only when the cloth is frozen, the DLL first sets the engine's own "teleport" request for the cloth. The engine then moves it all the way with the body, as it already does when a character is teleported. A pending reset still wins, and the engine clears the request itself.

**Why the image can't change.** Only the broken case changes: in tests the same robe stays within its normal drape (under 3 cm) instead of 5 metres off. Cloth that is simulating is not touched. Cloth that was already stretched before the fix straightens out when the game next rebuilds it.

---

<a id="shaderscreenafterdriverchange"></a>

### The shader screen comes back after a driver update (`ShaderScreenAfterDriverChange`, game bug)

[Evidence](research.md#shaderscreenafterdriverchange).

**The problem.** The very first time the game starts, it waits on a "Shaders preloading" screen while it builds its
shaders. It decides that only once, by asking whether your settings file exists yet. A new graphics driver throws away
the shaders the driver had already built, but your settings file is still there, so the screen never comes back. The
game then builds everything in the background while you play, which stutters for the first few minutes. Players get
the screen back by renaming `Save_Settings.sav`, which also resets every setting.

**What we did.** The DLL notes your graphics card and driver version in `OblivionPerfFix-gpu.txt` next to itself. When
they change, it answers "no settings file yet" to that one question only, so the game shows its own first-launch
shader screen. Your settings load as usual. Behind the screen the shaders are built at the engine's fast pace (the game
itself only asks for its slow background pace there); from the main menu on, `PsoPrecompileFast` works as usual. The
new driver is noted once the shaders are done, so closing the game during the screen brings it back next time. The
first start with the switch on only notes the card.

**What changes.** After a driver or card change, start-up waits until the shaders are built, as the game does on its
first launch, instead of building them while you play. That wait is the one thing you notice, so the switch is there
to turn it off (0). After a driver update you wait a few minutes on the screen once, and then play has no shader
building left in it (the contributor's measurements, with the driver's cache emptied: pull request #33). Start-up
only.

An earlier test with NVIDIA's shader cache switched off showed more small hitches with the screen than without. That
was the test, not the game: Unreal drops a built shader from memory when it has not been used for about a minute and
counts on the driver's cache to bring it back cheaply. With that cache switched off, everything the screen built had to
be built again during play. After a real driver update the cache is empty but works, which is what this switch is for.

<a id="vramcounterfix"></a>

### The "Show VRAM" counter shows real numbers (`VramCounterFix`)

[Evidence](research.md#vramcounterfix).

**The problem.** A bug in the game. Turn on "Show VRAM" in the Graphics page and the corner of the screen says
"VRAM: 0/0", on every PC (players report it on AMD and NVIDIA cards alike). The counter asks the engine for two numbers:
how much video memory the game uses, and how much Windows lets it use (its budget). The engine keeps both in a small
record on the graphics card's object, but in the game's release build nothing ever writes them, so both stay 0.

**What we did.** The counter's question goes through two calls in the game's code, which the DLL sends through a small
wrapper (found by their code and checked). The wrapper asks the game first. Only when both answers are 0 does it put in
the same two numbers the engine was meant to supply, from Windows (DXGI), which the DLL already reads once a second for
its memory line in the log. If a game update fixes the record, the game's own numbers are shown unchanged.

**What changes.** The counter's two numbers, and only while you have it switched on: with the fix it shows the use
and the budget in MB, switched off live it is back to "VRAM: 0/0" (checked by the contributor, pull request #33). On by default; installed when the game starts, then
switches live.

## Memory safety and diagnostics

<a id="memoryrelief"></a>

### Memory given back when Windows runs short (`MemoryRelief`, `GpuCrashReport`)

[Evidence](research.md#memoryrelief).

**The problem.** `LumenKeepArrayCapacity` and `UploadMemoryKeep` keep memory on purpose so it does not have to be requested again (up to about 0.5 GB of RAM), and parallel translation uses about 0.7 GB more video memory. That is a good trade on a PC with memory to spare, but not on one that is already short: on the test PC, with other applications open, Windows had under 1 GB of RAM free while the game ran, even at the smallest settings, and the game's GPU crash after 31 minutes at 4K happened with 0.9 GB of RAM and 1.7 GB of commit left. Separately, when the game crashes with "GPU crashed or D3D device removed", nothing on disk says what the graphics card was doing: the engine collects that (Windows' DRED data) but writes it only to a log the released game does not have.

*Analogy:* a lodger who keeps a spare room for convenience should hand the key back when the landlord runs out of rooms.

**What we did.** Once a second the DLL checks Windows' free RAM and commit (including room for the page file to grow). Below 1 GB of free RAM for three seconds, `UploadMemoryKeep` behaves as stock; below 1 GB of commit, `LumenKeepArrayCapacity` does too. `OsPageCache` returns its spare blocks while either shortage applies. Retention resumes after twice that memory has been free for a minute. Upload pools are handed back oldest first over about 15 seconds, rather than all together: after a flight the longest clean-up was 55 ms instead of 111 ms. GPU scene capacity is unchanged, and the player's ini choices still apply. Each change is logged.

No fix is switched off for video memory. Windows moves excess video memory into system RAM, which costs speed; `CommandAllocatorTrim` gives back unused command memory instead. The observed crash was a driver timeout with 0.9 GB of RAM left, rather than an identified video-memory allocation failure. Experiments that paused retention or translation did not reliably bring usage below budget; their measurements are in [research.md](research.md#tried-and-not-shipped).

When the game reports a GPU crash, `GpuCrashReport` finds its graphics device on the crashing thread and logs why the device was removed, the render passes reached by unfinished command lists, any memory page fault, and the last minute of memory use (one line per second: video memory against its budget, free RAM and commit, the game thread's longest frame and the GPU's frame time), and the settings of this fix in effect. It reads and names no other program. `GpuPassMarkers` (default 0, AMD graphics cards only) adds the names of the render passes: the game's calls that label passes for AMD's tools are redirected to also label the command list (`BeginEvent`/`EndEvent`), which Windows' DRED data then shows, and/or still reach AMD's tools; it costs about 0.25-0.5 ms of render hardware thread time per presented frame while on. None of this changes what is drawn.

`LogFile=0` (under `[General]`, default 1, read at start-up) turns the log off for people who do not want the files: at start-up nothing is created, renamed or deleted, ordinary lines are dropped, and logs from earlier sessions stay where they are. The one exception is the GPU crash report: its first line creates `OblivionPerfFix.log` (the earlier logs rotate to `.1` / `.2` as usual) with a one-line note, so a GPU crash still leaves its report. The caps are unchanged: 8 MB per file, three files, 24 MB at most.

If `OblivionPerfFix.log` can't be opened (a game process that did not fully close still holds it, or the folder may not be written to), the session's log goes to `OblivionPerfFix.<process id>.log` next to it, or else to that name in `%TEMP%`, and its first lines say which file failed and why. Each folder keeps at most three of these: creating one deletes all but the two newest others. Only names of that exact form are deleted, and a normal start touches none of them.

Since 1.3.0 the lines are written to disk by a background thread ("OPF log writer"), not by the thread that logs them: until 1.2.4 a slow disk write held that thread (it can be the game's own) until the line was on disk (our bug). The thread that logs still formats and time-stamps its line, so the file holds the same lines, in the same order, with the same times. Waiting lines are written first at a crash (the GPU crash report and every `[crash]` line), when the game ends itself (`TerminateProcess`) and at a normal exit; a queue that ever fills up drops lines without waiting and says how many.

**Why the image can't change.** Nothing you see. While RAM is short, the traversal-stutter gains of `LumenKeepArrayCapacity` and `UploadMemoryKeep` are given up. The crash report only reads and writes the log.

---

<a id="crashreport"></a>

### A report of where a crash or a hang happened (`CrashReport`, `HangReport`)

**The problem.** When the game crashed or froze, our log simply ended: it named neither the place nor the thread, nor
whether any of this mod's code was involved. A player's report then gave us nothing to work with.

**What we did.** `CrashReport` (on) adds an exception handler that only looks: for crash-type exceptions it copies the
code, the address and a 32-frame call stack into a fixed slot (Windows' own unwinding functions, no extra library, no
memory allocation), and always lets the exception go on to the game's own handling unchanged. Many such exceptions are
caught and handled by the code that raised them, so a slot becomes a report only once the crash is certain: when the
game ends itself with an error code after it (Unreal's crash path), when the thread is still inside the exception's
handling three seconds later (the game's crash handler or Windows' error reporting at work), or when the process exits
right after it. The report, `OblivionPerfFix-crash.txt` next to the log, names the program part and offset (`exe+0x...`,
`OPF+0x...`, `name.dll+0x...`), the thread, its stack and, for each frame, whether it is code one of our settings
patched or added (each install records its setting's name); it adds the game thread's and the render thread's stacks,
the last 512 events (doors and fast travel, interior cells and worldspaces, menus and loading screens, earlier
exceptions), the last minute of memory use and frame times, and the settings in effect. Module names only, never paths.
`HangReport` (on, `HangReportSeconds=10`) counts the game's frames on a watchdog thread twice a second; if the main thread
has not finished a frame for that long, it writes every thread's stack (each thread is stopped for a few microseconds to
copy its stack), the render thread's progress and the graphics device's state, then the same 10 s later, and a line when
the frame ends. It is off once the game asks to exit (Unreal's exit has ~10 s without frames) and under a debugger, and
counts at most one second per check, so a PC that sleeps is no hang. A session without a crash or hang leaves no file.
Every report also lists every loaded module with its size, time stamp and file version (which build of the game, which
graphics driver, upscaler and frame generation libraries), gives the code bytes around each frame in the game and in this
mod (so a frame from a game build we do not have can still be found in the one we have), which settings installed, a
checksum of the ini, and which clock the hang check used (the engine's frame counter; if a game update moves it, the game's
own message loop, which needs no code search). If the game ends itself with an error code and no crash was seen, the report
gets every thread's stack too. Two kinds of crash leave no report by design: a `__fastfail` (a stack buffer overrun, Control Flow Guard, some runtime checks) ends the process inside the kernel before any handler of the process runs, and so does a kill from outside (Task Manager); Windows' own error report and event log still have those. A crash the game's code catches itself is no crash and is not reported; one this mod's own guarded reads catch never reaches a report either.

**Why the image can't change.** Nothing is drawn or run differently: the handler never handles or changes an exception,
and the watchdog never stops, resumes or skips anything of the game beyond the microseconds a stack copy takes.

---

<a id="sharedmemorygpu"></a>

### Graphics that use the PC's RAM (`SharedMemoryGpu`)

Whose bug the reported freeze is (ours, or also the stock game's on such a device) is not known yet; this change makes
our fixes keep less memory there either way.

**The problem.** Integrated graphics and handhelds (ROG Ally, Legion Go, Steam Deck) have no video memory of their own:
everything the graphics use is the PC's RAM. Several fixes keep memory on purpose (`UploadMemoryKeep`,
`LumenKeepArrayCapacity`, `GpuSceneKeepCapacity`, `RtSceneBufferKeep`, `OsPageCache`), a few hundred MB, so the game
does not have to ask Windows for it again. On a 16 GB handheld the game already uses nearly all of the RAM, and the
"video memory budget" Windows reports there is the graphics' share of RAM, which does not show RAM running out. A
player's ROG Ally froze completely.

*Analogy:* a lodger keeping a spare room is fine in a big house; in a one-room flat the room he keeps is the kitchen.

**What we did.** At start-up the DLL asks the game's own graphics device whether it uses system memory (Direct3D 12's
"UMA" answer). If it does, the game runs on Windows itself (not under Proton, CrossOver or Wine, where Linux and macOS
deal with low memory their own way) and the PC has less than 20 GB of RAM (16 GB handhelds; the 24 GB Ally X keeps
every fix), those fixes behave
as the game does, the automatic parallel translation stays off, and
`CommandAllocatorTrim` gives spare command memory back after every load. The log says what it found and why. `SharedMemoryGpu=0`
turns this off, `1` forces it on any PC.

**Why the image can't change.** The fixes involved only keep or give back memory; with this they take the game's own
paths, which draw the same picture.

---

<a id="commandallocatortrim"></a>

### Command memory given back after loads (`CommandAllocatorTrim`)

[Evidence](research.md#commandallocatortrim).

**The problem.** Every batch of work the game sends to the graphics card is first written into a "command allocator", a block of video memory the driver hands out (on AMD at least 1 MiB, even for a tiny batch). The engine keeps a stock of these per GPU queue and reuses them, but it never gives any back: the stock stays as large as the most batches that were ever on their way to the GPU at once. Loading an area is the worst case: the engine sends every new mesh and texture to the GPU's copy queue as a separate little batch, each with its own allocator, so after one load the copy stock holds 350-450 allocators, about 0.4 GB of video memory, that are not needed again until the next load. This is how the unmodified game behaves too.

*Analogy:* a delivery firm that hires a van for every parcel during the Christmas rush and keeps paying for all the vans all year.

**What we did.** The DLL watches how many allocators of each queue are in use (the most at once over the last 20 seconds) and how close the game is to the video memory Windows gives it. Once the game is within 2 GB of that budget, it gives the copy queue's spare allocators back about 20 seconds after a load: it takes them out of the stock with the engine's own functions and releases them in the driver, 32 a second, four at a time with short pauses (a long run of releases held up the game's own GPU submissions: frames of 160-220 ms at 1440p; four at a time: frames at their normal length). The emptied places in the stock stay, holding a harmless stand-in; if the engine takes one out again, it gets a fresh allocator made by the engine's own code, exactly as when its stock runs empty (about 0.03 ms each). The other queues (the main one and compute) always keep their peak as in the game: their need comes back with every busy scene, and when the game was over its budget, trimming them made the engine take ~960 new ones from a driver that was already busy moving memory, and the scenes ran slower. Once the game has been over its budget for 10 seconds, the copy pool is trimmed to what the last few seconds needed. With plenty of memory to spare it does nothing.

**Why the image can't change.** Nothing you see: the same commands reach the GPU. When memory is tight, about 0.3-0.5 GB less video memory once an area has loaded (single trims freed 0.27 and 0.50 GB; mean use over six 720p scenes 8.25-8.31 GB instead of 8.48-8.87), which is about what parallel translation costs, and lower peaks after doors (1440p, 12 GB budget: 11.61 instead of the stock game's 11.97 GB at the inn exit).

**Our bug, fixed in 1.6.0: too few kept for a ride (`AllocatorTrimCopyFloor`).** The trim used to keep only what the last 20 seconds had needed plus a small margin, often just 12-20 allocators. Riding on, texture streaming sometimes needs more at once; the missing ones are then made anew in one go, and each new one's first block of memory joins one queue in the driver. In one of our plays that queue stood in front of a new texture pool the game was creating while holding a lock the render thread needed, and the picture held for 30-50 ms. The stock game never gives any back, so this is ours. With `AllocatorTrimCopyFloor` (64 by default since 1.6.0, about 64 MB; 0 = as before) the trim never gives back copy allocators below that number, counting those in use. It never makes any: after the game starts, or after a spell over the video memory budget, the stock can be smaller until the game itself needs more. After 10 seconds over the budget it gives back down to the last few seconds' need, as before. We expect this to prevent those holds; that is not shown yet. Nothing you see changes.

**Our bug, fixed after 1.1.0-beta.** The spare entries go back into the stock in two rounds (stand-ins first, so the real ones are taken first). The second round used to look at every entry again, including ones the first round had already put back; if the engine had taken one of those out in between and was giving it a fresh allocator, the trim reset and put back an entry in use, which could crash the game. Each entry's round is now decided before any goes back, and after an error the trim stays off until the game restarts. What is released is unchanged.

---

<a id="cmdmempregrow"></a>

### Command memory made ahead of time (`CmdMemPregrow`, AMD cards of 16 GB and up)

[Evidence](research.md#cmdmempregrow).

**The problem.** The same blocks as above, from the other side. On AMD's driver a command allocator gets its memory the first times it is used: 1 MB at its 1st and 17th list, and smaller pieces on its first clear and copy. Getting that memory goes through one queue in the driver, which other work in the same frame then waits behind. The game keeps its allocators in a stock and makes more when the stock runs dry, so at a busy moment tens of brand-new ones take their first memory at once, and that frame stutters. The stock game does this too.

*Analogy:* a delivery firm that only buys a van when a parcel is already waiting at the door, and ten parcels arrive at once. So it buys the vans it will need before opening.

**What we did.** Once, behind the first loading screen, on a thread of its own and with short pauses (about 2 s): the stock is brought to up to 300 allocators, and each records 17 empty lists with one clear and one copy, the recipe that makes the driver hand out what the game's use would. The lists are closed and thrown away. The stock stays usable throughout; a part of it is held back for the game until the end.

**Why the image can't change.** Nothing recorded here is ever sent to the graphics card, and no game logic runs. The game later gets the same allocators, already holding their memory.

**When it runs.** Up to 1.5.0 it ran about 5 seconds after the graphics device was made, which on every start fell on the first second of the start-up logos and made them stutter (our bug: in our test, 19 frames of 30 ms or more in the first 2.5 seconds against 3 without it), because the frames being shown wait behind the same driver queue. Now its thread waits, touching nothing, until the game shows its first loading screen (the one before the first area: Continue, Load or New game), where there is nothing to see or do, and does its work there in small steps, at most one per frame, so that the loading screen's own frames stay smooth too; it still stops when that area fades in, so it never runs in play. It sees the loading screen through `NpcCreationPacing`'s once-a-frame hook; with that off at start-up (or if that hook has not run within 20 seconds) it starts at once, as before.

**The freeze at the first Load (our bug in 1.6.0-beta).** With AMD frame generation on, the game could freeze for good on the first loading screen after Load from the main menu: a black screen, the music still playing. AMD's frame generation shows a made-up frame and the real one from a thread of its own. Right before the game turns frame generation off for the loading screen, one frame goes out directly, right behind a made-up pair. If that thread's real frame of the pair comes out after that direct one, AMD's count of the frames shown stays one short, and the call that turns frame generation off then waits for that count with no time limit. In the launches that loaded, that thread's last frame came a fraction of a millisecond early; in every launch that froze, this fix was doing its work for the driver at that very moment, and the frame came 5 to 8 ms late (our work makes AMD's race likely there, it is not the only way to lose it). Now the work starts only once the game has turned frame generation off and that change has finished (AMD's code waits for every frame still pending before it finishes), and it pauses its driver work, touching nothing, whenever the game turns frame generation on again. A few small steps lie outside that window and are not paused: freeing its helper objects after it has stopped, the first set-up call, and a recording already under way when the game turns frame generation on (about a millisecond). Without frame generation nothing changes.

**What it costs.** Up to about 0.8 GB of video memory from the start of the session. Without this fix the game grows towards about 0.5 GB during play, so in long sessions the difference shrinks to 0.2-0.3 GB. Going over the video memory Windows gives the game makes everything slower and, on our test PC, came before its rare graphics driver hangs, and nothing at the start can tell that another program will fill the card later. So set `CmdMemPregrow=0` if another program fills your card while you play, or you get graphics driver hangs.

**Giving it back.** Once a session, when the game has been within 0.5 GB of that memory for 3 seconds, it hands back what the session has not used so far, with the same few-at-a-time release as `CommandAllocatorTrim`, and keeps what the busiest moment so far needed plus a margin. Anything needed later is made as in the stock game, and if a busy moment comes right after, that moment stutters more than in the stock game (ours, a lab test: worst frames 84-144 ms against 31-73). A card that fills up quickly can still get there first, so this narrows the risk and does not remove it.

**When it stays off by itself.** It only runs on an AMD card with its own memory, not under Wine or Proton, with `RdgParallelTranslate` on (that is what drives this stock), on a card with at least 16 GB of video memory, and with at least 6 GB of RAM and 4 GB of commit free. Smaller cards stay off: at this point Windows only tells how big the card is, not what other programs will take from it later, and a 12 GB card could end up with under 9 GB, already over it in the stock game at high settings. It first measures what the driver takes for a few allocators of its own and stays off if that is far from what we measured. It checks memory again before each batch and stops when it gets short, or when the first area comes up. It also needs the hook on the fade to the first area (`PrepareCollisionBehindLoadingScreen`, on by default) and doesn't run when loaded through OBSE64, which starts too late to count from the beginning. It never starts in play. If you quit during it, it leaves the game's stock alone from the moment the game stops drawing. Any of these writes one log line with the reason, `[cmdmem] pre-grow off: ...`. **It has only been tested on one PC (RX 9070 XT, 16 GB); smaller cards have not been tried on real hardware.** `CmdMemPregrow=1` (automatic size) is the default; `CmdMemPregrow=0` turns it off (start-up).

---

<a id="hitchledger"></a>

### The stutter ledger (`HitchLedger`)

[Evidence](research.md#hitchledger).

**What it is for.** This diagnostic is off by default. A benchmark scene answers "is this spot faster?", not "what makes the hitches I meet in normal
play?". The ledger answers the second: switched on, the DLL notes for every slow main-thread frame (25 ms or longer,
`HitchLedgerMs`, the frame-rate cap's wait included) where its time went, and `tools/stutter_ledger.py` turns a
session into a table of causes ranked by the milliseconds they cost per hour of play.

*Analogy:* a stopwatch at each station of an assembly line that only writes a note when a car took too long, so that at
the end of the week you know which station made most of the delays.

**What it measures.** The frame from one end of the cap's wait to the next, cut where the engine itself switches work:
before the world update (loading of streamed objects, travel), the actor update (the wait for the old engine's thread,
the tick groups, one of which is the wait for the physics step), the rest of the frame (garbage collection, menus,
drawing, and the wait for the render thread at the frame's end), and the cap's wait. Inside these it adds what the
other fixes already time: NPC creation (`NpcCreationPacing`), new collision bodies (`ParallelStaticBodies` and `PipelinedBodyCreation`), the loading screen's hand-over
(`PrepareCollisionBehindLoadingScreen`), the old engine's cell-grid change (a cell-row crossing), the GPU's frame time and the start-up shader
precompile's progress. It also notes whether a menu or a loading screen was up, whether the game had the focus, and
the player's position. Every 10 seconds it adds a summary of all frames (how many, how long, in which state), so the
slow frames can be counted per hour.

**Why it does not change the game.** It only reads the clock around calls the game makes anyway (three of them get a
small detour or a redirected call at start-up, and only when the switch is on at start-up) and reads a few counters.
The main thread writes nothing to disk: a slow frame's note goes into a fixed list in memory, and the DLL's own
background thread writes the list to `OblivionPerfFix-ledger.csv` (next to the log, at most 48 MB, the previous session
kept as `.1.csv`) once a second. Cost: about 0.15 microseconds per frame in the self-test; in-game overhead has not been quantified here.
Garbage collection has no cheap anchor in this game build, so it is not timed on its own (it shows up in the frame's
rest). Where a piece of the game's code is not found, its column is left empty (-1) and the log says so.

**How to use it.** `HitchLedger=1` in `OblivionPerfFix.ini`, then start the game; `tools/Record-Session.ps1` copies the
file into its capture and writes `ledger.md`; or run `python tools/stutter_ledger.py <Win64 folder or csv>`. With the
switch at 0 at start-up nothing is installed; once installed, the switch stops and restarts the recording while the
game runs.

**The tick split** (`HitchLedgerTickSplit`, since 1.2.3, off by default). The ledger says how long the main thread's
"tick" work took (the per-frame updates of characters, horses, their animation and physics parts, timers); the tick
split says what it was made of. With `HitchLedger=1` and `HitchLedgerTickSplit=1` at start-up the DLL times every update
the main thread runs, keyed by its kind and the class of what it updates (for example `SkeletalMeshComponent` or
`VPairedPawnMovementComponent`), adds the rest of the world update in a few buckets (timers, the camera, streaming), and
writes a row for each every 2 seconds to `OblivionPerfFix-ticksplit.csv` next to the log (about 0.3 MB a minute, at most
64 MB, the previous session's kept as `.1.csv`), plus the top three entries of every slow frame. `python
tools/tick_split.py <csv>` ranks it (`--run <benchmark run folder>` gives one table per scene). It only reads the clock
around the game's own calls: about 45 ns per timed update in the self-test, about 0.4 ms per frame in a crowd of ~1,300
updates per frame (within the noise); with the switch at 0 at start-up nothing is installed. Only with the `version.dll`
install (also with OBSE64); `tools/tick_split.py` is in the GitHub repository, not in the mod's zips. It helped
us confirm where the horse corral's time went (stack samples named the cause) for `PhysAnimNoEmptyLock` and
`RigTraceReuse`.

## All together (Cheydinhal, 720p, FSR Performance, frame generation off)

This early-build table shows the result of removing the rendering bottlenecks: the game's own logic thread
then limited the frame rate in these views.

| View | Before | After | Change |
|---|---|---|---|
| Canal, noon | 30.6 fps | 42.7 fps | +40% |
| Chapel square, noon | 44.7 fps | 56.6 fps | +27% |
| Bridge Inn front | 53.3 fps | 64.9 fps | +22% |
| Canal, dusk | 32.2 fps | 43.9 fps | +36% |
| Canal, night | 34.1 fps | 48.6 fps | +43% |

1% lows improved by 30-46%. This 720p Cheydinhal table was measured with an earlier build using
`BoneUploadStores`, `AtmosphereDirtyFilter`, `AtmosphereLightFastPath` and `RdgParallelTranslate`.
`RdgSubmitBatch` lowers GPU time but does not change fps in these views.

**How we checked that nothing looks different:** frozen, 8-frame-averaged reference images with the fixes on and off, compared automatically. That covered 13 conditions: dawn, noon, dusk, night, clear, cloudy, fog, rain and thunderstorm. Every brightness difference was within about 2%, the same size as the gap between two runs with identical settings.

**Travelling:** `LumenKeepArrayCapacity`, `UploadMemoryKeep` and `PhysicsTreeTimeSlicing` remove the two memory round-trips and the physics catch-up behind most hitches while travelling across the landscape, `NavmeshBuildNoBusyWait` the navigation-tile waits and `GpuSceneKeepCapacity` the GPU list re-creations; `NpcCreationPacing` spreads the burst when the game creates a group of NPCs at once as their area loads (for example Sheogorath's shrine, seen from the road to the Wayshrine of Stendarr). Still open: single steps of one character (a body or a robe, 17-27 ms each) and the first growth of the GPU's object lists to a new size. The long frame as the picture comes back after a door, a city gate or a fast travel is fixed by `PrepareCollisionBehindLoadingScreen`; the big stalls of a transition happen behind the loading screen, where you don't see them.
