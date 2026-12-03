/*
 * The Log Viewer's map gives a crater the same joined piece as the game.
 *
 * The viewer works out each square's tile in lv_screenCalcSquare
 * (src/logviewer/screen.c), which reads the square's four sides off its own
 * map, takes the mines off and asks the game's screenCalcCrater
 * (src/bolo/screencalc.c) for the piece. This case builds the squares round
 * one crater on a decoder's map, for each of the sixteen patterns of open
 * sides and each terrain that opens a side, and checks the piece the viewer
 * reads back. A mined crater in the middle, and mined craters on its sides,
 * give the same pieces as plain ones.
 *
 * test_screencalc_crater.c checks screenCalcCrater itself.
 */
#include <stdbool.h>
#include <string.h>

#include "lv_global.h"
#include "lv_tilenum.h"
#include "backend.h"
#include "logviewer.h"
#include "lv_bolo_map.h"
#include "test_harness.h"

BYTE lv_screenCalcSquare(BYTE xValue, BYTE yValue, BYTE scrX, BYTE scrY);

/* Open sides as bits: 1 above, 2 below, 4 left, 8 right. */
static const BYTE kPieceFor[16] = {
    CRATER,            CRATER_ABOVE,      CRATER_BELOW,      CRATER_VERT,
    CRATER_LEFT,       CRATER_AL,         CRATER_BL,         CRATER_EDGE_RIGHT,
    CRATER_RIGHT,      CRATER_AR,         CRATER_BR,         CRATER_EDGE_LEFT,
    CRATER_HORZ,       CRATER_EDGE_BELOW, CRATER_EDGE_ABOVE, CRATER_MIDDLE
};

/* Well inside the mine edge, so no square here counts as mined unless it
 * holds a mine. */
#define CX 100
#define CY 100

/* Grass over the crater's square and its eight neighbours, then the crater
 * and the sides that `open` names holding `joins`. */
static void layOut(LogViewerState *lv, BYTE centre, int open, BYTE joins) {
    for (int dx = -1; dx <= 1; dx++) {
        for (int dy = -1; dy <= 1; dy++) {
            lv_mapSetPos(&lv->mp, (BYTE) (CX + dx), (BYTE) (CY + dy), GRASS);
        }
    }
    lv_mapSetPos(&lv->mp, CX, CY, centre);
    if (open & 1) lv_mapSetPos(&lv->mp, CX, CY - 1, joins);
    if (open & 2) lv_mapSetPos(&lv->mp, CX, CY + 1, joins);
    if (open & 4) lv_mapSetPos(&lv->mp, CX - 1, CY, joins);
    if (open & 8) lv_mapSetPos(&lv->mp, CX + 1, CY, joins);
}

int run_lv_crater_pieces_match_game(void) {
    static const BYTE joins[] = { CRATER, MINE_CRATER, RIVER, DEEP_SEA, BOAT };
    static const BYTE centres[] = { CRATER, MINE_CRATER };
    LogViewerState *lv = lv_decoderCreate(false);

    UT_ASSERT_MSG(lv != NULL, "decoder failed to create");
    lv_screenSetSizeX(16);
    lv_screenSetSizeY(16);
    lv_screenDestroy();
    lv_screenSetup();

    for (size_t c = 0; c < sizeof(centres) / sizeof(centres[0]); c++) {
        for (size_t j = 0; j < sizeof(joins) / sizeof(joins[0]); j++) {
            for (int open = 0; open < 16; open++) {
                BYTE got;

                layOut(lv, centres[c], open, joins[j]);
                got = lv_screenCalcSquare(CX, CY, 0, 0);
                if (got != kPieceFor[open]) {
                    lv_decoderDestroy(lv);
                    UT_FAIL("crater %u, open sides %d holding %u: the Log "
                            "Viewer drew tile %u, the game draws %u",
                            (unsigned) centres[c], open, (unsigned) joins[j],
                            (unsigned) got, (unsigned) kPieceFor[open]);
                }
            }
        }
    }

    /* Four terrains that close a side, one on each side. */
    layOut(lv, CRATER, 0, GRASS);
    lv_mapSetPos(&lv->mp, CX, CY - 1, ROAD);
    lv_mapSetPos(&lv->mp, CX, CY + 1, FOREST);
    lv_mapSetPos(&lv->mp, CX - 1, CY, BUILDING);
    lv_mapSetPos(&lv->mp, CX + 1, CY, SWAMP);
    if (lv_screenCalcSquare(CX, CY, 0, 0) != CRATER) {
        lv_decoderDestroy(lv);
        UT_FAIL("a crater closed in by road, forest, building and swamp was "
                "not drawn as the plain crater");
    }

    lv_decoderDestroy(lv);
    return 0;
}
