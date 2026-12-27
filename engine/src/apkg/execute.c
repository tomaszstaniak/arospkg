/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include "internal.h"
#include "pkg_fs.h"
#include "pkg_fs_aside.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef __AROS__
#include <signal.h>
#include <sys/file.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#else
#include <proto/dos.h>
#endif
#ifdef APKG_TESTING
static int test_point, test_action, test_skip;
void apkg_test_fault(int point, int action) {
    test_point = point;
    test_action = action;
    test_skip = 0;
}
/* Let `skip` passes through the point go by first: a step that repeats per
 * file is then interrupted in the middle of its list. */
void apkg_test_fault_after(int point, int action, int skip) {
    test_point = point;
    test_action = action;
    test_skip = skip;
}
int ak_fault(int point) {
    if (point != test_point)
        return 0;
    if (test_skip > 0) {
        test_skip--;
        return 0;
    }
    if (test_action == 2)
        _exit(99);
#ifndef __AROS__
    if (test_action == 3)
        raise(SIGSTOP); /* deterministic host race fixtures */
#endif
    errno = EIO;
    return test_action == 1;
}
#else
int ak_fault(int point) {
    (void)point;
    return 0;
}
#endif
int ak_publish(const char *from, const char *to) {
#ifdef __APPLE__
    return renamex_np(from, to, RENAME_EXCL);
#elif defined(__linux__) && defined(SYS_renameat2)
    return (int)syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 1u);
#elif defined(__AROS__)
    if (Rename((CONST_STRPTR)from, (CONST_STRPTR)to))
        return 0;
    errno = EIO;
    return -1;
#else
    (void)from;
    (void)to;
    errno = ENOTSUP;
    return -1;
#endif
}
typedef struct {
    int fd;
    void *aros;
    char parent[AK_PATH];
} mutation_lock;
static int lock_take(apkg_ctx *c, mutation_lock *l) {
    memset(l, 0, sizeof *l);
    l->fd = -1;
    if (ak_parent(c->root, l->parent))
        return -1;
#ifdef __AROS__
    {
        int busy = 0;
        l->aros = pkg_fs_lock_root(l->parent, &busy);
        return l->aros ? 0 : busy ? 1 : -1;
    }
#else
    l->fd = open(l->parent, O_RDONLY);
    if (l->fd < 0)
        return -1;
    if (flock(l->fd, LOCK_EX | LOCK_NB)) {
        int busy = errno == EWOULDBLOCK;
        close(l->fd);
        l->fd = -1;
        return busy ? 1 : -1;
    }
    return 0;
#endif
}
static void lock_drop(mutation_lock *l) {
#ifdef __AROS__
    pkg_fs_unlock_root(l->aros);
#else
    if (l->fd >= 0) {
        flock(l->fd, LOCK_UN);
        close(l->fd);
    }
#endif
}
/* Another operation holds the root: say which root, not only that. */
static apkg_status lock_refusal(apkg_ctx *c, int l, apkg_error **e) {
    if (l != 1)
        return APKG_IO;
    return ak_fail(e, APKG_BUSY,
                   "another apkg operation is using this drawer; wait until it finishes, then try again",
                   c->root);
}
/* The journal and state of the root: the journal where layout.c keeps the
 * root's data (docs/fusion/layout.md). Makes nothing; a root without a data
 * drawer yet gets the earlier sibling name, which does not exist. */
static int paths(apkg_ctx *c, char *txn, char *state) {
    char meta[AK_PATH];
    ak_layout L;
    apkg_status code;
    /* The drawer read before the decision (context.c, journal_home): after
     * it nothing is read or allocated to find the journal. */
    if (c->data_known == 2 && ak_exists(c->data_cache) == 1) {
        if (ak_path(txn, c->data_cache, "transaction"))
            return -1;
        return ak_path(meta, c->root, ".apkg") || ak_path(state, meta, "state");
    }
    if (c->data_known == 1) {
        if (snprintf(txn, AK_PATH, "%s.apkg-transaction", c->root) >= AK_PATH)
            return -1;
        return ak_path(meta, c->root, ".apkg") || ak_path(state, meta, "state");
    }
    code = ak_layout_resolve(c->root, &L);
    /* Memory or a home that cannot be read is an error: a guessed path
     * could miss a pending journal. */
    if (code == APKG_NOMEM || code == APKG_IO) {
        errno = code == APKG_NOMEM ? ENOMEM : EIO;
        return -1;
    }
    if (code || ak_layout_path(&L, "transaction", txn)) {
        int n = snprintf(txn, AK_PATH, "%s.apkg-transaction", c->root);
        if (n < 0 || n >= AK_PATH)
            return -1;
    }
    return ak_path(meta, c->root, ".apkg") || ak_path(state, meta, "state");
}
/* The data drawer of the identity a plan's new state carries, made before
 * its journal: an initialization's or a renewal's new root_id, otherwise
 * the root's own. A copy of another root on this volume is refused until it
 * has an identity of its own. */
static apkg_status journal_home(apkg_ctx *c, const char *record, apkg_error **e) {
    ak_layout L;
    char id[33];
    const char *at = record ? strstr(record, "\"root_id\":\"") : NULL;
    apkg_status code = ak_layout_resolve(c->root, &L);
    if (code)
        return ak_fail(e, code, "the data drawer of this root cannot be found", c->root);
    if (L.version == 1)
        return APKG_OK;
    if (!at || strlen(at + 11) < 32)
        return APKG_INVALID;
    memcpy(id, at + 11, 32);
    id[32] = 0;
    /* A copy may only be renewed: every other change waits for its own
     * identity. */
    if (L.copy && !strcmp(id, L.id))
        code = APKG_CONFLICT;
    else
        code = ak_layout_ensure(&L, id);
    if (code == APKG_CONFLICT)
        return ak_fail(e, code,
                       "this drawer is a copy of another root on this volume and shares its "
                       "identity; give it its own with apkg root-renew",
                       c->root);
    if (code)
        return ak_fail(e, code, "the data drawer of this root cannot be created", L.home);
    c->data_known = 2;
    strcpy(c->data_cache, *L.adopt ? L.adopt : L.data);
    return APKG_OK;
}
/* A finished journal into the root's retained history, under its archive
 * id, beside the journal it was: DATA/transaction to DATA/history/<id>
 * (layout 2), ROOT.apkg-transaction to ROOT.apkg-history.<id> (earlier
 * layout). Made from the journal's own path, without reading anything or
 * allocating: this runs after the decision. */
static int journal_archive(apkg_ctx *c, const char *txn, const char *id,
                           char archived[AK_PATH]) {
    size_t n = strlen(txn), t = strlen("transaction");
    char dir[AK_PATH];
    if (n > t && !strcmp(txn + n - t, "transaction") && (txn[n - t - 1] == '/' || txn[n - t - 1] == ':')) {
        if (n - t >= AK_PATH ||
            snprintf(dir, sizeof dir, "%.*shistory", (int)(n - t), txn) >= (int)sizeof dir ||
            snprintf(archived, AK_PATH, "%s/%s", dir, id) >= AK_PATH)
            return -1;
        if (mkdir(dir, 0755) && errno != EEXIST)
            return -1;
        if (ak_publish(txn, archived) || ak_sync_dir(dir))
            return -1;
        snprintf(dir, sizeof dir, "%.*s", (int)(n - t - 1), txn);
        return ak_sync_dir(dir);
    }
    {
        char parent[AK_PATH];
        if (snprintf(archived, AK_PATH, "%s.apkg-history.%s", c->root, id) >= AK_PATH ||
            ak_publish(txn, archived) || ak_parent(c->root, parent) || ak_sync_dir(parent))
            return -1;
    }
    return 0;
}
/* ROOT/.apkg is a layout-2 home without a state: an initialization of the
 * home's own root publishes the state file into it. */
static int meta_is_home(const char *root) {
    char meta[AK_PATH], path[AK_PATH];
    if (ak_path(meta, root, ".apkg") || ak_path(path, meta, "layout") ||
        ak_exists(path) != 1 || ak_path(path, meta, "state"))
        return 0;
    return ak_exists(path) == 0;
}
static int write_in(const char *base, const char *name, const void *p,
                    size_t n) {
    char path[AK_PATH];
    return ak_path(path, base, name) || ak_write(path, p, n, 1);
}
/* Drafts are private preparation, never a pending managed transaction. Only a
 * fully flushed ready journal is published at the coordinator's active path. */
static void transaction_record(apkg_result *r, const char *path) {
    strcpy(r->record, path);
    r->view.record.data = (unsigned char *)r->record;
    r->view.record.size = strlen(path);
}
static int preparation_start(apkg_ctx *c, apkg_result *r, char txn[AK_PATH],
                             char active[AK_PATH], ak_identity *binding) {
    char draft[AK_PATH], id[33];
    strcpy(active, txn);
    int exists = ak_exists(active);
    if (exists < 0)
        return -1;
    if (exists) {
        errno = EEXIST;
        return -1;
    }
    ak_tohex(r->view.operation_id.bytes, 16, id);
    {
        /* Beside the active journal, so that publishing it is a rename in
         * one drawer. */
        char leaf[48];
        ak_layout L;
        snprintf(leaf, sizeof leaf, "prepare.%s", id);
        apkg_status lc = ak_layout_resolve(c->root, &L);
        if (lc || ak_layout_path(&L, leaf, draft)) {
            errno = lc == APKG_NOMEM ? ENOMEM : lc == APKG_IO ? EIO : ENAMETOOLONG;
            return -1;
        }
    }
    if (mkdir(draft, 0700))
        return -1;
    transaction_record(r, draft);
    if (ak_lstat(draft, binding) || !S_ISDIR(binding->metadata.st_mode) ||
        !ak_identity_known(binding))
        return -1;
    strcpy(txn, draft);
    return 0;
}
static int preparation_publish(char txn[AK_PATH], const char *active,
                               ak_identity *binding, apkg_result *r) {
    if (!ak_physical(txn, binding)) {
        errno = ESTALE;
        return -1;
    }
    if (ak_publish(txn, active))
        return -1;
    strcpy(txn, active);
    transaction_record(r, active);
    /* Named by its path, the drawer has a new name now. */
    if (binding->by_path && (ak_lstat(txn, binding) || !ak_identity_known(binding)))
        return -1;
    return 0;
}
static int preparation_discard(const char *txn, const ak_identity *binding,
                               const char *parent) {
    if (!ak_physical(txn, binding)) {
        errno = ESTALE;
        return -1;
    }
    return ak_remove_tree(txn) || ak_sync_dir(parent);
}
static int read_in_limit(const char *base, const char *name, unsigned char **p,
                         size_t *n, size_t max) {
    char path[AK_PATH];
    return ak_path(path, base, name) || ak_read(path, p, n, max);
}
static int marker(const char *base, const char *name) {
    return write_in(base, name, "", 0) || ak_sync_dir(base);
}
static int has(const char *base, const char *name) {
    char path[AK_PATH];
    if (ak_path(path, base, name))
        return -1;
    return ak_exists(path);
}
static int mkdir_parents(const char *base, const char *rel) {
    char path[AK_PATH];
    size_t i;
    if (ak_path(path, base, rel))
        return -1;
    for (i = strlen(base) + 1; path[i]; i++)
        if (path[i] == '/') {
            struct stat s;
            path[i] = 0;
            if (pkg_fs_lstat(path, &s)) {
                if (errno != ENOENT || mkdir(path, 0700))
                    return -1;
            } else if (!S_ISDIR(s.st_mode))
                return -1;
            path[i] = '/';
        }
    return 0;
}
static int stage_attributes(const char *path, const ak_json *j, int entry,
                            uint64_t mode) {
    int at = ak_member(j, entry, "amiga");
    if (at < 0)
        return 0;
    char *raw = ak_slice(j, at);
    if (!raw) {
        errno = ENOMEM;
        return -1;
    }
    apkg_status code = ak_attributes_write(path, raw, mode);
    free(raw);
    if (code) {
        errno = code == APKG_NOMEM         ? ENOMEM
                : code == APKG_UNSUPPORTED ? ENOTSUP
                                           : EIO;
        return -1;
    }
    return 0;
}
static int blob_errno(apkg_status code) {
    errno = code == APKG_NOMEM       ? ENOMEM
            : code == APKG_NOT_FOUND ? ENOENT
            : code == APKG_INTEGRITY ? EILSEQ
            : code == APKG_TARGET    ? ENOEXEC
                                     : EIO;
    return -1;
}
/* Take the objects the store lacks from the live files, with one flush for
 * all of them; the copies below then read every object from the store. */
static int retain_package(apkg_ctx *c, const ak_json *j, int arr,
                          const char *live) {
    ak_blob_batch batch;
    apkg_status code = APKG_OK;
    ak_blob_batch_begin(c, &batch);
    for (size_t i = (size_t)arr + 1; !code && i < j->tokens[arr].next;
         i = j->tokens[i].next) {
        char rel[AK_PATH], source[AK_PATH], sha[65];
        uint64_t n;
        int blob = ak_member(j, (int)i, "blob");
        if (blob < 0)
            continue;
        if (ak_string(j, blob, sha, sizeof sha) ||
            ak_path_string(j, ak_member(j, (int)i, "path"), rel, sizeof rel) ||
            ak_u64(j, ak_member(j, (int)i, "size"), &n) ||
            ak_path(source, live, rel))
            code = APKG_INVALID;
        else if ((code = ak_blob_present(c, sha, n)) == APKG_NOT_FOUND)
            code = ak_blob_retain(c, sha, n, source);
    }
    code = ak_blob_batch_end(c, code);
    return code ? blob_errno(code) : 0;
}
static int stage_files(apkg_ctx *c, const char *tree, const ak_json *j,
                       const char *fallback) {
    char made[AK_PATH] = ""; /* the drawer the last file went into */
    int body = ak_member(j, 0, "body");
    int arr = ak_member(j, body < 0 ? 0 : body, "files");
    size_t i;
    if (fallback && retain_package(c, j, arr, fallback))
        return -1;
    for (i = (size_t)arr + 1; i < j->tokens[arr].next; i = j->tokens[i].next) {
        char rel[AK_PATH], path[AK_PATH];
        uint64_t n, mode;
        int data;
        unsigned char *bytes;
        char *hex;
        if (ak_path_string(j, ak_member(j, (int)i, "path"), rel, sizeof rel) ||
            ak_path(path, tree, rel))
            return -1;
        size_t parent = strrchr(rel, '/') ? (size_t)(strrchr(rel, '/') - rel) : 0;
        if (parent && (strncmp(made, rel, parent) || made[parent])) {
            if (mkdir_parents(tree, rel))
                return -1;
            memcpy(made, rel, parent);
            made[parent] = 0;
        }
        if (ak_equal(j, ak_member(j, (int)i, "type"), "directory")) {
            if (mkdir(path, 0700) && errno != EEXIST)
                return -1;
            continue;
        }
        if (ak_u64(j, ak_member(j, (int)i, "size"), &n) ||
            ak_u64(j, ak_member(j, (int)i, "mode"), &mode))
            return -1;
        if (c->binding.by_path)
            mode |= AK_PLAIN_MODE; /* FAT would make it read-only */
        int blob = ak_member(j, (int)i, "blob");
        if (blob >= 0) {
            char sha[65], source[AK_PATH];
            const char *origin = NULL;
            if (ak_string(j, blob, sha, sizeof sha))
                return -1;
            if (fallback) {
                if (ak_path(source, fallback, rel))
                    return -1;
                origin = source;
            }
            apkg_status code = ak_blob_copy(c, sha, n, origin, path);
            if (code)
                return blob_errno(code);
            if (chmod(path, (mode_t)mode) ||
                stage_attributes(path, j, (int)i, mode))
                return -1;
            if (ak_sync_file(path))
                return -1;
            continue;
        }
        data = ak_member(j, (int)i, "data");
        hex = ak_copy(j->text + j->tokens[data].start + 1, (size_t)n * 2);
        bytes = malloc((size_t)n + 1);
        if (!hex || !bytes) {
            free(hex);
            free(bytes);
            return -1;
        }
        if (ak_hex(hex, bytes, (size_t)n) ||
            ak_write(path, bytes, (size_t)n, 1) || chmod(path, (mode_t)mode) ||
            stage_attributes(path, j, (int)i, mode)) {
            free(hex);
            free(bytes);
            return -1;
        }
        free(hex);
        free(bytes);
        /* chmod metadata and file bytes must be flushed before publication. */
        if (ak_sync_file(path))
            return -1;
    }
    return ak_sync_dir(tree);
}
static int stage_package(apkg_ctx *c, const char *tree, const ak_json *j,
                         const char *fallback) {
    ak_objects_hold(c);
    int bad = stage_files(c, tree, j, fallback);
    int why = errno;
    ak_objects_release(c);
    errno = why;
    return bad;
}
/* The descriptor's paths, sorted once: each entry of the walked tree is
 * looked up, not searched for, so the check stays linear in the files. */
typedef struct {
    char *path;
    int directory;
} known_row;
typedef struct {
    known_row *rows;
    size_t count;
} known_index;
static int known_compare(const void *a, const void *b) {
    return strcmp(((const known_row *)a)->path, ((const known_row *)b)->path);
}
static void known_free(known_index *k) {
    for (size_t i = 0; i < k->count; i++)
        free(k->rows[i].path);
    free(k->rows);
    k->rows = NULL;
    k->count = 0;
}
static int known_build(const ak_json *j, known_index *k) {
    int arr = ak_member(j, ak_member(j, 0, "body"), "files");
    size_t n = 0, i;
    k->rows = NULL;
    k->count = 0;
    if (arr < 0)
        return -1;
    for (i = (size_t)arr + 1; i < j->tokens[arr].next; i = j->tokens[i].next)
        n++;
    k->rows = calloc(n ? n : 1, sizeof *k->rows);
    if (!k->rows) {
        errno = ENOMEM;
        return -1;
    }
    for (i = (size_t)arr + 1; i < j->tokens[arr].next; i = j->tokens[i].next) {
        char path[AK_PATH];
        if (ak_path_string(j, ak_member(j, (int)i, "path"), path, sizeof path)) {
            known_free(k);
            return -1;
        }
        k->rows[k->count].path = ak_copy(path, strlen(path));
        if (!k->rows[k->count].path) {
            known_free(k);
            errno = ENOMEM;
            return -1;
        }
        k->rows[k->count++].directory =
            ak_equal(j, ak_member(j, (int)i, "type"), "directory");
    }
    if (k->count > 1)
        qsort(k->rows, k->count, sizeof *k->rows, known_compare);
    return 0;
}
/* First row not ordered before `key`. */
static size_t known_lower(const known_index *k, const char *key) {
    size_t lo = 0, hi = k->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (strcmp(k->rows[mid].path, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
static int known_path(const known_index *k, const char *rel, int directory) {
    size_t n = strlen(rel), at = known_lower(k, rel);
    if (at < k->count && !strcmp(k->rows[at].path, rel))
        return directory ? k->rows[at].directory : !k->rows[at].directory;
    if (!directory)
        return 0;
    /* A drawer no entry names is known when a listed path lies below it:
     * those paths sort right after rel + "/". */
    char prefix[AK_PATH];
    if (n + 1 >= sizeof prefix)
        return 0;
    memcpy(prefix, rel, n);
    prefix[n] = '/';
    prefix[n + 1] = 0;
    at = known_lower(k, prefix);
    return at < k->count && !strncmp(k->rows[at].path, prefix, n + 1);
}
static int walk_known(const char *base, const char *prefix,
                      const known_index *k) {
    char path[AK_PATH];
    DIR *d;
    struct dirent *e;
    int result = 0;
    if (*prefix) {
        if (ak_path(path, base, prefix))
            return -1;
    } else
        strcpy(path, base);
    d = opendir(path);
    if (!d)
        return -1;
    errno = 0;
    while ((e = readdir(d))) {
        char rel[AK_PATH], full[AK_PATH];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (*prefix) {
            if (ak_path(rel, prefix, e->d_name)) {
                result = -1;
                break;
            }
        } else {
            if (strlen(e->d_name) >= sizeof rel) {
                result = -1;
                break;
            }
            strcpy(rel, e->d_name);
        }
        if (ak_path(full, base, rel) || pkg_fs_lstat(full, &st) ||
            S_ISLNK(st.st_mode) || !known_path(k, rel, S_ISDIR(st.st_mode)) ||
            (S_ISDIR(st.st_mode) && walk_known(base, rel, k))) {
            result = -1;
            break;
        }
        errno = 0;
    }
    if (errno)
        result = -1;
    closedir(d);
    return result;
}
static int verify_tree(const char *tree, const ak_json *j) {
    int arr = ak_member(j, ak_member(j, 0, "body"), "files");
    size_t i;
    struct stat root;
    known_index k;
    int plain = ak_plain_volume(tree);
    if (pkg_fs_lstat(tree, &root) || !S_ISDIR(root.st_mode) || known_build(j, &k))
        return -1;
    int walked = walk_known(tree, "", &k);
    known_free(&k);
    if (walked)
        return -1;
    for (i = (size_t)arr + 1; i < j->tokens[arr].next; i = j->tokens[i].next) {
        char rel[AK_PATH], path[AK_PATH], hex[65];
        uint64_t n = 0, mode;
        unsigned char head[64];
        size_t hn = 0;
        struct stat st;
        ak_path_string(j, ak_member(j, (int)i, "path"), rel, sizeof rel);
        if (ak_path(path, tree, rel) || pkg_fs_lstat(path, &st))
            return -1;
        if (ak_equal(j, ak_member(j, (int)i, "type"), "directory")) {
            if (!S_ISDIR(st.st_mode))
                return -1;
            continue;
        }
        uint64_t expected_size;
        if (ak_u64(j, ak_member(j, (int)i, "size"), &expected_size) ||
            ak_stream_hash(path, &n, hex, head, &hn) != APKG_OK ||
            n != expected_size)
            return -1;
        if (!ak_equal(j, ak_member(j, (int)i, "sha256"), hex) ||
            ak_u64(j, ak_member(j, (int)i, "mode"), &mode) ||
            (!plain && (st.st_mode & 0777) != (mode_t)mode))
            return -1;
    }
    return 0;
}
/* The tree is recorded before it is moved and checked where it is found. On a
 * volume without object numbers only the volume can be compared ("dev:0"); a
 * package's tree is then known by its contents: every caller that finds one
 * outside the journal's drawer also calls verify_tree. */
static int tree_identity(const char *txn, const char *tree, int save) {
    char text[128];
    ak_identity st;
    unsigned char *bytes = NULL;
    size_t n;
    int len, result;
    if (ak_lstat(tree, &st) || !S_ISDIR(st.metadata.st_mode) || !ak_identity_known(&st))
        return -1;
    len =
        snprintf(text, sizeof text,
                 "%"
                 "llu"
                 ":%"
                 "llu",
                 (unsigned long long)st.st_dev,
                 (unsigned long long)(st.by_path ? 0 : st.st_ino));
    if (save)
        return write_in(txn, "tree-id", text, (size_t)len);
    if (read_in_limit(txn, "tree-id", &bytes, &n, 128))
        return -1;
    result = n == (size_t)len && !memcmp(text, bytes, n) ? 0 : -1;
    free(bytes);
    return result;
}
static int sync_tree(const char *path) {
#ifdef __AROS__
    return ak_sync_dir(path); /* one flush writes back the whole volume */
#else
    DIR *d = opendir(path);
    struct dirent *e;
    int bad = 0;
    if (!d)
        return -1;
    errno = 0;
    while ((e = readdir(d))) {
        char p[AK_PATH];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (ak_path(p, path, e->d_name) || pkg_fs_lstat(p, &st)) {
            bad = 1;
            break;
        }
        if (S_ISDIR(st.st_mode) && sync_tree(p)) {
            bad = 1;
            break;
        }
        errno = 0;
    }
    if (errno)
        bad = 1;
    closedir(d);
    return bad ? -1 : ak_sync_dir(path);
#endif
}
static int state_publish(const char *state, const char *txn, size_t max) {
    unsigned char *bytes = NULL;
    size_t n;
    char next[AK_PATH], meta[AK_PATH];
    int r;
    if (read_in_limit(txn, "new-state", &bytes, &n, max))
        return -1;
    strcpy(meta, state);
    *strrchr(meta, '/') = 0;
    if (ak_path(next, meta, "state-next")) {
        free(bytes);
        return -1;
    }
    if (pkg_fs_path_is_link(next) != 0) {
        free(bytes);
        return -1;
    }
    r = ak_write(next, bytes, n, ak_exists(next) == 0);
    free(bytes);
    if (r)
        return -1;
    /* Atomic where DOS can; otherwise the old state waits under its aside
     * name, which exact_state below accepts, until this republication. */
    if (pkg_fs_replace(next, state))
        return -1;
    return ak_sync_dir(meta);
}
static int exact_file(const char *path, const unsigned char *expected,
                      size_t n) {
    unsigned char *bytes = NULL;
    size_t len;
    int r;
    if (ak_read(path, &bytes, &len, n))
        return -1;
    r = len == n && !memcmp(bytes, expected, n) ? 0 : -1;
    free(bytes);
    return r;
}
/* The state file holds `expected`, or it is missing while an interrupted
 * replacement keeps `expected` under its aside name. */
static int exact_state(const char *state, const unsigned char *expected,
                       size_t n) {
    char aside[AK_PATH + 24];
    if (!exact_file(state, expected, n))
        return 0;
    if (ak_exists(state) != 0 || pkg_fs_aside_name(state, aside, sizeof aside))
        return -1;
    return exact_file(aside, expected, n);
}
/* With the state file in place, an aside is the leftover of a replacement
 * interrupted after its second step: it goes before the journal does. */
static int aside_clear(const char *state) {
    char aside[AK_PATH + 24], meta[AK_PATH];
    int present;
    if (ak_exists(state) != 1 || pkg_fs_aside_name(state, aside, sizeof aside))
        return -1;
    present = ak_exists(aside);
    if (present <= 0)
        return present;
    strcpy(meta, state);
    *strrchr(meta, '/') = 0;
    return pkg_fs_unlink_read(aside) || ak_sync_dir(meta) ? -1 : 0;
}
static void result_set(apkg_result *r, apkg_status code, apkg_outcome outcome) {
    r->view.status = code;
    r->view.outcome = outcome;
}
static int emit(const apkg_observer *, apkg_result *, uint64_t *, apkg_phase,
                int, const char *);
static void emit_packages(const apkg_observer *, apkg_result *, uint64_t *,
                          const char *, uint64_t, uint64_t);
#include "changes.inc"
/* Caller holds the parent lock. No parser accepts an arbitrary write path. */
static apkg_status recover_locked(apkg_ctx *c, apkg_result *result,
                                  const apkg_observer *o, apkg_error **e) {
    char txn[AK_PATH], state[AK_PATH], tree[AK_PATH], live[AK_PATH], name[256],
        root_hex[AK_PATH * 2 + 1], expected_root[AK_PATH * 2 + 1], before[65],
        sha[65], actual[65];
    unsigned char *raw = NULL, *newstate = NULL, *oldstate = NULL,
                  *recorded_sha = NULL;
    size_t n = 0, nn = 0, on = 0, sn = 0;
    ak_json plan = {0}, newjson = {0}, descriptor = {0};
    int body, init, decision, root_was_absent = 0;
    apkg_digest hash;
    apkg_status r = APKG_RECOVERY_REQUIRED;
    if (paths(c, txn, state))
        return errno == ENOMEM ? APKG_NOMEM : errno == EIO ? APKG_IO : APKG_LIMIT;
    strcpy(result->record, txn);
    result->view.record.data = (unsigned char *)result->record;
    result->view.record.size = strlen(txn);
    if (ak_exists(txn) == 0) {
        apkg_snapshot *inspection = NULL;
        apkg_status inspected = apkg_snapshot_read(c, &inspection, NULL);
        if (inspected != APKG_OK) {
            result_set(result, inspected, APKG_UNCHANGED);
            return inspected;
        }
        if (inspection->view.state == APKG_ROOT_PENDING ||
            inspection->view.state == APKG_ROOT_LEGACY ||
            inspection->view.state == APKG_ROOT_INVALID) {
            apkg_snapshot_free(inspection);
            result_set(result, APKG_UNSUPPORTED, APKG_NEEDS_RECOVERY);
            return APKG_UNSUPPORTED;
        }
        apkg_snapshot_free(inspection);
        result_set(result, APKG_OK, APKG_UNCHANGED);
        return APKG_OK;
    }
    {
        char meta[AK_PATH];
        if (ak_path(meta, c->root, ".apkg") || pkg_fs_path_is_link(meta) != 0 ||
            pkg_fs_path_is_link(state) != 0)
            goto done; /* a reader would refuse it too: context.c */
    }
    if (pkg_fs_path_is_link(txn) != 0 || has(txn, "ready") != 1 ||
        read_in_limit(txn, "plan", &raw, &n,
                      ak_object_limit(c)) ||
        read_in_limit(txn, "plan-sha", &recorded_sha, &sn, 64) || sn != 64 ||
        ak_json_parse(raw, n, &plan) || !ak_object(&plan, "plan"))
        goto done;
    ak_hash(raw, n, &hash);
    ak_tohex(hash.bytes, 32, sha);
    if (memcmp(sha, recorded_sha, 64))
        goto done;
    body = ak_member(&plan, 0, "body");
    if (ak_equal(&plan, ak_member(&plan, body, "action"), "changes")) {
        r = recover_changes_locked(c, result, txn, &plan, 0, o, e);
        goto done;
    }
    {
        static const char *const f[] = {"action",    "anchor_dev", "anchor_ino",
                                        "before",    "generation", "new_state",
                                        "root_path", "target_path"};
        uint64_t dev, ino;
        ak_identity st;
        char parent[AK_PATH];
        if (!ak_fields_optional(&plan, body, f, 8,
                                (const char *const[]){"origins",
                                                      "requirements"},
                                2) ||
            !ak_origins_valid(&plan, ak_member(&plan, body, "origins")) ||
            !ak_requirements_valid(&plan,
                                   ak_member(&plan, body, "requirements")) ||
            ak_u64(&plan, ak_member(&plan, body, "anchor_dev"), &dev) ||
            ak_u64(&plan, ak_member(&plan, body, "anchor_ino"), &ino))
            goto done;
        if (ak_stat(c->root, &st) || (uint64_t)st.st_dev != dev ||
            (uint64_t)st.st_ino != ino) {
            if (ak_parent(c->root, parent) || ak_stat(parent, &st) ||
                (uint64_t)st.st_dev != dev || (uint64_t)st.st_ino != ino)
                goto done;
            root_was_absent = 1; /* the plan was anchored at the parent */
        }
    }
    {
        unsigned char *id = NULL;
        size_t id_size;
        if (read_in_limit(txn, "archive-id", &id, &id_size, 32) ||
            id_size != 32 ||
            ak_hex((char *)id, result->view.operation_id.bytes, 16)) {
            free(id);
            goto done;
        }
        free(id);
    }
    {
        char recorded[AK_PATH];
        if (ak_recorded_path(c->root, recorded))
            goto done;
        ak_tohex((unsigned char *)recorded, strlen(recorded), expected_root);
    }
    if (ak_string(&plan, ak_member(&plan, body, "root_path"), root_hex,
                  sizeof root_hex) ||
        strcmp(root_hex, expected_root) ||
        ak_string(&plan, ak_member(&plan, body, "target_path"), name,
                  sizeof name) ||
        ak_string(&plan, ak_member(&plan, body, "before"), before,
                  sizeof before))
        goto done;
    init = ak_equal(&plan, ak_member(&plan, body, "action"), "initialize");
    if (!init && !ak_equal(&plan, ak_member(&plan, body, "action"), "install"))
        goto done;
    if ((init && *name) || (!init && !ak_valid_name(name)) ||
        read_in_limit(txn, "new-state", &newstate, &nn,
                      ak_object_limit(c)) ||
        ak_json_parse(newstate, nn, &newjson) || !ak_object(&newjson, "root"))
        goto done;
    {
        int ns = ak_member(&plan, body, "new_state");
        if (ns < 0 || plan.tokens[ns].end - plan.tokens[ns].start != nn ||
            memcmp(plan.text + plan.tokens[ns].start, newstate, nn))
            goto done;
    }
    decision = has(txn, "decision");
    if (decision < 0)
        goto done;
    if (ak_path(tree, txn, "tree"))
        goto done;
    if (ak_fault(6))
        goto done;
    if (!ak_physical(c->anchor, &c->binding))
        goto done;
    if (init) {
        char meta[AK_PATH];
        if (ak_path(meta, c->root, ".apkg"))
            goto done;
        if (!decision) {
            if (ak_exists(meta) != 0 && !meta_is_home(c->root))
                goto done; /* nothing managed was published before init decision
                            */
        } else if (exact_state(state, newstate, nn) ==
                   0) { /* already committed */
        } else if (root_was_absent) {
            /* Whatever stands at the root now was created by someone else
             * after the decision; publishing over or into it would take it
             * over. The journal stays for diagnosis. */
            if (ak_exists(c->root) != 0 || tree_identity(txn, tree, 0) ||
                ak_publish(tree, c->root))
                goto done;
        } else if (meta_is_home(c->root)) {
            char staged_meta[AK_PATH], from[AK_PATH], to[AK_PATH];
            if (ak_path(staged_meta, tree, ".apkg") || ak_path(from, staged_meta, "state") ||
                ak_path(to, meta, "state") || tree_identity(txn, tree, 0) ||
                ak_publish(from, to) || ak_sync_dir(meta))
                goto done;
        } else {
            char staged_meta[AK_PATH];
            if (ak_exists(meta) != 0 || ak_path(staged_meta, tree, ".apkg") ||
                tree_identity(txn, tree, 0) || ak_publish(staged_meta, meta))
                goto done;
        }
    } else {
        int installed, files;
        size_t i, last = 0;
        if (read_in_limit(txn, "old-state", &oldstate, &on,
                          ak_object_limit(c)))
            goto done;
        ak_hash(oldstate, on, &hash);
        ak_tohex(hash.bytes, 32, actual);
        if (strcmp(actual, before))
            goto done;
        installed =
            ak_member(&newjson, ak_member(&newjson, 0, "body"), "installed");
        if (installed < 0 || newjson.tokens[installed].type != '[')
            goto done;
        for (i = (size_t)installed + 1; i < newjson.tokens[installed].next;
             i = newjson.tokens[i].next)
            last = i;
        if (!last)
            goto done;
        files = ak_member(&newjson, (int)last, "descriptor");
        if (files < 0 ||
            ak_json_parse(newjson.text + newjson.tokens[files].start,
                          newjson.tokens[files].end -
                              newjson.tokens[files].start,
                          &descriptor) ||
            !ak_descriptor(&descriptor))
            goto done;
        if (!ak_equal(&descriptor,
                      ak_member(&descriptor, ak_member(&descriptor, 0, "body"),
                                "name"),
                      name) ||
            ak_path(live, c->root, name))
            goto done;
        if (!decision) {
            if (exact_state(state, oldstate, on))
                goto done;
            int present = ak_exists(live);
            if (present < 0)
                goto done;
            if (present == 1) {
                char held[AK_PATH];
                if (ak_path(held, txn, "restored-payload") ||
                    tree_identity(txn, live, 0) ||
                    verify_tree(live, &descriptor) || ak_publish(live, held) ||
                    verify_tree(held, &descriptor) || ak_sync_dir(c->root) ||
                    ak_sync_dir(txn))
                    goto done;
            }
        } else {
            if (tree_identity(txn, live, 0) || verify_tree(live, &descriptor))
                goto done;
            if (exact_state(state, newstate, nn)) {
                if (exact_state(state, oldstate, on) ||
                    state_publish(state, txn,
                                  ak_object_limit(c)))
                    goto done;
            }
            if (aside_clear(state))
                goto done;
        }
    }
    {
        int present = ak_exists(c->root);
        if (present < 0 || (present == 1 && ak_sync_dir(c->root)))
            goto done;
    }
    if (ak_fault(7))
        goto done;
    if (init && decision && ak_resolve(c->root, c->anchor, &c->binding))
        goto done;
    {
        char archived[AK_PATH], parent[AK_PATH];
        unsigned char *id = NULL;
        size_t size;
        unsigned char decoded[16];
        if (read_in_limit(txn, "archive-id", &id, &size, 32) || size != 32 ||
            ak_hex((char *)id, decoded, 16)) {
            free(id);
            goto done;
        }
        if (journal_archive(c, txn, (const char *)id, archived)) {
            free(id);
            goto done;
        }
        free(id);
        (void)parent;
        strcpy(result->record, archived);
        result->view.record.size = strlen(archived);
    }
    result_set(result, APKG_OK, decision ? APKG_COMMITTED : APKG_RESTORED);
    r = APKG_OK;
done:
    free(raw);
    free(newstate);
    free(oldstate);
    free(recorded_sha);
    ak_json_free(&plan);
    ak_json_free(&newjson);
    ak_json_free(&descriptor);
    if (r != APKG_OK)
        result_set(result, r, APKG_NEEDS_RECOVERY);
    return r;
}
const apkg_result_view *apkg_result_get(const apkg_result *r) {
    return &r->view;
}
void apkg_result_free(apkg_result *r) { free(r); }
apkg_status apkg_recover(apkg_ctx *c, const apkg_observer *o, apkg_result **out,
                         apkg_error **e) {
    mutation_lock lock;
    apkg_result *r;
    apkg_status code;
    int l;
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!c)
        return APKG_INVALID;
    if (c->mode != APKG_WRITE)
        return APKG_POLICY;
    if (!c->binding.st_ino)
        return APKG_UNSUPPORTED;
    if (!ak_physical(c->anchor, &c->binding))
        return APKG_STALE;
    r = calloc(1, sizeof *r);
    if (!r)
        return APKG_NOMEM;
    *out = r;
    r->view.cancellation_requested = ak_cancelled(o);
    l = lock_take(c, &lock);
    if (l) {
        code = lock_refusal(c, l, e);
        result_set(r, code, APKG_UNCHANGED);
        return code;
    }
    code = recover_locked(c, r, o, e);
    if (code == APKG_OK)
        ak_drawer_icons(c, NULL);
    lock_drop(&lock);
    return code;
}
static apkg_status prune(apkg_ctx *c, int flags, uint64_t *files, uint64_t *bytes,
                         apkg_error **e) {
    mutation_lock lock;
    apkg_status code;
    int l;
    if (e)
        *e = NULL;
    if (files)
        *files = 0;
    if (bytes)
        *bytes = 0;
    if (!c)
        return APKG_INVALID;
    if (c->mode != APKG_WRITE)
        return APKG_POLICY;
    if (!ak_physical(c->anchor, &c->binding))
        return APKG_STALE;
    l = lock_take(c, &lock);
    if (l)
        return lock_refusal(c, l, e);
    code = ak_store_prune(c, flags, files, bytes);
    if (!code) {
        uint64_t drafts = 0;
        if (ak_layout_drafts_prune(c->root, &drafts))
            code = APKG_IO;
    }
    lock_drop(&lock);
    if (code)
        ak_fail(e, code,
                code == APKG_RECOVERY_REQUIRED
                    ? "a pending transaction still needs the store; recover "
                      "first"
                    : "the store could not be pruned",
                c->root);
    return code;
}
apkg_status apkg_store_prune(apkg_ctx *c, uint64_t *files, uint64_t *bytes,
                             apkg_error **e) {
    return prune(c, 0, files, bytes, e);
}
apkg_status apkg_store_prune_all(apkg_ctx *c, uint64_t *files, uint64_t *bytes,
                                 apkg_error **e) {
    return prune(c, AK_PRUNE_HISTORY, files, bytes, e);
}
apkg_status ak_downloads_prune(apkg_ctx *c, int all, uint64_t *files, uint64_t *bytes, apkg_error **e) {
    return prune(c, all ? AK_PRUNE_ALL_ARCHIVES : AK_PRUNE_ONLY_ARCHIVES, files, bytes, e);
}
/* ak_store_room under the mutation lock. A root another program changes now,
 * or one with an interrupted change, keeps its downloads. */
void ak_room_for(apkg_ctx *c, apkg_package *const *packages, const uint64_t *archives,
                 const char (*keep)[65], size_t count) {
    mutation_lock lock;
    apkg_snapshot *s = NULL;
    if (c->mode != APKG_WRITE || !ak_physical(c->anchor, &c->binding) || lock_take(c, &lock))
        return;
    if (!ak_snapshot(c, &s, NULL) && s->view.state == APKG_ROOT_READY)
        ak_store_room(c, packages, archives, keep, count);
    apkg_snapshot_free(s);
    lock_drop(&lock);
}
void ak_retention(apkg_ctx *c, const apkg_plan *p) {
    if (p->changes && !p->system)
        (void)prune(c, AK_PRUNE_OLD_ARCHIVES, NULL, NULL, NULL);
}
/* root-export ROOT HOME STATE (export.c) under the root's mutation lock, so
 * that the state, the sources and the objects are of one generation. */
apkg_status apkg_root_export(apkg_ctx *c, const char *home, const char *state_out,
                             uint64_t *objects, uint64_t *bytes, apkg_error **e) {
    mutation_lock lock;
    apkg_status code;
    int l;
    if (e)
        *e = NULL;
    *objects = *bytes = 0;
    if (!c || !home || !state_out)
        return APKG_INVALID;
    if (c->mode != APKG_WRITE)
        return APKG_POLICY;
    if (!ak_physical(c->anchor, &c->binding))
        return APKG_STALE;
    l = lock_take(c, &lock);
    if (l)
        return lock_refusal(c, l, e);
    code = ak_root_export(c, home, state_out, objects, bytes, e);
    lock_drop(&lock);
    return code;
}
static int emit(const apkg_observer *o, apkg_result *r, uint64_t *seq,
                apkg_phase phase, int cancellable, const char *subject) {
    apkg_event ev = {0};
    ev.operation_id = r->view.operation_id;
    ev.sequence = ++*seq;
    ev.phase = phase;
    ev.subject.data = subject;
    ev.subject.size = strlen(subject);
    ev.total.state = APKG_UNKNOWN;
    ev.cancellable = cancellable;
    ev.unit.data = "files";
    ev.unit.size = 5;
    if (o && o->event && o->event(o->user, &ev) == APKG_REQUEST_CANCEL) {
        r->view.cancellation_requested = 1;
        if (o->cancel)
            apkg_cancel_request(o->cancel);
    }
    if (ak_cancelled(o))
        r->view.cancellation_requested = 1;
    return cancellable && r->view.cancellation_requested;
}
/* How far the preparation of a change of several packages has come. */
static void emit_packages(const apkg_observer *o, apkg_result *r, uint64_t *seq,
                          const char *name, uint64_t done, uint64_t total) {
    apkg_event ev = {0};
    if (!o || !o->event)
        return;
    ev.operation_id = r->view.operation_id;
    ev.sequence = ++*seq;
    ev.phase = APKG_PHASE_STAGE;
    ev.subject.data = name;
    ev.subject.size = strlen(name);
    ev.completed = done;
    ev.total.state = APKG_KNOWN;
    ev.total.value = total;
    ev.unit.data = "packages";
    ev.unit.size = 8;
    if (o->event(o->user, &ev) == APKG_REQUEST_CANCEL) {
        r->view.cancellation_requested = 1;
        if (o->cancel)
            apkg_cancel_request(o->cancel);
    }
}
static int preconditions(apkg_ctx *c, const apkg_plan *p,
                         const apkg_snapshot *s, const char *state,
                         int before_payload) {
    char path[AK_PATH];
    errno = 0;
    if (!ak_physical(p->anchor, &p->binding))
        return 0;
    if (ak_legacy_db(c->root) != 0 ||
        ak_path(path, c->root, ".pkg") || ak_exists(path) != 0)
        return 0;
    if (p->absent) {
        if (strcmp(p->anchor, c->root) && ak_exists(c->root) != 0)
            return 0;
        if (ak_path(path, c->root, ".apkg") ||
            (ak_exists(path) != 0 && !meta_is_home(c->root)))
            return 0;
        if (ak_path(path, c->root, "db") || ak_exists(path) != 0)
            return 0;
        if (ak_path(path, c->root, ".pkg") || ak_exists(path) != 0)
            return 0;
    } else {
        if (exact_file(state, (const unsigned char *)s->raw,
                       s->view.source_record.size))
            return 0;
        if (before_payload &&
            (ak_path(path, c->root, p->name) || ak_exists(path) != 0))
            return 0;
    }
    return 1;
}
apkg_status apkg_execute(apkg_ctx *c, const apkg_plan *p, apkg_approval *a,
                         const apkg_observer *o, apkg_result **out,
                         apkg_error **e) {
    apkg_result *r;
    apkg_snapshot *s = NULL;
    mutation_lock lock;
    apkg_status code = APKG_IO;
    char txn[AK_PATH], active[AK_PATH], state[AK_PATH], tree[AK_PATH],
        path[AK_PATH], hex[65];
    ak_identity preparation;
    int l, ready = 0, decision = 0;
    uint64_t seq = 0;
    ak_json descriptor = {0};
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!c || !p || !a)
        return APKG_INVALID;
    r = calloc(1, sizeof *r);
    if (!r)
        return APKG_NOMEM;
    *out = r;
    if (a->used) {
        result_set(r, APKG_STALE, APKG_UNCHANGED);
        return APKG_STALE;
    }
    a->used = 1;
    if (c->mode != APKG_WRITE) {
        result_set(r, APKG_POLICY, APKG_UNCHANGED);
        return APKG_POLICY;
    }
    if (memcmp(c->session, a->session, 16) ||
        memcmp(a->digest.bytes, p->view.plan_digest.bytes, 32) ||
        memcmp(c->session, p->session, 16) ||
        !ak_physical(p->anchor, &p->binding)) {
        result_set(r, APKG_STALE, APKG_UNCHANGED);
        return APKG_STALE;
    }
    if (pkg_fs_random(r->view.operation_id.bytes, 16)) {
        result_set(r, APKG_IO, APKG_UNCHANGED);
        return APKG_IO;
    }
    l = lock_take(c, &lock);
    if (l) {
        code = lock_refusal(c, l, e);
        result_set(r, code, APKG_UNCHANGED);
        return code;
    }
    if (paths(c, txn, state)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
        goto done;
    }
    code = apkg_snapshot_read(c, &s, e);
    if (code)
        goto done;
    if (s->view.state == APKG_ROOT_PENDING) {
        code = APKG_RECOVERY_REQUIRED;
        goto done;
    }
    if ((p->absent && s->view.state != APKG_ROOT_ABSENT) ||
        (!p->absent &&
         (s->view.state != APKG_ROOT_READY ||
          memcmp(s->view.snapshot_digest.bytes, p->before.bytes, 32)))) {
        code = APKG_STALE;
        goto done;
    }
    /* The sources are asked again, never taken from what planning kept: a
     * snapshot replaced since then is refused before any change. */
    ak_snapshots_forget();
    /* The machine still answers every requirement as it did at planning. */
    code = ak_plan_system_check(p);
    if (code)
        goto done;
    if (p->changes) {
        code = execute_changes_locked(c, p, s, o, r, e);
        goto done;
    }
    if (!p->absent) {
        if (ak_path(path, c->root, p->name) || ak_exists(path) != 0) {
            code = APKG_STALE;
            goto done;
        }
    }
    if (emit(o, r, &seq, APKG_PHASE_CHECK, 1, c->root)) {
        code = APKG_CANCELLED;
        goto done;
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto done;
    code = APKG_IO;
    if (!preconditions(c, p, s, state, 1)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto done;
    }
    code = APKG_IO;
    code = journal_home(c, p->root_record, e);
    if (code)
        goto done;
    code = APKG_IO;
    if (paths(c, txn, state)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
        goto done;
    }
    if (preparation_start(c, r, txn, active, &preparation)) {
        code = errno == EEXIST || errno == ESTALE ? APKG_STALE
               : errno == ENAMETOOLONG            ? APKG_LIMIT
               : errno == ENOMEM                  ? APKG_NOMEM
                                                  : APKG_IO;
        goto done;
    }
    if (ak_fault(1201))
        goto prepare_fail;
    {
        char archive_id[33];
        ak_tohex(r->view.operation_id.bytes, 16, archive_id);
        if (write_in(txn, "archive-id", archive_id, 32))
            goto prepare_fail;
    }
    if (ak_fault(1) || write_in(txn, "plan", p->raw, p->view.canonical.size))
        goto prepare_fail;
    ak_tohex(p->view.plan_digest.bytes, 32, hex);
    if (write_in(txn, "plan-sha", hex, 64) ||
        write_in(txn, "new-state", p->root_record, strlen(p->root_record)) ||
        (!p->absent &&
         write_in(txn, "old-state", s->raw, s->view.source_record.size)) ||
        ak_path(tree, txn, "tree") || mkdir(tree, 0700))
        goto prepare_fail;
    if (ak_fault(1202))
        goto prepare_fail;
    if (p->absent) {
        char meta[AK_PATH];
        if (ak_path(meta, tree, ".apkg") || mkdir(meta, 0700) ||
            write_in(meta, "state", p->root_record, strlen(p->root_record)))
            goto prepare_fail;
    } else {
        if (ak_json_parse(p->package, p->package_size, &descriptor) ||
            stage_package(c, tree, &descriptor, NULL))
            goto prepare_fail;
    }
    if (ak_fault(1203) || sync_tree(tree) || tree_identity(txn, tree, 1) ||
        marker(txn, "ready") || ak_fault(1204) ||
        preparation_publish(txn, active, &preparation, r))
        goto prepare_fail;
    ready = 1;
    if (ak_path(tree, txn, "tree") || ak_fault(1205) ||
        ak_sync_dir(lock.parent))
        goto fail;
    if (ak_fault(2))
        goto fail;
    if (emit(o, r, &seq, APKG_PHASE_STAGE, 1, p->name)) {
        code = APKG_CANCELLED;
        goto fail;
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto fail;
    code = APKG_IO;
    if (!preconditions(c, p, s, state, 1)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto fail;
    }
    if (!p->absent) {
        if (ak_path(path, c->root, p->name) || ak_publish(tree, path) ||
            ak_sync_dir(c->root))
            goto fail;
        if (ak_fault(3))
            goto fail;
        if (emit(o, r, &seq, APKG_PHASE_APPLY, 1, p->name)) {
            code = APKG_CANCELLED;
            goto fail;
        }
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto fail;
    code = APKG_IO;
    if (!preconditions(c, p, s, state, 0)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto fail;
    }
    decision = 1;
    if (marker(txn, "decision"))
        goto fail;
    emit(o, r, &seq, APKG_PHASE_COMMIT, 0, p->name);
    if (ak_fault(4))
        goto fail;
    if (!preconditions(c, p, s, state, 0))
        goto fail;
    if (p->absent) {
        if (ak_exists(c->root) == 0) {
            if (ak_publish(tree, c->root))
                goto fail;
        } else if (meta_is_home(c->root)) {
            /* The home's own root: its state joins the home. */
            char meta[AK_PATH], staged[AK_PATH], to[AK_PATH], from[AK_PATH];
            if (ak_path(meta, c->root, ".apkg") || ak_path(to, meta, "state") ||
                ak_path(staged, tree, ".apkg") || ak_path(from, staged, "state") ||
                ak_publish(from, to) || ak_sync_dir(meta))
                goto fail;
        } else {
            char meta[AK_PATH], staged[AK_PATH];
            if (ak_path(meta, c->root, ".apkg") ||
                ak_path(staged, tree, ".apkg") || ak_publish(staged, meta))
                goto fail;
        }
    } else if (state_publish(state, txn,
                             ak_object_limit(c)))
        goto fail;
    if (ak_sync_dir(c->root) || ak_fault(5))
        goto fail;
    if (p->absent) {
        if (ak_resolve(c->root, c->anchor, &c->binding))
            goto fail;
    }
    {
        apkg_status completed = recover_locked(c, r, NULL, NULL);
        if (completed != APKG_OK) {
            code = completed;
            goto done;
        }
    }
    r->view.committed_generation.state = APKG_KNOWN;
    r->view.committed_generation.value = p->view.generation + 1;
    result_set(r, APKG_OK, APKG_COMMITTED);
    code = APKG_OK;
    goto done;
prepare_fail: /* No managed publication has occurred. */
    code = errno == ENOMEM    ? APKG_NOMEM
           : errno == EILSEQ  ? APKG_INTEGRITY
           : errno == ENOEXEC ? APKG_TARGET
           : errno == ENOENT  ? APKG_NOT_FOUND
                              : APKG_IO;
    if (errno == EEXIST || errno == ESTALE)
        code = APKG_STALE;
    if (preparation_discard(txn, &preparation, lock.parent))
        code = APKG_IO;
    result_set(r, code, APKG_UNCHANGED);
    code = r->view.status;
    goto done;
fail:
    if (!decision && ready) {
        apkg_status recovered = recover_locked(c, r, NULL, NULL);
        if (recovered == APKG_OK)
            result_set(r, code, APKG_RESTORED);
        else
            result_set(r, APKG_RECOVERY_REQUIRED, APKG_NEEDS_RECOVERY);
    } else
        result_set(r, APKG_RECOVERY_REQUIRED, APKG_NEEDS_RECOVERY);
    code = r->view.status;
done:
    if (r->view.status == APKG_OK && code != APKG_OK)
        result_set(r, code, APKG_UNCHANGED);
    if (code == APKG_OK && s && p->view.kind != APKG_PLAN_INITIALIZE &&
        p->view.kind != APKG_PLAN_POLICY && p->view.kind != APKG_PLAN_SOURCES)
        ak_drawer_icons(c, s);
    apkg_snapshot_free(s);
    ak_json_free(&descriptor);
    lock_drop(&lock);
    return code;
}
