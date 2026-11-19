/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          mapeditor_undo.h
 * Purpose:
 *   Undo/redo system for the map editor. Tracks tile and
 *   object changes grouped into commands.
 *********************************************************/

#ifndef MAPEDITOR_UNDO_H
#define MAPEDITOR_UNDO_H

#include <stdbool.h>
#include "global.h"
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A single square's change within a command: its terrain and its ground
 * height, before and after. A change to one leaves the other's old and new
 * values equal. */
typedef struct {
    BYTE x;
    BYTE y;
    BYTE oldTerrain;
    BYTE newTerrain;
    BYTE oldHeight;
    BYTE newHeight;
} TileChange;

/* Object change types. */
typedef enum {
    OBJ_ADD,
    OBJ_REMOVE,
    OBJ_MODIFY
} ObjChangeType;

typedef enum {
    OBJ_BASE,
    OBJ_PILL,
    OBJ_START
} ObjKind;

/* A single object change within a command. */
typedef struct {
    ObjChangeType changeType;
    ObjKind kind;
    int index;
    union {
        base baseData;
        pillbox pillData;
        start startData;
    } oldData;
    union {
        base baseData;
        pillbox pillData;
        start startData;
    } newData;
} ObjChange;

/* A command groups all changes from a single user action. */
typedef struct {
    TileChange *tileChanges;
    int numTileChanges;
    int capTileChanges;
    ObjChange *objChanges;
    int numObjChanges;
    int capObjChanges;
} EditCommand;

#define UNDO_STACK_MAX 100

typedef struct {
    EditCommand commands[UNDO_STACK_MAX];
    int count;      /* Number of commands in the undo stack */
    int redoCount;  /* Number of commands in the redo portion */
    int savedCommandIndex; /* Stack count at last save (-1 = lost) */
    bool building;  /* True while a command is being recorded */
} UndoStack;

/* Call before starting any edit operation. */
void undoBeginCommand(UndoStack *stack);

/* Record a tile change. Call BEFORE writing to mapItem.
 * The square's height is recorded as unchanged.
 * Deduplicates: if (x,y) already recorded, only the new values are updated. */
void undoRecordTile(UndoStack *stack, map mp, BYTE x, BYTE y, BYTE newTerrain);

/* Record a change to a square's ground height and not its terrain. Call
 * BEFORE writing to height. Deduplicates as undoRecordTile does. */
void undoRecordHeight(UndoStack *stack, map mp, BYTE x, BYTE y, BYTE newHeight);

/* Record a change to both a square's terrain and its height. Call BEFORE
 * writing either. Deduplicates as undoRecordTile does. */
void undoRecordTileHeight(UndoStack *stack, map mp, BYTE x, BYTE y,
                          BYTE newTerrain, BYTE newHeight);

/* A copy of the terrain and heights of a rectangle of the map, taken before
 * an operation that rewrites the rectangle in place, so the squares it
 * changed can be recorded afterwards. */
typedef struct {
    int   x1, y1, x2, y2;
    BYTE *terrain; /* [(x - x1) * h + (y - y1)] */
    BYTE *height;
} UndoRegion;

/* Copy the rectangle x1..x2 by y1..y2, both ends included and clipped to the
 * map. Returns false, holding nothing, when out of memory. */
bool undoRegionSave(UndoRegion *region, map mp, int x1, int y1, int x2, int y2);

/* Record every square of a saved rectangle whose terrain or height is no
 * longer what was saved, with the saved values as the old ones, then free
 * the copy. Call after the operation has written the map. */
void undoRegionRecord(UndoStack *stack, map mp, UndoRegion *region);

/* Free a saved rectangle without recording anything. */
void undoRegionFree(UndoRegion *region);

/* Record object changes. */
void undoRecordObjAdd(UndoStack *stack, ObjKind kind, int index, const void *data);
void undoRecordObjRemove(UndoStack *stack, ObjKind kind, int index, const void *data);
void undoRecordObjModify(UndoStack *stack, ObjKind kind, int index,
                         const void *oldData, const void *newData);

/* Finalize the current command and push it onto the stack.
 * Discards empty commands. Clears redo history. */
void undoEndCommand(UndoStack *stack);

/* Apply undo. Returns false if nothing to undo. */
bool undoApply(UndoStack *stack, map mp, pillboxes pb, bases bs, starts ss);

/* Apply redo. Returns false if nothing to redo. */
bool redoApply(UndoStack *stack, map mp, pillboxes pb, bases bs, starts ss);

/* Free all commands in the stack. */
void undoStackClear(UndoStack *stack);

/* Initialize an undo stack (zero everything). */
void undoStackInit(UndoStack *stack);

/* Query: can undo/redo? */
bool undoCanUndo(const UndoStack *stack);
bool undoCanRedo(const UndoStack *stack);

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_UNDO_H */
