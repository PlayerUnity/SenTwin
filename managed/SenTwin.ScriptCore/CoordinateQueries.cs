namespace SenTwin.ScriptCore;

// Values match the native query core. A failed Try has only default outputs;
// default is not a valid world point/ray unless Try returned true.
public enum CoordinateQueryStatus : uint
{
    Success, InvalidArgument, UnsupportedProjection, UnsupportedDepthConvention,
    InvalidMatrix, SingularMatrix, InvalidViewport, InvalidDepth, PointAtInfinity,
    UnrepresentableResult, DegenerateRay, InvalidPlane, Parallel, Coplanar, BehindRay,
    OutsideImage, ViewUnavailable, ScopeExpired, CameraMissing, CameraNotPresented
}
/// <summary>Actual clip.z/clip.w in [0,1], nonlinear device depth, not camera-space/world distance. No implicit depth readback.</summary>
public readonly record struct DeviceDepth01(float Value);
/// <summary>Continuous actual Game/Player output pixels: top-left origin, X right, Y down. Not window logical, desktop or ImGui coordinates.</summary>
public readonly record struct ScreenPoint(Vector2 Pixels);
/// <summary>Normalized image coordinates: top-left (0,0), bottom-right (1,1), Y down; finite outside values may be extrapolated.</summary>
public readonly record struct ViewportPoint(Vector2 Value);
public readonly record struct Ray(Vector3 Origin, Vector3 Direction);
/// <summary>Dot(Normal, world) + Offset = 0. Non-unit normals are supported.</summary>
public readonly record struct Plane(Vector3 Normal, float Offset);
public readonly record struct RayPlaneHit(Vector3 Point, float Distance);
public readonly record struct CoordinateProjection(Vector2 Point, float DeviceDepth,
    bool InFront, bool InsideImage, bool InsideDepth)
{
    public bool InsideFrustum => InFront && InsideImage && InsideDepth;
}

/// <summary>Stable identity of the presented Game/Player camera, never an editor Scene camera or native pointer.</summary>
public readonly record struct CameraRef
{
    public string GameObjectId { get; }
    internal ulong SceneLifetime { get; }
    internal ulong PlaySession { get; }
    internal ulong RuntimeEpoch { get; }
    internal CameraRef(string id, ulong scene, ulong play, ulong epoch)
        => (GameObjectId, SceneLifetime, PlaySession, RuntimeEpoch) = (id, scene, play, epoch);

    public bool TryWorldToViewport(Vector3 world, out CoordinateProjection result, out CoordinateQueryStatus status)
        => Project(1, world, out result, out status);
    public bool TryWorldToScreen(Vector3 world, out CoordinateProjection result, out CoordinateQueryStatus status)
        => Project(3, world, out result, out status);
    private bool Project(uint op, Vector3 point, out CoordinateProjection result, out CoordinateQueryStatus status)
    {
        result = default;
        if (!CoordinateQueries.Invoke(new(op, this, point), out var r, out status)) return false;
        result = new(new(r.Point.X, r.Point.Y), r.Depth, (r.Flags & 1) != 0, (r.Flags & 2) != 0, (r.Flags & 4) != 0);
        return true;
    }
    public bool TryViewportToWorld(ViewportPoint point, DeviceDepth01 depth, out Vector3 world, out CoordinateQueryStatus status)
        => Unproject(2, point.Value, depth, out world, out status);
    public bool TryScreenToWorld(ScreenPoint point, DeviceDepth01 depth, out Vector3 world, out CoordinateQueryStatus status)
        => Unproject(4, point.Pixels, depth, out world, out status);
    private bool Unproject(uint op, Vector2 p, DeviceDepth01 depth, out Vector3 world, out CoordinateQueryStatus status)
    {
        world = default;
        if (!CoordinateQueries.Invoke(new(op, this, new(p.X, p.Y, 0), depth.Value), out var r, out status)) return false;
        world = r.Point; return true;
    }
    /// <summary>Origin on the effective device near plane; normalized direction. No half-pixel shift.</summary>
    public bool TryViewportRay(ViewportPoint point, out Ray ray, out CoordinateQueryStatus status)
        => MakeRay(5, point.Value, out ray, out status);
    public bool TryScreenRay(ScreenPoint point, out Ray ray, out CoordinateQueryStatus status)
        => MakeRay(6, point.Pixels, out ray, out status);
    private bool MakeRay(uint op, Vector2 p, out Ray ray, out CoordinateQueryStatus status)
    {
        ray = default;
        if (!CoordinateQueries.Invoke(new(op, this, new(p.X, p.Y, 0)), out var r, out status)) return false;
        ray = new(r.Point, r.Direction); return true;
    }
    /// <summary>Existing routed pointer, in actual output pixels; never ImGui/client coordinates. False outside the image or during resize.</summary>
    public bool TryGetPointerScreenPosition(out ScreenPoint point, out CoordinateQueryStatus status)
    {
        point = default;
        if (!CoordinateQueries.Invoke(new(7, this), out var r, out status)) return false;
        point = new(new(r.Point.X, r.Point.Y)); return true;
    }
}

public static class RuntimeCamera
{
    public static bool TryGetGameCamera(out CameraRef camera, out CoordinateQueryStatus status)
        => TryGetGameCamera(out camera, out _, out status);

    /// <summary>Gets the presented camera and its current image size in pixels.</summary>
    public static bool TryGetGameCamera(out CameraRef camera, out Vector2 imageSize, out CoordinateQueryStatus status)
    {
        camera = default; imageSize = default;
        if (!CoordinateQueries.Invoke(new(0), out var r, out status)) return false;
        camera = r.Camera; imageSize = r.Extent; return true;
    }
}
public static class CoordinateQueries
{
    public static bool TryIntersectPlane(Ray ray, Plane plane, out RayPlaneHit hit, out CoordinateQueryStatus status)
    {
        hit = default;
        if (!Invoke(new(8, Point: ray.Origin, Direction: ray.Direction, Plane: plane), out var r, out status)) return false;
        hit = new(r.Point, r.Distance); return true;
    }
    internal static bool Invoke(CoordinateQueryRequest q, out CoordinateQueryReply reply, out CoordinateQueryStatus status)
    {
        reply = default; status = CoordinateQueryStatus.ScopeExpired;
        try
        {
            var scope = ScriptRuntimeApi.Current;
            status = ScriptRuntimeApi.Bridge.QueryCoordinates(scope.GameObject, q, out var response);
            if (status != CoordinateQueryStatus.Success) return false;
            reply = response; return true;
        }
        catch (SenTwinApiException) { return false; }
    }
}
internal readonly record struct CoordinateQueryRequest(uint Operation, CameraRef Camera = default,
    Vector3 Point = default, float Depth = 0, Vector3 Direction = default, Plane Plane = default);
internal readonly record struct CoordinateQueryReply(CameraRef Camera, Vector3 Point, Vector3 Direction,
    float Depth, float Distance, uint Flags, Vector2 Extent);
