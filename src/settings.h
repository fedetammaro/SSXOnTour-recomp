/* The graphics settings the launcher and the game share: their choices, and
 * launcher.ini (section [launcher], one "key=choice number" line each).
 * Not thread-safe: use it from one thread. */
#ifndef SSXOT_SETTINGS_H
#define SSXOT_SETTINGS_H

typedef struct { const char *label, *value, *menu; } Choice;   /* launcher text, RECOMP_* value, in-game text */

typedef enum {
    SET_RESOLUTION, SET_ASPECT, SET_HUD_EDGES, SET_FULLSCREEN, SET_MSAA, SET_ANISO, SET_CRT,
    SET_INK, SET_INK_COLOR, SET_INK_SHARPEN, SET_INK_LINES, SET_COUNT
} SettingId;

typedef struct { const char *key, *env; const Choice *choices; int n, def; } SettingDef;

const SettingDef *settings_def(SettingId id);

/* Forgets what was loaded or set, and reads path. 0 = no file: the defaults. */
int settings_load(const char *path);
/* For a game started without the launcher: each row from its RECOMP_* variable. */
void settings_load_env(void);

int settings_get(SettingId id);             /* always a valid choice; the default for a bad value */
void settings_set(SettingId id, int index); /* marks the row changed; a bad index is ignored */

/* Other keys of the file (game_dir, ...). NULL = absent. Valid until the key is set again. */
const char *settings_text(const char *key);
void settings_set_text(const char *key, const char *val);

/* Writes the changed keys into the file as it is now and leaves its other lines alone.
 * 0 = failed: the file is untouched and the keys stay marked. */
int settings_save(void);

#endif
