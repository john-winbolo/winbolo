/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The web client's record of work the browser turned away
 * (src/wasm/web_gpu_refusal.c), which sdl_gpu_web.c keeps for its device:
 *
 *   - web_gpu_refusal: reports with no error refuse nothing; one error
 *                      refuses from then on, kept with its message, and the
 *                      reports still to come after the device has let go
 *                      are taken in safely.
 */

#include <string.h>

#include "test_harness.h"
#include "wasm/web_gpu_refusal.h"

int run_web_gpu_refusal(void) {
  static const char kWhy[] = "Invalid CommandBuffer \"scene3d frame\".xx";
  WebGpuRefusal *r = webGpuRefusalNew();
  int i;

  UT_ASSERT(r != NULL);
  UT_ASSERT(!webGpuRefused(r));
  UT_ASSERT(strcmp(webGpuRefusalWhy(r), "") == 0);

  /* A submit's two scopes, validation and out of memory, answered with no
     error, frame after frame. */
  for (i = 0; i < 100; i++) {
    webGpuRefusalHold(r);
    webGpuRefusalHold(r);
    webGpuRefusalAnswer(r, false, NULL, 0);
    webGpuRefusalAnswer(r, false, "", 0);
  }
  UT_ASSERT(!webGpuRefused(r));

  /* One answered with an error: refused, with its message (the length the
     browser gave, not the whole string), and still so after more reports
     with none. */
  webGpuRefusalHold(r);
  webGpuRefusalHold(r);
  webGpuRefusalAnswer(r, true, kWhy, sizeof kWhy - 3);
  webGpuRefusalAnswer(r, false, NULL, 0);
  UT_ASSERT_MSG(webGpuRefused(r), "an error report refuses nothing");
  UT_ASSERT_MSG(strcmp(webGpuRefusalWhy(r),
                       "Invalid CommandBuffer \"scene3d frame\".") == 0,
                "why: %s", webGpuRefusalWhy(r));
  webGpuRefusalHold(r);
  webGpuRefusalAnswer(r, true, "later", 5);
  UT_ASSERT(webGpuRefused(r));
  UT_ASSERT(strncmp(webGpuRefusalWhy(r), "Invalid", 7) == 0);

  /* A message longer than is kept is cut, and ends. */
  {
    char longWhy[400];
    WebGpuRefusal *s = webGpuRefusalNew();
    UT_ASSERT(s != NULL);
    memset(longWhy, 'x', sizeof longWhy);
    webGpuRefusalHold(s);
    webGpuRefusalAnswer(s, true, longWhy, sizeof longWhy);
    UT_ASSERT(webGpuRefused(s));
    UT_ASSERT(strlen(webGpuRefusalWhy(s)) > 0 &&
              strlen(webGpuRefusalWhy(s)) < sizeof longWhy);
    webGpuRefusalDrop(s);
  }

  /* The device goes with two reports still to come: each is taken in, and
     the last frees the record. */
  webGpuRefusalHold(r);
  webGpuRefusalHold(r);
  webGpuRefusalDrop(r);
  webGpuRefusalAnswer(r, true, "gone", 4);
  webGpuRefusalAnswer(r, false, NULL, 0);

  /* No record, as with no memory for one: never refused. */
  UT_ASSERT(!webGpuRefused(NULL));
  UT_ASSERT(strcmp(webGpuRefusalWhy(NULL), "") == 0);
  UT_ASSERT(webGpuRefusalHold(NULL) == NULL);
  webGpuRefusalAnswer(NULL, true, "x", 1);
  webGpuRefusalDrop(NULL);
  return 0;
}
