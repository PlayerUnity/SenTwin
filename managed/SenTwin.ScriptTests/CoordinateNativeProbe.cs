using SenTwin.ScriptCore;
namespace SenTwin.ScriptTests;

// Executed by the real native DotNetHost test, not a mock managed bridge.
[ScriptTypeId("tests.coordinate-native")]
public sealed class CoordinateNativeProbe : SenTwinBehaviour
{
    private CameraRef _camera;
    private int _step;
    private static void Check(bool value,string message) {if(!value)throw new InvalidOperationException(message);}
    private static bool Close(Vector3 a,Vector3 b) => (a-b).Length<.002f;
    public override void Update()
    {
        if (_step++ == 0)
        {
            Check(RuntimeCamera.TryGetGameCamera(out _camera,out var status) && status==CoordinateQueryStatus.Success,"native camera bind");
            Check(_camera.GameObjectId=="camera-stable-id","native camera ID");
            var world=new Vector3(1,1,-2);
            Check(_camera.TryWorldToViewport(world,out var uv,out status),"native project");
            Check(MathF.Abs(uv.Point.X-.625f)<.0001f && MathF.Abs(uv.Point.Y-.25f)<.0001f && uv.InsideFrustum,"native projection convention");
            Check(_camera.TryViewportToWorld(new(uv.Point),new(uv.DeviceDepth),out var restored,out status) && Close(world,restored),"native round trip");
            Check(_camera.TryWorldToScreen(world,out var screen,out status) && screen.Point==new Vector2(1200,240),"native Screen uses RT pixels");
            Check(_camera.TryScreenToWorld(new(screen.Point),new(screen.DeviceDepth),out restored,out status) && Close(world,restored),"native screen round trip");
            Check(_camera.TryScreenRay(new(new(960,480)),out var ray,out status) && MathF.Abs(ray.Direction.Length-1)<.0001f,"native ray");
            Check(CoordinateQueries.TryIntersectPlane(new(new(0,5,0),new(0,-2,0)),new(new(0,4,0),0),out var hit,out status) &&
                hit.Distance==5 && Close(hit.Point,Vector3.Zero),"native plane nonunit normal");
            Check(!_camera.TryScreenRay(new(new(-1,0)),out ray,out status) && status==CoordinateQueryStatus.OutsideImage && ray==default,"outside failure resets output");
            Check(!_camera.TryViewportToWorld(new(new(.5f,.5f)),new(float.NaN),out restored,out status) && status==CoordinateQueryStatus.InvalidDepth,"invalid depth crosses bridge");
            Check(!_camera.TryWorldToScreen(new(float.PositiveInfinity,0,-2),out _,out status) && status==CoordinateQueryStatus.InvalidArgument,"nonfinite rejected");
            Check(_camera.TryGetPointerScreenPosition(out var pointer,out status) && pointer.Pixels==new Vector2(960,480),"routed pointer bridge");
            Check(_camera.TryWorldToViewport(new(0,0,2),out var back,out status) && !back.InFront,"behind is success plus classification");
            Check(!default(CameraRef).TryScreenRay(default,out _,out status),"default camera cannot query");
        }
        else
        {
            var expected=_step switch {2=>CoordinateQueryStatus.CameraMissing,3=>CoordinateQueryStatus.ScopeExpired,_=>CoordinateQueryStatus.ViewUnavailable};
            Check(!_camera.TryViewportRay(new(new(.5f,.5f)),out var ray,out var status) && status==expected && ray==default,"deleted/Scene switch/Stop old camera rejected");
        }
    }
}
