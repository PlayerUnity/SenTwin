using System.Security.Cryptography;
using System.Text.Json;
using SenTwin.ScriptCompiler;
using SenTwin.ScriptCore;

namespace SenTwin.ScriptTests;

internal static class ScriptCompilerManagedTests
{
    public static async Task RunAsync()
    {
        var root = Path.Combine(Path.GetTempPath(),
            "sentwin-script-compiler-tests-" + Guid.NewGuid().ToString("N"));
        var projectRoot = Path.Combine(root, "中文项目");
        var assets = Path.Combine(projectRoot, "Assets");
        var scripts = Path.Combine(assets, "脚本");
        var output = Path.Combine(projectRoot, "Library", "ScriptAssemblies");
        Directory.CreateDirectory(scripts);
        try
        {
            var playerPath = Path.Combine(scripts, "玩家行为.cs");
            var helperPath = Path.Combine(scripts, "辅助.cs");
            var ignoredPath = Path.Combine(assets, "NotRegistered.cs");
            await File.WriteAllTextAsync(playerPath, """
                using SenTwin.ScriptCore;
                namespace Game.Scripts;
                [ScriptTypeId("game.player")]
                public sealed class PlayerBehavior : SenTwinBehaviour
                {
                    public int Speed { get; set; }
                    public string DisplayName = "玩家";
                }
                """);
            await File.WriteAllTextAsync(helperPath, """
                namespace Game.Scripts;
                public static class ScriptHelper
                {
                    public static int DefaultSpeed => 7;
                }
                """);
            await File.WriteAllTextAsync(ignoredPath,
                "this file is intentionally invalid and must not be scanned");

            var sources = new[]
            {
                new ScriptSourceInput("asset-player", playerPath),
                new ScriptSourceInput("asset-helper", helperPath),
            };
            var compiler = new ScriptCompiler.ScriptCompiler();
            var firstRequest = Request(projectRoot, output, sources, 1);
            var tempBuildRoot = Path.Combine(projectRoot, "Temp", "ScriptBuild");
            Directory.CreateDirectory(tempBuildRoot);
            await using (var generationLock = new FileStream(
                Path.Combine(tempBuildRoot, ".1.lock"), FileMode.OpenOrCreate,
                FileAccess.ReadWrite, FileShare.None))
            {
                var busy = await compiler.CompileAsync(firstRequest);
                Require(busy.Status == ScriptCompilationStatus.Busy,
                    "Concurrent compiler process did not receive Busy.");
            }
            var originalWorkingDirectory = Environment.CurrentDirectory;
            var unrelatedWorkingDirectory = Path.Combine(root, "unrelated-cwd");
            Directory.CreateDirectory(unrelatedWorkingDirectory);
            Environment.CurrentDirectory = unrelatedWorkingDirectory;
            ScriptCompilationResult first;
            try
            {
                first = await compiler.CompileAsync(firstRequest);
            }
            finally
            {
                Environment.CurrentDirectory = originalWorkingDirectory;
            }

            Require(first.Success, "Roslyn Script compilation failed: " +
                string.Join(Environment.NewLine,
                    first.Diagnostics.Select(diagnostic => diagnostic.Message)));
            Require(File.Exists(first.AssemblyPath) && File.Exists(first.PdbPath) &&
                File.Exists(first.ManifestPath),
                "Successful Script compilation did not publish all three outputs.");
            Require(first.StagingDirectory == Path.Combine(projectRoot,
                    "Temp", "ScriptBuild", "1"),
                "Script output was not staged under Temp/ScriptBuild/<Generation>.");
            var pdbHeader = new byte[4];
            await using (var pdb = File.OpenRead(first.PdbPath))
                Require(await pdb.ReadAsync(pdbHeader) == 4 &&
                    System.Text.Encoding.ASCII.GetString(pdbHeader) == "BSJB",
                    "ProjectScripts.pdb is not a Portable PDB.");

            using (var manifestDocument = JsonDocument.Parse(
                await File.ReadAllTextAsync(first.ManifestPath)))
            {
                var manifest = manifestDocument.RootElement;
                Require(manifest.GetProperty("generation").GetUInt64() == 1,
                    "ScriptManifest generation is incorrect.");
                Require(manifest.GetProperty("sources").GetArrayLength() == 2,
                    "ScriptManifest did not record the exact source list.");
                var type = manifest.GetProperty("types").EnumerateArray().Single();
                Require(type.GetProperty("typeId").GetString() == "game.player",
                    "ScriptManifest did not record Script TypeId.");
                Require(type.GetProperty("properties").EnumerateArray()
                    .Any(property => property.GetProperty("name").GetString() == "DisplayName") &&
                    !type.GetProperty("properties").EnumerateArray()
                        .Any(property => property.GetProperty("name").GetString() == "Speed"),
                    "ScriptManifest did not record serialized Script properties.");
                Require(manifest.GetProperty("assemblySha256").GetString()?.Length == 64,
                    "ScriptManifest assembly hash is missing.");
                Require(manifest.GetProperty("scriptApiVersion").GetUInt32() == ScriptApi.Version &&
                        manifest.GetProperty("scriptCoreSha256").GetString()?.Length == 64 &&
                        manifest.GetProperty("pdbSha256").GetString()?.Length == 64,
                    "Player publication API/Core/PDB provenance is missing.");
                Require(manifest.GetProperty("sources").EnumerateArray().All(source =>
                        source.GetProperty("sha256").GetString()?.Length == 64),
                    "ScriptManifest source hashes are missing.");
            }

            var firstAssemblyHash = await FileHashAsync(first.AssemblyPath);
            var second = await compiler.CompileAsync(
                Request(projectRoot, output, sources, 2));
            Require(second.Success, "Multi-file deterministic rebuild failed.");
            Require(await FileHashAsync(second.AssemblyPath) == firstAssemblyHash,
                "Deterministic compilation produced a different assembly hash.");
            var lastGoodAssembly = await File.ReadAllBytesAsync(second.AssemblyPath);
            var lastGoodPdb = await File.ReadAllBytesAsync(second.PdbPath);
            var lastGoodManifest = await File.ReadAllBytesAsync(second.ManifestPath);

            await File.WriteAllTextAsync(playerPath, """
                using SenTwin.ScriptCore;
                [ScriptTypeId("game.broken")]
                public sealed class Broken : ScriptBehavior { public void Oops( }
                """);
            var broken = await compiler.CompileAsync(
                Request(projectRoot, output, sources, 3));
            Require(broken.Status == ScriptCompilationStatus.CompilationFailed,
                "Syntax error did not return CompilationFailed.");
            var syntaxError = broken.Diagnostics.FirstOrDefault(diagnostic =>
                diagnostic.Severity == "Error");
            Require(syntaxError is not null &&
                syntaxError.AssetUuid == "asset-player" &&
                syntaxError.Path == playerPath && syntaxError.Line > 0 &&
                syntaxError.Column > 0 && syntaxError.ErrorCode.StartsWith("CS") &&
                syntaxError.Message.Length > 0,
                "Syntax diagnostic did not contain Asset UUID/path/line/column/code/message.");
            await RequirePublishedBytesUnchanged(
                output, lastGoodAssembly, lastGoodPdb, lastGoodManifest,
                "Syntax failure replaced the last good output.");

            using (var cancelled = new CancellationTokenSource())
            {
                cancelled.Cancel();
                var cancellationResult = await compiler.CompileAsync(
                    Request(projectRoot, output, sources, 4), cancelled.Token);
                Require(cancellationResult.Status == ScriptCompilationStatus.Cancelled,
                    "Cancelled Script compilation did not return Cancelled.");
            }
            await RequirePublishedBytesUnchanged(
                output, lastGoodAssembly, lastGoodPdb, lastGoodManifest,
                "Cancellation replaced the last good output.");

            await File.WriteAllTextAsync(playerPath, """
                using SenTwin.ScriptCore;
                [ScriptTypeId("game.player")]
                public sealed class PlayerBehavior : ScriptBehavior
                {
                    public int Speed { get; set; }
                }
                """);
            var stale = await compiler.CompileAsync(
                Request(projectRoot, output, sources, 1));
            Require(stale.Status == ScriptCompilationStatus.StaleGeneration,
                "An older generation was allowed to replace published output.");
            await RequirePublishedBytesUnchanged(
                output, lastGoodAssembly, lastGoodPdb, lastGoodManifest,
                "Stale generation replaced the last good output.");

            Require(!Directory.EnumerateDirectories(
                    Path.GetDirectoryName(output)!, ".ScriptAssemblies.incoming.*")
                .Any(), "Atomic publication left an incoming directory behind.");

            await RunManifestMetadataTests(root);
        }
        finally
        {
            TryDelete(root);
        }
    }

    private static async Task RunManifestMetadataTests(string root)
    {
        var projectRoot = Path.Combine(root, "metadata-project");
        var assets = Path.Combine(projectRoot, "Assets");
        var output = Path.Combine(projectRoot, "Library", "ScriptAssemblies");
        Directory.CreateDirectory(assets);
        var sourcePath = Path.Combine(assets, "Metadata.cs");
        var sources = new[] { new ScriptSourceInput("asset-metadata", sourcePath) };
        var compiler = new ScriptCompiler.ScriptCompiler();

        await File.WriteAllTextAsync(sourcePath, """
            using SenTwin.ScriptCore;
            [ScriptTypeId("game.metadata")]
            public sealed class MetadataBehaviour : SenTwinBehaviour
            {
                public bool Enabled = true;
                public int Count = 7;
                public float Speed = 2.5f;
                public string Title = "玩家";
                public Vector2 Offset = new(1.0f, 2.0f);
                public Vector3 Direction = Vector3.Forward;
                public Quaternion Rotation = Quaternion.Identity;
                public Color Tint = new(0.1f, 0.2f, 0.3f, 0.4f);
                public GameObjectId Target = new("player-root");
                public AssetUuid Material = new("asset-material");
                [SerializeField, InspectorName("秘密速度"), InspectorTooltip("private serialized field")]
                private float SecretSpeed = 4.0f;
                [HideInInspector] public int Hidden = 9;
                public static int StaticValue = 1;
                public const int ConstantValue = 2;
                public readonly int ReadonlyValue = 3;
                public int IgnoredProperty { get; set; }
                private int PrivateIgnored = 5;
            }
            """);
        var initial = await compiler.CompileAsync(
            Request(projectRoot, output, sources, 1));
        Require(initial.Success, "Initial metadata compilation failed: " +
            string.Join("; ", initial.Diagnostics.Select(value => value.Message)));
        using var initialDocument = JsonDocument.Parse(
            await File.ReadAllTextAsync(initial.ManifestPath));
        var initialType = initialDocument.RootElement.GetProperty("types")
            .EnumerateArray().Single();
        var initialProperties = initialType.GetProperty("properties")
            .EnumerateArray().ToDictionary(
                property => property.GetProperty("name").GetString()!);
        Require(initialDocument.RootElement.GetProperty("formatVersion").GetInt32() == 2 &&
                initialProperties.Count == 11 &&
                initialProperties.ContainsKey("SecretSpeed") &&
                !initialProperties.ContainsKey("Hidden") &&
                !initialProperties.ContainsKey("StaticValue") &&
                !initialProperties.ContainsKey("ConstantValue") &&
                !initialProperties.ContainsKey("ReadonlyValue") &&
                !initialProperties.ContainsKey("IgnoredProperty") &&
                !initialProperties.ContainsKey("PrivateIgnored"),
            "Manifest field visibility/filtering rules are incorrect.");
        Require(initialProperties["SecretSpeed"].GetProperty("displayName").GetString() ==
                    "秘密速度" &&
                initialProperties["SecretSpeed"].GetProperty("tooltip").GetString() ==
                    "private serialized field" &&
                initialProperties["Speed"].GetProperty("defaultValue").GetSingle() == 2.5f &&
                initialProperties["Direction"].GetProperty("defaultValue")
                    .GetProperty("z").GetSingle() == 1.0f &&
                initialProperties["Tint"].GetProperty("defaultValue")
                    .GetProperty("a").GetSingle() == 0.4f &&
                initialProperties.Values.All(property =>
                    property.GetProperty("propertyId").GetString()?.StartsWith(
                        "prop_", StringComparison.Ordinal) == true),
            "Manifest default values, stable PropertyId, or display metadata are incorrect.");
        var speedPropertyId = initialProperties["Speed"]
            .GetProperty("propertyId").GetString();

        await File.WriteAllTextAsync(sourcePath, """
            using SenTwin.ScriptCore;
            [ScriptTypeId("game.metadata")]
            public sealed class MetadataBehaviour : SenTwinBehaviour
            {
                [FormerlySerializedAs("Speed")]
                public float MoveSpeed = 3.5f;
            }
            """);
        var renamed = await compiler.CompileAsync(
            Request(projectRoot, output, sources, 2));
        Require(renamed.Success, "Renamed field compilation failed.");
        using var renamedDocument = JsonDocument.Parse(
            await File.ReadAllTextAsync(renamed.ManifestPath));
        var renamedType = renamedDocument.RootElement.GetProperty("types")
            .EnumerateArray().Single();
        var renamedProperty = renamedType.GetProperty("properties")
            .EnumerateArray().Single();
        Require(renamedProperty.GetProperty("propertyId").GetString() == speedPropertyId &&
                renamedProperty.GetProperty("formerlySerializedAs")
                    .EnumerateArray().Single().GetString() == "Speed" &&
                renamedType.GetProperty("retainedProperties").GetArrayLength() == 10,
            "[FormerlySerializedAs] did not preserve PropertyId or deleted data.");

        await File.WriteAllTextAsync(sourcePath, """
            using SenTwin.ScriptCore;
            [ScriptTypeId("game.metadata")]
            public sealed class MetadataBehaviour : SenTwinBehaviour
            {
                [FormerlySerializedAs("Speed")]
                public string MoveSpeed = "unsafe type change";
            }
            """);
        var changedType = await compiler.CompileAsync(
            Request(projectRoot, output, sources, 3));
        Require(changedType.Success && changedType.Diagnostics.Any(diagnostic =>
                    diagnostic.ErrorCode == "NXSC2001" &&
                    diagnostic.Severity == "Warning"),
            "Unsafe type change did not produce a structured warning.");
        using var changedDocument = JsonDocument.Parse(
            await File.ReadAllTextAsync(changedType.ManifestPath));
        var changedManifestType = changedDocument.RootElement.GetProperty("types")
            .EnumerateArray().Single();
        Require(changedManifestType.GetProperty("retainedProperties")
                .EnumerateArray().Any(property =>
                    property.GetProperty("propertyId").GetString() == speedPropertyId &&
                    property.GetProperty("type").GetString() == "float" &&
                    property.GetProperty("reason").GetString() == "TypeChanged") &&
                changedManifestType.GetProperty("warnings").GetArrayLength() > 0,
            "Type change did not retain the previous property metadata.");

        await File.WriteAllTextAsync(sourcePath, """
            using SenTwin.ScriptCore;
            [ScriptTypeId("game.metadata")]
            public sealed class MetadataBehaviour : SenTwinBehaviour { }
            """);
        var deleted = await compiler.CompileAsync(
            Request(projectRoot, output, sources, 4));
        Require(deleted.Success && deleted.Diagnostics.Any(diagnostic =>
                    diagnostic.ErrorCode == "NXSC2002"),
            "Deleted field did not produce a retained-data warning.");
        var lastGoodManifest = await File.ReadAllBytesAsync(deleted.ManifestPath);

        await File.WriteAllTextAsync(sourcePath, """
            using SenTwin.ScriptCore;
            [ScriptTypeId("duplicate")]
            public sealed class First : SenTwinBehaviour
            {
                public object InvalidObject = new();
                [SerializeField] private readonly int InvalidReadonly = 1;
                public System.Action InvalidDelegate = () => { };
            }
            [ScriptTypeId("duplicate")]
            public sealed class Second : SenTwinBehaviour { }
            """);
        var invalid = await compiler.CompileAsync(
            Request(projectRoot, output, sources, 5));
        Require(invalid.Status == ScriptCompilationStatus.CompilationFailed &&
                invalid.Diagnostics.Any(value => value.ErrorCode == "NXSC1001") &&
                invalid.Diagnostics.Any(value => value.ErrorCode == "NXSC1002") &&
                invalid.Diagnostics.Count(value => value.ErrorCode == "NXSC1003") == 2 &&
                (await File.ReadAllBytesAsync(
                    Path.Combine(output, "ScriptManifest.json")))
                    .SequenceEqual(lastGoodManifest),
            "Duplicate types or illegal fields did not fail safely with structured diagnostics.");
    }

    private static ScriptCompilationRequest Request(
        string projectRoot,
        string output,
        IReadOnlyList<ScriptSourceInput> sources,
        ulong generation) => new(
            "project-script-tests",
            projectRoot,
            sources,
            typeof(SenTwinBehaviour).Assembly.Location,
            output,
            generation,
            "Debug");

    private static async Task<string> FileHashAsync(string path) =>
        Convert.ToHexString(SHA256.HashData(await File.ReadAllBytesAsync(path)))
            .ToLowerInvariant();

    private static async Task RequirePublishedBytesUnchanged(
        string output,
        byte[] assembly,
        byte[] pdb,
        byte[] manifest,
        string message)
    {
        Require((await File.ReadAllBytesAsync(
                    Path.Combine(output, "ProjectScripts.dll"))).SequenceEqual(assembly) &&
                (await File.ReadAllBytesAsync(
                    Path.Combine(output, "ProjectScripts.pdb"))).SequenceEqual(pdb) &&
                (await File.ReadAllBytesAsync(
                    Path.Combine(output, "ScriptManifest.json"))).SequenceEqual(manifest),
            message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void TryDelete(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
