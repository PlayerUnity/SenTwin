# Selection outline repair — 2026-10-23

## Occluded selection silhouettes — 2026-12-07

The Scene view composites the exterior of the complete selected mask. Its
coverage respects material alpha and includes selected surfaces behind scene
geometry. The two-pixel kernel draws around real openings and keeps overlapping
selected ranges as one silhouette. The mask and depth diagnostics still compare
selected fragments with Scene depth.

The Vulkan regression compares the full outline image with a blocker behind
the selection, crossing its silhouette, and covering it completely. It also
checks selection isolation and clears the outline on deselection.

## Occluder boundary follow-up — 2026-12-02

Selecting a large surface such as Ground used to outline the holes cut into its
visible mask by unrelated foreground objects. The existing mask now stores
visible selected coverage in R and all alpha-accepted selected coverage in G.
Its private depth picks the closest selected fragment. The composite uses only
R as a seed and draws only outside G, so a hidden region is neither a seed nor
a destination. Actual geometry or alpha-cutout holes still have an edge. This
uses the existing mask attachment, depth tolerance, two-pixel kernel and passes;
it does not change picking, resize/retirement, or Scene state. Diagnostic mask
and depth modes keep their previous visual meanings.

`SenTwinSelectionOutlineValidationTests` runs the production mask and composite
on Vulkan, with a foreground depth blocker, the same blocker behind the selected
surface, a genuine aperture, overlapping selected ranges, and full occlusion.

## Historical transform repair: confirmed cause and minimal change

The previous [diagnosis](selection-outline-diagnosis.md) established missing mask
coverage, not its unique underlying cause. This round added a `depth` diagnostic
view before changing the transform calculation. It paints depth-accepted selected
fragments green and fragments rejected by the **unchanged** Scene-depth comparison
red. It bypasses that discard only in this explicit diagnostic view; normal,
mask and outline modes keep the visibility/alpha rules.

An independent fixture copied the already imported CCCCCCC terrain artifacts; no
original source/project was reimported. Its world bounds are approximately
`[34777,-12511,33118]..[41553,-12429,40132]`. At a fixed camera
`[38165,-12400,38000, yaw=0, pitch=-0.3]`, selected terrain was predominantly rejected
by the old mask depth comparison, although the main pass displays the surface.
A farther camera did not show the same rejection. This is now direct GPU diagnostic
evidence, not a guess based on the file name or numerical precision in general.

`shaders/mesh.vert` transforms local position to world position on the GPU, then
evaluates `ubo.projection * ubo.view * world_position`. The old selection path
instead multiplied a CPU-precombined `P*V*M` by local position. At these large
coordinates the mathematically equivalent expressions produced observably different
raster/depth values. Only the selection path was changed:

- `VulkanRenderer::record_scene_objects_pass` lends its **same current camera
  descriptor** to `VulkanSelectionOutline::record`.
- `VulkanSelectionOutline` explicitly binds set 0 each pass/command buffer. Its
  96-byte push constant now contains the model matrix, not a recombined MVP.
- `selection_mask.vert` reads the main camera UBO's view/projection prefix and
  uses the main shader's same world-position / clip-position arithmetic sequence.
- Fragment depth epsilon remains `0.000002`. No depth bias, blur, temporal smoothing,
  refresh throttling, extra demand/cache pipeline or forced high-detail load was added.

The main mesh shader, materials, camera and normal rendering calculation were not
changed. Existing selected geometry, alpha handling, LOD indices, union-mask order,
visible-only policy and ModelNode traversal remain as before. No new GPU ownership
or frame-slot allocation was introduced; the camera descriptor is synchronously
borrowed from the pass that already owns it and uses its existing fence discipline.

## Actual before/after evidence

Project: `build/selection-repair-20261023/SelectionRepair.project`;
Scene: `Assets/scenes/selection.scene`; isolated user data:
`build/selection-repair-20261023-userdata`. Debug, RTX 3060 Laptop GPU,
single Scene view, 1280x720 render target, 1920x1032 window. Test Scene was authored
as a new fixture; no save/reimport of the user's original project was performed.

Evidence under `build/selection-repair-20261023/evidence/`:

| Evidence | Actual result |
| --- | --- |
| `depth-grazing-before.png` | Old CPU-combined transform, same camera; substantial red rejection |
| `depth-grazing-after.png` | Main-camera UBO + matching GPU arithmetic; same-size capture becomes green |
| `composite-after.png` | Actual textured Scene with final orange outline; the tested interior no longer has the dense false yellow boundary |

`tools/CompareSelectionDepthDiagnostic.ps1` compares the documented terrain-interior
probe `(600,200,665,260)` in those two real screenshots. It checks matching window
dimensions, requires a substantial before failure, no remaining red in the probe,
and restoration as green coverage (not disappearance of the terrain).

| Probe pixels | Before rejected / accepted | After rejected / accepted |
| --- | --- | --- |
| 172,900 | 172,900 / 0 | 0 / 172,900 |

This probe is below toolbar/gizmo overlays, not an outline baseline with error
pixels masked away. It establishes this terrain's interior depth-coverage recovery;
it is not a complete-image quality score or continuous video/bit-exact GPU readback.
The image comparison is a rendering-diagnostic verification, not a CPU command test
being presented as real UI dragging or continuous WASD input.

Trace before: `Logs/SenTwinEditor-20261023-172812.log`; matching-transform observation:
`Logs/SenTwinEditor-20261023-173918.log`. Both use the same fixed scene/camera and
published two-chunk draw list. No strict FPS improvement is claimed; this round
tests correctness, and background activity / test builds were not performance-isolated.

## Separate synchronization finding (shared-code impact)

Synchronization Validation found `SYNC-HAZARD-WRITE-AFTER-WRITE` at frame reuse before
the model was ready. It must not be described as the proven cause of the yellow
lines. Expanding offscreen dependencies did **not** remove the report; that trial
was reverted, retaining the pre-existing worktree changes to that file.

Inspection then found that `VulkanSwapchain::create_render_pass` uses a single depth
image for all swapchain framebuffers. Its incoming dependency covered EARLY tests
with zero source access, missing the preceding frame's LATE-test attachment store.
Even `DONT_CARE` storeOp and `UNDEFINED` initial contents do not remove write ordering.

The separate shared-code correction adds LATE_FRAGMENT_TESTS and
DEPTH_STENCIL_ATTACHMENT_WRITE to that incoming dependency. It changes synchronization
only: no attachment format/content policy, rendering shader, ownership, scheduling,
queue allocation, per-frame global wait or `vkDeviceWaitIdle` was added. The failed
offscreen-only experiment remains recorded in `evidence/final-sync-validation.log`;
it is not counted as a passing run.

## Width, scopes and limits

- Width remains explicitly **2 Scene raster pixels**, using integer mask texels
  and the existing circular dilation kernel. It is not world-space width or a
  normalized-UV fraction, so changing target resolution does not enlarge its texel
  radius. The mask is recreated with Scene extent under the existing completion
  boundary. No thickening was used to hide coverage errors.
- Scaling the whole Scene image (letterboxing/fixed-render-resolution diagnostics,
  DPI/external display scaling) can scale those pixels on the desktop. This change
  does not claim an independently guaranteed two physical-desktop-pixel stroke at
  arbitrary image scaling. High-DPI/resize perceptual consistency remains a manual item.
- All selected included draws still contribute to one union mask before outlining.
  Valid holes/islands are not erased. Existing CPU tests exercise identity, node
  descendants, union/no-seam and mask-hole-to-interior-edge behavior.
- ModelNode filtering and picking IDs were not changed. The fixture's benchmark
  selection override selects the whole terrain; selecting a ModelNode in its UI
  while that override is enabled is **not** a ModelNode GPU scope acceptance test.
- Hard binary edge aliasing can still produce normal subpixel edge crawl while
  moving. This is not a claim of complete Unity-like antialiasing or temporal quality.
- Negative/nonuniform scale, occluders/real holes, source-node-only scope, real WASD,
  high-DPI, resize, LOD transitions and multi-frame replacement combinations need
  the user's ordinary Editor acceptance, without benchmark selection overrides.

## Verification status

- SenTwinEditor Debug build successful after transform correction; final shared
  synchronization correction also built successfully.
- Related Debug CTest: SelectionOutline, LodResidencyController, GpuMeshResidency,
  ViewRenderPolicy — **4/4 passed**. They do not replace the GPU screenshots.
- Vulkan Validation and Synchronization Validation actually enabled in Debug;
  before-fix synchronization failure retained. Final run is recorded separately
  in `evidence/final-swapchain-sync-validation.log`: final 30-second moving-camera
  run exited 0, with **0 Validation Error / SYNC-HAZARD / VUID messages**. Model
  rendering and the selection pass ran; this was not an empty-view validation.
  Project Trace `Logs/SenTwinEditor-20261023-181135.log` records selected frame 1
  through 6,106, 5,969 camera-signature changes, two chunk draws, unchanged selected
  draw-set/resource signatures and target generation 2. This is bounded Trace
  evidence, not a claim of visual inspection of every frame or real WASD injection.
  At shutdown the run also emitted `Object rename failed: Hierarchy target or scope
  is unavailable`; this non-Vulkan warning was retained and is not classified as a
  passing rename regression. Hierarchy was not changed as part of this repair.
- Release compile was attempted but linking was blocked by the still-running old
  `SenTwinEditor.exe` (pid 27132, LNK1104). Do not use that old process to judge this
  fix. No process was force-killed and no unsaved user test Scene was discarded.
  At the resumed closeout the same process was still present; Release remains
  unlinked. The user's requested Debug executable is updated and usable.

## Manual acceptance (ordinary Editor, diagnostic environment unset)

1. Open CCCCCCC terrain, select owner; compare distant and close/grazing views.
2. Hold right mouse + WASD and rotate; verify outline follows without internal yellow
   tearing. Static camera should remain stable. Check real holes/disconnected pieces.
3. Select source ModelNode and unrelated owners; scope must not expand or persist.
4. Check an unselected occluder, negative scale, and resize/high DPI; report residual
   edge crawl separately from large coverage gaps. Test near/far LOD transitions.
5. Deselect, switch Scene/Game, undo a transform and close normally; no stale overlay
   or new Validation errors. Do not save test edits unless intended.

The fixed executable must be rebuilt/closed/reopened; an already running old Editor
does not reload new shader/pipeline binaries automatically. Pause after this round.
