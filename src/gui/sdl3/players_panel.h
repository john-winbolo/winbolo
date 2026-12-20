/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * players_panel.h - the in-game players panel (Players > Players Panel,
 * Ctrl+Shift+P), on every platform: desktop, Steam Deck, the touch layout and
 * the web.
 *
 * Each row has the alliance tick (its own focus stop), the alliance star,
 * flag, name and badges, then a column of three toggles - chat, voice and
 * pings - that mute or unmute that part of the player with one click, the
 * live counters on a wide panel, and the ping. The own row's voice toggle
 * turns this client's microphone off and on. Clicking, tapping or pressing A
 * anywhere else on a row opens it - one at a time - and puts a strip of
 * buttons under it: hide or show their pings, their playback volume, and
 * Block / Unblock, with room kept for a Report button. The mutes go into the
 * saved mute list (client_frontend/mute_session.h), so they last past the
 * game.
 *
 * The header has the player count, a Scores button that swaps the list for a
 * scores view, and the selection buttons. The footer keeps the alliance and
 * vote actions; on a narrow panel they sit behind a More button so the list
 * keeps its height.
 *
 * C++ only: sdl3imgui.cpp, which owns the per-slot player mirror and the
 * panel's open flag, is the one caller.
 */

#ifndef PLAYERS_PANEL_H
#define PLAYERS_PANEL_H

#include <SDL3/SDL.h>
#include <stdint.h>

#include "imgui.h"
#include "global.h"

struct ClientSim;

/* Player slots: the same 16 as the game's tanks. */
#define PANEL_SLOTS MAX_TANKS

/* ---- Supplied by sdl3imgui.cpp ------------------------------------------ */

/* One slot of the player mirror sdl3imgui.cpp keeps from the frontend's
 * set/clear/meta calls. name and country point into that mirror and are
 * good for the frame. */
typedef struct {
    bool        enabled;
    const char *name;
    const char *country;
    uint8_t     flags;       /* PLAYER_FLAG_* */
    uint8_t     clientType;  /* ClientType */
    uint16_t    ping;
    bool        checked;     /* ticked for an alliance request */
} PlayersPanelSlot;

void sdl3ImguiPanelSlots(PlayersPanelSlot out[PANEL_SLOTS]);

/* Icons the rows draw, from the icon set of the window being drawn: the
 * alliance star, in its own gold. The chat, voice and ping toggles are
 * sdl3imgui.h's renderPlayer*Cell, which the lobby's list draws too. */
typedef enum {
    PANEL_ICON_STAR_FULL = 0,
    PANEL_ICON_COUNT
} PanelIcon;
SDL_Texture *sdl3ImguiPanelIcon(PanelIcon which);

/* The counter columns' header art: the skull, and sprites off the tile sheet
 * of the window being drawn (NULL when it has none). */
bool         sdl3ImguiPanelDrawSkull(float scale);
SDL_Texture *sdl3ImguiPanelTilesTexture(void);
void         sdl3ImguiPanelDrawAtlasIcon(SDL_Texture *tex, int srcX, int srcY,
                                         int srcW, int srcH);
ImVec2       sdl3ImguiPanelAtlasIconSize(int srcW, int srcH);

/* The alliance actions' state, the same answer the Players menu gives. */
typedef struct {
    bool canRequest;
    bool canLeave;
    bool rankedGame;
} PanelAllianceState;
PanelAllianceState sdl3ImguiPanelAllianceState(struct ClientSim *cs);

/* An alliance request waiting for an answer, and clearing it once answered. */
bool sdl3ImguiPanelAlliancePending(const char **nameOut, BYTE *numOut);
void sdl3ImguiPanelAllianceClearPending(void);

/* True while the panel is being drawn into its pop-out window. */
bool  sdl3ImguiPanelInPopOut(void);
float sdl3ImguiPanelUiScale(void);

/* How much of a full-height skull the builder-deaths header's second sprite
 * takes. That header is a builder with a skull after it, and at full height
 * the pair is wide enough that the column reads as two columns with a number
 * under only one of them. Drawn small the skull marks the builder rather than
 * standing beside it as an equal. */
#define PLAYERS_SKULL_BADGE_SCALE 0.6f

/* ---- Provided by players_panel.cpp -------------------------------------- */

/* The panel as a window of its own in the game window. *open is the panel's
 * shown flag; the close button clears it. */
void playersPanelRenderWindow(struct ClientSim *cs, bool *open);

/* The panel's contents, into whatever window is current: the panel window
 * above, or the pop-out. */
void playersPanelRenderContent(struct ClientSim *cs);

/* Close the open row, if there is one. True when a row was closed, so the
 * caller's cancel (B, Escape) closes the row before the panel. */
bool playersPanelCloseOpenRow(void);

#endif /* PLAYERS_PANEL_H */
