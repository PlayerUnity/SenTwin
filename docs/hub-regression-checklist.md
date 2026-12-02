# Hub appearance regression — 2026-10-08

2026-10-09 amendment: Discussion is removed, leaving Projects/Installs/Settings.
HubTheme now uses neutral dark/light surfaces and blue accents; the page alignment
table below records the previous four-page milestone, not current navigation.

## Automated results

SenTwinHub Debug and Release builds succeeded. 28 related Debug CTests were rebuilt
and passed (6.61 seconds): UI/theme/navigation/localization, settings persistence,
project creation/open/validation/Locate, version resolution/launch intents,
installation registry/scanner, ZIP installation, uninstall safety, isolation,
formal installation layout and task shutdown. No automated failures remain.

Headless widget tests exercise both languages/themes and 100/125/150/200% logical
scales, actual available fonts and large clipped lists. These do not replace real
monitor DPI, file-picker, native drag/resize or service-button acceptance.
TaskQueue shutdown cancels/joins work before HubApplication tears down UI/window;
tests verify no active tasks or new submissions after shutdown. No user installation
was removed during this regression.

## Release resources

Hub-only CPack Release ZIP:
`build/hub-regression-package-20261008/SenTwinHub-0.1.0-windows-x64.zip`.

SHA-256: `2DCAD736EA489106A40DDA9B291484B40439EBEE58B4C765A711B13AF6440FDA`.

Actual entries contain SenTwinHub, release/runtime DLLs, existing SenTwin icon, Inter
Regular/Medium, OFL notice and README. VerifyHubPackage now requires Medium and
the notice as well as Regular. The ZIP has no Editor, project .NET host/runtime,
Tools, sources, tests, logs or temporary/project directories. The asset-preview
README is existing documentation, not a copied icon set.

No image/font asset or default asset name was introduced in this regression.
No Infernux branding, image, font or copy was copied. Existing resources and notices
are recorded in third-party-assets.md. Runtime source inspection found no Infernux
path dependency: HubRuntimeContext resolves packaged Resources, with a SenTwin-only
development fallback. Formal-layout tests cover installation-relative resources.
Actual offline/other-machine ZIP startup remains pending.

## Page status

| Page | Implemented alignment | Retained difference |
| --- | --- | --- |
| Shell | Sidebar/current page, Projects default, Home hidden | SenTwin text branding and stable hit regions |
| Projects | Header actions, name search, compact clipped cards | Real version/validation, Locate and launch semantics |
| Installs | Header, environment card, clipped version rows | Editor Registry and local ZIP/import/uninstall, not Python runtime |
| Settings | Header, responsive grouped cards | Real paths/scan, theme combo, no online-update service |
| Discussion | Header and responsive Hero Card | Informational **not-open** state, no confirmed URL or button |
| Create Project | Header/form/footer, field-local errors | Templates, Editor version, final path and transaction validation |

These are structural alignments, not pixel acceptance. Earlier native capture
returned a Windows lock screen; no native UI actions were performed this round.
Toolkit text/controls, font-weight selection, surfaces and animation differences
remain in hub-visual-review.md. Do not describe Discussion as an online community.

## Manual acceptance (all pending)

Use disposable projects and installations. Record versions, monitor scale,
theme/language, client size and screenshots. Do not uninstall production data.

1. Extract the Release ZIP into a Chinese/space-containing path; run
   `Hub/SenTwinHub.exe` from an unrelated working directory. Check all pages and
   resources without requiring Infernux or the SenTwin source tree.
2. Import a valid disposable Editor. Verify version/platform/architecture/path
   and validation state. Cancel the picker once; no duplicate record or error.
3. Install a valid local Editor ZIP; check progress and completion. Retry the
   version to check conflict handling. Try damaged ZIP and cancellation; neither
   may appear as a successful installation.
4. Create `中文 测试项目` in a parent path with spaces. Check template/version/final
   path. Cancel once (no files), create once (one project). Invalid/reserved/
   duplicate names must disable Create with a nearby explanation.
5. Open using card Open, double-click and top Launch separately; each gesture
   starts once. Verify Editor path/version matches project requirements. Missing
   versions must prompt repair, not silently launch an unrelated installation.
6. Close Editor, move the test project and use Locate on its Missing row. Verify
   UUID survives and path updates. Locate a different project to test mismatch.
   Remove the recent record and verify the project's disk files remain.
7. Remove an imported Editor record (files remain). For a disposable managed
   Editor test uninstall cancel/confirmation/success. Running Editor and unsafe
   outside-root targets must be refused; unrelated data must remain untouched.
8. Switch Chinese/English on all pages/dialogs. Check long names/paths/tooltips
   and restart persistence. Search must stay project-name-only.
9. Toggle Dark/Light repeatedly. Check next-frame colors, no white flash/stale
   card or popup background, one selected outline and stable hover regions.
   Restart to verify persistence. Test titlebar dragging and front-owned dialogs.
10. At actual Windows 100/125/150/200% DPI test minimum size, live drag Resize,
    minimize/restore and large-list scrolling. Main actions and Create/Cancel
    footer stay reachable; no accumulated scaling or nested version-row scrollbar.
11. Start scanning/install work on disposable data, then close Hub. Verify safe
    cancellation/completion, normal exit, no lingering Hub process or half-published
    installation. Reopen to verify registry consistency.
12. Confirm only Projects, Installs and Settings appear; no Discussion entry or
    page is reachable. Check blue accents in both themes, red danger controls,
    and that Settings still has no fake update button. Review logs for failures.

Automatic service tests do not mark these system-window steps as passed. No new
page or installer backend was added.
