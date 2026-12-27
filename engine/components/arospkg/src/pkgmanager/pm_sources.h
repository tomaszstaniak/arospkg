/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * PkgManager's model of Software Sources and of the one catalogue built from
 * them: plain data read from the engine's text and JSON answers
 * (apkg_client_source_list_format, apkg_client_source_search,
 * apkg_client_system_source_get), with no Zune and no engine calls, so the
 * host tests read the same code the window runs. */
#ifndef PM_SOURCES_H
#define PM_SOURCES_H
#include <stddef.h>

#define PM_SOURCES_MAX 32
#define PM_SOURCE_NAME 64
#define PM_SOURCE_URL 512

typedef struct {
    int  order;
    char name[PM_SOURCE_NAME];
    char channel[33];               /* 32 lowercase hex digits */
    char endpoint[PM_SOURCE_URL];
    int  enabled;
    int  has_index;                 /* a verified index is kept */
    char fetched[24];               /* YYYY-MM-DDTHH:MM:SSZ, or "" */
    char published[16];             /* publisher day, or "" */
    char sequence[24];              /* kept snapshot's sequence, or "" */
} pm_source;

typedef struct {
    int       n;
    pm_source v[PM_SOURCES_MAX];
} pm_sources;

/* The tab-separated lines of apkg_client_source_list_format(json 0):
   ORDER NAME CHANNEL-ID ENDPOINT STATE INDEX FETCHED PUBLISHED SEQUENCE.
   Lines with only the first four columns (an engine without local source
   state) read as enabled sources without an index. 0, or -1 for a line that
   is not a source (out is left with the lines read before it). */
int pm_sources_parse(const char *text, pm_sources *out);
const pm_source *pm_sources_find(const pm_sources *, const char *name);

/* Seconds since 1970 of an UTC time YYYY-MM-DDTHH:MM:SSZ, or -1. */
long long pm_utc_seconds(const char *iso);
/* The freshness column of the preferences list, for `now` (seconds since
   1970, UTC): "not fetched yet", "fetched 3 hours ago", with "(old)"
   after two weeks; a disabled source says so first. */
void pm_source_freshness(const pm_source *, long long now, char *out, size_t n);
/* 1 when an enabled source has no index or one older than two weeks. */
int pm_sources_stale(const pm_sources *, long long now);

/* The fields of the Add dialog, checked as the engine checks them (name:
   letters, digits, '-', '_', '.', at most 63; address: printable ASCII,
   http://, https:// or a drawer path; channel id: 32 hex digits, upper case
   accepted). On success `channel_out` (33 bytes) holds the id in lower case
   and 0 is returned; else -1 and `why` says which field and why. */
int pm_source_check_add(const pm_sources *existing, const char *name, const char *endpoint,
                        const char *channel, char *channel_out, char *why, size_t whyn);

/* The system package's source: apkg_client_system_source_get(json 0),
   NAME ENDPOINT CHANNEL-ID PACKAGE (NAME "-" for a bare endpoint). */
typedef struct {
    int  set;
    char name[PM_SOURCE_NAME];
    char endpoint[PM_SOURCE_URL];
    char channel[33];
    char package[64];
} pm_system_source;
int pm_system_parse(const char *text, pm_system_source *out);
/* Which configured source the system choice names: its index in `s`, or -1
   (none chosen, or an endpoint that is no configured source). */
int pm_system_index(const pm_sources *s, const pm_system_source *sys);

/* The page about updates of AROS itself. Every state has its own words: a
   system apkg knows nothing about, one it manages without or with an update
   source, one whose source did not answer, and records that are damaged or
   wait for a recovery. */
typedef enum {
    PM_SYS_UNREGISTERED,    /* apkg was added to an installed AROS */
    PM_SYS_NO_SOURCE,
    PM_SYS_READY,
    PM_SYS_UNREACHABLE,     /* the last check got no answer */
    PM_SYS_INTERRUPTED,
    PM_SYS_DAMAGED
} pm_system_state;
typedef struct {
    const char *root_state;     /* apkg_client_root_status: "absent", "ready"... or "unreadable" */
    const char *diagnostic;     /* why it is not ready, or "" */
    int has_system_package;     /* the root's records name a system package */
    const char *cpu, *abi;      /* "x86_64", "v1" */
    const char *exec;           /* the running exec.library's identification, or NULL */
    const char *root, *volume;  /* "SYS:", and the volume's name or "" */
    const char *distribution, *version, *build;     /* SYS:S/Release, or "" */
    const char *source;         /* the update source in words, or "" */
    const char *how;            /* how an update is installed */
    const char *check;          /* what the last check found, or "" */
    int check_failed;
} pm_system_facts;
pm_system_state pm_system_state_of(const pm_system_facts *);
void pm_system_text(const pm_system_facts *, char *out, size_t n);

/* ------------------------------------------------------------- catalogue */

/* What the row's button does. PM_ACT_RESTART: an installed system package
   that the sources offer in another version; it is never changed while AROS
   runs from it, so the row says it needs a restart instead of offering it. */
typedef enum { PM_ACT_NONE = 0, PM_ACT_INSTALL, PM_ACT_UPDATE, PM_ACT_INSTALLED, PM_ACT_RESTART } pm_action;

/* Whether an installed program can be started from here: the engine's word
   for each package (apkg_client_startable). */
typedef enum { PM_START_UNKNOWN = 0, PM_START_READY, PM_START_NONE, PM_START_BROKEN } pm_start;

/* What a press on the row's button does. An installed application is
   started; one without a program to start (or with a description that
   cannot be used) has its drawer opened instead. What cannot be installed
   has its page opened, which says why. */
typedef enum { PM_ROW_NONE = 0, PM_ROW_INSTALL, PM_ROW_UPDATE, PM_ROW_RUN, PM_ROW_OPEN, PM_ROW_PAGE } pm_rowdoes;

typedef struct {
    char name[256];                 /* the package's id */
    char title[64];                 /* the name people know it by, "" when none is given */
    char version[96];               /* the candidate's, or the installed one */
    unsigned long long revision;
    char source[PM_SOURCE_NAME];    /* "" when no enabled source offers it */
    char authority[128];            /* the publisher's key name */
    char state[24];                 /* the engine's word: install, upgrade, current, ... */
    char also[256];                 /* other sources: SOURCE=VERSION,... */
    char summary[200];
    char category[64];
    int  installed;
    int  place;                     /* where it is: 0 the main drawer, N the N-th place (pm_places) */
    char installed_version[96];
    unsigned long long installed_revision;   /* 0: not stated */
    char requires[600];             /* the offered build's system requirements, as JSON; "" none */
    int  requires_long;             /* they did not fit: ask for the details */
    unsigned long long archive_bytes;   /* the offered build's download, 0 unknown */
    char target[64];                /* the offered build's, "" when none */
    pm_action action;
    pm_start start;                 /* installed rows; see pm_start_apply */
    char why[200];                  /* why it cannot be started, "" */
    char program[256];              /* what Run starts, as the engine names it, "" */
    /* From the presentation layer (pm_present.h), set by the window: the
       day the row became news, 1 new application / 2 new version / 0
       none, and its place in "New and updated" (0: not listed). */
    char news_day[11];
    int  news_kind, news_rank;
    /* From the last refresh's record (pm_news.h): PM_LAST_* or 0, its place
       in "Last refresh", and 1 for an application back after a removal. */
    int  last_kind, last_rank, last_back;
    /* An archive of AROS Archives, or what is installed from one: never
       signed. The upload's file, day, format and address. */
    int  archive;
    char file[128], uploaded[11], format[8], url[260];
    char target_cpu[10], target_abi[4]; /* as the name states them; cpu also "source", "host" */
    /* How far the author says the release is: "stable", "testing" or
       "experimental"; "" when nothing states it. And a newer build beyond
       what is taken by itself: only on the user's word. */
    char maturity[16], preview[96], preview_maturity[16];
} pm_app;
enum { PM_LAST_NEW = 1, PM_LAST_BUILD, PM_LAST_UPDATED, PM_LAST_ADDED };

typedef struct {
    int     n;
    pm_app *v;                      /* malloc'd; pm_apps_free */
    int     updates;                /* rows with PM_ACT_UPDATE */
    int     restarts;               /* rows with PM_ACT_RESTART */
    int     archive_updates;        /* rows of AROS Archives with PM_ACT_UPDATE: not among updates */
} pm_apps;

/* One row per name from the search answer (JSON, apkg_client_source_search
   with json 1) and the installed names (one per line: NAME TAB VERSION TAB
   SUMMARY TAB CATEGORY, any trailing field may be missing). An installed
   name that no source offers is a row of its own, PM_ACT_INSTALLED.
   Rows are sorted by name, case-insensitively. 0, or -1 when the JSON
   cannot be read (out is then empty) or memory runs out. */
int  pm_apps_build(const char *search_json, const char *installed_lines, pm_apps *out);
void pm_apps_free(pm_apps *);

/* The drawers besides the main one that hold applications (apkg_client.h,
   "Places"), from the text of apkg_client_places. */
typedef struct {
    char *path, *names;             /* names: separated by spaces */
    int   here;                     /* 0: its volume is not there now */
} pm_place;
typedef struct { int n; pm_place *v; } pm_places;
int  pm_places_parse(const char *text, pm_places *);   /* 0, or -1 for no memory */
void pm_places_free(pm_places *);
/* The main drawer or the place an application is in. */
const char *pm_places_path(const pm_places *, int place, const char *main);
/* What is in one place, onto the rows of the main drawer: the arguments of
   pm_apps_build, read for that place. A name that is in the main drawer too
   keeps its row there, unless only the one in the place has an update.
   0, or -1 as there; the rows are then as they were. */
int  pm_apps_place(pm_apps *, int place, const char *search_json, const char *installed_lines);
/* The archives of AROS Archives (view_archive_rows) beside the rows there
   are: a row of its own for each offered one, and what is installed from
   there is said on the row it has. Call it last: it orders the rows. 0, or
   -1 as above; the rows are then as they were. */
#define PM_ARCHIVES_NAME "AROS Archives"
int  pm_apps_archives(pm_apps *, const char *json);
/* An archive can only be downloaded or unpacked, not installed. */
int  pm_app_can_get(const pm_app *);
void pm_archive_target(const pm_app *, char *out, size_t n);
/* The built-in source, from the "archives" object of
   apkg_client_source_list_format(json 1), with an empty channel. */
int  pm_archives_source(const char *json, pm_source *out);
/* A place that is not there: its applications get the state "away", so that
   none is offered as if it were not installed. */
int  pm_apps_away(pm_apps *, int place, const char *names);
pm_action pm_action_for(const char *state, int installed);
const char *pm_action_label(pm_action);
/* "Stable", "Testing", "Experimental"; "Not stated" for "". And 0, 1, 2. */
const char *pm_maturity_word(const char *maturity);
int  pm_maturity_level(const char *maturity);
/* The name to show: the title, or the id when there is none. */
const char *pm_app_title(const pm_app *);
/* The lines of apkg_client_startable, NAME TAB STATE TAB TITLE TAB PROGRAM
   TAB REASON, onto the installed rows. A title already set stays. */
void pm_start_apply(pm_apps *, int place, const char *lines);
/* Order the rows by the name shown, case-insensitively, then by id. Titles
   come after pm_apps_build, so the window sorts once it has set them. */
void pm_apps_sort(pm_apps *);
/* The row's button: what it does and the word on it ("" for no button). A
   system package is never started or opened from here. */
pm_rowdoes  pm_row_does(const pm_app *);
const char *pm_row_label(const pm_app *);
/* 1 when the list has to say which source a row comes from: more than one
   source is enabled, or a name is offered by two. */
int  pm_apps_show_source(const pm_apps *, int enabled_sources);
/* The version column: "1.0 -> 1.1" for an update, else the one version. */
void pm_app_version(const pm_app *, char *out, size_t n);
/* Case-insensitive match of `term` in the name, the id, the summary or the
   category, as in arospkg 0.8. */
int  pm_app_matches(const pm_app *, const char *term);
/* One line for the details pane on what the state word means. */
const char *pm_state_text(const char *state);

/* ---------------------------------------------------------------- details */

/* What the engine's kept indexes say about one name
   (apkg_client_source_details): each build offered, in source order. */
#define PM_DETAILS_MAX 8
/* What a build needs (the "needs" object of an offer, or the whole answer of
   apkg_client_installed_needs), ready to show. */
typedef struct {
    int  known;
    char depends[400], recommends[400], conflicts[400], replaces[400], needed_by[400];  /* "name 1.2 or later, name" */
    char system[900];               /* one requirement a line: "crt.library 5: satisfied (...)" */
    int  missing, undetermined, satisfied;
    char missing_text[300];         /* the missing ones, comma-separated */
} pm_needs;
typedef struct {
    char source[PM_SOURCE_NAME], version[96], authority[128], target[64];
    char signature[12], trust[12];  /* valid/invalid/absent/unknown, accepted/rejected/unknown */
    char license[160], repository[256], summary[200], category[64];
    char first_added[11], app_first_added[11];
    unsigned long long revision, archive_bytes;
    int chosen, system, target_matches;
} pm_offer;
typedef struct {
    char name[256], state[24];
    int n;
    pm_offer v[PM_DETAILS_MAX];
    pm_needs needs;                 /* of the chosen offer */
} pm_details;
/* 0, or -1 when the JSON is not that answer (out is then empty). */
int pm_details_parse(const char *json, pm_details *out);
/* 0, or -1 when the JSON is not that object (out is then empty). */
int pm_needs_parse(const char *json, pm_needs *out);
/* The word ARexx's INFO gives: satisfied, missing, undetermined, none; "" when
   it is not known. */
const char *pm_needs_word(const pm_needs *);
/* The offer search chose, or NULL. */
const pm_offer *pm_details_chosen(const pm_details *);
#endif
