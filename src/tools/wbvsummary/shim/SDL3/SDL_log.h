/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The names wb_log.h takes from SDL3/SDL_log.h, for the wbvsummary build,
 * which has no SDL. The tool compiles every log call out
 * (WB_LOG_LEVEL above the highest level), so nothing here is ever called.
 */

#ifndef WBVSUMMARY_SHIM_SDL_LOG_H
#define WBVSUMMARY_SHIM_SDL_LOG_H

#include <stdbool.h>

#define SDL_LOG_CATEGORY_CUSTOM 19
typedef int SDL_LogPriority;

/* Format-check markers on wb_log_console; empty here, as SDL leaves them
   for a compiler it has no checks for. */
#define SDL_PRINTF_FORMAT_STRING
#define SDL_PRINTF_VARARG_FUNC(fmtargnumber)

#endif
