#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace mech2 {

// A channel event of an XMIDI sequence at an absolute tick of AIL's fixed 120 Hz clock.
struct XmidiEvent {
    std::uint32_t tick{};
    std::uint8_t status{}, data1{}, data2{};
};

struct XmidiSequence {
    std::vector<XmidiEvent> events;  // In tick order; note-offs made from the note-ons' durations
    std::uint32_t length{};          // The end-of-track tick
};

// The first sequence of an XMIDI file (FORM XDIR, CAT XMID, FORM XMID: TIMB, EVNT). In EVNT
// a run of bytes below 0x80 is an interval (their sum, in ticks); a note-on carries its
// duration as a variable-length number instead of a later note-off; there is no running
// status. Meta and SysEx events are skipped (tempo is already in the intervals), and so are
// AIL's own controllers 110..120 (channel locks, FOR/NEXT loops, callbacks, branches).
[[nodiscard]] XmidiSequence parse_xmidi(std::span<const std::uint8_t> xmidi);

// A format-0 Standard MIDI File of the sequence: 60 ticks a quarter note at 500000 us, so
// one SMF tick is one XMIDI tick.
[[nodiscard]] std::vector<std::uint8_t> xmidi_to_smf(const XmidiSequence& sequence);

} // namespace mech2
