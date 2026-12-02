using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using SenTwin.ScriptCore;

namespace SenTwin.ScriptHost;

public enum ScriptLifecycleCallback
{
    Awake,
    Enable,
    Start,
    FixedUpdate,
    Update,
    LateUpdate,
    Disable,
    Destroy,
    CollisionEnter, CollisionStay, CollisionExit,
    TriggerEnter, TriggerStay, TriggerExit,
    UIButtonClick,
    UIInputFieldChanged, UIInputFieldEndEdit, UIInputFieldSubmit,
}

public sealed record ScriptTypeDescriptor(string TypeId, string TypeName, Type RuntimeType);

public sealed record ScriptAssemblyUnloadResult(
    bool Success,
    bool LoadContextCollected,
    string Diagnostic);

/// <summary>Discovers and invokes SenTwinBehaviour types without native dependencies.</summary>
public static class ScriptTypeCatalog
{
    public static IReadOnlyDictionary<string, ScriptTypeDescriptor> Discover(Assembly assembly)
    {
        ArgumentNullException.ThrowIfNull(assembly);
        var result = new Dictionary<string, ScriptTypeDescriptor>(StringComparer.Ordinal);

        foreach (var type in assembly.GetTypes()
                     .Where(type => !type.IsAbstract && typeof(SenTwinBehaviour).IsAssignableFrom(type)))
        {
            var attribute = type.GetCustomAttribute<ScriptTypeIdAttribute>();
            if (attribute is null)
            {
                continue;
            }

            var descriptor = new ScriptTypeDescriptor(
                attribute.Value,
                type.FullName ?? type.Name,
                type);
            if (!result.TryAdd(descriptor.TypeId, descriptor))
            {
                throw new InvalidOperationException(
                    $"Duplicate Script TypeId '{descriptor.TypeId}' in '{assembly.FullName}'.");
            }
        }

        return result;
    }

    public static SenTwinBehaviour CreateInstance(ScriptTypeDescriptor descriptor)
    {
        ArgumentNullException.ThrowIfNull(descriptor);
        return Activator.CreateInstance(descriptor.RuntimeType) as SenTwinBehaviour
            ?? throw new InvalidOperationException(
                $"Cannot create script type '{descriptor.TypeName}'. A public parameterless constructor is required.");
    }

    public static void Invoke(
        ScriptBehavior instance,
        ScriptLifecycleCallback callback,
        in ScriptExecutionContext context)
    {
        ArgumentNullException.ThrowIfNull(instance);
        switch (callback)
        {
            case ScriptLifecycleCallback.Awake: instance.Awake(context); break;
            case ScriptLifecycleCallback.Enable: instance.OnEnable(context); break;
            case ScriptLifecycleCallback.Start: instance.Start(context); break;
            case ScriptLifecycleCallback.FixedUpdate: instance.FixedUpdate(context); break;
            case ScriptLifecycleCallback.Update: instance.Update(context); break;
            case ScriptLifecycleCallback.LateUpdate: instance.LateUpdate(context); break;
            case ScriptLifecycleCallback.Disable: instance.OnDisable(context); break;
            case ScriptLifecycleCallback.Destroy: instance.OnDestroy(context); break;
            default: throw new ArgumentOutOfRangeException(nameof(callback), callback, null);
        }
    }

    internal static void InvokeUserApi(
        SenTwinBehaviour instance,
        ScriptLifecycleCallback callback,
        GameObjectHandle gameObject,
        RuntimeTickSnapshot time,
        RuntimeInputSnapshot input,
        Collision? collision = null,
        Collider? otherCollider = null,
        string? uiClickTarget = null)
    {
        ArgumentNullException.ThrowIfNull(instance);
        using var scope = instance.EnterCallback(gameObject, time, input);
        switch (callback)
        {
            case ScriptLifecycleCallback.Awake: instance.Awake(); break;
            case ScriptLifecycleCallback.Enable: instance.OnEnable(); break;
            case ScriptLifecycleCallback.Start: instance.Start(); break;
            case ScriptLifecycleCallback.FixedUpdate: instance.FixedUpdate(); break;
            case ScriptLifecycleCallback.Update: instance.Update(); break;
            case ScriptLifecycleCallback.LateUpdate: instance.LateUpdate(); break;
            case ScriptLifecycleCallback.Disable:
                try { instance.OnDisable(); }
                finally { instance.ClearUiSubscriptions(); }
                break;
            case ScriptLifecycleCallback.Destroy:
                try { instance.OnDestroy(); }
                finally { instance.ClearUiSubscriptions(); }
                break;
            case ScriptLifecycleCallback.UIButtonClick:
                instance.DispatchButtonClick(uiClickTarget ?? string.Empty); break;
            case ScriptLifecycleCallback.UIInputFieldChanged:instance.DispatchInputField(uiClickTarget??string.Empty,0);break;
            case ScriptLifecycleCallback.UIInputFieldEndEdit:instance.DispatchInputField(uiClickTarget??string.Empty,1);break;
            case ScriptLifecycleCallback.UIInputFieldSubmit:instance.DispatchInputField(uiClickTarget??string.Empty,2);break;
            case ScriptLifecycleCallback.CollisionEnter:
                instance.OnCollisionEnter(collision ?? default); break;
            case ScriptLifecycleCallback.CollisionStay:
                instance.OnCollisionStay(collision ?? default); break;
            case ScriptLifecycleCallback.CollisionExit:
                instance.OnCollisionExit(collision ?? default); break;
            case ScriptLifecycleCallback.TriggerEnter:
                instance.OnTriggerEnter(otherCollider ?? default); break;
            case ScriptLifecycleCallback.TriggerStay:
                instance.OnTriggerStay(otherCollider ?? default); break;
            case ScriptLifecycleCallback.TriggerExit:
                instance.OnTriggerExit(otherCollider ?? default); break;
            default: throw new ArgumentOutOfRangeException(nameof(callback), callback, null);
        }
    }
}

/// <summary>Owns one collectible project-script assembly generation.</summary>
public sealed class ScriptAssemblyLoadSession : IDisposable
{
    private ProjectScriptLoadContext? _loadContext;
    private readonly Dictionary<string, ScriptTypeDescriptor> _types;
    private readonly HashSet<SenTwinBehaviour> _instances = [];
    private readonly List<Action> _unloadCleanup = [];
    private readonly List<GCHandle> _gcHandles = [];
    private readonly List<Task> _backgroundTasks = [];
    private readonly CancellationTokenSource _unloadCancellation = new();
    private bool _disposed;
    private ScriptAssemblyUnloadResult? _unloadResult;

    private ScriptAssemblyLoadSession(
        ProjectScriptLoadContext loadContext,
        IReadOnlyDictionary<string, ScriptTypeDescriptor> types)
    {
        _loadContext = loadContext;
        _types = new Dictionary<string, ScriptTypeDescriptor>(types, StringComparer.Ordinal);
    }

    public IReadOnlyCollection<ScriptTypeDescriptor> Types => _types.Values;
    public CancellationToken UnloadCancellation => _unloadCancellation.Token;

    public static ScriptAssemblyLoadSession Load(string assemblyPath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(assemblyPath);
        var fullPath = Path.GetFullPath(assemblyPath);
        if (!File.Exists(fullPath))
        {
            throw new FileNotFoundException("Project script assembly was not found.", fullPath);
        }

        var context = new ProjectScriptLoadContext(fullPath);
        try
        {
            var assembly = context.LoadFromAssemblyPath(fullPath);
            return new ScriptAssemblyLoadSession(context, ScriptTypeCatalog.Discover(assembly));
        }
        catch
        {
            context.Unload();
            throw;
        }
    }

    public SenTwinBehaviour CreateInstance(string typeId)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (!_types.TryGetValue(typeId, out var descriptor))
        {
            throw new KeyNotFoundException($"Script TypeId '{typeId}' was not found.");
        }

        var instance = ScriptTypeCatalog.CreateInstance(descriptor);
        _instances.Add(instance);
        return instance;
    }

    public void ReleaseInstance(SenTwinBehaviour instance)
    {
        ArgumentNullException.ThrowIfNull(instance);
        if (!_instances.Remove(instance)) return;
        instance.ClearUiSubscriptions();
        if (instance is IDisposable disposable) disposable.Dispose();
    }

    public void RegisterUnloadCleanup(Action cleanup)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(cleanup);
        _unloadCleanup.Add(cleanup);
    }

    public void RegisterGcHandle(GCHandle handle)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (!handle.IsAllocated)
            throw new ArgumentException("GCHandle must be allocated.", nameof(handle));
        _gcHandles.Add(handle);
    }

    public void RegisterBackgroundTask(Task task)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(task);
        _backgroundTasks.Add(task);
    }

    public ScriptAssemblyUnloadResult UnloadAndVerify(int maximumGcCycles = 8)
    {
        if (_unloadResult is not null) return _unloadResult;
        if (maximumGcCycles <= 0)
            throw new ArgumentOutOfRangeException(nameof(maximumGcCycles));

        _disposed = true;
        var cleanupErrors = new List<string>();
        _unloadCancellation.Cancel();
        foreach (var instance in _instances)
        {
            try
            {
                instance.ClearUiSubscriptions();
                if (instance is IDisposable disposable) disposable.Dispose();
            }
            catch (Exception exception)
            {
                cleanupErrors.Add($"Instance cleanup: {exception.Message}");
            }
        }
        _instances.Clear();
        for (int index = _unloadCleanup.Count - 1; index >= 0; --index)
        {
            try { _unloadCleanup[index](); }
            catch (Exception exception)
            {
                cleanupErrors.Add($"Callback/event cleanup: {exception.Message}");
            }
        }
        _unloadCleanup.Clear();
        foreach (var handle in _gcHandles)
            if (handle.IsAllocated) handle.Free();
        _gcHandles.Clear();
        if (_backgroundTasks.Count != 0)
        {
            try
            {
                if (!Task.WaitAll([.. _backgroundTasks], millisecondsTimeout: 500))
                    cleanupErrors.Add("Background tasks did not stop within 500 ms.");
            }
            catch (AggregateException exception)
            {
                var failures = exception.Flatten().InnerExceptions
                    .Where(error => error is not TaskCanceledException)
                    .ToArray();
                if (failures.Length != 0)
                    cleanupErrors.Add(
                        $"Background task cleanup: {string.Join("; ", failures.Select(error => error.Message))}");
            }
        }
        _backgroundTasks.Clear();
        _unloadCancellation.Dispose();
        _types.Clear();
        var weakContext = BeginUnload();
        if (weakContext is null)
        {
            return _unloadResult = new(true, true, string.Empty);
        }
        for (var cycle = 0; cycle < maximumGcCycles && weakContext.IsAlive; ++cycle)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
            GC.Collect();
        }
        bool collected = !weakContext.IsAlive;
        string cleanupDiagnostic = string.Join(" ", cleanupErrors);
        return _unloadResult = collected && cleanupErrors.Count == 0
            ? new(true, true, string.Empty)
            : new(false, collected,
                (collected
                    ? "Managed unload cleanup failed. " + cleanupDiagnostic
                    : "Collectible AssemblyLoadContext is still rooted after cleanup; check static events, callbacks, GCHandles, and background tasks. " + cleanupDiagnostic).Trim());
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private WeakReference? BeginUnload()
    {
        var context = Interlocked.Exchange(ref _loadContext, null);
        if (context is null) return null;
        var weak = new WeakReference(context, trackResurrection: false);
        context.Unload();
        return weak;
    }

    public void Dispose()
    {
        if (_disposed && _unloadResult is not null) return;
        _ = UnloadAndVerify();
    }

    private sealed class ProjectScriptLoadContext(string mainAssemblyPath)
        : AssemblyLoadContext(isCollectible: true)
    {
        private static readonly string ScriptCoreAssemblyName =
            typeof(SenTwinBehaviour).Assembly.GetName().Name!;
        private readonly AssemblyDependencyResolver _resolver = new(mainAssemblyPath);

        protected override Assembly? Load(AssemblyName assemblyName)
        {
            // ScriptCore is shared with the host so user types preserve identity.
            if (string.Equals(assemblyName.Name, ScriptCoreAssemblyName, StringComparison.Ordinal))
            {
                // ScriptHost itself can be loaded by hostfxr into a component
                // AssemblyLoadContext rather than AssemblyLoadContext.Default.
                // Returning null would only probe Default and makes project
                // scripts fail to resolve the exact ScriptCore assembly that
                // defines SenTwinBehaviour. Explicitly share the Host's copy so
                // user types retain identity in both hosting modes.
                return typeof(SenTwinBehaviour).Assembly;
            }

            var path = _resolver.ResolveAssemblyToPath(assemblyName);
            return path is null ? null : LoadFromAssemblyPath(path);
        }
    }
}
