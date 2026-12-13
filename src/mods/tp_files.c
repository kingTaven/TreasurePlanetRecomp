/* tp_files.c - files by UTF-8 path, for every module. No SDL here: the tests build it too.
 *
 * The mods build paths from tp_exe_dir(), which is UTF-8 (SDL). On Windows the C library's fopen, stat,
 * remove, rename and mkdir read a path in the ANSI code page, so a game folder with a letter outside
 * plain ASCII was not found: C:\Users\José\... in UTF-8 reads as C:\Users\JosÃ©\... (2026-12-06 audit:
 * the widescreen setting was never kept there, and a crash report lost its settings files). Here a path
 * that is valid UTF-8 goes through the wide functions; one that isn't (ANSI bytes from somewhere else)
 * goes to the C library as before. Names found in a folder, full paths and environment values come back
 * as UTF-8. */
#include "tp_platform.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#ifdef _WIN32
static wchar_t *tp_wide_path(const char *s) {          /* UTF-8 to UTF-16, malloc'd; NULL if s isn't UTF-8 */
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc((size_t)n * sizeof *w) : NULL;
    if (w && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) { free(w); w = NULL; }
    return w;
}

static int tp_from_wide(const wchar_t *w, char *out, size_t cap) {   /* UTF-16 to UTF-8; 0 if it doesn't fit */
    if (!cap) return 0;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) <= 0) { out[0] = '\0'; return 0; }
    return 1;
}
#endif

FILE *tp_fopen(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t *p = tp_wide_path(path), *m = tp_wide_path(mode);
    FILE *f = p && m ? _wfopen(p, m) : fopen(path, mode);
    free(p);
    free(m);
    return f;
#else
    return fopen(path, mode);
#endif
}

FILE *tp_freopen(const char *path, const char *mode, FILE *stream) {
#ifdef _WIN32
    wchar_t *p = tp_wide_path(path), *m = tp_wide_path(mode);
    FILE *f = p && m ? _wfreopen(p, m, stream) : freopen(path, mode, stream);
    free(p);
    free(m);
    return f;
#else
    return freopen(path, mode, stream);
#endif
}

int tp_file_info(const char *path, long long *mtime, long long *size) {
#ifdef _WIN32
    struct _stat64 st;
    wchar_t *p = tp_wide_path(path);
    const int ok = p ? _wstat64(p, &st) == 0 : _stat64(path, &st) == 0;
    free(p);
#else
    struct stat st;
    const int ok = stat(path, &st) == 0;
#endif
    if (mtime) *mtime = ok ? (long long)st.st_mtime : -1;
    if (size) *size = ok ? (long long)st.st_size : -1;
    return ok;
}

int tp_remove(const char *path) {
#ifdef _WIN32
    wchar_t *p = tp_wide_path(path);
    const int r = p ? _wremove(p) : remove(path);
    free(p);
    return r == 0;
#else
    return remove(path) == 0;
#endif
}

int tp_rename(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t *a = tp_wide_path(from), *b = tp_wide_path(to);
    const int r = a && b ? _wrename(a, b) : rename(from, to);
    free(a);
    free(b);
    return r == 0;
#else
    return rename(from, to) == 0;
#endif
}

int tp_replace_file(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t *a = tp_wide_path(from), *b = tp_wide_path(to);
    const DWORD how = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    const int ok = a && b ? MoveFileExW(a, b, how) != 0 : MoveFileExA(from, to, how) != 0;
    free(a);
    free(b);
    return ok;
#else
    return rename(from, to) == 0;
#endif
}

int tp_make_dir(const char *path) {
#ifdef _WIN32
    wchar_t *p = tp_wide_path(path);
    const int ok = p ? _wmkdir(p) == 0 || GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES
                     : _mkdir(path) == 0 || GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
    free(p);
    return ok;
#else
    return mkdir(path, 0755) == 0 || access(path, F_OK) == 0;
#endif
}

int tp_full_path(const char *path, char *out, unsigned cap) {
#ifdef _WIN32
    wchar_t *p = tp_wide_path(path), full[1024];
    const int ok = p && _wfullpath(full, p, sizeof full / sizeof full[0]) != NULL && tp_from_wide(full, out, cap);
    free(p);
    return ok;
#else
    char full[4096];
    if (!realpath(path, full)) return 0;
    snprintf(out, cap, "%s", full);
    return strlen(full) < cap;
#endif
}

void tp_list_dir(const char *dir, const char *prefix, void (*each)(const char *name, void *ctx), void *ctx) {
#ifdef _WIN32
    char pattern[1024], name[1024];
    snprintf(pattern, sizeof pattern, "%s%s*", dir, prefix);
    wchar_t *p = tp_wide_path(pattern);
    if (!p) return;                                    /* not UTF-8: no folder of ours */
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(p, &fd);
    free(p);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && tp_from_wide(fd.cFileName, name, sizeof name)) each(name, ctx);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    char d[1024];
    snprintf(d, sizeof d, "%s", dir[0] ? dir : ".");
    size_t n = strlen(d);
    while (n > 1u && d[n - 1] == '/') d[--n] = '\0';
    DIR *h = opendir(d);
    if (!h) return;
    const size_t pl = strlen(prefix);
    struct dirent *e;
    while ((e = readdir(h)) != NULL) {
        if (e->d_name[0] == '.' || strncmp(e->d_name, prefix, pl) != 0) continue;
        /* files only, as on Windows: a caller that removes what it lists must never take a folder with it */
        char full[2048];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", d, e->d_name);
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) continue;
        each(e->d_name, ctx);
    }
    closedir(h);
#endif
}

int tp_env_utf8(const char *name, char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = '\0';
#ifdef _WIN32
    wchar_t wname[64];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 64)) return 0;
    const wchar_t *v = _wgetenv(wname);
    return v && v[0] && tp_from_wide(v, out, cap);
#else
    const char *v = getenv(name);
    if (!v || !v[0] || strlen(v) >= cap) return 0;
    snprintf(out, cap, "%s", v);
    return 1;
#endif
}
