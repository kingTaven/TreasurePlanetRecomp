/* Title config for psxrecomp/host/psxrecomp_codegen_host.
 * Wired only when the build opts into -DPSX_SETUP_WIZARD=ON. */

#include "codegen_setup.h"

#include "psxrecomp_codegen_host.h"

#if defined(TP_SETUP_HOST)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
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
    if (stamped && strcmp(release, built) != 0)
        snprintf(why, sizeof why, "%s unzipped over a game built from %s", release, built);
    else if (!tp_is_file(path))
        snprintf(why, sizeof why, "the last build did not finish (no game in %s)", kCodegenConfig.build_dir_name);
    else
        return;
    if (tp_rebuild_running()) return;
    if (remove(marker) == 0) fprintf(stderr, "TreasurePlanet: %s: Generate & rebuild again\n", why);
}
#endif

#if defined(TP_SETUP_HOST)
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
#endif
    psxrecomp_codegen_host_forward_if_built(&kCodegenConfig, argc, argv);
}

