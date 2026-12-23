/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * ARexx answers with the fields of arospkg 0.8 (pm_view.h). */
#include "../../../../src/apkg/view.h"
#include "pm_view.h"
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

static pkg_ctx *opened(const char *root, char *out, size_t n, int *rc)
{
    pkg_ctx *c = NULL;
    pkg_err e;
    pkg_status st;
    memset(&e, 0, sizeof e);
    st = pkg_open(root, PKG_OPEN_READ, &c, &e);
    if (st == PKG_OK && view_unreadable(c)) {
        pkg_close(c);
        c = NULL;
        snprintf(out, n, "UNRESOLVED an operation was interrupted; run apkg doctor --retry in a Shell");
        *rc = RX_RC_ERROR;
    } else if (st != PKG_OK) *rc = refused(&e, st, out, n);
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
        pkg_close(c);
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
    pkg_close(c);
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
    pkg_close(c);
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
    pkg_close(c);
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
