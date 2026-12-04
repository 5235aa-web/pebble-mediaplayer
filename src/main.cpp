#include "player_window.hpp"
#include "shell_integration.hpp"

#include <ole2.h>
#include <shellapi.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
void log_boot_error(std::string_view msg) {
  wchar_t local_app[MAX_PATH]{};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
  const auto dir = std::filesystem::path(local_app) / L"PebbleMedia";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  std::ofstream out(dir / L"startup.log", std::ios::app);
  if (out) out << msg << '\n';
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  if (FAILED(OleInitialize(nullptr))) {
    log_boot_error("OleInitialize failed");
    MessageBoxW(nullptr, L"OleInitialize failed", L"Pebble", MB_ICONERROR);
    return 1;
  }

  std::vector<std::wstring> initial_files;
  bool do_register_shell = false;
  bool do_unregister_shell = false;
  int argc = 0;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i < argc; ++i) {
      if (!argv[i]) continue;
      const std::wstring_view arg(argv[i]);
      if (arg == L"--register-shell") {
        do_register_shell = true;
      } else if (arg == L"--unregister-shell") {
        do_unregister_shell = true;
      } else if (argv[i][0] != L'-') {
        initial_files.emplace_back(argv[i]);
      }
    }
    LocalFree(argv);
  }

  if (do_register_shell) {
    const auto res = pebble::register_shell_integration();
    OleUninitialize();
    return res ? 0 : 1;
  }
  if (do_unregister_shell) {
    const auto res = pebble::unregister_shell_integration();
    OleUninitialize();
    return res ? 0 : 1;
  }

  {
    pebble::PlayerWindow app;
    if (auto res = app.create(instance, initial_files); !res) {
      log_boot_error("app.create failed: " + res.error());
      const std::wstring err = pebble::to_wide(res.error());
      MessageBoxW(nullptr, err.c_str(), L"Pebble Startup Error", MB_ICONERROR);
      OleUninitialize();
      return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    app.shutdown();
  }

  OleUninitialize();
  return 0;
}
