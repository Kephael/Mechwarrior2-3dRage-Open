#include "mech2/ai.hpp"
#include "mech2/collision.hpp"
#include "mech2/combat.hpp"
#include "mech2/native_damage.hpp"
#include "mech2/movement.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>

namespace mech2 {

namespace {

constexpr float kPi = static_cast<float>(std::numbers::pi);
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kSlabEpsilon = 1.0e-6f; // matches 0x1017b0c4 in FUN_1000b9a0

std::uint16_t u16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size()) {
        throw std::runtime_error("AI buffer overrun reading uint16");
    }
    return static_cast<std::uint16_t>(
        data[offset] | (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

std::int16_t s16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    return std::bit_cast<std::int16_t>(u16_le(data, offset));
}

AitStateRule read_ait_rule(std::span<const std::uint8_t> data, std::size_t offset) {
    AitStateRule rule;
    rule.condition_type = u16_le(data, offset);
    rule.sub_condition = u16_le(data, offset + 2);
    rule.param0 = s16_le(data, offset + 4);
    rule.param1 = s16_le(data, offset + 6);
    rule.next_ait_index = s16_le(data, offset + 8);
    rule.next_state_id = u16_le(data, offset + 10);
    return rule;
}

std::string trim_copy(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::vector<std::string> split_char(std::string_view sv, char delim) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos <= sv.size()) {
        const auto next = sv.find(delim, pos);
        if (next == std::string_view::npos) {
            out.push_back(trim_copy(sv.substr(pos)));
            break;
        }
        out.push_back(trim_copy(sv.substr(pos, next - pos)));
        pos = next + 1;
    }
    return out;
}

bool iequals_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::int32_t parse_int32(const std::string& s) {
    if (s.empty()) throw std::runtime_error("Empty integer token in TSK descriptor");
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != '\0') {
        throw std::runtime_error("Invalid integer token in TSK descriptor: " + s);
    }
    return static_cast<std::int32_t>(v);
}

float parse_float32(const std::string& s) {
    if (s.empty()) throw std::runtime_error("Empty float token in TSK descriptor");
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0') {
        throw std::runtime_error("Invalid float token in TSK descriptor: " + s);
    }
    return v;
}

float wrap_degrees_360(float deg) noexcept {
    deg = std::fmod(deg, 360.0f);
    if (deg < 0.0f) deg += 360.0f;
    return deg;
}

float shortest_angle_diff_deg(float from_deg, float to_deg) noexcept {
    float diff = std::fmod(to_deg - from_deg + 540.0f, 360.0f) - 180.0f;
    if (diff < -180.0f) diff += 360.0f;
    return diff;
}

// Single-axis slab intersection helper matching FUN_1000b9a0 (VA 0x1000b9a0)
bool intersect_slab_1d(float origin,
                       float dir,
                       float slab_min,
                       float slab_max,
                       float& out_t_near,
                       float& out_t_far) noexcept {
    if (std::fabs(dir) < kSlabEpsilon) {
        if (origin < slab_min || origin > slab_max) {
            return false;
        }
        // Matches 0xff7fc99e (-3.4e38f) and 0x7f7fc99e (+3.4e38f) in FUN_1000b9a0
        out_t_near = -3.4000000e38f;
        out_t_far = +3.4000000e38f;
        return true;
    }

    float t1 = (slab_min - origin) / dir;
    float t2 = (slab_max - origin) / dir;
    if (t1 > t2) {
        std::swap(t1, t2);
    }
    out_t_near = t1;
    out_t_far = t2;
    return true;
}

} // namespace

// ============================================================================
// 1. AI Decision Tables (.AIT)
// ============================================================================

const AitStateBlock* AitTable::find_state(std::uint16_t state_id) const noexcept {
    for (const auto& s : states) {
        if (s.state_id == state_id) {
            return &s;
        }
    }
    return nullptr;
}

AitTable parse_ait_table(std::span<const std::byte> data, std::string name) {
    std::span<const std::uint8_t> u8_span(
        reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    return parse_ait_table(u8_span, std::move(name));
}

AitTable parse_ait_table(std::span<const std::uint8_t> data, std::string name) {
    if (data.size() < 2) {
        throw std::runtime_error("AIT table buffer smaller than 2-byte header");
    }

    AitTable table;
    table.name = std::move(name);
    table.raw_byte_size = data.size();
    table.state_count = u16_le(data, 0);

    const std::size_t header_end = 2 + static_cast<std::size_t>(table.state_count) * 4;
    if (header_end > data.size()) {
        throw std::runtime_error("AIT state header table exceeds buffer size");
    }

    table.states.reserve(table.state_count);
    std::size_t total_active_rules = 0;
    for (std::uint16_t i = 0; i < table.state_count; ++i) {
        const std::size_t hdr_off = 2 + static_cast<std::size_t>(i) * 4;
        AitStateBlock block;
        block.state_id = u16_le(data, hdr_off);
        block.rule_count = u16_le(data, hdr_off + 2);
        total_active_rules += block.rule_count;
        table.states.push_back(std::move(block));
    }

    // Verify FUN_100123a0 rule offset calculation: 2 + state_count * 4 + prior_rules * 12
    const std::size_t active_end = header_end + total_active_rules * 12;
    if (active_end > data.size()) {
        throw std::runtime_error("AIT active rule blocks exceed buffer size");
    }

    std::size_t cursor = header_end;
    for (auto& block : table.states) {
        block.rules.reserve(block.rule_count);
        for (std::uint16_t r = 0; r < block.rule_count; ++r) {
            block.rules.push_back(read_ait_rule(data, cursor));
            cursor += 12;
        }
    }

    // Parse any trailing 12-byte rules left in the compiler buffer
    while (cursor + 12 <= data.size()) {
        table.trailing_rules.push_back(read_ait_rule(data, cursor));
        cursor += 12;
    }

    if (cursor < data.size()) {
        table.trailing_slack.assign(data.begin() + static_cast<std::ptrdiff_t>(cursor), data.end());
    }

    return table;
}

std::vector<AitTable> load_all_ait_tables(const PrjArchive& archive) {
    std::vector<AitTable> tables;
    for (const auto& entry : archive.entries()) {
        if (entry.category == "AIT") {
            auto table = parse_ait_table(archive.data(entry), entry.name);
            table.id = entry.id;
            tables.push_back(std::move(table));
        }
    }
    return tables;
}

// ============================================================================
// 2. BWD Scene Task (TSK) Chunk Parser & Executor
// ============================================================================

SceneTask parse_tsk_chunk(std::span<const std::byte> payload) {
    std::span<const std::uint8_t> u8_span(
        reinterpret_cast<const std::uint8_t*>(payload.data()), payload.size());
    return parse_tsk_chunk(u8_span);
}

SceneTask parse_tsk_chunk(std::span<const std::uint8_t> payload) {
    std::size_t offset = 0;
    // Allow either raw TSK payload or 8-byte BWD chunk header ("TSK\0" + uint32 size)
    if (payload.size() >= 14 &&
        payload[0] == 'T' && payload[1] == 'S' && payload[2] == 'K' && payload[3] == '\0') {
        offset = 8;
    }

    if (payload.size() < offset + 6) {
        throw std::runtime_error("TSK chunk payload smaller than 6-byte header");
    }

    const std::uint16_t raw_type = u16_le(payload, offset);
    if (raw_type > 5) {
        throw std::runtime_error("Unsupported TSK task_type: " + std::to_string(raw_type));
    }

    SceneTask task;
    task.type = static_cast<SceneTaskType>(raw_type);
    task.param1 = u16_le(payload, offset + 2);
    task.param2 = u16_le(payload, offset + 4);

    for (std::size_t i = offset + 6; i < payload.size() && payload[i] != 0; ++i) {
        task.raw_descriptor.push_back(static_cast<char>(payload[i]));
    }

    const auto semi_pos = task.raw_descriptor.find(';');
    if (semi_pos == std::string::npos) {
        throw std::runtime_error("TSK descriptor missing ';' separator: " + task.raw_descriptor);
    }

    task.object_id = parse_int32(trim_copy(std::string_view(task.raw_descriptor).substr(0, semi_pos)));
    const auto args = split_char(std::string_view(task.raw_descriptor).substr(semi_pos + 1), ',');

    switch (task.type) {
        case SceneTaskType::EulerRotation: {
            // FUN_1000ef60: "<obj_id>;<rx>,<ry>,<rz>,<period_sec>"
            if (args.size() != 4) {
                throw std::runtime_error("TSK Type 0 requires 4 arguments: " + task.raw_descriptor);
            }
            task.rotation_degrees.x = parse_float32(args[0]);
            task.rotation_degrees.y = parse_float32(args[1]);
            task.rotation_degrees.z = parse_float32(args[2]);
            task.period_seconds = parse_float32(args[3]);
            break;
        }
        case SceneTaskType::RepresentationCycling: {
            // FUN_1000edc0: "<obj_id>;<rep0>,<rep1>,..." (up to 16 int16 representation IDs)
            if (args.empty() || args.size() > 16) {
                throw std::runtime_error("TSK Type 1 requires 1..16 representation IDs: " + task.raw_descriptor);
            }
            task.representation_ids.reserve(args.size());
            for (const auto& a : args) {
                task.representation_ids.push_back(static_cast<std::int16_t>(parse_int32(a)));
            }
            break;
        }
        case SceneTaskType::CircularOrbitSweep: {
            // FUN_1000f130: "<obj_id>;<radius>,<period_sec>,<flag1>[,<flag2>]"
            if (args.size() < 3 || args.size() > 4) {
                throw std::runtime_error("TSK Type 2 requires 3 or 4 arguments: " + task.raw_descriptor);
            }
            task.orbit_radius = parse_float32(args[0]);
            task.period_seconds = parse_float32(args[1]);
            task.orbit_flag1 = parse_int32(args[2]);
            task.orbit_flag2 = (args.size() >= 4) ? parse_int32(args[3]) : 0;
            break;
        }
        case SceneTaskType::KeyframeAnimation: {
            // FUN_1000e5b0: "<obj_id>;<anim_id>,<flags>,<track_idx>"
            if (args.size() < 2 || args.size() > 3) {
                throw std::runtime_error("TSK Type 3 requires 2 or 3 arguments: " + task.raw_descriptor);
            }
            task.anim_id = parse_int32(args[0]);
            task.anim_flags = parse_int32(args[1]);
            task.track_index = (args.size() >= 3) ? parse_int32(args[2]) : 0;
            break;
        }
        case SceneTaskType::PositionalSound: {
            // FUN_1000f370: "<obj_id>;<max_dist>,<sound_name>[,<loop_flag>]"
            if (args.size() < 2 || args.size() > 3) {
                throw std::runtime_error("TSK Type 4 requires 2 or 3 arguments: " + task.raw_descriptor);
            }
            task.max_sound_distance = parse_float32(args[0]);
            task.sound_name = args[1];
            task.sound_loop = (args.size() >= 3) ? (parse_int32(args[2]) != 0) : false;
            break;
        }
        case SceneTaskType::SplinePathFollower: {
            // FUN_1000f4f0: "<obj_id>;<loop_mode>,<rotate_mode>,<path_name>"
            if (args.size() != 3) {
                throw std::runtime_error("TSK Type 5 requires 3 arguments: " + task.raw_descriptor);
            }
            if (iequals_ascii(args[0], "oneshot")) {
                task.spline_loop_mode = SplineLoopMode::OneShot;
            } else if (iequals_ascii(args[0], "loop")) {
                task.spline_loop_mode = SplineLoopMode::Loop;
            } else if (iequals_ascii(args[0], "repeat")) {
                task.spline_loop_mode = SplineLoopMode::Repeat;
            } else {
                throw std::runtime_error("Unknown spline loop mode: " + args[0]);
            }

            if (iequals_ascii(args[1], "rotate")) {
                task.spline_rotate = true;
            } else if (iequals_ascii(args[1], "norotate")) {
                task.spline_rotate = false;
            } else {
                throw std::runtime_error("Unknown spline rotate mode: " + args[1]);
            }
            task.path_name = args[2];
            break;
        }
    }

    return task;
}

std::vector<SceneTask> extract_bwd_scene_tasks(const BwdDocument& chunks) {
    std::vector<SceneTask> tasks;
    for (const auto& chunk : chunks) {
        if (chunk.tag == "TSK") {
            tasks.push_back(parse_tsk_chunk(chunk.payload));
        }
    }
    return tasks;
}

std::vector<SceneTask> extract_bwd_scene_tasks(std::span<const std::uint8_t> bwd_bytes) {
    return extract_bwd_scene_tasks(parse_bwd(bwd_bytes));
}

void SceneTaskRunner::load_tasks(std::vector<SceneTask> tasks) {
    tasks_.clear();
    task_timers_.clear();
    object_states_.clear();
    sound_cues_.clear();

    for (auto& t : tasks) {
        add_task(std::move(t));
    }
}

void SceneTaskRunner::add_task(SceneTask task) {
    auto& state = get_or_create_state(task.object_id);
    if (task.type == SceneTaskType::RepresentationCycling && !task.representation_ids.empty()) {
        state.active_representation = task.representation_ids.front();
    } else if (task.type == SceneTaskType::KeyframeAnimation) {
        state.keyframe_is_angular = (task.track_index >= 3);
    }
    tasks_.push_back(std::move(task));
    task_timers_.push_back(0.0f);
}

void SceneTaskRunner::set_object_base_position(std::int32_t object_id, math::Vec3 pos) {
    auto& state = get_or_create_state(object_id);
    state.position = pos;
}

SceneObjectTaskState& SceneTaskRunner::get_or_create_state(std::int32_t object_id) {
    for (auto& st : object_states_) {
        if (st.object_id == object_id) {
            return st;
        }
    }
    SceneObjectTaskState st;
    st.object_id = object_id;
    object_states_.push_back(st);
    return object_states_.back();
}

const SceneObjectTaskState* SceneTaskRunner::find_object_state(std::int32_t object_id) const noexcept {
    for (const auto& st : object_states_) {
        if (st.object_id == object_id) {
            return &st;
        }
    }
    return nullptr;
}

void SceneTaskRunner::bind_paths(std::span<const PtblPath> paths) {
    bound_paths_ = paths;
}

void SceneTaskRunner::add_path(PtblPath path) {
    paths_.push_back(std::move(path));
}

const PtblPath* SceneTaskRunner::find_path(std::string_view name) const noexcept {
    for (const auto& p : bound_paths_) {
        if (iequals_ascii(p.name, name)) {
            return &p;
        }
    }
    for (const auto& p : paths_) {
        if (iequals_ascii(p.name, name)) {
            return &p;
        }
    }
    return nullptr;
}

void SceneTaskRunner::step(float dt_seconds, math::Vec3 listener_pos) {
    if (dt_seconds <= 0.0f) return;

    sound_cues_.clear();

    for (std::size_t i = 0; i < tasks_.size(); ++i) {
        const auto& task = tasks_[i];
        task_timers_[i] += dt_seconds;
        const float elapsed = task_timers_[i];
        auto& st = get_or_create_state(task.object_id);

        switch (task.type) {
            case SceneTaskType::EulerRotation: {
                // FUN_1000ef60: angular rates over period_sec * 181.0f ticks
                if (std::fabs(task.period_seconds) > 1.0e-5f) {
                    const float inv_period = 1.0f / task.period_seconds;
                    st.euler_angles_deg.x = wrap_degrees_360(
                        st.euler_angles_deg.x + task.rotation_degrees.x * inv_period * dt_seconds);
                    st.euler_angles_deg.y = wrap_degrees_360(
                        st.euler_angles_deg.y + task.rotation_degrees.y * inv_period * dt_seconds);
                    st.euler_angles_deg.z = wrap_degrees_360(
                        st.euler_angles_deg.z + task.rotation_degrees.z * inv_period * dt_seconds);
                }
                break;
            }
            case SceneTaskType::RepresentationCycling: {
                // FUN_1000edc0: cycles representation IDs every param1 ticks (at 181 ticks/sec)
                if (!task.representation_ids.empty()) {
                    const float ticks_per_step = std::max(1.0f, static_cast<float>(task.param1));
                    const float total_ticks = elapsed * kTicksPerSecond;
                    const std::size_t idx = static_cast<std::size_t>(total_ticks / ticks_per_step) %
                                            task.representation_ids.size();
                    st.active_representation = task.representation_ids[idx];
                }
                break;
            }
            case SceneTaskType::CircularOrbitSweep: {
                // FUN_1000f130: angular_vel = 360.0f / period_sec, tangential = (radius * 2 * pi) / period_sec
                if (std::fabs(task.period_seconds) > 1.0e-5f) {
                    const float angular_vel_deg = 360.0f / task.period_seconds;
                    st.tangential_speed = (task.orbit_radius * 2.0f * kPi) / std::fabs(task.period_seconds);
                    st.orbit_angle_deg = wrap_degrees_360(st.orbit_angle_deg + angular_vel_deg * dt_seconds);
                    const float rad = st.orbit_angle_deg * kDegToRad;
                    st.position.x = std::cos(rad) * task.orbit_radius;
                    st.position.z = std::sin(rad) * task.orbit_radius;
                    if (task.orbit_flag1 != 0) {
                        st.euler_angles_deg.y = st.orbit_angle_deg;
                    }
                }
                break;
            }
            case SceneTaskType::KeyframeAnimation: {
                // FUN_1000e5b0: advances linear (<3) or angular (>=3) keyframe track
                st.keyframe_is_angular = (task.track_index >= 3);
                st.keyframe_cursor += dt_seconds * 30.0f; // 30 fps keyframe advance
                if (st.keyframe_is_angular) {
                    st.euler_angles_deg.y = wrap_degrees_360(st.keyframe_cursor);
                } else {
                    st.position.y += dt_seconds;
                }
                break;
            }
            case SceneTaskType::PositionalSound: {
                // FUN_1000f370 & FUN_10031ac0: 3D distance attenuation up to max_dist
                const float dx = st.position.x - listener_pos.x;
                const float dy = st.position.y - listener_pos.y;
                const float dz = st.position.z - listener_pos.z;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                float vol = 0.0f;
                if (task.max_sound_distance > 0.0f && dist < task.max_sound_distance) {
                    vol = std::clamp(1.0f - (dist / task.max_sound_distance), 0.0f, 1.0f);
                }
                sound_cues_.push_back(ActiveSoundCue3d{
                    task.object_id,
                    task.sound_name,
                    task.max_sound_distance,
                    dist,
                    vol,
                    task.sound_loop
                });
                break;
            }
            case SceneTaskType::SplinePathFollower: {
                // FUN_1000f4f0 / FUN_1000f863: piecewise linear path follower driven by PTBL control points
                const auto* path = find_path(task.path_name);
                if (path && !path->points.empty()) {
                    const auto& pts = path->points;
                    if (pts.size() == 1) {
                        st.position = {pts[0].x, pts[0].y, pts[0].z};
                        if (!task.spline_rotate) {
                            st.euler_angles_deg = {pts[0].rx, pts[0].ry, pts[0].rz};
                        }
                        st.spline_progress = 1.0f;
                        st.spline_finished = true;
                        break;
                    }

                    // Total duration in ticks across all segments:
                    // In FUN_1000f863, segment i duration is in pts[i].param (at 181.0 ticks/sec).
                    float total_ticks = 0.0f;
                    for (std::size_t seg = 0; seg + 1 < pts.size(); ++seg) {
                        total_ticks += std::max(1.0f, pts[seg].param);
                    }

                    float elapsed_ticks = elapsed * kTicksPerSecond;

                    if (task.spline_loop_mode == SplineLoopMode::OneShot) {
                        if (total_ticks > 0.0f && elapsed_ticks >= total_ticks) {
                            st.spline_progress = 1.0f;
                            st.spline_finished = true;
                            const auto& last = pts.back();
                            st.position = {last.x, last.y, last.z};
                            if (!task.spline_rotate) {
                                st.euler_angles_deg = {last.rx, last.ry, last.rz};
                            }
                            break;
                        }
                        st.spline_finished = false;
                        st.spline_progress = (total_ticks > 0.0f) ? std::clamp(elapsed_ticks / total_ticks, 0.0f, 1.0f) : 1.0f;
                    } else {
                        // Loop / Repeat: wrap elapsed_ticks modulo total_ticks
                        if (total_ticks > 0.0f) {
                            elapsed_ticks = std::fmod(elapsed_ticks, total_ticks);
                            if (elapsed_ticks < 0.0f) elapsed_ticks += total_ticks;
                            st.spline_progress = elapsed_ticks / total_ticks;
                        } else {
                            st.spline_progress = 0.0f;
                        }
                        st.spline_finished = false;
                    }

                    // Locate active segment [seg, seg + 1]
                    float accum_ticks = 0.0f;
                    for (std::size_t seg = 0; seg + 1 < pts.size(); ++seg) {
                        const float seg_dur = std::max(1.0f, pts[seg].param);
                        if (accum_ticks + seg_dur >= elapsed_ticks || seg + 2 == pts.size()) {
                            const float u = std::clamp((elapsed_ticks - accum_ticks) / seg_dur, 0.0f, 1.0f);
                            const auto& p0 = pts[seg];
                            const auto& p1 = pts[seg + 1];

                            // Linear position interpolation (FUN_1000fa27 - FUN_1000fa76)
                            st.position.x = p0.x + u * (p1.x - p0.x);
                            st.position.y = p0.y + u * (p1.y - p0.y);
                            st.position.z = p0.z + u * (p1.z - p0.z);

                            if (task.spline_rotate) {
                                // FUN_1000fac0: heading yaw from movement vector atan2(dx, dz)
                                const float dx = p1.x - p0.x;
                                const float dz = p1.z - p0.z;
                                if (std::fabs(dx) > 1.0e-4f || std::fabs(dz) > 1.0e-4f) {
                                    const float heading_deg = std::atan2(dx, dz) * kRadToDeg;
                                    st.euler_angles_deg.y = wrap_degrees_360(heading_deg);
                                }
                            } else {
                                // FUN_1000fa79 - FUN_1000fa95: interpolate Euler angles
                                st.euler_angles_deg.x = p0.rx + u * (p1.rx - p0.rx);
                                const float dy = shortest_angle_diff_deg(p0.ry, p1.ry);
                                st.euler_angles_deg.y = wrap_degrees_360(p0.ry + u * dy);
                                st.euler_angles_deg.z = p0.rz + u * (p1.rz - p0.rz);
                            }
                            break;
                        }
                        accum_ticks += seg_dur;
                    }
                } else {
                    // Fallback when no PTBL path is bound (preserves baseline normalized progress)
                    constexpr float kDefaultSplineDuration = 10.0f;
                    const float raw_u = elapsed / kDefaultSplineDuration;
                    if (task.spline_loop_mode == SplineLoopMode::OneShot) {
                        st.spline_progress = std::clamp(raw_u, 0.0f, 1.0f);
                        st.spline_finished = (raw_u >= 1.0f);
                    } else {
                        st.spline_progress = raw_u - std::floor(raw_u);
                        st.spline_finished = false;
                    }
                    if (task.spline_rotate) {
                        st.euler_angles_deg.y = wrap_degrees_360(st.spline_progress * 360.0f);
                    }
                }
                break;
            }
        }
    }
}

// ============================================================================
// 3. 3D Ray-AABB Hit Detection & BattleTech 11-Zone Armor / 8-Zone Structure
// ============================================================================

RayHitResult intersect_ray_aabb(const Ray3d& ray, const Aabb3d& box) noexcept {
    RayHitResult result{};

    float t_min = 0.0f;
    float t_max = 0.0f;
    if (!intersect_slab_1d(ray.origin.x, ray.direction.x, box.min.x, box.max.x, t_min, t_max)) {
        return result;
    }

    int hit_axis = 0; // 0 = X

    float ty_min = 0.0f;
    float ty_max = 0.0f;
    if (!intersect_slab_1d(ray.origin.y, ray.direction.y, box.min.y, box.max.y, ty_min, ty_max)) {
        return result;
    }
    if (ty_min > t_min) {
        t_min = ty_min;
        hit_axis = 1; // 1 = Y
    }
    if (ty_max < t_max) {
        t_max = ty_max;
    }

    float tz_min = 0.0f;
    float tz_max = 0.0f;
    if (!intersect_slab_1d(ray.origin.z, ray.direction.z, box.min.z, box.max.z, tz_min, tz_max)) {
        return result;
    }
    if (tz_min > t_min) {
        t_min = tz_min;
        hit_axis = 2; // 2 = Z
    }
    if (tz_max < t_max) {
        t_max = tz_max;
    }

    if (t_max < t_min) {
        return result;
    }

    // Matches 0x1000db9b: clamp negative t_min to 0.0f when ray originates inside box
    if (t_min < 0.0f) {
        t_min = 0.0f;
    }

    if (ray.max_distance < t_max) {
        t_max = ray.max_distance;
    }
    if (t_max < t_min) {
        return result;
    }

    result.hit = true;
    result.distance = t_min;
    result.hit_axis = hit_axis;
    result.point = {
        ray.origin.x + ray.direction.x * t_min,
        ray.origin.y + ray.direction.y * t_min,
        ray.origin.z + ray.direction.z * t_min
    };

    // Matches 0x1000dbf0..0x1000dc7d surface normal assignment
    if (hit_axis == 0) {
        result.normal = {(ray.direction.x > 0.0f) ? -1.0f : 1.0f, 0.0f, 0.0f};
    } else if (hit_axis == 1) {
        result.normal = {0.0f, (ray.direction.y > 0.0f) ? -1.0f : 1.0f, 0.0f};
    } else {
        result.normal = {0.0f, 0.0f, (ray.direction.z > 0.0f) ? -1.0f : 1.0f};
    }

    return result;
}

bool point_in_aabb_xz(math::Vec3 point, const Aabb3d& box) noexcept {
    // Matches FUN_1000dc90: tests [min.x, max.x] and [min.z, max.z]
    return (point.x >= box.min.x && point.x <= box.max.x &&
            point.z >= box.min.z && point.z <= box.max.z);
}

StructureZone armor_to_structure_zone(ArmorZone az) noexcept {
    switch (az) {
        case ArmorZone::Head:            return StructureZone::Head;
        case ArmorZone::CenterTorso:
        case ArmorZone::CenterTorsoRear: return StructureZone::CenterTorso;
        case ArmorZone::LeftTorso:
        case ArmorZone::LeftTorsoRear:   return StructureZone::LeftTorso;
        case ArmorZone::RightTorso:
        case ArmorZone::RightTorsoRear:  return StructureZone::RightTorso;
        case ArmorZone::LeftArm:         return StructureZone::LeftArm;
        case ArmorZone::RightArm:        return StructureZone::RightArm;
        case ArmorZone::LeftLeg:         return StructureZone::LeftLeg;
        case ArmorZone::RightLeg:        return StructureZone::RightLeg;
    }
    return StructureZone::CenterTorso;
}

MechHealthState::MechHealthState() {
    armor_.fill(20.0f);
    internal_structure_.fill(10.0f);
    zone_destroyed_.fill(false);
    initial_total_health_ = total_armor_remaining() + total_structure_remaining();
}

MechHealthState::MechHealthState(const MekLoadout& loadout) {
    init_from_loadout(loadout);
}

void MechHealthState::init_from_loadout(const MekLoadout& loadout) {
    terminal_destroyed_=false;
    for (std::size_t i = 0; i < 11; ++i) {
        armor_[i] = static_cast<float>(std::max(0, loadout.armor[i]));
    }
    for (std::size_t i = 0; i < 8; ++i) {
        internal_structure_[i] = static_cast<float>(std::max(1, loadout.internal_structure[i]));
        zone_destroyed_[i] = false;
    }
    initial_total_health_ = std::max(1.0f, total_armor_remaining() + total_structure_remaining());
}

void MechHealthState::write_native_health(NativeDamageState& state) const {
    constexpr std::array<std::size_t,8> front{0,3,1,5,7,8,9,10};
    constexpr std::array<std::size_t,8> structure{0,2,1,3,4,5,6,7};
    for (std::size_t i=0;i<8;++i) {
        auto& zone=state.zones[i];
        zone.front_armor=armor_[front[i]];
        zone.internal_structure=internal_structure_[structure[i]];
        if(zone_destroyed_[structure[i]]) zone.flags|=0x2000;
    }
    state.zones[1].rear_armor=armor_[4];
    state.zones[2].rear_armor=armor_[2];
    state.zones[3].rear_armor=armor_[6];
}

void MechHealthState::read_native_health(const NativeDamageState& state) {
    terminal_destroyed_=(state.object_flags&6)!=0;
    constexpr std::array<std::size_t,8> front{0,3,1,5,7,8,9,10};
    constexpr std::array<std::size_t,8> structure{0,2,1,3,4,5,6,7};
    for (std::size_t i=0;i<8;++i) {
        const auto& zone=state.zones[i];
        armor_[front[i]]=zone.front_armor;
        internal_structure_[structure[i]]=zone.internal_structure;
        zone_destroyed_[structure[i]]=(zone.flags&0x2000)!=0;
    }
    armor_[4]=state.zones[1].rear_armor;
    armor_[2]=state.zones[2].rear_armor;
    armor_[6]=state.zones[3].rear_armor;
}

ArmorZone MechHealthState::resolve_hit_zone(math::Vec3 hit_point,
                                            math::Vec3 incoming_dir,
                                            const Aabb3d& mech_box,
                                            float mech_heading_deg) const noexcept {
    const float height = std::max(0.1f, mech_box.max.y - mech_box.min.y);
    const float rel_y = std::clamp((hit_point.y - mech_box.min.y) / height, 0.0f, 1.0f);

    const math::Vec3 center = mech_box.center();
    const float half_w = std::max(0.1f, 0.5f * (mech_box.max.x - mech_box.min.x));

    // Transform offset and incoming ray into mech-local frame (+Z forward, +X right)
    const float rad = mech_heading_deg * kDegToRad;
    const float forward_x = std::sin(rad);
    const float forward_z = std::cos(rad);
    const float right_x = std::cos(rad);
    const float right_z = -std::sin(rad);

    const float dx = hit_point.x - center.x;
    const float dz = hit_point.z - center.z;

    // Remove the depth component along the incoming ray's XZ direction so that
    // a shot aimed at the mech's centerline resolves to Center Torso / Head
    // regardless of where the ray enters the bounding box slab.
    float lat_x = dx;
    float lat_z = dz;
    const float dir_xz_len_sq = incoming_dir.x * incoming_dir.x + incoming_dir.z * incoming_dir.z;
    if (dir_xz_len_sq > 1.0e-6f) {
        const float proj = (dx * incoming_dir.x + dz * incoming_dir.z) / dir_xz_len_sq;
        lat_x -= proj * incoming_dir.x;
        lat_z -= proj * incoming_dir.z;
    }

    const float local_x = (lat_x * right_x + lat_z * right_z) / half_w;

    // Incoming direction dot forward > 0 means projectile travels in the same direction
    // the mech is facing (striking from behind -> rear arc).
    const float forward_dot = incoming_dir.x * forward_x + incoming_dir.z * forward_z;
    const bool is_rear_hit = (forward_dot > 0.25f);

    // Lower 40%: Legs
    if (rel_y < 0.40f) {
        return (local_x < 0.0f) ? ArmorZone::LeftLeg : ArmorZone::RightLeg;
    }

    // Upper 15% near center: Head
    if (rel_y > 0.85f && std::fabs(local_x) <= 0.35f) {
        return ArmorZone::Head;
    }

    // Far lateral flanks: Arms
    if (local_x < -0.65f) {
        return ArmorZone::LeftArm;
    }
    if (local_x > 0.65f) {
        return ArmorZone::RightArm;
    }

    // Torso bands (Left / Center / Right, Front vs Rear)
    if (local_x < -0.25f) {
        return is_rear_hit ? ArmorZone::LeftTorsoRear : ArmorZone::LeftTorso;
    }
    if (local_x > 0.25f) {
        return is_rear_hit ? ArmorZone::RightTorsoRear : ArmorZone::RightTorso;
    }
    return is_rear_hit ? ArmorZone::CenterTorsoRear : ArmorZone::CenterTorso;
}

DamageApplicationResult MechHealthState::apply_damage(ArmorZone zone, float damage) noexcept {
    DamageApplicationResult res;
    res.armor_zone = zone;
    res.structure_zone = armor_to_structure_zone(zone);

    if (damage <= 0.0f) {
        res.zone_destroyed = is_zone_destroyed(res.structure_zone);
        res.mech_destroyed = is_destroyed();
        return res;
    }

    const auto az_idx = static_cast<std::size_t>(zone);
    const auto sz_idx = static_cast<std::size_t>(res.structure_zone);

    const float avail_armor = armor_[az_idx];
    if (damage <= avail_armor) {
        armor_[az_idx] -= damage;
        res.armor_damage_applied = damage;
    } else {
        armor_[az_idx] = 0.0f;
        res.armor_damage_applied = avail_armor;
        const float overflow = damage - avail_armor;
        const float avail_struct = internal_structure_[sz_idx];
        res.structure_damage_applied = std::min(avail_struct, overflow);
        internal_structure_[sz_idx] = std::max(0.0f, avail_struct - overflow);
        if (internal_structure_[sz_idx] <= 0.0f) {
            zone_destroyed_[sz_idx] = true;
        }
    }

    res.zone_destroyed = zone_destroyed_[sz_idx];
    res.mech_destroyed = is_destroyed();
    return res;
}

bool MechHealthState::is_destroyed() const noexcept {
    // BattleTech destruction conditions: Head destroyed, Center Torso destroyed, or both Legs destroyed
    const bool head_dead = zone_destroyed_[static_cast<std::size_t>(StructureZone::Head)];
    const bool ct_dead = zone_destroyed_[static_cast<std::size_t>(StructureZone::CenterTorso)];
    const bool both_legs_dead =
        zone_destroyed_[static_cast<std::size_t>(StructureZone::LeftLeg)] &&
        zone_destroyed_[static_cast<std::size_t>(StructureZone::RightLeg)];
    return terminal_destroyed_ || head_dead || ct_dead || both_legs_dead;
}

float MechHealthState::total_armor_remaining() const noexcept {
    float sum = 0.0f;
    for (float a : armor_) sum += a;
    return sum;
}

float MechHealthState::total_structure_remaining() const noexcept {
    float sum = 0.0f;
    for (float s : internal_structure_) sum += s;
    return sum;
}

float MechHealthState::health_fraction() const noexcept {
    return std::clamp(
        (total_armor_remaining() + total_structure_remaining()) / initial_total_health_,
        0.0f, 1.0f);
}

// ============================================================================
// 4. NPC Mech AI Controller (AiManager)
// ============================================================================

void AiManager::set_ait_tables(std::vector<AitTable> tables) {
    ait_tables_ = std::move(tables);
}

void AiManager::set_navpoints(std::vector<NavPoint> navpoints) {
    navpoints_ = std::move(navpoints);
}

std::size_t AiManager::spawn_unit(const InitRecord& record,
                                  const MekLoadout& loadout,
                                  AiBehaviorState initial_behavior,
                                  std::size_t ait_index) {
    NpcMechUnit unit;
    unit.unit_id = static_cast<std::uint32_t>(units_.size() + 1);
    unit.spawn_record = record;
    unit.position = {record.x, record.y, record.z};
    unit.defend_center = unit.position;
    unit.loadout = loadout;
    unit.health.init_from_loadout(loadout);
    unit.weapon_cooldowns.assign(loadout.weapons.size(), 0.0f);
    unit.behavior = initial_behavior;
    unit.active_ait_index = ait_index;

    switch (initial_behavior) {
        case AiBehaviorState::Idle:   unit.native_state_id = 0x0000; break;
        case AiBehaviorState::Patrol: unit.native_state_id = 0x0007; break;
        case AiBehaviorState::Defend: unit.native_state_id = 0x0008; break;
        case AiBehaviorState::Attack: unit.native_state_id = 0x0003; break;
        case AiBehaviorState::Evade:  unit.native_state_id = 0x0004; break;
        case AiBehaviorState::Dead:   unit.native_state_id = 0x000C; break;
    }

    units_.push_back(std::move(unit));
    return units_.size() - 1;
}

void AiManager::evaluate_ait_transitions(NpcMechUnit& unit, float dist_to_player, const TerrainCollider* terrain, math::Vec3 player_pos) {
    // Heavily damaged units switch to Evade / FLEAVE.AIT (index 3 in 0-based AIT list)
    if (unit.health.health_fraction() < 0.25f) {
        unit.behavior = AiBehaviorState::Evade;
        unit.native_state_id = static_cast<std::uint16_t>(AitNativeStateId::Flee);
        for (std::size_t i = 0; i < ait_tables_.size(); ++i) {
            if (ait_tables_[i].name == "FLEAVE") {
                unit.active_ait_index = i;
                break;
            }
        }
        return;
    }

    if (unit.active_ait_index < ait_tables_.size()) {
        const auto& tbl = ait_tables_[unit.active_ait_index];
        if (const auto* block = tbl.find_state(unit.native_state_id)) {
            for (const auto& rule : block->rules) {
                bool condition_met = false;
                switch (rule.condition_type) {
                    case 0: // Unconditional
                        condition_met = true;
                        break;
                    case 1: { // Range (FUN_100123a0)
                        const float threshold = (rule.param0 > 0) ? static_cast<float>(rule.param0) : 800.0f;
                        condition_met = (rule.sub_condition == 0) ? (dist_to_player <= threshold)
                                                                  : (dist_to_player > threshold);
                        break;
                    }
                    case 2: { // Line of Sight
                        bool has_los = true;
                        if (terrain) {
                            const math::Vec3 eye_pos{unit.position.x, unit.position.y + 8.0f, unit.position.z};
                            const math::Vec3 target_pos{player_pos.x, player_pos.y + 6.0f, player_pos.z};
                            has_los = check_line_of_sight(eye_pos, target_pos, *terrain);
                        }
                        condition_met = (rule.sub_condition == 0) ? has_los : !has_los;
                        break;
                    }
                    case 3: { // Facing angle
                        const float dx = player_pos.x - unit.position.x;
                        const float dz = player_pos.z - unit.position.z;
                        const float target_yaw = wrap_degrees_360(std::atan2(dx, dz) * kRadToDeg);
                        const float aim_error = std::fabs(shortest_angle_diff_deg(unit.heading_deg, target_yaw));
                        const float threshold = (rule.param0 > 0) ? static_cast<float>(rule.param0) : 45.0f;
                        condition_met = (rule.sub_condition == 0) ? (aim_error <= threshold)
                                                                  : (aim_error > threshold);
                        break;
                    }
                    case 4: { // Health fraction
                        const float threshold = (rule.param0 > 0) ? (static_cast<float>(rule.param0) / 100.0f) : 0.5f;
                        const float health_frac = unit.health.health_fraction();
                        condition_met = (rule.sub_condition == 0) ? (health_frac <= threshold)
                                                                  : (health_frac > threshold);
                        break;
                    }
                    default: {
                        const float threshold = (rule.param0 > 0) ? static_cast<float>(rule.param0) : 800.0f;
                        condition_met = (dist_to_player <= threshold);
                        break;
                    }
                }

                if (condition_met) {
                    if (rule.next_ait_index >= 0 &&
                        static_cast<std::size_t>(rule.next_ait_index) < ait_tables_.size()) {
                        unit.active_ait_index = static_cast<std::size_t>(rule.next_ait_index);
                    }
                    unit.native_state_id = rule.next_state_id;
                    switch (unit.native_state_id) {
                        case 0x0000: unit.behavior = AiBehaviorState::Idle; break;
                        case 0x0001: unit.behavior = AiBehaviorState::Evade; break;
                        case 0x0002:
                        case 0x0003: unit.behavior = AiBehaviorState::Attack; break;
                        case 0x0004: unit.behavior = AiBehaviorState::Evade; break;
                        case 0x0005:
                        case 0x0006:
                        case 0x0007: unit.behavior = AiBehaviorState::Patrol; break;
                        case 0x0008: unit.behavior = AiBehaviorState::Defend; break;
                        case 0x000C: unit.behavior = AiBehaviorState::Dead; break;
                        default: break;
                    }
                    break;
                }
            }
        }
    }

    // Standard combat engagement transitions
    if (unit.behavior == AiBehaviorState::Idle || unit.behavior == AiBehaviorState::Patrol) {
        if (dist_to_player <= 600.0f) {
            unit.behavior = AiBehaviorState::Attack;
            unit.native_state_id = static_cast<std::uint16_t>(AitNativeStateId::Attack);
        }
    } else if (unit.behavior == AiBehaviorState::Defend) {
        const float dx = unit.position.x - unit.defend_center.x;
        const float dz = unit.position.z - unit.defend_center.z;
        const float dist_from_post = std::sqrt(dx * dx + dz * dz);
        if (dist_to_player <= unit.defend_radius && dist_from_post <= unit.defend_radius * 1.5f) {
            unit.behavior = AiBehaviorState::Attack;
            unit.native_state_id = static_cast<std::uint16_t>(AitNativeStateId::Attack);
        }
    }
}

void AiManager::step(float dt_seconds, math::Vec3 player_pos, const TerrainCollider* terrain) {
    if (dt_seconds <= 0.0f) return;

    for (auto& unit : units_) {
        if (unit.health.is_destroyed()) {
            unit.behavior = AiBehaviorState::Dead;
            unit.native_state_id = static_cast<std::uint16_t>(AitNativeStateId::Dead);
            unit.current_speed = 0.0f;
            continue;
        }

        for (auto& cd : unit.weapon_cooldowns) {
            cd = std::max(0.0f, cd - dt_seconds);
        }

        const float dx_player = player_pos.x - unit.position.x;
        const float dy_player = player_pos.y - unit.position.y;
        const float dz_player = player_pos.z - unit.position.z;
        const float dist_to_player = std::sqrt(
            dx_player * dx_player + dy_player * dy_player + dz_player * dz_player);

        evaluate_ait_transitions(unit, dist_to_player, terrain, player_pos);
        unit.target_speed = 0;
        unit.target_yaw_rate = 0;

        const float leg_mult = compute_leg_speed_multiplier(unit.health);
        const float effective_max_speed = unit.max_speed * leg_mult;

        auto steer_toward = [&](math::Vec3 target_pos, float desired_speed) {
            const float tx = target_pos.x - unit.position.x;
            const float tz = target_pos.z - unit.position.z;
            const float desired_yaw = wrap_degrees_360(std::atan2(tx, tz) * kRadToDeg);
            const float diff = shortest_angle_diff_deg(unit.heading_deg, desired_yaw);
            if (unit.physics_bound) {
                unit.target_speed = desired_speed;
                // AI intent remains a prototype. Its rudder goes through the
                // recovered speed-sensitive turn law and response next frame.
                unit.target_yaw_rate = native_ground_yaw_rate(
                    unit.current_speed / kMovementTicksPerSecond,
                    std::clamp(diff / 30.0f, -1.0f, 1.0f));
                return;
            }
            const float max_turn = unit.turn_rate_deg * dt_seconds;
            unit.heading_deg = wrap_degrees_360(
                unit.heading_deg + std::clamp(diff, -max_turn, max_turn));
            unit.current_speed = desired_speed;
            const float rad = unit.heading_deg * kDegToRad;
            unit.position.x += std::sin(rad) * unit.current_speed * dt_seconds;
            unit.position.z += std::cos(rad) * unit.current_speed * dt_seconds;
        };

        switch (unit.behavior) {
            case AiBehaviorState::Idle: {
                unit.current_speed = 0.0f;
                break;
            }
            case AiBehaviorState::Patrol: {
                if (!navpoints_.empty()) {
                    const auto& nav = navpoints_[unit.current_navpoint_index % navpoints_.size()];
                    const math::Vec3 nav_pos{
                        static_cast<float>(nav.x),
                        static_cast<float>(nav.y),
                        static_cast<float>(nav.z)
                    };
                    const float nx = nav_pos.x - unit.position.x;
                    const float nz = nav_pos.z - unit.position.z;
                    const float reach_r = (nav.radius > 1.0) ? static_cast<float>(nav.radius) : 25.0f;
                    if (nx * nx + nz * nz <= reach_r * reach_r) {
                        unit.current_navpoint_index = (unit.current_navpoint_index + 1) % navpoints_.size();
                    } else {
                        steer_toward(nav_pos, effective_max_speed * 0.6f);
                    }
                }
                break;
            }
            case AiBehaviorState::Defend: {
                const float gx = unit.defend_center.x - unit.position.x;
                const float gz = unit.defend_center.z - unit.position.z;
                if (gx * gx + gz * gz > 25.0f * 25.0f) {
                    steer_toward(unit.defend_center, effective_max_speed * 0.5f);
                } else {
                    unit.current_speed = 0.0f;
                }
                break;
            }
            case AiBehaviorState::Attack: {
                // Close to optimal weapon range (~200m) and fire cooled-down weapons
                const float desired_speed = (dist_to_player > 200.0f) ? effective_max_speed : 0.0f;
                steer_toward(player_pos, desired_speed);

                const float target_yaw = wrap_degrees_360(std::atan2(dx_player, dz_player) * kRadToDeg);
                const float aim_error = std::fabs(shortest_angle_diff_deg(unit.heading_deg, target_yaw));
                if (aim_error <= 45.0f) {
                    bool clear_los = true;
                    if (terrain) {
                        const math::Vec3 eye_pos{unit.position.x, unit.position.y + 8.0f, unit.position.z};
                        const math::Vec3 target_center{player_pos.x, player_pos.y + 6.0f, player_pos.z};
                        clear_los = check_line_of_sight(eye_pos, target_center, *terrain);
                    }
                    if (clear_los) {
                        for (std::size_t w = 0; w < unit.loadout.weapons.size(); ++w) {
                            if (unit.weapon_cooldowns[w] > 0.0f) continue;
                            auto& hp = unit.loadout.weapons[w];
                            if (!is_weapon_hardpoint_functional(hp, unit.health)) continue;

                            const auto* def = find_weapon_by_id(static_cast<std::size_t>(hp.weapon_id));
                            if (!def) continue;
                            const float max_r = (def->long_range > 0)
                                                    ? static_cast<float>(def->long_range)
                                                    : 600.0f;
                            if (dist_to_player > max_r) continue;
                            if (def->type != WeaponType::Energy && hp.ammo_count <= 0) continue;
                            if (def->type != WeaponType::Energy) {
                                --hp.ammo_count;
                            }
                            unit.weapon_cooldowns[w] = std::max(0.5f, def->recycle_time);

                            const float speed = (def->velocity > 0.0f) ? def->velocity : 800.0f;
                            const float inv_d = (dist_to_player > 1.0e-3f) ? (1.0f / dist_to_player) : 0.0f;
                            ActiveProjectile proj;
                            proj.weapon_id = static_cast<std::size_t>(hp.weapon_id);
                            proj.pos_x = unit.position.x;
                            proj.pos_y = unit.position.y + 8.0f;
                            proj.pos_z = unit.position.z;
                            proj.vel_x = dx_player * inv_d * speed;
                            proj.vel_y = dy_player * inv_d * speed;
                            proj.vel_z = dz_player * inv_d * speed;
                            proj.damage = def->damage;
                            proj.life_remaining = max_r / speed;
                            proj.active = true;
                            npc_projectiles_.push_back(proj);
                        }
                    }
                }
                break;
            }
            case AiBehaviorState::Evade: {
                // Retreat away from player_pos
                const math::Vec3 away_target{
                    unit.position.x - dx_player,
                    unit.position.y,
                    unit.position.z - dz_player
                };
                steer_toward(away_target, effective_max_speed);
                break;
            }
            case AiBehaviorState::Dead:
                unit.current_speed = 0.0f;
                break;
        }
    }
}

std::optional<DamageApplicationResult> AiManager::resolve_ray_attack(
    const Ray3d& ray,
    float damage,
    std::uint32_t* out_hit_unit_id) {
    NpcMechUnit* closest_unit = nullptr;
    RayHitResult closest_hit{};
    closest_hit.distance = std::numeric_limits<float>::max();

    for (auto& unit : units_) {
        if (!unit.is_alive()) continue;
        const Aabb3d box = unit.world_aabb();
        const RayHitResult hit = intersect_ray_aabb(ray, box);
        if (hit.hit && hit.distance < closest_hit.distance) {
            closest_hit = hit;
            closest_unit = &unit;
        }
    }

    if (!closest_unit) {
        return std::nullopt;
    }

    if (out_hit_unit_id) {
        *out_hit_unit_id = closest_unit->unit_id;
    }

    const Aabb3d box = closest_unit->world_aabb();
    const ArmorZone az = closest_unit->health.resolve_hit_zone(
        closest_hit.point, ray.direction, box, closest_unit->heading_deg);
    auto dmg_res = closest_unit->health.apply_damage(az, damage);
    if (dmg_res.mech_destroyed) {
        closest_unit->behavior = AiBehaviorState::Dead;
        closest_unit->native_state_id = static_cast<std::uint16_t>(AitNativeStateId::Dead);
    }
    return dmg_res;
}

std::size_t AiManager::resolve_projectiles(std::vector<ActiveProjectile>& projectiles) {
    std::size_t hits = 0;
    for (auto& proj : projectiles) {
        if (!proj.active) continue;
        const float speed = std::sqrt(
            proj.vel_x * proj.vel_x + proj.vel_y * proj.vel_y + proj.vel_z * proj.vel_z);
        const Ray3d ray{
            {proj.pos_x, proj.pos_y, proj.pos_z},
            (speed > 1.0e-4f)
                ? math::Vec3{proj.vel_x / speed, proj.vel_y / speed, proj.vel_z / speed}
                : math::Vec3{0.0f, 0.0f, 1.0f},
            std::max(3.5f, speed * 0.05f)
        };
        if (resolve_ray_attack(ray, proj.damage).has_value()) {
            proj.active = false;
            ++hits;
        }
    }
    return hits;
}

} // namespace mech2
