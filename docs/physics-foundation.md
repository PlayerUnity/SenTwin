# Physics foundation (Jolt, 2026-10-02)

The Jolt backend now serves the Play-owned Scene body bridge. Scene has serializable Box/Sphere Collider and Rigidbody authoring components and Inspector drawers. Contact/trigger event dispatch and C# physics bindings are not implemented.

## Dependency and distribution

SenTwin uses its existing CMake + classic vcpkg toolchain. Install `joltphysics:x64-windows` through vcpkg before configuring; CMake requires `find_package(Jolt CONFIG REQUIRED)` and links the static `Jolt::Jolt` target. The validated local port is Jolt Physics 5.5.0, MIT. No Jolt binary or source is copied from Infernux. The Editor installation copies the vcpkg copyright to `Licenses/Physics/Jolt-MIT.txt`; package verification requires that file. Jolt is statically linked, so there is no Jolt runtime DLL to ship.

## Ownership and identity

`PhysicsWorld` is an ordinary Play-Session-owned object, never a global singleton. Its immutable scope is ProjectUuid + SceneIdentity + PlaySessionGeneration + RuntimeEpoch. Play creates it after entering Runtime, stops it before Scene restore, and discards it on Scene/Project switch. The existing `RuntimeFixedStepClock` is the sole source of fixed deltas. `PhysicsSceneBridge` creates Scene-bound bodies from supported Collider components during Play only.

The public API uses value-only body descriptors, `GameObjectId`, `ColliderInstanceId`, and `PhysicsBodyHandle {index, generation, world_id}`. A destroyed or reset handle cannot access a reused slot; handles from another World are rejected. The World maintains GameObject→colliders, collider→body, and body→identity indices. `PhysicsSceneBuilder` currently validates and copies resolved value snapshots only; it does not read or modify Scene. No Jolt type appears in public Physics headers, Scene, Editor, C#, or serialization.

The Jolt implementation owns its PhysicsSystem, JobSystem, TempAllocator, bodies, and ContactListener. Multiple worlds share only the process-wide Jolt type factory through a refcounted initialization guard. Shutdown detaches the listener and removes/destroys bodies, then releases PhysicsSystem, JobSystem, TempAllocator, and finally factory/types when the last backend ends. Contact callbacks only write fixed-capacity numeric records; contact identity and Behavior dispatch occur on the Runtime main thread.

## Infernux comparison and boundary

The local Infernux implementation informed teardown ordering and the need to keep a Jolt-backed world separate from component responsibilities. SenTwin intentionally does not adopt its global `PhysicsWorld::Instance()`, component-pointer mapping, pointer-bearing contact payloads, or Python lifecycle. Runtime Collider-to-body integration, Rigidbody, and native Behavior contact delivery are present; C# contact callbacks remain a later stage.

## Collider authoring data

`BoxColliderComponent` and `SphereColliderComponent` are mutually exclusive on one GameObject. Both persist Enabled, local-space Center, IsTrigger, Layer (0–31), and ContactEnabled. Box persists Size (default 1×1×1 m); Sphere persists Radius (default 0.5 m). SenTwin uses 1 world unit = 1 metre. Values must be finite and each size/radius axis at least 0.001 m. At Play body construction, Box world half-extents use the absolute world scale, while Sphere uses the largest absolute world-scale axis, including under negative or non-uniform scaling. Neither component stores a Jolt handle or creates a body in Edit Mode. Colliders on Model GameObjects are opt-in; import never creates per-ModelNode, Chunk, or Meshlet shapes.

The data participates in Component descriptors, snapshots, Add/Remove and property Undo/Redo, `.scene`, Prefab capture/serialization/instantiation, and Play authoring-snapshot restore. Capsule, Mesh, compound shapes, C# collision callbacks, and automatic Collider generation remain unsupported. Dynamic bodies do support Jolt gravity as described below.

## Rigidbody and Scene body bridge

`RigidbodyComponent` persists Dynamic/Kinematic Motion Type, Mass (1 kg default), UseGravity, linear/angular damping, initial linear/angular velocity, FreezeRotation, and Enabled. Angular velocity is in radians per second. A Rigidbody without a Collider is valid authoring data but creates no Jolt body; Inspector warns about this limitation. An enabled Collider without a Rigidbody creates a Static body. A Rigidbody and Collider together create a Dynamic or Kinematic body. Trigger shapes are Jolt sensors, so they do not generate a collision response; Enter/Stay/Exit delivery is available to native Runtime Behaviors only.

The stability pass adds Collider Friction (default 0.2) and Restitution (default 0), both clamped by validation to [0,1]. Rigidbody persists AllowSleep, Interpolation (None/Interpolate), CollisionDetection (Discrete/Continuous), and positive maximum linear/angular velocities. Continuous uses Jolt `EMotionQuality::LinearCast`, not a UI-only placeholder. `IsSleeping` is read-only Play state and is never serialized or copied by a snapshot. Friction/restitution, sleep permission, CCD quality and velocity limits update at the pre-step reconciliation boundary without destroying the Body; shape/motion changes replace the Body only at that boundary. External pose/force/velocity updates wake the Body. The interpolation sample uses the previous/current fixed Physics Pose to override only frame RenderData, then restores the authoritative pose before the next Runtime Update; it does not advance Physics with variable frame time or change the Scene Transform. Pause/Step/Stop clear this render-only override. These settings remain component-owned, not a separate PhysicsMaterial Asset.

The Play-owned `PhysicsSceneBridge` stores only GameObject IDs, body handles, and value descriptors. It creates and retires bodies as Active/Enabled state changes; Static/Kinematic changes and explicit Dynamic Transform changes are synchronized before each fixed step. Dynamic position/rotation are written back via the Scene runtime Transform API afterward, without Scene commands or authoring revision changes. Scale remains authored. Parent transforms that cannot be safely inverted/decomposed skip write-back with one warning; non-uniformly scaled parents of Dynamic bodies are warned about. Body handles are invalidated on deletion or Stop, and the existing Play snapshot restores the Edit Scene.

## Verification

`SenTwinPhysicsFoundationTests` covers initialization/re-initialization, repeated shutdown, body generation and stale handles, two simultaneous Worlds, reset, invalid descriptors, a headless fixed step, and candidate-plan validation. `SenTwinEditor` Debug builds with Jolt linked. A Debug Editor-component install was checked for both `SenTwinEditor.exe` and the Jolt MIT notice.
