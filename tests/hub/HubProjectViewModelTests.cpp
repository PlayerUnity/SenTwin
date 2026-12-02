#include "../../src/hub/HubProjectViewModel.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

} // namespace

int main() {
    using sentwin::core::RecentProjectEntry;
    using sentwin::hub::HubProjectValidationState;
    using sentwin::hub::HubProjectViewModelBuilder;

    const auto root = std::filesystem::temp_directory_path() /
        L"SenTwin Hub Project Card \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto valid_file = root / L"\u6709\u6548\u9879\u76ee/Factory.project";
    const auto missing_file = root / "Missing/Missing.project";
    touch(valid_file);

    const std::string chinese_name =
        "\xE6\x95\xB0\xE5\xAD\x97\xE5\xAD\xAA\xE7\x94\x9F";
    std::vector<RecentProjectEntry> entries{
        {chinese_name, "uuid-valid", valid_file, 300, "0.1.0", false},
        {"Missing", "uuid-missing", missing_file, 200, "0.1.0", true},
        {"Duplicate UUID", "uuid-valid", root / "Other.project",
            100, "0.1.0", false},
        {"Duplicate Path", "uuid-other", valid_file,
            50, "0.1.0", false},
    };

    const auto cards = HubProjectViewModelBuilder::build(entries);
    assert(cards.size() == 2);
    assert(cards[0].project_name == chinese_name);
    assert(cards[0].path_available);
    assert(cards[0].validation_state ==
        HubProjectValidationState::PendingValidation);
    assert(cards[0].project_file.is_absolute());
    assert(cards[0].thumbnail_path ==
        valid_file.parent_path() / "ProjectSettings/ProjectThumbnail.png");
    assert(cards[0].error_message.empty());

    assert(!cards[1].path_available);
    assert(cards[1].validation_state ==
        HubProjectValidationState::PathMissing);
    assert(!cards[1].error_message.empty());

    std::filesystem::remove_all(root);
    std::cout << "HubProjectViewModel tests passed\n";
    return 0;
}
