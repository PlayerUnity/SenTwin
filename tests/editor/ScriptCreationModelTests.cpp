#include "editor/ScriptCreationModel.h"
#include <iostream>
int main() {
    using namespace sentwin::editor;
    int failures = 0;
    for (const auto* name : {"Rotate", "Player2", "_Movement", "MyScript"})
        if (!script_creation_name_error(name).empty()) ++failures;
    for (const auto* name : {"", "2Player", "Player.cs", "../Player", "a b", "class", "using", "CON", "com1", "LPT9"})
        if (script_creation_name_error(name).empty()) ++failures;
    const auto source = script_creation_source("Rotate", "script.stable-id");
    if (source.find("public sealed class Rotate : SenTwinBehaviour") == std::string::npos ||
        source.find("[ScriptTypeId(\"script.stable-id\")]") == std::string::npos ||
        source.find("NewScript") != std::string::npos ||
        source.find("override void Start()") == std::string::npos ||
        source.find("override void Update()") == std::string::npos) ++failures;
    if (failures) std::cerr << failures << " script creation checks failed\n";
    return failures ? 1 : 0;
}
