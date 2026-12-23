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
/* INFO's fields, and 1 when `name` (of `len` bytes) is one of them. */
const char *pm_view_fields(void);
int pm_view_has_field(const char *name, size_t len);
/* The error code of a job for an engine status; `message` is the engine's. */
const char *pm_view_error_code(int status, const char *message, int run);
/* A verification report in one line, as 0.8 gave it: "N as installed, N
   changed locally, N missing, N not the package's". 0 when it has counts. */
int pm_view_verified(const char *report, char *out, size_t n);
#endif
