# Hub visual specification

## Current override — 2026-10-09

The user-visible brand/window title is now simply **Hub**. Localised page copy,
About and file-picker headings use neutral Hub/Editor wording. Executable names,
installation/package protocols and user-data locations are intentionally unchanged.

The active Hub now has only Projects, Installs and Settings. Discussion has been
removed from navigation and rendering; the older reference-comparison sections
below are historical, not the current page contract. The current HubTheme uses
neutral charcoal surfaces and blue primary/selection accents (white/grey and blue
in light mode), with red reserved for danger. This is a Unity-inspired direction,
not a pixel-identical reproduction or copied brand/resource set.

The executable source of truth is `src/hub/HubTheme.h` / `HubTheme.cpp`.
Current regression results, package verification and pending manual acceptance
are recorded in [hub-regression-checklist.md](hub-regression-checklist.md).
This specification references the locally inspected Infernux Hub layout, not its
source implementation or brand assets. Keep Nexus branding and the existing
Inter / Chinese fallback font resources. No images or fonts were copied.

## Tokens (logical pixels at 100%)

| Role | Specification |
| --- | --- |
| Sidebar / navigation row | 232 / 46 |
| Content padding / settings padding | 28 x 24 / 32 x 30 |
| Project row / gap / padding | 72 / 6 / 12 x 8 |
| Install row | 64 |
| Standard button / dialog button / icon button | minimum 88 x 38 / 88 x 36 / 38 x 32 |
| Input / search | height 38 / 300 x 36 |
| Section / settings gap | 16 / 18 |
| Border / selection border | 1 / 1.5 |
| Surface / button / input rounding | 4 / 3 / 2 |
| Scrollbar / minimum grab / rounding | 8 / 30 / 2 |
| Create / install / error dialog minimum | 560 x 460 / 520 x 420 / 420 x 180 |
| Dialog padding / footer gap | 28 x 26 / 20 |
| Window minimum | 960 x 640 (existing Nexus constraint) |

Dialog heights are minima, not fixed: content, localisation and errors may grow
them. At small windows constrain to available work area and scroll the form while
keeping the footer accessible. This layout behaviour is not wired in this step.

## Colour and text

Dark background/sidebar/surface: #191919 / #232323 / #252525;
light: #EEEEEE / #E8E8E8 / #F2F2F2. Both use a neutral surface hierarchy.
Accent #EB5757; all hovered/pressed/selected/disabled colours are resolved through
`palette`, `button_style` and `card_style`, including theme-specific error colours.
Selection uses an accent outline and a neutral selected surface. No card lift.

Text roles: body/subtitle 13, page title 27 (600), brand 23 (600), navigation 14
(500), card name 15 (700), path 12, caption 11, dialog title 22 (600), field label
13 (600). These are font-selection specifications, not synthetic bold rendering.
Current font loading remains unchanged; role fonts must be wired during page
migration using existing licensed fonts. Do not treat weight metadata as loaded fonts.

Hover/selection/page fade durations: 170/210/180 milliseconds, independent of DPI.
No animation scheduler is added in this step.

## DPI contract

Input is the platform content scale: 100%=1, 125%=1.25. Nonfinite/nonpositive
input falls back to 1; supported range is 1 through 2.5. Apply from a fresh baseline,
never repeatedly multiply the current style. Scale dimensions and font sizes once;
do not scale timings or colours. `text_style` returns logical font sizes.
ImGui may quantise style dimensions; layout `px` preserves fractional sizes.
Rebuilding font atlases on monitor DPI changes remains an application-layer task.

## Adoption status

Global ImGui palette, border/rounding and scrollbar consume the theme. A scoped
button helper balances its style stack and explicitly styles disabled controls.
Outer shell adoption: the full-height sidebar is 232 logical pixels, with Nexus
branding and Projects / Installs / Settings navigation. Projects is
the default. Home has no visible entry; its statistics and service data remain.
Only the current page is drawn. Discussion is no longer reachable or compiled
into Hub. The bottom status strip is removed; version remains in About.
Content padding uses the page tokens. Minimum window size scales from 960 x 640;
the project toolbar wraps when measured localised buttons cannot fit a single row.
`HubNavigationState` and `HubShellLayout` are the tested policies used by the UI.

## Shared controls

`HubWidgets.h/.cpp` provides PageHeader, PrimaryButton, NormalButton, DangerButton,
SearchField, StatusBadge, EmptyState and scoped CardSurface. Four active pages use
these helpers; callback assignments and business services are unchanged. Projects
now uses the reference's compact single-column list. Installs uses compact version
rows with the existing actions in a per-version menu rather than tall detail cards.
Settings label/control regions clip independently to prevent text covering controls.

Sizes passed to widgets are pixel minima (already scaled, as in ImGui). Tokens stay
logical. Body/button fonts are 13, header fonts 27, captions 11, scaled once through
the existing Inter + Chinese fallback font family. Buttons grow for translated text;
search frames keep height 36. Requested font weights are metadata, not newly loaded
bold fonts. All state colours, surfaces, rounding and spacing are sourced from HubTheme.
Badges distinguish severity using tinted backgrounds; clipped labels retain tooltips.

CardSurface keeps its rectangle fixed. Hover/pressed colours change without position
animation. Selected border is derived immediately from the caller's selected ID:
there is no cached selection opacity or outgoing selection ring. Disabled controls
use explicit surface and text colours, not text colour alone. No hover animation map
or per-card movement is retained. New animations are intentionally not introduced.

Specialised error modal layouts and hidden legacy pages remain separate work.
Saved theme preferences and GLFW monitor-DPI scale are applied before NewFrame;
the style is rebuilt from its baseline rather than repeatedly scaled.
Page notices/errors use the shared card surface; their repair/log callbacks
are preserved. This does not claim pixel equivalence or full reference feature parity.

`NexusHubWidgetTests` exercises 16 dark/light, Chinese/English and 100/125/150/200%
combinations with actual existing font files. It checks glyph availability, measured
control rectangles, enabled/disabled click behaviour, UTF-8 search edits, stack
restoration, fixed card geometry and immediate exclusive selection borders. Its
texture acknowledgements are a headless fake renderer, NOT real GPU screenshot or
OS monitor scaling validation. Physical DPI/hover appearance needs manual review.

## Projects header and search

The active Projects page now uses the local Infernux ControlPane / ProjectListPane
arrangement: title and short Nexus subtitle on the left, Open Project, New Project,
Launch on the right in that order. Action spacing is 8, minimum button size 88x38,
title/subtitle spacing 2, header/search spacing 16. The separate search row is
right-aligned at 300x36 with a 10px gap before list/status content (logical pixels).
At narrow widths the title and actions stack rather than overlap. Existing project
data and business ownership are preserved. Launch requires a visible selected project
with an available path and no known invalid validation result; it dispatches the
same open_project_uuid action as the existing project launch control.

Search continues to match project names only, not paths. Empty history explains
how to create/open a project; an empty filtered result asks users to change/clear
the name search. All drawing returns intents; project loading, dialogs and launch
remain owned by HubApplication/Controller. Headless widget tests cover the actual
header/search geometry in both languages and four DPI scales; screenshot and real
window interaction comparison remains a manual check, not an automatic-test claim.

## Recent project rows

Projects now uses a scrollable, fixed-height card list rather than the former
multi-column 236px grid. Infernux's `_ProjectCard` is the visual reference: 72px
height, 6px inter-row gap, 12px left/8px vertical/10px right padding, 12px column
spacing, 2px between name and path, and 4px reserved on the list's right edge.
Names use 15px and paths 12px text. The right metadata column retains Nexus's
required Editor version and cached availability/validation state. Nexus keeps an
explicit Open button in addition to the reference's 38x32 action menu.

Name/path truncation respects UTF-8 boundaries; hovering the body shows full name,
path, Editor version and status. A single ProjectUuid controls the selected border;
selected overrides hovered/pressed, with no delayed outgoing selected ring.
Row-body hit testing excludes Open and menu controls. Double-clicking the body
launches once; a second release of a double-click on Open is suppressed. Right
click and the action menu retain Open, Show in Explorer, Copy Path, Locate Project
for unavailable paths, and Remove from List. Remove still deletes only the history
record. Version resolution, UUID deduplication and path validation remain in the
existing Controller/Application/background jobs, never in row drawing.

`VisibleProjectRows` uses ImGuiListClipper with a fixed 78px stride. Only submitted
rows convert paths to UTF-8 and build draw commands. Tests exercise an empty list,
10,000 records at multiple scroll positions, long Chinese names/paths, missing
project Open suppression, disjoint hit regions and duplicate-open gestures. This
is headless geometry/interaction coverage, not proof of actual window appearance;
users must screenshot-review both languages and test Locate/Remove in the Hub.

## Create Project dialog

The dialog follows the local NewProjectView's header/form/footer hierarchy, without
its Python/runtime dependencies. It uses 560px default width, outer 28x26 padding,
4px header text spacing, a bordered form with 20x18 padding, 16px field groups,
7px label/input gaps, 38px inputs and an 8px location-chooser gap. Nexus retains
Name, Location, Editor Version, Template, final root/file path preview and the
open-after-create preference. The form scrolls independently; the Cancel/Create
footer stays outside it, right aligned, with 88px minimum width and 36px height.
Dialog height is bounded by the available viewport rather than clipping the footer.

Cached validation results carry a presentation-only field identity: name errors
appear near Name, missing/duplicate destinations near Location, missing Editor
near the version combo, template errors near Template, transaction errors near
the preview. The drawing code does not call ProjectCreationService, load projects
or inspect paths. Existing Windows name normalisation (including reserved names)
is unchanged and its warning/final path remains visible. Same-frame edits wait
for the next validated preview before Create can dispatch. No Editor and running
creation disable Create; running creation also disables edits and cancellation,
preserving the existing transaction policy.

Tests cover valid Create, invalid input, Cancel without Create, no Editor, UTF-8
names/paths, field-error mapping, visible footer and button geometry at four DPI
scales in both languages. Existing service/job tests cover actual publication,
failed transactions, Chinese paths and duplicate destinations. The Windows folder
picker retains the Hub HWND owner; actual picker z-order and a real manually
created project still require user testing, not a headless-test claim.

## Installs page

The actual local InstallsView supplies the visual hierarchy: title/subtitle left,
Locate then Install on the right (36px height, 90/130px minimum widths, 8px gap),
then a runtime information surface, then a separate scrollable version list.
Nexus's environment card reports cached valid Editor count, managed installation
root, registry path and real install/uninstall task progress/failures. It does not
claim to inspect .NET, install Python, or offer a fake online runtime installer.
Active tasks take precedence over retained failures in the two-row task summary;
the existing Background Tasks system continues to own full progress/cancellation.

Version rows are 64px tall, spaced by 6px, with 16x10 padding, 14px columns and a
38x32 action menu. They show actual version/build identity, platform/architecture,
cached byte count, path and distinct Pending/Available/Missing/Damaged states.
Long UTF-8 fields are truncated and retain tooltips; validation error detail is
available on the state tooltip. Rows are plain items/draw commands, not nested
scroll windows. Only the version list scrolls; fixed-stride clipping submits visible
rows. No installation-directory scan or filesystem validation runs in drawing.

Show in Explorer, Copy Path, development registration, Remove from List and managed
Uninstall keep the existing HubUiActions and service semantics. Remove does not
delete the installation. Uninstall is offered only for managed records and keeps
the existing confirmation/safe background service. Version-conflict dialogs remain
unchanged. Registry-driven data, ZIP installation and local import are not replaced.

Headless tests exercise empty, available, missing, damaged, unchecked, installing,
failed and 1,000-version states, both languages and 100/125/150/200% scales; they
verify header button intents and absence of per-row scrolling child windows.
Actual ZIP import, Explorer, uninstall confirmation and screenshot appearance must
still be manually checked in the Hub.

## Settings page

The local SettingsView's title/subtitle and grouped cards guide the presentation.
Nexus uses five content-sized cards: Language, Appearance, Editor installations,
Hub Update and About. Card padding is 20x18, internal spacing 12px, label spacing
6px and group spacing 18px. Language/theme controls sit beside their descriptions
at normal width and stack below them when space is limited. There are no nested
card scrollbars; the page itself scrolls.

Real settings remain Chinese/English, Dark/Light and automatic Editor scanning.
The managed installation root and version registry path are shown from cached
application state, with full-path tooltips. Open folder, Rescan and development
Editor information retain existing callbacks. Hub version and current Editor
remain visible. Hub online update is explicitly unsupported, with no check-update
button or copied Python runtime settings.

Language/theme changes persist through HubApplication and apply on the next
frame. Initialization restores the saved theme instead of forcing light. Theme
application precedes backend NewFrame and uses the palette for framebuffer clear,
root, child and popup backgrounds. Windows native titlebar intentionally keeps
the established light-chrome policy; theme switching does not recreate the window
or change drag, resize or file-dialog ownership. Settings saves use a temporary
file and atomic replacement; unsupported versions or malformed data report a
warning and fall back to defaults.

Tests cover save/reload (including Chinese paths), next-frame changes, malformed
settings, localization completeness, card geometry and actual current-frame
background draw colours through repeated dark/light changes at 100/125/150/200%
DPI. All 15 Hub CTests and NexusHub Debug build pass. These are headless tests,
not screenshot or native-window proof: users must still check visible theme
transitions, long translated text, restart persistence, titlebar drag/resize and
Windows file-dialog stacking on their monitor.

## Discussion page — historical, removed 2026-10-09

The local DiscussionView supplies only the page/hero hierarchy: 32x30 outer
padding, title and subtitle, then a content-sized hero with 30x30 padding,
26px brand/copy gap and 8px copy spacing. Nexus draws its own text brand rather
than copying the reference's glyph, wording, images or address. The hero shows
Nexus community identity, an explicit not-open status and an explanation that
no official destination has been confirmed. The final information region reserves
space for a future confirmed link; there is no clickable community button, URL,
network request or new service. Navigation remains the existing Discussion entry.

Copy wraps and the brand stacks above it at narrow widths. Sizes and surfaces
come from HubTheme; both languages and dark/light modes use existing fonts and
palette. Headless tests exercise navigation away/back, wide/narrow content,
theme-stack restoration and translated content at 100/125/150/200% DPI. This
does not claim screenshot parity or a functioning community backend.
