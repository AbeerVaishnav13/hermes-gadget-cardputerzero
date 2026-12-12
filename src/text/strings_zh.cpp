// Chinese (Simplified). Keep {0}, {1}... as in the English text. One-line texts must fit their place on
// the 320x170 screen: tests/port/test_strings.cpp has the widths (a character of the 12x12
// font is two columns).
//
// Written in characters only the 12x12 font draws, so the table is empty in the build
// without it (HG_CJK_FONT): the app runs its other build for this language (font_choice.hpp).
#include "hg/font.hpp"
#include "strings.hpp"

namespace cz {

extern const StrEntry kStringsZh[];
extern const size_t kStringsZhCount;

#if HG_CJK_FONT
const StrEntry kStringsZh[] = {
    // The composer
    {Str::ComposeTitle, "发给 Hermes 的消息"},
    {Str::ComposePlaceholder, "输入消息"},
    {Str::ComposeFooter, "Enter 发送  Esc 关闭  Fn+F/X 历史记录"},
    // A question about the photo
    {Str::PhotoAskTitle, "就照片提问"},
    {Str::PhotoAskTypeOrSpeak, "输入，或按住 Tab"},
    {Str::PhotoAskType, "输入你的问题"},
    {Str::PhotoAskFooterMic, "Enter 发送  按住 Tab 说话  Esc 丢弃"},
    {Str::PhotoAskFooter, "Enter 发送  Esc 丢弃"},
    {Str::PhotoKeys, "Enter: 发送给 Hermes   Tab: 重拍"},
    {Str::PhotoSent, "照片已发送给 Hermes"},
    {Str::PhotoSendingQuestion, "正在发送问题和照片"},
    {Str::PhotoDropped, "照片已丢弃"},
    {Str::PhotoNotConnected, "未连接：照片未发送"},
    {Str::PhotoNothingHeard, "没听到声音：照片未发送"},
    // Notices over the hint bar
    {Str::StartHint, "Fn+H 查看快捷键"},
    {Str::Volume, "音量 {0}%"},
    {Str::Muted, "已静音"},
    {Str::Brightness, "亮度 {0}%"},
    {Str::NoAudioDevice, "无音频设备"},
    {Str::NoMicrophone, "没有麦克风：用键盘输入消息"},
    {Str::NewSession, "新会话"},
    {Str::NotConnected, "未连接"},
    {Str::ScreenshotSaved, "截图已保存"},
    {Str::ScreenshotFailed, "截图失败"},
    {Str::StuckHint, "F2: Hermes 连接和设置"},
    {Str::NoNetwork, "无网络：在设置中连接 Wi-Fi"},
    // The key page
    {Str::KeysTitle, "按键"},
    {Str::KeysBack, "Esc 返回"},
    {Str::KeysPage, "Rocky\n"
                    "Space（按住）\t说话，松开即发送\n"
                    "打字\t写消息\n"
                    "Enter\t发送 / 选择 / 是\n"
                    "Esc\t返回：关闭、取消、否\n"
                    "Esc（按住3秒）\t退出应用\n"
                    "Fn+F / Fn+X\t向上 / 向下滚动\n"
                    "Fn+Z / Fn+C\t上一项 / 下一项\n"
                    "y / n\t回答问题（是 / 否）\n"
                    "1..6\t选择答案\n"
                    "Ctrl+N\t新会话\n"
                    "F2 (Fn+2)\t菜单：Hermes 连接、设置\n"
                    "F3 (Fn+3)\tHermes 会话\n"
                    "F4 (Fn+4)\t小组件\n"
                    "F5 (Fn+5)\t相机：Tab 拍照，\n"
                    "\tEnter 连同问题发送照片\n"
                    "\t（输入问题，或按住 Tab 说话）\n"
                    "F10 (Fn+0)\t熄屏 / 亮屏\n"
                    "F12 (Fn+P)\tHermes 角色\n"
                    "Fn+U / Fn+I\t亮度\n"
                    "Fn+S / Fn+D\t设备音量，Fn+A 静音\n"
                    "Fn+J\t截图\n"
                    "Fn+H\t本页"},
    // The app's menu
    {Str::MenuConnection, "Hermes 连接"},
    {Str::MenuNotSet, "未配置"},
    {Str::MenuSettings, "设备设置"},
    {Str::MenuSettingsDetail, "音量、屏幕、说话模式、检测"},
    {Str::MenuForget, "解除配对"},
    {Str::MenuForgetDetail, "用新配对码重新配对"},
    {Str::MenuForgetConfirm, "解除本设备的配对？之后 Hermes 会给它显示新的配对码。"},
    {Str::MenuKeys, "按键"},
    {Str::MenuKeysDetail, "每个按键的作用"},
    {Str::MenuClose, "关闭"},
    {Str::MenuCloseDetail, "返回 Hermes"},
    {Str::MenuYesNo, "Enter: 是    Esc: 否"},
    {Str::MenuFooter, "Fn+F/X 移动  Enter 打开  Esc 返回"},
    // The connection setup
    {Str::SetupTitleFirst, "Rocky 配置：连接到 Hermes"},
    {Str::SetupTitle, "Rocky: Hermes 连接"},
    {Str::SetupAddress, "Hermes 地址"},
    {Str::SetupName, "设备名称"},
    {Str::SetupToken, "访问令牌（可选）"},
    {Str::SetupTokenHide, "Ctrl+T 隐藏"},
    {Str::SetupTokenShow, "Ctrl+T 显示"},
    {Str::SetupAddressHint, "主机 或 主机:端口"},
    {Str::SetupTest, "测试"},
    {Str::SetupSave, "保存"},
    {Str::SetupCancel, "取消"},
    {Str::SetupTesting, "正在测试 {0} ..."},
    {Str::SetupNotSaved, "未保存：Enter 保存，Esc 丢弃"},
    {Str::SetupKeysAddress, "Sym+S :  Sym+N /  Sym+B .  Sym+R -  Fn+F/X 移动"},
    {Str::SetupKeysField, "Enter 下一项  Fn+F/X 移动  Ctrl+U 清空"},
    {Str::SetupKeysButtonsFirst, "Enter 选择  Fn+Z/C 移动  按住 Esc 退出"},
    {Str::SetupKeysButtons, "Enter 选择  Fn+Z/C 移动  Esc 返回"},
    // What is wrong with a typed address
    {Str::AddrEmpty, "输入你的 Hermes 地址"},
    {Str::AddrSpaces, "地址中不能有空格或 @"},
    {Str::AddrScheme, "须使用 ws:// 或 wss://"},
    {Str::AddrV6Bracket, "IPv6 地址缺少结尾的 ]"},
    {Str::AddrV6Port, "端口写法：[地址]:端口"},
    {Str::AddrV6Bad, "不是 IPv6 地址"},
    {Str::AddrBadChar, "名称不能包含 '{0}'"},
    {Str::AddrNoHost, "地址中没有主机名"},
    {Str::AddrBadPort, "端口必须是不超过 65535 的数字"},
    // What a connection test found
    {Str::TestOk, "成功：Hermes gadget hub 已应答"},
    {Str::TestBadToken, "Hermes 拒绝了访问令牌"},
    {Str::TestHermesSaid, "Hermes 回复：{0}"},
    {Str::TestNoAnswer, "gadget hub 未及时应答"},
    {Str::FailInvalid, "该地址无效"},
    {Str::FailDns, "无法解析该名称：检查拼写或改用 IP 地址"},
    {Str::FailRefused, "该端口无应答。Hermes 在运行吗？"},
    {Str::FailUnreachable, "从此网络无法访问该主机"},
    {Str::FailTimeout, "无应答：主机可能已关机或被阻止"},
    {Str::FailNoTls, "此版本不支持 wss:// 所需的 TLS"},
    {Str::FailTls, "TLS 失败：证书不受信任，或不是 wss://"},
    {Str::FailNotPlugin, "有服务应答，但不是 gadget 插件（端口或路径？）"},
};
const size_t kStringsZhCount = sizeof(kStringsZh) / sizeof(kStringsZh[0]);
#else
const StrEntry kStringsZh[] = {{Str::Count, ""}};
const size_t kStringsZhCount = 0;
#endif

}  // namespace cz
