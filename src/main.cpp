#include "mech2/chassis.hpp"
#include "mech2/assets.hpp"
#include "mech2/core.hpp"
#include "mech2/debrief.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/smacker.hpp"
#include "mech2/mpack.hpp"
#include "mech2/shell_ui.hpp"
#include "mech2/shell_career.hpp"
#include "mech2/shell_params.hpp"
#include "mech2/bwd.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"
#include "mech2/textures.hpp"
#include "mech2/launcher.hpp"
#ifdef MECH2_HAS_VIEWER
#include "mech2/fluid_synth.hpp"
#include "mech2/viewer.hpp"
#include "mech2/display_settings.hpp"
#include "mech2/modern_controls.hpp"
#endif
#include "mech2/xmidi.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {
using Bytes = std::span<const std::uint8_t>;

std::string upper(std::string text) {
    for (auto& c : text) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

std::uint32_t number(std::string_view text) {
    std::uint32_t value{};
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) { text.remove_prefix(2); base = 16; }
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error("invalid unsigned integer");
    return value;
}

std::uint16_t u16(Bytes data, std::size_t offset) {
    if (offset > data.size() || data.size() - offset < 2) throw std::runtime_error("short image header");
    return static_cast<std::uint16_t>(data[offset] | (std::uint16_t(data[offset+1]) << 8));
}

const mech2::Entry& select(const mech2::Project& project, const std::string& query) {
    const auto colon = query.find(':');
    const auto key = upper(query);
    const mech2::Entry* match = nullptr;
    for (const auto& entry : project.entries()) {
        const bool matches = colon == std::string::npos
            ? upper(entry.filename) == key
            : upper(entry.category) == key.substr(0, colon) && entry.id == number(key.substr(colon+1));
        if (matches) {
            if (match) throw std::runtime_error("ambiguous filename; use CATEGORY:ID");
            match = &entry;
        }
    }
    if (!match) throw std::runtime_error("resource not found: " + query);
    return *match;
}

std::ofstream output_file(const std::filesystem::path& path) {
    if (std::filesystem::exists(path)) throw std::runtime_error("output already exists: " + path.string());
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("cannot create output: " + path.string());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    return out;
}

void record(const mech2::Entry& entry) {
    std::cout << entry.category << ':' << entry.id << '\t' << entry.filename << '\t'
              << entry.payload_size << '\t' << entry.offset << '\n';
}

void validate_image(const mech2::Entry& entry, Bytes data) {
    if (entry.filename.ends_with(".555")) {
        const auto width = u16(data,0), height = u16(data,2);
        if (width == 0 || height == 0 || data.size() != 4ull + 2ull*width*height)
            throw std::runtime_error("RGB555 image dimensions/length mismatch");
    }
    if (entry.filename.ends_with(".COL")) {
        if (data.size() != 768 || std::any_of(data.begin(),data.end(),[](auto v) { return v > 63; }))
            throw std::runtime_error("unsupported palette layout");
    }
}

void validate(const mech2::Project& project) {
    std::size_t bwds=0, wtbs=0, meshes=0, vertices=0, faces=0, images=0, palettes=0;
    std::size_t aits=0, shps=0, fonts=0, tabls=0, lumas=0, xycs=0, texts=0, ntxts=0, mtabs=0, disps=0, tsks=0;
    for (const auto& entry : project.entries()) {
        try {
            const auto data = project.data(entry);
            if (entry.category == "BWD") {
                const auto chunks = mech2::parse_bwd(data);
                tsks += mech2::extract_bwd_scene_tasks(chunks).size();
                ++bwds;
            }
            if (entry.category == "POLY") {
                for (const auto& mesh : mech2::parse_wtb(data)) {
                    ++meshes; vertices += mesh.vertices.size(); faces += mesh.faces.size();
                }
                ++wtbs;
            }
            if (entry.category == "AIT") { (void)mech2::parse_ait_table(data, entry.filename); ++aits; }
            if (entry.category == "SHP") { (void)mech2::parse_vfx_shape_table(data, entry.filename); ++shps; }
            if (entry.category == "FONT") { (void)mech2::parse_vfx_font(data, entry.filename); ++fonts; }
            if (entry.category == "TABL") { (void)mech2::parse_tabl_directory(data); ++tabls; }
            if (entry.category == "LUMA") { (void)mech2::parse_luma_table(data, entry.filename); ++lumas; }
            if (entry.category == "XYC") { (void)mech2::parse_xyc_table(data, entry.filename); ++xycs; }
            if (entry.category == "TEXT") { (void)mech2::decode_xxt_text(data); ++texts; }
            if (entry.category == "NTXT") { (void)mech2::parse_ntxt_lines(data); ++ntxts; }
            if (entry.category == "MTAB") { (void)mech2::parse_mtab_table(data); ++mtabs; }
            if (entry.category == "DISP") { (void)mech2::inspect_disp_module(data, entry.filename); ++disps; }
            validate_image(entry,data);
            images += entry.filename.ends_with(".555");
            palettes += entry.filename.ends_with(".COL");
        } catch (const std::exception& error) {
            throw std::runtime_error(entry.category + ':' + std::to_string(entry.id) + ' ' + entry.filename + ": " + error.what());
        }
    }
    std::cout << "Validated " << project.entries().size() << " archive entries across all 21 categories\n"
              << wtbs << " WTB resources; " << meshes << " meshes; " << vertices
              << " vertices; " << faces << " faces\n"
              << bwds << " BWD resources (" << tsks << " TSK scene tasks); " << images << " RGB555 images; " << palettes << " palettes\n"
              << aits << " AIT tables; " << shps << " SHP shape tables; " << fonts << " FONT bitmaps; "
              << tabls << " TABL directories; " << lumas << " LUMA tables; " << xycs << " XYC layouts; "
              << texts << " TEXT strings; " << ntxts << " NTXT lists; " << mtabs << " MTAB tables; " << disps << " DISP modules\n";
}

void export_obj(const mech2::Project& project, const mech2::Entry& entry, const std::filesystem::path& path) {
    const auto meshes = mech2::parse_wtb(project.data(entry));
    auto out = output_file(path);
    out << "# Recovered WTBO coordinates; original integer units. No inferred transforms/materials.\n";
    std::size_t base=1, object=0;
    for (const auto& mesh : meshes) {
        out << "o mesh_" << object++ << '\n';
        for (const auto& v : mesh.vertices) out << "v " << v.x << ' ' << v.y << ' ' << v.z << '\n';
        for (const auto& face : mesh.faces) {
            out << 'f';
            for (const auto index : face.indices) out << ' ' << base+index;
            out << '\n';
        }
        base += mesh.vertices.size();
    }
    out.close();
}

void export_texture(const mech2::Project& project, const mech2::Entry& entry, const std::filesystem::path& path) {
    if (!entry.filename.ends_with(".555")) throw std::runtime_error("texture requires a .555 resource");
    const auto image = mech2::decode_cel(project.data(entry));
    auto out=output_file(path);
    out << "P6\n" << image.width << ' ' << image.height << "\n255\n";
    for (const auto& pixel : image.pixels) {
        out.put(static_cast<char>(pixel.r));
        out.put(static_cast<char>(pixel.g));
        out.put(static_cast<char>(pixel.b));
    }
    out.close();
}

void export_palette(const mech2::Project& project, const mech2::Entry& entry, const std::filesystem::path& path) {
    if (!entry.filename.ends_with(".COL")) throw std::runtime_error("palette requires a .COL resource");
    const auto palette = mech2::decode_pal(project.data(entry));
    auto out=output_file(path);
    out << "P6\n256 256\n255\n";
    for (int y = 0; y < 256; ++y) {
        const int row = y / 16;
        for (int x = 0; x < 256; ++x) {
            const int col = x / 16;
            const auto& c = palette.colors[static_cast<std::size_t>(row * 16 + col)];
            out.put(static_cast<char>(c.r));
            out.put(static_cast<char>(c.g));
            out.put(static_cast<char>(c.b));
        }
    }
    out.close();
}

void export_mipmap(const mech2::Project& project, const mech2::Entry& entry, const std::filesystem::path& path) {
    if (!entry.filename.ends_with(".555")) throw std::runtime_error("mipmap requires a .555 resource");
    const auto data=project.data(entry);
    validate_image(entry,data);
    const auto width=u16(data,0);
    if (width!=u16(data,2)) throw std::runtime_error("original mipmap routine requires a square image");
    std::vector<std::uint16_t> pixels;
    pixels.reserve((data.size()-4)/2);
    for(std::size_t i=4;i<data.size();i+=2) pixels.push_back(u16(data,i));
    const auto result=mech2::downsample_555(pixels,width);
    auto out=output_file(path);
    const auto put=[&](std::uint16_t value) { out.put(static_cast<char>(value&255)); out.put(static_cast<char>(value>>8)); };
    put(width/2); put(width/2);
    for(const auto pixel:result) put(pixel);
    out.close();
}

std::uint32_t numeric_option(int argc,char** argv,int begin,std::string_view option) {
    if(argc==begin) return 0;
    if(argc!=begin+2 || std::string_view(argv[begin])!=option)
        throw std::runtime_error("expected "+std::string(option)+" followed by a number");
    return number(argv[begin+1]);
}

void scene_info(const mech2::Scene& scene,std::size_t representation) {
    std::size_t meshes=0,vertices=0,faces=0,textured=0;
    std::map<std::uint16_t,std::size_t> modes;
    for(const auto& object:scene.objects) for(const auto& mesh:object.meshes) {
        ++meshes;vertices+=mesh.vertices.size();faces+=mesh.faces.size();
        for(const auto& f:mesh.faces) {
            ++modes[f.render_mode()];
            if(f.is_textured()) ++textured;
        }
    }
    std::cout << "Representation " << representation << " of " << scene.representation_count
              << "; " << scene.objects.size() << " objects; " << meshes << " meshes; "
              << vertices << " vertices; " << faces << " faces (" << textured << " textured)\n"
              << "Render modes:";
    for(const auto& [mode,count]:modes) std::cout << " mode_" << mode << ':' << count;
    std::cout << "\nObject\tParent\tMesh\tWorld X\tWorld Y\tWorld Z\n";
    for(const auto& object:scene.objects) {
        const auto position=object.world.translation;
        std::cout << object.id << '\t' << object.parent_id << '\t' << object.mesh_name << '\t'
                  << position.x << '\t' << position.y << '\t' << position.z << '\n';
    }
    for(const auto& limitation:scene.limitations) std::cerr << limitation << '\n';
}

void export_scene_obj(const mech2::Scene& scene,const std::filesystem::path& path) {
    auto out=output_file(path);
    out << "# Static BWD object hierarchy; recovered scales and affine transforms.\n"
        << std::setprecision(9);
    std::size_t base=1,part=0;
    for(const auto& object:scene.objects) for(const auto& mesh:object.meshes) {
        out << "o object_" << object.id << "_part_" << part++ << '\n';
        for(const auto& v:mesh.vertices) {
            const auto point=object.world.apply({static_cast<float>(v.x)*object.scale.x,
                static_cast<float>(v.y)*object.scale.y,static_cast<float>(v.z)*object.scale.z});
            out << "v " << point.x << ' ' << point.y << ' ' << point.z << '\n';
            out << "vn " << v.normal_x << ' ' << v.normal_y << ' ' << v.normal_z << '\n';
            out << "vt " << v.u << ' ' << v.v << '\n';
        }
        for(const auto& face:mesh.faces) {
            out << 'f';
            for(const auto index:face.indices) {
                const auto idx=base+index;
                out << ' ' << idx << '/' << idx << '/' << idx;
            }
            out << '\n';
        }
        base+=mesh.vertices.size();
    }
    out.close();
    for(const auto& limitation:scene.limitations) std::cerr << limitation << '\n';
}

void texture_table_info(const mech2::Project& project,const mech2::TextureTable& table) {
    std::cout << table.group_count() << " image groups; " << table.binding_count() << " bindings\n"
              << "Binding\tGroup\tFrame\tPeriod\tMode\tCEL\tFilename\n";
    for(std::size_t id=0;id<mech2::TextureTable::capacity;++id) {
        const auto& binding=table.binding(static_cast<int>(id));
        if(binding.group<0) continue;
        const auto image=table.image_id(static_cast<int>(id));
        std::string filename;
        if(image) for(const auto& entry:project.entries())
            if(entry.category=="CEL" && entry.id==*image) {filename=entry.filename;break;}
        std::cout << id << '\t' << binding.group << '\t' << binding.frame << '\t'
                  << binding.period << '\t' << binding.mode << '\t';
        if(image) std::cout << *image;
        std::cout << '\t' << filename << '\n';
    }
}

void run_sim(const mech2::Project& project, const std::string& bwd_name, const std::string& mek_name, int ticks, bool fire, bool jumpjets,
             const std::optional<std::filesystem::path>& hud_ppm = std::nullopt) {
    const auto& bwd_entry = select(project, bwd_name);
    const auto& mek_entry = select(project, mek_name);

    const auto chunks = mech2::parse_bwd(project.data(bwd_entry));
    const auto loadout = mech2::decode_mek(project.data(mek_entry));

    mech2::PlanetEnvironment planet;
    mech2::ClimateEnvironment climate;
    mech2::MissionInit mission_init;
    std::vector<mech2::MissionObjective> objectives;

    for (const auto& c : chunks) {
        if (c.tag == "PLNT") planet = mech2::decode_plnt(c.payload);
        else if (c.tag == "CLIM") climate = mech2::decode_clim(c.payload);
        else if (c.tag == "INIT") mission_init = mech2::decode_init(c.payload);
        else if (c.tag == "OBJL") objectives.push_back(mech2::decode_objl(c.payload));
    }

    mech2::Simulation sim;
    const auto chassis = mech2::load_mech_chassis(project, mek_entry);
    sim.init_mech(loadout, chassis.physics);
    sim.init_environment(planet, climate);
    sim.mission_manager().init(mission_init);
    for (const auto& obj : objectives) {
        sim.mission_manager().add_objective(obj);
    }

    // Load AIT tables and BWD scene tasks
    sim.ai_manager().set_ait_tables(mech2::load_all_ait_tables(project));
    sim.task_runner().load_tasks(mech2::extract_bwd_scene_tasks(chunks));

    std::cout << "Loaded Mech: " << mek_entry.filename << " (" << loadout.tonnage << " tons, "
              << loadout.weapons.size() << " weapons, " << loadout.heat_sinks << " cooling capacity)\n"
              << "  Chassis: " << chassis.model->filename << ", " << chassis.parameters->filename
              << " (Clearance=" << chassis.physics.ground_clearance
              << ", Radius=" << chassis.physics.collision_radius
              << ", Twist=" << chassis.physics.torso_twist_limit_deg << " deg)\n"
              << "Loaded World: " << bwd_entry.filename << " (Gravity=" << planet.gravity
              << " G, Temp=" << climate.ambient_temperature << " C, Objectives=" << objectives.size()
              << ", SceneTasks=" << sim.task_runner().tasks().size()
              << ", AIT=" << sim.ai_manager().ait_tables().size() << ")\n";

    mech2::AnalogControlState controls;
    controls.throttle = 0.5f;
    controls.rudder = jumpjets ? 0.0f : 0.1f;
    controls.jumpjets = jumpjets;
    controls.fire_primary = fire;

    constexpr float dt = 0.05f;
    for (int t = 0; t < ticks; ++t) {
        sim.step(dt, controls);
    }

    if (hud_ppm) {
        std::optional<mech2::VfxFont> font;
        for (const auto& e : project.entries()) {
            if (upper(e.filename) == "BASE6X7.FNT") {
                font = mech2::parse_vfx_font(project.data(e), e.filename);
                break;
            }
        }
        const int w = 640, h = 480;
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w * h * 3), 12);
        const auto hud_state = sim.build_hud_state(font ? &(*font) : nullptr);
        mech2::render_hud_overlay(rgb, w, h, hud_state);
        auto out = output_file(*hud_ppm);
        out << "P6\n" << w << ' ' << h << "\n255\n";
        out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
        out.close();
    }

    const auto& s = sim.state();
    std::cout << "Simulation after " << ticks << " ticks (" << ticks * dt << " s):\n"
              << "  Position: (" << s.pos_x << ", " << s.pos_y << ", " << s.pos_z << ")\n"
              << "  Speed: " << s.current_speed << " world units/s (Heading: " << s.heading_deg << " deg)\n"
              << "  Jump Fuel: " << s.jump.fuel_ticks << " ticks"
              << (s.jump_jets_firing ? " [FIRING]" : "") << "\n"
              << "  Torso Twist: " << s.torso_twist_deg << " deg\n"
              << "  Heat: " << s.current_heat << " / " << s.max_heat << (s.shutdown ? " [SHUTDOWN]" : "") << "\n"
              << "  Armor Remaining: " << sim.player_health().total_armor_remaining() << "\n"
              << "  Active Projectiles: " << s.projectiles.size() << "\n"
              << "  Mission Time Remaining: " << sim.mission_manager().time_remaining() << " s\n"
              << "  Mission Status: " << (sim.mission_manager().is_success() ? "SUCCESS" : (sim.mission_manager().is_failed() ? "FAILED" : "IN_PROGRESS")) << '\n';
}

// Set by the windowed entry point: errors go to a dialog, since nobody sees a console. Only
// a build with the viewer has the dialogs that read it.
[[maybe_unused]] bool gui_start = false;

void usage() {
    std::cout << "MechWarrior 2 ATI reconstruction: the game (mech2 shell) and its tools\n"
              << "  mech2 info <MW2.PRJ>\n"
              << "  mech2 list <MW2.PRJ> [filename substring]\n"
              << "  mech2 validate <MW2.PRJ>\n"
              << "  mech2 inspect <MW2.PRJ> <filename|CATEGORY:ID>\n"
              << "  mech2 extract <MW2.PRJ> <resource> <output>\n"
              << "  mech2 obj <MW2.PRJ> <resource> <output.obj>\n"
              << "  mech2 texture <MW2.PRJ> <resource.555> <output.ppm>\n"
              << "  mech2 palette <MW2.PRJ> <resource.COL> <output.ppm>\n"
              << "  mech2 mipmap <MW2.PRJ> <resource.555> <output.555>\n"
              << "  mech2 view <MW2.PRJ> [filename.wtb] [--screenshot output.bmp] [--wireframe] [--mode N] [--hud]\n"
              << "  mech2 scene <MW2.PRJ> <resource.BWD> [--representation N]\n"
              << "  mech2 view-scene <MW2.PRJ> <resource.BWD> [--representation N] [--screenshot output.bmp] [--wireframe] [--mode N] [--hud]\n"
              << "  mech2 scene-obj <MW2.PRJ> <resource.BWD> <output.obj> [--representation N]\n"
              << "  mech2 textures <MW2.PRJ> <resource.BWD> [--tick N]\n"
              << "  mech2 trace-bwd <MW2.PRJ> <resource.BWD> [--loose-dir DIR] [--prefer-loose] [--summary]\n"
              << "  mech2 textures-recursive <MW2.PRJ> <resource.BWD> [--loose-dir DIR] [--prefer-loose] [--tick N]\n"
              << "  mech2 sim <MW2.PRJ> <world.BWD> <chassis.MEK> [--ticks N] [--fire] [--jumpjets] [--hud-ppm output.ppm]\n"
              << "  mech2 play <MW2.PRJ> <world.BWD> <chassis.MEK> [--screenshot output.bmp] [--ticks N] [--fire] [--jumpjets] [--night-vision]\n"
              << "             [--command NAME] [--network-loopback] [--type TEXT] [--send] [--key CODE] [--debug]\n"
              << "             [--ai-pilot] (scripted playthrough: the native AI flies the player)\n"
              << "             [--enemy-star MEK[,MEK...]] (the shell's enemy lance: en01..05star.bwd)\n"
              << "             [--input-map INPUT.MAP] [--hold CONTROL] [--audio-wav out.wav]\n"
              << "             [--mission-results mw2msn.cfg] [--mission-stats mw2car.cfg] (SimMain's exit files)\n"
              << "             [--keep-userstar] (the game directory's USERSTAR.BWD as a command-line launch sees it)\n"
              << "             [--step S] (headless: S simulated seconds per update, default 0.05; --ticks counts updates)\n"
              << "             [--run-seconds S] [--frame-stall-ms N] (interactive loop: timed exit with a clock report; a slow renderer)\n"
              << "             [--renderer auto|software|replay|vulkan] (auto: Vulkan for the window, software for screenshots)\n"
              << "             [--resolution WxH] [--fullscreen|--windowed] [--native-display] (modern displays: widescreen\n"
              << "             view and a scaled HUD; the shell keeps its choice in MECH2DSP.CFG)\n"
              << "             [--controls modern|classic] [--controls-file MECH2CTL.CFG] [--mouse-sensitivity X] (modern\n"
              << "             keyboard and mouse controls; sim-main reads the shell's MECH2CTL.CFG, default modern)\n"
              << "  mech2 debrief <mw2msn.cfg> <mw2car.cfg> [--difficulty MW2DIF.CFG] [--star SLOTS:TONS[:T1,T2...]]\n"
              << "               [--career MW2REG.CFG --pilot N [--mode 0|1|2] [--write]] [--params mw2prm.cfg]\n"
              << "  mech2 sim-main <MW2.PRJ> <mw2prm.cfg> [play options] (MECH2.EXE's hand-over: mission and stars from the shell)\n"
              << "  mech2 run [game directory] (the packaged start: the game from the folder named, remembered or\n"
              << "            found beside the program or in the per-user folder, with its saves in that folder)\n"
              << "  mech2 shell <game directory> [--save DIR] [--mouse X,Y] [--click] [--key] [--type TEXT] [--enter]\n"
              << "              [--wait MS]... [--screenshot out.ppm] (MW2REG.CFG is read from and written to --save)\n"
              << "              [--menu X,Y] [--window] (a click at window X,Y over the menu bar; the bar in the shot)\n"
              << "              [--resume] (back from SimMain: mw2prm.cfg, mw2msn.cfg and MW2CAR.CFG in --save)\n"
              << "  mech2 shell-music <game dir> <id> <out.mid|out.wav> [seconds] (DATABASE.MW2 XMIDI 34..73)\n"
              << "  mech2 mpack <file.MW2> [id output] (DATABASE.MW2/ARCH*.MW2: list, or export; PCX as PPM)\n"
              << "  mech2 smk <file.SMK> <frame> <output.ppm> [--wav out.wav]\n"
              << "  mech2 shp <file.SHP> <shape> <output.ppm> [palette.PAL]\n"
              << "  mech2 rng <seed> <count>\n";
}

int run(int argc, char** argv) {
    if (argc < 2 || std::string_view(argv[1]) == "--help") { usage(); return 0; }
    std::string command=argv[1];
    // sim-main: MECH2.EXE's hand-over. The shell's mw2prm.cfg names the mission at +0x118
    // (SimMain's FUN_100373e0) and holds both stars; it becomes a play run.
    std::optional<mech2::ShellParams> shell_params;
    std::filesystem::path shell_params_directory;
    std::vector<std::string> sim_main_storage;
    std::vector<char*> sim_main_argv;
    if (command == "sim-main") {
        if (argc < 4) throw std::runtime_error("sim-main needs <MW2.PRJ> <mw2prm.cfg>");
        std::ifstream in(argv[3], std::ios::binary);
        if (!in) throw std::runtime_error(std::string("cannot read ") + argv[3]);
        shell_params = mech2::decode_shell_params(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        shell_params_directory = std::filesystem::path(argv[3]).parent_path();
        const std::string line(shell_params->command_line.data(),
            strnlen(shell_params->command_line.data(), shell_params->command_line.size()));
        const auto parsed = mech2::parse_sim_command_line(line);
        const auto& player = shell_params->stars[0];
        if (parsed.mission.empty() || player.count < 1 || player.members[0].chassis < 0)
            throw std::runtime_error("mw2prm.cfg names no mission or player mech");
        std::cout << "sim-main: \"" << line << "\" -> mission " << parsed.mission << '\n';
        sim_main_storage = {argv[0], "play", argv[2], parsed.mission + ".BWD",
            std::string(player.members[0].mek.data(), strnlen(player.members[0].mek.data(), 16)) + ".MEK"};
        // OF= / OE= (FUN_100408e0): the shell's star formations replace the STAR records' names.
        if (!parsed.briefing.empty()) sim_main_storage.insert(sim_main_storage.end(), {"--launch-picture", parsed.briefing});
        if (!parsed.launch_animation.empty()) sim_main_storage.insert(sim_main_storage.end(), {"--launch-animation", parsed.launch_animation});
        if (!parsed.player_formation.empty()) sim_main_storage.insert(sim_main_storage.end(), {"--player-formation", parsed.player_formation});
        if (!parsed.other_formation.empty()) sim_main_storage.insert(sim_main_storage.end(), {"--other-formation", parsed.other_formation});
        for (int i = 4; i < argc; ++i) sim_main_storage.emplace_back(argv[i]);
        for (auto& arg : sim_main_storage) sim_main_argv.push_back(arg.data());
        sim_main_argv.push_back(nullptr);
        argc = static_cast<int>(sim_main_storage.size());
        argv = sim_main_argv.data();
        command = "play";
    }
    if (command == "run") {
        // The packaged start (a port extension): MECH2.EXE's loop on the player's own copy of
        // the game, found as launcher.hpp describes, with the saves in the per-user folder.
#ifdef MECH2_HAS_VIEWER
        if (argc > 3) throw std::runtime_error("run takes one game directory at most");
        const auto data = mech2::user_data_directory();
        if (data.empty()) throw std::runtime_error("no per-user folder: APPDATA or HOME is not set");
        const auto folders = mech2::choose_launch_folders(mech2::program_directory(), data, std::getenv("MECH2_GAME_DIR"),
            argc == 3 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt);
        if (!folders) {
            const auto text = argc == 3 ? std::string(argv[2]) + " does not hold the game.\n\n" + mech2::missing_game_message(data)
                                        : mech2::missing_game_message(data);
            std::cerr << text << '\n';
            if (gui_start) mech2::missing_game_dialog(text, data / "game");
            return 2;
        }
        std::cout << "run: game " << folders->game.string() << ", saves " << folders->save.string() << '\n';
        std::vector<std::string> args{argv[0], "shell", folders->game.string(), "--save", folders->save.string()};
        std::vector<char*> pointers;
        for (auto& arg : args) pointers.push_back(arg.data());
        pointers.push_back(nullptr);
        return run(static_cast<int>(args.size()), pointers.data());
#else
        throw std::runtime_error("this build has no SDL window; run needs one");
#endif
    }
    if (command == "rng") {
        if (argc != 4) throw std::runtime_error("rng needs seed and count");
        mech2::LegacyRandom random(number(argv[2]));
        const auto count=number(argv[3]);
        for (std::uint32_t i=0;i<count;++i) std::cout << random.next() << '\n';
        return 0;
    }
    if (command == "shell") {
        // MW2SHELL from its main menu (message 0x40e). Headless: a script of
        // "click X,Y", "key" and "wait MS" steps, with a final --screenshot.
        if (argc < 3) throw std::runtime_error("shell needs <game directory>");
        std::filesystem::path save_directory;
        for (int i = 3; i + 1 < argc; ++i)
            if (std::string_view(argv[i]) == "--save") save_directory = argv[i + 1];
        auto runner = std::make_unique<mech2::ShellRunner>(argv[2], save_directory);
        auto& shell = *runner;
        bool resume = false;
        for (int i = 3; i < argc; ++i)
            if (std::string_view(argv[i]) == "--resume") resume = true;
        if (resume) shell.resume(); // Back from SimMain: mw2prm.cfg in --save.
        else shell.start();
        int mouse_x = -1, mouse_y = -1;
        std::optional<std::string> screenshot;
        bool window_shot = false; // --window: the screenshot has the menu bar over the frame
        std::vector<std::string> script;
        for (int i = 3; i < argc; ++i) {
            const std::string_view opt = argv[i];
            if (opt == "--mouse" && i + 1 < argc) script.push_back(std::string("move ") + argv[++i]);
            else if (opt == "--click") script.push_back("click");
            else if (opt == "--key") script.push_back("key");
            else if (opt == "--wait" && i + 1 < argc) script.push_back(std::string("wait ") + argv[++i]);
            else if (opt == "--screenshot" && i + 1 < argc) screenshot = argv[++i];
            else if (opt == "--type" && i + 1 < argc) script.push_back(std::string("type ") + argv[++i]);
            else if (opt == "--enter") script.push_back("type \r");
            else if (opt == "--menu" && i + 1 < argc) script.push_back(std::string("menu ") + argv[++i]);
            else if (opt == "--window") window_shot = true;
            else if (opt == "--save" && i + 1 < argc) ++i;
            else if (opt == "--resume") continue;
            else throw std::runtime_error("unknown shell option: " + std::string(opt));
        }
        const auto flush = [&] { for (const auto& line : shell.take_log()) std::cout << line << '\n'; };
        if (screenshot) {
            shell.step(0, mouse_x, mouse_y, false);
            for (const auto& step : script) {
                if (step.starts_with("move ")) {
                    const auto value = step.substr(5);
                    const auto comma = value.find(',');
                    if (comma == std::string::npos) throw std::runtime_error("--mouse needs X,Y");
                    mouse_x = static_cast<int>(number(value.substr(0, comma)));
                    mouse_y = static_cast<int>(number(value.substr(comma + 1)));
                    shell.step(0, mouse_x, mouse_y, false);
                } else if (step.starts_with("menu ")) { // A click at window X,Y (the bar is rows 0..18)
                    const auto value = step.substr(5);
                    const auto comma = value.find(',');
                    if (comma == std::string::npos) throw std::runtime_error("--menu needs X,Y");
                    const auto x = static_cast<int>(number(value.substr(0, comma)));
                    const auto y = static_cast<int>(number(value.substr(comma + 1)));
                    if (!shell.menu_click(x, y)) shell.step(0, x, y - mech2::ShellMenuBar::kHeight, true);
                    mouse_x = x;
                    mouse_y = y - mech2::ShellMenuBar::kHeight;
                } else if (step == "click") shell.step(0, mouse_x, mouse_y, true);
                else if (step == "key") shell.step(0, mouse_x, mouse_y, false, true);
                else if (step.starts_with("type ")) {
                    for (const char c : step.substr(5)) shell.type(c);
                    shell.step(0, mouse_x, mouse_y, false);
                }
                else for (auto left = static_cast<double>(number(step.substr(5))); left > 0; left -= 10)
                    shell.step(std::min(10.0, left), mouse_x, mouse_y, false);
                flush();
            }
            auto rgb = shell.frame(mouse_x, mouse_y).rgb();
            int height = mech2::ShellCanvas::kHeight;
            if (window_shot) {
                rgb.clear();
                for (const auto& c : shell.window_rgb(mouse_x, mouse_y + mech2::ShellMenuBar::kHeight)) {
                    rgb.push_back(c.r);
                    rgb.push_back(c.g);
                    rgb.push_back(c.b);
                }
                height += mech2::ShellMenuBar::kHeight;
            }
            std::ofstream out(*screenshot, std::ios::binary);
            out << "P6\n" << mech2::ShellCanvas::kWidth << ' ' << height << "\n255\n";
            out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
            std::cout << "screen 0x" << std::hex << shell.screen() << std::dec << " mode " << shell.mode()
                      << (shell.movie() ? " (movie)" : "") << '\n';
            return 0;
        }
#ifdef MECH2_HAS_VIEWER
        // MECH2.EXE's loop (FUN_0040161d): the shell, then SimMain with mw2prm.cfg's command
        // line, then the shell again from mw2prm.cfg, until the shell is closed.
        for (;;) {
            mech2::run_shell(*runner);
            if (!runner->launch()) return 0;
            const std::filesystem::path game = argv[2];
            const auto save = save_directory.empty() ? game : save_directory;
            std::vector<std::string> args{argv[0], "sim-main", (game / "MW2.PRJ").string(), (save / "mw2prm.cfg").string(),
                "--mission-results", (save / "mw2msn.cfg").string(), "--mission-stats", (save / "MW2CAR.CFG").string()};
            // The display settings Combat Variables keeps (a port extension).
            const auto display = runner->display_settings();
            args.insert(args.end(), {"--resolution", mech2::format_display_resolution(display.width, display.height),
                                     display.fullscreen ? "--fullscreen" : "--windowed"});
            std::vector<char*> pointers;
            for (auto& arg : args) pointers.push_back(arg.data());
            pointers.push_back(nullptr);
            if (run(static_cast<int>(args.size()), pointers.data()) != 0) return 1;
            runner = std::make_unique<mech2::ShellRunner>(game, save_directory);
            runner->resume();
        }
#else
        throw std::runtime_error("this build has no SDL window; use --screenshot");
#endif
    }
    if (command == "shell-music") {
        // A shell song (DATABASE.MW2 XMIDI) as a Standard MIDI File, or rendered to a WAV
        // through FluidSynth and ShellMusic (the sequencer the shell uses).
        if (argc < 5) throw std::runtime_error("shell-music needs <game dir> <id> <out.mid|out.wav> [seconds]");
        const std::filesystem::path game = argv[2];
        std::ifstream in(game / "DATABASE.MW2", std::ios::binary);
        if (!in) throw std::runtime_error("cannot read DATABASE.MW2");
        const mech2::MPackDatabase database(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        const auto id = std::stoi(argv[3]);
        auto song = mech2::parse_xmidi(database.unpack(id));
        const auto events = song.events.size();
        const auto length = song.length;
        const std::filesystem::path out_path = argv[4];
        std::vector<std::uint8_t> bytes;
        if (out_path.extension() == ".mid") bytes = mech2::xmidi_to_smf(song);
        else {
#ifdef MECH2_HAS_VIEWER
            std::string note;
            auto synth = mech2::make_fluid_synth(mech2::find_soundfont(game), mech2::ShellSound::kRate, note);
            std::cout << note << '\n';
            if (!synth) return 1;
            mech2::ShellMusic music;
            music.set_synth(std::move(synth));
            music.play(id, std::move(song));
            const double seconds = argc > 5 ? std::stod(argv[5]) : 30.0;
            const auto frames = static_cast<std::size_t>(seconds * mech2::ShellSound::kRate);
            std::vector<float> mix(frames, 0.0f);
            for (std::size_t at = 0; at < frames; at += 220) // 10 ms at a time, as the shell steps
                music.render(std::span<float>(mix).subspan(at, std::min<std::size_t>(220, frames - at)), mech2::ShellSound::kRate);
            const auto put32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i))); };
            const auto put16 = [&](std::uint16_t v) { bytes.push_back(static_cast<std::uint8_t>(v)); bytes.push_back(static_cast<std::uint8_t>(v >> 8)); };
            const auto data = static_cast<std::uint32_t>(frames * 2);
            for (const char c : std::string("RIFF")) bytes.push_back(static_cast<std::uint8_t>(c));
            put32(36 + data);
            for (const char c : std::string("WAVEfmt ")) bytes.push_back(static_cast<std::uint8_t>(c));
            put32(16); put16(1); put16(1); put32(mech2::ShellSound::kRate); put32(mech2::ShellSound::kRate * 2); put16(2); put16(16);
            for (const char c : std::string("data")) bytes.push_back(static_cast<std::uint8_t>(c));
            put32(data);
            for (const auto v : mix) put16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(v, -32768.0f, 32767.0f))));
#else
            throw std::runtime_error("this build renders no audio; write a .mid instead");
#endif
        }
        std::ofstream(out_path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        std::cout << "song " << id << ": " << events << " events, " << length / 120.0 << " s -> " << out_path.string() << '\n';
        return 0;
    }
    if (command == "mpack") {
        // MW2SHELL's MPack databases (DATABASE.MW2, ARCH*.MW2): list, or export one entry.
        // Entries that start with a known signature are stored; others are LZSS-packed.
        if (argc < 3) throw std::runtime_error("mpack needs <file.MW2> [id output]");
        std::ifstream in(argv[2], std::ios::binary);
        if (!in) throw std::runtime_error(std::string("cannot read ") + argv[2]);
        const mech2::MPackDatabase database(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        const auto stored = [](std::span<const std::uint8_t> b) {
            const std::string head(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(4, b.size())));
            return head == "1.10" || head.starts_with("1.") || head.starts_with("MZ") || head == "RIFF";
        };
        const auto contents = [&](std::int32_t id) {
            const auto raw = database.raw(id);
            if (stored(raw)) return std::vector<std::uint8_t>(raw.begin(), raw.end());
            try { return database.unpack(id); } // ARCH*.MW2 hold stored hypertext records.
            catch (const std::runtime_error&) { return std::vector<std::uint8_t>(raw.begin(), raw.end()); }
        };
        const auto kind = [](const std::vector<std::uint8_t>& b) -> std::string {
            if (b.size() >= 4 && b[0] == 0x0a && b[2] == 1 && b[3] == 8) return "PCX";
            if (b.size() >= 4 && std::string(b.begin(), b.begin() + 4) == "1.10") return "VFX shapes";
            if (b.size() >= 2 && b[0] == '1' && b[1] == '.') return "VFX font";
            if (b.size() >= 12 && std::string(b.begin() + 8, b.begin() + 12) == "XDIR") return "XMIDI";
            if (b.size() >= 4 && std::string(b.begin(), b.begin() + 4) == "RIFF") return "WAV";
            if (b.size() >= 2 && b[0] == 'M' && b[1] == 'Z') return "executable";
            if (b.size() >= 2 && b[0] == 0 && b[1] == 1) return "archive text";
            return "data";
        };
        if (argc == 3) {
            for (std::int32_t id = 1; id <= static_cast<std::int32_t>(database.size()); ++id) {
                const auto b = contents(id);
                std::cout << id << ": " << kind(b) << ", " << b.size() << " bytes";
                if (kind(b) == "PCX") {
                    const auto image = mech2::decode_pcx(b);
                    std::cout << ", " << image.width << 'x' << image.height;
                }
                std::cout << '\n';
            }
            return 0;
        }
        if (argc < 5) throw std::runtime_error("mpack export needs <id> <output>");
        const auto b = contents(static_cast<std::int32_t>(number(argv[3])));
        std::ofstream out(argv[4], std::ios::binary);
        if (kind(b) == "PCX") { // As PPM.
            const auto image = mech2::decode_pcx(b);
            out << "P6\n" << image.width << ' ' << image.height << "\n255\n";
            for (const auto p : image.pixels) {
                const auto c = image.palette.colors[p];
                out.put(static_cast<char>(c.r)).put(static_cast<char>(c.g)).put(static_cast<char>(c.b));
            }
        } else {
            out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        }
        return 0;
    }
    if (command == "smk") {
        // A Smacker video frame as PPM, and optionally every frame's audio track 0 as WAV.
        if (argc < 5) throw std::runtime_error("smk needs <file.SMK> <frame> <output.ppm> [--wav out.wav]");
        std::ifstream in(argv[2], std::ios::binary);
        if (!in) throw std::runtime_error(std::string("cannot read ") + argv[2]);
        mech2::SmackerVideo video(std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {}));
        const auto wanted = number(argv[3]);
        std::optional<std::string> wav;
        if (argc > 6 && std::string_view(argv[5]) == "--wav") wav = argv[6];
        mech2::SmackerFrame frame, shown;
        std::vector<std::uint8_t> audio;
        std::uint32_t index = 0;
        bool found = false;
        while (video.next(frame)) {
            audio.insert(audio.end(), frame.audio[0].begin(), frame.audio[0].end());
            if (index++ == wanted) { shown = frame; found = true; if (!wav) break; }
        }
        if (!found) throw std::runtime_error("frame index out of range");
        std::ofstream out(argv[4], std::ios::binary);
        out << "P6\n" << video.width() << ' ' << video.height() << "\n255\n";
        for (const auto p : shown.pixels) {
            const auto c = shown.palette.colors[p];
            out.put(static_cast<char>(c.r)).put(static_cast<char>(c.g)).put(static_cast<char>(c.b));
        }
        const auto& track = video.audio_tracks()[0];
        std::cout << video.width() << 'x' << video.height() << ", " << video.frame_count() << " frames at "
                  << video.frame_ms() << " ms";
        if (track.present)
            std::cout << ", audio " << track.rate << " Hz " << (track.sixteen_bit ? 16 : 8) << "-bit "
                      << (track.stereo ? "stereo" : "mono");
        std::cout << '\n';
        if (wav && track.present) {
            std::ofstream w(*wav, std::ios::binary);
            const auto u32 = [&](std::uint32_t v) { for (int b = 0; b < 4; ++b) w.put(static_cast<char>(v >> (8 * b))); };
            const auto u16 = [&](std::uint16_t v) { w.put(static_cast<char>(v)); w.put(static_cast<char>(v >> 8)); };
            const std::uint16_t channels = track.stereo ? 2 : 1, bits = track.sixteen_bit ? 16 : 8;
            w.write("RIFF", 4); u32(36 + static_cast<std::uint32_t>(audio.size())); w.write("WAVEfmt ", 8); u32(16);
            u16(1); u16(channels); u32(track.rate); u32(track.rate * channels * bits / 8);
            u16(static_cast<std::uint16_t>(channels * bits / 8)); u16(bits);
            w.write("data", 4); u32(static_cast<std::uint32_t>(audio.size()));
            w.write(reinterpret_cast<const char*>(audio.data()), static_cast<std::streamsize>(audio.size()));
        }
        return 0;
    }
    if (command == "shp") {
        // A loose VFX shape table (the shell's LAUNCH\\ and SMK\\ pictures) as PPM, coloured
        // by its own VFX_shape_colors over black (or an optional PAL file).
        if (argc < 5) throw std::runtime_error("shp needs <file.SHP> <shape> <output.ppm> [palette.PAL]");
        const auto read = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::runtime_error("cannot read " + path.string());
            return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
        };
        const auto table = mech2::parse_vfx_shape_table(read(argv[2]), argv[2]);
        const auto index = number(argv[3]);
        if (index >= table.shapes.size()) throw std::runtime_error("shape index out of range");
        const auto& shape = table.shapes[index];
        mech2::Palette palette{};
        if (argc > 5) palette = mech2::decode_pal(read(argv[5]));
        mech2::apply_vfx_shape_colors(palette, shape);
        std::ofstream out(argv[4], std::ios::binary);
        out << "P6\n" << shape.width << ' ' << shape.height << "\n255\n";
        for (std::size_t i = 0; i < shape.pixels.size(); ++i) {
            const auto c = shape.opaque_mask[i] ? palette.colors[shape.pixels[i]] : mech2::RgbColor{};
            out.put(static_cast<char>(c.r)).put(static_cast<char>(c.g)).put(static_cast<char>(c.b));
        }
        std::cout << table.shape_count << " shapes; shape " << index << ": " << shape.width << 'x' << shape.height
                  << ", " << shape.colors.size() << " colours\n";
        return 0;
    }
    if (command == "debrief") {
        // MW2SHELL FUN_1000dd8d over SimMain's exit files.
        if (argc < 4) throw std::runtime_error("debrief needs mw2msn.cfg and mw2car.cfg");
        const auto read = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::runtime_error("cannot read " + path.string());
            return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
        };
        const auto results = mech2::decode_mission_results(read(argv[2]));
        // The shell reads MW2CAR.CFG's first 0x50 bytes; the rest stays zero.
        auto car = read(argv[3]);
        car.resize(std::max(car.size(), mech2::kMissionStatsSize));
        std::fill(car.begin() + 0x50, car.end(), std::uint8_t{0});
        const auto stats = mech2::decode_mission_stats(car);
        mech2::ShellDifficulty difficulty; // Medium, heat tracking, no altered reality.
        difficulty.bytes[3] = difficulty.bytes[4] = difficulty.bytes[5] = 1;
        mech2::DebriefStar star;
        std::optional<std::filesystem::path> career_path;
        std::int32_t pilot_index = -1, mode = 2;
        bool write_career = false;
        for (int i = 4; i < argc; ++i) {
            const std::string_view opt = argv[i];
            if (opt == "--difficulty" && i + 1 < argc) difficulty = mech2::decode_shell_difficulty(read(argv[++i]));
            else if (opt == "--career" && i + 1 < argc) career_path = argv[++i];
            else if (opt == "--pilot" && i + 1 < argc) pilot_index = static_cast<std::int32_t>(number(argv[++i]));
            else if (opt == "--mode" && i + 1 < argc) mode = static_cast<std::int32_t>(number(argv[++i]));
            else if (opt == "--write") write_career = true;
            else if (opt == "--params" && i + 1 < argc) { // mw2prm.cfg: mode, pilot and the player's star
                const auto params = mech2::decode_shell_params(read(argv[++i]));
                mode = params.mode;
                if (params.pilot >= 0) pilot_index = params.pilot;
                star = mech2::debrief_star(params.stars[0]);
            }
            else if (opt == "--star" && i + 1 < argc) { // SLOTS:TONS_PER_SLOT[:T1,T2,...]
                std::string spec = argv[++i];
                std::vector<std::int32_t> values;
                for (std::size_t at = 0; at <= spec.size();) {
                    const auto next = spec.find_first_of(":,", at);
                    values.push_back(static_cast<std::int32_t>(number(spec.substr(at, next - at))));
                    if (next == std::string::npos) break;
                    at = next + 1;
                }
                if (values.size() < 2) throw std::runtime_error("--star needs SLOTS:TONS_PER_SLOT");
                star.slots = values[0];
                star.tons_per_slot = values[1];
                star.member_tons.assign(values.begin() + 2, values.end());
            } else throw std::runtime_error("unknown debrief option: " + std::string(opt));
        }
        // FUN_1000f159: without a career file the pilot is a scratch record.
        std::vector<mech2::PilotRecord> pilots = career_path ? mech2::decode_career(read(*career_path))
                                                            : mech2::default_career();
        if (career_path && (pilot_index < 0 || pilot_index >= static_cast<std::int32_t>(pilots.size())))
            throw std::runtime_error("--career needs --pilot 0..19");
        auto& pilot = pilots[static_cast<std::size_t>(std::max(pilot_index, 0))];
        const auto rank_before = pilot.rank;
        const auto shell = mech2::native_shell_mission_return(mode, pilot, difficulty, stats, results, star);
        std::cout << "Time   Type                 Objective                           Status\n";
        for (const auto& row : shell.objectives)
            std::cout << std::left << std::setw(7) << row.time << std::setw(21) << row.type << std::setw(36)
                      << row.objective << row.status << std::right << '\n';
        std::cout << '\n';
        const auto& debrief = shell.debrief;
        for (const auto& line : debrief.lines) {
            std::cout << line.text;
            if (line.scored) std::cout << std::string(line.text.size() < 48 ? 48 - line.text.size() : 1, ' ') << line.points;
            std::cout << '\n';
        }
        std::cout << "Career Honor:" << std::string(35, ' ') << shell.career_honor << '\n';
        std::cout << "honor " << debrief.honor << " (career: kills +" << debrief.career.kills << ", hits +"
                  << debrief.career.hits << ", shots +" << debrief.career.shots << ")\n";
        if (mode != 2)
            std::cout << "rank " << mech2::shell_rank_name(rank_before) << " -> " << mech2::shell_rank_name(pilot.rank)
                      << ", campaign mission " << pilot.mission << '\n';
        if (write_career && career_path) { // FUN_100201cc
            const auto bytes = mech2::encode_career(pilots);
            std::ofstream out(*career_path, std::ios::binary);
            if (!out) throw std::runtime_error("cannot write " + career_path->string());
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        return 0;
    }
    if (argc < 3) throw std::runtime_error("missing project path; see --help");
    auto project=mech2::Project::load(argv[2]);
    if (command == "validate" && argc == 3) { validate(project); return 0; }
    if (command == "info" && argc == 3) {
        std::map<std::string,std::pair<std::size_t,std::size_t>> counts;
        for (const auto& e : project.entries()) { ++counts[e.category].first; counts[e.category].second+=e.payload_size; }
        std::cout << "Category\tEntries\tPayload bytes\n";
        for (const auto& [category,count] : counts) std::cout << category << '\t' << count.first << '\t' << count.second << '\n';
        return 0;
    }
    if (command == "list" && (argc == 3 || argc == 4)) {
        const auto filter=argc == 4 ? upper(argv[3]) : "";
        std::cout << "Resource\tFilename\tBytes\tPayload offset\n";
        for (const auto& e : project.entries()) if (upper(e.filename).find(filter) != std::string::npos) record(e);
        return 0;
    }
    if (command == "view" || command == "view-scene") {
#ifdef MECH2_HAS_VIEWER
        mech2::ViewerOptions options;
        for (int i=3;i<argc;++i) {
            if (std::string_view(argv[i]) == "--screenshot") {
                if (++i == argc) throw std::runtime_error("missing screenshot path");
                options.screenshot=argv[i];
                if (std::filesystem::exists(*options.screenshot)) throw std::runtime_error("screenshot output already exists");
            } else if(std::string_view(argv[i])=="--representation") {
                if(command!="view-scene") throw std::runtime_error("representation selection requires view-scene");
                if(++i==argc) throw std::runtime_error("missing representation number");
                options.representation=number(argv[i]);
            } else if(std::string_view(argv[i])=="--wireframe") {
                options.render_mode = 0;
            } else if(std::string_view(argv[i])=="--mode") {
                if(++i==argc) throw std::runtime_error("missing render mode number (0=wireframe, 1=shaded, 2=shaded+wire)");
                options.render_mode = number(argv[i]);
            } else if(std::string_view(argv[i])=="--hud") {
                options.show_hud = true;
            } else if (!options.resource) options.resource=argv[i];
            else throw std::runtime_error("unexpected viewer argument");
        }
        if(command=="view-scene") {
            if(!options.resource) throw std::runtime_error("view-scene requires a BWD resource");
            return mech2::run_scene_viewer(project,select(project,*options.resource),options);
        }
        return mech2::run_viewer(project,options);
#else
        throw std::runtime_error("viewer not built; configure with SDL2 available");
#endif
    }
    if (command == "play") {
#ifdef MECH2_HAS_VIEWER
        if (argc < 5) throw std::runtime_error("play requires <MW2.PRJ> <world.BWD> <chassis.MEK> [--screenshot output.bmp] [--ticks N] [--fire] [--jumpjets] [--command NAME] [--key CODE] [--debug]");
        const std::string world_query = argv[3];
        const std::string mek_query = argv[4];
        const auto& world_entry = select(project, world_query);
        const mech2::Entry* player_mek = &select(project, mek_query);
        const auto& mek_entry = *player_mek;
        // External (-2) BWD references read loose files from the game directory: the disc
        // ships USERSTAR.BWD and EN00..07STAR.BWD there. FUN_10001d73 (MW2SHELL.DLL) then
        // rewrites userstar.bwd for the chosen mech before the mission; without the front
        // end it holds only the player.
        {
            std::error_code error;
            const auto directory = std::filesystem::path(argv[2]).parent_path();
            for (const auto& file : std::filesystem::directory_iterator(directory.empty() ? "." : directory, error)) {
                auto extension = file.path().extension().string();
                for (auto& c : extension) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (extension != ".BWD" || !file.is_regular_file()) continue;
                std::ifstream in(file.path(), std::ios::binary);
                project.add_loose_document(file.path().filename().string(),
                    std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
            }
        }
        // The shell's instmap1.bwd (FUN_10001f1f, a Trial's camouflage) sits with mw2prm.cfg.
        if (shell_params) {
            std::ifstream instmap(shell_params_directory / "instmap1.bwd", std::ios::binary);
            if (instmap) project.add_loose_document("instmap1.bwd",
                std::vector<std::uint8_t>((std::istreambuf_iterator<char>(instmap)), std::istreambuf_iterator<char>()));
        }
        // FUN_10001d73: the enemy lance goes to en01..05star.bwd at skill rows DAT_1007618c
        // - 2 (8 - 2) down, one row lower per star. MW2DIF.CFG +5 moves the start: easy
        // (0) +1, hard (2) -1.
        std::int32_t enemy_skill = 8 - 2;
        if (shell_params) { // The shell sets DAT_1007618c from the briefing's enemy SDSC (FUN_10019737).
            const auto world = world_query.substr(0, world_query.find('.'));
            if (const auto briefing = mech2::load_shell_briefing(project, world); briefing && briefing->enemy_skill >= 0)
                enemy_skill = briefing->enemy_skill - 2;
        }
        {
            std::ifstream dif(std::filesystem::path(argv[2]).parent_path() / "MW2DIF.CFG", std::ios::binary);
            std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(dif)), {});
            if (bytes.size() >= 0x17) enemy_skill += bytes[5] == 0 ? 1 : bytes[5] == 2 ? -1 : 0;
        }
        const auto write_enemy_stars = [&](const std::vector<mech2::ShellStarPilot>& enemies) {
            for (int star = 1; star <= 5; ++star) {
                char name[16];
                std::snprintf(name, sizeof name, "en%02dstar.bwd", star);
                project.add_loose_document(name, mech2::native_shell_star(project, enemies, star, enemy_skill - (star - 1)));
            }
        };
        if (shell_params) {
            // The shell's two stars: members below each +0x0c count with a chassis >= 0.
            const auto members = [](const mech2::ShellStarRecord& star) {
                std::vector<mech2::ShellStarPilot> out;
                for (std::int32_t i = 0; i < std::min<std::int32_t>(star.count, 3); ++i) {
                    const auto& m = star.members[static_cast<std::size_t>(i)];
                    if (m.chassis < 0) continue;
                    out.push_back({std::string(m.mek.data(), strnlen(m.mek.data(), m.mek.size())),
                                   std::string(m.pilot.data(), strnlen(m.pilot.data(), m.pilot.size()))});
                }
                return out;
            };
            project.add_loose_document("userstar.bwd", mech2::native_shell_star(project, members(shell_params->stars[0]), 0, 0));
            const auto enemies = members(shell_params->stars[1]);
            if (!enemies.empty()) write_enemy_stars(enemies);
        }
        // --keep-userstar: the game directory's USERSTAR.BWD stands, as when MECH2.EXE is
        // launched with a mission on its command line and no shell has rewritten it.
        bool keep_userstar = false;
        for (int i = 5; i < argc; ++i) keep_userstar = keep_userstar || std::string_view(argv[i]) == "--keep-userstar";
        if (!shell_params && !keep_userstar)
            project.add_loose_document("userstar.bwd", mech2::native_shell_star(project,
                {{mek_entry.name, "Player"}}, 0, 0));
        // SimMain loads the player from the mission's first non-AI GPS record as FUN_1003bb70
        // loads every mover: the MEK by its id at +0, the model (and its MGDF physics) by the
        // BWD id at +2; the names at +0x1c/+0x25 are not used for numbered records. A campaign
        // or trial mission includes userstar.bwd, so that record is the shell's choice; a
        // training course carries its own star instead (TNJ1SCN1 includes TNW1USS1.BWD: the
        // 20-ton Firemoth trainer frm00trn, walk 10). The original's player there runs at 16.48
        // units a tick, which is walk 10; the hand-over used to load the shell's mech (a walk-5
        // Timber Wolf at half that speed). The disc's own USERSTAR.BWD pairs MEK 76 (TBR00STD)
        // with the NOVA model: the original flies a Nova with the Timber Wolf's loadout (probe:
        // its weapon records, and the Nova's 675 clearance). A user variant (-2) is the shell's
        // own choice already.
        const mech2::Entry* player_model = nullptr;
        if (shell_params || keep_userstar) {
            const char* who = shell_params ? "sim-main" : "play";
            try {
                std::optional<std::pair<std::int16_t, std::int16_t>> gps;
                mech2::walk_bwd(project, world_entry, {}, [&](const mech2::BwdSource&, const mech2::Chunk& chunk, std::size_t) {
                    if (gps || chunk.tag != "GPS" || chunk.payload.size() < 8 || chunk.payload[6] != 0) return;
                    gps = std::pair{static_cast<std::int16_t>(chunk.payload[0] | chunk.payload[1] << 8),
                                    static_cast<std::int16_t>(chunk.payload[2] | chunk.payload[3] << 8)};
                });
                if (gps && gps->first >= 0)
                    for (const auto& entry : project.entries())
                        if (entry.category == "MEK" && entry.id == static_cast<std::uint16_t>(gps->first)) {
                            if (&entry != player_mek)
                                std::cout << who << ": the mission's player record names " << entry.filename << '\n';
                            player_mek = &entry;
                            break;
                        }
                if (gps && gps->first >= 0 && gps->second >= 0)
                    for (const auto& entry : project.entries())
                        if (entry.category == "BWD" && entry.id == static_cast<std::uint16_t>(gps->second)) {
                            player_model = &entry;
                            break;
                        }
            } catch (const std::exception& error) {
                std::cerr << who << ": player record not read (" << error.what() << "); keeping the named mech\n";
            }
            std::cout << who << ": player " << player_mek->filename << '\n';
            if (player_model) std::cout << who << ": player model " << player_model->filename << '\n';
        }
        // --enemy-star: the enemy lance chosen in the shell.
        for (int i = 5; i + 1 < argc; ++i) {
            if (std::string_view(argv[i]) != "--enemy-star") continue;
            std::vector<mech2::ShellStarPilot> enemies;
            std::string list = argv[i + 1];
            for (std::size_t start = 0; start <= list.size();) {
                const auto comma = list.find(',', start);
                const auto name = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (!name.empty()) enemies.push_back({name, "Enemy" + std::to_string(enemies.size() + 1)});
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            write_enemy_stars(enemies);
        }
        mech2::ViewerOptions options;
        options.player_model = player_model;
        options.show_hud = true;
        // FUN_100023b0 only matches 320x200, 640x480 and 1024x768; other sizes keep
        // resolution index 0. Default to the native 640x480 mode.
        options.width = 640;
        options.height = 480;
        options.game_directory = std::filesystem::path(argv[2]).parent_path();
        int ticks = 60;
        bool fire = true;
        bool modern_display = false, native_display = false;
        std::optional<mech2::ControlScheme> control_scheme;
        std::optional<std::filesystem::path> controls_file;
        std::optional<float> mouse_sensitivity;
        for (int i = 5; i < argc; ++i) {
            const std::string_view opt = argv[i];
            if (opt == "--screenshot") {
                if (++i == argc) throw std::runtime_error("missing screenshot path");
                options.screenshot = argv[i];
            } else if (opt == "--ticks") {
                if (++i == argc) throw std::runtime_error("missing tick count");
                ticks = static_cast<int>(number(argv[i]));
            } else if (opt == "--fire") {
                fire = true;
            } else if (opt == "--keep-userstar") {
                // Handled above, before the loose documents were written.
            } else if (opt == "--jumpjets") {
                options.jumpjets = true;
            } else if (opt == "--input-script" || opt == "--shot-dir") {
                if (++i == argc) throw std::runtime_error("missing path");
                (opt == "--input-script" ? options.input_script : options.shot_dir) = argv[i];
            } else if (opt == "--shot-interval") {
                if (++i == argc) throw std::runtime_error("missing interval");
                options.shot_interval = std::stof(argv[i]);
            } else if (opt == "--step") {
                if (++i == argc) throw std::runtime_error("missing step");
                options.step_seconds = std::stof(argv[i]);
                if (!(options.step_seconds > 0.0f && options.step_seconds <= 0.5f))
                    throw std::runtime_error("--step must be in (0, 0.5] seconds");
            } else if (opt == "--run-seconds") {
                if (++i == argc) throw std::runtime_error("missing run time");
                options.run_seconds = std::stod(argv[i]);
                if (!(*options.run_seconds > 0.0)) throw std::runtime_error("--run-seconds must be positive");
            } else if (opt == "--renderer") {
                if (++i == argc) throw std::runtime_error("missing renderer");
                options.renderer = argv[i];
                if (options.renderer != "auto" && options.renderer != "software" && options.renderer != "replay" &&
                    options.renderer != "vulkan")
                    throw std::runtime_error("--renderer must be auto, software, replay or vulkan");
            } else if (opt == "--frame-stall-ms") {
                if (++i == argc) throw std::runtime_error("missing stall time");
                options.frame_stall_ms = static_cast<int>(number(argv[i]));
            } else if (opt == "--launch-picture" || opt == "--launch-animation") {
                if (++i == argc) throw std::runtime_error("missing loading screen name");
                (opt == "--launch-picture" ? options.launch_picture : options.launch_animation) = argv[i];
            } else if (opt == "--launch-screenshot") {
                if (++i == argc) throw std::runtime_error("missing loading screenshot path");
                options.launch_screenshot = argv[i];
            } else if (opt == "--player-formation" || opt == "--other-formation") {
                if (++i == argc) throw std::runtime_error("missing formation name");
                (opt == "--player-formation" ? options.player_formation : options.other_formation) = argv[i];
            } else if (opt == "--ai-pilot") {
                options.ai_pilot = true;
            } else if (opt == "--enemy-star") {
                if (++i == argc) throw std::runtime_error("missing enemy MEK list");
            } else if (opt == "--command") {
                if (++i == argc) throw std::runtime_error("missing command name");
                const auto command = mech2::string_to_command(argv[i]);
                if (command == mech2::CommandId::Unknown) throw std::runtime_error("unknown command: " + std::string(argv[i]));
                options.commands.push_back(command);
            } else if (opt == "--night-vision") {
                options.night_vision = true;
            } else if (opt == "--network-loopback") {
                options.network_loopback = true;
            } else if (opt == "--type") {
                if (++i == argc) throw std::runtime_error("missing typed text");
                options.typed = argv[i];
            } else if (opt == "--send") {
                options.send = true;
            } else if (opt == "--key") {
                if (++i == argc) throw std::runtime_error("missing key code");
                options.keys.push_back(static_cast<std::int32_t>(number(argv[i])));
            } else if (opt == "--debug") {
                options.debug = true;
            } else if (opt == "--input-map") {
                if (++i == argc) throw std::runtime_error("missing INPUT.MAP path");
                options.input_map = argv[i];
            } else if (opt == "--mission-stats") {
                if (++i == argc) throw std::runtime_error("missing MW2CAR.CFG path");
                options.mission_stats = argv[i];
            } else if (opt == "--mission-results") {
                if (++i == argc) throw std::runtime_error("missing mw2msn.cfg path");
                options.mission_results = argv[i];
            } else if (opt == "--audio-wav") {
                if (++i == argc) throw std::runtime_error("missing WAV path");
                options.audio_wav = argv[i];
            } else if (opt == "--hold") {
                if (++i == argc) throw std::runtime_error("missing keyboard control name");
                options.held.emplace_back(argv[i]);
            } else if (opt == "--resolution") {
                if (++i == argc) throw std::runtime_error("missing resolution");
                const auto size = mech2::parse_display_resolution(argv[i]);
                if (!size) throw std::runtime_error("--resolution must be WIDTHxHEIGHT (320x200 to 7680x4320)");
                options.width = size->first;
                options.height = size->second;
                options.fixed_size = true;
                modern_display = true;
            } else if (opt == "--fullscreen" || opt == "--windowed") {
                options.fullscreen = opt == "--fullscreen";
            } else if (opt == "--native-display") {
                native_display = true;
            } else if (opt == "--controls") {
                if (++i == argc) throw std::runtime_error("missing control scheme");
                const std::string_view scheme = argv[i];
                if (scheme != "modern" && scheme != "classic") throw std::runtime_error("--controls must be modern or classic");
                control_scheme = scheme == "modern" ? mech2::ControlScheme::Modern : mech2::ControlScheme::Classic;
            } else if (opt == "--controls-file") {
                if (++i == argc) throw std::runtime_error("missing MECH2CTL.CFG path");
                controls_file = argv[i];
            } else if (opt == "--mouse-sensitivity") {
                if (++i == argc) throw std::runtime_error("missing mouse sensitivity");
                mouse_sensitivity = std::stof(argv[i]);
                if (!(*mouse_sensitivity > 0.0f && *mouse_sensitivity <= 100.0f))
                    throw std::runtime_error("--mouse-sensitivity must be above 0 and at most 100");
            } else {
                throw std::runtime_error("unknown play option: " + std::string(opt));
            }
        }
        // Modern displays for the interactive window and any chosen resolution; --native-display
        // keeps the original's mapping (the 4:3 view stretched over the frame, the HUD's assets by
        // the frame size).
        options.modern_display = (modern_display || !options.screenshot) && !native_display;
        // The controls (a port extension): MECH2CTL.CFG from --controls-file, or for SimMain's
        // hand-over the shell's beside mw2prm.cfg (modern when it has none). A bare play run and
        // any headless run keep the original's controls unless --controls says otherwise.
        if (controls_file) options.controls = mech2::load_control_settings(*controls_file);
        else if (shell_params) options.controls = mech2::load_control_settings(shell_params_directory / mech2::kControlSettingsFile);
        if (control_scheme) options.controls.scheme = *control_scheme;
        else if (options.screenshot || (!controls_file && !shell_params)) options.controls.scheme = mech2::ControlScheme::Classic;
        if (mouse_sensitivity) options.controls.mouse_sensitivity = *mouse_sensitivity;
        if (shell_params) options.settings_directory = shell_params_directory;
        options.controls_for_run = controls_file || control_scheme || mouse_sensitivity;
        // SimMain reads mw2snd.cfg and mw2dif.cfg from the current directory; the port's shell
        // writes them beside mw2prm.cfg, so that directory comes first, then the game's.
        const auto read_config = [&](std::string_view wanted, std::vector<std::uint8_t>& target) {
            for (const auto& folder : {shell_params ? shell_params_directory : std::filesystem::path(),
                                       *options.game_directory}) {
                if (folder.empty()) continue;
                std::error_code error;
                for (const auto& file : std::filesystem::directory_iterator(folder, error)) {
                    auto name = file.path().filename().string();
                    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (name != wanted || !target.empty()) continue;
                    std::ifstream in(file.path(), std::ios::binary);
                    target.assign(std::istreambuf_iterator<char>(in), {});
                }
            }
        };
        read_config("mw2snd.cfg", options.sound_config);
        read_config("mw2dif.cfg", options.difficulty_config);
        // SimMain writes mw2snd.cfg back as it exits (FUN_10030ce0). The port writes it beside
        // mw2prm.cfg, under the name the shell reads, and never into the game directory.
        std::error_code same_error;
        if (shell_params && !std::filesystem::equivalent(shell_params_directory, *options.game_directory, same_error)) {
            std::filesystem::path out = shell_params_directory / "MW2SND.CFG";
            std::error_code error;
            for (const auto& file : std::filesystem::directory_iterator(shell_params_directory, error)) {
                auto name = file.path().filename().string();
                for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (name == "mw2snd.cfg") out = file.path();
            }
            options.sound_config_out = out;
            options.graphics_registry = shell_params_directory / "MW2.REG";
            options.image_dump_dir = shell_params_directory; // The original's is its own directory.
        }
        // The shell's Cockpit Controls writes input.map beside mw2prm.cfg (FUN_1000d3a0).
        if (shell_params && !options.input_map) {
            std::error_code error;
            for (const auto& file : std::filesystem::directory_iterator(shell_params_directory, error)) {
                auto name = file.path().filename().string();
                for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (name == "input.map") options.input_map = file.path();
            }
        }
        return mech2::run_playable_sim(project, world_entry, *player_mek, options, ticks, fire);
#else
        throw std::runtime_error("viewer not built; configure with SDL2 available");
#endif
    }
    if (command == "sim") {
        if (argc < 5) throw std::runtime_error("sim requires <MW2.PRJ> <world.BWD> <chassis.MEK> [--ticks N] [--fire] [--jumpjets] [--hud-ppm output.ppm]");
        const std::string bwd_name = argv[3];
        const std::string mek_name = argv[4];
        int ticks = 100;
        bool fire = false;
        bool jumpjets = false;
        std::optional<std::filesystem::path> hud_ppm;
        for (int i = 5; i < argc; ++i) {
            const std::string_view opt = argv[i];
            if (opt == "--ticks") {
                if (++i == argc) throw std::runtime_error("missing tick count");
                ticks = static_cast<int>(number(argv[i]));
            } else if (opt == "--fire") {
                fire = true;
            } else if (opt == "--jumpjets") {
                jumpjets = true;
            } else if (opt == "--hud-ppm") {
                if (++i == argc) throw std::runtime_error("missing hud-ppm output path");
                hud_ppm = argv[i];
            } else {
                throw std::runtime_error("unknown option: " + std::string(opt));
            }
        }
        run_sim(project, bwd_name, mek_name, ticks, fire, jumpjets, hud_ppm);
        return 0;
    }
    if (argc >= 4) {
        const std::string resource_query=argv[3];
        const auto& entry=select(project,resource_query);
        if(command=="trace-bwd" || command=="textures-recursive") {
            mech2::BwdWalkOptions options;
            bool summary=false,has_tick=false;
            std::uint32_t tick=0;
            for(int i=4;i<argc;++i) {
                const std::string_view option=argv[i];
                if(option=="--loose-dir") {
                    if(++i==argc) throw std::runtime_error("missing loose directory");
                    options.loose_directory=argv[i];
                } else if(option=="--prefer-loose") options.prefer_loose_files=true;
                else if(option=="--summary" && command=="trace-bwd") summary=true;
                else if(option=="--tick" && command=="textures-recursive") {
                    if(++i==argc) throw std::runtime_error("missing tick number");
                    tick=number(argv[i]);has_tick=true;
                } else throw std::runtime_error("unknown loader option: "+std::string(option));
            }
            if(command=="textures-recursive") {
                auto table=mech2::load_texture_table_recursive(project,entry,options);
                if(has_tick) table.advance(tick);
                texture_table_info(project,table);
            } else {
                std::map<std::string,std::size_t> tags;
                if(!summary) std::cout << "Depth\tSource\tOffset\tTag\tPayload bytes\n";
                const auto result=mech2::walk_bwd(project,entry,options,
                    [&](const mech2::BwdSource& source,const mech2::Chunk& chunk,std::size_t depth) {
                        ++tags[chunk.tag];
                        if(!summary) std::cout << depth << '\t'
                            << (source.archive_entry?source.archive_entry->filename:source.loose_path.filename().string())
                            << '\t' << chunk.offset << '\t' << chunk.tag << '\t' << chunk.payload.size() << '\n';
                    });
                std::cout << result.documents << " document visits (" << result.archive_documents << " archive, "
                          << result.loose_documents << " loose); " << result.chunks << " chunks; depth " << result.max_depth << '\n';
                for(const auto& [tag,count]:tags) std::cout << tag << '\t' << count << '\n';
            }
            return 0;
        }
        if(command=="scene") {
            const auto representation=numeric_option(argc,argv,4,"--representation");
            mech2::Scene sc;
            try { sc=mech2::load_scene(project,entry,representation); }
            catch(...) { sc=mech2::load_world_scene(project,entry,representation); }
            scene_info(sc,representation);
            return 0;
        }
        if(command=="scene-obj" && argc>=5) {
            const auto representation=numeric_option(argc,argv,5,"--representation");
            mech2::Scene sc;
            try { sc=mech2::load_scene(project,entry,representation); }
            catch(...) { sc=mech2::load_world_scene(project,entry,representation); }
            export_scene_obj(sc,argv[4]);
            return 0;
        }
        if(command=="textures") {
            const auto tick=numeric_option(argc,argv,4,"--tick");
            auto table=mech2::load_texture_table(project,entry);
            if(argc>4) table.advance(tick);
            texture_table_info(project,table);
            return 0;
        }
        if (command == "inspect" && argc == 4) {
            record(entry);
            if (entry.category == "BWD") {
                for (const auto& c : mech2::parse_bwd(project.data(entry)))
                    std::cout << "chunk\t" << c.offset << '\t' << c.tag << '\t' << c.payload.size() << '\n';
            } else if (entry.category == "POLY") {
                for (const auto& m : mech2::parse_wtb(project.data(entry)))
                    std::cout << "mesh\t" << m.name << '\t' << m.vertices.size() << " vertices\t" << m.faces.size() << " faces\tflags=" << m.flags << '\n';
            }
            return 0;
        }
        if (argc == 5 && command == "extract") {
            const auto data=project.data(entry);
            auto out=output_file(argv[4]);
            out.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
            out.close();
            return 0;
        }
        if (argc == 5 && command == "obj") { export_obj(project,entry,argv[4]); return 0; }
        if (argc == 5 && command == "texture") { export_texture(project,entry,argv[4]); return 0; }
        if (argc == 5 && command == "palette") { export_palette(project,entry,argv[4]); return 0; }
        if (argc == 5 && command == "mipmap") { export_mipmap(project,entry,argv[4]); return 0; }
    }
    throw std::runtime_error("unknown command or incorrect arguments; see --help");
}

} // namespace

// The program proper; src/entry.cpp holds main().
int mech2_main(int argc, char** argv) try {
    return run(argc, argv);
} catch (const std::exception& error) {
    std::cerr << "mech2: " << error.what() << '\n';
#ifdef MECH2_HAS_VIEWER
    if (gui_start) mech2::error_dialog(error.what());
#endif
    return 1;
}

// The windowed program (Windows' mech2w.exe, the macOS bundle): with no arguments it is
// `mech2 run`, its output kept in the per-user folder's mech2.log.
int mech2_gui_main(int argc, char** argv) {
    // Finder passed -psn_<serial> to a bundle before macOS 10.9.
    const bool bare = argc < 2 || (argc == 2 && std::string_view(argv[1]).starts_with("-psn_"));
    if (!bare) return mech2_main(argc, argv);
    gui_start = true;
    if (const auto data = mech2::user_data_directory(); !data.empty()) {
        std::error_code error;
        std::filesystem::create_directories(data, error);
        // Both streams append to one file, emptied first, so neither writes over the other.
        const auto log = (data / "mech2.log").string();
        std::ofstream(log, std::ios::trunc).close();
        // Line by line, so the log is whole after a crash; Windows has no line buffering
        // (it reads _IOLBF as full buffering), so there each write goes straight out.
#ifdef _WIN32
        if (std::freopen(log.c_str(), "a", stdout)) std::setvbuf(stdout, nullptr, _IONBF, 0);
#else
        if (std::freopen(log.c_str(), "a", stdout)) std::setvbuf(stdout, nullptr, _IOLBF, 1024);
#endif
        if (std::freopen(log.c_str(), "a", stderr)) std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
    std::string program = argc > 0 ? argv[0] : "mech2", command = "run";
    char* arguments[] = {program.data(), command.data(), nullptr};
    return mech2_main(2, arguments);
}
