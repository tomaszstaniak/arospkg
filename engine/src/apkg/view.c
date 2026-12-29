/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * arospkg 0.8's library calls over the engine (view.h). What only reads
 * works on the texts of ak_day with 0.8's own code; what changes a root is
 * one transaction of the engine. */
#include "view.h"
#include "internal.h"
#include "pkg_target.h"
#define INDEX_LIMIT (16u * 1024u * 1024u)
#include "../../components/arospkg/src/libpkg/app.h"
#include "../../components/arospkg/src/libpkg/entries.h"
#include "../../components/arospkg/src/libpkg/internal.h"
#include "../../components/arospkg/src/libpkg/listing.h"
#include "../../components/arospkg/src/libpkg/news.h"
#include "../../components/arospkg/src/libpkg/relations.h"
#include "../../components/arospkg/src/libpkg/sha256.h"
#include "../../components/arospkg/src/libpkg/updates.h"
#include "../../components/arospkg/src/libpkg/upgrade.h"
#include "../../components/arospkg/src/libpkg/util.h"
#include "../../components/arospkg/src/libpkg/verify.h"
#include "../../components/arospkg/src/pkgmanager/pm_plan.h"
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __AROS__
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/workbench.h>
#endif

typedef struct {
    struct pkg_ctx c; /* first: the front end's pkg_ctx is this */
    ak_day day;
    int pending_root;  /* an operation of the engine did not finish */
    char *file;        /* a catalogue the user named */
    char file_name[PKG_MAXPATH];
    size_t file_size;
    view_more more;
    void *more_user;
    /* Places (places.c): the main drawer's view holds one of each place that
     * is here, and the names in those that are away. */
    pkg_ctx **others;
    size_t nothers;
    char *places;      /* apkg_client_places */
    int partial;       /* the catalogue was not read yet */
    int fresh;         /* a place that apkg has not made yet */
    pkg_ctx *dest;     /* where the plan made last installs */
    pkg_ctx *last;     /* the view the last change was made in */
    char where_why[160];
    ak_archives archives;
    int archives_read;
} view;
#define V(c) ((view *)(c))
static int same_id(const char *, const char *);
static const char *recorded(pkg_ctx *, const char *id, size_t *len);
static void icon_known(pkg_ctx *, const char *id, char state[24], char want[65]);
static pkg_ctx *at(pkg_ctx *, const char *id);
static pkg_status away(pkg_ctx *, const char *id, pkg_err *);

/* ---- this program -------------------------------------------------------- */

#ifndef PKG_ABI
#define PKG_ABI ""
#endif
static char target_arch[16], target_abi[8];
static const char *abi_forced;
static int abi_all, verbose_on;
const char *pkg_abi(void) { return *target_abi ? target_abi : PKG_ABI; }
const char *pkg_arch(void) { return target_arch; }
void pkg_set_abi_override(const char *a) { abi_forced = a; }
const char *pkg_abi_override(void) { return abi_forced; }
void pkg_set_abi_show_all(int v) { abi_all = v; }
int pkg_abi_show_all(void) { return abi_all; }
void pkg_set_verbose(int v) { verbose_on = v; }
int pkg_verbose(void) { return verbose_on; }
static const char *my_abi(void) { return abi_forced && *abi_forced ? abi_forced : pkg_abi(); }
static void take_target(const char *target) {
    struct pkg_target t;
    char why[160];
    target_arch[0] = target_abi[0] = 0;
    if (pkg_target_parse(target, &t, why, sizeof why))
        return;
    snprintf(target_arch, sizeof target_arch, "%s", t.cpu);
    snprintf(target_abi, sizeof target_abi, "%s", t.abi);
}
int pkg_self_sha256(char out[65]) {
    strcpy(out, "unknown");
#ifdef __AROS__
    char name[512], here[520];
    if (!GetProgramName((STRPTR)name, sizeof name - 1) || !name[0])
        return -1;
    if (!sha256_file(name, out))
        return 0;
    /* Typed without a path it is found where it was loaded from. */
    snprintf(here, sizeof here, "PROGDIR:%s", (const char *)FilePart((STRPTR)name));
    if (!sha256_file(here, out))
        return 0;
    strcpy(out, "unknown");
#endif
    return -1;
}
void pkg_days_ago(int days, char out[11]) {
    time_t t = time(NULL) - (time_t)days * 86400;
    struct tm *g = gmtime(&t);
    out[0] = 0;
    if (g)
        strftime(out, 11, "%Y-%m-%d", g);
}

/* ---- errors --------------------------------------------------------------- */

/* Advice written for PkgManager's window, as commands. */
static void in_shell_words(char *text, size_t size) {
    static const char *const words[][2] = {
        {"Choose Refresh", "Run apkg update"},
        {"choose Refresh", "run apkg update"},
        {"Add a software source in Settings > Preferences", "Add a software source with apkg source-add"},
        {"Enable a software source in Settings > Preferences", "Enable a software source with apkg sources enable"},
        {"Refresh that source in Settings > Preferences, or disable it",
         "Run apkg update, or disable that source with apkg sources disable"},
        {"in Settings > Preferences", "with apkg sources disable"}};
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        char *at = strstr(text, words[i][0]), rest[500];
        if (!at)
            continue;
        snprintf(rest, sizeof rest, "%s", at + strlen(words[i][0]));
        snprintf(at, size - (size_t)(at - text), "%s%s", words[i][1], rest);
    }
}
pkg_status view_error(pkg_err *e, apkg_status code, apkg_error *err, const char *subject, const char *root) {
    char what[500], todo[500] = "", message[300] = "", about[PKG_MAXPATH] = "";
    pkg_status st;
    if (err) {
        const apkg_error_view *v = apkg_error_get(err);
        snprintf(message, sizeof message, "%.*s", (int)v->message.size, v->message.data ? v->message.data : "");
        snprintf(about, sizeof about, "%.*s", (int)v->subject.size, v->subject.data ? v->subject.data : "");
    }
    apkg_error_free(err);
    pm_explain((int)code, message, NULL, root, what, sizeof what, todo, sizeof todo);
    in_shell_words(todo, sizeof todo);
    switch (code) {
    /* A package in use is that package's matter; the lock of the drawer stops
     * whatever else was to be done in it. */
    case APKG_BUSY: st = !strncmp(message, "in use", 6) ? PKG_E_CONFLICT : PKG_E_LOCKED; break;
    case APKG_RECOVERY_REQUIRED: st = PKG_E_UNRESOLVED_TXN; break;
    case APKG_NOT_FOUND: st = PKG_E_NOT_FOUND; break;
    case APKG_CONFLICT: case APKG_TARGET: st = PKG_E_CONFLICT; break;
    case APKG_INTEGRITY: case APKG_TRUST: case APKG_SIGNATURE: st = PKG_E_VERIFY; break;
    case APKG_NETWORK: st = PKG_E_NETWORK; break;
    case APKG_DEPENDENCY: st = strstr(message, "needs it") ? PKG_E_REQUIRED : PKG_E_REQUIRES; break;
    case APKG_REQUIREMENT: st = PKG_E_REQUIRES; break;
    case APKG_CANCELLED: st = PKG_E_CANCELLED; break;
    case APKG_NOMEM: st = PKG_E_NOMEM; break;
    default: st = PKG_E_IO; break;
    }
    if (code == APKG_CANCELLED && !*message)
        snprintf(what, sizeof what, "cancelled");
    return pkg_fail(e, st, what, todo, *about ? about : subject);
}

/* ---- the root --------------------------------------------------------------- */

int view_installed_only;
const char *view_to;
int view_rules;

static apkg_status load(view *v, unsigned want, apkg_error **e) {
    ak_day_free(&v->day);
    if (view_installed_only)
        want &= ~AK_DAY_INDEX;
    apkg_status code = ak_day_read(v->c.root, want, &v->day, e);
    if (!code) {
        take_target(v->day.target);
        v->c.pending = v->day.pending;
    }
    return code;
}
static int agree_always(void *user, const apkg_plan *plan, const char *text) {
    (void)user;
    (void)plan;
    (void)text;
    return 1;
}
static pkg_status open_one(const char *root, pkg_mode mode, int catalogue, pkg_ctx **out, pkg_err *e) {
    char *state = NULL;
    apkg_error *err = NULL;
    view *v;
    *out = NULL;
    if (strlen(root) > PKG_MAXROOT)
        return pkg_fail(e, PKG_E_IO, "the package directory's path is too long", "", root);
    if (!(v = calloc(1, sizeof *v)))
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", root);
    snprintf(v->c.root, sizeof v->c.root, "%s", root);
    apkg_status code = apkg_client_root_status(root, 0, &state, &err);
    if (!code && !strncmp(state, "pending", 7)) {
        if (mode == PKG_OPEN_READ) {
            v->pending_root = v->c.pending = 1;
        } else {
            apkg_result *r = NULL;
            code = apkg_client_apply(APKG_CLIENT_RECOVER, root, "", NULL, agree_always, NULL, NULL, &r, &err);
            apkg_result_free(r);
            if (!code)
                v->c.recovered = 1;
        }
    }
    apkg_client_text_free(state);
    if (!code && !v->pending_root)
        code = load(v, (catalogue ? AK_DAY_INDEX : 0) | AK_DAY_CONTENTS, &err);
    if (code) {
        free(v);
        return view_error(e, code, err, root, root);
    }
    *out = &v->c;
    return PKG_OK;
}
static pkg_ctx **more_places(view *v) {
    pkg_ctx **grown = realloc(v->others, (v->nothers + 1) * sizeof *grown);
    if (grown)
        v->others = grown;
    return grown;
}
pkg_status pkg_open(const char *root, pkg_mode mode, pkg_ctx **out, pkg_err *e) {
    pkg_status st = open_one(root, mode, 1, out, e);
    if (st != PKG_OK || V(*out)->pending_root || V(*out)->day.legacy)
        return st;
    view *v = V(*out);
    apkg_error *err = NULL;
    apkg_status code = apkg_client_places(root, &v->places, &err);
    if (code) {
        pkg_close(*out);
        *out = NULL;
        return view_error(e, code, err, root, root);
    }
    for (char *p = v->places; p && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        char path[PKG_MAXPATH];
        size_t n = strcspn(p, "\t\n");
        if (n >= sizeof path || strncmp(p + n, "\there\t", 6))
            continue;
        snprintf(path, sizeof path, "%.*s", (int)n, p);
        pkg_ctx *other = NULL;
        if (!more_places(v))
            st = pkg_fail(e, PKG_E_NOMEM, "out of memory", "", root);
        else
            st = open_one(path, mode, 0, &other, e);
        if (st != PKG_OK) {
            pkg_close(*out);
            *out = NULL;
            return st;
        }
        V(other)->partial = 1;
        v->others[v->nothers++] = other;
        v->c.recovered += other->recovered;
        v->c.pending += other->pending;
        v->pending_root |= V(other)->pending_root;
        /* What a change was cut off before noting. */
        if (mode == PKG_OPEN_WRITE)
            (void)apkg_client_place_note(root, path, NULL);
    }
    take_target(v->day.target);
    return PKG_OK;
}
const char *view_place(const pkg_ctx *c, size_t i) {
    const view *v = (const view *)c;
    return i < v->nothers ? v->others[i]->root : NULL;
}
/* The view that has `id`: the main drawer's, or that of the place it is in. */
static pkg_ctx *at(pkg_ctx *c, const char *id) {
    view *v = V(c);
    if (!v->nothers || recorded(c, id, NULL))
        return c;
    for (size_t i = 0; i < v->nothers; i++) {
        pkg_ctx *o = v->others[i];
        if (!recorded(o, id, NULL))
            continue;
        if (V(o)->partial) {
            V(o)->partial = 0;
            view_reload(o);
        }
        o->progress = c->progress;
        o->progress_user = c->progress_user;
        V(o)->more = v->more;
        V(o)->more_user = v->more_user;
        return o;
    }
    return c;
}
/* The places that are not there and hold something: 1 for the i-th. */
int view_away(const pkg_ctx *c, size_t i, char *path, size_t size, char *names, size_t names_size) {
    for (const char *p = V((pkg_ctx *)c)->places; p && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        size_t n = strcspn(p, "\t\n"), len;
        if (strncmp(p + n, "\taway\t", 6) || !(len = strcspn(p + n + 6, "\n")) || i--)
            continue;
        snprintf(path, size, "%.*s", (int)n, p);
        snprintf(names, names_size, "%.*s", (int)len, p + n + 6);
        return 1;
    }
    return 0;
}
/* Not found here because its volume is away: said as that. */
static pkg_status away(pkg_ctx *c, const char *id, pkg_err *e) {
    char why[PKG_MAXPATH + 120];
    if (recorded(at(c, id), id, NULL))
        return PKG_OK;
    for (char *p = V(c)->places; p && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        size_t n = strcspn(p, "\t\n"), len;
        if (strncmp(p + n, "\taway\t", 6))
            continue;
        for (char *w = p + n + 6; *w && *w != '\n'; w += len, w += *w == ' ') {
            char name[PKG_MAXID];
            len = strcspn(w, " \n");
            snprintf(name, sizeof name, "%.*s", (int)len, w);
            if (!same_id(name, id))
                continue;
            snprintf(why, sizeof why, "It is installed in %.*s, which is not available.", (int)n, p);
            return pkg_fail(e, PKG_E_NOT_FOUND, "its install location is not available", why, id);
        }
    }
    return PKG_OK;
}
#define FIND(c, id, e) \
    do { \
        pkg_status gone_ = away(c, id, e); \
        if (gone_ != PKG_OK) \
            return gone_; \
        c = at(c, id); \
    } while (0)
/* The name as recorded: 0.8 took one in any case. */
static const char *spelled(pkg_ctx *c, const char *id, char out[PKG_MAXID]) {
    ak_day *d = &V(c)->day;
    for (size_t i = 0; i < d->nrecords; i++)
        if (same_id(d->records[i].name, id) && strlen(d->records[i].name) < PKG_MAXID)
            return strcpy(out, d->records[i].name);
    return id;
}
/* The catalogue snapshots this operation kept in memory. PkgManager's worker
 * calls it at its end; the Shell command ends with its process. */
void pkg_snapshots_forget(void) { ak_snapshots_forget(); }
void pkg_close(pkg_ctx *c) {
    if (!c)
        return;
    for (size_t i = 0; i < V(c)->nothers; i++)
        pkg_close(V(c)->others[i]);
    free(V(c)->others);
    apkg_client_text_free(V(c)->places);
    ak_archives_free(&V(c)->archives);
    ak_day_free(&V(c)->day);
    free(V(c)->file);
    free(c);
}
apkg_status view_refresh(pkg_ctx *c, const char *root, int json, int *same, char **report, apkg_error **e) {
    return ak_day_refresh(root, NULL, json, NULL, &V(c)->day, same, report, e);
}
void view_reload(pkg_ctx *c) {
    apkg_error *err = NULL;
    ak_archives_free(&V(c)->archives);
    V(c)->archives_read = 0;
    load(V(c), AK_DAY_INDEX | AK_DAY_CONTENTS, &err);
    apkg_error_free(err);
}
void pkg_recovery_counts(const pkg_ctx *c, int *r, int *u) {
    *r = c->recovered;
    *u = c->unresolved;
}
int pkg_pending_txns(const pkg_ctx *c) { return c->pending; }
const char *pkg_replacements_finished(const pkg_ctx *c) { return c->replaced_note; }
void pkg_set_progress(pkg_ctx *c, pkg_progress cb, void *user) {
    c->progress = cb;
    c->progress_user = user;
}
void pkg_last_removal(pkg_ctx *c, pkg_removal *r) { *r = (V(c)->last ? V(c)->last : c)->removal; }
void view_ask(pkg_ctx *c, view_more more, void *user) {
    V(c)->more = more;
    V(c)->more_user = user;
}
int view_legacy(const pkg_ctx *c) { return ((const view *)c)->day.legacy; }
int view_unreadable(const pkg_ctx *c) { return ((const view *)c)->pending_root; }
const char *view_state(const pkg_ctx *c, const char *id) {
    c = at((pkg_ctx *)c, id);
    const ak_day *d = &((const view *)c)->day;
    for (size_t i = 0; i < d->noffers; i++)
        if (!strcmp(d->offers[i].name, id))
            return d->offers[i].state;
    return "";
}
const char *view_target(const pkg_ctx *c) { return ((const view *)c)->day.target; }
const char *view_source(const pkg_ctx *c, const char *id) {
    c = at((pkg_ctx *)c, id);
    const ak_day *d = &((const view *)c)->day;
    for (size_t i = 0; i < d->noffers; i++)
        if (!strcmp(d->offers[i].name, id))
            return d->offers[i].source;
    return "";
}

/* The catalogue: the root's, or the file named with --index. Borrowed. */
static const char *catalogue(pkg_ctx *c, const char *path, size_t *len) {
    view *v = V(c);
    if (!path) {
        *len = v->day.index_size;
        return v->day.index;
    }
    if (!v->file || strcmp(v->file_name, path)) {
        unsigned char *raw = NULL;
        free(v->file);
        v->file = NULL;
        if (ak_read(path, &raw, &v->file_size, 16u * 1024 * 1024))
            return NULL;
        v->file = (char *)raw;
        snprintf(v->file_name, sizeof v->file_name, "%s", path);
    }
    *len = v->file_size;
    return v->file;
}
static const char *shown(pkg_ctx *c, const char *path) { return path ? path : c->root; }

static int same_id(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

/* The registry entry of an installed package. Borrowed. */
static const char *recorded(pkg_ctx *c, const char *id, size_t *len) {
    ak_day *d = &V(c)->day;
    for (size_t i = 0; i < d->nrecords; i++)
        if (same_id(d->records[i].name, id)) {
            if (len)
                *len = strlen(d->records[i].text);
            return d->records[i].text;
        }
    return NULL;
}
static void member(const char *js, const js_tok *t, int n, int obj, const char *name, char *out, size_t len) {
    out[0] = 0;
    if (js_str(js, t, js_member(js, t, n, obj, name), out, len) != 0)
        out[0] = 0;
}
static void record_text(const char *text, const char *name, char *out, size_t n) {
    js_tok *t;
    int nt = js_parse_alloc(text, strlen(text), &t, PKG_JSON_MAXTOK);
    out[0] = 0;
    if (nt <= 0)
        return;
    member(text, t, nt, 0, name, out, n);
    free(t);
}
void view_signature(pkg_ctx *c, const char *id, char *out, size_t n) {
    char sig[16], who[200];
    c = at(c, id);
    const char *text = recorded(c, id, NULL);
    out[0] = 0;
    if (!text)
        return;
    record_text(text, "signature", sig, sizeof sig);
    record_text(text, "authority", who, sizeof who);
    char file[300], sha[65];
    record_text(text, "archive", file, sizeof file);
    record_text(text, "archive_sha256", sha, sizeof sha);
    if (*file)
        snprintf(out, n, "none (%.120s from AROS Archives, SHA-256 %.16s... at download)", file, sha);
    else if (!strcmp(sig, "verified"))
        snprintf(out, n, "verified, by %s", who);
    else
        snprintf(out, n, "none (installed by arospkg 0.8, checked by size and SHA-256)");
}

/* ---- reading: 0.8's code on these texts ------------------------------------ */

static pkg_status cannot_use(pkg_err *e, int code, const char *path)
{
    char why[160];
    if (code == JS_ENOMEM)
        return pkg_fail(e, PKG_E_NOMEM, "not enough memory to read the catalogue",
                        "Close other programs and try again.", path);
    if (code == JS_ELIMIT) {
        snprintf(why, sizeof why, "It holds more than %d JSON values, more than this "
                 "apkg reads from one file. A newer apkg may read it.", PKG_JSON_MAXTOK);
        return pkg_fail(e, PKG_E_VERIFY, "the catalogue is too large", why, path);
    }
    return pkg_fail(e, PKG_E_VERIFY, "the catalogue is not readable",
                    "It is not valid JSON, or has no packages array. Run apkg update "
                    "to fetch it again.", path);
}

pkg_status pkg_query(pkg_ctx *c, const char *index_path, const char *term, pkg_entries *out, int *hidden,
                     pkg_err *e) {
    size_t len;
    int i;
    memset(out, 0, sizeof *out);
    const char *idx = catalogue(c, index_path, &len);
    if (!idx)
        return pkg_fail(e, PKG_E_NOT_FOUND, "no catalogue; run apkg update first", "", shown(c, index_path));
    if ((i = entries_from_index_on(idx, len, term, pkg_arch(), my_abi(), pkg_abi_show_all(), out, hidden)) != 0) {
        pkg_entries_free(out);
        return cannot_use(e, i, shown(c, index_path));
    }
    for (i = 0; i < out->n; i++) {
        size_t rl;
        pkg_entry r;
        const char *txt = recorded(at(c, out->v[i].id), out->v[i].id, &rl);
        out->v[i].installed = txt != NULL;
        if (txt && entry_from_registry(txt, rl, &r) == 0) {
            snprintf(out->v[i].installed_version, sizeof out->v[i].installed_version, "%s", r.installed_version);
            out->v[i].installed_revision = r.installed_revision;
        }
    }
    return PKG_OK;
}
/* ---- AROS Archives (archives.c) ------------------------------------------- */

static ak_archives *archives(pkg_ctx *c) {
    view *v = V(c);
    if (!v->archives_read && !v->day.legacy && !v->pending_root) {
        v->archives_read = 1;
        (void)ak_archives_read(c->root, v->day.target, &v->archives);
    }
    return &v->archives;
}
static int from_archives(pkg_ctx *, const char *id);
static int offered_signed(pkg_ctx *c, const char *id) {
    const ak_day *d = &V(c)->day;
    for (size_t i = 0; i < d->noffers; i++)
        if (same_id(d->offers[i].name, id))
            return 1;
    return 0;
}
void view_archive_name(pkg_ctx *c, const ak_archive *a, char *out, size_t size) {
    /* A plain name is the signed source's where both have it. */
    snprintf(out, size, "%s%s", offered_signed(c, a->id) ? ARCHIVES_PREFIX : "", a->id);
}
const ak_archive *view_archive(pkg_ctx *c, const char *id) {
    if (strncmp(id, ARCHIVES_PREFIX, sizeof ARCHIVES_PREFIX - 1) && (offered_signed(c, id) || recorded(at(c, id), id, NULL)))
        return NULL;
    return ak_archives_find(archives(c), id);
}
int view_archives_on(pkg_ctx *c) { return ak_archives_enabled(c->root); }
int view_archive_known(pkg_ctx *c, const char *id) {
    return ak_archives_find(archives(c), id) != NULL;
}
pkg_status view_archive_get(pkg_ctx *c, const char *id, int unpack, const char *directory, char *path, size_t size,
                            char sha256[65], const apkg_observer *observer, pkg_err *e) {
    apkg_error *err = NULL;
    apkg_digest digest;
    char where[AK_PATH];
    const ak_archive *a = ak_archives_find(archives(c), id);
    if (!a)
        return pkg_fail(e, PKG_E_NOT_FOUND, ak_archives_enabled(c->root) ? "AROS Archives has no archive of this name"
                                                                       : "AROS Archives is not enabled",
                        ak_archives_enabled(c->root) ? "Look for it with: apkg search"
                                                     : "Enable it with: apkg sources enable \"" APKG_ARCHIVES_NAME "\"", id);
    apkg_status code = unpack ? ak_archive_extract(a, directory, where, observer, &digest, &err)
                              : ak_archive_download(a, directory, where, observer, &digest, &err);
    if (code) {
        /* No root is touched here, so there is nothing to recover. */
        char what[300] = "it failed", about[AK_PATH] = "";
        const apkg_error_view *v = err ? apkg_error_get(err) : NULL;
        if (v && v->message.size)
            snprintf(what, sizeof what, "%.*s", (int)v->message.size, v->message.data);
        if (v && v->subject.size)
            snprintf(about, sizeof about, "%.*s", (int)v->subject.size, v->subject.data);
        apkg_error_free(err);
        pkg_status st = code == APKG_NETWORK ? PKG_E_NETWORK : code == APKG_CANCELLED ? PKG_E_CANCELLED
                      : code == APKG_NOT_FOUND ? PKG_E_NOT_FOUND : code == APKG_CONFLICT ? PKG_E_EXISTS
                      : code == APKG_INTEGRITY ? PKG_E_VERIFY : code == APKG_NOMEM ? PKG_E_NOMEM
                      : code == APKG_IO ? PKG_E_IO : PKG_E_ARCHIVE;
        return pkg_fail(e, st, what, *about ? about : "", id);
    }
    snprintf(path, size, "%s", where);
    ak_tohex(digest.bytes, 32, sha256);
    return PKG_OK;
}
/* --maturity: only the rows of one level; an archive states none. */
static const char *only_maturity;
void view_only_maturity(const char *word) { only_maturity = word; }
void view_keep_maturity(pkg_entries *es) {
    int n = 0;
    for (int i = 0; only_maturity && i < es->n; i++)
        if (!strcmp(es->v[i].maturity, strcmp(only_maturity, "unknown") ? only_maturity : "")
            || !strcmp(es->v[i].preview_maturity, only_maturity))
            es->v[n++] = es->v[i];
    if (only_maturity)
        es->n = n;
}
static pkg_status search_all(pkg_ctx *c, const char *index_path, const char *term, pkg_entries *out, int *hidden, pkg_err *e);
pkg_status view_search(pkg_ctx *c, const char *index_path, const char *term, pkg_entries *out, int *hidden, pkg_err *e) {
    pkg_status st = search_all(c, index_path, term, out, hidden, e);
    if (st == PKG_OK) {
        view_keep_maturity(out);
        /* What is for other systems was not looked at for its level. */
        if (only_maturity && hidden)
            *hidden = 0;
    }
    return st;
}
static pkg_status search_all(pkg_ctx *c, const char *index_path, const char *term, pkg_entries *out, int *hidden, pkg_err *e) {
    pkg_err none;
    ak_archives *l = index_path ? NULL : archives(c);
    memset(&none, 0, sizeof none);
    pkg_status st = pkg_query(c, index_path, term, out, hidden, &none);
    if (st == PKG_E_NOT_FOUND && l && l->n)
        st = PKG_OK; /* the archives alone */
    if (st != PKG_OK) {
        *e = none;
        return st;
    }
    for (size_t i = 0; l && i < l->n; i++) {
        const ak_archive *a = &l->v[i];
        pkg_entry p;
        if (!ak_archive_first(l, i) || !ak_archive_matches(a, term))
            continue;
        if (a->compat < AK_COMPAT_DATA && !pkg_abi_show_all()) {
            (*hidden)++;
            continue;
        }
        memset(&p, 0, sizeof p);
        view_archive_name(c, a, p.id, sizeof p.id);
        snprintf(p.version, sizeof p.version, "%s", strcmp(a->version, "0") ? a->version : "");
        snprintf(p.summary, sizeof p.summary, "%s", a->summary);
        snprintf(p.category, sizeof p.category, "%s", a->category);
        snprintf(p.arch, sizeof p.arch, "%s", a->cpu);
        snprintf(p.abi, sizeof p.abi, "%s", a->abi);
        strcpy(p.kind, VIEW_ARCHIVE);
        p.size = a->size > 2147483647u ? -1 : (long)a->size;
        p.ours = a->compat >= AK_COMPAT_DATA;
        const char *txt = from_archives(c, a->id) ? recorded(at(c, a->id), a->id, NULL) : NULL;
        if (txt) {
            p.installed = 1;
            record_text(txt, "version", p.installed_version, sizeof p.installed_version);
        }
        if (entries_push(out, &p)) {
            pkg_entries_free(out);
            return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
        }
    }
    if (l && l->n)
        entries_sort(out);
    return PKG_OK;
}
static int entry_order(const void *a, const void *b) {
    return strcmp(((const pkg_entry *)a)->id, ((const pkg_entry *)b)->id);
}
pkg_status pkg_installed(pkg_ctx *c, const char *index_path, pkg_entries *out, pkg_err *e) {
    pkg_entries all = {0};
    size_t len;
    memset(out, 0, sizeof *out);
    for (size_t k = 0; k <= V(c)->nothers; k++) {
    ak_day *d = &V(k ? V(c)->others[k - 1] : c)->day;
    for (size_t i = 0; i < d->nrecords; i++) {
        pkg_entry ent;
        if (entry_from_registry(d->records[i].text, strlen(d->records[i].text), &ent) != 0)
            continue;
        snprintf(ent.abi, sizeof ent.abi, "%s", pkg_abi());
        ent.ours = 1;
        record_text(d->records[i].text, "summary", ent.summary, sizeof ent.summary);
        record_text(d->records[i].text, "category", ent.category, sizeof ent.category);
        record_text(d->records[i].text, "kind", ent.kind, sizeof ent.kind);
        record_text(d->records[i].text, "maturity", ent.maturity, sizeof ent.maturity);
        if (entries_push(out, &ent) != 0)
            return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
    }
    }
    if (V(c)->nothers && out->n > 1)
        qsort(out->v, (size_t)out->n, sizeof *out->v, entry_order);
    /* The catalogue's words where it lists the package. */
    const char *idx = catalogue(c, index_path, &len);
    if (idx && entries_from_index(idx, len, NULL, "", 1, &all, NULL) == 0)
        for (int i = 0; i < out->n; i++)
            for (int j = 0; j < all.n; j++)
                if (strcmp(out->v[i].id, all.v[j].id) == 0) {
                    memcpy(out->v[i].summary, all.v[j].summary, sizeof out->v[i].summary);
                    memcpy(out->v[i].category, all.v[j].category, sizeof out->v[i].category);
                    memcpy(out->v[i].kind, all.v[j].kind, sizeof out->v[i].kind);
                    break;
                }
    pkg_entries_free(&all);
    return PKG_OK;
}
pkg_status pkg_requirements(pkg_ctx *c, const char *index_path, const char *id,
                            char *out, size_t n, pkg_err *e)
{
    const char *idx; size_t len; js_tok *t; int ntok, arr, i, found = -1, nreq = 0;
    req_ent reqs[MAXREQ]; char why[200]; size_t k = 0;

    out[0] = 0;
    c = at(c, id);
    idx = catalogue(c, index_path, &len);
    if (!idx) return pkg_fail(e, PKG_E_NOT_FOUND, "no catalogue; run apkg update first", "", shown(c, index_path));
    ntok = js_parse_alloc(idx, len, &t, PKG_JSON_MAXTOK);
    if (ntok < 0) return cannot_use(e, ntok, shown(c, index_path));
    arr = js_member(idx, t, ntok, 0, "packages");
    {
        int how;
        found = index_select_variant(idx, t, ntok, arr, id, pkg_arch(), pkg_abi(), &how, NULL);
    }
    if (found < 0) {
        free(t);
        if (view_from_archives(c, id) || view_archive(c, id))
            return pkg_fail(e, PKG_E_REQUIRES, "its requirements are not known", APKG_ARCHIVES_NAME " does not state them.", id);
        return pkg_fail(e, PKG_E_NOT_FOUND, "no such package in the catalogue", "", id);
    }
    if (req_parse(idx, t, ntok, found, reqs, MAXREQ, &nreq, why, sizeof why) != 0) {
        free(t);
        return pkg_fail(e, PKG_E_REQUIRES, "this package's system requirements are not readable", why, id);
    }
    free(t);
    req_probe_all(reqs, nreq);
    for (i = 0; i < nreq && k + 1 < n; i++)
        k += (size_t)snprintf(out + k, n - k, "%s%s: %s (%s)", i ? "\n" : "",
                              reqs[i].id, req_statename(reqs[i].state), reqs[i].why);
    return PKG_OK;
}

pkg_status pkg_details_get(pkg_ctx *c, const char *index_path, const char *id,
                           pkg_details *d, pkg_err *e)
{
    const char *idx, *txt; size_t len; int rc = 1;

    memset(d, 0, sizeof *d);
    FIND(c, id, e);
    idx = catalogue(c, index_path, &len);
    if (!idx) d->index_missing = 1;
    else {
        rc = details_from_index(idx, len, id, pkg_arch(), my_abi(), d);
        if (rc < 0) return cannot_use(e, rc, shown(c, index_path));
    }
    if ((txt = recorded(c, id, &len)) != NULL) {
        pkg_entry r;
        if (entry_from_registry(txt, len, &r) == 0) {
            js_tok *t = NULL;
            char dir[PKG_MAXID] = "", rabi[16] = "";
            if (!d->in_index) {
                /* Known to the registry alone: describe what is installed. */
                d->e = r;
                d->e.revision = r.installed_revision;
            }
            d->e.installed = 1;
            snprintf(d->e.installed_version, sizeof d->e.installed_version, "%s", r.installed_version);
            d->e.installed_revision = r.installed_revision;
            snprintf(d->installed_arch, sizeof d->installed_arch, "%s", r.arch);
            {
                int ntok = js_parse_alloc(txt, len, &t, PKG_JSON_MAXTOK);
                if (ntok > 0) {
                    js_str(txt, t, js_member(txt, t, ntok, 0, "dir"), dir, sizeof dir);
                    js_str(txt, t, js_member(txt, t, ntok, 0, "installed"), d->installed_when, sizeof d->installed_when);
                    js_str(txt, t, js_member(txt, t, ntok, 0, "abi"), rabi, sizeof rabi);
                    notes_from_element(txt, t, ntok, 0, d->notes_recorded, sizeof d->notes_recorded);
                }
                free(t);
            }
            snprintf(d->installed_dir, sizeof d->installed_dir, "%s/%s", c->root, dir[0] ? dir : id);
            snprintf(d->installed_abi, sizeof d->installed_abi, "%s", rabi);
        }
    }
    if (!d->in_index && !d->e.installed)
        return pkg_fail(e, PKG_E_NOT_FOUND,
                        d->index_missing ? "no catalogue, and no such package installed; run apkg update first"
                                         : "no such package in the catalogue, and none installed",
                        "", id);
    if (!d->in_index) {
        if (d->installed_abi[0])
            d->compat = pkg_compat_of(d->installed_arch, d->installed_abi, pkg_arch(), pkg_abi(),
                                      d->compat_why, sizeof d->compat_why);
        else {
            /* Written before 0.3: the registry has the CPU, not the ABI, and
               the install passed this client's ABI check. */
            d->compat = PKG_COMPAT_NATIVE;
            snprintf(d->compat_why, sizeof d->compat_why, "installed here for %s after the ABI check",
                     d->installed_arch[0] ? d->installed_arch : "this machine");
        }
    }
    /* The requirements are a question only for a package that is compatible,
       and only the index says what they are. */
    snprintf(d->requirements, sizeof d->requirements, "not checked");
    if (d->in_index && d->compat == PKG_COMPAT_NATIVE) {
        if (!d->e.requires[0]) snprintf(d->requirements, sizeof d->requirements, "none");
        else {
            char lines[1024]; pkg_err e2; memset(&e2, 0, sizeof e2);
            if (pkg_requirements(c, index_path, id, lines, sizeof lines, &e2) == PKG_OK) {
                const char *w = strstr(lines, ": missing") ? "missing"
                              : strstr(lines, ": undetermined") ? "undetermined" : "satisfied";
                snprintf(d->requirements, sizeof d->requirements, "%s", w);
            }
        }
    }
    if (d->in_index) snprintf(d->catalogue, sizeof d->catalogue, "%s", index_path ? index_path : V(c)->day.catalogue);
    return PKG_OK;
}

pkg_status pkg_search(pkg_ctx *c, const char *index_path, const char *term,
                      char **out, pkg_err *e)
{
    pkg_entries es;
    int hidden = 0, i;
    size_t cap = 16384, olen = 0;
    char *buf;
    pkg_status st = view_search(c, index_path, term, &es, &hidden, e);
    if (st != PKG_OK) return st;

    buf = (char *)malloc(cap);
    if (!buf) { pkg_entries_free(&es); return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", ""); }
    buf[0] = 0;
    for (i = 0; i < es.n; i++) {
        const pkg_entry *p = &es.v[i];
        if (olen + 700 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); if (!buf) break; }
        /* Says why a listed entry is not for this machine: the CPU is
           checked before the ABI, as everywhere else. */
        const char *tag = p->ours ? ""
            : (*pkg_arch() && p->arch[0] && strcmp(p->arch, pkg_arch())) ? "[other CPU] "
            : !pkg_abi_known(p->abi) ? "[unknown ABI] " : "[other ABI] ";
        char also[90] = "";
        if (*p->preview)
            snprintf(also, sizeof also, "[%s: %s] ", *p->preview_maturity == 't' ? "Testing" : "Experimental", p->preview);
        const char *far = !strcmp(p->maturity, "testing") ? "[Testing] " : !strcmp(p->maturity, "experimental") ? "[Experimental] " : "";
        olen += (size_t)sprintf(buf + olen, "%-20s %-10s %-9s %s%s%s%s%s\n",
                                p->id, *p->version ? p->version : "-", *p->arch ? p->arch : "-",
                                strcmp(p->kind, VIEW_ARCHIVE) ? "" : "[" APKG_ARCHIVES_NAME "] ", far, also, tag, p->summary);
    }
    if (!es.n) olen += (size_t)sprintf(buf + olen, "nothing matches\n");
    if (hidden)
        olen += (size_t)sprintf(buf + olen,
            "\n%d package(s) hidden: built for another CPU or ABI, or of unknown\n"
            "compatibility. Use --all-abi to list them.\n", hidden);
    pkg_entries_free(&es);
    *out = buf;
    return PKG_OK;
}

pkg_status pkg_list(pkg_ctx *c, char **out, pkg_err *e) {
    ak_day *d = &V(c)->day;
    ak_buf b = {0};
    b.max = AK_MAX;
    ak_buf_add(&b, "%s", "");
    if (V(c)->nothers) {
        pkg_entries es;
        pkg_status st = pkg_installed(c, NULL, &es, e);
        for (int i = 0; st == PKG_OK && i < es.n; i++)
            ak_buf_add(&b, "%s\n", es.v[i].id);
        pkg_entries_free(&es);
        if (st != PKG_OK) {
            free(b.data);
            return st;
        }
    } else
        for (size_t i = 0; i < d->nrecords; i++)
            ak_buf_add(&b, "%s\n", d->records[i].name);
    if (b.bad) {
        free(b.data);
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
    }
    *out = b.data;
    return PKG_OK;
}
pkg_status pkg_info(pkg_ctx *c, const char *id, char **out, pkg_err *e) {
    FIND(c, id, e);
    const char *txt = recorded(c, id, NULL);
    if (!txt)
        return pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    /* Before the import it is 0.8's own record, and has them. */
    if (V(c)->day.legacy) {
        if (!(*out = ak_copy(txt, strlen(txt))))
            return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
        return PKG_OK;
    }
    /* Two facts of 0.8's record that are kept elsewhere now: the drawer's
       icon, and how the program is started. */
    char state[24], sha[65], extra[1200];
    pkg_app_info a;
    pkg_err ignored;
    js_out o;
    size_t body = strlen(txt);
    memset(&ignored, 0, sizeof ignored);
    icon_known(c, id, state, sha);
    js_out_init(&o, extra, sizeof extra);
    js_raw(&o, ",\n  \"icon\": { \"state\": "); js_vstr(&o, *state ? state : "none");
    if (*sha) { js_raw(&o, ", \"sha256\": "); js_vstr(&o, sha); }
    js_raw(&o, " }");
    if (view_app(c, id, &a, &ignored) == PKG_OK && a.launch.mode != PKG_LAUNCH_NONE) {
        js_raw(&o, ",\n  ");
        launch_emit(&o, &a.launch);
    }
    while (body && strchr("}\n", txt[body - 1])) body--;
    if (o.fail) extra[0] = 0;
    size_t size = body + strlen(extra) + 4;
    if (!(*out = malloc(size)))
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    snprintf(*out, size, "%.*s%s\n}\n", (int)body, txt, extra);
    return PKG_OK;
}

/* ---- updates --------------------------------------------------------------- */

static void when_text(long long at, const char *format, char *out, size_t n) {
    time_t t = (time_t)at;
#ifdef __AROS__
    struct tm *g = gmtime(&t);
#else
    struct tm *g = localtime(&t);
#endif
    out[0] = 0;
    if (at > 0 && g)
        strftime(out, n, format, g);
}
/* The engine decides what is newer; 0.8's rule knows version numbers only. */
static void engine_says(const ak_day *d, pkg_update_row *r) {
    const char *s = NULL;
    for (size_t i = 0; i < d->noffers; i++)
        if (!strcmp(d->offers[i].name, r->id))
            s = d->offers[i].state;
    if (!s)
        return;
    if (!strcmp(s, "upgrade")) {
        if (r->state != PKG_UPD_BLOCKED && r->state != PKG_UPD_AVAILABLE) {
            r->state = PKG_UPD_AVAILABLE;
            r->why[0] = 0;
        }
    } else if (!strcmp(s, "current")) {
        r->state = PKG_UPD_CURRENT;
    } else if (!strcmp(s, "older")) {
        if (r->state != PKG_UPD_NEWER_INSTALLED) {
            r->state = PKG_UPD_NEWER_INSTALLED;
            snprintf(r->why, sizeof r->why, "the installed version is newer");
        }
    } else if (!strcmp(s, "other-authority")) {
        r->state = PKG_UPD_BLOCKED;
        snprintf(r->why, sizeof r->why, "the installed copy comes from another publisher; remove it first to use this build");
    } else if (!strcmp(s, "conflict")) {
        r->state = PKG_UPD_BLOCKED;
        snprintf(r->why, sizeof r->why, "several sources offer it and disagree; disable all but one of them");
    } else {
        r->state = PKG_UPD_BLOCKED;
        snprintf(r->why, sizeof r->why, "this system's package policy does not accept its publisher");
    }
    r->newer = r->state == PKG_UPD_AVAILABLE || r->state == PKG_UPD_BLOCKED;
}
static void archives_say(pkg_ctx *top, pkg_ctx *c, pkg_update_row *);
static pkg_status updates_of(pkg_ctx *top, pkg_ctx *c, const char *index_path, int probe, pkg_updates *out, pkg_err *e) {
    ak_day *d = &V(c)->day;
    upd_installed *inst = calloc(d->nrecords ? d->nrecords : 1, sizeof *inst);
    size_t len = 0;
    int n = 0, rc;
    memset(out, 0, sizeof *out);
    if (!inst)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
    for (size_t i = 0; i < d->nrecords; i++) {
        const char *txt = d->records[i].text;
        js_tok *t;
        int nt = js_parse_alloc(txt, strlen(txt), &t, PKG_JSON_MAXTOK);
        if (nt <= 0)
            continue;
        upd_installed *r = &inst[n];
        member(txt, t, nt, 0, "name", r->id, sizeof r->id);
        member(txt, t, nt, 0, "version", r->version, sizeof r->version);
        member(txt, t, nt, 0, "arch", r->arch, sizeof r->arch);
        member(txt, t, nt, 0, "abi", r->abi, sizeof r->abi);
        r->revision = js_long(txt, t, js_member(txt, t, nt, 0, "revision"), 0);
        if (r->id[0])
            n++;
        free(t);
    }
    const char *idx = catalogue(c, index_path, &len);
    if (idx && !index_path && d->index_time > 0) {
        long long now = (long long)time(NULL);
        out->catalogue_time = (long)d->index_time;
        when_text(d->index_time, "%Y-%m-%d %H:%M", out->catalogue_when, sizeof out->catalogue_when);
        out->catalogue_stale = now > d->index_time && now - d->index_time > PKG_CATALOGUE_STALE_DAYS * 86400LL;
    }
    rc = updates_compute(idx, len, inst, n, pkg_arch(), pkg_abi(), pkg_abi_override(), probe, out);
    free(inst);
    if (rc != 0) {
        pkg_updates_free(out);
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
    }
    if (!index_path && !d->legacy) {
        /* With nothing installed but archives the signed catalogue is not
         * what decides. */
        int others = 0;
        for (int i = 0; i < out->n; i++)
            others += !from_archives(c, out->rows[i].id);
        if (out->catalogue == PKG_CAT_MISSING && out->n && !others && archives(top)->n)
            out->catalogue = PKG_CAT_OK;
        out->newer = out->ready = out->blocked = out->confirm = 0;
        for (int i = 0; i < out->n; i++) {
            if (out->catalogue == PKG_CAT_OK)
                engine_says(d, &out->rows[i]);
            archives_say(top, c, &out->rows[i]);
            out->newer += out->rows[i].newer;
            out->ready += out->rows[i].state == PKG_UPD_AVAILABLE;
            out->blocked += out->rows[i].state == PKG_UPD_BLOCKED;
            out->confirm += out->rows[i].state == PKG_UPD_CONFIRM;
        }
    }
    out->pending = c->pending;
    return PKG_OK;
}
static int row_order(const void *a, const void *b) {
    return strcmp(((const pkg_update_row *)a)->id, ((const pkg_update_row *)b)->id);
}
/* The main drawer's, with those of each place among them. */
pkg_status pkg_updates_get(pkg_ctx *c, const char *index_path, int probe, pkg_updates *out, pkg_err *e) {
    pkg_status st = updates_of(c, c, index_path, probe, out, e);
    for (size_t k = 0; st == PKG_OK && k < V(c)->nothers; k++) {
        pkg_ctx *o = V(c)->others[k];
        pkg_updates more;
        if (!V(o)->day.nrecords)
            continue;
        if (V(o)->partial) {
            V(o)->partial = 0;
            view_reload(o);
        }
        if ((st = updates_of(c, o, index_path, probe, &more, e)) != PKG_OK)
            break;
        pkg_update_row *rows = realloc(out->rows, (size_t)(out->n + more.n + 1) * sizeof *rows);
        if (!rows)
            st = pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
        else {
            out->rows = rows;
            memcpy(rows + out->n, more.rows, (size_t)more.n * sizeof *rows);
            out->n += more.n;
            out->cap = out->n + 1;
            out->installed += more.installed;
            out->newer += more.newer;
            out->ready += more.ready;
            out->blocked += more.blocked;
            out->confirm += more.confirm;
            qsort(rows, (size_t)out->n, sizeof *rows, row_order);
        }
        pkg_updates_free(&more);
    }
    if (st != PKG_OK)
        pkg_updates_free(out);
    return st;
}
int pkg_can_upgrade(const pkg_entry *e, char *why, size_t n) {
    if (!e->installed) {
        snprintf(why, n, "not installed");
        return 0;
    }
    return upgrade_allowed(e->installed_version, e->installed_revision, e->version, e->revision, why, n) == 0;
}

/* ---- news -------------------------------------------------------------------- */

static void mark_installed(pkg_ctx *c, pkg_news *nw) {
    for (int i = 0; i < nw->n; i++)
        nw->rows[i].installed = recorded(at(c, nw->rows[i].id), nw->rows[i].id, NULL) != NULL;
}
pkg_status pkg_news_last(pkg_ctx *c, const char *index_path, pkg_news *out, pkg_err *e) {
    char *txt = NULL;
    apkg_error *err = NULL;
    memset(out, 0, sizeof *out);
    apkg_status code = apkg_client_last_update(c->root, &txt, &err);
    if (code == APKG_NOT_FOUND) {
        apkg_error_free(err);
        return PKG_OK;
    }
    if (code)
        return view_error(e, code, err, c->root, c->root);
    if (news_from_json(txt, strlen(txt), out) != 0) {
        apkg_client_text_free(txt);
        memset(out, 0, sizeof *out);
        return pkg_fail(e, PKG_E_IO, "the record of the last update cannot be read", "apkg update writes it again.",
                        c->root);
    }
    apkg_client_text_free(txt);
    out->recorded = 1;
    out->current = !index_path && V(c)->day.index && !strcmp(V(c)->day.digest, out->catalogue_sha256);
    mark_installed(c, out);
    return PKG_OK;
}
pkg_status pkg_recent(pkg_ctx *c, const char *index_path, const pkg_recent_opts *o, pkg_news *out, pkg_err *e) {
    size_t len;
    memset(out, 0, sizeof *out);
    const char *idx = catalogue(c, index_path, &len);
    if (!idx)
        return pkg_fail(e, PKG_E_NOT_FOUND, "no catalogue; run apkg update first", "", shown(c, index_path));
    int rc = news_recent(idx, len, pkg_arch(), my_abi(), o, out);
    if (rc != 0)
        return cannot_use(e, rc, shown(c, index_path));
    if (!index_path) {
        when_text(V(c)->day.index_time, "%Y-%m-%d %H:%M", out->when, sizeof out->when);
        snprintf(out->catalogue, sizeof out->catalogue, "%s", V(c)->day.catalogue);
    }
    mark_installed(c, out);
    return PKG_OK;
}

/* ---- relations ------------------------------------------------------------ */

/* Every installed package with its relations: the recorded ones, or for an
 * entry from before arospkg 0.6 the catalogue's for that build. */
static int load_installed(pkg_ctx *c, const char *idx, size_t idxlen, rel_inst **out, int *nout) {
    ak_day *d = &V(c)->day;
    js_tok *it = NULL;
    int intok = -1, iarr = -1, n = 0;
    *out = NULL;
    *nout = 0;
    if (!d->nrecords)
        return 0;
    rel_inst *v = calloc(d->nrecords, sizeof *v);
    if (!v)
        return -1;
    if (idx && (intok = js_parse_alloc(idx, idxlen, &it, PKG_JSON_MAXTOK)) > 0)
        iarr = js_member(idx, it, intok, 0, "packages");
    for (size_t i = 0; i < d->nrecords; i++) {
        const char *txt = d->records[i].text;
        char why[200];
        js_tok *t;
        rel_inst *r = &v[n];
        int nt = js_parse_alloc(txt, strlen(txt), &t, PKG_JSON_MAXTOK);
        if (nt <= 0)
            continue;
        member(txt, t, nt, 0, "name", r->id, sizeof r->id);
        member(txt, t, nt, 0, "version", r->version, sizeof r->version);
        member(txt, t, nt, 0, "arch", r->arch, sizeof r->arch);
        member(txt, t, nt, 0, "abi", r->abi, sizeof r->abi);
        member(txt, t, nt, 0, "reason", r->reason, sizeof r->reason);
        r->revision = js_long(txt, t, js_member(txt, t, nt, 0, "revision"), 0);
        if (!r->abi[0])
            snprintf(r->abi, sizeof r->abi, "%s", pkg_abi());
        r->rel_known = js_member(txt, t, nt, 0, "relations_schema") >= 0;
        if (r->rel_known && rel_read(txt, t, nt, 0, &r->rel, why, sizeof why) != 0)
            r->rel_known = 0;
        if (!r->rel_known && iarr >= 0) {
            int how, same, el = index_select_variant(idx, it, intok, iarr, r->id, r->arch, r->abi, &how, &same);
            if (el >= 0 && how == VARIANT_ONE && rel_read(idx, it, intok, el, &r->rel, why, sizeof why) != 0)
                memset(&r->rel, 0, sizeof r->rel);
        }
        if (r->id[0])
            n++;
        free(t);
    }
    if (intok > 0)
        free(it);
    *out = v;
    *nout = n;
    return 0;
}
static pkg_status plan_for(struct pkg_ctx *c, const char *index_path, const char *id, int upgrade,
                           const char *arch, const char *abi,
                           rel_plan *rp, rel_inst **inst, int *ninst, pkg_err *e)
{
    size_t len; const char *idx = catalogue(c, index_path, &len);
    int rc;
    if (!idx) return pkg_fail(e, PKG_E_NOT_FOUND, "no catalogue; run apkg update first", "", shown(c, index_path));
    if (load_installed(c, idx, len, inst, ninst) != 0) { return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id); }
    rc = rel_plan_install(idx, len, *inst, *ninst, id, arch && *arch ? arch : pkg_arch(),
                          abi && *abi ? abi : my_abi(), upgrade, rp);
    if (rc != 0 && rp->ok) return cannot_use(e, rc, shown(c, index_path));
    return PKG_OK;
}

pkg_status pkg_relations_get(pkg_ctx *c, const char *index_path, const char *id,
                             pkg_relation *rows, int max, int *nrows, pkg_err *e)
{
    c = at(c, id);
    size_t len = 0; const char *idx = catalogue(c, index_path, &len);
    rel_inst *inst = NULL; int ninst = 0, i;
    rel_decl *d = (rel_decl *)calloc(1, sizeof *d);
    *nrows = 0;
    if (!d) { return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id); }
    if (load_installed(c, idx, len, &inst, &ninst) != 0) { free(d); return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id); }
    {
        /* The catalogue's build for this system; else what the registry recorded. */
        int found = 0;
        if (idx) {
            js_tok *t; int nt = js_parse_alloc(idx, len, &t, PKG_JSON_MAXTOK);
            if (nt > 0) {
                int how, same, el = index_select_variant(idx, t, nt, js_member(idx, t, nt, 0, "packages"),
                                                        id, pkg_arch(), my_abi(), &how, &same);
                char why[200];
                if (el >= 0 && rel_read(idx, t, nt, el, d, why, sizeof why) == 0) found = 1;
                free(t);
            }
        }
        for (i = 0; !found && i < ninst; i++) if (same_id(inst[i].id, id)) { *d = inst[i].rel; found = 1; }
    }
    *nrows = rel_rows(idx, len, d, inst, ninst, pkg_arch(), my_abi(), rows, max);
    /* And the other way: what installed here needs this one. */
    for (i = 0; i < ninst && *nrows < max; i++) {
        int j;
        for (j = 0; j < inst[i].rel.ndepends; j++)
            if (same_id(inst[i].rel.depends[j].id, id)) {
                pkg_relation *r = &rows[(*nrows)++];
                memset(r, 0, sizeof *r);
                r->kind = PKG_REL_NEEDED_BY;
                snprintf(r->id, sizeof r->id, "%s", inst[i].id);
                snprintf(r->min_version, sizeof r->min_version, "%s", inst[i].rel.depends[j].min_version);
                r->installed = r->satisfied = 1;
                snprintf(r->state, sizeof r->state, "installed; it cannot be removed while %s is", inst[i].id);
                break;
            }
    }
    free(inst); free(d);
    return PKG_OK;
}
static pkg_status check_remove(struct pkg_ctx *c, const char *id, pkg_err *e)
{
    rel_inst *inst = NULL; int ninst = 0, n, rc;
    char who[400], why[500]; const char *idx; size_t len = 0;
    /* Entries from before 0.6 recorded no relations: the catalogue on this
       machine says what they need. */
    idx = catalogue(c, NULL, &len);
    rc = load_installed(c, idx, len, &inst, &ninst);
    if (rc != 0) return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    n = rel_required_by(inst, ninst, id, NULL, who, sizeof who);
    free(inst);
    if (!n) return PKG_OK;
    snprintf(why, sizeof why, "Needed by: %s. Remove %s first.", who, n == 1 ? "it" : "them");
    return pkg_fail(e, PKG_E_REQUIRED, "other installed packages need it", why, id);
}

char *pkg_install_plan_json(const pkg_install_plan *pl)
{
    size_t cap = 2048 + (size_t)pl->nops * 700;
    char *buf = (char *)malloc(cap);
    js_out o; int i;
    static const char *const kinds[] = { "install-dependency", "install", "remove-replaced", "mark-explicit" };
    if (!buf) return NULL;
    js_out_init(&o, buf, cap);
    js_raw(&o, "{ "); js_key(&o, "schema"); js_vlong(&o, 1);
    js_raw(&o, ", "); js_key(&o, "ok"); js_raw(&o, pl->ok ? "true" : "false");
    js_raw(&o, ", "); js_key(&o, "refusal"); js_vstr(&o, pl->ok ? "" : pl->why);
    js_raw(&o, ",\n  "); js_key(&o, "steps"); js_raw(&o, "[");
    for (i = 0; i < pl->nops; i++) {
        const pkg_plan_op *s = &pl->ops[i];
        js_raw(&o, i ? ",\n    { " : "\n    { ");
        js_key(&o, "action"); js_vstr(&o, kinds[s->kind]);
        js_raw(&o, ", "); js_key(&o, "id"); js_vstr(&o, s->id);
        js_raw(&o, ", "); js_key(&o, "version"); js_vstr(&o, s->version);
        js_raw(&o, ", "); js_key(&o, "revision"); js_vlong(&o, s->revision);
        js_raw(&o, ", "); js_key(&o, "note"); js_vstr(&o, s->note);
        js_raw(&o, ", "); js_key(&o, "done"); js_raw(&o, s->done ? "true" : "false");
        js_raw(&o, ", "); js_key(&o, "result"); js_vstr(&o, s->done ? pkg_strstatus(s->status) : "");
        js_raw(&o, ", "); js_key(&o, "error"); js_vstr(&o, s->error);
        js_raw(&o, " }");
    }
    js_raw(&o, pl->nops ? "\n  ]\n}\n" : "]\n}\n");
    if (o.fail) { free(buf); return NULL; }
    return buf;
}

/* Which drawer a new application goes to: named with this command, or by the
 * user's rules. dest stays NULL for the main one. */
static pkg_status choose_for(pkg_ctx *c, const char *index_path, const char *id, const char *category, pkg_err *e) {
    view *v = V(c);
    char place[PKG_MAXPATH], path[PKG_MAXPATH];
    apkg_error *err = NULL;
    apkg_status code = APKG_OK;
    int there = 0;
    v->where_why[0] = 0;
    if (index_path || v->day.legacy || (!view_to && !view_rules))
        return PKG_OK;
    if (view_to) {
        snprintf(place, sizeof place, "%s", view_to);
        snprintf(v->where_why, sizeof v->where_why, "as you asked");
    } else {
        pkg_details *d = malloc(sizeof *d);
        if (!d)
            return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
        pkg_status st = category ? PKG_OK : pkg_details_get(c, NULL, id, d, e);
        if (st == PKG_OK)
            code = apkg_client_place_for(c->root, id, category ? category : d->e.category, place, sizeof place, v->where_why,
                                         sizeof v->where_why, &err);
        free(d);
        if (st != PKG_OK)
            return st;
        if (!code && !strcmp(place, c->root)) {
            v->where_why[0] = 0;
            return PKG_OK;
        }
    }
    if (!code)
        code = apkg_client_place_check(c->root, place, path, sizeof path, &there, &err);
    if (code)
        return view_error(e, code, err, id, c->root);
    if (!strcmp(path, c->root))
        return PKG_OK;
    for (size_t i = 0; i < v->nothers; i++)
        if (!strcmp(v->others[i]->root, path))
            v->dest = v->others[i];
    if (!v->dest) {
        /* A drawer apkg makes a place of when the installation is carried
         * out: until then it is planned as an empty one. */
        view *n = calloc(1, sizeof *n);
        if (!n || !more_places(v)) {
            free(n);
            return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
        }
        snprintf(n->c.root, sizeof n->c.root, "%s", path);
        n->fresh = 1;
        v->others[v->nothers++] = v->dest = &n->c;
        n->day.index = ak_copy(v->day.index ? v->day.index : "", v->day.index ? v->day.index_size : 0);
        n->day.index_size = v->day.index_size;
        if (!v->day.index) {
            free(n->day.index);
            n->day.index = NULL;
        }
        n->day.index_time = v->day.index_time;
        snprintf(n->day.target, sizeof n->day.target, "%s", v->day.target);
    } else if (V(v->dest)->partial) {
        V(v->dest)->partial = 0;
        view_reload(v->dest);
    }
    v->dest->progress = c->progress;
    v->dest->progress_user = c->progress_user;
    V(v->dest)->more = v->more;
    V(v->dest)->more_user = v->more_user;
    return PKG_OK;
}
static pkg_status choose(pkg_ctx *c, const char *index_path, const char *id, pkg_err *e) {
    return choose_for(c, index_path, id, NULL, e);
}
const char *view_destination(const pkg_ctx *c, const char **why) {
    const view *v = (const view *)c;
    *why = v->where_why;
    return v->dest ? v->dest->root : *v->where_why ? c->root : NULL;
}
pkg_status pkg_plan_install(pkg_ctx *c, const char *index_path, const char *id, pkg_install_plan *out, pkg_err *e) {
    rel_inst *inst = NULL;
    int ninst = 0;
    memset(out, 0, sizeof *out);
    V(c)->dest = NULL;
    FIND(c, id, e);
    if (recorded(c, id, NULL))
        return pkg_fail(e, PKG_E_EXISTS, "already installed", "Remove it first if you want to install it again.", id);
    pkg_status placed = choose(c, index_path, id, e);
    if (placed != PKG_OK)
        return placed;
    if (V(c)->dest)
        c = V(c)->dest;
    rel_plan *rp = malloc(sizeof *rp);
    if (!rp)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    pkg_status st = plan_for(c, index_path, id, 0, NULL, NULL, rp, &inst, &ninst, e);
    if (st == PKG_OK) {
        out->ok = rp->ok;
        out->status = rp->status;
        snprintf(out->why, sizeof out->why, "%s", rp->why);
        for (int i = 0; rp->ok && i < rp->nops && i < PKG_PLAN_OPS; i++) {
            pkg_plan_op *o = &out->ops[out->nops++];
            o->kind = rp->ops[i].kind == RELOP_DEP      ? PKG_OP_DEPENDENCY
                      : rp->ops[i].kind == RELOP_TARGET ? PKG_OP_INSTALL
                                                        : PKG_OP_REMOVE_REPLACED;
            snprintf(o->id, sizeof o->id, "%s", rp->ops[i].id);
            snprintf(o->version, sizeof o->version, "%s", rp->ops[i].version);
            o->revision = rp->ops[i].revision;
            snprintf(o->note, sizeof o->note, "%s", rp->ops[i].note);
        }
        out->extra = out->nops ? out->nops - 1 : 0;
    }
    free(rp);
    free(inst);
    return st;
}

/* ---- changing: one transaction of the engine --------------------------------- */

/* What a drawer held beside the record, taken before it goes. */
typedef struct {
    int read, n;
    pkg_verify_result v;
    vf_item *items;
} seen;
static pkg_status compare(pkg_ctx *, const char *, const char *tree, pkg_verify_result *, vf_item **, int *, pkg_err *);
typedef struct {
    pkg_ctx *c;
    const char *id;
    seen *drawer;
    const pkg_install_plan *shown;
    const ak_archive *archive; /* instead of an action of the client */
    int dry, asked, declined, removing;
    char *text;
    pm_plan plan;
} asking;
static apkg_event_action event(void *user, const apkg_event *ev) {
    asking *a = user;
    pkg_progress_ev p;
    char subject[PKG_MAXID * 4];
    int cancel = 0;
    if (!a->c->progress || ev->kind != APKG_EVENT_PROGRESS)
        return APKG_CONTINUE;
    snprintf(subject, sizeof subject, "%.*s", (int)ev->subject.size, ev->subject.data ? ev->subject.data : "");
    int cached = ev->message.size == strlen(APKG_CACHED_ARCHIVE) &&
                 !memcmp(ev->message.data, APKG_CACHED_ARCHIVE, ev->message.size);
    p.phase = a->removing                     ? "publish" /* no archive, nothing installed */
              : cached                        ? "cached"
              : ev->phase == APKG_PHASE_FETCH ? "download"
              : ev->phase == APKG_PHASE_CHECK ? "verify"
              : ev->phase == APKG_PHASE_STAGE ? "extract"
                                              : "publish";
    p.id = *subject ? subject : a->id;
    p.done = (unsigned long)ev->completed;
    p.total = ev->total.state == APKG_KNOWN ? (unsigned long)ev->total.value : 0;
    p.can_cancel = ev->cancellable;
    a->c->progress(a->c->progress_user, &p, &cancel);
    return cancel && ev->cancellable ? APKG_REQUEST_CANCEL : APKG_CONTINUE;
}
static int was_shown(const asking *a, const char *name) {
    if (!strcmp(a->id, name))
        return 1;
    for (int i = 0; a->shown && i < a->shown->nops; i++)
        if (!strcmp(a->shown->ops[i].id, name))
            return 1;
    return 0;
}
/* The plan has just listed the drawer it is about, each file with its sum,
 * and nothing has changed yet: that list is compared, not read once more. */
static void look(asking *a, const apkg_plan *plan) {
    ak_json j = {0};
    pkg_err ignored;
    char *tree = NULL;
    if (plan->changes && !ak_json_parse(plan->changes, strlen(plan->changes), &j)) {
        for (size_t i = 1; !tree && i < j.tokens[0].next; i = j.tokens[i].next)
            if (ak_equal(&j, ak_member(&j, (int)i, "name"), a->id))
                tree = ak_slice(&j, ak_member(&j, (int)i, "before"));
        ak_json_free(&j);
    }
    a->drawer->read = compare(a->c, a->id, tree, &a->drawer->v, &a->drawer->items, &a->drawer->n, &ignored) == PKG_OK;
    free(tree);
}
static int agree(void *user, const apkg_plan *plan, const char *text) {
    asking *a = user;
    int more = 0;
    if (a->drawer)
        look(a, plan);
    a->asked = 1;
    if (a->dry) {
        a->text = ak_copy(text, strlen(text));
        if (pm_plan_parse(text, &a->plan))
            memset(&a->plan, 0, sizeof a->plan);
        return 0;
    }
    /* A plan these words do not cover is asked about as it is. */
    if (pm_plan_parse(text, &a->plan))
        more = 1;
    else {
        for (int i = 0; i < a->plan.n; i++)
            more += a->plan.v[i].changed && !was_shown(a, a->plan.v[i].name);
        more += a->plan.overflow + a->plan.system;
    }
    if (!more)
        return 1;
    if (V(a->c)->more && V(a->c)->more(V(a->c)->more_user, text))
        return 1;
    a->declined = 1;
    return 0;
}
static apkg_status engine(asking *a, apkg_client_action action, apkg_result **r, apkg_error **err) {
    apkg_observer o = {event, a, NULL};
    if (a->archive)
        return ak_archive_install(a->c->root, a->archive, agree, a, &o, r, err);
    if (action != APKG_CLIENT_SOURCE_INSTALL)
        return apkg_client_apply(action, a->c->root, a->id, NULL, agree, a, &o, r, err);
    apkg_client_request q = {0};
    q.contract_version = APKG_CONTRACT_VERSION;
    q.struct_size = sizeof q;
    q.action = action;
    q.root = a->c->root;
    q.argument = a->id;
    q.confirm = agree;
    q.user = a;
    q.observer = &o;
    return apkg_client_request_apply(&q, r, err);
}
static pkg_status change_seen(pkg_ctx *c, const char *index_path, const char *id, apkg_client_action action,
                              const pkg_install_plan *plan, const ak_archive *archive, seen *drawer, pkg_err *e) {
    asking *a = calloc(1, sizeof *a);
    apkg_result *r = NULL;
    apkg_error *err = NULL;
    pkg_status st = PKG_OK;
    if (!a)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    if (index_path) {
        free(a);
        return pkg_fail(e, PKG_E_VERIFY, "a catalogue file can only be read",
                        "What is installed comes from the root's software sources, which are signed.", index_path);
    }
    if (V(c)->day.legacy) {
        free(a);
        return pkg_fail(e, PKG_E_IO, "arospkg 0.8 still manages this drawer", "Import its applications with: apkg import",
                        c->root);
    }
    a->c = c;
    a->id = id;
    a->shown = plan;
    a->drawer = drawer;
    a->archive = archive;
    a->removing = action == APKG_CLIENT_REMOVE;
    apkg_status code = engine(a, action, &r, &err);
    if (code == APKG_CANCELLED && a->declined) {
        apkg_error_free(err);
        st = pkg_fail(e, PKG_E_CANCELLED, "the plan was not accepted", "", id);
    } else if (code) {
        st = view_error(e, code, err, id, c->root);
        /* Refused before anything of the drawer was touched. */
        if (archive && !a->asked)
            e->detail[0] = 0;
        /* What is lacking is a record or an archive here, no offer of a
         * source and no room on the volume. */
        if (action == APKG_CLIENT_ROLLBACK_PACKAGE && (code == APKG_NOT_FOUND || code == APKG_INTEGRITY || strstr(e->summary, "earlier version")))
            e->detail[0] = 0;
        if (apkg_client_rejected())
            printf("\n%s\n", apkg_client_rejected());
    } else
        apkg_error_free(err);
    apkg_result_free(r);
    free(a);
    view_reload(c);
    return st;
}
static pkg_status change(pkg_ctx *c, const char *index_path, const char *id, apkg_client_action action,
                         const pkg_install_plan *plan, pkg_err *e) {
    return change_seen(c, index_path, id, action, plan, NULL, NULL, e);
}
/* After a change: what is in the place now, for when it is away. The next
 * change writes it if this cannot. */
static void noted(pkg_ctx *top, pkg_ctx *c) {
    V(top)->last = c;
    if (c != top)
        (void)apkg_client_place_note(top->root, c->root, NULL);
}
pkg_status pkg_install_plan_run(pkg_ctx *c, const char *index_path, pkg_install_plan *pl, pkg_stop stop, pkg_err *e) {
    int target = -1;
    (void)stop;
    if (!pl->ok)
        return pkg_fail(e, pl->status ? pl->status : PKG_E_REQUIRES, "the plan was refused", pl->why, "");
    for (int i = 0; i < pl->nops; i++)
        if (pl->ops[i].kind == PKG_OP_INSTALL)
            target = i;
    if (target < 0)
        return pkg_fail(e, PKG_E_IO, "the plan installs nothing", "", "");
    pkg_ctx *top = c;
    if (V(c)->dest) {
        c = V(c)->dest;
        apkg_error *err = NULL;
        apkg_status code = apkg_client_place_prepare(top->root, c->root, NULL, &err);
        if (code)
            return view_error(e, code, err, pl->ops[target].id, c->root);
        V(c)->fresh = 0;
    }
    /* All of it or nothing, unlike 0.8, where each package was one step. */
    pkg_status st = change(c, index_path, pl->ops[target].id, APKG_CLIENT_SOURCE_INSTALL, pl, e);
    noted(top, c);
    for (int i = 0; i < pl->nops; i++) {
        if (st != PKG_OK && i != target)
            continue;
        pl->ops[i].done = 1;
        pl->ops[i].status = st;
        if (st != PKG_OK)
            snprintf(pl->ops[i].error, sizeof pl->ops[i].error, "%s%s%.60s", e->summary, e->detail[0] ? ": " : "", e->detail);
    }
    return st;
}
/* Why `id` has nothing to upgrade to, from what is known here. */
static pkg_status upgrade_refused(pkg_ctx *c, const char *index_path, const char *id, pkg_err *e) {
    pkg_details *d = malloc(sizeof *d);
    char why[240];
    const char *state;
    pkg_status st = PKG_OK;
    if (!d)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    if (!recorded(c, id, NULL))
        st = pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    if (st == PKG_OK)
        st = pkg_details_get(c, index_path, id, d, e);
    if (st == PKG_OK && d->index_missing)
        st = pkg_fail(e, PKG_E_NOT_FOUND, "cannot read the catalogue", "Run apkg update to fetch one.", c->root);
    else if (st == PKG_OK && !d->in_index)
        st = pkg_fail(e, PKG_E_NOT_FOUND, "no such package in the catalogue", "", id);
    state = view_state(c, id);
    /* Only what is current or older is refused here: the engine says best
     * why any other offer cannot be taken. */
    if (st == PKG_OK && (!strcmp(state, "current") || !strcmp(state, "older") ||
                         (V(c)->day.legacy && !pkg_can_upgrade(&d->e, why, sizeof why)))) {
        if (pkg_can_upgrade(&d->e, why, sizeof why))
            snprintf(why, sizeof why, "the installed version is %s", strcmp(state, "older") ? "the one the catalogue offers" : "newer");
        st = pkg_fail(e, PKG_E_CONFLICT, "nothing to upgrade to", why, id);
    }
    free(d);
    return st;
}
pkg_status pkg_upgrade(pkg_ctx *c, const char *index_path, const char *id, pkg_stop stop, pkg_err *e) {
    pkg_ctx *top = c;
    char name[PKG_MAXID];
    FIND(c, id, e);
    id = spelled(c, id, name);
    if (!index_path && from_archives(c, id))
        return view_archive_install(top, id, e);
    pkg_status st = upgrade_refused(c, index_path, id, e);
    (void)stop;
    if (st == PKG_OK)
        st = change(c, index_path, id, APKG_CLIENT_SOURCE_INSTALL, NULL, e);
    noted(top, c);
    return st;
}
/* ---- an application from AROS Archives ------------------------------------------ */

static int from_archives(pkg_ctx *c, const char *id) {
    char source[64] = "";
    const char *txt = recorded(at(c, id), id, NULL);
    if (txt)
        record_text(txt, "source", source, sizeof source);
    return !strcmp(source, APKG_ARCHIVES_NAME);
}
int view_from_archives(pkg_ctx *c, const char *id) { return from_archives(c, id); }
/* How the installed one stands to what the index has now. */
static pkg_upd_state archive_state(pkg_ctx *c, const char *text, const ak_archive *a, char *why, size_t n) {
    char have[80], version[80], uploaded[24];
    (void)c;
    if (!a) {
        snprintf(why, n, "AROS Archives no longer lists it, or is disabled");
        return PKG_UPD_NOT_IN_INDEX;
    }
    record_text(text, "version", have, sizeof have);
    record_text(text, "uploaded", uploaded, sizeof uploaded);
    ak_archive_version(a, version);
    int order = ak_version_compare(have, version), later = a->date > strtoull(uploaded, NULL, 10);
    if (order == -1 || (!order && later)) {
        snprintf(why, n, "from AROS Archives, not signed");
        return PKG_UPD_CONFIRM;
    }
    if (order == 2 && later) {
        snprintf(why, n, "from AROS Archives, not signed; a later upload, but the versions cannot be compared");
        return PKG_UPD_INCOMPARABLE;
    }
    return order == 1 ? PKG_UPD_NEWER_INSTALLED : PKG_UPD_CURRENT;
}
static void archives_say(pkg_ctx *top, pkg_ctx *c, pkg_update_row *r) {
    const char *txt = recorded(c, r->id, NULL);
    if (!txt || !from_archives(c, r->id))
        return;
    const ak_archive *a = ak_archives_find(archives(top), r->id);
    r->why[0] = 0;
    r->state = archive_state(c, txt, a, r->why, sizeof r->why);
    if (r->state == PKG_UPD_INCOMPARABLE)
        r->state = PKG_UPD_CONFIRM;
    r->newer = r->state == PKG_UPD_CONFIRM;
    r->available_revision = 0;
    r->available_version[0] = 0;
    if (a) {
        char version[80];
        ak_archive_version(a, version);
        snprintf(r->available_version, sizeof r->available_version, "%s", version);
    }
}
/* The archives as rows of the one catalogue (PkgManager), and what is installed
 * from there and no longer listed. `state`: archive (to be installed),
 * archive-other (the name belongs to an application of another source),
 * archive-current, archive-update, archive-later (a later upload without an
 * order), archive-newer, archive-gone, archive-unavailable (another system),
 * archive-format (only to be downloaded), archive-data (icons, a theme or a
 * document: to be unpacked). */
static void archive_row(ak_buf *b, pkg_ctx *top, const char *id, const ak_archive *a, size_t *shown) {
    pkg_ctx *c = at(top, id);
    const char *txt = recorded(c, id, NULL), *state;
    int ours = txt && from_archives(c, id);
    char name[ARCHIVES_ID + 16], have[80] = "", version[80] = "", url[400] = "", day[11] = "", why[240] = "";
    if (a) {
        if (ours)
            snprintf(name, sizeof name, "%s", id);
        else
            view_archive_name(top, a, name, sizeof name);
        if (txt && !ours && strncmp(name, ARCHIVES_PREFIX, sizeof ARCHIVES_PREFIX - 1))
            snprintf(name, sizeof name, ARCHIVES_PREFIX "%s", id);
        ak_archive_version(a, version);
        ak_archive_url(a, url, sizeof url);
        ak_archive_date(a, day);
    } else
        snprintf(name, sizeof name, "%s", id);
    if (ours) {
        record_text(txt, "version", have, sizeof have);
        pkg_upd_state s = archive_state(c, txt, a, why, sizeof why);
        state = s == PKG_UPD_CONFIRM ? "archive-update" : s == PKG_UPD_INCOMPARABLE ? "archive-later"
              : s == PKG_UPD_NEWER_INSTALLED ? "archive-newer" : s == PKG_UPD_NOT_IN_INDEX ? "archive-gone" : "archive-current";
    } else
        state = a->compat == AK_COMPAT_DATA ? "archive-data" : a->compat != AK_COMPAT_YES ? "archive-unavailable" : txt ? "archive-other"
              : a->format == AK_ARCHIVE_OTHER ? "archive-format" : "archive";
    char number[24];
    snprintf(number, sizeof number, "%llu", a ? (unsigned long long)a->size : 0ull);
    const char *pairs[][2] = {
        {"name", name}, {"id", id}, {"state", state}, {"version", version}, {"installed_version", have},
        {"summary", a ? a->summary : ""}, {"category", a ? a->category : ""}, {"file", a ? a->file : ""},
        {"format", a ? ak_archive_format_word(a) : ""}, {"target_cpu", a ? a->cpu : ""}, {"target_abi", a ? a->abi : ""},
        {"uploaded", day}, {"url", url}, {"bytes", number}};
    ak_buf_add(b, (*shown)++ ? ",{" : "{");
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        ak_buf_add(b, "%s\"%s\":", i ? "," : "", pairs[i][0]);
        ak_put_text(b, pairs[i][1], strlen(pairs[i][1]));
    }
    ak_buf_add(b, "}");
}
int view_may_be_archive(const char *authority) {
    return !authority || !*authority || ak_authority_reserved(authority);
}
char *view_archive_rows(pkg_ctx *c, int all) {
    ak_archives *l = archives(c);
    ak_buf b = {0};
    size_t shown = 0, hidden = 0;
    b.max = 8u << 20;
    ak_buf_add(&b, "{\"results\":[");
    for (size_t i = 0, next; i < l->n; i = next) {
        /* One row per name: the build for this system, if there is one. */
        const ak_archive *a = &l->v[i];
        for (next = i + 1; next < l->n && !strcasecmp(l->v[next].id, l->v[i].id); next++)
            if (l->v[next].compat > a->compat)
                a = &l->v[next];
        if (!all && a->compat < AK_COMPAT_DATA && !from_archives(at(c, a->id), a->id)) {
            hidden++;
            continue;
        }
        archive_row(&b, c, a->id, a, &shown);
    }
    for (size_t k = 0; k <= V(c)->nothers; k++) {
        pkg_ctx *o = k ? V(c)->others[k - 1] : c;
        for (size_t i = 0; i < V(o)->day.nrecords; i++) {
            char id[256] = "";
            record_text(V(o)->day.records[i].text, "name", id, sizeof id);
            if (*id && from_archives(o, id) && !ak_archives_find(l, id))
                archive_row(&b, c, id, NULL, &shown);
        }
    }
    ak_buf_add(&b, "],\"hidden\":\"%zu\"}", hidden);
    if (b.bad) {
        free(b.data);
        return NULL;
    }
    return b.data;
}
/* Installs it, or takes the later one when it is installed from there. */
pkg_status view_archive_install(pkg_ctx *c, const char *id, pkg_err *e) {
    pkg_ctx *top = c;
    const ak_archive *a = ak_archives_find(archives(c), id);
    char why[240];
    if (!a)
        return pkg_fail(e, PKG_E_NOT_FOUND, ak_archives_enabled(c->root) ? "AROS Archives has no archive of this name now"
                                                                       : "AROS Archives is not enabled",
                        ak_archives_enabled(c->root) ? "" : "Enable it with: apkg sources enable \"" APKG_ARCHIVES_NAME "\"", id);
    char name[ARCHIVES_ID];
    snprintf(name, sizeof name, "%s", a->id);
    FIND(c, name, e);
    const char *txt = recorded(c, name, NULL);
    if (txt && !from_archives(c, name))
        return pkg_fail(e, PKG_E_EXISTS, "an application of this name is installed from another source",
                        "To use the one from AROS Archives, remove the installed one first. Files you changed or "
                        "added are kept.", name);
    if (txt) {
        pkg_upd_state state = archive_state(c, txt, a, why, sizeof why);
        if (state != PKG_UPD_CONFIRM && state != PKG_UPD_INCOMPARABLE)
            return pkg_fail(e, PKG_E_CONFLICT, "nothing to upgrade to",
                            state == PKG_UPD_CURRENT ? "The installed version is current." : "The installed version is newer.", name);
    } else {
        V(top)->dest = NULL;
        pkg_status st = choose_for(top, NULL, name, a->category, e);
        if (st != PKG_OK)
            return st;
        if (V(top)->dest) {
            apkg_error *err = NULL;
            c = V(top)->dest;
            apkg_status code = apkg_client_place_prepare(top->root, c->root, NULL, &err);
            if (code)
                return view_error(e, code, err, name, c->root);
            V(c)->fresh = 0;
        }
    }
    pkg_status st = change_seen(c, NULL, name, APKG_CLIENT_SOURCE_INSTALL, NULL, a, NULL, e);
    noted(top, c);
    if (c != top)
        view_reload(top);
    return st;
}
pkg_status pkg_rollback(pkg_ctx *c, const char *id, pkg_stop stop, pkg_err *e) {
    char why[240];
    char name[PKG_MAXID];
    pkg_ctx *top = c;
    (void)stop;
    FIND(c, id, e);
    id = spelled(c, id, name);
    if (V(c)->day.legacy && !pkg_can_rollback(c, id, why, sizeof why))
        return pkg_fail(e, PKG_E_NOT_FOUND, "nothing to roll back to", why, id);
    pkg_status st = change(c, NULL, id, APKG_CLIENT_ROLLBACK_PACKAGE, NULL, e);
    noted(top, c);
    return st;
}
int pkg_can_rollback(pkg_ctx *c, const char *id, char *why, size_t n) {
    c = at(c, id);
    if (!recorded(c, id, NULL)) {
        snprintf(why, n, "not installed");
        return 0;
    }
    if (V(c)->day.legacy) {
        char path[AK_PATH], leaf[300];
        snprintf(leaf, sizeof leaf, "db/previous/%s.json", id);
        if (ak_path(path, c->root, leaf) || ak_exists(path) != 1) {
            snprintf(why, n, "no upgrade of this package is recorded, or its record is gone");
            return 0;
        }
        return 1;
    }
    char version[256];
    apkg_status code = apkg_client_rollback_version(c->root, id, version, sizeof version);
    if (code)
        snprintf(why, n, code == APKG_NOT_FOUND ? "no upgrade of this package is recorded, or its record is gone"
                                                : "the history of this drawer cannot be read");
    return code == APKG_OK;
}

/* ---- the files ----------------------------------------------------------------- */

static void drawer_of(pkg_ctx *c, const char *id, char *out, size_t n) {
    char dir[PKG_MAXID] = "", leaf[AK_PATH];
    const char *txt = recorded(c, id, NULL);
    if (txt)
        record_text(txt, "dir", dir, sizeof dir);
    if (ak_path(leaf, c->root, dir[0] ? dir : id) || strlen(leaf) >= n)
        out[0] = 0;
    else
        strcpy(out, leaf);
}
/* The files of a record (contents) or of a live tree (files). -1 when it
 * cannot be read, -2 without memory. */
static int files_of(const char *text, const char *list, inv_ent **out, int *n) {
    js_tok *t;
    int nt = js_parse_alloc(text, strlen(text), &t, PKG_JSON_MAXTOK), at;
    *out = NULL;
    *n = 0;
    if (nt <= 0)
        return nt == JS_ENOMEM ? -2 : -1;
    at = js_member(text, t, nt, 0, list);
    if (at < 0 || t[at].type != JS_ARR) {
        free(t);
        return 0;
    }
    if (!(*out = calloc((size_t)t[at].size + 1, sizeof **out))) {
        free(t);
        return -2;
    }
    for (int el = js_child(t, nt, at); el >= 0; el = js_sibling(t, nt, el)) {
        inv_ent *f = &(*out)[*n];
        char type[16], size[24];
        member(text, t, nt, el, "type", type, sizeof type);
        if (*type && strcmp(type, "file"))
            continue;
        member(text, t, nt, el, "path", f->rel, sizeof f->rel);
        int name = js_member(text, t, nt, el, "path");
        if (!f->rel[0] && name >= 0 && t[name].type == JS_OBJ) {
            /* Bytes that are not UTF-8 (names.c). */
            char hex[2 * sizeof f->rel];
            member(text, t, nt, name, "value", hex, sizeof hex);
            size_t bytes = strlen(hex) / 2;
            if (bytes >= sizeof f->rel || ak_hex(hex, (unsigned char *)f->rel, bytes))
                bytes = 0;
            f->rel[bytes] = 0;
        }
        member(text, t, nt, el, "sha256", f->sha, sizeof f->sha);
        /* The engine writes numbers as strings. */
        member(text, t, nt, el, "size", size, sizeof size);
        f->size = *size ? atol(size) : js_long(text, t, js_member(text, t, nt, el, "size"), -1);
        if (f->rel[0])
            ++*n;
    }
    free(t);
    return 0;
}
static void icon_recorded(const char *txt, size_t len, char state[24], char want[65]) {
    js_tok *t;
    int nt = js_parse_alloc(txt, len, &t, PKG_JSON_MAXTOK), icon;
    if (nt <= 0)
        return;
    if ((icon = js_member(txt, t, nt, 0, "icon")) >= 0) {
        member(txt, t, nt, icon, "state", state, 24);
        member(txt, t, nt, icon, "sha256", want, 65);
    }
    free(t);
}
/* Where the drawer's icon came from: "installed" with its SHA-256, 0.8's
   "kept-existing" or "none", or "" when nothing is written down. */
static void icon_known(pkg_ctx *c, const char *id, char state[24], char want[65]) {
    char leaf[PKG_MAXID + 64], dir[AK_PATH], from[AK_PATH];
    unsigned char *raw = NULL;
    const char *txt;
    size_t len = 0;
    state[0] = want[0] = 0;
    if (!ak_root_data_path(c->root, "icons", dir, 0) && !ak_path(from, dir, id) && ak_exists(from) == 1 &&
        !ak_read(from, &raw, &len, 64) && len == 64) {
        memcpy(want, raw, 64);
        want[64] = 0;
        snprintf(state, 24, "installed");
    }
    free(raw);
    raw = NULL;
    if (!*state && (txt = recorded(c, id, NULL)))
        icon_recorded(txt, strlen(txt), state, want);
    if (!*state) {
        snprintf(leaf, sizeof leaf, ".apkg-legacy/db/installed/%s.json", id);
        if (!ak_path(from, c->root, leaf) && ak_exists(from) == 1 && !ak_read(from, &raw, &len, AK_MAX))
            icon_recorded((const char *)raw, len, state, want);
        free(raw);
    }
}
/* ROOT/<id>.info: made here (drawer_icon.c wrote its SHA-256 down), made by
 * arospkg 0.8 (its record is in the archive of the import), or somebody's. */
static void icon_verdict(pkg_ctx *c, const char *id, char *out, size_t n) {
    char state[24], want[65], sha[65] = "", leaf[PKG_MAXID + 64], path[AK_PATH];
    int there;
    snprintf(leaf, sizeof leaf, "%s.info", id);
    there = !ak_path(path, c->root, leaf) && ak_exists(path) == 1;
    icon_known(c, id, state, want);
    if (strcmp(state, "installed"))
        snprintf(out, n, "%s", there ? "kept-existing" : "none");
    else if (!there)
        snprintf(out, n, "missing");
    else
        snprintf(out, n, sha256_file(path, sha) == 0 && !strcmp(sha, want) ? "ours" : "changed locally");
}
/* `given`: the drawer as already read, or NULL to read it here. */
static pkg_status compare(pkg_ctx *c, const char *id, const char *given, pkg_verify_result *out, vf_item **items, int *nitems, pkg_err *e) {
    const char *txt = recorded(c, id, NULL);
    inv_ent *reg = NULL, *live = NULL;
    int nreg = 0, nlive = 0, n;
    char dest[PKG_MAXPATH], *tree = NULL;
    ak_identity identity;
    memset(out, 0, sizeof *out);
    *items = NULL;
    *nitems = 0;
    if (!txt)
        return pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    drawer_of(c, id, dest, sizeof dest);
    int rc = files_of(txt, "contents", &reg, &nreg);
    if (!rc && given)
        rc = strcmp(given, "null") ? files_of(given, "files", &live, &nlive) : 0;
    else if (!rc && ak_exists(dest) == 1) {
        if (ak_tree_read(dest, INDEX_LIMIT, &tree, &identity)) {
            free(reg);
            return pkg_fail(e, PKG_E_IO, "cannot read the drawer", "", dest);
        }
        rc = files_of(tree, "files", &live, &nlive);
    }
    free(tree);
    n = nreg + nlive + 1;
    if (rc || !(*items = malloc(sizeof **items * (size_t)n)) ||
        (n = verify_classify(reg, nreg, live, nlive, *items, n, &out->ok, &out->changed, &out->missing, &out->unknown)) < 0) {
        free(reg);
        free(live);
        free(*items);
        *items = NULL;
        return pkg_fail(e, rc == -1 ? PKG_E_IO : PKG_E_NOMEM, rc == -1 ? "the file list cannot be read" : "out of memory", "", id);
    }
    free(reg);
    free(live);
    *nitems = n;
    icon_verdict(c, id, out->icon, sizeof out->icon);
    return PKG_OK;
}
pkg_status pkg_verify(pkg_ctx *c, const char *id, pkg_verify_result *out, char **listing, pkg_err *e) {
    vf_item *items;
    ak_buf b = {0};
    int n;
    FIND(c, id, e);
    pkg_status st = compare(c, id, NULL, out, &items, &n, e);
    if (listing)
        *listing = NULL;
    if (st != PKG_OK || !listing)
        goto done;
    b.max = INDEX_LIMIT;
    ak_buf_add(&b, "%s", "");
    for (int i = 0; i < n; i++)
        ak_buf_add(&b, "%-18s %s\n", verify_statename(items[i].state), items[i].rel);
    if (b.bad) {
        free(b.data);
        st = pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    } else
        *listing = b.data;
done:
    free(items);
    return st;
}
pkg_status pkg_remove(pkg_ctx *c, const char *id, pkg_stop stop, pkg_err *e) {
    char name[PKG_MAXID];
    pkg_ctx *top = c;
    FIND(c, id, e);
    id = spelled(c, id, name);
    pkg_removal *r = &c->removal;
    seen was = {0};
    char dest[PKG_MAXPATH], path[AK_PATH], icon[AK_PATH], leaf[PKG_MAXID + 8];
    (void)stop;
    memset(r, 0, sizeof *r);
    if (!recorded(c, id, NULL))
        return pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    drawer_of(c, id, dest, sizeof dest);
    snprintf(leaf, sizeof leaf, "%s.info", id);
    int had_icon = !ak_path(icon, c->root, leaf) && ak_exists(icon) == 1;
    /* What stays is known from the state before: read first, said after. */
    pkg_status st = change_seen(c, NULL, id, APKG_CLIENT_REMOVE, NULL, NULL, &was, e);
    vf_item *items = was.items;
    int read = was.read, n = was.n;
    if (st == PKG_OK) {
        for (int i = 0; read && i < n; i++) {
            if ((items[i].state != VF_CHANGED && items[i].state != VF_UNKNOWN) || ak_path(path, dest, items[i].rel) ||
                ak_exists(path) != 1)
                continue;
            if (items[i].state == VF_CHANGED) {
                r->kept++;
                if (r->named < 10)
                    snprintf(r->names[r->named++], sizeof r->names[0], "%s", items[i].rel);
            } else {
                r->others++;
                if (r->others_named < 10)
                    snprintf(r->other_names[r->others_named++], sizeof r->other_names[0], "%s", items[i].rel);
            }
        }
        if (ak_exists(dest) == 1)
            snprintf(r->dir, sizeof r->dir, "%s", dest);
        if (had_icon && read && !strcmp(was.v.icon, "changed locally") && ak_exists(icon) == 1 && !r->dir[0])
            snprintf(r->icon, sizeof r->icon, "%s", icon);
    }
    noted(top, c);
    free(items);
    return st;
}

/* ---- dry runs ------------------------------------------------------------------- */

typedef struct { char *p; size_t len, cap; } rep;
static void rep_add(rep *r, const char *fmt, ...)
{
    va_list ap; int n;
    if (!r->p) { r->cap = 8192; r->p = (char *)malloc(r->cap); if (!r->p) return; r->p[0] = 0; }
    for (;;) {
        va_start(ap, fmt); n = vsnprintf(r->p + r->len, r->cap - r->len, fmt, ap); va_end(ap);
        if (n < 0) return;
        if ((size_t)n < r->cap - r->len) { r->len += (size_t)n; return; }
        { char *q = (char *)realloc(r->p, r->cap * 2); if (!q) return; r->p = q; r->cap *= 2; }
    }
}


static void needs(pkg_ctx *c, const char *index_path, const char *id, rep *r) {
    char lines[2048], *p = lines;
    pkg_err ignored;
    memset(&ignored, 0, sizeof ignored);
    if (pkg_requirements(c, index_path, id, lines, sizeof lines, &ignored) != PKG_OK)
        return;
    while (*p) {
        char *end = strchr(p, '\n');
        rep_add(r, "  requires %.*s\n", (int)(end ? end - p : (long)strlen(p)), p);
        p = end ? end + 1 : p + strlen(p);
    }
}
/* The engine's own plan, in 0.8's words. */
static pkg_status engine_plan(pkg_ctx *c, const char *id, apkg_client_action action, const char *op, const char *have,
                              rep *r, pkg_err *e) {
    asking *a = calloc(1, sizeof *a);
    apkg_result *res = NULL;
    apkg_error *err = NULL;
    pkg_status st = PKG_OK;
    if (!a)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    a->c = c;
    a->id = id;
    a->dry = 1;
    apkg_status code = engine(a, action, &res, &err);
    if (code != APKG_CANCELLED || !a->asked) {
        if (code)
            st = view_error(e, code, err, id, c->root);
        else
            rep_add(r, "no changes needed: %s\n", id);
    } else {
        apkg_error_free(err);
        if (!a->plan.n && a->text)
            rep_add(r, "%s", a->text);
        for (int i = 0; i < a->plan.n; i++) {
            const pm_plan_pkg *p = &a->plan.v[i];
            char to[80];
            if (!p->changed)
                continue;
            rev_label(to, sizeof to, p->version, (long)p->revision > 1 ? (long)p->revision : 0);
            if (!p->selected)
                rep_add(r, "would remove %s %s\n", p->name, to);
            else if (!strcmp(p->name, id) && *have)
                rep_add(r, "would %s %s: %s -> %s\n", op, id, have, to);
            else
                rep_add(r, "would install %s %s\n", p->name, to);
            rep_add(r, "  %d add, %d replace, %d remove, %d kept\n", p->create, p->replace, p->remove, p->preserve);
        }
        for (int i = 0; i < a->plan.nreq; i++)
            rep_add(r, "  %s\n", a->plan.req[i]);
    }
    apkg_result_free(res);
    free(a->text);
    free(a);
    return st;
}
pkg_status pkg_dry_run(pkg_ctx *c, const char *index_path, const char *op, const char *id, int allow_fetch,
                       char **report, pkg_err *e) {
    rep r = {0};
    pkg_details *d = malloc(sizeof *d);
    char have[80] = "", offered[80] = "", why[240];
    pkg_status st = PKG_OK;
    *report = NULL;
    if (!d)
        return pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
    memset(d, 0, sizeof *d);
    st = away(c, id, e);
    if (st != PKG_OK) {
        free(d);
        return st;
    }
    if (!strcmp(op, "install") && V(c)->dest)
        c = V(c)->dest;
    else
        c = at(c, id);
    int install = !strcmp(op, "install"), upgrade = !strcmp(op, "upgrade"), remove = !strcmp(op, "remove");
    const char *there = recorded(c, id, NULL);
    rep_add(&r, "dry run: %s %s; nothing will be changed\n", op, id);
    if (c->pending)
        rep_add(&r, "note: %d interrupted operation(s), not recovered by a dry run; this plan may change.\n"
                    "      To recover first: apkg doctor --retry\n", c->pending);
    if (!install && !there)
        st = pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    else if (install && there)
        rep_add(&r, "already installed; an install would be refused\n");
    else {
        if (install || upgrade || there)
            st = pkg_details_get(c, index_path, id, d, e);
        if (st == PKG_OK && d->e.installed)
            rev_label(have, sizeof have, d->e.installed_version, d->e.installed_revision);
        if (st == PKG_OK && d->in_index)
            rev_label(offered, sizeof offered, d->e.version, d->e.revision);
        if (st == PKG_OK && (install || upgrade) && !d->in_index)
            st = pkg_fail(e, PKG_E_NOT_FOUND, d->index_missing ? "no catalogue; run apkg update first" : "no such package in the catalogue", "", id);
        if (st != PKG_OK)
            ;
        else if (remove) {
            pkg_verify_result v;
            char *listing = NULL;
            st = pkg_verify(c, id, &v, &listing, e);
            if (st == PKG_OK) {
                pkg_err need;
                rep_add(&r, "installed: %s %s\n", id, have);
                rep_add(&r, "would remove %d file(s) that are as installed\n", v.ok);
                rep_add(&r, "would keep %d file(s) changed locally, and report them\n", v.changed);
                rep_add(&r, "would leave %d file(s) that are not the package's\n", v.unknown);
                if (v.missing)
                    rep_add(&r, "%d file(s) already missing\n", v.missing);
                if (!strcmp(v.icon, "ours"))
                    rep_add(&r, "drawer icon: would delete (ours, unchanged)\n");
                else if (!strcmp(v.icon, "changed locally"))
                    rep_add(&r, "drawer icon: changed locally, would keep\n");
                else if (!strcmp(v.icon, "kept-existing"))
                    rep_add(&r, "drawer icon: was there before the install, would not touch\n");
                rep_add(&r, "%s", listing);
                memset(&need, 0, sizeof need);
                if (check_remove(c, id, &need) != PKG_OK)
                    rep_add(&r, "would be refused: %s: %s\n", need.summary, need.detail);
            }
            free(listing);
        } else if (upgrade && !pkg_can_upgrade(&d->e, why, sizeof why))
            rep_add(&r, "%s %s: not possible: %s\n", op, id, why);
        else if (install || upgrade) {
            char where[PKG_MAXPATH];
            if (install)
                rep_add(&r, "would install %s %s from %s (%ld bytes)\n", id, offered, d->url, d->e.size);
            else
                rep_add(&r, "would upgrade %s: %s -> %s, from %s (%ld bytes)\n", id, have, offered, d->url, d->e.size);
            if (d->compat != PKG_COMPAT_NATIVE)
                rep_add(&r, "would be refused: it is %s\n", d->compat_why);
            else {
                needs(c, index_path, id, &r);
                drawer_of(c, id, where, sizeof where);
                if (install && *where && ak_exists(where) == 1)
                    rep_add(&r, "note: %s already exists; files in it that are not the package's stay\n", where);
                if (allow_fetch && !index_path && !V(c)->day.legacy && !V(c)->fresh)
                    st = engine_plan(c, id, APKG_CLIENT_SOURCE_INSTALL, op, have, &r, e);
                else
                    rep_add(&r, "plan incomplete: which files change is known from the archive; --fetch may download it\n");
            }
        } else if (V(c)->day.legacy)
            rep_add(&r, pkg_can_rollback(c, id, why, sizeof why) ? "roll back %s: possible after the import (apkg import)\n"
                                                                 : "roll back %s: not possible: %s\n", id, why);
        else
            st = engine_plan(c, id, APKG_CLIENT_ROLLBACK_PACKAGE, "roll back", have, &r, e);
    }
    free(d);
    if (st != PKG_OK) {
        free(r.p);
        return st;
    }
    rep_add(&r, "dry run: nothing was changed\n");
    *report = r.p;
    return r.p ? PKG_OK : pkg_fail(e, PKG_E_NOMEM, "out of memory", "", id);
}

int view_would_change(pkg_ctx *c, const char *index_path, const char *op, const char *id) {
    char why[240];
    pkg_err e;
    memset(&e, 0, sizeof e);
    if (!id) {
        pkg_updates u;
        if (pkg_updates_get(c, index_path, 0, &u, &e) != PKG_OK)
            return 0;
        int n = u.ready;
        pkg_updates_free(&u);
        return n > 0;
    }
    if (!strcmp(op, "remove"))
        return recorded(at(c, id), id, NULL) != NULL;
    if (!strcmp(op, "rollback"))
        return pkg_can_rollback(c, id, why, sizeof why);
    if (!strcmp(op, "upgrade"))
        return upgrade_refused(c, index_path, id, &e) == PKG_OK;
    pkg_install_plan *pl = calloc(1, sizeof *pl);
    int ok = pl && pkg_plan_install(c, index_path, id, pl, &e) == PKG_OK && pl->ok;
    free(pl);
    return ok;
}

/* ---- doctor and the lock --------------------------------------------------------- */

pkg_status pkg_doctor(pkg_ctx *c, char **out, pkg_err *e) {
    rep r = {0};
    char folder[AK_PATH], op[AK_PATH], path[AK_PATH];
    struct dirent *f;
    DIR *dir;
    int open_ = 0, left = 0;
    rep_add(&r, "root      %s\n", c->root);
    if (V(c)->pending_root) {
        rep_add(&r, "\ntransaction interrupted\n"
                    "  do        apkg doctor --retry, then read this again\n");
        open_ = 1;
    }
    if (V(c)->day.legacy && !ak_path(folder, c->root, "db/transactions") && (dir = opendir(folder))) {
        while ((f = readdir(dir))) {
            char what[16] = "?", name[PKG_MAXID] = "?";
            unsigned char *raw = NULL;
            size_t n;
            if (f->d_name[0] == '.' || ak_path(op, folder, f->d_name))
                continue;
            open_++;
            rep_add(&r, "\ntransaction %s\n", f->d_name);
            if (ak_path(path, op, "000-plan.json") || ak_read(path, &raw, &n, AK_MAX)) {
                rep_add(&r, "  plan      UNREADABLE\n"
                            "  meaning   recovery cannot know what was intended, so it\n"
                            "            stops and keeps everything.\n"
                            "  do        inspect %s by hand; nothing here was cleaned up\n", op);
                continue;
            }
            record_text((char *)raw, "op", what, sizeof what);
            record_text((char *)raw, "package", name, sizeof name);
            free(raw);
            int done = !ak_path(path, op, "005-commit") && ak_exists(path) == 1;
            rep_add(&r, "  operation %s %s\n  commit    %s\n", what, name,
                    done ? "present (will be finished)"
                    : !strcmp(what, "remove") ? "absent (remove rolls FORWARD)" : "absent (rolls back)");
            rep_add(&r, "  do        start that arospkg 0.8 again; it finishes the operation,\n"
                        "            then import its applications with: apkg import\n");
        }
        closedir(dir);
    }
    for (size_t i = 0; i < V(c)->nothers; i++) {
        rep_add(&r, "place     %s\n", V(c)->others[i]->root);
        if (V(V(c)->others[i])->pending_root)
            rep_add(&r, "\ntransaction interrupted\n"
                        "  do        apkg doctor --retry, then read this again\n");
    }
    for (char *p = V(c)->places; p && *p; p += strcspn(p, "\n"), p += *p == '\n') {
        size_t n = strcspn(p, "\t\n");
        if (!strncmp(p + n, "\taway\t", 6))
            rep_add(&r, "place     %.*s: not available now; it holds %.*s\n", (int)n, p, (int)strcspn(p + n + 6, "\n"), p + n + 6);
    }
    if (!open_)
        rep_add(&r, "\nno unresolved transactions\n");
    if (V(c)->day.legacy && !ak_path(folder, c->root, "db/doctor") && (dir = opendir(folder))) {
        while ((f = readdir(dir)))
            if (f->d_name[0] != '.') {
                if (!left++)
                    rep_add(&r, "\nremovals that left files behind:\n");
                rep_add(&r, "  db/doctor/%s\n", f->d_name);
            }
        closedir(dir);
    }
    *out = r.p;
    return r.p ? PKG_OK : pkg_fail(e, PKG_E_NOMEM, "out of memory", "", "");
}
/* The engine's own lock ends with the program that holds it: only 0.8 could
 * leave one behind. */
pkg_status pkg_unlock(const char *root, pkg_err *e) {
    char path[AK_PATH];
    if (ak_path(path, root, "db/lock.owner") || ak_exists(path) != 1)
        return pkg_fail(e, PKG_E_NOT_FOUND, "no lock is held", "", root);
    if (unlink(path))
        return pkg_fail(e, PKG_E_IO, "cannot remove the lock", "", path);
    return PKG_OK;
}

/* ---- starting and opening --------------------------------------------------------- */

#ifdef __AROS__
#ifndef APKG_RELEASE_UPDATE /* it links the real one */
/* launch.c asks for these only for a name, and is given a drawer. */
void registry_path(pkg_ctx *c, const char *id, char *out, size_t n) {
    (void)c;
    (void)id;
    if (n)
        out[0] = 0;
}
#endif
#else
const char *pkg_run_word(pkg_run_state s) {
    static const char *const words[] = {"ready", "no-description", "invalid", "missing", "incompatible", "requires", "not-installed"};
    return words[s];
}
/* Elsewhere than on AROS nothing starts; the description is still read. */
pkg_status pkg_app_info_get(pkg_ctx *c, const char *what, pkg_app_info *a, pkg_err *e) {
    char path[AK_PATH], why[300] = "";
    unsigned char *raw = NULL;
    size_t len;
    app_desc d;
    req_ent reqs[MAXREQ];
    int nreq = 0;
    (void)c;
    (void)e;
    memset(a, 0, sizeof *a);
    snprintf(a->requirements, sizeof a->requirements, "none");
    snprintf(a->drawer, sizeof a->drawer, "%s", what);
    if (ak_exists(what) != 1) {
        a->state = PKG_RUN_NOT_INSTALLED;
        snprintf(a->why, sizeof a->why, "That drawer is not there.");
    } else if (ak_path(path, what, PKG_APP_FILE) || ak_read(path, &raw, &len, (size_t)PKG_APP_MAXSIZE)) {
        a->state = PKG_RUN_NO_DESCRIPTION;
        snprintf(a->why, sizeof a->why, "It has no launch information (application.json). Open its drawer to see the "
                                        "files.");
    } else if (app_parse((char *)raw, len, &d, reqs, MAXREQ, &nreq, why, sizeof why)) {
        a->state = PKG_RUN_INVALID;
        snprintf(a->why, sizeof a->why, "%.230s", why);
    } else {
        a->launch = d.launch;
        snprintf(a->id, sizeof a->id, "%s", d.id);
        snprintf(a->name, sizeof a->name, "%s", d.name);
        snprintf(a->version, sizeof a->version, "%s", d.version);
        a->revision = d.revision;
        if (!ak_path(path, what, d.launch.executable))
            snprintf(a->program, sizeof a->program, "%.500s", path);
        a->state = ak_exists(a->program) == 1 ? PKG_RUN_READY : PKG_RUN_MISSING;
        snprintf(a->why, sizeof a->why, a->state == PKG_RUN_READY ? "Starts as a Shell command." : "Its program is missing.");
    }
    free(raw);
    return PKG_OK;
}
pkg_status pkg_run(pkg_ctx *c, const char *what, const char *const *args, int nargs, int flags, pkg_run_result *r,
                   pkg_err *e) {
    (void)c;
    (void)args;
    (void)nargs;
    (void)flags;
    memset(r, 0, sizeof *r);
    return pkg_fail(e, PKG_E_LAUNCH, "AROS execution is unavailable on this host", "", what);
}
#endif
/* The package's one application.json: beside its files, or in the drawer the
 * author put the program in. */
static int app_drawer(pkg_ctx *c, const char *id, char *out, size_t n) {
    const char *txt = recorded(c, id, NULL);
    inv_ent *f = NULL;
    int count = 0, found = 0;
    char container[PKG_MAXPATH], path[AK_PATH];
    drawer_of(c, id, container, sizeof container);
    snprintf(out, n, "%s", container);
    if (!txt || files_of(txt, "contents", &f, &count))
        return -1;
    for (int i = 0; i < count; i++) {
        char *leaf = strrchr(f[i].rel, '/');
        if (strcmp(leaf ? leaf + 1 : f[i].rel, PKG_APP_FILE) || found++)
            continue;
        if (leaf) {
            *leaf = 0;
            if (!ak_path(path, container, f[i].rel) && strlen(path) < n)
                strcpy(out, path);
        }
    }
    free(f);
    return found > 1 ? 1 : 0;
}
pkg_status view_app(pkg_ctx *c, const char *what, pkg_app_info *a, pkg_err *e) {
    char drawer[PKG_MAXPATH], id[PKG_MAXID];
    if (strpbrk(what, ":/"))
        return pkg_app_info_get(NULL, what, a, e);
    memset(a, 0, sizeof *a);
    snprintf(a->requirements, sizeof a->requirements, "none");
    snprintf(a->id, sizeof a->id, "%s", what);
    snprintf(a->name, sizeof a->name, "%s", what);
    FIND(c, what, e);
    const char *txt = recorded(c, what, NULL);
    if (!txt) {
        a->state = PKG_RUN_NOT_INSTALLED;
        snprintf(a->why, sizeof a->why, "It is not installed.");
        return PKG_OK;
    }
    int many = app_drawer(c, what, drawer, sizeof drawer);
    if (ak_exists(drawer) != 1) {
        a->state = PKG_RUN_NOT_INSTALLED;
        snprintf(a->drawer, sizeof a->drawer, "%s", drawer);
        snprintf(a->why, sizeof a->why, "The drawer recorded for it is not there; it was moved or deleted outside apkg.");
        return PKG_OK;
    }
    if (many > 0) {
        a->state = PKG_RUN_INVALID;
        snprintf(a->drawer, sizeof a->drawer, "%s", drawer);
        snprintf(a->why, sizeof a->why, "It contains more than one application. Open its drawer to see the files.");
        return PKG_OK;
    }
    pkg_status st = pkg_app_info_get(NULL, drawer, a, e);
    snprintf(id, sizeof id, "%s", a->id);
    snprintf(a->id, sizeof a->id, "%s", what);
    if (!*a->name || a->state == PKG_RUN_NO_DESCRIPTION)
        snprintf(a->name, sizeof a->name, "%s", what);
    if (*id && !same_id(id, what)) {
        a->state = PKG_RUN_INVALID;
        snprintf(a->why, sizeof a->why, "Its application.json describes \"%s\", not \"%s\".", id, what);
    }
    return st;
}
pkg_status view_run(pkg_ctx *c, const char *what, const char *const *args, int nargs, int flags, pkg_run_result *r,
                    pkg_err *e) {
    pkg_app_info a;
    memset(r, 0, sizeof *r);
    if (strpbrk(what, ":/"))
        return pkg_run(NULL, what, args, nargs, flags, r, e);
    pkg_status st = view_app(c, what, &a, e);
    if (st != PKG_OK)
        return st;
    if (a.state == PKG_RUN_NOT_INSTALLED)
        return pkg_fail(e, PKG_E_NOT_FOUND, "not installed", a.why, what);
    if (a.state == PKG_RUN_INVALID)
        return pkg_fail(e, PKG_E_LAUNCH, "it cannot be started as described", a.why, a.drawer);
    return pkg_run(NULL, a.drawer, args, nargs, flags, r, e);
}
pkg_status pkg_open_folder(pkg_ctx *c, const char *id, char *where, size_t n, pkg_err *e) {
    if (n)
        where[0] = 0;
    FIND(c, id, e);
    if (!recorded(c, id, NULL))
        return pkg_fail(e, PKG_E_NOT_FOUND, "not installed", "", id);
    drawer_of(c, id, where, n);
    if (ak_exists(where) != 1)
        return pkg_fail(e, PKG_E_NOT_FOUND, "the drawer recorded for it is not there",
                        "It was moved or deleted outside apkg.", where);
#ifdef __AROS__
    /* A bare name would search the command path. */
    if (!strchr(where, ':'))
        return pkg_fail(e, PKG_E_IO, "the recorded location is not a full path", "", where);
    struct Library *WorkbenchBase = OpenLibrary((CONST_STRPTR) "workbench.library", 44);
    if (!WorkbenchBase)
        return pkg_fail(e, PKG_E_IO, "there is no desktop to open it with", "workbench.library 44 is not available.", where);
    BOOL ok = OpenWorkbenchObjectA((STRPTR)where, NULL);
    CloseLibrary(WorkbenchBase);
    if (!ok)
        return pkg_fail(e, PKG_E_IO, "the desktop did not open the drawer", "Is Wanderer (or another desktop) running?", where);
#endif
    return PKG_OK;
}
