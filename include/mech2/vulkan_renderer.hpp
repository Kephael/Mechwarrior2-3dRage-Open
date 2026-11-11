#pragma once

#include "mech2/rasterizer.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace mech2 {

// A window the renderer presents to. The viewer fills it in from SDL: the instance extensions
// the surface needs, a surface factory (VkInstance -> VkSurfaceKHR, passed as raw handles) and
// the drawable size.
struct VulkanPresentTarget {
    std::vector<std::string> instance_extensions;
    std::function<std::uint64_t(void* instance)> create_surface;
    std::function<std::pair<int, int>()> drawable_size;
};

// Whether a DRM card has a screen plugged in, from its sysfs directory
// (/sys/dev/char/MAJOR:MINOR, one cardN-CONNECTOR/status per output).
bool drm_card_has_screen(const std::filesystem::path& card);

// The play frame's triangles on the GPU. A SoftwareFramebuffer in deferred mode feeds it
// (FramebufferBackend): triangles keep the ATI3DCIF state the software rasteriser applies,
// and the CPU's 2D drawing arrives as layers in order. Shaders reproduce the software
// rasteriser's per-pixel rules, so frames match the reference up to edge and rounding pixels.
//
// Offscreen without a target (tests, screenshots); otherwise it presents to the window,
// scaling the frame to the drawable size. A discrete GPU comes first; between equals a window
// goes to the GPU driving the screens. MW2_VULKAN_DEVICE picks a GPU by index or by part of its
// name instead. Construction throws std::runtime_error when Vulkan cannot be used.
class VulkanRenderer final : public FramebufferBackend {
public:
    explicit VulkanRenderer(const VulkanPresentTarget* target = nullptr);
    ~VulkanRenderer() override;
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    std::string device_name() const;
    // Whether the device can draw the software rasteriser's exact pixels: it needs
    // VK_EXT_conservative_rasterization, so that every pixel a triangle touches reaches the
    // fragment shader's own coverage test. Without it (MoltenVK has none) the device's
    // coverage rule decides first and pixels whose centre lies on an edge can be lost.
    bool pixel_exact() const;

    // A frame of width x height pixels, cleared to black with cleared depth.
    void begin_frame(int width, int height);
    void triangle(const C3dVertex& v0, const C3dVertex& v1, const C3dVertex& v2,
                  const FramebufferTriangleState& state) override;
    void layer(std::span<const std::uint8_t> rgb, std::span<const std::uint8_t> coverage,
               const std::array<int, 4>& bounds) override;
    void clear_depth() override;
    void fill(const std::array<int, 4>& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) override;
    void read_back(std::span<std::uint8_t> rgb, std::span<float> depth) override;

    // Ends the frame on the window.
    void present();
    // Ends an offscreen frame and returns its colour (width * height * 3).
    void finish(std::span<std::uint8_t> rgb);
    // A whole picture (the loading screen) as one frame on the window.
    void present_picture(int width, int height, std::span<const std::uint8_t> rgb);

    // Counters for tests and profiling.
    struct Stats {
        std::uint64_t triangles{}, draws{}, layers{}, depth_clears{}, read_backs{}, submissions{};
        std::uint64_t textures{}, texture_bytes{};
    };
    const Stats& stats() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace mech2
