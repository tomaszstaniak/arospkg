/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 *
 * Pruning of a root's store: the verified objects and the fetched archives.
 * Nothing but pruning ever removes from the store, so on a small volume, or
 * with a store that holds a whole system, it is what keeps the store to the
 * bytes repair of the installed versions needs. */
#define _POSIX_C_SOURCE 200809L
#include "apkg_client.h"
#include "internal.h"
#include "pkg_fs.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

typedef struct {
    char (*names)[65];
    size_t count, capacity;
} digests;
static int digest_compare(const void *a, const void *b) {
    return strcmp(a, b);
}
/* A prune retains only this root's live objects. Bind an external store
 * before its first import so a second root cannot lose its repair data. */
static apkg_status store_binding(const char *store, const char *root, int claim) {
    char owner[AK_PATH], objects[AK_PATH], archives[AK_PATH], temp[AK_PATH];
    unsigned char *bytes = NULL, random[16];
    char leaf[64] = ".apkg-owner.";
    size_t size = 0;
    if (!*store)
        return APKG_OK;
    if (ak_path(owner, store, ".apkg-owner") ||
        ak_path(objects, store, "objects") || ak_path(archives, store, "archives"))
        return APKG_LIMIT;
    if (!ak_exists(owner)) {
        if (ak_exists(objects) || ak_exists(archives)) {
            /* Another first writer may already have published its marker. */
            if (ak_exists(owner) != 1)
                return APKG_CONFLICT;
        } else {
            if (!claim)
                return APKG_OK;
            if (pkg_fs_random(random, sizeof random))
                return APKG_IO;
            ak_tohex(random, sizeof random, leaf + strlen(leaf));
            if (ak_path(temp, store, leaf))
                return APKG_LIMIT;
            if (ak_write(temp, root, strlen(root), 1)) {
                unlink(temp);
                return APKG_IO;
            }
            if (ak_publish(temp, owner)) {
                unlink(temp);
                if (ak_exists(owner) != 1)
                    return APKG_IO;
            }
            if (ak_sync_dir(store))
                return APKG_IO;
        }
    }
    if (ak_read(owner, &bytes, &size, AK_PATH))
        return APKG_IO;
    int matches = size == strlen(root) && !memcmp(bytes, root, size);
    free(bytes);
    return matches ? APKG_OK : APKG_CONFLICT;
}
apkg_status ak_store_claim(apkg_ctx *c) {
    return store_binding(c->store, c->root, 1);
}
/* Check the path owner without claiming an unused staging store. */
apkg_status ak_store_check(const char *store, const char *root) {
    if (pkg_fs_path_is_link(store) != 0)
        return APKG_CONFLICT;
    return store_binding(store, root, 0);
}
static int hex_name(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return 1;
}
/* 1 object, 2 archive, 3 unfinished transfer or one kept for a report, 0 not a name the engine gives. */
static int store_name(const char *name) {
    size_t n = strlen(name);
    if (n == 64 && hex_name(name, 64))
        return 1;
    if (n == 68 && hex_name(name, 64) && !strcmp(name + 64, ".pkg"))
        return 2;
    if (n == 42 && !strncmp(name, ".incoming.", 10) && hex_name(name + 10, 32))
        return 3;
    if (n == 73 && hex_name(name, 64) && !strcmp(name + 64, ".rejected"))
        return 3;
    return 0;
}
static apkg_status keep_add(digests *keep, const char *sha, size_t max) {
    if (keep->count == keep->capacity) {
        size_t capacity = keep->capacity ? keep->capacity * 2 : 256;
        char (*grown)[65];
        if (capacity > max / 65)
            return APKG_LIMIT;
        grown = calloc(capacity, 65);
        if (!grown)
            return APKG_NOMEM;
        if (keep->count)
            memcpy(grown, keep->names, keep->count * 65);
        free(keep->names);
        keep->names = grown;
        keep->capacity = capacity;
    }
    strcpy(keep->names[keep->count++], sha);
    return APKG_OK;
}
/* Every content digest one installed entry lists. */
static apkg_status keep_entry(const ak_json *j, int entry, digests *keep, size_t max) {
    int files = ak_member(j, ak_member(j, ak_member(j, entry, "descriptor"), "body"), "files");
    apkg_status code = APKG_OK;
    if (files < 0)
        return APKG_INVALID;
    for (size_t f = (size_t)files + 1; f < j->tokens[files].next && !code;
         f = j->tokens[f].next) {
        char sha[65];
        if (!ak_equal(j, ak_member(j, (int)f, "type"), "file"))
            continue;
        if (ak_string(j, ak_member(j, (int)f, "sha256"), sha, sizeof sha))
            code = APKG_INVALID;
        else
            code = keep_add(keep, sha, max);
    }
    return code;
}
typedef struct {
    digests *keep;
    size_t max;
} keeping;
/* The files of a root state's installed packages, or of one entry. */
static apkg_status keep_text(void *user, const char *text) {
    keeping *k = user;
    ak_json j = {0};
    apkg_status code = APKG_OK;
    int parsed = ak_json_parse(text, strlen(text), &j);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    if (ak_member(&j, 0, "descriptor") >= 0)
        code = keep_entry(&j, 0, k->keep, k->max);
    else {
        int rows = ak_member(&j, ak_member(&j, 0, "body"), "installed");
        if (rows < 0)
            code = APKG_INVALID;
        else
            for (size_t r = (size_t)rows + 1; r < j.tokens[rows].next && !code; r = j.tokens[r].next)
                code = keep_entry(&j, (int)r, k->keep, k->max);
    }
    ak_json_free(&j);
    return code;
}
/* ---- the downloads kept --------------------------------------------------
 * Archives stay so that an application is installed again without another
 * download, up to a limit of space that is the user's own; those used longest
 * ago go first. Their bytes are in the objects of what is installed, and no
 * rollback needs them. The limit is one number, in MiB. */
#define DOWNLOADS_LIMIT 128
static int limit_path(char out[AK_PATH]) {
#ifdef __AROS__
    strcpy(out, "ENVARC:arospkg/downloads");
    return 0;
#else
    const char *p = getenv("APKG_TEST_DOWNLOADS"); /* as APKG_TEST_PLACES */
    if (!p || !*p || strlen(p) >= AK_PATH)
        return -1;
    strcpy(out, p);
    return 0;
#endif
}
static uint64_t downloads_limit(void) {
    char path[AK_PATH], *end;
    unsigned char *text = NULL;
    size_t n = 0;
    unsigned long mib = DOWNLOADS_LIMIT;
    if (!limit_path(path) && !ak_read(path, &text, &n, 32) && n && text[0] >= '0' && text[0] <= '9') {
        mib = strtoul((char *)text, &end, 10);
        if (*end && *end != '\n')
            mib = DOWNLOADS_LIMIT;
    }
    free(text);
    return (uint64_t)(mib > APKG_DOWNLOADS_MOST ? APKG_DOWNLOADS_MOST : mib) << 20;
}
apkg_status apkg_client_downloads_limit(unsigned mib, apkg_error **e) {
    char path[AK_PATH], text[16];
    if (e)
        *e = NULL;
    if (mib > APKG_DOWNLOADS_MOST)
        return ak_fail(e, APKG_INVALID, "the limit is a number of MiB, at most 65536", "");
    if (limit_path(path))
        return ak_fail(e, APKG_UNSUPPORTED, "this setting is kept on AROS only", "");
#ifdef __AROS__
    if (ak_exists("ENVARC:arospkg") != 1 && mkdir("ENVARC:arospkg", 0777))
        return ak_fail(e, APKG_IO, "the drawer for your settings cannot be created", "ENVARC:arospkg");
#endif
    int n = snprintf(text, sizeof text, "%u\n", mib);
    return pkg_fs_write_atomic(path, text, (size_t)n)
               ? ak_fail(e, APKG_IO, "the limit for downloads cannot be written", path) : APKG_OK;
}
/* A download that is used again is the newest one. A time that cannot be set
 * costs another download at worst. */
void ak_archive_used(const char *path) {
    struct utimbuf now;
    now.actime = now.modtime = time(NULL);
    (void)utime(path, &now);
}
typedef struct {
    char name[69];
    long long when;
    uint64_t size;
} dated;
static int newest_first(const void *a, const void *b) {
    const dated *x = a, *y = b;
    return x->when != y->when ? (x->when < y->when) - (x->when > y->when) : strcmp(x->name, y->name);
}
/* The archives of the drawer with their sizes and times; what cannot be
 * looked at has neither. The caller frees them, also after a failure. */
static apkg_status dated_list(const char *dir, dated **out, size_t *found) {
    char path[AK_PATH];
    dated *all = NULL;
    size_t count = 0, capacity = 0;
    struct stat st;
    struct dirent *entry;
    apkg_status code = APKG_OK;
    DIR *d = opendir(dir);
    if (!d)
        return APKG_IO;
    while ((entry = readdir(d))) {
        if (store_name(entry->d_name) != 2)
            continue;
        if (count == capacity) {
            dated *grown = realloc(all, (capacity = capacity ? capacity * 2 : 64) * sizeof *all);
            if (!grown) {
                code = APKG_NOMEM;
                break;
            }
            all = grown;
        }
        strcpy(all[count++].name, entry->d_name);
    }
    closedir(d);
    for (size_t i = 0; i < count; i++) {
        all[i].when = 0, all[i].size = 0;
        if (ak_path(path, dir, all[i].name) || pkg_fs_lstat(path, &st) || !S_ISREG(st.st_mode))
            continue;
        all[i].when = (long long)st.st_mtime;
        all[i].size = (uint64_t)st.st_size;
    }
    *out = all;
    *found = count;
    return code;
}
/* Every archive with its size and time. `limit` NULL only counts; else the
 * oldest go until the rest fits, and what went is counted. */
static apkg_status old_archives(apkg_ctx *c, const uint64_t *limit, uint64_t *files, uint64_t *bytes) {
    char dir[AK_PATH], path[AK_PATH];
    dated *all = NULL;
    size_t count = 0;
    uint64_t held = 0;
    struct stat st;
    apkg_status code = APKG_OK;
    if (ak_store_path(c, "archives", dir))
        return ak_layout_errno_status(APKG_LIMIT);
    if (pkg_fs_lstat(dir, &st))
        return errno == ENOENT ? APKG_OK : APKG_IO;
    if (!S_ISDIR(st.st_mode) || pkg_fs_path_is_link(dir) != 0)
        return APKG_UNSUPPORTED;
    code = dated_list(dir, &all, &count);
    if (!limit)
        for (size_t i = 0; i < count && !code; i++)
            if (all[i].when || all[i].size) {
                ++*files;
                *bytes += all[i].size;
            }
    if (!code && limit) {
        if (count > 1)
            qsort(all, count, sizeof *all, newest_first);
        for (size_t i = 0; i < count && !code; i++) {
            /* A smaller one further on may still fit: the order is by use,
             * and what does not fit is passed over. */
            if (all[i].size <= *limit - held) {
                held += all[i].size;
                continue;
            }
            if (ak_path(path, dir, all[i].name) || unlink(path))
                code = APKG_IO;
            else {
                if (files)
                    ++*files;
                if (bytes)
                    *bytes += all[i].size;
            }
        }
    }
    free(all);
    return code;
}
/* Names are collected before anything is removed: a DOS directory scan does
 * not survive deletions made under it. */
static apkg_status prune_directory(apkg_ctx *c, const char *kind,
                                   const digests *keep, uint64_t *files,
                                   uint64_t *bytes) {
    char dir[AK_PATH], path[AK_PATH], (*names)[80] = NULL;
    size_t count = 0, capacity = 0;
    struct stat st;
    struct dirent *entry;
    DIR *d;
    apkg_status code = APKG_OK;
    if (ak_store_path(c, kind, dir))
        return ak_layout_errno_status(APKG_LIMIT);
    if (pkg_fs_lstat(dir, &st))
        return errno == ENOENT ? APKG_OK : APKG_IO;
    if (!S_ISDIR(st.st_mode) || pkg_fs_path_is_link(dir) != 0)
        return APKG_UNSUPPORTED;
    d = opendir(dir);
    if (!d)
        return APKG_IO;
    errno = 0;
    while ((entry = readdir(d))) {
        int what = store_name(entry->d_name);
        if (what == 1 && keep->count &&
            bsearch(entry->d_name, keep->names, keep->count, 65,
                    digest_compare))
            what = 0;
        if (what) {
            if (count == capacity) {
                size_t grown = capacity ? capacity * 2 : 256;
                char (*next)[80] = calloc(grown, 80);
                if (!next) {
                    code = APKG_NOMEM;
                    break;
                }
                if (count)
                    memcpy(next, names, count * 80);
                free(names);
                names = next;
                capacity = grown;
            }
            strcpy(names[count++], entry->d_name);
        }
        errno = 0;
    }
    if (!code && errno)
        code = APKG_IO;
    closedir(d);
    for (size_t i = 0; i < count && !code; i++) {
        if (ak_path(path, dir, names[i]))
            code = APKG_LIMIT;
        else if (pkg_fs_lstat(path, &st))
            code = errno == ENOENT ? APKG_OK : APKG_IO;
        else if (!S_ISREG(st.st_mode))
            continue; /* not something the engine stored */
        else if (unlink(path))
            code = APKG_IO;
        else {
            if (files)
                ++*files;
            if (bytes)
                *bytes += (uint64_t)st.st_size;
        }
    }
    free(names);
    if (!code && count && ak_sync_dir(dir))
        code = APKG_IO;
    return code;
}
/* Caller holds the mutation lock. */
apkg_status ak_store_prune(apkg_ctx *c, int flags, uint64_t *files, uint64_t *bytes) {
    apkg_snapshot *s = NULL;
    digests keep = {0};
    apkg_status code = ak_snapshot(c, &s, NULL);
    if (files)
        *files = 0;
    if (bytes)
        *bytes = 0;
    if (code)
        return code;
    uint64_t limit = flags & AK_PRUNE_ALL_ARCHIVES ? 0 : downloads_limit();
    if (flags & (AK_PRUNE_ALL_ARCHIVES | AK_PRUNE_ONLY_ARCHIVES)) {
        apkg_snapshot_free(s);
        return old_archives(c, &limit, files, bytes);
    }
    /* A pending transaction still needs what it was approved with. */
    if (s->view.state != APKG_ROOT_READY)
        code = s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED
                                                  : APKG_POLICY;
    if (!code)
        code = ak_store_claim(c);
    keeping k = {&keep, c->memory_max};
    if (!code)
        code = keep_text(&k, s->raw);
    /* The history first: a cut between the two leaves objects without a
     * use, never a way back without its files. */
    if (!code)
        code = ak_history_prune(c, s, (flags & AK_PRUNE_HISTORY) != 0, keep_text, &k);
    if (!code && keep.count)
        qsort(keep.names, keep.count, 65, digest_compare);
    if (!code)
        code = prune_directory(c, "objects", &keep, files, bytes);
    if (!code && (flags & AK_PRUNE_OLD_ARCHIVES))
        code = old_archives(c, &limit, files, bytes);
    else if (!code)
        code = prune_directory(c, "archives", &keep, files, bytes);
    free(keep.names);
    apkg_snapshot_free(s);
    return code;
}
/* How many downloads are kept, their size, and the limit. */
apkg_status ak_downloads(apkg_ctx *c, uint64_t *files, uint64_t *bytes, uint64_t *limit) {
    *files = *bytes = 0;
    *limit = downloads_limit();
    return old_archives(c, NULL, files, bytes);
}
/* ---- room for an installation --------------------------------------------
 * What the packages still have to write on the root's volume: the archives
 * that are not kept yet, the objects that are not stored yet, and the files
 * themselves, each rounded up to the volume's unit. With `exact` 0 every
 * object counts, which costs no look at the store. */
static apkg_status room_needed(apkg_ctx *c, apkg_package *const *packages, const uint64_t *archives,
                               size_t count, uint64_t unit, int exact, uint64_t *need) {
    char dir[AK_PATH], path[AK_PATH], sha[65];
    if (ak_store_path(c, "objects", dir))
        return APKG_LIMIT;
    *need = 262144u;
    for (size_t p = 0; p < count; p++) {
        const ak_json *j = &packages[p]->json;
        int files = ak_member(j, ak_member(j, 0, "body"), "files");
        *need += archives[p] + unit;
        if (files < 0)
            return APKG_INVALID;
        for (size_t i = (size_t)files + 1; i < j->tokens[files].next; i = j->tokens[i].next) {
            int blob = ak_member(j, (int)i, "blob"), size = ak_member(j, (int)i, "size");
            uint64_t bytes = 0;
            if (size >= 0 && ak_u64(j, size, &bytes))
                return APKG_INVALID;
            bytes = (bytes + unit - 1) / unit * unit + unit;
            *need += bytes;
            if (blob < 0)
                continue;
            if (exact && (ak_string(j, blob, sha, sizeof sha) || ak_path(path, dir, sha)))
                return APKG_INVALID;
            if (!exact || ak_exists(path) != 1)
                *need += bytes;
        }
    }
    return APKG_OK;
}
/* Called before the packages of a change are downloaded, under the mutation
 * lock. A volume without room for them gives up downloads kept for another
 * time, those used longest ago first, and only when that is enough: nothing
 * installed and no way back needs them (see above). The archives of these
 * packages, named in `keep`, stay. Whatever cannot be found out here is left
 * for the installation itself to meet. */
void ak_store_room(apkg_ctx *c, apkg_package *const *packages, const uint64_t *archives,
                   const char (*keep)[65], size_t count) {
    char dir[AK_PATH], path[AK_PATH];
    unsigned long long left = 0, unit = 0;
    uint64_t need = 0, held = 0;
    dated *all = NULL;
    size_t rows = 0;
    if (ak_store_path(c, "archives", dir) || ak_exists(dir) != 1 ||
        pkg_fs_free_bytes(dir, &left, &unit) || !unit ||
        room_needed(c, packages, archives, count, unit, 0, &need) || need <= left ||
        room_needed(c, packages, archives, count, unit, 1, &need) || need <= left ||
        dated_list(dir, &all, &rows))
        return;
    size_t n = 0;
    for (size_t i = 0; i < rows; i++) {
        int wanted = !all[i].size;
        for (size_t k = 0; k < count && !wanted; k++)
            wanted = !strncmp(all[i].name, keep[k], 64);
        if (!wanted) {
            held += all[i].size;
            all[n++] = all[i];
        }
    }
    if (n > 1)
        qsort(all, n, sizeof *all, newest_first);
    if (left + held >= need)
        while (n-- && need > left)
            if (!ak_path(path, dir, all[n].name) && !unlink(path))
                left += all[n].size;
    free(all);
}
