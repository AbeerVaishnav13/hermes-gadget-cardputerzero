// Japanese. Keep {0}, {1}... as in the English text. One-line texts must fit their place on
// the 320x170 screen: tests/port/test_strings.cpp has the widths (a character of the 12x12
// font is two columns).
//
// Written in characters only the 12x12 font draws, so the table is empty in the build
// without it (HG_CJK_FONT): the app runs its other build for this language (font_choice.hpp).
#include "hg/font.hpp"
#include "strings.hpp"

namespace cz {

extern const StrEntry kStringsJa[];
extern const size_t kStringsJaCount;

#if HG_CJK_FONT
const StrEntry kStringsJa[] = {
    // The composer
    {Str::ComposeTitle, "Hermes へのメッセージ"},
    {Str::ComposePlaceholder, "メッセージを入力"},
    {Str::ComposeFooter, "Enter: 送信  Esc: 閉じる  Fn+F/X: 履歴"},
    // A question about the photo
    {Str::PhotoAskTitle, "写真について質問"},
    {Str::PhotoAskTypeOrSpeak, "入力するか Tab を長押し"},
    {Str::PhotoAskType, "質問を入力"},
    {Str::PhotoAskFooterMic, "Enter: 送信  Tab 長押し: 話す  Esc: 破棄"},
    {Str::PhotoAskFooter, "Enter: 送信  Esc: 破棄"},
    {Str::PhotoKeys, "Enter: Hermes に送信   Tab: 撮り直し"},
    {Str::PhotoSent, "写真を Hermes に送信しました"},
    {Str::PhotoSendingQuestion, "質問を写真と一緒に送信中..."},
    {Str::PhotoDropped, "写真を破棄しました"},
    {Str::PhotoNotConnected, "未接続: 写真は送信されませんでした"},
    {Str::PhotoNothingHeard, "聞き取れず: 写真は送信されませんでした"},
    // Notices over the hint bar
    {Str::StartHint, "Fn+H: キー操作"},
    {Str::Volume, "音量 {0}%"},
    {Str::Muted, "ミュート"},
    {Str::Brightness, "明るさ {0}%"},
    {Str::NoAudioDevice, "オーディオデバイスなし"},
    {Str::NoMicrophone, "マイクなし: メッセージを入力してください"},
    {Str::NewSession, "新規セッション"},
    {Str::NotConnected, "未接続"},
    {Str::ScreenshotSaved, "スクリーンショットを保存しました"},
    {Str::ScreenshotFailed, "スクリーンショットに失敗しました"},
    {Str::StuckHint, "F2: Hermes 接続と設定"},
    {Str::NoNetwork, "ネットワークなし: 設定で Wi-Fi に接続"},
    // The key page
    {Str::KeysTitle, "キー操作"},
    {Str::KeysBack, "Esc: 戻る"},
    {Str::KeysPage, "Rocky\n"
                    "Space (長押し)\t話す、離すと送信\n"
                    "文字キー\tメッセージを書く\n"
                    "Enter\t送信 / 選択 / はい\n"
                    "Esc\t戻る: 閉じる、キャンセル、いいえ\n"
                    "Esc (3秒長押し)\tアプリを終了\n"
                    "Fn+F / Fn+X\tスクロール (上 / 下)\n"
                    "Fn+Z / Fn+C\t前へ / 次へ\n"
                    "y / n\t質問に答える (はい / いいえ)\n"
                    "1..6\t回答を選ぶ\n"
                    "Ctrl+N\t新規セッション\n"
                    "F2 (Fn+2)\tメニュー: Hermes 接続、設定\n"
                    "F3 (Fn+3)\tHermes のセッション\n"
                    "F4 (Fn+4)\tウィジェット\n"
                    "F5 (Fn+5)\tカメラ: Tab で撮影、\n"
                    "\tEnter で質問と一緒に送信\n"
                    "\t(入力、または Tab 長押しで話す)\n"
                    "F10 (Fn+0)\t画面オフ / オン\n"
                    "F12 (Fn+P)\tHermes のプロファイル\n"
                    "Fn+U / Fn+I\t明るさ\n"
                    "Fn+S / Fn+D\t本機の音量、Fn+A でミュート\n"
                    "Fn+J\tスクリーンショット\n"
                    "Fn+H\tこのページ"},
    // The app's menu
    {Str::MenuConnection, "Hermes 接続"},
    {Str::MenuNotSet, "未設定"},
    {Str::MenuSettings, "本機の設定"},
    {Str::MenuSettingsDetail, "音量、画面、話す方法、テスト"},
    {Str::MenuForget, "ペアリングを解除"},
    {Str::MenuForgetDetail, "新しいコードでペアリングし直す"},
    {Str::MenuForgetConfirm, "本機のペアリングを解除しますか？ 解除すると、Hermes が新しいペアリングコードを発行します。"},
    {Str::MenuKeys, "キー操作"},
    {Str::MenuKeysDetail, "各キーの機能"},
    {Str::MenuClose, "閉じる"},
    {Str::MenuCloseDetail, "Hermes に戻る"},
    {Str::MenuYesNo, "Enter: はい    Esc: いいえ"},
    {Str::MenuFooter, "Fn+F/X: 移動  Enter: 開く  Esc: 戻る"},
    // The connection setup
    {Str::SetupTitleFirst, "Rocky セットアップ: Hermes に接続"},
    {Str::SetupTitle, "Rocky: Hermes 接続"},
    {Str::SetupAddress, "Hermes のアドレス"},
    {Str::SetupName, "本機の名前"},
    {Str::SetupToken, "アクセストークン (任意)"},
    {Str::SetupTokenHide, "Ctrl+T: 隠す"},
    {Str::SetupTokenShow, "Ctrl+T: 表示"},
    {Str::SetupAddressHint, "ホスト または ホスト:ポート"},
    {Str::SetupTest, "テスト"},
    {Str::SetupSave, "保存"},
    {Str::SetupCancel, "キャンセル"},
    {Str::SetupTesting, "{0} をテスト中..."},
    {Str::SetupNotSaved, "未保存: Enter で保存、Esc で破棄"},
    {Str::SetupKeysAddress, "Sym+S :  Sym+N /  Sym+B .  Sym+R -  Fn+F/X: 移動"},
    {Str::SetupKeysField, "Enter: 次へ  Fn+F/X: 移動  Ctrl+U: 消去"},
    {Str::SetupKeysButtonsFirst, "Enter: 選択  Fn+Z/C: 移動  Esc 長押し: 終了"},
    {Str::SetupKeysButtons, "Enter: 選択  Fn+Z/C: 移動  Esc: 戻る"},
    // What is wrong with a typed address
    {Str::AddrEmpty, "Hermes のアドレスを入力してください"},
    {Str::AddrSpaces, "アドレスに空白や @ は使えません"},
    {Str::AddrScheme, "ws:// か wss:// を使ってください"},
    {Str::AddrV6Bracket, "IPv6 アドレスの閉じ括弧 ] がありません"},
    {Str::AddrV6Port, "ポートは [アドレス]:ポート と書いてください"},
    {Str::AddrV6Bad, "IPv6 アドレスではありません"},
    {Str::AddrBadChar, "名前に '{0}' は使えません"},
    {Str::AddrNoHost, "アドレスにホスト名がありません"},
    {Str::AddrBadPort, "ポートは 65535 までの数字にしてください"},
    // What a connection test found
    {Str::TestOk, "OK: Hermes ガジェットハブが応答しました"},
    {Str::TestBadToken, "Hermes がアクセストークンを拒否しました"},
    {Str::TestHermesSaid, "Hermes の応答: {0}"},
    {Str::TestNoAnswer, "時間内にガジェットハブから応答がありません"},
    {Str::FailInvalid, "このアドレスは無効です"},
    {Str::FailDns, "名前を解決できません。確認するか IP アドレスを使用"},
    {Str::FailRefused, "ポートが応答しません。Hermes は起動中ですか？"},
    {Str::FailUnreachable, "このネットワークからホストに到達できません"},
    {Str::FailTimeout, "応答がありません。ホストの停止か遮断の可能性"},
    {Str::FailNoTls, "このビルドは TLS (wss://) に非対応"},
    {Str::FailTls, "TLS 失敗: 証明書が信頼できないか wss:// 以外"},
    {Str::FailNotPlugin, "ガジェットプラグイン以外が応答。ポートかパスを確認"},
};
const size_t kStringsJaCount = sizeof(kStringsJa) / sizeof(kStringsJa[0]);
#else
const StrEntry kStringsJa[] = {{Str::Count, ""}};
const size_t kStringsJaCount = 0;
#endif

}  // namespace cz
