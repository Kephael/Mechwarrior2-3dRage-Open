#include "mech2/assets.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/native_damage.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <vector>

namespace {

void test_native_paperdoll() {
    mech2::NativeDamageZone zone;
    zone.flags = 0x0a; // Front maximum nibble 10; no rear channel.
    zone.front_armor = 40.0f;
    zone.internal_structure = 10.0f;
    assert(mech2::native_paperdoll_palette(zone) == 6); // 15 - 15.
    zone.front_armor = 39.0f;
    assert(mech2::native_paperdoll_palette(zone) == 3); // 15 - trunc(14.7).
    zone.internal_structure = 0.0f;
    zone.front_armor = 14.0f;
    assert(mech2::native_paperdoll_palette(zone) == 3); // 15 - 4 = 11.
    zone.front_armor = 13.0f;
    assert(mech2::native_paperdoll_palette(zone) == 11); // 15 - trunc(3.9) = 12.
    zone.flags = 0xaa;
    zone.front_armor = 50.0f;
    zone.rear_armor = 10.0f;
    assert(mech2::native_paperdoll_palette(zone) == 11); // Worse channel wins.
    zone.rear_armor = 50.0f;
    assert(mech2::native_paperdoll_palette(zone) == 6);
    assert(mech2::native_paperdoll_palette(zone, 2.0f) == 3);
    zone.flags |= 0x2000;
    assert(mech2::native_paperdoll_palette(zone) == 0);
    zone.flags = 0; // Absent capacity nibbles do not report spurious damage.
    assert(mech2::native_paperdoll_palette(zone) == 6);
    bool rejected = false;
    try { (void)mech2::native_paperdoll_palette(zone, 0.0f); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
}

void put16(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

void put32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void test_synthetic_vfx_shape() {
    // Build a synthetic 1-shape VFX "1.10" table (4x2 shape)
    // Row 0: skip 1, run 2 of color 42, literal 1 of color 99 -> [0, 42, 42, 99]
    // Row 1: literal 2 of [10, 20], run 2 of color 77         -> [10, 20, 77, 77]
    std::vector<std::uint8_t> data = {'1', '.', '1', '0'};
    put32(data, 1u);   // shape_count = 1
    put32(data, 16u);  // shape_offset = 16
    put32(data, 0u);   // colors_offset = 0

    // 24-byte shape header at offset 16
    put32(data, (4u << 16) | 2u); // bounds
    put32(data, (1u << 16) | 1u); // origin (1, 1)
    put32(data, 0u);              // xmin = 0
    put32(data, 0u);              // ymin = 0
    put32(data, 3u);              // xmax = 3 (width = 4)
    put32(data, 1u);              // ymax = 1 (height = 2)

    // Row 0 RLE packets
    data.push_back(1u);  // skip packet
    data.push_back(1u);  // skip 1 pixel
    data.push_back(4u);  // run packet: count = 4 >> 1 = 2
    data.push_back(42u); // color 42
    data.push_back(3u);  // literal packet: count = 3 >> 1 = 1
    data.push_back(99u); // literal color 99
    data.push_back(0u);  // end of scanline 0

    // Row 1 RLE packets
    data.push_back(5u);  // literal packet: count = 5 >> 1 = 2
    data.push_back(10u);
    data.push_back(20u);
    data.push_back(4u);  // run packet: count = 4 >> 1 = 2
    data.push_back(77u);
    data.push_back(0u);  // end of scanline 1

    const auto table = mech2::parse_vfx_shape_table(data, "SYNTH.SHP");
    assert(table.version == "1.10");
    assert(table.shape_count == 1u);
    assert(table.shapes.size() == 1u);
    const auto& s = table.shapes[0];
    assert(s.width == 4 && s.height == 2);
    assert(s.origin_x == 1 && s.origin_y == 1);
    assert(s.pixels.size() == 8u);
    assert(s.opaque_mask[0] == 0u);
    assert(s.pixels[1] == 42u && s.pixels[2] == 42u && s.pixels[3] == 99u);
    assert(s.pixels[4] == 10u && s.pixels[5] == 20u && s.pixels[6] == 77u && s.pixels[7] == 77u);

    std::vector<std::uint8_t> fb(16 * 16 * 3, 0u);
    mech2::blit_vfx_shape(fb, 16, 16, s, 2, 3, nullptr, false);
    // Pixel (2+1, 3+0) = (3, 3) should have grayscale value 42
    const std::size_t p33 = (3u * 16u + 3u) * 3u;
    assert(fb[p33] == 42u && fb[p33 + 1] == 42u && fb[p33 + 2] == 42u);
}

void test_synthetic_vfx_font() {
    // Build a synthetic 2-glyph VFX "1.\0\0" font (height = 2, bg = 255)
    std::vector<std::uint8_t> data = {'1', '.', 0, 0};
    put32(data, 2u);   // char_count = 2
    put32(data, 2u);   // point_height = 2
    put32(data, 255u); // font_background = 255

    // Offset table at 0x10 (2 * 4 = 8 bytes -> glyph 0 at 24, glyph 1 at 32)
    put32(data, 24u);
    put32(data, 32u);

    // Glyph 0 at offset 24: width = 2, 2x2 pixels
    put32(data, 2u);
    data.insert(data.end(), {255u, 14u, 14u, 255u});

    // Glyph 1 at offset 32: width = 3, 3x2 pixels
    put32(data, 3u);
    data.insert(data.end(), {14u, 14u, 14u, 255u, 14u, 255u});

    const auto font = mech2::parse_vfx_font(data, "SYNTH.FNT");
    assert(font.char_count == 2u);
    assert(font.point_height == 2u);
    assert(font.font_background == 255u);
    assert(font.glyphs.size() == 2u);
    assert(font.glyphs[0].width == 2u);
    assert(font.glyphs[1].width == 3u);

    const char msg[] = {'\x00', '\x01', '\0'};
    const std::string_view sv(msg, 2);
    assert(mech2::measure_vfx_text_width(font, sv, 1) == 2 + 1 + 3);

    std::vector<std::uint8_t> fb(16 * 16 * 3, 0u);
    mech2::blit_vfx_text(fb, 16, 16, font, 1, 1, sv, {10, 200, 30}, 1);
    // Glyph 0 pixel (1,0) at screen (2,1) should be lit
    const std::size_t idx = (1u * 16u + 2u) * 3u;
    assert(fb[idx] == 10u && fb[idx + 1] == 200u && fb[idx + 2] == 30u);
}

void test_synthetic_tables() {
    // 1. TABL
    std::vector<std::uint8_t> tabl = {'T', 'A', 'B', 'L'};
    put32(tabl, 0u); // reserved
    put32(tabl, 1u); // entry_count = 1
    const std::string name = "TIMBRWLF";
    for (std::size_t i = 0; i < 10u; ++i) {
        if (i < name.size()) {
            const auto b = static_cast<std::uint8_t>(name[i]);
            tabl.push_back(static_cast<std::uint8_t>((256u - b) & 0xFFu));
        } else {
            tabl.push_back(0u);
        }
    }
    put16(tabl, 42u);

    const auto dir = mech2::parse_tabl_directory(tabl);
    assert(dir.entries.size() == 1u);
    assert(dir.entries[0].name == "TIMBRWLF");
    assert(dir.entries[0].resource_id == 42u);
    assert(dir.find("timbrwlf").value_or(0u) == 42u);

    // 2. LUMA
    std::vector<std::uint8_t> luma_bytes(4096u, 0u);
    luma_bytes[3u * 256u + 15u] = 99u;
    const auto luma = mech2::parse_luma_table(luma_bytes, "TEST.TBL");
    assert(luma.shade(3u, 15u) == 99u);

    // 3. TEXT (.XXT negated ASCII)
    const std::string plain = "CLAN WOLF\r\nALPHA ASSAULT";
    std::vector<std::uint8_t> xxt;
    for (const char ch : plain) {
        xxt.push_back(static_cast<std::uint8_t>((256u - static_cast<std::uint8_t>(ch)) & 0xFFu));
    }
    const auto xxt_lines = mech2::decode_xxt_text(xxt);
    assert(xxt_lines.size() == 2u);
    assert(xxt_lines[0] == "CLAN WOLF");
    assert(xxt_lines[1] == "ALPHA ASSAULT");

    // 4. NTXT (.TXT plaintext)
    const auto ntxt_lines = mech2::parse_ntxt_lines(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(plain.data()), plain.size()));
    assert(ntxt_lines.size() == 2u);
    assert(ntxt_lines[0] == "CLAN WOLF");
    assert(ntxt_lines[1] == "ALPHA ASSAULT");
}

void test_corpus(const std::filesystem::path& prj_path) {
    const auto project = mech2::Project::load(prj_path);

    std::size_t shp_files = 0;
    std::size_t total_shapes = 0;
    std::size_t font_files = 0;
    std::size_t tabl_files = 0;
    std::size_t luma_files = 0;
    std::size_t xyc_files = 0;
    std::size_t xyc_rle_files = 0;
    std::size_t text_files = 0;
    std::size_t ntxt_files = 0;
    std::size_t mtab_files = 0;
    std::size_t disp_files = 0;

    mech2::VfxFont base_font;
    bool has_base_font = false;
    mech2::CockpitLayout cpit{};
    bool has_cpit = false;
    mech2::DamageDiagram hud_diag{};
    bool has_hud_diag = false;

    std::vector<std::uint8_t> scratch_fb(320 * 200 * 3, 0u);

    for (const auto& entry : project.entries()) {
        const auto data = project.data(entry);

        if (entry.category == "SHP") {
            const auto table = mech2::parse_vfx_shape_table(data, entry.name);
            assert(table.version == "1.10");
            assert(table.shapes.size() == table.shape_count);
            for (const auto& shape : table.shapes) {
                assert(shape.width >= 0 && shape.height >= 0);
                assert(shape.pixels.size() == static_cast<std::size_t>(shape.width) * static_cast<std::size_t>(shape.height));
                mech2::blit_vfx_shape(scratch_fb, 320, 200, shape, 160, 100, nullptr, true);
            }
            ++shp_files;
            total_shapes += table.shapes.size();
        } else if (entry.category == "FONT") {
            const auto font = mech2::parse_vfx_font(data, entry.name);
            assert(font.char_count == 128u);
            assert(font.glyphs.size() == 128u);
            assert(font.point_height == 7u || font.point_height == 14u);
            const int w = mech2::measure_vfx_text_width(font, "TIMBER WOLF 75T");
            assert(w > 0);
            std::vector<std::uint8_t> font_fb(240 * 32 * 3, 0u);
            mech2::blit_vfx_text(font_fb, 240, 32, font, 4, 4, "TIMBER WOLF 75T", {0, 255, 64});
            bool any_lit = false;
            for (const auto b : font_fb) {
                if (b != 0u) {
                    any_lit = true;
                    break;
                }
            }
            assert(any_lit && "Font rendering must write foreground pixels");
            if (entry.name == "BASE6X7") {
                base_font = font;
                has_base_font = true;
            }
            ++font_files;
        } else if (entry.category == "TABL") {
            const auto dir = mech2::parse_tabl_directory(data);
            if (!dir.is_pic_header) {
                assert(dir.entries.size() == dir.entry_count);
                assert(!dir.entries.empty());
                for (const auto& te : dir.entries) {
                    assert(!te.name.empty());
                }
                const auto first_lookup = dir.find(dir.entries.front().name);
                assert(first_lookup.has_value());
            } else {
                assert(dir.pic_width == 320u && dir.pic_height == 200u && dir.pic_bpp == 8u);
            }
            ++tabl_files;
        } else if (entry.category == "LUMA") {
            const auto luma = mech2::parse_luma_table(data, entry.name);
            assert(luma.shade_index.size() == 16u);
            assert(luma.shade_index[0].size() == 256u);
            ++luma_files;
        } else if (entry.category == "XYC") {
            const auto xyc = mech2::parse_xyc_table(data, entry.name);
            assert(!xyc.words.empty());
            assert(!xyc.coords.empty());
            assert(xyc.width > 0 && xyc.height > 0);
            assert(xyc.pixels.size() == static_cast<std::size_t>(xyc.width) * static_cast<std::size_t>(xyc.height));
            if (xyc.is_rle) {
                ++xyc_rle_files;
            }
            ++xyc_files;
        } else if (entry.category == "TEXT") {
            const auto lines = mech2::decode_xxt_text(data);
            assert(!lines.empty());
            ++text_files;
        } else if (entry.category == "NTXT") {
            const auto lines = mech2::parse_ntxt_lines(data);
            assert(!lines.empty());
            ++ntxt_files;
        } else if (entry.category == "MTAB") {
            const auto mtab = mech2::parse_mtab_table(data);
            assert(mtab.count == 17u);
            assert(mtab.records.size() == 17u);

            const auto* tbr = mtab.find_by_code3("tbr");
            assert(tbr != nullptr);
            assert(tbr->tonnage == 75u);
            assert(tbr->display_name == "Timber Wolf");

            const auto* drw = mtab.find_by_code3("drw");
            assert(drw != nullptr);
            assert(drw->tonnage == 100u);
            assert(drw->display_name == "Dire Wolf");

            ++mtab_files;
        } else if (entry.category == "DISP") {
            const auto info = mech2::inspect_disp_module(data, entry.name);
            assert(info.is_valid_mz);
            assert(info.is_pe || info.is_ne);
            assert(info.section_count > 0);
            ++disp_files;
        } else if (entry.category == "CPIT" && !has_cpit) {
            cpit = mech2::decode_cpit(data);
            has_cpit = true;
        } else if (entry.category == "HUD" && !has_hud_diag) {
            hud_diag = mech2::decode_hud(data);
            has_hud_diag = true;
        }
    }

    assert(shp_files == 297u && "MW2.PRJ must contain 297 SHP entries");
    assert(total_shapes == 385u && "MW2.PRJ SHP entries must total 385 VFX shapes");
    assert(font_files == 3u && "MW2.PRJ must contain 3 FONT entries");
    assert(tabl_files == 17u && "MW2.PRJ must contain 17 TABL entries");
    assert(luma_files == 3u && "MW2.PRJ must contain 3 LUMA entries");
    assert(xyc_files == 20u && "MW2.PRJ must contain 20 XYC entries");
    assert(xyc_rle_files == 15u && "MW2.PRJ must contain 15 RLE monitor frames in XYC");
    assert(text_files == 34u && "MW2.PRJ must contain 34 TEXT (.XXT) entries");
    assert(ntxt_files == 51u && "MW2.PRJ must contain 51 NTXT (.TXT) entries");
    assert(mtab_files == 1u && "MW2.PRJ must contain 1 MTAB (MECH.MTB) entry");
    assert(disp_files == 2u && "MW2.PRJ must contain 2 DISP DLL entries");
    assert(has_base_font && has_cpit && has_hud_diag);

    // Test 2D HUD Overlay Renderer with decoded MW2.PRJ assets
    std::vector<std::uint8_t> hud_fb(640 * 480 * 3, 0u);
    mech2::HudOverlayState state;
    state.speed_kph = 86.4f;
    state.throttle_pct = 75.0f;
    state.heat = 18.0f;
    state.max_heat = 30.0f;
    state.jump_jet_fuel_pct = 80.0f;
    state.heading_deg = 135.0f;
    state.torso_twist_deg = 22.5f;
    state.zone_health = {
        1.0f, 1.0f, 0.8f, 0.5f, 1.0f,
        0.2f, 1.0f, 0.0f, 1.0f, 0.9f,
        1.0f, 0.6f, 1.0f, 0.4f, 1.0f
    };
    state.weapons = {
        {"ER L LASER", 1, -1, 0.0f, true, true},
        {"LRM 20",     2, 24, 1.2f, false, false},
        {"ER M LASER", 1, -1, 0.0f, true, false},
    };
    state.nav_name = "NAV ALPHA";
    state.nav_distance_m = 1420.0f;
    state.mission_status = "OBJECTIVE: DEFEND PYRE LIGHT";
    state.font = &base_font;
    state.cockpit = &cpit;
    state.diagram = &hud_diag;

    mech2::render_hud_overlay(hud_fb, 640, 480, state);

    std::size_t non_zero_pixels = 0;
    for (std::size_t i = 0; i < hud_fb.size(); i += 3u) {
        if (hud_fb[i] != 0u || hud_fb[i + 1] != 0u || hud_fb[i + 2] != 0u) {
            ++non_zero_pixels;
        }
    }
    assert(non_zero_pixels > 1500u && "HUD overlay renderer must populate reticle, gauges, paperdoll, and text");

    std::cout << "Verified MW2.PRJ 2D HUD & Resource Tables from " << prj_path << ":\n"
              << "  SHP : " << shp_files << " shape tables (" << total_shapes << " RLE shapes)\n"
              << "  FONT: " << font_files << " bitmap fonts (128 glyphs each)\n"
              << "  TABL: " << tabl_files << " resource lookup tables\n"
              << "  LUMA: " << luma_files << " 16x256 shading tables\n"
              << "  XYC : " << xyc_files << " HUD bitmaps (" << xyc_rle_files << " RLE monitor frames)\n"
              << "  TEXT: " << text_files << " negated-ASCII .XXT tables\n"
              << "  NTXT: " << ntxt_files << " plaintext .TXT tables\n"
              << "  MTAB: " << mtab_files << " master mech table (17 chassis)\n"
              << "  DISP: " << disp_files << " embedded PE DLL modules\n"
              << "  HUD : rendered " << non_zero_pixels << " overlay pixels on 640x480 framebuffer\n";
}

} // namespace

// 0x10008090: the first 0.33 s tick redraws frame 0; one tick per elapsed period.
void test_launch_timer() {
    mech2::NativeLaunchTimer timer;
    if (!timer.advance(0.32).empty()) throw std::runtime_error("no tick before 0.33 s");
    const auto first = timer.advance(0.5);
    if (first != std::vector<std::uint32_t>{0}) throw std::runtime_error("the first tick draws frame 0");
    const auto late = timer.advance(1.4); // 0.66 and 0.99 and 1.32 s
    if (late != std::vector<std::uint32_t>{1, 2, 3}) throw std::runtime_error("one frame per elapsed period");
    if (timer.frame != 4) throw std::runtime_error("DAT_1017ecf0 counts the ticks");
}

int main(int argc, char** argv) {
    try {
        test_native_paperdoll();
        test_launch_timer();
        test_synthetic_vfx_shape();
        test_synthetic_vfx_font();
        test_synthetic_tables();
        std::cout << "All synthetic hud2d tests passed\n";

        const std::filesystem::path prj_path =
            (argc >= 2) ? std::filesystem::path(argv[1]) : std::filesystem::path("extracted/MW2.PRJ");
        if (std::filesystem::exists(prj_path)) {
            test_corpus(prj_path);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
