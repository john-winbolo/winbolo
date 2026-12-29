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
 * Name:          lobby_reel.cpp
 * Purpose:       The embedded replay reel on the round
 *                recap: the playback and scrub state the
 *                log viewer is driven through, the round
 *                log that feeds it — the file this process
 *                recorded, else the copy the server sends
 *                over the game socket, else the copy
 *                WinBolo.net holds under the round's key —
 *                the optional crop frame drawn over the
 *                picture, and the render path that blits
 *                the viewer's visible slice and hands
 *                wheel, pinch and drag back to it. Also
 *                the "Spawn in log viewer" button, which
 *                starts the separate Log Viewer program on
 *                a copy of the round's log.
 *********************************************************/

#include <cstdio>   /* snprintf — the seek slider's elapsed/total label */
#include <cstdlib>  /* malloc / free — the round-log blob the viewer takes over */
#include <cstring>  /* strncmp — the fetch's round-key comparison */
#include <cmath>    /* floorf — whole source pixels in the blitted slice */
#include <atomic>   /* std::atomic — the fetch's byte counters and done flag */
#include <thread>   /* std::thread — the curl transport's download worker */

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"  /* IM_PI, ImGui::SetKeyOwner — the buffering ring and the wheel capture */
/* BOLO_LOBBY_REEL / BOLO_REEL_WBN_FETCH[_CURL] / BOLO_RECAP_CLIP_GIF; LobbyReelState
 * and lobbyReel; the lvEmbed* entry points and the non-curl wbRoundLogFetch*
 * transport; lobbyIcons / lobbyLoadStatusIconsOnce; the clip export's entry
 * points; and through imgui_dialog_utils.h imguiHelpTooltip and
 * imguiPush/PopNearestSampling. */
#include "lobby_internal.h"
#include "lobby_post_game_coach.h"   /* the coach is fed the bytes the reel opens */
#include "../../../../common/debug_switches.h"  /* WINBOLO_DEBUG_RECAP_LOG */
#if BOLO_RECAP_CLIP_GIF
/* The recording mode controls the Log Viewer draws too: the camera toggle,
 * the Preview and Save buttons, Cancel, the length field, the zoomed
 * timeline, the span's tint and the crop frame. */
#include "../clip_gif_controls.h"
#endif
#include "../../wb_theme.h"  /* g_theme / wbThemeColor — the spawn failure line */
extern "C" {
#include "../../logviewer_spawn.h"  /* lvSpawnViewerCandidates / lvSpawnCopyName / lvSpawnIsCopyName / lvSpawnArgs */
#include "client_sim.h"   /* ClientSim / ClientLobbySlot, the round-log getters and CLIENT_ROUND_LOG_*; RoundStatsSummary + ROUND_STATS_LOGKEY_LEN */
#include "client_net.h"   /* clientSimNetSendRoundLogRequest — the ask that starts a transfer */
#include "../../sdl3draw.h"      /* sdl3DrawGetWindow / sdl3DrawGetRenderer — what the viewer draws into */
#include "../../view3d_switch.h" /* sdl3ImguiView3dSwitch — the view button changes the 3D View setting */
#include "../../macos_pinch.h"   /* macOSPinchZoomConsume — trackpad pinch over the reel */
#include "../../../lang.h"       /* langGetText / langGetTextFmt / MessageArgs / STR_DLGLOBBY_REEL_* / STR_LV_* */
#include "../../../gamefront.h"  /* gameFrontHasLocalServer — only a round this process recorded plays from file */
#include "../../../../logviewer/game_view3d.h"  /* lv_view3dReelFrame — the reel as a 3D scene */
#include "../../scene3d/scene3d_view.h"         /* scene3dViewLabels — the names over that scene */
#include "../../view3d_detail.h"                /* gameFrontView3dDetailInEffect — the game's quality for the reel */
#include "../../../../logviewer/lv_controls_layout.h"  /* LvFineDrag / lvFineDragStep — Shift and a drag of the seek bar; lvPlayToggle */
#include "../../../../common/wb_log.h"  /* WB_LOG_INFO / WB_LOG_CAT_GUI — the transfer trace */
#include "../../../../server/server_dedicated_log.h"  /* serverDedicatedLogLastRoundFile — the last completed round's .wbv */
#include "../../../../bolo/public/wire_limits.h"      /* ROUND_LOG_MAX_BYTES — ceiling on the WinBolo.net download */
#include "../../../../winbolonet/http.h"              /* httpCreate / WbnProgressFn / wbn_api_download_to_memory_progress */
#include "../../../../winbolonet/winbolonet_core.h"   /* winbolonetKeyIsValid — the key is pasted into a request path */
}

#if BOLO_LOBBY_REEL
/* ── Embedded replay reel ─────────────────────────────────────────
 * The log viewer decodes on its own timer threads and paints the round
 * into an SDL render target; the recap blits the visible slice of that
 * target as an image and feeds wheel/drag input back. The viewer owns a
 * process-wide decoder singleton, so the reel is torn down whenever the
 * recap stops drawing it or the summary clears. */

static LobbyReelState s_reel = {};

/* Set while the Post-Game Coach's popup draws the reel: the picture, play, the view
 * buttons and the seek bar, without the GIF and Log Viewer buttons, whose
 * windows belong to the recap under the popup. */
static bool s_reelPlain = false;

/* Core reads what is playing, recap the slack the reel hands back, clipgif
 * the crop frame and the last blitted slice. */
LobbyReelState *lobbyReel(void) {
    return &s_reel;
}


/* A backward scrub cannot continue the decode — it has to restore the round's
 * snapshot and replay from there — so only the newest one in a burst is paid
 * for. Forward scrubs are incremental and run every frame. */
#define RECAP_SCRUB_BACK_MS 90

/* Shift and a drag of the seek bar: one tick of the round for each
 * LV_CONTROLS_FINE_DRAG_PX_PER_TICK pixels, measured from an anchor so the
 * handle does not first jump to the mouse; Shift let go goes on at the bar's
 * own rate. The same steps as the Log Viewer's bar (lvFineDragStep). While a
 * drag is measured ImGui only draws the slider and the value comes from
 * here. */
static LvFineDrag s_reelFineDrag = { false, false, 0, 0.0f, 0 };
/* The pixels the seek bar's handle moves over, from the last frame the bar
 * was drawn. */
static float s_reelSeekUsablePx = 0.0f;

/* Before the seek slider is drawn: sets or moves the anchor, and puts the
 * value the drag gives in s_reel.seekRatio. curMs and totalMs are the
 * presented window's. True when the slider is to be drawn read-only in this
 * frame. */
static bool lobbyReelFineDragUpdate(ImGuiID seekId, uint32_t curMs,
                                    uint32_t totalMs) {
    const ImGuiIO &io = ImGui::GetIO();
    const ImGuiContext &g = *ImGui::GetCurrentContext();
    if (totalMs == 0) {
        s_reelFineDrag.on = false;
        return false;
    }
    if (ImGui::GetActiveID() != seekId) {
        s_reelFineDrag.on = false;
        /* A press on the bar with Shift down starts a fine drag: it must not
         * first put the handle where the press was. Ctrl and a press is the
         * slider's text box, left alone. */
        return io.KeyShift && !io.KeyCtrl;
    }
    if (g.ActiveIdSource != ImGuiInputSource_Mouse ||
        ImGui::TempInputIsActive(seekId)) {
        s_reelFineDrag.on = false;
        return false;
    }
    if (io.MouseDown[0]) {
        /* The reel is where the handle is: no seek is owed. */
        const bool atReel =
            s_reel.seeking && s_reel.seekRatio == s_reel.seekApplied;
        uint32_t handleMs = curMs;
        if (s_reel.seeking) {
            handleMs = (uint32_t)(s_reel.seekRatio * (float)totalMs);
        }
        if (handleMs > totalMs) handleMs = totalMs;
        bool anchored = false;
        if (lvFineDragStep(&s_reelFineDrag, io.KeyShift, io.MousePos.x,
                           handleMs, 0u, totalMs, s_reelSeekUsablePx,
                           &anchored)) {
            s_reel.seekRatio =
                (float)s_reelFineDrag.targetMs / (float)totalMs;
            if (anchored && atReel) {
                /* The same time written as another fraction: still no seek
                 * owed, or the scrub would go back to where it is. */
                s_reel.seekApplied = s_reel.seekRatio;
            }
        }
    }
    /* On the frame the button is let go the value stays what it was. */
    return s_reelFineDrag.on;
}

/* The seek the scrub owes: the exact time while the drag is measured from an
 * anchor, else the slider's fraction. */
static void lobbyReelSeekApply(void) {
    if (s_reelFineDrag.on) {
        lvEmbedSeekToTime(s_reelFineDrag.targetMs);
    } else {
        lvEmbedSeekRatio(s_reel.seekRatio);
    }
}

#if BOLO_REEL_WBN_FETCH
/* Where a round shared through WinBolo.net comes from. A host registered with
 * WinBolo.net uploads its log there rather than serving it over the game
 * connection, so a client that joined fetches the same bytes over HTTP using
 * the key the round summary carries. The upload lands a few seconds after the
 * recap opens, so the first GET is expected to miss a round that is about to
 * exist; a bounded ladder covers that lag without becoming a request a frame.
 *
 * Under the curl transport the worker writes buf/len/status and then releases
 * s_reelWbn.done; the render thread reads those three only after acquiring it,
 * which is the whole hand-off — one producer, one consumer, no mutex. Every
 * other field here is the render thread's own, s_reelWbn.running included, so
 * the guards that decide whether to start another attempt never read a field a
 * worker is writing. The fetch transport has no second thread at all and fills
 * the same three fields from its poll. */
static const int    REEL_WBN_RETRY_MAX = 12;
static const Uint64 REEL_WBN_RETRY_MS  = 5000;

typedef struct LobbyReelWbnFetch {
    char                   key[ROUND_STATS_LOGKEY_LEN] = "";
#if BOLO_REEL_WBN_FETCH_CURL
    /* The worker and the two fields that coordinate with it. Nothing outside
     * the curl transport has a second thread to coordinate with. */
    std::thread            thread;
    std::atomic<bool>      done{false};
    volatile int           cancel = 0;
#endif
    /* What the transfer has moved, for the reading below. Curl fills both from
     * its worker as bytes arrive; fetch resolves the whole body at once and
     * leaves them at zero, which that reading already treats as "nothing to
     * report yet". */
    std::atomic<long long> bytesNow{0};
    std::atomic<long long> bytesTotal{0};
    bool                   running   = false;
    uint8_t               *buf       = nullptr;
    size_t                 len       = 0;
    int                    status    = 0;
    int                    attempts  = 0;
    Uint64                 retryAtMs = 0;
} LobbyReelWbnFetch;

/* Cleared a field at a time by lobbyReelWbnAbort and never as a whole: the
 * worker handle and the two counters are not assignable, and the thread has to
 * be cancelled and joined before any of the rest may be touched. */
static LobbyReelWbnFetch s_reelWbn;

/* Stop whatever is in flight and forget the round it belonged to. The curl
 * worker is joined and never detached: it writes into the fields above, and a
 * lobby that has gone away leaves nothing for it to write into. Cancelling
 * first is what keeps the join short, since curl polls the flag as bytes
 * arrive. The fetch transport aborts its request and drops the slot its reply
 * would have landed in, which is the same thing without the join. */
static void lobbyReelWbnAbort(void) {
#if BOLO_REEL_WBN_FETCH_CURL
    s_reelWbn.cancel = 1;
    if (s_reelWbn.thread.joinable()) s_reelWbn.thread.join();
#else
    wbRoundLogFetchCancel();
#endif
    free(s_reelWbn.buf);
    s_reelWbn.buf       = nullptr;
    s_reelWbn.len       = 0;
    s_reelWbn.status    = 0;
    s_reelWbn.running   = false;
    s_reelWbn.attempts  = 0;
    s_reelWbn.retryAtMs = 0;
    s_reelWbn.key[0]    = '\0';
    s_reelWbn.bytesNow.store(0, std::memory_order_relaxed);
    s_reelWbn.bytesTotal.store(0, std::memory_order_relaxed);
#if BOLO_REEL_WBN_FETCH_CURL
    s_reelWbn.done.store(false, std::memory_order_relaxed);
    s_reelWbn.cancel = 0;
#endif
}

/* Spend one rung of the ladder, if one is due. Everything that would make a
 * fetch pointless is a guard rather than a condition at the call site, so the
 * caller can ask every frame. */
static void lobbyReelWbnKick(void) {
    if (s_reelWbn.running || s_reelWbn.buf) return;
    if (s_reelWbn.key[0] == '\0') return;
    /* The key is pasted into the request path below, so it never goes out
     * unless it is the 32-hex shape WBN issues. The codec already drops a
     * malformed one off the wire; this is the backstop on the path itself,
     * the same one wbn_comments_fetch_start applies to its own. */
    if (!winbolonetKeyIsValid(s_reelWbn.key)) return;
    /* The load below gets one attempt per summary; once it has spent it there
     * is nothing left to play another copy of the same round. */
    if (s_reel.tried) return;
    if (s_reelWbn.attempts >= REEL_WBN_RETRY_MAX) return;
    if (SDL_GetTicks() < s_reelWbn.retryAtMs) return;
#if BOLO_REEL_WBN_FETCH_CURL
    /* A worker that finished without the poll below seeing it still owns a
     * thread handle; std::thread destructs hard on a joinable one. */
    if (s_reelWbn.thread.joinable()) s_reelWbn.thread.join();

    /* The one WinBolo.net entry point that does not bring HTTP up on its own:
     * it fails outright when nothing has called httpCreate, where the GET and
     * POST paths create lazily. Reentrant, so the browser's own create/destroy
     * pair is unaffected. Once a round is enough. */
    if (s_reelWbn.attempts == 0) httpCreate();
#endif

    char keyCopy[ROUND_STATS_LOGKEY_LEN];
    SDL_strlcpy(keyCopy, s_reelWbn.key, sizeof(keyCopy));

#if BOLO_REEL_WBN_FETCH_CURL
    /* Curl's byte sink, running on the worker. Non-capturing so it converts to
     * the C function pointer, and it keeps the last total it was given, since
     * curl reports zero until it has read a Content-Length. */
    WbnProgressFn progressFn = [](void *user, int64_t now, int64_t total) {
        (void)user;
        s_reelWbn.bytesNow.store((long long)now, std::memory_order_relaxed);
        if (total > 0) {
            s_reelWbn.bytesTotal.store((long long)total, std::memory_order_relaxed);
        }
    };
#endif

    s_reelWbn.attempts++;
    s_reelWbn.running = true;
    s_reelWbn.status  = 0;
#if BOLO_REEL_WBN_FETCH_CURL
    s_reelWbn.done.store(false, std::memory_order_relaxed);
#endif
    s_reelWbn.bytesNow.store(0, std::memory_order_relaxed);
    s_reelWbn.bytesTotal.store(0, std::memory_order_relaxed);
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "[REEL] winbolo.net round log attempt %d/%d, key prefix '%.6s'",
                s_reelWbn.attempts, REEL_WBN_RETRY_MAX, keyCopy);

#if !BOLO_REEL_WBN_FETCH_CURL
    /* Returns at once; the reply lands in the page and the poll below takes it
     * on a later frame. The ceiling is applied there, where the bytes are. */
    wbRoundLogFetchStart(keyCopy);
#else
    s_reelWbn.thread = std::thread([keyCopy, progressFn]() {
        char path[128];
        SDL_snprintf(path, sizeof(path), "logs/%s/download", keyCopy);
        uint8_t *data = nullptr;
        size_t   size = 0;
        /* Held to the same ceiling the server-served path enforces on its own
         * transfer. Without it this is the one way into the reel that a round
         * log of any size at all can come through, and the recap opens and
         * fetches on its own between rounds. */
        int status = wbn_api_download_to_memory_progress(path, &data, &size,
                                                         ROUND_LOG_MAX_BYTES,
                                                         progressFn, nullptr,
                                                         &s_reelWbn.cancel);
        if (status != 200 || size == 0) {
            free(data);
            data = nullptr;
            size = 0;
        }
        s_reelWbn.buf    = data;
        s_reelWbn.len    = size;
        s_reelWbn.status = status;
        /* Last, and releasing: the three writes above are published by it. */
        s_reelWbn.done.store(true, std::memory_order_release);
    });
#endif
}

/* Collect a finished attempt. A 200 leaves its bytes standing for the load
 * below to take; anything else arms the next rung. */
static void lobbyReelWbnPoll(void) {
#if BOLO_REEL_WBN_FETCH_CURL
    if (!s_reelWbn.done.load(std::memory_order_acquire)) return;
    if (s_reelWbn.thread.joinable()) s_reelWbn.thread.join();
    s_reelWbn.done.store(false, std::memory_order_relaxed);
#else
    /* Still in flight reads as 0; any other answer settles the attempt, and
     * brings the bytes with it when there are any to bring. */
    uint8_t *fetched = nullptr;
    int      fetchedLen = 0;
    int      fetchedStatus = wbRoundLogFetchPoll(&fetched, &fetchedLen);
    if (fetchedStatus == 0) return;
    s_reelWbn.buf    = fetched;
    s_reelWbn.len    = (fetched != nullptr) ? (size_t)fetchedLen : 0;
    s_reelWbn.status = fetchedStatus;
#endif
    s_reelWbn.running = false;

    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "[REEL] winbolo.net round log attempt %d done: status %d, "
                "%zu bytes",
                s_reelWbn.attempts, s_reelWbn.status, s_reelWbn.len);
    if (s_reelWbn.buf) return;

    s_reelWbn.len       = 0;
    s_reelWbn.retryAtMs = SDL_GetTicks() + REEL_WBN_RETRY_MS;
    if (s_reelWbn.attempts >= REEL_WBN_RETRY_MAX) {
        WB_LOG_INFO(WB_LOG_CAT_GUI,
                    "[REEL] winbolo.net round log gave up after %d attempts",
                    s_reelWbn.attempts);
    }
}
#endif /* BOLO_REEL_WBN_FETCH */

#if BOLO_RECAP_CLIP_GIF
/* Defined with the clip export below, which needs the reel's own state. */
void lobbyClipGifReset(void);
#endif

/* Keeps the id of the replay bytes the reel is about to open, so the GIFs
 * made from it can name their game. Before lvEmbedBegin, which owns the
 * bytes from the call on and can free them. */
static void lobbyReelNoteGame(const void *buf, size_t len) {
#if BOLO_RECAP_CLIP_GIF
    clipGifGameIdFromBytes(buf, len, s_reel.gameId, sizeof(s_reel.gameId));
#else
    (void)buf;
    (void)len;
#endif
}

void lobbyReelEnd(void) {
#if BOLO_RECAP_CLIP_GIF
    /* An export in flight is holding encoder allocations and a playback
     * position to put back, and the reel it was reading is about to go. What
     * the capture held goes back to its declared values with it. */
    lobbyClipGifReset();
#endif
#if BOLO_REEL_WBN_FETCH
    /* And a WinBolo.net fetch is a thread writing into state this is about to
     * zero, so it is cancelled and joined here too. */
    lobbyReelWbnAbort();
#endif
    /* The viewer owns a process-wide decoder singleton, so it is torn down
     * before the state that says a reel is up is overwritten. */
    if (s_reel.active) {
        lvEmbedEnd();
    }
    /* The Post-Game Coach is worked out from this round's recording and goes with it. */
    lobbyCoachReset();
    /* The picture the 3D reel fades through is made again when next wanted. */
    lobbyReelDropFade();
#if BOLO_REEL_SPAWN_VIEWER
    /* The log copy the spawn button writes out is this round's, not the next. */
    SDL_free(s_reel.spawnBytes);
#endif
    /* Everything else goes back to its declared value in one write. The next
     * summary asks for its own round's log and reports nothing about a
     * transfer until it has one, and a crop frame belongs to the clip it was
     * drawn for rather than to the session. */
    s_reel = LobbyReelState{};
}

/* Trace the transfer as it moves, so winbolo.log tells a slow download apart
 * from a stalled one and both apart from a refusal — the recap draws nothing
 * about it yet. Ten-percent steps while bytes arrive keep a 4 MB transfer to a
 * handful of lines. */
static void lobbyReelLogTransfer(int state, uint8_t percent) {
    const int step = (state == CLIENT_ROUND_LOG_DOWNLOADING) ? percent / 10 : -1;
    if (state == s_reel.logStateSeen && step == s_reel.logStepSeen) return;
    s_reel.logStateSeen = state;
    s_reel.logStepSeen  = step;
    switch (state) {
        case CLIENT_ROUND_LOG_WAITING:
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "[REEL] round log requested, no bytes yet");
            break;
        case CLIENT_ROUND_LOG_DOWNLOADING:
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "[REEL] round log downloading %u%%", (unsigned)percent);
            break;
        case CLIENT_ROUND_LOG_READY:
            WB_LOG_INFO(WB_LOG_CAT_GUI, "[REEL] round log ready to play");
            break;
        case CLIENT_ROUND_LOG_UNAVAILABLE_DISABLED:
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "[REEL] round log unavailable: server does not serve logs");
            break;
        case CLIENT_ROUND_LOG_UNAVAILABLE_NONE:
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "[REEL] round log unavailable: server has no completed round");
            break;
        case CLIENT_ROUND_LOG_UNAVAILABLE_TOO_LARGE:
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "[REEL] round log unavailable: over the transfer cap");
            break;
        default:
            /* Idle: nothing asked for, or the viewer has taken the blob. */
            break;
    }
}

/* Give back a downloaded round that nothing is going to play. A blob belongs
 * to the round its recap described, and the transport holds a completed one
 * until it is taken — so once the summary is gone (the countdown clears it)
 * the bytes are stale and the next round must fetch its own. Kept apart from
 * lobbyReelEnd, which also runs at the end of a lobby session with no
 * ClientSim in reach. */
void lobbyReelDropRoundLog(ClientSim *cs) {
    if (clientSimGetRoundLogState(cs) != CLIENT_ROUND_LOG_READY) return;
    size_t len = 0;
    uint8_t *buf = clientSimTakeRoundLog(cs, &len);
    free(buf);
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "[REEL] dropped round log (%zu bytes), its recap is gone", len);
}

/* Say where the round log has got to, centred in the space the reel would have
 * filled, so a recap with nothing to play yet reads as waiting or refused
 * rather than as a blank rectangle.
 *
 * Waiting and each of the three refusals get an icon and a line of their own —
 * the refusals are worded apart because they tell a player different things:
 * one is the host's choice, one is a round the server never finished, one is a
 * round too long to send. A transfer in flight gets a ring struck from the
 * percent the transport reports, which is a real fraction of the bytes and not
 * an animation, so a stalled download looks stalled.
 *
 * Reports only: the state is whatever the caller read off the transport this
 * frame, and nothing here times anything out, retries, or moves the transfer
 * along. */
static void lobbyRenderReelStatus(int state, uint8_t percent, ImVec2 rect,
                                  float s) {
    /* The recap can be the first thing on screen in the controller layout's
     * Last round tab, where the player list that usually brings the status
     * icons up is not drawn. The load is idempotent, so asking again is free. */
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    if (renderer) lobbyLoadStatusIconsOnce(renderer, s);

    const char  *msg = nullptr;
    SDL_Texture *ico = nullptr;
    char msgBuf[128];

    switch (state) {
        case CLIENT_ROUND_LOG_WAITING:
            ico = lobbyIcons()->info;
            msg = langGetText(STR_DLGLOBBY_REEL_WAITING);
            break;
        case CLIENT_ROUND_LOG_DOWNLOADING: {
            /* Copied out rather than held: langGetTextFmt returns a pointer
             * into a short ring of buffers that later calls reuse. */
            MessageArgs args = {};
            args.number = (int)percent;
            SDL_snprintf(msgBuf, sizeof(msgBuf), "%s",
                         langGetTextFmt(STR_DLGLOBBY_REEL_DOWNLOADING, &args));
            msg = msgBuf;
            break;
        }
        case CLIENT_ROUND_LOG_UNAVAILABLE_DISABLED:
            ico = lobbyIcons()->error;
            msg = langGetText(STR_DLGLOBBY_REEL_DISABLED);
            break;
        case CLIENT_ROUND_LOG_UNAVAILABLE_NONE:
            ico = lobbyIcons()->error;
            msg = langGetText(STR_DLGLOBBY_REEL_NONE);
            break;
        case CLIENT_ROUND_LOG_UNAVAILABLE_TOO_LARGE:
            ico = lobbyIcons()->error;
            msg = langGetText(STR_DLGLOBBY_REEL_TOO_LARGE);
            break;
        default:
            /* Idle: nothing was asked for on this connection, or the viewer has
             * already taken the bytes and a load is on its way. Neither is
             * something to tell the player about, and drawing nothing at all
             * leaves the recap the layout it had before there was a transfer to
             * describe. */
            return;
    }

    const ImGuiStyle &style = ImGui::GetStyle();
    const bool   ring     = (state == CLIENT_ROUND_LOG_DOWNLOADING);
    const float  ringR    = 22.0f * s;
    const float  iconSize = 18.0f * s;
    const float  gapX     = style.ItemSpacing.x;
    const float  gapY     = style.ItemSpacing.y;
    const ImVec2 textSz   = ImGui::CalcTextSize(msg);
    /* Icon and message share one row; the ring, when there is one, sits above
     * it and the pair is centred in the area as a block. */
    const float rowH   = (ico && iconSize > textSz.y) ? iconSize : textSz.y;
    const float rowW   = textSz.x + (ico ? iconSize + gapX : 0.0f);
    const float blockH = rowH + (ring ? ringR * 2.0f + gapY : 0.0f);

    /* A round still on its way holds the reel's whole rect, so the scoreboard
     * does not shuffle down the moment the reel appears in that same space. A
     * refusal never becomes a reel, so it keeps only the band its own line
     * needs and leaves the rest of the panel to the rows below. */
    const bool holdRect = (state == CLIENT_ROUND_LOG_WAITING || ring);
    ImVec2     area(rect.x, holdRect ? rect.y : blockH + gapY * 2.0f);
    if (area.y > rect.y) area.y = rect.y;

    ImDrawList  *dl = ImGui::GetWindowDrawList();
    const ImVec2 pmin = ImGui::GetCursorScreenPos();
    const ImVec2 pmax(pmin.x + area.x, pmin.y + area.y);

    /* Nothing may leave that area — a long translation is cut off rather than
     * written across the rows underneath. */
    dl->PushClipRect(pmin, pmax, true);
    dl->AddRectFilled(pmin, pmax, ImGui::GetColorU32(ImGuiCol_FrameBg),
                      style.FrameRounding);

    const float cx  = pmin.x + area.x * 0.5f;
    const float top = pmin.y + (area.y - blockH) * 0.5f;

    if (ring) {
        /* Struck clockwise from 12 o'clock on a full-circle track, the shape
         * the vote ring already uses. */
        const ImVec2 centre(cx, top + ringR);
        dl->AddCircle(centre, ringR, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                      36, 3.0f * s);
        const float frac = ((percent > 100) ? 100.0f : (float)percent) / 100.0f;
        if (frac > 0.0f) {
            const float a0 = -IM_PI * 0.5f;
            dl->PathArcTo(centre, ringR, a0, a0 + frac * IM_PI * 2.0f, 36);
            dl->PathStroke(ImGui::GetColorU32(ImGuiCol_PlotHistogram),
                           3.5f * s);
        }
    }

    const float rowY = top + blockH - rowH;
    float       x    = cx - rowW * 0.5f;
    if (ico) {
        const ImVec2 iconMin(x, rowY + (rowH - iconSize) * 0.5f);
        dl->AddImage((ImTextureID)ico, iconMin,
                     ImVec2(iconMin.x + iconSize, iconMin.y + iconSize));
        x += iconSize + gapX;
    }
    dl->AddText(ImVec2(x, rowY + (rowH - textSz.y) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), msg);
    dl->PopClipRect();

    /* Spend what was drawn into, so the rows below start under it and the
     * height the recap feeds back has somewhere to land instead of climbing. */
    ImGui::Dummy(area);
}

/* Reel height: a share of whatever vertical room the container has left, plus
 * the room the rest of the recap turned out not to need, floored so it stays
 * watchable in a short controller tab and capped as a share of the container
 * so the transport row underneath is never pushed off. The share is the term
 * that decides the size in practice: the slack only ever hands over room the
 * rest of the recap genuinely left, which in a panel the scoreboard already
 * overflows is none. The floor is in unscaled pixels; the cap is a fraction,
 * because a tall panel is exactly the case the slack exists to fill. Taken
 * from the content region rather than the window so the same numbers serve
 * both containers. */
static const float REEL_HEIGHT_FRAC     = 0.60f;
static const float REEL_HEIGHT_MIN      = 180.0f;
static const float REEL_HEIGHT_MAX_FRAC = 0.85f;

/* Defined down with the chat input's state, which is declared after this. */
void lobbyChatInputAppendTime(uint32_t curMs);

#if BOLO_RECAP_CLIP_GIF
/* Whether an export is running. The crop frame reads it to hold still: the
 * rect is fixed once at msf_gif_begin and every frame of the GIF is that size,
 * so letting it be dragged mid-capture would show a box the recording is not
 * following. */
bool lobbyClipGifActive(void);

/* Whether the GIF controls are drawn this frame: in recording mode, and while
 * a capture runs, so the controls of a GIF being made stay until it ends. */
static bool lobbyReelGifToolsShown(void) {
    if (s_reelPlain) return false;
    return clipGifToolsShown(s_reel.clip.on, lobbyClipGifActive());
}

#endif

/* The tank names over the reel's image. They are not in the texture, which is
 * pixel art the Image scales, so they are rasterized at the size they
 * appear and drawn here instead: the game's look, grey over a black shadow
 * offset about one glyph pixel. srcX/srcY and zoom are the slice the Image
 * drew and its scale. Rasterized at the framebuffer's density and drawn back
 * down by it, so a high-density display gets sharp glyphs too. */
static void lobbyReelDrawTankLabels(ImVec2 imgMin, ImVec2 imgSize,
                                    int srcX, int srcY, float zoom) {
    float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    if (fb <= 0.0f) fb = 1.0f;
    int n = lvEmbedTankLabelCount(zoom * fb);
    if (n <= 0) return;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(imgMin, ImVec2(imgMin.x + imgSize.x, imgMin.y + imgSize.y), true);
    for (int i = 0; i < n; i++) {
        void *tex = NULL;
        int tx = 0, ty = 0, tw = 0, th = 0;
        if (!lvEmbedTankLabel(i, &tex, &tx, &ty, &tw, &th) || tex == NULL) continue;
        float w = (float)tw / fb;
        float h = (float)th / fb;
        float x = floorf(imgMin.x + (float)(tx - srcX) * zoom);
        float y = floorf(imgMin.y + (float)(ty - srcY) * zoom);
        float off = floorf(h / 13.0f);
        if (off < 1.0f) off = 1.0f;
        dl->AddImage((ImTextureID)tex, ImVec2(x + off, y + off),
                     ImVec2(x + off + w, y + off + h), ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(0, 0, 0, 255));
        dl->AddImage((ImTextureID)tex, ImVec2(x, y), ImVec2(x + w, y + h),
                     ImVec2(0, 0), ImVec2(1, 1), IM_COL32(200, 200, 200, 255));
    }
    dl->PopClipRect();
}

/* Whether the reel can be drawn in 3D here. The game's own check of whether a
 * view can be made on this device is made once; the reel draws on the same
 * device and goes by it. */
static bool lobbyReelCan3d(void) {
    /* With the setting off nothing is made to find out: the view is made,
       behind the loading screen, when the switch turns it on. */
    return lv_view3dAvailable() &&
           (gameFrontView3d ? sdl3DrawScene3dAvailable()
                            : sdl3DrawScene3dMayBeAvailable());
}

/* The game's own 3D View setting decides, read every frame, so the view
 * key and the reel's button change the picture at once (lobby_reel_view.h). */
static bool lobbyReelWants3d(void) {
    return lobbyReelViewShown(gameFrontView3d, lobbyReelCan3d()) ==
           LOBBY_REEL_VIEW_3D;
}

/* The reel as a 3D scene, when the 3D view is the one shown and the renderer
 * can draw it: the picture at the rect's size in the rect's place, or NULL
 * to have the 2D reel drawn. The live spectator feed stays 2D. Going to 2D
 * and back keeps the camera where it was, the reel's own or the player's. */
static SDL_Texture *lobbyReelScene3d(ImVec2 rect, bool wanted) {
    const bool reelCamera = lv_view3dCameraMode() == LV_VIEW3D_CAMERA_REEL ||
                            lv_view3dReelTaken();
    if (!wanted || !lobbyReelWants3d()) {
        if (lv_view3dIsOn() && reelCamera) {
            lv_view3dSetOn(false);
        }
        return NULL;
    }
    if (!lv_view3dIsOn() || !reelCamera) {
        lv_view3dSetOn(true);
        if (!reelCamera) {
            lv_view3dSetCameraMode(LV_VIEW3D_CAMERA_REEL);
            lv_view3dSetZoom(1.0f);
        }
    }
    {
        /* The game's quality, Custom's values too. */
        Scene3dDetail detail;
        gameFrontView3dDetailInEffect(&detail);
        lv_view3dSetQuality(gameFrontView3dQuality < VIEW3D_QUALITY_CUSTOM
                                ? gameFrontView3dQuality
                                : SCENE3D_VIEW_QUALITY_HIGH);
        lv_view3dSetDetail(&detail);
    }
    lv_view3dSetBaseBeams(gameFrontView3dHudBaseBeams);
    lv_view3dSetWind(gameFrontView3dWind);
    float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    if (fb <= 0.0f) fb = 1.0f;
    /* Zoomed out past the furthest, the 2D reel takes over (scene3d's
     * change to the 2D map): once it is the whole picture the scene is not
     * drawn, and the 2D reel is. */
    lv_view3dSetPixelScale(fb);
    lv_view3dHandoverFrame((float)(int)(rect.x * fb), (float)(int)(rect.y * fb));
    if (!lv_view3dSceneShown()) {
        return NULL;
    }
    return lv_view3dReelFrame((int)(rect.x * fb), (int)(rect.y * fb));
}

/* A frame of the fade from the 3D reel to the 2D one or back: the 2D slice
 * the 2D reel would show, drawn as it would be into a picture the size of
 * the scene's, and the scene over it by its share. NULL when the picture
 * cannot be made, and the scene is shown alone. */
static SDL_Texture  *s_reelFadeTex = NULL;
static SDL_Renderer *s_reelFadeRenderer = NULL;  /* the renderer that made it */
static int           s_reelFadeW = 0, s_reelFadeH = 0;

/* Lets go of the fade picture. Destroyed only while the renderer that made it
 * is still the window's: once that renderer has gone, SDL has freed the
 * picture with it, and the pointer is just forgotten. */
void lobbyReelDropFade(void) {
    if (s_reelFadeTex != NULL && s_reelFadeRenderer != NULL &&
        s_reelFadeRenderer == sdl3DrawGetRenderer()) {
        SDL_DestroyTexture(s_reelFadeTex);
    }
    s_reelFadeTex = NULL;
    s_reelFadeRenderer = NULL;
    s_reelFadeW = 0;
    s_reelFadeH = 0;
}

static SDL_Texture *lobbyReelFadeFrame(SDL_Texture *scene, void *tex, int srcX,
                                       int srcY, int srcW, int srcH,
                                       ImVec2 rect) {
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    if (fb <= 0.0f) fb = 1.0f;
    const int w = (int)(rect.x * fb), h = (int)(rect.y * fb);
    if (renderer == NULL || tex == NULL || w < 1 || h < 1) return NULL;
    if (s_reelFadeTex == NULL || s_reelFadeRenderer != renderer ||
        s_reelFadeW != w || s_reelFadeH != h) {
        lobbyReelDropFade();
        s_reelFadeTex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                          SDL_TEXTUREACCESS_TARGET, w, h);
        if (s_reelFadeTex == NULL) return NULL;
        s_reelFadeRenderer = renderer;
        s_reelFadeW = w;
        s_reelFadeH = h;
    }
    SDL_Texture *before = SDL_GetRenderTarget(renderer);
    if (!SDL_SetRenderTarget(renderer, s_reelFadeTex)) return NULL;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    /* The slice as the 2D reel draws it: from the sub-square pan, each
     * source pixel zoom points across. */
    const float zoom = lvEmbedGetZoomLevel() > 0.0f ? lvEmbedGetZoomLevel() : 1.0f;
    int visW = (int)floorf(rect.x / zoom), visH = (int)floorf(rect.y / zoom);
    if (visW > srcW) visW = srcW;
    if (visH > srcH) visH = srcH;
    SDL_FRect from = { (float)srcX, (float)srcY, (float)visW, (float)visH };
    SDL_FRect to = { 0.0f, 0.0f, (float)visW * zoom * fb, (float)visH * zoom * fb };
    SDL_Texture *map = (SDL_Texture *)tex;
    SDL_ScaleMode mode = SDL_SCALEMODE_LINEAR;
    SDL_GetTextureScaleMode(map, &mode);
    SDL_SetTextureScaleMode(map, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(map, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(renderer, map, &from, &to);
    SDL_SetTextureScaleMode(map, mode);
    SDL_FRect all = { 0.0f, 0.0f, (float)w, (float)h };
    scene3dViewCrossFade(renderer, scene, &all, 1.0f - lv_view3dMapShare());
    SDL_SetRenderTarget(renderer, before);
    return s_reelFadeTex;
}

/* The names over the 3D reel, laid out by the view, with a thin line back to
 * its tank from one the layout moved. */
static void lobbyReelDrawScene3dLabels(ImVec2 imgMin, ImVec2 imgSize) {
    Scene3dView *view = lv_view3dView();
    if (view == NULL) return;
    float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    if (fb <= 0.0f) fb = 1.0f;
    const ImVec2 sample = ImGui::CalcTextSize("Mn0e");
    scene3dViewSetLabelMetrics(view, sample.x * 0.25f * fb, sample.y * fb);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(imgMin, ImVec2(imgMin.x + imgSize.x, imgMin.y + imgSize.y), true);
    int count = scene3dViewLabelCount(view);
    const Scene3dViewLabel *labels = scene3dViewLabels(view);
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        if (l->kind != SCENE3D_LABEL_TANK || !l->moved) continue;
        ImVec2 a(imgMin.x + l->lineX0 / fb, imgMin.y + l->lineY0 / fb);
        ImVec2 b(imgMin.x + l->lineX1 / fb, imgMin.y + l->lineY1 / fb);
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 150), 2.5f,
                    ImDrawFlags_StrokeLegacy);
        dl->AddLine(a, b, IM_COL32(230, 230, 230, 200), 1.0f,
                    ImDrawFlags_StrokeLegacy);
    }
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        if (l->kind != SCENE3D_LABEL_TANK) continue;
        ImVec2 size = ImGui::CalcTextSize(l->text);
        ImVec2 pos(floorf(imgMin.x + l->x / fb - size.x * 0.5f),
                   floorf(imgMin.y + l->y / fb - size.y * 0.5f));
        dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 255), l->text);
        dl->AddText(pos, IM_COL32(230, 230, 230, 255), l->text);
    }
    dl->PopClipRect();
}

/* One zoom step per notch of travel, from either gesture a trackpad offers.
 *
 * The wheel arrives as whatever SDL had from the device: a mouse notch is a
 * clean 1.0, but a macOS trackpad scrolls with precise deltas, which SDL passes
 * on as fractions and the ImGui backend forwards unscaled. Stepping on every
 * frame that carried anything at all therefore ran the whole 0.5x..4x ladder
 * in the first few frames of a two-finger flick and sat at whichever end it
 * reached, which reads as a reel that will not zoom rather than one that zooms
 * too eagerly. Banking the deltas and spending them a whole notch at a time
 * leaves a mouse feeling exactly as it did and gives the trackpad the same
 * distance-per-step.
 *
 * Pinch is the gesture that never arrived at all: macOS sends magnification as
 * its own NSEvent and SDL does not turn it into a wheel, so the reel — alone
 * among the map views — could not answer the one gesture a laptop user reaches
 * for first. macos_pinch.m has been collecting it all along for the map
 * preview, the map editor and the standalone log viewer; the reel now spends it
 * on the same 0.15 threshold, so a pinch travels the same in all four.
 *
 * Both banks are dropped whenever the reel goes a frame without the cursor:
 * the pinch monitor is process-wide and keeps filling wherever the cursor is
 * (and the reel is not even drawn while the panel's Map tab is up), so a
 * gesture aimed at something else must not arrive here as a jump the moment
 * the reel is hovered again. Continuity is judged on the ImGui frame counter
 * rather than a hovered/not flag, which covers the frames the reel is not
 * drawn at all as well as the ones where the cursor is simply elsewhere. */
#define REEL_WHEEL_STEP 1.0f  /* a mouse notch, the unit the wheel reports in */
#define REEL_PINCH_STEP 0.15f /* magnification per step; matches the map views */

#if defined(__IPHONEOS__) || defined(__ANDROID__)
/* Pinch on iOS, from SDL's own pinch gesture events rather than from
 * input_touch.c's viewport pinch: that one tracks fingers against the game
 * view's rect and is fed only by the game loop, while the reel sits in the
 * lobby's and the log player's ImGui loops, which already pan it through
 * ImGui's touch-driven mouse. Each update's scale less one is banked here,
 * which is the unit macOSPinchZoomConsume reports in, and the zoom input
 * takes it on its next hovered frame. */
static float s_reelTouchPinch = 0.0f;

void lobbyReelPinchEvent(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_PINCH_UPDATE && ev->pinch.scale > 0.0f) {
        s_reelTouchPinch += ev->pinch.scale - 1.0f;
    } else if (ev->type == SDL_EVENT_PINCH_BEGIN) {
        s_reelTouchPinch = 0.0f;
    }
}
#endif

static void lobbyReelZoomInput(bool hovered, ImVec2 imgMin) {
    if (!hovered) {
        return;
    }

    /* Anything banked before a gap belongs to a gesture that has ended. */
    const int frame = ImGui::GetFrameCount();
    const bool continuing = (s_reel.zoomFrame == frame - 1);
    s_reel.zoomFrame = frame;
    if (!continuing) {
        s_reel.wheelAccum = 0.0f;
        s_reel.pinchAccum = 0.0f;
    }

    const ImVec2 mp = ImGui::GetMousePos();
    const int localX = (int)(mp.x - imgMin.x);
    const int localY = (int)(mp.y - imgMin.y);

    float wheel = ImGui::GetIO().MouseWheel;
    if (wheel != 0.0f) {
        /* A reversal is a new gesture, not a continuation of the old one: drop
         * what the other direction had banked so turning around answers on the
         * next notch instead of paying the leftover back first. */
        if ((wheel > 0.0f) != (s_reel.wheelAccum > 0.0f)) {
            s_reel.wheelAccum = 0.0f;
        }
        s_reel.wheelAccum += wheel;
        while (s_reel.wheelAccum >= REEL_WHEEL_STEP) {
            lvEmbedWheel(localX, localY, 1.0f);
            s_reel.wheelAccum -= REEL_WHEEL_STEP;
        }
        while (s_reel.wheelAccum <= -REEL_WHEEL_STEP) {
            lvEmbedWheel(localX, localY, -1.0f);
            s_reel.wheelAccum += REEL_WHEEL_STEP;
        }
    }

    /* Consumed on every hovered frame, gap or not: the accumulator is shared
     * with the other views, so the backlog has to be taken off it either way —
     * what a gap changes is that it is thrown away rather than spent. */
    float pinch = macOSPinchZoomConsume();
#if defined(__IPHONEOS__) || defined(__ANDROID__)
    /* iOS has no trackpad: the two-finger pinch SDL reports, banked by
     * lobbyReelPinchEvent, in the same units. */
    pinch += s_reelTouchPinch;
    s_reelTouchPinch = 0.0f;
#endif
    if (pinch != 0.0f && continuing) {
        s_reel.pinchAccum += pinch;
        while (s_reel.pinchAccum >= REEL_PINCH_STEP) {
            lvEmbedWheel(localX, localY, 1.0f);
            s_reel.pinchAccum -= REEL_PINCH_STEP;
        }
        while (s_reel.pinchAccum <= -REEL_PINCH_STEP) {
            lvEmbedWheel(localX, localY, -1.0f);
            s_reel.pinchAccum += REEL_PINCH_STEP;
        }
    }
}

/* The camera controls on the reel's picture, the Log Viewer's own:
 *
 *   2D: drag moves, the wheel zooms, the arrow keys move.
 *   3D: drag moves over the ground, a right drag turns, the wheel and +
 *       and - zoom as in the game's 3D view (nearer and further along its
 *       rungs, up towards straight down past the furthest, and on to the
 *       2D reel one step past that), the arrow keys move and Page Up and
 *       Page Down tilt.
 *
 * The wheel counts over the picture, a drag when it started on the picture,
 * and the keys only while the picture has the keyboard (a press on it gives
 * it the keyboard) and no text field does. The first use hands the camera to
 * the player (lobby_reel_view.h). While the picture has the keyboard the keys
 * are claimed for it, so the lobby's own keyboard moves (the arrows going
 * from item to item, Page Up and Page Down scrolling) leave them alone, and
 * the chat box, which has the keyboard while it is typed in, never reaches
 * them. The 2D drag itself is the pan below, which the crop frame can take. */
/* The 3D camera's numbers are the Log Viewer's, the 3D view's free camera's
 * (scene3d_freecam.h, through lv_view3dCameraInput); the 2D view's arrow
 * keys go at the 3D view's rate. */
#define REEL_ARROW_RATE     SCENE3D_FREECAM_KEY_PAN_PX  /* points per second an
                                                          arrow key moves the
                                                          2D view */

static void lobbyReelCameraInput(bool is3d, ImGuiID reelId, bool hovered,
                                 bool active, bool focused, ImVec2 imgMin) {
    static const ImGuiKey kKeys[] = {
        ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow,
        ImGuiKey_DownArrow, ImGuiKey_PageUp, ImGuiKey_PageDown,
        ImGuiKey_Equal, ImGuiKey_Minus, ImGuiKey_KeypadAdd,
        ImGuiKey_KeypadSubtract,
    };
    const ImGuiIO &io = ImGui::GetIO();
    const bool keyboard = focused && !io.WantTextInput;
    const int  keyCount = is3d ? 10 : 4;
    float ax = 0.0f, ay = 0.0f, tilt = 0.0f;
    /* The 3D view's zoom keys and tilt presses, as the game's. */
    int zoomKeys = 0;
    bool tiltUpPress = false, tiltDownPress = false;
    if (keyboard && is3d) {
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, false, reelId) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false, reelId)) zoomKeys++;
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, false, reelId) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false, reelId)) zoomKeys--;
        tiltUpPress = ImGui::IsKeyPressed(ImGuiKey_PageUp, false, reelId);
        tiltDownPress = ImGui::IsKeyPressed(ImGuiKey_PageDown, false, reelId);
    }
    if (keyboard) {
        for (int i = 0; i < keyCount; i++) {
            ImGui::SetKeyOwner(kKeys[i], reelId);
        }
        if (ImGui::IsKeyDown(ImGuiKey_LeftArrow, reelId))  ax += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_RightArrow, reelId)) ax -= 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow, reelId))    ay += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow, reelId))  ay -= 1.0f;
        if (is3d && ImGui::IsKeyDown(ImGuiKey_PageUp, reelId))   tilt += 1.0f;
        if (is3d && ImGui::IsKeyDown(ImGuiKey_PageDown, reelId)) tilt -= 1.0f;
    }
    const bool moved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f;
    const bool leftDrag = active && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                          ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    const bool rightDrag = is3d && active &&
                           ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
                           ImGui::IsMouseDragging(ImGuiMouseButton_Right);

    LobbyReelInput in;
    in.hovered   = hovered;
    in.held      = active;
    in.dragMoved = (leftDrag || rightDrag) && moved;
    in.wheel     = io.MouseWheel != 0.0f;
    in.focused   = focused;
    in.typing    = io.WantTextInput;
    in.cameraKey = ax != 0.0f || ay != 0.0f || tilt != 0.0f || zoomKeys != 0;
    if (lobbyReelCameraUsed(&in)) {
        const bool first = lobbyReelCameraTake(
            &s_reel.camera, is3d ? LOBBY_REEL_VIEW_3D : LOBBY_REEL_VIEW_2D);
        if (is3d) {
            /* Also when the 3D view was taken before: the camera may have
             * been put back to the reel's by something else since. */
            lv_view3dReelTake();
        } else if (first) {
            lvEmbedViewKeep();
        }
    }

    if (!is3d) {
        lobbyReelZoomInput(hovered, imgMin);
        if ((ax != 0.0f || ay != 0.0f) && !active) {
            /* As a drag would: the arrow's way shows more of the map that
             * way. */
            /* At least one map pixel a frame, which is what the pan counts
             * in. */
            const float zoom = lvEmbedGetZoomLevel();
            float step = REEL_ARROW_RATE * io.DeltaTime;
            if (step < zoom) step = zoom;
            lvEmbedPanBegin();
            lvEmbedPanDelta(ax * step, ay * step);
        }
        return;
    }

    /* The reel camera finds its own way until the player has it. */
    if (!lv_view3dReelTaken()) return;
    const float fb = io.DisplayFramebufferScale.x > 0.0f
                         ? io.DisplayFramebufferScale.x : 1.0f;
    if (leftDrag && moved) {
        /* The ground under the pointer stays under it. Scene pixels. */
        const float toX = (io.MousePos.x - imgMin.x) * fb;
        const float toY = (io.MousePos.y - imgMin.y) * fb;
        lv_view3dPan(toX - io.MouseDelta.x * fb, toY - io.MouseDelta.y * fb,
                     toX, toY);
    }
    /* A right drag turns it, the wheel and the zoom keys step its zoom as
     * the game's 3D view does (on to the 2D reel past straight down at the
     * furthest), Page Up and Page Down tilt it and the arrows drag the
     * picture. */
    Scene3dFreeCamInput hands = {};
    hands.dt = io.DeltaTime;
    if (rightDrag) hands.turnDx = io.MouseDelta.x;
    if (hovered && io.MouseWheel != 0.0f) {
        hands.zoomSteps = io.MouseWheel > 0.0f ? 1 : -1;
    }
    hands.zoomSteps += zoomKeys;
    hands.tiltKeys = tilt;
    hands.tiltUpPress = tiltUpPress;
    hands.tiltDownPress = tiltDownPress;
    hands.panAcross = -ax;
    hands.panAhead = ay;
    lv_view3dCameraInput(&hands, fb);
}

/* A tooltip for the last item, wrapped to a readable width: the view
 * button's tip names every camera control and is longer than the lobby is
 * wide. Shown on a disabled item too, which imguiHelpTooltip skips. */
static void lobbyReelWrappedTooltip(const char *text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip |
                              ImGuiHoveredFlags_AllowWhenDisabled)) {
        return;
    }
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

/* The view switch and the automatic camera toggle, on the transport row. The
 * switch is there only where the reel can be drawn in 3D, captioned with the
 * view it goes to; it is held while the GIF controls keep the reel in 2D. The
 * toggle is lit while the replay moves the camera; a press hands the camera
 * of the view on show (is3d) to the player where it is, as a drag would, and
 * a press while the player has it gives it back. */
static void lobbyReelViewButtons(bool gifTakes2d, bool is3d) {
    const bool can3d = lobbyReelCan3d();
    if (can3d) {
        const bool shows3d = lobbyReelWants3d();
        ImGui::SameLine();
        ImGui::BeginDisabled(gifTakes2d);
        if (ImGui::Button(langGetText(shows3d ? STR_DLGLOBBY_REEL_VIEW_2D
                                              : STR_DLGLOBBY_REEL_VIEW_3D))) {
            /* The 3D view key's switch: the setting changes, here and for
               the menu and the next game. Zoomed out to the 2D reel it
               brings the 3D one back, as the key does. */
            sdl3ImguiView3dSwitch();
        }
        ImGui::EndDisabled();
        lobbyReelWrappedTooltip(langGetText(shows3d
                                                ? STR_DLGLOBBY_REEL_VIEW_2D_TIP
                                                : STR_DLGLOBBY_REEL_VIEW_3D_TIP));
    }

    ImGui::SameLine();
    const bool player = s_reel.camera.player;
    const bool automatic = !player;
    /* Lit as the GIF recording toggle is while it is on: filled orange. */
    if (automatic) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.4f, 0.1f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              ImVec4(0.9f, 0.5f, 0.2f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                              ImVec4(0.7f, 0.3f, 0.05f, 1.0f));
    }
    /* A glyph the size of play and pause, with the written label kept for
     * when the icon did not load; the tooltips below say what it does. */
    SDL_Texture *camIcon = lobbyIcons()->autoCamera;
    bool camClicked;
    if (camIcon) {
        camClicked = ImGui::ImageButton(
            "##reelautocam", (ImTextureID)camIcon,
            ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()),
            ImVec2(0, 0), ImVec2(1, 1), ImVec4(0, 0, 0, 0),
            ImGui::GetStyleColorVec4(ImGuiCol_Text));
    } else {
        camClicked = ImGui::Button(langGetText(STR_DLGLOBBY_REEL_AUTO_CAM));
    }
    if (automatic) ImGui::PopStyleColor(3);
    if (camClicked) {
        if (player) {
            bool give2d = false, give3d = false;
            lobbyReelCameraGiveBack(&s_reel.camera, &give2d, &give3d);
            if (give3d) lv_view3dReelGiveBack();
            if (give2d) lvEmbedViewPutBack();
        } else {
            /* What the first drag does: the camera stays where the replay
             * had it and is the player's from here. */
            const bool first = lobbyReelCameraTake(
                &s_reel.camera, is3d ? LOBBY_REEL_VIEW_3D : LOBBY_REEL_VIEW_2D);
            if (is3d) {
                lv_view3dReelTake();
            } else if (first) {
                lvEmbedViewKeep();
            }
        }
    }
    lobbyReelWrappedTooltip(langGetText(player
                                            ? STR_DLGLOBBY_REEL_AUTO_CAM_TIP
                                            : STR_DLGLOBBY_REEL_AUTO_CAM_ON_TIP));
}

static void lobbyReelRenderPlayer(ClientSim *cs, ImVec2 rect, bool chatTime,
                                  bool transport);

#if BOLO_REEL_SPAWN_VIEWER
/* ── "Spawn in log viewer" ────────────────────────────────────────
 * Starts the separate Log Viewer program on this round's log, in a process of
 * its own that the game does not wait for and does not stop when it closes.
 *
 * The viewer is given a copy of the log, written from the bytes the reel was
 * given, never the game's own file. Those bytes are a complete log: the file
 * this process recorded is read only after serverDedicatedLogStashCurrentRound
 * has closed it (logStop) and published it, and a downloaded log is handed
 * over only once every byte is here. The copy is written and closed before the
 * process starts. A copy and not the file itself, because single player
 * records every round to the one name singleplayer.wbv: a viewer holding that
 * file open would stop the next round from being published there on Windows,
 * and the next round would replace the file under a viewer on other systems.
 * A client that joined has no file at all, only the downloaded bytes. */

/* How long a spawn failure stays on the line under the reel. */
static const Uint64 REEL_SPAWN_MSG_MS = 8000;
/* How long the button stays off after a viewer was started. */
static const Uint64 REEL_SPAWN_AGAIN_MS = 4000;

/* Take a copy of the bytes about to go to the viewer embed, which frees its
 * own buffer. A failed allocation leaves no copy, and the button disabled. */
static void lobbyReelKeepSpawnCopy(const uint8_t *buf, size_t len) {
    SDL_free(s_reel.spawnBytes);
    s_reel.spawnBytes = nullptr;
    s_reel.spawnLen   = 0;
    if (buf == nullptr || len == 0) return;
    s_reel.spawnBytes = (uint8_t *)SDL_malloc(len);
    if (s_reel.spawnBytes != nullptr) {
        SDL_memcpy(s_reel.spawnBytes, buf, len);
        s_reel.spawnLen = len;
    }
}

/* The copy names found in the copies folder, for the enumeration below. */
typedef struct LobbyReelCopyList {
    char names[64][64];
    int  count;
} LobbyReelCopyList;

static SDL_EnumerationResult SDLCALL lobbyReelListCopy(void *userdata,
                                                       const char *dirname,
                                                       const char *fname) {
    (void)dirname;
    LobbyReelCopyList *list = (LobbyReelCopyList *)userdata;
    if (lvSpawnIsCopyName(fname) && SDL_strlen(fname) < sizeof(list->names[0]) &&
        list->count < (int)SDL_arraysize(list->names)) {
        SDL_strlcpy(list->names[list->count], fname, sizeof(list->names[0]));
        list->count++;
    }
    return SDL_ENUM_CONTINUE;
}

static int SDLCALL lobbyReelCompareCopy(const void *a, const void *b) {
    return SDL_strcmp((const char *)a, (const char *)b);
}

/* Delete the older copies, so that with the one about to be written the
 * folder holds LV_SPAWN_KEEP_COPIES. The names start with the time, so the
 * order of the names is the order they were made in. Only names
 * lvSpawnCopyName makes are touched. A copy a viewer still has open cannot be
 * deleted on Windows; that one stays, and goes on a later spawn. */
static void lobbyReelPruneCopies(const char *dir) {
    static LobbyReelCopyList list; /* 4 KiB: kept off the stack */
    list.count = 0;
    if (!SDL_EnumerateDirectory(dir, lobbyReelListCopy, &list)) return;
    if (list.count < LV_SPAWN_KEEP_COPIES) return;
    SDL_qsort(list.names, (size_t)list.count, sizeof(list.names[0]),
              lobbyReelCompareCopy);
    for (int i = 0; i <= list.count - LV_SPAWN_KEEP_COPIES; i++) {
        char path[LV_SPAWN_PATH_MAX];
        SDL_snprintf(path, sizeof(path), "%s%s", dir, list.names[i]);
        SDL_RemovePath(path);
    }
}

/* Write the copy and start the viewer on it. Gives 0 when the viewer started,
 * else the lang id that says what went wrong. */
static int lobbyReelSpawnViewer(const char *mapName) {
    if (s_reel.spawnBytes == nullptr || s_reel.spawnLen == 0) {
        return STR_DLGLOBBY_REEL_SPAWN_NO_LOG;
    }

    /* The program first: no copy is written for a viewer that is not there. */
    char        candidates[LV_SPAWN_CANDIDATES_MAX][LV_SPAWN_PATH_MAX];
    const char *basePath = SDL_GetBasePath();
    const int   nCand = lvSpawnViewerCandidates(basePath, LV_SPAWN_OS_THIS,
                                                candidates,
                                                LV_SPAWN_CANDIDATES_MAX);
    const char *exePath = nullptr;
    for (int i = 0; i < nCand; i++) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(candidates[i], &info) &&
            info.type == SDL_PATHTYPE_FILE) {
            exePath = candidates[i];
            break;
        }
    }
    if (exePath == nullptr) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "[REEL] Spawn in log viewer: no Log Viewer "
                    "beside the game (base path \"%s\")",
                    basePath ? basePath : "");
        return STR_DLGLOBBY_REEL_SPAWN_NO_VIEWER;
    }

    /* The copies folder, in the prefs folder the game already writes to. */
    char  dir[LV_SPAWN_PATH_MAX];
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (prefDir == nullptr) {
        return STR_DLGLOBBY_REEL_SPAWN_SAVE_FAILED;
    }
    const int dirLen = SDL_snprintf(dir, sizeof(dir), "%slogviewer-copies/",
                                    prefDir);
    SDL_free(prefDir);
    if (dirLen <= 0 || (size_t)dirLen >= sizeof(dir) ||
        !SDL_CreateDirectory(dir)) {
        return STR_DLGLOBBY_REEL_SPAWN_SAVE_FAILED;
    }
    lobbyReelPruneCopies(dir);

    /* A name of its own: the time, the map, and a number when the same second
     * already has a copy. */
    SDL_Time     now = 0;
    SDL_DateTime dt;
    SDL_zero(dt);
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &dt, true)) {
        return STR_DLGLOBBY_REEL_SPAWN_SAVE_FAILED;
    }
    char logPath[LV_SPAWN_PATH_MAX];
    bool named = false;
    for (unsigned seq = 0; seq < 100 && !named; seq++) {
        char name[128];
        if (!lvSpawnCopyName(name, sizeof(name), dt.year, dt.month, dt.day,
                             dt.hour, dt.minute, dt.second, seq, mapName)) {
            break;
        }
        const int n = SDL_snprintf(logPath, sizeof(logPath), "%s%s", dir, name);
        if (n <= 0 || (size_t)n >= sizeof(logPath)) break;
        named = !SDL_GetPathInfo(logPath, NULL);
    }
    if (!named || !SDL_SaveFile(logPath, s_reel.spawnBytes, s_reel.spawnLen)) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "[REEL] Spawn in log viewer: could not "
                    "write the log copy: %s", SDL_GetError());
        return STR_DLGLOBBY_REEL_SPAWN_SAVE_FAILED;
    }

    /* An argument list and no shell, so the spaces and letters outside ASCII
     * in either path need no quotes. On macOS the list starts "open", so the
     * viewer comes to the front (logviewer_spawn.h). In the background: SDL
     * then does not keep the program tied to the game, and SDL_DestroyProcess
     * below only lets go of it; it does not stop it. */
    const char *args[LV_SPAWN_ARGS_MAX];
    char        bundlePath[LV_SPAWN_PATH_MAX];
    lvSpawnArgs(LV_SPAWN_OS_THIS, exePath, logPath, bundlePath,
                sizeof(bundlePath), args);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process     *proc  = nullptr;
    if (props != 0) {
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                               (void *)args);
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN,
                               true);
        proc = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
    }
    if (proc == nullptr) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "[REEL] Spawn in log viewer: \"%s\" did not "
                    "start: %s", exePath, SDL_GetError());
        SDL_RemovePath(logPath);
        return STR_DLGLOBBY_REEL_SPAWN_START_FAILED;
    }
    SDL_DestroyProcess(proc);
    WB_LOG_INFO(WB_LOG_CAT_GUI, "[REEL] Spawn in log viewer: started \"%s\" on "
                "\"%s\"", exePath, logPath);
    return 0;
}

/* The button, on the transport row, for a reel that is up. Hidden in tablet
 * mode, which has no place for a second window. Disabled when there is no
 * copy of the log to give the viewer, and for a few seconds after a viewer
 * was started: its window can take a moment to appear, and a press for each
 * of those moments would start a viewer each. */
static void lobbyReelSpawnButton(ClientSim *cs) {
    if (uiModeIsTablet()) return;
    ImGui::SameLine();
    const Uint64 nowMs    = SDL_GetTicks();
    const bool   haveLog  = s_reel.spawnBytes != nullptr;
    const bool   starting = nowMs < s_reel.spawnAgainAtMs;
    const bool   disabled = !haveLog || starting;
    const int tip = !haveLog  ? STR_DLGLOBBY_REEL_SPAWN_NO_LOG
                    : starting ? STR_DLGLOBBY_REEL_SPAWN_STARTED
                               : STR_DLGLOBBY_REEL_SPAWN_LV_TIP;
    const char *tipText = langGetText((langid)tip);
    /* A glyph the same size as the play/pause one beside it, with the same
     * hover. When the icon did not load, a text button that says "Log
     * Viewer", so the feature still works. */
    SDL_Texture *icon = lobbyIcons()->openWindow;
    if (disabled) ImGui::BeginDisabled();
    bool clicked;
    if (icon) {
        clicked = ImGui::ImageButton(
            "##reelspawn", (ImTextureID)icon,
            ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()),
            ImVec2(0, 0), ImVec2(1, 1), ImVec4(0, 0, 0, 0),
            ImGui::GetStyleColorVec4(ImGuiCol_Text));
    } else {
        clicked = ImGui::Button(langGetText(STR_DLGWELCOME_LOGVIEWER));
    }
    if (clicked) {
        const int failed = lobbyReelSpawnViewer(clientSimGetMapName(cs));
        s_reel.spawnMsg        = failed ? failed : STR_DLGLOBBY_REEL_SPAWN_STARTED;
        s_reel.spawnMsgUntilMs = nowMs + REEL_SPAWN_MSG_MS;
        if (!failed) s_reel.spawnAgainAtMs = nowMs + REEL_SPAWN_AGAIN_MS;
    }
    if (disabled) ImGui::EndDisabled();
    /* imguiHelpTooltip skips a disabled item, and a disabled button is the one
     * that most needs to say why. */
    if (disabled) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip |
                                 ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", tipText);
        }
    } else {
        imguiHelpTooltip(tipText);
    }
}

/* What the last spawn came to, on a line of its own under the transport row,
 * until it times out or is closed. A failure is in the colour the lobby's
 * other refusals use; that the viewer started is in the ordinary colour. */
static void lobbyReelSpawnMessage(void) {
    if (s_reel.spawnMsg == 0) return;
    if (SDL_GetTicks() >= s_reel.spawnMsgUntilMs) {
        s_reel.spawnMsg = 0;
        return;
    }
    const bool failed = s_reel.spawnMsg != STR_DLGLOBBY_REEL_SPAWN_STARTED;
    if (failed) ImGui::PushStyleColor(ImGuiCol_Text, wbThemeColor(g_theme->lockBadge));
    ImGui::TextUnformatted(langGetText((langid)s_reel.spawnMsg));
    if (failed) ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::SmallButton("X##reelspawnmsg")) {
        s_reel.spawnMsg = 0;
    }
}
#endif /* BOLO_REEL_SPAWN_VIEWER */

/* Who is watching the recap's reel: the player's own name, the key the log
 * shares with the lobby slot. A spectator has no slot of their own (and
 * myPlayerNum is a stale index for one), so they are named as nobody. */
static const char *lobbyReelWatcherName(ClientSim *cs) {
    /* With WINBOLO_DEBUG_RECAP_LOG (below), WINBOLO_DEBUG_RECAP_NAME is the
     * player in that recording to watch it as. */
    const char *debugName = debugSwitchGet("WINBOLO_DEBUG_RECAP_NAME");
    if (debugName != nullptr && debugName[0] != '\0') return debugName;
    const ClientLobbySlot *watcher =
        clientSimIsSpectator(cs)
            ? nullptr
            : clientSimGetLobbySlot(cs, clientSimGetMyPlayerNum(cs));
    return watcher ? watcher->playerName : "";
}

void lobbyRenderReel(ClientSim *cs, const RoundStatsSummary *st,
                            float s) {
    /* Source, in order: the file this process wrote, else the copy the server
     * sent us, else the copy WinBolo.net holds under the round's key.
     *
     * A triple gate on the file: only a round this process recorded, published
     * to a file that is actually there. gameFrontHasLocalServer() is the
     * load-bearing one — the accessor describes whatever round this process
     * last recorded, so a player who hosted, left and then joined someone
     * else's server would otherwise see a completely different game replayed
     * here. It does not cover a host that is local but is not the server that
     * recorded the round; what covers that is gameFrontShutdownServer clearing
     * the accessor as it tears each server down. */
    const char *replayPath = serverDedicatedLogLastRoundFile();
    SDL_PathInfo replayInfo;
    bool haveLocalFile = gameFrontHasLocalServer() &&
                         replayPath[0] != '\0' &&
                         SDL_GetPathInfo(replayPath, &replayInfo);
    /* A check for machines with nobody at them: WINBOLO_DEBUG_RECAP_LOG is a
     * recording the recap plays, and works its Post-Game Coach out from, in place
     * of the round just finished. The scoreboard is still that round's. */
    const char *debugLog = debugSwitchGet("WINBOLO_DEBUG_RECAP_LOG");
    if (debugLog != nullptr && debugLog[0] != '\0' &&
        SDL_GetPathInfo(debugLog, &replayInfo)) {
        replayPath = debugLog;
        haveLocalFile = true;
    }

    /* Sized before the source is settled, because a round still on its way from
     * the server draws its delivery state into this same rect. Nothing has been
     * drawn yet either way, so the room measured here is the room the reel gets
     * once there is one. */
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 rect(avail.x, avail.y * REEL_HEIGHT_FRAC + s_reel.recapSlack);
    if (rect.y < REEL_HEIGHT_MIN * s) rect.y = REEL_HEIGHT_MIN * s;
    /* Cap last, so a container too short for the floor is still not overrun. */
    if (rect.y > avail.y * REEL_HEIGHT_MAX_FRAC) {
        rect.y = avail.y * REEL_HEIGHT_MAX_FRAC;
    }
    if (rect.y < 1.0f) rect.y = 1.0f;
    if (rect.x < 1.0f) rect.x = 1.0f;

    /* A load that came to nothing is the end of it for this round: the bytes
     * were had and refused, so there is no source left to try. Said with the
     * arm that already means "no replay for this round", and said here because
     * the block below would otherwise re-read the transfer state and re-kick
     * the WinBolo.net fetch every frame, leaving the recap on "asking the
     * server" for the rest of the lobby. */
    if (s_reel.loadFailed) {
        lobbyRenderReelStatus(CLIENT_ROUND_LOG_UNAVAILABLE_NONE, 0, rect, s);
        return;
    }

    /* A client that joined recorded nothing, so it asks the server that ran
     * the round for the bytes and waits for them. The request goes out from
     * here and nowhere else, so a player who never opens the recap never costs
     * the server a transfer, and the latch closes on a send the transport
     * accepted rather than on the attempt — the recap can be drawing before
     * the return-to-lobby handshake has finished, and a request made then goes
     * nowhere. Until it is accepted the ask is retried each frame, which costs
     * one comparison against the join state. Asking comes before reading the
     * state, which is what stops a blob left over from an earlier round being
     * played as this one: the request supersedes whatever the transport is
     * still holding. Only until a reel is up: taking the blob returns the
     * state to idle, and past that point idle means the viewer has it, not
     * that there is nothing to play.
     *
     * Until the bytes are here the rect above carries the transfer's state
     * instead of a reel. A host or single-player session that recorded the
     * round never reaches this: it resolves to its own file above and goes
     * straight to playing it, asking for nothing and drawing no overlay. */
    if (!s_reel.active && !haveLocalFile) {
        if (!s_reel.logAsked && clientSimNetSendRoundLogRequest(cs)) {
            s_reel.logAsked = true;
        }
        s_reel.logState = clientSimGetRoundLogState(cs);
        s_reel.logPercent = (s_reel.logState == CLIENT_ROUND_LOG_DOWNLOADING)
                               ? clientSimGetRoundLogPercent(cs)
                               : 0;
        lobbyReelLogTransfer(s_reel.logState, s_reel.logPercent);

        /* A host registered with WinBolo.net hands the round there instead of
         * serving it itself, so its refusal is the cue to go and get the same
         * bytes over HTTP. Only the three terminal answers qualify: a transfer
         * still moving is left alone to finish. Without a key there is nowhere
         * to go, and the refusal stands as the thing the recap says. */
        const bool serverRefused =
            s_reel.logState == CLIENT_ROUND_LOG_UNAVAILABLE_DISABLED ||
            s_reel.logState == CLIENT_ROUND_LOG_UNAVAILABLE_NONE ||
            s_reel.logState == CLIENT_ROUND_LOG_UNAVAILABLE_TOO_LARGE;
        bool haveWbnBytes = false;
        if (serverRefused && st && st->wbnLogKey[0] != '\0') {
            /* A key that is not the one being fetched belongs to a later
             * round, and whatever the previous one gathered is stale. */
            if (strncmp(s_reelWbn.key, st->wbnLogKey, sizeof(s_reelWbn.key)) != 0) {
                lobbyReelWbnAbort();
                SDL_strlcpy(s_reelWbn.key, st->wbnLogKey, sizeof(s_reelWbn.key));
            }
            lobbyReelWbnKick();
            lobbyReelWbnPoll();
            haveWbnBytes = (s_reelWbn.buf != nullptr);
            if (!haveWbnBytes) {
                /* Said in the states the overlay already draws, so the fetch
                 * costs no state of its own and no string of its own: a
                 * transfer with a length behind it is a download with a real
                 * fraction of the bytes, a spent ladder is a round with no
                 * replay to be had, and anything else is still waiting. */
                const long long got =
                    s_reelWbn.bytesNow.load(std::memory_order_relaxed);
                const long long total =
                    s_reelWbn.bytesTotal.load(std::memory_order_relaxed);
                int     wbnState = CLIENT_ROUND_LOG_WAITING;
                uint8_t wbnPct   = 0;
                if (s_reelWbn.running && total > 0) {
                    long long pct = got * 100 / total;
                    if (pct < 0) pct = 0;
                    if (pct > 100) pct = 100;
                    wbnState = CLIENT_ROUND_LOG_DOWNLOADING;
                    wbnPct   = (uint8_t)pct;
                } else if (!s_reelWbn.running &&
                           s_reelWbn.attempts >= REEL_WBN_RETRY_MAX) {
                    wbnState = CLIENT_ROUND_LOG_UNAVAILABLE_NONE;
                }
                lobbyRenderReelStatus(wbnState, wbnPct, rect, s);
                return;
            }
        }

        if (!haveWbnBytes && s_reel.logState != CLIENT_ROUND_LOG_READY) {
            lobbyRenderReelStatus(s_reel.logState, s_reel.logPercent, rect, s);
            return;
        }
    }

    if (!s_reel.active && !s_reel.tried) {
        /* One attempt per summary either way — a failed load must not be
         * retried every frame. */
        s_reel.tried = true;
        s_reel.viewW = rect.x;
        s_reel.viewH = rect.y;
        if (haveLocalFile) {
            SDL_IOStream *io = SDL_IOFromFile(replayPath, "rb");
            if (io) {
                Sint64 len = SDL_GetIOSize(io);
                /* malloc, not SDL_malloc: the viewer releases the buffer with
                 * plain free(), and it owns it from the call on — including
                 * when the load fails. */
                uint8_t *buf = (len > 0) ? (uint8_t *)malloc((size_t)len) : NULL;
                if (buf) {
                    if (SDL_ReadIO(io, buf, (size_t)len) == (size_t)len) {
#if BOLO_REEL_SPAWN_VIEWER
                        lobbyReelKeepSpawnCopy(buf, (size_t)len);
#endif
                        lobbyReelNoteGame(buf, (size_t)len);
                        lobbyCoachFeed(buf, (size_t)len,
                                          lobbyReelWatcherName(cs));
                        s_reel.active = lvEmbedBegin(sdl3DrawGetWindow(),
                                                    sdl3DrawGetRenderer(),
                                                    buf, (size_t)len,
                                                    (int)rect.x, (int)rect.y);
                    } else {
                        free(buf);
                    }
                }
                SDL_CloseIO(io);
            }
        } else {
            /* The downloaded blob is already the bytes the viewer wants, on
             * the same malloc terms as the read above — hand it straight over
             * rather than looking at it first, since the viewer owns it from
             * the call on and frees it even when it refuses the data.
             * WinBolo.net's copy goes first when there is one, since it is
             * only ever fetched after the server has already declined to send
             * one. Nulling the static as the pointer goes is what keeps the
             * ownership single: from here the viewer frees it, and nothing
             * else may. */
            size_t   len = 0;
            uint8_t *buf = nullptr;
            if (s_reelWbn.buf) {
                buf          = s_reelWbn.buf;
                len          = s_reelWbn.len;
                s_reelWbn.buf = nullptr;
                s_reelWbn.len = 0;
            } else {
                buf = clientSimTakeRoundLog(cs, &len);
            }
            if (buf) {
#if BOLO_REEL_SPAWN_VIEWER
                lobbyReelKeepSpawnCopy(buf, len);
#endif
                lobbyReelNoteGame(buf, len);
                lobbyCoachFeed(buf, len, lobbyReelWatcherName(cs));
                s_reel.active = lvEmbedBegin(sdl3DrawGetWindow(),
                                            sdl3DrawGetRenderer(),
                                            buf, len,
                                            (int)rect.x, (int)rect.y);
            }
        }
        /* Tell a reel that came up who is watching it, so the round is drawn
         * from their side: their team's tanks green, the other side's red.
         * The lobby slot is where that lives — its name is the key the log
         * shares, and the team alliances the server applied at kickoff are in
         * the log itself, so the reel needs nothing else. A spectator is
         * named as nobody and the reel draws as it always did. */
        lvEmbedSetSelfName(lobbyReelWatcherName(cs));

        /* No reel out of the attempt means there is no replay to be had for
         * this round, whichever way it fell short — the file would not open,
         * came up short, would not fit in memory, no bytes were handed over,
         * or the viewer refused the ones that were. They all read the same to
         * the player, and none of them get better by being tried again. */
        s_reel.loadFailed = !s_reel.active;
#if BOLO_REEL_SPAWN_VIEWER
        /* Bytes the viewer refused are no log to offer it again. */
        if (!s_reel.active) {
            SDL_free(s_reel.spawnBytes);
            s_reel.spawnBytes = nullptr;
            s_reel.spawnLen   = 0;
        }
#endif
    }
    if (!s_reel.active) return;

    /* While the Post-Game Coach's popup is up the one reel there is plays in it, so
     * its Watch buttons have a picture beside them. The recap keeps the room
     * and has the reel back, at this size, the frame the popup closes. */
    if (lobbyCoachPopupOpen()) {
        ImGui::Dummy(rect);
        ImGui::Dummy(ImVec2(rect.x, ImGui::GetFrameHeight()));
        return;
    }

    lobbyReelRenderPlayer(cs, rect, true, true);
}

/* The recap's reel inside the Post-Game Coach's popup, sized to rect: the picture
 * and a transport row with play, the view buttons and the seek bar. False,
 * with nothing drawn, when there is no reel up. */
bool lobbyReelRenderForCoach(ImVec2 rect) {
    if (!s_reel.active) return false;
    s_reelPlain = true;
    lobbyReelRenderPlayer(NULL, rect, false, true);
    s_reelPlain = false;
    return true;
}

/* A reel opened outside the lobby, on a round's bytes handed over whole: the
 * WinBolo.net log browser on a client with no modal log viewer (iOS) plays a
 * game through it. Clears whatever reel there was first, so the one decoder
 * the viewer has is free; the viewer owns zipData from the call on, and frees
 * it when it refuses it. lobbyReelEnd closes it again. */
bool lobbyReelOpenStandalone(uint8_t *zipData, size_t zipLen, ImVec2 rect) {
    lobbyReelEnd();
    s_reel.tried = true;
    s_reel.viewW = rect.x;
    s_reel.viewH = rect.y;
    lobbyReelNoteGame(zipData, zipLen);
    s_reel.active = lvEmbedBegin(sdl3DrawGetWindow(), sdl3DrawGetRenderer(),
                                 zipData, zipLen, (int)rect.x, (int)rect.y);
    s_reel.loadFailed = !s_reel.active;
    return s_reel.active;
}

/* The picture and the transport row of a reel opened by
 * lobbyReelOpenStandalone, sized to rect. There is no chat to drop the time
 * into and no round to export a clip of. */
void lobbyReelRenderStandalone(ImVec2 rect) {
    if (!s_reel.active) return;
    lobbyReelRenderPlayer(NULL, rect, false, true);
}

/* A reel showing the live spectator feed (lv_embed.c's lvEmbedSpec* calls),
 * for a client with no modal viewer to host it (iOS). Opens with no picture;
 * the host loads the seed and feeds the records through lvEmbedSpecSeed and
 * lvEmbedSpecRecord. lobbyReelEnd closes it. */
bool lobbyReelOpenSpectator(ImVec2 rect) {
    lobbyReelEnd();
    s_reel.tried = true;
    s_reel.viewW = rect.x;
    s_reel.viewH = rect.y;
    s_reel.active = lvEmbedSpecBegin(sdl3DrawGetWindow(), sdl3DrawGetRenderer(),
                                     (int)rect.x, (int)rect.y);
    s_reel.loadFailed = !s_reel.active;
    return s_reel.active;
}

/* The spectator reel's picture with its pan and zoom, and no transport row:
 * the feed follows the live head, and the play, pause and seek controls drive
 * the playback timers a live feed does not run on. */
void lobbyReelRenderSpectator(ImVec2 rect) {
    if (!s_reel.active) return;
    lobbyReelRenderPlayer(NULL, rect, false, false);
}

/* Where the last picture of the reel went and how the map was laid on it,
 * for a host that marks squares over it (lobbyReelMapToScreen). */
static struct {
    bool   valid;
    bool   is3d;          /* the 3D scene had the pointer: project through its camera */
    ImVec2 min, size;     /* the picture, in screen points */
    float  zoom;          /* 2D: points to a map pixel at 1x */
    int    originX, originY; /* 2D: map pixels at 1x (16 a square) of the picture's top left */
} s_reelPic;

bool lobbyReelMapToScreen(float mapX, float mapY, ImVec2 *out) {
    if (!s_reelPic.valid || out == NULL) return false;
    if (s_reelPic.is3d) {
        Scene3dView *view = lv_view3dView();
        float fb = ImGui::GetIO().DisplayFramebufferScale.x;
        float sx = 0.0f, sy = 0.0f;
        if (fb <= 0.0f) fb = 1.0f;
        if (view == NULL || !scene3dViewProject(view, mapX, mapY, 0.0f, &sx, &sy)) return false;
        *out = ImVec2(s_reelPic.min.x + sx / fb, s_reelPic.min.y + sy / fb);
        return true;
    }
    out->x = s_reelPic.min.x + (mapX * 16.0f - (float)s_reelPic.originX) * s_reelPic.zoom;
    out->y = s_reelPic.min.y + (mapY * 16.0f - (float)s_reelPic.originY) * s_reelPic.zoom;
    return true;
}

bool lobbyReelPictureRect(ImVec2 *min, ImVec2 *max) {
    if (!s_reelPic.valid) return false;
    if (min != NULL) *min = s_reelPic.min;
    if (max != NULL) *max = ImVec2(s_reelPic.min.x + s_reelPic.size.x, s_reelPic.min.y + s_reelPic.size.y);
    return true;
}

/* The playing reel itself, sized to rect: the picture with its pan and zoom
 * input, then the transport row under it. Shared by the lobby's recap and by
 * a reel opened outside the lobby. chatTime adds the button that drops the
 * playhead's time into the lobby's chat box. cs names the round's map for a
 * clip export and may be NULL, which leaves the export button doing nothing.
 * transport false leaves the transport row out, for the live spectator feed. */
static void lobbyReelRenderPlayer(ClientSim *cs, ImVec2 rect, bool chatTime,
                                  bool transport) {
    /* The frame-end hook pauses a reel the recap stopped drawing, which is
     * every frame the panel's Map tab is up. Drawing again undoes that pause
     * — but only when the pause was ours, so a deliberate one survives a
     * round trip through the other tab. */
    if (s_reel.autoPaused) {
        s_reel.autoPaused = false;
        lvEmbedPlay();
    }

    if (rect.x != s_reel.viewW || rect.y != s_reel.viewH) {
        lvEmbedSetViewportSize((int)rect.x, (int)rect.y);
        s_reel.viewW = rect.x;
        s_reel.viewH = rect.y;
    }

    void *tex = NULL;
    int texW = 0, texH = 0, srcX = 0, srcY = 0, srcW = 0, srcH = 0;
    ImVec2 imgMin = ImGui::GetCursorScreenPos();
    float  blockTopY = ImGui::GetCursorPosY();
    ImVec2 imgSize = rect;
    /* The 2D reel is kept up to date either way: its picture is what a GIF
     * is made from. */
    bool have2d = lvEmbedFrameTexture(&tex, &texW, &texH, &srcX, &srcY, &srcW, &srcH) &&
                  tex && texW > 0 && texH > 0;
    /* A GIF is made from the 2D picture, and its crop frame is fitted to that
     * picture. While the GIF controls are up the reel shows the 2D picture,
     * with a line that says why, so what is recorded is what is shown. */
    bool gifTakes2d = false;
#if BOLO_RECAP_CLIP_GIF
    gifTakes2d = transport && lobbyReelWants3d() && lobbyReelGifToolsShown();
#endif
    SDL_Texture *scene3d =
        have2d ? lobbyReelScene3d(rect, transport && !gifTakes2d) : NULL;
    /* Through the change to the 2D reel the scene fades over the 2D picture,
     * and from the start of the fade the 2D reel has the pointer, the keys
     * and the names over the picture. */
    const bool reel3dInput = scene3d != NULL && lv_view3dHasInput();
    SDL_Texture *faded = (scene3d != NULL && lv_view3dMapShare() > 0.0f)
        ? lobbyReelFadeFrame(scene3d, tex, srcX, srcY, srcW, srcH, rect)
        : NULL;
    s_reelPic.valid = false;
    if (scene3d != NULL) {
        ImGui::Image((ImTextureID)(faded != NULL ? faded : scene3d), rect);
        s_reelPic.valid = true;
        s_reelPic.is3d = reel3dInput;
        s_reelPic.min = imgMin;
        s_reelPic.size = rect;
        s_reelPic.zoom = lvEmbedGetZoomLevel() > 0.0f ? lvEmbedGetZoomLevel() : 1.0f;
        lvEmbedFrameMapOrigin(&s_reelPic.originX, &s_reelPic.originY);
        if (reel3dInput) {
            lobbyReelDrawScene3dLabels(imgMin, rect);
        } else {
            float zoom = lvEmbedGetZoomLevel();
            lobbyReelDrawTankLabels(imgMin, rect, srcX, srcY,
                                    zoom > 0.0f ? zoom : 1.0f);
        }
        /* The scenario's panels, while a host has turned them on. */
        lvEmbedDrawPanelsImGui(imgMin.x, imgMin.y, rect.x, rect.y);
    } else if (have2d) {
        /* The tile grid is fitted to the rect by rounding to whole tiles, so
         * the slice it reports rarely lands on the rect exactly. Trim the
         * visible slice down to whole source pixels and take the drawn size
         * from that, so one source pixel is always exactly `zoom` host pixels
         * — the ratio the standalone viewer gets by blitting at that multiple
         * and letting the window edge clip. What the trim leaves over is under
         * one zoom step wide and stays as padding. */
        float zoom = lvEmbedGetZoomLevel();
        if (zoom <= 0.0f) zoom = 1.0f;
        int visW = (int)floorf(rect.x / zoom);
        int visH = (int)floorf(rect.y / zoom);
        if (visW < 1) visW = 1;
        if (visH < 1) visH = 1;
        if (visW > srcW) visW = srcW;
        if (visH > srcH) visH = srcH;
        imgSize.x = (float)visW * zoom;
        imgSize.y = (float)visH * zoom;
        /* The render target is a tile larger than the visible slice, so the
         * UVs pick whole source pixels out of it, starting at the sub-tile pan
         * offset. Whole pixels on both edges are what keeps the blit an exact
         * multiple instead of a resample. */
        ImVec2 uv0((float)srcX / (float)texW, (float)srcY / (float)texH);
        ImVec2 uv1((float)(srcX + visW) / (float)texW,
                   (float)(srcY + visH) / (float)texH);
        /* The reel is game pixel art magnified `zoom` times. Drawn through
         * ImGui the SDL_Renderer backend forces LINEAR on every texture it
         * binds, which is what made the replay look soft — the same defect the
         * lobby's inline map preview had. Point-sample it for the blit and put
         * LINEAR back for the surrounding UI. */
        imguiPushNearestSampling();
        ImGui::Image((ImTextureID)tex, imgSize, uv0, uv1);
        imguiPopNearestSampling();
        s_reelPic.valid = true;
        s_reelPic.is3d = false;
        s_reelPic.min = imgMin;
        s_reelPic.size = imgSize;
        s_reelPic.zoom = zoom;
        lvEmbedFrameMapOrigin(&s_reelPic.originX, &s_reelPic.originY);
        lobbyReelDrawTankLabels(imgMin, imgSize, srcX, srcY, zoom);
        /* The scenario's panels, while a host has turned them on. */
        lvEmbedDrawPanelsImGui(imgMin.x, imgMin.y, imgSize.x, imgSize.y);
        if (gifTakes2d) {
            const char *note = langGetText(STR_DLGLOBBY_REEL_GIF_2D);
            ImVec2 size = ImGui::CalcTextSize(note);
            ImVec2 pos(imgMin.x + 6.0f, imgMin.y + 5.0f);
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(pos.x - 4.0f, pos.y - 2.0f),
                              ImVec2(pos.x + size.x + 4.0f, pos.y + size.y + 2.0f),
                              IM_COL32(0, 0, 0, 170), 3.0f);
            dl->AddText(pos, IM_COL32(255, 255, 255, 255), note);
        }
#if BOLO_RECAP_CLIP_GIF
        /* Publish the exact slice this blit used. The crop frame is normalized
         * against it, so an export maps the frame back through the same
         * numbers the picture was drawn with. */
        s_reel.lastSlice.x = srcX;
        s_reel.lastSlice.y = srcY;
        s_reel.lastSlice.w = visW;
        s_reel.lastSlice.h = visH;
#endif
    } else {
        ImGui::Dummy(rect);
    }

    /* Input overlay on the image rect: the button takes the drag as an
     * active item, so a drag pans the reel instead of moving the window
     * under it. Mirrors the map preview popup. Sized to the image, not the
     * rect, so the coordinates handed back to the viewer are image-local. */
    ImGui::SetCursorScreenPos(imgMin);
    ImGui::SetNextItemAllowOverlap();
    /* The right button too on the 3D scene, where its drag turns the camera;
     * a press on the picture makes it the item with the keyboard, which is
     * what the camera keys wait for. */
    ImGui::InvisibleButton("##ReelView", imgSize,
                           reel3dInput
                               ? (ImGuiButtonFlags_MouseButtonLeft |
                                  ImGuiButtonFlags_MouseButtonRight)
                               : ImGuiButtonFlags_MouseButtonLeft);
    const ImGuiID reelId = ImGui::GetItemID();
    const bool reelHovered = ImGui::IsItemHovered();
    if (reelHovered) {
        /* Claim the wheel on every hovered frame, not just the ones that
         * carry a notch: the ownership set here is what ImGui reads at the
         * start of the next frame, and it is what stops the enclosing recap
         * window from scrolling under the reel as it zooms. */
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, reelId);
    }
    const bool reelPanActivated = ImGui::IsItemActivated() &&
                                  ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool reelPanActive =
        ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    ImVec2 reelPanDrag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    lobbyReelCameraInput(reel3dInput, reelId, reelHovered,
                         ImGui::IsItemActive(), ImGui::IsItemFocused(), imgMin);

    /* The crop frame goes on after the reel's own overlay so its handles win
     * the hit test, and it reports back whether it took the mouse — the pan
     * below sits out the frames it did. */
    bool cropTookMouse = false;
#if BOLO_RECAP_CLIP_GIF
    /* The crop frame is a GIF control, so it is drawn whenever they are:
     * a GIF always takes the part of the view in the frame. It is fitted to
     * the slice the blit above used, as the capture fits it. */
    if (!reel3dInput && lobbyReelGifToolsShown()) {
        static ClipGifCropDrag s_cropDrag = { 0, false };
        cropTookMouse = clipGifCropFrame(
            "##ReelCropGrab", ImGui::GetWindowDrawList(), imgMin, imgSize,
            &s_reel.clip, s_reel.lastSlice.w, s_reel.lastSlice.h, &s_cropDrag,
            lobbyClipGifActive(), reelPanActive, true);
    }
#endif

    if (!cropTookMouse && !reel3dInput) {
        if (reelPanActivated) {
            lvEmbedPanBegin();
        }
        if (reelPanActive) {
            lvEmbedPanDelta(reelPanDrag.x, reelPanDrag.y);
        }
    }

    /* Claim the whole rect whatever the image came out at, so zooming does
     * not shuffle everything below the reel up and down. */
    ImGui::SetCursorPosY(blockTopY + rect.y);
    if (!transport) {
        /* ImGui asserts at End() on a cursor moved past the window's content
           with no item after it; the transport row is that item otherwise. */
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        s_reel.drawn = true;
        return;
    }

#if BOLO_RECAP_CLIP_GIF
    /* The left end of the transport row, for the GIF window that goes over
     * it. */
    const ImVec2 transportMin = ImGui::GetCursorScreenPos();
#endif

    /* Transport toggle as a glyph: a written caption is the widest thing on
     * this row and its width moves as the label swaps and as the language
     * changes, which shoves everything after it. The icon is square and the
     * two states are the same size, so the row holds still. The written label
     * stays as the tooltip — it is already translated, and a bare glyph does
     * not say what it does for someone meeting it the first time. The one
     * play and pause button the Log Viewer has too (lvPlayToggle). */
    const bool reelPlaying = lvPlayToggle(true, lvEmbedIsPlaying(), false).pause;
    SDL_Texture *transportIcon = reelPlaying ? lobbyIcons()->pause : lobbyIcons()->play;
    const char  *transportText = langGetText(reelPlaying ? STR_LV_PAUSE
                                                         : STR_LV_PLAY_BTN);
    bool transportClicked;
    if (transportIcon) {
        transportClicked = ImGui::ImageButton(
            "##reelplay", (ImTextureID)transportIcon,
            ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()),
            ImVec2(0, 0), ImVec2(1, 1), ImVec4(0, 0, 0, 0),
            ImGui::GetStyleColorVec4(ImGuiCol_Text));
        imguiHelpTooltip(transportText);
    } else {
        transportClicked = ImGui::Button(transportText);
    }
    if (transportClicked) {
        /* Whichever way it goes, the player has now said what they want —
         * drop any claim we had on the transport. */
        s_reel.autoPaused = false;
        if (reelPlaying) {
            lvEmbedPause();
        } else {
            lvEmbedPlay();
        }
    }

    uint32_t curMs = 0, totalMs = 0;
    lvEmbedGetProgress(&curMs, &totalMs);

    /* Drop where the reel is sitting into the chat box, so the moment can be
     * talked about. Punctuation rather than a lang string, like the zoom
     * buttons: the token it writes is the caption. */
    if (chatTime) {
        ImGui::SameLine();
        if (ImGui::Button("@")) {
            lobbyChatInputAppendTime(curMs);
        }
    }

#if BOLO_RECAP_CLIP_GIF
    /* Recording mode: the GIF window (lobbyClipGifWindow, drawn after the
     * seek bar), the span on the seek bar, the crop frame and the GIF button
     * on each highlight row are drawn only while it is on. The button shows
     * pressed while the GIF window is open. Held still while a capture
     * runs: the capture's own window has the cancel control, and the
     * controls stay up until the capture ends whatever this says. */
    if (!s_reelPlain) {
        ImGui::SameLine();
        ImGui::BeginDisabled(lobbyClipGifActive());
        if (clipGifToggleButton("##reelrecmode", lobbyReelGifToolsShown(),
                                CLIP_GIF_GLYPH_CAMERA,
                                langGetText(STR_REEL_RECORD_MODE_TIP))) {
            clipGifModeToggle(&s_reel.clip, lobbyClipGifActive());
        }
        ImGui::EndDisabled();
    }
#endif

#if BOLO_REEL_SPAWN_VIEWER
    /* The round in the separate Log Viewer, with the rest of the reel's own
     * buttons. */
    if (!s_reelPlain) lobbyReelSpawnButton(cs);
#endif

    lobbyReelViewButtons(gifTakes2d, scene3d != NULL);

    /* Seek slider shares the transport row with Play/Pause and takes the rest
     * of the width. Times are the presented window's, which with the lobby
     * hidden is the round itself. */
    ImGui::SameLine();
    if (!s_reel.seeking) {
        s_reel.seekRatio = (totalMs > 0) ? ((float)curMs / (float)totalMs) : 0.0f;
        if (s_reel.seekRatio > 1.0f) s_reel.seekRatio = 1.0f;
        /* Idle: the applied value is wherever the reel actually is, so the
         * next drag measures its first step from the truth. */
        s_reel.seekApplied = s_reel.seekRatio;
    }
    unsigned curSecs = (unsigned)(curMs / 1000u);
    char seekLabel[48];
    if (totalMs > 0) {
        unsigned totalSecs = (unsigned)(totalMs / 1000u);
        snprintf(seekLabel, sizeof(seekLabel), "%02u:%02u / %02u:%02u",
                 curSecs / 60u, curSecs % 60u, totalSecs / 60u, totalSecs % 60u);
    } else {
        snprintf(seekLabel, sizeof(seekLabel), "%02u:%02u / --:--",
                 curSecs / 60u, curSecs % 60u);
    }
    ImGui::PushItemWidth(-1);
    /* Shift and a drag: the value comes from lobbyReelFineDragUpdate and the
     * slider is only drawn. */
    ImGuiSliderFlags seekFlags = ImGuiSliderFlags_NoRoundToFormat;
    if (lobbyReelFineDragUpdate(ImGui::GetID("##ReelSeek"), curMs, totalMs)) {
        seekFlags |= ImGuiSliderFlags_ReadOnly;
    }
    /* NoRoundToFormat is essential: seekLabel is a pre-rendered string
     * ("01:12 / 04:30"), not a numeric printf format. Without the flag ImGui
     * rounds the dragged value by round-tripping it through that label, which
     * parses back to 0 and pins every seek to the start of the log. */
    const bool seekChanged =
        ImGui::SliderFloat("##ReelSeek", &s_reel.seekRatio, 0.0f, 1.0f,
                           seekLabel, seekFlags);
    {
        /* As ImGui's own slider has it: two pixels at each end, and the
         * handle is all on the bar. */
        const float bar = ImGui::GetItemRectSize().x - 4.0f;
        const float grab = ImGui::GetStyle().GrabMinSize;
        s_reelSeekUsablePx = bar - ((grab < bar) ? grab : bar);
    }
#if BOLO_RECAP_CLIP_GIF
    /* The slider's frame, for the GIF's span drawn over it below. */
    const ImVec2 seekMin = ImGui::GetItemRectMin();
    const ImVec2 seekMax = ImGui::GetItemRectMax();
#endif
    /* A read-only slider reports no change: a drag that is measured from an
     * anchor starts the scrub by being held. */
    if (seekChanged || (s_reelFineDrag.on && ImGui::IsItemActive())) {
        if (!s_reel.seeking) {
            /* Freeze playback for the scrub instead of letting every applied
             * seek pause and resume it — lvEmbedSeekRatio does that by
             * removing and re-adding the two SDL playback timers, which is
             * not something to do sixty times a second. */
            s_reel.seeking        = true;
            s_reel.seekWasPlaying = lvEmbedIsPlaying();
            if (s_reel.seekWasPlaying) lvEmbedPause();
            s_reel.seekAppliedMs  = 0;
        }
    }
    /* Live scrub: the tanks follow the handle as it is dragged, not only when
     * it is dropped.
     *
     * The two directions cost very different amounts. A seek restores the
     * newest snapshot at or before the target and re-decodes forward to it at
     * 20 ms of log per tick, and a round carries essentially one snapshot — at
     * its start — so a naive per-frame seek re-decoded the whole round every
     * frame, which is what made this release-only. Forward seeks no longer pay
     * that: lv_screenSeekToAbsoluteMs now continues the decode from where it
     * already stands, so dragging right costs only the ticks the handle
     * crossed since the last frame and can run every frame. Dragging left
     * still has to rewind through the snapshot, so it is throttled and only
     * the newest seek in a burst is paid for.
     *
     * The release below always applies the exact dropped value, so where it
     * lands is never a throttled approximation. */
    if (s_reel.seeking && ImGui::IsItemActive()) {
        Uint64 nowMs = SDL_GetTicks();
        bool   apply = false;
        if (s_reel.seekRatio > s_reel.seekApplied) {
            apply = true;                       /* forward: incremental */
        } else if (s_reel.seekRatio < s_reel.seekApplied) {
            apply = (nowMs - s_reel.seekAppliedMs >= RECAP_SCRUB_BACK_MS);
        }
        if (apply) {
            lobbyReelSeekApply();
            s_reel.seekApplied   = s_reel.seekRatio;
            s_reel.seekAppliedMs = nowMs;
        }
    }
    /* IsItemDeactivated, not ...AfterEdit: this also has to un-pause, and a
     * release that ImGui does not count as an edit would otherwise leave the
     * reel frozen for good. */
    if (s_reel.seeking && ImGui::IsItemDeactivated()) {
        s_reel.seeking = false;
        /* Land exactly on the dropped value. A no-op when the last live apply
         * already got there — a forward seek to the current time decodes
         * nothing. */
        lobbyReelSeekApply();
        s_reel.seekApplied = s_reel.seekRatio;
        if (s_reel.seekWasPlaying) lvEmbedPlay();
        s_reel.seekWasPlaying = false;
    }
    if (!ImGui::IsItemActive()) {
        s_reelFineDrag.on = false;
    }
#if BOLO_RECAP_CLIP_GIF
    /* The GIF's span over the slider. A press or a drag on the slider moves
     * the span with it, round the slider's value, so the span and the
     * playhead stay together; the zoomed timeline above follows. Not while
     * a GIF is made. */
    if (lobbyReelGifToolsShown()) {
        if (s_reel.seeking && !lobbyClipGifActive()) {
            clipGifSpanCentre(&s_reel.clip,
                              (uint32_t)(s_reel.seekRatio * (float)totalMs),
                              totalMs);
        }
        clipGifSpanTint(seekMin, seekMax, &s_reel.clip, totalMs,
                        lobbyClipGifActive());
    }
#endif
    ImGui::PopItemWidth();

#if BOLO_RECAP_CLIP_GIF
    /* The GIF window: its own window over this row, so the row and the seek
     * bar stay as they are with recording mode off. */
    if (lobbyReelGifToolsShown()) {
        lobbyClipGifWindow(transportMin.x, transportMin.y, seekMax.x,
                           seekMax.y, cs);
    }
#endif

#if BOLO_REEL_SPAWN_VIEWER
    if (!s_reelPlain) lobbyReelSpawnMessage();
#endif

    s_reel.drawn = true;
}
#endif /* BOLO_LOBBY_REEL */
