#pragma once
#include "InspectorPropertyEdit.h"
#include "InspectorResourceEdit.h"
#include "../runtime/ui/RuntimeUiTypes.h"
#include <array>
#include <optional>

namespace sentwin::editor {
// Pure authoring snapshots. Caller keeps the original component PushID scope
// around fields, resource controls and picker; no Scene/GPU/transaction ownership.
std::array<InspectorPropertyEdit,10> draw_ui_canvas_fields(const InspectorPropertyTarget&,sentwin::runtime::ui::UiCanvasData);
std::array<InspectorPropertyEdit,8> draw_ui_rect_fields(const InspectorPropertyTarget&,sentwin::runtime::ui::UiRectData);
std::array<InspectorPropertyEdit,5> draw_ui_image_fields(const InspectorPropertyTarget&,sentwin::runtime::ui::UiImageData);
std::array<InspectorPropertyEdit,2> draw_ui_text_content(const InspectorPropertyTarget&,const sentwin::runtime::ui::UiTextData&);
std::array<InspectorPropertyEdit,6> draw_ui_text_style(const InspectorPropertyTarget&,sentwin::runtime::ui::UiTextData);
std::array<InspectorPropertyEdit,6> draw_ui_button_fields(const InspectorPropertyTarget&,sentwin::runtime::ui::UiButtonData,std::optional<uint64_t> clicks={});
InspectorResourceAction draw_ui_image_reference(const InspectorUIResourceDisplay&);
std::array<InspectorPropertyEdit,12> draw_ui_input_field_fields(const InspectorPropertyTarget&,sentwin::runtime::ui::UiInputFieldData);
InspectorResourceAction draw_ui_font_reference(const InspectorUIResourceDisplay&);
void draw_ui_resource_warning(const InspectorUIResourceDisplay&,bool font);
}
