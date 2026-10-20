#include "mech2/native_camera.hpp"
#include "mech2/native_hud.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/physics_effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mech2 {
namespace {

std::int32_t float_bits(float value) noexcept {
    std::int32_t bits{};
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}
constexpr std::int32_t kEpsilonBits = 0x33d6bf95; // 1e-7f
constexpr float kTickScale = 0.005524862f;         // 0x1017b754 (1/181)
constexpr float kFreeEyeScale = 0.011049724f;      // 0x1017b750 (2/181)
constexpr float kTiltRate = 0.24861878f;           // 0x1017b75c / 0x1017b760

// FUN_1002d020: FUN_10010750 height + 500 when above 1e-7, else + 200.
float camera_floor(const NativeCameraInput& in, const math::Vec3& at) {
    const float g = in.ground ? in.ground(at) : 0.0f;
    return g > 1.0e-7f ? g + 500.0f : g + 200.0f;
}
std::optional<NativeCameraPose> subject_pose(const NativeCameraState& s, const NativeCameraInput& in) {
    if (s.subject < 0 || !in.pose) return std::nullopt;
    return in.pose(s.subject);
}

void script_segment(NativeCameraState& s, const NativeCameraPose& eye, std::int64_t now) {
    auto& script = s.script;
    const auto& key = script.keys[static_cast<std::size_t>(script.index)];
    const std::array<float, 6> target{key.translation.x, key.translation.y, key.translation.z,
        key.yaw, key.pitch, key.roll};
    const std::array<float, 6> initial{s.camera.position.x - eye.position.x,
        s.camera.position.y - eye.position.y, s.camera.position.z - eye.position.z,
        s.camera.yaw - eye.yaw, s.camera.pitch - eye.pitch, s.camera.roll - eye.roll};
    for (std::size_t i = 0; i < script.filters.size(); ++i) {
        auto& filter = script.filters[i];
        native_camera_filter_init(filter, target[i], script.index == 0 ? initial[i] : filter.value,
            static_cast<double>(key.duration_ticks) / 181.0, now);
    }
}

// FUN_1002c910. Advance at most one segment per frame before sampling the filters.
void script_frame(NativeCameraState& s, const NativeCameraInput& in) {
    auto& script = s.script;
    if (script.index < 0 || script.index >= script.count) script.active = false;
    if (!script.active) return;
    script.elapsed += in.elapsed;
    if (script.elapsed >= script.keys[static_cast<std::size_t>(script.index)].duration_ticks) {
        script.elapsed = 0;
        ++script.index;
        if (script.index < script.count) script_segment(s, {}, in.now);
    }
    std::array<float, 6> offset{};
    for (std::size_t i = 0; i < offset.size(); ++i)
        offset[i] = native_camera_filter_step(script.filters[i], in.now);
    s.camera.position.x += offset[0];
    s.camera.position.y += offset[1];
    s.camera.position.z += offset[2];
    s.camera.yaw += offset[3];
    s.camera.pitch += offset[4];
    s.camera.roll += offset[5];
}

// FUN_1002d790 / FUN_1002d8a0: the cockpit eye plus the filtered glance offsets.
void cockpit(NativeCameraState& s, const NativeCameraInput& in) {
    if (s.frame_mode != 0) {
        s.look_yaw_filter.value = 0.0f;
        s.look_yaw_filter.start = in.now;
        s.look_pitch_filter.value = 0.0f;
        s.look_pitch_filter.start = in.now;
        native_camera_script_clear(s);
        native_camera_apply_focal(s, false);
    }
    s.cockpit_view = true;
    s.cockpit = false;
    const auto& g = in.glance;
    if (g[0]) s.look_yaw = -70.0f;       // 0x1017b79c
    else if (g[1]) s.look_yaw = 70.0f;   // 0x1017b7a0
    else if (g[2]) s.look_pitch = -50.0f; // 0x1017b7a4
    else if (g[3]) s.look_pitch = 40.0f;  // 0x1017b7a8
    else if (!s.glance_idle) s.look_yaw = s.look_pitch = 0.0f;
    s.glance_idle = !(g[0] || g[1] || g[2] || g[3]);
    const auto pose = subject_pose(s, in);
    auto& c = s.camera;
    c.position = pose ? pose->position : math::Vec3{};
    c.pitch = pose ? pose->pitch : 0.0f;
    c.yaw = pose ? pose->yaw : 0.0f;
    c.roll = pose ? pose->roll : 0.0f;
    if (!in.destroyed) {
        s.look_yaw_filter.target = s.look_yaw;
        const float yaw = native_camera_filter_step(s.look_yaw_filter, in.now);
        s.look_pitch_filter.target = s.look_pitch;
        const float pitch = native_camera_filter_step(s.look_pitch_filter, in.now);
        c.pitch = pitch + c.pitch;
        c.yaw = c.yaw + yaw;
    }
    s.cockpit = true;
    script_frame(s, in);
}

// FUN_1002d3d0: the external camera trailing the subject at DAT_10182954 and DAT_10182960.
void external(NativeCameraState& s, const NativeCameraInput& in, float distance_delta, float height_delta,
    float tilt, float pan) {
    const auto pose = subject_pose(s, in).value_or(NativeCameraPose{});
    auto& c = s.camera;
    if (s.frame_mode != 1) {
        if (!in.destroyed) s.events.push_back({NativeCameraEvent::Kind::Voice, 0x11}); // FUN_10030660(0x11)
        if ((float_bits(s.distance) & 0x7fffffff) == 0) {
            const long double d = static_cast<long double>(in.radius) * 3.0L;
            s.distance = static_cast<float>(d);
            s.min_distance = static_cast<float>(d * 0.5L);
            s.max_distance = s.distance * 4.0f;
            s.height = s.distance * 0.25f;
            s.max_height = s.max_distance;
            s.min_height = 200.0f - in.clearance;
        }
        for (auto* f : {&s.x, &s.y, &s.z, &s.yaw, &s.pitch}) f->start = in.now;
        s.x.value = c.position.x - pose.position.x;
        s.y.value = c.position.y - pose.position.y;
        s.z.value = c.position.z - pose.position.z;
        s.yaw.value = c.yaw;
        s.pitch.value = c.pitch;
        c.roll = 0.0f;
        if (std::fabs(static_cast<long double>(c.position.x) - pose.position.x) < 1.0e-7f) c.position.x += 10.0f;
        s.external_focal = 1.0f;
        native_camera_apply_focal(s, false);
    }
    s.distance = s.distance + distance_delta;
    if (s.distance > s.max_distance) s.distance = s.max_distance;
    else if (s.distance < s.min_distance) s.distance = s.min_distance;
    const float height = height_delta + s.height;
    s.pan = static_cast<float>(std::fmod(static_cast<long double>(pan) + s.pan, 360.0L));
    const auto b = native_bearing(pose.position.x - c.position.x, pose.position.y - c.position.y,
        pose.position.z - c.position.z);
    native_camera_angle_target(s.pitch, -(tilt * 0.5f + b.elevation));
    c.pitch = native_camera_angle_step(s.pitch, in.now);
    native_camera_angle_target(s.yaw, b.bearing);
    c.yaw = native_camera_angle_step(s.yaw, in.now);
    float a = static_cast<float>(std::fmod(static_cast<long double>(pose.yaw) - s.pan, 360.0L));
    if (a < -180.0f) a += 360.0f;
    else if (float_bits(a) > 0x43340000) a -= 360.0f;
    const float cosine = native_table_sin(a + 90.0f);
    s.x.target = native_table_sin(a) * s.distance;
    s.z.target = s.distance * cosine;
    c.position.x = native_camera_filter_step(s.x, in.now) + pose.position.x;
    c.position.z = native_camera_filter_step(s.z, in.now) + pose.position.z;
    const float floor = camera_floor(in, c.position);
    float target = height;
    if (pose.position.y + height < floor) target = floor - pose.position.y;
    s.height = height;
    if (s.height > s.max_height) s.height = s.max_height;
    else if (s.height < s.min_height) s.height = s.min_height;
    s.y.target = target;
    c.position.y = native_camera_filter_step(s.y, in.now) + pose.position.y;
}

// FUN_1002d9f0: the free eye, moved by the eyepoint and track axes.
void free_eye(NativeCameraState& s, const NativeCameraInput& in, float rise, float forward, float slide,
    float pan, float tilt) {
    auto& c = s.camera;
    const float sine = native_table_sin(c.yaw);
    const float cosine = native_table_sin(c.yaw + 90.0f);
    const float pitch_cosine = native_table_sin(c.pitch + 90.0f);
    if (s.frame_mode != 2) {
        if (in.destroyed) {
            c.position.z = c.position.z - s.distance * cosine;
            c.position.x = c.position.x - s.distance * sine;
        }
        s.external_focal = s.cockpit_focal;
        c.roll = 0.0f;
        s.slide.value = 0.0f;
        s.slide.start = in.now;
        native_camera_apply_focal(s, false);
    }
    c.position.z = c.position.z - slide * sine;
    c.position.x = slide * cosine + c.position.x;
    c.pitch = c.pitch - tilt;
    if (float_bits(c.pitch) >= 0x42b40001) c.pitch = 90.0f;
    else if (static_cast<std::uint32_t>(float_bits(c.pitch)) > 0xc2b40000u) c.pitch = -90.0f;
    s.slide.target = forward * 16.0f;
    c.position.y = rise * 4.0f + c.position.y;
    float v = native_camera_filter_step(s.slide, in.now);
    if (std::fabs(v) < 32.0f) v = 0.0f;
    c.yaw = c.yaw + pan;
    c.position.x = c.position.x - v * sine * pitch_cosine;
    c.position.z = c.position.z - v * cosine * pitch_cosine;
    const float floor = camera_floor(in, c.position);
    if (c.position.y < floor) c.position.y = floor;
}

// FUN_1002d360: the ordnance camera; without a record it returns to the previous mode.
void ordnance(NativeCameraState& s, const NativeCameraInput& in) {
    if (s.frame_mode != 3) {
        s.previous_mode = s.frame_mode;
        s.saved = s.camera; // FUN_1002d130
        s.saved_valid = true;
        s.external_focal = 2.0f;
        native_camera_apply_focal(s, false);
    }
    const auto copy = [&](const NativeCameraRecord& r) { // FUN_1002d170: six floats.
        s.camera.position = r.position;
        s.camera.yaw = r.yaw;
        s.camera.pitch = r.pitch;
        s.camera.roll = r.roll;
    };
    if (in.ordnance) {
        copy(*in.ordnance);
        return;
    }
    native_camera_request(s, s.previous_mode, in.destroyed);
    if (s.previous_mode == 2 && s.saved_valid) copy(s.saved);
}

// FUN_1002d920: power state 5's camera over the subject, looking down, rising and spinning.
void rising(NativeCameraState& s, const NativeCameraInput& in) {
    const auto pose = subject_pose(s, in).value_or(NativeCameraPose{});
    auto& c = s.camera;
    if (s.frame_mode != 4) {
        s.rise_start = in.now;
        s.rise_velocity = 0.0f;
        c.pitch = 90.0f;
        native_camera_apply_focal(s, false);
    }
    const auto dt = static_cast<long double>(in.elapsed);
    const auto a = static_cast<long double>(s.rise_acceleration) * dt;
    c.position.y = static_cast<float>((a * 0.5L + s.rise_velocity) * dt + c.position.y);
    s.rise_velocity = static_cast<float>(a + s.rise_velocity);
    c.position.x = pose.position.x;
    c.position.z = pose.position.z;
    c.yaw = static_cast<float>(static_cast<long double>(static_cast<std::int32_t>(in.now - s.rise_start)) *
        0.007000000216066837L + c.yaw); // 0x1017b7ac
}

} // namespace

void native_camera_script_clear(NativeCameraState& s) noexcept { s.script = {}; }

bool native_camera_script_start(NativeCameraState& s, std::span<const NativeCameraKeyframe> keys,
    const NativeCameraPose& eye, std::int64_t now) noexcept {
    native_camera_script_clear(s);
    auto& script = s.script;
    script.count = static_cast<std::int32_t>(std::min(keys.size(), script.keys.size()));
    if (script.count == 0) return false;
    std::copy_n(keys.begin(), script.count, script.keys.begin());
    script.active = true;
    script_segment(s, eye, now);
    return true;
}

bool native_camera_impulse(NativeCameraState& s, const NativeCameraImpulse& impulse,
    const NativeCameraPose& eye, std::int64_t now) noexcept {
    if (!impulse.requested || s.script.active) return false;
    std::array<NativeCameraKeyframe, 3> keys{};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        keys[i].translation = impulse.keys[i].translation;
        keys[i].pitch = impulse.keys[i].pitch;
        keys[i].duration_ticks = impulse.keys[i].duration_ticks;
    }
    return native_camera_script_start(s, keys, eye, now);
}

void native_camera_filter_init(NativeCameraFilter& f, float target, float value, double seconds,
    std::int64_t now, float period) noexcept {
    f.start = now;
    f.target = target;
    f.value = value;
    f.duration = static_cast<float>(static_cast<long double>(seconds) * 181.0L);
    f.period = period;
}

float native_camera_filter_step(NativeCameraFilter& f, std::int64_t now) noexcept {
    const float diff = f.target - f.value;
    if (std::fabs(diff) < 1.0e-7f) {
        f.value = f.target;
        f.start = now;
        return f.value;
    }
    const auto step = static_cast<float>(static_cast<long double>(now - f.start) * diff / f.duration);
    if ((!std::signbit(diff) || diff < step) && (float_bits(diff) <= kEpsilonBits || step < diff))
        f.value = f.value + step;
    else
        f.value = f.target;
    f.start = now;
    return f.value;
}

void native_camera_angle_target(NativeCameraFilter& f, float angle) noexcept {
    const float half = f.period * 0.5f;
    float a = static_cast<float>(std::fmod(static_cast<long double>(angle), static_cast<long double>(f.period)));
    if (a > half) a = a - f.period;
    else if (-half > a) a = f.period + a;
    f.target = a;
}

float native_camera_angle_step(NativeCameraFilter& f, std::int64_t now) noexcept {
    const float half = f.period * 0.5f;
    float d = static_cast<float>(std::fmod(static_cast<long double>(f.target) - f.value,
        static_cast<long double>(f.period)));
    if (d > half) d = d - f.period;
    else if (-half > d) d = f.period + d;
    const auto step = static_cast<float>(static_cast<long double>(now - f.start) * d / f.duration);
    if ((std::signbit(d) && step <= d) || (float_bits(d) > kEpsilonBits && !(step < d)))
        f.value = f.target;
    else
        f.value = f.value + step;
    f.value = static_cast<float>(std::fmod(static_cast<long double>(f.value), static_cast<long double>(f.period)));
    f.start = now;
    return f.value;
}

NativeBearing native_bearing(float dx, float dy, float dz) noexcept {
    NativeBearing b;
    b.bearing = native_heading_degrees(dx, dz);
    float h = 0.0f;
    if (std::fabs(dx) <= std::fabs(dz)) {
        const float c = native_table_sin(b.bearing + 90.0f);
        if (std::fabs(c) >= 1.0e-7f) h = static_cast<float>(static_cast<long double>(dz) / c);
    } else {
        const float s = native_table_sin(b.bearing);
        if (std::fabs(s) >= 1.0e-7f) h = static_cast<float>(static_cast<long double>(dx) / s);
    }
    b.horizontal = h;
    b.elevation = native_heading_degrees(dy, h);
    const float c = native_table_sin(b.elevation + 90.0f);
    b.distance = std::fabs(c) < 1.0e-7f ? 0.0f : static_cast<float>(static_cast<long double>(h) / c);
    return b;
}

void native_camera_request(NativeCameraState& s, std::int32_t mode, bool destroyed) noexcept {
    if (destroyed) {
        if (s.death_mode == -1) s.death_mode = 1;
        mode = s.death_mode;
    }
    s.mode = mode;
}

void native_camera_apply_focal(NativeCameraState& s, bool reset) noexcept {
    const float previous = s.camera.focal;
    if (reset) s.cockpit_focal = s.external_focal = 1.0f;
    s.camera.focal = s.mode == 0 ? s.cockpit_focal : s.external_focal;
    if (s.camera.focal != previous) {
        s.focal_changed = true;
        s.events.push_back({NativeCameraEvent::Kind::Sound, 0x147});
    }
}

void native_camera_reset(NativeCameraState& s, std::int64_t now, std::int32_t player_slot,
    bool player_present, bool destroyed) noexcept {
    native_camera_filter_init(s.x, 0.0f, 0.0f, 0.5, now);
    native_camera_filter_init(s.z, 0.0f, 0.0f, 0.5, now);
    native_camera_filter_init(s.y, 0.0f, 0.0f, 0.7, now);
    native_camera_filter_init(s.slide, 0.0f, 0.0f, 1.0, now);
    native_camera_filter_init(s.look_yaw_filter, 0.0f, 0.0f, 0.2, now);
    native_camera_filter_init(s.look_pitch_filter, 0.0f, 0.0f, 0.2, now);
    native_camera_filter_init(s.yaw, 0.0f, 0.0f, 0.2, now, 360.0f);
    native_camera_filter_init(s.pitch, 0.0f, 0.0f, 0.2, now, 360.0f);
    s.zoom_factor = 1.0f;
    if (player_present) s.tracked = s.subject = player_slot;
    native_camera_request(s, s.initial_mode, destroyed);
}

void native_camera_track(NativeCameraState& s, bool next, bool reset, std::int32_t player_slot,
    std::int32_t mech_count, const std::function<bool(std::int32_t)>& blocked) {
    if (mech_count == 0) return;
    // The original recurses while the slot is blocked; bound it to one pass over the slots.
    for (std::int32_t guard = 0; guard <= mech_count; ++guard) {
        std::int32_t step = -1;
        if (reset) {
            step = 0;
            s.tracked = player_slot;
        } else if (next) {
            step = 1;
        }
        s.tracked += step;
        if (s.tracked < 0) s.tracked = mech_count - 1;
        else if (s.tracked >= mech_count) s.tracked = 0;
        s.subject = s.tracked;
        if (!blocked || !blocked(s.tracked)) break;
    }
    s.frame_mode = -1;
}

void native_camera_frame(NativeCameraState& s, const NativeCameraInput& in) {
    s.cockpit_focal = s.zoom_factor;
    native_camera_apply_focal(s, false);
    s.cockpit = false;
    s.cockpit_view = false;
    std::int32_t mode;
    bool present = true;
    if (in.mech_count == 0) {
        mode = 2;
        native_camera_request(s, 2, in.destroyed);
        s.subject = -1;
    } else {
        mode = s.mode;
        if (mode == 0) s.subject = in.player_slot;
        present = static_cast<bool>(subject_pose(s, in));
        if (!present) mode = 2;
    }
    const float dt = static_cast<float>(in.elapsed);
    const auto scaled = [&](float a, float b, float k) {
        return static_cast<float>(static_cast<long double>(a) * b * k);
    };
    switch (mode) {
    case 0: case 6:
        cockpit(s, in);
        break;
    case 1: {
        float pan = scaled(in.eyepoint_pan, dt, kTickScale);
        if (in.destroyed && !in.net_tracking) pan = dt * 0.25f; // 0x1017b764
        external(s, in, scaled(dt, in.track_distance, kTickScale), scaled(in.track_height, dt, kTickScale),
            in.eyepoint_tilt, pan);
        break;
    }
    case 3:
        ordnance(s, in);
        break;
    case 4:
        rising(s, in);
        break;
    default: {
        float tilt = 0.0f;
        if (float_bits(in.eyepoint_tilt) > kEpsilonBits) tilt = dt * kTiltRate;
        else if (std::signbit(in.eyepoint_tilt)) tilt = dt * -kTiltRate;
        free_eye(s, in, scaled(dt, in.track_height, kFreeEyeScale), scaled(in.track_distance, dt, kFreeEyeScale),
            scaled(in.eyepoint_slide, dt, kTickScale), scaled(in.eyepoint_pan, dt, kTickScale), tilt);
        break;
    }
    }
    // FUN_10011ad0 (world tile origin) and FUN_1002dbd0 (sprite nodes facing the camera) follow;
    // neither is modelled by the port.
    s.frame_mode = mode;
}

NativeCameraCommandResult native_camera_command(NativeCameraState& s, CommandId command,
    const NativeCameraCommandContext& c) {
    NativeCameraCommandResult r;
    switch (command) {
    case CommandId::CockpitView: // 0x10036656
        r.handled = true;
        if (c.player_hidden) return r;
        if (s.mode == 0 && !c.map_active) {
            native_camera_request(s, 1, c.destroyed);
            native_camera_track(s, false, true, c.player_slot, c.mech_count, c.blocked);
        } else {
            r.leave_map = c.map_active;
            native_camera_request(s, 0, c.destroyed);
            // DAT_1008de32/35 (pilot tilt/pan reset) and DAT_1008de48 (zoom reset).
            s.look_pitch = s.look_yaw = 0.0f;
            s.zoom_factor = 1.0f;
            r.reset_look = r.reset_zoom = true;
        }
        return r;
    case CommandId::OrdinanceView: // 0x100366b2: FUN_10044130 then FUN_1002d070(3).
        r.handled = true;
        if (c.ordnance_available) native_camera_request(s, 3, c.destroyed);
        return r;
    case CommandId::CockpitResetZoom: // 0x1003672c: DAT_1008de48.
        r.handled = true;
        s.zoom_factor = 1.0f;
        r.reset_zoom = true;
        return r;
    // FUN_10035030 (only with DAT_10184838): 0x0a, 0x0c, 0x0d. TRACK_VIEW (0x0b) and
    // COCKPIT_ZOOM_IN/OUT (0x15/0x16) reach it too but it has no case for them.
    case CommandId::FreeeyeView:
        r.handled = true;
        if (c.debug) native_camera_request(s, 2, c.destroyed);
        return r;
    case CommandId::TrackNext: case CommandId::TrackPrev:
        r.handled = true;
        if (c.debug) native_camera_track(s, command == CommandId::TrackNext, false, c.player_slot, c.mech_count, c.blocked);
        return r;
    case CommandId::TrackView: case CommandId::CockpitZoomIn: case CommandId::CockpitZoomOut:
        r.handled = true;
        return r;
    default:
        return r;
    }
}

} // namespace mech2
