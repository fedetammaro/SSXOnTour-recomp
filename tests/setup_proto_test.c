/* src/launcher/setup_proto.c: the setup driver's stdout lines and bin/setup-version. */
#include "../src/launcher/setup_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    SetupLine l;
    char big[600], root[256], bin[300], ver[320];

    setup_parse_line("@@step 3 9 Translating the game\n", &l);
    CHECK(l.kind == SP_STEP && l.step == 3 && l.total == 9);
    CHECK(!strcmp(l.text, "Translating the game"));

    setup_parse_line("@@progress 41", &l);
    CHECK(l.kind == SP_PROGRESS && l.percent == 41);
    setup_parse_line("@@progress 0", &l);
    CHECK(l.kind == SP_PROGRESS && l.percent == 0);
    setup_parse_line("@@progress 100\r\n", &l);
    CHECK(l.kind == SP_PROGRESS && l.percent == 100);

    /* Malformed protocol lines are shown as log text, as they came. */
    setup_parse_line("@@progress 140", &l);
    CHECK(l.kind == SP_LOG && !strcmp(l.text, "@@progress 140"));
    setup_parse_line("@@progress -1", &l);
    CHECK(l.kind == SP_LOG);
    setup_parse_line("@@progress 4x", &l);
    CHECK(l.kind == SP_LOG);
    setup_parse_line("@@progress", &l);
    CHECK(l.kind == SP_LOG);
    setup_parse_line("@@step x y", &l);
    CHECK(l.kind == SP_LOG && !strcmp(l.text, "@@step x y"));
    setup_parse_line("@@step 10 9 Too far", &l);
    CHECK(l.kind == SP_LOG);
    setup_parse_line("@@step 0 9 Zero", &l);
    CHECK(l.kind == SP_LOG);

    setup_parse_line("@@error The game files are not SSX On Tour.\n", &l);
    CHECK(l.kind == SP_ERROR && !strcmp(l.text, "The game files are not SSX On Tour."));
    setup_parse_line("@@done /a b\n", &l);
    CHECK(l.kind == SP_DONE && !strcmp(l.text, "/a b"));

    setup_parse_line("[12/340] Building C object foo.o\n", &l);
    CHECK(l.kind == SP_LOG && !strcmp(l.text, "[12/340] Building C object foo.o"));
    setup_parse_line("", &l);
    CHECK(l.kind == SP_LOG && !strcmp(l.text, ""));

    /* A line longer than the text field is cut, not overflowed. */
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = 0;
    memset(&l, 0x55, sizeof l);
    setup_parse_line(big, &l);
    CHECK(l.kind == SP_LOG && strlen(l.text) == sizeof l.text - 1);
    memcpy(big, "@@error ", 8);
    setup_parse_line(big, &l);
    CHECK(l.kind == SP_ERROR && strlen(l.text) == sizeof l.text - 1 - 8);   /* cut before the prefix goes */

    /* bin/setup-version, in a path with spaces. */
    snprintf(root, sizeof root, "%s/setup proto test %d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp",
             (int)getpid());
    mkdir(root, 0755);
    CHECK(!setup_version_matches(root, "1.2"));         /* no bin/setup-version */
    snprintf(bin, sizeof bin, "%s/bin", root);
    mkdir(bin, 0755);
    snprintf(ver, sizeof ver, "%s/setup-version", bin);
    put(ver, "1.2\n");
    CHECK(setup_version_matches(root, "1.2"));
    CHECK(!setup_version_matches(root, "1.3"));
    CHECK(!setup_version_matches(root, "1.2.1"));
    CHECK(!setup_version_matches(root, "1"));
    put(ver, "1.2");                                    /* no newline */
    CHECK(setup_version_matches(root, "1.2"));
    CHECK(!setup_version_matches("/nonexistent folder/x", "1.2"));

    /* What the folder holds: the setup page's words for it. */
    {
        char sub[400], play[400], conf[400], dir[300], got[PATH_MAX], iso[600];
        CHECK(setup_install_kind(root, "1.2") == SI_FOREIGN);     /* no Play script: not an install (as the driver) */
        snprintf(play, sizeof play, "%s/Play SSX On Tour.sh", root);
        put(play, "#!/bin/sh\n");
        CHECK(setup_install_kind(root, "1.2") == SI_SAME);
        CHECK(setup_install_kind(root, "1.3") == SI_OTHER_VERSION);
        unlink(ver);
        CHECK(setup_install_kind(root, "1.2") == SI_GAME);          /* the desktop route, or an older copy */
        unlink(play);
        CHECK(setup_install_kind(root, "1.2") == SI_FOREIGN);       /* an empty bin/ is still something */
        rmdir(bin);
        CHECK(setup_install_kind(root, "1.2") == SI_NEW);           /* empty */
        snprintf(sub, sizeof sub, "%s/missing", root);
        CHECK(setup_install_kind(sub, "1.2") == SI_NEW);
        snprintf(sub, sizeof sub, "%s/notes.txt", root);
        put(sub, "mine");
        CHECK(setup_install_kind(root, "1.2") == SI_FOREIGN);
        CHECK(setup_install_kind(sub, "1.2") == SI_FOREIGN);        /* a file */

        /* A folder picked with Browse that holds other files: the game goes in a new folder inside it. */
        snprintf(got, sizeof got, "%s", root);
        setup_pick_install(got, sizeof got, "1.2");
        snprintf(dir, sizeof dir, "%s/SSX On Tour", root);
        CHECK(!strcmp(got, dir));
        unlink(sub);
        snprintf(got, sizeof got, "%s", root);                      /* empty: used as it is */
        setup_pick_install(got, sizeof got, "1.2");
        CHECK(!strcmp(got, root));
        snprintf(sub, sizeof sub, "%s/missing", root);              /* a new folder: used as it is */
        snprintf(got, sizeof got, "%s", sub);
        setup_pick_install(got, sizeof got, "1.2");
        CHECK(!strcmp(got, sub));
        mkdir(bin, 0755);
        put(ver, "1.2\n");
        put(play, "#!/bin/sh\n");
        snprintf(got, sizeof got, "%s", root);                      /* an install: used as it is */
        setup_pick_install(got, sizeof got, "1.3");
        CHECK(!strcmp(got, root));
        snprintf(got, sizeof got, "/");
        setup_pick_install(got, sizeof got, "1.2");
        CHECK(!strcmp(got, "/SSX On Tour"));
        unlink(play);
        unlink(ver);
        rmdir(bin);

        /* The folder the last setup installed to, in ${XDG_CONFIG_HOME:-$HOME/.config}/ssxot-setup/install-path. */
        snprintf(dir, sizeof dir, "%s/Games SD/SSX On Tour", root);
        snprintf(sub, sizeof sub, "%s/Games SD", root);
        mkdir(sub, 0755);
        mkdir(dir, 0755);
        snprintf(conf, sizeof conf, "%s/conf home", root);
        setenv("XDG_CONFIG_HOME", conf, 1);
        CHECK(!setup_remembered_install(got, sizeof got));          /* no file */
        mkdir(conf, 0755);
        snprintf(sub, sizeof sub, "%s/ssxot-setup", conf);
        mkdir(sub, 0755);
        snprintf(play, sizeof play, "%s/install-path", sub);
        snprintf(got, sizeof got, "%s\n", dir);
        put(play, got);
        got[0] = 0;
        CHECK(setup_remembered_install(got, sizeof got) && !strcmp(got, dir));
        rmdir(dir);                                                 /* the folder is gone: not used */
        CHECK(!setup_remembered_install(got, sizeof got));
        unlink(play);
        /* The game files the last setup used, in game-path beside it: a folder or a disc image. */
        CHECK(!setup_remembered_game(got, sizeof got));             /* no file */
        snprintf(play, sizeof play, "%s/game-path", sub);
        snprintf(iso, sizeof iso, "%s/Games SD/SSX On Tour.iso", root);
        snprintf(got, sizeof got, "%s\n", iso);
        put(play, got);
        CHECK(!setup_remembered_game(got, sizeof got));             /* the image is gone: not used */
        put(iso, "x");
        CHECK(setup_remembered_game(got, sizeof got) && !strcmp(got, iso));
        CHECK(!setup_remembered_game(got, 8));                      /* too long for the caller */
        unlink(iso);
        mkdir(iso, 0755);
        CHECK(setup_remembered_game(got, sizeof got) && !strcmp(got, iso));
        rmdir(iso);
        put(play, "");
        CHECK(!setup_remembered_game(got, sizeof got));             /* an empty file */
        unlink(play);
        rmdir(sub);
        rmdir(conf);
        /* no XDG_CONFIG_HOME: $HOME/.config */
        unsetenv("XDG_CONFIG_HOME");
        setenv("HOME", root, 1);
        snprintf(sub, sizeof sub, "%s/.config", root);
        mkdir(sub, 0755);
        snprintf(sub, sizeof sub, "%s/.config/ssxot-setup", root);
        mkdir(sub, 0755);
        mkdir(dir, 0755);
        snprintf(play, sizeof play, "%s/install-path", sub);
        put(play, dir);
        CHECK(setup_remembered_install(got, sizeof got) && !strcmp(got, dir));
        unlink(play);
        rmdir(sub);
        snprintf(sub, sizeof sub, "%s/.config", root);
        rmdir(sub);
        rmdir(dir);
        snprintf(sub, sizeof sub, "%s/Games SD", root);
        rmdir(sub);
    }

    rmdir(root);
    if (fails)
        return 1;
    printf("setup_proto_test: all passed\n");
    return 0;
}
