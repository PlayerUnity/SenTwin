#pragma once
#include "HubPlatform.h"
#include "../core/ProjectCreationService.h"

namespace sentwin::hub {
inline HubCreateProjectField creation_error_field(core::ProjectCreationError error) {
    using E = core::ProjectCreationError;
    switch (error) {
    case E::None: return HubCreateProjectField::None;
    case E::InvalidProjectName: return HubCreateProjectField::Name;
    case E::InvalidParentDirectory: case E::DestinationNotEmpty: return HubCreateProjectField::ParentDirectory;
    case E::UnsupportedTemplate: case E::TemplateCopyFailed: return HubCreateProjectField::Template;
    default: return HubCreateProjectField::General;
    }
}
struct HubCreateProjectFormGeometry { ImVec2 cancel_min{}, cancel_max{}, create_min{}, create_max{}; };
// Draw cached state and return intents only. No validation, filesystem calls or creation here.
HubCreateProjectFormGeometry draw_create_project_form(const HubUiFrame& frame,
    HubUiActions& actions, char* name, size_t capacity, HubLanguage language);
} // namespace sentwin::hub
