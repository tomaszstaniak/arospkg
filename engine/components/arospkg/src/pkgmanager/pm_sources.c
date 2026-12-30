/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * Software Sources and the catalogue built from them (pm_sources.h). */
#include "pm_sources.h"
#include "../libpkg/json.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TWO_WEEKS (14LL * 24 * 3600)

/* Column `col` (0-based) of a tab-separated line of length `len`. */
static int column(const char *line, size_t len, int col, char *out, size_t n)
{
    const char *p = line, *end = line + len;
    while (col > 0) {
        const char *t = memchr(p, '\t', (size_t)(end - p));
        if (!t) { if (n) out[0] = 0; return -1; }
        p = t + 1; col--;
    }
    {
        const char *t = memchr(p, '\t', (size_t)(end - p));
        size_t k = (size_t)((t ? t : end) - p);
        if (k >= n) k = n - 1;
        memcpy(out, p, k);
        out[k] = 0;
    }
    return 0;
}

static int dash_empty(char *s)
{
    if (!strcmp(s, "-")) s[0] = 0;
    return 0;
}

int pm_sources_parse(const char *text, pm_sources *out)
{
    const char *p = text ? text : "";
    memset(out, 0, sizeof *out);
    while (*p) {
        size_t len = strcspn(p, "\n");
        if (len && out->n < PM_SOURCES_MAX) {
            pm_source *s = &out->v[out->n];
            char order[16], state[16] = "", index[16] = "";
            memset(s, 0, sizeof *s);
            if (column(p, len, 0, order, sizeof order) || column(p, len, 1, s->name, sizeof s->name) ||
                column(p, len, 2, s->channel, sizeof s->channel) ||
                column(p, len, 3, s->endpoint, sizeof s->endpoint) || !s->name[0])
                return -1;
            s->order = atoi(order);
            s->enabled = 1;
            if (!column(p, len, 4, state, sizeof state)) s->enabled = strcmp(state, "disabled") != 0;
            if (!column(p, len, 5, index, sizeof index)) s->has_index = !strcmp(index, "kept");
            column(p, len, 6, s->fetched, sizeof s->fetched); dash_empty(s->fetched);
            column(p, len, 7, s->published, sizeof s->published); dash_empty(s->published);
            column(p, len, 8, s->sequence, sizeof s->sequence); dash_empty(s->sequence);
            out->n++;
        }
        p += len;
        if (*p) p++;
    }
    return 0;
}

const pm_source *pm_sources_find(const pm_sources *s, const char *name)
{
    int i;
    for (i = 0; s && name && i < s->n; i++)
        if (!strcmp(s->v[i].name, name)) return &s->v[i];
    return NULL;
}

/* Days since 1970-01-01 of a civil date (proleptic Gregorian). */
static long long days_from_civil(long long y, unsigned m, unsigned d)
{
    long long era;
    unsigned yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

long long pm_utc_seconds(const char *s)
{
    int y, mo, d, h, mi, se;
    char z = 0;
    if (!s || strlen(s) != 20) return -1;
    if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%c", &y, &mo, &d, &h, &mi, &se, &z) != 7 || z != 'Z') return -1;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 60 || y < 1970) return -1;
    return days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se;
}

static void age_words(long long secs, char *out, size_t n)
{
    long long v;
    const char *unit;
    if (secs < 60) { snprintf(out, n, "just now"); return; }
    if (secs < 3600) { v = secs / 60; unit = "minute"; }
    else if (secs < 86400) { v = secs / 3600; unit = "hour"; }
    else { v = secs / 86400; unit = "day"; }
    snprintf(out, n, "%lld %s%s ago", v, unit, v == 1 ? "" : "s");
}

void pm_source_freshness(const pm_source *s, long long now, char *out, size_t n)
{
    long long at = pm_utc_seconds(s->fetched);
    char age[48];
    const char *off = s->enabled ? "" : "disabled; ";
    if (!s->has_index && at < 0) { snprintf(out, n, "%snot fetched yet", off); return; }
    if (at < 0) { snprintf(out, n, "%sindex saved, time unknown", off); return; }
    if (now < at) { snprintf(out, n, "%sfetched %s UTC", off, s->fetched); return; }
    age_words(now - at, age, sizeof age);
    snprintf(out, n, "%sfetched %s%s", off, age, now - at > TWO_WEEKS ? " (old)" : "");
}

int pm_sources_stale(const pm_sources *s, long long now)
{
    int i;
    for (i = 0; i < s->n; i++) {
        long long at;
        if (!s->v[i].enabled) continue;
        at = pm_utc_seconds(s->v[i].fetched);
        if (!s->v[i].has_index || at < 0 || now - at > TWO_WEEKS) return 1;
    }
    return 0;
}

int pm_source_check_add(const pm_sources *existing, const char *name, const char *endpoint,
                        const char *channel, char *channel_out, char *why, size_t whyn)
{
    size_t i, len;
    char id[33];
    if (!name || !name[0]) { snprintf(why, whyn, "Enter a name."); return -1; }
    len = strlen(name);
    if (len > 63 || !isalnum((unsigned char)name[0])) {
        snprintf(why, whyn, "The name must start with a letter or digit and have at most 63 characters.");
        return -1;
    }
    for (i = 0; i < len; i++)
        if (!isalnum((unsigned char)name[i]) && !strchr("._-", name[i])) {
            snprintf(why, whyn, "The name can contain only letters, digits and . _ -");
            return -1;
        }
    if (pm_sources_find(existing, name)) { snprintf(why, whyn, "A source named %s is already listed.", name); return -1; }
    if (!endpoint || !endpoint[0]) { snprintf(why, whyn, "Enter an address."); return -1; }
    len = strlen(endpoint);
    if (len >= PM_SOURCE_URL) { snprintf(why, whyn, "The address is too long."); return -1; }
    for (i = 0; i < len; i++)
        if (endpoint[i] < 0x20 || endpoint[i] > 0x7e || endpoint[i] == '"' || endpoint[i] == '\\') {
            snprintf(why, whyn, "The address can contain only printable ASCII characters, without \" and \\.");
            return -1;
        }
    if (strncmp(endpoint, "http://", 7) && strncmp(endpoint, "https://", 8) && !strchr(endpoint, ':')) {
        snprintf(why, whyn, "Enter an http:// or https:// address, or a drawer (VOLUME:path).");
        return -1;
    }
    if (!channel || strlen(channel) != 32) {
        snprintf(why, whyn, "The channel id must have 32 hexadecimal digits.");
        return -1;
    }
    for (i = 0; i < 32; i++) {
        char c = (char)tolower((unsigned char)channel[i]);
        if (!isdigit((unsigned char)c) && !(c >= 'a' && c <= 'f')) {
            snprintf(why, whyn, "The channel id can contain only the digits 0-9 and a-f.");
            return -1;
        }
        id[i] = c;
    }
    id[32] = 0;
    memcpy(channel_out, id, sizeof id);
    if (why && whyn) why[0] = 0;
    return 0;
}

pm_system_state pm_system_state_of(const pm_system_facts *f)
{
    /* arospkg 0.8 kept applications only, and a root can hold nothing else. */
    if (!strcmp(f->root_state, "absent") || !strcmp(f->root_state, "legacy")) return PM_SYS_UNREGISTERED;
    if (!strcmp(f->root_state, "pending")) return PM_SYS_INTERRUPTED;
    if (strcmp(f->root_state, "ready")) return PM_SYS_DAMAGED;
    if (!f->has_system_package) return PM_SYS_UNREGISTERED;
    if (!f->source[0]) return PM_SYS_NO_SOURCE;
    return f->check_failed ? PM_SYS_UNREACHABLE : PM_SYS_READY;
}

static void say(char *out, size_t n, const char *f, ...)
{
    size_t k = strlen(out);
    va_list a;
    va_start(a, f);
    if (k < n) vsnprintf(out + k, n - k, f, a);
    va_end(a);
}

void pm_system_text(const pm_system_facts *f, char *out, size_t n)
{
    pm_system_state st = pm_system_state_of(f);
    if (!n) return;
    out[0] = 0;
    if (f->distribution[0]) say(out, n, "\33bDistribution:\33n %s %s\n", f->distribution, f->version);
    say(out, n, "\33bSystem:\33n AROS %s, ABI%s\n", f->cpu, f->abi);
    if (f->build[0]) say(out, n, "\33bAROS build:\33n %s\n", f->build);
    else if (f->exec) {
        /* Version scans the executable for the first version tag. */
        const char *v = f->exec;
        if (*v == '$' && !strncmp(v + 1, "VER: ", 5)) v += 6;
        int len = (int)strcspn(v, "\r\n");
        if (len) say(out, n, "\33bRunning kernel:\33n %.*s\n", len, v);
    }
    say(out, n, f->volume[0] ? "\33bSystem volume:\33n %s (%s:)\n" : "\33bSystem volume:\33n %s\n", f->root, f->volume);
    if (st == PM_SYS_READY || st == PM_SYS_UNREACHABLE) say(out, n, "\33bUpdate source:\33n %s\n", f->source);
    say(out, n, "\n");
    switch (st) {
    case PM_SYS_UNREGISTERED:
        say(out, n, "apkg cannot update this AROS: it has no record of the files that\n"
                    "belong to the system. This is normal when apkg was added to an\n"
                    "AROS that was already installed.\n\n"
                    "Applications and apkg itself are updated here. To update AROS,\n"
                    "follow the instructions of the distribution or build you installed.");
        break;
    case PM_SYS_NO_SOURCE:
        say(out, n, "apkg manages this system, but no update source is set for it, so\n"
                    "apkg cannot check for updates.\n\n"
                    "Ask the publisher of your distribution whether it has an update\n"
                    "source. Applications are updated as usual.");
        break;
    case PM_SYS_UNREACHABLE:
        say(out, n, "%s\n\nThe installed system was not changed. Try again later.", f->check);
        break;
    case PM_SYS_INTERRUPTED:
        say(out, n, "An operation on the system's records was interrupted. To finish or\n"
                    "undo it, run in a Shell:\n\napkg recover %s", f->root);
        break;
    case PM_SYS_DAMAGED:
        say(out, n, "apkg cannot read its records of this system, so it cannot check\n"
                    "for system updates. Nothing was changed.\n\n%s%s", f->diagnostic[0] ? "Reason: " : "", f->diagnostic);
        break;
    case PM_SYS_READY:
        say(out, n, "%s", f->check[0] ? f->check : f->how);
        break;
    }
}

int pm_system_parse(const char *text, pm_system_source *out)
{
    size_t len;
    memset(out, 0, sizeof *out);
    if (!text) return -1;
    len = strcspn(text, "\n");
    if (!len) return -1;
    if (column(text, len, 0, out->name, sizeof out->name) || column(text, len, 1, out->endpoint, sizeof out->endpoint) ||
        column(text, len, 2, out->channel, sizeof out->channel)) { memset(out, 0, sizeof *out); return -1; }
    column(text, len, 3, out->package, sizeof out->package);
    dash_empty(out->name);
    dash_empty(out->package);
    out->set = 1;
    return 0;
}

int pm_system_index(const pm_sources *s, const pm_system_source *sys)
{
    int i;
    if (!sys || !sys->set) return -1;
    for (i = 0; i < s->n; i++)
        if (!strcmp(s->v[i].endpoint, sys->endpoint) && !strcmp(s->v[i].channel, sys->channel)
            && (!sys->name[0] || !strcmp(s->v[i].name, sys->name)))
            return i;
    return -1;
}

/* ------------------------------------------------------------- catalogue */

pm_action pm_action_for(const char *state, int installed)
{
    if (!strcmp(state, "system")) return installed ? PM_ACT_INSTALLED : PM_ACT_NONE;
    if (!strcmp(state, "install")) return installed ? PM_ACT_INSTALLED : PM_ACT_INSTALL;
    if (!strcmp(state, "upgrade")) return PM_ACT_UPDATE;
    if (!strcmp(state, "archive")) return PM_ACT_INSTALL;
    if (!strcmp(state, "archive-update") || !strcmp(state, "archive-later")) return PM_ACT_UPDATE;
    if (!strcmp(state, "current") || !strcmp(state, "older")) return PM_ACT_INSTALLED;
    return installed ? PM_ACT_INSTALLED : PM_ACT_NONE;
}

const char *pm_action_label(pm_action a)
{
    return a == PM_ACT_INSTALL ? "Install" : a == PM_ACT_UPDATE ? "Update" : a == PM_ACT_INSTALLED ? "Installed"
         : a == PM_ACT_RESTART ? "Needs restart" : "";
}

const char *pm_app_title(const pm_app *a) { return a->title[0] ? a->title : a->name; }

pm_rowdoes pm_row_does(const pm_app *a)
{
    if (a->action == PM_ACT_INSTALL) return PM_ROW_INSTALL;
    if (a->action == PM_ACT_UPDATE) return PM_ROW_UPDATE;
    if (a->action == PM_ACT_RESTART) return PM_ROW_PAGE;
    if (!a->installed) return PM_ROW_PAGE;
    if (!strcmp(a->state, "system") || a->start == PM_START_UNKNOWN) return PM_ROW_PAGE;
    return a->start == PM_START_READY ? PM_ROW_RUN : PM_ROW_OPEN;
}

const char *pm_row_label(const pm_app *a)
{
    switch (pm_row_does(a)) {
    case PM_ROW_INSTALL: return "Install";
    case PM_ROW_UPDATE:  return "Update";
    case PM_ROW_RUN:     return "Run";
    case PM_ROW_OPEN:    return "Open folder";
    case PM_ROW_PAGE:    return a->action == PM_ACT_NONE ? "Details" : pm_action_label(a->action);
    case PM_ROW_NONE:    break;
    }
    return "";
}

int pm_apps_show_source(const pm_apps *a, int enabled)
{
    int i;
    if (enabled > 1) return 1;
    for (i = 0; i < a->n; i++)
        if (a->v[i].also[0] || !strcmp(a->v[i].state, "conflict") || !strcmp(a->v[i].state, "other-authority")) return 1;
    return 0;
}

void pm_app_version(const pm_app *a, char *out, size_t n)
{
    if ((a->action == PM_ACT_UPDATE || a->action == PM_ACT_RESTART) && a->installed_version[0]) {
        /* The same version built again: only the revision tells them apart. */
        if (!strcmp(a->installed_version, a->version) && a->installed_revision && a->revision)
            snprintf(out, n, "%s, revision %llu -> %llu", a->version, a->installed_revision, a->revision);
        else snprintf(out, n, "%s -> %s", a->installed_version, a->version);
    }
    else snprintf(out, n, "%s", a->installed && a->installed_version[0] ? a->installed_version : a->version);
}

int pm_maturity_level(const char *maturity)
{
    return !strcmp(maturity, "testing") ? 1 : !strcmp(maturity, "experimental") ? 2 : 0;
}
const char *pm_maturity_word(const char *maturity)
{
    int level = pm_maturity_level(maturity);
    return level == 2 ? "Experimental" : level ? "Testing" : maturity[0] ? "Stable" : "Not stated";
}

const char *pm_state_text(const char *state)
{
    if (!strcmp(state, "install")) return "Available for this system.";
    if (!strcmp(state, "upgrade")) return "Update available.";
    if (!strcmp(state, "included")) return "Nothing to install: the apkg and PkgManager in use are this version or newer.";
    if (!strcmp(state, "current")) return "Up to date.";
    if (!strcmp(state, "older")) return "The installed version is newer than the one offered.";
    if (!strcmp(state, "other-authority"))
        return "The sources offer it from a different publisher.";
    if (!strcmp(state, "conflict"))
        return "The sources offer conflicting versions or publishers.";
    if (!strcmp(state, "system"))
        return "System package. To update it, boot from a newer AROS ISO "
               "and run S:apkg-update-system.";
    if (!strcmp(state, "archive")) return "Not signed. The author cannot be verified.";
    if (!strcmp(state, "archive-current")) return "Up to date. Not signed.";
    if (!strcmp(state, "archive-update"))
        return "Update available. Not signed.";
    if (!strcmp(state, "archive-later"))
        return "A later upload is available, but its version cannot be compared with the installed one.";
    if (!strcmp(state, "archive-newer")) return "The installed version is newer than the one in AROS Archives.";
    if (!strcmp(state, "archive-gone"))
        return "Installed from AROS Archives. The source is disabled or no longer lists it.";
    if (!strcmp(state, "archive-other"))
        return "Installed from another source. Remove it before installing this version.";
    if (!strcmp(state, "archive-format"))
        return "Archive format not supported for installation. Download only.";
    if (!strcmp(state, "archive-unavailable")) return "Cannot be installed; see Compatibility.";
    if (!strcmp(state, "archive-data")) return "No program to install. Use Extract or Download.";
    if (!strcmp(state, "away")) return "Installed on a volume that is not mounted.";
    if (!strcmp(state, "unavailable")) return "No source offers a build for this system.";
    return "";
}

static int nocase_has(const char *hay, const char *needle)
{
    size_t n = strlen(needle), i;
    if (!n) return 1;
    for (; *hay; hay++) {
        for (i = 0; i < n && hay[i]; i++)
            if (tolower((unsigned char)hay[i]) != tolower((unsigned char)needle[i])) break;
        if (i == n) return 1;
    }
    return 0;
}

int pm_app_matches(const pm_app *a, const char *term)
{
    if (!term || !term[0]) return 1;
    return nocase_has(a->name, term) || nocase_has(a->title, term) || nocase_has(a->summary, term) ||
           nocase_has(a->category, term);
}

static int find_name(const pm_apps *a, const char *name)
{
    int i;
    for (i = 0; i < a->n; i++) if (!strcmp(a->v[i].name, name)) return i;
    return -1;
}

static int by_name(const void *x, const void *y)
{
    const pm_app *a = x, *b = y;
    int c = strcasecmp(pm_app_title(a), pm_app_title(b));
    if (!c) c = strcasecmp(a->name, b->name);
    return c ? c : strcmp(a->name, b->name);
}

void pm_apps_sort(pm_apps *a)
{
    if (a->n > 1) qsort(a->v, (size_t)a->n, sizeof *a->v, by_name);
}

void pm_start_apply(pm_apps *apps, int place, const char *lines)
{
    const char *p;
    for (p = lines ? lines : ""; *p;) {
        size_t len = strcspn(p, "\n");
        char name[256], state[16] = "", title[64] = "";
        int at;
        if (len && !column(p, len, 0, name, sizeof name) && (at = find_name(apps, name)) >= 0 && apps->v[at].installed
            && apps->v[at].place == place) {
            pm_app *a = &apps->v[at];
            column(p, len, 1, state, sizeof state);
            column(p, len, 2, title, sizeof title);
            column(p, len, 3, a->program, sizeof a->program);
            column(p, len, 4, a->why, sizeof a->why);
            a->start = !strcmp(state, "ready") ? PM_START_READY : !strcmp(state, "none") ? PM_START_NONE
                     : !strcmp(state, "broken") ? PM_START_BROKEN : PM_START_UNKNOWN;
            if (!a->title[0]) snprintf(a->title, sizeof a->title, "%s", title);
        }
        p += len;
        if (*p) p++;
    }
}

static void jcopy(const char *j, const js_tok *t, int n, int obj, const char *key, char *out, size_t sz)
{
    int k = obj >= 0 ? js_member(j, t, n, obj, key) : -1;
    out[0] = 0;
    if (k >= 0 && t[k].type == JS_STR) js_str(j, t, k, out, sz);
    else if (k >= 0 && t[k].type == JS_PRIM && j[t[k].start] != 'n') js_str(j, t, k, out, sz);
}

int pm_apps_build(const char *json, const char *installed, pm_apps *out)
{
    js_tok *t = NULL;
    int nt = 0, results = -1, i, cap;
    const char *p;
    memset(out, 0, sizeof *out);
    if (json && json[0]) {
        nt = js_parse_alloc(json, strlen(json), &t, PKG_JSON_MAXTOK);
        if (nt <= 0 || t[0].type != JS_OBJ) { free(t); return -1; }
        results = js_member(json, t, nt, 0, "results");
        if (results >= 0 && t[results].type != JS_ARR) { free(t); return -1; }
    }
    cap = (results >= 0 ? t[results].size : 0) + 16;
    for (p = installed ? installed : ""; *p; p++) if (*p == '\n') cap++;
    out->v = calloc((size_t)cap, sizeof *out->v);
    if (!out->v) { free(t); return -1; }
    for (i = 0; results >= 0 && i < t[results].size; i++) {
        int e = js_elem(t, nt, results, i), also, k;
        pm_app *a;
        char rev[32];
        if (e < 0 || t[e].type != JS_OBJ) continue;
        a = &out->v[out->n];
        jcopy(json, t, nt, e, "name", a->name, sizeof a->name);
        if (!a->name[0] || find_name(out, a->name) >= 0) continue;
        jcopy(json, t, nt, e, "version", a->version, sizeof a->version);
        jcopy(json, t, nt, e, "revision", rev, sizeof rev);
        a->revision = strtoull(rev, NULL, 10);
        jcopy(json, t, nt, e, "source", a->source, sizeof a->source);
        jcopy(json, t, nt, e, "authority", a->authority, sizeof a->authority);
        jcopy(json, t, nt, e, "state", a->state, sizeof a->state);
        jcopy(json, t, nt, e, "summary", a->summary, sizeof a->summary);
        jcopy(json, t, nt, e, "category", a->category, sizeof a->category);
        jcopy(json, t, nt, e, "target", a->target, sizeof a->target);
        jcopy(json, t, nt, e, "maturity", a->maturity, sizeof a->maturity);
        if ((also = js_member(json, t, nt, e, "preview")) >= 0 && t[also].type == JS_OBJ) {
            jcopy(json, t, nt, also, "version", a->preview, sizeof a->preview);
            jcopy(json, t, nt, also, "maturity", a->preview_maturity, sizeof a->preview_maturity);
        }
        jcopy(json, t, nt, e, "archive_bytes", rev, sizeof rev);
        a->archive_bytes = strtoull(rev, NULL, 10);
        also = js_member(json, t, nt, e, "requires_system");
        if (also >= 0 && t[also].type == JS_ARR && t[also].size) {
            int size = t[also].end - t[also].start;
            if (size < (int)sizeof a->requires) snprintf(a->requires, sizeof a->requires, "%.*s", size, json + t[also].start);
            else a->requires_long = 1;
        }
        also = js_member(json, t, nt, e, "also");
        for (k = 0; also >= 0 && t[also].type == JS_ARR && k < t[also].size; k++) {
            int o = js_elem(t, nt, also, k);
            char s[PM_SOURCE_NAME], v[96];
            size_t used = strlen(a->also);
            jcopy(json, t, nt, o, "source", s, sizeof s);
            jcopy(json, t, nt, o, "version", v, sizeof v);
            if (s[0] && used + strlen(s) + strlen(v) + 3 < sizeof a->also)
                snprintf(a->also + used, sizeof a->also - used, "%s%s=%s", used ? "," : "", s, v);
        }
        a->installed = !strcmp(a->state, "upgrade") || !strcmp(a->state, "current") || !strcmp(a->state, "older")
                       || !strcmp(a->state, "other-authority");
        out->n++;
    }
    free(t);
    for (p = installed ? installed : ""; *p;) {
        size_t len = strcspn(p, "\n");
        char name[256], version[96] = "", summary[200] = "", category[64] = "";
        if (len && !column(p, len, 0, name, sizeof name) && name[0]) {
            int at = find_name(out, name);
            pm_app *a;
            column(p, len, 1, version, sizeof version);
            column(p, len, 2, summary, sizeof summary);
            column(p, len, 3, category, sizeof category);
            if (at < 0 && out->n < cap) {
                a = &out->v[out->n++];
                snprintf(a->name, sizeof a->name, "%s", name);
                snprintf(a->version, sizeof a->version, "%s", version);
                snprintf(a->state, sizeof a->state, "current");
                snprintf(a->summary, sizeof a->summary, "%s", summary);
            } else if (at < 0) {
                p += len; if (*p) p++;
                continue;
            } else a = &out->v[at];
            a->installed = 1;
            {
                /* The engine lists "VERSION (revision N)". */
                char *at_rev = strstr(version, " (revision ");
                if (at_rev && at_rev[strlen(at_rev) - 1] == ')') {
                    a->installed_revision = strtoull(at_rev + 11, NULL, 10);
                    *at_rev = 0;
                    if (!a->source[0]) { snprintf(a->version, sizeof a->version, "%s", version); a->revision = a->installed_revision; }
                }
            }
            snprintf(a->installed_version, sizeof a->installed_version, "%s", version);
            if (!a->summary[0]) snprintf(a->summary, sizeof a->summary, "%s", summary);
            if (!a->category[0]) snprintf(a->category, sizeof a->category, "%s", category);
        }
        p += len;
        if (*p) p++;
    }
    for (i = 0; i < out->n; i++) {
        pm_app *a = &out->v[i];
        a->action = a->source[0] || a->installed ? pm_action_for(a->state, a->installed) : PM_ACT_NONE;
        /* A system package the sources offer in another version than the
           installed one: an update that waits for a restart. */
        if (!strcmp(a->state, "system") && a->installed && a->installed_version[0] && a->version[0]
            && (strcmp(a->version, a->installed_version)
                || (a->installed_revision && a->revision && a->revision != a->installed_revision)))
            a->action = PM_ACT_RESTART;
        if (a->action == PM_ACT_UPDATE) out->updates++;
        if (a->action == PM_ACT_RESTART) out->restarts++;
    }
    pm_apps_sort(out);
    return 0;
}

static void counts(pm_apps *out)
{
    int i;
    out->updates = out->restarts = out->archive_updates = 0;
    for (i = 0; i < out->n; i++) {
        if (out->v[i].action == PM_ACT_UPDATE) { if (out->v[i].archive) out->archive_updates++; else out->updates++; }
        if (out->v[i].action == PM_ACT_RESTART) out->restarts++;
    }
}

int pm_apps_archives(pm_apps *out, const char *json)
{
    js_tok *t = NULL;
    int nt, results, i, was = out->n;
    pm_app *more;
    if (!json || !json[0]) return 0;
    nt = js_parse_alloc(json, strlen(json), &t, 200000);
    if (nt <= 0 || t[0].type != JS_OBJ || (results = js_member(json, t, nt, 0, "results")) < 0 || t[results].type != JS_ARR) {
        free(t);
        return -1;
    }
    if (!t[results].size) { free(t); return 0; }
    more = realloc(out->v, (size_t)(was + t[results].size) * sizeof *more);
    if (!more) { free(t); return -1; }
    out->v = more;
    /* The elements follow each other: js_elem would count from the first
       again for every one of two thousand. */
    int e = js_elem(t, nt, results, 0);
    for (i = 0; i < t[results].size && e > 0 && e < nt; i++) {
        char id[256], name[256], state[24], number[24], version[96];
        int end = t[e].end, at = -1, k;
        pm_app *a;
        jcopy(json, t, nt, e, "id", id, sizeof id);
        jcopy(json, t, nt, e, "name", name, sizeof name);
        jcopy(json, t, nt, e, "state", state, sizeof state);
        jcopy(json, t, nt, e, "version", version, sizeof version);
        for (k = 0; k < was; k++) if (!strcmp(out->v[k].name, name)) { at = k; break; }
        if (at >= 0 || !id[0]) {
            /* Installed from there. What a signed source offers under the
               name is another application's: said, never taken. */
            if (at < 0) goto next;
            a = &out->v[at];
            if (a->source[0] && a->version[0]) {
                size_t used = strlen(a->also);
                if (used + strlen(a->source) + strlen(a->version) + 3 < sizeof a->also)
                    snprintf(a->also + used, sizeof a->also - used, "%s%s=%s", used ? "," : "", a->source, a->version);
            }
            a->authority[0] = a->requires[0] = a->maturity[0] = a->preview[0] = a->preview_maturity[0] = 0;
            a->requires_long = 0;
            a->archive_bytes = 0;
            a->revision = 0;
        } else {
            a = &out->v[out->n++];
            memset(a, 0, sizeof *a);
            snprintf(a->name, sizeof a->name, "%s", name);
            if (strcmp(name, id)) snprintf(a->title, sizeof a->title, "%s", id);
        }
        a->archive = 1;
        snprintf(a->source, sizeof a->source, "%s", PM_ARCHIVES_NAME);
        if (strcmp(a->state, "away")) snprintf(a->state, sizeof a->state, "%s", state);
        if (version[0]) snprintf(a->version, sizeof a->version, "%s", strcmp(version, "0") || a->installed ? version : "");
        else if (a->installed) snprintf(a->version, sizeof a->version, "%s", a->installed_version);
        if (!a->summary[0]) jcopy(json, t, nt, e, "summary", a->summary, sizeof a->summary);
        if (!a->category[0]) jcopy(json, t, nt, e, "category", a->category, sizeof a->category);
        jcopy(json, t, nt, e, "file", a->file, sizeof a->file);
        jcopy(json, t, nt, e, "uploaded", a->uploaded, sizeof a->uploaded);
        jcopy(json, t, nt, e, "format", a->format, sizeof a->format);
        jcopy(json, t, nt, e, "url", a->url, sizeof a->url);
        jcopy(json, t, nt, e, "target_cpu", a->target_cpu, sizeof a->target_cpu);
        jcopy(json, t, nt, e, "target_abi", a->target_abi, sizeof a->target_abi);
        jcopy(json, t, nt, e, "bytes", number, sizeof number);
        a->archive_bytes = strtoull(number, NULL, 10);
        a->action = pm_action_for(a->state, a->installed);
    next:
        for (e++; e < nt && t[e].start < end; e++) ;
    }
    free(t);
    counts(out);
    pm_apps_sort(out);
    return 0;
}

/* The system an archive is for, as its name and category tell. */
void pm_archive_target(const pm_app *a, char *out, size_t n)
{
    const char *cpu = a->target_cpu, *abi = a->target_abi;
    if (!strcmp(a->state, "archive-data")) snprintf(out, n, "any system (icons, a theme or a document)");
    else if (!strcmp(a->state, "archive-gone")) snprintf(out, n, "this system");
    else if (strcmp(a->state, "archive-unavailable")) snprintf(out, n, "this system, according to the archive name");
    else if (!cpu[0]) snprintf(out, n, "unknown (no platform in the archive name)");
    else if (!strcmp(cpu, "source")) snprintf(out, n, "source code");
    else if (!strcmp(cpu, "host")) snprintf(out, n, "cross-development tools for another operating system");
    else if (!abi[0] && !strcmp(cpu, "x86_64")) snprintf(out, n, "unknown (%s, no ABI in the archive name)", cpu);
    else if (!abi[0]) snprintf(out, n, "incompatible (built for %s)", cpu);
    else snprintf(out, n, "incompatible (built for %s ABI%s)", cpu, abi);
}

int pm_app_can_get(const pm_app *a) { return a->archive && a->file[0]; }

int pm_archives_source(const char *json, pm_source *out)
{
    js_tok *t = NULL;
    int nt, o;
    char word[24];
    memset(out, 0, sizeof *out);
    nt = json ? js_parse_alloc(json, strlen(json), &t, PKG_JSON_MAXTOK) : 0;
    if (nt <= 0 || t[0].type != JS_OBJ || (o = js_member(json, t, nt, 0, "archives")) < 0) { free(t); return -1; }
    jcopy(json, t, nt, o, "name", out->name, sizeof out->name);
    jcopy(json, t, nt, o, "endpoint", out->endpoint, sizeof out->endpoint);
    jcopy(json, t, nt, o, "fetched", out->fetched, sizeof out->fetched);
    if (!strcmp(out->fetched, "null")) out->fetched[0] = 0;
    jcopy(json, t, nt, o, "index", word, sizeof word);
    out->has_index = !strcmp(word, "kept");
    o = js_member(json, t, nt, o, "enabled");
    out->enabled = o >= 0 && json[t[o].start] == 't';
    free(t);
    return out->name[0] ? 0 : -1;
}

void pm_apps_free(pm_apps *a)
{
    free(a->v);
    memset(a, 0, sizeof *a);
}

/* ----------------------------------------------------------------- places */

int pm_places_parse(const char *text, pm_places *out)
{
    const char *p;
    memset(out, 0, sizeof *out);
    for (p = text ? text : ""; *p;) {
        size_t len = strcspn(p, "\n"), path = strcspn(p, "\t\n");
        if (path && path + 6 <= len && (!strncmp(p + path, "\there\t", 6) || !strncmp(p + path, "\taway\t", 6))) {
            pm_place *more = realloc(out->v, ((size_t)out->n + 1) * sizeof *more), *at;
            if (!more) { pm_places_free(out); return -1; }
            out->v = more;
            at = &out->v[out->n++];
            memset(at, 0, sizeof *at);
            at->here = p[path + 1] == 'h';
            at->path = malloc(path + 1);
            at->names = malloc(len - path - 6 + 1);
            if (!at->path || !at->names) { pm_places_free(out); return -1; }
            snprintf(at->path, path + 1, "%.*s", (int)path, p);
            snprintf(at->names, len - path - 6 + 1, "%.*s", (int)(len - path - 6), p + path + 6);
        }
        p += len;
        if (*p) p++;
    }
    return 0;
}

void pm_places_free(pm_places *a)
{
    int i;
    for (i = 0; i < a->n; i++) { free(a->v[i].path); free(a->v[i].names); }
    free(a->v);
    memset(a, 0, sizeof *a);
}

const char *pm_places_path(const pm_places *a, int place, const char *main)
{
    return place > 0 && place <= a->n ? a->v[place - 1].path : main;
}

static pm_app *row_more(pm_apps *a)
{
    pm_app *more = realloc(a->v, ((size_t)a->n + 1) * sizeof *more);
    if (!more) return NULL;
    a->v = more;
    memset(&a->v[a->n], 0, sizeof *a->v);
    return &a->v[a->n++];
}

static void count_again(pm_apps *a)
{
    int i;
    a->updates = a->restarts = 0;
    for (i = 0; i < a->n; i++) {
        if (a->v[i].action == PM_ACT_UPDATE) a->updates++;
        if (a->v[i].action == PM_ACT_RESTART) a->restarts++;
    }
    pm_apps_sort(a);
}

int pm_apps_place(pm_apps *apps, int place, const char *json, const char *installed)
{
    pm_apps in;
    int i, rc = 0;
    if (pm_apps_build(json, installed, &in) != 0) return -1;
    for (i = 0; !rc && i < in.n; i++) {
        int at = find_name(apps, in.v[i].name);
        pm_app *to = at >= 0 ? &apps->v[at] : NULL;
        if (!in.v[i].installed) continue;
        if (to && to->installed && !(in.v[i].action == PM_ACT_UPDATE && to->action != PM_ACT_UPDATE)) continue;
        if (!to && !(to = row_more(apps))) { rc = -1; break; }
        *to = in.v[i];
        to->place = place;
    }
    pm_apps_free(&in);
    count_again(apps);
    return rc;
}

int pm_apps_away(pm_apps *apps, int place, const char *names)
{
    const char *p = names ? names : "";
    int rc = 0;
    while (*p) {
        size_t len = strcspn(p, " ");
        char name[256];
        if (len && len < sizeof name) {
            int at;
            pm_app *a;
            snprintf(name, sizeof name, "%.*s", (int)len, p);
            at = find_name(apps, name);
            a = at >= 0 ? &apps->v[at] : row_more(apps);
            if (!a) { rc = -1; break; }
            if (!a->installed) {
                snprintf(a->name, sizeof a->name, "%s", name);
                snprintf(a->state, sizeof a->state, "away");
                a->action = PM_ACT_NONE;
                a->place = place;
            }
        }
        p += len;
        while (*p == ' ') p++;
    }
    count_again(apps);
    return rc;
}

/* ---------------------------------------------------------------- details */

static void append(char *out, size_t n, const char *sep, const char *text)
{
    size_t k = strlen(out);
    if (k + strlen(text) + strlen(sep) + 1 > n) return;     /* whole items only */
    snprintf(out + k, n - k, "%s%s", k ? sep : "", text);
}

/* One relation list as words: "name", "name 1.2 or later". */
static void relation_words(const char *j, const js_tok *t, int nt, int obj, const char *key, char *out, size_t n)
{
    int a = js_member(j, t, nt, obj, key), i, e;
    out[0] = 0;
    if (a < 0 || t[a].type != JS_ARR) return;
    for (i = 0; (e = js_elem(t, nt, a, i)) >= 0; i++) {
        char name[256], min[96], item[380];
        jcopy(j, t, nt, e, "name", name, sizeof name);
        jcopy(j, t, nt, e, "min_version", min, sizeof min);
        if (!name[0]) continue;
        snprintf(item, sizeof item, "%s%s%s%s", name, min[0] ? " " : "", min, min[0] ? " or later" : "");
        append(out, n, ", ", item);
    }
}

static int needs_read(const char *j, const js_tok *t, int nt, int obj, pm_needs *out)
{
    int a, i, e;
    memset(out, 0, sizeof *out);
    if (obj < 0 || t[obj].type != JS_OBJ || js_member(j, t, nt, obj, "requires_system") < 0) return -1;
    relation_words(j, t, nt, obj, "depends", out->depends, sizeof out->depends);
    relation_words(j, t, nt, obj, "recommends", out->recommends, sizeof out->recommends);
    relation_words(j, t, nt, obj, "conflicts", out->conflicts, sizeof out->conflicts);
    relation_words(j, t, nt, obj, "replaces", out->replaces, sizeof out->replaces);
    a = js_member(j, t, nt, obj, "needed_by");
    for (i = 0; a >= 0 && t[a].type == JS_ARR && (e = js_elem(t, nt, a, i)) >= 0; i++) {
        char who[256];
        if (js_str(j, t, e, who, sizeof who) == 0) append(out->needed_by, sizeof out->needed_by, ", ", who);
    }
    a = js_member(j, t, nt, obj, "requires_system");
    for (i = 0; t[a].type == JS_ARR && (e = js_elem(t, nt, a, i)) >= 0; i++) {
        char id[128], min[24], state[16], detail[200], item[400], what[170];
        jcopy(j, t, nt, e, "id", id, sizeof id);
        jcopy(j, t, nt, e, "min_version", min, sizeof min);
        jcopy(j, t, nt, e, "state", state, sizeof state);
        jcopy(j, t, nt, e, "detail", detail, sizeof detail);
        if (!id[0]) continue;
        if (!strcmp(min, "0")) min[0] = 0;
        snprintf(what, sizeof what, "%s%s%s", id, min[0] ? " " : "", min);
        snprintf(item, sizeof item, "%s: %s%s%s%s", what, state, detail[0] ? " (" : "", detail, detail[0] ? ")" : "");
        append(out->system, sizeof out->system, "\n", item);
        if (!strcmp(state, "missing")) { out->missing++; append(out->missing_text, sizeof out->missing_text, ", ", what); }
        else if (!strcmp(state, "satisfied")) out->satisfied++;
        else out->undetermined++;
    }
    out->known = 1;
    return 0;
}

int pm_needs_parse(const char *json, pm_needs *out)
{
    js_tok *t = NULL;
    int nt, rc;
    memset(out, 0, sizeof *out);
    if (!json || !json[0]) return -1;
    nt = js_parse_alloc(json, strlen(json), &t, PKG_JSON_MAXTOK);
    rc = nt > 0 ? needs_read(json, t, nt, 0, out) : -1;
    free(t);
    return rc;
}

const char *pm_needs_word(const pm_needs *n)
{
    return !n->known ? "" : n->missing ? "missing" : n->undetermined ? "undetermined" : n->satisfied ? "satisfied" : "none";
}

int pm_details_parse(const char *json, pm_details *out)
{
    js_tok *t = NULL;
    int nt, offers, i, e;
    memset(out, 0, sizeof *out);
    if (!json || !json[0]) return -1;
    nt = js_parse_alloc(json, strlen(json), &t, PKG_JSON_MAXTOK);
    if (nt <= 0 || t[0].type != JS_OBJ || (offers = js_member(json, t, nt, 0, "offers")) < 0 || t[offers].type != JS_ARR) {
        free(t);
        return -1;
    }
    jcopy(json, t, nt, 0, "name", out->name, sizeof out->name);
    jcopy(json, t, nt, 0, "state", out->state, sizeof out->state);
    for (i = 0; out->n < PM_DETAILS_MAX && (e = js_elem(t, nt, offers, i)) >= 0; i++) {
        pm_offer *o = &out->v[out->n];
        char num[32], flag[8];
        if (t[e].type != JS_OBJ) continue;
        jcopy(json, t, nt, e, "source", o->source, sizeof o->source);
        jcopy(json, t, nt, e, "version", o->version, sizeof o->version);
        jcopy(json, t, nt, e, "authority", o->authority, sizeof o->authority);
        jcopy(json, t, nt, e, "target", o->target, sizeof o->target);
        jcopy(json, t, nt, e, "signature", o->signature, sizeof o->signature);
        jcopy(json, t, nt, e, "trust", o->trust, sizeof o->trust);
        jcopy(json, t, nt, e, "license", o->license, sizeof o->license);
        jcopy(json, t, nt, e, "repository", o->repository, sizeof o->repository);
        jcopy(json, t, nt, e, "summary", o->summary, sizeof o->summary);
        jcopy(json, t, nt, e, "category", o->category, sizeof o->category);
        jcopy(json, t, nt, e, "first_added", o->first_added, sizeof o->first_added);
        jcopy(json, t, nt, e, "app_first_added", o->app_first_added, sizeof o->app_first_added);
        jcopy(json, t, nt, e, "revision", num, sizeof num); o->revision = strtoull(num, NULL, 10);
        jcopy(json, t, nt, e, "archive_bytes", num, sizeof num); o->archive_bytes = strtoull(num, NULL, 10);
        jcopy(json, t, nt, e, "chosen", flag, sizeof flag); o->chosen = !strcmp(flag, "true");
        jcopy(json, t, nt, e, "system", flag, sizeof flag); o->system = !strcmp(flag, "true");
        jcopy(json, t, nt, e, "target_matches", flag, sizeof flag); o->target_matches = !strcmp(flag, "true");
        if (o->chosen) needs_read(json, t, nt, js_member(json, t, nt, e, "needs"), &out->needs);
        out->n++;
    }
    free(t);
    return 0;
}

const pm_offer *pm_details_chosen(const pm_details *d)
{
    int i;
    for (i = 0; d && i < d->n; i++) if (d->v[i].chosen) return &d->v[i];
    return NULL;
}
