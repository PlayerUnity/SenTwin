using System.Collections.Immutable;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace SenTwin.ScriptCompiler;

public sealed class ScriptCompiler
{
    private const string AssemblyFileName = "ProjectScripts.dll";
    private const string PdbFileName = "ProjectScripts.pdb";
    private const string ManifestFileName = "ScriptManifest.json";
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = true,
    };

    private static readonly HashSet<string> AllowedFrameworkAssemblies =
        new(StringComparer.OrdinalIgnoreCase)
        {
            "System.Private.CoreLib.dll",
            "System.Runtime.dll",
            "netstandard.dll",
            "System.Collections.dll",
            "System.Collections.Concurrent.dll",
            "System.Console.dll",
            "System.Linq.dll",
            "System.Memory.dll",
            "System.Numerics.Vectors.dll",
            "System.Net.WebSockets.dll",
            "System.Net.WebSockets.Client.dll",
            "System.Private.Uri.dll",
            "System.Text.Json.dll",
            "System.ObjectModel.dll",
            "System.Runtime.InteropServices.dll",
            "System.Threading.dll",
            "System.Threading.Tasks.dll",
            "System.ComponentModel.Primitives.dll",
            "System.ComponentModel.TypeConverter.dll",
        };

    public async Task<ScriptCompilationResult> CompileAsync(
        ScriptCompilationRequest request,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(request);
        string stagingDirectory = string.Empty;
        FileStream? generationLock = null;
        try
        {
            cancellationToken.ThrowIfCancellationRequested();
            var validation = ValidateAndNormalize(request);
            if (validation.Error is not null)
            {
                return ScriptCompilationResult.Failure(
                    ScriptCompilationStatus.InvalidRequest, request, validation.Error);
            }

            var normalized = validation.Request!;
            var tempBuildRoot = Path.Combine(
                normalized.ProjectRoot, "Temp", "ScriptBuild");
            stagingDirectory = Path.Combine(
                tempBuildRoot,
                normalized.RequestGeneration.ToString(
                    System.Globalization.CultureInfo.InvariantCulture));
            Directory.CreateDirectory(tempBuildRoot);
            var generationLockPath = Path.Combine(tempBuildRoot,
                $".{normalized.RequestGeneration}.lock");
            try
            {
                generationLock = new FileStream(generationLockPath,
                    FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            }
            catch (IOException)
            {
                return ScriptCompilationResult.Failure(
                    ScriptCompilationStatus.Busy, normalized,
                    "The requested Script build generation is already running.",
                    stagingDirectory: stagingDirectory);
            }

            ResetStagingDirectory(stagingDirectory, tempBuildRoot);
            cancellationToken.ThrowIfCancellationRequested();

            var sourceDocuments = await ReadSourcesAsync(
                normalized, cancellationToken).ConfigureAwait(false);
            var scriptCoreHash = await Sha256FileAsync(
                normalized.ScriptCoreAssemblyPath, cancellationToken).ConfigureAwait(false);
            var references = CreateMetadataReferences(
                normalized.ScriptCoreAssemblyPath);
            var compilation = CreateCompilation(
                normalized, sourceDocuments, references);

            var assemblyPath = Path.Combine(stagingDirectory, AssemblyFileName);
            var pdbPath = Path.Combine(stagingDirectory, PdbFileName);
            EmitResult emitResult;
            await using (var assembly = new FileStream(assemblyPath,
                FileMode.CreateNew, FileAccess.Write, FileShare.None,
                128 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
            await using (var pdb = new FileStream(pdbPath,
                FileMode.CreateNew, FileAccess.Write, FileShare.None,
                64 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                emitResult = compilation.Emit(
                    peStream: assembly,
                    pdbStream: pdb,
                    options: new EmitOptions(
                        debugInformationFormat: DebugInformationFormat.PortablePdb,
                        pdbFilePath: PdbFileName),
                    cancellationToken: cancellationToken);
            }

            var diagnostics = BuildDiagnostics(
                emitResult.Diagnostics, sourceDocuments);
            if (!emitResult.Success)
            {
                DeleteOutputFileIfPresent(assemblyPath);
                DeleteOutputFileIfPresent(pdbPath);
                return ScriptCompilationResult.Failure(
                    ScriptCompilationStatus.CompilationFailed, normalized,
                    "C# Script compilation failed.", diagnostics,
                    stagingDirectory);
            }

            cancellationToken.ThrowIfCancellationRequested();
            var assemblyHash = await Sha256FileAsync(
                assemblyPath, cancellationToken).ConfigureAwait(false);
            if (scriptCoreHash != await Sha256FileAsync(
                    normalized.ScriptCoreAssemblyPath, cancellationToken).ConfigureAwait(false))
                throw new IOException("SenTwin.ScriptCore changed during compilation; retry with the current runtime.");
            var pdbHash = await Sha256FileAsync(pdbPath, cancellationToken).ConfigureAwait(false);
            var manifestBuild = BuildManifest(
                normalized, sourceDocuments, compilation, assemblyHash, scriptCoreHash, pdbHash);
            diagnostics = diagnostics.Concat(manifestBuild.Diagnostics).ToArray();
            if (manifestBuild.Diagnostics.Any(diagnostic =>
                    diagnostic.Severity == "Error"))
            {
                DeleteOutputFileIfPresent(assemblyPath);
                DeleteOutputFileIfPresent(pdbPath);
                return ScriptCompilationResult.Failure(
                    ScriptCompilationStatus.CompilationFailed, normalized,
                    "C# Script metadata validation failed.", diagnostics,
                    stagingDirectory);
            }
            var manifestPath = Path.Combine(stagingDirectory, ManifestFileName);
            await WriteJsonAsync(manifestPath, manifestBuild.Manifest, cancellationToken)
                .ConfigureAwait(false);

            var publication = AtomicScriptPublisher.Publish(
                stagingDirectory,
                normalized.OutputDirectory,
                tempBuildRoot,
                normalized.RequestGeneration,
                cancellationToken);
            if (publication.Status != ScriptCompilationStatus.Success)
            {
                return ScriptCompilationResult.Failure(
                    publication.Status, normalized, publication.Message,
                    diagnostics, stagingDirectory);
            }

            return new ScriptCompilationResult(
                ScriptCompilationStatus.Success,
                normalized.ProjectUuid,
                normalized.RequestGeneration,
                Path.Combine(normalized.OutputDirectory, AssemblyFileName),
                Path.Combine(normalized.OutputDirectory, PdbFileName),
                Path.Combine(normalized.OutputDirectory, ManifestFileName),
                stagingDirectory,
                diagnostics,
                "C# Scripts compiled and published successfully.");
        }
        catch (OperationCanceledException)
        {
            CleanupCancelledStaging(stagingDirectory);
            return ScriptCompilationResult.Failure(
                ScriptCompilationStatus.Cancelled, request,
                "C# Script compilation was cancelled.",
                stagingDirectory: stagingDirectory);
        }
        catch (Exception exception)
        {
            return ScriptCompilationResult.Failure(
                ScriptCompilationStatus.InternalError, request,
                exception.Message, stagingDirectory: stagingDirectory);
        }
        finally
        {
            generationLock?.Dispose();
        }
    }

    private static (ScriptCompilationRequest? Request, string? Error)
        ValidateAndNormalize(ScriptCompilationRequest request)
    {
        if (string.IsNullOrWhiteSpace(request.ProjectUuid))
            return (null, "ProjectUuid cannot be empty.");
        if (request.RequestGeneration == 0)
            return (null, "RequestGeneration must be greater than zero.");
        if (!string.Equals(request.BuildConfiguration, "Debug",
                StringComparison.OrdinalIgnoreCase) &&
            !string.Equals(request.BuildConfiguration, "Release",
                StringComparison.OrdinalIgnoreCase))
            return (null, "BuildConfiguration must be Debug or Release.");
        if (request.Sources is null)
            return (null, "Sources cannot be null.");

        var projectRoot = Path.GetFullPath(request.ProjectRoot);
        if (!Directory.Exists(projectRoot))
            return (null, "ProjectRoot does not exist.");
        var assetsRoot = Path.Combine(projectRoot, "Assets");
        var scriptCore = Path.GetFullPath(request.ScriptCoreAssemblyPath);
        if (!File.Exists(scriptCore) ||
            !string.Equals(Path.GetFileName(scriptCore), "SenTwin.ScriptCore.dll",
                StringComparison.OrdinalIgnoreCase))
            return (null, "SenTwin.ScriptCore.dll was not found at the supplied path.");
        var output = Path.GetFullPath(request.OutputDirectory);
        var expectedOutput = Path.Combine(
            projectRoot, "Library", "ScriptAssemblies");
        // Editor generations are immutable: a compiler must never overwrite a
        // DLL that is still loaded by an existing Play Session.
        var generationRoot = Path.Combine(expectedOutput, "Generations");
        var generationDirectory = Path.GetDirectoryName(output);
        var generationName = Path.GetFileName(output);
        if (!string.IsNullOrEmpty(request.PreviousManifestPath) &&
            (!IsInside(expectedOutput, Path.GetFullPath(request.PreviousManifestPath)) ||
             !string.Equals(Path.GetFileName(request.PreviousManifestPath), ManifestFileName, StringComparison.Ordinal)))
            return (null, "PreviousManifestPath must be a project ScriptAssemblies manifest.");
        var isolatedGeneration = PathComparer.Equals(generationDirectory, generationRoot) &&
            generationName.StartsWith(request.RequestGeneration.ToString() + "-", StringComparison.Ordinal);
        if (!PathComparer.Equals(output, expectedOutput) && !isolatedGeneration)
            return (null,
                "OutputDirectory must be Library/ScriptAssemblies or its explicit isolated generation directory.");
        for (var ancestor = Directory.GetParent(output); ancestor is not null &&
             !PathComparer.Equals(ancestor.FullName, projectRoot); ancestor = ancestor.Parent)
            if (ancestor.Exists && (ancestor.Attributes & FileAttributes.ReparsePoint) != 0)
                return (null, "Script output cannot pass through a filesystem link.");

        var assetUuids = new HashSet<string>(StringComparer.Ordinal);
        var paths = new HashSet<string>(PathComparer);
        var sources = new List<ScriptSourceInput>(request.Sources.Count);
        foreach (var source in request.Sources)
        {
            if (source is null || string.IsNullOrWhiteSpace(source.AssetUuid))
                return (null, "Every Script source must have an Asset UUID.");
            if (!assetUuids.Add(source.AssetUuid))
                return (null, $"Duplicate Script Asset UUID '{source.AssetUuid}'.");
            var path = Path.IsPathFullyQualified(source.Path)
                ? Path.GetFullPath(source.Path)
                : Path.GetFullPath(source.Path, projectRoot);
            if (!IsInside(assetsRoot, path) ||
                !string.Equals(Path.GetExtension(path), ".cs",
                    StringComparison.OrdinalIgnoreCase))
                return (null, $"Script source '{source.Path}' must be a .cs file inside Assets.");
            if (!File.Exists(path))
                return (null, $"Script source '{path}' does not exist.");
            if (!paths.Add(path))
                return (null, $"Duplicate Script source path '{path}'.");
            sources.Add(new ScriptSourceInput(source.AssetUuid, path));
        }

        sources.Sort((left, right) =>
            StringComparer.Ordinal.Compare(ToVirtualPath(projectRoot, left.Path),
                ToVirtualPath(projectRoot, right.Path)));
        return (request with
        {
            ProjectRoot = projectRoot,
            Sources = sources,
            ScriptCoreAssemblyPath = scriptCore,
            OutputDirectory = output,
            BuildConfiguration = string.Equals(request.BuildConfiguration,
                "Release", StringComparison.OrdinalIgnoreCase) ? "Release" : "Debug",
        }, null);
    }

    private static async Task<IReadOnlyList<SourceDocument>> ReadSourcesAsync(
        ScriptCompilationRequest request, CancellationToken cancellationToken)
    {
        var result = new List<SourceDocument>(request.Sources.Count);
        foreach (var source in request.Sources)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var bytes = await File.ReadAllBytesAsync(source.Path, cancellationToken)
                .ConfigureAwait(false);
            var text = DecodeSource(bytes);
            var virtualPath = ToVirtualPath(request.ProjectRoot, source.Path);
            var tree = CSharpSyntaxTree.ParseText(
                SourceText.From(text, Encoding.UTF8),
                new CSharpParseOptions(LanguageVersion.LatestMajor,
                    DocumentationMode.Parse, SourceCodeKind.Regular),
                virtualPath,
                cancellationToken);
            result.Add(new SourceDocument(source, virtualPath,
                Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(), tree));
        }
        return result;
    }

    private static string DecodeSource(byte[] bytes)
    {
        using var stream = new MemoryStream(bytes, writable: false);
        using var reader = new StreamReader(stream, new UTF8Encoding(false, true),
            detectEncodingFromByteOrderMarks: true, leaveOpen: false);
        return reader.ReadToEnd();
    }

    private static CSharpCompilation CreateCompilation(
        ScriptCompilationRequest request,
        IReadOnlyList<SourceDocument> sources,
        IReadOnlyList<MetadataReference> references)
    {
        var release = request.BuildConfiguration == "Release";
        return CSharpCompilation.Create(
            "ProjectScripts",
            sources.Select(source => source.SyntaxTree),
            references,
            new CSharpCompilationOptions(
                OutputKind.DynamicallyLinkedLibrary,
                optimizationLevel: release
                    ? OptimizationLevel.Release : OptimizationLevel.Debug,
                deterministic: true,
                concurrentBuild: true,
                nullableContextOptions: NullableContextOptions.Enable,
                platform: Platform.AnyCpu,
                warningLevel: 4,
                assemblyIdentityComparer: DesktopAssemblyIdentityComparer.Default));
    }

    private static IReadOnlyList<MetadataReference> CreateMetadataReferences(
        string scriptCoreAssemblyPath)
    {
        var trusted = (AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") as string)
            ?.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)
            ?? throw new InvalidOperationException(
                "The .NET trusted platform assembly list is unavailable.");
        var selected = trusted
            .Where(path => AllowedFrameworkAssemblies.Contains(Path.GetFileName(path)))
            .OrderBy(path => Path.GetFileName(path), StringComparer.OrdinalIgnoreCase)
            .Select(path => MetadataReference.CreateFromFile(path))
            .Cast<MetadataReference>()
            .ToList();
        selected.Add(MetadataReference.CreateFromFile(scriptCoreAssemblyPath));
        return selected;
    }

    private static IReadOnlyList<ScriptCompilationDiagnostic> BuildDiagnostics(
        ImmutableArray<Diagnostic> diagnostics,
        IReadOnlyList<SourceDocument> sources)
    {
        var byVirtualPath = sources.ToDictionary(
            source => source.VirtualPath, PathComparer);
        return diagnostics
            .Where(diagnostic => diagnostic.Severity is
                DiagnosticSeverity.Error or DiagnosticSeverity.Warning)
            .OrderBy(diagnostic => diagnostic.Location.SourceTree?.FilePath,
                StringComparer.Ordinal)
            .ThenBy(diagnostic => diagnostic.Location.SourceSpan.Start)
            .Select(diagnostic =>
            {
                var virtualPath = diagnostic.Location.SourceTree?.FilePath ?? string.Empty;
                byVirtualPath.TryGetValue(virtualPath, out var source);
                var span = diagnostic.Location.IsInSource
                    ? diagnostic.Location.GetLineSpan().StartLinePosition
                    : default;
                return new ScriptCompilationDiagnostic(
                    source?.Input.AssetUuid ?? string.Empty,
                    source?.Input.Path ?? virtualPath,
                    diagnostic.Location.IsInSource ? span.Line + 1 : 0,
                    diagnostic.Location.IsInSource ? span.Character + 1 : 0,
                    diagnostic.Id,
                    diagnostic.GetMessage(System.Globalization.CultureInfo.InvariantCulture),
                    diagnostic.Severity.ToString());
            })
            .ToArray();
    }

    private static (ScriptManifest Manifest,
        IReadOnlyList<ScriptCompilationDiagnostic> Diagnostics) BuildManifest(
        ScriptCompilationRequest request,
        IReadOnlyList<SourceDocument> sources,
        CSharpCompilation compilation,
        string assemblyHash, string scriptCoreHash, string pdbHash)
    {
        var sourceByTree = sources.ToDictionary(source => source.SyntaxTree,
            source => (source.Input.AssetUuid, source.Input.Path));
        var metadata = ScriptManifestBuilder.Build(request, compilation,
            sourceByTree, string.IsNullOrEmpty(request.PreviousManifestPath)
                ? Path.Combine(request.OutputDirectory, ManifestFileName) : request.PreviousManifestPath);
        var manifest = new ScriptManifest(
            2,
            request.ProjectUuid,
            request.RequestGeneration,
            request.BuildConfiguration,
            "ProjectScripts",
            assemblyHash,
            sources.Select(source => new ScriptManifestSource(
                source.Input.AssetUuid,
                source.VirtualPath.TrimStart('/'),
                source.Sha256)).ToArray(),
            metadata.Types,
            compilation.GetTypeByMetadataName("SenTwin.ScriptCore.ScriptApi")?
                .GetMembers("Version").OfType<IFieldSymbol>().FirstOrDefault()?.ConstantValue is uint apiVersion
                    ? apiVersion : 0,
            scriptCoreHash, pdbHash);
        return (manifest, metadata.Diagnostics);
    }

    private static async Task<string> Sha256FileAsync(
        string path, CancellationToken cancellationToken)
    {
        await using var stream = new FileStream(path, FileMode.Open,
            FileAccess.Read, FileShare.Read, 128 * 1024,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        var hash = await SHA256.HashDataAsync(stream, cancellationToken)
            .ConfigureAwait(false);
        return Convert.ToHexString(hash).ToLowerInvariant();
    }

    private static async Task WriteJsonAsync<T>(
        string path, T value, CancellationToken cancellationToken)
    {
        await using var stream = new FileStream(path, FileMode.CreateNew,
            FileAccess.Write, FileShare.None, 64 * 1024,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        await JsonSerializer.SerializeAsync(stream, value, JsonOptions,
            cancellationToken).ConfigureAwait(false);
        await stream.FlushAsync(cancellationToken).ConfigureAwait(false);
    }

    private static void ResetStagingDirectory(string staging, string tempRoot)
    {
        if (!IsInside(tempRoot, staging))
            throw new InvalidOperationException("Unsafe Script staging path.");
        if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true);
        Directory.CreateDirectory(staging);
    }

    private static void CleanupCancelledStaging(string staging)
    {
        if (staging.Length == 0 || !Directory.Exists(staging)) return;
        try { Directory.Delete(staging, recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private static void DeleteOutputFileIfPresent(string path)
    {
        try { if (File.Exists(path)) File.Delete(path); }
        catch (IOException) { }
    }

    private static string ToVirtualPath(string projectRoot, string path) =>
        "/" + Path.GetRelativePath(projectRoot, path)
            .Replace(Path.DirectorySeparatorChar, '/');

    internal static bool IsInside(string root, string candidate)
    {
        var relative = Path.GetRelativePath(
            Path.GetFullPath(root), Path.GetFullPath(candidate));
        return relative != ".." &&
            !relative.StartsWith(".." + Path.DirectorySeparatorChar,
                StringComparison.Ordinal) &&
            !Path.IsPathFullyQualified(relative);
    }

    private static StringComparer PathComparer =>
        OperatingSystem.IsWindows()
            ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private sealed record SourceDocument(
        ScriptSourceInput Input,
        string VirtualPath,
        string Sha256,
        SyntaxTree SyntaxTree);
}
