# Hub Lanhu implementation review — 2026-10-14

Implemented the user-provided light/dark Hub layouts in Dear ImGui: sidebar and
downloaded artwork, top strip, project toolbar and column rows, filtered empty
state, creation modal, installation surfaces and rows, and settings sections.
Lanhu HTML/CSS was inspected for reference dimensions and colours. The Hub mark
and three navigation icons were downloaded from the rendered design preview and
embedded into the executable; originals are retained in assets/hub/icons.

## Validation

- Release SenTwinHub build succeeded.
- All 16 SenTwinHub CTest cases passed, including native title decoration,
  localisation, application, task queue, project creation/controller, end-to-end,
  multi-Editor isolation, theme/navigation, and widget geometry/interaction.
- Existing widget tests cover Chinese/English, light/dark, multiple DPI scales,
  small/wide toolbars, missing projects, creation validation and 10,000-row clipping.
- Real Windows screenshots checked project list/selection, settings theme switch,
  installation page and creation modal. Page padding leaking into tooltips was
  found visually and fixed; the creation modal uses its own close/header controls.
- git diff --check passed for the modified Hub sources, tests and specification.

Preview ran with LOCALAPPDATA redirected to build/hub-ui-review. User settings,
project files and installation records were not changed by this visual review.
Recent project records were copied into the isolated preview for rendering only.

The native title bar, licensed existing fonts, validation/progress/error states
and responsive fallback layouts remain functional. This is not a certified
pixel-for-pixel match across operating systems/DPI settings. Static designs do
not define all these states. No project creation, Editor launch, installation or
uninstallation was performed during UI checking.

Executable: build/Release/SenTwinHub.exe.
Final project screenshot: build/hub-ui-review/screenshots/dark-projects-final.png.

## Exported-code detail audit — 2026-10-14

Reference: user-supplied C:/Users/HongMilo/Downloads/LanhuProject.zip.
All ten Vue/CSS page exports were inspected without executing package scripts.
The project light/dark exports both specify search 316×48, radius 24, border 1,
placeholder font 14 and an 18px search icon. Header title/subtitle are 23/17,
buttons 15, primary #0054FE, launch #0F922E, light background #F5F6FA.

Corrected search icon and reserved text region, pill-shaped focus border, placeholder
font, source colours/typography, toolbar insets and action gaps. The desktop design
uses a fixed 1920×1080 canvas; smaller Hub windows now use a compact search (minimum
237×36, scaled once by DPI) rather than retaining a disproportionately large 316×48.
Reference width remains 316×48 at full design width. This compact adaptation is an
intentional usability choice prompted by the user's acceptance feedback.

Release rebuilt; all 16 SenTwinHub tests passed after changes. A real 1100×720 light
preview confirmed 237×36 search and centered alignment beside the 48px actions.
Evidence: build/hub-ui-detail-review/screenshots/compact-search.png.
A separate Debug Hub was running in Visual Studio during review and was left alone;
use build/Release/SenTwinHub.exe to inspect this build, or rebuild Debug after ending
that running debugging session.

## 750×422 design canvas — 2026-10-14

User requested the 750rpx×421.88rpx canvas as the desktop window size. Native
window client dimensions are 750×422 pixels (integer rounding); native title
bar/borders add to total outer window dimensions. Defaults and minimum client
size now use 750×422. WindowLayoutVersion=1 migrates prior saved window dimensions
once, retaining language/theme preferences and future user resize persistence.

Removed the independent compact-search rule. A shared layout scale (client width /
1920, with monitor DPI accounted for once) now scales all design spacing, controls,
fonts and sidebar together. At 750px: sidebar 99.61, search 123.44×18.75. The toolbar
retains the reference's inline topology. This is proportional artwork reproduction;
text becomes correspondingly small on this compact canvas. Resizing wider scales
the design back toward its original logical dimensions.

Real Windows capture verified 752×454 outer bounds corresponding to 750×422 client
area. Evidence: build/hub-750-review/screenshots/projects-750.png.

Release compilation and all 16 SenTwinHub CTest cases passed for the 750px canvas.

## Superseding 1920px reference restoration — 2026-10-14

The user's final direction supersedes the 750px experiment and earlier adaptive
search zoom. Original pixel coordinates are restored at 1920×1080, with separate
windowed rules documented in hub-visual-spec.md. Defaults are 1920×1080 and minimum
960×640; WindowLayoutVersion=2 migrates previous saved sizes once. Only hardware
DPI scales fonts, strokes and controls. No whole-window layout scale remains.

New independent geometry checks verify both exported project states: search
(1142,145,316,48), right 462; empty/search (1129,140,316,48), right 475.
Project rows use reference name/path/version/status/action columns, normal font
sizes, flat row fills and blue overflow dots. Physical 1920px preview reached
native screen bounds; native decorations are outside the design coordinate system.

## Current image-based Projects implementation — 2026-10-14

The latest user request replaces fixed artboard-coordinate reproduction with an
adaptive Projects page, using Infernux's default 1080×720 client window. Size
was verified in E:/Dev/Infernux/Infernux/packaging/launcher.py.
WindowLayoutVersion=3 replaces previous defaults once and preserves later resizing.

The dark reference is C:/Users/HongMilo/Downloads/深色项目.png. Sidebar is 200
logical pixels; navigation rows are 44. Projects panel expands with available
space; search is 240×36 and toolbar actions are 36 high, with label-aware widths.
Heading/subtitle and toolbar align inline at default size, wrapping only when
necessary. Rows are 56 high, with elastic path space, right-aligned Open and
overflow actions, an Open icon, amber pending status and green ready dot.
Typography scales with monitor DPI only. This iteration focuses on Projects.

Release built successfully and all 16 SenTwinHub CTest cases passed. A real native
Windows capture verified 1082×752 outer bounds (1080×720 client), inline toolbar,
selected blue row, readable paths, amber pending state and enabled green Launch
after validation. Evidence: build/hub-project-image-review/screenshots/projects-final.png.
The preview uses isolated LOCALAPPDATA and copied recent projects; the user's
Visual Studio Debug Hub was left running. Debug requires rebuilding to show this
revision; the Release executable contains the verified changes.

## Dark companion pages — 2026-10-14

Implemented the four supplied companion images using the same 1080×720 client
window and adaptive margins as Projects. Settings now has nested charcoal rows,
blue section markers, aligned language/theme selectors, compact scan controls,
and whole-page scrolling through Update/About. Settings rows are content-sized table surfaces with no nested scroll windows;
mouse-wheel scrolling stays on the page. Installs has three
surfaces, compact icon actions, legible count badges, elastic path columns and
flat selected rows with a drawn Manage chevron. Creation uses a centered 620×660
modal (clamped to available viewport), required-field dots, bordered inputs, blue
Browse, drawn combo chevrons, a compact checkbox and fixed footer actions.
The empty-search state uses a centered document/error illustration, muted copy
and a blue Clear Search button which restores the list.

Real Release previews verified modal close, search filtering/clear, management
menu opening and Settings navigation. Evidence is in
build/hub-dark-pages-review/screenshots/{create-project,search-empty,installs,settings}.png.
The preview uses isolated user data and real development Editor metadata. No
Editor installation or project was created during visual checks. All 16 SenTwinHub
CTest cases passed after the final changes, including DPI, creation validation
and theme-switching checks. The user's running Debug Hub was left untouched.

## UI-supplied icon resources — 2026-10-14

Imported 14 PNGs from the user's Desktop/图标 folder into assets/hub/icons using
descriptive filenames. The resources replace the drawn search, open, create,
launch, rescan, import, manage, close, combo chevron and filtered-empty artwork,
plus the Projects/Settings navigation icons and checked checkbox appearance.
The original installation navigation icon and Hub mark remain: no replacement
for either was supplied. Small status dots and layout accent bars remain shapes.
Source mapping is resources.md. Original RGBA pixels and aspect ratios are
preserved; @2x filenames are not interpreted as a reason to halve the UI size.
HubIconImages.h embeds pixels; scripts/generate_hub_icon_images.py regenerates
them from the checked-in PNGs. GPU resources are created/deleted with the Hub
platform; controls retain their existing interaction and DPI geometry.

Release built and all 16 SenTwinHub tests passed. Real Windows captures verify the
new toolbar/row icons, close action, combo chevrons, checkbox, and empty artwork
under build/hub-icon-review/screenshots.

## Superseding ImGui icon drawing — 2026-10-14

At the user's request, all 14 supplied icons now use normalized ImGui paths,
lines, circles, arcs and fills in HubIcons.h. Open variants share geometry while
following theme colour. Installation navigation also uses paths. Removed UI icon
texture upload/deletion, embedded pixel arrays and the pixel generator; PNGs are
reference-only. The unrelated Hub brand mark remains unchanged.
Button icons use 16px logical boxes with 6px text gaps, navigation icons 20px,
empty-state artwork 72px; all fit the requested box and scale once with DPI.
Manage text reserves separate arrow space. Theme and disabled states supply ink
colours; checked/empty icons supply their own semantic fills. Existing controls
retain hit boxes and input behavior. All 16 Hub tests passed; real 1080×720
Release preview evidence is in build/hub-vector-icon-review/screenshots.

## Restored image icons — 2026-10-14

The user requested returning to the supplied image icons. Restored embedded PNG
pixels and GPU texture lifecycle for all icons including installation navigation.
Current layout, icon sizes, spacing and aspect-ratio fitting remain. No desktop
automation or visual acceptance was performed, following the user preference.

## Integrated Windows title bar — 2026-10-14

Hub now removes the standard Windows caption while preserving the native resize
frame and window styles for system commands. A Hub-only Win32 subclass maps the
36px client title bar to native caption dragging and the maximize area to
HTMAXBUTTON. The original GLFW procedure still handles border hit testing and
window lifecycle; the subclass is removed on destruction. DPI follows Hub scale.
ImGui renders the Hub mark/title, Settings shortcut and minimize/maximize/close
controls. Body layout starts below the title bar with 16px top margins; the old
large sidebar brand moves to the top bar on Windows. Other platforms retain their
existing standard title decoration and sidebar brand.
Debug compilation succeeded. Per user preference, no application launch or
desktop visual acceptance was performed.
