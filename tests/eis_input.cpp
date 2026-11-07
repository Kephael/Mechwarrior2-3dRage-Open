// Keyboard and mouse input into a KWin session through libei, for tests/fullscreen_window_test.py.
// argv[1]: the EIS socket's fd from org.kde.KWin.EIS.RemoteDesktop.connectToEIS. Each stdin line is
// one event, answered "ok" once sent: "key CODE 0|1" and "btn CODE 0|1" (evdev codes), "abs X Y"
// (logical pixels) or "rel DX DY". "device NAME CAPS" lines report the devices as KWin resumes them.
#include <libei.h>

#include <poll.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {
ei_device *keyboard{}, *pointer{}, *absolute{}, *button{};

void frame(ei* context, ei_device* device) {
    ei_device_frame(device, ei_now(context));
    ei_dispatch(context);
}

void events(ei* context) {
    static std::uint32_t sequence = 1;
    ei_dispatch(context);
    for (ei_event* event; (event = ei_get_event(context)); ei_event_unref(event)) {
        ei_device* device = ei_event_get_device(event);
        switch (ei_event_get_type(event)) {
        case EI_EVENT_SEAT_ADDED:
            ei_seat_bind_capabilities(ei_event_get_seat(event), EI_DEVICE_CAP_KEYBOARD, EI_DEVICE_CAP_POINTER,
                                      EI_DEVICE_CAP_POINTER_ABSOLUTE, EI_DEVICE_CAP_BUTTON, nullptr);
            break;
        case EI_EVENT_DEVICE_RESUMED: {
            std::string caps;
            const auto take = [&](ei_device*& slot, ei_device_capability cap, const char* name) {
                if (!ei_device_has_capability(device, cap)) return;
                slot = device;
                caps += std::string(caps.empty() ? "" : ",") + name;
            };
            take(keyboard, EI_DEVICE_CAP_KEYBOARD, "keyboard");
            take(pointer, EI_DEVICE_CAP_POINTER, "rel");
            take(absolute, EI_DEVICE_CAP_POINTER_ABSOLUTE, "abs");
            take(button, EI_DEVICE_CAP_BUTTON, "button");
            ei_device_start_emulating(device, sequence++);
            std::printf("device %s %s\n", ei_device_get_name(device), caps.c_str());
            break;
        }
        case EI_EVENT_DEVICE_PAUSED:
        case EI_EVENT_DEVICE_REMOVED:
            for (ei_device** slot : {&keyboard, &pointer, &absolute, &button})
                if (*slot == device) *slot = nullptr;
            break;
        case EI_EVENT_DISCONNECT:
            std::printf("disconnected\n");
            std::exit(0);
        default:
            break;
        }
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: eis_input <EIS fd>\n");
        return 2;
    }
    ei* context = ei_new_sender(nullptr);
    ei_configure_name(context, "mech2 fullscreen test");
    if (ei_setup_backend_fd(context, std::atoi(argv[1])) != 0) {
        std::fprintf(stderr, "eis_input: no EIS connection\n");
        return 1;
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    pollfd fds[2] = {{ei_get_fd(context), POLLIN, 0}, {0, POLLIN, 0}};
    char line[128];
    for (;;) {
        if (poll(fds, 2, 1000) < 0) return 1;
        events(context);
        if (!(fds[1].revents & (POLLIN | POLLHUP))) continue;
        if (!std::fgets(line, sizeof line, stdin)) return 0;
        char command[16] = "";
        int a = 0, b = 0;
        if (std::sscanf(line, "%15s %d %d", command, &a, &b) != 3) {
            std::printf("bad line: %s", line);
            continue;
        }
        const std::string name = command;
        if (name == "key" && keyboard) {
            ei_device_keyboard_key(keyboard, a, b != 0);
            frame(context, keyboard);
        } else if (name == "btn" && button) {
            ei_device_button_button(button, a, b != 0);
            frame(context, button);
        } else if (name == "abs" && absolute) {
            ei_device_pointer_motion_absolute(absolute, a, b);
            frame(context, absolute);
        } else if (name == "rel" && pointer) {
            ei_device_pointer_motion(pointer, a, b);
            frame(context, pointer);
        } else {
            std::printf("no device for: %s", line);
            continue;
        }
        std::printf("ok\n");
    }
}
