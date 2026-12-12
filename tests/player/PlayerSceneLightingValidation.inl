// Opt-in readback of a built package through the production main view.
// Captures stay alongside the test evidence and never replace UI baselines.
#include "scene/DirectionalLightComponent.h"
namespace {
void lighting_package_validation(const fs::path& executable, const fs::path& output,
    const Json& camera_pose) {
    fs::create_directories(output);
    PlayerRuntimeContext runtime;
    const auto resolved = resolve_player_runtime_context(fs::absolute(executable), {}, runtime);
    require(resolved.success(), resolved.message);
    PlayerSceneSession session;
    const auto loaded = session.load(runtime, output / "User");
    require(loaded.success(), loaded.message);
    GlfwWindow window;
    WindowDesc desc;
    desc.title = "SenTwin Lighting Validation";
    desc.width = 960;
    desc.height = 540;
    desc.initially_visible = false;
    desc.start_maximized = false;
    window.create(desc);
    VulkanContext context;
    VulkanSwapchain swapchain;
    std::unique_ptr<VulkanRenderer> renderer;
    SwitchBackend backend;
    input::InputSystem input(backend);
    bool swapchain_started = false;
    const auto cleanup = [&] {
        session.stop_runtime();
        if (context.device()) vkDeviceWaitIdle(context.device());
        if (renderer) { renderer->cleanup(); renderer.reset(); }
        session.shutdown();
        if (swapchain_started) swapchain.cleanup();
        context.cleanup();
    };
    try {
        context.init(window.native_handle(), "SenTwin Lighting Validation");
        swapchain.init(&context, window.native_handle());
        swapchain_started = true;
        runtime::RuntimeResourcePaths paths;
        paths.installation_root = runtime.content_root;
        paths.shader_root = runtime.data_root / "Shaders";
        paths.font_root = runtime.data_root / "Fonts";
        paths.builtin_resource_root = runtime.data_root;
        renderer = std::make_unique<VulkanRenderer>(session.render_scene());
        using Access = sentwin::tests::MainViewValidationAccess;
        Access::enable(*renderer);
        renderer->init_player(window.native_handle(), &context, &swapchain, paths, session.data_context());
        require(session.start(input).success(), "Lighting validation start");
        if (!camera_pose.is_null()) {
            require(camera_pose.is_array() && (camera_pose.size() == 6 || camera_pose.size() == 9),
                "Camera pose needs x/y/z and Euler degrees, with optional sun Euler degrees");
            auto& scene = session.render_scene();
            const auto id = scene.extract_render_data().camera.game_object_id;
            auto* object = scene.game_object(id);
            require(object != nullptr, "Lighting fixture camera missing");
            auto transform = object->component<TransformComponent>()->local_transform();
            transform.position = {camera_pose[0], camera_pose[1], camera_pose[2]};
            transform.set_euler_degrees({camera_pose[3], camera_pose[4], camera_pose[5]});
            object->component<TransformComponent>()->local_transform() = transform;
            scene.notify_game_object_changed(id);
            if (camera_pose.size() == 9) {
                const auto light_id = scene.extract_render_data().directional_light.game_object_id;
                auto* light = scene.game_object(light_id);
                require(light != nullptr, "Lighting fixture sun missing");
                light->component<TransformComponent>()->local_transform().set_euler_degrees(
                    {camera_pose[6], camera_pose[7], camera_pose[8]});
                scene.notify_game_object_changed(light_id);
            }
        }
        bool resized = false;
        const auto frame = [&] {
            glfwPollEvents();
            backend.state.begin_frame();
            const auto extent = renderer->game_output_extent();
            session.tick(backend.state, 1.f / 60, extent.width, extent.height);
            renderer->draw_frame(resized);
            require(context.validation_error_count() == 0, "Lighting validation Vulkan error");
        };
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        unsigned stable = 0;
        while (stable < 90) {
            require(std::chrono::steady_clock::now() < deadline, "Lighting resources did not settle");
            frame();
            const auto work = renderer->player_resource_observation();
            stable = work.asset_jobs + work.model_plans + work.queue_uploads == 0 ? stable + 1 : 0;
        }
        auto& scene = session.render_scene();
        const auto sun_id = scene.extract_render_data().directional_light.game_object_id;
        auto* sun_object = scene.game_object(sun_id);
        require(sun_object != nullptr, "Lighting fixture needs a directional light");
        auto* sun = sun_object->component<DirectionalLightComponent>();
        require(sun != nullptr, "Lighting fixture needs a directional light component");
        Json evidence;
        evidence["full"] = Access::read(*renderer, context, output / "full.ppm");
        evidence["shadow"] = Access::shadow_evidence(*renderer);
        sun->set_cast_shadows(false);
        scene.notify_game_object_changed(sun_id);
        for (int i = 0; i < 4; ++i) frame();
        evidence["no_shadow"] = Access::read(*renderer, context, output / "no-shadow.ppm");
        require(evidence["shadow"]["valid"].get<bool>() &&
            evidence["shadow"]["diagnostic"].get<std::string>().empty(),
            "Directional shadow view is unavailable");
        require(evidence["full"]["display_bytes_hash"] != evidence["no_shadow"]["display_bytes_hash"],
            "No visible directional shadow difference at validation camera");
        sun->set_cast_shadows(true);
        scene.notify_game_object_changed(sun_id);
        auto display = scene.display_settings();
        display.environment.intensity = 0;
        scene.set_display_settings(display);
        for (int i = 0; i < 4; ++i) frame();
        evidence["direct_only"] = Access::read(*renderer, context, output / "direct-only.ppm");
        sun->set_cast_shadows(false);
        scene.notify_game_object_changed(sun_id);
        for (int i = 0; i < 4; ++i) frame();
        evidence["direct_no_shadow"] = Access::read(*renderer, context, output / "direct-no-shadow.ppm");
        evidence["validation_errors"] = context.validation_error_count();
        std::ofstream(output / "lighting-evidence.json") << evidence.dump(2);
        std::cout << evidence.dump(2) << '\n';
        cleanup();
    } catch (...) { cleanup(); throw; }
}
}
