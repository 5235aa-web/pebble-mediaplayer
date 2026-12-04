#pragma once

#include <windows.h>

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace pebble {

inline constexpr UINT WM_APP_MPV_WAKEUP = WM_APP + 101;
inline constexpr UINT WM_APP_TORRENT_WAKEUP = WM_APP + 102;

[[nodiscard]] inline std::wstring to_wide(std::string_view utf8) {
  if (utf8.empty()) return {};
  const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (len <= 0) return {};
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
  return out;
}

[[nodiscard]] inline std::string to_utf8(std::wstring_view wide) {
  if (wide.empty()) return {};
  const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return {};
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
  return out;
}

[[nodiscard]] inline std::filesystem::path exe_directory() {
  wchar_t buf[MAX_PATH]{};
  DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if (len == 0 || len >= MAX_PATH) return std::filesystem::current_path();
  return std::filesystem::path(buf, buf + len).parent_path();
}

template <typename T = void>
using Result = std::expected<T, std::string>;

}  // namespace pebble
