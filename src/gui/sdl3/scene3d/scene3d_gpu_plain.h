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
 *Name:          Scene3D drawer rules
 *Filename:      scene3d_gpu_plain.h
 *Purpose:
 *  The choices the 3D view's drawer (scene3d_gpu.c) makes
 *  that need no GPU: where a small upload goes in its kept
 *  transfer buffer, which images a set of detail values
 *  needs, and when a run of frames the GPU would not take
 *  means the device is lost. Plain C, so the unit tests
 *  compile it directly.
 *********************************************************/

#ifndef SCENE3D_GPU_PLAIN_H
#define SCENE3D_GPU_PLAIN_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_detail.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the kept transfer buffer ----
 *
 * Small uploads are packed one after another into the drawer's kept transfer
 * buffer. Its storage is changed for fresh storage (mapped with cycling) only
 * when the next upload does not fit, and at most once for the command buffer
 * of the frame being drawn: once that one has had fresh storage and filled it
 * too, an upload goes through a transfer buffer of its own. On Direct3D 12
 * every storage a cycled transfer buffer is given is kept until the buffer is
 * released, so cycling it for each upload of a busy frame kept hundreds. */

/* Where in the buffer each upload starts: a multiple of this, which every
 * GPU driver takes as the start of a copy into a texture. */
#define SCENE3D_STAGE_ALIGN 512u

/* What an upload does. */
typedef enum Scene3dStageWay {
  SCENE3D_STAGE_PACK,  /* into the storage in use, at the offset given */
  SCENE3D_STAGE_CYCLE, /* into fresh storage, at offset 0 */
  SCENE3D_STAGE_OWN    /* through a transfer buffer of its own */
} Scene3dStageWay;

typedef struct Scene3dStage {
  uint32_t used;          /* bytes of the storage in use taken so far */
  bool     cycledForOpen; /* the storage in use was made fresh for the frame's
                             command buffer, which is not handed over yet */
} Scene3dStage;

/* Where an upload of `size` bytes goes in a kept buffer of `capacity` bytes:
 * into the frame's command buffer, not yet handed over (intoOpen), or into a
 * command buffer of its own handed over straight away. Sets *offset for
 * PACK and CYCLE and takes the room. */
Scene3dStageWay scene3dStagePlace(Scene3dStage *stage, uint32_t capacity,
                                  uint32_t size, bool intoOpen,
                                  uint32_t *offset);

/* The frame's command buffer has been handed over (or let go of): the next
 * frame's may have fresh storage again. */
void scene3dStageOpenDone(Scene3dStage *stage);

/* ---- what a set of detail values needs ---- */

/* The images of a target that only some detail values draw into. */
#define SCENE3D_NEEDS_SOLID    0x1u /* the solid picture's distances, read
                                       while the see-through is drawn over */
#define SCENE3D_NEEDS_DISTANCE 0x2u /* each pixel's distance as a float, for
                                       the detailed corner shading */
#define SCENE3D_NEEDS_BLURS    0x4u /* the half-size images of the blurs of
                                       ground out of sight and by distance */

/* Those of the images above that frames drawn with `detail` may use. */
uint32_t scene3dDetailTargetNeeds(const Scene3dDetail *detail);

/* Which of the drawer's three shadow maps (low, medium, high: 0, 1, 2) the
 * shadows setting draws into, or -1 for none. */
int scene3dDetailShadowMap(int shadows);

/* ---- a lost device ----
 *
 * A GPU device that has been lost (its driver reset, the card taken out)
 * takes no more work: every command buffer fails to be had or handed over.
 * SDL's GPU API does not say why a command buffer could not be had or
 * handed over, so a lost device cannot be told from a device short of
 * memory for a while; only how long the failures go on tells them apart.
 * The drawer counts its frames: at least SCENE3D_LOST_RUN running that
 * fail, over at least SCENE3D_LOST_MS from the first of them, and it reports
 * the device lost and stops trying. A frame handed over in between starts
 * the count again. */
#define SCENE3D_LOST_RUN 3
#define SCENE3D_LOST_MS  5000u

typedef struct Scene3dLossCount {
  int      run;       /* failed frames running */
  uint64_t firstMs;   /* when the first of them failed */
  uint32_t good;      /* frames handed over */
  int32_t  loseAfter; /* for trying it out: after this many good frames every
                         later one is taken as failed; -1 for never */
  bool     lost;
} Scene3dLossCount;

/* A count with nothing failed, losing after `loseAfter` good frames (-1 for
 * never). */
void scene3dLossInit(Scene3dLossCount *count, int32_t loseAfter);

/* The loseAfter a switch's value gives: a whole number from 0 up, or -1 for
 * no value or anything else. */
int32_t scene3dLossAfterFromText(const char *text);

/* One frame's end at nowMs (any clock in milliseconds that does not go
 * back): whether it was handed over. Returns whether it counts as handed
 * over (false once loseAfter is reached), and marks the count lost once
 * SCENE3D_LOST_RUN or more failed frames running span SCENE3D_LOST_MS. */
bool scene3dLossFrame(Scene3dLossCount *count, bool ok, uint64_t nowMs);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_GPU_PLAIN_H */
