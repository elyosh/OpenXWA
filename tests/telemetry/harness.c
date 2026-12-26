#include "xwa_runtime/telemetry/telemetry.h"
#include "xwa/assets/model_def.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa_runtime/models/stats_profiles.h"
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>

static int fail_send;
static ssize_t harness_sendto(int fd, const void* data, size_t size, int flags,
							  const struct sockaddr* address, socklen_t address_size) {
	if (fail_send) {
		errno = EIO;
		return -1;
	}
	return sendto(fd, data, size, flags, address, address_size);
}

/* Include the implementation to check state resets and inject send failures. */
#define sendto harness_sendto
#include "xwa_runtime/telemetry/telemetry.c"
#undef sendto

PlayerData g_players[XWA_PLAYER_COUNT];
int g_localPlayer;
ObjectRecord objects[2], *g_objectTable = objects;
uint32_t g_objectTableSlotCount = 2;
MobileObject mobiles[2];
CraftData crafts[2];
ModelDef g_modelDefs[XWA_MODEL_DEF_COUNT];
XwaMissionFlightGroup g_missionFlightGroups[MISSION_FLIGHT_GROUP_SLOTS];
XwaMissionHeader g_missionHeader;
int g_inHangarReady;
static uint64_t clock_us;
uint64_t XwaTime_GetElapsedUs(void) { return clock_us; }
int32_t XwaStatsProfiles_Value(unsigned int idx, XwaStatsField field, int32_t stock) {
    (void)idx; (void)field; return stock;
}
int main(int argc, char **argv) {
    (void)argv;
    XwaTelemetryOptions o = {1, 0, 1, 20777, "127.0.0.1"};
    if (argc > 1) o.continuous = 1;
    if (argc > 2) o.json = 0;
    for (int i = 0; i < 2; ++i) {
        objects[i].mobj = &mobiles[i];
        objects[i].flightGroupIdx = i;
        objects[i].objectSignature = i + 1;
        mobiles[i].pCraft = &crafts[i];
        crafts[i].hullMax = 100;
        crafts[i].workingSubsystems = 1;
        crafts[i].cargoIndex = 255;
    }
    strcpy(g_missionFlightGroups[0].fg.name, "Rogue \"One\"");
    strcpy(g_missionFlightGroups[1].fg.name, "Target");
    g_modelDefs[0].longName = "X-Wing";
    g_modelDefs[0].shortName = "X";
    g_modelDefs[0].shieldStrength = 100;
    g_modelDefs[0].systemStrength = 100;
    g_players[0].objectIndex = 0;
    g_players[0].currentTargetObjectIdx = 1;
    crafts[0].laserShotsFiredCount = 7;
    crafts[0].ionShotsFiredCount = 3;
    crafts[0].warheadsFiredCount = 2;
    XwaTelemetry_Configure(&o);
    XwaTelemetry_Tick();
    assert(!laser_until && !warhead_until);
    clock_us = 600000;
    XwaTelemetry_Tick();
    crafts[0].laserShotsFiredCount++;
    crafts[0].warheadsFiredCount++;
    crafts[1].hullDamage = 30;
    g_players[0].hyperspacePhase = PLAYER_HYPERSPACE_OUTBOUND;
    clock_us = 610000;
    XwaTelemetry_Tick();
    clock_us = 700000;
    XwaTelemetry_Tick();
    clock_us = 820000;
    XwaTelemetry_Tick();
    g_players[0].currentTargetObjectIdx = 65535;
    g_players[0].hyperspacePhase = PLAYER_HYPERSPACE_REGION_TRANSFER;
    clock_us = 900000;
    XwaTelemetry_Tick();
    clock_us = 1200000;
    XwaTelemetry_Tick();
    g_players[0].currentTargetObjectIdx = 1;
    clock_us = 1300000;
    XwaTelemetry_Tick();
    g_inHangarReady = 1;
    g_objectTable = NULL;
    g_localPlayer = -1;
    clock_us = 1600000;
    XwaTelemetry_TickHangar();
    clock_us = 1900000;
    XwaTelemetry_TickHangar();
    g_objectTable = objects;
    g_localPlayer = 0;
    g_inHangarReady = 0;
    o.continuous = 1;
    XwaTelemetry_Configure(&o);
    assert(player_slot == -1 && target_slot == -1 && !player_signature && !target_signature);
    assert(!last_lasers && !last_ions && !last_warheads && !laser_until && !warhead_until);
    fail_send = 1;
    clock_us = 2000000;
    XwaTelemetry_Tick();
    assert(!laser_until && !warhead_until);
    clock_us = 2001000;
    XwaTelemetry_Tick();
    clock_us = 6999000;
    XwaTelemetry_Tick();
    clock_us = 7000000;
    XwaTelemetry_Tick();
    XwaTelemetry_Configure(&o);
    clock_us = 7001000;
    XwaTelemetry_Tick();
    fail_send = 0;
    clock_us = 7100000;
    XwaTelemetry_Tick();
    objects[0].objectSignature++;
    clock_us = 7200000;
    XwaTelemetry_Tick();
    assert(!laser_until && !warhead_until);
    crafts[1].laserShotsFiredCount = 12;
    crafts[1].ionShotsFiredCount = 4;
    crafts[1].warheadsFiredCount = 3;
    g_players[0].objectIndex = 1;
    clock_us = 7300000;
    XwaTelemetry_Tick();
    assert(!laser_until && !warhead_until);
    XwaTelemetry_Shutdown();
    XwaTelemetry_Shutdown();
    return 0;
}
