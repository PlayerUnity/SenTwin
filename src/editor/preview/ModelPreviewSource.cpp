#include "ModelPreviewSource.h"
#include "../../assets/artifact/ModelContainerArtifact.h"
#include <fstream>
#include <unordered_map>
#include <algorithm>
#include <stdexcept>

namespace sentwin::editor::preview {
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
        return read_index(uuid,error,PreviewPreparationLimits{});
    }
    std::optional<ModelPreviewIndex> read_index(std::string_view uuid,std::string& error,const PreviewPreparationLimits& limits)override {
        if(limits.cancelled && limits.cancelled->load()){error="Preview cancelled";return {};}
        auto found=models_.find(std::string(uuid));
        if(found==models_.end()){error="Model UUID is missing.";return {};}
        const auto path_=found->second;auto retained=std::make_shared<ModelContainerIndex>();auto& index_=*retained;
        std::error_code stamp_error;const auto stamp=std::filesystem::last_write_time(path_,stamp_error);
        if(stamp_error){error="Cannot inspect Model preview source";return {};}
        // Reserve room for JSON DOM/index expansion; do not read the entire
        // Model container simply to discover preview eligibility.
        if(!ModelContainerIndexReader::read_metadata_only(path_,index_,limits.working_bytes/128,&error) || index_.model_ref.uuid!=uuid)return {};
        if(limits.cancelled && limits.cancelled->load()){error="Preview cancelled";return {};}
        if(std::filesystem::last_write_time(path_,stamp_error)!=stamp || stamp_error){error="Model changed during preview indexing";return {};}
        ModelPreviewIndex out;out.model_uuid=std::string(uuid);out.bounds=index_.bounds;
        out.node_count=uint32_t(index_.nodes.size());out.mesh_count=uint32_t(index_.meshes.size());
        // One draw for every node/mesh/chunk occurrence, including shared geometry.
        uint64_t count=0;
        for(auto& node:index_.nodes)for(auto mesh:node.mesh_indices) {
            if(limits.cancelled && limits.cancelled->load()){error="Preview cancelled";return {};}
            count+=index_.meshes.at(mesh).chunk_count;
            if(count>limits.draw_items){error="PreviewBudget: Model draw count exceeds admission limit";return {};}
        }
        out.chunk_count=uint32_t(count);
        out.minimum_geometry_bytes=count*(3*sizeof(ModelPreviewVertex)+3*sizeof(uint32_t));
        for(auto& material:index_.material_refs)out.material_uuids.push_back(material.uuid);
        out.container_index=std::move(retained);
        out.source_write_time=stamp;
        out.source_file_size=std::filesystem::file_size(path_,stamp_error);
        if(stamp_error){error="Cannot inspect Model preview source size";return {};}
        return out;
    }
    ModelPreviewLoadResult read_lowest_complete_lod(const ModelPreviewIndex& expected)override try {
        return read_lowest_complete_lod(expected,PreviewPreparationLimits{});
    }catch(const std::exception& e){return {ModelPreviewLoadStatus::Failed,{},e.what()};}
    ModelPreviewLoadResult read_lowest_complete_lod(const ModelPreviewIndex& expected,const PreviewPreparationLimits& limits)override try {
        const auto checkpoint=[&]{if(limits.cancelled && limits.cancelled->load())throw std::runtime_error("Preview cancelled");};
        checkpoint();
        const auto found=models_.find(expected.model_uuid);if(found==models_.end())throw std::runtime_error("Missing Model UUID.");
        const auto path_=found->second;auto retained=expected.container_index;std::string error;
        if(!retained) {
            auto parsed=std::make_shared<ModelContainerIndex>();
            if(!ModelContainerIndexReader::read_metadata_only(path_,*parsed,limits.working_bytes/128,&error))throw std::runtime_error(error);
            retained=std::move(parsed);
        }
        const auto& index_=*retained;
        if(index_.model_ref.uuid!=expected.model_uuid)throw std::runtime_error("Model index identity changed");
        const auto source_current=[&] {
            std::error_code ec;
            const auto size=std::filesystem::file_size(path_,ec);if(ec || (expected.source_file_size && size!=*expected.source_file_size))return false;
            return !expected.source_write_time || (std::filesystem::last_write_time(path_,ec)==*expected.source_write_time && !ec);
        };
        if(!source_current())throw std::runtime_error("Model changed before preview preparation");
        auto payload=std::make_shared<ModelPreviewPayload>();payload->bounds=expected.bounds;
        std::ifstream file(path_,std::ios::binary);if(!file)throw std::runtime_error("Missing Model container.");
        const uint64_t base=index_.header.payload.offset,limit=index_.header.payload.size;
        uint64_t bytes=0;
        const auto read=[&](uint64_t offset,void* data,uint64_t size){
            if(limits.cancelled && limits.cancelled->load())throw std::runtime_error("Preview cancelled");
            if(offset>limit || size>limit-offset)throw std::runtime_error("Preview Range is invalid.");
            if(bytes>limits.working_bytes || size>limits.working_bytes-bytes)throw std::runtime_error("PreviewBudget: Range/read budget exceeded.");
            file.clear();file.seekg(std::streamoff(base+offset));file.read(static_cast<char*>(data),std::streamsize(size));
            if(!file)throw std::runtime_error("Truncated preview Range.");bytes+=size;
        };
        std::vector<uint64_t> occurrences(index_.meshes.size());
        for(const auto& node:index_.nodes)for(auto mesh:node.mesh_indices)++occurrences.at(mesh);
        // Read only small LOD headers first. Indices/vertices are not touched
        // until all occurrences fit the conservative working-set admission.
        std::map<uint32_t,std::map<uint32_t,LodHeader>> plans;
        uint64_t index_lower_bound=0,working_estimate=0;
        for(uint32_t mi=0;mi<index_.meshes.size();++mi) {
            checkpoint();
            if(!occurrences[mi])continue;
            const auto& mesh=index_.meshes[mi];auto& lowest=plans[mi];
            uint64_t count=0;read(mesh.meshlet_payload.offset,&count,8);
            if(count>limits.working_bytes/sizeof(LodHeader))throw std::runtime_error("PreviewBudget: LOD header count exceeds budget");
            uint64_t cursor=8;
            for(uint64_t li=0;li<count;++li) {
                LodHeader h{};if(cursor>mesh.meshlet_payload.size || sizeof(h)>mesh.meshlet_payload.size-cursor)throw std::runtime_error("Invalid LOD header Range");
                read(mesh.meshlet_payload.offset+cursor,&h,sizeof(h));cursor+=sizeof(h);
                if(h.chunk>=mesh.chunk_count)throw std::runtime_error("Invalid LOD Chunk");
                const auto it=lowest.find(h.chunk);if(it==lowest.end() || h.level>it->second.level)lowest[h.chunk]=h;
                const uint64_t skip=uint64_t(h.meshlets)*packed_meshlet_bytes+uint64_t(h.remaps)*4+h.primitives;
                if(skip>mesh.meshlet_payload.size-cursor)throw std::runtime_error("Invalid LOD metadata Range");
                cursor+=skip;
            }
            for(const auto& [chunk,lod]:lowest) {
                const uint64_t index_bytes=uint64_t(lod.count)*4;
                if(index_bytes>limits.geometry_bytes || occurrences[mi]>limits.geometry_bytes/std::max<uint64_t>(1,index_bytes))throw std::runtime_error("PreviewBudget: Complete index set exceeds GPU request limit");
                const auto expanded=index_bytes*occurrences[mi];
                if(expanded>limits.geometry_bytes-index_lower_bound)throw std::runtime_error("PreviewBudget: Complete index set exceeds GPU request limit");
                index_lower_bound+=expanded;
                // Includes remap nodes/buckets, source arrays, vector spare
                // capacity and copied node occurrences. No unbounded exception.
                const auto scratch=uint64_t(lod.count)*(128+sizeof(ModelPreviewVertex))+uint64_t(sizeof(ModelPreviewDrawItem))*occurrences[mi];
                if(scratch>limits.working_bytes-working_estimate)throw std::runtime_error("PreviewBudget: Preparation working set exceeds reservation");
                working_estimate+=scratch;
            }
        }
        if(working_estimate>limits.working_bytes/2)throw std::runtime_error("PreviewBudget: Preparation leaves insufficient index/output headroom");
        std::map<uint32_t,std::vector<ModelPreviewDrawItem>> geometry;
        struct Factors {bool missing=true,double_sided=false;glm::vec4 color{.7f,.7f,.7f,1.f};float metallic=0,roughness=.5f;};
        std::map<std::string,Factors> factors;
        for(uint32_t mi=0;mi<index_.meshes.size();++mi){
            checkpoint();
            if(!occurrences[mi])continue;
            const auto& mesh=index_.meshes[mi];const auto& lowest=plans.at(mi);
            uint32_t mask=0;uint64_t vertex_count=0;read(mesh.vertex_payload.offset,&mask,4);read(mesh.vertex_payload.offset+4,&vertex_count,8);
            if(!(mask&1) || !vertex_count || vertex_count>UINT32_MAX)throw std::runtime_error("Invalid vertex stream.");
            if(12+vertex_count*12*(1+bool(mask&2))>mesh.vertex_payload.size)throw std::runtime_error("Truncated vertex stream.");
            for(uint32_t ci=0;ci<mesh.chunk_count;++ci){
                auto chosen=lowest.find(ci);if(chosen==lowest.end() || !chosen->second.count)throw std::runtime_error("Lowest complete LOD unavailable.");
                const auto& lod=chosen->second;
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
                auto [factor,inserted]=factors.try_emplace(draw.material_uuid);
                if(inserted) {
                    const auto material=materials_.find(draw.material_uuid);assets::MaterialAsset value;
                    if(material!=materials_.end()) {
                        std::error_code ec;const auto size=std::filesystem::file_size(material->second,ec);
                        if(!ec) {
                            if(size>limits.working_bytes/16 || bytes>limits.working_bytes || size>limits.working_bytes-bytes)
                                throw std::runtime_error("PreviewBudget: Material metadata exceeds preparation read budget");
                            bytes+=size;
                            if(ModelArtifactReader::read(material->second,value))factor->second={false,value.double_sided,value.base_color,value.metallic,value.roughness};
                        }
                    }
                }
                const auto& f=factor->second;draw.material_missing=f.missing;draw.double_sided=f.double_sided;
                draw.base_color=f.color;draw.metallic=f.metallic;draw.roughness=f.roughness;
                geometry[mi].push_back(std::move(draw));
            }
        }
        std::vector<glm::mat4> world(index_.nodes.size(),glm::mat4(1));
        std::vector<uint8_t> state(index_.nodes.size());
        const auto resolve=[&](auto&& self,uint32_t node)->glm::mat4 {
            checkpoint();
            if(state[node]==1)throw std::runtime_error("Cyclic Model hierarchy.");if(state[node]==2)return world[node];state[node]=1;
            const auto& value=index_.nodes[node];world[node]=value.local_transform;
            if(value.parent_index!=kInvalidModelNodeIndex)world[node]=self(self,value.parent_index)*world[node];
            state[node]=2;return world[node];
        };
        uint64_t prepared_bytes=0;
        if(uint64_t(expected.chunk_count)*sizeof(ModelPreviewDrawItem)>limits.result_bytes)throw std::runtime_error("PreviewBudget: Draw metadata exceeds CPU cache budget");
        payload->draws.reserve(expected.chunk_count);
        uint64_t retained_bytes=sizeof(ModelPreviewPayload)+payload->draws.capacity()*sizeof(ModelPreviewDrawItem);
        for(uint32_t ni=0;ni<index_.nodes.size();++ni)for(auto mesh:index_.nodes[ni].mesh_indices)
            for(const auto& source_draw:geometry.at(mesh)){
                checkpoint();
                prepared_bytes+=source_draw.vertices.size()*sizeof(ModelPreviewVertex)+source_draw.indices.size()*4;
                if(prepared_bytes>limits.geometry_bytes)throw std::runtime_error("PreviewBudget: Complete geometry exceeds single-request upload budget.");
                auto draw=source_draw;draw.transform=resolve(resolve,ni);draw.chunk_index=uint32_t(payload->draws.size());payload->draws.push_back(std::move(draw));
                const auto& stored=payload->draws.back();
                retained_bytes+=stored.vertices.capacity()*sizeof(ModelPreviewVertex)+stored.indices.capacity()*4+stored.mesh_uuid.capacity()+stored.material_uuid.capacity()+2;
                if(retained_bytes>limits.result_bytes)throw std::runtime_error("PreviewBudget: Complete geometry exceeds CPU cache budget.");
            }
        payload->complete_outline=payload->draws.size()==expected.chunk_count;payload->chunk_count=expected.chunk_count;payload->mesh_count=expected.mesh_count;
        if(!source_current())throw std::runtime_error("Model changed during preview preparation");
        return {ModelPreviewLoadStatus::Ready,std::move(payload),{}};
    }catch(const std::exception& e){return {limits.cancelled && limits.cancelled->load()?ModelPreviewLoadStatus::Cancelled:
        std::string_view(e.what()).starts_with("PreviewBudget:")?ModelPreviewLoadStatus::BudgetExceeded:ModelPreviewLoadStatus::Failed,{},e.what()};}
};
}
std::shared_ptr<IModelPreviewAssetSource> create_model_preview_source(std::map<std::string,std::filesystem::path> models,std::map<std::string,std::filesystem::path> materials){
    return std::make_shared<Source>(std::move(models),std::move(materials));
}
}
