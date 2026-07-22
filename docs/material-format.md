# Nexus Material Asset Format

Material assets are stored as standalone JSON files with the `.nmat` extension.

Version 1 represents the runtime `MaterialAsset` shape that exists today:

```json
{
    "asset_type": "Nexus.Material",
    "format_version": 1,
    "uuid": "6f011c3d-6cb2-9d22-5f9b-0000f6e50140",
    "name": "Default Material",
    "material": {
        "base_color": [1.0, 1.0, 1.0],
        "roughness": 0.5,
        "metallic": 0.0,
        "texture_slot": ""
    }
}
```

## Fields

- `asset_type`: must be `Nexus.Material`.
- `format_version`: integer format version. Current version is `1`.
- `uuid`: stable asset UUID used by scene files and editor references.
- `name`: editor-visible material asset name.
- `material.base_color`: RGB color as three floating point values.
- `material.roughness`: floating point roughness value.
- `material.metallic`: floating point metallic value.
- `material.texture_slot`: optional texture reference slot. Empty string means no texture.

## Compatibility Rules

- Loaders must reject files with a different `asset_type`.
- Loaders must reject unsupported `format_version` values instead of silently guessing.
- Required fields are explicit in version 1. Missing fields should fail loading so broken assets are visible early.
- Scene files may continue storing inline material data during the transition, but the target direction is for scene objects to reference Material assets by UUID.
