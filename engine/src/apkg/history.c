/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 *
 * The way back of one application, and how much history a root keeps.
 *
 * Every change of a root leaves its transaction in the retained history
 * (layout.c) with the root's record before and after it. The return point of
 * an installed application is the latest of those transactions that put its
 * present version in the place of another one. Rolling the application back
 * is a new plan: its earlier record takes the place of the present one and
 * everything else stays, so what other applications did since then is not
 * touched. It is checked, journaled and recovered as every other plan, and
 * is itself the next return point: rolling back again brings the newer
 * version back. No format of a root, a plan or a journal is new here.
 *
 * What nothing can go back to any more is dead weight: ak_history_prune
 * removes it. The latest package transaction stays complete, for
 * apkg_plan_rollback_last; of a return point only the records stay, its
 * files being objects of the store. */
#include "apkg.h"
#include "internal.h"
#include "pkg_fs.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* As rollback-last examines at most. */
#define HISTORY_ENTRIES 100000u
#define HISTORY_CANDIDATES 4096u

typedef struct {
    uint64_t generation; /* 0: none */
    char *path, *record, *version;
} point;
typedef struct {
    char *path, id[33];
    int packages; /* it changed what is installed */
    int system;   /* it changed a system package: never rolled back */
    uint64_t generation;
} transaction;
typedef struct {
    point *points; /* one for each installed row of the snapshot */
    size_t rows;
    transaction *all;
    size_t count, capacity, latest; /* latest: index in all, or count */
} history;

static void history_free(history *h) {
    for (size_t i = 0; h->points && i < h->rows; i++) {
        free(h->points[i].path);
        free(h->points[i].record);
        free(h->points[i].version);
    }
    for (size_t i = 0; i < h->count; i++)
        free(h->all[i].path);
    free(h->points);
    free(h->all);
    memset(h, 0, sizeof *h);
}
static int installed_of(const ak_json *j) {
    return ak_member(j, ak_member(j, 0, "body"), "installed");
}
static int entry_body(const ak_json *j, int entry) {
    return ak_member(j, ak_member(j, entry, "descriptor"), "body");
}
static int entry_find(const ak_json *j, int rows, const char *name) {
    if (rows < 0)
        return -1;
    for (size_t r = (size_t)rows + 1; r < j->tokens[rows].next; r = j->tokens[r].next)
        if (ak_equal(j, ak_member(j, entry_body(j, (int)r), "name"), name))
            return (int)r;
    return -1;
}
static int same_text(const ak_json *a, int x, const ak_json *b, int y) {
    if (x < 0 || y < 0)
        return x < 0 && y < 0;
    size_t n = a->tokens[x].end - a->tokens[x].start;
    return n == b->tokens[y].end - b->tokens[y].start &&
           !memcmp(a->text + a->tokens[x].start, b->text + b->tokens[y].start, n);
}
/* The same release: what is signed and the signature. Why it is installed
 * and how it was taken over may differ. */
static int same_release(const ak_json *a, int x, const ak_json *b, int y) {
    return same_text(a, ak_member(a, x, "descriptor"), b, ak_member(b, y, "descriptor")) &&
           same_text(a, ak_member(a, x, "signature"), b, ak_member(b, y, "signature"));
}
/* A state of this root: its generation and package generation. 1 when it is
 * one, 0 when not, -2 without memory. */
static int state_read(const char *dir, const char *leaf, size_t max, const ak_lineage *lineage,
                      unsigned char **raw, ak_json *j, uint64_t *generation, uint64_t *packages) {
    char file[AK_PATH], id[33];
    size_t n = 0;
    errno = 0;
    if (ak_path(file, dir, leaf) || ak_read(file, raw, &n, max))
        return errno == ENOMEM ? -2 : 0;
    int parsed = ak_json_parse((const char *)*raw, n, j);
    if (parsed)
        return parsed == -2 ? -2 : 0;
    int body = ak_member(j, 0, "body"), pg = ak_member(j, body, "package_generation");
    if (!ak_object(j, "root") || ak_u64(j, ak_member(j, body, "generation"), generation) ||
        ak_string(j, ak_member(j, body, "root_id"), id, sizeof id) || !ak_lineage_has(lineage, id) ||
        installed_of(j) < 0)
        return 0;
    *packages = *generation;
    return pg < 0 || !ak_u64(j, pg, packages);
}
/* A package placed over the whole root: it has no way back. */
static int system_entry(const ak_json *j, int entry) {
    int placement = ak_member(j, entry, "placement");
    return placement >= 0 && ak_member(j, placement, "drawer") < 0;
}
/* Whether a system package of `a` is not in `b` as it is there. */
static int system_changed(const ak_json *a, int ra, const ak_json *b, int rb) {
    for (size_t r = (size_t)ra + 1; r < a->tokens[ra].next; r = a->tokens[r].next) {
        char name[256];
        if (!system_entry(a, (int)r) ||
            ak_string(a, ak_member(a, entry_body(a, (int)r), "name"), name, sizeof name))
            continue;
        int other = entry_find(b, rb, name);
        if (other < 0 || !same_text(a, (int)r, b, other))
            return 1;
    }
    return 0;
}
/* One retained transaction. `only` limits the return points to one name. */
static apkg_status examine(history *h, const apkg_snapshot *s, const ak_json *now, const char *path,
                           const char *id, size_t max, const ak_lineage *lineage, const char *only) {
    unsigned char *before = NULL, *after = NULL;
    ak_json old = {0}, next = {0};
    char file[AK_PATH];
    uint64_t og = 0, op = 0, ng = 0, np = 0;
    apkg_status code = APKG_OK;
    if (ak_path(file, path, "decision") || ak_exists(file) != 1)
        return APKG_OK;
    int a = state_read(path, "old-state", max, lineage, &before, &old, &og, &op);
    int b = a == 1 ? state_read(path, "new-state", max, lineage, &after, &next, &ng, &np) : a;
    if (a == -2 || b == -2) {
        code = APKG_NOMEM;
        goto done;
    }
    if (b != 1 || ng > s->view.generation.value)
        goto done; /* not this root's, or damaged: left as it is */
    if (h->count == h->capacity) {
        size_t grown = h->capacity ? h->capacity * 2 : 16;
        transaction *all = realloc(h->all, grown * sizeof *all);
        if (!all) {
            code = APKG_NOMEM;
            goto done;
        }
        h->all = all;
        h->capacity = grown;
    }
    transaction *t = &h->all[h->count];
    if (!(t->path = ak_copy(path, strlen(path)))) {
        code = APKG_NOMEM;
        goto done;
    }
    snprintf(t->id, sizeof t->id, "%s", id);
    t->packages = op != np;
    t->system = 0;
    t->generation = ng;
    h->count++;
    if (!t->packages)
        goto done;
    int olds = installed_of(&old), news = installed_of(&next), rows = installed_of(now);
    t->system = system_changed(&old, olds, &next, news) || system_changed(&next, news, &old, olds);
    size_t k = 0;
    for (size_t r = (size_t)rows + 1; r < now->tokens[rows].next && k < h->rows; r = now->tokens[r].next, k++) {
        const char *name = s->rows[k].name.value.data;
        point *p = &h->points[k];
        if ((only && strcmp(only, name)) || p->generation >= ng || system_entry(now, (int)r))
            continue;
        int was = entry_find(&old, olds, name), is = entry_find(&next, news, name);
        if (was < 0 || is < 0 || same_release(&old, was, &next, is) || !same_release(&next, is, now, (int)r))
            continue;
        char version[256];
        if (ak_string(&old, ak_member(&old, entry_body(&old, was), "version"), version, sizeof version))
            continue;
        char *record = ak_slice(&old, was), *where = ak_copy(path, strlen(path)),
             *said = ak_copy(version, strlen(version));
        if (!record || !where || !said) {
            free(record);
            free(where);
            free(said);
            code = APKG_NOMEM;
            goto done;
        }
        free(p->record);
        free(p->path);
        free(p->version);
        p->record = record;
        p->path = where;
        p->version = said;
        p->generation = ng;
    }
done:
    ak_json_free(&old);
    ak_json_free(&next);
    free(before);
    free(after);
    return code;
}
static apkg_status history_read(apkg_ctx *c, const apkg_snapshot *s, const char *only, history *h) {
    char parent[AK_PATH], prefix[AK_PATH], path[AK_PATH];
    ak_layout L;
    ak_lineage lineage = {0};
    ak_json now = {0};
    apkg_status code = ak_layout_resolve(c->root, &L);
    size_t seen = 0, candidates = 0;
    memset(h, 0, sizeof *h);
    if (code)
        return code;
    if (ak_layout_history(&L, parent, prefix))
        return APKG_UNSUPPORTED;
    h->rows = s->nrows;
    if (!(h->points = calloc(h->rows ? h->rows : 1, sizeof *h->points)))
        return APKG_NOMEM;
    DIR *directory = opendir(parent);
    if (!directory)
        return errno == ENOENT ? APKG_OK : APKG_IO;
    code = ak_lineage_read(c, s, &lineage);
    int parsed = code ? 0 : ak_json_parse(s->raw, s->view.source_record.size, &now);
    if (parsed)
        code = parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    size_t length = strlen(prefix);
    while (!code) {
        apkg_digest digest;
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (!entry) {
            code = errno ? APKG_IO : APKG_OK;
            break;
        }
        if (++seen > HISTORY_ENTRIES) {
            code = APKG_LIMIT;
            break;
        }
        if (strncmp(entry->d_name, prefix, length) || strlen(entry->d_name) != length + 32 ||
            ak_hex(entry->d_name + length, digest.bytes, 16))
            continue;
        if (++candidates > HISTORY_CANDIDATES)
            code = APKG_LIMIT;
        else if (!ak_path(path, parent, entry->d_name) && pkg_fs_path_is_link(path) == 0)
            code = examine(h, s, &now, path, entry->d_name + length, ak_object_limit(c), &lineage, only);
    }
    closedir(directory);
    ak_lineage_free(&lineage);
    ak_json_free(&now);
    h->latest = h->count;
    for (size_t i = 0; i < h->count; i++)
        if (h->all[i].packages && (h->latest == h->count || h->all[i].generation > h->all[h->latest].generation))
            h->latest = i;
    if (code)
        history_free(h);
    return code;
}

/* ---- rolling one application back ------------------------------------------- */

/* The transaction is the one its plan's digest covers, and the record comes
 * from the state that plan was made on. */
static apkg_status point_verify(apkg_ctx *c, const point *p) {
    static const char *const leaves[] = {"plan", "plan-sha", "old-state"};
    unsigned char *bytes[3] = {0};
    size_t size[3] = {0};
    char file[AK_PATH], sha[65], before[65];
    ak_json plan = {0};
    apkg_digest h;
    apkg_status code = APKG_OK;
    for (int i = 0; i < 3 && !code; i++) {
        errno = 0;
        if (ak_path(file, p->path, leaves[i]) || ak_read(file, &bytes[i], &size[i], ak_object_limit(c)))
            code = errno == ENOMEM ? APKG_NOMEM : APKG_INTEGRITY;
    }
    if (!code) {
        ak_hash(bytes[0], size[0], &h);
        ak_tohex(h.bytes, 32, sha);
        if (size[1] != 64 || memcmp(bytes[1], sha, 64))
            code = APKG_INTEGRITY;
    }
    if (!code) {
        int parsed = ak_json_parse((const char *)bytes[0], size[0], &plan);
        ak_hash(bytes[2], size[2], &h);
        ak_tohex(h.bytes, 32, sha);
        if (parsed == -2)
            code = APKG_NOMEM;
        else if (parsed || !ak_object(&plan, "plan") ||
                 ak_string(&plan, ak_member(&plan, ak_member(&plan, 0, "body"), "before"), before, sizeof before) ||
                 strcmp(before, sha))
            code = APKG_INTEGRITY;
    }
    ak_json_free(&plan);
    for (int i = 0; i < 3; i++)
        free(bytes[i]);
    return code;
}
static apkg_status row_of(const apkg_snapshot *s, apkg_text name, char wanted[256], size_t *row) {
    if (!name.data || !name.size || name.size >= 256 || memchr(name.data, 0, name.size))
        return APKG_INVALID;
    memcpy(wanted, name.data, name.size);
    wanted[name.size] = 0;
    if (!ak_valid_name(wanted))
        return APKG_INVALID;
    for (*row = 0; *row < s->nrows; (*row)++)
        if (!strcmp(s->rows[*row].name.value.data, wanted))
            return APKG_OK;
    return APKG_NOT_FOUND;
}
apkg_status apkg_rollback_version(apkg_ctx *c, const apkg_snapshot *s, apkg_text name, char *version,
                                  size_t size) {
    char wanted[256];
    size_t row;
    history h;
    if (!c || !s || !version || !size)
        return APKG_INVALID;
    version[0] = 0;
    apkg_status code = row_of(s, name, wanted, &row);
    if (!code)
        code = history_read(c, s, wanted, &h);
    if (code)
        return code;
    if (!h.points[row].generation) {
        const char *why;
        char kept[256];
        code = ak_legacy_previous(c, s, row, kept, NULL, &why);
        if (!code && strlen(kept) >= size)
            code = APKG_LIMIT;
        if (!code)
            strcpy(version, kept);
    } else if (strlen(h.points[row].version) >= size)
        code = APKG_LIMIT;
    else
        strcpy(version, h.points[row].version);
    history_free(&h);
    return code;
}
apkg_status apkg_plan_rollback_package(apkg_ctx *c, const apkg_snapshot *s, apkg_text name, apkg_plan **out,
                                       apkg_error **e) {
    char wanted[256];
    size_t row;
    history h;
    ak_buf entries = {0};
    apkg_package *old = NULL;
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!c || !s)
        return APKG_INVALID;
    if (c->mode != APKG_WRITE)
        return APKG_POLICY;
    if (s->view.state != APKG_ROOT_READY)
        return s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED : APKG_POLICY;
    if (!ak_same_snapshot(c, s))
        return APKG_STALE;
    apkg_status code = row_of(s, name, wanted, &row);
    if (code == APKG_NOT_FOUND)
        return ak_fail(e, code, "the package is not installed", wanted);
    if (!code)
        code = history_read(c, s, wanted, &h);
    if (code)
        return code;
    point *p = &h.points[row];
    if (!p->generation) {
        const char *why = NULL;
        char version[256];
        ak_json entry = {0};
        int system = !ak_json_parse(s->records[row], strlen(s->records[row]), &entry) && system_entry(&entry, 0);
        ak_json_free(&entry);
        code = system ? APKG_UNSUPPORTED : ak_legacy_previous(c, s, row, version, &p->record, &why);
        if (code) {
            history_free(&h);
            return ak_fail(e, code, system ? "changes to a system package cannot be rolled back"
                           : why ? why : "no upgrade of this package is recorded, or its record is gone", wanted);
        }
    } else
        code = point_verify(c, p);
    if (code == APKG_INTEGRITY)
        ak_fail(e, code, "the record of the earlier version is damaged", p->path);
    if (!code) {
        code = ak_verified_entry(c, NULL, p->record, &old);
        if (code == APKG_TRUST || code == APKG_POLICY)
            ak_fail(e, code, "the earlier version is not signed by a key this system trusts now", wanted);
    }
    if (!code) {
        code = ak_package_payload_check(c, old);
        if (code == APKG_NOT_FOUND)
            ak_fail(e, code, "the files of the earlier version are no longer kept", wanted);
    }
    if (!code) {
        entries.max = ak_object_limit(c);
        ak_buf_add(&entries, "[");
        for (size_t i = 0; i < s->nrows; i++)
            ak_buf_add(&entries, "%s%s", i ? "," : "", i == row ? p->record : s->records[i]);
        ak_buf_add(&entries, "]");
        code = entries.bad ? (apkg_status)entries.bad
                           : ak_plan_records(c, s, entries.data, APKG_PLAN_ROLLBACK, wanted, out, e);
        if (!code)
            (*out)->one = 1;
    }
    free(entries.data);
    apkg_package_free(old);
    history_free(&h);
    return code;
}

/* ---- what is kept ------------------------------------------------------------ */

/* Renamed before it is taken apart, so that a cut never leaves a transaction
 * that is only partly there: what remains then is a draft, which the next
 * prune removes. */
static apkg_status drop(const ak_layout *L, const transaction *t) {
    char leaf[48], away[AK_PATH];
    if (L->version != 2)
        return ak_remove_tree(t->path) ? APKG_IO : APKG_OK;
    snprintf(leaf, sizeof leaf, "prepare.%s", t->id);
    if (ak_layout_path(L, leaf, away))
        return APKG_LIMIT;
    return ak_publish(t->path, away) || ak_remove_tree(away) ? APKG_IO : APKG_OK;
}
/* The drawers a transaction replaced (old-N): only the latest one needs
 * them. */
static apkg_status drop_images(const char *path) {
    char file[AK_PATH], leaf[32];
    for (unsigned i = 0;; i++) {
        snprintf(leaf, sizeof leaf, "old-%u", i);
        if (ak_path(file, path, leaf))
            return APKG_LIMIT;
        int there = ak_exists(file);
        if (there != 1)
            return there ? APKG_IO : APKG_OK;
        if (ak_remove_tree(file))
            return APKG_IO;
    }
}
apkg_status ak_history_prune(apkg_ctx *c, const apkg_snapshot *s, int everything, ak_history_keep_fn keep,
                             void *user) {
    history h;
    ak_layout L;
    char held[AK_PATH];
    apkg_status failed = APKG_OK, code = ak_layout_resolve(c->root, &L);
    if (code)
        return code;
    code = history_read(c, s, NULL, &h);
    if (code)
        return code;
    for (size_t i = 0; i < h.count; i++) {
        const transaction *t = &h.all[i];
        int point_of = 0;
        apkg_status one;
        if (!t->packages)
            continue; /* a policy, a source, an identity: small, and the
                       * lineage of the root is read from them */
        for (size_t k = 0; k < h.rows && !point_of; k++)
            point_of = h.points[k].path && !strcmp(h.points[k].path, t->path);
        if (!everything && i == h.latest)
            continue;
        /* On AROS a program started from a package keeps its drawer through
         * the upgrade that moved it here: such a transaction waits for a
         * later prune. */
        if (ak_held(t->path, held, sizeof held))
            continue;
        one = everything || !point_of ? drop(&L, t) : drop_images(t->path);
        /* One that refuses does not keep the others; the first failure is
         * the answer. */
        if (one && !failed)
            failed = one;
    }
    if (!everything) {
        for (size_t k = 0; k < h.rows && !code; k++)
            if (h.points[k].record)
                code = keep(user, h.points[k].record);
        if (!code && h.latest < h.count && !h.all[h.latest].system) {
            char file[AK_PATH];
            unsigned char *raw = NULL;
            size_t n = 0;
            errno = 0;
            if (ak_path(file, h.all[h.latest].path, "old-state") || ak_read(file, &raw, &n, ak_object_limit(c)))
                code = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
            else
                code = keep(user, (const char *)raw);
            free(raw);
        }
    }
    history_free(&h);
    return code ? code : failed;
}
