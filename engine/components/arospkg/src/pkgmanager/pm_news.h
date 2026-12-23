/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * What the last refresh brought, on the window's rows and in words. The
 * record is the engine's, one for the Shell and the window
 * (apkg_client_last_update); it is read here with libpkg's reader, and
 * nothing is recorded here. Also which sources the last refresh did not
 * reach. Plain C, so the host tests read the same code the window runs. */
#ifndef PM_NEWS_H
#define PM_NEWS_H
#include "pm_sources.h"

typedef struct {
    int  recorded;                  /* there is a record */
    int  first;                     /* the first catalogue here: nothing is called new */
    char when[32];                  /* the refresh, as recorded */
    char first_why[200];
    int  apps, builds, updated;     /* new applications, new builds for this system, new versions */
    int  updated_installed;         /* of those versions, for what is installed here */
    int  listed;                    /* how many of them are rows of the list */
} pm_last;

/* Read the record (NULL or unreadable: none) and mark the rows it names:
   last_kind and last_rank, the order of the view "Last refresh". */
void pm_last_apply(const char *json, pm_apps *, pm_last *out);
/* "new", "back", "new build", "updated" or "added", for a marked row. */
const char *pm_last_word(const pm_app *);
/* After a refresh: what it brought, updates of installed applications apart
   from the rest. `done` is what was refreshed ("Refreshed X"). */
void pm_last_done(const pm_last *, const char *done, char *out, size_t n);
/* The line under the list in the view "Last refresh" with `shown` rows. */
void pm_last_line(const pm_last *, int shown, char *out, size_t n);

/* Sources a refresh could not read, kept until one can. */
typedef struct {
    int n;
    struct { char name[PM_SOURCE_NAME]; int refused; } v[PM_SOURCES_MAX];
} pm_trouble;
/* Take a refresh report (NAME RESULT FETCHED PUBLISHED SEQUENCE DETAIL):
   sources it names as offline or refused are added, the others cleared. */
void pm_trouble_note(pm_trouble *, const char *report);
/* 0 none, 1 offline, 2 refused. */
int  pm_trouble_of(const pm_trouble *, const char *name);
/* What is wrong with the enabled sources of `s` in words, "" when nothing. */
void pm_trouble_words(const pm_trouble *, const pm_sources *s, char *out, size_t n);
#endif
