/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * What the last refresh brought (pm_news.h). */
#include "pm_news.h"
#include "../libpkg/news.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

void pm_last_apply(const char *json, pm_apps *apps, pm_last *out)
{
    pkg_news nw;
    int i, k, rank = 0;
    memset(out, 0, sizeof *out);
    for (i = 0; i < apps->n; i++) apps->v[i].last_kind = apps->v[i].last_rank = apps->v[i].last_back = 0;
    if (!json || !json[0] || news_from_json(json, strlen(json), &nw) != 0) return;
    out->recorded = 1;
    out->first = nw.first;
    snprintf(out->when, sizeof out->when, "%s", nw.when);
    snprintf(out->first_why, sizeof out->first_why, "%s", nw.first_why);
    out->apps = nw.apps; out->builds = nw.builds; out->updated = nw.updated;
    for (k = 0; k < nw.n; k++) {
        const pkg_news_row *r = &nw.rows[k];
        for (i = 0; i < apps->n; i++) if (!strcasecmp(apps->v[i].name, r->id)) break;
        if (i == apps->n || apps->v[i].last_rank) continue;
        apps->v[i].last_kind = r->kind == PKG_NEWS_BUILD ? PM_LAST_BUILD : r->kind == PKG_NEWS_UPDATED ? PM_LAST_UPDATED
                             : r->kind == PKG_NEWS_RECENT ? PM_LAST_ADDED : PM_LAST_NEW;
        apps->v[i].last_back = r->returned;
        apps->v[i].last_rank = ++rank;
        if (r->kind == PKG_NEWS_UPDATED && apps->v[i].installed) out->updated_installed++;
    }
    out->listed = rank;
    pkg_news_free(&nw);
}

const char *pm_last_word(const pm_app *a)
{
    switch (a->last_kind) {
    case PM_LAST_NEW:     return a->last_back ? "back" : "new";
    case PM_LAST_BUILD:   return "new build";
    case PM_LAST_UPDATED: return "updated";
    case PM_LAST_ADDED:   return "added";
    }
    return "";
}

static void counts(const pm_last *l, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "%d new application%s, %d new build%s, %d new version%s", l->apps, l->apps == 1 ? "" : "s",
                                l->builds, l->builds == 1 ? "" : "s", l->updated, l->updated == 1 ? "" : "s");
    if (l->updated && k < n)
        snprintf(out + k, n - k, " (%d for installed applications)", l->updated_installed);
}

void pm_last_done(const pm_last *l, const char *done, char *out, size_t n)
{
    char c[200];
    if (!l->recorded) snprintf(out, n, "%s.", done);
    else if (l->first) snprintf(out, n, "%s. %s Choose \"New and updated\" to see the newest.", done, l->first_why);
    else if (!l->apps && !l->builds && !l->updated) snprintf(out, n, "%s: nothing new for this system.", done);
    else {
        counts(l, c, sizeof c);
        snprintf(out, n, "%s: %s. Choose \"Last refresh\" to list them.", done, c);
    }
}

void pm_last_line(const pm_last *l, int shown, char *out, size_t n)
{
    char c[200];
    if (!l->recorded) snprintf(out, n, "No refresh is recorded on this system yet. Choose Refresh.");
    else if (l->first) snprintf(out, n, "Refresh of %s: %s \"New and updated\" lists the newest.", l->when, l->first_why);
    else if (!l->apps && !l->builds && !l->updated) snprintf(out, n, "Refresh of %s: nothing new for this system.", l->when);
    else {
        counts(l, c, sizeof c);
        snprintf(out, n, "Refresh of %s: %s%s.", l->when, c, shown < l->listed ? "; some are filtered out" : "");
    }
}

/* ------------------------------------------------------------- sources */

static int trouble_at(const pm_trouble *t, const char *name)
{
    int i;
    for (i = 0; i < t->n; i++) if (!strcmp(t->v[i].name, name)) return i;
    return -1;
}

void pm_trouble_note(pm_trouble *t, const char *report)
{
    const char *p;
    for (p = report ? report : ""; *p;) {
        size_t len = strcspn(p, "\n"), tab = strcspn(p, "\t\n");
        char name[PM_SOURCE_NAME], word[24];
        if (p[tab] == '\t' && tab && tab < sizeof name) {
            int at, bad;
            memcpy(name, p, tab); name[tab] = 0;
            snprintf(word, sizeof word, "%.*s", (int)strcspn(p + tab + 1, "\t\n"), p + tab + 1);
            bad = !strcmp(word, "offline") ? 1 : !strcmp(word, "refused") ? 2 : 0;
            at = trouble_at(t, name);
            if (bad && at < 0 && t->n < PM_SOURCES_MAX) { at = t->n++; snprintf(t->v[at].name, sizeof t->v[at].name, "%s", name); }
            if (bad && at >= 0) t->v[at].refused = bad == 2;
            else if (!bad && at >= 0) t->v[at] = t->v[--t->n];
        }
        p += len;
        if (*p) p++;
    }
}

int pm_trouble_of(const pm_trouble *t, const char *name)
{
    int at = trouble_at(t, name);
    return at < 0 ? 0 : t->v[at].refused ? 2 : 1;
}

void pm_trouble_words(const pm_trouble *t, const pm_sources *s, char *out, size_t n)
{
    char list[2][300] = { "", "" };
    size_t k = 0;
    int i;
    out[0] = 0;
    for (i = 0; i < s->n; i++) {
        int bad = s->v[i].enabled ? pm_trouble_of(t, s->v[i].name) : 0;
        char *l = list[bad == 2];
        if (bad && strlen(l) + strlen(s->v[i].name) + 3 < sizeof list[0])
            snprintf(l + strlen(l), sizeof list[0] - strlen(l), "%s%s", l[0] ? ", " : "", s->v[i].name);
    }
    if (list[0][0]) k = (size_t)snprintf(out, n, "Could not reach %s; using the last downloaded catalogue.", list[0]);
    if (list[1][0] && k < n)
        snprintf(out + k, n - k, "%s%s was refused: its signature is not valid or its key is not trusted by this "
                                 "system.", k ? " " : "", list[1]);
}
