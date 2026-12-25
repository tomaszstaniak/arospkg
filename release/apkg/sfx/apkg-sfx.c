/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * The self-extracting form of the apkg archive for AROS: this program with
 * the archive's ZIP appended. Mainline AROS has no ZIP unpacker of its own,
 * so the file unpacks itself, with the same ZIP reader apkg uses for
 * authors' archives (arospkg's libpkg: every member path is checked before
 * anything is written; no volume names, no "..", no absolute paths).
 *
 *     <file> [TO <drawer>]
 *
 * The ZIP holds one drawer (and its icon); it is unpacked into the drawer
 * this file is in, or into TO. An existing drawer of that name is never
 * written over. Started from its icon, it offers to run Install.
 *
 * The end of the file is a trailer of 96 bytes, little endian:
 *   "APKGSFX1"  offset (8)  length (8)  SHA-256 of the ZIP (32)
 *   name of the drawer the ZIP holds (32, NUL padded)  "APKGSFXE"
 * The ZIP's SHA-256 is checked before anything is written. */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/workbench.h>
#include <workbench/startup.h>
#include <intuition/intuition.h>
#include <dos/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pkg_sha256.h"
#include "arc.h"
#include "lockname.h"

static const char version[] __attribute__((used)) = "$VER: apkg-sfx 1.0 (18.12.2026)";
#define TRAILER 96

static struct WBStartup *wb;
static char text[1400];

/* Says something: on the console from a Shell, in a requester from an icon. */
static int say(const char *gadgets)
{
    if (!wb) {
        printf("%s\n", text);
        return 0;
    }
    struct EasyStruct es = { sizeof(struct EasyStruct), 0, (CONST_STRPTR)"apkg",
                             (CONST_STRPTR)"%s", (CONST_STRPTR)gadgets };
    return (int)EasyRequest(NULL, &es, NULL, (IPTR)text);
}

static unsigned long long le64(const unsigned char *p)
{
    unsigned long long v = 0;
    int i;
    for (i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

int main(int argc, char **argv)
{
    char dir[1024], self[1200], to[1024], top[40], target[1100], icon[1110], tmp[64], why[160];
    unsigned char t[TRAILER], digest[PKG_SHA256_LEN];
    unsigned char *zip = NULL;
    struct pkg_sha256 c;
    FILE *f;
    long size;
    unsigned long long off, len;
    BPTR lock;
    int rc = 20;

    if (argc == 0) wb = (struct WBStartup *)argv;
    if (!device_path_from_lock(GetProgramDir(), dir, sizeof dir)) {
        snprintf(text, sizeof text, "Cannot tell which drawer this program is in.");
        say("OK");
        return 20;
    }
    strcpy(self, dir);
    if (wb) {
        AddPart((STRPTR)self, wb->sm_ArgList[0].wa_Name, sizeof self);
    } else {
        char name[256];
        GetProgramName((STRPTR)name, sizeof name);
        AddPart((STRPTR)self, FilePart((STRPTR)name), sizeof self);
    }
    strcpy(to, dir);
    if (!wb) {
        IPTR args[1] = { 0 };
        struct RDArgs *rda = ReadArgs((CONST_STRPTR)"TO/K", args, NULL);
        if (!rda) {
            PrintFault(IoErr(), (CONST_STRPTR)"apkg");
            printf("Usage: %s [TO <drawer>]\n", FilePart((STRPTR)self));
            return 10;
        }
        if (args[0]) snprintf(to, sizeof to, "%s", (char *)args[0]);
        FreeArgs(rda);
    }

    f = fopen(self, "rb");
    if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < TRAILER ||
        fseek(f, size - TRAILER, SEEK_SET) || fread(t, 1, TRAILER, f) != TRAILER) {
        snprintf(text, sizeof text, "Cannot read %s.", self);
        goto out;
    }
    off = le64(t + 8);
    len = le64(t + 16);
    memcpy(top, t + 56, 32);
    top[32] = 0;
    if (memcmp(t, "APKGSFX1", 8) || memcmp(t + 88, "APKGSFXE", 8) || !top[0] ||
        strpbrk(top, ":/") || off + len + TRAILER != (unsigned long long)size || !len) {
        snprintf(text, sizeof text, "%s is not a complete apkg archive.\n"
                 "Download it again.", self);
        goto out;
    }
    zip = malloc((size_t)len);
    if (!zip || fseek(f, (long)off, SEEK_SET) || fread(zip, 1, (size_t)len, f) != len) {
        snprintf(text, sizeof text, "Cannot read the archive in %s.", self);
        goto out;
    }
    fclose(f);
    f = NULL;
    pkg_sha256_init(&c);
    pkg_sha256_update(&c, zip, (size_t)len);
    pkg_sha256_final(&c, digest);
    if (memcmp(digest, t + 24, PKG_SHA256_LEN)) {
        snprintf(text, sizeof text, "%s is damaged (its checksum does not match).\n"
                 "Nothing was written. Download it again.", self);
        goto out;
    }

    strcpy(target, to);
    if (!AddPart((STRPTR)target, (CONST_STRPTR)top, sizeof target)) goto out;
    snprintf(icon, sizeof icon, "%s.info", target);
    lock = Lock((CONST_STRPTR)to, SHARED_LOCK);
    if (!lock) {
        snprintf(text, sizeof text, "%s does not exist.", to);
        rc = 10;
        goto out;
    }
    UnLock(lock);
    if ((lock = Lock((CONST_STRPTR)target, SHARED_LOCK)) || (lock = Lock((CONST_STRPTR)icon, SHARED_LOCK))) {
        UnLock(lock);
        snprintf(text, sizeof text, "%s already exists. Nothing was written.\n"
                 "Rename or delete it, or unpack somewhere else (TO <drawer>).", target);
        rc = 10;
        goto out;
    }

    snprintf(tmp, sizeof tmp, "T:apkg-sfx-%lx.zip", (unsigned long)(IPTR)FindTask(NULL));
    f = fopen(tmp, "wb");
    if (!f || fwrite(zip, 1, (size_t)len, f) != len || fclose(f)) {
        f = NULL;
        DeleteFile((CONST_STRPTR)tmp);
        snprintf(text, sizeof text, "Cannot write %s. Check that T: has free space. Nothing was unpacked.", tmp);
        goto out;
    }
    f = NULL;
    if (arc_extract(tmp, to, "", 1073741824L, 2147483647L, NULL, NULL, why)) {
        DeleteFile((CONST_STRPTR)tmp);
        snprintf(text, sizeof text, "Could not unpack into %s: %s", to, why[0] ? why : "unreadable archive");
        goto out;
    }
    DeleteFile((CONST_STRPTR)tmp);
    rc = 0;
    if (wb) {
        snprintf(text, sizeof text, "Unpacked into %s.\n\nRun Install now?", target);
        if (say("Install|Not now") == 1) {
            char install[1200];
            strcpy(install, target);
            AddPart((STRPTR)install, (CONST_STRPTR)"Install", sizeof install);
            OpenWorkbenchObject((STRPTR)install, TAG_DONE);
        }
        free(zip);
        return 0;
    }
    snprintf(text, sizeof text, "Unpacked into %s.\n"
             "Next: double-click Install in that drawer, or in a Shell:\n"
             "  CD \"%s\"\n  Execute Install", target, target);
out:
    if (f) fclose(f);
    free(zip);
    say("OK");
    return rc;
}
