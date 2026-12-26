/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * AROS Archives as a software source: archives as their authors uploaded
 * them, without package manifests and without signatures.
 *
 * The source is built in and off until the user turns it on. It is no part of
 * the root's signed state. Beside the kept indexes of the signed sources
 * (sources_local.c) there are:
 *
 *   archives.on    present while the source is enabled
 *   archives.idx   the last FULLINDEX.readme, as the server sent it
 *   archives.at    when it was read
 *
 * A line of the index is
 *
 *   category filename size date [version] :description
 *
 * in Latin-1. The platform is a tag in the file name: x86_64-aros-v11 is
 * ABIv11, x86_64-aros is ABIv1. A name without a tag says nothing about its
 * platform, and that is what is reported; only the categories that hold no
 * programs (icons, themes, documents) are data for every system. Nothing of
 * the index is trusted:
 * categories and file names become parts of an address and of a file name
 * here, so only plain ones are taken. */
#define _POSIX_C_SOURCE 200809L
#include "archives.h"
#include "pkg_fs.h"
#include "pkg_target.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ARCHIVES_BASE "https://archives.arosworld.org/share"
#define ARCHIVES_INDEX "FULLINDEX.readme"
#define ARCHIVES_INDEX_MAX (16u * 1024 * 1024)
#define ARCHIVES_ROWS 65536u
#define ARCHIVES_ZIP_MAX (1024ull * 1024 * 1024)
#define ARCHIVES_LHA_MAX (64ull * 1024 * 1024)

static const char *base(void) {
#ifndef __AROS__
    const char *test = getenv("APKG_TEST_ARCHIVES");
    if (test && *test)
        return test;
#endif
    return ARCHIVES_BASE;
}
const char *ak_archives_address(void) { return base(); }
static int file_of(const char *root, const char *leaf, int create, char out[AK_PATH]) {
    char dir[AK_PATH];
    if (ak_root_data_path(root, "sources", dir, create) ||
        (create && (pkg_fs_path_is_link(dir) > 0 || pkg_fs_mkdirs(dir))))
        return -1;
    return ak_path(out, dir, leaf);
}

/* ---- on and off ---------------------------------------------------------- */

int ak_archives_enabled(const char *root) {
    char path[AK_PATH];
    return !file_of(root, "archives.on", 0, path) && ak_exists(path) == 1;
}
apkg_status ak_archives_enable(const char *root, int on) {
    static const char text[] = "AROS Archives is a software source of this drawer.\n";
    char path[AK_PATH];
    if (ak_archives_enabled(root) == !!on)
        return APKG_OK;
    if (file_of(root, "archives.on", on, path))
        return APKG_IO;
    if (!on)
        return pkg_fs_unlink(path) ? APKG_IO : APKG_OK;
    return pkg_fs_write_private(path, text, sizeof text - 1) ? APKG_IO : APKG_OK;
}

/* ---- the index ------------------------------------------------------------ */

/* The longer tag before the one it contains. "-" and "_" in a tag stand for
 * each other: x86-64_aros-v11 is in use as well. */
static const struct {
    const char *tag, *cpu, *abi;
} tags[] = {{"x86_64-aros-v11", "x86_64", "v11"},
            {"x86_64-v11-aros", "x86_64", "v11"},
            {"aarch64-aros-v11", "aarch64", "v11"},
            {"aarch64-aros", "aarch64", "v1"},
            {"x86_64-aros", "x86_64", "v1"},
            {"i386-aros", "i386", "v0"},
            {"x86-aros", "i386", "v0"},
            {"arosx86", "i386", "v0"},
            {"os3-68k-aros", "m68k", ""},
            {"m68k-aros", "m68k", ""},
            {"68k-aros", "m68k", ""},
            {"arm-aros", "arm", ""},
            {"powerpc-aros", "ppc", ""},
            {"ppc-aros", "ppc", ""},
            {"ppc-morphos", "morphos", ""},
            {"aarch64", "aarch64", "v1"},
            {"x86_64", "x86_64", "v1"},
            {"i386", "i386", "v0"},
            {"os3-68k", "m68k", ""},
            {"m68k", "m68k", ""},
            {"68k", "m68k", ""},
            {"ppc", "ppc", ""},
            {"src-aros", "source", ""},
            {"source", "source", ""},
            {"src", "source", ""}};
#define TAGS (sizeof tags / sizeof *tags)
/* Cross compilers name the system they run on beside the one they build
 * for: "i386-aros-gcc-4.5.2-macosx-x86_64-bin" is a program of macOS. */
#define CROSS "development/cross"
static const char *const hosts[] = {"macosx", "mingw32", "mingw64", "migw32", "cygwin", "linux"};
#define HOSTS (sizeof hosts / sizeof *hosts)
/* x86_64-aros was in use before x86_64 had two ABIs. What was uploaded before
 * the first archives with the v11 tag says nothing about its ABI. */
#define TWO_ABIS 202303150000ull
/* Categories without programs. */
static int data_category(const char *c) {
    return !strcmp(c, "graphics/icon") || !strcmp(c, "graphics/theme") || !strncmp(c, "document/", 9);
}
static const char *const suffixes[] = {".tar.gz", ".tar.bz2", ".tar.xz", ".tgz", ".tbz", ".lha", ".lzx", ".lzh",
                                       ".zip",    ".7z",      ".rar",    ".tar", ".gz",  ".bz2", ".xz"};
#define SUFFIXES (sizeof suffixes / sizeof *suffixes)

static int separator(char c) { return c == '.' || c == '-' || c == '_'; }
static int ends(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a > b && !strcmp(s + a - b, tail);
}
/* The tag with a separator before it and after it, in a lowercase name. */
static char *tag_in(char *name, const char *tag) {
    if (!*name)
        return NULL;
    for (char *at = name + 1; *at; at++) {
        size_t n = 0;
        while (tag[n] && (at[n] == tag[n] || (tag[n] == '-' && at[n] == '_') || (tag[n] == '_' && at[n] == '-')))
            n++;
        if (!tag[n] && separator(at[-1]) && (separator(at[n]) || !at[n]))
            return at;
    }
    return NULL;
}
/* What may follow the tag: "x86_64-aros-202612" is for the mainline of that
 * month. The characters it takes, 0 when there is none. */
static size_t month_after(const char *s, unsigned *month) {
    unsigned v = 0;
    if (*s != '-')
        return 0;
    for (int i = 1; i <= 6; i++) {
        if (!isdigit((unsigned char)s[i]))
            return 0;
        v = v * 10 + (unsigned)(s[i] - '0');
    }
    if ((s[7] && !separator(s[7])) || v < 200001 || v % 100 < 1 || v % 100 > 12)
        return 0;
    if (month)
        *month = v;
    return 7;
}
static int version_said(const char *v) { return *v && strcmp(v, "0"); }
/* "folio-0.7.x86_64-aros-v11.zip" of version 0.7 is folio: the version is
 * taken off only where the index states the same one. */
static void name_of(const char *file, const char *version, char out[ARCHIVES_ID]) {
    char stem[256], v[80], *at;
    size_t n = 0;
    snprintf(stem, sizeof stem, "%s", file);
    for (char *p = stem; *p; p++)
        *p = (char)tolower((unsigned char)*p);
    for (size_t i = 0; i < SUFFIXES; i++)
        if (ends(stem, suffixes[i])) {
            stem[strlen(stem) - strlen(suffixes[i])] = 0;
            break;
        }
    for (size_t i = 0; i < TAGS; i++)
        if ((at = tag_in(stem, tags[i].tag))) {
            char *rest = at + strlen(tags[i].tag);
            rest += month_after(rest, NULL);
            memmove(at - 1, rest, strlen(rest) + 1);
            break;
        }
    snprintf(v, sizeof v, "%s", version + (*version == 'v' || *version == 'V'));
    for (char *p = v; *p; p++)
        *p = (char)tolower((unsigned char)*p);
    if (version_said(v))
        for (at = stem; (at = strstr(at, v)); at++) {
            char *from = at, *to = at + strlen(v);
            if (*to && !separator(*to))
                continue;
            if (from > stem && from[-1] == 'v')
                from--;
            if (from > stem && separator(from[-1]))
                from--;
            else if (from != at || !strchr(v, '.') || from == stem || isdigit((unsigned char)from[-1]))
                continue; /* "lib2" of version 2 keeps its 2 */
            if (from == stem)
                continue;
            memmove(from, to, strlen(to) + 1);
            break;
        }
    if (!isalnum((unsigned char)stem[0]) || !isalpha((unsigned char)stem[0]))
        n = (size_t)snprintf(out, ARCHIVES_ID, "pkg-");
    for (const char *p = stem; *p && n + 1 < ARCHIVES_ID; p++) {
        char c = isalnum((unsigned char)*p) || separator(*p) ? *p : '-';
        if (!(c == '-' && n && out[n - 1] == '-') && !(separator(c) && !n))
            out[n++] = c;
    }
    while (n && separator(out[n - 1]))
        n--;
    out[n] = 0;
}
static int plain(const char *s, size_t n, int path) {
    if (!n || !isalnum((unsigned char)s[0]))
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && !strchr("._+-", s[i]) &&
            !(path && s[i] == '/' && i + 1 < n && isalnum((unsigned char)s[i + 1])))
            return 0;
    return 1;
}
/* "20251128-14.05" as 202511281405, 0 when it is something else. */
static uint64_t day_of(const char *s, size_t n) {
    uint64_t v = 0;
    if (n != 14 || s[8] != '-' || s[11] != '.')
        return 0;
    for (size_t i = 0; i < n; i++) {
        if (i == 8 || i == 11)
            continue;
        if (!isdigit((unsigned char)s[i]))
            return 0;
        v = v * 10 + (uint64_t)(s[i] - '0');
    }
    return v;
}
static size_t word(const char **p, const char *end) {
    const char *s;
    while (*p < end && (**p == ' ' || **p == '\t'))
        (*p)++;
    s = *p;
    while (*p < end && **p != ' ' && **p != '\t')
        (*p)++;
    return (size_t)(*p - s);
}
/* One line; 0 when it describes an archive, else -1. */
static int line_read(const char *s, const char *end, ak_archive *a) {
    const char *head = NULL, *p = s, *f[4];
    size_t n[4], k = 0;
    memset(a, 0, sizeof *a);
    for (const char *q = s; q + 1 < end && !head; q++)
        if (*q == ' ' && q[1] == ':')
            head = q;
    if (!head)
        return -1;
    for (int i = 0; i < 4; i++) {
        n[i] = word(&p, head);
        f[i] = p - n[i];
        if (!n[i])
            return -1;
    }
    if (n[0] >= sizeof a->category || n[1] >= sizeof a->file || !plain(f[0], n[0], 1) || !plain(f[1], n[1], 0))
        return -1;
    memcpy(a->category, f[0], n[0]);
    memcpy(a->file, f[1], n[1]);
    for (size_t i = 0; i < n[2]; i++) {
        if (!isdigit((unsigned char)f[2][i]) || a->size > UINT64_MAX / 10 - 9)
            return -1;
        a->size = a->size * 10 + (uint64_t)(f[2][i] - '0');
    }
    a->date = day_of(f[3], n[3]);
    /* What is left before the colon is the version, spaces included. */
    while (p < head && *p == ' ')
        p++;
    while (head > p && head[-1] == ' ')
        head--;
    for (; p < head && k + 1 < sizeof a->version; p++)
        a->version[k++] = (unsigned char)*p > 32 && (unsigned char)*p < 127 && *p != '"' && *p != '\\' ? *p : '-';
    for (p = strchr(s, ':'); p && p < end && !(p > s && p[-1] == ' '); p = memchr(p + 1, ':', (size_t)(end - p - 1)))
        ;
    if (p)
        for (p++; p < end && (*p == ' ' || *p == '\t'); p++)
            ;
    k = 0;
    for (; p && p < end && k + 3 < sizeof a->summary; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 0xa0) { /* Latin-1 to UTF-8 */
            a->summary[k++] = (char)(0xc0 | (c >> 6));
            a->summary[k++] = (char)(0x80 | (c & 63));
        } else
            a->summary[k++] = c < 32 || c > 126 ? ' ' : (char)c;
    }
    while (k && a->summary[k - 1] == ' ')
        a->summary[--k] = 0;
    char low[sizeof a->file];
    for (k = 0; k <= n[1]; k++)
        low[k] = (char)tolower((unsigned char)a->file[k]);
    char *tag;
    for (size_t i = 0; i < HOSTS && !strcmp(a->category, CROSS); i++)
        if (tag_in(low, hosts[i]))
            strcpy(a->cpu, "host");
    for (size_t i = 0; i < TAGS && !*a->cpu; i++)
        if ((tag = tag_in(low, tags[i].tag)) != NULL) {
            month_after(tag + strlen(tags[i].tag), &a->system);
            strcpy(a->cpu, tags[i].cpu);
            strcpy(a->abi, tags[i].abi);
            if (!strcmp(a->cpu, "x86_64") && !strcmp(a->abi, "v1") && !a->system && a->date && a->date < TWO_ABIS)
                *a->abi = 0;
            break;
        }
    a->format = ends(low, ".zip") ? AK_ARCHIVE_ZIP
                : ends(low, ".lha") || ends(low, ".lzh") ? AK_ARCHIVE_LHA
                                                         : AK_ARCHIVE_OTHER;
    name_of(a->file, a->version, a->id);
    return ak_valid_name(a->id) ? 0 : -1;
}
/* 1 when a is newer than b. Versions decide where they have an order; else
 * the later system, then the day of the upload. */
int ak_archive_newer(const ak_archive *a, const ak_archive *b) {
    const char *x = a->version + (*a->version == 'v' || *a->version == 'V'),
               *y = b->version + (*b->version == 'v' || *b->version == 'V');
    int order = version_said(x) && version_said(y) ? ak_version_compare(x, y) : 2;
    if (order == 1 || order == -1)
        return order == 1;
    if (a->system != b->system)
        return a->system > b->system;
    return a->date > b->date;
}
static int by_id(const void *x, const void *y) {
    const ak_archive *a = x, *b = y;
    int r = strcmp(a->id, b->id);
    if (!r)
        r = strcmp(a->cpu, b->cpu);
    if (!r)
        r = strcmp(a->abi, b->abi);
    if (!r)
        r = ak_archive_newer(b, a) - ak_archive_newer(a, b);
    if (!r)
        r = strcmp(a->category, b->category);
    return r ? r : strcmp(a->file, b->file);
}
apkg_status ak_archives_parse(const char *text, size_t size, const char *target, ak_archives *out) {
    struct pkg_target own;
    char why[160];
    size_t room = 0;
    int known = target && !pkg_target_parse(target, &own, why, sizeof why);
    memset(out, 0, sizeof *out);
    out->fetched = -1;
    for (const char *p = text, *stop = text + size; p < stop;) {
        const char *end = memchr(p, '\n', (size_t)(stop - p)), *next = end ? end + 1 : stop;
        if (!end)
            end = stop;
        while (end > p && (end[-1] == '\r' || end[-1] == ' '))
            end--;
        if (end > p && *p != ';') {
            if (out->n == ARCHIVES_ROWS) {
                ak_archives_free(out);
                return APKG_LIMIT;
            }
            if (out->n == room) {
                ak_archive *more = realloc(out->v, (room = room ? room * 2 : 512) * sizeof *more);
                if (!more) {
                    ak_archives_free(out);
                    return APKG_NOMEM;
                }
                out->v = more;
            }
            ak_archive *a = &out->v[out->n];
            if (line_read(p, end, a))
                out->unread++;
            else {
                a->compat = !*a->cpu && data_category(a->category) ? AK_COMPAT_DATA
                            : !*a->cpu || !known             ? AK_COMPAT_UNKNOWN
                            : strcmp(a->cpu, own.cpu)         ? AK_COMPAT_NO
                            : !*a->abi                        ? AK_COMPAT_UNKNOWN
                            : strcmp(a->abi, own.abi)         ? AK_COMPAT_NO
                                                              : AK_COMPAT_YES;
                out->n++;
            }
        }
        p = next;
    }
    if (out->n > 1)
        qsort(out->v, out->n, sizeof *out->v, by_id);
    return APKG_OK;
}
void ak_archives_free(ak_archives *l) {
    free(l->v);
    memset(l, 0, sizeof *l);
}
/* An answer that is a page about an error is no index. */
static int index_good(const char *path) {
    unsigned char *raw = NULL;
    size_t n = 0;
    ak_archives l;
    int good = 0;
    if (ak_read(path, &raw, &n, ARCHIVES_INDEX_MAX))
        return 0;
    if (!ak_archives_parse((const char *)raw, n, NULL, &l)) {
        good = l.n > 0 && l.unread <= l.n / 4;
        ak_archives_free(&l);
    }
    free(raw);
    return good;
}
void ak_archives_facts(const char *root, ak_source_kept_info *info) {
    char path[AK_PATH];
    unsigned char *raw = NULL;
    size_t n = 0;
    memset(info, 0, sizeof *info);
    info->fetched = -1;
    strcpy(info->published, "-");
    if (file_of(root, "archives.idx", 0, path) || ak_exists(path) != 1)
        return;
    info->present = 1;
    if (!file_of(root, "archives.at", 0, path) && !ak_read(path, &raw, &n, 64)) {
        char text[65];
        memcpy(text, raw, n);
        text[n] = 0;
        if (sscanf(text, "fetched=%lld", &info->fetched) != 1)
            info->fetched = -1;
    }
    free(raw);
}
apkg_status ak_archives_refresh(const char *root, int *changed, char detail[160]) {
    char path[AK_PATH], url[AK_PATH + 32], at[AK_PATH], text[64];
    apkg_error *error = NULL;
    *changed = 0;
    *detail = 0;
    if (file_of(root, "archives.idx", 1, path) || file_of(root, "archives.at", 1, at)) {
        snprintf(detail, 160, "the index cannot be kept locally");
        return APKG_IO;
    }
    snprintf(url, sizeof url, "%s/%s", base(), ARCHIVES_INDEX);
    apkg_status code = ak_fetch_list(url, path, ARCHIVES_INDEX_MAX, index_good, changed, &error);
    if (!code) {
        int n = snprintf(text, sizeof text, "fetched=%lld\n", (long long)time(NULL));
        if (pkg_fs_write_private(at, text, (size_t)n))
            code = APKG_IO;
    }
    if (code) {
        const apkg_error_view *v = error ? apkg_error_get(error) : NULL;
        if (v && v->message.size)
            snprintf(detail, 160, "%.*s", (int)v->message.size, v->message.data);
        else
            snprintf(detail, 160, "status %d", (int)code);
    }
    apkg_error_free(error);
    return code;
}
apkg_status ak_archives_read(const char *root, const char *target, ak_archives *out) {
    char path[AK_PATH];
    unsigned char *raw = NULL;
    size_t n = 0;
    ak_source_kept_info info;
    memset(out, 0, sizeof *out);
    out->fetched = -1;
    if (!ak_archives_enabled(root))
        return APKG_OK;
    ak_archives_facts(root, &info);
    if (!info.present)
        return APKG_OK;
    if (file_of(root, "archives.idx", 0, path) || ak_read(path, &raw, &n, ARCHIVES_INDEX_MAX))
        return APKG_IO;
    apkg_status code = ak_archives_parse((const char *)raw, n, target, out);
    free(raw);
    if (!code)
        out->fetched = info.fetched;
    return code;
}
const ak_archive *ak_archives_find(const ak_archives *l, const char *name) {
    const ak_archive *other = NULL;
    if (!strncmp(name, ARCHIVES_PREFIX, sizeof ARCHIVES_PREFIX - 1))
        name += sizeof ARCHIVES_PREFIX - 1;
    /* The newest of one name and platform is the first of them. */
    for (size_t i = 0; i < l->n; i++)
        if (!strcasecmp(l->v[i].id, name)) {
            if (l->v[i].compat == AK_COMPAT_YES)
                return &l->v[i];
            if (!other || other->compat < l->v[i].compat)
                other = &l->v[i];
        }
    return other;
}
int ak_archive_first(const ak_archives *l, size_t i) {
    return !i || strcmp(l->v[i].id, l->v[i - 1].id) || strcmp(l->v[i].cpu, l->v[i - 1].cpu) ||
           strcmp(l->v[i].abi, l->v[i - 1].abi);
}

/* ---- answers --------------------------------------------------------------- */

static const char *const formats[] = {"other", "zip", "lha"};
static const char *const compats[] = {"no", "unknown", "data", "yes"};
const char *ak_archive_format_word(const ak_archive *a) { return formats[a->format]; }
const char *ak_archive_compat_word(const ak_archive *a) { return compats[a->compat]; }
static int contains(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n)
        return 1;
    for (; *hay; hay++)
        if (!strncasecmp(hay, needle, n))
            return 1;
    return 0;
}
int ak_archive_matches(const ak_archive *a, const char *text) {
    return !text || contains(a->id, text) || contains(a->file, text) || contains(a->summary, text) ||
           contains(a->category, text);
}
void ak_archive_date(const ak_archive *a, char out[11]) {
    unsigned long long day = (unsigned long long)(a->date / 10000);
    out[0] = 0;
    if (a->date)
        snprintf(out, 11, "%04u-%02u-%02u", (unsigned)(day / 10000 % 10000), (unsigned)(day / 100 % 100),
                 (unsigned)(day % 100));
}
void ak_archive_url(const ak_archive *a, char *out, size_t size) {
    snprintf(out, size, "%s/%s/%s", base(), a->category, a->file);
}
static void text_or_null(ak_buf *b, const char *key, const char *v) {
    ak_buf_add(b, ",\"%s\":", key);
    if (*v)
        ak_put_text(b, v, strlen(v));
    else
        ak_buf_add(b, "null");
}
/* Canonical, as the other answers of the sources: sorted keys, numbers as
 * strings. The checksum is no part of it: the index has none. */
static void row_json(ak_buf *b, const ak_archive *a) {
    char day[11], url[AK_PATH + 160];
    ak_archive_date(a, day);
    ak_archive_url(a, url, sizeof url);
    ak_buf_add(b, "{\"abi\":");
    if (*a->abi)
        ak_buf_add(b, "\"%s\"", a->abi);
    else
        ak_buf_add(b, "null");
    ak_buf_add(b, ",\"archive_bytes\":\"%" PRIu64 "\"", a->size);
    text_or_null(b, "category", a->category);
    ak_buf_add(b, ",\"compatible\":\"%s\"", ak_archive_compat_word(a));
    text_or_null(b, "cpu", a->cpu);
    text_or_null(b, "file", a->file);
    ak_buf_add(b, ",\"format\":\"%s\",\"maturity\":null", ak_archive_format_word(a));
    text_or_null(b, "name", a->id);
    ak_buf_add(b, ",\"signature\":\"none\",\"source\":\"%s\"", APKG_ARCHIVES_NAME);
    text_or_null(b, "summary", a->summary);
    if (a->system)
        ak_buf_add(b, ",\"system\":\"%u\"", a->system);
    else
        ak_buf_add(b, ",\"system\":null");
    text_or_null(b, "uploaded", day);
    text_or_null(b, "url", url);
    text_or_null(b, "version", version_said(a->version) ? a->version : "");
    ak_buf_add(b, "}");
}
apkg_status ak_archive_json(const ak_archive *a, char **out) {
    ak_buf b = {0};
    b.max = AK_MAX;
    row_json(&b, a);
    if (b.bad) {
        free(b.data);
        return (apkg_status)b.bad;
    }
    *out = b.data;
    return APKG_OK;
}
apkg_status apkg_client_archives_search(const char *root, const char *text, int all, char **out, apkg_error **e) {
    ak_archives l;
    ak_buf b = {0};
    char *status = NULL, target[64] = "";
    size_t shown = 0, hidden = 0;
    if (e)
        *e = NULL;
    if (!root || !out)
        return APKG_INVALID;
    *out = NULL;
    apkg_status code = apkg_client_root_status(root, 0, &status, e);
    if (code)
        return code;
    char *tab = strchr(status, '\t');
    if (tab && tab[1] != '-')
        snprintf(target, sizeof target, "%.*s", (int)strcspn(tab + 1, "\t\n"), tab + 1);
    apkg_client_text_free(status);
    code = ak_archives_read(root, target, &l);
    if (code)
        return ak_fail(e, code, "the kept index of AROS Archives cannot be read", root);
    b.max = ARCHIVES_INDEX_MAX * 2;
    ak_buf_add(&b, "{\"archives\":[");
    for (size_t i = 0; i < l.n; i++) {
        if (!ak_archive_first(&l, i) || !ak_archive_matches(&l.v[i], text))
            continue;
        if (!all && l.v[i].compat < AK_COMPAT_DATA) {
            hidden++;
            continue;
        }
        ak_buf_add(&b, shown++ ? "," : "");
        row_json(&b, &l.v[i]);
    }
    ak_buf_add(&b, "],\"enabled\":%s,\"hidden\":\"%zu\"}", ak_archives_enabled(root) ? "true" : "false", hidden);
    ak_archives_free(&l);
    if (b.bad) {
        free(b.data);
        return ak_fail(e, (apkg_status)b.bad, "the index of AROS Archives is too large", root);
    }
    *out = b.data;
    return APKG_OK;
}

/* ---- the archive itself ------------------------------------------------------ */

apkg_status ak_archive_fetch_observed(const ak_archive *a, const char *path, const apkg_observer *observer, apkg_digest *digest,
                                      apkg_error **e) {
    char url[AK_PATH + 160];
    uint64_t size = 0;
    ak_archive_url(a, url, sizeof url);
    if (a->size > 2147483647u)
        return ak_fail(e, APKG_LIMIT, "the archive is larger than apkg downloads (2 GB)", a->file);
    /* One byte more than the index says, so that a longer file is seen as
     * another file and not as a cut one. */
    ak_import_progress progress = {0};
    progress.observer = observer;
    progress.subject = a->id;
    progress.total = a->size + 1;
    if (observer && pkg_fs_random(progress.operation_id.bytes, 16))
        return APKG_IO;
    apkg_status code = ak_fetch_watched(url, path, NULL, a->size + 1, observer ? &progress : NULL, digest, &size, e);
    if (code == APKG_LIMIT || (!code && size != a->size)) {
        if (!code)
            unlink(path);
        if (e) {
            apkg_error_free(*e);
            *e = NULL;
        }
        return ak_fail(e, APKG_INTEGRITY,
                       "the archive has another size than the index says; refresh the sources and try again", url);
    }
    return code;
}
apkg_status ak_archive_fetch(const ak_archive *a, const char *path, apkg_digest *digest, apkg_error **e) {
    return ak_archive_fetch_observed(a, path, NULL, digest, e);
}
static int beside(const char *directory, const char *leaf, char out[AK_PATH]) {
    if (!*directory) {
        if (strlen(leaf) >= AK_PATH)
            return -1;
        strcpy(out, leaf);
        return 0;
    }
    return ak_path(out, directory, leaf);
}
apkg_status ak_archive_download(const ak_archive *a, const char *directory, char path[AK_PATH], apkg_digest *digest,
                                apkg_error **e) {
    if (*directory && !pkg_fs_is_dir(directory))
        return ak_fail(e, APKG_NOT_FOUND, "there is no such drawer", directory);
    if (beside(directory, a->file, path))
        return ak_fail(e, APKG_LIMIT, "the path is too long", directory);
    if (ak_exists(path) != 0)
        return ak_fail(e, APKG_CONFLICT, "a file of this name is there already; nothing was downloaded", path);
    return ak_archive_fetch(a, path, digest, e);
}
apkg_status ak_archive_extract(const ak_archive *a, const char *directory, char path[AK_PATH], apkg_digest *digest,
                               apkg_error **e) {
    int (*unpack)(const char *, const char *, char[160]) = ak_client_unpacker();
    char packed[AK_PATH], leaf[ARCHIVES_ID + 8], why[160] = "";
    if (a->format == AK_ARCHIVE_OTHER || !unpack)
        return ak_fail(e, APKG_UNSUPPORTED, "apkg unpacks ZIP and LHA archives; download this one instead", a->file);
    if (a->size > (a->format == AK_ARCHIVE_LHA ? ARCHIVES_LHA_MAX : ARCHIVES_ZIP_MAX))
        return ak_fail(e, APKG_LIMIT, "the archive is too large to unpack here; download it instead", a->file);
    if (*directory && !pkg_fs_is_dir(directory))
        return ak_fail(e, APKG_NOT_FOUND, "there is no such drawer", directory);
    snprintf(leaf, sizeof leaf, "%s.part", a->id);
    if (beside(directory, a->id, path) || beside(directory, leaf, packed))
        return ak_fail(e, APKG_LIMIT, "the path is too long", directory);
    if (ak_exists(path) != 0 || ak_exists(packed) != 0)
        return ak_fail(e, APKG_CONFLICT, "a file or drawer of this name is there already; nothing was unpacked",
                       ak_exists(path) ? path : packed);
    apkg_status code = ak_archive_fetch(a, packed, digest, e);
    if (code)
        return code;
    /* Into a new drawer, so what fails can be taken away again. */
    if (mkdir(path, 0777))
        code = ak_fail(e, APKG_IO, "the drawer cannot be made", path);
    else if (unpack(packed, path, why)) {
        code = ak_fail(e, APKG_INVALID, why, a->file);
        ak_remove_tree(path);
    }
    unlink(packed);
    return code;
}
