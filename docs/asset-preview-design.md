# SenTwin Asset Preview implementation design

## Final integration acceptance — 2026-11-02

Budget/failure/demand regression, real Vulkan validation and six fixed-condition
Release groups completed. The current large inputs fail stable metadata admission,
not synthetic Ready. Residual empty-Scene CPU cost remains in measured EditorUi;
the original industrial FPS report is not closed. See [evidence and one manual pass](model-preview-final-acceptance.md).

## Consumer demand lifecycle — 2026-11-02

Project visible cells and the selected Inspector renew scoped, full-Key consumer
leases through the existing service. A 750 ms grace prevents scroll thrash; bounded
expiry processing cancels orphan queues/CPU work without scanning historical cache.
GPU submission remains Fence-owned, with stale publication rejected and original
retirement preserved. Scene rebinding does not close the Project session.
See [lifecycle, diagnostics and verification](asset-preview-demand-lifecycle.md).

## Stable failures and explicit retry — 2026-11-02

Cached deterministic failures remain stable under visible queries. A bounded
failed-record quota and Project admission cooldown prevent eviction-driven
expensive retry loops. Waiting for resource/CPU capacity/GPU work is distinct
from cancellation and hard failure. Compare-and-retry uses a new request
generation through the existing service/queue; Inspector and Project context
menus share it. See [policy, recovery conditions and evidence](asset-preview-failure-policy.md).

## Model budget admission correction — 2026-11-01

The old 64 MiB source checks were not a complete working-set bound, and the index
path acquired a full Model file snapshot. Large results could miss the 32 MiB CPU
cache / 8 MiB frame-upload admission and repeatedly prepare or defer. The current
path rejects unsupported complete requests, reads bounded metadata/LOD headers
before geometry, accounts queued/in-flight CPU ownership, reuses immutable
request-keyed validation, bounds GPU deferral and retains Fence-safe retirement.
See [current budgets, policy and regression evidence](model-preview-budget.md).
Older milestone limits and verification statements below remain historical.

## Lifecycle verification scope — 2026-09-17

Final run: SenTwinEditor Debug built; all 14 related CTests passed without skips.
Texture and Model real synchronization Validation fixtures reported zero resource
errors (two stale Steam JSON loader errors per fixture remain). The editor run
`build/material-preview-smoke/Logs/SenTwinEditor-20260917-142826.log` enabled Khronos
Validation and closed normally: barrier Result=0; final ModelTickets,
QueuedModelRequests and PreviewOwners=0; no VUID/synchronization diagnostics.
Actual Texture and CPU Material images and AK117 Model images were observed;
Model zoom replaced the direct GPU handle. Scene production draw count remained
3/frame, batches/instances 84, GpuMesh references 306 and ChunkUploads 0 across
Model preview creation/redraw. These are the existing authoring Scene models,
not preview demand.

Unverified manual acceptance: disk deletion during upload/render, live Material
Reimport, ProjectA→ProjectB switching, standalone Close Project/reopen, real
capacity-pressure eviction and large/rapid interaction stress. GPU fixtures and
basic selection/normal shutdown do not substitute for these. Texture Inspector
metadata values and Normal display controls remain unwired; real images do not
imply completion of those separate UI features. See editor-progress.md's table.

Current executable wiring includes real Texture upload, approximate CPU PBR Material
sphere upload, lowest-complete-LOD Model indexed offscreen rendering, Project tree
images and independent Inspector large keys. Inspector Model orbit/zoom/reset uses
direct GPU targets; hidden/clipped previews stop scheduling and identical camera
queries do not redraw. Earlier milestone statements about missing wiring are historical.

CPU Providers own UUID/path resolution snapshots, not ProjectContext addresses.
Closing stops queries, expires generations and joins workers before freeing project
systems. An active file read is joined, not forcibly interrupted; closing latency
under a slow filesystem remains an explicit limit.

Submitted Texture/Material uploads keep image/ticket ownership until the existing
shared queue completion; invalidation never binds/publishes an expired upload.
Failed/Cancelled/Stale CPU results cannot enter the upload bridge. Reimport keeps
the last valid image while a new generation prepares, but rejects the old generation.
LRU eviction and replacement return opaque handles for last-use frame retirement.
Model publication validates request and service session only after the real frame
Fence. Its independent descriptors, geometry and render targets retire after both
submission and final UI use; no production GPU→CPU→GPU path is introduced.

Editor teardown retains the existing upload drain + global device-idle barrier,
then destroys Preview resources, ImGui and Device in that order. This does not
promise wait-free shutdown. Normal preview updates/eviction use controlled retirement.

Validation levels must stay separate: deterministic lifecycle tests; real GPU
synchronization validation fixtures; actual editor mouse/selection/close observations.
Fixture invalidation simulates Registry events and does not count as deleting a
disk asset or running a live UI Reimport. The acceptance table and unverified manual
stress cases are recorded in editor-progress.md.

Known implementation limits: v2 Model containers, bounded lowest-LOD geometry,
approximate opaque Model factors without textured/alpha parity, preview-owned GPU
geometry rather than complete Scene cache sharing, conservative Material texture
dependency invalidation without a reverse index, and no animated/audio/Shader/Scene
previews or dependency visualization. There is no complete production Asset Browser.

## Model Project publication — 2026-09-17

The application now dispatches Model CPU results to the renderer's independent
offscreen pass on the existing graphics command buffer. Render tickets capture
request generation and the unique preview service session. Publication and ImGui
registration happen only after the real frame Fence serial completes and binding
identity is revalidated. Project tree rows display the direct GPU handle; queries
share the existing cache. Deleted/reimported/project-switched results expire;
descriptors and targets retire after the last UI use. Independent Preview owners
in the resource reference tracker do not contribute to Active Model runtime count.

`ModelPreviewSource` reads bounded container metadata and LOD table headers, skips
Meshlet arrays, and fetches only each Chunk's lowest LOD index range and referenced
position/normal vertices. It validates full node/mesh/chunk coverage before drawing.
No production Scene demand, visibility, LOD or Hi-Z participation is added.

Actual Debug Project smoke test: AK117 row changed from [M] to a model image;
26 indexed draws / 19,367 triangles, RenderTicket 1, request generation 1,
completed serial 11966, Published=true and ImageDraw=true. Active Model Demand
remained zero. Twelve related CTests passed; real Vulkan synchronization validation
reported zero resource errors (two host stale Steam layer JSON loader errors remain).
Industrial-scale models still require user manual acceptance.

Limits: current v2 Model containers only; no automatic legacy/full-LOD0 fallback.
Metadata/read/prepared-geometry limits are 16/64/64 MiB and existing GPU geometry
upload budget may reject oversized lowest LOD collections explicitly. Preview
material factors are approximate, with missing-material default; texture/alpha
parity and Inspector interactive model controls are not implemented by this step.
Older milestone sections below describe their state at that date, not current gaps.

## Model recorded GPU output — 2026-09-17

`VulkanAssetPreviewRenderer::record_model` now validates the prepared complete
lowest-LOD Payload before recording any render commands. It packs bounded
host-visible/coherent Vertex/Index buffers, creates an independent camera/light
UBO descriptor and preview-only graphics pipeline, binds geometry/material push
data and records one indexed Draw per unique Mesh/Chunk. Cull None is the safe
first-version policy for negative scaling, double-sided/unreliable winding.
Only per-vertex Binding is declared; this pipeline does not declare or require
an unbound Instance stream. Default material factors are used when missing.
Material factors are approximate and opaque; textured/alpha-cutout parity with
the Scene shader is not claimed. Camera fitting uses Vulkan RH zero-to-one depth.

The caller records outside Scene passes and submits through its existing graphics
queue. The submission serial must be paired with that queue's real Fence/Timeline
completion, not a frame-count assumption. `completed_output` exposes Ready only
after this serial completes. `publish_completed_output` checks the unique preview
service session plus Project/Asset/Request identity before publishing the direct
GPU texture handle, and rejects duplicate/stale publication safely. Model handle
IDs are disjoint from shared RGBA upload handle IDs. No production readback/wait
path is added. Callers mark the last UI graphics use and retire replacements;
targets, descriptors, pipeline and buffers cannot be reclaimed before that serial.
Explicit shutdown with a proven device-idle boundary remains required before
destroying the renderer/device, as in the existing target ownership API.

Real Vulkan synchronization Validation test records two differently colored
Mesh/Chunk draws (one mirrored), submits, polls completion and verifies image
pixels with **test-only asynchronous readback**. Both Meshes produce 506 colored
pixels. Output is shader-read/Ready, actual indexed Draw count 2, validation errors
0 (two stale Steam layer JSON loader errors are reported separately). Invalid
indices, partial coverage, pre-completion publication and deferred retirement
are tested. This is a renderer acceptance fixture, not an imported-model UI claim.

The upstream bounded adapter and Editor dispatch were connected in the subsequent
Model Project publication milestone above; no all-LOD0 fallback is introduced.
No Inspector interaction or Scene Renderer redesign is added by this step.

## Material RGBA publication correction — 2026-09-16

The existing CPU sphere provider now shares Texture's upload/publication/retirement
bridge. The application consumes Texture and Material RGBA only; Model geometry
remains unconsumed. Project's existing tree-row image path displays real spheres.
Actual Debug smoke verification displayed Red.mat and Metal.mat thumbnails;
their Trace records contain 64x64 pixels, completed shared Timeline tickets,
published handles and ImageDraw=true.

MaterialSource resolves texture UUIDs through copied project locations and reuses
TexturePreviewProvider's bounded output/low-mip selection on the service worker.
BaseColor/Emissive decode sRGB; Normal/Metallic/Roughness/Occlusion stay Linear.
UV transforms/channel mappings are honored; missing textures use semantic defaults.
The fixed sphere/light/background is an approximate CPU shading model, **not**
guaranteed to match the Scene PBR shader. No formal shader/pipeline is modified.
Authored `.mat` currently stores BaseColor/Metallic/Roughness and a reserved
texture-slot string; it does not gain fictional UUID texture bindings. The six
texture semantics are supported where CpuMaterialAsset actually contains bindings.

Material tasks debounce 200ms by default. New material/texture stamps expire old
CPU/GPU attempts and coalesce queued work. Registry timestamp/size values and
current Artifact registry generation form invalidation identity. Until a precise
reverse-dependency index exists, any registered texture content change conservatively
invalidates Material previews. Refresh/provider replacement performs no image reads
on UI. Normal Texture source/artifact limitations below remain unchanged.

## CC.jpg tree-row routing correction — 2026-09-16

Source PNG/JPEG/TGA/BMP/HDR files now receive persistent random UUIDs in their
`.meta` sidecars during Registry scanning. Image pixels are read only by the
preview worker; this does not create an Artifact or change Scene residency.
Malformed/missing registrations report Failed instead of silently remaining
NotRequested. Registry refresh updates the provider's copied source locations.

The existing Project tree Selectable owns selection, drag and context interaction.
An aspect-fitted, non-interactive image is drawn inside that same row after upload
publication; pending rows retain `[T]`. CC.jpg diagnostics are deduplicated per
path/state and include UUID, generation, pixels, shared-upload ticket/completion,
publication, ImGui binding and image drawing. No grid mode is required.

Real Debug editor verification in project `444`: `textures/CC.jpg` displayed its
thumbnail, not `[T]`; generation 1, 64x64 sRGB, ticket 2, Timeline target 3,
completion/publication true, handle 2, ImageDraw true. Material RGBA publication is
now connected above; Model GPU rendering remains unconnected. Source fallback still has the limits below.

## Texture GPU publication update — 2026-09-16

Texture's CPU → shared upload queue → completion validation → `publish_ready`
→ Project image path is now connected. `VulkanRenderer` owns a
`TexturePreviewGpuBridge`; its backend uses `GpuTexture::enqueue_upload`, the
existing `GpuUploadQueue` batch Timeline/Fence and `StagingBufferPool`. No per-image
Fence, synchronous thumbnail wait, formal Texture Residency demand or Scene
mutation is added. Service dequeue filtering leaves Material/Model CPU results
at ReadyForGpu; this step does not implement their GPU previews.

Pending records retain project-session identity, AssetPreviewKey, Request
Generation, owned texture and shared upload ticket (including Timeline target,
or the shared queue's Fence-backed completion status). Failed/cancelled submitted
uploads keep texture ownership until `complete`, even if `failed` becomes true
earlier. On completion, the bridge revalidates the current service instance's
unique GPU session ID and the service's current project/key/request generation.
Same-project reopen is isolated even if lifecycle tokens are reused.

Only valid completed uploads allocate an ImGui sampled descriptor and publish an
opaque Preview Handle. `publish_ready` requires Rendering state and rejects
duplicate/expired publication. The Project resolver maps only ready bridge entries
to an ImGui texture ID and records their last graphics frame use. During replacement
uploads Project can display the previous valid image. Allocation/upload/descriptor
failures become explicit failed requests; stale uploads never publish.

Replacement, eviction, deletion and project close retire bindings. The bridge
removes descriptors before releasing images, and only when the last-use serial
is covered by completion of an **existing graphics Frame Fence**, not by an
assumed frame-count delay. Shutdown clears the bridge after the renderer's
existing upload drain/graphics-idle boundary and before ImGui/backend/device
teardown. No new queue/device idle call is added by preview code.

State changes emit detailed GPU completion/expiration Trace records with project,
asset, request/artifact generation, bytes and Timeline target (zero denotes the
existing shared Fence path). No per-preview Frame Fence is exposed to UI.

Automatic verification includes publication gating, duplicate publication,
replacement while old frames are in flight, deletion during upload, failed-but-
not-completed ownership, and same-project generation isolation. A standalone
`SenTwinTexturePreviewValidationTests` executes real batched image uploads and
sampled descriptor creation/destruction with Khronos synchronization validation;
missing Vulkan/Validation support is explicitly skipped, not silently passed.
This host reports two stale Steam implicit-layer JSON paths as loader/environment
errors, separately from Vulkan resource/synchronization validation errors.

**Manual acceptance remains required:** open a project with registered Texture
assets (`.texture`), expose those rows in Project, wait for the real
image, scroll away/back, then test replacement/reimport and project close/reopen.
Source PNG/JPEG registration is supplied by the routing correction above. Inspector
uses the same controlled resolver. Material now uploads CPU spheres through that
bridge; Model GPU support is not claimed.

## Texture CPU preparation update — 2026-09-16

`TexturePreviewProvider` is now registered by `create_project_preview_registry`.
It owns a project UUID and copied UUID-to-location values, not `ProjectContext`,
`AssetManager`, GPU resources or UI objects. The service worker exclusively calls
the artifact reader/source decoder. Results own their RGBA8 vector and immutable
`TexturePreviewMetadata`; request keys and generations are carried unchanged.
Successful CPU preparation ends at **ReadyForGpu**, never `publish_ready` or Ready.
The Texture GPU consumer described above now completes publication separately.

The existing `ModelArtifactReader::read(TextureAsset&)` loads the complete artifact;
there is **no low-mip range-read API**. The provider selects the smallest mip that
still covers the requested dimensions (or the largest available undersized mip),
then reduces it to fit while preserving aspect ratio. This saves output memory,
not artifact I/O. Artifact formats currently emitted by SenTwin' importer are RGBA8;
R8/RG8 are also accepted. Compressed BC/float artifact pixels are explicitly
unsupported by this CPU adapter; no artifact format change is introduced.

When an explicitly registered source is available, artifact failure falls back
to the existing stb decoder (PNG/JPEG/TGA/BMP/HDR capability). This does not add
an Artifact import pipeline. A `.texture` registry path
is treated as an artifact, never fed to the source image decoder. If no source
is registered, failure remains explicit rather than guessing an old disk path.
Source fallback may decode the full image: it has a 64 MiB encoded-file budget
and a 16-megapixel decoded-image limit; requests are bounded to 1–512 pixels.
Downsampling is currently nearest-neighbour, not a filtered production thumbnail.

Artifact usage/colorspace is retained; Normal and data usages force Linear.
Unknown ordinary source images default to sRGB; a typed source location can
specify Linear/Normal/data semantics. HDR uses exposure 1.0, nonnegative finite
radiance, Reinhard `L/(1+L)` and sRGB output encoding for color previews; data
semantics remain Linear. HDR metadata explicitly marks tone mapping.
No preview enters formal texture residency, Scene revisions or Undo history.

Cancellation/Deleted/Reimport/project-switch validation remains at the service
completion boundary. Running decoder calls are not preempted, but their stale
outputs cannot be delivered to ReadyForGpu. Tests cover real BMP and HDR pixels,
low mip choice, invalid ranges, missing/corrupt sources, Linear Normal semantics,
project mismatch and a blocked texture artifact result invalidated by Reimport.

## Status and scope

This document now records both the design and the September 2026 acceptance
status. The typed request/registry/service, CPU material sphere provider,
lowest-complete-LOD model provider, preview render-target owner, Project visible
row query path, and Inspector presentation path exist. The executable now
instantiates and drives the service, Texture CPU provider and Texture GPU
publication bridge. Texture can display real images after upload; Material/Model
GPU images remain placeholders. This is infrastructure in progress, not a production
Asset Browser.

The first implementation should provide asynchronous previews for Texture, Material, Mesh, and Model assets in Project and Inspector surfaces. It must remain independent from Scene ownership and from the production Model/Chunk/LOD/Meshlet/Hi-Z render path.

## Final acceptance audit — 2026-09-12

### Application lifecycle integration — 2026-09-16

The audit below describes the earlier unconnected state. The application now
owns `AssetPreviewApplicationSession` in `EditorLayer`, creates the service after
Project Loaded, registers Texture/Material/Model providers using project
UUID/path value snapshots, and routes Project/Inspector queries exclusively
through the service. Each editor frame resets budgets and consumes CPU results;
ReadyForGpu is retained until a renderer consumer is installed. Closing,
context replacement and ImGui cleanup shut down and join workers before project
CPU systems are released. Close cancellation/reopen creates a fresh token-scoped
session. Runtime preview work does not touch Scene history or revision.

TexturePreviewProvider now prepares genuine owned CPU pixels and ends at
ReadyForGpu (see the current update above). Material has a worker-side source
adapter for existing authored/artifact material factors; texture dependencies
use semantic defaults. Model provider registration is real, but its bounded
metadata/lowest-complete-LOD adapter is still unavailable (the current container
index reader snapshots the whole file, so it is deliberately not invoked).
Texture pixel upload, Handle publication and retirement are now connected (see
current update). Material/Model offscreen draws remain unconnected; those real
thumbnails are not claimed.

Automated coverage verifies UUID/project/generation cache identity, request
coalescing, priority ordering, CPU/GPU and per-frame budgets, stale-result
rejection, low-LOD completeness checks, and fence/timeline-style render-target
retirement. Debug builds and all 108 CTest tests pass. A Validation Layer startup
run produced no validation messages before controlled termination.

The visual acceptance items are not yet satisfied: no application owner creates
`AssetPreviewService`, registers concrete sources, pumps `ReadyForGpu`, publishes
handles, or retires those handles through `VulkanAssetPreviewRenderer`.
`VulkanAssetPreviewRenderer` allocates isolated targets but does not yet upload
Texture/Material pixels or record the Model preview draw pass. Hub/project launch
therefore cannot demonstrate real thumbnails or large previews yet.

Implemented scope is limited to Texture/Material/Model preview contracts,
Material CPU preview generation, Model lowest-complete-LOD preparation,
asynchronous cache/lifecycle policy, Project visible-row scheduling, Inspector
placeholder/interaction UI, and isolated Vulkan target ownership. Dependency
graphs, animated previews, audio, Shader and Scene thumbnails remain unimplemented.

## Current SenTwin structure

| Existing responsibility | Current SenTwin owner | Preview implication |
| --- | --- | --- |
| Project asset enumeration, selection, drag payloads, import/delete tasks | `EditorProjectPanel` and `ProjectDirectoryCache` | The panel may query a preview handle and draw a placeholder, but must not read or decode the selected file. Today `draw_entry()` renders type icons only. |
| Inspector-friendly component and missing/loading state | `EditorInspectorModel` | Inspector should consume the same preview query result as Project. It must not own preview jobs or Vulkan objects. |
| Project identity and roots | `ProjectContext` | Every request is scoped by `project_uuid`; paths are resolved only inside `assets_root`/`library_root`. |
| Installation-owned shaders/icons | `EditorRuntimeContext` | Preview shaders and fallback icons come from `shader_root` and `icon_root`, never from a guessed working directory. |
| Project load/close state and stale-operation token | `EditorProjectLifecycle` | Requests are accepted only while Loaded. Close invalidates the project preview generation before AssetManager or Renderer shutdown. |
| Source and artifact UUID lookup | `AssetRegistry` | UUID is preview identity; relative path is current resolution data, not a cache identity. Move/rename therefore does not create another preview identity. |
| Artifact dependencies and lifecycle | `PersistentArtifactRegistry` | Missing/deleting/import-failed artifacts produce explicit preview states. Dependency changes invalidate material/model previews. |
| Registry change generation | `AssetManager::artifact_registry_generation()` | A result must match the current registry generation before publication. Registry generation alone is too broad for the cache key, but is required in request validation. |
| CPU model/mesh reuse | `CpuAssetCache` through `AssetManager` | Mesh/model preview preparation should reuse keys `(uuid, artifact_format_version, content_hash)` and never synchronously deserialize in UI. |
| Texture metadata and decoded pixels | `TextureAsset` | Texture CPU work can derive a bounded preview mip while preserving declared `ColorSpace`, `PixelFormat`, usage, filter, and channel semantics. |
| Material persistent description | `CpuMaterialAsset` / current `MaterialAsset` bridge | Material preview input is an immutable CPU snapshot of factors and texture UUID bindings. It must not mutate the material document. |
| Model hierarchy and resource references | `ModelAsset` | Model preview selects a deterministic camera from aggregate bounds and resolves only the geometry/material dependencies required for the preview. |
| GPU texture upload, descriptors, fallback, retirement | `VulkanTextureSystem` | Preview publication should use a dedicated adapter/namespace and the existing upload/timeline retirement rules. Preview demand must not masquerade as Scene material demand. |
| Texture async load and residency | `TextureResidencyManager` | Its generation-safe load/upload concepts can be reused, but preview entries need a separate budget and reference class so thumbnails cannot evict production Scene textures. |
| User-visible background task state | `EditorTaskViewModel` | Add an `AssetPreview` task type only when implementation begins. Aggregate work; do not create one noisy task row per visible tile. |

Notable gaps are a preview service, typed request/result contract, preview-specific CPU scheduler, renderer bridge, ImGui-safe published handle, cache/budget, and lifecycle invalidation API. `EditorProjectPanel::select_material()` currently deserializes a material on the UI thread; preview implementation must not repeat that pattern.

## Infernux responsibility mapping

The useful Infernux pattern is query/schedule/pump/publish, not its concrete classes or path-keyed cache.

| Infernux concept | SenTwin equivalent design |
| --- | --- |
| `IResourcePreviewer` | `IAssetPreviewProvider`, registered by `AssetType`, consuming UUID-based immutable CPU input. Do not route authoritative identity by file extension. |
| `ResourcePreviewManager` | `AssetPreviewService`, owned by the loaded editor project session and coordinated by the renderer bridge. |
| Project Panel thumbnail query | `EditorProjectPanel -> AssetPreviewService::query_or_schedule(request)` returning a stable `AssetPreviewHandle` and state. |
| `QueryOrScheduleTexturePreview` | `TextureAssetPreviewProvider`: artifact resolution and bounded mip decode on CPU; upload through renderer bridge. |
| `QueryOrScheduleMaterialPreview` / `MaterialPreviewRenderer` | `MaterialAssetPreviewProvider` plus `VulkanAssetPreviewRenderer`: immutable material snapshot, controlled sphere/plane, preview-only lighting and target. |
| `QueryOrScheduleMeshPreview` / `GPUMeshPreview` | `MeshAssetPreviewProvider` plus the same preview renderer: CPU bounds/camera preparation followed by preview-only indexed rendering. Model previews reuse the provider with hierarchy bounds. |
| `PumpPreviewTasks` | One `AssetPreviewService::pump(frame_context)` call at the renderer/editor frame boundary. Multiple UI callers only query and never pump independently. |
| `generation`, `readyGeneration`, `inFlight` | `request_generation`, `ready_generation`, and `in_flight_generation`, validated with project, registry, artifact, renderer, and upload generations. |
| Stale preview returned while refresh runs | Keep the last published handle until the replacement is atomically ready, unless the asset is deleted/project scope changes. |

SenTwin should not copy Infernux's absolute-path resource keys, UI-owned loading, Python binding surface, or shared production-residency demand. UUID and Artifact identity are already stronger SenTwin primitives.

## Proposed contracts

```text
AssetPreviewKey
├── ProjectUuid
├── AssetUuid
├── AssetType
├── ArtifactFormatVersion
├── ArtifactContentHash
└── PreviewVariant
    ├── SizeClass
    ├── ColorDisplayMode
    ├── Background
    └── ProviderVersion

AssetPreviewState
├── Status: Missing | Queued | PreparingCpu | WaitingGpu | Ready | Failed | Cancelled
├── RequestGeneration
├── InFlightGeneration
├── ReadyGeneration
├── RegistryGeneration
├── RendererGeneration
├── LastRequestedFrame
├── PublishedHandle
└── DiagnosticCode

AssetPreviewRequestIdentity
├── ProjectUuid
├── ProjectLifecycleOperationToken
├── AssetPreviewKey
├── RequestGeneration
├── RegistryGeneration
├── ArtifactGeneration/ContentHash
├── RendererGeneration
└── UploadGeneration
```

`AssetPreviewHandle` is an opaque, generation-checked UI handle. It is not a `VkImage`, `VkImageView`, descriptor address, `GpuTexture*`, or `ImTextureID` owned by Project/Inspector. The renderer bridge converts a currently valid published handle to the UI texture identifier for the current frame.

Suggested API:

```text
query_or_schedule(AssetPreviewRequest) -> AssetPreviewQueryResult
invalidate_asset(ProjectUuid, AssetUuid, reason)
invalidate_dependency(ProjectUuid, AssetUuid, reason)
pump_cpu_completions(budget)
pump_render_thread(frame_context, gpu_budget)
release_unused(completed_gpu_serial)
begin_project_close(ProjectUuid)
shutdown_renderer(completed_gpu_serial)
```

Queries are idempotent. Repeated visible tiles update `LastRequestedFrame`, but only one generation is in flight for a key. A content change increments `RequestGeneration`; the old ready image may remain visible while the new generation is prepared.

## Thread boundaries

### UI/main thread

- Enumerate visible Project rows and Inspector selection.
- Resolve a source path to UUID through `AssetRegistry` when necessary, then query by UUID.
- Draw Ready, Loading, Missing, and Failed placeholders.
- Never call asset serializers, `load_cpu_*`, image decode, filesystem reads, Vulkan creation, queue submission, or fence waits.
- Submit visibility priority and size class only. Scrolling offscreen lowers priority and eventually permits eviction.

### CPU worker threads

- Receive immutable request identity and resolved artifact path captured by the service.
- Read/decode Texture artifacts; load Material snapshots; obtain Model/Mesh CPU assets through `AssetManager`/`CpuAssetCache` APIs.
- Resolve material dependency UUIDs using a captured registry snapshot/generation.
- Calculate bounds, preview camera, mesh draw description, and optional CPU fallback pixels.
- Never access ImGui, Vulkan, mutable Scene objects, `EditorProjectPanel`, or live Registry containers.
- Publish immutable completion records to a thread-safe queue. Completion does not make a preview Ready.

### Render thread

- The sole owner of preview render targets, images, views, samplers, descriptors, command buffers, and upload tickets.
- Consume a bounded number of CPU completions per frame.
- Upload texture previews or render material/mesh/model previews into preview-only targets.
- Publish `ReadyGeneration` only after upload/render completion and descriptor visibility are confirmed.
- Retire replaced images/descriptors using the existing frame fence/timeline policy. Never wait for device idle during ordinary invalidation.
- Use a dedicated preview pass and budget. It may share immutable `GpuMesh`/`GpuTexture` cache entries where safe, but must hold explicit Preview references and must not affect Scene demand, Chunk demand, LOD selection, Hi-Z history, or production draw caches.

## Provider behaviour

### Texture

Prefer an appropriate existing mip or generate a bounded thumbnail on a worker. Respect sRGB for Color/Emissive and linear display transforms for Normal/Data/Metallic/Roughness. The preview variant includes display mode because the same UUID can have different visualizations. Do not alter `TextureAsset` or production residency state.

### Material

Capture material factors and texture UUID bindings. Dependency UUID/content changes invalidate the material preview. Render a preview-only sphere with a fixed camera, neutral environment, and deterministic light. Missing textures use the existing semantic fallback and return ReadyWithFallback rather than mutating the material. No `.mat` or production pipeline format change is required.

### Mesh and Model

Use artifact bounds to fit a deterministic camera. Mesh previews render one mesh; model previews render the resolved hierarchy using existing immutable CPU geometry. Preview selection must not request every production Chunk/LOD. First implementation should use a bounded whole-mesh or explicit preview-safe LOD; if unavailable, show the type placeholder. Never submit preview geometry into `SceneRenderData`, `RenderProxy`, Picking, Visibility, or Chunk Demand.

## Cache, budget, and priority

- Authoritative key is `ProjectUuid + AssetUuid + AssetType + ArtifactFormatVersion + ArtifactContentHash + PreviewVariant + ProviderVersion`.
- Absolute/source paths are lookup data only. Move or rename with unchanged UUID/content reuses the preview.
- Default size classes should be finite (for example 64, 128, 256); do not key by every pixel size.
- Maintain separate CPU pixel and GPU preview budgets, entry-count limits, and per-frame CPU/GPU scheduling budgets.
- Priority order: selected Inspector asset, visible Project tiles, recently visible stale refresh, background/offscreen.
- Pin only placeholders and currently displayed handles. LRU entries are retired, not synchronously destroyed.
- A single oversized result may be shown without caching or downscaled before upload; it must not evict the production texture cache.

## Invalidation and stale-result rejection

Increment the entry request generation and reject older completion when any relevant condition changes:

- Artifact content hash or format version changes after import/reimport.
- Material persistent fields or any referenced texture artifact identity changes.
- Asset is deleted, becomes Missing/Deleting/ImportFailed, or UUID changes.
- Preview variant/provider/shader version changes.
- Registry rebuild changes the resolved artifact identity.
- Project lifecycle operation token changes, project closes, or another project loads.
- Renderer generation changes after device/swapchain/preview-pass recreation.
- Preview request is cancelled or evicted before publication.

Move/rename alone does not invalidate if Project UUID, Asset UUID, artifact identity, and dependencies are unchanged. Scene switch, Play/Pause/Stop, Scene revision, Transform edits, visibility, and runtime residency are not preview invalidation causes.

Every CPU, render, upload, and publication result validates the complete request identity. A stale completion may warm an immutable CPU cache only when its artifact key still matches; it must not overwrite a newer published preview.

## Resource lifetime and shutdown order

1. `EditorProjectLifecycle::begin_close` makes the service reject new requests and increments its project generation.
2. UI releases selection/display leases; queued CPU work receives cancellation.
3. CPU results arriving afterward are discarded by identity.
4. Render thread stops accepting preview GPU work and retires upload/render resources at their last-use serial.
5. Preview handles become invalid before `VulkanTextureSystem`, renderer, `AssetManager`, or ProjectContext are destroyed.
6. Device-idle destruction is reserved for final renderer shutdown after the existing shutdown policy has made it safe.

No preview state owns raw pointers to Project, AssetManager, Registry entries, CPU assets, GPU assets, Vulkan objects, or ImGui controls across asynchronous boundaries. Worker payloads may own immutable `shared_ptr<const ...>` CPU snapshots; Vulkan ownership remains inside the renderer-side service.

## Suggested file structure

```text
src/editor/asset_preview/
├── AssetPreviewTypes.h
├── AssetPreviewService.h/.cpp
├── AssetPreviewCache.h/.cpp
├── IAssetPreviewProvider.h
├── TextureAssetPreviewProvider.h/.cpp
├── MaterialAssetPreviewProvider.h/.cpp
├── MeshAssetPreviewProvider.h/.cpp
└── ModelAssetPreviewProvider.h/.cpp

src/rhi/vulkan/asset_preview/
├── VulkanAssetPreviewBridge.h/.cpp
├── VulkanAssetPreviewRenderer.h/.cpp
├── VulkanPreviewRenderTarget.h/.cpp
└── VulkanPreviewRetirementQueue.h/.cpp

shaders/asset_preview/
├── preview_mesh.vert
└── preview_material.frag

tests/editor/
├── AssetPreviewServiceTests.cpp
└── AssetPreviewLifecycleTests.cpp

tests/rhi/
└── VulkanAssetPreviewPolicyTests.cpp
```

`EditorProjectPanel` and Inspector receive only `IAssetPreviewQuery`; the concrete renderer bridge is composed at the editor/renderer boundary. This avoids putting Vulkan headers into editor panels.

## Recommended implementation sequence

1. Add UUID-based types, state machine, cache policy, fake providers, generation tests, and lifecycle cancellation without UI or Vulkan.
2. Add Texture CPU preparation and renderer-thread upload bridge with placeholder/stale-return behaviour.
3. Integrate Project visible-row queries and Inspector selected-asset query. Remove preview-related synchronous reads from UI paths.
4. Add preview render target and Material preview using immutable material snapshots.
5. Add Mesh, then Model preview with deterministic bounds camera and preview-only resource references.
6. Add budgets, task aggregation, retirement tests, Validation Layer check, project-switch/shutdown tests, and documentation metrics.

Each stage must preserve current Scene rendering and pass full CTest plus `SenTwinEditor` Debug build before continuing.

## Explicit non-goals

- No Scene mutation, command history, Scene revision, or Scene save changes.
- No changes to asset, material, model, mesh, texture, or Artifact formats.
- No production ModelInstance, RenderProxy, SceneRenderData, Picking, Visibility, Chunk, LOD, Meshlet, or Hi-Z integration.
- No synchronous Project/Inspector file loading or Vulkan work.
- No animated previews, turntables, user-configurable preview scenes, disk thumbnail database, or preview baking in the first version.

## Project tree/grid final acceptance — 2026-09-18

### Implemented and inspected

- ProjectPanelState owns directory navigation, stable asset identities, range anchor,
  search and thumbnail size. Project selection does not overwrite GameObject selection;
  Inspector explicitly chooses its display source.
- Toolbar navigation/search, directory-only left tree, adjustable split and right
  virtual grid are connected. Versioned ProjectDirectoryDisplayList is reused until
  current-directory generation/search changes; the grid introduces no recursive scan.
  Existing background full Refresh remains available.
- AssetGridLayout clips rows; AssetCell and preview queries run only for visible cells.
  One cell hit region covers image/name; aspect fit, fixed name area, UTF-8 labels,
  ellipsis, tooltip and themed hover/selection feedback are shared.
- Interaction controller routes single/Ctrl/Shift selection, blank clearing, directory
  double-click, existing resource opening, context menu and existing rename/drag paths.
  Hidden-by-search selection is retained; actual deletion clears invalid identities.
  Unsupported batch actions are disabled. Existing Material/Model/Scene payloads are
  reused; independent Mesh drag/rename capabilities are not invented.
- Project and Inspector share the application-owned AssetPreviewService/providers,
  with separate size/settings keys and Inspector priority. Texture uses real pixel
  upload, Material uses an approximate CPU PBR sphere followed by the same upload,
  Model uses independent GPU indexed offscreen drawing and minimum complete LOD.
  Inspector big previews and existing model orbit/zoom/reset are connected.
- CPU/GPU session and request checks reject obsolete results. Moves retain UUID
  identity; deletion/Reimport invalidate results. Handles/descriptors/targets retire
  after their last GPU use; normal-frame retirement is bounded. Closing stops requests
  before releasing project state. Preview is not Scene visibility or Active Model Demand.

### This acceptance run

Debug SenTwinEditor build succeeded. All 16 relevant CTest cases passed. Actual GPU
Texture upload/sampling and Model offscreen indexed drawing ran (not skipped):
validation errors = 0 for both. Model fixture recorded 2 draws / 2 triangles and
506 red + 506 green output pixels. The Vulkan loader separately reported two missing
Steam layer JSON files; this is not a warning-free machine configuration.

Large-directory fixture: 10,000 real temporary files; 120 cached scrolling queries;
960 px width / 600 px viewport / 64 px thumbnails; maximum 66 visible cells;
1 list rebuild and 120 list cache hits. Initial display-list build = 515.487 ms;
cached list query + layout = 0.018225 ms/frame (Debug, single run, concurrent tests).
These are CPU fixture measurements, not real editor UI/frame or preview-cache timing.
The test cleans up its own temporary directory.
Actual editor GridBuildMs and PreviewCacheHit during large textured-directory scrolling
remain unverified; runtime Trace already records these counters. No task-storm claim
is made for an unobserved user session.

### Remaining limits and manual acceptance

Automated contract/GPU fixtures do not validate real Project/Inspector presentation,
industrial-model completeness, mouse/keyboard routing, Hub project switching or full
Editor shutdown. These remain manual checks, not silently accepted functionality.
The model preview owns preview geometry buffers rather than fully sharing all Scene
GpuMeshCache geometry. Material texture dependency invalidation conservatively folds
registered texture generations; a precise reverse-dependency index remains future work.
The legacy material picker still has its own scan/I/O behavior; it is not the grid
display-list or preview query path. Final shutdown uses the existing device-safe drain,
not a claim of fully asynchronous shutdown. This is not a complete production Asset Browser.

Manual checklist:

1. Check narrow/wide toolbar, breadcrumbs, Back/Forward/Up, split resize and directory tree.
2. Keep a Cube selected; navigate/select Project assets and return to GameObject Inspector.
3. Check single/Ctrl/Shift/blank selection, search-hidden selection, double-click once,
   right-click on selected/unselected assets, supported rename and existing drag targets.
4. Scroll a large real directory; record TotalAssetCount, VisibleCellCount, GridBuildMs,
   DirectoryListRebuildCount/CacheHit and preview cache/task counters from Trace.
5. Check real Texture, Material sphere and small/industrial Model thumbnails, loading,
   missing and failure states; verify Inspector uses a larger preview.
6. Rapidly switch assets; orbit/zoom/reset Model preview; hide/collapse Inspector.
   Confirm no wrong-asset image and no Scene Modified/Undo change.
7. Delete during Texture upload / Model render; Reimport Material/texture dependencies;
   rename/move through supported operations and check UUID continuity.
8. Switch Project A/B, close/reopen, evict/replace previews, then shut down after GPU work.
   Inspect Validation/Trace for stale publication, premature destruction and errors.

Model Mesh/Material subasset expansion is explicitly a later stage. No unsupported
subasset hierarchy/data is fabricated. Dependency graph, animation, audio, Shader
and Scene preview types are also outside this acceptance.
## Project page comparison and regression — 2026-09-19

This pass used the local Infernux `ProjectPanel.cpp` implementation and its
1245×653 repository demo screenshot as the reference. The live SenTwin Editor
was observed at 856×512 and 1707×1021; a live Infernux editor with identical
DPI, window and directory content was not available. Therefore pixel-for-pixel
parity is **not verified**.

The SenTwin Project page now follows the reference structure: a single `Path:`
label, directory-only tree (200 logical px when space permits), right-side
64 logical px grid, and `[..]` inside the grid. Back/Forward/Up, search and
nonfunctional View controls were removed. Project-only styling sets the gray
surface, 12×8 grid padding, 14 px tree indent, 64 px aspect-fitted image,
single-line centered filename without extension, Project-only gray surface,
neutral hover overlay and
2 px red selection outline. Layout scales for DPI and keeps a usable one-column
grid in a narrow panel. Refresh/Import remain in the existing context menu.
This does not change the global theme.

One AssetCell input region covers image and label. The interaction controller
uses stable UUID/path identity; release (not press) selects, a drag release
does not select/open, a second release on the same item within 0.4 s opens
once, Ctrl toggles and takes precedence over Shift, and Shift uses the current
primary asset in the current list order. Selected-item right-click preserves
the selection. Model/Scene rename now edits the inline name area through the
existing deferred file-operation path; unsupported batch operations and model
Mesh/Material subasset expansion remain absent. Project selection does not
change GameObject selection. No new preview/asset architecture was introduced.

Live SenTwin observations: Texture images, Material CPU-approximation sphere,
Model GPU thumbnail and the corresponding larger Inspector Material/Model
previews were visible and Ready. The Project tree opened the Model and Material
directories. This is visual evidence for the observed assets, not a proof for
every texture, industrial model, drag/drop destination or directory size.

Build: SenTwinEditor Debug succeeded. Relevant CTest: 17/17 passed, including
Project state/layout/cache, preview service/providers and real Texture/Model GPU
fixtures. GPU Validation fixtures recorded zero validation errors; the Vulkan
loader also reported two missing optional Steam JSON manifests. The live
SenTwin startup log enabled VK_LAYER_KHRONOS_validation. Full live Editor
shutdown could not be completed because window automation detected user input;
do not infer a clean shutdown from the fixture tests.

The 10,000-file CPU fixture remained one display-list build and 120 cache hits
over 120 scrolling queries, with at most 66 visible cells. Live small-directory
Trace showed 2 total/2 visible cells, 1 preview cache hit, and roughly
0.35–0.74 ms GridBuildMs samples; list rebuild count held at 4 while cache
hits increased from 6716 to 7556. These observations do not establish live
10,000-item GPU/preview behavior. Grid rendering still uses the existing
ProjectDirectoryCache and only queries previews from clipped visible cells.

Still unverified in live UI: comparable Infernux screenshot at the same DPI,
Ctrl/Shift selection, inline rename, resource drag/drop, delete, Reimport,
project switch, large-directory scrolling, handle replacement/eviction and
full Editor shutdown. Deletion/Reimport were not run on the user's project.
The GPU fixtures exercise deletion during submitted upload and Model indexed
rendering/retirement, but cannot replace those UI/lifecycle checks.

The Infernux runtime PNG icons and PingFang font have no adequate per-asset
provenance for SenTwin redistribution; they were not copied. SenTwin keeps
centralized text placeholders and its licensed Inter font. Independent model
Mesh/Material subasset enumeration/expansion is a future data-model task.
SenTwin does not claim Infernux's complete asset creation, clipboard, prefab or
subasset workflow.
