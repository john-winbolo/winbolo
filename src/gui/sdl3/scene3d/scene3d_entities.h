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
 *Name:          Scene3D Entities
 *Filename:      scene3d_entities.h
 *Purpose:
 *  Turns the overview snapshot's tank, builder and shell
 *  lists into placements: which model, where in world
 *  space, facing which way, in what colour.
 *
 *  The lists are read as plain data (the tank array and the
 *  two linked lists), so nothing here calls into the sim.
 *  Positions use the lists' 0..255 world offsets, so things
 *  move as finely as the sim reports them.
 *
 *  What the lists hold and how it is read:
 *    Tank     mx/my + wx/wy is the sprite's top left corner,
 *             half a square before the tank's centre. angle
 *             is the heading, 256 to a turn clockwise from
 *             north. frame is 0..15 for the facing, +16 on a
 *             boat, +32 for an ally, +64 for an enemy, and
 *             TANK_TRANSPARENT for the player's own tank
 *             while it is dead, which is left out.
 *    Builder  frames LGM0..LGM2 are the man on foot, at the
 *             middle of the game pixel the list names. Any
 *             other frame is the parachute, a whole-square
 *             sprite drawn from its corner.
 *    Shell    frames SHELL_DIR0..SHELL_DIR15 are a shell in
 *             flight at exactly the listed point, facing
 *             its angle (0..255, clockwise from north) when
 *             that is within the frame's sixteenth of a
 *             turn, as the game lists it, and frame * 1/16
 *             turn when it is not (a list that gives the
 *             frame alone). Frames SHELL_EXPLOSION1
 *             (8, drawn first) down to SHELL_EXPLOSION8 (1)
 *             are an explosion, a whole-square sprite drawn
 *             from its corner.
 *
 *  Leaning. A tank on a slope is given a pitch and a roll
 *  from the ground under its four corners. Nothing in the
 *  sim leans; it is for the picture alone. Without heights
 *  the ground is level but for the shape the view draws it
 *  in: a crater's bowl and the trench joined craters make,
 *  and the banks down to water. A tank leans in a crater,
 *  nose down going in, nose up climbing out and one track
 *  low across its rim. It does not lean on the banks: on
 *  such a map a tank with water, a boat or a bridge round
 *  its hull, or standing on a road, a bridge or a base,
 *  stands level. On other ground it rests on its corners
 *  across a dip and on its middle over a crest. A drawer that
 *  places models with scene3dEntityModelMatrix gets the lean
 *  exactly. One that only knows position and heading still
 *  gets it in steps, since until scene3dEntitiesLeanInMatrix
 *  is switched on a tank's param names a model built already
 *  leaning.
 *
 *  Raising the barrel. A shell in flight is drawn at the
 *  muzzle's height over the ground under it, so the ground
 *  ahead of a tank says where its shells will be drawn. A
 *  tank on land whose model has a gun part raises its
 *  barrel (Scene3dPlacement.gun) to point at that path
 *  where it climbs highest within two squares of the
 *  muzzle, above the way the hull points: a tank down in a
 *  crater points over the rim. Never below the hull's own
 *  line and never more than SCENE3D_GUN_LIFT_MAX; eased
 *  over time, held while no time passes, and the same for
 *  every tank, from the ground alone. Its muzzle flash and
 *  gun smoke start at the tip of the raised, leaned barrel,
 *  and a shell it has just fired is drawn coming out of the
 *  barrel along its line and easing onto its usual path
 *  within SCENE3D_GUN_SHELL_JOIN of the muzzle. Where a
 *  shell is and when are the game's, as listed.
 *
 *  Motion. Nothing in the lists says that anything happened;
 *  what moves is worked out from the lists changing between
 *  one build and the next, with a memory this module keeps
 *  (a Scene3dEntityState: one for the process unless a view
 *  makes its own, see the end of this file). Each thing is
 *  held to what nothing else could have caused, and where
 *  that cannot be had it is left out. A build after a pause
 *  (scene3dEntitiesNoteGap) and the first build compare
 *  nothing, so whatever happened across a pause is missed.
 *  For each: the change that makes it, then what is missed.
 *
 *    Tracks, dust, wake, exhaust
 *             A tank listed in two builds running: how far
 *             it moved and turned. A boat's wake lies where
 *             its stern has been (scene3dEntitiesWakes). A
 *             tank wading with no boat leaves a small wake
 *             as it goes and rings round it while it
 *             stands, not at low quality.
 *             Missed: nothing known.
 *    Aerial   The same, and an explosion first seen beside
 *             a listed tank (scene3dEntityAerialIn).
 *             Missed: a hit with no explosion listed, and
 *             one is not told from a near miss.
 *    Track marks
 *             A tank listed in two builds running, under
 *             half a square apart, on ground that takes a
 *             mark. Missed: the ground crossed between two
 *             builds further apart than that.
 *    Flash and recoil
 *             A shell in no list the build before, within
 *             1.3 squares ahead of a listed tank and going
 *             its way. Missed: a shot whose shell is first
 *             listed further out (a slow frame), and one by
 *             a tank that is not listed. A shell passing a
 *             tank from behind was never new and makes
 *             none. Above low quality the hull rocks back
 *             nose up as the gun fires and settles in 0.6 s,
 *             a boat less; the camera does not follow it.
 *    Pillbox flash
 *             A shell in no list the build before, 0.45 to
 *             1.05 squares out from the middle of a pillbox
 *             with armour on a square in sight, within 0.2
 *             of the line from it and going away from it:
 *             a flash at its slit facing the shell's way,
 *             and at ultra quality a little smoke. A tank
 *             also nearer behind the shell, going its way,
 *             takes it instead. Missed: a shell first
 *             listed further out, and a shot at a tank so
 *             close that its shell is never listed.
 *    Hit      The host's damage for a listed tank going up
 *             (scene3dEntitiesSetDamage) with armour left,
 *             the tank listed within 0.25 s: sparks and a
 *             small flash on the hull where a shell of the
 *             last build coming at it, or else an explosion
 *             first seen beside it, says it was hit (on top
 *             with neither), the hull shuddering away from
 *             it for 0.4 s and its aerial thrown. Not at
 *             low quality. Missed: any tank the host says
 *             nothing of, which in a game is every tank but
 *             the player's own.
 *    Own wreck
 *             The player's own tank listed with the frame
 *             that draws nothing (TANK_TRANSPARENT) after
 *             being listed whole; or its leaving the lists
 *             when the caller says it is dead
 *             (scene3dEntitiesNoteSelfAlive); or, with
 *             nothing said, its leaving the lists within
 *             0.6 s of an explosion seen from its start on
 *             its place. Leaving the lists alone is not
 *             enough: a living tank on ground that is not
 *             shown live is in no list. Missed: a death
 *             while the tank is not listed (the player is
 *             watching a pillbox, a base or an ally), and,
 *             with nothing said, one with no explosion on
 *             it, but for a tank lost in deep sea with no
 *             boat where the splashes are on (medium
 *             quality up, unless BoatSplash=Off).
 *    Other wreck
 *             A tank leaves the lists from open ground in
 *             plain sight (its square and the eight round
 *             it live, in sight, not hidden and not forest,
 *             then and now) within 0.6 s of an explosion
 *             seen from its start within 0.55 of it each
 *             way. Missed: a death beside or in forest, at
 *             the edge of what is shown, with no explosion
 *             on the tank (but in deep sea with no boat,
 *             where the splashes are on), or with one first
 *             listed part burnt. A tank that drives out of
 *             sight leaves nothing, which is the point.
 *    On the water
 *             Either wreck, where the tank was on a boat or
 *             its square is water: a hull that goes under
 *             in spray, in place of one that burns.
 *    Fireball A tank's fireball is told from a shell's
 *             explosion by its own entry: it alone has
 *             sub-square numbers that are not multiples of
 *             16. Its trail is explosions listed within 0.3
 *             of where a fireball is or has been. Both are
 *             placed as listed, anything else half a square
 *             on. Missed: a fireball on a sixteenth both
 *             ways with none remembered near it, and a
 *             shell that lands within 0.3 of a fireball's
 *             path, each drawn half a square out.
 *    Soot, splash, hanging smoke
 *             Every explosion listed: a stain where it is
 *             first seen on land, a splash and rings on
 *             water, and two wisps of smoke once it is half
 *             burnt. Nothing is worked out. Missed: none
 *             that is listed.
 *    Damage smoke
 *             Nothing in the lists: the host says how damaged
 *             each tank is (scene3dEntitiesSetDamage), and a
 *             listed tank it says is hurt smokes. Missed:
 *             nothing; nothing is guessed for a tank the host
 *             says nothing of.
 *    Shake    An explosion first listed in its first three
 *             stages, within seven squares of the player's
 *             own listed tank. Missed: one first listed
 *             later, and all of them while the own tank is
 *             not listed or at low quality.
 *    Trees, walls
 *             A square that has been live and in sight for
 *             two looks (0.4 s apart) and still is turns
 *             from forest to open ground, or from wall to
 *             rubble: a tree falls, brick flies. Missed: a
 *             change on a square less than two looks in
 *             sight, which the server may only just have
 *             put right, and the first of two changes to
 *             one square between two looks.
 *    Builder  A listed man's place from build to build: it
 *             faces the way it last moved, strides by
 *             distance, and is drawn at work for 1.6 s
 *             after it stops. Missed: which man is which
 *             when two are within a step of each other.
 *    Building A man on foot listed on the same square in
 *             two builds running, the square in sight, and
 *             its tile changed between them: the game
 *             changes the square the moment he reaches its
 *             middle, and he stands there 0.4 s more. What
 *             it became says what he made: a wall (new or
 *             mended), a pillbox put down or given armour,
 *             a road, a bridge, a boat, or trees cut down.
 *             He hammers while he stands on its middle,
 *             with sparks, chips or grit at each blow; a
 *             wall or a pillbox stands boarded up, and the
 *             boards come off from the foot up over 0.55 s
 *             with dust, the builder inside on the ground. It
 *             ends at once when the square changes again,
 *             and early, with the boards' dust, when no man
 *             on foot is within 0.9 of it (he was shot).
 *             Nothing is guessed before the square
 *             changes. Missed: a change that comes before
 *             the man is listed on the square, and one
 *             across a pause.
 *    Birds    With ambient life on. Some areas of forest
 *             hold birds at a time, picked from where the
 *             area is and the clock. A flock of four to six
 *             bursts up from one, climbs away and fades in
 *             3.6 s, when an explosion is first seen on or
 *             beside one of its squares, one of its squares
 *             is seen to lose its trees, or a listed tank
 *             is seen to drive in from outside the trees:
 *             each on a square the player has in sight, and
 *             never for a tank that comes into the lists
 *             already among the trees. The area then holds
 *             none for a minute. At most three flocks fly
 *             at once; a pause, a reset and the effects
 *             going off end them. Missed: nothing is made
 *             up; an event while three are flying makes
 *             none.
 *    Life about the water  With ambient life on, made up
 *             by the view round the player's tank (14 squares
 *             each way), on squares in sight only, each from
 *             where it is and the clock: a bubble now and then
 *             in a swamp (at most three at once), a pair of
 *             gulls, now and then three, wheeling high over
 *             open sea near a coast (at most two pairs), and
 *             two to four ducks sitting on calm river (at most
 *             two groups). Ducks fly off when an explosion is
 *             first seen within 3 squares of them or a listed
 *             tank comes within 2.5, and that area has none
 *             for two minutes and until its next turn. The
 *             birds go with the birds setting, and a skin
 *             with no gull or duck of its own hides them
 *             (scene3dEntitiesSetWaterBirdsIn). Missed:
 *             nothing in the lists is made, and none of it
 *             answers anything the lists do not show.
 *
 *  Tanks leave track marks on grass, swamp and rubble, and
 *  explosions a faint stain of soot, both kept as one mesh
 *  (scene3dEntitiesMarks). Track marks fade out over a
 *  minute and soot in a few seconds: a dark patch that
 *  stayed would be taken for a crater. At high and ultra
 *  quality track marks last by the ground they are on
 *  (scene3dTrackMarkLife): minutes on grass, swamp, rubble
 *  and a crater's earth, and a few seconds as a streak of
 *  dust on a road; twice as many are kept, and when there
 *  is no room for more the oldest fade out first.
 *
 *  At ultra quality a tank's tracks do more. On dry ground
 *  each throws low dust off its back, more the faster it
 *  runs, the harder the tank turns and the harder it sets
 *  off: pale off a road, rubble or a crater, earth brown off
 *  grass, darker off a forest's floor, mud in swamp; it
 *  drifts with the wind and thins in a second or two. A hard
 *  turn or start on soft ground flings clods, and swamp mud
 *  at any pace. Its marks are prints of its links, on a
 *  forest's floor and in a crater too, following its heading
 *  round a turn, filled with water in swamp, the links' bars
 *  gone in about a quarter of a minute and the strips
 *  lasting as long as the ground holds them
 *  (scene3dTrackMarkLife); marks on a square whose ground
 *  changes go. A builder walking on dry ground kicks up a
 *  little dust. Felled trees are the ground builder's own
 *  trees as they stood (scene3dGroundFelledAt), falling away
 *  from the explosion that felled them and shaking leaves
 *  into the air.
 *
 *  Effects. After the three lists come things nothing in
 *  the snapshot names: the flash at a gun that has just
 *  fired, dust behind a moving tank and a wake behind one on
 *  a boat, a splash where an explosion is over water, smoke
 *  that hangs after an explosion, smoke from a pillbox
 *  with little armour left and from a tank the host says is
 *  damaged, those two not at low quality. The splash and the
 *  pillbox smoke are worked out from the one snapshot; the
 *  flash, dust and hanging smoke come from a short memory
 *  this module keeps between builds, one for the process
 *  unless a view makes its own (Scene3dEntityState).
 *  scene3dEntitiesAdvance tells it how much time has passed.
 *********************************************************/

#ifndef SCENE3D_ENTITIES_H
#define SCENE3D_ENTITIES_H

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "scene3d_models.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_ENT_SELF     0x01 /* the player's own tank or builder */
#define SCENE3D_ENT_ALLY     0x02 /* never set on a builder */
#define SCENE3D_ENT_ENEMY    0x04 /* never set on a builder */
#define SCENE3D_ENT_ON_BOAT  0x08
#define SCENE3D_ENT_IN_TREES 0x10 /* its centre is on a forest square */

#define SCENE3D_NO_PLAYER 0xFF

/* How high things without a height of their own are drawn. */
#define SCENE3D_SHELL_HEIGHT     SCENE3D_TANK_MUZZLE_HEIGHT /* a shell in
                                          flight: the built-in muzzle's
                                          height, or a skin's
                                          (Scene3dFixedPoints) */
#define SCENE3D_EXPLOSION_HEIGHT 0.25f /* an explosion's centre */
#define SCENE3D_CHUTE_HEIGHT     0.90f /* a parachuting builder's feet */
#define SCENE3D_WADE_DEPTH       0.06f /* how far under the water's surface a
                                          tank with no boat stands in a river
                                          or the sea */

typedef struct Scene3dPlacement {
  uint8_t kind;      /* Scene3dModelKind */
  uint8_t param;     /* the model's param: an explosion's, puff's or
                        flash's stage, a tank's lean; otherwise 0 */
  uint8_t flags;     /* SCENE3D_ENT_* */
  uint8_t playerNum; /* a tank's player, or SCENE3D_NO_PLAYER */
  float   pos[3];    /* world space */
  float   heading;   /* radians clockwise from north seen from above */
  uint8_t rgba[4];   /* the colour to build or tint the model with */
  char    name[PLAYER_NAME_LEN]; /* a tank's label; empty otherwise */
  float   pitch;     /* radians nose up: a tank on a slope; otherwise 0 */
  float   roll;      /* radians right side down */
  float   scale;     /* how big it is drawn; 0 means 1 */
  float   anim[4];   /* its own motion, SCENE3D_ANIM_* of scene3d_camera.h:
                        a tank's tracks and recoil, a boat's bow wave. All
                        zero for anything that has none */
  float   aerial[2]; /* a tank's aerial: how far its tip is bent towards the
                        tank's front and towards its right, radians. Zero
                        for one standing straight and for anything that is
                        not a tank */
  double  trackLinks[2]; /* a tank's tracks, left then right: how many links
                            each has run since the tank was first built, as
                            anim's track numbers count them (going down as
                            the tank goes forward) but never wrapped round,
                            so that a textured track's coordinates can be
                            moved by it (scene3dTrackShift). Zero for
                            anything that is not a tank */
  float   swell[3];  /* a tank on its boat riding the swell at ultra quality
                        (scene3d_swell.h): how far it is lifted, its nose up
                        and its right side down, radians, about its origin
                        under the lean its matrix gives it, as the drawer is
                        to draw it (Scene3dGpuDraw.swell). The aerial is
                        placed with it. Zero for anything else, and below
                        ultra quality */
  float   gun;       /* a tank on land: how far its barrel is raised above
                        the hull, radians, about the point its gun parts
                        turn about (Scene3dFixedPoints.gunPivotHeight and
                        gunPivotAhead), as the drawer is to draw it
                        (Scene3dGpuDraw.gun). See Raising the barrel above.
                        Zero for anything else */
  float   turret;    /* a tank whose hull keeps to the way it travels
                        (scene3dEntitiesSetHullFollowsIn): how far its
                        turret and gun are turned from its hull to where it
                        aims, radians clockwise seen from above, so that
                        heading + turret is its aim (Scene3dGpuDraw.turret).
                        Zero for anything else */
} Scene3dPlacement;

#define SCENE3D_ENT_EFFECT 0x20 /* not in the snapshot: a flash, dust, smoke */

/* The steepest a tank is drawn leaning, each way. */
#define SCENE3D_TANK_LEAN_MAX 0.62f
/* The most a tank's barrel is raised above its hull, radians, and how far
 * past the muzzle, in squares along the ground, a shell it fired takes to
 * come from the barrel's line onto its usual path. */
#define SCENE3D_GUN_LIFT_MAX   0.30f
#define SCENE3D_GUN_SHELL_JOIN 1.0f

/* The colours placements are given, so a drawer can build its models in the
 * same ones. */
extern const uint8_t kScene3dColourSelf[4];
extern const uint8_t kScene3dColourAlly[4];
extern const uint8_t kScene3dColourEnemy[4];
extern const uint8_t kScene3dColourPlain[4];

/* A 0..255 angle as a heading in radians. */
float scene3dEntityHeadingFromAngle(uint8_t angle);

/* Reads a tank frame. False for a frame that draws nothing (a dead tank).
 * dir is 0..15 and flags is the SCENE3D_ENT_* relation and boat bits. */
bool scene3dEntityTankFrame(uint8_t frame, int *dir, uint8_t *flags);

/* Fills `out` with up to maxOut placements and returns how many there were
 * to write (which can be more than maxOut). Any list may be NULL. om says
 * what ground things are on (trees, water, damaged pillboxes) and may be
 * NULL. heights is as in scene3d_ground.h and may be NULL. Tanks come first,
 * then builders, then shells and explosions, then effects, each of which has
 * SCENE3D_ENT_EFFECT set. */
int scene3dEntitiesBuild(Scene3dPlacement *out, int maxOut,
                         const screenTanks *tanks, const screenLgm *lgms,
                         const screenBullets *bullets, const OverviewMap *om,
                         const uint8_t *heights);

/* The model matrix for a placement: turned to its heading, leaned by its
 * pitch and roll, and moved to its position. For a placement built while
 * scene3dEntitiesLeanInMatrix is off this is scene3dMatModel and no more,
 * since the lean is then in the model its param names. */
void scene3dEntityModelMatrix(const Scene3dPlacement *p, float out[16]);

/* A tank's aerial, for a drawer: one piece of SCENE3D_MODEL_AERIAL for each
 * entry, with its param, the colour to build it in and its model matrix. The
 * pieces stand on the back of the hull, which they follow up a slope and on
 * a boat, and each is turned further than the one under it by the bend in
 * the tank's placement (`aerial`), so the whip curves. Only the top piece,
 * which carries the pennant, takes the tank's colour; the others are given
 * kScene3dColourPlain, so a drawer that keeps a table of built models keeps
 * one of each. Returns SCENE3D_AERIAL_PIECES for a tank and 0 for anything
 * else, and for a tank whose points say it has no aerial
 * (scene3dEntitiesSetPoints).
 *
 * How the aerial moves is worked out with the tank's tracks (see Motion
 * above): a tank listed in two builds running, and how its aerial's foot
 * moved. It leans back as the tank gathers speed and the more the faster it
 * goes, swings forward when it stops, leans out of a turn, sways a little at
 * rest and is thrown about by an explosion first seen within
 * SCENE3D_AERIAL_JOLT_NEAR of the tank: a hit and a near miss alike, since
 * nothing listed tells the two apart. A small damped spring each way takes
 * it there, so it swings past and settles. It stands straight again on a
 * tank's first build, after a pause and after a jump (a tank put somewhere
 * else), with the effects off and at low quality. */
#define SCENE3D_AERIAL_JOLT_NEAR 0.7f
typedef struct Scene3dAerialPiece {
  uint8_t param;
  uint8_t rgba[4];
  float   model[16];
} Scene3dAerialPiece;
int scene3dEntityAerial(const Scene3dPlacement *tank,
                        Scene3dAerialPiece out[SCENE3D_AERIAL_PIECES]);

/* A tank whose player has a picture to fly (a country's flag or a bot's
 * chip) flies it on a flag in place of its pennant. Given the pieces
 * scene3dEntityAerial gave for it, this makes its top piece the bare one
 * (SCENE3D_AERIAL_BARE added to its param) in kScene3dColourPlain, so the
 * flag is the only thing on the aerial and no team colour is left on it, and
 * gives in `flag` the flag (SCENE3D_AERIAL_FLAG, kScene3dColourPlain) and
 * its model matrix: hung from the whip where the pennant was, bent and
 * leaned with the top piece, turned SCENE3D_AERIAL_FLAG_TURN out to the
 * tank's left, and the points' flagScale
 * (scene3dEntitiesSetPoints) times its own size about the corner where its
 * top meets the whip. The drawer draws the flag with the picture as its
 * texture. A tank shows the same flag in every look and at every quality;
 * whether it is in sight is the tank's. */
void scene3dEntityAerialFlag(Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES],
                             Scene3dAerialPiece *flag);

/* On: a tank's lean is left to scene3dEntityModelMatrix and its param is 0,
 * so one model serves every slope and the lean is smooth. Off, which is how
 * it starts: the param names a model built leaning, in steps. */
void scene3dEntitiesLeanInMatrix(bool on);

/* Whether effects are added to what scene3dEntitiesBuild returns. On at the
 * start. */
void scene3dEntitiesSetEffects(bool on);

/* Tells the effects how many seconds have passed since the last build. A
 * build with no call before it counts as a sixtieth of a second. */
void scene3dEntitiesAdvance(float dt);

/* Says that builds were missed before the next one: the view was not up, or
 * the picture was blacked out. The next build then compares nothing with the
 * one before it, as the first build does. A build that comes two seconds
 * or more after the last by the clock on the wall, or after a time step of a
 * quarter of a second or more, is taken the same way without being told.
 * None of the three loses the death of the player's own tank when the
 * builds are told of it (scene3dEntitiesNoteSelfAlive). */
void scene3dEntitiesNoteGap(void);
void scene3dEntitiesNoteGapIn(Scene3dEntityState *state);

/* Whether the clock on the wall is read to find missed builds. On at the
 * start, and kept across a reset. A host that steps its own time, a tool
 * that writes a picture at every step or a test, turns it off: its steps
 * may take any time by the clock and none of them is a pause. */
void scene3dEntitiesSetWallClock(bool on);
void scene3dEntitiesSetWallClockIn(Scene3dEntityState *state, bool on);

/* How damaged each player's tank is, by player number: damage[i] for player
 * i, from 0 for a tank with all its armour to 1 for one with none left, or
 * SCENE3D_DAMAGE_UNKNOWN. Players past count, and every player for NULL,
 * are unknown, which is how a state starts and what a reset goes back to. It
 * is kept until it is said again.
 *
 * A listed tank whose damage is known to be SCENE3D_SMOKE_FROM or more
 * trails smoke from the back of its hull (on a boat, from the boat's deck):
 * a thin pale wisp at first, puffs coming quicker, bigger, longer lived and
 * darker as the damage grows, rising and left behind as it drives on. None
 * at low quality, none with the effects off, and none for a tank not in the
 * lists, which is what a dead tank is: its wreck takes over. A pause, a
 * reset and the effects going off take its smoke out of the air at once.
 *
 * A host says only what its viewer may know of each tank. A tank nothing is
 * said of never smokes. */
#define SCENE3D_DAMAGE_UNKNOWN (-1.0f)
#define SCENE3D_SMOKE_FROM     0.25f
void scene3dEntitiesSetDamage(const float *damage, int count);
void scene3dEntitiesSetDamageIn(Scene3dEntityState *state, const float *damage,
                                int count);

/* Where the eye is, for the builds from now on, or NULL for not known. The
 * smoke from the player's own tank is thinned while the eye is close to that
 * tank, so that with the camera pulled in behind it the view ahead stays
 * clear. Every other tank's smoke, and the own tank's with the eye further
 * off or not known, is not thinned. */
void scene3dEntitiesSetEye(const float eye[3]);
void scene3dEntitiesSetEyeIn(Scene3dEntityState *state, const float eye[3]);

/* How much the own tank's damage smoke is thinned, 0 (not at all) up to
 * SCENE3D_OWN_SMOKE_CUT_MOST, for an eye `distance` squares from that tank
 * and a tank `share` hurt (0 just smoking .. 1 no armour left): none from
 * SCENE3D_OWN_SMOKE_CLEAR_FROM squares out, the most from
 * SCENE3D_OWN_SMOKE_THINNEST in, eased between, and more for the darker
 * smoke of a worse hurt tank. A puff thinned by c is drawn c of the way from
 * where it is in its fading to gone, and smaller. With the chase camera, the
 * rig's own distance puts the eye about 4.4 squares from the tank, the two
 * zoom steps nearer about 2.3 and 1.4, and the next step out about 6.7, so
 * the default zoom and every nearer one get the most and further out none. */
#define SCENE3D_OWN_SMOKE_THINNEST   4.6f
#define SCENE3D_OWN_SMOKE_CLEAR_FROM 6.0f
#define SCENE3D_OWN_SMOKE_CUT_LEAST  0.50f /* for smoke just begun */
#define SCENE3D_OWN_SMOKE_CUT_MOST   0.65f /* for a tank with no armour left */
float scene3dOwnSmokeCut(float distance, float share);

/* How much a puff of the player's own smoke at `puff`, from its damage or,
 * at ultra quality, out of its gun, is cleared, 0 (not at all) to 1 (gone),
 * because seen from `eye` it lies over the ground the gun of the tank at
 * `tank` facing `heading` points along: where the line from the eye through
 * the puff comes down to a tank's height over the tank's ground,
 * SCENE3D_OWN_AIM_UP up, from SCENE3D_OWN_AIM_FROM to
 * SCENE3D_OWN_AIM_TO squares ahead of the tank and SCENE3D_OWN_AIM_HALF
 * either side of its line, both widened by the puff's `radius` as seen
 * there, cleared fully inside and eased out over SCENE3D_OWN_AIM_SOFT
 * squares round it. Smoke on the engine deck, beside the tank, behind it and
 * high against the sky is left, so a hurt tank still shows it; smoke rising
 * or drifting into the picture where the player aims, and the gun's smoke
 * rolled out ahead of it, is cleared, at any distance of the eye. Another
 * tank's smoke is not. 0 for an eye no higher than that height, a puff at or
 * above the eye, or any of it not a number. */
#define SCENE3D_OWN_AIM_FROM 1.0f
#define SCENE3D_OWN_AIM_TO   9.0f
#define SCENE3D_OWN_AIM_HALF 0.9f
#define SCENE3D_OWN_AIM_SOFT 0.6f
#define SCENE3D_OWN_AIM_UP   0.25f
float scene3dOwnSmokeAimCut(const float eye[3], const float tank[3],
                            float heading, const float puff[3], float radius);

/* The damage list for a game, where a player may know of no tank's armour
 * but their own: every entry SCENE3D_DAMAGE_UNKNOWN but player's, which is
 * how much of fullArmour its armour is short of. A player out of range (-1
 * for none) or a fullArmour of 0 or less leaves every entry unknown. */
void scene3dDamageOwnTank(float damage[MAX_TANKS], int player, int armour,
                          int fullArmour);

/* Says, for the next build only, whether the player's own tank is alive
 * (overviewSnapshotTankAlive). The lists do not tell: they hold what stands
 * on ground shown live, and in Pillbox View, Base View or Allied Tank View
 * under a rule that shows only the thing watched, the ground round the
 * player's living tank is not, so the tank is in no list. Told alive, the own
 * tank leaving the lists makes nothing. Told dead where the last build told
 * anything was told alive, the tank has died and leaves its wreck where it
 * was last listed: once for each death, on that build, pause or no pause.
 * Told dead again, nothing is made, whatever the lists hold. What was told
 * last is kept until a reset; told dead with nothing told since one, it
 * leaves a wreck only on a build that follows the last with no pause. A
 * build with no call before it leaves a wreck only if an explosion goes off
 * on the tank's place within a moment either way. */
void scene3dEntitiesNoteSelfAlive(bool alive);
void scene3dEntitiesNoteSelfAliveIn(Scene3dEntityState *state, bool alive);

/* How hard the camera should shake for the explosions first seen since this
 * was last called: 0 for none, 1 for one on the player's own tank, less with
 * distance. Asking clears it. Always 0 at low quality. */
float scene3dEntitiesTakeShake(void);

/* Whether the player's own tank blew up a moment ago and has not come back:
 * where its wreck is and how many seconds ago. scene3dCameraUpdate stays
 * there for that moment whatever it is told to follow. */
bool scene3dEntitiesSelfWreck(float pos[3], float *age);

/* A tank that blows up with a fireball, the player's own or anyone's in
 * view, breaks in two. Its hull is the wreck (SCENE3D_WRECK_HULL), and its
 * top half (SCENE3D_WRECK_TOP) is thrown off with the fireball, the one a
 * build first lists by the wreck within a moment of the tank blowing up.
 * It goes on an arc of its own, clear of the flames and the smoke the
 * fireball leaves so it can be seen: up to SCENE3D_TOP_PEAK over the
 * ground and SCENE3D_TOP_LEAD ahead of the fireball the way it goes (a
 * fireball that hardly moves throws it out to one side), turning over and
 * over, on fire. It stays up there, sinking a little, while the fireball
 * flies: where the fireball ends is not known until it has gone, so the
 * arc keeps to the fireball's line, and once the fireball is gone the top
 * half comes down on a curve from where it is, going as it was, to the
 * place it went off. It comes to rest there as it lands, lying on its foot
 * or on its roof and leaning as the ground does, and lies there as long as
 * its hull does. In the deep sea it goes under and is gone. A tank that
 * dies with no fireball, as one that drowns, stays whole.
 *
 * The top half as drawn and its way through the air. */
#define SCENE3D_TOP_PEAK   2.0f /* the top of its arc over the ground, squares */
#define SCENE3D_TOP_LEAD   1.0f /* the most it is ahead of its fireball, squares */
#define SCENE3D_TOP_UP     0.55f /* seconds it takes to get up there and
                                   out ahead */
typedef struct Scene3dEntityTopHalf {
  float pos[3];
  float heading, pitch, roll;
  float spin[3];     /* how fast it turns, radians a second: heading, pitch,
                        roll */
  float scale;       /* how big it is: SCENE3D_TOP_SCALE in the air, 1 lying
                        on the ground, 0 gone */
  float lead[2];     /* the way it is thrown ahead of its fireball, a unit
                        on the ground: the fireball's way once it moves */
  float rest;        /* how high its middle lies over what it lies on */
  float restRoll;    /* 0 lying on its foot, half a turn on its roof */
  bool  landing;     /* its fireball has gone and it is coming down */
  bool  sea;         /* and it comes down in the deep sea, and is gone */
  bool  down;        /* it is lying where it came down */
  float landAt;      /* its age when its fireball went, seconds */
  float landTime;    /* seconds from then until it is down */
  float landFrom[3]; /* where it was then, its height over where it ends */
  float landTo[2];   /* where it comes down: where its fireball went off */
  float landRise;    /* how fast it was going up then, squares a second */
  float landBow;     /* how far out to the side it goes as it comes down */
} Scene3dEntityTopHalf;

#define SCENE3D_TOP_SCALE 1.3f /* how big it is in the air, a little over
                                  its size on the tank so it reads at the
                                  distance the game is seen from */

/* A top half just thrown off the wreck at `wreck` (its origin) facing
 * `heading`, lying `rest` over the ground once down (0 or less for
 * SCENE3D_WRECK_TOP_REST): where it stood on the hull, turning, the way it
 * is thrown until its fireball is seen to move, and whether it comes to
 * rest on its roof, all by `seed`. */
void scene3dEntityTopHalfStart(Scene3dEntityTopHalf *h, const float wreck[3],
                               float heading, float rest, uint32_t seed);

/* Moves a top half on by dt seconds, `age` seconds after it was thrown.
 * While its fireball flies, it is at (x, z) going (vx, vz) squares a
 * second, and `ground` is the height of the ground (or water) under the top
 * half; once landing, (x, z) and (vx, vz) are not looked at and `ground` is
 * the height of what it comes down on where it comes down, with that
 * leaning `leanPitch` and `leanRoll` (radians, as a tank there facing the
 * top half's heading would lean). Gives false once it has gone, which on
 * land it does not do: its hull decides that. dt 0 moves and turns
 * nothing: the world stands still. */
bool scene3dEntityTopHalfStep(Scene3dEntityTopHalf *h, float x, float z,
                              float vx, float vz, float ground,
                              float leanPitch, float leanRoll, float age,
                              float dt);

/* Its fireball has gone, `age` seconds after the top half was thrown, at
 * (x, z): it comes down there, onto what lies `ground` high, or with `sea`
 * into the deep sea whose surface that is. Gives the seconds until it is
 * down. */
float scene3dEntityTopHalfLand(Scene3dEntityTopHalf *h, float x, float z,
                               float ground, float age, bool sea);

/* Where a camera going with a fireball at `fire` looks to have that
 * fireball's top half in view as well: SCENE3D_TOP_FRAME of the way from
 * the fireball to the nearest top half within SCENE3D_TOP_FRAME_NEAR
 * squares of it on the ground, which is out ahead and up over it. Gives
 * false, and `fire` itself, where there is none. */
#define SCENE3D_TOP_FRAME      0.5f
#define SCENE3D_TOP_FRAME_NEAR 2.5f
bool scene3dEntitiesTopHalfFrameIn(const Scene3dEntityState *state,
                                   const float fire[3], float out[3]);

/* The top halves in the air, up to max of them, as the last build placed
 * them. Gives how many there are. */
int scene3dEntitiesTopHalvesIn(const Scene3dEntityState *state,
                               Scene3dEntityTopHalf *out, int max);

/* Where things are put on a tank and a boat (Scene3dFixedPoints in
 * scene3d_models.h): the muzzle flash and the height a shell in flight is
 * drawn at, the aerial (none at all where points->aerial is false), the
 * exhaust (none where points->exhaust is false), a damaged tank's smoke, and
 * how high a tank on a boat stands, which moves its aerial, its flash, its
 * smoke and a wreck sinking on its boat. NULL is the built-in models' points,
 * which is how a state starts; what is said is kept across a reset. Only what
 * is drawn moves: every placement's place on the map, and every test of what
 * a shell is near, are the lists' own. */
void scene3dEntitiesSetPoints(const Scene3dFixedPoints *points);
void scene3dEntitiesSetPointsIn(Scene3dEntityState *state,
                                const Scene3dFixedPoints *points);

/* The palette (scene3d_palette.h) the effects of the builds with this state
 * are coloured from: the dust, mud, smoke, bits thrown and the marks tracks
 * and bursts leave, at every quality and in both looks; NULL is the
 * built-in one, which they are coloured from until it is given.
 * scene3dEntitiesSetPalette is the same for the builds with no state. */
void scene3dEntitiesSetPalette(const Scene3dPalette *palette);
void scene3dEntitiesSetPaletteIn(Scene3dEntityState *state,
                                 const Scene3dPalette *palette);

/* scene3dEntitiesMarks, scene3dEntitiesTakeBuilt and
 * scene3dEntitiesSetQuality are declared in scene3d_types.h, where the drawer
 * finds them. */

/* Track marks that last. They come with high effects and up (high and
 * ultra quality, or a Custom quality's Effects at High or Full);
 * scene3dTrackMarksLast says which qualities have them. scene3dTrackMarkLife is how
 * many seconds a tank's track mark lasts on a kind of ground
 * (SCENE3D_GROUND_* in scene3d_ground.h) at a quality, 0 where that ground
 * takes none: water, a boat, a bridge, a building, and at the qualities
 * without lasting marks a road and a crater as well. A mark on a road is a
 * streak of dust that begins to fade at once; any other is whole for the
 * first half of its life. scene3dTrackMarksKept is how many marks, soot
 * included, are kept at a quality: past that a new one takes the oldest
 * one's place, and with lasting marks the oldest
 * SCENE3D_TRACK_MARKS_GOING fade towards the one that goes next, so that
 * none is seen to vanish. */
#define SCENE3D_TRACK_MARKS_GOING 48
bool scene3dTrackMarksLast(uint32_t quality);
float scene3dTrackMarkLife(int groundKind, uint32_t quality);
int scene3dTrackMarksKept(uint32_t quality);
/* The most vertices and indices the marks' mesh (scene3dEntitiesMarks) can
 * have with effects at `effects` (SCENE3D_EFFECTS_* in scene3d_detail.h):
 * every place kept holding the mark that takes the most. Low and medium
 * effects are the same. The marks are the same in every look and skin, so
 * nothing else changes it. */
void scene3dMarksMeshMost(int effects, uint32_t *verts, uint32_t *indices);
/* How many track marks the state holds now, and how much of itself the one
 * laid `back` marks ago shows, 0..1 (0 for one that is gone): what a test
 * reads. */
int scene3dEntitiesTrackMarksIn(const Scene3dEntityState *state);
float scene3dEntitiesTrackMarkShowsIn(const Scene3dEntityState *state,
                                      int back);

/* Forgets the dust and smoke in the air, the marks on the ground and where
 * everything was: for a new game. */
void scene3dEntitiesReset(void);

/* ---- a state for each view ----
 *
 * Everything this module remembers between builds (where things were, the
 * dust and smoke in the air, the marks on the ground, where trees are thinned,
 * the camera's shake, the quality) is one Scene3dEntityState. The calls
 * above work on a state the process keeps, which is right while one view
 * draws. Two views in one process, a game and a replay say, each make their
 * own and use the calls below, which are the calls above with the state in
 * front; NULL for the state is the process's own.
 *
 * A view that owns a state also tells its drawer and its camera, which ask
 * the entity builder things by themselves: scene3dGpuSetEntities in
 * scene3d_gpu.h and Scene3dCamera.entities in scene3d_camera.h. And it may
 * give the state its own record of the ground (the Scene3dGroundSeen it
 * syncs), so that heights are read from its map and not from whichever map
 * was synced last in the process. */
struct Scene3dGroundSeen;
Scene3dEntityState *scene3dEntityStateCreate(void);
void scene3dEntityStateDestroy(Scene3dEntityState *state);
/* seen must outlive the state or be set back to NULL first. */
void scene3dEntityStateSetGround(Scene3dEntityState *state,
                                 const struct Scene3dGroundSeen *seen);

/* Light from blasts. At high and ultra quality the last build's explosions
 * in their bright stages and muzzle flashes light what is round them, and at
 * ultra quality fires (on wrecks, damaged tanks and pillboxes) and hot
 * shells do too: each is a point of light where it was placed, as bright as
 * its kind and stage make it and fading to nothing at `reach`, fires
 * flickering a little. Lights within a little of each other are one.
 * scene3dEntitiesLightsIn copies up to maxOut of them and returns how many
 * it copied; none at any other quality and none with the effects off. The
 * drawer picks the few it lights with (scene3dBlastLightsPick). The world
 * standing still, a build with no time passed gives the same lights again.
 *
 * scene3dBlastLightOfDetail is the one place that says what a quality's
 * values get: none, the plain form (high effects without the rich lighting:
 * explosions and gunfire, no walls stopping the light,
 * SCENE3D_BLAST_LIGHTS_PLAIN of them drawn) or the full one (the rich
 * lighting, as at ultra: fires and hot shells as well, stopped by the walls
 * nearest each, SCENE3D_BLAST_LIGHTS_FULL drawn). scene3dBlastLightLevel is
 * the same for a quality's own values. */
#define SCENE3D_BLAST_LIGHT_NONE  0
#define SCENE3D_BLAST_LIGHT_PLAIN 1
#define SCENE3D_BLAST_LIGHT_FULL  2
struct Scene3dDetail;
int scene3dBlastLightOfDetail(const struct Scene3dDetail *detail);
int scene3dBlastLightLevel(uint32_t quality);
/* The most lights a frame is lit with in the plain form and in the full
 * one. The drawer's shader has room for the full number. */
#define SCENE3D_BLAST_LIGHTS_PLAIN 4
#define SCENE3D_BLAST_LIGHTS_FULL  8
/* The most lights at a level, 0 for SCENE3D_BLAST_LIGHT_NONE. */
int scene3dBlastLightsMost(int level);
#define SCENE3D_BLAST_LIGHTS_MAX 32
/* The most walls a light is stopped by: the buildings nearest it within its
 * reach, each a box standing on the map's squares. */
#define SCENE3D_BLAST_WALLS 4
typedef struct Scene3dBlastLight {
  float pos[3]; /* world space */
  float reach;  /* squares: it lights nothing further off */
  float rgb[3]; /* its colour times how bright it is: 1 lights a face turned
                   to it from half a square off about as the sun does */
  int   wallCount; /* how many of walls stop its light */
  float walls[SCENE3D_BLAST_WALLS][4]; /* west, north, east and south edges
                                          of a box of building squares */
  float wallTop[SCENE3D_BLAST_WALLS];  /* how high each box stands */
} Scene3dBlastLight;
int scene3dEntitiesLightsIn(const Scene3dEntityState *state,
                            Scene3dBlastLight *out, int maxOut);
/* The lights a frame is lit with, of `count` given: those whose reach comes
 * inside all six of `planes` (each a side of the picture, a point inside it
 * at or above nothing; NULL for no picture to be outside of), the brightest
 * and the nearest `eye` first, up to `most`. Writes which they are into
 * `picked`, best first, and returns how many. A light's score is how bright
 * it is over 1 and a hundredth of its distance from the eye squared, so of
 * two alike the nearer is kept, and a bright one far off gives way to a
 * dimmer one close by only when it is several times as far. */
int scene3dBlastLightsPick(const Scene3dBlastLight *all, int count,
                           const float eye[3], const float (*planes)[4],
                           int most, int *picked);

/* What pushes small things on the ground aside at ultra quality: the last
 * build's tanks on land, each flattening what is under it and the trail it
 * has just left, which springs back over about a second, and its fresh
 * explosions, each throwing what is round it outward for a moment.
 * scene3dEntitiesPushesIn copies up to maxOut and returns how many it
 * copied; none at any other quality and none with the effects off. The
 * drawer picks the few nearest the eye. */
#define SCENE3D_PUSHES_MAX 24
typedef struct Scene3dPush {
  float pos[3];  /* a tank's middle or an explosion, world space */
  float tail[2]; /* x and z where a tank stood about a second ago; an
                    explosion's are its own */
  float reach;   /* squares round pos and the trail it pushes */
  float power;   /* 0..1: an explosion's falls away as it ages */
  bool  blast;   /* an explosion */
} Scene3dPush;
int scene3dEntitiesPushesIn(const Scene3dEntityState *state, Scene3dPush *out,
                            int maxOut);

int scene3dEntitiesBuildIn(Scene3dEntityState *state, Scene3dPlacement *out,
                           int maxOut, const screenTanks *tanks,
                           const screenLgm *lgms, const screenBullets *bullets,
                           const OverviewMap *om, const uint8_t *heights);
void scene3dEntityModelMatrixIn(const Scene3dEntityState *state,
                                const Scene3dPlacement *p, float out[16]);
/* The same matrix with nothing in its bottom row: the placement's motion is
 * left in p->anim for the caller to hand the drawer in Scene3dGpuDraw.anim
 * with SCENE3D_DRAW_ANIM, which is the way that does not depend on what kind
 * of matrix places the model. */
void scene3dEntityPlaceMatrixIn(const Scene3dEntityState *state,
                                const Scene3dPlacement *p, float out[16]);
int scene3dEntityAerialIn(const Scene3dEntityState *state,
                          const Scene3dPlacement *tank,
                          Scene3dAerialPiece out[SCENE3D_AERIAL_PIECES]);
void scene3dEntityAerialFlagIn(const Scene3dEntityState *state,
                               Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES],
                               Scene3dAerialPiece *flag);
void scene3dEntitiesLeanInMatrixIn(Scene3dEntityState *state, bool on);
void scene3dEntitiesSetEffectsIn(Scene3dEntityState *state, bool on);
/* Whether the explosion drawn is a skin's (scene3dSkinBursts): at ultra
 * quality a skin's explosion is placed as at high, with nothing thrown or
 * added round it, and only the built-in one is placed as the fuller blast.
 * Off at the start, and kept across a reset. */
void scene3dEntitiesSetSkinBurstsIn(Scene3dEntityState *state, bool skin);
/* Whether an explosion on the water is drawn with the explosion it would
 * have on land as well as its splash, to set the two looks side by side.
 * Off at the start, and kept across a reset. */
void scene3dEntitiesSetWaterFireIn(Scene3dEntityState *state, bool on);
/* How the swamp's water is drawn, so that a bubble comes up only from it
 * (scene3d_swamp.h): images has bit SCENE3D_SURFACE_* set for each surface
 * of painted ground a skin gives an image for; water is the skin's mask of
 * its swamp image's water (3d/ground_swamp_water.png), side by side from the
 * north-west corner, 0 ground to 255 water, or NULL for none; repeat is how
 * many squares a copy of the swamp image covers. The mask is copied, brought
 * down to SCENE3D_ENTITY_SWAMP_SIDE across. With a swamp image and no mask
 * no bubble comes up. Nothing at the start (the view's own swamp), and kept
 * across a reset. */
#define SCENE3D_ENTITY_SWAMP_SIDE 64
void scene3dEntitiesSetSwampIn(Scene3dEntityState *state, uint32_t images,
                               const uint8_t *water, int side, float repeat);
void scene3dEntitiesSetSwamp(uint32_t images, const uint8_t *water, int side,
                             float repeat);
/* Whether swamp square (mx, my) shows water a bubble can come up from, as
 * the swamp is drawn now: false on a square of mud, or one that is not
 * swamp. Mines and sight aside. The still tool marks the squares that
 * cannot (--mark-bubbles). */
bool scene3dEntitiesSwampBubblesIn(Scene3dEntityState *state,
                                   const OverviewMap *om, int mx, int my);
/* How a builder comes down to the ground, SCENE3D_LANDING_* (BuilderLanding
 * in a skin's [Scene3d]): under his parachute, which falls in round him as
 * he lands, or on the craft that a skin's builder_chute.glb is, which flies
 * level with a gentle bob, carries him down to the ground, and then with a
 * ring of dust and light round him hovers a moment and rises away, fading
 * (SCENE3D_LANDER). Anything else is the parachute, which is also what a
 * state has until it is told, and what it is told is kept across a
 * reset. */
void scene3dEntitiesSetLandingIn(Scene3dEntityState *state, int landing);
void scene3dEntitiesSetLanding(int landing);

/* How far the deep sea's surface lies below a river's, and a river's bed
 * below its surface, in squares (a skin's SeaDrop and RiverBedDepth): the
 * deep sea's splashes, rings and boats sit on its surface, and what falls
 * in a river lies on its bed. 0 for each is the built-in: the deep sea one
 * level with the river, and SCENE3D_RIVER_DEPTH. */
void scene3dEntitiesSetWaterIn(Scene3dEntityState *state, float seaDrop,
                               float riverBed);
void scene3dEntitiesSetWater(float seaDrop, float riverBed);
/* The small things that happen in the world which a skin may turn off, a
 * SCENE3D_ALIVE_* bit each (scene3d_models.h; a look's aliveOff, from its
 * [Scene3d] switches): what is set here is not made at any quality, and is
 * kept across a reset.
 *   SCENE3D_ALIVE_CRATER_SMOKE  a fresh crater's kick of earth and its thin
 *                               smoke (CraterSmoke): made at medium quality
 *                               and up for a square in sight seen to become
 *                               a crater, one source to a patch of joined
 *                               craters and never more than six at once.
 *   SCENE3D_ALIVE_SPLASHES      the rings and spray of a boat taken or left
 *                               and the quiet sinking of a tank that went
 *                               down in deep water (BoatSplash): made at
 *                               medium quality and up.
 *   SCENE3D_ALIVE_ROAD_SETTLE   a road a builder has just laid showing
 *                               dark and settling into the road's colour,
 *                               with grit rolling off its edges
 *                               (RoadSettle): medium quality and up, and
 *                               six squares at once at most.
 *   SCENE3D_ALIVE_BUILD_WORK    the builder's work as it is done: the
 *                               boarding round a wall or pillbox going up,
 *                               the dust and ripples of building, a road
 *                               settling, and trees falling when a forest
 *                               square is cut down (BuildWork). Off, what
 *                               is built or cut shows as it is at once.
 *   SCENE3D_ALIVE_PILL_PICKUP   a dead pillbox a tank picks up shrinking
 *                               away towards it (PillPickUp). Off, it is
 *                               gone at once. */
void scene3dEntitiesSetAliveOffIn(Scene3dEntityState *state, uint32_t off);

/* Whether a tank on a base rides up on the base model's top, as on the
 * pieces lying on rubble (the look's baseRise, BaseRise On). Off, the
 * built-in, it stays on the ground. Only how it is drawn: its
 * speed does not change. */
void scene3dEntitiesSetBaseRiseIn(Scene3dEntityState *state, bool on);
void scene3dEntitiesSetAliveOff(uint32_t off);
/* How many fresh craters' sources are smoking, and where the first `max` of
 * them are, x and z, into `at` (which may be NULL). */
int scene3dEntitiesCraterSmokesIn(const Scene3dEntityState *state,
                                  float (*at)[2], int max);
/* How many boats have been seen taken and how many left, each with its
 * splash, since the state was last reset. Either may be NULL. */
void scene3dEntitiesBoatSplashesIn(const Scene3dEntityState *state,
                                   uint32_t *taken, uint32_t *left);
/* How many squares of road just laid are still settling. */
int scene3dEntitiesFreshRoadsIn(const Scene3dEntityState *state);
/* The forest's trees: how many kinds of tree it picks between (`slots`,
 * scene3dSkinTreeSlots), a bit for each the skin gives in `given`, and
 * whether the rest are the miniature look's firs. A tree from the skin's
 * files falls whole in either look, as a built-in round tree does; a
 * built-in fir snaps off over a stump that stands until it has sunk away.
 * Until it is told, a state takes the built-in four, none given, and firs in
 * the miniature look; what is told is kept across a reset. */
void scene3dEntitiesSetTreesIn(Scene3dEntityState *state, int slots,
                               uint32_t given, bool firs);

/* One model the entity builder places, as a drawer that keeps a table of
 * built models looks it up: its kind, param and colour. */
typedef struct Scene3dModelKey {
  uint8_t kind;    /* Scene3dModelKind */
  uint8_t param;
  uint8_t rgba[4];
} Scene3dModelKey;

/* The models of the effects the builder places at `quality`
 * (SCENE3D_QUALITY_*), by this state's skin bursts: every stage of the
 * explosions, splashes, muzzle flashes, flames, sparks and embers, what is
 * thrown, the puffs in every colour they are made in, the ripples and the
 * wreck, the wreck first; and at ultra quality billows of smoke and fire,
 * the hearts and streamers of blasts burning on, the flash a gun throws on
 * the ground, tracks' dust and clods, felled trees and leaves in the air. A
 * drawer builds them before a game needs them, so
 * that none is built in the middle of a fight. Writes at most max of them to
 * out and returns how many there are, which is under
 * SCENE3D_EFFECT_MODELS_MAX. */
#define SCENE3D_EFFECT_MODELS_MAX 480
int scene3dEntitiesEffectModelsIn(const Scene3dEntityState *state,
                                  uint32_t quality, Scene3dModelKey *out,
                                  int max);
/* The same for the values a frame is drawn with: the full effects' models
 * with its full effects, and a pillbox's billows with its column of smoke. */
int scene3dEntitiesEffectModelsForIn(const Scene3dEntityState *state,
                                     const Scene3dDetail *detail,
                                     Scene3dModelKey *out, int max);
/* Whether birds fly up out of forests (see Birds above), and gulls and
 * ducks are about the water with ambient life on. On at the start, and
 * kept across a reset. */
void scene3dEntitiesSetBirdsIn(Scene3dEntityState *state, bool on);
/* Whether the gulls and the ducks about the water are drawn at all, as the
 * skin decides (scene3dSkinWaterBirds): a skin with 3D files of its own that
 * gives no gull.glb has no gulls, and one without both duck files no ducks.
 * Both on at the start, and kept across a reset. The birds setting
 * (scene3dEntitiesSetBirdsIn) turns them off whatever this says. */
void scene3dEntitiesSetWaterBirdsIn(Scene3dEntityState *state, bool gulls,
                                    bool ducks);
void scene3dEntitiesSetWaterBirds(bool gulls, bool ducks);
/* Sets the clock every age and the life about the water (gulls, ducks and
 * swamp bubbles, which come and go by it) are kept on, in seconds, from 1
 * up to 7999: for a test or a still picture to show a chosen moment. The
 * clock is taken back by 4000 seconds at the first build from 8000 on. */
void scene3dEntitiesSetClockIn(Scene3dEntityState *state, float seconds);
/* That clock now: 0 before the first build, and from 1 up after. */
float scene3dEntitiesClockIn(const Scene3dEntityState *state);
/* Whether a damaged tank gives off smoke, and at ultra quality fire. On at
 * the start, and kept across a reset. Off, the damage still shows hits. */
void scene3dEntitiesSetHurtSmokeIn(Scene3dEntityState *state, bool on);
/* Whether a tank's hull keeps to the way it travels, the sixteenth of a turn
 * its listed frame says, while its turret and gun turn to where it aims
 * (Scene3dPlacement.turret): for a tank whose model has a turret
 * (scene3dEntitiesSetTurretsIn). The hull turns the shortest way round,
 * never past the sixteenth it is turning to. While the tank's aim keeps
 * turning, the hull turns with it at the aim's own rate, a little more than
 * half a sixteenth behind, so it moves without stopping through a long
 * turn; otherwise, as when the aim stops or jumps, it swings one sixteenth
 * in SCENE3D_HULL_EASE seconds, so a tank that stops ends on its sixteenth.
 * Off at the start and kept across a reset; off, or for a model with no
 * turret, a tank faces where it aims. */
#define SCENE3D_HULL_EASE 0.12f
void scene3dEntitiesSetHullFollowsIn(Scene3dEntityState *state, bool on);
/* Which of the tank's models has a turret (scene3dMeshTurret): the one on
 * land, and the one on a boat. Each tank is placed by the model it is drawn
 * with. Neither at the start, and kept across a reset. */
void scene3dEntitiesSetTurretsIn(Scene3dEntityState *state, bool land,
                                 bool boat);
void scene3dEntitiesAdvanceIn(Scene3dEntityState *state, float dt);
float scene3dEntitiesTakeShakeIn(Scene3dEntityState *state);
bool scene3dEntitiesSelfWreckIn(const Scene3dEntityState *state, float pos[3],
                                float *age);
/* Whether the player's own tank was last lost in deep sea with no boat
 * under it, so that its hull is drawn going down there, and it has not been
 * seen or told alive since. Made with its wreck at any quality while the
 * effects are on; a tank lost in a river, on a boat or on land is not. A
 * reset, or a stretch the builder forgets that its death is not in, clears
 * it. */
bool scene3dEntitiesSelfSankIn(const Scene3dEntityState *state);
void scene3dEntitiesResetIn(Scene3dEntityState *state);
/* scene3dEntitiesMarksIn, scene3dEntitiesClearingsIn,
 * scene3dEntitiesTakeBuiltIn and scene3dEntitiesSetQualityIn are declared in
 * scene3d_types.h. */

/* The time the next builds' frames are drawn at (scene3dGpuClock), which
 * the water's waves move by: a tank on its boat rides them by the same at
 * ultra quality. Until it is given, nothing rides them.
 * scene3dEntitiesSetSwellTime is the same for the builds with no state. */
void scene3dEntitiesSetSwellTimeIn(Scene3dEntityState *state, float time);
void scene3dEntitiesSetSwellTime(float time);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_ENTITIES_H */
