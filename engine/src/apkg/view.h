/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The calls of arospkg 0.8's library (libpkg/pkg.h) that its Shell front end
 * makes, answered from ak_day (everyday.h) and carried out by the engine.
 * The names, results and wording are 0.8.8's; index_path is NULL for the
 * catalogue of the root, or a file the user named. */
#ifndef APKG_VIEW_H
#define APKG_VIEW_H
/* The release build also links 0.8's own functions of these names: its
 * self-update still keeps the record of a root 0.8 manages. */
#define pkg_abi view_pkg_abi
#define pkg_abi_override view_pkg_abi_override
#define pkg_abi_show_all view_pkg_abi_show_all
#define pkg_arch view_pkg_arch
#define pkg_can_rollback view_pkg_can_rollback
#define pkg_can_upgrade view_pkg_can_upgrade
#define pkg_close view_pkg_close
#define pkg_days_ago view_pkg_days_ago
#define pkg_details_get view_pkg_details_get
#define pkg_doctor view_pkg_doctor
#define pkg_dry_run view_pkg_dry_run
#define pkg_info view_pkg_info
#define pkg_install_plan_json view_pkg_install_plan_json
#define pkg_install_plan_run view_pkg_install_plan_run
#define pkg_installed view_pkg_installed
#define pkg_last_removal view_pkg_last_removal
#define pkg_list view_pkg_list
#define pkg_news_last view_pkg_news_last
#define pkg_open view_pkg_open
#define pkg_open_folder view_pkg_open_folder
#define pkg_pending_txns view_pkg_pending_txns
#define pkg_plan_install view_pkg_plan_install
#define pkg_query view_pkg_query
#define pkg_recent view_pkg_recent
#define pkg_recovery_counts view_pkg_recovery_counts
#define pkg_relations_get view_pkg_relations_get
#define pkg_remove view_pkg_remove
#define pkg_replacements_finished view_pkg_replacements_finished
#define pkg_requirements view_pkg_requirements
#define pkg_rollback view_pkg_rollback
#define pkg_search view_pkg_search
#define pkg_self_sha256 view_pkg_self_sha256
#define pkg_set_abi_override view_pkg_set_abi_override
#define pkg_set_abi_show_all view_pkg_set_abi_show_all
#define pkg_set_progress view_pkg_set_progress
#define pkg_set_verbose view_pkg_set_verbose
#define pkg_unlock view_pkg_unlock
#define pkg_updates_get view_pkg_updates_get
#define pkg_upgrade view_pkg_upgrade
#define pkg_verbose view_pkg_verbose
#define pkg_verify view_pkg_verify
#include "../../components/arospkg/src/libpkg/pkg.h"
#include "everyday.h"
#include "archives.h"

/* A plan of the engine that changes more than the one shown: 1 to go on. */
typedef int (*view_more)(void *user, const char *text);
void view_ask(pkg_ctx *, view_more, void *user);
/* 1 when arospkg 0.8 manages the root and it was not imported. */
int view_legacy(const pkg_ctx *);
/* 1 when an operation has to be recovered before anything can be read. */
int view_unreadable(const pkg_ctx *);
/* 0 when install, upgrade, remove or rollback of `id` (NULL: upgrade --all)
 * is already known to change nothing: a root of 0.8 is not imported for it. */
int view_would_change(pkg_ctx *, const char *index_path, const char *op, const char *id);
/* What the engine makes of the offer: "upgrade", "current", ... or "". */
const char *view_state(const pkg_ctx *, const char *id);
/* apkg_client_refresh for this view; *same: what it holds is still the catalogue. */
apkg_status view_refresh(pkg_ctx *, const char *root, int json, int *same, char **report, apkg_error **);
void view_reload(pkg_ctx *);
const char *view_target(const pkg_ctx *);
/* AROS Archives, when it is on. search is pkg_query with its rows among the
 * others, of kind VIEW_ARCHIVE. A name that a signed source offers, or that
 * is installed, means that one; archives/NAME always means the archive. */
#define VIEW_ARCHIVE "archive"
/* --maturity WORD of search and list; "unknown" is what states none. */
void view_only_maturity(const char *word);
void view_keep_maturity(pkg_entries *);
pkg_status view_search(pkg_ctx *, const char *index_path, const char *term, pkg_entries *, int *hidden, pkg_err *);
const ak_archive *view_archive(pkg_ctx *, const char *id);
int view_archives_on(pkg_ctx *);
int view_archive_known(pkg_ctx *, const char *id);
void view_archive_name(pkg_ctx *, const ak_archive *, char *out, size_t);
/* 1: `id` is installed from there. Installing takes the later one then. */
int view_from_archives(pkg_ctx *, const char *id);
/* An archived application can still be installed after disabling its source. */
int view_may_be_archive(const char *authority);
/* {"results":[...],"hidden":N}, malloc'd: see archive_row in view.c. */
char *view_archive_rows(pkg_ctx *, int all);
pkg_status view_archive_install(pkg_ctx *, const char *id, pkg_err *);
/* Downloads it to a drawer ("" is the current one), or unpacks it there into
 * a new drawer of its name. path: what is there now. */
pkg_status view_archive_get(pkg_ctx *, const char *id, int unpack, const char *directory, char *path, size_t, char sha256[65],
                            const apkg_observer *, pkg_err *);
/* An engine status as pkg_err, with what to do about it in the Shell. */
pkg_status view_error(pkg_err *, apkg_status, apkg_error *, const char *subject, const char *root);
/* Set before pkg_open for a command that asks only about what is installed.
 * The catalogue is then not read: checking its signatures is most of the
 * time such a command would take. */
extern int view_installed_only;
/* Set before a new installation is planned: the drawer the user named for it,
 * or 1 for the user's rules (apkg_client_place_for). */
extern const char *view_to;
extern int view_rules;
/* Where the plan made last installs, and what chose it; NULL: the main
 * drawer, without a choice. */
const char *view_destination(const pkg_ctx *, const char **why);
/* The root of the i-th place that is here, NULL after the last. */
const char *view_place(const pkg_ctx *, size_t i);
int view_away(const pkg_ctx *, size_t i, char *path, size_t size, char *names, size_t names_size);
/* Which source offers the build shown, "" when none does. */
const char *view_source(const pkg_ctx *, const char *id);
/* Who signed the installed copy: "verified" and the publisher, or how it
 * came to be here without a signature. "" when not installed. */
void view_signature(pkg_ctx *, const char *id, char *out, size_t);
/* The name or drawer as a drawer with application.json. */
pkg_status view_app(pkg_ctx *, const char *what, pkg_app_info *, pkg_err *);
pkg_status view_run(pkg_ctx *, const char *what, const char *const *args, int nargs, int flags, pkg_run_result *, pkg_err *);
#endif
