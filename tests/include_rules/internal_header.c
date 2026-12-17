/*
 * Includes a sim-internal header by bare name. Three targets build this one
 * file, each under an include profile that must not resolve it:
 *
 *   internal_hidden_from_gui            the gui profile, which sees
 *                                       src/bolo/public/ alone
 *   internal_hidden_from_runtime_only   the runtime_only profile, which
 *                                       sees src/bolo/public/ alone
 *   internal_hidden_from_scenario_host  the scenario_host profile, which
 *                                       sees public/ and scenario_api/
 *
 * The targets are EXCLUDE_FROM_ALL and are expected to fail. The CTest
 * entries that build them pass only when the compiler reports that tank.h
 * was not found.
 *
 * The header has to be one that compiles with public/ and internal/ alone.
 * One that includes a scenario_api/ header would still fail to build after
 * internal/ was added to a profile.
 */

#include "tank.h"

int internal_header_visible(void);

int internal_header_visible(void) {
    return 1;
}
