# Asset naming

The official product name is SenTwin. Use SenTwinEditor, SenTwinHub, SenTwinPlayer,
SenTwin.ScriptCore, the sentwin C++ namespace and SENTWIN build/environment prefixes.
All new documentation, generated templates and commands must use these names.
Historical binary format aliases are read-only compatibility, never current branding.

New asset extensions, serialized asset type names, default filenames and UI asset labels must use descriptive names without `n` or `SenTwin` product prefixes. Follow `docs/asset-naming.md`: `.scene`, `.prefab`, `.input`, `.mat`, `.model`, `.mesh`, `.texture` and `.project` are canonical. Legacy spellings are compatibility aliases only; preserve existing UUIDs when migrating files. Product executable, namespace and API names such as SenTwinEditor, SenTwinPlayer and SenTwin.ScriptCore remain product names.
