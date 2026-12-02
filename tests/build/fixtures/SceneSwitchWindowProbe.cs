using System;
using System.IO;
using SenTwin.ScriptCore;
using SceneSwitchDemo;

// Included only in the isolated scripted Player acceptance package.
[ScriptTypeId("acceptance.scene-switch.window-probe")]
public sealed class SceneSwitchWindowProbe : SenTwinBehaviour
{
    private const string StepKey = "SENTWIN_SCENE_WINDOW_PROBE_STEP";
    private const string InvalidUuid = "8f21d3a0-7000-4000-8000-ffffffffffff";
    private bool _stopped;

    public override void Update()
    {
        if (_stopped || !int.TryParse(Environment.GetEnvironmentVariable(StepKey), out var step)) return;
        try {
            var state = SceneManager.Status;
            if (step == 0) {
                Require(state.ActiveSceneUuid == SceneSwitchPage.SceneA, "Startup is not A");
                var invalid = SceneManager.RequestSwitch(InvalidUuid);
                Require(invalid.Code == SceneSwitchCode.InvalidTarget && invalid.ActiveSceneUuid == SceneSwitchPage.SceneA,
                    "Unpublished target did not retain A");
                Record("scene-probe.invalid-target:retained-A");
                foreach (var malformed in new[] { "bad\0uuid", new string('x', 128), new string('界', 43), "\uD800" }) {
                    var rejected = SceneManager.RequestSwitch(malformed);
                    Require(rejected.Code == SceneSwitchCode.InvalidTarget && rejected.ActiveSceneUuid == SceneSwitchPage.SceneA &&
                        rejected.RequestId.Value != 0 && SceneManager.GetStatus(rejected.RequestId).Code == SceneSwitchCode.InvalidTarget,
                        "Malformed target was not rejected by the active Player");
                }
                Record("scene-probe.malformed-target:retained-A");
                var pending = SceneManager.RequestSwitch(SceneSwitchPage.SceneB);
                Require(pending.CanCancel, "B is not cancellable in the request callback");
                var cancelled = SceneManager.Cancel(pending.RequestId);
                Require(cancelled.Code == SceneSwitchCode.Cancelled &&
                    SceneManager.GetStatus(pending.RequestId).Phase == SceneSwitchPhase.Cancelled &&
                    SceneManager.ActiveSceneUuid == SceneSwitchPage.SceneA, "Cancellation did not retain A");
                Record("scene-probe.cancelled:retained-A");
                Advance(1);
                return;
            }
            if (state.IsInProgress || (state.IsCommitted && state.FirstValidFrameMilliseconds < 0)) return;
            var expected = step % 2 == 1 ? SceneSwitchPage.SceneA : SceneSwitchPage.SceneB;
            Require(state.ActiveSceneUuid == expected, "Wrong active Scene after switch");
            if (step > 1) Require(state.IsCommitted, "Expected a committed first frame");
            if (step == 7) {
                _stopped = true;
                Record("scene-probe.done:6");
                return;
            }
            var target = expected == SceneSwitchPage.SceneA ? SceneSwitchPage.SceneB : SceneSwitchPage.SceneA;
            var request = SceneManager.RequestSwitch(target);
            if (request.Code == SceneSwitchCode.Busy) return; // The cancelled worker may be draining.
            Require(request.CanCancel && request.ActiveSceneUuid == expected, "Request committed inline or was not accepted");
            Advance(step + 1);
        } catch (Exception error) {
            _stopped = true;
            Record("scene-probe.failure:" + error.Message);
        }
    }

    private static void Advance(int step) => Environment.SetEnvironmentVariable(StepKey, step.ToString());
    private static void Record(string message)
    {
        // The test harness supplies an absolute, package-external file. The
        // ordinary Player does not install an Editor managed-log consumer.
        var file = Environment.GetEnvironmentVariable("SENTWIN_SCENE_WINDOW_PROBE_EVIDENCE");
        if (!string.IsNullOrEmpty(file) && Path.IsPathFullyQualified(file))
            File.AppendAllText(file, message + Environment.NewLine);
        Debug.Log(message);
    }
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
