using SenTwin.ScriptCore;
namespace SenTwin.ScriptTests;
[ScriptTypeId("tests.scene-switch-unsupported")]
public sealed class SceneSwitchUnsupportedProbe : SenTwinBehaviour {
    public override void Update() {
        var request=SceneManager.RequestSwitch("unpublished-scene");
        if(request.Code!=SceneSwitchCode.NotSupported || SceneManager.Status.Code!=SceneSwitchCode.NotSupported ||
            SceneManager.GetStatus(new(42)).Code!=SceneSwitchCode.NotSupported || SceneManager.Cancel(new(42)).Code!=SceneSwitchCode.NotSupported)
            throw new InvalidOperationException("A host without Player scene switching did not return NotSupported.");
        if (SceneManager.RequestSwitch(new string('x', 128)).Code != SceneSwitchCode.NotSupported ||
            SceneManager.RequestSwitch("bad\0uuid").Code != SceneSwitchCode.NotSupported)
            throw new InvalidOperationException("Malformed UUID overrode the host's NotSupported capability.");
        bool rejected=false;try{_=SceneManager.ActiveSceneUuid;}catch(RuntimeApiUnavailableException){rejected=true;}
        if(!rejected)throw new InvalidOperationException("Unsupported active Scene query was silently accepted.");
    }
}
