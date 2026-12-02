# C# Input Action API

SenTwin C# scripts read gameplay input through `SenTwin.ScriptCore.Input` during a
`SenTwinBehaviour` lifecycle callback. The API reads the immutable action snapshot
created once for the current Runtime tick; scripts do not poll GLFW, ImGui or the
operating system directly.

## Supported queries

```csharp
bool jump = Input.IsPressed("Gameplay/Jump");
bool pressed = Input.WasPressedThisFrame("Gameplay/Jump");
bool released = Input.WasReleasedThisFrame("Gameplay/Jump");
float throttle = Input.ReadFloat("Gameplay/Throttle");
Vector2 movement = Input.ReadVector2("Gameplay/Move");
```

Name queries use `Map/Action`. For serialized or long-lived references, prefer a
stable UUID so renaming the Map or Action does not break the reference:

```csharp
private readonly InputActionReference move =
    new("the-action-uuid-stored-by-the-inspector");

Vector2 movement = Input.ReadVector2(move);
```

Missing actions return `false`, `0`, or `Vector2.Zero`. SenTwin emits one warning
for the same missing identity during a Play Session instead of logging every
frame. An invalid `InputActionReference` throws
`InvalidInputActionReferenceException`. Calling Input outside a behavior callback
throws `RuntimeApiUnavailableException`; an expired Play Session snapshot is
rejected with `StaleInputSnapshotException`.

## Runtime rules

- Input is routed to Runtime only while Play is active and Game View owns focus,
  or while its cursor lock remains active.
- Scene View camera input is isolated from gameplay input.
- ImGui text entry blocks conflicting Runtime keyboard input.
- Pause does not advance Action state. Step consumes one deterministic snapshot;
  the same pressed edge is not replayed by multiple fixed updates.
- Stop, focus loss, Scene/Project changes and `.input` reloads advance the input
  generation. Old snapshots cannot enter the next Runtime session.
- Deleting the active `.input` switches Runtime to empty input and reports one
  warning. Moving or renaming the asset retains identity through its Asset UUID.

`Input.GameViewFocused` and `Input.MoveAxis` remain temporary compatibility APIs
and are deprecated. New scripts should use Input Actions.

## Current feature boundary

Implemented: Keyboard, Mouse, Button, Axis1D, Axis2D, Action Maps, Actions,
Bindings, 1D/2D composites, Press interaction, `.input` assets/editor, Game View
routing, stable UUID references and the C# queries above.

Not implemented: Gamepad, Touch, XR, local multiplayer device pairing, runtime
rebinding UI, Tap/Hold/MultiTap interactions, input recording/replay, vibration,
or full Unity `PlayerInput` equivalent behavior.
