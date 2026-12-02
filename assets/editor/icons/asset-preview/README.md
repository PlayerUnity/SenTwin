# Asset preview icon provenance

2026-10-19: user-authored replacement PNGs are now stored separately in
`../custom`; see its README for source authorization, checksums, connected and
unconnected artwork. Project uses those optional images before the vector
fallback below. No artwork was read from or copied out of Infernux.

No Infernux runtime icon is stored in this directory.

Project now renders original vector folder/file silhouettes in
`src/editor/ProjectAssetIcon.h`, with colors centralized in EditorTheme.
The yellow folder uses a familiar file-explorer visual convention; no Windows
Shell icon or Infernux artwork is copied. It requires no image file, font glyph,
GPU texture cache, or extra packaging entry. Ready asset previews remain unchanged.

The audit performed on 2026-09-12 found no per-icon author, upstream source, or redistribution record for `python/Infernux/resources/icons/` in Infernux's `docs/assets/VENDOR_ASSETS.md` or `docs/assets/vendor-licenses/`. Project previously used text placeholders; original vector icons now replace those placeholders without importing that artwork.

Any future file added here must also be recorded in `docs/third-party-assets.md` with its source, license, attribution requirements, original checksum, and SenTwin target path.
# Project resource mapping

No Infernux runtime artwork is approved for copying by the current provenance
audit. The central `EditorAssetIcons.h` type mapping now selects the built-in
vector silhouettes in Project cells; optional PNG paths in EditorRuntimeContext
are not required for these icons.
The historical folder/model/file/status icon and PingFang font audit is recorded in
docs/third-party-assets.md. Do not add unlicensed artwork here.
