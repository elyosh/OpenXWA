#include "xwa_runtime/telemetry/telemetry.h"

#include "xwa/assets/model_def.h"
#include "xwa/flight/hangar.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/timing/host_clock.h"
#include "cJSON.h"

#include <math.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET TelemetrySocket;
#define INVALID_TELEMETRY_SOCKET INVALID_SOCKET
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int TelemetrySocket;
#define INVALID_TELEMETRY_SOCKET (-1)
#define close_socket close
#endif

/* JSON keys are literal dotted names, as expected by XWAU consumers. */
typedef struct Field {
	const char* json;
	const char* simple;
	unsigned persist;
} Field;

enum FieldId {
	SHIP, CRAFT, SHORT_CRAFT, SPEED, THROTTLE, LASERS, SHIELDS, BEAM,
	SFOILS, DIRECTION, FRONT, BACK, HULL, BEAM_ACTIVE, TRACTOR, JAM,
	ACTIVE, LASER_FIRED, WARHEAD_FIRED, TARGET_NAME, IFF, TARGET_SHIELDS,
	TARGET_HULL, TARGET_SYS, DIST, CARGO, HANGAR, LOCATION, FIELD_COUNT
};

static const Field fields[FIELD_COUNT] = {
	{"XWA.player.shipname", "player|name", 500},
	{"XWA.player.crafttypename", "player|crafttypename", 500},
	{"XWA.player.shortcrafttypename", "player|shortcrafttypename", 500},
	{"XWA.player.speed", "player|speed", 200},
	{"XWA.player.throttle", "player|throttle", 200},
	{"XWA.player.ELSlasers", "player|elslasers", 200},
	{"XWA.player.ELSshields", "player|elsshields", 200},
	{"XWA.player.ELSbeam", "player|elsbeam", 200},
	{"XWA.player.s-foils", "player|sfoils", 200},
	{"XWA.player.shielddirection", "player|shielddirection", 200},
	{"XWA.player.shieldfront", "player|shieldfront", 200},
	{"XWA.player.shieldback", "player|shieldback", 200},
	{"XWA.player.hull", "player|hull", 200},
	{"XWA.player.beamactive", "player|beamactive", 200},
	{"XWA.player.undertractorbeam", "player|undertractorbeam", 200},
	{"XWA.player.underjammingbeam", "player|underjammingbeam", 200},
	{"XWA.player.activeweapon", "player|activeweapon", 200},
	{"XWA.player.laserfired", "player|laserfired", 200},
	{"XWA.player.warheadfired", "player|warheadfired", 200},
	{"XWA.target.name", "target|name", 200},
	{"XWA.target.IFF", "target|IFF", 200},
	{"XWA.target.shields", "target|shields", 200},
	{"XWA.target.hull", "target|hull", 200},
	{"XWA.target.sys", "target|sys", 200},
	{"XWA.target.dist", "target|dist", 200},
	{"XWA.target.cargo", "target|cargo", 200},
	{"XWA.status.hangar", "status|hangar", 200},
	{"XWA.status.location", "status|location", 200}
};

typedef struct CachedField {
	char value[256];
	uint64_t changed;
	int valid;
} CachedField;

static XwaTelemetryOptions options;
static CachedField cache[FIELD_COUNT];
static TelemetrySocket sock = INVALID_TELEMETRY_SOCKET;
static struct sockaddr_in destination;
#ifdef _WIN32
static int winsock_started;
#endif
static int open_failed;
static int player_slot = -1;
static unsigned player_signature;
static uint16_t last_lasers, last_ions;
static uint8_t last_warheads;
static uint64_t laser_until, warhead_until;
static int target_slot = -1;
static unsigned target_signature;
static uint64_t last_send_warning;
static int send_warning_logged;

void XwaTelemetry_Shutdown(void) {
	if (sock != INVALID_TELEMETRY_SOCKET) {
		close_socket(sock);
		sock = INVALID_TELEMETRY_SOCKET;
	}
#ifdef _WIN32
	if (winsock_started) {
		WSACleanup();
		winsock_started = 0;
	}
#endif
}

void XwaTelemetry_Configure(const XwaTelemetryOptions* in) {
	XwaTelemetry_Shutdown();
	memset(&options, 0, sizeof options);
	if (in) options = *in;
	memset(cache, 0, sizeof cache);
	open_failed = 0;
	player_slot = target_slot = -1;
	player_signature = target_signature = 0;
	last_lasers = last_ions = 0;
	last_warheads = 0;
	laser_until = warhead_until = 0;
	last_send_warning = 0;
	send_warning_logged = 0;
	memset(&destination, 0, sizeof destination);
}

static int open_socket(void) {
	if (sock != INVALID_TELEMETRY_SOCKET) return 1;
	if (open_failed) return 0;
	open_failed = 1;
	if (options.port < 1 || options.port > 65535) {
		fprintf(stderr, "Telemetry: invalid UDP port\n");
		return 0;
	}
#ifdef _WIN32
	{
		WSADATA data;
		if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
			fprintf(stderr, "Telemetry: Winsock initialization failed\n");
			return 0;
		}
		winsock_started = 1;
	}
#endif
	memset(&destination, 0, sizeof destination);
	destination.sin_family = AF_INET;
	destination.sin_port = htons((uint16_t)options.port);
	if (inet_pton(AF_INET, options.server, &destination.sin_addr) != 1) {
		fprintf(stderr, "Telemetry: server must be an IPv4 address\n");
		XwaTelemetry_Shutdown();
		return 0;
	}
	sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (sock == INVALID_TELEMETRY_SOCKET) {
		fprintf(stderr, "Telemetry: UDP socket creation failed\n");
		XwaTelemetry_Shutdown();
		return 0;
	}
	open_failed = 0;
	return 1;
}

/* A change remains eligible for transmission for the reference's interval.
   The same cache is used in both formats; strings are escaped by cJSON. */
static void put(cJSON* json, char* simple, size_t capacity, size_t* used,
				enum FieldId id, const char* value, uint64_t now) {
	CachedField* c = &cache[id];
	if (!value) return;
	if (!c->valid || strcmp(c->value, value) != 0) {
		snprintf(c->value, sizeof c->value, "%s", value);
		c->changed = now;
		c->valid = 1;
	}
	if (!options.continuous && now - c->changed >= fields[id].persist) return;
	if (options.json) {
		cJSON_AddStringToObject(json, fields[id].json, c->value);
	} else if (*used < capacity) {
		int n = snprintf(simple + *used, capacity - *used, "%s:%s\n", fields[id].simple, c->value);
		if (n > 0 && (size_t)n < capacity - *used) *used += (size_t)n;
		else *used = capacity;
	}
}

static void number(cJSON* json, char* simple, size_t cap, size_t* used,
				   enum FieldId id, int value, uint64_t now) {
	char text[32];
	snprintf(text, sizeof text, "%d", value);
	put(json, simple, cap, used, id, text, now);
}

static void send_message(const char* message, size_t length, uint64_t now) {
	if (sendto(sock, message, (int)length, 0, (const struct sockaddr*)&destination, sizeof destination) < 0) {
		if (!send_warning_logged || now - last_send_warning >= 5000) {
#ifdef _WIN32
			int error = WSAGetLastError();
#else
			int error = errno;
#endif
			fprintf(stderr, "Telemetry warning: UDP send failed (error %d)\n", error);
			last_send_warning = now;
			send_warning_logged = 1;
		}
	}
}

static ObjectRecord* object_at(int index) {
	if (!g_objectTable || index < 0 || (uint32_t)index >= g_objectTableSlotCount) return NULL;
	return g_objectTable[index].mobj ? &g_objectTable[index] : NULL;
}

static CraftData* craft_of(ObjectRecord* obj) {
	return obj && obj->mobj ? obj->mobj->pCraft : NULL;
}

static int percent(double value, double maximum) {
	if (maximum <= 0) return 0;
	double p = 100.0 * value / maximum;
	return p <= 0 ? 0 : p >= 100 ? 100 : (int)p;
}

static const char* group_name(const ObjectRecord* obj) {
	if (obj->flightGroupIdx >= MISSION_FLIGHT_GROUP_SLOTS) return NULL;
	return g_missionFlightGroups[obj->flightGroupIdx].fg.name;
}

static int display_name(char* out, size_t size, const ObjectRecord* obj, const CraftData* craft) {
	const char* name = group_name(obj);
	if (!name) return 0;
	const XwaFlightGroup* group = &g_missionFlightGroups[obj->flightGroupIdx].fg;
	int number = craft->craftIndexInGroup;
	if (group->disableWaveNumbering == 1 ||
		(!group->globalUnit && group->numberOfCraft == 1 && !group->numberOfWaves))
		number = 0;
	if (number > 0) snprintf(out, size, "%.*s %d", (int)sizeof group->name, name, number);
	else snprintf(out, size, "%.*s", (int)sizeof group->name, name);
	return 1;
}

static void telemetry_tick(int hangar_only) {
	char simple[8192] = {0};
	char ship_name[40], target_name[40], cargo_name[65];
	size_t used = 0;
	uint64_t now = XwaTime_GetElapsedUs() / 1000u;
	cJSON* json;
	PlayerData* player;
	ObjectRecord *obj, *target;
	CraftData *craft, *tc;
	ModelDef *model, *tm;
	if (!options.enabled || !open_socket()) return;
	if (!hangar_only && (g_localPlayer < 0 || g_localPlayer >= XWA_PLAYER_COUNT)) return;
	json = options.json ? cJSON_CreateObject() : NULL;
	if (options.json && !json) return;
#define STR(id, value) put(json, simple, sizeof simple, &used, id, value, now)
#define NUM(id, value) number(json, simple, sizeof simple, &used, id, (int)(value), now)
	if (hangar_only) goto status;
	player = &g_players[g_localPlayer];
	obj = object_at(player->objectIndex);
	craft = craft_of(obj);
	if (obj && craft && craft->modelDefIndex < XWA_MODEL_DEF_COUNT) {
		model = &g_modelDefs[craft->modelDefIndex];
		if (player_slot != player->objectIndex || player_signature != obj->objectSignature) {
			player_slot = player->objectIndex;
			player_signature = obj->objectSignature;
			last_lasers = craft->laserShotsFiredCount;
			last_ions = craft->ionShotsFiredCount;
			last_warheads = craft->warheadsFiredCount;
			laser_until = warhead_until = 0;
			memset(cache, 0, sizeof(CachedField) * TARGET_NAME);
		}
		if (craft->laserShotsFiredCount != last_lasers || craft->ionShotsFiredCount != last_ions)
			laser_until = now + 200;
		if (craft->warheadsFiredCount != last_warheads) warhead_until = now + 200;
		last_lasers = craft->laserShotsFiredCount;
		last_ions = craft->ionShotsFiredCount;
		last_warheads = craft->warheadsFiredCount;
		if (display_name(ship_name, sizeof ship_name, obj, craft)) STR(SHIP, ship_name);
		STR(CRAFT, model->longName);
		STR(SHORT_CRAFT, model->shortName);
		NUM(SPEED, ((uint32_t)obj->mobj->speed * 0x71c7u + 0x8000u) >> 16);
		NUM(THROTTLE, (int)(100.0 * craft->throttleSpeed / 65535.0));
		NUM(LASERS, craft->laserRedirect);
		NUM(SHIELDS, craft->shieldRedirect);
		NUM(BEAM, craft->beamLevel);
		NUM(SFOILS, craft->sFoilState);
		NUM(DIRECTION, craft->shieldDistribMode);
		/* Shield banks can each hold the full combined nominal capacity. */
		if (model->shieldStrength > 0) {
			double capacity = 2.0 * XwaStatsProfiles_Value((unsigned)player->objectIndex, XWA_STATS_SHIELDS, model->shieldStrength);
			NUM(FRONT, percent(craft->shieldFront, capacity));
			NUM(BACK, percent(craft->shieldRear, capacity));
		}
		NUM(HULL, percent((double)craft->hullMax - craft->hullDamage, craft->hullMax));
		NUM(BEAM_ACTIVE, craft->beamActive);
		NUM(TRACTOR, craft->beamEffectAccum[1] != 0);
		NUM(JAM, craft->beamEffectAccum[2] != 0);
		if (player->selectedWeaponMode == 1 && craft->warheadLauncherCount)
			STR(ACTIVE, player->selectedWarhead ? "secwarheads" : "warheads");
		else if (player->selectedWeaponMode == 0 && craft->cannonClassCount) {
			int group = player->selectedWarhead;
			STR(ACTIVE, group < 3 && model->laserGroupWeaponKind[group] == 2 ? "ions" : "lasers");
		} else STR(ACTIVE, "none");
		if (now < laser_until) cache[LASER_FIRED].changed = now;
		if (now < warhead_until) cache[WARHEAD_FIRED].changed = now;
		NUM(LASER_FIRED, now < laser_until);
		NUM(WARHEAD_FIRED, now < warhead_until);
	} else {
		player_slot = -1;
	}
	target = object_at(player->currentTargetObjectIdx);
	tc = craft_of(target);
	if (target && tc && tc->modelDefIndex < XWA_MODEL_DEF_COUNT) {
		tm = &g_modelDefs[tc->modelDefIndex];
		if (target_slot != player->currentTargetObjectIdx || target_signature != target->objectSignature) {
			target_slot = player->currentTargetObjectIdx;
			target_signature = target->objectSignature;
			memset(&cache[TARGET_NAME], 0, sizeof(CachedField) * (CARGO - TARGET_NAME + 1));
		}
		if (display_name(target_name, sizeof target_name, target, tc)) STR(TARGET_NAME, target_name);
		NUM(IFF, target->mobj->iff);
		{
			double strength = XwaStatsProfiles_Value((unsigned)target_slot, XWA_STATS_SHIELDS, tm->shieldStrength);
			NUM(TARGET_SHIELDS, percent((double)tc->shieldFront + tc->shieldRear, 2.0 * strength));
		}
		NUM(TARGET_HULL, percent((double)tc->hullMax - tc->hullDamage, tc->hullMax));
		{
			int strength = XwaStatsProfiles_Value((unsigned)target_slot, XWA_STATS_SYSTEM_STRENGTH, tm->systemStrength);
			int sys = tc->workingSubsystems ? percent((double)strength - tc->subsystemDamage, strength) : 0;
			if (sys > 25 && tc->weaponFireInhibitTimer) sys = 25;
			NUM(TARGET_SYS, sys);
		}
		if (obj) {
			double dx = (double)target->world_x - obj->world_x;
			double dy = (double)target->world_y - obj->world_y;
			double dz = (double)target->world_z - obj->world_z;
			/* XWA world units to kilometres (the HUD uses 161/65536 per unit, then /100). */
			char distance[32];
			snprintf(distance, sizeof distance, "%.6f", sqrt(dx*dx + dy*dy + dz*dz) * (161.0 / 6553600.0));
			STR(DIST, distance);
		}
		if (tc->cargoIndex < 16) {
			snprintf(cargo_name, sizeof cargo_name, "%.*s",
					 (int)sizeof g_missionHeader.body.globalCargos[0].name,
					 g_missionHeader.body.globalCargos[tc->cargoIndex].name);
			STR(CARGO, cargo_name);
		}
		else if (tc->cargoIndex == 255 && tc->specialCargoName[0]) {
			snprintf(cargo_name, sizeof cargo_name, "%.*s", (int)sizeof tc->specialCargoName, tc->specialCargoName);
			STR(CARGO, cargo_name);
		}
		else STR(CARGO, "");
	} else if (target_slot != -1) {
		/* Send the cleared target once, then leave the cache idle until reacquisition. */
		memset(&cache[TARGET_NAME], 0, sizeof(CachedField) * (CARGO - TARGET_NAME + 1));
		STR(TARGET_NAME, "");
		NUM(IFF, -1);
		NUM(TARGET_SHIELDS, -1);
		NUM(TARGET_HULL, -1);
		NUM(TARGET_SYS, -1);
		NUM(DIST, -1);
		STR(CARGO, "");
		target_slot = -1;
		target_signature = 0;
	}
status:
	NUM(HANGAR, g_inHangarReady != 0);
	if (!hangar_only) switch (player->hyperspacePhase) {
	case PLAYER_HYPERSPACE_OUTBOUND: STR(LOCATION, "hyperentry"); break;
	case PLAYER_HYPERSPACE_INBOUND: STR(LOCATION, "hyperexit"); break;
	case PLAYER_HYPERSPACE_REGION_TRANSFER: STR(LOCATION, "hyperspace"); break;
	case PLAYER_HYPERSPACE_PHASE_NONE: STR(LOCATION, "space"); break;
	default: break;
	}
#undef STR
#undef NUM
	if (options.json) {
		if (cJSON_GetArraySize(json) > 0) {
			char* message = cJSON_PrintUnformatted(json);
			if (message) {
				send_message(message, strlen(message), now);
				cJSON_free(message);
			}
		}
		cJSON_Delete(json);
	} else if (used && used < sizeof simple) {
		send_message(simple, used, now);
	}
}

void XwaTelemetry_Tick(void) { telemetry_tick(0); }
void XwaTelemetry_TickHangar(void) { telemetry_tick(1); }
