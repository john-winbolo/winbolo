/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * wbvsummary_host.c - the host side of the log viewer's decoder, for a
 * program with no window.
 *
 * The decode files (screen.c, blocks.c, players.c, ...) call into the
 * viewer's window, renderer, sound, message and language code, which
 * wbvsummary does not link. These do nothing: the summary reads the
 * decoder's world after each step and never needs anything drawn, played or
 * shown. tests/unit/test_logviewer_stubs.c does the same for the unit tests.
 *
 * The spectator-feed translators are here too: spectator_replay.c pulls in
 * the server headers, and only a live spectator feed calls them, never a
 * recording loaded from bytes.
 */

#include <stdint.h>

#include "lv_global.h"
#include "backend.h"
#include "lang_message.h"
#include "spectator_replay.h"

void lv_frontEndDrawMainScreen(screen *value, screenMines *mineView,
                               screenTanks *tks, screenGunsight *gs,
                               screenBullets *sBullet, screenLgm *lgms,
                               int32_t srtDelay, bool isPillView,
                               int edgeX, int edgeY);
void lv_frontEndPlaySound(sndEffects value);
void lv_frontEndSetGameInformation(bool clear, BYTE versionMajor,
                                   BYTE versionMinor, BYTE versionRevision,
                                   char *mapName, BYTE gameType,
                                   bool hiddenMines, BYTE aiType,
                                   int32_t startDelay, int32_t timeLimit,
                                   BYTE *wbnKey, int32_t startTime);
void lv_startOfLog(void);
void lv_updateItem(BYTE itemType, BYTE itemNumber, BYTE owner, BYTE x,
                   BYTE y, BYTE armour, BYTE shells, BYTE mines, bool inTank);
void lv_windowRemoveEvents(void);
void lv_windowEventsRewound(void);
void lv_drawResizeRenderTarget(void);
void lv_messageCreate(void);
void lv_messageDestroy(void);
void lv_messageAddItem(char *top, char *bottom);
void lv_messageDrainQueue(void);
char *langGetText(langid id);
const char *langGetTextFmt(langid id, const MessageArgs *args);

void lv_frontEndDrawMainScreen(screen *value, screenMines *mineView,
                               screenTanks *tks, screenGunsight *gs,
                               screenBullets *sBullet, screenLgm *lgms,
                               int32_t srtDelay, bool isPillView,
                               int edgeX, int edgeY) {
  (void)value; (void)mineView; (void)tks; (void)gs; (void)sBullet;
  (void)lgms; (void)srtDelay; (void)isPillView; (void)edgeX; (void)edgeY;
}

void lv_frontEndPlaySound(sndEffects value) { (void)value; }

void lv_frontEndSetGameInformation(bool clear, BYTE versionMajor,
                                   BYTE versionMinor, BYTE versionRevision,
                                   char *mapName, BYTE gameType,
                                   bool hiddenMines, BYTE aiType,
                                   int32_t startDelay, int32_t timeLimit,
                                   BYTE *wbnKey, int32_t startTime) {
  (void)clear; (void)versionMajor; (void)versionMinor; (void)versionRevision;
  (void)mapName; (void)gameType; (void)hiddenMines; (void)aiType;
  (void)startDelay; (void)timeLimit; (void)wbnKey; (void)startTime;
}

void lv_startOfLog(void) {}

void lv_updateItem(BYTE itemType, BYTE itemNumber, BYTE owner, BYTE x,
                   BYTE y, BYTE armour, BYTE shells, BYTE mines, bool inTank) {
  (void)itemType; (void)itemNumber; (void)owner; (void)x; (void)y;
  (void)armour; (void)shells; (void)mines; (void)inTank;
}

void lv_windowRemoveEvents(void) {}
void lv_windowEventsRewound(void) {}
void lv_finished(void) {}

void lv_windowAddEvent(int eventType, int kind, int mapX, int mapY, char *msg) {
  (void)eventType; (void)kind; (void)mapX; (void)mapY; (void)msg;
}

void lv_windowAddHighlight(char *msg, uint32_t seekMs, int mapX, int mapY) {
  (void)msg; (void)seekMs; (void)mapX; (void)mapY;
}

void lv_windowAddSummary(char *msg) { (void)msg; }
void lv_windowStop(int corruptLog) { (void)corruptLog; }
void lv_drawResizeRenderTarget(void) {}
void lv_messageCreate(void) {}
void lv_messageDestroy(void) {}
void lv_messageAddItem(char *top, char *bottom) { (void)top; (void)bottom; }
void lv_messageDrainQueue(void) {}

/* Message text: never shown, so every string is empty. */
char *langGetText(langid id) {
  static char empty[1] = "";
  (void)id;
  return empty;
}

const char *langGetTextFmt(langid id, const MessageArgs *args) {
  (void)id;
  (void)args;
  return "";
}

int specReplayWriteHeader(const SpecReplayHeaderInfo *info, BYTE *out, int cap) {
  (void)info; (void)out; (void)cap;
  return -1;
}

int specReplayTranslateKeyframe(const BYTE *payload, int payloadLen,
                                BYTE *out, int cap,
                                const BYTE **ctrl, int *ctrlLen) {
  (void)payload; (void)payloadLen; (void)out; (void)cap;
  if (ctrl != NULL) *ctrl = NULL;
  if (ctrlLen != NULL) *ctrlLen = 0;
  return -1;
}

int specReplayTranslateEvents(const BYTE *payload, int payloadLen,
                              BYTE *out, int cap) {
  (void)payload; (void)payloadLen; (void)out; (void)cap;
  return -1;
}
