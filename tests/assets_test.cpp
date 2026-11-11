#include "mech2/assets.hpp"
#include <cstdlib>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void rejects(F fn) {
    bool rejected=false;
    try { fn(); } catch (const std::runtime_error&) { rejected=true; }
    check(rejected,"malformed input accepted");
}
void put16(std::vector<std::uint8_t>& b, std::size_t o, std::uint16_t v) {
    b.at(o)=static_cast<std::uint8_t>(v); b.at(o+1)=static_cast<std::uint8_t>(v>>8);
}
void put32(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    put16(b,o,static_cast<std::uint16_t>(v)); put16(b,o+2,static_cast<std::uint16_t>(v>>16));
}
void putstr(std::vector<std::uint8_t>& b,std::size_t offset,const std::string& text) {
    std::copy(text.begin(),text.end(),b.begin()+static_cast<std::ptrdiff_t>(offset));
}
struct TemporaryArchive {
    std::filesystem::path directory,path;
    TemporaryArchive() {
        std::random_device random;
        for(unsigned attempt=0;attempt<100;++attempt) {
            directory=std::filesystem::temp_directory_path()/("mech2-assets-test-"+std::to_string(std::rand()));
            if(std::filesystem::create_directory(directory)) {path=directory/"fixture.prj";return;}
        }
        throw std::runtime_error("cannot create temporary test directory");
    }
    ~TemporaryArchive() {std::error_code error;std::filesystem::remove_all(directory,error);}
    mech2::Project load(std::span<const std::uint8_t> bytes) const {
        std::ofstream file(path,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        file.close();check(bool(file),"cannot write temporary archive fixture");
        return mech2::Project::load(path);
    }
};
std::vector<std::uint8_t> archive_fixture() {
    // One directory, three index slots (reserved, live, spare), one symbol.
    std::vector<std::uint8_t> b(237);
    putstr(b,0,"PROJ");put32(b,4,229);
    putstr(b,12,"DDIT");put32(b,16,30);put16(b,24,1);
    putstr(b,26,"TEST");put32(b,30,50);put32(b,34,46);
    put32(b,38,96);put32(b,42,76);put16(b,46,62);put16(b,48,58);
    putstr(b,50,"INDX");put32(b,54,38);putstr(b,62,"TEST");
    put16(b,66,3);put16(b,68,2);put16(b,70,2);put32(b,80,172);put32(b,84,65);
    putstr(b,96,"SYMB");put32(b,100,68);putstr(b,108,"TEST");
    put16(b,112,3);put16(b,114,1);putstr(b,118,"SAMPLE");put16(b,134,1);
    putstr(b,172,"DATA");put32(b,176,57);putstr(b,184,"TEST");put16(b,196,1);
    putstr(b,202,"SAMPLE");putstr(b,218,"SAMPLE.BIN");
    b[234]=0x12;b[235]=0x34;b[236]=0x56;
    return b;
}
void archive_tests() {
    TemporaryArchive temporary;
    const auto bytes=archive_fixture();
    const auto project=temporary.load(bytes);
    check(project.entries().size()==1,"archive live entry count");
    const auto& entry=project.entries().front();
    check(entry.category=="TEST" && entry.id==1 && entry.name=="SAMPLE" && entry.filename=="SAMPLE.BIN",
          "archive metadata");
    check(entry.offset==234 && entry.payload_size==3 && project.data(entry)[2]==0x56,"archive payload");
    for(std::size_t n=0;n<bytes.size();++n) {
        auto truncated=bytes;truncated.resize(n);
        // Keep root framing consistent to exercise nested bounds, too.
        if(n>=8) put32(truncated,4,static_cast<std::uint32_t>(n-8));
        rejects([&]{temporary.load(truncated);});
    }
    const auto bad32=[&](std::size_t offset,std::uint32_t value) {
        auto bad=bytes;put32(bad,offset,value);rejects([&]{temporary.load(bad);});
    };
    const auto bad16=[&](std::size_t offset,std::uint16_t value) {
        auto bad=bytes;put16(bad,offset,value);rejects([&]{temporary.load(bad);});
    };
    bad32(16,0xffffffff);bad32(16,6);bad32(16,29); // DDIT range/header/stride.
    bad16(24,2); // Directories cannot spill beyond DDIT into INDX.
    bad32(30,0xffffffff);bad32(34,0xffffffff); // INDX offset and length.
    bad32(38,0xffffffff);bad32(42,0xffffffff); // SYMB offset and length.
    bad32(54,37);bad16(66,4);bad16(68,4);bad16(70,1);
    bad32(80,0xffffffff);bad32(84,0xffffffff);bad32(80,0);bad32(84,0);
    bad32(72,172); // Slot zero must remain reserved.
    bad32(88,172);bad32(92,65); // Nonempty slots cannot hide beyond used extent.
    bad32(100,67);bad16(112,2);bad16(114,4);bad16(114,0);
    bad16(134,0);bad16(134,2);bad16(134,0xffff); // Empty or out-of-range symbol IDs.
    bad32(176,56);bad16(196,2);
    for(const std::size_t offset : {std::size_t(62),std::size_t(108),std::size_t(184),std::size_t(118)}) {
        auto bad=bytes;bad[offset]='X';rejects([&]{temporary.load(bad);});
    }
    // A missing index entry must not be interpreted as an end marker.
    auto hole=bytes;put32(hole,80,0);put32(hole,84,0);
    rejects([&]{temporary.load(hole);}); // Symbol still names missing resource.
    auto forged=entry;forged.offset=0xfffffff0;forged.payload_size=32;
    rejects([&]{project.data(forged);});
}
std::vector<std::uint8_t> fixture(bool compact, std::uint16_t corners) {
    const std::size_t vs=compact?16:40, fh=compact?4:32;
    const std::size_t slots=corners<=4?4:7;
    std::vector<std::uint8_t> b(32+corners*vs+fh+slots*2);
    b[0]='W';b[1]='T';b[2]='B';b[3]='O';
    put16(b,24,corners);put16(b,26,1);put32(b,28,compact?3:0);
    put32(b,32,0xfffffff6); // x = -10, signed coordinate portability.
    const auto f=32+corners*vs;
    put16(b,f+fh-2,corners);
    for (std::uint16_t i=0;i<corners;++i) put16(b,f+fh+2*i,i);
    return b;
}

void cel_pal_tests() {
    std::vector<std::uint8_t> cel(4 + 8);
    put16(cel, 0, 2);
    put16(cel, 2, 2);
    put16(cel, 4, 0x7c00); // Red
    put16(cel, 6, 0x03e0); // Green
    put16(cel, 8, 0x001f); // Blue
    put16(cel, 10, 0x7fff); // White

    const auto img = mech2::decode_cel(cel);
    check(img.width == 2 && img.height == 2, "CEL dimensions");
    check(img.pixels.size() == 4, "CEL pixel count");
    check(img.pixels[0].r == 255 && img.pixels[0].g == 0 && img.pixels[0].b == 0, "CEL red pixel");
    check(img.pixels[1].r == 0 && img.pixels[1].g == 255 && img.pixels[1].b == 0, "CEL green pixel");
    check(img.pixels[2].r == 0 && img.pixels[2].g == 0 && img.pixels[2].b == 255, "CEL blue pixel");
    check(img.pixels[3].r == 255 && img.pixels[3].g == 255 && img.pixels[3].b == 255, "CEL white pixel");
    check(img.alpha_clear.size() == 4 && img.alpha_clear[0] == 1 && img.alpha_clear[3] == 1,
          "bit 15 clear marks a texel transparent for texture op 3");
    auto opaque = cel;
    for (std::size_t i = 4; i < opaque.size(); i += 2) opaque[i + 1] |= 0x80;
    check(mech2::decode_cel(opaque).alpha_clear.empty(), "an all-opaque CEL keeps no mask");

    rejects([&] { mech2::decode_cel(std::span(cel).first(3)); });
    auto bad = cel; put16(bad, 0, 0); rejects([&] { mech2::decode_cel(bad); });
    bad = cel; put16(bad, 2, 0); rejects([&] { mech2::decode_cel(bad); });
    bad = cel; bad.resize(bad.size() - 1); rejects([&] { mech2::decode_cel(bad); });
    bad = cel; bad.push_back(0); rejects([&] { mech2::decode_cel(bad); });

    std::vector<std::uint8_t> pal_data(768, 0);
    pal_data[0] = 33; pal_data[1] = 0; pal_data[2] = 0;
    pal_data[3] = 0; pal_data[4] = 63; pal_data[5] = 0;
    pal_data[765] = 10; pal_data[766] = 20; pal_data[767] = 30;

    const auto pal = mech2::decode_pal(pal_data);
    check(pal.colors[0].r == 132 && pal.colors[0].g == 0 && pal.colors[0].b == 0, "PAL color 0 scale");
    check(pal.colors[1].r == 0 && pal.colors[1].g == 252 && pal.colors[1].b == 0, "PAL color 1 scale");
    check(pal.colors[255].r == 40 && pal.colors[255].g == 80 && pal.colors[255].b == 120, "PAL color 255 scale");

    rejects([&] { mech2::decode_pal(std::span(pal_data).first(767)); });
}

void material_tests() {
    auto b = fixture(false, 3);
    put16(b, 68, 128); put16(b, 70, 256); // UV coordinates on vertex 0
    put16(b, 32 + 3 * 40, 0x5412); // attr = 0x5412 on face 0

    const auto meshes = mech2::parse_wtb(b);
    check(meshes.size() == 1, "mesh count");
    const auto& m = meshes[0];
    check(m.vertices[0].u == 128 && m.vertices[0].v == 256, "vertex UV coordinates");
    check(m.faces[0].attr == 0x5412, "face attribute");
    check(m.faces[0].render_mode() == 5, "face render mode");
    check(m.faces[0].light_level() == 4, "face light level");
    check(m.faces[0].color_or_binding() == 18, "face binding index");
    check(m.faces[0].is_textured(), "face is_textured");
    check(m.faces[0].texture_binding() == 256 + 18, "face texture binding");

    mech2::Face flat; flat.attr = 0x002a;
    check(!flat.is_textured(), "flat face is not textured");
    check(flat.render_mode() == 0 && flat.color_or_binding() == 42, "flat color index");
    check(flat.texture_binding() == -1, "flat texture binding is -1");
}

// FUN_10028ed0: face normals come from the winding, not from the stored record normal.
void face_normal_tests() {
    const auto near=[](const std::array<double,3>& n,double x,double y,double z){
        return std::abs(n[0]-x)<1e-9 && std::abs(n[1]-y)<1e-9 && std::abs(n[2]-z)<1e-9;};
    std::vector<mech2::Vertex> v(5);
    v[0].x=0;v[0].z=0; v[1].x=0;v[1].z=10; v[2].x=10;v[2].z=10; v[3].x=10;v[3].z=0;
    const std::vector<std::uint16_t> tri{0,1,2},tri_back{2,1,0};
    // (0,0,0) -> (0,0,10) -> (10,0,10): (C - B) x (B - A) = (10,0,0) x (0,0,10) points down.
    check(near(mech2::native_face_normal(v,tri),0,-1,0),"a triangle's normal is (C - B) x (B - A)");
    check(near(mech2::native_face_normal(v,tri_back),0,1,0),"reversing the winding flips the normal");
    {
        // FUN_1003fce0 scales the vertices before FUN_100294f0: a 45 degree slope stretched to
        // (2, 1, 2), as the TLAMTN mountains are, has the normal of the flatter face.
        std::vector<mech2::Vertex> s(3);
        s[0].x=0;s[0].y=0;s[0].z=0; s[1].x=0;s[1].y=0;s[1].z=10; s[2].x=10;s[2].y=10;s[2].z=10;
        const auto raw=mech2::native_face_normal(s,tri_back);
        const double r=std::sqrt(0.5);
        check(near(raw,-r,r,0),"an unscaled 45 degree slope");
        const auto scaled=mech2::native_face_normal(s,tri_back,{2.0f,1.0f,2.0f});
        const double l=std::sqrt(5.0);
        check(near(scaled,-1/l,2/l,0),"the object's scale enters the face normal");
        check(near(mech2::native_face_normal(s,tri_back,{-1.0f,1.0f,1.0f}),-r,-r,0),"a mirrored object flips its winding");
    }
    // T_1LINE's quad: its stored normal is (0, 1, 0), which the loader negates to (0, -1, 0); its
    // winding faces up, so the original draws it from above.
    v[0].x=8565;v[0].z=-138; v[1].x=8565;v[1].z=300; v[2].x=-7315;v[2].z=300; v[3].x=-7315;v[3].z=-138;
    const std::vector<std::uint16_t> quad{0,1,2,3};
    check(near(mech2::native_face_normal(v,quad),0,1,0),"a polygon's normal follows its longest edge and winding");
    check(near(mech2::native_face_normal(v,std::vector<std::uint16_t>{0,1}),1,0,0),"two vertices keep (1, 0, 0)");
    v[4]=v[0];
    check(near(mech2::native_face_normal(v,std::vector<std::uint16_t>{0,4,0,4}),1,0,0),"a polygon without length keeps (1, 0, 0)");

    // parse_wtb: a quad stored with a normal against its winding gets the winding's normal.
    auto b=fixture(false,4);
    const std::int32_t corners[4][2]{{0,0},{10,0},{10,10},{0,10}}; // Winding faces up.
    for(int i=0;i<4;++i){put32(b,32+i*40,static_cast<std::uint32_t>(corners[i][0]));put32(b,32+i*40+4,0);
        put32(b,32+i*40+8,static_cast<std::uint32_t>(corners[i][1]));}
    const auto face=32+4*40;
    const double up=1.0;std::memcpy(&b[static_cast<std::size_t>(face+14)],&up,8); // Stored +y, negated to -y.
    const auto parsed=mech2::parse_wtb(b);
    const auto& f=parsed[0].faces[0];
    check(std::abs(f.normal_x)<1e-9 && std::abs(f.normal_y-1)<1e-9 && std::abs(f.normal_z)<1e-9,
          "parse_wtb takes the winding's normal over the stored one");
}
}
int main(int argc,char** argv) {
    try {
        archive_tests();
        cel_pal_tests();
        material_tests();
        face_normal_tests();
        for (const bool compact : {false,true}) for (std::uint16_t corners : std::vector<std::uint16_t>{3,4,5,6,7}) {
            auto b=fixture(compact,corners);
            const auto meshes=mech2::parse_wtb(b);
            check(meshes.size()==1 && meshes[0].vertices[0].x==-10,"WTBO signed coordinates");
            check(meshes[0].faces[0].indices.size()==corners,"WTBO polygon count");
            for(std::size_t n=0;n<b.size();++n)
                rejects([&]{mech2::parse_wtb(std::span(b).first(n));});
            auto bad=b;put16(bad,32+corners*(compact?16:40)+(compact?4:32),corners);
            rejects([&]{mech2::parse_wtb(bad);});
            auto pair=b;pair.insert(pair.end(),b.begin(),b.end());
            check(mech2::parse_wtb(pair).size()==2,"concatenated WTBO objects");
        }
        std::vector<std::uint8_t> bwd(24);
        bwd[0]='B';bwd[1]='W';bwd[2]='D';put32(bwd,4,24);put32(bwd,8,12);
        bwd[12]='R';bwd[13]='E';bwd[14]='V';put32(bwd,16,12);
        const auto chunks=mech2::parse_bwd(bwd);
        check(chunks.size()==1 && chunks[0].tag=="REV" && chunks[0].offset==12 && chunks[0].payload.size()==4,"BWD chunk framing");
        auto bad=bwd;put32(bad,16,0);rejects([&]{mech2::parse_bwd(bad);});
        bad=bwd;put32(bad,16,0xffffffff);rejects([&]{mech2::parse_bwd(bad);});
        for(std::size_t n=0;n<bwd.size();++n)
            rejects([&]{mech2::parse_bwd(std::span(bwd).first(n));});
        if(argc>1) {
            const auto project=mech2::Project::load(argv[1]);
            std::size_t wtbs=0,bwds=0,cels=0,pals=0,meshes=0,vertices=0,faces=0;
            for(const auto& e:project.entries()) {
                const auto data=project.data(e);
                if(e.category=="POLY") {
                    ++wtbs;
                    for(const auto& m:mech2::parse_wtb(data)) {++meshes;vertices+=m.vertices.size();faces+=m.faces.size();}
                }
                if(e.category=="BWD") {++bwds;mech2::parse_bwd(data);}
                if(e.category=="CEL") {++cels;mech2::decode_cel(data);}
                if(e.category=="PAL") {++pals;mech2::decode_pal(data);}
            }
            check(wtbs==6574 && bwds==1672 && cels==1404 && pals==161,"ATI project resource counts");
            // The Clan Wolf slalom's course stripes: one face whose stored normal points down
            // (after the loader's negation) while its winding, which the original uses, points up.
            const auto line=std::find_if(project.entries().begin(),project.entries().end(),
                [](const auto& e){return e.filename=="T_1LINE.WTB";});
            check(line!=project.entries().end() && mech2::parse_wtb(project.data(*line))[0].faces[0].normal_y>0.99,
                  "T_1LINE faces up, so the slalom's course stripes are drawn from above");
            // 1,402 shipped faces (298 meshes: SCR1 ground tiles, effects, T_1LINE) store a normal
            // against their winding; the rest agree with it.
            std::size_t agree=0,against=0;
            for(const auto& e:project.entries()) {
                if(e.category!="POLY")continue;
                const auto data=project.data(e);
                const auto parsed=mech2::parse_wtb(data);
                std::size_t o=0;
                for(const auto& m:parsed) {
                    const auto start=o;o+=m.raw.size();
                    if(m.flags==3)continue;
                    std::size_t r=32+m.vertices.size()*40;
                    for(const auto& face:m.faces) {
                        if(face.indices.size()>=3) {
                            double stored[3];
                            std::memcpy(stored,&data[start+r+6],24);
                            const double d=-(stored[0]*face.normal_x+stored[1]*face.normal_y+stored[2]*face.normal_z);
                            if(d>0.5)++agree;else if(d<-0.5)++against;
                        }
                        r+=face.raw.size();
                    }
                }
            }
            check(agree==148447 && against==1402,"face normals from the winding agree with 148,447 stored ones");
            std::cout<<"Corpus: "<<project.entries().size()<<" entries, "<<wtbs<<" WTB, "<<bwds<<" BWD, "
                     <<cels<<" CEL, "<<pals<<" PAL, "<<meshes<<" meshes, "<<vertices<<" vertices, "<<faces<<" faces\n";
        }
        std::cout<<"Asset tests passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
