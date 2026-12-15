#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "plugin2.h"
#include "config2.h"

#include "source.h"


namespace fs=std::filesystem;
static EDIT_HANDLE* editor;
static HINSTANCE instance;
static HWND panel;
static std::atomic<uint64_t> revision{0};
static uint64_t serial=0;
static std::wstring control_text(HWND control) {
    wchar_t buffer[1024]{};
    GetWindowTextW(control, buffer, 1024);
    return buffer;
}
static std::wstring quote(const std::wstring& argument) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : argument) {
        if (c == L'\\') { ++slashes; continue; }
        result.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        result += c;
    }
    result.append(slashes * 2, L'\\');
    return result + L"\"";
}
static fs::path plugin_directory() {
    wchar_t path[32768]{};
    GetModuleFileNameW(instance, path, 32768);
    return fs::path(path).parent_path();
}

#include "notices.h"
static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam){
    try {
        if(message==WM_TIMER && wparam==3){notices::follow();return 0;}
        if(message==WM_TIMER && wparam==2){notices::poll();return 0;}
        if(message==WM_COMMAND && LOWORD(wparam)>=120 && LOWORD(wparam)<=128){
            notices::handle(LOWORD(wparam),HIWORD(wparam));return 0;
        }

    } catch(...) { notices::stop(); notices::say(L"検索できません。配置とファイルを確認してください。"); return 0; }
    return DefWindowProcW(window,message,wparam,lparam);
}
extern "C" __declspec(dllexport) DWORD RequiredVersion() { return 2012101; }
extern "C" __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable() {
    static COMMON_PLUGIN_TABLE table{L"撃破ログ検索", L"KillLogFinder 1.0.0"};
    return &table;
}
extern "C" __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host) {

    editor = host->create_edit_handle();
    WNDCLASSEXW klass{}; klass.cbSize = sizeof(klass);
    klass.hInstance = instance; klass.lpfnWndProc = window_proc;
    klass.lpszClassName = L"KillLogFinder.Panel";
    klass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&klass)) return;
    panel = CreateWindowExW(0, klass.lpszClassName, L"撃破ログ検索", WS_POPUP,
        0, 0, 640, 365, nullptr, nullptr, instance, nullptr);
    if (!panel) return;
    auto control = [](LPCWSTR type, LPCWSTR text, DWORD style, int x, int y, int width, int height, int id) {
        HWND c = CreateWindowExW(0, type, text, WS_VISIBLE | WS_CHILD | style,
            x, y, width, height, panel, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return c;
    };

    notices::init(control);
    host->register_window_client(L"撃破ログ検索", panel);
    host->register_event_listener(EVENT_TYPE::UPDATE_OBJECT, nullptr, [](void*) { ++revision; });
    host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_SCENE, nullptr, [](void*) { ++revision; });
    host->register_project_load_handler([](PROJECT_FILE*) { ++notices::project; ++revision; });
}

extern "C" __declspec(dllexport) void UninitializePlugin(){
    if(panel){KillTimer(panel,3);notices::stop();DestroyWindow(panel);panel=nullptr;}
    UnregisterClassW(L"KillLogFinder.Panel",instance);
}
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { instance = module; DisableThreadLibraryCalls(module); }
    return TRUE;
}
