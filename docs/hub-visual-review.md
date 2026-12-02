# Hub visual review — 2026-10-08

## Evidence and blocked screenshot comparison

SenTwin `build/Debug/SenTwinHub.exe` and the locally installed Infernux Hub
`D:/Program Files/Infernux Hub/Infernux Hub.exe` both exposed real windows.
The installed reference's `hub-version.json` reports 0.2.9; equivalence to the
current `E:/Dev/Infernux/Infernux/packaging` source has not been established.
The available development Python lacks PySide6, so that source launcher was not
run. No packages were installed and no reference sources were modified.

The first Windows capture returned a lock-screen image, despite an accessibility
tree for the Infernux window. Automation stopped immediately. That image is not
a Hub screenshot and is not retained as visual evidence. No page screenshots,
matched client sizes, actual monitor DPI, hover/selection screenshots or theme
comparisons were verified. No pixel-equivalence claim is made. No visual code
changes were made from this invalid capture.

## Short difference inventory

These are source/contract findings, **not** screenshot acceptance results.

| Area | Classification | Status / remaining difference |
| --- | --- | --- |
| Shell and navigation | Aligned in code | Projects default; Projects/Installs/Settings/Discussion; no Home entry. Actual geometry unverified. |
| Sidebar and page padding | Aligned in code | Central HubTheme specifies 232px sidebar, 28x24 content and 32x30 Settings/Discussion padding. Actual DPI alignment unverified. |
| Projects | Aligned in code + intentional business difference | Compact rows, search above list, shared header actions. SenTwin retains real validation/version/Locate actions; matched project data not prepared. |
| Installs | Intentional business difference | Real Editor installation records and safe ZIP/uninstall actions replace the reference's Python runtime management. No fake runtime installer. |
| Settings | Intentional business difference + pending visual difference | Real Editor paths/scan/registry; no online-update button. SenTwin theme combo vs reference toggle. Reference source has transparent borderless settings surfaces; SenTwin uses bordered surfaces. Screenshot review required before adjusting these. |
| Discussion | Intentional business difference + pending visual difference | SenTwin text brand, unavailable badge and no URL/button. Reference uses its glyph and confirmed forum. Hero grouping reused; border/surface and heading typography still differ in source. |
| Typography | Toolkit difference + unfinished alignment | Qt font rasterization/layout differs from ImGui. SenTwin role sizes are centralized, but requested font-weight metadata does not select distinct loaded weight faces; this is a remaining implementation gap, not an unavoidable toolkit limit. |
| Hover/Selected | Intentional behavior difference | SenTwin fixed hit regions and immediate colors, reference animated surfaces. Verify only one selection outline and stable hover region in screenshots. |
| Create Project | Intentional business difference | SenTwin retains templates, Editor version, validated final path and transactional creation. Scrollable form/stable footer adapt additional fields; native Qt dialog vs ImGui modal differs. |
| Native window/control details | Toolkit difference | Titlebar, combo, scrollbar, text metrics and focus ring may differ. Do not change titlebar policy or callback behavior merely to force pixel equality. |

## Required screenshots / continuation

Unlock the Windows desktop before continuing. If agent capture remains unavailable,
provide uncropped screenshots of both Hubs for each page: Projects, Installs,
Settings, Discussion and Create Project. Use the same client-area logical size
(suggested 1080x720), same language and comparable row counts. Capture each at
100% and 125% Windows scale and both dark/light themes: 20 images per Hub,
40 total. Include window/client dimensions and monitor scale with each set.
Capture normal state first, then a hovered and selected project row and one
focused input. Do not confuse enlarging an image or window with actual DPI.
If the installed Infernux version differs from current sources, identify which
version is the visual target before editing.

Review and correct in order: shell, sidebar, outer padding, cards, text hierarchy,
controls, hover/selected, dialogs. Keep adjustments centralized in HubTheme and
preserve real service callbacks; do not copy reference branding or community URLs.

## Validation completed

- SenTwinHub Debug build succeeded.
- Theme, Widget, Navigation and Localization CTests: 4/4 passed.
- Headless tests exercise both languages/themes and 100/125/150/200% scale factors;
  these do not substitute for real monitor-DPI captures.
- Visual regression, final screenshots and matched 100%/125% comparison: blocked
  by locked desktop; awaiting manual unlock/valid reference captures.
