/* src/settings.c: defaults, bad values, what a save changes and keeps, a save that fails, RECOMP_* values. */
#include "../src/settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char root[256], ini[300];

static void put(const char *text)
{
    FILE *f = fopen(ini, "w");
    if (!f) { perror(ini); exit(2); }
    fputs(text, f);
    fclose(f);
}

/* The file is exactly this. */
static int is(const char *want)
{
    static char got[8192];
    size_t k = 0;
    FILE *f = fopen(ini, "r");
    if (f) {
        k = fread(got, 1, sizeof got - 1, f);
        fclose(f);
    }
    got[k] = 0;
    if (!strcmp(got, want))
        return 1;
    fprintf(stderr, "file is:\n%s", got);
    return 0;
}

static int msaa_of(const char *value)
{
    char text[64];
    snprintf(text, sizeof text, "[launcher]\nmsaa=%s\n", value);
    put(text);
    CHECK(settings_load(ini) == 1);
    return settings_get(SET_MSAA);
}

static void test_defaults(void)
{
    static const int def[SET_COUNT] = {0, 0, 1, 1, 2, 3, 0, 0, 4, 4, 4};
    CHECK(settings_load(ini) == 0);
    for (int i = 0; i < SET_COUNT; i++) {
        const SettingDef *d = settings_def((SettingId)i);
        CHECK(settings_get((SettingId)i) == def[i]);
        for (int k = 0; k < d->n; k++)
            CHECK(d->choices[k].label && d->choices[k].value && d->choices[k].menu);
    }
    CHECK(settings_text("game_dir") == NULL);
    CHECK(!strcmp(settings_def(SET_RESOLUTION)->choices[5].menu, "2160P"));
    CHECK(!strcmp(settings_def(SET_INK_LINES)->choices[1].menu, "25%"));
}

static void test_values(void)
{
    char big[4096] = "[launcher]\n", line[32];
    CHECK(msaa_of("1") == 1);
    CHECK(msaa_of("1 ") == 1);                          /* a space left by hand */
    CHECK(msaa_of("99") == 2);
    CHECK(msaa_of("-1") == 2);
    CHECK(msaa_of("abc") == 2);
    CHECK(msaa_of("") == 2);
    CHECK(msaa_of("4294967297") == 2);                  /* 1 if cut to 32 bits */
    settings_set(SET_MSAA, 4);                          /* no such choice */
    CHECK(settings_get(SET_MSAA) == 2);

    put("[other]\nmsaa=0\n[Launcher]\r\nMSAA = 3\r\ngame_dir=/a=b\r\n");
    CHECK(settings_load(ini) == 1);
    CHECK(settings_get(SET_MSAA) == 3);
    CHECK(settings_text("game_dir") && !strcmp(settings_text("game_dir"), "/a=b"));

    for (int i = 0; i < 200; i++) {                     /* a setting after many others */
        snprintf(line, sizeof line, "k%d=1\n", i);
        strcat(big, line);
    }
    strcat(big, "msaa=3\n");
    put(big);
    CHECK(settings_load(ini) == 1 && settings_get(SET_MSAA) == 3);
}

static void test_save(void)
{
    char link[320];
    struct stat st;

    put("[launcher]\ngame_dir=/games/x\nmsaa=1\nlog_level=2\nmy_key=x\n");
    settings_load(ini);
    settings_set(SET_MSAA, 3);
    put("[launcher]\ngame_dir=/games/x\nmsaa=1\nlog_level=4\nmy_key=x\n");   /* changed behind our back */
    CHECK(settings_save() == 1);
    CHECK(is("[launcher]\ngame_dir=/games/x\nmsaa=3\nlog_level=4\nmy_key=x\n"));

    put("[launcher]\nmsaa=0\n");                        /* saved rows are no longer marked */
    CHECK(settings_save() == 1);
    CHECK(is("[launcher]\nmsaa=0\n"));

    put("; mine\n[launcher]\nmsaa=1\n[other]\nmsaa=7\n");
    settings_load(ini);
    settings_set(SET_MSAA, 0);
    settings_set(SET_CRT, 1);
    settings_set_text("game_dir", "/games/y");
    CHECK(settings_save() == 1);
    CHECK(is("; mine\n[launcher]\nmsaa=0\ncrt=1\ngame_dir=/games/y\n[other]\nmsaa=7\n"));
    CHECK(!strcmp(settings_text("game_dir"), "/games/y"));

    unlink(ini);                                        /* the first run */
    settings_load(ini);
    settings_set(SET_ANISO, 1);
    CHECK(settings_save() == 1);
    CHECK(is("[launcher]\naniso=1\n"));

    put("[launcher]\nmsaa=1");                          /* no line end */
    settings_load(ini);
    settings_set(SET_CRT, 1);
    CHECK(settings_save() == 1);
    CHECK(is("[launcher]\nmsaa=1\ncrt=1\n"));

    snprintf(link, sizeof link, "%s/link.ini", root);   /* a link stays a link */
    CHECK(symlink(ini, link) == 0);
    settings_load(link);
    settings_set(SET_CRT, 0);
    CHECK(settings_save() == 1);
    CHECK(lstat(link, &st) == 0 && S_ISLNK(st.st_mode));
    CHECK(is("[launcher]\nmsaa=1\ncrt=0\n"));
    unlink(link);
}

static void test_save_fails(void)
{
    if (geteuid() == 0) {
        printf("settings: running as root, a read-only folder is not checked\n");
        return;
    }
    put("[launcher]\nmsaa=1\n");
    settings_load(ini);
    settings_set(SET_MSAA, 3);
    chmod(root, 0555);
    CHECK(settings_save() == 0);
    CHECK(is("[launcher]\nmsaa=1\n"));
    chmod(root, 0755);
    chmod(ini, 0000);                                   /* there, but not to be read: not a new file */
    CHECK(settings_save() == 0);
    chmod(ini, 0644);
    CHECK(is("[launcher]\nmsaa=1\n"));
    CHECK(settings_save() == 1);                        /* still marked: it can be tried again */
    CHECK(is("[launcher]\nmsaa=3\n"));
}

static void test_env(void)
{
    for (int i = 0; i < SET_COUNT; i++)
        unsetenv(settings_def((SettingId)i)->env);
    setenv("RECOMP_MSAA", "8", 1);
    setenv("RECOMP_HUD_EDGES", "0", 1);
    setenv("RECOMP_WIDESCREEN", "21:9", 1);
    setenv("RECOMP_ANISO", "3", 1);                     /* no such choice */
    put("[launcher]\nmsaa=1\n");
    settings_load(ini);
    settings_load_env();
    CHECK(settings_get(SET_MSAA) == 3);
    CHECK(settings_get(SET_HUD_EDGES) == 0);
    CHECK(settings_get(SET_ASPECT) == 2);
    CHECK(settings_get(SET_ANISO) == 3);
    CHECK(settings_get(SET_FULLSCREEN) == 0);           /* the game opens a window without it */
    CHECK(settings_save() == 1);                        /* nothing was changed by the player */
    CHECK(is("[launcher]\nmsaa=1\n"));
}

int main(void)
{
    snprintf(root, sizeof root, "%s/settings_test_%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    snprintf(ini, sizeof ini, "%s/launcher.ini", root);
    mkdir(root, 0755);
    CHECK(settings_save() == 0);                        /* nothing loaded: no file to write */
    test_defaults();
    test_values();
    test_save();
    test_save_fails();
    test_env();
    unlink(ini);
    CHECK(rmdir(root) == 0);                            /* no temporary file left */
    if (!fails)
        printf("settings: all checks passed\n");
    return fails != 0;
}
