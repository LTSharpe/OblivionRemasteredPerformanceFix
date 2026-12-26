# Oblivion Remastered Performance Fix

[![Build](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/actions/workflows/build.yml/badge.svg)](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/LTSharpe/OblivionRemasteredPerformanceFix)](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases)
[![Sponsor](https://img.shields.io/badge/Sponsor-%E2%9D%A4-ea4aaa?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/LTSharpe)

[![Oblivion Remastered Performance Fix: +151% 1% low FPS, -100% stutters. Watch the video](docs/images/hero.jpg)](https://www.youtube.com/watch?v=ThPKByhX48o)

**Smoother Oblivion Remastered with the same graphics and gameplay.** One small, free mod that fixes the game's own
code: higher frame rates in towns and crowds, far fewer stutters while you travel, quicker menus and doors, and 40+ fixes
for the game's own crashes, freezes and glitches. No lowered settings, no .ini placebo.

▶ **[Watch the video: stock vs 2.0 round the Imperial City](https://www.youtube.com/watch?v=ThPKByhX48o)**

**[Download on Nexus Mods](https://www.nexusmods.com/oblivionremastered/mods/5709)** ·
**[Download from GitHub Releases](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases/latest)**

💖 **Enjoying a smoother game? [Sponsor the work on GitHub Sponsors](https://github.com/sponsors/LTSharpe).** Entirely
optional; the fix stays free.

## Results

Imperial City flight at noon, 4K, FSR Performance, ray tracing on, Ultra with Shadows High, no frame generation:

| | Stock game | With the fix |
|---|---|---|
| Average FPS | 51 | **64** (+26%) |
| 1% low FPS | 18 | **46** (+151%) |
| Stutters (frames of 33.3 ms or more) | 302 | **0** |

Measured on a Ryzen 7 5800X, Radeon RX 9070 XT and 32 GB RAM. Your gain depends on your PC: it is largest where the CPU
holds the game back (towns, crowds, travel, frame generation). [Measure it on yours](#measure-it-yourself). All results:
[docs/guide.md](docs/guide.md#results).

## What you get

- **Smoother play:** the game's own work done in cheaper ways, on all your CPU cores. The speed fixes are made
  to leave the picture as it is. Some game bug fixes change what the bug got wrong: trees get back the leaves that ray
  tracing was missing (dense forests of these trees get darker, about 6 to 8 % in a pine forest), and reflections in
  water get haze and the clouds' shade.
- **Game bugs fixed:** 40+ fixes for crashes, freezes, sound and visual glitches, each one switchable.
- **Works everywhere:** AMD, NVIDIA and Intel; Windows, Linux (Proton) and Mac (CrossOver); Steam and Game Pass.
- **Works with other mods:** as `version.dll`, or as an OBSE64 plugin with the full feature set.
- **AMD FSR 4 frame generation** on Radeon RX 9000 and better frame pacing ([guide with a one-paste install](docs/guide.md#optional-amd-ml-frame-generation-radeon-rx-9000)).
- **Controllers:** PS4 controller over Bluetooth, steadier horse riding on every controller.
- **Free and open source** (MIT).

## Optional: cleaner water reflections (new in 2.1.0)

Lakes and rivers in the game can show dark shapes that don't belong there: a copy of your bow, or tree-shaped shadows.
2.1.0 already removes part of them. The setting `WaterReflectionRayTraced=1` has the whole reflection ray traced, and
hardly any are left.

![Water reflections in three columns: stock game, 2.1.0 as installed, 2.1.0 with WaterReflectionRayTraced=1](docs/images/water-2.1.0.jpg)

*Left: the game without the mod. Middle: 2.1.0 as installed. Right: 2.1.0 with the setting on. Same places, time and
weather; the clouds can differ a little.*

- **Off by default,** because it changes the look of water a little. It needs hardware ray tracing and a reflection quality of High or above.
- **To switch it on,** put these two lines into `OblivionPerfFixCustom.ini` and restart the game:

  ```ini
  [Fixes]
  WaterReflectionRayTraced=1
  ```
- **It costs some graphics card time:** about 1 to 2.5 ms per rendered frame with water in view (RX 9070 XT, 4K).
  2.1.0 also saves graphics card work in other places, meant to make up for most of that. How much you get back
  depends on the place and your PC.

## Install (two minutes)

1. Download `OblivionPerfFix-<version>.zip` from [Nexus](https://www.nexusmods.com/oblivionremastered/mods/5709) or
   [Releases](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases/latest).
2. In Steam: right-click *Oblivion Remastered* > *Manage* > *Browse local files*.
3. Extract the zip into that folder. It puts `version.dll` and `OblivionPerfFix.ini` into
   `OblivionRemastered\Binaries\Win64\`.
4. Linux / Steam Deck only: add `WINEDLLOVERRIDES="version=n,b" %command%` to the game's launch options (Steam:
   right-click *Oblivion Remastered* > *Properties* > *Launch options*).
5. Play, then check that `OblivionPerfFix.log` appeared next to the mod's `.dll` file. If it didn't, the fix isn't loaded.

**NVIDIA with DLSS and you see ghosting** (trails behind your character or moving things, most in rain, by water or in the
dark)? That is DLSS, not the fix: add `r.NGX.DLSS.AutoExposure=1` under `[ConsoleVariables]` in the game's `Engine.ini`
([how](docs/guide.md#faq)).

**To uninstall,** delete those two files and `OblivionPerfFixCustom.ini` (keep it if you want your own settings back; and, if you have them from 2.0.1 or earlier, `OblivionPerfFix-CollectReport.bat` and `.ps1`). The logs and reports it wrote stay behind: the guide has the [full list](docs/guide.md#uninstall). Your saves never depend on the fix.

**To update,** extract the new zip over the old files and let it replace `OblivionPerfFix.ini`. An old ini still works: keys it
doesn't have take their defaults, and the values it has stay, including any you changed by hand. If you changed keys by
hand, compare them with the new ini or start from the new one. With the OBSE version the files are in `OBSE\Plugins`.

**Keep your own settings across updates:** after the first game start with the fix, `OblivionPerfFixCustom.ini` appears next
to `OblivionPerfFix.ini`, with every line commented out. Put only the keys you change into it, under the same section names.
Its keys win over `OblivionPerfFix.ini`, so you can let every update replace that file; the zips never contain
`OblivionPerfFixCustom.ini` and the fix never writes to it once it exists. Delete it to go back to the defaults (it comes
back empty at the next start). For example:

```ini
[Fixes]
BoneUploadStores=0

[General]
StatsIntervalSeconds=45
```

A key with nothing after `=` uses the value in `OblivionPerfFix.ini`. A section written twice counts with the keys of both
blocks. The log lists each setting the file changes and warns about any key it doesn't know (a typo, or a key a new
version removed). If you see `OblivionPerfFixCustom.ini.benchmark-aside`, the benchmark has set your file aside while it
measures; it renames it back when it ends (if it was stopped half-way, rename it back yourself).

Using **Game Pass, OBSE64, Vortex / Mod Organizer 2, Linux / Steam Deck or a Mac?** There is a zip or one extra step for
each: [install guide](docs/guide.md#install-two-minutes).

## Measure it yourself

The free benchmark kit (`OblivionPerfFix-<version>-Benchmark.zip` on
[Releases](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases/latest)) plays the same Imperial City
flight on your PC, with and without the fix, at your own settings, and writes a report. Double-click `Benchmark.cmd`;
about 20 minutes. Your saves are never touched. [More](docs/guide.md#check-it-on-your-pc-before--after).

## Is it safe?

- Everything happens in memory while the game runs. No game files are changed, no internet, no registry.
- After a game update, any fix whose code no longer matches switches itself off and says so in its log.
- Every release is built by GitHub Actions from this source, with checksums, a build attestation and a VirusTotal scan.
  Some antivirus tools flag any `version.dll` mod on reflex. [Details](docs/guide.md#is-it-safe).

## Problems?

See [if the game crashes or hangs](docs/guide.md#if-the-game-crashes-or-hangs) and the [FAQ](docs/guide.md#faq), then
[open an issue](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/issues/new/choose) with
`OblivionPerfFix.log` (next to `version.dll`) attached. Reports from new hardware help a lot. For a crash or hang, the optional
`OblivionPerfFix-<version>-ReportTool.zip` ([Releases page](https://github.com/LTSharpe/OblivionRemasteredPerformanceFix/releases/latest)) gathers everything a report needs into one zip; you don't need it otherwise.

## Built by Claude

The profiling, reverse engineering, fixes, benchmark and docs were done by Claude, Anthropic's AI model, working in
Claude Code. [LTSharpe](https://github.com/LTSharpe) set the goal and the rules (never change the look), made every
decision and played every build. If it makes your game better, you can
[sponsor the work on GitHub Sponsors](https://github.com/sponsors/LTSharpe). Entirely optional.

**Please share it**, and help get these fixes into an official patch.

## More

[Full guide](docs/guide.md) · [How each fix works](docs/how-it-works.md) · [Changelog](CHANGELOG.md) ·
[Research and measurements](docs/research.md) · [Benchmark suite](docs/benchmark.md) ·
[For developers](AGENTS.md) · [Contributing](CONTRIBUTING.md)

Code contributions by Mishu117, mkusm, cgisquet, bpodwinski, luisAzcuaga, BindiJr and MikalaiKryvusha, thank you
([credits](docs/guide.md#credits-and-licence)). The cause of the cloud flicker was found and first fixed by
[viktor2097](https://github.com/viktor2097/CloudCoverageFix) (kernel0010 on Nexus); `CloudEmptyLayerFix` builds on that
finding, thank you. MIT licence. Not affiliated with Bethesda Softworks, ZeniMax, Virtuos, Epic Games or AMD.
