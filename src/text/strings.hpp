// The port's own text in each language of the core (hg/i18n.hpp): what the app's screens
// say that the SDK's core does not draw — the composer, the key page, the menu on F2, the
// connection setup, the notices over the hint bar.
//
// Every string is listed once below with its English text. A translation is a table in
// strings_<code>.cpp; a message it leaves out is shown in English (Spanish has no table
// here yet, so the port's screens stay English under a Spanish core). {0}, {1}... are
// filled in by tr(id, {...}). Key names (Enter, Esc, Tab, Fn+H) are the ones printed on
// the keyboard and stay as they are.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

#include "hg/i18n.hpp"

namespace cz {

// clang-format off
#define CZ_STRINGS(X) \
  /* The composer (typing a message) */ \
  X(ComposeTitle,          "Message to Hermes") \
  X(ComposePlaceholder,    "Type a message") \
  X(ComposeFooter,         "Enter send  Esc close  Fn+F/X history") \
  /* A question about the photo on the camera screen */ \
  X(PhotoAskTitle,         "Ask about the photo") \
  X(PhotoAskTypeOrSpeak,   "Type, or hold Tab") \
  X(PhotoAskType,          "Type your question") \
  X(PhotoAskFooterMic,     "Enter send  hold Tab speak  Esc drop") \
  X(PhotoAskFooter,        "Enter send  Esc drop") \
  X(PhotoKeys,             "Enter: send to Hermes   Tab: retake") \
  X(PhotoSent,             "Photo sent to Hermes") \
  X(PhotoSendingQuestion,  "Sending your question with the photo") \
  X(PhotoDropped,          "Photo dropped") \
  X(PhotoNotConnected,     "Not connected: the photo was not sent") \
  X(PhotoNothingHeard,     "Nothing heard: the photo was not sent") \
  /* Notices over the hint bar */ \
  X(StartHint,             "Fn+H for hotkeys") \
  X(Volume,                "Volume {0}%") \
  X(Muted,                 "Muted") \
  X(Brightness,            "Brightness {0}%") \
  X(NoAudioDevice,         "No audio device") \
  X(NoMicrophone,          "No microphone here: type your message") \
  X(NewSession,            "New session") \
  X(NotConnected,          "Not connected") \
  X(ScreenshotSaved,       "Screenshot saved") \
  X(ScreenshotFailed,      "Screenshot failed") \
  X(StuckHint,             "F2: Hermes connection and settings") \
  X(NoNetwork,             "No network: connect Wi-Fi in Settings") \
  /* The key page (Fn+H). One line per key: the key, a tab, what it does; a line that starts \
     with a tab continues the one above; the first line is the heading. */ \
  X(KeysTitle,             "Keys") \
  X(KeysBack,              "Esc back") \
  X(KeysPage,              "Rocky\n" \
                           "Space (hold)\ttalk; release sends\n" \
                           "type\twrite a message\n" \
                           "Enter\tsend / select / yes\n" \
                           "Esc\tback: close, cancel, no\n" \
                           "Esc (hold 3 s)\tleave the app\n" \
                           "Fn+F / Fn+X\tscroll up / down\n" \
                           "Fn+Z / Fn+C\tprevious / next\n" \
                           "y / n\tanswer a question\n" \
                           "1..6\tpick an answer\n" \
                           "Ctrl+N\tnew conversation\n" \
                           "F2 (Fn+2)\tmenu: Hermes connection, settings\n" \
                           "F3 (Fn+3)\tHermes sessions\n" \
                           "F4 (Fn+4)\twidgets\n" \
                           "F5 (Fn+5)\tcamera: Tab takes a photo,\n" \
                           "\tEnter sends it with a question\n" \
                           "\t(type it, or hold Tab and speak)\n" \
                           "F10 (Fn+0)\tscreen off / on\n" \
                           "F12 (Fn+P)\tHermes profiles\n" \
                           "Fn+U / Fn+I\tbrightness\n" \
                           "Fn+S / Fn+D\tdevice volume, Fn+A mute\n" \
                           "Fn+J\tscreenshot\n" \
                           "Fn+H\tthis page") \
  /* The app's menu (F2) */ \
  X(MenuConnection,        "Hermes connection") \
  X(MenuNotSet,            "not set") \
  X(MenuSettings,          "Gadget settings") \
  X(MenuSettingsDetail,    "volume, screen, talk mode, checks") \
  X(MenuForget,            "Forget pairing") \
  X(MenuForgetDetail,      "pair again with a new code") \
  X(MenuForgetConfirm,     "Forget this gadget's pairing? Hermes will show it a new pairing code.") \
  X(MenuKeys,              "Keys") \
  X(MenuKeysDetail,        "what every key does") \
  X(MenuClose,             "Close") \
  X(MenuCloseDetail,       "back to Hermes") \
  X(MenuYesNo,             "Enter: yes    Esc: no") \
  X(MenuFooter,            "Fn+F/X move  Enter open  Esc back") \
  /* The connection setup */ \
  X(SetupTitleFirst,       "Rocky setup: connect to Hermes") \
  X(SetupTitle,            "Rocky: Hermes connection") \
  X(SetupAddress,          "Hermes address") \
  X(SetupName,             "Gadget name") \
  X(SetupToken,            "Access token (optional)") \
  X(SetupTokenHide,        "Ctrl+T hide") \
  X(SetupTokenShow,        "Ctrl+T show") \
  X(SetupAddressHint,      "host or host:port") \
  X(SetupTest,             "Test") \
  X(SetupSave,             "Save") \
  X(SetupCancel,           "Cancel") \
  X(SetupTesting,          "Testing {0} ...") \
  X(SetupNotSaved,         "Not saved: Enter saves, Esc discards") \
  X(SetupKeysAddress,      "Sym+S :  Sym+N /  Sym+B .  Sym+R -  Fn+F/X move") \
  X(SetupKeysField,        "Enter next  Fn+F/X move  Ctrl+U clear") \
  X(SetupKeysButtonsFirst, "Enter select  Fn+Z/C move  hold Esc quit") \
  X(SetupKeysButtons,      "Enter select  Fn+Z/C move  Esc back") \
  /* What is wrong with a typed address */ \
  X(AddrEmpty,             "Type the address of your Hermes") \
  X(AddrSpaces,            "No spaces or @ in the address") \
  X(AddrScheme,            "Use ws:// or wss://") \
  X(AddrV6Bracket,         "An IPv6 address needs its closing ]") \
  X(AddrV6Port,            "Write the port as [address]:port") \
  X(AddrV6Bad,             "Not an IPv6 address") \
  X(AddrBadChar,           "The name can't contain '{0}'") \
  X(AddrNoHost,            "The address has no host name") \
  X(AddrBadPort,           "The port must be a number up to 65535") \
  /* What a connection test found */ \
  X(TestOk,                "OK: a Hermes gadget hub answered") \
  X(TestBadToken,          "Hermes refused the access token") \
  X(TestHermesSaid,        "Hermes said: {0}") \
  X(TestNoAnswer,          "No answer from a gadget hub in time") \
  X(FailInvalid,           "That address is not valid") \
  X(FailDns,               "The name does not resolve; check it or use the IP address") \
  X(FailRefused,           "Nothing answers on that port; is Hermes running?") \
  X(FailUnreachable,       "Host unreachable from this network") \
  X(FailTimeout,           "No answer; the host may be off or blocked") \
  X(FailNoTls,             "This build has no TLS for wss://") \
  X(FailTls,               "TLS failed: certificate not trusted, or not wss://") \
  X(FailNotPlugin,         "Something answers, but not the gadget plugin (port or path?)")
// clang-format on

enum class Str : uint16_t {
#define CZ_STR_ENUM(id, english) id,
  CZ_STRINGS(CZ_STR_ENUM)
#undef CZ_STR_ENUM
  Count
};
constexpr size_t kStrCount = static_cast<size_t>(Str::Count);

// One entry of a translation table.
struct StrEntry {
  Str id;
  const char* text;
};

// The language the port's screens are in. The app sets it from the core's (App::language())
// whenever that changes; everything that draws reads it. English until it is set.
void set_language(hg::i18n::Lang lang);
hg::i18n::Lang language();

// The text in the current language, as the font draws it; English where the translation
// leaves it out. Valid for the life of the program.
const char* tr(Str id);
std::string tr(Str id, std::initializer_list<std::string_view> args);
// The same in a given language (tests).
const char* tr_in(hg::i18n::Lang lang, Str id);
// The translation as written, or nullptr where `lang` has none (tests).
const char* translation(hg::i18n::Lang lang, Str id);
const char* english(Str id);

}  // namespace cz
