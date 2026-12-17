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
 * Name:          frame_readback.h
 * Purpose:       The frame drawn so far, read back as a
 *                texture.
 *
 *   The map editor and the Log Viewer, run inside WinBolo's
 *   window, open the game's Settings window over themselves.
 *   Each reads its last frame back with this and hands it to
 *   the Settings window to draw, dimmed, behind the panel, so
 *   the map stays in sight.
 *
 *   Header-only so the standalone programs that compile the
 *   callers need no extra source file.
 *********************************************************/

#ifndef FRAME_READBACK_H
#define FRAME_READBACK_H

#include <SDL3/SDL.h>

/* The frame drawn so far, as a texture the caller destroys, or NULL when it
 * cannot be read back. Call before the frame is presented: after a present
 * the back buffer's contents are undefined. The whole render target is read,
 * whatever viewport or clip was left set. */
static inline SDL_Texture *frameReadBack(SDL_Renderer *renderer) {
    SDL_Surface *surf;
    SDL_Texture *tex;
    SDL_SetRenderViewport(renderer, NULL);
    SDL_SetRenderClipRect(renderer, NULL);
    surf = SDL_RenderReadPixels(renderer, NULL);
    if (surf == NULL) return NULL;
    tex = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_DestroySurface(surf);
    /* Whatever alpha the back buffer was left holding is not a picture's;
     * the frame is copied over opaque. */
    if (tex != NULL) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    return tex;
}

#endif /* FRAME_READBACK_H */
