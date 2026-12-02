# Script creation and attachment

## Supported workflow

- Project → Create → C# Script opens a name dialog before writing anything. File and initial class names agree. The captured current directory is used, including Assets root; creation no longer silently redirects to Scripts.
- Names are currently restricted to ASCII C# identifiers, excluding reserved keywords and Windows device names. Unicode project/directory paths remain supported. Conflicting files or metadata are rejected, not overwritten. Cancel writes nothing.
- The template derives from SenTwinBehaviour and contains Start/Update overrides with a generated stable ScriptTypeId. Saving a source triggers the existing debounced background compilation path.
- Select a GameObject → Add Component → search its compiled C# type name. Adding an already-bound Script is one Scene command, with Undo/Redo.
- Drag a registered .cs onto a Hierarchy object or the Inspector Add Component button. A file declaring several behaviours is refused rather than choosing one arbitrarily; choose its type in Add Component instead.
- Dropping onto the existing Script selector explicitly replaces its binding through the existing property command. Dropping onto an object with an existing Script otherwise refuses to overwrite it.
- Unassigned, compiling and failed states have different labels. The Inspector also shows the bound source path and Open Source.
- Resolution uses the current Project registry's source UUID plus stable type identity, not filename matching. Missing/unregistered sources and another project's compilation snapshot cannot become a new binding.

## Deliberate limits

- One ScriptComponent per GameObject remains the current data model. This change does not add Unity-style multiple script components.
- Existing source-file rename preserves its class name, ScriptTypeId and .meta UUID. Rename UI and Inspector explain this. Refactoring arbitrary C# classes/references requires IDE/Roslyn support and is not performed using unsafe text replacement. Existing file/class mismatches are not automatically rewritten.
- Double-click/Open Source still uses the OS default application; no new IDE preferences, solution generation or IDE refactoring integration is claimed.
- File creation is a Project disk operation, not Scene Undo. Script attachment/replacement uses Scene commands.

## Verification

Automated checks cover identifier/template validation, actual generated-template C# compilation under a Unicode temporary project path, UUID-based source resolution, missing/foreign sources, rename identity, ambiguous source rejection and bound Script Add/Undo/Redo. Editor UI drag-and-drop and modal focus still require manual acceptance; tests are not a substitute.

Manual: create Rotate in a chosen directory; cancel another creation and check no file appears; reject duplicate/invalid names; wait for compilation; search Rotate in Add Component; Undo/Redo attachment; drag onto a second object; replace via its Script selector; save/reopen; introduce a syntax error and verify the compile diagnostic; fix it and verify availability returns.

2026-10-15 result: SenTwinEditor Debug build succeeded. The selected CTest run passed 10/10 (including the managed runtime fixture): creation model, compilation service, real compiler integration, component property/binding tests, AddComponent command, script runtime contract, C# runtime, native/managed ABI and managed tests. The Editor was started on the isolated `build/script-workflow-smoke-20261015` project and produced runtime logs without a fatal startup error. Actual UI inspection was blocked by the Windows lock screen, so modal focus, drag delivery and end-to-end interaction remain **not manually verified**. No UI inputs were issued through the lock screen. The isolated test Editor was left open rather than forcing it to close.
