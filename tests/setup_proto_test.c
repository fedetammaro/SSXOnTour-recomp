/* src/launcher/setup_proto.c: the setup driver's stdout lines and bin/setup-version. */
#include "../src/launcher/setup_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

    unlink(ver);
    rmdir(bin);
    rmdir(root);
    if (fails)
        return 1;
    printf("setup_proto_test: all passed\n");
    return 0;
}
