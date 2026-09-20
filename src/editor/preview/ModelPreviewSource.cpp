#include "ModelPreviewSource.h"
#include "../../assets/artifact/ModelContainerArtifact.h"
#include <fstream>
#include <unordered_map>
#include <algorithm>
#include <stdexcept>

namespace nexus::editor::preview {
namespace {
using namespace assets;
struct LodHeader {uint32_t chunk,level,first,count;float error;uint32_t meshlets,remaps,primitives;};
// Existing packed Meshlet records: four uint32s, center/radius, apex/axis/cutoff.
constexpr uint64_t packed_meshlet_bytes=60;
class Source final:public IModelPreviewAssetSource {
    std::map<std::string,std::filesystem::path> models_,materials_;
public:
    Source(std::map<std::string,std::filesystem::path> models,std::map<std::string,std::filesystem::path> materials)
        :models_(std::move(models)),materials_(std::move(materials)){}
    std::optional<ModelPreviewIndex> read_index(std::string_view uuid,std::string& error)override {
        auto found=models_.find(std::string(uuid));
        if(found==models_.end()){error="Model UUID is missing.";return {};}
        const auto path_=found->second;ModelContainerIndex index_;
        if(!ModelContainerIndexReader::read(path_,index_,&error) || index_.model_ref.uuid!=uuid)return {};
        ModelPreviewIndex out;out.model_uuid=std::string(uuid);out.bounds=index_.bounds;
        out.node_count=uint32_t(index_.nodes.size());out.mesh_count=uint32_t(index_.meshes.size());
        // One draw for every node/mesh/chunk occurrence, including shared geometry.
        for(auto& node:index_.nodes)for(auto mesh:node.mesh_indices)out.chunk_count+=index_.meshes.at(mesh).chunk_count;
        for(auto& material:index_.material_refs)out.material_uuids.push_back(material.uuid);
        return out;
    }
    ModelPreviewLoadResult read_lowest_complete_lod(const ModelPreviewIndex& expected)override try {
        const auto found=models_.find(expected.model_uuid);if(found==models_.end())throw std::runtime_error("Missing Model UUID.");
        const auto path_=found->second;ModelContainerIndex index_;std::string error;
        if(!ModelContainerIndexReader::read(path_,index_,&error) || index_.model_ref.uuid!=expected.model_uuid)throw std::runtime_error(error);
        auto payload=std::make_shared<ModelPreviewPayload>();payload->bounds=expected.bounds;
        std::ifstream file(path_,std::ios::binary);if(!file)throw std::runtime_error("Missing Model container.");
        const uint64_t base=index_.header.payload.offset,limit=index_.header.payload.size;
        uint64_t bytes=0;
        const auto read=[&](uint64_t offset,void* data,uint64_t size){
            if(offset>limit || size>limit-offset || bytes+size>64u*1024u*1024u)throw std::runtime_error("Preview Range/read budget exceeded.");
            file.clear();file.seekg(std::streamoff(base+offset));file.read(static_cast<char*>(data),std::streamsize(size));
            if(!file)throw std::runtime_error("Truncated preview Range.");bytes+=size;
        };
        std::map<uint32_t,std::vector<ModelPreviewDrawItem>> geometry;
        for(uint32_t mi=0;mi<index_.meshes.size();++mi){
            const auto& mesh=index_.meshes[mi];std::map<uint32_t,LodHeader> lowest;
            uint64_t lod_count=0;read(mesh.meshlet_payload.offset,&lod_count,8);
            if(lod_count>1000000)throw std::runtime_error("Invalid LOD count.");
            uint64_t cursor=8;
            for(uint64_t li=0;li<lod_count;++li){
                LodHeader h{};if(cursor+sizeof(h)>mesh.meshlet_payload.size)throw std::runtime_error("LOD header outside Range.");
                read(mesh.meshlet_payload.offset+cursor,&h,sizeof(h));cursor+=sizeof(h);
                if(h.chunk>=mesh.chunk_count)throw std::runtime_error("Invalid LOD Chunk.");
                auto found=lowest.find(h.chunk);if(found==lowest.end() || h.level>found->second.level)lowest[h.chunk]=h;
                const uint64_t skipped=uint64_t(h.meshlets)*packed_meshlet_bytes+uint64_t(h.remaps)*4+h.primitives;
                if(skipped>mesh.meshlet_payload.size-cursor)throw std::runtime_error("Invalid LOD metadata Range.");
                cursor+=skipped; // Never read or request Meshlet payloads.
            }
            uint32_t mask=0;uint64_t vertex_count=0;read(mesh.vertex_payload.offset,&mask,4);read(mesh.vertex_payload.offset+4,&vertex_count,8);
            if(!(mask&1) || !vertex_count || vertex_count>UINT32_MAX)throw std::runtime_error("Invalid vertex stream.");
            if(12+vertex_count*12*(1+bool(mask&2))>mesh.vertex_payload.size)throw std::runtime_error("Truncated vertex stream.");
            for(uint32_t ci=0;ci<mesh.chunk_count;++ci){
                auto chosen=lowest.find(ci);if(chosen==lowest.end() || !chosen->second.count)throw std::runtime_error("Lowest complete LOD unavailable.");
                const auto& lod=chosen->second;
                if(uint64_t(lod.count)*4>64u*1024u*1024u)throw std::runtime_error("Preview index allocation budget exceeded.");
                if(uint64_t(lod.first)*4+uint64_t(lod.count)*4>mesh.lod_payload.size)throw std::runtime_error("Invalid LOD index Range.");
                std::vector<uint32_t> source_indices(lod.count);read(mesh.lod_payload.offset+uint64_t(lod.first)*4,source_indices.data(),uint64_t(lod.count)*4);
                ModelPreviewDrawItem draw;draw.mesh_uuid=mesh.mesh_ref.uuid;draw.lod=lod.level;draw.chunk_index=ci;
                const auto& chunk=index_.chunks.at(mesh.first_chunk+ci);draw.material_uuid=chunk.material_ref.uuid;
                std::unordered_map<uint32_t,uint32_t> remap;
                for(uint32_t old:source_indices){
                    if(old>=vertex_count)throw std::runtime_error("LOD vertex index outside Range.");
                    auto [entry,inserted]=remap.emplace(old,uint32_t(draw.vertices.size()));
                    if(inserted){ModelPreviewVertex vertex;
                        read(mesh.vertex_payload.offset+12+uint64_t(old)*12,&vertex.position,12);
                        if(mask&2)read(mesh.vertex_payload.offset+12+vertex_count*12+uint64_t(old)*12,&vertex.normal,12);
                        draw.vertices.push_back(vertex);
                    }draw.indices.push_back(entry->second);
                }
                const auto material=materials_.find(draw.material_uuid);assets::MaterialAsset value;
                draw.material_missing=material==materials_.end() || !ModelArtifactReader::read(material->second,value);
                if(!draw.material_missing){draw.base_color=value.base_color;draw.metallic=value.metallic;draw.roughness=value.roughness;draw.double_sided=value.double_sided;}
                geometry[mi].push_back(std::move(draw));
            }
        }
        std::vector<glm::mat4> world(index_.nodes.size(),glm::mat4(1));
        std::vector<uint8_t> state(index_.nodes.size());
        const auto resolve=[&](auto&& self,uint32_t node)->glm::mat4 {
            if(state[node]==1)throw std::runtime_error("Cyclic Model hierarchy.");if(state[node]==2)return world[node];state[node]=1;
            const auto& value=index_.nodes[node];world[node]=value.local_transform;
            if(value.parent_index!=kInvalidModelNodeIndex)world[node]=self(self,value.parent_index)*world[node];
            state[node]=2;return world[node];
        };
        uint64_t prepared_bytes=0;
        for(uint32_t ni=0;ni<index_.nodes.size();++ni)for(auto mesh:index_.nodes[ni].mesh_indices)
            for(const auto& source_draw:geometry.at(mesh)){
                prepared_bytes+=source_draw.vertices.size()*sizeof(ModelPreviewVertex)+source_draw.indices.size()*4;
                if(prepared_bytes>64u*1024u*1024u)throw std::runtime_error("Complete preview geometry exceeds memory budget.");
                auto draw=source_draw;draw.transform=resolve(resolve,ni);draw.chunk_index=uint32_t(payload->draws.size());payload->draws.push_back(std::move(draw));
            }
        payload->complete_outline=payload->draws.size()==expected.chunk_count;payload->chunk_count=expected.chunk_count;payload->mesh_count=expected.mesh_count;
        return {ModelPreviewLoadStatus::Ready,std::move(payload),{}};
    }catch(const std::exception& e){return {ModelPreviewLoadStatus::Failed,{},e.what()};}
};
}
std::shared_ptr<IModelPreviewAssetSource> create_model_preview_source(std::map<std::string,std::filesystem::path> models,std::map<std::string,std::filesystem::path> materials){
    return std::make_shared<Source>(std::move(models),std::move(materials));
}
}
