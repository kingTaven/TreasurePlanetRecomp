/* test_plugin.c - every [[plugin]] id in the manifest is registered by tp_plugin.c,
 * and everything registered is in the manifest (a typo on either side would silently
 * disable a feature). */
#include "tp_test.h"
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
}
