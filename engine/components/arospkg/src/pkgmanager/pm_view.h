/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The ARexx answers about a package and about updates, with the fields and
 * the values of arospkg 0.8, for an installed package and for one that is
 * only offered. They come from the same reading of the root as the Shell's
 * apkg show, requires and outdated (src/apkg/view.h). */
#ifndef PM_VIEW_H
#define PM_VIEW_H
#include <stddef.h>

/* RC 0 with the answer in `out`, else an ARexx RC with "CODE text" there. A
   field INFO does not have is -1. */
int pm_view_info(const char *root, const char *id, const char *field, char *out, size_t n);
int pm_view_requirements(const char *root, const char *id, char *out, size_t n);
int pm_view_outdated(const char *root, char *out, size_t n);
/* The three keep what they read for the next question; forget it when the
   drawer may have changed. */
void pm_view_forget(void);
/* INFO's fields, and 1 when `name` (of `len` bytes) is one of them. */
const char *pm_view_fields(void);
int pm_view_has_field(const char *name, size_t len);
/* The error code of a job for an engine status; `message` is the engine's. */
const char *pm_view_error_code(int status, const char *message, int run);
/* A verification report in one line, as 0.8 gave it: "N as installed, N
   changed locally, N missing, N not the package's". 0 when it has counts. */
int pm_view_verified(const char *report, char *out, size_t n);
/* A drawer that arospkg 0.8 still manages, after "Not now": what is in it and
   in its catalogue, as the answer of a search and as installed lines
   (pm_apps_build), read as the Shell reads it. malloc'd; NULL: not such a
   drawer, or it cannot be read. */
char *pm_view_legacy_search(const char *root);
char *pm_view_legacy_installed(const char *root);
/* What still works there without importing. verify: the report, malloc'd, as
   the engine words one. verify and refresh return an engine status with the
   reason in `why`; folder returns 0 or -1. */
int pm_view_legacy_verify(const char *root, const char *id, char **report, char *why, size_t n);
int pm_view_legacy_folder(const char *root, const char *id, char *folder, size_t size, char *why, size_t n);
int pm_view_legacy_refresh(const char *root, char *why, size_t n);
int pm_view_may_be_archive(const char *authority);
/* The rows of AROS Archives (view_archive_rows in src/apkg/view.h), malloc'd,
   or NULL. all: those for other systems too. */
char *pm_view_archive_rows(const char *root, int all);
/* Download an archive of AROS Archives into `drawer`, or unpack it into a new
   drawer there. `how` says where it is, with its SHA-256. An engine status,
   with the reason in `why`. */
struct apkg_observer;
int pm_view_archive_get(const char *root, const char *id, int unpack, const char *drawer, const struct apkg_observer *,
                        char *how, size_t size, char *why, size_t n);
/* Start an installed application, in either kind of drawer. A Shell program
   gets a console window of its own and nobody waits for its end. `how` says
   what was started, or that it runs already, or that the start was not
   confirmed. An engine status; APKG_UNSUPPORTED for a program that cannot be
   started. */
int pm_view_run(const char *root, const char *id, char *how, size_t size, char *why, size_t n);
#endif
