/*
 * The effect editor's widgets (widgets.h).
 */

#include "xwa_remaster/debug/widgets.h"

#include "xwa_remaster/debug/debug_internal.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace EdW {

const ImU32 COLOR_ACCENT = IM_COL32(110, 180, 255, 255);
const ImU32 COLOR_WARNING = IM_COL32(255, 190, 70, 255);
const ImU32 COLOR_STOCK = IM_COL32(150, 150, 160, 255);
const ImU32 COLOR_MOD = IM_COL32(120, 210, 140, 255);

static const float LABEL_WIDTH = 132.0f;
static const float ED_PI = 3.14159265f;

void DrawIcon(ImDrawList* list, ImVec2 c, float size, Icon icon, ImU32 color) {
	const float scale = XwaDebug_Scale();
	const float r = size * 0.5f, t = (size > 14.0f * scale ? 1.6f : 1.3f) * scale;
	switch (icon) {
		case ICON_RESET: {
			/* a circle that turns back to its start, with its arrowhead */
			list->PathArcTo(c, r * 0.72f, ED_PI * 0.15f, ED_PI * 1.7f, 16);
			list->PathStroke(color, 0, t);
			const ImVec2 tip(c.x + r * 0.72f * cosf(ED_PI * 0.15f), c.y + r * 0.72f * sinf(ED_PI * 0.15f));
			list->AddTriangleFilled(ImVec2(tip.x - r * 0.45f, tip.y - r * 0.05f),
									ImVec2(tip.x + r * 0.3f, tip.y - r * 0.2f),
									ImVec2(tip.x + r * 0.05f, tip.y + r * 0.5f), color);
			break;
		}
		case ICON_DICE: {
			const float h = r * 0.78f;
			list->AddRect(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), color, r * 0.25f, 0, t);
			const float d = h * 0.48f, dot = r * 0.13f + 0.4f;
			list->AddCircleFilled(ImVec2(c.x - d, c.y - d), dot, color);
			list->AddCircleFilled(c, dot, color);
			list->AddCircleFilled(ImVec2(c.x + d, c.y + d), dot, color);
			break;
		}
		case ICON_LOCK: {
			const float w = r * 0.62f;
			list->AddRectFilled(ImVec2(c.x - w, c.y - r * 0.1f), ImVec2(c.x + w, c.y + r * 0.75f), color,
								1.5f);
			list->PathArcTo(ImVec2(c.x, c.y - r * 0.1f), w * 0.68f, ED_PI, ED_PI * 2.0f, 10);
			list->PathStroke(color, 0, t);
			break;
		}
		case ICON_PLAY:
			list->AddTriangleFilled(ImVec2(c.x - r * 0.45f, c.y - r * 0.6f), ImVec2(c.x + r * 0.6f, c.y),
									ImVec2(c.x - r * 0.45f, c.y + r * 0.6f), color);
			break;
		case ICON_PAUSE:
			list->AddRectFilled(ImVec2(c.x - r * 0.5f, c.y - r * 0.55f),
								ImVec2(c.x - r * 0.15f, c.y + r * 0.55f), color);
			list->AddRectFilled(ImVec2(c.x + r * 0.15f, c.y - r * 0.55f),
								ImVec2(c.x + r * 0.5f, c.y + r * 0.55f), color);
			break;
		case ICON_RESTART:
			list->AddRectFilled(ImVec2(c.x - r * 0.6f, c.y - r * 0.55f),
								ImVec2(c.x - r * 0.35f, c.y + r * 0.55f), color);
			list->AddTriangleFilled(ImVec2(c.x + r * 0.55f, c.y - r * 0.55f),
									ImVec2(c.x + r * 0.55f, c.y + r * 0.55f), ImVec2(c.x - r * 0.3f, c.y),
									color);
			break;
		case ICON_UNDO:
		case ICON_REDO: {
			const float s = icon == ICON_UNDO ? 1.0f : -1.0f;
			list->PathArcTo(ImVec2(c.x, c.y + r * 0.1f), r * 0.55f, s > 0 ? ED_PI * 1.1f : -ED_PI * 0.1f,
							s > 0 ? ED_PI * 2.25f : -ED_PI * 1.25f, 12);
			list->PathStroke(color, 0, t);
			const ImVec2 tip(c.x - s * r * 0.55f, c.y + r * 0.0f);
			list->AddTriangleFilled(ImVec2(tip.x - s * r * 0.35f, tip.y - r * 0.05f),
									ImVec2(tip.x + s * r * 0.35f, tip.y - r * 0.05f),
									ImVec2(tip.x, tip.y + r * 0.45f), color);
			break;
		}
		case ICON_PLUS:
			list->AddLine(ImVec2(c.x - r * 0.6f, c.y), ImVec2(c.x + r * 0.6f, c.y), color, t);
			list->AddLine(ImVec2(c.x, c.y - r * 0.6f), ImVec2(c.x, c.y + r * 0.6f), color, t);
			break;
		case ICON_CROSS:
			list->AddLine(ImVec2(c.x - r * 0.45f, c.y - r * 0.45f), ImVec2(c.x + r * 0.45f, c.y + r * 0.45f),
						  color, t);
			list->AddLine(ImVec2(c.x - r * 0.45f, c.y + r * 0.45f), ImVec2(c.x + r * 0.45f, c.y - r * 0.45f),
						  color, t);
			break;
		case ICON_WARNING:
			list->AddTriangleFilled(ImVec2(c.x, c.y - r * 0.75f), ImVec2(c.x + r * 0.8f, c.y + r * 0.6f),
									ImVec2(c.x - r * 0.8f, c.y + r * 0.6f), color);
			list->AddLine(ImVec2(c.x, c.y - r * 0.3f), ImVec2(c.x, c.y + r * 0.15f),
						  IM_COL32(30, 30, 30, 255), t);
			list->AddCircleFilled(ImVec2(c.x, c.y + r * 0.38f), t * 0.6f, IM_COL32(30, 30, 30, 255));
			break;
		case ICON_FOLD_LEFT:
		case ICON_FOLD_RIGHT:
		case ICON_BACK:
		case ICON_OPEN: {
			const float s = icon == ICON_FOLD_LEFT || icon == ICON_BACK ? -1.0f : 1.0f;
			const int chevrons = icon == ICON_FOLD_LEFT || icon == ICON_FOLD_RIGHT ? 2 : 1;
			for (int i = 0; i < chevrons; ++i) {
				const float x = c.x + (chevrons == 2 ? (i ? 0.25f : -0.25f) * r : 0.0f);
				list->AddLine(ImVec2(x - s * r * 0.25f, c.y - r * 0.45f), ImVec2(x + s * r * 0.25f, c.y),
							  color, t);
				list->AddLine(ImVec2(x + s * r * 0.25f, c.y), ImVec2(x - s * r * 0.25f, c.y + r * 0.45f),
							  color, t);
			}
			if (icon == ICON_OPEN || icon == ICON_BACK)
				list->AddLine(ImVec2(c.x - r * 0.55f, c.y), ImVec2(c.x + r * 0.55f, c.y), color, t);
			break;
		}
		case ICON_EYE:
		case ICON_EYE_CLOSED: {
			/* two arcs, with a pupil when it's open, or a line through them when it's closed */
			const float w = r * 0.85f, h = r * 0.45f;
			for (int side = -1; side <= 1; side += 2) {
				list->PathLineTo(ImVec2(c.x - w, c.y));
				list->PathBezierQuadraticCurveTo(ImVec2(c.x, c.y + side * h * 2.0f), ImVec2(c.x + w, c.y),
												 10);
				list->PathStroke(color, 0, t);
			}
			if (icon == ICON_EYE)
				list->AddCircleFilled(c, r * 0.28f, color);
			else
				list->AddLine(ImVec2(c.x - r * 0.6f, c.y + r * 0.6f), ImVec2(c.x + r * 0.6f, c.y - r * 0.6f),
							  color, t);
			break;
		}
		case ICON_UP:
		case ICON_DOWN: {
			const float s = icon == ICON_UP ? -1.0f : 1.0f;
			list->AddTriangleFilled(ImVec2(c.x - r * 0.5f, c.y - s * r * 0.25f),
									ImVec2(c.x + r * 0.5f, c.y - s * r * 0.25f),
									ImVec2(c.x, c.y + s * r * 0.35f), color);
			break;
		}
	}
}

bool IconButton(const char* id, Icon icon, const char* tooltip, bool on, bool enabled) {
	const float size = ImGui::GetFrameHeight();
	ImGui::BeginDisabled(!enabled);
	const bool pressed = ImGui::InvisibleButton(id, ImVec2(size, size));
	ImGui::EndDisabled();
	const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
	ImDrawList* list = ImGui::GetWindowDrawList();
	const bool hovered = enabled && ImGui::IsItemHovered();
	if (on || hovered)
		list->AddRectFilled(min, max,
							ImGui::GetColorU32(on ? (hovered ? ImGuiCol_ButtonHovered : ImGuiCol_ButtonActive)
												  : ImGuiCol_ButtonHovered),
							ImGui::GetStyle().FrameRounding);
	const ImU32 color = ImGui::GetColorU32(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled);
	DrawIcon(list, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f), size * 0.62f, icon, color);
	if (tooltip && tooltip[0] &&
		ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("%s", tooltip);
	return pressed && enabled;
}

void Badge(const char* text, ImU32 color) {
	const ImVec2 size = ImGui::CalcTextSize(text);
	const float scale = XwaDebug_Scale();
	const ImVec2 pad(4.0f * scale, 1.0f * scale);
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float y = pos.y + (ImGui::GetTextLineHeight() - size.y) * 0.5f;
	ImDrawList* list = ImGui::GetWindowDrawList();
	list->AddRect(ImVec2(pos.x, y - pad.y), ImVec2(pos.x + size.x + 2 * pad.x, y + size.y + pad.y), color,
				  3.0f * scale);
	list->AddText(ImVec2(pos.x + pad.x, y), color, text);
	ImGui::Dummy(ImVec2(size.x + 2 * pad.x, ImGui::GetTextLineHeight()));
}

void HelpTooltip(const char* text) {
	if (!text || !text[0] || !ImGui::BeginItemTooltip())
		return;
	ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
	ImGui::TextUnformatted(text);
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

/* ---- property rows ---- */

bool BeginProps(const char* id) {
	if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings))
		return false;
	const float button = ImGui::GetFrameHeight();
	ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, LABEL_WIDTH * XwaDebug_Scale());
	ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableSetupColumn("buttons", ImGuiTableColumnFlags_WidthFixed,
							button * 2.0f + ImGui::GetStyle().ItemSpacing.x);
	return true;
}

void EndProps(void) { ImGui::EndTable(); }

void PropRow(const char* label, const char* help, LabelStyle style, int indent) {
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	ImGui::AlignTextToFramePadding();
	const float scale = XwaDebug_Scale();
	if (indent > 0)
		ImGui::Indent(12.0f * scale * (float)indent);
	const ImU32 color = style == LABEL_DEFAULT    ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
						: style == LABEL_OVERRIDE ? COLOR_ACCENT
						: style == LABEL_NEEDED   ? COLOR_WARNING
												  : ImGui::GetColorU32(ImGuiCol_Text);
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::TextUnformatted(label);
	ImGui::PopStyleColor();
	if (style == LABEL_OVERRIDE) {
		/* a dot after the label marks an override */
		const ImVec2 max = ImGui::GetItemRectMax();
		ImGui::GetWindowDrawList()->AddCircleFilled(
			ImVec2(max.x + 5.0f * scale, (ImGui::GetItemRectMin().y + max.y) * 0.5f), 2.5f * scale,
			COLOR_ACCENT);
	}
	HelpTooltip(help);
	if (indent > 0)
		ImGui::Unindent(12.0f * scale * (float)indent);
	ImGui::TableNextColumn();
	ImGui::SetNextItemWidth(-FLT_MIN);
}

void PropButtons(void) { ImGui::TableSetColumnIndex(2); }

void PropNote(const char* text, ImU32 color, int indent) {
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::TableSetColumnIndex(1);
	const float scale = XwaDebug_Scale();
	if (indent > 0)
		ImGui::Indent(12.0f * scale * (float)indent);
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float size = ImGui::GetTextLineHeight();
	DrawIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + size * 0.5f, pos.y + size * 0.5f), size * 0.8f,
			 ICON_WARNING, color);
	ImGui::Dummy(ImVec2(size, size));
	ImGui::SameLine();
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted(text);
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor();
	if (indent > 0)
		ImGui::Unindent(12.0f * scale * (float)indent);
}

/* ---- values ---- */

int Decimals(float speed, bool integer) {
	if (integer || speed <= 0.0f)
		return 0;
	const int decimals = (int)ceilf(-log10f(speed)) + 1;
	return decimals < 0 ? 0 : decimals > 4 ? 4 : decimals;
}

static void Format(char* out, size_t size, int decimals, const char* unit) {
	if (unit && unit[0])
		snprintf(out, size, "%%.%df %s", decimals, unit);
	else
		snprintf(out, size, "%%.%df", decimals);
}

bool Number(const char* id, float* value, float speed, float min, float max, const char* unit, int decimals,
			float width, const char* text) {
	char format[96];
	Format(format, sizeof format, decimals, unit);
	if (text) {
		/* the text as a format, with % doubled, so that it shows as it is */
		size_t n = 0;
		for (const char* c = text; *c && n + 2 < sizeof format; ++c) {
			if (*c == '%')
				format[n++] = '%';
			format[n++] = *c;
		}
		format[n] = '\0';
	}
	if (width != 0.0f)
		ImGui::SetNextItemWidth(width);
	/* a value far from its drag speed moves in steps of about 1% of itself */
	const float step = fmaxf(speed, fabsf(*value) * 0.005f);
	return ImGui::DragFloat(id, value, step, min, max, format, ImGuiSliderFlags_AlwaysClamp);
}

bool Range(const char* id, float* low, float* high, float speed, float min, float max, const char* unit,
		   int decimals) {
	ImGui::PushID(id);
	const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
	const float dash = ImGui::CalcTextSize("\xE2\x80\x93").x;
	const float width = (ImGui::GetContentRegionAvail().x - dash - 2.0f * spacing) * 0.5f;
	bool changed = Number("##low", low, speed, min, max, unit, decimals, width);
	ImGui::SameLine(0.0f, spacing);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("\xE2\x80\x93");
	ImGui::SameLine(0.0f, spacing);
	changed |= Number("##high", high, speed, min, max, unit, decimals, width);
	ImGui::PopID();
	return changed;
}

bool Color(const char* id, float rgb[3]) {
	ImGui::PushID(id);
	float brightness = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2]));
	/* The swatch and the picker show the colour divided by `scale`: the colour itself up to a brightness of
	   1, and the colour at a brightness of 1 above that. While the picker is open, the scale stays what it
	   was when it opened. Otherwise the picker's value and the brightness would change each other on every
	   frame. */
	static float s_scale = 1.0f;
	static float s_original[3];
	const float scale = ImGui::IsPopupOpen("picker") ? s_scale : fmaxf(brightness, 1.0f);
	float shown[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	for (int i = 0; i < 3; ++i)
		shown[i] = fminf(fmaxf(rgb[i] / scale, 0.0f), 1.0f);
	bool changed = false;
	if (ImGui::ColorButton("##swatch", ImVec4(shown[0], shown[1], shown[2], 1.0f),
						   ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoDragDrop)) {
		s_scale = scale;
		memcpy(s_original, shown, sizeof s_original);
		ImGui::OpenPopup("picker");
	}
	if (ImGui::BeginPopup("picker")) {
		ImGui::SetNextItemWidth(ImGui::GetFrameHeight() * 12.0f);
		if (ImGui::ColorPicker4("##picker", shown,
								ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_Float |
									ImGuiColorEditFlags_PickerHueWheel,
								s_original)) {
			for (int i = 0; i < 3; ++i)
				rgb[i] = fmaxf(shown[i], 0.0f) * s_scale;
			changed = true;
		}
		ImGui::EndPopup();
	}
	brightness = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2]));
	float hue[3] = { 1.0f, 1.0f, 1.0f };
	if (brightness > 0.0f)
		for (int i = 0; i < 3; ++i)
			hue[i] = rgb[i] / brightness;
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::DragFloat("##brightness", &brightness, fmaxf(0.005f, brightness * 0.01f), 0.0f, 1e6f,
						 "\xC3\x97%.3f", ImGuiSliderFlags_AlwaysClamp)) {
		for (int i = 0; i < 3; ++i)
			rgb[i] = hue[i] * brightness;
		changed = true;
	}
	HelpTooltip("Brightness: the largest of the red, green and blue values. Above 1, it glows.");
	ImGui::PopID();
	return changed;
}

bool Vector(const char* id, float value[3], float speed, const char* unit, int decimals) {
	ImGui::PushID(id);
	const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
	const float width = (ImGui::GetContentRegionAvail().x - 2.0f * spacing) / 3.0f;
	static const char* const axes[3] = { "x", "y", "z" };
	bool changed = false;
	for (int i = 0; i < 3; ++i) {
		if (i)
			ImGui::SameLine(0.0f, spacing);
		char format[32];
		snprintf(format, sizeof format, "%s %%.%df%s%s", axes[i], decimals, unit && unit[0] ? " " : "",
				 unit ? unit : "");
		ImGui::SetNextItemWidth(width);
		ImGui::PushID(i);
		changed |=
			ImGui::DragFloat("##v", &value[i], fmaxf(speed, fabsf(value[i]) * 0.005f), 0.0f, 0.0f, format);
		ImGui::PopID();
	}
	ImGui::PopID();
	return changed;
}

bool Combo(const char* id, int* current, const char* const* items, int count, const char* preview,
		   float width) {
	const char* shown = *current >= 0 && *current < count ? items[*current] : preview ? preview : "";
	if (width != 0.0f)
		ImGui::SetNextItemWidth(width);
	bool changed = false;
	if (ImGui::BeginCombo(id, shown, ImGuiComboFlags_HeightLarge)) {
		for (int i = 0; i < count; ++i) {
			const bool selected = i == *current;
			if (ImGui::Selectable(items[i], selected) && !selected) {
				*current = i;
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	return changed;
}

bool BeginCombo(const char* id, const char* text, ImU32 color) {
	ImDrawList* list = ImGui::GetWindowDrawList();
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float width = ImGui::CalcItemWidth();
	const bool open = ImGui::BeginCombo(id, "", ImGuiComboFlags_HeightLarge);
	const ImGuiStyle& style = ImGui::GetStyle();
	const float height = ImGui::GetFrameHeight();
	const ImVec4 clip(pos.x, pos.y, pos.x + width - height, pos.y + height);
	list->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
				  ImVec2(pos.x + style.FramePadding.x, pos.y + style.FramePadding.y),
				  ImGui::GetColorU32(color), text, nullptr, 0.0f, &clip);
	return open;
}

int FormMenu(const char* id, const char* const* forms, int count, int current, bool show_label, bool dim) {
	int chosen = -1;
	ImGui::PushID(id);
	const float size = ImGui::GetFrameHeight();
	const char* label = show_label && current >= 0 && current < count ? forms[current] : nullptr;
	const float text_w = label ? ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x : 0.0f;
	const bool pressed = ImGui::InvisibleButton("##form", ImVec2(text_w + size * 0.75f, size));
	const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
	ImDrawList* list = ImGui::GetWindowDrawList();
	if (label)
		list->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
	if (ImGui::IsItemHovered())
		list->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_ButtonHovered),
							ImGui::GetStyle().FrameRounding);
	if (label)
		list->AddText(
			ImVec2(min.x + ImGui::GetStyle().FramePadding.x, min.y + ImGui::GetStyle().FramePadding.y),
			ImGui::GetColorU32(dim ? ImGuiCol_TextDisabled : ImGuiCol_Text), label);
	DrawIcon(list, ImVec2(max.x - size * 0.375f, (min.y + max.y) * 0.5f), size * 0.55f, ICON_DOWN,
			 ImGui::GetColorU32(ImGuiCol_Text));
	if (pressed)
		ImGui::OpenPopup("##forms");
	if (ImGui::BeginPopup("##forms")) {
		for (int i = 0; i < count; ++i)
			if (ImGui::MenuItem(forms[i], nullptr, i == current) && i != current)
				chosen = i;
		ImGui::EndPopup();
	}
	ImGui::PopID();
	return chosen;
}

} /* namespace EdW */
