/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * See pm_selfup.h. The hand-off is arospkg 0.8's, unchanged: an older
 * window hands its update to this version's apkg and the other way round. */
#include "pm_selfup.h"
#include "../libpkg/util.h"
#include "../libpkg/internal.h"
#include "apkg_client.h"
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------- the worker's */

static void outcome(job *j, pkg_status st)
{
    j->done->common_status = st == PKG_OK ? APKG_OK : st == PKG_E_CANCELLED ? APKG_CANCELLED
                           : st == PKG_E_LOCKED ? APKG_BUSY : st == PKG_E_NETWORK ? APKG_NETWORK
                           : st == PKG_E_NOMEM ? APKG_NOMEM : APKG_IO;
}

static void on_progress(void *user, const pkg_progress_ev *ev, int *cancel)
{
    job *j = user;
    pm_msg *m = AllocVec(sizeof *m, MEMF_PUBLIC | MEMF_CLEAR);
    if (m) {
        int fetch = ev->phase && !strcmp(ev->phase, "download");
        m->kind = PM_COMMON_PROGRESS;
        m->seq = j->seq;
        m->common_phase = fetch ? APKG_PHASE_FETCH : APKG_PHASE_CHECK;
        m->common_done = ev->done;
        m->common_total = ev->total;
        m->common_total_known = ev->total != 0;
        m->can_cancel = ev->can_cancel;
        snprintf(m->common_unit, sizeof m->common_unit, "%s", fetch ? "bytes" : "");
        snprintf(m->common_subject, sizeof m->common_subject, "apkg and PkgManager");
        m->msg.mn_Length = sizeof *m;
        PutMsg(j->reply, &m->msg);
    }
    *cancel = j->cancel;
}

pkg_status pm_su_check(void *arg, pkg_err *e)
{
    job *j = arg;
    pkg_status st = pkg_release_check(su_base(), NULL, j->current, &j->done->rel, e);
    if (st == PKG_OK) {
        /* The whole installation, so that an update is offered when only
           apkg or a copy of it is behind. */
        pkg_err e2;
        memset(&e2, 0, sizeof e2);
        j->su->located = su_locate(j->su->program, 0, j->root, NULL, &j->su->in, &j->su->where,
                                   &j->su->facts, &e2) == PKG_OK;
    }
    outcome(j, st);
    return st;
}

pkg_status pm_su_locate(void *arg, pkg_err *e)
{
    job *j = arg;
    su_job *s = j->su;
    pkg_status st = su_locate(s->program, 0, j->root, NULL, &s->in, &s->where, &s->facts, e);
    s->c_path[0] = 0;
    if (st == PKG_OK) {
        /* Refused before the first question, and before anything is fetched. */
        char line[160], why[700];
        int may = su_may_update(&s->in, line, sizeof line, why, sizeof why);
        if (may != SU_FREE) st = pkg_fail(e, may == SU_OWNED ? PKG_E_CONFLICT : PKG_E_IO, line, why, "");
    }
    if (st == PKG_OK && s->in.home != SU_HOME_NONE)
        su_unrecorded_c_apkg(&s->in, s->c_path, sizeof s->c_path, s->c_version, sizeof s->c_version);
    outcome(j, st);
    return st;
}

pkg_status pm_su_stage(void *arg, pkg_err *e)
{
    job *j = arg;
    su_job *s = j->su;
    pkg_status st;
    if ((st = su_precheck(&s->in, j->root, 1, e)) == PKG_OK
        && (st = su_release(NULL, NULL, &s->rel, e)) == PKG_OK)
        st = su_stage_release(&s->in, &s->rel, NULL, s->stage_dir, on_progress, j, &s->st, e);
    outcome(j, st);
    return st;
}

static int agree(void *user, const apkg_plan *plan, const char *text)
{
    (void)user; (void)plan; (void)text;
    return 1;
}

static void error_words(const apkg_error *e, int status, char *out, size_t n)
{
    const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
    if (v && v->message.size)
        snprintf(out, n, "%.*s%s%.*s", (int)v->message.size, v->message.data, v->subject.size ? ": " : "",
                 (int)v->subject.size, v->subject.data ? v->subject.data : "");
    else snprintf(out, n, "status %d", status);
    out[strcspn(out, "\r\n")] = 0;
}

pkg_status pm_takeover_job(void *arg, pkg_err *e)
{
    job *j = arg;
    char *text = NULL, why[300] = "";
    apkg_error *err = NULL;
    apkg_result *r = NULL;
    apkg_observer observer = {pm_job_progress, j, NULL};
    apkg_status code = apkg_client_takeover(j->root, NULL, &observer, &text, &err);
    size_t n;
    j->done->common_status = code;
    if (code != APKG_OK) {
        e->status = PKG_E_IO;
        error_words(err, (int)code, e->summary, sizeof e->summary);
        apkg_error_free(err);
        apkg_client_text_free(text);
        return PKG_E_IO;
    }
    apkg_error_free(err); err = NULL;
    /* The applications are managed from here on, whatever the network says. */
    apkg_client_import_postpone(j->root, 0, NULL);
    code = apkg_client_packages_setup(j->root, NULL, NULL, NULL, agree, NULL, NULL, &r, &err);
    if (code != APKG_OK) error_words(err, (int)code, why, sizeof why);
    apkg_error_free(err);
    apkg_result_free(r);
    n = (text ? strlen(text) : 0) + sizeof why + 16;
    if ((j->done->common_record = AllocVec(n, MEMF_PUBLIC)))
        snprintf(j->done->common_record, n, "%ssource %s\n", text ? text : "", code == APKG_OK ? "ok" : why);
    apkg_client_text_free(text);
    return PKG_OK;
}

/* ----------------------------------------------------------------- words */

int pm_source_due(const char *root)
{
    char mark[PKG_MAXPATH];
    u_join(mark, sizeof mark, root, ".apkg-legacy/source-due");
    return u_exists(mark);
}

int pm_takeover_due(const char *root, const char *state)
{
    char mark[PKG_MAXPATH];
    if (!strcmp(state, "legacy")) return 1;
    u_join(mark, sizeof mark, root, ".apkg-legacy/takeover");
    return u_exists(mark);
}

void pm_takeover_text(const char *report, const char *root, const char *lead, char *out, size_t n)
{
    const char *p;
    size_t k = 0;
    int kept = 0, left = 0;
    char source[300] = "ok";
    for (p = report; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (!strncmp(p, "kept ", 5)) kept++;
        else if (!strncmp(p, "left ", 5)) left++;
        else if (!strncmp(p, "source ", 7)) snprintf(source, sizeof source, "%.*s", (int)strcspn(p + 7, "\n"), p + 7);
    }
    out[0] = 0;
    if (lead && lead[0]) k = (size_t)snprintf(out, n, "%s\n\n", lead);
    if (k < n) {
        if (kept) k += (size_t)snprintf(out + k, n - k, "Imported %d application%s from %s.",
                                        kept, kept == 1 ? "" : "s", root);
        else k += (size_t)snprintf(out + k, n - k, "No applications were imported from %s.", root);
    }
    if (kept && k < n)
        k += (size_t)snprintf(out + k, n - k, "\n\nTo return to arospkg 0.8, run in a Shell:\n  apkg migrate back %s%s%s",
                              strchr(root, ' ') ? "\"" : "", root, strchr(root, ' ') ? "\"" : "");
    if (left && k < n) {
        int shown = 0;
        k += (size_t)snprintf(out + k, n - k, "\n\nNot imported (their files were left as they are):");
        for (p = report; p && *p && k < n; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
            if (!strncmp(p, "left ", 5) && shown++ < 8)
                k += (size_t)snprintf(out + k, n - k, "\n  %.*s", (int)strcspn(p + 5, "\n"), p + 5);
        if (left > 8 && k < n) k += (size_t)snprintf(out + k, n - k, "\n  and %d more", left - 8);
    }
    if (strcmp(source, "ok") && k < n)
        snprintf(out + k, n - k, "\n\nAROS Packages was not added: %s\nPkgManager will try again the next time it starts.", source);
}

int pm_su_check_text(const su_job *s, const pkg_release *r, const char *version, char *out, size_t n)
{
    const su_install *in = &s->in;
    int older = 0, current = 0, newer = 0, i, shown = 0;
    size_t k;
    if (r->found != 1) {
        snprintf(out, n, "The latest release (%s) is not available for %s.\nInstalled: PkgManager %s",
                 r->other_version[0] ? r->other_version : "?", r->target, version);
        return 0;
    }
    k = (size_t)snprintf(out, n, "Latest release: %s\n", r->version);
    if (s->located) {
        /* Files a package lists: replacing them here would have its records
           say something else than the disk. */
        char line[160], why[700];
        const char *owner = in->self.owner[0] ? in->self.owner : NULL;
        int may = su_may_update(in, line, sizeof line, why, sizeof why);
        if (may == SU_OWNED && owner && in->self.owner_system) {
            if (k < n) snprintf(out + k, n - k, "PkgManager %s is part of this AROS system (package %s)\n"
                                                "and is updated with the system. See System Updates.\n"
                                                "To use a newer version before the next system update, install the "
                                                "package apkg.",
                                version, owner);
            return 0;
        }
        if (may != SU_FREE) {
            line[0] = (char)toupper((unsigned char)line[0]);
            if (k < n) snprintf(out + k, n - k, "%s.\n%s", line, why);
            return 0;
        }
    }
    if (s->located && s->where.kind == SU_WHERE_HOME) {
        int pkg_current = in->home == SU_HOME_MANAGED && in->managed_version[0]
                          && pkg_release_vercmp(in->managed_version, r->version) >= 0;
        for (i = 0; i < in->n; i++) {
            const su_file *f = &in->f[i];
            const char *w;
            if (f->role != SU_APKG && f->role != SU_PKGMANAGER) continue;
            if (f->owner[0]) continue;      /* a copy that is a package's */
            w = su_state_word(f, r->version);
            if (!(pkg_current && !f->copy)) {
                if (!strcmp(w, "older") || !strcmp(w, "unknown")) older++;
                if (!strcmp(w, "current")) current++;
                if (!strcmp(w, "newer")) newer++;
            }
            if (k < n)
                k += (size_t)snprintf(out + k, n - k, "%s%s %s (%s)", shown++ ? ", " : "",
                                      f->copy ? (const char *)FilePart((STRPTR)f->path) : su_role_name(f->role),
                                      f->version[0] ? f->version : "?", w);
        }
        if (su_managed_behind(in, r->version)) older++;
        if (in->home == SU_HOME_MANAGED && in->managed_version[0]
            && pkg_release_vercmp(in->managed_version, r->version) > 0) newer++;
    } else if (r->cmp < 0) older++;
    else if (r->cmp > 0) newer++;
    if (k < n)
        snprintf(out + k, n - k, "\n%s", su_verdict(older, current, newer));
    return !newer && older > 0;
}

void pm_su_plan_text(const su_job *s, const char *version, char *out, size_t n)
{
    const su_install *in = &s->in;
    int i;
    size_t k = (size_t)snprintf(out, n, "\33bUpdate apkg and PkgManager from %s to %s\33n\n\n"
                                "PkgManager will close and restart after the update.\n"
                                "Your applications, settings and icons are kept.\n\n", version, s->st.version);
    if (s->st.managed && k < n)
        k += (size_t)snprintf(out + k, n - k, "The package arospkg in %s is replaced as an upgrade (%s -> %s).\n\n",
                              in->root, in->managed_version, s->st.version);
    if (k < n) k += (size_t)snprintf(out + k, n - k, "In %s:\n  ", in->drawer);
    for (i = 0; i < in->n && k < n; i++)
        if (in->f[i].act == SU_REPLACE && !in->f[i].copy)
            k += (size_t)snprintf(out + k, n - k, "%s ", su_role_name(in->f[i].role));
    for (i = 0; i < in->n && k < n; i++)
        if (in->f[i].act == SU_REPLACE && in->f[i].copy)
            k += (size_t)snprintf(out + k, n - k, "\nAlso %s (%s)", in->f[i].path, in->f[i].version[0] ? in->f[i].version : "?");
    if (k < n && !s->st.managed) snprintf(out + k, n - k, "\n\nPrevious versions of replaced files are kept with the suffix .old.");
}

/* ------------------------------------------------------------- hand-off */

/* One Shell argument, quoted as ReadArgs reads it back. */
static void quote(char *out, size_t n, const char *arg)
{
    size_t k = 0;
    if (n < 3) { if (n) out[0] = 0; return; }
    out[k++] = '"';
    for (; *arg && k + 3 < n; arg++) {
        if (*arg == '"' || *arg == '*') out[k++] = '*';
        out[k++] = *arg;
    }
    out[k++] = '"';
    out[k] = 0;
}

static BPTR temp_lock(void) { return Lock((CONST_STRPTR)(u_exists("T:") ? "T:" : "RAM:"), SHARED_LOCK); }

/* Run a command and give back what it printed. It gets no copy of this
   program's home drawer: that lock would stay until a restart, on the very
   drawer that is about to be replaced. */
static int output_of(const pm_self *me_, const char *cmd, char *out, size_t n)
{
    char file[64], *t;
    struct Process *me = (struct Process *)FindTask(NULL);
    BPTR o, in, home, td, old;
    LONG rc;
    snprintf(file, sizeof file, "%sarospkg-proto-%s", u_exists("T:") ? "T:" : "RAM:", me_->nonce);
    if (!(o = Open((CONST_STRPTR)file, MODE_NEWFILE))) return -1;
    if (!(in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE))) { Close(o); return -1; }
    td = temp_lock();
    home = me->pr_HomeDir; me->pr_HomeDir = BNULL;
    old = td ? CurrentDir(td) : BNULL;
    rc = SystemTags((CONST_STRPTR)cmd, SYS_Output, (IPTR)o, SYS_Input, (IPTR)in, TAG_DONE);
    if (td) { CurrentDir(old); UnLock(td); }
    me->pr_HomeDir = home;
    Close(in);
    Close(o);
    t = u_read_all(file, NULL);
    u_delete(file);
    if (rc != 0 || !t) { free(t); return -1; }
    snprintf(out, n, "%s", t);
    free(t);
    return 0;
}

/* Whether the apkg at `path` can finish this window's update. Only
   --version is asked first: an apkg before 0.7.0 takes any other request as
   a command. One that does not name the protocol there is asked for it. */
static int speaks(const pm_self *me, const char *path, char *why, size_t n)
{
    char q[PKG_MAXPATH + 8], cmd[PKG_MAXPATH + 64], out[1024], want[40], ver[40] = "";
    const char *p;
    quote(q, sizeof q, path);
    snprintf(cmd, sizeof cmd, "%s --version", q);
    if (output_of(me, cmd, out, sizeof out) != 0) { snprintf(why, n, "no answer to --version"); return 0; }
    if (!strncmp(out, "apkg ", 5)) snprintf(ver, sizeof ver, "%.*s", (int)strcspn(out + 5, "\r\n"), out + 5);
    if ((p = strstr(out, "self-update protocol "))) {
        if (atoi(p + 21) == SU_PROTOCOL) return 1;
        snprintf(why, n, "apkg %s, protocol %d", ver, atoi(p + 21));
        return 0;
    }
    if (!ver[0] || pkg_release_vercmp(ver, "0.7.0") < 0) { snprintf(why, n, "apkg %s", ver[0] ? ver : "?"); return 0; }
    snprintf(want, sizeof want, "arospkg-self-update %d", SU_PROTOCOL);
    snprintf(cmd, sizeof cmd, "%s self-update --protocol", q);
    if (output_of(me, cmd, out, sizeof out) == 0) {
        out[strcspn(out, "\r\n")] = 0;
        if (!strcmp(out, want)) return 1;
    }
    snprintf(why, n, "apkg %s", ver);
    return 0;
}

/* The apkg that finishes the update: the installation's own, the new one
   just checked, or after an interruption one of those beside it. */
static int helper(const pm_self *me, const su_job *s, const su_stage *st, char *out, size_t n)
{
    char cand[5][PKG_MAXPATH], why[80];
    int i;
    u_join(cand[0], PKG_MAXPATH, s->in.drawer, "apkg");
    u_join(cand[1], PKG_MAXPATH, st->dir, "new/apkg");
    u_join(cand[2], PKG_MAXPATH, s->in.drawer, "apkg.new");
    u_join(cand[3], PKG_MAXPATH, s->in.drawer, "apkg.old");
    snprintf(cand[4], PKG_MAXPATH, "C:apkg");
    for (i = 0; i < 5; i++) {
        if ((!st->dir[0] && i == 1) || !u_exists(cand[i])) continue;
        if (speaks(me, cand[i], why, sizeof why)) { snprintf(out, n, "%s", cand[i]); return 0; }
        me->say("self-update: %s does not read this hand-off (%s)", cand[i], why);
    }
    return -1;
}

int pm_su_hand_off(const pm_self *me, su_job *s, const su_stage *st, char *why, size_t n)
{
    su_restart rs;
    pkg_err e;
    char with[PKG_MAXPATH], file[PKG_MAXPATH + 16], q[PKG_MAXPATH + 8], qf[PKG_MAXPATH + 24], cmd[2 * PKG_MAXPATH + 64];
    struct Process *p = (struct Process *)FindTask(NULL);
    BPTR t, old, home, nin, nout;
    LONG rc;
    size_t k;

    memset(&rs, 0, sizeof rs); memset(&e, 0, sizeof e);
    if (helper(me, s, st, with, sizeof with) != 0) {
        snprintf(why, n, "The apkg of this installation cannot finish an update started here.\nUpdate from a Shell: apkg self-update");
        return -1;
    }
    rs.wb = me->wb;
    snprintf(rs.program, sizeof rs.program, "%s", me->program);
    snprintf(rs.root, sizeof rs.root, "%s", me->root);
    rs.task = (unsigned long)(IPTR)p;
    if (p->pr_CLI) rs.module = (unsigned long)(IPTR)((struct CommandLineInterface *)BADDR(p->pr_CLI))->cli_Module;
    snprintf(rs.nonce, sizeof rs.nonce, "%s", me->nonce);
    /* Started again as it was started now: the same root and options. */
    k = (size_t)snprintf(rs.args, sizeof rs.args, "--after-update");
    if (strcmp(me->root, "SYS:Packages")) { quote(q, sizeof q, me->root); k += (size_t)snprintf(rs.args + k, sizeof rs.args - k, " --root %s", q); }
    if (me->log[0] && k < sizeof rs.args) { quote(q, sizeof q, me->log); k += (size_t)snprintf(rs.args + k, sizeof rs.args - k, " --log %s", q); }
    if (me->updates && k < sizeof rs.args) snprintf(rs.args + k, sizeof rs.args - k, " --updates");
    u_join(file, sizeof file, st->dir, "handoff.json");
    if (su_handoff_save(file, &s->in, st, &rs, &e) != PKG_OK) { snprintf(why, n, "%s\n%s", e.summary, e.detail); return -1; }
    quote(q, sizeof q, with);
    quote(qf, sizeof qf, file);
    snprintf(cmd, sizeof cmd, "%s self-update --apply %s", q, qf);
    nin = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    nout = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    t = nin && nout ? temp_lock() : BNULL;
    rc = -1;
    if (t) {
        home = p->pr_HomeDir; p->pr_HomeDir = BNULL;
        old = CurrentDir(t);
        rc = SystemTags((CONST_STRPTR)cmd, SYS_Input, (IPTR)nin, SYS_Output, (IPTR)nout,
                        SYS_Asynch, TRUE, NP_StackSize, 262144, TAG_DONE);
        CurrentDir(old);
        p->pr_HomeDir = home;
        UnLock(t);
    }
    if (rc == -1) {
        if (nin) Close(nin);
        if (nout) Close(nout);
        snprintf(why, n, "Could not start apkg to finish the update.");
        return -1;
    }
    me->say("self-update: handed to %s (%s); quitting", with, file);
    return 0;
}
