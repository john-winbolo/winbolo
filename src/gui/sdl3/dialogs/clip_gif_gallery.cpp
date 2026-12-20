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
 * Name:          clip_gif_gallery.cpp
 * Purpose:       The GIF gallery: every clip export, from the
 *                game's replay or from the Log Viewer, is kept
 *                in a "clips" folder under the pref folder with
 *                a metadata file beside it (clip_gif_core.h),
 *                and a window lists them newest first with when
 *                each was made, the map and the players, the
 *                GIFs from the game that is open above the
 *                earlier ones. The selected GIF plays in the
 *                window, can be copied to the clipboard or
 *                deleted, and its path opens its folder.
 *                The screen that shows it gives it the
 *                renderer, the window and the open game
 *                (clip_gif_gallery.h).
 *********************************************************/

#include <cfloat>   /* FLT_MAX */
#include <climits>  /* INT_MAX */
#include <cstdio>   /* snprintf / FILENAME_MAX */

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"         /* ImTextCalcWordWrapNextLineStart — the path link's lines */
/* CLIP_GIF_GALLERY_BUILT, ClipGifGalleryHost and the calls this file
 * defines; ClipGifMeta through clip_gif_core.h. */
#include "clip_gif_gallery.h"
#include "imgui_dialog_utils.h"     /* imguiHelpTooltip / imguiHandOnHover */
#include "clip_gif_clipboard.h"     /* clipGifCopyFileToClipboard / clipGifShowFileInFolder */
#include "stb_image_gif_capped.h"   /* stbiGifStream* — the preview's frames, one at a time */
#include "../../lang.h"             /* langGetText / STR_CLIPGIF_* */

#if CLIP_GIF_GALLERY_BUILT

/* The format's name, as the export's own modal and message boxes use it. */
static const char *const GALLERY_GIF_TITLE = "GIF";

/* How long a "Copied." line stays up. */
static const Uint64 GALLERY_MSG_MS = 3000;

/* How long an item must stay selected before its GIF is decoded, so moving
 * down the list with the keys or a controller does not decode every file on
 * the way. */
static const Uint64 GALLERY_DECODE_DELAY_MS = 150;

/* The players line: every name and the ", " between them. */
#define GALLERY_PLAYERS_LEN \
    (CLIP_GIF_META_MAX_PLAYERS * (CLIP_GIF_META_NAME_LEN + 2))

/* The text of one list row, made once when the list is read rather than on
 * every frame: the first line ("<when>  <map>") with the row's "##gif" id on
 * the end, and the players line. The widths are measured with the font the
 * list was last drawn with (s_gal.rowsFont and s_gal.rowsFontSize). */
typedef struct GalleryRowText {
    char  label[CLIP_GIF_META_MAP_LEN + 48 + 8];
    int   textLen;   /* the first line's length, without the id */
    char  players[GALLERY_PLAYERS_LEN];
    float textW;
    float playersW;
} GalleryRowText;

/* The selected GIF, playing: the file's bytes, a stream that reads them one
 * frame at a time as each frame falls due (and starts again at the end), and
 * one streaming texture the current frame is copied into. So the GPU holds a
 * single frame, and memory a few, however long the clip is. */
typedef struct ClipGifPreview {
    char         file[CLIP_GIF_META_FILE_LEN] = "";  /* which item this is */
    bool         failed   = false;  /* the file did not open as a GIF */
    bool         tooLarge = false;  /* over CLIP_GIF_PREVIEW_MAX_BYTES, not shown */
    void        *data     = nullptr; /* the file's bytes, SDL_LoadFile's */
    StbiGifStream *stream = nullptr;
    int          w       = 0;
    int          h       = 0;
    /* The GIF has one frame only, found when the first read after it gave
     * nothing: the frame stays and the stream is not read again. */
    bool         still   = false;
    Uint64       nextAtMs = 0;
    SDL_Texture *tex     = nullptr;
} ClipGifPreview;

typedef struct ClipGifGalleryState {
    bool         open      = false;
    bool         focus     = false;  /* bring the window to the front once */
    bool         needScan  = true;
    /* Set when the open window is drawn, or opened, and cleared by the
     * poll each lobby frame. Still clear at the poll means the last frame
     * did not draw the window (another lobby view was showing). */
    bool         renderedThisFrame = false;
    ClipGifMeta *items     = nullptr;  /* SDL_malloc'd by the scan */
    /* count rows of text, in the order of items, made by the scan; null
     * when there was no memory for them, and each row is then made as it
     * is drawn. */
    GalleryRowText *rows   = nullptr;
    /* The font the rows' widths were measured with; null for not yet. */
    ImFont      *rowsFont  = nullptr;
    float        rowsFontSize = 0.0f;
    int          count     = 0;
    int          selected  = -1;
    /* The id of the game whose replay the reel had open at the last scan
     * (empty for none), and how many items at the front of the list are
     * from it. A new id reads the list again. */
    char         game[CLIP_GIF_META_GAME_LEN] = "";
    int          currentCount = 0;
    /* The file to select after the next scan: the GIF just added. */
    char         selectFile[CLIP_GIF_META_FILE_LEN] = "";
    ClipGifPreview preview;
    /* The item the selection last moved to, and when, for
     * GALLERY_DECODE_DELAY_MS. */
    char         waitFile[CLIP_GIF_META_FILE_LEN] = "";
    Uint64       waitSinceMs = 0;
    /* <pref folder>/clips, found when the window opens or a GIF is added,
     * rather than asking SDL for the pref folder every frame. Empty while it
     * is not known. */
    char         dir[FILENAME_MAX] = "";
    /* The last copy, delete, folder or add result, as a lang id (0 for
     * none), and until when it shows. msgFile is the {string1} of that
     * line: the file an add could not write. */
    langid       msg       = 0;
    bool         msgError  = false;
    Uint64       msgUntilMs = 0;
    char         msgFile[CLIP_GIF_META_FILE_LEN] = "";
    /* The GIF the delete question is about, set when the question opens, so
     * a selection that moves under it does not change which file goes. */
    char         deleteFile[CLIP_GIF_META_FILE_LEN] = "";
    /* The GIF the player said Yes to deleting, removed at the start of a
     * later frame (galleryPendingDeleteStep) rather than inside the
     * question: the frame that asked has already queued the preview's
     * texture to be drawn, so it cannot be destroyed until that frame is
     * drawn. */
    char         pendingDelete[CLIP_GIF_META_FILE_LEN] = "";
    /* The picture size of sizeFile before it is decoded, from its metadata
     * or its GIF header (0 when neither gave it), so the room the picture
     * takes is kept while it loads. Found once for each selection. */
    char         sizeFile[CLIP_GIF_META_FILE_LEN] = "";
    int          sizeW     = 0;
    int          sizeH     = 0;
    /* The screen that draws the window this frame (clipGifGalleryRender):
     * the preview's texture is made on its renderer, and Copy gives its
     * window the clipboard. */
    SDL_Renderer *renderer = nullptr;
    SDL_Window   *window   = nullptr;
} ClipGifGalleryState;

/* The list's width, in unscaled pixels, as the splitter beside it last left
 * it. Outside s_gal so the shutdown's reset keeps it for the session. */
static float s_galListW = 260.0f;

static ClipGifGalleryState s_gal;

/* Finds <pref folder>/clips, the same folder the export wrote to under a
 * controller before the gallery, and keeps it in s_gal.dir. SDL is asked only
 * while the folder is not known: SDL_GetPrefPath makes the folder each time
 * it is called. False when SDL has no pref folder. */
static bool galleryFindDir(void) {
    if (s_gal.dir[0] != '\0') {
        return true;
    }
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (prefDir == NULL) {
        return false;
    }
    int n = snprintf(s_gal.dir, sizeof(s_gal.dir), "%sclips", prefDir);
    SDL_free(prefDir);
    if (n <= 0 || (size_t)n >= sizeof(s_gal.dir)) {
        s_gal.dir[0] = '\0';
        return false;
    }
    return true;
}

/* The folder and the file, with the platform's own separator, as the path
 * is also shown to the player. */
static bool galleryPath(char *out, size_t outLen, const char *file) {
    if (s_gal.dir[0] == '\0') {
        return false;
    }
#ifdef _WIN32
    int n = snprintf(out, outLen, "%s\\%s", s_gal.dir, file);
#else
    int n = snprintf(out, outLen, "%s/%s", s_gal.dir, file);
#endif
    return n > 0 && (size_t)n < outLen;
}

static bool galleryWriteBytes(const char *path, const void *data, size_t len) {
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (io == NULL) {
        return false;
    }
    bool ok = (SDL_WriteIO(io, data, len) == len);
    if (!SDL_CloseIO(io)) {
        ok = false;
    }
    return ok;
}

static void galleryPreviewFree(void) {
    if (s_gal.preview.tex != nullptr) {
        SDL_DestroyTexture(s_gal.preview.tex);
    }
    /* The stream reads the bytes, so it goes first. */
    stbiGifStreamClose(s_gal.preview.stream);
    SDL_free(s_gal.preview.data);
    s_gal.preview = ClipGifPreview{};
}

static void galleryFreeItems(void) {
    SDL_free(s_gal.items);
    s_gal.items    = nullptr;
    SDL_free(s_gal.rows);
    s_gal.rows     = nullptr;
    s_gal.rowsFont = nullptr;
    s_gal.count    = 0;
    s_gal.selected = -1;
}

/* ── Playing the preview ────────────────────────────────────────── */

/* The next frame of the GIF into the texture, and when the one after it is
 * due. At the end of the GIF the stream starts again; a GIF of one frame
 * keeps that frame and is not read again. */
static void galleryPreviewShowNext(void) {
    ClipGifPreview &p = s_gal.preview;
    if (p.tex == nullptr || p.stream == nullptr || p.still) {
        return;
    }
    const stbi_uc *px = nullptr;
    int delay = 0;
    if (!stbiGifStreamNext(p.stream, &px, &delay)) {
        if (stbiGifStreamFramesRead(p.stream) <= 1) {
            p.still = true;
            return;
        }
        stbiGifStreamRewind(p.stream);
        if (!stbiGifStreamNext(p.stream, &px, &delay)) {
            p.still = true;  /* read once, it does not read again */
            return;
        }
    }
    SDL_UpdateTexture(p.tex, NULL, px, p.w * 4);
    /* A delay of 0 or 1 cs is read as the browsers' 100 ms. */
    if (delay < 20) {
        delay = 100;
    }
    p.nextAtMs = SDL_GetTicks() + (Uint64)delay;
}

/* Opens item's GIF as the preview: the file read into memory, a stream over
 * it and its first frame in a new texture. The old preview is let go first,
 * so two files are never held at once. A file that is not a GIF or has no
 * frame that decodes, or is over the preview's memory limit, leaves the
 * preview marked failed or too large, so the window says so instead of
 * trying again every frame. */
static void galleryPreviewOpen(const ClipGifMeta *item) {
    galleryPreviewFree();
    ClipGifPreview &p = s_gal.preview;
    SDL_strlcpy(p.file, item->gifFile, sizeof(p.file));
    char path[FILENAME_MAX];
    if (!galleryPath(path, sizeof(path), item->gifFile)) {
        p.failed = true;
        return;
    }
    /* A file over the limit is not read: its bytes alone would be over it.
     * If the size cannot be found, the load below runs as before. The read
     * is on this thread; a clip the game made is a few hundred KB, so it is
     * over in a moment. */
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path, &info) &&
        info.size > (Uint64)CLIP_GIF_PREVIEW_MAX_BYTES) {
        p.tooLarge = true;
        return;
    }
    size_t len = 0;
    p.data = SDL_LoadFile(path, &len);
    if (p.data == nullptr || len == 0) {
        p.failed = true;
        return;
    }
    if (len > (size_t)INT_MAX) {
        p.tooLarge = true;  /* stb takes an int length */
        return;
    }
    int tooLarge = 0;
    p.stream = stbiGifStreamOpen((const stbi_uc *)p.data, (int)len,
                                 CLIP_GIF_PREVIEW_MAX_BYTES, &p.w, &p.h,
                                 &tooLarge);
    if (p.stream == nullptr) {
        if (tooLarge) {
            p.tooLarge = true;
        } else {
            p.failed = true;
        }
        return;
    }
    SDL_Renderer *renderer = s_gal.renderer;
    p.tex = (renderer != NULL)
                ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                    SDL_TEXTUREACCESS_STREAMING, p.w, p.h)
                : NULL;
    if (p.tex == NULL) {
        p.failed = true;
        return;
    }
    galleryPreviewShowNext();
    if (stbiGifStreamFramesRead(p.stream) == 0) {
        /* Not one frame decodes (a file cut off inside its header opens as
         * a GIF but gives no frame). The texture goes, so the window shows
         * the failure text rather than a picture nothing was copied into. */
        SDL_DestroyTexture(p.tex);
        p.tex = nullptr;
        p.still = false;
        p.failed = true;
    }
}

/* Each frame, for the selected item: opens its GIF once it has stayed
 * selected for GALLERY_DECODE_DELAY_MS. */
static void galleryPreviewUpdate(const ClipGifMeta *item) {
    if (SDL_strcmp(s_gal.waitFile, item->gifFile) != 0) {
        /* A new selection: the old item's frames are not shown under it. */
        SDL_strlcpy(s_gal.waitFile, item->gifFile, sizeof(s_gal.waitFile));
        s_gal.waitSinceMs = SDL_GetTicks();
        if (SDL_strcmp(s_gal.preview.file, item->gifFile) != 0) {
            galleryPreviewFree();
        }
        return;
    }
    if (SDL_strcmp(s_gal.preview.file, item->gifFile) == 0) {
        return;
    }
    if (SDL_GetTicks() - s_gal.waitSinceMs >= GALLERY_DECODE_DELAY_MS) {
        galleryPreviewOpen(item);
    }
}

/* ── The list ───────────────────────────────────────────────────── */

static void galleryJoinPlayers(const ClipGifMeta *m, char *out, size_t outLen);

/* Makes the text of m's row. The widths are measured later, when the list
 * is drawn, as only then is the font known. */
static void galleryRowFill(const ClipGifMeta *m, GalleryRowText *r) {
    char when[32];
    clipGifFormatTime(m->createdUnix, when, sizeof(when));
    char text[CLIP_GIF_META_MAP_LEN + 48];
    snprintf(text, sizeof(text), "%s  %s", when, m->map);
    r->textLen = (int)SDL_strlen(text);
    snprintf(r->label, sizeof(r->label), "%s##gif", text);
    galleryJoinPlayers(m, r->players, sizeof(r->players));
    r->textW    = 0.0f;
    r->playersW = 0.0f;
}

/* Measures r's two lines with the current font. */
static void galleryRowMeasure(GalleryRowText *r) {
    r->textW = ImGui::CalcTextSize(r->label, r->label + r->textLen).x;
    r->playersW = (r->players[0] != '\0')
                      ? ImGui::CalcTextSize(r->players).x
                      : 0.0f;
}

/* Read the folder again, put the GIFs from the open game first, and keep (or
 * move to) the selection by file name, since the scan's order is newest first
 * and a new GIF shifts every index. */
static void galleryRescan(const char *gameId) {
    char keep[CLIP_GIF_META_FILE_LEN] = "";
    if (s_gal.selectFile[0] != '\0') {
        SDL_strlcpy(keep, s_gal.selectFile, sizeof(keep));
    } else if (s_gal.selected >= 0 && s_gal.selected < s_gal.count) {
        SDL_strlcpy(keep, s_gal.items[s_gal.selected].gifFile, sizeof(keep));
    }
    s_gal.selectFile[0] = '\0';
    s_gal.sizeFile[0] = '\0';  /* found again from the new list */
    galleryFreeItems();

    if (galleryFindDir()) {
        s_gal.count = clipGifGalleryScan(s_gal.dir, &s_gal.items);
    }
    SDL_strlcpy(s_gal.game, gameId, sizeof(s_gal.game));
    s_gal.currentCount =
        clipGifMetaCurrentGameFirst(s_gal.items, s_gal.count, s_gal.game);
    /* The rows' text, after the order above is final. */
    if (s_gal.count > 0) {
        s_gal.rows = (GalleryRowText *)SDL_malloc((size_t)s_gal.count *
                                                  sizeof(GalleryRowText));
        for (int i = 0; s_gal.rows != nullptr && i < s_gal.count; i++) {
            galleryRowFill(&s_gal.items[i], &s_gal.rows[i]);
        }
    }
    s_gal.selected = (s_gal.count > 0) ? 0 : -1;
    for (int i = 0; keep[0] != '\0' && i < s_gal.count; i++) {
        if (SDL_strcmp(s_gal.items[i].gifFile, keep) == 0) {
            s_gal.selected = i;
            break;
        }
    }
    s_gal.needScan = false;
}

static void galleryShowMessage(langid id, bool error, const char *file) {
    s_gal.msg        = id;
    s_gal.msgError   = error;
    s_gal.msgUntilMs = SDL_GetTicks() + GALLERY_MSG_MS;
    SDL_utf8strlcpy(s_gal.msgFile, file ? file : "", sizeof(s_gal.msgFile));
}

void clipGifGalleryOpen(void) {
    galleryFindDir();
    s_gal.open     = true;
    s_gal.focus    = true;
    s_gal.needScan = true;
    /* The window may first be drawn after the next poll, so the poll must
     * not count this frame as one the window was missing from. */
    s_gal.renderedThisFrame = true;
}

bool clipGifGalleryIsOpen(void) {
    return s_gal.open;
}

void clipGifGalleryAdd(const void *data, size_t len, const ClipGifMeta *meta,
                       const char *baseName) {
    if (data == NULL || len == 0 || meta == NULL) {
        return;
    }
    /* The gallery opens whatever happens below, so a GIF that could not be
     * kept is never dropped without a word. */
    s_gal.open     = true;
    s_gal.focus    = true;
    s_gal.needScan = true;
    s_gal.renderedThisFrame = true;  /* as in clipGifGalleryOpen */
    if (!galleryFindDir()) {
        /* The same words iOS uses when its copy in Documents fails. */
        galleryShowMessage(STR_CLIPGIF_SAVE_FAILED_IOS, true,
                           GALLERY_GIF_TITLE);
        return;
    }
    SDL_CreateDirectory(s_gal.dir);

    /* <map>_<mmss>_<date>-<time>.gif, with a number on the end in the rare
     * case two land in the same second, so nothing already in the gallery is
     * written over. */
    char stamp[32];
    clipGifFormatFileStamp(meta->createdUnix, stamp, sizeof(stamp));
    char file[CLIP_GIF_META_FILE_LEN];
    char path[FILENAME_MAX];
    bool named = false;
    for (int n = 1; n <= CLIP_GIF_FILE_NAME_MAX_N && !named; n++) {
        if (!clipGifFileName(file, sizeof(file), baseName, stamp, n) ||
            !galleryPath(path, sizeof(path), file)) {
            break;
        }
        SDL_PathInfo info;
        named = !SDL_GetPathInfo(path, &info);
    }
    if (!named || !galleryWriteBytes(path, data, len)) {
        if (named) {
            /* No file was there before (the name loop checked), so whatever
             * is there now is this write's part file: remove it, or it would
             * be listed as a GIF that cannot be opened. */
            SDL_RemovePath(path);
        }
        galleryShowMessage(STR_CLIPGIF_SAVE_FAILED_IOS, true,
                           named ? file : GALLERY_GIF_TITLE);
        return;
    }
    /* The metadata is extra: a GIF whose metadata did not write is still
     * listed, under the file's own time. */
    char metaPath[FILENAME_MAX];
    if (clipGifMetaPathFor(path, metaPath, sizeof(metaPath))) {
        clipGifMetaWriteFile(metaPath, meta);
    }
    SDL_strlcpy(s_gal.selectFile, file, sizeof(s_gal.selectFile));
}

/* Runs once per frame of the screen that shows the gallery, before that
 * frame is drawn. Lets go of the decoded frames, the texture, a decode still
 * running and the list when the open window was not drawn on the last frame,
 * because the player is on another lobby view. The window stays open and
 * reads the list again when it is next drawn. */
void clipGifGalleryPoll(void) {
    if (s_gal.open && !s_gal.renderedThisFrame) {
        /* Selects the same GIF after the next scan. */
        if (s_gal.selectFile[0] == '\0' && s_gal.selected >= 0 &&
            s_gal.selected < s_gal.count) {
            SDL_strlcpy(s_gal.selectFile, s_gal.items[s_gal.selected].gifFile,
                        sizeof(s_gal.selectFile));
        }
        galleryPreviewFree();
        galleryFreeItems();
        s_gal.waitFile[0] = '\0';
        s_gal.needScan = true;
    }
    s_gal.renderedThisFrame = false;
}

void clipGifGalleryShutdown(void) {
    galleryPreviewFree();
    galleryFreeItems();
    s_gal = ClipGifGalleryState{};
}

void clipGifGalleryClose(void) {
    /* The same as a shutdown: the window closes, and the list is read again
     * the next time it opens. */
    clipGifGalleryShutdown();
}

/* ── The window ─────────────────────────────────────────────────── */

/* "a, b, c" from the item's players. */
static void galleryJoinPlayers(const ClipGifMeta *m, char *out, size_t outLen) {
    out[0] = '\0';
    for (int i = 0; i < m->playerCount; i++) {
        if (i > 0) SDL_strlcat(out, ", ", outLen);
        SDL_strlcat(out, m->players[i], outLen);
    }
}

/* Open-gallery control for the transport row: a drawn glyph of two stacked
 * frames, so it needs no new art and follows the text colour and UI scale
 * the way the recording mode button does. The tooltip names it. */
bool clipGifGalleryButton(const char *id) {
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float lineH = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::Button(id, ImVec2(lineH + sty.FramePadding.x * 2.0f,
                                            lineH + sty.FramePadding.y * 2.0f));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    ImVec2 a(p.x + sty.FramePadding.x + 1.0f, p.y + sty.FramePadding.y + 1.0f);
    const float side = lineH - 2.0f;
    const float off  = side * 0.28f;
    /* The back frame, up and to the right, then the front one filled in
     * part so the two read as a stack of pictures. */
    dl->AddRect(ImVec2(a.x + off, a.y), ImVec2(a.x + side, a.y + side - off),
                col, 0.0f, 0, 1.0f);
    dl->AddRectFilled(ImVec2(a.x, a.y + off),
                      ImVec2(a.x + side - off, a.y + side),
                      ImGui::GetColorU32(ImGuiCol_Button));
    dl->AddRect(ImVec2(a.x, a.y + off), ImVec2(a.x + side - off, a.y + side),
                col, 0.0f, 0, 1.0f);
    imguiHelpTooltip(langGetText(STR_CLIPGIF_GALLERY_TITLE));
    return clicked;
}

/* Removes the gallery GIF file (a name in the folder) and its metadata file.
 * A preview of that GIF is let go of first, so its frames and texture do not
 * keep it (the file itself was read into memory and closed when the preview
 * opened). The selection moves to the row that takes its place in the list.
 * Runs before the window is begun (galleryPendingDeleteStep), so no texture
 * it frees is queued to be drawn. Always returns true: nothing makes the
 * delete wait for a later frame now that no worker holds the file open. */
static bool galleryDelete(const char *file) {
    int index = -1;
    for (int i = 0; i < s_gal.count; i++) {
        if (SDL_strcmp(s_gal.items[i].gifFile, file) == 0) {
            index = i;
            break;
        }
    }
    char path[FILENAME_MAX];
    if (index < 0 || !galleryPath(path, sizeof(path), file)) {
        return true;
    }
    if (SDL_strcmp(s_gal.preview.file, file) == 0) {
        galleryPreviewFree();
    }
    if (!clipGifDeleteFiles(path)) {
        galleryShowMessage(STR_CLIPGIF_DELETE_FAILED, true, NULL);
        return true;
    }
    /* The row to select is named by its file, as the scan finds it again. Its
     * index in the new list is one less than in this list when it was below
     * the removed row. */
    int next = clipGifSelectAfterRemove(s_gal.count, index);
    if (next >= 0) {
        int old = (next < index) ? next : next + 1;
        SDL_strlcpy(s_gal.selectFile, s_gal.items[old].gifFile,
                    sizeof(s_gal.selectFile));
    } else {
        s_gal.selectFile[0] = '\0';
    }
    s_gal.selected = -1;
    s_gal.needScan = true;
    return true;
}

/* Each frame, before the window is begun: carries out the delete the player
 * said Yes to, or leaves it for a later frame while galleryDelete waits. The
 * list is read first when it is due (for example after the window was not
 * drawn and the poll let go of it), so the file is found in it. */
static void galleryPendingDeleteStep(const char *gameId) {
    if (s_gal.pendingDelete[0] == '\0') {
        return;
    }
    if (s_gal.needScan) {
        galleryRescan(gameId);
    }
    char file[CLIP_GIF_META_FILE_LEN];
    SDL_strlcpy(file, s_gal.pendingDelete, sizeof(file));
    if (galleryDelete(file)) {
        s_gal.pendingDelete[0] = '\0';
    }
}

/* The path as a link: the link colour, underlined, wrapped to the width
 * there is, with the hand cursor over it. Mouse, keys and controller can
 * all press it. Returns true when it is pressed. */
static bool galleryPathLink(const char *id, const char *text) {
    ImFont *font = ImGui::GetFont();
    const float size  = ImGui::GetFontSize();
    const float lineH = ImGui::GetTextLineHeight();
    float wrapW = ImGui::GetContentRegionAvail().x;
    if (wrapW < size) wrapW = size;

    /* The lines, as ImGui's own wrapped text breaks them. A path with no
     * space in it breaks inside a word when the word is wider than the room;
     * at least one character goes on each line, so the loop always ends. */
    enum { MAX_LINES = 16 };
    const char *lineStart[MAX_LINES];
    const char *lineEnd[MAX_LINES];
    int lines = 0;
    float maxW = 0.0f;
    const char *end = text + SDL_strlen(text);
    const char *t = text;
    while (t < end && lines < MAX_LINES) {
        const char *e = font->CalcWordWrapPosition(size, t, end, wrapW);
        if (e <= t) {
            e = t + 1;
            while (e < end && ((unsigned char)*e & 0xC0) == 0x80) {
                e++;
            }
        }
        lineStart[lines] = t;
        lineEnd[lines]   = e;
        float w = font->CalcTextSizeA(size, FLT_MAX, 0.0f, t, e).x;
        if (w > maxW) maxW = w;
        lines++;
        t = ImTextCalcWordWrapNextLineStart(e, end);
    }
    if (lines == 0) {
        return false;
    }

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(
        id, ImVec2(SDL_max(maxW, 1.0f), lineH * (float)lines),
        ImGuiButtonFlags_EnableNav);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(hovered ? ImGuiCol_ButtonHovered
                                                 : ImGuiCol_TextLink);
    for (int i = 0; i < lines; i++) {
        const float y = pos.y + lineH * (float)i;
        dl->AddText(font, size, ImVec2(pos.x, y), col, lineStart[i],
                    lineEnd[i]);
        const float w =
            font->CalcTextSizeA(size, FLT_MAX, 0.0f, lineStart[i], lineEnd[i])
                .x;
        const float uy = IM_TRUNC(y + size) - 0.5f;
        dl->AddLine(ImVec2(pos.x, uy), ImVec2(pos.x + w, uy), col, 1.0f, ImDrawFlags_StrokeLegacy);
    }
    return pressed;
}

/* The width and height in a GIF file's header: the logical screen size,
 * little-endian, in bytes 6 to 9 after "GIF87a" or "GIF89a". False when the
 * file cannot be read or is not a GIF. */
static bool galleryGifHeaderSize(const char *path, int *w, int *h) {
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (io == NULL) {
        return false;
    }
    Uint8 head[10];
    const bool read = (SDL_ReadIO(io, head, sizeof(head)) == sizeof(head));
    SDL_CloseIO(io);
    if (!read || SDL_memcmp(head, "GIF", 3) != 0) {
        return false;
    }
    *w = (int)head[6] | ((int)head[7] << 8);
    *h = (int)head[8] | ((int)head[9] << 8);
    return *w > 0 && *h > 0;
}

/* The size item's picture has before it is decoded: the metadata's size,
 * else the GIF header's, found once when the selection moves to it. */
static void galleryKnownSize(const ClipGifMeta *item, const char *path,
                             bool havePath, int *w, int *h) {
    if (SDL_strcmp(s_gal.sizeFile, item->gifFile) != 0) {
        SDL_strlcpy(s_gal.sizeFile, item->gifFile, sizeof(s_gal.sizeFile));
        s_gal.sizeW = 0;
        s_gal.sizeH = 0;
        if (item->width > 0 && item->height > 0) {
            s_gal.sizeW = item->width;
            s_gal.sizeH = item->height;
        } else if (!havePath ||
                   !galleryGifHeaderSize(path, &s_gal.sizeW, &s_gal.sizeH)) {
            s_gal.sizeW = 0;
            s_gal.sizeH = 0;
        }
    }
    *w = s_gal.sizeW;
    *h = s_gal.sizeH;
}

/* A picture of w by h fitted inside maxW by maxH, keeping its shape, and
 * never drawn larger than twice its own size so a small crop stays sharp
 * enough to read. A size that is not known takes all the room. */
static ImVec2 galleryFitSize(int w, int h, float maxW, float maxH) {
    if (w <= 0 || h <= 0) {
        return ImVec2(maxW, maxH);
    }
    float scale = maxW / (float)w;
    if ((float)h * scale > maxH) scale = maxH / (float)h;
    if (scale > 2.0f) scale = 2.0f;
    return ImVec2((float)w * scale, (float)h * scale);
}

#define GALLERY_DELETE_POPUP "###clipgifdelete"

/* The question before a delete, a plain Yes / No. No has the focus, so a
 * stray press of the confirm button does not delete. Escape and the
 * controller's cancel button answer No: ImGui's own nav cancel does not
 * close a modal. Yes only notes the file; the delete is done at the start
 * of the next frame (galleryPendingDeleteStep), after this frame, which has
 * the preview's texture queued, is drawn. */
static void galleryRenderDeleteConfirm(float s) {
    char title[128];
    snprintf(title, sizeof(title), "%s" GALLERY_DELETE_POPUP,
             langGetText(STR_CLIPGIF_DELETE));
    if (!ImGui::BeginPopupModal(title, NULL,
                                ImGuiWindowFlags_AlwaysAutoResize |
                                    ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    ImGui::TextUnformatted(langGetText(STR_CLIPGIF_DELETE_CONFIRM));
    ImGui::TextDisabled("%s", s_gal.deleteFile);
    ImGui::Spacing();
    const float btnW = 90.0f * s;
    if (ImGui::Button(langGetText(STR_YES), ImVec2(btnW, 0.0f))) {
        SDL_strlcpy(s_gal.pendingDelete, s_gal.deleteFile,
                    sizeof(s_gal.pendingDelete));
        s_gal.deleteFile[0] = '\0';
        ImGui::CloseCurrentPopup();
    }
    imguiHandOnHover();
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_NO), ImVec2(btnW, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        s_gal.deleteFile[0] = '\0';
        ImGui::CloseCurrentPopup();
    }
    /* The popup's first nav pick is this button rather than Yes. */
    ImGui::SetItemDefaultFocus();
    imguiHandOnHover();
    ImGui::EndPopup();
}

static void galleryRenderDetail(float s) {
    if (s_gal.selected < 0 || s_gal.selected >= s_gal.count) {
        return;
    }
    const ClipGifMeta *item = &s_gal.items[s_gal.selected];
    /* A GIF waiting to be deleted is not opened again. */
    const bool deleting = (s_gal.pendingDelete[0] != '\0');
    if (!deleting || SDL_strcmp(s_gal.pendingDelete, item->gifFile) != 0) {
        galleryPreviewUpdate(item);
    }

    char path[FILENAME_MAX];
    const bool havePath = galleryPath(path, sizeof(path), item->gifFile);

    /* Room under the picture for the details, the path and the buttons. */
    const float lineH = ImGui::GetFrameHeightWithSpacing();
    const float detailH = lineH * 7.0f;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float maxW = avail.x;
    float maxH = avail.y - detailH;
    if (maxH < 60.0f * s) maxH = 60.0f * s;

    ClipGifPreview &p = s_gal.preview;
    const bool mine = (SDL_strcmp(p.file, item->gifFile) == 0);
    if (mine && p.tex != nullptr) {
        if (!p.still && SDL_GetTicks() >= p.nextAtMs) {
            galleryPreviewShowNext();
        }
        ImVec2 size = galleryFitSize(p.w, p.h, maxW, maxH);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (maxW - size.x) * 0.5f);
        ImGui::Image((ImTextureID)p.tex, size);
    } else {
        /* The room the picture will take, kept while it loads (or when it
         * cannot be shown), so the details and the buttons under it do not
         * move down when it appears. The words go at the top of it. */
        int knownW = 0, knownH = 0;
        galleryKnownSize(item, path, havePath, &knownW, &knownH);
        const ImVec2 size = galleryFitSize(knownW, knownH, maxW, maxH);
        const ImVec2 start = ImGui::GetCursorPos();
        ImGui::Dummy(ImVec2(maxW, size.y));
        const ImVec2 after = ImGui::GetCursorPos();
        ImGui::SetCursorPos(start);
        if (mine && p.tooLarge) {
            ImGui::TextWrapped("%s", langGetText(STR_CLIPGIF_TOO_LARGE));
        } else if (mine && p.failed) {
            ImGui::TextUnformatted(langGetText(STR_CLIPGIF_OPEN_FAILED));
        } else {
            ImGui::TextDisabled("%s", langGetText(STR_CLIPGIF_LOADING));
        }
        /* Words taller than the room push the details down, as before. */
        if (ImGui::GetCursorPosY() < after.y) {
            ImGui::SetCursorPos(after);
        }
    }

    char when[32];
    clipGifFormatTime(item->createdUnix, when, sizeof(when));
    ImGui::TextUnformatted(when);
    if (item->hasMeta) {
        /* Filled here rather than through langGetTextFmt, whose {string1}
         * holds 63 bytes: the players line can be 16 names long. */
        char line[GALLERY_PLAYERS_LEN + 128];
        clipGifFillString1(langGetText(STR_CLIPGIF_MAP_FMT),
                           item->map[0] ? item->map : "-", line, sizeof(line));
        ImGui::TextWrapped("%s", line);
        char players[GALLERY_PLAYERS_LEN];
        galleryJoinPlayers(item, players, sizeof(players));
        clipGifFillString1(langGetText(STR_CLIPGIF_PLAYERS_FMT),
                           players[0] ? players : "-", line, sizeof(line));
        ImGui::TextWrapped("%s", line);
    } else {
        ImGui::TextDisabled("%s", langGetText(STR_CLIPGIF_NO_DETAILS));
    }

    /* The full path, which opens the file's folder. */
    if (havePath) {
        if (galleryPathLink("##clipgifpath", path) &&
            !clipGifShowFileInFolder(path)) {
            galleryShowMessage(STR_CLIPGIF_SHOW_FAILED, true, NULL);
        }
        imguiHelpTooltip(langGetText(STR_CLIPGIF_SHOW_IN_FOLDER_TIP));
    }

    ImGui::BeginDisabled(!havePath);
    if (ImGui::Button(langGetText(STR_CLIPGIF_COPY))) {
        bool ok = clipGifCopyFileToClipboard(path, s_gal.window);
        galleryShowMessage(ok ? STR_CLIPGIF_COPIED : STR_CLIPGIF_COPY_FAILED,
                           !ok, NULL);
    }
    imguiHandOnHover();
    ImGui::SameLine();
    /* Greyed while a delete is still waiting, so a second question is not
     * asked over it. */
    ImGui::BeginDisabled(deleting);
    const bool deletePressed = ImGui::Button(langGetText(STR_CLIPGIF_DELETE));
    ImGui::EndDisabled();
    if (deletePressed) {
        SDL_strlcpy(s_gal.deleteFile, item->gifFile, sizeof(s_gal.deleteFile));
        ImGui::OpenPopup(GALLERY_DELETE_POPUP);
    }
    imguiHandOnHover();
    ImGui::EndDisabled();

    /* After everything that reads item: a delete marks the list to be read
     * again, and item is not used past this point. */
    galleryRenderDeleteConfirm(s);
}

/* One row of the list: when it was made and the map, and the players under
 * it. The row is the list's width, so a long one is cut at the edge instead
 * of widening the list, and its tooltip then gives the whole of it. */
static void galleryRenderRow(int i, const GalleryRowText *r) {
    const char *players = r->players;
    const float rowW = ImGui::GetContentRegionAvail().x;
    if (ImGui::Selectable(r->label, i == s_gal.selected, 0,
                          ImVec2(rowW, 0.0f))) {
        s_gal.selected = i;
    }
    const float indent = ImGui::GetStyle().IndentSpacing;
    const bool cut =
        r->textW > rowW ||
        (players[0] != '\0' && r->playersW > rowW - indent);
    if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        if (players[0] != '\0') {
            ImGui::SetTooltip("%.*s\n%s", r->textLen, r->label, players);
        } else {
            ImGui::SetTooltip("%.*s", r->textLen, r->label);
        }
    }
    if (players[0] != '\0') {
        ImGui::Indent();
        ImGui::TextDisabled("%s", players);
        ImGui::Unindent();
    }
}

/* A light label over a group of rows. */
static void galleryRenderGroupLabel(langid id) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SeparatorText(langGetText(id));
    ImGui::PopStyleColor();
}

/* The list, with the GIFs from the open game under one label and the rest
 * under another. Without a GIF from the open game there is one group, and
 * no label. */
static void galleryRenderList(void) {
    const bool grouped = (s_gal.currentCount > 0);
    /* The widths are measured again only when the font or its size has
     * changed since they were last measured (a new UI scale, say). */
    ImFont *font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();
    if (s_gal.rows != nullptr &&
        (s_gal.rowsFont != font || s_gal.rowsFontSize != fontSize)) {
        for (int i = 0; i < s_gal.count; i++) {
            galleryRowMeasure(&s_gal.rows[i]);
        }
        s_gal.rowsFont     = font;
        s_gal.rowsFontSize = fontSize;
    }
    for (int i = 0; i < s_gal.count; i++) {
        if (grouped && i == 0) {
            galleryRenderGroupLabel(STR_CLIPGIF_THIS_GAME);
        } else if (grouped && i == s_gal.currentCount) {
            ImGui::Spacing();
            galleryRenderGroupLabel(STR_CLIPGIF_EARLIER_GAMES);
        }
        ImGui::PushID(i);
        if (s_gal.rows != nullptr) {
            galleryRenderRow(i, &s_gal.rows[i]);
        } else {
            /* No memory for the rows at the scan: made here instead. */
            GalleryRowText r;
            galleryRowFill(&s_gal.items[i], &r);
            galleryRowMeasure(&r);
            galleryRenderRow(i, &r);
        }
        ImGui::PopID();
    }
}

/* The bar between the list and the detail, which drags the list's width.
 * Mouse only: it is not a stop for the keys or a controller. */
static void galleryRenderSplitter(float s, float height, float minW,
                                  float maxW, float listW) {
    const float barW = 8.0f * s;
    ImGui::InvisibleButton("##clipgifsplit", ImVec2(barW, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool active  = ImGui::IsItemActive();
    if (hovered || active) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (active) {
        float w = listW + ImGui::GetIO().MouseDelta.x;
        if (w < minW) w = minW;
        if (w > maxW) w = maxW;
        s_galListW = w / s;
    }
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const float x = IM_TRUNC((a.x + b.x) * 0.5f);
    const ImGuiCol col = active    ? ImGuiCol_SeparatorActive
                         : hovered ? ImGuiCol_SeparatorHovered
                                   : ImGuiCol_Separator;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, a.y), ImVec2(x, b.y),
                                        ImGui::GetColorU32(col),
                                        (hovered || active) ? 2.0f : 1.0f, ImDrawFlags_StrokeLegacy);
}

void clipGifGalleryRender(float s, const ClipGifGalleryHost *host) {
    if (!s_gal.open) {
        return;
    }
    s_gal.renderedThisFrame = true;
    s_gal.renderer = (host != NULL) ? host->renderer : NULL;
    s_gal.window   = (host != NULL) ? host->window : NULL;
    const char *gameId =
        (host != NULL && host->gameId != NULL) ? host->gameId : "";
    /* A new replay moves its GIFs into the first group. */
    if (SDL_strcmp(s_gal.game, gameId) != 0) {
        s_gal.needScan = true;
    }
    /* Before the window is begun, so the preview texture it may free is not
     * one this frame has queued, and so the list read below already lacks
     * the deleted GIF and selects the row after it. */
    galleryPendingDeleteStep(gameId);
    if (s_gal.needScan) {
        galleryRescan(gameId);
    }

    char title[128];
    snprintf(title, sizeof(title), "%s###clipgifgallery",
             langGetText(STR_CLIPGIF_GALLERY_TITLE));
    ImGui::SetNextWindowSize(ImVec2(720.0f * s, 460.0f * s),
                             ImGuiCond_FirstUseEver);
    if (s_gal.focus) {
        ImGui::SetNextWindowFocus();
        s_gal.focus = false;
    }
    bool open = true;
    if (ImGui::Begin(title, &open, ImGuiWindowFlags_NoCollapse)) {
        /* The last result, for a few seconds. Filled here rather than
         * through langGetTextFmt, so a long file name is not cut. */
        if (s_gal.msg != 0 && SDL_GetTicks() < s_gal.msgUntilMs) {
            char text[CLIP_GIF_META_FILE_LEN + 256];
            clipGifFillString1(langGetText(s_gal.msg), s_gal.msgFile, text,
                               sizeof(text));
            if (s_gal.msgError) {
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
                ImGui::TextWrapped("%s", text);
                ImGui::PopStyleColor();
            } else {
                ImGui::TextWrapped("%s", text);
            }
        }

        if (s_gal.count == 0) {
            const langid empty = (host != NULL && host->emptyText != 0)
                                     ? (langid)host->emptyText
                                     : (langid)STR_CLIPGIF_GALLERY_EMPTY;
            ImGui::TextWrapped("%s", langGetText(empty));
        } else {
            /* The list's width as last dragged, kept between a floor and the
             * room that leaves the detail a usable width. */
            const float availW = ImGui::GetContentRegionAvail().x;
            const float minW = 140.0f * s;
            float maxW = SDL_min(600.0f * s, availW - 200.0f * s);
            if (maxW < minW) maxW = minW;
            float listW = s_galListW * s;
            if (listW < minW) listW = minW;
            if (listW > maxW) listW = maxW;

            ImGui::BeginChild("##clipgiflist", ImVec2(listW, 0.0f),
                              ImGuiChildFlags_Borders);
            galleryRenderList();
            ImGui::EndChild();
            const float listH = ImGui::GetItemRectSize().y;
            ImGui::SameLine(0.0f, 0.0f);
            galleryRenderSplitter(s, listH, minW, maxW, listW);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::BeginChild("##clipgifdetail", ImVec2(0.0f, 0.0f));
            galleryRenderDetail(s);
            ImGui::EndChild();
        }
    }
    ImGui::End();

    if (!open) {
        /* Closing lets go of the preview's file, stream and texture; the
         * list is read again the next time the window opens. */
        s_gal.open = false;
        galleryPreviewFree();
        s_gal.waitFile[0] = '\0';
        galleryFreeItems();
    }
}

#endif /* CLIP_GIF_GALLERY_BUILT */
