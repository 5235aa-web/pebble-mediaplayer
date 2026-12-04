#include "shell_integration.hpp"

#include <shlobj.h>

#include <array>
#include <format>
#include <string>
#include <string_view>

namespace pebble {
namespace {

constexpr wchar_t kProgId[] = L"PebbleMedia.Media";
constexpr wchar_t kAppKey[] = L"Software\\Classes\\Applications\\pebblemedia.exe";
constexpr wchar_t kProgIdKey[] = L"Software\\Classes\\PebbleMedia.Media";
constexpr wchar_t kCapabilitiesKey[] = L"Software\\PebbleMedia\\Capabilities";
constexpr wchar_t kRegAppsKey[] = L"Software\\RegisteredApplications";
constexpr wchar_t kRegAppName[] = L"PebbleMedia";

constexpr std::array<const wchar_t*, 31> kMediaExtensions = {
    L".mp4",  L".mkv",  L".mov",  L".webm", L".avi",  L".ts",   L".m2ts", L".mts",
    L".flv",  L".f4v",  L".wmv",  L".asf",  L".rmvb", L".rm",   L".mpg",  L".mpeg",
    L".vob",  L".m4v",  L".3gp",  L".3g2",  L".ogv",  L".ogg",  L".mxf",  L".divx",
    L".mp3",  L".flac", L".wav",  L".aac",  L".m4a",  L".opus", L".ape",
};

std::wstring current_exe_path() {
  wchar_t buf[MAX_PATH]{};
  const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if (len == 0 || len >= MAX_PATH) return {};
  return std::wstring(buf, len);
}

bool set_reg_sz(HKEY root, const std::wstring& subkey, const wchar_t* value_name, const std::wstring& data) {
  HKEY hk = nullptr;
  const LONG rc = RegCreateKeyExW(
      root, subkey.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr);
  if (rc != ERROR_SUCCESS) return false;
  const DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
  const LONG set_rc = RegSetValueExW(
      hk, value_name, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), bytes);
  RegCloseKey(hk);
  return set_rc == ERROR_SUCCESS;
}

void delete_reg_tree(HKEY root, const std::wstring& subkey) {
  RegDeleteTreeW(root, subkey.c_str());
}

void delete_reg_value(HKEY root, const std::wstring& subkey, const wchar_t* value_name) {
  HKEY hk = nullptr;
  if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
    RegDeleteValueW(hk, value_name);
    RegCloseKey(hk);
  }
}

}  // namespace

Result<> register_shell_integration() {
  const std::wstring exe = current_exe_path();
  if (exe.empty()) {
    return std::unexpected("Failed to resolve executable path");
  }

  const std::wstring icon = exe + L",0";
  const std::wstring open_cmd = std::format(L"\"{}\" \"%1\"", exe);

  // Clean up any legacy perceived-type entries to avoid duplicate items
  delete_reg_tree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\video\\shell\\PebbleMedia");
  delete_reg_tree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\audio\\shell\\PebbleMedia");

  // 1. Register ProgID
  if (!set_reg_sz(HKEY_CURRENT_USER, kProgIdKey, nullptr, L"Pebble Media File") ||
      !set_reg_sz(HKEY_CURRENT_USER, kProgIdKey, L"FriendlyTypeName", L"Pebble Media File") ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kProgIdKey) + L"\\DefaultIcon", nullptr, icon) ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kProgIdKey) + L"\\shell\\open", nullptr, L"使用 Pebble 播放") ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kProgIdKey) + L"\\shell\\open\\command", nullptr, open_cmd)) {
    return std::unexpected("Failed to register PebbleMedia ProgID");
  }

  // 2. Register Applications\pebblemedia.exe for Windows "Open With" dialog
  if (!set_reg_sz(HKEY_CURRENT_USER, kAppKey, L"FriendlyAppName", L"Pebble") ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kAppKey) + L"\\DefaultIcon", nullptr, icon) ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kAppKey) + L"\\shell\\open", nullptr, L"使用 Pebble 播放") ||
      !set_reg_sz(HKEY_CURRENT_USER, std::wstring(kAppKey) + L"\\shell\\open\\command", nullptr, open_cmd)) {
    return std::unexpected("Failed to register Applications\\pebblemedia.exe");
  }

  // 3. Register Capabilities for Windows Default Apps settings
  set_reg_sz(HKEY_CURRENT_USER, kCapabilitiesKey, L"ApplicationName", L"Pebble");
  set_reg_sz(HKEY_CURRENT_USER, kCapabilitiesKey, L"ApplicationDescription",
             L"Modern hardware-accelerated media player built on libmpv and D3D11.");
  set_reg_sz(HKEY_CURRENT_USER, kRegAppsKey, kRegAppName, kCapabilitiesKey);

  // 4. Register per-extension "Open With" (OpenWithProgids) + direct context menu entry
  const std::wstring supported_types_key = std::wstring(kAppKey) + L"\\SupportedTypes";
  const std::wstring file_assoc_key = std::wstring(kCapabilitiesKey) + L"\\FileAssociations";
  for (const wchar_t* ext : kMediaExtensions) {
    set_reg_sz(HKEY_CURRENT_USER, supported_types_key, ext, L"");
    set_reg_sz(HKEY_CURRENT_USER, file_assoc_key, ext, kProgId);

    const std::wstring open_with_key = std::format(L"Software\\Classes\\{}\\OpenWithProgids", ext);
    set_reg_sz(HKEY_CURRENT_USER, open_with_key, kProgId, L"");

    const std::wstring shell_key = std::format(L"Software\\Classes\\SystemFileAssociations\\{}\\shell\\PebbleMedia", ext);
    set_reg_sz(HKEY_CURRENT_USER, shell_key, nullptr, L"使用 Pebble 播放");
    set_reg_sz(HKEY_CURRENT_USER, shell_key, L"Icon", icon);
    set_reg_sz(HKEY_CURRENT_USER, shell_key + L"\\command", nullptr, open_cmd);
  }

  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  return {};
}

Result<> unregister_shell_integration() {
  delete_reg_tree(HKEY_CURRENT_USER, kProgIdKey);
  delete_reg_tree(HKEY_CURRENT_USER, kAppKey);
  delete_reg_tree(HKEY_CURRENT_USER, L"Software\\PebbleMedia");
  delete_reg_value(HKEY_CURRENT_USER, kRegAppsKey, kRegAppName);
  delete_reg_tree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\video\\shell\\PebbleMedia");
  delete_reg_tree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\audio\\shell\\PebbleMedia");

  for (const wchar_t* ext : kMediaExtensions) {
    const std::wstring open_with_key = std::format(L"Software\\Classes\\{}\\OpenWithProgids", ext);
    delete_reg_value(HKEY_CURRENT_USER, open_with_key, kProgId);

    const std::wstring shell_key = std::format(L"Software\\Classes\\SystemFileAssociations\\{}\\shell\\PebbleMedia", ext);
    delete_reg_tree(HKEY_CURRENT_USER, shell_key);
  }

  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  return {};
}

}  // namespace pebble
