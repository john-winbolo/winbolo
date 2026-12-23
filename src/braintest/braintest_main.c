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
 * Name:          BrainTest
 * Filename:      braintest_main.c
 * Purpose:
 *   Standalone brain debug viewer. Runs a ServerSim with
 *   bot(s) and renders the game with debug overlays for
 *   the brain's internal state: influence grid, danger
 *   grid, front line, and pathfinder route.
 *
 *   Usage:
 *     BrainTest [options]
 *
 *   Options:
 *     -brain PATH      Brain script (default: brains/GoalHunter)
 *     -noplayers N     Number of bot players (default: 1)
 *     -map PATH        Map file (default: built-in Everard Island)
 *     -follow N        Follow bot N with camera (default: 0)
 *
 *   Controls:
 *     Arrow keys       Scroll the map (free camera)
 *     Space            Pause / unpause
 *     Tab              Cycle followed bot
 *     1                Toggle influence overlay
 *     2                Toggle danger overlay
 *     3                Toggle front line overlay
 *     4                Toggle path overlay
 *     0                Toggle all overlays off
 *     +/-              Zoom in/out
 *     Scroll wheel     Zoom in/out
 *     F                Toggle free camera / follow mode
 *     Left click       Show A* cost + path to clicked tile (magenta)
 *     Right click      Clear click path overlay
 *
 *   This file uses bot_manager.h, brain_pathfinder.h,
 *   brain_overlay.h, braincore.h, and control_event.h directly.
 *   The "braintest" CMake profile in cmake/bolo_lib.cmake grants
 *   this access; see the profile's doc-comment for rationale.
 *********************************************************/

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <math.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "bolo_rand.h"
#include "global.h"
#include "../common/prefs.h"
#include "../common/crash_handler.h"
#include "../common/frame_fallback.h"
#include "everard_map.h"
#include "tank.h"
#include "players.h"
#include "allience.h"
#include "explosions.h"
#include "minesexp.h"
#include "control_event.h"
#include "brain_pathfinder.h"
#include "gui_message.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"
#include "bot_worker_pool.h"
#include "bot_manager.h"
#include "pool_render_host.h"
#include "game_sim.h"
#include "../server/server_lifecycle.h"
#include "../server/threads.h"
#include "../gui/sdl3/mapview.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/luabrainshandler.h"
#include "braincore.h"
#include "brain_overlay.h"
#include "brain_record_dij.h"
#include "brain_record.h"
#include "brain_record_ticks.h"
#include "braintest_loadbrowser.h"
#include "braintest_session_ticks.h"
#include "braintest_tank_dead.h"
#include <zlib.h>
#include "brain_record_io.h"
#include <time.h>
#include "braintest_viz_registry.h"
#include "braintest_vizwindow.h"
#include "braintest_panel_registry.h"
#include "braintest_panelwindow.h"
#include "braintest_panel_types.h"
#include "braintest_botwindow.h"
#include "braintest_mainimgui.h"
#include "braintest_shotsimpanel.h"
#include "braintest_shotsim_poi_registry.h"
#include "braintest_vizdetail_registry.h"
#include "braintest_vizdetailwindow.h"
#include "braintest_pillcontrib_registry.h"
#include "gh_overlay_pillcontrib.h"
#include "brain_pathfinder.h"

/* Built-in text renderer lives in panelwindow.cpp (needs ImGui). */
void panelRenderText(int registry_idx, const char *body);
#include "../gui/clientmutex.h"
#include "../gui/lang.h"
#include "../logviewer/lv_pill_numbers.h" /* lvPillLabelLayout: where a number goes */
#include "../logviewer/lv_builder_draw.h"  /* lvBuilderDrawNumbers: the game's small digits */

/* ------------------------------------------------------------------ */
/* Globals needed by the engine                                        */
/* ------------------------------------------------------------------ */
bool isInMenu = FALSE;

/* ------------------------------------------------------------------ */
/* gameFront* stubs                                                    */
/* ------------------------------------------------------------------ */
void gameFrontGetPlayerName(char *pn) { strcpy(pn, "BrainTest"); }
void gameFrontSetPlayerName(char *pn) { (void)pn; }
void gameFrontSetAIType(aiType ait) { (void)ait; }
void gameFrontEnableRejoin(void) {}

time_t windowsGetTicks(void) { return (time_t)SDL_GetTicks(); }
time_t serverMainGetTicks(void) { return (time_t)SDL_GetTicks(); }

/* ------------------------------------------------------------------ */
/* Configuration                                                       */
/* ------------------------------------------------------------------ */

#define TICK_INTERVAL_MS   20   /* 50 Hz game tick */
#define DEFAULT_WINDOW_W  1280
#define DEFAULT_WINDOW_H   800
#define SCROLL_SPEED        4   /* map tiles per second of held arrow key */
#define MIN_ZOOM            1
#define MAX_ZOOM           16
#define CONTROL_BAR_HEIGHT 32   /* timeline scrubber strip at bottom */
#define MAX_RECORDING_FRAMES 90000

/* Sliding-window cap. Default = 3000 frames ≈ 60 sec @ 50 Hz; oldest
 * frames evicted in keyframe-aligned chunks once the buffer fills.
 * --record-all on the command line bumps this to MAX_RECORDING_FRAMES
 * (effectively unlimited — full session retained). Lower default
 * keeps memory bounded on multi-hour runs. */
static int g_recordingMaxFrames = 3000;

/* Set when a winbolods recording was loaded (-loadsession). Disables the
 * sliding-window eviction (so the whole recording, including the start, is
 * kept) and stops playback from snapping to the live sim at the end — there is
 * no live game to resume, just a frozen replay shell. */
static bool g_loadedSession = false;
static void btLoadPlayersSidecar(const char *btrPath);
/* Recorded Dijkstra box of a loaded session (brainrec v8): one block per
 * recording frame index, decoded on demand for the scrubbed frame. Empty in
 * a live run and for a v6 / v7 session, which then keep the old behaviour. */
static BrainRecDijStore g_dijStore;

/* Playback / live-replay speed presets, ms-per-tick. Lower = faster. */
static const int SPEED_PRESETS[] = {
    1, 2, 5, 10, 20, 40, 80, 150, 300, 500, 1000, 2000, 5000
};
#define NUM_SPEED_PRESETS (int)(sizeof(SPEED_PRESETS) / sizeof(SPEED_PRESETS[0]))
#define DEFAULT_SPEED_INDEX 4  /* 20ms = real-time 50Hz */

/* ------------------------------------------------------------------ */
/* Recording infrastructure (per-tick snapshot for timeline scrubber)  */
/*                                                                     */
/* Ported from optimize-perf branch. Per-tick captures the followed    */
/* bot's view of the world: map terrain + pathfinder grids + brainMap  */
/* with delta encoding (every KEYFRAME_INTERVAL frames is a full       */
/* keyframe; the others store only changed bytes vs. the previous      */
/* frame), plus tank/shell/base/pill snapshots and the per-panel JSON  */
/* the brain emitted that tick. Playback re-applies deltas onto a      */
/* shared playback* buffer that BrainTest's existing renderers read    */
/* from when app->playbackMode is on.                                  */
/* ------------------------------------------------------------------ */

#define KEYFRAME_INTERVAL 500   /* full snapshot every N frames */

typedef struct {
    uint32_t offset;
    uint8_t  oldVal;
    uint8_t  newVal;
} ByteDelta;

typedef struct {
    uint32_t offset;
    int16_t  oldVal;
    int16_t  newVal;
} GridDelta;

/* braintest's rewind frame capture needs the server-internal pill firing
 * speed, which the wire PillSnapshot no longer carries — keep a local frame
 * struct so capture/restore can round-trip speed. */
typedef struct {
    uint8_t x, y;
    uint8_t owner;
    uint8_t armour;
    uint8_t speed;
    uint8_t inTank;
} BtPillFrame;

typedef struct {
    uint32_t tick;
    bool     isKeyframe;

    /* Map terrain (256*256 bytes): keyframe carries fullMap, deltas
     * carry only changed bytes vs. previous frame. */
    BYTE      *fullMap;
    ByteDelta *mapDeltas;
    int        mapDeltaCount;

    /* Pathfinder grids — danger / influence / overlay (65536 entries
     * each). Same keyframe-or-delta pattern. */
    uint16_t  *fullDanger;
    GridDelta *dangerDeltas;
    int        dangerDeltaCount;
    int16_t   *fullInfluence;
    GridDelta *influenceDeltas;
    int        influenceDeltaCount;
    uint16_t  *fullOverlay;
    GridDelta *overlayDeltas;
    int        overlayDeltaCount;

    /* brainMap (fog of war) for the followed bot. */
    BYTE      *fullBrainMap;
    ByteDelta *brainMapDeltas;
    int        brainMapDeltaCount;

    /* Small game state — full copy every frame (cheap). */
    TankSnapshot      tanks[MAX_TANKS];
    uint8_t           tankCount;
    ShellSnapshot     snapShells[MAX_SNAPSHOT_SHELLS];
    uint8_t           shellCount;
    BaseSnapshot      snapBases[MAX_SNAPSHOT_BASES];
    uint8_t           baseCount;
    BtPillFrame       snapPills[MAX_SNAPSHOT_PILLS];
    uint8_t           pillCount;
    /* Per-player alliance bitmaps (brainrec v5). Applied to gs->plyrs->item[i]
     * .allie before render so pills/bases color by the followed bot's real
     * alliances — owner alone reads allies as enemy (red). */
    uint32_t          allie[MAX_TANKS];
    /* Which pills and bases are still on the map (brainrec v7): bit n set
     * means item n is there. A scenario's remove_pill / remove_base clears a
     * bit, and the render hides that item. A v6 file has no masks; every bit
     * is set, so nothing is hidden. */
    uint32_t          pillsOnMap;
    uint32_t          basesOnMap;

    /* Camera + brain perf for the HUD. */
    WORLD viewCenterX, viewCenterY;
    float thinkMs;

    /* Goal info for scrubber tick markers. The scrubber detects
     * replan ticks by diffing consecutive frames' goal info, so no
     * explicit wasReplan flag — BrainGoalInfo doesn't carry one. */
    BrainGoalInfo goalInfo;
    bool          goalInfoValid;

    /* Per-panel JSON the brain returned this tick, indexed by panel
     * registry idx. NULL = panel didn't exist or wasn't polled this
     * frame. Owned by the frame; freed in recordingFreeFrame. */
    char *recordedPanels[PANEL_REG_MAX];

    /* Brain-emitted overlay commands captured per active bot. Without
     * this, scrubbing back would show whatever the brain has emitted
     * MOST RECENTLY (live) — not what it emitted at the scrubbed
     * tick. Stored per-bot so Tab-switching followBot during playback
     * still pulls the right bot's overlays. */
    OverlayCmd *botOverlayCmds[MAX_TANKS];
    int         botOverlayCmdCount[MAX_TANKS];
    /* Diagnostic: set when the followed bot's overlays this frame were
     * inherited from the previous frame (captured buffer was empty —
     * see the INHERIT-ON-EMPTY note in recordingCapture). */
    int         _vizInheritedFollow;

    /* A* / Dijkstra path snapshot for the green key-4 overlay. */
    int *pathX;
    int *pathY;
    int  pathLen;

    /* Shot-sim POI poll results captured at this tick. The shot-sim
     * panel polls POIs via Lua against the followed bot's live state;
     * playback re-uses these recorded values so the buttons reflect
     * what the bot would have shown at the scrubbed tick instead of
     * the current live state. Indexed by POI registry slot. */
    struct {
        int32_t wx;
        int32_t wy;
        bool    ok;
    } shotSimPois[SHOTSIM_POI_REG_MAX];
    uint8_t shotSimPoiCount;  /* slots populated this frame */

    /* viz_detail registry snapshot (clickable map primitives the
     * brain registered this tick with rich body text). Without
     * recording this, the inspector dialog goes blank during
     * playback because the brain isn't running. malloc'd per frame;
     * freed in recordingFreeFrame. */
    VizDetailEntry *vizDetails;
    int             vizDetailCount;

    /* pill_contrib registry snapshot (per-bot, per-pill, per-tile
     * danger contribution maps). Same scrub-back rationale as
     * vizDetails. Storage uses per-pill refcounted cells (see
     * PillContribCell below) so consecutive frames that have an
     * identical pill entry share one allocation. pcontrib is highly
     * stable tick-to-tick (changes only on pill death or anger
     * tick), so dedup typically saves >90% of this section's bytes.
     *
     * pillContribPtrs[bot] is either NULL or a malloc'd array of
     * `pillContribCounts[bot]` (const PillContribEntry *) pointers.
     * Each pointer either references a cell this frame owns (which
     * it will free when refcount hits 0) or one shared from an
     * earlier frame. */
    const PillContribEntry       **pillContribPtrs[PILLCONTRIB_MAX_BOTS];
    int                            pillContribCounts[PILLCONTRIB_MAX_BOTS];

    /* Strategic placement heatmap text snapshotted when the [8]
     * overlay is on; NULL otherwise (saves the Lua poll cost). */
    char *stratPlaceText;
} RecordingFrame;

typedef struct {
    RecordingFrame *frames;
    int             count;
    int             capacity;

    /* Previous-frame state for computing deltas. */
    BYTE     *prevMap;
    uint16_t *prevDanger;
    int16_t  *prevInfluence;
    uint16_t *prevOverlay;
    BYTE     *prevBrainMap;
    bool      hasPrev;

    /* Reconstructed playback buffers — populated by
     * recordingReconstructMap before each playback render pass. */
    BYTE     *playbackMap;
    uint16_t *playbackDanger;
    int16_t  *playbackInfluence;
    uint16_t *playbackOverlay;
    BYTE     *playbackBrainMap;
    int       playbackMapFrame;  /* frame the playback buffers reflect */
} RecordingBuffer;

/* ------------------------------------------------------------------ */
/* App state                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    ServerSim   *sim;
    bool         simValid;
    SDL_Window  *window;
    SDL_Renderer*renderer;
    SDL_Texture *tilesTex;

    /* Camera (world coords) */
    WORLD        viewCenterX;
    WORLD        viewCenterY;
    bool         freeCamera;     /* true = arrow keys, false = follow bot */
    BYTE         followBot;      /* bot slot to follow */

    /* Map bounds */
    int          mapMinX, mapMinY, mapMaxX, mapMaxY;

    /* Simulation */
    BYTE         numBots;
    bool         paused;
    int          zoomFactor;

    /* Native overlay toggles live in the viz registry alongside
     * brain-registered ones — single source of truth, single INI.
     * We cache each native's registry idx at startup so number-key
     * handlers and renderers can flip / read in O(1) without a
     * string lookup. -1 if registration failed. */
    int          regIdxInfluence;
    int          regIdxDanger;
    int          regIdxFrontLine;
    int          regIdxPath;
    int          regIdxFog;
    int          regIdxValues;
    int          regIdxDijkstra;
    int          regIdxCostTo;
    int          regIdxShellHitbox;
    int          regIdxStratPlace;
    char        *stratPlaceText;    /* cached Lua heatmap string; freed when overlay turns off */
    /* Dijkstra heatmap (7 key) — which slate the UI displays. The
     * brain runs up to DIJKSTRA_NUM_SLATES (4) parallel searches
     * with different parameters; Shift+7 cycles which one is on
     * screen. Wrapped at the slate count. */
    int          dijViewSlate;

    /* cost_to heatmap (5 key). Computed off-thread on a cloned
     * pathfinder so a 16k-budget radial sweep doesn't stall the
     * sim. Grid = -1 (uncomputed), >= BT_COST_INF_THRESHOLD
     * (unreachable / over budget), otherwise the actual cost.
     * Shift+5 lowers danger weight to 0.1 to match the pill-cost
     * estimator. The mutex serializes worker writes against the
     * renderer's per-frame read — a torn float read is technically
     * UB even though aligned 4-byte stores are atomic on x86. */
    float       *costToGrid;
    int          costToTankMX, costToTankMY;
    SDL_Thread  *costToThread;
    SDL_Mutex   *costToMutex;
    bool         costToAbort;
    bool         showHUD;          /* status bar + legend (toggle with H) */
    bool         showShortcuts;    /* keyboard-shortcut help overlay (F1) */
    /* shift-2 cycles through pill_contrib overlays one pill at a time.
     * 0 = off; 1..pillContribCount() selects that pill (1-based for
     * easy keyboard cycling). */
    int          pillContribSel;

    /* Overlay texture (256x256 RGBA, updated once per game tick) */
    SDL_Texture *overlayTex;
    uint32_t     overlayTick;   /* sim tick when overlay was last updated */
    int          overlayFollowBot; /* followBot the cached texture was built for (-1 = none) */
    bool         overlayDirty;  /* force update on toggle change */

    /* Cached path (tracePath only works when A* status==1) */
    int          cachedPath_x[2048];
    int          cachedPath_y[2048];
    int          cachedPathLen;

    /* Debug pathfinder (for click-to-cost, independent of brain's PF) */
    BrainPathfinder *debugPF;

    /* Mouse / drag-to-pan state */
    bool         dragging;              /* middle or right drag active */
    bool         rightDown;             /* right button is held */
    bool         rightDragged;          /* right button moved (drag vs click) */
    float        dragLastX, dragLastY;  /* last drag screen position */

    /* Mouse / click-to-cost state */
    float        mouseX, mouseY;        /* screen coords */
    int          hoverMX, hoverMY;      /* map tile under cursor */
    int          hoverWX, hoverWY;      /* full-precision wu (1/256 tile) */
    bool         hoverValid;

    bool         clickActive;           /* a click-cost query is active */
    int          clickMX, clickMY;      /* clicked tile */
    float        clickCost;             /* A* or estimate cost tank → click */
    float        clickEstCost;          /* linear estimate cost (same as brain uses) */
    int          clickPath_x[2048];     /* traced path to clicked tile */
    int          clickPath_y[2048];
    int          clickPathLen;

    /* Goal info (refreshed per tick) */
    BrainGoalInfo goalInfo;
    bool         goalInfoValid;
    float        targetCost;            /* A* cost to current goal target */
    float        targetEstCost;         /* linear estimate (what brain uses for ranking) */

    /* V dialog (visualizations checkbox list) — separate SDL window
     * with its own ImGui context. Created on first 'V' press. */
    SDL_Window  *vizWindow;
    SDL_Renderer*vizRenderer;

    /* P dialog (panel/text dump tabs) — same shape as V, separate
     * window + ImGui context. Tabs come from the panel registry
     * which the brain populates via braintest_panel_register. */
    SDL_Window  *panelWindow;
    SDL_Renderer*panelRenderer;

    /* X-key bare-screen mode: short-circuits all viz overlays except
     * the always-visible HUD-resources overlay. Pressing X again
     * lifts it; the per-id checkbox states are untouched. */
    bool         vizSuppressActive;

    /* Manual control mode (M key). When on, the keyboard talks to
     * the brain via two optional Lua hooks the brain may implement:
     *   brain.set_manual_mode(int)         — flag flipped by M key
     *   brain.manual_key(role_name, bool)  — Forward/Backward/Left/
     *     Right/Shoot/LayMine down/up. Role names are derived from
     *     the user's WinBolo key bindings (loaded from the same INI
     *     the main game uses), so the brain doesn't have to care
     *     what physical key the user has configured.
     * Brains that don't implement them ignore the messages; the
     * flag still flips C-side so callers can query app.manualControl. */
    bool         manualControl;
    /* SDL_Scancode values, loaded from the preferences document [KEYS]
     * section at startup. Defaults match the original Mac WinBolo bindings
     * (E forward, D backward, S left, F right). */
    int          keyForward;
    int          keyBackward;
    int          keyLeft;
    int          keyRight;
    int          keyShoot;
    int          keyLayMine;

    /* Ring buffer of the followed bot's last N think-times (ms),
     * captured once per game tick. The CPU-use graph in the top-
     * right HUD plots these as bars so spikes / steady-state
     * trends are visible at a glance. `cpuHistHead` is the index
     * of the next slot to write; the array holds at most
     * CPU_HIST_BARS samples (oldest is overwritten). */
#define CPU_HIST_BARS 200
    float        cpuHist[CPU_HIST_BARS];
    int          cpuHistCount;   /* 0..CPU_HIST_BARS, capped at the buffer size */
    int          cpuHistHead;    /* next-write index, wraps mod CPU_HIST_BARS */

    /* Timeline recording + playback (stage 4).
     *  - recording captures full game state per tick (map, grids,
     *    tanks, shells, bases, pills) plus the brain's per-panel
     *    JSON output. Memory-bounded via delta encoding for the
     *    256x256 grids.
     *  - playbackMode flips the entire renderer over to reading
     *    from a reconstructed snapshot of frame `playbackFrame`
     *    instead of the live sim. Toggling viz in playback works
     *    because the renderers read live viz flags but draw against
     *    the patched-in snapshot data.
     *  - scrubbing is true while the user has the timeline thumb
     *    grabbed; the main loop steers playbackFrame from the mouse
     *    instead of advancing it. */
    RecordingBuffer recording;
    bool         playbackMode;
    int          playbackFrame;
    bool         scrubbing;
    /* Speed control — index into SPEED_PRESETS. Affects both live
     * tick rate and playback frame-step rate. */
    int          speedIndex;

    /* Shot-sim result — owned by main, populated by the panel's
     * Run callback. Drawn over the live map by appRenderOverlay. */
    BrainShotTile shotTiles[8192];
    int           shotTileCount;
    bool          shotHasResult;
    int           shotOriginWX, shotOriginWY;
    int           shotTargetWX, shotTargetWY;
    int           shotShooterType;
    /* (goalInfo / goalInfoValid live higher up in the struct already
     * — they're refreshed per tick before recordingCapture and the
     * scrubber's goal-change tick markers read from the captured
     * frames, not the live cache.) */
} BrainTestApp;

/* Common "is this cost infinite?" cutoff for the heatmap renderers.
 * Real path costs top out around the low thousands; brain_pathfinder
 * uses COST_INF = 1e30f, and brainPathfinderCostTo treats anything
 * past `budget` as effectively unreachable. Anything above 1e20 is
 * unambiguously a sentinel, regardless of which API produced it. */
#define BT_COST_INF_THRESHOLD 1e20f

/* Registry-backed accessor + flip for the native toggles. Returns
 * false if the row hasn't been registered (shouldn't happen — we
 * register them all at startup; a -1 here usually means the registry
 * is full or duplicate-id collision logged at startup). */
static bool vizFlag(int idx) {
    const VizRegistryEntry *e = vizRegistryGet(idx);
    return e ? e->is_on : false;
}
static void vizFlagFlip(int idx) {
    VizRegistryEntry *e = vizRegistryGetMutable(idx);
    if (e) e->is_on = !e->is_on;
}

static volatile bool appQuit = FALSE;

/* ────────────────────────────────────────────────────────────── */
/* Recording (per-tick capture) + playback reconstruction.        */
/* All ported from optimize-perf branch. See struct comment above */
/* for the design overview.                                        */
/* ────────────────────────────────────────────────────────────── */

/* Forward decl — defined alongside the shot-sim panel callbacks below.
 * Needed here because recordingCapture polls every POI per tick. */
static bool shotSimPoiPollLive(int idx, BrainTestApp *app, int *outWX, int *outWY);

static void recordingInit(RecordingBuffer *rb) {
    memset(rb, 0, sizeof(*rb));
    rb->playbackMapFrame = -1;
    int mapSz  = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    int gridSz = 65536;
    rb->prevMap          = (BYTE *)calloc(mapSz, 1);
    rb->prevDanger       = (uint16_t *)calloc(gridSz, sizeof(uint16_t));
    rb->prevInfluence    = (int16_t  *)calloc(gridSz, sizeof(int16_t));
    rb->prevOverlay      = (uint16_t *)calloc(gridSz, sizeof(uint16_t));
    rb->prevBrainMap     = (BYTE *)calloc(mapSz, 1);
    rb->playbackMap      = (BYTE *)calloc(mapSz, 1);
    rb->playbackDanger   = (uint16_t *)calloc(gridSz, sizeof(uint16_t));
    rb->playbackInfluence= (int16_t  *)calloc(gridSz, sizeof(int16_t));
    rb->playbackOverlay  = (uint16_t *)calloc(gridSz, sizeof(uint16_t));
    rb->playbackBrainMap = (BYTE *)calloc(mapSz, 1);
}

/* Refcount-headered pcontrib cell. Frames that captured the same
 * pill entry (unchanged content) share one cell across all of them;
 * we free when the last frame referencing it goes away.
 *
 * Layout: refcount lives BEFORE the PillContribEntry so callers can
 * still use a plain `const PillContribEntry *` everywhere. cell_of()
 * recovers the cell pointer from an entry pointer via offsetof. */
typedef struct {
    int              refcount;
    PillContribEntry entry;
} PillContribCell;

static inline PillContribCell *pcontrib_cell_of(const PillContribEntry *e) {
    return (PillContribCell *)((char *)e - offsetof(PillContribCell, entry));
}

/* Drop one reference to each cell pointed to by pillContribPtrs[b][*]
 * and free the per-bot pointer array. Called from recordingFreeFrame
 * and as part of the truncate-tail path. */
static void recordingReleasePcontrib(RecordingFrame *f) {
    for (int b = 0; b < PILLCONTRIB_MAX_BOTS; b++) {
        const PillContribEntry **arr = f->pillContribPtrs[b];
        if (!arr) continue;
        int n = f->pillContribCounts[b];
        for (int i = 0; i < n; i++) {
            const PillContribEntry *e = arr[i];
            if (!e) continue;
            PillContribCell *c = pcontrib_cell_of(e);
            if (--c->refcount <= 0) free(c);
        }
        free(arr);
        f->pillContribPtrs[b] = NULL;
        f->pillContribCounts[b] = 0;
    }
}

static void recordingFreeFrame(RecordingFrame *f) {
    free(f->fullMap);
    free(f->mapDeltas);
    free(f->fullDanger);
    free(f->dangerDeltas);
    free(f->fullInfluence);
    free(f->influenceDeltas);
    free(f->fullOverlay);
    free(f->overlayDeltas);
    free(f->fullBrainMap);
    free(f->brainMapDeltas);
    for (int i = 0; i < PANEL_REG_MAX; i++) free(f->recordedPanels[i]);
    for (int i = 0; i < MAX_TANKS; i++) free(f->botOverlayCmds[i]);
    free(f->pathX);
    free(f->pathY);
    free(f->vizDetails);
    recordingReleasePcontrib(f);
    SDL_free(f->stratPlaceText);
    memset(f, 0, sizeof(*f));
}

static void recordingDestroy(RecordingBuffer *rb) {
    for (int i = 0; i < rb->count; i++) recordingFreeFrame(&rb->frames[i]);
    free(rb->frames);
    free(rb->prevMap);
    free(rb->prevDanger);
    free(rb->prevInfluence);
    free(rb->prevOverlay);
    free(rb->prevBrainMap);
    free(rb->playbackMap);
    free(rb->playbackDanger);
    free(rb->playbackInfluence);
    free(rb->playbackOverlay);
    free(rb->playbackBrainMap);
    memset(rb, 0, sizeof(*rb));
    rb->playbackMapFrame = -1;
}

/* recordingCapture lives further down (near pushVizStateToBots) —
 * it touches BrainTestApp fields that aren't visible up here yet. */

/* Reconstruct rb->playbackMap / playbackDanger / playbackInfluence
 * / playbackOverlay / playbackBrainMap to the state at frame
 * `targetFrame`. Walks back to the nearest keyframe at or before
 * targetFrame, then applies deltas forward. Idempotent — bails
 * early if the buffers already reflect targetFrame. */
static void recordingReconstructMap(RecordingBuffer *rb, int targetFrame) {
    if (targetFrame < 0 || targetFrame >= rb->count) return;
    if (rb->playbackMapFrame == targetFrame) return;

    int kf = targetFrame;
    while (kf >= 0 && !rb->frames[kf].isKeyframe) kf--;
    if (kf < 0) return;

    int mapSz  = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    int gridSz = 65536;
    if (rb->frames[kf].fullMap)
        memcpy(rb->playbackMap, rb->frames[kf].fullMap, mapSz);
    if (rb->frames[kf].fullDanger)
        memcpy(rb->playbackDanger, rb->frames[kf].fullDanger,
               gridSz * sizeof(uint16_t));
    else
        memset(rb->playbackDanger, 0, gridSz * sizeof(uint16_t));
    if (rb->frames[kf].fullInfluence)
        memcpy(rb->playbackInfluence, rb->frames[kf].fullInfluence,
               gridSz * sizeof(int16_t));
    else
        memset(rb->playbackInfluence, 0, gridSz * sizeof(int16_t));
    if (rb->frames[kf].fullOverlay)
        memcpy(rb->playbackOverlay, rb->frames[kf].fullOverlay,
               gridSz * sizeof(uint16_t));
    else
        memset(rb->playbackOverlay, 0, gridSz * sizeof(uint16_t));
    if (rb->frames[kf].fullBrainMap)
        memcpy(rb->playbackBrainMap, rb->frames[kf].fullBrainMap, mapSz);
    else
        memset(rb->playbackBrainMap, 0xFF, mapSz);

    for (int i = kf + 1; i <= targetFrame; i++) {
        RecordingFrame *df = &rb->frames[i];
        for (int d = 0; d < df->mapDeltaCount; d++)
            rb->playbackMap[df->mapDeltas[d].offset] = df->mapDeltas[d].newVal;
        for (int d = 0; d < df->dangerDeltaCount; d++)
            rb->playbackDanger[df->dangerDeltas[d].offset] =
                (uint16_t)df->dangerDeltas[d].newVal;
        for (int d = 0; d < df->influenceDeltaCount; d++)
            rb->playbackInfluence[df->influenceDeltas[d].offset] =
                df->influenceDeltas[d].newVal;
        for (int d = 0; d < df->overlayDeltaCount; d++)
            rb->playbackOverlay[df->overlayDeltas[d].offset] =
                (uint16_t)df->overlayDeltas[d].newVal;
        for (int d = 0; d < df->brainMapDeltaCount; d++)
            rb->playbackBrainMap[df->brainMapDeltas[d].offset] =
                df->brainMapDeltas[d].newVal;
    }
    rb->playbackMapFrame = targetFrame;
}

/* ================================================================== */
/* Session loading: read a winbolods brainrec.btr (zstd or gzip) into */
/* recording buffer so the existing playback/scrub machinery replays   */
/* it. See src/bolo/brain_record.c and src/bolo/public/brain_record.h  */
/* for the on-disk format, and BRAINREC_VERSION for the one version    */
/* this build reads.                                                   */
/* ================================================================== */

/* Set when a read or skip comes back short: the file ended, or it could
 * not be read or decoded. A .btr can come from another computer, so every
 * count in it is untrusted; the loaders clear this before they start and
 * test it in every loop whose count comes from the file, so a file that
 * claims more records than it holds stops the loop at its end. */
static bool g_btReadShort = false;

static void bt_gz_read(BrainRecIn *g, void *dst, size_t n) {
    if (brainRecInRead(g, dst, n) != n) g_btReadShort = true;
}
static void bt_gz_skip(BrainRecIn *g, uint64_t n) {
    if (!brainRecInSkip(g, n)) g_btReadShort = true;
}

static uint8_t  bt_gz_u8 (BrainRecIn *g){ uint8_t v=0;  bt_gz_read(g,&v,1); return v; }
static uint16_t bt_gz_u16(BrainRecIn *g){ uint16_t v=0; bt_gz_read(g,&v,2); return v; }
static uint32_t bt_gz_u32(BrainRecIn *g){ uint32_t v=0; bt_gz_read(g,&v,4); return v; }
static float    bt_gz_f32(BrainRecIn *g){ float v=0;    bt_gz_read(g,&v,4); return v; }

/* The longest JSON blob (the legend, a bot's pool data) a .btr may hold.
 * The recorder's own blobs are a few KB. */
#define BT_BLOB_MAX (16u * 1024u * 1024u)

/* The most overlay commands one bot's block in one frame may hold: four
 * for every square of the map. A brain that draws a value on every square
 * writes one per square. A larger count is damage, and it would make the
 * loader reserve room for it before reading a byte. */
#define BT_OVERLAY_CMDS_MAX (4u * MAP_ARRAY_SIZE * MAP_ARRAY_SIZE)

/* Bytes in the terrain map; a map delta offset must be below this. */
#define BT_MAP_BYTES ((uint32_t)MAP_ARRAY_SIZE * (uint32_t)MAP_ARRAY_SIZE)

/* Read a len-byte blob and end it with a NUL. NULL when len is over
 * BT_BLOB_MAX, memory runs out, or the file ends first. */
static char *bt_gz_blob(BrainRecIn *g, uint32_t len) {
    char *p;
    if (len > BT_BLOB_MAX) return NULL;
    p = (char *)malloc((size_t)len + 1u);
    if (p == NULL) return NULL;
    if (brainRecInRead(g, p, len) != len) {
        g_btReadShort = true;
        free(p);
        return NULL;
    }
    p[len] = '\0';
    return p;
}

/* Peek a session header (+ first frame) to learn the map name and how many
 * bot slots it used — needed BEFORE the sim/bots are created at startup.
 * Returns true on a valid, version-matching brainrec.btr. */
static bool btPeekSession(const char *path, char mapNameOut[64], int *numBotsOut,
                          bool deepScan) {
    BrainRecIn *g = brainRecInOpen(path);
    if (!g) return false;
    BrainRecHeader hdr;
    if (brainRecInRead(g, &hdr, sizeof hdr) != sizeof hdr
        || !brainRecMagicMatches(&hdr)) { brainRecInClose(g); return false; }
    if (!brainRecVersionReadable(&hdr)) {
        /* Say which version it is rather than reading it: the frame bodies
           of a file older than v6 are raw snapshot structs of a different
           size, so there is nothing to salvage by trying. */
        fprintf(stderr, "%s: brainrec version %u, this build reads v%u to v%u — "
                        "record the session again\n",
                path, (unsigned)hdr.version, (unsigned)BRAINREC_VERSION_MIN_READ,
                (unsigned)BRAINREC_VERSION);
        brainRecInClose(g);
        return false;
    }
    if (mapNameOut) { memcpy(mapNameOut, hdr.mapName, 64); mapNameOut[63] = '\0'; }
    g_btReadShort = false;
    uint32_t llen = bt_gz_u32(g);
    if (llen) bt_gz_skip(g, llen);
    /* Bot roster: shallow scan reads the FIRST frame only (cheap — good
     * enough for the session browser's count column). deepScan walks
     * EVERY frame and unions the slots: bots that only exist mid-game
     * (a scenario's spawn_bot waves) are invisible in frame 0, and
     * sizing playback off the first frame locked the followed-bot cycle
     * out of the enemy team entirely. */
    int maxSlot = -1;
    /* A count over its limit, or a file that ends early, stops the scan:
     * the slots seen up to there are the answer. btLoadSession refuses
     * the same frame. */
    uint32_t fm = bt_gz_u32(g);
    while (fm == BRAINREC_FRAME_MAGIC && !g_btReadShort) {
        bool bad = false;
        bt_gz_u32(g); /* tick */
        uint8_t tc = bt_gz_u8(g); bt_gz_skip(g, (uint64_t)tc * sizeof(TankSnapshot));
        uint8_t sc = bt_gz_u8(g); bt_gz_skip(g, (uint64_t)sc * sizeof(ShellSnapshot));
        uint8_t bc = bt_gz_u8(g); bt_gz_skip(g, (uint64_t)bc * sizeof(BaseSnapshot));
        uint8_t pc = bt_gz_u8(g); bt_gz_skip(g, (uint64_t)pc * sizeof(PillSnapshot));
        uint8_t kf = bt_gz_u8(g);
        if (kf) bt_gz_skip(g, BT_MAP_BYTES);
        else {
            uint32_t nd = bt_gz_u32(g);
            if (nd > BT_MAP_BYTES) break;
            bt_gz_skip(g, (uint64_t)nd * 5);
        }
        uint8_t nbot = bt_gz_u8(g);
        for (int b = 0; b < nbot && !g_btReadShort; b++) {
            uint8_t slot = bt_gz_u8(g);
            /* A slot past the tank table is damage, not a bot. */
            if (slot < MAX_TANKS && slot > maxSlot) maxSlot = slot;
            bt_gz_skip(g, 4);                 /* thinkMs */
            bt_gz_skip(g, 32 + 12 + 32);      /* goalinfo head */
            uint16_t nc = bt_gz_u16(g); bt_gz_skip(g, (uint64_t)nc * sizeof(BrainRecCandidate));
            uint32_t oc = bt_gz_u32(g);
            if (oc > BT_OVERLAY_CMDS_MAX) { bad = true; break; }
            for (uint32_t k = 0; k < oc && !g_btReadShort; k++) {     /* packed overlay: 28 + textLen */
                bt_gz_skip(g, 27);
                uint8_t tl = bt_gz_u8(g);
                if (tl) bt_gz_skip(g, tl);
            }
            uint32_t pl = bt_gz_u32(g); if (pl) bt_gz_skip(g, pl);
        }
        if (bad || g_btReadShort) break;
        bt_gz_skip(g, MAX_TANKS * 4);   /* v5 per-player alliance words */
        if (hdr.version >= 7u) bt_gz_skip(g, 8);   /* v7 on-map masks */
        if (hdr.version >= 8u) {                          /* v8 Dijkstra box */
            uint32_t dl = bt_gz_u32(g);
            if (dl) bt_gz_skip(g, dl);
        }
        if (!deepScan) break;
        fm = bt_gz_u32(g);
    }
    brainRecInClose(g);
    if (numBotsOut) *numBotsOut = (maxSlot >= 0) ? maxSlot + 1 : 1;
    return true;
}

/* Read the whole brainrec.btr into app->recording and enter playback. The sim
 * must already exist with the recorded map + bot slots (so pill/base counts and
 * per-bot overlay buffers/panels line up — set up at startup from btPeekSession).
 * Returns the number of frames loaded, or -1 on failure. */
/* Draw a load-progress bar with raw SDL (the main loop / ImGui isn't running
 * yet — btLoadSession blocks before it). Pumps events so the window stays
 * responsive and the close button (X) can cancel. Returns false if the user
 * asked to quit. pct < 0 => indeterminate (size unknown). */
static bool btDrawLoadProgress(BrainTestApp *app, double pct, int frames) {
    if (!app->renderer || !app->window) return true;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) return false;
    }
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(app->renderer, &w, &h);
    if (w <= 0 || h <= 0) { w = 1280; h = 720; }
    SDL_SetRenderDrawColor(app->renderer, 18, 18, 24, 255);
    SDL_RenderClear(app->renderer);
    float bw = (float)w * 0.6f, bh = 26.0f;
    float bx = ((float)w - bw) * 0.5f, by = ((float)h - bh) * 0.5f;
    SDL_SetRenderDrawColor(app->renderer, 40, 40, 52, 255);
    SDL_FRect track = { bx, by, bw, bh };
    SDL_RenderFillRect(app->renderer, &track);
    if (pct >= 0.0) {
        double p = pct > 100.0 ? 100.0 : pct;
        SDL_SetRenderDrawColor(app->renderer, 72, 162, 232, 255);
        SDL_FRect fill = { bx, by, (float)(bw * p / 100.0), bh };
        SDL_RenderFillRect(app->renderer, &fill);
    }
    SDL_SetRenderDrawColor(app->renderer, 95, 95, 120, 255);
    SDL_FRect outline = { bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f };
    SDL_RenderRect(app->renderer, &outline);
    SDL_RenderPresent(app->renderer);
    char title[128];
    if (pct >= 0.0)
        SDL_snprintf(title, sizeof title,
                     "BrainTest - Loading recording... %d%%  (%d frames)",
                     (int)(pct + 0.5), frames);
    else
        SDL_snprintf(title, sizeof title,
                     "BrainTest - Loading recording...  (%d frames)", frames);
    SDL_SetWindowTitle(app->window, title);
    return true;
}

/* The highest last-frame tick btLoadProfileTicks builds its tick table
 * for: 24 hours at 100 ticks a second. */
#define BT_PROFILE_TICK_MAX (24u * 60u * 60u * 100u)

/* Load winbolods profiling: performance.ticks.log holds, per tick+bot, the
 * exact get_capacity_state_json() the live "Y" (Capacity tiers) panel renders.
 * Inject each line's `data` object into the matching frame's recordedPanels slot
 * for that bot's tier panel, so playback shows the recorded tiers. Heavy debug
 * to stderr so a failed load is obvious. */
static void btLoadProfileTicks(BrainTestApp *app, const char *btrPath) {
    char dir[1024];
    SDL_strlcpy(dir, btrPath, sizeof dir);
    char *sl = strrchr(dir, '/');
    char *bs = strrchr(dir, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl) *sl = '\0'; else SDL_strlcpy(dir, ".", sizeof dir);
    char perfPath[1200];
    SDL_snprintf(perfPath, sizeof perfPath, "%s/performance.ticks.log", dir);

    int tierPanelForBot[MAX_TANKS];
    for (int i = 0; i < MAX_TANKS; i++) tierPanelForBot[i] = -1;
    for (int pi = 0; pi < panelRegistryCount(); pi++) {
        const PanelRegistryEntry *e = panelRegistryGet(pi);
        if (e && e->lua_expr[0] && strstr(e->lua_expr, "get_capacity_state_json")
            && e->bot_owner >= 0 && e->bot_owner < MAX_TANKS) {
            tierPanelForBot[e->bot_owner] = pi;
        }
    }

    FILE *fp = fopen(perfPath, "rb");
    if (!fp) {
        fprintf(stderr, "Load session: no tier profiling (performance.ticks.log absent)\n");
        return;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) { fclose(fp); return; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); fprintf(stderr, "Load session: tier profiling skipped (OOM, %ld bytes)\n", sz); return; }
    size_t rd = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[rd] = '\0';

    RecordingBuffer *rb = &app->recording;
    if (rb->count <= 0) { free(buf); return; }

    /* The tick comes from the .btr, so it is untrusted. frameForTick has
     * one entry per tick up to the last frame's, so refuse a tick past
     * BT_PROFILE_TICK_MAX: 24 hours at 100 ticks a second, an array of
     * about 35 MB. */
    uint32_t maxTick = rb->frames[rb->count - 1].tick;
    if (maxTick > BT_PROFILE_TICK_MAX) {
        fprintf(stderr, "Load session: tier profiling skipped (last frame's tick %u "
                        "is over %u)\n", (unsigned)maxTick, (unsigned)BT_PROFILE_TICK_MAX);
        free(buf);
        return;
    }
    int *frameForTick = (int *)malloc((size_t)(maxTick + 1u) * sizeof(int));
    if (!frameForTick) {
        fprintf(stderr, "Load session: tier profiling skipped (OOM, %u ticks)\n",
                (unsigned)maxTick + 1u);
        free(buf);
        return;
    }
    for (uint32_t t = 0; t <= maxTick; t++) frameForTick[t] = -1;
    for (int fi = 0; fi < rb->count; fi++) {
        uint32_t t = rb->frames[fi].tick;
        if (t <= maxTick) frameForTick[t] = fi;
    }

    long lines = 0, assigned = 0;
    int minT = 0x7fffffff, maxT = -1;
    char *p = buf;
    while (*p) {
        char *eol = strchr(p, '\n');
        size_t linelen = eol ? (size_t)(eol - p) : strlen(p);
        /* Terminate THIS line so the sscanf()/strstr() below stay O(linelen).
         * Without it they scan to the buffer's trailing NUL — up to the whole
         * multi-hundred-MB file on every line — making the load O(n^2) and
         * appear to hang (read as a "crash" on lower-memory machines). */
        if (eol) *eol = '\0';
        int tick = -1, bot = -1;
        if (linelen > 12 && sscanf(p, "{\"tick\":%d,\"bot\":%d", &tick, &bot) == 2) {
            lines++;
            if (tick < minT) minT = tick;
            if (tick > maxT) maxT = tick;
            char *d = strstr(p, "\"data\":");
            if (d && (size_t)(d - p) < linelen) {
                d += 7;                            /* past "data": */
                char *e2 = p + linelen - 1;        /* last char of the line */
                while (e2 > d && (*e2 == '\r' || *e2 == ' ' || *e2 == '\t')) e2--;
                if (*e2 == '}') {                  /* outer object close brace */
                    size_t dlen = (size_t)(e2 - d);  /* data = [d, e2) */
                    if (tick >= 0 && (uint32_t)tick <= maxTick && frameForTick[tick] >= 0
                        && bot >= 0 && bot < MAX_TANKS && tierPanelForBot[bot] >= 0) {
                        RecordingFrame *f = &rb->frames[frameForTick[tick]];
                        int slotIdx = tierPanelForBot[bot];
                        if (!f->recordedPanels[slotIdx]) {
                            char *copy = (char *)malloc(dlen + 1);
                            if (copy) {
                                memcpy(copy, d, dlen); copy[dlen] = '\0';
                                f->recordedPanels[slotIdx] = copy;
                                assigned++;
                            }
                        }
                    }
                }
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    free(frameForTick);
    free(buf);
    fprintf(stderr, "Load session: tier profiling — %ld/%ld entries mapped (ticks %d..%d)\n",
            assigned, lines, lines ? minT : 0, lines ? maxT : 0);
}

/* Parse a flat {"<idx>":"<name>",...} object into remap[idx] = BrainTest
 * registry index for that name (OVERLAY_VIZ_IDX_NONE when unknown). Minimal
 * scanner: pairs of quoted strings; the first of each pair is the index. */
static void btParseLegendPairs(const char *lj, uint8_t remap[256]) {
    const char *p = lj;
    while ((p = strchr(p, '"')) != NULL) {
        int idx = atoi(p + 1);
        const char *q = strchr(p + 1, '"'); if (!q) break;     /* end of idx */
        const char *n1 = strchr(q + 1, '"'); if (!n1) break;   /* open name */
        const char *n2 = strchr(n1 + 1, '"'); if (!n2) break;  /* close name */
        char name[VIZ_REG_ID_MAX]; int nl = (int)(n2 - n1 - 1);
        if (nl < 0) nl = 0; if (nl >= (int)sizeof name) nl = (int)sizeof name - 1;
        memcpy(name, n1 + 1, nl); name[nl] = '\0';
        int reg = vizRegistryFind(name);
        if (idx >= 0 && idx < 256) remap[idx] = (reg >= 0 && reg < 255) ? (uint8_t)reg : OVERLAY_VIZ_IDX_NONE;
        p = n2 + 1;
    }
}

/* Read one frame body (everything after its magic) into f, which the
 * caller has zeroed. Returns NULL when the frame is whole, or a phrase
 * saying what is wrong with it; the caller then frees f with
 * recordingFreeFrame and stops. Every count, length and offset here comes
 * from the file and is checked before it sizes a buffer or indexes one. */
static const char *btLoadFrame(BrainRecIn *g, RecordingFrame *f, uint32_t version,
                               uint8_t (*vizRemap)[256], const int *poolPanelForBot,
                               long *poolPjCount) {
    f->tick = bt_gz_u32(g);

    /* World snapshot. */
    f->tankCount = bt_gz_u8(g);
    if (f->tankCount > MAX_TANKS) return "has more tanks than a frame holds";
    if (f->tankCount)  bt_gz_read(g, f->tanks,      f->tankCount  * sizeof(TankSnapshot));
    f->shellCount = bt_gz_u8(g);
    if (f->shellCount > MAX_SNAPSHOT_SHELLS) return "has more shells than a frame holds";
    if (f->shellCount) bt_gz_read(g, f->snapShells, f->shellCount * sizeof(ShellSnapshot));
    f->baseCount = bt_gz_u8(g);
    if (f->baseCount > MAX_SNAPSHOT_BASES) return "has more bases than a frame holds";
    if (f->baseCount)  bt_gz_read(g, f->snapBases,  f->baseCount  * sizeof(BaseSnapshot));
    uint8_t pc = bt_gz_u8(g);
    if (pc > MAX_SNAPSHOT_PILLS) return "has more pillboxes than a frame holds";
    f->pillCount = pc;
    for (int i = 0; i < pc; i++) {
        PillSnapshot ps; bt_gz_read(g, &ps, sizeof ps);
        f->snapPills[i].x      = ps.x;
        f->snapPills[i].y      = ps.y;
        f->snapPills[i].owner  = ps.owner;
        f->snapPills[i].armour = ps.armour;
        f->snapPills[i].inTank = (uint8_t)(pillInTankFromByte(ps.pillFlags) ? 1 : 0);
        f->snapPills[i].speed  = 0;
    }
    if (g_btReadShort) return "is cut short";

    /* Terrain: keyframe or delta. A delta offset indexes the playback map
     * (recordingReconstructMap), so one at or past BT_MAP_BYTES is refused
     * here; more deltas than map bytes is damage too. */
    uint8_t kf = bt_gz_u8(g);
    if (kf) {
        f->isKeyframe = true;
        f->fullMap = (BYTE *)malloc(BT_MAP_BYTES);
        if (!f->fullMap) return "could not be held (out of memory)";
        bt_gz_read(g, f->fullMap, BT_MAP_BYTES);
    } else {
        uint32_t nd = bt_gz_u32(g);
        if (nd > BT_MAP_BYTES) return "has more map changes than the map has squares";
        if (nd) {
            f->mapDeltas = (ByteDelta *)malloc((size_t)nd * sizeof(ByteDelta));
            if (!f->mapDeltas) return "could not be held (out of memory)";
            for (uint32_t d = 0; d < nd; d++) {
                uint32_t off = bt_gz_u32(g);
                uint8_t  val = bt_gz_u8(g);
                if (g_btReadShort) return "is cut short";
                if (off >= BT_MAP_BYTES) return "has a map change off the map";
                f->mapDeltas[d].offset = off;
                f->mapDeltas[d].oldVal = 0;
                f->mapDeltas[d].newVal = val;
                f->mapDeltaCount = (int)d + 1;
            }
        }
    }
    if (g_btReadShort) return "is cut short";

    /* Per-bot: think-ms, goal info, overlays, pool JSON. */
    uint8_t nbot = bt_gz_u8(g);
    for (int b = 0; b < nbot; b++) {
        uint8_t slot = bt_gz_u8(g);
        f->thinkMs = bt_gz_f32(g);   /* HUD shows followed bot; close enough */
        char kind[32], substate[32];
        bt_gz_read(g, kind, 32);
        int gmx = (int)bt_gz_u32(g), gmy = (int)bt_gz_u32(g), gtgt = (int)bt_gz_u32(g);
        bt_gz_read(g, substate, 32);
        uint16_t nc = bt_gz_u16(g);
        if (g_btReadShort) return "is cut short";
        bool useGoal = (slot == 0);   /* scrubber markers track bot 0 */
        if (useGoal) {
            memcpy(f->goalInfo.kind, kind, 32); f->goalInfo.kind[31] = '\0';
            memcpy(f->goalInfo.substate, substate, 32); f->goalInfo.substate[31] = '\0';
            f->goalInfo.mx = gmx; f->goalInfo.my = gmy; f->goalInfo.target_id = gtgt;
            f->goalInfo.num_candidates = (nc > BRAIN_GOAL_MAX_CANDIDATES) ? BRAIN_GOAL_MAX_CANDIDATES : nc;
            f->goalInfoValid = true;
        }
        for (uint16_t c = 0; c < nc; c++) {
            BrainRecCandidate cand; bt_gz_read(g, &cand, sizeof cand);
            if (g_btReadShort) return "is cut short";
            if (useGoal && c < BRAIN_GOAL_MAX_CANDIDATES) {
                memcpy(f->goalInfo.candidates[c].desc, cand.desc, sizeof cand.desc);
                f->goalInfo.candidates[c].desc[sizeof cand.desc - 1] = '\0';
                f->goalInfo.candidates[c].cost         = cand.cost;
                f->goalInfo.candidates[c].winner       = cand.winner != 0;
                f->goalInfo.candidates[c].phase_weight = cand.phase_weight;
            }
        }

        /* Keep overlays PACKED in RAM (~28 B/cmd) rather than inflating to a
         * 160-byte OverlayCmd each — that 5.7x expansion across every frame
         * is what ballooned memory. botOverlayCmds[slot] holds the raw packed
         * bytes (viz_idx remapped in place); the playback patch decodes just
         * the current frame on demand. A text length from the file can be
         * up to 255, but OverlayCmd.text holds OVERLAY_TEXT_MAX bytes with
         * its NUL: keep at most OVERLAY_TEXT_MAX - 1 of them, store that
         * length in the packed record, and skip the rest of the file's text
         * so the next record is read from the right place. */
        uint32_t oc = bt_gz_u32(g);
        if (oc > BT_OVERLAY_CMDS_MAX) return "has more overlay commands than a frame holds";
        bool keepBot = (slot < MAX_TANKS);
        uint8_t *pk = NULL; size_t pcap = 0, plen = 0;
        for (uint32_t k = 0; k < oc; k++) {
            if (plen + 28 + OVERLAY_TEXT_MAX > pcap) {
                size_t ncap = pcap ? pcap * 2 : (size_t)oc * 30u + 512u;
                uint8_t *npk = (uint8_t *)realloc(pk, ncap);
                if (!npk) { free(pk); return "could not be held (out of memory)"; }
                pk = npk; pcap = ncap;
            }
            bt_gz_read(g, pk + plen, 28);                        /* 27 fixed + textLen */
            pk[plen + 26] = vizRemap[keepBot ? slot : 0][pk[plen + 26]];  /* remap viz_idx, this slot's table */
            uint8_t tl = pk[plen + 27];
            uint8_t keep = tl < OVERLAY_TEXT_MAX ? tl : (uint8_t)(OVERLAY_TEXT_MAX - 1);
            pk[plen + 27] = keep;
            if (keep) bt_gz_read(g, pk + plen + 28, keep);
            if (tl > keep) bt_gz_skip(g, (uint64_t)(tl - keep));
            if (g_btReadShort) { free(pk); return "is cut short"; }
            plen += 28u + keep;
        }
        if (keepBot && pk) {
            /* A slot named twice in one frame: the later block wins. */
            free(f->botOverlayCmds[slot]);
            f->botOverlayCmds[slot]     = (OverlayCmd *)pk;  /* packed; decoded at render */
            f->botOverlayCmdCount[slot] = (int)oc;
        } else if (pk) {
            free(pk);
        }

        uint32_t pl = bt_gz_u32(g);
        if (g_btReadShort) return "is cut short";
        char *pj = NULL;
        if (pl) {
            pj = bt_gz_blob(g, pl);
            if (pj == NULL) return "has a pool blob that is too long or cut short";
            (*poolPjCount)++;
        }
        if (keepBot && pj && poolPanelForBot[slot] >= 0) {
            free(f->recordedPanels[poolPanelForBot[slot]]);
            f->recordedPanels[poolPanelForBot[slot]] = pj;
        } else if (pj) {
            free(pj);
        }
    }

    /* Per-player alliance bitmaps (v5), written by the recorder right after
     * the per-bot block. */
    for (int i = 0; i < MAX_TANKS; i++) {
        f->allie[i] = bt_gz_u32(g);
    }
    /* Which pills and bases are on the map (v7). A v6 file has none:
     * treat every item as there. */
    if (version >= 7u) {
        f->pillsOnMap = bt_gz_u32(g);
        f->basesOnMap = bt_gz_u32(g);
    } else {
        f->pillsOnMap = 0xFFFFFFFFu;
        f->basesOnMap = 0xFFFFFFFFu;
    }
    if (g_btReadShort) return "is cut short";
    return NULL;
}

static int btLoadSession(BrainTestApp *app, const char *path) {
    BrainRecIn *g = brainRecInOpen(path);
    if (!g) return -1;
    BrainRecHeader hdr;
    if (brainRecInRead(g, &hdr, sizeof hdr) != sizeof hdr
        || !brainRecMagicMatches(&hdr)) { brainRecInClose(g); return -1; }
    if (!brainRecVersionReadable(&hdr)) {
        /* Same refusal as the peek above, and for the same reason: a file
           older than v6 has frames of a size this build cannot walk. */
        fprintf(stderr, "%s: brainrec version %u, this build reads v%u to v%u — "
                        "record the session again\n",
                path, (unsigned)hdr.version, (unsigned)BRAINREC_VERSION_MIN_READ,
                (unsigned)BRAINREC_VERSION);
        brainRecInClose(g);
        return -1;
    }

    /* Legend: recorded viz_idx -> category name, remapped to BrainTest's own
     * registry index by name. PER SLOT: every brain self-assigns its indices
     * from its own sorted id list, so bots running two different brains in the same
     * game number the same category differently. The blob is
     *   {"<idx>":"<name>",...[,"slots":{"<slot>":{"<idx>":"<name>",...},...}]}
     * -- the leading global map (older recordings have only that) seeds every
     * slot's table, then each slot's own map overrides it. */
    static uint8_t vizRemap[MAX_TANKS][256];
    memset(vizRemap, OVERLAY_VIZ_IDX_NONE, sizeof vizRemap);
    g_btReadShort = false;
    uint32_t llen = bt_gz_u32(g);
    if (llen) {
        char *lj = bt_gz_blob(g, llen);
        if (lj == NULL) {
            fprintf(stderr, "%s: the legend (%u bytes) is too long or cut "
                            "short; the file is damaged\n", path,
                    (unsigned)llen);
            brainRecInClose(g);
            return -1;
        }
        char *slots = strstr(lj, "\"slots\"");
        /* Global part: everything before "slots" (or the whole blob). */
        {
            char saved = 0;
            if (slots) { saved = *slots; *slots = '\0'; }
            btParseLegendPairs(lj, vizRemap[0]);
            if (slots) *slots = saved;
        }
        for (int s = 1; s < MAX_TANKS; s++) memcpy(vizRemap[s], vizRemap[0], 256);
        if (slots) {
            /* "slots":{"2":{...},"3":{...}} -- walk each slot's object. Each
             * entry is  "<slot>":{flat pairs}  ; after one object the cursor
             * sits past its closing brace, and the next key (if any) is the
             * next quote BEFORE the next brace. (The first version searched
             * for the key from the next object's brace and read its first
             * index as the slot number -- only slot 0 ever parsed.) */
            const char *p = strchr(slots + 7, '{');   /* the slots object's own brace */
            if (p) p++;
            int nslots = 0;
            while (p) {
                const char *k1 = strchr(p, '"');
                const char *ob = strchr(p, '{');
                if (!k1 || !ob || k1 > ob) break;         /* no more "<slot>":{ pairs */
                int slot = atoi(k1 + 1);
                const char *oe = strchr(ob, '}'); if (!oe) break;
                if (slot >= 0 && slot < MAX_TANKS) {
                    size_t ol = (size_t)(oe - ob + 1);
                    char *one = (char *)malloc(ol + 1);
                    if (!one) break;   /* out of memory: keep the global table */
                    memcpy(one, ob, ol); one[ol] = '\0';
                    memset(vizRemap[slot], OVERLAY_VIZ_IDX_NONE, 256);
                    btParseLegendPairs(one, vizRemap[slot]);
                    free(one);
                    int mapped = 0;
                    for (int i = 0; i < 256; i++) if (vizRemap[slot][i] != OVERLAY_VIZ_IDX_NONE) mapped++;
                    fprintf(stderr, "Load session: viz legend for slot %d: %d categories\n", slot, mapped);
                    nslots++;
                }
                p = oe + 1;
            }
            if (!nslots) fprintf(stderr, "Load session: no per-slot viz legends parsed (using the global one)\n");
        } else {
            fprintf(stderr, "Load session: single viz legend (older recording) -- bots on a different brain than slot 0 may be mislabelled\n");
        }
        free(lj);
    }

    /* Which panel slot holds each bot's pool breakdown (by bot_owner). */
    int poolPanelForBot[MAX_TANKS];
    for (int i = 0; i < MAX_TANKS; i++) poolPanelForBot[i] = -1;
    for (int pi = 0; pi < panelRegistryCount(); pi++) {
        const PanelRegistryEntry *e = panelRegistryGet(pi);
        if (e && e->lua_expr[0] && strstr(e->lua_expr, "get_pool_breakdown_json")
            && e->bot_owner >= 0 && e->bot_owner < MAX_TANKS) {
            poolPanelForBot[e->bot_owner] = pi;
        }
    }
    long poolPjCount = 0;   /* pool JSON blobs present in the .btr */
    brainRecDijStoreFree(&g_dijStore);
    uint8_t *dijScratch = NULL;
    uint32_t dijScratchCap = 0;

    RecordingBuffer *rb = &app->recording;
    int loaded = 0;
    /* Progress = compressed bytes consumed vs the .btr file size.
     * Roughly linear, good enough for a 3-minute load bar. */
    Sint64 gzTotal = 0;
    { SDL_PathInfo pi; if (SDL_GetPathInfo(path, &pi)) gzTotal = (Sint64)pi.size; }
    Uint64 lastDrawMs = 0;
    for (;;) {
        uint32_t fm = bt_gz_u32(g);
        if (fm != BRAINREC_FRAME_MAGIC) break;

        Uint64 nowMs = SDL_GetTicks();
        if (nowMs - lastDrawMs >= 50) {   /* ~20 fps; keeps load overhead tiny */
            lastDrawMs = nowMs;
            double pct = gzTotal > 0
                ? (double)brainRecInCompressedPos(g) * 100.0 / (double)gzTotal : -1.0;
            if (!btDrawLoadProgress(app, pct, rb->count)) {
                /* Window closed during load — cancel cleanly. */
                brainRecInClose(g);
                fprintf(stderr, "Load session: canceled by user at %d frames.\n", rb->count);
                exit(0);
            }
        }

        if (rb->count >= rb->capacity) {
            int nc = rb->capacity ? rb->capacity * 2 : 1024;
            if (nc > MAX_RECORDING_FRAMES) nc = MAX_RECORDING_FRAMES;
            if (rb->count >= nc) break;
            RecordingFrame *nf = (RecordingFrame *)realloc(rb->frames, (size_t)nc * sizeof(RecordingFrame));
            if (!nf) {
                fprintf(stderr, "Load session: out of memory after %d frames.\n", loaded);
                break;
            }
            rb->frames = nf;
            rb->capacity = nc;
        }
        RecordingFrame *f = &rb->frames[rb->count];
        memset(f, 0, sizeof *f);
        /* A count larger than its array, an offset off the map, a blob too
         * long, a file that ends inside the frame, or memory running out:
         * the load stops before this frame. */
        const char *why = btLoadFrame(g, f, hdr.version, vizRemap,
                                      poolPanelForBot, &poolPjCount);
        if (why) {
            fprintf(stderr, "Load session: frame %d %s; the file is damaged "
                            "there, loaded the %d frames before it.\n",
                    rb->count, why, loaded);
            recordingFreeFrame(f);
            break;
        }
        /* Recorded Dijkstra box (v8). Kept as bytes per frame index; the
         * scrubbed frame is rebuilt from the last keyframe on demand. */
        if (hdr.version >= 8u) {
            uint32_t dl = bt_gz_u32(g);
            if (dl) {
                if (dl > dijScratchCap) {
                    uint8_t *nb = (uint8_t *)realloc(dijScratch, dl);
                    if (nb) { dijScratch = nb; dijScratchCap = dl; }
                }
                if (dl <= dijScratchCap && brainRecInRead(g, dijScratch, dl) == dl) {
                    brainRecDijStoreSet(&g_dijStore, rb->count, dijScratch, dl);
                } else if (dl > dijScratchCap) {
                    bt_gz_skip(g, dl);
                }
            }
        }

        rb->count++;
        loaded++;
    }
    free(dijScratch);
    if (brainRecDijStoreHasData(&g_dijStore)) {
        fprintf(stderr,
                "Load session: recorded Dijkstra box (%dx%d) in %d of %d frames, %zu bytes\n",
                BRAINREC_DIJ_BOX, BRAINREC_DIJ_BOX,
                g_dijStore.framesWithData, loaded, g_dijStore.len);
    } else {
        fprintf(stderr,
                "Load session: no recorded Dijkstra box (brainrec v%u)\n",
                (unsigned)hdr.version);
    }
    if (brainRecInTruncated(g))
        fprintf(stderr, "Load session: the recording ends inside a compressed block "
                        "(the server did not close it); loaded the %d frames before that.\n",
                loaded);
    else if (brainRecInError(g))
        fprintf(stderr, "Load session: decode error after %d frames.\n", loaded);
    brainRecInClose(g);

    if (poolPjCount > 0)
        fprintf(stderr, "Load session: pool data — %ld blobs from .btr\n", poolPjCount);
    /* Tier ("Y") data isn't in the .btr — load it from the session's
     * performance.ticks.log and inject into the tier panel slots. */
    btLoadProfileTicks(app, path);
    /* Tank names and sides for the labels: <session dir>/players.txt. */
    btLoadPlayersSidecar(path);

    if (loaded > 0) {
        g_loadedSession = true;
        g_recordingMaxFrames = MAX_RECORDING_FRAMES;  /* never evict the start */
        app->playbackMode  = true;
        app->playbackFrame = rb->count - 1;
        app->paused        = true;
        rb->hasPrev = true;
    }
    return loaded;
}

/* Loaded-session overlays are stored packed in botOverlayCmds[]; the current
 * playback frame is decoded on demand into these reused, lazily-grown per-bot
 * scratch buffers (so only one frame's worth is inflated at a time). */
static OverlayCmd *g_ovlScratch[MAX_TANKS];
static int         g_ovlScratchCap[MAX_TANKS];

/* Decode one bot's packed overlay block (count records) for the current frame
 * into its scratch buffer. Returns the OverlayCmd count; g_ovlScratch[oi] holds
 * the decoded array. */
static int decodeLoadedOverlays(BYTE oi, const uint8_t *p, int count) {
    if (count <= 0 || !p || oi >= MAX_TANKS) return 0;
    if (g_ovlScratchCap[oi] < count) {
        OverlayCmd *nb = (OverlayCmd *)realloc(g_ovlScratch[oi], (size_t)count * sizeof(OverlayCmd));
        if (!nb) return 0;
        g_ovlScratch[oi] = nb;
        g_ovlScratchCap[oi] = count;
    }
    OverlayCmd *out = g_ovlScratch[oi];
    const uint8_t *q = p;
    for (int k = 0; k < count; k++) {
        OverlayCmd *c = &out[k];
        memset(c, 0, sizeof *c);
        c->type = (OverlayCmdType)q[0];
        memcpy(&c->x1, q + 1, 4); memcpy(&c->y1, q + 5, 4);
        memcpy(&c->x2, q + 9, 4); memcpy(&c->y2, q + 13, 4);
        memcpy(&c->radius, q + 17, 4);
        c->r = q[21]; c->g = q[22]; c->b = q[23]; c->a = q[24];
        c->anchor = q[25]; c->viz_idx = q[26];
        uint8_t tl = q[27];
        if (tl) {
            /* btLoadFrame stores at most OVERLAY_TEXT_MAX - 1 bytes of text,
             * so tl is already in range; clamp here too so the copy can
             * never pass the end of c->text. */
            int rl = tl < OVERLAY_TEXT_MAX ? tl : OVERLAY_TEXT_MAX - 1;
            memcpy(c->text, q + 28, (size_t)rl);
            c->text[rl] = '\0';
        }
        q += 28 + tl;
    }
    return count;
}

/* ---- Load-session browser (the 'O' window) ----------------------------- */
static LoadSessionEntry g_sessionList[LOADBROWSER_MAX_SESSIONS];
static int  g_sessionCount    = 0;
static bool g_showLoadBrowser = false;

/* Fill an entry's game length and game clock range from its tick range. */
static void sessionApplyTicks(LoadSessionEntry *e) {
    uint32_t first = 0, last = 0;
    SessionTicksState st = sessionTicksLookup(e->dir, e->btrPath, e->btrBytes,
                                              e->btrMtime, &first, &last);
    e->lengthPending = (st == SESSION_TICKS_PENDING);
    if (st != SESSION_TICKS_HAVE) return;
    sessionTicksSeconds(first, last, &e->startSec, &e->endSec, &e->durationSec);
}

/* Rows whose tick range the background walk was still reading: look again.
 * Cheap (a table search per pending row), so it runs every frame the
 * browser is open. */
static void sessionPollPendingTicks(void) {
    for (int i = 0; i < g_sessionCount; i++) {
        if (g_sessionList[i].lengthPending) sessionApplyTicks(&g_sessionList[i]);
    }
}

/* Scan debug_sessions/ for recordings. Loadable = has a version-matching
 * brainrec.btr. Length is GAME time, from the first and last recorded tick
 * (braintest_session_ticks.h). The old wall-clock length (.btr mtime minus
 * the dir-name timestamp) was wrong for an -asap server, and for every
 * brainrec_split part, whose names all keep the game's start time. */
/* Peek cache: the O dialog rescans on every press, and each entry's peek
 * decompresses a first frame. With a couple of hundred sessions that was
 * seconds of main-thread stall per press. Keyed on dir name + brainrec
 * size + mtime, so a session that changed on disk is peeked again. */
typedef struct {
    char     name[128];
    uint64_t size;
    int64_t  mtime;
    char     map[64];
    int      bots;
    bool     loadable;
} PeekCacheEntry;
static PeekCacheEntry g_peekCache[LOADBROWSER_MAX_SESSIONS];
static int g_peekCacheCount = 0;

static PeekCacheEntry *peekCacheFind(const char *name, uint64_t size, int64_t mtime) {
    for (int i = 0; i < g_peekCacheCount; i++) {
        PeekCacheEntry *c = &g_peekCache[i];
        if (c->size == size && c->mtime == mtime && strcmp(c->name, name) == 0) return c;
    }
    return NULL;
}

static void peekCacheStore(const char *name, uint64_t size, int64_t mtime,
                           const char *map, int bots, bool loadable) {
    PeekCacheEntry *c = NULL;
    for (int i = 0; i < g_peekCacheCount; i++) {
        if (strcmp(g_peekCache[i].name, name) == 0) { c = &g_peekCache[i]; break; }
    }
    if (!c) {
        if (g_peekCacheCount >= LOADBROWSER_MAX_SESSIONS) return;
        c = &g_peekCache[g_peekCacheCount++];
    }
    SDL_strlcpy(c->name, name, sizeof c->name);
    c->size = size; c->mtime = mtime;
    memcpy(c->map, map, 64);
    c->bots = bots; c->loadable = loadable;
}

/* Session list order: natural name order, so a split game lists part1,
 * part2, ... part10 by number rather than as text (part10 before part1). */
static int sessionNameCmp(const void *a, const void *b) {
    return loadBrowserNaturalCmp(((const LoadSessionEntry *)a)->name,
                                 ((const LoadSessionEntry *)b)->name);
}

static void scanSessions(void) {
    static bool ticksReady = false;
    if (!ticksReady) {
        /* Next to debug_sessions/, not in it: a session dir is the recorder's. */
        sessionTicksInit("braintest_session_ticks.cache");
        ticksReady = true;
    }
    g_sessionCount = 0;
    int n = 0;
    char **entries = SDL_GlobDirectory("debug_sessions", "*", 0, &n);
    if (!entries) return;
    for (int i = 0; i < n && g_sessionCount < LOADBROWSER_MAX_SESSIONS; i++) {
        char dir[300];
        SDL_snprintf(dir, sizeof dir, "debug_sessions/%s", entries[i]);
        SDL_PathInfo pi;
        if (!SDL_GetPathInfo(dir, &pi) || pi.type != SDL_PATHTYPE_DIRECTORY) continue;

        LoadSessionEntry *e = &g_sessionList[g_sessionCount];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->dir,  dir,         sizeof e->dir);
        SDL_strlcpy(e->name, entries[i],  sizeof e->name);
        e->durationSec = -1;
        e->startSec    = -1;
        e->endSec      = -1;

        char btr[340];
        SDL_snprintf(btr, sizeof btr, "%s/%s", dir, BRAINREC_FILENAME);
        SDL_PathInfo bi;
        bool haveBtr = SDL_GetPathInfo(btr, &bi) && bi.type == SDL_PATHTYPE_FILE;
        if (!haveBtr) {
            SDL_strlcpy(e->note, "no brainrec.btr", sizeof e->note);
        } else {
            e->sizeMB = (double)bi.size / 1.0e6;
            PeekCacheEntry *pc = peekCacheFind(entries[i], (uint64_t)bi.size, (int64_t)bi.modify_time);
            bool ok;
            if (pc) {
                memcpy(e->map, pc->map, 64); e->bots = pc->bots; ok = pc->loadable;
            } else {
                ok = btPeekSession(btr, e->map, &e->bots, false);
                peekCacheStore(entries[i], (uint64_t)bi.size, (int64_t)bi.modify_time,
                               e->map, e->bots, ok);
            }
            if (ok) {
                e->loadable = true;
                SDL_strlcpy(e->btrPath, btr, sizeof e->btrPath);
                e->btrBytes = (int64_t)bi.size;
                e->btrMtime = (int64_t)bi.modify_time;
                sessionApplyTicks(e);
            } else {
                SDL_strlcpy(e->note, "incompatible / corrupt", sizeof e->note);
            }
        }
        /* Only list loadable recordings; skip dirs without a usable brainrec.btr. */
        if (e->loadable) g_sessionCount++;
    }
    SDL_free(entries);
    SDL_qsort(g_sessionList, (size_t)g_sessionCount, sizeof g_sessionList[0],
              sessionNameCmp);
}

/* Spawn a fresh BrainTest replaying `dir` and quit this one. */
static void relaunchWithSession(const char *dir) {
    const char *base = SDL_GetBasePath();
    char exe[600];
    SDL_snprintf(exe, sizeof exe, "%sBrainTest.exe", base ? base : "");
    const char *args[4] = { exe, "-loadsession", dir, NULL };
    SDL_Process *proc = SDL_CreateProcess(args, false);
    if (proc) {
        fprintf(stderr, "Relaunching BrainTest -loadsession %s\n", dir);
        appQuit = TRUE;   /* child is independent; let this instance exit */
    } else {
        fprintf(stderr, "Relaunch failed (%s)\n", SDL_GetError());
    }
}

/* Drop frames at-and-after `keepCount`. Used when the user scrubs
 * back and resumes — the future is now stale.
 *
 * After truncating, the prev* buffers (which the next capture
 * computes deltas against) need to reflect the LAST KEPT frame's
 * state — not the dropped tail's. recordingReconstructMap fills
 * playback* with that exact state, so we can copy each playback*
 * into its corresponding prev* in one shot. Without this the next
 * frame's deltas would be computed against ghost data and replay
 * would show stale grid cells. */
static void recordingTruncate(RecordingBuffer *rb, int keepCount) {
    for (int i = keepCount; i < rb->count; i++) recordingFreeFrame(&rb->frames[i]);
    rb->count = keepCount;
    rb->playbackMapFrame = -1;
    if (keepCount > 0) {
        int mapSz  = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
        int gridSz = 65536;
        recordingReconstructMap(rb, keepCount - 1);
        memcpy(rb->prevMap,       rb->playbackMap,       mapSz);
        memcpy(rb->prevDanger,    rb->playbackDanger,    gridSz * sizeof(uint16_t));
        memcpy(rb->prevInfluence, rb->playbackInfluence, gridSz * sizeof(int16_t));
        memcpy(rb->prevOverlay,   rb->playbackOverlay,   gridSz * sizeof(uint16_t));
        memcpy(rb->prevBrainMap,  rb->playbackBrainMap,  mapSz);
        rb->hasPrev = true;
    } else {
        rb->hasPrev = false;
    }
}

/* Read the user's WinBolo key bindings from the same preferences
 * document the main game uses, so manual control in BrainTest matches
 * the muscle memory the user already has. Falls back to defaults if the
 * [KEYS] section is missing. Stored as SDL_Scancode values. */
static void loadKeyBindings(BrainTestApp *app) {
    /* Defaults match the main game's — W forward, S backward,
     * A left, D right, Space shoot, LShift mine. */
    app->keyForward  = SDL_SCANCODE_W;
    app->keyBackward = SDL_SCANCODE_S;
    app->keyLeft     = SDL_SCANCODE_A;
    app->keyRight    = SDL_SCANCODE_D;
    app->keyShoot    = SDL_SCANCODE_SPACE;
    app->keyLayMine  = SDL_SCANCODE_LSHIFT;

    char buff[64];
    /* The values stored by the main game are SDL scancodes (the same
     * numbers SDL3 uses). Default fallbacks are scancodes for
     * W/S/A/D/Space/LShift respectively. */
    prefsGetString("KEYS", "Forward",   "26",  buff, sizeof(buff)); /* W */
    app->keyForward  = atoi(buff);
    prefsGetString("KEYS", "Backwards", "22",  buff, sizeof(buff)); /* S */
    app->keyBackward = atoi(buff);
    prefsGetString("KEYS", "Left",      "4",   buff, sizeof(buff)); /* A */
    app->keyLeft     = atoi(buff);
    prefsGetString("KEYS", "Right",     "7",   buff, sizeof(buff)); /* D */
    app->keyRight    = atoi(buff);
    prefsGetString("KEYS", "Shoot",     "44",  buff, sizeof(buff)); /* Space */
    app->keyShoot    = atoi(buff);
    prefsGetString("KEYS", "Lay Mine",  "225", buff, sizeof(buff)); /* LShift */
    app->keyLayMine  = atoi(buff);

    SDL_Log("Manual key bindings (scancodes): fwd=%d back=%d left=%d "
            "right=%d shoot=%d mine=%d",
            app->keyForward, app->keyBackward, app->keyLeft, app->keyRight,
            app->keyShoot, app->keyLayMine);
}

/* SDL_Scancode → role name lookup. Returns NULL if the scancode
 * isn't bound to any of the manual control roles. */
static const char *keyToRole(BrainTestApp *app, int scancode) {
    if (scancode == app->keyForward)  return "forward";
    if (scancode == app->keyBackward) return "backward";
    if (scancode == app->keyLeft)     return "left";
    if (scancode == app->keyRight)    return "right";
    if (scancode == app->keyShoot)    return "shoot";
    if (scancode == app->keyLayMine)  return "lay_mine";
    return NULL;
}

/* Forward decl — defined later with renderBrainOverlay. */
static void mapTileToScreen(BrainTestApp *app, float tx, float ty,
                            int screenW, int screenH,
                            float *out_sx, float *out_sy);

/* Cell-value numeric overlay (toggled with 9). Prints the raw
 * danger / influence value on every visible tile when the
 * corresponding grid overlay is on. Skipped at low zoom (numbers
 * unreadable). Generic — reads only BrainPathfinder grids. */
static void renderCellValues(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxValues)) return;
    if (!vizFlag(app->regIdxDanger) && !vizFlag(app->regIdxInfluence)) return;
    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (!pf) return;

    int zf = app->zoomFactor;
    int tilePx = 16 * zf;
    if (tilePx < 16) return;     /* too small to read */

    int centerMX = app->viewCenterX >> 8;
    int centerMY = app->viewCenterY >> 8;
    int tilesW = screenW / tilePx + 2;
    int tilesH = screenH / tilePx + 2;
    int startMX = centerMX - tilesW / 2;
    int startMY = centerMY - tilesH / 2;

    float textScale = (tilePx >= 32) ? 1.0f : 0.5f;
    SDL_SetRenderScale(app->renderer, textScale, textScale);

    char buf[16];
    for (int ty = startMY; ty < startMY + tilesH; ty++) {
        if (ty < 0 || ty > 255) continue;
        for (int tx = startMX; tx < startMX + tilesW; tx++) {
            if (tx < 0 || tx > 255) continue;
            int idx = ty * 256 + tx;
            bool drawn = false;
            if (vizFlag(app->regIdxDanger)) {
                uint16_t d = pf->danger_grid[idx];
                if (d > 0) {
                    float sx, sy;
                    mapTileToScreen(app, (float)tx + 0.1f,
                                          (float)ty + 0.2f,
                                          screenW, screenH, &sx, &sy);
                    SDL_snprintf(buf, sizeof(buf), "%d", d);
                    SDL_SetRenderDrawColor(app->renderer, 255, 140, 0, 255);
                    SDL_RenderDebugText(app->renderer,
                        sx / textScale, sy / textScale, buf);
                    drawn = true;
                }
            }
            if (vizFlag(app->regIdxInfluence)) {
                int16_t inf = pf->influence_grid[idx];
                if (inf != 0) {
                    float sx, sy;
                    float yOff = drawn ? 0.6f : 0.2f;
                    mapTileToScreen(app, (float)tx + 0.1f,
                                          (float)ty + yOff,
                                          screenW, screenH, &sx, &sy);
                    SDL_snprintf(buf, sizeof(buf), "%d", inf);
                    if (inf > 0) SDL_SetRenderDrawColor(app->renderer,  80, 140, 255, 255);
                    else         SDL_SetRenderDrawColor(app->renderer, 255,  80,  80, 255);
                    SDL_RenderDebugText(app->renderer,
                        sx / textScale, sy / textScale, buf);
                }
            }
        }
    }
    SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
}

/* Common per-frame projection used by every full-map overlay: tile
 * pixel size, screen origin of map tile (0,0), and the visible tile
 * range clamped to [0..255]. Three renderers reproduced this math
 * verbatim before — keep them in sync via this one helper. */
static void mapTileWindow(BrainTestApp *app, int screenW, int screenH,
                          int *outTilePx, float *outMoX, float *outMoY,
                          int *outStartX, int *outStartY,
                          int *outEndX, int *outEndY) {
    int   tp  = 16 * app->zoomFactor;
    float scx = screenW / 2.0f;
    float scy = screenH / 2.0f;
    float moX = scx - (app->viewCenterX >> 8) * tp
        - (float)(app->viewCenterX & 0xFF) * tp / 256.0f;
    float moY = scy - (app->viewCenterY >> 8) * tp
        - (float)(app->viewCenterY & 0xFF) * tp / 256.0f;
    int sx = (int)((-moX) / tp) - 1;
    int sy = (int)((-moY) / tp) - 1;
    int ex = sx + screenW / tp + 3;
    int ey = sy + screenH / tp + 3;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (ex > 255) ex = 255;
    if (ey > 255) ey = 255;
    *outTilePx = tp; *outMoX = moX; *outMoY = moY;
    *outStartX = sx; *outStartY = sy; *outEndX = ex; *outEndY = ey;
}

/* Fog of war overlay: tile-by-tile dark fill on every cell that's
 * still 0xFF (unseen) in the followed bot's pathfinder map.
 * Generic — works for any brain that maintains a worldPtr to a
 * 256×256 byte map (which the pathfinder API guarantees: see
 * brainPathfinderSetMap). */
static void renderFogOverlay(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxFog)) return;
    BrainPathfinder *bpf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (!bpf || !bpf->map) return;

    int   tp, startX, startY, endX, endY;
    float moX, moY;
    mapTileWindow(app, screenW, screenH, &tp, &moX, &moY,
                  &startX, &startY, &endX, &endY);

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 180);
    for (int y = startY; y <= endY; y++) {
        for (int x = startX; x <= endX; x++) {
            BYTE raw = bpf->map[y * 256 + x];
            /* "Unseen" = literal 0xFF sentinel OR low-nibble == 15
             * (the unknown terrain marker the pathfinder uses). */
            if (raw == 0xFF || (raw & 0x0F) == 15) {
                SDL_FRect rect = { moX + x * tp, moY + y * tp,
                                   (float)tp, (float)tp };
                SDL_RenderFillRect(app->renderer, &rect);
            }
        }
    }
}

/* Labels drawn last over the map, always on (no toggle). God view, not
 * the followed brain's view:
 *  - every live tank: "<SIDE> <name> #N" from the session's players.txt,
 *    else the sim's player name "<name> #N", else "#N". The followed tank
 *    is cyan, everyone else white. A dead tank has no label.
 *  - every pill on the map: its number, yellow-orange.
 *  - every base: its number, light blue.
 * Pill and base numbers are the 0-based slot in gs->pb / gs->bs, the same
 * idnum the brain gets (pillsGetBrainPillsInRect / bases pass the array
 * index), so "pill#6" in a print2 log is the pill labelled 6 here. In
 * playback the caller has already patched gs->pb / gs->bs from the
 * recorded frame, so the same read covers live and playback. A pill held
 * in a tank and a removed pill or base have no label. */
#define BT_LABEL_NAME_LEN 64
static char g_sidecarLabel[MAX_TANKS][BT_LABEL_NAME_LEN];
static bool g_sidecarHave[MAX_TANKS];

/* Read <dir of brainrec.btr>/players.txt: one line per player, "<pn> <label>",
 * where the label is the rest of the line ("<SIDE> <name>" by hand, or the
 * name winbolods writes into every recording block, e.g. "0 HELM p0"). For a
 * session recorded before winbolods wrote it, write the file by hand. CRLF,
 * blank and bad lines are skipped; a player with no line keeps no sidecar
 * label. */
static void btLoadPlayersSidecar(const char *btrPath) {
    for (int i = 0; i < MAX_TANKS; i++) {
        g_sidecarHave[i] = false;
        g_sidecarLabel[i][0] = '\0';
    }
    char dir[1024];
    SDL_strlcpy(dir, btrPath, sizeof dir);
    char *sl = strrchr(dir, '/');
    char *bs = strrchr(dir, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl) *sl = '\0'; else SDL_strlcpy(dir, ".", sizeof dir);
    char path[1200];
    SDL_snprintf(path, sizeof path, "%s/players.txt", dir);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "Load session: no players.txt, tank labels use #N\n");
        return;
    }
    char line[256];
    int got = 0;
    while (fgets(line, sizeof line, fp)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'
                         || line[n - 1] == ' ' || line[n - 1] == '\t')) {
            line[--n] = '\0';
        }
        char *p = line;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB
            && (unsigned char)p[2] == 0xBF) p += 3; /* UTF-8 BOM */
        while (*p == ' ' || *p == '\t') p++;
        if (*p < '0' || *p > '9') continue;
        char *end = NULL;
        long pn = strtol(p, &end, 10);
        if (pn < 0 || pn >= MAX_TANKS || end == p) continue;
        p = end;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') continue;
        char *side = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = '\0';
        while (*p == ' ' || *p == '\t') p++;
        if (*p) SDL_snprintf(g_sidecarLabel[pn], BT_LABEL_NAME_LEN, "%s %s", side, p);
        else    SDL_strlcpy(g_sidecarLabel[pn], side, BT_LABEL_NAME_LEN);
        g_sidecarHave[pn] = true;
        got++;
    }
    fclose(fp);
    fprintf(stderr, "Load session: players.txt names for %d players\n", got);
}

/* Debug text with a black outline: the text 1 px off in each of the 8
 * directions in black, then the colour on top. (x, y) is the centre of
 * the text in screen pixels; scale multiplies the 8 px debug font. */
static void drawOutlinedText(SDL_Renderer *r, float cx, float cy, float scale,
                             const char *s, Uint8 cr, Uint8 cg, Uint8 cb) {
    float w = (float)strlen(s) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    float h = (float)SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    float x = cx / scale - w / 2.0f;
    float y = cy / scale - h / 2.0f;
    SDL_SetRenderScale(r, scale, scale);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            SDL_RenderDebugText(r, x + dx / scale, y + dy / scale, s);
        }
    }
    SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
    SDL_RenderDebugText(r, x, y, s);
    SDL_SetRenderScale(r, 1.0f, 1.0f);
}

/* "<name> #N", or just the name when it already ends in " p<N>" (a
 * -bot-init [name=HELM] bot is "HELM p0"; "HELM p0 #0" says it twice). */
static void tankLabelNamed(const char *name, int pn, char *buf, size_t bufSz) {
    char tail[16];
    size_t nl = strlen(name);
    size_t tl = (size_t)SDL_snprintf(tail, sizeof tail, " p%d", pn);
    if (nl > tl && strcmp(name + nl - tl, tail) == 0) SDL_snprintf(buf, bufSz, "%s", name);
    else                                              SDL_snprintf(buf, bufSz, "%s #%d", name, pn);
}

static void tankLabelText(const GameSim *gs, int pn, char *buf, size_t bufSz) {
    if (g_loadedSession) {
        /* A loaded session's players are not this sim's players: only the
         * sidecar names are right. */
        if (g_sidecarHave[pn]) tankLabelNamed(g_sidecarLabel[pn], pn, buf, bufSz);
        else                   SDL_snprintf(buf, bufSz, "#%d", pn);
        return;
    }
    if (gs && gs->plyrs && gs->plyrs->item[pn].inUse
        && gs->plyrs->item[pn].playerName[0]) {
        tankLabelNamed(gs->plyrs->item[pn].playerName, pn, buf, bufSz);
    } else {
        SDL_snprintf(buf, bufSz, "#%d", pn);
    }
}

static void drawTankLabel(BrainTestApp *app, const GameSim *gs, int pn,
                          WORLD wx, WORLD wy, int screenW, int screenH) {
    char buf[BT_LABEL_NAME_LEN + PLAYER_NAME_LEN + 8];
    float sx, sy;
    mapTileToScreen(app, wx / 256.0f, wy / 256.0f - 0.5f, screenW, screenH, &sx, &sy);
    tankLabelText(gs, pn, buf, sizeof buf);
    if (pn == app->followBot) drawOutlinedText(app->renderer, sx, sy - 6.0f, 1.0f, buf,  80, 230, 255);
    else                      drawOutlinedText(app->renderer, sx, sy - 6.0f, 1.0f, buf, 255, 255, 255);
}

static void renderGodLabels(BrainTestApp *app, int screenW, int screenH) {
    GameSim *gs = serverSimGetGameSim(app->sim);
    if (!gs) return;
    int   tp = 16 * app->zoomFactor;

    /* Pill and base numbers as the game draws them (overlayDrawItemLabels
     * in gui/sdl3/mapview_overlay.c): the builder marker's small white
     * digits over a black edge, at the bottom right corner of the square
     * (lvPillLabelLayout). Numbers first, then tanks, so a tank's name sits
     * on top. */
    LvBuilderNumber nums[MAX_PILLS + MAX_BASES];
    int   numCount = 0;
    float tilePx   = (float)tp;
    if (gs->bs) {
        for (int i = 0; i < gs->bs->numBases && i < MAX_BASES; i++) {
            if (!gs->bs->active[i]) continue;
            float sx, sy;
            mapTileToScreen(app, (float)gs->bs->item[i].x, (float)gs->bs->item[i].y,
                            screenW, screenH, &sx, &sy);
            if (sx < -tp || sy < -tp || sx > screenW + tp || sy > screenH + tp) continue;
            LvBuilderNumber *num = &nums[numCount];
            SDL_snprintf(num->text, sizeof num->text, "%d", i);
            LvPillLabelLayout lay = lvPillLabelLayout(sx, sy, tilePx, 1.0f,
                                                      lvBuilderTextCells(num->text));
            if (!lay.visible) continue;
            num->x = lay.x; num->y = lay.y; num->cell = lay.cell;
            numCount++;
        }
    }
    if (gs->pb) {
        for (int i = 0; i < gs->pb->numPills && i < MAX_PILLS; i++) {
            if (!gs->pb->active[i] || gs->pb->item[i].inTank) continue;
            float sx, sy;
            mapTileToScreen(app, (float)gs->pb->item[i].x, (float)gs->pb->item[i].y,
                            screenW, screenH, &sx, &sy);
            if (sx < -tp || sy < -tp || sx > screenW + tp || sy > screenH + tp) continue;
            LvBuilderNumber *num = &nums[numCount];
            SDL_snprintf(num->text, sizeof num->text, "%d", i);
            LvPillLabelLayout lay = lvPillLabelLayout(sx, sy, tilePx, 1.0f,
                                                      lvBuilderTextCells(num->text));
            if (!lay.visible) continue;
            num->x = lay.x; num->y = lay.y; num->cell = lay.cell;
            numCount++;
        }
    }
    if (numCount > 0) {
        lvBuilderDrawNumbers(app->renderer, nums, numCount,
                             lvTankBarPointsToPixels(LV_BUILDER_EDGE_POINTS, 1.0f));
    }

    bool usePlayback = app->playbackMode &&
                       app->playbackFrame >= 0 &&
                       app->playbackFrame < app->recording.count;
    if (usePlayback) {
        const RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
        for (int i = 0; i < pf_->tankCount; i++) {
            const TankSnapshot *ts = &pf_->tanks[i];
            if (ts->playerNum & TANK_SNAPSHOT_HIDDEN_FLAG) continue; /* stub */
            if (braintestTankStatusIsDead(ts->tankStatus)) continue;
            int pn = ts->playerNum & TANK_SNAPSHOT_PLAYER_MASK;
            if (pn >= MAX_TANKS) continue;
            drawTankLabel(app, gs, pn, ts->worldX, ts->worldY, screenW, screenH);
        }
    } else {
        for (int pn = 0; pn < MAX_TANKS; pn++) {
            WORLD wx = 0, wy = 0;
            if (!serverSimGetTankState(app->sim, (BYTE)pn, &wx, &wy)) continue;
            /* No label on a dead tank: the map does not draw it either. */
            TankRenderInfo info;
            if (!serverSimGetTankRender(app->sim, (BYTE)pn, &info) || !info.alive) continue;
            drawTankLabel(app, gs, pn, wx, wy, screenW, screenH);
        }
    }
}

static void syncDebugPathfinder(BrainTestApp *app);

/* ── cost_to heatmap background thread (key 5) ──
 * Runs brainPathfinderCostTo from the bot's tile out to neighbors
 * in expanding-ring order so the heatmap fills outward visibly.
 * Operates on a *cloned* pathfinder with its own copy of the bot's
 * map + cost tables — the live PF would otherwise be mutated by an
 * A* search running concurrently on the main thread (cost_to and
 * pathTo share the search arrays). Stops when ten consecutive
 * rings produced nothing finite (search front exhausted) or when
 * the abort flag flips. */
typedef struct {
    BrainPathfinder *pf;
    BYTE      *mapCopy;
    float     *grid;
    SDL_Mutex *gridMutex;          /* shared with main thread */
    int        tmx, tmy, in_boat;
    int        shells, trees, mines, armour;
    int        budget;
    bool      *abort;
} CostToThreadCtx;

static int SDLCALL costToThreadFunc(void *data) {
    CostToThreadCtx *ctx = (CostToThreadCtx *)data;
    int consInf = 0;
    /* Buffer one ring's worth of results, then publish under the
     * mutex in a single batch. Keeps the renderer's lock window
     * tiny and avoids lock-per-cell churn. Worst case is the
     * outermost ring (4*r cells), which at r=127 is ~508 entries. */
    int   bufX[512 * 4], bufY[512 * 4];
    float bufC[512 * 4];
    for (int r = 1; r < 128 && consInf < 10; r++) {
        if (*ctx->abort) break;
        bool anyFinite = false;
        int  bufN = 0;
        for (int dx = -r; dx <= r; dx++) {
            for (int dy = -r; dy <= r; dy++) {
                if (abs(dx) != r && abs(dy) != r) continue;
                if (*ctx->abort) goto done;
                int x = ctx->tmx + dx, y = ctx->tmy + dy;
                if (x < 0 || x > 255 || y < 0 || y > 255) continue;
                float c = brainPathfinderCostTo(ctx->pf,
                    ctx->tmx, ctx->tmy, x, y, ctx->in_boat,
                    ctx->shells, ctx->trees, ctx->mines, ctx->armour,
                    ctx->budget);
                if (bufN < (int)(sizeof(bufX) / sizeof(bufX[0]))) {
                    bufX[bufN] = x; bufY[bufN] = y; bufC[bufN] = c;
                    bufN++;
                }
                if (c < BT_COST_INF_THRESHOLD) anyFinite = true;
            }
        }
        if (ctx->gridMutex) SDL_LockMutex(ctx->gridMutex);
        for (int i = 0; i < bufN; i++) {
            ctx->grid[bufY[i] * 256 + bufX[i]] = bufC[i];
        }
        if (ctx->gridMutex) SDL_UnlockMutex(ctx->gridMutex);

        if (!anyFinite) consInf++;
        else            consInf = 0;
        SDL_Delay(1); /* let the renderer breathe between rings */
    }
done:
    brainPathfinderDestroy(ctx->pf);
    free(ctx->mapCopy);
    free(ctx);
    return 0;
}

/* Renders whatever cells the thread has filled in so far. Uses the
 * same green→red gradient as the Dijkstra heatmap; INF cells (over
 * budget / unreachable) render as solid red so the user can see the
 * boundary of what's actually reachable. */
static void renderCostToHeatmap(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxCostTo) || !app->costToGrid) return;

    int   tp, startX, startY, endX, endY;
    float moX, moY;
    mapTileWindow(app, screenW, screenH, &tp, &moX, &moY,
                  &startX, &startY, &endX, &endY);
    int zf = app->zoomFactor;

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    /* Snapshot the visible window under the mutex so the worker
     * can't mid-write a float we're about to read. Worst case is
     * the full 256×256 grid (very low zoom on a huge window), so
     * the snapshot buffer is sized to match. */
    int  spanX = endX - startX + 1;
    int  spanY = endY - startY + 1;
    if (spanX <= 0 || spanY <= 0) return;
    static float snap[256 * 256];
    if (app->costToMutex) SDL_LockMutex(app->costToMutex);
    for (int y = 0; y < spanY; y++) {
        memcpy(&snap[y * spanX],
               &app->costToGrid[(startY + y) * 256 + startX],
               spanX * sizeof(float));
    }
    if (app->costToMutex) SDL_UnlockMutex(app->costToMutex);

    for (int y = 0; y < spanY; y++) {
        for (int x = 0; x < spanX; x++) {
            float c = snap[y * spanX + x];
            if (c < 0) continue; /* not yet computed */

            int r, g, b, a;
            if (c >= BT_COST_INF_THRESHOLD) {
                r = 255; g = 0; b = 0; a = 120;
            } else {
                float t = c / 500.0f;
                if (t > 1.0f) t = 1.0f;
                r = (int)(t * 255);
                g = (int)((1.0f - t) * 255);
                b = 0; a = 80;
            }
            SDL_SetRenderDrawColor(app->renderer, r, g, b, a);
            SDL_FRect rect = { moX + (startX + x) * tp,
                               moY + (startY + y) * tp,
                               (float)tp, (float)tp };
            SDL_RenderFillRect(app->renderer, &rect);

            if (zf >= 2) {
                char buf[16];
                if (c >= BT_COST_INF_THRESHOLD)
                    SDL_snprintf(buf, sizeof(buf), "INF");
                else
                    SDL_snprintf(buf, sizeof(buf), "%.0f", c);
                int tw = (int)strlen(buf) * 8;
                int th = 8;
                float tx = rect.x + (tp - tw) * 0.5f;
                float ty = rect.y + (tp - th) * 0.5f;
                SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 200);
                SDL_RenderDebugText(app->renderer, tx, ty, buf);
            }
        }
    }
}

/* Kick off a cost_to computation. Stops any in-flight thread first
 * so a re-press always restarts from the current tank position. */
static void startCostToHeatmap(BrainTestApp *app, bool lowDanger) {
    if (app->costToThread) {
        app->costToAbort = true;
        SDL_WaitThread(app->costToThread, NULL);
        app->costToThread = NULL;
    }

    syncDebugPathfinder(app);
    BrainPathfinder *src = app->debugPF;
    if (!src || !src->map) return;

    /* Origin selection: in playback, anchor to the followed tank's
     * RECORDED position at the scrubbed frame (not the live sim's
     * frozen position). Live mode keeps the previous behavior. */
    WORLD twx = 0, twy = 0;
    int in_boat = 0;
    int res_shells = 40, res_trees = 20, res_mines = 20, res_armour = 40;
    bool haveOrigin = false;
    if (app->playbackMode &&
        app->playbackFrame >= 0 &&
        app->playbackFrame < app->recording.count) {
        const RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
        for (int i = 0; i < pf_->tankCount; i++) {
            if (pf_->tanks[i].playerNum == app->followBot) {
                twx = pf_->tanks[i].worldX;
                twy = pf_->tanks[i].worldY;
                in_boat  = (pf_->tanks[i].tankStatus & TANK_STATUS_ON_BOAT) ? 1 : 0;
                res_shells = pf_->tanks[i].shells;
                res_trees  = pf_->tanks[i].trees;
                res_mines  = pf_->tanks[i].mines;
                res_armour = pf_->tanks[i].armour;
                haveOrigin = true;
                break;
            }
        }
    }
    if (!haveOrigin) {
        if (!serverSimGetTankState(app->sim, app->followBot, &twx, &twy)) return;
        tank *t = &serverSimGetGameSim(app->sim)->tanks[app->followBot];
        in_boat    = tankIsOnBoat(t) ? 1 : 0;
        res_shells = tankGetShells(t);
        res_trees  = tankGetTrees(t);
        res_mines  = tankGetMines(t);
        res_armour = tankGetArmour(t);
    }
    int smx = twx >> 8;
    int smy = twy >> 8;

    if (!app->costToGrid) {
        app->costToGrid = (float *)malloc(256 * 256 * sizeof(float));
        if (!app->costToGrid) return;
    }
    if (!app->costToMutex) app->costToMutex = SDL_CreateMutex();
    /* Reset under the lock — even though no worker can be running
     * right now (we waited above), a paranoid future change might
     * spawn the worker before this loop finishes. Cheap insurance. */
    if (app->costToMutex) SDL_LockMutex(app->costToMutex);
    for (int i = 0; i < 256 * 256; i++) app->costToGrid[i] = -1.0f;
    if (app->costToMutex) SDL_UnlockMutex(app->costToMutex);
    app->costToTankMX = smx;
    app->costToTankMY = smy;

    BrainPathfinder *clone = brainPathfinderCreate();
    if (!clone) return;
    BYTE *mapCopy = (BYTE *)malloc(256 * 256);
    if (!mapCopy) { brainPathfinderDestroy(clone); return; }
    memcpy(mapCopy, src->map, 256 * 256);
    brainPathfinderSetMap(clone, mapCopy);
    memcpy(clone->terrain_cost_table,      src->terrain_cost_table,      sizeof(src->terrain_cost_table));
    memcpy(clone->terrain_cost_boat_table, src->terrain_cost_boat_table, sizeof(src->terrain_cost_boat_table));
    memcpy(clone->terrain_speed_table,     src->terrain_speed_table,     sizeof(src->terrain_speed_table));
    memcpy(clone->danger_grid,             src->danger_grid,             sizeof(src->danger_grid));
    memcpy(clone->influence_grid,          src->influence_grid,          sizeof(src->influence_grid));
    clone->turn_cost          = src->turn_cost;
    clone->wall_shoot_cost    = src->wall_shoot_cost;
    clone->wall_shoot_shells  = src->wall_shoot_shells;
    clone->mine_penalty       = src->mine_penalty;
    clone->shell_reserve      = src->shell_reserve;
    clone->tree_reserve       = src->tree_reserve;
    clone->water_drain_rate   = src->water_drain_rate;
    clone->shell_loss_cost    = src->shell_loss_cost;
    clone->mine_loss_cost     = src->mine_loss_cost;
    clone->armour_drain_rate  = src->armour_drain_rate;
    clone->road_build_cost    = src->road_build_cost;
    clone->min_shells         = src->min_shells;
    clone->min_mines          = src->min_mines;
    clone->min_armour         = src->min_armour;
    clone->danger_scale       = lowDanger ? 0.1f : src->danger_scale;

    CostToThreadCtx *ctx = (CostToThreadCtx *)calloc(1, sizeof(CostToThreadCtx));
    if (!ctx) { brainPathfinderDestroy(clone); free(mapCopy); return; }
    ctx->pf        = clone;
    ctx->mapCopy   = mapCopy;
    ctx->grid      = app->costToGrid;
    ctx->gridMutex = app->costToMutex;
    ctx->tmx       = smx;
    ctx->tmy      = smy;
    ctx->in_boat  = in_boat;
    ctx->shells   = res_shells;
    ctx->trees    = res_trees;
    ctx->mines    = res_mines;
    ctx->armour   = res_armour;
    ctx->budget   = 16000;
    ctx->abort    = &app->costToAbort;
    app->costToAbort = false;
    app->costToThread = SDL_CreateThread(costToThreadFunc, "CostTo", ctx);
}

/* -- Recorded Dijkstra box (loaded brainrec v8 session) --------------
 * In playback of a session that carries it, the key-7 heatmap and the
 * click panel read the followed bot's recorded slates at the scrubbed
 * frame instead of the live pathfinder. A session without it (v6 / v7,
 * or a live run's own timeline) keeps the old behaviour. */

/* The followed bot's recorded box at the scrubbed frame, or NULL when not
 * in playback of a session that has one. */
static const BrainRecDijBotBox *btRecordedDijBot(BrainTestApp *app) {
    if (!app->playbackMode || !brainRecDijStoreHasData(&g_dijStore)) return NULL;
    if (app->playbackFrame < 0 || app->playbackFrame >= app->recording.count) return NULL;
    if (app->followBot >= BRAINREC_DIJ_MAX_BOTS) return NULL;
    const BrainRecDijState *st = brainRecDijStoreAt(&g_dijStore, app->playbackFrame);
    return st ? &st->bots[app->followBot] : NULL;
}

#define BT_REC_DIJ_PATH_MAX (2 * BRAINREC_DIJ_CELLS + 2)

/* The recorded answer for the clicked tile. */
typedef struct {
    bool  recorded;   /* the session has a recorded box (playback) */
    int   slate;      /* -1 = the bot has no recorded slate this frame */
    int   kind;
    bool  inBox;      /* the click is inside the recorded box */
    float cost;       /* cheaper of land / boat, or >= BRAINREC_DIJ_INF_LIMIT */
    int   layer;      /* 0 land, 1 boat */
    int   pathLen;
    int   path_x[BT_REC_DIJ_PATH_MAX];
    int   path_y[BT_REC_DIJ_PATH_MAX];
    BrainRecDijTraceEnd pathEnd;
} BtRecDijClick;

/* Fill *out for the current click. The slate is the one the heatmap shows
 * (Shift+7), or the lowest active one when that one has nothing. Returns
 * out->recorded. */
static bool btRecordedDijClick(BrainTestApp *app, BtRecDijClick *out) {
    memset(out, 0, sizeof *out);
    out->slate = -1;
    out->cost  = BRAINREC_DIJ_COST_INF;
    const BrainRecDijBotBox *b = btRecordedDijBot(app);
    if (!b) return false;
    out->recorded = true;
    int sl = -1;
    int view = app->dijViewSlate;
    if (view >= 0 && view < BRAINREC_DIJ_SLATES && b->slates[view].active) sl = view;
    for (int i = 0; sl < 0 && i < BRAINREC_DIJ_SLATES; i++) {
        if (b->slates[i].active) sl = i;
    }
    if (sl < 0) return true;
    out->slate = sl;
    out->kind  = (int)b->slates[sl].meta.kind;
    out->inBox = brainRecDijCellIndex(b, app->clickMX, app->clickMY) >= 0;
    if (!out->inBox) return true;
    out->cost = brainRecDijCostAt(b, sl, app->clickMX, app->clickMY, &out->layer);
    out->pathLen = brainRecDijTrace(b, sl, app->clickMX, app->clickMY,
                                    out->path_x, out->path_y, BT_REC_DIJ_PATH_MAX,
                                    &out->pathEnd);
    return true;
}

/* Recorded danger box (key 2 in playback of a v8 session). The playback
 * patch writes the followed bot's recorded box into its danger_grid and
 * zeroes the rest, so the key-2 texture and the key-9 numbers show only
 * the box. Returns true when it wrote the grid. */
static bool btPatchRecordedDanger(BrainTestApp *app, uint16_t *dangerGrid) {
    const BrainRecDijBotBox *b = btRecordedDijBot(app);
    if (!b || !dangerGrid) return false;
    memset(dangerGrid, 0, 65536 * sizeof(uint16_t));
    if (!b->boxValid) return true;
    for (int j = 0; j < BRAINREC_DIJ_BOX; j++) {
        int y = b->cy - BRAINREC_DIJ_HALF + j;
        if (y < 0 || y > 255) continue;
        for (int i = 0; i < BRAINREC_DIJ_BOX; i++) {
            int x = b->cx - BRAINREC_DIJ_HALF + i;
            if (x < 0 || x > 255) continue;
            dangerGrid[y * 256 + x] = b->danger[j * BRAINREC_DIJ_BOX + i];
        }
    }
    return true;
}

/* Label and outline for the recorded danger box (key 2, playback of a v8
 * session). Nothing outside the box was recorded. */
static void renderRecordedDangerBox(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxDanger)) return;
    const BrainRecDijBotBox *b = btRecordedDijBot(app);
    if (!b) return;
    char label[160];
    SDL_snprintf(label, sizeof(label),
        "[2] recorded danger box %dx%d%s (outside the box: not recorded)",
        BRAINREC_DIJ_BOX, BRAINREC_DIJ_BOX,
        !b->present ? " - not recorded for this player"
                    : (b->boxValid ? "" : " - no tank: no box"));
    SDL_SetRenderDrawColor(app->renderer, 255, 140, 0, 255);
    SDL_RenderDebugText(app->renderer, 4.0f, 156.0f, label);
    if (!b->boxValid) return;

    int   tp, startX, startY, endX, endY;
    float moX, moY;
    mapTileWindow(app, screenW, screenH, &tp, &moX, &moY,
                  &startX, &startY, &endX, &endY);
    (void)startX; (void)startY; (void)endX; (void)endY;
    int x0 = b->cx - BRAINREC_DIJ_HALF, y0 = b->cy - BRAINREC_DIJ_HALF;
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(app->renderer, 255, 140, 0, 220);
    SDL_FRect box = { moX + x0 * tp, moY + y0 * tp,
                      (float)(BRAINREC_DIJ_BOX * tp), (float)(BRAINREC_DIJ_BOX * tp) };
    SDL_RenderRect(app->renderer, &box);
}

/* Recorded Dijkstra heatmap (key 7 in playback of a v8 session): the
 * followed bot's recorded box for the viewed slate (Shift+7 cycles), with
 * the box outlined. Nothing outside the box was recorded. */
static void renderRecordedDijkstraHeatmap(BrainTestApp *app, int screenW, int screenH) {
    const BrainRecDijBotBox *b = btRecordedDijBot(app);
    int viewSlate = app->dijViewSlate;
    const BrainRecDijSlateBox *sl = (b && viewSlate >= 0 && viewSlate < BRAINREC_DIJ_SLATES)
                                    ? &b->slates[viewSlate] : NULL;
    {
        char dijLabel[200];
        if (!sl || !sl->active) {
            SDL_snprintf(dijLabel, sizeof(dijLabel),
                "[7] recorded dijkstra slate=%d: not recorded this frame", viewSlate);
        } else {
            uint32_t curTick = app->recording.frames[app->playbackFrame].tick / 2;
            int life = (sl->meta.started_tick > 0) ? (int)(curTick - sl->meta.started_tick) : 0;
            SDL_snprintf(dijLabel, sizeof(dijLabel),
                "[7] recorded dijkstra slate=%d kind=%d src=(%d,%d)%s life=%d %s box=%dx%d%s",
                viewSlate, (int)sl->meta.kind, sl->meta.src_x, sl->meta.src_y,
                sl->meta.in_boat ? " boat" : "", life,
                sl->meta.done ? "DONE" : "(running)",
                BRAINREC_DIJ_BOX, BRAINREC_DIJ_BOX,
                b->boxValid ? "" : " (no tank: no box)");
        }
        SDL_SetRenderDrawColor(app->renderer, 0, 255, 255, 255);
        SDL_RenderDebugText(app->renderer, 4.0f, 144.0f, dijLabel);
    }
    if (!sl || !sl->active || !b->boxValid) return;

    int   tp, startX, startY, endX, endY;
    float moX, moY;
    mapTileWindow(app, screenW, screenH, &tp, &moX, &moY,
                  &startX, &startY, &endX, &endY);
    (void)startX; (void)startY; (void)endX; (void)endY;
    int zf = app->zoomFactor;
    int x0 = b->cx - BRAINREC_DIJ_HALF, y0 = b->cy - BRAINREC_DIJ_HALF;

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    for (int y = y0; y < y0 + BRAINREC_DIJ_BOX; y++) {
        for (int x = x0; x < x0 + BRAINREC_DIJ_BOX; x++) {
            float c = brainRecDijCostAt(b, viewSlate, x, y, NULL);
            if (c >= BRAINREC_DIJ_INF_LIMIT) continue;   /* not reached / not recorded */

            float t = c / 500.0f;
            if (t > 1.0f) t = 1.0f;
            int r = (int)(t * 255);
            int g = (int)((1.0f - t) * 255);
            SDL_SetRenderDrawColor(app->renderer, r, g, 60, 90);
            SDL_FRect rect = { moX + x * tp, moY + y * tp,
                               (float)tp, (float)tp };
            SDL_RenderFillRect(app->renderer, &rect);

            if (zf >= 2) {
                char numBuf[16];
                SDL_snprintf(numBuf, sizeof(numBuf), "%.0f", c);
                int tw = (int)strlen(numBuf) * 8;
                int th = 8;
                float tx = rect.x + (tp - tw) * 0.5f;
                float ty = rect.y + (tp - th) * 0.5f;
                SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 200);
                SDL_RenderDebugText(app->renderer, tx, ty, numBuf);
            }
        }
    }
    SDL_SetRenderDrawColor(app->renderer, 0, 255, 255, 200);
    SDL_FRect box = { moX + x0 * tp, moY + y0 * tp,
                      (float)(BRAINREC_DIJ_BOX * tp), (float)(BRAINREC_DIJ_BOX * tp) };
    SDL_RenderRect(app->renderer, &box);
}

/* Live Dijkstra heatmap (key 7): per-tile cost-to-every-tile from
 * the followed bot's incremental Dijkstra. Pure O(1) array lookups
 * per tile via brainPathfinderDijkstraCostAt — no thread, no copy.
 * We sample both land and boat layers and display whichever is
 * cheaper. Shift+7 cycles which slate (0..3) is being viewed. */
static void renderDijkstraHeatmap(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxDijkstra)) return;
    if (app->playbackMode && brainRecDijStoreHasData(&g_dijStore)) {
        renderRecordedDijkstraHeatmap(app, screenW, screenH);
        return;
    }
    BrainPathfinder *botPf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (!botPf) return;

    int viewSlate = app->dijViewSlate;
    int expanded = 0, peakOpen = 0, done = 0;
    int active = brainPathfinderDijkstraStatus(botPf, viewSlate,
                                               &expanded, &peakOpen, &done);

    /* Status label — shows which slate is being viewed, its kind, age,
     * and progress. Drawn even when the slate is INACTIVE so the user
     * can see "I cycled to slate 2 but it has nothing" rather than
     * silent absence. Cyan + top-left, just under the bot/zoom status
     * line at the very top. Format mirrors the original optimize-perf
     * branch verbatim so muscle memory carries over. */
    {
        int dijKind = botPf->dij_slates[viewSlate].kind;
        uint32_t dijStarted = botPf->dij_slates[viewSlate].started_tick;
        uint32_t curTick    = serverSimGetTick(app->sim) / 2;
        int life = (dijStarted > 0) ? (int)(curTick - dijStarted) : 0;
        char dijLabel[160];
        SDL_snprintf(dijLabel, sizeof(dijLabel),
            "[7] dijkstra slate=%d kind=%d %s life=%d exp=%d peak_open=%d %s",
            viewSlate, dijKind,
            active ? "ACTIVE" : "INACTIVE",
            life, expanded, peakOpen,
            done ? "DONE" : "(running)");
        SDL_SetRenderDrawColor(app->renderer, 0, 255, 255, 255);
        SDL_RenderDebugText(app->renderer, 4.0f, 144.0f, dijLabel);
    }
    if (!active) return;

    int   tp, startX, startY, endX, endY;
    float moX, moY;
    mapTileWindow(app, screenW, screenH, &tp, &moX, &moY,
                  &startX, &startY, &endX, &endY);
    int zf = app->zoomFactor;

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    for (int y = startY; y <= endY; y++) {
        for (int x = startX; x <= endX; x++) {
            float landC = brainPathfinderDijkstraCostAt(botPf, viewSlate, x, y, 0);
            float boatC = brainPathfinderDijkstraCostAt(botPf, viewSlate, x, y, 1);
            float c = (boatC < landC) ? boatC : landC;
            if (c >= BT_COST_INF_THRESHOLD) continue; /* not yet reached */

            float t = c / 500.0f;
            if (t > 1.0f) t = 1.0f;
            int r = (int)(t * 255);
            int g = (int)((1.0f - t) * 255);
            SDL_SetRenderDrawColor(app->renderer, r, g, 60, 90);
            SDL_FRect rect = { moX + x * tp, moY + y * tp,
                               (float)tp, (float)tp };
            SDL_RenderFillRect(app->renderer, &rect);

            if (zf >= 2) {
                char numBuf[16];
                SDL_snprintf(numBuf, sizeof(numBuf), "%.0f", c);
                int tw = (int)strlen(numBuf) * 8;
                int th = 8;
                float tx = rect.x + (tp - tw) * 0.5f;
                float ty = rect.y + (tp - th) * 0.5f;
                SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 200);
                SDL_RenderDebugText(app->renderer, tx, ty, numBuf);
            }
        }
    }
}

/* Strategic placement heatmap (key 8): scores from Lua's
 * brain.get_strategic_place_heatmap(), rendered as a green→red tile
 * overlay. Best tile highlighted in yellow. */
static void renderStratPlaceHeatmap(BrainTestApp *app, int screenW, int screenH) {
    if (!vizFlag(app->regIdxStratPlace)) return;

    const char *stratText = NULL;
    if (app->playbackMode && app->playbackFrame < app->recording.count) {
        stratText = app->recording.frames[app->playbackFrame].stratPlaceText;
    } else {
        static Uint64 sLastStratPoll = 0;
        Uint64 nowMs = SDL_GetTicks();
        if (!app->stratPlaceText || nowMs - sLastStratPoll > 500) {
            sLastStratPoll = nowMs;
            SDL_free(app->stratPlaceText);
            app->stratPlaceText = serverSimBotEvalLuaString(app->sim, app->followBot,
                "return brain.get_strategic_place_heatmap()");
        }
        stratText = app->stratPlaceText;
    }
    if (!stratText) return;

    int zf = app->zoomFactor;
    int tp = 16 * zf;
    int gameH = screenH - CONTROL_BAR_HEIGHT;
    float scx = screenW / 2.0f;
    float scy = gameH / 2.0f;
    float moX = scx - (app->viewCenterX >> 8) * tp
        - (float)(app->viewCenterX & 0xFF) * tp / 256.0f;
    float moY = scy - (app->viewCenterY >> 8) * tp
        - (float)(app->viewCenterY & 0xFF) * tp / 256.0f;

    float minScore = 1e30f, maxScore = -1e30f;
    int bestMX = -1, bestMY = -1;
    float bestScore = -1e30f;
    const char *scan = stratText;
    while (scan && *scan) {
        int mx, my; float sc;
        if (sscanf(scan, "%d\t%d\t%f", &mx, &my, &sc) == 3 && mx >= 0) {
            if (sc < minScore) minScore = sc;
            if (sc > maxScore) maxScore = sc;
            if (sc > bestScore) { bestScore = sc; bestMX = mx; bestMY = my; }
        }
        scan = strchr(scan, '\n');
        if (scan) scan++;
    }
    float range = maxScore - minScore;
    if (range < 1.0f) range = 1.0f;

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    scan = stratText;
    while (scan && *scan) {
        int mx, my; float sc;
        if (sscanf(scan, "%d\t%d\t%f", &mx, &my, &sc) == 3 && mx >= 0) {
            float t = (sc - minScore) / range;
            int r = (int)((1.0f - t) * 255);
            int g = (int)(t * 255);
            int b = 0;
            int a = 100;
            if (mx == bestMX && my == bestMY) { r = 255; g = 255; b = 0; a = 200; }
            float px = moX + mx * tp;
            float py = moY + my * tp;
            SDL_SetRenderDrawColor(app->renderer, r, g, b, a);
            SDL_FRect rect = { px, py, (float)tp, (float)tp };
            SDL_RenderFillRect(app->renderer, &rect);
            if (zf >= 2) {
                char numBuf[16];
                SDL_snprintf(numBuf, sizeof(numBuf), "%.0f", sc);
                int tw = (int)strlen(numBuf) * 8;
                SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 200);
                SDL_RenderDebugText(app->renderer,
                    px + (tp - tw) * 0.5f, py + (tp - 8) * 0.5f, numBuf);
            }
        }
        scan = strchr(scan, '\n');
        if (scan) scan++;
    }
    SDL_SetRenderDrawColor(app->renderer, 255, 255, 0, 255);
    SDL_RenderDebugText(app->renderer, 4, gameH - 20, "[8] Strategic Pill Placement");
}

/* ---------------- Viz registry callback + Lua state push ----------
 * The brain calls braintest_viz_register("id", ...) at brain.open().
 * Our callback adds the row to the registry. We also need to push
 * each row's current state back to the brain as _BT_VIZ_<UPPER_ID>
 * so viz.lua's is_on() check sees it. The brain stamps the registry
 * idx onto every overlay command (via the trailing viz_idx arg the
 * Lua wrappers thread through), and our renderer filters by that
 * idx using vizRegistryGet(idx)->is_on. */

static void vizConfigPath(char *out, size_t n) {
    /* SDL_GetPrefPath returns a heap-allocated string; must free. */
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (prefDir && prefDir[0]) {
        SDL_snprintf(out, n, "%sBrainTestViz.ini", prefDir);
    } else {
        SDL_snprintf(out, n, "BrainTestViz.ini");
    }
    SDL_free(prefDir);
}

static void vizToggleSaveCallback(int idx) {
    (void)idx;
    char path[FILENAME_MAX];
    vizConfigPath(path, sizeof(path));
    vizRegistrySaveIni(path);
}

/* Push every entry's on/off state + the id→idx lookup table + the
 * X-key suppress flag into every active bot's Lua state. Also
 * pushes _BT_VIZ_IDS (the table viz.lua's vid() reads to learn
 * which integer to stamp on each overlay command). */
static void pushVizStateToBots(ServerSim *sim, bool vizSuppressActive, int followBot);

static int vizRegisterCallback(const char *id, const char *label,
                                const char *short_desc, const char *long_desc,
                                int default_on) {
    int existed_before = (vizRegistryFind(id) >= 0);
    int idx = vizRegistryAddBrain(id, label, short_desc, long_desc,
                                   default_on ? true : false);
    if (idx >= 0 && !existed_before) {
        /* Apply persisted state from INI (load merges over defaults). */
        char path[FILENAME_MAX];
        vizConfigPath(path, sizeof(path));
        vizRegistryLoadIni(path);
    }
    return idx;
}

/* While bots are being created the host sets these so the panel
 * registration callback can tag the entry with the right owner +
 * namespace the type with the brain's name. Both reset to -1 / ""
 * after each bot's brain.open() returns so a stray Lua call
 * outside that window can't accidentally claim ownership.
 * Also set around each bot's brain.think via the preThinkHook so
 * overlay_detail / shotsim_poi calls during think carry the correct
 * bot_owner (they used to always get -1 because g_currentInitBot was
 * only set during brain.open()). */
static int  g_currentInitBot = -1;
static char g_currentInitBrainName[64] = "";

static void preThinkHook(int playerNum) {
    g_currentInitBot = playerNum;  /* -1 signals think complete */
}

/* Keys BrainTest core already binds — bots can't claim these. The
 * check is one-letter-only (uppercase normalized) since shortcuts
 * are single characters. */
static bool isReservedShortcut(char k) {
    /* P is intentionally NOT here — the old host-owned P-window-with-
     * tabs is gone, so bots are free to claim P (e.g. GoalHunter's
     * Pool breakdown). */
    static const char *reserved = "VMXHFTLGCBQ";
    if (k == '\0') return false;
    char up = (k >= 'a' && k <= 'z') ? (char)(k - 'a' + 'A') : k;
    for (const char *p = reserved; *p; p++) {
        if (up == *p) return true;
    }
    return false;
}

/* Brain → host callback for the panel registry. Auto-namespaces
 * the panel type with the registering bot's brain name so two
 * brains registering "pool_grid" with different schemas don't
 * collide ("GoalHunter:pool_grid" vs "OtherBot:pool_grid").
 * Per-bot panel modules in brains/<botname>/braintest_panels/
 * register their renderers under the same namespaced names.
 *
 * `shortcut` is optional. When present and not reserved, the panel
 * gets its own SDL window toggled by that key (lazy-created on
 * first toggle). Reserved keys log a warning and are stripped —
 * the panel still registers, just as a tab in the P window. */
static int panelRegisterCallback(const char *name, const char *type,
                                  const char *lua_expr,
                                  const char *shortcut) {
    if (g_currentInitBot < 0) {
        SDL_Log("WARN: braintest_panel_register('%s') called outside "
                "brain.open() — ignored", name ? name : "?");
        return -1;
    }
    char namespaced[PANEL_REG_TYPE_MAX];
    if (type && type[0] && g_currentInitBrainName[0]) {
        SDL_snprintf(namespaced, sizeof(namespaced), "%s:%s",
                     g_currentInitBrainName, type);
    } else if (type && type[0]) {
        SDL_snprintf(namespaced, sizeof(namespaced), "%s", type);
    } else {
        SDL_snprintf(namespaced, sizeof(namespaced), "text");
    }
    /* Validate shortcut. Single ASCII letter only; uppercased; not
     * reserved. Anything else falls back to "no shortcut" with a
     * one-time warning so the panel doesn't silently vanish. */
    char  shortBuf[2] = { 0, 0 };
    const char *useShort = NULL;
    if (shortcut && shortcut[0]) {
        char k = shortcut[0];
        if (k >= 'a' && k <= 'z') k = (char)(k - 'a' + 'A');
        if (k < 'A' || k > 'Z' || shortcut[1] != '\0') {
            SDL_Log("WARN: panel '%s' shortcut '%s' is not a single "
                    "letter — ignored", name, shortcut);
        } else if (isReservedShortcut(k)) {
            SDL_Log("WARN: panel '%s' shortcut '%c' is reserved by "
                    "BrainTest core — falling back to P-window tab",
                    name, k);
        } else {
            shortBuf[0] = k;
            useShort = shortBuf;
        }
    }
    return panelRegistryAdd(g_currentInitBot, name, namespaced,
                            lua_expr, useShort);
}

/* braintest_shotsim_poi_register host hook. Routes Lua → POI
 * registry; returns the slot index or -1. The brain's bot_owner
 * is the same as g_currentInitBot used for panel registration. */
/* viz_detail registry adapters. The brain calls overlay_detail /
 * overlay_detail_text / overlay_detail_clear via braincore.c; these
 * translate the string-kind to the VizDetailKind enum and forward to
 * the per-tick registry. bot_owner is taken from g_currentInitBot
 * during brain.open and from the followed bot otherwise (-1 if no
 * bot context is active). */
static VizDetailKind vizDetailKindFromStr(const char *s) {
    if (!s) return VIZDETAIL_KIND_RECT;
    if (strcmp(s, "rect")   == 0) return VIZDETAIL_KIND_RECT;
    if (strcmp(s, "circle") == 0) return VIZDETAIL_KIND_CIRCLE;
    if (strcmp(s, "text")   == 0) return VIZDETAIL_KIND_TEXT;
    return VIZDETAIL_KIND_RECT;
}
static int vizDetailRegisterCallback(const char *id, const char *kind,
                                      float x1, float y1, float x2, float y2,
                                      const char *label) {
    return vizDetailRegister(g_currentInitBot, id, vizDetailKindFromStr(kind),
                              x1, y1, x2, y2, label);
}
static int vizDetailAppendBodyCallback(const char *id, const char *line) {
    return vizDetailAppendBody(g_currentInitBot, id, line);
}
static void vizDetailClearCallback(void) {
    vizDetailRegistryClear();
}

static int pillContribBeginPillCallback(int bot, int pill_id, int mx, int my) {
    return pillContribBeginPill(bot, pill_id, mx, my);
}
static void pillContribAddTileCallback(int slot, int tx, int ty, float value) {
    pillContribAddTile(slot, tx, ty, value);
}

static int shotSimPoiRegisterCallback(const char *name,
                                       const char *lua_expr) {
    if (g_currentInitBot < 0) {
        SDL_Log("WARN: braintest_shotsim_poi_register('%s') called "
                "outside brain.open() — ignored", name ? name : "?");
        return -1;
    }
    return shotSimPoiRegister(g_currentInitBot, name, lua_expr);
}

/* The panel window's poll callback runs from inside ImGui rendering
 * and only knows the panel index — it has no app handle. Stash the
 * followBot + recording-enabled flag + sim tick in file-statics the
 * callback can read. Updated every frame the panel window is visible. */
static BYTE     g_panelPollFollowBot   = 0;
/* The poll callback is invoked from inside the ImGui panel renderer
 * with no app handle. Stash the sim here so it can route through the
 * per-sim BotManager. Updated alongside g_panelPollFollowBot each
 * frame the panel window is visible. */
static ServerSim *g_panelPollSim       = NULL;
/* Exposed via braintest_panel_registry.h so per-brain panel
 * renderers (under brains/<name>/braintest_panels/) can route
 * through serverSim* wrappers without holding an app handle. */
ServerSim *braintestGetCurrentSim(void) {
    return g_panelPollSim;
}

/* Off by default: recording produces one file per polled tick per
 * panel, which adds up fast over long sessions and has no rotation
 * yet. Opt in with --record-panels when you want offline replay. */
static bool     g_panelRecordEnabled   = false;
static char     g_panelRecordDir[FILENAME_MAX] = "";

/* Per-frame pcontrib snapshot for playback's shift-2 overlay. Off by
 * default: even with per-pill refcount sharing the long tail of
 * occasionally-changing entries still grows ~2 KB per changed pill
 * per frame, which adds up over multi-hour sessions. Turn on with
 * --record-pcontrib when you actually need scrub-replay of the
 * danger-contribution overlay. With this off, the live overlay still
 * works during play — only playback's view of it is empty. */
static bool     g_recordPcontribEnabled = false;
static uint32_t g_panelPollTick        = 0;
/* Playback bridge — when set, the poll callback returns the
 * recorded panel JSON for `g_panelPollFrame` instead of asking
 * the live brain. Updated by appRender each frame. */
static RecordingBuffer *g_panelPollRecording = NULL;
static int              g_panelPollFrame    = -1;

/* Slugify a panel name for the filename: lowercase, non-alnum → '_'.
 * Output buffer must be ≥ strlen(in)+1. */
static void slugifyPanelName(const char *in, char *out, size_t outLen) {
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < outLen; i++) {
        char c = in[i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out[j++] = c;
        } else if (c >= 'A' && c <= 'Z') {
            out[j++] = (char)(c - 'A' + 'a');
        } else {
            out[j++] = '_';
        }
    }
    out[j] = '\0';
}

/* The brain directory whose pool_render.lua builds the pool panel from a raw
 * recorded pool block (see pool_render_host.h). Set at startup from the
 * loaded brain; empty = not found yet (poolRenderDirFor looks again). */
static char g_poolRenderDir[1024] = "";

static bool dirHasPoolRender(const char *dir) {
    char tryPath[1100];
    SDL_snprintf(tryPath, sizeof(tryPath), "%s/pool_render.lua", dir);
    SDL_IOStream *io = SDL_IOFromFile(tryPath, "r");
    if (io) { SDL_CloseIO(io); return true; }
    return false;
}

/* Picks the directory for pool_render.lua: the loaded brain's own directory
 * first (brainScript is its init.lua path), then the usual GoalHunter
 * places, so a recording made by GoalHunter still renders when BrainTest
 * runs another brain. */
static void poolRenderPickDir(const char *brainScript) {
    g_poolRenderDir[0] = '\0';
    if (brainScript && brainScript[0]) {
        char dir[1024];
        SDL_snprintf(dir, sizeof(dir), "%s", brainScript);
        char *slash = NULL;
        for (char *q = dir; *q; q++) if (*q == '/' || *q == '\\') slash = q;
        if (slash) *slash = '\0'; else SDL_snprintf(dir, sizeof(dir), ".");
        if (dirHasPoolRender(dir)) {
            SDL_snprintf(g_poolRenderDir, sizeof(g_poolRenderDir), "%s", dir);
            return;
        }
    }
    const char *dirs[] = { "brains/GoalHunter", "Brains/GoalHunter",
                           "../brains/GoalHunter", "data/Brains/GoalHunter" };
    for (int i = 0; i < 4; i++) {
        if (dirHasPoolRender(dirs[i])) {
            SDL_snprintf(g_poolRenderDir, sizeof(g_poolRenderDir), "%s", dirs[i]);
            return;
        }
    }
}

/* A recorded pool block as panel JSON. Old recordings hold the JSON itself
 * (copied as is). New ones hold the brain's raw capture, which is rendered
 * here, at view time, in a plain Lua state (pool_render_host.c). The last
 * render per panel is kept, so a paused frame does not render again. */
static char *panelRecordedJson(int panel_idx, const char *rec) {
    if (!poolRenderIsRaw(rec)) {
        size_t n = strlen(rec);
        char *copy = (char *)malloc(n + 1);
        if (copy) memcpy(copy, rec, n + 1);
        return copy;
    }
    static char *lastRec[PANEL_REG_MAX];
    static char *lastJson[PANEL_REG_MAX];
    if (panel_idx >= 0 && panel_idx < PANEL_REG_MAX
        && lastRec[panel_idx] && lastJson[panel_idx]
        && strcmp(lastRec[panel_idx], rec) == 0) {
        size_t n = strlen(lastJson[panel_idx]);
        char *copy = (char *)malloc(n + 1);
        if (copy) memcpy(copy, lastJson[panel_idx], n + 1);
        return copy;
    }
    if (!g_poolRenderDir[0]) poolRenderPickDir(NULL);
    char err[512];
    char *json = poolRenderToJson(g_poolRenderDir[0] ? g_poolRenderDir
                                                     : "brains/GoalHunter",
                                  rec, err, sizeof(err));
    if (err[0]) {
        static bool warned = false;
        if (!warned) { fprintf(stderr, "BrainTest: %s\n", err); warned = true; }
    }
    if (json && panel_idx >= 0 && panel_idx < PANEL_REG_MAX) {
        size_t rn = strlen(rec), jn = strlen(json);
        char *r = (char *)malloc(rn + 1);
        char *j = (char *)malloc(jn + 1);
        if (r && j) {
            memcpy(r, rec, rn + 1);
            memcpy(j, json, jn + 1);
            free(lastRec[panel_idx]);
            free(lastJson[panel_idx]);
            lastRec[panel_idx] = r;
            lastJson[panel_idx] = j;
        } else {
            free(r);
            free(j);
        }
    }
    return json;
}

static char *panelPollCallback(int panel_idx) {
    const PanelRegistryEntry *e = panelRegistryGet(panel_idx);
    if (!e || !e->lua_expr[0]) return NULL;
    /* Playback path: serve the recorded JSON for this frame. We
     * hand back a heap-allocated copy because the panel window
     * frees what we return. */
    if (g_panelPollRecording
        && g_panelPollFrame >= 0
        && g_panelPollFrame < g_panelPollRecording->count
        && panel_idx >= 0
        && panel_idx < PANEL_REG_MAX) {
        const char *rec = g_panelPollRecording->frames[g_panelPollFrame]
                          .recordedPanels[panel_idx];
        /* Round-robin pool recording (winbolods default) captures each bot's
         * pool JSON only every botCount-th frame; walk back to the latest
         * sample so the panel shows near-current data instead of NO DATA on
         * the in-between frames. Bounded walk: 64 frames covers a 16-bot
         * round-robin four times over; a truly absent panel still falls
         * through to the sentinel. */
        for (int back = 1; !rec && back <= 64 && g_panelPollFrame - back >= 0; back++) {
            rec = g_panelPollRecording->frames[g_panelPollFrame - back]
                  .recordedPanels[panel_idx];
        }
        if (rec) return panelRecordedJson(panel_idx, rec);
        /* No recorded data for this frame. We USED to fall through and
         * poll the live brain, which silently showed today's state as
         * if it were historical — actively misleading. Return a clear
         * sentinel JSON so the panel renders "-" everywhere instead. */
        static const char *kNoData =
            "{\"phase\":\"-\",\"tick\":-1,\"replan_left\":-1,\"bot\":-1,"
            "\"sections\":[{\"id\":\"nodata\",\"name\":\"NO RECORDING DATA\","
            "\"weight\":1.0,\"winner_id\":-1,"
            "\"rows\":[{\"id\":-1,\"mx\":0,\"my\":0,\"cost\":-1,"
            "\"weighted\":-1,\"is_winner\":false,\"active_goal\":false,"
            "\"stale\":-1,\"formula\":\"spot{-} + pickup{-}*wound_x2{-} + (stale{-} + diff{-} + anger{-} + xfire{-} + intcpt{-}) * hp{-} + ammo{-}||NO recorded data for this frame: the panel was either not registered yet, the bot owning it was not active, or the brain returned nil. Playback NO LONGER falls back to live brain — the previous fallback silently showed current-state values mislabeled as historical.\",\"reject\":null,\"reject_remaining\":0,\"imminent\":false}]}]}";
        size_t n = strlen(kNoData);
        char *copy = (char *)malloc(n + 1);
        if (copy) memcpy(copy, kNoData, n + 1);
        return copy;
    }
    char *body = serverSimBotEvalLuaString(g_panelPollSim,
                                           g_panelPollFollowBot, e->lua_expr);
    /* Persist to disk so the same per-tick snapshot can be inspected
     * offline (great for "look at the queue at tick 4321" — files
     * are JSON for typed panels, raw text for the "text" type). */
    if (body && g_panelRecordEnabled && g_panelRecordDir[0]) {
        char slug[PANEL_REG_NAME_MAX];
        slugifyPanelName(e->name, slug, sizeof(slug));
        char path[FILENAME_MAX];
        SDL_snprintf(path, sizeof(path), "%s/p%d_%s_%u.json",
                     g_panelRecordDir, e->bot_owner, slug,
                     (unsigned)g_panelPollTick);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(body, 1, strlen(body), f);
            fclose(f);
        }
    }
    return body;
}

static void signalHandler(int sig) {
    (void)sig;
    appQuit = TRUE;
}

/* ------------------------------------------------------------------ */
/* Command-line parsing                                                */
/* ------------------------------------------------------------------ */

static char optBrain[512] = "brains/GoalHunter";
static char optBotInit[1024] = ""; /* -bot-init spec; per-bot brain paths + [arg] */
static char optMap[512]   = "";
static char optLoadSession[1024] = "";  /* -loadsession <dir>: replay a brainrec.btr */
static int  optNumPlayers = 1;
static bool optNumPlayersExplicit = false; /* true once -noplayers seen, for -teams reconciliation */
static int  optNumTeams   = 0;   /* 0 = FFA (no alliances); otherwise round-robin team assignment */
/* Explicit per-team sizes from `-teams a,b,c`. When optNumTeamSizes > 0 the
 * bots are assigned to teams contiguously (first a bots -> team 1, next b ->
 * team 2, ...) instead of round-robin, and the sum overrides -noplayers. */
static int  optTeamSizes[MAX_TANKS] = { 0 };
static int  optNumTeamSizes = 0;
static int  optFollow     = 0;
/* -victim_ids <comma-sep player ids>: mark each listed bot as a
 * test "victim". The brain reads _BT_VICTIM = true on that bot's
 * Lua state, which can be wired up to perform actions that
 * facilitate testing the real bots — e.g. sending the LGM out to
 * be targeted by kill_lgm, dropping a pill at a fixed spot, parking
 * the tank as bait, etc. Default: no victims; bots behave normally. */
static bool optVictim[MAX_TANKS] = { false };
static aiType  optAI      = aiFull;
static gameType optGame   = gameOpen;
/* --opt: load the brain from its stripped opt/ subdirectory and start
 * with BRAIN_DEBUG_MODE=false. Used to feel true production perf
 * without leaving BrainTest. Default false → un-stripped, debug=true. */
static bool optProduction   = false;
static char optRunScript[1024] = "";
/* Profiling toggles. In dev mode (no --opt) BOTH default to on so the Y
 * panel and logs Just Work. In --opt mode both default to off; pass
 * --profile to enable in-memory timing (Y panel) without disk I/O, and
 * --profile-log to enable file writes too (which implies --profile). */
static int  optProfile    = 0;
static int  optProfileLog = 0;
/* --instr-profile: arm GoalHunter's Lua instruction-sampling profiler
 * (per-bot p<N>_profile.tsv). Benchmark diagnostics only — see below. */
static int  optInstrProfile = 0;
/* JSONL behavior log (brain_p<N>.jsonl, goal_player%d.log, etc.). Always
 * on in dev mode; opt-in under --opt via --log-json. Independent of the
 * profile flags — behavior trace is about decisions, not perf. */
static int  optLogJson    = 0;
/* BrainTest runs brains unsandboxed by default — it relies on the dev-only
 * tooling (debugger.lua, profiler.lua, io.popen, debug.sethook) that the
 * brain sandbox removes. --safe-brains opts into the cage to exercise it. */
static int  optSafeBrains = 0;
static int  optAutoStart = 0;
static int  optNoBotKill = 0;   /* --no-bot-kill: uncapped think budget; bots never deadline-killed / throttled */
static int  g_playbackAutoplay = 0;  /* --playback-autoplay: drive a -loadsession replay from frame 0 and quit at the end (headless verification) */
static int  optMaxTicks = 0;   /* 0 = run forever */
/* Tick cadence in ms requested via --speed-ms; snapped to the nearest
 * SPEED_PRESETS entry at startup. 0 = unset (use DEFAULT_SPEED_INDEX). */
static int  optSpeedMs = 0;
/* Brain-dispatch thread count (workers + producer). 0 = use the default
 * (2). Set via -threads; clamped to [1, cores] at init. */
static int  optThreads = 0;

static void printUsage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [options]\n"
        "\n"
        "Options:\n"
        "  -brain PATH      Brain script directory (default: brains/GoalHunter)\n"
        "  -bot-init SPEC   Per-bot brain paths by id: 'range=path[arg],...' where range\n"
        "                   is 'a-b' or 'n' and optional [arg] sets that bot's BRAIN_INIT\n"
        "                   table: ';'-separated key=value pairs, a bare word being '1'.\n"
        "                   Ids not listed use -brain. E.g. 0-3=brains/A/init.lua,4=brains/B/init.lua[llm]\n"
        "  -noplayers N     Number of bot players (default: 1)\n"
        "  -threads N       Brain dispatch threads incl. producer (default: 2, max: cores)\n"
        "  -teams N         Split bots into N teams via round-robin (default: 0 = FFA)\n"
        "  -teams a,b,c     Explicit team sizes (e.g. 4,5,6). Sum overrides -noplayers;\n"
        "                   bots assigned contiguously (first a -> team 1, next b -> team 2).\n"
        "  -map PATH        Map file (default: built-in Everard Island)\n"
        "  -follow N        Follow bot N with camera (default: 0)\n"
        "  -ai TYPE         AI type: none, yes, advantage, full (default: full)\n"
        "  -game TYPE       Game type: open, tournament, strict (default: open)\n"
        "  --record-panels  Write per-tick panel JSON to debug_sessions/<ts>/panels/\n"
        "  --record-pcontrib  Record per-tick pill-contribution snapshots so the\n"
        "                     shift-2 overlay works during playback (off by default;\n"
        "                     each changed pill entry is ~2 KB so long runs grow fast)\n"
        "  --record-all      Keep ALL recorded frames (up to ~30 min). Default is a\n"
        "                     60-second sliding window so long runs stay bounded.\n"
        "  --opt            Load stripped opt/ brain (debug=false). Production-mode feel.\n"
        "  --run-script PATH  Run PATH as a Lua script in the brain's VM after Brain.open,\n"
        "                     then exit. The script has full access to cpf, world, etc.\n"
        "  --profile          (--opt only) In-memory timing → Y panel time bar. No file writes.\n"
        "  --profile-log      (--opt only) Profiling + write optimize.log/performance.ticks.log.\n"
        "                     Implies --profile. In dev mode (no --opt) both are on by default.\n"
        "  --instr-profile    Write per-bot Lua instruction-sampling profile (p<bot>_profile.tsv);\n"
        "                     benchmark diagnostics — disables tick-budget kills while sampling.\n"
        "  --log-json         (--opt only) Write brain_p<N>.jsonl + goal_player<N>.log behavior\n"
        "                     traces. On by default in dev mode.\n"
        "  --safe-brains      Run brains in the restricted sandbox (off by default in\n"
        "                     BrainTest, which needs the dev-only debug tooling).\n"
        "  --auto-start       Skip the auto-pause at tick 4 and run immediately.\n"
        "  --no-bot-kill      Never budget-kill bots. Each bot runs its full tier every\n"
        "                     tick (ticks just take longer) instead of being aborted mid-\n"
        "                     think and throttled to a lower tier. For debugging brains.\n"
        "  --brain-model-clock P  --no-bot-kill, and the brains' clocks read MODEL time\n"
        "                     (C work counts x src/bolo/brain_cost_table.h x the profile\n"
        "                     speed): strong (Ryzen 5 5600, 1.0x, 12 runners), medium\n"
        "                     (i5-6600, 1.27x, 4), weak (i5-3317U, 2.32x, 4).\n"
        "  --brain-model-kill on|off  With --brain-model-clock only. on (the default\n"
        "                     with the model clock): kill a think when its MODEL time\n"
        "                     reaches the model brain.targetMs (the real kill's rule on\n"
        "                     model time; the same in every run; JIT off). off: no think\n"
        "                     is killed.\n"
        "  --brain-sim-reserve auto|MS  The ms the per-bot target keeps back for the\n"
        "                     frame's non-brain work. auto (default): 1.5 x the\n"
        "                     measured envelope + 0.5, clamped 1..6 ms (6 ms for the first\n"
        "                     50 frames); under --brain-model-clock a fixed reserve per\n"
        "                     profile. MS = fixed (0..20); 6 = the old fixed reserve.\n"
        "  --max-ticks N      Exit automatically after N ticks (flushes perf log).\n"
        "  --speed-ms N       Tick cadence in ms (snapped to nearest preset; 1 = 20x realtime).\n"
        "  -victim_ids IDS  Comma-sep list of bot ids to flag as test victims\n"
        "                   (e.g. -victim_ids 0,2). The brain reads _BT_VICTIM=true\n"
        "                   on each marked bot, which can be wired up to perform\n"
        "                   actions that facilitate testing the real bots — e.g.\n"
        "                   sending the LGM out to be targeted by kill_lgm.\n"
        "\n"
        "Controls:\n"
        "  Arrows           Scroll map (switches to free camera)\n"
        "  Space            Pause / unpause\n"
        "  Tab              Cycle followed bot\n"
        "  1-4              Toggle overlays (influence/danger/frontline/path)\n"
        "  8                Toggle strategic pill-placement heatmap\n"
        "  0                All overlays off\n"
        "  +/-/scroll       Zoom in/out\n"
        "  F                Toggle free camera / follow mode\n"
        "  Left click       Show A* cost + path to tile (magenta); on a tank's tile, follow it\n"
        "  Right click      Clear click overlay\n",
        prog);
}

static bool parseArgs(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-brain") == 0 || strcmp(argv[i], "--brain") == 0) && i + 1 < argc) {
            strncpy(optBrain, argv[++i], sizeof(optBrain) - 1);
        } else if ((strcmp(argv[i], "-bot-init") == 0 || strcmp(argv[i], "--bot-init") == 0) && i + 1 < argc) {
            strncpy(optBotInit, argv[++i], sizeof(optBotInit) - 1);
        } else if ((strcmp(argv[i], "-noplayers") == 0 || strcmp(argv[i], "--noplayers") == 0) && i + 1 < argc) {
            optNumPlayers = atoi(argv[++i]);
            if (optNumPlayers < 1) optNumPlayers = 1;
            if (optNumPlayers > 16) optNumPlayers = 16;
            optNumPlayersExplicit = true;
        } else if ((strcmp(argv[i], "-threads") == 0 || strcmp(argv[i], "--threads") == 0) && i + 1 < argc) {
            optThreads = atoi(argv[++i]);
            if (optThreads < 1) optThreads = 1;
            if (optThreads > MAX_TANKS) optThreads = MAX_TANKS;
        } else if ((strcmp(argv[i], "-teams") == 0 || strcmp(argv[i], "--teams") == 0) && i + 1 < argc) {
            const char *tv = argv[++i];
            if (strchr(tv, ',') != NULL) {
                /* Explicit per-team sizes: "4,5,6" -> team1=4, team2=5, team3=6.
                 * Sum overrides -noplayers (reconciled after the parse loop). */
                optNumTeamSizes = 0;
                const char *p = tv;
                while (*p && optNumTeamSizes < MAX_TANKS) {
                    int sz = atoi(p);
                    if (sz < 1) {
                        fprintf(stderr, "-teams: each team size must be >= 1 (got '%s')\n", tv);
                        return FALSE;
                    }
                    optTeamSizes[optNumTeamSizes++] = sz;
                    const char *comma = strchr(p, ',');
                    if (!comma) break;
                    p = comma + 1;
                }
                optNumTeams = optNumTeamSizes;
            } else {
                optNumTeams = atoi(tv);
                if (optNumTeams < 0) optNumTeams = 0;
                if (optNumTeams > MAX_TANKS) optNumTeams = MAX_TANKS;
            }
        } else if ((strcmp(argv[i], "-map") == 0 || strcmp(argv[i], "--map") == 0) && i + 1 < argc) {
            strncpy(optMap, argv[++i], sizeof(optMap) - 1);
        } else if ((strcmp(argv[i], "-loadsession") == 0 || strcmp(argv[i], "--loadsession") == 0) && i + 1 < argc) {
            strncpy(optLoadSession, argv[++i], sizeof(optLoadSession) - 1);
        } else if ((strcmp(argv[i], "-follow") == 0 || strcmp(argv[i], "--follow") == 0) && i + 1 < argc) {
            optFollow = atoi(argv[++i]);
        } else if ((strcmp(argv[i], "-ai") == 0 || strcmp(argv[i], "--ai") == 0) && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "none") == 0)           optAI = aiNone;
            else if (strcmp(v, "yes") == 0)        optAI = aiYes;
            else if (strcmp(v, "advantage") == 0)  optAI = aiYesAdvantage;
            else if (strcmp(v, "full") == 0)        optAI = aiFull;
            else { fprintf(stderr, "Unknown AI type: %s\n", v); return FALSE; }
        } else if ((strcmp(argv[i], "-game") == 0 || strcmp(argv[i], "--game") == 0) && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "open") == 0)             optGame = gameOpen;
            else if (strcmp(v, "tournament") == 0)  optGame = gameTournament;
            else if (strcmp(v, "strict") == 0)      optGame = gameStrictTournament;
            else { fprintf(stderr, "Unknown game type: %s\n", v); return FALSE; }
        } else if (strcmp(argv[i], "--record-panels") == 0) {
            /* Enable per-tick panel JSON dumps to
             * debug_sessions/<ts>/panels/. Off by default — there's
             * no rotation yet so a long session creates many files.
             * Use when you want to inspect / replay later. */
            g_panelRecordEnabled = true;
        } else if (strcmp(argv[i], "--record-pcontrib") == 0) {
            /* Enable per-tick pill-danger-contribution snapshots so
             * the shift-2 overlay works during playback. Off by
             * default because each changed pill entry is ~2 KB and
             * long sessions push the recording buffer multi-GB. */
            g_recordPcontribEnabled = true;
        } else if (strcmp(argv[i], "--record-all") == 0) {
            /* Disable the sliding-window cap on the recording buffer:
             * keep ALL frames up to MAX_RECORDING_FRAMES (~30 min @
             * 50Hz) instead of the default 60-second rolling window.
             * Off by default to keep memory bounded on long runs. */
            g_recordingMaxFrames = MAX_RECORDING_FRAMES;
        } else if (strcmp(argv[i], "--opt") == 0) {
            /* Load brain from the stripped opt/ subdirectory with
             * BRAIN_DEBUG_MODE=false — true production-mode feel. */
            optProduction = true;
        } else if (strcmp(argv[i], "--profile") == 0) {
            optProfile = 1;
        } else if (strcmp(argv[i], "--profile-log") == 0) {
            /* --profile-log implies --profile (file-writing without
             * measurement makes no sense — buffer would be empty). */
            optProfile    = 1;
            optProfileLog = 1;
        } else if (strcmp(argv[i], "--instr-profile") == 0) {
            optInstrProfile = 1;
        } else if (strcmp(argv[i], "--log-json") == 0) {
            optLogJson = 1;
        } else if (strcmp(argv[i], "--safe-brains") == 0) {
            optSafeBrains = 1;
        } else if (strcmp(argv[i], "--auto-start") == 0) {
            optAutoStart = 1;
        } else if (strcmp(argv[i], "--no-bot-kill") == 0) {
            optNoBotKill = 1;
        } else if (strcmp(argv[i], "--brain-model-clock") == 0 && i + 1 < argc) {
            /* Set before any brain loads (os.clock is swapped at load). */
            if (!botManagerSetModelClock(argv[++i])) {
                fprintf(stderr, "--brain-model-clock: unknown profile '%s' (profiles: %s)\n",
                        argv[i], botManagerModelClockProfiles());
                return 1;
            }
            optNoBotKill = 1;
        } else if (strcmp(argv[i], "--brain-model-kill") == 0 && i + 1 < argc) {
            if (!botManagerSetModelKill(argv[++i])) {
                fprintf(stderr, "--brain-model-kill: expected on or off (got '%s')\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--brain-sim-reserve") == 0 && i + 1 < argc) {
            if (!botManagerSetSimReserve(argv[++i])) {
                fprintf(stderr, "--brain-sim-reserve: expected auto or a ms value 0..20 (got '%s')\n",
                        argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--playback-autoplay") == 0) {
            g_playbackAutoplay = 1;
        } else if (strcmp(argv[i], "--max-ticks") == 0 && i + 1 < argc) {
            optMaxTicks = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--speed-ms") == 0 && i + 1 < argc) {
            optSpeedMs = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--run-script") == 0 && i + 1 < argc) {
            strncpy(optRunScript, argv[++i], sizeof(optRunScript) - 1);
        } else if ((strcmp(argv[i], "-victim_ids") == 0
                    || strcmp(argv[i], "--victim_ids") == 0) && i + 1 < argc) {
            /* Comma-separated bot player ids. Each marked bot gets
             * _BT_VICTIM = true injected after Brain.open. The brain
             * can hook this to perform whatever test-facilitation
             * behavior is needed (LGM dispatch, pill drop, tank park,
             * etc.). */
            const char *list = argv[++i];
            const char *p = list;
            while (*p) {
                char *endp;
                long n = strtol(p, &endp, 10);
                if (endp == p) break;
                if (n >= 0 && n < MAX_TANKS) {
                    optVictim[n] = true;
                }
                p = endp;
                while (*p == ',' || *p == ' ') p++;
            }
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printUsage(argv[0]);
            exit(0);
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            printUsage(argv[0]);
            return FALSE;
        }
    }
    /* Reconcile explicit -teams sizes with -noplayers (done after the loop so
     * argument order doesn't matter). The size sum is authoritative: it sets
     * the bot count, and we error rather than silently disagree if -noplayers
     * was also given with a different total. */
    if (optNumTeamSizes > 0) {
        int sum = 0;
        for (int t = 0; t < optNumTeamSizes; t++) sum += optTeamSizes[t];
        if (sum > MAX_TANKS) {
            fprintf(stderr, "-teams: sum of team sizes (%d) exceeds MAX_TANKS (%d)\n",
                    sum, MAX_TANKS);
            return FALSE;
        }
        if (optNumPlayersExplicit && optNumPlayers != sum) {
            fprintf(stderr, "-teams sizes sum to %d but -noplayers is %d; "
                    "they must match (or omit -noplayers)\n", sum, optNumPlayers);
            return FALSE;
        }
        optNumPlayers = sum;
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Find brain script                                                   */
/* ------------------------------------------------------------------ */

static bool findBrainScript(const char *base, char *out, size_t outLen) {
    /* Try: base/init.lua, base.lua, base as-is */
    char tryPath[1024];

    SDL_snprintf(tryPath, sizeof(tryPath), "%s/init.lua", base);
    SDL_IOStream *io = SDL_IOFromFile(tryPath, "r");
    if (io) { SDL_CloseIO(io); SDL_snprintf(out, outLen, "%s", tryPath); return true; }

    SDL_snprintf(tryPath, sizeof(tryPath), "%s.lua", base);
    io = SDL_IOFromFile(tryPath, "r");
    if (io) { SDL_CloseIO(io); SDL_snprintf(out, outLen, "%s", tryPath); return true; }

    io = SDL_IOFromFile(base, "r");
    if (io) { SDL_CloseIO(io); SDL_snprintf(out, outLen, "%s", base); return true; }

    /* Try Brains/ prefix variants (including ../brains/ for build dirs) */
    const char *prefixes[] = { "Brains/", "brains/", "../brains/", "data/Brains/" };
    for (int i = 0; i < 4; i++) {
        SDL_snprintf(tryPath, sizeof(tryPath), "%s%s/init.lua", prefixes[i], base);
        io = SDL_IOFromFile(tryPath, "r");
        if (io) { SDL_CloseIO(io); SDL_snprintf(out, outLen, "%s", tryPath); return true; }
    }

    /* Then the same names beside the exe. A -loadsession replay is often run
     * with cwd set to the recording's game folder, which has no brains dir;
     * without this no bot is created, so Tab has no bot to switch to. */
    bool absolute = (base[0] == '/' || base[0] == '\\' ||
                     (base[0] && base[1] == ':'));
    const char *exeDir = absolute ? NULL : SDL_GetBasePath();
    if (exeDir) {
        const char *exePrefixes[] = { "", "Brains/", "brains/", "../brains/", "data/Brains/" };
        for (int i = 0; i < 5; i++) {
            SDL_snprintf(tryPath, sizeof(tryPath), "%s%s%s/init.lua",
                         exeDir, exePrefixes[i], base);
            io = SDL_IOFromFile(tryPath, "r");
            if (io) { SDL_CloseIO(io); SDL_snprintf(out, outLen, "%s", tryPath); return true; }
        }
    }

    return false;
}

/* ------------------------------------------------------------------ */
/* Map bounds calculation                                              */
/* ------------------------------------------------------------------ */

static void calcMapBounds(BrainTestApp *app) {
    int minX = 255, minY = 255, maxX = 0, maxY = 0;

    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
        for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
            if (serverSimGetMapTerrain(app->sim, (BYTE)x, (BYTE)y) != DEEP_SEA) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    BYTE np = serverSimGetPillCount(app->sim);
    for (BYTE i = 1; i <= np; i++) {
        BYTE px, py;
        if (!serverSimGetPill(app->sim, i, &px, &py, NULL, NULL, NULL)) continue;
        if (px < minX) minX = px;
        if (px > maxX) maxX = px;
        if (py < minY) minY = py;
        if (py > maxY) maxY = py;
    }
    BYTE nb = serverSimGetBaseCount(app->sim);
    for (BYTE i = 1; i <= nb; i++) {
        BYTE bx, by;
        if (!serverSimGetBase(app->sim, i, &bx, &by, NULL)) continue;
        if (bx < minX) minX = bx;
        if (bx > maxX) maxX = bx;
        if (by < minY) minY = by;
        if (by > maxY) maxY = by;
    }
    BYTE ns = serverSimGetStartCount(app->sim);
    for (BYTE i = 1; i <= ns; i++) {
        BYTE sx, sy;
        if (!serverSimGetStart(app->sim, i, &sx, &sy, NULL)) continue;
        if (sx < minX) minX = sx;
        if (sx > maxX) maxX = sx;
        if (sy < minY) minY = sy;
        if (sy > maxY) maxY = sy;
    }

    int pad = 5;
    if (minX > pad) minX -= pad; else minX = 0;
    if (minY > pad) minY -= pad; else minY = 0;
    if (maxX + pad < 255) maxX += pad; else maxX = 255;
    if (maxY + pad < 255) maxY += pad; else maxY = 255;

    app->mapMinX = minX; app->mapMinY = minY;
    app->mapMaxX = maxX; app->mapMaxY = maxY;
}

/* ------------------------------------------------------------------ */
/* Screen ↔ map coordinate conversion                                  */
/* ------------------------------------------------------------------ */

static bool screenToMap(BrainTestApp *app, float sx, float sy,
                        int screenW, int screenH, int *outMX, int *outMY) {
    int zf = app->zoomFactor;
    int tilePixels = 16 * zf;
    int centerMX = app->viewCenterX >> 8;
    int centerMY = app->viewCenterY >> 8;
    float scx = screenW / 2.0f;
    float scy = screenH / 2.0f;
    float mapOriginX = scx - centerMX * tilePixels
                       - (float)(app->viewCenterX & 0xFF) * tilePixels / 256.0f;
    float mapOriginY = scy - centerMY * tilePixels
                       - (float)(app->viewCenterY & 0xFF) * tilePixels / 256.0f;

    int mx = (int)floorf((sx - mapOriginX) / tilePixels);
    int my = (int)floorf((sy - mapOriginY) / tilePixels);
    if (mx < 0 || mx > 255 || my < 0 || my > 255) return false;
    *outMX = mx;
    *outMY = my;
    return true;
}

/* Screen → world units (full 1/256-tile precision). Used for the
 * sub-tile hover-coords HUD overlay. Returns false if the cursor
 * is outside the 256×256-tile map. */
static bool screenToWU(BrainTestApp *app, float sx, float sy,
                       int screenW, int screenH,
                       int *outWX, int *outWY) {
    int zf = app->zoomFactor;
    int tilePixels = 16 * zf;
    int centerMX = app->viewCenterX >> 8;
    int centerMY = app->viewCenterY >> 8;
    float scx = screenW / 2.0f;
    float scy = screenH / 2.0f;
    float mapOriginX = scx - centerMX * tilePixels
                       - (float)(app->viewCenterX & 0xFF) * tilePixels / 256.0f;
    float mapOriginY = scy - centerMY * tilePixels
                       - (float)(app->viewCenterY & 0xFF) * tilePixels / 256.0f;
    float tileFX = (sx - mapOriginX) / tilePixels;
    float tileFY = (sy - mapOriginY) / tilePixels;
    int wx = (int)floorf(tileFX * 256.0f);
    int wy = (int)floorf(tileFY * 256.0f);
    if (wx < 0 || wx > 256 * 256 - 1 || wy < 0 || wy > 256 * 256 - 1)
        return false;
    *outWX = wx;
    *outWY = wy;
    return true;
}

/* ------------------------------------------------------------------ */
/* Debug pathfinder sync & click-cost computation                      */
/* ------------------------------------------------------------------ */

/* Copy terrain/danger/influence/config from brain's pathfinder to debug PF */
static void syncDebugPathfinder(BrainTestApp *app) {
    BrainPathfinder *src = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    BrainPathfinder *dst = app->debugPF;
    if (!src || !dst) return;

    dst->map = src->map;
    memcpy(dst->danger_grid, src->danger_grid, sizeof(src->danger_grid));
    memcpy(dst->influence_grid, src->influence_grid, sizeof(src->influence_grid));
    memcpy(dst->overlay_grid, src->overlay_grid, sizeof(src->overlay_grid));
    memcpy(dst->terrain_cost_table, src->terrain_cost_table, sizeof(src->terrain_cost_table));
    memcpy(dst->terrain_cost_boat_table, src->terrain_cost_boat_table, sizeof(src->terrain_cost_boat_table));
    memcpy(dst->terrain_speed_table, src->terrain_speed_table, sizeof(src->terrain_speed_table));
    dst->turn_cost = src->turn_cost;
    dst->wall_shoot_cost = src->wall_shoot_cost;
    dst->wall_shoot_shells = src->wall_shoot_shells;
    dst->shell_reserve = src->shell_reserve;
    dst->road_build_cost = src->road_build_cost;
    dst->tree_reserve = src->tree_reserve;
    dst->mine_penalty = src->mine_penalty;
    dst->estimate_samples = src->estimate_samples;
    dst->water_drain_rate = src->water_drain_rate;
    dst->shell_loss_cost = src->shell_loss_cost;
    dst->mine_loss_cost = src->mine_loss_cost;
    dst->armour_drain_rate = src->armour_drain_rate;
    dst->min_shells = src->min_shells;
    dst->min_mines = src->min_mines;
    dst->min_armour = src->min_armour;
}

/* Run a full A* from tank to (dmx,dmy) on the debug pathfinder */
static void computeClickPath(BrainTestApp *app, int dmx, int dmy) {
    BrainPathfinder *dpf = app->debugPF;
    if (!dpf || !dpf->map) return;

    /* Origin: in playback, use the followed tank's RECORDED position
     * for that frame so the A* path lines up with where the tank is
     * being rendered. In live mode use the live tank state. Without
     * this, a playback click would show a path from the live tank
     * (which has moved on by many ticks), not the one on screen. */
    int smx, smy, in_boat = 0;
    int res_shells = 40, res_trees = 20, res_mines = 20, res_armour = 40;
    bool got_origin = false;
    if (app->playbackMode
        && app->playbackFrame >= 0
        && app->playbackFrame < app->recording.count) {
        const RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
        for (int i = 0; i < pf_->tankCount; i++) {
            if (pf_->tanks[i].playerNum == app->followBot) {
                smx = pf_->tanks[i].worldX >> 8;
                smy = pf_->tanks[i].worldY >> 8;
                in_boat    = (pf_->tanks[i].tankStatus & TANK_STATUS_ON_BOAT) ? 1 : 0;
                res_shells = pf_->tanks[i].shells;
                res_trees  = pf_->tanks[i].trees;
                res_mines  = pf_->tanks[i].mines;
                res_armour = pf_->tanks[i].armour;
                got_origin = true;
                break;
            }
        }
    }
    if (!got_origin) {
        WORLD twx, twy;
        if (!serverSimGetTankState(app->sim, app->followBot, &twx, &twy)) return;
        smx = twx >> 8;
        smy = twy >> 8;
        tank *t = &serverSimGetGameSim(app->sim)->tanks[app->followBot];
        in_boat    = tankIsOnBoat(t) ? 1 : 0;
        res_shells = tankGetShells(t);
        res_trees  = tankGetTrees(t);
        res_mines  = tankGetMines(t);
        res_armour = tankGetArmour(t);
    }

    /* Reset the debug PF search state by changing destination */
    dpf->status = 0;
    dpf->dest_x = -1;
    dpf->dest_y = -1;

    /* Run PathTo so pf->status / closed set / parent chain get populated
     * — required by brainPathfinderTracePath below to draw the pink
     * click-path line.  Cost is read from pf->g_cost at the dest node
     * (cheaper of land vs boat layer). */
    int nx, ny;
    int status = 0;
    for (int iter = 0; iter < 20 && status == 0; iter++) {
        status = brainPathfinderPathTo(dpf, smx, smy, dmx, dmy,
                                        in_boat, res_shells, res_trees, res_mines, res_armour,
                                        100000, &nx, &ny);
    }
    if (status == 1) {
        int ni_land = dmy * 256 + dmx;
        int ni_boat = 65536 + ni_land;
        uint32_t ep  = dpf->current_epoch;
        float c_land = (dpf->epoch[ni_land] == ep) ? dpf->g_cost[ni_land] : 1e30f;
        float c_boat = (dpf->epoch[ni_boat] == ep) ? dpf->g_cost[ni_boat] : 1e30f;
        app->clickCost = (c_land < c_boat) ? c_land : c_boat;
    } else {
        app->clickCost = 1e30f;
    }
    app->clickEstCost = brainPathfinderEstimateCost(dpf, smx, smy, dmx, dmy, in_boat);

    /* Trace the path */
    if (status == 1) {
        app->clickPathLen = brainPathfinderTracePath(dpf,
            app->clickPath_x, app->clickPath_y, 2048);
    } else {
        app->clickPathLen = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Debug overlay rendering                                             */
/* ------------------------------------------------------------------ */

/* RGBA pixel helpers */
static inline void setPixel(uint8_t *pixels, int pitch, int x, int y,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t *p = pixels + y * pitch + x * 4;
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
}

static inline void blendPixel(uint8_t *pixels, int pitch, int x, int y,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t *p = pixels + y * pitch + x * 4;
    /* Simple additive alpha: keep max alpha, blend color */
    uint8_t oldA = p[3];
    if (a > oldA) {
        p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    } else if (oldA > 0) {
        /* Blend towards new color */
        int blend = a * 255 / (oldA + a);
        p[0] = (uint8_t)(p[0] + (r - p[0]) * blend / 255);
        p[1] = (uint8_t)(p[1] + (g - p[1]) * blend / 255);
        p[2] = (uint8_t)(p[2] + (b - p[2]) * blend / 255);
        p[3] = (uint8_t)(oldA + (255 - oldA) * a / 255);
    }
}

static void updateOverlayTexture(BrainTestApp *app) {
    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (!pf) return;
    if (!vizFlag(app->regIdxInfluence) && !vizFlag(app->regIdxDanger) && !vizFlag(app->regIdxFrontLine)) return;

    /* Cache key: live ticks count up from 0; playback frames live in
     * the high half so a scrub never collides with a live tick. Without
     * this, scrubbing while the live sim is paused would re-use the
     * stale texture (sim.tick frozen) even though the playback patch-in
     * just swapped pf->danger_grid to a different historical state. */
    uint32_t cacheKey = app->playbackMode
        ? (0x80000000u | (uint32_t)app->playbackFrame)
        : serverSimGetTick(app->sim);
    /* Rebuild when the FOLLOWED bot changes (Tab) even if the tick is the
     * same: influence/danger are read from that bot's pathfinder, and the sign
     * flips with the focused team — without this the colored texture stayed on
     * the previous team while the numbers (read live) flipped. */
    if (cacheKey == app->overlayTick && app->overlayFollowBot == (int)app->followBot
        && !app->overlayDirty) return;
    app->overlayTick = cacheKey;
    app->overlayFollowBot = (int)app->followBot;
    app->overlayDirty = false;

    /* Lock the 256x256 overlay texture */
    SDL_Surface *surf = NULL;
    if (!SDL_LockTextureToSurface(app->overlayTex, NULL, &surf)) return;

    uint8_t *pixels = (uint8_t *)surf->pixels;
    int pitch = surf->pitch;

    /* Clear to transparent */
    memset(pixels, 0, 256 * pitch);

    /* Influence overlay: blue (friendly +) / red (hostile -) */
    if (vizFlag(app->regIdxInfluence)) {
        for (int y = 0; y < 256; y++) {
            for (int x = 0; x < 256; x++) {
                int16_t inf = brainPathfinderInfluenceAt(pf, x, y);
                if (inf == 0) continue;
                if (inf > 0) {
                    /* Friendly = blue, intensity proportional to value */
                    int v = inf > 100 ? 100 : inf;
                    uint8_t a = (uint8_t)(60 + v * 160 / 100);
                    blendPixel(pixels, pitch, x, y, 40, 80, 255, a);
                } else {
                    /* Hostile = red */
                    int v = -inf > 100 ? 100 : -inf;
                    uint8_t a = (uint8_t)(60 + v * 160 / 100);
                    blendPixel(pixels, pitch, x, y, 255, 40, 40, a);
                }
            }
        }
    }

    /* Danger overlay: red/orange intensity */
    if (vizFlag(app->regIdxDanger)) {
        for (int y = 0; y < 256; y++) {
            for (int x = 0; x < 256; x++) {
                float d = brainPathfinderDangerAt(pf, x, y);
                if (d <= 0.0f) continue;
                int v = (int)(d * 8.0f);
                if (v > 200) v = 200;
                uint8_t a = (uint8_t)(60 + v * 180 / 200);
                blendPixel(pixels, pitch, x, y, 255, 120, 0, a);
            }
        }
    }

    /* Front line overlay: bright yellow points */
    if (vizFlag(app->regIdxFrontLine)) {
        int flx[4096], fly[4096];
        int n = brainPathfinderFindFrontLine(pf, flx, fly, 4096);
        for (int i = 0; i < n; i++) {
            if (flx[i] >= 0 && flx[i] < 256 && fly[i] >= 0 && fly[i] < 256) {
                setPixel(pixels, pitch, flx[i], fly[i], 255, 255, 0, 220);
            }
        }
    }

    SDL_UnlockTexture(app->overlayTex);
}

/* Cache the brain's A* path for screen-space rendering */
static void updateCachedPath(BrainTestApp *app) {
    if (!vizFlag(app->regIdxPath)) return;
    /* In playback the path was already patched in from the recorded
     * frame; re-tracing the live brain's slate would clobber it. */
    if (app->playbackMode) return;
    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (!pf) return;

    /* The brain mostly navigates by Dijkstra slate lookup now —
     * `cpf.path_to` tries Dijkstra first and falls back to A* only
     * when no slate is available. Mirror that priority here so the
     * green polyline reflects what the brain is actually following.
     *
     * To trace a Dijkstra path we need the destination tile. The
     * brain's goal info carries it (`mx, my` on the active goal).
     * If goal info isn't available, fall through to the legacy A*
     * trace which uses pf->dest_x/y from the last A* search. */
    int n = 0;
    BrainGoalInfo gi;
    if (serverSimGetBotGoalInfo(app->sim, app->followBot, &gi)
        && gi.kind[0] != '\0'
        && strcmp(gi.kind, "none") != 0) {
        /* Ask the pathfinder which slate currently holds the freshest
         * KIND_NORMAL search. The slate index isn't stable — the
         * brain rotates them via DijkstraPickReuseSlate — so a
         * hardcoded `0` would silently go stale whenever the brain
         * parked NORMAL elsewhere. */
        n = brainPathfinderDijkstraTracePathByKind(pf, /* KIND_NORMAL */ 0,
                                                     gi.mx, gi.my,
                                                     app->cachedPath_x,
                                                     app->cachedPath_y, 2048);
    }
    if (n == 0) {
        n = brainPathfinderTracePath(pf, app->cachedPath_x,
                                      app->cachedPath_y, 2048);
    }
    if (n > 0) {
        app->cachedPathLen = n;
    } else {
        /* No path either way — clear the previous trace so we don't
         * keep drawing a stale polyline indefinitely. */
        app->cachedPathLen = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Render the debug overlay on top of the map                          */
/* ------------------------------------------------------------------ */

/* Convert map tile coords to screen center of that tile */
static void mapToScreen(BrainTestApp *app, int mx, int my,
                         int screenW, int screenH,
                         float *outSX, float *outSY) {
    int zf = app->zoomFactor;
    int tilePixels = 16 * zf;
    int centerMX = app->viewCenterX >> 8;
    int centerMY = app->viewCenterY >> 8;
    float scx = screenW / 2.0f;
    float scy = screenH / 2.0f;
    float mapOriginX = scx - centerMX * tilePixels
                       - (float)(app->viewCenterX & 0xFF) * tilePixels / 256.0f;
    float mapOriginY = scy - centerMY * tilePixels
                       - (float)(app->viewCenterY & 0xFF) * tilePixels / 256.0f;
    *outSX = mapOriginX + ((float)mx + 0.5f) * tilePixels;
    *outSY = mapOriginY + ((float)my + 0.5f) * tilePixels;
}

/* Draw a path as connected screen-space lines */
static void renderPathLines(BrainTestApp *app, int screenW, int screenH,
                             int *path_x, int *path_y, int pathLen,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (pathLen < 2) return;
    SDL_SetRenderDrawColor(app->renderer, r, g, b, a);
    for (int i = 0; i < pathLen - 1; i++) {
        float x1, y1, x2, y2;
        mapToScreen(app, path_x[i], path_y[i], screenW, screenH, &x1, &y1);
        mapToScreen(app, path_x[i+1], path_y[i+1], screenW, screenH, &x2, &y2);
        SDL_RenderLine(app->renderer, x1, y1, x2, y2);
    }
}

static void renderOverlay(BrainTestApp *app, int screenW, int screenH) {
    /* Update cached path data (independent of grid overlays) */
    updateCachedPath(app);

    bool hasGridOverlay = vizFlag(app->regIdxInfluence) || vizFlag(app->regIdxDanger) || vizFlag(app->regIdxFrontLine);
    /* Recorded Dijkstra path to the click (playback of a v8 session). */
    static BtRecDijClick recClick;
    bool recPath = app->clickActive && btRecordedDijClick(app, &recClick)
                   && recClick.pathLen >= 2;
    bool hasPathOverlay = (vizFlag(app->regIdxPath) && app->cachedPathLen > 0) ||
                          (app->clickActive && app->clickPathLen > 0) || recPath;

    if (!hasGridOverlay && !hasPathOverlay) return;

    /* Grid overlays (influence/danger/frontline) via texture */
    if (hasGridOverlay) {
        updateOverlayTexture(app);

        int zf = app->zoomFactor;
        int tilePixels = 16 * zf;
        int centerMX = app->viewCenterX >> 8;
        int centerMY = app->viewCenterY >> 8;
        float scx = screenW / 2.0f;
        float scy = screenH / 2.0f;
        float mapOriginX = scx - centerMX * tilePixels
                           - (float)(app->viewCenterX & 0xFF) * tilePixels / 256.0f;
        float mapOriginY = scy - centerMY * tilePixels
                           - (float)(app->viewCenterY & 0xFF) * tilePixels / 256.0f;

        SDL_FRect destRect = {
            mapOriginX, mapOriginY,
            256.0f * tilePixels, 256.0f * tilePixels
        };

        SDL_SetTextureBlendMode(app->overlayTex, SDL_BLENDMODE_BLEND);
        SDL_RenderTexture(app->renderer, app->overlayTex, NULL, &destRect);
    }

    /* Path overlays as screen-space lines */
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);

    if (vizFlag(app->regIdxPath) && app->cachedPathLen > 0) {
        renderPathLines(app, screenW, screenH,
                        app->cachedPath_x, app->cachedPath_y, app->cachedPathLen,
                        0, 255, 80, 240);
    }

    if (app->clickActive && app->clickPathLen > 0) {
        renderPathLines(app, screenW, screenH,
                        app->clickPath_x, app->clickPath_y, app->clickPathLen,
                        255, 100, 255, 220);
    }
    if (recPath) {
        /* Orange: the bot's recorded Dijkstra path, from the click back
         * toward the slate source, stopping at the recorded box edge. */
        renderPathLines(app, screenW, screenH,
                        recClick.path_x, recClick.path_y, recClick.pathLen,
                        255, 170, 0, 240);
    }
    if (app->clickActive && (app->clickPathLen > 0 || recPath)) {
        /* Click destination marker — small cross */
        float cx, cy;
        mapToScreen(app, app->clickMX, app->clickMY, screenW, screenH, &cx, &cy);
        SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 255);
        SDL_RenderLine(app->renderer, cx - 4, cy, cx + 4, cy);
        SDL_RenderLine(app->renderer, cx, cy - 4, cx, cy + 4);
    }
}

/* Build the Lua statement that mirrors the registry's state into
 * the bot's Lua globals: _BT_VIZ_<UPPER_ID> per-id booleans plus
 * _BT_VIZ_IDS = {id=idx, ...} lookup. Pushed every brain frame so
 * a freshly-spawned bot sees current state on its first think. */
static void pushVizStateToBots(ServerSim *sim, bool vizSuppressActive, int followBot) {
    char buf[16384];
    int  off = 0;
    int  n = vizRegistryCount();
    for (int i = 0; i < n; i++) {
        const VizRegistryEntry *e = vizRegistryGet(i);
        if (!e || !e->id[0]) continue;
        char up[VIZ_REG_ID_MAX];
        size_t L = strlen(e->id);
        if (L >= sizeof(up)) L = sizeof(up) - 1;
        for (size_t j = 0; j < L; j++) {
            char c = e->id[j];
            up[j] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        up[L] = '\0';
        int w = SDL_snprintf(buf + off, sizeof(buf) - off,
                              "_G._BT_VIZ_%s=%s; ",
                              up, e->is_on ? "true" : "false");
        if (w < 0 || w >= (int)(sizeof(buf) - off)) break;
        off += w;
    }
    /* IDS lookup. */
    {
        int w = SDL_snprintf(buf + off, sizeof(buf) - off,
                              "_G._BT_VIZ_IDS={");
        if (w > 0 && w < (int)(sizeof(buf) - off)) off += w;
        for (int i = 0; i < n; i++) {
            const VizRegistryEntry *e = vizRegistryGet(i);
            if (!e || !e->id[0]) continue;
            w = SDL_snprintf(buf + off, sizeof(buf) - off,
                              "%s=%d,", e->id, i);
            if (w < 0 || w >= (int)(sizeof(buf) - off)) break;
            off += w;
        }
        w = SDL_snprintf(buf + off, sizeof(buf) - off, "}; ");
        if (w > 0 && w < (int)(sizeof(buf) - off)) off += w;
    }
    /* Suppress flag. */
    {
        int w = SDL_snprintf(buf + off, sizeof(buf) - off,
                              "_G._BT_VIZ_SUPPRESS_ALL=%s; ",
                              vizSuppressActive ? "true" : "false");
        if (w > 0 && w < (int)(sizeof(buf) - off)) off += w;
    }
    if (off == 0) return;
    /* Replay-collection mode (V-window radio): per-bot _BT_VIZ_COLLECT override.
     *   0 = ON layers, followed tank only   → follow:"on",  others:"off"
     *   1 = ALL layers, viewed tank only     → follow:"all", others:"off"
     *   2 = ALL layers, ALL tanks            → every bot:"all"
     *   3 = ON layers, ALL tanks             → every bot:"on"  */
    int collectMode = vizWindowCollectMode();
    for (int i = 0; i < MAX_TANKS; i++) {
        if (!serverSimIsBot(sim, (BYTE)i)) continue;
        serverSimBotExecLua(sim, (BYTE)i, buf);
        const char *col;
        if (collectMode == 2)        col = "all";
        else if (collectMode == 3)   col = "on";
        else if (i == followBot)     col = (collectMode == 1) ? "all" : "on";
        else                         col = "off";
        char cbuf[64];
        SDL_snprintf(cbuf, sizeof(cbuf), "_G._BT_VIZ_COLLECT='%s';", col);
        serverSimBotExecLua(sim, (BYTE)i, cbuf);
    }
}

/* ── viz-recording diagnostic log ──────────────────────────────────────
 * Writes to <DEBUG_SESSION_DIR>/vizrec.log (same dir as print2_botN.log)
 * so the empty-overlay-capture gaps can be inspected after a run without
 * scraping stderr. Lazily opens on first use by reading DEBUG_SESSION_DIR
 * from a bot's Lua state. One shared file, unbuffered so lines land even
 * if the run is interrupted. Remove once the root cause is fixed. */
static FILE *g_vizrecLog     = NULL;
static bool  g_vizrecTried   = false;
static void vizrecLog(BrainTestApp *app, const char *fmt, ...) {
    if (!g_vizrecLog && !g_vizrecTried) {
        if (app && app->simValid) {
            char *dir = serverSimBotEvalLuaString(app->sim, (BYTE)app->followBot,
                            "return tostring(DEBUG_SESSION_DIR)");
            if (dir && dir[0] && SDL_strcmp(dir, "nil") != 0) {
                /* Dir resolved — this is our one and only open attempt. */
                g_vizrecTried = true;
                char path[1024];
                SDL_snprintf(path, sizeof(path), "%s/vizrec.log", dir);
                g_vizrecLog = fopen(path, "w");
                if (g_vizrecLog) {
                    setvbuf(g_vizrecLog, NULL, _IONBF, 0);
                    fprintf(g_vizrecLog, "=== viz-recording empty-capture log ===\n");
                }
            }
            /* else: bot not running yet — leave g_vizrecTried false to retry. */
            free(dir);
        }
    }
    if (!g_vizrecLog) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_vizrecLog, fmt, ap);
    va_end(ap);
}

/* Drop the oldest KEYFRAME_INTERVAL frames so the new head is still a
 * keyframe (preserves delta-chain validity for the remaining frames).
 * Adjusts every index that points into the frame array: playbackFrame,
 * playbackMapFrame, panelPoll cursor. Called from recordingCapture when
 * the configured sliding-window cap is hit. */
static void recordingEvictHead(BrainTestApp *app) {
    RecordingBuffer *rb = &app->recording;
    int drop = KEYFRAME_INTERVAL;
    if (drop > rb->count) drop = rb->count;
    if (drop <= 0) return;
    for (int i = 0; i < drop; i++) recordingFreeFrame(&rb->frames[i]);
    if (rb->count > drop) {
        memmove(&rb->frames[0], &rb->frames[drop],
                (rb->count - drop) * sizeof(RecordingFrame));
    }
    rb->count -= drop;
    /* Shift cursors. Two distinct clamps because the sentinel values
     * differ by purpose:
     *   - playbackFrame and g_panelPollFrame are real frame cursors
     *     (0..count-1). If their previous target got evicted we snap
     *     them to 0 — the oldest still-live frame.
     *   - playbackMapFrame is a CACHE VALIDITY MARKER, not a cursor.
     *     -1 means "the playback map buffer is stale; rebuild on
     *     next read". Snapping it to -1 (rather than 0) is the right
     *     call when the frame it pointed at is gone — there's no
     *     guarantee the cached map content still applies to frame 0.
     */
    app->playbackFrame -= drop;
    if (app->playbackFrame < 0) app->playbackFrame = 0;
    if (rb->playbackMapFrame >= 0) {
        rb->playbackMapFrame -= drop;
        if (rb->playbackMapFrame < 0) rb->playbackMapFrame = -1;
    }
    if (g_panelPollFrame >= 0) {
        g_panelPollFrame -= drop;
        if (g_panelPollFrame < 0) g_panelPollFrame = 0;
    }
}

/* Per-tick recording capture. Called once per game tick from the
 * main loop after botManagerTick + serverSimTick. Captures the
 * followed bot's view of the world (map, grids, brainMap), the
 * authoritative tank/shell/base/pill state from the server sim,
 * and the brain's per-panel JSON output (so playback can show
 * the same pool breakdown / queue text the user would have seen
 * at that tick). */
static void recordingCapture(BrainTestApp *app) {
    RecordingBuffer *rb = &app->recording;
    /* Sliding-window: evict oldest keyframe-aligned chunk before
     * appending. Hard ceiling stays MAX_RECORDING_FRAMES regardless. */
    if (rb->count >= g_recordingMaxFrames
        && g_recordingMaxFrames < MAX_RECORDING_FRAMES) {
        recordingEvictHead(app);
    }
    if (rb->count >= MAX_RECORDING_FRAMES) return;
    if (rb->count >= rb->capacity) {
        int newCap = rb->capacity == 0 ? 1024 : rb->capacity * 2;
        if (newCap > MAX_RECORDING_FRAMES) newCap = MAX_RECORDING_FRAMES;
        rb->frames = (RecordingFrame *)realloc(rb->frames,
                       newCap * sizeof(RecordingFrame));
        rb->capacity = newCap;
    }

    GameSim *gs = serverSimGetGameSim(app->sim);
    RecordingFrame *f = &rb->frames[rb->count];
    memset(f, 0, sizeof(*f));
    f->tick = serverSimGetTick(app->sim);

    int mapSz  = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    int gridSz = 65536;
    bool needKeyframe = !rb->hasPrev || (rb->count % KEYFRAME_INTERVAL == 0);
    f->isKeyframe = needKeyframe;

    /* ── Map terrain ── */
    const BYTE *curMap = &gs->mp->mapItem[0][0];
    if (needKeyframe) {
        f->fullMap = (BYTE *)malloc(mapSz);
        memcpy(f->fullMap, curMap, mapSz);
    } else {
        ByteDelta tmp[4096];
        int n = 0;
        for (int i = 0; i < mapSz && n < 4096; i++) {
            if (curMap[i] != rb->prevMap[i]) {
                tmp[n].offset = i;
                tmp[n].oldVal = rb->prevMap[i];
                tmp[n].newVal = curMap[i];
                n++;
            }
        }
        f->mapDeltaCount = n;
        if (n > 0) {
            f->mapDeltas = (ByteDelta *)malloc(n * sizeof(ByteDelta));
            memcpy(f->mapDeltas, tmp, n * sizeof(ByteDelta));
        }
    }
    memcpy(rb->prevMap, curMap, mapSz);

    /* ── Pathfinder grids (followed bot) ── */
    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (pf) {
        if (needKeyframe) {
            f->fullDanger = (uint16_t *)malloc(gridSz * sizeof(uint16_t));
            memcpy(f->fullDanger, pf->danger_grid, gridSz * sizeof(uint16_t));
            f->fullInfluence = (int16_t *)malloc(gridSz * sizeof(int16_t));
            memcpy(f->fullInfluence, pf->influence_grid, gridSz * sizeof(int16_t));
            f->fullOverlay = (uint16_t *)malloc(gridSz * sizeof(uint16_t));
            memcpy(f->fullOverlay, pf->overlay_grid, gridSz * sizeof(uint16_t));
        } else {
            GridDelta tmp[4096];
            int n;
            n = 0;
            for (int i = 0; i < gridSz && n < 4096; i++) {
                if (pf->danger_grid[i] != rb->prevDanger[i]) {
                    tmp[n].offset = i;
                    tmp[n].oldVal = (int16_t)rb->prevDanger[i];
                    tmp[n].newVal = (int16_t)pf->danger_grid[i];
                    n++;
                }
            }
            f->dangerDeltaCount = n;
            if (n > 0) {
                f->dangerDeltas = (GridDelta *)malloc(n * sizeof(GridDelta));
                memcpy(f->dangerDeltas, tmp, n * sizeof(GridDelta));
            }
            n = 0;
            for (int i = 0; i < gridSz && n < 4096; i++) {
                if (pf->influence_grid[i] != rb->prevInfluence[i]) {
                    tmp[n].offset = i;
                    tmp[n].oldVal = rb->prevInfluence[i];
                    tmp[n].newVal = pf->influence_grid[i];
                    n++;
                }
            }
            f->influenceDeltaCount = n;
            if (n > 0) {
                f->influenceDeltas = (GridDelta *)malloc(n * sizeof(GridDelta));
                memcpy(f->influenceDeltas, tmp, n * sizeof(GridDelta));
            }
            n = 0;
            for (int i = 0; i < gridSz && n < 4096; i++) {
                if (pf->overlay_grid[i] != rb->prevOverlay[i]) {
                    tmp[n].offset = i;
                    tmp[n].oldVal = (int16_t)rb->prevOverlay[i];
                    tmp[n].newVal = (int16_t)pf->overlay_grid[i];
                    n++;
                }
            }
            f->overlayDeltaCount = n;
            if (n > 0) {
                f->overlayDeltas = (GridDelta *)malloc(n * sizeof(GridDelta));
                memcpy(f->overlayDeltas, tmp, n * sizeof(GridDelta));
            }
        }
        memcpy(rb->prevDanger,    pf->danger_grid,    gridSz * sizeof(uint16_t));
        memcpy(rb->prevInfluence, pf->influence_grid, gridSz * sizeof(int16_t));
        memcpy(rb->prevOverlay,   pf->overlay_grid,   gridSz * sizeof(uint16_t));
    }

    /* ── brainMap (fog of war) for followed bot. The pathfinder's
     *    `map` field already points at the bot's brainMap (see
     *    brainPathfinderSetMap), so we read it through there
     *    instead of needing botManagerGetClientSim. ── */
    if (pf && pf->map) {
        const BYTE *bm = pf->map;
        if (needKeyframe) {
            f->fullBrainMap = (BYTE *)malloc(mapSz);
            memcpy(f->fullBrainMap, bm, mapSz);
        } else {
            ByteDelta tmp[4096];
            int n = 0;
            for (int i = 0; i < mapSz && n < 4096; i++) {
                if (bm[i] != rb->prevBrainMap[i]) {
                    tmp[n].offset = i;
                    tmp[n].oldVal = rb->prevBrainMap[i];
                    tmp[n].newVal = bm[i];
                    n++;
                }
            }
            f->brainMapDeltaCount = n;
            if (n > 0) {
                f->brainMapDeltas = (ByteDelta *)malloc(n * sizeof(ByteDelta));
                memcpy(f->brainMapDeltas, tmp, n * sizeof(ByteDelta));
            }
        }
        memcpy(rb->prevBrainMap, bm, mapSz);
    }
    rb->hasPrev = true;

    /* ── Tanks / shells / explosions via the existing snapshot path ── */
    SnapshotHeader hdr;
    GameEvent      evtBuf[MAX_SNAPSHOT_EVENTS];
    BaseSnapshot   dummyB[1];
    PillSnapshot   dummyP[1];
    TkExplosionSnapshot dummyTkExp[1];
    /* Recording is god-view: capture every tank/shell regardless of how
     * far they are from followBot. Without this, tanks that drift outside
     * followBot's snapshot viewport vanish from playback. */
    serverSimBuildSnapshot(app->sim, app->followBot, &hdr,
                           f->tanks, MAX_TANKS,
                           f->snapShells, MAX_SNAPSHOT_SHELLS,
                           dummyTkExp, 0,
                           dummyB, 0,
                           dummyP, 0,
                           evtBuf, MAX_SNAPSHOT_EVENTS,
                           true);
    f->tankCount  = hdr.tankCount;
    f->shellCount = hdr.shellCount;

    /* ── Bases / pills (read directly from the server sim) ── */
    f->baseCount = gs->bs->numBases;
    if (f->baseCount > MAX_SNAPSHOT_BASES) f->baseCount = MAX_SNAPSHOT_BASES;
    for (int i = 0; i < f->baseCount; i++) {
        f->snapBases[i].owner  = gs->bs->item[i].owner;
        f->snapBases[i].armour = gs->bs->item[i].armour;
        f->snapBases[i].shells = gs->bs->item[i].shells;
        f->snapBases[i].mines  = gs->bs->item[i].mines;
    }
    f->pillCount = gs->pb->numPills;
    if (f->pillCount > MAX_SNAPSHOT_PILLS) f->pillCount = MAX_SNAPSHOT_PILLS;
    for (int i = 0; i < f->pillCount; i++) {
        f->snapPills[i].x      = gs->pb->item[i].x;
        f->snapPills[i].y      = gs->pb->item[i].y;
        f->snapPills[i].owner  = gs->pb->item[i].owner;
        f->snapPills[i].armour = gs->pb->item[i].armour;
        f->snapPills[i].speed  = gs->pb->item[i].speed;
        f->snapPills[i].inTank = gs->pb->item[i].inTank ? 1 : 0;
    }

    /* ── Per-player alliance bitmaps ── the playback pre-render patch
     * writes f->allie[] over gs->plyrs->item[].allie, so a frame that
     * never captured them (this was ONLY filled by the .btr loader)
     * zeroes every alliance during scrubbing and all allied tanks
     * render red (20260704_071939 t=3501: 2v2 playback showed all 3
     * other tanks as enemies). Capture live values at record time. */
    if (gs->plyrs) {
        for (int i = 0; i < MAX_TANKS; i++) {
            f->allie[i] = (uint32_t)gs->plyrs->item[i].allie;
        }
    }
    /* ── Pills and bases on the map ── the same masks the .btr carries,
     * so a live recording hides a removed item the way a loaded one does. */
    f->pillsOnMap = 0;
    for (int i = 0; i < gs->pb->numPills && i < 32; i++) {
        if (gs->pb->active[i]) f->pillsOnMap |= (uint32_t)1u << i;
    }
    f->basesOnMap = 0;
    for (int i = 0; i < gs->bs->numBases && i < 32; i++) {
        if (gs->bs->active[i]) f->basesOnMap |= (uint32_t)1u << i;
    }

    /* ── Camera + brain perf for HUD ── */
    f->viewCenterX = app->viewCenterX;
    f->viewCenterY = app->viewCenterY;
    f->thinkMs     = (float)serverSimGetBotLastThinkMs(app->sim, app->followBot);

    /* ── Goal info (drives scrubber goal-change tick markers) ── */
    if (serverSimGetBotGoalInfo(app->sim, app->followBot, &f->goalInfo)) {
        f->goalInfoValid = true;
    }

    /* ── Per-bot overlay command snapshots ── copy each active
     * bot's current OverlayCmdBuffer so Tab switching during
     * playback still shows that bot's overlays for the scrubbed
     * tick (not whatever they emitted most recently live).
     *
     * INHERIT-ON-EMPTY: a completed Brain.think always leaves count>0
     * (it emits hud_version right after overlay_clear), and a think that
     * doesn't run leaves the buffer persisted from last tick — so LIVE
     * always shows the last-good overlays for every bot. A captured
     * count==0 therefore means we sampled the buffer mid-emit (the brain
     * cleared but hadn't refilled yet — a capture-vs-bot-worker-thread
     * race) or a partial emit. Without handling it, that single frame
     * records NOTHING and playback shows a blank tank for the whole
     * stretch the race recurs — the "viz vanishes for a few seconds in
     * rewind but is fine live" symptom. Mirror live behaviour: if this
     * tick's buffer is empty, inherit the previous frame's snapshot for
     * that bot so the overlays persist across the gap. */
    RecordingFrame *prevF = (rb->count > 0) ? &rb->frames[rb->count - 1] : NULL;
    int emptyBots = 0, emptyInherited = 0, activeBots = 0;
    for (BYTE oi = 0; oi < MAX_TANKS; oi++) {
        if (!serverSimIsBot(app->sim, oi)) continue;
        activeBots++;
        OverlayCmdBuffer *ovl = serverSimGetBotOverlayCmds(app->sim, oi);
        if (ovl && ovl->count > 0) {
            f->botOverlayCmdCount[oi] = ovl->count;
            f->botOverlayCmds[oi] = (OverlayCmd *)malloc(
                ovl->count * sizeof(OverlayCmd));
            memcpy(f->botOverlayCmds[oi], ovl->cmds,
                   ovl->count * sizeof(OverlayCmd));
        } else {
            emptyBots++;
            if (prevF && prevF->botOverlayCmds[oi]
                && prevF->botOverlayCmdCount[oi] > 0) {
                /* Inherit the previous frame's overlays for this bot. */
                int n = prevF->botOverlayCmdCount[oi];
                f->botOverlayCmdCount[oi] = n;
                f->botOverlayCmds[oi] = (OverlayCmd *)malloc(n * sizeof(OverlayCmd));
                memcpy(f->botOverlayCmds[oi], prevF->botOverlayCmds[oi],
                       n * sizeof(OverlayCmd));
                emptyInherited++;
                if (oi == (BYTE)app->followBot) f->_vizInheritedFollow = 1;
            }
        }
    }
    /* Diagnostic → <DEBUG_SESSION_DIR>/vizrec.log. Two views:
     *   1. Per-frame line whenever ANY bot's overlay buffer was empty this
     *      tick (how widespread the empty-capture is — a thread race would
     *      hit a random subset each frame).
     *   2. Edge-triggered followed-bot gap start/end with length, since the
     *      followed bot is what actually blanks on screen during rewind. */
    if (emptyBots > 0) {
        vizrecLog(app, "t=%u EMPTY bots=%d/%d inherited=%d follow=%d%s\n",
                  (unsigned)f->tick, emptyBots, activeBots, emptyInherited,
                  (int)app->followBot, f->_vizInheritedFollow ? " [FOLLOW EMPTY]" : "");
    }
    {
        static int s_wasInherit = 0;
        static unsigned s_gapStartTick = 0;
        static int s_gapLen = 0;
        int nowInherit = f->_vizInheritedFollow;
        if (nowInherit && !s_wasInherit) {
            s_gapStartTick = (unsigned)f->tick;
            s_gapLen = 1;
            vizrecLog(app, "t=%u FOLLOW(%d) gap START\n",
                      s_gapStartTick, (int)app->followBot);
        } else if (nowInherit) {
            s_gapLen++;
        } else if (s_wasInherit) {
            vizrecLog(app, "t=%u FOLLOW gap END (lasted %d frames, from t=%u)\n",
                      (unsigned)f->tick, s_gapLen, s_gapStartTick);
        }
        s_wasInherit = nowInherit;
    }

    /* ── A* / Dijkstra path (the key-4 green polyline) ── trace
     * from the followed bot's NORMAL Dijkstra slate to its current
     * goal. Mirrors updateCachedPath()'s logic, but writing into
     * the frame's pathX/pathY/pathLen instead of the live cache. */
    if (pf && f->goalInfoValid
        && f->goalInfo.kind[0] != '\0'
        && strcmp(f->goalInfo.kind, "none") != 0) {
        int slate = brainPathfinderDijkstraFindBest(pf, /* KIND_NORMAL */ 0);
        if (slate >= 0) {
            int tx[2048], ty[2048];
            int n = brainPathfinderDijkstraTracePath(pf, slate,
                f->goalInfo.mx, f->goalInfo.my, tx, ty, 2048);
            if (n > 0) {
                f->pathLen = n;
                f->pathX = (int *)malloc(n * sizeof(int));
                f->pathY = (int *)malloc(n * sizeof(int));
                memcpy(f->pathX, tx, n * sizeof(int));
                memcpy(f->pathY, ty, n * sizeof(int));
            }
        }
    }

    /* ── Per-panel JSON capture ── one poll per registered panel
     * for every bot. Pays the brain-eval cost for all panels so
     * playback for any bot remains valid even after switching. */
    int totalN = panelRegistryCount();
    for (int pi = 0; pi < totalN && pi < PANEL_REG_MAX; pi++) {
        const PanelRegistryEntry *e = panelRegistryGet(pi);
        if (!e || !e->lua_expr[0]) continue;
        /* The pool panel records the brain's cheap raw capture (rendered at
         * view time, see panelRecordedJson); a brain without one gives its
         * JSON. Other panels record their own expression. */
        const char *expr = e->lua_expr;
        if (strstr(expr, "get_pool_breakdown_json"))
            expr = "return (brain.get_pool_breakdown_raw"
                   " or brain.get_pool_breakdown_json)()";
        f->recordedPanels[pi] =
            serverSimBotEvalLuaString(app->sim, e->bot_owner, expr);
    }

    /* ── Shot-sim POI poll snapshots ── eval every POI owned by the
     * followed bot and stash the result so playback can re-show the
     * same buttons. Same one-poll-per-tick cost the live panel pays. */
    int npoi = shotSimPoiCount();
    if (npoi > SHOTSIM_POI_REG_MAX) npoi = SHOTSIM_POI_REG_MAX;
    f->shotSimPoiCount = (uint8_t)npoi;
    for (int pi = 0; pi < npoi; pi++) {
        int wx = 0, wy = 0;
        f->shotSimPois[pi].ok = shotSimPoiPollLive(pi, app, &wx, &wy);
        f->shotSimPois[pi].wx = wx;
        f->shotSimPois[pi].wy = wy;
    }

    /* ── viz_detail registry snapshot ── shallow memcpy of the
     * per-tick entries so the inspector dialog can scrub backwards
     * to any frame and see the brain's clickable map primitives +
     * body text from THAT frame. The brain rebuilds the live
     * registry next tick; this snapshot is the only record after
     * that. Strings are inline (fixed-size arrays inside the
     * struct), so a single malloc + memcpy captures everything. */
    {
        int vdc = vizDetailCount();
        if (vdc > 0) {
            f->vizDetails = (VizDetailEntry *)malloc(vdc * sizeof(VizDetailEntry));
            if (f->vizDetails) {
                for (int i = 0; i < vdc; i++) {
                    const VizDetailEntry *src = vizDetailGet(i);
                    if (src) f->vizDetails[i] = *src;
                }
                f->vizDetailCount = vdc;
            } else {
                f->vizDetailCount = 0;
            }
        } else {
            f->vizDetails = NULL;
            f->vizDetailCount = 0;
        }
    }

    /* pill_contrib snapshot — gated on --record-pcontrib. Even with
     * per-pill refcount sharing, long runs accumulate enough distinct
     * entries to dominate the recording buffer; default off to keep
     * memory bounded. When disabled, leave pillContribPtrs[b] = NULL
     * (memset of the frame at the top of recordingCapture already
     * zeroed them) — playback's snapshot patch-in will see counts=0
     * everywhere and the shift-2 overlay just renders nothing. */
    if (g_recordPcontribEnabled) {
        RecordingFrame *prev = (rb->count > 0) ? &rb->frames[rb->count - 1] : NULL;
        for (int b = 0; b < PILLCONTRIB_MAX_BOTS; b++) {
            int pcc = pillContribCount(b);
            if (pcc <= 0) {
                f->pillContribPtrs[b]   = NULL;
                f->pillContribCounts[b] = 0;
                continue;
            }
            const PillContribEntry **arr =
                (const PillContribEntry **)malloc(pcc * sizeof(PillContribEntry *));
            if (!arr) {
                f->pillContribPtrs[b]   = NULL;
                f->pillContribCounts[b] = 0;
                continue;
            }
            f->pillContribPtrs[b]   = arr;
            f->pillContribCounts[b] = pcc;

            const PillContribEntry **prev_arr = prev ? prev->pillContribPtrs[b] : NULL;
            int prev_n = prev ? prev->pillContribCounts[b] : 0;

            for (int i = 0; i < pcc; i++) {
                const PillContribEntry *src = pillContribGet(b, i);
                if (!src) { arr[i] = NULL; continue; }

                /* Try to share: same pill_id + byte-identical content
                 * as some entry in the previous frame's pcontrib for
                 * this bot. Inner loop is bounded by PILLCONTRIB_MAX_PILLS
                 * (16) and the memcmp is ~2 KB on hit, so worst case is
                 * ~32 KB/bot/tick — negligible vs the malloc savings. */
                const PillContribEntry *shared = NULL;
                if (prev_arr) {
                    for (int j = 0; j < prev_n; j++) {
                        const PillContribEntry *pe = prev_arr[j];
                        if (pe && pe->pill_id == src->pill_id
                            && memcmp(pe, src, sizeof(*pe)) == 0) {
                            shared = pe;
                            break;
                        }
                    }
                }

                if (shared) {
                    pcontrib_cell_of(shared)->refcount++;
                    arr[i] = shared;
                } else {
                    PillContribCell *c =
                        (PillContribCell *)malloc(sizeof(PillContribCell));
                    if (!c) { arr[i] = NULL; continue; }
                    c->refcount = 1;
                    c->entry    = *src;
                    arr[i]      = &c->entry;
                }
            }
        }
    }

    /* Strategic placement heatmap — only poll Lua when [8] is on so
     * recordings don't pay the brain query cost on every tick. */
    if (vizFlag(app->regIdxStratPlace) && serverSimIsBot(app->sim, app->followBot)) {
        f->stratPlaceText = serverSimBotEvalLuaString(app->sim, app->followBot,
            "return brain.get_strategic_place_heatmap()");
    } else {
        f->stratPlaceText = NULL;
    }

    rb->count++;
}

/* ------------------------------------------------------------------ */
/* Brain overlay rendering — walks each bot's OverlayCmdBuffer and
 * draws the commands the brain emitted via the overlay_* Lua API.
 * Each command is filtered by its viz_idx against the runtime
 * viz registry: if the row is off (or X-key suppress is on and the
 * row isn't hud_resources), the command is skipped.
 *
 * Coordinate system: brain command x/y are in TILE units (1.0 =
 * 256 wu = 16 game pixels). We convert to screen pixels via the
 * same camera math the map renderer uses.
 * ------------------------------------------------------------------ */

static void mapTileToScreen(BrainTestApp *app, float tx, float ty,
                            int screenW, int screenH,
                            float *out_sx, float *out_sy) {
    /* Quantize to game-pixel precision to match the sprite renderer
     * (mapview.c does `q->x >> 4`). Both camera AND per-object
     * positions are floored to whole game pixels, then scaled by
     * zoom — so overlays step in whole game pixels alongside sprites
     * with no sub-pixel drift between them as the camera scrolls.
     *
     * The integer-floored half-viewport `(screenW/(2*zf))*zf` is the
     * other half of the trick: at zoom 3 with screenW=1000 it equals
     * 996, not 1000 — using `screenW/2.0f` here would produce a
     * delta that varies with zoom and makes overlays jump around
     * sprites as zoom changes. */
    int zf       = app->zoomFactor;
    int centerPX = (int)app->viewCenterX >> 4;     /* wu → game-pixel */
    int centerPY = (int)app->viewCenterY >> 4;
    int scx      = (screenW / (2 * zf)) * zf;
    int scy      = (screenH / (2 * zf)) * zf;
    int pixelX   = (int)floorf(tx * 16.0f);
    int pixelY   = (int)floorf(ty * 16.0f);
    *out_sx = (float)scx + (float)(pixelX - centerPX) * (float)zf;
    *out_sy = (float)scy + (float)(pixelY - centerPY) * (float)zf;
}

/* Sub-game-pixel variant — no floor on the per-object pixel coords.
 * Camera + half-viewport are still snapped to whole game pixels (so
 * the camera doesn't jitter as it scrolls), but the overlay's own
 * position keeps its 1/256-tile precision. Use for annotations that
 * mark a precise WU-level position (shell hit dot, etc.) where the
 * 1-game-pixel quantization in the standard path is visible. */
static void mapTileToScreenPrecise(BrainTestApp *app, float tx, float ty,
                                    int screenW, int screenH,
                                    float *out_sx, float *out_sy) {
    int   zf       = app->zoomFactor;
    int   centerPX = (int)app->viewCenterX >> 4;
    int   centerPY = (int)app->viewCenterY >> 4;
    int   scx      = (screenW / (2 * zf)) * zf;
    int   scy      = (screenH / (2 * zf)) * zf;
    float pixelX   = tx * 16.0f;
    float pixelY   = ty * 16.0f;
    *out_sx = (float)scx + (pixelX - (float)centerPX) * (float)zf;
    *out_sy = (float)scy + (pixelY - (float)centerPY) * (float)zf;
}

/* ====================================================================== */
/* HUD overlay layout — drag-to-reposition.                               */
/*                                                                        */
/* Press 'L' to unlock: each HUD text overlay gets a border and can be    */
/* dragged with the left mouse button. Press 'L' again to lock & save;    */
/* Shift+L resets to defaults. Overrides are OFFSETS from the brain's      */
/* default (x,y) — so multi-line overlays move together and a cleared      */
/* offset falls back to the default. Keyed by viz id NAME and persisted to */
/* hud_layout.txt, reloaded each run. Purely a BrainTest debug-UX feature. */
/* ====================================================================== */
#define HUD_MAX_VIZ   256
/* OverlayCmd.viz_idx is a uint8_t, so it indexes the tables below without a
 * bound check. Assert the table still spans the whole range: shrink it and
 * the unchecked indexing becomes an overrun, which this catches at build
 * time rather than at run time. */
BOLO_STATIC_ASSERT(HUD_MAX_VIZ == 256, hud_viz_tables_span_uint8);
#define HUD_MAX_RECT  128
static const char *HUD_LAYOUT_PATH = "hud_layout.txt";
static bool  g_hudEdit = false;
static struct { bool set; float dx, dy; } g_hudOff[HUD_MAX_VIZ];
static struct { int viz_idx; float x, y, w, h; } g_hudRect[HUD_MAX_RECT];
static int   g_hudRectN = 0;
static bool  g_hudLabeled[HUD_MAX_VIZ];   /* per-frame: name drawn once per id */
static int   g_hudDrag  = -1;   /* viz_idx currently being dragged, -1 = none */
static float g_hudDragMX0, g_hudDragMY0, g_hudDragDX0, g_hudDragDY0;
static bool  g_hudLoaded = false;

static void hudLayoutSave(void) {
    SDL_IOStream *io = SDL_IOFromFile(HUD_LAYOUT_PATH, "w");
    if (!io) return;
    for (int i = 0; i < HUD_MAX_VIZ; i++) {
        if (!g_hudOff[i].set) continue;
        const VizRegistryEntry *e = vizRegistryGet(i);
        if (!e || e->id[0] == '\0') continue;
        char line[128];
        int n = SDL_snprintf(line, sizeof(line), "%s %.0f %.0f\n",
                             e->id, (double)g_hudOff[i].dx, (double)g_hudOff[i].dy);
        if (n > 0) SDL_WriteIO(io, line, (size_t)n);
    }
    SDL_CloseIO(io);
}

static void hudLayoutLoad(void) {
    g_hudLoaded = true;
    size_t sz = 0;
    void *data = SDL_LoadFile(HUD_LAYOUT_PATH, &sz);
    if (!data) return;
    char *p = (char *)data, *end = p + sz;
    while (p < end) {
        char *nl = p;
        while (nl < end && *nl != '\n') nl++;
        if (nl < end) *nl = '\0';
        char name[VIZ_REG_ID_MAX]; float dx = 0, dy = 0;
        if (SDL_sscanf(p, "%63s %f %f", name, &dx, &dy) == 3) {
            int idx = vizRegistryFind(name);
            if (idx >= 0 && idx < HUD_MAX_VIZ) {
                g_hudOff[idx].set = true;
                g_hudOff[idx].dx  = dx;
                g_hudOff[idx].dy  = dy;
            }
        }
        p = nl + 1;
    }
    SDL_free(data);
}

static void renderBrainOverlay(BrainTestApp *app, int screenW, int screenH) {
    /* Load the saved layout once the viz registry is populated (the brain
     * registers its ids on the first think). Reset the per-frame rect list
     * used for drag hit-testing. */
    if (!g_hudLoaded && vizRegistryCount() > 0) hudLayoutLoad();
    g_hudRectN = 0;
    if (g_hudEdit) SDL_memset(g_hudLabeled, 0, sizeof(g_hudLabeled));

    /* Source the overlay commands. In playback, read the SCRUBBED frame's
     * recorded snapshot DIRECTLY — not the live bot buffer. The live buffer
     * (serverSimGetBotOverlayCmds) is NULL whenever the live sim's bot is
     * momentarily inactive/respawning, which blanked the followed bot's
     * overlays in replay even though the bot was alive at the scrubbed tick
     * and the frame holds its commands. (The playback block also pointer-swaps
     * the live buffer to the recorded cmds, but that swap is skipped when the
     * live buffer is NULL for the same reason — so reading the frame here is
     * the real fix and makes the swap moot for the followed bot.) */
    const OverlayCmd *cmds = NULL;
    int count = 0;
    if (app->playbackMode
        && app->playbackFrame >= 0
        && app->playbackFrame < app->recording.count) {
        const RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
        if (g_loadedSession) {
            /* Loaded-session frames hold PACKED overlay bytes (28..156 B/record),
             * NOT OverlayCmd structs. Indexing them as cmds[i] strides ~160 B per
             * record and walks off the packed buffer -> EXCEPTION_ACCESS_VIOLATION
             * once enough records are present (busy frame). Decode this frame
             * first, exactly like the playback patch-in path (g_loadedSession
             * branch near serverSimGetBotOverlayCmds swap). */
            count = decodeLoadedOverlays((BYTE)app->followBot,
                        (const uint8_t *)pf_->botOverlayCmds[app->followBot],
                        pf_->botOverlayCmdCount[app->followBot]);
            cmds  = g_ovlScratch[app->followBot];
        } else {
            cmds  = pf_->botOverlayCmds[app->followBot];
            count = pf_->botOverlayCmdCount[app->followBot];
        }
    } else {
        OverlayCmdBuffer *buf = serverSimGetBotOverlayCmds(app->sim, app->followBot);
        if (buf) { cmds = buf->cmds; count = buf->count; }
    }

    /* DIAG (deduped per frame, capped) → vizrec.log: spell out which viz
     * LAYERS the followed bot has at the viewed frame, split into render-ON
     * vs present-but-toggled-OFF, and report the viewing MODE. Fires in
     * playback AND when paused/stepped in live, so whatever state produces
     * "no visualizers" gets captured. Distinguishes: a sparse/empty buffer
     * (capture or live-NULL), vs many layers under OFF (a viewing-toggle). */
    {
        bool pb = app->playbackMode && app->playbackFrame >= 0
                  && app->playbackFrame < app->recording.count;
        bool live_null = (!pb) && (serverSimGetBotOverlayCmds(app->sim,
                                       app->followBot) == NULL);
        static int s_diagLines = 0;
        if ((pb || app->paused) && s_diagLines < 500) {
        static unsigned s_t = 0xFFFFFFFFu; static int s_b = -1, s_c = -1, s_pb = -1;
        unsigned tk = pb ? app->recording.frames[app->playbackFrame].tick
                         : serverSimGetTick(app->sim);
        if (tk != s_t || app->followBot != s_b || count != s_c || (pb?1:0) != s_pb) {
            s_t = tk; s_b = app->followBot; s_c = count; s_pb = pb ? 1 : 0;
            s_diagLines++;
            /* Collect DISTINCT layer ids present in the buffer (viz_idx is a
             * byte, so a 256-slot seen map dedups cheaply). */
            static unsigned char seen[256];
            memset(seen, 0, sizeof(seen));
            char on_list[900]; char off_list[900];
            int on_n = 0, off_n = 0, on_layers = 0, off_layers = 0, none_cmds = 0;
            on_list[0] = '\0'; off_list[0] = '\0';
            for (int i = 0; i < count && cmds; i++) {
                uint8_t vi = cmds[i].viz_idx;
                if (vi == OVERLAY_VIZ_IDX_NONE) { none_cmds++; continue; }
                if (seen[vi]) continue;
                seen[vi] = 1;
                const VizRegistryEntry *e = vizRegistryGet(vi);
                const char *id = (e && e->id[0]) ? e->id : "?";
                bool drawn = (!e) || e->is_on;
                if (drawn) {
                    on_layers++;
                    int w = SDL_snprintf(on_list + on_n, sizeof(on_list) - on_n,
                                         "%s%s", on_n ? "," : "", id);
                    if (w > 0 && on_n + w < (int)sizeof(on_list)) on_n += w;
                } else {
                    off_layers++;
                    int w = SDL_snprintf(off_list + off_n, sizeof(off_list) - off_n,
                                         "%s%s", off_n ? "," : "", id);
                    if (w > 0 && off_n + w < (int)sizeof(off_list)) off_n += w;
                }
            }
            vizrecLog(app,
                "RENDER %s%s focusing on bot %d, tick %u (hud %u), %d cmds, collect=%d%s\n"
                "  rendering %d layers ON: %s\n"
                "  present but toggled OFF (%d): %s\n"
                "  unregistered cmds: %d\n",
                pb ? "PLAYBACK" : "LIVE",
                app->paused ? "(paused)" : "",
                app->followBot, tk, tk / 2, count, vizWindowCollectMode(),
                live_null ? "  [LIVE BUFFER NULL — bot inactive/not-running]" : "",
                on_layers, on_n ? on_list : "(none)",
                off_layers, off_n ? off_list : "(none)",
                none_cmds);
        }  /* dedup */
        }  /* gate: playback || paused */
    }      /* diag block */

    if (!cmds || count == 0) return;

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);

    for (int i = 0; i < count; i++) {
        const OverlayCmd *cmd = &cmds[i];

        /* viz_idx filter — skip if the matching row is off, or if
         * the X-key suppress flag is set (hud_resources stays on
         * because the user always wants the resource counters).
         * OVERLAY_VIZ_IDX_NONE means unregistered viz — skip in
         * production mode, draw unconditionally in debug mode. */
        if (cmd->viz_idx == OVERLAY_VIZ_IDX_NONE) {
            if (optProduction || app->vizSuppressActive) continue;
        } else {
            const VizRegistryEntry *e = vizRegistryGet(cmd->viz_idx);
            if (e) {
                if (app->vizSuppressActive
                    && strcmp(e->id, "hud_resources") != 0) continue;
                if (!e->is_on) continue;
            }
        }

        SDL_SetRenderDrawColor(app->renderer, cmd->r, cmd->g, cmd->b, cmd->a);

        switch (cmd->type) {
        case OVERLAY_CMD_LINE: {
            float sx1, sy1, sx2, sy2;
            mapTileToScreen(app, cmd->x1, cmd->y1, screenW, screenH, &sx1, &sy1);
            mapTileToScreen(app, cmd->x2, cmd->y2, screenW, screenH, &sx2, &sy2);
            SDL_RenderLine(app->renderer, sx1, sy1, sx2, sy2);
            break;
        }
        case OVERLAY_CMD_RECT:
        case OVERLAY_CMD_RECT_FILL:
        case OVERLAY_CMD_RECT_FILL_SUBPIXEL: {
            float sx1, sy1, sx2, sy2;
            if (cmd->type == OVERLAY_CMD_RECT_FILL_SUBPIXEL) {
                mapTileToScreenPrecise(app, cmd->x1, cmd->y1, screenW, screenH, &sx1, &sy1);
                mapTileToScreenPrecise(app, cmd->x2, cmd->y2, screenW, screenH, &sx2, &sy2);
            } else {
                mapTileToScreen(app, cmd->x1, cmd->y1, screenW, screenH, &sx1, &sy1);
                mapTileToScreen(app, cmd->x2, cmd->y2, screenW, screenH, &sx2, &sy2);
            }
            SDL_FRect r = { sx1, sy1, sx2 - sx1, sy2 - sy1 };
            if (cmd->type == OVERLAY_CMD_RECT) {
                SDL_RenderRect(app->renderer, &r);
            } else {
                SDL_RenderFillRect(app->renderer, &r);
            }
            break;
        }
        case OVERLAY_CMD_CIRCLE:
        case OVERLAY_CMD_CIRCLE_SUBPIXEL:
        case OVERLAY_CMD_CIRCLE_FILL: {
            float cx, cy;
            if (cmd->type == OVERLAY_CMD_CIRCLE_SUBPIXEL) {
                mapTileToScreenPrecise(app, cmd->x1, cmd->y1, screenW, screenH, &cx, &cy);
            } else {
                mapTileToScreen(app, cmd->x1, cmd->y1, screenW, screenH, &cx, &cy);
            }
            float sr = cmd->radius * 16.0f * app->zoomFactor;
            int seg = (int)(sr * 2.0f);
            if (seg < 12) seg = 12;
            if (cmd->type == OVERLAY_CMD_CIRCLE_FILL) {
                /* Filled disc: triangle fan (center + perimeter ring). */
                SDL_FColor fc = { cmd->r / 255.0f, cmd->g / 255.0f,
                                  cmd->b / 255.0f, cmd->a / 255.0f };
                int nverts = seg + 2;          /* center + seg+1 ring verts */
                SDL_Vertex *v = (SDL_Vertex *)SDL_malloc(sizeof(SDL_Vertex) * (size_t)nverts);
                if (v) {
                    v[0].position.x = cx; v[0].position.y = cy;
                    v[0].color = fc; v[0].tex_coord.x = 0; v[0].tex_coord.y = 0;
                    for (int s = 0; s <= seg; s++) {
                        float ang = (float)s / seg * 2.0f * 3.14159265f;
                        v[s + 1].position.x = cx + cosf(ang) * sr;
                        v[s + 1].position.y = cy + sinf(ang) * sr;
                        v[s + 1].color = fc;
                        v[s + 1].tex_coord.x = 0; v[s + 1].tex_coord.y = 0;
                    }
                    int nidx = seg * 3;
                    int *idx = (int *)SDL_malloc(sizeof(int) * (size_t)nidx);
                    if (idx) {
                        for (int s = 0; s < seg; s++) {
                            idx[s * 3 + 0] = 0;
                            idx[s * 3 + 1] = s + 1;
                            idx[s * 3 + 2] = s + 2;
                        }
                        SDL_RenderGeometry(app->renderer, NULL, v, nverts, idx, nidx);
                        SDL_free(idx);
                    }
                    SDL_free(v);
                }
            } else {
                for (int s = 0; s < seg; s++) {
                    float a0 = (float)s / seg * 2.0f * 3.14159265f;
                    float a1 = (float)(s + 1) / seg * 2.0f * 3.14159265f;
                    SDL_RenderLine(app->renderer,
                        cx + cosf(a0) * sr, cy + sinf(a0) * sr,
                        cx + cosf(a1) * sr, cy + sinf(a1) * sr);
                }
            }
            break;
        }
        case OVERLAY_CMD_TEXT: {
            float sx, sy;
            mapTileToScreen(app, cmd->x1, cmd->y1, screenW, screenH, &sx, &sy);
            float scale = (cmd->radius > 0 ? cmd->radius : 1.2f)
                          * ((float)app->zoomFactor / 2.0f);
            int tlen = (int)strlen(cmd->text);
            float tw = tlen * 8.0f * scale;
            float th = 8.0f * scale;
            switch (cmd->anchor) {
            case OVERLAY_ANCHOR_TOPRIGHT:    sx -= tw; break;
            case OVERLAY_ANCHOR_BOTTOMLEFT:  sy -= th; break;
            case OVERLAY_ANCHOR_BOTTOMRIGHT: sx -= tw; sy -= th; break;
            case OVERLAY_ANCHOR_CENTER:      sx -= tw * 0.5f; sy -= th * 0.5f; break;
            }
            SDL_SetRenderScale(app->renderer, scale, scale);
            SDL_RenderDebugText(app->renderer, sx / scale, sy / scale, cmd->text);
            SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
            break;
        }
        case OVERLAY_CMD_HUD_TEXT: {
            /* HUD text — coordinates are pixel offsets from the
             * chosen corner. */
            float sx = cmd->x1, sy = cmd->y1;
            int tlen = (int)strlen(cmd->text);
            float scale = 1.5f;
            float tw = tlen * 8.0f * scale;
            float th = 8.0f * scale;
            switch (cmd->anchor) {
            case OVERLAY_ANCHOR_TOPRIGHT:    sx = (float)screenW - sx - tw; break;
            case OVERLAY_ANCHOR_BOTTOMLEFT:  sy = (float)screenH - sy - th; break;
            case OVERLAY_ANCHOR_BOTTOMRIGHT: sx = (float)screenW - sx - tw;
                                              sy = (float)screenH - sy - th; break;
            }
            /* Apply the persisted drag offset for this overlay (per viz id). */
            if (cmd->viz_idx != OVERLAY_VIZ_IDX_NONE
                && g_hudOff[cmd->viz_idx].set) {
                sx += g_hudOff[cmd->viz_idx].dx;
                sy += g_hudOff[cmd->viz_idx].dy;
            }
            SDL_SetRenderScale(app->renderer, scale, scale);
            SDL_RenderDebugText(app->renderer, sx / scale, sy / scale, cmd->text);
            SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
            /* Record this line's rect for drag hit-testing, and (in edit mode)
             * outline it. Skip unregistered overlays — they can't be saved. */
            if (cmd->viz_idx != OVERLAY_VIZ_IDX_NONE && g_hudRectN < HUD_MAX_RECT) {
                g_hudRect[g_hudRectN].viz_idx = cmd->viz_idx;
                g_hudRect[g_hudRectN].x = sx;  g_hudRect[g_hudRectN].y = sy;
                g_hudRect[g_hudRectN].w = tw;  g_hudRect[g_hudRectN].h = th;
                g_hudRectN++;
                if (g_hudEdit) {
                    SDL_FRect br = { sx - 2.0f, sy - 2.0f, tw + 4.0f, th + 4.0f };
                    SDL_SetRenderDrawColor(app->renderer, 0, 220, 255,
                        (g_hudDrag == cmd->viz_idx) ? 255 : 110);
                    SDL_RenderRect(app->renderer, &br);
                    /* Label the overlay with its viz id at the top-right
                     * corner — once per id (on its first/top line). */
                    if (!g_hudLabeled[cmd->viz_idx]) {
                        const VizRegistryEntry *ve = vizRegistryGet(cmd->viz_idx);
                        if (ve && ve->id[0] != '\0') {
                            g_hudLabeled[cmd->viz_idx] = true;
                            float ls = 1.0f;   /* smaller than the 1.5x overlay text */
                            float lw = (float)strlen(ve->id) * 8.0f * ls;
                            SDL_SetRenderScale(app->renderer, ls, ls);
                            SDL_SetRenderDrawColor(app->renderer, 0, 220, 255, 235);
                            SDL_RenderDebugText(app->renderer,
                                (sx + tw - lw) / ls, (sy - 11.0f) / ls, ve->id);
                            SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
                        }
                    }
                }
            }
            break;
        }
        case OVERLAY_CMD_HUD_RECT:
        case OVERLAY_CMD_HUD_RECT_FILL: {
            /* HUD-space rect — same pixel-offset/anchor scheme as HUD_TEXT.
             * x1/y1 = offset from the corner, x2/y2 = width/height. */
            float sx = cmd->x1, sy = cmd->y1;
            float w = cmd->x2, h = cmd->y2;
            switch (cmd->anchor) {
            case OVERLAY_ANCHOR_TOPRIGHT:    sx = (float)screenW - sx - w; break;
            case OVERLAY_ANCHOR_BOTTOMLEFT:  sy = (float)screenH - sy - h; break;
            case OVERLAY_ANCHOR_BOTTOMRIGHT: sx = (float)screenW - sx - w;
                                              sy = (float)screenH - sy - h; break;
            }
            /* Same per-viz drag offset as the text rows, so bg/border track. */
            if (cmd->viz_idx != OVERLAY_VIZ_IDX_NONE
                && g_hudOff[cmd->viz_idx].set) {
                sx += g_hudOff[cmd->viz_idx].dx;
                sy += g_hudOff[cmd->viz_idx].dy;
            }
            SDL_FRect rr = { sx, sy, w, h };
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(app->renderer, cmd->r, cmd->g, cmd->b, cmd->a);
            if (cmd->type == OVERLAY_CMD_HUD_RECT_FILL) {
                SDL_RenderFillRect(app->renderer, &rr);
            } else {
                SDL_RenderRect(app->renderer, &rr);
            }
            break;
        }
        case OVERLAY_CMD_CLEAR:
            /* No-op here; the brain calls overlay_clear() at the
             * top of think() to wipe its OWN buffer, not ours. */
            break;
        }
    }

    /* HUD-edit banner: shown while unlocked so it's obvious the overlays are
     * draggable and how to lock/reset. */
    if (g_hudEdit) {
        float bs = 1.5f;
        SDL_SetRenderScale(app->renderer, bs, bs);
        SDL_SetRenderDrawColor(app->renderer, 0, 220, 255, 255);
        SDL_RenderDebugText(app->renderer, (screenW * 0.5f - 230.0f) / bs, 4.0f / bs,
            "HUD EDIT: drag overlays  |  L = lock & save  |  Shift+R = reset");
        SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
    }
}

/* ------------------------------------------------------------------ */
/* HUD text rendering                                                  */
/* ------------------------------------------------------------------ */

/* Helper: draw a line of debug text at 2x scale */
static float drawHudLine(SDL_Renderer *r, float x, float y, float scale,
                          uint8_t cr, uint8_t cg, uint8_t cb, const char *text) {
    SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
    SDL_SetRenderScale(r, scale, scale);
    SDL_RenderDebugText(r, x / scale, y / scale, text);
    SDL_SetRenderScale(r, 1.0f, 1.0f);
    return y + 8.0f * scale + 2.0f;
}

static void renderHUD(BrainTestApp *app, int screenW, int screenH) {
    char line[256];

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);

    /* Tick counter — show brain tick (sim.tick/2) to match JSONL
     * log, plus the followed bot's most recent think wall time so
     * the user has the headline perf number at a glance without
     * needing the V dialog. The Lua bar below adds replan/phase/goal.
     *
     * In playback mode, show the SCRUBBED frame's tick (and the
     * think time the brain spent on that frame) so the HUD reflects
     * what's actually rendered, not where the live sim has advanced
     * to in the background. */
    uint32_t hudTick = serverSimGetTick(app->sim) / 2;
    double   thinkMs = serverSimGetBotLastThinkMs(app->sim, app->followBot);
    if (app->playbackMode
        && app->playbackFrame >= 0
        && app->playbackFrame < app->recording.count) {
        const RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
        hudTick = pf_->tick / 2;
        thinkMs = (double)pf_->thinkMs;
    }
    /* Game time since the ORIGINAL game started. Recorded ticks are the
     * engine's own tick count (100 per second, 6000 per game-minute), and
     * a later block or split part keeps them, so a small part still shows
     * where it sits in the whole game. */
    uint32_t gameSecs = (hudTick * 2u) / BRAINREC_TICKS_PER_SEC;
    SDL_snprintf(line, sizeof(line),
                 "Game %u:%02u:%02u  Tick: %u  think: %.2fms  Bot: %d",
                 gameSecs / 3600u, (gameSecs / 60u) % 60u, gameSecs % 60u,
                 hudTick, thinkMs, app->followBot);
    float tickScale = 2.0f;
    float tickW = (float)strlen(line) * 8.0f * tickScale;
    float tickH = 8.0f * tickScale + 8.0f;
    SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 180);
    SDL_FRect tickBg = { 0, 0, tickW + 12.0f, tickH };
    SDL_RenderFillRect(app->renderer, &tickBg);
    SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 255);
    SDL_SetRenderScale(app->renderer, tickScale, tickScale);
    SDL_RenderDebugText(app->renderer, 4.0f / tickScale, 4.0f / tickScale, line);
    SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);

    /* CPU-use graph (top-right) — last CPU_HIST_BARS think-times
     * for the followed bot. Color codes: green<5ms, yellow<10ms,
     * orange<20ms, red≥20ms. The 20ms line corresponds to the
     * 50Hz tick budget (TICK_INTERVAL_MS); bars hitting it mean
     * the brain is consuming the entire frame.
     *
     * Source switches in playback mode: instead of the live ring
     * buffer (frozen at whatever live tick was reached when the
     * user entered playback) we source from the recording's per-
     * frame thinkMs, ending at the displayed playback frame. The
     * graph thus slides left as the user scrubs back, so the
     * rightmost bar always corresponds to the current displayed
     * tick. */
    {
        float histBuf[CPU_HIST_BARS];
        int   histN = 0;
        if (app->playbackMode
            && app->playbackFrame >= 0
            && app->playbackFrame < app->recording.count) {
            int end_ = app->playbackFrame;          /* inclusive */
            int start = end_ - (CPU_HIST_BARS - 1);
            if (start < 0) start = 0;
            for (int i = start; i <= end_; i++) {
                histBuf[histN++] = app->recording.frames[i].thinkMs;
            }
        } else if (app->cpuHistCount > 0) {
            int tail = (app->cpuHistCount < CPU_HIST_BARS)
                ? 0
                : app->cpuHistHead;
            for (int i = 0; i < app->cpuHistCount; i++) {
                histBuf[histN++] = app->cpuHist[(tail + i) % CPU_HIST_BARS];
            }
        }

        if (histN > 0) {
            float graphH = 40.0f;
            float barW   = 1.7f;   /* Andrew Dec 8 2026: 15% narrower (was 2.0) */
            float maxMs  = 20.0f;
            float graphW = histN * barW;
            float gx = ((float)screenW - graphW) / 2.0f;
            float gy = 4.0f;

            SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 180);
            SDL_FRect gbg = { gx - 2, gy - 2, graphW + 4, graphH + 14 };
            SDL_RenderFillRect(app->renderer, &gbg);

            for (int i = 0; i < histN; i++) {
                float ms = histBuf[i];
                float h = ms / maxMs * graphH;
                if (h > graphH) h = graphH;
                if (h < 1.0f)   h = 1.0f;

                Uint8 r, g, b;
                if      (ms <  5.0f) { r =  40; g = 200; b =  40; }
                else if (ms < 10.0f) { r = 255; g = 230; b =  40; }
                else if (ms < 20.0f) { r = 255; g = 140; b =  30; }
                else                 { r = 255; g =  50; b =  40; }
                SDL_SetRenderDrawColor(app->renderer, r, g, b, 220);
                SDL_FRect bar = { gx + i * barW, gy + graphH - h,
                                  1.0f, h };
                SDL_RenderFillRect(app->renderer, &bar);
            }

            /* 20ms budget line. */
            float budgetY = gy + graphH - (20.0f / maxMs * graphH);
            SDL_SetRenderDrawColor(app->renderer, 255, 60, 60, 180);
            SDL_RenderLine(app->renderer, gx, budgetY,
                           gx + graphW, budgetY);

            SDL_SetRenderDrawColor(app->renderer, 180, 180, 180, 200);
            SDL_RenderDebugText(app->renderer, gx, gy + graphH + 2, "0");
            SDL_SetRenderDrawColor(app->renderer, 255, 60, 60, 200);
            SDL_RenderDebugText(app->renderer,
                                gx + graphW + 4, budgetY - 4, "20ms");
        }
    }

    /* The top-right goal/cost/candidate panel that used to live
     * here has been removed — the brain emits richer equivalents
     * (hud_goal, hud_replan, hud_goal_candidates, hud_attack_status,
     * etc.) via the overlay_hud_text Lua API, which renderBrainOverlay
     * draws and the V dialog gates per-id. Keeping a duplicate native
     * panel here would mean two-source-of-truth and more code to
     * decouple from any specific brain. */

    /* Click-cost panel (bottom-right). Shows the most-recent map
     * click's tile coords, A* path cost (or estimate fallback),
     * heuristic estimate, and live Dijkstra cost from the followed
     * bot's KIND_NORMAL slate. In playback the Dijkstra value reads
     * "N/A" — slates aren't recorded per frame, so a live lookup
     * would reflect the current sim, not the scrubbed tick.
     * computeClickPath already uses the playback tank position when
     * scrubbing, so A* / est track history correctly. */
    if (app->clickActive) {
        char l1[200], l2[160], l3[160], l4[96];
        const char *dijStr;
        char dijBuf[96];
        l3[0] = '\0';
        l4[0] = '\0';
        /* The recorded danger at the clicked tile (playback, v8 session). */
        if (app->playbackMode) {
            const BrainRecDijBotBox *db = btRecordedDijBot(app);
            uint16_t dv = 0;
            if (db && brainRecDijDangerAt(db, app->clickMX, app->clickMY, &dv)) {
                SDL_snprintf(l4, sizeof(l4), "recorded danger: %u", (unsigned)dv);
            } else if (db) {
                SDL_snprintf(l4, sizeof(l4), "recorded danger: not recorded (outside box)");
            }
        }
        static BtRecDijClick rc;
        if (app->playbackMode && btRecordedDijClick(app, &rc)) {
            /* The bot's recorded slate at the scrubbed frame. */
            if (rc.slate < 0) {
                dijStr = "no slate recorded";
            } else if (!rc.inBox) {
                SDL_snprintf(dijBuf, sizeof(dijBuf),
                             "not recorded (outside box) (slate %d kind %d)",
                             rc.slate, rc.kind);
                dijStr = dijBuf;
            } else if (rc.cost >= BRAINREC_DIJ_INF_LIMIT) {
                SDL_snprintf(dijBuf, sizeof(dijBuf), "unreached (slate %d kind %d)",
                             rc.slate, rc.kind);
                dijStr = dijBuf;
            } else {
                SDL_snprintf(dijBuf, sizeof(dijBuf), "%.0f%s (slate %d kind %d, recorded)",
                             (double)rc.cost, rc.layer ? " boat" : "", rc.slate, rc.kind);
                dijStr = dijBuf;
                const char *why =
                    rc.pathEnd == BRAINREC_DIJ_TRACE_SOURCE   ? "reaches the slate source" :
                    rc.pathEnd == BRAINREC_DIJ_TRACE_LEFT_BOX ? "path leaves recorded box" :
                    rc.pathEnd == BRAINREC_DIJ_TRACE_MISSING  ? "stops: next node not recorded" :
                                                                "stops: too long";
                SDL_snprintf(l3, sizeof(l3), "recorded dij path (orange): %d tiles, %s",
                             rc.pathLen, why);
            }
        } else if (app->playbackMode) {
            dijStr = "N/A (playback)";
        } else {
            /* Read the same slate the "7" overlay shows (cycled via
             * Shift+7) so the panel agrees with the heatmap pixel
             * under the cursor. The slate's g_cost array is
             * initialized to COST_INF for unreached nodes. */
            BrainPathfinder *pfDij = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
            const DijkstraSlate *s = pfDij
                ? brainPathfinderDijkstraGetSlate(pfDij, app->dijViewSlate)
                : NULL;
            float dij = 1e30f;
            if (s && s->g_cost) {
                int ni_base = app->clickMY * 256 + app->clickMX;
                float c_land = s->g_cost[ni_base];
                float c_boat = s->g_cost[65536 + ni_base];
                dij = (c_land < c_boat) ? c_land : c_boat;
            }
            if (dij >= 1e29f) {
                dijStr = "unreached";
            } else {
                SDL_snprintf(dijBuf, sizeof(dijBuf),
                             "%.0f (slate %d)", (double)dij, app->dijViewSlate);
                dijStr = dijBuf;
            }
        }
        char astarBuf[32];
        const char *astarStr;
        if (app->clickCost >= 1e29f) {
            astarStr = "unreached";
        } else {
            SDL_snprintf(astarBuf, sizeof(astarBuf), "%.0f", (double)app->clickCost);
            astarStr = astarBuf;
        }
        /* In playback the A* runs on the live pathfinder grids, not the
         * recorded ones: say so, so it is not taken for the bot's path. */
        SDL_snprintf(l1, sizeof(l1),
            "Click (%d,%d)  %s=%s  est=%.0f  dij=%s",
            app->clickMX, app->clickMY,
            app->playbackMode ? "A* (live map)" : "A*",
            astarStr, (double)app->clickEstCost, dijStr);
        SDL_snprintf(l2, sizeof(l2),
            "(A* / est use the followed tank's%s position)",
            app->playbackMode ? " playback" : " live");
        float cs = 1.5f;
        int   nLines = 2 + (l3[0] ? 1 : 0) + (l4[0] ? 1 : 0);
        float cw1 = (float)strlen(l1) * 8.0f * cs + 8.0f;
        float cw2 = (float)strlen(l2) * 8.0f * cs + 8.0f;
        float cw3 = (float)strlen(l3) * 8.0f * cs + 8.0f;
        float cw4 = (float)strlen(l4) * 8.0f * cs + 8.0f;
        float cw  = cw1 > cw2 ? cw1 : cw2;
        if (cw3 > cw) cw = cw3;
        if (cw4 > cw) cw = cw4;
        float ch  = (8.0f * cs + 2.0f) * nLines + 6.0f;
        float cx  = (float)screenW - cw - 4.0f;
        /* +80 px up so the playback slider doesn't cover the panel. */
        float cy  = (float)screenH - ch - 4.0f - CONTROL_BAR_HEIGHT - 80.0f;
        SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 160);
        SDL_FRect cbg = { cx, cy, cw, ch };
        SDL_RenderFillRect(app->renderer, &cbg);
        drawHudLine(app->renderer, cx + 4.0f, cy + 3.0f, cs, 255, 100, 255, l1);
        drawHudLine(app->renderer, cx + 4.0f, cy + 3.0f + 8.0f * cs + 2.0f,
                    cs, 180, 180, 100, l2);
        if (l3[0]) {
            drawHudLine(app->renderer, cx + 4.0f, cy + 3.0f + (8.0f * cs + 2.0f) * 2,
                        cs, 255, 170, 0, l3);
        }
        if (l4[0]) {
            drawHudLine(app->renderer, cx + 4.0f,
                        cy + 3.0f + (8.0f * cs + 2.0f) * (l3[0] ? 3 : 2),
                        cs, 255, 140, 0, l4);
        }
    }

    /* ── Hover coords (just above the control bar): tile (sub-tile
     * decimal), game pixel (16 wu = 1 px), and raw wu (1/256 tile).
     * Sits above the control bar so it doesn't overlap the scrubber
     * even at low window heights. */
    if (app->hoverValid) {
        float hs = 1.5f;
        float tileX = app->hoverWX / 256.0f;
        float tileY = app->hoverWY / 256.0f;
        float gpxX  = app->hoverWX / 16.0f;
        float gpxY  = app->hoverWY / 16.0f;
        SDL_snprintf(line, sizeof(line),
                     "tile (%.4f,%.4f)  gpx (%.2f,%.2f)  wu (%d,%d)",
                     tileX, tileY, gpxX, gpxY,
                     app->hoverWX, app->hoverWY);
        float hw = (float)strlen(line) * 8.0f * hs + 8.0f;
        float hh = 8.0f * hs + 6.0f;
        float hx = ((float)screenW - hw) / 2.0f;
        float hy = (float)screenH - hh - 4.0f - CONTROL_BAR_HEIGHT;
        SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 140);
        SDL_FRect hbg = { hx, hy, hw, hh };
        SDL_RenderFillRect(app->renderer, &hbg);
        drawHudLine(app->renderer, hx + 4.0f, hy + 3.0f, hs, 200, 200, 200, line);
    }

    /* Overlay legend at bottom-left (toggle with H) */
    if (app->showHUD && (vizFlag(app->regIdxInfluence) || vizFlag(app->regIdxDanger) || vizFlag(app->regIdxFrontLine)
        || vizFlag(app->regIdxPath) || app->clickActive)) {
        float legScale = 2.0f;
        float legH = 8.0f * legScale + 8.0f;
        float legY = (float)screenH - legH;

        char legend[256] = "";
        if (vizFlag(app->regIdxInfluence)) strcat(legend, "Blue=friendly Red=hostile  ");
        if (vizFlag(app->regIdxDanger))    strcat(legend, "Orange=danger  ");
        if (vizFlag(app->regIdxFrontLine)) strcat(legend, "Yellow=frontline  ");
        if (vizFlag(app->regIdxPath))      strcat(legend, "Green=path  ");
        if (app->clickActive)   strcat(legend, "Magenta=click  ");

        float legW = (float)strlen(legend) * 8.0f * legScale + 12.0f;
        SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 160);
        SDL_FRect legendBg = { 0, legY, legW, legH };
        SDL_RenderFillRect(app->renderer, &legendBg);

        SDL_SetRenderDrawColor(app->renderer, 200, 200, 200, 255);
        SDL_SetRenderScale(app->renderer, legScale, legScale);
        SDL_RenderDebugText(app->renderer, 4.0f / legScale, (legY + 4.0f) / legScale, legend);
        SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
    }
}

/* ------------------------------------------------------------------ */
/* Tick and render                                                     */
/* ------------------------------------------------------------------ */

/* Tick is split into two phases (ported from optimize-perf branch):
 *   appTickBrain — pushes viz state, runs brain.think (which writes
 *                   the overlay buffer), updates goal-info cache.
 *   appTickSim   — advances the sim two ticks (game + keys), updates
 *                   the camera, syncs debug pathfinder.
 *
 * The main loop runs sim → brain → render so the rendered sprites
 * AND the overlay buffer reflect the same post-sim state. Without the
 * split, render saw the post-sim sprite positions but the overlays
 * were against the previous tick's state — visible as the orange
 * shell-hit dot trailing the actual shell sprite by one tick. */

static void appTickBrain(BrainTestApp *app) {
    if (!app->simValid || app->numBots == 0) return;

    serverSimGetGameSim(app->sim)->isInMenu = isInMenu;

    pushVizStateToBots(app->sim, app->vizSuppressActive || optProduction, (int)app->followBot);

    /* Clear the viz_detail registry ONCE before any bot's think runs.
     * The registry is global, so if each bot called overlay_detail_clear
     * itself the last bot to think would wipe earlier bots' entries —
     * recordingCapture would then snapshot 0 entries even though the
     * followed bot emitted plenty. Clearing here gives every bot's
     * Brain.think a fresh registry that all bots accumulate into; the
     * recording capture below catches the union after botManagerTick. */
    vizDetailRegistryClear();
    /* Clear pillcontrib for every bot once per tick. Each bot's
     * Brain.think then appends to its own slot range — no race. */
    pillContribClearAll();

    /* Push the "do we need pillcontrib export this tick" flag to every
     * bot.  Brain skips the per-pill add_all loop when false, saving a
     * non-trivial chunk of think_ms on debug runs that aren't actually
     * looking at the shift-2 overlay or recording pcontrib snapshots. */
    {
        bool need_pc = (app->pillContribSel > 0) || g_recordPcontribEnabled;
        char line[64];
        SDL_snprintf(line, sizeof(line),
                     "_G._BT_PCONTRIB_NEEDED=%s",
                     need_pc ? "true" : "false");
        for (BYTE i = 0; i < MAX_TANKS; i++) {
            if (serverSimIsBot(app->sim, i)) {
                serverSimBotExecLua(app->sim, i, line);
            }
        }
    }

    /* Push "is the ShotSim panel open" so the brain forces the full Lua
     * shield-scan path (which populates _shield_scan.candidates) only while
     * that panel is actually up — its Shield-candidate POIs read those. */
    {
        char line[48];
        SDL_snprintf(line, sizeof(line), "_G._BT_SHOTSIM_OPEN=%s",
                     shotSimPanelIsVisible() ? "true" : "false");
        for (BYTE i = 0; i < MAX_TANKS; i++) {
            if (serverSimIsBot(app->sim, i)) {
                serverSimBotExecLua(app->sim, i, line);
            }
        }
    }

    serverSimBotTick(app->sim, optAI);
    {
        double ms = serverSimGetBotLastThinkMs(app->sim, app->followBot);
        app->cpuHist[app->cpuHistHead] = (float)ms;
        app->cpuHistHead = (app->cpuHistHead + 1) % CPU_HIST_BARS;
        if (app->cpuHistCount < CPU_HIST_BARS) app->cpuHistCount++;
    }

    /* Update goal-info cache for the scrubber's goal-change ticks
     * and per-frame replan markers. */
    app->goalInfoValid =
        serverSimGetBotGoalInfo(app->sim, app->followBot, &app->goalInfo);
}

/* [ALLY-AUDIT] Durable sink for the alliance audit. The watchdog lines
 * (below) and players.c's WB_LOG mutation lines historically went only to
 * the launch console — a windowed run loses them entirely (braintest never
 * calls wb_log_init, so SDL logs have no file). Tee both into
 * <sessionDir>/ally_audit.log so a repro is analyzable after the fact. */
static FILE *g_allyAuditFile = NULL;

static void allyAuditLine(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", line);
    if (g_allyAuditFile) {
        fprintf(g_allyAuditFile, "%s\n", line);
        fflush(g_allyAuditFile);
    }
}

/* SDL log tee: forward everything to stderr (what the default output did)
 * and mirror [ALLY-AUDIT] lines from players.c into the audit file. */
static void allyAuditSdlLogTee(void *userdata, int category,
                               SDL_LogPriority priority, const char *message) {
    (void)userdata; (void)category; (void)priority;
    fprintf(stderr, "%s\n", message);
    if (g_allyAuditFile && strstr(message, "[ALLY-AUDIT]") != NULL) {
        fprintf(g_allyAuditFile, "%s\n", message);
        fflush(g_allyAuditFile);
    }
}

static void allyAuditOpen(const char *sessionDir) {
    char path[FILENAME_MAX + 32];
    if (sessionDir && sessionDir[0]) {
        SDL_snprintf(path, sizeof(path), "%s/ally_audit.log", sessionDir);
    } else {
        SDL_snprintf(path, sizeof(path), "ally_audit.log");
    }
    g_allyAuditFile = fopen(path, "w");
    SDL_SetLogOutputFunction(allyAuditSdlLogTee, NULL);
}

/* [ALLY-AUDIT] Debug watchdog for the allies-rendered-as-enemies bug.
 * The tank sprite colour in the live view comes solely from the SERVER
 * players object: playersScreenAllience(followBot, i) checks bit i of
 * item[followBot].allie plus item[i].inUse (not-in-use renders as enemy
 * too). Diff that state every sim tick and log any change with the tick
 * number. Correlate a hit here with a [ALLY-AUDIT] mutation line from
 * players.c — a matrix change with NO matching mutation line means a
 * stray memory write clobbered the row. */
static void allianceMatrixAudit(BrainTestApp *app) {
    static uint32_t prevAllie[MAX_TANKS];
    static uint16_t prevInUse;
    static bool     havePrev = false;
    uint32_t cur[MAX_TANKS];
    uint16_t inUseBits = 0;
    GameSim *gs = serverSimGetGameSim(app->sim);
    if (!gs || !gs->plyrs) return;
    for (int i = 0; i < MAX_TANKS; i++) {
        cur[i] = (uint32_t)gs->plyrs->item[i].allie;
        if (gs->plyrs->item[i].inUse) inUseBits |= (uint16_t)(1u << i);
    }
    if (!havePrev) {
        havePrev = true;
        memcpy(prevAllie, cur, sizeof(prevAllie));
        prevInUse = inUseBits;
        allyAuditLine("[ALLY-AUDIT] baseline tick=%u plrs=%p inUse=0x%04X",
                      (unsigned)serverSimGetTick(app->sim), (void *)gs->plyrs,
                      (unsigned)inUseBits);
        for (int i = 0; i < MAX_TANKS; i++) {
            if (cur[i]) allyAuditLine("[ALLY-AUDIT]   row %d allie=0x%04X",
                                      i, (unsigned)cur[i]);
        }
        return;
    }
    if (inUseBits != prevInUse) {
        allyAuditLine("[ALLY-AUDIT] tick=%u inUse 0x%04X -> 0x%04X",
                      (unsigned)serverSimGetTick(app->sim),
                      (unsigned)prevInUse, (unsigned)inUseBits);
        prevInUse = inUseBits;
    }
    for (int i = 0; i < MAX_TANKS; i++) {
        if (cur[i] != prevAllie[i]) {
            allyAuditLine("[ALLY-AUDIT] tick=%u row %d allie 0x%04X -> 0x%04X (followBot=%d)",
                          (unsigned)serverSimGetTick(app->sim), i,
                          (unsigned)prevAllie[i], (unsigned)cur[i], (int)app->followBot);
            prevAllie[i] = cur[i];
        }
    }

    /* ── CLIENT-side matrices ────────────────────────────────────────
     * The tank sprite colour comes from the FOLLOWED BOT'S ClientSim
     * players object (client_render → screenTanksPrepare →
     * playersMakeScreenTanks reads item[count].allie of cs->sim.plyrs),
     * NOT the server matrix audited above. 20260704_005544 proved the
     * server matrix perfect while allies still rendered red — so the
     * divergence must be client-side. Baseline + diff every bot's
     * client matrix; a client row that never receives its alliance
     * bits (missed CTRL_ALLIANCE_RESET?) shows up as an all-zero
     * baseline here. */
    {
        static uint32_t prevClient[MAX_TANKS][MAX_TANKS];
        static bool     haveClientPrev = false;
        for (int b = 0; b < MAX_TANKS; b++) {
            bool logged_hdr = false;
            for (int i = 0; i < MAX_TANKS; i++) {
                uint32_t v = botManagerGetClientAllieRow(app->sim, (BYTE)b, (BYTE)i);
                if (!haveClientPrev) {
                    if (v) {
                        if (!logged_hdr) {
                            allyAuditLine("[ALLY-AUDIT] client p%d baseline:", b);
                            logged_hdr = true;
                        }
                        allyAuditLine("[ALLY-AUDIT]   client p%d row %d allie=0x%04X",
                                      b, i, (unsigned)v);
                    }
                } else if (v != prevClient[b][i]) {
                    allyAuditLine("[ALLY-AUDIT] tick=%u client p%d row %d allie 0x%04X -> 0x%04X",
                                  (unsigned)serverSimGetTick(app->sim), b, i,
                                  (unsigned)prevClient[b][i], (unsigned)v);
                }
                prevClient[b][i] = v;
            }
        }
        if (!haveClientPrev) {
            /* An entirely-zero client matrix is the smoking gun for the
             * red-allies bug — call it out explicitly so it can't be
             * missed among the baselines. */
            for (int b = 0; b < MAX_TANKS; b++) {
                bool any = false;
                for (int i = 0; i < MAX_TANKS; i++) {
                    if (botManagerGetClientAllieRow(app->sim, (BYTE)b, (BYTE)i)) { any = true; break; }
                }
                if (!any && b < app->numBots) {
                    allyAuditLine("[ALLY-AUDIT] client p%d matrix ALL-ZERO — renderer will draw every tank evil for this follow view", b);
                }
            }
            haveClientPrev = true;
        }
    }
}

static void appTickSim(BrainTestApp *app) {
    if (!app->simValid || app->numBots == 0) return;

    /* serverSimTick internally runs the keys + game half-steps that
     * make up one 20ms frame. */
    serverSimTick(app->sim);

    allianceMatrixAudit(app);

    if (!app->freeCamera && app->followBot < MAX_TANKS) {
        WORLD wx, wy;
        if (serverSimGetTankState(app->sim, app->followBot, &wx, &wy)) {
            app->viewCenterX = app->viewCenterX + ((int)wx - (int)app->viewCenterX) / 4;
            app->viewCenterY = app->viewCenterY + ((int)wy - (int)app->viewCenterY) / 4;
        }
    }

    syncDebugPathfinder(app);
}

/* Convenience for callers that want a full tick in one shot
 * (frame-step '.' past end-of-recording). Order matters: sim →
 * brain → capture so the captured frame holds the sim state at
 * tick N AND the overlay buffer the brain just produced from
 * that same state. Capturing between sim and brain would store
 * the previous tick's overlays and replay them one frame stale. */
static void appTick(BrainTestApp *app) {
    appTickSim(app);
    appTickBrain(app);
    recordingCapture(app);
}

static void refreshGoalInfo(BrainTestApp *app) {
    app->goalInfoValid = serverSimGetBotGoalInfo(app->sim, app->followBot, &app->goalInfo);

    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (pf && app->goalInfoValid && app->goalInfo.mx > 0) {
        WORLD twx, twy;
        bool hasTank = serverSimGetTankState(app->sim, app->followBot, &twx, &twy);
        /* Always compute the estimate (this is what the brain uses for ranking) */
        if (hasTank) {
            app->targetEstCost = brainPathfinderEstimateCost(pf,
                twx >> 8, twy >> 8,
                app->goalInfo.mx, app->goalInfo.my,
                pf->in_boat);
        }
        if (pf->status == 1 &&
            pf->dest_x == app->goalInfo.mx && pf->dest_y == app->goalInfo.my) {
            app->targetCost = pf->g_cost[app->goalInfo.my * 256 + app->goalInfo.mx];
        } else if (hasTank) {
            app->targetCost = app->targetEstCost;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Control bar (timeline scrubber strip at bottom of window)            */
/* ------------------------------------------------------------------ */

/* Geometry for every clickable element in the control bar. Computed
 * once so the renderer and the mouse handler agree on hit boxes
 * exactly. Layout:
 *
 *   [<] [Nms] [>]   <track ─────────────────>   [>] [>>] [X]   N/M
 *   ^^^         ^                            ^                  ^
 *   speed      speed                       transport       frame
 *   slower     faster                                      counter
 *
 * x ranges are inclusive on the left, exclusive on the right. */
typedef struct {
    int barY;
    float speedSlowerL, speedSlowerR;     /* [<] */
    float speedLabelL,  speedLabelR;
    float speedFasterL, speedFasterR;     /* [>] */
    float trackL, trackR, trackY;         /* scrubber */
    float thumbW;
    float playL, playR;                   /* [>] play replay */
    float jumpLiveL, jumpLiveR;           /* [>>] jump to live */
    float dropFwdL, dropFwdR;             /* [X] drop forward */
    float frameCounterX;
} ControlBarLayout;

static void controlBarLayout(BrainTestApp *app, int screenW, int screenH,
                              ControlBarLayout *out) {
    out->barY = screenH - CONTROL_BAR_HEIGHT;

    float sx = 8.0f;
    out->speedSlowerL = sx;            sx += 28.0f; out->speedSlowerR = sx;
    /* Speed label width depends on current value. */
    char speedStr[32];
    SDL_snprintf(speedStr, sizeof(speedStr),
                 "%dms", SPEED_PRESETS[app->speedIndex]);
    float labelW = (float)strlen(speedStr) * 8.0f;
    out->speedLabelL  = sx;            sx += labelW + 8.0f; out->speedLabelR = sx;
    out->speedFasterL = sx;            sx += 28.0f; out->speedFasterR = sx;
    sx += 8.0f; /* gap before scrubber */

    /* Frame counter text width (right-aligned). */
    char frameStr[32];
    int displayFrame = app->playbackMode ? app->playbackFrame + 1
                                          : app->recording.count;
    SDL_snprintf(frameStr, sizeof(frameStr), "%d / %d",
                 displayFrame, app->recording.count);
    float frameW = (float)strlen(frameStr) * 8.0f;

    float rightX = (float)screenW;
    out->frameCounterX = rightX - frameW - 8.0f;
    rightX = out->frameCounterX - 4.0f;
    out->dropFwdR  = rightX;     rightX -= 28.0f; out->dropFwdL  = rightX;
    rightX -= 4.0f;
    out->jumpLiveR = rightX;     rightX -= 36.0f; out->jumpLiveL = rightX;
    rightX -= 4.0f;
    out->playR     = rightX;     rightX -= 28.0f; out->playL     = rightX;
    rightX -= 8.0f;

    out->trackL = sx;
    out->trackR = rightX;
    out->trackY = out->barY + CONTROL_BAR_HEIGHT * 0.5f;
    out->thumbW = 8.0f;
}

/* Back-compat shim for the existing scrubberGeometry callers. */
static void scrubberGeometry(BrainTestApp *app, int screenW, int screenH,
                              float *trackL, float *trackR, float *trackY,
                              float *thumbW) {
    ControlBarLayout L;
    controlBarLayout(app, screenW, screenH, &L);
    *trackL = L.trackL; *trackR = L.trackR;
    *trackY = L.trackY; *thumbW = L.thumbW;
}

static void renderControlBar(BrainTestApp *app, int screenW, int screenH) {
    ControlBarLayout L;
    controlBarLayout(app, screenW, screenH, &L);

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(app->renderer, 20, 20, 30, 220);
    SDL_FRect bg = { 0, (float)L.barY, (float)screenW, CONTROL_BAR_HEIGHT };
    SDL_RenderFillRect(app->renderer, &bg);

    float textY = (float)L.barY + 12.0f;

    /* ── Speed control ── */
    SDL_SetRenderDrawColor(app->renderer, 180, 180, 200, 255);
    SDL_RenderDebugText(app->renderer, L.speedSlowerL + 6, textY, "[<]");
    char speedStr[32];
    SDL_snprintf(speedStr, sizeof(speedStr),
                 "%dms", SPEED_PRESETS[app->speedIndex]);
    SDL_SetRenderDrawColor(app->renderer, 255, 255, 100, 255);
    /* Center the label inside its allocated slot (slot has 8px of
     * extra padding so the text gets 4px on each side). */
    float labelTextX = L.speedLabelL
        + ((L.speedLabelR - L.speedLabelL) - (float)strlen(speedStr) * 8.0f)
          * 0.5f;
    SDL_RenderDebugText(app->renderer, labelTextX, textY, speedStr);
    SDL_SetRenderDrawColor(app->renderer, 180, 180, 200, 255);
    SDL_RenderDebugText(app->renderer, L.speedFasterL + 6, textY, "[>]");

    if (app->recording.count <= 0) {
        SDL_SetRenderDrawColor(app->renderer, 130, 130, 150, 255);
        SDL_RenderDebugText(app->renderer, L.trackL, textY,
                            "(no frames recorded yet)");
        return;
    }

    float trackW = L.trackR - L.trackL;
    if (trackW < 20.0f) return;

    /* Track background line. */
    SDL_SetRenderDrawColor(app->renderer, 60, 60, 80, 255);
    SDL_RenderLine(app->renderer, L.trackL, L.trackY, L.trackR, L.trackY);

    /* Filled portion up to current position. */
    float fillFrac = app->playbackMode
        ? (float)app->playbackFrame / (float)(app->recording.count - 1)
        : 1.0f;
    if (fillFrac < 0) fillFrac = 0;
    if (fillFrac > 1) fillFrac = 1;
    float fillX = L.trackL + fillFrac * trackW;
    SDL_SetRenderDrawColor(app->renderer, 80, 140, 220, 255);
    SDL_RenderLine(app->renderer, L.trackL, L.trackY, fillX, L.trackY);

    /* Goal-change tick markers (yellow vertical lines). Detected by
     * diffing consecutive frames' goalInfo. */
    SDL_SetRenderDrawColor(app->renderer, 255, 220, 50, 200);
    for (int i = 1; i < app->recording.count; i++) {
        if (!app->recording.frames[i].goalInfoValid) continue;
        if (!app->recording.frames[i-1].goalInfoValid) continue;
        const BrainGoalInfo *cur  = &app->recording.frames[i].goalInfo;
        const BrainGoalInfo *prev = &app->recording.frames[i-1].goalInfo;
        if (strcmp(cur->kind, prev->kind) != 0
            || cur->target_id != prev->target_id
            || cur->mx != prev->mx
            || cur->my != prev->my) {
            float mx = L.trackL + ((float)i / (float)(app->recording.count - 1)) * trackW;
            SDL_RenderLine(app->renderer, mx, L.trackY - 5.0f, mx, L.trackY + 5.0f);
        }
    }

    /* Thumb. */
    SDL_FRect thumb = { fillX - L.thumbW * 0.5f, L.trackY - 6.0f,
                        L.thumbW, 12.0f };
    SDL_SetRenderDrawColor(app->renderer, 200, 200, 240, 255);
    SDL_RenderFillRect(app->renderer, &thumb);

    /* ── Transport buttons ── colored brighter when actionable. */
    /* [>] play replay — only meaningful in playback mode. */
    SDL_SetRenderDrawColor(app->renderer,
        100, 255, 100, app->playbackMode ? 255 : 90);
    SDL_RenderDebugText(app->renderer, L.playL + 6, textY, "[>]");
    /* [>>] jump to live. */
    SDL_SetRenderDrawColor(app->renderer, 100, 200, 255, 255);
    SDL_RenderDebugText(app->renderer, L.jumpLiveL + 6, textY, "[>>]");
    /* [X] drop forward — only meaningful in playback. */
    SDL_SetRenderDrawColor(app->renderer,
        255, 80, 80, app->playbackMode ? 255 : 90);
    SDL_RenderDebugText(app->renderer, L.dropFwdL + 6, textY, "[X]");

    /* Frame counter on the far right. */
    char frameStr[32];
    int displayFrame = app->playbackMode
        ? app->playbackFrame + 1
        : app->recording.count;
    SDL_snprintf(frameStr, sizeof(frameStr), "%d / %d",
                 displayFrame, app->recording.count);
    SDL_SetRenderDrawColor(app->renderer, 180, 180, 200, 255);
    SDL_RenderDebugText(app->renderer, L.frameCounterX, textY, frameStr);

    /* Mode hint at top-left of the bar when scrubbing. */
    if (app->playbackMode) {
        SDL_SetRenderDrawColor(app->renderer, 255, 200, 80, 255);
        SDL_RenderDebugText(app->renderer,
                            L.trackL, (float)L.barY + 2.0f, "PLAYBACK");
    }
}

/* WU → screen coords. WU is 1/256-tile (256 WU = one tile). Used by
 * the shot-sim overlay to draw origin/target endpoint markers and
 * the connecting flight line at sub-tile precision. */
static void mapToScreenWU(BrainTestApp *app, float wx, float wy,
                           int screenW, int screenH,
                           float *outSX, float *outSY) {
    float tilex = wx / 256.0f;
    float tiley = wy / 256.0f;
    int zf = app->zoomFactor;
    int tilePixels = 16 * zf;
    int centerMX = app->viewCenterX >> 8;
    int centerMY = app->viewCenterY >> 8;
    float scx = screenW / 2.0f;
    float scy = screenH / 2.0f;
    float mapOriginX = scx - centerMX * tilePixels
                       - (float)(app->viewCenterX & 0xFF) * tilePixels / 256.0f;
    float mapOriginY = scy - centerMY * tilePixels
                       - (float)(app->viewCenterY & 0xFF) * tilePixels / 256.0f;
    *outSX = mapOriginX + tilex * tilePixels;
    *outSY = mapOriginY + tiley * tilePixels;
}

/* Draw the shot-simulator overlay on top of the live map.
 * Three independent layers, each drawn only when its data exists:
 *   - per-tile yellow squares + yellow flight line — only when a
 *     simulation result is cached (auto-runs after both endpoints
 *     are set, so this lights up immediately too)
 *   - green square at the origin — as soon as origin is set
 *   - red X at the target — as soon as target is set
 * The endpoint markers are read straight from the panel's current
 * state, so they appear the moment the user clicks / picks an
 * endpoint, even before a Run has produced tile data. */
static void renderShotSimResult(BrainTestApp *app, int screenW, int screenH) {
    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);

    if (app->shotHasResult && app->shotTileCount > 0) {
        int tilePx = 16 * app->zoomFactor;
        for (int i = 0; i < app->shotTileCount; i++) {
            float tcx, tcy;
            mapToScreenWU(app,
                          (float)(app->shotTiles[i].mx * 256 + 128),
                          (float)(app->shotTiles[i].my * 256 + 128),
                          screenW, screenH, &tcx, &tcy);
            SDL_FRect r = { tcx - tilePx * 0.5f, tcy - tilePx * 0.5f,
                            (float)tilePx, (float)tilePx };
            SDL_SetRenderDrawColor(app->renderer, 255, 220, 60, 90);
            SDL_RenderFillRect(app->renderer, &r);
            SDL_SetRenderDrawColor(app->renderer, 255, 220, 60, 200);
            SDL_RenderRect(app->renderer, &r);
        }
        float ox, oy, tx, ty;
        mapToScreenWU(app, (float)app->shotOriginWX, (float)app->shotOriginWY,
                      screenW, screenH, &ox, &oy);
        mapToScreenWU(app, (float)app->shotTargetWX, (float)app->shotTargetWY,
                      screenW, screenH, &tx, &ty);
        SDL_SetRenderDrawColor(app->renderer, 255, 240, 100, 255);
        SDL_RenderLine(app->renderer, ox, oy, tx, ty);
    }

    int wx, wy;
    if (shotSimPanelGetOrigin(&wx, &wy)) {
        float sx, sy;
        mapToScreenWU(app, (float)wx, (float)wy, screenW, screenH, &sx, &sy);
        SDL_SetRenderDrawColor(app->renderer, 60, 220, 60, 230);
        SDL_FRect omark = { sx - 5, sy - 5, 10, 10 };
        SDL_RenderFillRect(app->renderer, &omark);
    }
    if (shotSimPanelGetTarget(&wx, &wy)) {
        float sx, sy;
        mapToScreenWU(app, (float)wx, (float)wy, screenW, screenH, &sx, &sy);
        SDL_SetRenderDrawColor(app->renderer, 255, 60, 60, 255);
        SDL_RenderLine(app->renderer, sx - 6, sy - 6, sx + 6, sy + 6);
        SDL_RenderLine(app->renderer, sx - 6, sy + 6, sx + 6, sy - 6);
    }
}

/* Shot-sim run callback — auto-invoked when both endpoints are set.
 * Stores the full simulation result on the app for renderShotSimResult
 * to pick up next frame. When useTankAngle is true the panel is in
 * "Shoot from tank" mode — fire from origin at the live tank float
 * angle (bit-exact with the engine) instead of inferring from the
 * synthetic target. */
static void shotSimRunCallback(int oWX, int oWY, int tWX, int tWY,
                                int shooter, bool useTankAngle,
                                float tankAngle, void *ud) {
    BrainTestApp *app = (BrainTestApp *)ud;
    /* The shell rules ride the pathfinder, so the panel asks the followed
     * bot's — the one the server pushed this sim's rules onto, and the one
     * whose prediction the panel is showing. With no bot followed, the debug
     * pathfinder stands in on the classic seed. */
    BrainPathfinder *pf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
    if (pf == NULL) {
        pf = app->debugPF;
    }
    app->shotOriginWX    = oWX;
    app->shotOriginWY    = oWY;
    app->shotTargetWX    = tWX;
    app->shotTargetWY    = tWY;
    app->shotShooterType = shooter;
    if (useTankAngle) {
        app->shotTileCount = brainPathfinderSimulateShotAngle(
            pf, (WORLD)oWX, (WORLD)oWY, tankAngle,
            shooter, 0, app->shotTiles,
            (int)(sizeof(app->shotTiles) / sizeof(app->shotTiles[0])));
    } else {
        app->shotTileCount = brainPathfinderSimulateShot(
            pf, (WORLD)oWX, (WORLD)oWY, (WORLD)tWX, (WORLD)tWY,
            shooter, 0, app->shotTiles,
            (int)(sizeof(app->shotTiles) / sizeof(app->shotTiles[0])));
    }
    app->shotHasResult = (app->shotTileCount > 0);
}

/* Shot-sim Clear callback — drops the cached tile list so the
 * yellow overlay disappears next frame. The panel resets its own
 * endpoint state inline. */
static void shotSimClearCallback(void *ud) {
    BrainTestApp *app = (BrainTestApp *)ud;
    app->shotHasResult = false;
    app->shotTileCount = 0;
}

/* Shot-sim "From tank" callback — fills WU coords from the followed
 * tank's current position. Returns false if no tank is followed or
 * the tank slot isn't populated. */
/* Find the recorded TankSnapshot for the followed bot at the active
 * playback frame, or NULL if not found / not in playback. */
static const TankSnapshot *playbackTankForFollowed(const BrainTestApp *app) {
    if (!app->playbackMode) return NULL;
    int f = app->playbackFrame;
    if (f < 0 || f >= app->recording.count) return NULL;
    const RecordingFrame *pf = &app->recording.frames[f];
    BYTE pn = app->followBot;
    for (int i = 0; i < pf->tankCount; i++) {
        if (pf->tanks[i].playerNum == pn) return &pf->tanks[i];
    }
    return NULL;
}

static bool shotSimTankPosCallback(int *outWX, int *outWY, void *ud) {
    BrainTestApp *app = (BrainTestApp *)ud;
    if (!app->simValid) return false;
    BYTE pn = app->followBot;
    if (pn >= MAX_TANKS) return false;
    /* In playback, read the snapshot for the displayed frame instead of
     * the live sim — by the time the shot-sim panel renders, the live
     * tank pointers have already been restored (see playback render
     * teardown), so the live values don't match what the user sees. */
    const TankSnapshot *ts = playbackTankForFollowed(app);
    if (ts) {
        *outWX = (int)ts->worldX;
        *outWY = (int)ts->worldY;
        return true;
    }
    struct tankObj *t = serverSimGetGameSim(app->sim)->tanks[pn];
    if (!t) return false;
    *outWX = (int)t->x;
    *outWY = (int)t->y;
    return true;
}

/* Live float angle of the followed tank — used by the shot-sim
 * panel's "Shoot from tank" target mode so the simulation matches
 * the engine's actual shell flight bit-exactly. In playback, returns
 * the angle from the displayed frame's snapshot. */
static bool shotSimTankAngleCallback(float *outAngle, void *ud) {
    BrainTestApp *app = (BrainTestApp *)ud;
    if (!app->simValid) return false;
    BYTE pn = app->followBot;
    if (pn >= MAX_TANKS) return false;
    const TankSnapshot *ts = playbackTankForFollowed(app);
    if (ts) {
        /* Wire format is angle*256 (matches the playback render
         * reconstruction in this file). */
        *outAngle = (float)ts->angle / 256.0f;
        return true;
    }
    struct tankObj *t = serverSimGetGameSim(app->sim)->tanks[pn];
    if (!t) return false;
    *outAngle = (float)t->angle;
    return true;
}

/* Shot-sim POI poll callback — evaluates the registered POI's
 * lua_expr against the followed bot. Expression returns either two
 * integers (wx, wy) or nil. We use a small Lua snippet to coerce
 * both forms into a single string we can parse here. Returns false
 * (greys out the button) when nil / parse fails. */
/* Live POI eval — evaluates the registered POI's lua_expr against
 * the followed bot's current Lua state. Shared by the live panel
 * callback below and recordingCapture (so playback frames carry the
 * exact value the panel would have shown at that tick). */
static bool shotSimPoiPollLive(int idx, BrainTestApp *app, int *outWX, int *outWY) {
    const ShotSimPoiEntry *e = shotSimPoiGet(idx);
    if (!e || e->bot_owner != app->followBot) return false;
    char wrap[SHOTSIM_POI_REG_EXPR_MAX + 256];
    SDL_snprintf(wrap, sizeof(wrap),
        "local _x,_y = (function() %s end)(); "
        "if _x == nil or _y == nil then return nil end "
        "return tostring(math.floor(_x))..','..tostring(math.floor(_y))",
        e->lua_expr);
    char *body = serverSimBotEvalLuaString(app->sim, app->followBot, wrap);
    if (!body || !body[0]) { free(body); return false; }
    int wx = 0, wy = 0;
    bool ok = (sscanf(body, "%d,%d", &wx, &wy) == 2);
    free(body);
    if (!ok) return false;
    *outWX = wx;
    *outWY = wy;
    return true;
}

static bool shotSimPoiPollCallback(int idx, int *outWX, int *outWY, void *ud) {
    BrainTestApp *app = (BrainTestApp *)ud;
    /* In playback, return the recorded value for the displayed frame
     * instead of polling the live brain — same reason as the tank
     * pos/angle callbacks. */
    if (app->playbackMode) {
        int f = app->playbackFrame;
        if (f >= 0 && f < app->recording.count) {
            const RecordingFrame *pf = &app->recording.frames[f];
            if (idx >= 0 && idx < (int)pf->shotSimPoiCount
                && pf->shotSimPois[idx].ok) {
                *outWX = pf->shotSimPois[idx].wx;
                *outWY = pf->shotSimPois[idx].wy;
                return true;
            }
        }
        return false;
    }
    return shotSimPoiPollLive(idx, app, outWX, outWY);
}

static void appRender(BrainTestApp *app) {
    int screenW, screenH;
    SDL_GetWindowSize(app->window, &screenW, &screenH);

    /* Refresh goal info every frame (works while paused too) */
    refreshGoalInfo(app);

    /* Reset the shot-sim panel when the brain enters a new pill take
     * (different target_id, or transition into attack_pill from
     * something else). Endpoints picked while attacking pill A would
     * otherwise linger pointing at A's stale standoff/aim coords
     * once the brain moves on to pill B. */
    static char  prevGoalKind[32]      = "";
    static int   prevGoalTargetId      = -1;
    if (app->goalInfoValid) {
        bool isPillTake = strcmp(app->goalInfo.kind, "attack_pill") == 0;
        bool changedTo  = isPillTake
                       && (strcmp(prevGoalKind, "attack_pill") != 0
                           || prevGoalTargetId != app->goalInfo.target_id);
        if (changedTo) {
            shotSimPanelClearAll();
            app->shotHasResult = false;
            app->shotTileCount = 0;
        }
        SDL_strlcpy(prevGoalKind, app->goalInfo.kind, sizeof(prevGoalKind));
        prevGoalTargetId = app->goalInfo.target_id;
    }

    SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 255);
    SDL_RenderClear(app->renderer);

    if (app->simValid) {
        /* ── PLAYBACK PATCH-IN ──
         * In playback mode we patch the recorded snapshot's data
         * into the live sim structures BEFORE rendering, then
         * restore the live values AFTER. This way every existing
         * renderer (mapViewRenderCentered, overlays, brain
         * commands) draws the recorded state with no per-renderer
         * playback awareness needed. */
        /* Save buffers are static — they're identically sized every
         * frame (full map + 3 grids), so reusing them avoids ~448KB
         * of malloc/free per playback render frame (~27 MB/s of
         * allocator traffic at 60fps). Lazily-allocated on first
         * playback render; freed at shutdown via recordingDestroy
         * is NOT enough — these aren't part of the recording — so
         * we leak at exit, which is fine for a debug tool. */
        static BYTE     *savedMapBytes  = NULL;
        static uint16_t *savedDanger    = NULL;
        static int16_t  *savedInflu     = NULL;
        static uint16_t *savedOverl     = NULL;
        const  BYTE     *savedBrainMapPtr = NULL;  /* pointer-swap, not byte-copy */
        BrainPathfinder *pbPf = serverSimGetBotBrainPathfinder(app->sim, app->followBot);
        struct basesObj  savedBases;
        struct pillsObj  savedPills;
        uint32_t         savedAllie[MAX_TANKS];
        /* Temp objects for tanks/lgm/shells. The sim holds POINTERS to
         * these in tanks[] / lgmen[] / shs, so the storage must outlive
         * the render call — keeping them at function scope. Saved
         * pointers below capture what the live sim was pointing at so
         * we can restore after rendering. */
        struct tankObj   tempTanks[MAX_TANKS];
        tank             savedTanks[MAX_TANKS];
        struct lgmObj    tempLgmen[MAX_TANKS];
        lgm              savedLgmen[MAX_TANKS];
        struct shellsObj tempShellNodes[MAX_SNAPSHOT_SHELLS];
        shells           savedShells = NULL;
        /* Explosions: we don't snapshot these per frame, so the
         * cleanest playback behavior is to hide them entirely (live
         * explosions playing back at the wrong tick would be more
         * confusing than missing). Save the head pointers, NULL the
         * lists during render, restore after. */
        explosions       savedExpl = NULL;
        struct tkExplosionObj *savedTkExpl = NULL;
        minesExp         savedMinesExpl = NULL;
        /* Per-bot overlay-cmd buffer pointer-swap. We point each
         * bot's OverlayCmdBuffer at the recorded array for the
         * render then restore. */
        OverlayCmd *savedOvlCmds[MAX_TANKS] = {0};
        int         savedOvlCount[MAX_TANKS] = {0};
        OverlayCmdBuffer *savedOvlBufs[MAX_TANKS] = {0};
        /* A-star / Dijkstra path (key-4 overlay) — patch app->cachedPath. */
        int savedCachedPathLen = 0;
        bool patchedPath = false;
        /* Camera — only restored if we replaced it (free-camera mode
         * keeps the user's pan even during playback). */
        WORLD savedViewCenterX = 0, savedViewCenterY = 0;
        bool patchedCamera = false;
        bool patched = false;
        GameSim *gs = serverSimGetGameSim(app->sim);
        if (app->playbackMode
            && app->playbackFrame >= 0
            && app->playbackFrame < app->recording.count) {
            recordingReconstructMap(&app->recording, app->playbackFrame);
            RecordingFrame *pf_ = &app->recording.frames[app->playbackFrame];
            int mapSz = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
            int gridSz = 65536;
            /* Lazy first-time alloc of the static save buffers. */
            if (!savedMapBytes) savedMapBytes = (BYTE *)malloc(mapSz);
            if (!savedDanger)   savedDanger   = (uint16_t *)malloc(gridSz * sizeof(uint16_t));
            if (!savedInflu)    savedInflu    = (int16_t  *)malloc(gridSz * sizeof(int16_t));
            if (!savedOverl)    savedOverl    = (uint16_t *)malloc(gridSz * sizeof(uint16_t));
            /* Map terrain. */
            memcpy(savedMapBytes, &gs->mp->mapItem[0][0], mapSz);
            memcpy(&gs->mp->mapItem[0][0],
                   app->recording.playbackMap, mapSz);
            /* Pathfinder grids + brainMap (used by overlay renderers). */
            if (pbPf) {
                memcpy(savedDanger, pbPf->danger_grid,    gridSz * sizeof(uint16_t));
                memcpy(savedInflu,  pbPf->influence_grid, gridSz * sizeof(int16_t));
                memcpy(savedOverl,  pbPf->overlay_grid,   gridSz * sizeof(uint16_t));
                memcpy(pbPf->danger_grid,    app->recording.playbackDanger,    gridSz * sizeof(uint16_t));
                /* A v8 session: show the bot's recorded danger box, and
                 * nothing outside it. */
                btPatchRecordedDanger(app, pbPf->danger_grid);
                memcpy(pbPf->influence_grid, app->recording.playbackInfluence, gridSz * sizeof(int16_t));
                memcpy(pbPf->overlay_grid,   app->recording.playbackOverlay,   gridSz * sizeof(uint16_t));
                /* brainMap is externally-owned memory the pathfinder
                 * just holds a pointer to. Swap the pointer to our
                 * playback buffer for the duration of this render
                 * and restore it after — much cheaper than memcpy
                 * and avoids mutating the bot's actual brainMap. */
                if (pbPf->map) {
                    savedBrainMapPtr = pbPf->map;
                    pbPf->map = app->recording.playbackBrainMap;
                }
            }
            /* Bases & pills — full copy, simpler than per-field patch. */
            savedBases = *gs->bs;
            savedPills = *gs->pb;
            for (int i = 0; i < pf_->baseCount && i < gs->bs->numBases; i++) {
                gs->bs->item[i].owner  = pf_->snapBases[i].owner;
                gs->bs->item[i].armour = pf_->snapBases[i].armour;
                gs->bs->item[i].shells = pf_->snapBases[i].shells;
                gs->bs->item[i].mines  = pf_->snapBases[i].mines;
            }
            /* A scenario can CREATE pills mid-round (game.add_pill: Survival's
             * horde pills are indices 6..15 on a 6-pill map), so the frame can
             * carry more pills than the map this sim loaded. Grow the count to
             * the frame's for this render (savedPills restores it after), or
             * the loop below drops every added pill and the view shows grass.
             * New records start zeroed and active: the frame fills x/y/owner/
             * armour/inTank, and the draw paths skip an inactive slot. Grow
             * only — an old recording with an empty pill block must not hide
             * the map's pills. */
            {
                int np = pf_->pillCount < MAX_PILLS ? pf_->pillCount : MAX_PILLS;
                for (int k = gs->pb->numPills; k < np; k++) {
                    memset(&gs->pb->item[k], 0, sizeof gs->pb->item[k]);
                    gs->pb->posStale[k] = 0;
                    gs->pb->active[k]   = TRUE;
                }
                if (np > gs->pb->numPills) gs->pb->numPills = (BYTE)np;
            }
            for (int i = 0; i < pf_->pillCount && i < gs->pb->numPills; i++) {
                gs->pb->item[i].x      = pf_->snapPills[i].x;
                gs->pb->item[i].y      = pf_->snapPills[i].y;
                gs->pb->item[i].owner  = pf_->snapPills[i].owner;
                gs->pb->item[i].armour = pf_->snapPills[i].armour;
                gs->pb->item[i].speed  = pf_->snapPills[i].speed;
                gs->pb->item[i].inTank = pf_->snapPills[i].inTank ? TRUE : FALSE;
            }
            /* Hide the pills and bases the frame says were removed (v7 masks;
             * a v6 frame has every bit set). The draw paths skip an inactive
             * slot. savedPills / savedBases put the live flags back after
             * render. */
            for (int i = 0; i < gs->pb->numPills && i < 32; i++) {
                gs->pb->active[i] = ((pf_->pillsOnMap >> i) & 1u) ? TRUE : FALSE;
            }
            for (int i = 0; i < gs->bs->numBases && i < 32; i++) {
                gs->bs->active[i] = ((pf_->basesOnMap >> i) & 1u) ? TRUE : FALSE;
            }
            /* Per-player alliances (brainrec v5): without these, the renderer's
             * playersIsAllie(owner, viewPlayer) reads allies as enemies and
             * draws their pills/bases red. Apply the recorded bitmaps (restored
             * after render below) so colors match the followed bot's alliances. */
            if (gs->plyrs) {
                for (int i = 0; i < MAX_TANKS; i++) {
                    savedAllie[i] = (uint32_t)gs->plyrs->item[i].allie;
                    gs->plyrs->item[i].allie = (allience)pf_->allie[i];
                }
            }

            /* ── Tanks ── reconstruct from TankSnapshot wire entries
             * into temp tankObj structs and re-aim sim.tanks[i] at
             * them. Subset of fields the renderer reads (x/y/angle/
             * speed/onBoat/death/resources). */
            memset(tempTanks, 0, sizeof(tempTanks));
            for (int i = 0; i < MAX_TANKS; i++) {
                savedTanks[i] = gs->tanks[i];
                gs->tanks[i] = NULL;
            }
            for (int i = 0; i < pf_->tankCount; i++) {
                TankSnapshot *ts = &pf_->tanks[i];
                BYTE pn = ts->playerNum;
                if (pn >= MAX_TANKS) continue;
                /* A dead tank stays out of the sim, the same as a stub,
                 * so the map does not draw it. Its recorded angle keeps
                 * changing for the whole respawn wait, and the renderer
                 * reads only deathWait, which the recording holds for
                 * slot 0 alone: the other dead tanks were drawn turning
                 * on the spot. The respawn frame clears the status bits
                 * and carries the new place, so the tank comes back
                 * there with no frame at the old place. */
                if (braintestTankStatusIsDead(ts->tankStatus)) continue;
                struct tankObj *t = &tempTanks[pn];
                t->x         = ts->worldX;
                t->y         = ts->worldY;
                /* TURNTYPE / SPEEDTYPE are floats. Wire format is
                 * actual * 256, so divide by 256.0f to recover
                 * sub-tick precision (integer / 256 would snap
                 * the tank to coarse angle increments and look
                 * janky during scrubbing). */
                t->angle     = (TURNTYPE)((float)ts->angle  / 256.0f);
                t->speed     = (SPEEDTYPE)((float)ts->speed / 256.0f);
                t->onBoat    = (ts->tankStatus & TANK_STATUS_ON_BOAT) ? TRUE : FALSE;
                t->destroyed = (ts->tankStatus & TANK_STATUS_DESTROYED) ? TRUE : FALSE;
                t->deathWait = ts->deathWait;
                t->armour    = ts->armour;
                t->shells    = ts->shells;
                t->mines     = ts->mines;
                t->trees     = ts->trees;
                gs->tanks[pn] = t;
            }

            /* ── LGMs ── lgmFrame is encoded as actual_frame+1 with 0
             * meaning "in tank or dead" (invisible). Position comes
             * from lgmMX/MY map coords + lgmPX/PY pixel offsets. */
            memset(tempLgmen, 0, sizeof(tempLgmen));
            for (int i = 0; i < MAX_TANKS; i++) {
                savedLgmen[i] = gs->lgmen[i];
                gs->lgmen[i] = NULL;
            }
            for (int i = 0; i < pf_->tankCount; i++) {
                TankSnapshot *ts = &pf_->tanks[i];
                BYTE pn = ts->playerNum;
                if (pn >= MAX_TANKS) continue;
                if (ts->lgmFrame == 0) continue;  /* in-tank / dead */
                struct lgmObj *l = &tempLgmen[pn];
                l->playerNum = pn;
                l->frame     = ts->lgmFrame - 1;
                l->x = (WORLD)((ts->lgmMX << 8) + (ts->lgmPX << 4));
                l->y = (WORLD)((ts->lgmMY << 8) + (ts->lgmPY << 4));
                l->inTank    = FALSE;
                l->isDead    = FALSE;
                gs->lgmen[pn] = l;
            }

            /* ── Shells ── linked list reconstruction. */
            memset(tempShellNodes, 0, sizeof(tempShellNodes));
            savedShells = gs->shs;
            gs->shs = NULL;
            if (pf_->shellCount > 0) {
                for (int i = 0; i < pf_->shellCount; i++) {
                    struct shellsObj *s = &tempShellNodes[i];
                    s->x         = pf_->snapShells[i].worldX;
                    s->y         = pf_->snapShells[i].worldY;
                    s->angle     = pf_->snapShells[i].angle;
                    s->owner     = pf_->snapShells[i].owner;
                    s->length    = pf_->snapShells[i].length;
                    s->shellDead = FALSE;
                    s->next = (i + 1 < pf_->shellCount) ? &tempShellNodes[i + 1] : NULL;
                    s->prev = (i > 0) ? &tempShellNodes[i - 1] : NULL;
                }
                gs->shs = &tempShellNodes[0];
            }

            /* ── Explosions ── hide entirely during playback. Live
             * explosion animation frames don't correspond to anything
             * recorded, so playing them back at a scrubbed tick is
             * just visual noise. Save heads, NULL the lists. */
            savedExpl      = gs->expl;
            savedTkExpl    = gs->tankExplosions;
            savedMinesExpl = gs->minesExplosions;
            gs->expl            = NULL;
            gs->tankExplosions  = NULL;
            gs->minesExplosions = NULL;

            /* ── Brain overlay command buffers ── pointer-swap each
             * active bot's OverlayCmdBuffer to the recorded cmds.
             * We don't memcpy the whole buffer; we just retarget its
             * cmds/count fields and reset them after render. */
            for (BYTE oi = 0; oi < MAX_TANKS; oi++) {
                OverlayCmdBuffer *ovl = serverSimGetBotOverlayCmds(app->sim, oi);
                if (!ovl) continue;
                savedOvlBufs[oi]  = ovl;
                savedOvlCmds[oi]  = ovl->cmds;
                savedOvlCount[oi] = ovl->count;
                if (g_loadedSession) {
                    /* botOverlayCmds[] holds PACKED bytes — decode this frame. */
                    int n = decodeLoadedOverlays(oi, (const uint8_t *)pf_->botOverlayCmds[oi],
                                                 pf_->botOverlayCmdCount[oi]);
                    ovl->cmds  = g_ovlScratch[oi];
                    ovl->count = n;
                } else {
                    ovl->cmds  = pf_->botOverlayCmds[oi];
                    ovl->count = pf_->botOverlayCmdCount[oi];
                }
            }

            /* ── viz_detail registry ── point reads at the recorded
             * frame's snapshot. Inspector dialog + map click hit-
             * test go through vizDetailGet/HitTest which honor the
             * playback override transparently. Cleared on patch-out
             * so the next live brain tick repopulates the live
             * registry without interference. */
            vizDetailSetPlaybackView(pf_->vizDetails, pf_->vizDetailCount);
            {
                PillContribSnapshot snap;
                /* Adding const at nested pointer levels is not an implicit
                 * conversion in C, so spell the cast out. */
                snap.entries =
                    (const PillContribEntry *const *const *)pf_->pillContribPtrs;
                snap.counts  = pf_->pillContribCounts;
                pillContribSetPlaybackView(&snap);
            }

            /* ── A* / Dijkstra path overlay ── temporarily replace
             * app->cachedPath_* with the recorded path. The
             * polyline renderer reads these directly, so this is
             * enough. updateCachedPath() (which would re-poll the
             * brain) is gated by playbackMode below. */
            savedCachedPathLen = app->cachedPathLen;
            int plen = pf_->pathLen;
            if (plen > 2048) plen = 2048;
            if (plen > 0 && pf_->pathX && pf_->pathY) {
                /* cachedPath_x/y are fixed-size on the app, so we
                 * memcpy in. Saved length above lets us truncate
                 * back without restoring the bytes — anything
                 * beyond cachedPathLen is treated as junk by the
                 * renderer anyway. */
                memcpy(app->cachedPath_x, pf_->pathX, plen * sizeof(int));
                memcpy(app->cachedPath_y, pf_->pathY, plen * sizeof(int));
                app->cachedPathLen = plen;
            } else {
                app->cachedPathLen = 0;
            }
            patchedPath = true;

            /* ── Camera ── follow the recorded view center unless
             * the user has explicitly enabled free-camera. Lets the
             * scrubber show what was on screen at that tick instead
             * of jumping the camera to the live tank position. */
            if (!app->freeCamera) {
                savedViewCenterX = app->viewCenterX;
                savedViewCenterY = app->viewCenterY;
                app->viewCenterX = pf_->viewCenterX;
                app->viewCenterY = pf_->viewCenterY;
                patchedCamera = true;
            }

            patched = true;
        }

        MapViewCtx ctx = { app->renderer, app->tilesTex, app->zoomFactor, 1,
                           (float)app->zoomFactor, NULL, NULL };
        mapViewRenderCentered(&ctx, app->sim,
                              app->viewCenterX, app->viewCenterY,
                              0, 0, screenW, screenH, app->followBot);

        /* Debug overlays */
        renderOverlay(app, screenW, screenH);

        /* Numeric cell values (companion to 1/2 grid overlays). */
        renderCellValues(app, screenW, screenH);

        /* Recorded danger box outline + label (playback, v8 session). */
        renderRecordedDangerBox(app, screenW, screenH);

        /* Fog-of-war (drawn between BrainTest pathfinder overlays
         * and the brain's own overlays so the brain's stuff isn't
         * obscured). */
        renderFogOverlay(app, screenW, screenH);

        /* Live Dijkstra heatmap from the followed bot's slate. */
        renderDijkstraHeatmap(app, screenW, screenH);

        /* Strategic pill-placement heatmap from Lua (key 8). */
        renderStratPlaceHeatmap(app, screenW, screenH);

        /* cost_to heatmap (filled in by background thread). */
        renderCostToHeatmap(app, screenW, screenH);

        /* Brain-emitted overlay commands (lines/rects/circles/text
         * the brain pushed via the overlay_* Lua API this tick). */
        renderBrainOverlay(app, screenW, screenH);

        /* Tank names, pill and base numbers (always on). Drawn last so
         * the labels sit on top of sprites and every other overlay. */
        renderGodLabels(app, screenW, screenH);

        /* ── PLAYBACK RESTORE ── unwind every patch we made above
         * so the next sim tick / data poll sees live data. */
        if (patched) {
            int mapSz = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
            int gridSz = 65536;
            memcpy(&gs->mp->mapItem[0][0], savedMapBytes, mapSz);
            if (pbPf) {
                memcpy(pbPf->danger_grid,    savedDanger, gridSz * sizeof(uint16_t));
                memcpy(pbPf->influence_grid, savedInflu,  gridSz * sizeof(int16_t));
                memcpy(pbPf->overlay_grid,   savedOverl,  gridSz * sizeof(uint16_t));
                if (savedBrainMapPtr) {
                    pbPf->map = savedBrainMapPtr;
                }
            }
            *gs->bs = savedBases;
            *gs->pb = savedPills;
            if (gs->plyrs) {
                for (int i = 0; i < MAX_TANKS; i++) {
                    gs->plyrs->item[i].allie = (allience)savedAllie[i];
                }
            }
            for (int i = 0; i < MAX_TANKS; i++) {
                gs->tanks[i] = savedTanks[i];
                gs->lgmen[i] = savedLgmen[i];
                if (savedOvlBufs[i]) {
                    savedOvlBufs[i]->cmds  = savedOvlCmds[i];
                    savedOvlBufs[i]->count = savedOvlCount[i];
                }
            }
            gs->shs            = savedShells;
            gs->expl            = savedExpl;
            gs->tankExplosions  = savedTkExpl;
            gs->minesExplosions = savedMinesExpl;
            if (patchedPath) app->cachedPathLen = savedCachedPathLen;
            if (patchedCamera) {
                app->viewCenterX = savedViewCenterX;
                app->viewCenterY = savedViewCenterY;
            }
            /* NOTE: the viz_detail playback override stays ACTIVE
             * past this point — the D dialog and highlight pass below
             * (mainImGuiBeginFrame / vizDetailWindowRender) need to
             * see the recorded frame's entries, not whatever the live
             * registry happened to hold from the last live tick.
             * Cleared after mainImGuiEndFrame instead. */
        }
    }

    /* HUD */
    renderHUD(app, screenW, screenH);

    /* Timeline scrubber strip at the bottom. */
    renderControlBar(app, screenW, screenH);

    /* Bare-screen indicator when X-key suppress is active. */
    if (app->vizSuppressActive) {
        const char *msg = "VIZ HIDDEN (X to restore)";
        float scale = 1.4f;
        float tw = (float)strlen(msg) * 8.0f * scale;
        float th = 8.0f * scale;
        float x = 8.0f;
        float y = (float)screenH * 0.75f - th * 0.5f;
        SDL_FRect bg = { x - 4.0f, y - 4.0f, tw + 8.0f, th + 8.0f };
        SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 200);
        SDL_RenderFillRect(app->renderer, &bg);
        SDL_SetRenderDrawColor(app->renderer, 255, 200, 60, 255);
        SDL_RenderRect(app->renderer, &bg);
        SDL_SetRenderScale(app->renderer, scale, scale);
        SDL_SetRenderDrawColor(app->renderer, 255, 220, 80, 255);
        SDL_RenderDebugText(app->renderer, x / scale, y / scale, msg);
        SDL_SetRenderScale(app->renderer, 1.0f, 1.0f);
    }

    /* (The big pulsing MANUAL MODE banner was removed — the brain's BOLO HUD
     * panel shows a steady red "MANUAL" tag, which indicates the mode without
     * the flashing.) */

    /* Shot-sim result on top of the map (under ImGui panels). */
    renderShotSimResult(app, screenW, screenH);

    /* Pill-contribution overlay (shift-2 cycle). Renders one colored
     * rect per tile that the selected pill contributes danger to,
     * with alpha proportional to the contribution value. Honors the
     * playback override transparently via pillContribGet. */
    if (app->pillContribSel > 0) {
        int n = pillContribCount(app->followBot);
        int sel0 = app->pillContribSel - 1; /* shift to 0-based */
        if (sel0 < n) {
            const PillContribEntry *pe = pillContribGet(app->followBot, sel0);
            if (pe) {
                /* Find max value for normalization. */
                float vmax = 1.0f;
                for (int i = 0; i < pe->tile_count; i++) {
                    if (pe->tiles[i].value > vmax) vmax = pe->tiles[i].value;
                }
                SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
                bool show_values = vizFlag(app->regIdxValues);
                for (int i = 0; i < pe->tile_count; i++) {
                    const PillContribTile *t = &pe->tiles[i];
                    float sx, sy, sx2, sy2;
                    mapTileToScreen(app, (float)t->tile_x, (float)t->tile_y,
                                    screenW, screenH, &sx, &sy);
                    mapTileToScreen(app, (float)t->tile_x + 1.0f, (float)t->tile_y + 1.0f,
                                    screenW, screenH, &sx2, &sy2);
                    float bw = sx2 - sx, bh = sy2 - sy;
                    /* Hot orange→red gradient by normalized value. */
                    float norm = t->value / vmax;
                    if (norm > 1.0f) norm = 1.0f;
                    Uint8 a = (Uint8)(60 + norm * 160);
                    Uint8 r = 255;
                    Uint8 g = (Uint8)(180 - norm * 150);
                    Uint8 b = (Uint8)(60  - norm * 50);
                    SDL_SetRenderDrawColor(app->renderer, r, g, b, a);
                    SDL_FRect rr = { sx, sy, bw, bh };
                    SDL_RenderFillRect(app->renderer, &rr);
                    /* Numeric value label centered in the tile when 9 is on
                     * and the tile is big enough on screen to fit text. */
                    if (show_values && bw >= 14.0f) {
                        char buf[16];
                        if (t->value >= 100.0f) {
                            snprintf(buf, sizeof(buf), "%d", (int)(t->value + 0.5f));
                        } else {
                            snprintf(buf, sizeof(buf), "%.1f", t->value);
                        }
                        /* Light text on darker tiles, dark on lighter ones. */
                        if (norm > 0.5f) {
                            SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 255);
                        } else {
                            SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 255);
                        }
                        float tw = (float)strlen(buf) * 8.0f;
                        SDL_RenderDebugText(app->renderer,
                                            sx + (bw - tw) * 0.5f,
                                            sy + (bh - 8.0f) * 0.5f,
                                            buf);
                    }
                }
                /* Pulsing ring on the source pill. */
                float pcx, pcy;
                mapTileToScreen(app, (float)pe->pill_mx + 0.5f, (float)pe->pill_my + 0.5f,
                                screenW, screenH, &pcx, &pcy);
                float pulse = 0.5f + 0.5f * sinf((float)SDL_GetTicks() * 0.005f);
                float pr = (12.0f + pulse * 4.0f);
                SDL_SetRenderDrawColor(app->renderer, 255, 255, 80, 230);
                /* Diamond approximation of a circle outline (cheap). */
                SDL_FPoint pts[5] = {
                    { pcx,      pcy - pr },
                    { pcx + pr, pcy      },
                    { pcx,      pcy + pr },
                    { pcx - pr, pcy      },
                    { pcx,      pcy - pr },
                };
                SDL_RenderLines(app->renderer, pts, 5);
                /* Top-left status: "PILL_CONTRIB k/N  pill_id=X @(mx,my)" */
                char status[128];
                snprintf(status, sizeof(status),
                         "PILL_CONTRIB %d/%d  pill_id=%d @(%d,%d) tiles=%d  [shift-2 cycle]",
                         app->pillContribSel, n,
                         pe->pill_id, pe->pill_mx, pe->pill_my, pe->tile_count);
                SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 200);
                SDL_FRect bg = { 4, 4, (float)(strlen(status) * 8 + 8), 16 };
                SDL_RenderFillRect(app->renderer, &bg);
                SDL_SetRenderDrawColor(app->renderer, 255, 220, 80, 255);
                SDL_RenderDebugText(app->renderer, 8, 8, status);
            }
        }
    }

    /* Viz-detail highlights. Two passes:
     *   - Hovered (cyan, lighter): row-hover preview from the D
     *     dialog. Drawn first so the selected red wins when both
     *     apply to the same id.
     *   - Selected (red, pulsing): row click in D, focused detail
     *     window, or map hit-test.
     * Geometry resolution is identical for both, so we loop. */
    for (int pass = 0; pass < 2; pass++) {
        const char *id = (pass == 0)
            ? vizDetailWindowGetHovered()
            : vizDetailWindowGetSelected();
        if (!id || !id[0]) continue;
        /* Skip the hover pass when it duplicates the selected id —
         * the red highlight would obscure it anyway. */
        if (pass == 0) {
            const char *sel = vizDetailWindowGetSelected();
            if (sel && sel[0] && strncmp(sel, id, VIZDETAIL_ID_MAX) == 0) continue;
        }
        int idx = vizDetailFindByID(id, (int)app->followBot);
        const VizDetailEntry *e = (idx >= 0) ? vizDetailGet(idx) : NULL;
        if (!e) continue;
        /* Resolve geometry to a bounding screen rect. */
        float sx1, sy1, sx2, sy2;
        if (e->kind == VIZDETAIL_KIND_RECT) {
            mapTileToScreen(app, e->x1, e->y1, screenW, screenH, &sx1, &sy1);
            mapTileToScreen(app, e->x2, e->y2, screenW, screenH, &sx2, &sy2);
        } else if (e->kind == VIZDETAIL_KIND_CIRCLE) {
            float cx, cy;
            mapTileToScreen(app, e->x1, e->y1, screenW, screenH, &cx, &cy);
            float sr = e->x2 * 16.0f * app->zoomFactor;
            sx1 = cx - sr; sy1 = cy - sr;
            sx2 = cx + sr; sy2 = cy + sr;
        } else { /* TEXT */
            float cx, cy;
            mapTileToScreen(app, e->x1, e->y1, screenW, screenH, &cx, &cy);
            sx1 = cx - 4; sy1 = cy - 4;
            sx2 = cx + 4; sy2 = cy + 4;
        }
        float bx = sx1 < sx2 ? sx1 : sx2;
        float by = sy1 < sy2 ? sy1 : sy2;
        float bw = fabsf(sx2 - sx1);
        float bh = fabsf(sy2 - sy1);
        /* Always inflate by a 10-px border so the highlight is
         * clearly visible around the primitive (not on top of it).
         * Then bump up to a min size for tiny dots. */
        const float BORDER   = 5.0f;
        const float MIN_SIZE = 32.0f;
        bx -= BORDER; by -= BORDER;
        bw += BORDER * 2; bh += BORDER * 2;
        if (bw < MIN_SIZE) { bx -= (MIN_SIZE - bw) * 0.5f; bw = MIN_SIZE; }
        if (bh < MIN_SIZE) { by -= (MIN_SIZE - bh) * 0.5f; bh = MIN_SIZE; }
        SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
        if (pass == 0) {
            /* Cyan hover preview — flat, no pulse, lower alpha. */
            SDL_SetRenderDrawColor(app->renderer, 80, 220, 255, 60);
            SDL_FRect glow = { bx - 4, by - 4, bw + 8, bh + 8 };
            SDL_RenderFillRect(app->renderer, &glow);
            SDL_SetRenderDrawColor(app->renderer, 80, 220, 255, 110);
            SDL_FRect r = { bx, by, bw, bh };
            SDL_RenderFillRect(app->renderer, &r);
            SDL_SetRenderDrawColor(app->renderer, 200, 245, 255, 220);
            for (int off = 0; off < 2; off++) {
                SDL_FRect rr = { bx - off, by - off,
                                 bw + off * 2, bh + off * 2 };
                SDL_RenderRect(app->renderer, &rr);
            }
        } else {
            /* Pulse alpha 100..220 over a ~1s cycle. */
            float pulse = 0.5f + 0.5f * sinf((float)SDL_GetTicks() * 0.006f);
            int alpha   = (int)(100.0f + pulse * 120.0f);
            SDL_SetRenderDrawColor(app->renderer, 255, 60, 60, alpha / 3);
            SDL_FRect glow = { bx - 6, by - 6, bw + 12, bh + 12 };
            SDL_RenderFillRect(app->renderer, &glow);
            SDL_SetRenderDrawColor(app->renderer, 255, 50, 50, (Uint8)alpha);
            SDL_FRect r = { bx, by, bw, bh };
            SDL_RenderFillRect(app->renderer, &r);
            SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 255);
            for (int off = 0; off < 4; off++) {
                SDL_FRect rr = { bx - off, by - off,
                                 bw + off * 2, bh + off * 2 };
                SDL_RenderRect(app->renderer, &rr);
            }
        }
    }

    /* Main-window ImGui pass — draws the shot-sim panel (when
     * visible) and any future floating tools. The panel itself
     * polls its POI/tank callbacks to stay in sync with the live
     * brain state. */
    mainImGuiBeginFrame();
    shotSimPanelRender(true,
                       shotSimRunCallback,
                       shotSimClearCallback,
                       shotSimTankPosCallback,
                       shotSimTankAngleCallback,
                       shotSimPoiPollCallback,
                       app,
                       (int)app->followBot);
    mainImGuiRenderShortcuts(&app->showShortcuts);
    vizDetailWindowRender((int)app->followBot);
    {
        bool rescan = false;
        if (g_showLoadBrowser) sessionPollPendingTicks();
        int sel = loadBrowserRender(&g_showLoadBrowser, g_sessionList, g_sessionCount,
                                    optLoadSession, &rescan);
        /* A rename moved dirs on disk, so every g_sessionList name (and every
         * index the browser hands back) is stale until we look again. */
        if (rescan) { scanSessions(); sel = -1; }
        if (sel >= 0 && sel < g_sessionCount) relaunchWithSession(g_sessionList[sel].dir);
    }
    mainImGuiEndFrame(app->renderer);
    /* Drop the viz_detail playback override now that the dialog +
     * highlight pass have consumed it. Idempotent — safe to call
     * even if no patch was active this frame. */
    vizDetailClearPlaybackView();
    pillContribClearPlaybackView();

    SDL_RenderPresent(app->renderer);

    /* V dialog (separate window). Drawn last so its own render
     * present doesn't fight with the main window's. */
    if (app->vizWindow && app->vizRenderer
        && !(SDL_GetWindowFlags(app->vizWindow) & SDL_WINDOW_HIDDEN)) {
        int vw, vh;
        SDL_GetWindowSize(app->vizWindow, &vw, &vh);
        vizWindowRender(app->vizRenderer, vw, vh, vizToggleSaveCallback);
    }

    /* Pre-set the panel poll bridge: in playback the callback
     * returns recorded JSON for app->playbackFrame; otherwise it
     * evaluates the brain live. */
    g_panelPollRecording = app->playbackMode ? &app->recording : NULL;
    g_panelPollFrame     = app->playbackMode ? app->playbackFrame : -1;

    /* P dialog (panels). Same pattern as the V window. */
    if (app->panelWindow && app->panelRenderer
        && !(SDL_GetWindowFlags(app->panelWindow) & SDL_WINDOW_HIDDEN)) {
        int pw, ph;
        SDL_GetWindowSize(app->panelWindow, &pw, &ph);
        g_panelPollFollowBot = app->followBot;
        g_panelPollSim       = app->sim;
        g_panelPollTick      = serverSimGetTick(app->sim) / 2; /* brain tick */
        panelWindowRender(app->panelRenderer, pw, ph,
                          (int)app->followBot, panelPollCallback);
    }

    /* Bot-defined custom windows. Each one polls + renders only
     * when its slot is visible, so the cost is bounded by what the
     * user actually opened. */
    g_panelPollFollowBot = app->followBot;
    g_panelPollSim       = app->sim;
    g_panelPollTick      = serverSimGetTick(app->sim) / 2;
    botWindowRenderAll((int)app->followBot, panelPollCallback);
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

int main(int argc, char *argv[]) {
    if (!parseArgs(argc, argv)) return 1;

    bolo_srand((uint64_t)time(NULL) ^ (uint64_t)getpid());

    /* Clear optimize.log from any previous run so each BrainTest session
     * starts with a fresh diagnostic log. Lua-side writers open with "a"
     * and fall back to cwd when DEBUG_SESSION_DIR is unset, so removing
     * "./optimize.log" matches their target path. */
    remove("optimize.log");

    BrainTestApp app;
    memset(&app, 0, sizeof(app));
    app.overlayFollowBot = -1;  /* force first overlay-texture build */
    app.zoomFactor = 2;
    app.freeCamera = false;
    app.showHUD = false;
    app.speedIndex = DEFAULT_SPEED_INDEX;
    if (optSpeedMs > 0) {
        /* Snap the requested cadence to the closest preset. On a tie between
         * two presets pick the faster one (fewer ms), matching the intent of
         * a benchmark flag that asks to run as fast as the requested value. */
        int best = 0;
        int bestDiff = abs(SPEED_PRESETS[0] - optSpeedMs);
        for (int s = 1; s < NUM_SPEED_PRESETS; s++) {
            int diff = abs(SPEED_PRESETS[s] - optSpeedMs);
            if (diff < bestDiff) {
                bestDiff = diff;
                best = s;
            }
        }
        app.speedIndex = best;
        printf("speed-ms: using %d ms/tick preset\n", SPEED_PRESETS[best]);
    }
    /* Pre-allocate the recording buffers (delta scratchpads etc.) up
     * front; per-frame storage grows on demand inside recordingCapture. */
    recordingInit(&app.recording);

    /* Register the C-side native toggles in the viz registry so
     * they show up alongside brain-registered overlays in the V
     * dialog (one place to find every toggle, one INI to persist
     * them). Cache the indices on the app so number-key handlers
     * and renderers can read/flip in O(1). */
    app.regIdxInfluence = vizRegistryAddNative(
        "Influence",
        "Friendly/hostile territorial influence grid (blue/red)",
        "Reads BrainPathfinder.influence_grid: positive=friendly, "
        "negative=hostile. Stamped per friendly/hostile base + pill.",
        "1", false);
    app.regIdxDanger = vizRegistryAddNative(
        "Danger",
        "Pill danger grid (orange tint, opacity scales with anger)",
        "Reads BrainPathfinder.danger_grid: stamped per hostile/neutral "
        "pill, intensity scales with pill anger.",
        "2", false);
    app.regIdxFrontLine = vizRegistryAddNative(
        "Frontline",
        "Yellow dots where friendly/hostile influence zones meet",
        "Computed from influence_grid sign-flips between adjacent cells.",
        "3", false);
    app.regIdxPath = vizRegistryAddNative(
        "A* / Dijkstra Path",
        "Green polyline of the bot's currently-followed nav path",
        "Traces the active Dijkstra slate (KIND_NORMAL) to the bot's "
        "current goal; falls back to the last A* search.",
        "4", !optProduction);
    app.regIdxFog = vizRegistryAddNative(
        "Fog of war",
        "Dark tint on tiles the bot hasn't observed",
        "Reads BrainPathfinder.map for cells still 0xFF / unknown.",
        "6", false);
    app.regIdxValues = vizRegistryAddNative(
        "Cell values",
        "Print the numeric value on each tile of the active 1/2 grid",
        "Companion to Influence / Danger — only renders at zoom >= 1.",
        "9", false);
    app.regIdxDijkstra = vizRegistryAddNative(
        "Dijkstra heatmap",
        "Live cost-to-every-tile from a Dijkstra slate (green->red)",
        "Reads BrainPathfinder.dij_slates[N] g_cost via "
        "brainPathfinderDijkstraCostAt. Shift+7 cycles slate 0..3.",
        "7", false);
    app.dijViewSlate = 0;
    app.regIdxCostTo = vizRegistryAddNative(
        "Cost-to heatmap",
        "Threaded brainPathfinderCostTo sweep from tank (green->red)",
        "Clones the bot's pathfinder + map, runs cost_to in expanding "
        "rings on a worker thread. Shift+5 lowers danger scale to 0.1.",
        "5", false);
    app.regIdxStratPlace = vizRegistryAddNative(
        "Strat placement",
        "Strategic pill-placement scores (green=bad, red=good, yellow=best)",
        "Heatmap from brain.get_strategic_place_heatmap(): best tiles to "
        "drop a pill given the current map control situation.",
        "8", false);
    /* If any of these came back negative the registry is full or hit a
     * duplicate-id collision — vizFlag would silently no-op forever.
     * Surface it loudly at startup so it's obvious during dev. */
    {
        int idxs[9] = { app.regIdxInfluence, app.regIdxDanger,
                        app.regIdxFrontLine, app.regIdxPath,
                        app.regIdxFog, app.regIdxValues,
                        app.regIdxDijkstra, app.regIdxCostTo,
                        app.regIdxStratPlace };
        for (int i = 0; i < 9; i++) {
            if (idxs[i] < 0) {
                SDL_Log("WARN: native viz registration %d failed; "
                        "the corresponding hotkey will be inert", i);
            }
        }
    }

    app.followBot = (BYTE)optFollow;

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);

    /* Print a symbolized C stack trace on a fatal native exception. The crash
     * file destination is pointed at the debug-session dir once it's known
     * (below); until then a crash lands in the cwd. */
    crashHandlerInstall("BrainTest");

    static const char *aiNames[]   = { "none", "yes", "advantage", "full" };
    static const char *gameNames[] = { "?", "open", "tournament", "strict" };
    fprintf(stderr, "BrainTest - Brain Debug Viewer\n");
    fprintf(stderr, "  Brain:   %s\n", optBrain);
    fprintf(stderr, "  Players: %d\n", optNumPlayers);
    if (optNumTeamSizes > 0) {
        fprintf(stderr, "  Teams:   %d (sizes", optNumTeamSizes);
        for (int t = 0; t < optNumTeamSizes; t++)
            fprintf(stderr, "%s%d", t ? "," : " ", optTeamSizes[t]);
        fprintf(stderr, ")\n");
    } else if (optNumTeams >= 2) {
        fprintf(stderr, "  Teams:   %d\n", optNumTeams);
    } else {
        fprintf(stderr, "  Teams:   FFA\n");
    }
    fprintf(stderr, "  Map:     %s\n", optMap[0] ? optMap : "(built-in Everard Island)");
    fprintf(stderr, "  AI:      %s\n", aiNames[optAI]);
    fprintf(stderr, "  Game:    %s\n", gameNames[optGame]);
    fprintf(stderr, "  Opt:     %s\n", optProduction ? "yes (opt/, debug=false)" : "no (source, debug=true)");

    /* Restore SDL2-style keycode behavior: event.key.key carries the
     * unmodified keycode (Shift+2 → SDLK_2, not SDLK_AT). Without this,
     * every `case SDLK_<digit>:` branch that checks SDL_KMOD_SHIFT
     * inside (e.g. shift+2 pillcontrib cycle, shift+5 low-danger
     * weight, shift+7 dijkstra slate cycle) is silently unreachable on
     * US layouts because SDL3 translates the keycode through the
     * current shift state by default. Must be set BEFORE SDL_Init. */
    SDL_SetHint(SDL_HINT_KEYCODE_OPTIONS, "no_modifiers");

    /* Initialize SDL */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    threadsCreate(FALSE);
    clientMutexCreate();
    langSetup();

    /* Load the process-global preferences document (WinBolo.json) before
     * any prefs access (key bindings below read from it). */
    {
        char prefsPath[FILENAME_MAX];
        char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
        if (prefDir && prefDir[0]) {
            SDL_snprintf(prefsPath, sizeof(prefsPath), "%sWinBolo.json", prefDir);
        } else {
            SDL_snprintf(prefsPath, sizeof(prefsPath), "WinBolo.json");
        }
        SDL_free(prefDir);
        prefsInit(prefsPath);
    }

    /* Create window */
    app.window = SDL_CreateWindow("BrainTest",
                                  DEFAULT_WINDOW_W, DEFAULT_WINDOW_H,
                                  SDL_WINDOW_RESIZABLE);
    if (!app.window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }

    app.renderer = SDL_CreateRenderer(app.window, NULL);
    if (!app.renderer) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(app.window);
        return 1;
    }
    SDL_SetRenderVSync(app.renderer, 1);

    /* Stand up the main-window ImGui context for floating tool
     * panels (shot sim today, more later). The V/panel/pool
     * sub-windows still each have their own context bound to
     * their own SDL window — those are unaffected. */
    mainImGuiInit(app.window, app.renderer);

    /* Wire the brain → registry callback BEFORE the first bot's
     * Lua state is created (otherwise braintest_viz_register
     * calls during brain.open() are silent no-ops).
     * In production mode (--opt), skip viz registration so the brain's
     * viz.register_all() becomes a no-op and overlays don't render. */
    if (!optProduction) brainCoreSetVizRegisterCallback(vizRegisterCallback);
    brainCoreSetPanelRegisterCallback(panelRegisterCallback);
    brainCoreSetShotSimPoiRegisterCallback(shotSimPoiRegisterCallback);
    brainCoreSetVizDetailRegisterCallback(vizDetailRegisterCallback);
    brainCoreSetVizDetailAppendBodyCallback(vizDetailAppendBodyCallback);
    brainCoreSetVizDetailClearCallback(vizDetailClearCallback);
    brainCoreSetYieldCallback(SDL_PumpEvents);
    /* Clear is host-driven now (called once per tick before bot loop
     * via pillContribClearAll), so there's no Lua-side clear binding
     * to wire up. preThinkHook is installed below via the sim-owned
     * serverSimSetBotPreThinkHook once app.sim exists. */
    naPillContribSetBeginPillCallback(pillContribBeginPillCallback);
    naPillContribSetAddTileCallback(pillContribAddTileCallback);
    /* Built-in panel renderer: type "text" → plain unformatted
     * dump. Defined in braintest_panelwindow.cpp so it can call
     * ImGui directly. Per-bot panel modules in
     * brains/<bot>/braintest_panels/ self-register their renderers
     * via static initializers; this just makes sure the fallback
     * always exists. */
    panelTypeRegister("text", panelRenderText);

    /* Load manual-control key bindings from the user's preferences
     * document so manual control matches the main game. */
    loadKeyBindings(&app);

    /* Initialize map view lookup tables */
    mapViewInit();

    /* Build tile atlas — keep the window responsive while SVG tiles rasterize */
    SDL_PumpEvents();
    SDL_Surface *sheet = tileLoaderBuildSheet(16);
    SDL_PumpEvents();
    if (!sheet) {
        fprintf(stderr, "tileLoaderBuildSheet failed\n");
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        return 1;
    }
    app.tilesTex = SDL_CreateTextureFromSurface(app.renderer, sheet);
    SDL_DestroySurface(sheet);
    if (app.tilesTex) {
        SDL_SetTextureScaleMode(app.tilesTex, SDL_SCALEMODE_NEAREST);
    }

    /* Create overlay texture (256x256 RGBA). Force nearest-neighbor
     * scaling — single-pixel markers (frontline yellow dots) get
     * washed out under SDL3's default linear filter when this 256²
     * texture is upscaled to fill the map view. */
    app.overlayTex = SDL_CreateTexture(app.renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_STREAMING, 256, 256);
    if (app.overlayTex)
        SDL_SetTextureScaleMode(app.overlayTex, SDL_SCALEMODE_NEAREST);

    /* -loadsession: peek the recording's header so the sim is created with the
     * recorded MAP and bot count (so pill/base counts + per-bot overlay buffers
     * line up with what we'll patch in during playback). The map name maps to
     * data/maps/<name>.map unless the user passed an explicit -map. */
    char loadSessionBtr[1200] = "";
    char loadSessionMapName[64] = "";
    const bool optMapExplicit = (optMap[0] != '\0');   /* -map given */
    if (optLoadSession[0]) {
        SDL_snprintf(loadSessionBtr, sizeof(loadSessionBtr), "%s/%s",
                     optLoadSession, BRAINREC_FILENAME);
        char mapName[64] = ""; int recBots = 1;
        if (btPeekSession(loadSessionBtr, mapName, &recBots, true)) {
            SDL_strlcpy(loadSessionMapName, mapName, sizeof(loadSessionMapName));
            /* The session's own map (BRAINREC_MAP_FILENAME) is tried first,
             * below; this file is the fallback for a recording made before
             * the recorder saved one. */
            if (!optMap[0] && mapName[0])
                SDL_snprintf(optMap, sizeof(optMap), "data/maps/%s.map", mapName);
            if (recBots > 0) optNumPlayers = recBots;
            fprintf(stderr, "Load session: map '%s', %d bot(s) from %s\n",
                    mapName, recBots, loadSessionBtr);
        } else {
            fprintf(stderr, "Load session: '%s' is not a loadable brainrec.btr "
                            "(missing / wrong version)\n", loadSessionBtr);
            loadSessionBtr[0] = '\0';
        }
    }

    /* Load map */
    SDL_PumpEvents();
    bool mapLoaded = false;
    /* A recording's bases have no positions in its frames, so they come from
     * the map loaded here. The map the session saved beside its .btr is the
     * one it was played on, and loads without mapRead's recentre, so it
     * lines up with the recorded terrain. An explicit -map still wins. */
    if (loadSessionBtr[0] && !optMapExplicit) {
        BYTE *smap = (BYTE *)malloc(MAP_COMPRESSED_MAX_SIZE);
        int slen = smap ? brainRecReadSessionMap(optLoadSession, smap, MAP_COMPRESSED_MAX_SIZE) : 0;
        if (slen > 0) {
            app.sim = serverSimCreateCompressed(smap, slen,
                                                loadSessionMapName[0] ? loadSessionMapName : "Session map",
                                                optGame, false, 0, -1);
            mapLoaded = (app.sim != NULL);
            fprintf(stderr, "Load session: %s map from %s/%s\n",
                    mapLoaded ? "loaded the" : "could not read the",
                    optLoadSession, BRAINREC_MAP_FILENAME);
        }
        free(smap);
    }
    if (!mapLoaded && optMap[0]) {
        app.sim = serverSimCreate(optMap, optGame, false, 0, -1);
        mapLoaded = (app.sim != NULL);
        if (!mapLoaded) {
            fprintf(stderr, "Failed to load map '%s'\n", optMap);
        }
    }
    if (!mapLoaded && loadSessionBtr[0]) {
        fprintf(stderr, "Load session: no map for '%s' (no %s in the session "
                        "and no %s). Using Everard Island: the bases are "
                        "Everard's and will not match the recorded terrain.\n",
                loadSessionMapName, BRAINREC_MAP_FILENAME,
                optMap[0] ? optMap : "data/maps file");
    }
    if (!mapLoaded) {
        BYTE emap[6000] = E_MAP;
        app.sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", optGame, false, 0, -1);
        if (app.sim == NULL) {
            fprintf(stderr, "serverSimCreateCompressed failed\n");
            return 1;
        }
    }
    /* braintest is a local headless sim — no lobby, run immediately.
     * cfg.skipLobby drives SetLobbyEnabled(false) + StartGame inside
     * serverInstanceStartup; the manual StartGame later in this
     * function is dropped accordingly. */
    {
        ServerInstanceConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.acceptRemoteClients = false;
        cfg.skipLobby           = true;
        serverInstanceStartup(app.sim, &cfg);
    }
    app.simValid = true;

    /* Calculate map bounds */
    calcMapBounds(&app);
    app.viewCenterX = ((app.mapMinX + app.mapMaxX) / 2) << 8;
    app.viewCenterY = ((app.mapMinY + app.mapMaxY) / 2) << 8;

    /* Add bots.  Default to 2 brain dispatch threads — enough parallelism
     * for most maps without over-subscribing the CPU. Override with
     * -threads N (workers + producer). */
    {
        int desired_threads = (optThreads > 0) ? optThreads : 2;
        int cores = SDL_GetNumLogicalCPUCores();
        if (desired_threads > cores) desired_threads = cores;
        if (!botManagerInit(desired_threads)) {
            fprintf(stderr, "botManagerInit failed\n");
            return 1;
        }
        serverSimRequestBotThreads(app.sim, desired_threads);
        /* --no-bot-kill: hand bots an uncapped think budget so the deadline
         * count hook never fires — each runs its full tier every tick (the tick
         * just takes longer) instead of being aborted mid-think and throttled. */
        if (optNoBotKill) botManagerSetSlowMoDebug(1);
        /* --brain-model-kill needs the JIT off (the hook must fire). */
        luaBrainSetDefaultJitOff(botManagerGetModelKillOn());
    }
    /* Pre-think hook needs the per-sim BotManager; install it now that
     * app.sim exists. Bots have not been added yet, so no tick can fire
     * before this returns. */
    serverSimSetBotPreThinkHook(app.sim, preThinkHook);
    /* BrainTest defaults to debug-mode brains: viz-supporting code
     * runs, brain loads from un-stripped source. Toggle with 'B' at
     * runtime to feel production perf without reloading.
     *
     * --opt CLI flag flips the default off so bots load from stripped
     * opt/ source with BRAIN_DEBUG_MODE=false — true production feel. */
    serverSimSetBotDefaultDebugMode(app.sim, !optProduction);
    /* Effective profiling flags.
     * - Memory profiling (Y panel + slow-tick warnings): on by default
     *   in dev mode (no --opt), opt-in via --profile in --opt mode.
     * - File-writing profile logs (performance.ticks.log,
     *   optimize.log): ONLY when --profile-log is explicitly passed.
     *   Used to auto-enable in dev mode too, which silently wrote
     *   tens of MB per game during normal BrainTest use. */
    int effProfile    = (!optProduction) || optProfile    || optProfileLog;
    int effProfileLog = optProfileLog;
    /* JSONL behavior trace: dev mode = on, --opt = off unless --log-json. */
    int effLogJson    = (!optProduction) || optLogJson;
    /* Pool-viz: keep BrainTest's prior behavior — on whenever it profile-logs
     * (debug-mode dev runs already force it on inside the handler), so the "P"
     * replay window has pool-breakdown data. */
    luaBrainsSetProfile(effProfile, effProfileLog, /*pool_viz*/ effProfileLog);
    luaBrainsSetInstrProfile(optInstrProfile);
    luaBrainsSetLogJson(effLogJson);
    /* Dev tool: brains run unsandboxed unless --safe-brains is passed. */
    luaBrainsSetAllowUnsafe(!optSafeBrains);
    if (optRunScript[0])
        luaBrainsSetRunScript(optRunScript);
    char brainPath[1024];
    /* ── Per-run session directory ─────────────────────────────────────
     * debug_sessions/<YYYYMMDD_HHMMSS>/ — created when EITHER --profile-log
     * OR --log-json is on. Bots' Lua DEBUG_SESSION_DIR global points here
     * so optimize.log, performance.ticks.log, brain_p<N>.jsonl, and
     * goal_player<N>.log all land in this run's folder. Sortable
     * alphabetically gives time-of-run order in `ls`. Skipped entirely
     * when no log destination is enabled so non-logging runs don't leave
     * stray empty folders behind. */
    char g_sessionDir[FILENAME_MAX] = "";
    if (effProfileLog || effLogJson) {
        time_t t = time(NULL);
        struct tm tmv;
#ifdef _WIN32
        localtime_s(&tmv, &t);
#else
        localtime_r(&t, &tmv);
#endif
        char ts[32];
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmv);
        /* Optional "_<label>" suffix from WINBOLO_BRAINDBG_LABEL, same as
         * the dedicated server's recordings (server_lifecycle.c), so a
         * launcher bat's sessions are self-identifying in the O browser.
         * Sanitized to [A-Za-z0-9_-]. */
        char label[48] = "";
        const char *lbl = SDL_getenv("WINBOLO_BRAINDBG_LABEL");
        if (lbl && *lbl) {
            size_t j = 1;
            label[0] = '_';
            for (size_t i = 0; lbl[i] && j + 1 < sizeof label; i++) {
                char c = lbl[i];
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-')
                    label[j++] = c;
            }
            label[j] = '\0';
            if (j == 1) label[0] = '\0';
        }
        SDL_snprintf(g_sessionDir, sizeof(g_sessionDir),
                     "debug_sessions/%s%s", ts, label);
        if (!SDL_CreateDirectory(g_sessionDir)) {
            SDL_Log("WARN: couldn't create %s (%s) — falling back to cwd",
                    g_sessionDir, SDL_GetError());
            g_sessionDir[0] = '\0';
        } else {
            fprintf(stderr, "  Session dir: %s\n", g_sessionDir);
        }
    }
    /* Land any later crash trace in the session dir (cwd if none). */
    crashHandlerSetOutputDir(g_sessionDir[0] ? g_sessionDir : NULL);
    /* [ALLY-AUDIT] durable log — <sessionDir>/ally_audit.log — and the SDL
     * log tee that mirrors players.c mutation lines into it. */
    allyAuditOpen(g_sessionDir);
    if (g_allyAuditFile) {
        fprintf(stderr, "  Ally audit: %s/ally_audit.log\n",
                g_sessionDir[0] ? g_sessionDir : ".");
    }
    /* When --record-panels is on, per-panel JSON snapshots go in a
     * panels/ subfolder of the session dir. */
    if (g_panelRecordEnabled && g_sessionDir[0]) {
        SDL_snprintf(g_panelRecordDir, sizeof(g_panelRecordDir),
                     "%s/panels", g_sessionDir);
        if (!SDL_CreateDirectory(g_panelRecordDir)) {
            SDL_Log("WARN: couldn't create %s — panel recording disabled (%s)",
                    g_panelRecordDir, SDL_GetError());
            g_panelRecordEnabled = false;
            g_panelRecordDir[0] = '\0';
        } else {
            fprintf(stderr, "  Panel recording: %s\n", g_panelRecordDir);
        }
    }

    if (findBrainScript(optBrain, brainPath, sizeof(brainPath))) {
        fprintf(stderr, "  Brain script: %s\n", brainPath);
        poolRenderPickDir(brainPath);
        /* Extract brain dir basename ("brains/GoalHunter" or
         * "brains/GoalHunter/init.lua" -> "GoalHunter") so the
         * panel-register callback can namespace types with it. */
        char brainName[64] = "";
        {
            const char *src = optBrain;
            const char *last_slash = src;
            for (const char *p = src; *p; p++) {
                if (*p == '/' || *p == '\\') last_slash = p + 1;
            }
            SDL_snprintf(brainName, sizeof(brainName), "%s", last_slash);
            /* Strip ".lua" if the user pointed at a file. */
            size_t bl = strlen(brainName);
            if (bl > 4 && SDL_strcasecmp(brainName + bl - 4, ".lua") == 0) {
                brainName[bl - 4] = '\0';
            }
            /* Drop a trailing slash or '/init' if either snuck in. */
            bl = strlen(brainName);
            if (bl > 0 && (brainName[bl-1] == '/' || brainName[bl-1] == '\\'))
                brainName[bl-1] = '\0';
        }
        /* Strip a trailing version suffix ("GoalHunter_1.6" -> "GoalHunter")
         * so panel-type namespacing ("<brain>:<type>") matches the renderers'
         * fixed "GoalHunter:" prefix across the versioned brain dirs from the
         * 1.0/1.5 split. Only strips when the chars after the last '_' are
         * version-like (start with a digit), so a brain whose real name
         * contains an underscore is left alone. Also keeps the namespaced type
         * within PANEL_REG_TYPE_MAX, which was truncating "GoalHunter_1.6:
         * pool_grid" to "...pool_gri". */
        {
            char *us = NULL;
            for (char *p = brainName; *p; p++) if (*p == '_') us = p;
            if (us && us[1] >= '0' && us[1] <= '9') *us = '\0';
        }
        /* -bot-init: per-player-id brain/init.lua paths (+ optional [arg]). Every
         * id defaults to the resolved brainPath with an empty init table; the
         * spec overrides the ids it names. Shared parser/semantics with
         * winbolods. */
        BotInitSlot botInit[MAX_TANKS];
        for (int i = 0; i < MAX_TANKS; i++) {
            SDL_snprintf(botInit[i].path, sizeof(botInit[i].path), "%s", brainPath);
            scnTableClear(&botInit[i].init);
            botInit[i].arg[0] = '\0';
            botInit[i].name[0] = '\0';
            botInit[i].covered = 0;
        }
        if (optBotInit[0] &&
            !luaBrainsParseBotInitSpec(optBotInit, botInit, MAX_TANKS)) {
            fprintf(stderr, "  WARNING: -bot-init spec rejected; using -brain '%s' for all bots\n",
                    brainPath);
        }
        for (int i = 0; i < optNumPlayers; i++) {
            char name[32];
            SDL_snprintf(name, sizeof(name), "Bot %d", i);
            /* Tag the panel-register callback for this bot's brain.open(). */
            g_currentInitBot = i;
            SDL_snprintf(g_currentInitBrainName,
                         sizeof(g_currentInitBrainName), "%s", brainName);
            /* This bot's init table and resolved brain path go down the
             * create call, so each bot gets its own. */
            if (botInit[i].covered) {
                char initText[256];
                scnTableFormat(&botInit[i].init, initText, sizeof(initText));
                fprintf(stderr, "  Bot %d: -bot-init brain '%s'%s%s\n", i, botInit[i].path,
                        initText[0] ? " init=" : "", initText);
            }
            SDL_PumpEvents(); /* keep window responsive during brain.open() */
            /* No team in the add: -teams places these bots through
             * serverSimSetTeamBatch below, once the whole set is in. */
            bool ok = serverSimCreateBot(app.sim, (BYTE)i, botInit[i].path, name,
                                       optAI, optGame, false, 0, &botInit[i].init);
            SDL_PumpEvents();
            g_currentInitBot = -1;
            g_currentInitBrainName[0] = '\0';
            if (ok) app.numBots++;
        }
        fprintf(stderr, "  Added %d bots\n", app.numBots);
        if (optNumTeamSizes > 0) {
            /* Explicit per-team sizes: contiguous blocks. First optTeamSizes[0]
             * bots -> team 1, next optTeamSizes[1] -> team 2, etc. */
            int bot = 0;
            for (int t = 0; t < optNumTeamSizes; t++) {
                for (int k = 0; k < optTeamSizes[t] && bot < optNumPlayers; k++) {
                    serverSimSetTeamBatch(app.sim, (BYTE)bot, (BYTE)(t + 1));
                    bot++;
                }
            }
            serverSimReapplyTeamAlliances(app.sim);
            fprintf(stderr, "  Assigned %d bots to %d teams (sizes",
                    optNumPlayers, optNumTeamSizes);
            for (int t = 0; t < optNumTeamSizes; t++)
                fprintf(stderr, "%s%d", t ? "," : " ", optTeamSizes[t]);
            fprintf(stderr, ")\n");
        } else if (optNumTeams >= 2) {
            for (int i = 0; i < optNumPlayers; i++) {
                serverSimSetTeamBatch(app.sim, (BYTE)i,
                                      (BYTE)((i % optNumTeams) + 1));
            }
            serverSimReapplyTeamAlliances(app.sim);
            fprintf(stderr, "  Assigned %d bots to %d teams (round-robin)\n",
                    optNumPlayers, optNumTeams);
        }
        /* Redo the start placement now the roster and its teams are final.
         * The batch pass at round start ran before any bot was added, so
         * every one of them fell back to the team-blind per-player pick and
         * rivals could land on adjacent squares. No-op unless running. */
        serverSimReassignStarts(app.sim);
        /* Publish the per-run session dir to each bot's Lua state so the
         * brain's optimize.log + performance.ticks.log writers land
         * inside debug_sessions/<ts>/ instead of cwd. Forward-slashes so
         * the path works for Lua's io.open under both Windows and bash
         * harnesses. */
        if (g_sessionDir[0]) {
            for (int i = 0; i < optNumPlayers; i++) {
                if (serverSimIsBot(app.sim, (BYTE)i)) {
                    serverSimBotSetLuaGlobalString(app.sim, (BYTE)i,
                                                   "DEBUG_SESSION_DIR",
                                                   g_sessionDir);
                    /* Tell the brain the SAME index BrainTest uses for the HUD
                     * "Bot: N" / Copy reference (= followBot, the tank slot), so
                     * its print2_bot<N>.log filename matches what you copy.
                     * (The brain's own player_number can differ in this harness,
                     * which made the copied "botN" not match the log file.) */
                    char setIdx[48];
                    SDL_snprintf(setIdx, sizeof(setIdx), "_G.BT_BOT_INDEX=%d", i);
                    serverSimBotExecLua(app.sim, (BYTE)i, setIdx);
                }
            }
        }
        /* -victim_ids: stamp _BT_VICTIM=true on each listed bot. The
         * brain's victim hook decides what to do with it (LGM dispatch,
         * pill drop, tank parking, etc.) to facilitate testing of the
         * non-victim bots. */
        for (int i = 0; i < optNumPlayers; i++) {
            if (optVictim[i] && serverSimIsBot(app.sim, (BYTE)i)) {
                serverSimBotExecLua(app.sim, (BYTE)i, "_G._BT_VICTIM=true");
                fprintf(stderr, "  Bot %d: victim mode\n", i);
            }
        }
    } else {
        fprintf(stderr, "  WARNING: Brain script not found: %s\n", optBrain);
    }

    /* In production mode (--opt), force all overlays off regardless of
     * what imgui.ini persisted from previous debug sessions. */
    if (optProduction) {
        for (int i = 0; i < vizRegistryCount(); i++) {
            VizRegistryEntry *e = vizRegistryGetMutable(i);
            if (e) e->is_on = false;
        }
    }

    /* Create debug pathfinder for click-to-cost queries */
    app.debugPF = brainPathfinderCreate();
    if (!app.debugPF) {
        fprintf(stderr, "WARNING: failed to create debug pathfinder\n");
    }

    fprintf(stderr, "  Map bounds: (%d,%d)-(%d,%d)\n",
            app.mapMinX, app.mapMinY, app.mapMaxX, app.mapMaxY);

    /* -loadsession: now that the sim, bots (panels + viz registered), and the
     * recording buffer all exist, read the brainrec.btr into the recording and
     * jump into paused playback at the last frame. */
    if (loadSessionBtr[0]) {
        int n = btLoadSession(&app, loadSessionBtr);
        if (n > 0) {
            if (optFollow < 0) app.followBot = 0;
            fprintf(stderr, "Load session: %d frames loaded — playback ready.\n", n);
            /* Title bar names the loaded session (its dir name, e.g.
             * 20260831_000722_1_16v17) — the progress bar left it saying
             * "Loading recording... 100%", and with several BrainTest windows
             * open there was no way to tell which replay was which. */
            {
                char dir[1024];
                strncpy(dir, optLoadSession, sizeof dir - 1);
                dir[sizeof dir - 1] = '\0';
                size_t len = strlen(dir);
                while (len > 0 && (dir[len - 1] == '/' || dir[len - 1] == '\\'))
                    dir[--len] = '\0';
                const char *base = dir;
                for (const char *p = dir; *p; p++)
                    if (*p == '/' || *p == '\\') base = p + 1;
                char title[1200];
                SDL_snprintf(title, sizeof title, "BrainTest - %s  (%d frames)",
                             *base ? base : dir, n);
                SDL_SetWindowTitle(app.window, title);
            }
            if (g_playbackAutoplay) {
                app.playbackFrame = 0;   /* start at the beginning … */
                app.paused        = false;/* … and play straight through (headless verify) */
                fprintf(stderr, "Load session: --playback-autoplay — playing from frame 0.\n");
            }
        } else {
            fprintf(stderr, "Load session: failed to load frames from %s\n", loadSessionBtr);
            SDL_SetWindowTitle(app.window, "BrainTest");  /* clear "Loading..." */
        }
    }

    /* Main loop */
    Uint64 lastTickTime = SDL_GetTicks();
    const bool *keystate = SDL_GetKeyboardState(NULL);
    bool autoPauseDone = false;
    bool firstBrainSeeded = false;
    bool prevPaused = false;

    while (!appQuit) {
        /* Process events */
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            /* Forward to the main window's ImGui context for the
             * floating tool panels (shot sim etc). Internal window-id
             * gate makes this a no-op for events aimed elsewhere. */
            mainImGuiProcessEvent(&ev);
            /* Forward to V dialog's ImGui context (no-op if not init). */
            vizWindowProcessEvent(&ev);
            /* Same for P (panels) dialog. */
            panelWindowProcessEvent(&ev);
            /* Same for every per-bot custom window. */
            botWindowProcessEvent(&ev);
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                appQuit = TRUE;
                break;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
                SDL_Window *evWin = SDL_GetWindowFromEvent(&ev);
                if (evWin == app.window) {
                    appQuit = TRUE;
                } else if (evWin == app.vizWindow) {
                    vizWindowClearFocus();   /* drop filter focus on close */
                    SDL_HideWindow(app.vizWindow);
                } else if (evWin == app.panelWindow) {
                    SDL_HideWindow(app.panelWindow);
                }
                break;
            }

            case SDL_EVENT_KEY_UP: {
                /* Manual control: translate the user's configured
                 * Bolo key bindings (loaded from WinBolo.ini) into
                 * role names and forward releases to the brain. */
                if (!app.manualControl) break;
                const char *role = keyToRole(&app, ev.key.scancode);
                if (role) {
                    char buf[128];
                    SDL_snprintf(buf, sizeof(buf),
                        "if brain and brain.manual_key then "
                        "brain.manual_key('%s',false) end", role);
                    serverSimBotExecLua(app.sim, app.followBot, buf);
                }
                break;
            }

            case SDL_EVENT_KEY_DOWN:
                /* Manual control: same as above, for key presses.
                 * We do this BEFORE the repeat check + switch below
                 * so a held key keeps re-asserting the keystate at
                 * SDL's autorepeat rate (close enough to 'held') and
                 * so e.g. the user's configured Shoot key doesn't
                 * trigger a BrainTest hotkey for the same scancode. */
                if (app.manualControl) {
                    const char *role = keyToRole(&app, ev.key.scancode);
                    if (role) {
                        char buf[128];
                        SDL_snprintf(buf, sizeof(buf),
                            "if brain and brain.manual_key then "
                            "brain.manual_key('%s',true) end", role);
                        serverSimBotExecLua(app.sim, app.followBot, buf);
                        /* Suppress BrainTest hotkey conflict — the
                         * configured key has been consumed by the
                         * brain. */
                        break;
                    }
                    /* Manual build-type selection: number keys 1-5 pick the
                     * build the click-to-build uses (Trees/Road/Wall/Pill/Mine),
                     * matching the Bolo build menu. Forwarded to the brain so the
                     * HUD highlight + the on_click build stay in sync. */
                    int bsel = 0;
                    switch (ev.key.scancode) {
                    case SDL_SCANCODE_1: bsel = 1; break;
                    case SDL_SCANCODE_2: bsel = 2; break;
                    case SDL_SCANCODE_3: bsel = 3; break;
                    case SDL_SCANCODE_4: bsel = 4; break;
                    case SDL_SCANCODE_5: bsel = 5; break;
                    default: break;
                    }
                    if (bsel) {
                        char buf[96];
                        SDL_snprintf(buf, sizeof(buf),
                            "if brain and brain.manual_set_build then "
                            "brain.manual_set_build(%d) end", bsel);
                        serverSimBotExecLua(app.sim, app.followBot, buf);
                        break;
                    }
                }
                if (ev.key.repeat) {
                    break;
                }
                /* Skip BrainTest hotkeys while a text field is being
                 * edited: the V dialog's filter (its own ImGui
                 * context) or any text input in the main ImGui
                 * context, e.g. the O (Load Session) filter box --
                 * typing an 's' there used to open the S window. */
                if (vizWindowWantsTextInput() || mainImGuiWantsTextInput()) {
                    break;
                }
                switch (ev.key.key) {
                case SDLK_SPACE:
                    app.paused = !app.paused;
                    break;
                case SDLK_TAB: {
                    /* Cycle to next active bot (Shift+Tab = previous).
                     * Reset pill-contrib selection — the per-bot pill list
                     * is different for the new bot, so the old cycle index
                     * would be meaningless (or out of range). */
                    int step = (ev.key.mod & SDL_KMOD_SHIFT) ? (MAX_TANKS - 1) : 1;
                    for (int tries = 0; tries < MAX_TANKS; tries++) {
                        app.followBot = (app.followBot + step) % MAX_TANKS;
                        if (serverSimIsBot(app.sim, app.followBot)) break;
                    }
                    app.pillContribSel = 0;
                    break;
                }
                case SDLK_F:
                    app.freeCamera = !app.freeCamera;
                    break;
                case SDLK_B: {
                    /* Toggle BRAIN_DEBUG_MODE on every active bot. Lets
                     * the user feel production perf without reloading
                     * the brain. Notes:
                     *   - Brain source loaded at construction stays
                     *     un-stripped in BrainTest, so this only flips
                     *     the runtime gate around `if BRAIN_DEBUG_MODE`
                     *     blocks (and any code branching on the global).
                     *   - Stripped allocations / overlays in opt/ are
                     *     not reachable from this build at all. */
                    bool now_on = serverSimToggleAllBrainDebugMode(app.sim);
                    fprintf(stderr, "BRAIN_DEBUG_MODE = %s\n",
                            now_on ? "true" : "false");
                    break;
                }
                case SDLK_H:
                    app.showHUD = !app.showHUD;
                    break;
                case SDLK_1:
                    vizFlagFlip(app.regIdxInfluence);
                    app.overlayDirty = true;
                    break;
                case SDLK_2:
                    if ((ev.key.mod & SDL_KMOD_SHIFT) && (ev.key.mod & SDL_KMOD_CTRL)) {
                        /* ctrl-shift-2: dedicated off switch (no
                         * cycling through every pill to reach 0). */
                        app.pillContribSel = 0;
                    } else if (ev.key.mod & SDL_KMOD_SHIFT) {
                        /* shift-2: cycle through pill_contrib overlays
                         * for the currently-followed bot, one pill at a
                         * time. Wraps via 0 (off) so the user can return
                         * to a clean view between cycles. */
                        int n = pillContribCount(app.followBot);
                        app.pillContribSel++;
                        if (app.pillContribSel > n) app.pillContribSel = 0;
                    } else {
                        vizFlagFlip(app.regIdxDanger);
                        app.overlayDirty = true;
                    }
                    break;
                case SDLK_3:
                    vizFlagFlip(app.regIdxFrontLine);
                    app.overlayDirty = true;
                    break;
                case SDLK_4:
                    vizFlagFlip(app.regIdxPath);
                    app.overlayDirty = true;
                    break;
                case SDLK_5: {
                    /* If a worker is still running, treat 5 as a stop.
                     * Otherwise toggle the overlay; on enable, kick off
                     * a fresh sweep from the tank. Shift+5 = lower
                     * danger weighting (matches pill-cost estimator). */
                    if (app.costToThread) {
                        app.costToAbort = true;
                        SDL_WaitThread(app.costToThread, NULL);
                        app.costToThread = NULL;
                        break;
                    }
                    vizFlagFlip(app.regIdxCostTo);
                    if (vizFlag(app.regIdxCostTo)) {
                        bool lowDanger = (ev.key.mod & SDL_KMOD_SHIFT) != 0;
                        startCostToHeatmap(&app, lowDanger);
                    }
                    break;
                }
                case SDLK_6:
                    vizFlagFlip(app.regIdxFog);
                    break;
                case SDLK_7:
                    /* Shift+7 cycles which slate (0..3) the heatmap
                     * reads from; plain 7 toggles the overlay. */
                    if (ev.key.mod & SDL_KMOD_SHIFT) {
                        app.dijViewSlate = (app.dijViewSlate + 1) % 4;
                    } else {
                        vizFlagFlip(app.regIdxDijkstra);
                    }
                    break;
                case SDLK_8:
                    vizFlagFlip(app.regIdxStratPlace);
                    if (!vizFlag(app.regIdxStratPlace)) {
                        SDL_free(app.stratPlaceText);
                        app.stratPlaceText = NULL;
                    }
                    break;
                case SDLK_9:
                    vizFlagFlip(app.regIdxValues);
                    break;
                case SDLK_0: {
                    /* Clear every native row in one shot. */
                    int natives[9] = {
                        app.regIdxInfluence, app.regIdxDanger,
                        app.regIdxFrontLine, app.regIdxPath,
                        app.regIdxFog,       app.regIdxValues,
                        app.regIdxDijkstra,  app.regIdxCostTo,
                        app.regIdxStratPlace,
                    };
                    SDL_free(app.stratPlaceText);
                    app.stratPlaceText = NULL;
                    for (int i = 0; i < 9; i++) {
                        VizRegistryEntry *e = vizRegistryGetMutable(natives[i]);
                        if (e) e->is_on = false;
                    }
                    app.overlayDirty = true;
                    break;
                }
                case SDLK_EQUALS:
                case SDLK_KP_PLUS:
                    if (app.zoomFactor < MAX_ZOOM) app.zoomFactor++;
                    break;
                case SDLK_MINUS:
                case SDLK_KP_MINUS:
                    if (app.zoomFactor > MIN_ZOOM) app.zoomFactor--;
                    break;
                case SDLK_V: {
                    /* Show V dialog (lazy-create on first press). */
                    if (vizWindowWantsTextInput()) break;
                    if (!app.vizWindow) {
                        app.vizWindow = SDL_CreateWindow("BrainTest – Visualizations",
                                                         900, 700,
                                                         SDL_WINDOW_RESIZABLE);
                        if (app.vizWindow) {
                            app.vizRenderer = SDL_CreateRenderer(app.vizWindow, NULL);
                            if (app.vizRenderer) {
                                vizWindowInit(app.vizWindow, app.vizRenderer);
                            } else {
                                SDL_DestroyWindow(app.vizWindow);
                                app.vizWindow = NULL;
                            }
                        }
                    } else if (SDL_GetWindowFlags(app.vizWindow) & SDL_WINDOW_HIDDEN) {
                        SDL_ShowWindow(app.vizWindow);
                        SDL_RaiseWindow(app.vizWindow);
                    } else {
                        vizWindowClearFocus();   /* drop filter focus on close */
                        SDL_HideWindow(app.vizWindow);
                    }
                    break;
                }
                case SDLK_X:
                    /* Bare-screen mode: short-circuit all viz overlays
                     * except hud_resources. Pressing X again restores. */
                    app.vizSuppressActive = !app.vizSuppressActive;
                    break;
                case SDLK_S:
                    /* Toggle the shot-simulator panel. Closing the
                     * panel also clears any armed pick mode (handled
                     * inside shotSimPanelToggle). */
                    shotSimPanelToggle();
                    break;
                case SDLK_D:
                    /* Toggle the viz-detail inspector panel — lists
                     * every clickable map primitive the brain has
                     * registered this tick with read-only multiline
                     * bodies you can copy from. Click a header to
                     * highlight that primitive on the map; click the
                     * primitive on the map to scroll/expand its
                     * entry here. */
                    vizDetailWindowToggle();
                    break;
                case SDLK_M: {
                    /* Manual control hijacks the keyboard (Space = Shoot)
                     * and only makes sense against the live sim — don't let
                     * it turn on while reviewing recorded history. */
                    if (!app.manualControl && app.playbackMode) {
                        break;
                    }
                    app.manualControl = !app.manualControl;
                    /* Notify the brain via the optional hook. Brains
                     * that don't implement Brain.set_manual_mode just
                     * ignore the call. */
                    char buf[96];
                    SDL_snprintf(buf, sizeof(buf),
                        "if brain and brain.set_manual_mode then "
                        "brain.set_manual_mode(%d) end",
                        app.manualControl ? 1 : 0);
                    serverSimBotExecLua(app.sim, app.followBot, buf);
                    break;
                }
                case SDLK_F1:
                    app.showShortcuts = !app.showShortcuts;
                    break;
                case SDLK_O:
                    /* Load-session browser: pick a winbolods recording to replay
                     * (relaunches BrainTest). Rescan on open. */
                    g_showLoadBrowser = !g_showLoadBrowser;
                    if (g_showLoadBrowser) scanSessions();
                    break;
                case SDLK_LEFTBRACKET:
                case SDLK_RIGHTBRACKET: {
                    /* Walk a long recording one segment at a time: ] loads the
                     * next _part<X>of<N> (or, off the end, the next 3-minute
                     * block's first part), [ the previous one. Only meaningful
                     * while replaying, and the list is rescanned first so a
                     * split that finished after launch is picked up. */
                    if (!optLoadSession[0]) break;
                    scanSessions();
                    int segDir = (ev.key.key == SDLK_RIGHTBRACKET) ? +1 : -1;
                    int seg = loadBrowserFindSegment(g_sessionList, g_sessionCount,
                                                     optLoadSession, segDir);
                    if (seg >= 0) relaunchWithSession(g_sessionList[seg].dir);
                    else fprintf(stderr, "No %s segment for %s\n",
                                 segDir > 0 ? "next" : "previous", optLoadSession);
                    break;
                }
                case SDLK_L:
                    /* L: HUD layout edit toggle (locking saves) — edit mode also
                     *    labels every HUD overlay with its viz id.
                     * Shift+L: toggle labelling of ALL map-based (non-HUD)
                     *    overlays (the label_overlays viz layer). */
                    if (ev.key.mod & SDL_KMOD_SHIFT) {
                        int idx = vizRegistryFind("label_overlays");
                        if (idx >= 0) { vizFlagFlip(idx); app.overlayDirty = true; }
                    } else {
                        g_hudEdit = !g_hudEdit;
                        if (!g_hudEdit) { hudLayoutSave(); g_hudDrag = -1; }
                    }
                    break;
                case SDLK_R:
                    /* Shift+R: reset all HUD overlay positions back to the brain
                     * defaults (destructive — confirm first). Moved off Shift+L,
                     * which now toggles map-overlay labels. */
                    if (ev.key.mod & SDL_KMOD_SHIFT) {
                        const SDL_MessageBoxButtonData btns[] = {
                            { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT
                              | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel" },
                            { 0, 1, "Reset" },
                        };
                        const SDL_MessageBoxData mbd = {
                            SDL_MESSAGEBOX_WARNING, app.window,
                            "Reset HUD layout",
                            "Reset all HUD overlay positions back to the brain defaults?",
                            (int)SDL_arraysize(btns), btns, NULL
                        };
                        int btn = -1;
                        if (SDL_ShowMessageBox(&mbd, &btn) && btn == 1) {
                            for (int i = 0; i < HUD_MAX_VIZ; i++) g_hudOff[i].set = false;
                            g_hudDrag = -1;
                            hudLayoutSave();   /* truncates the file to empty */
                        }
                    }
                    break;
                case SDLK_ESCAPE:
                    appQuit = TRUE;
                    break;
                case SDLK_END:
                    /* Jump back to live (latest tick), exit playback. */
                    app.playbackMode  = false;
                    app.scrubbing     = false;
                    app.playbackFrame = (app.recording.count > 0)
                        ? app.recording.count - 1 : 0;
                    break;
                case SDLK_HOME:
                    /* Jump to start of recording, stay in playback. */
                    if (app.recording.count > 0) {
                        app.playbackMode  = true;
                        app.playbackFrame = 0;
                    }
                    break;
                case SDLK_COMMA:
                    /* Step exactly one frame back. The SDLK_DOWN switch
                     * already early-outs on ev.key.repeat above so a
                     * held key is one press = one frame. Auto-pauses
                     * + enters playback so the scheduler doesn't fight
                     * the manual step.
                     *
                     * Entering playback from live: anchor playbackFrame
                     * at the latest tick first so the FIRST `,` actually
                     * steps back one tick (without this it'd just
                     * trigger playback at frame 0). */
                    if (app.recording.count > 0) {
                        if (!app.playbackMode) {
                            app.playbackFrame = app.recording.count - 1;
                        }
                        app.playbackMode = true;
                        app.paused       = true;
                        app.scrubbing    = false;
                        if (app.playbackFrame > 0) app.playbackFrame--;
                    }
                    break;
                case SDLK_PERIOD:
                    /* Step one frame forward. If we're already at the
                     * latest recorded frame (or the recording is
                     * empty) advance the LIVE sim by one tick instead
                     * — that way `.` keeps working past the end of
                     * history as a single-tick step. Stays paused
                     * after either case. */
                    app.scrubbing = false;
                    if (app.recording.count > 0
                        && app.playbackFrame + 1 < app.recording.count) {
                        app.playbackMode = true;
                        app.paused       = true;
                        app.playbackFrame++;
                    } else {
                        /* Past the end (or empty) → step live. */
                        app.playbackMode = false;
                        app.paused       = true;
                        appTick(&app);
                        app.playbackFrame = app.recording.count > 0
                            ? app.recording.count - 1 : 0;
                    }
                    break;
                default: {
                    /* Last-chance dispatch: bot-defined panel
                     * shortcuts. Built-in keys have already had
                     * their case-arms handled above; whatever
                     * lands here might be a single letter a bot
                     * registered. We only consider plain
                     * single-letter keys (no modifiers) and only
                     * panels owned by the currently-followed bot
                     * — different bot's shortcuts shouldn't fire
                     * when you're watching this one. */
                    SDL_Keycode k = ev.key.key;
                    if (ev.key.mod &
                        (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))
                        break;
                    if (k < 'a' || k > 'z') break;
                    char up = (char)(k - 'a' + 'A');
                    int totalN = panelRegistryCount();
                    for (int pi = 0; pi < totalN; pi++) {
                        const PanelRegistryEntry *e = panelRegistryGet(pi);
                        if (!e || !e->shortcut[0]) continue;
                        if (e->bot_owner != app.followBot) continue;
                        if (e->shortcut[0] == up) {
                            botWindowToggle(pi);
                            break;
                        }
                    }
                    break;
                }
                }
                break;

            case SDL_EVENT_MOUSE_MOTION:
                /* Same windowID gate as the button events — motion
                 * over a sub-window shouldn't update main-window
                 * hover state or pan/scrub the map. */
                if (ev.motion.windowID != SDL_GetWindowID(app.window)) break;
                app.mouseX = ev.motion.x;
                app.mouseY = ev.motion.y;
                /* HUD overlay drag: move the grabbed overlay by the mouse delta
                 * (offset from its default position). */
                if (g_hudDrag >= 0 && g_hudDrag < HUD_MAX_VIZ) {
                    g_hudOff[g_hudDrag].set = true;
                    g_hudOff[g_hudDrag].dx  = g_hudDragDX0 + (ev.motion.x - g_hudDragMX0);
                    g_hudOff[g_hudDrag].dy  = g_hudDragDY0 + (ev.motion.y - g_hudDragMY0);
                    break;
                }
                {
                    int sw, sh;
                    SDL_GetWindowSize(app.window, &sw, &sh);
                    app.hoverValid = screenToMap(&app, app.mouseX, app.mouseY,
                                                  sw, sh,
                                                  &app.hoverMX, &app.hoverMY);
                    if (app.hoverValid) {
                        screenToWU(&app, app.mouseX, app.mouseY, sw, sh,
                                   &app.hoverWX, &app.hoverWY);
                    }
                }
                /* Drag-to-scrub takes priority over drag-to-pan. */
                if (app.scrubbing) {
                    int sw, sh;
                    SDL_GetWindowSize(app.window, &sw, &sh);
                    float trackL, trackR, trackY, thumbW;
                    scrubberGeometry(&app, sw, sh, &trackL, &trackR,
                                     &trackY, &thumbW);
                    float frac = (ev.motion.x - trackL) / (trackR - trackL);
                    if (frac < 0) frac = 0;
                    if (frac > 1) frac = 1;
                    int f = (int)(frac * (app.recording.count - 1) + 0.5f);
                    app.playbackFrame = f;
                    break;
                }
                /* Drag-to-pan */
                if (app.rightDown) app.rightDragged = true;
                if (app.dragging) {
                    float dx = ev.motion.x - app.dragLastX;
                    float dy = ev.motion.y - app.dragLastY;
                    app.dragLastX = ev.motion.x;
                    app.dragLastY = ev.motion.y;
                    int tilePixels = 16 * app.zoomFactor;
                    /* Convert screen pixel delta to world units */
                    int wmoveX = (int)(dx * 256.0f / (float)tilePixels);
                    int wmoveY = (int)(dy * 256.0f / (float)tilePixels);
                    int cx = (int)app.viewCenterX - wmoveX;
                    int cy = (int)app.viewCenterY - wmoveY;
                    if (cx < 0) cx = 0;
                    if (cy < 0) cy = 0;
                    if (cx > 65535) cx = 65535;
                    if (cy > 65535) cy = 65535;
                    app.viewCenterX = (WORLD)cx;
                    app.viewCenterY = (WORLD)cy;
                    app.freeCamera = true;
                }
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                /* Only handle clicks delivered to the MAIN window —
                 * clicks in the panel/V/pool windows shouldn't leak
                 * through and trigger map clicks or scrubber drags. */
                if (ev.button.windowID != SDL_GetWindowID(app.window)) break;
                if (ev.button.button == SDL_BUTTON_MIDDLE) {
                    app.dragging = true;
                    app.dragLastX = ev.button.x;
                    app.dragLastY = ev.button.y;
                    app.freeCamera = true;
                } else if (ev.button.button == SDL_BUTTON_LEFT) {
                    /* HUD edit mode: grab the topmost overlay under the cursor
                     * and start dragging it; consume the click so it doesn't
                     * also trigger a map cost-query. */
                    if (g_hudEdit) {
                        int hit = -1;
                        for (int r = g_hudRectN - 1; r >= 0; r--) {
                            if (ev.button.x >= g_hudRect[r].x - 2.0f &&
                                ev.button.x <= g_hudRect[r].x + g_hudRect[r].w + 2.0f &&
                                ev.button.y >= g_hudRect[r].y - 2.0f &&
                                ev.button.y <= g_hudRect[r].y + g_hudRect[r].h + 2.0f) {
                                hit = g_hudRect[r].viz_idx; break;
                            }
                        }
                        if (hit >= 0 && hit < HUD_MAX_VIZ) {
                            g_hudDrag    = hit;
                            g_hudDragMX0 = ev.button.x;
                            g_hudDragMY0 = ev.button.y;
                            g_hudDragDX0 = g_hudOff[hit].set ? g_hudOff[hit].dx : 0.0f;
                            g_hudDragDY0 = g_hudOff[hit].set ? g_hudOff[hit].dy : 0.0f;
                            break;
                        }
                    }
                    int sw, sh;
                    SDL_GetWindowSize(app.window, &sw, &sh);
                    /* Bottom-strip click → control bar. Pre-empt the
                     * map-click handler so cost-query queries don't
                     * fire while the user is grabbing the timeline. */
                    if (ev.button.y >= sh - CONTROL_BAR_HEIGHT) {
                        ControlBarLayout L;
                        controlBarLayout(&app, sw, sh, &L);
                        float cx = ev.button.x;
                        /* Speed [<] (slower = larger interval). */
                        if (cx >= L.speedSlowerL && cx < L.speedSlowerR) {
                            if (app.speedIndex < NUM_SPEED_PRESETS - 1)
                                app.speedIndex++;
                            break;
                        }
                        /* Speed [>] (faster). */
                        if (cx >= L.speedFasterL && cx < L.speedFasterR) {
                            if (app.speedIndex > 0) app.speedIndex--;
                            break;
                        }
                        if (app.recording.count <= 0) break;
                        /* [>] play replay — exit pause, advance
                         * playbackFrame at chosen speed. Only does
                         * anything in playback mode. */
                        if (cx >= L.playL && cx < L.playR) {
                            if (app.playbackMode) app.paused = false;
                            break;
                        }
                        /* [>>] jump to live. */
                        if (cx >= L.jumpLiveL && cx < L.jumpLiveR) {
                            app.playbackMode  = false;
                            app.scrubbing     = false;
                            app.playbackFrame = app.recording.count - 1;
                            break;
                        }
                        /* [X] drop forward frames + pause at the
                         * scrubbed point in live mode. */
                        if (cx >= L.dropFwdL && cx < L.dropFwdR) {
                            if (app.playbackMode) {
                                recordingTruncate(&app.recording,
                                    app.playbackFrame + 1);
                                app.playbackMode = false;
                                app.paused       = true;
                            }
                            break;
                        }
                        /* Scrubber track. Snap to a goal-change
                         * marker if the click landed within 10 px
                         * of one. */
                        if (cx >= L.trackL - 4 && cx <= L.trackR + 4) {
                            app.scrubbing    = true;
                            app.playbackMode = true;
                            /* Pause replay auto-advance while the
                             * user has the thumb grabbed; otherwise
                             * the tick scheduler fights the drag and
                             * the thumb appears to slip. The user
                             * can press [>] to resume after release. */
                            app.paused       = true;
                            float frac = (cx - L.trackL)
                                       / (L.trackR - L.trackL);
                            if (frac < 0) frac = 0;
                            if (frac > 1) frac = 1;
                            int clickFrame = (int)(frac
                                * (app.recording.count - 1) + 0.5f);
                            int bestSnap = clickFrame;
                            float bestDist = 11.0f;
                            for (int si = 1; si < app.recording.count; si++) {
                                if (!app.recording.frames[si].goalInfoValid) continue;
                                if (!app.recording.frames[si-1].goalInfoValid) continue;
                                const BrainGoalInfo *cur =
                                    &app.recording.frames[si].goalInfo;
                                const BrainGoalInfo *prev =
                                    &app.recording.frames[si-1].goalInfo;
                                if (strcmp(cur->kind, prev->kind) == 0
                                    && cur->target_id == prev->target_id
                                    && cur->mx == prev->mx
                                    && cur->my == prev->my) continue;
                                float mx = L.trackL
                                    + ((float)si / (float)(app.recording.count - 1))
                                      * (L.trackR - L.trackL);
                                float dist = fabsf(cx - mx);
                                if (dist < bestDist) {
                                    bestDist = dist;
                                    bestSnap = si - 1;
                                }
                            }
                            app.playbackFrame = bestSnap;
                        }
                        break;
                    }
                    /* Shot-sim pick mode: if the panel has armed an
                     * endpoint pick, the next left-click on the map
                     * fills it instead of triggering map-click /
                     * brain.on_click. Pill shooter snaps the origin
                     * to the tile center to match in-game pillbox
                     * physics (pillboxes always fire from
                     * MAP_SQUARE_MIDDLE). */
                    if (shotSimPanelGetPick() != SHOTSIM_PICK_NONE) {
                        int cwx = 0, cwy = 0;
                        if (screenToWU(&app, ev.button.x, ev.button.y,
                                        sw, sh, &cwx, &cwy)) {
                            if (shotSimPanelGetPick() == SHOTSIM_PICK_ORIGIN
                                && shotSimPanelGetShooterType()
                                   == BRAIN_SHOT_SHOOTER_PILL) {
                                cwx = ((cwx >> TANK_SHIFT_MAPSIZE)
                                       << TANK_SHIFT_MAPSIZE) | MAP_SQUARE_MIDDLE;
                                cwy = ((cwy >> TANK_SHIFT_MAPSIZE)
                                       << TANK_SHIFT_MAPSIZE) | MAP_SQUARE_MIDDLE;
                            }
                            shotSimPanelSetClickedWU(cwx, cwy);
                        }
                        break;
                    }
                    /* Suppress map clicks that landed on an ImGui
                     * panel — without this, dragging the shot-sim
                     * window across the map would also drop click
                     * paths underneath it. */
                    if (mainImGuiWantsMouse()) break;
                    int cmx, cmy;
                    if (screenToMap(&app, ev.button.x, ev.button.y,
                                     sw, sh, &cmx, &cmy)) {
                        app.clickActive = true;
                        app.clickMX = cmx;
                        app.clickMY = cmy;
                        app.overlayDirty = true;
                        syncDebugPathfinder(&app);
                        computeClickPath(&app, cmx, cmy);

                        /* Click-to-follow: if the clicked tile holds a tank,
                         * follow it and drop free-camera so the view tracks. */
                        for (int pn = 0; pn < MAX_TANKS; pn++) {
                            WORLD twx = 0, twy = 0;
                            if (!serverSimGetTankState(app.sim, (BYTE)pn, &twx, &twy)) continue;
                            if ((twx >> TANK_SHIFT_MAPSIZE) == cmx
                                && (twy >> TANK_SHIFT_MAPSIZE) == cmy) {
                                app.followBot    = (BYTE)pn;
                                app.freeCamera   = false;
                                app.overlayDirty = true;
                                fprintf(stderr, "Click-follow: now following bot %d\n", pn);
                                break;
                            }
                        }

                        /* Viz-detail hit-test: if the click landed on
                         * a registered primitive, scroll/expand the
                         * matching entry in the viz-detail dialog and
                         * make it the highlight target. Use WU-level
                         * precision (sub-tile) so nested rects and
                         * small circles still hit accurately. */
                        {
                            int cwx = 0, cwy = 0;
                            if (screenToWU(&app, ev.button.x, ev.button.y,
                                            sw, sh, &cwx, &cwy)) {
                                float tx = cwx / 256.0f;
                                float ty = cwy / 256.0f;
                                int hit = vizDetailHitTest(tx, ty, (int)app.followBot);
                                if (hit >= 0) {
                                    const VizDetailEntry *e = vizDetailGet(hit);
                                    if (e) vizDetailWindowSelectAndScroll(e->id);
                                }
                            }
                        }

                        /* Forward to brain.on_click(mx, my, {shift,
                         * ctrl, alt}) so brains can implement custom
                         * click handlers — GoalHunter uses
                         * shift+click to toggle the pill inspector
                         * overlay and ctrl+click to force-attack a
                         * pill. The cost-query path above runs
                         * unconditionally; the brain decides whether
                         * to do anything in addition based on mods. */
                        SDL_Keymod mod = SDL_GetModState();
                        char luaBuf[256];
                        SDL_snprintf(luaBuf, sizeof(luaBuf),
                            "if brain and brain.on_click then "
                            "brain.on_click(%d, %d, {shift=%s, ctrl=%s, alt=%s}) end",
                            cmx, cmy,
                            (mod & SDL_KMOD_SHIFT) ? "true" : "false",
                            (mod & SDL_KMOD_CTRL)  ? "true" : "false",
                            (mod & SDL_KMOD_ALT)   ? "true" : "false");
                        serverSimBotExecLua(app.sim, app.followBot, luaBuf);
                    }
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    app.rightDown = true;
                    app.rightDragged = false;
                    app.dragging = true;
                    app.dragLastX = ev.button.x;
                    app.dragLastY = ev.button.y;
                }
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                /* End an HUD overlay drag and persist the new layout. */
                if (ev.button.button == SDL_BUTTON_LEFT && g_hudDrag >= 0) {
                    g_hudDrag = -1;
                    hudLayoutSave();
                    break;
                }
                /* Same gate as BUTTON_DOWN — but always release the
                 * scrubber drag if it was active, regardless of
                 * which window the release happened in (otherwise
                 * dragging out of the main window leaves us stuck
                 * in scrubbing state). */
                if (ev.button.button == SDL_BUTTON_LEFT && app.scrubbing) {
                    app.scrubbing = false;
                    break;
                }
                if (ev.button.windowID != SDL_GetWindowID(app.window)) break;
                if (ev.button.button == SDL_BUTTON_MIDDLE) {
                    app.dragging = false;
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    if (!app.rightDragged) {
                        /* Right-click (no drag) clears the click overlay */
                        app.clickActive = false;
                        app.clickPathLen = 0;
                        app.overlayDirty = true;
                    }
                    app.rightDown = false;
                    app.dragging = false;
                }
                break;

            case SDL_EVENT_MOUSE_WHEEL:
                /* Only zoom on wheel events delivered to the MAIN
                 * window AND not over an ImGui panel inside it —
                 * scrolling the shot-sim panel's collapsing-header
                 * region shouldn't also zoom the underlying map. */
                if (ev.wheel.windowID == SDL_GetWindowID(app.window)
                    && !mainImGuiWantsMouse()) {
                    if (ev.wheel.y > 0) {
                        if (app.zoomFactor < MAX_ZOOM) app.zoomFactor++;
                    } else if (ev.wheel.y < 0) {
                        if (app.zoomFactor > MIN_ZOOM) app.zoomFactor--;
                    }
                }
                break;
            }
        }

        /* Manual control only applies to the LIVE sim. The moment we enter
         * playback (scrub back in time), force it off so the keyboard goes
         * back to BrainTest (notably Space = pause/resume, not Shoot). */
        if (app.playbackMode && app.manualControl) {
            app.manualControl = false;
            serverSimBotExecLua(app.sim, app.followBot,
                "if brain and brain.set_manual_mode then "
                "brain.set_manual_mode(0) end");
        }

        /* Arrow key scrolling (continuous while held) */
        if (keystate[SDL_SCANCODE_LEFT] || keystate[SDL_SCANCODE_RIGHT] ||
            keystate[SDL_SCANCODE_UP] || keystate[SDL_SCANCODE_DOWN]) {
            app.freeCamera = true;
            int scrollAmount = SCROLL_SPEED * 256 / 3;  /* world units per frame (~60fps) */
            int cx = (int)app.viewCenterX;
            int cy = (int)app.viewCenterY;
            if (keystate[SDL_SCANCODE_LEFT])  cx -= scrollAmount;
            if (keystate[SDL_SCANCODE_RIGHT]) cx += scrollAmount;
            if (keystate[SDL_SCANCODE_UP])    cy -= scrollAmount;
            if (keystate[SDL_SCANCODE_DOWN])  cy += scrollAmount;
            /* Clamp to valid WORLD range */
            if (cx < 0) cx = 0;
            if (cy < 0) cy = 0;
            if (cx > 65535) cx = 65535;
            if (cy > 65535) cy = 65535;
            app.viewCenterX = (WORLD)cx;
            app.viewCenterY = (WORLD)cy;
        }

        /* Tick scheduler. Cadence = SPEED_PRESETS[speedIndex] ms.
         *  - Playback mode: advance app.playbackFrame, no live sim.
         *  - Live mode: per iteration, sim → brain → capture. The
         *    brain runs against the just-advanced sim so overlay
         *    + sprite stay in phase for the live render, AND the
         *    capture stores both together so playback gets the
         *    same matched pair (rather than the previous tick's
         *    overlay buffer as it would if capture ran before
         *    brain). */
        /* On the transition into pause, force the batched brain logs to
         * disk so the on-screen tick's print2 output is readable while
         * paused (the per-tick flush path is dormant when not ticking).
         * Safe here: no brain.think() is in flight between iterations. */
        if (app.paused && !prevPaused) {
            botManagerFlushBrainLogs(app.sim);
        }
        prevPaused = app.paused;

        int tickMs = SPEED_PRESETS[app.speedIndex];
        if (!app.paused) {
            Uint64 now = SDL_GetTicks();
            /* Spiral-of-death guard. When per-tick work (brain + recording
             * capture) exceeds tickMs — which it does for large games — an
             * unclamped catch-up loop runs ever more ticks per frame and
             * starves rendering (observed: 24 ticks/frame, <1 fps). Cap the
             * ticks we run per render frame; if still behind after the cap,
             * abandon the backlog (lastTickTime = now). The sim then runs
             * slower than real time under load, but the UI stays responsive
             * — the right trade-off for a debug/visualizer tool. */
            const int kMaxTicksPerFrame = 4;
            int liveTicksThisFrame = 0;
            while (now - lastTickTime >= (Uint64)tickMs) {
                if (app.playbackMode) {
                    if (app.playbackFrame + 1 < app.recording.count) {
                        app.playbackFrame++;
                    } else if (g_loadedSession) {
                        /* End of a loaded recording — hold here, paused. There's
                         * no live game to resume (the sim is a replay shell), and
                         * resuming would live-capture + evict the recorded start. */
                        if (g_playbackAutoplay) appQuit = TRUE;  /* headless play-through finished */
                        app.paused = true;
                    } else {
                        /* Hit the end of recorded history → snap
                         * back to live and resume the live sim. */
                        app.playbackMode = false;
                    }
                } else {
                    /* The sim reserve's frame sample (-brain-sim-reserve
                     * auto): this frame's sim + bot tick work, without the
                     * wait to the next tick or the render. */
                    Uint64 frameWorkStart = SDL_GetPerformanceCounter();
                    appTickSim(&app);
                    appTickBrain(&app);
                    if (app.simValid && app.numBots > 0) {
                        botManagerRecordFrameMs(app.sim,
                            (double)(SDL_GetPerformanceCounter() - frameWorkStart)
                                * 1000.0 / (double)SDL_GetPerformanceFrequency());
                    }
                    recordingCapture(&app);
                    firstBrainSeeded = true;
                    if (!autoPauseDone && serverSimGetTick(app.sim) >= 4) {
                        if (!optAutoStart) app.paused = true;
                        autoPauseDone = true;
                        lastTickTime += tickMs;
                        break;
                    }
                    if (optMaxTicks > 0 && (int)serverSimGetTick(app.sim) >= optMaxTicks) {
                        appQuit = TRUE;
                        break;
                    }
                }
                lastTickTime += tickMs;
                if (++liveTicksThisFrame >= kMaxTicksPerFrame) {
                    /* Hit the per-frame cap. If real time has already
                     * outrun us again, drop the accumulated backlog so the
                     * next frame starts fresh instead of compounding. */
                    if (now - lastTickTime >= (Uint64)tickMs) {
                        lastTickTime = now;
                    }
                    break;
                }
            }
        } else {
            lastTickTime = SDL_GetTicks();
            /* First-iteration seed: run the brain once against the
             * initial state so the very first paused frame has a
             * populated overlay buffer to render. Without this the
             * splash frame shows sprites with no brain overlays. */
            if (!firstBrainSeeded && app.simValid && app.numBots > 0) {
                appTickBrain(&app);
                firstBrainSeeded = true;
            }
        }

        /* Render */
        appRender(&app);

        /* Vsync paces this loop; this waits only when the presents did not
         * (frame_fallback.h). */
        frameFallbackWait(false);
    }

    /* Cleanup */
    fprintf(stderr, "Shutting down after tick %u\n", serverSimGetTick(app.sim));
    if (app.costToThread) {
        app.costToAbort = true;
        SDL_WaitThread(app.costToThread, NULL);
        app.costToThread = NULL;
    }
    free(app.costToGrid);
    if (app.costToMutex) SDL_DestroyMutex(app.costToMutex);
    recordingDestroy(&app.recording);
    if (app.debugPF) brainPathfinderDestroy(app.debugPF);
    if (app.overlayTex) SDL_DestroyTexture(app.overlayTex);
    if (app.tilesTex) SDL_DestroyTexture(app.tilesTex);
    tileLoaderCleanup();
    if (app.simValid) serverSimDestroy(app.sim);
    /* Persist viz registry state. */
    {
        char path[FILENAME_MAX];
        vizConfigPath(path, sizeof(path));
        vizRegistrySaveIni(path);
    }
    if (app.vizWindow) {
        vizWindowShutdown();
        if (app.vizRenderer) SDL_DestroyRenderer(app.vizRenderer);
        SDL_DestroyWindow(app.vizWindow);
    }
    if (app.panelWindow) {
        panelWindowShutdown();
        if (app.panelRenderer) SDL_DestroyRenderer(app.panelRenderer);
        SDL_DestroyWindow(app.panelWindow);
    }
    botWindowShutdownAll();
    /* Tear down the main-window ImGui context BEFORE destroying the
     * renderer/window it was bound to. */
    mainImGuiShutdown();
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    langCleanup();
    clientMutexDestroy();
    threadsDestroy();
    botWorkerPoolDestroy();
    sessionTicksShutdown();   /* stop a Load Session length read in progress */
    SDL_Quit();

    return 0;
}
