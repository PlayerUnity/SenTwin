# Mesh Optimization and Chunk Architecture

## Import pipeline

Nexus performs Mesh optimization after Assimp has converted an `aiMesh` into
the engine-owned `MeshAsset`. Assimp types never enter this stage.

The current pipeline is:

1. Preserve the source `ModelNode` hierarchy and `SubMesh` material boundary.
2. Normalize `base_vertex` into the 32-bit index buffer.
3. Spatially order triangles independently inside each `SubMesh`.
4. Split the ordered triangle list into chunks.
5. Optimize vertex-cache locality and overdraw inside each chunk.
6. Remap all vertex streams for improved vertex-fetch locality.
7. Recalculate Mesh, SubMesh, and Chunk bounds.

The default chunk limit is 16,384 triangles. A chunk never crosses a SubMesh,
so a chunk always has one material. Import settings and importer version are
part of `.meta` invalidation; changing the chunk threshold causes reimport.

## CPU and Artifact data

`MeshChunk` stores:

- contiguous index range;
- source SubMesh index;
- material reference;
- unique vertex count;
- local-space AABB.

Mesh Artifact format version 3 stores Chunk metadata in the descriptor while
keeping vertex and index payloads in binary sections. Version 2 Mesh Artifacts
remain readable but contain no Chunk metadata. Reimport upgrades them to
version 3.

## Runtime boundary

Each imported Chunk stores LOD0 plus up to three simplified levels generated
with `meshopt_simplify`. The default reduction ratio is 0.5 per level. Nexus
stores the resulting error and selects a level from camera distance relative
to the Chunk bounds.

Mesh Artifact format version 4 adds a binary LOD index section. Versions 2 and
3 remain readable; reimport upgrades the source to version 4.

At runtime each Chunk owns independent compact Vertex and Index buffers.
Shared source vertices are remapped to Chunk-local indices, allowing Vulkan
memory for an individual Chunk to be destroyed without unloading its model or
sibling chunks. CPU upload payloads remain available for reload.

The renderer currently applies:

- a 512 MiB Chunk GPU residency budget;
- nearest-first residency selection across active model instances;
- at most eight new Chunk load requests per frame;
- asynchronous upload through the reusable Vulkan staging queue;
- distance-based LOD selection;
- release of non-selected Chunk Vulkan buffers after in-flight upload
  completion.

This is GPU residency streaming. Artifact range reads and CPU payload eviction
are a later extension; the current implementation retains compact CPU Chunk
payloads so an unloaded Chunk can be restored without parsing the source model.

## Visibility and instancing

The editor Scene view extracts six normalized Frustum planes from the Vulkan
view-projection matrix. Chunk world-space AABBs outside the Frustum are excluded
from both residency requests and draw generation.

Visible Model Chunk draws are grouped only when all of the following match:

- `GpuMesh`;
- Chunk index;
- selected LOD;
- material reference;
- Vulkan material pipeline.

Each batch writes model matrix, normal matrix, base color, and material factors
to a persistently mapped per-frame instance Vertex Buffer. The renderer then
uses one indexed draw with `instanceCount > 1`. Legacy meshes and batches that
overflow the 65,536-instance frame buffer retain the direct draw fallback.

Chunking does not merge nodes, flatten the model hierarchy, or combine
different materials. This is required for industrial and digital-twin models.
