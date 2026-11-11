#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace mech2 {
struct Entry {
    std::string category;
    std::uint16_t id{};
    std::string name, filename;
    std::size_t offset{}, payload_size{};
};
class Project {
public:
    static Project load(const std::filesystem::path& path);
    const std::vector<Entry>& entries() const noexcept { return entries_; }
    std::span<const std::uint8_t> data(const Entry& entry) const;
    // Files the front end writes into the game directory beside the archive (the shell's
    // userstar.bwd). External (-2) BWD references read them by base name.
    void add_loose_document(const std::string& name, std::vector<std::uint8_t> bytes);
    [[nodiscard]] const std::vector<std::uint8_t>* loose_document(const std::string& name) const;
private:
    std::vector<std::uint8_t> bytes_;
    std::vector<Entry> entries_;
    std::map<std::string, std::vector<std::uint8_t>> loose_documents_;
};
// All spans in parsed records borrow their input buffer's lifetime.
struct Chunk {
    std::string tag;
    std::size_t offset{};
    std::span<const std::uint8_t> payload;
};
struct Vertex {
    std::int32_t x{}, y{}, z{};
    double normal_x{}, normal_y{}, normal_z{};
    std::int16_t u{}, v{};
    // FUN_1003fce0: every Gouraud (mode 4) face writes its record bytes 3, 4, 5 into the
    // vertex color (+0x2c/+0x30/+0x34) of each of its vertices; later faces overwrite.
    std::uint8_t r{}, g{}, b{};
};
struct Face {
    std::uint16_t attr{};
    double normal_x{}, normal_y{}, normal_z{};
    std::vector<std::uint16_t> indices;
    std::span<const std::uint8_t> raw;

    std::uint16_t render_mode() const noexcept { return attr >> 12; }
    std::uint16_t light_level() const noexcept { return (attr >> 8) & 0x0f; }
    std::uint8_t color_or_binding() const noexcept { return static_cast<std::uint8_t>(attr & 0xff); }
    bool is_textured() const noexcept {
        const auto m = render_mode();
        return (m >= 5 && m <= 11);
    }
    int texture_binding() const noexcept {
        return is_textured() ? (static_cast<int>(color_or_binding()) + 256) : -1;
    }
};
struct Mesh {
    std::string name;
    std::uint32_t flags{};
    std::vector<Vertex> vertices;
    std::vector<Face> faces;
    std::span<const std::uint8_t> raw;
};

struct RgbColor {
    std::uint8_t r{}, g{}, b{};
};
struct Image {
    std::uint16_t width{}, height{};
    std::vector<RgbColor> pixels;
    // 1 where a CEL texel's bit 15 is clear: ATI3DCIF texture op 3 masks those texels
    // (FUN_100649e0 flag 2, FUN_10064b60 bit 0). Empty when every texel is opaque.
    std::vector<std::uint8_t> alpha_clear;
};
Image decode_cel(std::span<const std::uint8_t> data);

struct Palette {
    std::array<RgbColor, 256> colors{};
};
Palette decode_pal(std::span<const std::uint8_t> data);

std::vector<Chunk> parse_bwd(std::span<const std::uint8_t> data);
// Face normals come from native_face_normal, not from the records' stored normals.
std::vector<Mesh> parse_wtb(std::span<const std::uint8_t> data);
// FUN_10028ed0, which FUN_100294f0 runs on every face as the WTBO loader FUN_1003fce0 finishes:
// the face's unit normal from its own vertices, replacing the one stored at record +6 (the back-face
// test reads only this one). A triangle takes FUN_1002f470(v0, v1, v2) = (C - B) x (B - A),
// normalised. A larger polygon takes the edge A -> B with the largest FUN_1002f390 length (the
// first, walking the edges back from v0 -> v[n-1]), then each other vertex C from the last back,
// keeping the normal of the largest truncated cross product and stopping at one of 17 or more.
// Fewer than 3 vertices, or a polygon whose edges all have length 0, keep (1, 0, 0). A
// zero-area triangle divides by zero, as the original does.
// `scale` is the object's: FUN_1003fce0 stores each vertex as scale * record + offset
// (DAT_1018e8d8..e0, DAT_1018e8cc..d4) before FUN_100294f0 runs, so an object scaled unevenly
// (the TLAMTN mountains at 2, 1, 2) has the normals of its scaled faces.
std::array<double, 3> native_face_normal(std::span<const Vertex> vertices, std::span<const std::uint16_t> indices,
                                         const std::array<float, 3>& scale = {1.0f, 1.0f, 1.0f});
} // namespace mech2
