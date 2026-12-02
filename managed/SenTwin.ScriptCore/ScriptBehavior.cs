namespace SenTwin.ScriptCore;

/// <summary>Identifies a user script type independently of its CLR type name.</summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = false, Inherited = false)]
public sealed class ScriptTypeIdAttribute(string typeId) : Attribute
{
    public string Value { get; } = string.IsNullOrWhiteSpace(typeId)
        ? throw new ArgumentException("Script TypeId cannot be empty.", nameof(typeId))
        : typeId;
}

[AttributeUsage(AttributeTargets.Field, AllowMultiple = false, Inherited = true)]
public sealed class SerializeFieldAttribute : Attribute;

[AttributeUsage(AttributeTargets.Field, AllowMultiple = false, Inherited = true)]
public sealed class HideInInspectorAttribute : Attribute;

[AttributeUsage(AttributeTargets.Field, AllowMultiple = true, Inherited = true)]
public sealed class FormerlySerializedAsAttribute(string oldName) : Attribute
{
    public string OldName { get; } = string.IsNullOrWhiteSpace(oldName)
        ? throw new ArgumentException("Former field name cannot be empty.", nameof(oldName))
        : oldName;
}

/// <summary>Overrides the deterministic field identity when a project needs an explicit stable id.</summary>
[AttributeUsage(AttributeTargets.Field, AllowMultiple = false, Inherited = true)]
public sealed class ScriptPropertyIdAttribute(string propertyId) : Attribute
{
    public string Value { get; } = string.IsNullOrWhiteSpace(propertyId)
        ? throw new ArgumentException("Script PropertyId cannot be empty.", nameof(propertyId))
        : propertyId;
}

[AttributeUsage(AttributeTargets.Field, AllowMultiple = false, Inherited = true)]
public sealed class InspectorNameAttribute(string displayName) : Attribute
{
    public string DisplayName { get; } = string.IsNullOrWhiteSpace(displayName)
        ? throw new ArgumentException("Inspector display name cannot be empty.", nameof(displayName))
        : displayName;
}

[AttributeUsage(AttributeTargets.Field, AllowMultiple = false, Inherited = true)]
public sealed class InspectorTooltipAttribute(string tooltip) : Attribute
{
    public string Tooltip { get; } = tooltip ?? string.Empty;
}

/// <summary>Serializable stable GameObject identity; never contains a native address.</summary>
public readonly record struct GameObjectId(string Value);

/// <summary>Serializable stable Asset UUID.</summary>
public readonly record struct AssetUuid(string Value);

/// <summary>A generation-qualified handle supplied by the native runtime.</summary>
public readonly record struct EntityHandle(ulong Value, ulong Generation)
{
    public bool IsValid => Value != 0 && Generation != 0;
}

/// <summary>Data exposed to a script callback by RuntimeBehaviorWorld.</summary>
public readonly record struct ScriptExecutionContext(
    EntityHandle Entity,
    float DeltaTime,
    float FixedDeltaTime);

/// <summary>
/// Base API for SenTwin user scripts. The native RuntimeBehaviorWorld remains the
/// only lifecycle scheduler and invokes these methods through SenTwin.ScriptHost.
/// </summary>
public abstract class ScriptBehavior : SenTwinBehaviour
{
    public virtual void Awake(in ScriptExecutionContext context) { }
    public virtual void OnEnable(in ScriptExecutionContext context) { }
    public virtual void Start(in ScriptExecutionContext context) { }
    public virtual void FixedUpdate(in ScriptExecutionContext context) { }
    public virtual void Update(in ScriptExecutionContext context) { }
    public virtual void LateUpdate(in ScriptExecutionContext context) { }
    public virtual void OnDisable(in ScriptExecutionContext context) { }
    public virtual void OnDestroy(in ScriptExecutionContext context) { }
}
