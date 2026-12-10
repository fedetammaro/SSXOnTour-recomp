# In-game Graphics Menu Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A GRAPHICS entry in the game's Options menu that opens pages, in the game's own style, to change the port's graphics settings live.

**Architecture:** Three functions of ours are registered next to the game's own `Options` menu functions. Patched copies of the Options screen, made from the player's files, call them. They step values in a settings table shared with the launcher and hand the result to the renderer, which applies it between two frames.

**Tech Stack:** C11, Vulkan, SDL2 (toolkit), Python 3 standard library, CMake/ctest.

**Spec:** `docs/superpowers/specs/2026-12-10-ingame-graphics-menu-design.md`

This plan covers steps 1 to 4 of the spec. The Pause menu (step 5) gets its own plan and branch after the merge.

## Global Constraints

- Branch `feature/ingame-graphics-menu`; never commit to `master`. The user merges the pull request.
- No new dependency. No C++.
- Never commit game files or anything made from them: `game/`, `mods/`, `decomp/`, `src/recomp/gen/`.
- `launcher.ini` keeps its section `[launcher]`, its keys and its index values.
- Menu text is English, upper case. The entry is `GRAPHICS`, last in the list.
- With the mod missing or off, the game and the launcher behave exactly as today.
- Every record and constant list copied inside a menu file is its own copy: the loader rewrites them in place.
- Existing tests are not changed to make them pass.
- Windows and web builds cannot be run here: keep them compiling by reading, and say in the PR that they were not built.

## Review Focus

1. **F11 pressed in the game, then the page opened:** FULLSCREEN shows the real state, not the saved one. (Task 5)
2. **A setting in `launcher.ini` the GPU cannot do (8X on a 4X card):** the page shows what is really in use. (Task 6)
3. **`launcher.ini` edited by hand, index out of range or not a number:** the default is used, no crash. (Task 3)
4. **Left/Right pressed quickly on RESOLUTION:** only the last request is applied, one rebuild per flip at most. (Task 5)
5. **Install folder that cannot be written:** the change stays for the session, one warning in the log, the old file intact. (Task 3)

## Files

| File | Role |
|---|---|
| `src/gfx_menu.c`, `.h` (new) | Rows of both pages, stepping, and the three menu functions |
| `src/settings.c`, `.h` (new) | Option tables and `launcher.ini`; used by game and launcher |
| `src/ssxot_overrides.c`, `src/recomp_manual.c` | Register and look up the menu functions |
| `src/vk/vkr.c`, `vkr.h` | Change renderer settings on a live context |
| `src/vk/vkr_backend.c` | Take requests and apply them at a flip |
| `src/web/wgr.c` | The new renderer calls, answering "not supported" |
| `../xboxrecomp-ssxot/src/video/fb_present_sdl.c`, `fb_present.c` | Set and read fullscreen; recorded in `patches/xboxrecomp-local.patch` |
| `tools/apt.py` (new) | EA archives, RefPack, and reading/editing menu movies |
| `tools/shop_preview_mod.py` | Imports the archive helpers from `apt.py` |
| `tools/graphics_menu_mod.py` (new) | Makes `mods/graphics-menu/` |

Build and test commands used throughout:

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build-linux
ctest --test-dir build-linux --output-on-failure
```

Headless run that reaches Options (save-less start; entry 6 is reached with Up):

```bash
export BIN=build-linux/ssxot_recomp RECOMP_WIDESCREEN=0 RECOMP_RES=480 RECOMP_MODS_DIR=<mods dir>
bash ../baseline-v0.13.1/baseline.sh <out dir> 92 \
  "15000:start,20000:a,24000:down,25000:a,30000:a,42000:down,44000:down,46000:a,54000:a,62000:up,70000:a" 2
```

---

### Task 1: Prove the bridge (stop here if it fails)

**Files:**
- Create: `src/gfx_menu.c`, `src/gfx_menu.h`
- Modify: `src/ssxot_overrides.c`, `src/recomp_manual.c:85`, `CMakeLists.txt` (`GAME_SOURCES`)

**Interfaces:**
- Produces:
  - `void gfx_menu_register(uint32_t options_obj);` called after the game registered its own functions
  - `recomp_func_t gfx_menu_lookup(uint32_t va);` NULL for any address that is not ours
  - Menu functions: `Options.GfxState(page)` returns an object with `n` (number), `t0`..`t6` (text), `d0`..`d6` (1 = greyed out). `Options.GfxStep(page, row, how)`, `how` 0 = Left, 1 = Right, 2 = A. `Options.GfxSave()`.

Facts, read from the disassembly:

| Address | What it is |
|---|---|
| `0x0009D060` | Registers the `Options` functions; `ecx` = the object, no arguments |
| `0x00251786` | cdecl (function address) -> function object in `eax` |
| `0x00251FF6` | thiscall on the `Options` object, (name, function object), pops 8 |
| `0x00087A30` | cdecl (index) -> argument of the current menu call, as a number |
| `0x00251764` | cdecl (size) -> new object; the game passes 17 for its options object |
| `0x00087AE0`, `0x00087BE0` | cdecl (object, name, text) and (object, name, number): set a field |
| `0x0024EF70` | Returns "undefined"; what a function with no result ends with |

Decisions: the addresses given to the game are `0x00094ED4`, `0x00094ED5`, `0x00094ED6`, padding bytes inside its
code that are never a function. Names and texts are written on the guest stack for the call, since the game copies them.

- [x] **Step 1:** In `src/ssxot_overrides.c`, wrap `sub_0009D060` the way `sub_00094560` is: call `sub_0009D060_gen()`, then `gfx_menu_register` with the `ecx` saved before the call.
- [x] **Step 2:** In `recomp_lookup_manual`, return `gfx_menu_lookup(xbox_va)` when it is not NULL.
- [x] **Step 3:** Implement the three functions over one fixed in-memory row, `1080P/1440P/2160P`. Log each call at DEBUG with its arguments. Each returns like a game function: result in `g_eax`, `g_esp += 4`.
- [x] **Step 4:** Run `scripts/regen.sh`, then build. Expected: builds; `grep -c "sub_0009D060_gen" src/recomp/gen/recomp_0020.c` is at least 1.
- [x] **Step 5:** In the scratchpad (not the repo), extend the throwaway Options patch: the sixth label shows `GfxState(0).t0`, and A calls `GfxStep(0, 0, 1)` and refreshes the label.
- [x] **Step 6:** Run headless. Expected: the log shows the calls with the right arguments, and two screenshots show `1080P` then `1440P`.
- [x] **Step 7:** In the same throwaway patch, make the entry open `fe/options/graphics`, a copy of the Game Settings page at that new path. Expected: the page opens, and B returns to Options. If only the new path fails, use `fe/options/hudoption`, which exists and nothing links to, and note it here.
- [x] **Step 8: Gate.** If step 6 fails, or both paths in step 7 do, stop and report to the user with the log. Do not start Task 2.
- [x] **Step 9:** Run without the mod: the five original entries behave as before, and the log has no new error.
- [x] **Step 10:** Commit: `Options menu: register the port's graphics functions`

**Result (2026-12-10): the gate passed.** The label went `1080P`, `1440P`, `2160P` with A, and the log shows
`GfxStep(0, 0, 1)` and `GfxState(0)`. `fe/options/graphics` opens as a new path, and B returns to Options. Learned,
for Task 7:

- A script function must hang on the screen's class (`optionsmenu.gfxShow`), never on `_global`. The screen deletes its
  class when it closes; functions left in `_global` broke Options on the way back (every row green, no selection).
- A row's text is `<clip>.text.text`. The clip's highlight is sized once, from the text it has when it is created.
- Inside a page's `.big`, the members take the page's name (`graphics.apt`, `.const`, `.geo`, `.xsh`).
- More script fits as one extra class initialiser in frame 0, on its own copy of an empty sprite.

---

### Task 2: Read and edit menu movies (`tools/apt.py`)

**Files:**
- Create: `tools/apt.py`, `tests/apt_test.py`
- Modify: `tools/shop_preview_mod.py:29-113`, `CMakeLists.txt` (test `apt_test`, next to `shop_preview_mod_test`)

**Interfaces:**
- Produces:
  - `big_read`, `big_write`, `refpack_unpack`, `refpack_pack`, `const_names`: moved, unchanged; `shop_preview_mod` imports them
  - `class Movie(apt: bytes, const: bytes)` with `.save() -> (bytes, bytes)`
  - `Movie.add_const(text: str) -> int`: index of the string, adding it only when new
  - `Movie.rename(old: str, new: str)`: in every string of both files that contains `old`; `ValueError` unless both have the same length
  - `Movie.clone_char(index: int) -> int`: deep copy of a character, returns the new index
  - `Movie.place(sprite: int, frame: int, like: str, name: str, char: int, dx: float, dy: float, depth: int)`: copy of the placement called `like`
  - `Movie.scripts() -> list`: every script as `(where, slot)`; `where` is `('init', sprite)`, `('frame', sprite, frame)` or `('event', sprite, frame, placement)`
  - `Movie.script(slot: int) -> list` and `Movie.set_script(slot: int, ops: list)`: the script as `(op, args)` items with jump targets as labels; written back at the end of the file
  - `Movie.check()`: `ValueError` when two users share a record, a script or a constant list that the loader rewrites

What the loader rewrites, so what `check()` covers: frame item records, event lists, script streams, and the pointer
lists of `0x96` (push) and `0x88` (constant pool). Instructions with 4-byte arguments align them to 4, except `0xB4`
(float) and `0xB7` (integer), which follow the opcode directly.

- [x] **Step 1: Write the failing tests.** Synthetic, always run:
  - `add_const` twice with the same text returns the same index; the text is read back after `save()`
  - `rename('optionsmenu', 'graphic')` raises `ValueError`
  - `check()` raises on a hand-made movie where two push instructions use one list

  With `game/` present, on `optionsmenu`, `extras` and `hudoption`:
  - `set_script(s, script(s))` on every script, then reading again, gives the same list of operations
  - `check()` passes on the original, and after `clone_char(147)` and `place(...)`
- [x] **Step 2:** Run `python3 tests/apt_test.py`. Expected: FAIL, no module `apt`.
- [x] **Step 3:** Move the helpers, then implement `Movie`. An unknown instruction raises `ValueError` with its offset: never guess a length.
- [x] **Step 4:** Run `ctest --test-dir build-linux -R 'apt|shop' --output-on-failure`. Expected: both pass, with `shop_preview_mod_test.py` unchanged.
- [x] **Step 5:** Commit: `tools: read and edit EA menu movies`

**Result (2026-12-10): done.** The instruction lengths come from the game's loader (`sub_0025CE94`) and its
instruction table, not from general knowledge of Flash. A script is named by its slot, not by its sprite, because one
sprite holds several. Of the 658 menu movies read from `screens.viv` (8 archives are packed and were not tried), 657
pass `check()` and a rewrite of every script; the other has a morph shape and is refused. An Options screen rewritten
this way runs like the original.

For Task 7: `put_string`, `set_u32`, `frames`, `items` and `set_items` change what `place` and `set_script` do not
(a text's label is at +52 of its record, a placement's character at +12).

---

### Task 3: Shared settings (`src/settings.c`)

**Files:**
- Create: `src/settings.c`, `src/settings.h`, `tests/settings_test.c`
- Modify: `src/launcher/launcher_sdl.c` (tables `57-98`, ini code `102-182`, `333-372`, `633-655`), `CMakeLists.txt`

**Interfaces:**
- Produces:

```c
typedef struct { const char *label, *value, *menu; } Choice;   /* menu: the short in-game text */
typedef enum { SET_RESOLUTION, SET_ASPECT, SET_HUD_EDGES, SET_FULLSCREEN, SET_MSAA, SET_ANISO, SET_CRT,
               SET_INK, SET_INK_COLOR, SET_INK_SHARPEN, SET_INK_LINES, SET_COUNT } SettingId;
typedef struct { const char *key, *env; const Choice *choices; int n, def; } SettingDef;
const SettingDef *settings_def(SettingId id);
int  settings_load(const char *path);       /* 1 = read, 0 = no file: defaults */
void settings_load_env(void);               /* no file: match each RECOMP_* value */
int  settings_get(SettingId id);            /* always a valid index */
void settings_set(SettingId id, int index); /* marks the row changed */
const char *settings_text(const char *key); /* other keys, e.g. game_dir; NULL if absent */
void settings_set_text(const char *key, const char *val);
int  settings_save(void);                   /* changed rows only; 0 = failed, file untouched */
```

Defaults, as in the launcher today: resolution 0, aspect 0, hud_edges 1, fullscreen 1, msaa 2, aniso 3, crt 0, ink 0,
the three strengths 4. Short texts: `AUTO 480P 720P 1080P 1440P 2160P`; `AUTO 16:9 21:9 32:9 4:3`; `OFF 2X 4X 8X`;
`TRILINEAR 4X 8X 16X`; `OFF ON`; `0% 25% 50% 75% 100%`.

- [x] **Step 1: Write the failing test** `tests/settings_test.c`, style of `mods_list_test.c`, asserting:
  - a missing file gives 0 and the defaults above
  - `msaa=1` loads as 1; `msaa=99`, `msaa=-1` and `msaa=abc` load as 2
  - set `SET_MSAA` to 3 and save: `msaa=3`, and `game_dir`, `log_level` and `my_key=x` are still there
  - a key changed on disk after loading survives a save that did not touch it
  - in a directory without write permission: `settings_save()` is 0 and the file's bytes are unchanged (skipped for root)
  - `settings_load_env()` with `RECOMP_MSAA=8` gives index 3
- [x] **Step 2:** Add the target and run it. Expected: FAIL to link.
- [x] **Step 3:** Implement. Saving re-reads the file, merges the changed rows, writes `<path>.tmp`, then renames it.
- [x] **Step 4:** Make `launcher_sdl.c` use it and delete its own tables and ini code. Pass two new variables to the game: `RECOMP_SETTINGS_INI` (full path) and `RECOMP_RES_AUTO` (the display height it already computes).
- [x] **Step 5:** Run ctest. Expected: all pass.
- [x] **Step 6:** With a copy of a real `launcher.ini`, run the old and the new launcher with `--play` and a fake game program that prints its environment. Expected: the same `RECOMP_*` values plus the two new ones, and the same ini contents.
- [x] **Step 7:** Commit: `Settings: one table and launcher.ini reader for launcher and game`

`src/launcher/launcher.c` (Windows) keeps its own tables: it cannot be built or tested here.

**Result (2026-12-10): done.** Saving edits the file line by line, so comments, other sections and unknown keys stay. A
file that exists but cannot be read is never replaced. With `--play`, the old and the new launcher give the game the same
`RECOMP_*` values plus the two new ones; 600 scripted clicks in the window draw the same frames. Two wanted differences:
a bad number now becomes the default (the old launcher passed nothing and kept it), and a key missing from the file is
added in another order.

For Task 6: `src/settings.c` is not in the game's sources yet. Without `RECOMP_FULLSCREEN`, `settings_load_env()` says
off, as the game does.

---

### Task 4: Change renderer settings while running

**Files:**
- Modify: `src/vk/vkr.h`, `src/vk/vkr.c`, `src/web/wgr.c`, `src/vk/CMakeLists.txt`
- Create: `src/vk/vkr_settings_test.c`

**Interfaces:**
- Produces:

```c
typedef struct { float scale; int msaa; float aniso; int crt, ink; float ink_p[3]; } VkrSettings;
void vkr_get_settings(const VkrContext *c, VkrSettings *out);   /* what is really in use */
int  vkr_apply(VkrContext *c, const VkrSettings *want);         /* 1 = applied; 0 = failed, old ones back */
int  vkr_msaa_ok(const VkrContext *c, int samples);
float vkr_max_aniso(const VkrContext *c);                       /* 1 = not supported */
```

What each change needs:

| Change | Work |
|---|---|
| `scale` | `vkr_set_aspect` with the current aspect, drop pipelines (line width is fixed in them), `vkr_set_target` |
| `msaa` | Rebuild the scene pass (its shader depends on the count), `vkr_set_target` |
| `aniso` | Enable `samplerAnisotropy` whenever the GPU has it; wait for the GPU, destroy cached samplers |
| `crt`, `ink` | `make_crt` / `make_scene` the first time, then `vkr_set_target`. Ink must not switch off a scene pass that motion blur uses |
| `ink_p` | Nothing: sent every frame |

- [x] **Step 1: Write the failing test.** It draws the self-test's triangles. For each of scale 1 -> 2.25, MSAA 1 -> 4 -> 1, anisotropy 1 -> 16, CRT on/off and Ink on/off: change it live and compare the pixels with a context created at that setting through the environment. Expected: identical bytes (CRT with `noise=0,flicker=0`). Then switch between scale 1 and 2.25, and MSAA 1 and 4, 50 times: the device memory counted at allocation and free returns to its starting value. Last, `scale = 1000` returns 0, `vkr_get_settings` gives the old values, and drawing still works. Exit code 77 (skipped) without a Vulkan device.
- [x] **Step 2:** Run it. Expected: FAIL to link.
- [x] **Step 3:** Implement. Check sizes against `maxImageDimension2D` before freeing anything. On a later failure put the old values back and call `vkr_set_target` again. In `wgr.c`, `vkr_apply` returns 0.
- [x] **Step 4:** Run it plainly and with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`. Expected: pass, no validation message. If the layer is not installed, ask the user to install it, and say so in the PR if it never ran.
- [x] **Step 5:** Commit: `Renderer: change resolution, MSAA, filtering, CRT and Ink while running`

**Result (2026-12-10): done.** The pixels match a fresh start for every change, 50 switches return all device memory, and
a change that runs out of memory at any of its allocations goes back to the old settings. Eight deliberate breakages of
`vkr.c` each make the test fail. `wgr.c` was only checked for syntax, with stand-ins for Emscripten's headers.

The validation layer is not silent: the renderer already gave three kinds of message before this task, also at a plain
start, and they are left for a separate change. This task adds none.
- `VkShaderModuleCreateInfo-pCode-08740`: the shaders use demote-to-helper, which is not enabled on the device
- `vkCmdCopyBufferToImage-srcBuffer-00174`: the upload buffer lacks the transfer-source usage
- `VkImageViewCreateInfo-image-04441`: views (never used) of the transfer-only images `down` and `resolved`

For Task 5: call `vkr_apply` at the flip, on the drawing thread, holding no frame slot. After a 0, look at `vkr_width`:
0 means the old settings failed too, so set `s_w = s_h = 0` to have the target rebuilt at the next draw.
For Task 6: `ink_p` is 0..1, not percent. An unsupported MSAA count is refused (ask `vkr_msaa_ok` first), too much
anisotropy is lowered to the limit. CRT shows nothing at the guest's own resolution (480, 4:3), though it reads as on.

---

### Task 5: Apply requests between frames

**Files:**
- Modify: `src/vk/vkr_backend.c` (`hud_edges_on` 990, `follow_window` 2044, the flip at 2278), `src/main.c` (aspect parsing), toolkit `src/video/fb_present_sdl.c:328`, toolkit `src/video/fb_present.c`, `patches/xboxrecomp-local.patch`
- Create: `src/live_settings.h`

**Interfaces:**
- Consumes: Task 4's `vkr_apply`, `vkr_get_settings`
- Produces, in `live_settings.h`:

```c
void live_request(const VkrSettings *s);   /* any thread; a newer request replaces a waiting one */
int  live_result(VkrSettings *now);        /* 0 waiting, 1 applied, -1 refused; now = in use */
void live_set_aspect(const char *value);   /* "auto", "16:9", "21:9", "32:9", "0" */
void live_set_hud_edges(int on);
```

  and in the toolkit: `void xbox_FramebufferSetFullscreen(int on);` (any thread, done by the window thread) and `int xbox_FramebufferIsFullscreen(void);`

- [x] **Step 1:** Toolkit: add both functions. F11 and the new call share one code path. Commit on `ssxot/backports`, and regenerate the patch file the way the previous patch commit (`ba0d571`) did.
- [x] **Step 2:** Backend: one waiting request behind a mutex, applied in the flip next to `follow_window()`. Any change of aspect or HUD goes through the same place. Move `main.c`'s aspect parsing into one function used by both.
- [x] **Step 3:** Add a test hook in the style of `RECOMP_MBLUR_TEST`: `RECOMP_LIVE_TEST="<ms>:<name>=<value>,..."` sends requests at set times, using the names `res msaa aniso crt ink aspect hud fullscreen`.
- [x] **Step 4:** Run a race headless and change every setting once, then `res` five times within 50 ms. Expected: each logged once as applied, the five as one rebuild with the last value, no Vulkan error, and screenshots before and after that differ as they should.
- [x] **Step 5:** On a real window, press F11. Expected: `xbox_FramebufferIsFullscreen()` follows it (logged).
- [x] **Step 6:** Run ctest, then commit: `Live settings: apply changes between frames`

**Result (2026-12-10): done.** In a headless race every setting was changed once and applied once; five resolutions sent
over 120 ms gave one rebuild, and one above the GPU's limit was refused with the old one kept. The validation layer gave
only the three old kinds of message. F11 was tried on a Wayland window in a virtual compositor (`kwin_wayland --virtual`),
the key itself sent by a small preloaded library.

- A request waits until none newer has come for 50 ms, so `live_result` says 0 for a few frames after each step.
- The first use ever of an MSAA level compiles its shaders: up to 1.5 s in one frame. The driver keeps them, and later
  switches cost one frame of about 85 ms.
- The software renderer has no live settings: `live_result` is always -1.

For Task 6: the limits (`vkr_msaa_ok`, `vkr_max_aniso`) need the backend's renderer, which is private to
`vkr_backend.c`: add two small calls to `live_settings.h`. Before any request `live_result` already gives what is in use.
`xbox_FramebufferIsFullscreen()` gives the new value at once after a request. A build without Vulkan has no `live_*`.

---

### Task 6: The pages' rows

**Files:**
- Modify: `src/gfx_menu.c`, `src/gfx_menu.h`, `src/main.c` (load the settings at start), `CMakeLists.txt`
- Create: `tests/gfx_menu_test.c`

**Interfaces:**
- Consumes: Tasks 3, 4 and 5
- Produces, with no guest memory involved so it can be tested:

```c
typedef struct { const char *text; int disabled; } GfxRow;
int  gfx_rows(int page, GfxRow out[7]);        /* number of rows; 0 = no such page */
int  gfx_step(int page, int row, int how);     /* 1 = changed */
```

Page 0: RESOLUTION, ASPECT RATIO, FULLSCREEN, HUD AT EDGES, ANTI-ALIASING, TEXTURE FILTER, EFFECTS (text empty).
Page 1: CRT, INK & COLOR, COLOR, SHARPEN, LINES.

- [x] **Step 1: Write the failing test,** with stand-ins for the renderer and window calls, asserting:
  - page 0 has 7 rows, page 1 has 5, pages 2 and -1 have 0
  - Right on `2160P` changes nothing; A on `2160P` gives `AUTO`; Left on `AUTO` changes nothing
  - with a 4X limit, Right on `4X` changes nothing and A gives `OFF`
  - with MSAA 8X saved and a 4X limit, the row reads `4X`
  - COLOR, SHARPEN and LINES are disabled while Ink is off, and a step on them returns 0
  - after F11 (stand-in says windowed), FULLSCREEN reads `OFF`
  - when the renderer refuses, the row goes back to the old text and nothing is marked changed
  - row 7, row -1 and `how` 3 return 0
- [x] **Step 2:** Run it. Expected: FAIL to link.
- [x] **Step 3:** Implement. Auto resolution uses `RECOMP_RES_AUTO`, or 480 without it. `GfxSave` calls `settings_save()` and logs one warning when it fails, or when there is no `RECOMP_SETTINGS_INI`.
- [x] **Step 4:** Connect the three menu functions to it, removing Task 1's fixed row. Run ctest. Expected: all pass.
- [x] **Step 5:** Commit: `Graphics menu: rows, limits and saving`

**Result (2026-12-10): done.** The rows are in their own file, `src/gfx_rows.c`, so that the test builds without the
game's generated code; `gfx_menu.c` only talks to the menus. With Task 1's throwaway entry, A stepped RESOLUTION through
720P, 1080P and 1440P in the game: the label, the picture and `launcher.ini` followed, and the file's other lines stayed.

For Task 7:
- `GfxState` has one more number, `w`: 1 = the renderer has not answered yet, read again next frame.
- A change counts, and is saved, only once the renderer has taken it (50 ms and a few frames). A player who steps and
  presses B at once leaves before that, so **the Options page must call `GfxSave` when it opens, too**. It writes
  nothing when nothing is new.
- EFFECTS has an empty text, and `GfxStep` does nothing on it: the page's script opens the second page.

---

### Task 7: The menu pages (`tools/graphics_menu_mod.py`)

**Files:**
- Create: `tools/graphics_menu_mod.py`, `tests/graphics_menu_mod_test.py`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: Task 2's `Movie`; Task 1's menu functions and the page path its step 7 settled on
- Produces: `graphics_menu_mod.py GAME_DIR MODS_DIR` writes `MODS_DIR/graphics-menu/` with `mod.txt` and three members under `data/fe/screens/screens.viv|data/fe/screens/ssx/fe/options/`: `optionsmenu.big`, `graphics.big`, `effects.big`

Decisions:

- Options: the sixth button has position 5 (`m_tabIndex`). The unused sixth item of `kTransitions` becomes the way to the Graphics page.
- Each page is a copy of Options with `optionsmenu` renamed to `graphicmenu` or `effectsmenu` (same length), so two open screens never share a class.
- Each row has its label and a second text field, `value`, 230 units to the right. Row distance is 27 units on the Graphics page, and stays 37 on Effects.
- A page reads `GfxState` when it opens and after each step. While a change is waiting it reads again each frame.
- Left, Right and A call `GfxStep`. A on EFFECTS opens the second page. B calls `GfxSave`, then goes back.
- Options calls `GfxSave` when it opens: a change made just before B is saved there (see Task 6's result).
- Titles are the literal texts `Graphics` and `Effects`.

- [x] **Step 1: Write the failing tests:**
  - an archive without the Options screen: exit code not 0, and no `graphics-menu` folder left, even if an old one was there
  - with one script byte of Options changed: refused, with the reason
  - with `game/`: three members written, `Movie.check()` passes on each, the Options page has 6 buttons, Graphics 7 and Effects 5
  - two runs give the same bytes
- [x] **Step 2:** Run it. Expected: FAIL, no module.
- [x] **Step 3:** Implement. Build beside the old mod and swap it in whole, as the shop tool does.
- [x] **Step 4:** Run the tests. Expected: pass.
- [x] **Step 5:** Run headless: open both pages, go through every row with Left, Right and A, and take screenshots. Check by eye that nothing overlaps the artwork or leaves the screen at 4:3 and 16:9, and that `%`, `:` and `&` exist in the font. If seven rows do not fit, move TEXTURE FILTER to Effects (the spec's answer) in Tasks 6 and 7.
- [x] **Step 6:** Commit: `Graphics menu: the Options entry and its pages`

**Result (2026-12-10): done.** In the game, every row of both pages was stepped with Left, Right and A, and the values,
the picture and `launcher.ini` followed. Seven rows fit at 4:3 and 16:9, and `%`, `:` and `&` are in the font. What
differs from the decisions above:

- The tool knows the Options screen by its SHA-256, so any other version of it is refused.
- The way to a page is written in the entry's own script; `kTransitions` stays as it was.
- Rows are 30 units apart on Graphics (27 looked cramped, 33 put TRILINEAR on the boombox). The value is 205 units from
  the label there and 160 on Effects, where the labels are short.
- The value is beside the row, as a black and a grey text of which one is filled. Inside the row it was lost: the game
  makes a row's texts again when its look changes.
- The pages leave out the five bullet dots, which are one drawing made for five rows.

Not checked: how Left and Right sound (they use the game's own menu sound call, as Game Settings does).

---

### Task 8: Bundle, documentation, full check, pull request

**Files:**
- Modify: `tools/portable/make_bundle.sh:37`, `docs/MODS.md`, `README.md`

- [x] **Step 1:** In `make_bundle.sh`, make the mod after the shop preview. When `mods/graphics-menu` was not there before, add `graphics-menu` to `load-order.txt`.
- [x] **Step 2:** Check it on throwaway folders: a new folder has it on; an older folder gets it on and keeps its other lines; after the player turns it off, making the bundle again leaves it off.
- [x] **Step 3:** Document in `docs/MODS.md` how to make it by hand and how it works, and in `README.md` one line plus a screenshot of the Graphics page.
- [x] **Step 4:** Full headless check. Change every row, leave, quit, start again through the launcher. Expected: the values are there in the page, the ini and the picture. Then use all five original Options entries, including Reset Changes and Load Options. Expected: as before, and the graphics settings are unchanged by them.
- [x] **Step 5:** Run ctest for the port, and the toolkit's own tests. Expected: all pass.
- [x] **Step 6:** Commit, push, and open the pull request with `gh pr create -R fedetammaro/SSXOnTour-recomp`. It has: the work done, the main files, a functional improvement as the expected outcome, before and after screenshots (Options, Graphics, Effects), and what was not checked (Windows, web, Steam Deck).
- [x] **Step 7:** Ask the user to try it on the Steam Deck in Game Mode. Do not merge. Asked in PR #26, with a checklist.

**Result (2026-12-10): steps 1 to 5 done.** The bundle was made into throwaway folders (new, older, turned off) and
started with its own `Play SSX On Tour.sh`. Eleven values changed in the pages were all back in the pages, the ini and
the picture after a new start. Game Settings, Audio Settings, Controller, Reset Changes and Load Options work as with
the mod off, and leave the graphics settings alone. The port's 11 tests pass; 20 toolkit tests pass and 10 do not
build on Linux, the same as before the fullscreen calls.

---

## After all the tasks

- [ ] **TODO: the renderer's old Vulkan validation messages** (found in Task 4, older than this plan). On its own branch
  and pull request, after this one is merged. Done when `vkr_settings_test` gives no message under
  `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`.
  - `VkShaderModuleCreateInfo-pCode-08740`: enable `shaderDemoteToHelperInvocation` on the device
  - `vkCmdCopyBufferToImage-srcBuffer-00174`: give the upload buffer `VK_BUFFER_USAGE_TRANSFER_SRC_BIT`
  - `VkImageViewCreateInfo-image-04441`: make no views of the transfer-only images `down` and `resolved`
