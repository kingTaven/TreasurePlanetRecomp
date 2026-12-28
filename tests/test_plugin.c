/* test_plugin.c - every [[plugin]] id in the manifest is registered by tp_plugin.c,
 * and everything registered is in the manifest (a typo on either side would silently
 * disable a feature). */
#include "tp_test.h"
#include "tp_game.h"
#include <string.h>

#define MANIFEST "mods/preloaded/packages/treasureplanet.debug/1.0.0/manifest.toml"

void test_plugin(void) {
    tt_section("plugin registrations match the manifest");
    char path[1024], line[512], ids[32][96];
    int nids = 0;
    snprintf(path, sizeof path, "%s/%s", tt_root, MANIFEST);
    FILE *f = fopen(path, "r");
    if (!f) { tt_skip(MANIFEST); return; }
    int in_plugin = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') in_plugin = strncmp(line, "[[plugin]]", 10) == 0;
        char id[96];
        if (in_plugin && sscanf(line, " id = \"%95[^\"]\"", id) == 1 && nids < 32) snprintf(ids[nids++], sizeof ids[0], "%s", id);
    }
    fclose(f);
    const fake_reg *r;
    const int nr = fake_registrations(&r);
    for (int i = 0; i < nids; ++i) {
        int found = 0;
        for (int k = 0; k < nr; ++k) if (r[k].kind != 3 && strcmp(r[k].id, ids[i]) == 0) found = 1;
        CHECK(found, "manifest plugin %s is not registered", ids[i]);
    }
    for (int k = 0; k < nr; ++k) {
        if (r[k].kind == 3) continue;
        int found = 0;
        for (int i = 0; i < nids; ++i) if (strcmp(r[k].id, ids[i]) == 0) found = 1;
        CHECK(found, "registered plugin %s is not in the manifest", r[k].id);
    }
    CHECK(nids >= 9, "only %d plugins in the manifest", nids);

    tt_section("every function hook is compiled into the game");
    int hooks = 0;
    for (int k = 0; k < nr; ++k) {
        if (!r[k].address) continue;
        char hex[16];
        snprintf(hex, sizeof hex, "\"0x%08X\"", r[k].address);
        CHECK(tt_toml_line_has("mod_function_entry_funcs", hex), "%s (%s) is not in game.toml's mod_function_entry_funcs", hex, r[k].id);
        ++hooks;
    }
    CHECK(hooks >= 10, "only %d function hooks", hooks);

    tt_section("the game's messages and crashes are caught with every mod off");
    static const uint32_t always[] = { TP_HOOK_PUTS, TP_HOOK_PRINTF, TP_HOOK_DEBUG_PRINT, TP_HOOK_ERROR, TP_HOOK_EXCEPTION, TP_HOOK_RENDER_OVERFLOW };
    for (size_t i = 0; i < sizeof always / sizeof always[0]; ++i) {
        int standard = 0, mods = 0;
        for (int k = 0; k < nr; ++k) if (r[k].address == always[i]) { if (r[k].kind == 3) ++standard; else ++mods; }
        CHECK(standard == 1 && mods == 0, "hook 0x%08X: %d standard, %d of a mod (the framework runs those only while the mod is on)", always[i], standard, mods);
    }

    tt_section("the wobble fix follows a picture while it is drawn");
    fake_wobble_rest = -1;
    fake_enter(TP_HOOK_DRAW);
    CHECK(fake_wobble_rest == 0, "draw_step begins: awake");
    fake_enter(TP_HOOK_FRAME);
    CHECK(fake_wobble_rest == 0, "the level's own drawing is still to come: awake");
    fake_enter(TP_HOOK_LOGIC);
    CHECK(fake_wobble_rest == 1, "the next frame's logic begins: at rest");
}
