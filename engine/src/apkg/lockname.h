/* SPDX-License-Identifier: MIT */
/* A path that leads back to the object behind a lock.
 *
 * NameFromLock starts with the name of the volume. Two mounted volumes may
 * have the same name (an installed system and a USB stick with another one),
 * and DOS takes the first in its list, which is the one mounted last. Such a
 * path may name the other disk now, or from the moment a disk is connected.
 * The name of the device ("DH0:") is the only one of its kind.
 *
 * device_path_from_lock: for a path that is worked with. It starts with the
 *   device, so a disk connected later cannot take its place.
 * name_from_lock: for a path that is shown, or kept and compared later. It
 *   starts with the volume as long as that leads to the object. */
#ifndef APKG_LOCKNAME_H
#define APKG_LOCKNAME_H
#ifdef __AROS__
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <string.h>
#include <strings.h>

/* Whether path leads to the very object of lock. The same volume is not
 * enough: a path cut short or changed on the way names another object. */
static inline int lockname_leads(BPTR lock, const char *path) {
    BPTR again = Lock((CONST_STRPTR)path, SHARED_LOCK);
    int same = again && SameLock(lock, again) == LOCK_SAME;
    if (again)
        UnLock(again);
    return same;
}
/* The name of the device whose handler is task, with its colon. */
static inline int lockname_device(struct MsgPort *task, char *out, size_t size) {
    struct DosList *entry = LockDosList(LDF_DEVICES | LDF_READ);
    size_t length = 0;
    while (task && !length && (entry = NextDosEntry(entry, LDF_DEVICES)))
        if (entry->dol_Task == task) {
            length = (size_t)AROS_BSTR_strlen(entry->dol_Name);
            if (length + 2 > size)
                break;
            memcpy(out, AROS_BSTR_ADDR(entry->dol_Name), length);
            strcpy(out + length, ":");
        }
    UnLockDosList(LDF_DEVICES | LDF_READ);
    return length && length + 2 <= size;
}
static inline int lockname_path(BPTR lock, char *out, size_t size, int device_first) {
    char device[108], *rest;
    size_t head, tail;
    if (!lock || !size || size > 0x7fffffffUL)
        return 0;
    if (!NameFromLock(lock, (STRPTR)out, (LONG)size)) {
        out[0] = 0;
        return 0;
    }
    if (!device_first && lockname_leads(lock, out))
        return 1;
    rest = strchr(out, ':');
    if (rest && lockname_device(((struct FileLock *)BADDR(lock))->fl_Task,
                                device, sizeof device)) {
        char volume[108];
        size_t old = (size_t)(rest + 1 - out);
        head = strlen(device);
        tail = strlen(rest + 1) + 1;
        if (old < sizeof volume && head + tail <= size) {
            memcpy(volume, out, old);
            memmove(out + head, rest + 1, tail);
            memcpy(out, device, head);
            if (lockname_leads(lock, out))
                return 1;
            if (old + tail <= size) {
                memmove(out + old, out + head, tail);
                memcpy(out, volume, old);
            } else {
                out[0] = 0;
            }
        }
    }
    if (device_first && out[0] && lockname_leads(lock, out))
        return 1;
    out[0] = 0;
    return 0;
}
static inline int name_from_lock(BPTR lock, char *out, size_t size) {
    return lockname_path(lock, out, size, 0);
}
static inline int device_path_from_lock(BPTR lock, char *out, size_t size) {
    return lockname_path(lock, out, size, 1);
}
/* How many mounted volumes a path that starts with a volume's name could
 * mean, with their devices in out ("DH0:, DH1:"). 0 when it starts with a
 * device or an assign, which there is only one of. */
static inline int lockname_volumes(const char *path, char *out, size_t size) {
    struct MsgPort *tasks[8];
    struct DosList *entry;
    const char *colon = strchr(path, ':');
    const LONG kinds = LDF_ALL;
    int count = 0, first = 1;
    size_t length = colon ? (size_t)(colon - path) : 0;
    if (size)
        out[0] = 0;
    if (!length || memchr(path, '/', length))
        return 0;
    entry = LockDosList(kinds | LDF_READ);
    while ((entry = NextDosEntry(entry, kinds))) {
        if ((size_t)AROS_BSTR_strlen(entry->dol_Name) != length ||
            strncasecmp((const char *)AROS_BSTR_ADDR(entry->dol_Name), path, length))
            continue;
        if (first && entry->dol_Type != DLT_VOLUME)
            break; /* what DOS finds first is no volume */
        first = 0;
        if (entry->dol_Type == DLT_VOLUME) {
            if (count < (int)(sizeof tasks / sizeof tasks[0]))
                tasks[count] = entry->dol_Task;
            count++;
        }
    }
    UnLockDosList(kinds | LDF_READ);
    for (int i = 0; i < count && i < (int)(sizeof tasks / sizeof tasks[0]); i++) {
        char device[108];
        size_t used = strlen(out);
        if (lockname_device(tasks[i], device, sizeof device) &&
            used + strlen(device) + 3 <= size) {
            if (used)
                strcat(out, ", ");
            strcat(out, device);
        }
    }
    return count;
}
#endif
#endif
