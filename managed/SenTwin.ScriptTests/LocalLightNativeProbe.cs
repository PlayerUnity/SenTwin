using SenTwin.ScriptCore;
namespace SenTwin.ScriptTests;

// Invoked by the real native host with Scene + the production MutationQueue.
[ScriptTypeId("tests.local-light-native")]
public sealed class LocalLightNativeProbe : SenTwinBehaviour
{
    private PointLight _point;
    private SpotLight _spot;
    private int _stage;
    private static void Check(bool value, string text) { if(!value) throw new InvalidOperationException(text); }
    private static void Reject(Action action) {
        bool rejected=false; try {action();} catch(SenTwinApiException) {rejected=true;}
        Check(rejected,"Invalid/stale light write was accepted");
    }
    public override void Update()
    {
        switch (_stage++) {
        case 0:
            Check(GameObject.TryGetPointLight(out _point) && GameObject.TryGetSpotLight(out _spot),"real light bind");
            Check(_point.IsValid && _spot.IsValid && _point.Intensity==1 && _spot.Range==10,"real native initial light read");
            _point.Color=new(1,0,0); _point.Intensity=4; _point.Range=12;
            _spot.Color=new(0,0,1); _spot.Intensity=3; _spot.Range=15;
            _spot.SetAngles(10,60); _spot.InnerSpotAngle=25; _spot.OuterSpotAngle=70;
            Check(_point.Intensity==4 && _spot.InnerSpotAngle==25 && _spot.OuterSpotAngle==70,"queued read-your-writes and atomic cone pair");
            Check(!_point.CastShadows && !_spot.CastShadows && _point.ShadowResolution==512 && _spot.ShadowResolution==1024,"shadow defaults are opt-in");
            _point.CastShadows=true;_point.ShadowStrength=.6f;_point.ShadowBias=.003f;_point.ShadowNormalBias=.04f;_point.ShadowResolution=256;
            _spot.CastShadows=true;_spot.ShadowStrength=.8f;_spot.ShadowBias=.004f;_spot.ShadowNormalBias=.05f;_spot.ShadowResolution=512;
            Check(_point.CastShadows && _point.ShadowStrength==.6f && _point.ShadowBias==.003f && _point.ShadowNormalBias==.04f && _point.ShadowResolution==256 &&
                _spot.CastShadows && _spot.ShadowStrength==.8f && _spot.ShadowBias==.004f && _spot.ShadowNormalBias==.05f && _spot.ShadowResolution==512,"shadow queued read-your-writes");
            Reject(()=>_point.ShadowBias=float.NaN);Reject(()=>_spot.ShadowNormalBias=2);Reject(()=>_point.ShadowResolution=2048);
            Reject(()=>_spot.ShadowStrength=-1);
            _point.Intensity=4; _spot.SetAngles(25,70); // Exact no-op, not another generation.
            Reject(()=>_point.Intensity=float.NaN);
            Reject(()=>_point.Range=0);
            Reject(()=>_spot.SetAngles(80,20));
            Reject(()=>_spot.Color=new(float.PositiveInfinity,0,0));
            Check(!default(PointLight).IsValid && !default(SpotLight).IsValid,"default component handles");
            break;
        case 1:
            Check(!_point.IsValid && _spot.IsValid,"removed/re-added Point must expire without invalidating Spot");
            Reject(()=>_point.Intensity=9);
            _point=GameObject.PointLight;
            Check(_point.Intensity==1,"fresh Point must not inherit stale queued data");
            break;
        case 2:
            Check(!_point.IsValid && !_spot.IsValid,"same-ID replacement Scene must reject old tokens");
            Reject(()=>_spot.Intensity=9);
            _point=GameObject.PointLight; _spot=GameObject.SpotLight;
            Check(_point.Intensity==1 && _spot.InnerSpotAngle==20,"new Scene fresh component values");
            break;
        default:
            Check(!_point.IsValid && !_spot.IsValid,"Stop must invalidate both components");
            Reject(()=>_point.Range=3);
            break;
        }
    }
}
