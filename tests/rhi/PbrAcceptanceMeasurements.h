// Included inside the existing headless production-mesh fixture namespace.
// No second renderer, runtime instrumentation or new rendering algorithm.
void Fixture::acceptance_measurements() {
    check(benchmark_ && timestamps_);setup();
    using namespace sentwin::assets;
    AssimpMeshImporter importer;MeshImportSettings settings;
    settings.import_textures=false;settings.generate_lods=false;settings.max_triangles_per_chunk=1;
    const auto model=importer.import(POINT_MODEL_FIXTURE,settings);check(model.success&&model.meshes.size()==1);
    const auto& mesh=*model.meshes.front();std::vector<Vertex> vertices;
    for(size_t i=0;i<mesh.geometry.vertices.positions.size();++i){const auto p=mesh.geometry.vertices.positions[i],n=mesh.geometry.vertices.normals[i];vertices.push_back({{p.x,p.y,p.z},{1,1,1},{n.x,n.y,n.z},{}, {}});}
    set_geometry(vertices,mesh.geometry.indices,mesh.chunks);CameraUniform camera_value;camera_value.color={1,1,1,1};camera(camera_value);
    const LocalLightView view{glm::mat4(1),{},extent_,extent_,true};lights.update(0,0,{},1,1,view);
    EnvironmentAsset environment;environment.handle.uuid="environment-measurement";environment.name="Measurement";
    environment.source_uuid="measurement-source";environment.source_path="measurement.hdr";environment.source_hash="0123456789abcdef";
    environment.radiance.uuid="radiance";environment.diffuse.uuid="diffuse";environment.specular.uuid="specular";environment.brdf_lut.uuid="lut";
    environment.settings={32,8,32,128};LinearPanorama panorama;panorama.width=4;panorama.height=2;panorama.pixels.assign(8,glm::vec3(.18f));
    EnvironmentPrepared prepared;std::string error;check(precompute_environment(panorama,environment,true,prepared,&error));
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    std::array<std::shared_ptr<GpuTexture>,4> textures;uint64_t environment_payload_bytes=0;
    for(size_t i=0;i<4;++i){environment_payload_bytes+=prepared.textures[i].data.size();textures[i]=std::make_shared<GpuTexture>();
        auto ticket=textures[i]->enqueue_upload(physical_,device_,uploads,prepared.textures[i],&error);check(bool(ticket));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!ticket->failed());}
    EnvironmentImages images;images.textures={textures[1],textures[2],textures[3],textures[0]};images.specular_mips=prepared.textures[2].mip_count;
    write_environment_binding(device_,camera_sets_[0],{environment_buffers_[0].buffer,0,sizeof(EnvironmentUniform)},images.descriptors());
    const auto upload_snapshot=uploads.statistics();const auto buffer_count=buffers_.size(),image_count=images_.size(),shader_count=shaders_.size();
    const auto report=[](const char* label,std::vector<double> values){std::sort(values.begin(),values.end());
        std::cout<<"PBR_PERF,"<<label<<",samples="<<values.size()<<",p50_ms="<<std::fixed<<std::setprecision(6)<<values[values.size()/2]<<",p95_ms="<<values[values.size()*95/100]<<'\n';};
    std::array<std::vector<double>,2> samples;
    const PushConstantObject surface{glm::mat4(1),glm::mat4(1),glm::vec4(.6f,.3f,.1f,1),glm::vec4(.5f,.5f,.5f,2048)};
    // Interleave A/B; same geometry, camera, light and attachment. Queries
    // bracket the render pass only, not upload/precomputation/readback/waits.
    for(int frame=0;frame<240;++frame)for(int order=0;order<2;++order){const int enabled=(order+(frame&1))%2;
        auto uniform=environment_uniform({},enabled,images.specular_mips);std::memcpy(environment_buffers_[0].mapped,&uniform,sizeof(uniform));
        const auto pixel=draw(0,0,true,true,&surface);check(std::isfinite(pixel.r));if(frame>=40)samples[enabled].push_back(last_gpu_ms);}
    report("mesh_simple_environment_RGBA32F_512",samples[0]);report("mesh_IBL_RGBA32F_512",samples[1]);
    check(buffers_.size()==buffer_count&&images_.size()==image_count&&shaders_.size()==shader_count);
    check(uploads.statistics().image_upload_count==upload_snapshot.image_upload_count&&uploads.statistics().submission_count==upload_snapshot.submission_count);
    std::cout<<"PBR_STABLE,mesh_samples=400,new_fixture_buffers=0,new_fixture_images=0,new_shaders=0,new_environment_uploads=0,environment_payload_bytes="<<environment_payload_bytes<<'\n';

    VulkanContext context;RuntimeUIRenderPassTestFixture::bind(context,physical_,device_);
    const auto format=VulkanOffscreenRenderTarget::supported_hdr_format(&context);
    VulkanOffscreenRenderTarget hdr[2],display[2];VulkanViewDisplaySystem transform[2];
    for(int v=0;v<2;++v){hdr[v].init(&context,1920,1080,false,format);display[v].init(&context,1920,1080,false,VK_FORMAT_R8G8B8A8_SRGB,&hdr[v]);
        transform[v].initialize(&context,hdr[v],display[v],shader_root_);check(display[v].depth_image()==hdr[v].depth_image());}
    const auto memory=[&](VkImage image){VkMemoryRequirements requirements{};vkGetImageMemoryRequirements(device_,image,&requirements);return requirements.size;};
    const auto color_bytes=memory(hdr[0].color_image()),display_bytes=memory(display[0].color_image()),depth_bytes=memory(hdr[0].depth_image());
    std::cout<<"PBR_MEMORY,width=1920,height=1080,samples=1,hdr_format="<<int(format)<<",depth_format="<<int(hdr[0].depth_format())
        <<",hdr_image_requirements="<<color_bytes<<",display_image_requirements="<<display_bytes<<",shared_depth_requirements="<<depth_bytes
        <<",per_view_bytes="<<color_bytes+display_bytes+depth_bytes<<",two_view_bytes="<<2*(color_bytes+display_bytes+depth_bytes)<<'\n';
    std::array<VkImage,4> identities{hdr[0].color_image(),display[0].color_image(),hdr[1].color_image(),display[1].color_image()};
    const auto command_begin=[&]{VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocation.commandPool=command_pool_;
        allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;VkCommandBuffer command{};require(vkAllocateCommandBuffers(device_,&allocation,&command));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));return command;};
    auto command=command_begin();
    for(auto& target:hdr){std::array<VkClearValue,2> values{};values[0].color={{4,2,1,1}};values[1].depthStencil={1,0};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};begin.renderPass=target.render_pass();begin.framebuffer=target.framebuffer();begin.renderArea.extent=target.extent();
        begin.clearValueCount=2;begin.pClearValues=values.data();vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(command);}run(command);
    for(int views:{1,2}) {
        std::vector<double> timings;
        for(int frame=0;frame<240;++frame){command=command_begin();vkCmdResetQueryPool(command,timestamps_,0,2);
            vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,timestamps_,0);
            for(int v=0;v<views;++v)transform[v].record(command,display[v],{ToneMapping::FilmicFit,float(frame%9)-4});
            vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamps_,1);run(command);
            uint64_t ticks[2]{};require(vkGetQueryPoolResults(device_,timestamps_,0,2,sizeof(ticks),ticks,sizeof(ticks[0]),VK_QUERY_RESULT_64_BIT));
            const auto mask=timestamp_bits_==64?~uint64_t(0):((uint64_t(1)<<timestamp_bits_)-1);
            if(frame>=40)timings.push_back(double((ticks[1]-ticks[0])&mask)*timestamp_period_/1.e6);
        }
        report(views==1?"display_1920x1080_single_view":"display_1920x1080_two_views",std::move(timings));
    }
    check(identities==std::array<VkImage,4>{hdr[0].color_image(),display[0].color_image(),hdr[1].color_image(),display[1].color_image()});
    check(memory(hdr[0].color_image())==color_bytes&&memory(display[0].color_image())==display_bytes);
    std::cout<<"PBR_STABLE,display_samples=400,EV=-4..4,new_RT_images=0,memory_requirements_unchanged=1\n";
    for(int v=0;v<2;++v){transform[v].cleanup();display[v].cleanup();hdr[v].cleanup();}
    reset_environment();images={};textures={};uploads.shutdown();
    std::cout<<"PBR_SCOPE,Release requested separately; 40 warmups/200 samples per group; validation OFF; no window/UI/VSync; no FPS claim; GPU waits are TEST ONLY.\n";
}
