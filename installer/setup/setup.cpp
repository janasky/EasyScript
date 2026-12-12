// EasyScript-setup.exe —— 自写引导器：内嵌 install-EasyScript.msi，解包到临时目录后调 msiexec
// 编译：见 gen-setup.ps1
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>

#include "esc_ver.h"

extern "C" {
extern const unsigned char msi_blob_start[];
extern const unsigned char msi_blob_end[];
}

static const int ID_INSTALL = 1001;
static const int ID_CLOSE = 1002;
static const int ID_VSIX = 1003;

static HWND g_title, g_body, g_status, g_check, g_install, g_close;
static bool g_busy = false;

static std::wstring Join(const std::wstring& a, const std::wstring& b) {
  std::wstring r = a;
  if (!r.empty() && r.back() != L'\\') r += L'\\';
  return r + b;
}

static std::wstring EnvOr(const wchar_t* name, const wchar_t* def) {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
  if (n == 0) return def;
  return std::wstring(buf, n);
}

// 等待进程结束，同时泵消息保持窗口可响应
static DWORD WaitProcessPumping(HANDLE proc, HWND hwnd) {
  DWORD code = 0;
  while (true) {
    DWORD r = MsgWaitForMultipleObjects(1, &proc, FALSE, 100, QS_ALLINPUT);
    if (r == WAIT_OBJECT_0) break;
    if (r == WAIT_OBJECT_0 + 1) {
      MSG msg;
      while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
    }
  }
  GetExitCodeProcess(proc, &code);
  CloseHandle(proc);
  (void)hwnd;
  return code;
}

static bool WriteBlob(const std::wstring& path) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  const unsigned char* p = msi_blob_start;
  size_t left = (size_t)(msi_blob_end - msi_blob_start);
  bool ok = true;
  while (left > 0) {
    DWORD chunk = (DWORD)(left > (1 << 20) ? (1 << 20) : left);
    DWORD wrote = 0;
    if (!WriteFile(h, p, chunk, &wrote, nullptr) || wrote != chunk) { ok = false; break; }
    p += wrote;
    left -= wrote;
  }
  CloseHandle(h);
  return ok;
}

static DWORD RunMsi(const std::wstring& msiPath, bool silent, HWND hwnd) {
  std::wstring cmd = L"msiexec.exe /i \"" + msiPath + L"\" ";
  cmd += silent ? L"/qn /norestart" : L"/qb /norestart";
  STARTUPINFOW si = {};
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = silent ? SW_HIDE : SW_SHOW;
  PROCESS_INFORMATION pi = {};
  std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
  mutableCmd.push_back(0);
  if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    return (DWORD)-1;
  }
  CloseHandle(pi.hThread);
  DWORD code = WaitProcessPumping(pi.hProcess, hwnd);
  return code;
}

// 装完解释器后，若本机有 VS Code，就把随包附带的 vsix 装上
static bool InstallVsix(HWND hwnd) {
  std::wstring dir = Join(EnvOr(L"LOCALAPPDATA", L""), L"EasyScript");
  WIN32_FIND_DATAW fd = {};
  HANDLE f = FindFirstFileW(Join(dir, L"esc-*.vsix").c_str(), &fd);
  if (f == INVALID_HANDLE_VALUE) return false;
  std::wstring vsix = Join(dir, fd.cFileName);
  FindClose(f);

  std::wstring cmd = L"cmd.exe /c code --install-extension \"" + vsix + L"\" --force";
  STARTUPINFOW si = {};
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi = {};
  std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
  mutableCmd.push_back(0);
  if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    return false;
  }
  CloseHandle(pi.hThread);
  DWORD code = WaitProcessPumping(pi.hProcess, hwnd);
  return code == 0;
}

static bool DoInstall(HWND hwnd, bool silent) {
  wchar_t tmpDir[MAX_PATH * 2];
  if (!GetTempPathW(MAX_PATH * 2, tmpDir)) return false;
  std::wstring msi = Join(tmpDir, L"EasyScript-setup-payload.msi");

  if (!silent) {
    SetWindowTextW(g_status, L"正在写入安装包…");
    if (g_install) EnableWindow(g_install, FALSE);
    UpdateWindow(hwnd);
  }
  if (!WriteBlob(msi)) {
    if (!silent) MessageBoxW(hwnd, L"无法写入临时文件，安装中止。", L"EasyScript", MB_ICONERROR);
    return false;
  }

  if (!silent) {
    SetWindowTextW(g_status, L"正在安装（Windows Installer）…");
    UpdateWindow(hwnd);
  }
  DWORD code = RunMsi(msi, silent, hwnd);
  DeleteFileW(msi.c_str());

  if (code != 0 && code != 3010) {
    if (!silent) {
      wchar_t msg[256];
      wsprintfW(msg, L"安装失败，msiexec 返回 %lu。", (unsigned long)code);
      MessageBoxW(hwnd, msg, L"EasyScript", MB_ICONERROR);
      SetWindowTextW(g_status, L"安装失败。");
      if (g_install) EnableWindow(g_install, TRUE);
    }
    return false;
  }

  bool wantVsix = false;
  if (!silent && g_check) wantVsix = (SendMessageW(g_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
  bool vsixOk = false;
  if (wantVsix) {
    SetWindowTextW(g_status, L"正在安装 VS Code 扩展…");
    UpdateWindow(hwnd);
    vsixOk = InstallVsix(hwnd);
  }

  if (!silent) {
    std::wstring note = L"EasyScript " ESC_VER L" 安装完成。\n\n";
    note += L"安装位置：%LOCALAPPDATA%\\EasyScript\n";
    note += L"已把该目录加入用户 PATH，并关联 .esc 文件。\n";
    note += L"新开一个终端，输入 esc -v 即可验证。\n";
    if (wantVsix) {
      note += vsixOk ? L"\nVS Code 扩展已安装。"
                     : L"\n未检测到可用的 code 命令，VS Code 扩展未安装（可手动安装安装目录里的 .vsix）。";
    }
    MessageBoxW(hwnd, note.c_str(), L"EasyScript 安装完成", MB_ICONINFORMATION);
    SetWindowTextW(g_status, L"安装完成。");
    if (g_install) EnableWindow(g_install, TRUE);
  }
  return true;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE: {
      HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE);
      HFONT big = CreateFontW(26, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
      g_title = CreateWindowW(L"STATIC", L"EasyScript " ESC_VER L" 安装程序", WS_CHILD | WS_VISIBLE,
                              18, 16, 480, 34, hwnd, nullptr, hi, nullptr);
      SendMessageW(g_title, WM_SETFONT, (WPARAM)big, TRUE);

      g_body = CreateWindowW(L"STATIC",
                             L"安装内容：esc.exe 解释器、标准库（lib\\*.esc）、示例、README、"
                             L"CHANGELOG，以及 VS Code 扩展包（.vsix）\r\n"
                             L"安装位置：%LOCALAPPDATA%\\EasyScript（当前用户，无需管理员权限）\r\n"
                             L"安装后会将该目录加入用户 PATH，并把 .esc 文件关联到 esc.exe\r\n"
                             L"卸载：设置 → 应用 → 已安装的应用（或 msiexec /x install-EasyScript.msi）",
                             WS_CHILD | WS_VISIBLE, 18, 58, 520, 112, hwnd, nullptr, hi, nullptr);
      SendMessageW(g_body, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);

      g_check = CreateWindowW(L"BUTTON", L"安装完成后同时安装 VS Code 扩展（需要本机已有 VS Code）",
                              WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 18, 180, 520, 22, hwnd, (HMENU)ID_VSIX, hi, nullptr);
      SendMessageW(g_check, BM_SETCHECK, BST_CHECKED, 0);
      SendMessageW(g_check, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);

      g_status = CreateWindowW(L"STATIC", L"准备就绪。", WS_CHILD | WS_VISIBLE,
                               18, 214, 520, 22, hwnd, nullptr, hi, nullptr);
      SendMessageW(g_status, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);

      g_install = CreateWindowW(L"BUTTON", L"安装", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                318, 266, 100, 32, hwnd, (HMENU)ID_INSTALL, hi, nullptr);
      SendMessageW(g_install, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
      g_close = CreateWindowW(L"BUTTON", L"退出", WS_CHILD | WS_VISIBLE,
                              428, 266, 100, 32, hwnd, (HMENU)ID_CLOSE, hi, nullptr);
      SendMessageW(g_close, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
      return 0;
    }
    case WM_COMMAND:
      if (LOWORD(wp) == ID_INSTALL && !g_busy) {
        g_busy = true;
        DoInstall(hwnd, false);
        g_busy = false;
      } else if (LOWORD(wp) == ID_CLOSE && !g_busy) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
      }
      return 0;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

extern "C" int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool silent = false;
  for (int i = 1; i < argc; ++i) {
    if (!_wcsicmp(argv[i], L"/s") || !_wcsicmp(argv[i], L"/silent") || !_wcsicmp(argv[i], L"-s")) silent = true;
  }

  if (silent) {
    LocalFree(argv);
    bool ok = DoInstall(nullptr, true);
    return ok ? 0 : 1;
  }
  LocalFree(argv);

  WNDCLASSW wc = {};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hi;
  wc.lpszClassName = L"EasyScriptSetup";
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(hi, L"IDI_MAIN");
  RegisterClassW(&wc);

  int w = 570, h = 340;
  int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
  int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
  HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EasyScriptSetup",
                              L"EasyScript " ESC_VER L" 安装", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                              x, y, w, h, nullptr, nullptr, hi, nullptr);
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
