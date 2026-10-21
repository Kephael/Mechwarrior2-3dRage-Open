#include "mech2/xmidi.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace mech2 {

namespace {

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) << 24 | static_cast<std::uint32_t>(b[at + 1]) << 16 |
        static_cast<std::uint32_t>(b[at + 2]) << 8 | static_cast<std::uint32_t>(b[at + 3]);
}

std::string tag_at(std::span<const std::uint8_t> b, std::size_t at) {
    return {b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + 4)};
}

// The first EVNT chunk in the IFF tree under [at, end).
std::span<const std::uint8_t> find_events(std::span<const std::uint8_t> b, std::size_t at, std::size_t end) {
    while (at + 8 <= end) {
        const auto tag = tag_at(b, at);
        const std::size_t size = std::min<std::size_t>(be32(b, at + 4), end - at - 8);
        if (tag == "EVNT") return b.subspan(at + 8, size);
        if ((tag == "FORM" || tag == "CAT ") && size >= 4)
            if (const auto found = find_events(b, at + 12, at + 8 + size); !found.empty()) return found;
        at += 8 + size + (size & 1);
    }
    return {};
}

struct Reader {
    std::span<const std::uint8_t> b;
    std::size_t at{};
    [[nodiscard]] bool done() const noexcept { return at >= b.size(); }
    std::uint8_t byte() {
        if (at >= b.size()) throw std::runtime_error("XMIDI events end early");
        return b[at++];
    }
    std::uint32_t varlen() {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const auto c = byte();
            v = v << 7 | (c & 0x7fu);
            if (!(c & 0x80)) break;
        }
        return v;
    }
};

void put_varlen(std::vector<std::uint8_t>& out, std::uint32_t v) {
    std::uint8_t bytes[5];
    int n = 0;
    bytes[n++] = static_cast<std::uint8_t>(v & 0x7f);
    while (v >>= 7) bytes[n++] = static_cast<std::uint8_t>(0x80 | (v & 0x7f));
    while (n) out.push_back(bytes[--n]);
}

} // namespace

XmidiSequence parse_xmidi(std::span<const std::uint8_t> xmidi) {
    const auto events = find_events(xmidi, 0, xmidi.size());
    if (events.empty()) throw std::runtime_error("no XMIDI EVNT chunk");
    XmidiSequence out;
    Reader r{events};
    std::uint32_t tick = 0;
    while (!r.done()) {
        auto status = r.byte();
        if (status < 0x80) { // An interval: this byte and the ones after it below 0x80.
            tick += status;
            continue;
        }
        const auto kind = status & 0xf0;
        if (status == 0xff) { // Meta
            const auto type = r.byte();
            const auto length = r.varlen();
            r.at += length;
            if (type == 0x2f) break;
            continue;
        }
        if (status == 0xf0 || status == 0xf7) { // SysEx
            r.at += r.varlen();
            continue;
        }
        XmidiEvent e{tick, status, r.byte(), 0};
        if (kind != 0xc0 && kind != 0xd0) e.data2 = r.byte();
        if (kind == 0x90) {
            const auto duration = r.varlen();
            if (e.data2 == 0) continue; // A zero-velocity note-on is no note.
            out.events.push_back(e);
            out.events.push_back({tick + duration, static_cast<std::uint8_t>(0x80 | (status & 0x0f)), e.data1, 0});
            continue;
        }
        if (kind == 0xb0 && e.data1 >= 110 && e.data1 <= 120) continue; // AIL's controllers
        out.events.push_back(e);
    }
    out.length = tick;
    // Note-offs land later than their place in the stream; at one tick, offs go first.
    std::stable_sort(out.events.begin(), out.events.end(), [](const XmidiEvent& a, const XmidiEvent& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return (a.status & 0xf0) == 0x80 && (b.status & 0xf0) != 0x80;
    });
    if (!out.events.empty()) out.length = std::max(out.length, out.events.back().tick);
    return out;
}

std::vector<std::uint8_t> xmidi_to_smf(const XmidiSequence& sequence) {
    std::vector<std::uint8_t> track;
    // Tempo 500000 us a quarter note (FF 51 03 07 A1 20).
    for (const std::uint8_t b : {0x00, 0xff, 0x51, 0x03, 0x07, 0xa1, 0x20}) track.push_back(b);
    std::uint32_t last = 0;
    for (const auto& e : sequence.events) {
        put_varlen(track, e.tick - last);
        last = e.tick;
        track.push_back(e.status);
        track.push_back(e.data1);
        const auto kind = e.status & 0xf0;
        if (kind != 0xc0 && kind != 0xd0) track.push_back(e.data2);
    }
    put_varlen(track, sequence.length > last ? sequence.length - last : 0);
    for (const std::uint8_t b : {0xff, 0x2f, 0x00}) track.push_back(b);
    std::vector<std::uint8_t> out{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 60, 'M', 'T', 'r', 'k'};
    const auto size = static_cast<std::uint32_t>(track.size());
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<std::uint8_t>(size >> s));
    out.insert(out.end(), track.begin(), track.end());
    return out;
}

} // namespace mech2
