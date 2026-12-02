namespace SenTwin.ScriptCore;

public static class Debug
{
    public static void Log(object? message) =>
        Write(ScriptLogLevel.Info, message);
    public static void LogWarning(object? message) =>
        Write(ScriptLogLevel.Warning, message);
    public static void LogError(object? message) =>
        Write(ScriptLogLevel.Error, message);

    private static void Write(ScriptLogLevel level, object? message)
    {
        var scope = ScriptRuntimeApi.Current;
        var result = ScriptRuntimeApi.Bridge.EnqueueConsoleMessage(
            scope.GameObject, level, message?.ToString() ?? "null");
        ScriptRuntimeApi.ThrowIfFailed(result, "Debug.Log");
    }
}
