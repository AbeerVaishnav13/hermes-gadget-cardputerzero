#include "keys.hpp"

#include "text/strings.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cstdlib>

namespace cz {

char key_char(uint16_t code, bool shift) {
  // Base layer (linux,keymap in the v5 overlay).
  static const struct { uint16_t code; char plain, upper; } kBase[] = {
      {KEY_1, '1', '1'}, {KEY_2, '2', '2'}, {KEY_3, '3', '3'}, {KEY_4, '4', '4'}, {KEY_5, '5', '5'},
      {KEY_6, '6', '6'}, {KEY_7, '7', '7'}, {KEY_8, '8', '8'}, {KEY_9, '9', '9'}, {KEY_0, '0', '0'},
      {KEY_Q, 'q', 'Q'}, {KEY_W, 'w', 'W'}, {KEY_E, 'e', 'E'}, {KEY_R, 'r', 'R'}, {KEY_T, 't', 'T'},
      {KEY_Y, 'y', 'Y'}, {KEY_U, 'u', 'U'}, {KEY_I, 'i', 'I'}, {KEY_O, 'o', 'O'}, {KEY_P, 'p', 'P'},
      {KEY_A, 'a', 'A'}, {KEY_S, 's', 'S'}, {KEY_D, 'd', 'D'}, {KEY_F, 'f', 'F'}, {KEY_G, 'g', 'G'},
      {KEY_H, 'h', 'H'}, {KEY_J, 'j', 'J'}, {KEY_K, 'k', 'K'}, {KEY_L, 'l', 'L'}, {KEY_Z, 'z', 'Z'},
      {KEY_X, 'x', 'X'}, {KEY_C, 'c', 'C'}, {KEY_V, 'v', 'V'}, {KEY_B, 'b', 'B'}, {KEY_N, 'n', 'N'},
      {KEY_M, 'm', 'M'}, {KEY_SPACE, ' ', ' '},
  };
  // Sym layer: the substitute codes linux,keymap1 reports and the symbol the
  // user-space keymap (tca8418_keypad_m5stack_keymap.map) gives each.
  static const struct { uint16_t code; char sym; } kSym[] = {
      {KEY_LEFTBRACE, '!'}, {KEY_RIGHTBRACE, '@'}, {KEY_SEMICOLON, '#'}, {KEY_APOSTROPHE, '$'},
      {KEY_GRAVE, '%'}, {KEY_BACKSLASH, '^'}, {KEY_COMMA, '&'}, {KEY_DOT, '*'}, {KEY_SLASH, '('},
      {KEY_MUHENKAN, ')'}, {KEY_KPASTERISK, '~'}, {KEY_NUMLOCK, '`'}, {KEY_SCROLLLOCK, '_'},
      {KEY_KP7, '-'}, {KEY_KP8, '+'}, {KEY_KP9, '='}, {KEY_KPMINUS, '['}, {KEY_KP4, ']'},
      {KEY_KP5, '{'}, {KEY_KP6, '}'}, {KEY_KP1, ';'}, {KEY_KP2, ':'}, {KEY_KP3, '\''},
      {KEY_KP0, '"'}, {KEY_KPDOT, '<'}, {KEY_ZENKAKUHANKAKU, '>'}, {KEY_102ND, '\\'}, {KEY_RO, '|'},
      {KEY_KATAKANA, ','}, {KEY_HIRAGANA, '.'}, {KEY_HENKAN, '/'}, {KEY_KATAKANAHIRAGANA, '?'},
  };
  for (const auto& k : kBase)
    if (k.code == code) return shift ? k.upper : k.plain;
  for (const auto& k : kSym)
    if (k.code == code) return k.sym;
  return 0;
}

KeyRouter::KeyRouter(hg::App& app, Overlay& overlay, KeyHooks hooks)
    : app_(app), ov_(overlay), hooks_(std::move(hooks)) {
  if (!hooks_.console) hooks_.console = [this](std::string_view line) { return app_.console(line); };
  if (!hooks_.now) hooks_.now = [] { return 0u; };
}

bool KeyRouter::can_type() const {
  if (!app_.online() || !app_.paired() || app_.settings_open() || app_.camera_open()) return false;
  const auto s = app_.screen();
  return s == hg::Screen::Ready || s == hg::Screen::Responding;
}

bool KeyRouter::modifier(uint16_t code, bool down) {
  switch (code) {
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT: shift_ = down; return true;
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL: ctrl_ = down; return true;
    case KEY_LEFTALT:
    case KEY_RIGHTALT: alt_ = down; return true;
    case KEY_CD:   // Sym: the driver switches the layer itself
    case KEY_DVD:  // Fn: likewise
      return true;
    default: return false;
  }
}

void KeyRouter::on_event(const InputEvent& ev) {
  if (ev.type != EV_KEY) return;
  if (modifier(ev.code, ev.value != 0)) {
    if (ev.value == 1) app_.wake_display();  // any key lights a dark screen, Shift and Fn too
    return;
  }
  if (ev.value == 2) return;  // the driver has no autorepeat; ours runs in tick()
  if (ev.value == 1) press(ev.code, false);
  else release(ev.code);
}

void KeyRouter::pulse(hg::Button b) {
  app_.on_button(b, true);
  app_.on_button(b, false);
}

void KeyRouter::scroll(int dir, int times) {
  for (int i = 0; i < times; ++i) pulse(dir < 0 ? hg::Button::Up : hg::Button::Down);
}

std::string KeyRouter::setting(const char* key) {
  // `@value {"key":...,"value":...}` from the console's get; empty when never set.
  std::string r = hooks_.console(std::string("get ") + key);
  const size_t sp = r.find(' ');
  hg::json::Value v;
  if (sp == std::string::npos || !hg::json::parse(std::string_view(r).substr(sp + 1), v)) return {};
  return v["value"].as_string();
}

void KeyRouter::step_volume(int delta) {
  if (hooks_.volume) {  // the system volume: the launcher's and every app's
    const std::string notice = hooks_.volume(delta > 0 ? 1 : delta < 0 ? -1 : 0);
    if (hooks_.toast) hooks_.toast(notice);
    return;
  }
  // No sound server: the core's own volume, the gain of the app's stream.
  const std::string cur = setting("volume");
  int v = cur.empty() ? 70 : std::atoi(cur.c_str());  // hg::App's default volume
  if (delta == 0) {  // mute toggles
    if (v > 0) {
      volume_before_mute_ = static_cast<uint8_t>(v);
      v = 0;
    } else {
      v = volume_before_mute_ ? volume_before_mute_ : 50;
    }
  } else {
    v = std::clamp(v + delta, 0, 100);
  }
  hooks_.console("set volume " + std::to_string(v));
  if (hooks_.toast) hooks_.toast(v ? tr(Str::Volume, {std::to_string(v)}) : std::string(tr(Str::Muted)));
}

void KeyRouter::step_brightness(int delta) {
  const std::string cur = setting("brightness");
  int v = cur.empty() ? 100 : std::atoi(cur.c_str());  // hg::App's default brightness
  v = std::clamp(v + delta, 10, 100);  // never fully dark from a key: the screen timeout does that
  hooks_.console("set brightness " + std::to_string(v));
  if (hooks_.toast) hooks_.toast(tr(Str::Brightness, {std::to_string(v)}));
}

void KeyRouter::press(uint16_t code, bool repeat) {
  const uint32_t now = hooks_.now();
  const bool composing = ov_.composing();
  const bool repeatable = code == KEY_BACKSPACE || code == KEY_DELETE || code == KEY_UP || code == KEY_DOWN ||
                          code == KEY_LEFT || code == KEY_RIGHT || code == KEY_PAGEUP || code == KEY_PAGEDOWN ||
                          (composing && key_char(code, false) != 0);
  if (!repeat) {
    repeat_code_ = repeatable ? code : 0;
    repeat_next_ = now + kRepeatDelayMs;
  }

  // The setup or the app menu owns the keyboard while it is up.
  if (hooks_.modal && hooks_.modal(Key{code, key_char(code, shift_), ctrl_, shift_})) return;

  // Backspace erases with autorepeat; outside a text it is ESC, one step back per press.
  if (code == KEY_BACKSPACE && !composing) {
    repeat_code_ = 0;
    if (repeat) return;
  }

  // TALK: Space whenever no message is open, plus TAB for a spoken photo question while composing.
  // on_button wakes the screen itself.
  if ((code == KEY_SPACE && !composing) || (code == KEY_TAB && composing && photo_ask_)) {
    if (repeat) return;
    if (ov_.help_open()) ov_.close();
    if (composing && photo_ask_ && (!hooks_.has_mic || hooks_.has_mic()) && code == KEY_TAB) {
      // The question about the photo, spoken: the recording goes out as any other, and its
      // transcript comes back to on_transcript().
      photo_ask_ = false;
      ov_.close();
      photo_voice_ = true;
      photo_voice_idle_at_ = 0;
      talk_key_ = code;
      app_.on_button(hg::Button::Talk, true);
      return;
    }
    if (composing) return;  // a draft stays open; TAB does nothing over it
    if (hooks_.has_mic && !hooks_.has_mic() && !talk_selects()) {
      if (hooks_.toast) hooks_.toast(tr(Str::NoMicrophone));
      return;
    }
    talk_key_ = code;
    app_.on_button(hg::Button::Talk, true);
    return;
  }
  if (code == KEY_ESC) {
    if (!repeat) {
      esc_down_ = true;
      esc_down_at_ = now;
    }
    return;  // acts on release, and only for a short press
  }

  // Everything else first lights a dark screen, and does nothing more.
  if (!repeat && app_.wake_display()) return;

  // The screenshot key works on every screen, the composer and the key page too.
  if (code == KEY_SYSRQ || code == KEY_PRINT) {
    if (!repeat && hooks_.screenshot) hooks_.screenshot();
    return;
  }

  if (ov_.help_open()) {
    switch (code) {
      case KEY_UP: ov_.help_scroll(-1); return;
      case KEY_DOWN: ov_.help_scroll(1); return;
      case KEY_PAGEUP: ov_.help_scroll(-8); return;
      case KEY_PAGEDOWN: ov_.help_scroll(8); return;
      case KEY_BACKSPACE: return back();
      default: ov_.close(); return;  // any other key closes the page
    }
  }

  if (composing) {
    if (ctrl_ && code == KEY_U) return ov_.clear_line();
    if (ctrl_ && code == KEY_C) return ov_.close();
    switch (code) {
      case KEY_ENTER: {
        if (photo_ask_) {
          photo_ask_ = false;
          return send_photo(ov_.take());
        }
        std::string text = ov_.take();
        if (!text.empty() && app_.online()) app_.submit_text(text);
        return;
      }
      case KEY_BACKSPACE: return ov_.backspace();
      case KEY_DELETE: return ov_.erase_forward();
      case KEY_LEFT: return ov_.cursor_left();
      case KEY_RIGHT: return ov_.cursor_right();
      case KEY_HOME: return ov_.cursor_home();
      case KEY_END: return ov_.cursor_end();
      case KEY_UP: return ov_.history_prev();
      case KEY_DOWN: return ov_.history_next();
      default: break;
    }
    if (!ctrl_ && !alt_) {
      if (const char c = key_char(code, shift_)) ov_.insert(c);
    }
    return;
  }

  // Chords.
  if (ctrl_ && code == KEY_N) {
    const std::string r = hooks_.console("new-session");
    if (hooks_.toast) hooks_.toast(tr(r.rfind("@ok", 0) == 0 ? Str::NewSession : Str::NotConnected));
    return;
  }
  if (ctrl_ && code == KEY_C) return back();

  // The camera screen with its photo up: Enter sends the photo, after asking for a question
  // about it. The core only shows a photo (a tap retakes) and the protocol has no message for
  // one, so the port asks Hermes in words to fetch it and answers that camera.capture with
  // this photo (RpicamCamera::send_shot).
  if (code == KEY_ENTER && app_.camera_open() && hooks_.camera_shot && hooks_.camera_shot()) {
    if (repeat) return;
    if (!app_.online() || !app_.paired()) {
      if (hooks_.toast) hooks_.toast(tr(Str::PhotoNotConnected));
      return;
    }
    if (!hooks_.camera_send || !hooks_.camera_send(kPhotoAskMs)) return;
    shot_hinted_ = false;
    ov_.end_toast();
    app_.close_camera();
    photo_ask_ = true;
    const bool mic = !hooks_.has_mic || hooks_.has_mic();
    ov_.open_composer(tr(Str::PhotoAskTitle), tr(mic ? Str::PhotoAskTypeOrSpeak : Str::PhotoAskType),
                      tr(mic ? Str::PhotoAskFooterMic : Str::PhotoAskFooter));
    return;
  }

  const auto screen = app_.screen();
  switch (code) {
    case KEY_F1:
    case KEY_HELP:
      if (hooks_.help_text) ov_.open_help(hooks_.help_text());
      return;
    case KEY_F2:
      if (app_.settings_open()) app_.close_settings();
      else if (hooks_.app_menu) hooks_.app_menu();
      else app_.open_settings();
      return;
    case KEY_F3:
      if (screen == hg::Screen::Ready) pulse(hg::Button::Cancel);  // CANCEL on Ready opens the sessions
      return;
    case KEY_F4: app_.open_widgets(); return;
    case KEY_F5:
      if (app_.camera_open()) app_.close_camera();
      else app_.open_camera();
      return;
    case KEY_F10: app_.on_power_key(); return;
    case KEY_F12:
      // The profile grid, as the settings' "Hermes profile" row opens it on this board: the
      // arrows move its highlight, Enter or Space picks, ESC (or F12 again) closes it.
      if (app_.profile_picker_open()) pulse(hg::Button::Cancel);
      else app_.open_profile_picker();
      return;
    case KEY_BRIGHTNESSUP: return step_brightness(10);
    case KEY_BRIGHTNESSDOWN: return step_brightness(-10);
    case KEY_VOLUMEUP: return step_volume(10);
    case KEY_VOLUMEDOWN: return step_volume(-10);
    case KEY_MUTE: return step_volume(0);
    case KEY_PLAYPAUSE:
      if (screen == hg::Screen::Responding) pulse(hg::Button::Cancel);
      return;
    case KEY_UP: return scroll(-1);
    case KEY_DOWN: return scroll(1);
    case KEY_PAGEUP: return scroll(-1, 4);
    case KEY_PAGEDOWN: return scroll(1, 4);
    case KEY_LEFT:
    case KEY_RIGHT:
      if (app_.widgets_showing()) app_.widget_step(code == KEY_LEFT ? -1 : 1);
      else scroll(code == KEY_LEFT ? -1 : 1);
      return;
    case KEY_BACKSPACE: return back();
    case KEY_ENTER:
      if (can_type()) return ov_.open_composer(tr(Str::ComposeTitle));
      return pulse(hg::Button::Talk);  // select, yes, pick
    default: break;
  }

  // A question: y / n.  A choice: its number.
  if (screen == hg::Screen::Prompt && (code == KEY_Y || code == KEY_N)) {
    hooks_.console(code == KEY_Y ? "yes" : "no");
    return;
  }
  if (screen == hg::Screen::Choice && code >= KEY_1 && code <= KEY_9) {
    hooks_.console("choose " + std::to_string(code - KEY_1 + 1));
    return;
  }

  if (ctrl_ || alt_) return;
  const char c = key_char(code, shift_);
  if (!c) return;
  if (can_type()) {
    ov_.open_composer(tr(Str::ComposeTitle));
    ov_.insert(c);
    return;
  }
  // Nothing to type into: F/Z/X/C are the arrow keys (the store's key guide).
  switch (code) {
    case KEY_F: return scroll(-1);
    case KEY_X: return scroll(1);
    case KEY_Z:
    case KEY_C:
      if (app_.widgets_showing()) app_.widget_step(code == KEY_Z ? -1 : 1);
      else scroll(code == KEY_Z ? -1 : 1);
      return;
    default: return;
  }
}

void KeyRouter::release(uint16_t code) {
  if (code == repeat_code_) repeat_code_ = 0;
  if (code == talk_key_) {
    talk_key_ = 0;
    app_.on_button(hg::Button::Talk, false);
    return;
  }
  if (code == KEY_ESC && esc_down_) {
    esc_down_ = false;
    if (hooks_.now() - esc_down_at_ >= kEscTapMs) return;  // the launcher's exit gesture, not ours
    back();
  }
}

void KeyRouter::send_photo(const std::string& question) {
  if (!app_.online() || !app_.paired() || !hooks_.camera_send || !hooks_.camera_send(kPhotoFetchMs))
    return drop_photo(tr(Str::PhotoNotConnected));
  const std::string& q = question.find_first_not_of(" \t\r\n") == std::string::npos ? hooks_.camera_prompt : question;
  app_.submit_text(hooks_.camera_prefix + " " + q);
  if (hooks_.echo) hooks_.echo(q);  // the screen shows the question, not the words before it
  if (hooks_.toast) hooks_.toast(tr(Str::PhotoSent));
}

void KeyRouter::drop_photo(const char* notice) {
  photo_ask_ = photo_voice_ = false;
  photo_resend_.clear();
  if (hooks_.camera_cancel) hooks_.camera_cancel();
  if (hooks_.toast) hooks_.toast(notice);
}

void KeyRouter::on_transcript(const std::string& text) {
  if (!photo_voice_) return;
  photo_voice_ = false;
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) return drop_photo(tr(Str::PhotoNothingHeard));
  if (app_.in_turn()) pulse(hg::Button::Cancel);  // the turn the bare recording began
  // Hermes drops a message that arrives while it is still stopping that turn: the question
  // follows from tick() a moment later.
  photo_resend_ = text;
  photo_resend_at_ = hooks_.now() + kPhotoResendMs;
  if (hooks_.toast) hooks_.toast(tr(Str::PhotoSendingQuestion));
}

void KeyRouter::opened_from_menu() {
  menu_child_ = app_.settings_open() ? MenuChild::Settings : ov_.help_open() ? MenuChild::Help : MenuChild::None;
}

void KeyRouter::menu_return(MenuChild child) {
  if (menu_child_ != child) return;
  menu_child_ = MenuChild::None;
  if (hooks_.menu_back) hooks_.menu_back();
}

// Whether TALK selects or answers on what is on screen instead of recording: the settings,
// the profile grid, a question or a choice, the camera (it takes a photo). There Space works
// without a microphone too.
bool KeyRouter::talk_selects() const {
  if (app_.settings_open() || app_.profile_picker_open() || app_.camera_open()) return true;
  const auto s = app_.screen();
  return s == hg::Screen::Prompt || s == hg::Screen::Choice;
}

// Whether the core's CANCEL goes back from what is on screen. On the home screen and the
// screens of the connection it would open the sessions instead, or in interpreter mode change
// who speaks next (both also on F3); back() lets the home screen keep it, see there.
bool KeyRouter::cancel_goes_back() const {
  if (app_.camera_open() || app_.in_turn() || app_.widgets_open() || app_.profile_picker_open()) return true;
  switch (app_.screen()) {
    case hg::Screen::Boot:
    case hg::Screen::Offline:
    case hg::Screen::Connecting:
    case hg::Screen::Pairing:
    case hg::Screen::Ready:
    case hg::Screen::Error:
    case hg::Screen::Updating:
    case hg::Screen::Clock: return false;
    default: return true;
  }
}

// ESC is "back" on every screen. On this board CANCEL is the core's back key in the settings
// too (DeviceProfile::cancel_back). The core still gives it another meaning on the home screen
// (the sessions) and after a held recording; those places are handled here.
void KeyRouter::back() {
  const bool had_toast = ov_.toast_showing();
  ov_.end_toast();
  if (ov_.composing()) return ov_.close();
  if (ov_.help_open()) {
    ov_.close();
    return menu_return(MenuChild::Help);
  }
  // The core's Wi-Fi setup and phone pairing screens close with CANCEL, over the settings too.
  if (app_.wifi_setup_open() || app_.phone_pairing_open()) return pulse(hg::Button::Cancel);
  if (app_.wake_display()) return;  // a dark screen only lights
  if (app_.settings_open()) {
    // The core's back key there: it ends a hardware check that runs ("Check stopped", the row
    // stays), or else leaves the settings, back to the app menu when that opened them.
    pulse(hg::Button::Cancel);
    if (!app_.settings_open()) menu_return(MenuChild::Settings);
    return;
  }
  // A battery or charging notice over the screen: ESC closes the notice, not what is under it.
  if (app_.battery_alert() || app_.charging_notice() || app_.charged_notice()) {
    app_.mark_reply_read();
    app_.close_notices_for_input();
    return;
  }
  if (!cancel_goes_back()) {
    // Nothing to go back to. The home screen names CANCEL for the sessions ("ESC shows
    // sessions"; in interpreter mode, who speaks next) in the core's own text, which the port
    // cannot change, so there ESC does what the screen says. A toast over it only goes.
    if (app_.screen() == hg::Screen::Ready && !had_toast) pulse(hg::Button::Cancel);
    return;
  }
  // With Space held, the core ends the recording on CANCEL's press; its release then acts as on
  // the home screen and opens the sessions. That is not back: close them again.
  const bool held_recording = talk_key_ && app_.screen() == hg::Screen::Listening;
  pulse(hg::Button::Cancel);
  if (held_recording && app_.screen() == hg::Screen::Dashboard) pulse(hg::Button::Cancel);
}

void KeyRouter::tick() {
  // A screen the menu opened that has closed some other way no longer leads back to it.
  if ((menu_child_ == MenuChild::Settings && !app_.settings_open()) ||
      (menu_child_ == MenuChild::Help && !ov_.help_open()))
    menu_child_ = MenuChild::None;
  // A photo is up on the camera screen: say what Enter does with it (the core's own hint
  // there only names the retake, as a tap).
  // The notice stays while the photo does: the core draws a photo once, so a notice that
  // went earlier would leave its rows behind on it.
  const bool shot = app_.camera_open() && hooks_.camera_shot && hooks_.camera_shot();
  if (shot && !shot_hinted_) ov_.toast(tr(Str::PhotoKeys), hooks_.now(), kShotHintMs);
  if (!shot && shot_hinted_) ov_.end_toast();
  shot_hinted_ = shot;
  // The question's composer closed without Enter (ESC, Ctrl+C, another screen): no photo goes.
  if (photo_ask_ && !ov_.composing()) drop_photo(tr(Str::PhotoDropped));
  // A spoken question that never became a turn (too short, cancelled): the same.
  if (!photo_resend_.empty() && static_cast<int32_t>(hooks_.now() - photo_resend_at_) >= 0 && !app_.in_turn()) {
    const std::string question = std::move(photo_resend_);
    photo_resend_.clear();
    send_photo(question);
  }
  if (photo_voice_) {
    if (talk_key_ || app_.in_turn()) photo_voice_idle_at_ = 0;
    else if (!photo_voice_idle_at_) photo_voice_idle_at_ = hooks_.now() | 1u;
    else if (hooks_.now() - photo_voice_idle_at_ >= kPhotoVoiceIdleMs) drop_photo(tr(Str::PhotoNothingHeard));
  }
  if (!repeat_code_) return;
  const uint32_t now = hooks_.now();
  if (static_cast<int32_t>(now - repeat_next_) < 0) return;
  repeat_next_ = now + kRepeatEveryMs;
  press(repeat_code_, true);
}

}  // namespace cz
