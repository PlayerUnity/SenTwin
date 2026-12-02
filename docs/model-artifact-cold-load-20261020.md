# Existing Model Artifact cold-load optimization — 2026-10-20

## Scope and implementation

This change concerns existing Model Container artifacts, not first-time FBX parsing/import. It does not change the on-disk format, UUIDs, LOD decisions, GPU upload barriers, or resource retirement.

- `ModelContainerIndexReader::read` in `src/assets/artifact/ModelContainerArtifact.cpp` now parses identity, metadata and Range Table from one immutable `ArtifactFileSnapshot`. The former path reopened the same file for identity and metadata after acquiring a whole-file snapshot. Since the existing snapshot already reads the complete container, another adjacent-range merge planner would duplicate work; the reader now reuses that single contiguous read.
- `ModelContainerPackage::payload_bytes()` exposes a bounded read-only span backed by the snapshot. It eliminates the separate full payload vector and metadata byte vectors. Writers retain their owning mutable payload and can round-trip a shared read-only package. Final typed mesh streams still own their bytes; no unaligned typed pointers or borrowed spans escape into GPU work.
- `AssetLoadJob::run_model` reuses that snapshot for parsing and CPU cache identity, then releases redundant package/snapshot owners before loading materials and textures. Cancellation checkpoints and registry/request-generation commit validation remain in place.
- `CpuAssetCache::load_cached` performs file reads, content hashing, decoding and resident-size calculation outside its global mutex. Short critical sections perform lookup, statistics and publication. Per-path gates coalesce concurrent decoded loads; the existing renderer job coalescing is retained for container jobs.
- `acquire_artifact_file_snapshot` in `ArtifactHeader.cpp` has a per-path read gate, so concurrent requests share the same immutable bytes without holding the global byte-cache mutex during IO. Read-session generation tokens reject invalidated snapshots for current cache identity/publication. Checksum memoization is tied to the exact immutable byte owner.
- `AssetManager::invalidate_cpu_asset` propagates registry lifecycle invalidation to the byte snapshot cache, including a first load that has not yet published a CPU identity. CPU-cache revision checks reject decoded results invalidated by delete, Reimport or clear. Existing Project/Scene/Registry Generation checks remain authoritative at async commit.

The package owns only immutable CPU bytes. It does not acquire additional GPU resources or retain Scene/Component pointers. Existing final CPU asset ownership, staging source ownership and InFlight retirement rules are unchanged.

## Validation and metrics

Header/type/format, file-size/range, alignment, indices, mesh validity, complete payload checksum and mesh range checksums are retained. There is no "trust last frame" or unchecked resident fast path. Old immutable bytes may remain readable for their owner, but cannot be published as current after invalidation.

`MODEL_COLD_LOAD_IO` is one Trace record per completed model load, not a per-frame Console stream. It reports `FileOpenCount`, `ReadCallCount`, `ReadBytes`, `DeserializeMs`, `CopyBytes`, `CopyCount`, `LockWaitMs`, and `PeakReadBufferBytes`.

Counter boundaries:

- File counts describe instrumented application opens/reads, not OS disk transactions. The old container counters omitted the extra identity-reader open and its header/metadata reads. Thus old recorded 2 opens / 2 reads versus new 1 / 1 is **not** a fully equivalent syscall-count comparison. Source inspection shows the old path actually performed 3 opens and 4 reads; this is not an OS trace measurement.
- Copy counters include explicit instrumented artifact byte copies and final typed stream copies, not every JSON/STL allocation or implicit object copy. The removed intermediate payload copy is separate from unavoidable final typed decoding.
- `LockWaitMs` covers instrumented CPU-cache/per-path acquisition waits; it is not exhaustive system lock profiling. `PeakReadBufferBytes` is the largest input snapshot, not process peak memory.
- `GpuUploadQueue` already records payload preparation and staging copy bytes/counts. Its required source-to-staging copy and ownership/barrier rules were inspected and left unchanged. Legacy standalone mesh chunk intermediate copies are counted but not all removed in this change.

## sx1 measurement method

Fixture: `build/model-measurement-20261019/Library/Artifacts/models/486a4f97-fa57-5ffe-adf4-52ef19cdaf6c.model`, SHA-256 `BEB293D46DC87BBCE5CFDD39F351B2A2999765B1482A094453CE6A39627CC34C`; 234,773,088 bytes, payload 215,818,560 bytes, 7,161 meshes. The fixture is read-only and no user project or original FBX was modified.

`tools/MeasureContainerColdLoad.ps1` runs `SenTwinModelArtifactTests --measure-container` three times per binary in fresh processes, with fresh engine byte caches and no concurrent compiler or Editor. OS file cache is **not flushed**: this is application/cache cold loading, not guaranteed cold physical storage. Process peak working set is sampled every 20 ms, not total allocated memory or VRAM.

Debug CPU-only measurements include container read, metadata parse, checksum/structural validation, model and mesh unpack. They exclude material/texture loading, full CPU-cache identity hashing, queue/commit, GPU upload and first complete frame. Results must not be presented as end-to-end Editor loading time or Release performance.

Hardware: AMD Ryzen 7 5800H, 34,204,610,560 bytes installed memory (about 31.86 GiB), Windows 11 build 28000. Both binaries use the same Debug configuration and fixture; there is no rendering or Validation configuration in this CPU-only harness.

Baseline raw results: `build/cold-load-before-measurement/results.json`; final results: `build/cold-load-final-after-measurement/results.json`.

| Measurement | Before | Final after |
| --- | ---: | ---: |
| Total samples, ms | 13788.1 / 13204.3 / 13156.9 | 12870.4 / 12907.6 / 12833.4 |
| Total median, ms | 13204.3 | 12870.4 |
| Total maximum, ms | 13788.1 | 12907.6 |
| Metadata parse median, ms | 7002.67 | 6744.23 |
| Typed model/mesh deserialize median, ms | 1102.75 | 1112.84 |
| Median process peak working set, MiB | 712.80 | 556.81 |
| Instrumented FileOpenCount / ReadCallCount | 2 / 2 (incomplete old coverage; see above) | 1 / 1 |
| Instrumented ReadBytes | 253727516 (incomplete old coverage) | 234773088 |
| Separate payload intermediate copy | 215818560 bytes | 0 |
| Explicit final typed CopyBytes / CopyCount | not instrumented | 215699242 / 165367 |
| Read-gate LockWaitMs samples | not instrumented | 0.0158 / 0.0156 / 0.0056 |

The total median reduction is 333.9 ms (about 2.5%); median peak working set drops by about 156 MiB (21.9%). The primary confirmed benefit is reduced intermediate memory/copying, not a dramatic load-time speedup. Typed deserialization did not improve in this sample. Only three runs were collected, so no statistically robust P95 claim is made. Warm OS cache, scheduling and allocator variation remain possible contributors to the small timing difference.

Before binary SHA-256: `25510CDFE3BE115607F91268F67E62DA7DD0C2FB2341668D4AAB7167CDC30699`. Final binary SHA-256: `520E24EDFB51983C5EB89148A02E040321DB5FAD646C4867D0C1AD27FE5AE0D8`.

## Build and test outcome

`SenTwinEditor`, `SenTwinModelArtifactTests`, `SenTwinAssetLoadJobTests`, `SenTwinAssetRegistryTests` and `SenTwinModelDeleteLifecycleTests` built successfully in Debug. Build logs: `build/cold-load-final-debug-build.log` and `build/cold-load-lifecycle-build.log`.

Final CTest selection: `SenTwin(AssetRegistry|ModelDeleteLifecycle|ModelArtifact|AssetLoadJob)Tests`: **4/4 passed**, 10.35 s total. Coverage includes shared-payload writer round-trip/lifetime, eight concurrent reads with one physical application read, eight coalesced decoded CPU loads, obsolete snapshot rejection, decode-time invalidate/clear/Reimport/delete, corrupt checksum/range/index rejection, async cancellation and stale Registry/Project/request identities. Existing delete lifecycle tests also ran against the rebuilt AssetManager path. UI delete/Undo, real project switching/closing and a full Editor display/load sequence were not manually executed in this round; automated lifecycle coverage is not a claim of real UI validation.

`git diff --check` reports no whitespace errors (the checkout emits existing LF/CRLF conversion warnings). No original project files or source models were changed by the measurements.

## Remaining boundaries

JSON metadata parsing and mandatory checksum/structural verification still run on an application-cold load. This change does not introduce a binary metadata format, memory mapping system, new resource cache, or GPU zero-copy path. A full Editor cold-open and GPU validation run are not substitutes for, and were not part of, this isolated CPU benchmark.
