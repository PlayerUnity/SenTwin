# Project context menus and disk operations

## Scope

The Windows Project panel follows the common folder/file/background workflow
described in the [Unity Project window manual](https://docs.unity3d.com/cn/current/Manual/ProjectView.html)
and the local Infernux ProjectPanel / project_file_ops workflow. Implementations
remain SenTwin C++/ImGui; no Python source or foreign asset system is copied.

Supported actions:

| Target | Actions |
| --- | --- |
| Folder tree / folder card | Open, Show in Explorer, copy project-relative/absolute path, Cut, Paste a cut asset, Rename, Delete with confirmation, create folder, import model |
| File card | Open (Scene/Input in editor; Material in Inspector; other files via system association), Show in Explorer, copy paths, Cut, Rename, Delete with confirmation; models additionally Reimport |
| Background | Current-directory Explorer/path actions, Paste a cut asset, existing Create/Import/Refresh actions |
| Assets root | Browse/create/import/paste; rename/cut/delete disabled |

Grid F2 and Delete operate on the single selected asset with Project focus and no
text input; folder-tree equivalents operate on the current folder. Folder cards
can be dragged to another folder. Cut/Paste uses the same move path; no asset
duplication is implied. Relative paths include the Assets directory.

Tree popup requests are latched and opened after TreePop in the same ID scope
as BeginPopup. Background InvisibleButtons explicitly request their menu; they
do not share a selected file's destructive target. Multi-asset mutation remains
disabled with an explanation, rather than acting on only one item silently.

## File safety and asset lifetime

ProjectFileOperations runs recursive folder inspection / disk transactions in a
background future using a captured ProjectContext, value paths and cancellation
token. Main-thread results are accepted only for the original generation. A
pre-commit cancellation does not mutate source data; once the rename transaction
starts it finishes or rolls back inside the original project. Shutdown waits for
the owned future; no Scene, Component, ImGui or GPU pointers enter the worker.

- Strict canonical Assets containment; root, metadata-only, link/junction,
  self-descendant, read-only and existing-destination operations are rejected.
- Files move with their .meta. Folder names containing dots are not treated as
  file extensions. Nested model source metadata paths and relative dependencies
  are remapped while all source/model/mesh/material/texture UUIDs remain stable.
- Persistent Artifact Registry updates are incremental, with legacy cache name
  loading supported. No Assets/Artifact full rescan is used for these operations.
- Folder and non-model deletion move data to
  `Library/DeletedAssets/<transaction>/<original-name>`. Owning model containers
  also move to the transaction's `artifacts` directory so startup repair cannot
  resurrect removed models. Other dependency artifacts are retained, including
  shared materials/textures. Existing single-model deletion retains its own
  established deletion pipeline and confirmation wording.
- Main-thread results feed ProjectAssetEventQueue, DirectoryCache, Registry,
  selection and navigation reconciliation. Removed models use the existing
  scene detachment / in-flight GPU retirement path; the file worker does not
  destroy Vulkan resources. Source tombstones are not changed to Missing by
  redundant deletion events, and explicitly preserved artifacts retain usability.
- Disk creation/move/delete is not Scene Undo/Redo. Scene objects retain missing
  references instead of being reassigned. Successful quarantine locations are
  logged. Recovery is manual: restore source files/sidecars together; for models
  also restore/reimport their artifacts and refresh Registry. No restore UI or
  automatic retention cleanup is provided yet; deleting Library loses backups.
- Dirty Input Actions block file/folder mutation until the user saves/discards.
  A clean open Input Actions document follows moved paths rather than saving a
  second asset into the previous location.

## Limits and acceptance

Not implemented here: binary Copy/Paste duplication with new UUID remapping,
batch mutation, external folder recursive import, dependency-rewrite guarantees
for arbitrary path strings inside unsupported assets, or full Unity context-menu
feature parity. Case-only Windows renames can be rejected as a destination
collision. Ordinary model-file moves still reuse the existing FBM/meta move path.

Automated checks cover Unicode/dotted folder moves, sidecar UUID retention,
model metadata/Registry paths, shared dependency preservation, recoverable empty
and nonempty removal, removal of live model containers, collisions, Assets/root
escape, cancellation, stale project generation, readonly files, Registry failure,
shell targets and clean input-editor path retargeting.

Manual acceptance: right-click an expanded tree folder and a grid folder; verify
the target and Explorer action. Rename a test folder with children; drag or cut /
paste it into another folder. Open Delete, cancel, and verify no files changed;
then explicitly confirm deletion on disposable data and inspect DeletedAssets.
Repeat with a referenced model and verify Missing Model / safe GPU retirement.
Automated tests do not replace these real UI checks.

### Verification on 2026-10-15

- SenTwinEditor Debug build: successful (Release not rebuilt in this task).
- Related CTest: 8/8 passed, 9.48 seconds: PlatformShell, ModelArtifact,
  ModelDeleteLifecycle, ProjectPanelState, AssetGridLayout, ProjectDirectoryCache,
  ProjectAssetEventQueue, InputActionsEditorModel.
- Actual editor on the isolated `build/project-menu-smoke-20261015` project:
  expanded tree-folder context menu opened; Delete opened confirmation and was
  cancelled with files unchanged; a folder containing nested files was renamed
  to `测试目录.v2`; Explorer opened that exact directory with its contents intact.
  UI inspection also prompted wider centered dialogs and a regression fix for
  trailing `/.` in navigation after rename.
- No user project assets were deleted or renamed. No Scene was saved. A real
  final Delete click, model-bearing-folder GPU removal, clipboard cut/paste and
  drag/drop end-to-end are still manual acceptance items, not claimed verified
  by screenshots or CPU tests. The isolated test Editor was closed normally.
