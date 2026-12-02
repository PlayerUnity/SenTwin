using System;
using SenTwin.ScriptCore;

namespace SenTwin.Examples.LocalLighting;

[ScriptTypeId("examples.local-light.point-motion")]
public sealed class PointLightMotion : SenTwinBehaviour
{
    private PointLight _light;
    private Vector3 _origin;
    private float _phase;
    public override void Awake()
    {
        _light = GameObject.PointLight;
        _light.Color = new Vector3(1, 0, 0); // Linear RGB, runtime only.
    }
    public override void Start() => _origin = Transform.Position;
    public override void Update()
    {
        _phase += Time.DeltaTime * 0.5f;
        // Existing Transform API uses parent-local coordinates.
        Transform.Position = _origin + new Vector3(MathF.Sin(_phase) * 0.75f, 0, 0);
    }
}

[ScriptTypeId("examples.local-light.spot-pulse")]
public sealed class SpotLightPulse : SenTwinBehaviour
{
    private SpotLight _light;
    private float _baseIntensity;
    private float _phase;
    public override void Awake()
    {
        _light = GameObject.SpotLight;
        _baseIntensity = _light.Intensity;
        _light.Color = new Vector3(0, 0, 1);
        _light.SetAngles(20, 50); // FULL degrees, atomic pair validated natively.
    }
    public override void Update()
    {
        _phase += Time.DeltaTime;
        _light.Intensity = _baseIntensity * (0.7f + 0.3f * MathF.Sin(_phase));
    }
}
// No timers/tasks: Pause has no Update; Step advances one tick. Editor Stop
// releases these script instances and restores the original authoring snapshot.
