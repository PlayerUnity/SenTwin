# Third-party assets

## User-supplied replacement Editor icons — 2026-10-19

The user supplied 44 PNGs as their own Infernux-inspired artwork and explicitly
requested integration. Source bytes, original filenames and SHA-256 inventory
are preserved in [custom icons](../assets/editor/icons/custom/README.md).
No file was copied from Infernux. This is user-authorized local integration;
no independent third-party license/ownership audit or relicensing is asserted.
External redistribution still requires appropriate rights confirmation.
Connected locations and unused/unsupported artwork are listed separately there.
Historical audits below remain historical, not a description of today's directory.

## Project page resource audit — 2026-09-18

Re-read local Infernux LICENSE (MIT, Lizhe Chen 2024–2026),
docs/assets/VENDOR_ASSETS.md and all runtime icon/font candidate paths.
Vendor licenses cover website Font Awesome, Inter, JetBrains Mono and Space
Grotesk, not the runtime PNG set or PingFangTC-Regular.otf. No runtime bitmap or
font was copied from Infernux: their individual provenance remains unestablished.
This is a provenance rejection, not a finding that every file is prohibited.

Rejected runtime candidates: folder, file, model_3d, scene, script_py,
shader_vert/shader_frag/shader_hlsl, audio, font, text/readme,
animclip2d/animclip3d/animfsm, model_expand_open/model_expand_closed,
warning/error PNGs and resources/fonts/PingFangTC-Regular.otf.
SenTwin uses text fallbacks; model expansion artwork is not needed until real
subasset data exists. Texture/material/loading dedicated PNGs are absent.
Brand icon/icon.ico, website artwork, unrelated UI/component icons, shaders,
default materials and test models are excluded. Website WOFF2 files were not
copied because they are not Project page fonts.

Existing SenTwin Inter-Regular.otf and Inter-Medium.otf are retained, unmodified.
Upstream: https://github.com/rsms/inter ; authors: The Inter Project Authors.
SIL OFL 1.1 allows bundling/redistribution with copyright/license notice (not
selling the font alone). The local Infernux website Inter-OFL.txt notice was
preserved at assets/editor/fonts/Inter-OFL.txt. This records the license text
source, not a claim that SenTwin OTFs equal Infernux's website WOFF2/version.
Existing OTF import/version provenance is not further established by this audit.

SHA-256 of retained resources:

| SenTwin path | SHA-256 |
| --- | --- |
| assets/editor/fonts/Inter-Regular.otf | 546c3155911a8e84c320958f6bb55ff8eeb81bf32d60c18d9805e007fabe30e0 |
| assets/editor/fonts/Inter-Medium.otf | 13aa9491299ab70f308fce811f07a4b774ab8db3b8ba332f5b559f2cc99c0d09 |
| assets/editor/fonts/Inter-OFL.txt | 5b9321a4298cfeb6b34354164a1c3afc3db114569984c502b9b35d988fd58c57 |

EditorAssetIcons.h centralizes stable names, type mapping and text placeholders.
EditorRuntimeContext::asset_icon_path resolves only installation-owned candidates
under icon_root/asset-preview; missing/unapproved PNGs are not loaded or required.
Project cells use the centralized fallback names. Existing ImGuiLayer font loading
continues via EditorRuntimeContext::font_root. No runtime Infernux dependency.
CMake installs editor resources recursively; the package verifier now requires
both Inter fonts and their OFL notice. Source existence and installation-relative
mapping are covered by SenTwinRuntimeContextTests. No new bitmap GPU loader is
claimed: no approved bitmap was available to load.

This document records externally sourced visual assets considered for SenTwin distribution. Source code dependencies are documented separately.

## Asset preview icon audit — 2026-09-12

Source repository inspected locally:

- `E:/Dev/Infernux/Infernux/docs/assets/VENDOR_ASSETS.md`
- `E:/Dev/Infernux/Infernux/docs/assets/vendor-licenses/`
- `E:/Dev/Infernux/Infernux/python/Infernux/resources/icons/`
- `E:/Dev/Infernux/Infernux/LICENSE`

### Decision

No Infernux runtime icon was copied into SenTwin.

Infernux's root repository license is MIT and permits use, modification, and redistribution of covered software and associated documentation when its copyright and permission notice are preserved. However, `VENDOR_ASSETS.md` documents website fonts, Font Awesome subsets, website captures, and Infernux-branded install artwork only. It does not identify the author, upstream source, checksum, or per-asset license for the PNG files under `python/Infernux/resources/icons/`. The files in `vendor-licenses/` cover Font Awesome and three fonts; none identifies the runtime PNG icon set.

Because those records do not establish that the runtime icons themselves may be copied, modified, and redistributed by SenTwin, the stricter provenance rule applies: do not redistribute them. The root MIT text alone is not being treated as proof of third-party artwork provenance.

### Candidate results

| Requested role | Infernux candidate | Audit result | SenTwin target | SenTwin fallback |
| --- | --- | --- | --- | --- |
| Texture | No dedicated `texture.png` found | Not available; nothing copied | `assets/editor/icons/asset-preview/texture.*` | Existing `[T]` text icon |
| Material | No dedicated `material.png` found | Not available; nothing copied | `assets/editor/icons/asset-preview/material.*` | Existing `[MAT]` text icon |
| 3D model | `python/Infernux/resources/icons/model_3d.png` | Rejected: runtime icon provenance/license not recorded | `assets/editor/icons/asset-preview/model_3d.png` | Existing `[M]` text icon |
| Generic file | `python/Infernux/resources/icons/file.png` | Rejected: runtime icon provenance/license not recorded | `assets/editor/icons/asset-preview/file.png` | Existing `[F]` text icon |
| Warning | `python/Infernux/resources/icons/warning.png` | Rejected: runtime icon provenance/license not recorded | `assets/editor/icons/asset-preview/warning.png` | Text/status warning presentation |
| Error | `python/Infernux/resources/icons/error.png` | Rejected: runtime icon provenance/license not recorded | `assets/editor/icons/asset-preview/error.png` | Text/status error presentation |
| Loading | No dedicated loading icon found | Not available; nothing copied | `assets/editor/icons/asset-preview/loading.*` | Text/loading-state placeholder |

Infernux `icon.png`, `icon.ico`, `scene.png`, website install icons, social artwork, and logo-derived assets were excluded independently because they are branded or project-specific resources and are not appropriate SenTwin asset-preview icons.

### Packaging

SenTwin CMake installs `assets/editor/` recursively into the versioned Editor package, so any future approved file under `assets/editor/icons/asset-preview/` will be included without a source-tree or Infernux runtime dependency. The Editor package verifier requires this audit README to keep the provenance decision in the distributable resource tree. No package references `E:/Dev/Infernux`.

The September 2026 acceptance audit reconfirmed that the directory contains only
the SenTwin provenance README and no copied PNG/ICO artwork. The formal package
check requires that README, while the current `[T]`, `[MAT]`, `[M]`, `[F]` and
status fallbacks are code/text resources. Runtime code contains no Infernux path
dependency; the paths above exist only as audit documentation.

### Built-in material-preview environment (2026-11-04)

`tools/BuildPreviewEnvironment.cpp` generates the four Texture artifacts installed
under `assets/editor/builtin/environment-preview`. Its source is a mathematical
constant linear RGB (0.18, 0.18, 0.18), not a downloaded panorama, photograph or
Unity/Infernux asset. The GGX prefilter and LUT use SenTwin's own environment
precomputation code. No third-party image license or external author path is
required. It is an Editor-only fixed preview resource, not a Player dependency.

The separate PBR acceptance project is generated by
`tests/build/PbrAcceptanceFixture.h`: a mathematical RGBE panorama, two numeric
normal-map pixels and primitive geometry. It contains no downloaded HDR or copied
Unity/Infernux content. `PBR-RESOURCE-LICENSE.txt` records that provenance in the
fixture project and is explicitly packaged under `Data/Licenses/`. Fonts and
existing runtime dependencies retain their original package notices.

### Requirements for future additions

Before adding an icon, record:

1. Upstream project and canonical URL or repository path.
2. Exact asset filename/version and SHA-256.
3. License name and preserved license text.
4. Whether modification and redistribution with SenTwin are permitted.
5. Required attribution and notices.
6. Original path and final SenTwin path.

Assets without all required evidence remain external candidates and must not enter the repository or package.
