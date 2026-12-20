/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Tank labels
 *Filename:      tank_label.h
 *Purpose:
 *  The one implementation of the in-game tank label: the
 *  player name split from its trailing "@location", drawn
 *  over its own shadow with a country flag or brain icon
 *  beside it, and a voice glyph for the states worth
 *  marking. The classic view, the full screen map
 *  and the pop-out overview all draw through here — each host
 *  supplies only a renderer, a screen position and a
 *  scale, so a change to what a label renders shows up in
 *  every view at once.
 *
 *  Textures belong to the renderer that made them, so the
 *  cache is per-host rather than global: each view owns a
 *  TankLabelCache and the textures inside it are built on
 *  that view's renderer from renderer-independent sources
 *  (the shared TTF face, the flag / brain icon surfaces).
 *  The cache flushes itself when the renderer, the font or
 *  the font's pixel size changes under it.
 *
 *  The drawer asks nothing about the player: whether they
 *  are a bot, an ally or the viewer's own tank, the label
 *  length and the voice glyph come in a TankLabelFacts the
 *  caller fills. The game fills it from its own players
 *  (tankLabelFactsLive); the Log Viewer's game view fills it
 *  from the recording.
 *********************************************************/

#ifndef TANK_LABEL_H
#define TANK_LABEL_H

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "global.h" /* BYTE, MAX_TANKS — no C++ guards of its own */

/* Longest label the cache stores; longer strings are truncated the same
 * way the classic pass always has. */
#define TANK_LABEL_NAME_LEN 64

/* The voice glyph a label carries. The players panel's other three states
 * draw nothing beside a tank. Drawn only in builds with voice. */
typedef enum TankLabelVoice {
    TANK_LABEL_VOICE_NONE,
    TANK_LABEL_VOICE_TALKING,     /* plain speaker */
    TANK_LABEL_VOICE_SELF_MUTED   /* barred microphone, dimmed */
} TankLabelVoice;

/* Everything tankLabelDraw knows about the player and the view besides the
 * label text. All zero is a human, not allied, not the viewer's own tank,
 * short labels and no voice glyph. */
typedef struct TankLabelFacts {
    bool           isBot;        /* the brain chip in place of a flag */
    bool           isAlly;       /* the green chip rather than the red one */
    bool           isSelf;       /* the viewer's own tank: no voice glyph */
    bool           longLabels;   /* the chip shows only with long labels */
    bool           showMicIcons; /* voice glyphs are drawn at all */
    TankLabelVoice voice;        /* the glyph to draw */
} TankLabelFacts;

/* Whether a label with these facts carries a voice glyph: voice glyphs are
 * on, the label is not over the viewer's own tank (the game view's own
 * microphone indicator and the players list carry that), and the player is
 * in a state worth marking. tankLabelDraw draws one by this, and the 3D
 * view's names by the same. */
static inline bool tankLabelVoiceShown(const TankLabelFacts *facts) {
    return facts != NULL && facts->showMicIcons && !facts->isSelf &&
           facts->voice != TANK_LABEL_VOICE_NONE;
}

/* Zero-initialise to start empty (both hosts allocate their copy zeroed).
 * The fields are an implementation detail of tank_label.c — hosts only
 * hold the struct and hand it back. */
typedef struct TankLabelCache {
    SDL_Renderer *renderer;
    TTF_Font     *font;
    float         fontSize;             /* size the textures were rendered at */
    SDL_Texture  *nameTex[MAX_TANKS];
    SDL_Texture  *iconTex[MAX_TANKS];   /* flag or brain icon, NULL for none */
    /* The facts the icon was decided under. A change to any of them
     * rebuilds the slot as a change to the label string does. */
    bool          longLabels[MAX_TANKS];
    bool          isBot[MAX_TANKS];
    bool          isAlly[MAX_TANKS];
    char          str[MAX_TANKS][TANK_LABEL_NAME_LEN];
#if defined(WINBOLO_VOICE)
    /* The two voice glyphs a label can carry, built on demand and kept
     * beside the pixel size they were rasterized at: they are drawn at a
     * height that follows the font and the view's scale, and the barred
     * microphone only reads when it was rasterized at that height rather than
     * resampled to it. A size change rebuilds both; a steady size rebuilds
     * neither. */
    SDL_Texture  *speakerTex;
    SDL_Texture  *micMutedTex;
    int           voiceTexPx;
#endif
} TankLabelCache;

/*********************************************************
 *NAME:          tankLabelDraw
 *PURPOSE:
 *  Draws one tank label at a screen position: the name
 *  over its own shadow, then the country flag (humans
 *  with a 2-letter location) or brain icon (bots) beside
 *  it, then the voice glyph. Rebuilds the player's cached
 *  textures if the label string, the long-labels, bot or
 *  ally fact, the renderer, the font or the font's pixel
 *  size changed.
 *ARGUMENTS:
 *  c         - the host's label cache
 *  r         - renderer to build on and draw with
 *  font      - TTF face for the name (the newswire's)
 *  label     - the label screenTanksPrepare built, with
 *              its trailing "@location" still attached
 *  playerNum - slot the label belongs to
 *  facts     - what is known about the player; the only
 *              source the drawer has for it
 *  x, y      - top-left of the name in render coordinates
 *  scale     - multiplier on the rendered glyph size; 1
 *              draws the face at the size it was opened
 *RETURNS:
 *  true if the label was drawn; false when there is
 *  nothing to draw (no font, empty label, bad slot, no
 *  facts).
 *********************************************************/
bool tankLabelDraw(TankLabelCache *c, SDL_Renderer *r, TTF_Font *font,
                   const char *label, BYTE playerNum,
                   const TankLabelFacts *facts,
                   float x, float y, float scale);

#if defined(WINBOLO_VOICE)
/*********************************************************
 *NAME:          tankLabelVoiceTexture
 *PURPOSE:
 *  The voice glyph tankLabelDraw draws for a state, as a
 *  texture on r rasterized px pixels square, kept in the
 *  cache beside the label textures and made again when px
 *  changes. White on clear; tankLabelVoiceAlpha says how
 *  solid it is drawn. For a host that draws the glyph
 *  itself, such as the 3D view beside its names. A host
 *  whose renderer can change flushes the cache first
 *  (tankLabelCacheFlush). NULL for no glyph.
 *********************************************************/
SDL_Texture *tankLabelVoiceTexture(TankLabelCache *c, SDL_Renderer *r,
                                   TankLabelVoice which, int px);

/* The alpha tankLabelDraw draws a voice glyph at: talking full strength,
 * self-muted a step below it. */
Uint8 tankLabelVoiceAlpha(TankLabelVoice which);
#endif

/*********************************************************
 *NAME:          tankLabelFactsLive
 *PURPOSE:
 *  Fills the facts for one of the running game's player
 *  slots from the game's own state: the bot flag, the
 *  alliance and own-slot mirrors and the Tank Labels
 *  setting in sdl3imgui.cpp, the mic-icon setting, and the
 *  voice state resolved in the players panel's order. The
 *  voice glyph is worked out only when it would be drawn
 *  (mic icons on, not the player's own tank). Compiled by
 *  the game clients only (tank_label_live.c); the Log
 *  Viewer has no running game to ask.
 *ARGUMENTS:
 *  playerNum - slot to describe
 *  out       - filled in full
 *********************************************************/
void tankLabelFactsLive(BYTE playerNum, TankLabelFacts *out);

/*********************************************************
 *NAME:          tankLabelDrawNameCentred
 *PURPOSE:
 *  The name on its own, in the label's look — same face,
 *  same colour, same black shadow a glyph pixel down and
 *  right — centred on an x rather than started at one, and
 *  fadeable. What a smart-ping marker puts under its icon,
 *  so a name over the map is one thing wherever it comes
 *  from.
 *
 *  No flag, no brain icon, no voice glyph: those say
 *  something about a tank that is on the picture, and the
 *  thing labelled here is a spot on the ground. So it
 *  takes no facts, and builds the name as for a human with
 *  short labels.
 *
 *  The cache is keyed on the player slot exactly as
 *  tankLabelDraw's is, so a caller wanting both must keep a
 *  cache for each — one holding "Name@GB" and the other
 *  "Name" for the same slot would rebuild the texture on
 *  every frame.
 *ARGUMENTS:
 *  c         - the caller's own cache (see above)
 *  r         - renderer to build on and draw with
 *  font      - TTF face for the name (the newswire's)
 *  name      - the player's name, drawn as given
 *  playerNum - slot the name belongs to
 *  cx        - centre of the text in render coordinates
 *  y         - top of the text in render coordinates
 *  scale     - multiplier on the rendered glyph size; 1
 *              draws the face at the size it was opened
 *  alpha     - 0..1 fade, applied to the name and its shadow
 *  grey      - 0..255 grey the text itself is drawn at. A
 *              tank label is 200; the ping marker asks for
 *              PING_NAME_GREY, a little brighter, so a name
 *              on the ground is not taken for a tank's. The
 *              shadow is black whatever this is.
 *RETURNS:
 *  true if the name was drawn; false when there is nothing
 *  to draw (no font, empty name, bad slot, alpha 0).
 *********************************************************/
bool tankLabelDrawNameCentred(TankLabelCache *c, SDL_Renderer *r,
                              TTF_Font *font, const char *name, BYTE playerNum,
                              float cx, float y, float scale, float alpha,
                              Uint8 grey);

/*********************************************************
 *NAME:          tankLabelCacheFlush
 *PURPOSE:
 *  Destroys every texture in the cache and forgets the
 *  renderer, font and size they were built against. Call
 *  from the host's teardown; tankLabelDraw flushes on its
 *  own when any of the three changes under it.
 *********************************************************/
void tankLabelCacheFlush(TankLabelCache *c);

#ifdef __cplusplus
}
#endif

#endif /* TANK_LABEL_H */
