// ESC is "back" on every screen of the core: it leaves the settings or ends a check running
// in them, closes what is open, discards a recording, stops a turn and answers a question no.
// On the home screen it opens the sessions, as the core's hint there says. Backspace outside the
// composer is the same key. The row a list is on never moves. A held ESC is the launcher's.
#include <linux/input-event-codes.h>

#include <functional>
#include <optional>

#include "check.hpp"
#include "harness.hpp"
#include "hg/i18n.hpp"

namespace {

using hg::i18n::Msg;

// Moves the core's settings list down to the row whose title is `title`.
bool settings_to(czt::Rig& r, Msg title) {
  for (int i = 0; i < 60; ++i) {
    if (r.app->model().detail == hg::i18n::english(title)) return true;
    r.tap(KEY_DOWN);
  }
  return false;
}

const char* kDashboard = R"({"type":"dashboard","v":1,"sessions":[{"label":"cli 77de","state":"idle"}]})";

struct FakePower : hg::Power {
  hg::PowerStatus st;
  std::optional<hg::PowerStatus> read() override { return st; }
  bool power_off() override { return false; }
  std::optional<bool> external_power() override { return st.external_power; }
  void set(bool usb, uint8_t percent) {
    st.battery_present = true;
    st.battery_mv = 3900;
    st.battery_percent = percent;
    st.charging = usb;
    st.external_power = usb;
  }
};

// Runs the app until `done`, Hermes pinging as it does, for at most `ms`.
bool wait_for(czt::Rig& r, const std::function<bool()>& done, uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 100) {
    if (done()) return true;
    if (t % 5000 == 0) r.server(R"({"type":"ping"})");
    r.advance(100);
  }
  return done();
}

}  // namespace

TEST("esc: ESC and Backspace leave the settings instead of moving down their list") {
  for (uint16_t back : {uint16_t(KEY_ESC), uint16_t(KEY_BACKSPACE)}) {
    czt::Rig r;
    r.online();
    r.tap(KEY_F2);
    CHECK(r.app->settings_open());
    r.tap(KEY_DOWN);
    CHECK_EQ(r.app->model().settings_sel, 1);
    r.tap(back);
    CHECK(!r.app->settings_open());
    CHECK(r.app->screen() == hg::Screen::Ready);
  }
}

TEST("esc: a running hardware check ends on ESC and its row stays selected; ESC again leaves") {
  for (Msg check : {Msg::MicCheck, Msg::DisplayCheck, Msg::InputCheck}) {
    czt::Rig r;
    r.online();
    r.tap(KEY_F2);
    CHECK(settings_to(r, check));
    const int row = r.app->model().settings_sel;
    r.tap(KEY_ENTER);  // starts the check
    CHECK(r.app->settings_open());
    CHECK(!r.app->settings_list_live());  // a check runs
    r.tap(KEY_ESC);
    CHECK(r.app->settings_open());
    CHECK(r.app->settings_list_live());  // it has ended
    CHECK_EQ(r.app->model().settings_sel, row);
    CHECK_EQ(r.app->model().detail, std::string(hg::i18n::english(check)));
    CHECK(!r.mic.on);
    r.tap(KEY_ESC);
    CHECK(!r.app->settings_open());
  }
}

TEST("esc: on the home screen ESC does what the screen says (sessions); ESC closes them, F3 too") {
  czt::Rig r;
  r.online();
  r.server(kDashboard);
  r.advance(50);
  CHECK(r.app->screen() == hg::Screen::Ready);
  CHECK(r.app->model().detail.find("ESC shows sessions") != std::string::npos);  // the core's hint
  r.tap(KEY_ESC);
  CHECK(r.app->screen() == hg::Screen::Dashboard);
  r.tap(KEY_ESC);
  CHECK(r.app->screen() == hg::Screen::Ready);
  r.tap(KEY_F3);
  CHECK(r.app->screen() == hg::Screen::Dashboard);
  r.tap(KEY_ESC);
  CHECK(r.app->screen() == hg::Screen::Ready);
  // A toast goes at once, and nothing opens under it.
  r.overlay.toast("Volume 60%", r.sys.clock);
  r.tap(KEY_ESC);
  CHECK(!r.overlay.toast_showing());
  CHECK(r.app->screen() == hg::Screen::Ready);
}

TEST("esc: a charging notice closes on ESC, and only the notice") {
  czt::Rig r;
  FakePower power;
  power.set(false, 50);
  r.hal.power = &power;
  r.online();
  r.server(kDashboard);
  wait_for(r, [] { return false; }, 70000);  // a battery-only reading first
  power.set(true, 50);
  CHECK(wait_for(r, [&] { return r.app->charging_notice(); }, 70000));
  CHECK(r.app->screen() == hg::Screen::Charging);
  r.tap(KEY_ESC);
  CHECK(!r.app->charging_notice());
  CHECK(r.app->screen() == hg::Screen::Ready);
}

TEST("esc: Backspace outside the composer does not repeat: one step back, not two") {
  czt::Rig r;
  r.online();
  r.server(kDashboard);
  r.advance(50);
  r.tap(KEY_F3);
  CHECK(r.app->screen() == hg::Screen::Dashboard);
  r.key(KEY_BACKSPACE, 1);
  r.advance(cz::KeyRouter::kRepeatDelayMs + 2 * cz::KeyRouter::kRepeatEveryMs + 35);  // the press and three repeats
  r.key(KEY_BACKSPACE, 0);
  r.advance(20);
  CHECK(r.app->screen() == hg::Screen::Ready);  // closed once, and nothing opened again
}

TEST("esc: a question is answered no, a choice cancelled, a turn stopped, a recording discarded") {
  czt::Rig r;
  r.online();
  r.server(kDashboard);
  r.server(R"({"type":"prompt","id":"q1","title":"Allow?","text":"rm -rf build"})");
  r.advance(700);  // presses in the first 0.6 s are ignored
  CHECK(r.app->screen() == hg::Screen::Prompt);
  r.tap(KEY_ESC);
  const auto* reply = r.sys.last("prompt.reply");
  CHECK(reply != nullptr);
  if (reply) CHECK_EQ((*reply)["answer"].as_string(), std::string("no"));
  r.server(R"({"type":"choice","id":"c1","title":"Which?","options":["A","B","C"]})");
  r.advance(700);
  CHECK(r.app->screen() == hg::Screen::Choice);
  const int sel = r.app->model().item_sel;
  r.tap(KEY_ESC);
  const auto* pick = r.sys.last("choice.reply");
  CHECK(pick != nullptr);
  if (pick) CHECK((*pick)["cancelled"].as_bool(false));
  CHECK(r.app->screen() != hg::Screen::Choice);
  CHECK_EQ(sel, 0);
  // A typed message starts a turn; ESC stops it.
  r.app->submit_text("hello");
  r.advance(20);
  CHECK(r.app->in_turn());
  r.tap(KEY_ESC);
  CHECK(r.sys.last("cancel") != nullptr);
  CHECK(!r.app->in_turn());
  CHECK(r.app->screen() == hg::Screen::Ready);
  // Space held: ESC discards the recording; releasing Space then sends nothing.
  r.key(KEY_SPACE, 1);
  r.advance(600);
  CHECK(r.app->screen() == hg::Screen::Listening);
  const size_t ends = r.sys.count("audio.end");
  r.tap(KEY_ESC);
  CHECK(r.app->screen() != hg::Screen::Listening);
  CHECK(!r.mic.on);
  r.key(KEY_SPACE, 0);
  r.advance(50);
  CHECK_EQ(r.sys.count("audio.end"), ends);
  CHECK(r.app->screen() == hg::Screen::Ready);
}

TEST("esc: widgets, cards and the key page close") {
  czt::Rig r;
  r.online();
  r.server(R"({"type":"dashboard","v":2,"sessions":[],"widgets":[)"
           R"({"kind":"value","label":"Office","value":"22.0"},{"kind":"progress","label":"Backup","percent":90}]})");
  r.advance(50);
  r.tap(KEY_F4);
  CHECK(r.app->screen() == hg::Screen::Widget);
  r.tap(KEY_RIGHT);
  CHECK_EQ(int(r.app->model().widget_index), 1);
  r.tap(KEY_ESC);
  CHECK(r.app->screen() == hg::Screen::Ready);
  r.server(R"({"type":"display","title":"Card","body":"Hello","ttl_s":0})");
  r.advance(50);
  CHECK(r.app->screen() == hg::Screen::Card);
  r.tap(KEY_ESC);
  CHECK(r.app->screen() == hg::Screen::Ready);
  r.tap(KEY_HELP);
  CHECK(r.overlay.help_open());
  r.tap(KEY_ESC);
  CHECK(!r.overlay.help_open());
  CHECK(r.app->screen() == hg::Screen::Ready);
}

TEST("esc: a held ESC is the launcher's; neither it nor the core's own held CANCEL starts a session") {
  czt::Rig r;
  r.online();
  r.server(kDashboard);
  r.advance(50);
  const size_t before = r.sys.count("session.new");
  r.tap(KEY_ESC, 3200);  // the launcher ends the app at 3 s
  CHECK_EQ(r.sys.count("session.new"), before);
  CHECK(r.app->screen() == hg::Screen::Ready);  // and the key did nothing in the app
  // A CANCEL held in the core itself, as the control socket's `press cancel` holds it: the
  // device's profile has no CANCEL hold (DeviceProfile::cancel_hold).
  r.app->on_button(hg::Button::Cancel, true);
  r.advance(3200);
  CHECK_EQ(r.sys.count("session.new"), before);
  r.app->on_button(hg::Button::Cancel, false);
  r.advance(50);
  CHECK_EQ(r.sys.count("session.new"), before);
  // Interpreter mode is not left by a hold either.
  r.server(R"({"type":"interpret","on":true,"label":"ES > EN"})");
  r.advance(50);
  CHECK(r.app->status_json().find("\"interpret\":\"ES > EN\"") != std::string::npos);
  r.app->on_button(hg::Button::Cancel, true);
  r.advance(3200);
  CHECK(r.app->status_json().find("\"interpret\":\"ES > EN\"") != std::string::npos);
  r.app->on_button(hg::Button::Cancel, false);
  r.advance(50);
  CHECK_EQ(r.sys.count("session.new"), before);
  r.server(R"({"type":"interpret","on":false})");
  r.advance(50);
  // Ctrl+N is the way to a new session.
  r.key(KEY_LEFTCTRL, 1);
  r.tap(KEY_N);
  r.key(KEY_LEFTCTRL, 0);
  CHECK_EQ(r.sys.count("session.new"), before + 1);
}

TEST("esc: in the settings ESC is the core's back key, and their hint says so") {
  czt::Rig r;
  r.online();
  r.tap(KEY_F2);  // the rig has no app menu: F2 opens the core's settings
  CHECK(r.app->settings_open());
  CHECK_EQ(r.app->model().hint, std::string(cz::device_profile().talk_label) + ": change | ESC: back");
  CHECK(settings_to(r, Msg::InputCheck));
  const int row = r.app->model().settings_sel;
  r.tap(KEY_ENTER);
  CHECK(!r.app->settings_list_live());
  r.tap(KEY_ESC);  // ends the check: the core says so, and the row stays
  CHECK(r.app->settings_list_live());
  CHECK_EQ(r.app->model().settings_sel, row);
  CHECK(r.app->model().body.find(hg::i18n::english(Msg::CheckStopped)) != std::string::npos);
  r.tap(KEY_ESC);
  CHECK(!r.app->settings_open());
  CHECK_EQ(r.menu_backs, 0);  // not opened from the app menu: home
  // Opened from the app menu (F2 there), ESC goes back to the menu.
  CHECK(r.app->open_settings());
  r.keys->opened_from_menu();
  r.tap(KEY_DOWN);
  r.tap(KEY_ESC);
  CHECK(!r.app->settings_open());
  CHECK_EQ(r.menu_backs, 1);
}
