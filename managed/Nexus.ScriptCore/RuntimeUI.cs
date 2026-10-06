namespace Nexus.ScriptCore;

/// <summary>Play-session-only UI references. They contain stable GameObject IDs, never native pointers.</summary>
public static class RuntimeUI
{
    public static UIButtonRef Button(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
    public static UITextRef Text(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
    public static UIImageRef Image(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
}

public readonly struct UIButtonRef(string gameObjectId, ulong playSession)
{
    private readonly ulong _playSession = playSession;
    public string GameObjectId { get; } =
        !string.IsNullOrWhiteSpace(gameObjectId) ? gameObjectId :
            throw new ArgumentException("A stable GameObjectId is required.", nameof(gameObjectId));

    public IDisposable SubscribeClick(Action callback) =>
        Current().Behaviour.SubscribeButtonClick(GameObjectId, callback);

    private ScriptRuntimeApi.InvocationScope Current()
    {
        var scope = ScriptRuntimeApi.Current;
        if (scope.GameObject.PlaySession != _playSession)
            throw new InvalidGameObjectHandleException("UI Button reference belongs to an expired Play Session.");
        return scope;
    }

    public void SetInteractable(bool interactable)
    {
        var scope = Current();
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitUiMutation(
            scope.GameObject, GameObjectId, "interactable", interactable),
            "UIButton.SetInteractable");
    }
}

public readonly struct UITextRef(string gameObjectId, ulong playSession)
{
    private readonly ulong _playSession = playSession;
    public string GameObjectId { get; } =
        !string.IsNullOrWhiteSpace(gameObjectId) ? gameObjectId :
            throw new ArgumentException("A stable GameObjectId is required.", nameof(gameObjectId));

    public void SetText(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        var scope = ScriptRuntimeApi.Current;
        if (scope.GameObject.PlaySession != _playSession)
            throw new InvalidGameObjectHandleException("UI Text reference belongs to an expired Play Session.");
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitUiMutation(
            scope.GameObject, GameObjectId, "text", text), "UIText.SetText");
    }
}

public readonly struct UIImageRef(string gameObjectId, ulong playSession)
{
    private readonly ulong _playSession = playSession;
    public string GameObjectId { get; } =
        !string.IsNullOrWhiteSpace(gameObjectId) ? gameObjectId :
            throw new ArgumentException("A stable GameObjectId is required.", nameof(gameObjectId));

    public void SetColor(Color color)
    {
        var scope = ScriptRuntimeApi.Current;
        if (scope.GameObject.PlaySession != _playSession)
            throw new InvalidGameObjectHandleException("UI Image reference belongs to an expired Play Session.");
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitUiMutation(
            scope.GameObject, GameObjectId, "imageColor",
            new[] { color.R, color.G, color.B, color.A }), "UIImage.SetColor");
    }
}
