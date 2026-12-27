# SPDX-License-Identifier: MIT
# Copyright (c) 2026 John Knipper
"""Execute the native probe branch with mocked Exec/DOS, not an AROS runtime.
A resource allocation contains only a Node: ASan detects Library overreads.
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

HEADERS = r'''
#ifndef MOCK_EXEC_H
#define MOCK_EXEC_H
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
typedef char *STRPTR;
typedef const char *CONST_STRPTR;
typedef unsigned long ULONG;
typedef uintptr_t BPTR;
#define SHARED_LOCK 0
struct Node { void *next; };
struct Library { struct Node node; unsigned short lib_Version; };
struct List { void *entry; };
struct Resident { unsigned char rt_Version; };
static struct Resident *rom_module;
struct ExecBase { struct List LibList, ResourceList, DeviceList; };
static struct ExecBase base;
#define SysBase (&base)
static void Forbid(void) {}
static void Permit(void) {}
static struct Node *FindName(struct List *list, STRPTR name) {
    (void)name; return list->entry;
}
static struct Library *OpenLibrary(CONST_STRPTR name, ULONG version) {
    (void)name; (void)version; abort(); /* a requirement is looked at, never opened */
}
static struct Resident *FindResident(CONST_STRPTR name) { (void)name; return rom_module; }
static void CloseLibrary(struct Library *library) { (void)library; }
static BPTR Lock(CONST_STRPTR path, int mode) { (void)mode; return !access(path, R_OK); }
static void UnLock(BPTR lock) { (void)lock; }
#endif
'''
HARNESS = r'''
#include <assert.h>
#include "system.c"
int main(void) {
    struct Node *resource = malloc(sizeof *resource);
    assert(resource);
    base.ResourceList.entry = resource;
    ak_probe r = {0};
    strcpy(r.type, "resource"); strcpy(r.id, "FileSystem.resource");
    probe(&r); assert(r.state == 0 && r.version == -1);
    r.min_version = 1;
    probe(&r); assert(r.state == 2 && r.version == -1);
    base.ResourceList.entry = NULL;
    probe(&r); assert(r.state == 1 && r.version == -1);
    free(resource);
    struct Library device = {0}; device.lib_Version = 5;
    base.DeviceList.entry = &device;
    strcpy(r.type, "device"); strcpy(r.id, "test.device");
    probe(&r); assert(r.state == 0 && r.version == 5);
    r.min_version = 6;
    probe(&r); assert(r.state == 1 && r.version == 5);
    base.DeviceList.entry = NULL;
    probe(&r); assert(r.state == 1 && r.version == -1);

    /* A library: loaded, in ROM, in LIBS: (a file of that name here), absent. */
    struct Library loaded = {0}; loaded.lib_Version = 7;
    struct Resident module = {41};
    strcpy(r.type, "library"); strcpy(r.id, "test.library"); r.min_version = 7;
    base.LibList.entry = &loaded;
    probe(&r); assert(r.state == 0 && r.version == 7);
    base.LibList.entry = NULL; rom_module = &module;
    probe(&r); assert(r.state == 0 && r.version == 41);
    rom_module = NULL;
    probe(&r); assert(r.state == 1 && r.version == -1);
    FILE *f = fopen("LIBS:test.library", "wb"); assert(f);
    fputs("$VER: test.library 9.2 (1.1.2026)", f); fclose(f);
    probe(&r); assert(r.state == 0 && r.version == 9);
    r.min_version = 10;
    probe(&r); assert(r.state == 1 && r.version == 9);
    base.LibList.entry = &loaded; /* an old one in memory, the file decides */
    probe(&r); assert(r.state == 1 && r.version == 9);
    base.LibList.entry = NULL;
    f = fopen("LIBS:test.library", "wb"); assert(f); fputs("no version", f); fclose(f);
    probe(&r); assert(r.state == 2 && r.version == -1);
    r.min_version = 0;
    probe(&r); assert(r.state == 0 && r.version == -1);
    return 0;
}
'''

class NativeProbe(unittest.TestCase):
    def test_resources_devices_and_libraries(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            for name in ('exec/execbase.h', 'exec/libraries.h', 'exec/resident.h', 'proto/dos.h', 'proto/exec.h'):
                p = d / name; p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(HEADERS)
            (d / 'probe.c').write_text(HARNESS)
            command = shlex.split(os.environ.get('CC', 'cc')) + [
                '-std=c99', '-O1', '-D__AROS__', '-fsanitize=address,undefined',
                '-ffunction-sections', '-fdata-sections',
                '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                '-I' + str(d), '-I' + str(ROOT / 'include'),
                '-I' + str(ROOT / 'src/apkg'), str(d / 'probe.c'), '-o', str(d / 'probe')]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(d / 'probe')], capture_output=True, text=True, cwd=d)
            self.assertEqual(result.returncode, 0, result.stderr)

if __name__ == '__main__':
    unittest.main()
