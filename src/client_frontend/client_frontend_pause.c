/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The table of pause reasons. It holds only which reasons are on; the sound
 * and hosted-server side of a pause stays with the caller
 * (client_frontend_common.c), so this file compiles on every build and links
 * into the unit tests. */
#include "client_frontend_pause.h"

static bool s_pauseOn[CLIENT_FRONT_PAUSE_COUNT];

/* Whether which names a slot in the table. Compared as an int, because the
   compiler may give the enum an unsigned type. */
static bool pauseInTable(ClientFrontPause which) {
  int i = (int)which;
  return i >= 0 && i < CLIENT_FRONT_PAUSE_COUNT;
}

bool clientFrontPauseSet(ClientFrontPause which, bool on) {
  if (!pauseInTable(which)) return false;
  if (s_pauseOn[which] == on) return false;
  s_pauseOn[which] = on;
  return true;
}

bool clientFrontPauseIsOn(ClientFrontPause which) {
  if (!pauseInTable(which)) return false;
  return s_pauseOn[which];
}

bool clientFrontAnyPause(void) {
  int i;
  for (i = 0; i < CLIENT_FRONT_PAUSE_COUNT; i++) {
    if (s_pauseOn[i]) return true;
  }
  return false;
}
