/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * gamefront_wasm.h - How the browser client was launched
 *
 * The page URL is read once, at page start, into a WasmLaunch (main_wasm.c),
 * and the game-start code takes its mode from that instead of reading the
 * URL itself. The page's one-time setup and the per-game start are separate
 * calls. Included only by files under src/wasm.
 */

#ifndef GAMEFRONT_WASM_H
#define GAMEFRONT_WASM_H

#include "global.h"        /* MAP_STR_SIZE, PLAYER_NAME_LEN */
#include "../gui/input.h"  /* keyItems */

typedef enum {
  WASM_GAME_PRACTICE,   /* single player, opened in the in-game lobby */
  WASM_GAME_TUTORIAL,
  WASM_GAME_JOIN        /* ?game_key= / /join/<key>, or ?proxyURL= */
} WasmGameMode;

typedef struct {
  WasmGameMode mode;
  char gameKey[128];              /* ?game_key=, empty when absent */
  char devProxy[1024];            /* ?proxyURL=, empty when absent */
  char password[MAP_STR_SIZE];    /* ?password=, seeds the join password */
  char name[PLAYER_NAME_LEN];     /* ?name=, unvalidated */
  bool showMenu;                  /* true when the page should open on the
                                     menu rather than go straight into mode */
  bool inPage;                    /* true for a join started from the page's
                                     game finder; false for a page opened from
                                     a /join/ link or a dev proxy, and for
                                     every other game */
  bool guest;                     /* true for a finder join the player chose
                                     to play as a guest: the join code mint
                                     opens the guest dialog without first
                                     asking WinBolo.net without a name */
} WasmLaunch;

/* Set up what lasts for the life of the page, once, before any game: seed the
 * player name, the tracker and WinBolo.net token fields, the tank options and
 * the default keys, load the language, create the window on the page's canvas,
 * bring up sound and the brains list, and set the message handler. The menu's
 * background game is made later, by main_wasm.c, only if the menu shows.
 * Settings synced or changed after this are never seeded again by a game
 * start. Returns FALSE if the window cannot be created. */
bool gameFrontWasmSetup(keyItems *keys);

/* The page's preferences document, in memory for the page (prefs.c). */
#define WASM_PREFS_PATH "/WinBolo.json"

/* The 3D view's keys after a preferences document's [KEYS] (kSection, a
   cJSON object, or NULL where the document has none) is applied to keys:
   a default the document does not name that another of the player's keys
   already has is left unbound, and not written back while it stays so, as
   on the desktop (gamefront.c, key_claims.h). */
struct cJSON;
void gameFrontWasmView3dKeysGiveWay(keyItems *keys, const struct cJSON *kSection);
/* The same for the chat line's second key. */
void gameFrontWasmMessageKeyGivesWay(keyItems *keys, const struct cJSON *kSection);

/* Make the menu's shared background game on a newly picked map and set it as
 * the shared one (bgGameGetShared). Leaves none and logs when it cannot be
 * made. main_wasm.c calls it, when there is none, each time the menu or the
 * finder is about to show: on the page's first menu and on each return to
 * the menu after a single-player game. */
void wasmBackgroundGameCreate(void);

/* Free the shared background game, its sim and its bots' brains, and clear
 * the shared pointer. No-op when there is none. main_wasm.c calls it before
 * each game starts. */
void wasmBackgroundGameDestroy(void);

/* Start the game the launch describes: join through the relay or dev proxy,
 * the guided tutorial, or single player. Resets the per-game state (game
 * options, password, server address, map file, tutorial step) first and
 * leaves the page-lifetime settings alone. Returns FALSE on an init failure
 * or a failed join; a failed join has already been reported through
 * wasmReportConnectFailure. */
bool gameFrontWasmStart(const char *cmdLine, keyItems *keys,
                        const WasmLaunch *launch);

#endif /* GAMEFRONT_WASM_H */
