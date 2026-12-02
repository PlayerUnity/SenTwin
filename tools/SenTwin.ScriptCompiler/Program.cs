using System.Text.Json;
using System.Text.Json.Serialization;

namespace SenTwin.ScriptCompiler;

internal static class Program
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = true,
        Converters = { new JsonStringEnumConverter() },
    };

    private static async Task<int> Main(string[] args)
    {
        using var cancellation = new CancellationTokenSource();
        Console.CancelKeyPress += (_, eventArgs) =>
        {
            eventArgs.Cancel = true;
            cancellation.Cancel();
        };

        ScriptCompilationRequest? request = null;
        ScriptCompilationResult result;
        try
        {
            if (args.Length != 1 ||
                (args[0] != "-" && !Path.IsPathFullyQualified(args[0])))
            {
                result = ScriptCompilationResult.Failure(
                    ScriptCompilationStatus.InvalidRequest, null,
                    "Usage: SenTwin.ScriptCompiler <absolute-request.json|->");
            }
            else
            {
                await using var input = args[0] == "-"
                    ? Console.OpenStandardInput()
                    : new FileStream(args[0], FileMode.Open, FileAccess.Read,
                        FileShare.Read, 64 * 1024,
                        FileOptions.Asynchronous | FileOptions.SequentialScan);
                request = await JsonSerializer.DeserializeAsync<ScriptCompilationRequest>(
                    input, JsonOptions, cancellation.Token).ConfigureAwait(false);
                result = request is null
                    ? ScriptCompilationResult.Failure(
                        ScriptCompilationStatus.InvalidRequest, null,
                        "The Script compilation request is empty.")
                    : await new ScriptCompiler().CompileAsync(
                        request, cancellation.Token).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException)
        {
            result = ScriptCompilationResult.Failure(
                ScriptCompilationStatus.Cancelled, request,
                "C# Script compilation was cancelled.");
        }
        catch (Exception exception)
        {
            result = ScriptCompilationResult.Failure(
                ScriptCompilationStatus.InvalidRequest, request,
                exception.Message);
        }

        await JsonSerializer.SerializeAsync(Console.OpenStandardOutput(),
            result, JsonOptions).ConfigureAwait(false);
        Console.Out.WriteLine();
        return result.Success ? 0 : result.Status ==
            ScriptCompilationStatus.Cancelled ? 130 : 1;
    }
}
