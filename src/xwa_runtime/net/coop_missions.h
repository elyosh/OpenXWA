#ifndef XWA_RUNTIME_NET_COOP_MISSIONS_H
#define XWA_RUNTIME_NET_COOP_MISSIONS_H

/* Tour of Duty missions in a multiplayer session. The original game only
 * offers them in single player.
 *
 * Most of these missions have one player group. OpenXWA then adds a copy of
 * that group for each other player. A player who gets such a copy is called an
 * added player. A copy that no player takes never appears. */

#include <stddef.h>
#include <stdint.h>

struct ObjectRecord;
struct XwaFlightGroup;

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 if the setup screen offers this tour mission. In a session, the
 * host can choose any mission, because the players don't have the same
 * progress. */
int XwaCoop_IsMissionAvailable(int missionIdx);
/* Returns 1 if a session must not offer this mission. The Death Star tunnel of
 * 1B7M4 is built around the craft of a single player. `fileName` is in lower
 * case. */
int XwaCoop_IsMissionHidden(const char* fileName);
/* Returns 1 if the current mission is a tour mission in a session. */
int XwaCoop_IsTourSession(void);
/* Returns 1 if the setup screen lists the slots on the left and shows the
 * mission description on the right. */
int XwaCoop_UsesMeleeLayout(void);
/* Call this before the setup screen loads a tour mission in a session. The
 * pilot's last tour mission may be missing from the list, for example with
 * another mod. The first mission of the list is used then. */
void XwaCoop_CheckTourMission(void);
/* Call this on a client after the host's choice of another mission. The host
 * sends the slots, but not their names and the craft and weapons that the
 * mission allows. This reads them from the mission. */
void XwaCoop_LoadSlotOptions(void);
/* Returns 1 if this player has the first slot that is in use. Some missions
 * put the player in the turret while the autopilot flies, and only this player
 * gets that. */
int XwaCoop_IsFirstPlayer(int playerIdx);
/* Returns 1 if the setup screen offers a gunner's seat in this craft. The ship
 * list decides. The original list marks no craft, so tour missions also offer
 * the seat in the craft that have a turret in the original game. */
int XwaCoop_HasGunnerSeat(int craftType);
/* Shows the game's word for "Gunner" at the cursor. Nothing else in the setup
 * screen tells what an empty gunner's seat is for. */
void XwaCoop_ShowGunnerLabel(void);
/* Returns 1 if a slot of a tour mission has a gunner but no pilot. The game
 * creates no craft for such a slot. */
int XwaCoop_IsPilotMissing(void);
/* Returns 1 if the setup screen lets players change "Number of Waves" in this
 * tour mission. In a mission with added players, this is the number of craft of
 * each player. */
int XwaCoop_CanChooseCraftCount(void);

/* Adds the groups of the added players to a list of flight groups that has room
 * for `capacity` groups, and returns the new number of groups. Nothing is added
 * outside of a session, or when the mission already has several player
 * groups. */
int XwaCoop_AddPlayers(struct XwaFlightGroup* groups, size_t stride, int count, int capacity);
/* Does the same for the mission that was loaded for the flight. Call this at
 * every mission load, because it also forgets the groups added to the previous
 * mission. It must run after the mod's flight-group values have been read, so
 * that the copies get them too. */
void XwaCoop_AddFlightPlayers(void);
/* Returns 1 if this flight group is the group of an added player. */
int XwaCoop_IsAddedPlayer(int flightGroupIdx);
/* Returns the mission's own player group for the group of an added player, and
 * any other group unchanged. Mods set some values by flight group, and an added
 * player uses those of the mission's player group. */
int XwaCoop_SourceFlightGroup(int flightGroupIdx);
/* Returns 1 if the target of an AI order matches this object.
 *
 * Many orders name player 1's flight group. An added player has another group,
 * so the enemies would ignore them. This counts their craft as one more craft
 * of player 1's group. */
int XwaCoop_ObjectMatchesOrder(uint16_t objectIdx, uint16_t targetType, uint16_t target);
/* Does the same for the AI's current order. An order to board player 1 is only
 * about player 1's craft, so the added players don't count there. */
int XwaCoop_ObjectMatchesCurrentOrder(uint16_t objectIdx, uint16_t targetType, uint16_t target);
/* Returns 1 if the target of an AI order matches this flight group. */
uint16_t XwaCoop_GroupMatchesOrder(uint16_t flightGroupIdx, uint16_t targetType, uint16_t target);
/* The mission's triggers and goals name player 1's flight group. They wait for
 * its jump to another region, for example. Any player can do that, so these
 * two functions make the added players count for that group.
 *
 * Returns 1 if the condition also counts this added player's group. `condition`
 * is the condition of the trigger, and `variableType` and `variable` are its
 * target. */
int XwaCoop_GroupCountsForCondition(int flightGroupIdx, int condition, int variableType, int variable);
/* Returns 1 if this is the craft of an added player and the trigger's target is
 * player 1's group. The conditions about regions and distances use this. */
int XwaCoop_ObjectMatchesCondition(uint16_t objectIdx, int variableType, int variable);
/* Returns 1 if the mission must not count the destruction of this craft. With
 * added players, a goal can't fail because a player's craft is destroyed. The
 * other players continue the mission. */
int XwaCoop_IgnoresLoss(int objIdx, int flightGroupIdx);
/* Returns 1 if this is a player's flight group in a mission with added players.
 * These missions count the craft of each player here, instead of using the
 * waves of the flight group. More waves would raise the number of craft that
 * the mission's goals expect, and the AI craft of player 1's group would come
 * back too. */
int XwaCoop_CountsCraft(int flightGroupIdx);
/* Gives each player the number of extra craft from the setup screen. Call this
 * after the first craft have been created. The number is stored in the
 * wavesRemaining of the flight group, which is part of the saved world. */
void XwaCoop_SetExtraCraft(void);
/* Takes the extra craft away from a player whose flight ends without the loss
 * of the craft. */
void XwaCoop_ClearExtraCraft(int flightGroupIdx);
/* Creates the player's next craft if the current one is gone and some are
 * left. */
void XwaCoop_ReplaceCraft(int flightGroupIdx);
/* Returns 1 if the AI flies this craft in the flight group of a player whose
 * craft are counted here. The player doesn't get it as the next craft. */
int XwaCoop_IsAiCraftOfPlayer(const struct ObjectRecord* object);
/* Changes the start point of the player's craft that is about to be created. At
 * the start of the mission, an added player starts near player 1. Later, a new
 * craft appears behind another player, first in the region where the craft was
 * lost. When nobody else flies, it appears in that region at the start point of
 * the mission or where jumps arrive. */
void XwaCoop_PlaceCraft(int missionRunning);
/* Ends the flight of the craft that this player has landed on a mothership, as
 * X-Wing vs. TIE Fighter does. The player gets the next craft of the flight
 * group. Without one, and always in a mission with added players, the player
 * watches the others. Returns 0 outside of a session, where the player enters
 * the hangar. */
int XwaCoop_LandPlayer(int playerIdx, int mothershipObjIdx);
/* A gunner jumps to another region with the pilot. The original ends the
 * gunner's flight there and removes the craft that the pilot flies.
 *
 * Returns the pilot of a gunner who is jumping to another region, else -1. */
int XwaCoop_JumpPilot(int playerIdx);
/* Returns the gunner who jumps to another region with this pilot, or -1. */
int XwaCoop_JumpGunner(int pilotIdx);
/* Call this when the autopilot starts a jump. It starts the gunner's. */
void XwaCoop_StartGunnerJump(int pilotIdx);
/* Call this after the pilot's update, at the end of the jump. It puts the
 * gunner in the craft that has arrived in the other region. */
void XwaCoop_MoveGunnerToPilot(int gunnerIdx, int pilotIdx);
/* All craft that jump to a region arrive at the same point. This moves the
 * craft to the side by its player's number, so that players who jump together
 * don't collide. */
void XwaCoop_SpreadArrival(int playerIdx, int objIdx);
/* In a session, returns the point that the Death Star's superlaser beam starts
 * from, before its own offset. The original uses the local player's camera,
 * and all computers need the same point. */
void XwaCoop_SuperlaserOrigin(int region, int* x, int* y, int* z);
/* Moves the view of a player whose flight has ended to the next region that
 * has craft. */
void XwaCoop_WatchNextRegion(int playerIdx);

#ifdef __cplusplus
}
#endif

#endif
