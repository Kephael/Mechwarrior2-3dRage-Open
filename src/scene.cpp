#include "mech2/scene.hpp"
#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace mech2 {
namespace {
using Bytes=std::span<const std::uint8_t>;
std::uint16_t u16(Bytes b,std::size_t at) {
    if(at>b.size()||b.size()-at<2)throw std::runtime_error("short scene field");
    return static_cast<std::uint16_t>(b[at]|(std::uint16_t(b[at+1])<<8));
}
std::int16_t i16(Bytes b,std::size_t at) {return std::bit_cast<std::int16_t>(u16(b,at));}
std::uint32_t u32(Bytes b,std::size_t at) {
    return std::uint32_t(u16(b,at))|(std::uint32_t(u16(b,at+2))<<16);
}
std::int32_t i32(Bytes b,std::size_t at) {return std::bit_cast<std::int32_t>(u32(b,at));}
math::Vec3 vector(Bytes b,std::size_t at,float factor=1) {
    return {static_cast<float>(i32(b,at))*factor,static_cast<float>(i32(b,at+4))*factor,
        static_cast<float>(i32(b,at+8))*factor};
}
void empty_marker(const Chunk& chunk) {
    if(!chunk.payload.empty())throw std::runtime_error("unexpected payload in scene marker "+chunk.tag);
}
std::int32_t mapped(std::int64_t base,std::int16_t raw) {
    const auto value=base+raw;
    if(value<std::numeric_limits<std::int32_t>::min()||value>std::numeric_limits<std::int32_t>::max())
        throw std::runtime_error("scene object ID overflow");
    return static_cast<std::int32_t>(value);
}
}

Scene load_scene(const Project& project,const Entry& entry,std::size_t representation) {
    if(entry.category!="BWD")throw std::invalid_argument("scene entry must be a BWD resource");
    const auto chunks=parse_bwd(project.data(entry));
    Scene result;
    std::size_t representations=0;
    bool ended=false;
    for(const auto& chunk:chunks) {
        if(chunk.tag=="REPR") {
            empty_marker(chunk);
            if(ended)throw std::runtime_error("multiple independent REPR groups are unsupported");
            ++representations;
        } else if(chunk.tag=="ENDR") {
            empty_marker(chunk);
            if(representations==0||ended)throw std::runtime_error("unmatched scene ENDR marker");
            ended=true;
        }
    }
    if(representations!=0&&!ended)throw std::runtime_error("unterminated scene representation group");
    result.representation_count=std::max<std::size_t>(1,representations);
    if(representation>=result.representation_count)throw std::out_of_range("scene representation does not exist");
    std::unordered_map<std::uint16_t,const Entry*> polygons;
    for(const auto& asset:project.entries()) if(asset.category=="POLY") {
        if(!polygons.emplace(asset.id,&asset).second)throw std::runtime_error("duplicate POLY resource ID");
    }
    std::unordered_map<std::int32_t,std::size_t> objects;
    std::unordered_set<std::string> ignored;
    const std::unordered_set<std::string> unsupported{
        "INCL","BLK","BLKX","ELSB","ENDB","POS","ROT","GRP","GPS","PLGO"};
    // These known commands do not contribute OBJ placement to this static
    // preview. They may affect animation, rendering or gameplay in the engine.
    // Unknown commands must not be guessed to be harmless metadata.
    const std::unordered_set<std::string> preview_omissions{
        "ANIM","ASND","CPTF","EYEO","GP","HUDF","MGDF","OBJL","PITF",
        "POFO","THNG","TSK","VPTF","BMPJ","BMID","BSEC","BMEN","PALG"};
    std::int64_t mon_counter=0,base=0;
    std::size_t current_representation=0;
    bool in_representations=false;
    for(const auto& chunk:chunks) {
        if(chunk.tag=="REPR") {
            if(in_representations)++current_representation;
            in_representations=true;continue;
        }
        if(chunk.tag=="ENDR") {in_representations=false;continue;}
        if(chunk.tag=="MON"||chunk.tag=="MOFF") {
            empty_marker(chunk);
            if(in_representations)throw std::runtime_error("MON/MOFF inside representations is unsupported");
            if(chunk.tag=="MON") {mon_counter+=0x10000;base=mon_counter;mapped(base,0);}
            else base=0;
            continue;
        }
        if(in_representations&&current_representation!=representation)continue;
        if(unsupported.contains(chunk.tag))
            throw std::runtime_error("static scene cannot resolve "+chunk.tag+" at BWD offset "+std::to_string(chunk.offset));
        if(chunk.tag!="OBJ") {
            if(chunk.tag!="REV"&&chunk.tag!="DTBL") {
                if(!preview_omissions.contains(chunk.tag))
                    throw std::runtime_error("unsupported static scene command "+chunk.tag);
                ignored.insert(chunk.tag);
            }
            continue;
        }
        const auto b=chunk.payload;
        if(b.size()!=52)throw std::runtime_error("unsupported OBJ record size");
        SceneObject object;
        object.raw_id=i16(b,0);object.raw_parent_id=i16(b,2);
        object.id=mapped(base,object.raw_id);
        object.parent_id=object.raw_parent_id==-2?-2:mapped(base,object.raw_parent_id);
        object.type=i16(b,4);object.selector=i16(b,42);object.flags=u32(b,44);
        if(objects.contains(object.id))throw std::runtime_error("duplicate scene object ID "+std::to_string(object.id));
        const auto signed_mesh_id=i16(b,48);
        if(signed_mesh_id<0)throw std::runtime_error("external or negative OBJ mesh reference is unsupported");
        object.mesh_id=static_cast<std::uint16_t>(signed_mesh_id);
        const auto mesh=polygons.find(object.mesh_id);
        if(mesh==polygons.end())throw std::runtime_error("missing POLY resource "+std::to_string(object.mesh_id));
        object.mesh_name=mesh->second->filename;
        object.meshes=parse_wtb(project.data(*mesh->second));
        object.scale=vector(b,6);
        // 0x1003fc50: integer-derived zero scales fall below epsilon and become 1.
        if(object.scale.x==0)object.scale.x=1;
        if(object.scale.y==0)object.scale.y=1;
        if(object.scale.z==0)object.scale.z=1;
        object.local=math::make_transform(vector(b,18,1.0F/65536.0F),vector(b,30));
        object.world=object.local;
        if(object.raw_parent_id!=-2) {
            const auto parent=objects.find(object.parent_id);
            if(parent!=objects.end()) {
                const auto& parent_object=result.objects[parent->second];
                if(parent_object.raw_parent_id==-2)
                    throw std::runtime_error("parent object has direct geometry transform without a graph node");
                object.world=math::compose(parent_object.world,object.local);
            } else if(object.raw_parent_id!=-1) {
                // The old lookup falls back to identity. Make absent dependencies
                // explicit instead of presenting the resulting shape as assembled.
                throw std::runtime_error("missing or forward scene parent "+std::to_string(object.parent_id));
            }
        }
        objects.emplace(object.id,result.objects.size());
        result.objects.push_back(std::move(object));
    }
    if(result.objects.empty())throw std::runtime_error("BWD contains no selected OBJ geometry");
    result.limitations.push_back("Static pose only; animation, gameplay, materials and automatic representation selection are not implemented.");
    result.limitations.push_back("Concatenated WTBO objects are retained; their internal selection policy is unresolved.");
    std::vector<std::string> tags(ignored.begin(),ignored.end());std::sort(tags.begin(),tags.end());
    if(!tags.empty()) {
        std::string message="Commands not executed in this static OBJ preview:";
        for(const auto& tag:tags)message+=" "+tag;
        result.limitations.push_back(std::move(message));
    }
    return result;
}
} // namespace mech2
