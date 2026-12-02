#include "../../src/core/ProjectCreationService.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::string utf8_string(std::u8string_view value) {
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwinProjectCreation测试");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto template_root = root / "EditorRuntime/Templates";
    std::filesystem::create_directories(
        template_root / "Empty/ProjectSettings");
    std::filesystem::create_directories(
        template_root / "Empty/Assets/Scripts");
    std::ofstream(template_root / "Empty/Assets/Scripts/.gitkeep");
    std::ofstream(template_root / "Empty/ProjectSettings/Defaults.json")
        << "{\"format_version\":1}";
    sentwin::core::EditorRuntimeContext editor_context;
    editor_context.template_root = template_root;

    sentwin::core::ProjectCreationRequest normal_request;
    normal_request.parent_directory = root;
    normal_request.project_name = "Factory";
    const auto normal_preview =
        sentwin::core::ProjectCreationService::validate_request(
            normal_request, editor_context);
    require(normal_preview.success &&
                normal_preview.context.project_root == root / "Factory" &&
                normal_preview.context.project_file ==
                    root / "Factory/Factory.project",
            "Project creation preview did not calculate final paths");
    const auto normal =
        sentwin::core::ProjectCreationService::create(
            normal_request, editor_context);
    require(normal.success, normal.message.c_str());
    require(std::filesystem::is_regular_file(
                root / "Factory/Factory.project"),
            "Standard Project file was not created");
    require(std::filesystem::is_regular_file(
                root / "Factory/ProjectSettings/Defaults.json"),
            "Empty Template content was not copied");
    require(std::filesystem::is_directory(
                root / "Factory/Assets/Scripts"),
            "Empty Template did not create Assets/Scripts");
    for (const char* directory :
         {"Assets", "Library", "Logs", "Temp", "ProjectSettings"})
        require(std::filesystem::is_directory(root / "Factory" / directory),
                "Standard Project directory was not created");
    require(sentwin::core::valid_project_uuid(normal.descriptor.project_uuid),
            "Automatically generated Project UUID is invalid");
    require(normal.stage == sentwin::core::ProjectCreationStage::Completed,
            "Successful Project was not published completely");
    for (const auto& entry : std::filesystem::directory_iterator(root))
        require(entry.path().filename().string().find(".sentwin-create-") ==
                    std::string::npos,
                "Successful creation left a temporary directory");

    const auto generated_uuid = normal.descriptor.project_uuid;
    sentwin::core::ProjectDescriptor reloaded;
    std::string load_error;
    require(sentwin::core::ProjectDescriptorSerializer::load(
                normal.context.project_file, reloaded, &load_error),
            "Created UTF-8 Project descriptor cannot be reloaded");
    require(reloaded.project_uuid == generated_uuid,
            "Generated Project UUID was not persisted stably");

    sentwin::core::ProjectCreationRequest unicode_request;
    unicode_request.parent_directory = root;
    unicode_request.project_name =
        utf8_string(u8"数字孪生项目");
    const auto unicode =
        sentwin::core::ProjectCreationService::create(
            unicode_request, editor_context);
    require(unicode.success, "Unicode Project name must be supported");
    require(std::filesystem::exists(unicode.context.project_file),
            "Unicode Project file was not created");

    const auto duplicate =
        sentwin::core::ProjectCreationService::create(
            normal_request, editor_context);
    require(!duplicate.success && duplicate.error ==
                sentwin::core::ProjectCreationError::DestinationNotEmpty,
            "Non-empty Project destination must not be overwritten");
    require(std::filesystem::is_regular_file(
                root / "Factory/Factory.project"),
            "Existing user Project was modified after duplicate creation");

    sentwin::core::ProjectCreationRequest invalid_request;
    invalid_request.parent_directory = root;
    invalid_request.project_name = "Plant<>:*? .";
    const auto sanitized =
        sentwin::core::ProjectCreationService::create(
            invalid_request, editor_context);
    require(sanitized.success &&
                sanitized.sanitized_project_name == "Plant_____",
            "Invalid filename characters were not sanitized");

    sentwin::core::ProjectCreationRequest reserved_request;
    reserved_request.parent_directory = root;
    reserved_request.project_name = "CON";
    const auto reserved_preview =
        sentwin::core::ProjectCreationService::validate_request(
            reserved_request, editor_context);
    require(reserved_preview.success &&
                reserved_preview.sanitized_project_name == "CON_",
            "Reserved Project name preview did not reuse Service rules");
    const auto reserved =
        sentwin::core::ProjectCreationService::create(
            reserved_request, editor_context);
    require(reserved.success && reserved.sanitized_project_name == "CON_",
            "Windows reserved Project name was not sanitized");

    sentwin::core::ProjectCreationRequest trailing_request;
    trailing_request.parent_directory = root;
    trailing_request.project_name = "Trailing. ";
    const auto trailing_preview =
        sentwin::core::ProjectCreationService::validate_request(
            trailing_request, editor_context);
    require(trailing_preview.success &&
                trailing_preview.sanitized_project_name == "Trailing",
            "Trailing space and dot preview did not reuse Service rules");

    const std::string first_uuid =
        sentwin::core::ProjectCreationService::generate_project_uuid();
    const std::string second_uuid =
        sentwin::core::ProjectCreationService::generate_project_uuid();
    require(sentwin::core::valid_project_uuid(first_uuid) &&
                sentwin::core::valid_project_uuid(second_uuid) &&
                first_uuid != second_uuid,
            "Automatic UUID generation is invalid or not unique");

    sentwin::core::ProjectCreationRequest template_failure_request;
    template_failure_request.parent_directory = root;
    template_failure_request.project_name = "MissingTemplate";
    sentwin::core::EditorRuntimeContext missing_template_context;
    missing_template_context.template_root = root / "MissingTemplates";
    const auto template_failure =
        sentwin::core::ProjectCreationService::create(
            template_failure_request, missing_template_context);
    require(!template_failure.success &&
                template_failure.error ==
                    sentwin::core::ProjectCreationError::TemplateCopyFailed &&
                template_failure.stage ==
                    sentwin::core::ProjectCreationStage::CopyTemplate,
            "Template copy failure classification is invalid");
    require(!std::filesystem::exists(root / "MissingTemplate"),
            "Template failure left a published Project");

    const auto blocking_template = root / "BlockingTemplates/Empty";
    std::filesystem::create_directories(
        blocking_template / "WriteFailure.project");
    sentwin::core::ProjectCreationRequest write_failure_request;
    write_failure_request.parent_directory = root;
    write_failure_request.project_name = "WriteFailure";
    sentwin::core::EditorRuntimeContext blocking_context;
    blocking_context.template_root = root / "BlockingTemplates";
    const auto write_failure =
        sentwin::core::ProjectCreationService::create(
            write_failure_request, blocking_context);
    require(!write_failure.success &&
                write_failure.error ==
                    sentwin::core::ProjectCreationError::ProjectFileWriteFailed &&
                write_failure.stage ==
                    sentwin::core::ProjectCreationStage::WriteDescriptor,
            "Mid-transaction write failure classification is invalid");
    require(!std::filesystem::exists(root / "WriteFailure"),
            "Write failure left a published Project");
    for (const auto& entry : std::filesystem::directory_iterator(root))
        require(entry.path().filename().string().find(
                    ".WriteFailure.sentwin-create-") == std::string::npos,
                "Write failure left a temporary Project directory");

    const auto damaged_template =
        root / "DamagedTemplates/Empty/ProjectSettings";
    std::filesystem::create_directories(damaged_template);
    std::ofstream(damaged_template / "Broken.json") << "{broken";
    sentwin::core::EditorRuntimeContext damaged_context;
    damaged_context.template_root = root / "DamagedTemplates";
    sentwin::core::ProjectCreationRequest damaged_request;
    damaged_request.parent_directory = root;
    damaged_request.project_name = "DamagedTemplate";
    const auto damaged = sentwin::core::ProjectCreationService::create(
        damaged_request, damaged_context);
    require(!damaged.success && damaged.error ==
                sentwin::core::ProjectCreationError::TemplateCopyFailed,
            "Damaged Template must return TemplateCopyFailed");

    std::filesystem::remove_all(root);
    std::cout << "ProjectCreationService tests passed\n";
    return 0;
}
