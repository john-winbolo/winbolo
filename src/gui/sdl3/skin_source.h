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
 * Name:          skin_source.h
 * Purpose:
 *   Reads skin assets out of a directory or a .wsf/.zip
 *   archive through one name index, tracks the active
 *   skin, and enumerates the skins installed on disk.
 *********************************************************/

#ifndef SKIN_SOURCE_H
#define SKIN_SOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "skin_scene3d.h"   /* SkinScene3d, SKIN_COLOUR_NONE */

#ifdef __cplusplus
extern "C" {
#endif

#define SKIN_ID_MAX     160
#define SKIN_NAME_MAX   128
#define SKIN_NOTES_MAX  512
#define SKIN_PATH_MAX   512

typedef enum SkinKind {
    SKIN_KIND_BUILTIN = 0,   /* shipped under <base>/data/skins/ */
    SKIN_KIND_USER,          /* <prefpath>/skins/ or <base>/skins/ */
    SKIN_KIND_WORKSHOP       /* Steam Workshop install folder */
} SkinKind;

/* The filter a skin.ini recommends. Mirrors GfxTextureFilter so
   skin_source needs no dependency on the settings module;
   gfx_settings.c static-asserts that the two agree. */
#define SKIN_FILTER_NONE     (-1)
#define SKIN_FILTER_NEAREST    0
#define SKIN_FILTER_LINEAR     1
#define SKIN_FILTER_PIXELART   2

/* Colours a player can be assigned. Matches the log viewer's Team Colours
   dialog, which offers exactly these. */
#define SKIN_TEAM_COLOUR_COUNT 17

/* [MapPalette] section of skin.ini: what a map is drawn in once it is too
   small for its sprites - the map overview and the full screen map below 1x,
   and the map choosers at every zoomed-out rung. Each entry is 0xRRGGBB, or
   SKIN_COLOUR_NONE.

   "Palette" rather than "colours" because this name is written by skin
   authors, and palette is spelled the same either side of the Atlantic. The
   code behind it is map_colours, which follows the rest of this tree.

   Parsed here because reading skin.ini is this module's job; what the entries
   mean, and the built-in colours they replace, belong to map_colours.h. */
typedef struct SkinMapPalette {
    /* Ground, one per terrain family. */
    int32_t grass;
    int32_t swamp;
    int32_t rubble;
    int32_t crater;
    int32_t forest;
    int32_t road;
    int32_t river;
    int32_t deepSea;
    int32_t boat;
    int32_t building;
    int32_t halfBuilding;
    /* The shapes standing on it: the tank triangle, the pill disc and the
       base square, which share one colour per allegiance. markerSelf is the
       viewer's own tank where a view tells it apart from its allies; the game
       does not, and draws it markerGood. */
    int32_t markerSelf;
    int32_t markerGood;
    int32_t markerEvil;
    int32_t markerNeutral;
    /* The seventeen colours a player can be assigned, in the order the log
       viewer's Team Colours dialog lists them - Grey, Khaki, Green, Pink,
       Yellow, LightBlue, Orange, LightPurple, Aqua, LightGreen, LightGrey,
       Red, Blue, Brown, LightPink, PaleGreen, Purple. An array rather than
       seventeen named fields: they are one list, and every consumer indexes
       it by the player's assigned slot. */
    int32_t team[SKIN_TEAM_COLOUR_COUNT];
} SkinMapPalette;

/* [WindowPalette] section of skin.ini: the colours the classic window's
   status column is drawn in where it draws rather than shows the skin's art -
   the stock bars, the fills under the panels and the bars, and the numbers
   and the newswire. Each entry is 0xRRGGBB, or SKIN_COLOUR_NONE.

   Parsed here for the same reason as SkinMapPalette; what the entries colour,
   and the built-in colours they replace, belong to window_colours.h. */
typedef struct SkinWindowPalette {
    int32_t bars;      /* the tank's and the base's stock bars */
    int32_t barBoxes;  /* behind the bars, in their two boxes */
    int32_t panels;    /* the three status panels, an emptied slot in them,
                          and the builder's box */
    int32_t text;      /* kills and deaths, the newswire, the panels'
                          pillbox and base numbers */
} SkinWindowPalette;

/* [Skin] section of skin.ini. Absent keys leave empty strings / zeros,
   except recommendedFilter, whose "absent" is SKIN_FILTER_NONE, and
   mapPalette, windowPalette and scene3d, whose every entry is
   SKIN_COLOUR_NONE or SKIN_NUMBER_NONE. */
typedef struct SkinInfo {
    char     name[SKIN_NAME_MAX];
    char     author[SKIN_NAME_MAX];
    char     notes[SKIN_NOTES_MAX];
    uint64_t workshopId;      /* 0 = none */
    uint64_t workshopAuthor;  /* SteamID64 that published it, 0 = unknown */
    int      maxPixelDensity; /* 0 = unlimited */
    int      inGameRotate;    /* 0 or 1 */
    int      recommendedFilter; /* SKIN_FILTER_*, SKIN_FILTER_NONE = not set */
    SkinMapPalette mapPalette;  /* [MapPalette], every entry SKIN_COLOUR_NONE
                                   when the section is absent */
    SkinWindowPalette windowPalette; /* [WindowPalette], every entry
                                        SKIN_COLOUR_NONE when the section
                                        is absent */
    SkinScene3d    scene3d;    /* [Scene3d], the 3D view's world colours,
                                   every entry absent when the section is */
    SkinScene3dPalette scene3dPalette; /* [Scene3dPalette], the miniature
                                          look's palette, every entry
                                          absent when the section is */
    SkinScene3dBuildings scene3dBuildings; /* [Scene3dBuildings], the rules
                                              the 3D view lays its buildings
                                              out by, every entry absent when
                                              the section is */
    SkinScene3dCover scene3dCover; /* [Scene3dCover], how the 3D view's
                                      ground cover grows, every entry
                                      absent when the section is */
} SkinInfo;

/* Which of the two views a skin has anything for: art for the 2D view, models
   or colours for the 3D view, both, or neither (a skin of sounds alone). The
   two are bits, so SKIN_CONTENT_BOTH is the pair of them. */
typedef enum SkinContent {
    SKIN_CONTENT_NONE = 0,
    SKIN_CONTENT_2D   = 1,
    SKIN_CONTENT_3D   = 2,
    SKIN_CONTENT_BOTH = 3
} SkinContent;

/* One skin found on disk. Fixed size: nothing to free. */
typedef struct SkinEntry {
    char     id[SKIN_ID_MAX];          /* "builtin:x" / "user:x" / "workshop:x" */
    char     displayName[SKIN_NAME_MAX];
    char     path[SKIN_PATH_MAX];      /* absolute path to the dir or archive */
    SkinKind kind;
    SkinContent content;               /* skinSourceContent, worked out by the
                                          scan; NONE for a pending item or a
                                          skin that did not open */
    bool     pending;                  /* Workshop item subscribed but not
                                          installed yet: path is empty and it
                                          cannot be made active */
} SkinEntry;

typedef struct SkinSource SkinSource;   /* opaque */

/*********************************************************
 * NAME:          skinSourceOpen
 * PURPOSE:
 *   Opens a skin directory, a .wsf/.zip archive, or a
 *   directory holding exactly one .wsf/.zip and nothing
 *   else skin-like (that archive is opened instead).
 *   Builds the whole name index up front so every later
 *   lookup is a hash hit. Returns NULL on failure.
 *
 *   An archive's names and sizes are its author's, so the
 *   index leaves out what it will not trust: an entry whose
 *   name would climb out of the skin, one declaring more
 *   than 64 MB, everything past the 4096th, and the
 *   __MACOSX/ and .DS_Store housekeeping Finder's Compress
 *   adds (which would otherwise stop the single top-level
 *   folder being stripped).
 *********************************************************/
SkinSource *skinSourceOpen(const char *path);

/*********************************************************
 * NAME:          skinSourceClose
 * PURPOSE:
 *   Releases a source opened by skinSourceOpen.
 *********************************************************/
void        skinSourceClose(SkinSource *src);

/*********************************************************
 * NAME:          skinSourceExists
 * PURPOSE:
 *   True when the skin holds relName. Pure hash lookup:
 *   no file I/O for either source kind.
 *********************************************************/
bool        skinSourceExists(SkinSource *src, const char *relName);

/*********************************************************
 * NAME:          skinSourceHasFolder
 * PURPOSE:
 *   True when the skin holds any file directly in folder
 *   ("3d"), matched without regard to case; a folder
 *   inside it does not count. A walk of the index, and
 *   for a folder skin a look at each name in that folder
 *   to tell a file from a folder.
 *********************************************************/
bool        skinSourceHasFolder(SkinSource *src, const char *folder);

/*********************************************************
 * NAME:          skinSourceRead
 * PURPOSE:
 *   Reads relName into an SDL_malloc'ed buffer of len + 1
 *   bytes, NUL-terminated at [len] like SDL_LoadFile's, so
 *   the bytes can go straight to nsvgParse. The caller
 *   SDL_frees it. Leaves *buf / *len untouched on a miss.
 *********************************************************/
bool        skinSourceRead(SkinSource *src, const char *relName,
                           void **buf, size_t *len);

/*********************************************************
 * NAME:          skinSourceReadHead
 * PURPOSE:
 *   Reads at most max bytes from the start of relName into
 *   buf and writes how many it got, which is fewer than max
 *   only when the file is shorter. A zip entry is inflated
 *   only that far, so a header check on a large sheet does
 *   not cost the whole sheet. False on a miss or a read
 *   failure.
 *********************************************************/
bool        skinSourceReadHead(SkinSource *src, const char *relName,
                               void *buf, size_t max, size_t *got);

/*********************************************************
 * NAME:          skinSourceReadIni
 * PURPOSE:
 *   Fills out from the skin's skin.ini: its [Skin],
 *   [MapPalette], [WindowPalette], [Scene3d],
 *   [Scene3dPalette], [Scene3dBuildings] and
 *   [Scene3dCover] sections.
 *   Clears out first, so a missing ini leaves it empty and
 *   recommendedFilter SKIN_FILTER_NONE. Parsed once per
 *   source and cached, so calling it every frame is a
 *   struct copy.
 *********************************************************/
void        skinSourceReadIni(SkinSource *src, SkinInfo *out);

/*********************************************************
 * NAME:          skinSourceIs2dOnly
 * PURPOSE:
 *   True when the skin leaves the 3D view as it is built:
 *   no file in its 3d/ folder and no keys in its
 *   [Scene3d], [Scene3dPalette], [Scene3dBuildings] or
 *   [Scene3dCover] sections.
 *********************************************************/
bool        skinSourceIs2dOnly(SkinSource *src);

/*********************************************************
 * NAME:          skinSourceContent
 * PURPOSE:
 *   Which views the skin has anything for. 3D unless
 *   skinSourceIs2dOnly; 2D when it holds a sprite the tile
 *   sheet is built from (an .svg, a .png or an @Nx .png), a
 *   whole sheet or a background. By name alone: no image is
 *   read. A [MapPalette] or [WindowPalette] is not 2D art.
 *   Worked out once per source and kept, so it can be asked
 *   every frame. NONE for NULL.
 *********************************************************/
SkinContent skinSourceContent(SkinSource *src);

/*********************************************************
 * NAME:          skinSourceParseIniText
 * PURPOSE:
 *   Clears out and fills it from skin.ini's text exactly
 *   as skinSourceReadIni does for a skin's own file. text
 *   is NUL-terminated and is written to as it is read.
 *   For a tool that asks what the game makes of one line.
 *********************************************************/
void        skinSourceParseIniText(char *text, SkinInfo *out);

/*********************************************************
 * NAME:          skinMapPaletteKeyName
 * PURPOSE:
 *   The index'th [MapPalette] key as skin.ini spells it,
 *   NULL past the last.
 *********************************************************/
const char *skinMapPaletteKeyName(int index);

/*********************************************************
 * NAME:          skinWindowPaletteKeyName
 * PURPOSE:
 *   The index'th [WindowPalette] key as skin.ini spells
 *   it, NULL past the last.
 *********************************************************/
const char *skinWindowPaletteKeyName(int index);

/*********************************************************
 * NAME:          skinSourceEntryCount / skinSourceEntryName
 * PURPOSE:
 *   The names in the skin's index, as every lookup sees
 *   them: lower case, forward slashes, and an archive's
 *   single wrapping folder taken off. A folder skin's
 *   index also names the folders at its top level and in
 *   sounds/ and 3d/, which *isFolder (may be NULL) tells
 *   apart. NULL past the last. For a tool that lists what
 *   a skin holds; the game only looks names up.
 *********************************************************/
int         skinSourceEntryCount(SkinSource *src);
/* True where the source reads from an archive: a packed skin, or a folder
   holding one archive and nothing else skin-like. */
bool        skinSourceIsArchive(SkinSource *src);
const char *skinSourceEntryName(SkinSource *src, int index, bool *isFolder);

/*********************************************************
 * NAME:          skinSourceZipDirectory
 * PURPOSE:
 *   Writes the files at the top level of dir plus those in
 *   its sounds/ and 3d/ subfolders into outZip, the folders
 *   a skin's readers look in. wrapFolder, when given,
 *   prefixes every entry name with "<wrapFolder>/". What
 *   skinSourceOpen would leave out of the archive is left
 *   out of it, with a warning for each but the
 *   housekeeping: a name that would climb out of the skin,
 *   the __MACOSX/, .DS_Store and similar files desktop
 *   archivers and file managers add, a file over 64 MB,
 *   and every file past the 4096th. False on any failure.
 *********************************************************/
bool        skinSourceZipDirectory(const char *dir, const char *outZip,
                                   const char *wrapFolder /* NULL = none */);

/*********************************************************
 * NAME:          skinSourceExtractTo
 * PURPOSE:
 *   Writes every file the skin holds at its top level and
 *   directly in sounds/ and 3d/ into dir, creating dir,
 *   dir/sounds and dir/3d. Files anywhere else are left
 *   out, with a warning, since no reader finds them. Each
 *   file is read through the index, so the limits
 *   skinSourceOpen puts on an archive's entries hold here
 *   too. Names come from the index, so they arrive
 *   lowercased and forward-slashed — harmless, because
 *   every lookup is case-insensitive — and a name that
 *   would land outside dir fails the call. False on any
 *   failure.
 *********************************************************/
bool        skinSourceExtractTo(SkinSource *src, const char *dir);

/*********************************************************
 * NAME:          skinSourceResolveArchive
 * PURPOSE:
 *   Writes into out the path of the one .wsf/.zip dir
 *   holds, when dir holds exactly one archive and nothing
 *   else skin-like — the shape skinSourceOpen descends
 *   into, reading the archive rather than the folder.
 *   False for any other directory, leaving out untouched.
 *********************************************************/
bool        skinSourceResolveArchive(const char *dir, char *out,
                                     size_t outLen);

/*********************************************************
 * NAME:          skinSetWorkshopId
 * PURPOSE:
 *   Records the Workshop id, and the SteamID64 that
 *   published it, in the skin's skin.ini so a later publish
 *   updates that item instead of making a duplicate, and
 *   can tell the publisher's own item from one that came
 *   with someone else's skin. skinPath is a directory or a
 *   .wsf/.zip; an archive is unpacked, edited and rebuilt in
 *   place, and if it is the active source it is closed for
 *   the swap and reopened after, so the rename over it can
 *   go through on Windows. Every other key survives, and so
 *   does every file a reader could find (see
 *   skinSourceExtractTo for what is left out).
 *   authorSteamId 0 means unknown: any WorkshopAuthor line
 *   already there is left exactly as it was, neither
 *   replaced nor removed, because overwriting a known author
 *   with nothing loses information. False on any failure,
 *   leaving the original untouched.
 *********************************************************/
bool        skinSetWorkshopId(const char *skinPath, uint64_t id,
                              uint64_t authorSteamId);

/*********************************************************
 * NAME:          skinSetActive
 * PURPOSE:
 *   Records this id as the player's choice and loads its
 *   assets. NULL, "" or "default" clears to the built-in
 *   assets and returns true. An id that does not resolve
 *   leaves the built-in assets loaded and returns false,
 *   but is still recorded as the player's choice.
 *********************************************************/
bool         skinSetActive(const char *id);   /* NULL or "" or "default" = none */

/*********************************************************
 * NAME:          skinSetActiveFromPath
 * PURPOSE:
 *   Records this id as the player's choice and loads its
 *   assets from the directory or archive at path, without
 *   looking the id up in the scan locations. For a program
 *   that was told where the skin is and cannot find it by
 *   id: the standalone Log Viewer has no Steam connection,
 *   so a Workshop skin's folder is one the game saved for
 *   it. False, with the built-in assets loaded and the id
 *   still recorded, when id or path is empty or the path
 *   does not open.
 *********************************************************/
bool         skinSetActiveFromPath(const char *id, const char *path);

/*********************************************************
 * NAME:          skinGetActivePath
 * PURPOSE:
 *   Writes the directory or archive the loaded skin was
 *   opened from into out, "" for the built-in assets.
 *   True when a skin is loaded and its path fitted.
 *********************************************************/
bool         skinGetActivePath(char *out, size_t outLen);

/*********************************************************
 * NAME:          skinGetActive
 * PURPOSE:
 *   Id of the skin whose assets are loaded, "" for the
 *   built-in assets. Non-empty exactly when
 *   skinGetActiveSource() is non-NULL.
 *********************************************************/
const char  *skinGetActive(void);             /* "" when none */

/*********************************************************
 * NAME:          skinGetRequested
 * PURPOSE:
 *   The id the player last chose, "" for the built-in
 *   assets. Unlike skinGetActive it survives a load
 *   failure, so a Workshop skin that has not finished
 *   downloading is still the saved preference and comes
 *   back when the files do. This is what gets written to
 *   WinBolo.json.
 *********************************************************/
const char  *skinGetRequested(void);          /* "" = built-in assets */

/*********************************************************
 * NAME:          skinGetActiveSource
 * PURPOSE:
 *   The active skin's source, NULL when none is active.
 *   Owned by the registry; do not close it.
 *********************************************************/
SkinSource  *skinGetActiveSource(void);       /* NULL when none */

/*********************************************************
 * NAME:          skinSourceLock / skinSourceUnlock
 * PURPOSE:
 *   Hold the module's lock across more than one call.
 *
 *   The individual calls take it for themselves, so most
 *   callers need neither. This is for a caller that asks
 *   skinGetActiveSource for a pointer and then uses it:
 *   skinSetActive closes and frees the active source, so
 *   the pointer is only good for as long as the lock is
 *   held. map_colours does this to read [MapPalette] from
 *   the map chooser's preview worker thread.
 *
 *   Reentrant, so the calls made while it is held may take
 *   it again. Do not hold it across anything slow.
 *********************************************************/
void         skinSourceLock(void);
void         skinSourceUnlock(void);

/*********************************************************
 * NAME:          skinSourceSerial
 * PURPOSE:
 *   A number unique to this source for the life of the
 *   process, 0 for NULL. Key caches on it rather than on
 *   the pointer: skinSetActive closes one source and opens
 *   the next, and the allocator can hand the new one the
 *   old one's address.
 *********************************************************/
uint64_t     skinSourceSerial(const SkinSource *src);

/*********************************************************
 * NAME:          skinActiveChangeCount
 * PURPOSE:
 *   A count that moves every time the active source is
 *   closed or replaced. It is read without the module's
 *   lock, and it moves before the old source is closed,
 *   with the lock held until the new one is in place. So
 *   a cache built from the active source under the lock
 *   may be used without the lock for as long as the count
 *   it was built at still stands.
 *********************************************************/
int          skinActiveChangeCount(void);

/*********************************************************
 * NAME:          skinScanCount
 * PURPOSE:
 *   How many skins the scan locations hold, so a caller
 *   can size the buffer skinScan fills.
 *********************************************************/
int skinScanCount(void);

/*********************************************************
 * NAME:          skinScan
 * PURPOSE:
 *   Writes up to max skins into out and returns how many
 *   it wrote. Locations are walked user-first and the
 *   first hit for a given id wins.
 *********************************************************/
int skinScan(SkinEntry *out, int max);        /* returns entries written */

#ifdef __cplusplus
}
#endif

#endif /* SKIN_SOURCE_H */
