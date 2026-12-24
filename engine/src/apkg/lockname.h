/* SPDX-License-Identifier: MIT */
/* A path that leads back to the object behind a lock.
 *
 * NameFromLock starts with the name of the volume. When two mounted volumes
 * have the same name, DOS finds the first of them, which may be the other
 * disk. Then the path starts with the name of the device instead ("DH0:"),
 * which is the only one of its kind. */
#ifndef APKG_LOCKNAME_H
#define APKG_LOCKNAME_H
#ifdef __AROS__
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <string.h>

/* Whether path leads to the volume and handler of lock. */
static inline int lockname_leads(BPTR lock, const char *path) {
    BPTR again = Lock((CONST_STRPTR)path, SHARED_LOCK);
    int same = again && SameLock(lock, again) != LOCK_DIFFERENT;
    if (again)
        UnLock(again);
    return same;
}
/* 1 with the path in out, 0 when there is none that leads back. */
static inline int name_from_lock(BPTR lock, char *out, size_t size) {
    struct DosList *entry;
    char device[108], *rest;
    size_t length = 0;
    if (!lock || size > 0x7fffffffUL ||
        !NameFromLock(lock, (STRPTR)out, (LONG)size))
        return 0;
    if (lockname_leads(lock, out))
        return 1;
    rest = strchr(out, ':');
    entry = LockDosList(LDF_DEVICES | LDF_READ);
    while (rest && !length && (entry = NextDosEntry(entry, LDF_DEVICES)))
        if (entry->dol_Task &&
            entry->dol_Task == ((struct FileLock *)BADDR(lock))->fl_Task) {
            length = (size_t)AROS_BSTR_strlen(entry->dol_Name);
            if (length < sizeof device)
                memcpy(device, AROS_BSTR_ADDR(entry->dol_Name), length);
            else
                length = 0;
        }
    UnLockDosList(LDF_DEVICES | LDF_READ);
    if (!length || length + strlen(rest) + 1 > size) {
        out[0] = 0;
        return 0;
    }
    memmove(out + length, rest, strlen(rest) + 1);
    memcpy(out, device, length);
    if (lockname_leads(lock, out))
        return 1;
    out[0] = 0;
    return 0;
}
#endif
#endif
