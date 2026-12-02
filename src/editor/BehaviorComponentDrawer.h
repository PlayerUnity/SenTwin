#pragma once
#include "InspectorPropertyEdit.h"
#include "../scene/ComponentSnapshot.h"
#include <string>
#include <vector>
namespace sentwin::editor {
std::vector<InspectorPropertyEdit> draw_behavior_component_fields(const InspectorPropertyTarget&,
    const sentwin::scene::BehaviorSnapshot&,const std::string& display_name,bool read_only);
}
