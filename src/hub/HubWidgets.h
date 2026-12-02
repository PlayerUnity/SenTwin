#pragma once
#include "HubTheme.h"
#include <cstddef>

namespace sentwin::hub::widgets {
// Requested sizes are already-scaled pixel minima, matching ImGui call sites.
// Text grows the width where necessary; all standard controls share a 38px height.
ImVec2 ButtonSize(const char* label, ImVec2 pixel_min = {});
bool PrimaryButton(const char* label, ImVec2 pixel_min = {}, bool enabled = true);
bool NormalButton(const char* label, ImVec2 pixel_min = {}, bool enabled = true);
bool DangerButton(const char* label, ImVec2 pixel_min = {}, bool enabled = true);
bool DialogButton(const char* label, HubButtonKind kind, bool enabled = true, ImVec2 pixel_min = {});
// Match the icon/button-height ratio of the full-size Projects header action.
ImVec2 ProjectOpenIconSize(ImVec2 native_pixel_size, float button_pixel_height);
bool ProjectActionButton(const char* label, HubButtonKind kind, int icon, bool enabled, ImVec2 pixel_size);
bool Checkbox(const char* label, bool* value);
bool BeginCombo(const char* id, const char* preview);
void ButtonContinuation(const char* next_label, ImVec2 pixel_min = {});
void Text(const char* text, HubTextRole role = HubTextRole::Body, bool wrap = false);
void PageHeader(const char* title, const char* subtitle);
// Decorative 270-degree rotating arc, not percentage progress or an input item.
void StartupSpinner();
struct ProjectsHeaderResult {
    bool open = false, create = false, launch = false, search_changed = false;
    ImVec2 title_min{}, title_max{}, search_min{}, search_max{}; // Screen-space geometry for layout verification.
};
// Presentation only: callers dispatch returned intents through HubApplication.
ProjectsHeaderResult ProjectsHeader(const char* title, const char* subtitle,
    const char* open, const char* create, const char* launch, bool can_launch,
    const char* search_hint, char* search, size_t capacity);
bool SearchField(const char* id, const char* hint, char* buffer, size_t capacity,
                 float pixel_width, bool enabled = true, float pixel_height = 0);
enum class BadgeKind { Neutral, Success, Warning, Error, Active };
HubControlStyle BadgeStyle(BadgeKind kind, bool dark);
void StatusBadge(const char* text, BadgeKind kind = BadgeKind::Neutral);
void EmptyState(const char* title, const char* description = nullptr);
HubControlState SurfaceState(bool enabled, bool selected, bool hovered, bool pressed);

// Fixed geometry, no stored pointer, hover cache, lift or animated selection ring.
// Scope includes the full child; widget callbacks remain owned by the caller.
class CardSurface {
public:
    CardSurface(const char* id, ImVec2 pixel_size, bool selected = false, bool enabled = true);
    ~CardSurface();
    CardSurface(const CardSurface&) = delete;
    CardSurface& operator=(const CardSurface&) = delete;
private:
    bool disabled_ = false;
};
} // namespace sentwin::hub::widgets
