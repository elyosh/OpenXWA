#include "xwa_runtime/input/throttle_steps.h"

#include "xwa/audio/fsfx.h"
#include "xwa/flight/hud/hud.h"

void XwaThrottleSteps_MoveThird(unsigned int playerIdx, CraftData* craft, int up) {
	uint16_t oldSpeed = craft->throttleSpeed;

	craft->throttleSpeed = (uint16_t)(craft->throttleSpeed + (up ? 21845 : -21845));
	if (up ? craft->throttleSpeed < oldSpeed : craft->throttleSpeed > oldSpeed) {
		craft->throttleSpeed = up ? 0xffffu : 0;
	}
	fsfx_PlaySound(68, 0xffffu, playerIdx);
}

void XwaThrottleSteps_SnapPreset(unsigned int playerIdx, CraftData* craft, int up, int showMessage) {
	static const uint16_t presets[] = { 0, 21845, 43690, 0xffffu };
	int i;

	if (up) {
		for (i = 0; i < 4 && craft->throttleSpeed >= presets[i]; ++i)
			;
		if (i < 4)
			craft->throttleSpeed = presets[i];
	} else {
		for (i = 3; i >= 0 && craft->throttleSpeed <= presets[i]; --i)
			;
		if (i >= 0)
			craft->throttleSpeed = presets[i];
	}
	fsfx_PlaySound(68, 0xffffu, playerIdx);
	if (!showMessage)
		return;
	switch (craft->throttleSpeed) {
		case 0:
			msg_emitInFlightMessage(MSG_ENGINE_NO, (int)playerIdx);
			break;
		case 21845:
			msg_emitInFlightMessage(MSG_ENGINE_13, (int)playerIdx);
			break;
		case 43690:
			msg_emitInFlightMessage(MSG_ENGINE_23, (int)playerIdx);
			break;
		default:
			msg_emitInFlightMessage(MSG_ENGINE_FULL, (int)playerIdx);
			break;
	}
}
