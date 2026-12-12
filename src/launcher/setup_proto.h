/* The setup driver's stdout (tools/release/setup_in_container.sh), one line at
 * a time, and the version an install folder was built from. */
#ifndef SSXOT_SETUP_PROTO_H
#define SSXOT_SETUP_PROTO_H

typedef enum { SP_LOG, SP_STEP, SP_PROGRESS, SP_ERROR, SP_DONE } SetupLineKind;
typedef struct { SetupLineKind kind; int step, total, percent; char text[512]; } SetupLine;

/* "@@step n total text", "@@progress 0-100", "@@error text", "@@done folder";
 * anything else, malformed @@ lines included, is SP_LOG with the whole line.
 * The line end is dropped; text is cut to fit. */
void setup_parse_line(const char *line, SetupLine *out);

/* 1 when install_dir/bin/setup-version holds exactly version. */
int setup_version_matches(const char *install_dir, const char *version);

#endif
