namespace SenTwin.ScriptCore;

public readonly struct InputActionReference
{
    public InputActionReference(string actionUuid)
    {
        if (string.IsNullOrWhiteSpace(actionUuid))
            throw new InvalidInputActionReferenceException(
                "InputActionReference requires a stable Action UUID.");
        ActionUuid = actionUuid;
        RuntimeHash = Input.StableIdentifierHash(actionUuid);
    }

    public string ActionUuid { get; }
    internal ulong RuntimeHash { get; }
    public bool IsValid => !string.IsNullOrWhiteSpace(ActionUuid) && RuntimeHash != 0;
}

public static class Input
{
    private static InputActionStateSnapshot FindByName(string actionPath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(actionPath);
        ulong hash = StableIdentifierHash(actionPath);
        if (ScriptRuntimeApi.Current.Input.TryFind(
                hash, byUuid: false, out var state)) return state;
        ScriptRuntimeApi.ReportMissingInputAction(hash, actionPath);
        return default;
    }

    private static InputActionStateSnapshot FindByReference(
        in InputActionReference reference)
    {
        if (!reference.IsValid)
            throw new InvalidInputActionReferenceException(
                "InputActionReference has no stable Action UUID.");
        if (ScriptRuntimeApi.Current.Input.TryFind(
                reference.RuntimeHash, byUuid: true, out var state)) return state;
        ScriptRuntimeApi.ReportMissingInputAction(
            reference.RuntimeHash, reference.ActionUuid);
        return default;
    }

    public static bool IsPressed(string actionPath) =>
        (FindByName(actionPath).Flags & InputActionStateFlags.Pressed) != 0;
    public static bool WasPressedThisFrame(string actionPath) =>
        (FindByName(actionPath).Flags & InputActionStateFlags.PressedThisFrame) != 0;
    public static bool WasReleasedThisFrame(string actionPath) =>
        (FindByName(actionPath).Flags & InputActionStateFlags.ReleasedThisFrame) != 0;
    public static float ReadFloat(string actionPath) => FindByName(actionPath).ValueX;
    public static Vector2 ReadVector2(string actionPath)
    {
        var state = FindByName(actionPath);
        return new Vector2(state.ValueX, state.ValueY);
    }

    public static bool IsPressed(in InputActionReference reference) =>
        (FindByReference(reference).Flags & InputActionStateFlags.Pressed) != 0;
    public static bool WasPressedThisFrame(in InputActionReference reference) =>
        (FindByReference(reference).Flags & InputActionStateFlags.PressedThisFrame) != 0;
    public static bool WasReleasedThisFrame(in InputActionReference reference) =>
        (FindByReference(reference).Flags & InputActionStateFlags.ReleasedThisFrame) != 0;
    public static float ReadFloat(in InputActionReference reference) =>
        FindByReference(reference).ValueX;
    public static Vector2 ReadVector2(in InputActionReference reference)
    {
        var state = FindByReference(reference);
        return new Vector2(state.ValueX, state.ValueY);
    }

    internal static ulong StableIdentifierHash(string value)
    {
        const ulong offset = 14695981039346656037UL;
        const ulong prime = 1099511628211UL;
        ulong hash = offset;
        for (int index = 0; index < value.Length; ++index)
        {
            uint scalar = value[index];
            if (char.IsHighSurrogate((char)scalar) && index + 1 < value.Length &&
                char.IsLowSurrogate(value[index + 1]))
            {
                scalar = (uint)char.ConvertToUtf32(value[index], value[++index]);
            }
            if (scalar <= 0x7F) HashByte((byte)scalar);
            else if (scalar <= 0x7FF)
            {
                HashByte((byte)(0xC0 | (scalar >> 6)));
                HashByte((byte)(0x80 | (scalar & 0x3F)));
            }
            else if (scalar <= 0xFFFF)
            {
                HashByte((byte)(0xE0 | (scalar >> 12)));
                HashByte((byte)(0x80 | ((scalar >> 6) & 0x3F)));
                HashByte((byte)(0x80 | (scalar & 0x3F)));
            }
            else
            {
                HashByte((byte)(0xF0 | (scalar >> 18)));
                HashByte((byte)(0x80 | ((scalar >> 12) & 0x3F)));
                HashByte((byte)(0x80 | ((scalar >> 6) & 0x3F)));
                HashByte((byte)(0x80 | (scalar & 0x3F)));
            }
        }
        return hash == 0 ? 1 : hash;

        void HashByte(byte data)
        {
            hash ^= data;
            hash *= prime;
        }
    }

    [Obsolete("Use Input Action queries such as ReadVector2(\"Gameplay/Move\").")]
    public static bool GameViewFocused =>
        ScriptRuntimeApi.Current.Input.GameViewFocused;
    [Obsolete("Use Input.ReadVector2(\"Gameplay/Move\").")]
    public static Vector2 MoveAxis => ScriptRuntimeApi.Current.Input.MoveAxis;
    public static ulong Sequence => ScriptRuntimeApi.Current.Input.Sequence;
    public static ulong InputGeneration => ScriptRuntimeApi.Current.Input.InputGeneration;
    public static ulong ActionAssetGeneration =>
        ScriptRuntimeApi.Current.Input.ActionAssetGeneration;
}
