#include "scene/LocalLightViewBuilder.h"
#include "scene/SpotShadowView.h"
#include "editor/LocalLightGizmoGeometry.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
#include <chrono>

using namespace sentwin::scene;
namespace {
void check(bool value, const char* reason) { if (!value) throw std::runtime_error(reason); }
LocalLightRenderData light(std::string id, glm::vec3 position = {0,0,-5}, float range = 1) {
    return {GameObjectId(std::move(id)), true, {{1,1,1},1,range},
        glm::translate(glm::mat4(1), position)};
}
}
int main() try {
    {
        auto spot=light("projection",{3,4,5},10);spot.kind=LocalLightKind::Spot;spot.spot_angles={20,60};
        const auto s=build_spot_shadow_view(spot);check(s.depth.valid,"Spot projection valid");
        const auto project=[&](glm::vec3 p){const auto q=s.depth.world_to_shadow*glm::vec4(p,1);return glm::vec3(q)/q.w;};
        const glm::vec3 origin(spot.world_transform[3]);
        check(glm::length(project(origin+glm::vec3(0,0,-s.near_plane))-glm::vec3(.5,.5,0))<2.e-4,"Spot near is ZO zero");
        check(glm::length(project(origin+glm::vec3(0,0,-s.far_plane))-glm::vec3(.5,.5,1))<2.e-4,"Spot far is ZO one");
        check(project(origin+glm::vec3(0,1,-5)).y<.5f,"Spot projection applies Vulkan Y flip once");
        check(project(origin+glm::vec3(4,0,-5)).x>1,"cone edge outside");
        spot.world_transform[0][0]=-2;check(build_spot_shadow_view(spot).depth.valid,"negative scale valid");
        spot.light.range=.001f;const auto tiny=build_spot_shadow_view(spot);check(tiny.depth.valid&&tiny.near_plane<tiny.far_plane,"tiny range stable");
        spot.world_transform[2]=glm::vec4(0);check(!build_spot_shadow_view(spot).depth.valid,"singular transform rejected");
        spot=light("nan");spot.kind=LocalLightKind::Spot;spot.spot_angles.y=std::numeric_limits<float>::infinity();check(!build_spot_shadow_view(spot).depth.valid,"nonfinite angle rejected");
    }
    LocalLightView view;
    view.valid = true; view.width = 640; view.height = 480;
    view.view_projection = glm::perspective(glm::radians(60.f), 4.f/3, .1f, 100.f);
    view.view_projection[1][1] *= -1;
    LocalLightViewBuilder builder;
    std::vector<LocalLightRenderData> lights{light("one")};
    check(builder.build(lights,1,1,view).header.x == 1, "visible light");
    const auto initial = builder.build(lights,1,1,view);
    check(builder.statistics().cache_hits == 1, "static cache hit");
    lights[0] = light("offscreen-overlap", {6,0,-5}, 3);
    check(builder.build(lights,1,2,view).header.x == 1, "sphere overlaps despite offscreen center");
    lights[0] = light("outside", {100,0,-5}, 1);
    check(builder.build(lights,1,3,view).header.x == 0 && builder.statistics().frustum_culled == 1, "frustum cull");
    lights[0] = light("behind", {0,0,5}, 1);
    check(builder.build(lights,1,4,view).header.x == 0, "behind cull");
    lights[0] = light("invalid"); lights[0].world_transform[0][0] = 0;
    check(builder.build(lights,1,5,view).header.x == 0 && builder.statistics().invalid == 1, "zero transform rejected");
    lights[0].world_transform[0][0] = -2;
    check(builder.build(lights,1,6,view).lights[0].position_range.w == 1, "mirrored scale does not scale range");
    lights[0].light.range = std::numeric_limits<float>::quiet_NaN();
    check(builder.build(lights,1,7,view).header.x == 0, "nan rejected");
    lights = {light("inactive")}; lights[0].active = false;
    check(builder.build(lights,1,8,view).header.x == 0 && builder.statistics().inactive == 1, "inactive omitted");
    auto invalid_view = view; invalid_view.width = 0;
    check(builder.build(lights,1,9,invalid_view).header.x == 0 && !builder.statistics().view_valid, "zero extent");
    invalid_view = view; invalid_view.view_projection = glm::mat4(0);
    check(builder.build(lights,1,10,invalid_view).header.x == 0 && !builder.statistics().view_valid, "singular view");
    invalid_view = view; invalid_view.camera_position.x = std::numeric_limits<float>::infinity();
    check(builder.build(lights,1,11,invalid_view).header.x == 0 && !builder.statistics().view_valid, "nonfinite view");

    lights.clear();
    for (int i = 0; i < 1025; ++i) lights.push_back(light("light-" + std::to_string(10000+i)));
    const auto budgeted = builder.build(lights,1,12,view);
    const auto stats = builder.statistics();
    check(budgeted.header.x == 32 && stats.source_dropped == 1 && stats.candidate_dropped == 768 &&
        stats.upload_dropped == 224, "explicit source/candidate/upload budgets");
    check(stats.selected_ids[0].value() == "light-10000" && stats.selected_ids[31].value() == "light-10031", "stable ID ties");
    for (const std::size_t n : {0u,1u,32u,33u,256u,257u,1024u,1025u}) {
        const auto& value=builder.build(std::span(lights).first(n),1,100+n,view);
        const auto sources=std::min(n,local_light_source_limit);
        const auto candidates=std::min(sources,local_light_candidate_limit);
        check(value.header.x==std::min(candidates,local_light_upload_limit) &&
            builder.statistics().source_dropped==n-sources &&
            builder.statistics().candidate_dropped==sources-candidates &&
            builder.statistics().upload_dropped==candidates-value.header.x,
            "exact budget boundary counts");
    }
    // Fast path without a source heap must produce the same stable selected
    // block as the overflow/truncation path, including arbitrary source order.
    std::vector<LocalLightRenderData> within_budget(lights.begin(),lights.begin()+1024);
    check(std::memcmp(&builder.build(within_budget,1,5000,view),&budgeted,sizeof(budgeted))==0,
        "source fast path equals stable overflow selection");
    std::reverse(within_budget.begin(),within_budget.end());
    check(std::memcmp(&builder.build(within_budget,1,5001,view),&budgeted,sizeof(budgeted))==0,
        "source fast path is independent of source order");
    std::reverse(lights.begin(), lights.end());
    check(std::memcmp(&builder.build(lights,1,13,view), &budgeted, sizeof(budgeted)) == 0 &&
        builder.statistics().selected_ids == stats.selected_ids, "source permutation invariance");
    lights[0].light.intensity = 10000; // ID 11024 is beyond stable source cap.
    check(builder.build(lights,1,14,view).header.x == 32 &&
        builder.statistics().selected_ids == stats.selected_ids, "source cap is documented ID policy");
    lights[1].light.intensity = 10000;
    builder.build(lights,1,15,view);
    check(builder.statistics().selected_ids[31] == lights[1].game_object_id, "bright valid source wins view budget");
    lights.clear();
    const auto empty = builder.build(lights,2,1,view);
    LocalLightUniform zeros{};
    check(std::memcmp(&empty, &zeros, sizeof(zeros)) == 0, "scene scope replaces and clears every slot");
    lights = {light("same-id",{0,0,-6})};
    check(builder.build(lights,3,1,view).lights[0].position_range.z == -6, "new scope same generation refresh");
    auto second_view = view;
    second_view.view_projection = view.view_projection * glm::translate(glm::mat4(1), glm::vec3(-100,0,0));
    check(builder.build(lights,3,1,second_view).header.x == 0, "different view independently culled");

    check(point_light_attenuation(0,10) == 0 && point_light_attenuation(.000002f,10) <= 1,
        "undefined direction zero, finite near source");
    check(point_light_attenuation(1,10) > point_light_attenuation(5,10) &&
        point_light_attenuation(9.999f,10) < 1.e-8f && point_light_attenuation(10,10) == 0 &&
        point_light_attenuation(11,10) == 0, "smooth finite support and falloff");
    glm::mat4 small(1); small[0][0]=small[1][1]=small[2][2]=1.e-8f;
    check(valid_local_light_transform(small), "small but invertible scale supported");
    small[3][3]=1.f+1.e-7f;
    check(valid_local_light_transform(small), "published inverse affine roundoff supported");
    small[0][3]=.01f;
    check(!valid_local_light_transform(small), "projective transform rejected");
    small[0][3]=0;
    small[1] = small[0];
    check(!valid_local_light_transform(small), "relative singularity rejected");

    auto spot=light("spot"); spot.kind=LocalLightKind::Spot; spot.spot_angles={20,60};
    auto direction=local_light_direction(spot.world_transform);
    check(direction && glm::length(*direction-glm::vec3(0,0,-1))<1.e-6f, "spot default world -Z");
    const auto rotation=glm::rotate(glm::mat4(1),glm::radians(90.f),glm::vec3(0,1,0));
    spot.world_transform=glm::translate(glm::mat4(1),glm::vec3(3,4,-5))*rotation*
        glm::scale(glm::mat4(1),glm::vec3(2,3,4));
    direction=local_light_direction(spot.world_transform);
    check(direction && glm::length(*direction-glm::vec3(-1,0,0))<1.e-6f &&
        std::abs(glm::length(*direction)-1)<1.e-6f, "parent rotation and nonuniform scale normalized once");
    spot.world_transform[2]*=-1;
    direction=local_light_direction(spot.world_transform);
    check(direction && direction->x>.999f, "mirrored -Z flips emission, not Range");
    const auto cos_angle=[](float degrees) {return std::cos(glm::radians(degrees));};
    check(spot_light_angular_attenuation(1,20,60)==1 &&
        spot_light_angular_attenuation(cos_angle(5),20,60)==1 &&
        spot_light_angular_attenuation(cos_angle(31),20,60)==0 &&
        spot_light_angular_attenuation(-1,20,60)==0, "inner full / outside zero / no back cone");
    const float middle=(cos_angle(10)+cos_angle(30))*.5f;
    check(std::abs(spot_light_angular_attenuation(middle,20,60)-.5f)<1.e-5f,
        "cosine-domain cubic smooth falloff");
    check(spot_light_angular_attenuation(1,45,45)==1 &&
        spot_light_angular_attenuation(cos_angle(23),45,45)==0 &&
        spot_light_angular_attenuation(cos_angle(80),0,175)>0 &&
        spot_light_angular_attenuation(cos_angle(88),0,175)==0,
        "equal angles and wide cone are finite");
    check(spot_light_angular_attenuation(1,80,20)==0 &&
        spot_light_angular_attenuation(std::numeric_limits<float>::quiet_NaN(),20,60)==0,
        "invalid angular data rejected");
    lights={light("shared"),light("shared")};
    lights[1].kind=LocalLightKind::Spot; lights[1].spot_angles={20,60};
    auto mixed=builder.build(lights,10,1,view);
    check(mixed.header.x==2 && builder.statistics().selected_kinds[0]==LocalLightKind::Point &&
        builder.statistics().selected_kinds[1]==LocalLightKind::Spot &&
        mixed.lights[1].cone_type.y==1 && mixed.lights[1].direction_cos_outer.z==-1 &&
        std::abs(mixed.lights[1].direction_cos_outer.w-cos_angle(30))<1.e-6f,
        "same object both component kinds keep distinct deterministic identity and std140 fields");
    std::reverse(lights.begin(),lights.end());
    check(std::memcmp(&mixed,&builder.build(lights,10,2,view),sizeof(mixed))==0,
        "mixed kinds permutation invariant");
    lights[0].spot_angles={45,45};
    check(builder.build(lights,10,3,view).lights[1].cone_type.z==1,"hard edge explicitly packed");
    lights[0].spot_angles={60,20};
    check(builder.build(lights,10,4,view).header.x==1 && builder.statistics().invalid==1,"invalid Spot omitted");
    lights={light("wide-offscreen",{6,0,-5},3)};
    lights[0].kind=LocalLightKind::Spot; lights[0].spot_angles={10,175};
    check(builder.build(lights,10,5,view).header.x==1,"wide cone uses conservative sphere, not center-only cull");
    lights.assign(33,spot);
    for (int i=0;i<33;++i) {
        lights[i].game_object_id=GameObjectId("mixed-"+std::to_string(100+i));
        lights[i].light.range=100;
        if(i%2) lights[i].kind=LocalLightKind::Point;
    }
    check(builder.build(lights,10,6,view).header.x==32 && builder.statistics().upload_dropped==1,
        "Point plus Spot share a single 32-light budget");

    const auto point_geometry=sentwin::editor::build_local_light_gizmo(light("sphere",{0,0,-5},7));
    check(point_geometry.count==96,"point three bounded range rings");
    for(std::size_t i=0;i<point_geometry.count;++i)
        check(std::abs(glm::length(point_geometry.lines[i].to-glm::vec3(0,0,-5))-7)<1.e-4f,"sphere world radius");
    const auto cone_geometry=sentwin::editor::build_local_light_gizmo(spot);
    check(cone_geometry.count==75 && cone_geometry.count<=cone_geometry.lines.size(),"bounded inner/outer cone plus direction");
    const glm::vec3 origin(spot.world_transform[3]);
    check(glm::length(cone_geometry.lines[72].to-origin-*direction*spot.light.range)<1.e-5f,
        "gizmo and shader use identical world axis and scale-independent range");
    for(std::size_t i=0;i<72;++i)
        check(glm::length(cone_geometry.lines[i].to-origin)<=spot.light.range+1.e-4f,"cone bounded by radial support sphere");
    spot.world_transform[2]=glm::vec4(0);
    check(!local_light_direction(spot.world_transform) && sentwin::editor::build_local_light_gizmo(spot).count==0,
        "invalid transforms produce no gizmo/NaN");
    // Informational builder-only measurement; no GPU/whole-frame performance claim.
    lights.clear();
    for (int i=0;i<1024;++i) lights.push_back(light("bench-"+std::to_string(i)));
    std::array<double,200> samples{};
    for (int i=0;i<10;++i) builder.build(lights,4,i,view);
    for (int i=0;i<200;++i) {
        const auto start=std::chrono::steady_clock::now();
        builder.build(lights,4,1000+i,view);
        samples[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    }
    std::sort(samples.begin(),samples.end());
    constexpr const char* configuration=SENTWIN_TEST_CONFIGURATION;
    std::cout << "Point light CPU, cache, std140, budgets, ordering and attenuation passed; " << configuration
        << " 1024-source p50 " << samples[99] << ", p95 " << samples[189] << " ms/view\n";
    return 0;
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
