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
 *Name:          Director File
 *Filename:      director_file.h
 *Purpose:
 *  The text file that says which parts of a recording to
 *  draw as numbered pictures, and how: the script that
 *  WbvRender's "-script FILE" draws (src/tools). Plain C
 *  with no window, so it is read and checked the same way
 *  wherever it is drawn and in the unit tests.
 *
 *  One item a line. A line whose first character other
 *  than a space is # is a note. Words are split on spaces
 *  and tabs; a path or a player's name is the rest of the
 *  line, and may be put in double quotes. "center" and
 *  "color" are read as "centre" and "colour" wherever
 *  those words are.
 *
 *  A script is trusted, as a shell script is: it names the
 *  files that are read, written and (videoframes delete)
 *  removed, anywhere its user may, and its ffmpeg line names
 *  a program that is run. Do not draw a script from someone
 *  else without reading it.
 *
 *  WbvRender reads, checks and draws every line below. A
 *  file with a 3d shot or a change is drawn through the
 *  graphics card (SDL's GPU renderer, with no window), its
 *  other shots too; one with neither through SDL's software
 *  renderer. Where no graphics device can be made, a file
 *  with 3D stops, or with -script-skip-unbuilt its 3d shots
 *  and shots with a change are left out.
 *
 *  For the whole run, before the first shot:
 *    log PATH            the recording (.wbv) of every shot
 *                        that names none of its own; needed
 *                        unless each shot is a card or has
 *                        its own log line
 *    out PATTERN         where the pictures go; {shot} is
 *                        the shot's name, {frame} its frame
 *                        number from 0 in five digits.
 *                        Default frames/{shot}_{frame}.png
 *    size W H            the pictures' size in pixels, each
 *                        1 to 16384, default 1920 1080
 *    fit centre|exact    centre: the view at the largest
 *                        whole zoom that fits, in the middle
 *                        of the backdrop (the default);
 *                        exact: pictures the view's own size
 *    backdrop R G B      the colour round the view, 0-255
 *    backdrop #RRGGBB    each; default black
 *    rate N              pictures a second of the recording,
 *                        1 to 240, default 50 (one a log
 *                        entry)
 *
 *  For each shot:
 *    shot NAME FROM TO   starts a shot; FROM and TO are
 *                        seconds of the recording as the Log
 *                        Viewer shows them, fractions
 *                        allowed, each taken to the nearest
 *                        20 ms entry. NAME is letters,
 *                        digits, - and _, at most 47.
 *    log PATH            after a shot line: the recording
 *                        that shot is drawn from, in place of
 *                        the file's. The run opens a shot's
 *                        recording when it differs from the
 *                        one open, closing that one, so the
 *                        shots of one recording are best put
 *                        together; cross-fades work across a
 *                        change of recording as across any
 *                        other cut. Each recording is opened
 *                        once before anything is drawn, to
 *                        check that its shots lie inside it.
 *
 *  The lines below may come before the first shot, where
 *  they set every shot's value, or after a shot line, where
 *  they set that shot's:
 *    view classic|map|3d the game's classic window (the
 *                        default), the viewer's 2D map at
 *                        the pictures' size with nothing
 *                        round it (map), or the viewer's 3D
 *                        view (3d)
 *    skin NAME|PATH      the 2D skin: "default" for the
 *                        built-in look (the default), a
 *                        skin's id or folder name, or a
 *                        folder or archive
 *    follow SLOT         the player the view follows, by
 *    follow name NAME    number from 0 or by name; default 0
 *    zoom auto|N         the classic view's whole zoom, 1 to
 *                        8; auto (the default) is the
 *                        largest that fits the size
 *    warmup SECONDS      how much of the recording before
 *                        FROM is played, not drawn, so the
 *                        camera, and in a 3d shot the smoke,
 *                        wrecks, tracks and water, are under
 *                        way at FROM; 0 to 600, default 5.
 *                        The classic
 *                        window's newswire is played from the
 *                        recording's start whatever this is
 *    skin3d NAME|PATH    the skin a 3d shot is drawn in, named
 *                        as for skin; the 3D view takes its
 *                        ground from the skin's tiles and its
 *                        models from the skin's 3d folder, as
 *                        the game does, so one skin gives
 *                        both. Not given, a 3d shot is drawn
 *                        in the shot's skin. A shot with a
 *                        change and a skin line of its own
 *                        draws its map in the skin line's
 *                        skin and its 3D view in this one
 *    quality low|medium|high|ultra
 *                        what the 3D view spends on its looks,
 *                        as the game's 3D quality levels, the
 *                        anti-aliasing with them (2 samples a
 *                        pixel at low, 4 at medium and high,
 *                        8 at ultra); default high
 *    mapground full|simple
 *                        how a map shot draws the ground when
 *                        zoomed out past 1: full, the skin's
 *                        own squares at every zoom (the
 *                        default), or simple, one flat colour
 *                        a square below 1 as the game's
 *                        Simplified Zoomed Out setting draws
 *                        it. Not read from any preferences
 *    own follow|SLOT     whose tank the shot draws as the
 *    own name NAME       player's own: the shot's followed
 *                        player (follow), a player by number,
 *                        or by name. The 3D view then colours
 *                        the tanks as the game's 3D view does
 *                        for that player: their own tank in
 *                        the game's own-tank colour (a pale
 *                        white), their allies green and the
 *                        rest red; the map and the classic
 *                        view draw them from that player's
 *                        side as well, with no team colours.
 *                        With no own line: the
 *                        3D view and the map take player 0 as
 *                        the own, a map shot and the 3D part
 *                        of a shot with a change draw every
 *                        team in the viewer's team colours,
 *                        which the director does not read
 *                        from the preferences (every team the
 *                        dark grey of palette entry 0), and
 *                        the classic view takes the followed
 *                        player
 *    own3d SLOT          in a shot with a change, the player
 *                        whose tank its 3D part draws as the
 *                        player's own, where it is not the
 *                        own line's: the map part is drawn
 *                        from the own line's player's side
 *                        and the 3D part from this one's
 *    mines shown|hidden  whether the 3D view marks the mines
 *                        on the ground (shown, the default:
 *                        every mine in the recording, whoever
 *                        laid it) or marks none (hidden), as
 *                        a player who does not know of them
 *                        sees the ground; mines going off,
 *                        their craters and floods are drawn
 *                        either way
 *
 *  Only after a shot line, for a 3d shot, the camera, as the
 *  3D benchmark's camera lines (bench3d_play.h) read:
 *    camera TIME follow SLOT TILT ZOOM [GLIDE]
 *    camera TIME follow name NAME TILT ZOOM [GLIDE]
 *    camera TIME look X Y FACING TILT ZOOM [GLIDE]
 *    camera TIME track SLOT FACING TILT ZOOM [GLIDE]
 *    camera TIME track name NAME FACING TILT ZOOM [GLIDE]
 *  TIME is seconds of the recording as the Log Viewer shows
 *  them, as FROM and TO are, not seconds into the shot.
 *  follow: behind player SLOT's tank (0 to 15), or the
 *  player of that name (one word, or in double quotes),
 *  where the tank was last seen while it is off the map.
 *  look: over the place X Y in map squares (0 to 256),
 *  facing FACING degrees clockwise from north. track: with
 *  player SLOT's tank (or the named player's) wherever it
 *  goes, as follow, but always facing FACING degrees
 *  clockwise from north however the tank turns, as a look
 *  camera that moves with the tank: facing 0 with the tank
 *  driving east or west is a shot from its side. TILT is
 *  chase (low behind, 0), top (straight down, 1) or a
 *  number between, or below chase, down to -1, the eye
 *  nearest the ground (looking 8 degrees down where chase
 *  looks 24); ZOOM is the eye's distance, 0.2 to 16,
 *  1 the usual; GLIDE is the seconds the camera takes from
 *  where the line before left it, starting at TIME, 1 when
 *  left out and 0 for a cut. Before the first line's TIME
 *  the camera is the first line's. A 3d shot with no
 *  camera line follows the shot's followed player at tilt
 *  0.30 and zoom 1, the 3D view's own chase camera.
 *
 *  Only after a shot line, for a map shot, the map's camera,
 *  in the same way:
 *    mapcam TIME follow SLOT ZOOM [GLIDE]
 *    mapcam TIME follow name NAME ZOOM [GLIDE]
 *    mapcam TIME look X Y ZOOM [GLIDE]
 *    mapcam TIME land [GLIDE]
 *  TIME and GLIDE as for camera lines, and the lines put in
 *  order of time as they are. follow: the middle of player
 *  SLOT's tank in the middle of the picture, or where the
 *  tank was last seen while it is off the map; look: the
 *  place X Y in map squares in the middle; land: the whole
 *  of the land (all that is not deep sea at FROM) in the
 *  middle, at the largest zoom that shows it all. ZOOM is
 *  the map's zoom as the viewer's: 1 for a square 16
 *  pixels across, 2 for 32, from 0.1 to 16 and any number
 *  between, not only the viewer's zoom steps. A zoom that
 *  would show more than the map's 255 squares across is
 *  held to the one that shows 255, and the picture is held
 *  inside the map. A glide changes the zoom by the same
 *  share each moment (so a zoom out looks steady) and moves
 *  the middle so that one point of the map stays still in
 *  the picture, a zoom about that point; the middle moves
 *  evenly where the zoom does not change. It eases in and
 *  out as the 3D camera's does. A map shot with no mapcam
 *  line follows the shot's followed player at zoom 1.
 *  At a whole zoom the art's pixels are copied as they are;
 *  at any other the map is drawn at the zoom rounded up and
 *  made smaller to the picture with linear filtering, so its
 *  pixels stay all one size and slightly soft, never blocky.
 *  A classic shot takes mapcam follow and look lines too
 *  (not land), for where its view looks: the middle of the
 *  view on the tank or the place, gliding between lines as
 *  the map's camera does, in place of the view's own
 *  following of the shot's player. The window's zoom stays
 *  whole, so their ZOOM is not used.
 *
 *  And the change between the map and the 3D view inside
 *  one shot, after its shot line:
 *    change TIME 3d [SECONDS]
 *    change TIME map [SECONDS]
 *  At TIME, seconds of the recording, the viewer's own
 *  change runs, taking SECONDS (0 for a cut; by default
 *  0.55, the viewer's): to the 3D view, the 3D picture,
 *  looking straight down over the map's middle with its
 *  squares the map's size, fades in over the map, then the
 *  camera turns to the shot's camera lines; to the map, the
 *  reverse. A shot with a change starts in its view (map or
 *  3d) and each change goes to the other one; it takes
 *  both kinds of camera line, the camera lines for the 3D
 *  view and the mapcam lines for the map. With a skin line
 *  of its own (not the one before the first shot) and a
 *  skin3d line, its map is drawn in the skin line's skin,
 *  through the change too, and its 3D view in the skin3d
 *  line's; otherwise it is drawn in one skin, its skin3d
 *  when it names one, as a 3d shot is.
 *  Each change starts between FROM and TO, after the one
 *  before has ended. The 3D view is drawn from the warm-up
 *  before the first change to it (or from the shot's
 *  warm-up for a shot that starts in it), so its ground is
 *  built and its smoke and water are under way when it
 *  first shows.
 *
 *  And the game's panels over a map shot, after its shot
 *  line:
 *    hud on|off          the panels the game draws round its
 *                        full screen map (off by default): the
 *                        classic window's build strip on the
 *                        left, its status panels in a column
 *                        down the right and its newswire along
 *                        the bottom, on their dark backing in
 *                        their grey frames. Each piece is cut
 *                        from the classic window of the same
 *                        moment, drawn for the shot's followed
 *                        and own players in the skin the map
 *                        is drawn in, with the newswire as the
 *                        recording gives it from its start,
 *                        and laid out for the picture's size
 *                        by the game's own numbers
 *                        (overview_hud_layout.h). In a shot
 *                        with a change the panels go as the
 *                        map goes: over a change to the 3D
 *                        view they fade out evenly, gone by its
 *                        end, and over a change to the map they
 *                        fade in. For a map shot or a shot
 *                        with a change.
 *
 *  And a mod's or scenario's panel, after the shot line:
 *    panel on|off        the panel the followed player saw at
 *                        that moment (off by default), on its
 *                        dark backing in the picture's top left
 *                        corner, two fifths of the picture's
 *                        shorter side a side, and their status
 *                        line and announcement beside it (under
 *                        it when there is no room beside). Its
 *                        compass turns with a 3d shot's camera.
 *                        Each is left out while the recording
 *                        has none for them. In a classic shot
 *                        they are over the game's whole window;
 *                        with a hud line, over the game's panels.
 *
 *  Cards: a shot with no recording behind it, for titles,
 *  end cards and the logo:
 *    card NAME SECONDS   starts a card SECONDS long (0.02 to
 *                        3600). It takes backdrop, image, text,
 *                        textstyle, fadein, fadeout and
 *                        crossfade lines,
 *                        and no view, camera or recording line.
 *                        A file whose shots are all cards needs
 *                        no log line.
 *
 *  TIMES in text and frame lines: a plain number is seconds
 *  of the recording, as in camera lines (in a card, seconds
 *  from the card's start); +N is N seconds from the shot's
 *  first picture (its FROM); "end" (as a text's TO only) is
 *  the shot's end.
 *
 *  Over any shot, after its shot or card line:
 *    text FROM TO "WORDS" [OPTIONS]
 *                        WORDS shown from FROM to TO, UTF-8, in
 *                        double quotes (one word needs none);
 *                        \n in them breaks the
 *                        line, \" is a quote and \\ a
 *                        backslash. At most 16 a shot, any
 *                        number at once. OPTIONS, in any order:
 *      centre|top|bottom|lower-left|lower-centre|lower-right|
 *      top-left|top-right
 *                        where the block of lines goes (centre
 *                        by default): top and bottom in the
 *                        middle 7% in from the edge, lower-*
 *                        in the lower third (its middle at 80%
 *                        of the height), 6% in from the side
 *      at X Y            the block's middle at X Y, fractions
 *                        of the picture's width and height
 *      align left|centre|right
 *                        how the lines line up with each other
 *                        and which side of the block X is (the
 *                        place's own by default)
 *      size F            the text's size as a share of the
 *                        picture's height, 0.01 to 0.5 (the
 *                        textstyle's, 0.06, by default), so a
 *                        file looks the same at 540 and 1080
 *      colour C          the text's colour, #RRGGBB
 *      fade S            seconds the text takes to fade in at
 *                        FROM and out at TO (the textstyle's,
 *                        0.3, by default; 0 for none)
 *                        A block wider than 94% of the picture
 *                        is made smaller to fit, with a note;
 *                        a block is kept inside the picture.
 *
 *    textstyle KEY VALUE how text looks; before the first shot
 *                        for every shot, after a shot line for
 *                        that shot's. KEYs:
 *      font PATH|default the font file (default: the Inter font
 *                        in data/fonts)
 *      colour C          text colour (white)
 *      size F            text size (0.06)
 *      fade S            text fade (0.3)
 *      bold on|off       made heavier (on)
 *      outline F         a dark edge round the letters, F of the
 *                        text's size wide, 0 to 0.3 (0.07); 0
 *                        for none
 *      soft F            how far the edge is blurred out, F of
 *                        the size, 0 to 0.3 (0.05)
 *                        The edge and its blur are each 32
 *                        pixels at most, so a wide edge on very
 *                        large text is drawn thinner than F
 *                        says.
 *      outlinecolour C   (#000000)
 *      outlineopacity A  0 to 1 (0.75)
 *      band on|off       a band behind each block (off)
 *      bandcolour C      (#000000)
 *      bandopacity A     0 to 1 (0.5)
 *
 *    image PATH [fit|fill|size F] [at X Y]
 *                        a PNG or BMP picture over the shot (a
 *                        card's backdrop, a logo), under the
 *                        text, at most 4 a shot. fit: as large
 *                        as fits the picture (the default);
 *                        fill: covers it, cut at the edges;
 *                        size F: F of the picture's height
 *                        tall. at X Y: its middle (0.5 0.5 by
 *                        default). Scaled smoothly, its own
 *                        transparency kept. A relative PATH is
 *                        from the director file's folder, or
 *                        failing that from the viewer's own
 *                        folder (so data/smalllogo-
 *                        transparent.png finds the logo).
 *
 *    backdrop C          after a shot or card line: that shot's
 *                        colour round its view, and a card's
 *                        colour (the file's backdrop by
 *                        default)
 *
 *    frame TIME SCALE [X Y] [GLIDE]
 *                        the view's picture as a window in the
 *                        frame, on the backdrop: SCALE its
 *                        height as a share of the frame's
 *                        (0.05 to 4), X Y its middle as shares
 *                        of the frame's width and height (0.5
 *                        0.5 by default), gliding from the line
 *                        before over GLIDE seconds from TIME (1
 *                        by default, 0 for a cut), eased in and
 *                        out. Before the first line's TIME the
 *                        first line's. For classic, map and 3d
 *                        shots; not with fit exact. A classic
 *                        shot with frame lines and zoom auto is
 *                        drawn at the smallest whole zoom whose
 *                        view is as tall as its largest SCALE
 *                        needs (at most 8) and made smaller by
 *                        averaging the pixels each frame pixel
 *                        covers, so it grows steadily without
 *                        shimmer; at a whole zoom on whole
 *                        pixels it is copied exactly.
 *
 *    fadein S [C]        the shot starts from colour C (black)
 *    fadeout S [C]       and ends in it, over S seconds (at
 *                        most 3600, as crossfade's); these
 *                        two may be set before the first shot
 *                        for every shot
 *    crossfade S         the shot fades into the next over S
 *                        seconds, the two overlapping for that
 *                        long in the sequence (not with this
 *                        shot's fadeout or the next one's
 *                        fadein). After a shot line only.
 *  Fades: of N pictures, picture j (from 0) of a fade-in
 *  shows j/N of the shot, and of a fade-out (N-1-j)/N, so a
 *  fade starts or ends on the colour itself. Picture j of a
 *  cross-fade of N pictures shows (j+1)/(N+1) of the next
 *  shot over the rest of the shot before.
 *
 *  For the whole run, before the first shot:
 *    sequence PATTERN    also writes the whole file as one run
 *                        of pictures, the shots one after
 *                        another with their cross-fades,
 *                        {frame} from 0 (no {shot}). With a
 *                        sequence line and no out line the
 *                        shots' own pictures are not written.
 *                        Needs fit centre.
 *    video PATH          after drawing, ffmpeg makes the
 *                        sequence into one MP4 (H.264,
 *                        yuv420p, the file's rate, no sound);
 *                        -video PATH on WbvRender's command
 *                        line does the same. Without a
 *                        sequence line the sequence goes to
 *                        frames/sequence_{frame}.png
 *    videoquality N      ffmpeg's -crf, 0 (best) to 51; 18
 *    videoframes keep|delete
 *                        whether the sequence's pictures are
 *                        kept after the video is made (keep)
 *
 *  Each shot as its own video, with no picture files:
 *    shotvideo PATTERN   each shot's pictures go straight into
 *                        an ffmpeg run as raw video (RGB24) as
 *                        they are drawn, one video a shot:
 *                        PATTERN with {shot} the shot's name
 *                        (needed when there is more than one
 *                        shot) and no {frame}, e.g.
 *                        shots/{shot}.mp4. H.264, yuv420p, the
 *                        file's rate, videoquality's crf, no
 *                        sound. No out, sequence or video line
 *                        with it; needs fit centre and an even
 *                        width and height
 *    join PATH           after the last shot, ffmpeg joins the
 *                        shots' videos in order, end to end
 *                        with hard cuts and no new encoding,
 *                        into PATH. A cross-fade line is a hard
 *                        cut here (each is listed when the run
 *                        starts); fadein and fadeout are in the
 *                        shots' own pictures and stay. Needs
 *                        shotvideo
 *    videopreset NAME    libx264's preset for shotvideo, from
 *                        ultrafast to placebo; default slow
 *    ffmpeg COMMAND      how ffmpeg is run, for shotvideo, join
 *                        and video: words split on spaces, a
 *                        word with spaces in double quotes,
 *                        e.g. the line  ffmpeg wsl.exe ffmpeg
 *                        to run the Linux one from Windows. Default
 *                        ffmpeg. WINBOLO_FFMPEG in the
 *                        environment, when set, is used in its
 *                        place. ffmpeg is run in the folder of
 *                        the file it writes and given the
 *                        file's name alone, so a command that
 *                        runs it on the other side of
 *                        wsl.exe finds the folder
 *********************************************************/

#ifndef DIRECTOR_FILE_H
#define DIRECTOR_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The classic window's size at zoom 1, in pixels. */
#define LV_DIR_VIEW_W 515
#define LV_DIR_VIEW_H 325

#define LV_DIR_SHOTS_MAX    64
#define LV_DIR_CAMERAS_MAX  32   /* camera lines a shot */
#define LV_DIR_NAME_MAX     48
#define LV_DIR_PLAYER_MAX   64
#define LV_DIR_PATH_MAX     1024
#define LV_DIR_LINE_MAX     160  /* a camera line kept as text */
#define LV_DIR_ZOOM_MAX     8
#define LV_DIR_RATE_MAX     240
#define LV_DIR_SIZE_MAX     16384
#define LV_DIR_TICK_MS      20   /* one log entry */
#define LV_DIR_ENTRIES_A_SECOND 50

#define LV_DIR_DEFAULT_OUT    "frames/{shot}_{frame}.png"
#define LV_DIR_DEFAULT_W      1920
#define LV_DIR_DEFAULT_H      1080
#define LV_DIR_DEFAULT_RATE   50
#define LV_DIR_DEFAULT_WARMUP 5000u
#define LV_DIR_DEFAULT_SKIN   "default"

/* What a shot draws. */
#define LV_DIR_VIEW_CLASSIC 0  /* the game's classic window */
#define LV_DIR_VIEW_MAP     1  /* the viewer's 2D map, at the pictures' size */
#define LV_DIR_VIEW_3D      2  /* the viewer's 3D view */

/* A map shot's camera lines and changes. */
#define LV_DIR_MAPCAMS_MAX 32
#define LV_DIR_CHANGES_MAX 8
#define LV_DIR_MAPCAM_FOLLOW 0  /* a player's tank */
#define LV_DIR_MAPCAM_LOOK   1  /* a place */
#define LV_DIR_MAPCAM_LAND   2  /* the whole land */
#define LV_DIR_MAP_ZOOM_MIN  0.1f
#define LV_DIR_MAP_ZOOM_MAX  16.0f
#define LV_DIR_DEFAULT_MAP_ZOOM 1.0f
/* The longest a change may take, in seconds. */
#define LV_DIR_CHANGE_MAX_S 60.0

/* How a map shot draws the ground zoomed out past 1. */
#define LV_DIR_GROUND_FULL   0
#define LV_DIR_GROUND_SIMPLE 1

/* The 3D view's quality (SCENE3D_VIEW_QUALITY_* of scene3d_view.h). */
#define LV_DIR_QUALITY_LOW    0
#define LV_DIR_QUALITY_MEDIUM 1
#define LV_DIR_QUALITY_HIGH   2
#define LV_DIR_QUALITY_ULTRA  3
#define LV_DIR_DEFAULT_QUALITY LV_DIR_QUALITY_HIGH

/* Whose tank a shot draws as the player's own (the own line). */
#define LV_DIR_OWN_UNSET  0   /* no own line: player 0's side for the map and
                                 3D view, the followed player's for the
                                 classic view */
#define LV_DIR_OWN_FOLLOW 1   /* the shot's followed player */
#define LV_DIR_OWN_SLOT   2   /* a player by number */
#define LV_DIR_OWN_NAME   3   /* a player by name */

/* A mapcam line. */
typedef struct LvDirMapCam {
  double t;                        /* seconds of the recording */
  int    kind;                     /* LV_DIR_MAPCAM_* */
  int    slot;                     /* followed, when name is "" */
  char   name[LV_DIR_PLAYER_MAX];  /* followed by name, "" otherwise */
  float  x, y;                     /* looked at, in map squares */
  float  zoom;                     /* 0 for the land's own */
  float  glide;                    /* seconds */
} LvDirMapCam;

/* A change line. */
typedef struct LvDirChange {
  double t;                        /* seconds of the recording */
  int    to;                       /* LV_DIR_VIEW_MAP or LV_DIR_VIEW_3D */
  double seconds;
  int    line;
} LvDirChange;

/* A card: a shot with no recording behind it. */
#define LV_DIR_VIEW_CARD    3
#define LV_DIR_CARD_MAX_S   3600.0

/* Text over a shot. */
#define LV_DIR_TEXTS_MAX    16    /* text lines a shot */
#define LV_DIR_TEXT_MAX     512   /* bytes of a text's words */
#define LV_DIR_TEXT_SIZE_MIN 0.01f
#define LV_DIR_TEXT_SIZE_MAX 0.5f
/* Where a text's block goes. */
#define LV_DIR_PLACE_CENTRE      0
#define LV_DIR_PLACE_TOP         1
#define LV_DIR_PLACE_BOTTOM      2
#define LV_DIR_PLACE_LOWER_LEFT  3
#define LV_DIR_PLACE_LOWER_CENTRE 4
#define LV_DIR_PLACE_LOWER_RIGHT 5
#define LV_DIR_PLACE_TOP_LEFT    6
#define LV_DIR_PLACE_TOP_RIGHT   7
#define LV_DIR_PLACE_AT          8   /* x, y given */
/* How the lines of a block line up; also which side of the block the place's
 * x is. */
#define LV_DIR_ALIGN_PLACE  -1  /* the place's own */
#define LV_DIR_ALIGN_LEFT    0
#define LV_DIR_ALIGN_CENTRE  1
#define LV_DIR_ALIGN_RIGHT   2
/* The widest a block may be, as a share of the picture's width. */
#define LV_DIR_TEXT_WIDEST  0.94f

/* Images over a shot. */
#define LV_DIR_IMAGES_MAX   4
#define LV_DIR_IMAGE_FIT    0
#define LV_DIR_IMAGE_FILL   1
#define LV_DIR_IMAGE_SIZE   2

/* The view as a window in the frame. */
#define LV_DIR_FRAMES_MAX   16    /* frame lines a shot */
#define LV_DIR_FRAME_SCALE_MIN 0.05f
#define LV_DIR_FRAME_SCALE_MAX 4.0f

#define LV_DIR_DEFAULT_SEQUENCE "frames/sequence_{frame}.png"
#define LV_DIR_DEFAULT_CRF  18
#define LV_DIR_DEFAULT_PRESET "slow"
#define LV_DIR_PRESET_MAX   16
#define LV_DIR_DEFAULT_FFMPEG "ffmpeg"
/* The most words an ffmpeg command line has. */
#define LV_DIR_COMMAND_WORDS_MAX 16

/* How text looks. */
typedef struct LvDirTextStyle {
  char    font[LV_DIR_PATH_MAX];   /* "" for the built-in Inter */
  uint8_t colour[3];
  float   size;                    /* share of the picture's height */
  float   fade;                    /* seconds */
  bool    bold;
  float   outline;                 /* share of the text's size; 0 none */
  float   soft;                    /* share of the text's size */
  uint8_t outlineColour[3];
  float   outlineOpacity;
  bool    band;
  uint8_t bandColour[3];
  float   bandOpacity;
} LvDirTextStyle;

/* A text line. Its times are seconds from the shot's first picture. */
typedef struct LvDirText {
  double  from, to;
  char    words[LV_DIR_TEXT_MAX];  /* UTF-8; '\n' breaks a line */
  int     place;                   /* LV_DIR_PLACE_* */
  float   x, y;                    /* for LV_DIR_PLACE_AT */
  int     align;                   /* LV_DIR_ALIGN_* */
  float   size;                    /* 0 for the style's */
  bool    hasColour;
  uint8_t colour[3];
  float   fade;                    /* < 0 for the style's */
  int     line;
} LvDirText;

/* An image line. */
typedef struct LvDirImage {
  char    path[LV_DIR_PATH_MAX];
  int     fit;                     /* LV_DIR_IMAGE_* */
  float   size;                    /* for LV_DIR_IMAGE_SIZE */
  float   x, y;                    /* its middle */
  int     line;
} LvDirImage;

/* A frame line. Its time is seconds from the shot's first picture. */
typedef struct LvDirFrame {
  double  t;
  float   scale, x, y, glide;
} LvDirFrame;

typedef struct LvDirShot {
  char     name[LV_DIR_NAME_MAX];
  char     log[LV_DIR_PATH_MAX];  /* its own recording, "" for the file's */
  uint32_t fromMs, toMs;        /* whole entries, from the start the viewer shows */
  uint32_t warmupMs;
  int      view;                /* LV_DIR_VIEW_* */
  char     skin[LV_DIR_PATH_MAX];
  char     skin3d[LV_DIR_PATH_MAX];  /* "" for none given */
  bool     skinOwn;             /* a skin line of the shot's own, not the
                                   defaults' */
  int      followSlot;          /* used when followName is "" */
  char     followName[LV_DIR_PLAYER_MAX];
  int      zoom;                /* 0 for auto */
  int      quality;             /* LV_DIR_QUALITY_* */
  int      cameraCount;
  /* Each camera line as the benchmark reads it, the words joined by one
   * space; a line that follows a player by name has 0 for SLOT here and the
   * name in cameraName, "" otherwise. */
  char     camera[LV_DIR_CAMERAS_MAX][LV_DIR_LINE_MAX];
  char     cameraName[LV_DIR_CAMERAS_MAX][LV_DIR_PLAYER_MAX];
  int      line;                /* the shot line's number */
  int      cameraLine;          /* the first camera line's number, 0 for none */
  /* For each camera line, whether it is a track line: kept in camera[] as a
   * look line at 0 0 with its FACING, TILT, ZOOM and GLIDE, the tank it goes
   * with in cameraTrackSlot (or by name in cameraName). */
  bool     cameraTrack[LV_DIR_CAMERAS_MAX];
  int      cameraTrackSlot[LV_DIR_CAMERAS_MAX];
  /* For each camera line, how far below the chase angle a TILT under 0 puts
   * the eye: 0 none, 1 the lowest. Such a line is kept with TILT chase. */
  float    cameraLow[LV_DIR_CAMERAS_MAX];
  /* For each camera line, its TIME in seconds, as a float as the benchmark's
   * reader keeps it, for putting the lines in order of time. */
  float    cameraAt[LV_DIR_CAMERAS_MAX];
  int      own;                 /* LV_DIR_OWN_* */
  int      ownSlot;             /* for LV_DIR_OWN_SLOT */
  char     ownName[LV_DIR_PLAYER_MAX];  /* for LV_DIR_OWN_NAME */
  bool     minesHidden;         /* mines line: hidden */
  int      own3d;               /* own3d line: the 3D part's own player plus 1,
                                   0 for none (the own line's) */
  bool     hud;                 /* hud line: on */
  int      hudLine;             /* the hud line's number, 0 for none */
  bool     panel;               /* panel line: on */
  int      ground;              /* LV_DIR_GROUND_* */
  int      mapCamCount;         /* in order of time */
  LvDirMapCam mapCam[LV_DIR_MAPCAMS_MAX];
  int      mapCamLine;          /* the first mapcam line's number, 0 for none */
  int      changeCount;         /* in order of time */
  LvDirChange change[LV_DIR_CHANGES_MAX];
  /* Text, images, the window and the joins. */
  LvDirTextStyle style;
  int      textCount;
  LvDirText text[LV_DIR_TEXTS_MAX];
  int      imageCount;
  LvDirImage image[LV_DIR_IMAGES_MAX];
  int      frameCount;          /* in order of time */
  LvDirFrame frame[LV_DIR_FRAMES_MAX];
  int      frameLine;           /* the first frame line's number, 0 for none */
  bool     hasBackdrop;         /* its own backdrop, else the file's */
  uint8_t  backdrop[3];
  double   fadeIn, fadeOut;     /* seconds, 0 for none */
  uint8_t  fadeInColour[3], fadeOutColour[3];
  double   crossFade;           /* seconds into the next shot, 0 for a cut */
  int      crossLine;
} LvDirShot;

typedef struct LvDirector {
  char      log[LV_DIR_PATH_MAX];
  char      out[LV_DIR_PATH_MAX];
  bool      hasOut;             /* an out line was given */
  int       width, height;
  bool      fitExact;
  uint8_t   backdrop[3];
  int       rate;
  char      sequence[LV_DIR_PATH_MAX];  /* "" for none */
  char      video[LV_DIR_PATH_MAX];     /* "" for none */
  int       videoCrf;
  bool      videoKeepFrames;
  char      shotVideo[LV_DIR_PATH_MAX]; /* "" for none: pictures as files */
  char      join[LV_DIR_PATH_MAX];      /* "" for none */
  char      videoPreset[LV_DIR_PRESET_MAX];
  char      ffmpeg[LV_DIR_PATH_MAX];    /* the ffmpeg line's, "" for none */
  LvDirShot defaults;          /* what a new shot starts from */
  int       shotCount;
  LvDirShot shots[LV_DIR_SHOTS_MAX];
} LvDirector;

/* Every value at its default and no shots. */
void lvDirDefaults(LvDirector *d);

/* Reads a director file's text (len bytes, need not end in a NUL) over the
 * defaults and checks it whole. False at the first fault, with err holding
 * "line N: what is wrong" (or the fault alone, for one that is no line's). d
 * is large: allocate it, do not put it on the stack. */
bool lvDirParse(const char *text, size_t len, LvDirector *d,
                char *err, size_t errLen);

/* The largest whole zoom at which the classic view fits w by h, at most
 * LV_DIR_ZOOM_MAX; 0 when even zoom 1 does not fit. */
int lvDirFitZoom(int w, int h);

/* The zoom a shot's classic view is drawn at in run d. */
int lvDirShotZoom(const LvDirector *d, const LvDirShot *s);

/* The recording a shot is drawn from, as the file names it: the shot's own
 * log line's, else the file's; "" for a card. */
const char *lvDirShotLog(const LvDirector *d, const LvDirShot *s);

/* The quality's samples a pixel: 2 at low, 4 at medium and high, 8 at
 * ultra, as the game's quality levels have them. */
int lvDirQualitySamples(int quality);

/* The moment picture `frame` of a 3d shot shows, in microseconds after FROM:
 * frame/rate s exactly. The recording stands at the last whole entry at or
 * before it, and the 3D view eases what moves towards it. */
uint64_t lvDirFrameMicros(int frame, int rate);

/* Whether each picture is a whole number of log entries after the last:
 * rate divides 50. */
bool lvDirRateExact(int rate);

/* How many pictures a shot has at rate: one for every 1/rate s from FROM,
 * while that moment is before TO. */
int lvDirFrameCount(const LvDirShot *s, int rate);

/* The log entry picture `frame` of the shot shows, as a count of entries
 * after FROM: the one nearest frame/rate s after it. */
uint32_t lvDirFrameEntry(int frame, int rate);

/* Whether a shot draws the 3D view at any time: a 3d shot, or one with a
 * change. */
bool lvDirShotHas3d(const LvDirShot *s);

/* Whether a run of d draws the 3D view, and so needs the graphics card: a
 * shot drawn (skip[i] false; skip may be NULL for every shot) that is a 3d
 * shot or has a change. A card is never one. */
bool lvDirNeedsGpu(const LvDirector *d, const bool *skip);

/* Whether a shot draws its map and its 3D view in two skins: a shot with a
 * change that has a skin line of its own and a skin3d line. */
bool lvDirShotTwoSkins(const LvDirShot *s);

/* The mapcam lines in force at t seconds of the recording: the camera is
 * share (0 to 1, eased) of the way from line *from to line *to, the same
 * line once it is there. -1 for both when the shot has no mapcam line. */
void lvDirMapCamAt(const LvDirShot *s, double t, int *from, int *to, float *share);

/* A zoom share of the way from a to b, by the same share of each step:
 * a * (b / a) ^ share. */
float lvDirMapZoomBlend(float a, float b, float share);

/* How far the middle of the picture has gone from the one line's middle to
 * the other's when the zoom is lvDirMapZoomBlend(a, b, share) of the way:
 * the share that keeps one point of the map still in the picture, so a
 * glide that zooms is a zoom about that point. share itself when the two
 * zooms are the same. */
float lvDirMapCentreShare(float a, float b, float share);

/* The largest zoom at which w x h pixels show a box of squares the size
 * given, with half a square spare round it. */
float lvDirMapFitZoom(int w, int h, int squaresX, int squaresY);

/* Where a shot with changes is at t seconds of the recording, as the share of
 * the way from the 3D view (0) to the map (1): its own view's before the
 * first change, the way along a change while it runs (in time, evenly), and
 * the view a change went to after it. */
double lvDirChangePlace(const LvDirShot *s, double t);

/* How much of the game's panels (the hud line) the picture of t seconds of
 * the recording shows, 0 to 1, in a run at rate pictures a second: 0 for a
 * shot without them, otherwise the map's share of the shot one picture on
 * (lvDirChangePlace at t + 1/rate), so over a change to the 3D view they fade
 * out evenly and the last picture before its end has none. */
float lvDirHudAlpha(const LvDirShot *s, double t, int rate);

/* The seconds of the recording from which a shot draws the 3D view: its
 * warm-up's start for a shot that starts in the 3D view, the warm-up before
 * its first change to it otherwise (not before its own warm-up's start). A
 * shot with no 3D view gives a time after its end. */
double lvDir3dFrom(const LvDirShot *s);

/* The file name of a picture: pattern with {shot} and {frame} filled in.
 * False when it does not fit in out. */
bool lvDirFramePath(const char *pattern, const char *shot, int frame,
                    char *out, size_t outLen);

/* Whether a shot has anything this file adds over the view's own picture:
 * text, images, frame lines, fades or its own backdrop. A shot without is
 * written exactly as the view gives it. */
bool lvDirShotDressed(const LvDirShot *s);

/* Pictures in s seconds at rate, to the nearest whole picture. */
int lvDirSecondsFrames(double s, int rate);

/* The share of picture `frame` (of `frames`) of shot s that is the shot's own
 * rather than its fade colour, as num/den, by the fade rule in the comment at
 * the top. False (num = den = 1) for a picture outside both fades; *colour is
 * the fade's colour. */
bool lvDirFadeAt(const LvDirShot *s, int frame, int frames, int rate, int *num, int *den,
                 const uint8_t **colour);

/* The pictures a shot's cross-fade into the next takes: 0 for a cut. */
int lvDirCrossFrames(const LvDirector *d, const LvDirShot *s);

/* The whole run as one sequence: start[i] is shot i's first picture in it
 * (-1 for a shot left out, skip[i] true; skip may be NULL). Returns the
 * sequence's length in pictures. A shot's cross-fade goes into the next shot
 * not left out. */
int lvDirSequencePlan(const LvDirector *d, const bool *skip, int *start);

/* The fades checked against the shots drawn (skip as lvDirSequencePlan's): a
 * cross-fade needs a shot drawn after it, no fadeout of its own and no fadein
 * on the shot it fades into, and each shot drawn must be long enough for its
 * fades and the cross-fades into and out of it. lvDirParse checks with every
 * shot drawn; a run that leaves shots out checks again with its skip list.
 * False with err written, with the line's number. */
bool lvDirCheckFades(const LvDirector *d, const bool *skip, char *err, size_t errLen);

/* What picture k of the sequence is made of: shot a's picture fa, and, during
 * a cross-fade, shot b's picture fb over it at num/den (b = -1, num = 0
 * otherwise). False when k is outside the sequence. */
typedef struct LvDirBlend {
  int a, fa;
  int b, fb;
  int num, den;
} LvDirBlend;
bool lvDirSequenceAt(const LvDirector *d, const bool *skip, int k, LvDirBlend *blend);

/* A text's opacity at t seconds from its shot's first picture, its fade
 * taking fade seconds in and out: 0 outside FROM..TO. */
float lvDirTextAlpha(const LvDirText *t, double at, float fade);

/* Where a block of text bw x bh pixels goes in a w x h picture: its top left
 * corner, kept inside the picture where it fits. *align is the lines' own
 * alignment (LV_DIR_ALIGN_LEFT, _CENTRE or _RIGHT). */
void lvDirTextPlace(const LvDirText *t, int w, int h, int bw, int bh, int *left, int *top,
                    int *align);

/* The window at t seconds from the shot's first picture: its height as a share
 * of the frame's and its middle as shares of the frame's width and height.
 * False for a shot with no frame lines. */
bool lvDirFrameAt(const LvDirShot *s, double t, float *scale, float *x, float *y);

/* The largest SCALE among a shot's frame lines; 0 for none. */
float lvDirFrameMaxScale(const LvDirShot *s);

/* The whole zoom a classic shot with frame lines is drawn at in a frame h
 * pixels high: the shot's zoom when given, else the smallest whose view is as
 * tall as its largest window, 1 to LV_DIR_ZOOM_MAX. */
int lvDirWindowZoom(const LvDirShot *s, int h);

/* Splits an ffmpeg command line into words, as the ffmpeg line reads it: on
 * spaces and tabs, a word in double quotes kept whole. The words are copied
 * into buf and pointed at from words, which ends with NULL. The number of
 * words, or -1 when there are none, more than max - 1, or they do not fit in
 * buf, or a quote is not closed. */
int lvDirCommandWords(const char *command, char *buf, size_t bufLen, const char **words,
                      int max);

/* Whether name is one of libx264's presets. */
bool lvDirPresetOk(const char *name);

/* The way from the folder `from` to the file `to`, both whole paths ('/' or
 * '\' between parts, which are written as '/'), as a path relative to the
 * folder, e.g. "shots/a.mp4" or "../b/a.mp4". False when the two have no
 * start in common (another drive) or it does not fit in out. */
bool lvDirRelativePath(const char *from, const char *to, char *out, size_t outLen);

#ifdef __cplusplus
}
#endif

#endif /* DIRECTOR_FILE_H */
