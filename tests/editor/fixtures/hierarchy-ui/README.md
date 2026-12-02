# Hierarchy UI golden images

These 23 images are readbacks of the real HierarchyPanel rendered by the installed ImGui OpenGL3 backend
in a 1000x720 GLFW window, not scene-only images or UI mockups. JSON pairs contain exact geometry,
Scene/Selection/history/Revision expectations. No image masks are used.

Fixture, anti-alias tolerances, authoring rules and supported/manual-only boundaries:
[UI regression documentation](../../../../docs/hierarchy-ui-regression.md).

Normal CTest runs never overwrite these files. Explicit --record stages all candidates and publishes only
after the complete deterministic input sequence and state assertions pass. Review new images and JSON
when changing a baseline; missing baselines are failures, not automatic approvals.
