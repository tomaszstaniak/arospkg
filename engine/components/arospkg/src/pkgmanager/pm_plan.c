/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * Plans, progress and refusals in the words of the window (pm_plan.h). */
#include "pm_plan.h"
#include "apkg.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int starts(const char *line, size_t len, const char *word)
{
    size_t n = strlen(word);
    return len >= n && !memcmp(line, word, n);
}

static void copy_field(char *out, size_t n, const char *from, size_t len)
{
    if (len >= n) len = n - 1;
    memcpy(out, from, len);
    out[len] = 0;
}

pm_plan_pkg *pm_plan_find(pm_plan *p, const char *name)
{
    int i;
    for (i = 0; i < p->n; i++) if (!strcmp(p->v[i].name, name)) return &p->v[i];
    return NULL;
}

static pm_plan_pkg *pkg_add(pm_plan *p, const char *name, size_t len)
{
    char n[256];
    pm_plan_pkg *k;
    copy_field(n, sizeof n, name, len);
    if ((k = pm_plan_find(p, n)) != NULL) return k;
    if (p->n >= PM_PLAN_MAX) { p->overflow = 1; return NULL; }
    k = &p->v[p->n++];
    memset(k, 0, sizeof *k);
    snprintf(k->name, sizeof k->name, "%s", n);
    return k;
}

/* "Selected: NAME VERSION revision N" */
static pm_plan_pkg *selected_line(pm_plan *p, const char *s, size_t len)
{
    const char *end = s + len, *rev = NULL, *q, *sp;
    pm_plan_pkg *k;
    for (q = s; q + 10 <= end; q++) if (!memcmp(q, " revision ", 10)) rev = q;
    if (!rev) return NULL;
    for (sp = rev - 1; sp > s && *sp != ' '; sp--) ;
    if (sp <= s) return NULL;
    if (!(k = pkg_add(p, s, (size_t)(sp - s)))) return NULL;
    copy_field(k->version, sizeof k->version, sp + 1, (size_t)(rev - sp - 1));
    k->revision = strtoull(rev + 10, NULL, 10);
    k->selected = 1;
    return k;
}

/* "; 123 bytes" in a file line */
static unsigned long long line_bytes(const char *s, size_t len)
{
    const char *end = s + len, *q;
    for (q = s; q + 2 < end; q++)
        if (q[0] == ';' && q[1] == ' ' && q[2] >= '0' && q[2] <= '9') {
            char *after;
            unsigned long long v = strtoull(q + 2, &after, 10);
            if (after < end && !strncmp(after, " bytes", 6)) return v;
        }
    return 0;
}

int pm_plan_parse(const char *text, pm_plan *out)
{
    const char *p = text ? text : "";
    pm_plan_pkg *sel = NULL, *folder = NULL, *sys = NULL;
    int line = 0, reqs = 0, seen = 0;
    memset(out, 0, sizeof *out);
    while (*p) {
        size_t len = strcspn(p, "\n");
        const char *s = p;
        p += len;
        if (*p) p++;
        if (len && s[len - 1] == '\r') len--;
        if (line++ == 0) { copy_field(out->action, sizeof out->action, s, len); continue; }
        if (!len) { sel = NULL; folder = NULL; reqs = 0; continue; }
        if (reqs && starts(s, len, "  ")) {
            if (out->nreq < PM_PLAN_REQS) copy_field(out->req[out->nreq++], sizeof out->req[0], s + 2, len - 2);
            {
                char l[200];
                copy_field(l, sizeof l, s, len);
                if (strstr(l, ": missing (") || strstr(l, ": undetermined (")) out->req_missing = 1;
            }
            continue;
        }
        reqs = 0;
        if (starts(s, len, "System requirements")) { reqs = 1; continue; }
        if (starts(s, len, "Channel: ")) {
            if (out->nchannels < PM_PLAN_CHANNELS && len - 9 == 32)
                copy_field(out->channels[out->nchannels++], sizeof out->channels[0], s + 9, 32);
            continue;
        }
        if (starts(s, len, "Selected: ")) { sel = selected_line(out, s + 10, len - 10); seen = 1; continue; }
        if (sel && starts(s, len, "Publisher: ")) {
            copy_field(sel->publisher, sizeof sel->publisher, s + 11, len - 11);
            if (!strcmp(sel->publisher, "none")) sel->publisher[0] = 0;
            continue;
        }
        if (sel && starts(s, len, "Signature: ")) {
            sel->verified = starts(s, len, "Signature: verified");
            sel->unsigned_ = starts(s, len, "Signature: none");
            {
                /* "none (FILE of AROS Archives, SHA-256 X computed here)" */
                static const char mid[] = " of AROS Archives, SHA-256 ";
                const char *q;
                for (q = s + 17; sel->unsigned_ && q + sizeof mid + 64 < s + len; q++)
                    if (!memcmp(q, mid, sizeof mid - 1)) {
                        copy_field(sel->archive, sizeof sel->archive, s + 17, (size_t)(q - s - 17));
                        copy_field(sel->sha256, sizeof sel->sha256, q + sizeof mid - 1, 64);
                        break;
                    }
            }
            continue;
        }
        if (starts(s, len, "Package folder: ")) {
            folder = pkg_add(out, s + 16, len - 16);
            if (folder) folder->changed = 1;
            seen = 1;
            continue;
        }
        if (folder) {
            int *count = starts(s, len, "Create ") ? &folder->create : starts(s, len, "Replace ") ? &folder->replace
                       : starts(s, len, "Remove ") ? &folder->remove : starts(s, len, "Preserve ") ? &folder->preserve : NULL;
            if (count) {
                unsigned long long b = line_bytes(s, len);
                (*count)++;
                if (count == &folder->create || count == &folder->replace) folder->write_bytes += b;
                else if (count == &folder->remove) folder->remove_bytes += b;
                continue;
            }
            folder = NULL;
        }
        if (starts(s, len, "System package: ")) {
            const char *paren = memchr(s + 16, '(', len - 16);
            size_t n = paren ? (size_t)(paren - (s + 16)) : len - 16;
            while (n && s[16 + n - 1] == ' ') n--;
            sys = pkg_add(out, s + 16, n);
            if (sys) { sys->system = 1; sys->changed = 1; }
            out->system = 1;
            seen = 1;
            continue;
        }
        if (sys && starts(s, len, "Bytes to write: ")) { sys->system_bytes = strtoull(s + 16, NULL, 10); continue; }
    }
    return out->action[0] && seen ? 0 : -1;
}

int pm_plan_merge(pm_plan *into, const pm_plan *from)
{
    int i, j;
    if (!into->action[0]) snprintf(into->action, sizeof into->action, "%s", from->action);
    for (i = 0; i < from->n; i++) {
        const pm_plan_pkg *f = &from->v[i];
        pm_plan_pkg *t = pm_plan_find(into, f->name);
        if (!t) {
            if (into->n >= PM_PLAN_MAX) { into->overflow = 1; return -1; }
            into->v[into->n++] = *f;
        } else if (f->changed || f->refused[0] || !t->changed) {
            int was = t->changed;
            *t = *f;
            t->changed |= was && !f->refused[0];
        }
    }
    for (i = 0; i < from->nchannels; i++) {
        for (j = 0; j < into->nchannels && strcmp(into->channels[j], from->channels[i]); j++) ;
        if (j == into->nchannels && into->nchannels < PM_PLAN_CHANNELS)
            memcpy(into->channels[into->nchannels++], from->channels[i], sizeof into->channels[0]);
    }
    for (i = 0; i < from->nreq; i++) {
        for (j = 0; j < into->nreq && strcmp(into->req[j], from->req[i]); j++) ;
        if (j == into->nreq && into->nreq < PM_PLAN_REQS)
            memcpy(into->req[into->nreq++], from->req[i], sizeof into->req[0]);
    }
    into->req_missing |= from->req_missing;
    into->system |= from->system;
    into->overflow |= from->overflow;
    return 0;
}

int pm_plan_parse_all(const char *text, pm_plan *out, int *plans)
{
    const char *p = text ? text : "";
    pm_plan *one = malloc(sizeof *one);
    int sections = 0, with_plan = 0;
    size_t open = strlen(PM_PLAN_SECTION_OPEN), close = strlen(PM_PLAN_SECTION_CLOSE);
    memset(out, 0, sizeof *out);
    if (plans) *plans = 0;
    if (!one) return -1;
    while (*p) {
        size_t len = strcspn(p, "\n");
        const char *body, *next;
        char name[256];
        int refused;
        if (len <= open + close || memcmp(p, PM_PLAN_SECTION_OPEN, open) || memcmp(p + len - close, PM_PLAN_SECTION_CLOSE, close)) {
            p += len; if (*p) p++;
            continue;
        }
        copy_field(name, sizeof name, p + open, len - open - close);
        refused = strlen(name) > strlen(PM_PLAN_REFUSED)
                  && !strcmp(name + strlen(name) - strlen(PM_PLAN_REFUSED), PM_PLAN_REFUSED);
        if (refused) name[strlen(name) - strlen(PM_PLAN_REFUSED)] = 0;
        body = p + len; if (*body) body++;
        /* The section runs to the next header line. */
        for (next = body; *next; ) {
            size_t l = strcspn(next, "\n");
            if (l > open + close && !memcmp(next, PM_PLAN_SECTION_OPEN, open) && !memcmp(next + l - close, PM_PLAN_SECTION_CLOSE, close))
                break;
            next += l; if (*next) next++;
        }
        sections++;
        if (refused) {
            pm_plan_pkg *k = pkg_add(out, name, strlen(name));
            if (k) {
                copy_field(k->refused, sizeof k->refused, body, strcspn(body, "\n"));
                if (!k->refused[0]) snprintf(k->refused, sizeof k->refused, "refused");
                k->changed = 0;
            }
        } else {
            size_t n = (size_t)(next - body);
            char *copy = malloc(n + 1);
            if (copy) {
                memcpy(copy, body, n); copy[n] = 0;
                if (pm_plan_parse(copy, one) == 0) { pm_plan_merge(out, one); with_plan++; }
                free(copy);
            }
        }
        p = next;
    }
    free(one);
    if (!out->action[0]) snprintf(out->action, sizeof out->action, "Update all");
    if (plans) *plans = with_plan;
    return sections ? 0 : -1;
}

const pm_plan_pkg *pm_plan_unshown(const pm_plan *p, const pm_plan *shown)
{
    int i, j;
    for (i = 0; i < p->n; i++) {
        const pm_plan_pkg *k = &p->v[i], *s = NULL;
        if (!k->changed) continue;
        for (j = 0; j < shown->n; j++) if (!strcmp(shown->v[j].name, k->name)) { s = &shown->v[j]; break; }
        if (!s || !s->changed || s->refused[0] || s->selected != k->selected || s->system != k->system
            || (k->selected && (strcmp(s->version, k->version) || s->revision != k->revision)))
            return k;
    }
    return NULL;
}

void pm_size_text(unsigned long long b, char *out, size_t n)
{
    const unsigned long long mb = 1024ULL * 1024, gb = mb * 1024;
    if (b < 1024) snprintf(out, n, "%llu byte%s", b, b == 1 ? "" : "s");
    else if (b < mb) snprintf(out, n, "%llu KB", (b + 512) / 1024);
    else {
        /* Tenths, rounded: 3565158 bytes are 3.4 MB. */
        unsigned long long unit = b < gb ? mb : gb, tenths = (b * 10 + unit / 2) / unit;
        snprintf(out, n, "%llu.%llu %s", tenths / 10, tenths % 10, unit == mb ? "MB" : "GB");
    }
}

typedef struct { char *out; size_t n, k; } buf;

static void put(buf *b, const char *fmt, ...)
#ifdef __GNUC__
    __attribute__((format(printf, 2, 3)))
#endif
    ;
static void put(buf *b, const char *fmt, ...)
{
    va_list ap;
    int w;
    if (b->k >= b->n) return;
    va_start(ap, fmt);
    w = vsnprintf(b->out + b->k, b->n - b->k, fmt, ap);
    va_end(ap);
    if (w < 0) return;
    b->k = (size_t)w >= b->n - b->k ? b->n - 1 : b->k + (size_t)w;
}

static const char *iv_of(const pm_plan_ctx *c, const char *name)
{
    const char *v = c && c->installed_version ? c->installed_version(c->user, name) : NULL;
    return v && v[0] ? v : NULL;
}

/* One package's change, as a line under "What changes". */
/* The revision of an archive is when it was uploaded: YYYYMMDDhhmm. */
static void put_revision(buf *b, const pm_plan_pkg *k)
{
    unsigned long long day = k->revision / 10000;
    if (!k->revision) return;
    if (k->archive[0]) put(b, " (uploaded %04llu-%02llu-%02llu)", day / 10000, day / 100 % 100, day % 100);
    else put(b, " (revision %llu)", k->revision);
}
static void pkg_line(buf *b, const pm_plan_pkg *k, const pm_plan_ctx *c)
{
    char w[32], r[32];
    const char *iv = iv_of(c, k->name);
    int requested = c && c->requested && !strcmp(c->requested, k->name);
    pm_size_text(k->write_bytes, w, sizeof w);
    pm_size_text(k->remove_bytes, r, sizeof r);
    if (k->refused[0]) { put(b, "  \33bNot updated:\33n %s: %s\n", k->name, k->refused); return; }
    if (k->system) {
        pm_size_text(k->system_bytes, w, sizeof w);
        put(b, "  \33bSystem package\33n %s%s%s -> %s: %s of system files (requires a newer AROS ISO)\n", k->name,
            iv ? " " : "", iv ? iv : "", k->version[0] ? k->version : "new", w);
        return;
    }
    if (!k->selected) {
        put(b, "  \33bRemove\33n %s%s%s: %d file%s, %s freed\n", k->name, iv ? " " : "", iv ? iv : "",
            k->remove, k->remove == 1 ? "" : "s", r);
        return;
    }
    if (iv && strcmp(iv, k->version))
        put(b, "  \33bUpdate\33n %s %s -> %s", k->name, iv, k->version);
    else if (iv)
        put(b, "  \33bReinstall\33n %s %s", k->name, k->version);
    else
        put(b, "  \33bInstall\33n %s %s", k->name, k->version);
    put_revision(b, k);
    put(b, ": ");
    if (c && c->requested && !requested && !iv) put(b, "needed by %s; ", c->requested);
    if (iv) {
        int changed = k->create + k->replace;
        put(b, "%d file%s new or changed", changed, changed == 1 ? "" : "s");
        if (k->preserve) put(b, ", %d kept", k->preserve);
        if (k->remove) put(b, ", %d removed", k->remove);
        put(b, "; %s to write\n", w);
    } else put(b, "%d file%s, %s\n", k->create, k->create == 1 ? "" : "s", w);
}

/* The one package a plan was asked for, when nothing else changes: the
   heading has its name and what is done to it, so neither is said again. */
static void only_line(buf *b, const pm_plan_pkg *k, const pm_plan_ctx *c)
{
    char w[32], r[32];
    const char *iv = iv_of(c, k->name);
    pm_size_text(k->write_bytes, w, sizeof w);
    pm_size_text(k->remove_bytes, r, sizeof r);
    if (!k->selected) {
        if (iv) put(b, "\33bVersion:\33n %s\n", iv);
        put(b, "\33bFiles:\33n %d to remove, %s freed\n", k->remove, r);
        return;
    }
    put(b, "\33bVersion:\33n ");
    if (iv && strcmp(iv, k->version)) put(b, "%s -> ", iv);
    put(b, "%s", k->version);
    put_revision(b, k);
    put(b, "\n\33bFiles:\33n ");
    if (iv) {
        put(b, "%d new or changed", k->create + k->replace);
        if (k->preserve) put(b, ", %d kept", k->preserve);
        if (k->remove) put(b, ", %d removed", k->remove);
    } else put(b, "%d", k->create);
    put(b, ", %s to write", w);
    if (k->remove_bytes) put(b, ", %s freed", r);
    put(b, "\n");
}

/* A publisher known by its key alone: 32 hexadecimal digits, which tell the
   user nothing. Technical details has them. */
static int is_id(const char *s)
{
    return strlen(s) == 32 && strspn(s, "0123456789abcdef") == 32;
}

size_t pm_plan_format(const pm_plan *p, const pm_plan_ctx *c, char *out, size_t n)
{
    buf b;
    int i, changes = 0, updates = 0, itself = 0, unsigned_ = 0, unverified = 0, refused = 0, arriving = 0;
    const pm_plan_pkg *only = NULL;
    unsigned long long wr = 0, rm = 0;
    char size[32], publishers[300] = "";
    b.out = out; b.n = n; b.k = 0;
    if (!n) return 0;
    out[0] = 0;
    put(&b, "\33b%s\33n\n\n", c && c->title ? c->title : p->action);
    for (i = 0; i < p->n; i++) {
        const pm_plan_pkg *k = &p->v[i];
        if (k->refused[0]) { refused++; continue; }
        if (!k->changed) continue;
        only = changes++ ? NULL : k;
        wr += k->system ? k->system_bytes : k->write_bytes;
        rm += k->remove_bytes;
        if (k->selected && iv_of(c, k->name)) {
            /* The manager's own package: nobody can close the window that
               asks, and nobody has to. */
            if (strcmp(k->name, "apkg")) updates++; else itself = 1;
        }
        if (k->selected) arriving++;
        if (k->selected && !k->system && !k->verified) { if (k->unsigned_) unsigned_++; else unverified++; }
        if (k->publisher[0] && !is_id(k->publisher) && !strstr(publishers, k->publisher) && strlen(publishers) + strlen(k->publisher) + 3 < sizeof publishers)
            snprintf(publishers + strlen(publishers), sizeof publishers - strlen(publishers), "%s%s",
                     publishers[0] ? ", " : "", k->publisher);
    }
    if (only && (only->system || refused || !c || !c->title || !c->requested || strcmp(c->requested, only->name)))
        only = NULL;
    if (!changes) put(&b, "Nothing to change: %s\n", refused ? "no package can be updated now." : "everything is up to date.");
    else if (only) only_line(&b, only, c);
    else {
        put(&b, "\33bWhat changes\33n\n");
        for (i = 0; i < p->n; i++) if (p->v[i].changed && !p->v[i].refused[0]) pkg_line(&b, &p->v[i], c);
        if (p->overflow) put(&b, "  and more (see Technical details)\n");
    }
    if (refused) {
        put(&b, "\n\33bCannot be updated now\33n\n");
        for (i = 0; i < p->n; i++) if (p->v[i].refused[0]) put(&b, "  %s: %s\n", p->v[i].name, p->v[i].refused);
    }
    if (changes) {
        if (!only) put(&b, "\n");
        if (c && c->location && arriving && !p->system) put(&b, "\33bLocation:\33n %s\n", c->location);
        if (p->nchannels) {
            put(&b, "\33bFrom:\33n ");
            for (i = 0; i < p->nchannels; i++) {
                const char *s = c && c->channel_source ? c->channel_source(c->user, p->channels[i]) : NULL;
                put(&b, "%s%s", i ? ", " : "", s ? s : p->channels[i]);
            }
            put(&b, "\n");
        }
        for (i = 0; i < p->n; i++)
            if (p->v[i].selected && p->v[i].changed && p->v[i].archive[0])
                put(&b, "\33bFrom:\33n AROS Archives\n\33bSignature:\33n none. The author cannot be verified.\n");
        if (c && c->release && arriving) put(&b, "\33bRelease:\33n %s\n", c->release);
        if (publishers[0]) put(&b, "\33bPublisher:\33n %s\n", publishers);
        /* Of what comes in: a removal has nothing to say about signatures. */
        if (arriving && !(only && only->archive[0])) put(&b, "\33bSignatures:\33n %s\n", unverified ? "NOT all verified (see Technical details)"
                                        : unsigned_ ? "some packages are unsigned (imported from arospkg 0.8)"
                                                    : "verified for every package");
        if (!only) {
            /* What the lines above come to. */
            pm_size_text(wr, size, sizeof size);
            put(&b, "\33bDisk:\33n %s to write", size);
            if (rm) { pm_size_text(rm, size, sizeof size); put(&b, ", %s freed", size); }
            put(&b, "\n");
        }
        if (p->nreq) {
            if (!p->req_missing)
                put(&b, "\33bThis system:\33n meets the requirements\n");
            else {
                put(&b, "\33bThis system does not provide everything:\33n\n");
                for (i = 0; i < p->nreq; i++)
                    if (strstr(p->req[i], ": missing (") || strstr(p->req[i], ": undetermined ("))
                        put(&b, "  %s\n", p->req[i]);
            }
        }
        if (p->system)
            put(&b, "\n\33bThese system files are in use and cannot be replaced now.\33n To update the system, boot "
                    "from a newer AROS ISO and run S:apkg-update-system.\n");
        else {
            if (updates) put(&b, "\nClose the programs being updated first.\n");
            if (itself) put(&b, "\nRestart PkgManager after the update to use the new version.\n");
        }
    }
    return b.k;
}

void pm_recover_command(const char *root, char *out, size_t n)
{
    /* The same command apkg doctor itself gives. */
    if (!root || !root[0] || !strcasecmp(root, "SYS:Packages")) snprintf(out, n, "apkg doctor --retry");
    else if (strchr(root, ' ')) snprintf(out, n, "apkg doctor --retry --root \"%s\"", root);
    else snprintf(out, n, "apkg doctor --retry --root %s", root);
}

void pm_downloads_text(unsigned long long files, unsigned long long bytes, unsigned long long limit,
                       char *out, size_t n)
{
    char a[32], most[32];
    size_t k;
    pm_size_text(bytes, a, sizeof a);
    pm_size_text(limit, most, sizeof most);
    if (!files) k = (size_t)snprintf(out, n, "\33bDownloaded archives:\33n none\n");
    else k = (size_t)snprintf(out, n, "\33bDownloaded archives:\33n %llu, %s\n", files, a);
    if (k >= n) return;
    if (limit) snprintf(out + k, n - k, "\33bLimit:\33n %s\n\n"
                                        "Saved archives are reused for reinstallation. The least recently used\n"
                                        "are removed when the limit is reached.", most);
    else snprintf(out + k, n - k, "\33bLimit:\33n archives are not kept");
}

int pm_progress_text(int phase, const char *unit, const char *subject, unsigned long long done,
                     unsigned long long total, int known, char *out, size_t n)
{
    static const char *const words[] = { "Checking", "Downloading", "Preparing", "Installing", "Finishing", "Recovering" };
    const char *word = phase >= 0 && phase < 6 ? words[phase] : "Working";
    char what[48] = "", a[32], t[32];
    int pct = -1;
    size_t k;
    if (subject && subject[0]) {
        /* A name, not a path or a digest: the last part, shortened. */
        const char *s = strrchr(subject, '/');
        s = s ? s + 1 : subject;
        if (!strcmp(s, "current")) s = "the catalogue";     /* a channel's newest snapshot */
        if (strspn(s, "0123456789abcdef") < 32 && !strchr(s, ':')) snprintf(what, sizeof what, " %s", s);
        if (strstr(s, "-aros-") && !strchr(s, '.')) what[0] = 0;    /* the build's target: the user's own system */
        if (what[0] && strlen(s) > 32) snprintf(what + 30, sizeof what - 30, "...");
    }
    if (known && total) pct = done >= total ? 100 : (int)(done * 100 / total);
    k = (size_t)snprintf(out, n, "%s%s", word, what);
    if (k >= n) return pct;
    if (unit && !strcmp(unit, "bytes")) {
        pm_size_text(done, a, sizeof a);
        pm_size_text(total, t, sizeof t);
        if (known && total) snprintf(out + k, n - k, ": %s of %s", a, t);
        else if (done) snprintf(out + k, n - k, ": %s", a);
        else snprintf(out + k, n - k, "...");
    } else if (known && total)
        snprintf(out + k, n - k, ": %llu of %llu%s%s", done, total, unit && unit[0] ? " " : "", unit ? unit : "");
    else snprintf(out + k, n - k, "...");
    return pct;
}

static int has(const char *s, const char *word)
{
    return s && strstr(s, word) != NULL;
}

/* Free space and write protection explain what could not be written, and
   nothing else. */
static const char *io_advice(const char *m)
{
    static const char *const writing[] = {"write", "written", "create", "make a directory", "full", "put ", "replace",
                                          "set aside", "set the", "flush", "rename", "move", "copy", "delete", "remove", "save"};
    size_t i;
    if (has(m, "cannot read") || has(m, "be read") || has(m, "cannot find") || has(m, "look for"))
        return "Check that the volume is available and that the file can be read.";
    for (i = 0; i < sizeof writing / sizeof writing[0]; i++)
        if (has(m, writing[i])) return "Check that the volume has free space and is not write-protected.";
    return "Check that the volume is available.";
}

pm_restart pm_explain_plain(int status, const char *message, const char *subject, const char *root,
                            char *what, size_t whatn, char *todo, size_t todon)
{
    pm_restart r = pm_explain(status, message, subject, root, what, whatn, todo, todon);
    const char *m = message ? message : "";
    switch (status) {
    case APKG_BUSY: case APKG_RECOVERY_REQUIRED: case APKG_NETWORK: case APKG_NOMEM: case APKG_IO: case APKG_LIMIT:
        return r;       /* true whoever asks */
    case APKG_INVALID:
        /* An archive that could not be unpacked: for want of room, or damaged. */
        snprintf(todo, todon, "%s", has(m, "write") || has(m, "create") || has(m, "full") ? io_advice(m) : "");
        return PM_RESTART_NONE;
    }
    /* The reason is all there is: no other package, no trust and no plan is
       involved, and nothing has to be recovered. */
    if (todon) todo[0] = 0;
    return PM_RESTART_NONE;
}

pm_restart pm_explain(int status, const char *message, const char *subject, const char *root,
                      char *what, size_t whatn, char *todo, size_t todon)
{
    const char *m = message ? message : "";
    pm_restart r = PM_RESTART_NONE;
    const char *t;
    char again[600];
    pm_recover_command(root, again, sizeof again);
    if (status == APKG_BUSY && !strncmp(m, "in use;", 7)) m = "in use"; /* the advice is below */
    if (m[0] && subject && subject[0]) snprintf(what, whatn, "%s: %s", m, subject);
    else if (m[0]) snprintf(what, whatn, "%s", m);
    else snprintf(what, whatn, "refused (status %d)", status);
    switch (status) {
    case APKG_UNSUPPORTED:
        if (has(m, "running system")) {
            r = PM_RESTART_SYSTEM;
            t = "System files in use cannot be replaced. To update the system, boot from a newer AROS ISO and run "
                "S:apkg-update-system.";
        } else t = has(m, "archive") || has(m, "import its applications") ? "" : "Unsupported on this system.";
        break;
    case APKG_BUSY:
        if (has(m, "could not finish")) {
            r = PM_RESTART_RECOVER;
            snprintf(todo, todon, "The operation was interrupted because a file was in use. Close the application or "
                                  "restart AROS, then in a Shell, run: %s", again);
            return r;
        }
        r = PM_RESTART_CLOSE;
        t = "Close the program that uses it and try again. If none is running, restart AROS.";
        break;
    case APKG_RECOVERY_REQUIRED:
        snprintf(todo, todon, "An earlier operation was interrupted. In a Shell, run: %s\nIf it "
                 "reports that a file is in use, restart AROS first.", again);
        return PM_RESTART_RECOVER;
    case APKG_POLICY:
        if (has(m, "system package")) {
            r = PM_RESTART_SYSTEM;
            t = "System packages cannot be installed from application sources. To update the system, boot "
                "from a newer AROS ISO and run S:apkg-update-system.";
        } else t = "Blocked by this system's package policy.";
        break;
    case APKG_NETWORK:
        t = has(m, "saved catalogue") ? "The source is not available. Try again later, or choose Refresh."
                                  : "Check the network connection and the source address, then choose Refresh.";
        break;
    case APKG_NOT_FOUND:
        t = has(m, "location is not available") ? "Make its volume available, or choose another location."
          : has(m, "lists no sources") ? "Add a software source in Settings > Preferences."
          : has(m, "disabled") ? "Enable a software source in Settings > Preferences."
          : has(m, "no saved catalogue") ? "Refresh that source in Settings > Preferences, or disable it."
          : "It may have been removed or renamed. Choose Refresh.";
        break;
    case APKG_CONFLICT:
        t = has(m, "another publisher") || has(m, "other authority")
            ? "The installed copy comes from another publisher. Remove it before installing this build."
            : has(m, "different authors") || has(m, "no defined order")
            ? "Several sources offer different packages under this name. Disable all but one of them in Settings > "
              "Preferences."
            : has(m, "a location cannot") || has(m, "choose another one") || has(m, "own trust policy")
            ? "Choose another location."
            : "An existing file or drawer belongs to another package or was modified locally.";
        break;
    case APKG_TARGET:
        t = "No enabled source has a build for this CPU and ABI.";
        break;
    /* Signed by someone this system does not trust; or a signature that does
       not verify. An archive nobody signed is neither: it is confirmed. */
    case APKG_TRUST:
        t = has(m, "source") || has(m, "channel") ? "It is signed, but this system does not trust its publisher."
                                                : "The package is signed, but this system does not trust its publisher.";
        break;
    case APKG_SIGNATURE:
        t = "The signature is not valid. The package may be damaged or modified; contact its publisher.";
        break;
    case APKG_INTEGRITY:
        t = "The download does not match its signed checksum. Choose Refresh and try again. If the error persists, "
            "contact the publisher.";
        break;
    case APKG_STALE:
        t = "The installation plan is out of date. Start the operation again to review the new plan.";
        break;
    case APKG_DEPENDENCY: case APKG_REQUIREMENT:
        if (has(m, "another installed package needs it")) {
            t = "Remove the packages that need it first.";
            break;
        }
        t = "Install the missing requirement first, or contact the publisher.";
        break;
    case APKG_IO:
        t = io_advice(m);
        break;
    case APKG_LIMIT:
        t = "An apkg limit was exceeded. Disable some software sources or close other programs, then try again.";
        break;
    case APKG_NOMEM:
        t = "Close other programs and try again.";
        break;
    case APKG_CANCELLED:
        t = "";
        break;
    default:
        t = "To check whether recovery is required, run in a Shell: apkg doctor";
        break;
    }
    snprintf(todo, todon, "%s", t);
    return r;
}
