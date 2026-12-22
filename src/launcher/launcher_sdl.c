/*
 * launcher (Linux) -- the SDL2 counterpart of launcher.c: pick the game
 * files and settings, then start the game.
 *
 * Same settings, same launcher.ini (section [launcher], same keys and
 * indices) and the same RECOMP_* hand-off as the Windows launcher, so an ini
 * carries over either way. Differences, all from what the Linux build of the
 * game can do:
 *  - no FPS counter or Audio output rows: the SDL game window does not read
 *    RECOMP_FPS_OVERLAY, and 5.1 output is XAudio2 only. Their keys in the
 *    ini are kept as they are.
 *  - Fullscreen is on by default (off on Windows): Steam's Game Mode leaves a
 *    plain window at its 640x480, and Auto aspect then follows that 4:3.
 *  - "Auto" resolution and aspect ratio are resolved here from the desktop
 *    the launcher is on (the aspect as RECOMP_ASPECT); main.c asks the
 *    monitor only on Windows.
 *  - no draw distance, shadow, HD texture, fast boot, debug menu or money
 *    rows: they need SSX 3's game code or packs.
 *  - RECOMP_USB_PADS is set to the number of controllers, as main.c does
 *    from XInput on Windows, so a second controller makes Multi Play.
 *  - the game's output goes to logs/ beside the game folder when the
 *    launcher has no terminal, as the Windows game does when double-clicked.
 *
 * The widgets are drawn here (SDL2 has none): text with SDL2_ttf in the
 * desktop's sans-serif font (fontconfig), the folder picker is zenity or
 * kdialog, and the path can always be typed.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <SDL.h>
#include <SDL_ttf.h>
#include "mods_list.h"
#include "monitor_aspect.h"
#include "setup_proto.h"
#include "../settings.h"
#include <fontconfig/fontconfig.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define GAME_EXE   "ssxot_recomp"
#define TITLE_ID   0x45410082u      /* SSX On Tour */
#define XBE_ENTRY_KEY_RETAIL 0xA8FC57ABu   /* the header's entry point is XORed with one */
#define XBE_ENTRY_KEY_DEBUG  0x94859D4Bu
#define WIN_W      560

static const Choice k_loglevel[] = {
    {"Errors only", "error"},
    {"Warnings and errors", "warn"},
    {"Normal (what you did, and problems)", "info"},
    {"Detailed (for bug reports)", "debug"},
    {"Everything (large logs)", "trace"},
};

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- settings: launcher.ini ---------------------------------------------- */

static char s_dir[PATH_MAX];        /* the launcher's folder */
static char s_ini[PATH_MAX];

static int ini_int(const char *key, int def)
{
    const char *v = settings_text(key);
    return v && *v ? atoi(v) : def;
}

static void ini_set_int(const char *key, int v)
{
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    settings_set_text(key, b);
}

/* ---- the form's state ---------------------------------------------------- */

static char s_path[PATH_MAX];
static int s_set[SET_COUNT];         /* the display rows: choice numbers (settings.h) */
static int s_skipintro;
static int s_loglevel = 2;
static int s_game_ok;
static char s_status[512];

static int file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int dir_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Reads the XBE certificate (title id, name) and the entry point, which tells
 * builds with one title id apart. 0 = not an XBE. */
static int read_xbe(const char *path, unsigned *title_id, unsigned *entry, char *name, size_t name_size)
{
    unsigned char hdr[0x180], cert[0xA0];
    unsigned base, cert_va;
    FILE *f = fopen(path, "rb");
    int i;
    if (!f)
        return 0;
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr || memcmp(hdr, "XBEH", 4)) {
        fclose(f);
        return 0;
    }
    memcpy(&base, hdr + 0x104, 4);
    memcpy(&cert_va, hdr + 0x118, 4);
    memcpy(entry, hdr + 0x128, 4);
    if (cert_va < base || fseek(f, (long)(cert_va - base), SEEK_SET)
        || fread(cert, 1, sizeof cert, f) != sizeof cert) {
        fclose(f);
        return 0;
    }
    fclose(f);
    memcpy(title_id, cert + 8, 4);
    {
        /* the UTF-16 title name as UTF-8 ("SSX\u2122 On Tour") */
        size_t o = 0;
        for (i = 0; i < 40; i++) {
            unsigned c = (unsigned)(cert[0xC + i * 2] | cert[0xD + i * 2] << 8), lo;
            int len;
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < 40
                && (lo = (unsigned)(cert[0xE + i * 2] | cert[0xF + i * 2] << 8)) >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);   /* a surrogate pair */
                i++;
            } else if (c >= 0xD800 && c < 0xE000) {
                c = 0xFFFD;                                           /* a lone half */
            }
            len = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
            if (!c || o + (size_t)len >= name_size)
                break;
            if (len == 1) {
                name[o++] = (char)c;
            } else if (len == 2) {
                name[o++] = (char)(0xC0 | c >> 6);
                name[o++] = (char)(0x80 | (c & 0x3F));
            } else if (len == 3) {
                name[o++] = (char)(0xE0 | c >> 12);
                name[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
                name[o++] = (char)(0x80 | (c & 0x3F));
            } else {
                name[o++] = (char)(0xF0 | c >> 18);
                name[o++] = (char)(0x80 | ((c >> 12) & 0x3F));
                name[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
                name[o++] = (char)(0x80 | (c & 0x3F));
            }
        }
        name[o] = 0;
    }
    return 1;
}

/* Fills the status line; returns 1 when the folder can be played. Xbox file
 * names are case-insensitive and a rip can carry either spelling, so both
 * are tried. */
static int check_game(const char *dir, char *msg, size_t n)
{
    char xbe[PATH_MAX + 16], data[PATH_MAX + 8], name[164];   /* 40 UTF-16 units as UTF-8 */
    unsigned id = 0, entry = 0;
    if (!*dir) {
        snprintf(msg, n, "Choose the folder of your SSX On Tour game files (the one with default.xbe).");
        return 0;
    }
    snprintf(xbe, sizeof xbe, "%s/default.xbe", dir);
    if (!file_exists(xbe))
        snprintf(xbe, sizeof xbe, "%s/DEFAULT.XBE", dir);
    if (!file_exists(xbe)) {
        snprintf(msg, n, "No default.xbe in this folder. Pick the folder that holds default.xbe and data/.");
        return 0;
    }
    if (!read_xbe(xbe, &id, &entry, name, sizeof name)) {
        snprintf(msg, n, "default.xbe could not be read (not an Xbox executable?).");
        return 0;
    }
    snprintf(data, sizeof data, "%s/data", dir);
    if (!dir_exists(data))
        snprintf(data, sizeof data, "%s/DATA", dir);
    if (!dir_exists(data)) {
        snprintf(msg, n, "Found %s, but the data/ folder next to it is missing.", name);
        return 0;
    }
    if (id != TITLE_ID) {
        snprintf(msg, n, "This is %s (title %08X). This build needs SSX On Tour (45410082).",
                 *name ? name : "another game", id);
        return 0;
    }
    if ((entry ^ XBE_ENTRY_KEY_RETAIL) != VA(0x001A2C40) && (entry ^ XBE_ENTRY_KEY_DEBUG) != VA(0x001A2C40)) {
        snprintf(msg, n, "This is another build of SSX On Tour than this program was made for (" SSX3_BUILD_NAME
                 "). docs/BRINGUP.md says what a port to it involves.");
        return 0;
    }
    snprintf(msg, n, "Found %s (" SSX3_BUILD_NAME "). Ready to play.", name);
    return 1;
}

static int s_setup_mode;               /* --setup: the setup page instead of the settings */
static void setup_check(void);

static void update_status(void)
{
    if (s_setup_mode)
        setup_check();
    else
        s_game_ok = check_game(s_path, s_status, sizeof s_status);
}

static void load_settings(void)
{
    const char *dir = settings_text("game_dir");
    if (dir && *dir) {
        snprintf(s_path, sizeof s_path, "%s", dir);
    } else {
        /* First run: a game/ folder next to the launcher, or one level up
         * (build-linux/launcher inside the source tree). */
        static const char *cands[] = { "%s/game", "%s/../game" };
        for (int i = 0; i < N(cands); i++) {
            char cand[PATH_MAX], xbe[PATH_MAX + 16], real[PATH_MAX];
            snprintf(cand, sizeof cand, cands[i], s_dir);
            snprintf(xbe, sizeof xbe, "%s/default.xbe", cand);
            if (file_exists(xbe) && realpath(cand, real)) {
                snprintf(s_path, sizeof s_path, "%s", real);
                break;
            }
        }
    }
    for (int i = 0; i < SET_COUNT; i++)
        s_set[i] = settings_get((SettingId)i);
    s_skipintro = ini_int("skip_intro", 1);
    s_loglevel = ini_int("log_level", 2);
    update_status();
}

static void save_settings(void)
{
    settings_set_text("game_dir", s_path);
    for (int i = 0; i < SET_COUNT; i++)
        settings_set((SettingId)i, s_set[i]);
    ini_set_int("skip_intro", s_skipintro);
    ini_set_int("log_level", s_loglevel);
    if (!settings_save())
        fprintf(stderr, "launcher: the settings could not be saved to %s\n", s_ini);
}

/* ---- helpers that run other programs ----------------------------------- */

/* Runs argv[0] from PATH, its stdout into out. Returns the exit status, or
 * -1 when it could not be started (not installed). */
static int run_capture(char *const argv[], char *out, size_t n)
{
    posix_spawn_file_actions_t fa;
    int fds[2], status = -1;
    size_t got = 0;
    ssize_t r;
    pid_t pid;

    out[0] = 0;
    if (pipe(fds))
        return -1;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    if (posix_spawnp(&pid, argv[0], &fa, NULL, argv, environ)) {
        posix_spawn_file_actions_destroy(&fa);
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    while (got + 1 < n && (r = read(fds[0], out + got, n - 1 - got)) > 0)
        got += (size_t)r;
    out[got] = 0;
    close(fds[0]);
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    out[strcspn(out, "\n")] = 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void spawn_detached(char *const argv[])
{
    pid_t pid;
    if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) == 0)
        waitpid(pid, NULL, WNOHANG);
}

/* A folder (or, with iso, an .iso file) from zenity or kdialog into out,
 * starting at cur. Returns 1 when one was picked, 0 when cancelled, -1 when
 * neither dialog is installed. */
static int pick_path(char *out, size_t n, const char *cur, const char *title, int iso)
{
    char start[PATH_MAX + 2], ztitle[256];
    int rc;

    snprintf(start, sizeof start, "%s/", *cur ? cur : getenv("HOME") ? getenv("HOME") : "/");
    snprintf(ztitle, sizeof ztitle, "--title=%s", title);
    if (iso) {
        char *zen[] = { "zenity", "--file-selection", ztitle, "--filename", start,
                        "--file-filter=Xbox disc image (*.iso) | *.iso *.ISO", NULL };
        rc = run_capture(zen, out, n);
    } else {
        char *zen[] = { "zenity", "--file-selection", "--directory", ztitle, "--filename", start, NULL };
        rc = run_capture(zen, out, n);
    }
    if (rc < 0) {
        char *kd_dir[] = { "kdialog", "--getexistingdirectory", start, "--title", (char *)title, NULL };
        char *kd_iso[] = { "kdialog", "--getopenfilename", start, "*.iso *.ISO|Xbox disc image",
                           "--title", (char *)title, NULL };
        rc = run_capture(iso ? kd_iso : kd_dir, out, n);
    }
    return rc < 0 ? -1 : rc == 0 && *out;
}

/* Picked the disc's root with the game one level down? Use that folder. */
static void into_game_dir(char *dir, size_t n)
{
    char xbe[PATH_MAX + 16], sub[PATH_MAX + 24];
    snprintf(xbe, sizeof xbe, "%s/default.xbe", dir);
    snprintf(sub, sizeof sub, "%s/game/default.xbe", dir);
    if (!file_exists(xbe) && file_exists(sub))
        strncat(dir, "/game", n - strlen(dir) - 1);
}

static void browse(void)
{
    char out[PATH_MAX];
    int rc = pick_path(out, sizeof out, s_path,
                       "Choose the SSX On Tour game folder (with default.xbe and data)", 0);

    if (rc < 0) {
        snprintf(s_status, sizeof s_status,
                 "No folder dialog found (install zenity or kdialog). Type the path in the box above.");
        s_game_ok = 0;
        return;
    }
    if (rc == 0)
        return;                         /* cancelled */
    into_game_dir(out, sizeof out);
    snprintf(s_path, sizeof s_path, "%s", out);
    update_status();
}

/* The game writes nothing but stdout/stderr; logs/ beside the game folder is
 * where the Windows game puts its log when it has no console. */
static void logs_dir(char *out, size_t n)
{
    char base[PATH_MAX], *slash;
    if (!*s_path || !realpath(s_path, base))
        snprintf(base, sizeof base, "%s/x", s_dir);
    if ((slash = strrchr(base, '/')) != NULL && slash != base)
        *slash = 0;
    snprintf(out, n, "%s/logs", base);
}

/* ---- controllers --------------------------------------------------------- */

static char s_pads[4][160];
/* Kept open while attached: the power level needs an open device, and
 * opening some pads every second resets their lights. */
static SDL_GameController *s_opened[16];

static SDL_GameController *opened(int device)
{
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(device);
    int i, free_slot = -1;
    for (i = 0; i < N(s_opened); i++) {
        if (s_opened[i] && !SDL_GameControllerGetAttached(s_opened[i])) {
            SDL_GameControllerClose(s_opened[i]);
            s_opened[i] = NULL;
        }
        if (s_opened[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(s_opened[i])) == id)
            return s_opened[i];
        if (!s_opened[i] && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        return NULL;
    return s_opened[free_slot] = SDL_GameControllerOpen(device);
}

static void update_pads(void)
{
    int slot = 0;
    for (int i = 0; i < SDL_NumJoysticks() && slot < 4; i++) {
        SDL_GameController *c;
        const char *kind = "Controller", *power = "", *name;
        if (!SDL_IsGameController(i))
            continue;
        switch (SDL_GameControllerTypeForIndex(i)) {
        case SDL_CONTROLLER_TYPE_XBOX360:
        case SDL_CONTROLLER_TYPE_XBOXONE:             kind = "Xbox controller"; break;
        case SDL_CONTROLLER_TYPE_PS3:
        case SDL_CONTROLLER_TYPE_PS4:
        case SDL_CONTROLLER_TYPE_PS5:                 kind = "PlayStation controller"; break;
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: kind = "Switch Pro controller"; break;
        default: break;
        }
        name = SDL_GameControllerNameForIndex(i);
        c = opened(i);
        if (c) {
            switch (SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(c))) {
            case SDL_JOYSTICK_POWER_WIRED:  power = ", wired"; break;
            case SDL_JOYSTICK_POWER_FULL:
            case SDL_JOYSTICK_POWER_MAX:    power = ", battery full"; break;
            case SDL_JOYSTICK_POWER_MEDIUM: power = ", battery medium"; break;
            case SDL_JOYSTICK_POWER_LOW:    power = ", battery low"; break;
            case SDL_JOYSTICK_POWER_EMPTY:  power = ", battery empty"; break;
            default: break;
            }
        }
        snprintf(s_pads[slot], sizeof s_pads[0], "Player %d:  %s connected%s%s%s%s", slot + 1, kind,
                 power, name ? " (" : "", name ? name : "", name ? ")" : "");
        slot++;
    }
    for (int i = slot; i < 4; i++) {
        if (i == 0)
            snprintf(s_pads[i], sizeof s_pads[0], "Player 1:  keyboard (no controller connected)");
        else
            snprintf(s_pads[i], sizeof s_pads[0], "Player %d:  -", i + 1);
    }
}

static int pad_count(void)
{
    int n = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        n += SDL_IsGameController(i) != 0;
    return n;
}

/* ---- launch -------------------------------------------------------------- */

static void env_set(const char *k, const char *v)
{
    if (v)
        setenv(k, v, 1);
    else
        unsetenv(k);
}

static const char *pick(const Choice *c, int n, int i)
{
    return i >= 0 && i < n ? c[i].value : NULL;
}

/* The RECOMP_* value of a display row. */
static const char *chosen(SettingId id) { return settings_def(id)->choices[s_set[id]].value; }

static SDL_Window *s_win;
/* The window class the launcher gave itself through the environment, which
 * the game must not inherit: its window would then be "ssxot-launcher". */
static int s_set_wmclass;

static void message(const char *text)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SSX On Tour", text, s_win);
}

/* Replaces the launcher with the game, which inherits its settings through
 * the environment. Returns only on failure. */
/* The game's working directory holds game/, mods/ and keys.ini: the bundle's
 * folder (the launcher is in its bin/), or the source tree (build-linux/'s parent). */
static void game_cwd(char *out, size_t n)
{
    char here[PATH_MAX + 16], up[PATH_MAX + 32];
    snprintf(out, n, "%s", s_dir);
    snprintf(here, sizeof here, "%s/game", s_dir);
    snprintf(up, sizeof up, "%s/../game", s_dir);
    if (!dir_exists(here) && dir_exists(up))
        snprintf(out, n, "%s/..", s_dir);
}

/* ---- asset mods: mods/load-order.txt, read by the game (docs/MODS.md) ----- */

static ModEntry s_mods[MODS_LIST_MAX];
static int s_nmods;

/* The folder the game reads: RECOMP_MODS_DIR (from the game's folder) or mods/. */
static void mods_dir(char *out, size_t n)
{
    const char *e = getenv("RECOMP_MODS_DIR");
    char cwd[PATH_MAX + 16];
    game_cwd(cwd, sizeof cwd);
    if (e && *e == '/')
        snprintf(out, n, "%s", e);
    else
        snprintf(out, n, "%s/%s", cwd, e && *e ? e : "mods");
}

static void mods_scan(void)
{
    char dir[PATH_MAX + 16];
    mods_dir(dir, sizeof dir);
    s_nmods = mods_list_scan(dir, s_mods, MODS_LIST_MAX);
}

static void mods_save(void)
{
    char dir[PATH_MAX + 16];
    mods_dir(dir, sizeof dir);
    mods_list_save(dir, s_mods, s_nmods);
}

static void open_mods(void)
{
    char dir[PATH_MAX + 16];
    mods_dir(dir, sizeof dir);
    mkdir(dir, 0755);
    {
        char *argv[] = { "xdg-open", dir, NULL };
        spawn_detached(argv);
    }
}

/* Before exec: the window goes, and the window class the game must not inherit. */
static void leave_sdl(void)
{
    SDL_DestroyWindow(s_win);
    s_win = NULL;
    TTF_Quit();
    SDL_Quit();
    if (s_set_wmclass) {
        unsetenv("SDL_VIDEO_WAYLAND_WMCLASS");
        unsetenv("SDL_VIDEO_X11_WMCLASS");
    }
}

static void play(void)
{
    char exe[PATH_MAX + 16], cwd[PATH_MAX + 16], buf[64];
    SDL_DisplayMode dm;
    int have_dm;

    snprintf(exe, sizeof exe, "%s/%s", s_dir, GAME_EXE);
    if (access(exe, X_OK)) {
        message(GAME_EXE " was not found next to the launcher.\n"
                "Keep the launcher in the same folder as " GAME_EXE ".");
        return;
    }
    save_settings();
    /* --play has no window: the main display then. */
    have_dm = SDL_GetDesktopDisplayMode(s_win ? SDL_GetWindowDisplayIndex(s_win) : 0, &dm) == 0 && dm.h > 0;

    env_set("RECOMP_GAME_DIR", s_path);
    env_set("RECOMP_KEYBOARD", "1");
    env_set("RECOMP_SETTINGS_INI", s_ini);      /* the game's own menu saves there */
    snprintf(buf, sizeof buf, "%d", have_dm ? dm.h : 0);
    env_set("RECOMP_RES_AUTO", have_dm && dm.h >= 480 ? buf : NULL);
    env_set("RECOMP_RES", s_set[SET_RESOLUTION] > 0 ? chosen(SET_RESOLUTION) : getenv("RECOMP_RES_AUTO"));
    env_set("RECOMP_WIDESCREEN", chosen(SET_ASPECT));
    env_set("RECOMP_ASPECT",
            s_set[SET_ASPECT] == 0 && have_dm && monitor_aspect(dm.w, dm.h, buf, sizeof buf) ? buf : NULL);
    env_set("RECOMP_HUD_EDGES", s_set[SET_HUD_EDGES] ? NULL : "0");
    env_set("RECOMP_FULLSCREEN", s_set[SET_FULLSCREEN] ? "1" : NULL);
    env_set("RECOMP_MSAA", chosen(SET_MSAA));
    env_set("RECOMP_ANISO", chosen(SET_ANISO));
    env_set("RECOMP_CRT", s_set[SET_CRT] ? "1" : NULL);
    env_set("RECOMP_INK", s_set[SET_INK] ? "1" : NULL);
    for (int i = SET_INK_COLOR; i <= SET_INK_LINES; i++)
        env_set(settings_def((SettingId)i)->env, s_set[SET_INK] ? chosen((SettingId)i) : NULL);
    env_set("RECOMP_SKIP_INTRO", s_skipintro ? "1" : "0");
    env_set("RECOMP_LOG_LEVEL", pick(k_loglevel, N(k_loglevel), s_loglevel));
    if (!getenv("RECOMP_USB_PADS")) {
        int pads = pad_count();
        snprintf(buf, sizeof buf, "%d", pads < 1 ? 1 : pads > 4 ? 4 : pads);
        env_set("RECOMP_USB_PADS", buf);
    }

    game_cwd(cwd, sizeof cwd);
    mods_save();

    if (!isatty(STDERR_FILENO)) {
        char logs[PATH_MAX], path[PATH_MAX + 64];
        time_t t = time(NULL);
        struct tm tm;
        int fd;
        logs_dir(logs, sizeof logs);
        mkdir(logs, 0755);
        localtime_r(&t, &tm);
        snprintf(path, sizeof path, "%s/ssxot_%04d%02d%02d-%02d%02d%02d_stderr.txt", logs,
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) >= 0) {
            dup2(fd, STDERR_FILENO);
            close(fd);
        }
        if ((fd = open("/dev/null", O_WRONLY)) >= 0) {
            dup2(fd, STDOUT_FILENO);
            close(fd);
        }
    }

    if (chdir(cwd)) {
        message("Could not enter the game's folder.");
        return;
    }
    leave_sdl();
    {
        char *argv[] = { exe, NULL };
        execv(exe, argv);
    }
    fprintf(stderr, "launcher: could not start %s: %s\n", exe, strerror(errno));
    exit(1);
}

static void open_logs(void)
{
    char logs[PATH_MAX];
    logs_dir(logs, sizeof logs);
    if (!dir_exists(logs)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "SSX On Tour",
                                 "No logs yet: they appear after the game has been started "
                                 "from the launcher without a terminal.", s_win);
        return;
    }
    {
        char *argv[] = { "xdg-open", logs, NULL };
        spawn_detached(argv);
    }
}

/* ---- the setup: --setup <bundle dir> -------------------------------------- */

/* The AppImage starts the launcher with --setup "$APPDIR/bundle"; the page
 * runs the bundle's tools/release/setup_in_container.sh (its stdout protocol
 * in setup_proto.h) and shows how far it got. */
enum { SS_IDLE, SS_RUNNING, SS_ERROR, SS_DONE };

static char s_bundle[PATH_MAX], s_version[64], s_install[PATH_MAX], s_work[PATH_MAX];
static char s_install_status[PATH_MAX + 128];
static int s_install_ok, s_setup = SS_IDLE;
static pid_t s_drv = -1;                /* the driver, leader of its own process group */
static int s_drv_fd = -1;               /* its stdout and stderr, non-blocking */
static int s_drv_reaped, s_drv_status;  /* it exited (its status), its output may still come */
static Uint32 s_drain_until;            /* then: read until end of file, at most until this */
static char s_drv_buf[1024];
static size_t s_drv_len;
static int s_step, s_total, s_percent;
static char s_step_text[512], s_setup_msg[512], s_done_dir[512];
static char s_log[6][512];              /* the last log lines, oldest first */

static int has_iso_suffix(const char *p)
{
    size_t n = strlen(p);
    return n > 4 && !strcasecmp(p + n - 4, ".iso");
}

/* "Game files" and "Install to" rows, checked as they are typed. */
static void setup_check(void)
{
    char p[PATH_MAX];
    struct stat st;

    if (!*s_path) {
        snprintf(s_status, sizeof s_status, "Choose your SSX On Tour game files: the folder with "
                 "default.xbe, or a disc image (.iso).");
        s_game_ok = 0;
    } else if (has_iso_suffix(s_path) && file_exists(s_path)) {
        snprintf(s_status, sizeof s_status, "A disc image. The setup checks that it is SSX On Tour.");
        s_game_ok = 1;
    } else if ((s_game_ok = check_game(s_path, s_status, sizeof s_status))) {
        snprintf(s_status, sizeof s_status, "Found SSX On Tour. Ready to build.");
    }

    s_install_ok = 0;
    if (s_install[0] != '/') {
        snprintf(s_install_status, sizeof s_install_status,
                 "Type the full path of the folder, starting with /.");
        return;
    }
    /* Ruling 1: the folder, or the nearest parent that exists, must be writable. */
    snprintf(p, sizeof p, "%s", s_install);
    while (stat(p, &st) != 0) {
        char *slash = strrchr(p, '/');
        slash[slash == p] = 0;          /* "/a" becomes "/", which exists */
    }
    if (!S_ISDIR(st.st_mode)) {
        snprintf(s_install_status, sizeof s_install_status, "%s is a file, not a folder.", p);
        return;
    }
    if (access(p, W_OK | X_OK)) {
        snprintf(s_install_status, sizeof s_install_status,
                 "You cannot write to %s. Pick a folder of your own, for example in your home folder.", p);
        return;
    }
    s_install_ok = 1;
    switch (setup_install_kind(s_install, s_version)) {
    case SI_SAME:
        snprintf(s_install_status, sizeof s_install_status,
                 "This version (%s) is already installed there. Building again replaces it.", s_version);
        break;
    case SI_OTHER_VERSION:
        snprintf(s_install_status, sizeof s_install_status, "A different version is installed there. "
                 "Update keeps your settings, mod order and saves.");
        break;
    case SI_GAME:
        snprintf(s_install_status, sizeof s_install_status, "A game is already installed there. "
                 "Build replaces it and keeps your settings, mod order and saves.");
        break;
    case SI_FOREIGN:
        snprintf(s_install_status, sizeof s_install_status,
                 "This folder already holds other files. Pick an empty folder or a new name.");
        s_install_ok = 0;
        break;
    case SI_NEW:
        snprintf(s_install_status, sizeof s_install_status, "The game will be installed in this folder.");
        break;
    }
}

static const char *build_label(void)
{
    char ver[PATH_MAX + 32];
    snprintf(ver, sizeof ver, "%s/bin/setup-version", s_install);
    return !s_install_ok || !file_exists(ver) ? "Build"
           : setup_version_matches(s_install, s_version) ? "Build again" : "Update";
}

static void setup_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void setup_fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_setup_msg, sizeof s_setup_msg, fmt, ap);
    va_end(ap);
    s_setup = SS_ERROR;
}

static void setup_start(void)
{
    char drv[PATH_MAX + 64];
    char *argv[] = { drv, s_path, s_install, NULL };
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    int fds[2], rc;
    /* The driver's environment: ours with SSXOT_BUNDLE, which Play's game must not inherit. */
    static char bundle_var[PATH_MAX + 16];
    char **env;
    size_t ne = 0, k = 0;

    snprintf(drv, sizeof drv, "%s/ssxot-recomp/tools/release/setup_in_container.sh", s_bundle);
    s_step = s_total = s_percent = 0;
    s_step_text[0] = s_setup_msg[0] = s_done_dir[0] = 0;
    memset(s_log, 0, sizeof s_log);
    s_drv_len = 0;
    s_drv_reaped = 0;
    while (environ[ne])
        ne++;
    if (!(env = malloc((ne + 2) * sizeof *env))) {
        setup_fail("The setup could not be started: out of memory.");
        return;
    }
    snprintf(bundle_var, sizeof bundle_var, "SSXOT_BUNDLE=%s", s_bundle);
    for (size_t i = 0; i < ne; i++)
        if (strncmp(environ[i], "SSXOT_BUNDLE=", 13))
            env[k++] = environ[i];
    env[k++] = bundle_var;
    env[k] = NULL;
    if (pipe2(fds, O_CLOEXEC)) {
        free(env);
        setup_fail("The setup could not be started: %s", strerror(errno));
        return;
    }
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&fa, fds[1], STDERR_FILENO);
    /* Its own process group, so stopping it also stops podman and ninja under it. */
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&at, 0);
    rc = posix_spawn(&s_drv, drv, &fa, &at, argv, env);
    free(env);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (rc) {
        close(fds[0]);
        s_drv = -1;
        setup_fail("The setup program could not be started (%s): %s", drv, strerror(rc));
        return;
    }
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    s_drv_fd = fds[0];
    s_setup = SS_RUNNING;
}

static void setup_line(const char *line)
{
    SetupLine l;
    setup_parse_line(line, &l);
    switch (l.kind) {
    case SP_STEP:
        s_step = l.step;
        s_total = l.total;
        s_percent = 0;
        snprintf(s_step_text, sizeof s_step_text, "%s", l.text);
        break;
    case SP_PROGRESS:
        s_percent = l.percent;
        break;
    case SP_ERROR:
        snprintf(s_setup_msg, sizeof s_setup_msg, "%s", l.text);
        break;
    case SP_DONE:
        snprintf(s_done_dir, sizeof s_done_dir, "%s", l.text);
        break;
    case SP_LOG:
        if (*l.text) {
            memmove(s_log[0], s_log[1], sizeof s_log - sizeof s_log[0]);
            memcpy(s_log[5], l.text, sizeof l.text);
        }
        break;
    }
}

/* Reads what the driver wrote, line by line; returns the last read()'s result. */
static ssize_t setup_read(void)
{
    ssize_t r;
    char *nl;
    while ((r = read(s_drv_fd, s_drv_buf + s_drv_len, sizeof s_drv_buf - 1 - s_drv_len)) > 0) {
        s_drv_len += (size_t)r;
        s_drv_buf[s_drv_len] = 0;
        while ((nl = memchr(s_drv_buf, '\n', s_drv_len)) != NULL) {
            *nl = 0;
            setup_line(s_drv_buf);
            s_drv_len -= (size_t)(nl + 1 - s_drv_buf);
            memmove(s_drv_buf, nl + 1, s_drv_len);
        }
        if (s_drv_len == sizeof s_drv_buf - 1) {    /* a line longer than the buffer: show its start */
            setup_line(s_drv_buf);
            s_drv_len = 0;
        }
    }
    return r;
}

/* Whatever the driver wrote since the last frame; when it has ended and its
 * output is all read, the result. Never blocks. */
static void setup_poll(void)
{
    if (s_drv <= 0)
        return;
    if (s_drv_fd >= 0) {
        ssize_t r = setup_read();
        if (r < 0 && errno != EAGAIN && errno != EINTR)
            fprintf(stderr, "launcher: reading the setup's output: %s\n", strerror(errno));
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) {
            close(s_drv_fd);            /* end of file, or a read error: no more output */
            s_drv_fd = -1;
        }
    }
    if (!s_drv_reaped) {
        pid_t w = waitpid(s_drv, &s_drv_status, WNOHANG);
        if (w == 0)
            return;                     /* still running */
        if (w < 0)
            s_drv_status = -1;
        s_drv_reaped = 1;
        s_drain_until = SDL_GetTicks() + 2000;
    }
    /* Its stderr tee writes this pipe before setup.log, so closing early would
     * lose the last lines from the log too: wait for end of file, but not for a
     * background child that keeps the pipe open. */
    if (s_drv_fd >= 0 && !SDL_TICKS_PASSED(SDL_GetTicks(), s_drain_until))
        return;
    if (s_drv_fd >= 0) {
        close(s_drv_fd);
        s_drv_fd = -1;
    }
    if (s_drv_len) {
        s_drv_buf[s_drv_len] = 0;
        setup_line(s_drv_buf);
        s_drv_len = 0;
    }
    s_drv = -1;
    if (*s_done_dir && WIFEXITED(s_drv_status) && WEXITSTATUS(s_drv_status) == 0) {
        s_setup = SS_DONE;
    } else {
        if (!*s_setup_msg)
            setup_fail("The setup stopped without saying why (code %d). The log has the details.",
                       WIFEXITED(s_drv_status) ? WEXITSTATUS(s_drv_status) : -1);
        s_setup = SS_ERROR;
    }
}

/* Stops the driver and everything it started: TERM, then KILL after 3 s. */
static void setup_stop(void)
{
    int i;
    if (s_drv <= 0)
        return;
    kill(-s_drv, SIGTERM);
    for (i = 0; i < 60 && !s_drv_reaped && waitpid(s_drv, NULL, WNOHANG) == 0; i++)
        SDL_Delay(50);
    kill(-s_drv, SIGKILL);              /* the group's stragglers, and the driver if it is still there */
    if (i == 60)
        waitpid(s_drv, NULL, 0);
    s_drv_reaped = 1;
    s_drv = -1;
    if (s_drv_fd >= 0)
        close(s_drv_fd);
    s_drv_fd = -1;
}

/* Closing the window while the setup runs asks first. 1 = close. */
static int may_close(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Keep going" },
        { 0, 1, "Stop and close" },
    };
    SDL_MessageBoxData box = { SDL_MESSAGEBOX_WARNING, NULL, "SSX On Tour",
                               "The setup is still running. Stop it and close?\n"
                               "The next setup goes on from the last finished step.",
                               2, buttons, NULL };
    int hit = 1;
    if (s_drv <= 0)
        return 1;
    box.window = s_win;
    if (SDL_ShowMessageBox(&box, &hit) == 0 && hit != 1)
        return 0;                       /* no dialog (no display) counts as stop */
    setup_stop();
    return 1;
}

static void setup_open_logs(void)
{
    if (!dir_exists(s_work)) {
        message("The setup has not written a log yet.");
        return;
    }
    {
        char *argv[] = { "xdg-open", s_work, NULL };
        spawn_detached(argv);
    }
}

/* Play on the done page: the installed game's own start script. */
static void setup_play(void)
{
    char script[PATH_MAX + 32];
    snprintf(script, sizeof script, "%s/Play SSX On Tour.sh", s_done_dir);
    if (access(script, X_OK)) {
        message("The installed game's \"Play SSX On Tour.sh\" was not found.");
        return;
    }
    leave_sdl();
    {
        char *argv[] = { script, NULL };
        execv(script, argv);
    }
    fprintf(stderr, "launcher: could not start %s: %s\n", script, strerror(errno));
    exit(1);
}

static void setup_init(const char *bundle)
{
    char path[PATH_MAX + 16];
    const char *home = getenv("HOME"), *v;
    FILE *f;

    snprintf(s_bundle, sizeof s_bundle, "%s", bundle);
    snprintf(s_version, sizeof s_version, "dev");
    snprintf(path, sizeof path, "%s/VERSION", bundle);
    if ((f = fopen(path, "r"))) {
        if (fgets(s_version, sizeof s_version, f))
            s_version[strcspn(s_version, "\r\n")] = 0;
        fclose(f);
        if (!*s_version)
            snprintf(s_version, sizeof s_version, "dev");
    }
    if ((v = getenv("SSXOT_INSTALL")) && *v)
        snprintf(s_install, sizeof s_install, "%s", v);
    else if (!setup_remembered_install(s_install, sizeof s_install))
        snprintf(s_install, sizeof s_install, "%s/Games/SSX On Tour", home ? home : "");
    if ((v = getenv("SSXOT_WORK")) && *v)
        snprintf(s_work, sizeof s_work, "%s", v);
    else
        snprintf(s_work, sizeof s_work, "%s/.cache/ssxot-setup", home ? home : "");
    setup_remembered_game(s_path, sizeof s_path);
    s_setup_mode = 1;
    update_status();
}

/* ---- drawing ------------------------------------------------------------- */

static SDL_Renderer *s_ren;
static TTF_Font *s_font, *s_bold, *s_title;
static float s_scale = 1;

static const SDL_Color C_BG = {255, 255, 255, 255}, C_TEXT = {26, 26, 26, 255},
                       C_DIM = {102, 102, 102, 255}, C_BORDER = {138, 138, 138, 255},
                       C_HOVER = {229, 241, 251, 255}, C_ACCENT = {0, 103, 192, 255},
                       C_ACCENT_HI = {0, 84, 158, 255}, C_DISABLED = {204, 204, 204, 255},
                       C_OK = {0, 120, 40, 255}, C_ERR = {190, 40, 30, 255},
                       C_WHITE = {255, 255, 255, 255}, C_SHADOW = {0, 0, 0, 40};

static int S(int v) { return (int)(v * s_scale + 0.5f); }

static void color(SDL_Color c) { SDL_SetRenderDrawColor(s_ren, c.r, c.g, c.b, c.a); }

static void fill(int x, int y, int w, int h, SDL_Color c)
{
    SDL_Rect r = {S(x), S(y), S(w), S(h)};
    color(c);
    SDL_RenderFillRect(s_ren, &r);
}

static void frame(int x, int y, int w, int h, SDL_Color c)
{
    SDL_Rect r = {S(x), S(y), S(w), S(h)};
    color(c);
    SDL_RenderDrawRect(s_ren, &r);
}

/* Draws text with its top-left at (x, y), clipped to max_w logical pixels
 * (0 = none; > 0 keeps the end, < 0 keeps the start); wrap > 0 wraps at that
 * width. Returns the height used. */
static int text(TTF_Font *f, const char *s, int x, int y, SDL_Color c, int max_w, int wrap)
{
    SDL_Surface *sf;
    SDL_Texture *tx;
    SDL_Rect src, dst;
    int h;
    if (!s || !*s)
        return TTF_FontHeight(f) / (s_scale > 0 ? s_scale : 1);
    sf = wrap > 0 ? TTF_RenderUTF8_Blended_Wrapped(f, s, c, (Uint32)S(wrap))
                  : TTF_RenderUTF8_Blended(f, s, c);
    if (!sf)
        return 0;
    tx = SDL_CreateTextureFromSurface(s_ren, sf);
    src.x = 0;
    src.y = 0;
    src.w = sf->w;
    src.h = sf->h;
    if (max_w > 0 && src.w > S(max_w)) {
        /* Too long for its box: keep the end, which is what tells two paths apart. */
        src.x = src.w - S(max_w);
        src.w = S(max_w);
    } else if (max_w < 0 && src.w > S(-max_w)) {
        src.w = S(-max_w);              /* a label: keep its start */
    }
    dst.x = S(x);
    dst.y = S(y);
    dst.w = src.w;
    dst.h = src.h;
    SDL_RenderCopy(s_ren, tx, &src, &dst);
    h = (int)(sf->h / s_scale + 0.5f);
    SDL_DestroyTexture(tx);
    SDL_FreeSurface(sf);
    return h;
}

static int text_w(TTF_Font *f, const char *s)
{
    int w = 0, h = 0;
    TTF_SizeUTF8(f, s, &w, &h);
    return (int)(w / s_scale + 0.5f);
}

static int font_h(TTF_Font *f) { return (int)(TTF_FontHeight(f) / s_scale + 0.5f); }

static void triangle_down(int cx, int cy, int half, SDL_Color c)
{
    color(c);
    for (int i = 0; i <= S(half); i++)
        SDL_RenderDrawLine(s_ren, S(cx) - S(half) + i, S(cy) - S(half) / 2 + i,
                           S(cx) + S(half) - i, S(cy) - S(half) / 2 + i);
}

static void check_mark(int x, int y, int size, SDL_Color c)
{
    /* A tick drawn three pixels thick at any scale. */
    int x0 = S(x + size * 22 / 100), y0 = S(y + size * 52 / 100);
    int x1 = S(x + size * 42 / 100), y1 = S(y + size * 72 / 100);
    int x2 = S(x + size * 78 / 100), y2 = S(y + size * 30 / 100);
    color(c);
    for (int d = -S(1); d <= S(1); d++) {
        SDL_RenderDrawLine(s_ren, x0, y0 + d, x1, y1 + d);
        SDL_RenderDrawLine(s_ren, x1, y1 + d, x2, y2 + d);
    }
}

/* ---- widgets: immediate mode --------------------------------------------- */

enum {
    W_NONE, W_PATH, W_RES, W_ASPECT, W_MSAA, W_ANISO, W_LOGLEVEL,
    W_INK_COLOR, W_INK_SHARPEN, W_INK_LINES, W_INSTALL
};

static int s_mx = -1, s_my = -1, s_click;       /* logical mouse, one click per frame */
static int s_focus = W_NONE;                    /* the text field, when typing */
static int s_open = W_NONE;                     /* the combo whose list is open */
static SDL_Rect s_open_box;
static const Choice *s_open_items;
static int s_open_n, *s_open_sel, s_open_y;     /* s_open_y: the list's top */
/* The settings form scrolls when the window, limited to the screen, is lower than it. */
#define FOOT_H 50                               /* the fixed row with Play below it */
static int s_view_h, s_form_h, s_scroll;        /* window height, form with that row, scrolled by */

static int inside(int x, int y, int w, int h)
{
    return s_mx >= x && s_mx < x + w && s_my >= y && s_my < y + h;
}

static int button(int x, int y, int w, int h, const char *label, int primary, int enabled)
{
    int hot = enabled && s_open == W_NONE && inside(x, y, w, h);
    TTF_Font *f = primary ? s_bold : s_font;
    if (primary) {
        fill(x, y, w, h, !enabled ? C_DISABLED : hot ? C_ACCENT_HI : C_ACCENT);
    } else {
        fill(x, y, w, h, hot ? C_HOVER : C_BG);
        frame(x, y, w, h, enabled ? C_BORDER : C_DISABLED);
    }
    text(f, label, x + (w - text_w(f, label)) / 2, y + (h - font_h(f)) / 2,
         primary ? C_WHITE : enabled ? C_TEXT : C_DIM, 0, 0);
    return hot && s_click;
}

static void checkbox(int x, int y, int w, const char *label, int *val)
{
    int hot = s_open == W_NONE && inside(x, y, w, 22);
    if (*val) {
        fill(x, y + 3, 16, 16, hot ? C_ACCENT_HI : C_ACCENT);
        check_mark(x, y + 3, 16, C_WHITE);
    } else {
        fill(x, y + 3, 16, 16, hot ? C_HOVER : C_BG);
        frame(x, y + 3, 16, 16, C_BORDER);
    }
    text(s_font, label, x + 24, y + (22 - font_h(s_font)) / 2, C_TEXT, -(w - 24), 0);
    if (hot && s_click)
        *val = !*val;
}

static void combo(int id, int x, int y, int w, int h, const Choice *items, int n, int *sel)
{
    int hot = s_open == W_NONE && inside(x, y, w, h);
    const char *cur = *sel >= 0 && *sel < n ? items[*sel].label : "";
    fill(x, y, w, h, hot || s_open == id ? C_HOVER : C_BG);
    frame(x, y, w, h, s_open == id ? C_ACCENT : C_BORDER);
    text(s_font, cur, x + 8, y + (h - font_h(s_font)) / 2, C_TEXT, w - 34, 0);
    triangle_down(x + w - 14, y + h / 2, 4, C_DIM);
    if (hot && s_click) {
        s_open = id;
        s_open_box = (SDL_Rect){x, y, w, h};
        s_open_items = items;
        s_open_n = n;
        s_open_sel = sel;
        s_open_y = y + h + 1;           /* below; above when only that is in view */
        if (s_open_y + h * n > s_scroll + s_view_h - FOOT_H && y - 1 - h * n >= s_scroll)
            s_open_y = y - 1 - h * n;
        s_click = 0;
    }
}

/* The open combo's list, drawn last so it lies over the rows below it. */
static void combo_list(void)
{
    int x = s_open_box.x, w = s_open_box.w, row = s_open_box.h;
    int y = s_open_y, h = row * s_open_n;
    if (s_open == W_NONE)
        return;
    fill(x + 3, y + 3, w, h, C_SHADOW);
    fill(x, y, w, h, C_BG);
    for (int i = 0; i < s_open_n; i++) {
        int ry = y + i * row, hot = s_mx >= x && s_mx < x + w && s_my >= ry && s_my < ry + row;
        if (hot)
            fill(x, ry, w, row, C_ACCENT);
        else if (i == *s_open_sel)
            fill(x, ry, w, row, C_HOVER);
        text(s_font, s_open_items[i].label, x + 8, ry + (row - font_h(s_font)) / 2,
             hot ? C_WHITE : C_TEXT, w - 16, 0);
    }
    frame(x, y, w, h, C_BORDER);
}

/* A click while a list is open goes to the list: a row selects, anywhere
 * else only closes it. */
static void combo_click(void)
{
    int x = s_open_box.x, w = s_open_box.w, row = s_open_box.h;
    int y = s_open_y;
    if (s_open == W_NONE || !s_click)
        return;
    if (s_mx >= x && s_mx < x + w && s_my >= y && s_my < y + row * s_open_n)
        *s_open_sel = (s_my - y) / row;
    s_open = W_NONE;
    s_click = 0;
}

static void text_field(int id, int x, int y, int w, int h, char *buf)
{
    int hot = s_open == W_NONE && inside(x, y, w, h);
    fill(x, y, w, h, C_BG);
    frame(x, y, w, h, s_focus == id ? C_ACCENT : C_BORDER);
    if (s_focus == id)
        frame(x + 1, y + 1, w - 2, h - 2, C_ACCENT);
    text(s_font, buf, x + 6, y + (h - font_h(s_font)) / 2, C_TEXT, w - 14, 0);
    if (s_focus == id) {
        int cx = x + 6 + text_w(s_font, buf);
        if (cx > x + w - 8)
            cx = x + w - 8;
        fill(cx, y + 5, 1, h - 10, C_TEXT);
    }
    if (s_click) {
        if (hot && s_focus != id) {
            s_focus = id;
            SDL_StartTextInput();
        } else if (!hot && s_focus == id) {
            s_focus = W_NONE;
            SDL_StopTextInput();
        }
    }
}

static void heading(const char *s, int x, int y) { text(s_bold, s, x, y, C_TEXT, 0, 0); }

static void row_label(const char *s, int x, int y, int h)
{
    text(s_font, s, x, y + (h - font_h(s_font)) / 2, C_TEXT, 0, 0);
}

/* A display row's list; auto_label (or NULL) replaces the first choice's text. */
static void setting_combo(int id, int x, int y, int w, int h, SettingId set, const char *auto_label)
{
    static Choice items[SET_COUNT][8];              /* an open list is drawn later: keep it */
    const SettingDef *d = settings_def(set);
    memcpy(items[set], d->choices, (size_t)d->n * sizeof(Choice));
    if (auto_label)
        items[set][0].label = auto_label;
    combo(id, x, y, w, h, items[set], d->n, &s_set[set]);
}

static void scroll_to(int y)
{
    int to = scroll_clamp(y, s_form_h, s_view_h);
    if (to != s_scroll)
        s_open = W_NONE;                /* an open list does not move along */
    s_scroll = to;
}

/* Lays out and draws the whole form, scrolled, and the fixed row with Play;
 * returns the height that shows it all. Actions are taken here as their
 * widgets report clicks. */
static int draw_form(int *want_play)
{
    const int L = 20, CX = 160, CW = 300, RH = 26;
    static char auto_res[96], auto_aspect[96];
    int y = 14, i, foot, my = s_my;
    SDL_DisplayMode dm;
    SDL_Rect view;
    int have_dm;

    s_scroll = scroll_clamp(s_scroll, s_form_h, s_view_h);
    foot = s_view_h - FOOT_H;
    s_my = my >= foot ? INT_MIN : my + s_scroll;    /* the fixed row covers the form */
    color(C_BG);
    SDL_RenderClear(s_ren);
    view = (SDL_Rect){0, -S(s_scroll), S(WIN_W), S(s_scroll + s_view_h)};
    SDL_RenderSetViewport(s_ren, &view);
    combo_click();

    text(s_title, "SSX On Tour", L, y, C_TEXT, 0, 0);
    text(s_font, "static recompilation for Linux", L + text_w(s_title, "SSX On Tour") + 12,
         y + font_h(s_title) - font_h(s_font) - 4, C_DIM, 0, 0);
    y += font_h(s_title) + 14;

    heading("Game files", L, y);
    y += 24;
    text_field(W_PATH, L, y, WIN_W - 2 * L - 106, RH, s_path);
    if (button(WIN_W - L - 96, y, 96, RH, "Browse...", 0, 1))
        browse();
    y += RH + 6;
    y += text(s_font, s_status, L, y, s_game_ok ? C_OK : C_ERR, 0, WIN_W - 2 * L);
    y += 14;

    heading("Display", L, y);
    y += 26;
    have_dm = SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(s_win), &dm) == 0 && dm.h > 0;
    if (have_dm)
        snprintf(auto_res, sizeof auto_res, "Auto (your monitor: %dp)", dm.h);
    else
        snprintf(auto_res, sizeof auto_res, "%s", settings_def(SET_RESOLUTION)->choices[0].label);
    row_label("Resolution", L, y, RH);
    setting_combo(W_RES, CX, y, CW, RH, SET_RESOLUTION, auto_res);
    y += RH + 6;
    if (have_dm && monitor_aspect(dm.w, dm.h, auto_aspect, sizeof auto_aspect))
        snprintf(auto_aspect, sizeof auto_aspect, "Auto (your monitor: %dx%d)", dm.w, dm.h);
    else
        snprintf(auto_aspect, sizeof auto_aspect, "%s", settings_def(SET_ASPECT)->choices[0].label);
    row_label("Aspect ratio", L, y, RH);
    setting_combo(W_ASPECT, CX, y, CW, RH, SET_ASPECT, auto_aspect);
    y += RH + 6;
    row_label("Anti-aliasing", L, y, RH);
    setting_combo(W_MSAA, CX, y, CW, RH, SET_MSAA, NULL);
    y += RH + 6;
    row_label("Texture filtering", L, y, RH);
    setting_combo(W_ANISO, CX, y, CW, RH, SET_ANISO, NULL);
    y += RH + 10;
    checkbox(L, y, 440, "Fullscreen (F11 or Alt+Enter switches in the game)", &s_set[SET_FULLSCREEN]);
    y += 24;
    checkbox(L, y, 440, "HUD at the screen edges (widescreen)", &s_set[SET_HUD_EDGES]);
    y += 24;
    checkbox(L, y, 440, "CRT TV shader (needs a resolution above 480p)", &s_set[SET_CRT]);
    y += 24;
    checkbox(L, y, 520, "Ink & Color: richer colours and black ink outlines (3D world only)", &s_set[SET_INK]);
    y += 28;
    if (s_set[SET_INK]) {
        row_label("Color", L + 24, y, RH);
        setting_combo(W_INK_COLOR, CX, y, CW, RH, SET_INK_COLOR, NULL);
        y += RH + 6;
        row_label("Sharpen", L + 24, y, RH);
        setting_combo(W_INK_SHARPEN, CX, y, CW, RH, SET_INK_SHARPEN, NULL);
        y += RH + 6;
        row_label("Ink lines", L + 24, y, RH);
        setting_combo(W_INK_LINES, CX, y, CW, RH, SET_INK_LINES, NULL);
        y += RH + 6;
    }
    y += 6;

    heading("Game", L, y);
    y += 26;
    checkbox(L, y, 440, "Skip the intro movies", &s_skipintro);
    y += 28;
    row_label("Log detail", L, y, RH);
    combo(W_LOGLEVEL, CX, y, CW, RH, k_loglevel, N(k_loglevel), &s_loglevel);
    y += RH + 12;

    heading("Asset mods", L, y);
    y += 24;
    if (!s_nmods) {
        y += text(s_font, "No mods yet. A mod is a folder in mods/ that mirrors the game folder "
                          "(data/...), and can bring a textures/ pack (docs/MODS.md).",
                  L, y, C_DIM, 0, WIN_W - 2 * L);
        y += 6;
    } else {
        y += text(s_font, "Lower in the list wins when two mods change the same file.",
                  L, y, C_DIM, 0, WIN_W - 2 * L);
        y += 4;
    }
    for (i = 0; i < s_nmods; i++, y += 26) {
        checkbox(L, y, WIN_W - 2 * L - 130, s_mods[i].label, &s_mods[i].on);
        if (button(WIN_W - L - 122, y, 58, 22, "Up", 0, i > 0)) {
            ModEntry tmp = s_mods[i - 1];
            s_mods[i - 1] = s_mods[i];
            s_mods[i] = tmp;
        }
        if (button(WIN_W - L - 58, y, 58, 22, "Down", 0, i + 1 < s_nmods)) {
            ModEntry tmp = s_mods[i + 1];
            s_mods[i + 1] = s_mods[i];
            s_mods[i] = tmp;
        }
    }
    y += 4;
    if (button(L, y, 150, 28, "Open mods folder", 0, 1))
        open_mods();
    if (button(L + 160, y, 90, 28, "Refresh", 0, 1))
        mods_scan();
    y += 28 + 16;

    heading("Controllers", L, y);
    y += 24;
    for (i = 0; i < 4; i++, y += 21)
        text(s_font, s_pads[i], L, y, C_TEXT, WIN_W - 2 * L, 0);
    y += 2;
    y += text(s_font, "Plug in controllers before pressing Play. "
                      "The keyboard always works as player 1 (keys.ini).",
              L, y, C_DIM, 0, WIN_W - 2 * L);
    y += 14;
    combo_list();

    SDL_RenderSetViewport(s_ren, NULL);
    s_my = my;
    s_form_h = y + FOOT_H;
    fill(0, foot, WIN_W, FOOT_H, C_BG);
    if (s_form_h > s_view_h) {
        int thumb = foot * foot / y;
        fill(0, foot, WIN_W, 1, C_DISABLED);
        fill(WIN_W - 8, s_scroll * (foot - thumb) / (s_form_h - s_view_h), 5, thumb, C_BORDER);
        foot += 9;
    }
    if (button(L, foot, 110, 32, "Open logs", 0, 1))
        open_logs();
    if (button(WIN_W - L - 130, foot, 130, 32, "Play", 1, s_game_ok) && s_game_ok)
        *want_play = 1;
    s_click = 0;
    return s_form_h;
}

/* The setup page (--setup); returns its height. */
static int draw_setup(void)
{
    const int L = 20, RH = 26, TW = WIN_W - 2 * L;
    char line[PATH_MAX + 160], picked[PATH_MAX];
    int y = 14, i, rc;

    color(C_BG);
    SDL_RenderClear(s_ren);
    text(s_title, "SSX On Tour", L, y, C_TEXT, 0, 0);
    snprintf(line, sizeof line, "setup for Linux, version %s", s_version);
    text(s_font, line, L + text_w(s_title, "SSX On Tour") + 12, y + font_h(s_title) - font_h(s_font) - 4,
         C_DIM, 0, 0);
    y += font_h(s_title) + 10;

    if (s_setup == SS_IDLE) {
        y += text(s_font, "The setup builds the game for this computer from your own copy of SSX On Tour "
                          "(Xbox). It needs podman, downloads about 4 GB the first time, needs about 10 GB "
                          "of free space and takes a while.", L, y, C_DIM, 0, TW);
        y += 14;
        heading("Game files", L, y);
        y += 24;
        text_field(W_PATH, L, y, TW - 2 * 104, RH, s_path);
        rc = 0;
        if (button(WIN_W - L - 200, y, 96, RH, "Folder...", 0, 1)
            && (rc = pick_path(picked, sizeof picked, s_path,
                               "Choose the SSX On Tour game folder (with default.xbe and data)", 0)) > 0)
            into_game_dir(picked, sizeof picked);
        if (button(WIN_W - L - 96, y, 96, RH, "Disc image...", 0, 1))
            rc = pick_path(picked, sizeof picked, s_path, "Choose the SSX On Tour disc image (.iso)", 1);
        if (rc > 0)
            snprintf(s_path, sizeof s_path, "%s", picked);
        if (rc)
            update_status();
        y += RH + 6;
        if (rc < 0)
            snprintf(s_status, sizeof s_status, "No file dialog found (install zenity or kdialog). "
                     "Type the path in the box above.");
        y += text(s_font, s_status, L, y, s_game_ok ? C_OK : C_ERR, 0, TW);
        y += 14;

        heading("Install to", L, y);
        y += 24;
        text_field(W_INSTALL, L, y, TW - 104, RH, s_install);
        if (button(WIN_W - L - 96, y, 96, RH, "Browse...", 0, 1)
            && pick_path(picked, sizeof picked, s_install, "Choose where to install SSX On Tour", 0) > 0) {
            snprintf(s_install, sizeof s_install, "%s", picked);
            setup_pick_install(s_install, sizeof s_install, s_version);
            update_status();
        }
        y += RH + 6;
        y += text(s_font, s_install_status, L, y, s_install_ok ? C_OK : C_ERR, 0, TW);
        y += 18;
        if (button(WIN_W - L - 130, y, 130, 32, build_label(), 1, s_game_ok && s_install_ok)
            && s_game_ok && s_install_ok) {
            s_focus = W_NONE;
            SDL_StopTextInput();
            setup_start();
        }
        y += 32 + 18;
        s_click = 0;
        return y;
    }

    if (s_setup == SS_RUNNING) {
        if (s_total)
            snprintf(line, sizeof line, "Step %d of %d", s_step, s_total);
        else
            snprintf(line, sizeof line, "Starting...");
        heading(line, L, y);
        y += 24;
        y += text(s_font, s_step_text, L, y, C_TEXT, 0, TW);
        y += 8;
        frame(L, y, TW, 14, C_BORDER);
        if (s_percent > 0) {
            fill(L + 1, y + 1, (TW - 2) * s_percent / 100, 12, C_ACCENT);
        } else {
            /* No progress figure yet (the 4 GB download gives none): a block that moves. */
            int span = TW - 2 - 80, t = (int)(SDL_GetTicks() / 8 % (unsigned)(2 * span));
            fill(L + 1 + (t < span ? t : 2 * span - t), y + 1, 80, 12, C_ACCENT);
        }
        y += 14 + 12;
    } else if (s_setup == SS_ERROR) {
        heading("The setup stopped", L, y);
        y += 24;
        y += text(s_font, s_setup_msg, L, y, C_ERR, 0, TW);
        y += 12;
    } else {
        heading("SSX On Tour is installed", L, y);
        y += 24;
        snprintf(line, sizeof line, "In %s", s_done_dir);
        y += text(s_font, line, L, y, C_OK, 0, TW);
        y += 8;
        snprintf(line, sizeof line, "To start it from Steam: in Desktop Mode, choose \"Add a Non-Steam Game\" "
                 "in Steam's Games menu, then Browse to \"%s/Play SSX On Tour.sh\".", s_done_dir);
        y += text(s_font, line, L, y, C_TEXT, 0, TW);
        y += 8;
        snprintf(line, sizeof line, "The setup keeps its work folder (%s) and the 3.9 GB build image for the next "
                 "update. You can delete them to free space.", s_work);
        y += text(s_font, line, L, y, C_DIM, 0, TW);
        y += 18;
        if (button(WIN_W - L - 130, y, 130, 32, "Play", 1, 1))
            setup_play();
        y += 32 + 18;
        s_click = 0;
        return y;
    }

    for (i = rc = 0; i < 6; i++)        /* from the top, in a box of six lines */
        if (*s_log[i])
            text(s_font, s_log[i], L, y + 20 * rc++, C_DIM, -TW, 0);
    y += 6 * 20 + 12;
    if (s_setup == SS_ERROR) {
        if (button(L, y, 110, 32, "Open logs", 0, 1))
            setup_open_logs();
        if (button(WIN_W - L - 130, y, 130, 32, "Try again", 1, 1)) {
            s_setup = SS_IDLE;
            update_status();
        }
        y += 32;
    }
    y += 18;
    s_click = 0;
    return y;
}

/* ---- fonts --------------------------------------------------------------- */

static TTF_Font *open_font(const char *pattern, int pt)
{
    FcPattern *p = FcNameParse((const FcChar8 *)pattern), *m;
    FcResult r;
    TTF_Font *f = NULL;
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    m = FcFontMatch(NULL, p, &r);
    if (m) {
        FcChar8 *file = NULL;
        if (FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch)
            f = TTF_OpenFont((const char *)file, (int)(pt * s_scale + 0.5f));
        FcPatternDestroy(m);
    }
    FcPatternDestroy(p);
    return f;
}

static int make_fonts(void)
{
    if (s_font) TTF_CloseFont(s_font);
    if (s_bold) TTF_CloseFont(s_bold);
    if (s_title) TTF_CloseFont(s_title);
    s_font = open_font("sans-serif", 14);
    s_bold = open_font("sans-serif:weight=bold", 14);
    s_title = open_font("sans-serif:weight=bold", 24);
    if (!s_bold) s_bold = s_font;
    if (!s_title) s_title = s_bold;
    return s_font != NULL;
}

/* Renderer pixels per window unit: 2 on a HiDPI output with scaling. */
static void update_scale(void)
{
    int ww, wh, rw, rh;
    float sc;
    SDL_GetWindowSize(s_win, &ww, &wh);
    s_view_h = wh;
    SDL_GetRendererOutputSize(s_ren, &rw, &rh);
    sc = ww > 0 ? (float)rw / ww : 1;
    if (sc < 1)
        sc = 1;
    if (sc != s_scale || !s_font) {
        s_scale = sc;
        make_fonts();
    }
}

/* Sizes the window to a form this high, or to the screen between its panels if that is less. */
static void fit_window(int form)
{
    SDL_Rect r;
    int x, top = 0, bottom = 0, usable = 0, h;
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(s_win), &r) == 0) {
        /* The title bar's height is known only once the window shows: 32 until then. */
        if (SDL_GetWindowBordersSize(s_win, &top, NULL, &bottom, NULL) != 0 || top <= 0)
            top = 32;
        usable = r.h - top - bottom;
    }
    h = window_fit(form, usable);
    if (h == s_view_h)
        return;
    SDL_SetWindowSize(s_win, WIN_W, h);
    if (h < form) {
        SDL_GetWindowPosition(s_win, &x, NULL);
        SDL_SetWindowPosition(s_win, x, r.y + top);
    }
    s_view_h = h;
}

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    char *slash;
    int running = 1, height = 760;
    const char *host_ld = getenv("SSXOT_HOST_LD_LIBRARY_PATH");
    /* The AppImage's AppRun puts its own libraries first for this launcher and keeps the machine's
     * value here: what the launcher starts (the setup, file pickers, Play) gets the machine's back. */
    if (host_ld) {
        if (*host_ld)
            setenv("LD_LIBRARY_PATH", host_ld, 1);
        else
            unsetenv("LD_LIBRARY_PATH");
        unsetenv("SSXOT_HOST_LD_LIBRARY_PATH");
    }
    if (!realpath("/proc/self/exe", s_dir) && !realpath(argv[0], s_dir))
        snprintf(s_dir, sizeof s_dir, ".");
    if ((slash = strrchr(s_dir, '/')) != NULL)
        *slash = 0;
    snprintf(s_ini, sizeof s_ini, "%s/launcher.ini", s_dir);

    if (argc > 1 && !strcmp(argv[1], "--setup")) {
        if (argc != 3 || !dir_exists(argv[2])) {
            fprintf(stderr, "usage: launcher --setup <bundle folder>\n");
            return 2;
        }
        setup_init(argv[2]);
    }

    /* --play: the saved settings, straight into the game, no window -- for a
     * desktop "Play" icon or Steam's gaming mode, where only a controller is at
     * hand. The same steps as the Play button. */
    if (argc > 1 && !strcmp(argv[1], "--play")) {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
            fprintf(stderr, "launcher: SDL_Init: %s\n", SDL_GetError());
            return 1;
        }
        settings_load(s_ini);
        load_settings();
        mods_scan();                    /* play() saves the mod list: read it first */
        update_pads();
        update_status();
        if (!s_game_ok) {
            fprintf(stderr, "launcher: %s\n", s_status);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SSX On Tour", s_status, NULL);
            return 1;
        }
        play();                         /* returns only if the game could not start */
        return 1;
    }

    if (!getenv("SDL_VIDEO_WAYLAND_WMCLASS") && !getenv("SDL_VIDEO_X11_WMCLASS")) {
        setenv("SDL_VIDEO_WAYLAND_WMCLASS", "ssxot-launcher", 1);
        setenv("SDL_VIDEO_X11_WMCLASS", "ssxot-launcher", 1);
        s_set_wmclass = 1;
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "launcher: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (TTF_Init() != 0 || !FcInit()) {
        fprintf(stderr, "launcher: font setup failed: %s\n", TTF_GetError());
        return 1;
    }
    s_win = SDL_CreateWindow(s_setup_mode ? "SSX On Tour Setup" : "SSX On Tour Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             WIN_W, height, SDL_WINDOW_HIDDEN | SDL_WINDOW_ALLOW_HIGHDPI);
    s_ren = s_win ? SDL_CreateRenderer(s_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : NULL;
    if (!s_ren && s_win)
        s_ren = SDL_CreateRenderer(s_win, -1, SDL_RENDERER_SOFTWARE);
    if (!s_ren) {
        fprintf(stderr, "launcher: no window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderDrawBlendMode(s_ren, SDL_BLENDMODE_BLEND);
    SDL_StopTextInput();
    update_scale();
    if (!s_font) {
        fprintf(stderr, "launcher: no sans-serif font found (fontconfig)\n");
        return 1;
    }

    if (!s_setup_mode) {                /* the setup writes nothing beside the launcher */
        settings_load(s_ini);
        load_settings();
        mods_scan();
    }
    update_pads();
    {
        /* Size the window to the form: one layout pass while hidden. */
        int dummy = 0;
        height = s_setup_mode ? draw_setup() : draw_form(&dummy);
        fit_window(height);
        if (s_view_h == height)
            SDL_SetWindowPosition(s_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        SDL_ShowWindow(s_win);
    }

    while (running) {
        SDL_Event e;
        int want_play = 0, want_close = 0, got = SDL_WaitEventTimeout(&e, s_drv > 0 ? 100 : 1000);
        char *buf = s_focus == W_PATH ? s_path : s_focus == W_INSTALL ? s_install : NULL;
        if (!got)
            update_pads();              /* battery levels move without events */
        while (got) {
            switch (e.type) {
            case SDL_QUIT:
                want_close = 1;         /* one click on X brings this and WINDOWEVENT_CLOSE */
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_CLOSE)
                    want_close = 1;
                else if (e.window.event == SDL_WINDOWEVENT_LEAVE)
                    s_mx = s_my = -1;
                break;
            case SDL_MOUSEWHEEL:
                scroll_to(s_scroll - 40 * e.wheel.y);
                break;
            case SDL_MOUSEMOTION:
                s_mx = e.motion.x;
                s_my = e.motion.y;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    s_mx = e.button.x;
                    s_my = e.button.y;
                    s_click = 1;
                }
                break;
            case SDL_TEXTINPUT:
                if (buf && strlen(buf) + strlen(e.text.text) < PATH_MAX) {
                    strcat(buf, e.text.text);
                    update_status();
                }
                break;
            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_ESCAPE) {
                    if (s_open != W_NONE)
                        s_open = W_NONE;
                    else if (s_focus != W_NONE) {
                        s_focus = W_NONE;
                        SDL_StopTextInput();
                    } else
                        want_close = 1;
                } else if (e.key.keysym.sym == SDLK_PAGEUP || e.key.keysym.sym == SDLK_PAGEDOWN) {
                    int page = s_view_h - FOOT_H - 40;
                    scroll_to(s_scroll + (e.key.keysym.sym == SDLK_PAGEUP ? -page : page));
                } else if (buf && e.key.keysym.sym == SDLK_BACKSPACE) {
                    size_t n = strlen(buf);
                    if (e.key.keysym.mod & KMOD_CTRL)
                        buf[0] = 0;
                    else if (n)
                        buf[n - 1] = 0;
                    update_status();
                } else if (buf && e.key.keysym.sym == SDLK_v
                           && (e.key.keysym.mod & KMOD_CTRL)) {
                    char *clip = SDL_GetClipboardText();
                    if (clip) {
                        clip[strcspn(clip, "\r\n")] = 0;
                        strncat(buf, clip, PATH_MAX - strlen(buf) - 1);
                        SDL_free(clip);
                        update_status();
                    }
                } else if ((e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER)
                           && s_open == W_NONE && s_game_ok && !s_setup_mode) {
                    want_play = 1;
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
            case SDL_CONTROLLERDEVICEREMOVED:
            case SDL_JOYDEVICEADDED:
            case SDL_JOYDEVICEREMOVED:
                update_pads();
                break;
            default:
                break;
            }
            got = SDL_PollEvent(&e);
        }
        if (want_close)
            running = !may_close();
        if (!running)
            break;
        update_scale();
        setup_poll();
        {
            int h = s_setup_mode ? draw_setup() : draw_form(&want_play);
            SDL_RenderPresent(s_ren);
            if (h != height || h > s_view_h) {  /* the status line wrapped differently, or the title bar is known now */
                height = h;
                fit_window(h);
            }
        }
        if (want_play)
            play();                     /* returns only when the game could not start */
    }
    if (!s_setup_mode)
        save_settings();
    TTF_Quit();
    SDL_Quit();
    return 0;
}
