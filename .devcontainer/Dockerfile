# The build and test environment for mech2 (README.md, "Build"). Arch Linux is the system the
# project is built and tested on: GCC 16, CMake 4, sdl2-compat, FluidSynth, the Vulkan headers
# and glslc. It is a rolling release, so building the image picks up that day's packages.
#
# There is no GPU, display or sound device in the container: it builds the program and runs
# the tests. The Vulkan tests report themselves skipped; the window tests use Xvfb.
FROM docker.io/library/archlinux:base-devel

RUN pacman -Syu --noconfirm --needed \
        cmake ninja git pkgconf \
        sdl2-compat fluidsynth soundfont-fluid \
        vulkan-headers vulkan-icd-loader shaderc \
        python xorg-server-xvfb xorg-xauth libxtst \
    && pacman -Scc --noconfirm

# A user for editors that attach to the container; Dev Containers gives it the host user's
# UID, so files written in the workspace belong to that user.
RUN useradd --create-home --uid 1000 dev

ENV SDL_AUDIODRIVER=dummy
