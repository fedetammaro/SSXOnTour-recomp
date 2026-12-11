/* The shared graphics settings and launcher.ini (settings.h). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "settings.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define strdup _strdup
#else
#include <strings.h>
#endif

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const Choice k_res[] = {
    {"Auto (your monitor's height)", "", "AUTO"},
    {"480p (original, sharp pixels)", "480", "480P"},
    {"720p", "720", "720P"},
    {"1080p", "1080", "1080P"},
    {"1440p", "1440", "1440P"},
    {"2160p (4K)", "2160", "2160P"},
};
static const Choice k_aspect[] = {
    {"Auto (follows the window)", "auto", "AUTO"},
    {"16:9", "16:9", "16:9"},
    {"21:9", "21:9", "21:9"},
    {"32:9", "32:9", "32:9"},
    {"4:3 (original)", "0", "4:3"},
};
static const Choice k_onoff[] = {
    {"Off", "0", "OFF"},
    {"On", "1", "ON"},
};
static const Choice k_msaa[] = {
    {"Off", "0", "OFF"},
    {"2x MSAA", "2", "2X"},
    {"4x MSAA (smooth edges)", "4", "4X"},
    {"8x MSAA", "8", "8X"},
};
static const Choice k_aniso[] = {
    {"Trilinear", "0", "TRILINEAR"},
    {"4x anisotropic", "4", "4X"},
    {"8x anisotropic", "8", "8X"},
    {"16x anisotropic (sharpest)", "16", "16X"},
};
static const Choice k_pct[] = {
    {"Off (0 %)", "0", "0%"},
    {"25 %", "25", "25%"},
    {"50 %", "50", "50%"},
    {"75 %", "75", "75%"},
    {"100 %", "100", "100%"},
};

static const SettingDef k_defs[SET_COUNT] = {
    [SET_RESOLUTION]  = {"resolution", "RECOMP_RES", k_res, N(k_res), 0},
    [SET_ASPECT]      = {"aspect", "RECOMP_WIDESCREEN", k_aspect, N(k_aspect), 0},
    [SET_HUD_EDGES]   = {"hud_edges", "RECOMP_HUD_EDGES", k_onoff, N(k_onoff), 1},
    [SET_FULLSCREEN]  = {"fullscreen", "RECOMP_FULLSCREEN", k_onoff, N(k_onoff), 1},
    [SET_MSAA]        = {"msaa", "RECOMP_MSAA", k_msaa, N(k_msaa), 2},
    [SET_ANISO]       = {"aniso", "RECOMP_ANISO", k_aniso, N(k_aniso), 3},
    [SET_CRT]         = {"crt", "RECOMP_CRT", k_onoff, N(k_onoff), 0},
    [SET_INK]         = {"ink", "RECOMP_INK", k_onoff, N(k_onoff), 0},
    [SET_INK_COLOR]   = {"ink_color", "RECOMP_INK_COLOR", k_pct, N(k_pct), 4},
    [SET_INK_SHARPEN] = {"ink_sharpen", "RECOMP_INK_SHARPEN", k_pct, N(k_pct), 4},
    [SET_INK_LINES]   = {"ink_lines", "RECOMP_INK_LINES", k_pct, N(k_pct), 4},
};

typedef struct { char *key, *val; int changed; } Entry;

static Entry *s_kv;
static int s_n;
static char *s_path;

const SettingDef *settings_def(SettingId id) { return &k_defs[id]; }

/* ---- the keys in memory ---------------------------------------------------- */

static Entry *find(const char *key, size_t len)
{
    for (int i = 0; i < s_n; i++)
        if (strlen(s_kv[i].key) == len && !strncasecmp(s_kv[i].key, key, len))
            return &s_kv[i];
    return NULL;
}

static void store(const char *key, size_t len, const char *val, int changed)
{
    Entry *e = find(key, len);
    char *v = strdup(val);
    if (!v)
        return;
    if (!e) {
        Entry *grown = realloc(s_kv, (size_t)(s_n + 1) * sizeof *s_kv);
        char *k = malloc(len + 1);
        if (grown)
            s_kv = grown;
        if (!grown || !k) {
            free(k);
            free(v);
            return;
        }
        memcpy(k, key, len);
        k[len] = 0;
        e = &s_kv[s_n++];
        *e = (Entry){k, NULL, 0};
    }
    free(e->val);
    e->val = v;
    e->changed = changed;
}

const char *settings_text(const char *key)
{
    Entry *e = find(key, strlen(key));
    return e ? e->val : NULL;
}

void settings_set_text(const char *key, const char *val) { store(key, strlen(key), val, 1); }

int settings_get(SettingId id)
{
    const char *v = settings_text(k_defs[id].key);
    char *end;
    long i;
    if (!v)
        return k_defs[id].def;
    i = strtol(v, &end, 10);
    if (end == v || end[strspn(end, " \t")] || i < 0 || i >= k_defs[id].n)
        return k_defs[id].def;
    return (int)i;
}

static void set_index(SettingId id, int index, int changed)
{
    char b[16];
    snprintf(b, sizeof b, "%d", index);
    store(k_defs[id].key, strlen(k_defs[id].key), b, changed);
}

void settings_set(SettingId id, int index)
{
    if (index >= 0 && index < k_defs[id].n)
        set_index(id, index, 1);
}

void settings_load_env(void)
{
    for (int id = 0; id < SET_COUNT; id++) {
        const SettingDef *d = &k_defs[id];
        const char *v = getenv(d->env);
        /* Without the variable the game opens a window; the other rows' defaults are the game's own. */
        int index = !v && id == SET_FULLSCREEN ? 0 : d->def;
        for (int i = 0; v && i < d->n; i++)
            if (!strcmp(v, d->choices[i].value))
                index = i;
        set_index((SettingId)id, index, 0);
    }
}

/* ---- the file ---------------------------------------------------------------- */

/* The whole file as a string. NULL: errno says why (ENOENT = there is none). */
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *text = NULL, *grown;
    size_t n = 0, got;
    if (!f)
        return NULL;
    do {
        if (!(grown = realloc(text, n + 4097)))
            break;
        text = grown;
        n += got = fread(text + n, 1, 4096, f);
    } while (got);
    if (!grown || ferror(f)) {
        free(text);
        fclose(f);
        errno = EIO;
        return NULL;
    }
    fclose(f);
    text[n] = 0;
    return text;
}

/* Cuts the next line off *p (its line end removed); NULL at the end. */
static char *next_line(char **p)
{
    char *line = *p;
    size_t n = strcspn(line, "\n");
    if (!*line)
        return NULL;
    *p = line + n + (line[n] == '\n');
    line[n] = 0;
    line[strcspn(line, "\r")] = 0;
    return line;
}

static int is_launcher(const char *line) { return !strncasecmp(line, "[launcher]", 10); }

/* "key = value": the value and the key's length; NULL for any other line. */
static const char *split(const char *line, size_t *len)
{
    const char *eq = strchr(line, '=');
    if (!eq)
        return NULL;
    *len = (size_t)(eq - line);
    while (*len && (line[*len - 1] == ' ' || line[*len - 1] == '\t'))
        --*len;
    return eq + 1;
}

int settings_load(const char *path)
{
    char *text, *p, *line;
    int in_section = 0;
    while (s_n) {
        s_n--;
        free(s_kv[s_n].key);
        free(s_kv[s_n].val);
    }
    free(s_path);
    s_path = strdup(path);
    if (!(p = text = slurp(path)))
        return 0;
    while ((line = next_line(&p))) {
        size_t len;
        const char *val;
        if (*line == '[')
            in_section = is_launcher(line);
        else if (in_section && (val = split(line, &len)) && !find(line, len))   /* the first one counts */
            store(line, len, val, 0);
    }
    free(text);
    return 1;
}

/* Puts tmp in path's place in one step. */
static int replace_file(const char *tmp, const char *path)
{
#ifdef _WIN32
    return MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(tmp, path) == 0;
#endif
}

static void write_rest(FILE *f, char *written)
{
    for (int i = 0; i < s_n; i++)
        if (s_kv[i].changed && !written[i]) {
            fprintf(f, "%s=%s\n", s_kv[i].key, s_kv[i].val);
            written[i] = 1;
        }
}

static void write_merged(FILE *f, char *text, char *written)
{
    char *line;
    int in_section = 0, seen = 0;
    while (text && (line = next_line(&text))) {
        size_t len;
        Entry *e = NULL;
        if (*line == '[') {
            if (in_section)
                write_rest(f, written);
            in_section = is_launcher(line);
            seen |= in_section;
        } else if (in_section && split(line, &len)) {
            e = find(line, len);
        }
        if (e && e->changed && !written[e - s_kv]) {
            fprintf(f, "%s=%s\n", e->key, e->val);
            written[e - s_kv] = 1;
        } else {
            fprintf(f, "%s\n", line);
        }
    }
    if (!seen)
        fprintf(f, "[launcher]\n");
    write_rest(f, written);
}

int settings_save(void)
{
    char *path, *tmp = NULL, *text = NULL, *written = NULL;
    FILE *f = NULL;
    int ok = 0;
    if (!s_path)
        return 0;
#ifdef _WIN32
    path = strdup(s_path);
#else
    if (!(path = realpath(s_path, NULL)) && errno == ENOENT)    /* a link stays one */
        path = strdup(s_path);
#endif
    if (!path)
        return 0;
    errno = 0;
    text = slurp(path);
    if (!text && errno != ENOENT)
        goto out;
    tmp = malloc(strlen(path) + 5);
    written = calloc((size_t)s_n + 1, 1);
    if (!tmp || !written)
        goto out;
    sprintf(tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w")))
        goto out;
    write_merged(f, text, written);
    ok = !ferror(f);
    ok = fclose(f) == 0 && ok && replace_file(tmp, path);
    if (!ok)
        remove(tmp);
    for (int i = 0; ok && i < s_n; i++)
        s_kv[i].changed = 0;
out:
    free(path);
    free(tmp);
    free(text);
    free(written);
    return ok;
}
