/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 * Context/snapshot model follows arospkg core.c; portable services from pkg. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "internal.h"
#include "pkg_fs.h"
#include "pkg_target.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Text of a known length, cut to n - 1 bytes. printf's "%.*s" would do, but
 * AROS measures such a string to its terminator first, and a name in a signed
 * catalogue is followed by the rest of the catalogue: megabytes for each. */
void ak_text_into(char *out, size_t n, apkg_text text) {
    size_t size = text.size < n ? text.size : n - 1;
    if (size)
        memcpy(out, text.data, size);
    out[size] = 0;
}
char *ak_copy(const void *v, size_t n) {
    char *p;
    if (n == SIZE_MAX || (!v && n))
        return NULL;
    p = malloc(n + 1);
    if (p) {
        if (n)
            memcpy(p, v, n);
        p[n] = 0;
    }
    return p;
}
void ak_hash(const void *p, size_t n, apkg_digest *d) {
    struct pkg_sha256 h;
    pkg_sha256_init(&h);
    pkg_sha256_update(&h, p, n);
    pkg_sha256_final(&h, d->bytes);
}
apkg_status ak_fail(apkg_error **e, apkg_status c, const char *msg,
                    const char *subject) {
    char *shown = NULL;
    if (!subject)
        subject = "";
    size_t most = 4 * strlen(subject) + 1;
    /* A name in the user's 8-bit character set is no text everywhere. */
    if (e && !ak_path_printable(subject) && (shown = malloc(most))) {
        ak_path_escape(subject, shown, most);
        subject = shown;
    }
    if (e) {
        *e = calloc(1, sizeof **e);
        if (*e) {
            (*e)->message = ak_copy(msg, strlen(msg));
            (*e)->subject = ak_copy(subject, strlen(subject));
            (*e)->view.code = c;
            if ((*e)->message) {
                (*e)->view.message.data = (*e)->message;
                (*e)->view.message.size = strlen(msg);
            }
            if ((*e)->subject) {
                (*e)->view.subject.data = (*e)->subject;
                (*e)->view.subject.size = strlen(subject);
            }
        }
    }
    free(shown);
    return c;
}
const apkg_error_view *apkg_error_get(const apkg_error *e) { return &e->view; }
void apkg_error_free(apkg_error *e) {
    if (e) {
        free(e->message);
        free(e->subject);
        free(e);
    }
}
int ak_path(char *o, const char *a, const char *b) {
    /* Every file the engine looks at comes through here. */
    size_t n = strlen(a), m = strlen(b);
    int slash = !n || a[n - 1] != ':';
    if (n + (size_t)slash + m >= AK_PATH) {
        snprintf(o, AK_PATH, "%s%s%s", a, slash ? "/" : "", b);
        return -1;
    }
    memcpy(o, a, n);
    if (slash)
        o[n++] = '/';
    memcpy(o + n, b, m + 1);
    return 0;
}
int ak_store_path(const apkg_ctx *c, const char *kind, char out[AK_PATH]) {
    if (*c->store)
        return ak_path(out, c->store, kind);
    if (c->data_known == 1)
        return snprintf(out, AK_PATH, "%s.apkg-%s", c->root, kind) >= AK_PATH ? -1 : 0;
    if (c->data_known == 2 && ak_exists(c->data_cache) == 1)
        return ak_path(out, c->data_cache, kind);
    /* The root's own data drawer (layout.c): beside the root in the earlier
     * layout, else in its home; made by a writer on first use. */
    return ak_root_data_path(c->root, kind, out, c->mode == APKG_WRITE);
}
int ak_parent(const char *root, char *out) {
    char *p;
    if (!root || !out || strlen(root) >= AK_PATH) {
        errno = EINVAL;
        return -1;
    }
    strcpy(out, root);
    p = strrchr(out, '/');
    if (p) {
        if (p == out)
            p[1] = 0;
        else
            *p = 0;
        return 0;
    }
    p = strchr(out, ':');
    if (p) {
        p[1] = 0;
        return 0;
    }
    errno = EINVAL;
    return -1;
}
int ak_exists(const char *p) {
    struct stat s;
    if (pkg_fs_lstat(p, &s) == 0)
        return 1;
    return errno == ENOENT ? 0 : -1;
}
int ak_physical(const char *p, const ak_identity *old) {
    ak_identity now;
    char canonical[AK_PATH];
    /* A moved root reached through a new symlink could otherwise retain its
     * inode while acquiring a different parent lock/coordinator location. */
    return pkg_fs_canonical_dir(p, canonical, sizeof canonical) == 0 &&
           !strcmp(p, canonical) && ak_stat(p, &now) == 0 &&
           old->st_dev == now.st_dev && old->st_ino == now.st_ino;
}
int ak_recorded_path(const char *path, char out[AK_PATH]) {
    char parent[AK_PATH], above[AK_PATH];
    const char *leaf;
    if (!pkg_fs_volume_path(path, out, AK_PATH))
        return 0;
    if (errno != ENOENT || ak_parent(path, parent) ||
        pkg_fs_volume_path(parent, above, sizeof above))
        return -1;
    leaf = strrchr(path, '/');
    if (!leaf)
        leaf = strrchr(path, ':');
    return leaf && leaf[1] ? ak_path(out, above, leaf + 1) : -1;
}
/* Outputs change only on success: a failed rebind leaves the context's
 * previous binding usable for recovery. */
int ak_resolve(const char *p, char *o, ak_identity *binding) {
    char path[AK_PATH];
    ak_identity st;
    if (pkg_fs_canonical_dir(p, path, sizeof path) || ak_stat(path, &st))
        return -1;
    strcpy(o, path);
    *binding = st;
    return 0;
}
int ak_read(const char *p, unsigned char **out, size_t *size, size_t max) {
    pkg_fs_reader in;
    struct stat st;
    size_t n = 0;
    unsigned char *b;
    *out = NULL;
    *size = 0;
    if (pkg_fs_reader_open(&in, p, NULL, &st))
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size > max) {
        pkg_fs_reader_close(&in);
        errno = EFBIG;
        return -1;
    }
    b = malloc((size_t)st.st_size + 1);
    if (!b) {
        pkg_fs_reader_close(&in);
        errno = ENOMEM;
        return -1;
    }
    while (n < (size_t)st.st_size) {
        ssize_t r = pkg_fs_reader_read(&in, b + n, (size_t)st.st_size - n);
        if (r <= 0) {
            free(b);
            pkg_fs_reader_close(&in);
            errno = EIO;
            return -1;
        }
        n += (size_t)r;
    }
    {
        unsigned char x;
        if (pkg_fs_reader_read(&in, &x, 1) != 0) {
            free(b);
            pkg_fs_reader_close(&in);
            errno = EIO;
            return -1;
        }
    }
    if (pkg_fs_reader_close(&in)) {
        free(b);
        return -1;
    }
    b[n] = 0;
    *out = b;
    *size = n;
    return 0;
}
int ak_write(const char *p, const void *v, size_t n, int exclusive) {
    int fd = open(p, O_WRONLY | O_CREAT | (exclusive ? O_EXCL : O_TRUNC), 0600);
    const unsigned char *b = v;
    size_t i = 0;
    if (fd < 0)
        return -1;
    while (i < n) {
        ssize_t r = write(fd, b + i, n - i);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            close(fd);
            return -1;
        }
        i += (size_t)r;
    }
    if (fsync(fd)) {
        close(fd);
        return -1;
    }
    return close(fd);
}
/* Write a finished file's bytes and attributes back before it is published.
 * On AROS this does nothing by itself: fsync() of a descriptor opened for
 * reading fails with EBADF in the mainline C library (through nightly
 * 20261110), and the handler's flush covers the whole volume, so one flush per
 * file would repeat the same work. Every caller follows its files with
 * ak_sync_dir() on the drawer that holds them, and that single flush writes
 * them back. */
int ak_sync_file(const char *p) {
#ifdef __AROS__
    (void)p;
    return 0;
#else
    int fd = open(p, O_RDONLY), r;
    if (fd < 0)
        return -1;
    r = fsync(fd);
    if (close(fd))
        r = -1;
    return r;
#endif
}
int ak_sync_dir(const char *p) {
#ifdef __AROS__
    return pkg_fs_flush_root(p) ? 0 : -1;
#else
    int fd = open(p, O_RDONLY), r;
    if (fd < 0)
        return -1;
    r = fsync(fd);
    if (close(fd))
        r = -1;
    return r;
#endif
}
static int remove_drawer(const char *, const struct stat *);
int ak_remove_tree(const char *p) {
    struct stat st;
    if (pkg_fs_lstat(p, &st))
        return errno == ENOENT ? 0 : -1;
    return S_ISDIR(st.st_mode) ? remove_drawer(p, &st) : unlink(p);
}
static int remove_drawer(const char *p, const struct stat *st) {
    pkg_fs_entry *v;
    size_t n;
    int bad = 0;
    /* This helper only discards private transaction staging and the history
     * nothing can go back to, never live trees. A declared read-only drawer must not strand an
     * incomplete preparation after a later allocation or I/O failure. */
    if ((st->st_mode & 0700) != 0700 && chmod(p, (st->st_mode & 0777) | 0700))
        return -1;
    if (pkg_fs_entries(p, &v, &n, SIZE_MAX, NULL))
        return -1;
    char *q = malloc(AK_PATH); /* heap: these calls nest */
    if (!q)
        bad = 1;
    for (size_t i = 0; i < n && !bad; i++)
        bad = ak_path(q, p, v[i].name) ||
              (S_ISDIR(v[i].st.st_mode) ? remove_drawer(q, &v[i].st) :
               /* A file that forbids Delete is still the engine's to remove. */
               unlink(q) && (pkg_fs_unprotect(q), unlink(q)));
    free(q);
    pkg_fs_entries_free(v, n);
    return bad ? -1 : rmdir(p);
}
apkg_status apkg_open(const apkg_open_options *o, apkg_ctx **out,
                      apkg_error **err) {
    apkg_ctx *c;
    char p[AK_PATH], *slash;
    size_t n;
    if (err)
        *err = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!o || o->contract_version != APKG_CONTRACT_VERSION || o->struct_size != sizeof *o)
        return ak_fail(err, APKG_UNSUPPORTED, "API version/size mismatch", "");
    if (!o->root.data || !o->root.size || o->root.size >= AK_PATH ||
        (!ak_text_path_valid(o->root.data, o->root.size)) ||
        (o->mode != APKG_READ && o->mode != APKG_WRITE))
        return ak_fail(err, APKG_INVALID, "invalid context options", "");
    c = calloc(1, sizeof *c);
    if (!c)
        return APKG_NOMEM;
    c->object_max = o->max_object_bytes ? (size_t)o->max_object_bytes : AK_MAX;
    c->memory_max =
        o->max_memory_bytes ? (size_t)o->max_memory_bytes : 128u * 1024u * 1024u;
    if ((o->max_object_bytes && o->max_object_bytes > SIZE_MAX) ||
        (o->max_memory_bytes && o->max_memory_bytes > SIZE_MAX) ||
        c->object_max > AK_MAX || c->object_max > c->memory_max ||
        c->memory_max < 1048576u) {
        free(c);
        return ak_fail(err, APKG_LIMIT, "unsupported resource budget", "");
    }
    if (o->store.size) {
        char given[AK_PATH];
        ak_identity unused;
        if (!o->store.data || o->store.size >= AK_PATH ||
            !ak_text_path_valid(o->store.data, o->store.size)) {
            free(c);
            return ak_fail(err, APKG_INVALID, "the store drawer name is not valid", "");
        }
        memcpy(given, o->store.data, o->store.size);
        given[o->store.size] = 0;
        if (ak_resolve(given, c->store, &unused)) {
            free(c);
            return ak_fail(err, APKG_NOT_FOUND,
                           "the store drawer does not exist", given);
        }
    }
    memcpy(p, o->root.data, o->root.size);
    p[o->root.size] = 0;
    while (strlen(p) > 1 && p[strlen(p) - 1] == '/')
        p[strlen(p) - 1] = 0;
    {
        char devices[96], why[200];
        int same = pkg_fs_volumes_named(p, devices, sizeof devices);
        if (same > 1) {
            free(c);
            snprintf(why, sizeof why, "%d mounted volumes have this name; "
                     "name the disk by its device instead (%s)", same, devices);
            return ak_fail(err, APKG_CONFLICT, why, p);
        }
    }
    if (!ak_resolve(p, c->root, &c->binding)) {
        strcpy(c->anchor, c->root);
    } else {
        if (errno != ENOENT) {
            free(c);
            return ak_fail(err, APKG_IO, "cannot find this drawer", p);
        }
        slash = strrchr(p, '/');
#ifdef __AROS__
        /* "Work:Packages": the parent is the volume, as ak_parent has it. */
        if (!slash && strchr(p, ':')) {
            char *colon = strrchr(p, ':');
            if (!colon[1]) {
                free(c);
                return ak_fail(err, APKG_UNSUPPORTED, "the volume does not exist",
                               p);
            }
            strcpy(c->root, colon + 1);
            colon[1] = 0;
        } else
#endif
        if (!slash) {
            strcpy(c->root, p);
            strcpy(p, ".");
        } else {
            if (!slash[1] || !strcmp(slash + 1, ".") ||
                !strcmp(slash + 1, "..")) {
                free(c);
                return APKG_INVALID;
            }
            strcpy(c->root, slash + 1);
            if (slash == p)
                slash[1] = 0;
            else
                *slash = 0;
        }
        if (ak_resolve(p, c->anchor, &c->binding)) {
            free(c);
            return ak_fail(err, APKG_UNSUPPORTED, "the parent drawer does not exist", p);
        }
        {
            char leaf[AK_PATH];
            strcpy(leaf, c->root);
            if (ak_path(c->root, c->anchor, leaf)) {
                free(c);
                return APKG_LIMIT;
            }
        }
    }
    n = strlen(c->root);
    if (n > AK_PATH - 100) {
        free(c);
        return APKG_LIMIT;
    }
    c->mode = o->mode;
    if (c->mode == APKG_WRITE && pkg_fs_random(c->session, sizeof c->session)) {
        free(c);
        return ak_fail(err, APKG_IO, "no random session identity", "");
    }
    *out = c;
    return APKG_OK;
}
void apkg_close(apkg_ctx *c) { free(c); }
apkg_status ak_limit_fail(const apkg_ctx *c, apkg_error **e,
                          const char *what, const char *subject) {
    char message[256];
    snprintf(message, sizeof message,
             "%s exceeds the %zu KiB record limit of the %zu MiB "
             "working-memory budget (%s)",
             what, ak_object_limit(c) / 1024, c->memory_max / 1048576,
             ak_object_limit(c) < AK_MAX ? "--memory raises it"
                                         : "the most one record may be");
    return ak_fail(e, APKG_LIMIT, message, subject);
}
size_t ak_object_limit(const apkg_ctx *c) {
    size_t share = c->memory_max / AK_OBJECT_SHARE;
    return c->object_max < share ? c->object_max : share;
}
static apkg_text text(const char *s) {
    apkg_text v = {s, s ? strlen(s) : 0};
    return v;
}
static int string_field(const ak_json *j, int o, const char *key, char **out) {
    int i = ak_member(j, o, key);
    size_t n;
    if (i < 0 || j->tokens[i].type != '"')
        return -1;
    n = j->tokens[i].end - j->tokens[i].start;
    *out = malloc(n);
    return *out ? ak_string(j, i, *out, n) : -1;
}
/* Whether the journal at `at` (pending) is there. */
static int journal_there(const char *at, int *out) {
    int n = *at ? ak_exists(at) : 0;
    *out = n > 0 ? n : 0;
    return n < 0 ? -1 : 0;
}
/* Whether an operation is under way, and where its journal is or would be:
 * "" when this root has no such place. */
static int pending(apkg_ctx *c, int *out, char p[AK_PATH]) {
    ak_layout L;
    *out = 0;
    *p = 0;
    /* A layout this engine does not know is not a pending transaction (the
     * state read refuses it); memory or a read that fails is an error, never
     * "nothing pending". */
    switch (ak_layout_resolve(c->root, &L)) {
    case APKG_OK:
        break;
    case APKG_NOMEM:
        errno = ENOMEM;
        return -1;
    case APKG_UNSUPPORTED:
    case APKG_CONFLICT:
        return 0;
    default:
        errno = EIO;
        return -1;
    }
    c->data_known = L.version == 1 ? 1 : *L.adopt || *L.data ? 2 : 0;
    if (c->data_known == 2)
        strcpy(c->data_cache, *L.adopt ? L.adopt : L.data);
    if (ak_layout_path(&L, "transaction", p))
        *p = 0;
    return journal_there(p, out);
}
static int legacy_pending(apkg_ctx *c, uint64_t *count) {
    char db[AK_PATH], txns[AK_PATH];
    DIR *dir;
    struct dirent *entry;
    *count = 0;
    if (ak_path(db, c->root, "db") || ak_path(txns, db, "transactions"))
        return -1;
    if (pkg_fs_path_is_link(db) != 0 || pkg_fs_path_is_link(txns) != 0)
        return -1;
    dir = opendir(txns);
    if (!dir)
        return errno == ENOENT ? 0 : -1;
    errno = 0;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (++*count > AK_TOKENS) {
            closedir(dir);
            return -1;
        }
        errno = 0;
    }
    if (errno) {
        closedir(dir);
        return -1;
    }
    return closedir(dir);
}
/* Every start of arospkg 0.8 in a root makes db/ with empty drawers in it,
 * also in a root of this engine: a copy of it left in C: is enough. Such a
 * registry says nothing. 1: it names a package or holds work under way,
 * 0: there is none, or an empty one, -1: it could not be read. */
int ak_legacy_db(const char *root) {
    static const char *const holds[] = {"db/installed", "db/transactions"};
    char path[AK_PATH];
    int there;
    if (ak_path(path, root, "db") || (there = ak_exists(path)) < 0)
        return -1;
    if (!there)
        return 0;
    if (pkg_fs_path_is_link(path) != 0)
        return 1;
    if (ak_path(path, root, "db/replace.json") || (there = ak_exists(path)))
        return there < 0 ? -1 : 1;
    for (int i = 0; i < 2; i++) {
        DIR *dir;
        struct dirent *entry;
        int found = 0, bad;
        if (ak_path(path, root, holds[i]))
            return -1;
        if (!(dir = opendir(path))) {
            if (errno == ENOENT)
                continue;
            return -1;
        }
        errno = 0;
        while (!found && (entry = readdir(dir)))
            found = strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
        bad = !found && errno;
        if (closedir(dir) || bad)
            return -1;
        if (found)
            return 1;
    }
    return 0;
}
/* Readings kept for the whole program: contexts live for one step only. A
 * slot is emptied by whoever looks into it, so that no other thread frees
 * what is being compared. */
#define KEPT 4
static ak_state_core *kept[KEPT];
void ak_state_release(ak_state_core *k) {
    if (!k || __atomic_sub_fetch(&k->refs, 1, __ATOMIC_ACQ_REL))
        return;
    for (size_t i = 0; i < k->nrows; i++) {
        free((void *)k->rows[i].authority.value.data);
        free((void *)k->rows[i].name.value.data);
        free((void *)k->rows[i].version.value.data);
        free((void *)k->rows[i].target.value.data);
        free(k->records[i]);
    }
    free(k->rows);
    free(k->records);
    free(k->root);
    free(k->raw);
    free(k->policy);
    free(k->target);
    free(k->channel_heads);
    free(k->qualification_records);
    free(k->sources_field);
    free(k);
}
static void slot_put(size_t i, ak_state_core *k) {
    ak_state_release(__atomic_exchange_n(&kept[i], k, __ATOMIC_ACQ_REL));
}
ak_state_core *ak_state_known(const void *raw, size_t len) {
    for (size_t i = 0; i < KEPT; i++) {
        ak_state_core *k = __atomic_exchange_n(&kept[i], NULL, __ATOMIC_ACQ_REL);
        if (!k)
            continue;
        int same = k->len == len && !memcmp(k->raw, raw, len);
        if (same)
            __atomic_add_fetch(&k->refs, 1, __ATOMIC_ACQ_REL);
        slot_put(i, k);
        if (same)
            return k;
    }
    return NULL;
}
/* The newest state of a root takes the place of its earlier one. */
static void state_keep(ak_state_core *k) {
    static unsigned turn;
    size_t at = KEPT;
    for (size_t i = 0; i < KEPT && at == KEPT; i++) {
        ak_state_core *was = __atomic_exchange_n(&kept[i], NULL, __ATOMIC_ACQ_REL);
        if (!was || !strcmp(was->root, k->root))
            at = i;
        slot_put(i, was);
    }
    if (at == KEPT)
        at = __atomic_fetch_add(&turn, 1, __ATOMIC_RELAXED) % KEPT;
    __atomic_add_fetch(&k->refs, 1, __ATOMIC_ACQ_REL);
    slot_put(at, k);
}
/* What the snapshot shows of a kept reading. It holds one reference. */
static void state_show(apkg_snapshot *s, ak_state_core *k) {
    s->core = k;
    s->raw = k->raw;
    s->policy = k->policy;
    s->target = k->target;
    s->channel_heads = k->channel_heads;
    s->qualification_records = k->qualification_records;
    s->sources_field = k->sources_field;
    s->rows = k->rows;
    s->nrows = k->nrows;
    s->records = k->records;
    s->package_generation = k->package_generation;
    s->layout = k->layout;
    memcpy(s->view.root_id.bytes, k->root_id, 16);
    s->view.identity_state = APKG_KNOWN;
    s->view.generation.state = APKG_KNOWN;
    s->view.generation.value = k->generation;
    s->view.target.state = APKG_KNOWN;
    s->view.target.value = text(k->target);
    s->view.target.evidence = text("root record");
    s->view.source_record.data = (unsigned char *)k->raw;
    s->view.source_record.size = k->len;
    s->view.snapshot_digest = k->digest;
}
/* A complete reading becomes a kept one. Without memory for that the
 * snapshot keeps what it has. */
static void state_share(const apkg_ctx *c, apkg_snapshot *s) {
    ak_state_core *k = calloc(1, sizeof *k);
    char *root = ak_copy(c->root, strlen(c->root));
    if (!k || !root) {
        free(k);
        free(root);
        return;
    }
    *k = (ak_state_core){.refs = 1, .root = root, .raw = s->raw,
        .len = (size_t)s->view.source_record.size, .digest = s->view.snapshot_digest,
        .policy = s->policy, .target = s->target, .channel_heads = s->channel_heads,
        .qualification_records = s->qualification_records, .sources_field = s->sources_field,
        .rows = s->rows, .nrows = s->nrows, .records = s->records,
        .generation = s->view.generation.value,
        .package_generation = s->package_generation, .layout = s->layout};
    memcpy(k->root_id, s->view.root_id.bytes, 16);
    s->core = k;
    state_keep(k);
}
apkg_status ak_snapshot(apkg_ctx *c, apkg_snapshot **out, apkg_error **err) {
    apkg_snapshot *s = NULL;
    unsigned char *raw = NULL, *again = NULL;
    size_t len = 0, nagain = 0;
    char path[AK_PATH], meta[AK_PATH], journal[AK_PATH], later[AK_PATH];
    ak_json j = {0};
    int pend, pend2, exists, b, arr;
    size_t i;
    static const char *const fields[] = {"generation", "installed", "policy",
                                         "root_id", "target"};
    errno = 0;
    if (pending(c, &pend, journal))
        return errno == ENOMEM ? APKG_NOMEM
                               : ak_fail(err, APKG_IO, "cannot read the state of an interrupted operation", c->root);
    s = calloc(1, sizeof *s);
    if (!s)
        return APKG_NOMEM;
    strcpy(s->anchor, c->anchor);
    s->binding = c->binding;
    s->view.pending_count.state = APKG_KNOWN;
    s->view.pending_count.value = (uint64_t)pend;
    if (!ak_physical(c->anchor, &c->binding))
        goto stale;
    /* An absent-root handle binds its ancestor, not a root another process
     * created later. Explicit initialization/recovery rebinds its own handle.
     */
    if (strcmp(c->anchor, c->root) && ak_exists(c->root) != 0)
        goto stale;
    if (ak_path(meta, c->root, ".apkg") || ak_path(path, meta, "state"))
        goto invalid;
    exists = ak_exists(meta);
    if (exists < 0)
        goto io;
    if (!exists) {
        char legacy[AK_PATH];
        int a, d;
        ak_path(legacy, c->root, "db");
        a = ak_exists(legacy);
        ak_path(legacy, c->root, ".pkg");
        d = ak_exists(legacy);
        if (a < 0 || d < 0)
            goto io;
        s->view.state = pend       ? APKG_ROOT_PENDING
                        : (a || d) ? APKG_ROOT_LEGACY
                                   : APKG_ROOT_ABSENT;
        if (a || d) {
            uint64_t legacy_count = 0;
            if (a && legacy_pending(c, &legacy_count))
                goto io;
            if (legacy_count) {
                s->view.state = APKG_ROOT_PENDING;
                s->view.pending_count.value += legacy_count;
            }
            s->view.pending_count.state =
                legacy_count ? APKG_KNOWN : APKG_UNKNOWN;
            s->view.diagnostic =
                text("legacy metadata needs validated migration");
        }
        if (pending(c, &pend2, later))
            goto io;
        if (pend2 != pend || !ak_physical(c->anchor, &c->binding))
            goto stale;
        *out = s;
        return APKG_OK;
    }
    {
        char legacy[AK_PATH];
        int a, d;
        a = ak_legacy_db(c->root);
        ak_path(legacy, c->root, ".pkg");
        d = ak_exists(legacy);
        if (a < 0 || d < 0)
            goto io;
        if (a || d) {
            s->view.state = APKG_ROOT_INVALID;
            s->view.diagnostic = text("common and legacy databases coexist; "
                                      "validated cutover required");
            *out = s;
            return APKG_OK;
        }
    }
    if (pkg_fs_path_is_link(meta) != 0)
        goto invalid;
    if (ak_read(path, &raw, &len, c->object_max)) {
        int missing = errno == ENOENT, journal = 0,
            home = missing ? ak_layout_anchor_state(c->root, &journal) : 0;
        int was = errno;
        if (home == 1) {
            /* The volume's home holds only other roots' data: this root is
             * not set up (docs/fusion/layout.md). */
            s->view.state = APKG_ROOT_ABSENT;
            if (pending(c, &pend2, later))
                goto io;
            if (pend2 != pend || !ak_physical(c->anchor, &c->binding))
                goto stale;
            *out = s;
            return APKG_OK;
        }
        errno = was;
        if (missing || home) {
            s->view.state = pend || journal ? APKG_ROOT_PENDING : APKG_ROOT_INVALID;
            s->view.diagnostic = text(home ? "the state is missing while this root's data exist"
                                           : "common state unavailable");
            *out = s;
            return APKG_OK;
        }
        if (errno == EFBIG)
            goto limit;
        goto io;
    }
    if (len > ak_object_limit(c))
        goto limit;
    ak_state_core *known = ak_state_known(raw, len);
    if (known) {
        state_show(s, known);
        if (s->nrows > (c->memory_max / 2) / (sizeof *s->rows + sizeof *s->records))
            goto limit;
        goto unchanged;
    }
    if (ak_json_parse(raw, len, &j))
        goto invalid;
    if (!ak_object(&j, "root") ||
        !ak_fields_optional(&j, ak_member(&j, 0, "body"), fields, 5,
                            (const char *const[]){"channel_heads",
                                                  "layout",
                                                  "package_generation",
                                                  "qualification_records",
                                                  "sources"},
                            5))
        goto unsupported;
    b = ak_member(&j, 0, "body");
    {
        int at = ak_member(&j, b, "layout");
        char layout[8];
        if (at >= 0 && (ak_string(&j, at, layout, sizeof layout) || strcmp(layout, "2")))
            goto unsupported;
        s->layout = at >= 0 ? 2 : 1;
    }
    b = ak_member(&j, 0, "body");
    {
        char id[33], target[32];
        uint64_t generation;
        if (ak_string(&j, ak_member(&j, b, "root_id"), id, sizeof id) ||
            ak_hex(id, s->view.root_id.bytes, 16) ||
            ak_u64(&j, ak_member(&j, b, "generation"), &generation) ||
            !generation ||
            ak_string(&j, ak_member(&j, b, "target"), target, sizeof target) ||
            pkg_target_parse(target, NULL, NULL, 0))
            goto invalid;
        s->target = ak_copy(target, strlen(target));
        if (!s->target)
            goto nomem;
        s->view.target.state = APKG_KNOWN;
        s->view.target.value = text(s->target);
        s->view.target.evidence = text("root record");
        s->view.identity_state = APKG_KNOWN;
        s->view.generation.state = APKG_KNOWN;
        s->view.generation.value = generation;
        s->package_generation = generation;
        int pg = ak_member(&j, b, "package_generation");
        if (pg >= 0 &&
            (ak_u64(&j, pg, &s->package_generation) || !s->package_generation ||
             s->package_generation > generation))
            goto invalid;
    }
    {
        int p = ak_member(&j, b, "policy");
        size_t start = j.tokens[p].start, n = j.tokens[p].end - start;
        ak_json policy = {0};
        s->policy = ak_copy(j.text + start, n);
        if (!s->policy)
            goto nomem;
        if (ak_json_parse(s->policy, n, &policy) || !ak_policy_valid(&policy)) {
            ak_json_free(&policy);
            goto invalid;
        }
        ak_json_free(&policy);
    }
    {
        int heads = ak_member(&j, b, "channel_heads");
        if (!ak_channel_heads_valid(&j, heads))
            goto invalid;
        s->channel_heads = heads < 0 ? ak_copy("[]", 2) : ak_slice(&j, heads);
        if (!s->channel_heads)
            goto nomem;
    }
    {
        int records = ak_member(&j, b, "qualification_records");
        s->qualification_records =
            records < 0 ? ak_copy("[]", 2) : ak_slice(&j, records);
        if (!s->qualification_records)
            goto nomem;
        int sources = ak_member(&j, b, "sources");
        if (!ak_sources_valid(&j, sources))
            goto invalid;
        if (sources < 0)
            s->sources_field = ak_copy("", 0);
        else {
            char *list = ak_slice(&j, sources);
            s->sources_field = list ? ak_sources_field(list) : NULL;
            free(list);
        }
        if (!s->sources_field)
            goto nomem;
        apkg_digest digest;
        ak_hash(s->qualification_records, strlen(s->qualification_records),
                &digest);
        if (!c->records_verified ||
            memcmp(digest.bytes, c->records_digest.bytes, 32)) {
            if (!ak_qualification_records_valid(&j, records))
                goto invalid;
            c->records_digest = digest;
            c->records_verified = 1;
        }
    }
    arr = ak_member(&j, b, "installed");
    if (arr < 0 || j.tokens[arr].type != '[')
        goto invalid;
    /* Entries are pure functions of their bytes, as the records above: a
     * state this context has already validated is not validated again.
     * Each installed descriptor is otherwise parsed once more per read. */
    apkg_digest state_digest;
    ak_hash(raw, len, &state_digest);
    int entries_known = c->state_verified &&
                        !memcmp(state_digest.bytes, c->state_digest.bytes, 32);
    for (i = (size_t)arr + 1; i < j.tokens[arr].next; i = j.tokens[i].next)
        s->nrows++;
    if (s->nrows > (c->memory_max / 2) / (sizeof *s->rows + sizeof *s->records))
        goto limit;
    if (s->nrows) {
        s->rows = calloc(s->nrows, sizeof *s->rows);
        s->records = calloc(s->nrows, sizeof *s->records);
        if (!s->rows || !s->records)
            goto nomem;
    }
    {
        size_t row = 0;
        for (i = (size_t)arr + 1; i < j.tokens[arr].next;
             i = j.tokens[i].next) {
            apkg_installed_view *r = &s->rows[row];
            int desc = ak_member(&j, (int)i, "descriptor"), body;
            char temp[256];
            uint64_t revision;
            if (!ak_fields_optional(
                    &j, (int)i,
                    (const char *const[]){"descriptor", "signature"}, 2,
                    (const char *const[]){"adoption", "placement", "reason"},
                    3) ||
                desc < 0)
                goto invalid;
            if (!entries_known) {
                if (!ak_placement_valid(&j, ak_member(&j, (int)i, "placement")))
                    goto invalid;
                ak_json d = {0};
                if (ak_json_parse(j.text + j.tokens[desc].start,
                                  j.tokens[desc].end - j.tokens[desc].start,
                                  &d) ||
                    !ak_descriptor(&d)) {
                    ak_json_free(&d);
                    goto invalid;
                }
                int adoption = ak_member(&j, (int)i, "adoption");
                if (adoption >= 0 && !ak_adoption_valid(&j, adoption, NULL)) {
                    ak_json_free(&d);
                    if (errno == ENOMEM)
                        goto nomem;
                    goto invalid;
                }
                /* An entry is either signed or has exactly the unsigned
                 * form; the reserved authority belongs to that form only. */
                int reserved = ak_equal(
                    &d, ak_member(&d, ak_member(&d, 0, "body"), "authority"),
                    AK_UNSIGNED_AUTHORITY);
                ak_json_free(&d);
                if (ak_entry_unsigned(&j, (int)i)) {
                    if (!ak_unsigned_entry_valid(&j, (int)i)) {
                        if (errno == ENOMEM)
                            goto nomem;
                        goto invalid;
                    }
                } else if (reserved ||
                           j.tokens[ak_member(&j, (int)i, "signature")]
                                   .type != '{')
                    goto invalid;
            }
            body = ak_member(&j, desc, "body");
            ak_hash(j.text + j.tokens[desc].start,
                    j.tokens[desc].end - j.tokens[desc].start,
                    &r->descriptor_digest);
            s->records[row] = ak_copy(j.text + j.tokens[i].start,
                                      j.tokens[i].end - j.tokens[i].start);
            if (!s->records[row])
                goto nomem;
            r->record.data = (unsigned char *)s->records[row];
            r->record.size = strlen(s->records[row]);
            /* Views into independently allocated strings are freed with the
             * row. */
            {
                apkg_text_fact *f[] = {&r->authority, &r->name, &r->version,
                                       &r->target};
                const char *k[] = {"authority", "name", "version", "target"};
                size_t x;
                for (x = 0; x < 4; x++) {
                    char *v = NULL;
                    if (string_field(&j, body, k[x], &v))
                        goto invalid;
                    f[x]->state = APKG_KNOWN;
                    f[x]->value = text(v);
                    f[x]->evidence = text("committed descriptor");
                }
            }
            if (ak_u64(&j, ak_member(&j, body, "revision"), &revision))
                goto invalid;
            r->revision.state = APKG_KNOWN;
            r->revision.value = revision;
            r->reason = APKG_REASON_EXPLICIT;
            if (ak_member(&j, (int)i, "reason") >= 0) {
                if (ak_equal(&j, ak_member(&j, (int)i, "reason"), "dependency"))
                    r->reason = APKG_REASON_DEPENDENCY;
                else if (ak_equal(&j, ak_member(&j, (int)i, "reason"),
                                  "recommendation"))
                    r->reason = APKG_REASON_RECOMMENDATION;
                else if (ak_equal(&j, ak_member(&j, (int)i, "reason"),
                                  "unrecorded"))
                    r->reason = APKG_REASON_UNKNOWN;
                else if (!ak_equal(&j, ak_member(&j, (int)i, "reason"),
                                   "explicit"))
                    goto invalid;
            }
            if (ak_string(&j, ak_member(&j, body, "name"), temp, sizeof temp))
                goto invalid;
            {
                apkg_digest id;
                ak_hash(temp, strlen(temp), &id);
                memcpy(r->instance_id.bytes, id.bytes, 16);
            }
            row++;
        }
    }
unchanged:
    /* The same state names the same journal: only whether it is there can
     * have changed since the state was first read. */
    if (ak_read(path, &again, &nagain, c->object_max) || journal_there(journal, &pend2))
        goto io;
    if (len != nagain || memcmp(raw, again, len) || pend != pend2)
        goto stale;
    if (s->core) {
        s->view.state = pend ? APKG_ROOT_PENDING : APKG_ROOT_READY;
        free(raw);
        free(again);
        *out = s;
        return APKG_OK;
    }
    s->raw = (char *)raw;
    raw = NULL;
    s->view.source_record.data = (unsigned char *)s->raw;
    s->view.source_record.size = len;
    ak_hash(s->raw, len, &s->view.snapshot_digest);
    s->view.state = pend ? APKG_ROOT_PENDING : APKG_ROOT_READY;
    c->state_digest = state_digest;
    c->state_verified = 1;
    state_share(c, s);
    ak_json_free(&j);
    free(again);
    *out = s;
    return APKG_OK;
unsupported:
    s->view.state = APKG_ROOT_INVALID;
    s->view.diagnostic = text("unsupported root schema or required feature");
    s->raw = (char *)raw;
    raw = NULL;
    s->view.source_record.data = (unsigned char *)s->raw;
    s->view.source_record.size = len;
    ak_json_free(&j);
    *out = s;
    return APKG_OK;
stale:
    ak_json_free(&j);
    free(raw);
    free(again);
    apkg_snapshot_free(s);
    return APKG_BUSY;
limit:
    ak_json_free(&j);
    free(raw);
    free(again);
    apkg_snapshot_free(s);
    return ak_limit_fail(c, err, "the root state", c->root);
invalid:
    if (errno == ENOMEM)
        goto nomem;
    ak_json_free(&j);
    free(raw);
    free(again);
    apkg_snapshot_free(s);
    return ak_fail(err, APKG_INVALID, "the apkg records in this drawer are not valid", c->root);
io:
    if (errno == ENOMEM)
        goto nomem;
    ak_json_free(&j);
    free(raw);
    free(again);
    apkg_snapshot_free(s);
    return ak_fail(err, APKG_IO, "cannot read the apkg records of this drawer", c->root);
nomem:
    ak_json_free(&j);
    free(raw);
    free(again);
    apkg_snapshot_free(s);
    return APKG_NOMEM;
}
apkg_status apkg_snapshot_read(apkg_ctx *c, apkg_snapshot **out,
                               apkg_error **e) {
    unsigned i;
    apkg_status r;
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!c)
        return APKG_INVALID;
    for (i = 0; i < 3; i++) {
        r = ak_snapshot(c, out, e);
        if (r != APKG_BUSY)
            return r;
    }
    return ak_fail(e, APKG_BUSY, "the apkg records changed while they were read; try again", c->root);
}
const apkg_root_view *apkg_snapshot_root(const apkg_snapshot *s) {
    return &s->view;
}
uint64_t apkg_snapshot_installed_count(const apkg_snapshot *s) {
    return s->nrows;
}
apkg_status apkg_snapshot_installed_at(const apkg_snapshot *s, uint64_t i,
                                       const apkg_installed_view **out,
                                       apkg_error **e) {
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!s)
        return APKG_INVALID;
    if (i >= s->nrows)
        return APKG_NOT_FOUND;
    *out = &s->rows[(size_t)i];
    return APKG_OK;
}
void apkg_snapshot_free(apkg_snapshot *s) {
    size_t i;
    if (!s)
        return;
    if (s->core) {
        ak_state_release(s->core);
        free(s->diagnostic);
        free(s);
        return;
    }
    for (i = 0; i < s->nrows; i++) {
        if (s->rows) {
            free((void *)s->rows[i].authority.value.data);
            free((void *)s->rows[i].name.value.data);
            free((void *)s->rows[i].version.value.data);
            free((void *)s->rows[i].target.value.data);
        }
        if (s->records)
            free(s->records[i]);
    }
    free(s->rows);
    free(s->records);
    free(s->raw);
    free(s->policy);
    free(s->target);
    free(s->diagnostic);
    free(s->channel_heads);
    free(s->sources_field);
    free(s->qualification_records);
    free(s);
}
