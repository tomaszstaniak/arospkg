/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * What happens when PkgManager is updated: the check for a newer release,
 * the download, the hand-off to the apkg that replaces the files while this
 * window is closed (libpkg/selfup.h), and, in the new version, the takeover
 * of the applications arospkg 0.8 installed. The window's own part (its
 * buttons, requesters and texts on screen) is in main.c. */
#ifndef PM_SELFUP_H
#define PM_SELFUP_H
#include "job.h"

/* How this PkgManager was started, so that it can be started again alike. */
typedef struct {
    char program[PKG_MAXPATH], drawer[PKG_MAXPATH];
    char nonce[24];
    int wb, updates;
    const char *root, *system_root, *log;
    void (*say)(const char *fmt, ...);       /* the log */
} pm_self;

/* Jobs for the worker (job.run). j->su is the window's su_job. */
pkg_status pm_su_check(void *job, pkg_err *);
pkg_status pm_su_locate(void *job, pkg_err *);
pkg_status pm_su_stage(void *job, pkg_err *);
/* The applications of arospkg 0.8 in job.root, managed where they are, and
 * AROS Packages added as their source. common_record: "kept NAME" and
 * "left NAME REASON" lines, then "source ok" or "source WHY". */
pkg_status pm_takeover_job(void *job, pkg_err *);

/* 1 when ROOT has applications of 0.8 to take over, or a takeover that was
 * cut off. */
/* A takeover could not reach AROS Packages; adding it is owed. */
int pm_source_due(const char *root);
int pm_takeover_due(const char *root, const char *state);
/* The report in the user's words. `lead`, when given, comes first. */
void pm_takeover_text(const char *report, const char *root, const char *lead, char *out, size_t n);

/* What the check found, for About; returns 1 when an update can be made. */
int pm_su_check_text(const su_job *, const pkg_release *, const char *version, char *out, size_t n);
/* What Proceed will do. */
void pm_su_plan_text(const su_job *, const char *version, char *out, size_t n);
/* Leave the update in st to an apkg and return 0: the window then quits.
 * Otherwise -1, and why. */
int pm_su_hand_off(const pm_self *, su_job *, const su_stage *st, char *why, size_t n);
#endif
