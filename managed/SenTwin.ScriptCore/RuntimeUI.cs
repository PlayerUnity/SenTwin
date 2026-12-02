namespace SenTwin.ScriptCore;

/// <summary>Play-session-only UI references. They contain stable GameObject IDs, never native pointers.</summary>
public static class RuntimeUI
{
    public static UIInputFieldRef InputField(string gameObjectId) {
        var scope=ScriptRuntimeApi.Current;
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.ReadInputField(scope.GameObject,gameObjectId,0,out ulong instance,out _),"InputField.Bind");
        return new(gameObjectId,scope.GameObject.PlaySession,instance);
    }
    public static UIElementRef Element(string gameObjectId) => new(gameObjectId,ScriptRuntimeApi.Current.GameObject.PlaySession);
    public static UIButtonRef Button(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
    public static UITextRef Text(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
    public static UIImageRef Image(string gameObjectId) =>
        new(gameObjectId, ScriptRuntimeApi.Current.GameObject.PlaySession);
}

public enum InputFieldContentMode { Standard, Password }
public readonly struct UIElementRef(string gameObjectId,ulong playSession)
{
    public void SetActive(bool active) {
        var scope=ScriptRuntimeApi.Current;
        if(scope.GameObject.PlaySession!=playSession)throw new InvalidGameObjectHandleException("Expired UI page.");
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitUiMutation(scope.GameObject,gameObjectId,"active",active),"UIElement.SetActive");
    }
}
/// <summary>Explicit text reads may expose sensitive input to this script. Events contain no text.</summary>
public readonly struct UIInputFieldRef(string gameObjectId,ulong playSession,ulong componentIdentity)
{
    public string GameObjectId { get; }=gameObjectId;
    private ScriptRuntimeApi.InvocationScope Current() {
        var scope=ScriptRuntimeApi.Current;
        if(scope.GameObject.PlaySession!=playSession)throw new InvalidGameObjectHandleException("Expired InputField session.");
        return scope;
    }
    public string Text {
        get { var scope=Current();ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.ReadInputField(scope.GameObject,GameObjectId,componentIdentity,out _,out string text),"InputField.Read");return text; }
        set => SetText(value);
    }
    private void Send(string operation,object value) {
        var scope=Current();ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitInputField(scope.GameObject,GameObjectId,componentIdentity,operation,value),"InputField.Edit");
    }
    public void SetText(string text) {ArgumentNullException.ThrowIfNull(text);Send("text",text);}
    public void SetTextWithoutNotify(string text) {ArgumentNullException.ThrowIfNull(text);Send("silent",text);}
    public void Focus()=>Send("focus",true);
    public void ReleaseFocus()=>Send("blur",true);
    public void SetInteractable(bool value)=>Send("interactable",value);
    public void SetReadOnly(bool value)=>Send("readonly",value);
    public void SetContentMode(InputFieldContentMode mode) {
        if(!Enum.IsDefined(mode))throw new ArgumentOutOfRangeException(nameof(mode));
        Send("password",mode==InputFieldContentMode.Password);
    }
    public IDisposable SubscribeValueChanged(Action callback)=>Subscribe(0,callback);
    public IDisposable SubscribeEndEdit(Action callback)=>Subscribe(1,callback);
    public IDisposable SubscribeSubmit(Action callback)=>Subscribe(2,callback);
    private IDisposable Subscribe(int kind,Action callback)=>Current().Behaviour.SubscribeInputField(GameObjectId,componentIdentity,kind,callback);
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
