/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#define _POSIX_C_SOURCE 200809L
#ifdef __AROS__
/* Request alloca before stdlib.h for the DOS inline varargs in progress.h. */
#define __AROS_ENABLE_ALLOCA__
#include <alloca.h>
#endif
#include "apkg_release.h"
#ifdef APKG_RELEASE_UPDATE
#include "selfupdate.h"
#include "present.h"
/* What an update reads to tell this file's version without running it. */
static const char version_tag[] __attribute__((used)) = "$VER: apkg " APKG_RELEASE " (30.12.2026)";
#endif
#include "apkg_client.h"
#include "classic.h"
#include "internal.h"
#include "pkg_fs.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __AROS__
#include <aros/debug.h>
#endif
static int confirm(void *user, const apkg_plan *plan, const char *text) {
    const char *expected = user;
    char digest[65];
    ak_tohex(apkg_plan_get(plan)->plan_digest.bytes, 32, digest);
    puts(text);
    if (expected && !strcmp(expected, digest))
        return 1;
    fprintf(stderr, "Confirmation required. Repeat the command with --confirm %s\n",
            digest);
    return 0;
}
/* setup without --yes: the plans it would apply, and nothing else. */
static int setup_preview(void *user, const apkg_plan *plan, const char *text) {
    (void)user;
    (void)plan;
    puts(text);
    fprintf(stderr, "Confirmation required. Repeat the command with --yes.\n");
    return 0;
}
static int json_preview(void *user, const apkg_plan *plan,
                        const char *presentation) {
    (void)user;
    (void)presentation;
    apkg_bytes bytes = apkg_plan_get(plan)->canonical;
    fwrite(bytes.data, 1, bytes.size, stdout);
    putchar('\n');
    return 0;
}
static void report_error(apkg_error *error) {
    if (error) {
        const apkg_error_view *e = apkg_error_get(error);
        fprintf(stderr, "%.*s: %.*s\n", (int)e->message.size,
                e->message.data ? e->message.data : "", (int)e->subject.size,
                e->subject.data ? e->subject.data : "");
    }
}
static const char *authoring_reason(apkg_status code) {
    switch (code) {
    case APKG_INVALID:
        return "the arguments, the key file or the JSON object are not in the expected form";
    case APKG_UNSUPPORTED:
        return "the object has a field, a value or a version this apkg does not accept";
    case APKG_IO:
        return "a file cannot be read, or is larger than the 16 MiB one signed object may be";
    case APKG_NOMEM:
        return "there is not enough memory";
    case APKG_INTEGRITY:
        return "a listed SHA-256 does not match its content";
    case APKG_TARGET:
        return "a program is for another processor than the package";
    case APKG_LIMIT:
        return "the object is larger than apkg reads";
    default:
        return "the object was refused";
    }
}
static void report(apkg_status code, apkg_result *result, apkg_error *error) {
    report_error(error);
    printf("status=%d outcome=%d\n", (int)code,
           result ? (int)apkg_result_get(result)->outcome : APKG_UNCHANGED);
    if (result && apkg_result_get(result)->record.size)
        printf("record=%.*s\n", (int)apkg_result_get(result)->record.size,
               apkg_result_get(result)->record.data);
}
#include "progress.h"
static const apkg_observer *watching; /* --progress, or NULL */
static int approve_all(void *user, const apkg_plan *plan, const char *text);
/* system-boot --progress: one line on stderr for every 5 percent of the
 * files placed or recovered. Only the observer prints; the placement and
 * its results are the same with or without it. */
typedef struct {
    apkg_phase phase;
    uint64_t total, step;
} boot_shown;
static apkg_event_action boot_progress_event(void *user, const apkg_event *ev) {
    boot_shown *p = user;
    if (ev->kind != APKG_EVENT_PROGRESS || ev->total.state != APKG_KNOWN ||
        !ev->total.value || ev->unit.size != 5 ||
        memcmp(ev->unit.data, "files", 5))
        return APKG_CONTINUE;
    uint64_t step = ev->completed >= ev->total.value
                        ? 20
                        : ev->completed / (ev->total.value / 20 + 1);
    if (ev->phase != p->phase || ev->total.value != p->total ||
        step < p->step) {
        p->phase = ev->phase;
        p->total = ev->total.value;
        p->step = 0;
        if (!ev->completed)
            return APKG_CONTINUE;
    }
    if (step == p->step && ev->completed)
        return APKG_CONTINUE;
    p->step = step;
    fprintf(stderr, "%s files: %llu of %llu\n",
            ev->phase == APKG_PHASE_RECOVER ? "Recovering" : "Placing",
            (unsigned long long)ev->completed,
            (unsigned long long)ev->total.value);
    fflush(stderr);
    return APKG_CONTINUE;
}
static apkg_status request(apkg_client_action action, const char *root,
                           const char *argument, const char *pool,
                           int recommendations, int takeover,
                           const char *confirmation, apkg_result **result,
                           apkg_error **error) {
    apkg_client_request r = {0};
    r.contract_version = APKG_CONTRACT_VERSION;
    r.struct_size = sizeof r;
    r.action = action;
    r.root = root;
    r.argument = argument;
    r.pool = pool;
    r.recommendations = recommendations;
    r.system_takeover = takeover;
    r.confirm = confirm;
    r.user = (void *)confirmation;
    return apkg_client_request_apply(&r, result, error);
}
static int approve_all(void *user, const apkg_plan *plan, const char *text) {
    (void)user;
    (void)plan;
    puts(text);
    return 1;
}
/* verify|repair ROOT --all: the names come from the root's committed state. */
static apkg_status all_packages(const char *root, int verify, int strict,
                                apkg_error **error) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    char **names = NULL;
    uint64_t count = 0, done = 0, failed = 0;
    apkg_status code;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.root.data = root;
    o.root.size = strlen(root);
    o.mode = APKG_READ;
    code = apkg_open(&o, &c, error);
    if (!code)
        code = apkg_snapshot_read(c, &s, error);
    if (!code) {
        count = apkg_snapshot_installed_count(s);
        names = calloc(count ? count : 1, sizeof *names);
        if (!names)
            code = APKG_NOMEM;
        for (uint64_t i = 0; i < count && !code; i++) {
            const apkg_installed_view *v = NULL;
            code = apkg_snapshot_installed_at(s, i, &v, error);
            if (!code && !(names[i] = ak_copy(v->name.value.data, v->name.value.size)))
                code = APKG_NOMEM;
        }
    }
    apkg_snapshot_free(s);
    apkg_close(c);
    for (uint64_t i = 0; i < count && !code; i++) {
        if (verify) {
            char *text = NULL;
            apkg_verify_summary sum;
            code = apkg_client_verify_summary(root, names[i], NULL, &text, &sum, error);
            if (!code) {
                puts(text);
                if (strict && (sum.changed || sum.missing))
                    ++failed;
            }
            apkg_client_text_free(text);
        } else {
            apkg_result *r = NULL;
            printf("repair %s\n", names[i]);
            code = apkg_client_apply(APKG_CLIENT_REPAIR, root, names[i], NULL,
                                     approve_all, NULL, NULL, &r, error);
            apkg_result_free(r);
        }
        if (!code)
            ++done;
    }
    if (verify)
        printf("verified=%llu failed=%llu packages=%llu\n", (unsigned long long)done,
               (unsigned long long)failed, (unsigned long long)count);
    else
        printf("repaired=%llu packages=%llu\n", (unsigned long long)done,
               (unsigned long long)count);
    if (!code && failed)
        code = ak_fail(error, APKG_CONFLICT, "files do not match their packages", root);
    for (uint64_t i = 0; i < count && names; i++)
        free(names[i]);
    free(names);
    return code;
}
void apkg_classic_drawer_help(FILE *out) {
    fputs(
            "\nCommands that name the drawer: apkg COMMAND ROOT ARGUMENTS...\n"
            "ROOT is a drawer managed by apkg, such as SYS:Packages. Commands that change\n"
            "something print a plan first. Repeat the command with --confirm DIGEST, using\n"
            "the digest from the plan, or use --yes where listed.\n"
            "\n"
            "Installed packages:\n"
            "  list|show ROOT [MATCH]\n"
            "  info ROOT NAME [FIELD]\n"
            "  verify ROOT NAME|--all [--strict]\n"
            "  remove|repair ROOT NAME [--yes | --confirm DIGEST]\n"
            "  repair ROOT --all --yes\n"
            "  rollback ROOT HISTORY\n"
            "  rollback-last ROOT NAME|-\n"
            "  rollback-package ROOT NAME [--yes | --confirm DIGEST]\n"
            "  inspect ROOT\n"
            "  recover ROOT\n"
            "  prune ROOT [--all]\n"
            "  root-export ROOT HOME STATE\n"
            "  flush PATH\n"
            "  script-window TITLE SCRIPT [ARGUMENT]\n"
            "\n"
            "Software sources:\n"
            "  source-list ROOT [--json]\n"
            "  source-enable|source-disable ROOT NAME\n"
            "  source-refresh ROOT [NAME] [--json]\n"
            "  source-search ROOT TEXT [--json]\n"
            "  archives-search ROOT TEXT [--all]\n"
            "  setup [ROOT] [--target TARGET] [--policy FILE] [--address URL] [--yes]\n"
            "  root-status ROOT [--json]\n"
            "  root-data ROOT\n"
            "  source-discover ROOT ADDRESS [--json]\n"
            "  source-add ROOT ADDRESS [--yes | --confirm DIGEST]\n"
            "  source-add ROOT NAME ENDPOINT CHANNEL-ID [--yes | --confirm DIGEST]\n"
            "  source-remove ROOT NAME [--yes | --confirm DIGEST]\n"
            "  source-install ROOT NAME [--recommends] [--takeover]\n"
            "                 [--yes | --confirm DIGEST]\n"
            "  source-import ROOT FILE [--yes | --confirm DIGEST]\n"
            "  source-outdated ROOT PROFILE [FIELD]\n"
            "  source-news ROOT PROFILE [--json]\n"
            "  source-recent ROOT PROFILE [options of recent]\n"
            "  source-save PROFILE ENDPOINT CHANNEL-ID\n"
            "  source-cache ROOT PROFILE ENDPOINT CHANNEL-ID\n"
            "  source-show PROFILE\n"
            "\n"
            "Channels:\n"
            "  channel-inspect|channel-open|channel-updates ROOT ENDPOINT CHANNEL-ID\n"
            "                 [MIN-SEQUENCE]\n"
            "  channel-fetch ROOT ENDPOINT CHANNEL-ID INDEX [MIN-SEQUENCE]\n"
            "  channel-install ROOT ENDPOINT CHANNEL-ID SNAPSHOT-SHA256 DESCRIPTOR-SHA256\n"
            "                  [--recommends] [--takeover] [--confirm DIGEST]\n"
            "  channel-update ROOT ENDPOINT CHANNEL-ID NAME --policy FILE [--target TARGET]\n"
            "                 [--takeover] [--repair] [--yes | --confirm DIGEST]\n"
            "  channel-mirror ROOT ENDPOINT CHANNEL-ID NAME DIRECTORY\n"
            "  channel-accept ROOT ENDPOINT CHANNEL-ID [--confirm DIGEST]\n"
            "  requirements ROOT ENDPOINT CHANNEL-ID NAME\n"
            "  outdated ROOT ENDPOINT CHANNEL-ID [FIELD]\n"
            "  news ROOT ENDPOINT CHANNEL-ID PREVIOUS-PROFILE [--json]\n"
            "  recent ROOT ENDPOINT CHANNEL-ID [--builds] [--since YYYY-MM-DD] [--limit N]\n"
            "         [--json]\n"
            "\n"
            "System:\n"
            "  system-source ROOT [--json]\n"
            "  system-source ROOT NAME|ENDPOINT CHANNEL-ID [--package NAME]\n"
            "  system-stage ROOT WORK [CHANNEL-ID NAME ENDPOINT]\n"
            "  system-boot ROOT WORK [CHANNEL-ID NAME] --policy FILE --yes [--progress]\n"
            "  system-discard ROOT WORK --yes\n"
            "  self-update ROOT ENDPOINT CHANNEL-ID EXECUTABLE [--check] [--confirm DIGEST]\n"
            "\n"
            "Setting up a drawer:\n"
            "  init ROOT TARGET POLICY [--yes]\n"
            "  policy ROOT POLICY-FILE [--confirm DIGEST]\n"
            "  root-renew ROOT [--if-copied] [--stage-work WORK] [--yes | --confirm DIGEST]\n"            "  root-renew ROOT --forget\n"
            "\n"
            "Local packages and adoption:\n"
            "  install ROOT PACKAGE-DIRECTORY [--takeover] [--confirm DIGEST]\n"
            "  upgrade ROOT PACKAGE-DIRECTORY [--takeover]\n"
            "  resolve ROOT PACKAGE-DIRECTORY [--pool DIRECTORY] [--takeover]\n"
            "          [--confirm DIGEST]\n"
            "  adopt-set ROOT MANIFEST [--json | --confirm DIGEST]\n"
            "  adopt ROOT ARTIFACT --evidence FILE [--confirm DIGEST]\n"
            "  archive-check ROOT ARCHIVE\n"
            "  attestation-check ROOT FOLDER\n"
            "  bundle-check|run-bundle FOLDER TARGET\n"
            "  source-inventory FOLDER\n"
            "  source-entry PATH\n"
            "\n"
            "Signing and publishing:\n"
            "  keygen|key-public KEYFILE\n"
            "  sign-object KEYFILE descriptor|channel|attestation JSONFILE\n"
            "  verify-object descriptor|channel|attestation JSONFILE SIGNATURE\n"
            "  push-sign KEYFILE REQUESTFILE\n"
            "  push-verify PUBLIC-KEY SIGNATURE REQUESTFILE\n"
            "  channel-validate JSONFILE\n"
            "  fetch URL [OUTPUT|-] [--sha256 HEX] [--max-bytes N]\n"
            "\n"
            "arospkg 0.8:\n"
            "  legacy [--help]\n"
            "  migrate --help\n"
            "\n"
            "Options:\n"
            "  --takeover    let a system package replace files that no package owns;\n"
            "                the plan lists them\n"
            "  --store DIR   store objects and archives in DIR (any command)\n"
            "  --memory MIB  working memory limit in MiB, default 128 (any command)\n"
            "  --progress    last argument: show progress of channel-update, verify,\n"
            "                repair or system-boot\n"
            "  --system      first argument: run this apkg even if a newer one is\n"
            "                installed as the package apkg\n"
            "  --version [--details]\n", out);
}
#ifdef APKG_UNPACK
int ak_unpack_author_archive(const char *, const char *, char[160]);
#endif
#ifdef __AROS__
#include <dos/dostags.h>
#include <utility/tagitem.h>
/* A shell that already has a console keeps it, and a window that does not
 * open is no reason not to run the script. */
static int script_window(const char *title, const char *script, const char *argument) {
    char name[120], command[1000];
    BPTR window = BNULL, commands = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    LONG rc = -1;
    if (!isatty(STDOUT_FILENO)) {
        snprintf(name, sizeof name, "CON:40/40/620/150/%s", title);
        window = Open((CONST_STRPTR)name, MODE_NEWFILE);
    }
    snprintf(command, sizeof command, "Execute \"%s\"%s%s%s", script, *argument ? " \"" : "", argument,
             *argument ? "\"" : "");
    if (commands) {
        /* DOS opens the window's output and error itself: one handle for
         * input and output is not allowed, and the script would stand still. */
        struct TagItem in_window[] = {{SYS_ScriptInput, (IPTR)commands}, {SYS_Input, (IPTR)window},
                                      {SYS_Output, (IPTR)BNULL}, {SYS_Error, (IPTR)BNULL},
                                      {SYS_UserShell, TRUE}, {TAG_DONE, 0}};
        struct TagItem here[] = {{SYS_ScriptInput, (IPTR)commands}, {SYS_UserShell, TRUE}, {TAG_DONE, 0}};
        rc = SystemTagList((CONST_STRPTR)command, window ? in_window : here); /* closes commands */
    }
    if (window)
        Close(window);
    return rc < 0 ? APKG_IO : (int)rc;
}
#endif
/* system-boot runs before there is a desktop and can place files for minutes.
 * The system log gets the first count of each phase, then one at most every
 * two seconds, and the last: whoever watches the start sees that it moves.
 * Other hosts have no system log and get the lines on stderr. */
typedef struct {
    struct timespec last;
    int phase, complete;
} boot_log;
static apkg_event_action boot_progress(void *user, const apkg_event *event) {
    static const char *const phases[] = {"check", "fetch", "stage",
                                         "apply", "commit", "recover"};
    boot_log *log = user;
    struct timespec now;
    char line[96], total[24] = "";
    int complete, first = (int)event->phase != log->phase;
    /* Files are counted beside the bytes; one of the two is enough. A phase
     * whose total is not known yet still says how far it is: silence is what
     * a watchdog takes for a stopped machine. */
    if (event->kind != APKG_EVENT_PROGRESS || event->unit.size != 5 || memcmp(event->unit.data, "bytes", 5) ||
        (size_t)event->phase >= sizeof phases / sizeof *phases)
        return APKG_CONTINUE;
    complete = event->total.state == APKG_KNOWN &&
               event->completed == event->total.value;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (!first && now.tv_sec - log->last.tv_sec < 2 &&
        (!complete || log->complete))
        return APKG_CONTINUE;
    log->last = now;
    log->phase = (int)event->phase;
    log->complete = complete;
    if (event->total.state == APKG_KNOWN)
        snprintf(total, sizeof total, "/%llu",
                 (unsigned long long)event->total.value);
    snprintf(line, sizeof line, "[update] %s %llu%s bytes\n",
             phases[event->phase], (unsigned long long)event->completed, total);
#ifdef __AROS__
    bug("%s", line);
#else
    fputs(line, stderr);
#endif
    return APKG_CONTINUE;
}
/* The system log, and with --progress the lines for the person who waits.
 * Where the system log is stderr, --progress takes its place. */
typedef struct {
    boot_log log;
    const apkg_observer *shown;
} boot_watch;
static apkg_event_action boot_event(void *user, const apkg_event *event) {
    boot_watch *watch = user;
#ifndef __AROS__
    if (!watch->shown)
#endif
        boot_progress(&watch->log, event);
    return watch->shown ? watch->shown->event(watch->shown->user, event) : APKG_CONTINUE;
}
static int apkg_main(int argc, char **argv) {
#ifdef APKG_UNPACK
    /* Channel archives may be rebuilt from authors' ZIP and LHA archives. */
    apkg_client_unpacker(ak_unpack_author_archive);
    ak_legacy_describe = ak_day_describe;
#endif
    const char *base = strrchr(argv[0], '/'); base = base ? base + 1 : argv[0];
    const char *dos = strrchr(base, ':'); if (dos) base = dos + 1;
    /* A disk named by a volume's name that a second disk has too: DOS would
     * choose one of them, so no command starts. */
    for (int i = 1; i < argc; i++) {
        char devices[96];
        int same = pkg_fs_volumes_named(argv[i], devices, sizeof devices);
        if (same > 1) {
            fprintf(stderr, "apkg: %d mounted volumes have the name in %s\nUse the device name instead: %s\n", same, argv[i], devices);
            return APKG_CONFLICT;
        }
    }
    if (!strcmp(base, "apkg-legacy")) return ak_legacy_main(argc, argv);
    if (argc > 1 && !strcmp(argv[1], "legacy")) return ak_legacy_main(argc - 1, argv + 1);
#ifdef APKG_RELEASE_UPDATE
    /* arospkg 0.8 took the options of self-update before it as well. */
    for (int i = 1; i < argc && argv[1][0] == '-'; i++) {
        static const char *const with[] = { "--root", "--drawer", "--self-update-from", NULL };
        if (argv[i][0] != '-') {
            if (!strcmp(argv[i], "self-update")) {
                char *word = argv[i];
                memmove(argv + 2, argv + 1, (size_t)(i - 1) * sizeof *argv);
                argv[1] = word;
            }
            break;
        }
        for (int k = 0; with[k]; k++)
            if (!strcmp(argv[i], with[k])) { i++; break; }
    }
#endif
    if (apkg_classic_wanted(argc, argv)) return apkg_classic_main(argc, argv);
    if (argc == 2 && !strcmp(argv[1], "prune")) {
        static char *here[] = {"apkg", "prune", "SYS:Packages", NULL};
        argc = 3, argv = here;
    } else if (argc == 3 && !strcmp(argv[1], "prune") && !strcmp(argv[2], "--help")) {
        printf("Usage: apkg prune [ROOT] [--all]\n\n"
               "Remove unused downloads and history from ROOT (default: SYS:Packages).\n"
               "Previous versions needed by apkg rollback are kept; --all removes them too\nand requires ROOT.\n");
        return 0;
    }
    if (argc > 3 && !strcmp(argv[1], "migrate") && !strcmp(argv[2], "register")) {
        /* migrate register ROOT [--json | --confirm DIGEST]: the packages of
         * a copied classic root become unsigned entries through the same
         * adoption plan, preview and confirmation as adopt-set. */
        static char manifest[4096];
        apkg_result *result = NULL;
        apkg_error *error = NULL;
        int json = argc == 5 && !strcmp(argv[4], "--json");
        int status;
        if (argc != 4 && !json && !(argc == 6 && !strcmp(argv[4], "--confirm")))
            return APKG_INVALID;
        status = ak_migrate_manifest(argv[3], manifest, sizeof manifest);
        if (status)
            return status;
        status = (int)apkg_client_apply(APKG_CLIENT_ADOPT_SET, argv[3], manifest,
                                        NULL, json ? json_preview : confirm,
                                        argc == 6 ? argv[5] : NULL, NULL,
                                        &result, &error);
        if (!json)
            report((apkg_status)status, result, error);
        apkg_error_free(error);
        apkg_result_free(result);
        return status;
    }
    if (argc > 1 && !strcmp(argv[1], "migrate")) return ak_migrate_main(argc - 1, argv + 1);
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_plan *p = NULL;
    apkg_approval *a = NULL;
    apkg_result *r = NULL;
    apkg_error *e = NULL;
    apkg_status code = APKG_INVALID;
    unsigned char *policy = NULL;
    size_t size = 0;
    char *text = NULL;
    const char *confirmation = NULL;
    int initialize_yes = 0, unknown = 0;
    if (argc > 1 && !strcmp(argv[1], "system-discard")) {
        char owner[33];
        if (argc != 5 || strcmp(argv[4], "--yes")) {
            fputs("Usage: apkg system-discard ROOT WORK --yes\n"
                  "Clears an update drawer that belongs to another "
                  "installation, such as one this system replaced.\n",
                  stderr);
            return APKG_INVALID;
        }
        code = ak_system_discard(argv[2], argv[3], owner, &e);
        report_error(e);
        if (!code && *owner)
            printf("Cleared the update drawer of installation %s: %s\n",
                   owner, argv[3]);
        else if (!code)
            printf("The update drawer holds nothing to discard: %s\n",
                   argv[3]);
        printf("status=%d\n", (int)code);
        apkg_error_free(e);
        return (int)code;
    }
    if (argc > 1 && (!strcmp(argv[1], "system-stage") ||
                     !strcmp(argv[1], "system-boot"))) {
        static const char *const states[] = {
            "unavailable", "refused", "pending", "staged",
            "current", "idle", "applied", "recovered"};
        int stage = !strcmp(argv[1], "system-stage");
        apkg_system_outcome outcome = APKG_SYSTEM_UNAVAILABLE;
        boot_shown shown = {APKG_PHASE_CHECK, 0, 0};
        apkg_observer observer = {boot_progress_event, &shown, NULL};
        int progress = !stage && argc > 2 && !strcmp(argv[argc - 1], "--progress");
        if (progress)
            argc--;
        /* The short forms take channel, package and endpoint from the
         * root's system source (system-source). */
        static char endpoint[AK_PATH], channel[33], package[128];
        int defaults = stage ? argc == 4 : argc == 7;
        static char *args[10];
        if (defaults && argv[2][0]) {
            if (ak_system_source(argv[2], endpoint, channel, package)) {
                fprintf(stderr, "the root has no system source: %s\n",
                        argv[2]);
                return APKG_NOT_FOUND;
            }
            args[0] = argv[0];
            args[1] = argv[1];
            args[2] = argv[2];
            args[3] = argv[3];
            args[4] = channel;
            args[5] = package;
            if (stage)
                args[6] = endpoint;
            else {
                args[6] = argv[4];
                args[7] = argv[5];
                args[8] = argv[6];
            }
            argc = stage ? 7 : 9;
            argv = args;
        }
        if ((stage && argc != 7) ||
            (!stage && (argc != 9 || strcmp(argv[6], "--policy") ||
                        strcmp(argv[8], "--yes")))) {
            fputs("Usage: apkg system-stage ROOT WORK [CHANNEL-ID NAME ENDPOINT]\n"
                  "       apkg system-boot ROOT WORK [CHANNEL-ID NAME] --policy FILE --yes [--progress]\n",
                  stderr);
            return APKG_INVALID;
        }
        apkg_system_request q = {APKG_CONTRACT_VERSION, sizeof q, argv[2],
                                  argv[3], argv[4], argv[5], NULL};
        boot_watch watch = {{.phase = -1}, progress ? &observer : NULL};
        apkg_observer watcher = {boot_event, &watch, NULL};
        if (!stage)
            q.observer = &watcher;
        if (stage)
            code = apkg_client_system_stage(&q, argv[6], &outcome, &e);
        else if (ak_read(argv[7], &policy, &size, AK_MAX))
            code = ak_fail(&e, APKG_IO, "cannot read boot policy", argv[7]);
        else
            code = apkg_client_system_boot(&q, (apkg_bytes){policy, size},
                                           &outcome, &e);
        report_error(e);
        printf("system=%s\nstatus=%d\n", states[outcome], (int)code);
        free(policy);
        apkg_error_free(e);
        return (int)code;
    }
    /* --store DIR, anywhere on the line: where this root keeps its verified
     * objects and fetched archives instead of beside the root. */
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--store")) {
            if (apkg_client_store(argv[i + 1]))
                return APKG_LIMIT;
            memmove(argv + i, argv + i + 2,
                    (size_t)(argc - i - 2) * sizeof *argv);
            argc -= 2;
            break;
        }
    /* --memory MIB, anywhere on the line: the working-memory budget, for a
     * package whose file list exceeds what the default budget holds. */
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--memory")) {
            char *end;
            unsigned long long mib = strtoull(argv[i + 1], &end, 10);
            if (*end || !*argv[i + 1] || mib > SIZE_MAX / 1048576u ||
                apkg_client_memory((uint64_t)mib * 1048576u))
                return APKG_LIMIT;
            memmove(argv + i, argv + i + 2,
                    (size_t)(argc - i - 2) * sizeof *argv);
            argc -= 2;
            break;
        }
    /* --progress, last on the line of a command that takes long. */
    if (argc > 2 && !strcmp(argv[argc - 1], "--progress") &&
        (!strcmp(argv[1], "channel-update") || !strcmp(argv[1], "verify") || !strcmp(argv[1], "repair"))) {
        argc--;
        watching = progress_begin(argv[1]);
        atexit(progress_end);
    }
    if (argc > 1 && !strcmp(argv[1], "root-renew"))
        return (int)ak_root_renew_command(argc, argv);
    /* --version is what a person reads; --version --details adds what a
       bug report needs: the source commit of the build and the contract. */
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        printf("apkg %s\n", APKG_RELEASE);
        return APKG_OK;
    }
    /* As in 0.8, --root may come before it. */
    if (argc == 4 && !strcmp(argv[1], "--root") && !strcmp(argv[3], "self-update")) {
        char *where = argv[2];
        argv[1] = argv[3];
        argv[2] = "--root";
        argv[3] = where;
    }
#ifdef APKG_RELEASE_UPDATE
    /* self-update [--check | --recover | --drawer DIR | --apkg-only] [--root ROOT]
     * is apkg and its PkgManager to the latest release; with a ROOT and a
     * channel after it, the same from a signed channel (below). --protocol
     * and --apply are what an updating PkgManager asks. */
    if (argc > 1 && !strcmp(argv[1], "self-update") && (argc < 3 || argv[2][0] == '-')) {
        su_opts o;
        const char *root = "SYS:Packages";
        int plain = 0, color = PR_COLOR_AUTO;
        memset(&o, 0, sizeof o);
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--check"))
                o.check = 1;
            else if (!strcmp(argv[i], "--recover"))
                o.recover = 1;
            else if (!strcmp(argv[i], "--repair"))
                o.repair = 1;
            else if (!strcmp(argv[i], "--record"))
                o.record = 1; /* the Install script: note where this apkg belongs */
            else if (!strcmp(argv[i], "--protocol"))
                o.protocol = 1;
            else if (!strcmp(argv[i], "--plain"))
                plain = 1;
            else if (!strcmp(argv[i], "--color=always"))
                color = PR_COLOR_ALWAYS;
            else if (!strcmp(argv[i], "--color=never"))
                color = PR_COLOR_NEVER;
            else if (!strcmp(argv[i], "--color=auto"))
                color = PR_COLOR_AUTO;
            else if (!strcmp(argv[i], "--verbose") || !strcmp(argv[i], "--yes"))
                ; /* the addresses and places are always said, and nothing here asks what --yes agrees to */
            else if (!strcmp(argv[i], "--apkg-only"))
                o.drawer = "";
            else if (!strcmp(argv[i], "--drawer") && i + 1 < argc)
                o.drawer = argv[++i];
            else if (!strcmp(argv[i], "--apply") && i + 1 < argc)
                o.apply = argv[++i];
            else if (!strcmp(argv[i], "--root") && i + 1 < argc)
                root = argv[++i];
            else if (!strcmp(argv[i], "--self-update-from") && i + 1 < argc)
                su_test_from(argv[++i]); /* tests */
            else {
                fputs("Usage: apkg self-update [--check | --recover | --repair] [--drawer DRAWER | --apkg-only] [--root ROOT]\n", stderr);
                return 5;
            }
        }
        if (o.record && (!o.drawer || o.check || o.recover || o.repair)) {
            fputs("apkg self-update --record needs --drawer DRAWER or --apkg-only\n", stderr);
            return 5;
        }
        pr_init(0, plain, color);
        return apkg_self_update(APKG_RELEASE, root, &o);
    }
#endif
    if (argc == 3 && !strcmp(argv[1], "--version") && !strcmp(argv[2], "--details")) {
        printf("apkg %s (build %s, API contract %u)\n", APKG_RELEASE, APKG_COMMIT,
               APKG_CONTRACT_VERSION);
        return APKG_OK;
    }
    if (argc == 2 && !strcmp(argv[1], "engine-info")) {
        /* contract is the command and wire contract the portal checks, not
           APKG_CONTRACT_VERSION; it stays 1 until that wire contract changes. */
        puts("{\"contract\":\"1\",\"engine\":\"apkg-common\",\"version\":\"" APKG_RELEASE "\"}");
        return APKG_OK;
    }
    if (argc < 2) {
        apkg_classic_usage();
        fflush(stdout);
        return 5;
    }
    if (argc < 3 && !strcmp(argv[1], "fetch")) {
        fputs("apkg fetch: which address?\n", stderr);
        return 1; /* its own codes: docs/fetch.md */
    }
    if (argc < 3) {
        /* The words and the return code of arospkg 0.8. */
        printf("apkg: unknown command '%s', or the drawer it works on is missing; see apkg --help-all\n", argv[1]);
        fflush(stdout);
        return 5;
    }
    if (!strcmp(argv[1], "channel-install")) {
        if (argc < 7 || argc > 11 || strlen(argv[4]) != 32 ||
            strlen(argv[5]) != 64 || strlen(argv[6]) != 64)
            return APKG_INVALID;
        int recommendations = 0, takeover = 0;
        for (int i = 7; i < argc; i++) {
            if (!strcmp(argv[i], "--recommends") && !recommendations)
                recommendations = 1;
            else if (!strcmp(argv[i], "--takeover") && !takeover)
                takeover = 1;
            else if (!strcmp(argv[i], "--confirm") && !confirmation &&
                     i + 1 < argc)
                confirmation = argv[++i];
            else
                return APKG_INVALID;
        }
        char selection[163];
        snprintf(selection, sizeof selection, "%s/%s/%s", argv[4], argv[5],
                 argv[6]);
        code = request(APKG_CLIENT_CHANNEL, argv[2], argv[3], selection,
                       recommendations, takeover, confirmation, &r, &e);
        goto done;
    }
    if (!strcmp(argv[1], "channel-mirror")) {
        /* channel-mirror ROOT ENDPOINT CHANNEL-ID NAME DIRECTORY */
        apkg_client_mirror m = {0};
        apkg_client_mirror_result done;
        char snapshot[65], archive[65];
        if (argc != 7)
            return APKG_INVALID;
        m.contract_version = APKG_CONTRACT_VERSION;
        m.struct_size = sizeof m;
        m.root = argv[2];
        m.endpoint = argv[3];
        m.identity = argv[4];
        m.name = argv[5];
        m.directory = argv[6];
        code = apkg_client_channel_mirror(&m, &done, &e);
        if (!code) {
            ak_tohex(done.snapshot.bytes, 32, snapshot);
            ak_tohex(done.archive.bytes, 32, archive);
            printf("snapshot=%s\nsequence=%llu\nname=%s\nversion=%s\n"
                   "revision=%llu\narchive=%s\narchive_bytes=%llu\n"
                   "update=%s\nmirror=%s\n",
                   snapshot, (unsigned long long)done.sequence, argv[5],
                   done.version, (unsigned long long)done.revision, archive,
                   (unsigned long long)done.archive_bytes,
                   done.newer ? "ready" : done.installed ? "current" : "none",
                   done.changed ? "updated" : "unchanged");
        }
        goto done;
    }
    if (!strcmp(argv[1], "channel-update")) {
        /* channel-update ROOT ENDPOINT CHANNEL-ID NAME --policy FILE
         *   [--target TARGET] [--takeover] [--yes | --confirm DIGEST]
         * One call for an updater: recover, initialize an absent root when a
         * target is given, then install or upgrade NAME under the pinned
         * policy. */
        apkg_client_update u = {0};
        const char *pinned = NULL;
        int yes = 0;
        if (argc < 8)
            return APKG_INVALID;
        for (int i = 6; i < argc; i++) {
            if (!strcmp(argv[i], "--policy") && !pinned && i + 1 < argc)
                pinned = argv[++i];
            else if (!strcmp(argv[i], "--target") && !u.target && i + 1 < argc)
                u.target = argv[++i];
            else if (!strcmp(argv[i], "--takeover") && !u.takeover)
                u.takeover = 1;
            else if (!strcmp(argv[i], "--repair") && !u.repair)
                u.repair = 1;
            else if (!strcmp(argv[i], "--yes") && !yes && !confirmation)
                yes = 1;
            else if (!strcmp(argv[i], "--confirm") && !confirmation && !yes &&
                     i + 1 < argc)
                confirmation = argv[++i];
            else
                return APKG_INVALID;
        }
        if (!pinned)
            return APKG_INVALID;
        if (ak_read(pinned, &policy, &size, AK_MAX)) {
            code = APKG_IO;
            goto done;
        }
        u.contract_version = APKG_CONTRACT_VERSION;
        u.struct_size = sizeof u;
        u.root = argv[2];
        u.endpoint = argv[3];
        u.identity = argv[4];
        u.name = argv[5];
        u.policy = (apkg_bytes){policy, size};
        u.confirm = yes ? approve_all : confirm;
        u.user = (void *)confirmation;
        u.observer = watching;
        code = apkg_client_channel_update(&u, &r, &e);
        goto done;
    }
    if (!strcmp(argv[1], "source-list") ||
        !strcmp(argv[1], "source-refresh") ||
        !strcmp(argv[1], "source-search") ||
        (!strcmp(argv[1], "system-source") &&
         (argc == 3 || (argc == 4 && !strcmp(argv[3], "--json"))))) {
        /* source-list ROOT | source-refresh ROOT [NAME] |
         * source-search ROOT TEXT | system-source ROOT; each [--json].
         * A refresh prints its report also when a source has no index. */
        char *list = NULL;
        int json = argc > 3 && !strcmp(argv[argc - 1], "--json");
        int args = argc - json, refresh = !strcmp(argv[1], "source-refresh"),
            search = !strcmp(argv[1], "source-search");
        if (refresh ? args != 3 && args != 4 : args != 3 + search)
            return APKG_INVALID;
        code = refresh  ? apkg_client_source_refresh(
                             argv[2], args == 4 ? argv[3] : NULL, json, NULL,
                             &list, &e)
               : search ? apkg_client_source_search(argv[2], argv[3], json,
                                                    &list, &e)
               : argv[1][1] == 'y'
                   ? apkg_client_system_source_get(argv[2], json, &list, &e)
                   : apkg_client_source_list_format(argv[2], json, &list, &e);
        if (list)
            printf(json ? "%s\n" : "%s", list);
        apkg_client_text_free(list);
        goto done;
    }
    if (!strcmp(argv[1], "archives-search")) {
        /* The rows of AROS Archives, always as JSON. */
        char *list = NULL;
        int all = argc == 5 && !strcmp(argv[4], "--all");
        if (argc != 4 + all)
            return APKG_INVALID;
        code = apkg_client_archives_search(argv[2], argv[3], all, &list, &e);
        if (list)
            puts(list);
        apkg_client_text_free(list);
        goto done;
    }
    if (!strcmp(argv[1], "script-window")) {
        /* For installers: runs an AmigaDOS script in a window of its own, so
         * that what it says and --progress can be seen although the installer
         * gave no console. Returns the script's code. */
        const char *title = argc > 2 ? argv[2] : "", *script = argc > 3 ? argv[3] : "",
                   *argument = argc > 4 ? argv[4] : "";
        if (argc < 4 || argc > 5 || !*title || !*script || strlen(title) > 60 || strpbrk(title, "/\"\n") ||
            strpbrk(script, "\"*\n") || strpbrk(argument, "\"*\n") || strlen(script) + strlen(argument) > 900)
            return APKG_INVALID;
#ifdef __AROS__
        return script_window(title, script, argument);
#else
        fputs("apkg: script-window is for AROS\n", stderr);
        return APKG_UNSUPPORTED;
#endif
    }
    if (!strcmp(argv[1], "root-data")) {
        /* root-data ROOT: the drawer where apkg keeps this root's journal,
         * history, sources and stores (docs/fusion/layout.md), on one line
         * and nothing else, for scripts: Set data `apkg root-data SYS:` */
        ak_layout L;
        char canonical[AK_PATH];
        if (argc != 3)
            return APKG_INVALID;
        if (pkg_fs_canonical_dir(argv[2], canonical, sizeof canonical))
            snprintf(canonical, sizeof canonical, "%s", argv[2]);
        if (ak_layout_resolve(canonical, &L) || L.version != 2 || !*L.data) {
            fprintf(stderr, "%s: %s\n",
                    L.version == 1 ? "this root keeps its data beside it (the earlier layout)"
                                   : "this root has no data drawer yet",
                    argv[2]);
            return APKG_NOT_FOUND;
        }
        puts(*L.adopt ? L.adopt : L.data);
        return APKG_OK;
    }
    if (!strcmp(argv[1], "root-status") || !strcmp(argv[1], "source-discover")) {
        /* root-status ROOT | source-discover ROOT ADDRESS; each [--json]. */
        char *list = NULL;
        int json = argc > 3 && !strcmp(argv[argc - 1], "--json");
        int discover = !strcmp(argv[1], "source-discover");
        if (argc - json != 3 + discover)
            return APKG_INVALID;
        code = discover ? apkg_client_source_discover(argv[2], argv[3], json, &list, &e)
                        : apkg_client_root_status(argv[2], json, &list, &e);
        if (list)
            printf("%s", list);
        apkg_client_text_free(list);
        goto done;
    }
    if (!strcmp(argv[1], "setup")) {
        /* setup [ROOT] [--target TARGET] [--policy FILE] [--yes]: the
         * applications drawer (default SYS:Packages) set up with the trust
         * policy that came with PkgManager, and AROS Packages added. */
        const char *root = "SYS:Packages", *target = NULL, *address = NULL;
#ifdef __AROS__
        const char *policy = "SYS:Tools/PackageManager/policy-apps.json";
#else
        const char *policy = NULL;
#endif
        int yes = 0, i = 2;
        if (argc > 2 && argv[2][0] != '-')
            root = argv[i++];
        for (; i < argc; i++) {
            if (!strcmp(argv[i], "--yes") && !yes)
                yes = 1;
            else if (!strcmp(argv[i], "--target") && i + 1 < argc)
                target = argv[++i];
            else if (!strcmp(argv[i], "--policy") && i + 1 < argc)
                policy = argv[++i];
            else if (!strcmp(argv[i], "--address") && i + 1 < argc)
                address = argv[++i];
            else
                return APKG_INVALID;
        }
        code = apkg_client_packages_setup(root, target, policy, address,
                                          yes ? approve_all : setup_preview,
                                          NULL, NULL, &r, &e);
        if (!code)
            printf("%s is set up; %s is a software source.\n", root,
                   address ? address : apkg_client_packages_address());
        goto done;
    }
    if (!strcmp(argv[1], "source-enable") ||
        !strcmp(argv[1], "source-disable")) {
        if (argc != 4)
            return APKG_INVALID;
        code = apkg_client_source_enable(argv[2], argv[3],
                                         !strcmp(argv[1], "source-enable"),
                                         &e);
        goto done;
    }
    if (!strcmp(argv[1], "system-source")) {
        /* system-source ROOT NAME | ROOT ENDPOINT CHANNEL-ID;
         * then [--package NAME] */
        const char *package = NULL;
        int fixed = argc;
        if (argc > 5 && !strcmp(argv[argc - 2], "--package")) {
            package = argv[argc - 1];
            fixed = argc - 2;
        }
        if (fixed != 4 && fixed != 5)
            return APKG_INVALID;
        code = apkg_client_system_source_set(
            argv[2], argv[3], fixed == 5 ? argv[4] : NULL, package, &e);
        goto done;
    }
    if (!strcmp(argv[1], "source-import")) {
        /* source-import ROOT FILE [--yes | --confirm DIGEST] */
        int yes = argc == 5 && !strcmp(argv[4], "--yes");
        if (argc != 4 && !yes && !(argc == 6 && !strcmp(argv[4], "--confirm")))
            return APKG_INVALID;
        code = apkg_client_source_import(argv[2], argv[3],
                                         yes ? approve_all : confirm,
                                         argc == 6 ? argv[5] : NULL, NULL, &r,
                                         &e);
        goto done;
    }
    if (!strcmp(argv[1], "source-add") || !strcmp(argv[1], "source-remove") ||
        !strcmp(argv[1], "source-install")) {
        /* source-add ROOT NAME ENDPOINT CHANNEL-ID | source-remove ROOT NAME |
         * source-install ROOT NAME [--recommends]; then
         * [--yes | --confirm DIGEST]. --yes approves the plan it prints, as
         * channel-update --yes does, for scripts and the Shell. */
        int add = !strcmp(argv[1], "source-add"),
            install = !strcmp(argv[1], "source-install"), recommends = 0,
            takeover = 0, yes = 0;
        /* source-add ROOT ADDRESS: the repository names itself and its
         * channel for this root's platform (channels.json). */
        int by_address = add && argc >= 4 && (argc == 4 || argv[4][0] == '-');
        int fixed = add ? (by_address ? 4 : 6) : 4;
        if (argc < fixed)
            return APKG_INVALID;
        for (int i = fixed; i < argc; i++) {
            if (install && !strcmp(argv[i], "--recommends") && !recommends)
                recommends = 1;
            else if (install && !strcmp(argv[i], "--takeover") && !takeover)
                takeover = 1;
            else if (!strcmp(argv[i], "--yes") && !yes && !confirmation)
                yes = 1;
            else if (!strcmp(argv[i], "--confirm") && !confirmation && !yes &&
                     i + 1 < argc)
                confirmation = argv[++i];
            else
                return APKG_INVALID;
        }
        apkg_confirm_fn decide = yes ? approve_all : confirm;
        if (install && yes) {
            apkg_client_request q = {0};
            q.contract_version = APKG_CONTRACT_VERSION;
            q.struct_size = sizeof q;
            q.action = APKG_CLIENT_SOURCE_INSTALL;
            q.root = argv[2];
            q.argument = argv[3];
            q.recommendations = recommends;
            q.system_takeover = takeover;
            q.confirm = approve_all;
            code = apkg_client_request_apply(&q, &r, &e);
        } else
            code = add && by_address
                       ? apkg_client_source_add_address(argv[2], argv[3], decide,
                                                        (void *)confirmation, NULL,
                                                        &r, &e)
                   : add ? apkg_client_source_add(argv[2], argv[3], argv[4], argv[5],
                                                decide, (void *)confirmation, NULL,
                                                &r, &e)
                   : install
                       ? request(APKG_CLIENT_SOURCE_INSTALL, argv[2], argv[3],
                                 NULL, recommends, takeover, confirmation, &r, &e)
                       : apkg_client_source_remove(argv[2], argv[3], decide,
                                                   (void *)confirmation, NULL, &r,
                                                   &e);
        goto done;
    }
    if (!strcmp(argv[1], "self-update")) {
        /* self-update ROOT ENDPOINT CHANNEL-ID EXECUTABLE [--check]
         *             [--confirm PLAN-DIGEST] */
        int check = 0;
        char *text = NULL;
        if (argc < 6 || strlen(argv[4]) != 32)
            return APKG_INVALID;
        for (int i = 6; i < argc; i++) {
            if (!strcmp(argv[i], "--check") && !check)
                check = 1;
            else if (!strcmp(argv[i], "--confirm") && !confirmation &&
                     i + 1 < argc)
                confirmation = argv[++i];
            else
                return APKG_INVALID;
        }
        code = apkg_client_self_update(argv[2], argv[3], argv[4], argv[5],
                                       check, confirm, (void *)confirmation,
                                       NULL, &text, check ? NULL : &r, &e);
        if (text)
            fputs(text, stdout);
        apkg_client_text_free(text);
        if (check) {
            report(code, NULL, e);
            apkg_error_free(e);
            return code;
        }
        goto done;
    }
    if (!strcmp(argv[1], "adopt-set")) {
        int json = argc == 5 && !strcmp(argv[4], "--json");
        if (argc != 4 && !json &&
            !(argc == 6 && !strcmp(argv[4], "--confirm")))
            return APKG_INVALID;
        code = apkg_client_apply(APKG_CLIENT_ADOPT_SET, argv[2], argv[3], NULL,
                                 json ? json_preview : confirm,
                                 argc == 6 ? argv[5] : NULL, NULL, &r, &e);
        if (json) {
            if (code != APKG_CANCELLED)
                fprintf(stderr, "adoption preview status=%d\n", code);
            apkg_error_free(e);
            apkg_result_free(r);
            return code;
        }
        goto done;
    }
    if (!strcmp(argv[1], "channel-accept")) {
        if (argc != 5 && argc != 7)
            return APKG_INVALID;
        if (argc == 7) {
            if (strcmp(argv[5], "--confirm"))
                return APKG_INVALID;
            confirmation = argv[6];
        }
        apkg_channel *channel = NULL;
        apkg_id id;
        if (ak_hex(argv[4], id.bytes, 16))
            return APKG_INVALID;
        o.contract_version = APKG_CONTRACT_VERSION;
        o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
        o.root.data = argv[2];
        o.root.size = strlen(argv[2]);
        o.mode = APKG_WRITE;
        code = apkg_open(&o, &c, &e);
        apkg_text source = {argv[3], strlen(argv[3])};
        if (!code)
            code =
                ak_http_url(argv[3])
                    ? apkg_channel_open_http(c, source, &id, 0, NULL, &channel,
                                             &e)
                    : apkg_channel_open_file(c, source, &id, 0, &channel, &e);
        if (!code)
            code = apkg_snapshot_read(c, &s, &e);
        if (!code)
            code = apkg_plan_channel_accept(c, s, channel, &p, &e);
        apkg_channel_free(channel);
        if (!code)
            code = apkg_plan_format(p, &text);
        if (!code && !confirm((void *)confirmation, p, text))
            code = APKG_CANCELLED;
        if (!code)
            code =
                apkg_plan_approve(c, p, &apkg_plan_get(p)->plan_digest, &a, &e);
        if (!code)
            code = apkg_execute(c, p, a, NULL, &r, &e);
        goto done;
    }
    if (!strcmp(argv[1], "channel-fetch")) {
        if (argc != 6 && argc != 7)
            return APKG_INVALID;
        uint64_t index = 0, floor = 0;
        char *end;
        for (int i = 5; i < argc; i++) {
            for (const char *q = argv[i]; *q; q++)
                if (*q < '0' || *q > '9')
                    return APKG_INVALID;
            errno = 0;
            unsigned long long value = strtoull(argv[i], &end, 10);
            if (errno || !*argv[i] || *end)
                return APKG_INVALID;
            if (i == 5)
                index = value;
            else
                floor = value;
        }
        apkg_channel *channel = NULL;
        apkg_package *package = NULL;
        apkg_id id;
        if (ak_hex(argv[4], id.bytes, 16))
            return APKG_INVALID;
        o.contract_version = APKG_CONTRACT_VERSION;
        o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
        o.root.data = argv[2];
        o.root.size = strlen(argv[2]);
        o.mode = APKG_WRITE;
        code = apkg_open(&o, &c, &e);
        apkg_text endpoint = {argv[3], strlen(argv[3])};
        if (!code)
            code = ak_http_url(argv[3])
                       ? apkg_channel_open_http(c, endpoint, &id, floor, NULL,
                                                &channel, &e)
                       : apkg_channel_open_file(c, endpoint, &id, floor,
                                                &channel, &e);
        if (!code)
            code = apkg_channel_fetch(c, channel, index, NULL, &package, &e);
        if (!code) {
            const apkg_channel_entry_view *row = NULL;
            char archive[65], descriptor[65];
            apkg_channel_entry_at(channel, index, &row, NULL);
            ak_tohex(row->archive_digest.bytes, 32, archive);
            ak_tohex(package->digest.bytes, 32, descriptor);
            printf(
                "{\"archive_sha256\":\"%s\",\"descriptor_sha256\":\"%s\","
                "\"managed_commit\":false,\"name\":\"%s\",\"prepared\":true}\n",
                archive, descriptor, package->name);
        } else
            report(code, NULL, e);
        apkg_package_free(package);
        apkg_channel_free(channel);
        apkg_error_free(e);
        apkg_close(c);
        return (int)code;
    }
    if (!strcmp(argv[1], "discover")) {
        const char *service = NULL;
        char words[512] = "", *text = NULL;
        apkg_discovery *found = NULL;
        apkg_error *e = NULL;
        int json = 0, bad = 0;
        for (int i = 2; i < argc && !bad; i++) {
            if (!strcmp(argv[i], "--service") && i + 1 < argc && !service)
                service = argv[++i];
            else if (!strcmp(argv[i], "--json") && !json)
                json = 1;
            else if (!strncmp(argv[i], "--", 2) ||
                     strlen(words) + strlen(argv[i]) + 2 > sizeof words)
                bad = 1;
            else {
                if (*words)
                    strcat(words, " ");
                strcat(words, argv[i]);
            }
        }
        if (bad || !*words) {
            fprintf(stderr, "Usage: apkg discover WORDS... [--service "
                            "URL-WITH-{searchTerms}] [--json]\n");
            return APKG_INVALID;
        }
        /* Not built in: --service, or the variable a distribution sets. */
        if (!service)
            service = getenv("APKG_DISCOVER");
        code = apkg_client_discover(service, words, &found, &e);
        if (!code)
            code = apkg_discovery_format(found, json, &text, &e);
        if (code) {
            const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
            fprintf(stderr, "apkg discover: %.*s%s%.*s (status %d)\n",
                    v ? (int)v->message.size : 0,
                    v && v->message.data ? v->message.data : "",
                    v && v->subject.size ? ": " : "",
                    v ? (int)v->subject.size : 0,
                    v && v->subject.data ? v->subject.data : "", (int)code);
            apkg_error_free(e);
        } else
            fputs(text, stdout);
        apkg_client_text_free(text);
        apkg_discovery_free(found);
        return (int)code;
    }
    if (!strcmp(argv[1], "fetch")) {
        const char *url = NULL, *output = NULL, *sha = NULL;
        unsigned long long limit = 0;
        apkg_digest digest;
        uint64_t size = 0;
        apkg_error *e = NULL;
        int bad = 0;
        for (int i = 2; i < argc && !bad; i++) {
            char *end = NULL;
            if (!strcmp(argv[i], "--sha256") && i + 1 < argc && !sha)
                sha = argv[++i];
            else if (!strcmp(argv[i], "--max-bytes") && i + 1 < argc &&
                     !limit) {
                limit = strtoull(argv[++i], &end, 10);
                bad = !*argv[i] || *end || !limit;
            } else if (!strncmp(argv[i], "--", 2) || (url && output))
                bad = 1;
            else if (!url)
                url = argv[i];
            else
                output = argv[i];
        }
        if (bad || !url) {
            fprintf(stderr, "Usage: apkg fetch URL [OUTPUT|-] [--sha256 HEX] "
                            "[--max-bytes N]\n");
            return APKG_INVALID;
        }
        code = apkg_client_fetch(url, output, sha, (uint64_t)limit, &digest,
                                 &size, &e);
        if (code) {
            const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
            fprintf(stderr, "apkg fetch: %.*s: %.*s (status %d)\n",
                    v ? (int)v->message.size : 0,
                    v && v->message.data ? v->message.data : "",
                    v ? (int)v->subject.size : 0,
                    v && v->subject.data ? v->subject.data : "", (int)code);
            apkg_error_free(e);
            return (int)code;
        }
        if (!output || strcmp(output, "-")) {
            char hex[65];
            ak_tohex(digest.bytes, 32, hex);
            fprintf(stderr, "%llu bytes, SHA-256 %s\n",
                    (unsigned long long)size, hex);
        }
        return APKG_OK;
    }
    if (!strcmp(argv[1], "verify-object") || !strcmp(argv[1], "push-verify")) {
        code = !strcmp(argv[1], "push-verify") ? ak_push_verify_command(argc, argv, &text) : ak_verify_command(argc, argv, &text, &e);
        report_error(e);
        apkg_error_free(e);
        if (!code)
            puts(text);
        else
            fprintf(stderr, "verification status=%d\n", (int)code);
        free(text);
        return (int)code;
    }
    if (!strcmp(argv[1], "archive-check")) {
        apkg_package *package = NULL;
        if (argc != 4)
            return APKG_INVALID;
        o.contract_version = APKG_CONTRACT_VERSION;
        o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
        o.root.data = argv[2];
        o.root.size = strlen(argv[2]);
        o.mode = APKG_WRITE;
        code = apkg_open(&o, &c, &e);
        if (!code) {
            apkg_text archive = {argv[3], strlen(argv[3])};
            code = apkg_package_import(c, archive, NULL, &package, &e);
        }
        if (!code)
            printf("{\"descriptor\":%s,\"signature\":%s}\n", package->raw,
                   package->signature);
        else
            report(code, NULL, e);
        apkg_package_free(package);
        apkg_error_free(e);
        apkg_close(c);
        return (int)code;
    }
    if (!strcmp(argv[1], "channel-validate")) {
        if (argc!=3) return APKG_INVALID;
        unsigned char *bytes=NULL; size_t size=0; ak_json object={0};
        if (ak_read(argv[2],&bytes,&size,AK_MAX)) code=errno==ENOMEM ? APKG_NOMEM : errno==EFBIG ? APKG_LIMIT : APKG_IO;
        else { int parsed=ak_json_parse(bytes,size,&object); code=parsed ? (parsed==-2 ? APKG_NOMEM : APKG_INVALID) : ak_channel_validate(&object);
            char *why=code && !parsed ? malloc(3*(size_t)AK_PATH) : NULL;
            if (why && ak_channel_problem(&object,why,3*(size_t)AK_PATH)) ak_fail(&e,code,"channel refused",why);
            free(why); }
        ak_json_free(&object); free(bytes); report(code,NULL,e); apkg_error_free(e); return code;
    }
    if (!strcmp(argv[1], "attestation-check")) {
        if (argc != 4) return APKG_INVALID;
        code=apkg_client_attestation(argv[2],argv[3],&text,&e);
        if (!code) puts(text); else report(code,NULL,e);
        apkg_client_text_free(text); apkg_error_free(e); return code;
    }
    if (!strcmp(argv[1], "source-save") || !strcmp(argv[1], "source-cache")) {
        int cached=!strcmp(argv[1],"source-cache");
        if (argc!=(cached ? 6 : 5)) return APKG_INVALID;
        const char *path=argv[cached ? 3 : 2], *endpoint=argv[cached ? 4 : 3], *identity=argv[cached ? 5 : 4];
        apkg_id id; if (ak_hex(identity,id.bytes,16)) return APKG_INVALID;
        apkg_snapshot *snapshot=NULL; apkg_channel *channel=NULL;
        code=cached ? apkg_client_channel_refresh(argv[2],endpoint,identity,0,NULL,&snapshot,&channel,&e) : APKG_OK;
        apkg_source_config *captured=NULL;
        if (!code) code=cached ? apkg_source_config_refresh(path,endpoint,&id,snapshot,channel,&captured,&e)
                              : apkg_source_config_save(path,endpoint,&id,channel,&e);
        apkg_source_config_free(captured);
        apkg_snapshot_free(snapshot); apkg_channel_free(channel);
        report(code,NULL,e); apkg_error_free(e); return code;
    }
    if (!strcmp(argv[1], "source-show") || !strcmp(argv[1], "source-outdated")) {
        int outdated=!strcmp(argv[1],"source-outdated");
        if ((!outdated && argc!=3) || (outdated && argc!=4 && argc!=5)) return APKG_INVALID;
        apkg_source_config *config=NULL;
        code=apkg_source_config_read(argv[outdated ? 3 : 2],&config,&e);
        if (!code && !outdated) {
            const apkg_source_config_view *v=apkg_source_config_get(config);
            char id[33]; ak_tohex(v->id.bytes,16,id);
            printf("endpoint %.*s\nchannel %s\nobservation %s\nfreshness unknown\n",(int)v->endpoint.size,v->endpoint.data,id,v->observation.size ? "retained" : "absent");
        } else if (!code) {
            apkg_snapshot *snapshot=NULL; apkg_channel *channel=NULL; apkg_update_summary *summary=NULL;
            code=apkg_source_config_open(config,argv[2],&snapshot,&channel,&e);
            if (!code) code=apkg_channel_summarize(snapshot,channel,&summary,&e);
            if (!code) code=apkg_update_summary_format(apkg_update_summary_get(summary),argc==5 ? argv[4] : NULL,&text,&e);
            if (!code) puts(text);
            apkg_client_text_free(text); apkg_update_summary_free(summary);
            apkg_snapshot_free(snapshot); apkg_channel_free(channel);
        }
        if (code) report(code,NULL,e);
        apkg_error_free(e); apkg_source_config_free(config); return code;
    }
    if (!strcmp(argv[1],"source-news") || !strcmp(argv[1],"news")) {
        int saved=!strcmp(argv[1],"source-news"),json=0,base=saved?4:6;
        if(argc!=base&&argc!=base+1)return APKG_INVALID;
        if(argc==base+1){if(strcmp(argv[base],"--json"))return APKG_INVALID;json=1;}
        apkg_source_config *config=NULL;apkg_snapshot *snapshot=NULL;apkg_channel *channel=NULL;apkg_news *news=NULL;
        code=apkg_source_config_read(argv[saved?3:5],&config,&e);
        if(!code)code=saved?apkg_source_config_open(config,argv[2],&snapshot,&channel,&e)
            :apkg_client_channel_refresh(argv[2],argv[3],argv[4],0,NULL,&snapshot,&channel,&e);
        if(!code){
            const apkg_source_config_view *v=apkg_source_config_get(config);
            if(!saved&&memcmp(v->id.bytes,apkg_channel_get(channel)->id.bytes,16))code=APKG_TRUST;
            if(!code)code=apkg_channel_news(snapshot,channel,
                saved?v->previous_observation:v->observation,saved?v->previous_signature:v->signature,&news,&e);
        }
        if(!code)code=apkg_news_format(news,json,&text,&e);
        if(!code)fputs(text,stdout);else report(code,NULL,e);
        apkg_client_text_free(text);apkg_news_free(news);apkg_snapshot_free(snapshot);apkg_channel_free(channel);
        apkg_source_config_free(config);apkg_error_free(e);return code;
    }
    if (!strcmp(argv[1], "recent") || !strcmp(argv[1], "source-recent")) {
        int saved = !strcmp(argv[1], "source-recent"), json = 0, seen_limit = 0, seen_since = 0;
        int base = saved ? 4 : 5;
        if (argc < base) return APKG_INVALID;
        apkg_recent_options options = {0}; options.limit = 25;
        for (int i = base; i < argc; i++) {
            if (!strcmp(argv[i], "--json") && !json) json = 1;
            else if (!strcmp(argv[i], "--builds") && !options.builds) options.builds = 1;
            else if (!strcmp(argv[i], "--since") && !seen_since && i+1 < argc) {
                seen_since = 1; i++; options.since = (apkg_text){argv[i],strlen(argv[i])};
                if (!ak_day_valid(options.since)) return APKG_INVALID;
            } else if (!strcmp(argv[i], "--limit") && !seen_limit && i+1 < argc) {
                seen_limit = 1; i++;
                if (!*argv[i]) return APKG_INVALID;
                for (const char *p=argv[i];*p;p++) if (*p<'0'||*p>'9') return APKG_INVALID;
                errno=0; char *end=NULL; unsigned long long n=strtoull(argv[i],&end,10);
                if (errno || n>4096) return APKG_LIMIT;
                if (*end) return APKG_INVALID;
                options.limit=n;
            } else return APKG_INVALID;
        }
        apkg_snapshot *snapshot=NULL; apkg_channel *channel=NULL; apkg_recent *recent=NULL;
        apkg_source_config *config=NULL;
        if (saved) {
            code=apkg_source_config_read(argv[3],&config,&e);
            if (!code) code=apkg_source_config_open(config,argv[2],&snapshot,&channel,&e);
        } else code=apkg_client_channel_refresh(argv[2],argv[3],argv[4],0,NULL,&snapshot,&channel,&e);
        if (!code) code=apkg_channel_recent(channel,&options,&recent,&e);
        if (!code) code=apkg_recent_format(recent,json,&text,&e);
        if (!code) fputs(text,stdout); else report(code,NULL,e);
        apkg_client_text_free(text); apkg_recent_free(recent);
        apkg_snapshot_free(snapshot); apkg_channel_free(channel); apkg_source_config_free(config);
        apkg_error_free(e); return code;
    }
    if (!strcmp(argv[1], "outdated")) {
        if (argc != 5 && argc != 6) return APKG_INVALID;
        code = apkg_client_outdated(argv[2], argv[3], argv[4], argc == 6 ? argv[5] : NULL, NULL, &text, &e);
        if (!code) puts(text); else report(code, NULL, e);
        apkg_client_text_free(text); apkg_error_free(e);
        return (int)code;
    }
    if (!strcmp(argv[1], "channel-inspect") ||
        !strcmp(argv[1], "channel-open") || !strcmp(argv[1], "channel-updates")) {
        if (argc != 5 && argc != 6)
            return APKG_INVALID;
        uint64_t floor = 0;
        if (argc == 6) {
            char *end;
            for (const char *q = argv[5]; *q; q++)
                if (*q < '0' || *q > '9')
                    return APKG_INVALID;
            errno = 0;
            floor = strtoull(argv[5], &end, 10);
            if (errno || !*argv[5] || *end)
                return APKG_INVALID;
        }
        code = !strcmp(argv[1], "channel-updates")
                   ? apkg_client_channel_updates(argv[2], argv[3], argv[4], floor, NULL, &text, &e)
                   : !strcmp(argv[1], "channel-open")
                   ? apkg_client_channel_query(argv[2], argv[3], argv[4], floor,
                                               NULL, &text, &e)
                   : ak_channel_inspect(argv[2], argv[3], argv[4], floor, 0,
                                        &text, &e);
        if (!code)
            puts(text);
        else
            report(code, NULL, e);
        free(text);
        apkg_error_free(e);
        return (int)code;
    }
    if (!strcmp(argv[1], "keygen") || !strcmp(argv[1], "key-public") ||
        !strcmp(argv[1], "sign-object") || !strcmp(argv[1], "push-sign")) {
        code = ak_author_command(argc, argv, &text, &e);
        report_error(e);
        if (!code)
            puts(text);
        else {
            /* The status alone says nothing to a person: with no error
             * object, what kind of refusal it was goes in words. */
            if (!e)
                fprintf(stderr, "apkg %s: %s\n", argv[1], authoring_reason(code));
            fprintf(stderr, "apkg %s stopped with status %d\n", argv[1], (int)code);
        }
        apkg_error_free(e);
        free(text);
        return (int)code;
    }
    if (!strcmp(argv[1], "source-inventory") ||
        !strcmp(argv[1], "source-entry")) {
        if (argc != 3)
            return APKG_INVALID;
        code = !strcmp(argv[1], "source-entry")
                   ? ak_source_entry(argv[2], &text, &e)
                   : ak_source_inventory(argv[2], &text, &e);
        if (!code)
            puts(text);
        else
            report(code, NULL, e);
        free(text);
        apkg_error_free(e);
        return (int)code;
    }
    if (!strcmp(argv[1], "folder") || !strcmp(argv[1], "run")) {
        if (argc != 4)
            goto done;
        if (!strcmp(argv[1], "folder")) {
            code = apkg_client_folder(argv[2], argv[3], &text, &e);
            if (!code)
                puts(text);
        } else
            code = apkg_client_run(argv[2], argv[3], &e);
        goto done;
    }
    if (!strcmp(argv[1], "flush")) {
        /* For installer scripts: what was written on PATH's volume reaches
         * the disk before the next step (ACTION_FLUSH on AROS, fsync of the
         * directory elsewhere). Fails when the volume cannot say so. */
        if (argc != 3) goto done;
        code = ak_sync_dir(argv[2])
                   ? ak_fail(&e, APKG_IO, "cannot write back the volume of", argv[2])
                   : APKG_OK;
        goto done;
    }
    if ((!strcmp(argv[1], "verify") || !strcmp(argv[1], "repair")) && argc >= 4 &&
        !strcmp(argv[3], "--all")) {
        /* Every installed package, named by the committed state (not by any
         * text meant for people): verify --all [--strict], repair --all
         * --yes. Repair stops at the first package it cannot repair. */
        int verify = !strcmp(argv[1], "verify"), strict = 0, yes = 0;
        for (int i = 4; i < argc; i++) {
            if (verify && !strict && !strcmp(argv[i], "--strict"))
                strict = 1;
            else if (!verify && !yes && !strcmp(argv[i], "--yes"))
                yes = 1;
            else
                goto done;
        }
        if (!verify && !yes)
            goto done;
        code = all_packages(argv[2], verify, strict, &e);
        goto done;
    }
    if (!strcmp(argv[1], "verify")) {
        /* --strict: a changed or missing file is a failure (scripts); an
         * edited configuration file is not. */
        int strict = argc == 5 && !strcmp(argv[4], "--strict");
        if (argc != 4 && !strict) goto done;
        apkg_verify_summary sum;
        code = apkg_client_verify_summary(argv[2], argv[3], NULL, &text, &sum, &e);
        if (!code) {
            puts(text);
            if (strict && (sum.changed || sum.missing))
                code = APKG_CONFLICT;
        }
        goto done;
    }
    if (!strcmp(argv[1], "requirements")) {
        if (argc != 6) goto done;
        code = apkg_client_requirements(argv[2], argv[3], argv[4], argv[5], &text, &e);
        if (!code) puts(text);
        goto done;
    }
    if (!strcmp(argv[1], "info")) {
        if (argc != 4 && argc != 5) goto done;
        code = apkg_client_info(argv[2], argv[3], argc == 5 ? argv[4] : NULL, &text, &e);
        if (!code) puts(text);
        goto done;
    }
    if (!strcmp(argv[1], "list") || !strcmp(argv[1], "show")) {
        if (argc != 3 && argc != 4)
            goto done;
        code =
            apkg_client_query(argv[2], argc == 4 ? argv[3] : NULL, &text, &e);
        if (!code)
            puts(text);
        goto done;
    }
    if (!strcmp(argv[1], "bundle-check") || !strcmp(argv[1], "run-bundle")) {
        if (argc != 4)
            goto done;
        if (!strcmp(argv[1], "bundle-check")) {
            code = apkg_bundle_check(argv[2], argv[3], &text, &e);
            if (!code)
                puts(text);
        } else {
            code = apkg_bundle_run(argv[2], argv[3], &e);
            if (!code)
                puts("launch_request=accepted");
        }
        goto done;
    }
    if (!strcmp(argv[1], "remove") || !strcmp(argv[1], "repair") ||
        !strcmp(argv[1], "upgrade") || !strcmp(argv[1], "rollback") ||
        !strcmp(argv[1], "rollback-last") ||
        !strcmp(argv[1], "rollback-package") ||
        !strcmp(argv[1], "resolve") || !strcmp(argv[1], "adopt") ||
        !strcmp(argv[1], "policy")) {
        if (argc < 4)
            goto done;
        const char *pool = NULL;
        int takeover = 0, yes = 0;
        for (int i = 4; i < argc; i += 2) {
            /* --yes: approve the plan without a second run (scripts). */
            if (!strcmp(argv[i], "--yes") && !yes && !confirmation &&
                (!strcmp(argv[1], "repair") || !strcmp(argv[1], "remove") ||
                 !strcmp(argv[1], "rollback-package"))) {
                yes = 1;
                i--;
                continue;
            }
            if (!strcmp(argv[i], "--takeover") && !takeover &&
                (!strcmp(argv[1], "upgrade") || !strcmp(argv[1], "resolve"))) {
                takeover = 1;
                i--;
                continue;
            }
            if (i + 1 >= argc)
                goto done;
            if (!strcmp(argv[i], "--confirm") && !confirmation)
                confirmation = argv[i + 1];
            else if (!pool &&
                     ((!strcmp(argv[i], "--pool") && !strcmp(argv[1], "resolve")) ||
                      (!strcmp(argv[i], "--evidence") && !strcmp(argv[1], "adopt"))))
                pool = argv[i + 1];
            else
                goto done;
        }
        apkg_client_action action =
            !strcmp(argv[1], "remove")     ? APKG_CLIENT_REMOVE
            : !strcmp(argv[1], "repair")   ? APKG_CLIENT_REPAIR
            : !strcmp(argv[1], "upgrade")  ? APKG_CLIENT_UPGRADE
            : !strcmp(argv[1], "rollback") ? APKG_CLIENT_ROLLBACK
            : !strcmp(argv[1], "rollback-last") ? APKG_CLIENT_ROLLBACK_LAST
            : !strcmp(argv[1], "rollback-package") ? APKG_CLIENT_ROLLBACK_PACKAGE
                                           : !strcmp(argv[1], "adopt") ? APKG_CLIENT_ADOPT
                                           : !strcmp(argv[1], "policy") ? APKG_CLIENT_POLICY
                                                                        : APKG_CLIENT_RESOLVE;
        code = takeover ? request(action, argv[2], argv[3], pool, 0, 1,
                                  confirmation, &r, &e)
                        : apkg_client_apply(action, argv[2], argv[3], pool,
                                            yes ? approve_all : confirm,
                                            (void *)confirmation, watching, &r, &e);
        goto done;
    }
    if (!strcmp(argv[1], "install")) {
        int takeover = 0;
        for (int i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--takeover") && !takeover)
                takeover = 1;
            else if (!strcmp(argv[i], "--confirm") && !confirmation &&
                     i + 1 < argc)
                confirmation = argv[++i];
            else
                goto done;
        }
        code = request(APKG_CLIENT_INSTALL, argv[2], argv[3], NULL, 0, takeover,
                       confirmation, &r, &e);
        goto done;
    }
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.root.data = argv[2];
    o.root.size = strlen(argv[2]);
    o.mode = !strcmp(argv[1], "inspect") ? APKG_READ : APKG_WRITE;
    code = apkg_open(&o, &c, &e);
    if (code)
        goto done;
    if (!strcmp(argv[1], "recover")) {
        if (argc != 3) {
            code = APKG_INVALID;
            goto done;
        }
        code = apkg_recover(c, NULL, &r, &e);
        goto done;
    }
    if (!strcmp(argv[1], "prune")) {
        uint64_t files = 0, bytes = 0;
        int all = argc == 4 && !strcmp(argv[3], "--all");
        if (argc != 3 && !all) {
            code = APKG_INVALID;
            goto done;
        }
        code = all ? apkg_store_prune_all(c, &files, &bytes, &e)
                   : apkg_store_prune(c, &files, &bytes, &e);
        if (!code)
            printf("pruned files=%llu bytes=%llu\n", (unsigned long long)files,
                   (unsigned long long)bytes);
        goto done;
    }
    if (!strcmp(argv[1], "root-export")) {
        /* root-export ROOT HOME STATE: what another volume needs to set this
         * root up again (apkg_root_export). */
        uint64_t objects = 0, bytes = 0;
        if (argc != 5) {
            code = APKG_INVALID;
            goto done;
        }
        code = apkg_root_export(c, argv[3], argv[4], &objects, &bytes, &e);
        if (!code)
            printf("exported objects=%llu bytes=%llu\n", (unsigned long long)objects,
                   (unsigned long long)bytes);
        goto done;
    }
    code = apkg_snapshot_read(c, &s, &e);
    if (code)
        goto done;
    if (!strcmp(argv[1], "inspect")) {
        const apkg_root_view *v = apkg_snapshot_root(s);
        if (argc != 3) {
            code = APKG_INVALID;
            goto done;
        }
        printf("root_state=%d installed=%llu generation=%llu\n", (int)v->state,
               (unsigned long long)apkg_snapshot_installed_count(s),
               (unsigned long long)v->generation.value);
        goto done;
    }
    if (strcmp(argv[1], "init") || (argc != 5 && argc != 6 && argc != 7)) {
        unknown = strcmp(argv[1], "init") != 0;
        code = APKG_INVALID;
        goto done;
    }
    if (ak_read(argv[4], &policy, &size, AK_MAX)) {
        code = APKG_IO;
        goto done;
    }
    {
        apkg_text target = {argv[3], strlen(argv[3])};
        apkg_bytes seed = {policy, size};
        code = apkg_plan_initialize(c, s, target, seed, &p, &e);
    }
    if (code)
        goto done;
    code = apkg_plan_format(p, &text);
    if (code)
        goto done;
    if (argc == 6) {
        if (strcmp(argv[5], "--yes")) {
            code = APKG_INVALID;
            goto done;
        }
        initialize_yes = 1;
    }
    if (argc == 7) {
        fprintf(stderr, "init has no --confirm: type the digest when asked, "
                        "or give --yes.\n");
        code = APKG_UNSUPPORTED;
        goto done;
    }
    puts(text);
    if (!initialize_yes) {
        if (!isatty(STDIN_FILENO)) {
            fprintf(stderr,
                    "Run init in a terminal to review the plan and type its digest, or use --yes to accept this target "
                    "and trust policy.\n");
            code = APKG_CANCELLED;
            goto done;
        }
        char expected[65], input[130];
        ak_tohex(apkg_plan_get(p)->plan_digest.bytes, 32, expected);
        fflush(stdout);
        fprintf(stderr, "To set up this drawer, type the plan digest shown above: ");
        if (!fgets(input, sizeof input, stdin)) {
            code = APKG_CANCELLED;
            goto done;
        }
        input[strcspn(input, "\r\n")] = 0;
        if (strcmp(input, expected)) {
            code = APKG_CANCELLED;
            goto done;
        }
    }
    code = apkg_plan_approve(c, p, &apkg_plan_get(p)->plan_digest, &a, &e);
    if (!code)
        code = apkg_execute(c, p, a, NULL, &r, &e);
done:
    progress_end();
    if (unknown)
        printf("apkg: unknown command '%s', or a drawer it works on is missing; see apkg --help-all\n", argv[1]);
    else
        report(code, r, e);
    apkg_client_text_free(text);
    free(policy);
    apkg_error_free(e);
    apkg_result_free(r);
    apkg_approval_free(a);
    apkg_plan_free(p);
    apkg_snapshot_free(s);
    apkg_close(c);
    return unknown ? 5 : (int)code;
}

#ifdef __AROS__
#include <exec/memory.h>
#include <dos/dosextens.h>
#include <exec/tasks.h>
#include <proto/exec.h>
/* The Shell gives a command a small stack unless someone typed Stack, and an
 * overrun on AROS is a Software Failure, not a refusal. The engine's frames
 * reach tens of KiB, so apkg runs on a stack of its own whenever the one it
 * was given is smaller, as the earlier pkg client does. */
#define APKG_STACK_BYTES (1024ul * 1024ul)
struct entry_args {
    int argc;
    char **argv;
};
/* A volume that is not there is an answer, not a question: without this DOS
 * opens "Please insert volume" and a script waits for good. The process is the
 * Shell's, so it gets its own setting back. */
static int apkg_quietly(int argc, char **argv) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR asks = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    int rc = apkg_main(argc, argv);
    me->pr_WindowPtr = asks;
    return rc;
}
static int apkg_start(int argc, char **argv) {
    int rc;
    /* apkg --system ...: this very program, whatever is installed. The
     * system's own update steps always run the program they were given. */
    if (argc > 1 && !strcmp(argv[1], "--system")) {
        argv[1] = argv[0];
        apkg_client_own_program("SYS:Packages", APKG_RELEASE);
        return apkg_quietly(argc - 1, argv + 1);
    }
    apkg_client_own_program("SYS:Packages", APKG_RELEASE);
    if (!(argc > 1 && !strncmp(argv[1], "system-", 7)) &&
        apkg_client_hand_over("SYS:Packages", "apkg", APKG_RELEASE, &rc))
        return rc;
    return apkg_quietly(argc, argv);
}
static IPTR on_own_stack(struct entry_args *a) {
    return (IPTR)apkg_start(a->argc, a->argv);
}
int main(int argc, char **argv) {
    struct Task *me = FindTask(NULL);
    struct StackSwapStruct sss;
    struct StackSwapArgs ssa;
    struct entry_args a;
    UBYTE *stack;
    int rc;
    if ((IPTR)me->tc_SPUpper - (IPTR)me->tc_SPLower >= APKG_STACK_BYTES)
        return apkg_start(argc, argv);
    stack = AllocVec(APKG_STACK_BYTES, MEMF_ANY);
    if (!stack) {
        fputs("apkg: not enough memory for its stack\n", stderr);
        return APKG_NOMEM;
    }
    a.argc = argc;
    a.argv = argv;
    sss.stk_Lower = stack;
    sss.stk_Upper = stack + APKG_STACK_BYTES;
    sss.stk_Pointer = sss.stk_Upper;
    ssa.Args[0] = (IPTR)&a;
    rc = (int)NewStackSwap(&sss, (LONG_FUNC)on_own_stack, &ssa);
    FreeVec(stack);
    return rc;
}
#else
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--system")) {
        argv[1] = argv[0];
        argc--, argv++;
    }
    return apkg_main(argc, argv);
}
#endif
