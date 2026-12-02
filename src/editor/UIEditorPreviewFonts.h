#pragma once
#include "UIEditorPreview.h"
#include <future>

namespace sentwin::editor {
// Workers own paths, never ProjectContext/Scene addresses. Stale results are
// discarded, and drawing only performs a non-blocking completion check.
class UIEditorPreviewFonts {
public:
    using Paths = std::map<std::string, std::filesystem::path>;
    void request(std::string stamp, runtime::RuntimeResourcePaths resources, const Paths& paths) {
        desired_ = std::move(stamp);
        if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Result result;
            try { result = pending_.get(); }
            catch (...) { result.stamp = pending_stamp_; }
            if (result.stamp == desired_) {
                indices_.clear();
                atlas = result.primary ? std::make_unique<runtime::ui::RuntimeGlyphAtlas>(
                    result.primary, result.fallback, 1024, 8) : nullptr;
                if (atlas) for (auto& [uuid, face] : result.faces)
                    if (face) indices_[uuid] = atlas->register_font(face);
                ready_ = result.stamp; ++generation;
            }
        }
        if (ready_ != desired_ && !pending_.valid()) {
            const auto captured = desired_;
            pending_stamp_ = captured;
            pending_ = std::async(std::launch::async, [captured, resources, paths] {
                Result result; result.stamp = captured;
                const auto sources = runtime::ui::runtime_font_sources(resources);
                result.primary = runtime::ui::RuntimeFontFace::load(sources.primary);
                if (!sources.cjk_fallback.empty()) result.fallback = runtime::ui::RuntimeFontFace::load(sources.cjk_fallback);
                for (const auto& [uuid, path] : paths)
                    result.faces[uuid] = runtime::ui::RuntimeFontFace::load(path);
                return result;
            });
        }
    }
    void clear() { desired_.clear(); ready_.clear(); atlas.reset(); indices_.clear(); ++generation; }
    std::uint32_t index(const std::string& uuid) const {
        const auto it = indices_.find(uuid); return it == indices_.end() ? 0u : it->second;
    }
    bool pending() const { return ready_ != desired_; }
    std::unique_ptr<runtime::ui::RuntimeGlyphAtlas> atlas;
    std::uint64_t generation = 0;
private:
    struct Result {
        std::string stamp;
        std::shared_ptr<runtime::ui::RuntimeFontFace> primary, fallback;
        std::map<std::string, std::shared_ptr<runtime::ui::RuntimeFontFace>> faces;
    };
    std::string desired_, ready_, pending_stamp_;
    std::map<std::string, std::uint32_t> indices_;
    std::future<Result> pending_;
};
}
