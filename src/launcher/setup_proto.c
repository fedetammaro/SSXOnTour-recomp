/* The setup driver's stdout protocol and bin/setup-version (setup_proto.h). */
#include "setup_proto.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_text(char *dst, size_t n, const char *src)
{
    size_t len = strcspn(src, "\r\n");
    if (len > n - 1)
        len = n - 1;
    memcpy(dst, src, len);
    dst[len] = 0;
}

/* A whole decimal number from s up to the end or a space; -1 when it is not one. */
static int number(const char *s, const char **end)
{
    long v = 0;
    const char *p = s;
    while (isdigit((unsigned char)*p) && v < 1000000)
        v = v * 10 + (*p++ - '0');
    if (p == s || (*p && *p != ' '))
        return -1;
    *end = p;
    return (int)v;
}

void setup_parse_line(const char *line, SetupLine *out)
{
    const char *p;
    memset(out, 0, sizeof *out);
    copy_text(out->text, sizeof out->text, line);
    if (!strncmp(out->text, "@@step ", 7)) {
        int n = number(out->text + 7, &p), total = n < 0 ? -1 : number(p + (*p == ' '), &p);
        if (n >= 1 && total >= n && *p == ' ') {
            out->kind = SP_STEP;
            out->step = n;
            out->total = total;
            memmove(out->text, p + 1, strlen(p + 1) + 1);
        }
    } else if (!strncmp(out->text, "@@progress ", 11)) {
        int v = number(out->text + 11, &p);
        if (v >= 0 && v <= 100 && !*p) {
            out->kind = SP_PROGRESS;
            out->percent = v;
        }
    } else if (!strncmp(out->text, "@@error ", 8)) {
        out->kind = SP_ERROR;
        memmove(out->text, out->text + 8, strlen(out->text + 8) + 1);
    } else if (!strncmp(out->text, "@@done ", 7)) {
        out->kind = SP_DONE;
        memmove(out->text, out->text + 7, strlen(out->text + 7) + 1);
    }
}

int setup_version_matches(const char *install_dir, const char *version)
{
    char path[PATH_MAX], line[256];
    FILE *f;
    int ok;
    if (snprintf(path, sizeof path, "%s/bin/setup-version", install_dir) >= (int)sizeof path
        || !(f = fopen(path, "r")))
        return 0;
    ok = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    if (!ok)
        return 0;
    line[strcspn(line, "\r\n")] = 0;
    return !strcmp(line, version);
}
