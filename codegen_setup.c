/* Title config for psxrecomp/host/psxrecomp_codegen_host.
 * Wired only when the build opts into -DPSX_SETUP_WIZARD=ON. */

#include "codegen_setup.h"

#include "psxrecomp_codegen_host.h"

#if defined(TP_SETUP_HOST)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif
#endif

static const PsxrecompCodegenHostConfig kCodegenConfig = {
    .display_name = "TreasurePlanet",
    .project_root_env = "TREASUREPLANETRECOMP_PROJECT_ROOT",
    .build_dir_env = "TREASUREPLANETRECOMP_BUILD_DIR",
    .force_setup_env = "TREASUREPLANETRECOMP_FORCE_SETUP",
    .psxrecomp_cli_relpath = "psxrecomp/psxrecomp_cli.py",
    .seed_cfg_relpath = "game.toml",
    .game_toml_relpath = "game.toml",
    .gen_marker_relpath = "generated/SCUS_946.47_dispatch.c",
    .build_dir_name = "build-release",
    .cmake_target = "psx-runtime",
    .exe_basename = "TreasurePlanet_Recompiled",
    .prepare_note =
        "Uses your legal disc with the local psxrecomp SDK to generate "
        "BIOS + game C, then cmake --build. The product lives under "
        "build-release/; reopening this setup exe forwards there.",
    .prepare_note_windows =
        "Uses your legal disc with the local psxrecomp SDK to generate "
        "BIOS + game C, then quits and rebuilds via a helper. Afterward, "
        "this setup exe forwards to build-release/ (bios, mods, settings).",
    .prepare_note_no_cmake =
        "Uses your legal disc with the local psxrecomp SDK to generate "
        "BIOS + game C. Rebuild into build-release/, then relaunch this "
        "setup exe (it forwards to the product build).",
};

void psx_game_codegen_setup_apply(RecompLauncherCGameInfo* gi) {
    psxrecomp_codegen_host_apply(gi, &kCodegenConfig);
}

void psx_game_codegen_relaunch_or_exit(const char* disc_path) {
    psxrecomp_codegen_host_relaunch_or_exit(disc_path);
}

#if defined(TP_SETUP_HOST)
/* The setup opens its Generate & rebuild window only when the generated code is missing; otherwise it
 * hands over to the game in build-release/, or, with no game there, shows a launcher that can't start
 * anything. Two ways to get stuck (2026-12-06, for 0.1.2), both mended by taking the generated code's
 * marker file away so the setup runs Generate & rebuild again, as on the first start (the recompiler
 * rewrites generated/ and drops files it no longer makes; saves and settings stay):
 *   - an update unzipped over an older install: build-release/ still holds the game built from the old
 *     release, and its version stamp (psx_game_version.txt, written when it was set up) differs from this
 *     release's VERSION. The generated code is the old release's too (game.toml's patches change).
 *   - a first build that failed or was stopped: generated code, but no game in build-release/.
 * Never while a rebuild runs: its console (title "<name> - rebuilding" or "- PGO optimize") still open
 * means the files are in use (a player starting the setup again during the build). */
#if defined(_WIN32)
static BOOL CALLBACK tp_rebuild_window(HWND w, LPARAM found) {
    char title[512], a[96], b[96];
    snprintf(a, sizeof a, "%s - rebuilding", kCodegenConfig.display_name);
    snprintf(b, sizeof b, "%s - PGO optimize", kCodegenConfig.display_name);
    if (GetWindowTextA(w, title, (int)sizeof title) > 0 && (strstr(title, a) || strstr(title, b))) {
        *(int*)found = 1;
        return FALSE;
    }
    return TRUE;
}
#endif

static int tp_rebuild_running(void) {
#if defined(_WIN32)
    int found = 0;
    EnumWindows(tp_rebuild_window, (LPARAM)&found);
    return found;
#else
    return 0;                                   /* elsewhere the setup rebuilds in its own process */
#endif
}

static int tp_is_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int tp_first_line(const char* path, char* out, size_t cap) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    const int got = fgets(out, (int)cap, f) != NULL;
    fclose(f);
    if (!got) return 0;
    size_t n = strlen(out);
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ' || out[n - 1] == '\t'))
        out[--n] = '\0';
    return n > 0;
}

static int tp_exe_dir(char* out, size_t cap) {
#if defined(_WIN32)
    const DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) return 0;
    char* cut = strrchr(out, '\\');
    char* fwd = strrchr(out, '/');
    if (!cut || (fwd && fwd > cut)) cut = fwd;
#else
    const ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0) return 0;
    out[n] = '\0';
    char* cut = strrchr(out, '/');
#endif
    if (!cut) return 0;
    *cut = '\0';
    return 1;
}

static void tp_update_check(void) {
    const char* root_env = getenv(kCodegenConfig.project_root_env);
    const char* build_env = getenv(kCodegenConfig.build_dir_env);
    if ((root_env && root_env[0]) || (build_env && build_env[0])) return;   /* folders set by hand: theirs */
    char root[1024], marker[1400], path[1400], release[64], built[64], why[200];
    if (!tp_exe_dir(root, sizeof root)) return;
    snprintf(path, sizeof path, "%s/VERSION", root);
    if (!tp_first_line(path, release, sizeof release)) return;              /* not a release folder */
    snprintf(marker, sizeof marker, "%s/%s", root, kCodegenConfig.gen_marker_relpath);
    if (!tp_is_file(marker)) return;                                        /* the setup runs anyway */
    snprintf(path, sizeof path, "%s/%s/psx_game_version.txt", root, kCodegenConfig.build_dir_name);
    const int stamped = tp_first_line(path, built, sizeof built);
#if defined(_WIN32)
    snprintf(path, sizeof path, "%s/%s/%s.exe", root, kCodegenConfig.build_dir_name, kCodegenConfig.exe_basename);
#else
    snprintf(path, sizeof path, "%s/%s/%s", root, kCodegenConfig.build_dir_name, kCodegenConfig.exe_basename);
#endif
    const int other = stamped && strcmp(release, built) != 0;
    if (other)
        snprintf(why, sizeof why, "%s unzipped over a game built from %s", release, built);
    else if (!tp_is_file(path))
        snprintf(why, sizeof why, "the last build did not finish (no game in %s)", kCodegenConfig.build_dir_name);
    else
        return;
    if (tp_rebuild_running()) return;
    if (remove(marker) == 0) fprintf(stderr, "TreasurePlanet: %s: Generate & rebuild again\n", why);
    /* The build writes its new stamp before it compiles. If it breaks off after that, the old game would stand beside the new
     * stamp, and every later start would run it without a word: it goes first, then the next start finds no game and asks. */
    if (other) (void)remove(path);
}

/* What only the build needs goes once the game is built: the generated C code and the build's working files, about 550 MB
 * of a folder of 1.3 GB. The marker file stays, so nothing asks for the setup again; an update or Generate & rebuild writes
 * the rest anew. Only what the build itself made is named here: saves, settings, mods and pictures lie in the same folder.
 * A link is never followed. Only behind a finished build: the generated code is older than the game, and the build's log, if
 * it is there, no more than two minutes newer (a rebuild on its way writes both). RecompLauncher's setup clears a part itself
 * (psxrecomp_cli.py, prune_after_rebuild), the log too. TREASUREPLANETRECOMP_KEEP_BUILD_FILES=1 keeps all. */
static const char* const kBuildFiles[] = { "CMakeFiles", "_deps", "generated", "shared-cores", "build.ninja", ".ninja_deps",
                                           ".ninja_log", "CMakeCache.txt", "cmake_install.cmake" };

static long long tp_written(const char* path) {                             /* 0: not there */
    struct stat st;
    return stat(path, &st) == 0 ? (long long)st.st_mtime : 0;
}

static int tp_remove_tree(const char* path) {                               /* how many files went */
    int n = 0;
#if defined(_WIN32)
    const DWORD at = GetFileAttributesA(path);
    if (at == INVALID_FILE_ATTRIBUTES || (at & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    if (!(at & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileA(path) ? 1 : 0;
    char p[1400];
    WIN32_FIND_DATAA f;
    snprintf(p, sizeof p, "%s\\*", path);
    const HANDLE h = FindFirstFileA(p, &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(f.cFileName, ".") || !strcmp(f.cFileName, "..")) continue;
            if ((size_t)snprintf(p, sizeof p, "%s\\%s", path, f.cFileName) < sizeof p) n += tp_remove_tree(p);
        } while (FindNextFileA(h, &f));
        FindClose(h);
    }
    RemoveDirectoryA(path);
#else
    struct stat st;
    if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode)) return 0;
    if (!S_ISDIR(st.st_mode)) return remove(path) == 0;
    char p[1400];
    DIR* d = opendir(path);
    for (struct dirent* e; d && (e = readdir(d)) != NULL;) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if ((size_t)snprintf(p, sizeof p, "%s/%s", path, e->d_name) < sizeof p) n += tp_remove_tree(p);
    }
    if (d) closedir(d);
    rmdir(path);
#endif
    return n;
}

static void tp_clean_up(void) {
    const char* root_env = getenv(kCodegenConfig.project_root_env);
    const char* build_env = getenv(kCodegenConfig.build_dir_env);
    const char* keep = getenv("TREASUREPLANETRECOMP_KEEP_BUILD_FILES");
    if ((root_env && root_env[0]) || (build_env && build_env[0]) || (keep && keep[0] && keep[0] != '0')) return;
    char root[1024], build[1100], path[1400], gen[1200];
    if (!tp_exe_dir(root, sizeof root)) return;
    snprintf(path, sizeof path, "%s/VERSION", root);
    if (!tp_is_file(path)) return;                                          /* not a release folder */
    snprintf(path, sizeof path, "%s/.git", root);
    if (tp_written(path)) return;                                           /* somebody works on the source here */
    snprintf(build, sizeof build, "%s/%s", root, kCodegenConfig.build_dir_name);
    snprintf(path, sizeof path, "%s/%s", root, kCodegenConfig.gen_marker_relpath);
    const long long code = tp_written(path);
#if defined(_WIN32)
    snprintf(path, sizeof path, "%s/%s.exe", build, kCodegenConfig.exe_basename);
#else
    snprintf(path, sizeof path, "%s/%s", build, kCodegenConfig.exe_basename);
#endif
    const long long game = tp_written(path);
    snprintf(path, sizeof path, "%s/.ninja_log", build);
    const long long log = tp_written(path);
    if (!code || !game || code > game || log > game + 120 || tp_rebuild_running()) return;
    int n = 0;
    snprintf(gen, sizeof gen, "%s", kCodegenConfig.gen_marker_relpath);     /* generated/SCUS_946.47_dispatch.c */
    char* cut = strstr(gen, "_dispatch.c");
    for (int i = 0; cut && i < 1000; ++i) {
        snprintf(path, sizeof path, "%s/%.*s_full_%02d.c", root, (int)(cut - gen), gen, i);
        n += remove(path) == 0;
    }
    snprintf(gen, sizeof gen, "%s", kCodegenConfig.gen_marker_relpath);     /* beside it, the levels' code: overlays_static.c and _0000.c on */
    if ((cut = strrchr(gen, '/')) != NULL) *cut = 0;
    static const char* const kLevelCode[] = { "overlays_static.c", "AOT_STATIC_AUDIT.json" };
    for (int i = 0; i < 1002; ++i) {
        if (i < 2) snprintf(path, sizeof path, "%s/%s/%s", root, gen, kLevelCode[i]);
        else snprintf(path, sizeof path, "%s/%s/overlays_static_%04d.c", root, gen, i - 2);
        n += remove(path) == 0;
    }
    snprintf(path, sizeof path, "%s/.cache/aot-static", root);              /* where they were made */
    n += tp_remove_tree(path);
    for (size_t i = 0; i < sizeof kBuildFiles / sizeof *kBuildFiles; ++i) {
        snprintf(path, sizeof path, "%s/%s", build, kBuildFiles[i]);
        n += tp_remove_tree(path);
    }
    if (n) fprintf(stderr, "TreasurePlanet: %d files that only the setup needed are gone\n", n);
}
#endif

#if defined(TP_SETUP_HOST)
/* The setup keeps a whole copy of the disc in disc/ (prepare_disc.py). It is used when no disc is known, or
 * only one that isn't there any more (moved, deleted, its drive not plugged in, the game folder renamed): the
 * player's own image can go once the game is set up. A disc that is still there is left alone. */
#define TP_KEPT_DISC "Disney's Treasure Planet (USA)"
static int tp_kept_cue(const char* root, char* cue, size_t cap) {
    char bin[1400];
    snprintf(bin, sizeof bin, "%s/disc/" TP_KEPT_DISC ".bin", root);
    snprintf(cue, cap, "%s/disc/" TP_KEPT_DISC ".cue", root);
#if defined(_WIN32)
    for (char* c = cue; *c; ++c) if (*c == '/') *c = '\\';                  /* the window shows the path */
#endif
    return tp_is_file(bin) && tp_is_file(cue);
}

/* The file is there, and for a .cue the image it names too: the big .bin is the one people delete. */
static int tp_disc_is_there(const char* path) {
    const size_t n = strlen(path);
    if (!tp_is_file(path)) return 0;
    if (n < 4 || (strcmp(path + n - 4, ".cue") != 0 && strcmp(path + n - 4, ".CUE") != 0)) return 1;
    char line[1100], name[2600];
    FILE* f = fopen(path, "r");
    char *from = NULL, *to = NULL;
    while (f && !to && fgets(line, sizeof line, f))
        if (strstr(line, "FILE") && (from = strchr(line, '"')) != NULL) to = strchr(from + 1, '"');
    if (f) fclose(f);
    if (!to) return 1;                                                      /* not our business: the game looks at it */
    *to = '\0';
    const char* cut = strrchr(path, '/');
    const char* back = strrchr(path, '\\');
    if (!cut || (back && back > cut)) cut = back;
    snprintf(name, sizeof name, "%.*s%s", cut ? (int)(cut + 1 - path) : 0, path, from + 1);
    return tp_is_file(name) || tp_is_file(from + 1);
}

/* The disc the built game starts with: its settings' [disc] path, else the disc.cfg beside it, else the setup's. */
static int tp_noted_disc(const char* root, char* out, size_t cap) {
    char path[1400], line[2200], text[2200];
    text[0] = '\0';
    snprintf(path, sizeof path, "%s/%s/settings.toml", root, kCodegenConfig.build_dir_name);
    FILE* f = fopen(path, "r");
    int in_disc = 0;
    while (f && !text[0] && fgets(line, sizeof line, f)) {
        const char* s = line + strspn(line, " \t");
        if (*s == '[') in_disc = strncmp(s, "[disc]", 6) == 0;
        if (!in_disc || strncmp(s, "path", 4) != 0) continue;
        s += 4 + strspn(s + 4, " \t=");
        const char quote = *s;
        size_t n = 0;
        if (quote != '"' && quote != '\'') continue;
        for (++s; *s && *s != quote && n + 1 < sizeof text; ++s) {
            if (quote == '"' && *s == '\\' && s[1]) ++s;
            text[n++] = *s;
        }
        text[n] = '\0';
    }
    if (f) fclose(f);
    if (!text[0]) {
        snprintf(path, sizeof path, "%s/%s/disc.cfg", root, kCodegenConfig.build_dir_name);
        if (!tp_first_line(path, text, sizeof text)) {
            snprintf(path, sizeof path, "%s/disc.cfg", root);
            if (!tp_first_line(path, text, sizeof text)) return 0;
        }
    }
    const int whole = text[0] == '/' || text[0] == '\\' || (text[0] && text[1] == ':');
    snprintf(out, cap, "%s%s%s%s%s", whole ? "" : root, whole ? "" : "/", whole ? "" : kCodegenConfig.build_dir_name,
             whole ? "" : "/", text);
    return 1;
}

/* Not set up yet, the setup window is about to open: the copy goes into disc.cfg, the note the window's own
 * disc picker writes. An update then needs one press of Generate & rebuild. */
static void tp_kept_disc(void) {
    const char* root_env = getenv(kCodegenConfig.project_root_env);
    if (root_env && root_env[0]) return;
    char root[1024], note[1400], cue[1400], path[1400], known[1400];
    if (!tp_exe_dir(root, sizeof root)) return;
    snprintf(path, sizeof path, "%s/%s", root, kCodegenConfig.gen_marker_relpath);
    if (tp_is_file(path)) return;
    snprintf(note, sizeof note, "%s/disc.cfg", root);
    if (tp_first_line(note, known, sizeof known) && tp_disc_is_there(known)) return;
    if (!tp_kept_cue(root, cue, sizeof cue)) return;
    FILE* f = fopen(note, "w");
    if (!f) return;
    fprintf(f, "%s\n", cue);
    fclose(f);
    fprintf(stderr, "TreasurePlanet: the copy of the disc kept in disc/ is used\n");
}

/* Set up, the game is about to start: the copy goes on the command line (--disc), as RecompLauncher's start
 * does it, and the launcher notes it for the next time. */
static void tp_start_with_kept_disc(int* argc, char*** argv) {
    static char cue[1400], option[] = "--disc";
    const char* root_env = getenv(kCodegenConfig.project_root_env);
    const char* build_env = getenv(kCodegenConfig.build_dir_env);
    if ((root_env && root_env[0]) || (build_env && build_env[0])) return;   /* folders set by hand: theirs */
    for (int i = 1; i < *argc; ++i) if (strcmp((*argv)[i], option) == 0) return;
    char root[1024], path[1400], known[2700];
    if (!tp_exe_dir(root, sizeof root)) return;
    snprintf(path, sizeof path, "%s/%s", root, kCodegenConfig.gen_marker_relpath);
    if (!tp_is_file(path)) return;
    if (tp_noted_disc(root, known, sizeof known) && tp_disc_is_there(known)) return;
    if (!tp_kept_cue(root, cue, sizeof cue)) return;
    char** more = (char**)malloc(((size_t)*argc + 3) * sizeof *more);
    if (!more) return;
    memcpy(more, *argv, (size_t)*argc * sizeof *more);
    more[*argc] = option;
    more[*argc + 1] = cue;
    more[*argc + 2] = NULL;
    *argc += 2;
    *argv = more;                                                           /* kept until the hand-over */
    fprintf(stderr, "TreasurePlanet: the copy of the disc kept in disc/ is used\n");
}

/* What the setup's generate and build steps print also goes to logs/setup.log in the game folder, beside
 * the game's own logs (psxrecomp/tools/sdk_progress.py, user and PC names taken out): a failed setup leaves
 * something a player can send. Its helpers are child processes: they inherit the variable. */
static void tp_setup_log(void) {
    const char* set = getenv("PSXRECOMP_PROGRESS_LOG");
    if (set && set[0]) return;
    static char var[1500];
    char root[1024];
    if (!tp_exe_dir(root, sizeof root)) return;
    snprintf(var, sizeof var, "PSXRECOMP_PROGRESS_LOG=%s/logs/setup.log", root);
#if defined(_WIN32)
    SetEnvironmentVariableA("PSXRECOMP_PROGRESS_LOG", var + strlen("PSXRECOMP_PROGRESS_LOG="));
    _putenv(var);
#else
    putenv(var);
#endif
}
#endif

void psx_game_codegen_forward_if_built(int argc, char** argv) {
#if defined(TP_SETUP_HOST)
    tp_setup_log();
    tp_update_check();
    tp_clean_up();
    tp_kept_disc();
    tp_start_with_kept_disc(&argc, &argv);
#endif
    psxrecomp_codegen_host_forward_if_built(&kCodegenConfig, argc, argv);
}

