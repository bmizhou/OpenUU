#include "setup_strings.h"

#include <windows.h>

#include "setup_common.h"

namespace openuu::setup {
namespace {

constexpr const wchar_t* kTable[][3] = {
    // WindowTitle
    {L"OpenUU 安装程序", L"OpenUU 安裝程式", L"OpenUU Setup"},
    // Tagline
    {L"免费开源远程控制与独家单应用无缝窗口工具 —— 全屏 WGC、单窗直连、锁屏穿透，一步到位。",
     L"免費開源遠端控制與獨家單應用無縫視窗工具 —— 全螢幕 WGC、單窗直連、鎖屏穿透，一步到位。",
     L"Free open-source remote desktop & seamless app windows \u2014 WGC capture, single-window streaming, and lock-screen control."},
    // Install
    {L"立即安装", L"立即安裝", L"Install now"},
    // Upgrade
    {L"立即升级", L"立即升級", L"Upgrade now"},
    // InstallTo
    {L"安装到", L"安裝到", L"Install to"},
    // Needs
    {L"需要 %1 MB", L"需要 %1 MB", L"%1 MB required"},
    // Agree
    {L"我已阅读并同意", L"我已閱讀並同意", L"I accept the"},
    // License
    {L"许可协议", L"授權協議", L"License Agreement"},
    // LicenseTitle
    {L"开源许可与使用声明", L"開源授權與使用聲明", L"Open-Source License & Notice"},
    // LicenseText
    {L"OpenUU 为免费开源的跨平台远程控制与单应用无缝窗口软件，仅供个人与授权设备间的远程访问与协同办公使用，请勿用于任何未经授权的访问。\n\n本 Windows 安装包内置 Rust openuu-core 传输核心、Windows.Graphics.Capture (WGC) 抓屏与 Media Foundation 硬件编解码模块，以及 .NET 8 独立运行时。",
     L"OpenUU 為免費開源的跨平台遠端控制與單應用無縫視窗軟體，僅供個人與授權裝置間的遠端存取與協同辦公使用，請勿用於任何未經授權的存取。\n\n本 Windows 安裝程式內建 Rust openuu-core 傳輸核心、Windows.Graphics.Capture (WGC) 擷取與 Media Foundation 硬體編解碼模組，以及 .NET 8 獨立執行環境。",
     L"OpenUU is free, open-source remote desktop and seamless single-application streaming software intended strictly for authorized devices.\n\nThis Windows package bundles the Rust openuu-core transport engine, Windows.Graphics.Capture (WGC) + Media Foundation hardware codec helper, and a self-contained .NET 8 runtime."},
    // Custom
    {L"自定义安装", L"自訂安裝", L"Custom install"},
    // SecLocation
    {L"安装位置", L"安裝位置", L"Location"},
    // AppDir
    {L"程序目录", L"程式目錄", L"App folder"},
    // AppDirSub
    {L"升级时会沿用当前目录", L"升級時會沿用目前目錄", L"Upgrades keep the current folder"},
    // Browse
    {L"浏览\u2026", L"瀏覽\u2026", L"Browse\u2026"},
    // SpaceFree
    {L"%1 可用 %2", L"%1 可用 %2", L"%2 free on %1"},
    // SecOther
    {L"快捷方式", L"捷徑", L"Shortcuts"},
    // OptDesktop
    {L"创建桌面快捷方式", L"建立桌面捷徑", L"Create desktop shortcut"},
    // OptDesktopSub
    {L"同时会添加到开始菜单", L"同時會新增到開始功能表", L"Also added to the Start menu"},
    // Back
    {L"返回", L"返回", L"Back"},
    // Cancel
    {L"取消", L"取消", L"Cancel"},
    // On
    {L"开", L"開", L"On"},
    // Off
    {L"关", L"關", L"Off"},
    // StepExtract
    {L"解压程序文件", L"解壓縮程式檔案", L"Extracting files"},
    // StepRegister
    {L"创建快捷方式与系统服务", L"建立捷徑與系統服務", L"Creating shortcuts & service"},
    // StepFinish
    {L"完成", L"完成", L"Finishing"},
    // S1Title
    {L"WGC 零侵入采屏与硬件编解码", L"WGC 零侵入擷取與硬體編解碼", L"WGC capture & hardware codecs"},
    // S1Text
    {L"基于 Windows.Graphics.Capture (CreateForMonitor) 与 Media Foundation H.264/HEVC 硬件编解码，彻底移除 DXGI DuplicateOutput，Win11 自动隐藏黄框。",
     L"基於 Windows.Graphics.Capture (CreateForMonitor) 與 Media Foundation H.264/HEVC 硬體編解碼，徹底移除 DXGI DuplicateOutput，Win11 自動隱藏黃框。",
     L"Windows.Graphics.Capture (CreateForMonitor) with Media Foundation H.264/HEVC hardware acceleration, zero DXGI DuplicateOutput, and borderless capture on Windows 11."},
    // S2Title
    {L"独家单应用无缝窗口", L"獨家單應用無縫視窗", L"Seamless single-app windows"},
    // S2Text
    {L"通过 PrintWindow 与独立 ProxyWindow 体系，将远端单个应用窗口直接投射到本地桌面，像原生窗口一样自由排版。",
     L"透過 PrintWindow 與獨立 ProxyWindow 體系，將遠端單個應用視窗直接投射至本機桌面，如原生視窗般自由排版。",
     L"Stream individual remote applications into native-feeling ProxyWindow frames via PrintWindow(PW_RENDERFULLCONTENT)."},
    // S3Title
    {L"锁屏与 UAC 双态无缝穿透", L"鎖屏與 UAC 雙態無縫穿透", L"Lock-screen & UAC dual-state control"},
    // S3Text
    {L"配套 OpenUUService 后台服务：普通桌面由用户态 WGC 子进程采集，进入锁屏或 UAC 弹窗瞬间切换 SYSTEM 纯 GDI 接管，支持远程输入密码解锁。",
     L"配套 OpenUUService 後台服務：一般桌面由使用者態 WGC 子處理程序擷取，進入鎖屏或 UAC 視窗瞬間切換 SYSTEM 純 GDI 接管，支援遠端輸入密碼解鎖。",
     L"OpenUUService runs a user-mode WGC child on the normal desktop and switches instantaneously to SYSTEM GDI capture on Winlogon / UAC."},
    // S4Title
    {L"双向剪贴板与文件拖拽", L"雙向剪貼簿與檔案拖曳", L"Bidirectional clipboard & file drop"},
    // S4Text
    {L"支持文字、图片与文件跨端剪贴板同步，直接将本地文件拖入远端窗口即可快速投送。",
     L"支援文字、圖片與檔案跨端剪貼簿同步，直接將本機檔案拖入遠端視窗即可快速投遞。",
     L"Synchronize text, images and files across devices, or drag and drop files straight into remote windows."},
    // S5Title
    {L"低延迟 WASAPI 远程音频", L"低延遲 WASAPI 遠端音訊", L"Low-latency WASAPI audio"},
    // S5Text
    {L"48kHz 立体声 AAC-LC 实时音频回传，支持在远控会话期间自动静音被控端物理扬声器。",
     L"48kHz 立體聲 AAC-LC 即時音訊回傳，支援在遠控工作階段期間自動靜音被控端實體揚聲器。",
     L"48 kHz stereo AAC-LC loopback streaming with optional automatic host speaker muting during remote sessions."},
    // S6Title
    {L"局域网直连、P2P 与动态画质", L"區域網路直連、P2P 與動態畫質", L"LAN direct, UDP P2P & adaptive bitrate"},
    // S6Text
    {L"支持内网直连、跨网 UDP P2P 打洞与中继链路自适应，根据 RTT 与丢包动态调节帧率、分辨率与码率。",
     L"支援內網直連、跨網 UDP P2P 打洞與中繼鏈路自適應，依據 RTT 與封包遺失動態調整影格率、解析度與位元率。",
     L"Seamless LAN direct, UDP P2P hole-punching, and relay paths with live RTT-aware resolution and bitrate adaptation."},
    // DoneTitle
    {L"OpenUU 已准备就绪", L"OpenUU 已準備就緒", L"OpenUU is ready"},
    // DoneSub
    {L"安装完成。你可以立即启动 OpenUU 开始远程控制与单应用窗口共享。",
     L"安裝完成。你可以立即啟動 OpenUU 開始遠端控制與單應用視窗共享。",
     L"Setup is complete. Launch OpenUU to start controlling or sharing your desktop and apps."},
    // DoneTitleUp
    {L"已升级到 %1", L"已升級到 %1", L"Upgraded to %1"},
    // DoneSubUp
    {L"你的设备码、信任列表与服务配置均已保留。",
     L"你的裝置碼、信任清單與服務設定均已保留。",
     L"Your device code, trusted peers and service configuration were preserved."},
    // SumDesktop
    {L"桌面快捷方式", L"桌面捷徑", L"Desktop shortcut"},
    // SumStartMenu
    {L"开始菜单快捷方式", L"開始功能表捷徑", L"Start menu shortcut"},
    // Close
    {L"关闭", L"關閉", L"Close"},
    // Launch
    {L"启动 OpenUU", L"啟動 OpenUU", L"Launch OpenUU"},
    // LockedTitle
    {L"安装文件被占用", L"安裝檔案被佔用", L"Installation files are in use"},
    // LockedText
    {L"其他程序可能正在使用 OpenUU 组件。请关闭下列程序后重试；取消将保留原版本。",
     L"其他程式可能正在使用 OpenUU 元件。請關閉下列程式後重試；取消將保留原版本。",
     L"Other programs may be using OpenUU components. Close the programs listed below, then retry."},
    // LockedUnknown
    {L"无法识别占用程序。请关闭正在使用下列文件的程序后重试。",
     L"無法識別佔用程式。請關閉正在使用下列檔案的程式後重試。",
     L"The program using these files could not be identified. Close programs using the files below, then retry."},
    // LockedLog
    {L"完整信息已保存到安装日志：", L"完整資訊已儲存至安裝記錄：", L"Full details are saved in the setup log:"},
    // LockedApps
    {L"请退出以下应用", L"請結束下列應用程式", L"Quit these apps to continue"},
    // Retry
    {L"重试", L"重試", L"Retry"},
    // CancelTitle
    {L"要取消安装吗？", L"要取消安裝嗎？", L"Cancel setup?"},
    // CancelText
    {L"已复制的文件会被清理，电脑不会留下任何改动。",
     L"已複製的檔案會被清除，電腦不會留下任何變更。",
     L"Copied files will be removed and nothing will be left on this PC."},
    // KeepInstalling
    {L"继续安装", L"繼續安裝", L"Keep installing"},
    // CancelYes
    {L"取消安装", L"取消安裝", L"Cancel setup"},
    // ErrorTitle
    {L"安装没有完成", L"安裝沒有完成", L"Setup did not finish"},
    // ErrorRolledBack
    {L"原来的 OpenUU 保持不变，可以稍后重试。",
     L"原來的 OpenUU 保持不變，可以稍後重試。",
     L"Your existing OpenUU was left unchanged. You can try again later."},
    // OpenLog
    {L"打开安装日志", L"開啟安裝記錄", L"Open setup log"},
    // BadDir
    {L"请选择一个有效的本地文件夹。", L"請選擇一個有效的本機資料夾。", L"Please choose a valid local folder."},
    // NoSpace
    {L"磁盘空间不足。", L"磁碟空間不足。", L"Not enough disk space."},
    // UnWindowTitle
    {L"OpenUU 卸载程序", L"OpenUU 解除安裝程式", L"OpenUU Uninstall"},
    // UnTitle
    {L"卸载 OpenUU", L"解除安裝 OpenUU", L"Uninstall OpenUU"},
    // UnSub
    {L"将停止并移除 OpenUUService 后台服务，然后删除程序文件。",
     L"將停止並移除 OpenUUService 後台服務，然後刪除程式檔案。",
     L"Stops and removes the OpenUUService background service, then deletes the app files."},
    // UnClean
    {L"同时删除设置、日志与设备配置数据", L"同時刪除設定、記錄與裝置設定資料", L"Also remove settings, logs and device config"},
    // UnCleanSub
    {L"清理 AppData 与 ProgramData 中的 OpenUU 配置和日志", L"清理 AppData 與 ProgramData 中的 OpenUU 設定和記錄", L"Removes OpenUU configuration and logs in AppData and ProgramData"},
    // UnService
    {L"OpenUUService 后台服务", L"OpenUUService 後台服務", L"OpenUUService background service"},
    // UnServiceOn
    {L"已安装 \u00b7 卸载时会自动停止并移除", L"已安裝 \u00b7 解除安裝時會自動停止並移除", L"Installed \u00b7 stopped and removed automatically"},
    // UnServiceNone
    {L"未安装", L"未安裝", L"Not installed"},
    // UnBtn
    {L"卸载", L"解除安裝", L"Uninstall"},
    // UnDone
    {L"已卸载。感谢使用 OpenUU。", L"已解除安裝。感謝使用 OpenUU。", L"Uninstalled. Thanks for using OpenUU."},
    // UnDoneReboot
    {L"已卸载。部分文件正在使用，将在重启电脑后删除。",
     L"已解除安裝。部分檔案正在使用中，將在重新啟動電腦後刪除。",
     L"Uninstalled. Some files are in use and will be removed after a restart."},
    // UnFailed
    {L"卸载未完成，OpenUU 没有被移除。", L"解除安裝未完成，OpenUU 沒有被移除。", L"Uninstall did not finish. OpenUU was not removed."},
    // EndRetry
    {L"结束进程并重试", L"結束處理程序並重試", L"End processes and retry"},
    // EndConfirm
    {L"将结束列表中可核验的占用进程，未保存的内容可能丢失。请先保存工作。是否继续？",
     L"將結束清單中可核驗的佔用處理程序，未儲存的內容可能遺失。請先儲存工作。是否繼續？",
     L"End the verified processes in this list? Unsaved work may be lost. Continue?"},
    // EndFailed
    {L"部分进程未能结束，请查看安装日志或手动退出后重试。",
     L"部分處理程序未能結束，請查看安裝記錄或手動結束後重試。",
     L"Some processes could not be ended. Check the setup log or quit them manually and retry."},
};

static_assert(sizeof(kTable) / sizeof(kTable[0]) == static_cast<size_t>(Str::Count));

}  // namespace

Lang DetectLanguage(const wchar_t* lang_switch) {
    if (lang_switch && *lang_switch) {
        const std::wstring name = lang_switch;
        if (EqualsNoCase(name, L"chinesesimp") || EqualsNoCase(name, L"zh-cn")) return Lang::ZhHans;
        if (EqualsNoCase(name, L"chinesetrad") || EqualsNoCase(name, L"zh-tw")) return Lang::ZhHant;
        if (EqualsNoCase(name, L"english") || EqualsNoCase(name, L"en")) return Lang::En;
    }
    const LANGID id = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(id) != LANG_CHINESE) return Lang::En;
    switch (SUBLANGID(id)) {
        case SUBLANG_CHINESE_TRADITIONAL:
        case SUBLANG_CHINESE_HONGKONG:
        case SUBLANG_CHINESE_MACAU:
            return Lang::ZhHant;
        default:
            return Lang::ZhHans;
    }
}

const wchar_t* Text(Lang lang, Str id) {
    return kTable[static_cast<int>(id)][static_cast<int>(lang)];
}

}  // namespace openuu::setup
