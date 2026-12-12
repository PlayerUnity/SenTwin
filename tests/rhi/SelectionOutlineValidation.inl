namespace {
void Fixture::selection_outline_tests() {
    // Run the Editor's real mask + composite on the existing validation device.
    // Known scene-depth rectangles let us move an unselected occluder in depth
    // while holding the selected geometry and the camera fixed.
    constexpr uint32_t size = 64;
    const GameObjectId selected("selected-ground"), unrelated("unselected-object");
    VulkanContext context;
    RuntimeUIRenderPassTestFixture::bind(context,physical_,device_);
    AssetManager manager;
    GpuUploadQueue uploads;
    VulkanTextureSystem textures;
    VulkanOffscreenRenderTarget display;
    VulkanSelectionOutline outline;
    auto mesh=std::make_shared<MeshAsset>("mesh:primitive:outline-fixture","Outline fixture",PrimitiveMeshType::Quad);
    struct Cleanup {
        VulkanSelectionOutline& outline;
        VulkanOffscreenRenderTarget& display;
        MeshAsset& mesh;
        VulkanTextureSystem& textures;
        GpuUploadQueue& uploads;
        ~Cleanup() {outline.cleanup();display.cleanup();mesh.destroy_gpu_resources();textures.shutdown();uploads.shutdown();}
    } cleanup{outline,display,*mesh,textures,uploads};
    std::string error;
    check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    check(textures.init(physical_,device_,uploads,manager,&error));
    textures.begin_frame(1);
    display.init(&context,size,size,true);
    outline.initialize(&context,display,camera_layout_,textures.descriptor_set_layout(),shader_root_);
    mesh->create_gpu_resources(physical_,device_);
    MeshRendererComponent component({mesh->handle(),mesh});
    VisibleDrawList draws;
    auto quad=[&](const GameObjectId& id,int x0,int y0,int x1,int y1,float z) {
        SceneMeshRenderData draw;
        draw.game_object_id=id;
        draw.component=&component;
        draw.mesh_ready=true;
        draw.world_transform=glm::translate(glm::mat4(1),glm::vec3(
            float(x0+x1)/size-1.f,float(y0+y1)/size-1.f,z)) *
            glm::scale(glm::mat4(1),glm::vec3(2.f*(x1-x0)/size,2.f*(y1-y0)/size,1));
        draws.mesh_renderers.push_back(draw);
    };
    // Four ranges of one selected object leave a real aperture in the centre.
    quad(selected,8,8,28,56,.6f);
    quad(selected,36,8,56,56,.6f);
    quad(selected,28,8,36,24,.6f);
    quad(selected,28,36,36,56,.6f);
    // A farther selected range overlaps the left bar without creating a seam.
    quad(selected,8,14,15,20,.9f);
    quad(unrelated,57,3,62,8,.3f);
    camera(CameraUniform{});
    const auto read=make_buffer(size*size*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto render=[&](VkRect2D blocker,float blocker_depth,
                          const sentwin::editor::OutlineSelection& selection, uint32_t expected_draws) {
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool=command_pool_;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
        VkCommandBuffer command{};
        require(vkAllocateCommandBuffers(device_,&allocate,&command));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        require(vkBeginCommandBuffer(command,&begin));
        std::array<VkClearValue,2> clear{};
        clear[0].color.float32[3]=1;
        clear[1].depthStencil={.7f,0};
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass=display.render_pass();pass.framebuffer=display.framebuffer();
        pass.renderArea.extent={size,size};pass.clearValueCount=uint32_t(clear.size());pass.pClearValues=clear.data();
        vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
        VkClearAttachment depth{};depth.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;depth.clearValue.depthStencil.depth=blocker_depth;
        const VkClearRect rect{blocker,0,1};
        vkCmdClearAttachments(command,1,&depth,1,&rect);
        vkCmdEndRenderPass(command);
        check(outline.record(command,display,draws,selection,glm::mat4(1),camera_sets_[0],textures)==expected_draws);
        VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        image.image=display.color_image();image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,0,nullptr,0,nullptr,1,&image);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={size,size,1};
        vkCmdCopyImageToBuffer(command,display.color_image(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,read.buffer,1,&copy);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        host.buffer=read.buffer;host.size=VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
            0,0,nullptr,1,&host,0,nullptr);
        // Restore the owner's normal layout before the next fixture frame.
        std::swap(image.oldLayout,image.newLayout);
        image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            0,0,nullptr,0,nullptr,1,&image);
        run(command);
    };
    const auto orange=[&](uint32_t x,uint32_t y) {
        const auto* p=static_cast<const uint8_t*>(read.mapped)+4*(y*size+x);
        return p[0]==255 && p[1]>=96 && p[1]<=98 && p[2]==10 && p[3]==255;
    };
    const sentwin::editor::OutlineSelection selected_object{selected};
    const auto* rgba=static_cast<const uint8_t*>(read.mapped);
    render({{6,22},{18,15}},.65f,selected_object,6); // blocker behind the selected surface
    const std::vector<uint8_t> unobstructed(rgba,rgba+size*size*4);
    check(orange(7,29)&&orange(28,29)&&orange(7,17)); // exterior, true aperture, overlapping range
    check(!orange(9,29)&&!orange(13,17)&&!orange(56,5)); // fill, selected overlap and other ID
    render({{6,22},{18,15}},.2f,selected_object,6); // blocker crosses the outer silhouette
    if (!std::equal(unobstructed.begin(),unobstructed.end(),rgba))
        throw std::runtime_error("Partial occlusion changed the silhouette or added an internal edge");
    render({{0,0},{size,size}},.2f,selected_object,6);
    if (!std::equal(unobstructed.begin(),unobstructed.end(),rgba))
        throw std::runtime_error("Full occlusion changed the selected silhouette");
    render({{0,0},{size,size}},.2f,{selected,4},0);
    for(size_t i=0;i<size*size;++i)check(rgba[i*4]==0);
    render({{0,0},{size,size}},.2f,{},0);
    for(size_t i=0;i<size*size;++i)check(rgba[i*4]==0);
    std::cout<<"Selection mask GPU: partial and full occlusion, true aperture, selected overlap and selection scope passed\n";
}
}
