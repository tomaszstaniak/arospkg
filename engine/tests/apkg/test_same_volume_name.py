# SPDX-License-Identifier: MIT
"""Two mounted volumes with the same name: a path leads to the disk it came from."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
# A DOS with a list of volumes and devices, two disks and the drawers on them.
# As on AROS, an entry added later stands first and DOS takes the first match.
DOS = r'''
#ifndef MOCK_DOS
#define MOCK_DOS
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
typedef const char *CONST_STRPTR; typedef char *STRPTR; typedef void *BPTR;
typedef int32_t LONG; typedef uint32_t ULONG;
struct MsgPort { int disk; };
#define BADDR(p) (p)
#define AROS_BSTR_ADDR(p) (p)
#define AROS_BSTR_strlen(p) strlen(p)
#define SHARED_LOCK (-2)
#define LOCK_DIFFERENT (-1)
#define LOCK_SAME 0
#define LOCK_SAME_VOLUME 1
#define DLT_DEVICE 0
#define DLT_DIRECTORY 1
#define DLT_VOLUME 2
#define LDF_READ 1
#define LDF_DEVICES 4
#define LDF_VOLUMES 8
#define LDF_ASSIGNS 16
#define LDF_ALL (LDF_DEVICES | LDF_VOLUMES | LDF_ASSIGNS)
struct DosList { struct DosList *next; int dol_Type; struct MsgPort *dol_Task; const char *dol_Name; };
struct FileLock { struct MsgPort *fl_Task; char path[200]; };
static struct MsgPort disk[3] = {{0}, {1}, {2}};
static struct DosList head;
static int open_locks, list_locks;
static const char *cut_name; /* NameFromLock gives this place instead */
static void mount(int type, int which, const char *name) {
    struct DosList *e = calloc(1, sizeof *e);
    e->dol_Type = type; e->dol_Task = &disk[which]; e->dol_Name = name;
    e->next = head.next; head.next = e;
}
static struct DosList *LockDosList(int flags) { (void)flags; list_locks++; return &head; }
static void UnLockDosList(int flags) { (void)flags; list_locks--; }
static struct DosList *NextDosEntry(struct DosList *e, int flags) {
    while ((e = e->next))
        if (flags & (e->dol_Type == DLT_DEVICE ? LDF_DEVICES : e->dol_Type == DLT_VOLUME ? LDF_VOLUMES : LDF_ASSIGNS))
            return e;
    return NULL;
}
static BPTR Lock(CONST_STRPTR path, int mode) {
    const char *colon = strchr(path, ':');
    struct DosList *e = &head;
    (void)mode;
    while (colon && (e = NextDosEntry(e, LDF_ALL)))
        if (strlen(e->dol_Name) == (size_t)(colon - path) && !strncasecmp(e->dol_Name, path, (size_t)(colon - path))) {
            struct FileLock *l = calloc(1, sizeof *l);
            if (strstr(path, "gone")) { free(l); return NULL; }
            l->fl_Task = e->dol_Task; strcpy(l->path, colon + 1); open_locks++; return l;
        }
    return NULL;
}
static void UnLock(BPTR lock) { if (lock) { free(lock); open_locks--; } }
static int SameLock(BPTR a, BPTR b) {
    struct FileLock *x = a, *y = b;
    if (x->fl_Task != y->fl_Task) return LOCK_DIFFERENT;
    return strcasecmp(x->path, y->path) ? LOCK_SAME_VOLUME : LOCK_SAME;
}
static int NameFromLock(BPTR lock, STRPTR out, LONG size) {
    struct FileLock *l = lock; struct DosList *e = &head;
    while ((e = NextDosEntry(e, LDF_VOLUMES)))
        if (e->dol_Task == l->fl_Task)
            return snprintf(out, (size_t)size, "%s:%s", e->dol_Name, cut_name ? cut_name : l->path) < size;
    return 0;
}
#endif
'''
PROBE = r'''
#include <assert.h>
#include "lockname.h"
static void both(const char *device, const char *place) {
    char given[200], path[200], volume[200];
    struct FileLock *l, *back;
    snprintf(given, sizeof given, "%s:%s", device, place);
    l = Lock(given, SHARED_LOCK); assert(l);
    assert(device_path_from_lock(l, path, sizeof path) && !strcmp(path, given));
    assert(name_from_lock(l, volume, sizeof volume));
    back = Lock(volume, SHARED_LOCK); assert(back && SameLock(l, back) == LOCK_SAME);
    UnLock(back); UnLock(l);
}
int main(int argc, char **argv) {
    const char *places[] = {"", "Packages", "Packages/dockbar/Data"};
    int order = atoi(argv[1]); char out[200], small[12];
    struct FileLock *l;
    (void)argc;
    mount(DLT_DEVICE, 0, "DH0"); mount(DLT_DEVICE, 1, "DH1"); mount(DLT_DEVICE, 2, "DH2");
    mount(DLT_VOLUME, order, "AROS");
    mount(DLT_DIRECTORY, order, "SYS");
    /* One disk of the name: shown by its volume, worked with by its device. */
    snprintf(out, sizeof out, "DH%d:Packages", order);
    l = Lock(out, SHARED_LOCK);
    assert(name_from_lock(l, out, sizeof out) && !strcmp(out, "AROS:Packages"));
    assert(device_path_from_lock(l, out, sizeof out));
    assert(lockname_volumes("AROS:Packages", small, sizeof small) == 1);
    {   /* The second disk is connected while the path is in use. */
        struct FileLock *later;
        mount(DLT_VOLUME, 1 - order, "Aros");
        later = Lock("AROS:Packages", SHARED_LOCK);
        assert(SameLock(l, later) == LOCK_DIFFERENT); UnLock(later);
        later = Lock(out, SHARED_LOCK);
        assert(SameLock(l, later) == LOCK_SAME); UnLock(later);
    }
    UnLock(l);
    for (int i = 0; i < 3; i++) { both("DH0", places[i]); both("DH1", places[i]); }
    assert(lockname_volumes("AROS:Packages", out, sizeof out) == 2);
    assert(!strcmp(out, order ? "DH0:, DH1:" : "DH1:, DH0:"));
    assert(lockname_volumes("aros:", out, sizeof out) == 2);
    assert(lockname_volumes("AROS:", small, sizeof small) == 2 && strlen(small) < sizeof small);
    assert(!lockname_volumes("SYS:Packages", out, sizeof out) && !lockname_volumes("DH0:", out, sizeof out));
    assert(!lockname_volumes("dockbar", out, sizeof out) && !lockname_volumes("a/AROS:", out, sizeof out));
    assert(!lockname_volumes("https://apkg.cc", out, sizeof out) && !lockname_volumes(":", out, sizeof out));
    /* On the right disk but another object: no path at all. */
    cut_name = "Packages/dock"; l = Lock("DH0:Packages/dockbar", SHARED_LOCK);
    assert(!device_path_from_lock(l, out, sizeof out) && !*out);
    assert(!name_from_lock(l, out, sizeof out) && !*out);
    cut_name = NULL; UnLock(l);
    /* Too small a buffer: no path, and nothing written behind it. */
    l = Lock("DH0:Packages/dockbar", SHARED_LOCK);
    assert(!device_path_from_lock(l, small, sizeof small)); UnLock(l);
    /* A volume without a device of its own keeps its name. */
    { static struct MsgPort loose = {7}; mount(DLT_VOLUME, 0, "Loose"); head.next->dol_Task = &loose; }
    l = Lock("Loose:x", SHARED_LOCK);
    assert(device_path_from_lock(l, out, sizeof out) && !strcmp(out, "Loose:x")); UnLock(l);
    assert(!open_locks && !list_locks);
    return 0;
}
'''


class SameVolumeName(unittest.TestCase):
    def test_paths_stay_on_their_disk_in_both_orders_of_mounting(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            for name in ('dos/dos.h', 'dos/dosextens.h', 'proto/dos.h'):
                header = root / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text(DOS)
            (root / 'probe.c').write_text(PROBE)
            command = shlex.split(os.environ.get('CC', 'cc')) + [
                '-D_DEFAULT_SOURCE', '-D_DARWIN_C_SOURCE', '-D__AROS__', '-Wall', '-Wextra', '-Wno-unused-function',
                '-std=c99', '-O1', '-fsanitize=address,undefined', '-I' + str(root),
                '-I' + str(ROOT / 'src/apkg'), str(root / 'probe.c'), '-o', str(root / 'probe')]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            for order in '01':
                with self.subTest(first=order):
                    result = subprocess.run([str(root / 'probe'), order], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
    unittest.main()
