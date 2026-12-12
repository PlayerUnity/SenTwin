# Editor visual surface hierarchy

## Dark theme and editor controls — 2026-12-12

| Role | sRGB |
| --- | --- |
| Dock gutters, inactive tabs and title bars | `#141518` |
| Workspace and main menu | `#1E2024` |
| Active tabs, buttons and component headers | `#282B30` |
| Neutral hover | `#32363D` |
| Recessed fields and input outlines | `#16181B` / `#2B2F36` |
| Selection and accent hover | `#3A6EA5` / `#4882BF` |
| Primary and secondary text | `#E2E5E9` / `#8A919E` |

`EditorTheme` scales padding, corner radii and field outlines with DPI. Window
and child panels use the dock gutters for separation. The main menu shares one
row with centered playback controls and the right-aligned playback state.
Narrow windows consolidate the menus under Menu. The Scene tab carries the
unsaved indicator.

The Scene tools float over the image in a fitted capsule with a 6 logical px
radius, 86% workspace fill and a 1 logical px `#383D47` outline. Tools wrap in
narrow viewports. Inspector component headers span the row, with Transform Reset
next to its component menu. Transform fields reserve 36% for labels and use
three decimal places and 3 logical px axis markers (`#A63A3A`, `#3A8E54`,
`#3A6EA5`). The axes stack when the panel is too narrow for three readable fields.

## Editor window brand — 2026-10-19

Visible native window title: `SenTwin`. Windows title-bar/taskbar/Explorer icon
uses user-provided artwork embedded as `application.ico` with seven resolutions.
Executable/namespace/API names remain SenTwinEditor / SenTwin; no Scene or project
format changes. Hub sidebar keeps its original logo; independent startup splash
branding is separate.

## Scene environment and captured default — 2026-10-19

The user's open layout was inspected before closing the Editor normally. Its
session remains intact (`Script Review.scene`, project UUID
`de385e9d-87c1-4e6c-8946-920010e716c8`); no Scene data was changed.
The default dock topology is now full-height Inspector on the right, with
Hierarchy and Scene/Game above Project/Console on the left. Proportions are
captured from the observed 1280 x 654 dock area (Inspector 369 px, Hierarchy
333 px, bottom 351 px), centralized in `SceneViewPresentation.h` and scaled
to available space. Existing session layouts take precedence. Window → Reset
Layout explicitly applies the new default without deleting session files.

Scene alone uses a Unity-inspired neutral environment: blue sky, pale cyan
horizon with a narrow transition, warm-gray lower hemisphere and lower-contrast
antialiased grid. Designer sRGB sky colors are decoded to linear, then composed
through the existing UNORM view texture and sRGB swapchain. This is an editor
background, not geometry, lighting, fog or a new sky asset. The existing Game /
Player sky branch is unchanged. Scene-mode is explicitly pushed before every
sky draw; grid visibility does not control the environment mode.

Scene RMB + wheel keeps the existing exponential speed steps and 0.1–80 units/s
limits. A non-interactive central HUD shows the multiplier relative to the
initial 2.5 units/s (1x) for one second after adjustment. It uses routed Scene
input, respects input blocking, clips to the viewport and scales with DPI.
Focus-object speed adjustment and Shift's existing temporary 3x boost remain;
the HUD reports the configured base speed, not Shift boost. No scene serialization
or Undo changes are involved. Real RMB+wheel interaction requires manual review;
headless tests only cover speed mapping, limits and captured layout proportions.

Debug build passed, as did `SenTwinEditorThemeTests`,
`SenTwinEditorSceneManagementTests` and `SenTwinViewRenderPolicyTests` (3/3).
A fresh-session real Editor launch using the independent `DropReview.project`
showed the new dock topology and sky/ground colors at 1920x1009. The startup /
render log `build/model-drop-review-20261018/Logs/SenTwinEditor-20261019-112547.log`
enabled Vulkan Validation and contained no error/VUID at the time of inspection.
Automatic UI actions stopped after user activity was detected. Reset-menu click,
RMB+wheel HUD, horizon/grid at varied camera pitches, other DPI and shutdown are
not claimed as real-interaction acceptance; the test Editor was left open.

The shared context-menu/picker interaction layer added on 2026-10-17 is documented
in [Editor menus and pickers](editor-popup-and-picker.md), including manual acceptance
and limitations. It reuses the surfaces below rather than defining a separate palette.

## Unity-inspired dark surfaces — 2026-10-16

Reference: the user-supplied Unity 2022.3 Editor screenshot. This is a visual
hierarchy adaptation to the existing C++/ImGui Editor, not a pixel-identical
reimplementation, replacement docking framework or Unity asset redistribution.

| Surface / role | sRGB color | Usage |
| --- | --- | --- |
| Application base | `#202020` | Dock host, empty docking area |
| Panel content | `#383838` | Hierarchy, Inspector, Project, Console and child regions |
| Tab strip | `#2B2B2B` | Inactive tabs; selected tab joins panel content |
| Toolbar | `#414141` | Main menu, playback toolbar, bottom status strip |
| Raised section | `#454545` | Table headers and section surfaces |
| Input / button | `#2A2A2A` | Recessed fields, normal button surface |
| Hover / pressed | `#505050` / `#5B5B5B` | Neutral interaction feedback |
| Popup | `#424242` | Context menu, tooltip, floating menus |
| Border | `#242424` | Thin separators and control edges |
| Selection / accent | `#2D5B87` / `#3A79BB` | Object/asset selection; keyboard focus/checkmarks |
| Text / secondary | `#D2D2D2` / `#999999` | Primary and secondary labels |

Colors and dimensions live in `EditorTheme`, not per-panel hardcoded palettes.
The existing Vulkan ImGui pass targets an sRGB swapchain: theme sRGB colors are
decoded to linear once when initializing the static palette. No model shader,
scene lighting, RenderTarget or Runtime UI color semantics are changed.
ImGui's packed vertex-color quantization can cause small displayed differences.

Panel/tab corners are square. Fields use one-logical-pixel rounding, docking
separators one logical pixel. Existing padding, panel geometry, content scale,
fonts, window IDs and saved Dock layout are retained. Applying the theme twice
does not compound DPI scaling. Error/warning severity and asset-type colors
remain semantic; the Project panel no longer uses a separate red selection.

Console selected rows use blue independently of neutral alternating-row fill.
Playback/Scene tool buttons and Console toggles use theme colors without
changing their callbacks. Only editor chrome is styled: Scene/Game images,
Runtime UI, Player, input routing, Undo and project asset data are unaffected.

## Verification

`SenTwinEditorThemeTests` checks surface mapping, linear/sRGB transfer, shared
selection, control states, repeated DPI application and headless ImGui geometry
at 100/125/150/200%. Asset-grid and Console tests remain separate regressions.
Headless tests do **not** prove real Vulkan appearance or pixel parity.

Debug build and the four targeted CTests (theme, Console, Project panel state,
asset grid) passed on 2026-10-16. A real Editor was launched against the isolated
`build/editor-theme-review` project with a separate user-session directory.
At 100% DPI / 1920x1009 swapchain, the panel surfaces and Project blue selection
were visually inspected. The startup log contains no Validation Error / VUID.
Further automated input was stopped when user activity was detected. Inspector
interaction, menu appearance, docking, Play/Stop, shutdown and real multi-DPI
review are not claimed as completed acceptance.

Manual review: open Hierarchy/Inspector/Project/Console, check selected versus
hovered rows, nested child backgrounds, active/inactive tabs, text fields,
right-click menus and the status strip. Resize/dock/undock panels and confirm
the existing layout is preserved. Check Play/Pause/Stop and Scene/Game images
without saving test scene changes. Compare against the reference at equal DPI.
