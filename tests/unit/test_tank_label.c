/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The tank label drawer and the facts it is given (test_tank_label.c).
 *
 * tankLabelDraw draws a tank's name, its flag or bot chip and its voice glyph
 * from the label text and a TankLabelFacts, and asks nobody about the player.
 * tankLabelFactsLive fills the facts from the running game. These cases draw
 * labels into a software renderer on a surface with the face the game ships
 * (data/fonts, read from the source tree) and compare the bytes.
 *
 * tank_label.c and tank_label_live.c are compiled into this file, with voice
 * on as every game client builds them, rather than into the binary on their
 * own: the voice glyph is only drawn in a build with WINBOLO_VOICE, and
 * nothing else in the binary is built with it. The game's answers and
 * pictures (the bot flag, the alliance and own-slot mirrors, the label
 * length, the mic setting, the voice state, the flag, chip and glyph
 * surfaces) are stubs here; each live stub counts the times it is asked.
 *
 *   tank_label_facts_repeatable: one label with one set of facts draws the
 *       same bytes twice on one cache and once more on a second renderer with
 *       a cache of its own, and a draw with no facts draws nothing.
 *   tank_label_facts_icons: a bot's chip is drawn only with long labels and
 *       the bot fact, in the colour the ally fact picks; a change of either
 *       fact rebuilds the cached slot, so the draw after it is the bytes a
 *       new cache draws; the ally fact changes nothing for a human with a
 *       flag; and no draw asks the game anything.
 *   tank_label_facts_voice: the talking and self-muted glyphs each change
 *       what is drawn, and neither is drawn over the viewer's own tank or
 *       with mic icons off.
 *   tank_label_facts_live: tankLabelFactsLive returns what the game's
 *       accessors answer, resolves the voice state in the players panel's
 *       order, and asks for the talking set only when the glyph would be
 *       drawn.
 */

#define WINBOLO_VOICE 1

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "test_harness.h"

#include "tank_label.c"
#include "tank_label_live.c"

/* The face and size the game's labels are drawn in: 13 px at zoom 1. */
#define TL_FONT_PATH WB_REPO_ROOT_DIR "/data/fonts/InterVariable.ttf"
#define TL_FONT_PX   13.0f

#define TL_W 220
#define TL_H 40

/* ---- The game's side, stubbed ------------------------------------------ */

static bool         s_liveIsBot[MAX_TANKS];
static bool         s_liveIsAlly[MAX_TANKS];
static bool         s_liveLong;
static uint8_t      s_liveFlags[MAX_TANKS];
static int          s_liveSelf = -1;
static bool         s_liveShowMic;
static bool         s_liveMuted[MAX_TANKS];
static PlayerBitMap s_liveTalking;
static int          s_liveAsked;     /* every call to the accessors below */
static int          s_talkingAsked;  /* calls to voiceGetTalkingMap alone */

/* The pictures. The chips and the flag belong to the stubs, as the game's
 * belong to sdl3imgui.cpp and flags.c; a glyph is the caller's to free. */
static SDL_Surface *s_chipAlly;
static SDL_Surface *s_chipEnemy;
static SDL_Surface *s_flag;
static int          s_chipAskedAlly = -1;  /* the isAlly the chip was last asked with */

bool sdl3ImguiPlayerIsBot(unsigned char playerNum) {
    s_liveAsked++;
    return playerNum < MAX_TANKS && s_liveIsBot[playerNum];
}

bool sdl3ImguiPlayerIsAlly(unsigned char playerNum) {
    s_liveAsked++;
    return playerNum < MAX_TANKS && s_liveIsAlly[playerNum];
}

bool sdl3ImguiTankLabelsLong(void) {
    s_liveAsked++;
    return s_liveLong;
}

uint8_t sdl3ImguiPlayerFlags(unsigned char playerNum) {
    s_liveAsked++;
    return playerNum < MAX_TANKS ? s_liveFlags[playerNum] : 0;
}

bool sdl3ImguiPlayerIsSelf(unsigned char playerNum) {
    s_liveAsked++;
    return (int)playerNum == s_liveSelf;
}

bool sdl3DrawStatusGetShowMicIcons(void) {
    s_liveAsked++;
    return s_liveShowMic;
}

bool voiceIsPlayerMuted(int player) {
    s_liveAsked++;
    return player >= 0 && player < MAX_TANKS && s_liveMuted[player];
}

PlayerBitMap voiceGetTalkingMap(void) {
    s_liveAsked++;
    s_talkingAsked++;
    return s_liveTalking;
}

bool sdl3DrawOnRenderThread(void) {
    return true;
}

SDL_Surface *sdl3ImguiGetBotIconSurface(bool isAlly) {
    s_chipAskedAlly = isAlly ? 1 : 0;
    return isAlly ? s_chipAlly : s_chipEnemy;
}

SDL_Surface *flagsGetSurface(const char countryCode[2]) {
    if (countryCode[0] == 'G' && countryCode[1] == 'B') return s_flag;
    return NULL;
}

SDL_Surface *sdl3ImguiCreateMicIconSurface(MicIconGlyph glyph, int size) {
    SDL_Surface *s = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_ARGB8888);
    if (s == NULL) return NULL;
    if (glyph == MIC_GLYPH_MIC_MUTED) {
        SDL_FillSurfaceRect(s, NULL, SDL_MapSurfaceRGBA(s, 255, 0, 255, 255));
    } else {
        SDL_FillSurfaceRect(s, NULL, SDL_MapSurfaceRGBA(s, 255, 255, 0, 255));
    }
    return s;
}

static void tlLiveReset(void) {
    memset(s_liveIsBot, 0, sizeof(s_liveIsBot));
    memset(s_liveIsAlly, 0, sizeof(s_liveIsAlly));
    memset(s_liveFlags, 0, sizeof(s_liveFlags));
    memset(s_liveMuted, 0, sizeof(s_liveMuted));
    s_liveLong     = false;
    s_liveSelf     = -1;
    s_liveShowMic  = false;
    s_liveTalking  = 0;
    s_liveAsked    = 0;
    s_talkingAsked = 0;
    s_chipAskedAlly = -1;
}

/* ---- The fixture ------------------------------------------------------- */

/* Two software renderers, each on its own surface with its own label cache,
 * the face opened once for both, and the stubs' pictures. */
typedef struct {
    bool            ttf;
    TTF_Font       *font;
    SDL_Surface    *surface[2];
    SDL_Renderer   *renderer[2];
    TankLabelCache  cache[2];
} TlFixture;

static SDL_Surface *tlSolid(int w, int h, Uint8 r, Uint8 g, Uint8 b) {
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    if (s != NULL) SDL_FillSurfaceRect(s, NULL, SDL_MapSurfaceRGBA(s, r, g, b, 255));
    return s;
}

static void tlClose(TlFixture *f) {
    int i;
    for (i = 0; i < 2; i++) {
        tankLabelCacheFlush(&f->cache[i]);
        if (f->renderer[i]) SDL_DestroyRenderer(f->renderer[i]);
        if (f->surface[i]) SDL_DestroySurface(f->surface[i]);
    }
    if (f->font) TTF_CloseFont(f->font);
    if (f->ttf) TTF_Quit();
    if (s_chipAlly)  { SDL_DestroySurface(s_chipAlly);  s_chipAlly  = NULL; }
    if (s_chipEnemy) { SDL_DestroySurface(s_chipEnemy); s_chipEnemy = NULL; }
    if (s_flag)      { SDL_DestroySurface(s_flag);      s_flag      = NULL; }
    memset(f, 0, sizeof(*f));
}

static bool tlOpen(TlFixture *f) {
    int i;
    memset(f, 0, sizeof(*f));
    tlLiveReset();
    f->ttf = TTF_Init();
    if (!f->ttf) return false;
    f->font = TTF_OpenFont(TL_FONT_PATH, TL_FONT_PX);
    if (f->font == NULL) return false;
    s_chipAlly  = tlSolid(24, 24, 0, 200, 0);
    s_chipEnemy = tlSolid(24, 24, 220, 0, 0);
    s_flag      = tlSolid(36, 24, 0, 0, 220);
    if (!s_chipAlly || !s_chipEnemy || !s_flag) return false;
    for (i = 0; i < 2; i++) {
        f->surface[i] = SDL_CreateSurface(TL_W, TL_H, SDL_PIXELFORMAT_ARGB8888);
        if (f->surface[i] == NULL) return false;
        f->renderer[i] = SDL_CreateSoftwareRenderer(f->surface[i]);
        if (f->renderer[i] == NULL) return false;
    }
    return true;
}

/* Clears surface `which` and draws one label on it at (4, 8), scale 1.
 * Returns what tankLabelDraw returned. */
static bool tlDraw(TlFixture *f, int which, const char *label, BYTE slot,
                   const TankLabelFacts *facts) {
    bool drawn;
    SDL_SetRenderDrawBlendMode(f->renderer[which], SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(f->renderer[which], 90, 90, 90, 255);
    SDL_RenderClear(f->renderer[which]);
    drawn = tankLabelDraw(&f->cache[which], f->renderer[which], f->font, label,
                          slot, facts, 4.0f, 8.0f, 1.0f);
    SDL_FlushRenderer(f->renderer[which]);
    return drawn;
}

/* A copy of surface `which`'s pixels, TL_W * TL_H of them, row after row. */
static bool tlSnap(const TlFixture *f, int which, Uint32 *out) {
    const SDL_Surface *s = f->surface[which];
    int y;
    if (s == NULL || s->pixels == NULL) return false;
    for (y = 0; y < TL_H; y++) {
        memcpy(out + (size_t)y * TL_W,
               (const Uint8 *)s->pixels + (size_t)y * (size_t)s->pitch,
               (size_t)TL_W * sizeof(Uint32));
    }
    return true;
}

static bool tlSame(const Uint32 *a, const Uint32 *b) {
    return memcmp(a, b, (size_t)TL_W * TL_H * sizeof(Uint32)) == 0;
}

/* The surface still all the clear colour: nothing drawn. */
static bool tlBlank(const Uint32 *a) {
    size_t i;
    for (i = 1; i < (size_t)TL_W * TL_H; i++) {
        if (a[i] != a[0]) return false;
    }
    return true;
}

static TankLabelFacts tlFacts(bool isBot, bool isAlly, bool longLabels) {
    TankLabelFacts t;
    memset(&t, 0, sizeof(t));
    t.isBot      = isBot;
    t.isAlly     = isAlly;
    t.longLabels = longLabels;
    return t;
}

/* ---- The cases --------------------------------------------------------- */

int run_tank_label_facts_repeatable(void) {
    TlFixture      f;
    TankLabelFacts facts = tlFacts(true, true, true);
    Uint32        *a = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *b = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    int            rc = 0;

    memset(&f, 0, sizeof(f));
    UT_CHECK(a != NULL && b != NULL);
    UT_CHECK_MSG(tlOpen(&f), "software renderers and %s: %s", TL_FONT_PATH,
                 SDL_GetError());

    UT_CHECK(tlDraw(&f, 0, "Bot One", 3, &facts));
    UT_CHECK(tlSnap(&f, 0, a));
    UT_CHECK_MSG(!tlBlank(a), "the label drew nothing");

    UT_CHECK(tlDraw(&f, 0, "Bot One", 3, &facts));
    UT_CHECK(tlSnap(&f, 0, b));
    UT_CHECK_MSG(tlSame(a, b), "a second draw on the same cache differs");

    UT_CHECK(tlDraw(&f, 1, "Bot One", 3, &facts));
    UT_CHECK(tlSnap(&f, 1, b));
    UT_CHECK_MSG(tlSame(a, b), "the same label and facts on a second renderer "
                 "and cache differ");

    UT_CHECK_MSG(!tlDraw(&f, 1, "Bot One", 3, NULL),
                 "a label with no facts was drawn");
    UT_CHECK(tlSnap(&f, 1, b));
    UT_CHECK_MSG(tlBlank(b), "a label with no facts put pixels down");

    UT_CHECK_MSG(s_liveAsked == 0, "the drawer asked the game %d times",
                 s_liveAsked);

done:
    tlClose(&f);
    free(a);
    free(b);
    return rc;
}

int run_tank_label_facts_icons(void) {
    TlFixture      f;
    TankLabelFacts facts;
    Uint32        *human = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *enemy = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *ally  = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *got   = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    int            rc = 0;

    memset(&f, 0, sizeof(f));
    UT_CHECK(human && enemy && ally && got);
    UT_CHECK_MSG(tlOpen(&f), "software renderers and %s: %s", TL_FONT_PATH,
                 SDL_GetError());

    /* Cache 1 draws each set of facts from new, as the answer to compare
     * cache 0's draws against after a fact changes under it. */
    facts = tlFacts(false, false, true);
    UT_CHECK(tlDraw(&f, 1, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 1, human));

    facts = tlFacts(true, false, true);
    tankLabelCacheFlush(&f.cache[1]);
    UT_CHECK(tlDraw(&f, 1, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 1, enemy));
    UT_CHECK_MSG(s_chipAskedAlly == 0, "the enemy chip was asked for as %d",
                 s_chipAskedAlly);
    UT_CHECK_MSG(!tlSame(human, enemy), "the bot fact drew no chip");
    UT_CHECK_MSG(f.cache[1].iconTex[5] != NULL, "no chip in the cache");

    facts = tlFacts(true, true, true);
    tankLabelCacheFlush(&f.cache[1]);
    UT_CHECK(tlDraw(&f, 1, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 1, ally));
    UT_CHECK_MSG(s_chipAskedAlly == 1, "the ally chip was asked for as %d",
                 s_chipAskedAlly);
    UT_CHECK_MSG(!tlSame(enemy, ally), "the ally fact did not change the chip");

    /* Cache 0 goes through the same facts one change at a time, and is
     * redrawn each time as a new cache would draw it. */
    facts = tlFacts(false, false, true);
    UT_CHECK(tlDraw(&f, 0, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, human), "human: not the bytes a new cache draws");

    facts = tlFacts(true, false, true);
    UT_CHECK(tlDraw(&f, 0, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, enemy), "bot fact set: the cached slot was not "
                 "rebuilt");

    facts = tlFacts(true, true, true);
    UT_CHECK(tlDraw(&f, 0, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, ally), "ally fact set: the cached slot was not "
                 "rebuilt");

    /* Short labels: a bot is its bare name, as a person is. */
    facts = tlFacts(true, true, false);
    UT_CHECK(tlDraw(&f, 0, "Bot", 5, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, human), "short labels still drew the chip");
    UT_CHECK_MSG(f.cache[0].iconTex[5] == NULL, "short labels left a chip in "
                 "the cache");

    /* A human with a flag: the ally fact picks nothing for them. */
    facts = tlFacts(false, false, true);
    UT_CHECK(tlDraw(&f, 0, "Alice@GB", 6, &facts));
    UT_CHECK(tlSnap(&f, 0, human));
    UT_CHECK_MSG(f.cache[0].iconTex[6] != NULL, "no flag for a GB label");
    facts = tlFacts(false, true, true);
    UT_CHECK(tlDraw(&f, 0, "Alice@GB", 6, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, human), "the ally fact changed a human's label");

    UT_CHECK_MSG(s_liveAsked == 0, "the drawer asked the game %d times",
                 s_liveAsked);

done:
    tlClose(&f);
    free(human);
    free(enemy);
    free(ally);
    free(got);
    return rc;
}

int run_tank_label_facts_voice(void) {
    TlFixture      f;
    TankLabelFacts facts;
    Uint32        *none    = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *talking = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *muted   = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    Uint32        *got     = malloc((size_t)TL_W * TL_H * sizeof(Uint32));
    int            rc = 0;

    memset(&f, 0, sizeof(f));
    UT_CHECK(none && talking && muted && got);
    UT_CHECK_MSG(tlOpen(&f), "software renderers and %s: %s", TL_FONT_PATH,
                 SDL_GetError());

    facts = tlFacts(false, false, true);
    facts.showMicIcons = true;
    facts.voice        = TANK_LABEL_VOICE_NONE;
    UT_CHECK(tlDraw(&f, 0, "Carol", 2, &facts));
    UT_CHECK(tlSnap(&f, 0, none));

    facts.voice = TANK_LABEL_VOICE_TALKING;
    UT_CHECK(tlDraw(&f, 0, "Carol", 2, &facts));
    UT_CHECK(tlSnap(&f, 0, talking));
    UT_CHECK_MSG(!tlSame(none, talking), "the talking glyph was not drawn");
    UT_CHECK_MSG(f.cache[0].speakerTex != NULL, "no speaker in the cache");

    facts.voice = TANK_LABEL_VOICE_SELF_MUTED;
    UT_CHECK(tlDraw(&f, 0, "Carol", 2, &facts));
    UT_CHECK(tlSnap(&f, 0, muted));
    UT_CHECK_MSG(!tlSame(none, muted), "the self-muted glyph was not drawn");
    UT_CHECK_MSG(!tlSame(talking, muted), "self-muted drew the talking glyph");
    UT_CHECK_MSG(f.cache[0].micMutedTex != NULL, "no barred mic in the cache");

    /* Not over the viewer's own tank, and not with mic icons off. */
    facts.voice  = TANK_LABEL_VOICE_TALKING;
    facts.isSelf = true;
    UT_CHECK(tlDraw(&f, 0, "Carol", 2, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, none), "a glyph was drawn over the own tank");

    facts.isSelf       = false;
    facts.showMicIcons = false;
    UT_CHECK(tlDraw(&f, 0, "Carol", 2, &facts));
    UT_CHECK(tlSnap(&f, 0, got));
    UT_CHECK_MSG(tlSame(got, none), "a glyph was drawn with mic icons off");

    UT_CHECK_MSG(s_liveAsked == 0, "the drawer asked the game %d times",
                 s_liveAsked);

done:
    tlClose(&f);
    free(none);
    free(talking);
    free(muted);
    free(got);
    return rc;
}

int run_tank_label_facts_live(void) {
    TankLabelFacts got;
    int            asked;

    tlLiveReset();

    /* The bot, ally and length answers, as given. */
    s_liveIsBot[2]  = true;
    s_liveIsAlly[2] = true;
    s_liveIsAlly[4] = true;
    s_liveLong      = true;
    tankLabelFactsLive(2, &got);
    UT_ASSERT(got.isBot && got.isAlly && got.longLabels);
    UT_ASSERT(!got.isSelf && !got.showMicIcons);
    UT_ASSERT(got.voice == TANK_LABEL_VOICE_NONE);
    tankLabelFactsLive(4, &got);
    UT_ASSERT(!got.isBot && got.isAlly && got.longLabels);
    s_liveLong = false;
    tankLabelFactsLive(4, &got);
    UT_ASSERT(!got.longLabels);

    /* Mic icons off: no voice state, and the talking set is not asked. */
    s_liveFlags[7]   = PLAYER_FLAG_HAS_MIC;
    s_liveTalking    = (PlayerBitMap)1u << 7;
    s_talkingAsked   = 0;
    tankLabelFactsLive(7, &got);
    UT_ASSERT(got.voice == TANK_LABEL_VOICE_NONE && !got.showMicIcons);
    UT_ASSERT_MSG(s_talkingAsked == 0, "talking set asked %d times with mic "
                  "icons off", s_talkingAsked);

    /* The own slot: no voice state, nor the question. */
    s_liveShowMic = true;
    s_liveSelf    = 7;
    tankLabelFactsLive(7, &got);
    UT_ASSERT(got.isSelf && got.showMicIcons);
    UT_ASSERT(got.voice == TANK_LABEL_VOICE_NONE);
    UT_ASSERT_MSG(s_talkingAsked == 0, "talking set asked %d times for the "
                  "own slot", s_talkingAsked);
    s_liveSelf = -1;

    /* The players panel's order: muted here, then no microphone, then
     * talking, then self-muted. */
    tankLabelFactsLive(7, &got);
    UT_ASSERT_MSG(got.voice == TANK_LABEL_VOICE_TALKING, "talking: %d",
                  (int)got.voice);
    UT_ASSERT(s_talkingAsked == 1);

    s_liveFlags[7] = PLAYER_FLAG_HAS_MIC | PLAYER_FLAG_VOICE_MUTED;
    tankLabelFactsLive(7, &got);
    UT_ASSERT_MSG(got.voice == TANK_LABEL_VOICE_TALKING,
                  "talking and self-muted: %d", (int)got.voice);

    s_liveTalking = 0;
    tankLabelFactsLive(7, &got);
    UT_ASSERT_MSG(got.voice == TANK_LABEL_VOICE_SELF_MUTED, "self-muted: %d",
                  (int)got.voice);

    s_liveTalking  = (PlayerBitMap)1u << 7;
    s_liveMuted[7] = true;
    tankLabelFactsLive(7, &got);
    UT_ASSERT_MSG(got.voice == TANK_LABEL_VOICE_NONE, "muted here: %d",
                  (int)got.voice);
    s_liveMuted[7] = false;

    s_liveFlags[7] = PLAYER_FLAG_VOICE_MUTED;
    tankLabelFactsLive(7, &got);
    UT_ASSERT_MSG(got.voice == TANK_LABEL_VOICE_NONE, "no microphone: %d",
                  (int)got.voice);

    /* A slot past the last tank: nothing to say about its voice. */
    asked = s_talkingAsked;
    tankLabelFactsLive(MAX_TANKS, &got);
    UT_ASSERT(got.voice == TANK_LABEL_VOICE_NONE);
    UT_ASSERT(s_talkingAsked == asked);

    return 0;
}
