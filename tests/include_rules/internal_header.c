/*
 * Includes a sim-internal header by bare name. Two targets build this one
 * file, each under an include profile that must not resolve it:
 *
 *   internal_hidden_from_gui            the gui profile, which sees
 *                                       src/bolo/public/ alone
 *   internal_hidden_from_scenario_host  the scenario_host profile, which
 *                                       sees public/ and scenario_api/
 *
 * Both targets are EXCLUDE_FROM_ALL and are expected to fail. The CTest
 * entries that build them are marked WILL_FAIL, so this file compiling
 * successfully is the failure: it means a profile has been widened to
 * put src/bolo/internal/ on its include path.
 */

#include "game_sim.h"

int internal_header_visible(void);

int internal_header_visible(void) {
    return (int)sizeof(struct GameSim);
}
