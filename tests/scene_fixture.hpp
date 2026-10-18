#pragma once
#include "mech2/assets.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <random>
#include <stdexcept>

namespace scene_fixture {
using Bytes=std::vector<std::uint8_t>;
inline void put16(Bytes& b,std::size_t o,std::uint16_t v) {
    b.at(o)=static_cast<std::uint8_t>(v);b.at(o+1)=static_cast<std::uint8_t>(v>>8);
}
inline void put32(Bytes& b,std::size_t o,std::uint32_t v) {
    put16(b,o,static_cast<std::uint16_t>(v));put16(b,o+2,static_cast<std::uint16_t>(v>>16));
}
inline void text(Bytes& b,std::size_t o,const std::string& s) {
    std::copy(s.begin(),s.end(),b.begin()+static_cast<std::ptrdiff_t>(o));
}
inline Bytes marker(const std::string& tag) {
    Bytes b(8);text(b,0,tag);put32(b,4,8);return b;
}
inline Bytes object(std::int16_t id,std::int16_t parent,
                    std::array<std::int32_t,3> position={0,0,0},
                    std::array<std::int32_t,3> angles_fixed={0,0,0},
                    std::array<std::int32_t,3> scale={1,1,1},std::int16_t mesh=1) {
    Bytes b(60);text(b,0,"OBJ");put32(b,4,60);
    put16(b,8,static_cast<std::uint16_t>(id));put16(b,10,static_cast<std::uint16_t>(parent));
    put16(b,12,0xffff);
    for(std::size_t i=0;i<3;++i) {
        put32(b,14+i*4,static_cast<std::uint32_t>(scale[i]));
        put32(b,26+i*4,static_cast<std::uint32_t>(angles_fixed[i]));
        put32(b,38+i*4,static_cast<std::uint32_t>(position[i]));
    }
    put16(b,56,static_cast<std::uint16_t>(mesh));return b;
}
inline Bytes bwd(const std::vector<Bytes>& chunks) {
    Bytes b(12);text(b,0,"BWD");std::size_t maximum=0;
    for(const auto& chunk:chunks) {maximum=std::max(maximum,chunk.size());b.insert(b.end(),chunk.begin(),chunk.end());}
    put32(b,4,static_cast<std::uint32_t>(b.size()));put32(b,8,static_cast<std::uint32_t>(maximum));return b;
}
inline Bytes mesh() {
    // Three independent vertices with known positions; one triangular face.
    Bytes b(192);text(b,0,"WTBO");text(b,8,"fixture");put16(b,24,3);put16(b,26,1);
    put32(b,32,1);put32(b,76,2);put32(b,120,3);
    put16(b,182,3);put16(b,184,0);put16(b,186,1);put16(b,188,2);return b;
}
inline Bytes archive(const Bytes& world) {
    // Both categories have reserved ID0 and one live ID1.
    Bytes b(266);text(b,0,"PROJ");text(b,12,"DDIT");put32(b,16,54);put16(b,24,2);
    for(std::size_t category=0;category<2;++category) {
        const std::string tag=category==0?"POLY":"BWD";
        const std::string name=category==0?"FIXTURE":"SCENE";
        const std::string filename=category==0?"FIXTURE.WTB":"SCENE.BWD";
        const auto payload=category==0?mesh():world;
        const std::size_t directory=26+category*24,index=74+category*96,symbols=index+38;
        text(b,directory,tag);put32(b,directory+4,static_cast<std::uint32_t>(index));put32(b,directory+8,38);
        put32(b,directory+12,static_cast<std::uint32_t>(symbols));put32(b,directory+16,58);
        put16(b,directory+20,62);put16(b,directory+22,58);
        text(b,index,"INDX");put32(b,index+4,30);text(b,index+12,tag);
        put16(b,index+16,2);put16(b,index+18,2);put16(b,index+20,2);
        text(b,symbols,"SYMB");put32(b,symbols+4,50);text(b,symbols+12,tag);
        put16(b,symbols+16,2);put16(b,symbols+18,1);text(b,symbols+22,name);put16(b,symbols+38,1);
        const auto data_offset=b.size();b.resize(b.size()+62+payload.size());
        put32(b,index+30,static_cast<std::uint32_t>(data_offset));
        put32(b,index+34,static_cast<std::uint32_t>(62+payload.size()));
        text(b,data_offset,"DATA");put32(b,data_offset+4,static_cast<std::uint32_t>(54+payload.size()));
        text(b,data_offset+12,tag);put16(b,data_offset+24,1);
        text(b,data_offset+30,name);text(b,data_offset+46,filename);
        std::copy(payload.begin(),payload.end(),b.begin()+static_cast<std::ptrdiff_t>(data_offset+62));
    }
    put32(b,4,static_cast<std::uint32_t>(b.size()-8));return b;
}
class TemporaryProject {
    std::filesystem::path directory_,path_;
public:
    TemporaryProject() {
        std::random_device random;
        for(unsigned attempt=0;attempt<100;++attempt) {
            directory_=std::filesystem::temp_directory_path()/("mech2-scene-test-"+std::to_string(random()));
            if(std::filesystem::create_directory(directory_)) {path_=directory_/"fixture.prj";return;}
        }
        throw std::runtime_error("cannot create temporary scene directory");
    }
    ~TemporaryProject() {std::error_code error;std::filesystem::remove_all(directory_,error);}
    mech2::Project load(const std::vector<Bytes>& chunks) const {
        const auto bytes=archive(bwd(chunks));
        std::ofstream file(path_,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));file.close();
        if(!file)throw std::runtime_error("cannot write scene fixture");
        return mech2::Project::load(path_);
    }
};
inline const mech2::Entry& entry(const mech2::Project& project,const std::string& filename="SCENE.BWD") {
    for(const auto& e:project.entries())if(e.filename==filename)return e;
    throw std::runtime_error("missing test resource "+filename);
}
} // namespace scene_fixture
