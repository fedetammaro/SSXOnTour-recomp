# In-game graphics menu: design

Status: **approved by the user on 2026-12-10**. Nothing here is built yet, apart from the throwaway test under "Evidence".

## What and why

Change the port's graphics settings (resolution, anti-aliasing, effects...) from inside the game, with the
controller, and see the result at once. Today they can only be changed in the launcher, before the game starts.
The idea comes from takedawn, whose settings are an overlay drawn over Burnout 3.

Decided by the user:

- It looks like the game: its font and its menu style.
- It is reached from the game's own Options menu, not by a key combination.

## Goals

1. Options has a sixth entry, **GRAPHICS**, which opens a page in the style of the Options list.
2. Each row shows its current value; Left and Right change it. B goes back.
3. Every setting on the page applies without restarting the game.
4. The launcher and the game share one settings file (`launcher.ini`), so they always agree.
5. Second step: the same entry in the Pause menu, to change settings during a race.

## Not included

- A hotkey, mouse support, or an overlay drawn by the port.
- Game folder, controllers, log level, skip intro and asset mods: these stay in the launcher.
- Translations: the new text is English in every game language.
- New graphics features. The page only offers what the launcher already offers.

**It would be a failure if** the original Options entries stopped working, a setting could leave the player with a
black screen and no way back, or any EA file ended up in the repository or a release.

## What the player sees

```
  ( Options )   A Select  B Back        ( Graphics )   A Change  B Back

  GAME SETTINGS                         RESOLUTION         AUTO
  AUDIO SETTINGS                        ASPECT RATIO       AUTO
  CONTROLLER                            FULLSCREEN         ON
  RESET CHANGES                         HUD AT EDGES       ON
  LOAD OPTIONS                          ANTI-ALIASING      4X
  GRAPHICS      <- new                  TEXTURE FILTER     16X
                                        EFFECTS            >
```

**Effects** is a second page: `CRT`, `INK & COLOR`, `COLOR`, `SHARPEN`, `LINES`. The last three are greyed out while
Ink & Color is off. The seven rows sit closer together than the five on the Options page.

- Values are the launcher's, with shorter names: resolution Auto/480p/720p/1080p/1440p/2160p; aspect
  Auto/16:9/21:9/32:9/4:3; anti-aliasing Off/2X/4X/8X; texture filter Trilinear/4X/8X/16X; strengths 0 to 100 % in
  steps of 25.
- Left and Right stop at the first and last value. A steps forward and wraps round, like Right but never stuck.
- A value the graphics card does not support is skipped.
- Settings are saved when the player leaves the page, not on every press.

## Approaches considered

| | Looks like the game | Cost and risk |
|---|---|---|
| **A. Real game pages (chosen)** | Yes: same engine, font, highlight, sounds | Patches the game's menu files; needs a bridge to the port |
| B. GRAPHICS entry opens a page drawn by the port | Close, never the same | Less unknown; new drawing and input code |
| C. Overlay like takedawn's (Dear ImGui) | No | New C++ dependency in a C project; opened by a key combination |

B is the **fallback** if the bridge in step 1 cannot be made to work. Switching to it needs a new yes from the user.

## Evidence

From a throwaway patch of `optionsmenu.big`, run headless on 2026-12-10:

- **Verified:** the game loads a menu file larger than the original; a sixth entry appears in the game's font, takes
  the highlight, and opens a page with A.
- **Verified:** the menu loader rewrites the file in place: each pointer gets the load address added, and each
  constant list has its indices turned into pointers. Two users of one record corrupt it, so **every copied record
  and constant list must be its own copy**. Breaking this rule crashed the first version on opening Options.
- **Verified:** each button holds its position in the list (`m_tabIndex`); two with the same number hide one.
- **Observed** (disassembly): the game registers its menu functions by name in ordinary code. `sub_0009D060`
  registers the `Options` group: `sub_00251786` wraps a function address, `sub_00251FF6` attaches it to a name.
  `GetOptionsSettings` (`sub_00094C70`) returns an object with text and number fields.
- **Observed:** the HUD page (`hudoption.big`) is linked from nowhere, but its function `SetHudMode` is also used by
  Game Settings, so it cannot be taken over.
- **Not tested:** calling a function of ours from a menu, a page at a new path, changing a row's text from a script,
  and the Pause menu.

## How it works

```
 Graphics page (game script)
      |  Options.GfxState(page)        -> row values as text, and which rows are greyed out
      |  Options.GfxStep(page, row, n) -> change one value
      |  Options.GfxSave()             -> on leaving the page
      v
 src/gfx_menu.c   bridge: checks arguments, steps the value
      v
 src/settings.c   settings table and launcher.ini, shared with the launcher
      v
 renderer         takes the new values between two frames
```

### 1. The bridge (`src/gfx_menu.c`, new)

- Three functions registered in the `Options` group after the game's own, so nothing existing is replaced.
- The addresses given to the game are ones it does not use; `recomp_lookup_manual` maps them to our C functions.
- Page and row numbers come from a menu file, so they are checked. A bad one is logged and ignored.

### 2. The shared settings (`src/settings.c`, new)

- The option tables and the `launcher.ini` code move here from `launcher_sdl.c`, unchanged in behaviour. File
  format, keys and indices stay the same.
- Saving writes a temporary file and renames it, so a crash cannot leave half a file. Unknown keys are kept.
- The launcher passes the file's path in a new variable, `RECOMP_SETTINGS_INI`. Without it (game started by hand),
  changes apply for that session and are not saved; the log says so.
- At start the `RECOMP_*` variables still decide, as today. Saving writes only the rows the player changed, so a
  value forced by a variable is not stored by accident.

### 3. Applying without a restart (`src/vk/vkr.c`, `vkr_backend.c`)

The menu runs on the game's thread. It leaves a request, and the renderer applies it between frames, where
`follow_window()` already resizes today.

| Setting | What has to happen |
|---|---|
| Resolution, aspect | Rebuild the picture at the new size (aspect already does this) |
| Fullscreen | Ask the window thread to do what F11 does |
| HUD at edges | Read the new value each frame instead of once |
| Anti-aliasing | Rebuild the picture and the final-image pipeline |
| Texture filter | Always enable the device feature; drop the cached samplers |
| CRT, Ink & Color on/off | Build their pipeline and images the first time they are needed |
| Ink & Color strengths | Already sent every frame |

**If a change fails** (not enough video memory, for example), the old value is restored, the page shows it, and the
log has a warning. A failed change is never saved.

### 4. The menu files (`tools/graphics_menu_mod.py`, new)

- Same method as `tools/shop_preview_mod.py`: it reads the player's own `screens.viv` and writes a mod folder,
  `mods/graphics-menu/`, with the patched Options screen and the new pages. Nothing from EA is distributed.
- The pages are made from the Options screen: same background, labels, highlight and sounds.
- It checks the bytes it patches. On a file it does not know it writes nothing and says why.
- The reading, writing and packing helpers are shared with the shop tool, not copied.
- `make_bundle.sh` makes the mod and turns it on once. If the player turns it off later, it stays off.

If the mod is missing or off, the game and the launcher work exactly as today.

## Order of work

Each step ends in something that can be checked, and the riskiest comes first.

1. **Prove the bridge.** One row, on a page at a new path, that shows a value from the port and changes it. If this
   fails, stop and decide on the fallback with the user.
2. Shared settings file; the launcher behaves as before.
3. Live changes in the renderer, one setting at a time.
4. The full Graphics and Effects pages, and the bundle.
5. The Pause menu entry, on its own branch and pull request once steps 1 to 4 are merged.

## Tests

- **Settings:** load, step and save; unknown keys kept; missing file; bad and out-of-range values; a failed write
  leaves the old file whole.
- **Bridge:** valid steps, both ends of a list, unsupported values skipped, bad page and row numbers.
- **Menu tool:** patches the known screen; no record or constant list has two users; an unknown screen is refused.
  Tests needing game files are skipped without them, as today.
- **Renderer:** each setting changed while running, with Vulkan validation on, and the picture compared with one
  started at that setting. Change resolution and anti-aliasing 50 times and check that memory does not grow.
- **Game, headless:** open the page, change every row, leave, restart, values still there. All five original Options
  entries still work, including Reset Changes and Load Options.
- **By hand (user):** Steam Deck in Game Mode, and how the page looks and feels.

The pull request includes before and after screenshots of Options and the new pages.

## Risks

| Risk | Answer |
|---|---|
| The menu cannot call our functions | Step 1 tests it first; fallback B |
| Rebuilding the picture stutters or crashes | One setting at a time, with validation; a change is one short pause |
| Auto resolution is worked out by the launcher | The launcher passes the display height it found (`RECOMP_RES_AUTO`); without it, Auto is 480 as today |
| Seven rows do not fit in the artwork | Move Texture Filter to Effects |
| Reset Changes and Load Options are about the game's save | They do not touch these settings; the page has no reset of its own |

## My calls, open to correction

- Two pages rather than one long list, because the game's list does not scroll.
- The entry is called **GRAPHICS** and sits last, so the other five do not move.
- No "keep these settings?" countdown: every change is visible at once and Left undoes it.
