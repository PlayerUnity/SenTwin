using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace SenTwin.ScriptCompiler;

internal sealed record ScriptManifestBuildResult(
    IReadOnlyList<ScriptManifestType> Types,
    IReadOnlyList<ScriptCompilationDiagnostic> Diagnostics);

internal static class ScriptManifestBuilder
{
    private const string ScriptTypeId = "SenTwin.ScriptCore.ScriptTypeIdAttribute";
    private const string SerializeField = "SenTwin.ScriptCore.SerializeFieldAttribute";
    private const string HideInInspector = "SenTwin.ScriptCore.HideInInspectorAttribute";
    private const string FormerlySerializedAs = "SenTwin.ScriptCore.FormerlySerializedAsAttribute";
    private const string PropertyId = "SenTwin.ScriptCore.ScriptPropertyIdAttribute";
    private const string InspectorName = "SenTwin.ScriptCore.InspectorNameAttribute";
    private const string InspectorTooltip = "SenTwin.ScriptCore.InspectorTooltipAttribute";

    private static readonly Dictionary<string, string> AllowedTypes = new(StringComparer.Ordinal)
    {
        ["System.Boolean"] = "bool",
        ["System.Int32"] = "int",
        ["System.Single"] = "float",
        ["System.String"] = "string",
        ["SenTwin.ScriptCore.Vector2"] = "Vector2",
        ["SenTwin.ScriptCore.Vector3"] = "Vector3",
        ["SenTwin.ScriptCore.Quaternion"] = "Quaternion",
        ["SenTwin.ScriptCore.Color"] = "Color",
        ["SenTwin.ScriptCore.GameObjectId"] = "GameObjectId",
        ["SenTwin.ScriptCore.AssetUuid"] = "AssetUuid",
    };

    internal static ScriptManifestBuildResult Build(
        ScriptCompilationRequest request,
        CSharpCompilation compilation,
        IReadOnlyDictionary<SyntaxTree, (string AssetUuid, string Path)> sources,
        string previousManifestPath)
    {
        var diagnostics = new List<ScriptCompilationDiagnostic>();
        var types = new List<ScriptManifestType>();
        var typeIds = new Dictionary<string, INamedTypeSymbol>(StringComparer.Ordinal);
        var previous = ReadPrevious(previousManifestPath);

        VisitNamespace(compilation.Assembly.GlobalNamespace, type =>
        {
            if (type.IsAbstract || !InheritsFromSenTwinBehaviour(type)) return;
            var typeId = AttributeString(type, ScriptTypeId);
            if (string.IsNullOrWhiteSpace(typeId)) return;
            if (typeIds.TryGetValue(typeId, out var duplicate))
            {
                diagnostics.Add(Diagnostic(type, sources, "NXSC1001",
                    $"Script TypeId '{typeId}' is used by both '{duplicate.ToDisplayString()}' and '{type.ToDisplayString()}'."));
                return;
            }
            typeIds.Add(typeId, type);

            var properties = new List<ScriptManifestProperty>();
            var propertyIds = new Dictionary<string, IFieldSymbol>(StringComparer.Ordinal);
            foreach (var field in type.GetMembers().OfType<IFieldSymbol>()
                         .OrderBy(field => field.Name, StringComparer.Ordinal))
            {
                if (field.IsImplicitlyDeclared || HasAttribute(field, HideInInspector))
                    continue;
                var explicitlySerialized = HasAttribute(field, SerializeField);
                var visible = field.DeclaredAccessibility == Accessibility.Public ||
                    explicitlySerialized;
                if (!visible) continue;
                if (field.IsStatic || field.IsConst || field.IsReadOnly)
                {
                    if (explicitlySerialized)
                        diagnostics.Add(Diagnostic(field, sources, "NXSC1002",
                            $"Field '{field.Name}' cannot use [SerializeField] because static, const, and readonly fields are not serializable."));
                    continue;
                }
                var qualifiedType = field.Type.ToDisplayString();
                if (field.Type.TypeKind == TypeKind.Delegate ||
                    !TrySerializedType(field.Type, out var serializedType))
                {
                    diagnostics.Add(Diagnostic(field, sources, "NXSC1003",
                        $"Field '{field.Name}' has unsupported serialized type '{qualifiedType}'."));
                    continue;
                }

                var formerNames = field.GetAttributes()
                    .Where(attribute => AttributeName(attribute) == FormerlySerializedAs)
                    .Select(attribute => attribute.ConstructorArguments.FirstOrDefault().Value as string)
                    .Where(value => !string.IsNullOrWhiteSpace(value))
                    .Cast<string>()
                    .Distinct(StringComparer.Ordinal)
                    .ToArray();
                var propertyId = AttributeString(field, PropertyId);
                propertyId = string.IsNullOrWhiteSpace(propertyId)
                    ? StablePropertyId(typeId, formerNames.FirstOrDefault() ?? field.Name)
                    : propertyId;
                if (propertyIds.TryGetValue(propertyId, out var duplicateField))
                {
                    diagnostics.Add(Diagnostic(field, sources, "NXSC1004",
                        $"Fields '{duplicateField.Name}' and '{field.Name}' use the same PropertyId '{propertyId}'."));
                    continue;
                }
                propertyIds.Add(propertyId, field);

                if (!TryDefaultValue(field, compilation, serializedType,
                        out var defaultValue, out var defaultError))
                {
                    diagnostics.Add(Diagnostic(field, sources, "NXSC1005",
                        $"Field '{field.Name}' has an unsupported default value: {defaultError}"));
                    continue;
                }
                properties.Add(new ScriptManifestProperty(
                    propertyId,
                    field.Name,
                    AttributeString(field, InspectorName) ?? field.Name,
                    serializedType,
                    defaultValue,
                    formerNames,
                    AttributeString(field, InspectorTooltip) ?? string.Empty,
                    field.DeclaredAccessibility == Accessibility.Public));
            }

            var warnings = new List<string>();
            var retained = new List<ScriptManifestRetainedProperty>();
            if (previous.TryGetValue(typeId, out var previousProperties))
            {
                var currentById = properties.ToDictionary(property => property.PropertyId,
                    StringComparer.Ordinal);
                foreach (var old in previousProperties)
                {
                    if (currentById.TryGetValue(old.PropertyId, out var current))
                    {
                        if (current.Type == old.Type) continue;
                        var warning = $"Property '{current.Name}' changed type from '{old.Type}' to '{current.Type}'; previous serialized data is retained and requires manual migration.";
                        warnings.Add(warning);
                        retained.Add(old.ToRetained("TypeChanged", warning));
                        diagnostics.Add(Diagnostic(type, sources, "NXSC2001",
                            warning, "Warning"));
                        continue;
                    }
                    if (properties.Any(property =>
                            property.FormerlySerializedAs.Contains(old.Name,
                                StringComparer.Ordinal)))
                        continue;
                    var deletedWarning = $"Property '{old.Name}' was removed; previous serialized data is retained as an orphaned value.";
                    warnings.Add(deletedWarning);
                    retained.Add(old.ToRetained("Deleted", deletedWarning));
                    diagnostics.Add(Diagnostic(type, sources, "NXSC2002",
                        deletedWarning, "Warning"));
                }
            }

            var sourceUuids = type.DeclaringSyntaxReferences
                .Select(reference => sources.TryGetValue(reference.SyntaxTree,
                    out var source) ? source.AssetUuid : string.Empty)
                .Where(value => value.Length > 0)
                .Distinct(StringComparer.Ordinal)
                .OrderBy(value => value, StringComparer.Ordinal)
                .ToArray();
            types.Add(new ScriptManifestType(typeId,
                type.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat),
                sourceUuids,
                properties.OrderBy(property => property.PropertyId,
                    StringComparer.Ordinal).ToArray(),
                retained.OrderBy(property => property.PropertyId,
                    StringComparer.Ordinal).ToArray(),
                warnings));
        });
        types.Sort((left, right) => StringComparer.Ordinal.Compare(
            left.TypeId, right.TypeId));
        return new ScriptManifestBuildResult(types, diagnostics);
    }

    private static bool TryDefaultValue(
        IFieldSymbol field,
        CSharpCompilation compilation,
        string serializedType,
        out object? value,
        out string error)
    {
        value = TypeDefault(serializedType);
        error = string.Empty;
        var declarator = field.DeclaringSyntaxReferences.FirstOrDefault()
            ?.GetSyntax() as VariableDeclaratorSyntax;
        var expression = declarator?.Initializer?.Value;
        if (expression is null) return true;
        var model = compilation.GetSemanticModel(expression.SyntaxTree);
        var constant = model.GetConstantValue(expression);
        if (constant.HasValue)
        {
            value = constant.Value;
            return true;
        }
        if (expression is DefaultExpressionSyntax ||
            expression.IsKind(Microsoft.CodeAnalysis.CSharp.SyntaxKind.DefaultLiteralExpression))
            return true;
        var symbol = model.GetSymbolInfo(expression).Symbol;
        if (symbol is IPropertySymbol property && property.IsStatic &&
            TryKnownStaticDefault(property.ContainingType.ToDisplayString(),
                property.Name, out value))
            return true;
        if (expression is BaseObjectCreationExpressionSyntax creation)
        {
            var values = new List<object?>();
            foreach (var argument in creation.ArgumentList?.Arguments ?? default)
            {
                var argumentConstant = model.GetConstantValue(argument.Expression);
                if (!argumentConstant.HasValue)
                {
                    error = "constructor arguments must be constants";
                    return false;
                }
                values.Add(argumentConstant.Value);
            }
            return TryConstructDefault(serializedType, values, out value, out error);
        }
        error = "use a constant, default, or a supported ScriptCore value constructor";
        return false;
    }

    private static object? TypeDefault(string type) => type switch
    {
        "bool" => false,
        "int" => 0,
        "float" => 0.0f,
        "string" => null,
        "Vector2" => new Dictionary<string, object?> { ["x"] = 0.0f, ["y"] = 0.0f },
        "Vector3" => new Dictionary<string, object?> { ["x"] = 0.0f, ["y"] = 0.0f, ["z"] = 0.0f },
        "Quaternion" => new Dictionary<string, object?> { ["x"] = 0.0f, ["y"] = 0.0f, ["z"] = 0.0f, ["w"] = 0.0f },
        "Color" => new Dictionary<string, object?> { ["r"] = 0.0f, ["g"] = 0.0f, ["b"] = 0.0f, ["a"] = 0.0f },
        "GameObjectId" or "AssetUuid" => new Dictionary<string, object?> { ["value"] = null },
        _ => null,
    };

    private static bool TryKnownStaticDefault(
        string type, string name, out object? value)
    {
        value = null;
        if (type == "SenTwin.ScriptCore.Vector2" && name is "Zero" or "One")
        {
            var v = name == "One" ? 1.0f : 0.0f;
            value = new Dictionary<string, object?> { ["x"] = v, ["y"] = v };
            return true;
        }
        if (type == "SenTwin.ScriptCore.Vector3" &&
            name is "Zero" or "One" or "Up" or "Right" or "Forward")
        {
            var xyz = name switch
            {
                "One" => (1.0f, 1.0f, 1.0f), "Up" => (0.0f, 1.0f, 0.0f),
                "Right" => (1.0f, 0.0f, 0.0f), "Forward" => (0.0f, 0.0f, 1.0f),
                _ => (0.0f, 0.0f, 0.0f),
            };
            value = new Dictionary<string, object?> { ["x"] = xyz.Item1,
                ["y"] = xyz.Item2, ["z"] = xyz.Item3 };
            return true;
        }
        if (type == "SenTwin.ScriptCore.Quaternion" && name == "Identity")
        {
            value = new Dictionary<string, object?> { ["x"] = 0.0f,
                ["y"] = 0.0f, ["z"] = 0.0f, ["w"] = 1.0f };
            return true;
        }
        if (type == "SenTwin.ScriptCore.Color" &&
            name is "Clear" or "Black" or "White" or "Red" or "Green" or "Blue")
        {
            var rgba = name switch
            {
                "White" => (1f, 1f, 1f, 1f), "Red" => (1f, 0f, 0f, 1f),
                "Green" => (0f, 1f, 0f, 1f), "Blue" => (0f, 0f, 1f, 1f),
                "Clear" => (0f, 0f, 0f, 0f), _ => (0f, 0f, 0f, 1f),
            };
            value = new Dictionary<string, object?> { ["r"] = rgba.Item1,
                ["g"] = rgba.Item2, ["b"] = rgba.Item3, ["a"] = rgba.Item4 };
            return true;
        }
        return false;
    }

    private static bool TryConstructDefault(
        string type, IReadOnlyList<object?> values, out object? value,
        out string error)
    {
        value = null;
        error = string.Empty;
        try
        {
            float F(int index, float fallback = 0.0f) => index < values.Count
                ? Convert.ToSingle(values[index], System.Globalization.CultureInfo.InvariantCulture)
                : fallback;
            string? S(int index) => index < values.Count ? values[index] as string : null;
            value = type switch
            {
                "Vector2" when values.Count == 2 => new Dictionary<string, object?>
                    { ["x"] = F(0), ["y"] = F(1) },
                "Vector3" when values.Count == 3 => new Dictionary<string, object?>
                    { ["x"] = F(0), ["y"] = F(1), ["z"] = F(2) },
                "Quaternion" when values.Count == 4 => new Dictionary<string, object?>
                    { ["x"] = F(0), ["y"] = F(1), ["z"] = F(2), ["w"] = F(3) },
                "Color" when values.Count is 3 or 4 => new Dictionary<string, object?>
                    { ["r"] = F(0), ["g"] = F(1), ["b"] = F(2), ["a"] = F(3, 1.0f) },
                "GameObjectId" when values.Count == 1 => new Dictionary<string, object?>
                    { ["value"] = S(0) },
                "AssetUuid" when values.Count == 1 => new Dictionary<string, object?>
                    { ["value"] = S(0) },
                _ => null,
            };
            if (value is not null) return true;
        }
        catch (Exception exception) when (exception is FormatException or InvalidCastException or OverflowException)
        {
            error = exception.Message;
            return false;
        }
        error = $"constructor shape is not valid for {type}";
        return false;
    }

    private static Dictionary<string, IReadOnlyList<PreviousProperty>> ReadPrevious(
        string path)
    {
        var result = new Dictionary<string, IReadOnlyList<PreviousProperty>>(StringComparer.Ordinal);
        if (!File.Exists(path)) return result;
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(path));
            if (!document.RootElement.TryGetProperty("types", out var types)) return result;
            foreach (var type in types.EnumerateArray())
            {
                var typeId = type.GetProperty("typeId").GetString();
                if (string.IsNullOrWhiteSpace(typeId) ||
                    !type.TryGetProperty("properties", out var properties)) continue;
                var values = new List<PreviousProperty>();
                foreach (var property in properties.EnumerateArray())
                {
                    var name = property.GetProperty("name").GetString() ?? string.Empty;
                    var propertyId = property.TryGetProperty("propertyId", out var id)
                        ? id.GetString() : null;
                    var propertyType = property.GetProperty("type").GetString() ?? string.Empty;
                    object? defaultValue = property.TryGetProperty("defaultValue", out var defaultJson)
                        ? defaultJson.Clone() : null;
                    values.Add(new PreviousProperty(
                        propertyId ?? StablePropertyId(typeId, name), name,
                        propertyType, defaultValue));
                }
                if (type.TryGetProperty("retainedProperties", out var retained))
                {
                    foreach (var property in retained.EnumerateArray())
                    {
                        var name = property.GetProperty("name").GetString() ?? string.Empty;
                        var propertyId = property.GetProperty("propertyId").GetString() ??
                            StablePropertyId(typeId, name);
                        var propertyType = property.GetProperty("type").GetString() ?? string.Empty;
                        object? defaultValue = property.TryGetProperty("defaultValue", out var defaultJson)
                            ? defaultJson.Clone() : null;
                        if (!values.Any(value => value.PropertyId == propertyId &&
                                value.Type == propertyType))
                            values.Add(new PreviousProperty(
                                propertyId, name, propertyType, defaultValue));
                    }
                }
                result[typeId] = values;
            }
        }
        catch (JsonException) { }
        catch (IOException) { }
        return result;
    }

    private static string StablePropertyId(string typeId, string identity)
    {
        var bytes = SHA256.HashData(Encoding.UTF8.GetBytes(typeId + "\0" + identity));
        return "prop_" + Convert.ToHexString(bytes.AsSpan(0, 16)).ToLowerInvariant();
    }

    private static string? AttributeString(ISymbol symbol, string name) =>
        symbol.GetAttributes().FirstOrDefault(attribute => AttributeName(attribute) == name)
            ?.ConstructorArguments.FirstOrDefault().Value as string;
    private static bool HasAttribute(ISymbol symbol, string name) =>
        symbol.GetAttributes().Any(attribute => AttributeName(attribute) == name);
    private static string? AttributeName(AttributeData attribute) =>
        attribute.AttributeClass?.ToDisplayString();

    private static bool TrySerializedType(ITypeSymbol type, out string value)
    {
        value = type.SpecialType switch
        {
            SpecialType.System_Boolean => "bool",
            SpecialType.System_Int32 => "int",
            SpecialType.System_Single => "float",
            SpecialType.System_String => "string",
            _ => string.Empty,
        };
        return value.Length != 0 || AllowedTypes.TryGetValue(
            type.ToDisplayString(), out value!);
    }

    private static ScriptCompilationDiagnostic Diagnostic(
        ISymbol symbol,
        IReadOnlyDictionary<SyntaxTree, (string AssetUuid, string Path)> sources,
        string code,
        string message,
        string severity = "Error")
    {
        var location = symbol.Locations.FirstOrDefault(value => value.IsInSource);
        var span = location?.GetLineSpan().StartLinePosition ?? default;
        var tree = location?.SourceTree;
        sources.TryGetValue(tree!, out var source);
        return new ScriptCompilationDiagnostic(source.AssetUuid ?? string.Empty,
            source.Path ?? tree?.FilePath ?? string.Empty,
            location is null ? 0 : span.Line + 1,
            location is null ? 0 : span.Character + 1,
            code, message, severity);
    }

    private static void VisitNamespace(
        INamespaceSymbol value, Action<INamedTypeSymbol> visit)
    {
        foreach (var type in value.GetTypeMembers()) VisitType(type, visit);
        foreach (var child in value.GetNamespaceMembers()) VisitNamespace(child, visit);
    }
    private static void VisitType(INamedTypeSymbol type, Action<INamedTypeSymbol> visit)
    {
        visit(type);
        foreach (var nested in type.GetTypeMembers()) VisitType(nested, visit);
    }
    private static bool InheritsFromSenTwinBehaviour(INamedTypeSymbol type)
    {
        for (var current = type.BaseType; current is not null; current = current.BaseType)
            if (current.ToDisplayString() is "SenTwin.ScriptCore.SenTwinBehaviour" or
                "SenTwin.ScriptCore.ScriptBehavior") return true;
        return false;
    }

    private sealed record PreviousProperty(
        string PropertyId, string Name, string Type, object? DefaultValue)
    {
        internal ScriptManifestRetainedProperty ToRetained(
            string reason, string warning) => new(
            PropertyId, Name, Type, DefaultValue, reason, warning);
    }
}
