// What the core is told about the CardputerZero itself (hg::DeviceProfile) that is the same in
// every configuration: its keys, colour faces and the buffers the core may take. main.cpp adds
// what comes from the configuration and the drivers; the tests build their app from the same
// profile, so they run the keys against what the device runs.
#pragma once

#include <cstdlib>

#include "hg/app.hpp"

namespace cz {

inline hg::DeviceProfile device_profile() {
  hg::DeviceProfile p;
  // The keyboard (DESIGN.md, "Keys"; src/port/keys.cpp): Space is TALK, ESC is CANCEL, the arrow
  // keys are UP and DOWN. Scroll buttons and no touchscreen also give the profile grid, worked
  // with UP, DOWN and TALK, and with colour faces its thumbnails (caps.faces.thumbs).
  p.has_cancel_button = true;
  p.has_scroll_buttons = true;
  p.talk_label = "Space";
  p.cancel_label = "ESC";
  // A held ESC belongs to the launcher, which ends the app after 3 s: the core starts no new
  // session from a held CANCEL. A new session is Ctrl+N.
  p.cancel_hold = false;
  // ESC is "back": in the settings the core's CANCEL ends a check running there or leaves
  // them, instead of stepping down the list, and their hint says "ESC: back".
  p.cancel_back = true;
  p.wake_key = true;
  p.talk_key = true;
  p.sd_log = true;  // the `sd_log` setting mirrors the log to a file in the state directory
  p.faces = true;
  p.colour_face_alloc = std::malloc;
  p.recording_alloc = std::malloc;  // 2 MB at 16 kHz: a lost connection keeps the recording
  p.drop_silent_recordings = true;
  return p;
}

}  // namespace cz
