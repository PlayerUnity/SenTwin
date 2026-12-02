namespace SenTwin.ScriptCore;

/// <summary>A bounded status-record identifier. It grants no GameObject access or lifetime.</summary>
public readonly record struct SceneSwitchRequestId(ulong Value);
public enum SceneSwitchPhase : uint
{
    Idle, Queued, Reading, Validating, AwaitingCommit, Failed, Cancelled, Committed, Committing, FailedAfterCommit
}
public enum SceneSwitchCode : uint
{
    Accepted, Reused, Busy, NoChange, NotRunning, InvalidTarget, AdmissionRejected, InvalidScene,
    MissingResource, Cancelled, Closed, InternalError, CommitPreparationFailed, InitializationFailed,
    Committed, NotSupported, RequestUnavailable, CancellationRejected
}
/// <summary>Value snapshot. Committed does not imply full texture/model/LOD residency.</summary>
public readonly record struct SceneSwitchResult(
    SceneSwitchRequestId RequestId, SceneSwitchPhase Phase, SceneSwitchCode Code,
    string TargetSceneUuid, string ActiveSceneUuid, string Message,
    bool RequiredDataReady = false, bool StreamingResourcesPending = false, bool Irreversible = false,
    ulong CandidateObjectCount = 0, double CandidateBuildMilliseconds = 0,
    double CommitMilliseconds = 0, double FirstValidFrameMilliseconds = -1)
{
    public bool IsCommitted => Phase == SceneSwitchPhase.Committed;
    public bool IsInProgress => Phase is SceneSwitchPhase.Queued or SceneSwitchPhase.Reading or
        SceneSwitchPhase.Validating or SceneSwitchPhase.AwaitingCommit or SceneSwitchPhase.Committing;
    /// <summary>Cancellation was available at this snapshot, but the host may advance before Cancel.
    /// Busy is not an accepted request.</summary>
    public bool CanCancel => RequestId.Value != 0 && !Irreversible &&
        (Code is SceneSwitchCode.Accepted or SceneSwitchCode.Reused) &&
        (Phase is SceneSwitchPhase.Queued or SceneSwitchPhase.Reading or SceneSwitchPhase.Validating or SceneSwitchPhase.AwaitingCommit);
}
/// <summary>Callback-scoped Player capability. Requests never commit or wait inside a callback.
/// Editor Play returns NotSupported. No completion delegates or Task continuations are retained.</summary>
public static class SceneManager
{
    public static SceneSwitchResult RequestSwitch(string sceneUuid)
    {
        ArgumentNullException.ThrowIfNull(sceneUuid);
        return Invoke(0, default, sceneUuid);
    }
    /// <summary>Unknown/expired records return RequestUnavailable. No unbounded request history is kept.</summary>
    public static SceneSwitchResult GetStatus(SceneSwitchRequestId requestId) => Invoke(1, requestId, "");
    public static SceneSwitchResult Status => GetStatus(default);
    public static string ActiveSceneUuid {
        get {
            var status = Status;
            if (status.Code == SceneSwitchCode.NotSupported) throw new RuntimeApiUnavailableException(status.Message);
            return status.ActiveSceneUuid;
        }
    }
    /// <summary>Only a live request before the irreversible frame-boundary commit is cancellable.</summary>
    public static SceneSwitchResult Cancel(SceneSwitchRequestId requestId) => Invoke(2, requestId, "");
    private static SceneSwitchResult Invoke(uint operation, SceneSwitchRequestId id, string target) {
        var scope = ScriptRuntimeApi.Current;
        return ScriptRuntimeApi.Bridge.SceneSwitch(scope.GameObject, operation, id, target);
    }
}
