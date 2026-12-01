#pragma once
#include <cwchar>

namespace ui {
inline bool english = false;
struct Translation { const wchar_t *zh, *en; };
inline constexpr Translation strings[] = {
    {L"快滚阈值",L"Fast threshold"},{L"触发距离",L"Trigger distance"},
    {L"最大倍率",L"Max multiplier"},{L"曲线指数",L"Curve power"},
    {L"横滚倍率",L"Horizontal gain"},{L"格",L"notches"},{L"倍",L"×"},
    {L"每格耗时低于此值才计入快滚。",L"Notches faster than this threshold count toward acceleration."},
    {L"达到此连续快滚距离后开始加速。",L"Accelerate after this many consecutive fast notches."},
    {L"最快滚动时允许的最高倍率。",L"The highest multiplier at maximum scroll speed."},
    {L"指数越大，越接近快速滚动时才会明显加速。",L"Higher values concentrate acceleration at faster speeds."},
    {L"按住后退键时的横向滚动倍率。",L"Horizontal multiplier while holding the Back button."},
    {L"轻柔",L"Gentle"},{L"标准",L"Balanced"},{L"迅捷",L"Swift"},{L"加速响应",L"Response curve"},
    {L"等待有效参数",L"Enter valid values"},{L"单格耗时",L"Time per notch"},
    {L"已暂停",L"Paused"},{L"极速模式",L"Accelerated"},{L"普通模式",L"Normal"},
    {L"滚动调校",L"Tuning"},{L"通用设置",L"General"},{L"手感预设",L"Presets"},
    {L"侧键操作",L"Side buttons"},{L"前进键 + 后退键",L"Forward + Back"},
    {L"前进键 + 滚轮",L"Forward + wheel"},{L"后退键 + 滚轮",L"Back + wheel"},
    {L"切换模式",L"Switch mode"},{L"到顶部 / 底部",L"Jump to top / bottom"},{L"横向滚动",L"Scroll horizontally"},
    {L"系统行为",L"System behavior"},{L"排除的应用",L"Excluded apps"},{L"每行一个进程名",L"One process name per line"},
    {L"有未保存的更改",L"Unsaved changes"},{L"设置已同步",L"Settings saved"},
    {L"speed roll 设置",L"speed roll settings"},{L"切换滚动模式",L"Switch scroll mode"},
    {L"立即切换普通 / 极速模式",L"Switch between normal and accelerated scrolling now."},
    {L"减小数值",L"Decrease value"},{L"增大数值",L"Increase value"},
    {L"Ctrl / Alt 滚动时保持原速",L"Keep native scrolling with Ctrl / Alt"},
    {L"登录 Windows 时启动",L"Start when I sign in to Windows"},
    {L"管理 Windows 启动应用",L"Manage Windows startup apps"},
    {L"这些应用保持原生滚动，不启用侧键滚轮动作。",L"Use native scrolling and disable side-button scroll actions in these apps."},
    {L"恢复默认值",L"Reset defaults"},{L"取消",L"Cancel"},{L"保存并应用",L"Save and apply"},
    {L"已切换到极速模式",L"Accelerated mode on"},{L"已切换到普通模式",L"Normal mode on"},
    {L"已直达顶部",L"Jump to top"},{L"已直达底部",L"Jump to bottom"},
    {L"已全局禁用",L"Disabled globally"},{L" | 黑名单 ",L" | Excluded: "},
    {L"参数错误",L"Invalid setting"},{L"%ls 必须是 %.1f 到 %.1f 之间的数字。",L"%ls must be a number between %.1f and %.1f."},
    {L"MinFastTicks 必须是 1 到 24 之间的整数。",L"MinFastTicks must be a whole number from 1 to 24."},
    {L"无法写入配置目录中的 config.ini。",L"Could not write config.ini in the settings directory."},
    {L"保存失败",L"Could not save"},{L"配置已保存并生效",L"Settings saved and applied"},
    {L"配置已保存，但开机自启设置失败 (%lu)",L"Settings saved, but startup could not be updated (%lu)"},
    {L"打开参数设置",L"Open settings"},{L"切换模式 (普通 / 极速)",L"Switch mode (normal / accelerated)"},
    {L"禁用所有程序",L"Disable for all apps"},{L"退出程序",L"Exit"},
    {L"speed roll 初始化失败。",L"speed roll could not initialize."},
    {L"无法启动滚轮投递线程。",L"Could not start the wheel worker."},
    {L"无法安装全局鼠标钩子。",L"Could not install the global mouse hook."},
    {L"无法打开应用数据目录。",L"Could not open the application data directory."},
    {L"无法保存语言偏好",L"Language changed for this session only"},
    {L"无法打开 Windows 启动设置",L"Could not open Windows startup settings"}
};
inline const wchar_t* tr(const wchar_t* source) {
    if (english) for (const auto& s : strings) if (std::wcscmp(source,s.zh)==0) return s.en;
    return source;
}
}
