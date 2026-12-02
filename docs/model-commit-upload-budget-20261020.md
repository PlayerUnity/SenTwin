# Model publication and upload preparation budget — 2026-10-20

2026-11-18 SenTwin 接续：[资源主线程提交预算](resource-commit-budget.md)在保留本文16ms/128ops/16MiB Model准备与原上传配额的前提下，
为选定完成泵/准备/上传CPU段统一累计实际耗时。本文2026-10-20数据是历史依据，不是新共享预算的性能收益。

## Scope and root cause

Existing Model Artifact load only. No importer, file format, LOD, meshlet, material shading or GPU retirement algorithm changes.

The measured original `VulkanRenderer::commit_artifact_model` processed all 7,161 sx1 meshes in one main-thread call. Each iteration linearly searched `ModelAssetLoadResult::meshes` by UUID, re-counted topology, constructed paged GPU payloads and allocated/enqueued resources. The original sx1 Debug + Validation run recorded `MainCommitMs=17838.649`, and the host frame maximum was 18,575.84 ms. `Scene::create_model_instance` added a separate atomic 873.51 ms operation. The GPU queue had a 32 MiB frame byte budget, but no copy-count or CPU-time budget.

## Changes

- `AssetLoadJob::run_model` builds mesh identity lookup and model topology totals once on its worker. Publication holds `shared_ptr<const ModelAssetLoadResult>` and consumes the completed CPU result without per-mesh linear searches. GPU cache hits continue to bypass conversion and allocation.
- `commit_artifact_model` now hands off metadata and ownership, not thousands of Vulkan allocations. `process_model_uploads` continues preparation using a shared per-frame budget: 128 operations, 16 MiB actual new mesh payload/texture bytes, 16 ms CPU admission limit. A 4 ms prototype produced excessive tiny slices and cross-frame bookkeeping in the real test. `prepare_model_mesh` retains the existing cache factory, paged allocation and GPU upload path. The GPU cache's former resident-byte estimate is deliberately preserved.
- `GpuMeshCache::retire_stale_locked` used to scan all cached Meshes on every new Mesh admission, although only versions with the same UUID could be retired. It now uses the existing ordered key's UUID range (`lower_bound`); no new index or parallel cache is added. Tests cover unrelated UUIDs, same-UUID replacement, retained old owners and delayed retirement.
- A single Mesh conversion/allocation, texture registration, completed-result destruction and Scene instance creation remain non-preemptible. One oversized operation can make progress in an empty budget; measured overshoots are traced rather than concealed. At most one Scene instance is finalized per frame. This is a soft admission budget, not a hard frame-time guarantee.
- New heavy CPU load admission is capped at two combined background/ready/publication jobs. Other Scene requests remain lightweight queued requests; no future/decoded model is launched for each queued request. Project, Scene, Registry and async request identity are revalidated before admission and on every publication continuation.
- Mesh/texture preparation pauses at 128 MiB retained upload payload or 2,048 pending upload requests. A single non-preemptible mesh/texture may overshoot the watermark, but subsequent preparation must wait for drainage. The count is not claimed as total process memory: decoded models, texture residency, cached CPU payloads, GPU pages and staging slots have separate existing owners/budgets.
- `GpuUploadQueue::process_frame` retains its existing 16/32/64 MiB configuration, adds a 256-copy and 4 ms CPU admission limit, and slices buffer copies at 1 MiB. Image regions are stopped at bounded operation/time checks without changing row layout/barriers. Existing Timeline/Fence polling, frame-slot reuse, cancellation, shutdown drainage and deferred resource ownership remain intact; no synchronous GPU wait is added for profiling.
- `retained_payload_bytes()` counts unique pending/in-flight request owners, not just their remaining unscheduled bytes. Preparation uses it for backpressure; actual payload ownership persists through completion.
- Initial PendingUpload Demand membership is published once preparation finishes. Initial uploads have already been directly enqueued and retained by the pending model, as in the former whole-model commit. No partial model is renderable. This avoids repeatedly rebuilding Demand candidates for each preparation slice without changing final candidate members or LOD decisions. Pending resource-reference membership describes the complete immutable CPU load plan (including resources still waiting for a preparation slice); its version stays stable throughout that pending request. It uses the existing tracker and does not extend GPU ownership. Warm membership still observes the actual cache Generation, but existing owners reuse their prepared keys when `GpuMesh::resource_identity()` is unchanged. Removed/replaced owners and shutdown are cleaned normally. No generation change is hidden or deferred.
- Preparing progress is derived from processed mesh/texture counts. Waiting GPU uploads use actual Tickets and unknown-duration status. Failed/cancelled preparation emits terminal task state. Artifact-load completion means CPU decode/handoff, not GPU completion or a displayed model.

## Diagnostics and containment

Trace records: `MODEL_COMMIT_SLICE`, `MODEL_COMMIT_FRAME`, `MODEL_COMMIT_RELEASE`, `MODEL_COMMIT_FINALIZE`, `UPLOAD_FRAME_CPU`. They report actual operations/bytes, continuation progress, retained payload, preparation time and overshoots. They are Trace-only, not per-frame Console messages. Existing bounded FrameDiagnostics windows remain authoritative for host/major-stage percentiles.

`AssetCommit` now measures handoff; preparation moved into `UploadMaintenance`. Therefore **compare their sum and complete host frames**, not a smaller renamed handoff partition. Upload-maintenance timing excludes its existing nested Demand/LOD scopes; do not add nested stages twice. The existing `GpuUploadTotal` is publication-to-ready wall time including CPU preparation and budget waits, not GPU execution time.

## Tests and experiment conditions

Debug built `SenTwinEditor`, `SenTwinAssetLoadJobTests`, `SenTwinGpuUploadQueueShutdownTests`, `SenTwinChunkGpuUploadSchedulerTests`, `SenTwinGpuMeshResidencyTests`, `SenTwinModelRuntimeResourceReferenceTests` and `SenTwinModelInstanceTests`. Final selected CTest: **6/6 passed (3.02 s)**. Tests cover count/byte/time admission, oversized first-work progress, bounded thousands-of-small-copies completion and memory release, existing failed/cancelled/drained uploads, CPU publication identity plan, corrupt/stale/cancelled load results, paged residency and scheduler ownership. New cache test admits 512 unrelated UUIDs and verifies that replacing the target visits one matching version, preserves the other entries and retires the old version safely. Existing tests verify shared ownership and deferred collection. Simulation tests do not prove actual GPU behavior.

Two intermediate test iterations exposed incremental Pending Demand candidate rebuilding and then whole-cache Warm/Pending reference rebuilding (References approximately 160 ms/frame). They were stopped through normal close in the independent fixture before first display. Their data (`Debug-sx1-20261020-223537`, `Debug-sx1-20261020-224202`) are incomplete/rejected experiments, not claimed improvements. A third iteration (`Debug-sx1-20261020-225053`) completed with no logged validation errors, but first complete outline regressed to 160.46 s under a 4 ms slice and full-cache stale-version scanning. It is a rejected performance result, not the final optimization. The final key-range scan and measured admission window address that additional repeated work/amortization problem.

Fixture: existing `build/model-measurement-20261019/Measurement.project`, sx1 7,161 meshes / 7,193 chunks / 13,625 nodes, fixed camera `[7,750,2100,0,-0.32]`, single Scene 1280×720, Debug + `VK_LAYER_KHRONOS_validation`. Ryzen 7 5800H, RTX 3060 Laptop GPU, approximately 32 GiB RAM. No compiler overlapped measurements. Original user project/source files were not edited or saved. OS file cache was not flushed. One accepted before and after run: frame percentiles are **not** repeated-load P95. Baseline steady-state dwell was 100 s; final dwell was 20 s, so whole-session memory peaks are not a perfect equal-duration comparison.

Raw before data: `build/model-measurement-20261019/Measurements/Debug-sx1-20261020-221900`. `tools/SummarizeModelLoad.ps1` extracts unique Loading-flag frames, excludes Resize, and reports all loading frames plus an explicitly filtered active-maintenance subset (`AssetCommit + UploadMaintenance >= 1 ms`). The full Loading window contains many nearly idle frames waiting on background IO: its P95 alone hides the original long commit.

## Remaining limits

This does not introduce a second renderer/task/resource system. CPU geometry-to-GPU payload conversion is still atomic per mesh on the render/main thread, not fully moved to a new worker pipeline. Scene instance construction is still atomic and may dominate the remaining maximum. Texture upload requests and shader/material first-use work may continue after the first complete geometry outline. Full material-ready appearance is not equivalent to that outline metric. Multi-model/large-single-mesh scheduling and cancellation have automated coverage, but manual UI cancellation, project switching and visual quality inspection must not be claimed from those tests alone.

## Final actual measurements

Final run: `build/model-measurement-20261019/Measurements/Debug-sx1-20261020-225713`. Before binary SHA-256 `0A8D84FFE4FF32334513B4985E4C9547A5D53B4600EC7EEEC5053DED39A62BA8`; final binary hash is in that run's `conditions.json`. Both runs exited normally (code 0), logged Validation enabled, and contained no `Validation Error:`/`VUID-` matches. This is a real GPU run with actual draw records, not manual visual/UI acceptance.

| Metric | Before | Final |
| --- | ---: | ---: |
| Loading frames, excluding Resize | 7936 | 6311 |
| Host frame P50 / P95 / Max, ms | 3.58 / 4.80 / 18575.84 | 4.24 / 48.31 / 2356.86 |
| Exclusive AssetCommit + UploadMaintenance P50 / P95 / Max, ms | 0.043 / 0.064 / 17958.56 | 0.048 / 17.39 / 868.25 |
| CPU-result handoff call, ms | 17838.65 | 24.52 |
| Actual preparation continuation count | one whole-model call | 362 Mesh slices |
| Slices exceeding CPU/byte admission budget | not tracked | 355 (actual, not hidden) |
| Scene instance atomic construction, ms | 873.51 | 892.24 |
| Publication-to-GPU-ready wall time, ms | 21096.46 | 33015.22 |
| Queue-to-first-complete-outline wall time, ms | 52421.20 | 62082.52 |
| Process peak working set, MiB | 3298.82 | 2410.03 |
| Maximum retained upload bytes observed in preparation Trace | not tracked | 55224992 (52.67 MiB) |
| Geometry upload bytes / Meshes / Chunks | 254968114 / 7161 / 7193 | unchanged |
| Same fixed-view Scene Draw Calls in baseline record | 1991 | 1991 |

The working-set peak values were also observed in the resource samples before each run's first complete outline, not only during the unequal steady-state dwell. Sampling is approximately once per second and does not measure all allocator bytes or guarantee capture of every brief peak. Original file/source hashes and render/camera conditions remain in the raw fixture reports.

For the explicitly filtered active-maintenance subset (`AssetCommit + UploadMaintenance >= 1 ms`), before had 42 frames and final had 435: Host P95 816.48 -> 125.41 ms; maintenance P95 69.89 -> 86.68 ms. These populations differ by design after slicing; they must **not** replace or conceal the complete Loading-window percentiles above.

Interpretation: the maximum host stall fell by about 87.3%, maximum exclusive loading-maintenance stall by about 95.2%, and measured process peak working set by about 26.9%. **Overall Loading-window P95 worsened and complete outline became about 9.66 s (18.4%) later.** This is a responsiveness/memory versus throughput tradeoff, not a universal speedup or a claim that loading is stall-free. The background CPU load itself varied from 29.97 s to 27.67 s; that change is not attributed to this publication optimization.

Upload timing/copy attribution caveat: final budgeted texture registrations have already drained most texture copies before Scene publication; the old whole-model path enqueued all textures immediately before publication and drained them afterward. Thus the GPU-ready delta in the old model baseline saw only about 255 MB copied, while the final delta already sees about 1.295 GB including textures. The geometry payload is unchanged. The quoted upload wall time is not an equal-work pure GPU transfer speed comparison; it includes CPU preparation, budget waits, and differing texture readiness at that geometry-ready boundary. Geometry-complete outline is not a same-material-readiness screenshot metric.

The final worst host frame (2356.86 ms) includes atomic instance construction (exclusive upload maintenance 868.24 ms), first-use material binding 318.24 ms, initial References 243.01 ms, static batch build 233.93 ms and visibility candidates 227.48 ms, among other existing work. Some detailed stages are nested; these figures are diagnostic attribution, not a new sum added to the host frame. Remaining large-Mesh conversion, first-use work and atomic Scene construction were not expanded into another optimization stage.

Build logs: `build/model-commit-budget-upload-build.log`, `build/model-commit-reference-reuse-build.log`, and final `build/model-commit-cache-admission-build.log`. No Release performance claim or manual destructive UI acceptance is made in this round.
