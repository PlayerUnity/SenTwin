# Hub → Editor startup handoff (2026-10-19)

## Contract

Hub passes `--project`, `--startup-status <absolute UTF-8 path>` and
`--startup-token <32 hex characters>`. Each request owns a random directory
under Hub user data `Startup/<token>/startup.json`, not project/installation
data. The version-1 JSON includes `format_version`, `token`, `project`, `pid`,
`state`, `stage`, `detail`. Hub pre-creates it; Editor validates the token and
selected project before updating via temporary file + atomic replacement.
Hub accepts only its matching token/ProjectUuid/PID. No Native/Managed ABI change.

Stages: installation/project validation → hidden window → Vulkan → Assets
index → Artifact Registry → C# → Scene → render pipelines → fonts/interface
→ first frame → Ready. Fast stages may complete between polls. The localized
The Windows standalone splash shows the actual stage and a centered rotating 270-degree arc,
inspired by the local Infernux splash (28 logical-pixel diameter, 3-pixel rounded
stroke, 1.35-second rotation). It uses HubTheme's own accent, not Infernux assets.
There is no progress bar, percentage or elapsed-time label. Elapsed time remains
internal for timeout detection and diagnostic logs. No fake delay is added.
A single status reader per launch samples the bounded channel independently of
Hub rendering on a 200 ms normal cadence. Hub and the native Windows splash
consume the same token/ProjectUuid/PID-matched snapshot. Native Windows file
operations stay in the .cpp, avoiding Windows macro leakage into GLM/editor headers.

The Windows splash follows Infernux's separate-window organization: an ownerless
top-level tool window centered on the PRIMARY screen work area, with a
420-logical-pixel square card, brand, project and phase. Moving/resizing/navigating
Hub does not reposition it. Failure uses a taller card and retains dismiss/error
details. Hub close destroys the splash without terminating Editor. Painting uses
Windows GDI+ and the bundled font where supported; the ImGui modal remains only
as non-Windows/native-creation-failure fallback. No PySide6 or extra executable.
The Windows splash owns a separate message loop and closes on matching `Ready`
even while Hub is not producing frames. A stale frame for that same launch
cannot reopen it. Hub still owns tasks, failure/timeout policy and channel cleanup.

Only the independent splash reads the user's new `assets/hub/icons/hub-brand.png` from
installed Resources (development context only in development builds), preserving
aspect and alpha. Bytes match user-supplied Desktop `icon.png`; no Desktop access
at runtime. CMake installs/verifies the PNG. Per the user's follow-up, the Hub
sidebar keeps its previous embedded logo and original placement/size.

Handshake launches hide the GLFW main window. After two successful presents
(the first establishes dock/viewport sizes), a one-time queue drain completes
startup frame work. Editor shows/focuses its own window, then publishes Ready.
Ready does NOT mean all models/textures are resident: existing asynchronous
streaming continues. Direct Editor launches retain their previous visible
behavior. Player is not gated. Windows Hub spawning uses `CREATE_NO_WINDOW`
to suppress the Debug Editor's extra console window.

Spawn success leaves the task Running; only readiness completes it. Failure,
exit-before-ready and 180-second timeout show the last stage, details and Editor
log directory. Timeout does not kill the process or claim success. Repeated
launches are blocked during startup; afterwards existing duplicate detection
remains. Hub close does not terminate Editor, which can finish without a Hub
acknowledgement. No queued retry or artificial wait.

On process exit, Hub performs one final asynchronous status read before removing
the channel. This avoids consuming an older in-flight snapshot and losing an
error that Editor published immediately before exiting.

Only exact owned terminal files and their empty directory are removed (no
recursive deletion). Timed-out live channels and channels whose Hub closes
during startup remain small diagnostic records; stale-record pruning is not
implemented. Old Editor binaries lacking these arguments fail explicitly, so
Hub and Editor must be updated together.

## Verification and limitations

Debug Editor/Hub builds and eight targeted CTests passed: command line,
startup protocol/monitor, launcher, Hub application/navigation/tasks, Scene
management, view-render policy. Tests cover Unicode path/detail round-trip,
malformed status, write failure, stale token/project/PID, terminal protection,
early exit and timeout. Timeout is a policy test, not a real three-minute hang.

Actual isolated configuration: `build/startup-flow-review-userdata-20261019`;
project: `build/model-drop-review-20261018/DropReview.project`. The modal and
subsequent real Editor UI/model were observed. Hub log
`SenTwinHub-20261019-115235.log` records phases at 0.62/0.83/1.03/1.44/1.64 seconds
and Ready at 1.86 seconds. Returning to Hub showed the modal closed. Normal Hub
close left Editor running. No user Scene edits were saved. Initialization/index
time itself has NOT been optimized.

An earlier forced automation activation back to Hub crashed GLFW 3.4
(`glfw3.dll + 0x21208`, WER dump `SenTwinHub.exe.22932.dmp`). Dump/disassembly
inspection places it in event polling's active-window-property/key-state access;
a cross-process pointer during forced focus attachment is suspected, not proven.
Subsequent handoff/return/close passed. This forced-focus path is NOT claimed
fixed; no third-party DLL patch/input rewrite was made to hide the result.

Final-version review on 2026-10-19: an intentionally diagnostic null-RHI launch
failed in 0.23 seconds and its actual reason and Editor log directory appeared
in the failure modal, which was dismissed successfully. This exercise exposed
and verified the final-read exit-race fix above (Hub log
`SenTwinHub-20261019-140526.log`). No project resource was damaged to induce failure.

A subsequent normal launch with the final `CREATE_NO_WINDOW` flag showed the
startup modal and real Editor, with only the Editor added to the observed
window inventory (no extra console). Hub log `SenTwinHub-20261019-140634.log`
records Ready at 1.46 seconds. This is one small-project run, NOT a general
startup-performance guarantee. Editor log `SenTwinEditor-20261019-140715.log`
enabled Vulkan Validation and had no error/VUID at inspection. The independent
Hub/Editor were left running for user review. All eight targeted tests passed
again after the exit-race change.

Real 180-second timeout, multi-DPI, packaged install and closing Hub DURING
initialization still need real/manual acceptance. A unit test is not a
substitute for those interactions. The prior forced-focus GLFW issue remains
unresolved and is not included in the passing results.

## Independent-window revision verification

Debug Hub and five targeted CTests passed (theme, widgets, launcher, startup
protocol, new startup placement/image tests). Placement tests cover work-area
centering, negative origins, 100/125/150/200% scales and constrained dimensions;
image tests decode the new logo and exercise missing-file fallback.
Actual isolated review observed normal loading/spinner and failure cards with
the new logo. Dragging Hub by +100/+60 pixels left splash screen position fixed:
its position relative to Hub changed by -100/-60. Normal launch reached Ready
(`SenTwinHub-20261019-143427.log`). Debug Hub component install to
`build/startup-hub-package-20261019` passed VerifyHubPackage with the new image.
Real multi-monitor/DPI changes, native failure-button interaction and installed
package launch remain manual acceptance; no pixel-identical claim.

## Manual acceptance

1. Use matching updated Hub/Editor; open a small test project. Observe project,
   real stage and rotating arc, without elapsed time or a progress bar;
   no blank main window/console.
2. At readiness Editor appears and Hub transition closes. Large model resources
   can continue loading with existing safe placeholders/progress.
3. Repeated launch clicks must not create another process. Opening the same
   running project afterwards retains existing duplicate handling.
4. In an expendable installation, test a missing required resource/early exit.
   Check a clear failure and log path, never a false successful start.
5. With a deliberately stalled process, check 180-second timeout/last stage and
   the warning that Editor was NOT killed; don't blindly launch another one.
6. Close Hub during initialization: Editor should still finish/show. Close Hub
   after readiness: Editor should keep running.
7. Check normal taskbar/Alt+Tab switching, resize and 100/125/150/200% DPI.

## Ready handoff regression (2026-11-30)

Hub previously logged `Ready` 3.10 s, 4.30 s and 26.81 s after the Editor
reported its first frame and window shown, across three PBR Lab launches. This
was a handoff delay, not Editor initialization still running. The updated
Windows test deliberately services no Hub frames after showing the splash:
an unrelated token is ignored, matching `Ready` closes the real HWND, and a
cached starting frame cannot recreate it. Failure presentation and shutdown
are also checked, along with the final read on early exit.

Debug/Release SenTwinHub builds and 11 focused Debug CTests passed. Two real
Release Hub launches of an isolated PBR Lab copy recorded Hub `Ready` 62 ms
and 198 ms after the Editor window-ready log. These are observed handoff
samples, not a launch-time guarantee. No source project or Hub user data was
modified; the isolated scene hash was unchanged.
