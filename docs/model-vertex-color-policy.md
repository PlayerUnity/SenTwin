# Imported model vertex colors

## Diagnosis (2026-10-15)

The user model `bbbbbbbb.fbx` contains a `Box001` mesh with black and white
vertex colors. A read-only source import found 655 black / 2171 white vertices
after deduplication, including 334 fully black triangles. The material has one
base-color texture. Previously `mesh.frag` unconditionally multiplied these
auxiliary colors into the textured base color, making the black faces dark even
though the texture was present. No source geometry, normals or lighting changes
are required for this fix.

## Policy

- Imported CPU materials serialize optional `useVertexColors` in their existing
  material artifact payload. Missing fields load as `false`, including existing
  artifacts; UUIDs, texture bindings and mesh color streams are unchanged.
- `MeshImportSettings::import_vertex_colors` still controls retaining streams.
  `use_vertex_colors` independently controls whether imported materials use them.
  Both must be enabled to opt in. Default material tinting is off.
- Project context menu → Model Import Options → Use Vertex Colors sets the
  persisted project import default. It applies to subsequent import/reimport,
  not as a live instance override. Existing intentionally vertex-painted models
  without an explicit material field need opt-in reimport to retain tinting.
- Project settings without the new optional field default to off. Corrupt
  settings are not overwritten by the UI toggle. Import settings hashing includes
  the option so reimport does not incorrectly skip a policy change.
- ModelInstance copies the material option and includes it in its immutable
  material signature. Shared packing handles both instanced/indirect and direct
  model submission. Bit 11 means ignore vertex tint; other material bits and
  instancing are unchanged. Unflagged legacy/procedural draws retain their
  previous vertex-color behavior.
- This does not add a live per-material Inspector editor. The opt-in entry is
  the project model import option. Material/model preview's existing simplified
  geometry shading is not expanded in this fix.

## Verification

Regression tests cover default preservation-without-tint, opt-in and omitted
streams, stable UUIDs, settings hash changes, material roundtrip and old artifact
fallback, runtime flag propagation/signature invalidation, unrelated flag bits,
and project settings persistence/old-file defaults. Real editor wall appearance
must be checked separately; automated import tests alone are not visual proof.

2026-10-15 verification result: SenTwinEditor Debug and the four updated test
targets built successfully. CTest passed 4/4: SenTwinAssetImportTests,
SenTwinModelArtifactTests, SenTwinModelInstanceTests, SenTwinProjectSettingsServiceTests
(10.39 seconds). The editor was launched against the existing acceptance project;
its log enabled VK_LAYER_KHRONOS_validation and contained no VUID/Validation Error
or fatal error at the time of inspection. This is a startup/render check, not a
full GPU shutdown or every-draw-path validation. The user reported “我已经验收”;
further UI operations were stopped. No model reimport or scene save was performed
as part of this visual check. Release was not rebuilt in this task.
