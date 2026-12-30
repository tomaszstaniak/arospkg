/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#ifndef APKG_INTERNAL_H
#define APKG_INTERNAL_H
#include "apkg.h"
#include "pkg_fs.h"
#include "pkg_stat.h"
#include "pkg_sha256.h"
#include <stddef.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
/* Identity fields stay 64-bit even when the target POSIX ino_t is 32-bit. */
typedef struct {
    struct stat metadata;
    uint64_t st_dev, st_ino;
    int by_path; /* st_ino names the path: the volume has no object numbers */
} ak_identity;
#define AK_PATH 4096
#define AK_MAX 16777216u
/* The largest single record a context holds (descriptor, root state, plan,
 * journal and history records) is this fraction of its working-memory
 * budget, and never above max_object_bytes: 16 MiB of the default 128 MiB.
 * Planning holds several parsed copies of the largest record at once; on
 * the host the heap peaks near twenty times its size. A larger budget
 * (apkg_client_memory, --memory) admits larger file lists, up to AK_MAX. */
#ifndef AK_OBJECT_SHARE
#define AK_OBJECT_SHARE 8
#endif
/* Tokens of one canonical object. A 16 MiB channel snapshot of system
 * packages (about 13 tokens per listed file) stays under it; the token array
 * grows with the object, so small objects never pay for the bound. At 32
 * bytes a token the full array is a quarter of the default 128 MiB working memory,
 * which is what ak_json_parse_within charges it to. */
#define AK_TOKENS 1048576u
/* Total declared file bytes of one descriptor, shared blob references
 * counted once per entry: the materialized tree never exceeds the largest
 * PKG/1 envelope. */
#define AK_TREE_MAX 2147483647u
/* The largest single record a context holds in memory: descriptor, root
 * state, plan, journal record, retained history. */
size_t ak_object_limit(const apkg_ctx *);
/* APKG_LIMIT with a message that names the record and the bound. */
apkg_status ak_limit_fail(const apkg_ctx *, apkg_error **, const char *what,
                          const char *subject);
/* Offsets fit 32 bits: no object exceeds AK_MAX. Half the size of size_t
 * fields on a 64-bit system, and the token array is most of the memory a
 * parsed file list takes. */
typedef struct {
    uint32_t start, end, next;
    char type;
} ak_token;
typedef struct {
    char *text;
    size_t size, count, capacity;
    ak_token *tokens;
    int nomem; /* the token array could not grow */
    size_t limit; /* tokens this parse may hold */
    int over;     /* it needed more */
    int plain; /* a tree on a volume that keeps no protections (AK_PLAIN_MODE) */
} ak_json;
/* As ak_json_parse, with the token array charged to a working-memory budget:
 * -3 when the object needs more tokens than half of `memory` holds. A
 * context's own objects are parsed this way; objects derived from them are
 * no larger. */
int ak_json_parse_within(const void *, size_t, ak_json *, size_t memory);
typedef struct {
    char *data;
    size_t size, cap, max;
    int bad;
} ak_buf;
typedef struct {
    char *path;
    int token;
} ak_tree_row;
int ak_fields_optional(const ak_json *, int, const char *const *, size_t,
                       const char *const *, size_t);
apkg_status ak_attributes_format(const ak_json *, int, ak_buf *);
apkg_status ak_attributes_normalize(const char *, uint64_t, char **);
int ak_attributes_valid(const ak_json *, int, uint64_t);
apkg_status ak_attributes_read(const char *, uint64_t, char **);
/* The same where the caller knows whether the volume is a plain one (1) or
 * not (0): asking costs a second look at every file. */
apkg_status ak_attributes_read_on(int plain, const char *, uint64_t, char **);
/* The same from what a listing said of the entry. */
apkg_status ak_attributes_listed(const pkg_fs_entry *, uint64_t, char **);
apkg_status ak_attributes_write(const char *, const char *, uint64_t);
int ak_attributes_equal(const ak_json *, int, const ak_json *, int);
apkg_status ak_attributes_merge(const ak_json *, int, const ak_json *, int,
                                const ak_json *, int, uint64_t, char **);
apkg_status ak_source_entry(const char *, char **, apkg_error **);
apkg_status ak_tree_entry(const char *, const char *, char **);
apkg_status ak_tree_source_read(const char *, size_t, char **, ak_identity *);
apkg_status ak_source_inventory(const char *, char **, apkg_error **);
int ak_legacy_main(int, char **);
/* Inspect and copy a root of the classic client (migrate.c). */
int ak_migrate_manifest(const char *, char *, size_t);
int ak_migrate_main(int, char **);
/* Whether ownership and extended metadata of a node can be round-tripped. */
int ak_metadata_supported(const char *, const struct stat *);
apkg_status ak_verify_command(int, char **, char **, apkg_error **);
apkg_status ak_author_command(int, char **, char **, apkg_error **);
apkg_status ak_push_verify_command(int, char **, char **);
apkg_status ak_signature_check(apkg_bytes, apkg_bytes, const char *,
                               unsigned char[32], apkg_digest *);
int ak_channel_policy(const ak_json *, const char *, const char *);
apkg_status ak_channel_validate(const ak_json *);
apkg_status ak_channel_format(const apkg_channel *, char **);
apkg_status ak_mirror_candidate(const apkg_channel *, const char *, uint64_t *,
                                apkg_error **);
apkg_status ak_channel_snapshot_check(const apkg_snapshot *, const apkg_channel *);
apkg_status ak_channel_snapshot_capture(const apkg_snapshot *, apkg_channel *);
apkg_status ak_channel_history_read(const apkg_snapshot *, const apkg_channel *,
    apkg_bytes, apkg_bytes, apkg_channel **, apkg_error **);
typedef struct {
    uint64_t index;
    const apkg_channel_entry_view *row;
    int ambiguous;
} ak_channel_choice;
apkg_status ak_channel_choices(const apkg_channel *, ak_channel_choice **, size_t *);
int ak_entry_same_group(const apkg_channel_entry_view *, const apkg_channel_entry_view *);
int ak_entry_version_order(const apkg_channel_entry_view *, const apkg_channel_entry_view *);
apkg_status ak_channel_inspect(const char *, const char *, const char *,
                               uint64_t, int, char **, apkg_error **);
int ak_buf_put(ak_buf *, const char *, size_t);
#if defined(__GNUC__) || defined(__clang__)
int ak_buf_add(ak_buf *, const char *, ...) __attribute__((format(printf, 2, 3)));
#else
int ak_buf_add(ak_buf *, const char *, ...);
#endif
apkg_status ak_tree_normalize(const char *, char **);
apkg_status ak_package_import(apkg_ctx *, apkg_text archive, int planned,
                              const apkg_observer *, apkg_package **, apkg_error **);
apkg_status ak_channel_fetch(apkg_ctx *, const apkg_channel *, uint64_t index, int planned,
                             const apkg_observer *, apkg_package **, apkg_error **);
/* Whether the store has an object of that size by that name; its bytes are
 * not read. Only where they are checked as they are used. */
apkg_status ak_blob_present(apkg_ctx *, const char *, uint64_t);
apkg_status ak_blob_retain(apkg_ctx *, const char *, uint64_t, const char *);
int ak_fault(int);
int ak_publish(const char *, const char *);
apkg_status ak_stream_hash(const char *, uint64_t *, char[65],
                           unsigned char[64], size_t *);
/* The same for a path whose lstat, made just now, showed a regular file. */
apkg_status ak_stream_hash_seen(const char *, const struct stat *, uint64_t *, char[65],
                                unsigned char[64], size_t *);
apkg_status ak_blob_path(apkg_ctx *, const char *, char *);
apkg_status ak_blob_check(apkg_ctx *, const char *, uint64_t, const char *);
/* Whether this context has already read the whole of `path`, or written it,
 * and found the digest `sha`, and the file is still the same one: device,
 * inode, size and modification time. One request goes over the same objects
 * several times; only the first reading tells anything. Nothing is placed in
 * a root on this alone: ak_blob_copy hashes the very bytes it writes. */
int ak_whole(const apkg_ctx *, const char *path, const char *sha);
void ak_whole_note(apkg_ctx *, const char *path, const char *sha);
apkg_status ak_blob_copy(apkg_ctx *, const char *, uint64_t, const char *,
                         const char *);
apkg_status ak_blob_inline(apkg_ctx *, const ak_json *, int);
typedef struct {
    const apkg_observer *observer;
    apkg_id operation_id;
    uint64_t sequence, completed, total, last_emitted;
    long long last_ms;
    const char *subject, *message;
    int unknown_total, has_phase;
    apkg_phase phase, last_phase;
} ak_import_progress;
int ak_http_url(const char *);
apkg_status ak_http_path(const char *, const char *, char[AK_PATH]);
int ak_http_url_open(const char *);
/* A typed URL to an open file descriptor, bounded by stalls, not duration. */
apkg_status ak_http_get_open(const char *, uint64_t, int, ak_import_progress *);
/* Why the last transfer failed, in the words of the client: "cannot connect
 * to example.org:443". Empty when it is not known. */
const char *ak_http_why(void);
/* apkg_channel_open_http as a step of an operation: "current" read a moment
 * ago, with nothing downloaded since, is not asked for again. */
apkg_status ak_channel_open_http(apkg_ctx *, apkg_text endpoint, const apkg_id *, uint64_t floor,
                                 const apkg_observer *, apkg_channel **, apkg_error **);
apkg_status ak_channel_still(const char *endpoint, const char *digest, const apkg_observer *,
                             int *same, apkg_error **);
/* How many transfers this process began. */
unsigned ak_http_transfers(void);
/* 1 when the server answered the last transfer that it has no such file. */
int ak_http_absent(void);
/* Which snapshot a channel names now, 64 hex digits, in a drawer or at an
 * address. A channel can name two: AK_CURRENT_FULL lists its Testing and
 * Experimental releases too and is read first; "current" is the one apkg 1.0
 * reads, and the only one most channels have. Both are the same channel: one
 * identity, one key, one sequence. */
#define AK_CURRENT_FULL "current-1.1"
apkg_status ak_channel_reference(const char *endpoint, int remote, char digest[65],
                                 ak_import_progress *);
/* One snapshot document (channel.json or its signature) of an HTTP channel.
 * One operation asks for the same snapshot at every step, and a snapshot never
 * changes: its name is its digest. Those read and verified in this operation
 * are kept until ak_snapshots_forget. */
void ak_snapshot_offer(const char *endpoint, apkg_bytes document, apkg_bytes signature);
apkg_status ak_snapshot_get(const char *endpoint, const char *digest, int signature,
                            uint64_t maximum, unsigned char **bytes, size_t *size,
                            ak_import_progress *progress);
void ak_snapshots_forget(void);
apkg_status ak_http_get_typed(const char *, uint64_t, unsigned char **,
                              size_t *);
apkg_status ak_http_get(const char *, uint64_t, int, unsigned char **, size_t *,
                        ak_import_progress *);
apkg_status ak_channel_metadata(apkg_ctx *, const apkg_channel *, uint64_t,
                                apkg_package **, apkg_error **);
apkg_status ak_channel_select(apkg_ctx *, const apkg_channel *, uint64_t,
                              const apkg_observer *, apkg_package **,
                              apkg_error **);
apkg_status ak_channel_source(const apkg_channel *, const char **, int *);
apkg_status ak_import_tick(ak_import_progress *, uint64_t);
apkg_status ak_blob_ingest(apkg_ctx *, const char *, uint64_t, int,
                           ak_import_progress *);
apkg_status ak_package_payload_check(apkg_ctx *, const apkg_package *);
apkg_status ak_package_source(apkg_ctx *, const char *, const apkg_observer *,
                              apkg_package **, apkg_error **);
int ak_text_path_valid(const char *, size_t);
int ak_json_parse(const void *, size_t, ak_json *);
/* JSON as other programs write it (loose_json.c): a tree of values, never
 * used on signed input. type is one of { [ " 0 . t f n; a number keeps its
 * text. */
typedef struct ak_mj ak_mj;
struct ak_mj {
    char type;
    char *key, *text;
    ak_mj *child, *next;
};
int ak_mj_parse(const void *, size_t, ak_mj **);
int ak_mj_parse_numbers(const void *, size_t, ak_mj **);
void ak_mj_free(ak_mj *);
const ak_mj *ak_mj_get(const ak_mj *object, const char *key);
const char *ak_mj_text(const ak_mj *);
int ak_mj_u64(const ak_mj *, uint64_t *);
size_t ak_mj_count(const ak_mj *list);
int ak_mj_only(const ak_mj *object, const char *const *allowed, size_t n);
void ak_json_free(ak_json *);
int ak_member(const ak_json *, int, const char *);
int ak_string(const ak_json *, int, char *, size_t);
int ak_equal(const ak_json *, int, const char *);
int ak_u64(const ak_json *, int, uint64_t *);
int ak_hex(const char *, unsigned char *, size_t);
void ak_tohex(const unsigned char *, size_t, char *);
int ak_object(const ak_json *, const char *);
int ak_fields(const ak_json *, int, const char *const *, size_t);
int ak_empty(const ak_json *, int);
apkg_status ak_fail(apkg_error **, apkg_status, const char *, const char *);
/* 0 free, 1 held (the held drawer or file is named), -1 failure. */
/* `drawer`, when given, is set if the drawer itself is held; the answer then
 * is about what is inside it. */
int ak_in_use(const char *tree, char *held, size_t size, int *drawer);
/* The same for a tree about to be deleted, the drawer itself included. */
int ak_held(const char *tree, char *held, size_t size);
/* One object alone: 0 free or absent, 1 held, -1 failure. */
int ak_in_use_object(const char *path);
/* 1 when root is the SYS: of the running system. */
int ak_running_system(const char *root);
void ak_text_into(char *out, size_t n, apkg_text text);
char *ak_copy(const void *, size_t);
int ak_path(char *, const char *, const char *);
int ak_read(const char *, unsigned char **, size_t *, size_t);
int ak_write(const char *, const void *, size_t, int);
int ak_sync_file(const char *);
int ak_legacy_db(const char *root);
int ak_sync_dir(const char *);
int ak_remove_tree(const char *);
int ak_parent(const char *, char *);
int ak_exists(const char *); /* -1 error, 0 absent, 1 present */
int ak_resolve(const char *, char *, ak_identity *);
int ak_physical(const char *, const ak_identity *);
/* path as a journal or a plan names it: by its volume, which keeps its name
 * when the device gets another. path may be missing, its drawer not. */
int ak_recorded_path(const char *path, char out[AK_PATH]);
int ak_same_snapshot(apkg_ctx *, const apkg_snapshot *);
char *ak_slice(const ak_json *, int);
apkg_status ak_tree_read(const char *, size_t, char **, ak_identity *);
apkg_status ak_changes_format(const apkg_plan *, char **);
int ak_change_keeps(const ak_json *plan, size_t change); /* changes.inc */
int ak_relations_valid(const ak_json *, int);
int ak_requirement_matches(const ak_json *, int, const apkg_package *);
apkg_status ak_relations_check(apkg_package *const *, size_t);
void ak_relations_unmet(apkg_package *const *, size_t, char who[256], char what[256]);
apkg_status ak_package_read_in(apkg_ctx *, const apkg_snapshot *, apkg_bytes, apkg_bytes,
                               apkg_package **, apkg_error **);
apkg_status ak_verified_entry(apkg_ctx *, const apkg_snapshot *, const char *, apkg_package **);
typedef struct {
    char *entries;
    apkg_package **packages;
    size_t count;
} ak_resolution;
apkg_status ak_resolve_metadata(apkg_ctx *, const apkg_snapshot *,
                                apkg_package *const *, size_t,
                                apkg_package *const *, size_t, int,
                                ak_resolution *, apkg_error **);
void ak_resolution_free(ak_resolution *);
int ak_version_compare(const char *, const char *);
/* fetch.c: a whole file replaced, and a list renewed from its address. */
int ak_replace_file(const char *path, const char *data, size_t);
apkg_status ak_fetch_watched(const char *url, const char *output, const char *sha256, uint64_t maximum, ak_import_progress *,
                             apkg_digest *, uint64_t *size, apkg_error **);
apkg_status ak_fetch_list(const char *url, const char *path, uint64_t maximum, int (*good)(const char *), int *changed,
                          apkg_error **);
/* Root-owned ordered source list (sources.c). A list holds at most
 * AK_SOURCES entries and its canonical encoding at most AK_SOURCES_BYTES. */
#define AK_SOURCES 256u
#define AK_SOURCES_BYTES 65536u
/* applications_only: never pool or select a system package (kind "system");
 * the requested one refuses with APKG_POLICY. */
apkg_status ak_plan_channels_install(apkg_ctx *, const apkg_snapshot *,
                                     const apkg_channel *const *, size_t,
                                     size_t, const apkg_digest *, int, int,
                                     const apkg_observer *, apkg_plan **,
                                     apkg_error **);
typedef struct {
    char name[64], id[33], endpoint[AK_PATH];
} ak_source;
int ak_source_name_valid(const char *);
int ak_source_endpoint_valid(const char *);
int ak_source_id_valid(const char *);
/* The list of a root state as rows, allocated for count + extra rows. */
apkg_status ak_sources_rows(const char *state, ak_source **, size_t *count,
                            size_t extra);
apkg_status ak_source_open(apkg_ctx *, const ak_source *, uint64_t floor,
                           const apkg_observer *, apkg_channel **,
                           apkg_error **);
/* Local Software Sources state beside the root (sources_local.c). */
typedef struct {
    char (*disabled)[64];
    size_t ndisabled;
    int system; /* a system source is selected */
    char system_name[64], system_id[33], system_endpoint[AK_PATH],
        system_package[128];
} ak_sources_local;
apkg_status ak_sources_local_read(const char *root, ak_sources_local *);
apkg_status ak_sources_local_write(const char *root, const ak_sources_local *);
void ak_sources_local_free(ak_sources_local *);
int ak_source_disabled(const ak_sources_local *, const char *name);
apkg_status ak_source_set_enabled(ak_sources_local *, const char *, int);
/* A kept verified index: its facts as recorded at fetch time. */
typedef struct {
    int present;
    long long fetched; /* seconds since 1970, -1 unknown */
    uint64_t sequence;
    char published[16], snapshot[65];
} ak_source_kept_info;
/* Keep the exact signed snapshot of an opened channel for row r. */
apkg_status ak_source_keep(const char *root, const ak_source *,
                           const apkg_channel *);
/* Open the kept snapshot of row r under c, verified as any channel read is;
 * APKG_NOT_FOUND when nothing usable is kept. */
apkg_status ak_source_kept(apkg_ctx *, const ak_source *, apkg_channel **,
                           ak_source_kept_info *);
void ak_source_offer(const char *root, const ak_source *);
/* The head of a kept index file alone (source_config.c). */
apkg_status ak_source_config_head(const char *path, apkg_id *, char endpoint[4096], int *kept);
void ak_source_kept_facts(const char *root, const ak_source *,
                          ak_source_kept_info *);
void ak_source_forget(const char *root, const char *name);
/* What search reports, for callers that need the entries themselves: one
 * offer per name in name order, from the kept indexes of enabled sources. */
typedef struct {
    const apkg_channel_entry_view *row;
    const ak_source *source;
    const char *state;
    int maturity;
    const apkg_channel_entry_view *preview; /* newer, and only when asked for; NULL */
} ak_offer;
typedef struct {
    apkg_ctx *ctx;
    apkg_snapshot *snapshot;
    ak_source *sources;
    apkg_channel **channels;
    ak_offer *v;
    size_t nsources, enabled, kept, n;
    long long fetched; /* the newest kept index; -1 none */
    char digest[65];   /* of which snapshots are kept */
} ak_offers;
apkg_status ak_offers_open(const char *root, ak_offers *, apkg_error **);
void ak_offers_close(ak_offers *);
apkg_status ak_system_source(const char *root, char endpoint[AK_PATH],
                             char id[33], char package[128]);
int ak_sources_valid(const ak_json *, int);
char *ak_sources_field(const char *sources_array); /* NULL on NOMEM */
apkg_status ak_sources_delta(const char *before_state, const char *after_state,
                             ak_buf *);
/* stat/lstat whose st_dev/st_ino name the object across restarts and, unless
 * by_path is set, across renames (identity.c); st_ino 0: no identity. */
int ak_stat(const char *, ak_identity *);
int ak_lstat(const char *, ak_identity *);
int ak_identity_known(const ak_identity *);
/* AROS's FAT has neither object numbers nor protections and comments. A tree
 * there is listed with this one mode for every entry and no attributes, and
 * compared with signed records by type and contents only. */
#define AK_PLAIN_MODE 0755
int ak_plain_volume(const char *path);
size_t ak_name_max(const char *path);
int ak_tree_find(const ak_json *, const char *);
/* System requirements (system.c). */
int ak_system_valid(const ak_json *, int);
apkg_status ak_system_observe(const apkg_package *const *, size_t, size_t,
                              char **, apkg_error **);
int ak_requirements_valid(const ak_json *, int);
apkg_status ak_plan_system_check(const apkg_plan *);
apkg_status ak_system_format(const char *, ak_buf *);
/* System packages: per-file placement in the root (system_place.c). */
typedef struct {
    const ak_json *j;
    int array; /* the "installed" array token */
} ak_installed;
typedef struct {
    const apkg_observer *observer;
    apkg_result *result;
    uint64_t *sequence;
    apkg_phase phase; /* APPLY while executing, RECOVER while recovering */
} ak_place_progress;
/* The store directory of one kind ("objects" or "archives"). */
int ak_store_path(const apkg_ctx *, const char *kind, char out[AK_PATH]);
/* layout.c: where a root's data is kept (docs/fusion/layout.md). */
typedef struct {
    int version;              /* 1: beside the root (earlier layout); 2: home */
    int state;                /* 1 readable, 0 missing, -1 unreadable */
    int copy, moved;          /* state's drawer bound to another root / path */
    int own;                  /* a copy that has a drawer of its own already */
    char root[AK_PATH], anchor[AK_PATH], home[AK_PATH], rel[AK_PATH];
    char id[33];              /* the drawer's root_id, "" when none yet */
    char data[AK_PATH];       /* HOME/roots/<id> */
    char adopt[AK_PATH];      /* a drawer to move to <id> before a change */
} ak_layout;
apkg_status ak_layout_resolve(const char *root, ak_layout *);
/* export.c: root-export; caller holds the mutation lock. */
apkg_status ak_root_export(apkg_ctx *, const char *home, const char *state_out,
                           uint64_t *objects, uint64_t *bytes, apkg_error **);
apkg_status ak_layout_ensure(ak_layout *, const char *id);
int ak_layout_path(const ak_layout *, const char *leaf, char out[AK_PATH]);
int ak_layout_history(const ak_layout *, char dir[AK_PATH], char prefix[AK_PATH]);
int ak_layout_history_entry(const ak_layout *, const char *id, char out[AK_PATH]);
int ak_layout_history_prefix(const ak_layout *, char out[AK_PATH]);
int ak_root_data_path(const char *root, const char *leaf, char out[AK_PATH], int create);
apkg_status ak_layout_errno_status(apkg_status otherwise);
int ak_layout_anchor_state(const char *root, int *journal);
int ak_layout_drafts_prune(const char *root, uint64_t *count);
apkg_status ak_layout_fork(ak_layout *);
apkg_status ak_store_claim(apkg_ctx *);
apkg_status ak_store_check(const char *store, const char *root);
/* What a prune removes besides what nothing needs. */
enum {
    AK_PRUNE_HISTORY = 1, /* the return points too: no rollback after it */
    /* After a change: the downloads stay, up to the user's limit. */
    AK_PRUNE_OLD_ARCHIVES = 2,
    /* The downloads alone, those over the limit or all of them. */
    AK_PRUNE_ONLY_ARCHIVES = 4,
    AK_PRUNE_ALL_ARCHIVES = 8
};
apkg_status ak_store_prune(apkg_ctx *, int flags, uint64_t *, uint64_t *);
/* `text` is an installed entry or a whole root state whose files stay. */
typedef apkg_status (*ak_history_keep_fn)(void *user, const char *text);
/* The retained history down to the return points (history.c). The caller
 * holds the mutation lock and the root is READY. */
apkg_status ak_history_prune(apkg_ctx *, const apkg_snapshot *, int everything, ak_history_keep_fn, void *user);
/* After a committed change of applications: history and objects nothing can
 * go back to are removed. Failing leaves a larger store, nothing else. */
void ak_retention(apkg_ctx *, const apkg_plan *);
apkg_status ak_downloads_prune(apkg_ctx *, int all, uint64_t *files, uint64_t *bytes, apkg_error **);
apkg_status ak_downloads(apkg_ctx *, uint64_t *files, uint64_t *bytes, uint64_t *limit);
void ak_archive_used(const char *path);
/* Room on the root's volume for packages about to be downloaded, from kept
 * downloads nothing needs (store.c). archives: the bytes still to download of
 * each; keep: their archives' names. ak_store_room holds no lock itself. */
void ak_store_room(apkg_ctx *, apkg_package *const *packages, const uint64_t *archives,
                   const char (*keep)[65], size_t count);
void ak_room_for(apkg_ctx *, apkg_package *const *packages, const uint64_t *archives,
                 const char (*keep)[65], size_t count);
/* The reader set by apkg_client_unpacker (an apkg_unpack_fn), or NULL. */
int (*ak_client_unpacker(void))(const char *, const char *, char[160]);
/* The application.json arospkg 0.8 wrote for an archive without one, from its
 * registry entry. NULL: this program does not carry 0.8's writer. The one
 * there is, ak_day_describe, is in everyday.c. Allocated, or NULL. */
/* The transfer file `temp`, refused as `sha`: kept when that was asked for
 * (apkg_client_keep_rejected), else deleted. transfer.c */
int ak_archive_discard(apkg_ctx *, const apkg_channel *, uint64_t index);
void ak_rejected(const char *temp, const char *directory, const char *sha, uint64_t size);
extern char *(*ak_legacy_describe)(const char *record);
char *ak_day_describe(const char *record);
/* The version arospkg 0.8 kept of an imported package that nobody changed
 * since (migrate.c). NOT_FOUND: none. With `record`, its installed entry,
 * its files being objects of the store then; *why may say more. */
apkg_status ak_legacy_previous(apkg_ctx *, const apkg_snapshot *, size_t row, char version[256], char **record,
                               const char **why);
int ak_system_path_reserved(const char *);
int ak_policy_system(const ak_json *, const char *, const char *);
int ak_policy_permission(const ak_json *, const char *);
int ak_package_system(const apkg_package *);
int ak_placement_valid(const ak_json *, int);
int ak_place_records_valid(const ak_json *, int);
/* approved NULL plans from the context's policy and takeover input; an
 * approved array rebuilds the same records from the live root and returns
 * STALE when they differ. Outputs are NULL when no system package changes. */
apkg_status ak_place_plan(apkg_ctx *, ak_installed old, ak_installed next,
                          const char *policy, apkg_plan_kind, const char *focus,
                          const ak_json *approved, int approved_array,
                          char **system, char **installed, apkg_error **);
apkg_status ak_place_recheck(apkg_ctx *, const ak_json *plan,
                             const void *old_state, size_t old_size);
apkg_status ak_archive_restore(apkg_ctx *, const char *path,
                               const char (*wanted)[65], size_t count,
                               size_t *restored);
apkg_status ak_objects_restore(apkg_ctx *, const ak_json *, int descriptor,
                               const char *endpoint, const apkg_observer *,
                               apkg_error **);
/* The archive `sha` of size `size` written to `output` from the author's
 * archive the channel at `endpoint` names in upstream/<sha>/ (upstream.c).
 * APKG_NOT_FOUND, with no error, when the channel names none. The caller
 * checks the result against the signed entry. descriptor and signature: the
 * entry's own, which the archive begins with, or NULL to ask the channel. */
apkg_status ak_upstream_fetch(apkg_ctx *, const char *endpoint, int remote,
                              const char *directory, const char *sha,
                              uint64_t size, int output,
                              const char *descriptor, const char *signature,
                              ak_import_progress *,
                              const apkg_observer *, apkg_error **);
apkg_status ak_pending_restore(apkg_ctx *, const char *endpoint,
                               const apkg_observer *, apkg_error **);
apkg_status ak_place_ready(apkg_ctx *, const ak_json *plan, apkg_error **);
/* Refuses with APKG_UNSUPPORTED when the plan places system files and the
 * root is the SYS: of the running system, whether or not DOS replaces a file
 * in one step. Nothing is changed. */
apkg_status ak_place_offline(apkg_ctx *, const ak_json *plan, int point,
                             apkg_error **);
/* The same refusal without a plan: the root is the running system. */
apkg_status ak_place_running(apkg_ctx *, int point, apkg_error **);
/* Refuses with APKG_BUSY and the path while a file or directory the plan
 * replaces or removes is held, and as ak_place_offline does for the running
 * system. Nothing is changed. */
apkg_status ak_place_busy(apkg_ctx *, const ak_json *plan, int point,
                          apkg_error **);
/* journal: the transaction directory, where edits kept are recorded. */
apkg_status ak_place_apply(apkg_ctx *, const ak_json *plan,
                           const void *old_state, size_t old_size,
                           const char *journal, const ak_place_progress *,
                           apkg_error **);
apkg_status ak_place_format(const apkg_plan *, ak_buf *);
apkg_status ak_place_verify(apkg_ctx *, const ak_json *descriptor,
                            const apkg_observer *, uint64_t counts[4],
                            ak_buf *rows);
/* Client entry points with the takeover planning input (apkg_client.h keeps
 * the forms without it). */
typedef int (*ak_confirm_fn)(void *, const apkg_plan *, const char *);
void ak_client_store(apkg_open_options *, const char *store);
apkg_status ak_client_install(const char *root, const char *source,
                              int takeover, const char *store, ak_confirm_fn,
                              void *,
                              const apkg_observer *, apkg_result **,
                              apkg_error **);
apkg_status ak_client_channel_apply(const char *root, const char *endpoint,
                                    const char *selection, int recommendations,
                                    int takeover, const char *store,
                                    ak_confirm_fn, void *,
                                    const apkg_observer *, apkg_result **,
                                    apkg_error **);
apkg_status ak_client_source_install(const char *root, const char *name,
                                     int recommendations, int takeover,
                                     const char *store, ak_confirm_fn, void *,
                                     const apkg_observer *, apkg_result **,
                                     apkg_error **);
apkg_status ak_channels_install_named(apkg_ctx *, const apkg_snapshot *,
                                      apkg_channel *const *, size_t,
                                      const char *name, int recommendations,
                                      ak_confirm_fn, void *,
                                      const apkg_observer *, apkg_result **,
                                      apkg_error **);
/* Add rows to the root's source list through one approved plan; each new
 * source is verified first, then enabled[k] (NULL: all) and its index kept. */
apkg_status ak_sources_add_rows(const char *root, const ak_source *add,
                                const int *enabled, size_t n, ak_confirm_fn,
                                void *, const apkg_observer *, apkg_result **,
                                apkg_error **);
/* The same for the root's source list: rows name each channel, kept_only
 * marks sources read from their kept index, system packages are left out. */
apkg_status ak_channels_install_listed(apkg_ctx *, const apkg_snapshot *,
                                       apkg_channel *const *,
                                       const ak_source *rows,
                                       const unsigned char *kept_only,
                                       size_t, const char *name,
                                       int recommendations, ak_confirm_fn,
                                       void *, const apkg_observer *,
                                       apkg_result **, apkg_error **);
/* Objects written but not yet under their names (blob.c). */
typedef struct {
    char sha[65], leaf[48];
    uint64_t size;
} ak_blob_pending;
typedef struct {
    ak_blob_pending *rows;
    size_t count, capacity;
    int holds; /* the batch itself holds the objects drawer */
} ak_blob_batch;
struct apkg_ctx {
    char root[AK_PATH], anchor[AK_PATH];
    ak_identity binding;
    apkg_mode mode;
    size_t object_max, memory_max;
    unsigned char session[16];
    /* Retained qualification records are pure functions of their bytes;
     * the last set verified by this context is not re-verified. */
    int records_verified;
    apkg_digest records_digest;
    /* Likewise the installed entries of the last state read in full. */
    int state_verified;
    apkg_digest state_digest;
    char store[AK_PATH]; /* "" keeps the stores beside the root */
    /* The root's data drawer as last read before a decision (layout.c):
     * 0 not known, 1 beside the root, 2 data_cache. Paths made from it need
     * no allocation after the decision. */
    int data_known;
    char data_cache[AK_PATH];
    /* Planning input: later plans may replace unowned files that stand in
     * the way of a system package. Recorded in every such plan. */
    int takeover;
    /* Planning input: the plan is made to be carried out at once, so what
     * carrying it out refuses anyway is refused before the archives come. */
    int applies;
    /* Set between ak_blob_batch_begin and _end: many objects, one flush. */
    ak_blob_batch *batch;
    /* The drawer of the objects, checked once for a loop over the files of
     * one package (ak_objects_hold); "" outside of such a loop. */
    char objects[AK_PATH];
    /* What that drawer holds, listed once where each question about one
     * file costs a search through all of them (AROS's FAT); else NULL. */
    struct ak_objects_list *listed;
    /* Large files this context has read whole and found to carry a digest;
     * see ak_whole. A ring: the oldest entry goes first. */
    struct ak_whole {
        char sha[65];
        struct pkg_fs_id id;
    } whole[32];
    unsigned whole_next;
};
apkg_status ak_sources_refresh(const char *root, const char *name, int json,
                               const apkg_observer *, char **report,
                               int *changed, apkg_error **);
/* Told of files and bytes read or copied (blob.c). */
void ak_work_watch(void (*)(void *, int file, uint64_t bytes), void *);
void ak_objects_hold(apkg_ctx *);
void ak_objects_release(apkg_ctx *);
/* Between these two an object taken in by ak_blob_ingest is written, but has
 * no name in the store yet and cannot be read from it. The end flushes all
 * of them at once, names them, and flushes the names; given an error, it
 * discards them. On AROS a flush covers the whole volume, so one per object
 * made a package of a thousand small files take minutes. */
void ak_blob_batch_begin(apkg_ctx *, ak_blob_batch *);
/* Left by a takeover until AROS Packages is a source of the root. */
#define AK_SOURCE_DUE ".apkg-legacy/source-due"
/* The icons of the drawers of installed applications (drawer_icon.c). */
void ak_drawer_icons(apkg_ctx *, const apkg_snapshot *before);
/* The drawer icons of arospkg 0.8 (migrate.c). */
void ak_legacy_icon_away(const char *root, const char *name);
void ak_legacy_icons_back(const char *root);
apkg_status ak_blob_batch_end(apkg_ctx *, apkg_status);
struct apkg_snapshot {
    apkg_root_view view;
    char *raw, *policy, *target, *diagnostic, *channel_heads, *qualification_records;
    /* "" without a source list, else ,"sources":[...] for state builders. */
    char *sources_field;
    apkg_installed_view *rows;
    size_t nrows;
    uint64_t package_generation;
    int layout; /* 1: earlier layout (no field), 2: "layout":"2" */
    char **records;
    char anchor[AK_PATH];
    ak_identity binding;
    struct ak_state_core *core; /* owns the fields above it when set */
};
/* A state read and validated in full is a pure function of its bytes. One
 * command reads the same state dozens of times, each time from the disk;
 * bytes equal to those of a kept reading are not parsed again (context.c). */
typedef struct ak_state_core {
    unsigned refs;
    char *root, *raw;
    size_t len;
    apkg_digest digest;
    char *policy, *target, *channel_heads, *qualification_records, *sources_field;
    apkg_installed_view *rows;
    size_t nrows;
    char **records;
    unsigned char root_id[16];
    uint64_t generation, package_generation;
    int layout;
} ak_state_core;
/* The kept reading of these bytes, to be released, or NULL. */
ak_state_core *ak_state_known(const void *raw, size_t len);
void ak_state_release(ak_state_core *);
struct apkg_error {
    apkg_error_view view;
    char *message, *subject;
};
void ak_hash(const void *, size_t, apkg_digest *);
apkg_status ak_snapshot(apkg_ctx *, apkg_snapshot **, apkg_error **);
int ak_policy(const ak_json *, int, const char *, const char *);
apkg_status ak_attestation_scope(const ak_json *, apkg_digest *);
void ak_attestation_memory(apkg_attestation *, int, uint64_t, const apkg_digest *);
int ak_qualification_records_valid(const ak_json *, int);
apkg_status ak_qualification_records_add(const apkg_snapshot *,const apkg_channel *,char **);
apkg_status ak_qualification_augment(const apkg_snapshot *,apkg_bytes,apkg_bytes,apkg_attestation ***,size_t *);
apkg_status ak_attestation_observe(const apkg_snapshot *, apkg_bytes, apkg_bytes,
    apkg_bytes, apkg_bytes, const apkg_attestation *, apkg_attestation **, apkg_error **);
int ak_attestation_scope_equal(const apkg_attestation *, const apkg_attestation *);
apkg_status ak_channel_attestations(const apkg_snapshot *, apkg_bytes, apkg_bytes,
    const ak_json *, int, apkg_attestation ***, size_t *);
apkg_status ak_channel_claim_format(const apkg_channel *,uint64_t,uint64_t,char **,apkg_error **);
int ak_channel_claims_json(const apkg_channel *, uint64_t, ak_buf *);
apkg_status ak_attestation_validate(const ak_json *);
int ak_attestation_policy(const ak_json *, const char *, const char *, const char *);
int ak_policy_valid(const ak_json *);
struct apkg_package {
    char *raw, *signature, *name, *version, *authority, *target, *origin;
    char *adoption; /* operator ownership evidence, never publisher metadata */
    char *drawer; /* the archive's drawer its files are taken from (drawer.c) */
    size_t raw_size;
    uint64_t revision;
    ak_json json;
    unsigned char key[32];
    apkg_digest digest;
};
int ak_adoption_valid(const ak_json *, int, const ak_json *);
/* Unsigned entries of a migrated classic installation (unsigned.c). */
#define AK_UNSIGNED_AUTHORITY "00000000000000000000000000000000"
/* The drawer of the installed package NAME that says how to start it. */
apkg_status ak_launch_folder(const apkg_snapshot *, const char *name,
                             const char *container, char **out, apkg_error **);
struct pkg_application;
apkg_status ak_bundle_inspect(const char *folder, const char *target, int quick,
                              struct pkg_application *, char *canonical,
                              char *program, char *working, apkg_error **);
/* The version a library's file names, read without opening it, or -1. */
long ak_library_file_version(const char *path, const char *name);
/* One system requirement, looked at now: 0 met, 1 missing, 2 undetermined. */
int ak_requirement_now(const char *type, const char *id, uint64_t min_version,
                       char detail[160]);
/* A quoted, escaped JSON string. */
void ak_put_text(ak_buf *, const char *, size_t);
/* A descriptor's relations and system requirements (needs.c). */
void ak_needs_json(ak_buf *, const ak_json *descriptor);
void ak_requires_json(ak_buf *, const void *descriptor, size_t);
int ak_entry_unsigned(const ak_json *, int);
int ak_authority_reserved(const char *);
int ak_unsigned_descriptor(const ak_json *);
int ak_unsigned_entry_valid(const ak_json *, int);
int ak_package_unsigned(const apkg_package *);
/* An unsigned entry that came from an archive of AROS Archives (external.c).
 * Unlike one of arospkg 0.8 the store holds its files, and only another
 * archive of that source takes its place. */
int ak_entry_archive(const ak_json *, int);
int ak_record_archive(const char *record);
int ak_package_archive(const apkg_package *);
void ak_archive_fact(const char *record, const char *name, char *out, size_t);
apkg_status ak_unsigned_package(apkg_ctx *, const apkg_snapshot *, apkg_bytes, apkg_package **);
int ak_adoption_protected(const ak_json *, const char *);
/* The drawer of the archive a package is installed without (drawer.c). */
int ak_drawer_only(const ak_json *descriptor, char[AK_PATH]);
int ak_settings_file(const ak_json *descriptor, int row);
int ak_drawer_declared(const ak_json *descriptor, char[AK_PATH]);
int ak_drawer_fresh(const char *root, const apkg_package *nw, char[AK_PATH]);
int ak_drawer_kept(const apkg_package *old, const apkg_package *nw,
                   char[AK_PATH]);
int ak_drawer_valid(const ak_json *, int placement);
apkg_status ak_drawer_apply(apkg_package *, const char *drawer);
apkg_status ak_entry_files(const char *record, size_t, ak_json *);
int ak_supersedes(const apkg_package *old, const apkg_package *nw);
/* The trust policy of AROS Packages, compiled in (packages_policy.c). */
extern const char ak_packages_policy[];
void ak_running_target(char out[64]);
/* Set up an absent root: identity, target and trust policy, no source. */
/* places.c: the places of `main_root` follow a source of it that was removed
 * (enabled -1) or switched (0, 1). Does nothing for a root without places. */
void ak_places_source(const char *main_root, const char *name, const char *channel, int enabled);
apkg_status ak_root_setup(const char *root, const char *target,
                          const void *policy, size_t size,
                          int (*confirm)(void *, const apkg_plan *,
                                         const char *),
                          void *, const apkg_observer *, apkg_error **);
void ak_entry_write(ak_buf *, const char *root, const apkg_package *,
                    const char *, const apkg_package *);
struct apkg_plan {
    apkg_plan_view view;
    apkg_effect_view *effects;
    char *raw, *root_record, *package, *name;
    size_t package_size;
    char root[AK_PATH], anchor[AK_PATH];
    ak_identity binding;
    unsigned char session[16];
    apkg_digest before, source_selection;
    int has_selection;
    int absent;
    int one; /* a rollback of one package (history.c), for its presentation */
    char *changes, *before_state, *origins;
    char *requirements; /* system requirement observations, or NULL */
    char *system;       /* per-file system placement records, or NULL */
};
struct apkg_approval {
    unsigned char session[16];
    apkg_digest digest;
    int used;
};
struct apkg_result {
    apkg_result_view view;
    char record[AK_PATH + 128];
};
struct apkg_cancel {
    unsigned requested;
};
struct apkg_event_copy {
    apkg_event view;
    char *strings[4];
};
/* policy NULL keeps the snapshot's trust policy; only APKG_PLAN_POLICY
 * replaces it. */
apkg_status ak_plan_records_heads(apkg_ctx *, const apkg_snapshot *,
                                  const char *, apkg_plan_kind, const char *,
                                  const char *, const char *, const char *,
                                  const char *, apkg_plan **, apkg_error **);
/* The identities a root has carried: its current root_id and each one a
 * committed renewal in its own retained history replaced (renew.c). */
typedef struct {
    char (*ids)[33];
    size_t count, capacity;
    char (*edges)[2][33];
    size_t edge_count, edge_capacity;
} ak_lineage;
apkg_status ak_lineage_read(apkg_ctx *, const apkg_snapshot *, ak_lineage *);
int ak_lineage_has(const ak_lineage *, const char *);
void ak_lineage_free(ak_lineage *);
apkg_status ak_root_renew_command(int, char **);
/* Clears an update drawer that provably belongs to another installation
 * (staging.c); owner receives that installation's identity. */
apkg_status ak_system_discard(const char *root, const char *work,
                              char owner[33], apkg_error **);
/* As above; root_id (32 lowercase hex digits) is given only for
 * APKG_PLAN_ROOT_RENEW and replaces the root's identity. */
apkg_status ak_plan_state(apkg_ctx *, const apkg_snapshot *, const char *,
                          apkg_plan_kind, const char *, const char *,
                          const char *, const char *, const char *,
                          const char *, apkg_plan **, apkg_error **);
apkg_status ak_policy_delta(const char *before_state, const char *after_state,
                            ak_buf *);
apkg_status ak_plan_records(apkg_ctx *, const apkg_snapshot *, const char *,
                            apkg_plan_kind, const char *, apkg_plan **,
                            apkg_error **);
/* root_state, its root_id (32 hex digits), package or NULL, target name. */
apkg_status ak_make_plan(apkg_ctx *, const apkg_snapshot *, const char *,
                         const char *, const char *, const char *,
                         apkg_plan **, apkg_error **);
apkg_status ak_origin_check(apkg_ctx *, const ak_json *, int,
                            const apkg_observer *);
apkg_status ak_plan_bind(apkg_ctx *, apkg_plan *, const apkg_package *const *,
                         size_t, apkg_error **);
apkg_status ak_plan_inputs_check(apkg_ctx *, const apkg_plan *, const apkg_observer *);
apkg_status ak_plan_origins_check(apkg_ctx *, const apkg_plan *,
                                  const apkg_observer *);
int ak_origins_valid(const ak_json *, int);
apkg_status ak_channel_heads_add(const apkg_snapshot *, const apkg_id *,
                                 uint64_t, const apkg_digest *, char **);
int ak_channel_heads_valid(const ak_json *, int);
apkg_status ak_channel_head_check(const apkg_snapshot *, const apkg_id *,
                                  uint64_t, const apkg_digest *,
                                  apkg_u64_fact *);
apkg_status ak_plan_heads(apkg_ctx *, const apkg_snapshot *, const char *, const char *,
                          apkg_plan **, apkg_error **);
int ak_cancelled(const apkg_observer *);
/* The package NAME in ROOT is this very program, no newer (apkg_client.h). */
int ak_own_included(const char *root, const char *name, const char *version);
int ak_descriptor(const ak_json *);
/* ak_descriptor for bytes with this SHA-256: those found good before are not
 * gone through again. */
int ak_descriptor_of(const ak_json *, const apkg_digest *);
int ak_presentation_valid(const ak_json *, int);
/* APKG_LEVEL_STABLE, _TESTING or _EXPERIMENTAL (presentation.c): of a build,
 * of the installed one, and as the operation was asked for. */
int ak_maturity(apkg_bytes presentation);
int ak_maturity_have(const apkg_snapshot *, apkg_text name);
int ak_maturity_asked(void);
void ak_maturity_show(int most);
int ak_maturity_shown(void);
int ak_day_valid(apkg_text);
int ak_valid_name(const char *);
int ak_valid_path(const char *);
/* names.c: the entry a check refused, and why; for messages only. */
int ak_fold(int);
int ak_fold_compare(const char *, const char *);
int ak_fold_ncompare(const char *, const char *, size_t);
const char *ak_fat_problem(const char *);
int ak_path_string(const ak_json *, int, char *, size_t);
int ak_path_equal(const ak_json *, int, const char *);
void ak_buf_path(ak_buf *, const char *);
int ak_path_printable(const char *);
void ak_path_escape(const char *, char *, size_t);
void ak_buf_shown(ak_buf *, const char *);
void ak_path_shown(const char *, char *, size_t);
void ak_path_say(char *, size_t, const char *, const char *);
const char *ak_path_problem(const char *);
int ak_tree_problem(const char *, char *, size_t);
int ak_descriptor_problem(const ak_json *, char *, size_t);
int ak_path_set_problem(const ak_json *, int, char *, size_t);
apkg_status ak_descriptor_fail(apkg_error **, apkg_status, const char *,
                               const ak_json *);
struct pkg_ameta;
struct pkg_ameta_entry;
void ak_ameta_fail(apkg_error **, apkg_status, const char *, const struct pkg_ameta *,
                   const struct pkg_ameta_entry *, const char *);
int ak_channel_problem(const ak_json *, char *, size_t);
apkg_status ak_volume_names(const apkg_ctx *, const ak_json *, int, apkg_error **);
apkg_status ak_tree_fail(apkg_error **, apkg_status, const char *, const char *);
#ifdef APKG_TESTING
void *ak_test_malloc(size_t);
void *ak_test_calloc(size_t, size_t);
#ifndef APKG_ALLOC_IMPL
#define malloc ak_test_malloc
#define calloc ak_test_calloc
#endif
#endif
#endif
