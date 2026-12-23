/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * What present.c asks of AROS's Shell, for apkg on other systems: is this a
 * terminal, and nothing about how it looks. */
#include "../../components/arospkg/third_party/aros-xterm/aros_tty_client.h"
#include <proto/dos.h>
#include <unistd.h>

BPTR Output(void) { return 1; }
LONG IsInteractive(BPTR handle) { return isatty((int)handle) ? DOSTRUE : DOSFALSE; }
LONG aros_tty_control(BPTR handle, XtyControl *control) {
    (void)handle;
    (void)control;
    return DOSFALSE;
}
