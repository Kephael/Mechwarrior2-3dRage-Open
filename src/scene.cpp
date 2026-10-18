#include "mech2/scene.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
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
    } else if(chunk.tag=="POFO"&&b.size()>=4) {
        const auto raw_id=i16(b,0);
        const auto slot=i16(b,2);
        if(slot>=0&&slot<static_cast<std::int16_t>(result.pofo_object_ids.size()))
            result.pofo_object_ids[static_cast<std::size_t>(slot)]=mapped(base,raw_id);
    } else if(chunk.tag=="TSK"&&b.size()>=7) {
        const auto ttype=u16(b,0);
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
                parse_scene_control_chunk(chunk,base,result);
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
        apply_track_delta(scene.objects[it->second],track.track_type,cumulative);
    }
    apply_pivots_and_recompute(scene,index_by_id,torso_yaw_deg,torso_pitch_deg);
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

    auto visit_doc=[&](auto& self,const BwdReference& ref,std::size_t depth)->void {
        if(depth>options.max_depth||visited_docs>=options.max_documents)return;
        const Entry* archive_entry=nullptr;
        std::optional<std::filesystem::path> loose_file;
        if(ref.id==-2||options.prefer_loose_files) {
            loose_file=find_loose(ref.name);
        }
        if(!loose_file) {
            if(ref.id>=0)archive_entry=find_bwd_id(ref.id);
            if(!archive_entry&&!ref.name.empty())archive_entry=find_bwd_name(ref.name);
        }
        if(!archive_entry&&!loose_file) {
            result.limitations.push_back("Skipped missing BWD reference: "+ref.name);
            return;
        }
        const std::string doc_key=archive_entry
            ? ("archive:"+std::to_string(archive_entry->id))
            : ("loose:"+loose_file->generic_string());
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
        const Bytes doc_bytes=archive_entry?project.data(*archive_entry):Bytes(loose_bytes);
        const auto chunks=parse_bwd(doc_bytes);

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
                unit.bwd_name=cstr(b.subspan(28,std::min<std::size_t>(12,b.size()-28)));
                if(b.size()>=46)unit.mek_name=cstr(b.subspan(37,9));
                if(b.size()>=68)unit.callsign=cstr(b.subspan(46,22));
                if(b.size()>=90)unit.pilot_name=cstr(b.subspan(68,22));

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
            if(chunk.tag=="BLKX"&&b.size()>=36) {
                pending_blkx.scale=vector(b,0);
                pending_blkx.rot_deg=vector(b,12,1.0F/65536.0F);
                pending_blkx.trans=vector(b,24);
                continue;
            }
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
                continue;
            }
            if(chunk.tag=="NAVP"&&b.size()>=50) {
                const auto nav=parse_navp(b);
                const auto slot_id=u16(b,26);
                navp_slots.emplace_back(nav,slot_id);
                result.navpoints.push_back(nav);
                continue;
            }
            if(in_reps&&current_rep!=target_rep)continue;
            if(chunk.tag!="OBJ") {
                parse_scene_control_chunk(chunk,base,result);
                continue;
            }
            if(b.size()<52)continue;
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
        std::erase_if(result.objects,[&](const SceneObject& obj) {
            return hidden_effect_ids.contains(obj.id);
        });
        objects.clear();
        for(std::size_t i=0;i<result.objects.size();++i) {
            objects.emplace(result.objects[i].id,i);
        }
    }

    // Place GPS spawned units at their Star NAVP coordinates (0x1003ddc0)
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

    recompute_scene_world_transforms(result);
    return result;
}
} // namespace mech2
