/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * A root as arospkg 0.8's commands read one: the catalogue as one index text
 * and one registry entry for each installed package. The modules of 0.8 that
 * work on those texts (components/arospkg/src/libpkg: entries, updates, news,
 * relations) then give the answers, the wording and the JSON that people and
 * scripts know, whatever keeps the root.
 *
 * In a root of this engine both are made from the verified kept channels of
 * the enabled sources and from the installed descriptors. What the channels
 * do not carry (notes, review, runtime tests, builds for other systems) is
 * taken from the unsigned catalogue of AROS Packages when it was fetched; it
 * is shown, and decides nothing. In a root arospkg 0.8 still manages they
 * are its own files, read as they are. Nothing here changes a root. */
#ifndef APKG_EVERYDAY_H
#define APKG_EVERYDAY_H
#include "apkg_client.h"

typedef struct {
    char *name, *text;
} ak_day_record;
/* What the engine makes of the offer in the index: the state words of
 * apkg_client_source_search. */
typedef struct {
    char *name;
    char state[20], source[64];
} ak_day_offer;
typedef struct {
    int legacy, absent;
    int pending;          /* operations that did not finish */
    char target[64];
    char *index;          /* NULL: no catalogue yet */
    size_t index_size;
    long long index_time; /* when it was fetched; -1 unknown */
    char digest[65];      /* names the catalogue in use */
    char catalogue[1024]; /* where it came from */
    ak_day_record *records;
    size_t nrecords;
    ak_day_offer *offers;
    size_t noffers;
} ak_day;

#define AK_DAY_INDEX 1u    /* the catalogue too */
#define AK_DAY_CONTENTS 2u /* file lists in the records */
#define AK_DAY_UNSIGNED "https://raw.githubusercontent.com/tomaszstaniak/arospkg-index/main/index-v3.json"

apkg_status ak_day_read(const char *root, unsigned want, ak_day *, apkg_error **);
void ak_day_free(ak_day *);
/* apkg_client_refresh for a caller that holds what ak_day_read gave it just
 * before (held may be NULL). *same: the catalogue is the one held, whose time
 * was set to now; else it is to be read again. */
apkg_status ak_day_refresh(const char *root, const char *name, int json, const apkg_observer *, ak_day *held,
                           int *same, char **report, apkg_error **);
/* The day a package was installed in its present form, "" when not known. */
void ak_day_installed_when(const char *root, const char *name, char *out, size_t);
/* 1 when 0.8 manages the root and nothing has begun to change that. */
int ak_day_legacy(const char *root);
/* `apkg update` for a root 0.8 manages: its own catalogue file and record. */
apkg_status ak_day_legacy_refresh(const char *root, const char *url, apkg_error **);
/* Where the unsigned catalogue of this root is kept, "" when nowhere. */
void ak_day_unsigned_path(const char *root, int create, char *out, size_t);
#endif
