#pragma once
#include <string>
#include <string_view>

namespace sentwin::editor {
// Deliberately conservative identifier policy for the first creation dialog.
// Existing C# sources (including Unicode identifiers) remain fully supported.
inline std::string script_creation_name_error(std::string_view name) {
    if (name.empty()) return "Enter a script name.";
    if (name.size() > 120) return "Script name is too long (maximum 120 characters).";
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = name[i];
        if (!(c == '_' || (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') || (i && c >= '0' && c <= '9')))
            return "Use letters, digits and underscores; do not start with a digit.";
    }
    constexpr std::string_view reserved =
        " abstract as base bool break byte case catch char checked class const continue decimal default delegate do double else enum event explicit extern false finally fixed float for foreach goto if implicit in int interface internal is lock long namespace new null object operator out override params private protected public readonly ref return sbyte sealed short sizeof stackalloc static string struct switch this throw true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while __arglist __makeref __reftype __refvalue ";
    if (reserved.find(" " + std::string(name) + " ") != std::string_view::npos)
        return "This name is a reserved C# keyword.";
    std::string upper(name);
    for (auto& c : upper) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        (upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) && upper[3] >= '1' && upper[3] <= '9'))
        return "This name is reserved by Windows.";
    return {};
}
inline std::string script_creation_source(std::string_view name, std::string_view type_id) {
    return "using SenTwin.ScriptCore;\n\n[ScriptTypeId(\"" + std::string(type_id) +
        "\")]\npublic sealed class " + std::string(name) +
        " : SenTwinBehaviour\n{\n    public override void Start()\n    {\n    }\n\n"
        "    public override void Update()\n    {\n    }\n}\n";
}
} // namespace sentwin::editor
