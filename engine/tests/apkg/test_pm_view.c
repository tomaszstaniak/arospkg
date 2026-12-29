/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * Prints PkgManager's ARexx answers for a root: test_pm_view.py reads them.
 *   test_pm_view ROOT info NAME [FIELD] | requirements NAME | outdated
 * With no arguments, checks the parts that need no root. */
#include "../../components/arospkg/src/pkgmanager/pm_view.h"
#include "apkg_client.h"
int ak_unpack_author_archive(const char *, const char *, char[160]);
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char out[65536];

/* The window's Cancel, at the first progress event. */
static apkg_event_action stop(void *user, const apkg_event *event)
{
    (void)event;
    ++*(int *)user;
    return APKG_REQUEST_CANCEL;
}

static int parts(void)
{
    char line[200];
    assert(pm_view_may_be_archive(NULL));
    assert(pm_view_may_be_archive(""));
    assert(pm_view_may_be_archive("00000000000000000000000000000000"));
    assert(!pm_view_may_be_archive("00000000000000000000000000000001"));
    assert(pm_view_has_field("category", 8) && !pm_view_has_field("cat", 3) && !pm_view_has_field("source", 6));
    assert(!strcmp(pm_view_error_code(APKG_BUSY, "", 0), "LOCKED"));
    assert(!strcmp(pm_view_error_code(APKG_REQUIREMENT, "", 0), "REQUIRES"));
    assert(!strcmp(pm_view_error_code(APKG_DEPENDENCY, "an installed package needs it", 0), "REQUIRED"));
    assert(!strcmp(pm_view_error_code(APKG_DEPENDENCY, NULL, 0), "REQUIRES"));
    assert(!strcmp(pm_view_error_code(APKG_TRUST, "", 0), "VERIFY"));
    assert(!strcmp(pm_view_error_code(APKG_NOT_FOUND, "", 1), "CANNOTRUN"));
    assert(!*pm_view_error_code(APKG_CANCELLED, "", 0));
    assert(!pm_view_verified("Verification of a/b 1 (revision 1)\nSignature: verified\nok 12\nchanged 1\nmissing 0\nunknown 3\n", line,
                             sizeof line));
    assert(!strcmp(line, "12 as installed, 1 changed locally, 0 missing, 3 not the package's"));
    assert(!pm_view_verified("X\nok 2\nchanged 1\nedited 2\nmissing 4\n", line, sizeof line));
    assert(!strcmp(line, "2 as installed, 3 changed locally, 4 missing, 0 not the package's"));
    assert(pm_view_verified(NULL, line, sizeof line) && pm_view_verified("ok", line, sizeof line));
    puts("pm_view: OK");
    return 0;
}

int main(int argc, char **argv)
{
    int rc;
    if (argc == 1) return parts();
    if (argc < 3) return 99;
    if (!strcmp(argv[2], "info")) rc = pm_view_info(argv[1], argv[3], argc > 4 ? argv[4] : "", out, sizeof out);
    else if (!strcmp(argv[2], "requirements")) rc = pm_view_requirements(argv[1], argv[3], out, sizeof out);
    else if (!strncmp(argv[2], "legacy-", 7)) {
        /* What the window shows and does in a drawer of arospkg 0.8. */
        char *text = NULL;
        rc = 0;
        if (!strcmp(argv[2], "legacy-installed")) text = pm_view_legacy_installed(argv[1]);
        else if (!strcmp(argv[2], "legacy-search")) text = pm_view_legacy_search(argv[1]);
        else rc = pm_view_legacy_verify(argv[1], argv[3], &text, out, sizeof out) ? 10 : 0;
        if (rc == 0 && !text) rc = 20;
        if (text) snprintf(out, sizeof out, "%s", text);
        free(text);
    }
    else if (!strcmp(argv[2], "archives")) {
        char *text = pm_view_archive_rows(argv[1], argc > 3);
        if (text) puts(text);
        rc = text ? 0 : 20;
        free(text);
        return rc;
    }
    else if (!strcmp(argv[2], "get")) {
        char how[600], why[300] = "";
        apkg_client_unpacker(ak_unpack_author_archive);     /* as the window does */
        int seen = 0, cancel = argc > 6;
        apkg_observer observer = {stop, &seen, NULL};
        rc = pm_view_archive_get(argv[1], argv[3], argc > 5 && *argv[5], argv[4], cancel ? &observer : NULL, how, sizeof how,
                                 why, sizeof why);
        if (cancel) return rc == APKG_CANCELLED && seen == 1 ? 0 : 20;
        rc = rc ? 10 : 0;
        snprintf(out, sizeof out, "%s", rc ? why : how);
    }
    else rc = pm_view_outdated(argv[1], out, sizeof out);
    puts(out);
    return rc < 0 ? 98 : rc;
}
