#include "../../src/hub/HubErrorPresenter.h"

#include <iostream>
#include <stdexcept>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    using namespace sentwin::hub;
    HubErrorPresenter presenter(2);
    presenter.set_log_file("C:/SenTwin/Hub.log");

    sentwin::core::ProjectLoadResult load;
    load.error = sentwin::core::ProjectLoadError::ProjectFileMissing;
    load.message = "Project file is missing";
    load.related_path = "C:/Projects/Missing.project";
    presenter.present(load);
    presenter.present(load);
    require(presenter.errors().size() == 1 &&
            presenter.errors()[0].repeat_count == 2,
        "Duplicate errors were not merged");
    require(presenter.errors()[0].message == "Project file is missing" &&
            presenter.errors()[0].details.find("ProjectFileMissing") !=
                std::string::npos,
        "Project load error was not presented correctly");

    sentwin::core::ProjectCreationResult creation;
    creation.error = sentwin::core::ProjectCreationError::InvalidProjectName;
    creation.message = "Project name is invalid";
    presenter.present(creation);
    EditorLaunchResult launch;
    launch.error = EditorLaunchError::InvalidEditorExecutable;
    launch.message = "Editor is missing";
    presenter.present(launch);
    require(presenter.errors().size() == 2,
        "Error retention limit was not enforced");
    require(presenter.errors().back().log_file == "C:/SenTwin/Hub.log",
        "Hub log path was not attached to the error");
    const auto id = presenter.errors().back().error_id;
    require(presenter.dismiss(id) && presenter.errors().size() == 1,
        "Error dismissal failed");

    std::cout << "HubErrorPresenter tests passed\n";
    return 0;
}
