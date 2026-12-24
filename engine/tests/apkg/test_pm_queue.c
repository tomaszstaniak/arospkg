/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak */
#undef NDEBUG
#include "../../components/arospkg/src/pkgmanager/pm_queue.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static pm_app rows[4];
static pm_apps apps;
static void row(int i, const char *name, const char *has, const char *offered)
{
    pm_app *a = &rows[i];
    memset(a, 0, sizeof *a);
    strcpy(a->name, name);
    strcpy(a->version, offered);
    strcpy(a->installed_version, has);
    a->revision = a->installed_revision = 1;
    a->installed = has[0] != 0;
    a->action = !has[0] ? PM_ACT_INSTALL : strcmp(has, offered) ? PM_ACT_UPDATE : PM_ACT_INSTALLED;
}
int main(void)
{
    static pm_queue q;
    static pm_plan p;
    pm_qitem it;
    char text[200];
    apps.v = rows; apps.n = 4;
    row(0, "eza", "", "1.0"); row(1, "wget", "1.0", "1.0"); row(2, "folio", "1.0", "2.0"); row(3, "synchr", "", "3.0");
    assert(pm_queue_add(&q, PM_Q_INSTALL, &rows[0], "Eza", NULL) == 0);
    assert(pm_queue_add(&q, PM_Q_INSTALL, &rows[0], "Eza", NULL) == 1);
    assert(pm_queue_add(&q, PM_Q_INSTALL, &rows[1], "Wget", NULL) == -1);   /* is installed */
    assert(pm_queue_add(&q, PM_Q_REMOVE, &rows[1], "Wget", NULL) == 0);
    assert(pm_queue_add(&q, PM_Q_UPDATE, &rows[2], "Folio", NULL) == 0);
    assert(pm_queue_add(&q, PM_Q_INSTALL, &rows[3], "Synchr", "Work:Net") == 0);
    pm_queue_text(&q, text, sizeof text);
    assert(!strcmp(text, "Install Eza, Remove Wget, Update Folio and 1 more"));
    /* The opposite wish takes the place of the one that waits. */
    assert(pm_queue_add(&q, PM_Q_REMOVE, &rows[2], "Folio", NULL) == 0 && q.n == 4 && pm_queue_has(&q, "folio") == PM_Q_REMOVE);
    assert(pm_queue_drop(&q, "folio") == 1 && pm_queue_drop(&q, "folio") == 0 && !pm_queue_has(&q, "folio"));
    /* In order; the plan that is just the wish needs no question. */
    assert(pm_queue_next(&q, &apps, &it) && !strcmp(it.name, "eza"));
    p.n = 2; strcpy(p.v[0].name, "eza"); strcpy(p.v[0].version, "1.0"); p.v[0].revision = 1; p.v[0].selected = p.v[0].changed = 1;
    strcpy(p.v[1].name, "wget"); p.v[1].selected = 1;
    assert(pm_queue_plan_is(&it, &p));
    strcpy(p.v[0].version, "1.1"); assert(!pm_queue_plan_is(&it, &p));      /* another version than shown */
    strcpy(p.v[0].version, "1.0"); p.v[1].changed = 1; assert(!pm_queue_plan_is(&it, &p)); /* another package too */
    p.v[1].changed = 0; p.v[0].selected = 0; assert(!pm_queue_plan_is(&it, &p));           /* a removal */
    p.v[0].selected = 1; p.req_missing = 1; assert(!pm_queue_plan_is(&it, &p)); p.req_missing = 0;
    pm_queue_ended(&q, &it, 0, "no network");
    /* What no longer fits is left out and said; the next one goes on. */
    row(1, "wget", "", "1.0");
    assert(pm_queue_next(&q, &apps, &it) && !strcmp(it.name, "synchr") && !strcmp(it.place, "Work:Net"));
    pm_queue_ended(&q, &it, 1, NULL);
    assert(!pm_queue_next(&q, &apps, &it));
    pm_queue_result(&q, text, sizeof text);
    assert(!strcmp(text, "1 done, 1 not done, 1 skipped"));
    assert(!strcmp(q.trouble, "Install Eza: no network\nRemove Wget: it is not installed any more"));
    /* A removal: the engine's plan names what stays, and no version of what goes. */
    row(1, "wget", "1.0", "1.0"); row(0, "eza", "1.0", "1.0");
    assert(pm_queue_add(&q, PM_Q_REMOVE, &rows[1], "Wget", NULL) == 0 && pm_queue_next(&q, &apps, &it));
    memset(&p, 0, sizeof p);
    p.n = 2; strcpy(p.v[0].name, "eza"); strcpy(p.v[0].version, "1.0"); p.v[0].revision = 1; p.v[0].selected = 1;
    strcpy(p.v[1].name, "wget"); p.v[1].changed = 1; p.v[1].remove = 3;
    assert(pm_queue_plan_is(&it, &p));
    p.v[0].changed = 1; assert(!pm_queue_plan_is(&it, &p)); p.v[0].changed = 0;
    assert(pm_queue_add(&q, PM_Q_REMOVE, &rows[1], "Wget", NULL) == 0);
    strcpy(rows[1].installed_version, "1.1");
    assert(pm_queue_next(&q, &apps, &it) && !pm_queue_plan_is(&it, &p));     /* another version by now */
    /* A new round starts its own count. */
    row(0, "eza", "", "1.0");
    assert(pm_queue_add(&q, PM_Q_INSTALL, &rows[0], "", NULL) == 0 && !q.failed && !q.trouble[0] && !strcmp(q.v[0].title, "eza"));
    puts("queue: ok");
    return 0;
}
