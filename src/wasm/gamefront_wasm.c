/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * gamefront_wasm.c - WASM game frontend (skips all dialogs)
 *
 * Replaces gui/sdl3/gamefront.c for the WASM build.
 * Instead of showing dialogs, immediately starts
 * a single-player practice game on the built-in map.
 */

#include <SDL3/SDL.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

#include <emscripten.h>
#include <emscripten/html5.h>

#include "bolo_rand.h"
#include "client_frontend_common.h"  /* clientFrontTellScenarioPlayer */
#include "client_frontend_connect.h"
#include "client_frontend_sp.h"
#include "client_sim.h"
#include "control_event.h"
#include "global.h"
#include "lobby_bot_pools.h"
#include "platform_net.h"
#include "client_net.h"
#include "gui_message.h"
#include "everard_map.h"
#include "frontend.h"
#include "server_sim.h"
#include "server_text.h"   /* serverTextSanitize, SERVER_NAME_LEN / SERVER_DESC_LEN */
#include "word_filter.h"
#include "../server/server_lifecycle.h"
#include "../server/server_dedicated_log.h"
#include "../scenario/scenario_host.h"
#include "../gui/brainsHandler.h"
#include "../gui/clientmutex.h"
#include "../gui/gamefront.h"
#include "../gui/input.h"
#include "../gui/lang.h"
#include "../gui/scn_panel_prefs.h"
#include "../gui/sound.h"
#include "../gui/winbolo.h"
#include "../gui/sdl3/sdl3draw.h"
#include "../gui/sdl3/hud_chat.h"  /* hudChatDestWord, hudChatDestParse */
#include "../gui/sdl3/bg_game.h"
#include "../gui/sdl3/tutorial_maps.h"
#include "../winbolonet/winbolonet_core.h"
#include "../gui/sdl3/sdl3imgui.h"
#include "../gui/sdl3/dialogs/imgui_mapchooser.h"
#include "../gui/sdl3/dialogs/server_address_parse.h"  /* parseServerAddressPaste */
#include "../gui/sdl3/luabrainshandler.h"
#include "../gui/sdl3/input_gamepad.h"
#include "../gui/sdl3/build_cursor.h"
#include "../gui/voice.h"
#include "../common/prefs.h"
#include "../gui/sdl3/view3d_detail.h"
#include "../gui/sdl3/skin_source.h"  /* the skin's values, view3d_prefs.inc */
#include "../gui/sdl3/key_claims.h"   /* keyDefaultGiveWay */
#include "cJSON.h"
#include "playername_validate.h"  /* playerNameValidate — the guest dialog's name check */
#include "gamefront_wasm.h"

/* Forward declaration */
extern void sdl3MessageHandler(const char *message, const char *title);
extern void wasmReportConnectFailure(const char *reason);  /* main_wasm.c */
extern void wbPrefsPumpUpload(uint64_t nowMs);  /* prefs_bridge_wasm.c */

/* Mint a fresh single-use join code from the reusable game_key by awaiting
 * Module.wbMintJoinCode (POST /api/join, cookie-authed) via ASYNCIFY — mirrors
 * prefs_bridge_wasm.c's fetch helpers. Writes the code into out (up to outSize)
 * on HTTP 200; on any other outcome writes a malloc'd reason string through
 * *errOut (caller frees) when the backend supplied one. On a 401,
 * navigateOn401 non-zero sends the page to the WinBolo.net login and back;
 * zero marks the page signed out and leaves it where it is.
 *
 * Guest play: guestMode is WASM_MINT_GUEST_* below. textJson holds the
 * translated text of the page's guest dialog (wasmGuestDialogText); NULL
 * leaves the dialog out, and a 401 then behaves as it did before guests. The
 * dialog runs inside the same awaited call, so this returns once, with the
 * outcome: *guestOut is set to 1 when the code was minted for a guest.
 * Returns the HTTP status, WASM_MINT_CANCELLED when the player closed the
 * dialog with Cancel, or -1 on a transport error. */
EM_ASYNC_JS(int, wasmMintJoinCode,
            (const char *gameKey, char *out, int outSize, char **errOut,
             int navigateOn401, int guestMode, const char *textJson,
             int *guestOut), {
    try {
        let text = null;
        if (textJson) {
            try { text = JSON.parse(UTF8ToString(textJson)); }
            catch (e) { text = null; }
        }
        const r = await Module.wbMintJoinCode(UTF8ToString(gameKey),
                                              navigateOn401 !== 0,
                                              { guest: guestMode, text: text });
        if (r && r.guest === true) {
            setValue(guestOut, 1, 'i32');
        }
        if (r && r.cancelled === true) {
            return -2;
        }
        if (r && r.status === 200 && typeof r.code === 'string') {
            stringToUTF8(r.code, out, outSize);
        } else if (r && typeof r.error === 'string') {
            const len = lengthBytesUTF8(r.error) + 1;
            const p = _malloc(len);
            stringToUTF8(r.error, p, len);
            setValue(errOut, p, '*');
        }
        return (r && r.status) ? r.status : -1;
    } catch (e) {
        console.error('[join] mint failed', e);
        return -1;
    }
});

/* guestMode for wasmMintJoinCode. NONE asks without a name and offers the
 * guest dialog only when WinBolo.net answers 401 with guest_allowed true.
 * ASK opens the dialog straight away: the player chose Play as guest in the
 * finder. AGAIN asks again under the name WinBolo.net gave the last guest
 * code of this join (a password retry), opening the dialog only if that
 * fails. */
#define WASM_MINT_GUEST_NONE  0
#define WASM_MINT_GUEST_ASK   1
#define WASM_MINT_GUEST_AGAIN 2

/* What wasmMintJoinCode returns when the player cancelled the guest dialog. */
#define WASM_MINT_CANCELLED   (-2)

/* WinBolo.net's longest guest name, in characters. */
#define WASM_GUEST_NAME_MAX_CHARS 32

/* The guest dialog's text, as the JSON object shell.html's wbMintJoinCode
 * reads. Returns a malloc'd string (caller frees), or NULL when it cannot be
 * built, which leaves guest play out of the mint. */
static char *wasmGuestDialogText(void) {
  static const struct {
    const char *key;
    int         id;
  } kText[] = {
    { "prompt",      STR_WEB_GUEST_PROMPT },
    { "nameLabel",   STR_WEB_GUEST_NAME },
    { "play",        STR_WEB_GUEST_PLAY },
    { "signIn",      STR_DLGWBN_SIGNIN_OK },
    { "cancel",      STR_CANCEL },
    { "invalid",     STR_WEB_GUEST_NAME_INVALID },
    { "taken",       STR_WEB_GUEST_NAME_TAKEN },
    { "notAllowed",  STR_WEB_GUEST_NOT_ALLOWED },
    { "tryLater",    STR_WEB_GUEST_TRY_LATER },
    { "tooLong",     STR_WEB_GUEST_NAME_TOO_LONG },
    { "unreachable", STR_WEB_JOIN_CODE_UNREACHABLE },
  };
  cJSON *obj = cJSON_CreateObject();
  char *json;
  size_t i;
  if (obj == NULL) return NULL;
  /* langGetText hands back a shared buffer; cJSON copies each string
   * before the next call overwrites it. */
  for (i = 0; i < sizeof(kText) / sizeof(kText[0]); i++) {
    cJSON_AddStringToObject(obj, kText[i].key, langGetText(kText[i].id));
  }
  json = cJSON_PrintUnformatted(obj);
  cJSON_Delete(obj);
  return json;
}

/* The translated reason a guest name is refused, for a validation failure. */
static const char *wasmGuestNameErrorText(PlayerNameValidationError err) {
  switch (err) {
    case PLAYER_NAME_ERR_EMPTY:           return langGetText(STR_DLGSETNAME_BLANK_ERR);
    case PLAYER_NAME_ERR_RESERVED_PREFIX: return langGetText(STR_DLGSETNAME_STAR_ERR);
    case PLAYER_NAME_ERR_RESERVED_SUFFIX: return langGetText(STR_NAME_INVALID_RESERVED_SUFFIX);
    case PLAYER_NAME_ERR_MIXED_SCRIPTS:   return langGetText(STR_NAME_INVALID_MIXED_SCRIPTS);
    case PLAYER_NAME_ERR_INVALID_UTF8:
    case PLAYER_NAME_ERR_DISALLOWED_CHAR:
    case PLAYER_NAME_ERR_TOO_LONG:
    default:                              return langGetText(STR_NAME_INVALID_CHARS);
  }
}

/* The guest dialog's name check, called from shell.html (Module.ccall) when
 * the player submits a name, before anything is sent. The page is waiting
 * inside wasmMintJoinCode then, so this must never suspend: it only reads
 * the string and the language table. Returns "N" and the name to send
 * (whitespace stripped and normalised, as playerNameValidate leaves it), or
 * "E" and the translated reason it was refused. The reply lives in a static
 * buffer that the next call overwrites; ccall copies it out at once. */
EMSCRIPTEN_KEEPALIVE
const char *wbWasmGuestNameCheck(const char *name) {
  static char reply[512];
  char stripped[256];
  char validated[PLAYER_NAME_LEN];
  PlayerNameValidationError err = PLAYER_NAME_OK;
  const unsigned char *p;
  size_t chars = 0;

  SDL_strlcpy(stripped, name ? name : "", sizeof(stripped));
  playerNameStripWhitespace(stripped);
  /* Characters, not bytes: count every byte that does not continue a UTF-8
   * sequence. A name cut short by the copy above is far past the limit
   * already. */
  for (p = (const unsigned char *)stripped; *p != '\0'; p++) {
    if ((*p & 0xC0) != 0x80) chars++;
  }
  if (chars > WASM_GUEST_NAME_MAX_CHARS) {
    snprintf(reply, sizeof(reply), "E%s",
             langGetText(STR_WEB_GUEST_NAME_TOO_LONG));
    return reply;
  }
  if (!playerNameValidate(stripped, validated, sizeof(validated), &err)) {
    snprintf(reply, sizeof(reply), "E%s", wasmGuestNameErrorText(err));
    return reply;
  }
  snprintf(reply, sizeof(reply), "N%s", validated);
  return reply;
}

/* Default user-facing message for a mint failure when the backend gave no
 * error body of its own. */
static const char *gameFrontMintFailReason(int status) {
  switch (status) {
    case WASM_MINT_CANCELLED: return langGetText(STR_WEB_JOIN_CANCELLED);
    case 401: return langGetText(STR_WEB_JOIN_NEED_SIGNIN);
    case 403: return langGetText(STR_WEB_JOIN_NOT_ACCEPTING);
    case 404: return langGetText(STR_WEB_JOIN_LINK_INVALID);
    case 409: return langGetText(STR_WEB_JOIN_GAME_FULL);
    default:  return langGetText(STR_WEB_JOIN_CODE_UNREACHABLE);
  }
}


/* Parse "server=host:port" from a proxy URL query string.
 * Fills serverHost (up to hostSize bytes) and *serverPort. */
static void parseProxyServerParam(const char *proxyUrl,
                                   char *serverHost, int hostSize,
                                   unsigned short *serverPort) {
  const char *sp = strstr(proxyUrl, "server=");
  if (!sp) {
    strncpy(serverHost, "localhost", (size_t)hostSize - 1);
    serverHost[hostSize - 1] = '\0';
    *serverPort = 27500;
    return;
  }
  sp += 7; /* skip "server=" */

  /* Copy until '&' or end */
  char tmp[256] = "";
  int i = 0;
  while (sp[i] && sp[i] != '&' && i < (int)sizeof(tmp) - 1) {
    tmp[i] = sp[i];
    i++;
  }
  tmp[i] = '\0';

  /* Split "host:port", "[ipv6]:port", "[ipv6]" or a bare IPv6 address the
   * same way the join dialog does; no port means 27500. */
  char portText[16];
  serverHost[0] = '\0';
  *serverPort = 27500;
  if (parseServerAddressPaste(tmp, serverHost, (size_t)hostSize,
                              portText, sizeof(portText)) &&
      portText[0] != '\0') {
    *serverPort = (unsigned short)atoi(portText);
  }
}

/* -------------------------------------------------------
 * Game playing options (global state)
 * ------------------------------------------------------- */
char fileName[FILENAME_MAX];
char password[MAP_STR_SIZE];
bool hiddenMines;
aiType compTanks = aiNone;
gameType gametype;
int32_t startDelay;
int32_t timeLen;
bool gameFrontRemeber;

/* UDP stuff */
char gameFrontName[PLAYER_NAME_LEN];
char gameFrontUdpAddress[FILENAME_MAX];
unsigned short gameFrontMyUdp;
unsigned short gameFrontTargetUdp;

char gameFrontTrackerAddr[FILENAME_MAX];
unsigned short gameFrontTrackerPort;
bool gameFrontTrackerEnabled;

/* Winbolo.net settings */
char gameFrontWbnToken[FILENAME_MAX];
char gameFrontWbnTokenExpiry[FILENAME_MAX];
bool gameFrontWbnUse;
static int gameFrontWbnRank = -1;
static int gameFrontWbnRankTotal = 0;
static WbnStats gameFrontWbnStats;
static char gameFrontWbnAuthMethod[32];
static bool gameFrontWbnSignedOut;

/* Dialog states */
openingStates dlgState = openStart;

/* Saved dialog position (-1 = no saved position). The wasm build never
 * reads or persists these, but the shared SDL3 dialog code references
 * the symbols. */
int gameFrontDialogX = -1;
int gameFrontDialogY = -1;

/* Lobby players/map divider offsets ([WINDOW] section on desktop). The wasm
 * build does not keep these between page loads, but the shared lobby dialog
 * code (imgui_lobby.cpp) references the symbols. */
float gameFrontLobbySplit = 0.0f;
float gameFrontLobbySplitRecap = 0.0f;

/* Map overview pop-out geometry and camera state ([WINDOW] section on
   desktop). The wasm build never opens the pop-out — a browser tab has no
   second OS window — but sdl3imgui.cpp is shared and references the
   symbols. */
int   gameFrontOverviewW = 640;
int   gameFrontOverviewH = 640;
int   gameFrontOverviewX = -1;
int   gameFrontOverviewY = -1;
float gameFrontOverviewZoom = 1.0f;
bool  gameFrontOverviewFollow = TRUE;
bool  gameFrontShowMapOverview = FALSE;
bool  gameFrontFullScreen = FALSE;

/* The 3D view's settings, their values until changed and their keys in the
   WINDOW section, shared with the desktop's gamefront.c. */
#include "../gui/sdl3/view3d_prefs.inc"

/* ---- The 3D view's settings on this device ----
   The WINDOW section is the device's own: it is neither sent to WinBolo.net
   nor taken from it (prefs.c), and the page's preferences document lasts
   only as long as the page. So the browser keeps the section's 3D view
   keys itself, in its localStorage under VIEW3D_LOCAL_ITEM: they are put
   into the document before the 3D settings are read from it, and kept
   again whenever they are written. */
#define VIEW3D_LOCAL_ITEM "wbView3dSettings"
#define VIEW3D_LOCAL_PREFIX "3D View"

/* The item's text, malloc'd, or NULL where there is none or the browser
   keeps nothing for the page. */
EM_JS(char *, wasmView3dLocalGetJs, (const char *item), {
  try {
    var v = window.localStorage.getItem(UTF8ToString(item));
    if (!v) return 0;
    var n = lengthBytesUTF8(v) + 1;
    var p = _malloc(n);
    if (p) stringToUTF8(v, p, n);
    return p;
  } catch (e) {
    return 0;
  }
});

/* Keeps text as the item, where it differs from what is kept. */
EM_JS(void, wasmView3dLocalPutJs, (const char *item, const char *text), {
  try {
    var name = UTF8ToString(item);
    var v = UTF8ToString(text);
    if (window.localStorage.getItem(name) !== v) window.localStorage.setItem(name, v);
  } catch (e) {
  }
});

/* Puts the kept 3D view keys into the WINDOW section of the page's
   document, before gameFrontView3dPrefsRead reads them. */
static void wasmView3dLocalLoad(void) {
  char *text = wasmView3dLocalGetJs(VIEW3D_LOCAL_ITEM);
  cJSON *kept = text != NULL ? cJSON_Parse(text) : NULL;
  cJSON *item;
  free(text);
  if (!cJSON_IsObject(kept)) {
    cJSON_Delete(kept);
    return;
  }
  prefsHoldWrites(true);
  cJSON_ArrayForEach(item, kept) {
    if (item->string == NULL || !cJSON_IsString(item) ||
        strncmp(item->string, VIEW3D_LOCAL_PREFIX, strlen(VIEW3D_LOCAL_PREFIX)) != 0) {
      continue;
    }
    prefsSetString("WINDOW", item->string, item->valuestring);
  }
  prefsHoldWrites(false);
  prefsFlush();
  cJSON_Delete(kept);
}

/* Keeps the WINDOW section's 3D view keys, as the document has them now. */
static void wasmView3dLocalSave(void) {
  size_t size = 0;
  char *doc = SDL_LoadFile(WASM_PREFS_PATH, &size);
  cJSON *root = doc != NULL ? cJSON_ParseWithLength(doc, size) : NULL;
  cJSON *window = cJSON_GetObjectItemCaseSensitive(root, "WINDOW");
  cJSON *kept = cJSON_CreateObject();
  cJSON *item;
  SDL_free(doc);
  if (cJSON_IsObject(window) && kept != NULL) {
    cJSON_ArrayForEach(item, window) {
      if (item->string == NULL || !cJSON_IsString(item) ||
          strncmp(item->string, VIEW3D_LOCAL_PREFIX, strlen(VIEW3D_LOCAL_PREFIX)) != 0) {
        continue;
      }
      cJSON_AddStringToObject(kept, item->string, item->valuestring);
    }
    if (cJSON_GetArraySize(kept) > 0) {
      char *text = cJSON_PrintUnformatted(kept);
      if (text != NULL) wasmView3dLocalPutJs(VIEW3D_LOCAL_ITEM, text);
      cJSON_free(text);
    }
  }
  cJSON_Delete(kept);
  cJSON_Delete(root);
}

/* ---- The chat line's keys giving way to the player's ----
   As on the desktop (gamefront.c): left unbound when the player uses the
   default for something else, and not written back while it stays so. */
static const struct { const char *name; int dflt; }
s_messageKeys[MESSAGE_BIND_SLOTS] = {
  { "Message",        DEFAULT_MESSAGE },
  { "Message Allies", DEFAULT_MESSAGE_ALLIES },
  { "Message All",    DEFAULT_MESSAGE_ALL },
};
static bool s_messageKeyHeld[MESSAGE_BIND_SLOTS];

void gameFrontWasmMessageKeysGiveWay(keyItems *keys, const cJSON *kSection) {
  int i;
  for (i = 0; i < MESSAGE_BIND_SLOTS; i++) {
    bool named = kSection != NULL &&
                 cJSON_GetObjectItemCaseSensitive(kSection, s_messageKeys[i].name) != NULL;
    if (named || keys->kiMessage[i] != s_messageKeys[i].dflt) continue;
    if (keyChordDefaultGiveWay(keys, &keys->kiMessage[i], false, i != MESSAGE_BIND_LAST))
      s_messageKeyHeld[i] = true;
  }
}

/* ---- The 3D view's keys giving way to the player's ----
   As on the desktop (gamefront.c): the 3D view's keys came after the
   others, so a player's preferences may already give one of their defaults
   to another action. Such a key, when the document does not name it, is
   left unbound, and not written back while it stays unbound, so the default
   is offered again once the key is free. */
#define VIEW3D_WEB_KEY_COUNT 4
static bool s_view3dKeyHeld[VIEW3D_WEB_KEY_COUNT];

static int *wasmView3dKey(keyItems *keys, int i, const char **name, int *dflt) {
  switch (i) {
    case 0: *name = "3D View";            *dflt = DEFAULT_VIEW3D;            return &keys->kiView3d;
    case 1: *name = "3D View Slide Up";   *dflt = DEFAULT_VIEW3D_SLIDE_UP;   return &keys->kiView3dSlideUp;
    case 2: *name = "3D View Slide Down"; *dflt = DEFAULT_VIEW3D_SLIDE_DOWN; return &keys->kiView3dSlideDown;
    case 3: *name = "3D View Straight Down"; *dflt = DEFAULT_VIEW3D_STRAIGHT_DOWN;
            return &keys->kiView3dStraightDown;
    default: *name = NULL;                *dflt = 0;                         return NULL;
  }
}

void gameFrontWasmView3dKeysGiveWay(keyItems *keys, const cJSON *kSection) {
  int i;
  for (i = 0; i < VIEW3D_WEB_KEY_COUNT; i++) {
    const char *name;
    int dflt;
    int *field = wasmView3dKey(keys, i, &name, &dflt);
    bool named;
    if (field == NULL) continue;
    named = kSection != NULL && cJSON_GetObjectItemCaseSensitive(kSection, name) != NULL;
    /* Only the default itself gives way: a key the player chose on this
       page stays theirs. */
    if (named || *field != dflt) continue;
    if (keyDefaultGiveWay(keys, field, false)) {
      s_view3dKeyHeld[i] = true;
      printf("[WASM] Key \"%s\" left unbound: its default key is already bound "
             "to another action\n", name);
    }
  }
}

/* True when the i'th key is one left unbound above and still is, so it is
   not written. Once the player has bound it, it is written from then on as
   any other key, unbound again included. */
static bool wasmView3dKeyLeftOut(int i, int code) {
  if (i < 0 || i >= VIEW3D_WEB_KEY_COUNT) return false;
  if (code != 0) s_view3dKeyHeld[i] = false;
  return s_view3dKeyHeld[i];
}

/* Scenario panel position, size and two opacities (-1 = never moved/resized/set;
 * [WINDOW] section on desktop). The wasm build does not keep these between
 * page loads, but the shared scenario panel in sdl3imgui.cpp reads and writes
 * the symbols. */
int gameFrontScnPanelX = -1;
int gameFrontScnPanelY = -1;
int gameFrontScnPanelScale = -1;
int gameFrontScnPanelBgAlpha = -1;
int gameFrontScnPanelTextAlpha = -1;
bool gameFrontScnPanelCloseAsk = TRUE;

/* The Scenario Text window's place, size, opacities and shown flag, for the
 * same reason as the scenario panel's above. */
int gameFrontScnTextX = -1;
int gameFrontScnTextY = -1;
int gameFrontScnTextW = -1;
int gameFrontScnTextH = -1;
int gameFrontScnTextBgAlpha = -1;
int gameFrontScnTextTextAlpha = -1;
bool gameFrontScnTextShown = TRUE;
/* Who the chat line sends to (gamefront.h). This browser keeps it under
 * CHAT_DEST_LOCAL_ITEM: the WINDOW section's document lives only as long as
 * the page. */
int gameFrontChatDest = HUD_CHAT_ALL;
#define CHAT_DEST_LOCAL_ITEM "wbChatDestination"
/* The web has no pop-outs, so this is never set, but the shared code reads
 * it. */
bool gameFrontScnTextPopped = FALSE;
int gameFrontScnTextPopX = -1;
int gameFrontScnTextPopY = -1;
int gameFrontScnTextPopW = SCN_TEXT_POPOUT_DEFAULT_W;
int gameFrontScnTextPopH = SCN_TEXT_POPOUT_DEFAULT_H;

bool isServer = FALSE;
bool useAutoslow;
bool useAutohide;
bool wantRejoin;

/* NAT/UPnP toggles — wasm client never hosts a server, but the shared
 * settings dialog references these globals. */
bool gameFrontUseUpnp = FALSE;
bool gameFrontUseNatTraversal = FALSE;

/* Client-hosting settings ([HOSTING] section). A browser tab cannot listen
 * for connections, so nothing here is ever applied to a server — the values
 * exist because the shared settings and UDP-setup dialogs read them. The
 * defaults mirror gamefront.c so anything that echoes one shows the number
 * the desktop build would. */
unsigned short gameFrontHostingPort             = 27500;
bool           gameFrontHostingAllowSpec        = TRUE;
bool           gameFrontHostingAllowGuests      = TRUE;
int            gameFrontHostingPausesPerPlayer  = SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT;
bool           gameFrontHostingScripts          = TRUE;
int            gameFrontHostingMaxSpec          = 16;
int            gameFrontHostingSpecDelay        = HOSTING_SPEC_DELAY_DEFAULT_SECS;
int            gameFrontHostingUploadPolicy     = UPLOAD_POLICY_ALLOW;
int            gameFrontHostingUploadMaxFiles   = 64;
int            gameFrontHostingUploadMaxStorage = 8;
char           gameFrontHostingUploadDir[FILENAME_MAX] = "";
int            gameFrontHostingScriptUploadPolicy     = SCRIPT_UPLOAD_OFF;
bool           gameFrontHostingShareScripts           = TRUE;
int            gameFrontHostingScriptUploadMaxFiles   = 32;
int            gameFrontHostingScriptUploadMaxStorage = 64;
char           gameFrontHostingScriptUploadDir[FILENAME_MAX] = "";
bool           gameFrontHostingLogging          = TRUE;
char           gameFrontHostingLogDir[FILENAME_MAX] = "";
bool           gameFrontHostingServeReplays     = TRUE;
int            gameFrontHostingVoiceMode        = serverVoiceOn;
char           gameFrontHostingServerName[SERVER_NAME_LEN] = "";
char           gameFrontHostingServerDesc[SERVER_DESC_LEN] = "";
/* Defined here only because imgui_lobby.cpp, which the web client compiles,
 * refers to it. The web client's lobby is drawn inside the page's frame
 * (sdl3imgui.cpp) and has no window title to put a server name in, so
 * nothing on the web sets or reads this; it stays "". */
char           gameFrontLobbyServerName[SERVER_NAME_LEN]   = "";

/* Visibility rules a hosted game starts with. Same story as the hosting
 * knobs above — held for the dialogs, never applied to a server here.
 * The stock set from view_policy.h, matching serverSimInit. */
int gameFrontViewPillPolicy    = VIEW_POLICY_STOCK_PILL;
int gameFrontViewBasePolicy    = VIEW_POLICY_STOCK_BASE;
int gameFrontViewAllyPolicy    = VIEW_POLICY_STOCK_ALLY;
int gameFrontViewPillDecaySecs = VIEW_DECAY_DEFAULT_SECS;
int gameFrontViewBaseDecaySecs = VIEW_DECAY_DEFAULT_SECS;
int gameFrontViewAllyDecaySecs = VIEW_DECAY_DEFAULT_SECS;
bool gameFrontClassicMode      = FALSE;
bool gameFrontAlliesInTrees    = FALSE;
bool gameFrontPositionalSound  = FALSE;
int gameFrontOverviewWindow    = OVERVIEW_WINDOW_STOCK;
int gameFrontLineOfSight       = LINE_OF_SIGHT_STOCK;

/* Server-authoritative state — the Transport handle itself now lives
 * inside humanSim; only high-level lifecycle gating is tracked here. */
static ServerSim *wasmServerSim = NULL;
/* The practice game's scenario: the script beside its map, or the mods picked
 * in its lobby. Follows the committed map, and is detached before the sim
 * goes. NULL for a map with no script, and always for the tutorial. */
static ScenarioHost *wasmScenarioHost = NULL;
static bool wasmTransportActive = FALSE;
static SubscriberHandle wasmControlSub = SUBSCRIBER_HANDLE_INVALID;

ClientSim *humanSim = NULL;

/* Used to set the preferences — defined in main_wasm.c */
extern int frameRate;
extern bool showGunsight;
extern bool soundEffects;
extern bool backgroundSound;
extern bool useSoundKeepalive;
extern bool showNewswireMessages;
extern bool showAssistantMessages;
extern bool showAIMessages;
extern bool showNetworkStatusMessages;
extern bool showNetworkDebugMessages;
extern bool autoScrollingEnabled;
extern BYTE zoomFactor;
extern bool showPillLabels;
extern bool showBaseLabels;
extern bool labelSelf;
extern labelLen labelMsg;
extern labelLen labelTank;
extern int soundVolume;
extern int windowMasterVolume;
bool windowGetShowTankMicIcons(void);

/* -------------------------------------------------------
 * Default key setup
 * ------------------------------------------------------- */
static void gameFrontSetDefaultKeys(keyItems *keys) {
  keys->kiForward      = DEFAULT_FORWARD;
  keys->kiBackward     = DEFAULT_BACKWARD;
  keys->kiLeft         = DEFAULT_LEFT;
  keys->kiRight        = DEFAULT_RIGHT;
  keys->kiShoot        = DEFAULT_SHOOT;
  keys->kiLayMine      = DEFAULT_LAY_MINE;
  keys->kiGunIncrease  = DEFAULT_SCROLL_GUNINCREASE;
  keys->kiGunDecrease  = DEFAULT_SCROLL_GUNDECREASE;
  keys->kiTankView     = DEFAULT_TANKVIEW;
  keys->kiPillView     = DEFAULT_PILLVIEW;
  keys->kiAllyView     = DEFAULT_ALLYVIEW;
  keys->kiBaseView     = DEFAULT_BASEVIEW;
  keys->kiOverviewZoom = DEFAULT_OVERVIEW_ZOOM;
  keys->kiOverviewFollow  = DEFAULT_OVERVIEW_FOLLOW;
  keys->kiOverviewZoomIn  = DEFAULT_OVERVIEW_ZOOMIN;
  keys->kiOverviewZoomOut = DEFAULT_OVERVIEW_ZOOMOUT;
  keys->kiScrollUp     = DEFAULT_SCROLLUP;
  keys->kiScrollDown   = DEFAULT_SCROLLDOWN;
  keys->kiScrollLeft   = DEFAULT_SCROLLLEFT;
  keys->kiScrollRight  = DEFAULT_SCROLLRIGHT;
  keys->kiQuickTree    = DEFAULT_QUICKTREE;
  keys->kiQuickRoad    = DEFAULT_QUICKROAD;
  keys->kiQuickWall    = DEFAULT_QUICKWALL;
  keys->kiQuickPillbox = DEFAULT_QUICKPILLBOX;
  keys->kiQuickMine    = DEFAULT_QUICKMINE;
  keys->kiPushToTalk   = DEFAULT_PUSHTOTALK;
  keys->kiMuteMic      = DEFAULT_MUTEMIC;
  keys->kiPause        = DEFAULT_PAUSE;
  keys->kiView3d          = DEFAULT_VIEW3D;
  keys->kiView3dSlideUp   = DEFAULT_VIEW3D_SLIDE_UP;
  keys->kiView3dSlideDown = DEFAULT_VIEW3D_SLIDE_DOWN;
  keys->kiView3dStraightDown = DEFAULT_VIEW3D_STRAIGHT_DOWN;
  keys->kiFrameGraph   = 0;  /* no frame-time graph in the web client */
  /* Smart-ping chord slots. The web client runs the same pie menu as the
     desktop (ping_overlay.cpp is in the wasm build and shared sdl3imgui.cpp
     drives it), so it starts on the same chords: Ctrl and Alt with the right
     mouse button open the menu, the third slot is spare. */
  keys->kiPing[0]      = DEFAULT_PING1;
  keys->kiPing[1]      = DEFAULT_PING2;
  keys->kiPing[2]      = DEFAULT_PING3;
  keys->kiMessage[MESSAGE_BIND_LAST]   = DEFAULT_MESSAGE;
  keys->kiMessage[MESSAGE_BIND_ALLIES] = DEFAULT_MESSAGE_ALLIES;
  keys->kiMessage[MESSAGE_BIND_ALL]    = DEFAULT_MESSAGE_ALL;
  /* The direct pings are all unbound out of the box, on the desktop and
     here alike. */
  {
    int pi;
    for (pi = 0; pi < PING_BIND_DIRECT_SLOTS; pi++) {
      keys->kiPingDirect[pi] = 0;
    }
  }
}

/* Outbound control-event callbacks. Desktop wires these in gamefront.c; the
 * web client previously wired none, so accepting/requesting/leaving an
 * alliance, the lock toggle, and name change were all silent no-ops (the send
 * path itself works fine over the relay transport — only the callback was
 * unset). Each mirrors its desktop counterpart. */
static void wasmNameChangeSendCallback(const char *newName) {
  clientSimNetSendNameChange(humanSim, newName);
}
static void wasmAllianceRequestCallback(uint8_t toPlayer) {
  clientSimNetSendAllianceRequest(humanSim, toPlayer);
}
static void wasmAllianceAcceptCallback(uint8_t toPlayer) {
  clientSimNetSendAllianceAccept(humanSim, toPlayer);
}
static void wasmAllianceLeaveCallback(void) {
  clientSimNetSendAllianceLeave(humanSim);
}
static void wasmLockToggleCallback(bool allow) {
  clientSimNetSendLockToggle(humanSim, allow);
}

/* Ask the browser for the join password with window.prompt, the only
 * blocking text entry this build has before the game loop runs. wrongBefore
 * adds the incorrect-password line above the request. Returns FALSE on
 * Cancel and leaves the password global as it was; otherwise the entry
 * replaces it. The reply comes back with a one-letter prefix so an empty
 * entry and a cancelled prompt read differently. */
static bool wasmAskJoinPassword(bool wrongBefore) {
  char msg[512];
  char escaped[1024];
  /* Room for a fully escaped msg plus the wrapper, so a long localised
   * message cannot truncate the script mid string literal. */
  char js[sizeof(escaped) + 96];
  const char *reply;
  size_t i, o = 0;
  if (wrongBefore) {
    snprintf(msg, sizeof(msg), "%s\n\n%s",
             langGetText(NETERR_PASSWORDWRONG),
             langGetText(STR_DLGPASSWORD_BLURB));
  } else {
    snprintf(msg, sizeof(msg), "%s", langGetText(STR_DLGPASSWORD_BLURB));
  }
  /* JS string literal escape: backslash, quote, newline. */
  for (i = 0; msg[i] != '\0' && o + 2 < sizeof(escaped); i++) {
    char c = msg[i];
    if (c == '\\' || c == '\'') { escaped[o++] = '\\'; escaped[o++] = c; }
    else if (c == '\n') { escaped[o++] = '\\'; escaped[o++] = 'n'; }
    else if (c == '\r') { /* dropped */ }
    else escaped[o++] = c;
  }
  escaped[o] = '\0';
  snprintf(js, sizeof(js),
    "(function(){ var r = window.prompt('%s'); return r === null ? 'C' : 'P' + r; })()",
    escaped);
  reply = emscripten_run_script_string(js);
  if (reply == NULL || reply[0] != 'P') return FALSE;
  strncpy(password, reply + 1, sizeof(password) - 1);
  password[sizeof(password) - 1] = '\0';
  return TRUE;
}

/* Pick a random .map file from the preloaded data/maps itself (not its
 * folders) for the menu's background game, leaving out what the desktop's
 * pick does (gamefront.c bgMapAllowed): every map in a folder, the
 * tutorials in data/maps/tutorials among them, the old tutorial map and
 * Better Best Map Ever by name (bgMapNameAllowed, tutorial_maps.h), and
 * every map that is a scenario, whether or not scripts are on, since the
 * background game runs no script and would show the scenario's map played
 * as something it is not. */
static bool wasmPickBackgroundMap(char *out, size_t outLen) {
  const char *dir = "data/maps";
  int count = 0;
  int filtered = 0;
  int i;
  char path[512];
  char **list = SDL_GlobDirectory(dir, "*.map", 0, &count);
  if (list == NULL || count == 0) {
    printf("[WASM] background game: no maps in '%s'\n", dir);
    SDL_free(list);
    return FALSE;
  }
  for (i = 0; i < count; i++) {
    if (!bgMapNameAllowed(list[i])) {
      continue;
    }
    SDL_snprintf(path, sizeof(path), "%s/%s", dir, list[i]);
    if (scenarioHostMapCarriesScript(path)) {
      continue;
    }
    list[filtered++] = list[i];
  }
  if (filtered == 0) {
    printf("[WASM] background game: no maps in '%s' once the tutorial and scenarios are left out\n", dir);
    SDL_free(list);
    return FALSE;
  }
  SDL_snprintf(out, outLen, "%s/%s", dir,
               list[bolo_rand_below((uint32_t)filtered)]);
  SDL_free(list);
  return TRUE;
}

/* Find the brain practice bots run, trying the same paths in the same order
 * as the desktop's single-player lookup (gamefront.c findBrainPath). The web
 * preloads /Brains/GoalHunter, which the first path finds. */
static bool wasmFindBrainPath(char *out, size_t outLen) {
  const char *candidates[] = {
    "Brains/GoalHunter/init.lua",
    "brains/GoalHunter/init.lua",
    "data/Brains/GoalHunter/init.lua",
  };
  int i;
  for (i = 0; i < 3; i++) {
    FILE *f = fopen(candidates[i], "r");
    if (f) {
      fclose(f);
      snprintf(out, outLen, "%s", candidates[i]);
      return TRUE;
    }
  }
  return FALSE;
}

/* Seed the practice lobby with one enemy bot, as desktop single player does
 * when there is no saved bot setup: the player on team 1, "Bot 1" in slot 1
 * on team 2. The bot's steps are the shared seeding body the desktop's
 * single-player start calls too (client_frontend_sp.c). No bot with the AI
 * policy on none or no brain found.
 *
 * scriptSeats is a lobby the map's script lays out itself (Survival seats its
 * whole horde). As on desktop, no bot is made there, since it would take a
 * slot ahead of the script's seats; the player still takes their team and the
 * alliance pass still runs. */
static void wasmSeedPracticeBot(const char *brainPath, bool scriptSeats) {
  const BYTE slot       = 1;
  const BYTE botTeam    = 2;
  const BYTE playerTeam = 1;
  uint8_t spMode, spLevel;

  if (compTanks == aiNone || brainPath[0] == '\0') return;

  if (scriptSeats) {
    clientSimNetSendTeamSet(humanSim, 0, playerTeam);
    serverSimReapplyTeamAlliances(wasmServerSim);
    return;
  }

  spMode  = gameFrontSpBotMode(brainPath);
  spLevel = gameFrontSpBotLevel(brainPath, spMode);
  clientFrontSeedBot(wasmServerSim, humanSim, slot, brainPath, "Bot 1",
                     compTanks, gametype, hiddenMines, botTeam,
                     spMode, spLevel);
  clientSimNetSendTeamSet(humanSim, 0, playerTeam);
  /* The alliance pass at lobby entry saw an empty lobby; run it again now
   * that the player and the bot have teams. */
  serverSimReapplyTeamAlliances(wasmServerSim);
}

/* The shared background game the menu and its dialogs draw behind them.
 * Not fatal when it cannot be made: the menu is then drawn plain. */
void wasmBackgroundGameCreate(void) {
  char mapPath[512];
  BgGame *bg = (BgGame *)SDL_calloc(1, sizeof(BgGame));
  if (bg == NULL) {
    printf("[WASM] background game: out of memory\n");
    return;
  }
  if (wasmPickBackgroundMap(mapPath, sizeof(mapPath)) &&
      bgGameCreate(bg, mapPath, sdl3DrawGetRenderer())) {
    bgGameSetShared(bg);
  } else {
    printf("[WASM] background game: not created\n");
    SDL_free(bg);
  }
}

void wasmBackgroundGameDestroy(void) {
  BgGame *bg = bgGameGetShared();
  if (bg == NULL) return;
  bgGameSetShared(NULL);
  bgGameDestroy(bg);
  SDL_free(bg);
}

/* -------------------------------------------------------
 * gameFrontWasmSetup — page-lifetime setup, run once per page
 * ------------------------------------------------------- */
bool gameFrontWasmSetup(keyItems *keys) {
  /* Seed the player name. main_wasm.c chooses the single-player name after
   * this, and a join chooses its network name before it connects; this seed
   * only matters to any path that reads the name before then. */
  strcpy(gameFrontName, "Me");
  strcpy(gameFrontTrackerAddr, TRACKER_ADDRESS);
  gameFrontTrackerPort = TRACKER_PORT;
  gameFrontTrackerEnabled = FALSE;
  gameFrontWbnToken[0] = '\0';
  gameFrontWbnTokenExpiry[0] = '\0';
  gameFrontWbnUse = FALSE;
  gameFrontRemeber = FALSE;

  useAutoslow = FALSE;
  useAutohide = FALSE;

  /* Seed default keys. A logged-in player's stored bindings (and the rest of
   * their synced settings) are applied afterwards by wasmApplyJoinPrefs, and
   * no game start seeds them again, so they last for the page. */
  gameFrontSetDefaultKeys(keys);

  /* The 3D view's settings, from the page's preferences document with
     what this browser kept of them put in first. A player
     who has never chosen a 3D quality gets Low here (the desktop's Medium is
     too much for most browsers); never chosen, it is not written, as on the
     desktop. */
  {
    char *word = wasmView3dLocalGetJs(CHAT_DEST_LOCAL_ITEM);
    gameFrontChatDest = (int)hudChatDestParse(word);
    free(word);
  }
  wasmView3dLocalLoad();
  gameFrontView3dPrefsRead();
  {
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    if (!q.chosen) {
      q.choice = SCENE3D_PRESET_LOW;
      gameFrontView3dQualityPut(&q);
    }
  }

  langSetup();
  /* The browser's language, as a fresh desktop install picks it
   * (gameFrontStart): langAutoDetect loads the first lang file that
   * matches one of the browser's preferred languages. Before the fonts are
   * built, so a Chinese, Japanese or Korean pick gets its glyphs. */
  {
    char detected[32];
    detected[0] = '\0';
    langAutoDetect(detected, (int)sizeof(detected));
    if (detected[0] != '\0') {
      gameFrontSetLanguageCode(detected);
    }
  }

  /* Initialise subsystems */
  {
    /* Tell SDL3 to use the existing canvas element from shell.html */
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#canvas");

    /* For custom mode, use ceiling integer zoom so render target >= window.
       sdl3DrawAdaptRenderTarget will adjust dynamically on resize. */
    BYTE zf = windowGetZoomFactor();
    if (zf == ZOOM_FACTOR_CUSTOM) zf = ZOOM_FACTOR_DOUBLE;
    if (sdl3DrawSetup(zf) == FALSE) {
      printf("[WASM] sdl3DrawSetup FAILED\n");
      return FALSE;
    }
    printf("[WASM] sdl3DrawSetup OK\n");

    if (soundSetup() == FALSE) {
      soundEffects = FALSE;
    }

    brainsHandlerLoadBrains();
  }

  guiMessageSetHandler(sdl3MessageHandler);
  return TRUE;
}

/* -------------------------------------------------------
 * gameFrontWasmStart — skip all dialogs, start the launch's game
 * ------------------------------------------------------- */
bool gameFrontWasmStart(const char *cmdLine, keyItems *keys,
                        const WasmLaunch *launch) {
  (void)keys;

  /* Per-game state, reset for each game. */
  password[0] = '\0';
  wantRejoin = FALSE;
  gameFrontUdpAddress[0] = '\0';
  gameFrontMyUdp = 27500;
  gameFrontTargetUdp = 27500;

  /* Default game options */
  gametype = gameOpen;
  hiddenMines = FALSE;
  compTanks = aiNone;
  startDelay = 0;
  timeLen = UNLIMITED_GAME_TIME;

  /* Process command line */
  if (cmdLine != NULL && cmdLine[0] != '\0') {
    strncpy(fileName, cmdLine, FILENAME_MAX - 1);
    fileName[FILENAME_MAX - 1] = '\0';
  } else {
    fileName[0] = '\0';
  }

  /* ---- Determine net mode from the launch ----
   * Production web play is selected by ?game_key= (the shareable
   * play.winbolo.net/join/<game_key> link). A dev/LAN run may instead pass an
   * explicit ?proxyURL=. Either selects UDP-over-WebSocket mode. The single-use
   * join code is minted from the game_key at connect time (JS POST /api/join),
   * not carried in the URL. shell.html points Module.websocket.url at the real
   * relay, so the host:port handed to the transport here is an ignored
   * sentinel — routing lives in the minted join code (or the dev proxy URL).
   * main_wasm.c read these from the URL once, at page start. */
  netType urlNetType = netSingle;
  const char *gameKey = launch->gameKey;
  const char *devProxy = launch->devProxy;
  bool wantTutorial = (launch->mode == WASM_GAME_TUTORIAL);
  bool haveGameKey = (gameKey[0] != '\0');
  if (haveGameKey || devProxy[0] != '\0') {
    urlNetType = netUdp;
  }

  if (urlNetType == netUdp) {
    if (haveGameKey) {
      /* Production: routing rides Module.websocket.url (the join code JS mints
       * from the game_key); the transport target is a sentinel the relay never
       * sees. Use a loopback literal so no DNS lookup is attempted. */
      printf("[WASM] netUdp mode: web play via relay (game_key)\n");
      strncpy(gameFrontUdpAddress, "127.0.0.1", sizeof(gameFrontUdpAddress) - 1);
      gameFrontUdpAddress[sizeof(gameFrontUdpAddress) - 1] = '\0';
      gameFrontTargetUdp = 1;
    } else {
      /* Dev/LAN: explicit proxyURL. shell.html uses it verbatim as the WS
       * URL; any server=host:port within it is informational only. */
      char serverHost[256];
      unsigned short serverPort = 27500;
      parseProxyServerParam(devProxy, serverHost, sizeof(serverHost), &serverPort);
      printf("[WASM] netUdp mode (dev proxy): %s -> %s:%d\n",
             devProxy, serverHost, serverPort);
      strncpy(gameFrontUdpAddress, serverHost, sizeof(gameFrontUdpAddress) - 1);
      gameFrontUdpAddress[sizeof(gameFrontUdpAddress) - 1] = '\0';
      gameFrontTargetUdp = serverPort;
    }
  }

  /* Start the game directly — no dialogs */
  printf("[WASM] Setting up screen...\n");
  humanSim = clientSimAlloc();
  clientSimCreate(humanSim);
  frontEndSetActiveClientSim(humanSim);
  /* The web has no desktop game loop to open the game view, so the view's
     per-game reset runs as the sim is registered. */
  sdl3ImguiNewGame(humanSim);

  if (urlNetType == netUdp) {
    /* ---- UDP multiplayer via new transport ---- */
    printf("[WASM] Connecting via UDP transport...\n");
    /* For web play the join_code rides the WBN-token argument: the client
     * has no libcurl to mint a player_key, so it presents the join_code raw
     * at PACKET_WBN_REAUTH (see udpClientSendWbnReauth). A non-empty token
     * also sets JOIN_FLAG_WILL_AUTHENTICATE, which the server needs to send
     * the first REKEY. Dev/LAN proxy runs keep the normal WBN token. */
    /* Network identity. Prefer the logged-in WinBolo.net account name that
     * shell.html probed from /api/v1/me (window.WB_PREFS_NAME); fall back to a
     * throwaway web<rand> placeholder so a stale name can't ride the JOIN. This
     * MUST run before clientSimConnectUdp so the real name rides the first JOIN
     * instead of the "Me" default. The server re-verifies the join_code at
     * re-auth and stays authoritative. */
    {
      const char *jsName =
          emscripten_run_script_string("(window.WB_PREFS_NAME||'')");
      if (jsName != NULL && jsName[0] != '\0') {
        strncpy(gameFrontName, jsName, sizeof(gameFrontName) - 1);
        gameFrontName[sizeof(gameFrontName) - 1] = '\0';
      } else {
        unsigned suffix = (unsigned)(emscripten_get_now() * 1000.0) % 1000000u;
        snprintf(gameFrontName, sizeof(gameFrontName), "web%u", suffix);
      }
      /* Assert the name locally so the player panel shows it immediately,
       * before the server's re-auth rename lands. */
      clientSimSetMyLastPlayerName(humanSim, gameFrontName);
      printf("[WASM] network play: join name=%s\n", gameFrontName);
    }

    /* Join password. A ?password= parameter on the launch URL seeds it (a
     * dev/LAN proxy link can carry one); otherwise it starts empty and an
     * incorrect-password reject below asks through the browser and retries.
     * The loop only repeats for that retry. */
    {
      strncpy(password, launch->password, sizeof(password) - 1);
      password[sizeof(password) - 1] = '\0';
    }
    /* Whether an earlier mint of this join was a guest's. A password retry
     * mints again, and asks again under the same guest name. */
    bool mintedAsGuest = FALSE;
    for (;;) {
    /* Mint the join code from the game_key just before connecting.
     * A fresh code is minted on every (re)connect: a page refresh or relay
     * failover re-runs this path and mints again, so a code from an earlier
     * connection is never reused. The mint blocks here via ASYNCIFY; on failure we surface the
     * reason and bail into the error dialog rather than connecting anonymously. */
    char joinCode[128] = "";
    if (haveGameKey) {
      char *mintErr = NULL;
      char *guestText = wasmGuestDialogText();
      int guestMode = mintedAsGuest ? WASM_MINT_GUEST_AGAIN
                    : launch->guest ? WASM_MINT_GUEST_ASK
                                    : WASM_MINT_GUEST_NONE;
      int isGuest = 0;
      /* A page opened from a /join/ link goes to the login on a 401 and
       * comes back to the same link. A join from the page's finder stays
       * in the page: the error below says to sign in, and the finder then
       * offers it. When WinBolo.net says the game takes guests, either one
       * offers the guest dialog first, which also holds Sign in. */
      int mintStatus = wasmMintJoinCode(gameKey, joinCode, sizeof(joinCode),
                                        &mintErr, launch->inPage ? 0 : 1,
                                        guestMode, guestText, &isGuest);
      free(guestText);
      if (mintStatus != 200 || joinCode[0] == '\0') {
        const char *reason = (mintErr && mintErr[0] != '\0')
                           ? mintErr : gameFrontMintFailReason(mintStatus);
        printf("[WASM] join-code mint failed (status %d): %s\n",
               mintStatus, reason);
        wasmReportConnectFailure(reason);
        free(mintErr);
        return FALSE;
      }
      free(mintErr);
      if (isGuest) {
        /* The JOIN keeps the web<n> name chosen above; the server renames
         * the slot to the guest name once it has checked the code. */
        mintedAsGuest = TRUE;
        printf("[WASM] network play: joining as a guest\n");
      }
    }

    const char *wbnArg = haveGameKey ? joinCode
                       : (gameFrontWbnUse ? gameFrontWbnToken : "");
    clientSimConnectUdp(humanSim, gameFrontUdpAddress,
                        gameFrontTargetUdp,
                        gameFrontName,
                        winbolonetGetCountryCode(),
                        password,
                        wbnArg,
                        "",
                        wantRejoin,
                        "", 0, /*spectator*/ false);
    if (clientSimGetConnectState(humanSim) == CLIENT_CONNECT_ERROR) {
      const char *reason = clientSimGetConnectErrorReason(humanSim);
      printf("[WASM] UDP connect failed: %s\n", reason ? reason : "unknown");
      /* Keep humanSim alive in its error state; main() falls through to the
       * loop which shows the error dialog (never a blank screen). */
      wasmReportConnectFailure(reason && reason[0]
                                   ? reason
                                   : langGetText(STR_WEB_CONNECT_FAILED));
      return FALSE;
    }

    /* Wait for the join handshake (30s timeout). Landing accepts either a
     * running game or entry into the server lobby (the production join_code
     * path lands in the in-game lobby) — see clientFrontAwaitJoin. */
    if (!clientFrontAwaitJoin(humanSim, 1500)) {
      const char *reason = clientSimGetConnectErrorReason(humanSim);
      printf("[WASM] Join failed: %s\n", reason ? reason : "timeout");
      if (clientSimGetConnectErrorLangId(humanSim) == STR_REJECT_INCORRECT_PASSWORD) {
        /* The first reject means the game has a password; a later one
         * means the entry was wrong. Retry on a fresh ClientSim, with a
         * fresh join code: the rejected request never reached re-auth,
         * but the mint is cheap and a new code is always valid. */
        bool wrongBefore = (password[0] != '\0');
        if (wasmAskJoinPassword(wrongBefore)) {
          clientSimDisconnect(humanSim);
          /* Clear the active sim first: the new ClientSim can be allocated
           * at the same address, and frontEndSetActiveClientSim only resets
           * the roster and build cursor when the pointer changes. */
          frontEndSetActiveClientSim(NULL);
          clientSimDestroy(humanSim);
          humanSim = clientSimAlloc();
          clientSimCreate(humanSim);
          frontEndSetActiveClientSim(humanSim);
          sdl3ImguiNewGame(humanSim);
          clientSimSetMyLastPlayerName(humanSim, gameFrontName);
          continue;
        }
      }
      wasmReportConnectFailure(
          reason && reason[0] ? reason
                              : langGetText(STR_WEB_JOIN_NO_RESPONSE));
      return FALSE;
    }
    break;
    }

    wasmTransportActive = TRUE;

    /* Store the server port in ClientSim for brain info. The transport stored
     * the address it resolved when it connected. */
    clientSimSetServerPort(humanSim, gameFrontTargetUdp);

    /* Wire the outbound control-event send callbacks (desktop does this in
     * gamefront.c). Without these, alliance accept/request/leave, lock toggle,
     * and name change silently do nothing in web play. */
    clientSimSetNameChangeSendFunc(humanSim, wasmNameChangeSendCallback);
    clientSimSetAllianceRequestFunc(humanSim, wasmAllianceRequestCallback);
    clientSimSetAllianceAcceptFunc(humanSim, wasmAllianceAcceptCallback);
    clientSimSetAllianceLeaveFunc(humanSim, wasmAllianceLeaveCallback);
    clientSimSetLockToggleSendFunc(humanSim, wasmLockToggleCallback);

    /* Map install + snapshot apply happen inside the UDP transport
     * (MAP_DOWNLOAD inline install + CTRL_GAME_PHASE LOBBY→RUNNING watcher),
     * and the first snapshot apply fires the viewport finalisation. The lobby
     * vs running landing (netLobby) is settled by clientFrontAwaitJoin, and the
     * mapDownloadComplete flag stays transport-driven, so nothing to do here. */
    printf("[WASM] UDP connected as player %d\n",
           clientSimGetServerPlayerNum(humanSim));
  } else {
    /* ---- Single-player via ServerSim + local transport ---- */
    printf("[WASM] Setting up single-player ServerSim...\n");

    if (wantTutorial) {
      /* The Tutorial (the menu's Tutorial entry, or ?tutorial=): the
       * Tutorial scenario in data/maps/tutorials, on the game the desktop
       * openTutorial path plays it on (gamefront.c): an Open game, Full
       * Advantage AI so the bots the script seats are allowed, hidden mines
       * on, no start delay and no time limit. */
      strncpy(fileName, TUTORIAL_MENU_MAP, FILENAME_MAX - 1);
      fileName[FILENAME_MAX - 1] = '\0';
      gametype = gameOpen;
      hiddenMines = TRUE;
      startDelay = 0;
      timeLen = UNLIMITED_GAME_TIME;
      compTanks = aiFull;
      printf("[WASM] starting the Tutorial scenario\n");
    }

    /* Whether the sim was built from fileName, which is the only map a
     * script can sit beside: the built-in map has no file on disk. */
    bool mapFromFile = FALSE;
    {
      if (fileName[0] != '\0') {
        wasmServerSim = serverSimCreate(fileName, gametype, hiddenMines, startDelay, timeLen);
        if (wasmServerSim == NULL) {
          printf("[WASM] Failed to load map '%s' into ServerSim, trying built-in\n", fileName);
        } else {
          mapFromFile = TRUE;
        }
      }
      if (wasmServerSim == NULL) {
        BYTE emap[6000] = E_MAP;
        wasmServerSim = serverSimCreateCompressed(emap, E_MAP_LEN, "EverardIsland", gametype, hiddenMines, startDelay, timeLen);
      }
      if (wasmServerSim == NULL) {
        printf("[WASM] Failed to create ServerSim\n");
        frontEndSetActiveClientSim(NULL);
        clientSimDestroy(humanSim);
        humanSim = NULL;
        return FALSE;
      }
    }

    {
      /* The scenario steps desktop single player takes after it creates its
       * sim (gamefront.c), in the same order: the scripts preferences set on
       * the library before the attach, so the map commits that follow answer
       * to them too; the map chooser's scripted question and the mods
       * listing registered on the sim whatever map is hosted; the script
       * beside this map attached; and from then on the scenario follows the
       * committed map, which is how a scripted map or a mod picked in the
       * lobby takes effect. The mods listed are the ones shipped in
       * /data/mods (the preloaded data directory). There is no Workshop, no
       * Mod Dir preference and no uploads directory here, so those are left
       * unset. The Tutorial runs its script whatever the preference says. */
      scenarioHostSetEnabled(gameFrontHostingScripts || wantTutorial);
      scenarioHostSetUploadScriptsEnabled(
          gameFrontHostingScriptUploadPolicy != SCRIPT_UPLOAD_OFF);
      scenarioHostRegisterMapScripted(wasmServerSim);
      scenarioHostRegisterScenarioLister(wasmServerSim);
      if (mapFromFile && strncmp(fileName, "randommap:", 10) != 0) {
        char scenarioErr[512];
        wasmScenarioHost = scenarioHostAttach(wasmServerSim, fileName,
                                              scenarioErr, sizeof(scenarioErr));
        if (wasmScenarioHost != NULL) {
          printf("[WASM] Scenario loaded: %s (from %s)\n",
                 scenarioHostName(wasmScenarioHost),
                 scenarioHostScriptPath(wasmScenarioHost));
        } else if (scenarioErr[0] != '\0') {
          printf("[WASM] %s\n", scenarioErr);
        }
      }
      scenarioHostFollowMap(wasmServerSim, &wasmScenarioHost);
    }

    if (wantTutorial && wasmScenarioHost == NULL) {
      /* The Tutorial is its script: without it the round would be a plain
       * game on the tutorial map. */
      printf("[WASM] the Tutorial needs '%s' and the scenario script beside it\n",
             fileName);
      serverSimDestroy(wasmServerSim);
      wasmServerSim = NULL;
      frontEndSetActiveClientSim(NULL);
      clientSimDestroy(humanSim);
      humanSim = NULL;
      return FALSE;
    }

    /* The brain practice bots and the Tutorial's seated bots run. Resolved
     * once for the config's bot brain and the starting bot below. */
    char spBrainPath[FILENAME_MAX] = "";
    wasmFindBrainPath(spBrainPath, sizeof(spBrainPath));

    /* acceptRemoteClients, WinBolo.net, the tracker and NAT stay zero-init
     * off, so the network bring-up is skipped. The Tutorial skips the lobby
     * and runs immediately (skipLobby starts the round inside the startup,
     * and the startup seats the script's lobby on the way in);
     * practice opens the lobby as desktop single player does. Both use the
     * desktop's no-prefs AI policy, Full Advantage. viewPlayer 0 is the SP
     * convention. */
    {
      ServerInstanceConfig cfg;
      memset(&cfg, 0, sizeof(cfg));
      compTanks             = aiFull;
      cfg.maxPlayers        = MAX_TANKS;
      cfg.compTanks         = (BYTE)compTanks;
      cfg.botBrainPath      = (spBrainPath[0] != '\0') ? spBrainPath : NULL;
      cfg.botAiType         = (BYTE)compTanks;
      if (wantTutorial) {
        cfg.skipLobby = true;
      } else {
        cfg.password          = password;
        cfg.lobbyEnabled      = true;
        cfg.emptyResetEnabled = true;
        cfg.hasPassword       = (password[0] != '\0');
      }
      /* A game that skips the lobby starts its round inside the startup, so
       * the scenario's own settings have to be in force before it, as on
       * the desktop. */
      if (wasmScenarioHost != NULL && cfg.skipLobby) {
        serverSimScenarioApplyLobbyRules(wasmServerSim);
      }
      if (!serverInstanceStartup(wasmServerSim, &cfg)) {
        printf("[WASM] serverInstanceStartup failed\n");
        scenarioHostDetach(wasmScenarioHost);
        wasmScenarioHost = NULL;
        serverSimDestroy(wasmServerSim);
        wasmServerSim = NULL;
        frontEndSetActiveClientSim(NULL);
        clientSimDestroy(humanSim);
        humanSim = NULL;
        return FALSE;
      }
    }

    /* Record practice rounds for the lobby's replay, as desktop single
     * player does (gamefront.c, after gameFrontStartServerSim): the same two
     * files under the prefs path, in the same order, before the connect. */
    if (!wantTutorial) {
      char spLogPath[FILENAME_MAX];
      char spRoundPath[FILENAME_MAX];
      const char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
      if (prefDir != NULL) {
        snprintf(spLogPath, sizeof(spLogPath),
                 "%ssingleplayer-recording.wbv", prefDir);
        snprintf(spRoundPath, sizeof(spRoundPath), "%ssingleplayer.wbv", prefDir);
        SDL_free((void *)prefDir);
      } else {
        snprintf(spLogPath, sizeof(spLogPath), "singleplayer-recording.wbv");
        snprintf(spRoundPath, sizeof(spRoundPath), "singleplayer.wbv");
      }
      serverSimSetWantLogging(wasmServerSim, true);
      serverSimSetUserLogFileName(wasmServerSim, spLogPath);
      serverDedicatedLogInstall(wasmServerSim, true);
      serverDedicatedLogSetCompletedPath(spRoundPath);
    }

    /* The local join below carries gameFrontName to the server. main_wasm.c
     * chose the single-player name (a validated ?name= or "Me") before this
     * start ran. */

    /* Run the 12-step join+install in one call. The transport is passive,
     * as desktop single player's is, and main_wasm.c ticks the server
     * through serverInstanceTick, which runs the bots as well. */
    bool connected = clientSimConnectLocalPassive(humanSim, wasmServerSim,
                                                  gameFrontName, "", 0, 0);
    if (!connected) {
      printf("[WASM] local connect failed: %s\n",
             clientSimGetConnectErrorReason(humanSim));
      scenarioHostDetach(wasmScenarioHost);
      wasmScenarioHost = NULL;
      /* The round recorder goes with its server, as in gameFrontEnd. */
      serverDedicatedLogStashCurrentRound();
      serverDedicatedLogUninstall();
      serverSimDestroy(wasmServerSim);
      wasmServerSim = NULL;
      frontEndSetActiveClientSim(NULL);
      clientSimDestroy(humanSim);
      humanSim = NULL;
      return FALSE;
    }
    wasmTransportActive = TRUE;
    /* The server is in this process: tell it the player's language and
     * input before the first frame, so the scenario's first line is
     * worded for them. */
    clientMutexWaitFor();
    clientFrontTellScenarioPlayer(wasmServerSim,
                                  clientSimGetMyPlayerNum(humanSim));
    clientMutexRelease();
    /* Session-type flag for the lobby/UI (hide multiplayer-only controls).
     * The shared tick core's keys-half pump skip keys off
     * clientSimTransportTicksServer, which the connect set above — not off
     * this flag. */
    clientSimSetIsSinglePlayer(humanSim, true);
    if (!wantTutorial) {
      /* Practice enters the lobby, where the player picks the map, bots
       * and settings and presses Start. The same four flags desktop
       * single player sets after its connect. */
      clientSimSetInLobby(humanSim, true);
      clientSimSetNetStatus(humanSim, netLobby);
      clientSimSetMapDownloadComplete(humanSim, true);
      wasmSeedPracticeBot(spBrainPath,
                          wasmScenarioHost != NULL &&
                              serverSimScenarioHasLobbyTemplate(wasmServerSim));
      /* The lobby the map's scenario asks for, and its settings, as desktop
       * single player seats them: after the player has joined, so slot 0 is
       * theirs, and after the seeded bot, which a seat in its slot would
       * otherwise replace. A map with no scenario seats nothing. */
      if (wasmScenarioHost != NULL) {
        serverSimScenarioSeatLobby(wasmServerSim);
        serverSimScenarioApplyLobbyRules(wasmServerSim);
      }
    } else if (wasmScenarioHost != NULL) {
      /* The Tutorial's round is already running, its lobby seated by the
       * startup; the settings once more, as the desktop applies them after
       * its join. They are in force already and this changes nothing. */
      serverSimScenarioApplyLobbyRules(wasmServerSim);
    }
    /* Connect registers the auto-subscriber. Clear this
     * handle so the teardown path's unregister is a no-op. */
    wasmControlSub = SUBSCRIBER_HANDLE_INVALID;
    printf("[WASM] Single-player ServerSim ready\n");
  }

  clientSimSetAiType(humanSim, compTanks);
  clientMutexWaitFor();
  clientSimSetTankAutoSlowdown(humanSim, useAutoslow);
  clientSimSetTankAutoHideGunsight(humanSim, useAutohide);
  clientMutexRelease();

  dlgState = openFinished;
  return TRUE;
}

/* -------------------------------------------------------
 * gameFrontEnd — shutdown
 * ------------------------------------------------------- */
void gameFrontEnd(keyItems *keys, bool gamePlayed, bool isQuiting) {
  clientMutexWaitFor();
  if (gamePlayed == TRUE) {
    useAutoslow = clientSimGetTankAutoSlowdown(humanSim);
    useAutohide = clientSimGetTankAutoHideGunsight(humanSim);
  }
  brainsHandlerShutdown();
  if (wasmTransportActive) {
    if (wasmServerSim != NULL) {
      serverSimUnregisterSubscriber(wasmServerSim, wasmControlSub);
      wasmControlSub = SUBSCRIBER_HANDLE_INVALID;
      /* Before the sim goes, as desktop's shutdown does, so the next
       * practice game starts with no scenario. */
      scenarioHostDetach(wasmScenarioHost);
      wasmScenarioHost = NULL;
      /* Close the round's log and let go of the recorder before the sim
       * goes, as desktop's gameFrontShutdownServer does. Its WinBolo.net
       * upload step is left out: a practice round is never uploaded. The
       * uninstall is unconditional there too, so it covers the tutorial,
       * which never installed. */
      serverDedicatedLogStashCurrentRound();
      serverDedicatedLogUninstall();
      serverSimDestroy(wasmServerSim);
      wasmServerSim = NULL;
    }
    wasmTransportActive = FALSE;
  }
  /* Drop the bot-pool catalog a joined server sent, so a later practice
   * lobby offers the stock bot names again. The web loads no catalog file
   * of its own, so clearing it is all desktop's reload amounts to here. */
  lobbyBotPoolsReset();
  frontEndSetActiveClientSim(NULL);
  clientSimDestroy(humanSim);  /* also tears down the embedded transport */
  humanSim = NULL;
  if (isQuiting == TRUE) {
    sdl3ImguiCleanup();
    sdl3DrawCleanup();
    soundCleanup();
    langCleanup();
  }
  clientMutexRelease();
}

/* -------------------------------------------------------
 * gameFrontSetDlgState — simplified for WASM
 * ------------------------------------------------------- */
bool gameFrontSetDlgState(openingStates newState) {
  dlgState = newState;
  return TRUE;
}

/* -------------------------------------------------------
 * Getters / setters (same as original)
 * ------------------------------------------------------- */

void gameFrontGetCmdArg(char *getName)   { strcpy(getName, fileName); }
void gameFrontSetFileName(char *getName) { strcpy(fileName, getName); }

void gameFrontSetGameOptions(char *pword, gameType gt, bool hm, aiType ai,
                             int32_t sd, int32_t tlimit, bool justPass) {
  strcpy(password, pword);
  if (justPass == FALSE) {
    gametype = gt;
    hiddenMines = hm;
    compTanks = ai;
    if (compTanks == aiNone) brainsHandlerSet(FALSE);
    else brainsHandlerSet(TRUE);
    startDelay = sd;
    timeLen = tlimit;
  }
}

void gameFrontGetGameOptions(char *pword, gameType *gt, bool *hm,
                             aiType *ai, int32_t *sd, int32_t *tlimit) {
  strcpy(pword, password);
  *gt = gametype; *hm = hiddenMines; *ai = compTanks;
  *sd = startDelay; *tlimit = timeLen;
}

void gameFrontGetUdpOptions(char *pn, char *add,
                            unsigned short *theirUdp, unsigned short *myUdp) {
  strcpy(pn, gameFrontName);
  strcpy(add, gameFrontUdpAddress);
  *myUdp = gameFrontMyUdp;
  *theirUdp = gameFrontTargetUdp;
}

void gameFrontSetUdpOptions(char *pn, char *add,
                            unsigned short theirUdp, unsigned short myUdp) {
  strcpy(gameFrontName, pn);
  strcpy(gameFrontUdpAddress, add);
  gameFrontMyUdp = myUdp;
  gameFrontTargetUdp = theirUdp;
}

void gameFrontGetPlayerName(char *pn)  { strcpy(pn, gameFrontName); }
void gameFrontSetPlayerName(char *pn)  { strcpy(gameFrontName, pn); }

void gameFrontSetAIType(aiType ait) {
  compTanks = ait;
  clientSimSetAiType(humanSim, compTanks);
  if (compTanks == aiNone) brainsHandlerSet(FALSE);
  else brainsHandlerSet(TRUE);
}

void gameFrontSetRemeber(bool isSet)   { gameFrontRemeber = isSet; }
bool gameFrontGetRemeber(void)         { return gameFrontRemeber; }

void gameFrontGetTrackerOptions(char *address, unsigned short *port, bool *enabled) {
  strcpy(address, gameFrontTrackerAddr);
  *port = gameFrontTrackerPort;
  *enabled = gameFrontTrackerEnabled;
}

void gameFrontSetTrackerOptions(char *address, unsigned short port, bool enabled) {
  strcpy(gameFrontTrackerAddr, address);
  gameFrontTrackerPort = port;
  gameFrontTrackerEnabled = enabled;
}

void gameFrontEnableRejoin(void)       { wantRejoin = TRUE; }

void gameFrontSetWinbolonetToken(const char *token, const char *expiry) {
  SDL_strlcpy(gameFrontWbnToken, token, FILENAME_MAX);
  SDL_strlcpy(gameFrontWbnTokenExpiry, expiry, FILENAME_MAX);
  gameFrontWbnUse = (token[0] != '\0');
}

void gameFrontGetWinbolonetToken(char *token, char *expiry) {
  strcpy(token, gameFrontWbnToken);
  strcpy(expiry, gameFrontWbnTokenExpiry);
}

void gameFrontClearWinbolonetToken(void) {
  gameFrontWbnToken[0] = '\0';
  gameFrontWbnTokenExpiry[0] = '\0';
  gameFrontWbnUse = FALSE;
}

bool gameFrontGetWinbolonetUse(void) {
  return gameFrontWbnUse;
}

void gameFrontSetWbnAuthMethod(const char *method) {
  SDL_strlcpy(gameFrontWbnAuthMethod, method ? method : "",
              sizeof(gameFrontWbnAuthMethod));
}

void gameFrontGetWbnAuthMethod(char *out, size_t outSize) {
  SDL_strlcpy(out, gameFrontWbnAuthMethod, outSize);
}

void gameFrontSetWbnSignedOut(bool signedOut) {
  gameFrontWbnSignedOut = signedOut;
}

bool gameFrontGetWbnSignedOut(void) {
  return gameFrontWbnSignedOut;
}

void gameFrontSetWinbolonetRank(int rank, int rankTotal) {
  gameFrontWbnRank = rank;
  gameFrontWbnRankTotal = rankTotal;
}

void gameFrontGetWinbolonetRank(int *rank, int *rankTotal) {
  if (rank) *rank = gameFrontWbnRank;
  if (rankTotal) *rankTotal = gameFrontWbnRankTotal;
}

void gameFrontSetWinbolonetStats(const WbnStats *s) {
  if (s) gameFrontWbnStats = *s;
}

void gameFrontGetWinbolonetStats(WbnStats *out) {
  if (out) *out = gameFrontWbnStats;
}

/* Steam isn't available under Emscripten (the wrapper is stubbed), so there
 * is never an encrypted app-ticket to hand to WinBolo.net. */
bool gameFrontGetSteamTicketHex(char *outHex, size_t outSize) {
  if (outHex && outSize > 0) outHex[0] = '\0';
  return FALSE;
}

/* Cloud preferences sync runs over libcurl in the native client; the wasm
 * build has no curl, so the session-sync hooks are no-ops here. */
void gameFrontStartPrefsSync(void) { }
void gameFrontResetPrefsSyncSession(void) { }

void gameFrontApplySteamAuthResult(const char *token, const char *expiry,
                                   const char *playerName, int rank,
                                   int rankTotal, const WbnStats *stats) {
  gameFrontSetWinbolonetToken(token, expiry);
  gameFrontSetWbnAuthMethod("steam");
  gameFrontSetWinbolonetRank(rank, rankTotal);
  gameFrontSetWinbolonetStats(stats);
  if (playerName && playerName[0] != '\0') {
    gameFrontSetPlayerName((char *)playerName);
  }
}

void gameFrontGetBotOptions(int *count, char *brainPath, size_t brainPathSize) {
  *count = 0; brainPath[0] = '\0'; (void)brainPathSize;
}
void gameFrontSetBotSetup(const GameFrontBotSetup *setup) { (void)setup; }
void gameFrontGetBotSetup(GameFrontBotSetup *setup) { memset(setup, 0, sizeof(*setup)); }
void gameFrontSetRegistryKeys(void)           { }
void gameFrontSetAddressFromWebLink(char *a)  { (void)a; }
void gameFrontReloadSkins(void)               { }
void gameFrontShutdownServer(void)            { }
bool gameFrontPreferencesExist(void)          { return FALSE; }
bool gameFrontSetupServer(void)               { return FALSE; }
/* The page's own server: a practice game's (or the tutorial's), from its
 * creation in gameFrontWasmStart to gameFrontEnd. */
bool gameFrontHasLocalServer(void)            { return wasmServerSim != NULL; }
/* The web client hosts no game, so it has no hosted server to measure or to
 * keep CPU free for. */
void gameFrontPollHostedBotCapacity(void)     { }
void gameFrontApplyOwnServerReserve(void)     { }

/* Lobby/host helpers the in-game lobby pulls in now that it renders in the
 * web build (C6). Host-only / Steam / persistence features that are inert in
 * the browser. The SP server sim is the same handle gameFrontGetServerSim
 * returns (NULL for a netUdp lobby — the player is not the host). */
ServerSim *gameFrontGetSinglePlayerServerSim(void) { return wasmServerSim; }

const char *gameFrontScenarioMapScriptPath(void) {
  return scenarioHostMapScriptPath(wasmScenarioHost);
}
void gameFrontTickSteamPresenceLobby(ClientSim *cs)  { (void)cs; }
/* No prefs file in the browser, so the player never has a stored bot
 * difficulty: the getter always reports "not chosen" and the lobby /
 * skill-guess callers fall back to their own default. */
bool gameFrontGetChosenBotDifficulty(uint8_t *out) { (void)out; return false; }
void gameFrontSetChosenBotDifficulty(uint8_t difficulty) { (void)difficulty; }
/* Same for the mode preference: nothing is stored, so a bot always runs in
 * the brain's first (default) mode at that mode's own default level. */
void gameFrontSetChosenBotModeAndLevel(const char *modeKey, const char *levelKey) {
  (void)modeKey; (void)levelKey;
}
bool gameFrontGetChosenBotModeKey(char *out, size_t outSz) {
  if (out && outSz) out[0] = '\0';
  return false;
}
bool gameFrontGetChosenBotLevelKey(char *out, size_t outSz) {
  if (out && outSz) out[0] = '\0';
  return false;
}
uint8_t gameFrontSpBotMode(const char *brainPath) { (void)brainPath; return 0; }
/* No prefs in the browser: a bot's tag colour is never remembered, so the
 * lobby re-derives it from the name each session (same result every time). */
bool gameFrontGetBotTagColor(const char *botName, uint32_t *rgb) { (void)botName; (void)rgb; return false; }
void gameFrontSetBotTagColor(const char *botName, uint32_t rgb) { (void)botName; (void)rgb; }
/* No per-scenario panel layout either. Window geometry stays out of the
 * cloud-synced prefs, so no row is ever remembered and the panel keeps
 * whatever the gameFrontScnPanel* globals hold. */
bool gameFrontGetScnPanelLayout(const char *scenario, int *x, int *y,
                                int *scale, int *bgAlpha, int *textAlpha) {
  (void)scenario; (void)x; (void)y; (void)scale; (void)bgAlpha;
  (void)textAlpha;
  return false;
}
void gameFrontSetScnPanelLayout(const char *scenario, int x, int y,
                                int scale, int bgAlpha, int textAlpha) {
  (void)scenario; (void)x; (void)y; (void)scale; (void)bgAlpha;
  (void)textAlpha;
}
/* Nor a per-script shown flag or pop-out: the browser has one window. */
bool gameFrontGetScnPanelShown(const char *script) { (void)script; return true; }
void gameFrontSetScnPanelShown(const char *script, bool shown) {
  (void)script; (void)shown;
}
bool gameFrontGetScnPanelPopout(const char *script, int panel, bool *open,
                                int *x, int *y, int *w, int *h) {
  (void)script; (void)panel; (void)open; (void)x; (void)y; (void)w; (void)h;
  return false;
}
void gameFrontSetScnPanelPopout(const char *script, int panel, bool open,
                                int x, int y, int w, int h) {
  (void)script; (void)panel; (void)open; (void)x; (void)y; (void)w; (void)h;
}
/* The map chooser tags a map that has a script beside it, answered by the
 * scenario library as on desktop. */
bool mapChooserMapHasScript(const char *mapPath) {
  return scenarioHostMapHasScript(mapPath);
}
/* No WinBolo.net stats plumbing here either, so the skill guess has nothing
 * to go on: the browser build gets the same Hard every difficulty currently
 * plays like. */
uint8_t gameFrontSpBotDifficulty(void) { return BOT_DIFFICULTY_HARD; }
uint8_t gameFrontSpBotLevel(const char *brainPath, uint8_t mode) {
  (void)brainPath; (void)mode; return BOT_DIFFICULTY_HARD;
}

/* Client-hosting write-through setters. The desktop build persists each key
 * into [HOSTING] as it changes; there is no prefs file in the browser, so
 * these only hold the value for the session the dialogs read it back in.
 *
 * The two script setters also pass the answer to the scenario library, as
 * desktop's do: the library decides whether a practice game's attach loads a
 * script, and the map chooser's scripted tag reads it too. */
void gameFrontSetHostingPort(unsigned short port)    { gameFrontHostingPort = port; }
void gameFrontSetHostingAllowSpec(bool allow)        { gameFrontHostingAllowSpec = allow; }
void gameFrontSetHostingAllowGuests(bool allow)      { gameFrontHostingAllowGuests = allow; }
void gameFrontSetHostingPausesPerPlayer(int count) {
  if (count < 0) count = 0;
  if (count > SIM_PAUSES_PER_PLAYER_MAX) count = SIM_PAUSES_PER_PLAYER_MAX;
  gameFrontHostingPausesPerPlayer = count;
}

void gameFrontSetHostingScripts(bool allow) {
  gameFrontHostingScripts = allow;
  scenarioHostSetEnabled(allow);
}

void gameFrontSetHostingMaxSpec(int maxSpec)         { gameFrontHostingMaxSpec = maxSpec; }
void gameFrontSetHostingSpecDelay(int seconds)       { gameFrontHostingSpecDelay = seconds; }
void gameFrontSetHostingUploadPolicy(int policy)     { gameFrontHostingUploadPolicy = policy; }
void gameFrontSetHostingUploadMaxFiles(int maxFiles) { gameFrontHostingUploadMaxFiles = maxFiles; }
void gameFrontSetHostingLogging(bool logging)        { gameFrontHostingLogging = logging; }
void gameFrontSetHostingServeReplays(bool serve)     { gameFrontHostingServeReplays = serve; }
void gameFrontSetHostingVoiceMode(int mode)          { gameFrontHostingVoiceMode = mode; }
void gameFrontSetHostingServerName(const char *name) {
  serverTextSanitize(name, gameFrontHostingServerName,
                     sizeof(gameFrontHostingServerName), SERVER_NAME_MAX);
}
void gameFrontSetHostingServerDesc(const char *desc) {
  serverTextSanitize(desc, gameFrontHostingServerDesc,
                     sizeof(gameFrontHostingServerDesc), SERVER_DESC_MAX);
}

void gameFrontSetHostingUploadMaxStorage(int maxStorageMb) {
  gameFrontHostingUploadMaxStorage = maxStorageMb;
}

void gameFrontSetHostingUploadDir(const char *dir) {
  SDL_strlcpy(gameFrontHostingUploadDir, dir ? dir : "",
              sizeof(gameFrontHostingUploadDir));
}

void gameFrontSetHostingScriptUploadPolicy(int policy) {
  gameFrontHostingScriptUploadPolicy = policy;
  scenarioHostSetUploadScriptsEnabled(policy != SCRIPT_UPLOAD_OFF);
}

void gameFrontSetHostingShareScripts(bool on) {
  gameFrontHostingShareScripts = on;
}

void gameFrontSetHostingScriptUploadMaxFiles(int maxFiles) {
  gameFrontHostingScriptUploadMaxFiles = maxFiles;
}

void gameFrontSetHostingScriptUploadMaxStorage(int maxStorageMb) {
  gameFrontHostingScriptUploadMaxStorage = maxStorageMb;
}

void gameFrontSetHostingScriptUploadDir(const char *dir) {
  SDL_strlcpy(gameFrontHostingScriptUploadDir, dir ? dir : "",
              sizeof(gameFrontHostingScriptUploadDir));
}

void gameFrontSetHostingLogDir(const char *dir) {
  SDL_strlcpy(gameFrontHostingLogDir, dir ? dir : "",
              sizeof(gameFrontHostingLogDir));
}

void gameFrontSetViewPillPolicy(int policy)  { gameFrontViewPillPolicy = policy; }
void gameFrontSetViewBasePolicy(int policy)  { gameFrontViewBasePolicy = policy; }
void gameFrontSetViewAllyPolicy(int policy)  { gameFrontViewAllyPolicy = policy; }
void gameFrontSetViewPillDecaySecs(int secs) { gameFrontViewPillDecaySecs = secs; }
void gameFrontSetViewBaseDecaySecs(int secs) { gameFrontViewBaseDecaySecs = secs; }
void gameFrontSetViewAllyDecaySecs(int secs) { gameFrontViewAllyDecaySecs = secs; }
void gameFrontSetClassicMode(bool on)        { gameFrontClassicMode = on; }
void gameFrontSetAlliesInTrees(bool on)      { gameFrontAlliesInTrees = on; }
void gameFrontSetPositionalSound(bool on)    { gameFrontPositionalSound = on; }
void gameFrontSetOverviewWindow(int window)  { gameFrontOverviewWindow = window; }
void gameFrontSetLineOfSight(int mode)       { gameFrontLineOfSight = mode; }

/* Visibility preset and the remembered custom set. Nothing persists in a
 * browser tab, so these hold the choice for the session and no further. */
int                gameFrontVisibilityPreset = (int)visibilityPresetClassic;
VisibilitySettings gameFrontVisibilityCustom;
bool               gameFrontVisibilityCustomSaved = FALSE;

void gameFrontSetVisibilityPreset(int preset) {
  gameFrontVisibilityPreset = preset;
}

void gameFrontSetVisibilityCustom(const VisibilitySettings *v) {
  if (v == NULL) return;
  gameFrontVisibilityCustom      = *v;
  gameFrontVisibilityCustomSaved = TRUE;
}

/* A practice lobby asks to remember these as desktop single player does,
 * but nothing persists them in a browser tab, so they are dropped. */
void gameFrontRememberGameType(gameType gt)     { (void)gt; }
void gameFrontRememberAiPolicy(aiType ai)       { (void)ai; }
void gameFrontRememberHiddenMines(bool hm)      { (void)hm; }

void gameFrontRememberVisibility(const VisibilitySettings *v,
                                 bool                      saveCustom) {
  VisibilityPreset p;

  if (v == NULL) return;
  gameFrontViewPillPolicy    = (int)v->policy[viewCategoryPill];
  gameFrontViewBasePolicy    = (int)v->policy[viewCategoryBase];
  gameFrontViewAllyPolicy    = (int)v->policy[viewCategoryAlly];
  gameFrontViewPillDecaySecs = (int)v->decaySecs[viewCategoryPill];
  gameFrontViewBaseDecaySecs = (int)v->decaySecs[viewCategoryBase];
  gameFrontViewAllyDecaySecs = (int)v->decaySecs[viewCategoryAlly];
  gameFrontClassicMode       = v->classicMode;
  gameFrontAlliesInTrees     = v->alliesInTrees;
  gameFrontPositionalSound   = v->positionalSound;
  gameFrontOverviewWindow    = (int)v->overviewWindow;
  gameFrontLineOfSight       = (int)v->lineOfSight;
  p = visibilityPresetMatch(v);
  gameFrontVisibilityPreset = (int)p;
  if (saveCustom && p == visibilityPresetCustom) {
    gameFrontSetVisibilityCustom(v);
  }
}

void gameFrontGetVisibilitySettings(VisibilitySettings *out) {
  if (out == NULL) return;
  memset(out, 0, sizeof(*out));
  out->policy[viewCategoryPill]    = (uint8_t)gameFrontViewPillPolicy;
  out->policy[viewCategoryBase]    = (uint8_t)gameFrontViewBasePolicy;
  out->policy[viewCategoryAlly]    = (uint8_t)gameFrontViewAllyPolicy;
  out->decaySecs[viewCategoryPill] = (uint16_t)gameFrontViewPillDecaySecs;
  out->decaySecs[viewCategoryBase] = (uint16_t)gameFrontViewBaseDecaySecs;
  out->decaySecs[viewCategoryAlly] = (uint16_t)gameFrontViewAllyDecaySecs;
  out->classicMode                 = gameFrontClassicMode;
  out->overviewWindow              = (uint8_t)gameFrontOverviewWindow;
  out->lineOfSight                 = (uint8_t)gameFrontLineOfSight;
  out->alliesInTrees               = gameFrontAlliesInTrees;
  out->positionalSound             = gameFrontPositionalSound;
}

/* Steam rich presence — there is no Steam client behind a browser tab. */
void gameFrontSetSteamPresenceMenu(void)           { }
void gameFrontSetSteamPresenceLobby(ClientSim *cs) { (void)cs; }

/* Supporter shield. Desktop resolves this from Steam DLC ownership, and the
 * WinBolo.net account flag isn't plumbed to the client yet, so the web build
 * has nothing to check. */
bool gameFrontIsSupporter(void) { return FALSE; }

/* Auto-join is the Steam-invite hand-off into the UDP setup dialog; nothing
 * requests one in the browser, so the dialog never auto-fires Join. */
bool gameFrontConsumeUdpAutoJoinRequest(void) { return FALSE; }

/* Cross-dialog transition request. Desktop feeds this from the host-OS menu
 * bar; in the browser the WinBolo.net dialog uses it to hand off to the log
 * viewer, so it carries a real value rather than stubbing out. */
static openingStates wasmPendingTransition;
static bool wasmPendingTransitionSet = FALSE;

void gameFrontRequestTransition(openingStates s) {
  wasmPendingTransition    = s;
  wasmPendingTransitionSet = TRUE;
}

bool gameFrontConsumeRequestedTransition(openingStates *out) {
  if (!wasmPendingTransitionSet) return FALSE;
  if (out) *out = wasmPendingTransition;
  wasmPendingTransitionSet = FALSE;
  return TRUE;
}

/* The desktop asks this when its menu bar's Settings item is chosen with no
 * game running, to open the welcome screen's Settings. The browser has no
 * menu bar outside a game, and its menu page opens Settings from its own
 * row, so nothing here has to be told the menu is showing. */
bool gameFrontIsAtWelcome(void) { return FALSE; }


ServerSim *gameFrontGetServerSim(void) {
  return wasmServerSim;
}

BYTE gameFrontGetPlayerNum(void) {
  /* Same race as the desktop gamefront.c: the join can land on the lobby
   * replay before JOIN_ACCEPT, so the copy taken at join may still be 0.
   * The resent accept updates the transport, so read it live. It answers 0
   * with no sim, and the slot the join gave for the local transport. */
  return clientSimGetServerPlayerNum(humanSim);
}

bool gameFrontGetPrefs(keyItems *keys, bool *pUseAutoslow, bool *pUseAutohide) {
  gameFrontSetDefaultKeys(keys);
  *pUseAutoslow = FALSE;
  *pUseAutohide = FALSE;
  return TRUE;
}

/* While wasmPrefsSnapshot runs, the writers below record each value into
 * this object instead of the prefs document. */
static cJSON *s_wasmPrefsRecord = NULL;

static void wasmPrefsPut(const char *section, const char *key,
                         const char *value) {
  if (s_wasmPrefsRecord != NULL) {
    cJSON *sec = cJSON_GetObjectItemCaseSensitive(s_wasmPrefsRecord, section);
    if (sec == NULL) {
      sec = cJSON_CreateObject();
      if (sec == NULL) return;
      cJSON_AddItemToObject(s_wasmPrefsRecord, section, sec);
    }
    cJSON_AddStringToObject(sec, key, value);
    return;
  }
  prefsSetString(section, key, value);
}

/* Writers for the prefs document, in the desktop's formats (gamefront.c):
 * integers as "%d", "Yes"/"No" for flags, "%.2f" for the float settings. */
static void wasmPrefsSetInt(const char *section, const char *key, int value) {
  char buff[32];
  snprintf(buff, sizeof(buff), "%d", value);
  wasmPrefsPut(section, key, buff);
}

static void wasmPrefsSetBool(const char *section, const char *key,
                             bool value) {
  wasmPrefsPut(section, key, TRUEFALSE_TO_STR(value));
}

static void wasmPrefsSetFloat(const char *section, const char *key,
                              float value) {
  char buff[32];
  snprintf(buff, sizeof(buff), "%.2f", value);
  wasmPrefsPut(section, key, buff);
}

/* Write the settings the web applies from a WinBolo.net prefs document
 * (wasmApplyJoinPrefs in main_wasm.c): every key that function reads, this
 * writes, under the desktop's section and name, except a 3D view key left
 * unbound for one of the player's own. It also writes the 3D view's settings,
 * which this browser keeps. The document lives on MEMFS for the page;
 * wbPrefsPumpUpload sends it to WinBolo.net when the player is signed in. A
 * write that changes nothing leaves the document clean, so calling this with
 * no change uploads nothing. */
void gameFrontPutPrefs(keyItems *keys) {
  int i;

  /* Every setting below in one write of the document (prefsFlush at the
     end), not one for each that changed. */
  if (s_wasmPrefsRecord == NULL) prefsHoldWrites(true);
  wasmPrefsSetInt("KEYS", "Forward",        keys->kiForward);
  wasmPrefsSetInt("KEYS", "Backwards",      keys->kiBackward);
  wasmPrefsSetInt("KEYS", "Left",           keys->kiLeft);
  wasmPrefsSetInt("KEYS", "Right",          keys->kiRight);
  wasmPrefsSetInt("KEYS", "Shoot",          keys->kiShoot);
  wasmPrefsSetInt("KEYS", "Lay Mine",       keys->kiLayMine);
  wasmPrefsSetInt("KEYS", "Increase Range", keys->kiGunIncrease);
  wasmPrefsSetInt("KEYS", "Decrease Range", keys->kiGunDecrease);
  wasmPrefsSetInt("KEYS", "Tank View",      keys->kiTankView);
  wasmPrefsSetInt("KEYS", "Pill View",      keys->kiPillView);
  wasmPrefsSetInt("KEYS", "Ally View",      keys->kiAllyView);
  wasmPrefsSetInt("KEYS", "Base View",      keys->kiBaseView);
  wasmPrefsSetInt("KEYS", "Overview Zoom",  keys->kiOverviewZoom);
  wasmPrefsSetInt("KEYS", "Overview Follow",   keys->kiOverviewFollow);
  wasmPrefsSetInt("KEYS", "Overview Zoom In",  keys->kiOverviewZoomIn);
  wasmPrefsSetInt("KEYS", "Overview Zoom Out", keys->kiOverviewZoomOut);
  wasmPrefsSetInt("KEYS", "Scroll Up",      keys->kiScrollUp);
  wasmPrefsSetInt("KEYS", "Scroll Down",    keys->kiScrollDown);
  wasmPrefsSetInt("KEYS", "Scroll Left",    keys->kiScrollLeft);
  wasmPrefsSetInt("KEYS", "Scroll Right",   keys->kiScrollRight);
  wasmPrefsSetInt("KEYS", "Quick Tree",     keys->kiQuickTree);
  wasmPrefsSetInt("KEYS", "Quick Road",     keys->kiQuickRoad);
  wasmPrefsSetInt("KEYS", "Quick Wall",     keys->kiQuickWall);
  wasmPrefsSetInt("KEYS", "Quick Pillbox",  keys->kiQuickPillbox);
  wasmPrefsSetInt("KEYS", "Quick Mine",     keys->kiQuickMine);
  wasmPrefsSetInt("KEYS", "Pause",          keys->kiPause);
  wasmPrefsSetInt("KEYS", "Ping 1",         keys->kiPing[0]);
  wasmPrefsSetInt("KEYS", "Ping 2",         keys->kiPing[1]);
  wasmPrefsSetInt("KEYS", "Ping 3",         keys->kiPing[2]);
  for (i = 0; i < MESSAGE_BIND_SLOTS; i++) {
    if (keys->kiMessage[i] != 0) s_messageKeyHeld[i] = false;
    if (!s_messageKeyHeld[i])
      wasmPrefsSetInt("KEYS", s_messageKeys[i].name, keys->kiMessage[i]);
  }
  for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) {
    char name[32];
    snprintf(name, sizeof(name), "Ping Direct %d", i + 1);
    wasmPrefsSetInt("KEYS", name, keys->kiPingDirect[i]);
  }

  wasmPrefsSetBool("MENU", "Show Gunsight",   showGunsight);
  wasmPrefsSetBool("MENU", "Sound Effects",   soundEffects);
  wasmPrefsSetBool("MENU", "Show Newswire Messages",  showNewswireMessages);
  wasmPrefsSetBool("MENU", "Filter Offensive Words",  wordFilterIsEnabled() != 0);
  wasmPrefsSetBool("MENU", "Show Assistant Messages", showAssistantMessages);
  wasmPrefsSetBool("MENU", "Show AI Messages",        showAIMessages);
  wasmPrefsSetBool("MENU", "Show Network Status Messages",
                   showNetworkStatusMessages);
  wasmPrefsSetBool("MENU", "Show Network Debug Messages",
                   showNetworkDebugMessages);
  wasmPrefsSetBool("MENU", "Autoscroll Enabled", autoScrollingEnabled);
  wasmPrefsSetBool("MENU", "Show Pill Labels",   showPillLabels);
  wasmPrefsSetBool("MENU", "Show Base Labels",   showBaseLabels);
  wasmPrefsSetBool("MENU", "Label Own Tank",     labelSelf);
  wasmPrefsSetInt("MENU", "Message Label Size", (int)labelMsg);
  wasmPrefsSetInt("MENU", "Tank Label Size",    (int)labelTank);
  wasmPrefsSetInt("MENU", "Sound Volume",       soundVolume);
  wasmPrefsSetInt("MENU", "Master Volume",      windowMasterVolume);

  wasmPrefsSetBool("GAME OPTIONS", "Auto Slowdown", useAutoslow);
  wasmPrefsSetBool("GAME OPTIONS", "Auto Show-Hide Gunsight", useAutohide);

  wasmPrefsSetFloat("SETTINGS", "Gamepad Scroll Sens",
                    g_gamepadScrollSensitivity);
  wasmPrefsSetFloat("SETTINGS", "Gamepad Tank Sens",
                    g_gamepadTankSensitivity);
  wasmPrefsSetFloat("SETTINGS", "Gamepad Build Cursor Sens",
                    g_gamepadBuildCursorSensitivity);
  wasmPrefsSetBool("SETTINGS", "Build Exit Executes", g_buildExitExecutes);
  wasmPrefsSetBool("SETTINGS", "Build Exit Executes Momentary Only",
                   g_buildExitExecutesMomentaryOnly);
  wasmPrefsSetBool("SETTINGS", "Build Double Tap Road", g_buildDoubleTapRoad);
  wasmPrefsSetBool("SETTINGS", "Build Hold Momentary", g_buildHoldMomentary);
  wasmPrefsSetBool("SETTINGS", "Build Auto Close On Execute",
                   g_buildAutoCloseOnExecute);

  /* Voice is read back out of the running voice module, as the desktop
   * does. The mode names are the desktop's (gamefront.c). */
  wasmPrefsSetBool("VOICE", "Enabled", voiceIsEnabled());
  {
    VoiceMode vm = voiceGetMode();
    wasmPrefsPut("VOICE", "Mode",
                   vm == VOICE_MODE_OFF    ? "Off"
                   : vm == VOICE_MODE_OPEN ? "Open Mic"
                                           : "Push To Talk");
  }
  wasmPrefsSetFloat("VOICE", "Mic Gain",     voiceGetMicGain());
  wasmPrefsSetFloat("VOICE", "Voice Volume", voiceGetOutputVolume());
  wasmPrefsSetBool("VOICE", "Tank Icons", windowGetShowTankMicIcons());

  /* The 3D view's own keys and settings, as the desktop writes them; a
     default key left unbound for the player's own is not written while it
     stays so. The WINDOW section is the device's own (prefs.c): it is
     neither sent to WinBolo.net nor taken from it, so a snapshot leaves it
     out, and this browser keeps it between page loads (wasmView3dLocalSave). */
  if (!wasmView3dKeyLeftOut(0, keys->kiView3d))
    wasmPrefsSetInt("KEYS", "3D View",            keys->kiView3d);
  if (!wasmView3dKeyLeftOut(1, keys->kiView3dSlideUp))
    wasmPrefsSetInt("KEYS", "3D View Slide Up",   keys->kiView3dSlideUp);
  if (!wasmView3dKeyLeftOut(2, keys->kiView3dSlideDown))
    wasmPrefsSetInt("KEYS", "3D View Slide Down", keys->kiView3dSlideDown);
  if (!wasmView3dKeyLeftOut(3, keys->kiView3dStraightDown))
    wasmPrefsSetInt("KEYS", "3D View Straight Down", keys->kiView3dStraightDown);
  if (s_wasmPrefsRecord == NULL) {
    gameFrontView3dPrefsWrite();
    prefsHoldWrites(false);
    prefsFlush();
    wasmView3dLocalSave();
  }
}

/* Write the current settings, with the key bindings the game holds. */
void gameFrontSaveCurrentPrefs(void) {
  keyItems k;
  windowGetKeys(&k);
  gameFrontPutPrefs(&k);
}

/* The settings gameFrontSaveCurrentPrefs would write, as a JSON object of
 * sections of string values, without touching the prefs document. The
 * caller frees the result; NULL if it could not be built. */
char *wasmPrefsSnapshot(void) {
  keyItems k;
  char *out;

  s_wasmPrefsRecord = cJSON_CreateObject();
  if (s_wasmPrefsRecord == NULL) return NULL;
  windowGetKeys(&k);
  gameFrontPutPrefs(&k);
  out = cJSON_PrintUnformatted(s_wasmPrefsRecord);
  cJSON_Delete(s_wasmPrefsRecord);
  s_wasmPrefsRecord = NULL;
  return out;
}

/* Write into the prefs document each setting whose value in current (a
 * wasmPrefsSnapshot) differs from its value in baseline (an earlier one):
 * the settings changed since baseline was taken. The rest of the document
 * is left as it is. */
void wasmPrefsWriteChanged(const char *baseline, const char *current) {
  cJSON *base = cJSON_Parse(baseline);
  cJSON *cur = cJSON_Parse(current);
  cJSON *sec;

  if (base != NULL && cur != NULL) {
    cJSON_ArrayForEach(sec, cur) {
      cJSON *baseSec = cJSON_GetObjectItemCaseSensitive(base, sec->string);
      cJSON *item;
      cJSON_ArrayForEach(item, sec) {
        cJSON *was = cJSON_GetObjectItemCaseSensitive(baseSec, item->string);
        if (!cJSON_IsString(item)) continue;
        if (cJSON_IsString(was) &&
            strcmp(was->valuestring, item->valuestring) == 0) {
          continue;
        }
        prefsSetString(sec->string, item->string, item->valuestring);
      }
    }
  }
  cJSON_Delete(base);
  cJSON_Delete(cur);
}

void gameFrontHandleUrlOpen(char *url) {
  (void)url;
}

void gameFrontUpdateSteamPresence(ClientSim *cs) {
  (void)cs;
}

/* The language the player reads, as its lang file's name ("de", "pt-BR");
 * "" until one is picked or detected, which is English. Settings' picker
 * reads it to show the choice, the font atlas reads it for the CJK fonts,
 * and the frame poll tells a scenario's server (game.lang). The browser
 * keeps no file between visits, so it is detected again on each page
 * load; nothing saves it. */
static char wasmLanguageCode[32] = "";

void gameFrontGetLanguageCode(char *out, int outSize) {
  size_t n;
  if (!out || outSize <= 0) return;
  n = strlen(wasmLanguageCode);
  if (n >= (size_t)outSize) n = (size_t)outSize - 1;
  memcpy(out, wasmLanguageCode, n);
  out[n] = '\0';
}

void gameFrontSetLanguageCode(const char *code) {
  if (!code) code = "";
  snprintf(wasmLanguageCode, sizeof(wasmLanguageCode), "%s", code);
}

/* Settings' Play Tutorial button. Settings closes after the click and main's
 * screen loop shows the menu again, which takes this request on its first
 * frame and returns openTutorial, so the loop starts the tutorial. */
void gameFrontRequestPlayTutorial(void) {
  gameFrontRequestTransition(openTutorial);
}

/* The web keeps no window's place or size. The chat line's destination is the
 * one of these settings this browser keeps. */
void gameFrontSaveWindowSettings(void) {
  wasmView3dLocalPutJs(CHAT_DEST_LOCAL_ITEM,
                       hudChatDestWord((HudChatDest)gameFrontChatDest));
}

/* Called every frame by the game frame (top of sdl3ImguiPumpAndRender) and the
 * shared dialog loops: push any setting changed this session, debounced.
 * No-op when not signed in or when nothing is sync-dirty. */
void gameFrontPumpDirty(void) {
  wbPrefsPumpUpload(SDL_GetTicks());
}

void gameFrontSaveTankPrefs(ClientSim *cs) {
  if (cs != NULL) {
    useAutoslow = clientSimGetTankAutoSlowdown(cs);
    useAutohide = clientSimGetTankAutoHideGunsight(cs);
  }
  gameFrontSaveCurrentPrefs();
}

/* Whether the menu shows the Tutorial row. Lives for the page: finishing the
 * tutorial clears it, as on the desktop, and a reload brings it back. */
static bool wasmShowTutorialButton = TRUE;

bool gameFrontGetShowTutorialButton(void) {
  return wasmShowTutorialButton;
}

void gameFrontSetShowTutorialButton(bool show) {
  wasmShowTutorialButton = show;
}
