/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * ARexx answers with the fields of arospkg 0.8 (pm_view.h). */
#include "../../../../src/apkg/view.h"
#include "../../../../src/apkg/everyday.h"
#include "pm_view.h"
#include "pm_status.h"
#include "rexxcmd.h"
#include "../libpkg/updates.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int refused(const pkg_err *e, pkg_status st, char *out, size_t n)
{
    snprintf(out, n, "%s %s%s%s", rx_statusword(st), e->summary, e->detail[0] ? ": " : "", e->detail);
    return RX_RC_ERROR;
}

/* The last reading, kept until pm_view_forget: the same drawer is asked about
   many times by one script. It is read only and holds no lock. */
static pkg_ctx *kept;
static char kept_root[PKG_MAXPATH];
void pm_view_forget(void)
{
    if (kept) pkg_close(kept);
    kept = NULL;
}
static void done_with(pkg_ctx *c)
{
    if (c && c != kept) pkg_close(c);
}
static pkg_ctx *opened(const char *root, char *out, size_t n, int *rc)
{
    pkg_ctx *c = NULL;
    pkg_err e;
    pkg_status st;
    if (kept && !strcmp(kept_root, root)) return kept;
    pm_view_forget();
    memset(&e, 0, sizeof e);
    st = pkg_open(root, PKG_OPEN_READ, &c, &e);
    if (st == PKG_OK && view_unreadable(c)) {
        pkg_close(c);
        c = NULL;
        snprintf(out, n, "UNRESOLVED an operation was interrupted; run apkg doctor --retry in a Shell");
        *rc = RX_RC_ERROR;
    } else if (st != PKG_OK) *rc = refused(&e, st, out, n);
    if (c) { kept = c; snprintf(kept_root, sizeof kept_root, "%s", root); }
    return c;
}

const char *pm_view_fields(void) { return rx_entry_fields(); }

int pm_view_has_field(const char *name, size_t len)
{
    const char *p = rx_entry_fields();
    while (*p) {
        size_t k = strcspn(p, " ");
        if (k == len && !strncmp(p, name, k)) return 1;
        p += k;
        while (*p == ' ') p++;
    }
    return 0;
}

int pm_view_info(const char *root, const char *id, const char *field, char *out, size_t n)
{
    int rc = 0, up = 0, back = 0, got;
    char why[600];
    pkg_err e;
    pkg_details *d;
    pkg_ctx *c;
    if (field && *field && !pm_view_has_field(field, strlen(field))) return -1;
    if (!(c = opened(root, out, n, &rc))) return rc;
    if (!(d = (pkg_details *)calloc(1, sizeof *d))) {
        done_with(c);
        snprintf(out, n, "NOMEM not enough memory");
        return RX_RC_ERROR;
    }
    memset(&e, 0, sizeof e);
    if (pkg_details_get(c, NULL, id, d, &e) != PKG_OK) {
        snprintf(out, n, "NOTFOUND %s is neither in the catalogue nor installed", id);
        rc = RX_RC_ERROR;
    } else {
        if (d->e.installed) {
            /* Both cost a plan or a comparison: only when they are asked for. */
            int all = !field || !*field;
            if (all || !strcmp(field, "canupgrade")) {
                pkg_updates u;
                pkg_err ue;
                memset(&ue, 0, sizeof ue);
                if (pkg_updates_get(c, NULL, 1, &u, &ue) == PKG_OK) {
                    const pkg_update_row *r = pkg_updates_find(&u, d->e.id);
                    up = r && r->state == PKG_UPD_AVAILABLE;
                    pkg_updates_free(&u);
                }
            }
            if (all || !strcmp(field, "canrollback")) back = pkg_can_rollback(c, d->e.id, why, sizeof why);
        }
        got = rx_format_entry(&d->e, up, back, pkg_compat_word(d->compat), d->requirements, field, out, n);
        if (got == -1) rc = -1;
        else if (got) {
            snprintf(out, n, "TOOLONG ask for one FIELD at a time");
            rc = RX_RC_ERROR;
        }
    }
    free(d);
    done_with(c);
    return rc;
}

int pm_view_requirements(const char *root, const char *id, char *out, size_t n)
{
    int rc = 0;
    size_t k;
    pkg_err e;
    pkg_status st;
    pkg_ctx *c = opened(root, out, n, &rc);
    if (!c) return rc;
    memset(&e, 0, sizeof e);
    st = pkg_requirements(c, NULL, id, out, n, &e);
    done_with(c);
    if (st == PKG_E_NOT_FOUND) {
        snprintf(out, n, "NOTFOUND %s is not in the catalogue", id);
        return RX_RC_ERROR;
    }
    if (st != PKG_OK) return refused(&e, st, out, n);
    for (k = strlen(out); k && out[k - 1] == '\n';) out[--k] = 0;
    return 0;
}

int pm_view_outdated(const char *root, char *out, size_t n)
{
    int rc = 0;
    pkg_err e;
    pkg_status st;
    pkg_updates u;
    pkg_ctx *c = opened(root, out, n, &rc);
    if (!c) return rc;
    memset(&e, 0, sizeof e);
    st = pkg_updates_get(c, NULL, 1, &u, &e);
    done_with(c);
    if (st != PKG_OK) return refused(&e, st, out, n);
    if (rx_format_updates(&u, out, n) != 0) {
        snprintf(out, n, "TOOLONG the answer does not fit in one ARexx result");
        rc = RX_RC_ERROR;
    }
    pkg_updates_free(&u);
    return rc;
}

const char *pm_view_error_code(int status, const char *message, int run)
{
    switch (status) {
    case APKG_OK: case APKG_CANCELLED: return "";
    case APKG_BUSY: return "LOCKED";
    case APKG_STALE: return "STALE";
    case APKG_RECOVERY_REQUIRED: return "UNRESOLVED";
    case APKG_NOT_FOUND: return run ? "CANNOTRUN" : "NOTFOUND";
    case APKG_CONFLICT: case APKG_TARGET: return "CONFLICT";
    case APKG_INTEGRITY: case APKG_SIGNATURE: case APKG_TRUST: return "VERIFY";
    case APKG_NETWORK: return "NETWORK";
    case APKG_DEPENDENCY: return message && strstr(message, "needs it") ? "REQUIRED" : "REQUIRES";
    case APKG_REQUIREMENT: return "REQUIRES";
    case APKG_POLICY: return "NOTALLOWED";
    case APKG_NOMEM: return "NOMEM";
    case APKG_IO: return run ? "CANNOTRUN" : "IO";
    }
    return run ? "CANNOTRUN" : "FAILED";
}

static int count_of(const char *report, const char *name, unsigned long long *out)
{
    char key[24];
    const char *p;
    snprintf(key, sizeof key, "\n%s ", name);
    if (!report || !(p = strstr(report, key))) return -1;
    p += strlen(key);
    if (*p < '0' || *p > '9') return -1;
    *out = strtoull(p, NULL, 10);
    return 0;
}

int pm_view_verified(const char *report, char *out, size_t n)
{
    unsigned long long ok, changed, edited = 0, missing, unknown = 0;
    out[0] = 0;
    if (count_of(report, "ok", &ok) || count_of(report, "changed", &changed) || count_of(report, "missing", &missing)) return -1;
    count_of(report, "edited", &edited);
    count_of(report, "unknown", &unknown);
    snprintf(out, n, "%llu as installed, %llu changed locally, %llu missing, %llu not the package's", ok, changed + edited,
             missing, unknown);
    return 0;
}

/* ---- a drawer of arospkg 0.8, read without importing it ---------------------- */

typedef struct { char *text; size_t len, cap; int bad; } grow;
static void put(grow *g, const char *s, int quote)
{
    for (; *s; s++) {
        if (g->len + 8 > g->cap) {
            size_t cap = g->cap ? g->cap * 2 : 4096;
            char *more = realloc(g->text, cap);
            if (!more) { g->bad = 1; return; }
            g->text = more; g->cap = cap;
        }
        if (quote && ((unsigned char)*s < 0x20)) g->text[g->len++] = ' ';
        else {
            if (quote && (*s == '"' || *s == '\\')) g->text[g->len++] = '\\';
            g->text[g->len++] = *s;
        }
        g->text[g->len] = 0;
    }
}
static char *grown(grow *g)
{
    if (g->bad) { free(g->text); return NULL; }
    if (!g->text) g->text = calloc(1, 1);
    return g->text;
}
static pkg_ctx *legacy_open(const char *root, char *why, size_t n)
{
    pkg_ctx *c = NULL;
    pkg_err e;
    memset(&e, 0, sizeof e);
    if (why && n) why[0] = 0;
    if (pkg_open(root, PKG_OPEN_READ, &c, &e) != PKG_OK) {
        if (why) snprintf(why, n, "%s%s%s", e.summary, e.detail[0] ? ": " : "", e.detail);
        return NULL;
    }
    if (view_legacy(c)) return c;
    pkg_close(c);
    if (why) snprintf(why, n, "arospkg 0.8 does not manage this drawer");
    return NULL;
}
static int said(const pkg_err *e, char *why, size_t n)
{
    snprintf(why, n, "%s%s%s", e->summary, e->detail[0] ? ": " : "", e->detail);
    return -1;
}

char *pm_view_legacy_installed(const char *root)
{
    grow g = {0};
    pkg_entries es;
    pkg_err e;
    int i;
    pkg_ctx *c = legacy_open(root, NULL, 0);
    if (!c) return NULL;
    memset(&e, 0, sizeof e);
    if (pkg_installed(c, NULL, &es, &e) != PKG_OK) { pkg_close(c); return NULL; }
    for (i = 0; i < es.n; i++) {
        const pkg_entry *r = &es.v[i];
        char version[96];
        if (r->installed_revision > 0) snprintf(version, sizeof version, "%s (revision %ld)", r->installed_version, r->installed_revision);
        else snprintf(version, sizeof version, "%s", r->installed_version);
        put(&g, r->id, 0); put(&g, "\t", 0); put(&g, version, 0);
        put(&g, "\t", 0); put(&g, r->summary, 0); put(&g, "\t", 0); put(&g, r->category, 0); put(&g, "\n", 0);
    }
    pkg_entries_free(&es);
    pkg_close(c);
    return grown(&g);
}

char *pm_view_legacy_search(const char *root)
{
    grow g = {0};
    pkg_entries es;
    pkg_updates u;
    pkg_err e;
    int i, hidden = 0, compared;
    pkg_ctx *c = legacy_open(root, NULL, 0);
    if (!c) return NULL;
    memset(&e, 0, sizeof e);
    if (pkg_query(c, NULL, NULL, &es, &hidden, &e) != PKG_OK) { pkg_close(c); return NULL; }
    compared = pkg_updates_get(c, NULL, 0, &u, &e) == PKG_OK;
    put(&g, "{\"results\":[", 0);
    for (i = 0; i < es.n; i++) {
        const pkg_entry *r = &es.v[i];
        const pkg_update_row *up = compared && r->installed ? pkg_updates_find(&u, r->id) : NULL;
        char number[32];
        const char *const field[] = { "name", r->id, "version", r->version, "summary", r->summary, "category", r->category,
                                      "source", "arospkg-0.8", "state",
                                      !r->installed ? "install"
                                      : up && (up->state == PKG_UPD_AVAILABLE || up->state == PKG_UPD_BLOCKED) ? "upgrade" : "current" };
        size_t k;
        put(&g, i ? ",{" : "{", 0);
        for (k = 0; k + 1 < sizeof field / sizeof field[0]; k += 2) {
            put(&g, "\"", 0); put(&g, field[k], 0); put(&g, "\":\"", 0); put(&g, field[k + 1], 1); put(&g, "\",", 0);
        }
        snprintf(number, sizeof number, "\"revision\":%ld}", r->revision);
        put(&g, number, 0);
    }
    put(&g, "]}", 0);
    if (compared) pkg_updates_free(&u);
    pkg_entries_free(&es);
    pkg_close(c);
    return grown(&g);
}

int pm_view_run(const char *root, const char *id, char *how, size_t size, char *why, size_t n)
{
    pkg_run_result r;
    pkg_err e;
    pkg_status st;
    pkg_ctx *c = NULL;
    how[0] = why[0] = 0;
    memset(&e, 0, sizeof e);
    if ((st = pkg_open(root, PKG_OPEN_READ, &c, &e)) == PKG_OK) {
        st = view_run(c, id, NULL, 0, 0, &r, &e);
        pkg_close(c);
    }
    if (st != PKG_OK) said(&e, why, n);
    else snprintf(how, size, "%s", r.how);
    return pm_status(st);
}

int pm_view_legacy_verify(const char *root, const char *id, char **report, char *why, size_t n)
{
    pkg_verify_result v;
    char *listing = NULL;
    pkg_err e;
    pkg_status st;
    pkg_ctx *c = legacy_open(root, why, n);
    *report = NULL;
    if (!c) return APKG_IO;
    memset(&e, 0, sizeof e);
    st = pkg_verify(c, id, &v, &listing, &e);
    pkg_close(c);
    if (st == PKG_OK) {
        size_t size = (listing ? strlen(listing) : 0) + strlen(id) + 200;
        if ((*report = malloc(size)))
            snprintf(*report, size, "Verification of %s\nok %d\nchanged %d\nmissing %d\nunknown %d\n\n%s", id, v.ok, v.changed,
                     v.missing, v.unknown, listing ? listing : "");
        else { snprintf(why, n, "not enough memory"); st = PKG_E_NOMEM; }
    } else said(&e, why, n);
    free(listing);
    return pm_status(st);
}

int pm_view_legacy_folder(const char *root, const char *id, char *folder, size_t size, char *why, size_t n)
{
    pkg_err e;
    pkg_status st;
    pkg_ctx *c = legacy_open(root, why, n);
    if (!c) return -1;
    memset(&e, 0, sizeof e);
    st = pkg_open_folder(c, id, folder, size, &e);
    pkg_close(c);
    return st == PKG_OK ? 0 : said(&e, why, n);
}

int pm_view_legacy_refresh(const char *root, char *why, size_t n)
{
    apkg_error *err = NULL;
    apkg_status code = ak_day_legacy_refresh(root, NULL, &err);
    if (code) {
        const apkg_error_view *v = err ? apkg_error_get(err) : NULL;
        if (v && v->message.size) snprintf(why, n, "%.*s", (int)v->message.size, v->message.data);
        else snprintf(why, n, "status %d", (int)code);
    }
    apkg_error_free(err);
    return code;
}

int pm_view_may_be_archive(const char *authority)
{
    return view_may_be_archive(authority);
}

char *pm_view_archive_rows(const char *root, int all)
{
    char why[200], *rows;
    int rc = 0;
    pkg_ctx *c = opened(root, why, sizeof why, &rc);
    if (!c) return NULL;
    rows = view_archive_rows(c, all);
    done_with(c);
    return rows;
}

/* On the worker's task: a reading of its own, not the window's. */
int pm_view_archive_get(const char *root, const char *id, int unpack, const char *drawer, const struct apkg_observer *observer,
                        char *how, size_t size, char *why, size_t n)
{
    pkg_ctx *c = NULL;
    pkg_err e;
    char path[PKG_MAXPATH], sha[65];
    pkg_status st;
    memset(&e, 0, sizeof e);
    st = pkg_open(root, PKG_OPEN_READ, &c, &e);
    if (st == PKG_OK) st = view_archive_get(c, id, unpack, drawer, path, sizeof path, sha, observer, &e);
    if (st == PKG_OK) snprintf(how, size, "%s %s. SHA-256: %s", unpack ? "Extracted to" : "Downloaded to", path, sha);
    else snprintf(why, n, "%s%s%s", e.summary, e.detail[0] ? ": " : "", e.detail);
    if (c) pkg_close(c);
    return pm_status(st);
}
