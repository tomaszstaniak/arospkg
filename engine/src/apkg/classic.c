/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The everyday commands (classic.h): the front end of arospkg 0.8.8 over
 * view.h. Presentation only. What it prints, its options and its exit codes
 * are 0.8.8's, because people and scripts know them; what 0.8 could not do
 * (several names, sources, the import) is added beside them. */
#include "classic.h"
#include "view.h"
#include "apkg_release.h"
#ifdef APKG_RELEASE_UPDATE
#include "selfupdate.h"
#include "../../components/arospkg/src/libpkg/selfup.h"
#include "../../components/arospkg/src/libpkg/tls.h"
#endif
#include "internal.h"
#include "../../components/arospkg/src/about.h"
#include "../../components/arospkg/src/libpkg/app.h"
#include "../../components/arospkg/src/libpkg/entries.h"
#include "../../components/arospkg/src/libpkg/json.h"
#include "../../components/arospkg/src/libpkg/news.h"
#include "../../components/arospkg/src/libpkg/sha256.h"
#include "../../components/arospkg/src/libpkg/verify.h"
#include "../../components/arospkg/src/pkg/hint.h"
#include "../../components/arospkg/src/pkg/present.h"
#include "../../components/arospkg/src/pkgmanager/pm_plan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __AROS__
#include <proto/dos.h>
#include <proto/exec.h>
#else
#include <unistd.h>
#endif

/* What the build says about itself, for reports (libpkg/build.c). */
#ifdef PKG_TOOLCHAIN
#define APKG_TOOLCHAIN PKG_TOOLCHAIN
#else
#define APKG_TOOLCHAIN "unknown"
#endif
#ifdef PKG_SDK
#define APKG_SDK PKG_SDK
#else
#define APKG_SDK "unknown"
#endif
#ifdef PKG_CC
#define APKG_CC PKG_CC
#else
#define APKG_CC "unknown"
#endif
static const char VERSION[] = "apkg " APKG_RELEASE;

static int interactive(void)
{
#ifdef __AROS__
    return IsInteractive(Input()) && IsInteractive(Output());
#else
    return isatty(0) && isatty(1);
#endif
}
/* Ctrl-C since the last call; asking takes it. */
static int ctrl_c(void)
{
#ifdef __AROS__
    return (SetSignal(0L, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) != 0;
#else
    return 0;
#endif
}

/* With --json an answer is JSON, also when it is an error. */
static void json_error(const pkg_err *e)
{
    char buf[1600]; js_out o;
    js_out_init(&o, buf, sizeof buf);
    js_raw(&o, "{ \"schema\": 1, \"error\": "); js_vstr(&o, e->summary);
    js_raw(&o, ", \"subject\": "); js_vstr(&o, e->subject);
    js_raw(&o, ", \"detail\": "); js_vstr(&o, e->detail); js_raw(&o, " }\n");
    fputs(o.fail ? "{ \"schema\": 1, \"error\": \"\" }\n" : buf, stdout);
}

/* `show`: the library's account of one package, laid out for a person. The
 * facts come from pkg_details_get and the probes behind the window's panel;
 * nothing is decided here. */
/* A verdict's colour; the word itself is printed in every mode. */
static void verdict(const char *w)
{
    int c = -1;
    if (!strcmp(w, "native") || !strcmp(w, "satisfied")) c = PR_GREEN;
    else if (!strcmp(w, "undetermined")) c = PR_YELLOW;
    else if (!strcmp(w, "incompatible") || !strcmp(w, "missing")) c = PR_RED;
    if (c < 0) fputs(w, stdout); else pr_word(c, w);
}

static void print_notes(const pkg_details *d, int after_install);
static void print_relations(pkg_ctx *c, const char *index, const char *id, int rich);

static const char *hint_root;
/* Names per kind in the summary after apkg update. */
#define NEWS_SUMMARY_NAMES 5

static const char *maturity_name(const char *word)
{
    return !strcmp(word, "testing") ? "Testing" : !strcmp(word, "experimental") ? "Experimental" : "Stable";
}
/* What AROS Archives has now of a program installed from it; "" for the
   others. The signed catalogue never lists such a program. */
static const char *archive_now(pkg_ctx *c, const char *id, char *out, size_t n)
{
    char name[ARCHIVES_ID + 12], day[11];
    const ak_archive *a;
    *out = 0;
    if (!view_from_archives(c, id)) return out;
    snprintf(name, sizeof name, ARCHIVES_PREFIX "%s", id);
    if ((a = view_archive(c, name)) != NULL) {
        ak_archive_date(a, day);
        snprintf(out, n, "%s: %s%s%s", APKG_ARCHIVES_NAME, *a->version ? a->version : "no version stated",
                 *day ? ", uploaded " : "", day);
    } else snprintf(out, n, "not listed: %s", view_archives_on(c) ? APKG_ARCHIVES_NAME " no longer has it"
                                                                 : APKG_ARCHIVES_NAME " is disabled");
    return out;
}
static void show_rich(pkg_ctx *c, const char *index, const char *id, const pkg_details *d)
{
    char version[80], text[1200], why[240];
    rev_label(version, sizeof version, d->e.version, d->e.revision);
    snprintf(text, sizeof text, "%s %s", d->e.id, version);
    pr_heading(text);
    if (*d->e.summary) pr_text(d->e.summary, 2);
    putchar('\n');
    if (d->e.installed) {
        rev_label(version, sizeof version, d->e.installed_version, d->e.installed_revision);
        snprintf(text, sizeof text, "installed (%s)", version);
        pr_field("State", text, PR_GREEN);
        pr_field("Location", d->installed_dir, -1);
        open_hint(text, sizeof text, hint_root, d->e.id);
        pr_field("Open folder", text, -1);
        if (*d->installed_when) pr_field("Installed on", d->installed_when, -1);
        if (*d->installed_arch) {
            snprintf(text, sizeof text, "%s / %s", d->installed_arch,
                     *d->installed_abi ? d->installed_abi : "ABI not recorded");
            pr_field("Installed target", text, -1);
        }
    } else pr_field("State", "not installed", -1);
    if (d->e.installed) {
        view_signature(c, id, text, sizeof text);
        pr_field("Installed copy's signature", text, -1);
    }
    if (*archive_now(c, id, text, sizeof text)) pr_field("Catalogue", text, -1);
    else if (d->index_missing) pr_field("Catalogue", "missing; run apkg update", PR_YELLOW);
    else if (!d->in_index) pr_field("Catalogue", "no longer lists this package", PR_YELLOW);
    if (d->ambiguous) pr_field("Selection", "multiple matching builds; installation refused", PR_RED);
    if (*d->e.category) pr_field("Category", d->e.category, -1);
    if (*d->e.maturity) pr_field("Release", maturity_name(d->e.maturity), strcmp(d->e.maturity, "stable") ? PR_YELLOW : -1);
    if (*d->e.preview) {
        snprintf(text, sizeof text, "%s, %s; %s --%s takes it", d->e.preview, maturity_name(d->e.preview_maturity), d->e.installed ? "upgrade" : "install",
                 d->e.preview_maturity);
        pr_field("Also offered", text, -1);
    }
    if (!strcmp(view_state(c, id), "included")) {
        snprintf(text, sizeof text, "%s; the catalogue has no newer version", VERSION);
        pr_field("Running", text, -1);
    }
    /* Before the technical sections: "needs the original game data" is
       what decides whether to install at all. */
    print_notes(d, 0);

    putchar('\n'); pr_heading("Compatibility and requirements");
    if (d->in_index) {
        snprintf(text, sizeof text, "%s / %s", d->e.arch, d->e.abi);
        pr_field("Target", text, -1);
        if (d->nvariants > 1) pr_field("Other builds", d->variants, -1);
    }
    snprintf(text, sizeof text, "%s -- %s", pkg_compat_word(d->compat), d->compat_why);
    pr_field("Compatibility", text, d->compat == PKG_COMPAT_NATIVE ? PR_GREEN :
             d->compat == PKG_COMPAT_INCOMPATIBLE ? PR_RED : PR_YELLOW);
    if (d->in_index) {
        if (d->compat != PKG_COMPAT_NATIVE)
            pr_field("Requirements", "not checked for this target", PR_YELLOW);
        else if (!*d->e.requires) pr_field("Requirements", "none stated", -1);
        else {
            pkg_err err; memset(&err, 0, sizeof err);
            pr_field("Requirements", d->requirements, !strcmp(d->requirements, "satisfied") ? PR_GREEN :
                     !strcmp(d->requirements, "missing") ? PR_RED : PR_YELLOW);
            if (pkg_requirements(c, index, id, text, sizeof text, &err) == PKG_OK)
                pr_text(text, 4);
            else { pr_text(d->e.requires, 4); pr_text(err.summary, 4); }
        }
    }
    if (d->e.installed) {
        putchar('\n'); pr_heading("Installed package actions");
        if (d->in_index) {
            int yes = pkg_can_upgrade(&d->e, why, sizeof why);
            pr_field("Upgrade", yes ? "available" : why, yes ? PR_GREEN : -1);
        }
        {
            int yes = pkg_can_rollback(c, id, why, sizeof why);
            pr_field("Roll back", yes ? "available" : why, yes ? PR_GREEN : -1);
        }
    }
    putchar('\n'); pr_heading("Download and provenance");
    if (d->in_index) {
        if (d->e.size >= 0) {
            snprintf(text, sizeof text, "%ld KiB (%ld bytes)", d->e.size / 1024, d->e.size);
            pr_field(index || view_legacy(c) ? "Download" : "Size unpacked", text, -1);
        }
        if (*view_source(c, id)) pr_field("Offered by", view_source(c, id), -1);
        if (index || view_legacy(c)) pr_field("URL", d->url, -1);
        if (*d->sha256) pr_field("SHA-256", d->sha256, -1);
    }
    if (*d->source) pr_field("Source", d->source, -1);
    if (*d->license) pr_field("License", d->license, -1);
    if (d->in_index) {
        int i;
        putchar('\n'); pr_heading("Review and tests");
        pkg_review_text(d, text, sizeof text);
        pr_field("Status", text, !strcmp(d->review, "reviewed") ? PR_GREEN : -1);
        if (!d->ntests) pr_field("Runtime tests", "none recorded for this archive", -1);
        for (i = 0; i < d->ntests && i < PKG_TESTS_MAX; i++)
            pr_field(i ? "" : "Runtime tests", d->tests[i], -1);
        if (d->ntests > PKG_TESTS_MAX) {
            snprintf(text, sizeof text, "and %d more", d->ntests - PKG_TESTS_MAX);
            pr_field("", text, -1);
        }
        pkg_added_text(d, text, sizeof text);
        pr_field("Added", text, -1);
        pr_field("Catalogue", d->catalogue[0] ? d->catalogue : "the catalogue file on this machine", -1);
    }
    print_relations(c, index, id, 1);
}

static pkg_status show_package(pkg_ctx *c, const char *index, const char *id, pkg_err *e)
{
    pkg_details d; pkg_status st; char a[80], b[80], why[240], now[200];
    st = pkg_details_get(c, index, id, &d, e);
    if (st != PKG_OK) return st;
    if (pr_rich()) { show_rich(c, index, id, &d); return PKG_OK; }
    rev_label(a, sizeof a, d.e.version, d.e.revision);
    printf("%s%s %s%s\n", pr_bold(), d.e.id, a, pr_off());
    if (d.e.summary[0]) printf("  %s\n", d.e.summary);
    if (*archive_now(c, id, now, sizeof now)) printf("  catalogue:    %s\n", now);
    else if (d.index_missing) printf("  catalogue:    not downloaded yet; run apkg update\n");
    else if (!d.in_index) printf("  catalogue:    no longer lists it\n");
    if (d.ambiguous) printf("  ambiguous:    %d builds match this system, so it cannot be installed\n", d.ambiguous);
    if (d.e.category[0]) printf("  category:     %s\n", d.e.category);
    if (d.e.maturity[0]) printf("  release:      %s\n", maturity_name(d.e.maturity));
    if (d.e.preview[0]) {
        char cmd[PKG_MAXPATH + 80], words[PKG_MAXID + 24];
        snprintf(words, sizeof words, "%s --%s %s", d.e.installed ? "upgrade" : "install", d.e.preview_maturity, id);
        cmd_hint(cmd, sizeof cmd, hint_root, words);
        printf("  also offered: %s, %s: %s\n", d.e.preview, maturity_name(d.e.preview_maturity), cmd);
    }
    if (d.in_index) {
        printf("  target:       %s, ABI %s", d.e.arch[0] ? d.e.arch : "?", d.e.abi[0] ? d.e.abi : "?");
        if (d.nvariants > 1) printf(" (the catalogue lists: %s)", d.variants);
        printf("\n");
    }
    printf("  compatibility: "); verdict(pkg_compat_word(d.compat)); printf(" -- %s\n", d.compat_why);
    if (d.in_index) {
        /* A signed source has the size of the package written from the author's
           archive, and its own address, where that archive need not be. */
        if (!index && !view_legacy(c)) printf("  size:         %ld KB unpacked\n", (d.e.size + 1023) / 1024);
        else if (d.e.size >= 0) printf("  download:     %ld KB from %s\n", (d.e.size + 1023) / 1024, d.url);
        else printf("  download:     %s\n", d.url);
        if (*view_source(c, id)) printf("  offered by:   %s\n", view_source(c, id));
        if (!strcmp(view_state(c, id), "included")) printf("  running:      %s; the catalogue has no newer version\n", VERSION);
        if (d.sha256[0]) printf("  sha256:       %s\n", d.sha256);
    }
    if (d.source[0])  printf("  source:       %s\n", d.source);
    if (d.license[0]) printf("  license:      %s\n", d.license);
    if (d.in_index) {
        char text[600]; int i;
        pkg_review_text(&d, text, sizeof text);
        printf("  status:       %s\n", text);
        if (!d.ntests) printf("  runtime tests: none recorded for this archive\n");
        for (i = 0; i < d.ntests && i < PKG_TESTS_MAX; i++)
            printf("  %s %s\n", i ? "              " : "runtime tests:", d.tests[i]);
        if (d.ntests > PKG_TESTS_MAX) printf("                and %d more\n", d.ntests - PKG_TESTS_MAX);
        pkg_added_text(&d, text, sizeof text);
        printf("  added:        %s\n", text);
        printf("  catalogue:    %s\n", d.catalogue[0] ? d.catalogue : "the catalogue file on this machine");
    }
    print_relations(c, index, id, 0);
    if (d.in_index) {
        if (d.compat != PKG_COMPAT_NATIVE)
            printf("  requirements: not checked (incompatible with this system)\n");
        else if (!d.e.requires[0])
            printf("  requirements: none stated\n");
        else {
            char reqs[1024]; pkg_err e2; memset(&e2, 0, sizeof e2);
            if (pkg_requirements(c, index, id, reqs, sizeof reqs, &e2) == PKG_OK) {
                char *line = reqs, *nl;
                printf("  requirements: "); verdict(d.requirements); printf(", probed now:\n");
                while (line && *line) {
                    char *colon, *sp;
                    nl = strchr(line, '\n'); if (nl) *nl = 0;
                    /* "crt.library: satisfied (...)": the verdict in colour */
                    colon = strstr(line, ": ");
                    sp = colon ? strchr(colon + 2, ' ') : NULL;
                    if (colon && sp) {
                        *sp = 0;
                        printf("    %.*s: ", (int)(colon - line), line); verdict(colon + 2); printf(" %s\n", sp + 1);
                    } else if (colon) {
                        printf("    %.*s: ", (int)(colon - line), line); verdict(colon + 2); printf("\n");
                    } else printf("    %s\n", line);
                    line = nl ? nl + 1 : NULL;
                }
            } else printf("  requirements: %s (%s)\n", d.e.requires, e2.summary);
        }
    }
    if (!d.e.installed) printf("  installed:    no\n");
    else {
        rev_label(b, sizeof b, d.e.installed_version, d.e.installed_revision);
        printf("  installed:    %s%s%s%s%s%s, in %s%s%s\n", pr_color(PR_GREEN), b, pr_off(),
               d.installed_arch[0] ? " (" : "", d.installed_arch, d.installed_arch[0] ? ")" : "",
               d.installed_dir, d.installed_when[0] ? ", since " : "", d.installed_when);
        view_signature(c, id, why, sizeof why);
        printf("  signature:    %s\n", why);
        if (d.in_index) {
            if (pkg_can_upgrade(&d.e, why, sizeof why)) printf("  upgrade:      available, %s -> %s\n", b, a);
            else printf("  upgrade:      no: %s\n", why);
        }
        if (pkg_can_rollback(c, id, why, sizeof why)) printf("  roll back:    possible\n");
        else printf("  roll back:    no: %s\n", why);
    }
    print_notes(&d, 0);
    return PKG_OK;
}

/* An archive says less than a package: what its line in the index has. */
static void show_archive(pkg_ctx *c, const ak_archive *a)
{
    char name[ARCHIVES_ID + 12], day[11], url[AK_PATH + 160];
    view_archive_name(c, a, name, sizeof name);
    ak_archive_date(a, day);
    ak_archive_url(a, url, sizeof url);
    printf("%s%s%s\n", name, *a->version && strcmp(a->version, "0") ? " " : "", strcmp(a->version, "0") ? a->version : "");
    if (*a->summary) printf("  %s\n", a->summary);
    printf("  source:       %s\n", APKG_ARCHIVES_NAME);
    printf("  category:     %s\n", a->category);
    if (!strcmp(a->cpu, "source")) printf("  contents:     source code\n");
    else if (!strcmp(a->cpu, "host")) printf("  contents:     cross-development tools for another operating system\n");
    else if (*a->cpu) {
        printf("  built for:    %s%s%s", a->cpu, *a->abi ? "/" : "", a->abi);
        if (a->system) printf(", the system of %u-%02u", a->system / 100, a->system % 100);
        putchar('\n');
    }
    printf("  runs here:    %s\n", a->compat == AK_COMPAT_YES ? "yes, according to its file name"
                                  : a->compat == AK_COMPAT_DATA ? "no program: icons, a theme or a document for any system"
                                  : !strcmp(a->cpu, "source") ? "no (source code)"
                                  : a->compat == AK_COMPAT_NO ? "no (built for another system)"
                                  : *a->cpu ? "unknown (no ABI in its file name)"
                                            : "unknown (no platform in its file name)");
    printf("  signature:    none\n");
    printf("  release:      not stated\n");
    printf("  uploaded:     %s\n", *day ? day : "not known");
    printf("  archive:      %s, %llu bytes\n", a->file, (unsigned long long)a->size);
    printf("  address:      %s\n", url);
    if (a->compat == AK_COMPAT_YES && a->format != AK_ARCHIVE_OTHER) printf("\nInstall it:  apkg install %s", name);
    printf("\nDownload it: apkg download %s\n", name);
    if (a->format != AK_ARCHIVE_OTHER) printf("Extract it:  apkg extract %s\n", name);
}

/* Rich search consumes the same rows as JSON. The renderer wraps all fields
 * and switches to blocks when the table cannot fit; no description is lost. */
static void search_table(const pkg_entries *es, int hidden)
{
    int i;
    char text[160];
    snprintf(text, sizeof text, "%d package%s", es->n, es->n == 1 ? "" : "s");
    pr_heading(text);
    if (!es->n) pr_text("Nothing matches this search.", 0);
    else pr_search_heading();
    for (i = 0; i < es->n; i++) {
        const pkg_entry *p = &es->v[i];
        char version[80], note[100];
        int archive = !strcmp(p->kind, VIEW_ARCHIVE);
        snprintf(note, sizeof note, "%s/%s", p->arch, p->abi);
        if (archive && !*p->arch) snprintf(note, sizeof note, "%s", p->ours ? "any system" : "platform not stated");
        else if (archive && !strcmp(p->arch, "source")) snprintf(note, sizeof note, "source code");
        else if (archive && !strcmp(p->arch, "host")) snprintf(note, sizeof note, "tools for another operating system");
        else if (archive && !*p->abi) snprintf(note, sizeof note, "%s, ABI not stated", p->arch);
        else if (!p->ours) {
            const char *why = (*pkg_arch() && *p->arch && strcmp(p->arch, pkg_arch())) ? "other CPU" :
                              !pkg_abi_known(p->abi) ? "unknown ABI" : "other ABI";
            snprintf(note, sizeof note, "%s: %s/%s", why, p->arch, p->abi);
        }
        if (archive) snprintf(note + strlen(note), sizeof note - strlen(note), ", %s", APKG_ARCHIVES_NAME);
        else if (*p->maturity && strcmp(p->maturity, "stable"))
            snprintf(note + strlen(note), sizeof note - strlen(note), ", %s", maturity_name(p->maturity));
        if (*p->preview)
            snprintf(note + strlen(note), sizeof note - strlen(note), ", %s: %.40s", maturity_name(p->preview_maturity), p->preview);
        if (*p->version) rev_label(version, sizeof version, p->version, p->revision);
        else strcpy(version, "-");
        pr_search_row(p->id, version, archive && !p->installed ? "available" : p->installed ? "installed" : "not installed", p->summary, note);
    }
    if (hidden) {
        snprintf(text, sizeof text, "%d hidden: other CPU/ABI or unknown compatibility. Use --all-abi to list them.", hidden);
        pr_text(text, 0);
    }
    pr_text("Details: apkg show <id>", 0);
}

/* The progress contract, driven from the command line so a guest run can show
 * the callback fires and that cancelling does exactly what pkg.h promises. */
static const char *cancel_at = NULL;
static int show_progress = 0;
static int show_progress_lines = 0;  /* print the stages (rich or plain text) */
static int stop_requested_late;      /* Ctrl-C arrived when it could no longer stop anything */
static void cli_progress(void *u, const pkg_progress_ev *ev, int *cancel)
{
    static int looking = 0;
    int silent;
    (void)u;
    /* What an install needs is looked up in the source first. That is a
       download without a size and a check of its own; the lines are for the
       archive's. */
    if (!strcmp(ev->phase, "download")) looking = !ev->total;
    silent = looking && (!strcmp(ev->phase, "download") || !strcmp(ev->phase, "verify"));
    /* The size is known when bytes come: the source is asked for its own
       archive first, and the author's may be the one that is there. */
    if (!strcmp(ev->phase, "download") && !ev->done) silent = 1;
    /* Ctrl-C asks the library to stop. It honours that only while nothing
       has been changed (the download, and right after verification); once a
       transaction exists the request is ignored and the operation finishes,
       because a half-done one is what recovery would have to clean up. The
       signal is consumed here, so it is asked once per press. */
    if (ctrl_c()) {
        if (ev->can_cancel) *cancel = 1;
        else stop_requested_late = 1;
    }
    if (show_progress)
        printf("progress %s %s %lu/%lu cancel=%s\n", ev->id, ev->phase, ev->done, ev->total,
               ev->can_cancel ? "yes" : "no");
    else if (show_progress_lines && !silent) pr_progress(ev->id, ev->phase, ev->done, ev->total);
    /* Set regardless of can_cancel on purpose: the test is that the LIBRARY
       ignores it where it said it would, not that this caller is polite. */
    if (cancel_at && strcmp(ev->phase, cancel_at) == 0) *cancel = 1;
    /* "download-mid": only once bytes are flowing, so the cancel lands inside
       the transport rather than at the check before it. */
    if (cancel_at && strcmp(cancel_at, "download-mid") == 0 &&
        strcmp(ev->phase, "download") == 0 && ev->done > 0) *cancel = 1;
}

/* Rows as a JSON array, one object per line. The strings are the index's and
 * the registry's, so the escapes needed are the two our own writer emits. */
static void jstr(const char *v)
{
    putchar('"');
    for (; *v; v++) {
        if (*v == '"' || *v == '\\') putchar('\\');
        putchar(*v);
    }
    putchar('"');
}

static void print_rows(pkg_ctx *c, const pkg_entries *es, int hidden)
{
    int i;
    printf("{ \"rows\": [");
    for (i = 0; i < es->n; i++) {
        const pkg_entry *p = &es->v[i];
        printf("%s\n  { \"id\": ", i ? "," : "");     jstr(p->id);
        printf(", \"version\": ");                    jstr(p->version);
        printf(", \"revision\": %ld, \"summary\": ", p->revision); jstr(p->summary);
        printf(", \"category\": ");                   jstr(p->category);
        printf(", \"arch\": ");                       jstr(p->arch);
        printf(", \"abi\": ");                        jstr(p->abi);
        printf(", \"kind\": ");                       jstr(p->kind);
        printf(", \"maturity\": ");
        if (*p->maturity) jstr(p->maturity); else printf("null");
        printf(", \"source\": ");
        jstr(!strcmp(p->kind, VIEW_ARCHIVE) || (p->installed && view_from_archives(c, p->id)) ? APKG_ARCHIVES_NAME : view_source(c, p->id));
        printf(", \"size\": %ld, \"ours\": %s, \"installed\": %s }",
               p->size, p->ours ? "true" : "false", p->installed ? "true" : "false");
    }
    printf("%s], \"hidden\": %d }\n", es->n ? "\n" : "", hidden);
}

/* One place, so every exit path records the run. */
static void write_report(const char *path, const char *run_id, const char *machine,
                         const char *cmd, const char *arg, const char *root,
                         pkg_stop stop, pkg_status st, const pkg_err *e)
{
    FILE *f;
    char rid[64];
    if (!path) return;
    f = fopen(path, "wb");
    if (!f) { printf("apkg: cannot write the report to %s\n", path); return; }
    if (run_id) snprintf(rid, sizeof rid, "%s", run_id);
    else        snprintf(rid, sizeof rid, "%lx", (unsigned long)time(NULL));
    {
        char self[65];
        pkg_self_sha256(self);      /* "unknown" if it could not be read */
        fprintf(f,
            "{ \"run_id\": \"%s\", \"machine\": \"%s\",\n"
            "  \"binary_sha256\": \"%s\",\n"
            "  \"source_id\": \"%s\", \"toolchain\": \"%s\",\n"
            "  \"sdk\": \"%s\", \"cc\": \"%s\",\n"
            "  \"command\": \"%s\", \"argument\": \"%s\", \"root\": \"%s\",\n"
            "  \"interrupt_at\": %d,\n"
            "  \"status\": %d, \"status_text\": \"%s\",\n"
            "  \"summary\": \"%s\", \"subject\": \"%s\" }\n",
            rid, machine, self, APKG_COMMIT, APKG_TOOLCHAIN,
            APKG_SDK, APKG_CC, cmd, arg ? arg : "", root,
            (int)stop, (int)st, pkg_strstatus(st),
            st == PKG_OK ? "ok" : e->summary, st == PKG_OK ? "" : e->subject);
    }
    fclose(f);
    printf("report %s\n", path);
}

/* What the command was doing, for its error: "install soliton". Empty for
   commands whose errors read on their own. */
static char doing[96];
static const char *doing_id;       /* the package named in `doing` */
static const char *cancel_noun;    /* "Installation", for "Installation cancelled" */

/* The error as libpkg worded it -- the cause is never replaced by a
   generic one -- after what was being done, and the subject and detail on
   their own lines. A cancel is said as a cancel, not as a failure. */
static void show(const pkg_err *e)
{
    char head[400];
    pr_end_line();
    if (doing[0] && e->status == PKG_E_CANCELLED && !doing_id)
        snprintf(head, sizeof head, "%s cancelled", cancel_noun ? cancel_noun : "Operation");
    else if (doing[0] && e->status == PKG_E_CANCELLED)
        /* libpkg's summary ("download cancelled") only repeats the word;
           anything it says beyond that is in the detail line. */
        snprintf(head, sizeof head, "%s cancelled: %s%s%s", cancel_noun ? cancel_noun : "Operation",
                 doing_id ? doing_id : doing,
                 strstr(e->summary, "cancel") ? "" : "; ", strstr(e->summary, "cancel") ? "" : e->summary);
    else if (doing[0])
        snprintf(head, sizeof head, "Could not %s: %s", doing, e->summary);
    else
        snprintf(head, sizeof head, "apkg: %s", e->summary);
    fputs(pr_color(PR_RED), stdout);
    pr_text(head, 0);
    fputs(pr_off(), stdout);
    /* The subject is often the package itself, already in the first line. */
    if (e->subject[0] && !(doing_id && !strcmp(e->subject, doing_id))) pr_text(e->subject, 2);
    if (e->detail[0])  pr_text(e->detail, 2);
}

/* The package's notes as a section. After an install, the copy just
   recorded; in show, the catalogue's current text, or the recorded copy
   when the catalogue no longer has the package. */
static void print_notes(const pkg_details *d, int after_install)
{
    const char *n = after_install || !d->in_index ? d->notes_recorded : d->notes;
    if (!after_install && d->in_index && d->notes_bad) {
        pr_section("Notes from the package");
        pr_text("Not shown: unsupported formatting.", 2);
        return;
    }
    if (!*n) return;
    pr_section(after_install || d->in_index ? "Notes from the package" : "Notes recorded at installation");
    pr_text(n, 2);
}

/* After an install, upgrade or rollback: what is installed now, where, and
   how to get to it, from the registry entry just written. */
static void print_installed(pkg_ctx *c, const char *index, const char *id, const char *verb)
{
    pkg_details d; pkg_err e2; char v[80], line[2 * PKG_MAXPATH + PKG_MAXID + 32];
    memset(&e2, 0, sizeof e2);
    putchar('\n');
    if (pkg_details_get(c, index, id, &d, &e2) != PKG_OK || !d.e.installed) {
        pr_word(PR_GREEN, verb); printf(" %s\n", id);
        return;
    }
    rev_label(v, sizeof v, d.e.installed_version, d.e.installed_revision);
    pr_word(PR_GREEN, verb); printf(" %s %s\n", id, v);
    pr_field("Location", d.installed_dir, -1);
    open_hint(line, sizeof line, hint_root, id);
    pr_field("Open folder", line, -1);
    print_notes(&d, 1);
}

/* The version the catalogue offers, for an operation's first line. */
static void offered(pkg_ctx *c, const char *index, const char *id, char *v, size_t n, int installed)
{
    pkg_details d; pkg_err e2;
    v[0] = 0;
    memset(&e2, 0, sizeof e2);
    if (pkg_details_get(c, index, id, &d, &e2) != PKG_OK) return;
    if (installed && d.e.installed) rev_label(v, n, d.e.installed_version, d.e.installed_revision);
    else if (!installed && d.in_index) rev_label(v, n, d.e.version, d.e.revision);
}

/* ---------------------------------------------------------- relations */

static const char *op_verb(int k)
{
    return k == PKG_OP_DEPENDENCY ? "install (needed)" : k == PKG_OP_INSTALL ? "install" :
           k == PKG_OP_REMOVE_REPLACED ? "remove (replaced)" : "keep, as installed by you";
}

/* The plan of `apkg install`, step by step, before anything happens. */
static void print_plan(const pkg_install_plan *pl)
{
    int i; char line[400], v[80];
    pr_heading("Plan");
    for (i = 0; i < pl->nops; i++) {
        const pkg_plan_op *o = &pl->ops[i];
        rev_label(v, sizeof v, o->version, o->revision);
        snprintf(line, sizeof line, "%d. %s %s %s%s%s", i + 1, op_verb(o->kind), o->id, v,
                 o->note[0] ? " -- " : "", o->note);
        pr_text(line, 2);
    }
}

/* After a run that stopped: which steps ran and which did not. */
static void print_plan_result(const pkg_install_plan *pl)
{
    int i; char line[500];
    pr_heading("What was done");
    for (i = 0; i < pl->nops; i++) {
        const pkg_plan_op *o = &pl->ops[i];
        snprintf(line, sizeof line, "%d. %s %s: %s%s%s", i + 1, op_verb(o->kind), o->id,
                 !o->done ? "not done" : o->status == PKG_OK ? "done" : "failed",
                 o->done && o->status != PKG_OK ? ": " : "", o->done && o->status != PKG_OK ? o->error : "");
        pr_text(line, 2);
    }
}

static int assume_yes;   /* --yes */
static int declined;     /* a question was answered no, or by nobody */

/* A plan that changes more than the package named is confirmed first: in
   a window, by answering; in a script, by --yes. */
static int plan_confirmed(void)
{
    char ans[16];
    if (assume_yes) return 1;
    if (!interactive()) {
        declined = 1;
        pr_text("This operation also changes other packages. Use --yes to confirm, or --dry-run to preview it.", 0);
        return 0;
    }
    printf("Continue? [y/N] ");
    fflush(stdout);
    if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
        pr_text("Cancelled.", 0);
        declined = 1;
        return 0;
    }
    return 1;
}

/* An archive nobody signed is installed on the user's word only. */
static int archive_confirmed(const char *verb)
{
    char ans[16];
    if (assume_yes) return 1;
    declined = 1;
    if (!interactive()) {
        pr_text("The archive is not signed and its author cannot be verified. Use --yes to install it.", 0);
        return 0;
    }
    printf("The archive is not signed and its author cannot be verified. %s it? [y/N] ", verb);
    fflush(stdout);
    if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
        pr_text("Cancelled.", 0);
        return 0;
    }
    declined = 0;
    return 1;
}
static void archive_start_hint(pkg_ctx *c, const char *id)
{
    pkg_app_info a; pkg_err e2;
    memset(&e2, 0, sizeof e2);
    if (view_app(c, id, &a, &e2) == PKG_OK && a.state == PKG_RUN_NO_DESCRIPTION)
        pr_text("The archive does not say which program to start. Start it from its drawer.", 0);
}

/* What `show` lists under Relations. */
static void print_relations(pkg_ctx *c, const char *index, const char *id, int rich)
{
    pkg_relation *rows = (pkg_relation *)malloc(sizeof *rows * PKG_REL_ROWS);
    pkg_err e2; int n = 0, i; char line[600];
    memset(&e2, 0, sizeof e2);
    if (!rows) return;
    if (pkg_relations_get(c, index, id, rows, PKG_REL_ROWS, &n, &e2) != PKG_OK || !n) { free(rows); return; }
    if (rich) { putchar('\n'); pr_heading("Relations"); }
    for (i = 0; i < n; i++) {
        const pkg_relation *r = &rows[i];
        char what[200];
        snprintf(what, sizeof what, "%s%s%s", r->id, r->min_version[0] ? " >= " : "", r->min_version);
        if (r->kind == PKG_REL_RECOMMENDS && r->reason[0])
            snprintf(line, sizeof line, "%s -- %s. %s", what, r->reason, r->state);
        else snprintf(line, sizeof line, "%s: %s", what, r->state);
        if (r->kind == PKG_REL_NEEDED_BY)
            snprintf(line, sizeof line, "%s%s%s%s: %s", r->id, r->min_version[0] ? " (needs at least " : "",
                     r->min_version, r->min_version[0] ? ")" : "", r->state);
        if (rich) pr_field(r->kind == PKG_REL_DEPENDS ? "Needs" : r->kind == PKG_REL_RECOMMENDS ? "Recommends" :
                           r->kind == PKG_REL_CONFLICTS ? "Conflicts with" : r->kind == PKG_REL_REPLACES ? "Replaces" :
                           "Needed by", line,
                           r->kind == PKG_REL_DEPENDS ? (r->satisfied ? PR_GREEN : PR_YELLOW) : -1);
        else printf("  %-13s %s\n", r->kind == PKG_REL_DEPENDS ? "needs:" : r->kind == PKG_REL_RECOMMENDS ? "recommends:" :
                    r->kind == PKG_REL_CONFLICTS ? "conflicts:" : r->kind == PKG_REL_REPLACES ? "replaces:" : "needed by:", line);
    }
    free(rows);
}

static void heading2(const char *verb, const char *id, const char *v)
{
    char t[200];
    snprintf(t, sizeof t, "%s %s%s%s", verb, id, *v ? " " : "", v);
    pr_heading(t);
}

/* ------------------------------------------------------------- outdated */

/* "1.2-aros3", or "-" when the catalogue offers nothing to compare. */
static void ver_cell(char *out, size_t n, const char *v, long rev)
{
    if (!*v) snprintf(out, n, "-");
    else rev_label(out, n, v, rev);
}

static const char *state_text(pkg_upd_state s)
{
    switch (s) {
    case PKG_UPD_AVAILABLE:       return "update available";
    case PKG_UPD_BLOCKED:         return "update blocked";
    case PKG_UPD_CURRENT:         return "up to date";
    case PKG_UPD_NEWER_INSTALLED: return "newer than the catalogue";
    case PKG_UPD_INCOMPARABLE:    return "cannot compare versions";
    case PKG_UPD_AMBIGUOUS:       return "several catalogue entries";
    case PKG_UPD_NOT_IN_INDEX:    return "not in the catalogue";
    case PKG_UPD_OTHER_TARGET:    return "no build for this target";
    case PKG_UPD_NO_CATALOGUE:    return "no catalogue";
    case PKG_UPD_CONFIRM:         return "update available";
    }
    return "?";
}

/* What is on a volume that is not there now, for lists it cannot be in. Not
   part of the list itself. The number of such places. */
static int say_away(const pkg_ctx *c)
{
    char path[PKG_MAXPATH], names[600];
    size_t i = 0;
    fflush(stdout);
    for (; view_away(c, i, path, sizeof path, names, sizeof names); i++)
        fprintf(stderr, "Not available now: %s (in %s)\n", names, path);
    return (int)i;
}

/* The one line `apkg update` ends with, and the line under `outdated`:
   how many, and the command that shows or does more. */
static void updates_summary(const pkg_ctx *c, const pkg_updates *u, const char *root)
{
    char line[900], cmd[PKG_MAXPATH + 40];
    int gone = say_away(c);
    if (!u->installed) { if (!gone) pr_text("No packages are installed.", 0); return; }
    if (!u->newer) {
        snprintf(line, sizeof line, "No updates for the %d installed package%s.",
                 u->installed, u->installed == 1 ? "" : "s");
        pr_text(line, 0);
        return;
    }
    cmd_hint(cmd, sizeof cmd, root, "outdated");
    if (!u->ready && !u->confirm)
        snprintf(line, sizeof line, "%d update%s for installed packages, none of which can be installed now. See why: %s",
                 u->newer, u->newer == 1 ? "" : "s", cmd);
    else if (u->blocked)
        snprintf(line, sizeof line, "%d update%s available for installed packages (%d of them blocked). See them: %s",
                 u->newer, u->newer == 1 ? "" : "s", u->blocked, cmd);
    else
        snprintf(line, sizeof line, "%d update%s available for installed packages. See them: %s",
                 u->newer, u->newer == 1 ? "" : "s", cmd);
    pr_text(line, 0);
}

/* ------------------------------------------------------- what is new */

/* "a, b, c and 4 more": at most `max` rows of one kind, by name. */
static void news_names(const pkg_news *nw, pkg_news_kind k, int max, char *out, size_t n)
{
    int i, shown = 0, all = 0;
    size_t used = 0;
    out[0] = 0;
    for (i = 0; i < nw->n; i++) {
        const pkg_news_row *r = &nw->rows[i];
        char one[300], a[80], b[80];
        if (r->kind != k) continue;
        if (all++ >= max) continue;
        if (k == PKG_NEWS_UPDATED) {
            rev_label(a, sizeof a, r->old_version, r->old_revision);
            rev_label(b, sizeof b, r->version, r->revision);
            snprintf(one, sizeof one, "%s %s -> %s", r->id, a, b);
        } else if (k == PKG_NEWS_RECENT)
            snprintf(one, sizeof one, "%s (%s)", r->id, r->app_first_added);
        else snprintf(one, sizeof one, "%s%s", r->id, r->returned ? " (back)" : "");
        if (used + strlen(one) + 3 < n) used += (size_t)snprintf(out + used, n - used, "%s%s", shown++ ? ", " : "", one);
    }
    if (all > shown && used + 20 < n) snprintf(out + used, n - used, " and %d more", all - shown);
}

/* After `apkg update`: the short account; `apkg recent --since-last-update`
   has the whole of it. */
static void news_summary(pkg_ctx *c, const char *index, const char *root)
{
    pkg_news nw; pkg_err e; char line[1200], names[900], cmd[PKG_MAXPATH + 60];
    memset(&e, 0, sizeof e);
    if (pkg_news_last(c, index, &nw, &e) != PKG_OK || !nw.recorded || !nw.current) {
        pr_text("The list of changes is not available.", 0);
        pkg_news_free(&nw);
        return;
    }
    if (nw.first) {
        pr_text(nw.first_why, 0);
        if (nw.recent) {
            news_names(&nw, PKG_NEWS_RECENT, NEWS_SUMMARY_NAMES, names, sizeof names);
            snprintf(line, sizeof line, "Recently added to the catalogue: %s", names);
            pr_text(line, 0);
            cmd_hint(cmd, sizeof cmd, root, "recent");
            snprintf(line, sizeof line, "More: %s", cmd);
            pr_text(line, 0);
        } else pr_text("The catalogue does not date its applications, so recent additions cannot be listed.", 0);
        pkg_news_free(&nw);
        return;
    }
    if (!nw.n) {
        snprintf(line, sizeof line, "Nothing new for this system since the catalogue fetched %s.",
                 nw.previous[0] ? nw.previous : "the previous update");
        pr_text(line, 0);
        pkg_news_free(&nw);
        return;
    }
    if (nw.apps) {
        news_names(&nw, PKG_NEWS_APP, NEWS_SUMMARY_NAMES, names, sizeof names);
        snprintf(line, sizeof line, "New application%s (%d): %s", nw.apps == 1 ? "" : "s", nw.apps, names);
        pr_text(line, 0);
    }
    if (nw.builds) {
        news_names(&nw, PKG_NEWS_BUILD, NEWS_SUMMARY_NAMES, names, sizeof names);
        snprintf(line, sizeof line, "New build%s for this system (%d): %s", nw.builds == 1 ? "" : "s", nw.builds, names);
        pr_text(line, 0);
    }
    if (nw.updated) {
        news_names(&nw, PKG_NEWS_UPDATED, NEWS_SUMMARY_NAMES, names, sizeof names);
        snprintf(line, sizeof line, "Updated in the catalogue (%d): %s", nw.updated, names);
        pr_text(line, 0);
    }
    cmd_hint(cmd, sizeof cmd, root, "recent --since-last-update");
    snprintf(line, sizeof line, "Full list: %s", cmd);
    pr_text(line, 0);
    pkg_news_free(&nw);
}

/* recent: rows of `apkg recent` are additions and new versions by date, not
   news since an update. */
static const char *news_label(const pkg_news_row *r, int recent)
{
    switch (r->kind) {
    case PKG_NEWS_APP:     return recent ? "added" : r->returned ? "back in the catalogue" : "new application";
    case PKG_NEWS_BUILD:   return "new build for this system";
    case PKG_NEWS_UPDATED: return "updated";
    case PKG_NEWS_RECENT:  return "recently added";
    }
    return "";
}

static void news_rows(const pkg_news *nw, int limit, int recent)
{
    int i, w = 4, shown[4] = { 0, 0, 0, 0 };
    char line[600], v[200], o[80];
    for (i = 0; i < nw->n; i++)
        if ((int)strlen(nw->rows[i].id) > w) w = (int)strlen(nw->rows[i].id);
    if (w > 24) w = 24;
    for (i = 0; i < nw->n; i++) {
        const pkg_news_row *r = &nw->rows[i];
        const char *date = r->kind == PKG_NEWS_BUILD ? r->first_added :
                           r->kind == PKG_NEWS_UPDATED ? r->updated : r->app_first_added;
        if (limit > 0 && shown[r->kind]++ >= limit) continue;
        rev_label(v, sizeof v, r->version, r->revision);
        if (r->kind == PKG_NEWS_UPDATED && r->old_version[0]) {
            rev_label(o, sizeof o, r->old_version, r->old_revision);
            snprintf(v + strlen(v), sizeof v - strlen(v), " (was %s)", o);
        }
        printf("  %-10s  %-*s  %s\n", date[0] ? date : r->kind == PKG_NEWS_UPDATED ? "" : "no date", w, r->id, v);
        snprintf(line, sizeof line, "%s%s%s%s", news_label(r, recent), r->installed ? ", installed" : "",
                 r->summary[0] ? " -- " : "", r->summary);
        pr_text(line, 14);
    }
}

/* The ABI the news model judges by: --abi when testing, else this build's. */
static const char *my_abi_word(void)
{
    const char *o = pkg_abi_override();
    return o && *o ? o : pkg_abi();
}

/* apkg recent. Exit status: 0 answered (also with nothing to list); 10 no
   catalogue, or for --since-last-update no record of an update that matches
   the catalogue in use; 5 usage. Documented in docs/guide/using.md. */
static int recent(pkg_ctx *c, const char *index, const char *root, const pkg_recent_opts *o,
                  int last, int limit, int json)
{
    pkg_news nw; pkg_err e; char line[800], cmd[PKG_MAXPATH + 60];
    pkg_status st;
    memset(&e, 0, sizeof e);
    st = last ? pkg_news_last(c, index, &nw, &e) : pkg_recent(c, index, o, &nw, &e);
    if (st != PKG_OK) {
        if (json) {
            char buf[400]; js_out o;
            js_out_init(&o, buf, sizeof buf);
            js_raw(&o, "{ \"schema\": 1, \"error\": "); js_vstr(&o, e.summary); js_raw(&o, " }\n");
            fputs(o.fail ? "{ \"schema\": 1, \"error\": \"\" }\n" : buf, stdout);
        }
        else show(&e);
        return 10;
    }
    if (json) {
        char *js = pkg_news_json(&nw, last ? "last-update" : "recent", last ? limit : 0);
        int rc = (last && (!nw.recorded || !nw.current)) ? 10 : 0;
        if (js) fputs(js, stdout); else { printf("{ \"schema\": 1, \"error\": \"out of memory\" }\n"); rc = 10; }
        free(js); pkg_news_free(&nw);
        return rc;
    }
    if (last) {
        if (!nw.recorded || !nw.current) {
            cmd_hint(cmd, sizeof cmd, root, "update");
            snprintf(line, sizeof line, nw.recorded
                     ? "The catalogue was replaced after the last recorded update. Run %s to compare again."
                     : "No catalogue update has been recorded yet. Run %s.", cmd);
            pr_text(line, 0);
            pkg_news_free(&nw);
            return 10;
        }
        snprintf(line, sizeof line, "What the update of %s brought", nw.when);
        pr_heading(line);
        if (nw.first) pr_text(nw.first_why, 0);
        else if (nw.previous[0]) {
            snprintf(line, sizeof line, "Compared with the catalogue fetched %s, for %s/%s.", nw.previous, pkg_arch(), my_abi_word());
            pr_text(line, 0);
        }
        if (!nw.n) pr_text(nw.first ? "The catalogue does not date its applications." : "Nothing new for this system.", 0);
        else news_rows(&nw, limit, 0);
    } else {
        if (o->since[0]) snprintf(line, sizeof line, "%s since %s, for %s/%s", o->versions ? "Added or updated" : "Added",
                                  o->since, pkg_arch(), my_abi_word());
        else snprintf(line, sizeof line, "%s, for %s/%s", o->versions ? "Recently added or updated" : "Recently added",
                      pkg_arch(), my_abi_word());
        pr_heading(line);
        if (nw.when[0]) {
            snprintf(line, sizeof line, o->versions
                     ? "Catalogue fetched %s; dates are when the catalogue published the application or its current version."
                     : "Catalogue fetched %s; dates are when the catalogue first published them.", nw.when);
            pr_text(line, 0);
        }
        if (!nw.n) pr_text(nw.unknown_dates ? "Nothing dated in that period."
                                            : o->versions ? "No applications for this system were added or updated in that period."
                                            : "No applications for this system were added in that period.", 0);
        else news_rows(&nw, 0, 1);
        if (nw.unknown_dates) {
            snprintf(line, sizeof line, "%d application%s for this system %s no date in the catalogue and %s not listed.",
                     nw.unknown_dates, nw.unknown_dates == 1 ? "" : "s", nw.unknown_dates == 1 ? "has" : "have",
                     nw.unknown_dates == 1 ? "is" : "are");
            pr_text(line, 0);
        }
        if (!o->builds) {
            cmd_hint(cmd, sizeof cmd, root, "recent --builds");
            snprintf(line, sizeof line, "New builds of older applications too: %s", cmd);
            pr_text(line, 0);
        }
    }
    pr_text("Details: apkg show <id>", 0);
    pkg_news_free(&nw);
    return 0;
}

/* Exit status: 0 the check ran (whether or not anything is newer); 10 no
   catalogue, one that cannot be read, or the root cannot be read; 5 usage.
   Documented in docs/guide/using.md. */
static int outdated(pkg_ctx *c, const char *index, const char *root, int all, int json)
{
    pkg_updates u; pkg_err e; int i, w = 2, shown = 0, rc;
    char line[900], a[80], b[80], cmd[PKG_MAXPATH + 40];

    memset(&e, 0, sizeof e);
    if (pkg_updates_get(c, index, 1, &u, &e) != PKG_OK) { if (json) json_error(&e); else show(&e); return 10; }
    rc = u.catalogue == PKG_CAT_OK ? 0 : 10;
    if (json) {
        char *js = pkg_updates_json(&u);
        if (js) fputs(js, stdout); else { printf("{ \"error\": \"out of memory\" }\n"); rc = 10; }
        free(js);
        pkg_updates_free(&u);
        return rc;
    }
    if (u.catalogue != PKG_CAT_OK) {
        cmd_hint(cmd, sizeof cmd, root, "update");
        fputs(pr_color(PR_RED), stdout);
        snprintf(line, sizeof line, u.catalogue == PKG_CAT_MISSING
                 ? "No catalogue has been downloaded, so updates cannot be checked. Run %s"
                 : "The catalogue cannot be read, so updates cannot be checked. Run %s", cmd);
        pr_text(line, 0);
        fputs(pr_off(), stdout);
        if (u.catalogue_error[0]) pr_text(u.catalogue_error, 2);
        pkg_updates_free(&u);
        return rc;
    }
    for (i = 0; i < u.n; i++)
        if ((all || u.rows[i].newer) && (int)strlen(u.rows[i].id) > w) w = (int)strlen(u.rows[i].id);
    if (w > 24) w = 24;
    snprintf(line, sizeof line, "%s for installed packages", all ? "Status" : "Updates");
    pr_heading(line);
    if (u.catalogue_when[0]) {
        snprintf(line, sizeof line, "Catalogue updated %s%s", u.catalogue_when,
                 u.catalogue_stale ? ", more than two weeks ago. To refresh it: apkg update" : "");
        if (u.catalogue_stale) { fputs(pr_color(PR_YELLOW), stdout); pr_text(line, 0); fputs(pr_off(), stdout); }
        else pr_text(line, 0);
    }
    for (i = 0; i < u.n; i++) {
        const pkg_update_row *r = &u.rows[i];
        int col = r->state == PKG_UPD_AVAILABLE || r->state == PKG_UPD_CONFIRM ? PR_GREEN : r->state == PKG_UPD_BLOCKED ? PR_YELLOW :
                  r->state == PKG_UPD_CURRENT ? -1 : PR_YELLOW;
        if (!all && !r->newer) continue;
        if (!shown++)
            printf("%s  %-*s  %-14s %-14s %s%s\n", pr_bold(), w, "Package", "Installed", "Available", "State", pr_off());
        ver_cell(a, sizeof a, r->installed_version, r->installed_revision);
        ver_cell(b, sizeof b, r->available_version, r->available_revision);
        printf("  %-*s  %-14s %-14s ", w, r->id, a, b);
        if (col < 0) fputs(state_text(r->state), stdout); else pr_word(col, state_text(r->state));
        putchar('\n');
        /* The reason under the row: a refusal the user can act on, never a
           bare word. An available update needs none. */
        if (r->state != PKG_UPD_AVAILABLE && r->state != PKG_UPD_CURRENT) pr_text(r->why, 4);
        else if (r->state == PKG_UPD_AVAILABLE && !strcmp(r->requirements, "undetermined"))
            pr_text("some of its system requirements could not be checked", 4);
    }
    if (shown) putchar('\n');
    updates_summary(c, &u, root);
    if (u.ready || u.confirm) {
        cmd_hint(cmd, sizeof cmd, root, "upgrade <id>");
        snprintf(line, sizeof line, "Upgrade one: %s", cmd);
        pr_text(line, 0);
        cmd_hint(cmd, sizeof cmd, root, "upgrade --all");
        snprintf(line, sizeof line, "Upgrade all%s: %s", u.confirm ? " (unsigned ones are confirmed separately)" : "", cmd);
        pr_text(line, 0);
    }
    if (!all) {
        int other = 0;
        for (i = 0; i < u.n; i++)
            if (u.rows[i].state != PKG_UPD_CURRENT && !u.rows[i].newer) other++;
        if (other) {
            cmd_hint(cmd, sizeof cmd, root, "outdated --all");
            snprintf(line, sizeof line, "%d more installed package%s no update to offer (newer than the "
                     "catalogue, not in it, or not comparable): %s", other, other == 1 ? " has" : "s have", cmd);
            pr_text(line, 0);
        }
    }
    if (u.pending) pr_text("An interrupted operation will be recovered before the next change.", 0);
    pkg_updates_free(&u);
    return rc;
}

/* `upgrade --all`: every package that can be upgraded now, one after the
 * other. Each is its own transaction with its own preview, protection of
 * changed files, rollback record and recovery, exactly as `apkg upgrade <id>`;
 * the group is not atomic, and the report says what happened to each. An
 * unsigned one is asked about by itself, after the signed ones; --yes is no
 * answer for it, so a script leaves it and is told its name. A
 * Ctrl-C stops before the next package, never inside a transaction. */
static volatile int stop_group;

static int upgrade_all(pkg_ctx *c, const char *index, const char *root, pkg_stop stop, int *failed,
                       int *stopped, pkg_status *last)
{
    pkg_updates u; pkg_err e; int i, k, done = 0, n = 0, left = 0, ask = interactive() && !assume_yes;
    char a[80], b[80], line[900], names[400] = "";
    memset(&e, 0, sizeof e);
    *failed = 0; *stopped = 0; *last = PKG_OK;
    if ((*last = pkg_updates_get(c, index, 1, &u, &e)) != PKG_OK) { show(&e); return -1; }
    if (u.catalogue != PKG_CAT_OK) {
        pkg_updates_free(&u);
        pr_text("No readable catalogue. Run apkg update first.", 0);
        return -1;
    }
    pr_heading("Upgrade plan");
    for (i = 0; i < u.n; i++) {
        const pkg_update_row *r = &u.rows[i];
        if (!r->newer) continue;
        ver_cell(a, sizeof a, r->installed_version, r->installed_revision);
        ver_cell(b, sizeof b, r->available_version, r->available_revision);
        if (r->state == PKG_UPD_AVAILABLE) { n++; snprintf(line, sizeof line, "%s %s -> %s", r->id, a, b); }
        else if (r->state == PKG_UPD_CONFIRM) {
            size_t used = strlen(names);
            if (ask) n++; else left++;
            if (used + strlen(r->id) + 2 < sizeof names) snprintf(names + used, sizeof names - used, " %s", r->id);
            snprintf(line, sizeof line, "%s %s -> %s: %s%s", r->id, a, b, r->why, ask ? "" : "; not included");
        }
        else snprintf(line, sizeof line, "%s %s -> %s: skipped, %s", r->id, a, b, r->why);
        pr_text(line, 2);
    }
    if (!n) {
        int gone = say_away(c);
        if (left) {
            snprintf(line, sizeof line, "Unsigned packages must be upgraded by name: apkg upgrade%s", names);
            pr_text(line, 0);
        } else pr_text(u.newer ? "Nothing can be upgraded now." :
                gone ? "No updates for the other packages." : "No updates: everything installed is current.", 0);
        pkg_updates_free(&u);
        return 0;
    }
    snprintf(line, sizeof line, "%d package%s to upgrade.", n, n == 1 ? "" : "s");
    pr_text(line, 0);
    for (k = 0; k < 2 * u.n; k++) {
        const pkg_update_row *r = &u.rows[i = k % u.n];
        pkg_status st;
        if (r->state != (k < u.n ? PKG_UPD_AVAILABLE : PKG_UPD_CONFIRM) || (k >= u.n && !ask)) continue;
        /* A Ctrl-C that came while the previous package was changing files
           was consumed there and could not stop it; it still ends the group. */
        if (stop_group || stop_requested_late || ctrl_c()) {
            stop_group = 1; *stopped = 1;
            snprintf(line, sizeof line, "Stopped before %s (Ctrl-C); %d of %d done.", r->id, done, n);
            pr_text(line, 0);
            break;
        }
        /* An earlier one may have brought this one along. */
        if (r->state == PKG_UPD_AVAILABLE && !strcmp(view_state(c, r->id), "current")) { done++; continue; }
        putchar('\n');
        snprintf(doing, sizeof doing, "upgrade %s", r->id);
        doing_id = r->id; cancel_noun = "Upgrade";
        memset(&e, 0, sizeof e);
        declined = 0;
        if (r->state == PKG_UPD_CONFIRM) {
            ver_cell(a, sizeof a, r->installed_version, r->installed_revision);
            ver_cell(b, sizeof b, r->available_version, r->available_revision);
            snprintf(line, sizeof line, "%s %s -> %s, from %s.", r->id, a, b, APKG_ARCHIVES_NAME);
            pr_text(line, 0);
            if (!archive_confirmed("Upgrade")) { declined = 0; left++; n--; continue; }
        }
        st = pkg_upgrade(c, index, r->id, stop, &e);
        pr_end_line();
        if (st == PKG_OK) { done++; print_installed(c, index, r->id, "Upgraded"); }
        else {
            (*failed)++; *last = st; show(&e);
            if (st == PKG_E_CANCELLED && !declined) stop_group = 1;
            /* One package's fault is its own; these say that the drawer, the
               download or this machine cannot be relied on. */
            if (st == PKG_E_VERIFY || st == PKG_E_UNRESOLVED_TXN || st == PKG_E_LOCKED || st == PKG_E_NOMEM) {
                if (done + *failed < n) pr_text("The remaining packages were not attempted.", 0);
                *stopped = 1;
                break;
            }
        }
    }
    putchar('\n');
    snprintf(line, sizeof line, "Upgraded %d of %d%s%d failed or stopped.", done, n,
             *failed ? "; " : "", *failed);
    if (!*failed && *stopped) snprintf(line, sizeof line, "Upgraded %d of %d; stopped.", done, n);
    else if (!*failed) snprintf(line, sizeof line, "Upgraded %d of %d.", done, n);
    pr_text(line, 0);
    if (!ask && left) {
        snprintf(line, sizeof line, "Unsigned packages must be upgraded by name: apkg upgrade%s", names);
        pr_text(line, 0);
    }
    {
        char cmd[PKG_MAXPATH + 40];
        cmd_hint(cmd, sizeof cmd, root, "outdated");
        snprintf(line, sizeof line, "What is left: %s", cmd);
        if (done < n || (ask && left)) pr_text(line, 0);
    }
    pkg_updates_free(&u);
    return done;
}

static const char *launch_mode_text(pkg_launch_mode m)
{
    return m == PKG_LAUNCH_WORKBENCH ? "Workbench, from its icon"
         : m == PKG_LAUNCH_SHELL ? "Shell command" : "not described";
}

/* apkg run: start it, or with --check (or --json) say whether and how it
   would start. The same pkg_app_info the window's Run button reads, so the
   command and the button cannot disagree. A Shell program run here uses
   this console and its return code becomes apkg's (*rc). */
static pkg_status run_app(pkg_ctx *c, const char *what, const char *const *args, int nargs,
                          int check, int json, pkg_err *e, int *rc)
{
    pkg_app_info a;
    pkg_run_result r;
    pkg_status st;
    char line[400];

    *rc = 0;
    if (check || json) {
        st = view_app(c, what, &a, e);
        if (st != PKG_OK) return st;
        if (json) {
            printf("{\"id\": "); jstr(a.id);
            printf(", \"state\": "); jstr(pkg_run_word(a.state));
            printf(", \"mode\": ");
            jstr(a.launch.mode == PKG_LAUNCH_WORKBENCH ? "workbench" : a.launch.mode == PKG_LAUNCH_SHELL ? "shell" : "");
            printf(", \"drawer\": "); jstr(a.drawer);
            printf(", \"program\": "); jstr(a.program);
            printf(", \"stack\": %ld, \"requirements\": ", a.stack); jstr(a.requirements);
            printf(", \"why\": "); jstr(a.why);
            printf("}\n");
        } else {
            pr_heading(a.name);
            pr_field("State", a.state == PKG_RUN_READY ? "can be started" : pkg_run_word(a.state),
                     a.state == PKG_RUN_READY ? PR_GREEN : PR_YELLOW);
            pr_field("Start", launch_mode_text(a.launch.mode), -1);
            if (a.program[0]) pr_field("Program", a.program, -1);
            if (a.launch.mode == PKG_LAUNCH_SHELL) pr_field("Directory", a.workdir, -1);
            if (a.stack > 0) {
                snprintf(line, sizeof line, "%ld bytes, from the program's icon", a.stack);
                pr_field("Stack", line, -1);
            }
            if (strcmp(a.requirements, "none")) pr_field("Requirements", a.requirements, -1);
            pr_text(a.why, 2);
        }
        /* The answer is the output; "cannot be started" is not an error of
           the question. A script reads the return code: 0 ready, 5 not. */
        if (a.state != PKG_RUN_READY) *rc = 5;
        return PKG_OK;
    }
    st = view_run(c, what, args, nargs, PKG_RUN_WAIT, &r, e);
    if (st != PKG_OK) return st;
    pr_text(r.how, 0);
    if (r.waited && r.rc > 0) *rc = (int)r.rc;
    /* Accepted and not seen: no error, but a script can tell. */
    if (r.mode == PKG_LAUNCH_WORKBENCH && !r.confirmed && !r.already) *rc = 5;
    return PKG_OK;
}

void apkg_classic_usage(void)
{
    printf("%s -- Find and install software for AROS\n\n", VERSION);
    printf("Usage: apkg [options] <command>\n\n"
           "Commands:\n"
           "  search [term]     Search for packages\n"
           "  show <id>         Show package details and requirements\n"
           "  install <id>...   Install packages\n"
           "  list              List installed packages\n"
           "  update            Refresh the package catalogue\n"
           "  outdated          List available updates\n"
           "  recent            List packages recently added or updated in the catalogue\n"
           "  upgrade <id>...   Upgrade packages\n"
           "  upgrade --all     Upgrade all packages; each unsigned one is confirmed\n"
           "  rollback <id>     Restore the previous version of a package\n"
           "  remove <id>...    Remove packages; files you changed are kept\n"
           "  verify <id>       Check installed files for changes\n"
           "  info <id>         Show the record of an installed package\n"
           "  sources           List software sources\n"
           "  sources enable <name>   Enable a source, for example \"AROS Archives\"\n"
           "  sources disable <name>  Disable a source; installed packages are kept\n"
           "  download <id>     Download an archive from AROS Archives\n"
           "  extract <id>      Download an archive and extract it to a new drawer\n"
           "  discover <words>  Search a project index for similar projects\n"
           "  doctor            Check the installation and report interrupted operations\n"
           "  run <id> [file]   Start an installed application\n"
           "  run --check <id>  Check whether an application can be started\n"
           "  open <id>         Open an application's drawer on the desktop\n"
           "  place             Show or change install locations; see apkg place --help\n"
           "  import            Import applications installed by arospkg 0.8\n"
           "  import --later    Postpone the import\n"
           "  self-update       Update apkg and PkgManager to the latest stable release\n"
           "  self-update --check         Check for a newer release\n"
           "  self-update --drawer <dir>  Update this apkg with the installation in <dir>\n"
           "  self-update --apkg-only     Update only apkg, without PkgManager\n"
           "  self-update --recover       Finish or undo an interrupted update\n"
           "  self-update --repair        Restore the system's own apkg if arospkg 0.8\n"
           "                              replaced it\n\n"
           "Options:\n"
           "  --root <dir>      Package directory (default: SYS:Packages)\n"
           "  --to <dir>        With install, download and extract: the target drawer\n"
           "  --remember        With install --to: use this drawer for later installs too\n"
           "  --testing         With install, upgrade <id> and show: allow Testing releases\n"
           "  --experimental    Same, also allowing Experimental releases\n"
           "  --maturity <level>  With search and list: stable, testing, experimental\n"
           "                    or unknown\n"
           "  --plain           Disable formatting and progress output\n"
           "  --color=<mode>    Colour output: auto, always or never\n"
           "  --json            JSON output for search, list, outdated and recent\n"
           "  --all             With outdated: include packages without updates\n"
           "  --yes             Confirm changes without asking (except the import from\n"
           "                    arospkg 0.8)\n"
           "  --dry-run         Preview install, remove, upgrade or rollback\n"
           "  --limit <n>       With recent: number of entries (default 10; 0 = all)\n"
           "  --days <n>        With recent: the last n days\n"
           "  --since <date>    With recent: since YYYY-MM-DD\n"
           "  --builds          With recent: include new builds of older packages\n"
           "  --added           With recent: new packages only\n"
           "  --since-last-update  With recent: changes from the last apkg update\n"
           "  --service <url>   With discover: index address (default: APKG_DISCOVER)\n"
           "  --verbose         Show download addresses and file locations\n"
           "  --version         Show version and build information\n"
           "  --about           Show author, project and licence information\n"
           "  --help            Show this help\n"
           "  --help-all        Include advanced and testing options\n"
           "  --help-testing    Show testing options\n\n"
           "Example:\n"
           "  apkg update\n"
           "  apkg outdated\n"
           "  apkg search soliton\n"
           "  apkg install soliton\n");
}

static void usage_testing(void)
{
    printf("Testing options (use a separate --root):\n"
           "  assert-hash <file> <sha>  Check a file's SHA-256\n"
           "  --abi <v0|v1|v11>        Override ABI selection when reading\n"
           "  --expect <status>        Require the specified exit status\n"
           "  --report <file>          Write a machine-readable test report\n"
           "  --run-id <id>            Set the test report identifier\n"
           "  --machine <name>         Record the test machine name\n"
           "  --progress               Print progress callback events\n"
           "  --cancel-at <phase>      Request cancellation in a phase\n"
           "                          download, download-mid, verify, extract, publish\n");
}

void apkg_classic_usage_all(void)
{
    apkg_classic_usage();
    printf("\nAdvanced options:\n"
           "  requires <id>       Check the system requirements of a package\n"
           "  unlock              Remove a stale lock of arospkg 0.8\n"
           "  doctor --retry      Recover an interrupted operation\n"
           "  cache               Manage downloaded archives; see apkg cache --help\n"
           "  prune               Remove unused downloads and history\n"
           "  --index <file>      Read a local catalogue file\n"
           "  --index-url <url>   With update, while arospkg 0.8 manages the drawer:\n"
           "                      the catalogue's address\n"
           "  --target <target>   With import: the system the drawer belongs to\n"
           "  --keep-rejected     Keep a download that fails verification\n"
           "  --all-abi           Include packages for other CPUs and ABIs\n"
           "  --fetch             Allow downloads during a dry run\n\n");
    usage_testing();
}

/* The options with a word after them. */
static int takes_word(const char *w)
{
    static const char *const with[] = { "--root", "--index", "--index-url", "--limit", "--days", "--since", "--abi",
        "--expect", "--report", "--run-id", "--machine", "--cancel-at", "--target", "--to", "--category", "--default", "--maturity", NULL };
    for (int i = 0; with[i]; i++) if (!strcmp(w, with[i])) return 1;
    return 0;
}
static int is_command(const char *w)
{
    static const char *const commands[] = { "list", "show", "info", "search", "install", "upgrade", "update", "outdated",
        "recent", "download", "extract", "sources", "rollback", "remove", "verify", "doctor", "run", "open", "requires", "unlock", "import",
        "assert-hash", "place", "cache", NULL };
    for (int i = 0; commands[i]; i++) if (!strcmp(w, commands[i])) return 1;
    return 0;
}
int apkg_classic_wanted(int argc, char **argv)
{
    const char *command = NULL, *first = NULL;
    int root = 0, words = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') {
            if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "--about") || !strncmp(argv[i], "--help", 6)
                || !strcmp(argv[i], "-h"))
                return (!command || (is_command(command) && !strncmp(argv[i], "--help", 6))) &&
                       !(i + 1 < argc && !strcmp(argv[i + 1], "--details"));
            if (!strcmp(argv[i], "--root")) root = 1;
            if (takes_word(argv[i])) i++;
        } else if (!command) command = argv[i];
        else if (!words++) {
            first = argv[i];
            /* What follows is the program's. */
            if (!strcmp(command, "run")) { words += i + 1 < argc; break; }
        }
    }
    if (!command) return argc > 1;
    /* Only this syntax takes options before the command. */
    if (!is_command(command)) return root && argv[1][0] == '-';
    if (root || !first || !strcmp(command, "assert-hash") || !strcmp(command, "place") ||
        !strcmp(command, "cache")) return 1;
    /* A text to look for may hold any character; a drawer comes with one. */
    if (!strcmp(command, "search") && words == 1) return 1;
    if (!strcmp(command, "run") && strpbrk(first, ":/")) {
        /* run DRAWER [ARGUMENTS] is the drawer of a program; run ROOT NAME
           names a drawer that apkg manages. */
        char path[AK_PATH];
        return words == 1 || (!ak_path(path, first, PKG_APP_FILE) && ak_exists(path) == 1);
    }
    /* archives/NAME is an archive where a signed source has the same name. */
    if (!strncmp(first, ARCHIVES_PREFIX, sizeof ARCHIVES_PREFIX - 1)) first += sizeof ARCHIVES_PREFIX - 1;
    return !strpbrk(first, ":/");
}

/* ------------------------------------------------------------ the import */

static const char *import_target;   /* --target: for a system that is not running here */
static int import_failed(apkg_status code, apkg_error *err, const char *root)
{
    pkg_err e;
    memset(&e, 0, sizeof e);
    view_error(&e, code, err, root, root);
    show(&e);
    return 10;
}
static int agree_all(void *user, const apkg_plan *plan, const char *text)
{
    (void)user; (void)plan; (void)text;
    return 1;
}
/* The applications of arospkg 0.8, in place. What happens goes to the error
   stream: the output of the command that needed it stays its own. */
/* out: stdout when the import is what was asked for; stderr before another
   command, whose own output stays as it is. */
static int import_now(const char *root, FILE *out)
{
    char *report = NULL;
    apkg_error *err = NULL;
    int kept = 0, left = 0;
    fprintf(stderr, "Importing applications from arospkg 0.8 in %s...\n", root);
    apkg_status code = apkg_client_takeover(root, import_target, NULL, &report, &err);
    if (code) { apkg_client_text_free(report); return import_failed(code, err, root); }
    for (const char *p = report; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (!strncmp(p, "kept ", 5)) kept++;
        else if (!strncmp(p, "left ", 5)) {
            if (!left++) fputs("Not imported (files unchanged):\n", out);
            fprintf(out, "  %.*s\n", (int)strcspn(p + 5, "\n"), p + 5);
        }
    }
    if (kept) fprintf(out, "Imported %d application%s.\n", kept, kept == 1 ? "" : "s");
    apkg_client_text_free(report);
    apkg_client_import_postpone(root, 0, NULL);
    return 0;
}
/* The sources of a drawer that has none yet. */
static int setup(const char *root, int must)
{
    apkg_result *r = NULL;
    apkg_error *err = NULL;
    char cmd[PKG_MAXPATH + 40];
    apkg_status code = apkg_client_packages_setup(root, import_target, NULL, NULL, agree_all, NULL, NULL, &r, &err);
    apkg_result_free(r);
    if (code && must) return import_failed(code, err, root);
    if (code) {
        const apkg_error_view *v = err ? apkg_error_get(err) : NULL;
        cmd_hint(cmd, sizeof cmd, root, "update");
        fprintf(stderr, "AROS Packages was not added: %.*s\nTry again with: %s\n",
                v && v->message.size ? (int)v->message.size : 13, v && v->message.size ? v->message.data : "unknown error", cmd);
    }
    apkg_error_free(err);
    return 0;
}
/* A drawer arospkg 0.8 manages is imported before the first change, and only
   when its user says so: by answering here, or with `apkg import`, which is
   also what a script does. --yes is no answer to it: in 0.8 it agreed to a
   plan that changes other packages. Someone who said "not now" is not asked
   again. 0 or the exit code. */
static int import_wanted(const char *root, const char *cmd, int json)
{
    char ans[16];
    if (!json && interactive() && !apkg_client_import_postponed(root)) {
        printf("The applications in %s are managed by arospkg 0.8. They must be\n"
               "imported before apkg can change them. Import now? [y/N] ", root);
        fflush(stdout);
        if (fgets(ans, sizeof ans, stdin) && (ans[0] == 'y' || ans[0] == 'Y')) return 1;
        apkg_client_import_postpone(root, 1, NULL);
        printf("Not imported. To import later: %s\n", cmd);
        return 0;
    }
    if (json) {
        pkg_err e;
        memset(&e, 0, sizeof e);
        pkg_fail(&e, PKG_E_CONFLICT, "the applications must be imported from arospkg 0.8 first", root, root);
        snprintf(e.detail, sizeof e.detail, "Run: %s", cmd);
        json_error(&e);
    } else
        fprintf(stderr, "The applications in %s are managed by arospkg 0.8.\n"
                        "Import them before making changes: %s\n", root, cmd);
    return 0;
}
static int before_change(const char *root, const char *command, int json)
{
    char *state = NULL, cmd[PKG_MAXPATH + 40], due[AK_PATH];
    apkg_error *err = NULL;
    int fetches = !strcmp(command, "update") || !strcmp(command, "install") || !strcmp(command, "sources");
    apkg_status code = apkg_client_root_status(root, 0, &state, &err);
    if (code) return import_failed(code, err, root);
    int absent = !strncmp(state, "absent", 6);
    apkg_client_text_free(state);
    if (absent) return fetches ? setup(root, 1) : 0;
    if (ak_day_legacy(root)) {
        cmd_hint(cmd, sizeof cmd, root, "import");
        if (!import_wanted(root, cmd, json)) return 5;
        int rc = import_now(root, stderr);
        return rc ? rc : setup(root, 0);
    }
    /* An import that was agreed to and cut off is finished. */
    if (!ak_path(due, root, ".apkg-legacy/takeover") && ak_exists(due) == 1) {
        int rc = import_now(root, stderr);
        return rc ? rc : setup(root, 0);
    }
    /* One that could not reach AROS Packages owes the source. */
    if (fetches && !ak_path(due, root, AK_SOURCE_DUE) && ak_exists(due) == 1) return setup(root, 0);
    return 0;
}
static int import_command(const char *root, int later)
{
    apkg_error *err = NULL;
    char mark[AK_PATH], cmd[PKG_MAXPATH + 40];
    int cut = !ak_path(mark, root, ".apkg-legacy/takeover") && ak_exists(mark) == 1;
    if (!cut && !ak_day_legacy(root)) {
        printf("Nothing to import in %s.\n", root);
        return 0;
    }
    if (!later) {
        int rc = import_now(root, stdout);
        return rc ? rc : setup(root, 0);
    }
    if (cut) {
        printf("Finish the interrupted import into %s first: apkg import\n", root);
        return 10;
    }
    apkg_status code = apkg_client_import_postpone(root, 1, &err);
    if (code) return import_failed(code, err, root);
    cmd_hint(cmd, sizeof cmd, root, "import");
    printf("The applications in %s stay with arospkg 0.8. To import them later: %s\n", root, cmd);
    return 0;
}

/* "arospkg" was a package of 0.8 and is apkg with its PkgManager. In a root
 * 0.8 still manages it can go back to its previous version there, and must do
 * so before the import: afterwards it is no package. -1: not this case. */
static int own_rollback(const char *command, const char *name, const char *root, int dry)
{
#ifdef APKG_RELEASE_UPDATE
    if (!strcmp(command, "rollback") && name && !strcmp(name, "arospkg") && !dry && ak_day_legacy(root))
        return apkg_self_rollback(root);
#else
    (void)command; (void)name; (void)root; (void)dry;
#endif
    return -1;
}
/* The same name once the root is imported: what to do instead. */
static int own_program(pkg_ctx *c, const char *command, const char *root, const char *name)
{
    char drawer[AK_PATH], record[AK_PATH], cmd[PKG_MAXPATH + 40], *text = NULL;
    pkg_err e;
    if (strcmp(name, "arospkg") || view_legacy(c) || ak_path(drawer, root, "arospkg") || ak_exists(drawer) != 1)
        return 0;
    if (pkg_info(c, name, &text, &e) == PKG_OK) { free(text); return 0; }
    if (!strcmp(command, "rollback")) {
        fputs("apkg and PkgManager are no longer installed as a package,\nso there is no package version to restore.\n", stdout);
        if (!ak_path(record, root, ".apkg-legacy/db/previous/arospkg.json") && ak_exists(record) == 1) {
            cmd_hint(cmd, sizeof cmd, root, "rollback arospkg");
            printf("To restore the version from before the import, return the drawer\n"
                   "to arospkg 0.8:\n"
                   "  apkg migrate back \"%s\"\n"
                   "  %s\n"
                   "Applications installed, updated or removed since the import\n"
                   "stay as they are; arospkg 0.8 has no record of those changes.\n", root, cmd);
        }
    } else if (!strcmp(command, "install") || !strcmp(command, "upgrade"))
        fputs("apkg and PkgManager are updated with: apkg self-update\n", stdout);
    else return 0;
    return 1;
}

/* A plan of the engine beyond what was shown: said, then asked about. */
static int more_changes(void *user, const char *text)
{
    static pm_plan p;
    (void)user;
    pr_end_line();
    if (pm_plan_parse(text, &p)) fputs(text, stdout); /* as the engine wrote it */
    else {
        pr_heading("This also changes");
        for (int i = 0; i < p.n; i++) {
            char line[400], v[160];
            if (!p.v[i].changed || (doing_id && !strcmp(p.v[i].name, doing_id))) continue;
            rev_label(v, sizeof v, p.v[i].version, (long)p.v[i].revision > 1 ? (long)p.v[i].revision : 0);
            snprintf(line, sizeof line, "%s %s %s", p.v[i].selected ? "install" : "remove", p.v[i].name, v);
            pr_text(line, 2);
        }
        for (int i = 0; p.req_missing && i < p.nreq; i++) pr_text(p.req[i], 2);
    }
    return plan_confirmed();
}

/* `apkg update`. In an engine root it is every enabled source. */
static pkg_status refresh(pkg_ctx *c, const char *root, const char *url, int json, pkg_err *e)
{
    char *report = NULL, line[600];
    apkg_error *err = NULL;
    apkg_status code;
    int same = 0, read = 0, unread = 0;
    if (view_legacy(c)) code = ak_day_legacy_refresh(root, url, &err);
    else if (url)
        return pkg_fail(e, PKG_E_CONFLICT, "this drawer has software sources, so the catalogue has no single address",
                        "Add a source with: apkg source-add", url);
    else {
        code = view_refresh(c, root, json, &same, &report, &err);
        if (json && report) {
            /* One answer: the report, or the error when no source was read. */
            for (const char *p = report; (p = strstr(p, "\"result\":\"")); ) {
                p += 10;
                unread += !strncmp(p, "offline\"", 8);
                read += !strncmp(p, "updated\"", 8) || !strncmp(p, "unchanged\"", 10);
            }
            if (!code && (read || !unread)) puts(report);
        }
        for (const char *p = json ? NULL : report; p && *p;) {
            /* NAME, what happened, and why not. */
            const char *f[3]; int n[3];
            for (int k = 0; k < 3; k++) {
                f[k] = p; n[k] = (int)strcspn(p, "\t\n"); p += n[k];
                if (*p == '\t') p++;
            }
            p += strcspn(p, "\n"); if (*p) p++;
            int updated = n[1] == 7 && !strncmp(f[1], "updated", 7), same = n[1] == 9 && !strncmp(f[1], "unchanged", 9),
                offline = n[1] == 7 && !strncmp(f[1], "offline", 7), none = n[1] == 4 && !strncmp(f[1], "none", 4);
            read += updated || same;
            unread += offline;
            snprintf(line, sizeof line, "%.*s: %.*s%s%.*s", n[0], f[0],
                     updated || same || offline || none ? 60 : n[1],
                     updated ? "updated" : same ? "nothing new" : offline ? "could not be reached; the last list is still used"
                     : none ? "no usable catalogue" : f[1],
                     n[2] && !updated && !same && !(n[2] == 1 && *f[2] == '-') ? ": " : "", updated || same || (n[2] == 1 && *f[2] == '-') ? 0 : n[2], f[2]);
            pr_text(line, 2);
        }
        apkg_client_text_free(report);
    }
    if (!same) view_reload(c);
    if (code) return view_error(e, code, err, root, root);
    apkg_error_free(err);
    if (unread && !read)
        return pkg_fail(e, PKG_E_NETWORK, "no software source could be reached", "The last catalogue is still used.", "");
    return PKG_OK;
}

/* ------------------------------------------------------------ places */

static void place_usage(void)
{
    printf("Show or change where applications are installed.\n"
           "\n"
           "  apkg place                          Show locations and rules\n"
           "  apkg place <id> <dir>               Set the location of an application\n"
           "  apkg place --category <name> <dir>  Set the location of a category\n"
           "  apkg place --default <dir>          Set the default location\n"
           "  apkg place <id> --forget            Remove the rule for an application\n"
           "  apkg place --category <name> --forget\n"
           "                                      Remove the rule for a category\n"
           "  apkg place --forget                 Reset the default location\n"
           "  apkg place --leave <dir>            Stop managing a location that no longer\n"
           "                                      exists; no files are changed\n"
           "\n"
           "  apkg install <id> --to <dir>        Choose a location for one installation\n"
           "\n"
           "--to takes precedence, then the rule for the application, its category and the\n"
           "default location (SYS:Packages unless changed). Rules apply to new installations\n"
           "only; upgrades stay in the current location.\n");
}
static int places_shown(const char *root, int json)
{
    char *places = NULL, *rules = NULL;
    apkg_error *err = NULL;
    apkg_status code = apkg_client_places(root, &places, &err);
    if (!code) code = apkg_client_place_rules(&rules, &err);
    if (code) { apkg_client_text_free(places); return import_failed(code, err, root); }
    if (json) printf("{ \"main\": "), jstr(root), printf(", \"places\": [");
    else printf("Locations:\n  %s\n", root);
    int n = 0;
    for (char *p = places, *next; *p; p = next, n++) {
        char *f[3] = { p, "", "" };
        next = p + strcspn(p, "\n"); if (*next) *next++ = 0;
        for (int k = 1; k < 3 && (p = strchr(p, '\t')); k++) { *p++ = 0; f[k] = p; }
        int away = strcmp(f[1], "here");
        if (json) {
            printf("%s\n  { \"path\": ", n ? "," : ""); jstr(f[0]);
            printf(", \"available\": %s, \"applications\": [", away ? "false" : "true");
            for (char *w = f[2]; *w;) { size_t k = strcspn(w, " "); printf("%s\"%.*s\"", w == f[2] ? "" : ", ", (int)k, w); w += k; w += *w == ' '; }
            printf("] }");
        } else printf("  %s%s%s%s\n", f[0], away ? " (not available)" : "", *f[2] ? ": " : "", f[2]);
    }
    if (json) printf("%s], \"rules\": [", n ? "\n" : "");
    else printf("\nNew applications:\n");
    n = 0;
    int usual = 0;
    for (char *p = rules, *next; *p; p = next, n++) {
        char *f[3] = { p, "", "" };
        next = p + strcspn(p, "\n"); if (*next) *next++ = 0;
        for (int k = 1; k < 3 && (p = strchr(p, '\t')); k++) { *p++ = 0; f[k] = p; }
        if (json) {
            printf("%s\n  { \"for\": ", n ? "," : ""); jstr(f[0]);
            printf(", \"name\": "); jstr(strcmp(f[0], "default") ? f[1] : "");
            printf(", \"path\": "); jstr(f[2]); printf(" }");
        } else if (!strcmp(f[0], "app")) printf("  %s goes to %s\n", f[1], f[2]);
        else if (!strcmp(f[0], "category")) printf("  the category %s goes to %s\n", f[1], f[2]);
        else { usual = 1; printf("  other applications go to %s\n", f[2]); }
    }
    if (json) printf("%s] }\n", n ? "\n" : "");
    else if (!usual) printf("  %s go to %s\n", n ? "other applications" : "all applications", root);
    apkg_client_text_free(places); apkg_client_text_free(rules);
    return 0;
}
/* A rule set or taken back, and what it means. */
static int place_ruled(const char *kind, const char *name, const char *dir)
{
    apkg_error *err = NULL;
    apkg_status code = apkg_client_place_rule(kind, name, dir, &err);
    if (code) return import_failed(code, err, name ? name : "");
    int app = !strcmp(kind, "app"), category = !strcmp(kind, "category");
    if (dir) printf("From now on %s%s%s to %s. Installed applications are not moved.\n",
                    app ? name : category ? "applications of the category " : "applications without a rule of their own go",
                    app ? " is installed" : category ? name : "", category ? " go" : "", dir);
    else printf("Removed the rule for %s%s.\n", app ? name : category ? "the category " : "other applications", category ? name : "");
    return 0;
}
static int place_command(const char *root, const char *const *w, int n, const char *category, const char *usual,
                         int forget, int leave, int json)
{
    apkg_error *err = NULL;
    if (leave && n == 1 && !category && !usual && !forget) {
        apkg_status code = apkg_client_place_forget(root, w[0], &err);
        if (code) return import_failed(code, err, w[0]);
        printf("Removed %s from the locations of %s. Its files were kept.\n", w[0], root);
        return 0;
    }
    if (!leave && usual && !n && !category && !forget) return place_ruled("default", NULL, usual);
    if (!leave && category && !usual && n == !forget) return place_ruled("category", category, forget ? NULL : w[0]);
    if (!leave && !category && !usual && forget && n < 2) return place_ruled(n ? "app" : "default", n ? w[0] : NULL, NULL);
    if (!leave && !category && !usual && !forget && n == 2) return place_ruled("app", w[0], w[1]);
    if (!leave && !category && !usual && !forget && !n) return places_shown(root, json);
    place_usage();
    return 5;
}
/* A size as a person reads it. */
static const char *size_words(uint64_t v, char out[32])
{
    if (v < 1024) snprintf(out, 32, "%u bytes", (unsigned)v);
    else if (v < 1024 * 1024) snprintf(out, 32, "%u KiB", (unsigned)(v >> 10));
    else snprintf(out, 32, "%u.%u MiB", (unsigned)(v >> 20), (unsigned)((v & 0xFFFFF) * 10 >> 20));
    return out;
}
static void cache_usage(void)
{
    printf("Downloaded archives are saved for reinstallation without another download.\n"
           "\n"
           "  apkg cache                Show the space used and the limit\n"
           "  apkg cache --limit <n>    Set the limit in MiB (0 = keep none); the least\n"
           "                            recently used archives are removed first\n"
           "  apkg cache --clear        Remove all saved archives\n"
           "\n"
           "Rollback does not use these archives. apkg prune also removes them.\n");
}
/* `apkg cache`: the drawer and its places together. */
/* What only a drawer of apkg 1.x has, asked of one arospkg 0.8 manages. */
static int still_legacy(const char *root, int json)
{
    pkg_err e;
    char cmd[PKG_MAXPATH + 40];
    if (!ak_day_legacy(root)) return 0;
    memset(&e, 0, sizeof e);
    pkg_fail(&e, PKG_E_CONFLICT, "the applications in this drawer are managed by arospkg 0.8", "", root);
    cmd_hint(cmd, sizeof cmd, root, "import");
    snprintf(e.detail, sizeof e.detail, "To manage them with apkg, run: %s", cmd);
    if (json) json_error(&e); else show(&e);
    return 10;
}
static int cache_command(const char *root, const char *limit, int clear, int json)
{
    apkg_error *err = NULL;
    apkg_status code = APKG_OK;
    char a[32], b[32];
    uint64_t files = 0, bytes = 0, most = 0, gone = 0, freed = 0;
    snprintf(doing, sizeof doing, "show the downloaded archives");
    if (still_legacy(root, json)) return 10;
    if (limit) {
        char *end;
        unsigned long mib = strtoul(limit, &end, 10);
        if (*limit < '0' || *limit > '9' || *end || mib > APKG_DOWNLOADS_MOST) {
            printf("apkg cache: --limit takes a number of MiB, 0 to %u.\n", APKG_DOWNLOADS_MOST);
            return 5;
        }
        code = apkg_client_downloads_limit((unsigned)mib, &err);
    }
    if (!code && (clear || limit)) code = apkg_client_downloads_clear(root, clear, &gone, &freed, &err);
    if (!code) code = apkg_client_downloads(root, &files, &bytes, &most, &err);
    if (code) return import_failed(code, err, root);
    if (json) {
        printf("{ \"files\": %llu, \"bytes\": %llu, \"limit\": %llu, \"removed_files\": %llu, \"removed_bytes\": %llu }\n",
               (unsigned long long)files, (unsigned long long)bytes, (unsigned long long)most,
               (unsigned long long)gone, (unsigned long long)freed);
        return 0;
    }
    if (gone) printf("Removed %llu downloaded archive%s, %s.\n", (unsigned long long)gone, gone == 1 ? "" : "s", size_words(freed, a));
    else if (clear) printf("There were no downloaded archives.\n");
    if (!clear) printf("Downloaded archives: %llu, %s of at most %s.\n", (unsigned long long)files,
                       size_words(bytes, a), size_words(most, b));
    return 0;
}
/* The places get the sources the main drawer got, and their catalogues. */
static void refresh_places(pkg_ctx *c, const char *root)
{
    const char *place;
    for (size_t i = 0; (place = view_place(c, i)); i++) {
        apkg_error *err = NULL;
        char *report = NULL, line[PKG_MAXPATH + 200];
        apkg_status code = apkg_client_place_sync(root, place, NULL, &err);
        if (!code) code = apkg_client_refresh(place, NULL, 0, NULL, &report, &err);
        if (code) {
            const apkg_error_view *v = err ? apkg_error_get(err) : NULL;
            snprintf(line, sizeof line, "%s: the catalogue was not refreshed: %.*s", place,
                     v && v->message.size ? (int)v->message.size : 13, v && v->message.size ? v->message.data : "unknown error");
            pr_text(line, 2);
        }
        apkg_client_text_free(report); apkg_error_free(err);
    }
}

/* sources | sources enable NAME | sources disable NAME. The list of signed
   sources itself changes with source-add and source-remove. */
static int sources_command(const char *root, const char *const *w, int n, int json)
{
    apkg_error *err = NULL;
    pkg_err e;
    char *text = NULL;
    int on = n == 2 && !strcmp(w[0], "enable"), off = n == 2 && !strcmp(w[0], "disable");
    memset(&e, 0, sizeof e);
    if (n && !on && !off) {
        printf("Usage: apkg sources [--json]\n       apkg sources enable <name>\n       apkg sources disable <name>\n");
        return 5;
    }
    snprintf(doing, sizeof doing, n ? "change the software sources" : "list the software sources");
    if (on) {
        /* The first thing said to a new drawer may well be this. */
        int rc = before_change(root, "sources", json);
        if (rc) return rc;
    } else if (still_legacy(root, json)) return 10;
    else if (!json) {
        char *state = NULL, cmd[PKG_MAXPATH + 40];
        int absent = !apkg_client_root_status(root, 0, &state, NULL) && !strncmp(state, "absent", 6);
        apkg_client_text_free(state);
        if (absent) {
            cmd_hint(cmd, sizeof cmd, root, "update");
            printf("%s has no software sources yet. AROS Packages is added with: %s\n", root, cmd);
            return 0;
        }
    }
    apkg_status code = n ? apkg_client_source_enable(root, w[1], on, &err)
                         : apkg_client_source_list_format(root, json, &text, &err);
    if (code) {
        view_error(&e, code, err, n ? w[1] : root, root);
        if (json) json_error(&e); else show(&e);
        return 10;
    }
    if (n) {
        printf("%s is %s.%s\n", w[1], on ? "on" : "off", on ? " Read its catalogue with: apkg update" : "");
        return 0;
    }
    if (json) puts(text);
    else {
        for (const char *p = text; *p; p += strcspn(p, "\n"), p += *p == '\n') {
            /* ORDER NAME CHANNEL ENDPOINT STATE INDEX FETCHED ... */
            const char *f[7]; int k[7];
            const char *q = p;
            for (int i = 0; i < 7; i++) { f[i] = q; k[i] = (int)strcspn(q, "\t\n"); q += k[i]; if (*q == '\t') q++; }
            printf("%-20.*s %-4s %-9s %.*s\n", k[1], f[1], *f[4] == 'e' ? "on" : "off", "signed", k[3], f[3]);
        }
        printf("%-20s %-4s %-9s %s\n", APKG_ARCHIVES_NAME, ak_archives_enabled(root) ? "on" : "off", "unsigned", ak_archives_address());
    }
    apkg_client_text_free(text);
    return 0;
}
static const char *usual_root(void)
{
#ifndef __AROS__
    const char *r = getenv("APKG_TEST_ROOT");   /* the test suite's SYS:Packages */
    if (r && *r) return r;
#endif
    return "SYS:Packages";
}
static int one(int argc, char **argv)
{
    const char *root = usual_root();
    const char *limit_word = NULL;
    int clear = 0;
    int named_root = 0, remember = 0, forget = 0, leave = 0;
    const char *category = NULL, *usual = NULL;
    const char *index = NULL;
    pkg_stop stop = PKG_STOP_NONE;
    int i;
    const char *cmd = NULL, *arg = NULL;
    const char *report = NULL, *run_id = NULL, *machine = "unspecified";
    const char *index_url = NULL;
    const char *arg2 = NULL;
    const char *rest[16];            /* every word after the command: run passes them on */
    int nrest = 0;
    int group_rc = -1, shown = 0;    /* upgrade --all: its own exit status; errors already shown */
    int expect = -1, retry = 0, json = 0, dry = 0, fetch = 0, plain = 0, color = PR_COLOR_AUTO, check = 0, all = 0;
    int later = 0;
    int level = APKG_LEVEL_STABLE;         /* --testing, --experimental */
    const char *only = NULL;         /* --maturity */
    int limit = -1, days = -1, builds = 0, added_only = 0, last_update = 0, rc_dry = 0;
    const char *since = NULL;
    int changing;
    pkg_ctx *c = NULL;
    pkg_err e;
    pkg_status st;

    memset(&e, 0, sizeof e);

    for (i = 1; i < argc; i++) {
        /* After `run <id>` every word is the program's, options included:
           `apkg run folio --help` must not print apkg's help. */
        if (cmd && arg && !strcmp(cmd, "run")) {
            if (nrest >= (int)(sizeof rest / sizeof rest[0])) {
                printf("apkg run: at most %d arguments can be passed on\n", (int)(sizeof rest / sizeof rest[0]) - 1);
                return 5;
            }
            rest[nrest++] = argv[i];
            continue;
        }
        if (!strcmp(argv[i], "--root") && i + 1 < argc)        { hint_root = root = argv[++i]; named_root = 1; }
        else if (!strcmp(argv[i], "--to") && i + 1 < argc)     view_to = argv[++i];
        else if (!strcmp(argv[i], "--remember"))               remember = 1;
        else if (!strcmp(argv[i], "--category") && i + 1 < argc) category = argv[++i];
        else if (!strcmp(argv[i], "--default") && i + 1 < argc)  usual = argv[++i];
        else if (!strcmp(argv[i], "--forget"))                 forget = 1;
        else if (!strcmp(argv[i], "--leave"))                  leave = 1;
        else if (!strcmp(argv[i], "--index") && i + 1 < argc)  index = argv[++i];
        else if (!strcmp(argv[i], "--index-url") && i + 1 < argc) index_url = argv[++i];
        else if (!strcmp(argv[i], "--all-abi")) pkg_set_abi_show_all(1);
        else if (!strcmp(argv[i], "--json")) json = 1;
        else if (!strcmp(argv[i], "--all")) all = 1;
        else if (!strcmp(argv[i], "--limit") && i + 1 < argc) limit = atoi(limit_word = argv[++i]);
        else if (!strcmp(argv[i], "--days") && i + 1 < argc) days = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--since") && i + 1 < argc) since = argv[++i];
        else if (!strcmp(argv[i], "--clear")) clear = 1;
        else if (!strcmp(argv[i], "--builds")) builds = 1;
        else if (!strcmp(argv[i], "--added")) added_only = 1;
        else if (!strcmp(argv[i], "--testing")) level = APKG_LEVEL_TESTING;
        else if (!strcmp(argv[i], "--experimental")) level = APKG_LEVEL_EXPERIMENTAL;
        else if (!strcmp(argv[i], "--maturity") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--yes")) assume_yes = 1;
        else if (!strcmp(argv[i], "--since-last-update")) last_update = 1;
        else if (!strcmp(argv[i], "--verbose")) pkg_set_verbose(1);
        else if (!strcmp(argv[i], "--keep-rejected")) apkg_client_keep_rejected(1);
        else if (!strcmp(argv[i], "--plain")) plain = 1;
        else if (!strcmp(argv[i], "--color=auto")) color = PR_COLOR_AUTO;
        else if (!strcmp(argv[i], "--color=always")) color = PR_COLOR_ALWAYS;
        else if (!strcmp(argv[i], "--color=never")) color = PR_COLOR_NEVER;
        else if (!strcmp(argv[i], "--dry-run")) dry = 1;
        else if (!strcmp(argv[i], "--fetch")) fetch = 1;
        else if (!strcmp(argv[i], "--progress")) show_progress = 1;
        else if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--cancel-at") && i + 1 < argc) cancel_at = argv[++i];
        else if (!strcmp(argv[i], "--abi") && i + 1 < argc)
            pkg_set_abi_override(argv[++i]);
        else if (!strcmp(argv[i], "--retry")) retry = 1;
        else if (!strcmp(argv[i], "--later")) later = 1;
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) import_target = argv[++i];
        else if (!strcmp(argv[i], "--expect") && i + 1 < argc)   expect = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--report") && i + 1 < argc)  report = argv[++i];
        else if (!strcmp(argv[i], "--run-id") && i + 1 < argc)   run_id = argv[++i];
        else if (!strcmp(argv[i], "--machine") && i + 1 < argc)  machine = argv[++i];
        else if (!strcmp(argv[i], "--version")) {
            {
                char self[65];
                pkg_self_sha256(self);
                /* The last line is how PkgManager finds an apkg that can
                   finish its update: --version is the one request every
                   apkg since 0.3 answers without touching anything. */
                printf("%s\n  abi     %s\n  binary  %s\n  source  %s\n", VERSION, *pkg_abi() ? pkg_abi() : "unknown", self, APKG_COMMIT);
#ifdef APKG_RELEASE_UPDATE
                printf("  tls     %s\n  self-update protocol %d\n", tls_name(), SU_PROTOCOL);
#endif
            }
            return 0;
        }
        else if (!strcmp(argv[i], "--about")) { printf("%s\n\n%s\n", VERSION, AROSPKG_ABOUT); return 0; }
        else if (!strcmp(argv[i], "--help-all")) { apkg_classic_usage_all(); apkg_classic_drawer_help(stdout); return 0; }
        else if (!strcmp(argv[i], "--help-testing")) { usage_testing(); return 0; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            if (cmd && !strcmp(cmd, "place")) place_usage();
            else if (cmd && !strcmp(cmd, "cache")) cache_usage();
            else apkg_classic_usage();
            return 0;
        }
        else if (argv[i][0] == '-' && argv[i][1]) {
            printf("apkg: unknown option %s; see apkg --help\n", argv[i]);
            return 5;
        }
        else if (!cmd) cmd = argv[i];
        else {
            if (!arg) arg = argv[i];
            else if (!arg2) arg2 = argv[i];
            if (nrest < (int)(sizeof rest / sizeof rest[0])) rest[nrest++] = argv[i];
            else { printf("apkg: too many words on the command line\n"); return 5; }
        }
    }
    if (!cmd) { apkg_classic_usage(); return 5; }
    /* Once, before the first line this command prints. */
    pr_init(json, plain, color);

    if (strcmp(cmd, "place") && (category || usual || forget || leave)) {
        printf("apkg %s: --category, --default, --forget and --leave go with place; see apkg place --help\n", cmd);
        return 5;
    }
    if (((view_to || remember) && strcmp(cmd, "install") &&
         (remember || (strcmp(cmd, "download") && strcmp(cmd, "extract")))) || (remember && !view_to)) {
        printf("apkg %s: --to <dir> goes with install, download and extract, and --remember with --to.\n", cmd);
        return 5;
    }
    /* A drawer named with --root is where the user wants it. */
    view_rules = !named_root;
    if (clear && strcmp(cmd, "cache")) {
        printf("apkg %s: --clear goes with cache.\n", cmd);
        return 5;
    }
    if (!strcmp(cmd, "cache")) {
        if (nrest || (clear && limit_word)) { cache_usage(); return 5; }
        return cache_command(root, limit_word, clear, json);
    }
    if (!strcmp(cmd, "place")) return place_command(root, rest, nrest, category, usual, forget, leave, json);
    changing = !strcmp(cmd, "install") || !strcmp(cmd, "upgrade") || !strcmp(cmd, "remove") || !strcmp(cmd, "rollback");
    if (level && strcmp(cmd, "install") && strcmp(cmd, "show") && (strcmp(cmd, "upgrade") || all)) {
        printf("apkg %s: --testing and --experimental go only with install, upgrade <id> and show.\n", cmd);
        return 5;
    }
    if (only && ((strcmp(cmd, "search") && strcmp(cmd, "list")) || (strcmp(only, "stable") && strcmp(only, "testing") &&
                 strcmp(only, "experimental") && strcmp(only, "unknown")))) {
        printf("apkg %s: --maturity goes with search and list, and takes stable, testing, experimental or unknown\n", cmd);
        return 5;
    }
    apkg_client_maturity(level);
    ak_maturity_show(level);
    view_only_maturity(only);
    /* --all stands for every name, so it goes with no name and only where it
       means something. Checked before anything reads or changes the drawer. */
    if (all && ((strcmp(cmd, "outdated") && strcmp(cmd, "upgrade")) || arg)) {
        printf("apkg %s: --all goes only with outdated and upgrade, and without a name.\n", cmd);
        return 5;
    }
    if (nrest && (!strcmp(cmd, "list") || !strcmp(cmd, "update") || !strcmp(cmd, "doctor") || !strcmp(cmd, "unlock") ||
                  !strcmp(cmd, "import"))) {
        printf("apkg %s: it takes no name; see apkg --help\n", cmd);
        return 5;
    }
    if (nrest > 1 && strcmp(cmd, "run") && strcmp(cmd, "assert-hash") && strcmp(cmd, "sources")) {
        printf("apkg %s: one name at a time\n", cmd);
        return 5;
    }
    if (!arg && !(all && !strcmp(cmd, "upgrade")) &&
        (changing || !strcmp(cmd, "show") || !strcmp(cmd, "download") || !strcmp(cmd, "extract") || !strcmp(cmd, "info") || !strcmp(cmd, "verify") || !strcmp(cmd, "requires") ||
         !strcmp(cmd, "open") || !strcmp(cmd, "run"))) {
        printf("apkg %s: which %s?\n", cmd, strcmp(cmd, "run") ? "package" : "application");
        return 5;
    }
    if (dry && (!strcmp(cmd, "import") || (nrest && !strcmp(cmd, "sources")))) {
        printf("apkg %s: --dry-run is not supported\n", cmd);
        return 5;
    }
    if (dry && !strcmp(cmd, "update")) {
        printf("apkg update: --dry-run is not supported; update changes no installed packages\n");
        return 5;
    }

    if (!strcmp(cmd, "assert-hash")) {
        /* A test passes when the end state is what was expected, not when it
           produced a report. This is how the harness checks that a file it
           had no right to touch is still byte-for-byte what it was. */
        char got[65];
        if (!arg || !arg2) { printf("FAIL assert-hash: need <file> <sha256>\n"); return 5; }
        if (sha256_file(arg, got) != 0) {
            printf("FAIL assert-hash %s: cannot read it\n", arg);
            return 10;
        }
        if (strcmp(got, arg2) != 0) {
            printf("FAIL assert-hash %s\n  want %s\n  got  %s\n", arg, arg2, got);
            return 10;
        }
        printf("PASS assert-hash %s\n", arg);
        return 0;
    }

    if (!strcmp(cmd, "import")) return import_command(root, later);
    if (!strcmp(cmd, "sources")) return sources_command(root, rest, nrest, json);
    if ((i = own_rollback(cmd, arg, root, dry)) >= 0) return i;

    /* A drawer given by path needs no package root: the description travels
       with the drawer (RFC 0002), so an application unpacked by hand starts
       the same way. */
    if (!strcmp(cmd, "run") && arg && strpbrk(arg, ":/")) {
        int rc = 0;
        snprintf(doing, sizeof doing, "start %s", arg);
        doing_id = arg;
        st = run_app(NULL, arg, rest + 1, nrest - 1, check, json, &e, &rc);
        if (st != PKG_OK) { show(&e); return 10; }
        return rc;
    }

    if (!strcmp(cmd, "unlock")) {
        st = pkg_unlock(root, &e);
        if (st != PKG_OK) { show(&e); return 10; }
        printf("lock cleared. Make sure no other apkg or PkgManager is running.\n");
        return 0;
    }

    if (!dry && changing && !index) {
        /* 0.8's applications are imported for a change, not for the answer
           that there is nothing to change. */
        int needed = 1;
        pkg_ctx *look = NULL;
        pkg_err le;
        memset(&le, 0, sizeof le);
        if (ak_day_legacy(root) && (arg || all) && !(arg && !strcmp(arg, "arospkg"))
            && pkg_open(root, PKG_OPEN_READ, &look, &le) == PKG_OK) {
            needed = view_would_change(look, index, cmd, all ? NULL : arg);
            pkg_close(look);
        }
        if (needed && (i = before_change(root, cmd, json))) return i;
    }
    if (!strcmp(cmd, "update")) {
        /* While 0.8 manages the drawer this renews its catalogue and leaves
           its applications to it. */
        if (!ak_day_legacy(root) && (i = before_change(root, cmd, json))) return i;
    }
    {
        pkg_mode mode = PKG_OPEN_WRITE;
        if (!strcmp(cmd, "list") || !strcmp(cmd, "info") || !strcmp(cmd, "show") ||
            !strcmp(cmd, "search") || !strcmp(cmd, "requires") ||
            !strcmp(cmd, "verify") || !strcmp(cmd, "open") || !strcmp(cmd, "outdated") ||
            !strcmp(cmd, "recent") || !strcmp(cmd, "download") || !strcmp(cmd, "extract") ||
            !strcmp(cmd, "run") ||
            dry) mode = PKG_OPEN_READ;   /* a dry run never recovers */
        else if (!strcmp(cmd, "doctor")) mode = retry ? PKG_OPEN_DOCTOR : PKG_OPEN_READ;
        view_installed_only = !index && ((!strcmp(cmd, "list") && !json) || !strcmp(cmd, "verify") || !strcmp(cmd, "doctor") ||
                                         !strcmp(cmd, "open") || !strcmp(cmd, "run") || !strcmp(cmd, "remove"));
        st = pkg_open(root, mode, &c, &e);
        if (st == PKG_OK && view_unreadable(c) && strcmp(cmd, "doctor")) {
            char todo[PKG_MAXPATH + 40];
            cmd_hint(todo, sizeof todo, root, "doctor --retry");
            st = pkg_fail(&e, PKG_E_UNRESOLVED_TXN, "an operation in this drawer was interrupted", "", root);
            snprintf(e.detail, sizeof e.detail, "Finish it first: %s", todo);
            pkg_close(c);
            c = NULL;
        }
    }
    if (st != PKG_OK) {
        if (json) json_error(&e); else show(&e);
        /* Report before leaving. A run that could not even open the root --
           a held lock, a stale lock, recovery that stopped short -- is
           precisely the one a test needs recorded; the first stabilisation
           run lost b1.json this way and the gap was only visible because a
           report was missing from a directory listing. */
        write_report(report, run_id, machine, cmd, arg, root, stop, st, &e);
        return 10;
    }

    /* Always: the callback is also where Ctrl-C is seen. Whether it prints
       is decided as before. */
    show_progress_lines = !json && (show_progress || cancel_at || pr_wants_progress());
    pkg_set_progress(c, cli_progress, NULL);
    view_ask(c, more_changes, NULL);
    if (changing && own_program(c, cmd, root, arg ? arg : "")) { pkg_close(c); return 10; }

    {
        int r = 0, u = 0, pending;
        pkg_recovery_counts(c, &r, &u);
        /* Never mixed into JSON: outdated --json carries the pending count. */
        if (json) r = 0;
        if (r) printf("recovered %d interrupted transaction(s)\n", r);
        if (!json && *pkg_replacements_finished(c))
            printf("finished an interrupted replacement: %s\n", pkg_replacements_finished(c));
        pending = json ? 0 : pkg_pending_txns(c);
        if (pending)
            printf("WARNING: %d interrupted operation(s). The results below may change\n"
                   "         when the next operation recovers them.\n", pending);
    }

    if (!strcmp(cmd, "install") && arg && !index && !strcmp(view_state(c, arg), "included")) {
        if (json) printf("{ \"ok\": true, \"id\": \"%s\", \"state\": \"included\" }\n", arg);
        else printf("Nothing to install: %s is running, and the catalogue has no newer version.\n", VERSION);
        pkg_close(c);
        return 0;
    }
    if (!strcmp(cmd, "list") && (json || only)) {
        pkg_entries es;
        st = pkg_installed(c, index, &es, &e);
        if (st == PKG_OK) {
            view_keep_maturity(&es);
            if (json) print_rows(c, &es, 0);
            else for (i = 0; i < es.n; i++) puts(es.v[i].id);
        }
        pkg_entries_free(&es);
    } else if (!strcmp(cmd, "list")) {
        char *out = NULL;
        st = pkg_list(c, &out, &e);
        if (st == PKG_OK && out) fputs(out, stdout);
        if (st == PKG_OK && !say_away(c) && !(out && *out)) printf("nothing installed\n");
        free(out);
    } else if (!strcmp(cmd, "show")) {
        if (!arg) { printf("apkg show: which package?\n"); pkg_close(c); return 5; }
        {
            const ak_archive *a = index ? NULL : view_archive(c, arg);
            if (a) { show_archive(c, a); st = PKG_OK; }
            else st = show_package(c, index, arg, &e);
            if (st == PKG_OK && !a && !index && !view_from_archives(c, arg) && view_archive_known(c, arg))
                printf("\nAROS Archives has an archive of this name too: apkg show " ARCHIVES_PREFIX "%s\n", arg);
        }
    } else if (!strcmp(cmd, "download") || !strcmp(cmd, "extract")) {
        char path[AK_PATH], sha[65];
        int unpack = *cmd == 'e';
        snprintf(doing, sizeof doing, "%s %.60s", cmd, arg);
        doing_id = arg;
        st = view_archive_get(c, arg, unpack, view_to ? view_to : "", path, sizeof path, sha, NULL, &e);
        if (st == PKG_OK) {
            printf("%s %s\n", unpack ? "Extracted to" : "Downloaded", path);
            printf("SHA-256 %s (calculated from the download). The archive is not signed and its author cannot be "
                   "verified.\n", sha);
        }
    } else if (!strcmp(cmd, "info")) {
        char *out = NULL;
        if (!arg) { printf("apkg info: which package?\n"); pkg_close(c); return 5; }
        st = pkg_info(c, arg, &out, &e);
        if (st == PKG_OK) fputs(out, stdout);
        free(out);
    } else if (!strcmp(cmd, "update")) {
        snprintf(doing, sizeof doing, "update the package catalogue");
        cancel_noun = "Catalogue update";
        if (!json) pr_heading("Updating the package catalogue");
        st = refresh(c, root, index_url, json, &e);
        if (st == PKG_OK) refresh_places(c, root);
        if (st == PKG_OK && !json) {
            pkg_entries es; int hidden = 0; pkg_err e2; char line[120];
            memset(&e2, 0, sizeof e2);
            putchar('\n');
            pr_word(PR_GREEN, "Updated");
            if (pkg_query(c, index, NULL, &es, &hidden, &e2) == PKG_OK) {
                printf(" the package catalogue: %d packages for this system\n", es.n);
                if (hidden) {
                    snprintf(line, sizeof line, "%d more are for other systems (apkg --all-abi search)", hidden);
                    pr_text(line, 2);
                }
                pkg_entries_free(&es);
            } else printf(" the package catalogue\n");
            {
                /* What the new catalogue means for what is installed: the
                   same count `apkg outdated` lists. */
                pkg_updates u; pkg_err e3; memset(&e3, 0, sizeof e3);
                if (pkg_updates_get(c, index, 1, &u, &e3) == PKG_OK) { updates_summary(c, &u, root); pkg_updates_free(&u); }
            }
            news_summary(c, index, root);
            if (view_legacy(c)) {
                char hint[PKG_MAXPATH + 40];
                cmd_hint(hint, sizeof hint, root, "import");
                snprintf(line, sizeof line, "The applications here are managed by arospkg 0.8. To import them: %.60s", hint);
                pr_text(line, 0);
            }
        }
    } else if (!strcmp(cmd, "recent")) {
        pkg_recent_opts o; int rc;
        memset(&o, 0, sizeof o);
        if (arg || limit < -1 || (days != -1 && days < 1) || (since && !news_date_ok(since))
            || (since && days != -1) || (last_update && (since || days != -1 || builds || added_only))) {
            printf("apkg recent: [--limit N] [--days N | --since YYYY-MM-DD] [--builds] [--added] [--json],\n"
                   "             or --since-last-update [--limit N] [--json]\n");
            pkg_close(c);
            return 5;
        }
        o.limit = limit >= 0 ? limit : 10;
        o.builds = builds;
        o.versions = !added_only;
        if (since) snprintf(o.since, sizeof o.since, "%s", since);
        else if (days > 0) pkg_days_ago(days - 1, o.since);
        rc = recent(c, index, root, &o, last_update, limit > 0 ? limit : 0, json);
        pkg_close(c);
        return rc;
    } else if (!strcmp(cmd, "outdated")) {
        int rc;
        if (arg) { printf("apkg outdated: it takes no package; it lists all of them\n"); pkg_close(c); return 5; }
        rc = outdated(c, index, root, all, json);
        pkg_close(c);
        return rc;
    } else if (!strcmp(cmd, "upgrade") && all && !arg) {
        int failed = 0, stopped = 0, done;
        shown = 1;      /* each package's error was shown as it happened */
        if (dry) {
            /* The plan of each, from the same dry run `apkg --dry-run upgrade <id>` prints. */
            pkg_updates u; int k, any = 0;
            st = pkg_updates_get(c, index, 1, &u, &e);
            if (st == PKG_OK) {
                for (k = 0; k < u.n; k++) {
                    char *out = NULL; pkg_err e4; memset(&e4, 0, sizeof e4);
                    if (u.rows[k].state == PKG_UPD_CONFIRM) {
                        printf("%s %s -> %s: %s; asked about separately\n", u.rows[k].id, u.rows[k].installed_version,
                               u.rows[k].available_version, u.rows[k].why);
                        any = 1;
                    }
                    if (u.rows[k].state != PKG_UPD_AVAILABLE) continue;
                    any = 1;
                    if (pkg_dry_run(c, index, "upgrade", u.rows[k].id, fetch, &out, &e4) == PKG_OK) fputs(out, stdout);
                    else { show(&e4); failed++; st = e4.status; e = e4; }
                    free(out);
                }
                if (!any) printf("nothing can be upgraded now\n");
                pkg_updates_free(&u);
            } else show(&e);
            group_rc = st != PKG_OK || failed ? 10 : 0;
        } else {
            /* Falls through to the common end, for the late Ctrl-C notice
               and --report; the status is the last failure, if any. */
            done = upgrade_all(c, index, root, stop, &failed, &stopped, &st);
            if (st == PKG_OK && stopped) st = PKG_E_CANCELLED;
            group_rc = done < 0 || failed || stopped ? 10 : 0;
        }
    } else if (!strcmp(cmd, "search") && json) {
        pkg_entries es; int hidden = 0;
        st = view_search(c, index, arg, &es, &hidden, &e);
        if (st == PKG_OK) print_rows(c, &es, hidden);
        pkg_entries_free(&es);
    } else if (!strcmp(cmd, "search") && pr_rich()) {
        pkg_entries es; int hidden = 0;
        st = view_search(c, index, arg, &es, &hidden, &e);
        if (st == PKG_OK) search_table(&es, hidden);
        pkg_entries_free(&es);
    } else if (!strcmp(cmd, "search")) {
        char *out = NULL;
        st = pkg_search(c, index, arg, &out, &e);
        if (st == PKG_OK) fputs(out, stdout);
        free(out);
    } else if (dry && (!strcmp(cmd, "install") || !strcmp(cmd, "remove") ||
                       !strcmp(cmd, "upgrade") || !strcmp(cmd, "rollback"))) {
        char *out = NULL;
        if (!arg) { printf("apkg %s: which package?\n", cmd); pkg_close(c); return 5; }
        if (!strcmp(cmd, "install") && !index && view_archive(c, arg)) {
            const ak_archive *a = view_archive(c, arg);
            char l[600];
            snprintf(l, sizeof l, "Would download %s (%llu KB) from %s and install it in its own drawer. The archive "
                                  "is checked after the download. To inspect it first: apkg extract %.80s", a->file,
                     (unsigned long long)(a->size + 1023) / 1024, APKG_ARCHIVES_NAME, arg);
            if (json) printf("{ \"ok\": false, \"refusal\": \"an archive is known only after its download\" }\n");
            else pr_text(l, 0);
            pkg_close(c);
            return json ? 10 : 0;
        }
        if (!strcmp(cmd, "install")) {
            /* The relations plan, as install would make it; then the files
               of the package itself. */
            pkg_install_plan *pl = (pkg_install_plan *)calloc(1, sizeof *pl);
            if (pl && pkg_plan_install(c, index, arg, pl, &e) == PKG_OK) {
                if (json) {
                    char *js = pkg_install_plan_json(pl);
                    if (js) fputs(js, stdout);
                    free(js);
                    rc_dry = pl->ok ? 0 : 10;
                    free(pl); pkg_close(c); return rc_dry;
                }
                if (!pl->ok) { pr_text(pl->why, 0); free(pl); pkg_close(c); return 10; }
                {
                    const char *why, *place = view_destination(c, &why);
                    char l[PKG_MAXPATH + 200];
                    if (place) { snprintf(l, sizeof l, "Into %s, %s.", place, why); pr_text(l, 0); }
                }
                if (pl->extra) print_plan(pl);
            }
            free(pl);
        }
        st = pkg_dry_run(c, index, cmd, arg, fetch, &out, &e);
        if (st == PKG_OK) fputs(out, stdout);
        free(out);
    } else if (!strcmp(cmd, "verify")) {
        pkg_verify_result v; char *listing = NULL;
        if (!arg) { printf("apkg verify: which package?\n"); pkg_close(c); return 5; }
        st = pkg_verify(c, arg, &v, &listing, &e);
        if (st == PKG_OK) {
            if (json)
                printf("{ \"id\": \"%s\", \"ok\": %d, \"changed\": %d, \"missing\": %d, \"unknown\": %d, \"icon\": \"%s\" }\n",
                       arg, v.ok, v.changed, v.missing, v.unknown, v.icon);
            else {
                printf("%s: %d as installed, %d changed locally, %d missing, %d not the package's; drawer icon %s\n",
                       arg, v.ok, v.changed, v.missing, v.unknown, v.icon);
                if (listing && *listing) fputs(listing, stdout);
            }
        }
        free(listing);
    } else if (!strcmp(cmd, "requires")) {
        char out[2048];
        if (!arg) { printf("apkg requires: which package?\n"); pkg_close(c); return 5; }
        st = pkg_requirements(c, index, arg, out, sizeof out, &e);
        if (st == PKG_OK) printf("%s\n", out[0] ? out : "no system requirements");
    } else if (!strcmp(cmd, "doctor")) {
        char *out = NULL;
        st = pkg_doctor(c, &out, &e);
        if (st == PKG_OK) fputs(out, stdout);
        free(out);
    } else if (!strcmp(cmd, "install") && !index && (view_archive(c, arg) || !strncmp(arg, ARCHIVES_PREFIX, sizeof ARCHIVES_PREFIX - 1))) {
        const ak_archive *a = view_archive(c, arg);
        char name[ARCHIVES_ID + 12], l[600];
        snprintf(doing, sizeof doing, "install %.60s", arg);
        snprintf(name, sizeof name, "%s", a ? a->id : arg + sizeof ARCHIVES_PREFIX - 1);
        doing_id = name;
        cancel_noun = "Installation";
        if (a && !json) {
            /* The decision is the user's, on what is known. */
            snprintf(l, sizeof l, "From %s: %s, %llu KB. It is not signed.", APKG_ARCHIVES_NAME, a->file,
                     (unsigned long long)(a->size + 1023) / 1024);
            heading2("Installing", name, "");
            pr_text(l, 0);
        }
        if (a && !assume_yes && json) { printf("{ \"ok\": false, \"refusal\": \"it is not signed; --yes installs it\" }\n"); pkg_close(c); return 5; }
        if (a && !archive_confirmed("Install")) { pkg_close(c); return 5; }
        st = view_archive_install(c, arg, &e);
        pr_end_line();
        if (st == PKG_OK && remember) (void)place_ruled("app", name, view_to);
        if (json) {
            if (st == PKG_OK) printf("{ \"ok\": true, \"id\": \"%s\", \"source\": \"" APKG_ARCHIVES_NAME "\" }\n", name);
            else json_error(&e);
            pkg_close(c);
            return st == PKG_OK ? 0 : 10;
        }
        if (st == PKG_OK) print_installed(c, index, name, "Installed");
        if (st == PKG_OK) archive_start_hint(c, name);
    } else if (!strcmp(cmd, "install")) {
        char v[80];
        if (!arg) { printf("apkg install: which package?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "install %s", arg);
        doing_id = arg;
        cancel_noun = "Installation";
        {
            /* A release its author does not call Stable is somebody's
               decision, not what a name happens to stand for. */
            pkg_details *d = (pkg_details *)calloc(1, sizeof *d);
            char hint[PKG_MAXPATH + 80], words[PKG_MAXID + 24];
            pkg_err none; memset(&none, 0, sizeof none);
            if (d && !index && pkg_details_get(c, NULL, arg, d, &none) == PKG_OK && !d->e.installed
                && ((level < APKG_LEVEL_TESTING && !strcmp(d->e.maturity, "testing"))
                    || (level < APKG_LEVEL_EXPERIMENTAL && !strcmp(d->e.maturity, "experimental")))) {
                snprintf(e.summary, sizeof e.summary, "%s %s is %s", arg, d->e.version,
                         !strcmp(d->e.maturity, "testing") ? "a Testing release" : "an Experimental release");
                snprintf(words, sizeof words, "install --%s %s", d->e.maturity, arg);
                cmd_hint(hint, sizeof hint, root, words);
                snprintf(e.detail, sizeof e.detail, "No Stable release is available. To install this one: %s", hint);
                e.status = PKG_E_REQUIRES;
                free(d);
                if (json) json_error(&e); else show(&e);
                pkg_close(c);
                return 10;
            }
            free(d);
        }
        {
            /* The plan first: what it needs, what it replaces, what it
               refuses. Only a plan beyond the package itself is asked about. */
            pkg_install_plan *pl = (pkg_install_plan *)calloc(1, sizeof *pl);
            int i;
            if (!pl) { printf("out of memory\n"); pkg_close(c); return 10; }
            st = pkg_plan_install(c, index, arg, pl, &e);
            if (st == PKG_OK && !pl->ok) {
                e.status = st = pl->status ? pl->status : PKG_E_REQUIRES;
                snprintf(e.summary, sizeof e.summary, "cannot install it");
                snprintf(e.detail, sizeof e.detail, "%s", pl->why);
                snprintf(e.subject, sizeof e.subject, "%s", arg);
            }
            if (st == PKG_OK && json) {
                char *js;
                if (pl->extra && !assume_yes) {
                    js = pkg_install_plan_json(pl); if (js) fputs(js, stdout); free(js);
                    free(pl); pkg_close(c); return 5;
                }
                st = pkg_install_plan_run(c, index, pl, stop, &e);
                js = pkg_install_plan_json(pl); if (js) fputs(js, stdout); free(js);
                free(pl); pkg_close(c);
                return st == PKG_OK ? 0 : 10;
            }
            {
                const char *why, *place = st == PKG_OK ? view_destination(c, &why) : NULL;
                char l[PKG_MAXPATH + 200];
                if (place) { snprintf(l, sizeof l, "Into %s, %s.", place, why); pr_text(l, 0); }
            }
            if (st == PKG_OK && (pl->extra || pl->ops[0].kind == PKG_OP_MARK_EXPLICIT)) print_plan(pl);
            if (st == PKG_OK && pl->extra && !plan_confirmed()) { free(pl); pkg_close(c); return 5; }
            if (st == PKG_OK) {
                offered(c, index, arg, v, sizeof v, 0);
                /* With a plan shown, its steps say what is installed; the
                   progress lines name each package. */
                if (pl->ops[0].kind != PKG_OP_MARK_EXPLICIT && !pl->extra) heading2("Installing", arg, v);
                st = pkg_install_plan_run(c, index, pl, stop, &e);
                pr_end_line();
                if (st == PKG_OK && remember) (void)place_ruled("app", arg, view_to);
                if (st == PKG_OK) {
                    for (i = 0; i < pl->nops; i++) {
                        const pkg_plan_op *o = &pl->ops[i];
                        if (o->kind == PKG_OP_DEPENDENCY) print_installed(c, index, o->id, "Installed (needed)");
                        else if (o->kind == PKG_OP_MARK_EXPLICIT)
                            { char l[200]; snprintf(l, sizeof l, "%s was installed as a dependency; it is now recorded as installed by you.", o->id); pr_text(l, 0); }
                    }
                    if (pl->ops[pl->nops - 1].kind != PKG_OP_MARK_EXPLICIT || pl->nops > 1)
                        for (i = 0; i < pl->nops; i++) if (pl->ops[i].kind == PKG_OP_INSTALL) print_installed(c, index, arg, "Installed");
                    for (i = 0; i < pl->nops; i++)
                        if (pl->ops[i].kind == PKG_OP_REMOVE_REPLACED) {
                            char l[400], d[PKG_MAXPATH]; pkg_removal rm;
                            int last = 1, k2;
                            for (k2 = i + 1; k2 < pl->nops; k2++) if (pl->ops[k2].kind == PKG_OP_REMOVE_REPLACED) last = 0;
                            /* Only the last removal's record is kept; for the
                               others, where their files would be. */
                            pkg_last_removal(c, &rm);
                            snprintf(d, sizeof d, "%s", last ? rm.dir : "");
                            snprintf(l, sizeof l, "Removed %s, which %s replaces. Files you changed or added in it "
                                     "stay in its drawer%s%s.", pl->ops[i].id, arg, d[0] ? ": " : "", d);
                            pr_text(l, 0);
                        }
                } else if (pl->extra) print_plan_result(pl);
            }
            free(pl);
        }
    } else if (!strcmp(cmd, "remove")) {
        char v[80];
        pkg_removal rm;
        if (!arg) { printf("apkg remove: which package?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "remove %s", arg);
        doing_id = arg;
        cancel_noun = "Removal";
        offered(c, index, arg, v, sizeof v, 1);
        heading2("Removing", arg, v);
        st = pkg_remove(c, arg, stop, &e);
        pr_end_line();
        if (st == PKG_OK) {
            int i;
            char line[PKG_MAXPATH + 120];
            pkg_last_removal(c, &rm);
            putchar('\n');
            pr_word(PR_GREEN, "Removed"); printf(" %s%s%s\n", arg, *v ? " " : "", v);
            /* What is still there is said as such: a user who reads only
               "Removed" would think it gone. */
            /* What is still there, file by file with the reason: what the
               user changed, and what apkg never installed. Only names apkg
               knows are listed; a longer list says how many more. */
            if (rm.kept || rm.others) {
                snprintf(line, sizeof line, "Kept files in %s:", rm.dir[0] ? rm.dir : "the drawer");
                pr_text(line, 2);
                for (i = 0; i < rm.named; i++) {
                    snprintf(line, sizeof line, "%s (you changed it)", rm.names[i]);
                    pr_text(line, 4);
                }
                if (rm.kept > rm.named) {
                    snprintf(line, sizeof line, "and %d more you changed", rm.kept - rm.named);
                    pr_text(line, 4);
                }
                for (i = 0; i < rm.others_named; i++) {
                    snprintf(line, sizeof line, "%s (not installed by apkg)", rm.other_names[i]);
                    pr_text(line, 4);
                }
                if (rm.others > rm.others_named) {
                    snprintf(line, sizeof line, "and %d more not installed by apkg", rm.others - rm.others_named);
                    pr_text(line, 4);
                }
            } else if (rm.in_use && rm.moved_to[0]) {
                snprintf(line, sizeof line, "The empty drawer is in use, so it was moved to %s. A later install, "
                                            "upgrade or removal deletes it.", rm.moved_to);
                pr_text(line, 2);
            } else if (rm.in_use) {
                snprintf(line, sizeof line, "The drawer %s is in use and was kept. Delete it after quitting the "
                                            "program that uses it, or after a restart.", rm.dir);
                pr_text(line, 2);
            } else if (rm.dir[0]) {
                snprintf(line, sizeof line, "The drawer %s was kept; it is not empty.", rm.dir);
                pr_text(line, 2);
            }
            if (rm.icon[0]) {
                snprintf(line, sizeof line, "Kept the drawer icon %s: it was changed after installation", rm.icon);
                pr_text(line, 2);
            }
        }
    } else if (!strcmp(cmd, "upgrade")) {
        if (!arg) { printf("apkg upgrade: which package?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "upgrade %s", arg);
        doing_id = arg;
        cancel_noun = "Upgrade";
        st = pkg_upgrade(c, index, arg, stop, &e);
        pr_end_line();
        if (st == PKG_OK) print_installed(c, index, arg, "Upgraded");
    } else if (!strcmp(cmd, "rollback")) {
        if (!arg) { printf("apkg rollback: which package?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "roll back %s", arg);
        doing_id = arg;
        cancel_noun = "Rollback";
        st = pkg_rollback(c, arg, stop, &e);
        pr_end_line();
        if (st == PKG_OK) print_installed(c, index, arg, "Rolled back");
    } else if (!strcmp(cmd, "open")) {
        char where[PKG_MAXPATH];
        if (!arg) { printf("apkg open: which package?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "open %s", arg);
        doing_id = arg;
        cancel_noun = "Opening";
        st = pkg_open_folder(c, arg, where, sizeof where, &e);
        if (st == PKG_OK) printf("Opened %s\n", where);
    } else if (!strcmp(cmd, "run")) {
        if (!arg) { printf("apkg run: which application?\n"); pkg_close(c); return 5; }
        snprintf(doing, sizeof doing, "start %s", arg);
        doing_id = arg;
        st = run_app(c, arg, rest + 1, nrest - 1, check, json, &e, &group_rc);
        if (st != PKG_OK) group_rc = -1;
    } else {
        printf("apkg: unknown command '%s'\n", cmd);
        pkg_close(c);
        return 5;
    }

    if (declined && st == PKG_E_CANCELLED && group_rc < 0) group_rc = 5;    /* said when it was asked */
    else if (st != PKG_OK && !shown) { if (json) json_error(&e); else show(&e); }
    if (stop_requested_late)
        pr_text("Ctrl-C was received while files were being changed, so the operation was completed.", 0);

    write_report(report, run_id, machine, cmd, arg, root, stop, st, &e);

    if (expect >= 0) {
        if ((int)st == expect) {
            printf("PASS %s: %s as expected\n", run_id ? run_id : cmd, pkg_strstatus(st));
        } else {
            printf("FAIL %s: expected %s, got %s\n", run_id ? run_id : cmd,
                   pkg_strstatus((pkg_status)expect), pkg_strstatus(st));
            pkg_close(c);
            return 20;
        }
    }

    pkg_close(c);
    if (group_rc >= 0) return group_rc;
    return st == PKG_OK ? 0 : 10;
}


/* Several names are several commands: one that fails does not keep the
   others from being done. */
int apkg_classic_main(int argc, char **argv)
{
    int first = 0, names = 0, rc = 0, json = 0, bad = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') {
            json |= !strcmp(argv[i], "--json") || !strcmp(argv[i], "--report") || !strcmp(argv[i], "--expect");
            bad |= !strcmp(argv[i], "--all");
            if (takes_word(argv[i])) i++;
        } else if (!first) {
            first = i;
            if (strcmp(argv[i], "install") && strcmp(argv[i], "upgrade") && strcmp(argv[i], "remove")) break;
        } else names++;
    }
    if (names > 1 && !json && !bad) {
        char **line = malloc(sizeof *line * (size_t)(argc + 1));
        if (!line) { printf("apkg: out of memory\n"); return 10; }
        for (int k = 0; k < names; k++) {
            int n = 0, seen = 0;
            for (int i = 0; i < argc; i++) {
                int name = i > first && argv[i][0] != '-';
                if (!name || seen++ == k) line[n++] = argv[i];
                if (i && takes_word(argv[i]) && i + 1 < argc) line[n++] = argv[++i];
            }
            line[n] = NULL;
            if (k) putchar('\n');
            int one_rc = one(n, line);
            if (one_rc) rc = one_rc;
            if (stop_group) break;
            doing[0] = 0; doing_id = NULL; declined = 0;
        }
        free(line);
    } else rc = one(argc, argv);
    /* mainline AROS before 2026-09-24 lost what was still in this buffer. */
    fflush(stdout);
    return rc;
}
