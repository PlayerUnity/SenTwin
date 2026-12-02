# Prefab pure-data model (version 1)

This document describes the version-1 `.prefab` data model. The current MVP also
supports creation, registration, instantiation and limited instance overrides;
see `architecture.md` for workflow boundaries. Naming compatibility follows
[asset-naming.md](asset-naming.md).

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
instance linkage. SenTwin intentionally avoids its name-path Override identity:
renaming a node must not change the node's identity. Prefab instance links and
supported overrides persist in `.scene` and participate in Scene Undo and Play
restore. Apply, nested Prefabs, variants and structural overrides remain outside
the MVP.
