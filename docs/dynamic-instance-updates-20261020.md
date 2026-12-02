# Dynamic instance updates — 2026-10-20

## Scope

Reuse the existing Scene/Game `DrawBatchLayoutCache`, RenderProxy-derived
`VisibleDrawList::model_transform_generation`, and persistently mapped
`GpuInstanceData` buffers. No new renderer, GPU allocation scheme, command-buffer
reuse, draw order, visibility algorithm, Picking identity, or retirement policy.

## Update rules

- Stable layout and Transform Generation: keep CPU instance values and revisions.
- Transform Generation changes: compare each mapped draw's actual world matrix;
  recalculate model/transpose-inverse normal matrix only for changed values.
  Parent changes arrive through existing RenderProxy/world-transform updates.
- Layout changes (membership, Active, sorting, LOD, material/resource changes):
  use old batch Draw Item identities as temporary value-only lookup entries.
  Reuse matrices and revisions where transform and material fields still agree;
  new/changed values get new revisions. Discard scratch at the end of the draw
  call; it holds no GPU ownership or Scene/Component pointers.
- Winding changes retain the existing layout signature/pipeline invalidation.
  Negative/nonuniform scaling uses the existing full transpose-inverse matrix.
  This change does not introduce a new singular-transform rendering policy.
- `draw_to_instance` explicitly stores each draw's local batch instance index.
  Existing batch ordering, instance cursor, capacity clamp, firstInstance and
  indirect-command generation remain authoritative.

## Frame safety / view isolation

`VulkanRenderer::draw_frame` already waits `images_in_flight_[image_index]`
before `record_command_buffer`. The draw pass now receives that image index at
`begin_frame`; it marks only that buffer slot writable. No extra GPU waits.

Each slot stores one revision per previously written absolute instance offset.
Dirty consecutive ranges are copied; unchanged revisions skip copying. Scene
and Game retain separate CPU batch caches, but revisions come from one monotonic
counter and writes are tracked by actual buffer offset. A shifted Game offset
or a view overwriting a previously used offset cannot inherit another view's
assumed contents. All slots catch up independently after their own fence wait.

Buffer destruction/recreation clears slot metadata; revisions are not recycled.
No persistent pointers or extra GPU-resource shared ownership were added.
The per-slot revision table is bounded by the existing 65,536-instance limit
(at most 512 KiB of revision entries per slot, excluding vector capacity).

## Diagnostics

Use existing `SENTWIN_FRAME_DIAGNOSTICS=1`:

- `DynamicInstanceUpdated`: new or changed CPU instance values.
- `DynamicInstanceReused`: unchanged CPU values, including layout-miss reuse.
- `InstanceUploadBytes`: actual bytes memcpy'd into mapped instance buffers;
  coherent-memory writes, not a separate transfer queue submission.
- `InstanceCpuCopyBytes`: logical payload bytes published into the CPU batch
  values/matrix fields plus mapped-buffer copies. This is not a hardware memory
  bandwidth counter and excludes allocator moves and layout-miss scratch copies.
- Exclusive `InstanceUpdate` stage: CPU update/compare scopes and mapped-buffer
  revision checking/copy scopes. Existing low-frequency
  `DynamicInstanceUpdateMs` now uses this stage rather than the entire draw-batch
  traversal. It is populated only when FrameDiagnostics is enabled. Do not use
  the timing-boundary correction itself as evidence of a performance gain.

Stable slots may still visit revision metadata; this is not a zero-traversal
implementation. A coarse Transform Generation miss still compares the current
visible matrices. Static-layout misses still rebuild existing static batches;
this task does not claim that every camera/visibility change costs O(changes).

## Verification

`SenTwinInstanceBufferUpdateCacheTests` covers independent frame-slot initialization,
zero-copy static hits, single-object changes, parent-derived world transforms,
negative/nonuniform scale and normal matrices, reordered instances, view offsets,
overwritten offsets, deletion/compaction and restoration, buffer recreation,
material invalidation, and 150 variable-membership frames compared with uncached
instance values. It tests CPU data/copy policy, not actual GPU fence signaling.

Final Debug build succeeded: `build/dynamic-instance-debug-verified-build.log`.
Related CTest passed 10/10: `build/dynamic-instance-debug-ctest.log` (1.48 s),
including the new cache tests, ModelInstance, Picking policy, meshlet/draw binding,
resource references, Demand, Residency and upload shutdown regressions.

### Real GPU smoke run (not a performance comparison)

Independent fixture: `build/model-measurement-20261019/Measurement.project`.
Evidence: `build/model-measurement-20261019/Measurements/Debug-small-20261020-151017/`
(`conditions.json`, `resources.json`, `trace.log`, stdout/stderr).

- Debug, `VK_LAYER_KHRONOS_validation` enabled; single Scene view, fixed
  1280×720 target, small model. Requested 25 seconds after controlled baseline
  startup. Editor exited normally with code 0; no error/VUID messages observed.
- 26 instance records. Initial writes totaled 12,480 bytes = 26 × 160 × 3 image
  slots. After warm-up, trace windows showed `DynamicInstanceUpdated=0`,
  `DynamicInstanceReused=26/frame`, `InstanceUploadBytes=0`,
  `InstanceCpuCopyBytes=0`.
- Final two trace windows: exclusive InstanceUpdate P50 0.0082 / 0.0084 ms,
  P95 0.0120 / 0.0122 ms, Max 0.0416 / 0.0369 ms. These include slot revision
  checks; they are small-model post-change data, not sx1 speedup measurements.
- Indexed fallback and meshlet indirect draw classifications were both present.
  Project-close upload drain completed; preview GPU shutdown barrier Result=0,
  pending preview tickets/owners=0.

Not performed this round: visual screenshot acceptance, real mouse-driven
single-object/parent movement, Active toggles, Undo, double-view comparison,
Picking after transforms, and sx1 before/after Release measurements. These are
not implied by unit-test success or this short GPU smoke run.

Manual acceptance: open a test scene with multiple model instances; move one,
then its parent; test mirrored/nonuniform scale; toggle Active; delete/Undo;
switch between Scene-only and dual-view; resize/hide/restore views; verify
geometry, lighting, Picking and selection identity, then close normally.
