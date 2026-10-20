#include "mech2/input.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace mech2 {

namespace {

std::string to_upper(std::string_view s) {
    std::string res;
    res.reserve(s.size());
    for (char c : s) {
        res.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return res;
}

std::string to_lower(std::string_view s) {
    std::string res;
    res.reserve(s.size());
    for (char c : s) {
        res.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return res;
}

std::string trim(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

/// Map action name to corresponding CommandId if applicable.
// Adapter for actions with no control byte here. Weapon, jet and inspect actions
// write control-record bytes directly (0x1018a850), never GAMEKEY commands.
CommandId action_to_command(std::string_view action) {
    static const std::unordered_map<std::string, CommandId> act_map = {
        {"target_reticle", CommandId::TargetAtReticle},
        {"target_friendly", CommandId::TargetFriendly},
        {"nearest_enemy", CommandId::TargetNearestEnemy},
        {"target_last_shot", CommandId::TargetLastShot},
        {"advance_nav", CommandId::NextNavpoint},
        {"previous_nav", CommandId::PrevNavpoint},
        {"reset_nav", CommandId::ResetNavpoint},
        {"advance_target", CommandId::NextTarget},
        {"previous_target", CommandId::PrevTarget},
        {"reset_target", CommandId::ResetTarget},
        {"throttle_plus", CommandId::IncreaseThrottle},
        {"throttle_minus", CommandId::DecreaseThrottle},
        {"autopilot", CommandId::ToggleAutopilot},
        {"self_destruct", CommandId::SelfDestruct},
        {"glance_left", CommandId::FreeeyeView},
        {"glance_right", CommandId::CockpitView},
        {"zoom_factor_plus", CommandId::CockpitZoomIn},
        {"zoom_factor_minus", CommandId::CockpitZoomOut},
        {"zoom_factor_reset", CommandId::CockpitResetZoom},
        {"torso_tilt_reset", CommandId::FeetToTorso},
        {"torso_pan_reset", CommandId::FeetToTorso}
    };
    auto it = act_map.find(std::string(action));
    if (it != act_map.end()) return it->second;
    return CommandId::Unknown;
}

const std::unordered_map<std::string, CommandId>& get_command_table() {
    static const std::unordered_map<std::string, CommandId> table = {
        {"RESET_INPUTS", CommandId::ResetInputs},
        {"MFD_CYCLE", CommandId::MfdCycle},
        {"TOGGLE_HTAL", CommandId::ToggleHtal},
        {"TOGGLE_REAR_VIEW", CommandId::ToggleRearView},
        {"TOGGLE_DOWN_VIEW", CommandId::ToggleDownView},
        {"TOGGLE_WEAPON_DISPLAY", CommandId::ToggleWeaponDisplay},
        {"TOGGLE_DAMAGE_DISPLAY", CommandId::ToggleDamageDisplay},
        {"TOGGLE_TARGET_DISPLAY", CommandId::ToggleTargetDisplay},
        {"COCKPIT_VIEW", CommandId::CockpitView},
        {"FREEEYE_VIEW", CommandId::FreeeyeView},
        {"TRACK_VIEW", CommandId::TrackView},
        {"TRACK_NEXT", CommandId::TrackNext},
        {"TRACK_PREV", CommandId::TrackPrev},
        {"ORDINANCE_VIEW", CommandId::OrdinanceView},
        {"JUMP_DEBUGGER", CommandId::JumpDebugger},
        {"REQUEST_ORDINANCE", CommandId::RequestOrdinance},
        {"FEET_TO_TORSO", CommandId::FeetToTorso},
        {"INSPECT_TARGET", CommandId::InspectTarget},
        {"TOGGLE_HUD", CommandId::ToggleHud},
        {"JETTISON_AMMO", CommandId::JettisonAmmo},
        {"COCKPIT_ZOOM_IN", CommandId::CockpitZoomIn},
        {"COCKPIT_ZOOM_OUT", CommandId::CockpitZoomOut},
        {"COCKPIT_RESET_ZOOM", CommandId::CockpitResetZoom},
        {"DECREASE_THROTTLE", CommandId::DecreaseThrottle},
        {"INCREASE_THROTTLE", CommandId::IncreaseThrottle},
        {"THROTTLE_STOP", CommandId::ThrottleStop},
        {"THROTTLE_2", CommandId::Throttle2},
        {"THROTTLE_3", CommandId::Throttle3},
        {"THROTTLE_4", CommandId::Throttle4},
        {"THROTTLE_5", CommandId::Throttle5},
        {"THROTTLE_6", CommandId::Throttle6},
        {"THROTTLE_7", CommandId::Throttle7},
        {"THROTTLE_8", CommandId::Throttle8},
        {"THROTTLE_9", CommandId::Throttle9},
        {"THROTTLE_FULL", CommandId::ThrottleFull},
        {"NEXT_GAMETHING", CommandId::NextGamething},
        {"PREV_GAMETHING", CommandId::PrevGamething},
        {"RESET_GAMETHING", CommandId::ResetGamething},
        {"RESET_TARGETTING", CommandId::ResetTargetting},
        {"RESET_TARGETING", CommandId::ResetTargetting},
        {"NEXT_NAVPOINT", CommandId::NextNavpoint},
        {"PREV_NAVPOINT", CommandId::PrevNavpoint},
        {"RESET_NAVPOINT", CommandId::ResetNavpoint},
        {"NEXT_GAMEPIECE", CommandId::NextGamepiece},
        {"PREV_GAMEPIECE", CommandId::PrevGamepiece},
        {"RESET_GAMEPIECE", CommandId::ResetGamepiece},
        {"NEXT_RADAR_MODE", CommandId::NextRadarMode},
        {"RADAR_ZOOM_IN", CommandId::RadarZoomIn},
        {"RADAR_ZOOM_OUT", CommandId::RadarZoomOut},
        {"RADAR_RESET_ZOOM", CommandId::RadarResetZoom},
        {"RADAR_MAP_TOGGLE", CommandId::RadarMapToggle},
        {"MAIN_MENU", CommandId::MainMenu},
        {"USER_MENU", CommandId::UserMenu},
        {"ALL_PT_MENU", CommandId::AllPtMenu},
        {"PT_2_MENU", CommandId::Pt2Menu},
        {"PT_3_MENU", CommandId::Pt3Menu},
        {"HELP_MENU", CommandId::HelpMenu},
        {"EJECT", CommandId::Eject},
        {"TOGGLE_AUTOEJECT", CommandId::ToggleAutoeject},
        {"STARTUP_MECH", CommandId::StartupMech},
        {"SHUTDOWN_MECH", CommandId::ShutdownMech},
        {"REVERSE_DIRECTION", CommandId::ReverseDirection},
        {"OVERRIDE_SHUTDOWN", CommandId::OverrideShutdown},
        {"DISPLAY_OBJECTIVES", CommandId::DisplayObjectives},
        {"STARMATE_MENU", CommandId::StarmateMenu},
        {"STARMATE_ONE_MENU", CommandId::StarmateOneMenu},
        {"STARMATE_TWO_MENU", CommandId::StarmateTwoMenu},
        {"STARMATE_THREE_MENU", CommandId::StarmateThreeMenu},
        {"STARMATE_FOUR_MENU", CommandId::StarmateFourMenu},
        {"STARMATE_FIVE_MENU", CommandId::StarmateFiveMenu},
        {"STARMATE_SIX_MENU", CommandId::StarmateSixMenu},
        {"STARMATE_SEVEN_MENU", CommandId::StarmateSevenMenu},
        {"TOGGLE_AUTOPILOT", CommandId::ToggleAutopilot},
        {"TOGGLE_GROUP_FIRE", CommandId::ToggleGroupFire},
        {"NEXT_TARGET", CommandId::NextTarget},
        {"PREV_TARGET", CommandId::PrevTarget},
        {"RESET_TARGET", CommandId::ResetTarget},
        {"TARGET_NEAREST_ENEMY", CommandId::TargetNearestEnemy},
        {"TARGET_FRIENDLY", CommandId::TargetFriendly},
        {"TARGET_AT_RETICLE", CommandId::TargetAtReticle},
        {"TARGET_LAST_SHOT", CommandId::TargetLastShot},
        {"NEXT_OBJECTIVE", CommandId::NextObjective},
        {"PUNCH_IN_AUTO_HDG", CommandId::PunchInAutoHdg},
        {"TOGGLE_MASC", CommandId::ToggleMasc},
        {"SELF_DESTRUCT", CommandId::SelfDestruct},
        {"PAUSE_GAME", CommandId::PauseGame},
        {"EXIT_SIM", CommandId::ExitSim},
        {"ABOUT_BANNER", CommandId::AboutBanner},
        {"DUMP_GIF", CommandId::DumpGif},
        {"DEBUG_CRITICAL_HITS_1", CommandId::DebugCriticalHits1},
        {"DEBUG_CRITICAL_HITS_2", CommandId::DebugCriticalHits2},
        {"DEBUG_CRITICAL_HITS_3", CommandId::DebugCriticalHits3},
        {"DEBUG_CRITICAL_HITS_4", CommandId::DebugCriticalHits4},
        {"DEBUG_CRITICAL_HITS_5", CommandId::DebugCriticalHits5},
        {"DEBUG_CRITICAL_HITS_6", CommandId::DebugCriticalHits6},
        {"DEBUG_CRITICAL_HITS_7", CommandId::DebugCriticalHits7},
        {"DEBUG_CRITICAL_HITS_8", CommandId::DebugCriticalHits8},
        {"DEBUG_CRITICAL_HITS_9", CommandId::DebugCriticalHits9},
        {"DEBUG_CRITICAL_HITS_0", CommandId::DebugCriticalHits0},
        {"SELECT_HEAD", CommandId::SelectHead},
        {"SELECT_RIGHT_TORSO", CommandId::SelectRightTorso},
        {"SELECT_CENTER_TORSO", CommandId::SelectCenterTorso},
        {"SELECT_LEFT_TORSO", CommandId::SelectLeftTorso},
        {"SELECT_RIGHT_ARM", CommandId::SelectRightArm},
        {"SELECT_LEFT_ARM", CommandId::SelectLeftArm},
        {"SELECT_RIGHT_LEG", CommandId::SelectRightLeg},
        {"SELECT_LEFT_LEG", CommandId::SelectLeftLeg},
        {"AI_0_MONO_OBJECTIVES", CommandId::Ai0MonoObjectives},
        {"AI_1_MONO_OBJECTIVES", CommandId::Ai1MonoObjectives},
        {"AI_2_MONO_OBJECTIVES", CommandId::Ai2MonoObjectives},
        {"AI_3_MONO_OBJECTIVES", CommandId::Ai3MonoObjectives},
        {"AI_4_MONO_OBJECTIVES", CommandId::Ai4MonoObjectives},
        {"AI_5_MONO_OBJECTIVES", CommandId::Ai5MonoObjectives},
        {"AI_6_MONO_OBJECTIVES", CommandId::Ai6MonoObjectives},
        {"AI_7_MONO_OBJECTIVES", CommandId::Ai7MonoObjectives},
        {"AI_8_MONO_OBJECTIVES", CommandId::Ai8MonoObjectives},
        {"AI_9_MONO_OBJECTIVES", CommandId::Ai9MonoObjectives},
        {"OBJECTIVES_OFF", CommandId::ObjectivesOff},
        {"NEXT_MONO_OBJECTIVE", CommandId::NextMonoObjective},
        {"PREV_MONO_OBJECTIVE", CommandId::PrevMonoObjective},
        {"FAIL_MONO_OBJECTIVE", CommandId::FailMonoObjective},
        {"SUCCEED_MONO_OBJECTIVE", CommandId::SucceedMonoObjective},
        {"TOGGLE_GP_TEXT_MAPS", CommandId::ToggleGpTextMaps},
        {"TOGGLE_GT_TEXT_MAPS", CommandId::ToggleGtTextMaps},
        {"TOGGLE_GS_TEXT_MAPS", CommandId::ToggleGsTextMaps},
        {"TOGGLE_TERRAIN_TEXT_MAPS", CommandId::ToggleTerrainTextMaps},
        {"GO_TURBO_CONTROL", CommandId::GoTurboControl},
        {"TOGGLE_MEM_INFO", CommandId::ToggleMemInfo},
        {"TOGGLE_CACHE_INFO", CommandId::ToggleCacheInfo},
        {"COLLISION_WIREFRAME", CommandId::CollisionWireframe},
        {"TOGGLE_FRAMERATE_MAIN", CommandId::ToggleFramerateMain},
        {"TOGGLE_RADAR_DAMAGE", CommandId::ToggleRadarDamage},
        {"TOGGLE_SCENE_INFO_MAIN", CommandId::ToggleSceneInfoMain},
        {"TOGGLE_EYE_POSITION_MAIN", CommandId::ToggleEyePositionMain},
        {"TOGGLE_VULNERABILITY", CommandId::ToggleVulnerability},
        {"TOGGLE_AMMO_LIMIT", CommandId::ToggleAmmoLimit},
        {"TOGGLE_SPLASH_DAMAGE", CommandId::ToggleSplashDamage},
        {"TOGGLE_COLLISION_DAMAGE", CommandId::ToggleCollisionDamage},
        {"TOGGLE_HEAT_TRACKING", CommandId::ToggleHeatTracking},
        {"TOGGLE_LOD_QUALITY", CommandId::ToggleLodQuality},
        {"DUMP_CACHE_ONCE", CommandId::DumpCacheOnce},
        {"DUMP_CACHE_REPEAT", CommandId::DumpCacheRepeat},
        {"TOGGLE_FRAMERATE", CommandId::ToggleFramerate},
        {"CRACK_MODE", CommandId::CrackMode},
        {"TOGGLE_EYE_POSITION", CommandId::ToggleEyePosition},
        {"TOGGLE_SCENE_INFO", CommandId::ToggleSceneInfo},
        {"TOGGLE_WIREFRAME", CommandId::ToggleWireframe},
        {"TOGGLE_PALETTE", CommandId::TogglePalette},
        {"ADD_WEAPON_TO_GROUP_1", CommandId::AddWeaponToGroup1},
        {"ADD_WEAPON_TO_GROUP_2", CommandId::AddWeaponToGroup2},
        {"ADD_WEAPON_TO_GROUP_3", CommandId::AddWeaponToGroup3},
        {"NEXT_WEAPON_GROUP", CommandId::NextWeaponGroup},
        {"FIRE_WEAPON_GROUP", CommandId::FireWeaponGroup},
        {"CREATE_NAVPOINT_TEST", CommandId::CreateNavpointTest},
        {"DELETE_NAVPOINT_TEST", CommandId::DeleteNavpointTest},
        {"TOGGLE_SAVE_FRAMES", CommandId::ToggleSaveFrames},
        {"PLAY_CURRENT_MIDI", CommandId::PlayCurrentMidi},
        {"PLAY_NEXT_MIDI", CommandId::PlayNextMidi},
        {"HACK_JETS", CommandId::HackJets},
        {"KILL_TARGETTED_MECH", CommandId::KillTargettedMech},
        {"INFRARED", CommandId::Infrared},
        {"ENHANCED_VISION", CommandId::EnhancedVision}
    };
    return table;
}

const std::unordered_map<std::string, std::uint16_t>& get_special_key_table() {
    static const std::unordered_map<std::string, std::uint16_t> table = {
        {"F1", 0x00b1},
        {"F2", 0x00b2},
        {"F3", 0x00b3},
        {"F4", 0x00b4},
        {"F5", 0x00b5},
        {"F6", 0x00b6},
        {"F7", 0x00b7},
        {"F8", 0x00b8},
        {"F9", 0x00b9},
        {"F10", 0x00ba},
        {"F11", 0x00bb},
        {"F12", 0x00bc},
        {"TAB", 0x0009},
        {"INSERT", 0x00c0},
        {"ESC", 0x001b},
        {"ESCAPE", 0x001b},
        {"BSP", 0x0008},
        {"BACKSPACE", 0x0008},
        {"ENTER", 0x000d},
        {"RETURN", 0x000d},
        {"PAUSE", 0x01ff},
        {"POUND", 0x0023},
        {"PLUS", 0x002b},
        {"GREY SLASH", 0x00ca},
        {"GREY ASTERICK", 0x00cb},
        {"GREY STAR", 0x00cb},
        {"GREY MINUS", 0x00cc},
        {"GREY PLUS", 0x00cd},
        {"SPACE", 0x0020}
    };
    return table;
}

bool is_analog_action(std::string_view act) {
    static const std::unordered_set<std::string_view> actions = {
        "torso_tilt",
        "torso_pan",
        "throttle",
        "legs_pan_delta",
        "pilot_tilt",
        "pilot_pan",
        "eyepoint_tilt",
        "eyepoint_pan_delta",
        "eyepoint_slide_delta",
        "track_distance_delta",
        "track_height_delta",
        "zoom_factor",
        "menu_item",
        "menu_value"
    };
    return actions.contains(act);
}

} // namespace

std::string_view command_to_string(CommandId id) {
    switch (id) {
        case CommandId::ResetInputs: return "RESET_INPUTS";
        case CommandId::MfdCycle: return "MFD_CYCLE";
        case CommandId::ToggleHtal: return "TOGGLE_HTAL";
        case CommandId::ToggleRearView: return "TOGGLE_REAR_VIEW";
        case CommandId::ToggleDownView: return "TOGGLE_DOWN_VIEW";
        case CommandId::ToggleWeaponDisplay: return "TOGGLE_WEAPON_DISPLAY";
        case CommandId::ToggleDamageDisplay: return "TOGGLE_DAMAGE_DISPLAY";
        case CommandId::ToggleTargetDisplay: return "TOGGLE_TARGET_DISPLAY";
        case CommandId::CockpitView: return "COCKPIT_VIEW";
        case CommandId::FreeeyeView: return "FREEEYE_VIEW";
        case CommandId::TrackView: return "TRACK_VIEW";
        case CommandId::TrackNext: return "TRACK_NEXT";
        case CommandId::TrackPrev: return "TRACK_PREV";
        case CommandId::OrdinanceView: return "ORDINANCE_VIEW";
        case CommandId::JumpDebugger: return "JUMP_DEBUGGER";
        case CommandId::RequestOrdinance: return "REQUEST_ORDINANCE";
        case CommandId::FeetToTorso: return "FEET_TO_TORSO";
        case CommandId::InspectTarget: return "INSPECT_TARGET";
        case CommandId::ToggleHud: return "TOGGLE_HUD";
        case CommandId::JettisonAmmo: return "JETTISON_AMMO";
        case CommandId::CockpitZoomIn: return "COCKPIT_ZOOM_IN";
        case CommandId::CockpitZoomOut: return "COCKPIT_ZOOM_OUT";
        case CommandId::CockpitResetZoom: return "COCKPIT_RESET_ZOOM";
        case CommandId::DecreaseThrottle: return "DECREASE_THROTTLE";
        case CommandId::IncreaseThrottle: return "INCREASE_THROTTLE";
        case CommandId::ThrottleStop: return "THROTTLE_STOP";
        case CommandId::Throttle2: return "THROTTLE_2";
        case CommandId::Throttle3: return "THROTTLE_3";
        case CommandId::Throttle4: return "THROTTLE_4";
        case CommandId::Throttle5: return "THROTTLE_5";
        case CommandId::Throttle6: return "THROTTLE_6";
        case CommandId::Throttle7: return "THROTTLE_7";
        case CommandId::Throttle8: return "THROTTLE_8";
        case CommandId::Throttle9: return "THROTTLE_9";
        case CommandId::ThrottleFull: return "THROTTLE_FULL";
        case CommandId::NextGamething: return "NEXT_GAMETHING";
        case CommandId::PrevGamething: return "PREV_GAMETHING";
        case CommandId::ResetGamething: return "RESET_GAMETHING";
        case CommandId::ResetTargetting: return "RESET_TARGETTING";
        case CommandId::NextNavpoint: return "NEXT_NAVPOINT";
        case CommandId::PrevNavpoint: return "PREV_NAVPOINT";
        case CommandId::ResetNavpoint: return "RESET_NAVPOINT";
        case CommandId::NextGamepiece: return "NEXT_GAMEPIECE";
        case CommandId::PrevGamepiece: return "PREV_GAMEPIECE";
        case CommandId::ResetGamepiece: return "RESET_GAMEPIECE";
        case CommandId::NextRadarMode: return "NEXT_RADAR_MODE";
        case CommandId::RadarZoomIn: return "RADAR_ZOOM_IN";
        case CommandId::RadarZoomOut: return "RADAR_ZOOM_OUT";
        case CommandId::RadarResetZoom: return "RADAR_RESET_ZOOM";
        case CommandId::RadarMapToggle: return "RADAR_MAP_TOGGLE";
        case CommandId::MainMenu: return "MAIN_MENU";
        case CommandId::UserMenu: return "USER_MENU";
        case CommandId::AllPtMenu: return "ALL_PT_MENU";
        case CommandId::Pt2Menu: return "PT_2_MENU";
        case CommandId::Pt3Menu: return "PT_3_MENU";
        case CommandId::HelpMenu: return "HELP_MENU";
        case CommandId::Eject: return "EJECT";
        case CommandId::ToggleAutoeject: return "TOGGLE_AUTOEJECT";
        case CommandId::StartupMech: return "STARTUP_MECH";
        case CommandId::ShutdownMech: return "SHUTDOWN_MECH";
        case CommandId::ReverseDirection: return "REVERSE_DIRECTION";
        case CommandId::OverrideShutdown: return "OVERRIDE_SHUTDOWN";
        case CommandId::DisplayObjectives: return "DISPLAY_OBJECTIVES";
        case CommandId::StarmateMenu: return "STARMATE_MENU";
        case CommandId::StarmateOneMenu: return "STARMATE_ONE_MENU";
        case CommandId::StarmateTwoMenu: return "STARMATE_TWO_MENU";
        case CommandId::StarmateThreeMenu: return "STARMATE_THREE_MENU";
        case CommandId::StarmateFourMenu: return "STARMATE_FOUR_MENU";
        case CommandId::StarmateFiveMenu: return "STARMATE_FIVE_MENU";
        case CommandId::StarmateSixMenu: return "STARMATE_SIX_MENU";
        case CommandId::StarmateSevenMenu: return "STARMATE_SEVEN_MENU";
        case CommandId::ToggleAutopilot: return "TOGGLE_AUTOPILOT";
        case CommandId::ToggleGroupFire: return "TOGGLE_GROUP_FIRE";
        case CommandId::NextTarget: return "NEXT_TARGET";
        case CommandId::PrevTarget: return "PREV_TARGET";
        case CommandId::ResetTarget: return "RESET_TARGET";
        case CommandId::TargetNearestEnemy: return "TARGET_NEAREST_ENEMY";
        case CommandId::TargetFriendly: return "TARGET_FRIENDLY";
        case CommandId::TargetAtReticle: return "TARGET_AT_RETICLE";
        case CommandId::TargetLastShot: return "TARGET_LAST_SHOT";
        case CommandId::NextObjective: return "NEXT_OBJECTIVE";
        case CommandId::PunchInAutoHdg: return "PUNCH_IN_AUTO_HDG";
        case CommandId::ToggleMasc: return "TOGGLE_MASC";
        case CommandId::SelfDestruct: return "SELF_DESTRUCT";
        case CommandId::PauseGame: return "PAUSE_GAME";
        case CommandId::ExitSim: return "EXIT_SIM";
        case CommandId::AboutBanner: return "ABOUT_BANNER";
        case CommandId::DumpGif: return "DUMP_GIF";
        case CommandId::DebugCriticalHits1: return "DEBUG_CRITICAL_HITS_1";
        case CommandId::DebugCriticalHits2: return "DEBUG_CRITICAL_HITS_2";
        case CommandId::DebugCriticalHits3: return "DEBUG_CRITICAL_HITS_3";
        case CommandId::DebugCriticalHits4: return "DEBUG_CRITICAL_HITS_4";
        case CommandId::DebugCriticalHits5: return "DEBUG_CRITICAL_HITS_5";
        case CommandId::DebugCriticalHits6: return "DEBUG_CRITICAL_HITS_6";
        case CommandId::DebugCriticalHits7: return "DEBUG_CRITICAL_HITS_7";
        case CommandId::DebugCriticalHits8: return "DEBUG_CRITICAL_HITS_8";
        case CommandId::DebugCriticalHits9: return "DEBUG_CRITICAL_HITS_9";
        case CommandId::DebugCriticalHits0: return "DEBUG_CRITICAL_HITS_0";
        case CommandId::SelectHead: return "SELECT_HEAD";
        case CommandId::SelectRightTorso: return "SELECT_RIGHT_TORSO";
        case CommandId::SelectCenterTorso: return "SELECT_CENTER_TORSO";
        case CommandId::SelectLeftTorso: return "SELECT_LEFT_TORSO";
        case CommandId::SelectRightArm: return "SELECT_RIGHT_ARM";
        case CommandId::SelectLeftArm: return "SELECT_LEFT_ARM";
        case CommandId::SelectRightLeg: return "SELECT_RIGHT_LEG";
        case CommandId::SelectLeftLeg: return "SELECT_LEFT_LEG";
        case CommandId::Ai0MonoObjectives: return "AI_0_MONO_OBJECTIVES";
        case CommandId::Ai1MonoObjectives: return "AI_1_MONO_OBJECTIVES";
        case CommandId::Ai2MonoObjectives: return "AI_2_MONO_OBJECTIVES";
        case CommandId::Ai3MonoObjectives: return "AI_3_MONO_OBJECTIVES";
        case CommandId::Ai4MonoObjectives: return "AI_4_MONO_OBJECTIVES";
        case CommandId::Ai5MonoObjectives: return "AI_5_MONO_OBJECTIVES";
        case CommandId::Ai6MonoObjectives: return "AI_6_MONO_OBJECTIVES";
        case CommandId::Ai7MonoObjectives: return "AI_7_MONO_OBJECTIVES";
        case CommandId::Ai8MonoObjectives: return "AI_8_MONO_OBJECTIVES";
        case CommandId::Ai9MonoObjectives: return "AI_9_MONO_OBJECTIVES";
        case CommandId::ObjectivesOff: return "OBJECTIVES_OFF";
        case CommandId::NextMonoObjective: return "NEXT_MONO_OBJECTIVE";
        case CommandId::PrevMonoObjective: return "PREV_MONO_OBJECTIVE";
        case CommandId::FailMonoObjective: return "FAIL_MONO_OBJECTIVE";
        case CommandId::SucceedMonoObjective: return "SUCCEED_MONO_OBJECTIVE";
        case CommandId::ToggleGpTextMaps: return "TOGGLE_GP_TEXT_MAPS";
        case CommandId::ToggleGtTextMaps: return "TOGGLE_GT_TEXT_MAPS";
        case CommandId::ToggleGsTextMaps: return "TOGGLE_GS_TEXT_MAPS";
        case CommandId::ToggleTerrainTextMaps: return "TOGGLE_TERRAIN_TEXT_MAPS";
        case CommandId::GoTurboControl: return "GO_TURBO_CONTROL";
        case CommandId::ToggleMemInfo: return "TOGGLE_MEM_INFO";
        case CommandId::ToggleCacheInfo: return "TOGGLE_CACHE_INFO";
        case CommandId::CollisionWireframe: return "COLLISION_WIREFRAME";
        case CommandId::ToggleFramerateMain: return "TOGGLE_FRAMERATE_MAIN";
        case CommandId::ToggleRadarDamage: return "TOGGLE_RADAR_DAMAGE";
        case CommandId::ToggleSceneInfoMain: return "TOGGLE_SCENE_INFO_MAIN";
        case CommandId::ToggleEyePositionMain: return "TOGGLE_EYE_POSITION_MAIN";
        case CommandId::ToggleVulnerability: return "TOGGLE_VULNERABILITY";
        case CommandId::ToggleAmmoLimit: return "TOGGLE_AMMO_LIMIT";
        case CommandId::ToggleSplashDamage: return "TOGGLE_SPLASH_DAMAGE";
        case CommandId::ToggleCollisionDamage: return "TOGGLE_COLLISION_DAMAGE";
        case CommandId::ToggleHeatTracking: return "TOGGLE_HEAT_TRACKING";
        case CommandId::ToggleLodQuality: return "TOGGLE_LOD_QUALITY";
        case CommandId::DumpCacheOnce: return "DUMP_CACHE_ONCE";
        case CommandId::DumpCacheRepeat: return "DUMP_CACHE_REPEAT";
        case CommandId::ToggleFramerate: return "TOGGLE_FRAMERATE";
        case CommandId::CrackMode: return "CRACK_MODE";
        case CommandId::ToggleEyePosition: return "TOGGLE_EYE_POSITION";
        case CommandId::ToggleSceneInfo: return "TOGGLE_SCENE_INFO";
        case CommandId::ToggleWireframe: return "TOGGLE_WIREFRAME";
        case CommandId::TogglePalette: return "TOGGLE_PALETTE";
        case CommandId::AddWeaponToGroup1: return "ADD_WEAPON_TO_GROUP_1";
        case CommandId::AddWeaponToGroup2: return "ADD_WEAPON_TO_GROUP_2";
        case CommandId::AddWeaponToGroup3: return "ADD_WEAPON_TO_GROUP_3";
        case CommandId::NextWeaponGroup: return "NEXT_WEAPON_GROUP";
        case CommandId::FireWeaponGroup: return "FIRE_WEAPON_GROUP";
        case CommandId::CreateNavpointTest: return "CREATE_NAVPOINT_TEST";
        case CommandId::DeleteNavpointTest: return "DELETE_NAVPOINT_TEST";
        case CommandId::ToggleSaveFrames: return "TOGGLE_SAVE_FRAMES";
        case CommandId::PlayCurrentMidi: return "PLAY_CURRENT_MIDI";
        case CommandId::PlayNextMidi: return "PLAY_NEXT_MIDI";
        case CommandId::HackJets: return "HACK_JETS";
        case CommandId::KillTargettedMech: return "KILL_TARGETTED_MECH";
        case CommandId::Infrared: return "INFRARED";
        case CommandId::EnhancedVision: return "ENHANCED_VISION";
        default: return "UNKNOWN";
    }
}

CommandId string_to_command(std::string_view name) {
    const auto& table = get_command_table();
    std::string upper_name = to_upper(name);
    auto it = table.find(upper_name);
    if (it != table.end()) return it->second;
    return CommandId::Unknown;
}

std::string KeyCombo::to_string() const {
    std::string result;
    if ((modifiers & KeyModifier::Ctrl) != KeyModifier::None) result += "CTRL+";
    if ((modifiers & KeyModifier::Alt) != KeyModifier::None) result += "ALT+";
    if ((modifiers & KeyModifier::Shift) != KeyModifier::None) result += "SHIFT+";
    result += key_name;
    return result;
}

KeyCombo KeyCombo::parse(std::string_view sequence) {
    KeyCombo combo;
    const auto& special_table = get_special_key_table();

    std::string seq_str(sequence);
    size_t start = 0;
    while (start < seq_str.size()) {
        size_t plus_pos = seq_str.find('+', start);
        std::string token;
        if (plus_pos == std::string::npos) {
            token = trim(seq_str.substr(start));
            start = seq_str.size();
        } else {
            token = trim(seq_str.substr(start, plus_pos - start));
            start = plus_pos + 1;
        }

        if (token.empty()) continue;

        std::string utok = to_upper(token);
        if (utok == "ALT") {
            combo.modifiers |= KeyModifier::Alt;
        } else if (utok == "CTRL" || utok == "CONTROL") {
            combo.modifiers |= KeyModifier::Ctrl;
        } else if (utok == "SHIFT") {
            combo.modifiers |= KeyModifier::Shift;
        } else {
            auto it = special_table.find(utok);
            if (it != special_table.end()) {
                combo.key_code = it->second;
                combo.key_name = token;
            } else {
                char ch = token[0];
                combo.key_code = static_cast<std::uint8_t>(std::tolower(static_cast<unsigned char>(ch)));
                combo.key_name = token;
            }
        }
    }
    return combo;
}

InputMap::InputMap() : keycode_table_(2048, CommandId::Unknown) {
    // Hardcoded MW2.DLL initialization (FUN_10038850): DAT_1018c218 (key 0x20) = 0x4f
    // and DAT_1018c369 (CTRL+q, 0x171) = 0x59.
    keycode_table_[0x0020] = CommandId::Spacebar;
    // CTRL+q (0x0171) -> ExitSim
    keycode_table_[0x0171] = CommandId::ExitSim;
}

InputMap InputMap::parse_gamekey_map(std::string_view content) {
    InputMap result;
    std::string text(content);
    std::istringstream stream(text);
    std::string line;

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        std::istringstream line_stream(trimmed);
        std::string cmd_str, key_str;
        if (line_stream >> cmd_str >> key_str) {
            CommandId cmd = string_to_command(cmd_str);
            if (cmd != CommandId::Unknown) {
                KeyCombo combo = KeyCombo::parse(key_str);
                result.bindings_[key_str] = cmd;
                result.bindings_[combo.to_string()] = cmd;

                std::uint16_t code = combo.full_code();
                if (code < result.keycode_table_.size()) {
                    result.keycode_table_[code] = cmd;
                }
            }
        }
    }
    return result;
}

InputMap InputMap::parse_input_map(std::string_view content) {
    InputMap result;
    std::string text(content);
    std::istringstream stream(text);
    std::string line;

    std::string current_action;
    bool in_block = false;
    std::vector<ControlCondition> current_conditions;

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        if (!in_block) {
            size_t brace = trimmed.find('{');
            if (brace != std::string::npos) {
                current_action = trim(trimmed.substr(0, brace));
                in_block = true;
                current_conditions.clear();
            } else {
                current_action = trimmed;
            }
        } else {
            if (trimmed == "}") {
                in_block = false;
                if (!current_action.empty()) {
                    bool is_analog = false;
                    if (is_analog_action(current_action) && current_conditions.size() == 1) {
                        const auto& c = current_conditions.front();
                        if (c.control == "Left/Right" || c.control == "Down/Up" ||
                            c.control.find("Axis") != std::string::npos) {
                            is_analog = true;
                        }
                    }

                    if (is_analog) {
                        AxisBinding axis;
                        axis.action = current_action;
                        axis.device = current_conditions.front().device;
                        axis.control = current_conditions.front().control;
                        axis.scale = current_conditions.front().required_pressed ? 1.0f : -1.0f;
                        result.axis_bindings_.push_back(axis);
                    } else {
                        DiscreteBinding disc;
                        disc.action = current_action;
                        disc.conditions = current_conditions;
                        result.discrete_bindings_.push_back(disc);

                        for (const auto& cond : current_conditions) {
                            if (cond.required_pressed) {
                                result.control_to_action_[cond.control] = current_action;
                                CommandId cmd = action_to_command(current_action);
                                if (cmd != CommandId::Unknown) {
                                    result.bindings_[cond.control] = cmd;
                                    KeyCombo combo = KeyCombo::parse(cond.control);
                                    std::uint16_t code = combo.full_code();
                                    if (code < result.keycode_table_.size()) {
                                        result.keycode_table_[code] = cmd;
                                    }
                                }
                            }
                        }
                    }
                }
                current_action.clear();
                current_conditions.clear();
            } else {
                std::istringstream cond_stream(trimmed);
                char sign = '+';
                std::string device, control;
                if (cond_stream >> sign >> device) {
                    std::string rest;
                    std::getline(cond_stream, rest);
                    control = trim(rest);

                    ControlCondition cond;
                    cond.required_pressed = (sign == '+');
                    cond.device = device;
                    cond.control = control;
                    current_conditions.push_back(cond);
                }
            }
        }
    }
    return result;
}

void InputMap::merge(const InputMap& other) {
    for (const auto& [k, v] : other.bindings_) {
        bindings_[k] = v;
    }
    for (size_t i = 0; i < other.keycode_table_.size(); ++i) {
        if (other.keycode_table_[i] != CommandId::Unknown) {
            keycode_table_[i] = other.keycode_table_[i];
        }
    }
    for (const auto& d : other.discrete_bindings_) {
        discrete_bindings_.push_back(d);
    }
    for (const auto& a : other.axis_bindings_) {
        axis_bindings_.push_back(a);
    }
    for (const auto& [c, a] : other.control_to_action_) {
        control_to_action_[c] = a;
    }
}

CommandId InputMap::lookup(std::string_view key_sequence) const {
    std::string key_str(key_sequence);
    auto it = bindings_.find(key_str);
    if (it != bindings_.end()) return it->second;

    KeyCombo combo = KeyCombo::parse(key_sequence);
    CommandId id = lookup(combo);
    if (id != CommandId::Unknown) return id;

    auto act_it = control_to_action_.find(key_str);
    if (act_it != control_to_action_.end()) {
        return action_to_command(act_it->second);
    }

    return CommandId::Unknown;
}

CommandId InputMap::lookup_keycode(std::uint16_t keycode) const {
    if (keycode < keycode_table_.size()) {
        return keycode_table_[keycode];
    }
    return CommandId::Unknown;
}

CommandId InputMap::lookup(const KeyCombo& combo) const {
    std::uint16_t code = combo.full_code();
    return lookup_keycode(code);
}

std::string InputMap::lookup_action(std::string_view control_name) const {
    auto it = control_to_action_.find(std::string(control_name));
    if (it != control_to_action_.end()) return it->second;
    return {};
}

bool InputMap::has_action_binding(std::string_view action) const {
    for (const auto& b : discrete_bindings_) {
        if (b.action == action) return true;
    }
    for (const auto& a : axis_bindings_) {
        if (a.action == action) return true;
    }
    return false;
}

std::vector<DiscreteBinding> InputMap::get_action_bindings(std::string_view action) const {
    std::vector<DiscreteBinding> result;
    for (const auto& b : discrete_bindings_) {
        if (b.action == action) result.push_back(b);
    }
    return result;
}

std::optional<AxisBinding> InputMap::get_axis_binding(std::string_view action) const {
    for (const auto& a : axis_bindings_) {
        if (a.action == action) return a;
    }
    return std::nullopt;
}

InputDispatcher::InputDispatcher() = default;

InputDispatcher::InputDispatcher(InputMap input_map)
    : input_map_(std::move(input_map)) {}

void InputDispatcher::set_input_map(InputMap input_map) {
    input_map_ = std::move(input_map);
}

std::string InputDispatcher::normalize_name(std::string_view str) const {
    return to_lower(trim(str));
}

void InputDispatcher::set_key_down(std::string_view key_name, bool down) {
    std::string key = "keyboard:" + normalize_name(key_name);
    if (down) {
        active_controls_.insert(key);
    } else {
        active_controls_.erase(key);
    }
}

void InputDispatcher::set_mouse_button(int button_index, bool down) {
    std::string name;
    switch (button_index) {
        case 0: name = "leftbtn"; break;
        case 1: name = "middlebtn"; break;
        case 2: name = "rightbtn"; break;
        default: name = "btn" + std::to_string(button_index); break;
    }
    set_mouse_button_name(name, down);
}

void InputDispatcher::set_mouse_button_name(std::string_view button_name, bool down) {
    std::string key = "mouse:" + normalize_name(button_name);
    if (down) {
        active_controls_.insert(key);
    } else {
        active_controls_.erase(key);
    }
}

void InputDispatcher::set_mouse_delta(float dx, float dy) {
    mouse_dx_ += dx;
    mouse_dy_ += dy;
}

void InputDispatcher::set_axis_value(std::string_view device, std::string_view axis_name, float value) {
    std::string key = normalize_name(device) + ":" + normalize_name(axis_name);
    axes_[key] = value;
}

bool InputDispatcher::is_control_down(std::string_view device, std::string_view control) const {
    std::string key = normalize_name(device) + ":" + normalize_name(control);
    return active_controls_.contains(key);
}

bool InputDispatcher::is_key_down(std::string_view key_name) const {
    return is_control_down("keyboard", key_name);
}

bool InputDispatcher::check_condition(const ControlCondition& cond) const {
    bool down = is_control_down(cond.device, cond.control);
    return cond.required_pressed ? down : !down;
}

bool InputDispatcher::is_action_active(std::string_view action_name) const {
    return current_active_actions_.contains(std::string(action_name));
}

void InputDispatcher::clear_triggered() {
    triggered_commands_.clear();
    triggered_actions_.clear();
}

void InputDispatcher::reset() {
    state_ = AnalogControlState{};
    active_controls_.clear();
    axes_.clear();
    mouse_dx_ = 0.0f;
    mouse_dy_ = 0.0f;
    previous_active_actions_.clear();
    current_active_actions_.clear();
    clear_triggered();
}

void InputDispatcher::dispatch_command(CommandId cmd) {
    if (cmd == CommandId::Unknown) return;

    triggered_commands_.push_back(cmd);

    // Apply immediate command effects on AnalogControlState
    switch (cmd) {
        // FUN_10036440: commands 0x1a..0x23 set throttle_set with (cmd - 0x1a) / 576,
        // where 1/64 is full, so THROTTLE_STOP..THROTTLE_FULL are 0/9..9/9.
        case CommandId::ThrottleStop: case CommandId::Throttle2: case CommandId::Throttle3:
        case CommandId::Throttle4: case CommandId::Throttle5: case CommandId::Throttle6:
        case CommandId::Throttle7: case CommandId::Throttle8: case CommandId::Throttle9:
        case CommandId::ThrottleFull:
            state_.throttle = static_cast<float>(static_cast<int>(cmd) - 0x1a) / 9.0f;
            break;
        case CommandId::InspectTarget: pending_.designate = true; break;          // 0x12 -> +0x3a
        case CommandId::ToggleGroupFire: pending_.toggle_group_fire = true; break; // 0x4b -> +0x2c
        case CommandId::AddWeaponToGroup1: pending_.add_to_group = 0; break;       // 0x97
        case CommandId::AddWeaponToGroup2: pending_.add_to_group = 1; break;       // 0x98
        case CommandId::AddWeaponToGroup3: pending_.add_to_group = 2; break;       // 0x99
        case CommandId::NextWeaponGroup: pending_.cycle_group = true; break;       // 0x9a -> +0x2b
        case CommandId::FireWeaponGroup: pending_.fire_weapon_group = true; break; // 0x9b -> +0x27
        case CommandId::ReverseDirection: state_.throttle = -state_.throttle; break;
        case CommandId::ResetInputs:
            state_.throttle = 0.0f;
            state_.rudder = 0.0f;
            state_.torso_yaw = 0.0f;
            state_.torso_pitch = 0.0f;
            break;
        case CommandId::FeetToTorso:
            state_.torso_yaw = 0.0f;
            break;
        default:
            break;
    }

    for (const auto& cb : command_callbacks_) {
        cb(cmd);
    }
}

bool InputDispatcher::dispatch_key(std::string_view key_sequence) {
    CommandId cmd = input_map_.lookup(key_sequence);
    if (cmd != CommandId::Unknown) {
        dispatch_command(cmd);
        return true;
    }
    std::string act = input_map_.lookup_action(key_sequence);
    if (!act.empty()) {
        triggered_actions_.push_back(act);
        for (const auto& cb : action_callbacks_) {
            cb(act);
        }
        CommandId act_cmd = action_to_command(act);
        if (act_cmd != CommandId::Unknown) {
            dispatch_command(act_cmd);
        }
        return true;
    }
    return false;
}

void InputDispatcher::update(float dt) {
    clear_triggered();
    current_active_actions_.clear();

    // 1. Evaluate discrete cockpit bindings from INPUT.MAP
    for (const auto& binding : input_map_.discrete_bindings()) {
        bool all_met = true;
        for (const auto& cond : binding.conditions) {
            if (!check_condition(cond)) {
                all_met = false;
                break;
            }
        }
        if (all_met) {
            current_active_actions_.insert(binding.action);
        }
    }

    // 2. Rising-edge trigger events for discrete actions
    for (const auto& act : current_active_actions_) {
        if (!previous_active_actions_.contains(act)) {
            triggered_actions_.push_back(act);
            for (const auto& cb : action_callbacks_) {
                cb(act);
            }
            CommandId cmd = action_to_command(act);
            if (cmd != CommandId::Unknown) {
                dispatch_command(cmd);
            }
        }
    }

    // 3. Update AnalogControlState from discrete cockpit actions
    if (is_action_active("throttle_plus")) {
        state_.throttle = std::min(1.0f, state_.throttle + throttle_rate_ * dt);
    }
    if (is_action_active("throttle_minus")) {
        state_.throttle = std::max(-1.0f, state_.throttle - throttle_rate_ * dt);
    }

    bool steer_left = is_action_active("legs_pan_minus");
    bool steer_right = is_action_active("legs_pan_plus");
    if (steer_left && !steer_right) {
        state_.rudder = -1.0f;
    } else if (steer_right && !steer_left) {
        state_.rudder = 1.0f;
    } else {
        state_.rudder = 0.0f;
    }

    if (is_action_active("torso_pan_reset")) {
        state_.torso_yaw = 0.0f;
    } else {
        if (is_action_active("torso_pan_minus")) {
            state_.torso_yaw = std::max(-1.0f, state_.torso_yaw - torso_rate_ * dt);
        }
        if (is_action_active("torso_pan_plus")) {
            state_.torso_yaw = std::min(1.0f, state_.torso_yaw + torso_rate_ * dt);
        }
    }

    if (is_action_active("torso_tilt_reset")) {
        state_.torso_pitch = 0.0f;
    } else {
        if (is_action_active("torso_tilt_plus")) {
            state_.torso_pitch = std::min(1.0f, state_.torso_pitch + torso_rate_ * dt);
        }
        if (is_action_active("torso_tilt_minus")) {
            state_.torso_pitch = std::max(-1.0f, state_.torso_pitch - torso_rate_ * dt);
        }
    }

    // Action table 0x1018a850: type-1 actions are held bytes, type-2 actions pulse on
    // their rising edge. GAMEKEY pulses dispatched since the last update are merged.
    const auto pressed = [&](std::string_view action) {
        const std::string name(action);
        return current_active_actions_.contains(name) && !previous_active_actions_.contains(name);
    };
    state_.fire_primary = is_action_active("weapon_fire");
    state_.fire_weapon_group = is_action_active("weapon_fire_group") || pending_.fire_weapon_group;
    state_.fire_group[0] = is_action_active("weapon_fire_group_1");
    state_.fire_group[1] = is_action_active("weapon_fire_group_2");
    state_.fire_group[2] = is_action_active("weapon_fire_group_3");
    state_.weapon_cycle = pressed("weapon_cycle");
    state_.cycle_group = pressed("weapon_cycle_group") || pending_.cycle_group;
    state_.toggle_group_fire = pressed("toggle_group_fire") || pending_.toggle_group_fire;
    state_.designate = pressed("inspect_target") || pending_.designate;
    state_.add_to_group = pending_.add_to_group;
    pending_ = {};

    state_.jet_forward = is_action_active("jumpjet_fire_forward");
    state_.jet_backward = is_action_active("jumpjet_fire_backward");
    state_.jet_left = is_action_active("jumpjet_fire_left");
    state_.jet_right = is_action_active("jumpjet_fire_right");
    state_.jumpjets = is_action_active("jumpjet_enabled") || state_.jet_forward ||
                      state_.jet_backward || state_.jet_left || state_.jet_right;

    // 4. Update analog axes (mouse, joystick)
    for (const auto& axis : input_map_.axis_bindings()) {
        std::string dev_ctrl = normalize_name(axis.device) + ":" + normalize_name(axis.control);

        if (axis.device == "mouse") {
            if (axis.control == "Left/Right") {
                state_.torso_yaw = std::clamp(
                    state_.torso_yaw + mouse_dx_ * mouse_sensitivity_ * axis.scale,
                    -1.0f, 1.0f);
            } else if (axis.control == "Down/Up") {
                state_.torso_pitch = std::clamp(
                    state_.torso_pitch + mouse_dy_ * mouse_sensitivity_ * axis.scale,
                    -1.0f, 1.0f);
            }
        } else {
            auto it = axes_.find(dev_ctrl);
            if (it != axes_.end()) {
                float val = it->second * axis.scale;
                if (axis.action == "throttle") {
                    state_.throttle = std::clamp(val, -1.0f, 1.0f);
                } else if (axis.action == "legs_pan_delta") {
                    state_.rudder = std::clamp(val, -1.0f, 1.0f);
                } else if (axis.action == "torso_pan") {
                    state_.torso_yaw = std::clamp(val, -1.0f, 1.0f);
                } else if (axis.action == "torso_tilt") {
                    state_.torso_pitch = std::clamp(val, -1.0f, 1.0f);
                }
            }
        }
    }

    // Reset transient mouse deltas
    mouse_dx_ = 0.0f;
    mouse_dy_ = 0.0f;

    previous_active_actions_ = current_active_actions_;
}

} // namespace mech2
