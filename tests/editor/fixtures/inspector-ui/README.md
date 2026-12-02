# Inspector ImGui window fixture

Run SenTwinPrefabDataTests --inspector-ui from the Debug build. CTest runs this
and --self-check-diff serially; a missing window/backend is a failure, not a skip.
The fixed test project is under build/sentwin/Testing/InspectorUi/FixtureProject;
do not run two direct invocations concurrently. No user project/Session is used.

13 PNG/JSON checkpoints compare actual ImGui rendering, geometry and real
Scene/selection/command history. Font: Inter-Regular.otf 14px; 1000x1200, DPI 1,
English, EditorTheme::apply(1). Input uses ImGui's mouse/key queue, not OS input.
No masks. Channel tolerance 12, full-image bad fraction .001, protected Inspector
fraction .0002. Failure artifacts and input sequence are retained per run.

These are newly reviewed local baselines, not pre-refactor visual evidence.
Resource paths are visible, so a different checkout path/driver/font environment
requires review. Only explicit --record updates baselines after all state checks
pass; do not record to hide a regression. Vulkan Editor, high DPI, cross-panel
drag, GPU previews and lifecycle combinations remain manual checks.

See docs/inspector-integration-final.md for evidence and known path/button overflow.

2026-11-14: reviewed material UI/layout updates and long-path binding-row fix are
documented in review-20261114.md. `--capture-candidates` exports review artifacts
without touching baselines and still checks old authoritative Scene/history
states; its result is explicitly candidate_review_only, not a passing image test.
Use normal comparison AND --self-check-diff after any reviewed baseline update.
