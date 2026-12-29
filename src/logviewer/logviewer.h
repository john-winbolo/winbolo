/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
*Name:          LogViewer
*Filename:      logviewer.h
*Author:        John Morrison
*Purpose:
*  Central state struct for the log viewer. Holds all state
*  previously spread across module-level globals, enabling
*  the logviewer to be embedded in the main app (like the
*  map editor pattern).
*********************************************************/

#ifndef _LOGVIEWER_H
#define _LOGVIEWER_H

#include "lv_global.h"
#include "backend.h"
#include "snapshot.h"
#include "lv_players.h"
#include "lv_shells.h"
#include "lv_bolo_map.h"
#include "lv_bases.h"
#include "lv_starts.h"
/* LvScripts, LvRuleChange and their accessors. Included here rather than
 * next to LvRules because it brings in <stdbool.h>, and every bool below this
 * line has been _Bool since sim_rules_names.h was included at this spot. */
#include "lv_scripts.h"
/* LvPresentation and its accessors: the scenario panels, scores,
 * announcement and markers at the playhead. */
#include "lv_presentation.h"

/* Forward declarations for SDL types */
struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;
typedef uint32_t SDL_TimerID;

/* Log reader states (mirrors enum in screen.c) */
typedef enum {
  lv_lr_start,
  lv_lr_longwait,
  lv_lr_shortwait
} lvLrStates;

/* Per-player HUD state for game-view armour bar tracking. Logs do not
 * carry tank armour, so the bar is binary (alive=full / dead=destroyed)
 * and the timestamps drive any death/respawn animations. */
typedef struct {
  bool     alive;
  uint32_t deathTimeMs;
  uint32_t respawnTimeMs;
} GameViewPlayerHud;

/* Per-tank shells/mines/armour/trees as the recording states them: from the
 * four bytes on the end of each snapshot's player block, and from the
 * log_TankSetStock records that carry every change in between. A recording
 * written before those existed carries neither, and the slot stays at zero. */
typedef struct {
  BYTE shells;
  BYTE mines;
  BYTE armour;
  BYTE trees;
  bool stated; /* the recording gave these for the slot */
} TankInventory;

/* Per-tank modifier percentages as the recording states them, from the
 * log_TankSetModifiers records. 0 means classic, so a slot the recording says
 * nothing about reads as an unmodified tank. Stored but not drawn. */
typedef struct {
  uint16_t speed;  /* past a byte when the record's blob is eight long */
  BYTE accel;
  BYTE turn;
  BYTE reload;
  BYTE dealt;
  BYTE taken;
} TankMods;

/*********************************************************
 * LogViewerState — all viewer state in one struct.
 *
 * Grouped by the file that originally owned the globals.
 *********************************************************/
/* The gameplay numbers the viewer draws against. The viewer has no sim —
   it rebuilds its world from the .wbv stream — so it keeps its own holder
   rather than reading one. Seeded with the classic values at create, then
   filled with each rule's value at the playhead (lv_screenRuleValueAt) on
   every load, every log_RuleSet the playhead passes and every seek. */
typedef struct {
  BYTE tankFullShells;
  BYTE tankFullMines;
  BYTE tankFullArmour;
  BYTE tankFullTrees;
  BYTE baseFullShells;
  BYTE baseFullMines;
  BYTE baseFullArmour;
  /* pill_max_armour: the armour a pillbox draws as intact against. 1 to 255,
     never 0, since the pill picture divides by it. */
  int  pillMaxArmour;
  /* tank_hit_radius: the circle a shell must reach to hit a tank, and
     pill_range, which limits the distance the builder test reads. Both in
     world units, for the hit areas (lv_hitbox.h). */
  int  tankHitRadius;
  int  pillRange;
  /* lgm_blast_shape: the area of open ground an explosion catches a
     builder in, LGM_BLAST_SHAPE_* (hit_rules.h), for the builder's hit
     area. */
  int  lgmBlastShape;
  /* base_status_range: how near a base has to be for the game to show its
     stock, in world units (the Tank panel's near base, lv_base_near.h). */
  int  baseStatusRange;
  /* The tank's hit zone, LV_HITBOX_TANK_* (lv_hitbox.h): the circle, the
     square of games before it, or none when the file cannot tell. */
  int  tankHitZone;
} LvRules;

/* Speed values. 1 is real time and 2 to 9 are faster, up to as fast as the
 * decoder runs. The four below are slower than real time; 0.75x came after
 * the others, so it has the next number. */
#define LV_SPEED_HALF          10  /* 0.5x  */
#define LV_SPEED_QUARTER       11  /* 0.25x */
#define LV_SPEED_TENTH         12  /* 0.1x  */
#define LV_SPEED_THREE_QUARTER 13  /* 0.75x */
#define LV_SPEED_MAX           13

/* The longest log playback holds: 1000 hours. Playback time is a uint32_t
 * count of ms, which ends at about 1193 hours; a log that states more ticks
 * than this (only a damaged or a made-up one) is played to this time only,
 * so no count of ms goes past the end of a uint32_t. */
#define LV_TOTAL_TIME_MAX_MS 3600000000u

typedef struct LogViewerState {
  /* The rules this recording is drawn against. */
  LvRules      rules;
  /* The scripts the recording says the round ran; empty for a plain round. */
  LvScripts    scripts;
  /* Every log_RuleSet the recording holds, in file order: collected by a walk
     over the whole file when it loads, and appended as the playhead meets
     them on a live feed, which has no file to walk. */
  LvRuleChange ruleChanges[LV_RULE_CHANGES_MAX];
  int          ruleChangeCount;
  bool         ruleChangesTruncated;   /* the file held more than the array */
  /* The scenario panels, scores, announcement and markers at the playhead:
     filled as playback passes each record, and rebuilt from the load walk's
     index wherever the playhead jumps. */
  LvPresentation pres;

  /* --- FROM screen.c globals --- */
  screen       view;
  screenMines  mineView;
  map          mp;
  bases        bs;
  pillboxes    pb;
  starts       ss;
  shells       shs;
  char         mapName[64];
  BYTE         gt;
  BYTE         allowHiddenMines;
  BYTE         ai;
  BYTE         maxPlayers;
  bool         usePassword;
  BYTE         wbnKey[32];
  char         logFileName[FILENAME_MAX];
  snapshot     snap;
  BYTE         xOffset;
  BYTE         yOffset;
  int          subPxX;     /* sub-tile pan offset within (xOffset,yOffset) tile,
                            * in zoom-1 native pixels. Range: [0, TILE_SIZE_X). */
  int          subPxY;
  BYTE         screenSizeX;
  BYTE         screenSizeY;
  bool         isPlaying;
  bool         logLoaded;
  uint32_t     timeRunning;
  uint32_t     totalTimeMs;     /* Total log duration in ms, computed once on load */
  bool         centredTank;
  bool         fastForwarding;
  int32_t      gmeStartDelay;
  int32_t      gmeLength;
  int32_t      gmeCreateTime;
  char         serverIP[256];
  unsigned short serverPort;
  BYTE         versionMajor;
  BYTE         versionMinor;
  BYTE         versionRevision;
  /* Live-spectator game phase (SPEC_PHASE_* from spectator_drain.h), decoded
   * from each seed's snapshot. Drives the window-title tag and the on-screen
   * phase badge; SPEC_PHASE_UNKNOWN for the standalone replay viewer. */
  BYTE         gamePhase;
  BYTE         loadedLogVersion;
  BYTE         selectedItem;
  BYTE         selectedItemType;
  int          state;       /* lvLrStates enum value */
  unsigned short waitLen;

  /* --- FROM main.c globals --- */
  BYTE         tc[17];
  bool         playIsPlaying;
  bool         isLoaded;
  bool         isSoundsPlaying;
  int          soundVolume;     /* 0-100; passed to lv_soundSetVolume() */
  bool         useTeamColours;
  bool         wantScreenUpdate;
  bool         doubleSpeed;
  BYTE         speed;
  int          timerSleep;
  SDL_TimerID  timerGameID;
  SDL_TimerID  timerFrameID;

  /* --- Game-view (trailer-capture) skin state --- */
  bool         gameView;             /* gates the rendering branch */
  BYTE         cameraSlot;           /* 0..MAX_TANKS-1, the spectated player */
  bool         savedUseTeamColours;  /* restored when leaving game view mode */
  uint16_t     kills[MAX_TANKS];     /* per-player kill tally */
  uint16_t     deaths[MAX_TANKS];    /* per-player death tally */
  GameViewPlayerHud gameViewHud[MAX_TANKS];
  TankInventory tankInv[MAX_TANKS];  /* per-tank stocks, as the recording states them */
  TankMods     tankMods[MAX_TANKS];  /* per-tank modifiers, as the recording states them */

  /* --- Embedded reel (post-game recap) state --- */
  /* Colour tanks by their alliance to the local player -- green allies, red
   * enemies -- instead of by the viewer's per-team palette. The reel is
   * watched by one of the players, so that is the reading it wants; it also
   * brings up no preferences, so tc[] is all zeros there and every team would
   * otherwise index the sheet's uncoloured row. Only the reel sets it, so the
   * standalone viewer, the spectator and the game view keep the team palette. */
  bool         allyColours;

  /* --- FROM draw.c (SDL handles) --- */
  struct SDL_Window   *window;
  struct SDL_Renderer *renderer;
  bool         ownsWindow;     /* TRUE in standalone, FALSE when embedded */
  bool         fromMainMenu;   /* TRUE when launched from main app menu */
  bool         quit;           /* Set TRUE to exit the event loop */

  /* --- FROM players.c globals (will be moved here in a later step) --- */
  /* players plrs; */
  /* BYTE myPlayerNum; */

  /* --- FROM blocks.c globals (will be moved here in a later step) --- */
  /* log buffer state: logData, logSize, logCapacity, logPosition, logEOF, blockKey, logFile */

  /* --- FROM clientmutex.c (will be moved here in a later step) --- */
  /* SDL_Mutex *mutex; */

} LogViewerState;

/* Entry point for embedded logviewer */
void logViewerRun(struct SDL_Window *window, struct SDL_Renderer *renderer,
                  const char *logPath, bool fromMainMenu);

/* Called by the loops of logViewerRun, logViewerRunFromMemory and
 * spectatorRun once after each frame they present. Null by default, and null
 * means the fallback wait (frame_fallback.h) is made in its place: the
 * standalone Log Viewer leaves it so, and the web Log
 * Viewer has a loop of its own that does not read it. WinBolo on the desktop
 * sets it once at startup to the Frame rate setting's wait, because these
 * loops draw on the game's renderer there. The game cannot include this
 * header (its types and the viewer's have the same names), so winbolo.c
 * declares the pointer by hand; keep the two the same. */
extern void (*logViewerFrameEndHook)(void);

/* The standalone viewer's -size: the text after it, "WxH", opens the window
 * with a drawing area of exactly that many pixels and keeps it that size,
 * for recording the screen (lv_window_size.h). Call before logViewerRun. A
 * text that is not a size, or NULL, leaves the window at its usual size and
 * the viewer says so once its window is up. */
void logViewerSetWindowSizeText(const char *text);

/* Ask for the whole application to end, not just this viewer, and break the
 * loop that is running.  Wired to Quit; "Return to main menu" pushes the
 * plain quit event instead, which only ends the viewer. */
void logViewerRequestAppQuit(void);

/* "Return to main menu" from the macOS menu bar: ends the viewer and not the
 * application.  It pushes the plain quit event and notes that it did, because
 * the menu bar stays usable while the game's Settings window is up over the
 * viewer, and that window hands back every quit it sees as the same plain
 * event, the close box's included. */
void logViewerRequestReturn(void);

/* Did the run that just returned end because the player quit?  Only the
 * embedded caller asks; it hands the answer to windowSetQuitting(). */
bool logViewerAppQuitRequested(void);

/* The host's settings window: LogViewerSettingsFn and
 * logViewerSetSettingsHandler. In a header of its own so gamefront.c, which
 * cannot include this one, reads the same declaration. */
#include "logviewer_settings.h"

/* Full screen for the viewer's window: can it be turned on and off here
 * (not on a Steam Deck or a tablet), is it on, and the command itself, which
 * Alt+Enter and the Full Screen item of the Windows menu both give. */
bool lv_windowCanFullScreen(void);
bool lv_windowIsFullScreen(void);
void lv_windowToggleFullScreen(void);

/* Entry point for loading from an in-memory zip buffer (mobile).
 * Takes ownership of zipData. */
void logViewerRunFromMemory(struct SDL_Window *window, struct SDL_Renderer *renderer,
                            uint8_t *zipData, size_t zipLen, bool fromMainMenu);

/* Embedded reel: drives the decoder and the block-grid render-to-texture for a
 * host that already owns an ImGui frame, so a round can be drawn as a texture
 * inside that frame. The viewer's ImGui context, panels, sound and preferences
 * are never brought up. Scalars and void * only — hosts that cannot include
 * this header (the client's GUI, whose types collide with backend.h) hand-
 * declare the same signatures.
 *
 * lvEmbedBegin borrows window/renderer, takes ownership of zipData (freeing it
 * on every refusal), and refuses while any viewer, spectator or earlier embed
 * still holds the decoder singleton. viewW/viewH are the host's image rect in
 * pixels; the tile grid is sized to it and re-fitted by lvEmbedSetViewportSize.
 * lvEmbedFrameTexture updates the render target when the decode timers asked
 * for it and reports the texture plus the visible slice within it, clearing and
 * presenting nothing. The texture's size and the slice are in pixels of the map
 * at 1x, 16 a square; the texture itself holds lvEmbedTexelScale of its pixels
 * to each of them (more than one when the reel is zoomed in, so the map is
 * sharp), so UVs made from the reported numbers are right, and a host reading
 * the texture's pixels multiplies the slice by it. Wheel coordinates are
 * image-local; pan deltas are host screen pixels measured from lvEmbedPanBegin,
 * and a non-zero delta turns off following the tank lvEmbedFocusPlayerByName
 * picked. lvEmbedGetZoomLevel reports the scale the slice is drawn at, so a host can
 * size its image at the slice times the zoom instead of stretching it to fill.
 * The tank names are not in the texture: lvEmbedTankLabelCount and
 * lvEmbedTankLabel give them for the host to draw over its image, and
 * lvEmbedDrawTankLabels draws them over an image the host has made of the
 * texture on its own render target (a GIF export's frame).
 * lvEmbedGetProgress, lvEmbedSeekRatio, lvEmbedSeekToClip and lvEmbedSeekToTime
 * all speak in the presented window rather than the whole log: progress is
 * elapsed and total milliseconds within it (zeros while no embed is running), a
 * ratio addresses it as 0..1, and both seek times are measured from its start.
 * lvEmbedSeekToClip also centres the view on the cell the clip happened at;
 * lvEmbedSeekToTime leaves the view alone, for a caller naming a moment rather
 * than a place. Times past the end of the window clamp to it.
 * lvEmbedStepTicks walks the log forward by whole ticks with no timer driving
 * it, for a host stepping the round a fixed amount at a time; the next
 * lvEmbedFrameTexture repaints to the moment it stepped to.
 * lvEmbedSetSelfName names the player watching, so the round is drawn from
 * their side — green allies, red enemies — rather than from log slot 0's; an
 * empty name leaves the reel drawing as it does with nobody named.
 * lvEmbedViewKeep keeps the 2D view's zoom, place and tank following as they
 * are, and lvEmbedViewPutBack puts the view back to what it kept: where the
 * host's player found the reel before moving it.
 * lvEmbedEnd is safe to call twice or while inactive. */
bool lvEmbedBegin(struct SDL_Window *window, struct SDL_Renderer *renderer,
                  uint8_t *zipData, size_t zipLen, int viewW, int viewH);
void lvEmbedEnd(void);
bool lvEmbedIsActive(void);
void lvEmbedSetViewportSize(int viewW, int viewH);
bool lvEmbedFrameTexture(void **outTexture, int *outTexW, int *outTexH,
                         int *outSrcX, int *outSrcY, int *outSrcW, int *outSrcH);
float lvEmbedGetZoomLevel(void);
int  lvEmbedTexelScale(void);
int  lvEmbedTankLabelCount(float pxPerSourcePx);
bool lvEmbedTankLabel(int index, void **outTexture, int *outX, int *outY,
                      int *outW, int *outH);
void lvEmbedDrawTankLabels(const float src[4], const float dst[4]);
/* The scenario's panel square, status line and announcement over the reel's
 * picture, as the followed player had them (lv_scn_overlay.cpp). Off by
 * default and again after lvEmbedEnd; lvEmbedSetShowPanels turns them on.
 * While on, lvEmbedDrawPanelsImGui draws them into the host's current ImGui
 * window over its image of the picture, whose top-left is (x, y) and size w
 * by h in that window's coordinates, and lvEmbedDrawPanels draws them onto
 * the renderer's current target over the rect dst (x, y, w, h in the
 * target's pixels) through an ImGui context of the reel's own, for a host
 * with no ImGui frame. Both draw nothing while off. lvEmbedPanelsShutdown is
 * lvEmbedEnd's: it turns them off and frees that context. */
void lvEmbedSetShowPanels(bool on);
bool lvEmbedShowPanels(void);
void lvEmbedDrawPanelsImGui(float x, float y, float w, float h);
bool lvEmbedDrawPanels(const float dst[4]);
void lvEmbedPanelsShutdown(void);
void lvEmbedPlay(void);
void lvEmbedPause(void);
bool lvEmbedIsPlaying(void);
void lvEmbedWheel(int localX, int localY, float wheelY);
void lvEmbedPanBegin(void);
void lvEmbedPanDelta(float dxScreenPx, float dyScreenPx);
void lvEmbedViewKeep(void);
void lvEmbedViewPutBack(void);
void lvEmbedGetProgress(uint32_t *outCurMs, uint32_t *outTotalMs);
void lvEmbedSeekRatio(float ratio);
void lvEmbedSeekToClip(uint32_t roundRelMs, int mapX, int mapY);
void lvEmbedSeekToTime(uint32_t roundRelMs);
/* Zooms in on map square (mapX, mapY) and puts it in the middle of the reel,
 * at the nearest zoom step that still shows `squares` squares across the
 * reel's shorter side, and stops the camera following a tank. */
void lvEmbedShowPlace(int mapX, int mapY, int squares);
/* The whole map: the land in the middle of the reel, as far out as it needs
 * to fit, or the furthest zoom step. */
void lvEmbedShowWholeMap(void);
/* Map pixels at 1x (16 a square) of the top left of the slice the last
 * lvEmbedFrameTexture reported. */
void lvEmbedFrameMapOrigin(int *outPxX, int *outPxY);
void lvEmbedStepTicks(int ticks);
void lvEmbedSetSelfName(const char *name);
/* true: the errors the reel would show in a message box are written to stderr
 * instead, for a host that has no screen and must never open a window
 * (WbvRender). Set it before lvEmbedBegin. */
void lvEmbedSetErrorsToStderr(bool on);
/* Makes the camera follow the named player's tank. False when no player has
 * that name or the player has no tank now. */
bool lvEmbedFocusPlayerByName(const char *name);
/* Puts the top-left corner of the view on map square (mapX, mapY) and stops
 * the camera following a tank. The screen code keeps the view on the map, so
 * a square too near the right or bottom edge is moved back. */
void lvEmbedSetViewTopLeft(int mapX, int mapY);
/* The drawing's clock on the recording's own time (on), moved on by every
 * step and seek, so the same span gives the same frames on every run; off
 * puts the wall clock back. lvEmbedEnd turns it off. */
void lvEmbedSetFixedClock(bool on);
/* The newswire emptied and started afresh, so what it shows from here is
 * what the recording gives it from here. */
void lvEmbedNewswireRestart(void);
/* Where the recording stands, in ms from the start of the game. */
uint32_t lvEmbedNowMs(void);

/* For a host that films a recording shot by shot, as a director script does
 * (lv_embed_shot.c).
 * lvEmbedSetMapCamera draws the map for a picture of pictureW x pictureH
 * pixels at zoom, any number and not only the viewer's steps (1 a square 16
 * pixels across), its top left corner at (leftPx, topPx) in pixels of the map
 * at 1x, held inside the map; *usedLeft and *usedTop are the corner used,
 * whole map pixels and a part of one. The next lvEmbedFrameTexture draws
 * there, at the zoom rounded up to a whole number of texture pixels an art
 * pixel (lvEmbedTexelScale), with its slice at the whole pixels of the
 * corner: the host adds the part of a pixel, takes pictureW / zoom by
 * pictureH / zoom of the map, and copies it at the picture's size, pixel for
 * pixel at a whole zoom and made smaller with linear filtering at any other.
 * lvEmbedEndMapCamera puts the reel's own zoom steps back.
 * lvEmbedDrawMapNumbers draws the pillbox and base numbers over the host's
 * image of the texture, as lvEmbedDrawTankLabels draws the names.
 * lvEmbedSetMapOptions fixes what the map shows whatever the viewer had: team
 * colours or not, the simplified ground below 1x or the skin's squares,
 * pillbox numbers or not, and no bars, builders' markers, base numbers, hit
 * boxes or picked tank.
 * lvEmbedSetSkin makes a skin the active one, by its id, or opened from a
 * folder or archive at path (id then names it); "" for the built-in look.
 * lvEmbedSlotOfName gives the slot of the player of that name in the game
 * now, the case of the letters counting first; -1 for none.
 * lvEmbedPlayerName gives the name of the player in a slot; false for none.
 * lvEmbedTankPlace gives the middle of a tank's picture in pixels of the map
 * at 1x; false while the player has no tank on the map.
 * lvEmbedLandBox gives the box round all that is not deep sea, in squares.
 * lvEmbedSetOwnSlot draws the round from that slot's player's side
 * (lvEmbedSetSelfName with their name); -1 for nobody.
 * lvEmbedDrawPanelsFor is lvEmbedDrawPanels with the panels as the player in
 * slot had them, whoever the reel follows or is drawn for; false when it
 * drew nothing. */
bool lvEmbedSetMapCamera(int pictureW, int pictureH, float zoom, float leftPx,
                         float topPx, float *usedLeft, float *usedTop);
void lvEmbedEndMapCamera(void);
void lvEmbedDrawMapNumbers(const float src[4], const float dst[4]);
void lvEmbedSetMapOptions(bool teamColours, bool simpleGround, bool pillNumbers);
bool lvEmbedSetSkin(const char *id, const char *path);
int  lvEmbedSlotOfName(const char *name);
bool lvEmbedPlayerName(int slot, char *dest, size_t destLen);
bool lvEmbedTankPlace(int slot, float *x, float *y);
bool lvEmbedLandBox(int *x0, int *y0, int *x1, int *y1);
void lvEmbedSetOwnSlot(int slot);
bool lvEmbedDrawPanelsFor(int slot, const float dst[4]);

/* The classic view: the game's own window (the viewer's ` key), the map with
 * the game's panels round it, drawn at a whole zoom into a host's texture of
 * 515 x 325 pixels times the zoom, never resizing the host's window
 * (lv_embed_shot.c).
 * lvEmbedClassicBegin opens it at zoom and gives the zoom it came up at (0
 * when it could not open); lvEmbedClassicEnd closes it and puts the map back.
 * With besideMap the map stays the reel's view (lvEmbedSetMapCamera,
 * lvEmbedFrameTexture) and lvEmbedClassicDraw draws the classic window of the
 * same moment, for its panels round a map picture; the newswire then moves
 * on with lvEmbedClassicTick as well, and the map keeps the team colours
 * lvEmbedSetMapOptions last gave it, before or after the window opened. Call
 * lvEmbedClassicEnd and lvEmbedEndMapCamera before lvEmbedEnd.
 * lvEmbedClassicFollow puts the camera on a slot's tank, centred on it
 * (centre) or moved on as the game's camera moves after each entry, and the
 * panels on that player. lvEmbedClassicLook puts the view's top left corner
 * at a place in pixels of the map, the panels on slot (-1 to leave them);
 * lvEmbedClassicPanels puts the panels on slot and moves nothing.
 * lvEmbedClassicTick moves the newswire on to the reel's clock, after each
 * entry; lvEmbedClassicRestartStatic starts the static of a dead tank's
 * screen afresh. lvEmbedClassicDraw draws the view into target (an
 * SDL_Texture the host made as a render target), from ownSlot's side (-1:
 * the followed player's). */
int  lvEmbedClassicBegin(int zoom, bool besideMap);
void lvEmbedClassicEnd(void);
void lvEmbedClassicFollow(int slot, bool centre);
void lvEmbedClassicLook(int slot, int leftPx, int topPx);
void lvEmbedClassicPanels(int slot);
void lvEmbedClassicTick(void);
void lvEmbedClassicRestartStatic(void);
bool lvEmbedClassicDraw(void *target, int ownSlot);

/* The 3D view, for a host that films it shot by shot with a camera of its
 * own (lv_embed_3d.c). The reel must have been begun on SDL's GPU renderer;
 * lvEmbed3dAvailable says whether it was and the view can be made on its
 * device.
 * lvEmbed3dSetSteady: on for a host that writes every picture it draws, before
 * its first view: the pictures go by the steps and clocks given, never by the
 * wall clock, the ground in sight is built whole in the picture that first
 * shows it, and each picture is finished on the device before lvEmbed3dFrame
 * returns. Turned off by lvEmbed3dDone.
 * lvEmbed3dDone: for the host when it is done with the 3D view, after its
 * last lvEmbed3dEnd and lvEmbedEnd and before it destroys device: steady
 * off, and the shaders and pipelines kept on device and the skin kept for
 * the next view let go. It needs no reel to be open.
 * lvEmbed3dBegin makes a view of its own for a shot, with nothing of an
 * earlier one in it: quality as the game's 3D quality levels (0 low to 3
 * ultra), samples a pixel (0 for the quality's own), and its skin: NULL for
 * the active one (lvEmbedSetSkin's), "" for the built-in look, or a skin's
 * folder or archive. False when the skin does not open or the view cannot be
 * made. The view is made on a thread of its own: lvEmbed3dFrame gives NULL
 * until it is ready, while lvEmbed3dIsOn stays true. lvEmbed3dEnd takes it
 * down and waits for any view still being made.
 * lvEmbed3dSetCamera puts the camera on its way from one subject to another,
 * share of the way there: a subject is a tank (slot 0 or more; with track, at
 * the tank but facing the heading given) or a place in map squares and a
 * heading in radians clockwise from north; slide 0 low behind to 1 straight
 * down, zoom the eye's distance (1 the usual) and low how far below the chase
 * angle it looks (0 to 1).
 * lvEmbed3dSetShowMines: whether the mines on the ground are marked.
 * lvEmbed3dChange: the change between the 3D view and the map at place, the
 * share of the way from the 3D view (0) to the map (1), below 0 for none, over
 * a map whose middle is (centreX, centreY) in squares, squarePx of the
 * picture's pixels a square, for a picture viewH pixels tall.
 * lvEmbed3dSceneShown and lvEmbed3dMapShare then say whether the 3D picture
 * shows and how much of the map shows through it.
 * lvEmbed3dRestart: the next picture finds the world afresh, with no smoke,
 * wrecks or marks from before.
 * lvEmbed3dFrame draws the picture of the moment the recording stands at,
 * width x height, the world moved on by step seconds from the last picture,
 * at clock seconds (above 0) for the waves, clouds and trees, the tanks
 * coloured for ownSlot's player (-1: player 0, in the team colours). It is an
 * SDL_Texture good until the next picture; NULL when nothing was drawn.
 * lvEmbed3dPut draws such a picture on the renderer's target over dst: whole
 * at share 1, faded over what is there below 1, as the viewer draws the
 * change. */
bool  lvEmbed3dAvailable(void);
void  lvEmbed3dSetSteady(bool on);
struct SDL_GPUDevice;
void  lvEmbed3dDone(struct SDL_GPUDevice *device);
bool  lvEmbed3dBegin(int quality, int samples, const char *skinPath);
bool  lvEmbed3dIsOn(void);
void  lvEmbed3dEnd(void);
void  lvEmbed3dSetCamera(int fromSlot, float fromX, float fromY, float fromHeading,
                         bool fromTrack, int toSlot, float toX, float toY,
                         float toHeading, bool toTrack, float share, float slide,
                         float zoom, float low);
void  lvEmbed3dSetShowMines(bool on);
void  lvEmbed3dChange(float place, float centreX, float centreY, float squarePx,
                      float viewH);
bool  lvEmbed3dSceneShown(void);
float lvEmbed3dMapShare(void);
void  lvEmbed3dRestart(void);
void *lvEmbed3dFrame(int width, int height, float step, float clock, int ownSlot);
bool  lvEmbed3dPut(void *texture, const float dst[4], float share);

/* Modal host for the live delayed spectator feed. Borrows the caller's
 * window/renderer and drives the decoder from records drained off the bolo-world
 * ClientSim (passed opaquely as cs) through the spectator_drain.h seam. The
 * caller owns the ClientSim's lifetime; spectatorRun does not disconnect it.
 *
 * serverHost/serverPort are the connected server's typed address, used only to
 * title the borrowed window (logviewer.c cannot reach client_sim.h to read them
 * off the ClientSim); the caller restores the app title on return.
 *
 * Returns true when it exits because the server put the spectator back into
 * live-lobby mode (the delayed game drained to the lobby) — the caller re-enters
 * the live lobby; false when the user left or the feed never loaded. */
bool spectatorRun(struct SDL_Window *window, struct SDL_Renderer *renderer,
                  void *cs, const char *serverHost, uint16_t serverPort);

/* Host-callable decoder lifecycle: create allocates the state, sets its
 * field defaults, and registers it as the active state; destroy closes any
 * loaded log, frees the state, and clears the active state. */
LogViewerState *lv_decoderCreate(bool fromMainMenu);
void lv_decoderDestroy(LogViewerState *lv);

/* State accessors used by screen.c and other modules */
void lv_screenSetState(LogViewerState *lv);
LogViewerState *lv_screenGetState(void);

/* Whether pill `pill` (0 based) lost its last armour on the frame now shown:
   a recorded health event took it from above 0 to 0 on this frame. That is a
   hit on the pill, so the builder hit box draws its square as solid for this
   frame (lgmBlastCatches: the shot that kills a pill is a hit on its square). */
bool lv_screenPillHitNow(BYTE pill);

/* Whether a recorded map change on the frame now shown is a shell's hit on
   square (x, y): a wall to rubble, a forest to grass, a boat to river, or a
   boat's shell on the shore or a bridge. Such a hit is a hit on the square,
   so the builder hit box draws the square as solid for this frame
   (lgmBlastCatches, squareHit). */
bool lv_screenSquareHitNow(BYTE x, BYTE y);

/* Accessor functions for sounddist.c (replaces extern globals) */
BYTE lv_screenGetXOffset(void);
BYTE lv_screenGetYOffset(void);
bool lv_screenGetFastForwarding(void);

#endif /* _LOGVIEWER_H */
