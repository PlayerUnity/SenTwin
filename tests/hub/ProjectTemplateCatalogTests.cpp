#include "../../src/hub/ProjectTemplateCatalog.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void write_descriptor(const std::filesystem::path& directory,
    std::string_view id, unsigned version = 1,
    std::string_view minimum = {}, std::string_view maximum = {}) {
    std::filesystem::create_directories(directory);
    std::ofstream(directory / "Template.json")
        << "{\"TemplateId\":\"" << id
        << "\",\"DisplayName\":\"" << id
        << " Project\",\"Description\":\"Test template\","
        << "\"Icon\":\"\",\"FormatVersion\":" << version;
    if (!minimum.empty())
        std::ofstream(directory / "Template.json", std::ios::app)
            << ",\"MinimumEditorVersion\":\"" << minimum << "\"";
    if (!maximum.empty())
        std::ofstream(directory / "Template.json", std::ios::app)
            << ",\"MaximumEditorVersion\":\"" << maximum << "\"";
    std::ofstream(directory / "Template.json", std::ios::app) << "}";
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinProjectTemplateCatalogTests";
    std::filesystem::remove_all(root);

    write_descriptor(root / "Empty", "Empty");
    std::filesystem::create_directories(root / "Empty/Assets");
    write_descriptor(root / "Future", "Future", 99);
    write_descriptor(root / "Unsafe", "Unsafe");
    std::filesystem::create_directories(root / "Unsafe/Library");
    write_descriptor(root / "FixedUuid", "FixedUuid");
    std::ofstream(root / "FixedUuid/Settings.json")
        << "{\"ProjectUuid\":\"fixed\"}";
    std::filesystem::create_directories(root / "Damaged");
    std::ofstream(root / "Damaged/Template.json") << "{broken";
    write_descriptor(root / "CompatibleRange", "CompatibleRange", 1,
        "0.1.0", "0.2.0");

    const auto templates =
        sentwin::hub::ProjectTemplateCatalog::scan(root);
    require(templates.size() == 6, "Catalog did not retain invalid templates");
    const auto* empty = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "Empty");
    require(empty && empty->available && empty->display_name == "Empty Project",
        "Valid Empty template was not loaded");
    const auto* future = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "Future");
    require(future && !future->available &&
            future->error_message.find("FormatVersion") != std::string::npos,
        "Incompatible template version was not rejected");
    const auto* unsafe = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "Unsafe");
    require(unsafe && !unsafe->available,
        "Generated template directory was not rejected");
    const auto* fixed = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "FixedUuid");
    require(fixed && !fixed->available,
        "Fixed ProjectUuid was not rejected");
    const auto* damaged = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "Damaged");
    require(damaged && !damaged->available &&
            damaged->error_message.find("invalid") != std::string::npos,
        "Damaged descriptor was not retained as an unavailable template");
    const auto* range = sentwin::hub::ProjectTemplateCatalog::find(
        templates, "CompatibleRange");
    require(range != nullptr, "Versioned template was not loaded");
    require(sentwin::hub::ProjectTemplateCatalog::check_compatibility(
        *range, "0.1.0").compatibility ==
        sentwin::core::EngineVersionCompatibility::Compatible,
        "Compatible Editor was rejected");
    require(sentwin::hub::ProjectTemplateCatalog::check_compatibility(
        *range, "0.3.0").compatibility ==
        sentwin::core::EngineVersionCompatibility::Incompatible,
        "Incompatible Editor was accepted");

    std::filesystem::remove_all(root);
    std::cout << "ProjectTemplateCatalog tests passed\n";
    return 0;
}
