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
 *Name:          Scene3D swell
 *Filename:      scene3d_swell.h
 *Purpose:
 *  A boat riding the water's swell at ultra quality: how
 *  far it is lifted or lowered, and how far its nose and
 *  its right side are tipped, at a place and a time.
 *
 *  The water at ultra quality stays flat and draws its
 *  swell in the way its surface is lit (waterSlope in
 *  scene3d.frag.hlsl). The long swell here is the first two
 *  of that function's layers, the long waves and the
 *  shorter ones, by the same clock (the fragment shader's
 *  uShadow.z, Scene3dFragmentUniforms.shadow[2]), so a
 *  boat leans the way the water under it is drawn leaning.
 *  The finer ripples are left out: they are shorter than a
 *  boat. A boat follows a part of the swell's height, and
 *  both the lift and the lean are held under limits small
 *  enough that a boat never stands clear of the flat water
 *  or sinks its deck, and so never hides or shows anything
 *  it would not have.
 *
 *  A tank on its boat gets its motion here (the entity
 *  builder, scene3d_entities.c); a boat or a mine moored
 *  on its square is moved by the vertex shader, which
 *  works the same out for the water its vertices are
 *  marked with, a river's or the open sea's (boatSwell in
 *  scene3d.vert.hlsl). The two must stay the same.
 *
 *  Plain C over the C library, with no GPU, so the unit
 *  tests run it directly.
 *********************************************************/

#ifndef SCENE3D_SWELL_H
#define SCENE3D_SWELL_H

#ifdef __cplusplus
extern "C" {
#endif

/* How much of the swell's height a boat is lifted and lowered by, and the
 * most it ever is, in squares. */
#define SCENE3D_SWELL_HEAVE_SHARE 0.25f
#define SCENE3D_SWELL_HEAVE_MOST  0.03f
/* The most a boat is tipped, nose up or down and to either side, in
 * radians: it leans with the slope of the water it sits on, up to that. */
#define SCENE3D_SWELL_TILT_MOST 0.06f

/* The swell at world (x, z) at the water's clock `time`, in seconds: its
 * height over the level water and its slope east and south, out[0..2].
 * `open` and `sea` are as the fragment shader works them out for the water
 * there, 0..1: how far out into open sea it is, and how much the water is
 * the sea's rather than a river's. A river (both 0) has the shorter waves
 * alone, weaker; open sea has the long swell as well. */
void scene3dSwellAt(float x, float z, float time, float open, float sea,
                    float out[3]);

/* How a boat rides the swell, out[0..2]: lifted (up is positive), the slope
 * of its deck east and south, held under the limits above. */
void scene3dSwellTilt(float x, float z, float time, float open, float sea,
                      float out[3]);

/* How a boat facing `heading` (radians clockwise from north) rides the
 * swell at (x, z): pose[0] how far it is lifted, pose[1] its nose up and
 * pose[2] its right side down, radians, as Scene3dPlacement's pitch and roll
 * count them. */
void scene3dSwellPose(float x, float z, float time, float heading, float open,
                      float sea, float pose[3]);

/* A boat moored on a square is part of the ground's mesh, in world space.
 * Each vertex of it the vertex shader is to move is marked in its tag[0]:
 * a fraction, (code + 1) / SCENE3D_SWELL_MARK_STEPS, added to the material
 * or to SCENE3D_TAG_NONE. The code says which square's middle the boat
 * turns about, dx and dz (-1..1) from the square the vertex lies over, as
 * place = (dx + 1) * 3 + (dz + 1); and the water it rides, open and sea as
 * the fragment shader works them out for the water there, each to the
 * nearest SCENE3D_SWELL_SHARE_STEPS-th:
 *   code = (seaStep * (SCENE3D_SWELL_SHARE_STEPS + 1) + openStep) * 9 + place
 * The largest fraction, 225 / 512, is under a half, so rounded to the nearest whole
 * number, as everything that reads a material does, the tag is what it
 * was. A vertex whose material is compared as it is (ground, swamp, white
 * water, leaves, tufts, a facing shape, a soft lobe) is left unmarked and
 * does not move. The vertex shader reads it back with these numbers
 * written out (scene3d.vert.hlsl), and must change with them. */
#define SCENE3D_SWELL_MARK_STEPS  512.0f
#define SCENE3D_SWELL_SHARE_STEPS 4

/* How much of the water a boat or a mine moored on a square rides is the
 * sea's, 0..1: all of it on deep sea and none on a river; a boat's own
 * square counts as river, so a boat takes the water round it, the share of
 * its water neighbours (waterBeside of them, seaBeside deep sea) that is
 * sea. */
float scene3dSwellSeaOf(int deep, int boat, int seaBeside, int waterBeside);

/* How far out into open sea that water is, 0..1, as the fragment shader
 * works it out for the water at the square's middle: sea times how far it
 * is from the shallows. In the miniature look, where the water is told how
 * far it lies from land, shore is that, in squares; elsewhere shore is
 * below 0 and depth, how far the bed lies under the surface there, says. */
float scene3dSwellOpenOf(float sea, float shore, float depth);

/* tag[0] marked for a vertex at world (x, z) of a boat whose middle is in
 * the square (mx, my), riding water open and sea out (both 0 on a river);
 * tag0 as it is where the vertex is not to be marked. */
float scene3dSwellMark(float tag0, float x, float z, int mx, int my,
                       float open, float sea);

/* Whether a vertex tag[0] is marked, and if so the square whose middle it
 * turns about, from the vertex's world (x, z), and the open and sea of the
 * water it rides, to the steps they were marked with. */
int scene3dSwellMarked(float tag0, float x, float z, int *mx, int *my,
                       float *open, float *sea);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SWELL_H */
