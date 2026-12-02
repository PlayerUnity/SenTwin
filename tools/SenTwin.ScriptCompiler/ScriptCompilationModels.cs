using System.Text.Json.Serialization;

namespace SenTwin.ScriptCompiler;

public sealed record ScriptSourceInput(
    string AssetUuid,
    string Path);

public sealed record ScriptCompilationRequest(
    string ProjectUuid,
    string ProjectRoot,
    IReadOnlyList<ScriptSourceInput> Sources,
    string ScriptCoreAssemblyPath,
    string OutputDirectory,
    ulong RequestGeneration,
    string BuildConfiguration = "Debug",
    string PreviousManifestPath = "");

[JsonConverter(typeof(JsonStringEnumConverter<ScriptCompilationStatus>))]
public enum ScriptCompilationStatus
{
    Success,
    InvalidRequest,
    CompilationFailed,
    Cancelled,
    Busy,
    StaleGeneration,
    PublishFailed,
    InternalError,
}

public sealed record ScriptCompilationDiagnostic(
    string AssetUuid,
    string Path,
    int Line,
    int Column,
    string ErrorCode,
    string Message,
    string Severity);

public sealed record ScriptCompilationResult(
    ScriptCompilationStatus Status,
    string ProjectUuid,
    ulong RequestGeneration,
    string AssemblyPath,
    string PdbPath,
    string ManifestPath,
    string StagingDirectory,
    IReadOnlyList<ScriptCompilationDiagnostic> Diagnostics,
    string Message)
{
    public bool Success => Status == ScriptCompilationStatus.Success;

    public static ScriptCompilationResult Failure(
        ScriptCompilationStatus status,
        ScriptCompilationRequest? request,
        string message,
        IReadOnlyList<ScriptCompilationDiagnostic>? diagnostics = null,
        string stagingDirectory = "") => new(
            status,
            request?.ProjectUuid ?? string.Empty,
            request?.RequestGeneration ?? 0,
            string.Empty,
            string.Empty,
            string.Empty,
            stagingDirectory,
            diagnostics ?? [],
            message);
}

public sealed record ScriptManifestSource(
    string AssetUuid,
    string Path,
    string Sha256);

public sealed record ScriptManifestProperty(
    string PropertyId,
    string Name,
    string DisplayName,
    string Type,
    object? DefaultValue,
    IReadOnlyList<string> FormerlySerializedAs,
    string Tooltip,
    bool IsPublic);

public sealed record ScriptManifestRetainedProperty(
    string PropertyId,
    string Name,
    string Type,
    object? DefaultValue,
    string Reason,
    string Warning);

public sealed record ScriptManifestType(
    string TypeId,
    string TypeName,
    IReadOnlyList<string> SourceAssetUuids,
    IReadOnlyList<ScriptManifestProperty> Properties,
    IReadOnlyList<ScriptManifestRetainedProperty> RetainedProperties,
    IReadOnlyList<string> Warnings);

public sealed record ScriptManifest(
    int FormatVersion,
    string ProjectUuid,
    ulong Generation,
    string BuildConfiguration,
    string AssemblyName,
    string AssemblySha256,
    IReadOnlyList<ScriptManifestSource> Sources,
    IReadOnlyList<ScriptManifestType> Types,
    uint ScriptApiVersion = 0,
    string ScriptCoreSha256 = "",
    string PdbSha256 = "");
