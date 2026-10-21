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
std::vector<Mesh> parse_wtb(std::span<const std::uint8_t> data);
} // namespace mech2
