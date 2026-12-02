# Component Property Coverage

2026-11-08: Point/Spot add CastShadows, ShadowStrength, ShadowBias, ShadowNormalBias and ShadowResolution in their existing stable property namespaces.
All ten are command/edit-session/snapshot/Scene/Prefab/runtime-mutation fields, with validation shared by native and C# access.
Renderer slots, image handles, readiness and generations remain runtime-only, never authored properties. Configuration does not yet enable visible local shadows.
See [local shadow configuration/resource plan](local-shadow-plan.md).

This file records which serialized component fields are eligible for the
type-safe `ComponentPropertyRegistry`. Runtime state and asset-owned data are
deliberately excluded.

## ModelComponent

There are currently no ordinary editable persistent properties to register.

- `model_ref` is a persistent asset UUID, but resource switching is outside
  the current `ComponentPropertyCommand` scope and the property is read-only.
- `runtime_instance` is a transient non-owning runtime pointer. It is never a
  property value and is not written to a Scene.
- node count, loading state, progress, coverage, node selection, mesh bindings,
  and source paths shown by the Inspector are runtime diagnostics, not
  editable component properties.

## MeshRendererComponent

There are currently no ordinary editable persistent properties to register.

- `mesh_ref` and `material_ref` are persistent asset UUIDs, but are read-only
  in the registry until their resource switching commands are implemented.
- base color, roughness, metallic, and texture slot in the current Inspector
  edit the referenced Material asset/work copy. Scene serialization does not
  persist them as `MeshRendererComponent` fields.
- the Vulkan model draw pass derives double-sided pipeline selection from
  imported material data. `MeshRendererComponent` does not own a Double Sided,
  Cast Shadow, or Receive Shadow field.

Consequently, changing these components through the property command cannot
currently invalidate RenderProxy, Bounds, Picking, Visibility, Material, or
Pipeline generations. No placeholder properties are registered to simulate
those effects.
