using System;
using System.Collections.Generic;
using SenTwin.ScriptCore;

namespace SceneSwitchDemo;

[ScriptTypeId("examples.scene-switch.page.v1")]
public sealed class SceneSwitchPage : SenTwinBehaviour
{
    public const string SceneA = "8f21d3a0-7000-4000-8000-00000000a001";
    public const string SceneB = "8f21d3a0-7000-4000-8000-00000000b001";
    private readonly List<IDisposable> _subscriptions = [];
    private SceneSwitchRequestId _request;
    private SceneSwitchPhase _phase;
    private string _active = "";
    private bool _live, _supported;
    private float _physicsElapsed;
    private string OtherScene => _active == SceneA ? SceneB : SceneA;
    public static string Id(int n) => "8f21d3a0-7000-4000-8000-" + n.ToString("x12");
    public override void Awake() {
        _supported = SceneManager.Status.Code != SceneSwitchCode.NotSupported;
        if (!_supported) { Debug.Log("scene-demo.unsupported:Editor Play"); return; }
        _active = SceneManager.ActiveSceneUuid;
        Debug.Log("scene-demo.awake:" + _active);
    }
    public override void OnEnable() {
        _live = true;
        if (!_supported) {
            Show(SceneManager.Status);
            foreach (int button in new[] { 4, 5, 6, 7 }) RuntimeUI.Button(Id(button)).SetInteractable(false);
            return;
        }
        _subscriptions.Add(RuntimeUI.Button(Id(4)).SubscribeClick(() => Request(OtherScene)));
        _subscriptions.Add(RuntimeUI.Button(Id(5)).SubscribeClick(() => Request("8f21d3a0-7000-4000-8000-ffffffffffff")));
        _subscriptions.Add(RuntimeUI.Button(Id(6)).SubscribeClick(CancelOrProbe));
        _subscriptions.Add(RuntimeUI.Button(Id(7)).SubscribeClick(() => Request(_active)));
        Show(SceneManager.Status);
        UpdateCancelButton(default);
    }
    public override void Start() {
        if (!_supported) return;
        Show(SceneManager.Status); // B's own lifecycle observes Committed, never an old-script completion callback.
        Debug.Log("scene-demo.start:" + SceneManager.ActiveSceneUuid);
    }
    private void Request(string target) {
        if (!_live) return;
        var result = SceneManager.RequestSwitch(target);
        // Busy/NoChange are feedback, not a replacement for our active request.
        if (result.IsInProgress && (result.Code is SceneSwitchCode.Accepted or SceneSwitchCode.Reused)) ObserveRequest(result);
        Show(result);
    }
    private void CancelOrProbe() {
        if (!_live) return;
        if (_request.Value == 0) {
            // Deliberate test: request and cancel in ONE callback, before the
            // host can commit. The ordinary Switch action remains unthrottled.
            var probe = SceneManager.RequestSwitch(OtherScene);
            if (!probe.CanCancel) { Show(probe); return; }
            ObserveRequest(probe);
        }
        var result = SceneManager.Cancel(_request);
        ObserveRequest(SceneManager.GetStatus(_request));
        Show(result);
    }
    private void ObserveRequest(SceneSwitchResult result) {
        _phase = result.Phase;
        _request = result.IsInProgress ? result.RequestId : default;
        UpdateCancelButton(result);
    }
    private void UpdateCancelButton(SceneSwitchResult result) {
        RuntimeUI.Text(Id(0x206)).SetText(_request.Value != 0 ? "Cancel before commit" : "Test request + cancel");
        RuntimeUI.Button(Id(6)).SetInteractable(_request.Value == 0 || result.CanCancel);
    }
    public override void Update() {
        if (!_live) return;
        _physicsElapsed += Time.DeltaTime;
        if (_supported && _physicsElapsed >= .25f) {
            _physicsElapsed = 0;
            RuntimeUI.Text(Id(9)).SetText($"Physics: Y={GameObject.Transform.Position.Y:F2} (gravity + floor)");
        }
        if (_request.Value == 0) return;
        var result = SceneManager.GetStatus(_request);
        if (result.Phase != _phase) { ObserveRequest(result); Show(result); }
    }
    private void Show(SceneSwitchResult result) {
        string label = !_supported ? "Editor Play / unsupported" : _active == SceneA ? "A / CYAN" : "B / AMBER";
        RuntimeUI.Text(Id(3)).SetText($"Active: {label}\n{result.Code} / {result.Phase}\n{result.Message}");
        Debug.Log($"scene-demo.status:{_active}:{result.Code}:{result.Phase}:{result.RequestId.Value}");
    }
    public override void OnDisable() {
        _live = false;
        foreach (var subscription in _subscriptions) subscription.Dispose();
        _subscriptions.Clear();
        Debug.Log("scene-demo.disable:" + _active);
    }
    public override void OnDestroy() => Debug.Log("scene-demo.destroy:" + _active);
}
