using System.Text.Json;

namespace SenTwin.ScriptCompiler;

internal static class AtomicScriptPublisher
{
    private static readonly string[] RequiredFiles =
    [
        "ProjectScripts.dll",
        "ProjectScripts.pdb",
        "ScriptManifest.json",
    ];

    internal sealed record PublishResult(
        ScriptCompilationStatus Status,
        string Message);

    public static PublishResult Publish(
        string stagingDirectory,
        string outputDirectory,
        string tempBuildRoot,
        ulong generation,
        CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        foreach (var fileName in RequiredFiles)
            if (!File.Exists(Path.Combine(stagingDirectory, fileName)))
                return new PublishResult(ScriptCompilationStatus.PublishFailed,
                    $"Staged Script output '{fileName}' is missing.");

        var outputParent = Directory.GetParent(outputDirectory)?.FullName
            ?? throw new InvalidOperationException(
                "Script output directory has no parent.");
        Directory.CreateDirectory(outputParent);
        Directory.CreateDirectory(tempBuildRoot);
        var token = $"{Environment.ProcessId}.{Guid.NewGuid():N}";
        var incoming = Path.Combine(outputParent,
            $".{Path.GetFileName(outputDirectory)}.incoming.{token}");
        var backup = Path.Combine(outputParent,
            $".{Path.GetFileName(outputDirectory)}.backup.{token}");
        var publishLockPath = Path.Combine(tempBuildRoot, ".publish.lock");

        try
        {
            Directory.CreateDirectory(incoming);
            foreach (var fileName in RequiredFiles)
            {
                cancellationToken.ThrowIfCancellationRequested();
                File.Copy(Path.Combine(stagingDirectory, fileName),
                    Path.Combine(incoming, fileName), overwrite: false);
            }

            using var publishLock = TryAcquireLock(publishLockPath);
            if (publishLock is null)
                return new PublishResult(ScriptCompilationStatus.Busy,
                    "Another Script compiler process is publishing output.");
            cancellationToken.ThrowIfCancellationRequested();

            var publishedGeneration = ReadPublishedGeneration(outputDirectory);
            if (publishedGeneration > generation)
                return new PublishResult(ScriptCompilationStatus.StaleGeneration,
                    $"Generation {generation} is older than published generation {publishedGeneration}.");

            var movedPrevious = false;
            try
            {
                if (Directory.Exists(outputDirectory))
                {
                    Directory.Move(outputDirectory, backup);
                    movedPrevious = true;
                }
                cancellationToken.ThrowIfCancellationRequested();
                Directory.Move(incoming, outputDirectory);
            }
            catch
            {
                if (movedPrevious && !Directory.Exists(outputDirectory) &&
                    Directory.Exists(backup))
                    Directory.Move(backup, outputDirectory);
                throw;
            }

            TryDeleteDirectory(backup);
            return new PublishResult(ScriptCompilationStatus.Success,
                "Script output published.");
        }
        catch (OperationCanceledException) { throw; }
        catch (Exception exception)
        {
            return new PublishResult(ScriptCompilationStatus.PublishFailed,
                $"Script output publication failed: {exception.Message}");
        }
        finally
        {
            TryDeleteDirectory(incoming);
            if (Directory.Exists(backup) && !Directory.Exists(outputDirectory))
            {
                try { Directory.Move(backup, outputDirectory); }
                catch (IOException) { }
            }
            if (Directory.Exists(backup) && Directory.Exists(outputDirectory))
                TryDeleteDirectory(backup);
        }
    }

    private static FileStream? TryAcquireLock(string path)
    {
        try
        {
            return new FileStream(path, FileMode.OpenOrCreate,
                FileAccess.ReadWrite, FileShare.None);
        }
        catch (IOException) { return null; }
    }

    private static ulong ReadPublishedGeneration(string outputDirectory)
    {
        var manifest = Path.Combine(outputDirectory, "ScriptManifest.json");
        if (!File.Exists(manifest)) return 0;
        using var stream = File.OpenRead(manifest);
        using var document = JsonDocument.Parse(stream);
        return document.RootElement.TryGetProperty("generation", out var value) &&
            value.TryGetUInt64(out var generation) ? generation : 0;
    }

    private static void TryDeleteDirectory(string path)
    {
        if (!Directory.Exists(path)) return;
        try { Directory.Delete(path, recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
