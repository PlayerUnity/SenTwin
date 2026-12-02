#include "rhi/vulkan/GpuTimestampRecorder.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <source_location>
#include <string>
using namespace sentwin::rhi::vulkan;
namespace {
uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
void require(VkResult r){if(r!=VK_SUCCESS)throw std::runtime_error("Vulkan result "+std::to_string(r));}
void check(bool v,std::source_location l=std::source_location::current()){if(!v)throw std::runtime_error("GPU query check line "+std::to_string(l.line()));}
int validation_errors=0,loader_errors=0;
VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT s,VkDebugUtilsMessageTypeFlagsEXT t,const VkDebugUtilsMessengerCallbackDataEXT* d,void*){
    if(s&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT){if(t&VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)++validation_errors;else ++loader_errors;std::cerr<<d->pMessage<<'\n';}return VK_FALSE;}
struct Observation {double record_ms=0,read_ms=0,gpu_ms=0;bool enabled=false;};
struct Fixture {
    static constexpr uint32_t slots=2,reference_base=slots*gd::gpu_query_stride;
    VkInstance instance{};VkDebugUtilsMessengerEXT messenger{};VkPhysicalDevice physical{};VkDevice device{};VkQueue queue{};
    VkCommandPool commands{};std::array<VkCommandBuffer,slots> buffers{};std::array<VkFence,slots> fences{};
    VkQueryPool queries{};VkBuffer output{};VkDeviceMemory memory{};VkDescriptorSetLayout set_layout{};VkDescriptorPool descriptor_pool{};
    VkDescriptorSet set{};VkPipelineLayout layout{};VkPipeline pipeline{};GpuTimestampRecorder recorder;
    TimestampSupport support;uint32_t family=0;uint64_t serial=0;
    std::array<bool,slots> pending{},sampled{};std::array<Observation,slots> observations{};
    std::vector<Observation> measurements;
    bool initialize(bool validation){
        const char* layer="VK_LAYER_KHRONOS_validation";
        if(validation){uint32_t n=0;require(vkEnumerateInstanceLayerProperties(&n,nullptr));std::vector<VkLayerProperties> layers(n);require(vkEnumerateInstanceLayerProperties(&n,layers.data()));
            if(std::none_of(layers.begin(),layers.end(),[&](auto& l){return std::strcmp(l.layerName,layer)==0;})){std::cout<<"SKIP: validation layer unavailable\n";return false;}}
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="SenTwin GPU Timestamp validation";app.apiVersion=VK_API_VERSION_1_1;
        VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;debug.pfnUserCallback=debug_callback;
        auto sync=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
        features.enabledValidationFeatureCount=1;features.pEnabledValidationFeatures=&sync;features.pNext=&debug;
        const char* extensions[]={VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ii.pApplicationInfo=&app;
        if(validation){ii.enabledLayerCount=1;ii.ppEnabledLayerNames=&layer;ii.enabledExtensionCount=2;ii.ppEnabledExtensionNames=extensions;ii.pNext=&features;}
        require(vkCreateInstance(&ii,nullptr,&instance));
        if(validation){auto create=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));require(create(instance,&debug,nullptr,&messenger));}
        uint32_t n=0;require(vkEnumeratePhysicalDevices(instance,&n,nullptr));if(!n){std::cout<<"SKIP: no Vulkan device\n";return false;}
        std::vector<VkPhysicalDevice> devices(n);require(vkEnumeratePhysicalDevices(instance,&n,devices.data()));physical=devices[0];
        vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,nullptr);std::vector<VkQueueFamilyProperties> families(n);vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families.data());
        while(family<n && (families[family].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))!=(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))++family;
        if(family==n){std::cout<<"SKIP: graphics+compute queue unavailable\n";return false;}
        support=timestamp_support(physical,family);if(support.state!=gd::GpuSampleState::Valid){std::cout<<"SKIP: queue timestamps unsupported\n";return false;}
        VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);
        std::cout<<"GPU="<<props.deviceName<<" driver="<<props.driverVersion<<" family="<<family<<" bits="<<support.bits<<" period_ns="<<support.period
            <<" validation="<<validation<<" slots=2 instance_limit="<<gd::gpu_instance_capacity<<'\n';
        float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;require(vkCreateDevice(physical,&di,nullptr,&device));vkGetDeviceQueue(device,family,0,&queue);
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pi.queueFamilyIndex=family;pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;require(vkCreateCommandPool(device,&pi,nullptr,&commands));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=commands;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=slots;require(vkAllocateCommandBuffers(device,&ai,buffers.data()));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;for(auto& f:fences)require(vkCreateFence(device,&fi,nullptr,&f));
        VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};query.queryType=VK_QUERY_TYPE_TIMESTAMP;query.queryCount=reference_base+slots*2;require(vkCreateQueryPool(device,&query,nullptr,&queries));recorder.configure(device,queries,slots,support);
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=16384*sizeof(uint32_t);bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;require(vkCreateBuffer(device,&bi,nullptr,&output));
        VkMemoryRequirements needs;vkGetBufferMemoryRequirements(device,output,&needs);VkPhysicalDeviceMemoryProperties memory_properties;vkGetPhysicalDeviceMemoryProperties(physical,&memory_properties);
        uint32_t type=0;while(type<memory_properties.memoryTypeCount&&!(needs.memoryTypeBits&(1u<<type)))++type;check(type<memory_properties.memoryTypeCount);
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=needs.size;mi.memoryTypeIndex=type;require(vkAllocateMemory(device,&mi,nullptr,&memory));require(vkBindBufferMemory(device,output,memory,0));
        VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};si.bindingCount=1;si.pBindings=&binding;require(vkCreateDescriptorSetLayout(device,&si,nullptr,&set_layout));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dpi.maxSets=1;dpi.poolSizeCount=1;dpi.pPoolSizes=&size;require(vkCreateDescriptorPool(device,&dpi,nullptr,&descriptor_pool));
        VkDescriptorSetAllocateInfo sai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};sai.descriptorPool=descriptor_pool;sai.descriptorSetCount=1;sai.pSetLayouts=&set_layout;require(vkAllocateDescriptorSets(device,&sai,&set));
        VkDescriptorBufferInfo info{output,0,VK_WHOLE_SIZE};VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=set;write.dstBinding=0;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&info;vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT,0,8};VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};li.setLayoutCount=1;li.pSetLayouts=&set_layout;li.pushConstantRangeCount=1;li.pPushConstantRanges=&pc;require(vkCreatePipelineLayout(device,&li,nullptr,&layout));
        std::ifstream file(TIMESTAMP_SHADER_PATH,std::ios::binary|std::ios::ate);check(bool(file));const auto bytes=size_t(file.tellg());check(bytes&&bytes%4==0);std::vector<uint32_t> code(bytes/4);file.seekg(0);file.read(reinterpret_cast<char*>(code.data()),bytes);check(bool(file));
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=bytes;sm.pCode=code.data();VkShaderModule shader{};require(vkCreateShaderModule(device,&sm,nullptr,&shader));
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};ci.layout=layout;ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;ci.stage.module=shader;ci.stage.pName="main";
        const auto result=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline);vkDestroyShaderModule(device,shader,nullptr);require(result);
        measurements.reserve(2000);return true;
    }
    void barrier(VkCommandBuffer c){VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};b.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(c,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&b,0,nullptr,0,nullptr);}
    std::optional<gd::GpuFrameSample> complete(uint32_t slot,uint64_t frame){
        require(vkWaitForFences(device,1,&fences[slot],VK_TRUE,UINT64_MAX)); // fixture's original two frame fences
        if(!pending[slot])return {};
        const auto begin=now();auto sample=recorder.collect(slot,true,frame,frame+1000,now());
        std::array<uint64_t,4> result{};require(vkGetQueryPoolResults(device,queries,reference_base+slot*2,2,sizeof(result),result.data(),sizeof(uint64_t)*2,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT));
        check(result[1]&&result[3]);observations[slot].gpu_ms=gd::timestamp_milliseconds(result[0],result[2],support.bits,support.period);observations[slot].read_ms=double(now()-begin)/1e6;
        if(sampled[slot])measurements.push_back(observations[slot]);pending[slot]=false;return sample;
    }
    void record(uint32_t slot,uint64_t frame,bool enabled,bool sample=false,bool overflow=false){
        require(vkResetCommandBuffer(buffers[slot],0));auto c=buffers[slot];const auto start=now();
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(c,&begin));
        gd::GpuFrameIdentity id;id.renderer=1;id.host_frame=frame+1000;id.render_frame=frame;id.capture=2;id.frame_slot=slot;id.queue_family=family;
        id.scene_scope=frame<8?5:6;id.scene_lifetime=frame<8?2:3;id.swapchain_generation=frame<8?1:2;
        recorder.begin_frame(c,slot,id,enabled);
        vkCmdResetQueryPool(c,queries,reference_base+slot*2,2);vkCmdWriteTimestamp(c,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,reference_base+slot*2);
        const auto root=recorder.begin(c,gd::GpuPass::Frame);vkCmdBindPipeline(c,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vkCmdBindDescriptorSets(c,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        for(uint32_t p=0;p<6;++p){barrier(c);GpuTimestampScope scope(&recorder,c,gd::GpuPass::SceneOcclusion,{gd::GpuView::Scene,100+p,frame,frame,UINT32_MAX,128,128});
            const uint32_t pc[]{p,128};vkCmdPushConstants(c,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),pc);vkCmdDispatch(c,256,1,1);}
        if(overflow)for(uint32_t i=0;i<gd::gpu_instance_capacity;++i){auto token=recorder.begin(c,gd::GpuPass::SceneCompact);recorder.end(c,token,false);}
        recorder.end(c,root);vkCmdWriteTimestamp(c,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,reference_base+slot*2+1);
        require(vkEndCommandBuffer(c));recorder.seal();observations[slot]={double(now()-start)/1e6,0,0,enabled};sampled[slot]=sample;
    }
    void submit(uint32_t slot){require(vkResetFences(device,1,&fences[slot]));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&buffers[slot];const auto submitted_ns=now();require(vkQueueSubmit(queue,1,&submit,fences[slot]));
        recorder.submitted(slot,++serial,submitted_ns);pending[slot]=true;}
    void lifecycle(){
        record(0,1,true);auto abandoned=recorder.cancel(0);check(abandoned&&abandoned->state==gd::GpuSampleState::NotSubmitted);check(!recorder.collect(0,true,2,1002,now()));
        for(uint64_t f=2;f<18;++f){const auto slot=uint32_t(f%slots);auto old=complete(slot,f);
            if(old){check(old->state==gd::GpuSampleState::Valid&&old->count==7);check(old->tag.render_frame==f-2&&old->tag.completed_render_frame==f);
                check(old->tag.scene_scope==(f-2<8?5:6)&&old->tag.swapchain_generation==(f-2<8?1:2));
                for(uint32_t p=1;p<7;++p)check(old->passes[p].identity.owner==99+p&&old->passes[p].identity.generation==f-2&&old->passes[p].state==gd::GpuSampleState::Valid);}
            record(slot,f,true);submit(slot);check(!recorder.collect(slot,false,f,f+1000,now()));}
        // Turning capture off never discards already submitted samples.
        for(uint32_t slot=0;slot<slots;++slot){check(bool(complete(slot,18)));record(slot,18+slot,false);submit(slot);}
        for(uint32_t slot=0;slot<slots;++slot)check(!complete(slot,20));
        record(0,21,true,false,true);submit(0);auto full=complete(0,22);check(full&&full->count==gd::gpu_instance_capacity&&full->dropped==7&&full->state==gd::GpuSampleState::Valid);
        record(0,23,true);submit(0);record(1,24,true);submit(1);
        for(uint32_t slot=0;slot<slots;++slot)check(bool(complete(slot,25))); // shutdown tail, before pool destruction
        std::cout<<"LIFECYCLE: 2-slot reuse, recorded cancellation, off-after-submit, scene/resize identities, repeated instances, overflow and tail drain passed\n";
    }
    void measure(){
        std::cout<<"WORKLOAD: headless compute, 6 dispatches x 256 groups x 64 threads x 128 integer iterations; 64KiB output; no window/Present; warm=40 sample=200 per block; blocks=off,on,on,off,on,off\n";
        uint64_t frame=1;
        for(bool enabled:{false,true,true,false,true,false}){
            for(uint32_t i=0;i<240;++i,++frame){const auto slot=uint32_t(frame%slots);complete(slot,frame);record(slot,frame,enabled,i>=40);submit(slot);}
            for(uint32_t slot=0;slot<slots;++slot)complete(slot,frame);
        }
        const auto percentile=[](std::vector<double> x,double q){std::sort(x.begin(),x.end());return x[size_t(std::ceil(x.size()*q))-1];};
        for(bool enabled:{false,true}){std::vector<double> cpu,read,gpu;for(auto& o:measurements)if(o.enabled==enabled){cpu.push_back(o.record_ms);read.push_back(o.read_ms);gpu.push_back(o.gpu_ms);}
            std::cout<<"GPU_OVERHEAD Enabled="<<enabled<<" Samples="<<cpu.size()<<" RecordP50Ms="<<percentile(cpu,.5)<<" RecordP95Ms="<<percentile(cpu,.95)
                <<" ReadP50Ms="<<percentile(read,.5)<<" ReadP95Ms="<<percentile(read,.95)<<" ReferenceGpuP50Ms="<<percentile(gpu,.5)<<" ReferenceGpuP95Ms="<<percentile(gpu,.95)<<'\n';}
    }
    ~Fixture(){
        if(device){for(uint32_t s=0;s<slots;++s)if(pending[s])vkWaitForFences(device,1,&fences[s],VK_TRUE,UINT64_MAX);
            if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);if(layout)vkDestroyPipelineLayout(device,layout,nullptr);if(descriptor_pool)vkDestroyDescriptorPool(device,descriptor_pool,nullptr);if(set_layout)vkDestroyDescriptorSetLayout(device,set_layout,nullptr);
            if(output)vkDestroyBuffer(device,output,nullptr);if(memory)vkFreeMemory(device,memory,nullptr);if(queries)vkDestroyQueryPool(device,queries,nullptr);for(auto f:fences)if(f)vkDestroyFence(device,f,nullptr);if(commands)vkDestroyCommandPool(device,commands,nullptr);vkDestroyDevice(device,nullptr);}
        if(messenger){auto destroy=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));destroy(instance,messenger,nullptr);}if(instance)vkDestroyInstance(instance,nullptr);
    }
};
}
int main(int argc,char** argv)try{
    const bool measure=argc>1&&std::string(argv[1])=="--measure";
    {Fixture fixture;if(!fixture.initialize(!measure))return 77;if(measure)fixture.measure();else fixture.lifecycle();}
    std::cout<<"ValidationErrors="<<validation_errors<<" LoaderErrors="<<loader_errors<<'\n';return validation_errors?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
