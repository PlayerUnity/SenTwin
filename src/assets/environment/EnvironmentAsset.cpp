#include "EnvironmentAsset.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <glm/gtc/packing.hpp>
#include <set>
#include <sstream>

namespace sentwin::assets {
namespace {
constexpr float pi = 3.14159265358979323846f;
bool fail(std::string* error, const std::string& text) { if(error)*error=text; return false; }
bool cancelled(const EnvironmentCancel& c, std::string* e) { return c && c() ? !fail(e,"Cancelled: environment precomputation") : false; }
bool power_size(uint32_t n, uint32_t maximum) { return n>=2 && n<=maximum && (n&(n-1))==0; }
float radical(uint32_t n) {
    n=(n<<16)|(n>>16); n=((n&0x55555555u)<<1)|((n&0xaaaaaaaau)>>1);
    n=((n&0x33333333u)<<2)|((n&0xccccccccu)>>2);
    n=((n&0x0f0f0f0fu)<<4)|((n&0xf0f0f0f0u)>>4);
    n=((n&0x00ff00ffu)<<8)|((n&0xff00ff00u)>>8);
    return float(n)*2.3283064365386963e-10f;
}
glm::vec3 basis(glm::vec3 n, glm::vec3 v) {
    const auto t=glm::normalize(glm::cross(std::abs(n.z)<.999f?glm::vec3(0,0,1):glm::vec3(1,0,0),n));
    return t*v.x+glm::cross(n,t)*v.y+n*v.z;
}
glm::vec3 ggx(uint32_t i,uint32_t count,float r) {
    const float alpha=std::pow(std::clamp(r,.04f,1.f),2.f),a2=alpha*alpha;
    const float x=float(i)/count,y=radical(i),phi=2*pi*x;
    const float z=std::sqrt((1-y)/(1+(a2-1)*y)),s=std::sqrt(std::max(0.f,1-z*z));
    return {s*std::cos(phi),s*std::sin(phi),z};
}
float g1(float no,float a2) { return 2*no/(no+std::sqrt(a2+(1-a2)*no*no)); }
void append_half(TextureAsset& t, glm::vec3 rgb) {
    rgb=glm::clamp(rgb,glm::vec3(0),glm::vec3(65504));
    const uint16_t p[4]={glm::packHalf1x16(rgb.r),glm::packHalf1x16(rgb.g),glm::packHalf1x16(rgb.b),glm::packHalf1x16(1.f)};
    const auto* b=reinterpret_cast<const std::byte*>(p);t.data.insert(t.data.end(),b,b+8);
}
TextureAsset texture(AssetHandle id,uint32_t size,bool cube,uint32_t mips,const std::string& name) {
    TextureAsset t;t.handle=std::move(id);t.name=name;t.width=t.height=size;
    t.dimension=cube?TextureDimension::TextureCube:TextureDimension::Texture2D;
    t.array_layers=cube?6:1;t.mip_count=mips;t.format=PixelFormat::Rgba16Float;t.usage=TextureUsage::Data;
    t.sampler.address_u=t.sampler.address_v=t.sampler.address_w=TextureAddressMode::ClampToEdge;
    return t;
}
uint32_t mip_count(uint32_t n) { uint32_t m=1;while(n>1){n>>=1;++m;}return m; }
}
bool EnvironmentSettings::validate(std::string* error) const {
    if(!power_size(cube_size,256)||!power_size(diffuse_size,32)||!power_size(lut_size,128)||samples<32||samples>1024)
        return fail(error,"InvalidSettings: power-of-two cube 2..256, diffuse 2..32, LUT 2..128, samples 32..1024 required");
    const uint64_t work=(uint64_t(cube_size)*cube_size*8+uint64_t(diffuse_size)*diffuse_size*6+uint64_t(lut_size)*lut_size)*samples;
    return work<=200000000 || fail(error,"BudgetExceeded: environment exceeds 200 million sample work limit");
}
bool EnvironmentAsset::validate(std::string* error) const {
    if(!handle.valid()||handle.uuid.size()>128||name.empty()||source_uuid.empty()||source_hash.size()!=16||
       source_hash.find_first_not_of("0123456789abcdef")!=std::string::npos||source_path.empty()||source_path.is_absolute()||source_path.has_root_name())
        return fail(error,"InvalidEnvironment: identity, source hash or relative source path");
    for(const auto& part:source_path)if(part=="..")return fail(error,"InvalidEnvironment: source escapes AssetsRoot");
    if(algorithm_version!=kEnvironmentAlgorithmVersion||parameter_version!=kEnvironmentParameterVersion)
        return fail(error,"UnsupportedEnvironmentVersion: explicit rebuild required");
    std::set<std::string> unique{handle.uuid};
    for(const auto& ref:dependencies())if(!ref.valid()||ref.uuid.size()>128||!unique.insert(ref.uuid).second)
        return fail(error,"InvalidEnvironment: missing or duplicate derived identity");
    return settings.validate(error);
}
bool validate_environment_texture(const EnvironmentAsset& a,const TextureAsset& t,std::string* error) {
    const bool lut=t.handle==a.brdf_lut,diffuse=t.handle==a.diffuse,spec=t.handle==a.specular;
    if(!lut&&!diffuse&&!spec&&t.handle!=a.radiance)return fail(error,"InvalidEnvironmentTexture: unknown identity");
    const uint32_t size=lut?a.settings.lut_size:diffuse?a.settings.diffuse_size:a.settings.cube_size;
    if(t.width!=size||t.height!=size||t.depth!=1||t.array_layers!=(lut?1u:6u)||
       t.dimension!=(lut?TextureDimension::Texture2D:TextureDimension::TextureCube)||
       t.format!=PixelFormat::Rgba16Float||t.color_space!=ColorSpace::Linear||t.usage!=TextureUsage::Data||
       t.mip_count!=(spec?mip_count(size):1))return fail(error,"InvalidEnvironmentTexture: incompatible layout or sampling semantics");
    if(!t.validate(error))return false;
    uint64_t bytes=0;for(const auto& mip:t.mip_levels){const uint64_t expected=uint64_t(mip.width)*mip.height*8;
        if(mip.byte_offset!=bytes||mip.byte_size!=expected)return fail(error,"InvalidEnvironmentTexture: invalid half-float byte ranges");bytes+=expected;}
    if(bytes!=t.data.size())return fail(error,"InvalidEnvironmentTexture: trailing bytes");
    for(size_t i=0;i<t.data.size();i+=2){uint16_t half;std::memcpy(&half,t.data.data()+i,2);const float v=glm::unpackHalf1x16(half);
        if(!std::isfinite(v)||v<0)return fail(error,"InvalidEnvironmentTexture: invalid radiance or LUT value");}
    return true;
}
bool decode_environment_hdr(const std::filesystem::path& path,LinearPanorama& output,std::string* error,const EnvironmentCancel& cancel) {
    try {
        if(cancelled(cancel,error))return false;
        if(path.extension()!=".hdr"||std::filesystem::file_size(path)>64ull*1024*1024)
            return fail(error,"UnsupportedSource: .hdr RGBE input <=64 MiB required");
        std::ifstream input(path,std::ios::binary); if(!input)return fail(error,"MissingSource: cannot open HDR");
        std::string line;size_t header_bytes=0;
        auto get_line=[&] {line.clear();for(;;){const int c=input.get();if(c<0||++header_bytes>16384)return false;
            if(c=='\n')break;if(line.size()>=1024)return false;line.push_back(static_cast<char>(c));}
            if(!line.empty()&&line.back()=='\r')line.pop_back();return true; };
        if(!get_line()||line!="#?RADIANCE")return fail(error,"UnsupportedSource: Radiance signature required");
        bool format=false;
        while(get_line()&&!line.empty()) {
            if(line=="FORMAT=32-bit_rle_rgbe")format=true;
            else if(!line.starts_with("#") && !line.starts_with("SOFTWARE="))
                return fail(error,"UnsupportedSource: HDR metadata/colour primaries/exposure variant not supported");
        }
        if(!format||!get_line())return fail(error,"InvalidSource: missing RGBE format or resolution");
        std::istringstream dims(line);std::string ys,xs,trailing;uint32_t h=0,w=0;dims>>ys>>h>>xs>>w;
        if(!dims||dims>>trailing||ys!="-Y"||xs!="+X"||h<2||w!=uint64_t(h)*2||w>4096||h>2048)
            return fail(error,"UnsupportedSource: -Y height +X width, 2:1 panorama up to 4096x2048 required");
        LinearPanorama p;p.width=w;p.height=h;p.pixels.resize(size_t(w)*h);
        std::vector<unsigned char> row(size_t(w)*4);
        auto byte=[&]()->int{return input.get();};
        for(uint32_t y=0;y<h;++y) {
            if(cancelled(cancel,error))return false;
            const int a=byte(),b=byte(),c=byte(),d=byte();
            if(d<0)return fail(error,"InvalidSource: truncated scanline");
            if(w>=8 && a==2 && b==2 && !(c&128)) {
                if(((c<<8)|d)!=int(w))return fail(error,"InvalidSource: scanline width mismatch");
                for(uint32_t channel=0;channel<4;++channel)for(uint32_t x=0;x<w;) {
                    const int code=byte();if(code<=0)return fail(error,"InvalidSource: invalid RGBE run");
                    const uint32_t count=code>128?code-128:code;
                    if(count>w-x)return fail(error,"InvalidSource: RGBE run exceeds scanline");
                    if(code>128) {const int v=byte();if(v<0)return fail(error,"InvalidSource: truncated run");
                        for(uint32_t i=0;i<count;++i)row[(x+i)*4+channel]=static_cast<unsigned char>(v);
                    } else for(uint32_t i=0;i<count;++i){const int v=byte();if(v<0)return fail(error,"InvalidSource: truncated literal");row[(x+i)*4+channel]=static_cast<unsigned char>(v);}
                    x+=count;
                }
            } else {
                // Raw RGBE accepted only for widths below the modern RLE threshold.
                if(w>=8)return fail(error,"UnsupportedSource: legacy RGBE run encoding");
                row[0]=static_cast<unsigned char>(a);row[1]=static_cast<unsigned char>(b);row[2]=static_cast<unsigned char>(c);row[3]=static_cast<unsigned char>(d);
                input.read(reinterpret_cast<char*>(row.data()+4),row.size()-4);
                if(!input)return fail(error,"InvalidSource: truncated raw RGBE");
            }
            for(uint32_t x=0;x<w;++x)for(uint32_t ch=0;ch<3;++ch) {
                const auto exponent=row[x*4+3];
                const float value=exponent?std::ldexp(float(row[x*4+ch]),int(exponent)-136):0.f;
                if(!std::isfinite(value))return fail(error,"InvalidSource: non-finite radiance");
                if(value>65504.f)++p.clamped_channels;
                p.pixels[size_t(y)*w+x][ch]=std::clamp(value,0.f,65504.f);
            }
        }
        output=std::move(p);return true;
    } catch(const std::exception& e){return fail(error,std::string("SourceIO: ")+e.what());}
}
glm::vec3 environment_cube_direction(uint32_t face,float u,float v) {
    switch(face){case 0:return glm::normalize(glm::vec3(1,-v,-u));case 1:return glm::normalize(glm::vec3(-1,-v,u));
    case 2:return glm::normalize(glm::vec3(u,1,v));case 3:return glm::normalize(glm::vec3(u,-1,-v));
    case 4:return glm::normalize(glm::vec3(u,-v,1));default:return glm::normalize(glm::vec3(-u,-v,-1));}
}
glm::vec3 sample_environment(const LinearPanorama& p,glm::vec3 d) {
    d=glm::normalize(d);const float x=(std::atan2(d.z,d.x)/(2*pi)+.5f)*p.width-.5f;
    const float y=std::acos(std::clamp(d.y,-1.f,1.f))/pi*p.height-.5f;
    const int ix=int(std::floor(x)),iy=int(std::floor(y));const float fx=x-std::floor(x),fy=y-std::floor(y);
    auto texel=[&](int a,int b){a=(a%int(p.width)+int(p.width))%int(p.width);b=std::clamp(b,0,int(p.height)-1);return p.pixels[size_t(b)*p.width+a];};
    return glm::mix(glm::mix(texel(ix,iy),texel(ix+1,iy),fx),glm::mix(texel(ix,iy+1),texel(ix+1,iy+1),fx),fy);
}
float environment_mip_roughness(uint32_t mip,uint32_t count) { return count>1?float(mip)/float(count-1):0.f; }
glm::vec2 integrate_environment_brdf(float nv,float r,uint32_t samples) {
    if(!std::isfinite(nv)||!std::isfinite(r)||!samples||samples>1048576)return {};
    nv=std::clamp(nv,1e-5f,1.f);const float a=std::pow(std::clamp(r,.04f,1.f),2.f),a2=a*a;
    const glm::vec3 v(std::sqrt(std::max(0.f,1-nv*nv)),0,nv);glm::vec2 result(0);
    for(uint32_t i=0;i<samples;++i) {
        const auto h=ggx(i,samples,r);const float vh=std::max(0.f,glm::dot(v,h));const auto l=2*vh*h-v;
        if(l.z<=0)continue;
        const float visibility=g1(nv,a2)*g1(l.z,a2)*vh/std::max(h.z*nv,1e-8f);
        const float fc=std::pow(1-vh,5.f);result+=glm::vec2(1-fc,fc)*visibility;
    }
    return result/float(samples);
}
bool precompute_environment(const LinearPanorama& p,EnvironmentAsset asset,bool include_lut,
    EnvironmentPrepared& output,std::string* error,const EnvironmentCancel& cancel) {
    if(!asset.validate(error))return false;
    if(p.width<4||p.height<2||p.width!=uint64_t(p.height)*2||p.width>4096||p.pixels.size()!=uint64_t(p.width)*p.height)
        return fail(error,"InvalidPanorama: dimensions/data outside preparation bounds");
    for(size_t i=0;i<p.pixels.size();++i){if((i&4095)==0&&cancelled(cancel,error))return false;
        for(int ch=0;ch<3;++ch)if(!std::isfinite(p.pixels[i][ch])||p.pixels[i][ch]<0||p.pixels[i][ch]>65504)
            return fail(error,"InvalidPanorama: radiance must be finite in [0,65504]");}
    EnvironmentPrepared result;result.asset=asset;const auto& s=asset.settings;
    result.textures.push_back(texture(asset.radiance,s.cube_size,true,1,"Environment Radiance"));
    result.textures.push_back(texture(asset.diffuse,s.diffuse_size,true,1,"Diffuse Radiance E over PI"));
    result.textures.push_back(texture(asset.specular,s.cube_size,true,mip_count(s.cube_size),"GGX Specular Environment"));
    for(size_t kind=0;kind<3;++kind) {
        auto& t=result.textures[kind];t.data.reserve(size_t(t.width)*t.height*6*8*2);
        for(uint32_t face=0;face<6;++face)for(uint32_t mip=0;mip<t.mip_count;++mip) {
            const uint32_t size=std::max(1u,t.width>>mip);const uint64_t offset=t.data.size();
            for(uint32_t y=0;y<size;++y) {
                if(cancelled(cancel,error))return false;
                for(uint32_t x=0;x<size;++x) {
                    const auto n=environment_cube_direction(face,2*(x+.5f)/size-1,2*(y+.5f)/size-1);
                    glm::dvec3 sum(0);double weight=0;
                    if(kind==0){sum=sample_environment(p,n);weight=1;}
                    else for(uint32_t i=0;i<s.samples;++i) {
                        if((i&63)==0&&cancelled(cancel,error))return false;
                        glm::vec3 l;float w=1;
                        if(kind==1) {const float z=std::sqrt(1-radical(i)),a=2*pi*float(i)/s.samples;
                            const float radius=std::sqrt(radical(i));l=basis(n,{radius*std::cos(a),radius*std::sin(a),z});}
                        else {const auto h=basis(n,ggx(i,s.samples,environment_mip_roughness(mip,t.mip_count)));
                            l=glm::normalize(2*glm::dot(n,h)*h-n);w=std::max(0.f,glm::dot(n,l));}
                        if(w>0){sum+=glm::dvec3(sample_environment(p,l))*double(w);weight+=w;}
                    }
                    append_half(t,glm::vec3(sum/std::max(weight,1e-12)));
                }
            }
            t.mip_levels.push_back({size,size,1,face,mip,offset,t.data.size()-offset});
        }
        if(!t.validate(error))return false;
    }
    if(include_lut) {
        auto t=texture(asset.brdf_lut,s.lut_size,false,1,"Shared GGX BRDF LUT");
        for(uint32_t y=0;y<t.height;++y){if(cancelled(cancel,error))return false;
            for(uint32_t x=0;x<t.width;++x){const auto ab=integrate_environment_brdf((x+.5f)/t.width,(y+.5f)/t.height,s.samples);append_half(t,{ab,0.f});}}
        t.mip_levels.push_back({t.width,t.height,1,0,0,0,t.data.size()});if(!t.validate(error))return false;
        result.textures.push_back(std::move(t));
    }
    output=std::move(result);return true;
}
} // namespace sentwin::assets
