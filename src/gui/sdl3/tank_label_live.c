/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Tank labels — the running game's facts
 *Filename:      tank_label_live.c
 *Purpose:
 *  tankLabelFactsLive (tank_label.h): what the game knows
 *  about one of its own player slots, for the label drawer.
 *  Apart from tank_label.c because the standalone Log
 *  Viewer compiles that file for its game view and has no
 *  running game to ask; only the game clients compile this
 *  one.
 *********************************************************/

#include <string.h>

#include "tank_label.h"
#include "sdl3imgui.h"       /* sdl3ImguiPlayerIsBot, sdl3ImguiPlayerIsAlly,
                                sdl3ImguiTankLabelsLong and, with voice,
                                sdl3ImguiPlayerIsSelf, sdl3ImguiPlayerFlags */
#if defined(WINBOLO_VOICE)
#include "sdl3draw_status.h" /* sdl3DrawStatusGetShowMicIcons */
#include "../voice.h"        /* who is talking, and who this client has muted */
#include "player_flags.h"    /* PLAYER_FLAG_HAS_MIC, PLAYER_FLAG_VOICE_MUTED */
#endif

#if defined(WINBOLO_VOICE)
/* Resolved in renderPlayerMicCell's precedence order, so the map and the
 * players panel never disagree about which state a player is in. Three of the
 * panel's five states draw nothing beside a tank: an icon beside every player
 * all the time is clutter mid-fight, and talking and self-muted are the two
 * worth interrupting the map for.
 *
 * A limit this inherits rather than introduces: in a running game the server
 * strips the microphone bits for players this client is not allied with
 * (server_sim_snapshot.c), mirroring where voice is actually routed. An
 * enemy's no-microphone and self-muted states are therefore not known here
 * and read as blank. */
static TankLabelVoice tankLabelVoiceLive(BYTE playerNum) {
    uint8_t flags = sdl3ImguiPlayerFlags(playerNum);

    /* A player this client has muted draws nothing, in every state. What is
     * worth marking beside a tank is someone saying something now, and for a
     * muted player that cannot be known here: their audio never reaches this
     * client, and the server's talking set is published in the lobby and the
     * countdown only — deliberately, because broadcasting it in a running game
     * would tell a player that an enemy is speaking. Their row in the players
     * panel is where being muted is shown, and where the click that undoes it
     * lives. Checked first, so a player who is muted here and self-muted at
     * their end draws nothing either. */
    if (voiceIsPlayerMuted((int)playerNum))         return TANK_LABEL_VOICE_NONE;
    if ((flags & PLAYER_FLAG_HAS_MIC) == 0)         return TANK_LABEL_VOICE_NONE;
    if ((voiceGetTalkingMap() & ((PlayerBitMap)1u << playerNum)) != 0)
                                                    return TANK_LABEL_VOICE_TALKING;
    if ((flags & PLAYER_FLAG_VOICE_MUTED) != 0)     return TANK_LABEL_VOICE_SELF_MUTED;
    return TANK_LABEL_VOICE_NONE;
}
#endif

void tankLabelFactsLive(BYTE playerNum, TankLabelFacts *out) {
    memset(out, 0, sizeof(*out));
    out->isBot      = sdl3ImguiPlayerIsBot(playerNum);
    out->isAlly     = sdl3ImguiPlayerIsAlly(playerNum);
    out->longLabels = sdl3ImguiTankLabelsLong();
#if defined(WINBOLO_VOICE)
    out->isSelf       = sdl3ImguiPlayerIsSelf(playerNum);
    out->showMicIcons = sdl3DrawStatusGetShowMicIcons();
    /* Asked only when the glyph would be drawn, as the drawer asked it:
     * voiceGetTalkingMap drops expired talking stamps as it reads. */
    if (out->showMicIcons && !out->isSelf && playerNum < MAX_TANKS) {
        out->voice = tankLabelVoiceLive(playerNum);
    }
#endif
}
