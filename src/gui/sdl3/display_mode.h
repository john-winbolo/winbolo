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
 * Name:          display_mode.h
 * Purpose:       The game window's full screen kind, the parts with no
 *                window: the list of display modes the Settings dialog
 *                offers, their labels, what full screen uses at start when
 *                the saved resolution is gone, the prefs keys, and the
 *                "Keep this display mode?" box's countdown.
 *
 *                The window side (SDL) is display_mode_window.c; the
 *                Settings group is dialogs/imgui_display_mode.cpp.
 *********************************************************/

#ifndef DISPLAY_MODE_H
#define DISPLAY_MODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the window does when it is full screen. DESKTOP is a borderless
 * window over the whole display at the desktop's own resolution (SDL's
 * default, and the only kind the game had before). RESOLUTION is a display
 * mode of the player's choosing (SDL_SetWindowFullscreenMode). */
typedef enum {
    DISPLAY_KIND_DESKTOP = 0,
    DISPLAY_KIND_RESOLUTION = 1
} DisplayFullKind;

/* The Settings dialog's three choices: the window's full screen flag and
 * the kind together. */
typedef enum {
    DISPLAY_CHOICE_WINDOWED = 0,
    DISPLAY_CHOICE_DESKTOP = 1,
    DISPLAY_CHOICE_RESOLUTION = 2
} DisplayChoice;

/* One display mode, as much of SDL_DisplayMode as the list needs. w and h
 * are SDL's (pixels on Windows and X11). refresh is in Hz, 0 for not
 * known. density is SDL's pixel density, 1 for an ordinary mode. */
typedef struct {
    int   w;
    int   h;
    float refresh;
    float density;
} DisplayModeEntry;

/* The most modes the dialog lists after folding. */
#define DISPLAY_MODE_LIST_MAX 96

/* The full screen kind as saved: the kind, the chosen resolution, and the
 * display it is on, named by the display's top-left corner in desktop
 * coordinates, the coordinates "Window X" and "Window Y" are saved in. */
typedef struct {
    DisplayFullKind kind;
    int   w;
    int   h;
    float refresh;
    int   displayX;
    int   displayY;
} DisplayModePrefs;

/* Refresh rates within this of each other are one rate: 0.01 Hz, the
 * precision the prefs keep. */
int displayModeRefreshKey(float refresh);

/* True when a and b are the same entry for the list: the same size and the
 * same refresh rate. */
bool displayModeSame(const DisplayModeEntry *a, const DisplayModeEntry *b);

/* Copies in[0..n) to out, largest first (area, then width, then refresh
 * rate, highest first), with entries of the same size and refresh rate
 * folded into one (the one with the lowest pixel density is kept: SDL lists
 * a mode once per pixel format, and a scaled desktop once per density).
 * Entries with no size are dropped. Returns the count written, at most max. */
int displayModeFold(const DisplayModeEntry *in, int n, DisplayModeEntry *out,
                    int max);

/* The index in list[0..n) of the entry of that size and refresh rate, or -1. */
int displayModeFind(const DisplayModeEntry *list, int n, int w, int h,
                    float refresh);

/* "1920 x 1080, 144 Hz", "1920 x 1080, 59.94 Hz", or "1920 x 1080" with no
 * known rate, then mark (e.g. " (desktop)") when it is not NULL. rate is how
 * the rate is written, with "{string1}" standing for its number ("144",
 * "59.94"): the translated STR_DISPLAYMODE_RATE, or NULL for "{string1} Hz".
 * Returns buf. */
char *displayModeLabel(const DisplayModeEntry *m, const char *rate,
                       const char *mark, char *buf, size_t bufSize);

/* The kind full screen uses at start. The saved resolution is used only when
 * a resolution may be chosen at all (offered) and the display still has a
 * mode of that size and rate (list[0..n) is that display's folded list);
 * otherwise the desktop's own. */
DisplayFullKind displayModeStartKind(const DisplayModePrefs *saved,
                                     bool offered,
                                     const DisplayModeEntry *list, int n);

/* The dialog's choice for a window that is (or is not) full screen with
 * that kind. */
DisplayChoice displayChoiceOf(bool fullScreen, DisplayFullKind kind);

/* True when applying `to` must be confirmed with the Keep box: it is a
 * display mode the monitor may not be able to show. The other two choices
 * end at the desktop's own mode, which it always can. */
bool displayChoiceNeedsKeep(DisplayChoice to);

/* Whether the window has to go in or out of full screen for preferences
 * that came from WinBolo.net while the game was running. changed: they
 * turned the full screen choice on or off. inGame: the game window is up,
 * when the window stays as it is until the game is over. movable: full
 * screen is the player's choice here (not on the Steam Deck, a tablet or in
 * Big Picture, where the window always fills the screen). wanted: the choice
 * now. windowFull: the window is full screen. */
bool displaySyncedChoiceMovesWindow(bool changed, bool inGame, bool movable,
                                    bool wanted, bool windowFull);

/* The prefs keys, all in [WINDOW], which never leaves this machine. */
#define DISPLAY_MODE_PREFS_SECTION     "WINDOW"
#define DISPLAY_MODE_KEY_KIND          "Full Screen Kind"
#define DISPLAY_MODE_KEY_WIDTH         "Full Screen Width"
#define DISPLAY_MODE_KEY_HEIGHT        "Full Screen Height"
#define DISPLAY_MODE_KEY_REFRESH       "Full Screen Refresh"
#define DISPLAY_MODE_KEY_DISPLAY_X     "Full Screen Display X"
#define DISPLAY_MODE_KEY_DISPLAY_Y     "Full Screen Display Y"
#define DISPLAY_MODE_KIND_DESKTOP_WORD "Desktop"
#define DISPLAY_MODE_KIND_RES_WORD     "Resolution"

/* Reads the keys through prefs.c. A file without them, or with a kind word
 * it does not know, reads as the desktop's own full screen, which is what
 * the game did before the keys existed. */
void displayModePrefsRead(DisplayModePrefs *out);

/* Writes the keys through prefs.c. */
void displayModePrefsWrite(const DisplayModePrefs *p);

/* ---- The "Keep this display mode?" box ----
 *
 * Opened after a display mode is applied. Keep keeps it; Revert, Escape,
 * the countdown running out, and the box going away any other way (another
 * box opened in its place, the window it is in closing) put the last mode
 * back. The box is drawn by ImGui; this is the state it runs on, so the
 * rules hold whatever the drawing side does. */
typedef enum {
    DISPLAY_KEEP_IDLE = 0,
    DISPLAY_KEEP_WANT_OPEN,   /* started; the box opens on the next frame */
    DISPLAY_KEEP_OPEN         /* the box was drawn last frame */
} DisplayKeepState;

typedef enum {
    DISPLAY_KEEP_INPUT_NONE = 0,
    DISPLAY_KEEP_INPUT_KEEP,
    DISPLAY_KEEP_INPUT_REVERT  /* the Revert button, Escape or pad B */
} DisplayKeepInput;

typedef enum {
    DISPLAY_KEEP_RESULT_NONE = 0,
    DISPLAY_KEEP_RESULT_KEEP,
    DISPLAY_KEEP_RESULT_REVERT
} DisplayKeepResult;

#define DISPLAY_KEEP_TIMEOUT_MS 15000u

typedef struct {
    DisplayKeepState state;
    uint64_t         startMs;
    uint32_t         timeoutMs;
} DisplayKeepBox;

void displayKeepBoxStart(DisplayKeepBox *box, uint64_t nowMs,
                         uint32_t timeoutMs);
bool displayKeepBoxActive(const DisplayKeepBox *box);
bool displayKeepBoxWantsOpen(const DisplayKeepBox *box);

/* Whole seconds left, rounded up, 0 when the box is not up. */
int displayKeepBoxSecondsLeft(const DisplayKeepBox *box, uint64_t nowMs);

/* One frame. drawn is whether the box was drawn this frame (BeginPopupModal
 * returned true); input is what the player did in it. Returns what to do;
 * any result other than NONE leaves the box idle. A box that was drawn last
 * frame and is not drawn now was closed some other way: that is a revert. */
DisplayKeepResult displayKeepBoxStep(DisplayKeepBox *box, uint64_t nowMs,
                                     bool drawn, DisplayKeepInput input);

/* The window the box was drawn in rebuilt its ImGui context for a change of
 * size that this box's own mode change caused: the box opens again rather
 * than counting as closed. */
void displayKeepBoxSurfaceRebuilt(DisplayKeepBox *box);

/* The window the box is in is going away, or the mode changed under it:
 * REVERT if the box was up, NONE if not. Leaves it idle. */
DisplayKeepResult displayKeepBoxCancel(DisplayKeepBox *box);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_MODE_H */
