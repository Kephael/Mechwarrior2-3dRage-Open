#include "mech2/scene.hpp"
#include "mech2/native_hud.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/physics_effects.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace mech2 {
namespace {

// std::from_chars for a float, which Apple's libc++ lacks: the longest prefix of `text` that
// is a number sets `out`, and anything else leaves it alone. As from_chars reads it: an
// optional '-', then digits with an optional fraction and exponent, or "inf" / "infinity" /
// "nan" in any case; no leading space, no '+', no hexadecimal; a number outside a float's
// range sets nothing. The digits go through strtof, which rounds as from_chars does (the
// program stays in the "C" locale).
void parse_float_prefix(std::string_view text,float& out) {
    const auto lower=[&](std::size_t i){return static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));};
    const auto digit=[&](std::size_t i){return i<text.size()&&text[i]>='0'&&text[i]<='9';};
    const auto word=[&](std::size_t at,std::string_view w){
        if(text.size()-at<w.size())return false;
        for(std::size_t i=0;i<w.size();++i)if(lower(at+i)!=w[i])return false;
        return true;
    };
    std::size_t at=!text.empty()&&text[0]=='-'?1:0,end=0;
    bool decimal=false,nonzero=false;
    if(word(at,"infinity"))end=at+8;
    else if(word(at,"inf"))end=at+3;
    else if(word(at,"nan"))end=at+3;
    else {
        std::size_t i=at;
        while(digit(i))++i;
        bool digits=i>at;
        if(i<text.size()&&text[i]=='.') {
            const auto fraction=i+1;
            i=fraction;
            while(digit(i))++i;
            digits=digits||i>fraction;
        }
        if(!digits)return;
        decimal=true;
        for(std::size_t k=at;k<i;++k)nonzero=nonzero||(text[k]>='1'&&text[k]<='9');
        end=i;
        if(i<text.size()&&(text[i]=='e'||text[i]=='E')) {
            auto exponent=i+1;
            if(exponent<text.size()&&(text[exponent]=='+'||text[exponent]=='-'))++exponent;
            if(digit(exponent)) {
                while(digit(exponent))++exponent;
                end=exponent;
            }
        }
    }
    char buffer[64];
    if(end==0||end>=sizeof buffer)return;
    std::copy_n(text.data(),end,buffer);
    buffer[end]=0;
    char* stop=nullptr;
    const float value=std::strtof(buffer,&stop);
    if(stop!=buffer+end)return;
    // Out of a float's range, from_chars reports an error and stores nothing.
    if(decimal&&(std::isinf(value)||(value==0.0f&&nonzero)))return;
    out=value;
}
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
// FUN_1003fce0 stores an object's vertices scaled (0x1018e8d8..e0) and FUN_100294f0 then takes
// each face's normal from them, so a scaled object's face normals are its scaled faces'.
void scale_face_normals(SceneObject& object) {
    if(object.scale.x==1&&object.scale.y==1&&object.scale.z==1)return;
    const std::array<float,3> scale{object.scale.x,object.scale.y,object.scale.z};
    for(auto& mesh:object.meshes)for(auto& face:mesh.faces) {
        const auto n=native_face_normal(mesh.vertices,face.indices,scale);
        face.normal_x=n[0];face.normal_y=n[1];face.normal_z=n[2];
    }
}
std::string cstr(Bytes b) {
    std::string s;
    for(const auto ch:b) {
        if(ch==0)break;
        s.push_back(static_cast<char>(ch));
    }
    return s;
}
std::string folded(std::string s) {
    for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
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

void parse_scene_control_chunk(const Chunk& chunk,std::int64_t base,Scene& result) {
    const auto b=chunk.payload;
    if(chunk.tag=="ANIM"&&b.size()>=2) {
        result.anim_id=i16(b,0);
        if(b.size()>2)result.anim_name=cstr(b.subspan(2));
    } else if(chunk.tag=="THNG"&&b.size()>=2) {
        result.thng_object_ids.push_back(mapped(base,i16(b,0)));
    } else if(chunk.tag=="EYEO"&&b.size()>=2) {
        result.eye_object_id=mapped(base,i16(b,0));
    } else if(chunk.tag=="LITO"&&b.size()>=2) {
        // 0x1003ce60: -1 names no object; FUN_10040aa0 maps the ID like any other.
        if(i16(b,0)!=-1)result.light_object_id=mapped(base,i16(b,0));
    } else if(chunk.tag=="POFO"&&b.size()>=4) {
        const auto raw_id=i16(b,0);
        const auto slot=i16(b,2);
        if(slot>=0&&slot<static_cast<std::int16_t>(result.pofo_object_ids.size()))
            result.pofo_object_ids[static_cast<std::size_t>(slot)]=mapped(base,raw_id);
    } else if(chunk.tag=="ASND"&&b.size()>=2) {
        // FUN_1003bb70 (0x1003bdd2): object +0x90 footstep sound; -1 looks up the name.
        // The name is the C string at payload +2 (0x1003bdf0); 0xb is the TABL ID.
        result.footstep_sound=i16(b,0);
        result.footstep_sound_name=b.size()>2?cstr(b.subspan(2)):std::string{};
    } else if(chunk.tag=="GP"&&b.size()>=4) {
        result.mover_class=i16(b,2); // 0x1003c4a5: object +0x00, selects the 0x101806b0 class row.
    } else if(chunk.tag=="OBJL"&&b.size()==4) {
        // FUN_1003bb70 -> FUN_10026470: part object, native damage location (+0x16).
        result.object_locations.push_back({mapped(base,i16(b,0)),i16(b,2)});
    } else if(chunk.tag=="TSK"&&b.size()>=7) {
        const auto ttype=u16(b,0);
        if(ttype!=3) result.task_records.push_back({base,std::vector<std::uint8_t>(b.begin(),b.end())});
        if(ttype==3) {
            const std::string desc=cstr(b.subspan(6));
            const auto semi=desc.find(';');
            if(semi!=std::string::npos) {
                int raw_obj=0,rate=70,flags=0,track_idx=0;
                const auto p0=desc.substr(0,semi);
                const auto rest=desc.substr(semi+1);
                std::from_chars(p0.data(),p0.data()+p0.size(),raw_obj);
                const auto c1=rest.find(',');
                if(c1!=std::string::npos) {
                    std::from_chars(rest.data(),rest.data()+c1,rate);
                    const auto c2=rest.find(',',c1+1);
                    if(c2!=std::string::npos) {
                        std::from_chars(rest.data()+c1+1,rest.data()+c2,flags);
                        std::from_chars(rest.data()+c2+1,rest.data()+rest.size(),track_idx);
                    }
                }
                const auto raw16=static_cast<std::int16_t>(raw_obj);
                result.anim_bindings.push_back(MechAnimBinding{
                    mapped(base,raw16),raw16,rate,flags,track_idx});
            }
        }
    }
}
void resolve_footstep_sound(const Project& project,Scene& result) {
    if(result.footstep_sound==-1&&!result.footstep_sound_name.empty())
        result.footstep_sound=static_cast<std::int16_t>(native_sound_table_id(project,result.footstep_sound_name));
}
}

std::int32_t native_sound_table_id(const Project& project,std::string_view name) {
    const Entry* table=nullptr;
    for(const auto& e:project.entries())if(e.category=="TABL"&&e.id==11)table=&e;
    if(!table)return -1;
    const auto b=project.data(*table);
    if(b.size()<12)return -1;
    // FUN_10025c20: entries of 12 bytes from +12, a negated 10-byte name and the ID at +10.
    // The scan decodes one entry past the count (+8) before its final compare.
    const auto count=i16(b,8);
    const auto last=std::max<std::int32_t>(count,0);
    for(std::int32_t i=0;i<=last;++i) {
        const auto offset=12+static_cast<std::size_t>(i)*12;
        if(offset+12>b.size())break;
        std::string entry;
        for(std::size_t k=0;k<10;++k) {
            const auto ch=static_cast<char>(-static_cast<std::int8_t>(b[offset+k]));
            if(ch==0)break;
            entry.push_back(ch);
        }
        if(folded(entry)==folded(std::string(name)))return i16(b,offset+10);
    }
    return -1;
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
        "ANIM","ASND","CPTF","EYEO","GP","HUDF","LITO","MGDF","OBJL","PITF",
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
                parse_scene_control_chunk(chunk,base,result);
            }
            continue;
        }
        const auto b=chunk.payload;
        if(b.size()!=52)throw std::runtime_error("unsupported OBJ record size");
        SceneObject object;
        object.raw_id=i16(b,0);object.raw_parent_id=i16(b,2);
        object.id=mapped(base,object.raw_id);
        // WARHAWK.BWD's root names itself as parent; FUN_10026160 finds no parent node
        // for it either, so it is a root like -1.
        if(object.raw_parent_id==object.raw_id)object.raw_parent_id=-1;
        object.parent_id=object.raw_parent_id==-2?-2:mapped(base,object.raw_parent_id);
        object.type=i16(b,4);object.selector=i16(b,42);object.flags=u32(b,44);
        object.part=in_representations;
        object.node_word=native_node_word(object.selector);
        // FUN_10025ef0 keys variants by the REPR counter, so an OBJ group that follows
        // another without a REPR marker (TURRETB.BWD's fourth) re-registers the same
        // variant: the later record wins.
        std::optional<std::size_t> replaced;
        if(objects.contains(object.id)) {
            if(!in_representations)throw std::runtime_error("duplicate scene object ID "+std::to_string(object.id));
            replaced=objects.at(object.id);
            objects.erase(object.id);
        }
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
        scale_face_normals(object);
        object.local=math::make_transform(vector(b,18,1.0F/65536.0F),vector(b,30));
        object.base_local=object.local;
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
        if(replaced) {
            objects.emplace(object.id,*replaced);
            result.objects[*replaced]=std::move(object);
            continue;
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
    resolve_footstep_sound(project,result);
    return result;
}

Scene native_wreck_scene(const Scene& intact,const Scene& variant1) {
    Scene result=intact;
    for(auto& object:result.objects) {
        std::int16_t location=0;
        for(const auto& [id,loc]:intact.object_locations)if(id==object.id)location=loc;
        if(location==0) {object.meshes.clear();continue;}
        const auto replacement=std::find_if(variant1.objects.begin(),variant1.objects.end(),
            [&](const SceneObject& o) {return o.raw_id==object.raw_id;});
        if(replacement!=variant1.objects.end()) {
            object.mesh_id=replacement->mesh_id;
            object.mesh_name=replacement->mesh_name;
            object.meshes=replacement->meshes;
            object.flags=(object.flags&~0xf0u)|(replacement->flags&0xf0u);
        }
        if((object.flags&0xf0u)==0x70u)object.meshes.clear();
    }
    return result;
}

std::vector<NativeMeshRange> native_mesh_levels(const SceneObject& object) {
    std::vector<NativeMeshRange> levels;
    bool lod=false;
    for(std::size_t i=0;i<object.meshes.size();++i) {
        const auto& mesh=object.meshes[i];
        lod=lod||(mesh.flags&0x1000u)!=0;
        float threshold=0.0f;
        if(lod) {
            const auto underscore=mesh.name.find('_');
            if(underscore!=std::string::npos) {
                const auto suffix=std::string_view(mesh.name).substr(underscore+1);
                parse_float_prefix(suffix,threshold);
            }
        }
        if(levels.empty()||lod)levels.push_back({i,i+1,threshold});
        else levels.back().end=i+1;
    }
    // FUN_10029120 inserts equal thresholds after existing entries.
    std::stable_sort(levels.begin(),levels.end(),[](const auto& a,const auto& b){return a.threshold<b.threshold;});
    return levels;
}
NativeMeshRange native_mesh_level(const SceneObject& object,float depth,float camera_scale) {
    const auto levels=native_mesh_levels(object);
    if(levels.empty())return {};
    if(levels.front().threshold==0.0f)return levels.front();
    // FUN_10029b30 walks the chain while threshold * scale <= depth and keeps the last level
    // it passed (the head when even that one is farther): a level's threshold is the depth it
    // starts at, so "_1" is the full model up to the next level's threshold.
    auto chosen=levels.front();
    for(const auto& level:levels){if(level.threshold*camera_scale>depth)break;chosen=level;}
    return chosen;
}
std::vector<const SceneObject*> native_scene_draw_list(const Scene& scene) {
    std::vector<const SceneObject*> result;
    result.reserve(scene.objects.size());
    for(auto it=scene.objects.rbegin();it!=scene.objects.rend();++it)result.push_back(&*it);
    std::stable_sort(result.begin(),result.end(),[](const auto* a,const auto* b){return a->render_relink>b->render_relink;});
    return result;
}
void native_scene_relink(Scene& scene,SceneObject& object) noexcept {
    object.render_relink=++scene.render_relink_clock;
}

void apply_wreck_subtree(Scene& world,std::int32_t root_id,const Scene& wreck) {
    // Destruction/respawn changes the nodes outside FUN_10026490. Invalidate its
    // cached selection even when the next camera requests the previous index.
    for(auto& mover:world.mover_representations)if(mover.root==root_id)mover.current=-1;
    std::unordered_map<std::int32_t,std::size_t> index;
    for(std::size_t i=0;i<world.objects.size();++i)index.emplace(world.objects[i].id,i);
    for(auto& object:world.objects) {
        const SceneObject* node=&object;
        for(std::size_t n=0;n<=world.objects.size()&&node->id!=root_id;++n) {
            const auto parent=index.find(node->parent_id);
            if(parent==index.end()||&world.objects[parent->second]==node) {node=nullptr;break;}
            node=&world.objects[parent->second];
        }
        if(!node||node->id!=root_id)continue;
        const auto part=std::find_if(wreck.objects.begin(),wreck.objects.end(),
            [&](const SceneObject& o) {return o.raw_id==object.raw_id;});
        if(part==wreck.objects.end())continue;
        const auto location=std::find_if(wreck.object_locations.begin(),wreck.object_locations.end(),
            [&](const auto& pair){return pair.first==part->id;});
        const bool unlocated=!wreck.object_locations.empty() &&
            (location==wreck.object_locations.end() || location->second==0);
        // FUN_100260a0 hides unlocated wreck parts without calling FUN_10026160.
        if((object.flags&0xf0u)==0x50u && !unlocated)continue;
        object.mesh_id=part->mesh_id;
        object.mesh_name=part->mesh_name;
        object.meshes=part->meshes;
        object.flags=(object.flags&~0xf0u)|(part->flags&0xf0u);
        if(!object.meshes.empty())native_scene_relink(world,object);
    }
}

void bind_mover_representations(Scene& world,std::int32_t root,const Project& project,const Entry& entry) {
    SceneMoverRepresentations representations;representations.root=root;
    const auto base=load_scene(project,entry);
    for(const auto& part:base.objects) {
        const auto location=std::find_if(base.object_locations.begin(),base.object_locations.end(),
            [&](const auto& pair){return pair.first==part.id;});
        if(location==base.object_locations.end() || location->second==0)
            representations.unlocated_parts.push_back(part.raw_id);
    }
    for(std::size_t r=0;r<5;++r) {
        representations.parts[r]=base.objects;
        if(r==0 || r>=base.representation_count) continue;
        const auto variant=load_scene(project,entry,r);
        for(auto& part:representations.parts[r]) {
            const auto replacement=std::find_if(variant.objects.begin(),variant.objects.end(),
                [&](const auto& object){return object.raw_id==part.raw_id;});
            if(replacement!=variant.objects.end()) {
                part.mesh_id=replacement->mesh_id;part.mesh_name=replacement->mesh_name;
                part.meshes=replacement->meshes;part.flags=replacement->flags;
            }
        }
    }
    world.mover_representations.push_back(std::move(representations));
}

void apply_mover_representations(Scene& world,math::Vec3 eye,float camera_scale,
    std::int32_t player_root,bool internal_camera) {
    for(auto& mover:world.mover_representations) {
        const auto root=std::find_if(world.objects.begin(),world.objects.end(),
            [&](const auto& object){return object.id==mover.root;});
        if(root==world.objects.end()) continue;
        const auto delta=math::Vec3{root->world.translation.x-eye.x,root->world.translation.y-eye.y,
            root->world.translation.z-eye.z};
        // FUN_1001dc40's quantized bearing and table sine, then __ftol.
        const float yaw=native_heading_degrees(delta.x,delta.z);
        const bool use_x=std::abs(delta.x)>std::abs(delta.z);
        const float divisor=native_table_sin(yaw+(use_x?0.0f:90.0f));
        const float horizontal=std::abs(divisor)<1e-7f?0.0f:(use_x?delta.x:delta.z)/divisor;
        const float cosine=native_table_sin(native_heading_degrees(delta.y,horizontal)+90.0f);
        const auto depth=static_cast<std::int32_t>(std::abs(cosine)<1e-7f?0.0f:horizontal/cosine);
        std::size_t representation=depth<static_cast<std::int32_t>(3600.0f*camera_scale)?0:
            depth<static_cast<std::int32_t>(8500.0f*camera_scale)?1:
            depth<static_cast<std::int32_t>(22500.0f*camera_scale)?2:3;
        if(mover.destroyed) representation=mover.root==player_root?0:1;
        if(mover.root==player_root && internal_camera) representation=4;
        if(mover.current==static_cast<std::int32_t>(representation))continue;
        Scene variant;variant.objects=mover.parts[representation];
        for(auto& part:variant.objects) {
            const bool unlocated=std::find(mover.unlocated_parts.begin(),mover.unlocated_parts.end(),part.raw_id)!=mover.unlocated_parts.end();
            if(mover.destroyed)variant.object_locations.emplace_back(part.id,unlocated?0:1);
            if((part.flags&0xf0u)==0x70u || (mover.destroyed && unlocated))part.meshes.clear();
        }
        apply_wreck_subtree(world,mover.root,variant);
        mover.current=static_cast<std::int32_t>(representation);
    }
}

Scene mover_representation_scene(const Scene& world,std::int32_t root,std::size_t representation) {
    Scene out;
    out.gps_units=world.gps_units;
    out.render_relink_clock=world.render_relink_clock;
    std::unordered_map<std::int32_t,const SceneObject*> by_id;
    for(const auto& object:world.objects)by_id.emplace(object.id,&object);
    for(const auto& object:world.objects) {
        const SceneObject* node=&object;
        for(std::size_t n=0;n<=world.objects.size()&&node->id!=root;++n) {
            const auto parent=by_id.find(node->parent_id);
            if(parent==by_id.end()||parent->second==node) {node=nullptr;break;}
            node=parent->second;
        }
        if(node&&node->id==root)out.objects.push_back(object);
    }
    const auto mover=std::find_if(world.mover_representations.begin(),world.mover_representations.end(),
        [&](const auto& m){return m.root==root;});
    if(mover!=world.mover_representations.end()&&!mover->destroyed&&representation<mover->parts.size()&&
       mover->current!=static_cast<std::int32_t>(representation)) {
        Scene variant;variant.objects=mover->parts[representation];
        for(auto& part:variant.objects)if((part.flags&0xf0u)==0x70u)part.meshes.clear();
        apply_wreck_subtree(out,root,variant);
    }
    return out;
}

void seat_mover_root_parts(Scene& scene,std::int32_t root_id) {
    if(root_id==-1)
        for(const auto& object:scene.objects)
            if(!object.part&&(object.raw_parent_id==-1||object.raw_parent_id==-2)) {root_id=object.id;break;}
    if(root_id==-1)return;
    bool seated=false;
    for(auto& object:scene.objects)
        if(object.part&&object.parent_id==root_id) {
            object.local=object.base_local=math::Transform{};
            seated=true;
        }
    if(seated)recompute_scene_world_transforms(scene);
}

void recompute_scene_world_transforms(Scene& scene) {
    std::unordered_map<std::int32_t,std::size_t> index_by_id;
    index_by_id.reserve(scene.objects.size());
    for(std::size_t i=0;i<scene.objects.size();++i) {
        index_by_id.emplace(scene.objects[i].id,i);
    }
    std::vector<std::uint8_t> state(scene.objects.size(),0);
    auto compute=[&](auto& self,std::size_t idx)->void {
        if(state[idx]==2)return;
        if(state[idx]==1) {
            scene.objects[idx].world=scene.objects[idx].local;
            state[idx]=2;
            return;
        }
        state[idx]=1;
        auto& obj=scene.objects[idx];
        obj.world=obj.local;
        if(obj.raw_parent_id!=-1&&obj.raw_parent_id!=-2) {
            const auto it=index_by_id.find(obj.parent_id);
            if(it!=index_by_id.end()) {
                self(self,it->second);
                obj.world=math::compose(scene.objects[it->second].world,obj.local);
            }
        }
        state[idx]=2;
    };
    for(std::size_t i=0;i<scene.objects.size();++i) {
        compute(compute,i);
    }
}

namespace {
void apply_track_delta(SceneObject& obj,std::int32_t track_type,float delta) {
    if(track_type==0) {
        obj.local.translation.x+=delta;
    } else if(track_type==1) {
        obj.local.translation.y+=delta;
    } else if(track_type==2) {
        obj.local.translation.z+=delta;
    } else if(track_type==3) {
        const auto rot=math::make_transform({delta,0.0F,0.0F});
        obj.local.rotation=math::compose(rot,{obj.local.rotation,{}}).rotation;
    } else if(track_type==4) {
        const auto rot=math::make_transform({0.0F,delta,0.0F});
        obj.local.rotation=math::compose(rot,{obj.local.rotation,{}}).rotation;
    } else if(track_type==5) {
        const auto rot=math::make_transform({0.0F,0.0F,delta});
        obj.local.rotation=math::compose(rot,{obj.local.rotation,{}}).rotation;
    }
}

// FUN_100196a0 (0x1001a498, 0x1001a4da) rewrites a 'Mech's two torso nodes every frame with
// FUN_1000ffe0, which sets a rotation outright: the pitch node (THNG 1, mover +0x64) to the
// elevation and the twist node (THNG 0, +0x60) to (object +0x68, the twist, 0). What a TSK:3
// rotation track (types 3..5, FUN_10010020) has turned such a node is therefore gone by the
// time it is drawn; its translation tracks (FUN_1000fef0) stay.
bool torso_rotation_track(std::span<const std::int32_t> thng,std::int32_t object_id,std::int32_t track_type) {
    if(track_type<3||track_type>5)return false;
    for(std::size_t i=0;i<std::min<std::size_t>(thng.size(),2);++i)if(thng[i]==object_id)return true;
    return false;
}

void apply_pivots_and_recompute(Scene& scene,
                                const std::unordered_map<std::int32_t,std::size_t>& index_by_id,
                                float torso_yaw_deg,float torso_pitch_deg) {
    if(torso_yaw_deg!=0.0F&&!scene.thng_object_ids.empty()) {
        const auto it=index_by_id.find(scene.thng_object_ids[0]);
        if(it!=index_by_id.end()) {
            apply_track_delta(scene.objects[it->second],4,torso_yaw_deg);
        }
    }
    if(torso_pitch_deg!=0.0F&&scene.thng_object_ids.size()>=2) {
        const auto it=index_by_id.find(scene.thng_object_ids[1]);
        if(it!=index_by_id.end()) {
            apply_track_delta(scene.objects[it->second],3,torso_pitch_deg);
        }
    }
    recompute_scene_world_transforms(scene);
}
}

void apply_animation_pose(Scene& scene,const Animation& anim,float frame_cursor,
                          float torso_yaw_deg,float torso_pitch_deg) {
    std::unordered_map<std::int32_t,std::size_t> index_by_id;
    index_by_id.reserve(scene.objects.size());
    for(std::size_t i=0;i<scene.objects.size();++i) {
        scene.objects[i].local=scene.objects[i].base_local;
        index_by_id.emplace(scene.objects[i].id,i);
    }
    if(anim.frame_count<=0||anim.tracks.empty()) {
        apply_pivots_and_recompute(scene,index_by_id,torso_yaw_deg,torso_pitch_deg);
        return;
    }
    const float clamped=std::clamp(frame_cursor,0.0F,static_cast<float>(anim.frame_count-1));
    const int f0=static_cast<int>(std::floor(clamped));
    const float frac=clamped-static_cast<float>(f0);

    for(const auto& binding:scene.anim_bindings) {
        if(binding.track_index<0||static_cast<std::size_t>(binding.track_index)>=anim.tracks.size())continue;
        const auto it=index_by_id.find(binding.object_id);
        if(it==index_by_id.end())continue;
        const auto& track=anim.tracks[static_cast<std::size_t>(binding.track_index)];
        float cumulative=0.0F;
        const int limit=std::min<int>(f0,static_cast<int>(track.values.size())-1);
        for(int k=0;k<=limit;++k) {
            cumulative+=track.values[static_cast<std::size_t>(k)];
        }
        if(frac>0.0F&&f0+1<static_cast<int>(track.values.size())) {
            cumulative+=frac*track.values[static_cast<std::size_t>(f0+1)];
        }
        if(torso_rotation_track(scene.thng_object_ids,binding.object_id,track.track_type))continue;
        apply_track_delta(scene.objects[it->second],track.track_type,cumulative);
    }
    apply_pivots_and_recompute(scene,index_by_id,torso_yaw_deg,torso_pitch_deg);
}

void apply_track_deltas_pose(Scene& scene,const Animation& anim,std::span<const float> track_deltas,
                             float torso_yaw_deg,float torso_pitch_deg) {
    std::unordered_map<std::int32_t,std::size_t> index_by_id;
    index_by_id.reserve(scene.objects.size());
    for(std::size_t i=0;i<scene.objects.size();++i) {
        scene.objects[i].local=scene.objects[i].base_local;
        index_by_id.emplace(scene.objects[i].id,i);
    }
    for(const auto& binding:scene.anim_bindings) {
        if(binding.flags==0||binding.track_index<0)continue;
        const auto track=static_cast<std::size_t>(binding.track_index);
        if(track>=track_deltas.size()||track>=anim.tracks.size())continue;
        const auto it=index_by_id.find(binding.object_id);
        if(it==index_by_id.end())continue;
        if(torso_rotation_track(scene.thng_object_ids,binding.object_id,anim.tracks[track].track_type))continue;
        apply_track_delta(scene.objects[it->second],anim.tracks[track].track_type,track_deltas[track]);
    }
    apply_pivots_and_recompute(scene,index_by_id,torso_yaw_deg,torso_pitch_deg);
}

void apply_subtree_track_deltas(Scene& world,std::int32_t root_id,const Animation& anim,
                                std::span<const float> track_deltas,float torso_yaw_deg,float torso_pitch_deg) {
    std::unordered_map<std::int32_t,std::size_t> index_by_id;
    std::unordered_multimap<std::int32_t,std::size_t> children;
    index_by_id.reserve(world.objects.size());
    for(std::size_t i=0;i<world.objects.size();++i) {
        const auto& object=world.objects[i];
        index_by_id.emplace(object.id,i);
        if(object.raw_parent_id!=-1&&object.raw_parent_id!=-2) children.emplace(object.parent_id,i);
    }
    // The root's local transform belongs to the mover (position and heading).
    std::unordered_set<std::size_t> subtree;
    std::vector<std::int32_t> pending{root_id};
    while(!pending.empty()) {
        const auto id=pending.back();
        pending.pop_back();
        const auto [first,last]=children.equal_range(id);
        for(auto it=first;it!=last;++it)
            if(subtree.insert(it->second).second) pending.push_back(world.objects[it->second].id);
    }
    const auto member=[&](std::int32_t id) -> std::optional<std::size_t> {
        const auto it=index_by_id.find(id);
        if(it==index_by_id.end()||!subtree.contains(it->second)) return std::nullopt;
        return it->second;
    };
    std::vector<std::size_t> thng;
    for(const auto id:world.thng_object_ids)
        if(const auto index=member(id)) thng.push_back(*index);
    std::vector<std::pair<std::size_t,std::size_t>> bound; // {object, track}
    for(const auto& binding:world.anim_bindings) {
        if(binding.flags==0||binding.track_index<0)continue;
        const auto track=static_cast<std::size_t>(binding.track_index);
        if(track>=track_deltas.size()||track>=anim.tracks.size())continue;
        if(const auto index=member(binding.object_id)) bound.emplace_back(*index,track);
    }
    for(const auto& [index,track]:bound) world.objects[index].local=world.objects[index].base_local;
    for(std::size_t i=0;i<std::min<std::size_t>(thng.size(),2);++i)
        world.objects[thng[i]].local=world.objects[thng[i]].base_local;
    std::vector<std::int32_t> torso;
    for(std::size_t i=0;i<std::min<std::size_t>(thng.size(),2);++i)torso.push_back(world.objects[thng[i]].id);
    for(const auto& [index,track]:bound) {
        if(torso_rotation_track(torso,world.objects[index].id,anim.tracks[track].track_type))continue;
        apply_track_delta(world.objects[index],anim.tracks[track].track_type,track_deltas[track]);
    }
    if(torso_yaw_deg!=0.0F&&!thng.empty()) apply_track_delta(world.objects[thng[0]],4,torso_yaw_deg);
    if(torso_pitch_deg!=0.0F&&thng.size()>=2) apply_track_delta(world.objects[thng[1]],3,torso_pitch_deg);
}

void apply_walk_cycle_pose(Scene& scene,const Animation& anim,float walk_phase_0_to_1,
                           float torso_yaw_deg,float torso_pitch_deg) {
    if(anim.frame_count<9) {
        const float cursor=(walk_phase_0_to_1-std::floor(walk_phase_0_to_1))*
                           static_cast<float>(std::max(1,anim.frame_count-1));
        apply_animation_pose(scene,anim,cursor,torso_yaw_deg,torso_pitch_deg);
        return;
    }
    std::unordered_map<std::int32_t,std::size_t> index_by_id;
    index_by_id.reserve(scene.objects.size());
    for(std::size_t i=0;i<scene.objects.size();++i) {
        scene.objects[i].local=scene.objects[i].base_local;
        index_by_id.emplace(scene.objects[i].id,i);
    }
    const float wrapped=walk_phase_0_to_1-std::floor(walk_phase_0_to_1);
    const float u=wrapped*6.0F;
    const int step=std::clamp(static_cast<int>(std::floor(u)),0,5);
    const float frac=u-static_cast<float>(step);

    for(const auto& binding:scene.anim_bindings) {
        if(binding.track_index<0||static_cast<std::size_t>(binding.track_index)>=anim.tracks.size())continue;
        const auto it=index_by_id.find(binding.object_id);
        if(it==index_by_id.end())continue;
        const auto& track=anim.tracks[static_cast<std::size_t>(binding.track_index)];
        if(track.values.size()<9)continue;
        float cumulative=track.values[0]+track.values[1]+track.values[2];
        for(int j=0;j<step;++j) {
            cumulative+=track.values[static_cast<std::size_t>(3+j)];
        }
        cumulative+=frac*track.values[static_cast<std::size_t>(3+step)];
        if(torso_rotation_track(scene.thng_object_ids,binding.object_id,track.track_type))continue;
        apply_track_delta(scene.objects[it->second],track.track_type,cumulative);
    }
    apply_pivots_and_recompute(scene,index_by_id,torso_yaw_deg,torso_pitch_deg);
}

std::optional<Animation> load_scene_animation(const Project& project,const Scene& scene) {
    const Entry* match=nullptr;
    if(scene.anim_id>=0) {
        for(const auto& e:project.entries()) {
            if(e.category=="ANIM"&&e.id==static_cast<std::uint16_t>(scene.anim_id)) {
                match=&e;
                break;
            }
        }
    }
    if(!match&&!scene.anim_name.empty()) {
        const auto q=folded(scene.anim_name);
        for(const auto& e:project.entries()) {
            if(e.category=="ANIM"&&(folded(e.name)==q||folded(e.filename)==q+".3di")) {
                match=&e;
                break;
            }
        }
    }
    if(!match)return std::nullopt;
    return parse_3di(project.data(*match));
}

namespace {
// FUN_10011950: the cell is the larger x/z extent of the node's mesh (its raw vertex
// floats, the whole extent when the node has children, a third otherwise), rounded up
// past a multiple of 0x4000; the recentre threshold is (size / 8 + size) / 2.
void configure_scrolling_ground(Scene& scene) {
    const auto it=std::find_if(scene.objects.begin(),scene.objects.end(),
        [&](const SceneObject& o){return o.id==scene.scrolling_ground;});
    if(it==scene.objects.end()||it->meshes.empty()||it->meshes.front().vertices.empty())return;
    float min_x=3.4e38F,max_x=-3.4e38F,min_z=3.4e38F,max_z=-3.4e38F;
    for(const auto& v:it->meshes.front().vertices) {
        max_x=std::max(max_x,static_cast<float>(v.x));min_x=std::min(min_x,static_cast<float>(v.x));
        max_z=std::max(max_z,static_cast<float>(v.z));min_z=std::min(min_z,static_cast<float>(v.z));
    }
    auto extent=std::max(static_cast<std::int32_t>(max_x-min_x),static_cast<std::int32_t>(max_z-min_z));
    if(extent<=0)return;
    const bool children=std::any_of(scene.objects.begin(),scene.objects.end(),
        [&](const SceneObject& o){return o.parent_id==it->id&&&o!=&*it;});
    if(!children)extent/=3;
    scene.scrolling_by_distance=children;
    scene.scrolling_cell_size=((extent>>14)+1)*0x4000;
    scene.scrolling_threshold=((scene.scrolling_cell_size>>3)+scene.scrolling_cell_size)>>1;
}
} // namespace

Scene load_world_scene(const Project& project,const Entry& entry,
                       std::size_t representation,const BwdWalkOptions& options) {
    if(entry.category!="BWD")throw std::invalid_argument("scene entry must be a BWD resource");
    std::unordered_map<std::uint16_t,const Entry*> polygons;
    std::unordered_map<std::string,const Entry*> polygons_by_name;
    for(const auto& asset:project.entries()) {
        if(asset.category=="POLY") {
            polygons.emplace(asset.id,&asset);
            polygons_by_name.emplace(folded(asset.name),&asset);
            polygons_by_name.emplace(folded(asset.filename),&asset);
        }
    }

    Scene result;
    std::unordered_map<std::int32_t,std::size_t> objects;
    std::unordered_set<std::int32_t> hidden_effect_ids;
    std::int64_t mon_counter=0,base=0;
    math::Vec3 global_offset{0.0F,0.0F,0.0F};
    struct PendingBlkx {
        math::Vec3 scale{1.0F,1.0F,1.0F};
        math::Vec3 rot_deg{0.0F,0.0F,0.0F};
        math::Vec3 trans{0.0F,0.0F,0.0F};
    } pending_blkx;
    std::vector<math::Transform> blk_stack;
    // The load's chunk table (DAT_10181e2c ids, FUN_10024c10 finds the last match). An OBJ with a
    // representation inside a BLK (FUN_10040ac0 -> FUN_10024cc0) and both OBJs of a GT
    // (0x1003c95a) enter it through FUN_10024c50, up to 0x402 chunk records (DAT_10181e3c); a
    // top-level BLK empties it (FUN_10024dc0) and FUN_10024ac0 frees it after the load.
    std::vector<std::int32_t> chunk_ids;
    std::size_t chunk_records=0;
    const auto register_chunk=[&](std::int32_t id) {
        if(std::find(chunk_ids.begin(),chunk_ids.end(),id)!=chunk_ids.end()||chunk_records>=0x402)return;
        ++chunk_records;
        chunk_ids.push_back(id);
    };
    std::vector<std::string> substitutions;
    std::size_t substitution_index=0;
    bool have_substitutions=false;
    std::vector<std::pair<Navpoint,std::uint16_t>> navp_slots;
    std::set<std::string> active_docs;
    std::size_t visited_docs=0;

    std::optional<std::filesystem::path> loose_root;
    if(options.loose_directory) {
        std::error_code ec;
        const auto canon=std::filesystem::canonical(*options.loose_directory,ec);
        if(!ec&&std::filesystem::is_directory(canon))loose_root=canon;
    }

    auto find_bwd_id=[&](int id)->const Entry* {
        for(const auto& e:project.entries())
            if(e.category=="BWD"&&e.id==id)return &e;
        return nullptr;
    };
    auto find_bwd_name=[&](const std::string& name)->const Entry* {
        auto q=folded(name);
        if(q.ends_with(".bwd"))q.resize(q.size()-4);
        for(const auto& e:project.entries())
            if(e.category=="BWD"&&folded(e.name)==q)return &e;
        return nullptr;
    };
    auto find_loose=[&](std::string name)->std::optional<std::filesystem::path> {
        if(!loose_root||name.empty())return std::nullopt;
        if(name.find('.')==std::string::npos)name+=".BWD";
        const auto q=folded(name);
        for(const auto& de:std::filesystem::directory_iterator(*loose_root)) {
            if(folded(de.path().filename().string())==q&&de.is_regular_file())
                return de.path();
        }
        return std::nullopt;
    };

    bool player_model_used=false;
    auto visit_doc=[&](auto& self,const BwdReference& ref,std::size_t depth)->void {
        if(depth>options.max_depth||visited_docs>=options.max_documents)return;
        const Entry* archive_entry=nullptr;
        std::optional<std::filesystem::path> loose_file;
        const std::vector<std::uint8_t>* written=nullptr;
        if(ref.id==-2||options.prefer_loose_files) {
            loose_file=find_loose(ref.name);
            if(!loose_file&&!ref.name.empty())written=project.loose_document(ref.name);
        }
        if(!loose_file&&!written) {
            if(ref.id>=0)archive_entry=find_bwd_id(ref.id);
            if(!archive_entry&&!ref.name.empty())archive_entry=find_bwd_name(ref.name);
        }
        if(!archive_entry&&!loose_file&&!written) {
            result.limitations.push_back("Skipped missing BWD reference: "+ref.name);
            return;
        }
        const std::string doc_key=archive_entry
            ? ("archive:"+std::to_string(archive_entry->id))
            : written ? ("written:"+folded(ref.name)) : ("loose:"+loose_file->generic_string());
        if(!active_docs.insert(doc_key).second)return;
        ++visited_docs;

        std::vector<std::uint8_t> loose_bytes;
        if(loose_file) {
            std::ifstream f(*loose_file,std::ios::binary|std::ios::ate);
            if(f) {
                const auto sz=f.tellg();
                if(sz>0) {
                    loose_bytes.resize(static_cast<std::size_t>(sz));
                    f.seekg(0);
                    f.read(reinterpret_cast<char*>(loose_bytes.data()),sz);
                }
            }
        }
        const Bytes doc_bytes=archive_entry?project.data(*archive_entry):written?Bytes(*written):Bytes(loose_bytes);
        const auto chunks=parse_bwd(doc_bytes);
        const std::string doc_name=archive_entry?archive_entry->name:written?ref.name:loose_file->stem().string();
        result.order_events.push_back({SceneOrderEvent::Kind::Document,doc_name,0,0,{}});
        // FUN_1003bb70 local [esp+0x38]: AFFL sets the team of later GTs in this document.
        std::int32_t affiliation=-1;
        const auto target_mask=[](std::uint16_t value) {
            std::uint32_t mask=value; // FUN_1003bb50
            if(mask&0x730u)mask|=0x730u;
            if(mask&3u)mask|=3u;
            return static_cast<std::uint16_t>(mask);
        };

        std::size_t doc_reps=0;
        for(const auto& ch:chunks)if(ch.tag=="REPR")++doc_reps;
        result.representation_count=std::max(result.representation_count,std::max<std::size_t>(1,doc_reps));
        const std::size_t target_rep=(doc_reps>0&&representation<doc_reps)?representation:0;

        std::size_t current_rep=0;
        bool in_reps=false;
        for(const auto& chunk:chunks) {
            const auto b=chunk.payload;
            if(chunk.tag=="REPR") {
                if(in_reps)++current_rep;
                in_reps=true;
                continue;
            }
            if(chunk.tag=="ENDR") {
                in_reps=false;
                continue;
            }
            if(chunk.tag=="MON") {
                mon_counter+=0x10000;
                base=mon_counter;
                continue;
            }
            if(chunk.tag=="MOFF") {
                base=0;
                continue;
            }
            if(chunk.tag=="STBL") {
                substitutions.clear();
                substitution_index=0;
                for(std::size_t off=0;off+12<=b.size();off+=12)
                    substitutions.push_back(cstr(b.subspan(off,12)));
                have_substitutions=true;
                continue;
            }
            if(chunk.tag=="INCL"&&b.size()>=2) {
                BwdReference next{i16(b,0),b.size()>2?cstr(b.subspan(2,std::min<std::size_t>(12,b.size()-2))):std::string{}};
                if((next.id==-1||next.id==-2)&&!next.name.empty()&&next.name.front()=='^') {
                    if(have_substitutions&&substitution_index<substitutions.size())
                        next.name=substitutions[substitution_index++];
                }
                self(self,next,depth+1);
                continue;
            }
            if(chunk.tag=="GPS"&&b.size()>=40) {
                GpsUnitPlacement unit;
                unit.mek_id=i16(b,0);
                unit.bwd_id=i16(b,2);
                unit.star_id=b.size()>4?b[4]:0;
                unit.is_leader=b.size()>5?b[5]:0;
                unit.is_ai=b.size()>6?b[6]:0;
                unit.navp_slot=b.size()>=26?u16(b,24):0;
                unit.object_flags=b.size()>=28?u16(b,26):0; // Object +0x14 (0x1003d147).
                for(std::size_t w=0;w<unit.ai_words.size();++w) unit.ai_words[w]=u16(b,8+w*2);
                result.order_events.push_back({SceneOrderEvent::Kind::Unit,doc_name,
                    target_mask(unit.navp_slot),result.gps_units.size(),{}});
                unit.bwd_name=cstr(b.subspan(28,std::min<std::size_t>(12,b.size()-28)));
                if(b.size()>=46)unit.mek_name=cstr(b.subspan(37,9));
                if(b.size()>=68)unit.callsign=cstr(b.subspan(46,22));
                if(b.size()>=90)unit.pilot_name=cstr(b.subspan(68,22));
                if(unit.is_ai==0&&options.player_model&&!player_model_used) {
                    unit.bwd_id=-1;unit.bwd_name=*options.player_model;player_model_used=true;
                }

                const std::size_t obj_before=result.objects.size();
                self(self,BwdReference{unit.bwd_id,unit.bwd_name},depth+1);
                for(std::size_t k=obj_before;k<result.objects.size();++k) {
                    if(result.objects[k].raw_parent_id==-1||result.objects[k].raw_parent_id==-2) {
                        unit.root_object_id=result.objects[k].id;
                        break;
                    }
                }
                result.gps_units.push_back(std::move(unit));
                continue;
            }
            // BLKX stages the next BLK transform (FUN_100250b0); BLK pushes it (FUN_10024dc0) and
            // ENDB pops (FUN_10025080).
            if(chunk.tag=="BLKX"&&b.size()>=36) {
                pending_blkx.scale=vector(b,0);
                pending_blkx.rot_deg=vector(b,12,1.0F/65536.0F);
                pending_blkx.trans=vector(b,24);
                continue;
            }
            if(chunk.tag=="BLK"&&blk_stack.empty())chunk_ids.clear();
            if(chunk.tag=="BLK"&&b.size()>=24) {
                const float cx=static_cast<float>(i32(b,0))+static_cast<float>(i32(b,12))*0.5F;
                const float cy=static_cast<float>(i32(b,4))+static_cast<float>(i32(b,16))*0.5F;
                const float cz=static_cast<float>(i32(b,8))+static_cast<float>(i32(b,20))*0.5F;
                const auto t_neg=math::make_transform({},{-cx,-cy,-cz});
                const auto t_rot=math::make_transform(pending_blkx.rot_deg,{});
                const auto t_tr=math::make_transform({},pending_blkx.trans);
                const auto t_pos=math::make_transform({},{cx,cy,cz});
                auto blk_tf=math::compose(t_pos,math::compose(t_tr,math::compose(t_rot,t_neg)));
                if(!blk_stack.empty())blk_tf=math::compose(blk_stack.back(),blk_tf);
                blk_stack.push_back(blk_tf);
                pending_blkx=PendingBlkx{};
                continue;
            }
            if(chunk.tag=="ELSB") {
                continue;
            }
            if(chunk.tag=="ENDB") {
                if(!blk_stack.empty())blk_stack.pop_back();
                continue;
            }
            if(chunk.tag=="GOFF"&&b.size()>=12) {
                global_offset=vector(b,0);
                continue;
            }
            if(chunk.tag=="POS"&&b.size()>=14) {
                const auto tid=mapped(base,i16(b,0));
                const auto it=objects.find(tid);
                if(it!=objects.end()) {
                    result.objects[it->second].local.translation=vector(b,2);
                    result.objects[it->second].base_local.translation=result.objects[it->second].local.translation;
                }
                continue;
            }
            if(chunk.tag=="ROT"&&b.size()>=14) {
                const auto tid=mapped(base,i16(b,0));
                const auto it=objects.find(tid);
                if(it!=objects.end()) {
                    result.objects[it->second].local.rotation=math::make_transform(vector(b,2)).rotation;
                    result.objects[it->second].base_local.rotation=result.objects[it->second].local.rotation;
                }
                continue;
            }
            if((chunk.tag=="BTHG"||chunk.tag=="XPLO")&&b.size()>=2) {
                const auto raw_id=i16(b,0);
                if(raw_id!=-1)hidden_effect_ids.insert(mapped(base,raw_id));
                if(chunk.tag=="BTHG"&&b.size()>=4&&raw_id!=-1&&result.projectile_slots.size()<0xaf)
                    result.projectile_slots.push_back({mapped(base,raw_id),i16(b,2)});
                if(chunk.tag=="XPLO") {
                    if(b.size()<6)throw std::runtime_error("short XPLO record");
                    if(result.effect_slots.size()<256) {
                        const auto type=i16(b,4);
                        result.effect_slots.push_back({raw_id==-1?-1:mapped(base,raw_id),
                            i16(b,2),static_cast<std::int16_t>(type<0||type>31?3:type)});
                    }
                }
                continue;
            }
            if(chunk.tag=="AFFL"&&b.size()>=4) {
                affiliation=static_cast<std::int32_t>(u32(b,0));
                continue;
            }
            if(chunk.tag=="GT"&&b.size()>=18) {
                result.order_events.push_back({SceneOrderEvent::Kind::Object,doc_name,
                    target_mask(u16(b,0x12)),result.ground_targets.size(),{}});
                const auto gt=decode_gt(b);
                SceneGroundTarget sgt;
                sgt.raw_intact_id=gt.intact_object_id;
                sgt.raw_destroyed_id=gt.destroyed_object_id;
                sgt.intact_object_id=(gt.intact_object_id>=0)?mapped(base,gt.intact_object_id):-1;
                sgt.destroyed_object_id=(gt.destroyed_object_id>=0)?mapped(base,gt.destroyed_object_id):-1;
                if(gt.intact_object_id!=-1) { // 0x1003c94b: no intact OBJ, no chunks at all.
                    register_chunk(mapped(base,gt.intact_object_id));
                    if(gt.destroyed_object_id!=-1)register_chunk(mapped(base,gt.destroyed_object_id));
                }
                sgt.hit_points=gt.hit_points;
                sgt.flags=b.size()>=0x16?u16(b,0x14):0;       // GT runtime +0x00 (0x1003c8f7).
                sgt.team=affiliation;                        // GT runtime +0x0c.
                if(b.size()>0x18) sgt.name=cstr(b.subspan(0x18,std::min<std::size_t>(0x16,b.size()-0x18)));
                if(b.size()>0x2e) sgt.contents=cstr(b.subspan(0x2e,std::min<std::size_t>(0x16,b.size()-0x2e)));
                result.ground_targets.push_back(sgt);
                continue;
            }
            if(chunk.tag=="PTBL"&&b.size()>=64) {
                result.paths.push_back(decode_ptbl(b));
                continue;
            }
            if(chunk.tag=="FTBL"&&b.size()>=16) {
                result.formations.push_back(decode_ftbl(b));
                continue;
            }
            if(chunk.tag=="STAR"||chunk.tag=="MTBL") {
                result.order_events.push_back({chunk.tag=="STAR"?SceneOrderEvent::Kind::Star:SceneOrderEvent::Kind::Mtbl,
                    doc_name,0,0,std::vector<std::uint8_t>(b.begin(),b.end())});
                continue;
            }
            if(chunk.tag=="HTXT") {
                result.unknown_object_text=cstr(b);
                continue;
            }
            if(chunk.tag=="SCRG"&&b.size()>=2) {
                result.scrolling_ground=mapped(base,i16(b,0)); // 0x1003c3ea: FUN_10040aa0 id
                continue;
            }
            if(chunk.tag=="NAVP"&&b.size()>=50) {
                result.order_events.push_back({SceneOrderEvent::Kind::Navpoint,doc_name,
                    target_mask(u16(b,26)),result.navpoints.size(),{}});
                auto nav=parse_navp(b);
                // FUN_10025140 (0x1003cc1a): inside a BLK the record's (x, y, z) goes through the
                // block's world matrix (DAT_10181e48); x and z are kept, y is not. No shipped
                // mission places a NAVP inside a block, so this is the identity for them.
                if(!blk_stack.empty()) {
                    const auto p=blk_stack.back().apply({static_cast<float>(nav.x),static_cast<float>(nav.y),
                        static_cast<float>(nav.z)});
                    nav.x=static_cast<std::int32_t>(std::lround(p.x));
                    nav.z=static_cast<std::int32_t>(std::lround(p.z));
                }
                const auto slot_id=u16(b,26);
                navp_slots.emplace_back(nav,slot_id);
                result.navpoints.push_back(nav);
                continue;
            }
            if(in_reps&&current_rep!=target_rep)continue;
            if(chunk.tag!="OBJ") {
                const auto records=result.task_records.size();
                parse_scene_control_chunk(chunk,base,result);
                if(result.task_records.size()>records) {
                    // 0x1003cefe: atoi of the descriptor's object field, -1 without one.
                    const auto descriptor=cstr(b.subspan(6));
                    const auto semi=descriptor.find(';');
                    const auto id=semi==std::string::npos ? -1
                        : mapped(base,static_cast<std::int16_t>(std::atoi(descriptor.substr(0,semi).c_str())));
                    result.task_records.back().chunk=id!=-1&&
                        std::find(chunk_ids.begin(),chunk_ids.end(),id)!=chunk_ids.end();
                }
                continue;
            }
            if(b.size()<52)continue;
            if(!blk_stack.empty()&&i16(b,48)!=-1)register_chunk(mapped(base,i16(b,0)));
            SceneObject object;
            object.raw_id=i16(b,0);
            object.raw_parent_id=i16(b,2);
            object.id=mapped(base,object.raw_id);
            object.parent_id=(object.raw_parent_id==-1||object.raw_parent_id==-2)
                ? static_cast<std::int32_t>(object.raw_parent_id)
                : mapped(base,object.raw_parent_id);
            object.type=i16(b,4);
            object.selector=i16(b,42);
            object.flags=u32(b,44);
            object.part=in_reps;
            object.node_word=native_node_word(object.selector);

            const auto signed_mesh_id=i16(b,48);
            const Entry* mesh_entry=nullptr;
            if(signed_mesh_id>=0) {
                object.mesh_id=static_cast<std::uint16_t>(signed_mesh_id);
                const auto mit=polygons.find(object.mesh_id);
                if(mit!=polygons.end())mesh_entry=mit->second;
            } else if(b.size()>50) {
                const auto ext_name=folded(cstr(b.subspan(50)));
                const auto mit=polygons_by_name.find(ext_name);
                if(mit!=polygons_by_name.end()) {
                    mesh_entry=mit->second;
                    object.mesh_id=mesh_entry->id;
                }
            }
            if(!mesh_entry)continue;
            object.mesh_name=mesh_entry->filename;
            object.meshes=parse_wtb(project.data(*mesh_entry));
            object.scale=vector(b,6);
            if(object.scale.x==0)object.scale.x=1;
            if(object.scale.y==0)object.scale.y=1;
            if(object.scale.z==0)object.scale.z=1;
            scale_face_normals(object);

            auto pos=vector(b,30);
            pos.x+=global_offset.x;
            pos.y+=global_offset.y;
            pos.z+=global_offset.z;
            object.local=math::make_transform(vector(b,18,1.0F/65536.0F),pos);
            if((object.raw_parent_id==-1||object.raw_parent_id==-2)&&!blk_stack.empty()) {
                object.local=math::compose(blk_stack.back(),object.local);
            }
            object.base_local=object.local;
            object.world=object.local;
            objects[object.id]=result.objects.size();
            result.objects.push_back(std::move(object));
        }
        active_docs.erase(doc_key);
    };

    visit_doc(visit_doc,BwdReference{static_cast<std::int16_t>(entry.id),entry.name},0);

    // If a planet-only *PLT1.BWD was passed directly, also assemble its companion *WLD1.BWD
    if(result.objects.empty()&&entry.name.size()>=5) {
        const auto fname=folded(entry.name);
        if(fname.ends_with("plt1")) {
            const auto prefix=entry.name.substr(0,entry.name.size()-4);
            if(const auto* wld=find_bwd_name(prefix+"WLD1")) {
                visit_doc(visit_doc,BwdReference{static_cast<std::int16_t>(wld->id),wld->name},0);
            }
        }
    }

    // Filter out hidden BTHG/XPLO template objects and any descendants
    if(!hidden_effect_ids.empty()) {
        bool changed=true;
        while(changed) {
            changed=false;
            for(const auto& obj:result.objects) {
                if(!hidden_effect_ids.contains(obj.id)&&
                   obj.raw_parent_id!=-1&&obj.raw_parent_id!=-2&&
                   hidden_effect_ids.contains(obj.parent_id)) {
                    hidden_effect_ids.insert(obj.id);
                    changed=true;
                }
            }
        }
        for(const auto& object:result.objects)
            if(hidden_effect_ids.contains(object.id))result.effect_templates.push_back(object);
        std::erase_if(result.objects,[&](const SceneObject& obj) { return hidden_effect_ids.contains(obj.id); });
        objects.clear();
        for(std::size_t i=0;i<result.objects.size();++i) {
            objects.emplace(result.objects[i].id,i);
        }
    }

    // Apply GT (Ground Target) visibility flags (FUN_100252e0 at 0x100252e0): the intact
    // object's hierarchy record gets +0xc |= 0x400 and +0x10 |= 0x200, and FUN_10025620 writes
    // +0x10 to the loaded object's word +2 (FUN_10029490), the flags kept here. That 0x200 makes
    // projectiles damage it (FUN_100427b0, 0x10042e22), collisions damage it (FUN_1000cb30) and
    // the player's bump sound 0xc8 (FUN_100196a0). The destroyed rubble object is hidden until
    // destroyed (SceneObject::hidden; record +0xc 0x800).
    for(const auto& gt:result.ground_targets) {
        if(gt.intact_object_id!=-1) {
            const auto it=objects.find(gt.intact_object_id);
            if(it!=objects.end()) {
                result.objects[it->second].flags|=0x200u;
            }
        }
        if(gt.destroyed_object_id!=-1) {
            const auto it=objects.find(gt.destroyed_object_id);
            if(it!=objects.end()) {
                result.objects[it->second].hidden=true;
            }
        }
    }

    // A static preview placement for the scene viewer: the star's NAVP slot
    // ((star + 1) << 8 | 0x30) with 600-unit offsets. The game's placement is
    // Simulation::place_teams_at_drop_navs (SimMain's FUN_1000a1c0 per team); FUN_1003ddc0,
    // previously cited here, is an empty loop.
    if(!result.gps_units.empty()&&!navp_slots.empty()) {
        std::unordered_map<std::uint8_t,int> star_member_count;
        for(auto& unit:result.gps_units) {
            const int member_idx=star_member_count[unit.star_id]++;
            const std::uint16_t target_slot=static_cast<std::uint16_t>(((unit.star_id+1u)<<8u)|0x30u);
            const Navpoint* chosen_nav=&navp_slots.front().first;
            for(const auto& [nav,slot]:navp_slots) {
                if(slot==target_slot) {
                    chosen_nav=&nav;
                    break;
                }
            }
            const float side=(member_idx==0)?0.0F:((member_idx%2==1)?1.0F:-1.0F)*static_cast<float>((member_idx+1)/2)*600.0F;
            const float back=(member_idx==0)?0.0F:-static_cast<float>((member_idx+1)/2)*600.0F;
            unit.spawn_position={
                static_cast<float>(chosen_nav->x)+side,
                static_cast<float>(chosen_nav->y),
                static_cast<float>(chosen_nav->z)+back};
            unit.spawn_yaw_deg=static_cast<float>(chosen_nav->yaw_deg);
            if(unit.root_object_id!=-1) {
                const auto it=objects.find(unit.root_object_id);
                if(it!=objects.end()) {
                    result.objects[it->second].local=math::make_transform(
                        {0.0F,unit.spawn_yaw_deg,0.0F},unit.spawn_position);
                    result.objects[it->second].base_local=result.objects[it->second].local;
                }
            }
        }
    }

    configure_scrolling_ground(result);
    recompute_scene_world_transforms(result);
    resolve_footstep_sound(project,result);
    return result;
}

void set_scrolling_ground_visible(Scene& scene,bool visible) {
    for(auto& object:scene.objects)
        if(object.id==scene.scrolling_ground&&object.hidden==visible) {
            object.hidden=!visible;
            if(visible)native_scene_relink(scene,object);
        }
}

bool update_scrolling_ground(Scene& scene,math::Vec3 camera) {
    if(scene.scrolling_cell_size<=0)return false;
    const auto size=scene.scrolling_cell_size;
    const auto x=static_cast<std::int32_t>(camera.x),z=static_cast<std::int32_t>(camera.z); // __ftol
    std::int32_t cx=scene.scrolling_cell_x,cz=scene.scrolling_cell_z;
    if(!scene.scrolling_by_distance) {
        cx=x/size;cz=z/size;
    } else if(std::abs(x-scene.scrolling_origin_x)>scene.scrolling_threshold ||
              std::abs(z-scene.scrolling_origin_z)>scene.scrolling_threshold) {
        cx=((x<0?-size:size)/2+x)/size;
        cz=((z<0?-size:size)/2+z)/size;
    }
    if(cx==scene.scrolling_cell_x&&cz==scene.scrolling_cell_z)return false;
    scene.scrolling_cell_x=cx;scene.scrolling_cell_z=cz;
    scene.scrolling_origin_x=cx*size;scene.scrolling_origin_z=cz*size;
    for(auto& object:scene.objects) {
        if(object.id!=scene.scrolling_ground)continue;
        // FUN_1000fec0(node, x, 0, z): the node's translation.
        object.local.translation={static_cast<float>(scene.scrolling_origin_x),0.0F,
                                  static_cast<float>(scene.scrolling_origin_z)};
        object.base_local.translation=object.local.translation;
        native_scene_relink(scene,object);
        return true;
    }
    return false;
}

void face_scene_sprites(Scene& scene,math::Vec3 camera,bool map_active) {
    bool turned=false;
    for(auto& object:scene.objects) {
        const auto subtype=object.flags&0xf0u;
        if(subtype!=0x10u&&subtype!=0x60u)continue;
        const auto& at=object.world.translation; // FUN_1000fe80
        const float heading=map_active?180.0F:native_effect_heading(camera.x-at.x,camera.z-at.z);
        const float pitch=map_active?-45.0F:0.0F;
        object.local.rotation=math::make_transform({pitch,heading,0.0F}).rotation;
        turned=true;
    }
    if(turned)recompute_scene_world_transforms(scene);
}

// ============================================================================
// TerrainCollider: 2D XZ Quadtree over object.type == 5 (FUN_1000ccc0, FUN_1000d6f0)
// ============================================================================

void TerrainCollider::clear() {
    faces_.clear();
    nodes_.clear();
}

bool TerrainCollider::point_in_polygon_xz(
    std::span<const math::Vec3> verts, float x, float z) noexcept {
    const std::size_t n = verts.size();
    if (n < 3) return false;

    // Fast 4-quadrant XZ bounding check matching FUN_10010ff0 (uVar8 == 0x0f)
    unsigned int mask = 0;
    for (std::size_t i = 0; i < n && mask != 0x0fu; ++i) {
        mask |= (x < verts[i].x) ? 2u : 1u;
        mask |= (z < verts[i].z) ? 8u : 4u;
    }
    if (mask != 0x0fu) return false;

    // Jordan curve / half-plane crossing check in XZ plane (FUN_10010ff0)
    bool inside = false;
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        const float xi = verts[i].x, zi = verts[i].z;
        const float xj = verts[j].x, zj = verts[j].z;

        // Check if query point lies directly on a horizontal edge
        if (zi == z && zj == z) {
            if ((x >= std::min(xi, xj)) && (x <= std::max(xi, xj))) return true;
            continue;
        }
        const bool intersects = ((zi > z) != (zj > z));
        if (intersects) {
            const float x_cross = xi + (z - zi) * (xj - xi) / (zj - zi);
            if (std::abs(x_cross - x) <= 1e-4f) return true;
            if (x < x_cross) inside = !inside;
        }
    }
    return inside;
}

float TerrainCollider::solve_plane_y(const TerrainFace& face, float x, float z) noexcept {
    if (face.vertices.empty()) return 0.0f;
    const auto& v0 = face.vertices[0];
    if (std::abs(face.normal.y) <= 1e-6f) return v0.y;
    // Matches FUN_10010550: y = v0.y - ((x - v0.x)*nx + (z - v0.z)*nz) / ny
    return v0.y - ((x - v0.x) * face.normal.x + (z - v0.z) * face.normal.z) / face.normal.y;
}

void TerrainCollider::build_from_scene(const Scene& scene) {
    clear();

    float global_xmin = 3.4e38f, global_xmax = -3.4e38f;
    float global_zmin = 3.4e38f, global_zmax = -3.4e38f;

    for (const auto& obj : scene.objects) {
        // FUN_10040ac0 calls FUN_1000ccc0 when object.type == 5 (ground/mountain terrain mesh)
        if (obj.type != 5 || obj.hidden) continue;

        for (const auto& mesh : obj.meshes) {
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 3) continue;

                TerrainFace tf;
                tf.object_id = obj.id;
                tf.vertices.reserve(face.indices.size());
                tf.xmin = 3.4e38f; tf.xmax = -3.4e38f;
                tf.ymin = 3.4e38f; tf.ymax = -3.4e38f;
                tf.zmin = 3.4e38f; tf.zmax = -3.4e38f;

                bool valid = true;
                for (const auto idx : face.indices) {
                    if (idx >= mesh.vertices.size()) {
                        valid = false;
                        break;
                    }
                    const auto& raw = mesh.vertices[idx];
                    const auto wpos = obj.world.apply({
                        static_cast<float>(raw.x) * obj.scale.x,
                        static_cast<float>(raw.y) * obj.scale.y,
                        static_cast<float>(raw.z) * obj.scale.z});
                    tf.vertices.push_back(wpos);
                    tf.xmin = std::min(tf.xmin, wpos.x); tf.xmax = std::max(tf.xmax, wpos.x);
                    tf.ymin = std::min(tf.ymin, wpos.y); tf.ymax = std::max(tf.ymax, wpos.y);
                    tf.zmin = std::min(tf.zmin, wpos.z); tf.zmax = std::max(tf.zmax, wpos.z);
                }
                if (!valid || tf.vertices.size() < 3) continue;

                // Compute face plane normal via cross product
                const auto& v0 = tf.vertices[0];
                const auto& v1 = tf.vertices[1];
                const auto& v2 = tf.vertices[2];
                const float ux = v1.x - v0.x, uy = v1.y - v0.y, uz = v1.z - v0.z;
                const float vx = v2.x - v0.x, vy = v2.y - v0.y, vz = v2.z - v0.z;
                float nx = uy * vz - uz * vy;
                float ny = uz * vx - ux * vz;
                float nz = ux * vy - uy * vx;
                const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len <= 1e-6f) continue;
                nx /= len; ny /= len; nz /= len;

                // Orient terrain surface normal upward for height clamping (FUN_1000d6f0 checks ny > 0)
                if (ny < 0.0f) {
                    nx = -nx; ny = -ny; nz = -nz;
                }
                if (ny <= 1e-4f) continue; // Ignore purely vertical walls for ground height clamping

                tf.normal = {nx, ny, nz};
                global_xmin = std::min(global_xmin, tf.xmin);
                global_xmax = std::max(global_xmax, tf.xmax);
                global_zmin = std::min(global_zmin, tf.zmin);
                global_zmax = std::max(global_zmax, tf.zmax);
                faces_.push_back(std::move(tf));
            }
        }
    }

    if (faces_.empty()) return;

    std::vector<std::size_t> all_indices(faces_.size());
    for (std::size_t i = 0; i < faces_.size(); ++i) all_indices[i] = i;

    build_node(all_indices, global_xmin, global_xmax, global_zmin, global_zmax, 0);
}

int TerrainCollider::build_node(
    const std::vector<std::size_t>& candidate_faces,
    float xmin, float xmax, float zmin, float zmax, int depth) {
    // Filter faces overlapping [xmin..xmax, zmin..zmax] and compute [ymin..ymax] (FUN_1000d110)
    std::vector<std::size_t> overlapping;
    overlapping.reserve(candidate_faces.size());
    float ymin = 3.4e38f;
    float ymax = -3.4e38f;

    for (const auto f_idx : candidate_faces) {
        const auto& f = faces_[f_idx];
        if (f.xmin <= xmax && xmin <= f.xmax && f.zmin <= zmax && zmin <= f.zmax) {
            overlapping.push_back(f_idx);
            ymin = std::min(ymin, f.ymin);
            ymax = std::max(ymax, f.ymax);
        }
    }
    if (overlapping.empty()) return -1;

    const int node_idx = static_cast<int>(nodes_.size());
    TerrainQuadtreeNode node;
    node.xmin = xmin; node.xmax = xmax;
    node.ymin = ymin; node.ymax = ymax;
    node.zmin = zmin; node.zmax = zmax;
    nodes_.push_back(node);

    // FUN_1000cdb0 subdivides if count > 25 (0x19)
    const float dx = xmax - xmin;
    const float dz = zmax - zmin;
    if (overlapping.size() <= kMaxLeafFaces || depth >= kMaxQuadtreeDepth ||
        (dx <= 1.0f && dz <= 1.0f)) {
        nodes_[static_cast<std::size_t>(node_idx)].face_indices = std::move(overlapping);
        return node_idx;
    }

    const float xmid = xmin + dx * 0.5f;
    const float zmid = zmin + dz * 0.5f;

    const int c0 = build_node(overlapping, xmin, xmid, zmin, zmid, depth + 1);
    const int c1 = build_node(overlapping, xmin, xmid, zmid, zmax, depth + 1);
    const int c2 = build_node(overlapping, xmid, xmax, zmin, zmid, depth + 1);
    const int c3 = build_node(overlapping, xmid, xmax, zmid, zmax, depth + 1);

    nodes_[static_cast<std::size_t>(node_idx)].children = {c0, c1, c2, c3};
    return node_idx;
}

void TerrainCollider::query_height_node(
    int node_idx, float x, float z, float reference_y,
    TerrainSampleResult& best, float& best_score) const noexcept {
    if (node_idx < 0 || static_cast<std::size_t>(node_idx) >= nodes_.size()) return;
    const auto& node = nodes_[static_cast<std::size_t>(node_idx)];

    // XZ bounds test matching FUN_1000d6f0
    if (x < node.xmin || x > node.xmax || z < node.zmin || z > node.zmax) return;

    if (node.is_leaf()) {
        for (const auto f_idx : node.face_indices) {
            const auto& face = faces_[f_idx];
            if (face.normal.y <= 0.0f) continue;
            if (!point_in_polygon_xz(face.vertices, x, z)) continue;

            const float gy = solve_plane_y(face, x, z);
            // If multiple overlapping layers exist, prefer highest surface or closest to reference_y
            const float score = (reference_y != 0.0f) ? -std::abs(gy - reference_y) : gy;
            if (!best.hit || score > best_score) {
                best.hit = true;
                best.ground_y = gy;
                best.normal = face.normal;
                best.object_id = face.object_id;
                best_score = score;
            }
        }
        return;
    }

    for (const int child : node.children) {
        if (child >= 0) {
            query_height_node(child, x, z, reference_y, best, best_score);
        }
    }
}

TerrainSampleResult TerrainCollider::sample_height(
    float x, float z, float reference_y) const noexcept {
    TerrainSampleResult best{};
    if (nodes_.empty()) return best;
    float best_score = -3.4e38f;
    query_height_node(0, x, z, reference_y, best, best_score);
    return best;
}

void TerrainCollider::raycast_node(
    int node_idx, math::Vec3 origin, math::Vec3 dir,
    TerrainSampleResult& best) const noexcept {
    if (node_idx < 0 || static_cast<std::size_t>(node_idx) >= nodes_.size()) return;
    const auto& node = nodes_[static_cast<std::size_t>(node_idx)];

    // 3D AABB slab intersection test (FUN_1000b9a0 in FUN_1000d460)
    float tmin = 0.0f;
    float tmax = best.distance;

    auto slab = [&](float o, float d, float bmin, float bmax) -> bool {
        if (std::abs(d) < 1e-7f) {
            return o >= bmin && o <= bmax;
        }
        float t1 = (bmin - o) / d;
        float t2 = (bmax - o) / d;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        return tmin <= tmax;
    };

    if (!slab(origin.x, dir.x, node.xmin, node.xmax) ||
        !slab(origin.y, dir.y, node.ymin, node.ymax) ||
        !slab(origin.z, dir.z, node.zmin, node.zmax)) {
        return;
    }

    if (node.is_leaf()) {
        // Test faces via FUN_10010d90 ray-polygon intersection
        for (const auto f_idx : node.face_indices) {
            const auto& face = faces_[f_idx];
            if (face.vertices.empty()) continue;

            const float denom = dir.x * face.normal.x + dir.y * face.normal.y + dir.z * face.normal.z;
            if (std::abs(denom) <= 1e-6f) continue;

            const auto& v0 = face.vertices[0];
            const float dist_plane = (v0.x - origin.x) * face.normal.x +
                                     (v0.y - origin.y) * face.normal.y +
                                     (v0.z - origin.z) * face.normal.z;
            const float t = dist_plane / denom;
            if (t < 1e-5f || t > best.distance) continue;

            const float hx = origin.x + dir.x * t;
            const float hy = origin.y + dir.y * t;
            const float hz = origin.z + dir.z * t;

            if (point_in_polygon_xz(face.vertices, hx, hz)) {
                best.hit = true;
                best.distance = t;
                best.ground_y = hy;
                best.normal = face.normal;
                best.object_id = face.object_id;
            }
        }
        return;
    }

    for (const int child : node.children) {
        if (child >= 0) {
            raycast_node(child, origin, dir, best);
        }
    }
}

TerrainSampleResult TerrainCollider::raycast(
    math::Vec3 origin, math::Vec3 dir, float max_dist) const noexcept {
    TerrainSampleResult best{};
    best.distance = max_dist;
    if (nodes_.empty() || max_dist <= 0.0f) return best;

    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len <= 1e-6f) return best;
    const math::Vec3 unit_dir{dir.x / len, dir.y / len, dir.z / len};

    raycast_node(0, origin, unit_dir, best);
    return best;
}

// ============================================================================
// BuildingCollider: prototype solid proxies and GT rubble swap (FUN_100252e0).
// ============================================================================

void BuildingCollider::clear() {
    obstacles_.clear();
}

void BuildingCollider::build_from_scene(const Scene& scene) {
    clear();

    std::unordered_map<std::int32_t, const SceneGroundTarget*> gt_by_intact;
    for (const auto& gt : scene.ground_targets) {
        if (gt.intact_object_id != -1) {
            gt_by_intact.emplace(gt.intact_object_id, &gt);
        }
    }

    // Collect root object IDs of GPS mechs so we don't register mechs as static buildings
    std::unordered_set<std::int32_t> mech_object_ids;
    for (const auto& gps : scene.gps_units) {
        if (gps.root_object_id != -1) mech_object_ids.insert(gps.root_object_id);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& obj : scene.objects) {
            if (!mech_object_ids.contains(obj.id) &&
                obj.raw_parent_id != -1 && obj.raw_parent_id != -2 &&
                mech_object_ids.contains(obj.parent_id)) {
                mech_object_ids.insert(obj.id);
                changed = true;
            }
        }
    }

    for (const auto& obj : scene.objects) {
        const auto gt_it = gt_by_intact.find(obj.id);
        // Hidden rubble is skipped unless it is a GT of its own, which keeps its hit points.
        if (obj.hidden && gt_it == gt_by_intact.end()) continue;
        if (mech_object_ids.contains(obj.id)) continue;

        const bool is_gt = (gt_it != gt_by_intact.end()) || ((obj.flags & 0x400u) != 0);

        // Prototype solid selection. Native FUN_1000e270 is a list insertion,
        // not this whitelist; collision.hpp implements the supported dispatch.
        if (!is_gt && obj.type != 0 && obj.type != 1 && obj.type != 6 && obj.type != 7) {
            continue;
        }
        if (obj.meshes.empty()) continue;

        float xmin = 3.4e38f, xmax = -3.4e38f;
        float ymin = 3.4e38f, ymax = -3.4e38f;
        float zmin = 3.4e38f, zmax = -3.4e38f;
        std::size_t vcount = 0;

        for (const auto& mesh : obj.meshes) {
            for (const auto& raw : mesh.vertices) {
                const auto wpos = obj.world.apply({
                    static_cast<float>(raw.x) * obj.scale.x,
                    static_cast<float>(raw.y) * obj.scale.y,
                    static_cast<float>(raw.z) * obj.scale.z});
                xmin = std::min(xmin, wpos.x); xmax = std::max(xmax, wpos.x);
                ymin = std::min(ymin, wpos.y); ymax = std::max(ymax, wpos.y);
                zmin = std::min(zmin, wpos.z); zmax = std::max(zmax, wpos.z);
                ++vcount;
            }
        }
        if (vcount == 0) continue;

        BuildingObstacle obs;
        obs.object_id = obj.id;
        obs.object_type = obj.type;
        obs.hidden = obj.hidden;
        obs.xmin = xmin; obs.xmax = xmax;
        obs.ymin = ymin; obs.ymax = ymax;
        obs.zmin = zmin; obs.zmax = zmax;
        obs.center = {(xmin + xmax) * 0.5f, (ymin + ymax) * 0.5f, (zmin + zmax) * 0.5f};
        const float hx = (xmax - xmin) * 0.5f;
        const float hz = (zmax - zmin) * 0.5f;
        obs.radius = std::sqrt(hx * hx + hz * hz);

        if (gt_it != gt_by_intact.end()) {
            obs.destructible = true;
            obs.destroyed_object_id = gt_it->second->destroyed_object_id;
            obs.hit_points = static_cast<float>(gt_it->second->hit_points);
            obs.destroyed = gt_it->second->destroyed;
        } else if ((obj.flags & 0x400u) != 0) {
            obs.destructible = true;
            obs.hit_points = 25.0f;
        }

        obstacles_.push_back(obs);
    }
}

BuildingCollisionResult BuildingCollider::resolve_sphere_collision(
    math::Vec3 pos, float radius, math::Vec3 velocity, bool skip_native_static_types) const noexcept {
    BuildingCollisionResult res;
    res.resolved_position = pos;
    res.resolved_velocity = velocity;

    for (const auto& obs : obstacles_) {
        if (obs.destroyed) continue;
        if (skip_native_static_types &&
            (obs.object_type == 0 || obs.object_type == 1 || obs.object_type == 6)) continue;
        // Vertical overlap check
        if (pos.y + radius * 2.0f < obs.ymin || pos.y - radius > obs.ymax) continue;

        // Prototype expanded XZ AABB check; native type-6 uses sphere overlap.
        const float exp_xmin = obs.xmin - radius;
        const float exp_xmax = obs.xmax + radius;
        const float exp_zmin = obs.zmin - radius;
        const float exp_zmax = obs.zmax + radius;

        if (res.resolved_position.x > exp_xmin && res.resolved_position.x < exp_xmax &&
            res.resolved_position.z > exp_zmin && res.resolved_position.z < exp_zmax) {
            const float pen_left  = res.resolved_position.x - exp_xmin;
            const float pen_right = exp_xmax - res.resolved_position.x;
            const float pen_front = res.resolved_position.z - exp_zmin;
            const float pen_back  = exp_zmax - res.resolved_position.z;

            const float min_pen = std::min({pen_left, pen_right, pen_front, pen_back});
            math::Vec3 normal{0.0f, 0.0f, 0.0f};
            if (min_pen == pen_left) {
                res.resolved_position.x = exp_xmin;
                normal = {-1.0f, 0.0f, 0.0f};
            } else if (min_pen == pen_right) {
                res.resolved_position.x = exp_xmax;
                normal = {1.0f, 0.0f, 0.0f};
            } else if (min_pen == pen_front) {
                res.resolved_position.z = exp_zmin;
                normal = {0.0f, 0.0f, -1.0f};
            } else {
                res.resolved_position.z = exp_zmax;
                normal = {0.0f, 0.0f, 1.0f};
            }

            // Prototype inward-velocity reflection, not the native type-6 rule.
            const float vn = res.resolved_velocity.x * normal.x +
                             res.resolved_velocity.y * normal.y +
                             res.resolved_velocity.z * normal.z;
            if (vn < 0.0f) {
                res.resolved_velocity.x -= 1.5f * vn * normal.x;
                res.resolved_velocity.y -= 1.5f * vn * normal.y;
                res.resolved_velocity.z -= 1.5f * vn * normal.z;
            }

            res.collided = true;
            res.contact_normal = normal;
            res.object_id = obs.object_id;
        }
    }
    return res;
}

bool BuildingCollider::apply_projectile_hit(
    math::Vec3 prev_pos, math::Vec3 next_pos, float damage,
    Scene* scene, std::int32_t* out_hit_object_id) noexcept {
    const float dx = next_pos.x - prev_pos.x;
    const float dy = next_pos.y - prev_pos.y;
    const float dz = next_pos.z - prev_pos.z;

    float best_t = 2.0f;
    BuildingObstacle* hit_obs = nullptr;

    for (auto& obs : obstacles_) {
        if (obs.destroyed || obs.hidden) continue;

        float tmin = 0.0f;
        float tmax = 1.0f;
        auto slab = [&](float o, float d, float bmin, float bmax) -> bool {
            if (std::abs(d) < 1e-7f) return o >= bmin && o <= bmax;
            float t1 = (bmin - o) / d;
            float t2 = (bmax - o) / d;
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            return tmin <= tmax;
        };

        if (slab(prev_pos.x, dx, obs.xmin, obs.xmax) &&
            slab(prev_pos.y, dy, obs.ymin, obs.ymax) &&
            slab(prev_pos.z, dz, obs.zmin, obs.zmax)) {
            if (tmin < best_t) {
                best_t = tmin;
                hit_obs = &obs;
            }
        }
    }

    if (!hit_obs) return false;
    if (out_hit_object_id) *out_hit_object_id = hit_obs->object_id;
    damage_ground_target(hit_obs->object_id, damage, scene);
    return true;
}

bool BuildingCollider::damage_ground_target(std::int32_t object_id, float damage, Scene* scene) noexcept {
    const auto hit_obs = std::find_if(obstacles_.begin(), obstacles_.end(),
        [object_id](const BuildingObstacle& obs) { return obs.object_id == object_id; });
    // FUN_10044350: GT +8 integer hit points; zero is indestructible or spent.
    if (hit_obs == obstacles_.end() || !hit_obs->destructible || hit_obs->destroyed || hit_obs->hidden ||
        hit_obs->hit_points == 0.0f) return false;
    hit_obs->hit_points -= std::trunc(damage); // __ftol
    if (hit_obs->hit_points >= 1.0f) return false;
    return destroy_ground_target(object_id, scene);
}

bool BuildingCollider::destroy_ground_target(std::int32_t object_id, Scene* scene) noexcept {
    const auto hit_obs = std::find_if(obstacles_.begin(), obstacles_.end(),
        [object_id](const BuildingObstacle& obs) { return obs.object_id == object_id; });
    if (hit_obs == obstacles_.end() || !hit_obs->destructible || hit_obs->destroyed) return false;
    hit_obs->hit_points = 0.0f;
    hit_obs->destroyed = true;
    // FUN_10025350: hide the intact chunk and load its rubble (FUN_10025620; a rubble chunk has
    // no object record, so the flag-0x8000 gate does not apply to it).
    if (scene) {
        for (auto& gt : scene->ground_targets)
            if (gt.intact_object_id == hit_obs->object_id) gt.destroyed = true;
        for (auto& obj : scene->objects) {
            if (obj.id == hit_obs->object_id) obj.hidden = true;
            else if (hit_obs->destroyed_object_id != -1 && obj.id == hit_obs->destroyed_object_id) {
                const bool was_hidden=obj.hidden;
                obj.hidden = false;
                if(was_hidden&&(obj.flags&0xf0u)!=0x70u)native_scene_relink(*scene,obj);
            }
        }
    }
    // The rubble, when it is a GT, now takes damage (record +0x10's 0x200 on its new object).
    const auto rubble = hit_obs->destroyed_object_id;
    if (rubble != -1)
        for (auto& obs : obstacles_) if (obs.object_id == rubble) obs.hidden = false;
    return true;
}

void BuildingCollider::remove_ground_target(std::int32_t object_id) noexcept {
    for (auto& obs : obstacles_)
        if (obs.object_id == object_id) { obs.destroyed = true; obs.hit_points = 0.0f; }
}

} // namespace mech2
