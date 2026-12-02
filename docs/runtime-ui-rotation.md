# Runtime UI 2D rotation — 2026-10-09

## Inspection and scope

Before this change, UIRect had no angle and layout, hit testing and Vulkan UI
vertices were axis-aligned. GameObject Transform rotation was not a complete
Runtime UI rotation contract. An editor handle alone would have been incorrect.

Reference inspection covered Infernux `ui_editor_panel.py`,
`inx_ui_screen_component.py` and `InxScreenUIRenderer.cpp`: gesture capture,
rotated corners and vertex transformation. No source was copied. SenTwin uses its
own Rect Pivot, shared C++ geometry and independent Vulkan Runtime UI pass.

## Shared contract

`UiRectData::rotation_degrees` is a finite local angle around Rect Pivot; positive
angles are clockwise in downward-positive UI Y. Logical anchors and sizes remain
unrotated. Parent/child rigid transforms compose. Actual corners and convex
ancestor clip polygons drive drawing and hit testing; axis-aligned bounds are
only coarse rejection. Clipped texture UVs are resolved in local coordinates.

Image, texture and glyph rendering share this geometry. Game View and SenTwinPlayer
share RuntimeUIRenderPass; UI Editor preview, selection outlines and hit testing
use the same layout result. No model visibility, Chunk, LOD, Meshlet or Hi-Z list
is involved. GPU resources continue to follow the existing frame lifetime.

Scene and Prefab save optional `rotation_degrees`; old files default to 0 without
a format-version change. Snapshot/clone/duplicate retain the angle. Inspector uses
UIRectRotation in ComponentPropertyRegistry and the normal property command and
Undo/Redo transaction path. Play authoring snapshots retain the original angle.

## Verification and limits

The real Vulkan readback regression records the production UI pass for solid
Image, textured Image and glyphs at 0, 90 and 37 degrees. Nine cases passed against
CPU geometry/atlas sampling with synchronization Validation enabled and zero
Validation errors. Two missing Steam layer JSON paths were reported separately
as environment loader diagnostics. Waiting/readback belongs only to this test.

Unit regressions cover nested rotation, clipping, hit testing, glyph geometry,
Scene/Prefab round trips, old Scene defaults and property Undo/Redo. Interactive
Editor and packaged Player appearance remain manual checks, not inferred from
unit tests or GPU readback.

SenTwinEditor and SenTwinPlayer Debug builds succeeded. All 11 rebuilt related CTest
targets passed, including the actual Vulkan test (not skipped).

Rotation handles are not implemented. Rotated elements, including inherited
rotation, are selectable and editable in Inspector. Axis-aligned mouse move and
resize gestures are disabled for them pending a separately validated tool step.
No World Space Canvas, complex layout or animation was added. The clipped-quad
triangle fan is an MVP, not optimized UI batching or allocation-free polygon work.

## Manual acceptance

1. Create Canvas with Image, Chinese Text and Button; compare UI Editor and Game
   View at 0, 90 and 37 degrees through the Rect Inspector.
2. Rotate a parent and child; check inherited orientation and clipping. In Play,
   click inside the visible Button and outside its polygon but inside its bounding
   box; only the first should hit.
3. Undo/Redo, duplicate, save/reopen Scene and save/instantiate Prefab; check angles
   and stable object identities.
4. Play/Stop must restore authoring angles. Check the Scene in a newly built Player
   before accepting packaged-runtime appearance.
