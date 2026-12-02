# Scene View selection mask / outline diagnosis — 2026-10-23

Follow-up: [evidence-based transform repair](selection-outline-repair.md) records
the subsequent depth-rejection A/B experiment and repair. The conclusions below
are the earlier diagnosis-stage findings, not the final repair status.

## Scope and result

Diagnosis plus opt-in visualization/Trace only. No outline/depth tolerance, LOD,
visibility, model loading, main material, camera, retirement or EditorLayer/Inspector
algorithm was changed. The worktree already contained 993 entries at entry; these
are not a clean baseline and were not reset, staged or committed.

**Confirmed immediate failure:** the selected terrain's mask coverage is incomplete
relative to the same-camera normal image. The outline shader will outline the missing
coverage as well as the true silhouette. **The underlying reason for that missing
coverage has not yet been isolated to one shader calculation or GPU submission.**
Do not describe the CPU/GPU matrix evaluation difference as a proven root cause.

Every-frame mask rendering is expected. Unity implementation details are not assumed.
This is not a finding that the mask should stop refreshing.

## Actual chain and semantics

1. `EditorSelection::select/select_model_node` (`src/editor/EditorSelection.cpp`)
   holds stable owner and optional ModelNode identities. `EditorLayer.h` selection
   accessors and `ImGuiLayer::selected_game_object_id/selected_model_node_index`
   borrow those values; the outline does not keep a second Scene selection.
2. `Scene::extract_render_data` (`src/scene/Scene.cpp:1656`) extracts/updates model
   RenderProxy data. `VulkanVisibilitySystem::build_visible_draw_list`
   (`src/rhi/vulkan/VulkanVisibilitySystem.cpp:892`) reads proxy nodes, mesh bindings,
   active state, bounds, frustum, residency and the selected LOD into `VisibleDrawList`.
3. `VulkanRenderer::record_scene_objects_pass` (`src/VulkanRenderer.cpp:5288`)
   renders background, primitives and `VulkanModelDrawPass::execute`, then the grid.
   It ends that render pass and invokes `VulkanSelectionOutline::record` for Scene
   only (`:5569`). Game View has no such selection overlay. Only the primary owner
   is passed today; this pass does not implement a multi-selection union.
4. `VulkanSelectionOutline::record` (`src/rhi/vulkan/VulkanSelectionOutline.cpp`)
   filters chunks/legacy nodes by owner and, for a ModelNode, walks parents to include
   only the selected node and descendants. It clears **one shared mask** and draws
   all matching ready primitives/chunks/legacy submeshes into it before compositing.
   It retains no Scene/Component pointer beyond the synchronous record call.
5. `shaders/selection_mask.vert` uses CPU-precombined MVP;
   `shaders/selection_mask.frag` rejects fragments behind Scene depth using
   `gl_FragCoord.z > sceneDepth + 0.000002`, then applies material alpha tests and
   writes white. Thus the current policy is **visible-only**, not x-ray/occluded
   outlines. The tolerance can admit nearby hidden surfaces; no policy change was made.
6. `shaders/selection_outline.frag` discards pixels inside the mask and uses a
   radius-2 circular maximum over surrounding mask texels. It outputs solid orange
   `(1,.38,.04,1)` at outside pixels. `record` composites it into the existing Scene
   target with `load_render_pass`; later ImGui presents that target in Scene View.

Whole-owner selection should mean the union of that owner's included meshes, not
an outline per triangle/Mesh/Chunk. Real holes and disconnected islands can have
interior silhouettes. No code was added to erase all interior contours. ModelNode
subselection must not expand to the owner; the primitive MeshRenderer path currently
matches owner only, so a hypothetical owner with both rendering representations
needs a separate scope test (not established as the cause in this terrain).

## Ten checks

| Check | Source evidence / remaining qualification |
| --- | --- |
| Wireframe or per-chunk edges | Mask pipeline is TRIANGLE_LIST + FILL, no culling; all draws share one mask, one final composite. No geometry-edge/wireframe path here. |
| Wrong input | Outline samples mask binding 0, not Scene color, material RGB or a generic depth-edge filter. Scene depth is used only for visibility rejection in mask binding 1. |
| Camera / transform / extent | Main UBO and record-time VP come from the same EditorCamera and offscreen aspect (`update_camera_uniform_buffers`, `record_scene_objects_pass`). Viewport/scissor are `(0,0,width,height)` in both. Main `mesh.vert:54-55` evaluates model-to-world then P/V on GPU; mask CPU precombines P/V/model. Mathematically equivalent, not guaranteed bit-identical. Frame-order changes/resize still need stress verification. |
| Depth / culling | Conventional 0..1 projection, clear depth 1, main LESS vs mask-owned depth LESS_OR_EQUAL plus explicit Scene-depth epsilon; neither main model raster nor mask enables depth bias. Main can backface-cull; mask is double-sided, including mirrored transforms. This difference plus near=.1/far=100000 is a risk, not yet a measured cause. |
| LOD / chunks / readiness | Both start from the same `VisibleDrawList` and chosen `draw.lod`; mask revalidates ranges. Main then uses static batches, instances, meshlet culling/Hi-Z or indexed fallback; mask directly draws full selected chunk indices. Actual executed coverage can differ even with equal CPU lists. No per-frame readback proving their equivalence exists yet. |
| Clear / frames in flight | `VulkanOffscreenRenderTarget::create_render_pass` CLEARs color/depth; record supplies black/1 clear values each invocation. No selection/no matching draws skips overlay (not a stale-mask composite). There is one mask, not a frame-slot array. Sharing alone is not proof of a race. |
| Layout / synchronization | Mask color ends SHADER_READ_ONLY; Scene depth is sampled READ_ONLY; Scene composite LOAD restores attachment usage. External dependencies cover shader read to attachment write and attachment write to shader read (`VulkanOffscreenRenderTarget.cpp:156-182`). All are submitted to graphics queue. Resize waits all view fences, recreates and rewrites descriptors (`wait_for_view_texture_users`, `resize_after_gpu_completion`). No new resources/barriers/retirement were introduced. Synchronization Validation was **not run** in this observation; no claim that all GPU hazards are excluded. |
| Sampling / resolve | Same Scene/Mask extent; both sample count 1, no MSAA resolve. Mask/depth use NEAREST and integer `texelFetch(gl_FragCoord.xy)`; outline bounds-checks neighbor coordinates. Hard 0/1 coverage and hard 2-render-pixel dilation have no coverage antialiasing; ImGui can subsequently scale the Scene texture. |
| TAA / jitter | No TAA/jitter application found in this camera/shader/Scene recording chain. No temporal history in this outline. This is an audited path finding, not a statement about external postprocessing. |
| Grazing / distant / large coordinates | Can amplify depth quantization, arithmetic and raster-edge differences. Actual model coordinates, rejected-fragment depth deltas and near/far sensitivity were not measured; do not infer them from terrain texture. |

## Actual reproduction and evidence

- User identified `C:/Users/HongMilo/Desktop/CCCCCCC.fbx` (5,467,520 bytes).
  Read-only source SHA256 starts `2B0C0D2B2610AA483ABA370D4A4B97AB9D1DAB17758`;
  the copy in the fixture Source directory was checked identical.
- Independent project: `build/selection-diagnostics-20261023/SelectionDiagnostics.project`;
  isolated LOCALAPPDATA: `build/selection-diagnostics-20261023-userdata`.
  The user opened/imported the model into this test Editor; the original model/project
  was not reimported. Test Scene remained in-memory Untitled, not saved by the agent.
- Release Editor, RTX 3060 Laptop GPU, actual ImGui Scene View. Render extent 865x379,
  full window screenshot 1920x1032. Identity Transform, whole-owner selection
  `87ebd82e-eb6a-1e00-bb79-ac27959bfc0a`, node UINT32_MAX, model Render Ready.
- Trace `build/selection-diagnostics-20261023/Logs/SenTwinEditor-20261023-165840.log`:
  64 limited reports over 17:00:34–17:01:37, 38,458 recorded selected frames.
  Motion/frustum changes initially produced 1/2 chunk draws. From 17:01:21.971
  (frame 27,126) through 17:01:37.976 (frame 38,458), camera signature, two-chunk
  set signature, resource/transform signature and target generation 4 were unchanged;
  cumulative change counters did not advance. Loading=false. This does not log
  every pixel or prove every main-pass meshlet was submitted.
- `evidence/mask-a.png` (17:02:26), `mask-b.png` (17:02:42): model region
  x=[501,1363), y=[190,465), 237,050 pixels, **0 differing pixels** by exact RGB
  comparison. Toolbar/gizmo/status text are outside this comparison region. These
  are two real presentation screenshots, not continuous GPU readback or a measured FPS test.
- `evidence/normal-unselected.png` (17:04:09): selection cleared without moving the
  camera; the normal textured terrain reaches farther down than its corresponding
  raw mask and does not show the mask's black notches as empty geometry. This
  establishes a coverage discrepancy; it does not yet identify which rejected
  primitive/depth value causes it.
- Fixed-camera observations were stable. The user's moving-camera symptom and the
  observed mask deficit support a coverage-first investigation, **not** a claim of
  random static-frame flicker, proven z-fighting, or proven GPU-resource race.

## Diagnostic controls (startup-only, no Session/Scene/Undo changes)

`SENTWIN_SELECTION_VIEW=mask`: replace the Scene image with the actual mask's
black/white values. `outline`: same existing edge calculation, orange on black.
Unset or `composite`: normal Scene plus outline. The final Scene texture can be
scaled by ImGui; this viewer is not a raw image-memory export. A selection and
at least one matching draw are required; otherwise normal Scene is shown.

`SENTWIN_SELECTION_TRACE=1`: file-only TRACE, maximum 1 summary/second and 64
summaries per outline object lifetime, initially at most 16 chunk detail lines.
It records selected ID/node, counts, selected ordered draw/LOD signature,
resource-identity/range-generation/transform signature, camera signature, extent
and local target recreation generation. Hashes are diagnostics, never validity/cache
keys; changes may include order changes or selection, not necessarily LOD changes.
Resource/transform changes are combined and can also follow a draw-set change.
Tracing stops after the cap; no logs then does not imply frozen rendering. No
unbounded samples, persistent GPU handles or readback waits were added.

Example (use an existing project; do not start a second Editor on the same project):

```powershell
$env:SENTWIN_SELECTION_VIEW = 'mask' # or outline / composite
$env:SENTWIN_SELECTION_TRACE = '1'
& './build/sentwin/Release/SenTwinEditor.exe' --project '<existing file.project>'
Remove-Item Env:SENTWIN_SELECTION_VIEW, Env:SENTWIN_SELECTION_TRACE
```

Startup-only means switching modes requires a normal close/relaunch; save only
your own intended changes. The current test Editor may still contain the user's
unsaved diagnostic Scene. Do not force-close it or save it automatically.

## Minimum next isolation / repair boundary

1. Capture Mask vs main executed geometry/depth for the **same frame**, identifying
   depth-rejected fragments and actual LOD/index ranges. Compare vertex clip/depth
   calculation without changing normal rendering. A controlled indexed-vs-meshlet
   diagnostic is evidence gathering, not permission to permanently disable a feature.
2. If depth disagreement is confirmed, repair only selection transform/depth
   consistency. If executed geometry differs, align selection to that real geometry.
   Do not blindly increase epsilon, remove visibility tests or delete internal edges.
3. Only after correct coverage, separately evaluate hard-edge aliasing/line-width
   quality. No temporal stabilization or refresh throttling was implemented here.

Keep main material effects, LOD policy, Initial Coverage, Hi-Z recovery, negative
scale semantics, GameObject/ModelNode picking IDs, command/history and GPU retirement
unchanged. Needed for exact original reproduction: original project/Scene, saved
camera or a short fixed route, importer settings and missing external texture location
if the screenshot depends on it. The current copy is sufficient to reproduce the
mask discrepancy, not to claim same original-camera equivalence.

## Verification and limits

Release `SenTwinEditor` + modified selection shader built successfully. Reused
`SenTwinSelectionOutlineTests` passes (1/1 CTest), with added union/no-seam and
hole-to-interior-edge cases. These are CPU identity/mask-policy tests, **not GPU
rendering or mouse regressions**. Actual raw Mask and normal-unselected views were
observed with the computer-use skill; no automated continuous video or GPU pixel
readback was introduced. Black-background outline and final-composite modes compile
but were not separately relaunched/captured in this session. Debug build,
Synchronization/GPU-assisted Validation, negative-scale and ModelNode GPU captures
remain unexecuted. No algorithm fix or Unity-equivalence claim is made.
