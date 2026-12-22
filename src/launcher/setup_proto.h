/* The setup driver's stdout (tools/release/setup_in_container.sh), one line at
 * a time, and the version an install folder was built from. */
#ifndef SSXOT_SETUP_PROTO_H
#define SSXOT_SETUP_PROTO_H

#include <stddef.h>

typedef enum { SP_LOG, SP_STEP, SP_PROGRESS, SP_ERROR, SP_DONE } SetupLineKind;
typedef struct { SetupLineKind kind; int step, total, percent; char text[512]; } SetupLine;

/* "@@step n total text", "@@progress 0-100", "@@error text", "@@done folder";
 * anything else, malformed @@ lines included, is SP_LOG with the whole line.
 * The line end is dropped; text is cut to fit. */
void setup_parse_line(const char *line, SetupLine *out);

/* 1 when install_dir/bin/setup-version holds exactly version. */
int setup_version_matches(const char *install_dir, const char *version);

/* What an install folder holds, as the driver sees it: nothing (missing or empty), other
 * files (a file, or no "Play SSX On Tour.sh": the driver refuses it), a game without
 * bin/setup-version (the desktop route, an older portable copy), another version, this one. */
typedef enum { SI_NEW, SI_FOREIGN, SI_GAME, SI_OTHER_VERSION, SI_SAME } SetupInstallKind;
SetupInstallKind setup_install_kind(const char *dir, const char *version);

/* A folder picked for "Install to" that holds other files gets "/SSX On Tour" added. */
void setup_pick_install(char *dir, size_t n, const char *version);

/* The folder the last finished setup installed to (the driver writes it to
 * ${XDG_CONFIG_HOME:-$HOME/.config}/ssxot-setup/install-path). 1 when it is named and still exists. */
int setup_remembered_install(char *out, size_t n);

/* The game files (a folder or a disc image) the last setup used, from game-path beside it. */
int setup_remembered_game(char *out, size_t n);

#endif
