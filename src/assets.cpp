#include "mech2/assets.hpp"
#include <algorithm>
#include <bit>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace mech2 {
namespace {
using Bytes = std::span<const std::uint8_t>;
[[noreturn]] void invalid(const char* reason) { throw std::runtime_error(reason); }
Bytes slice(Bytes b, std::size_t offset, std::size_t size) {
    if (offset > b.size() || size > b.size() - offset) invalid("asset range outside input");
    return b.subspan(offset, size);
}
std::uint16_t u16(Bytes b, std::size_t o) {
    auto s = slice(b, o, 2);
    return static_cast<std::uint16_t>(s[0] | (std::uint16_t(s[1]) << 8));
}
std::uint32_t u32(Bytes b, std::size_t o) {
    auto s = slice(b, o, 4);
    return std::uint32_t(s[0]) | (std::uint32_t(s[1]) << 8) |
           (std::uint32_t(s[2]) << 16) | (std::uint32_t(s[3]) << 24);
}
std::int16_t s16(Bytes b, std::size_t o) {
    return std::bit_cast<std::int16_t>(u16(b, o));
}
std::int32_t s32(Bytes b, std::size_t o) {
    return std::bit_cast<std::int32_t>(u32(b, o));
}
std::uint64_t u64(Bytes b, std::size_t o) {
    auto s = slice(b, o, 8);
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8; ++i) v |= (static_cast<std::uint64_t>(s[i]) << (8 * i));
    return v;
}
double f64(Bytes b, std::size_t o) {
    return std::bit_cast<double>(u64(b, o));
}
std::string string_at(Bytes b, std::size_t o, std::size_t n) {
    auto s = slice(b, o, n);
    std::string result;
    for (auto c : s) { if (c == 0) break; result += static_cast<char>(c); }
    return result;
}
void magic(Bytes b, std::size_t o, const char* expected) {
    auto s = slice(b, o, 4);
    for (std::size_t i=0; i<4; ++i)
        if (s[i] != static_cast<std::uint8_t>(expected[i])) invalid("unexpected asset signature");
}
}

Project Project::load(const std::filesystem::path& path) {
    Project project;
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) invalid("cannot open project archive");
    const auto end = stream.tellg();
    if (end < 0 || static_cast<std::uintmax_t>(end) > std::numeric_limits<std::uint32_t>::max())
        invalid("project archive size outside supported range");
    project.bytes_.resize(static_cast<std::size_t>(end));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(project.bytes_.data()), static_cast<std::streamsize>(project.bytes_.size())))
        invalid("cannot read project archive");
    Bytes b = project.bytes_;
    magic(b, 0, "PROJ");
    if (b.size() < 8 || u32(b, 4) != b.size()-8) invalid("project length mismatch");
    magic(b, 12, "DDIT");
    const auto directory_size=u32(b,16);
    // Check in subtraction form before adding the 8-byte chunk prefix.
    if (directory_size>b.size()-20) invalid("project directory outside input");
    const auto directory=slice(b,12,std::size_t(directory_size)+8);
    const auto directories = u16(directory, 12);
    if (directory.size()<14 || (directory.size()-14)%24!=0 ||
        directories>(directory.size()-14)/24) invalid("project directory count mismatch");
    for (std::size_t d=0; d<directories; ++d) {
        const auto o = 14 + d*24;
        const auto category = string_at(directory,o,4);
        if (category == "FREE") continue;
        const auto index = slice(b,u32(directory,o+4),u32(directory,o+8));
        const auto symbols = slice(b,u32(directory,o+12),u32(directory,o+16));
        slice(index,0,22); slice(symbols,0,22);
        magic(index,0,"INDX"); magic(symbols,0,"SYMB");
        if (u32(index,4) != index.size()-8 || u32(symbols,4) != symbols.size()-8)
            invalid("project index length mismatch");
        if (string_at(index,12,4) != category || string_at(symbols,12,4) != category)
            invalid("project index category mismatch");
        const auto capacity=u16(index,16), used=u16(index,18);
        if (used==0 || used > capacity || u16(index,20) != used || index.size() != 22+std::size_t(capacity)*8)
            invalid("project index count mismatch");
        const auto symbol_count=u16(symbols,18);
        if (u16(symbols,16)!=capacity || symbol_count>capacity ||
            symbols.size()!=22+std::size_t(capacity)*18)
            invalid("project symbol count mismatch");
        // The used field bounds IDs, not a count of nonempty entries. Preserve
        // holes, but never silently discard nonempty slots beyond that boundary.
        if (u32(index,22)!=0 || u32(index,26)!=0) invalid("project reserved index slot is occupied");
        for (std::size_t id=used; id<capacity; ++id)
            if (u32(index,22+id*8)!=0 || u32(index,26+id*8)!=0)
                invalid("project data beyond declared index extent");
        std::vector<std::string> names(used);
        std::vector<bool> occupied(used,false), referenced(used,false);
        std::size_t live=0;
        for (std::size_t id=0; id<used; ++id) {
            const auto at=u32(index,22+id*8), size=u32(index,26+id*8);
            if (at==0 && size==0) continue;
            if (at==0 || size<62) invalid("project incomplete DATA index entry");
            const auto record=slice(b,at,size);
            magic(record,0,"DATA");
            if (size<62 || u32(record,4)!=size-8 || u16(record,24)!=id || string_at(record,12,4)!=category)
                invalid("project DATA metadata mismatch");
            project.entries_.push_back({category,static_cast<std::uint16_t>(id),string_at(record,30,16),
                string_at(record,46,16),std::size_t(at)+62,std::size_t(size)-62});
            occupied[id]=true; names[id]=project.entries_.back().name; ++live;
        }
        if (live!=symbol_count) invalid("project symbol and DATA counts differ");
        for (std::size_t symbol=0; symbol<symbol_count; ++symbol) {
            const auto id=u16(symbols,38+symbol*18);
            if (id>=used || !occupied[id] || referenced[id] || names[id]!=string_at(symbols,22+symbol*18,16))
                invalid("project symbol reference mismatch");
            referenced[id]=true;
        }
    }
    return project;
}

std::span<const std::uint8_t> Project::data(const Entry& entry) const {
    return slice(bytes_,entry.offset,entry.payload_size);
}

namespace {
std::string loose_key(std::string name) {
    if(const auto dot=name.find('.');dot!=std::string::npos)name.resize(dot);
    for(auto& c:name)c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return name;
}
} // namespace

void Project::add_loose_document(const std::string& name,std::vector<std::uint8_t> bytes) {
    loose_documents_[loose_key(name)]=std::move(bytes);
}

const std::vector<std::uint8_t>* Project::loose_document(const std::string& name) const {
    const auto it=loose_documents_.find(loose_key(name));
    return it==loose_documents_.end()?nullptr:&it->second;
}

std::vector<Chunk> parse_bwd(Bytes data) {
    magic(data,0,"BWD\0");
    if (u32(data,4)!=data.size()) invalid("BWD length mismatch");
    slice(data,0,12);
    const auto maximum_chunk=u32(data,8);
    std::vector<Chunk> result;
    for (std::size_t o=12; o<data.size();) {
        const auto size=u32(data,o+4);
        if (size<8 || size>maximum_chunk) invalid("BWD chunk size outside declared limits");
        const auto record=slice(data,o,size);
        result.push_back({string_at(record,0,4),o,record.subspan(8)});
        o+=size;
    }
    return result;
}

std::vector<Mesh> parse_wtb(Bytes data) {
    if (data.empty()) invalid("empty WTBO payload");
    std::vector<Mesh> result;
    for (std::size_t o=0; o<data.size();) {
        const auto start=o;
        magic(data,o,"WTBO"); slice(data,o,32);
        Mesh mesh;
        mesh.name=string_at(data,o+8,16); mesh.flags=u32(data,o+28);
        const auto vertex_count=u16(data,o+24), face_count=u16(data,o+26);
        // Exactly one shipped resource has flags=3 and the compact layout.
        // Other flag combinations are not extrapolated to undocumented layouts.
        if (mesh.flags!=0 && mesh.flags!=2 && mesh.flags!=3 && mesh.flags!=4096 && mesh.flags!=4098)
            invalid("unsupported WTBO layout flags");
        const bool compact=mesh.flags==3;
        const std::size_t vertex_size=compact ? 16 : 40, face_header=compact ? 4 : 32;
        o+=32;
        slice(data,o,std::size_t(vertex_count)*vertex_size);
        mesh.vertices.reserve(vertex_count);
        for (std::size_t v=0; v<vertex_count; ++v, o+=vertex_size) {
            Vertex vert;
            vert.x = s32(data, o);
            vert.y = s32(data, o + 4);
            vert.z = s32(data, o + 8);
            if (!compact) {
                // Stored unit normals are negated in original vertex processing FUN_1003fce0
                vert.normal_x = -f64(data, o + 12);
                vert.normal_y = -f64(data, o + 20);
                vert.normal_z = -f64(data, o + 28);
                vert.u = s16(data, o + 36);
                vert.v = s16(data, o + 38);
            }
            mesh.vertices.push_back(vert);
        }
        // Bound count before allocation; every face requires at least 8 index bytes.
        if (face_count>(data.size()-o)/(face_header+8)) invalid("WTBO face count exceeds input");
        mesh.faces.reserve(face_count);
        for (std::size_t f=0; f<face_count; ++f) {
            slice(data,o,face_header);
            const auto count=u16(data,o+face_header-2);
            if (count==0) invalid("WTBO face has no indices");
            const auto slots=std::max<std::size_t>(4,3*((std::size_t(count)+1)/3)+1);
            const auto record=slice(data,o,face_header+2*slots);
            Face face;
            face.raw=record;
            face.attr=u16(record, 0);
            if (!compact) {
                // Face normals are negated per FUN_1003fce0
                face.normal_x = -f64(record, 6);
                face.normal_y = -f64(record, 14);
                face.normal_z = -f64(record, 22);
            }
            face.indices.reserve(count);
            for (std::size_t i=0; i<count; ++i) {
                const auto index=u16(record,face_header+i*2);
                if (index>=vertex_count) invalid("WTBO vertex index outside mesh");
                face.indices.push_back(index);
            }
            if (!compact && (face.attr >> 12) == 4) {
                for (const auto index : face.indices) {
                    auto& vert = mesh.vertices[index];
                    vert.r = record[3];
                    vert.g = record[4];
                    vert.b = record[5];
                }
            }
            mesh.faces.push_back(std::move(face)); o+=record.size();
        }
        mesh.raw=slice(data,start,o-start); result.push_back(std::move(mesh));
    }
    return result;
}

Image decode_cel(Bytes data) {
    if (data.size() < 4) invalid("CEL payload smaller than 4-byte header");
    const auto width = u16(data, 0), height = u16(data, 2);
    if (width == 0 || height == 0) invalid("CEL image dimension is zero");
    const std::size_t pixel_bytes = std::size_t(width) * height * 2;
    if (data.size() != 4 + pixel_bytes) invalid("CEL dimensions do not match payload size");
    Image image;
    image.width = width;
    image.height = height;
    image.pixels.resize(std::size_t(width) * height);
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        const auto p = u16(data, 4 + i * 2);
        const auto r5 = static_cast<std::uint8_t>((p >> 10) & 0x1f);
        const auto g5 = static_cast<std::uint8_t>((p >> 5) & 0x1f);
        const auto b5 = static_cast<std::uint8_t>(p & 0x1f);
        image.pixels[i] = {
            static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2)),
            static_cast<std::uint8_t>((g5 << 3) | (g5 >> 2)),
            static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2))
        };
        if ((p & 0x8000) == 0) {
            if (image.alpha_clear.empty()) image.alpha_clear.resize(image.pixels.size());
            image.alpha_clear[i] = 1;
        }
    }
    return image;
}

Palette decode_pal(Bytes data) {
    if (data.size() < 768) invalid("PAL payload smaller than 768 bytes");
    Palette pal;
    for (std::size_t i = 0; i < 256; ++i) {
        // FUN_10063d50: scales 6-bit channel (0..63) by << 2 to 8-bit hardware float
        pal.colors[i] = {
            static_cast<std::uint8_t>((data[i * 3] & 0x3f) << 2),
            static_cast<std::uint8_t>((data[i * 3 + 1] & 0x3f) << 2),
            static_cast<std::uint8_t>((data[i * 3 + 2] & 0x3f) << 2)
        };
    }
    return pal;
}
} // namespace mech2
