#include "../../src/core/EngineVersionCompatibility.h"

#include <cassert>
#include <iostream>

int main() {
    using namespace sentwin::core;
    assert(current_hub_version() == current_editor_version());
    assert(current_editor_version() == current_engine_version());
    assert(is_valid_semantic_version(current_hub_version()));
    assert(is_valid_semantic_version("1.2.3"));
    assert(!is_valid_semantic_version("1.2"));
    assert(!is_valid_semantic_version("01.2.3"));
    assert(check_engine_version_compatibility("1.2.3", "1.2.3")
        .compatibility == EngineVersionCompatibility::Compatible);
    assert(check_engine_version_compatibility("1.2.4", "1.2.3")
        .compatibility == EngineVersionCompatibility::Warning);
    assert(check_engine_version_compatibility("2.2.3", "1.2.3")
        .compatibility == EngineVersionCompatibility::Incompatible);
    std::cout << "Build version tests passed\n";
    return 0;
}
