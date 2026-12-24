/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper and Tomasz Staniak
 *
 * Where apkg keeps a root's data: the one place every path to a journal,
 * retained history, local source state, identity record, default store or
 * PkgManager cache is made. docs/fusion/layout.md describes the layout and
 * how a root is identified; this file is its only implementation. */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "pkg_fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MARKER "apkg-layout-2\n"
#define BINDING "apkg-root-binding-1\n"
#define STATE_MAX (64u * 1024u * 1024u)
#define BINDINGS_MAX 4096u

static int same_rel(const char *a, const char *b) {
#ifdef __AROS__
    return !strcasecmp(a, b);
#else
    return !strcmp(a, b);
#endif
}

static int file_is(const char *path, const char *text) {
    unsigned char *b = NULL;
    size_t n = 0;
    int r = 0;
    if (ak_read(path, &b, &n, 4096) == 0)
        /* Empty: made by an engine that stopped before it wrote the text. */
        r = !n ? 0 : n == strlen(text) && !memcmp(b, text, n) ? 1 : -1;
    else if (errno == ENOMEM)
        r = -2;
    else if (errno != ENOENT)
        r = -1;
    free(b);
    return r;
}

/* 1 when DIR/.apkg is a layout-2 home, 0 when not, -1 on a damaged marker,
 * -2 without memory. */
static int is_home(const char *dir) {
    char meta[AK_PATH], marker[AK_PATH];
    if (ak_path(meta, dir, ".apkg") || ak_path(marker, meta, "layout"))
        return 0;
    return file_is(marker, MARKER);
}

#ifdef __AROS__
static int volume_top(const char *root, char out[AK_PATH]) {
    const char *colon = strchr(root, ':');
    if (!colon || (size_t)(colon - root) + 2 > AK_PATH)
        return -1;
    memcpy(out, root, (size_t)(colon - root) + 1);
    out[colon - root + 1] = 0;
    return 0;
}
#endif

static apkg_status find_anchor(const char *root, char anchor[AK_PATH]) {
    char fallback[AK_PATH];
    int h;
    if (strlen(root) >= AK_PATH)
        return APKG_LIMIT;
#ifdef __AROS__
    char at[AK_PATH], up[AK_PATH];
    if (volume_top(root, fallback))
        return APKG_UNSUPPORTED;
    strcpy(at, root);
    for (;;) {
        h = is_home(at);
        if (h < 0)
            return h == -2 ? APKG_NOMEM : APKG_INTEGRITY;
        if (h) {
            strcpy(anchor, at);
            return APKG_OK;
        }
        if (!strcmp(at, fallback) || ak_parent(at, up) || !strcmp(up, at))
            break;
        strcpy(at, up);
    }
#else
    h = is_home(root);
    if (h < 0)
        return h == -2 ? APKG_NOMEM : APKG_INTEGRITY;
    if (h) {
        strcpy(anchor, root);
        return APKG_OK;
    }
    if (ak_parent(root, fallback))
        return APKG_UNSUPPORTED;
    h = is_home(fallback);
    if (h < 0)
        return h == -2 ? APKG_NOMEM : APKG_INTEGRITY;
#endif
    strcpy(anchor, fallback);
    return APKG_OK;
}

static int relative(const char *anchor, const char *root, char out[AK_PATH]) {
    size_t n = strlen(anchor);
    if (!strcmp(anchor, root)) {
        out[0] = 0;
        return 0;
    }
#ifdef __AROS__
    if (strncasecmp(root, anchor, n))
        return -1;
#else
    if (strncmp(root, anchor, n))
        return -1;
#endif
    root += n;
    if (n && anchor[n - 1] != ':' && anchor[n - 1] != '/') {
        if (*root != '/')
            return -1;
        root++;
    }
    if (!*root || strlen(root) >= AK_PATH)
        return -1;
    strcpy(out, root);
    return 0;
}

/* The binding of DATA: 1 and its path below the anchor, 0 without one. */
static int binding_read(const char *data, char rel[AK_PATH]) {
    char path[AK_PATH];
    unsigned char *b = NULL;
    size_t n = 0, head = strlen(BINDING);
    if (ak_path(path, data, "root"))
        return 0;
    if (ak_read(path, &b, &n, AK_PATH + 64))
        return errno == ENOMEM ? -2 : 0;
    if (n < head + 1 || memcmp(b, BINDING, head) || b[n - 1] != '\n' ||
        memchr(b + head, 0, n - head) || n - head - 1 >= AK_PATH) {
        free(b);
        return 0;
    }
    memcpy(rel, b + head, n - head - 1);
    rel[n - head - 1] = 0;
    free(b);
    return !strchr(rel, '\n');
}

static int binding_write(const char *data, const char *rel) {
    char path[AK_PATH], next[AK_PATH], text[AK_PATH + 64];
    int n = snprintf(text, sizeof text, "%s%s\n", BINDING, rel);
    if (n < 0 || (size_t)n >= sizeof text || ak_path(path, data, "root") ||
        ak_path(next, data, "root.new"))
        return -1;
    unlink(next);
    if (ak_write(next, text, (size_t)n, 1) || rename(next, path))
        return -1;
    return ak_sync_dir(data);
}

static int id_ok(const char *s) {
    size_t i;
    for (i = 0; s[i]; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return i == 32;
}

/* The one drawer in HOME/roots bound to REL: 1 and its id, 0 for none,
 * -1 when more than one is (refused: which one is this root's?), -2 without
 * memory, -3 when the home cannot be read. */
static int bound_to(const char *home, const char *rel, char id[33]) {
    char roots[AK_PATH], data[AK_PATH], seen[AK_PATH];
    DIR *d;
    struct dirent *e;
    size_t count = 0;
    int found = 0;
    if (ak_path(roots, home, "roots"))
        return 0;
    d = opendir(roots);
    if (!d)
        return errno == ENOENT || errno == ENOTDIR ? 0 : errno == ENOMEM ? -2 : -3;
    while ((e = readdir(d)) != NULL) {
        int got;
        if (!id_ok(e->d_name) || ++count > BINDINGS_MAX)
            continue;
        if (ak_path(data, roots, e->d_name))
            continue;
        got = binding_read(data, seen);
        if (got == -2) {
            found = -2;
            break;
        }
        if (!got || !same_rel(seen, rel))
            continue;
        if (found) {
            found = -1;
            break;
        }
        strcpy(id, e->d_name);
        found = 1;
    }
    closedir(d);
    return found;
}

/* The identity and layout a state names: 2 for layout 2, 1 for the earlier
 * layout, 0 for a layout this engine does not know; -1 unreadable. */
static int state_facts(const char *root, char id[33]) {
    char meta[AK_PATH], path[AK_PATH], layout[8] = "";
    unsigned char *raw = NULL;
    size_t n = 0;
    ak_json j = {0};
    int body, at, r = -1;
    if (ak_path(meta, root, ".apkg") || ak_path(path, meta, "state"))
        return -1;
    if (ak_read(path, &raw, &n, STATE_MAX))
        return errno == ENOENT ? -2 : errno == ENOMEM ? -3 : errno == EIO ? -4 : -1;
    ak_state_core *known = ak_state_known(raw, n);
    if (known) {
        r = known->layout;
        ak_tohex(known->root_id, 16, id);
        ak_state_release(known);
        free(raw);
        return r;
    }
    {
        int parsed = ak_json_parse(raw, n, &j);
        if (parsed == -2) {
            free(raw);
            return -3;
        }
        if (parsed)
            body = -1;
        else
            body = ak_member(&j, 0, "body");
    }
    if (body >= 0 &&
        !ak_string(&j, ak_member(&j, body, "root_id"), id, 33) && id_ok(id)) {
        at = ak_member(&j, body, "layout");
        if (at < 0)
            r = 1;
        else if (!ak_string(&j, at, layout, sizeof layout))
            r = !strcmp(layout, "2") ? 2 : 0;
    }
    ak_json_free(&j);
    free(raw);
    return r;
}

static int legacy_beside(const char *root) {
    static const char *const kinds[] = {".apkg-transaction", ".apkg-sources",
                                        ".apkg-objects", ".apkg-archives",
                                        ".apkg-identity"};
    char path[AK_PATH];
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++)
        if (snprintf(path, sizeof path, "%s%s", root, kinds[i]) < AK_PATH &&
            ak_exists(path) == 1)
            return 1;
    return 0;
}

/* One spelling for every way of naming a root (an assign, another case, a
 * volume name): the physical path; for a root not made yet, its parent's
 * physical path and its own name. */
static int canonical_root(const char *root, char out[AK_PATH]) {
    char parent[AK_PATH], real[AK_PATH];
    const char *leaf;
    if (pkg_fs_canonical_dir(root, out, AK_PATH) == 0)
        return 0;
    if (ak_parent(root, parent) || pkg_fs_canonical_dir(parent, real, sizeof real))
        return -1;
    leaf = strrchr(root, '/');
    if (!leaf)
        leaf = strrchr(root, ':');
    leaf = leaf ? leaf + 1 : root;
    if (!*leaf)
        return -1;
    return ak_path(out, real, leaf);
}

apkg_status ak_layout_resolve(const char *given, ak_layout *L) {
    char id[33] = "", root[AK_PATH];
    apkg_status code;
    int facts;
    memset(L, 0, sizeof *L);
    if (!given || strlen(given) >= AK_PATH)
        return APKG_INVALID;
    if (canonical_root(given, root))
        strcpy(root, given);
    strcpy(L->root, root);
    facts = state_facts(root, id);
    if (facts == -3)
        return APKG_NOMEM;
    if (facts == -4)
        return APKG_IO;
    if (facts == 1) {
        L->version = 1;
        L->state = 1;
        strcpy(L->id, id);
        return APKG_OK;
    }
    if (facts == 0)
        return APKG_UNSUPPORTED;
    code = find_anchor(root, L->anchor);
    if (code)
        return code;
    if (ak_path(L->home, L->anchor, ".apkg") || relative(L->anchor, root, L->rel))
        return APKG_UNSUPPORTED;
    L->version = 2;
    if (facts == 2) {
        char roots[AK_PATH], seen[AK_PATH], other[33];
        int found;
        L->state = 1;
        strcpy(L->id, id);
        if (ak_path(roots, L->home, "roots") || ak_path(L->data, roots, id))
            return APKG_LIMIT;
        if (ak_exists(L->data) == 1) {
            int got = binding_read(L->data, seen);
            if (got == -2)
                return APKG_NOMEM;
            if (got > 0 && !same_rel(seen, L->rel)) {
                /* Bound elsewhere: a copy when that path still holds this
                 * identity, else this root was moved. */
                char there[AK_PATH], theirs[33];
                int ok = 1;
                if (*seen)
                    ok = ak_path(there, L->anchor, seen) == 0;
                else
                    strcpy(there, L->anchor);
                int theirs_facts = ok ? state_facts(there, theirs) : -1;
                if (theirs_facts == -3)
                    return APKG_NOMEM;
                if (theirs_facts == 2 && !strcmp(theirs, id)) {
                    /* A copy: the drawer is its original's. A drawer of
                     * the copy's own (made for its renewal) is the one its
                     * paths name; changes stay refused until the renewal
                     * has given the copy that identity. */
                    L->copy = 1;
                    found = bound_to(L->home, L->rel, other);
                    if (found < -1)
                        return found == -2 ? APKG_NOMEM : APKG_IO;
                    if (found == 1) {
                        if (ak_path(L->data, roots, other))
                            return APKG_LIMIT;
                        L->own = 1;
                    }
                } else
                    L->moved = 1;
            }
        } else if ((found = bound_to(L->home, L->rel, other)) < -1) {
            return found == -2 ? APKG_NOMEM : APKG_IO;
        } else if (found == 1 && strcmp(other, id)) {
            /* A renewal stopped between its state and its drawer. */
            if (ak_path(L->adopt, roots, other))
                return APKG_LIMIT;
        }
        return APKG_OK;
    }
    /* No readable state: an absent root, an interrupted initialization,
     * damage, or a root of the earlier layout without its state. */
    L->state = facts == -2 ? 0 : -1;
    if (legacy_beside(root)) {
        L->version = 1;
        return APKG_OK;
    }
    switch (bound_to(L->home, L->rel, id)) {
    case -2:
        return APKG_NOMEM;
    case -3:
        return APKG_IO;
    case 1: {
        char roots[AK_PATH];
        strcpy(L->id, id);
        if (ak_path(roots, L->home, "roots") || ak_path(L->data, roots, id))
            return APKG_LIMIT;
        break;
    }
    case -1:
        return APKG_CONFLICT;
    default:
        break;
    }
    return APKG_OK;
}

int ak_layout_path(const ak_layout *L, const char *leaf, char out[AK_PATH]) {
    if (L->version == 1) {
        if (!strcmp(leaf, "pkgmanager"))
            return snprintf(out, AK_PATH, "%s.pkgmanager", L->root) >= AK_PATH ? -1 : 0;
        if (!strncmp(leaf, "prepare.", 8))
            return snprintf(out, AK_PATH, "%s.apkg-%s", L->root, leaf) >= AK_PATH ? -1 : 0;
        return snprintf(out, AK_PATH, "%s.apkg-%s", L->root, leaf) >= AK_PATH ? -1 : 0;
    }
    if (*L->adopt)
        return ak_path(out, L->adopt, leaf);
    if (!*L->data)
        return -1;
    return ak_path(out, L->data, leaf);
}

int ak_layout_history(const ak_layout *L, char dir[AK_PATH], char prefix[AK_PATH]) {
    if (L->version == 1) {
        const char *leaf = strrchr(L->root, '/');
        if (!leaf)
            leaf = strrchr(L->root, ':');
        leaf = leaf ? leaf + 1 : L->root;
        return ak_parent(L->root, dir) ||
               snprintf(prefix, AK_PATH, "%s.apkg-history.", leaf) >= AK_PATH ? -1 : 0;
    }
    prefix[0] = 0;
    return ak_layout_path(L, "history", dir);
}

/* The full path every retained transaction of the root begins with. */
int ak_layout_history_prefix(const ak_layout *L, char out[AK_PATH]) {
    char dir[AK_PATH], prefix[AK_PATH], canonical[AK_PATH];
    if (L->version == 1)
        return snprintf(out, AK_PATH, "%s.apkg-history.", L->root) >= AK_PATH ? -1 : 0;
    if (ak_layout_history(L, dir, prefix) ||
        pkg_fs_canonical_dir(dir, canonical, sizeof canonical))
        return -1;
    return snprintf(out, AK_PATH, "%s/", canonical) >= AK_PATH ? -1 : 0;
}
int ak_layout_history_entry(const ak_layout *L, const char *id, char out[AK_PATH]) {
    char dir[AK_PATH], prefix[AK_PATH];
    if (ak_layout_history(L, dir, prefix))
        return -1;
    if (L->version == 1)
        return snprintf(out, AK_PATH, "%s.apkg-history.%s", L->root, id) >= AK_PATH ? -1 : 0;
    return snprintf(out, AK_PATH, "%s/%s", dir, id) >= AK_PATH ? -1 : 0;
}

static int make(const char *dir) {
    if (mkdir(dir, 0755) == 0)
        return 1;
    return errno == EEXIST ? 0 : -1;
}

apkg_status ak_layout_ensure(ak_layout *L, const char *id) {
    char roots[AK_PATH], marker[AK_PATH], history[AK_PATH], bound[AK_PATH];
    int made;
    if (L->version == 1)
        return APKG_OK;
    if (id && !id_ok(id))
        return APKG_INVALID;
    {
        /* A new identity (root-renew): the drawer keeps the journal and
         * follows the identity once the renewal is committed (changes.inc;
         * a later change takes it up if that was cut off). A copy uses the
         * drawer of its own its renewal made (ak_layout_fork), or, without
         * one, starts an empty one: the drawer it shares is its original's.
         * Callers refuse other changes to a copy (execute.c journal_home). */
        int renewing = id && *L->id && strcmp(id, L->id);
        if (L->copy && !L->own) {
            char roots[AK_PATH];
            if (!renewing)
                return APKG_CONFLICT;
            strcpy(L->id, id);
            if (ak_path(roots, L->home, "roots") || ak_path(L->data, roots, id))
                return APKG_LIMIT;
        } else if (renewing)
            id = NULL;
        L->copy = 0;
    }
    if (id && !*L->id)
        strcpy(L->id, id);
    if (!*L->id)
        return APKG_INVALID;
    if (ak_path(roots, L->home, "roots") || ak_path(marker, L->home, "layout"))
        return APKG_LIMIT;
    /* A copy's own drawer (ak_layout_fork) is named by its binding, not by
     * the identity in its state, which is still its original's. */
    if (!L->own && ak_path(L->data, roots, L->id))
        return APKG_LIMIT;
    made = make(L->home);
    if (made < 0)
        return APKG_IO;
    switch (file_is(marker, MARKER)) {
    case 1:
        break;
    case -2:
        return APKG_NOMEM;
    case 0: {
        /* Whole or not at all: a marker cut off halfway would have every
         * later command refuse the drawer as damaged. */
        char next[AK_PATH];
        if (ak_path(next, L->home, "layout.new"))
            return APKG_LIMIT;
        unlink(next);
        if (ak_write(next, MARKER, strlen(MARKER), 1))
            return APKG_IO;
        unlink(marker);
        if (rename(next, marker))
            return APKG_IO;
        if (file_is(marker, MARKER) != 1)
            return APKG_INTEGRITY;
        break;
    }
    default:
        return APKG_INTEGRITY;
    }
    if (make(roots) < 0)
        return APKG_IO;
    if (*L->adopt) {
        if (ak_publish(L->adopt, L->data))
            return APKG_IO;
        L->adopt[0] = 0;
        L->moved = 1;
    } else if ((made = make(L->data)) < 0) {
        return APKG_IO;
    } else if (made) {
        L->moved = 1;
    }
    if (L->moved || binding_read(L->data, bound) == 0) {
        if (binding_write(L->data, L->rel))
            return APKG_IO;
        L->moved = 0;
    }
    if (ak_path(history, L->data, "history") || make(history) < 0 ||
        ak_sync_dir(roots) || ak_sync_dir(L->home))
        return APKG_IO;
    return APKG_OK;
}

/* errno for a status, so that callers of the int functions below can
 * report NOMEM and IO for what they are. */
static int fail_errno(apkg_status code) {
    errno = code == APKG_NOMEM ? ENOMEM : code == APKG_IO ? EIO
          : code == APKG_LIMIT ? ENAMETOOLONG : code == APKG_CONFLICT ? EEXIST : EINVAL;
    return -1;
}
int ak_root_data_path(const char *root, const char *leaf, char out[AK_PATH],
                      int create) {
    ak_layout L;
    apkg_status code = ak_layout_resolve(root, &L);
    if (code)
        return fail_errno(code);
    if (create && L.version == 2 && (code = ak_layout_ensure(&L, NULL)))
        return fail_errno(code);
    if (ak_layout_path(&L, leaf, out))
        return fail_errno(APKG_INVALID);
    return 0;
}
/* The status an int function of this file failed with, from errno. */
apkg_status ak_layout_errno_status(apkg_status otherwise) {
    return errno == ENOMEM ? APKG_NOMEM : errno == EIO ? APKG_IO
         : errno == EEXIST ? APKG_CONFLICT : otherwise;
}

/* Whether ROOT/.apkg without a state is a home holding only other roots'
 * data (1), a home with this root's data (2: pending when it holds a
 * journal, else damaged), or not a home (0). */
int ak_layout_anchor_state(const char *root, int *journal) {
    ak_layout L;
    char path[AK_PATH];
    *journal = 0;
    if (is_home(root) != 1 || ak_layout_resolve(root, &L) || L.version != 2)
        return 0;
    if (!*L.id)
        return 1;
    *journal = ak_layout_path(&L, "transaction", path) == 0 && ak_exists(path) == 1;
    return 2;
}

/* A client's own data drawer for a root (PkgManager's cache): with the
 * root's other data, in its home, or beside it in the earlier layout. */
apkg_status apkg_client_root_data(const char *root, const char *leaf, int create,
                                  char *out, size_t size) {
    char path[AK_PATH];
    if (!root || !leaf || !out || !size || strcmp(leaf, "pkgmanager"))
        return APKG_INVALID;
    out[0] = 0;
    if (ak_root_data_path(root, leaf, path, create))
        return APKG_NOT_FOUND;
    if (strlen(path) >= size)
        return APKG_LIMIT;
    if (create && mkdir(path, 0755) && errno != EEXIST)
        return APKG_IO;
    strcpy(out, path);
    return APKG_OK;
}

/* Drafts of journals left by a process that died while preparing
 * (prepare.<op> in the root's own data drawer). Called with the mutation
 * lock held: a live preparation holds that lock, so every draft seen then
 * is an orphan. Only layout-2 drawers; the earlier layout's siblings are
 * left as they are. */
int ak_layout_drafts_prune(const char *root, uint64_t *count) {
    ak_layout L;
    DIR *d;
    struct dirent *e;
    char path[AK_PATH];
    int r = 0;
    *count = 0;
    if (ak_layout_resolve(root, &L) || L.version != 2 || !*L.data || *L.adopt)
        return 0;
    d = opendir(L.data);
    if (!d)
        return errno == ENOENT ? 0 : -1;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "prepare.", 8) || !id_ok(e->d_name + 8))
            continue;
        if (ak_path(path, L.data, e->d_name) || ak_remove_tree(path)) {
            r = -1;
            break;
        }
        (*count)++;
    }
    closedir(d);
    if (!r && *count)
        r = ak_sync_dir(L.data);
    return r;
}

static apkg_status copy_tree(const char *from, const char *to) {
    DIR *d;
    struct dirent *e;
    apkg_status code = APKG_OK;
    if (mkdir(to, 0755) && errno != EEXIST)
        return APKG_IO;
    d = opendir(from);
    if (!d)
        return errno == ENOMEM ? APKG_NOMEM : APKG_IO;
    while (!code && (e = readdir(d)) != NULL) {
        char a[AK_PATH], b[AK_PATH];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (ak_path(a, from, e->d_name) || ak_path(b, to, e->d_name)) {
            code = APKG_LIMIT;
            break;
        }
        if (pkg_fs_lstat(a, &st)) {
            code = APKG_IO;
        } else if (S_ISDIR(st.st_mode)) {
            code = copy_tree(a, b);
        } else if (S_ISREG(st.st_mode)) {
            unsigned char *bytes = NULL;
            size_t n = 0;
            if (ak_read(a, &bytes, &n, (size_t)st.st_size + 1))
                code = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
            else if (ak_write(b, bytes, n, 1))
                code = APKG_IO;
            free(bytes);
        }
    }
    closedir(d);
    return code;
}

/* A copy of another root on the same volume, before its renewal: a drawer
 * of its own with what the original's holds (sources, stores and history,
 * as a copy of a root with its data beside it had), so that the renewal is
 * planned and made on the copy's own data. No journal, draft or identity
 * record is taken over. */
apkg_status ak_layout_fork(ak_layout *L) {
    char roots[AK_PATH], data[AK_PATH], hex[33];
    unsigned char random[16];
    static const char *const kinds[] = {"sources", "objects", "archives", "history"};
    apkg_status code;
    if (L->version != 2 || !L->copy || L->own)
        return APKG_OK;
    if (pkg_fs_random(random, 16))
        return APKG_IO;
    ak_tohex(random, 16, hex);
    if (ak_path(roots, L->home, "roots") || ak_path(data, roots, hex))
        return APKG_LIMIT;
    if (mkdir(data, 0755))
        return APKG_IO;
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        char a[AK_PATH], b[AK_PATH];
        if (ak_path(a, L->data, kinds[i]) || ak_path(b, data, kinds[i]))
            return APKG_LIMIT;
        if (ak_exists(a) == 1 && (code = copy_tree(a, b)))
            return code;
    }
    if (binding_write(data, L->rel) || ak_sync_dir(roots))
        return APKG_IO;
    strcpy(L->data, data);
    L->own = 1;
    return APKG_OK;
}
