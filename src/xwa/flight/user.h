#ifndef XWA_FLIGHT_USER_H
#define XWA_FLIGHT_USER_H

#include "xwa/assets/object_type.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/object/object.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern int g_filmFeatureEnabled;
extern const uint16_t g_planReportMessageIdByPlanId[PAI_PLAN_REPORT_MESSAGE_COUNT];
extern uint16_t g_targetAngleScore;

void Flight_UpdateEntity(unsigned int playerIdx);
void Flight_ProcessPlayerActions(unsigned int playerIdx);
void Player_CycleGunnerSeat(int playerIdx, void* forcePilotFlag);
int16_t Player_FindNearestObjective(int goalCondType, int playerIdx);
void Player_TransferShieldBankEnergy(uint16_t dstBank, uint16_t srcBank, int playerIdx);
void Player_UpdateHudViewForCameraFocus(int playerIdx);
uint16_t Player_PickTargetInSight(int playerIdx);
uint16_t Player_CycleTargetAnyIFF(uint16_t startObjIdx, int direction, int playerIdx);
uint16_t Player_CycleTarget(uint16_t startObjIdx, int direction, int playerIdx, int iffCategory,
							char modeFlags);
int16_t Targeting_ScoreCandidate(uint16_t candidateObjIdx, int16_t mode, int playerIdx,
								 uint16_t subSystemIdx);
void Targeting_DrawSceneObjectBoxes(void);
void Targeting_DrawObjectBox(uint16_t objectIdx, uint16_t componentIdx, uint8_t colorIndex);
int Targeting_GetObjectBoxExtent(int objectIdx);
void Player_SetTarget(uint16_t newTargetObjIdx, unsigned int playerIdx);
unsigned int Object_DirectionAndDistanceToMeshCenter(uint16_t fromObjIdx, uint16_t targetObjIdx,
													 unsigned int meshIdx);
void USER_calcdeltapitch(int16_t pitchQ16, int16_t negYawQ16, uint16_t shipObjIdx);
void Flight_ApplyGraphicsDetailPreset(uint16_t graphicsDetailPreset);
int8_t Player_CanRadioCommandCraft(unsigned int targetObjIdx, int playerIdx);
void Player_IssueAiWingmanTargetOrder(uint16_t targetObjIdx, int wingmanObjIdx, int16_t hudMessageId,
									  uint16_t voiceVariant, int playerIdx);
int16_t Player_FindAttackerOfTarget(uint16_t targetObjIdx, int16_t playerObjIdx);
void Player_StartPostDestructionState(unsigned int playerIdx, unsigned int killerObjIdx, int killerPlayerIdx);
int Player_AppendKillMessageActorName(unsigned int msgSlot, char* nameBuffer, int objIdx);
int ObjectType_GetWarheadKindIndex(uint16_t objectType);
int Craft_IsSelectableDamageComponentMesh(ObjectTypeId objectType, int meshIndex);
int Object_IsHostileToTeam(uint16_t objectIdx, int teamIdx);
int Team_IsHostileToTeam(int otherTeamIdx, int teamIdx);
int Object_IsFriendlyToTeam(uint16_t objectIdx, int teamIdx);
int Team_IsFriendlyToTeam(int otherTeamIdx, int teamIdx);
char Object_HasActiveDecoyBeam(uint16_t objIdx);
void Player_ComputePolarToObjectRef(int playerIdx, unsigned int objectRef);
void Player_EndFlightParticipation(int playerIdx);
void Player_EmitRemotePlayerDepartedMessages(unsigned int playerIdx);
void Player_ValidateCurrentTargets(int playerIdx);
void Player_ValidateAllCurrentTargets(void);
int Player_HasAvailableOwnedCraft(int playerIdx);
void Player_UpdateParticipationState(void);
int Player_FindNearestEnemyFighter(int playerIdx, int excludeObjIdx);
void Player_HandleDockBoardCommand(unsigned int playerIdx);
void Player_HandlePickupCommand(unsigned int playerIdx);
void Player_ReleaseCarriedObject(unsigned int playerIdx);
void Player_AutoGunnerToggle(unsigned int playerIdx);
int Player_HandleCraftDestruction(unsigned int playerIdx);
void Player_HandleReportInCommand(int playerIdx, int targetObjIdx);
void Player_HandleEvadeCommand(int playerIdx, int targetObjIdx);
void Player_HandleCoverMeCommand(int playerIdx, int targetObjIdx);
void Player_HandleResupplyCommand(int playerIdx, int targetObjIdx);
void Player_HandleHyperspaceCommand(struct CraftData* craft, unsigned int playerIdx, char hyperMode);
int Player_FindLinkedGunnerForFlightGroup(int playerIdx);
int Flight_ApplyConfigToRuntime(GameConfig* oldConfig, GameConfig* newConfig);
void Player_StepExtView(int playerIdx);
char Mission_ShouldApplyEndMissionPenalty(unsigned int playerIdx);
int Pause_ProcessInput(void);
uint16_t FilmOverlay_FindNextSelectableObject(uint16_t currentObjIdx, int16_t step, int unusedPlayerIdx,
											  int excludedObjIdx);
int FlightFilm_SaveTempRecordingWithPrompt(void);

#ifdef __cplusplus
}
#endif

#endif
