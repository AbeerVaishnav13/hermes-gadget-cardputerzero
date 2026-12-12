// Port-layer tests: storage, PNG, the panel copy, the key router and the
// composer against the real hg::App, the control socket, the network watch.
#include <linux/input-event-codes.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <thread>

#include "audio/system_volume.hpp"
#include "check.hpp"
#include "control.hpp"
#include "file_storage.hpp"
#include "harness.hpp"
#include "main_loop.hpp"
#include "network.hpp"
#include "png.hpp"

#ifndef CZ_TEST_DIR
#error CZ_TEST_DIR must name a scratch directory
#endif

namespace czt {
void Rig::type(const std::string& s) {
  for (char ch : s) {
    for (uint16_t code = 1; code < 256; ++code) {
      if (cz::key_char(code, false) == ch) {
        tap(code);
        break;
      }
      if (cz::key_char(code, true) == ch && cz::key_char(code, false) != ch) {
        key(KEY_LEFTSHIFT, 1);
        tap(code);
        key(KEY_LEFTSHIFT, 0);
        break;
      }
    }
  }
}
}  // namespace czt

namespace {

std::string scratch(const std::string& name) {
  const std::string d = std::string(CZ_TEST_DIR) + "/" + name;
  std::string cmd = "rm -rf '" + d + "'";
  (void)!std::system(cmd.c_str());
  cz::make_private_dir(d);
  return d;
}

void write_file(const std::string& p, const std::string& text) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << text;
}

}  // namespace

// --- storage ------------------------------------------------------------------

TEST("storage: a fresh directory loads empty and keeps what is set, 0600 in a 0700 dir") {
  const std::string d = scratch("storage1") + "/state";
  cz::FileStorage s(d);
  CHECK(s.load());
  CHECK(!s.get("device_key"));
  CHECK(s.set("device_key", "abc"));
  CHECK(s.set("volume", "70"));
  s.erase("volume");
  cz::FileStorage again(d);
  CHECK(again.load());
  CHECK_EQ(again.get("device_key").value_or(""), std::string("abc"));
  CHECK(!again.get("volume"));
  struct stat st{};
  CHECK(stat(s.path().c_str(), &st) == 0);
  CHECK_EQ(st.st_mode & 0777, 0600u);
  CHECK(stat(d.c_str(), &st) == 0);
  CHECK_EQ(st.st_mode & 0777, 0700u);
}

TEST("storage: a damaged file stops start-up instead of minting a new identity") {
  const std::string d = scratch("storage2");
  write_file(d + "/device.json", "{\"device_key\": \"abc\"");
  cz::FileStorage s(d);
  std::string err;
  CHECK(!s.load(&err));
  CHECK(err.find("damaged") != std::string::npos);
}

// --- png ----------------------------------------------------------------------

TEST("png: an RGB565 picture survives encode and decode") {
  std::vector<uint16_t> px(40 * 30);
  for (size_t i = 0; i < px.size(); ++i) px[i] = static_cast<uint16_t>(i * 2654435761u >> 16);
  const std::string p = scratch("png") + "/a.png";
  CHECK(cz::write_png_rgb565(p, px.data(), 40, 30, false));
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  CHECK(cz::read_png_rgb(p, rgb, w, h));
  CHECK_EQ(w, 40);
  CHECK_EQ(h, 30);
  bool same = true;
  for (size_t i = 0; i < px.size(); ++i) {
    const uint16_t c = static_cast<uint16_t>(((rgb[i * 3] >> 3) << 11) | ((rgb[i * 3 + 1] >> 2) << 5) | (rgb[i * 3 + 2] >> 3));
    same = same && c == px[i];
  }
  CHECK(same);
}

// --- panel copy ----------------------------------------------------------------

TEST("display: rows reach a 16 bpp panel unchanged and read back the same") {
  cz::PanelDisplay d(cz::DisplayConfig{320, 170, "", 0, 1, 0});
  std::vector<uint8_t> mem(640 * 170, 0);
  d.attach_memory(mem.data(), 320, 170, 16, 640);
  for (int i = 0; i < 320 * 170; ++i) d.framebuffer()[i] = static_cast<uint16_t>(i);
  d.flush(0, 170);
  std::vector<uint16_t> back;
  CHECK(d.read_panel(back));
  CHECK(back == d.snapshot());
}

TEST("display: a 180-degree panel and a 32 bpp panel get the same picture") {
  for (int rot : {180, 90}) {
    cz::PanelDisplay d(cz::DisplayConfig{320, 170, "", rot, 1, 0});
    const int w = rot == 90 ? 170 : 320, h = rot == 90 ? 320 : 170;
    std::vector<uint8_t> mem(static_cast<size_t>(w) * h * 4, 0);
    d.attach_memory(mem.data(), w, h, 32, w * 4);
    for (int i = 0; i < 320 * 170; ++i) d.framebuffer()[i] = static_cast<uint16_t>((i * 31) & 0xffff);
    d.flush(0, 170);
    std::vector<uint16_t> back;
    CHECK(d.read_panel(back));
    CHECK(back == d.snapshot());
  }
}

TEST("display: the launcher's framebuffer search prefers its variable, then fb_lcd") {
  const std::string root = scratch("fbroot");
  mkdir((root + "/dev").c_str(), 0700);
  mkdir((root + "/proc").c_str(), 0700);
  write_file(root + "/dev/fb0", "");
  write_file(root + "/dev/fb1", "");
  write_file(root + "/proc/fb", "0 vc4drmfb\n1 panel-mipi-dbid\n");
  CHECK_EQ(cz::find_framebuffer(root), root + "/dev/fb1");
  write_file(root + "/dev/fb_lcd", "");
  CHECK_EQ(cz::find_framebuffer(root), root + "/dev/fb_lcd");
}

// --- keys -----------------------------------------------------------------------

TEST("keys: the base and Sym layers type what the keys show") {
  CHECK_EQ(cz::key_char(KEY_A, false), 'a');
  CHECK_EQ(cz::key_char(KEY_A, true), 'A');
  CHECK_EQ(cz::key_char(KEY_1, false), '1');
  CHECK_EQ(cz::key_char(KEY_SPACE, false), ' ');
  CHECK_EQ(cz::key_char(KEY_LEFTBRACE, false), '!');  // Sym+1
  CHECK_EQ(cz::key_char(KEY_KATAKANAHIRAGANA, false), '?');  // Sym+M
  CHECK_EQ(cz::key_char(KEY_KP0, false), '"');
  CHECK_EQ(cz::key_char(KEY_TAB, false), 0);
}

TEST("keys: typing on Ready opens the composer and Enter sends the text") {
  czt::Rig r;
  r.online();
  CHECK(r.app->paired());
  CHECK(r.keys->can_type());
  r.type("Hi there?");
  CHECK(r.overlay.composing());
  CHECK_EQ(r.overlay.draft(), std::string("Hi there?"));
  r.tap(KEY_ENTER);
  CHECK(!r.overlay.composing());
  const auto* text = r.sys.last("text");
  CHECK(text != nullptr);
  if (text) CHECK_EQ((*text)["text"].as_string(), std::string("Hi there?"));
}

TEST("keys: the composer edits: cursor, backspace with repeat, delete, history") {
  czt::Rig r;
  r.online();
  r.type("abc");
  r.tap(KEY_LEFT);
  r.tap(KEY_BACKSPACE);
  CHECK_EQ(r.overlay.draft(), std::string("ac"));
  r.tap(KEY_DELETE);
  CHECK_EQ(r.overlay.draft(), std::string("a"));
  r.type("xyzxyz");
  r.key(KEY_BACKSPACE, 1);
  r.advance(cz::KeyRouter::kRepeatDelayMs + 2 * cz::KeyRouter::kRepeatEveryMs + 35);
  r.key(KEY_BACKSPACE, 0);
  CHECK_EQ(r.overlay.draft().size(), 3u);  // the press and three repeats
  r.tap(KEY_ENTER);
  r.server(R"({"type":"turn.end","turn":"","outcome":"cancelled"})");  // the host gives up the turn
  r.advance(50);
  r.type("second");
  r.tap(KEY_UP);
  CHECK_EQ(r.overlay.draft(), std::string("axy"));
  r.tap(KEY_DOWN);
  CHECK_EQ(r.overlay.draft(), std::string("second"));
  r.tap(KEY_ESC);
  CHECK(!r.overlay.composing());
  CHECK_EQ(r.sys.count("text"), 1u);
}

TEST("keys: a short ESC is CANCEL, a long one is left to the launcher") {
  czt::Rig r;
  r.online();
  r.server(R"({"type":"display","title":"Card","body":"Hello","ttl_s":0})");
  r.advance(50);
  CHECK(r.app->screen() == hg::Screen::Card);
  r.tap(KEY_ESC, 1200);  // held past the launcher's hint: not ours
  CHECK(r.app->screen() == hg::Screen::Card);
  r.tap(KEY_ESC, 80);
  CHECK(r.app->screen() != hg::Screen::Card);
}

TEST("keys: holding Space records and releasing sends; Tab does not record") {
  czt::Rig r;
  r.online();
  const size_t audio = r.sys.count("audio.start");
  r.key(KEY_TAB, 1);
  r.advance(600);
  CHECK(r.app->screen() == hg::Screen::Ready);
  CHECK(!r.mic.on);
  r.key(KEY_TAB, 0);
  r.advance(50);
  CHECK_EQ(r.sys.count("audio.start"), audio);

  r.key(KEY_SPACE, 1);
  r.advance(600);
  CHECK(r.app->screen() == hg::Screen::Listening);
  CHECK(r.mic.on);
  r.key(KEY_SPACE, 0);
  r.advance(50);
  CHECK(r.app->screen() != hg::Screen::Listening);
  CHECK(!r.mic.on);
}

TEST("keys: y and n answer a question, digits pick a choice") {
  czt::Rig r;
  r.online();
  r.server(R"({"type":"prompt","id":"q1","title":"Allow?","text":"rm -rf build"})");
  r.advance(700);  // presses in the first 0.6 s are ignored
  CHECK(r.app->screen() == hg::Screen::Prompt);
  r.tap(KEY_N);
  const auto* reply = r.sys.last("prompt.reply");
  CHECK(reply != nullptr);
  if (reply) CHECK_EQ((*reply)["answer"].as_string(), std::string("no"));
  r.server(R"({"type":"choice","id":"c1","title":"Which?","options":["A","B","C"]})");
  r.advance(700);
  CHECK(r.app->screen() == hg::Screen::Choice);
  r.tap(KEY_3);
  const auto* pick = r.sys.last("choice.reply");
  CHECK(pick != nullptr);
  if (pick) CHECK_EQ((*pick)["index"].as_int(-1), 2);
}

TEST("keys: Ctrl+N starts a new session, F2 opens settings where F/X move and Enter selects") {
  czt::Rig r;
  r.online();
  r.key(KEY_LEFTCTRL, 1);
  r.tap(KEY_N);
  r.key(KEY_LEFTCTRL, 0);
  CHECK_EQ(r.sys.count("session.new"), 1u);
  r.tap(KEY_F2);
  CHECK(r.app->settings_open());
  CHECK(!r.keys->can_type());
  const std::string before = r.app->model().detail;
  r.tap(KEY_X);  // down, not a letter: nothing can be typed in the menu
  CHECK(!r.overlay.composing());
  CHECK(r.app->model().detail != before);
  r.tap(KEY_F2);
  CHECK(!r.app->settings_open());
}

TEST("keys: volume and brightness keys change the settings and say so") {
  czt::Rig r;
  r.online();
  r.app->console("set volume 50");
  r.tap(KEY_VOLUMEUP);
  CHECK(r.app->console("get volume").find("\"value\":\"60\"") != std::string::npos);
  r.tap(KEY_MUTE);
  CHECK(r.app->console("get volume").find("\"value\":\"0\"") != std::string::npos);
  r.tap(KEY_MUTE);
  CHECK(r.app->console("get volume").find("\"value\":\"60\"") != std::string::npos);
  r.tap(KEY_BRIGHTNESSDOWN);
  CHECK(!r.toasts.empty());
  r.tap(KEY_SYSRQ);
  CHECK_EQ(r.screenshots, 1);
}

TEST("keys: with a system volume Fn+S/D/A step it and show what it says") {
  std::vector<int> steps;
  czt::Rig r(nullptr, [&steps](int d) {
    steps.push_back(d);
    return std::string("Volume 50%");
  });
  r.online();
  r.app->console("set volume 70");
  r.tap(KEY_VOLUMEUP);
  r.tap(KEY_VOLUMEDOWN);
  r.tap(KEY_MUTE);
  CHECK(steps == std::vector<int>({1, -1, 0}));
  CHECK_EQ(r.toasts.back(), std::string("Volume 50%"));
  // The key router leaves the core's setting to the system volume.
  CHECK(r.app->console("get volume").find("\"value\":\"70\"") != std::string::npos);
}

namespace {
struct SinkDouble final : cz::audio::SinkMixer {
  cz::audio::SinkLevel level{40, false};
  int writes = 0;
  std::optional<cz::audio::SinkLevel> read() override { return level; }
  bool set_percent(int p) override { level.percent = p; ++writes; return true; }
  bool set_muted(bool m) override { level.muted = m; ++writes; return true; }
};
struct NullOut final : hg::AudioOut {
  bool begin(uint32_t) override { return true; }
  void write(const int16_t*, size_t) override {}
  void end() override {}
  void abort() override {}
  bool busy() const override { return false; }
};
std::string core_volume(hg::App& app) {
  const std::string r = app.console("get volume");
  const size_t at = r.find("\"value\":\"");
  return at == std::string::npos ? std::string() : r.substr(at + 9, r.find('"', at + 9) - at - 9);
}
}  // namespace

TEST("system volume: keys, the core's setting and speaker.volume are one control") {
  SinkDouble sink;
  cz::audio::SystemVolume sv(&sink);
  cz::audio::SystemVolumeSpeaker spk(std::make_unique<NullOut>(), sv);
  auto key = [&sv](int d) {
    return cz::audio::volume_notice(
        sv.key(d > 0 ? cz::audio::VolumeKey::Up : d < 0 ? cz::audio::VolumeKey::Down : cz::audio::VolumeKey::Mute));
  };
  czt::Rig r(&spk, key);
  sv.set_core_writer([&r](int p) { r.app->console("set volume " + std::to_string(p)); });
  CHECK_EQ(sink.writes, 0);  // App::begin applied its stored 70 before the sync: not to the sink
  sv.sync();
  CHECK_EQ(core_volume(*r.app), std::string("40"));  // the settings list shows the system's value
  r.online();
  // The agent's speaker.volume sets the system volume.
  r.server(R"({"type":"action","id":"a1","name":"speaker.volume","args":{"percent":30}})");
  CHECK_EQ(sink.level.percent, 30);
  CHECK_EQ(core_volume(*r.app), std::string("30"));
  // The settings list writes the setting through the console: the system follows.
  r.app->console("set volume 60");
  CHECK_EQ(sink.level.percent, 60);
  // Changed outside; a brightness key reloads the core's settings without overriding it.
  sink.level.percent = 90;
  const int writes = sink.writes;
  r.tap(KEY_BRIGHTNESSDOWN);
  CHECK_EQ(sink.writes, writes);
  CHECK_EQ(sink.level.percent, 90);
  // The next volume key starts from the system's value.
  r.tap(KEY_VOLUMEDOWN);
  CHECK_EQ(sink.level.percent, 80);
  CHECK_EQ(r.toasts.back(), std::string("Volume 80%"));
  CHECK_EQ(core_volume(*r.app), std::string("80"));
  r.tap(KEY_MUTE);
  CHECK(sink.level.muted);
  CHECK_EQ(sink.level.percent, 80);
  CHECK_EQ(r.toasts.back(), std::string("Muted"));
  CHECK_EQ(core_volume(*r.app), std::string("0"));
  r.tap(KEY_VOLUMEUP);
  CHECK(!sink.level.muted);
  CHECK_EQ(sink.level.percent, 90);
  CHECK_EQ(core_volume(*r.app), std::string("90"));
}

TEST("keys: Fn+H shows the key page over the screen and any key closes it") {
  czt::Rig r;
  r.online();
  r.tap(KEY_HELP);
  CHECK(r.overlay.help_open());
  r.tap(KEY_DOWN);
  CHECK(r.overlay.help_open());
  r.tap(KEY_ESC);
  CHECK(!r.overlay.help_open());
}

// --- main loop and control socket --------------------------------------------

TEST("control: a command runs on the app thread and its reply comes back") {
  cz::MainLoop loop;
  const std::string sock = scratch("ctl") + "/control.sock";
  const auto app_thread = std::this_thread::get_id();
  bool on_app_thread = false;
  cz::ControlSocket ctl(loop, [&](const std::string& line) {
    on_app_thread = std::this_thread::get_id() == app_thread;
    return "@echo " + line;
  });
  CHECK(ctl.start(sock));
  std::string reply;
  std::thread client([&] { reply = cz::control_request(sock, "status now"); });
  for (int i = 0; i < 200 && reply.empty(); ++i) loop.run_once(10);
  client.join();
  CHECK_EQ(reply, std::string("@echo status now"));
  CHECK(on_app_thread);
  struct stat st{};
  CHECK(stat(sock.c_str(), &st) == 0);
  CHECK_EQ(st.st_mode & 0777, 0600u);
}

// --- network --------------------------------------------------------------------

TEST("network: a default route over wlan0 is up, loopback alone is not") {
  const std::string root = scratch("net");
  mkdir((root + "/proc").c_str(), 0700);
  mkdir((root + "/proc/net").c_str(), 0700);
  const std::string head = "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n";
  write_file(root + "/proc/net/route", head + "wlan0\t0024A8C0\t00000000\t0001\t0\t0\t600\t00FCFFFF\t0\t0\t0\n");
  write_file(root + "/proc/net/ipv6_route", "");
  CHECK(!cz::read_net_state(root).up);
  write_file(root + "/proc/net/route", head + "wlan0\t00000000\t0024A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n");
  const auto st = cz::read_net_state(root);
  CHECK(st.up);
  CHECK_EQ(st.detail, std::string("wlan0"));
}

// --- updates over Hermes ------------------------------------------------------------

#include "updater.hpp"

namespace {
std::vector<uint8_t> self_exe() {
  std::ifstream f("/proc/self/exe", std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
}  // namespace

TEST("update: the envelope round-trips and checks board and CPU") {
  const auto exe = self_exe();
  const auto img = cz::make_envelope("0.2.0", "cardputer-zero", exe);
  cz::Envelope env;
  std::string err;
  CHECK(cz::parse_envelope(img, env, err));
  CHECK_EQ(env.version, std::string("0.2.0"));
  CHECK_EQ(env.board, std::string("cardputer-zero"));
  CHECK(env.payload == exe);
  CHECK(cz::elf_for_this_cpu(env.payload, err));
  std::vector<uint8_t> junk = img;
  junk[0] = 0;
  CHECK(!cz::parse_envelope(junk, env, err));
  std::vector<uint8_t> not_elf(256, 7);
  CHECK(!cz::elf_for_this_cpu(not_elf, err));
  CHECK(cz::version_greater("0.1.10", "0.1.9"));
  CHECK(!cz::version_greater("0.1.0", "0.1.0"));
  CHECK(cz::version_greater("1.0", "0.9.9"));
}

TEST("update: install, probation, confirm, and a store update that wins") {
  const std::string d = scratch("updates");
  cz::SlotUpdater up(d, "cardputer-zero", false, {});
  const auto img = cz::make_envelope("0.2.0", "cardputer-zero", self_exe());
  std::string err;
  CHECK(up.begin(img.size(), err));
  for (size_t off = 0; off < img.size(); off += 4096)
    CHECK(up.write(img.data() + off, std::min<size_t>(4096, img.size() - off), err));
  CHECK(up.finish(err));
  // First start after the install: the new version on probation.
  auto boot = cz::choose_boot(d, "0.1.0");
  CHECK(boot.pending);
  CHECK_EQ(boot.exec_path, cz::slot_binary(d, "0.2.0"));
  // It never confirmed (crash, no Hermes): the next start goes back.
  boot = cz::choose_boot(d, "0.1.0");
  CHECK(boot.exec_path.empty());
  CHECK(access(cz::slot_binary(d, "0.2.0").c_str(), F_OK) != 0);
  // Install again and confirm this time: it stays.
  CHECK(up.begin(img.size(), err) && up.write(img.data(), img.size(), err) && up.finish(err));
  boot = cz::choose_boot(d, "0.1.0");
  CHECK(boot.pending);
  cz::SlotUpdater running(d, "cardputer-zero", true, {});
  CHECK(running.pending_verify());
  running.confirm();
  CHECK(!running.pending_verify());
  boot = cz::choose_boot(d, "0.1.0");
  CHECK(!boot.pending);
  CHECK_EQ(boot.exec_path, cz::slot_binary(d, "0.2.0"));
  // The store installs 0.2.0 or newer: the package wins and the slot goes.
  boot = cz::choose_boot(d, "0.2.0");
  CHECK(boot.exec_path.empty());
  cz::SlotState st;
  CHECK(cz::read_slot_state(d, st));
  CHECK(st.current.empty());
}

TEST("update: an image for another board or with a foreign payload is refused") {
  const std::string d = scratch("updates2");
  cz::SlotUpdater up(d, "cardputer-zero", false, {});
  std::string err;
  auto img = cz::make_envelope("0.2.0", "cardputer-adv", self_exe());
  CHECK(up.begin(img.size(), err) && up.write(img.data(), img.size(), err));
  CHECK(!up.finish(err));
  CHECK(err.find("cardputer-adv") != std::string::npos);
  img = cz::make_envelope("0.2.0", "cardputer-zero", std::vector<uint8_t>(4096, 1));
  CHECK(up.begin(img.size(), err) && up.write(img.data(), img.size(), err));
  CHECK(!up.finish(err));
  CHECK(!up.begin(cz::SlotUpdater::kCapacity + 1, err));
}

// --- golden images: what the panel shows at 320x170 -----------------------------------

#ifdef CZ_GOLDEN_DIR
namespace {
// Compares the panel's picture with tests/golden/<name>.png; CZ_UPDATE_GOLDEN=1 rewrites it.
bool golden(czt::Rig& r, const std::string& name) {
  const std::string path = std::string(CZ_GOLDEN_DIR) + "/" + name + ".png";
  const auto px = r.panel.snapshot();
  if (std::getenv("CZ_UPDATE_GOLDEN")) return cz::write_png_rgb565(path, px.data(), 320, 170, false);
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  if (!cz::read_png_rgb(path, rgb, w, h) || w != 320 || h != 170) return false;
  const std::string actual = std::string(CZ_TEST_DIR) + "/" + name + ".actual.png";
  for (size_t i = 0; i < px.size(); ++i) {
    const uint16_t c = static_cast<uint16_t>(((rgb[i * 3] >> 3) << 11) | ((rgb[i * 3 + 1] >> 2) << 5) | (rgb[i * 3 + 2] >> 3));
    if (c != px[i]) {
      cz::write_png_rgb565(actual, px.data(), 320, 170, false);
      std::printf("  golden %s differs at pixel %zu; actual in %s\n", name.c_str(), i, actual.c_str());
      return false;
    }
  }
  return true;
}
}  // namespace

TEST("golden: the composer, the key page and a card at 320x170") {
  czt::Rig r;
  r.online();
  r.advance(500);
  r.type("Hello gadget, what's up?");
  CHECK(golden(r, "composer"));
  r.tap(KEY_ESC);
  r.advance(100);
  r.tap(KEY_HELP);
  CHECK(golden(r, "key-page"));
  r.tap(KEY_ESC);
  r.server(R"({"type":"display","title":"Shopping","body":"Milk, eggs, bread and a little cheese.","ttl_s":0,"items":["Milk","Eggs","Bread"],"progress":40})");
  r.advance(200);
  CHECK(golden(r, "card-list"));
}
#endif

TEST("keys: a modifier alone lights a dark screen and does nothing else") {
  czt::Rig r;
  r.online();
  r.app->console("set screen_timeout 10");
  r.advance(45000);  // it dims first, then goes dark
  CHECK(r.app->status_json().find("\"display_sleeping\":true") != std::string::npos);
  CHECK_EQ(r.backlight, 0);
  r.tap(KEY_LEFTSHIFT);
  CHECK(r.app->status_json().find("\"display_sleeping\":false") != std::string::npos);
  CHECK(r.backlight > 0);
  CHECK(!r.overlay.composing());
}

TEST("keys: Fn+J takes a screenshot over the composer and the key page too") {
  czt::Rig r;
  r.online();
  r.type("draft");
  r.tap(KEY_SYSRQ);
  CHECK_EQ(r.screenshots, 1);
  CHECK_EQ(r.overlay.draft(), std::string("draft"));  // and leaves the draft alone
  r.tap(KEY_ESC);
  r.tap(KEY_HELP);
  r.tap(KEY_SYSRQ);
  CHECK_EQ(r.screenshots, 2);
  CHECK(r.overlay.help_open());
}
