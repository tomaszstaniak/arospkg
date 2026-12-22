/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The commands people type: apkg install folio, apkg list, apkg update.
 * They work on SYS:Packages (or --root DRAWER) without naming it, as
 * arospkg 0.8 did, and use the plans, words and engine calls of PkgManager.
 * A drawer still managed by arospkg 0.8 is taken over in place first. */
#ifndef APKG_CLASSIC_H
#define APKG_CLASSIC_H
/* 1 when the line is one of these commands: --root is given before or after
 * the command, or its first word is not a drawer (no ':' and no '/'). */
int apkg_classic_wanted(int argc, char **argv);
/* 0 done, 5 usage or a question left unanswered, 10 failed: 0.8's codes. */
int apkg_classic_main(int argc, char **argv);
extern const char apkg_classic_help[];
#endif
