/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * The everyday commands (classic.h). */
#include "classic.h"
#include "apkg_client.h"
#include "apkg_release.h"
#ifdef APKG_RELEASE_UPDATE
#include "selfupdate.h"
#endif
#include "internal.h"
#include "../../components/arospkg/src/pkgmanager/pm_plan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __AROS__
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/workbench.h>
#endif

const char apkg_classic_help[] =
    "Usage: apkg COMMAND [NAME...] [--root DRAWER]\n"
    "Applications are in SYS:Packages unless --root names another drawer.\n\n"
    "Everyday commands:\n"
    "  update                 fetch the list of available software\n"
    "  search [TEXT]          available software\n"
    "  show NAME              description of a package and its installed version\n"
    "  install NAME...        install; asks first when other packages change\n"
    "  list                   installed packages\n"
    "  outdated [--all]       installed packages with a newer version\n"
    "  upgrade NAME... | --all\n"
    "  remove NAME...         remove; files you added or changed stay\n"
    "  rollback NAME          restore the version before the last change\n"
    "  verify NAME            compare installed files with the package\n"
    "  info NAME              the record of an installed package\n"
    "  recent [--limit N] [--since YYYY-MM-DD] [--builds]\n"
    "  run NAME | DRAWER      start an application\n"
    "  open NAME              open its drawer on the desktop\n"
    "  doctor [--retry]       check for interrupted operations; --retry recovers\n"
    "  self-update [--check]  update apkg and PkgManager\n"
    "Options: --yes, --dry-run, --json (list, search, outdated, info)\n";

typedef struct {
    const char *root, *command, *since;
    const char *names[32];
    int nnames, yes, dry, json, all, retry, builds;
    long limit;
} line;

static const char *const commands[] = {
    "list", "show", "info", "search", "install", "upgrade", "update", "outdated", "recent",
    "rollback", "remove", "verify", "doctor", "run", "open", NULL};

static int is_command(const char *w) {
    for (int i = 0; commands[i]; i++)
        if (!strcmp(w, commands[i]))
            return 1;
    return 0;
}
/* Options that take the next word. */
static int takes_word(const char *w) {
    return !strcmp(w, "--root") || !strcmp(w, "--limit") || !strcmp(w, "--since");
}
int apkg_classic_wanted(int argc, char **argv) {
    const char *command = NULL, *first = NULL;
    int root = 0, words = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') {
            if (!strcmp(argv[i], "--root"))
                root = 1;
            if (takes_word(argv[i]))
                i++;
        } else if (!command)
            command = argv[i];
        else if (!words++)
            first = argv[i];
    }
    if (!command || !is_command(command))
        return 0;
    if (root || !first)
        return 1;
    /* run DRAWER is one word; run ROOT NAME two. */
    if (!strcmp(command, "run") && words == 1)
        return 1;
    return !strpbrk(first, ":/");
}

static int interactive(void) {
#ifdef __AROS__
    return IsInteractive(Input()) && IsInteractive(Output());
#else
    return isatty(0) && isatty(1);
#endif
}
static int go_ahead(const char *question) {
    char answer[16];
    printf("%s [y/N] ", question);
    fflush(stdout);
    if (fgets(answer, sizeof answer, stdin) && (answer[0] == 'y' || answer[0] == 'Y'))
        return 1;
    puts("Nothing was changed.");
    return 0;
}
/* What PkgManager's window calls something, as the Shell does it. */
static void in_shell_words(char *text, size_t size) {
    static const char *const words[][2] = {
        {"Choose Refresh", "Type apkg update"},
        {"choose Refresh", "type apkg update"},
        {"in Settings > Preferences", "in PkgManager's Settings > Preferences"}};
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        char *at = strstr(text, words[i][0]), rest[500];
        if (!at)
            continue;
        snprintf(rest, sizeof rest, "%s", at + strlen(words[i][0]));
        snprintf(at, size - (size_t)(at - text), "%s%s", words[i][1], rest);
    }
}
/* The refusal in PkgManager's words, with what to do about it. */
static int fail(const line *l, apkg_status code, apkg_error *e) {
    char what[500], todo[500] = "", message[300] = "", subject[300] = "";
    if (e) {
        const apkg_error_view *v = apkg_error_get(e);
        snprintf(message, sizeof message, "%.*s", (int)v->message.size, v->message.data ? v->message.data : "");
        snprintf(subject, sizeof subject, "%.*s", (int)v->subject.size, v->subject.data ? v->subject.data : "");
    }
    pm_explain((int)code, message, subject, l->root, what, sizeof what, todo, sizeof todo);
    in_shell_words(todo, sizeof todo);
    fprintf(stderr, "%s\n", what);
    if (*todo)
        fprintf(stderr, "%s\n", todo);
    apkg_error_free(e);
    return 10;
}

/* Progress: one line for every tenth of a step, when a person is reading. */
typedef struct {
    int phase, step;
    char subject[96];
} shown_progress;
static apkg_event_action progress(void *user, const apkg_event *ev) {
    shown_progress *p = user;
    char text[200], unit[16], subject[96];
    int percent;
#ifdef __AROS__
    if (ev->cancellable && (SetSignal(0, 0) & SIGBREAKF_CTRL_C)) {
        SetSignal(0, SIGBREAKF_CTRL_C);
        return APKG_REQUEST_CANCEL;
    }
#endif
    if (ev->kind != APKG_EVENT_PROGRESS || ev->total.state != APKG_KNOWN || !ev->total.value)
        return APKG_CONTINUE;
    snprintf(unit, sizeof unit, "%.*s", (int)ev->unit.size, ev->unit.data ? ev->unit.data : "");
    snprintf(subject, sizeof subject, "%.*s", (int)ev->subject.size, ev->subject.data ? ev->subject.data : "");
    percent = pm_progress_text((int)ev->phase, unit, strcmp(unit, "files") ? subject : "", ev->completed,
                               ev->total.value, 1, text, sizeof text);
    if ((int)ev->phase != p->phase || (strcmp(unit, "files") && strcmp(subject, p->subject))) {
        p->phase = (int)ev->phase;
        p->step = 0;
        snprintf(p->subject, sizeof p->subject, "%s", subject);
    }
    if (!strcmp(unit, "packages")) {
        printf("  %s (%llu of %llu)\n", subject, (unsigned long long)ev->completed, (unsigned long long)ev->total.value);
        fflush(stdout);
        return APKG_CONTINUE;
    }
    if (percent < 0 || percent / 10 <= p->step)
        return APKG_CONTINUE;
    p->step = percent / 10;
    printf("  %s\n", text);
    fflush(stdout);
    return APKG_CONTINUE;
}

/* A plan is asked about when it changes more than what was named. */
typedef struct {
    const line *l;
    const char *name;
    int asked, unanswered;
} choice;
static int agree(void *user, const apkg_plan *plan, const char *text) {
    choice *c = user;
    static pm_plan p;
    int others = 0;
    (void)plan;
    c->asked = 1;
    if (c->l->dry) {
        fputs(text, stdout);
        return 0;
    }
    if (pm_plan_parse(text, &p)) {
        /* A plan these words do not cover is shown as the engine wrote it. */
        fputs(text, stdout);
        others = 1;
    } else {
        for (int i = 0; i < p.n; i++)
            if (p.v[i].changed && strcmp(p.v[i].name, c->name))
                others++;
        others += p.overflow + p.system;
        if (others) {
            puts("This also changes:");
            for (int i = 0; i < p.n; i++)
                if (p.v[i].changed && strcmp(p.v[i].name, c->name))
                    printf("  %s %s %s\n", p.v[i].selected ? "install" : "remove", p.v[i].name, p.v[i].version);
        }
        for (int i = 0; i < p.nreq; i++)
            if (p.req_missing)
                printf("  %s\n", p.req[i]);
    }
    if (!others || c->l->yes)
        return 1;
    if (interactive() && go_ahead("Continue?"))
        return 1;
    if (!interactive())
        fputs("Nothing was changed. Repeat the command with --yes to continue, or with --dry-run to see the plan.\n",
              stderr);
    c->unanswered = 1;
    return 0;
}
static int agree_all(void *user, const apkg_plan *plan, const char *text) {
    (void)user;
    (void)plan;
    (void)text;
    return 1;
}

/* The drawer as these commands need it: 0.8's taken over, a new one set up
 * when something is to be installed. 0 or the exit code. */
static int prepare(const line *l) {
    char *state = NULL, *report = NULL, mark[AK_PATH], due[AK_PATH];
    apkg_error *e = NULL;
    apkg_result *r = NULL;
    shown_progress shown = {-1, 0, ""};
    apkg_observer observer = {progress, &shown, NULL};
    int kept = 0, left = 0, fresh = 0, owed = 0;
    size_t n = strlen(l->root);
    apkg_status code = apkg_client_root_status(l->root, 0, &state, &e);
    if (code)
        return fail(l, code, e);
    snprintf(mark, sizeof mark, "%s%s.apkg-legacy/takeover", l->root,
             n && (l->root[n - 1] == ':' || l->root[n - 1] == '/') ? "" : "/");
    if (!strncmp(state, "absent", 6))
        fresh = !strcmp(l->command, "update") || !strcmp(l->command, "install") || !strcmp(l->command, "search");
    else if (strncmp(state, "legacy", 6) && access(mark, F_OK)) {
        /* A takeover that could not reach AROS Packages owes the source. */
        owed = (!strcmp(l->command, "update") || !strcmp(l->command, "search") || !strcmp(l->command, "install")) &&
               !ak_path(due, l->root, AK_SOURCE_DUE) && ak_exists(due) == 1;
        if (!owed) {
            apkg_client_text_free(state);
            return 0;
        }
    }
    apkg_client_text_free(state);
    if (l->dry)
        return 0;
    if (!fresh && !owed) {
        fprintf(stderr, "Importing applications from arospkg 0.8 in %s...\n", l->root);
        code = apkg_client_takeover(l->root, NULL, l->json ? NULL : &observer, &report, &e);
        if (code) {
            apkg_client_text_free(report);
            return fail(l, code, e);
        }
        for (const char *p = report; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
            if (!strncmp(p, "kept ", 5))
                kept++;
            else if (!strncmp(p, "left ", 5)) {
                if (!left++)
                    fputs("Not imported (their files were left as they are):\n", stderr);
                fprintf(stderr, "  %.*s\n", (int)strcspn(p + 5, "\n"), p + 5);
            }
        }
        if (kept)
            fprintf(stderr, "Imported %d application%s.\n", kept, kept == 1 ? "" : "s");
        apkg_client_text_free(report);
        apkg_error_free(e);
        e = NULL;
    }
    code = apkg_client_packages_setup(l->root, NULL, NULL, NULL, agree_all, NULL, NULL, &r, &e);
    apkg_result_free(r);
    if (code && fresh)
        return fail(l, code, e);
    if (code) {
        const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
        fprintf(stderr, "AROS Packages was not added: %.*s\nTry again with: apkg update%s%s\n",
                v && v->message.size ? (int)v->message.size : 13, v && v->message.size ? v->message.data : "unknown error",
                strcmp(l->root, "SYS:Packages") ? " --root " : "", strcmp(l->root, "SYS:Packages") ? l->root : "");
    }
    apkg_error_free(e);
    return 0;
}

/* "arospkg" was a package of 0.8 and is apkg with its PkgManager. In a root
 * 0.8 still manages it can go back to its previous version there, and must do
 * so before the import: afterwards it is no package. -1: not this case. */
static int own_rollback(const line *l) {
#ifdef APKG_RELEASE_UPDATE
    char *state = NULL;
    int legacy = 0;
    if (strcmp(l->command, "rollback") || strcmp(l->names[0], "arospkg") || l->dry)
        return -1;
    if (!apkg_client_root_status(l->root, 0, &state, NULL))
        legacy = !strncmp(state, "legacy", 6);
    apkg_client_text_free(state);
    return legacy ? apkg_self_rollback(l->root) : -1;
#else
    (void)l;
    return -1;
#endif
}
/* The same name once the root is imported: what to do instead. */
static int own_program(const line *l, const char *name) {
    char drawer[AK_PATH], record[AK_PATH];
    const char *root = strcmp(l->root, "SYS:Packages") ? l->root : "";
    if (strcmp(name, "arospkg") || ak_path(drawer, l->root, "arospkg") || ak_exists(drawer) != 1)
        return 0;
    if (!strcmp(l->command, "rollback")) {
        fputs("apkg and PkgManager are no longer installed as a package,\n"
              "so there is no package version to go back to.\n", stderr);
        if (!ak_path(record, l->root, ".apkg-legacy/db/previous/arospkg.json") && ak_exists(record) == 1)
            fprintf(stderr, "The version from before the import can be restored together\n"
                            "with the package list of arospkg 0.8:\n"
                            "  apkg migrate back \"%s\"\n"
                            "  apkg rollback arospkg%s%s%s\n"
                            "Applications installed, updated or removed since the import\n"
                            "stay as they are now. arospkg 0.8 will not know about those\n"
                            "changes.\n",
                    l->root, *root ? " --root \"" : "", root, *root ? "\"" : "");
    } else if (!strcmp(l->command, "install") || !strcmp(l->command, "upgrade"))
        fputs("apkg and PkgManager are updated with: apkg self-update\n", stderr);
    else
        return 0;
    return 1;
}

/* One tab-separated row of apkg_client_source_search. */
typedef struct {
    char *name, *version, *source, *state, *also, *summary;
} row;
static char *next_row(char *p, row *r) {
    char **f = &r->name, *end = strchr(p, '\n');
    if (!*p)
        return NULL;
    if (end)
        *end++ = 0;
    else
        end = p + strlen(p);
    for (int i = 0; i < 6; i++) {
        f[i] = p;
        p += strcspn(p, "\t");
        if (*p)
            *p++ = 0;
    }
    return end;
}
/* "1.2-r3" as "1.2 (revision 3)", "1.2-r1" as "1.2". */
static const char *version_text(const char *v, char *out, size_t n) {
    const char *r = NULL;
    for (const char *p = v; (p = strstr(p, "-r")); p++)
        r = p;
    if (!r || !r[2] || r[2 + strspn(r + 2, "0123456789")])
        snprintf(out, n, "%s", v);
    else if (!strcmp(r + 2, "1") || !strcmp(r + 2, "0"))
        snprintf(out, n, "%.*s", (int)(r - v), v);
    else
        snprintf(out, n, "%.*s (revision %s)", (int)(r - v), v, r + 2);
    return out;
}
typedef struct {
    char name[256], version[128];
} installed;
static int by_name(const void *a, const void *b) {
    return strcmp(((const installed *)a)->name, ((const installed *)b)->name);
}
static apkg_status read_installed(const char *root, installed **out, size_t *count, apkg_error **e) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_status code;
    *out = NULL;
    *count = 0;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.root = (apkg_text){root, strlen(root)};
    code = apkg_open(&o, &c, e);
    if (!code)
        code = apkg_snapshot_read(c, &s, e);
    if (!code) {
        size_t n = (size_t)apkg_snapshot_installed_count(s);
        if (!(*out = calloc(n ? n : 1, sizeof **out)))
            code = APKG_NOMEM;
        for (size_t i = 0; !code && i < n; i++) {
            const apkg_installed_view *v = NULL;
            code = apkg_snapshot_installed_at(s, i, &v, e);
            if (code)
                break;
            snprintf((*out)[i].name, sizeof (*out)[i].name, "%.*s", (int)v->name.value.size, v->name.value.data);
            snprintf((*out)[i].version, sizeof (*out)[i].version, "%.*s-r%llu", (int)v->version.value.size,
                     v->version.value.data ? v->version.value.data : "", (unsigned long long)v->revision.value);
            ++*count;
        }
        if (*count > 1)
            qsort(*out, *count, sizeof **out, by_name);
    }
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
static const installed *find(const installed *v, size_t n, const char *name) {
    for (size_t i = 0; i < n; i++)
        if (!strcmp(v[i].name, name))
            return v + i;
    return NULL;
}

static int list(const line *l) {
    installed *v;
    size_t n;
    char a[128];
    apkg_error *e = NULL;
    apkg_status code = read_installed(l->root, &v, &n, &e);
    if (code) {
        free(v);
        return fail(l, code, e);
    }
    for (size_t i = 0; i < n; i++)
        printf("%-20s %s\n", v[i].name, version_text(v[i].version, a, sizeof a));
    if (!n)
        puts("nothing installed");
    free(v);
    return 0;
}
/* What the window's Refresh does. */
static int update(const line *l) {
    char *report = NULL;
    apkg_error *e = NULL;
    apkg_status code = apkg_client_source_refresh(l->root, NULL, l->json, NULL, &report, &e);
    if (l->json && report)
        puts(report);
    else
        for (char *p = report; p && *p;) {
            row r;
            char *next = next_row(p, &r);
            printf("%s: %s%s%s\n", r.name,
                   !strcmp(r.version, "updated")     ? "updated"
                   : !strcmp(r.version, "unchanged") ? "nothing new"
                   : !strcmp(r.version, "offline")   ? "could not be reached; the last list is still used"
                                                     : r.version,
                   code && *r.summary ? ": " : "", code ? r.summary : "");
            p = next;
        }
    apkg_client_text_free(report);
    if (code)
        return fail(l, code, e);
    apkg_error_free(e);
    return 0;
}
static int offers(const line *l, const char *text, char **out, apkg_error **e) {
    apkg_status code = apkg_client_source_search(l->root, text, 0, out, e);
    return (int)code;
}
static int search(const line *l) {
    char *text = NULL, a[128];
    int n = 0;
    apkg_error *e = NULL;
    apkg_status code = apkg_client_source_search(l->root, l->nnames ? l->names[0] : "", l->json, &text, &e);
    if (code)
        return fail(l, code, e);
    if (l->json)
        puts(text);
    else {
        for (char *p = text; *p; n++) {
            row r;
            p = next_row(p, &r);
            printf("%-20s %-18s %s%s\n", r.name, version_text(r.version, a, sizeof a), r.summary,
                   !strcmp(r.state, "current") ? " [installed]" : !strcmp(r.state, "upgrade") ? " [newer version]" : "");
        }
        if (!n)
            puts("Nothing found. apkg update fetches the list of available software.");
    }
    apkg_client_text_free(text);
    return 0;
}
static int show(const line *l) {
    char *text = NULL, a[128];
    installed *v;
    size_t n;
    int found = 0;
    apkg_error *e = NULL;
    apkg_status code = read_installed(l->root, &v, &n, &e);
    if (!code)
        code = offers(l, l->names[0], &text, &e);
    if (code) {
        free(v);
        return fail(l, code, e);
    }
    const installed *have = find(v, n, l->names[0]);
    for (char *p = text; *p;) {
        row r;
        p = next_row(p, &r);
        if (strcmp(r.name, l->names[0]))
            continue;
        found = 1;
        printf("%s %s\n%s\nFrom: %s\n", r.name, version_text(r.version, a, sizeof a), r.summary, r.source);
    }
    if (!found && have)
        printf("%s\n", have->name);
    if (have)
        printf("Installed: %s\n", version_text(have->version, a, sizeof a));
    else if (found)
        puts("Not installed");
    apkg_client_text_free(text);
    free(v);
    return found || have ? 0 : fail(l, APKG_NOT_FOUND, NULL);
}
/* Names with a newer version, for outdated and upgrade --all. */
static int outdated(const line *l, char names[][256], int max, int *count) {
    char *text = NULL, a[128], b[128];
    installed *v;
    size_t n;
    int newer = 0, printed = 0;
    apkg_error *e = NULL;
    apkg_status code = read_installed(l->root, &v, &n, &e);
    if (!code)
        code = offers(l, "", &text, &e);
    if (code) {
        free(v);
        return fail(l, code, e);
    }
    if (l->json && !names)
        printf("{\"rows\":[");
    for (char *p = text; *p;) {
        row r;
        p = next_row(p, &r);
        const installed *have = find(v, n, r.name);
        int up = !strcmp(r.state, "upgrade");
        if (!have || (!up && !l->all))
            continue;
        if (names) {
            if (up && newer < max)
                snprintf(names[newer++], 256, "%s", r.name);
            continue;
        }
        newer += up;
        if (l->json)
            printf("%s{\"id\":\"%s\",\"installed\":\"%s\",\"available\":\"%s\",\"state\":\"%s\"}",
                   printed ? "," : "", r.name, have->version, r.version, r.state);
        else
            printf("%-20s %-18s %-18s %s\n", r.name, version_text(have->version, a, sizeof a),
                   version_text(r.version, b, sizeof b), up ? "newer version" : r.state);
        printed++;
    }
    if (l->json && !names)
        puts("]}");
    else if (!names)
        puts(newer ? "Install them with: apkg upgrade --all" : "Installed applications are up to date.");
    if (count)
        *count = newer;
    apkg_client_text_free(text);
    free(v);
    return 0;
}
static int recent(const line *l) {
    apkg_open_options o = {0};
    apkg_recent_options q = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    ak_source *rows = NULL;
    size_t count = 0;
    ak_sources_local local = {0};
    apkg_error *e = NULL;
    int printed = 0;
    apkg_status code;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.root = (apkg_text){l->root, strlen(l->root)};
    q.builds = l->builds;
    q.limit = (uint64_t)l->limit;
    if (l->since)
        q.since = (apkg_text){l->since, strlen(l->since)};
    code = apkg_open(&o, &c, &e);
    if (!code)
        code = apkg_snapshot_read(c, &s, &e);
    if (!code)
        code = ak_sources_rows(s->raw, &rows, &count, 0);
    if (!code)
        code = ak_sources_local_read(c->root, &local);
    for (size_t k = 0; !code && k < count; k++) {
        ak_source_kept_info info;
        apkg_channel *channel = NULL;
        apkg_recent *r = NULL;
        if (ak_source_disabled(&local, rows[k].name) || ak_source_kept(c, &rows[k], &channel, &info) || !channel)
            continue;
        code = apkg_channel_recent(channel, &q, &r, &e);
        if (!code) {
            const apkg_recent_view *v = apkg_recent_get(r);
            for (uint64_t i = 0; i < v->count; i++, printed++) {
                const apkg_recent_entry *t = v->entries + i;
                printf("%.*s  %-20.*s %.*s\n", (int)t->date.size, t->date.data ? t->date.data : "",
                       (int)t->package->name.size, t->package->name.data, (int)t->package->version.size,
                       t->package->version.data);
            }
        }
        apkg_recent_free(r);
        apkg_channel_free(channel);
    }
    ak_sources_local_free(&local);
    free(rows);
    apkg_snapshot_free(s);
    apkg_close(c);
    if (code)
        return fail(l, code, e);
    apkg_error_free(e);
    if (!printed)
        puts("Nothing to list. apkg update fetches the list of available software.");
    return 0;
}

/* install, upgrade, remove and rollback of one name. */
static int change(const line *l, const char *name) {
    choice c = {l, name, 0, 0};
    shown_progress shown = {-1, 0, ""};
    apkg_observer observer = {progress, &shown, NULL};
    apkg_error *e = NULL;
    apkg_result *r = NULL;
    apkg_status code;
    installed *before = NULL, *after = NULL;
    size_t nb = 0, na = 0;
    char a[128];
    const char *cmd = l->command;
    int remove = !strcmp(cmd, "remove"), back = !strcmp(cmd, "rollback"), rc = 0;
    code = read_installed(l->root, &before, &nb, &e);
    if (!code && !find(before, nb, name) && own_program(l, name)) {
        free(before);
        return 10;
    }
    if (!code && (remove || !strcmp(cmd, "upgrade")) && !find(before, nb, name)) {
        fprintf(stderr, "%s is not installed.\n", name);
        free(before);
        return 10;
    }
    if (!code) {
        printf("%s %s\n", remove ? "Removing" : back ? "Rolling back" : !strcmp(cmd, "upgrade") ? "Updating" : "Installing",
               name);
        fflush(stdout);
        if (remove || back)
            code = apkg_client_apply(remove ? APKG_CLIENT_REMOVE : APKG_CLIENT_ROLLBACK_LAST, l->root, name, NULL,
                                     agree, &c, &observer, &r, &e);
        else {
            apkg_client_request q = {0};
            q.contract_version = APKG_CONTRACT_VERSION;
            q.struct_size = sizeof q;
            q.action = APKG_CLIENT_SOURCE_INSTALL;
            q.root = l->root;
            q.argument = name;
            q.confirm = agree;
            q.user = &c;
            q.observer = &observer;
            code = apkg_client_request_apply(&q, &r, &e);
        }
    }
    if (code == APKG_CANCELLED && c.asked && l->dry) {
        apkg_error_free(e);
    } else if (code == APKG_CANCELLED && c.unanswered) {
        apkg_error_free(e);
        rc = 5;
    } else if (code)
        rc = fail(l, code, e);
    else {
        apkg_error_free(e);
        e = NULL;
        const installed *old = find(before, nb, name), *now = NULL;
        if (!read_installed(l->root, &after, &na, &e))
            now = find(after, na, name);
        apkg_error_free(e);
        if (r && apkg_result_get(r)->outcome == APKG_UNCHANGED)
            printf("%s %s is already the newest version.\n", name, now ? version_text(now->version, a, sizeof a) : "");
        else if (!now)
            printf("Removed %s. Files you added or changed were kept.\n", name);
        else
            printf("%s %s %s\n", back ? "Rolled back" : old ? "Updated" : "Installed", name,
                   version_text(now->version, a, sizeof a));
    }
    apkg_result_free(r);
    free(before);
    free(after);
    return rc;
}
static int changes(const line *l) {
    int rc = 0;
    if (l->all) {
        static char names[256][256];
        int n = 0;
        rc = outdated(l, names, 256, &n);
        if (!rc && !n)
            puts("Installed applications are up to date.");
        for (int i = 0; !rc && i < n; i++) {
            int one = change(l, names[i]);
            if (one)
                rc = one;
        }
        return rc;
    }
    /* One that fails does not keep the others from being done. */
    for (int i = 0; i < l->nnames; i++) {
        int one = change(l, l->names[i]);
        if (one)
            rc = one;
    }
    return rc;
}
static int start(const line *l) {
    const char *what = l->names[0];
    apkg_error *e = NULL;
    apkg_status code;
    if (strpbrk(what, ":/")) {
        char *state = NULL, *target, *end;
        code = apkg_client_root_status(l->root, 0, &state, &e);
        /* STATE TARGET DIAGNOSTIC */
        target = state ? strchr(state, '\t') : NULL;
        if (!code && target) {
            target++;
            end = target + strcspn(target, "\t\n");
            *end = 0;
            code = apkg_bundle_run(what, target, &e);
        }
        apkg_client_text_free(state);
    } else
        code = apkg_client_run(l->root, what, &e);
    if (code)
        return fail(l, code, e);
    printf("Started %s\n", what);
    return 0;
}
static int open_drawer(const line *l) {
    char *folder = NULL;
    apkg_error *e = NULL;
    int opened = 0;
    apkg_status code = apkg_client_folder(l->root, l->names[0], &folder, &e);
    if (code)
        return fail(l, code, e);
#ifdef __AROS__
    struct Library *WorkbenchBase = OpenLibrary((CONST_STRPTR) "workbench.library", 0);
    if (WorkbenchBase) {
        opened = OpenWorkbenchObjectA((STRPTR)folder, NULL);
        CloseLibrary(WorkbenchBase);
    }
#endif
    printf(opened ? "Opened %s\n" : "%s\n", folder);
    apkg_client_text_free(folder);
    return 0;
}
static int doctor(const line *l) {
    char *state = NULL;
    apkg_error *e = NULL;
    apkg_result *r = NULL;
    apkg_status code;
    if (l->retry) {
        code = apkg_client_apply(APKG_CLIENT_RECOVER, l->root, "", NULL, agree_all, NULL, NULL, &r, &e);
        apkg_result_free(r);
        if (code)
            return fail(l, code, e);
        puts("Recovery complete.");
        return 0;
    }
    code = apkg_client_root_status(l->root, 0, &state, &e);
    if (code)
        return fail(l, code, e);
    int ready = !strncmp(state, "ready", 5), absent = !strncmp(state, "absent", 6);
    if (ready || absent)
        printf("%s: %s\n", l->root, ready ? "no problems found" : "nothing is installed there yet");
    else if (!strncmp(state, "pending", 7))
        printf("%s: Recovery required. Run: apkg doctor --retry%s%s\n", l->root,
               strcmp(l->root, "SYS:Packages") ? " --root " : "", strcmp(l->root, "SYS:Packages") ? l->root : "");
    else
        printf("%s: %s\n", l->root, state);
    apkg_client_text_free(state);
    return ready || absent ? 0 : 10;
}

int apkg_classic_main(int argc, char **argv) {
    line l = {0};
    int bad = 0, rc;
    l.root = "SYS:Packages";
    l.limit = 10;
    for (int i = 1; i < argc && !bad; i++) {
        const char *w = argv[i];
        if (takes_word(w) && i + 1 >= argc)
            bad = 1;
        else if (!strcmp(w, "--root"))
            l.root = argv[++i];
        else if (!strcmp(w, "--since"))
            l.since = argv[++i];
        else if (!strcmp(w, "--limit")) {
            char *end;
            l.limit = strtol(argv[++i], &end, 10);
            bad = *end || l.limit < 0 || l.limit > 4096;
        } else if (!strcmp(w, "--yes"))
            l.yes = 1;
        else if (!strcmp(w, "--dry-run"))
            l.dry = 1;
        else if (!strcmp(w, "--fetch") || !strcmp(w, "--plain") || !strncmp(w, "--color=", 8))
            ; /* 0.8's; a plan is always complete and the output plain */
        else if (!strcmp(w, "--json"))
            l.json = 1;
        else if (!strcmp(w, "--all"))
            l.all = 1;
        else if (!strcmp(w, "--retry"))
            l.retry = 1;
        else if (!strcmp(w, "--builds"))
            l.builds = 1;
        else if (w[0] == '-') {
            fprintf(stderr, "apkg: unknown option %s; see apkg --help\n", w);
            return 5;
        } else if (!l.command)
            l.command = w;
        else if (l.nnames < 32)
            l.names[l.nnames++] = w;
        else
            bad = 1;
    }
    if (bad || !l.command) {
        fputs(apkg_classic_help, stderr);
        return 5;
    }
    const char *c = l.command;
    int change_ = !strcmp(c, "install") || !strcmp(c, "upgrade") || !strcmp(c, "remove") || !strcmp(c, "rollback");
    int one = !strcmp(c, "show") || !strcmp(c, "info") || !strcmp(c, "verify") || !strcmp(c, "run") ||
              !strcmp(c, "open") || !strcmp(c, "rollback");
    /* --all stands for every name, so it goes with no name and only where it
     * means something. Checked before anything reads or changes the drawer. */
    if (l.all && ((strcmp(c, "outdated") && strcmp(c, "upgrade")) || l.nnames)) {
        fprintf(stderr, "apkg %s: --all goes only with outdated and upgrade, and without a name. Nothing was changed.\n", c);
        return 5;
    }
    if ((one && l.nnames != 1) || (change_ && !one && !l.nnames && !(l.all && !strcmp(c, "upgrade"))) ||
        (!strcmp(c, "search") ? l.nnames > 1 : !one && !change_ && l.nnames) ||
        (l.since && !ak_day_valid((apkg_text){l.since, strlen(l.since)}))) {
        fprintf(stderr, "apkg %s: %s\n", c, (one || change_) && !l.nnames ? "which package?" : "see apkg --help");
        return 5;
    }
    if ((rc = own_rollback(&l)) >= 0)
        return rc;
    if ((rc = prepare(&l)))
        return rc;
    if (!strcmp(c, "list") && !l.json)
        return list(&l);
    if (!strcmp(c, "update"))
        return update(&l);
    if (!strcmp(c, "search"))
        return search(&l);
    if (!strcmp(c, "show"))
        return show(&l);
    if (!strcmp(c, "outdated"))
        return outdated(&l, NULL, 0, NULL);
    if (!strcmp(c, "recent"))
        return recent(&l);
    if (change_)
        return changes(&l);
    if (!strcmp(c, "run"))
        return start(&l);
    if (!strcmp(c, "open"))
        return open_drawer(&l);
    if (!strcmp(c, "doctor"))
        return doctor(&l);
    /* list --json, info and verify: the records 0.8's scripts read. */
    char *args[] = {argv[0], "--root", (char *)l.root, (char *)c, l.nnames ? (char *)l.names[0] : "--json",
                    l.nnames && l.json && !strcmp(c, "info") ? "--json" : NULL, NULL};
    return ak_legacy_main(args[5] ? 6 : 5, args);
}
