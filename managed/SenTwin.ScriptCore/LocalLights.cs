namespace SenTwin.ScriptCore;

internal readonly record struct LocalLightIdentity(string GameObjectId, uint Kind,
    ulong SceneScope = 0, ulong PlaySession = 0, ulong RuntimeEpoch = 0, ulong ComponentIdentity = 0);
internal readonly record struct LocalLightSnapshot(LocalLightIdentity Identity, Vector3 Color,
    float Intensity, float Range, float Inner, float Outer, LocalShadowSnapshot Shadow = default);
internal readonly record struct LocalShadowSnapshot(bool Cast, float Strength, float Bias, float NormalBias, uint Resolution);
internal enum LocalLightOperation : uint { Bind, Read, Color, Intensity, Range, Angles, Inner, Outer,
    ShadowRead, CastShadows, ShadowStrength, ShadowBias, ShadowNormalBias, ShadowResolution }

/// <summary>Runtime-only Point identity. Color is linear, intensity relative, range world units. Shadow properties currently configure bounded resources only; shadow shading is not connected.</summary>
public readonly struct PointLight
{
    private readonly LocalLightIdentity _identity;
    internal PointLight(LocalLightIdentity identity) => _identity = identity;
    public string GameObjectId => _identity.GameObjectId ?? string.Empty;
    public bool IsValid => LocalLightAccess.IsValid(_identity);
    public Vector3 Color { get => LocalLightAccess.Read(_identity).Color; set => LocalLightAccess.Write(_identity, LocalLightOperation.Color, value); }
    public float Intensity { get => LocalLightAccess.Read(_identity).Intensity; set => LocalLightAccess.Write(_identity, LocalLightOperation.Intensity, new(value, 0, 0)); }
    public float Range { get => LocalLightAccess.Read(_identity).Range; set => LocalLightAccess.Write(_identity, LocalLightOperation.Range, new(value, 0, 0)); }
    public bool CastShadows { get => LocalLightAccess.ReadShadow(_identity).Cast; set => LocalLightAccess.Write(_identity, LocalLightOperation.CastShadows, new(value ? 1 : 0, 0, 0)); }
    public float ShadowStrength { get => LocalLightAccess.ReadShadow(_identity).Strength; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowStrength, new(value, 0, 0)); }
    public float ShadowBias { get => LocalLightAccess.ReadShadow(_identity).Bias; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowBias, new(value, 0, 0)); }
    public float ShadowNormalBias { get => LocalLightAccess.ReadShadow(_identity).NormalBias; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowNormalBias, new(value, 0, 0)); }
    public uint ShadowResolution { get => LocalLightAccess.ReadShadow(_identity).Resolution; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowResolution, new(value, 0, 0)); }
}

/// <summary>Runtime-only Spot component. Full cone degrees, atomic SetAngles. Shadow properties currently configure bounded resources only; shadow shading is not connected.</summary>
public readonly struct SpotLight
{
    private readonly LocalLightIdentity _identity;
    internal SpotLight(LocalLightIdentity identity) => _identity = identity;
    public string GameObjectId => _identity.GameObjectId ?? string.Empty;
    public bool IsValid => LocalLightAccess.IsValid(_identity);
    public Vector3 Color { get => LocalLightAccess.Read(_identity).Color; set => LocalLightAccess.Write(_identity, LocalLightOperation.Color, value); }
    public float Intensity { get => LocalLightAccess.Read(_identity).Intensity; set => LocalLightAccess.Write(_identity, LocalLightOperation.Intensity, new(value, 0, 0)); }
    public float Range { get => LocalLightAccess.Read(_identity).Range; set => LocalLightAccess.Write(_identity, LocalLightOperation.Range, new(value, 0, 0)); }
    public float InnerSpotAngle { get => LocalLightAccess.Read(_identity).Inner; set => LocalLightAccess.Write(_identity, LocalLightOperation.Inner, new(value, 0, 0)); }
    public float OuterSpotAngle { get => LocalLightAccess.Read(_identity).Outer; set => LocalLightAccess.Write(_identity, LocalLightOperation.Outer, new(value, 0, 0)); }
    public void SetAngles(float inner, float outer) => LocalLightAccess.Write(_identity, LocalLightOperation.Angles, new(inner, outer, 0));
    public bool CastShadows { get => LocalLightAccess.ReadShadow(_identity).Cast; set => LocalLightAccess.Write(_identity, LocalLightOperation.CastShadows, new(value ? 1 : 0, 0, 0)); }
    public float ShadowStrength { get => LocalLightAccess.ReadShadow(_identity).Strength; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowStrength, new(value, 0, 0)); }
    public float ShadowBias { get => LocalLightAccess.ReadShadow(_identity).Bias; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowBias, new(value, 0, 0)); }
    public float ShadowNormalBias { get => LocalLightAccess.ReadShadow(_identity).NormalBias; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowNormalBias, new(value, 0, 0)); }
    public uint ShadowResolution { get => LocalLightAccess.ReadShadow(_identity).Resolution; set => LocalLightAccess.Write(_identity, LocalLightOperation.ShadowResolution, new(value, 0, 0)); }
}

internal static class LocalLightAccess
{
    internal static LocalShadowSnapshot ReadShadow(LocalLightIdentity identity)
    {
        if (identity.ComponentIdentity == 0) throw new InvalidGameObjectHandleException("Unbound light component.");
        var result=ScriptRuntimeApi.Bridge.QueryLocalLight(ScriptRuntimeApi.Current.GameObject,identity,LocalLightOperation.ShadowRead,default,out var state);
        ScriptRuntimeApi.ThrowIfFailed(result,"LocalLight.ShadowRead");return state.Shadow;
    }
    internal static bool TryBind(in GameObjectHandle gameObject, uint kind, out LocalLightIdentity identity)
    {
        identity = default;
        if (gameObject.IsPhysicsIdentity || !gameObject.IsValid) return false;
        var result = ScriptRuntimeApi.Bridge.QueryLocalLight(gameObject, new(gameObject.GameObjectId, kind),
            LocalLightOperation.Bind, default, out var state);
        if (!result.Success) return false;
        identity = state.Identity;
        return identity.ComponentIdentity != 0;
    }
    internal static bool IsValid(LocalLightIdentity identity)
    {
        if (identity.ComponentIdentity == 0) return false;
        try { return ScriptRuntimeApi.Bridge.QueryLocalLight(ScriptRuntimeApi.Current.GameObject,
            identity, LocalLightOperation.Read, default, out _).Success; }
        catch (SenTwinApiException) { return false; }
    }
    internal static LocalLightSnapshot Read(LocalLightIdentity identity)
    {
        if (identity.ComponentIdentity == 0) throw new InvalidGameObjectHandleException("Unbound light component.");
        var result = ScriptRuntimeApi.Bridge.QueryLocalLight(ScriptRuntimeApi.Current.GameObject,
            identity, LocalLightOperation.Read, default, out var state);
        ScriptRuntimeApi.ThrowIfFailed(result, "LocalLight.Read");
        return state;
    }
    internal static void Write(LocalLightIdentity identity, LocalLightOperation operation, Vector3 value)
    {
        if (identity.ComponentIdentity == 0) throw new InvalidGameObjectHandleException("Unbound light component.");
        // Validation is native, shared with the component/Property Registry.
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.QueryLocalLight(ScriptRuntimeApi.Current.GameObject,
            identity, operation, value, out _), "LocalLight.Write");
    }
}
