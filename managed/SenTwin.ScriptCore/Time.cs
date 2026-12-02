namespace SenTwin.ScriptCore;

public static class Time
{
    public static float DeltaTime => ScriptRuntimeApi.Current.Time.DeltaTime;
    public static float FixedDeltaTime =>
        ScriptRuntimeApi.Current.Time.FixedDeltaTime;
    public static double ElapsedTime => ScriptRuntimeApi.Current.Time.ElapsedTime;
    public static ulong Tick => ScriptRuntimeApi.Current.Time.Tick;
}
