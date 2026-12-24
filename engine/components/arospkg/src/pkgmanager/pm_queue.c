/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak */
#include "pm_queue.h"
#include <stdio.h>
#include <string.h>
static const char *word(pm_qkind kind)
{
    return kind == PM_Q_INSTALL ? "Install" : kind == PM_Q_UPDATE ? "Update" : "Remove";
}
static int fits(pm_qkind kind, const pm_app *a)
{
    return kind == PM_Q_INSTALL ? !a->installed && a->action == PM_ACT_INSTALL
         : kind == PM_Q_UPDATE  ? a->installed && a->action == PM_ACT_UPDATE
                                : a->installed;
}
static int at(const pm_queue *q, const char *name)
{
    int i;
    for (i = 0; i < q->n; i++) if (!strcmp(q->v[i].name, name)) return i;
    return -1;
}
static void take(pm_queue *q, int i)
{
    memmove(q->v + i, q->v + i + 1, (size_t)(q->n - i - 1) * sizeof *q->v);
    q->n--;
}
static void say(pm_queue *q, const pm_qitem *it, const char *why)
{
    size_t k = strlen(q->trouble);
    if (k < sizeof q->trouble)
        snprintf(q->trouble + k, sizeof q->trouble - k, "%s%s %.60s: %.200s", k ? "\n" : "", word(it->kind), it->title, why);
}
int pm_queue_add(pm_queue *q, pm_qkind kind, const pm_app *a, const char *title, const char *place)
{
    pm_qitem *it;
    int i = at(q, a->name);
    if (!fits(kind, a) || (place && strlen(place) >= sizeof it->place)) return -1;
    if (i >= 0 && q->v[i].kind == kind) return 1;
    if (i >= 0) take(q, i);
    if (q->n == PM_QUEUE_MAX) return -1;
    if (!q->n) { q->done = q->failed = q->skipped = 0; q->trouble[0] = 0; }
    it = &q->v[q->n++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    snprintf(it->name, sizeof it->name, "%s", a->name);
    snprintf(it->title, sizeof it->title, "%s", title && title[0] ? title : a->name);
    snprintf(it->version, sizeof it->version, "%s", kind == PM_Q_REMOVE ? a->installed_version : a->version);
    it->revision = kind == PM_Q_REMOVE ? a->installed_revision : a->revision;
    snprintf(it->place, sizeof it->place, "%s", place ? place : "");
    return 0;
}
pm_qkind pm_queue_has(const pm_queue *q, const char *name)
{
    int i = at(q, name);
    return i < 0 ? (pm_qkind)0 : q->v[i].kind;
}
int pm_queue_drop(pm_queue *q, const char *name)
{
    int i = at(q, name);
    if (i < 0) return 0;
    take(q, i);
    return 1;
}
int pm_queue_next(pm_queue *q, const pm_apps *apps, pm_qitem *out)
{
    while (q->n) {
        const pm_app *a = NULL;
        int i;
        *out = q->v[0];
        take(q, 0);
        for (i = 0; i < apps->n && !a; i++) if (!strcmp(apps->v[i].name, out->name)) a = &apps->v[i];
        if (a && fits(out->kind, a)) {
            out->stale = out->kind == PM_Q_REMOVE
                         && (strcmp(a->installed_version, out->version) || a->installed_revision != out->revision);
            return 1;
        }
        q->skipped++;
        say(q, out, out->kind == PM_Q_REMOVE      ? "it is not installed any more"
                    : a && a->installed           ? out->kind == PM_Q_INSTALL ? "it is installed already" : "it is up to date already"
                    : out->kind == PM_Q_UPDATE    ? "it is not installed any more"
                                                  : "no source offers it for this system now");
    }
    return 0;
}
void pm_queue_ended(pm_queue *q, const pm_qitem *it, int ok, const char *why)
{
    if (ok) { q->done++; return; }
    q->failed++;
    say(q, it, why && why[0] ? why : "it failed");
}
int pm_queue_plan_is(const pm_qitem *it, const pm_plan *p)
{
    int i, own = 0;
    if (p->overflow || p->req_missing || p->system || it->stale) return 0;
    for (i = 0; i < p->n; i++) {
        const pm_plan_pkg *v = &p->v[i];
        if (!v->changed) continue;
        if (strcmp(v->name, it->name) || v->refused[0] || !!v->selected != (it->kind != PM_Q_REMOVE)) return 0;
        /* A plan names no version of what it removes: see stale. */
        if (it->kind != PM_Q_REMOVE && (strcmp(v->version, it->version) || (it->revision && v->revision != it->revision))) return 0;
        own++;
    }
    return own == 1;
}
void pm_queue_text(const pm_queue *q, char *out, size_t n)
{
    size_t k = 0;
    int i;
    out[0] = 0;
    for (i = 0; i < q->n && i < 3 && k < n; i++)
        k += (size_t)snprintf(out + k, n - k, "%s%s %.40s", i ? ", " : "", word(q->v[i].kind), q->v[i].title);
    if (i < q->n && k < n) snprintf(out + k, n - k, " and %d more", q->n - i);
}
void pm_queue_result(const pm_queue *q, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "%d done", q->done);
    if (q->failed && k < n) k += (size_t)snprintf(out + k, n - k, ", %d not done", q->failed);
    if (q->skipped && k < n) snprintf(out + k, n - k, ", %d skipped", q->skipped);
}
