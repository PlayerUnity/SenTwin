# Prefab pure-data model (version 1)

This document describes the version-1 `.prefab` data model. The current MVP also
supports creation, registration, instantiation and limited instance overrides;
see `architecture.md` for workflow boundaries. Naming compatibility follows
[asset-naming.md](asset-naming.md).

## Generated model Prefab roadmap

The model importer publishes read-only model Prefab templates for supported
static models. A template's stable asset UUID resolves to its owning
`.model` Artifact through the persistent Registry. The current placement path
uses ModelComponent. A later phase will materialize a real GameObject subtree through the
shared Prefab instantiation path. Each instance will keep its own Scene
GameObjectIds, root placement and authored overrides.

The source type controls template writes. Reimport publishes generated
templates. Supported Apply commands write to the selected writable user
`.prefab` or to a writable Model Prefab Variant.
The existing version-1 `.prefab` rules below describe the current serializer.
The [model import architecture](model-import-architecture.md) and
[implementation roadmap](model-prefab-implementation.md) define the new
source identity, instance reconciliation and compatibility gates.

## Identity and file format

`AssetHandle::uuid` identifies the Prefab asset independently of its path.
`PrefabNodeId` identifies a node *within that asset*, independently of its
name, order, or any Scene object. A placed instance maps each `PrefabNodeId`
to a different, stable Scene `GameObjectId`, and records its instance-root
`GameObjectId`. Two instances share template node IDs but never Scene IDs.

The implemented UTF-8 JSON version-1 envelope is `asset_type: "Prefab"`,
`format_version: 1`, `asset_uuid`, `root_node_id`,
`nodes`, and `object_references`. Each flat node contains `id`, `parent_id`
(empty for the only root), zero-based contiguous `sibling_index`, `name`,
`active`, and the existing typed `ComponentSnapshot` collection. This retains
local Transform and current Camera, DirectionalLight, MeshRenderer, Model,
Behavior and Script persistent data. Mesh, Material, Model, Script and Behavior
asset references retain UUIDs only; missing assets retain their UUIDs and are
not resolved or loaded by validation. Root placement under a Scene parent is
instance state, not template parentage.

Behavior/Script GameObject-valued properties use an empty `GameObjectId`
placeholder and a typed `object_references` entry addressing a target
`PrefabNodeId`. A nonempty Scene `GameObjectId` inside a template is rejected;
capture/instantiate code must explicitly remap internal references.
External GameObject references are not supported in version 1. Empty optional
references remain empty. No live pointers, GPU data, upload tickets, runtime
state, or Editor history belong in this model.

Validation rejects unsupported versions, invalid UUIDs, duplicate or missing
node IDs, absent Transform, duplicate/invalid components, missing parents,
cycles, disconnected or multiple roots, noncontiguous sibling indices, invalid
reference slots, and incomplete/colliding instance mappings. Components use
`type` and `version` fields; Transform rotation is `rotation_xyzw`. The loader
fully validates a candidate before replacing the caller's data. Missing resource
UUIDs are retained without asset or GPU loading.

Saving writes a sibling temporary file and atomically replaces the destination.
It refuses to change the embedded UUID of an existing Prefab. The AssetRegistry
scanner reads `.prefab` identity from the document, so a move or rename retains
the UUID; malformed files produce scan issues. The Project panel displays a
Prefab type placeholder (`[P]`); Project drag instantiation uses the existing command workflow.

Infernux informed the versioned envelope, prefab-local IDs, and separate
instance linkage. SenTwin uses stable template node IDs across renames.
Prefab instance links and supported overrides persist in `.scene` and
participate in Scene Undo and Play restore.

## Single-field Apply

Apply writes one Camera Field of View override back to the source `.prefab`.
The preview covers same-source instances in the current Scene. An inherited
field follows the new template value. A different local value remains an
override. Other authored instance fields are preserved.

Apply writes the Prefab immediately. The current Scene becomes dirty and its
instance changes are persisted by the usual Scene Save. Saved Scenes use their
stored baselines to resolve newer FOV values when opened, without a disk rewrite
during loading. The loader refreshes the baseline when FOV accounts for the
entire source difference.

Apply, Undo, and Redo compare the complete expected source bytes before
committing. The editor reserves history and prepares the instance changes
before opening the source write transaction. The source file and its byte
comparison are guarded by a Windows filesystem transaction. Source volumes
without that capability support read-only planning. Scope changes or external
source changes require a fresh preview before a new Apply.

Nested Prefabs, structural overrides and bulk Apply remain outside the
ordinary Prefab Apply workflow.

## Model Prefab Variant (version 2)

A user creates a Variant from the generated Model Prefab summary in the Project
asset Inspector. The resulting `.prefab` has an independent UUID. It stores
the generated Prefab UUID, the base generation at authoring time, and material
overrides keyed by PrefabNodeId, slot ID and embedded Mesh UUID. The current
published base supplies the hierarchy and geometry. Variants support one level
above a generated static model.

Scene instances inherit the generated defaults, then the Variant material
overrides, then their own slot overrides. Scene Clear and Revert restore Variant
inheritance. Base Reimport follows the same stable identities as generated
instances. Missing bases and removed override targets report conflicts and
preserve the saved authoring data.

On the Scene instance root, Preview Apply shows the selected material slot and
the writable Variant destination. Confirmation writes that asset and updates the
open Scene. Save persists the Scene changes. Apply, Undo and Redo use the same
guarded source transaction as ordinary Prefab Apply. The generated base remains
read-only. Player packages include the Variant, its base container and the
dependent materials and textures.

## Ordinary Prefabs with model occurrences (version 3)

Save an ordinary Scene parent containing generated Model Prefab or Model Variant
instances as a `.prefab`. Each occurrence is identified by its outer-local root
node ID. It records the inner source UUID, a source baseline, and the mappings
from its saved outer-local node IDs to the source's node IDs. Each placement
allocates independent Scene IDs. The captured tree provides placement, authored
values and a Missing fallback. Geometry stays in the published Model container.

The outer template owns its ordinary nodes. The inner model or Variant owns
its own linked nodes, including nodes added by Reimport. Scene instances
reconcile these nodes against the inner baseline. The saved parent asset stays
at its authored baseline and can reconcile against the current source at
placement. Script and Behavior GameObject references and UI Button target
references can be remapped within one scope. References between the outer
scope and an occurrence, or between occurrences, are rejected when saving.

**Unpack Outer Prefab** detaches the outer association and its occurrence
markers. Inner source links, values and references stay in place. Undo
restores the original outer and occurrence identities. To detach an inner
instance, use its regular Unpack after unpacking the outer instance. The
outer Camera Apply scope contains ordinary nodes only. Inner material Apply
requires the actual writable Variant source. A generated source is read-only.

Version 3 supports one composition level above a generated static model or
its single writable Variant. An ordinary Prefab cannot itself be used as an
inner asset. Player follows both source relationships, ships each referenced
Variant once, and shares published model containers and mesh data.
