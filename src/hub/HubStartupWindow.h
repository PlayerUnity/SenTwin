#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace nexus::hub {
// Independent native splash, deliberately NOT owned/positioned by the Hub HWND.
class HubStartupWindow {
public:
    HubStartupWindow();
    ~HubStartupWindow();
    void configure(const std::filesystem::path& font);
    bool update(bool starting, bool failed, const std::string& project,
        const std::string& stage, const std::string& detail, bool zh, bool dark);
    bool take_dismiss();
    void close();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
bool load_hub_brand(const std::filesystem::path& path, int& width, int& height,
    std::vector<unsigned char>& rgba);
}
