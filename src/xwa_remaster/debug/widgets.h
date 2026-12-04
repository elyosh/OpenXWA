#ifndef XWA_REMASTER_DEBUG_WIDGETS_H
#define XWA_REMASTER_DEBUG_WIDGETS_H

/*
 * The effect editor's widgets, so that every row works the same way: a property row has its label on the
 * left, which shows the setting's help when hovered, its value in the middle, with its unit, and its buttons
 * on the right. A value is dragged to change it, and double-clicked to type it. The icons are drawn with
 * shapes, so they need no icon font. C++ only, built only with the debug UI.
 */

#include <imgui.h>

namespace EdW {

enum Icon {
	ICON_RESET = 0,
	ICON_DICE,
	ICON_LOCK,
	ICON_PLAY,
	ICON_PAUSE,
	ICON_RESTART,
	ICON_UNDO,
	ICON_REDO,
	ICON_PLUS,
	ICON_CROSS,
	ICON_WARNING,
	ICON_FOLD_LEFT,
	ICON_FOLD_RIGHT,
	ICON_OPEN,
	ICON_BACK,
	ICON_UP,
	ICON_DOWN,
	ICON_EYE,
	ICON_EYE_CLOSED,
};

/* The colours that the editor's parts share. */
extern const ImU32 COLOR_ACCENT;  /* overrides, the selection */
extern const ImU32 COLOR_WARNING; /* problems */
extern const ImU32 COLOR_STOCK;   /* stock entries */
extern const ImU32 COLOR_MOD;     /* the mod's entries */

void DrawIcon(ImDrawList* list, ImVec2 center, float size, Icon icon, ImU32 color);
/* A square button with an icon, the height of a frame. `on` draws it pressed. */
bool IconButton(const char* id, Icon icon, const char* tooltip, bool on = false, bool enabled = true);
/* A short text in a rounded box of `color`, on the current line. */
void Badge(const char* text, ImU32 color);
/* Shows `text` wrapped in a tooltip when the last item is hovered. */
void HelpTooltip(const char* text);

/* ---- property rows: a table of labels, values and buttons ---- */

enum LabelStyle {
	LABEL_SET = 0,  /* changed */
	LABEL_DEFAULT,  /* not changed: shows, greyed out, what the game does without it */
	LABEL_OVERRIDE, /* a particles layer's change to its emitter */
	LABEL_NEEDED,   /* not changed, but the effect needs it */
};

bool BeginProps(const char* id);
void EndProps(void);
/* Starts a row with its label, indented by `indent` levels. */
void PropRow(const char* label, const char* help, LabelStyle style, int indent = 0);
/* Moves to the row's buttons. */
void PropButtons(void);
/* A full row of text under the label and value columns, such as a problem. */
void PropNote(const char* text, ImU32 color, int indent = 0);

/* ---- values ---- */

/* How many decimals a drag of `speed` shows. */
int Decimals(float speed, bool integer);
/* A value with its unit in the field. With `text`, the field shows it in place of the value, until a drag or
   typing changes the value. */
bool Number(const char* id, float* value, float speed, float min, float max, const char* unit, int decimals,
			float width = -1.0f, const char* text = nullptr);
/* A range: two values side by side, each with its unit. */
bool Range(const char* id, float* low, float* high, float speed, float min, float max, const char* unit,
		   int decimals);
/* An HDR colour: a swatch that opens a picker, and its brightness, the largest channel. Above a brightness of
   1, the swatch and the picker show the colour at a brightness of 1. */
bool Color(const char* id, float rgb[3]);
/* Three values side by side. */
bool Vector(const char* id, float value[3], float speed, const char* unit, int decimals);
/* A list to pick from; `current` is -1 for none, then `preview` shows. */
bool Combo(const char* id, int* current, const char* const* items, int count, const char* preview = nullptr,
		   float width = -1.0f);
/* Starts a list like ImGui::BeginCombo, with its text in `color`, such as greyed out for what the game does
   without a setting. The arrow keeps its usual colour. When it returns true, ImGui::EndCombo ends the
   list. */
bool BeginCombo(const char* id, const char* text, ImU32 color);
/* A small button that opens a menu of the forms a value can take, such as a number, a word or a map. Returns
   the chosen form, or -1. With `show_label`, the button shows the current form's name, greyed out with `dim`.
 */
int FormMenu(const char* id, const char* const* forms, int count, int current, bool show_label = false,
			 bool dim = false);

} /* namespace EdW */

#endif
