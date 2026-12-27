/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The engine's status for an error of the components from arospkg: a job
 * keeps the kind of its failure, so the window advises about the disk only
 * where the disk is the matter. */
#ifndef PM_STATUS_H
#define PM_STATUS_H
#include "apkg.h"
#include "../libpkg/pkg.h"

static inline int pm_status(pkg_status st)
{
    switch (st) {
    case PKG_OK:               return APKG_OK;
    case PKG_E_LOCKED:         return APKG_BUSY;
    case PKG_E_STALE_LOCK:
    case PKG_E_UNRESOLVED_TXN: return APKG_RECOVERY_REQUIRED;
    case PKG_E_NOT_FOUND:      return APKG_NOT_FOUND;
    case PKG_E_EXISTS:
    case PKG_E_CONFLICT:       return APKG_CONFLICT;
    case PKG_E_VERIFY:         return APKG_INTEGRITY;
    case PKG_E_ARCHIVE:        return APKG_INVALID;
    case PKG_E_IO:             return APKG_IO;
    case PKG_E_NOMEM:          return APKG_NOMEM;
    case PKG_E_INTERRUPTED:
    case PKG_E_CANCELLED:      return APKG_CANCELLED;
    case PKG_E_NETWORK:        return APKG_NETWORK;
    case PKG_E_REQUIRES:       return APKG_REQUIREMENT;
    case PKG_E_REQUIRED:       return APKG_DEPENDENCY;
    case PKG_E_LAUNCH:         return APKG_UNSUPPORTED;
    }
    return APKG_UNSUPPORTED;
}
#endif
