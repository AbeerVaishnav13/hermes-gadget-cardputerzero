// Hermes Gadget for the M5Stack CardputerZero: wires the CardputerZero drivers
// to the Hermes Gadget SDK's portable core (hg::App) and runs the app loop.
//
//   hermes-gadget [--config FILE] [--state-dir DIR] [--server URL] [--headless]
//   hermes-gadget ctl [--socket PATH] <command ...>     talk to a running app
//   hermes-gadget --version
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "drivers.hpp"
#include "setup_probe.hpp"
#include "port/setup.hpp"
#include "hg/app.hpp"
#include "hg/font.hpp"
#include "port/config.hpp"
#include "port/control.hpp"
#include "port/display.hpp"
#include "port/evdev.hpp"
#include "port/file_storage.hpp"
#include "port/font_choice.hpp"
#include "port/keys.hpp"
#include "port/linux_system.hpp"
#include "port/main_loop.hpp"
#include "port/network.hpp"
#include "port/overlay.hpp"
#include "port/png.hpp"
#include "port/profile.hpp"
#include "port/rocky_apt_process.hpp"
#include "port/updater.hpp"
#include "text/strings.hpp"

#ifndef CZ_VERSION
#define CZ_VERSION "0.0.0"
#endif
#ifndef CZ_BOARD
#define CZ_BOARD "cardputer-zero"
#endif
// The program holds this file twice, once per line pitch (src/launcher.cpp): each build's
// entry has its own name.
#ifndef CZ_ENTRY
#define CZ_ENTRY cz_run
#endif
extern "C" int CZ_ENTRY(int argc, char** argv);

namespace {

constexpr uint32_t kStartHintMs = 6000;  // the "Fn+H for hotkeys" at the start

std::atomic<bool> g_quit{false};
void on_signal(int) { g_quit = true; }

// evdev key names for the control socket's `key` command.
const std::map<std::string, uint16_t>& key_names() {
  static const std::map<std::string, uint16_t> m = [] {
    std::map<std::string, uint16_t> k = {
        {"ESC", KEY_ESC}, {"TAB", KEY_TAB}, {"ENTER", KEY_ENTER}, {"SPACE", KEY_SPACE}, {"BACKSPACE", KEY_BACKSPACE},
        {"DELETE", KEY_DELETE}, {"UP", KEY_UP}, {"DOWN", KEY_DOWN}, {"LEFT", KEY_LEFT}, {"RIGHT", KEY_RIGHT},
        {"HOME", KEY_HOME}, {"END", KEY_END}, {"PAGEUP", KEY_PAGEUP}, {"PAGEDOWN", KEY_PAGEDOWN},
        {"LEFTSHIFT", KEY_LEFTSHIFT}, {"LEFTCTRL", KEY_LEFTCTRL}, {"LEFTALT", KEY_LEFTALT}, {"SYSRQ", KEY_SYSRQ},
        {"HELP", KEY_HELP}, {"MUTE", KEY_MUTE}, {"VOLUMEUP", KEY_VOLUMEUP}, {"VOLUMEDOWN", KEY_VOLUMEDOWN},
        {"BRIGHTNESSUP", KEY_BRIGHTNESSUP}, {"BRIGHTNESSDOWN", KEY_BRIGHTNESSDOWN}, {"PLAYPAUSE", KEY_PLAYPAUSE},
        {"F1", KEY_F1}, {"F2", KEY_F2}, {"F3", KEY_F3}, {"F4", KEY_F4}, {"F5", KEY_F5}, {"F6", KEY_F6},
        {"F7", KEY_F7}, {"F8", KEY_F8}, {"F9", KEY_F9}, {"F10", KEY_F10}, {"F11", KEY_F11}, {"F12", KEY_F12},
    };
    const char* letters = "QWERTYUIOPASDFGHJKLZXCVBNM";
    const uint16_t lcodes[] = {KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P, KEY_A, KEY_S, KEY_D,
                               KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L, KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M};
    for (int i = 0; letters[i]; ++i) k[std::string(1, letters[i])] = lcodes[i];
    const uint16_t dcodes[] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    for (int i = 0; i < 10; ++i) k[std::string(1, static_cast<char>('0' + i))] = dcodes[i];
    return k;
  }();
  return m;
}

uint16_t key_code(const std::string& name) {
  const auto& m = key_names();
  auto it = m.find(name);
  if (it != m.end()) return it->second;
  char* end = nullptr;
  const long v = std::strtol(name.c_str(), &end, 10);
  return (end && *end == 0 && v > 0 && v < KEY_MAX) ? static_cast<uint16_t>(v) : 0;
}

std::string word(std::string& rest) {
  const size_t sp = rest.find(' ');
  std::string w = rest.substr(0, sp);
  rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
  return w;
}

long rss_kb() {
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line))
    if (line.rfind("VmRSS:", 0) == 0) return std::strtol(line.c_str() + 6, nullptr, 10);
  return -1;
}

long mem_available_mb() {
  std::ifstream f("/proc/meminfo");
  std::string line;
  while (std::getline(f, line))
    if (line.rfind("MemAvailable:", 0) == 0) return std::strtol(line.c_str() + 13, nullptr, 10) / 1024;
  return -1;
}

std::string timestamp() {
  time_t t = time(nullptr);
  tm lt{};
  localtime_r(&t, &lt);
  char buf[32];
  strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &lt);
  return buf;
}

int ctl_main(int argc, char** argv) {
  std::string sock = cz::default_state_dir() + "/control.sock";
  std::string line;
  for (int i = 2; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--socket" && i + 1 < argc) {
      sock = argv[++i];
      continue;
    }
    if (!line.empty()) line += ' ';
    line += a;
  }
  if (line.empty()) {
    std::fprintf(stderr, "usage: hermes-gadget ctl [--socket PATH] <command>   (try: ctl help)\n");
    return 2;
  }
  const std::string reply = cz::control_request(sock, line, 30000);
  if (reply.empty()) {
    std::fprintf(stderr, "no answer on %s (is the app running?)\n", sock.c_str());
    return 1;
  }
  std::printf("%s\n", reply.c_str());
  return reply.rfind("@error", 0) == 0 ? 1 : 0;
}

}  // namespace

int CZ_ENTRY(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "ctl") == 0) return ctl_main(argc, argv);

  cz::Config cfg;
  std::string config_path;  // --config; empty: the default
  bool from_slot = false, slot_pending = false, headless = false;
  bool resume_language = false;  // restarted for another font from the settings' Language row
  std::string server_override, state_override, launch_path = argv[0];
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](std::string& out) {
      if (i + 1 < argc) out = argv[++i];
    };
    if (a == "--version") {
      std::printf("hermes-gadget %s (board %s)\n", CZ_VERSION, CZ_BOARD);
      return 0;
    } else if (a == "--help" || a == "-h") {
      std::printf("usage: hermes-gadget [--config FILE] [--state-dir DIR] [--server URL] [--headless]\n"
                  "       hermes-gadget ctl [--socket PATH] <command>\n");
      return 0;
    } else if (a == "--config") {
      next(config_path);
    } else if (a == "--state-dir") {
      next(state_override);
    } else if (a == "--server") {
      next(server_override);
    } else if (a == "--headless") {
      headless = true;
    } else if (a == "--from-slot") {
      from_slot = true;
    } else if (a == "--slot-pending") {
      slot_pending = true;
    } else if (a == "--launch-path") {
      next(launch_path);
    } else if (a == "--resume-language") {
      resume_language = true;
    }
  }
  // The first start of 0.1.1 takes over the default directories 0.1.0 used
  // under the package's old name (src/port/config.hpp); the lines go to the log below.
  std::vector<std::string> moved;
  config_path = cz::resolve_config_path(config_path, !from_slot, moved);
  std::string err;
  if (!cz::load_config(config_path, cfg, &err)) {
    std::fprintf(stderr, "config: %s\n", err.c_str());
    return 2;
  }
  if (!server_override.empty()) cfg.server = server_override;
  if (!state_override.empty()) cfg.state_dir = state_override;
  cfg.state_dir = cz::resolve_state_dir(cfg.state_dir, !from_slot, moved);
  if (headless) cfg.display_device.clear();
  if (cfg.update_dir.empty()) cfg.update_dir = cfg.state_dir + "/updates";
  const bool updates = cfg.updates == "hermes";

  // A newer update slot runs in place of this binary (before anything opens a device).
  if (updates && !from_slot) {
    char self[4096];
    const ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n > 0) launch_path = std::string(self, static_cast<size_t>(n));
    const cz::BootChoice boot = cz::choose_boot(cfg.update_dir, CZ_VERSION);
    if (!boot.note.empty()) std::fprintf(stderr, "update: %s\n", boot.note.c_str());
    if (!boot.exec_path.empty()) {
      for (const auto& m : moved) std::fprintf(stderr, "main: %s\n", m.c_str());
      std::vector<std::string> args = {boot.exec_path};
      for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
      args.emplace_back("--from-slot");
      args.emplace_back("--launch-path");
      args.push_back(launch_path);
      if (boot.pending) args.emplace_back("--slot-pending");
      std::vector<char*> cargv;
      for (auto& s : args) cargv.push_back(s.data());
      cargv.push_back(nullptr);
      execv(cargv[0], cargv.data());
      std::fprintf(stderr, "update: cannot start %s: %s\n", boot.exec_path.c_str(), std::strerror(errno));
    }
  }

  cz::LinuxSystem sys;
  if (cfg.log_level == "debug") sys.set_min_level(hg::LogLevel::Debug);
  for (const auto& m : moved) sys.log_from(hg::LogLevel::Info, "main", m);
  if (!cz::make_private_dir(cfg.state_dir)) {
    std::fprintf(stderr, "cannot create %s\n", cfg.state_dir.c_str());
    return 2;
  }
  // One app per state directory (the device identity must never run twice).
  const int lock_fd = ::open((cfg.state_dir + "/lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
    std::fprintf(stderr, "another hermes-gadget runs with %s\n", cfg.state_dir.c_str());
    return 3;
  }
  cz::FileStorage storage(cfg.state_dir);
  if (!storage.load(&err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 2;
  }
#if !HG_CJK_FONT
  // The screen's language needs the other build's font: the launcher starts that one. Nothing
  // is open yet but the lock, which the other build takes again.
  if (cz::wide_font_wanted(cfg.font, storage.get("language").value_or("en"), cfg.state_dir)) {
    ::close(lock_fd);
    return cz::kOtherFont;
  }
#endif

  signal(SIGPIPE, SIG_IGN);
  struct sigaction sa{};
  sa.sa_handler = on_signal;
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGHUP, &sa, nullptr);

  cz::MainLoop loop;
  auto log = [&sys](const char* tag) {
    return [&sys, tag](hg::LogLevel lvl, std::string msg) { sys.log_from(lvl, tag, msg); };
  };
  hg::App* app_ptr = nullptr;  // set once the app exists; driver threads post through the loop
  // Server messages the port itself wants after the core had them (app thread); set with the keys.
  std::function<void(const std::string&)> server_text;

  // --- display --------------------------------------------------------------------
  cz::DisplayConfig dcfg;
  dcfg.device = cfg.display_device;
  dcfg.rotation = cfg.rotation;
  dcfg.font_scale = static_cast<uint8_t>(cfg.font_scale);
  cz::PanelDisplay panel(dcfg);
  if (!panel.open(&err)) sys.log_from(hg::LogLevel::Warn, "display", err + "; running without the panel");
  else if (panel.has_panel()) sys.log_from(hg::LogLevel::Info, "display", "panel " + panel.device_path());
  cz::Overlay overlay(panel);
  overlay.set_bar_text([&app_ptr] { return app_ptr ? app_ptr->model().hint : std::string(); });

  // --- drivers (src/drivers.cpp) ---------------------------------------------------
  czd::Drivers drv(cfg, loop, sys, panel, [&] { return app_ptr; });

  // --- transport --------------------------------------------------------------------
  std::unique_ptr<cz::net::WsTransport> transport;
  {
    cz::net::WsCallbacks cb;
    auto current = [&](uint32_t gen) { return transport && gen == transport->generation(); };
    cb.on_open = [&, current](uint32_t gen) {
      loop.post([&, current, gen] {
        if (current(gen) && app_ptr) app_ptr->on_transport_open();
      });
    };
    cb.on_text = [&, current](uint32_t gen, std::string text) {
      loop.post([&, current, gen, text = std::move(text)] {
        if (!current(gen) || !app_ptr) return;
        app_ptr->on_transport_text(text);
        if (server_text) server_text(text);
      });
    };
    cb.on_binary = [&, current](uint32_t gen, std::vector<uint8_t> data) {
      loop.post([&, current, gen, data = std::move(data)] {
        if (current(gen) && app_ptr) app_ptr->on_transport_binary(data.data(), data.size());
      });
    };
    cb.on_closed = [&, current](uint32_t gen, std::string reason) {
      loop.post([&, current, gen, reason = std::move(reason)] {
        if (current(gen) && app_ptr) app_ptr->on_transport_closed(reason);
      });
    };
    cb.log = log("ws");
    transport = std::make_unique<cz::net::WsTransport>(std::move(cb));
  }

  // How this program starts again (after an update, or forgetting the pairing).
  std::vector<std::string> relaunch = {launch_path};
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--from-slot" || a == "--slot-pending" || a == "--resume-language") continue;
    if (a == "--launch-path") {
      ++i;
      continue;
    }
    relaunch.push_back(a);
  }

  // --- updates over Hermes (opt-in) ---------------------------------------------------
  std::unique_ptr<cz::SlotUpdater> updater;
  if (updates) updater = std::make_unique<cz::SlotUpdater>(cfg.update_dir, CZ_BOARD, slot_pending, relaunch);

  // --- the app ----------------------------------------------------------------------
  hg::Hal hal;
  hal.system = &sys;
  hal.transport = transport.get();
  hal.storage = &storage;
  hal.display = &overlay;
  hal.mic = drv.mic();
  hal.speaker = drv.speaker();
  hal.speaker_decoder = drv.decoder();
  hal.power = drv.power();
  hal.camera = drv.camera();
  hal.updater = updater.get();
  if (drv.backlight_hook()) panel.set_backlight_hook(drv.backlight_hook());

  hg::DeviceProfile profile = cz::device_profile();  // keys, faces, buffers (src/port/profile.hpp)
  profile.board = CZ_BOARD;
  profile.firmware = CZ_VERSION;
  profile.default_name = cfg.name;
  profile.default_server_url = cfg.server;
  profile.default_access_token = cfg.token;
  profile.mic_rate = static_cast<uint32_t>(cfg.mic_rate);
  profile.speaker_rate = static_cast<uint32_t>(cfg.speaker_rate);
  profile.motion_sensor = drv.has_motion();
  hg::App app(hal, profile);
  for (auto& action : drv.actions()) app.add_action(std::move(action));

  const std::string log_file = cfg.log_file.empty() ? cfg.state_dir + "/hermes-gadget.log" : cfg.log_file;
  std::FILE* log_mirror = nullptr;
  auto apply_sd_log = [&] {
    if (app.sd_log() && !log_mirror) {
      log_mirror = std::fopen(log_file.c_str(), "a");
      if (log_mirror) {
        std::fputs(sys.recent_log().c_str(), log_mirror);
        sys.set_mirror(log_mirror);
      }
    } else if (!app.sd_log() && log_mirror) {
      sys.set_mirror(nullptr);
      std::fclose(log_mirror);
      log_mirror = nullptr;
    }
  };
  app.on_setting_changed = [&](std::string_view key) {
    if (key == "sd_log") apply_sd_log();
  };
  app.current_wifi = [] { return cz::current_wifi_ssid(); };
  app.recent_log = [&sys] { return sys.recent_log(); };
  app.on_diag = [&](hg::json::Value& report) {
    hg::json::Value port = hg::json::Value::object();
    port.set("app", "hermes-gadget").set("version", CZ_VERSION).set("rss_kb", rss_kb());
    port.set("mem_available_mb", mem_available_mb());
    port.set("panel", panel.has_panel() ? panel.device_path() : std::string("none"));
    port.set("audio", cfg.audio_backend).set("queue_dropped", static_cast<double>(loop.dropped()));
    const auto st = transport->stats();
    port.set("ws_bytes_out", static_cast<double>(st.bytes_out)).set("ws_bytes_in", static_cast<double>(st.bytes_in));
    port.set("ws_refused", static_cast<double>(st.refused));
    drv.diag(port);
    if (updater) port.set("update_dir", cfg.update_dir);
    report.set("port", port);
  };
  app_ptr = &app;
  app.begin();
  cz::set_language(app.language());  // the port's own screens speak the core's language
  if (resume_language) app.open_settings_at_language();
  apply_sd_log();
  if (panel.has_panel()) panel.repaint();
  drv.start(app);

  // --- keyboard ----------------------------------------------------------------------
  cz::KeyHooks hooks;
  hooks.now = [&sys] { return sys.now_ms(); };
  hooks.help_text = [] { return std::string(cz::tr(cz::Str::KeysPage)); };
  hooks.toast = [&](const std::string& t) { overlay.toast(t, sys.now_ms()); };
  const std::string shot_dir = cfg.screenshot_dir.empty() ? cz::home_dir() + "/Pictures/Screenshots" : cfg.screenshot_dir;
  hooks.screenshot = [&] {
    std::string path = shot_dir + "/hermes-gadget-" + timestamp() + ".png";
    const auto px = panel.snapshot();
    std::string e;
    const bool ok = cz::make_private_dir(shot_dir) &&
                    cz::write_png_rgb565(path, px.data(), panel.info().width, panel.info().height, false, &e);
    overlay.toast(cz::tr(ok ? cz::Str::ScreenshotSaved : cz::Str::ScreenshotFailed), sys.now_ms());
    sys.log_from(ok ? hg::LogLevel::Info : hg::LogLevel::Warn, "shot", ok ? path : e);
  };
  // --- setup at the device, and the app's own menu (F2) ----------------------------------
  // The configuration file is where the connection lives; the core's own settings follow it.
  auto core_value = [&app](const char* key) {
    const std::string r = app.console(std::string("get ") + key);
    hg::json::Value v;
    const size_t sp = r.find(' ');
    return sp != std::string::npos && hg::json::parse(std::string_view(r).substr(sp + 1), v) ? v["value"].as_string()
                                                                                             : std::string();
  };
  if (!cfg.server.empty() && core_value("server") != cfg.server && !core_value("server").empty())
    app.console("set server " + cfg.server);
  if (!cfg.token.empty()) app.console("set token " + cfg.token);
  std::function<void()> control_stop_hook = [&] {
    drv.stop();  // the camera's subprocess must not outlive the program image
    transport->close();
  };
  auto relaunch_self = [&] {
    sys.log_from(hg::LogLevel::Info, "main", "starting again");
    control_stop_hook();
    std::vector<char*> args;
    for (auto& a : relaunch) args.push_back(a.data());
    args.push_back(nullptr);
    execv(args[0], args.data());
    std::_Exit(75);
  };
  // The language on screen decides the font, and the font is a build of the app (font_choice.hpp):
  // when the language now shown needs the other one, the program starts again and the launcher
  // picks it. The settings come back at their Language row, where the user was.
  std::string shown_language;
  bool welcomed = false;  // Hermes has said hello on this run (server_text below)
  auto follow_language = [&] {
    cz::set_language(app.language());  // the port's own screens speak the core's language
    // With the `language` setting on auto the screen is English until Hermes has named its
    // language: that English is not a choice to follow. (The build this run started in is the
    // one the language last shown needs.)
    if (!welcomed && storage.get("language").value_or("en") == "auto") return;
    const std::string code = hg::i18n::info(app.language()).code;
    if (code == shown_language) return;
    shown_language = code;
    cz::write_shown_language(cfg.state_dir, code);
    const bool wide = cfg.font == "wide" || cz::language_needs_wide(code);
    if (wide == static_cast<bool>(HG_CJK_FONT)) return;
    sys.log_from(hg::LogLevel::Info, "main", "language " + code + ": the other font");
    if (app.settings_open()) relaunch.emplace_back("--resume-language");
    relaunch_self();
  };
  czd::WsProbe probe(loop, [&app] { return app.device_id(); }, [&sys] { return sys.now_ms(); });
  // ESC on a screen the menu opened goes back to the menu, at the row it was left on.
  std::function<void()> back_to_menu;
  cz::KeyRouter* router = nullptr;  // the menu tells it which screen it opened
  bool setup_from_menu = false;     // and a setup it opened, closed unsaved, goes back too
  cz::SetupScreen::Hooks setup_hooks;
  setup_hooks.save = [&](const cz::SetupScreen::Values& v) {
    setup_from_menu = false;
    std::string e;
    if (!cz::save_connection(config_path, v.server, v.name, v.token, &e)) sys.log_from(hg::LogLevel::Warn, "setup", e);
    cfg.server = v.server;
    cfg.token = v.token;
    app.console("set name " + v.name);
    app.console("set token " + v.token);
    app.console("set server " + v.server);  // reconnects
    sys.log_from(hg::LogLevel::Info, "setup", "saved the Hermes connection");
  };
  setup_hooks.closed = [&] {
    overlay.close();
    if (std::exchange(setup_from_menu, false) && back_to_menu) back_to_menu();
  };
  setup_hooks.changed = [&] { overlay.page_changed(); };
  cz::SetupScreen setup(probe, setup_hooks);
  auto open_setup = [&](bool first_run, bool from_menu = false) {
    setup_from_menu = from_menu;
    cz::SetupScreen::Values v;
    v.server = app.server_url().empty() ? cfg.server : app.server_url();
    v.name = core_value("name").empty() ? cfg.name : core_value("name");
    v.token = cfg.token;
    setup.open(v, first_run);
    overlay.open_page([&setup](hg::Canvas& c) { setup.paint(c); });
  };
  bool apt_screen_open = false;
  bool apt_installing = false;
  bool apt_restart_pending = false;
  std::string apt_target_version;
  std::future<cz::RockyAptResult> apt_future;

  cz::AppMenu::Hooks menu_hooks;
  menu_hooks.closed = [&] {
    apt_screen_open = false;
    overlay.close();
  };
  menu_hooks.changed = [&] { overlay.page_changed(); };
  cz::AppMenu menu(menu_hooks);
  std::function<void()> open_menu;
  std::function<void()> show_apt_progress;
  std::function<void(const cz::RockyAptResult&)> show_apt_result;
  std::function<void()> start_update_check;
  std::function<void(const std::string&)> start_update_install;

  show_apt_progress = [&] {
    apt_screen_open = true;
    std::vector<cz::AppMenu::Entry> e;
    if (apt_installing) {
      const std::string title = apt_target_version.empty() ? "Installing update..." : "Installing " + apt_target_version + "...";
      e.push_back({title, "please wait", [&] { show_apt_progress(); }, ""});
    } else {
      e.push_back({"Checking for updates...", "Rocky " CZ_VERSION, [&] { show_apt_progress(); }, ""});
    }
    e.push_back({"Back", "return to menu", [&] { open_menu(); }, ""});
    menu.open(std::move(e), "Rocky updates");
    overlay.open_page([&menu](hg::Canvas& c) { menu.paint(c); });
  };

  start_update_check = [&] {
    if (apt_restart_pending) {
      show_apt_result({cz::RockyAptResult::State::Installed, apt_target_version});
      return;
    }
    if (!apt_future.valid()) {
      apt_installing = false;
      apt_target_version.clear();
      apt_future = std::async(std::launch::async, [] { return cz::rocky_apt_run(); });
    }
    show_apt_progress();
  };

  start_update_install = [&](const std::string& ver) {
    if (ver.empty()) return;
    if (cz::detail::rocky_apt_host_root_unmapped()) {
      show_apt_result(cz::detail::rocky_apt_broker_error("use CPZ terminal to install"));
      return;
    }
    if (!apt_future.valid()) {
      apt_installing = true;
      apt_target_version = ver;
      apt_future = std::async(std::launch::async, [ver] { return cz::rocky_apt_run(ver); });
    }
    show_apt_progress();
  };

  show_apt_result = [&](const cz::RockyAptResult& res) {
    using AptState = decltype(res.state);
    apt_screen_open = true;
    std::vector<cz::AppMenu::Entry> e;
    switch (res.state) {
      case AptState::Current: {
        e.push_back({"Up to date", "no newer package found", [&, res] { show_apt_result(res); }, ""});
        e.push_back({"Check again", "re-check for updates", [&] { start_update_check(); }, ""});
        break;
      }
      case AptState::Available: {
        const std::string ver = res.version;
        if (!ver.empty()) {
          e.push_back({"Update available", "version " + ver, [&, res] { show_apt_result(res); }, ""});
          if (res.broker_check_only || cz::detail::rocky_apt_host_root_unmapped()) {
            e.push_back({"Use CPZ terminal", "install exact signed Rocky version",
                         [&, res] { show_apt_result(res); }, ""});
          } else {
            e.push_back({"Install " + ver, "download and install update", [&, ver] { start_update_install(ver); },
                         "Install Rocky " + ver + "?"});
          }
        } else {
          e.push_back({"Update failed", "missing update version", [&, res] { show_apt_result(res); }, ""});
          e.push_back({"Try again", "check for updates again", [&] { start_update_check(); }, ""});
        }
        break;
      }
      case AptState::NotEnrolled:
        e.push_back({"Not enrolled", "updates are not configured", [&, res] { show_apt_result(res); }, ""});
        break;
      case AptState::Installed: {
        const std::string detail = res.version.empty() ? "restart Rocky to use it" : "Rocky " + res.version + " ready";
        e.push_back({"Update installed", detail, [&, res] { show_apt_result(res); }, ""});
        e.push_back({"Restart now", "relaunch Rocky", [&] { relaunch_self(); }, ""});
        break;
      }
      case AptState::Error:
      default: {
        const std::string detail = !res.error_stage.empty()
                                       ? res.error_stage
                                       : (res.version.empty() ? "could not check or install" : res.version);
        e.push_back({"Update failed", detail, [&, res] { show_apt_result(res); }, ""});
        e.push_back({"Try again", "check for updates again", [&] { start_update_check(); }, ""});
        break;
      }
    }
    e.push_back({"Back", "return to menu", [&] { open_menu(); }, ""});
    menu.open(std::move(e), "Rocky updates");
    overlay.open_page([&menu](hg::Canvas& c) { menu.paint(c); });
  };

  open_menu = [&] {
    apt_screen_open = false;
    std::vector<cz::AppMenu::Entry> e;
    using cz::Str;
    using cz::tr;
    const std::string server = app.server_url().empty() ? std::string(tr(Str::MenuNotSet)) : app.server_url();
    e.push_back({tr(Str::MenuConnection), server, [&] { open_setup(false, true); }, ""});
    e.push_back({tr(Str::MenuSettings), tr(Str::MenuSettingsDetail), [&] {
                   if (app.open_settings() && router) router->opened_from_menu();
                 },
                 ""});
    e.push_back({tr(Str::MenuForget), tr(Str::MenuForgetDetail), [&] {
                   app.console("forget-key");
                   relaunch_self();
                 },
                 tr(Str::MenuForgetConfirm)});
    e.push_back({tr(Str::MenuKeys), tr(Str::MenuKeysDetail), [&] {
                   overlay.open_help(tr(Str::KeysPage));
                   if (router) router->opened_from_menu();
                 },
                 ""});
    e.push_back({"Check for updates", "check for a newer Rocky package", [&] { start_update_check(); }, ""});
    e.push_back({tr(Str::MenuClose), tr(Str::MenuCloseDetail), nullptr, ""});
    menu.open(std::move(e), "Rocky " CZ_VERSION);
    overlay.open_page([&menu](hg::Canvas& c) { menu.paint(c); });
  };
  back_to_menu = [&] {
    menu.reopen();
    overlay.open_page([&menu](hg::Canvas& c) { menu.paint(c); });
  };
  hooks.modal = [&](const cz::Key& k) {
    if (setup.is_open()) return setup.key(k);
    if (menu.is_open()) return menu.key(k);
    return false;
  };
  hooks.app_menu = open_menu;
  hooks.menu_back = [&] { back_to_menu(); };
  hooks.has_mic = [&hal] { return hal.mic != nullptr; };
  // Fn+S/D/A: the device's (the sound server's) volume, as in the launcher.
  hooks.camera_shot = [&drv] { return drv.camera_shot_on_screen(); };
  hooks.camera_send = [&drv](uint32_t ttl_ms) { return drv.camera_send_shot(ttl_ms); };
  hooks.camera_cancel = [&drv] { drv.camera_cancel_send(); };
  hooks.echo = [&app](const std::string& said) {
    // The core takes its "what the user said" line from the server's transcript message.
    hg::json::Value m = hg::json::Value::object();
    m.set("type", "transcript").set("text", said);
    app.on_transport_text(m.dump());
  };
  hooks.camera_prefix = cfg.camera_send_prefix;
  hooks.camera_prompt = cfg.camera_send_prompt;
  hooks.volume = drv.volume_key();
  if (!hooks.volume && !hal.speaker) hooks.volume = [](int) { return std::string(cz::tr(cz::Str::NoAudioDevice)); };
  cz::KeyRouter keys(app, overlay, hooks);
  server_text = [&keys, &welcomed](const std::string& text) {
    if (!welcomed && text.find("\"welcome\"") != std::string::npos) {
      hg::json::Value m;
      welcomed = hg::json::parse(text, m) && m["type"].as_string() == "welcome";
    }
    if (!keys.awaiting_transcript() || text.find("\"transcript\"") == std::string::npos) return;
    hg::json::Value m;
    if (hg::json::parse(text, m) && m["type"].as_string() == "transcript") keys.on_transcript(m["text"].as_string());
  };
  router = &keys;
  cz::EvdevReader keyboard(
      [&](const std::string&, cz::InputEvent ev) { loop.post([&keys, ev] { keys.on_event(ev); }); },
      [&sys](const std::string& m) { sys.log_from(hg::LogLevel::Info, "input", m); });
  if (cfg.keyboard != "none") {
    const std::string kb = cfg.keyboard == "auto" ? cz::find_keyboard() : cfg.keyboard;
    if (!kb.empty()) keyboard.start({kb});
    else sys.log_from(hg::LogLevel::Warn, "input", "no keyboard found");
  }

  // --- control socket -------------------------------------------------------------------
  struct Timer {
    uint32_t at;
    std::function<void()> fn;
  };
  std::vector<Timer> timers;
  auto feed_key = [&](uint16_t code, int value) { keys.on_event(cz::InputEvent{EV_KEY, code, value}); };
  auto screenshot_to = [&](const std::string& path, bool from_panel) -> std::string {
    std::vector<uint16_t> px;
    if (from_panel) {
      if (!panel.read_panel(px)) return "@error no panel";
    } else {
      px = panel.snapshot();
    }
    std::string e;
    if (!cz::write_png_rgb565(path, px.data(), panel.info().width, panel.info().height, false, &e))
      return "@error " + e;
    return "@ok " + path;
  };
  cz::ControlSocket control(loop, [&](const std::string& raw) -> std::string {
    std::string rest = raw;
    const std::string cmd = word(rest);
    if (cmd == "help")
      return "@help status | screen | console <line> | text <msg> | press|release|tap <talk|cancel|up|down> | "
             "key <NAME|code> [press|release|tap [ms]] | type <text> | screenshot <png> | panelshot <png> | "
             "event <name> [json] [notify] | sensor <name> <value> | motion <x> <y> <z> | diag | quit";
    if (cmd == "status") {
      hg::json::Value s;
      hg::json::parse(app.status_json(), s);
      s.set("overlay", overlay.composing() ? "compose" : overlay.help_open() ? "help" : "none");
      s.set("draft", overlay.draft()).set("rss_kb", rss_kb()).set("version", CZ_VERSION);
      s.set("panel", panel.has_panel()).set("flushes", static_cast<double>(panel.flushes()));
      if (updater && updater->pending_verify()) s.set("update_pending", true);
      return "@status " + s.dump();
    }
    if (cmd == "screen") return std::string("@screen ") + hg::screen_name(app.screen());
    if (cmd == "console") return app.console(rest);
    if (cmd == "text") {
      app.submit_text(rest);
      return "@ok text";
    }
    if (cmd == "press" || cmd == "release" || cmd == "tap") {
      const hg::Button b = rest == "cancel" ? hg::Button::Cancel : rest == "up" ? hg::Button::Up
                           : rest == "down" ? hg::Button::Down : hg::Button::Talk;
      if (cmd != "release") app.on_button(b, true);
      if (cmd != "press") app.on_button(b, false);
      return "@ok " + cmd;
    }
    if (cmd == "key") {
      const std::string name = word(rest);
      const uint16_t code = key_code(name);
      if (!code) return "@error unknown key " + name;
      const std::string how = rest.empty() ? "tap" : word(rest);
      const int hold = rest.empty() ? 40 : std::atoi(rest.c_str());
      if (how == "press") feed_key(code, 1);
      else if (how == "release") feed_key(code, 0);
      else {
        feed_key(code, 1);
        timers.push_back({sys.now_ms() + static_cast<uint32_t>(hold), [&, code] { feed_key(code, 0); }});
      }
      return "@ok key";
    }
    if (cmd == "type") {
      for (char ch : rest) {
        uint16_t code = 0;
        bool shift = false;
        for (uint16_t c = 1; c < 256 && !code; ++c) {
          if (cz::key_char(c, false) == ch) code = c;
          else if (cz::key_char(c, true) == ch) code = c, shift = true;
        }
        if (!code) return std::string("@error cannot type '") + ch + "'";
        if (shift) feed_key(KEY_LEFTSHIFT, 1);
        feed_key(code, 1);
        feed_key(code, 0);
        if (shift) feed_key(KEY_LEFTSHIFT, 0);
      }
      return "@ok type";
    }
    if (cmd == "screenshot" || cmd == "panelshot") return screenshot_to(rest, cmd == "panelshot");
    if (cmd == "event") {
      const std::string name = word(rest);
      bool notify = false;
      if (rest.size() >= 6 && rest.compare(rest.size() - 6, 6, "notify") == 0) {
        notify = true;
        rest.resize(rest.size() - 6);
      }
      hg::json::Value data = hg::json::Value::object();
      if (!rest.empty() && !hg::json::parse(rest, data)) return "@error event data must be JSON";
      app.emit_event(name, data, notify);
      return "@ok event";
    }
    if (cmd == "sensor") {
      const std::string name = word(rest);
      app.set_sensor(name, std::strtod(rest.c_str(), nullptr));
      return "@ok sensor";
    }
    if (cmd == "motion") {
      const int x = std::atoi(word(rest).c_str()), y = std::atoi(word(rest).c_str()), z = std::atoi(rest.c_str());
      app.on_motion(static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(z));
      return "@ok motion";
    }
    if (cmd == "diag") return app.console("diag");
    if (cmd == "setup") {
      open_setup(false);
      return "@ok setup";
    }
    if (cmd == "overlay")
      return std::string("@overlay ") + (setup.is_open() ? "setup" : menu.is_open() ? "menu"
                                         : overlay.composing() ? "compose" : overlay.help_open() ? "help" : "none") +
             (setup.is_open() ? " focus=" + std::to_string(setup.focus()) + " status=" + setup.status() : "");
    if (cmd == "quit") {
      g_quit = true;
      return "@ok quit";
    }
    return "@error unknown command (try: help)";
  });
  if (!control.start(cfg.state_dir + "/control.sock", &err)) sys.log_from(hg::LogLevel::Warn, "control", err);

  // --- network --------------------------------------------------------------------------
  bool net_up = false;
  std::string net_detail;
  uint32_t net_checked = 0, sensors_at = 0, probation_from = sys.now_ms(), stuck_hint_at = sys.now_ms();
  if (app.server_url().empty()) open_setup(true);  // first start: set up at the device
  // Where the keys are explained, for a moment at the right end of the hint bar. Not over the
  // settings a change of font came back to.
  else if (!resume_language) overlay.corner_hint(cz::tr(cz::Str::StartHint), sys.now_ms(), kStartHintMs);
  auto check_network = [&] {
    cz::NetState st;
    if (cfg.network == "always") {
      st.up = true;
      st.detail = "assumed";
    } else {
      st = cz::read_net_state();
    }
    if (st.up != net_up || st.detail != net_detail || net_checked == 0) {
      net_up = st.up;
      net_detail = st.detail;
      app.on_network(net_up, net_up ? net_detail : std::string(cz::tr(cz::Str::NoNetwork)));
    }
  };

  sys.log_from(hg::LogLevel::Info, "main", std::string("hermes-gadget ") + CZ_VERSION + " on " + CZ_BOARD +
                                               (from_slot ? " (update slot)" : ""));
  // --- the loop -------------------------------------------------------------------------
  while (!g_quit) {
    loop.run_once(app.dozing() ? static_cast<int>(hg::App::kDozeWaitMs) : 10);
    const uint32_t now = sys.now_ms();
    for (size_t i = 0; i < timers.size();) {
      if (static_cast<int32_t>(now - timers[i].at) >= 0) {
        auto fn = std::move(timers[i].fn);
        timers.erase(timers.begin() + static_cast<std::ptrdiff_t>(i));
        fn();
      } else {
        ++i;
      }
    }
    if (net_checked == 0 || now - net_checked >= 2000) {
      check_network();
      net_checked = now ? now : 1;
    }
    if (now - sensors_at >= 15000 || sensors_at == 0) {
      sensors_at = now ? now : 1;
      drv.poll_sensors(app);
    }
    // A lost connection whose on_closed the full queue dropped still reaches the app.
    if (transport->take_lost()) app.on_transport_closed("disconnected");
    follow_language();  // a key just changed it: before the next frame is drawn
    probe.tick();
    if (apt_future.valid() &&
        apt_future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      const cz::RockyAptResult res = apt_future.get();
      apt_installing = false;
      using AptState = decltype(res.state);
      if (res.state == AptState::Installed) apt_restart_pending = true;
      const char* state_name = res.state == AptState::Current       ? "current"
                               : res.state == AptState::Available   ? "available"
                               : res.state == AptState::NotEnrolled ? "not_enrolled"
                               : res.state == AptState::Installed   ? "installed"
                                                                    : "error";
      const std::string detail = !res.version.empty()       ? " " + res.version
                                 : !res.error_stage.empty() ? " (" + res.error_stage + ")"
                                                            : "";
      sys.log_from(res.state == AptState::Error ? hg::LogLevel::Warn : hg::LogLevel::Info, "update",
                   std::string("apt ") + state_name + detail + (res.broker_check_only ? " [check-only]" : ""));
      if (apt_screen_open && menu.is_open() && overlay.page_open() && !setup.is_open()) {
        show_apt_result(res);
      }
    }
    keys.tick();
    overlay.tick(now);
    // Wherever the user could get stuck without SSH, the way out is on screen.
    if (!overlay.active() && now - stuck_hint_at > 12000) {
      const auto sc = app.screen();
      if (sc == hg::Screen::Offline || sc == hg::Screen::Connecting || sc == hg::Screen::Error ||
          sc == hg::Screen::Pairing) {
        overlay.toast(cz::tr(cz::Str::StuckHint), now, 5000);
        stuck_hint_at = now;
      }
    }
    drv.tick(app);
    app.tick();
    follow_language();  // Hermes changed it (the screen.language action, or `auto` and its welcome)
    // An update on probation that never reached Hermes goes back to the previous version.
    if (updater && updater->pending_verify() && now - probation_from > cz::SlotUpdater::kProbationMs) {
      sys.log_from(hg::LogLevel::Warn, "update", "no Hermes within five minutes; going back");
      updater->restart();
    }
  }

  sys.log_from(hg::LogLevel::Info, "main", "stopping");
  control.stop();
  keyboard.stop();
  drv.stop();
  transport->close();
  if (log_mirror) {
    sys.set_mirror(nullptr);
    std::fclose(log_mirror);
  }
  return 0;
}
