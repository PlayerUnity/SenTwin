namespace SenTwin.ScriptCore;

/// <summary>
/// Base class for SenTwin user scripts. RuntimeBehaviorWorld remains the only
/// lifecycle scheduler; the Managed host only dispatches these callbacks.
/// </summary>
public abstract class SenTwinBehaviour
{
    private GameObjectHandle _gameObject;
    private readonly Dictionary<string, HashSet<Action>> _buttonClicks =
        new(StringComparer.Ordinal);
    private readonly Dictionary<(string Id,ulong Instance,int Kind),HashSet<Action>> _textEvents=[];
    internal IDisposable SubscribeInputField(string id,ulong instance,int kind,Action callback) {
        ArgumentNullException.ThrowIfNull(callback);
        var key=(id,instance,kind);if(!_textEvents.TryGetValue(key,out var callbacks))_textEvents[key]=callbacks=[];
        callbacks.Add(callback);return new TextSubscription(this,key,callback);
    }
    internal void DispatchInputField(string id,int kind) {
        var scope=ScriptRuntimeApi.Current;
        var result=ScriptRuntimeApi.Bridge.ReadInputField(scope.GameObject,id,0,out ulong instance,out _);
        if(!result.Success)return;
        if(_textEvents.TryGetValue((id,instance,kind),out var callbacks))
            foreach(var callback in callbacks.ToArray())if(callbacks.Contains(callback))callback();
    }
    private sealed class TextSubscription(SenTwinBehaviour owner,(string,ulong,int) key,Action callback):IDisposable {
        public void Dispose() {if(owner._textEvents.TryGetValue(key,out var set)){set.Remove(callback);if(set.Count==0)owner._textEvents.Remove(key);}}
    }

    public GameObjectHandle GameObject
    {
        get
        {
            ScriptRuntimeApi.EnsureValid(_gameObject);
            return _gameObject;
        }
    }

    public TransformHandle Transform => GameObject.Transform;
    public Rigidbody Rigidbody => GameObject.Rigidbody;

    public virtual void Awake() { }
    public virtual void OnEnable() { }
    public virtual void Start() { }
    public virtual void FixedUpdate() { }
    public virtual void Update() { }
    public virtual void LateUpdate() { }
    public virtual void OnDisable() { }
    public virtual void OnDestroy() { }
    public virtual void OnCollisionEnter(Collision collision) { }
    public virtual void OnCollisionStay(Collision collision) { }
    public virtual void OnCollisionExit(Collision collision) { }
    public virtual void OnTriggerEnter(Collider other) { }
    public virtual void OnTriggerStay(Collider other) { }
    public virtual void OnTriggerExit(Collider other) { }

    internal IDisposable SubscribeButtonClick(string targetId, Action callback)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(targetId);
        ArgumentNullException.ThrowIfNull(callback);
        if (!_buttonClicks.TryGetValue(targetId, out var callbacks))
            _buttonClicks[targetId] = callbacks = [];
        callbacks.Add(callback); // Repeated subscriptions of the same delegate are idempotent.
        return new ButtonClickSubscription(this, targetId, callback);
    }

    internal void DispatchButtonClick(string targetId)
    {
        if (_buttonClicks.TryGetValue(targetId, out var callbacks))
            foreach (var callback in callbacks.ToArray())
                if (callbacks.Contains(callback)) callback();
    }

    internal void ClearUiSubscriptions() { _buttonClicks.Clear(); _textEvents.Clear(); }

    private sealed class ButtonClickSubscription(
        SenTwinBehaviour owner, string targetId, Action callback) : IDisposable
    {
        private bool _disposed;
        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            if (owner._buttonClicks.TryGetValue(targetId, out var callbacks))
            {
                callbacks.Remove(callback);
                if (callbacks.Count == 0) owner._buttonClicks.Remove(targetId);
            }
        }
    }

    internal IDisposable EnterCallback(
        GameObjectHandle gameObject,
        RuntimeTickSnapshot time,
        RuntimeInputSnapshot input)
    {
        _gameObject = gameObject;
        ScriptRuntimeApi.EnsureValid(gameObject);
        return ScriptRuntimeApi.EnterInvocation(this, gameObject, time, input);
    }
}
