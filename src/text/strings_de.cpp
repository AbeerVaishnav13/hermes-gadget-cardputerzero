// German. Keep {0}, {1}... as in the English text. One-line texts must fit their place on
// the 320x170 screen: tests/port/test_strings.cpp has the widths.
#include "strings.hpp"

namespace cz {

extern const StrEntry kStringsDe[];
extern const size_t kStringsDeCount;

const StrEntry kStringsDe[] = {
    // The composer
    {Str::ComposeTitle, "Nachricht an Hermes"},
    {Str::ComposePlaceholder, "Nachricht tippen"},
    {Str::ComposeFooter, "Enter senden  Esc schließen  Fn+F/X Verlauf"},
    // A question about the photo
    {Str::PhotoAskTitle, "Frage zum Foto"},
    {Str::PhotoAskTypeOrSpeak, "Tippen oder Tab halten"},
    {Str::PhotoAskType, "Frage tippen"},
    {Str::PhotoAskFooterMic, "Enter senden  Tab halten: sprechen  Esc verwerfen"},
    {Str::PhotoAskFooter, "Enter senden  Esc verwerfen"},
    {Str::PhotoKeys, "Enter: an Hermes senden   Tab: neu aufnehmen"},
    {Str::PhotoSent, "Foto an Hermes gesendet"},
    {Str::PhotoSendingQuestion, "Sende die Frage mit dem Foto"},
    {Str::PhotoDropped, "Foto verworfen"},
    {Str::PhotoNotConnected, "Nicht verbunden: Foto nicht gesendet"},
    {Str::PhotoNothingHeard, "Nichts gehört: Foto nicht gesendet"},
    // Notices over the hint bar
    {Str::StartHint, "Fn+H: Tastenkürzel"},
    {Str::Volume, "Lautstärke {0}%"},
    {Str::Muted, "Stumm"},
    {Str::Brightness, "Helligkeit {0}%"},
    {Str::NoAudioDevice, "Kein Audiogerät"},
    {Str::NoMicrophone, "Kein Mikrofon: Nachricht bitte tippen"},
    {Str::NewSession, "Neue Sitzung"},
    {Str::NotConnected, "Nicht verbunden"},
    {Str::ScreenshotSaved, "Bildschirmfoto gespeichert"},
    {Str::ScreenshotFailed, "Bildschirmfoto fehlgeschlagen"},
    {Str::StuckHint, "F2: Hermes-Verbindung und Optionen"},
    {Str::NoNetwork, "Kein Netz: WLAN in den Einstellungen verbinden"},
    // The key page
    {Str::KeysTitle, "Tasten"},
    {Str::KeysBack, "Esc zurück"},
    {Str::KeysPage, "Rocky\n"
                    "Space (halten)\tsprechen; loslassen sendet\n"
                    "tippen\tNachricht schreiben\n"
                    "Enter\tsenden / auswählen / ja\n"
                    "Esc\tzurück: schließen, abbrechen, nein\n"
                    "Esc (3 s)\thalten: App verlassen\n"
                    "Fn+F / Fn+X\thoch / runter blättern\n"
                    "Fn+Z / Fn+C\tvorheriges / nächstes\n"
                    "y / n\tFrage beantworten (ja / nein)\n"
                    "1..6\tAntwort wählen\n"
                    "Ctrl+N\tneue Sitzung\n"
                    "F2 (Fn+2)\tMenü: Verbindung, Optionen\n"
                    "F3 (Fn+3)\tHermes-Sitzungen\n"
                    "F4 (Fn+4)\tWidgets\n"
                    "F5 (Fn+5)\tKamera: Tab nimmt ein Foto auf,\n"
                    "\tEnter sendet es mit einer Frage\n"
                    "\t(tippen, oder Tab halten: sprechen)\n"
                    "F10 (Fn+0)\tBildschirm aus / an\n"
                    "F12 (Fn+P)\tHermes-Profile\n"
                    "Fn+U / Fn+I\tHelligkeit\n"
                    "Fn+S / Fn+D\tLautstärke, Fn+A stumm\n"
                    "Fn+J\tBildschirmfoto\n"
                    "Fn+H\tdiese Seite"},
    // The app's menu
    {Str::MenuConnection, "Hermes-Verbindung"},
    {Str::MenuNotSet, "nicht eingerichtet"},
    {Str::MenuSettings, "Geräte-Optionen"},
    {Str::MenuSettingsDetail, "Lautstärke, Bildschirm, Sprechmodus, Tests"},
    {Str::MenuForget, "Kopplung vergessen"},
    {Str::MenuForgetDetail, "mit neuem Code erneut koppeln"},
    {Str::MenuForgetConfirm, "Kopplung dieses Geräts vergessen? Hermes zeigt ihm dann einen neuen Kopplungscode."},
    {Str::MenuKeys, "Tasten"},
    {Str::MenuKeysDetail, "was jede Taste macht"},
    {Str::MenuClose, "Schließen"},
    {Str::MenuCloseDetail, "zurück zu Hermes"},
    {Str::MenuYesNo, "Enter: ja    Esc: nein"},
    {Str::MenuFooter, "Fn+F/X bewegen  Enter öffnen  Esc zurück"},
    // The connection setup
    {Str::SetupTitleFirst, "Rocky einrichten: mit Hermes verbinden"},
    {Str::SetupTitle, "Rocky: Hermes-Verbindung"},
    {Str::SetupAddress, "Hermes-Adresse"},
    {Str::SetupName, "Gerätename"},
    {Str::SetupToken, "Zugangstoken (optional)"},
    {Str::SetupTokenHide, "Ctrl+T verbergen"},
    {Str::SetupTokenShow, "Ctrl+T anzeigen"},
    {Str::SetupAddressHint, "Host oder Host:Port"},
    {Str::SetupTest, "Testen"},
    {Str::SetupSave, "Speichern"},
    {Str::SetupCancel, "Abbrechen"},
    {Str::SetupTesting, "Teste {0} ..."},
    {Str::SetupNotSaved, "Nicht gespeichert: Enter speichert, Esc verwirft"},
    {Str::SetupKeysAddress, "Sym+S :  Sym+N /  Sym+B .  Sym+R -  Fn+F/X bewegen"},
    {Str::SetupKeysField, "Enter weiter  Fn+F/X bewegen  Ctrl+U leeren"},
    {Str::SetupKeysButtonsFirst, "Enter wählen  Fn+Z/C bewegen  Esc halten: beenden"},
    {Str::SetupKeysButtons, "Enter wählen  Fn+Z/C bewegen  Esc zurück"},
    // What is wrong with a typed address
    {Str::AddrEmpty, "Adresse deines Hermes eingeben"},
    {Str::AddrSpaces, "Keine Leerzeichen und kein @ in der Adresse"},
    {Str::AddrScheme, "ws:// oder wss:// verwenden"},
    {Str::AddrV6Bracket, "Der IPv6-Adresse fehlt die schließende ]"},
    {Str::AddrV6Port, "Port als [Adresse]:Port schreiben"},
    {Str::AddrV6Bad, "Keine IPv6-Adresse"},
    {Str::AddrBadChar, "Der Name darf kein '{0}' enthalten"},
    {Str::AddrNoHost, "Die Adresse hat keinen Hostnamen"},
    {Str::AddrBadPort, "Der Port muss eine Zahl bis 65535 sein"},
    // What a connection test found
    {Str::TestOk, "OK: ein Hermes-Gadget-Hub hat geantwortet"},
    {Str::TestBadToken, "Hermes hat das Zugangstoken abgelehnt"},
    {Str::TestHermesSaid, "Hermes meldet: {0}"},
    {Str::TestNoAnswer, "Keine rechtzeitige Antwort eines Gadget-Hubs"},
    {Str::FailInvalid, "Diese Adresse ist ungültig"},
    {Str::FailDns, "Name nicht auflösbar: prüfen oder IP-Adresse nehmen"},
    {Str::FailRefused, "Auf dem Port antwortet nichts. Läuft Hermes?"},
    {Str::FailUnreachable, "Host aus diesem Netz nicht erreichbar"},
    {Str::FailTimeout, "Keine Antwort: Host aus oder blockiert?"},
    {Str::FailNoTls, "Diese Version kann kein TLS (wss://)"},
    {Str::FailTls, "TLS-Fehler: Zertifikat unbekannt oder kein wss://"},
    {Str::FailNotPlugin, "Antwort kommt nicht vom Gadget-Plugin (Port, Pfad?)"},
};
const size_t kStringsDeCount = sizeof(kStringsDe) / sizeof(kStringsDe[0]);

}  // namespace cz
