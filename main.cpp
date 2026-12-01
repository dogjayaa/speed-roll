// speed roll - lightweight native Win32 mouse-wheel enhancer.
// C++17, no third-party runtime.
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <imm.h>
#include <psapi.h>

#include "resource.h"
#include "wheel_motion.h"
#include "ui_language.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {
using ui::tr;

constexpr ULONG_PTR kInjectedTag = 0x57414343;  // "WACC"
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kInjectMessage = WM_APP + 2;
constexpr UINT kToastTimerId = 1;
constexpr UINT_PTR kToastLifetimeMs = 1000;
constexpr UINT kHomeEndCooldownMs = 250;
constexpr double kDefaultFastThreshold = 100.0;
constexpr int kDefaultMinFastTicks = 3;
constexpr double kDefaultMaxMultiplier = 8.0;
constexpr double kDefaultCurvePower = 1.8;
constexpr double kDefaultHorizontalMultiplier = 1.0;

constexpr wchar_t kIniSection[] = L"speed roll";
constexpr wchar_t kRunKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"speed roll";
constexpr wchar_t kLegacyRunValue[] = L"WheelAccel";
constexpr wchar_t kMainClass[] = L"SpeedRoll.MainWindow";
constexpr wchar_t kSettingsClass[] = L"SpeedRoll.SettingsWindow";
constexpr wchar_t kToastClass[] = L"SpeedRoll.ToastWindow";

enum TrayCommand : UINT {
    IDM_OPEN_SETTINGS = 1001,
    IDM_TOGGLE_MODE = 1002,
    IDM_GLOBAL_DISABLE = 1003,
    IDM_DISABLE_CURRENT_APP = 1004,
    IDM_EXIT = 1005,
};

enum InjectAction : WPARAM {
    INJECT_WHEEL = 1,
    INJECT_HWHEEL = 2,
    INJECT_XBUTTON1 = 3,
    INJECT_XBUTTON2 = 4,
};

enum SettingsId : int {
    IDC_EDIT_FAST = 2001,
    IDC_EDIT_MIN_TICKS,
    IDC_EDIT_MAX,
    IDC_EDIT_CURVE,
    IDC_EDIT_HORIZONTAL,
    IDC_CHK_ZOOM,
    IDC_CHK_AUTOSTART,
    IDC_EDIT_BLACKLIST,
    IDC_BTN_SAVE,
    IDC_BTN_RESET,
    IDC_BTN_CLOSE,
    IDC_PAGE_TUNE, IDC_PAGE_GENERAL,
    IDC_PROFILE_SOFT, IDC_PROFILE_DEFAULT, IDC_PROFILE_FAST,
    IDC_MODE, IDC_LANGUAGE, IDC_STEP_FIRST = 2100,
};
int g_settingsPage = 0;
void SelectSettingsPage(int page);
constexpr int kSettingsWidth = 816, kSettingsHeight = 512;

struct Config {
    double fastThreshold = kDefaultFastThreshold;
    int minFastTicks = kDefaultMinFastTicks;
    double maxMultiplier = kDefaultMaxMultiplier;
    double curvePower = kDefaultCurvePower;
    double horizontalMultiplier = kDefaultHorizontalMultiplier;
    bool preventZoomOverrun = true;
    bool globalDisabled = false;
    std::vector<std::wstring> disabledProcesses;
};

HINSTANCE g_instance = nullptr;
HWND g_mainWindow = nullptr;
HWND g_settingsWindow = nullptr;
HWND g_tooltipWindow = nullptr;
HWND g_toastWindow = nullptr;
HHOOK g_mouseHook = nullptr;
HANDLE g_instanceMutex = nullptr;
HICON g_appIcon = nullptr;
HICON g_appIconSmall = nullptr;
HFONT g_uiFont = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_metricFont = nullptr;
HFONT g_tinyFont = nullptr;
HFONT g_subtitleFont = nullptr;
HFONT g_headerFont = nullptr;
HFONT g_hintFont = nullptr;
HFONT g_toastFont = nullptr;
HBRUSH g_cardBrush = nullptr;
HBRUSH g_editBrush = nullptr;
NOTIFYICONDATAW g_trayData{};
UINT g_taskbarCreatedMessage = 0;

Config g_config;
bool g_hyperMode = true;
bool g_autoStart = false;
bool g_packaged = false;
std::wstring g_exePath;
std::wstring g_dataDir;
struct CaptionBinding { HWND window; const wchar_t* zh; bool tooltip; };
std::vector<CaptionBinding> g_captions;
std::wstring g_exeName;
std::wstring g_configPath;
std::wstring g_lastActiveProcess;
std::wstring g_toastText;
int g_dpi = 96;
int g_focusedEditId = 0;

// PID -> process name cache. The low-level mouse hook must never open another
// process on the input path, so names are resolved once per PID and reused.
constexpr size_t kPidCacheLimit = 512;
std::unordered_map<DWORD, std::wstring> g_pidCache;
HWINEVENTHOOK g_foregroundHook = nullptr;

// Foreground cache filled by the WinEvent hook. The mouse hook only reads
// these two values, so scrolling never performs a window/process query.
std::wstring g_currentForegroundProc;
HWND g_currentForegroundWindow = nullptr;

// Opt-in latency diagnostics. Enabled when "diagnostics.on" sits next to the
// executable; the counters are updated from the hook with interlocked ops only
// and flushed to diagnostics.log from the message loop.
bool g_diagEnabled = false;
volatile LONG g_diagWheelCount = 0;
volatile LONG g_diagDelayBuckets[6] = {};
volatile LONG g_diagDelaySumMs = 0;
volatile LONG g_diagDelayMaxMs = 0;
volatile LONG g_diagWorkSumUs = 0;
volatile LONG g_diagWorkMaxUs = 0;

// Single-producer/single-consumer injection queue. The hook only enqueues and
// signals; a separate high-priority thread performs SendInput so the hook
// thread never blocks inside the input stack.
constexpr size_t kInjectQueueSize = 1024;
struct InjectEntry {
    InjectAction action;
    LONG_PTR data;
    std::uint64_t generation;
    HWND target;
    bool protectZoom;
};
InjectEntry g_injectQueue[kInjectQueueSize]{};
std::atomic<size_t> g_injectHead{0};
std::atomic<size_t> g_injectTail{0};
HANDLE g_injectEvent = nullptr;
HANDLE g_injectThread = nullptr;
std::atomic<bool> g_stopInjection{false};
std::atomic<std::uint64_t> g_wheelGeneration{0};

// Side-button state. XBUTTON1 = back, XBUTTON2 = forward.
bool g_x1Down = false;
bool g_x2Down = false;
bool g_x1UsedAsModifier = false;
bool g_x2UsedAsModifier = false;
bool g_comboLatched = false;
DWORD g_lastHomeEndTick = 0;

// Wheel acceleration state.
LARGE_INTEGER g_qpcFrequency{};
wheel::Vertical g_vertical;
wheel::Distance g_horizontal;
int g_horizontalDirection = 0;

void ResetWheelAcceleration();

int Scale(int value) {
    return MulDiv(value, g_dpi, 96);
}

std::wstring ToLower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return value;
}

std::wstring Trim(const std::wstring& value) {
    size_t begin = 0;
    while (begin < value.size() && std::iswspace(value[begin])) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::iswspace(value[end - 1])) {
        --end;
    }
    return value.substr(begin, end - begin);
}

bool EndsWithNoCase(const std::wstring& value, const std::wstring& suffix) {
    if (value.size() < suffix.size()) {
        return false;
    }
    return _wcsicmp(value.c_str() + (value.size() - suffix.size()), suffix.c_str()) == 0;
}

std::wstring NormalizeProcessName(std::wstring name) {
    size_t slash = name.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        name = name.substr(slash + 1);
    }
    if (EndsWithNoCase(name, L".exe")) {
        name.resize(name.size() - 4);
    }
    return ToLower(Trim(name));
}

std::wstring GetModuleFilePath() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        DWORD copied = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (copied == 0) {
            return std::wstring();
        }
        if (copied < buffer.size() - 1) {
            return std::wstring(buffer.data(), copied);
        }
        if (buffer.size() >= 32768) {
            return std::wstring(buffer.data(), copied);
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring GetDirectoryName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return L".";
    }
    return path.substr(0, slash);
}

bool ParseInt(const std::wstring& text, int& value) {
    std::wstring trimmed = Trim(text);
    if (trimmed.empty()) {
        return false;
    }
    errno = 0;
    wchar_t* end = nullptr;
    long parsed = std::wcstol(trimmed.c_str(), &end, 10);
    if (end == trimmed.c_str()) {
        return false;
    }
    while (*end != L'\0' && std::iswspace(*end)) {
        ++end;
    }
    if (*end != L'\0' || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX) {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

bool ParseDouble(const std::wstring& text, double& value) {
    std::wstring trimmed = Trim(text);
    if (trimmed.empty()) {
        return false;
    }
    errno = 0;
    wchar_t* end = nullptr;
    double parsed = std::wcstod(trimmed.c_str(), &end);
    if (end == trimmed.c_str()) {
        return false;
    }
    while (*end != L'\0' && std::iswspace(*end)) {
        ++end;
    }
    if (*end != L'\0' || errno == ERANGE || !std::isfinite(parsed)) {
        return false;
    }
    value = parsed;
    return true;
}

std::wstring FormatDouble(double value) {
    wchar_t buffer[64]{};
    std::swprintf(buffer, _countof(buffer), L"%.4f", value);
    std::wstring text(buffer);
    while (text.size() > 1 && text.back() == L'0') {
        text.pop_back();
    }
    if (!text.empty() && text.back() == L'.') {
        text.pop_back();
    }
    return text;
}

std::wstring GetControlText(HWND parent, int id) {
    HWND control = GetDlgItem(parent, id);
    if (!control) {
        return std::wstring();
    }
    int length = GetWindowTextLengthW(control);
    if (length <= 0) {
        return std::wstring();
    }
    std::vector<wchar_t> buffer(static_cast<size_t>(length) + 1);
    GetWindowTextW(control, buffer.data(), length + 1);
    return std::wstring(buffer.data(), static_cast<size_t>(length));
}

void SetControlText(HWND parent, int id, const std::wstring& text) {
    SetDlgItemTextW(parent, id, text.c_str());
}

std::wstring GetProcessNameById(DWORD processId) {
    if (processId == 0) {
        return std::wstring();
    }
    auto cached = g_pidCache.find(processId);
    if (cached != g_pidCache.end()) {
        return cached->second;
    }

    std::wstring name;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (process) {
        wchar_t path[1024]{};
        DWORD pathLength = _countof(path);
        if (QueryFullProcessImageNameW(process, 0, path, &pathLength)) {
            name = NormalizeProcessName(std::wstring(path, pathLength));
        }
        CloseHandle(process);
    }

    // A clear-all policy keeps the common case O(1) and bounds memory; it is
    // far cheaper than evicting individual entries on this path.
    if (g_pidCache.size() >= kPidCacheLimit) {
        g_pidCache.clear();
    }
    g_pidCache.emplace(processId, name);
    return name;
}

std::wstring GetWindowProcessName(HWND window) {
    if (!window) {
        return std::wstring();
    }
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    return GetProcessNameById(processId);
}

bool IsShellOrSelf(const std::wstring& name) {
    if (name.empty()) {
        return true;
    }
    return name == g_exeName || name == L"explorer" || name == L"shellexperiencehost" ||
           name == L"searchhost";
}

// Refreshes both the blacklist-facing foreground process and the tray-facing
// display name. Runs only on foreground changes, never on the wheel path.
void UpdateForegroundCache(HWND window) {
    HWND root = window ? GetAncestor(window, GA_ROOT) : nullptr;
    if (!root) root = window;
    if (root != g_currentForegroundWindow) ResetWheelAcceleration();
    g_currentForegroundWindow = root;
    std::wstring foreground = GetWindowProcessName(window);
    g_currentForegroundProc = foreground;
    if (foreground.empty()) {
        return;
    }
    if (!IsShellOrSelf(foreground)) {
        g_lastActiveProcess = foreground;
    }
}

void UpdateLastActiveProcess() {
    UpdateForegroundCache(GetForegroundWindow());
}

// Runs on this thread's message loop for every foreground change; the mouse
// hook no longer polls the foreground window or opens processes per event.
void CALLBACK ForegroundEventProc(HWINEVENTHOOK, DWORD event, HWND window, LONG objectId,
                                  LONG childId, DWORD, DWORD) {
    if (event == EVENT_SYSTEM_FOREGROUND && objectId == OBJID_WINDOW &&
        childId == CHILDID_SELF) {
        UpdateForegroundCache(window);
    }
}

bool IsBlacklisted(const std::wstring& processName) {
    if (processName.empty()) {
        return false;
    }
    for (const auto& entry : g_config.disabledProcesses) {
        if (entry == processName) {
            return true;
        }
    }
    return false;
}

std::vector<std::wstring> ParseBlacklist(const std::wstring& text) {
    std::vector<std::wstring> result;
    size_t start = 0;
    while (start <= text.size()) {
        size_t separator = text.find_first_of(L";\r\n", start);
        std::wstring token = separator == std::wstring::npos
                                 ? text.substr(start)
                                 : text.substr(start, separator - start);
        token = NormalizeProcessName(token);
        if (!token.empty() &&
            std::find(result.begin(), result.end(), token) == result.end()) {
            result.push_back(token);
        }
        if (separator == std::wstring::npos) {
            break;
        }
        start = separator + 1;
    }
    return result;
}

std::wstring SerializeBlacklist() {
    std::wstring result;
    for (size_t i = 0; i < g_config.disabledProcesses.size(); ++i) {
        if (i != 0) {
            result.push_back(L';');
        }
        result += g_config.disabledProcesses[i];
    }
    return result;
}

std::wstring BlacklistForEditor() {
    std::wstring result;
    for (size_t i = 0; i < g_config.disabledProcesses.size(); ++i) {
        if (i != 0) {
            result += L"\r\n";
        }
        result += g_config.disabledProcesses[i];
    }
    return result;
}

double Clamp(double value, double minimum, double maximum) {
    return std::max(minimum, std::min(maximum, value));
}

double ReadIniDouble(const wchar_t* key, double fallback) {
    wchar_t buffer[128]{};
    GetPrivateProfileStringW(kIniSection, key, L"", buffer, _countof(buffer),
                             g_configPath.c_str());
    double value = fallback;
    if (!ParseDouble(buffer, value)) {
        return fallback;
    }
    return value;
}

bool InitDataDirectory(std::wstring& directory) {
    using GetFamily = LONG(WINAPI*)(UINT32*, PWSTR);
    GetFamily getFamily = nullptr;
    auto address = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFamilyName");
    static_assert(sizeof(address)==sizeof(getFamily));
    std::memcpy(&getFamily,&address,sizeof(address));
    if (!getFamily) return true;
    UINT32 length=0;
    const LONG result=getFamily(&length,nullptr);
    if (result==APPMODEL_ERROR_NO_PACKAGE) return true;
    if (result!=ERROR_INSUFFICIENT_BUFFER || !length) return false;
    std::vector<wchar_t> family(length);
    if (getFamily(&length,family.data())!=ERROR_SUCCESS) return false;
    PWSTR base=nullptr;
    // Same flag as KF_FLAG_NO_PACKAGE_REDIRECTION in newer SDK headers.
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_NO_APPCONTAINER_REDIRECTION,nullptr,&base))) return false;
    directory=std::wstring(base)+L"\\Packages\\"+family.data()+L"\\LocalState";
    CoTaskMemFree(base);
    const int created=SHCreateDirectoryExW(nullptr,directory.c_str(),nullptr);
    g_packaged=true;
    return created==ERROR_SUCCESS || created==ERROR_ALREADY_EXISTS;
}

void LoadConfig() {
    wchar_t lang[16]{};
    GetPrivateProfileStringW(kIniSection,L"Language",L"",lang,16,g_configPath.c_str());
    ui::english=_wcsicmp(lang,L"en")==0 ||
        (_wcsicmp(lang,L"zh-CN")!=0 && PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_CHINESE);
    g_config.fastThreshold = ReadIniDouble(L"FastThreshold", kDefaultFastThreshold);
    g_config.minFastTicks = static_cast<int>(
        GetPrivateProfileIntW(kIniSection, L"MinFastTicks", kDefaultMinFastTicks,
                              g_configPath.c_str()));
    g_config.maxMultiplier = ReadIniDouble(L"MaxMultiplier", kDefaultMaxMultiplier);
    g_config.curvePower = ReadIniDouble(L"CurvePower", kDefaultCurvePower);
    g_config.horizontalMultiplier =
        ReadIniDouble(L"HorizontalMultiplier", kDefaultHorizontalMultiplier);
    g_config.preventZoomOverrun =
        GetPrivateProfileIntW(kIniSection, L"PreventZoomOverrun", 1, g_configPath.c_str()) != 0;
    g_config.globalDisabled =
        GetPrivateProfileIntW(kIniSection, L"GlobalDisabled", 0, g_configPath.c_str()) != 0;

    std::vector<wchar_t> blacklist(32768);
    GetPrivateProfileStringW(kIniSection, L"DisabledProcesses", L"", blacklist.data(),
                             static_cast<DWORD>(blacklist.size()), g_configPath.c_str());
    g_config.disabledProcesses = ParseBlacklist(blacklist.data());

    g_config.fastThreshold = Clamp(g_config.fastThreshold, 1.0, 5000.0);
    g_config.minFastTicks = std::max(1, std::min(24, g_config.minFastTicks));
    g_config.maxMultiplier = Clamp(g_config.maxMultiplier, 1.0, 100.0);
    g_config.curvePower = Clamp(g_config.curvePower, 0.1, 10.0);
    g_config.horizontalMultiplier = Clamp(g_config.horizontalMultiplier, 0.1, 20.0);
}

bool WriteDouble(const wchar_t* key, double value) {
    wchar_t buffer[64]{};
    std::swprintf(buffer, _countof(buffer), L"%.6f", value);
    return WritePrivateProfileStringW(kIniSection, key, buffer, g_configPath.c_str()) != FALSE;
}

bool SaveConfig() {
    bool ok = true;
    wchar_t minTicks[32]{};
    std::swprintf(minTicks, _countof(minTicks), L"%d", g_config.minFastTicks);

    ok = WriteDouble(L"FastThreshold", g_config.fastThreshold) && ok;
    ok = WritePrivateProfileStringW(kIniSection, L"MinFastTicks", minTicks,
                                    g_configPath.c_str()) != FALSE && ok;
    ok = WriteDouble(L"MaxMultiplier", g_config.maxMultiplier) && ok;
    ok = WriteDouble(L"CurvePower", g_config.curvePower) && ok;
    ok = WriteDouble(L"HorizontalMultiplier", g_config.horizontalMultiplier) && ok;
    ok = WritePrivateProfileStringW(kIniSection, L"PreventZoomOverrun",
                                    g_config.preventZoomOverrun ? L"1" : L"0",
                                    g_configPath.c_str()) != FALSE && ok;
    ok = WritePrivateProfileStringW(kIniSection, L"GlobalDisabled",
                                    g_config.globalDisabled ? L"1" : L"0",
                                    g_configPath.c_str()) != FALSE && ok;
    std::wstring blacklist = SerializeBlacklist();
    ok = WritePrivateProfileStringW(kIniSection, L"DisabledProcesses", blacklist.c_str(),
                                    g_configPath.c_str()) != FALSE && ok;
    // Remove the obsolete pre-MinFastTicks key when upgrading an old config.
    WritePrivateProfileStringW(kIniSection, L"HyperMultiplier", nullptr, g_configPath.c_str());
    return ok;
}

bool QueryAutoStart() {
    if (g_packaged) return false; // The Store view links to the Windows startup manager.
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    wchar_t value[2048]{};
    DWORD type = 0;
    DWORD bytes = sizeof(value) - sizeof(wchar_t);
    LONG result = RegQueryValueExW(key, kRunValue, nullptr, &type,
                                   reinterpret_cast<LPBYTE>(value), &bytes);
    if (result != ERROR_SUCCESS) {
        // Migration fallback for the pre-rename autostart value.
        bytes = sizeof(value) - sizeof(wchar_t);
        result = RegQueryValueExW(key, kLegacyRunValue, nullptr, &type,
                                  reinterpret_cast<LPBYTE>(value), &bytes);
    }
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        return false;
    }
    value[_countof(value) - 1] = L'\0';
    return value[0] != L'\0';
}

bool SetAutoStart(bool enabled, DWORD* errorCode = nullptr) {
    if (g_packaged) return true;
    HKEY key = nullptr;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key);
    if (result == ERROR_FILE_NOT_FOUND) {
        result = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE,
                                 nullptr, &key, nullptr);
    }
    if (result != ERROR_SUCCESS) {
        if (errorCode) {
            *errorCode = static_cast<DWORD>(result);
        }
        return false;
    }
    if (enabled) {
        std::wstring command = L"\"" + g_exePath + L"\"";
        result = RegSetValueExW(key, kRunValue, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(command.c_str()),
                                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        // Remove the value created by the previous application name.
        RegDeleteValueW(key, kLegacyRunValue);
    } else {
        result = RegDeleteValueW(key, kRunValue);
        if (result == ERROR_FILE_NOT_FOUND) {
            result = ERROR_SUCCESS;
        }
        RegDeleteValueW(key, kLegacyRunValue);
    }
    RegCloseKey(key);
    if (result != ERROR_SUCCESS && errorCode) {
        *errorCode = static_cast<DWORD>(result);
    }
    return result == ERROR_SUCCESS;
}

double NowMilliseconds() {
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return (static_cast<double>(counter.QuadPart) * 1000.0) /
           static_cast<double>(g_qpcFrequency.QuadPart);
}

void UpdateDiagnosticMax(volatile LONG* target, LONG value) {
    LONG current = *target;
    while (value > current) {
        LONG previous = InterlockedCompareExchange(target, value, current);
        if (previous == current) {
            return;
        }
        current = previous;
    }
}

// Called from the hook; interlocked counters only, no I/O on the input path.
void RecordWheelDiagnostics(DWORD delayMs, LONGLONG workUs) {
    InterlockedIncrement(&g_diagWheelCount);
    const LONG bucket = delayMs <= 1 ? 0
                      : delayMs <= 2 ? 1
                      : delayMs <= 5 ? 2
                      : delayMs <= 10 ? 3
                      : delayMs <= 20 ? 4
                                     : 5;
    InterlockedIncrement(&g_diagDelayBuckets[bucket]);
    InterlockedExchangeAdd(&g_diagDelaySumMs, static_cast<LONG>(delayMs));
    UpdateDiagnosticMax(&g_diagDelayMaxMs, static_cast<LONG>(delayMs));
    const LONG work = static_cast<LONG>(workUs);
    InterlockedExchangeAdd(&g_diagWorkSumUs, work);
    UpdateDiagnosticMax(&g_diagWorkMaxUs, work);
}

void DumpWheelDiagnostics() {
    if (!g_diagEnabled) {
        return;
    }
    const LONG count = g_diagWheelCount;
    if (count == 0) {
        return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char line[512];
    std::snprintf(
        line, sizeof(line),
        "%04u-%02u-%02u %02u:%02u:%02u count=%ld "
        "delay<=1:%ld <=2:%ld <=5:%ld <=10:%ld <=20:%ld >20:%ld "
        "avg=%.2fms max=%ldms work_avg=%.3fms work_max=%ldus\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, count,
        g_diagDelayBuckets[0], g_diagDelayBuckets[1], g_diagDelayBuckets[2],
        g_diagDelayBuckets[3], g_diagDelayBuckets[4], g_diagDelayBuckets[5],
        static_cast<double>(g_diagDelaySumMs) / count, g_diagDelayMaxMs,
        static_cast<double>(g_diagWorkSumUs) / count / 1000.0, g_diagWorkMaxUs);
    HANDLE file = CreateFileW((g_dataDir + L"\\diagnostics.log").c_str(), FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
        CloseHandle(file);
    }
}

void CancelQueuedWheel() {
    g_wheelGeneration.fetch_add(1);
}

void ResetWheelAcceleration() {
    g_vertical = {};
    g_horizontal = {};
    g_horizontalDirection = 0;
    CancelQueuedWheel();
}

// Modern native injection: SendInput reaches the input stack without the
// legacy mouse_event compatibility layer Windows 11 keeps for old binaries.
void SendMouseInput(DWORD flags, DWORD mouseData) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flags;
    input.mi.mouseData = mouseData;
    input.mi.dwExtraInfo = kInjectedTag;
    SendInput(1, &input, sizeof(input));
}

// The Windows input queue merges wheel inputs that arrive before the target
// retrieves them: notches injected back-to-back collapse into a single
// WM_MOUSEWHEEL that carries only the summed delta. Apps that treat each wheel
// message as exactly one notch - the WeChat chat list is one - therefore see an
// accelerated scroll as a single notch, which is why the old aggregated
// injection never accelerated there. Emitting one notch at a time on a short
// cadence lets the target pump every notch as its own message; 5 ms still
// allows 200 notches/s, far above what any real wheel produces.
constexpr DWORD kNotchSpacingMs = 5;
constexpr int kMaxPendingNotches = 64;

void SendWheelNotch(int direction, bool horizontal) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(static_cast<LONG>(direction * wheel::deltaPerNotch));
    input.mi.dwExtraInfo = kInjectedTag;
    SendInput(1, &input, sizeof(input));
}

void EnsureWindowForeground(HWND target) {
    if (!target || !IsWindow(target) || GetForegroundWindow() == target) {
        return;
    }
    if (IsIconic(target)) {
        ShowWindow(target, SW_RESTORE);
    }

    const DWORD currentThread = GetCurrentThreadId();
    HWND foreground = GetForegroundWindow();
    const DWORD foregroundThread =
        foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    bool attached = false;
    if (foregroundThread != 0 && foregroundThread != currentThread) {
        attached = AttachThreadInput(currentThread, foregroundThread, TRUE) != FALSE;
    }

    SetForegroundWindow(target);
    BringWindowToTop(target);

    if (attached) {
        AttachThreadInput(currentThread, foregroundThread, FALSE);
    }

    // Let the target process its activation before the navigation keys arrive.
    if (GetForegroundWindow() == target) {
        Sleep(20);
    }
}

void SendDocumentExtremeBlocking(bool top, HWND target) {
    EnsureWindowForeground(target);

    // WPS' Qt engine and LibreOffice often miss the Ctrl modifier when it is
    // packed into the same SendInput batch as the navigation key. Send each
    // key separately with its hardware scan code and a short settle delay.
    const BYTE controlScan = static_cast<BYTE>(MapVirtualKeyW(VK_LCONTROL, 0));
    const WORD navigationKey = top ? VK_HOME : VK_END;
    const BYTE navigationScan = static_cast<BYTE>(MapVirtualKeyW(navigationKey, 0));

    keybd_event(VK_LCONTROL, controlScan, 0, kInjectedTag);
    Sleep(15);
    keybd_event(static_cast<BYTE>(navigationKey), navigationScan,
                KEYEVENTF_EXTENDEDKEY, kInjectedTag);
    Sleep(15);
    keybd_event(static_cast<BYTE>(navigationKey), navigationScan,
                KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, kInjectedTag);
    Sleep(15);
    keybd_event(VK_LCONTROL, controlScan, KEYEVENTF_KEYUP, kInjectedTag);
}

void StartDocumentExtremeAsync(bool top, HWND target) {
    // This helper is called from the low-level mouse hook. Never block the hook
    // with the 45 ms focus/settle sequence; run it on a detached worker.
    std::thread([top, target]() {
        SendDocumentExtremeBlocking(top, target);
    }).detach();
}

void ReplayXButton(WORD button) {
    SendMouseInput(MOUSEEVENTF_XDOWN, button);
    SendMouseInput(MOUSEEVENTF_XUP, button);
}

bool ZoomModifierDown() {
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000);
}

std::uint64_t MonotonicMs() {
    return static_cast<std::uint64_t>(NowMilliseconds());
}

bool CanDeliverWheel(const InjectEntry& batch) {
    return batch.generation == g_wheelGeneration.load() && batch.target &&
           batch.target == GetForegroundWindow() && !(batch.protectZoom && ZoomModifierDown());
}

DWORD WINAPI InjectionThreadProc(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    // Queued wheel notches are emitted one at a time on a fixed cadence so the
    // target pumps each as its own WM_MOUSEWHEEL (see kNotchSpacingMs). Pending
    // work is capped so a sustained spin can never build an unbounded backlog.
    int pendingNotches = 0;  // signed: positive = up / right, negative = down / left
    InjectEntry batch{};
    std::uint64_t nextNotchTick = 0;

    while (!g_stopInjection.load()) {
        for (;;) {
            const size_t tail = g_injectTail.load(std::memory_order_relaxed);
            if (tail == g_injectHead.load(std::memory_order_acquire)) {
                break;
            }
            const InjectEntry entry = g_injectQueue[tail];
            g_injectTail.store((tail + 1) % kInjectQueueSize, std::memory_order_release);
            switch (entry.action) {
                case INJECT_WHEEL:
                case INJECT_HWHEEL: {
                    const int notches = static_cast<int>(entry.data);
                    if (!notches || entry.generation != g_wheelGeneration.load()) {
                        break;
                    }
                    const bool sameStream =
                        pendingNotches != 0 && batch.generation == entry.generation &&
                        batch.action == entry.action && batch.target == entry.target &&
                        (pendingNotches > 0) == (notches > 0);
                    if (!sameStream) {
                        pendingNotches = 0;
                        // Vertical input already delivered the native event. Space
                        // the first extra notch away from it as well.
                        nextNotchTick = MonotonicMs() + (entry.action == INJECT_WHEEL ? kNotchSpacingMs : 0);
                    }
                    batch = entry;
                    pendingNotches += notches;
                    if (pendingNotches > kMaxPendingNotches) {
                        pendingNotches = kMaxPendingNotches;
                    } else if (pendingNotches < -kMaxPendingNotches) {
                        pendingNotches = -kMaxPendingNotches;
                    }
                    break;
                }
                case INJECT_XBUTTON1:
                    ReplayXButton(XBUTTON1);
                    break;
                case INJECT_XBUTTON2:
                    ReplayXButton(XBUTTON2);
                    break;
            }
        }

        DWORD timeout = INFINITE;
        if (pendingNotches && !CanDeliverWheel(batch)) pendingNotches = 0;
        if (pendingNotches) {
            timeout = wheel::waitMs(MonotonicMs(), nextNotchTick);
            if (!timeout) {
                SendWheelNotch(pendingNotches > 0 ? 1 : -1, batch.action == INJECT_HWHEEL);
                pendingNotches += pendingNotches > 0 ? -1 : 1;
                nextNotchTick = MonotonicMs() + kNotchSpacingMs;
                timeout = pendingNotches ? kNotchSpacingMs : INFINITE;
            }
        }
        WaitForSingleObject(g_injectEvent, timeout);
    }
    return 0;
}

// Never call SendInput directly from the hook thread: the injected event
// re-enters the same hook chain and can stall input for the low-level hook
// timeout. Enqueue instead; the dedicated thread performs the injection.
bool QueueInjection(InjectAction action, LONG_PTR data = 0) {
    if (!g_injectThread) return false;
    const size_t head = g_injectHead.load(std::memory_order_relaxed);
    const size_t next = (head + 1) % kInjectQueueSize;
    if (next == g_injectTail.load(std::memory_order_acquire)) {
        return false;
    }
    g_injectQueue[head] = {action, data, g_wheelGeneration.load(), g_currentForegroundWindow,
                           g_config.preventZoomOverrun};
    g_injectHead.store(next, std::memory_order_release);
    SetEvent(g_injectEvent);
    return true;
}

void EnsureToastWindow();
void ShowToast(const std::wstring& text);
void UpdateTrayTooltip();

void ToggleHyperMode() {
    g_hyperMode = !g_hyperMode;
    ResetWheelAcceleration();
    ShowToast(tr(g_hyperMode ? L"已切换到极速模式" : L"已切换到普通模式"));
    UpdateTrayTooltip();
    if (g_settingsWindow) {
        InvalidateRect(g_settingsWindow, nullptr, TRUE);
    }
}

bool IsScrollDisabledFor(const std::wstring& processName) {
    return g_config.globalDisabled || IsBlacklisted(processName);
}

bool HandleWheel(const MSLLHOOKSTRUCT& info) {
    int rawDelta = static_cast<short>(HIWORD(info.mouseData));
    if (rawDelta == 0) {
        return false;
    }
    const int direction = rawDelta > 0 ? 1 : -1;

    // The foreground process comes from the WinEvent cache: no WindowFromPoint,
    // no GetWindowThreadProcessId and no process query on the wheel path.
    if (IsScrollDisabledFor(g_currentForegroundProc)) {
        ResetWheelAcceleration();
        return false;  // native wheel is passed through untouched
    }

    // Forward button held alone: wheel jumps to the top or bottom.
    if (g_x2Down && !g_x1Down) {
        g_x2UsedAsModifier = true;
        DWORD now = GetTickCount();
        if (static_cast<DWORD>(now - g_lastHomeEndTick) >= kHomeEndCooldownMs) {
            g_lastHomeEndTick = now;
            // Uses the cached top-level foreground window instead of a
            // WindowFromPoint lookup inside the hook callback.
            StartDocumentExtremeAsync(direction > 0, g_currentForegroundWindow);
            ShowToast(tr(direction > 0 ? L"已直达顶部" : L"已直达底部"));
        }
        ResetWheelAcceleration();
        return true;
    }

    if (g_config.preventZoomOverrun && ZoomModifierDown()) {
        if (g_x1Down) g_x1UsedAsModifier = true;
        ResetWheelAcceleration();
        return false;
    }

    // Back button held alone: wheel becomes horizontal scrolling.
    if (g_x1Down && !g_x2Down) {
        g_x1UsedAsModifier = true;
        if (direction != g_horizontalDirection) {
            ResetWheelAcceleration();
            g_horizontalDirection = direction;
        }
        const int notches = g_horizontal.take(-rawDelta * g_config.horizontalMultiplier);
        return !notches || QueueInjection(INJECT_HWHEEL, notches);
    }

    // Both buttons held: this is the mode-switch chord; do not scroll.
    if (g_x1Down && g_x2Down) {
        return true;
    }

    // Normal mode is a strict native 1:1 wheel: never intercept or accelerate.
    if (!g_hyperMode) {
        ResetWheelAcceleration();
        return false;
    }

    const auto result = g_vertical.advance(rawDelta, NowMilliseconds(), g_config.fastThreshold,
                                           g_config.minFastTicks, g_config.maxMultiplier,
                                           g_config.curvePower);
    if (result.newStream) CancelQueuedWheel();
    if (result.notches) QueueInjection(INJECT_WHEEL, result.notches);
    return false;
}

bool HandleXButtonDown(bool forwardButton) {
    if (!(forwardButton ? g_x2Down : g_x1Down)) ResetWheelAcceleration();
    if (forwardButton) {
        if (!g_x2Down) {
            g_x2UsedAsModifier = false;
        }
        g_x2Down = true;
    } else {
        if (!g_x1Down) {
            g_x1UsedAsModifier = false;
        }
        g_x1Down = true;
    }

    if (g_x1Down && g_x2Down && !g_comboLatched) {
        g_comboLatched = true;
        g_x1UsedAsModifier = true;
        g_x2UsedAsModifier = true;
        ToggleHyperMode();
    }
    return true;
}

bool HandleXButtonUp(bool forwardButton) {
    bool wasDown = forwardButton ? g_x2Down : g_x1Down;
    if (!wasDown) {
        return false;
    }

    bool used = forwardButton ? g_x2UsedAsModifier : g_x1UsedAsModifier;
    if (forwardButton) {
        g_x2Down = false;
    } else {
        g_x1Down = false;
        g_horizontal = {};
        g_horizontalDirection = 0;
    }

    if (!used) {
        const auto action = forwardButton ? INJECT_XBUTTON2 : INJECT_XBUTTON1;
        if (!QueueInjection(action)) PostMessageW(g_mainWindow, kInjectMessage, action, 0);
    }

    if (!g_x1Down && !g_x2Down) {
        g_comboLatched = false;
        g_x1UsedAsModifier = false;
        g_x2UsedAsModifier = false;
    }
    return true;
}

LRESULT CALLBACK MouseHookProc(int code, WPARAM message, LPARAM lParam) {
    // Ultra-fast reject: only wheel and side-button messages need any work.
    // Everything else (including injected traffic below) goes straight back.
    if (code < 0 || (message != WM_MOUSEWHEEL && message != WM_XBUTTONDOWN &&
                     message != WM_XBUTTONUP)) {
        return CallNextHookEx(g_mouseHook, code, message, lParam);
    }
    const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
    if (!info || info->dwExtraInfo == kInjectedTag) {
        return CallNextHookEx(g_mouseHook, code, message, lParam);
    }

    if (message == WM_MOUSEWHEEL) {
        LARGE_INTEGER start{};
        DWORD delayMs = 0;
        if (g_diagEnabled) {
            QueryPerformanceCounter(&start);
            delayMs = GetTickCount() - info->time;
        }
        const bool consumed = HandleWheel(*info);
        if (g_diagEnabled) {
            LARGE_INTEGER end{};
            QueryPerformanceCounter(&end);
            const LONGLONG ticks = end.QuadPart - start.QuadPart;
            const LONGLONG workUs = g_qpcFrequency.QuadPart > 0
                                        ? ticks * 1000000 / g_qpcFrequency.QuadPart
                                        : 0;
            RecordWheelDiagnostics(delayMs, workUs);
        }
        if (consumed) {
            return 1;
        }
    } else if (message == WM_XBUTTONDOWN) {
        WORD button = HIWORD(info->mouseData);
        if (button == XBUTTON1 || button == XBUTTON2) {
            HandleXButtonDown(button == XBUTTON2);
            return 1;
        }
    } else if (message == WM_XBUTTONUP) {
        WORD button = HIWORD(info->mouseData);
        if (button == XBUTTON1 || button == XBUTTON2) {
            if (HandleXButtonUp(button == XBUTTON2)) {
                return 1;
            }
        }
    }
    return CallNextHookEx(g_mouseHook, code, message, lParam);
}

HICON CreateAppIcon() {
    constexpr int size = 64;
    BITMAPV5HEADER bitmapInfo{};
    bitmapInfo.bV5Size = sizeof(bitmapInfo);
    bitmapInfo.bV5Width = size;
    bitmapInfo.bV5Height = -size;
    bitmapInfo.bV5Planes = 1;
    bitmapInfo.bV5BitCount = 32;
    bitmapInfo.bV5Compression = BI_BITFIELDS;
    bitmapInfo.bV5RedMask = 0x00FF0000;
    bitmapInfo.bV5GreenMask = 0x0000FF00;
    bitmapInfo.bV5BlueMask = 0x000000FF;
    bitmapInfo.bV5AlphaMask = 0xFF000000;

    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP color = CreateDIBSection(memory, reinterpret_cast<BITMAPINFO*>(&bitmapInfo),
                                     DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color || !bits) {
        if (color) {
            DeleteObject(color);
        }
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return nullptr;
    }
    auto* pixels = static_cast<uint32_t*>(bits);

    auto roundedRectDistance = [](double px, double py, double left, double top,
                                  double right, double bottom, double radius) {
        const double halfWidth = (right - left) * 0.5;
        const double halfHeight = (bottom - top) * 0.5;
        const double qx = std::abs(px - (left + halfWidth)) - (halfWidth - radius);
        const double qy = std::abs(py - (top + halfHeight)) - (halfHeight - radius);
        const double outside = std::sqrt(std::max(qx, 0.0) * std::max(qx, 0.0) +
                                         std::max(qy, 0.0) * std::max(qy, 0.0));
        return outside + std::min(std::max(qx, qy), 0.0) - radius;
    };
    auto capsuleDistance = [](double px, double py, double centerX, double top,
                              double bottom, double radius) {
        const double qx = std::abs(px - centerX);
        const double qy = std::abs(py - (top + bottom) * 0.5) - (bottom - top) * 0.5;
        const double outside = std::sqrt(std::max(qx, 0.0) * std::max(qx, 0.0) +
                                         std::max(qy, 0.0) * std::max(qy, 0.0));
        return outside + std::min(std::max(qx, qy), 0.0) - radius;
    };

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double px = x + 0.5;
            const double py = y + 0.5;
            const double tileDistance =
                roundedRectDistance(px, py, 4.0, 4.0, 60.0, 60.0, 14.0);
            const double tileCoverage = Clamp(0.5 - tileDistance, 0.0, 1.0);
            if (tileCoverage <= 0.0) {
                pixels[y * size + x] = 0;
                continue;
            }

            // Modern blue rounded tile with a soft top-to-bottom gradient.
            const double gradient = Clamp((py - 4.0) / 56.0, 0.0, 1.0);
            double r = 58.0 + (28.0 - 58.0) * gradient;
            double g = 132.0 + (76.0 - 132.0) * gradient;
            double b = 255.0 + (214.0 - 255.0) * gradient;

            if (tileDistance > -1.3 && tileDistance < 0.7) {
                r = std::min(255.0, r + 28.0);
                g = std::min(255.0, g + 22.0);
                b = std::min(255.0, b + 12.0);
            }

            // White scroll-wheel capsule.
            const double wheelDistance = capsuleDistance(px, py, 32.0, 17.0, 47.0, 5.4);
            const double wheelCoverage = Clamp(0.5 - wheelDistance, 0.0, 1.0);
            if (wheelCoverage > 0.0) {
                r = r * (1.0 - wheelCoverage) + 250.0 * wheelCoverage;
                g = g * (1.0 - wheelCoverage) + 252.0 * wheelCoverage;
                b = b * (1.0 - wheelCoverage) + 255.0 * wheelCoverage;
            }

            // Three recessed grip bands on the wheel.
            if (std::abs(px - 32.0) < 3.9) {
                for (double bandY : {24.0, 32.0, 40.0}) {
                    const double bandCoverage =
                        Clamp(1.35 - std::abs(py - bandY), 0.0, 1.0) * wheelCoverage;
                    if (bandCoverage > 0.0) {
                        r = r * (1.0 - bandCoverage) + 28.0 * bandCoverage;
                        g = g * (1.0 - bandCoverage) + 78.0 * bandCoverage;
                        b = b * (1.0 - bandCoverage) + 198.0 * bandCoverage;
                    }
                }
            }

            const auto alpha = static_cast<uint32_t>(std::lround(tileCoverage * 255.0));
            pixels[y * size + x] = (alpha << 24) |
                                   (static_cast<uint32_t>(std::lround(r)) << 16) |
                                   (static_cast<uint32_t>(std::lround(g)) << 8) |
                                   static_cast<uint32_t>(std::lround(b));
        }
    }

    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO iconInfo{};
    iconInfo.fIcon = TRUE;
    iconInfo.hbmMask = mask;
    iconInfo.hbmColor = color;
    HICON icon = CreateIconIndirect(&iconInfo);
    if (mask) {
        DeleteObject(mask);
    }
    DeleteObject(color);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return icon;
}

// Prefer the multi-resolution icon embedded by speed-roll.rc so Explorer,
// the taskbar, the tray and the title bar all render a crisp native size.
HICON LoadAppIcon(int width, int height) {
    HICON icon = static_cast<HICON>(LoadImageW(
        g_instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, width, height, 0));
    if (icon) {
        return icon;
    }
    return CreateAppIcon();
}

// Windows 11 may demote a windowless tray process to an efficiency core and
// apply EcoQoS execution-speed throttling. Raise the scheduling class and
// explicitly opt out of power throttling so hook callbacks stay prompt.
void ConfigureProcessScheduling() {
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);

    struct PowerThrottlingState {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    using SetProcessInformationFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    // PROCESS_INFORMATION_CLASS::ProcessPowerThrottling, version 1 and
    // PROCESS_POWER_THROTTLING_EXECUTION_SPEED. Resolved dynamically so the
    // binary still loads on systems that predate the API.
    constexpr int kProcessPowerThrottling = 4;
    constexpr ULONG kPowerThrottlingVersion = 1;
    constexpr ULONG kExecutionSpeed = 0x1;

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    if (kernel32) {
        FARPROC address = GetProcAddress(kernel32, "SetProcessInformation");
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
        auto setProcessInformation =
            reinterpret_cast<SetProcessInformationFn>(address);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
        if (setProcessInformation) {
            // StateMask 0 disables the execution-speed throttle.
            PowerThrottlingState state{kPowerThrottlingVersion, kExecutionSpeed, 0};
            setProcessInformation(GetCurrentProcess(), kProcessPowerThrottling, &state,
                                  sizeof(state));
        }
    }

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
}

void CreateFonts(int requestedDpi = 0) {
    HDC screen = GetDC(nullptr);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(nullptr, screen);
    if (g_dpi <= 0) {
        g_dpi = 96;
    }
    RECT work{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        const int fit = std::min((work.right - work.left - 20) * 96 / kSettingsWidth,
                                 (work.bottom - work.top - 60) * 96 / kSettingsHeight);
        if (fit > 0) g_dpi = std::min(g_dpi, fit);
    }
    if (requestedDpi > 0) g_dpi = requestedDpi;

    const wchar_t* family = L"Microsoft YaHei UI";
    g_uiFont = CreateFontW(-MulDiv(10, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    g_titleFont = CreateFontW(-MulDiv(18, g_dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
                              FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, family);
    g_metricFont = CreateFontW(-MulDiv(16, g_dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
                               FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, family);
    g_tinyFont = CreateFontW(-MulDiv(8, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                             FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, family);
    g_subtitleFont = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                                 FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_DONTCARE, family);
    g_headerFont = CreateFontW(-MulDiv(14, g_dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
                               FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, family);
    g_hintFont = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    g_toastFont = CreateFontW(-MulDiv(11, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    g_cardBrush = CreateSolidBrush(RGB(255, 255, 255));
    g_editBrush = CreateSolidBrush(RGB(255, 255, 255));
}

void DeleteFonts() {
    if (g_uiFont) {
        DeleteObject(g_uiFont);
        g_uiFont = nullptr;
    }
    if (g_titleFont) {
        DeleteObject(g_titleFont);
        g_titleFont = nullptr;
    }
    if (g_metricFont) {
        DeleteObject(g_metricFont);
        g_metricFont = nullptr;
    }
    if (g_tinyFont) {
        DeleteObject(g_tinyFont);
        g_tinyFont = nullptr;
    }
    if (g_subtitleFont) {
        DeleteObject(g_subtitleFont);
        g_subtitleFont = nullptr;
    }
    if (g_headerFont) {
        DeleteObject(g_headerFont);
        g_headerFont = nullptr;
    }
    if (g_hintFont) {
        DeleteObject(g_hintFont);
        g_hintFont = nullptr;
    }
    if (g_toastFont) {
        DeleteObject(g_toastFont);
        g_toastFont = nullptr;
    }
    if (g_cardBrush) {
        DeleteObject(g_cardBrush);
        g_cardBrush = nullptr;
    }
    if (g_editBrush) {
        DeleteObject(g_editBrush);
        g_editBrush = nullptr;
    }
}

LRESULT CALLBACK ToastWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wParam == kToastTimerId) {
                KillTimer(window, kToastTimerId);
                ShowWindow(window, SW_HIDE);
            }
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT client{};
            GetClientRect(window, &client);
            HBRUSH background = CreateSolidBrush(RGB(15, 23, 42));
            FillRect(dc, &client, background);
            DeleteObject(background);
            RECT accent{0, 0, Scale(3), client.bottom};
            HBRUSH accentBrush = CreateSolidBrush(RGB(29, 78, 216));
            FillRect(dc, &accent, accentBrush);
            DeleteObject(accentBrush);

            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(248, 250, 252));
            HGDIOBJ oldFont = SelectObject(dc, g_toastFont ? g_toastFont : GetStockObject(DEFAULT_GUI_FONT));
            RECT textRect = client;
            textRect.left += Scale(14);
            textRect.right -= Scale(14);
            DrawTextW(dc, g_toastText.c_str(), -1, &textRect,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, oldFont);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        default:
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void EnsureToastWindow() {
    if (g_toastWindow) {
        return;
    }
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                          WS_EX_TRANSPARENT | WS_EX_LAYERED;
    g_toastWindow = CreateWindowExW(exStyle, kToastClass, L"", WS_POPUP, 0, 0, 0, 0,
                                    nullptr, nullptr, g_instance, nullptr);
    if (g_toastWindow) {
        SetLayeredWindowAttributes(g_toastWindow, 0, 230, LWA_ALPHA);
    }
}

void ShowToast(const std::wstring& text) {
    EnsureToastWindow();
    if (!g_toastWindow) {
        return;
    }
    g_toastText = text;

    HDC dc = GetDC(g_toastWindow);
    HGDIOBJ oldFont = SelectObject(dc, g_toastFont ? g_toastFont : GetStockObject(DEFAULT_GUI_FONT));
    SIZE textSize{};
    GetTextExtentPoint32W(dc, g_toastText.c_str(), static_cast<int>(g_toastText.size()), &textSize);
    SelectObject(dc, oldFont);
    ReleaseDC(g_toastWindow, dc);

    const int width = std::max(Scale(120), static_cast<int>(textSize.cx) + Scale(30));
    const int height = std::max(Scale(40), static_cast<int>(textSize.cy) + Scale(18));

    POINT cursor{};
    GetCursorPos(&cursor);
    int x = cursor.x + Scale(18);
    int y = cursor.y + Scale(18);

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    if (monitor && GetMonitorInfoW(monitor, &monitorInfo)) {
        if (x + width > monitorInfo.rcWork.right) {
            x = monitorInfo.rcWork.right - width;
        }
        if (y + height > monitorInfo.rcWork.bottom) {
            y = monitorInfo.rcWork.bottom - height;
        }
        if (x < monitorInfo.rcWork.left) {
            x = monitorInfo.rcWork.left;
        }
        if (y < monitorInfo.rcWork.top) {
            y = monitorInfo.rcWork.top;
        }
    }

    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, Scale(10), Scale(10));
    SetWindowRgn(g_toastWindow, region, TRUE);
    SetWindowPos(g_toastWindow, HWND_TOPMOST, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_toastWindow, nullptr, TRUE);
    UpdateWindow(g_toastWindow);
    SetTimer(g_toastWindow, kToastTimerId, kToastLifetimeMs, nullptr);
}

void UpdateTrayTooltip() {
    if (g_settingsWindow) {
        if (HWND mode=GetDlgItem(g_settingsWindow,IDC_MODE)) {
            EnableWindow(mode,!g_config.globalDisabled);
            InvalidateRect(mode,nullptr,FALSE);
        }
    }
    std::wstring tip = L"speed roll | ";
    if (g_config.globalDisabled) {
        tip += tr(L"已全局禁用");
    } else {
        tip += tr(g_hyperMode ? L"极速模式" : L"普通模式");
        if (!g_config.disabledProcesses.empty()) {
            tip += tr(L" | 黑名单 ");
            tip += std::to_wstring(g_config.disabledProcesses.size());
        }
    }
    lstrcpynW(g_trayData.szTip, tip.c_str(), _countof(g_trayData.szTip));
    if (g_mainWindow) {
        g_trayData.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &g_trayData);
    }
}

void AddTrayIcon() {
    if (!g_mainWindow) {
        return;
    }
    g_trayData.cbSize = sizeof(g_trayData);
    g_trayData.hWnd = g_mainWindow;
    g_trayData.uID = 1;
    g_trayData.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_trayData.uCallbackMessage = kTrayMessage;
    g_trayData.hIcon = g_appIconSmall ? g_appIconSmall : g_appIcon;
    lstrcpynW(g_trayData.szTip, L"speed roll", _countof(g_trayData.szTip));
    Shell_NotifyIconW(NIM_ADD, &g_trayData);
    UpdateTrayTooltip();
}

void RemoveTrayIcon() {
    if (g_trayData.hWnd) {
        g_trayData.uFlags = 0;
        Shell_NotifyIconW(NIM_DELETE, &g_trayData);
        g_trayData.hWnd = nullptr;
    }
}

void CreateSettingsWindow();
void RefreshSettingsControls();
void PopSettingsTooltip();

void ShowSettingsWindow() {
    if (!g_settingsWindow) {
        CreateSettingsWindow();
    }
    if (!g_settingsWindow) {
        return;
    }
    g_focusedEditId = 0;
    if (!IsWindowVisible(g_settingsWindow)) RefreshSettingsControls();
    SelectSettingsPage(g_settingsPage);
    ShowWindow(g_settingsWindow, SW_SHOWNORMAL);
    InvalidateRect(g_settingsWindow, nullptr, TRUE);
    SetForegroundWindow(g_settingsWindow);
}

void RestoreDefaultSettingsControls() {
    if (!g_settingsWindow) {
        return;
    }
    SetControlText(g_settingsWindow, IDC_EDIT_FAST, FormatDouble(kDefaultFastThreshold));
    SetControlText(g_settingsWindow, IDC_EDIT_MIN_TICKS,
                   std::to_wstring(kDefaultMinFastTicks));
    SetControlText(g_settingsWindow, IDC_EDIT_MAX, FormatDouble(kDefaultMaxMultiplier));
    SetControlText(g_settingsWindow, IDC_EDIT_CURVE, FormatDouble(kDefaultCurvePower));
    SetControlText(g_settingsWindow, IDC_EDIT_HORIZONTAL,
                   FormatDouble(kDefaultHorizontalMultiplier));
    CheckDlgButton(g_settingsWindow, IDC_CHK_ZOOM, BST_CHECKED);
    // Auto-start is a system registration, not an app tuning parameter. Keep
    // its current state when restoring the parameter defaults.
    SetControlText(g_settingsWindow, IDC_EDIT_BLACKLIST, L"");
    SetFocus(GetDlgItem(g_settingsWindow, IDC_BTN_SAVE));
}

void SaveSettingsFromUI() {
    double fast = 0.0, maximum = 0.0, curve = 0.0, horizontal = 0.0;
    int minTicks = 0;
    struct Field {
        int id;
        double* destination;
        double minimum;
        double maximum;
        const wchar_t* name;
    };
    Field fields[] = {
        {IDC_EDIT_FAST, &fast, 1.0, 5000.0, L"FastThreshold"},
        {IDC_EDIT_MAX, &maximum, 1.0, 100.0, L"MaxMultiplier"},
        {IDC_EDIT_CURVE, &curve, 0.1, 10.0, L"CurvePower"},
        {IDC_EDIT_HORIZONTAL, &horizontal, 0.1, 20.0, L"HorizontalMultiplier"},
    };

    for (const auto& field : fields) {
        if (!ParseDouble(GetControlText(g_settingsWindow, field.id), *field.destination) ||
            *field.destination < field.minimum || *field.destination > field.maximum) {
            wchar_t message[256]{};
            std::swprintf(message, _countof(message),
                          tr(L"%ls 必须是 %.1f 到 %.1f 之间的数字。"), field.name,
                          field.minimum, field.maximum);
            MessageBoxW(g_settingsWindow, message, tr(L"参数错误"), MB_OK | MB_ICONWARNING);
            SelectSettingsPage(0);
            SetFocus(GetDlgItem(g_settingsWindow, field.id));
            return;
        }
    }

    if (!ParseInt(GetControlText(g_settingsWindow, IDC_EDIT_MIN_TICKS), minTicks) ||
        minTicks < 1 || minTicks > 24) {
        MessageBoxW(g_settingsWindow,
                    tr(L"MinFastTicks 必须是 1 到 24 之间的整数。"),
                    tr(L"参数错误"), MB_OK | MB_ICONWARNING);
        SelectSettingsPage(0);
        SetFocus(GetDlgItem(g_settingsWindow, IDC_EDIT_MIN_TICKS));
        return;
    }

    g_config.fastThreshold = fast;
    g_config.minFastTicks = minTicks;
    g_config.maxMultiplier = maximum;
    g_config.curvePower = curve;
    g_config.horizontalMultiplier = horizontal;
    g_config.preventZoomOverrun =
        SendDlgItemMessageW(g_settingsWindow, IDC_CHK_ZOOM, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_config.disabledProcesses =
        ParseBlacklist(GetControlText(g_settingsWindow, IDC_EDIT_BLACKLIST));

    const bool autoStartWanted =
        SendDlgItemMessageW(g_settingsWindow, IDC_CHK_AUTOSTART, BM_GETCHECK, 0, 0) == BST_CHECKED;

    if (!SaveConfig()) {
        MessageBoxW(g_settingsWindow,
                    tr(L"无法写入配置目录中的 config.ini。"),
                    tr(L"保存失败"), MB_OK | MB_ICONERROR);
        return;
    }

    DWORD autoStartError = 0;
    const bool autoStartOk = SetAutoStart(autoStartWanted, &autoStartError);
    g_autoStart = autoStartWanted;

    ResetWheelAcceleration();
    UpdateTrayTooltip();
    PopSettingsTooltip();
    ShowWindow(g_settingsWindow, SW_HIDE);

    if (autoStartOk) {
        ShowToast(tr(L"配置已保存并生效"));
    } else {
        wchar_t warning[128]{};
        std::swprintf(warning, _countof(warning),
                      tr(L"配置已保存，但开机自启设置失败 (%lu)"), autoStartError);
        ShowToast(warning);
    }
}

void RefreshSettingsControls() {
    if (!g_settingsWindow) {
        return;
    }
    SetControlText(g_settingsWindow, IDC_EDIT_FAST, FormatDouble(g_config.fastThreshold));
    SetControlText(g_settingsWindow, IDC_EDIT_MIN_TICKS,
                   std::to_wstring(g_config.minFastTicks));
    SetControlText(g_settingsWindow, IDC_EDIT_MAX, FormatDouble(g_config.maxMultiplier));
    SetControlText(g_settingsWindow, IDC_EDIT_CURVE, FormatDouble(g_config.curvePower));
    SetControlText(g_settingsWindow, IDC_EDIT_HORIZONTAL,
                   FormatDouble(g_config.horizontalMultiplier));
    CheckDlgButton(g_settingsWindow, IDC_CHK_ZOOM,
                   g_config.preventZoomOverrun ? BST_CHECKED : BST_UNCHECKED);
    g_autoStart = QueryAutoStart();
    CheckDlgButton(g_settingsWindow, IDC_CHK_AUTOSTART, g_autoStart ? BST_CHECKED : BST_UNCHECKED);
    SetControlText(g_settingsWindow, IDC_EDIT_BLACKLIST, BlacklistForEditor());
}


void PopSettingsTooltip() {
    if (g_tooltipWindow) {
        SendMessageW(g_tooltipWindow, TTM_POP, 0, 0);
    }
}

bool CreateSettingsTooltip(HWND parent) {
    g_tooltipWindow = CreateWindowExW(
        WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, parent, nullptr, g_instance, nullptr);
    if (!g_tooltipWindow) {
        return false;
    }
    SendMessageW(g_tooltipWindow, TTM_SETMAXTIPWIDTH, 0, Scale(460));
    SendMessageW(g_tooltipWindow, TTM_SETDELAYTIME, TTDT_INITIAL, 400);
    SendMessageW(g_tooltipWindow, TTM_SETTIPBKCOLOR, static_cast<WPARAM>(RGB(15, 23, 42)), 0);
    SendMessageW(g_tooltipWindow, TTM_SETTIPTEXTCOLOR,
                 static_cast<WPARAM>(RGB(248, 250, 252)), 0);
    SendMessageW(g_tooltipWindow, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
    SendMessageW(g_tooltipWindow, TTM_ACTIVATE, TRUE, 0);
    return true;
}

void AddTooltip(HWND parent, HWND control, const wchar_t* text) {
    if (!g_tooltipWindow || !control || !text) {
        return;
    }
    TOOLINFOW toolInfo{};
    // Use the v2 size (through lParam) for compatibility with the v5
    // comctl32 tooltip control; v3 appends the reserved pointer.
    toolInfo.cbSize = TTTOOLINFOW_V2_SIZE;
    toolInfo.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    toolInfo.hwnd = parent;
    toolInfo.uId = reinterpret_cast<UINT_PTR>(control);
    toolInfo.lpszText = const_cast<LPWSTR>(tr(text));
    SendMessageW(g_tooltipWindow, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&toolInfo));
    g_captions.push_back({control,text,true});

}

LRESULT CALLBACK BlacklistTabSubclass(HWND window, UINT message, WPARAM wParam,
                                      LPARAM lParam, UINT_PTR subclassId, DWORD_PTR) {
    if (message == WM_GETDLGCODE) {
        // A multiline edit normally consumes Tab. Let the dialog manager move
        // focus instead so keyboard users can reach Save/Reset/Close.
        return DefSubclassProc(window, message, wParam, lParam) & ~DLGC_WANTTAB;
    }
    if (message == WM_CHAR && wParam == VK_TAB) {
        const BOOL shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        HWND next = GetNextDlgTabItem(GetParent(window), window, shift);
        if (next) {
            SetFocus(next);
        }
        return 0;
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, BlacklistTabSubclass, subclassId);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK FlatButtonSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                    UINT_PTR subclassId, DWORD_PTR) {
    const bool hot = GetWindowLongPtrW(window, GWLP_USERDATA) != 0;
    switch (message) {
        case WM_MOUSEMOVE:
            if (!hot) {
                SetWindowLongPtrW(window, GWLP_USERDATA, 1);
                InvalidateRect(window, nullptr, TRUE);
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
                TrackMouseEvent(&track);
            }
            break;
        case WM_MOUSELEAVE:
            if (hot) {
                SetWindowLongPtrW(window, GWLP_USERDATA, 0);
                InvalidateRect(window, nullptr, TRUE);
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(window, nullptr, TRUE);
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(window, FlatButtonSubclass, subclassId);
            break;
        default:
            break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

#include "settings_ui.inc"

LRESULT CALLBACK SettingsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_PRINTCLIENT: {
            RECT r{}; GetClientRect(window,&r);
            PaintSettingsBackground(reinterpret_cast<HDC>(wParam),r);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT client{};
            GetClientRect(window, &client);
            HDC memory = CreateCompatibleDC(dc);
            HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
            HGDIOBJ oldBitmap = SelectObject(memory, bitmap);
            PaintSettingsBackground(memory, client);
            BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
            SelectObject(memory, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(memory);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HWND control = reinterpret_cast<HWND>(lParam);
            const int id = GetDlgCtrlID(control);
            SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
            SetTextColor(reinterpret_cast<HDC>(wParam),
                         id >= 3000 && id < 3100 ? RGB(100, 116, 139)
                                                 : RGB(51, 65, 85));
            return reinterpret_cast<LRESULT>(g_cardBrush);
        }
        case WM_CTLCOLORBTN:
            SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
            SetTextColor(reinterpret_cast<HDC>(wParam), RGB(51, 65, 85));
            return reinterpret_cast<LRESULT>(g_cardBrush);
        case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(wParam), RGB(15, 23, 42));
            SetBkColor(reinterpret_cast<HDC>(wParam), RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(g_editBrush);
        case WM_DRAWITEM:
            DrawOwnerButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
            return TRUE;
        case WM_CLOSE:
            g_focusedEditId = 0;
            PopSettingsTooltip();
            ShowWindow(window, SW_HIDE);
            return 0;
        case WM_COMMAND:
            if (HIWORD(wParam) == BN_CLICKED && SettingsButton(LOWORD(wParam))) return 0;
            if (HIWORD(wParam) == EN_CHANGE || HIWORD(wParam) == BN_CLICKED) {
                InvalidateRect(window, nullptr, FALSE);
                for (int id = IDC_PROFILE_SOFT; id <= IDC_PROFILE_FAST; ++id)
                    if (HWND profile = GetDlgItem(window,id)) InvalidateRect(profile,nullptr,FALSE);
            }
            if (HIWORD(wParam) == EN_SETFOCUS) {
                g_focusedEditId = LOWORD(wParam);
                InvalidateRect(window, nullptr, TRUE);
            } else if (HIWORD(wParam) == EN_KILLFOCUS) {
                if (g_focusedEditId == LOWORD(wParam)) {
                    g_focusedEditId = 0;
                    InvalidateRect(window, nullptr, TRUE);
                }
            }
            switch (LOWORD(wParam)) {
                case IDC_BTN_SAVE:
                    if (HIWORD(wParam) == BN_CLICKED) {
                        SaveSettingsFromUI();
                        return 0;
                    }
                    break;
                case IDC_BTN_RESET:
                    if (HIWORD(wParam) == BN_CLICKED) {
                        RestoreDefaultSettingsControls();
                        return 0;
                    }
                    break;
                case IDC_BTN_CLOSE:
                    if (HIWORD(wParam) == BN_CLICKED) {
                        g_focusedEditId = 0;
                        PopSettingsTooltip();
                        ShowWindow(window, SW_HIDE);
                        return 0;
                    }
                    break;
                case IDCANCEL:
                    g_focusedEditId = 0;
                    ShowWindow(window, SW_HIDE);
                    return 0;
                default:
                    break;
            }
            break;
        case WM_DESTROY:
            g_captions.clear();
            if (g_tooltipWindow) {
                DestroyWindow(g_tooltipWindow);
                g_tooltipWindow = nullptr;
            }
            g_settingsWindow = nullptr;
            return 0;
        default:
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void ToggleCurrentProcessBlacklist() {
    if (g_lastActiveProcess.empty()) {
        return;
    }
    const std::wstring name = g_lastActiveProcess;
    auto it = std::find(g_config.disabledProcesses.begin(), g_config.disabledProcesses.end(), name);
    if (it == g_config.disabledProcesses.end()) {
        g_config.disabledProcesses.push_back(name);
        SaveConfig();
        ShowToast(ui::english ? L"Acceleration disabled for " + name : L"已在 " + name + L" 中禁用加速");
    } else {
        g_config.disabledProcesses.erase(it);
        SaveConfig();
        ShowToast(ui::english ? L"Acceleration restored for " + name : L"已恢复 " + name + L" 的滚轮加速");
    }
    ResetWheelAcceleration();
    UpdateTrayTooltip();
}

void ShowTrayMenu() {
    UpdateLastActiveProcess();

    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    AppendMenuW(menu, MF_STRING, IDM_OPEN_SETTINGS, tr(L"打开参数设置"));
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_MODE, tr(L"切换模式 (普通 / 极速)"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_config.globalDisabled ? MF_CHECKED : MF_UNCHECKED),
                IDM_GLOBAL_DISABLE, tr(L"禁用所有程序"));

    if (!g_lastActiveProcess.empty()) {
        std::wstring label = ui::english ? L"Disable for " + g_lastActiveProcess : L"在 " + g_lastActiveProcess + L" 中禁用加速";
        UINT flags = MF_STRING;
        if (IsBlacklisted(g_lastActiveProcess)) {
            flags |= MF_CHECKED;
        }
        AppendMenuW(menu, flags, IDM_DISABLE_CURRENT_APP, label.c_str());
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, tr(L"退出程序"));
    SetMenuDefaultItem(menu, IDM_OPEN_SETTINGS, FALSE);

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(g_mainWindow);
    UINT command = TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_TOPALIGN |
                                             TPM_LEFTALIGN,
                                    cursor.x, cursor.y, g_mainWindow, nullptr);
    DestroyMenu(menu);
    PostMessageW(g_mainWindow, WM_NULL, 0, 0);

    switch (command) {
        case IDM_OPEN_SETTINGS:
            ShowSettingsWindow();
            break;
        case IDM_TOGGLE_MODE:
            ToggleHyperMode();
            break;
        case IDM_GLOBAL_DISABLE:
            g_config.globalDisabled = !g_config.globalDisabled;
            SaveConfig();
            ResetWheelAcceleration();
            ShowToast(ui::english ? (g_config.globalDisabled ? L"Scrolling disabled for all apps" : L"Scrolling enabled for all apps")
                                  : (g_config.globalDisabled ? L"已禁用所有程序的滚轮加速" : L"已恢复所有程序的滚轮加速"));
            UpdateTrayTooltip();
            break;
        case IDM_DISABLE_CURRENT_APP:
            ToggleCurrentProcessBlacklist();
            break;
        case IDM_EXIT:
            DestroyWindow(g_mainWindow);
            break;
        default:
            break;
    }
}

void CleanupAndQuit() {
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    if (g_injectThread) {
        g_stopInjection.store(true);
        SetEvent(g_injectEvent);
        WaitForSingleObject(g_injectThread, INFINITE);
        CloseHandle(g_injectThread);
        CloseHandle(g_injectEvent);
        g_injectThread = nullptr;
        g_injectEvent = nullptr;
    }
    RemoveTrayIcon();
    if (g_settingsWindow) {
        DestroyWindow(g_settingsWindow);
        g_settingsWindow = nullptr;
    }
    if (g_tooltipWindow) {
        DestroyWindow(g_tooltipWindow);
        g_tooltipWindow = nullptr;
    }
    if (g_toastWindow) {
        DestroyWindow(g_toastWindow);
        g_toastWindow = nullptr;
    }
    PostQuitMessage(0);
}

LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == g_taskbarCreatedMessage && g_taskbarCreatedMessage != 0) {
        AddTrayIcon();
        return 0;
    }

    switch (message) {
        case kTrayMessage: {
            const UINT event = LOWORD(lParam);
            if (event == WM_RBUTTONUP || event == WM_CONTEXTMENU) {
                ShowTrayMenu();
            } else if (event == WM_LBUTTONDBLCLK) {
                ShowSettingsWindow();
            }
            return 0;
        }
        case kInjectMessage:
            switch (static_cast<InjectAction>(wParam)) {
                case INJECT_XBUTTON1:
                    ReplayXButton(XBUTTON1);
                    break;
                case INJECT_XBUTTON2:
                    ReplayXButton(XBUTTON2);
                    break;
                default:
                    break;
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            g_mainWindow = nullptr;
            CleanupAndQuit();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterWindowClasses() {
    WNDCLASSEXW mainClass{};
    mainClass.cbSize = sizeof(mainClass);
    mainClass.lpfnWndProc = MainWindowProc;
    mainClass.hInstance = g_instance;
    mainClass.hIcon = g_appIcon;
    mainClass.hIconSm = g_appIconSmall;
    mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    mainClass.lpszClassName = kMainClass;
    if (!RegisterClassExW(&mainClass)) {
        return false;
    }

    WNDCLASSEXW settingsClass{};
    settingsClass.cbSize = sizeof(settingsClass);
    settingsClass.lpfnWndProc = SettingsWindowProc;
    settingsClass.hInstance = g_instance;
    settingsClass.hIcon = g_appIcon;
    settingsClass.hIconSm = g_appIconSmall;
    settingsClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    settingsClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    settingsClass.lpszClassName = kSettingsClass;
    if (!RegisterClassExW(&settingsClass)) {
        return false;
    }

    WNDCLASSEXW toastClass{};
    toastClass.cbSize = sizeof(toastClass);
    toastClass.lpfnWndProc = ToastWindowProc;
    toastClass.hInstance = g_instance;
    toastClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    toastClass.lpszClassName = kToastClass;
    if (!RegisterClassExW(&toastClass)) {
        return false;
    }
    return true;
}

bool CreateMainWindow() {
    g_mainWindow = CreateWindowExW(0, kMainClass, L"speed roll", WS_OVERLAPPED, 0, 0, 0, 0,
                                   nullptr, nullptr, g_instance, nullptr);
    return g_mainWindow != nullptr;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    // The settings controls only accept ASCII numbers and process names. Keep
    // third-party IME/TSF modules out of this tiny process.
    ImmDisableIME(static_cast<DWORD>(-1));
    g_instance = instance;

    g_instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\speed_roll_SingleInstance_7B39C7E6");
    if (!g_instanceMutex) {
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_instanceMutex);
        g_instanceMutex = nullptr;
        return 0;
    }

    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_WIN95_CLASSES;
    InitCommonControlsEx(&commonControls);

    g_exePath = GetModuleFilePath();
    g_dataDir = GetDirectoryName(g_exePath);
    ui::english=PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_CHINESE;
    if (!InitDataDirectory(g_dataDir)) {
        MessageBoxW(nullptr,tr(L"无法打开应用数据目录。"),L"speed roll",MB_OK|MB_ICONERROR);
        return 1;
    }
    g_exeName = NormalizeProcessName(g_exePath);
    g_configPath = g_dataDir + L"\\config.ini";
    g_diagEnabled =
        GetFileAttributesW((g_dataDir + L"\\diagnostics.on").c_str()) != INVALID_FILE_ATTRIBUTES;

    QueryPerformanceFrequency(&g_qpcFrequency);
    LoadConfig();
    g_autoStart = QueryAutoStart();

    g_appIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    if (!g_appIcon) {
        g_appIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    const int smallIconSize = GetSystemMetrics(SM_CXSMICON);
    g_appIconSmall = LoadAppIcon(smallIconSize, smallIconSize);

    CreateFonts();
    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    if (!RegisterWindowClasses() || !CreateMainWindow()) {
        MessageBoxW(nullptr, tr(L"speed roll 初始化失败。"), L"speed roll",
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    AddTrayIcon();
    if (g_diagEnabled) {
        // Snapshot from a helper thread so log I/O never runs on the hook thread.
        std::thread([]() {
            for (;;) {
                Sleep(5000);
                DumpWheelDiagnostics();
            }
        }).detach();
    }

    g_injectEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (g_injectEvent) {
        g_injectThread = CreateThread(nullptr, 0, InjectionThreadProc, nullptr, 0, nullptr);
    }

    if (!g_injectThread) {
        MessageBoxW(nullptr, tr(L"无法启动滚轮投递线程。"), L"speed roll", MB_OK | MB_ICONERROR);
        if (g_injectEvent) CloseHandle(g_injectEvent);
        DestroyWindow(g_mainWindow);
        return 1;
    }
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, instance, 0);
    if (!g_mouseHook) {
        MessageBoxW(nullptr, tr(L"无法安装全局鼠标钩子。"), L"speed roll",
                    MB_OK | MB_ICONERROR);
        DestroyWindow(g_mainWindow);
        return 1;
    }

    // Foreground tracking is event-driven, so the mouse hook never polls the
    // foreground window or resolves a process path on the input path.
    UpdateLastActiveProcess();
    g_foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                       ForegroundEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);

    // Keep the hook thread out of Win11's EcoQoS / efficiency-core demotion.
    ConfigureProcessScheduling();

    // Trim initial working set; the app otherwise keeps a tiny, stable footprint.
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                             static_cast<SIZE_T>(-1));

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (g_settingsWindow && IsWindowVisible(g_settingsWindow)) {
            if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN) {
                HWND focus = GetFocus();
                HWND blacklist = GetDlgItem(g_settingsWindow, IDC_EDIT_BLACKLIST);
                if (focus != blacklist) {
                    wchar_t cls[16]{};
                    GetClassNameW(focus, cls, _countof(cls));
                    if (_wcsicmp(cls, L"BUTTON") == 0) SendMessageW(focus, BM_CLICK, 0, 0);
                    else SaveSettingsFromUI();
                    continue;
                }
            }
            if (IsDialogMessageW(g_settingsWindow, &message)) {
                continue;
            }
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    DumpWheelDiagnostics();
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    if (g_foregroundHook) {
        UnhookWinEvent(g_foregroundHook);
        g_foregroundHook = nullptr;
    }
    RemoveTrayIcon();
    if (g_settingsWindow) {
        DestroyWindow(g_settingsWindow);
    }
    if (g_toastWindow) {
        DestroyWindow(g_toastWindow);
    }
    if (g_appIconSmall) {
        DestroyIcon(g_appIconSmall);
        g_appIconSmall = nullptr;
    }
    if (g_appIcon) {
        DestroyIcon(g_appIcon);
        g_appIcon = nullptr;
    }
    DeleteFonts();
    if (g_instanceMutex) {
        ReleaseMutex(g_instanceMutex);
        CloseHandle(g_instanceMutex);
        g_instanceMutex = nullptr;
    }
    return 0;
}


