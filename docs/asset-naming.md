# Asset naming convention

`SenTwin` is the product name, not part of an asset type or filename. New project assets use descriptive, unprefixed extensions:

| Asset | New extension | Legacy extension accepted for reading |
| --- | --- | --- |
| Scene | `.scene` | `.nscene` |
| Prefab | `.prefab` | `.nprefab` |
| Input Actions | `.input` | `.ninput` |
| Material | `.mat` | `.nmat`, `.nmaterial` |
| Runtime Material artifact | `.material` | `.nmaterial` |
| Model, Mesh, Texture artifacts | `.model`, `.mesh`, `.texture` | `.nmodel`, `.nmesh`, `.ntexture` |
| Static Environment artifact index | `.environment` | None |
| Project | `.project` | `.nproject` |
| Artifact registry cache | `ArtifactRegistry.registry` | `ArtifactRegistry.nregistry` |

New JSON envelopes write neutral `asset_type` values (`Material`, `Prefab`, `InputAction`). Readers accept the historical product-prefixed tags as read-only compatibility, as well as `SenTwin.Material`, `SenTwin.Prefab`, and `SenTwin.InputAction`. Historical prefix bytes are retained explicitly in compatibility checks, not used as current branding. Format versions and UUID identities do not change. Legacy extensions and tags are compatibility aliases, not names for new assets.

Registry caches are written as `ArtifactRegistry.registry`. If that file is absent, the loader can read the legacy cache; a present but damaged canonical file is reported as damaged, never silently replaced with legacy data. Skeleton and Animation artifact names likewise use `.skeleton` and `.animation`; their old `n` spellings remain type-recognition aliases.

New Player packages normalize legacy resource extensions in their Manifest paths while preserving source UUIDs and copying file contents unchanged. Existing source projects and previously published packages remain readable.

Do not use an `n`/`SenTwin` prefix when introducing another asset extension, serialized asset type, template filename, or UI asset label. Executable and API product names such as `SenTwinEditor`, `SenTwinPlayer`, and `SenTwin.ScriptCore` are unaffected. For existing external projects, use the project's move/rename workflow so UUID and references remain intact. Explicitly requested migrations must preserve UUIDs and persistent data, avoid overwriting collisions, and back up untracked originals.
