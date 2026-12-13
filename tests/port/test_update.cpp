// Update images over Hermes in both formats the updater takes: the ESP32-style envelope every
// released plugin accepts (tools/make-update.py's default), and HGIMG1, the format the SDK's
// plugin takes for devices that are not ESP32s from the release after 0.6.0 on
// (docs/protocol.md, "Update images"). Either way the board must be this one, the header whole
// and the payload an executable for this CPU; nothing is stored otherwise.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.hpp"
#include "file_storage.hpp"
#include "rocky_apt_process.hpp"
#include "updater.hpp"

#ifndef CZ_TEST_DIR
#error CZ_TEST_DIR must name a scratch directory
#endif

namespace {

std::vector<uint8_t> self_exe() {
  std::ifstream f("/proc/self/exe", std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string fresh_dir(const std::string& name) {
  const std::string d = std::string(CZ_TEST_DIR) + "/" + name;
  (void)!std::system(("rm -rf '" + d + "'").c_str());
  cz::make_private_dir(d);
  return d;
}

// An HGIMG1 image written straight from the table in the SDK's docs/protocol.md, not with the
// port's own code: 8 bytes of magic, the version in 32 bytes, the board in 64, the payload's
// length as u32 LE, then the payload. Text fields are copied as given (tests break them).
std::vector<uint8_t> hgimg1(const std::string& version, const std::string& board, const std::vector<uint8_t>& payload,
                            int length_delta = 0) {
  std::vector<uint8_t> v(108, 0);
  std::memcpy(v.data(), "HGIMG1\0\0", 8);
  std::memcpy(&v[8], version.data(), std::min<size_t>(version.size(), 32));
  std::memcpy(&v[40], board.data(), std::min<size_t>(board.size(), 64));
  const uint32_t n = static_cast<uint32_t>(static_cast<int64_t>(payload.size()) + length_delta);
  for (int i = 0; i < 4; ++i) v[104 + i] = static_cast<uint8_t>(n >> (8 * i));
  v.insert(v.end(), payload.begin(), payload.end());
  return v;
}

// Streams `image` into the updater as the core does (4 KB chunks) and finishes it.
bool install(cz::SlotUpdater& up, const std::vector<uint8_t>& image, std::string& err) {
  if (!up.begin(image.size(), err)) return false;
  for (size_t off = 0; off < image.size(); off += 4096)
    if (!up.write(image.data() + off, std::min<size_t>(4096, image.size() - off), err)) return false;
  return up.finish(err);
}

bool exists(const std::string& path) { return access(path.c_str(), F_OK) == 0; }

}  // namespace

TEST("update: an HGIMG1 image for this board is installed and starts on probation, as an envelope is") {
  const std::string d = fresh_dir("hgimg-ok");
  const auto exe = self_exe();
  cz::SlotUpdater up(d, "cardputer-zero", false, {});
  std::string err;
  CHECK(install(up, hgimg1("0.2.0", "cardputer-zero", exe), err));
  CHECK_EQ(err, std::string());
  CHECK_EQ(up.installed_version(), std::string("0.2.0"));
  cz::SlotState st;
  CHECK(cz::read_slot_state(d, st));
  CHECK_EQ(st.pending, std::string("0.2.0"));
  // The slot holds the payload alone, not the header.
  std::ifstream f(cz::slot_binary(d, "0.2.0"), std::ios::binary);
  const std::vector<uint8_t> stored((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(stored == exe);
  const auto boot = cz::choose_boot(d, "0.1.5");
  CHECK(boot.pending);
  CHECK_EQ(boot.exec_path, cz::slot_binary(d, "0.2.0"));
  // The envelope still goes in the same way.
  const std::string d2 = fresh_dir("envelope-ok");
  cz::SlotUpdater up2(d2, "cardputer-zero", false, {});
  CHECK(install(up2, cz::make_envelope("0.2.1", "cardputer-zero", exe), err));
  CHECK_EQ(up2.installed_version(), std::string("0.2.1"));
}

TEST("update: an image for another board is refused in either format, and nothing is stored") {
  const std::string d = fresh_dir("other-board");
  const auto exe = self_exe();
  cz::SlotUpdater up(d, "cardputer-zero", false, {});
  std::string err;
  CHECK(!install(up, hgimg1("0.2.0", "cardputer-adv", exe), err));
  CHECK(err.find("cardputer-adv") != std::string::npos);
  CHECK(!exists(cz::slot_binary(d, "0.2.0")));
  err.clear();
  CHECK(!install(up, cz::make_envelope("0.2.0", "cardputer-adv", exe), err));
  CHECK(err.find("cardputer-adv") != std::string::npos);
  CHECK(!exists(cz::slot_binary(d, "0.2.0")));
  // A board name that only starts like this one is another board.
  err.clear();
  CHECK(!install(up, hgimg1("0.2.0", "cardputer-zero2", exe), err));
  CHECK(err.find("cardputer-zero2") != std::string::npos);
}

TEST("update: a broken HGIMG1 header is refused and says what is wrong") {
  const auto exe = self_exe();
  const std::vector<uint8_t> small(64, 1);
  struct Case {
    const char* what;
    std::vector<uint8_t> image;
    const char* says;  // in the error
  };
  std::vector<uint8_t> cut = hgimg1("0.2.0", "cardputer-zero", {});
  cut.resize(100);
  std::vector<uint8_t> after_version = hgimg1("0.2.0", "cardputer-zero", exe);
  after_version[8 + 20] = 'x';  // a byte after the version's zero
  std::vector<uint8_t> after_board = hgimg1("0.2.0", "cardputer-zero", exe);
  after_board[40 + 63] = 'x';
  const std::vector<Case> cases = {
      {"cut short", cut, "cut short"},
      {"longer than announced", hgimg1("0.2.0", "cardputer-zero", exe, -1), "length"},
      {"shorter than announced", hgimg1("0.2.0", "cardputer-zero", exe, +1), "length"},
      {"no payload", hgimg1("0.2.0", "cardputer-zero", {}), "payload"},
      {"no version", hgimg1("", "cardputer-zero", exe), "version"},
      {"no board", hgimg1("0.2.0", "", exe), "board"},
      {"version with no zero byte", hgimg1(std::string(32, '9'), "cardputer-zero", exe), "version"},
      {"board with no zero byte", hgimg1("0.2.0", std::string(64, 'b'), exe), "board"},
      {"bytes after the version", after_version, "version"},
      {"bytes after the board", after_board, "board"},
      {"version not UTF-8", hgimg1("0.2.\xff", "cardputer-zero", exe), "UTF-8"},
      {"board not UTF-8", hgimg1("0.2.0", "cardputer-\xc3", exe), "UTF-8"},
      {"payload not for this CPU", hgimg1("0.2.0", "cardputer-zero", small), "payload"},
      {"version that is a path", hgimg1("../0.2.0", "cardputer-zero", exe), "version"},
  };
  for (const auto& c : cases) {
    const std::string d = fresh_dir("broken");
    cz::SlotUpdater up(d, "cardputer-zero", false, {});
    std::string err;
    const bool ok = install(up, c.image, err);
    if (ok || err.find(c.says) == std::string::npos)
      std::printf("  %s: %s, error \"%s\"\n", c.what, ok ? "accepted" : "refused", err.c_str());
    CHECK(!ok);
    CHECK(err.find(c.says) != std::string::npos);
    cz::SlotState st;
    CHECK(!cz::read_slot_state(d, st) || st.pending.empty());
  }
}

TEST("update: neither format is mistaken for the other") {
  const auto exe = self_exe();
  // An envelope with "HGIMG1" in its version is still an envelope, and an HGIMG1 image whose
  // payload begins with an envelope installs that envelope's bytes as its payload, not as a header.
  std::string err;
  const std::string d = fresh_dir("mixed");
  cz::SlotUpdater up(d, "cardputer-zero", false, {});
  CHECK(install(up, cz::make_envelope("HGIMG1", "cardputer-zero", exe), err));
  CHECK_EQ(up.installed_version(), std::string("HGIMG1"));
  const std::string d2 = fresh_dir("mixed2");
  cz::SlotUpdater up2(d2, "cardputer-zero", false, {});
  CHECK(!install(up2, hgimg1("0.2.0", "cardputer-zero", cz::make_envelope("0.3.0", "cardputer-zero", exe)), err));
  CHECK(err.find("payload") != std::string::npos);  // an envelope is not an executable
}

TEST("update: the port's HGIMG1 writer gives the documented bytes and refuses what the format cannot carry") {
  const auto exe = self_exe();
  CHECK(cz::make_hgimg1("0.1.5", "cardputer-zero", exe) == hgimg1("0.1.5", "cardputer-zero", exe));
  CHECK(cz::make_hgimg1("0.1.5-\xce\xb2", "cardputer-zero", exe) == hgimg1("0.1.5-\xce\xb2", "cardputer-zero", exe));
  cz::Envelope env;
  std::string err;
  CHECK(cz::parse_image(cz::make_hgimg1("0.3.0", "cardputer-zero", exe), env, err));
  CHECK_EQ(env.version, std::string("0.3.0"));
  CHECK_EQ(env.board, std::string("cardputer-zero"));
  CHECK(env.payload == exe);
  CHECK(cz::parse_image(cz::make_envelope("0.3.0", "cardputer-zero", exe), env, err));
  CHECK(env.payload == exe);
  CHECK(cz::make_hgimg1("", "cardputer-zero", exe).empty());
  CHECK(cz::make_hgimg1(std::string(32, '1'), "cardputer-zero", exe).empty());  // 31 bytes at most
  CHECK(!cz::make_hgimg1(std::string(31, '1'), "cardputer-zero", exe).empty());
  CHECK(cz::make_hgimg1("0.3.0", std::string(64, 'b'), exe).empty());  // 63 at most
  CHECK(!cz::make_hgimg1("0.3.0", std::string(63, 'b'), exe).empty());
  CHECK(cz::make_hgimg1(std::string("0.3\0x", 5), "cardputer-zero", exe).empty());
  CHECK(cz::make_hgimg1("0.3.\xff", "cardputer-zero", exe).empty());
  CHECK(cz::make_hgimg1("0.3.0", "cardputer-zero", {}).empty());
}

TEST("update: rocky-apt check classifier maps known failures and never surfaces raw stderr") {
  auto make_check = [](int exit_code, std::string stderr_data = {}, std::string stdout_data = {},
                       bool overflow = false) {
    cz::detail::RockyAptCheckOutput out;
    out.ok = true;
    out.overflow = overflow;
    out.exit_code = exit_code;
    out.stdout_data = std::move(stdout_data);
    out.stderr_data = std::move(stderr_data);
    return out;
  };

  // Timeout
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(make_check(124)), std::string("check timed out"));

  // Missing helper
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(make_check(127)), std::string("helper not found"));

  // DNS failure
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "rocky-apt: apt-get update failed\nErr:1 https://repo.example ./ InRelease\n"
                             "  Could not resolve 'repo.example'\n")),
           std::string("apt update: dns failed"));
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "rocky-apt: apt-get update failed\nTemporary failure resolving 'repo.example'\n")),
           std::string("apt update: dns failed"));

  // Bad signature
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "rocky-apt: apt-get update failed\nW: GPG error: https://repo.example ./ InRelease: "
                             "The following signatures were invalid: BADSIG 0123456789ABCDEF\n")),
           std::string("apt update: signature failed"));
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "rocky-apt: apt-get update failed\nNO_PUBKEY 0123456789ABCDEF\n")),
           std::string("apt update: signature failed"));

  // Permission errors
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "rocky-apt: apt-get update failed\nE: Could not open file - Permission denied\n")),
           std::string("apt update: permission denied"));
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(
               make_check(1, "/etc/apt/sources.list.d/rocky-cpz-staging.list: Permission denied\n")),
           std::string("source list unreadable"));
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(make_check(1, "open failed: Permission denied\n")),
           std::string("permission denied"));

  // Invalid / oversized helper output
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(make_check(0, {}, "GARBAGE\n", false)),
           std::string("invalid helper output"));
  CHECK_EQ(cz::detail::rocky_apt_classify_check_error(make_check(0, {}, "AVAILABLE 0.2.0+rocky1\n", true)),
           std::string("output too large"));

  // Generic stderr is never surfaced in the error stage
  const std::string generic_err = "internal secret-token-xyzzy at /private/path/details\n";
  const std::string classified_1 = cz::detail::rocky_apt_classify_check_error(make_check(1, generic_err));
  CHECK_EQ(classified_1, std::string("check exit 1"));
  CHECK(classified_1.find("secret-token-xyzzy") == std::string::npos);
  CHECK(classified_1.find("/private/path") == std::string::npos);

  const std::string classified_42 = cz::detail::rocky_apt_classify_check_error(make_check(42, generic_err));
  CHECK_EQ(classified_42, std::string("check exit 42"));
  CHECK(classified_42.find("secret-token-xyzzy") == std::string::npos);
}
