#include "PlayerSceneSwitchFixture.h"
#include "VulkanRenderer.h"
#include "scene/ModelComponent.h"
#include "VulkanMesh.h"
#include "VulkanBufferUtils.h"
#include "core/FrameDiagnostics.h"
#include "math/ColorSpace.h"
#include "platform/window/GlfwWindow.h"

namespace sentwin::tests {
// Test-only capture at the real Player Display output. No copy, wait or
// extra image usage is added to the production frame path.
struct MainViewValidationAccess {
    static void enable(VulkanRenderer& renderer) { renderer.view_readback_for_validation_ = true; }
    static unsigned draws(const VulkanRenderer& renderer) { return renderer.frame_draw_calls_; }
    static auto overlay_draws(const VulkanRenderer& renderer) { return renderer.player_ui_draw_calls_; }
    static bool depth_history_valid(const VulkanRenderer& renderer) { return renderer.game_hiz_.depth_history_valid(); }
    static auto game_source(const VulkanRenderer& renderer) { return renderer.game_targets_.current().display_source(); }
    static bool current_present_binding(const VulkanRenderer& renderer) {
        return renderer.player_present_binding_.samples(game_source(renderer));
    }
    static auto presented_frames(const VulkanRenderer& renderer) { return renderer.player_presented_frames_; }
    static bool point_supported(const VulkanRenderer& renderer) { return renderer.point_shadow_sampling_supported_; }
    static nlohmann::json shadow_evidence(VulkanRenderer& renderer) {
        const auto lighting = renderer.prepare_directional_lighting(renderer.render_scene_data(), false, true);
        const auto& shadow = lighting.shadow_view;
        return {{"valid", shadow.valid}, {"texel_world_size", {shadow.texel_world_size.x, shadow.texel_world_size.y}},
            {"direction", {lighting.direction.x, lighting.direction.y, lighting.direction.z}},
            {"diagnostic", renderer.directional_shadow_diagnostic_}};
    }
    static nlohmann::json read(VulkanRenderer& renderer, VulkanContext& context,
        const std::filesystem::path& capture = {}) {
        const auto& display = renderer.game_targets_.current().display;
        const auto extent = display.extent();
        const auto bytes = VkDeviceSize(extent.width)*extent.height*4;
        const auto device = context.device();
        const auto pool = renderer.command_pool_;
        struct Readback {
            VkDevice device; VkCommandPool pool;
            VkBuffer buffer{}; VkDeviceMemory memory{}; VkCommandBuffer cmd{}; VkFence fence{};
            ~Readback() {
                if (fence) vkDestroyFence(device,fence,nullptr);
                if (cmd) vkFreeCommandBuffers(device,pool,1,&cmd);
                if (buffer) vkDestroyBuffer(device,buffer,nullptr);
                if (memory) vkFreeMemory(device,memory,nullptr);
            }
        } gpu{device,pool};
        create_vulkan_buffer(context.physical_device(),device,bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,gpu.buffer,gpu.memory);
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool=pool;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
        check_vk(vkAllocateCommandBuffers(device,&allocation,&gpu.cmd),"Readback command allocation");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check_vk(vkBeginCommandBuffer(gpu.cmd,&begin),"Readback command begin");
        VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        image.image=display.color_image();image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(gpu.cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={extent.width,extent.height,1};
        vkCmdCopyImageToBuffer(gpu.cmd,image.image,image.newLayout,gpu.buffer,1,&copy);
        std::swap(image.oldLayout,image.newLayout);image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        host.buffer=gpu.buffer;host.size=VK_WHOLE_SIZE;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(gpu.cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_HOST_BIT,
            0,0,nullptr,1,&host,1,&image);
        check_vk(vkEndCommandBuffer(gpu.cmd),"Readback command end");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check_vk(vkCreateFence(device,&fence,nullptr,&gpu.fence),"Readback fence");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&gpu.cmd;
        check_vk(vkQueueSubmit(context.graphics_queue(),1,&submit,gpu.fence),"Readback submit");
        check_vk(vkWaitForFences(device,1,&gpu.fence,VK_TRUE,UINT64_MAX),"Readback fence wait");
        void* memory{};
        check_vk(vkMapMemory(device,gpu.memory,0,bytes,0,&memory),"Readback map");
        const auto* pixels=static_cast<const unsigned char*>(memory);
        auto sample=[&](uint32_t x,uint32_t y) {
            const auto* p=pixels+4*(size_t(y)*extent.width+x);
            return std::array<unsigned,4>{p[0],p[1],p[2],p[3]};
        };
        const auto center=sample(extent.width/2,extent.height/2);
        const auto sky=sample(4,4);
        if (!capture.empty()) {
            std::ofstream output(capture, std::ios::binary);
            output << "P6\n" << extent.width << ' ' << extent.height << "\n255\n";
            for (VkDeviceSize i = 0; i < bytes; i += 4)
                output.write(reinterpret_cast<const char*>(pixels + i), 3);
            if (!output) throw std::runtime_error("Could not write lighting validation capture");
        }
        uint64_t hash=14695981039346656037ULL;
        for (VkDeviceSize i=0;i<bytes;++i) hash=(hash^pixels[i])*1099511628211ULL;
        vkUnmapMemory(device,gpu.memory);
        return {{"extent",{extent.width,extent.height}},{"center",center},{"sky",sky},{"display_bytes_hash",hash}};
    }
};
}

namespace {
void add_probe_lights(SwitchFixture& fixture) {
    const auto append = [](Json& scene, const char* id, const std::array<float,3>& p, Json light) {
        const Json transform{{"type","Transform"},{"position",p},{"rotation",{0,0,0}},{"scale",{1,1,1}}};
        light["color"]={1.0,.9,.8};
        scene["game_objects"].push_back({{"id",id},{"name",id},{"parent_id",""},{"components",Json::array({transform,light})}});
    };
    const Json shadow{{"cast_shadows",true},{"depth_bias",.001},{"normal_bias",.02},{"strength",1.0},{"resolution",256}};
    for(auto* scene : {&fixture.a,&fixture.b}) {
        append(*scene,"sun",{0,0,3},{{"type","DirectionalLight"},{"cast_shadows",true},{"shadow_resolution",1024},{"intensity",.6}});
        append(*scene,"point",{0,0,3},{{"type","PointLight"},{"data_version",2},{"range",10.0},{"intensity",4.0},{"shadow",shadow}});
        append(*scene,"spot",{0,0,3},{{"type","SpotLight"},{"data_version",2},{"range",10.0},{"intensity",8.0},
            {"inner_spot_angle",40.0},{"outer_spot_angle",70.0},{"shadow",shadow}});
    }
    write(fixture.context.data_root/"A.scene",fixture.a.dump());
    write(fixture.context.data_root/"B.scene",fixture.b.dump());
    fixture.refresh();
}
nlohmann::json validation_switches(bool commit_faults=false) {
    SwitchFixture fixture(true);
    if (!commit_faults) add_probe_lights(fixture);
    const auto shader_root=fixture.context.data_root/"Shaders";fs::create_directories(shader_root);
    for(const auto& entry:fs::directory_iterator(fs::path(SENTWIN_SWITCH_SHADER_ROOT)))if(entry.path().extension()==".spv") {
        fs::copy_file(entry.path(),shader_root/entry.path().filename());fixture.add_file(fs::path("Shaders")/entry.path().filename());
    }
    fs::create_directories(fixture.context.data_root/"Fonts");
    fs::copy_file(fs::path(SENTWIN_SWITCH_FONT_ROOT)/"Inter-Regular.otf",fixture.context.data_root/"Fonts/Inter-Regular.otf");
    fixture.add_file("Fonts/Inter-Regular.otf");
    auto gate=std::make_shared<Gate>();gate->released=true;
    PlayerSceneSession session(core::resource_work_admission(),[gate](auto checkpoint,auto stop){gate->observe(checkpoint,stop);});
    require(session.load(fixture.context,fixture.root/"User").success(),"Validation A load");
    GlfwWindow window;WindowDesc desc;desc.title="SenTwin Scene Switch Validation";desc.width=desc.height=256;desc.initially_visible=false;desc.start_maximized=false;window.create(desc);
    VulkanContext context;VulkanSwapchain swapchain;
    std::unique_ptr<VulkanRenderer> renderer;
    SwitchBackend backend;input::InputSystem input(backend); // Must outlive catch-path Session cleanup too.
    bool swapchain_started=false;
    const auto cleanup=[&]{
        session.stop_runtime();
        if(context.device())vkDeviceWaitIdle(context.device()); // Test teardown only, never a switch.
        if(renderer){renderer->cleanup();renderer.reset();}
        session.shutdown();if(swapchain_started){swapchain.cleanup();swapchain_started=false;}context.cleanup();
    };
    try {
        context.init(window.native_handle(),"SenTwin Scene Switch Validation");
        require(context.validation_enabled(),"VK_LAYER_KHRONOS_validation must be installed/enabled for this test");
        swapchain.init(&context,window.native_handle());swapchain_started=true;
        runtime::RuntimeResourcePaths paths;paths.installation_root=fixture.context.content_root;paths.shader_root=shader_root;
        paths.font_root=fixture.context.data_root/"Fonts";paths.builtin_resource_root=fixture.context.data_root;
        renderer=std::make_unique<VulkanRenderer>(session.render_scene());
        if (!commit_faults) sentwin::tests::MainViewValidationAccess::enable(*renderer);
        renderer->init_player(window.native_handle(),&context,&swapchain,paths,session.data_context());
        renderer->set_player_scene_frame_boundary([&]{session.advance_scene_switch_at_frame_boundary([&]{renderer->retire_player_scene_publication();});
            if(!commit_faults)require(!session.scene_switch_failed_after_commit(),session.scene_switch_status().message);});
        renderer->set_player_frame_presented([&](auto scope){session.notify_scene_frame_presented(scope);});
        require(session.start(input).success(),"Validation A start");
        const auto device=context.device();const auto native_window=window.native_handle();auto* stable=&session.render_scene();
        bool resized=false;
        nlohmann::json samples=nlohmann::json::array();
        uint64_t peak_texture_bytes=0,peak_page_bytes=0,peak_staging_bytes=0,peak_retired=0,peak_jobs=0;

        const auto frame=[&](bool measure=false){
            sentwin::core::diagnostics::Frame profile(measure,nullptr);
            glfwPollEvents();backend.state.begin_frame();backend.state.set_window_focused(true);
            const auto extent=renderer->game_output_extent();
            session.publish_camera_output(extent.width,extent.height,renderer->game_output_ready()&&
                !resized&&renderer->last_presented_scene_scope()==session.render_scene().runtime_scene_scope());
            session.tick(backend.state,1.f/60,extent.width,extent.height);renderer->draw_frame(resized);
            require(context.device()==device&&window.native_handle()==native_window&&&session.render_scene()==stable,"Switch rebuilt GPU/window/Scene owner");
            require(context.validation_error_count()==0,"Vulkan Validation reported a switch error");
            const auto work=renderer->player_resource_observation();
            peak_texture_bytes=std::max(peak_texture_bytes,work.texture_payload_bytes);peak_page_bytes=std::max(peak_page_bytes,work.buffer_page_bytes);
            peak_staging_bytes=std::max(peak_staging_bytes,work.staging_bytes);peak_retired=std::max(peak_retired,work.retired_textures);
            peak_jobs=std::max(peak_jobs,work.asset_jobs+work.model_plans+work.queue_uploads);
            require(work.accounting_valid,"Resource accounting failed during switch");

        };
        const auto until=[&](const auto& predicate){
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
            while(!predicate()){require(std::chrono::steady_clock::now()<deadline,"Validation frame condition timeout");frame();std::this_thread::yield();}
        };
        const auto model_ready=[&]{const auto* component=session.render_scene().game_object(GameObjectId("shared-model"))->component<ModelComponent>();
            return component->runtime_instance()&&component->runtime_instance()->render_ready();};
        until([&]{return renderer->player_environment_uuid()=="env-a"&&model_ready();});
        for(int i=0;i<8;++i)frame();
        nlohmann::json pass_samples=nlohmann::json::array();
        const auto sample_view=[&](const char* label, unsigned point_faces) {
            using namespace sentwin::core::diagnostics;
            using Access=sentwin::tests::MainViewValidationAccess;
            set_capture(true);
            frame(true);
            set_capture(false);
            const auto counter=[](Counter name){return state.counters[size_t(name)];};
            const auto expected = 1u+(Access::point_supported(*renderer)?point_faces:0u);
            require(counter(Counter::DirectionalShadowFaces)==1&&counter(Counter::LocalShadowFaces)==expected,
                "Unexpected shadow depth work in main view probe");
            auto sample=Access::read(*renderer,context);
            sample["name"]=label;sample["main_draws"]=Access::draws(*renderer);
            sample["directional_faces"]=counter(Counter::DirectionalShadowFaces);
            sample["local_faces"]=counter(Counter::LocalShadowFaces);
            sample["shadow_draws"]=counter(Counter::ShadowDepthDrawCalls);
            require(sample["center"]!=sample["sky"]&&Access::draws(*renderer)>0,"Invalid main view probe image");
            require(context.validation_error_count()==0,"Main view readback Validation error");
            std::cout<<"MAIN_VIEW "<<sample.dump()<<'\n';
            pass_samples.push_back(std::move(sample));
        };
        if (!commit_faults) {
            sample_view("steady-a",0);
            Transform moved;moved.position={.75f,0,3};
            require(stable->set_runtime_game_object_transform(GameObjectId("point"),moved),"Move point for probe");
            sample_view("moved-point-a",6);
            using Access = sentwin::tests::MainViewValidationAccess;
            const auto saved_display = stable->display_settings();
            auto display = saved_display;
            display.environment.background = scene::EnvironmentBackground::Black;
            stable->set_display_settings(display);
            require(stable->set_runtime_game_object_active(GameObjectId("shared-body"), false) &&
                stable->set_runtime_game_object_active(GameObjectId("canvas"), false), "Isolate the single-sided model probe");
            for (const bool mirrored : {false, true}) {
                for (const bool reversed : {false, true}) {
                    Transform pose;
                    pose.scale.x = mirrored ? -1.f : 1.f;
                    pose.set_euler_degrees({0, reversed ? 180.f : 0.f, 0});
                    require(stable->set_runtime_game_object_transform(GameObjectId("shared-model"), pose),
                        "Set model sidedness probe pose");
                    for (int i = 0; i < 4; ++i) frame();
                    const auto pixels = Access::read(*renderer, context);
                    require(reversed ? pixels["center"] == pixels["sky"] : pixels["center"] != pixels["sky"],
                        "Production main view lost authored front/back visibility under a mirrored transform");
                }
            }
            require(stable->set_runtime_game_object_transform(GameObjectId("shared-model"), Transform{}) &&
                stable->set_runtime_game_object_active(GameObjectId("shared-body"), true) &&
                stable->set_runtime_game_object_active(GameObjectId("canvas"), true), "Restore main view probe scene");
            stable->set_display_settings(saved_display);
            for (int i = 0; i < 4; ++i) frame();
            std::cout << "MAIN_VIEW_SIDEDNESS Single-sided front/back and mirrored model pixels passed\n";
        }
        const auto gpu_before=renderer->player_gpu_cache_statistics();require(gpu_before.active_entries>0,"Real shared model mesh was not published");
        const auto cpu_before=stable->asset_manager().cpu_asset_cache_statistics();
        auto primitive=stable->game_object(GameObjectId("shared-body"))->component<MeshRendererComponent>()->mesh().asset;
        require(primitive->vulkan_mesh()!=nullptr,"Primitive GPU binding missing");
        const auto primitive_gpu=primitive->vulkan_mesh()->resource_identity();
        unsigned completed=0;
        VulkanRenderer::PlayerResourceObservation warm{};
        for(int cycle=0;cycle<(commit_faults?2:20);++cycle) {
            const auto* target=cycle%2?"scene-a":"scene-b";
            wait_prepared(session,target,*gate,++completed);
            until([&]{return session.scene_switch_status().committed();});
            require(session.scene_switch_status().first_valid_frame_milliseconds<0,"Commit counted the preceding Scene frame");
            require(!renderer->last_presented_scene_scope(),"Previous Scene camera remained presentation-ready after commit");
            const auto env=std::string(target)=="scene-b"?"env-b":"env-a";
            until([&]{return renderer->player_environment_uuid()==env&&session.scene_switch_status().first_valid_frame_milliseconds>=0&&model_ready();});
            require(session.runtime_identity().consistent&&session.active_scene_uuid()==target,"Presented Runtime identity mismatch");
            require(session.render_scene().game_object_for_camera()->id()==GameObjectId(std::string(target)=="scene-b"?"camera-b":"camera-a"),"Wrong primary camera");
            for(int i=0;i<8;++i)frame();
            if (!commit_faults&&cycle==0) sample_view("steady-b",0);
            until([&]{const auto work=renderer->player_resource_observation();return work.asset_jobs==0&&work.model_plans==0&&work.queue_uploads==0&&work.pending_owners==0;});
            require(renderer->player_gpu_cache_statistics().upload_count==gpu_before.upload_count,"Shared model uploaded again on Scene replacement");
            require(stable->asset_manager().cpu_asset_cache_statistics().load_count==cpu_before.load_count,"Shared Model CPU cache was rebuilt");
            require(stable->game_object(GameObjectId("shared-body"))->component<MeshRendererComponent>()->mesh().asset->vulkan_mesh()->resource_identity()==primitive_gpu,"Shared primitive GPU object rebuilt");
            require(renderer->player_texture_statistics().residency.accounting_valid&&renderer->player_texture_statistics().retired_textures<=8,"Texture retirement/accounting did not drain");
            const auto work=renderer->player_resource_observation();
            if(cycle==1)warm=work;
            if(cycle>=2)require(work.texture_payload_bytes<=warm.texture_payload_bytes&&work.buffer_page_bytes<=warm.buffer_page_bytes&&
                work.texture_entries<=warm.texture_entries&&work.in_flight_owners<=2&&work.pending_owners==0&&work.asset_jobs==0&&work.model_plans==0&&
                work.queue_uploads==0,"Steady cache/in-flight work grew after both scenes were warm");
            const auto status=session.scene_switch_status();
            samples.push_back({{"cycle",cycle+1},{"scene",target},{"play",session.play_session_generation()},
                {"candidate_ms",status.candidate_build_milliseconds},{"commit_ms",status.commit_milliseconds},{"first_frame_ms",status.first_valid_frame_milliseconds},
                {"texture_payload_bytes",work.texture_payload_bytes},{"page_allocated_bytes",work.buffer_page_bytes},{"staging_bytes",work.staging_bytes},
                {"texture_entries",work.texture_entries},{"texture_references",work.texture_references},{"retired_textures",work.retired_textures},
                {"in_flight_owners",work.in_flight_owners},{"warm_mesh_owners",work.warm_mesh_owners},{"warm_texture_owners",work.warm_texture_owners},
                {"mesh_uploads",work.mesh_uploads}});

        }
        if(commit_faults) {
            const auto old_scope=session.render_scene().runtime_scene_scope();
            session.set_scene_commit_observer([](auto stage){if(stage==SceneCommitCheckpoint::BeforeExit)throw std::runtime_error("Acceptance pre-exit fault");});
            wait_prepared(session,"scene-b",*gate,++completed);
            until([&]{return session.scene_switch_status().phase==SceneSwitchPhase::Failed;});
            require(session.running()&&session.active_scene_uuid()=="scene-a"&&session.render_scene().runtime_scene_scope()==old_scope,"GPU pre-exit fault damaged A");
            frame();
            session.set_scene_commit_observer([](auto stage){if(stage==SceneCommitCheckpoint::AfterRuntimeStart)throw std::runtime_error("Acceptance post-exit fault");});
            wait_prepared(session,"scene-b",*gate,++completed);
            until([&]{return session.scene_switch_failed_after_commit();});
            require(!session.running()&&session.object_count()==0&&session.active_scene_uuid().empty()&&
                session.scene_switch_status().phase==SceneSwitchPhase::FailedAfterCommit&&!session.start().success(),"GPU irreversible failure left partial live scenes");
            primitive.reset();cleanup();
        } else {
        // A clear-only camera gap must replace the previous Display, keep
        // screen-space UI, and not publish cleared depth as camera history.
        using Access=sentwin::tests::MainViewValidationAccess;
        const GameObjectId camera("camera-a");
        require(Access::depth_history_valid(*renderer),"Camera frame has no depth history");
        auto removal=stable->remove_component(camera,ComponentType::Camera);
        require(removal.success()&&removal.removed_snapshot,"Remove the primary camera for the clear-only probe");
        const auto ui_before=Access::overlay_draws(*renderer);
        frame();
        const auto clear=Access::read(*renderer,context);
        const auto corner=clear.at("sky").get<std::array<unsigned,4>>();
        const std::array<float,3> clear_rgb{.34f,.36f,.38f};
        for (unsigned i=0;i<3;++i)
            require(std::abs(int(corner[i])-int(std::round(math::linear_to_srgb(clear_rgb[i])*255)))<=1,
                "Camera gap sampled the previous Display");
        require(Access::draws(*renderer)==0&&Access::overlay_draws(*renderer)>ui_before&&
            !Access::depth_history_valid(*renderer),"Camera gap rendered geometry, skipped overlay or retained old depth");
        require(!renderer->last_presented_scene_scope(),"Clear-only Game/Overlay advertised a presented camera");
        require(stable->restore_component(camera,*removal.removed_snapshot).success(),"Restore primary camera");
        require(!renderer->last_presented_scene_scope(),"Restored camera was ready before its first presentation");
        frame();
        require(Access::draws(*renderer)>0&&Access::depth_history_valid(*renderer)&&
            renderer->last_presented_scene_scope()==stable->runtime_scene_scope(),"Camera view failed to recover");
        const auto original_camera=session.local_transform(camera);
        require(bool(original_camera),"Camera transform unavailable after restore");
        auto moved_camera=*original_camera; moved_camera.position.x+=.125f;
        require(stable->set_runtime_game_object_transform(camera,moved_camera),"Move the current Player camera");
        require(!renderer->last_presented_scene_scope(),"Changed camera revision reused an earlier camera presentation");
        frame();
        require(renderer->last_presented_scene_scope()==stable->runtime_scene_scope(),"Changed camera did not present");
        require(stable->set_runtime_game_object_transform(camera,*original_camera),"Restore the camera fixture pose");
        frame();
        std::cout<<"Main view camera gap: clear-only Display, Overlay UI and fresh depth on recovery passed\n";
        // Drive the existing swapchain event path on this owned hidden
        // window, then require actual present of the replacement Game image.
        for (const auto size : {std::pair{280,192}, std::pair{244,216}}) {
            const auto previous=Access::game_source(*renderer);
            const auto presented=Access::presented_frames(*renderer);
            glfwSetWindowSize(native_window,size.first,size.second);
            glfwPollEvents();
            resized=true;
            frame(); // rebuilds; does not present a frame
            int width=0,height=0;glfwGetFramebufferSize(native_window,&width,&height);
            const auto current=Access::game_source(*renderer);
            require(current.generation>previous.generation&&current.extent.width==uint32_t(width)&&
                current.extent.height==uint32_t(height)&&Access::current_present_binding(*renderer),
                "Player resize present binding did not follow the Game generation");
            // draw_frame's callback acknowledges only a sampled Game result.
            require(Access::draws(*renderer)==0&&Access::presented_frames(*renderer)==presented,"Resize attempted to draw before replacement");
            require(!renderer->last_presented_scene_scope(),"Replacement output inherited the old camera presentation");
            until([&]{return Access::presented_frames(*renderer)>presented;});
            require(renderer->last_presented_scene_scope()==stable->runtime_scene_scope()&&
                Access::current_present_binding(*renderer),"Replacement Game image was not presented");
            const auto pixels=Access::read(*renderer,context);
            require(pixels["center"]!=pixels["sky"],"Player resize presented an invalid image");
        }
        // A WSI rebuild can keep the same offscreen target and dimensions.
        // Its camera presentation still belongs to the previous swapchain.
        const auto same_extent_output=Access::game_source(*renderer);
        const auto before_recreate=Access::presented_frames(*renderer);
        resized=true;
        frame();
        require(Access::game_source(*renderer)==same_extent_output&&Access::presented_frames(*renderer)==before_recreate&&
            !renderer->last_presented_scene_scope(),"Same-size swapchain recreation reused a previous camera presentation");
        until([&]{return Access::presented_frames(*renderer)>before_recreate;});
        require(renderer->last_presented_scene_scope()==stable->runtime_scene_scope(),"Same-size recreation did not restore camera presentation");
        std::cout<<"Player present: successive WSI resizes follow the Game display generation\n";
#ifdef _WIN32
        // Only this fixture owns the window. Use actual Win32/GLFW
        // iconify/restore transitions, with no input to a user's window.
        const auto wait_for_iconified=[&](bool expected) {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            do {
                glfwPollEvents();
                if ((glfwGetWindowAttrib(native_window,GLFW_ICONIFIED)==GLFW_TRUE)==expected) return;
                glfwWaitEventsTimeout(.01);
            } while (std::chrono::steady_clock::now()<deadline);
            throw std::runtime_error("Test window did not reach the requested iconify state");
        };
        glfwShowWindow(native_window);
        const auto before_minimize=Access::game_source(*renderer);
        const auto before_present=Access::presented_frames(*renderer);
        glfwIconifyWindow(native_window);
        wait_for_iconified(true);
        uint32_t minimized_width=0,minimized_height=0;
        window.framebuffer_size(minimized_width,minimized_height);
        // PlayerSceneWindow submits only for a nonzero framebuffer.
        if (minimized_width && minimized_height) frame();
        else require(Access::presented_frames(*renderer)==before_present &&
            Access::game_source(*renderer)==before_minimize,"Suspended window changed its published target");
        glfwRestoreWindow(native_window);
        wait_for_iconified(false);
        const auto at_restore=Access::presented_frames(*renderer);
        until([&]{return Access::presented_frames(*renderer)>at_restore;});
        require(Access::current_present_binding(*renderer) && Access::draws(*renderer)>0 &&
            renderer->last_presented_scene_scope()==stable->runtime_scene_scope(),"Restored Game frame did not present");
        const auto restored=Access::read(*renderer,context);
        require(restored["center"]!=restored["sky"],"Restored view has no valid pixels");
        glfwHideWindow(native_window);
        std::cout<<"Player WSI iconify/restore passed; minimized framebuffer="
                 <<minimized_width<<'x'<<minimized_height<<"\n";
#endif
        // Close while admitted CPU work is deliberately unable to finish. No wait/join
        // occurs in shutdown; the private late mailbox has no access to this renderer.
        {std::lock_guard lock(gate->mutex);gate->used=false;gate->entered=false;gate->released=false;gate->checkpoint=ScenePrepareCheckpoint::BeforePublish;}
        session.request_scene_switch("scene-b");gate->wait_entered();
        primitive.reset(); // The test's explicit shared lease must end before device teardown.
        cleanup();gate->release();gate->wait_finished(completed+1);
        }
        require(context.validation_error_count()==0,"Vulkan Validation teardown errors");
        std::cout<<"Production Player Renderer A-B-A: "<<(commit_faults?"pre/post-commit GPU faults":"20 replacements + loading-close")<<"; Validation errors=0\n";
        return {{"commit_faults",commit_faults},{"switches",samples},{"validation_errors",context.validation_error_count()},
            {"peak_texture_payload_bytes",peak_texture_bytes},{"peak_buffer_page_allocated_bytes",peak_page_bytes},
            {"peak_staging_bytes",peak_staging_bytes},{"peak_retired_textures",peak_retired},{"peak_in_flight_work",peak_jobs},
            {"total_device_vram_bytes",nullptr},{"main_view_samples",pass_samples}};
    } catch(...) {cleanup();throw;}
}
}
#include "PlayerSceneLightingValidation.inl"
int main(int argc, char** argv) {
    const auto logs=fs::temp_directory_path()/("SenTwinSceneSwitchValidation-"+generate_asset_uuid());
    try{Log::init(logs,"SenTwinSceneSwitchValidationTests",false);
        if ((argc == 4 || argc == 5) && std::string_view(argv[1]) == "--lighting-package") {
            lighting_package_validation(fs::path(argv[2]), fs::path(argv[3]),
                argc == 5 ? Json::parse(argv[4]) : Json{});
            Log::shutdown();
            return 0;
        }
        const nlohmann::json evidence{{"schema",1},{"stress",validation_switches()},{"faults",validation_switches(true)}};
        std::ofstream("scene-switch-gpu-evidence.json")<<evidence.dump(2);Log::shutdown();fs::remove_all(logs);return 0;}
    catch(const std::exception& error){Log::shutdown();std::cerr<<error.what()<<'\n';return 1;}
}
