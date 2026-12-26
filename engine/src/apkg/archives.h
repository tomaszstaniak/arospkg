/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * AROS Archives as a software source (archives.c). */
#ifndef APKG_ARCHIVES_H
#define APKG_ARCHIVES_H
#include "apkg_client.h"
#include "internal.h"

#define ARCHIVES_ID 65
/* Names an archive where a signed source offers the same name. */
#define ARCHIVES_PREFIX "archives/"

enum { AK_ARCHIVE_OTHER, AK_ARCHIVE_ZIP, AK_ARCHIVE_LHA };
/* DATA: icons, themes and documents, for any system; no application. */
enum { AK_COMPAT_NO, AK_COMPAT_UNKNOWN, AK_COMPAT_DATA, AK_COMPAT_YES };
typedef struct {
    char id[ARCHIVES_ID];
    char category[64], file[128], version[64], summary[320];
    char cpu[10], abi[4]; /* empty: the file name does not say; cpu also "source", "host" */
    uint64_t size, date;  /* date: YYYYMMDDhhmm of the upload, 0 unknown */
    unsigned system;      /* YYYYMM: the month of the system it is for, 0 not said */
    int format, compat;
} ak_archive;
/* Sorted by name and platform, the newest of each first. */
typedef struct {
    ak_archive *v;
    size_t n, unread; /* unread: lines that describe no archive */
    long long fetched;
} ak_archives;

const char *ak_archives_address(void);
int ak_archives_enabled(const char *root);
apkg_status ak_archives_enable(const char *root, int on);
void ak_archives_facts(const char *root, ak_source_kept_info *);
apkg_status ak_archives_refresh(const char *root, int *changed, char detail[160]);
apkg_status ak_archives_parse(const char *text, size_t size, const char *target, ak_archives *);
/* Empty while the source is off or was not read yet. */
apkg_status ak_archives_read(const char *root, const char *target, ak_archives *);
void ak_archives_free(ak_archives *);
/* By name, with or without the prefix: the one for this system if there is
 * one, else one that explains why not. NULL when the name is unknown. */
const ak_archive *ak_archives_find(const ak_archives *, const char *name);
/* The i-th is the newest of its name and platform. */
int ak_archive_first(const ak_archives *, size_t i);
int ak_archive_newer(const ak_archive *, const ak_archive *);
int ak_archive_matches(const ak_archive *, const char *text);
const char *ak_archive_format_word(const ak_archive *);
const char *ak_archive_compat_word(const ak_archive *);
void ak_archive_date(const ak_archive *, char out[11]);
void ak_archive_url(const ak_archive *, char *out, size_t);
apkg_status ak_archive_json(const ak_archive *, char **);
/* To a path that is not there. The index has only a size to compare; the
 * digest is the local one of what came. */
apkg_status ak_archive_fetch_observed(const ak_archive *, const char *path, const apkg_observer *, apkg_digest *, apkg_error **);
/* Its version as an installed application has it: without a leading v. */
void ak_archive_version(const ak_archive *, char out[80]);
apkg_status ak_archive_install(const char *root, const ak_archive *, apkg_confirm_fn, void *user, const apkg_observer *,
                               apkg_result **, apkg_error **);
/* The observer, which may be NULL, gets the progress of the download and can
 * cancel it. */
apkg_status ak_archive_download(const ak_archive *, const char *directory, char path[AK_PATH], const apkg_observer *, apkg_digest *,
                                apkg_error **);
apkg_status ak_archive_extract(const ak_archive *, const char *directory, char path[AK_PATH], const apkg_observer *, apkg_digest *,
                               apkg_error **);
#endif
