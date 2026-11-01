#pragma once

#include "mech2/assets.hpp"
#include "mech2/display_settings.hpp"
#include "mech2/modern_controls.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/mpack.hpp"
#include "mech2/shell_career.hpp"
#include "mech2/shell_controls.hpp"
#include "mech2/shell_mechlab.hpp"
#include "mech2/shell_params.hpp"
#include "mech2/shell_music.hpp"
#include "mech2/shell_sound.hpp"
#include "mech2/smacker.hpp"
#include "mech2/winfont.hpp"

#include <deque>
#include <filesystem>
#include <memory>

#include "mech2/core.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// A 640 x 480 8-bit screen as MW2SHELL composes it, with the palette it shows.
// A shell tick: one pass of ShellMain's PeekMessage loop (mouse, the screen's 0x404, the
// present). Nothing paces that loop: the shell's display driver 5 presents with a GDI
// BitBlt (FUN_1002a033 / FUN_1002a0b1), with no flip or vsync wait and no Sleep, so the
// original ticks as fast as the machine runs. The type-out and the training idle countdown
// count ticks; the port fixes a tick at 1 ms, an estimate (Smacker and shape clips keep their
// own rates).
inline constexpr double kShellTickMs = 1.0;

struct ShellCanvas {
    static constexpr int kWidth = 640, kHeight = 480;
    std::vector<std::uint8_t> pixels = std::vector<std::uint8_t>(kWidth * kHeight, 0);
    Palette palette{};
    [[nodiscard]] std::vector<std::uint8_t> rgb() const;
};

// FUN_10019156 / VFX_string_draw: a leading '~' centres the text on x (x - width / 2);
// y is the top. Width sums VFX_character_width (FUN_1001753e). Glyph pixels go through
// `remap`; a result of 255 is transparent.
void draw_shell_text(ShellCanvas& canvas, const VfxFont& font, int x, int y, const std::string& text,
    const std::array<std::uint8_t, 256>& remap);
[[nodiscard]] int shell_text_width(const VfxFont& font, const std::string& text);

// A hotspot record (0x1c bytes): an inclusive rectangle (FUN_100046d1) and a label. A
// '<' label is drawn when the screen is built (FUN_10003b60); any other label only while
// the mouse is inside (FUN_100044b6).
struct ShellHotspot {
    int x1{}, y1{}, x2{}, y2{};
    int label_x{}, label_y{};
    std::string label;
};

// FUN_10003b60's remap: 0 transparent, 1 -> palette 6, others unchanged.
[[nodiscard]] std::array<std::uint8_t, 256> shell_hotspot_remap() noexcept;
// FUN_10003f0a: the last hotspot containing the point, or -1.
[[nodiscard]] int shell_hotspot_at(const std::vector<ShellHotspot>& hotspots, int x, int y) noexcept;

// What a screen asks of ShellMain: post `message` with the mode word set.
struct ShellAction {
    std::uint32_t message{};
    std::int32_t mode{-1};
};

// The main menu (FUN_10005190 / FUN_100052a5): DATABASE.MW2 ID 1, hotspots from
// 0x10077eb8 (three of its four records), font ID 0x1c (DAT_10087a20).
class ShellMainMenu {
public:
    explicit ShellMainMenu(const MPackDatabase& database);
    [[nodiscard]] const std::vector<ShellHotspot>& hotspots() const noexcept { return hotspots_; }
    // The screen with the hovered hotspot's label.
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    // A click at the point: Trials 0x40d mode 2, Wolf hall 0x415 mode 0, Jade Falcon hall
    // 0x415 mode 1.
    [[nodiscard]] std::optional<ShellAction> click(int mouse_x, int mouse_y) const;

private:
    PcxImage background_;
    VfxFont font_;
    std::vector<ShellHotspot> hotspots_;
};

// The clan registry (0x412, FUN_10017eb7 / FUN_10018197): ten pilot rows of the clan's
// MW2REG.CFG slots (Wolf 0..9, Jade Falcon 10..19), NEW ALLEGIANCE, ACCEPT, DELETE
// MECHWARRIOR, LAUNCH OLD MISSION and PILOT INFO. Background ID 0x11 (Wolf) or 0x18
// (Jade Falcon), hotspots 0x10076550 / 0x10077290, names in font ID 0x1b at
// (42, 0x5c + row * 0x23) (FUN_10017a10).
class ShellRegistry {
public:
    ShellRegistry(const MPackDatabase& database, std::int32_t mode, std::vector<PilotRecord>& pilots);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    struct Result {
        std::optional<std::uint32_t> message; // Posted with wParam 0x412 as the screen closes.
        bool enter_hall{};                    // The flag (DAT_1005f770) becomes 1.
    };
    // A click (a second click on the selected row counts as FUN_10001170's double click).
    Result click(int x, int y, bool double_click = false);
    // LAUNCH OLD MISSION's choice: the campaign world (0x10078bc0[mode][row].world).
    [[nodiscard]] const std::string& chosen_mission() const noexcept { return chosen_; }
    // Name entry (FUN_10016ea1): printable characters, Backspace, Enter to finish.
    void type(char c);
    void backspace();
    // Ends name entry; true when it made a pilot (FUN_10018197 sets DAT_10087c4c).
    bool finish_entry(std::uint32_t random);
    [[nodiscard]] bool editing() const noexcept { return editing_ >= 0; }
    // "Terminate MechWarrior? Yes/No" (FUN_10002c19: 0 is Yes).
    [[nodiscard]] bool confirming() const noexcept { return confirming_; }
    void answer(bool yes);
    [[nodiscard]] PilotRecord* current() noexcept { return current_; }
    [[nodiscard]] bool enabled(int hotspot) const noexcept { return enabled_[static_cast<std::size_t>(hotspot)]; }

private:
    void select(PilotRecord* pilot);
    void enable_for_current();
    // FUN_1000fe1d's layout of the info (DAT_10086dd0) or mission list (DAT_10086f50).
    struct PanelItem { int x{}, y{}, w{}, h{}; std::string text; const VfxFont* font{}; int mission{-1}; };
    [[nodiscard]] std::vector<PanelItem> panel() const;
    std::vector<PilotRecord>& pilots_;
    std::int32_t mode_{};
    std::size_t first_{};
    VfxFont list_font_;
    bool mission_list_{};   // DAT_10087298
    std::string chosen_;
    PcxImage background_;
    VfxFont label_font_, name_font_;
    std::vector<ShellHotspot> hotspots_;
    std::array<bool, 15> enabled_{};
    PilotRecord* current_{};
    int editing_{-1};
    std::string entry_;
    bool confirming_{};
};

// One of the shell's 32 Smacker slots (0x10079a90, stride 0x4c; FUN_10009178 opens,
// FUN_1000832b advances and draws). Flags: 0x1 stopped, 0x2 decode into the screen,
// 0x4 hold the last frame, 0x8 loop to frame 1 (with neither, the slot closes when it
// ends), 0x20 hidden, 0x80 anchor x at the centre and y at the bottom. Frames follow the
// file's rate (SmackWait). The port draws a slot's indices over the screen.
class ShellSlot {
public:
    // A Smacker file, or a VFX shape table ("1.10") whose shapes are the frames.
    ShellSlot(const std::filesystem::path& file, int x, int y, std::uint32_t flags, std::uint32_t rate = 0);
    void advance(double ms);
    void set_flags(std::uint32_t mask, std::uint32_t value) noexcept;  // FUN_100089d0
    void show() noexcept;                                              // FUN_10008a37: clears 0x20
    [[nodiscard]] std::uint32_t flags() const noexcept { return flags_; }
    // A flag-2 slot that played out: its last frame stays painted into the background.
    [[nodiscard]] bool baked() const noexcept { return baked_; }
    // FUN_100093b0: a shape slot's frame (out of range: 0). FUN_10008c9a: a new position,
    // anchored like the opening one.
    void set_frame(std::uint32_t frame) noexcept;
    void move(int x, int y) noexcept;
    void draw(ShellCanvas& canvas) const;
    [[nodiscard]] bool active() const noexcept { return active_ && !baked_; } // Still open (FUN_10008821).
    [[nodiscard]] bool playing() const noexcept;                     // FUN_10008821: open, not stopped.
    // DAT_10087a04, the digital driver Smacker plays through: slots opened while it is set
    // and whose track 0 has sound play that sound (FUN_10008d53). Null: silent slots.
    static void sound_driver(ShellSound* sound) noexcept;
    [[nodiscard]] static ShellSound* sound_driver() noexcept;
    [[nodiscard]] bool has_sound() const noexcept { return stream_ != nullptr; } // Flag 0x2000
private:
    void queue_audio();
    std::unique_ptr<SmackerVideo> video_;
    std::shared_ptr<ShellStream> stream_;
    SmackerFrame frame_;
    VfxShapeTable shapes_;
    double shape_ms_{100};
    bool baked_{};
    int width_{}, height_{};
    int x_{}, y_{};
    std::uint32_t flags_{};
    std::uint32_t shown_{};
    double clock_{};
    bool active_{true};
};

// The clan hall (0x407 with the flag set, FUN_10004730 / FUN_10004aca). Background ID
// 0xb (Wolf) or 0x12 (Jade Falcon) from 0x10078c98, the first four hotspots of
// 0x10076438 / 0x10077178 (hover labels), and the animated slots.
class ShellHall {
public:
    ShellHall(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
        std::uint32_t arrived_from);
    // Advances the slots; returns a message to post (with wParam 0x407) when one is due.
    std::optional<std::uint32_t> advance(double ms);
    // A click: the message to post at once, if any (0x412 is reached through the
    // registration video, which the caller plays).
    std::optional<std::uint32_t> click(int x, int y, std::int32_t campaign_position);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    // FUN_10004aca's FUN_10008821(2) and (3): both door slots done.
    [[nodiscard]] bool doors_done() const noexcept;

private:
    std::unique_ptr<ShellSlot> open(const std::string& name, int x, int y, std::uint32_t flags) const;
    std::filesystem::path directory_;
    std::int32_t mode_{};
    PcxImage background_;
    VfxFont font_;
    std::vector<ShellHotspot> hotspots_;
    std::array<std::unique_ptr<ShellSlot>, 5> slots_;
    int pending_{-1};             // DAT_100792d4: a slot whose end is awaited, or 2/3 for a door.
    std::uint32_t after_{0x404};  // DAT_100792d8: the message once it ends.
};

// The campaign ready room (0x411 in modes 0/1, FUN_1001acd2 / FUN_1001af4d). Background
// ID 0xe (Wolf) or 0x15 (Jade Falcon) from 0x10078d58, the hotspots of 0x10076980 /
// 0x100776c0 (four, or all twenty for a pilot named FREEBIRTHTOAD), the grid clip held on
// its last frame, and the briefing clip before 0x406.
class ShellReadyRoom {
public:
    ShellReadyRoom(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
        std::uint32_t arrived_from, bool all_missions, std::int32_t mech_chassis);
    struct Result {
        std::optional<std::uint32_t> message;   // Posted with wParam 0x411.
        std::optional<std::int32_t> mission;    // A FREEBIRTHTOAD jump: the new campaign position.
        bool table_clip{};                      // MECH LAB's table clip started (with sample 0x64)
        std::string notice;                     // FUN_10002c19's text, when one is shown.
    };
    Result advance(double ms);
    Result click(int x, int y, bool ranked);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;

private:
    std::unique_ptr<ShellSlot> open(const std::string& name, int x, int y, std::uint32_t flags) const;
    std::filesystem::path directory_;
    std::int32_t mode_{};
    std::int32_t chassis_{};
    PcxImage background_;
    VfxFont font_;
    std::vector<ShellHotspot> hotspots_;
    std::array<std::unique_ptr<ShellSlot>, 2> slots_;   // 0: the grid or a clip; 1: slot 0x10.
public:
    // FUN_10008821(0x10): the Jade Falcon door still moving.
    [[nodiscard]] bool door_active() const noexcept { return slots_[1] && slots_[1]->active(); }
    [[nodiscard]] const ShellSlot* grid() const noexcept { return slots_[0].get(); } // Slot 0.
private:
    int pending_{-1};                // DAT_100878dc: 0 or 1 (slot 0x10) while a clip plays.
    std::uint32_t after_{0x404};     // DAT_100878e0
};

// Star configuration (0x413, FUN_100065da / FUN_10006be0) on the active star (DAT_10079760):
// formation (+0x00, six names at 0x100797f8), members in use (+0x0c, 1..slots), the
// members' 'Mech pictures (awosc/ajfsc/aiasc + chassis code, slots 10..12) at their
// formation places (0x10079408 Wolf and Trials / 0x10079528 Jade Falcon: {member, x, y,
// place}), and per place the pilot, chassis and tonnage at 0x10079828.. / 0x10079848...
class ShellStarConfig {
public:
    ShellStarConfig(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
        ShellStarRecord& star, std::string mission_title);
    struct Result {
        std::optional<std::uint32_t> message;  // 0x411 or 0x40f, posted with wParam 0x413
        bool starmate{};                       // DAT_10086694: the mech lab edits member star.field_04
        std::optional<ShellSoundCue> sound;    // A click's sample
    };
    // FUN_10006be0's click: hotspots, a pilot name (FUN_10005d7e) and a double click on a
    // 'Mech (FUN_10005bc0).
    Result click(int x, int y, bool double_click);
    // The per-tick slot flags (the hovered button shows its pressed frame while `pressed`).
    void advance(double ms, int mouse_x, int mouse_y, bool pressed);
    [[nodiscard]] bool editing() const noexcept { return editing_ >= 0; }
    // FUN_10016ea1 over a starmate's name: printable characters, '\b'; '\r' or '\x1b' ends.
    void type(char c);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    // FUN_100062ee's five lines: formation, mission, maximum 'Mechs, KDMT, total mass.
    [[nodiscard]] std::array<std::string, 5> header() const;
    [[nodiscard]] bool enabled(std::size_t hotspot) const noexcept { return hotspot < enabled_.size() && enabled_[hotspot]; }

private:
    struct Place { std::int32_t member{}, x{}, y{}, place{}; };
    [[nodiscard]] Place place(std::size_t position) const;
    void refresh();                           // FUN_10005f30 for the three positions
    std::filesystem::path directory_;
    std::int32_t mode_{};
    ShellStarRecord& star_;
    std::string mission_title_;
    PcxImage background_;
    VfxFont label_font_, text_font_, title_font_;
    std::vector<ShellHotspot> hotspots_;
    std::vector<bool> enabled_;
    std::array<std::unique_ptr<ShellSlot>, 13> slots_;
    std::array<std::int32_t, 3> member_tons_{};   // DAT_10056948
    int editing_{-1};                             // The member whose name is being typed
    std::string entry_;
};

// The mech lab (0x40f, FUN_10015614 / FUN_10015fb7). Browsing: the chassis (15, or in the
// Trials 15..18 by the player's name) and their 200 variant slots, the turntable shape
// (awomp/ajfmp/aiamp + code), and the view panel (0x10085a10). CUSTOMIZE opens the design
// panel (0x10085220) with its sub-panels (engine 0x10082478, heat sinks 0x10082798, jump
// jets 0x100829a0, internal structure 0x10082c08, armor 0x10083088, weapons and ammo
// 0x10083c18, equipment 0x10083878, criticals 0x10084670); SAVE writes mek\<prefix>NNusr.mek.
class ShellMechLab {
public:
    // `starmate` is DAT_1005bc08: arrived from star configuration's CHANGE MECH. `caller`
    // is the wParam that ACCEPT MECH returns to (DAT_100866a0).
    ShellMechLab(const MPackDatabase& database, const std::filesystem::path& directory,
        const std::filesystem::path& user_directory, const Project& project, std::int32_t mode, ShellStars& stars,
        bool starmate, std::uint32_t caller);
    struct Result {
        std::optional<std::uint32_t> message;  // Posted with wParam 0x40f
        std::string notice;                    // A FUN_10002c19 box
        std::vector<ShellSoundCue> sounds;     // Samples started, in order
        bool confirm_delete{};                 // The notice is DELETE's question
    };
    Result click(int x, int y, bool double_click = false);
    void advance(double ms, int mouse_x, int mouse_y, bool pressed);
    // The samples started outside a click (the chassis's, on entry).
    [[nodiscard]] std::vector<ShellSoundCue> take_sounds();
    // DELETE after Yes: mek\<variant>.mek goes, then the next variant (FUN_100152a5).
    void delete_variant();
    // FUN_100129a9's variant name entry (FUN_10016ea1, 28 characters under 130 pixels).
    [[nodiscard]] bool editing() const noexcept { return editing_; }
    void type(char c);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    [[nodiscard]] const MechLabMech& mech() const noexcept { return mech_; }
    [[nodiscard]] MechLabMech& mech() noexcept { return mech_; }
    [[nodiscard]] std::int32_t chassis() const noexcept { return chassis_; }
    [[nodiscard]] std::int32_t variant() const noexcept { return variant_; }
    [[nodiscard]] const std::string& variant_name() const noexcept { return variants_[static_cast<std::size_t>(variant_)]; }
    [[nodiscard]] bool enabled(std::size_t hotspot) const noexcept { return hotspot < enabled_.size() && enabled_[hotspot]; }
    [[nodiscard]] bool designing() const noexcept { return designing_; }
    enum class Panel { Engine, HeatSinks, JumpJets, Internal, Armor, Weapons, Equipment, Criticals };
    [[nodiscard]] Panel panel_shown() const noexcept { return sub_; }
    // The panels' text after FUN_1000fe1d's layout: the main panel, then the design's sub-panel.
    struct Text { int x{}, y{}, w{}, h{}; std::string text; std::uint8_t colour{}; bool title_font{}; bool clickable{}; };
    [[nodiscard]] std::vector<Text> panel() const;

private:
    struct Entry;
    [[nodiscard]] std::vector<Entry> main_entries() const;
    [[nodiscard]] std::vector<Entry> sub_entries() const;
    [[nodiscard]] std::vector<Text> layout(const std::vector<Entry>& entries) const;
    void open_panel(Panel panel);                 // FUN_10012859 and its variants
    void load();                                  // FUN_10014ffa
    void chassis_sound();                         // FUN_1001512d: the chassis's sample at volume 40
    std::vector<ShellSoundCue> sounds_;           // Started since the last click or take_sounds()
    void step_variant(int direction);             // FUN_100152a5 / FUN_10015390
    void leave_design();                          // FUN_10015fb7's SAVE / ABORT tail
    std::string save();                           // FUN_1001548c: a notice, or "" when saved
    const Project& project_;
    std::filesystem::path directory_, user_directory_;
    std::int32_t mode_{};
    ShellStars& stars_;
    bool starmate_{};
    std::uint32_t caller_{};
    PcxImage background_;
    VfxFont label_font_, text_font_, title_font_;
    std::vector<ShellHotspot> hotspots_;
    std::vector<bool> enabled_;
    std::array<std::unique_ptr<ShellSlot>, 17> slots_;
    std::int32_t chassis_count_{15};              // DAT_10086648
    std::int32_t chassis_{};                      // DAT_1008668c
    std::int32_t variant_{};                      // DAT_1005ea68
    std::array<std::string, 200> variants_;       // DAT_1005be38
    MechLabMech mech_;
    std::string callsign_;                        // DAT_1005ed70
    bool designing_{};
    Panel sub_{Panel::Engine};
    bool editing_{};
    std::string entry_;
    std::string pending_notice_;                  // A box a panel callback raised
};

// The Trials of Grievance setup (0x40d, and 0x411 in mode 2: FUN_10019d26 / FUN_1001a102).
// Ten instant-action worlds (0x100877b0: jackscn1 .. swisscn1); each loads its brf2 briefing
// (planet, three lines, and from the main menu both stars). Both stars pick their three
// chassis, formation and clan colours; LAUNCH writes instmap1.bwd and hands over.
class ShellTrials {
public:
    // `arrived_from` is the wParam: 0x40e starts at the first Trial and loads its stars.
    ShellTrials(const MPackDatabase& database, const std::filesystem::path& directory, const Project& project,
        ShellStars& stars, std::int32_t& trial, std::uint32_t arrived_from);
    struct Result {
        std::optional<std::uint32_t> message;  // Posted with wParam 0x40d
        std::array<std::int32_t, 2> clans{};   // LAUNCH: the camouflage picks (DAT_1005f038, DAT_1005f140)
    };
    Result click(int x, int y);
    void advance(double ms);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    [[nodiscard]] const std::string& mission() const noexcept { return mission_; }
    [[nodiscard]] const ShellBriefing& briefing() const noexcept { return briefing_; }
    [[nodiscard]] std::int32_t member_chassis(std::size_t star, std::size_t member) const noexcept {
        return chassis_[star][member];
    }
    [[nodiscard]] std::array<std::int32_t, 2> clans() const noexcept { return clans_; }
    [[nodiscard]] std::int32_t chassis_count() const noexcept { return chassis_count_; }

private:
    void load_trial(bool load_stars);             // FUN_10019737(world, load_stars, 1)
    void refresh_names();                         // FUN_10019a2b for the six members
    void cycle(std::size_t star, std::size_t member, int direction);
    std::filesystem::path directory_;
    const Project& project_;
    ShellStars& stars_;
    std::int32_t& trial_;                         // DAT_1005f148 (mw2prm.cfg +0x110)
    std::string mission_;
    ShellBriefing briefing_;
    PcxImage background_;
    VfxFont text_font_, label_font_;
    std::vector<ShellHotspot> hotspots_;
    std::array<std::unique_ptr<ShellSlot>, 17> slots_;
    std::array<std::array<std::int32_t, 3>, 2> chassis_{};  // DAT_10087830 / DAT_10087848
    std::array<std::int32_t, 2> clans_{0, 1};
    std::int32_t chassis_count_{15};              // DAT_10087860
    std::int32_t planet_{};                       // DAT_10087864
};

// Cadet training (0x414, FUN_100218d0 / FUN_10021a10). The intro clip (awotrnwn/ajftrnwn)
// plays first; then the six courses (NAV COMPUTER .. TRIAL: tnw1..6SCN1 / tnj1..6SCN1)
// become hotspots. A pick plays the door (awotrndr/ajftrndr) and launches; CLAN HALL leaves.
class ShellTraining {
public:
    ShellTraining(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode);
    struct Result {
        std::optional<std::uint32_t> message;  // 0x407, or 0x410 once the door has played (wParam 0x414)
        std::string mission;                   // The course picked
    };
    Result click(int x, int y);
    Result advance(double ms);
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    [[nodiscard]] bool courses_open() const noexcept { return courses_open_; }

private:
    std::filesystem::path directory_;
    std::int32_t mode_{};
    PcxImage background_;
    VfxFont font_;
    std::vector<ShellHotspot> hotspots_;
    std::array<std::unique_ptr<ShellSlot>, 17> slots_;
    bool courses_open_{};                         // DAT_10089440
    bool alternate_{};                            // DAT_10089438
    std::int32_t countdown_{-1};                  // DAT_1008943c, in ticks
    double tick_clock_{};
    bool door_{};                                 // DAT_10089444 != -1
    std::string mission_;
};

// The shell's typesetter (FUN_10003325 / FUN_100209e3 / FUN_1002040a) laying text into
// pages of a box, and the line renderer (FUN_10018c80). Escapes: \n line, \c centre the
// next line, \s page break, \t tab (stops every 36 px to 612, then 640), \a## a
// hyperlink, \g### go to column, \b### back up; other "\x" pass through. Lines are
// font height + 2 apart; a page ends when the next line would pass its bottom.
struct ShellTextLine {
    int x{}, y{};
    std::string text;      // With its \t, \a, \g and \b codes.
};
// A \a## link's rectangle (FUN_100209e3, page +0x30): `id` is the ## (the archive's link
// hotspot is id + 4).
struct ShellTextLink {
    int x1{}, y1{}, x2{}, y2{};
    int id{};
};
struct ShellTextPage {
    std::vector<ShellTextLine> lines;
    std::vector<ShellTextLink> links;
};
[[nodiscard]] std::vector<ShellTextPage> layout_shell_text(const VfxFont& font, const std::string& text, int x, int y,
    int width, int height);
// FUN_10018c80 for a whole line: draws through `remap`; \a switches to `link_remap` until
// the next space.
// `limit` counts FUN_10018c80 steps (a character or an escape each, the type-out's unit);
// returns the steps taken.
std::size_t draw_shell_line(ShellCanvas& canvas, const VfxFont& font, const ShellTextLine& line,
    const std::array<std::uint8_t, 256>& remap, const std::array<std::uint8_t, 256>& link_remap,
    std::size_t limit = static_cast<std::size_t>(-1));
// FUN_10021356's ticks for a whole page: each line's FUN_10018c80 steps and one to mark it done.
[[nodiscard]] std::size_t shell_page_ticks(const ShellTextPage& page);
// FUN_10018b00's link colours (DAT_100872e0): glyph 1 to palette 1, 0 transparent.
[[nodiscard]] std::array<std::uint8_t, 256> shell_link_remap() noexcept;

// FUN_1002326d's hypertext viewer: the archive (ARCHWO.MW2 / ARCHJF.MW2 topics) and the
// briefing's SITUATION and the debrief's AFTERMATH pagers. Hotspot records 0 EXIT, 1 PREV
// PAGE, 2 NEXT PAGE, 3 BACK (to the first page, or out); a page's \a## links become hotspots
// ## + 4 that open the linked topic in a child viewer. Pages type out a step per tick. The
// text is in `font` (0x20), the title in `title_font` (0x1b) and the hotspot labels in
// `label_font` (FUN_10003b60 always takes DAT_10087a20, ID 0x1c).
class ShellViewer {
public:
    // An archive topic (FUN_10022c0b): 0x100 title, 0x200 text, 0x300 picture, 0x400 link,
    // 0xff00 end. The text is typeset at (0x58, 0x46, 0x1d2, 0xde) with glyph 1 in palette 5.
    // `topic_sound` (the archive's sample 103) restarts with each topic (FUN_10022c0b).
    ShellViewer(const MPackDatabase& archive, std::int32_t topic, const VfxFont& font, const VfxFont& title_font,
        const VfxFont& label_font, std::vector<ShellHotspot> table, std::size_t initial,
        std::shared_ptr<ShellVoice> topic_sound = nullptr);
    // Pages already laid out (SITUATION, AFTERMATH), drawn through `remap`.
    ShellViewer(std::vector<ShellTextPage> pages, const std::array<std::uint8_t, 256>& remap, const VfxFont& font,
        const VfxFont& title_font, const VfxFont& label_font, std::vector<ShellHotspot> table, std::size_t initial);
    ~ShellViewer();
    ShellViewer(const ShellViewer&) = delete;
    ShellViewer& operator=(const ShellViewer&) = delete;
    // FUN_10022934's click: 0x40b to stay, 0x405 (EXIT) or 0x403 (BACK on the first page).
    std::uint32_t click(int x, int y);
    // FUN_10022934's keys, the shell's codes (FUN_10048371's table 0x1008f970): 0xc2 Home is
    // BACK, 0xc4 Page Up PREV PAGE, 0xc5 Page Down NEXT PAGE, each a click on that hotspot
    // whether or not it is shown (FUN_1000129a). Other codes do nothing.
    std::uint32_t key(std::uint32_t code);
    // The typesetter's sample (FUN_10020240: 0x4d looped, volume 1): FUN_1002129a starts it
    // as a page types out, FUN_10021356 stops it when the page is done.
    void typing_sound(std::shared_ptr<ShellVoice> voice);
    void advance(double ms);                       // FUN_10021356: the type-out
    void draw(ShellCanvas& canvas, int mouse_x, int mouse_y) const;
    [[nodiscard]] const std::string& title() const noexcept { return title_; }
    [[nodiscard]] std::size_t page() const noexcept { return static_cast<std::size_t>(std::max(page_, 0)); }
    [[nodiscard]] std::size_t page_count() const noexcept { return pages_.size(); }
    [[nodiscard]] const std::vector<ShellTextPage>& pages() const noexcept { return pages_; }
    [[nodiscard]] const ShellViewer* child() const noexcept { return child_.get(); }
    [[nodiscard]] std::vector<int> hotspot_ids() const;

private:
    struct Link { int hotspot{}; std::int32_t topic{}; };
    struct Spot { ShellHotspot box; int id{}; };
    void previous();                               // FUN_10022298
    void next();                                   // FUN_1002257b
    void first();                                  // FUN_100221dc
    void show_links();
    std::uint32_t act(int hit);
    void remove(int id);                           // FUN_1000400d
    void add(int record);                          // FUN_100040b6 from the table
    const MPackDatabase* archive_{};
    const VfxFont* font_{};
    const VfxFont* title_font_{};
    const VfxFont* label_font_{};
    std::vector<ShellHotspot> table_;
    std::size_t initial_{};
    std::vector<Spot> spots_;
    std::vector<ShellTextPage> pages_;
    std::vector<std::vector<std::uint8_t>> pictures_;   // A page's 0x300 picture (a VFX shape), or empty
    std::vector<Link> links_;
    std::array<std::uint8_t, 256> remap_{};
    std::string title_;
    int page_{-1};                                  // +0x131
    std::size_t typed_{};                           // Steps typed on the current page
    double clock_{};
    std::unique_ptr<ShellViewer> child_;
    std::shared_ptr<ShellVoice> topic_sound_;
    std::shared_ptr<ShellVoice> typing_;
};

// The archive holoprojector (0x40b, FUN_10021f10 / FUN_1002201d): ARCHWO.MW2 (Wolf) or
// ARCHJF.MW2 at topic 1 over background 12 / 19. Leaving posts the wParam it came with.
class ShellArchive {
public:
    // `sound`: FUN_10021f10's sample 103 at volume 50, played as each topic opens.
    ShellArchive(const MPackDatabase& database, const std::filesystem::path& directory, std::int32_t mode,
        ShellSound* sound = nullptr);
    std::optional<std::uint32_t> click(int x, int y);  // 0x405 / 0x403: leave
    std::optional<std::uint32_t> key(std::uint32_t code);
    void advance(double ms) { viewer_->advance(ms); }
    void typing_sound(std::shared_ptr<ShellVoice> voice) { viewer_->typing_sound(std::move(voice)); }
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    [[nodiscard]] const ShellViewer& viewer() const noexcept { return *viewer_; }

private:
    PcxImage background_;
    MPackDatabase archive_;
    VfxFont font_, title_font_, label_font_;
    std::shared_ptr<ShellVoice> sound_;               // DAT_100894d0
    std::unique_ptr<ShellViewer> viewer_;
};

// The briefing and debrief screens: a clan background (ID 0x10 Wolf, 0x17 Jade Falcon, 0xa
// otherwise), three or four hotspots in font 0x1c, and the first page of a typeset text in
// font 0x20, typed out a step per tick; SITUATION / AFTERMATH show every page in a viewer.
class ShellPagedScreen {
public:
    [[nodiscard]] bool empty() const noexcept { return pages_.empty(); }
    [[nodiscard]] ShellCanvas render(int mouse_x, int mouse_y) const;
    [[nodiscard]] const std::vector<ShellTextPage>& pages() const noexcept { return pages_; }
    [[nodiscard]] bool enabled(std::size_t hotspot) const noexcept { return hotspot < enabled_.size() && enabled_[hotspot]; }
    // FUN_10003f0a over the enabled hotspots, or -1.
    [[nodiscard]] int hit(int x, int y) const;
    // The text box FUN_10007280 and FUN_1000f159 use for a mode: x, y, width, height.
    [[nodiscard]] static std::array<int, 4> text_box(std::int32_t mode) noexcept;

    // FUN_10021356 each tick: the first page types out a step at a time.
    void advance(double ms);
    // SITUATION / AFTERMATH: the pages in a viewer (tables 0x10078e10 / 0x10078db0) until it
    // returns; then the first page types out again (FUN_1002129a).
    void open_viewer(const std::vector<ShellHotspot>& table);
    [[nodiscard]] const ShellViewer* viewer() const noexcept { return viewer_.get(); }
    // A shell key code while the viewer is open (ShellViewer::key).
    void key(std::uint32_t code);
    // The typesetter's looped sample (see ShellViewer::typing_sound), started at once.
    void typing_sound(std::shared_ptr<ShellVoice> voice);

protected:
    ShellPagedScreen(const MPackDatabase& database, std::int32_t mode);
    // A click while the viewer is open; true when it took it.
    bool viewer_click(int x, int y);
    void viewer_result(std::uint32_t result);
    PcxImage background_;
    VfxFont text_font_, label_font_, title_font_;
    std::vector<ShellHotspot> hotspots_;
    std::vector<bool> enabled_;
    std::vector<ShellTextPage> pages_;
    std::array<std::uint8_t, 256> remap_{};
    std::size_t typed_{};
    double clock_{};
    std::unique_ptr<ShellViewer> viewer_;
    std::shared_ptr<ShellVoice> typing_;
};

// The ORDR text of `name`.BWD in MW2.PRJ, without the last byte (FUN_10003325 writes the
// terminator over it); empty when there is none.
[[nodiscard]] std::string shell_orders_text(const Project& project, const std::string& name);

// The mission briefing (0x406, FUN_10007280 / FUN_10007681): the ORDR text of
// <first four letters, '_'-padded>BRF1.BWD (KTWOBRF1 / KTJFBRF1 for the last campaign
// mission at rank 6 or more), with ABORT, SITUATION, LAUNCH (and SKIP for a pilot named
// FERRARI). SITUATION is disabled with a single page.
class ShellBriefingScreen : public ShellPagedScreen {
public:
    ShellBriefingScreen(const MPackDatabase& database, const Project& project, std::int32_t mode,
        const std::string& mission, bool finale, bool skip_allowed);
    // ABORT 0x411, LAUNCH 0x410, SKIP 0x409 (all with wParam 0x406); SITUATION opens the
    // viewer (0x10078e10).
    [[nodiscard]] std::optional<std::uint32_t> click(int x, int y);
};

// FUN_1000e956's debrief text: the objective table (`\g` columns 50, 170, 370), the score
// lines with their points right-aligned at x = 350 ("\g350\b<width>"), and Career Honor.
[[nodiscard]] std::string shell_debrief_markup(const VfxFont& font, const ShellMissionReturn& result);
// FUN_10002e90: \Q the debrief text, \H the pilot's honor, \R0 / \R1 / \R2 the rank
// names at the pilot's rank + 0..2 (capped at 9, past the table: empty). Other escapes stay.
[[nodiscard]] std::string expand_shell_text(const std::string& text, const std::string& quote, const PilotRecord& pilot);

// The debrief (0x409, FUN_1000f159 / FUN_1000f49e): in the campaigns, FUN_1000eebd's
// <four letters>DBFS (success) or DBFF.BWD, or KTWO/KTJF DBFS above rank 7, expanded with
// the debrief text. Mode 2 has no pages. EXIT, AFTERMATH (only with pages and a success)
// and REPLAY.
class ShellDebriefScreen : public ShellPagedScreen {
public:
    ShellDebriefScreen(const MPackDatabase& database, const Project* project, std::int32_t mode,
        const std::string& mission, bool success, const PilotRecord& pilot, const std::string& debrief);
    enum class Action { Exit, Replay };
    // AFTERMATH opens the viewer (0x10078db0).
    [[nodiscard]] std::optional<Action> click(int x, int y);
};

// FUN_10002c19's message box: "line|line|line#Button|Button". The text before '#' fills
// the dialog's three static lines (IDs 1005..1007; a single line goes to the middle one).
// The button labels are never shown: two of them pick dialog 0x80 ("&Yes", "&No"), any
// other count dialog 0x81 ("OK"). FUN_10002d8e ends it with 0 for OK or Yes, 1 for No.
// Both dialogs are "MECHWARRIOR 2" with icon 103, placed at (125, 90) dialog units.
class ShellMessageBox {
public:
    // `shell_dll` is MW2SHELL.DLL's bytes, for the dialog's icon (empty: none drawn).
    // `dialog_font` is MS Sans Serif 8 (find_ms_sans_serif); without it the text falls back
    // to the shell's `font` and 6 x 13 base units.
    ShellMessageBox(const std::string& text, const VfxFont& font, std::span<const std::uint8_t> shell_dll = {},
        std::optional<WinFont> dialog_font = std::nullopt);
    [[nodiscard]] bool system_font() const noexcept { return dialog_font_.has_value(); }
    [[nodiscard]] const std::array<std::string, 3>& lines() const noexcept { return lines_; }
    [[nodiscard]] bool yes_no() const noexcept { return yes_no_; }
    // A click on a button: its EndDialog value.
    [[nodiscard]] std::optional<int> click(int x, int y) const;
    // Enter or space (the default, focused button), and the "&Yes" / "&No" mnemonics.
    [[nodiscard]] std::optional<int> key(char c) const;
    void draw(ShellCanvas& canvas) const;
    struct Rect { int x{}, y{}, w{}, h{}; };
    [[nodiscard]] Rect window() const noexcept { return window_; }

private:
    struct Control { Rect rect; std::string text; int id{}; };
    std::array<std::string, 3> lines_;
    bool yes_no_{};
    VfxFont font_;
    std::optional<WinFont> dialog_font_;
    Rect window_, client_;
    std::vector<Control> controls_;
    Rect icon_rect_;
    std::vector<RgbColor> icon_;         // 32 x 32
    std::vector<bool> icon_mask_;        // AND mask: true is transparent
};

// A DIALOG template of MW2SHELL.DLL (RT_DIALOG `id`) laid out as DialogBoxParamA would:
// DS_MODALFRAME at its (x, y) in dialog units of MS Sans Serif 8, a caption, then the
// controls: push buttons (BS_DEFPUSHBUTTON outlined), auto check boxes, statics (SS_LEFT
// or SS_CENTER, word-wrapped as DrawText's DT_WORDBREAK) and SS_ICON 103. The QuickTips
// (0x68, 0x6f, 0x70, 0x71, 0x72, 0x7c) and the registration choices (0x65, 0x66) use it.
class ShellDialog {
public:
    ShellDialog(std::span<const std::uint8_t> shell_dll, std::uint16_t id, const VfxFont& font,
        std::optional<WinFont> dialog_font = std::nullopt);
    struct Rect { int x{}, y{}, w{}, h{}; };
    enum class Kind { Push, DefaultPush, CheckBox, Static, Icon };
    struct Control { Rect rect; std::string text; int id{}; Kind kind{}; bool centre{}; bool checked{}; };
    [[nodiscard]] std::uint16_t id() const noexcept { return id_; }
    [[nodiscard]] const std::string& title() const noexcept { return title_; }
    [[nodiscard]] const std::vector<Control>& controls() const noexcept { return controls_; }
    [[nodiscard]] Rect window() const noexcept { return window_; }
    // A click on a button or check box (an auto check box toggles first): its ID, the
    // WM_COMMAND the dialog procedure sees.
    std::optional<int> click(int x, int y);
    // Enter or space: the default push button's ID.
    [[nodiscard]] std::optional<int> key(char c) const;
    [[nodiscard]] bool checked(int id) const noexcept;
    void check(int id, bool on) noexcept;           // CheckDlgButton
    void draw(ShellCanvas& canvas) const;

private:
    std::uint16_t id_{};
    std::string title_;
    VfxFont font_;
    std::optional<WinFont> dialog_font_;
    Rect window_, client_;
    std::vector<Control> controls_;
    std::vector<RgbColor> icon_;                    // 32 x 32, empty without the DLL
    std::vector<bool> icon_mask_;
};

// Options > Combat Variables (FUN_100028ca / FUN_10002a13): PCX 3 over the screen with its
// value column cleared to index 0 (FUN_1001f353 with fill 0, (375, 124) 258 x 352), the
// burning logo (amwlogo1) at (120, 4), and the rows of table 0x10078ed0. MW2SND.CFG (0x3c
// bytes, DAT_10087f50) and MW2DIF.CFG (0x17 bytes, DAT_10087f90) are read on entry
// (FUN_1000277e / FUN_100027d1) and written as it closes (FUN_10002877 / FUN_10002824),
// which a right click or a key does.
// Port extension: PCX 3's resolution row (320x200 / 640x480 / 1024x768 under CHUNKY
// EXPLOSIONS, inside the cleared column, with no label) becomes RESOLUTION, cycling through
// display_resolution_presets(), with DISPLAY (WINDOW / FULLSCREEN) under it; they are kept in
// MECH2DSP.CFG (DisplaySettings), not in the original's files. CONTROLS (MODERN / CLASSIC) in
// the gap under HEAT TRACKING picks the ControlScheme kept in MECH2CTL.CFG.
class ShellCombatVariables {
public:
    ShellCombatVariables(const MPackDatabase& database, const std::filesystem::path& directory,
        std::span<const std::uint8_t> sound_cfg, std::span<const std::uint8_t> difficulty_cfg,
        const DisplaySettings& display = {}, ControlScheme controls = ControlScheme::Modern);
    static constexpr int kResolutionRowY = 377, kDisplayRowY = 397, kControlsRowY = 258;
    struct Row { int x, y, w; enum class Kind { Level, OnOff, HighLow, Dishonorable, DishonorableOff, Volume } kind; int offset; bool difficulty; };
    // The rows: x, y, width, how the value reads, its offset, and its file.
    [[nodiscard]] static const std::vector<Row>& rows() noexcept;
    // A click: a row's value steps (FUN_100024a9 / FUN_1000251f / FUN_100024e0) or a volume
    // takes the mouse's place on its slider (FUN_10002673: (x - (335 + 15)) clamped to
    // 0..256, << 8). True when a volume changed by more than 0x9ff, for sample 0x66.
    bool click(int x, int y);
    void advance(double ms);
    [[nodiscard]] ShellCanvas render() const;
    [[nodiscard]] const std::array<std::uint8_t, 0x3c>& sound_cfg() const noexcept { return sound_; }
    [[nodiscard]] const std::array<std::uint8_t, 0x17>& difficulty_cfg() const noexcept { return difficulty_; }
    [[nodiscard]] const DisplaySettings& display() const noexcept { return display_; }
    [[nodiscard]] ControlScheme controls() const noexcept { return controls_; }
    [[nodiscard]] std::int32_t value(const Row& row) const noexcept;

private:
    void set(const Row& row, std::int32_t v) noexcept;
    DisplaySettings display_;
    ControlScheme controls_;
    PcxImage background_;
    VfxFont font_;
    VfxShapeTable slider_;                          // DATABASE 8: knob (0), track (1)
    std::unique_ptr<ShellSlot> logo_;
    std::array<std::uint8_t, 0x3c> sound_{};
    std::array<std::uint8_t, 0x17> difficulty_{};
};

// Clan > Hall of Honor (FUN_10003599 / FUN_100039f5): PCX 2, the burning logo, and the
// career's pilots sorted by rank, honor, then campaign position (all descending,
// FUN_100034c0); the first eight that exist, one per 16 rows from y = 182, under a header
// at y = 150 in font 0x1c: Pilot, Clan, Rank, Honor, Kills, Hit %, Last Mission. Any click
// or key closes it.
class ShellHallOfHonor {
public:
    ShellHallOfHonor(const MPackDatabase& database, const std::filesystem::path& directory,
        std::span<const PilotRecord> pilots);
    struct Row { std::string pilot, clan, rank, honor, kills, hit, last_mission; };
    [[nodiscard]] const std::vector<Row>& rows() const noexcept { return rows_; }
    void advance(double ms);
    [[nodiscard]] ShellCanvas render() const;

private:
    PcxImage background_;
    VfxFont header_font_, row_font_;
    std::unique_ptr<ShellSlot> logo_;
    std::vector<Row> rows_;
};

// Help > The Keshik (FUN_1000f8f0 / FUN_1000f9d2): the credits from MW2SHELL.DLL's table
// at 0x1007fad8 (512 lines, null ones blank), scrolling up a pixel per tick from y = 460
// with a line every 20, inside y 125..459 (the band cleared to 0 each tick, the strips at
// y 105 and 460 blacked out); '<' lines in font 0x1b, '>' in 0x1c, '~' in 0x1b with glyph 1
// in palette 0x10, others in 0x20, each centred on x = 320. Any click or key closes it.
// The tick is one pass of the shell's loop; with this screen's redraw the port takes 60 a
// second, an estimate.
class ShellKeshik {
public:
    static constexpr double kTickMs = 1000.0 / 60.0;
    ShellKeshik(const MPackDatabase& database, const std::filesystem::path& directory,
        std::span<const std::uint8_t> shell_dll);
    [[nodiscard]] const std::vector<std::string>& lines() const noexcept { return lines_; }
    void advance(double ms);
    [[nodiscard]] ShellCanvas render() const;

private:
    PcxImage background_;
    VfxFont small_, title_, label_;               // 0x20, 0x1b, 0x1c
    std::unique_ptr<ShellSlot> logo_;
    std::vector<std::string> lines_;
    int top_{0x1cc};                              // DAT_1005bc00
    std::size_t first_{};                         // DAT_1005baf8
    double clock_{};
};

// Options > Cockpit Controls (FUN_1000d62f / FUN_1000d97f): the GIDDI configuration
// editor, drawn on black (PCX 4 gives only the palette) in font 0x20 with the burning logo.
// Page 0 (table 0x1007ca90) picks up to four input devices; page 1 (0x1007ac70, CUSTOM
// CONFIGURATION) edits the four binding sets: a row's control cell is chosen, then an axis
// or button of the current device is clicked; the cell again steps to the next control
// (FUN_1000a0d7); a right click clears it. ACCEPT writes input.map (FUN_1000d3a0) and
// giddi\config00.cpc; Load / Save Custom N use giddi\config0N.cpc; RESET DEFAULTS merges
// each device's giddi\<class>.cpc. Files are read from the save directory, then the game's.
class ShellCockpitControls {
public:
    ShellCockpitControls(const MPackDatabase& database, const std::filesystem::path& directory,
        std::filesystem::path save_directory, std::span<const std::uint8_t> shell_dll,
        std::span<const GiddiJoystick> joysticks = {});
    struct Result {
        std::string notice;           // A FUN_10002c19 box
        bool close{};                 // DAT_1007a94c: the screen ends
    };
    Result click(int x, int y, bool right = false);
    Result key(char c);               // Escape ends it (FUN_10016bd9's 3); typing edits the name
    void advance(double ms);
    [[nodiscard]] ShellCanvas render() const;
    [[nodiscard]] int page() const noexcept { return page_; }
    [[nodiscard]] const ControlConfig& config() const noexcept { return config_; }
    [[nodiscard]] const std::vector<GiddiDevice>& devices() const noexcept { return devices_; }
    [[nodiscard]] bool used(std::size_t device) const noexcept { return device < used_.size() && used_[device]; }
    // A laid-out cell: where FUN_1000fe1d put it and what it shows.
    struct Cell {
        int x{}, y{}, w{}, h{};
        std::string text;
        int ink{};                    // 0 plain, 1 highlighted (0x10058920), 2 dim (0x10058a20)
        bool line{}, clickable{};
        int id{};                     // Which control it is (for clicks)
    };
    [[nodiscard]] std::vector<Cell> cells() const;
    // The binding a page-1 row shows (the current set's).
    [[nodiscard]] const CockpitBinding& row(std::size_t action) const noexcept;
    [[nodiscard]] int selected_row() const noexcept { return selected_; }
    [[nodiscard]] int set() const noexcept { return set_; }
    [[nodiscard]] std::int32_t current_device() const noexcept { return current_; }

private:
    struct Entry;
    [[nodiscard]] std::vector<Entry> entries() const;
    [[nodiscard]] std::vector<Cell> layout(const std::vector<Entry>& list) const;
    CockpitBinding& row_binding(std::size_t action) noexcept;
    void reset_bindings();            // FUN_1000cb4b
    void count_devices();             // FUN_1000c51c
    bool load(int slot);              // FUN_1000d033
    std::string save(int slot);       // FUN_1000d147: its notice
    void merge_defaults();            // FUN_1000d2fc / FUN_1000cd74
    std::optional<std::vector<std::uint8_t>> read(const std::string& name) const;
    void write(const std::string& name, std::span<const std::uint8_t> bytes) const;
    std::filesystem::path directory_, save_directory_;
    VfxFont font_;
    Palette palette_;
    std::unique_ptr<ShellSlot> logo_;
    std::vector<GiddiDevice> devices_;
    ControlConfig config_;
    std::array<bool, 16> used_{};     // DAT_100587e0
    int used_count_{};                // DAT_1007a958
    std::int32_t current_{};          // DAT_1007a460
    int page_{};                      // DAT_1007a954
    int set_{};                       // DAT_1007a93c
    int selected_{-1};                // DAT_1007a458
    int half_{};                      // DAT_1007a45c
    int scroll_{};                    // DAT_1007a944
    int slot_{};                      // DAT_1007a948
    bool dirty_{};                    // DAT_1007a950
    bool editing_{};                  // FUN_1000989e's name entry
};

// Options > Modern Controls (a port extension; the item follows MENU 0x68's own): the rest of
// MECH2CTL.CFG that Combat Variables' CONTROLS row leaves out, laid out as Cockpit Controls is
// (black, PCX 4's palette, font 0x20, the burning logo). The option rows step on a click and a
// table lists each action with two inputs. A click on an input waits for the next key, chord
// (modifiers held, or one alone as it is let go), mouse button or wheel notch, and takes it from
// any action that held it; Escape cancels that wait, a right click clears the input. ACCEPT saves.
class ShellModernControls {
public:
    ShellModernControls(const MPackDatabase& database, const std::filesystem::path& directory, ControlSettings settings);
    struct Result {
        bool close{}, save{};
    };
    Result click(int x, int y, bool right = false);
    Result key(char c);                // Escape cancels a wait, else ends the screen unsaved.
    void key_code(std::uint32_t code); // 0xc2 Home, 0xc4 Page Up, 0xc5 Page Down
    void wheel(int steps);             // Scrolls the table, or is a wheel input during a wait.
    void input(ModernInput input, bool down);
    void track_modifier(ModernInput input, bool down); // While a box takes the inputs: binds nothing.
    void advance(double ms);
    [[nodiscard]] bool capturing() const noexcept { return capture_row_ >= 0; }
    [[nodiscard]] ShellCanvas render() const;
    [[nodiscard]] const ControlSettings& settings() const noexcept { return settings_; }
    enum class Click { Scheme, Sensitivity, Invert, Decay, Groups, Legs, Binding, Up, Down, Reset, Accept, Abort };
    struct Cell {
        int x{}, y{}, w{}, h{};
        std::string text;
        int ink{};                    // 0 plain, 1 highlighted, 2 dim
        std::optional<Click> click{};
        int row{-1}, column{-1};      // Click::Binding
    };
    [[nodiscard]] std::vector<Cell> cells() const;
    [[nodiscard]] const std::vector<std::string>& actions() const noexcept { return actions_; }
    // The inputs bound to an action, in the file's order.
    [[nodiscard]] std::vector<const ModernBinding*> bindings(const std::string& action) const;
    [[nodiscard]] const std::string& notice() const noexcept { return notice_; }
    static constexpr int kVisibleRows = 22;

private:
    void bind(ModernInput input, std::uint8_t modifiers);
    void clear(int row, int column);
    void scroll(int rows) noexcept;
    VfxFont font_;
    Palette palette_;
    std::unique_ptr<ShellSlot> logo_;
    ControlSettings settings_;
    std::vector<std::string> actions_; // Default table's order, then the file's other actions.
    int scroll_{};
    int capture_row_{-1}, capture_column_{};
    std::array<bool, 7> modifier_down_{}; // HID 0xe0..0xe6
    std::optional<ModernInput> lone_modifier_; // Pressed during a wait with nothing since.
    std::string notice_;
};

// The shell window's menu bar (MENU 0x68, `LoadMenuA` / `SetMenu` in ShellMain): "&Clan",
// "&Options" and "&Help" with their items, drawn in Windows 95's system colours above the
// 640 x 480 client area. Coordinates are the window's: the bar is rows 0..kHeight-1 and
// the game starts below it. The metrics follow Windows 95 at 96 dpi with MS Sans Serif 8
// (bar 19 pixels, popup rows 17, separators 8, 6 pixels around bar labels).
class ShellMenuBar {
public:
    static constexpr int kHeight = 19;
    static constexpr int kModernControlsItem = 0x9cf0; // The port's, added to Options.
    struct Item { int id{}; std::string text; bool separator{}, enabled{true}, checked{}; };
    struct Popup { std::string text; bool enabled{true}; std::vector<Item> items; };
    ShellMenuBar(std::span<const std::uint8_t> shell_dll, std::optional<WinFont> font);
    [[nodiscard]] const std::vector<Popup>& popups() const noexcept { return popups_; }
    [[nodiscard]] int open() const noexcept { return open_; }
    // FUN_1001ceac (true: every item and popup enabled) / FUN_1001cf90 (false: all grey).
    void enable_all(bool on) noexcept;
    void check(int id, bool on) noexcept;               // CheckMenuItem
    void enable(int id, bool on) noexcept;              // EnableMenuItem
    // A click in window coordinates: true when the menu took it; `command` is then the
    // chosen item's ID, if one was chosen.
    bool click(int x, int y, std::optional<int>& command);
    // The bar, and the open popup over the game, into a 640 x (kHeight + 480) RGB window.
    void draw(std::vector<RgbColor>& window, int mouse_x, int mouse_y) const;
    struct Box { int x{}, y{}, w{}, h{}; };
    [[nodiscard]] Box bar_box(std::size_t popup) const;     // A title on the bar
    [[nodiscard]] Box popup_box(std::size_t popup) const;
    [[nodiscard]] Box item_box(std::size_t popup, std::size_t item) const;

private:
    [[nodiscard]] int text_width(const std::string& text) const;
    std::vector<Popup> popups_;
    std::optional<WinFont> font_;
    int open_{-1};
};

// FUN_10007c68: plays smk\<name>.smk, then posts `next` with `wparam`. A file that
// cannot open posts at once. The original's placement of 320 x 200 movies is not traced;
// the port doubles them, centred (640 x 400 at y = 40).
class ShellMovie {
public:
    // Where the frames go: FUN_10007c68's slot 0 at (0, 0) unscaled (the 640 x 480
    // registration videos), or FUN_10007d35's movie mode (DAT_10087a54), presented by
    // FUN_1001e9e8 either cleared to index 0 with the frame at (160, 140) (FUN_1002a240,
    // LittleMovies set) or stretched to 640 x 480 (StretchBlt, LittleMovies clear).
    enum class Placement { Slot, Little, Stretched };
    ShellMovie(const std::filesystem::path& file, std::uint32_t next, std::uint32_t wparam,
        Placement placement = Placement::Slot);
    // Advances by `ms`; true when the movie has ended.
    bool advance(double ms);
    [[nodiscard]] const ShellCanvas& canvas() const noexcept { return canvas_; }
    [[nodiscard]] std::uint32_t next() const noexcept { return next_; }
    [[nodiscard]] std::uint32_t wparam() const noexcept { return wparam_; }
    [[nodiscard]] const SmackerVideo& video() const noexcept { return video_; }
    [[nodiscard]] Placement placement() const noexcept { return placement_; }
    // Audio of the frames shown since the last call (track 0).
    std::vector<std::uint8_t> take_audio();

private:
    void show(const SmackerFrame& frame);
    SmackerVideo video_;
    ShellCanvas canvas_;
    std::uint32_t next_, wparam_;
    Placement placement_{};
    double clock_{};
    std::uint32_t shown_{};
    bool ended_{};
    std::vector<std::uint8_t> audio_;
};

// ShellWindowProc's screen messages (the 0x406-based table at 0x1001c1cc) for the ported
// screens: 0x40e main menu, 0x415 the clan's landing movie then 0x407, 0x407 its
// registration video then 0x412 (flag clear), 0x416 the ending movies. Other messages
// stop at a "not ported" screen. DAT_1005f76c is the mode, DAT_1005f770 the flag.
class ShellRunner {
public:
    // MW2REG.CFG is read from `save_directory` (else the game directory) and written there.
    explicit ShellRunner(std::filesystem::path game_directory, std::filesystem::path save_directory = {});
    ~ShellRunner();
    ShellRunner(const ShellRunner&) = delete;
    ShellRunner& operator=(const ShellRunner&) = delete;
    void post(std::uint32_t message, std::uint32_t wparam = 0);
    // Runs `ms` of time with the mouse at (x, y), clicking first when `click`. A click or
    // `key` ends a movie early (FUN_10007b9e).
    void step(double ms, int mouse_x, int mouse_y, bool click, bool key = false);
    // Typed text for name entry: printable characters, '\b' and '\r'.
    void type(char c);
    // A key by the shell's code (FUN_10048371: 0xc2 Home, 0xc4 Page Up, 0xc5 Page Down, ...),
    // for the viewers.
    void key_code(std::uint32_t code);
    [[nodiscard]] const std::vector<PilotRecord>& pilots() const noexcept { return pilots_; }
    [[nodiscard]] std::uint8_t flag() const noexcept { return flag_; }
    [[nodiscard]] ShellRegistry* registry() noexcept { return registry_.get(); }
    [[nodiscard]] const ShellBriefingScreen* briefing() const noexcept { return briefing_screen_.get(); }
    [[nodiscard]] const ShellDebriefScreen* debrief() const noexcept { return debrief_screen_.get(); }
    [[nodiscard]] const ShellStarConfig* star_config() const noexcept { return star_config_.get(); }
    [[nodiscard]] const ShellMechLab* mech_lab() const noexcept { return mech_lab_.get(); }
    [[nodiscard]] const ShellTrials* trials() const noexcept { return trials_.get(); }
    [[nodiscard]] const ShellArchive* archive() const noexcept { return archive_.get(); }
    [[nodiscard]] const ShellTraining* training() const noexcept { return training_.get(); }
    [[nodiscard]] bool editing_starmate() const noexcept { return starmate_; }
    // FUN_10021640, the shell's start after SimMain: mw2prm.cfg from the save directory gives
    // the mode, flag, pilot, stars and mission, and 0x410 is posted with its message, which
    // (no mission being ready) re-posts that message.
    void resume();
    // The Clan menu's "Flee to Windows" (0x9c43, 0x1001b973): "Embrace cowardice?" and, on
    // Yes, the quit hand-over (FUN_10021782 with "exittos" and 0x402).
    void flee();
    [[nodiscard]] bool quit() const noexcept { return quit_; }
    // The joysticks FUN_1001f9f0 finds (joyGetNumDevs / joyGetDevCapsA), joystick1.. in order,
    // for Cockpit Controls.
    void set_joysticks(std::vector<GiddiJoystick> joysticks) { joysticks_ = std::move(joysticks); }
    // Port extension: the display settings (MECH2DSP.CFG in the save directory), as Combat
    // Variables last saved them; the shell's window and SimMain's follow them.
    [[nodiscard]] const DisplaySettings& display_settings() const noexcept { return display_; }
    // Port extension: the control settings (MECH2CTL.CFG in the save directory, where SimMain's
    // hand-over reads them); Combat Variables sets the scheme, Options > Modern Controls the rest.
    [[nodiscard]] const ControlSettings& control_settings() const noexcept { return controls_; }
    [[nodiscard]] const ShellModernControls* modern_controls() const noexcept { return modern_controls_.get(); }
    // For the viewers: a key by its scancode (ModernInput) or a mouse button, going down or up,
    // and wheel notches, all for Modern Controls. A capture takes every input until it ends.
    void control_input(ModernInput input, bool down);
    void control_wheel(int steps);
    [[nodiscard]] bool control_capture() const noexcept { return !box_ && modern_controls_ && modern_controls_->capturing(); }
    // The system arrow (MECH2.EXE's class cursor, LoadCursorA(0, IDC_ARROW)) as ShowCursor
    // leaves it (DAT_10087fb8 clear): hidden at a fresh start, shown on a resume, shown by
    // 0x40e, 0x407 (flag set) and 0x412, hidden by 0x415 and 0x416 and by a mouse move over
    // a full-screen movie (WM_MOUSEMOVE with FUN_100088f7). Modern Controls is clicked, so it
    // shows the arrow whatever is under it.
    [[nodiscard]] bool cursor_shown() const noexcept { return cursor_shown_ || modern_controls_; }
    // The shell's samples. With output on, each step mixes its time into a buffer that
    // take_sound() hands over (ShellSound::kRate, 16-bit mono).
    [[nodiscard]] ShellSound& sound() noexcept { return sound_; }
    // The music (FUN_1001cb3c after each screen message); silent without a synth.
    [[nodiscard]] ShellMusic& music() noexcept { return music_; }
    [[nodiscard]] const std::filesystem::path& directory() const noexcept { return directory_; }
    void sound_output(bool on) noexcept { sound_out_ = on; }
    [[nodiscard]] std::vector<std::int16_t> take_sound();
    [[nodiscard]] const ShellMessageBox* message() const noexcept { return box_.get(); }
    [[nodiscard]] const ShellDialog* dialog() const noexcept { return dialog_.get(); }
    [[nodiscard]] const ShellCombatVariables* combat_variables() const noexcept { return combat_.get(); }
    [[nodiscard]] const ShellHallOfHonor* hall_of_honor() const noexcept { return hall_of_honor_.get(); }
    [[nodiscard]] const ShellKeshik* keshik() const noexcept { return keshik_.get(); }
    [[nodiscard]] const ShellCockpitControls* cockpit_controls() const noexcept { return cockpit_.get(); }
    // A right-button press (FUN_100011c0) in the game's coordinates: it closes Combat Variables.
    void right_click(int mouse_x, int mouse_y);
    // HKLM\Software\Activision\MechWarrior 2's QuickTips and ShowDialog (FUN_1001d052, both
    // 1 when missing), kept in the save directory's MW2SHELL.REG ("QuickTips=1" lines).
    [[nodiscard]] bool quick_tips() const noexcept { return quick_tips_; }
    void set_quick_tips(bool on);
    // LittleMovies (DAT_100896f8): the movie mode's small, unscaled frame.
    [[nodiscard]] bool little_movies() const noexcept { return little_movies_; }
    // ShellMain's fresh start: the cursor hidden, mintro (FUN_10007d35), then 0x40e.
    void start();
    // The window's menu bar (ShellWindowProc's WM_COMMAND); live except while a movie-mode
    // movie plays (FUN_10007d35 greys it, FUN_10008aa0 brings it back).
    [[nodiscard]] const ShellMenuBar& menu_bar() const noexcept { return menu_bar_; }
    // A click in window coordinates; true when the menu took it.
    bool menu_click(int x, int y);
    void menu_command(int id);
    // The window: the menu bar over the frame, 640 x (19 + 480), mouse in window coordinates.
    [[nodiscard]] std::vector<RgbColor> window_rgb(int mouse_x, int mouse_y) const;
    [[nodiscard]] const std::string& mission() const noexcept { return mission_; }
    [[nodiscard]] const ShellStars& stars() const noexcept { return stars_; }
    // The latest FUN_10002c19 message box text.
    [[nodiscard]] const std::string& notice() const noexcept { return notice_; }
    // 0x410 (0x1001bea6): the shell hands over to SimMain. FUN_10021782 writes mw2prm.cfg
    // (resume message = wParam, 0x406 becoming 0x409) and ShellMain returns 0x401.
    [[nodiscard]] const std::optional<ShellParams>& launch() const noexcept { return launch_; }
    [[nodiscard]] ShellCanvas frame(int mouse_x, int mouse_y) const;
    [[nodiscard]] std::int32_t mode() const noexcept { return mode_; }
    [[nodiscard]] std::uint32_t screen() const noexcept { return screen_; }   // The message that built it.
    [[nodiscard]] bool stopped() const noexcept { return stopped_; }         // At an unported screen.
    [[nodiscard]] const ShellMovie* movie() const noexcept { return movie_.get(); }
    ShellMovie* movie() noexcept { return movie_.get(); }
    std::vector<std::string> take_log();

private:
    void dispatch(std::uint32_t message, std::uint32_t wparam);
    void play(const std::vector<std::string>& names, std::uint32_t next, std::uint32_t wparam, bool movie_mode = true);

    std::filesystem::path directory_;
    MPackDatabase database_;
    ShellMainMenu menu_;
    std::unique_ptr<ShellMovie> movie_;
    std::unique_ptr<ShellRegistry> registry_;
    std::unique_ptr<ShellHall> hall_;
    std::unique_ptr<ShellReadyRoom> ready_;
    std::unique_ptr<ShellBriefingScreen> briefing_screen_;
    std::unique_ptr<ShellDebriefScreen> debrief_screen_;
    std::unique_ptr<ShellStarConfig> star_config_;
    std::unique_ptr<ShellMechLab> mech_lab_;
    std::unique_ptr<ShellTrials> trials_;
    std::unique_ptr<ShellTraining> training_;
    std::unique_ptr<ShellArchive> archive_;
    std::uint32_t archive_from_{};                    // The wParam 0x40b arrived with
    std::int32_t trial_{};                            // DAT_1005f148
    std::optional<PilotRecord> debrief_snapshot_;     // 0x1005b638, for REPLAY
    bool debrief_success_{};
    bool starmate_{};                                 // DAT_10086694
    std::unique_ptr<ShellMessageBox> box_;
    std::function<void(int)> box_done_;
    std::unique_ptr<ShellDialog> dialog_;             // A modal DIALOG template
    std::unique_ptr<ShellCombatVariables> combat_;    // FUN_100028ca's overlay
    DisplaySettings display_;                         // MECH2DSP.CFG (a port extension)
    ControlSettings controls_;                        // MECH2CTL.CFG (a port extension)
    std::unique_ptr<ShellHallOfHonor> hall_of_honor_; // FUN_10003599's
    std::unique_ptr<ShellKeshik> keshik_;             // FUN_1000f8f0's
    std::unique_ptr<ShellCockpitControls> cockpit_;   // FUN_1000d62f's
    std::unique_ptr<ShellModernControls> modern_controls_; // A port extension
    void cockpit_result(const ShellCockpitControls::Result& result);
    std::shared_ptr<ShellVoice> combat_voice_;        // DAT_100545d8
    void close_combat_variables();
    void modern_controls_result(const ShellModernControls::Result& result);
    void apply_sound_cfg(std::span<const std::uint8_t> cfg);
    [[nodiscard]] int music_volume() const noexcept;
    std::int32_t music_level_{0x10000};               // DAT_10087f5c
    std::function<bool(int)> dialog_command_;         // Its procedure: true ends it
    void open_dialog(std::uint16_t id, std::function<bool(int)> command);
    void tips_tick();                                 // The screens' QuickTips checks
    void sync_menu(ShellMenuBar& bar) const;
    void save_settings() const;
    bool quick_tips_{true};                           // DAT_100896e4
    bool show_dialog_{true};                          // DAT_100896e8
    bool little_movies_{true};                        // DAT_100896f8
    bool tip_shown_{};                                // The screen's own flag (reset as it closes)
    bool design_tip_shown_{};                         // DAT_100866a8
    std::array<bool, 2> welcome_shown_{};             // DAT_100872a0 (Wolf), DAT_1008729c (Jade Falcon)
    std::uint32_t arrived_from_{};                    // The wParam the screen opened with
    std::vector<std::uint8_t> shell_dll_;
    std::vector<GiddiJoystick> joysticks_;
    std::optional<WinFont> dialog_font_;              // MS Sans Serif 8, when one is installed
    bool quit_{};
    bool cursor_shown_{};
    bool key_taken_{}; // type() closed Modern Controls: the press is not one for the screen under it.
    void sound_tick();                                // The samples' per-tick work
    void cue(const ShellSoundCue& c);
    std::shared_ptr<ShellVoice> typing_voice();
    ShellSound sound_;
    ShellMenuBar menu_bar_;
    ShellMusic music_;
    void dispatch_screen(std::uint32_t message, std::uint32_t wparam);
    std::vector<std::shared_ptr<ShellVoice>> voices_; // The screen's samples (freed on leaving)
    std::shared_ptr<ShellVoice> menu_intro_, menu_loop_; // DAT_100793d4 (104), DAT_100793d0 (74)
    std::shared_ptr<ShellVoice> greeting_;            // DAT_100792cc (105), Jade Falcon: after the doors
    std::shared_ptr<ShellVoice> launch_voice_;        // DAT_10087878 (78), FUN_10025589's wait
    std::shared_ptr<ShellVoice> replacing_;           // DAT_10086690: the mech lab's chassis sample
    bool new_pilot_{};                                // DAT_10087c4c
    bool training_loop_{};
    double sound_ticks_{}, sound_clock_{};
    bool sound_out_{};
    std::vector<std::int16_t> sound_buffer_;
    int last_mouse_x_{-1}, last_mouse_y_{-1};
    // FUN_10002c19: a modal box; `done` gets its result.
    void message_box(const std::string& text, std::function<void(int)> done = {});
    void close_box(int result);
    // FUN_10021782: writes mw2prm.cfg to the save directory.
    ShellParams hand_over(std::int32_t message, const std::string& mission);
    [[nodiscard]] ShellCanvas screen_frame(int mouse_x, int mouse_y) const;
    bool resuming_{};
    std::unique_ptr<Project> project_;
    ShellStars stars_;
    std::string briefing_picture_{"xxxxxxxx.xxx"};   // DAT_10089400
    std::string notice_;
    PilotRecord* current_pilot() noexcept;
    void save_career();                               // FUN_100201cc
    // FUN_10019737(world, load_stars, ...) as far as the port goes: the briefing's stars and
    // SUPS picture.
    void load_mission(const std::string& world, bool load_stars);
    std::filesystem::path save_directory_;
    std::vector<PilotRecord> pilots_;
    LegacyRandom random_;
    double clock_ms_{};                    // timeGetTime, as the runner's steps add up
    std::optional<double> last_press_ms_;  // DAT_10087a0c + 0x1f
    std::string mission_;                  // DAT_1005f768
    std::optional<ShellParams> launch_;
    std::deque<std::pair<std::uint32_t, std::uint32_t>> queue_;
    std::uint32_t screen_{};
    std::int32_t mode_{};
    std::uint8_t flag_{};
    bool stopped_{};
    std::vector<std::string> log_;
};

} // namespace mech2
