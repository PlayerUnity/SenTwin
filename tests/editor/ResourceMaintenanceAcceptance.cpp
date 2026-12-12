#include "ResourceMaintenanceAcceptance.h"
#include "../../src/VulkanRenderer.h"
#include "../../src/editor/EditorLayer.h"
#include "../../src/editor/InspectorResourceController.h"
#include "../../src/core/FrameDiagnostics.h"
#include "../../src/core/FrameDiagnosticsExport.h"
#include "../../src/core/Log.h"
#include "../../src/core/Utf8Path.h"
#include "../../src/assets/import/ModelSourceMeta.h"
#include "../../src/assets/import/ModelImportService.h"
#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <cstdlib>
namespace sentwin::tests {
namespace fd=core::diagnostics;
using Json=nlohmann::json;
namespace fs=std::filesystem;
struct ResourceMaintenanceAcceptance::State {
    VulkanRenderer* renderer=nullptr;
    Json config;
    int phase=0,next=10,round=0,loaded_next=11;
    size_t target_models=1,stable=0,sample_limit=300,skipped=0;
    bool previews=false,reopen=false,upload_close=false,upload_seen=false,done=false;
    bool preview_matrix=false;
    bool model_prefab=false;
    std::map<std::string, std::pair<glm::mat4, Aabb>> old_parts;
    uint64_t old_draws=0, old_commands=0, old_draw_instances=0, old_uploads=0, override_commands=0;
    GameObjectId second_model;
    std::vector<GameObjectId> converted_ids;
    uint64_t converted_draw_instances = 0;
    bool profiler_run=false,measured_loaded=false;
    std::string profiler_mode, audit_mode;
    uint64_t audit_start_ns=0, audit_work_frame=0, audit_upload_base=0;
    uint64_t driver_frame=0,observed_dropped=0,span_count=0;
    fd::Window measured;
    std::array<double,1024> spans{},intervals{};
    std::array<double,1024> waits{},nonwaiting{},presents{},throttles{};
    std::array<bool,fd::stage_count> measured_stages{};
    Json peaks=Json::object();
    std::vector<GameObjectId> batch;
    fd::CaptureExporter exporter;
    bool export_started=false,export_finished=false;
    std::chrono::steady_clock::time_point last_tick{},cancel_started{};
    int preview_group=0;
    int measurement_drain_frames=0;
    bool sample_focused=false,sample_iconified=false;
    double warm_seconds=3,sample_seconds=10,interval_elapsed_ms=0,measurement_wall_ms=0;
    editor::preview::AssetPreviewServiceStats preview_before;
    GameObjectId current,duplicate;
    std::string label;
    std::vector<uint64_t> ids;
    std::array<uint64_t,fd::counter_count> sums{},maximum{};
    std::chrono::steady_clock::time_point started=std::chrono::steady_clock::now(),phase_started=started;
};
ResourceMaintenanceAcceptance::ResourceMaintenanceAcceptance(std::unique_ptr<State> state):state_(std::move(state)){}
ResourceMaintenanceAcceptance::~ResourceMaintenanceAcceptance()=default;
std::unique_ptr<ResourceMaintenanceAcceptance> ResourceMaintenanceAcceptance::create(VulkanRenderer& r) {
    const auto* option=std::getenv("SENTWIN_RESOURCE_ACCEPTANCE");if(!option)return {};
    const auto root=fs::weakly_canonical(r.project_context_.project_root);
    const auto workspace_build=fs::weakly_canonical(fs::path(__FILE__).parent_path().parent_path().parent_path()/"build");
    const auto relative=root.lexically_relative(workspace_build);
    const auto* audit=std::getenv("SENTWIN_RESOURCE_ADMISSION_AUDIT");
    const auto* requested_mode=std::getenv("SENTWIN_RESOURCE_ACCEPTANCE_MODE");
    const bool model_prefab=requested_mode && std::string_view(requested_mode)=="model-prefab";
    const bool in_build=!relative.empty()&&*relative.begin()!="..";
    const bool in_audit_temp=audit&&root.parent_path()==fs::weakly_canonical(fs::temp_directory_path()/"sentwin-resource-audit");
    if((!in_build&&!in_audit_temp) || !root.filename().string().starts_with("resource-acceptance-") ||
        fs::weakly_canonical(core::path_from_utf8(option))!=root/"ResourceAcceptance.json")
        throw std::runtime_error("Resource acceptance refuses non-isolated/unmarked Project");
    auto state=std::make_unique<State>();std::ifstream input(root/"ResourceAcceptance.json");input>>state->config;
    if(state->config.at("format_version")!=1 || !state->config.at("allow_scene_mutation").get<bool>() ||
        state->config.at("project_uuid").get<std::string>()!=r.project_context_.project_uuid ||
        state->config.at("models").size()!=(model_prefab?1:4) || !r.performance_baseline_enabled_)
        throw std::runtime_error("Resource acceptance marker/scope/performance observation invalid");
    for(const auto& row:state->config.at("models")) {
        assets::ModelSourceMeta meta;std::string error;
        const auto source=r.project_context_.assets_root/core::path_from_utf8(row.at("relative_source").get<std::string>());
        if(!assets::model_source_is_in_assets(r.project_context_.assets_root,source) ||
            !assets::load_model_source_meta(assets::model_meta_path(source),meta,&error) || meta.source_uuid!=row.at("source_uuid").get<std::string>() || meta.model_artifact_uuid!=row.at("model_uuid").get<std::string>())
            throw std::runtime_error("Resource acceptance source identity mismatch: "+error);
    }
    state->renderer=&r;state->previews=std::getenv("SENTWIN_RESOURCE_ACCEPTANCE_PREVIEWS")!=nullptr;
    state->model_prefab=model_prefab;
    if(const auto* mode=std::getenv("SENTWIN_PROFILER_ACCEPTANCE")) {
        state->profiler_mode=mode;
        if(state->profiler_mode!="off"&&state->profiler_mode!="light"&&state->profiler_mode!="detail"&&state->profiler_mode!="panel")
            throw std::runtime_error("Invalid Profiler acceptance mode");
        state->profiler_run=true;
    }
    if(const auto* mode=std::getenv("SENTWIN_RESOURCE_ACCEPTANCE_MODE")) {
        state->reopen=std::string_view(mode)=="reopen";state->upload_close=std::string_view(mode)=="upload-close";
        state->preview_matrix=std::string_view(mode)=="preview-final";
    }
    if(audit) {
        state->audit_mode=audit;
        if(state->audit_mode!="baseline"&&state->audit_mode!="mixed"&&state->audit_mode!="cancel")
            throw std::runtime_error("Invalid resource admission audit mode");
        if(state->profiler_mode!="detail"||state->reopen||state->upload_close||state->preview_matrix)
            throw std::runtime_error("Resource admission audit requires the full/detail fixture");
    }
    return std::unique_ptr<ResourceMaintenanceAcceptance>(new ResourceMaintenanceAcceptance(std::move(state)));
}

void ResourceMaintenanceAcceptance::tick_model_prefab() {
    auto& s = *state_;
    auto& r = *s.renderer;
    auto& e = *r.imgui_layer_.editor_layer_;
    const auto& row = s.config.at("models").front();
    const auto uuid = row.at("model_uuid").get<std::string>();
    const auto draws = fd::state.counters[size_t(fd::Counter::ModelDrawCalls)];
    const auto commands = fd::state.counters[size_t(fd::Counter::ModelIndirectCommands)];
    const auto draw_instances = r.model_draw_pass_.submitted_indexed_instances();
    const auto output = r.project_context_.project_root / "ModelPrefabPlacementResult.json";
    const auto require = [](bool ok, const std::string& reason) {
        if (!ok) throw std::runtime_error(reason);
    };
    const auto finish = [&](Json result) {
        std::ofstream(output) << result.dump(2);
        s.done = true;
        e.mark_scene_saved();
        glfwSetWindowShouldClose(r.window_, GLFW_TRUE);
    };
    const auto drop = [&](bool generated, glm::vec3 position) {
        const auto generation = e.project_panel_.model_drag_generation();
        require(generation.has_value(), "No active Project drop scope");
        auto payload = editor::make_model_asset_drag(r.project_context_.project_uuid, *generation, uuid);
        require(payload.has_value(), "Could not make production model drag payload");
        payload->scene_generation = e.command_scene_generation_;
        payload->artifact_generation = r.scene_.asset_manager().artifact_registry_generation();
        payload->generated_prefab = generated;
        const auto count = e.command_stack_.undo_count();
        e.pending_model_asset_drop_ = EditorLayer::PendingModelAssetDrop{
            *payload, e.current_command_scope(), {{}, r.scene_.game_objects().size()}, position};
        e.commit_model_instance_drop();
        require(e.command_stack_.undo_count() == count + 1, "Model drop did not record one history entry");
        return e.selection_.primary_id();
    };
    const auto ready = [&](size_t count) {
        const auto& models = r.scene_.extract_render_data().models;
        return draws > 0 && commands > 0 && draw_instances > 0 && models.size() == count &&
            std::ranges::all_of(models, [](const auto& model) { return model.runtime_ready(); });
    };
    const auto matrix_equal = [](const glm::mat4& a, const glm::mat4& b) {
        for (int i = 0; i < 4; ++i) if (glm::length(a[i] - b[i]) > 1e-4f) return false;
        return true;
    };
    try {
        require(std::chrono::steady_clock::now() - s.started < std::chrono::seconds(70),
            "Model Prefab render acceptance timeout at phase " + std::to_string(s.phase));
        if (s.phase == 0) {
            const auto* model = r.scene_.asset_manager().persistent_artifact_registry().find(uuid);
            if (!model || model->model_prefab.uuid.empty() ||
                !r.scene_.asset_manager().artifact_registry().find_by_uuid(uuid)) return;
            s.current = drop(false, {});
            s.phase = 1;
            return;
        }
        if (s.phase == 1 && ready(1)) {
            const auto& proxy = r.scene_.extract_render_data().models.front();
            for (const auto& node : proxy.nodes)
                if (node.mesh_range_count) s.old_parts[node.name] = {node.transform, node.world_bounds};
            require(s.old_parts.size() == 2, "Fixture requires two legacy parts");
            s.old_draws = draws;
            s.old_commands = commands;
            s.old_draw_instances = draw_instances;
            s.old_uploads = r.gpu_mesh_cache_.statistics().upload_count;
            auto context = e.command_context();
            auto plan = scene::LegacyModelConversion::preview(r.scene_, s.current);
            require(plan.ready(), "Legacy conversion preview failed: " + plan.diagnostic);
            for (const auto& link : plan.generated.identity.nodes)
                if (link.game_object_id != s.current) s.converted_ids.push_back(link.game_object_id);
            const auto history = e.command_stack_.undo_count();
            const auto conversion = editor::submit_legacy_model_conversion(e.command_stack_, context,
                context.command_scope(), std::move(plan));
            require(conversion.success && e.command_stack_.undo_count() == history + 1 &&
                e.selection_.primary_id() == s.current && r.scene_.model_instances().empty(),
                "Could not convert the live legacy instance: " + conversion.error);
            s.phase = 10;
            return;
        }
        if (s.phase == 10 && ready(2)) {
            const auto& models = r.render_scene_data().models;
            for (const auto& proxy : models) {
                const auto& part = proxy.nodes.front();
                const auto& expected = s.old_parts.at(part.name);
                require(proxy.runtime_instance == models.front().runtime_instance &&
                    matrix_equal(expected.first, part.transform) &&
                    glm::length(expected.second.min - part.world_bounds.min) < 1e-4f &&
                    glm::length(expected.second.max - part.world_bounds.max) < 1e-4f,
                    "Converted part lost shared resources or changed its world matrix/bounds");
            }
            require(draw_instances == s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Conversion duplicated draws or uploaded geometry again");
            s.converted_draw_instances = draw_instances;
            auto context = e.command_context();
            const auto undo = e.command_stack_.undo(context);
            require(undo.success && r.scene_.game_object(s.current)->component<ModelComponent>() &&
                std::ranges::none_of(s.converted_ids, [&](const auto& id) { return r.scene_.game_object(id); }),
                "Conversion Undo did not restore the legacy render owner: " + undo.error);
            s.phase = 11;
            return;
        }
        if (s.phase == 11 && ready(1)) {
            require(draw_instances == s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Conversion Undo changed draw count or re-uploaded meshes");
            auto context = e.command_context();
            const auto redo = e.command_stack_.redo(context);
            require(redo.success && std::ranges::all_of(s.converted_ids,
                [&](const auto& id) { return r.scene_.game_object(id); }),
                "Conversion Redo did not reuse the generated part IDs: " + redo.error);
            s.phase = 12;
            return;
        }
        if (s.phase == 12 && ready(2)) {
            require(draw_instances == s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Conversion Redo changed draw count or re-uploaded meshes");
            auto context = e.command_context();
            require(e.command_stack_.undo(context).success, "Could not undo conversion for the placement regression");
            require(e.command_stack_.undo(context).success, "Legacy drop Undo failed");
            // Let the normal frame maintenance release the converted resource
            // before testing cancellation of a fresh generated load.
            r.queue_embedded_model_loads();
            const auto cancelled_root = drop(true, {});
            r.queue_embedded_model_loads();
            r.process_asset_load_jobs();
            require(!r.pending_asset_loads_.empty() || !r.pending_model_uploads_.empty(),
                "Generated load was not queued for the Undo race");
            require(e.command_stack_.undo(context).success && !r.scene_.game_object(cancelled_root),
                "Could not Undo the in-flight generated placement");
            s.phase = 5;
            return;
        }
        if (s.phase == 5 && r.pending_asset_loads_.empty() && r.pending_model_uploads_.empty()) {
            require(r.scene_.extract_render_data().models.empty() &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "A late load published after Undo");
            s.current = drop(true, {});
            s.phase = 2;
            return;
        }
        if (s.phase == 2 && ready(2)) {
            require(r.scene_.model_instances().empty(), "Generated drop made a legacy ModelComponent");
            for (const auto& proxy : r.scene_.extract_render_data().models) {
                const auto& part = proxy.nodes.front();
                const auto* object = r.scene_.game_object(proxy.game_object_id);
                const auto& expected = s.old_parts.at(part.name);
                require(object->component<MeshRendererComponent>() && !part.selection_id.selects_model_node() &&
                    part.selection_id.game_object_id == object->id() && proxy.mesh_ranges.size() == 2,
                    "Generated geometry does not resolve to a real GameObject and both ranges");
                require(matrix_equal(expected.first, part.transform) &&
                    glm::length(expected.second.min - part.world_bounds.min) < 1e-4f &&
                    glm::length(expected.second.max - part.world_bounds.max) < 1e-4f,
                    "Legacy/Prefab world matrix or bounds mismatch");
            }
            require(draw_instances == s.old_draw_instances, "One generated instance changed the submitted geometry count");
            bool picked_part = false;
            for (const auto& proxy : r.scene_.extract_render_data().models) {
                const glm::vec4 clip = e.scene_projection_matrix_ * e.scene_view_matrix_ *
                    glm::vec4(proxy.nodes.front().world_bounds.center(), 1.0f);
                if (clip.w <= 0.0f) continue;
                const auto ndc = glm::vec2(clip) / clip.w;
                const ImVec2 screen{e.scene_viewport_min_.x + (.5f + .5f * ndc.x) * e.scene_viewport_size_.x,
                    e.scene_viewport_min_.y + (.5f + .5f * ndc.y) * e.scene_viewport_size_.y};
                const auto hit = e.scene_object_at(screen);
                picked_part |= hit.game_object_id == proxy.game_object_id && !hit.selects_model_node();
            }
            require(picked_part, "Scene viewport picking did not return a real generated part ID");
            require(r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Generated instance re-uploaded legacy geometry");
            s.second_model = drop(true, {4, 0, 0});
            s.phase = 3;
            return;
        }
        if (s.phase == 3 && ready(4)) {
            const auto& proxies = r.render_scene_data().models;
            std::map<std::string, const void*> meshes;
            require(std::ranges::all_of(proxies, [&](const auto& proxy) {
                return proxy.runtime_instance == proxies.front().runtime_instance &&
                    std::ranges::all_of(proxy.mesh_ranges, [&](const auto& range) {
                        return range.gpu_mesh &&
                            meshes.try_emplace(range.mesh_ref.uuid, range.gpu_mesh.get()).first->second ==
                                range.gpu_mesh.get();
                    });
            }), "Two generated instances did not share resource and GPU geometry bindings");
            require(draw_instances == 2 * s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Two generated instances drew duplicate geometry or caused another GPU upload");
            const auto part_id = proxies.front().game_object_id;
            const auto unrelated_id = proxies.back().game_object_id;
            const auto part_before = proxies.front().nodes.front().transform;
            const auto unrelated_before = proxies.back().nodes.front().transform;
            const auto transform_for = [&](const GameObjectId& id) {
                const auto& data = r.scene_.extract_render_data().models;
                return std::ranges::find(data,id,&ModelRenderProxy::game_object_id)->nodes.front().transform;
            };
            const auto move = [&](const GameObjectId& id, float displacement) {
                r.scene_.game_object(id)->component<TransformComponent>()->local_transform().position.x += displacement;
                r.scene_.notify_game_object_changed(id);
            };
            const auto owner = r.scene_.prefab_instance_link(part_id)->instance_root_id;
            move(owner, .25f);
            require(matrix_equal(transform_for(part_id),
                glm::translate(glm::mat4(1),glm::vec3(.25f,0,0)) * part_before) &&
                matrix_equal(transform_for(unrelated_id), unrelated_before), "Moving a root did not move its parts independently");
            const auto part_after_root = transform_for(part_id);
            move(part_id, .25f);
            require(matrix_equal(transform_for(part_id),
                glm::translate(glm::mat4(1),glm::vec3(.25f,0,0)) * part_after_root) &&
                matrix_equal(transform_for(unrelated_id), unrelated_before), "Moving one part affected another instance");
            const auto* root = r.scene_.game_object(s.second_model);
            const auto source_root = root->children().front();
            const auto pivot = r.scene_.game_object(source_root)->children().front();
            const auto child = r.scene_.game_object(pivot)->children().front();
            auto context = e.command_context();
            require(e.command_stack_.undo(context).success && !r.scene_.game_object(child),
                "Undo left part of the second model tree");
            require(e.command_stack_.redo(context).success && r.scene_.game_object(child),
                "Redo did not restore the second model's original IDs");
            const auto saved = r.project_context_.assets_root / "PlacementSaved.scene";
            auto* moved = r.scene_.game_object(child)->component<TransformComponent>();
            moved->local_transform().position.x += .25f;
            r.scene_.notify_game_object_changed(child);
            const auto local_position = moved->local_transform().position;
            require(r.scene_.save_to_file(saved) && r.scene_.load_from_file(saved),
                "Could not save/reopen generated model Scene");
            const auto* link = r.scene_.prefab_instance_link(child);
            require(link && link->source_prefab && link->instance_root_id == s.second_model &&
                !link->missing_prefab && r.scene_.game_object(child)->parent_id() == pivot &&
                r.scene_.game_object(child)->component<TransformComponent>()->local_transform().position == local_position &&
                r.scene_.game_object(child)->component<MeshRendererComponent>()->embedded_model()->slots.size() == 2,
                "Save/reopen did not restore model identity, hierarchy or baseline");
            r.imgui_layer_.set_scene(&r.scene_, saved);
            s.duplicate = child;
            s.phase = 4;
            return;
        }
        if (s.phase == 4 && ready(4)) {
            require(draw_instances == 2 * s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Reopened instance did not render with shared geometry");
            auto context = e.command_context();
            const auto* renderer = r.scene_.embedded_model_renderer(s.duplicate);
            const auto& binding = *renderer->embedded_model();
            const editor::InspectorResourceTarget target{context.command_scope(), s.duplicate,
                editor::InspectorResourceKind::Material, binding.slots.front().slot_id,
                renderer->embedded_request_generation(), r.scene_.asset_manager().artifact_registry_generation()};
            const auto result = editor::InspectorResourceController::choose(r.scene_, e.command_stack_, e.edit_session_,
                context, target, s.config.at("override_material_uuid").get<std::string>(), true);
            require(result.command.changed(), "Could not bind the generated material slot: " + result.command.error);
            s.phase = 6;
            return;
        }
        if (s.phase == 6 && ready(4)) {
            const auto& models = r.render_scene_data().models;
            const auto edited = std::ranges::find(models, s.duplicate, &ModelRenderProxy::game_object_id);
            const auto& range = edited->mesh_ranges.front();
            const auto* override = find_model_render_material_override(edited->embedded_materials,
                range.mesh_ref.uuid, range.submesh_index);
            require(override && override->reference.uuid == s.config.at("override_material_uuid").get<std::string>() &&
                override->surface->base_color.r > .75f && std::ranges::count_if(models,
                    [](const auto& model) { return model.embedded_materials != nullptr; }) == 1,
                "The material override did not reach exactly one renderer");
            require(commands > s.old_commands && draw_instances == 2 * s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "The material slot did not split its draw batch with shared GPU geometry");
            s.override_commands = commands;
            auto changed = *r.scene_.asset_manager().loaded_material_asset(override->reference.uuid);
            changed.material.base_color.r = .4f;
            require(r.scene_.asset_manager().register_material_asset(changed) != nullptr, "Shared material preview failed");
            s.phase = 7;
            return;
        }
        if (s.phase == 7 && ready(4)) {
            const auto& models = r.render_scene_data().models;
            const auto edited = std::ranges::find(models, s.duplicate, &ModelRenderProxy::game_object_id);
            const auto& range = edited->mesh_ranges.front();
            const auto* override = find_model_render_material_override(edited->embedded_materials,
                range.mesh_ref.uuid, range.submesh_index);
            require(override && std::abs(override->surface->base_color.r - .4f) < 1e-5f,
                "Shared Material generation did not refresh the authored slot");
            auto context = e.command_context();
            require(e.command_stack_.undo(context).success, "Material override Undo failed");
            s.phase = 8;
            return;
        }
        if (s.phase == 8 && ready(4)) {
            require(commands == s.old_commands && draw_instances == 2 * s.old_draw_instances &&
                r.gpu_mesh_cache_.statistics().upload_count == s.old_uploads,
                "Undo did not resume inherited rendering and rejoin the original batch");
            VkPhysicalDeviceProperties gpu{};
            vkGetPhysicalDeviceProperties(r.context_->physical_device(), &gpu);
            finish({{"pass",true},{"gpu",gpu.deviceName},{"legacy_draws",s.old_draws},
                {"two_prefab_draws",draws},{"mesh_uploads",s.old_uploads},
                {"legacy_geometry_commands",s.old_commands},{"two_prefab_geometry_commands",commands},
                {"overridden_geometry_commands",s.override_commands},
                {"legacy_draw_instances",s.old_draw_instances},{"two_prefab_draw_instances",draw_instances},
                {"converted_draw_instances",s.converted_draw_instances},
                {"conversion_undo_redo_reused_ids",true},
                {"restored_part_id",s.duplicate.value()}});
        }
    } catch (const std::exception& error) {
        finish({{"pass",false},{"reason",error.what()},{"phase",s.phase},{"draws",draws},
            {"geometry_commands",commands},{"legacy_geometry_commands",s.old_commands},
            {"draw_instances",draw_instances},{"legacy_draw_instances",s.old_draw_instances}});
    }
}

void ResourceMaintenanceAcceptance::tick() {
    auto& s=*state_;auto& r=*s.renderer;
    if(s.done || r.project_closing_ || glfwWindowShouldClose(r.window_))return;
    if (s.model_prefab) { tick_model_prefab(); return; }
    auto& e=*r.imgui_layer_.editor_layer_;
    const auto tick_time=std::chrono::steady_clock::now();
    const auto interval_ms=s.last_tick==std::chrono::steady_clock::time_point{}?0.:
        std::chrono::duration<double,std::milli>(tick_time-s.last_tick).count();
    s.last_tick=tick_time;++s.driver_frame;
    const auto observed_frame=s.profiler_run?s.driver_frame:fd::state.frame_id;
    if(s.profiler_run) {
        const auto peak=[&](const char* name,uint64_t value){s.peaks[name]=std::max(s.peaks.value(name,uint64_t{}),value);};
        const auto admission=core::resource_work_admission()->statistics();
        peak("running",admission.running);peak("granted",admission.granted);peak("queued",admission.queued);
        if(s.audit_start_ns) {
            static constexpr std::array active_names{"model_running","texture_running","preview_running"};
            static constexpr std::array queued_names{"model_gate_queued","texture_gate_queued","preview_gate_queued"};
            for(size_t i=0;i<active_names.size();++i){peak(active_names[i],admission.category_running[i]);peak(queued_names[i],admission.category_queued[i]);}
            peak("model_oldest_microseconds",uint64_t(std::max(0.,r.resource_commit_budget_.previous().lanes[size_t(core::CommitLane::Model)].oldest_ms)*1000));
            peak("texture_oldest_microseconds",uint64_t(std::max(0.,r.resource_commit_budget_.previous().lanes[size_t(core::CommitLane::Texture)].oldest_ms)*1000));
            peak("preview_oldest_microseconds",uint64_t(std::max(0.,r.resource_commit_budget_.previous().lanes[size_t(core::CommitLane::Preview)].oldest_ms)*1000));
            peak("gate_cancelled_queued",admission.cancelled_queued);peak("gate_cancelled_running",admission.cancelled_running);
        }
        peak("descriptors",admission.descriptor_bytes);peak("working_estimate",admission.reserved_working_bytes);
        const auto preview=e.asset_preview_session_.service()?e.asset_preview_session_.service()->stats():editor::preview::AssetPreviewServiceStats{};
        peak("preview_queue",preview.queued);peak("preview_queue_bytes",preview.queued_bytes);
        peak("preview_completion_bytes",preview.cpu_completion_bytes);peak("preview_retained",preview.retained_cpu_bytes);
        peak("upload_requests",r.gpu_upload_queue_->pending_upload_count());
        const auto& commit=r.resource_commit_budget_.previous();uint64_t awaiting=0;
        static constexpr std::array lane_names{"texture","model","preview","upload"};
        static constexpr std::array awaiting_names{"awaiting_texture","awaiting_model","awaiting_preview","awaiting_upload"};
        static constexpr std::array bytes_names{"awaiting_texture_alias_bytes","awaiting_model_alias_bytes","awaiting_preview_alias_bytes","awaiting_upload_alias_bytes"};
        static constexpr std::array unknown_names{"texture_bytes_unknown_observed","model_bytes_unknown_observed","preview_bytes_unknown_observed","upload_bytes_unknown_observed"};
        static_assert(lane_names.size()==size_t(core::CommitLane::Count));
        for(size_t index=0;index<commit.lanes.size();++index){
            const auto& lane=commit.lanes[index];awaiting+=lane.awaiting;
            peak(awaiting_names[index],lane.awaiting);
            // Upload has no independently published retained-byte gauge. Never
            // add its UINT64_MAX N/A sentinel, or sum aliased owner coverage as
            // though it were total physical memory. Keep each lane separate.
            if(lane.awaiting_bytes==UINT64_MAX)s.peaks[unknown_names[index]]=true;
            else peak(bytes_names[index],lane.awaiting_bytes);
            peak("commit_oldest_microseconds",uint64_t(std::max(0.,lane.oldest_ms)*1000));
            peak("commit_backpressured",lane.backpressured);peak("commit_overruns_per_frame",lane.overruns);
            if(lane.max_step_ms>0 && uint64_t(lane.max_step_ms*1000)>=s.peaks.value("commit_max_step_microseconds",uint64_t{})){
                s.peaks["commit_max_step_lane"]=lane_names[index];
                s.peaks["commit_max_step_reason"]=lane.overrun_reason<core::CommitReason::Count?
                    Json(core::commit_reason_names[size_t(lane.overrun_reason)]):Json(nullptr);
            }
            peak("commit_max_step_microseconds",uint64_t(std::max(0.,lane.max_step_ms)*1000));
        }
        peak("awaiting_commit",awaiting);s.peaks["awaiting_alias_bytes"]=nullptr;
        peak("commit_microseconds",uint64_t(std::max(0.,commit.cpu_ms)*1000));peak("commit_steps",commit.steps);
    }
    const auto require=[](bool ok,const std::string& error){if(!ok)throw std::runtime_error(error);};
    const auto emit=[](Json value){SENTWIN_TRACE("RESOURCE_ACCEPTANCE_JSON {}",value.dump());};
    const auto begin=[&](std::string label,int phase,int next,size_t samples=300) {
        s.label=std::move(label);s.phase=phase;s.next=next;s.stable=0;s.phase_started=std::chrono::steady_clock::now();
        s.ids.clear();s.sums.fill(0);s.maximum.fill(0);s.skipped=0;s.sample_limit=samples;
        s.measured.reset();s.span_count=0;s.measured_stages.fill(false);s.measured_loaded=phase==302;
        s.interval_elapsed_ms=s.measurement_wall_ms=0;
        s.export_started=s.export_finished=false;
        emit({{"event","phase"},{"name",s.label},{"frame",fd::state.frame_id}});
    };
    const auto quiet=[&](bool require_registry_idle=true) {
        const auto mesh=r.gpu_mesh_cache_.statistics();const auto texture=r.texture_system_.statistics();
        const auto& registry=r.scene_.asset_manager().registry_maintenance_status();
        const auto chunks=r.visibility_system_.chunk_residency_manager().statistics();
        return !chunks.queued_for_read && !chunks.reading_artifact && !chunks.ready_for_upload && !chunks.uploading &&
            !mesh.retired_entries && !texture.retired_textures &&
            r.pending_asset_loads_.empty() && r.pending_model_uploads_.empty() && r.pending_chunk_cleanup_.empty() &&
            !r.gpu_upload_queue_->pending_upload_count() && !mesh.pending_ticket_count && !texture.pending_uploads &&
            !texture.residency.pending_count && (!require_registry_idle || (!registry.checking && !registry.saving));
    };
    // The existing empty Scene still draws its background/grid. Model draws,
    // not total draw calls, must return to zero; do not alter those effects.
    const auto empty=[&](bool require_registry_idle=true) {return r.scene_.model_instances().empty() && r.scene_.extract_render_data().models.empty() &&
        !fd::state.counters[size_t(fd::Counter::ModelDrawCalls)] && quiet(require_registry_idle);};
    const auto loaded=[&] {
        return r.scene_.model_instances().size()==s.target_models && r.scene_frame_draw_calls_>0 &&
            std::all_of(r.scene_.model_instances().begin(),r.scene_.model_instances().end(),[](const auto& m){return m && m->render_ready();}) && quiet();
    };
    const auto demand_audit_textures=[&] {
        // These are existing registered disk Artifacts, not injected decoded payloads.
        for(const auto& id:s.config.at("audit_textures")) {
            const auto image=r.texture_system_.request_ui_image(AssetHandle{id.get<std::string>()});
            using ImageState=rhi::vulkan::VulkanUiTextureState;
            require(image.state!=ImageState::Failed&&image.state!=ImageState::Missing,"Audit Texture Artifact missing or invalid");
        }
    };
    const auto place=[&](int index) {
        auto snapshot=r.scene_.make_game_object_snapshot(GameObjectSnapshotKind::Model);const auto& row=s.config.at("models").at(index);
        snapshot.name="Acceptance "+std::to_string(index);snapshot.model->model_ref.uuid=row.at("model_uuid");
        snapshot.transform.scale=glm::vec3(row.at("scale").get<float>());
        const auto& p=row.at("position");snapshot.transform.position={p[0].get<float>(),p[1].get<float>(),p[2].get<float>()};
        auto context=e.command_context();const auto result=e.hierarchy_controller_.create(r.scene_,e.selection_,e.command_stack_,context,snapshot);
        require(result.success,"Create command: "+result.error);r.scene_.queue_restored_model_runtime(snapshot.id);s.current=snapshot.id;
        s.target_models=1;begin("loading_"+std::to_string(index),4,0);
    };
    const auto erase=[&](const GameObjectId& id) {
        auto context=e.command_context();const auto result=e.hierarchy_controller_.erase(r.scene_,e.selection_,e.command_stack_,context,{id});
        require(result.success,"Delete command: "+result.error);
    };
    const auto switch_empty=[&](const char* name) {
        const auto scope=r.scene_.extract_render_data().extraction_scope;const auto path=r.project_context_.assets_root/name;
        require(r.scene_.load_from_file(path),"Load isolated empty Scene");r.imgui_layer_.set_scene(&r.scene_,path);
        require(r.scene_.extract_render_data().extraction_scope!=scope,"Scene switch retained scope");
        e.project_panel_.restore_session_directory(r.project_context_.assets_root/(s.previews?"models":"empty"));
    };
    const auto close=[&](bool pass,const std::string& reason) {
        emit({{"event","result"},{"pass",pass},{"reason",reason},{"frame",fd::state.frame_id},{"previews",s.previews},{"reopen",s.reopen}});
        s.done=true;
        // Test-only equivalent of choosing Don't Save: discard in-memory dirty
        // authoring state, never save either Scene file. Normal host close/drain follows.
        e.mark_scene_saved();glfwSetWindowShouldClose(r.window_,GLFW_TRUE);
    };
    const auto preview_stats=[](const auto& p) {return Json{
        {"entries",p.cache_entries},{"queued",p.queued},{"preparing",p.preparing},{"waiting",p.waiting},{"ready_for_gpu",p.ready_for_gpu},
        {"gpu_work",p.gpu_work_items},{"failed",p.failed},{"consumers",p.effective_consumers},{"queue_bytes",p.queued_bytes},
        {"preparing_bytes",p.preparation_reserved_bytes},{"retained_cpu_bytes",p.retained_cpu_bytes},{"gpu_work_bytes",p.gpu_in_flight_bytes},
        {"gpu_image_bytes",p.preview_gpu_bytes},{"preparations",p.preparation_starts},{"validations",p.full_geometry_validations},
        {"repeated_preparations",p.repeated_preparations},{"repeated_validations",p.repeated_full_validations},
        {"prepare_ms",p.worker_prepare_ms},{"validation_ms",p.validation_ms},{"cancelled",p.cancelled_requests},{"stale",p.stale_results},
        {"orphan_cpu",p.no_consumer_workers},{"orphan_gpu",p.no_consumer_gpu_work},{"suppressed",p.suppressed_admissions}};};
    const auto matrix_group=[&](int group) {
        s.preview_group=group;e.selection_.clear();e.project_panel_.clear_selection();
        e.inspector_panel_.hide_asset_preview(e.asset_preview_session_.service());
        if(group%3==2)e.project_panel_.select_asset(r.project_context_.assets_root/core::path_from_utf8(s.config.at("preview_models").at(0).get<std::string>()));
        e.project_panel_.restore_session_directory(r.project_context_.assets_root/(group%3==1?"large":"empty"));
        const char* labels[]{"A_empty_directory","B_large_directory","C_large_inspector","D_A_empty_directory","D_B_large_directory","D_C_large_inspector"};
        begin(labels[group],1,210);
    };
    try {
        require(std::chrono::steady_clock::now()-s.started<std::chrono::minutes(10),"Acceptance overall timeout");
        require(std::chrono::steady_clock::now()-s.phase_started<std::chrono::minutes(2),"Acceptance phase timeout: "+s.label);
        if(s.phase==0) {
            e.project_panel_.restore_session_directory(r.project_context_.assets_root/(s.previews?"models":"empty"));e.selection_.clear();
            VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(r.context_->physical_device(),&properties);
            emit({{"event","config"},{"gpu",properties.deviceName},{"preview_visible",s.previews},{"project_uuid",r.project_context_.project_uuid},
                {"scene_extent",{r.scene_targets_.extent().width,r.scene_targets_.extent().height}},{"models",s.config.at("models")}});
            if(s.profiler_run) {
                e.profiler_panel_.session.open=s.profiler_mode=="panel";
                emit({{"event","profiler_config"},{"mode",s.profiler_mode},{"capture",fd::capture_enabled.load()},
                    {"details",fd::detailed_capture_enabled.load()},{"panel",e.profiler_panel_.session.open},
                    {"warm_seconds",s.warm_seconds},{"sample_seconds",s.sample_seconds},
                    {"driver_timing","same frame-end interval stopwatch and scalar peak probes in all modes; not an uninstrumented engine baseline"},
                    {"driver_version",properties.driverVersion},{"device",properties.deviceID},{"vendor",properties.vendorID}});
            }
            if(s.preview_matrix) {
                require(s.config.contains("preview_models") && s.config.at("preview_models").size()>=2,"Preview matrix needs two existing large sources");
                const auto support=r.context_->query_swapchain_support(r.context_->physical_device());
                emit({{"event","preview_matrix_config"},{"warm_seconds",s.warm_seconds},{"sample_seconds",s.sample_seconds},
                    {"preview_models",s.config.at("preview_models")},{"available_present_modes",support.present_modes},
                    {"present_policy","Unchanged: prefer Mailbox, fallback FIFO"}});
                matrix_group(0);return;
            }
            if(!s.audit_mode.empty()){begin("audit_initial_idle",400,0);return;}
            begin(s.reopen?"reopened_empty":"initial_empty",1,s.reopen?90:s.upload_close?50:s.profiler_run?310:10);return;
        }
        if(s.phase==400) {
            s.stable=empty()?s.stable+1:0;if(s.stable<45)return;
            s.peaks=Json::object();s.audit_start_ns=fd::monotonic_nanoseconds();s.audit_work_frame=s.driver_frame;
            s.audit_upload_base=r.gpu_upload_queue_->statistics().submission_count;
            emit({{"event","audit_start"},{"mode",s.audit_mode},{"time_ns",s.audit_start_ns}});
            if(s.audit_mode=="mixed") {
                const auto root=r.project_context_.project_root;
                require(fs::is_regular_file(root/"AuditInput.fbx"),"Missing mixed-input fixture");
                e.project_panel_.restore_session_directory(r.project_context_.assets_root/"models");
                e.project_panel_.select_asset(r.project_context_.assets_root/"models/woman.fbx");
                e.project_panel_.import_model_asset_from_path(root/"AuditInput.fbx",r.project_context_.assets_root/"audit-imported");
                require(!e.project_panel_.active_import_source_.empty(),"No Model import started in mixed fixture");
                demand_audit_textures();
            }
            begin("audit_advance_competitors",401,0);return;
        }
        if(s.phase==401) {
            if(s.audit_mode=="mixed")demand_audit_textures();
            if(s.driver_frame-s.audit_work_frame<3)return;
            for(int i=0;i<4;++i){place(i);s.batch.push_back(s.current);}
            s.target_models=4;
            emit({{"event","audit_model_intents"},{"time_ns",fd::monotonic_nanoseconds()},{"count",s.target_models}});
            begin("audit_models",402,0);return;
        }
        if(s.phase==402) {
            if(s.audit_mode=="mixed")demand_audit_textures();
            if(s.audit_mode=="cancel") {
                const auto gpu=r.gpu_upload_queue_->statistics();const auto mesh=r.gpu_mesh_cache_.statistics();
                if(r.pending_model_uploads_.empty()||!mesh.pending_ticket_count||gpu.submission_count<=s.audit_upload_base)return;
                size_t deferred=0;Json cpu=Json::object();
                for(const auto& load:r.pending_asset_loads_){
                    if(load->deferred_request)++deferred;
                    else if(const auto ticket=load->job->ticket()){
                        const std::string name=assets::asset_load_state_name(ticket->state());cpu[name]=cpu.value(name,0u)+1u;
                    }
                }
                emit({{"event","audit_cancel"},{"time_ns",fd::monotonic_nanoseconds()},{"deferred_model_intents",deferred},
                    {"model_cpu_states",cpu},{"model_upload_plans",r.pending_model_uploads_.size()},
                    {"mesh_pending_tickets",mesh.pending_ticket_count},{"submitted_batches_since_start",gpu.submission_count-s.audit_upload_base},
                    {"upload_queue",r.gpu_upload_queue_->pending_upload_count()}});
                s.cancel_started=std::chrono::steady_clock::now();switch_empty("EmptyB.scene");begin("audit_cancel_drain",403,0);return;
            }
            if(!loaded()||!e.project_panel_.active_import_source_.empty())return;
            if(s.audit_mode=="mixed") {
                require(e.project_panel_.last_import_status_=="Completed","Mixed Model Import did not complete");
                const auto p=e.asset_preview_session_.service()->stats();
                if(p.queued||p.preparing||p.cpu_completion_count||p.ready_for_gpu||p.preview_in_flight)return;
            }
            emit({{"event","audit_loaded"},{"time_ns",fd::monotonic_nanoseconds()},{"models",r.scene_.model_instances().size()},{"draws",r.scene_frame_draw_calls_}});
            begin("audit_export",404,0);return;
        }
        if(s.phase==403) {
            if(!empty(false))return;
            emit({{"event","audit_cancel_drained"},{"time_ns",fd::monotonic_nanoseconds()},
                {"scene_quiet_ms",std::chrono::duration<double,std::milli>(tick_time-s.cancel_started).count()}});
            begin("audit_export",404,0);return;
        }
        if(s.phase==404) {
            if(!s.export_started) {
                emit({{"event","audit_peaks"},{"stats",s.peaks}});
                s.export_started=true;
                require(s.exporter.start(r.project_context_.project_root/("profiler-audit-"+s.audit_mode+".json"),fd::freeze_capture()),"Audit export did not start");return;
            }
            const auto result=s.exporter.poll();if(!result)return;
            require(*result==fd::CaptureExportResult::Saved,"Audit export failed");close(true,"Resource admission audit capture completed");return;
        }
        if(s.phase==1) {
            if(s.profiler_run&&s.cancel_started!=std::chrono::steady_clock::time_point{}&&empty(false)) {
                emit({{"event","cancel_to_scene_steady"},{"milliseconds",std::chrono::duration<double,std::milli>(tick_time-s.cancel_started).count()},
                    {"definition","first observed Scene demand/jobs/plans/chunks, upload tickets and retirement quiet; excludes retained Project warm cache and unrelated Registry verifier"}});
                s.cancel_started={};
            }
            if(s.preview_matrix && fd::state.frame_id%120==0)emit({{"event","measurement_gate"},{"name",s.label},
                {"focused",glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0},{"iconified",glfwGetWindowAttrib(r.window_,GLFW_ICONIFIED)!=0},
                {"scene_idle",empty()},{"registry_checking",r.scene_.asset_manager().registry_maintenance_status().checking},
                {"preview",preview_stats(e.asset_preview_session_.service()->stats())}});
            if(s.preview_matrix) {
                const auto expected_directory=r.project_context_.assets_root/(s.preview_group%3==1?"large":"empty");
                const auto expected_selection=s.preview_group%3==2?r.project_context_.assets_root/core::path_from_utf8(s.config.at("preview_models").at(0).get<std::string>()):fs::path{};
                if(e.project_panel_.panel_state().current_directory.lexically_normal()!=expected_directory.lexically_normal() ||
                    e.project_panel_.selected_asset_path().lexically_normal()!=expected_selection.lexically_normal()) {
                    emit({{"event","view_state_restored"},{"name",s.label},
                        {"actual_directory",core::path_to_utf8(e.project_panel_.panel_state().current_directory)},
                        {"actual_selection",core::path_to_utf8(e.project_panel_.selected_asset_path())}});
                    matrix_group(s.preview_group);return;
                }
            }
            if(s.preview_matrix && s.config.contains("preview_required_focus") &&
                (glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0)!=s.config.at("preview_required_focus").get<bool>()) {
                s.stable=0;return;
            }
            s.stable=empty()?s.stable+1:0;
            if(s.stable>=90) {
                if((s.preview_matrix||s.profiler_run) && std::chrono::duration<double>(std::chrono::steady_clock::now()-s.phase_started).count()<s.warm_seconds)return;
                const auto c=r.visibility_system_.chunk_residency_manager().statistics();
                if(c.queued_for_read || c.reading_artifact || c.ready_for_upload || c.uploading){s.stable=0;return;}
                // Warm visible Project work before measuring; do not mistake
                // Scene-idle for Preview-idle. This explicit scan is outside
                // the measured frame-id set, not an added production poll.
                const auto preview=e.asset_preview_session_.service()->stats();
                if(preview.queued || preview.preparing || preview.ready_for_gpu || preview.preview_in_flight){s.stable=0;return;}
                if(s.preview_matrix) {
                    const auto diagnostics=e.asset_preview_session_.service()->request_diagnostics();size_t visible=0;
                    for(const auto& row:diagnostics)if(row.consumers && row.key.preview_settings_generation==uint64_t(s.preview_group%3==2?2:1))++visible;
                    const bool expected=s.preview_group%3==0?preview.effective_consumers==0:visible>=size_t(s.preview_group%3==1?2:1);
                    if(!expected)emit({{"event","unexpected_demand"},{"name",s.label},{"preview",preview_stats(preview)},
                        {"directory",core::path_to_utf8(e.project_panel_.panel_state().current_directory)},
                        {"selection",core::path_to_utf8(e.project_panel_.selected_asset_path())},{"visible_keys",visible}});
                    require(expected,"Expected real Project/Inspector demand not visible");
                    s.preview_before=preview;
                    s.sample_focused=glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0;
                    s.sample_iconified=glfwGetWindowAttrib(r.window_,GLFW_ICONIFIED)!=0;
                }
                begin(s.label,2,s.next,s.sample_limit);
            }return;
        }
        if(s.phase==2||s.phase==302) {
            if(!s.ids.empty() && s.ids.back()==observed_frame)return;
            if(s.profiler_run) {
                const bool focused=glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0;
                const bool iconified=glfwGetWindowAttrib(r.window_,GLFW_ICONIFIED)!=0;
                if(s.ids.empty()){s.sample_focused=focused;s.sample_iconified=iconified;}
                require(focused==s.sample_focused && iconified==s.sample_iconified,"Window focus/minimize changed inside Profiler sample; sample invalid");
            }
            // Once the warm-up gate passed, periodic Registry/Preview maintenance
            // is part of the measured workload, not a reason to stretch a 10s
            // interval until only its cheapest frames remain. Preserve the old
            // strict steady gate for the original maintenance-only driver.
            const bool profiler_scene_ready=s.measured_loaded?
                r.scene_.model_instances().size()==s.target_models && r.scene_frame_draw_calls_>0 &&
                    std::all_of(r.scene_.model_instances().begin(),r.scene_.model_instances().end(),[](const auto& m){return m&&m->render_ready();}):
                r.scene_.model_instances().empty() && r.scene_.extract_render_data().models.empty();
            if(!(s.profiler_run?profiler_scene_ready:(s.measured_loaded?loaded():empty())) ||
                (s.profiler_run?(fd::state.flags&fd::Resize)!=0:fd::state.flags!=fd::Stable) || (s.preview_matrix &&
                ((glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0)!=s.sample_focused ||
                 (glfwGetWindowAttrib(r.window_,GLFW_ICONIFIED)!=0)!=s.sample_iconified))) {
                if(s.preview_matrix) {
                    emit({{"event","sample_reset"},{"name",s.label},{"discarded_frames",s.ids.size()},{"reason","Scene/background/resize/window state changed; restart continuous interval"}});
                    begin(s.label,1,s.next,s.sample_limit);
                }else ++s.skipped;
                return;
            }
            const auto& d=r.visibility_system_.statistics().demand;
            if(!s.measured_loaded)require(!d.active_demand_meshes && !d.chunk_candidates && !d.scene_sources && !d.pending_sources && !d.preload_sources,"Deleted model still produces Chunk demand");
            const auto c=[&](fd::Counter name){return fd::state.counters[size_t(name)];};
            require(c(fd::Counter::MeshStatisticsVisit)==0 && c(fd::Counter::MeshUploadCompleteCalls)==0 && c(fd::Counter::MeshUploadChunkVisit)==0,"Steady light Mesh queries poll history");
            require(c(fd::Counter::CpuStatisticsVisit)==0 && c(fd::Counter::CpuBudgetVisit)<=64 &&
                c(fd::Counter::PreviewStatisticsVisit)==0 && c(fd::Counter::PreviewBudgetVisit)<=64 &&
                c(fd::Counter::PendingCleanupVisit)<=64,"CPU/Preview/cleanup maintenance exceeded actual check bounds");
            require(c(fd::Counter::MeshBudgetVisit)<=64 && c(fd::Counter::MeshRetirementVisit)<=64 && c(fd::Counter::TextureResetVisit)==0 &&
                c(fd::Counter::TextureStatisticsVisit)==0 && c(fd::Counter::TextureUpdateVisit)<=128 && c(fd::Counter::TextureReadyVisit)<=16 && c(fd::Counter::TextureBudgetVisit)<=64 &&
                c(fd::Counter::TextureUploadVisit)<=64 && c(fd::Counter::TextureRetirementVisit)<=64 && c(fd::Counter::TextureDescriptorVisit)<=64,"Maintenance work exceeded per-stage bound");
            for(size_t i=0;i<s.sums.size();++i){s.sums[i]+=fd::state.counters[i];s.maximum[i]=std::max(s.maximum[i],fd::state.counters[i]);}
            if(s.ids.size()<16384)s.ids.push_back(observed_frame);else ++s.observed_dropped;
            if(s.profiler_run) {
                std::array<double,fd::stage_count> stages{};
                double host_span=interval_ms;
                if(fd::state.active&&fd::host_history.size){const auto& completed=fd::host_history.at(fd::host_history.size-1);
                    if(!completed.valid){++s.skipped;return;}
                    if(completed.valid){stages=completed.exclusive;host_span=completed.host_span_ms;
                        const auto slot=s.span_count++%s.spans.size();s.spans[slot]=completed.host_span_ms;
                        s.waits[slot]=stages[size_t(fd::Stage::GpuWait)]+stages[size_t(fd::Stage::FrameFenceWait)]+
                            stages[size_t(fd::Stage::ImageFenceWait)]+stages[size_t(fd::Stage::Acquire)];
                        s.presents[slot]=stages[size_t(fd::Stage::Present)];s.throttles[slot]=stages[size_t(fd::Stage::IntentionalThrottle)];
                        s.nonwaiting[slot]=std::max(0.,completed.host_span_ms-s.waits[slot]-s.presents[slot]-s.throttles[slot]);
                        for(size_t i=0;i<stages.size();++i)s.measured_stages[i]=s.measured_stages[i]||completed.recorded[i];}}
                s.intervals[s.measured.frames%s.intervals.size()]=interval_ms;
                s.interval_elapsed_ms+=interval_ms;
                // Residual CPU time belongs to the completed Host span, not to
                // the next frame-end interval (whose length can differ).
                s.measured.record(host_span,stages,fd::state.counters,observed_frame);
            }
            if((s.preview_matrix||s.profiler_run)?std::chrono::duration<double>(std::chrono::steady_clock::now()-s.phase_started).count()>=s.sample_seconds:s.ids.size()>=s.sample_limit) {
                s.measurement_wall_ms=std::chrono::duration<double,std::milli>(tick_time-s.phase_started).count();
                s.phase=(s.preview_matrix||s.profiler_run)?204:3;s.measurement_drain_frames=0;
            }return;
        }
        // Read normal timestamp slots after four unmeasured frames; no GPU wait.
        if(s.phase==204){if(++s.measurement_drain_frames<4)return;s.phase=3;}
        if(s.phase==3) {
            if(s.profiler_run) {
                const auto triple=[](const fd::Summary& v)->Json{return v.valid?Json{{"p50",v.p50},{"p95",v.p95},{"max",v.maximum},{"samples",v.samples}}:Json(nullptr);};
                if(!s.export_started) {
                    Json stages=Json::object();for(size_t i=0;i<fd::stage_count;++i)
                        stages[fd::stage_names[i]]=s.measured_stages[i]?triple(s.measured.summary(i+1)):Json(nullptr);
                    const auto count=std::min<uint64_t>(s.span_count,s.spans.size());
                    const auto summarize=[](auto values,uint64_t samples)->Json {
                        if(!samples)return nullptr;std::sort(values.begin(),values.begin()+samples);
                        return {{"p50",values[size_t(std::ceil(samples*.5))-1]},{"p95",values[size_t(std::ceil(samples*.95))-1]},
                            {"max",values[samples-1]},{"samples",samples}};
                    };
                    const auto tasks=fd::task_light_metrics();
                    emit({{"event","profiler_measurement"},{"name",s.label},{"mode",s.profiler_mode},
                        {"frame_end_interval_ms",summarize(s.intervals,s.measured.size)},{"total_frames",s.measured.frames},
                        {"frame_end_interval_total_ms",s.interval_elapsed_ms},{"measurement_wall_ms",s.measurement_wall_ms},{"skipped_frames",s.skipped},
                        {"window_frames",s.measured.size},{"window_kind","last bounded 1024 observations within fixed 10s interval"},
                        {"host_span_ms",summarize(s.spans,count)},{"gpu_wait_cpu_ms",summarize(s.waits,count)},
                        {"nonwaiting_host_wall_ms",summarize(s.nonwaiting,count)},
                        {"present_cpu_ms",s.measured_stages[size_t(fd::Stage::Present)]?summarize(s.presents,count):Json(nullptr)},
                        {"intentional_throttle_ms",s.measured_stages[size_t(fd::Stage::IntentionalThrottle)]?summarize(s.throttles,count):Json(nullptr)},
                        {"stages",stages},{"process_peaks_so_far",s.peaks},{"dropped_events",tasks.dropped},
                        {"producer_overflow",tasks.producer_overflow},{"recorder_faults",tasks.faults},{"driver_dropped_ids",s.observed_dropped}});
                    s.export_started=true;
                    if(fd::capture_enabled.load()) {
                        const auto path=r.project_context_.project_root/("profiler-"+s.profiler_mode+"-"+s.label+".json");
                        require(s.exporter.start(path,fd::freeze_capture()),"Capture export did not start");return;
                    }s.export_finished=true;
                }
                if(!s.export_finished){const auto result=s.exporter.poll();if(!result)return;
                    require(*result==fd::CaptureExportResult::Saved,"Capture export failed");s.export_finished=true;}
            }
            const auto mesh=r.gpu_mesh_cache_.statistics();require(mesh.accounting_valid && r.gpu_mesh_cache_.debug_validate(),"Mesh incremental accounting mismatch");
            const auto pages=r.gpu_buffer_page_pool_.statistics();const auto texture=r.texture_system_.statistics();
            require(pages.used_bytes==mesh.recorded_allocation_bytes,"Paged fixture allocation/accounting mismatch");
            const auto chunks=r.visibility_system_.chunk_residency_manager().statistics();
            const auto detail=r.gpu_mesh_cache_.diagnostic_snapshot();
            const auto cpu=r.scene_.asset_manager().cpu_asset_cache_statistics();
            const auto preview=e.asset_preview_session_.service()->stats();
            if(s.preview_matrix) {
                require(preview.preparation_starts==s.preview_before.preparation_starts && preview.full_geometry_validations==s.preview_before.full_geometry_validations,
                    "Steady visible Key restarted preparation or geometry validation");
                Json requests=Json::array();
                for(const auto& row:e.asset_preview_session_.service()->request_diagnostics())requests.push_back({
                    {"asset_uuid",row.key.asset_uuid},{"artifact_generation",row.key.artifact_generation},{"settings",row.key.preview_settings_generation},
                    {"size",{row.key.width,row.key.height}},{"generation",row.generation},{"state",editor::preview::asset_preview_state_name(row.state)},
                    {"error_type",static_cast<int>(row.error.type)},{"recovery",static_cast<int>(row.error.recovery)},{"reason",row.error.trace_detail},
                    {"consumers",row.consumers},{"preparations",row.preparations},{"validations",row.validations},{"retries",row.retries},
                    {"schedule_reason",row.schedule_reason},{"prepare_ms",row.preparation_ms},{"validation_ms",row.validation_ms}});
                const auto gpu=r.model_preview_gpu_->statistics();
                emit({{"event","preview_measurement"},{"name",s.label},{"before",preview_stats(s.preview_before)},{"after",preview_stats(preview)},
                    {"requests",requests},{"gpu_geometry_bytes",gpu.gpu_geometry_bytes},{"gpu_images_bytes",gpu.gpu_image_bytes},
                    {"gpu_retired",r.model_preview_gpu_->retired_count()},{"gpu_validations",gpu.full_geometry_validations},
                    {"scene_jobs",r.pending_asset_loads_.size()},{"scene_upload_plans",r.pending_model_uploads_.size()},
                    {"upload_queue",r.gpu_upload_queue_->pending_upload_count()},{"elapsed_seconds",std::chrono::duration<double>(std::chrono::steady_clock::now()-s.phase_started).count()}});
            }
            int width=0,height=0;float dpi_x=0,dpi_y=0;glfwGetFramebufferSize(r.window_,&width,&height);glfwGetWindowContentScale(r.window_,&dpi_x,&dpi_y);
            Json sums=Json::object(),maximum=Json::object();
            for(size_t i=0;i<fd::record_counter_names.size();++i){const auto n=size_t(fd::Counter::SceneModelPass)+i;sums[fd::record_counter_names[i]]=s.sums[n];maximum[fd::record_counter_names[i]]=s.maximum[n];}
            emit({{"event","measurement"},{"name",s.label},{"frame_ids",s.ids},{"skipped",s.skipped},{"counter_sum",sums},{"counter_max",maximum},
                {"scene_models",r.scene_.extract_render_data().models.size()},{"bound_models",r.render_scene_data().models.size()},
                {"total_draw_calls",r.frame_draw_calls_},{"layout",{{"framebuffer",{width,height}},{"dpi",{dpi_x,dpi_y}},
                    {"focused",s.preview_matrix?s.sample_focused:glfwGetWindowAttrib(r.window_,GLFW_FOCUSED)!=0},
                    {"iconified",s.preview_matrix?s.sample_iconified:glfwGetWindowAttrib(r.window_,GLFW_ICONIFIED)!=0},
                    {"scene_extent",{r.scene_targets_.extent().width,r.scene_targets_.extent().height}},
                    {"game_extent",{r.game_targets_.extent().width,r.game_targets_.extent().height}},
                    {"camera",{r.performance_camera_position_.x,r.performance_camera_position_.y,r.performance_camera_position_.z,r.performance_camera_yaw_,r.performance_camera_pitch_}}}},
                {"mesh_entries",mesh.active_entries},{"mesh_retired",mesh.retired_entries},{"mesh_recorded_bytes",mesh.recorded_allocation_bytes},{"mesh_tickets",mesh.pending_ticket_count},
                {"page_used",pages.used_bytes},{"page_allocated",pages.allocated_bytes},{"texture_entries",texture.gpu_cache_entries},{"texture_bytes",texture.residency.resident_bytes},
                {"texture_retired",texture.retired_textures},{"cpu_bytes",cpu.resident_bytes},{"cleanup_pending",r.pending_chunk_cleanup_.size()},
                {"chunk_states",{{"unloaded",chunks.unloaded},{"reading",chunks.reading_artifact},{"queued",chunks.queued_for_read},{"ready",chunks.ready_for_upload},{"uploading",chunks.uploading},
                    {"resident",chunks.resident},{"resident_bytes",chunks.resident_bytes},{"failed",chunks.failed},{"references",chunks.reference_count}}},
                {"gpu_chunk_states",{{"unloaded",detail.unloaded_chunks},{"pending_tickets",detail.incomplete_tickets},{"recorded_bytes",detail.recorded_allocation_bytes}}},
                {"texture_references",texture.residency.reference_count},{"texture_jobs",texture.residency.artifact_jobs},{"texture_cancelling",texture.residency.cancellation_requested_jobs},
                {"instance_owners",r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Instance)},
                {"pending_owners",r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::PendingUpload)},
                {"inflight_owners",r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::RendererInFlight)},
                {"warm_owners",r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::CacheWarm)},
                {"preview_owners",r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Preview)},
                {"preview",{{"entries",preview.cache_entries},{"queued",preview.queued},{"preparing",preview.preparing},{"gpu_pending",preview.preview_in_flight},{"failed",preview.failed}}},
                {"scene_extent",{r.scene_targets_.extent().width,r.scene_targets_.extent().height}}});
            if(!s.measured_loaded)require(!r.render_scene_data().models.size() && !r.model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Instance),"Empty Scene retains model binding/instance owner");
            s.phase=s.next;
        }
        if(s.phase==310){e.project_panel_.restore_session_directory(r.project_context_.assets_root/"large");begin("large_model_preview",1,311);return;}
        if(s.phase==311){e.project_panel_.restore_session_directory(r.project_context_.assets_root/"empty");begin("preview_released",1,10);return;}
        if(s.phase==10){
            if(s.profiler_run){for(int i=0;i<4;++i){place(i);s.batch.push_back(s.current);}s.target_models=4;s.loaded_next=13;return;}
            place(s.round);s.loaded_next=11;return;}
        if(s.phase==13){begin("concurrent_resources_warm",303,14);return;}
        if(s.phase==303){
            if(!loaded()){s.stable=0;s.phase_started=tick_time;return;}
            if(std::chrono::duration<double>(tick_time-s.phase_started).count()<s.warm_seconds)return;
            begin("concurrent_resources_loaded",302,14);return;
        }
        if(s.phase==14){for(const auto& id:s.batch)erase(id);s.batch.clear();s.cancel_started=std::chrono::steady_clock::now();begin("after_batch_delete",1,20);return;}
        if(s.phase==210) {
            if(s.preview_group==2) {
                e.project_panel_.clear_selection();e.project_panel_.restore_session_directory(r.project_context_.assets_root/"empty");
                s.round=0;place(0);s.loaded_next=211;return;
            }
            if(s.preview_group==5){close(true,"Preview A/B/C and post-delete D_A/D_B/D_C stable; no preparation/validation loop");return;}
            matrix_group(s.preview_group+1);return;
        }
        if(s.phase==211) {
            erase(s.current);begin("matrix_delete_cleanup",212,0);return;
        }
        if(s.phase==212) {
            if(!empty())return;
            if(++s.round<4){place(s.round);s.loaded_next=211;return;}
            switch_empty("EmptyB.scene");matrix_group(3);return;
        }
        if(s.phase==4){s.stable=loaded()?s.stable+1:0;if(s.stable>=15)s.phase=s.loaded_next;else return;}
        if(s.phase==11){erase(s.current);begin("after_delete_"+std::to_string(s.round),1,12,180);return;}
        if(s.phase==12){if(++s.round<4){place(s.round);s.loaded_next=11;return;}s.phase=20;}
        if(s.phase==20){switch_empty("EmptyB.scene");begin("after_switch_empty_B",1,30);return;}
        if(s.phase==30){place(0);s.loaded_next=31;return;}
        if(s.phase==31){erase(s.current);begin("retire_before_undo",5,32);return;}
        if(s.phase==5){s.stable=empty()?s.stable+1:0;if(s.stable<30)return;e.undo_editor_command();s.target_models=1;s.loaded_next=32;begin("undo_reload",4,0);return;}
        if(s.phase==32){e.redo_editor_command();begin("after_redo",1,33,90);return;}
        if(s.phase==33){place(0);s.loaded_next=34;return;}
        if(s.phase==34){auto context=e.command_context();const auto result=e.hierarchy_controller_.duplicate(r.scene_,e.selection_,e.command_stack_,context,s.current);
            require(result.success,"Duplicate: "+result.error);s.duplicate=e.selection_.primary_id();s.target_models=2;s.loaded_next=35;begin("shared_loading",4,0);return;}
        if(s.phase==35){erase(s.current);s.target_models=1;s.current=s.duplicate;s.loaded_next=36;begin("shared_survivor",4,0);return;}
        if(s.phase==36){erase(s.duplicate);begin("after_undo_redo_shared",1,40);return;}
        if(s.phase==40){
            // Visible previews intentionally keep all four meshes warm/resident.
            // They cannot guarantee a new unfinished upload. The separate
            // non-preview/full and cold upload-close runs cover that boundary.
            if(s.previews){close(true,"Visible Preview A/B/C/D, delete, Scene switch, Undo/Redo and shared survivor passed; upload boundary covered by separate non-preview runs");return;}
            place(3);begin("upload_scene_switch",6,0);return;
        }
        if(s.phase==6 || s.phase==7) {
            const auto mesh=r.gpu_mesh_cache_.statistics();const auto pending=r.gpu_upload_queue_->pending_upload_count();
            if(!pending || !mesh.pending_ticket_count)return;
            if(s.phase==7 && !s.upload_seen){s.upload_seen=true;return;} // advance actual queue processing once before close
            emit({{"event","upload_boundary"},{"name",s.label},{"queue_pending",pending},{"mesh_tickets",mesh.pending_ticket_count},{"asset_jobs",r.pending_asset_loads_.size()},{"model_uploads",r.pending_model_uploads_.size()}});
            if(s.phase==6){s.cancel_started=std::chrono::steady_clock::now();switch_empty("EmptyA.scene");begin("after_upload_scene_switch",1,50,180);return;}
            close(true,"Fresh-process upload-time project close reached with real unfinished tickets");return;
        }
        // Existing warm reuse may complete before a frame-end observation.
        // Exercise upload-close in a separate cold process; never evict a live
        // cache or fake tickets to manufacture a shutdown boundary.
        if(s.phase==50){
            if(!s.upload_close){close(true,"A/B/C/D, actual draw/delete/retirement, Scene switch, command Undo/Redo, shared survivor and real upload-time Scene switch passed");return;}
            place(3);begin("upload_project_close",7,0);return;
        }
        if(s.phase==90){close(true,"Reopened isolated Project fast index/empty Scene stable");return;}
    }catch(const std::exception& error){SENTWIN_ERROR("Resource acceptance failed: {}",error.what());close(false,error.what());}
}
}
