/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak */
/* What the user asked for while another operation ran. It holds the wish,
 * not a plan: when its turn comes the rows are read again, the engine plans
 * afresh, and a plan that is not what the user saw is shown first. */
#ifndef PM_QUEUE_H
#define PM_QUEUE_H
#include <stddef.h>
#include "pm_plan.h"
#include "pm_sources.h"

#define PM_QUEUE_MAX 32
typedef enum { PM_Q_INSTALL = 1, PM_Q_UPDATE, PM_Q_REMOVE } pm_qkind;
typedef struct {
    pm_qkind kind;
    char name[256], title[256];
    char version[96];               /* the row's when asked: offered, or for a removal installed */
    unsigned long long revision;
    char place[1024];               /* the drawer chosen for it, "" by the rules */
    int stale;                      /* to remove, and another version is installed by now */
} pm_qitem;
typedef struct {
    pm_qitem v[PM_QUEUE_MAX];
    int n;
    /* Since the queue was last empty: how many ended how, and why. */
    int done, failed, skipped;
    char trouble[900];
} pm_queue;

/* 0 added; 1 the same wish waits already; -1 it cannot wait (full, or the
   row does not offer it). An opposite wish for the same name replaces the
   one that waits. */
int pm_queue_add(pm_queue *, pm_qkind, const pm_app *, const char *title, const char *place);
/* The kind that waits for NAME, or 0. */
pm_qkind pm_queue_has(const pm_queue *, const char *name);
int pm_queue_drop(pm_queue *, const char *name);
/* The next wish that still fits the rows, in the order asked, taken out;
   0 when there is none. One that no longer fits is counted as skipped and
   said in `trouble`. */
int pm_queue_next(pm_queue *, const pm_apps *, pm_qitem *out);
/* An operation of the queue ended. WHY is for a failure. */
void pm_queue_ended(pm_queue *, const pm_qitem *, int ok, const char *why);
/* Whether the plan does just what was asked, in the version the user saw,
   so that it needs no second question. */
int pm_queue_plan_is(const pm_qitem *, const pm_plan *);
/* "Install Folio, Remove Wget and 3 more"; "" when nothing waits. */
void pm_queue_text(const pm_queue *, char *out, size_t n);
/* "3 done, 1 not done, 1 skipped". */
void pm_queue_result(const pm_queue *, char *out, size_t n);
#endif
