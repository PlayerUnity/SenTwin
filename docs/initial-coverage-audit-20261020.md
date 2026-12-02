# Minimum LOD / Initial Coverage audit — 2026-10-20

Status: **partial repair only; selective minimum-LOD loading is not implemented or accepted.** Awaiting the user's choice on a minimal Artifact index extension. No original source model or project Artifact was rewritten.

## Actual existing path and limitations

1. `AssetLoadJob::run_model` acquires a whole-file `ArtifactFileSnapshot`, reads the Model Container, then `unpack_model_container_meshes` decodes all mesh streams, indices, LOD indices and Meshlets before any initial GPU preparation. Its current Container `LowLodRead` value does not describe a separate low-LOD read.
2. `ModelContainerIndex` / `pack_model_container` store one Vertex, Index, LOD and Meshlet range per Mesh. The Meshlet range contains all `PackedLodHeader` entries and their Meshlet/remap/primitive arrays. There is no independent minimum-LOD vertex dependency range/checksum, nor an independent minimum-LOD descriptor table. Existing chunk range fields are not populated by this container packer.
3. `ModelContainerPackage::validate` validates the full payload and per-Mesh ranges. Reading only arbitrary slices and marking the complete payload verified would remove a safety property, not optimize it. An independent selectable range requires its own validated metadata and checksum.
4. `GpuMesh::enqueue_upload` builds complete vertex conversion, chunk geometry and Meshlet arrays before extracting the outline. Its staged decision is per Mesh (`chunks > 32`, vertex/index thresholds), whereas `ModelInitialCoverage` classifies whole-model chunk totals. Thousands of small Meshes can therefore be classified as a large model without using the GPU staged path.
5. `request_full_detail` / `begin_chunk_detail_upgrade` already support bounded detail promotion and old-slot retirement; they should be reused, not replaced with another model state machine. The existing staged path retains already-created full CPU payloads, so it is not selective cold IO.
6. First-outline and FullLodReady diagnostics currently use different timing origins, and material/texture registration can delay geometry publication. End-to-end timing and texture-independent geometry policy remain pending the actual loading-path change.

## Repairs completed now

- In `GpuMesh::enqueue_upload`, save outline vertex/index counts **before** moving the vectors into immutable upload owners. The former code read moved-from vector sizes, commonly recording zero Draw/LOD counts despite a nonempty GPU payload.
- In `ModelInitialCoverage::configure`, include offscreen/hidden chunks in the whole-model publication requirements. Camera visibility no longer silently changes model-completeness requirements. Existing enum spelling is retained for API compatibility.
- Added a real staged-path regression fixture with 33 chunks and three valid LOD levels. It verifies nonzero outline Draw/LOD counts and final residency. Updated coverage tests verify that initially invisible chunks prevent premature publication until they are resident.

Debug builds passed: `SenTwinEditor`, `SenTwinGpuMeshResidencyTests`, `SenTwinModelInitialCoverageTests`. Final selected CTest **2/2 passed**, 0.87 s. Logs: `build/initial-coverage-debug-build.log`, `build/initial-outline-regression-build.log`.

## Required decision / unverified work

Recommended next implementation prerequisite: minimally extend the existing Model Container / Range Table with independently verifiable lowest-LOD descriptors, compact vertex dependencies and index ranges. Preserve UUID/material identity, legacy readers/full-load fallback, existing AssetLoadJob/InitialCoverage lifecycle, and detail promotion. Rebuild only independent test Artifacts; do not modify original FBX/user projects. This is an Artifact capability change, not a second loading state machine.

Until that scope is confirmed, no selective-IO gain, real sx1 minimum-LOD display, cold/hot/shared-instance/delete-redrag/cancel/close UI acceptance, or fixed-condition Release before/after result is claimed. Release comparison and the remaining requested lifecycle verification have **not** been executed in this partial repair.
