/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * wbvsummary's two output files, summary.json and tracks.json, written into
 * a directory together: both are in place after a run that succeeds, and
 * neither after one that fails.
 */

#ifndef WBVSUMMARY_WRITE_OUTPUTS_H
#define WBVSUMMARY_WRITE_OUTPUTS_H

#include "lv_summary.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Write out->summary as dir/summary.json and out->tracks (when not NULL) as
   dir/tracks.json. Returns 1 on success, 0 on failure. */
int wbvsummaryWriteOutputs(const char *dir, const LvSummaryOutput *out);

#ifdef __cplusplus
}
#endif

#endif
