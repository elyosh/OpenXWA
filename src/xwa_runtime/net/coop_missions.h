#ifndef XWA_RUNTIME_NET_COOP_MISSIONS_H
#define XWA_RUNTIME_NET_COOP_MISSIONS_H

/* Tour of Duty missions in a multiplayer session. The original game only
 * offers them in single player. */

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 if the setup screen offers this tour mission. In a session, the
 * host can choose any mission, because the players don't have the same
 * progress. */
int XwaCoop_IsMissionAvailable(int missionIdx);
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

#ifdef __cplusplus
}
#endif

#endif
