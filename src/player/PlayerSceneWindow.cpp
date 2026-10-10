#include "PlayerSceneSession.h"
#include "../VulkanRenderer.h"
#include "../platform/window/GlfwWindow.h"
#include "../input/InputSystem.h"
#include <chrono>
#include <thread>

namespace nexus::player {
namespace {
class SceneWindow final {
public:
    ~SceneWindow() {
        if (context_.device()) (void)vkDeviceWaitIdle(context_.device());
        if (session_) session_->stop_runtime();
        if (renderer_) { renderer_->cleanup(); renderer_.reset(); }
        if (session_) session_->shutdown();
        if (swapchain_started_) swapchain_.cleanup();
        context_.cleanup();
    }
    void run(const PlayerRuntimeContext& runtime, PlayerSceneSession& session) {
        session_ = &session;
        WindowDesc desc; desc.title = runtime.product_name.c_str();
        desc.width = runtime.window_width; desc.height = runtime.window_height;
        window_.create(desc);
        input_ = std::make_unique<nexus::input::InputSystem>(*window_.input_backend());
        window_.set_user_data(this);
        window_.set_resize_callback([](void* host, uint32_t, uint32_t) { static_cast<SceneWindow*>(host)->resized_ = true; });
        context_.init(window_.native_handle(), "Nexus Player");
        swapchain_started_ = true; swapchain_.init(&context_, window_.native_handle());
        nexus::runtime::RuntimeResourcePaths resources;
        resources.installation_root = runtime.content_root;
        resources.shader_root = runtime.shader_root;
        resources.font_root = runtime.data_root / "Fonts";
        resources.builtin_resource_root = runtime.data_root;
        renderer_ = std::make_unique<VulkanRenderer>(session.render_scene());
        renderer_->init_player(window_.native_handle(), &context_, &swapchain_, resources, session.data_context());
        const auto start = session.start(*input_);
        if (!start.success()) throw std::runtime_error(start.message);
        auto previous = std::chrono::steady_clock::now();
        while (!window_.should_close()) {
            input_->begin_input_frame(); input_->poll_platform_input(); input_->publish_device_snapshot();
            if (window_.should_close()) { input_->end_input_frame(); break; }
            uint32_t width = 0, height = 0; window_.framebuffer_size(width, height);
            const auto now = std::chrono::steady_clock::now();
            const float delta = std::chrono::duration<float>(now - previous).count(); previous = now;
            auto device = input_->device_snapshot();
            int logical_width = 0, logical_height = 0; glfwGetWindowSize(window_.native_handle(), &logical_width, &logical_height);
            const auto mouse = device.mouse_window_position();
            device.set_mouse_game_view_position({logical_width > 0 ? mouse.x * width / logical_width : 0,
                logical_height > 0 ? mouse.y * height / logical_height : 0});
            session.tick(device, delta, width, height); // One Runtime update, never inside Renderer.
            if (width && height) renderer_->draw_frame(resized_);
            input_->end_input_frame();
            if (!width || !height) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
private:
    GlfwWindow window_;
    std::unique_ptr<nexus::input::InputSystem> input_;
    PlayerSceneSession* session_ = nullptr; // Synchronous host binding, no deferred task captures.
    VulkanContext context_;
    VulkanSwapchain swapchain_;
    std::unique_ptr<VulkanRenderer> renderer_;
    bool resized_ = false, swapchain_started_ = false;
};
}
void run_player_scene_window(const PlayerRuntimeContext& context, PlayerSceneSession& session) { SceneWindow{}.run(context, session); }
}
