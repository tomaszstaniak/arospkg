/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * `--progress`: what a long command is doing, for a person who waits.
 *
 * Two sources feed one line. The engine's events say which step it is in
 * and, for downloads and the placing of files, how far. Reading, comparing
 * and copying in between have no events; there the files and bytes gone
 * through are counted (ak_work_watch), so no step stays silent.
 *
 * On a console the line is rewritten in place once a second. Elsewhere, in a
 * log, a new line comes every ten seconds. Included by main.c alone. */
#include <stdarg.h>
#include <unistd.h>
#ifdef __AROS__
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#endif
static struct {
    int on, live;   /* live: a console that takes a rewritten line */
    char step[96];  /* "Downloading aros-base" */
    uint64_t done, total;
    const char *unit;
    uint64_t files, bytes; /* gone through since the step began */
    long long began, last;
    size_t width;
#ifdef __AROS__
    BPTR console;
#endif
} shown;
static void progress_put(const char *text) {
#ifdef __AROS__
    if (shown.console) {
        FPuts(shown.console, (CONST_STRPTR)text);
        Flush(shown.console);
        return;
    }
#endif
    fputs(text, stderr);
    fflush(stderr);
}
static void progress_line(int now) {
    char line[200], out[260];
    long long t = pkg_fs_now_ms();
    if (!shown.on || (!now && t - shown.last < (shown.live ? 1000 : 10000)))
        return;
    shown.last = t;
    int n = snprintf(line, sizeof line, "%s", shown.step);
    if (shown.total && shown.done < shown.total) {
        if (!strcmp(shown.unit, "bytes"))
            n += snprintf(line + n, sizeof line - (size_t)n, ": %.1f of %.1f MiB (%d%%)", (double)shown.done / 1048576,
                          (double)shown.total / 1048576, (int)((double)shown.done * 100 / (double)shown.total));
        else
            n += snprintf(line + n, sizeof line - (size_t)n, ": %llu of %llu %s (%d%%)", (unsigned long long)shown.done,
                          (unsigned long long)shown.total, shown.unit,
                          (int)((double)shown.done * 100 / (double)shown.total));
    } else if (shown.files)
        n += snprintf(line + n, sizeof line - (size_t)n, ": %llu files, %.1f MiB gone through",
                      (unsigned long long)shown.files, (double)shown.bytes / 1048576);
    long long s = (t - shown.began) / 1000;
    n += snprintf(line + n, sizeof line - (size_t)n, ", %lld:%02lld", s / 60, s % 60);
    size_t pad = shown.live && shown.width > (size_t)n ? shown.width - (size_t)n : 0;
    if (pad > 40)
        pad = 40;
    snprintf(out, sizeof out, "%s%s%*s%s", shown.live ? "\r" : "", line, (int)pad, "", shown.live ? "" : "\n");
    shown.width = (size_t)n;
    progress_put(out);
}
static void progress_step(const char *what, const char *subject, size_t size) {
    char step[sizeof shown.step];
    if (size && subject)
        snprintf(step, sizeof step, "%s %.*s", what, size > 60 ? 60 : (int)size, subject);
    else
        snprintf(step, sizeof step, "%s", what);
    if (!strcmp(step, shown.step))
        return;
    strcpy(shown.step, step);
    shown.files = shown.bytes = shown.done = shown.total = 0;
}
static void progress_work(void *user, int file, uint64_t bytes) {
    (void)user;
    shown.files += (uint64_t)file;
    shown.bytes += bytes;
    progress_line(0);
}
static apkg_event_action progress_event(void *user, const apkg_event *ev) {
    (void)user;
    if (ev->kind != APKG_EVENT_PROGRESS)
        return APKG_CONTINUE;
    int files = ev->unit.size == 5 && !memcmp(ev->unit.data, "files", 5);
    const char *subject = ev->subject.data;
    size_t size = ev->subject.data ? ev->subject.size : 0;
    /* A step that names the root or a digest says nothing to a person. */
    if (size > 40 || (size && (memchr(subject, ':', size) || memchr(subject, '/', size))))
        size = 0;
    progress_step(ev->phase == APKG_PHASE_FETCH     ? "Fetching"
                  : ev->phase == APKG_PHASE_CHECK   ? "Checking"
                  : ev->phase == APKG_PHASE_STAGE   ? "Preparing"
                  : ev->phase == APKG_PHASE_RECOVER ? "Recovering"
                  : ev->phase == APKG_PHASE_COMMIT  ? "Finishing"
                  : files                           ? "Placing files"
                                                    : "Applying",
                  subject, size);
    if (ev->total.state == APKG_KNOWN && ev->total.value) {
        shown.done = ev->completed;
        shown.total = ev->total.value;
        shown.unit = files ? "files" : ev->unit.size == 5 ? "bytes" : "packages";
    }
    progress_line(0);
    return APKG_CONTINUE;
}
static const apkg_observer progress_observer = {progress_event, NULL, NULL};
/* Takes --progress off the command line and starts showing. */
static const apkg_observer *progress_begin(const char *command) {
    shown.on = 1;
    shown.began = pkg_fs_now_ms();
    shown.live = isatty(STDERR_FILENO);
#ifdef __AROS__
    /* stderr is the redirected output in a script that keeps a log; the
     * person watches the console. */
    struct Process *me = (struct Process *)FindTask(NULL);
    if (!shown.live && me->pr_ConsoleTask && (shown.console = Open((CONST_STRPTR)"*", MODE_NEWFILE)))
        shown.live = 1;
#endif
    progress_step(!strncmp(command, "verify", 6) || !strcmp(command, "repair") ? "Checking" : "Starting", NULL, 0);
    ak_work_watch(progress_work, NULL);
    progress_line(1);
    return &progress_observer;
}
static void progress_end(void) {
    if (!shown.on)
        return;
    ak_work_watch(NULL, NULL);
    if (shown.live)
        progress_put("\n");
#ifdef __AROS__
    if (shown.console)
        Close(shown.console);
    shown.console = BNULL;
#endif
    shown.on = 0;
}
