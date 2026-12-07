/* tp_guest.c - see tp_guest.h */
#include "tp_guest.h"
#include "tp_game.h"
#include "tp_platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void tp_copy_words(uint32_t dst, uint32_t src, uint32_t bytes) {
    for (uint32_t k = 0; k < bytes; k += 4u) tp_w32(dst + k, tp_r32(src + k));
}
void tp_fill_words(uint32_t dst, uint32_t value, uint32_t bytes) {
    for (uint32_t k = 0; k < bytes; k += 4u) tp_w32(dst + k, value);
}
void tp_write_string(uint32_t dst, const char *s, uint32_t field_size) {
    uint32_t i = 0;
    for (; s[i] && i + 1u < field_size; ++i) tp_w8(dst + i, (uint8_t)s[i]);
    for (; i < field_size; ++i) tp_w8(dst + i, 0u);
}

int tp_is_model(uint32_t m) {
    return (tp_is_ram(m) || tp_is_mod_mem(m)) && (m & 3u) == 0u && tp_r32(m) == TP_MODEL_TAG;
}
int tp_is_record(uint32_t r) {
    return (tp_is_ram(r) || tp_is_mod_mem(r)) && (r & 3u) == 0u && (tp_r32(r - 4u) >> 16) == TP_REC_TAG_HI;
}

uint32_t tp_model_seam_ptr(uint32_t model) {
    const uint32_t parts = tp_r8(model + TP_MODEL_PARTS);
    return tp_r32(model + 48u * (parts ? parts - 1u : 0u) + 0x34u);
}
uint32_t tp_model_seam_words(uint32_t model) {
    const uint32_t n = (uint32_t)tp_r8(model + TP_MODEL_SEAMS) + tp_r8(model + TP_MODEL_SEAMS + 3u);
    return n > 64u ? 64u : n;
}

uint8_t *tp_read_exe_file(const char *name, long *size, char *path_out, unsigned path_cap) {
    char path[1024];
    snprintf(path, sizeof path, "%s%s", tp_exe_dir(), name);
    if (path_out && path_cap) snprintf(path_out, path_cap, "%s", path);
    *size = 0;
    FILE *f = tp_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = n > 0 ? (uint8_t *)malloc((size_t)n + 4u) : NULL;
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(data); return NULL; }
    fclose(f);
    data[n] = data[n + 1] = data[n + 2] = data[n + 3] = 0;   /* readable past the end in 4-byte steps */
    *size = n;
    return data;
}

int tp_dump_guest(const char *path, uint32_t from, uint32_t to) {
    FILE *f = tp_fopen(path, "wb");
    if (!f) return 0;
    for (uint32_t a = from; a < to; a += 4u) {
        const uint32_t w = tp_r32(a);
        fwrite(&w, 4, 1, f);
    }
    fclose(f);
    return 1;
}

int tp_guest_string(uint32_t addr, char *out, unsigned n) {
    if (!n) return -1;
    out[0] = '\0';
    if (!tp_is_ram(addr) && !tp_is_mod_mem(addr)) return -1;
    unsigned i = 0;
    for (; i + 1u < n && (tp_is_ram(addr + i) || tp_is_mod_mem(addr + i)); ++i) {
        const char c = (char)tp_r8(addr + i);
        if (!c) break;
        out[i] = c;
    }
    out[i] = '\0';
    return (int)i;
}

int tp_guest_format(char *out, unsigned n, uint32_t fmt, const uint32_t *args, unsigned nargs) {
    char f[256];
    unsigned o = 0, a = 0;
    if (!n) return 0;
    out[0] = '\0';
    if (tp_guest_string(fmt, f, sizeof f) < 0) return 0;
#define TP_NEXT() (a < nargs ? args[a++] : 0u)
#define TP_PUT(...) do { if (o < n) { const int w_ = snprintf(out + o, n - o, __VA_ARGS__); \
                                        if (w_ > 0) o += (unsigned)w_ < n - o ? (unsigned)w_ : n - o - 1u; } } while (0)
    for (const char *p = f; *p && o + 1u < n; ++p) {
        if (*p != '%') { out[o++] = *p; out[o] = '\0'; continue; }
        const char *start = p++;
        char spec[32];
        unsigned s = 0;
        spec[s++] = '%';
        while (*p && strchr("-+ #0", *p)) { if (s < 20) spec[s++] = *p; ++p; }
        int width = -1, prec = -1;
        if (*p == '*') { width = (int)(int32_t)TP_NEXT(); ++p; }
        else while (*p >= '0' && *p <= '9') { width = (width < 0 ? 0 : width * 10) + (*p - '0'); ++p; }
        if (*p == '.') { ++p; prec = 0; if (*p == '*') { prec = (int)(int32_t)TP_NEXT(); ++p; }
                         else while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); ++p; } }
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'L') ++p;     /* all 32-bit on the PS1 */
        if (width > 200) width = 200;
        if (prec > 200) prec = 200;
        if (width >= 0) s += (unsigned)snprintf(spec + s, sizeof spec - s, "%d", width);
        if (prec >= 0)  s += (unsigned)snprintf(spec + s, sizeof spec - s, ".%d", prec);
        const char conv = *p;
        if (!conv) { TP_PUT("%s", start); break; }
        spec[s] = conv; spec[s + 1] = '\0';
        switch (conv) {
        case 'd': case 'i': TP_PUT(spec, (int)(int32_t)TP_NEXT()); break;
        case 'u': case 'x': case 'X': case 'o': TP_PUT(spec, (unsigned)TP_NEXT()); break;
        case 'c': TP_PUT(spec, (int)(TP_NEXT() & 0xFFu)); break;
        case 'p': TP_PUT("0x%08X", (unsigned)TP_NEXT()); break;
        case 's': {
            char str[256];
            const uint32_t sa = TP_NEXT();
            if (tp_guest_string(sa, str, sizeof str) < 0) snprintf(str, sizeof str, "(bad pointer %08X)", (unsigned)sa);
            TP_PUT(spec, str);
            break;
        }
        case '%': TP_PUT("%%"); break;
        default:  TP_PUT("%.*s", (int)(p - start + 1), start); break;   /* unknown: copied as is */
        }
    }
#undef TP_NEXT
#undef TP_PUT
    return (int)o;
}
