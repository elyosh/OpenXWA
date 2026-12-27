#include "xwa_runtime/frontend/briefing_text_times.h"

#include <string.h>

enum {
	/* A script advances by one step per frame of the menus. */
	STEPS_PER_SECOND = 24,
	CHARACTERS_PER_SECOND = 25,
	/* The event that ends a script has this time, so no other event may reach it. */
	SCRIPT_END_TIME = 9999,
};

/* Returns the number of steps to add to a text that a script shows for
   `shownSteps`. A text shown for at least a second keeps the time chosen by the
   author of the mission. */
static int missing_steps(const char* text, int shownSteps) {
	int length;

	if (text == NULL || text[0] == '\0' || shownSteps >= STEPS_PER_SECOND) {
		return 0;
	}
	/* One second to notice the text, then the time to read it. */
	length = (int)strlen(text);
	return STEPS_PER_SECOND + length * STEPS_PER_SECOND / CHARACTERS_PER_SECOND - shownSteps;
}

void XwaBriefingTextTimes_Extend(FrontendBriefingContent* briefing) {
	FrontendBriefingScript* script = &briefing->script;
	const int maxDelay = SCRIPT_END_TIME - 1 - script->durationTicks;
	const char* text = NULL;
	int textTime = 0;
	int delay = 0;
	int i = 0;

	if (maxDelay <= 0) {
		return;
	}
	while (i + 2 < FRONTEND_BRIEFING_SCRIPT_WORD_COUNT) {
		const int time = script->words[i];
		const int opcode = script->words[i + 1];
		const int textBlock = script->words[i + 2];

		if (opcode < 0 || opcode >= BRIEFING_SCRIPT_MAX_OPCODE_WITH_ARG_COUNTS) {
			break;
		}
		if (opcode == BRIEFING_SCRIPT_OPCODE_CLEAR_TEXT || opcode == BRIEFING_SCRIPT_OPCODE_TEXT_SLOT_1) {
			delay += missing_steps(text, time - textTime);
			if (delay > maxDelay) {
				delay = maxDelay;
			}
			text = NULL;
		}
		if (opcode == BRIEFING_SCRIPT_OPCODE_TEXT_SLOT_1 && textBlock >= 0 &&
			textBlock < FRONTEND_BRIEFING_TEXT_BLOCK_COUNT) {
			text = briefing->textBlocks[textBlock];
			textTime = time;
		}
		script->words[i] = (int16_t)(time + delay);
		i += 2 + g_briefingScriptOpcodeArgCounts[opcode];
	}
	delay += missing_steps(text, script->durationTicks - textTime);
	if (delay > maxDelay) {
		delay = maxDelay;
	}
	script->durationTicks = (int16_t)(script->durationTicks + delay);
}
