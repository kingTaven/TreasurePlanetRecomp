/* test_main.c - run every test:  tp_tests <project folder>
 * Snapshots and blobs come from the project folder (research/disc, build-release); a
 * test whose files are missing is skipped, not failed. Exit code 1 if anything failed. */
#include "tp_test.h"
#include <stdlib.h>
#include <string.h>

int tt_failed = 0, tt_passed = 0, tt_skipped = 0;
const char *tt_root = ".";

int tt_file_exists(const char *relpath) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", tt_root, relpath);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}
static int toml(const char *start, const char *part) {
    char path[1024], line[4096];
    int found = 0;
    snprintf(path, sizeof path, "%s/game.toml", tt_root);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (!found && fgets(line, sizeof line, f)) found = strncmp(line, start, strlen(start)) == 0 && (!part || strstr(line, part));
    fclose(f);
    return found;
}
int tt_toml_has(const char *line) { return toml(line, NULL); }
int tt_toml_line_has(const char *key, const char *part) { return toml(key, part); }
void tt_skip(const char *what) { ++tt_skipped; fprintf(stderr, "    SKIP: %s not found\n", what); }
void tt_section(const char *name) { fprintf(stderr, "  %s\n", name); fprintf(stdout, "==== %s\n", name); fflush(stdout); }

unsigned tt_ram_diff(const uint8_t *before, uint32_t *first, unsigned nfirst) {
    const uint8_t *now = fake_ram();
    unsigned n = 0;
    for (uint32_t i = 0; i < 0x200000u; ++i)
        if (now[i] != before[i]) { if (n < nfirst) first[n] = 0x80000000u + i; ++n; }
    return n;
}

int main(int argc, char **argv) {
    if (argc > 1) tt_root = argv[1];
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/build-release/", tt_root);
    fake_set_exe_dir(dir);
    if (!freopen("tests.log", "w", stdout)) fprintf(stderr, "(plugin log stays on stdout)\n");
    fprintf(stderr, "Treasure Planet plugin tests (project %s)\n", tt_root);
    test_plugin();
    test_log();
    test_console();
    test_research();
    test_levelsel();
    test_customlevels();
    test_crash();
    test_render();
    test_order();
    test_scene();                       /* after test_render: that one wants the start of the GPU DMA aperture, as in the game */
    test_things();
    test_pace();
    test_live();
    test_autosave();
    test_sixty();
    test_rate();
    test_feats();
    test_keep();
    test_cull();
    test_report();
    test_title();
    test_char();
    test_ride();
    test_hud();
    test_tag();
    test_stick();
    fprintf(stderr, "%d checks passed, %d failed, %d skipped (plugin log: tests.log)\n", tt_passed, tt_failed, tt_skipped);
    return tt_failed ? 1 : 0;
}
