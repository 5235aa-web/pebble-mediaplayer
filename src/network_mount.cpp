#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "network_mount.hpp"

#include <windows.h>
#include <winhttp.h>
#include <winnetwk.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pebble {
namespace {

struct UniqueWinHttp {
  HINTERNET h = nullptr;
  UniqueWinHttp() = default;
  explicit UniqueWinHttp(HINTERNET handle) : h(handle) {}
  ~UniqueWinHttp() { reset(); }
  UniqueWinHttp(const UniqueWinHttp&) = delete;
  UniqueWinHttp& operator=(const UniqueWinHttp&) = delete;
  UniqueWinHttp(UniqueWinHttp&& other) noexcept : h(other.h) { other.h = nullptr; }
  UniqueWinHttp& operator=(UniqueWinHttp&& other) noexcept {
    if (this != &other) {
      reset();
      h = other.h;
      other.h = nullptr;
    }
    return *this;
  }
  void reset(HINTERNET nh = nullptr) {
    if (h) WinHttpCloseHandle(h);
    h = nh;
  }
  [[nodiscard]] explicit operator bool() const { return h != nullptr; }
};

std::string lower_ascii(std::string_view s) {
  std::string out(s);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

std::string upper_ascii(std::string_view s) {
  std::string out(s);
  for (char& ch : out) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
  }
  return out;
}

std::string trim_copy(std::string_view s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return std::string(s.substr(b, e - b));
}

bool natural_less(std::string_view a, std::string_view b) {
  size_t i = 0;
  size_t j = 0;
  while (i < a.size() && j < b.size()) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(b[j]);
    if (std::isdigit(ca) && std::isdigit(cb)) {
      while (i < a.size() && a[i] == '0') ++i;
      while (j < b.size() && b[j] == '0') ++j;
      size_t di = i;
      size_t dj = j;
      while (di < a.size() && std::isdigit(static_cast<unsigned char>(a[di]))) ++di;
      while (dj < b.size() && std::isdigit(static_cast<unsigned char>(b[dj]))) ++dj;
      const size_t len_a = di - i;
      const size_t len_b = dj - j;
      if (len_a != len_b) return len_a < len_b;
      while (i < di) {
        if (a[i] != b[j]) return a[i] < b[j];
        ++i;
        ++j;
      }
    } else {
      const unsigned char la = static_cast<unsigned char>(std::tolower(ca));
      const unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
      if (la != lb) return la < lb;
      ++i;
      ++j;
    }
  }
  return a.size() < b.size();
}

std::string random_id() {
  std::random_device rd;
  std::mt19937_64 rng(rd());
  return std::format("{:012x}", rng() & 0xFFFFFFFFFFFFULL);
}

std::filesystem::path mounts_file_path() {
  wchar_t local_app[MAX_PATH]{};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
  const auto dir = std::filesystem::path(local_app) / L"PebbleMedia";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return dir / L"mounts.json";
}

bool is_video_ext(std::string_view ext_upper) {
  return ext_upper == ".MP4" || ext_upper == ".MKV" || ext_upper == ".AVI" || ext_upper == ".MOV" ||
         ext_upper == ".WEBM" || ext_upper == ".TS" || ext_upper == ".M2TS" || ext_upper == ".MTS" ||
         ext_upper == ".FLV" || ext_upper == ".F4V" || ext_upper == ".WMV" || ext_upper == ".ASF" ||
         ext_upper == ".M4V" || ext_upper == ".MPG" || ext_upper == ".MPEG" || ext_upper == ".RMVB" ||
         ext_upper == ".RM" || ext_upper == ".OGV" || ext_upper == ".3GP" || ext_upper == ".3G2" ||
         ext_upper == ".VOB" || ext_upper == ".DIVX" || ext_upper == ".MXF" || ext_upper == ".ISO";
}

bool is_audio_ext(std::string_view ext_upper) {
  return ext_upper == ".MP3" || ext_upper == ".FLAC" || ext_upper == ".WAV" || ext_upper == ".AAC" ||
         ext_upper == ".M4A" || ext_upper == ".OPUS" || ext_upper == ".APE" || ext_upper == ".OGG";
}

bool is_subtitle_ext(std::string_view ext_upper) {
  return ext_upper == ".SRT" || ext_upper == ".ASS" || ext_upper == ".SSA" || ext_upper == ".VTT" ||
         ext_upper == ".SUB" || ext_upper == ".IDX" || ext_upper == ".SUP" || ext_upper == ".LRC";
}

std::string classify_entry(bool is_dir, std::string_view name, std::string& out_ext) {
  if (is_dir) {
    out_ext.clear();
    return "dir";
  }
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos || dot + 1 >= name.size()) {
    out_ext.clear();
    return "other";
  }
  const std::string dot_ext = upper_ascii(name.substr(dot));
  out_ext = dot_ext.substr(1);
  if (is_video_ext(dot_ext)) return "video";
  if (is_audio_ext(dot_ext)) return "audio";
  if (is_subtitle_ext(dot_ext)) return "subtitle";
  return "other";
}

std::string base64_encode(std::string_view in) {
  static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((in.size() + 2) / 3) * 4);
  size_t i = 0;
  while (i + 2 < in.size()) {
    const uint32_t v = (static_cast<uint8_t>(in[i]) << 16) |
                       (static_cast<uint8_t>(in[i + 1]) << 8) |
                       static_cast<uint8_t>(in[i + 2]);
    out.push_back(kTable[(v >> 18) & 0x3F]);
    out.push_back(kTable[(v >> 12) & 0x3F]);
    out.push_back(kTable[(v >> 6) & 0x3F]);
    out.push_back(kTable[v & 0x3F]);
    i += 3;
  }
  if (i < in.size()) {
    uint32_t v = static_cast<uint8_t>(in[i]) << 16;
    const bool has2 = (i + 1 < in.size());
    if (has2) v |= static_cast<uint8_t>(in[i + 1]) << 8;
    out.push_back(kTable[(v >> 18) & 0x3F]);
    out.push_back(kTable[(v >> 12) & 0x3F]);
    out.push_back(has2 ? kTable[(v >> 6) & 0x3F] : '=');
    out.push_back('=');
  }
  return out;
}

std::string url_decode(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
      };
      const int hi = hex(s[i + 1]);
      const int lo = hex(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

std::string url_encode_component(std::string_view s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 2);
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4) & 0x0F]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

std::string url_encode_path(std::string_view path) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(path.size() * 2);
  for (unsigned char c : path) {
    if (c == '/' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4) & 0x0F]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

std::string normalize_logical_path(std::string_view raw) {
  std::string s(raw);
  for (char& ch : s) {
    if (ch == '\\') ch = '/';
  }
  std::vector<std::string> parts;
  size_t pos = 0;
  while (pos < s.size()) {
    while (pos < s.size() && s[pos] == '/') ++pos;
    if (pos >= s.size()) break;
    const size_t next = s.find('/', pos);
    const std::string seg = s.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
    if (seg == "..") {
      if (!parts.empty()) parts.pop_back();
    } else if (!seg.empty() && seg != ".") {
      parts.push_back(seg);
    }
    if (next == std::string::npos) break;
    pos = next + 1;
  }
  if (parts.empty()) return "/";
  std::string out;
  for (const auto& p : parts) {
    out += '/';
    out += p;
  }
  return out;
}

std::string join_logical_path(std::string_view base, std::string_view child) {
  std::string b = normalize_logical_path(base);
  std::string c = normalize_logical_path(child);
  if (b == "/") return c;
  if (c == "/") return b;
  return b + c;
}

std::string parent_logical_path(std::string_view p) {
  const std::string norm = normalize_logical_path(p);
  if (norm == "/") return "/";
  const auto slash = norm.rfind('/');
  if (slash == std::string::npos || slash == 0) return "/";
  return norm.substr(0, slash);
}

std::string file_name_from_path(std::string_view p) {
  const std::string norm = normalize_logical_path(p);
  if (norm == "/") return "/";
  const auto slash = norm.rfind('/');
  return slash == std::string::npos ? norm : norm.substr(slash + 1);
}

std::string file_stem_lower(std::string_view filename) {
  const auto dot = filename.rfind('.');
  return lower_ascii(dot == std::string_view::npos ? filename : filename.substr(0, dot));
}

std::string format_win32_error(DWORD err) {
  wchar_t* msg = nullptr;
  const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
  const DWORD len = FormatMessageW(flags, nullptr, err, 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
  std::string out;
  if (len > 0 && msg) {
    out = trim_copy(to_utf8(std::wstring_view(msg, len)));
    LocalFree(msg);
  }
  if (out.empty()) {
    out = std::format("Error {}", err);
  }
  return out;
}

std::string format_winhttp_error(DWORD err) {
  if (err == ERROR_WINHTTP_TIMEOUT) return "Connection timed out";
  if (err == ERROR_WINHTTP_NAME_NOT_RESOLVED) return "Host name could not be resolved";
  if (err == ERROR_WINHTTP_CANNOT_CONNECT) return "Unable to connect to server";
  if (err == ERROR_WINHTTP_SECURE_FAILURE) return "TLS/SSL certificate verification failed (enable 'Ignore TLS errors' for self-signed certs)";
  return format_win32_error(err);
}

struct ParsedHttpUrl {
  bool is_https = false;
  std::string origin;     // scheme://host[:port]
  std::string host;
  INTERNET_PORT port = 0;
  std::string base_path;  // normalized decoded path (e.g. "/dav" or "/")
};

Result<ParsedHttpUrl> parse_http_url(std::string_view raw_url) {
  std::string url = trim_copy(raw_url);
  if (url.empty()) return std::unexpected("Server URL is empty");
  if (url.find("://") == std::string::npos) {
    url = "http://" + url;
  }

  const std::wstring wurl = to_wide(url);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t scheme[32]{};
  wchar_t host[512]{};
  wchar_t path[2048]{};
  uc.lpszScheme = scheme;
  uc.dwSchemeLength = ARRAYSIZE(scheme);
  uc.lpszHostName = host;
  uc.dwHostNameLength = ARRAYSIZE(host);
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = ARRAYSIZE(path);

  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    return std::unexpected("Invalid HTTP/HTTPS URL");
  }
  if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
    return std::unexpected("URL must use http:// or https://");
  }

  ParsedHttpUrl res;
  res.is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  res.host = to_utf8(std::wstring_view(uc.lpszHostName, uc.dwHostNameLength));
  res.port = uc.nPort;
  const std::string scheme_str = res.is_https ? "https" : "http";
  const bool default_port = (res.is_https && res.port == INTERNET_DEFAULT_HTTPS_PORT) ||
                            (!res.is_https && res.port == INTERNET_DEFAULT_HTTP_PORT);
  const std::string host_formatted = res.host.find(':') != std::string::npos ? std::format("[{}]", res.host) : res.host;
  res.origin = default_port ? std::format("{}://{}", scheme_str, host_formatted)
                            : std::format("{}://{}:{}", scheme_str, host_formatted, res.port);

  std::string raw_path = to_utf8(std::wstring_view(uc.lpszUrlPath, uc.dwUrlPathLength));
  if (const auto q = raw_path.find('?'); q != std::string::npos) raw_path.resize(q);
  res.base_path = normalize_logical_path(url_decode(raw_path));
  return res;
}

struct HttpResponse {
  int status_code = 0;
  std::string body;
};

Result<HttpResponse> perform_http_request(
    std::string_view method,
    std::string_view full_url,
    const std::vector<std::string>& headers,
    std::string_view body,
    bool ignore_tls_errors,
    std::string_view auth_user = {},
    std::string_view auth_pass = {}) {
  const std::wstring wurl = to_wide(full_url);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t scheme[32]{};
  wchar_t host[512]{};
  wchar_t path[4096]{};
  wchar_t extra[2048]{};
  uc.lpszScheme = scheme;
  uc.dwSchemeLength = ARRAYSIZE(scheme);
  uc.lpszHostName = host;
  uc.dwHostNameLength = ARRAYSIZE(host);
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = ARRAYSIZE(path);
  uc.lpszExtraInfo = extra;
  uc.dwExtraInfoLength = ARRAYSIZE(extra);

  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    return std::unexpected("Invalid request URL");
  }

  UniqueWinHttp session(WinHttpOpen(
      L"PebbleMedia/1.0",
      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
      WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS,
      0));
  if (!session) {
    return std::unexpected(format_winhttp_error(GetLastError()));
  }
  WinHttpSetTimeouts(session.h, 8000, 8000, 15000, 25000);

  const std::wstring whost(uc.lpszHostName, uc.dwHostNameLength);
  UniqueWinHttp connect(WinHttpConnect(session.h, whost.c_str(), uc.nPort, 0));
  if (!connect) {
    return std::unexpected(format_winhttp_error(GetLastError()));
  }

  std::wstring wpath(uc.lpszUrlPath, uc.dwUrlPathLength);
  if (uc.dwExtraInfoLength > 0) {
    wpath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
  }
  if (wpath.empty()) wpath = L"/";

  const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  const std::wstring wmethod = to_wide(method);
  UniqueWinHttp request(WinHttpOpenRequest(
      connect.h, wmethod.c_str(), wpath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
  if (!request) {
    return std::unexpected(format_winhttp_error(GetLastError()));
  }

  if (ignore_tls_errors && (flags & WINHTTP_FLAG_SECURE)) {
    DWORD sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                      SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                      SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                      SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(request.h, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
  }

  std::wstring joined_headers;
  for (const auto& h : headers) {
    joined_headers += to_wide(h);
    joined_headers += L"\r\n";
  }
  if (!joined_headers.empty()) {
    WinHttpAddRequestHeaders(request.h, joined_headers.c_str(), static_cast<DWORD>(joined_headers.size()),
                             WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
  }

  bool tried_auth = false;
  for (int attempt = 0; attempt < 4; ++attempt) {
    LPVOID body_ptr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
    const DWORD body_len = static_cast<DWORD>(body.size());
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body_ptr, body_len, body_len, 0)) {
      const DWORD err = GetLastError();
      if (err == ERROR_WINHTTP_RESEND_REQUEST) continue;
      return std::unexpected(format_winhttp_error(err));
    }
    if (!WinHttpReceiveResponse(request.h, nullptr)) {
      const DWORD err = GetLastError();
      if (err == ERROR_WINHTTP_RESEND_REQUEST) continue;
      return std::unexpected(format_winhttp_error(err));
    }

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);

    if (status == 401 && !tried_auth && (!auth_user.empty() || !auth_pass.empty())) {
      tried_auth = true;
      DWORD supported = 0;
      DWORD first = 0;
      DWORD target = 0;
      if (WinHttpQueryAuthSchemes(request.h, &supported, &first, &target)) {
        DWORD chosen = 0;
        if (supported & WINHTTP_AUTH_SCHEME_DIGEST) chosen = WINHTTP_AUTH_SCHEME_DIGEST;
        else if (supported & WINHTTP_AUTH_SCHEME_NTLM) chosen = WINHTTP_AUTH_SCHEME_NTLM;
        else if (supported & WINHTTP_AUTH_SCHEME_NEGOTIATE) chosen = WINHTTP_AUTH_SCHEME_NEGOTIATE;
        else if (supported & WINHTTP_AUTH_SCHEME_BASIC) chosen = WINHTTP_AUTH_SCHEME_BASIC;
        if (chosen != 0) {
          const std::wstring wu = to_wide(auth_user);
          const std::wstring wp = to_wide(auth_pass);
          if (WinHttpSetCredentials(request.h, target, chosen, wu.c_str(), wp.c_str(), nullptr)) {
            continue;
          }
        }
      }
    }

    HttpResponse resp;
    resp.status_code = static_cast<int>(status);
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(request.h, &avail) && avail > 0) {
      const size_t prev = resp.body.size();
      resp.body.resize(prev + avail);
      DWORD read = 0;
      if (!WinHttpReadData(request.h, resp.body.data() + prev, avail, &read)) {
        resp.body.resize(prev);
        break;
      }
      resp.body.resize(prev + read);
      if (resp.body.size() > 16ULL * 1024 * 1024) break;
    }
    return resp;
  }
  return std::unexpected("HTTP request exceeded retry limit");
}

// ---------------------------------------------------------------------------
// Namespace-agnostic XML helpers for WebDAV PROPFIND responses
// ---------------------------------------------------------------------------

std::string decode_xml_entities(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '&') {
      const auto semi = s.find(';', i + 1);
      if (semi != std::string_view::npos && semi - i <= 10) {
        const auto ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") { out.push_back('&'); i = semi; continue; }
        if (ent == "lt") { out.push_back('<'); i = semi; continue; }
        if (ent == "gt") { out.push_back('>'); i = semi; continue; }
        if (ent == "quot") { out.push_back('"'); i = semi; continue; }
        if (ent == "apos") { out.push_back('\''); i = semi; continue; }
        if (ent.size() >= 2 && ent[0] == '#') {
          try {
            unsigned long cp = 0;
            if (ent[1] == 'x' || ent[1] == 'X') {
              cp = std::stoul(std::string(ent.substr(2)), nullptr, 16);
            } else {
              cp = std::stoul(std::string(ent.substr(1)), nullptr, 10);
            }
            if (cp > 0 && cp < 0x80) {
              out.push_back(static_cast<char>(cp));
              i = semi;
              continue;
            }
          } catch (...) {
          }
        }
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

std::string_view local_xml_name(std::string_view tag) {
  const auto colon = tag.find(':');
  return colon == std::string_view::npos ? tag : tag.substr(colon + 1);
}

std::vector<std::string_view> extract_xml_blocks(std::string_view xml, std::string_view target_local_lower) {
  std::vector<std::string_view> blocks;
  size_t pos = 0;
  while (pos < xml.size()) {
    const size_t open = xml.find('<', pos);
    if (open == std::string_view::npos) break;
    if (open + 1 >= xml.size()) break;
    if (xml[open + 1] == '?' || xml[open + 1] == '!' || xml[open + 1] == '/') {
      const size_t end_gt = xml.find('>', open + 1);
      if (end_gt == std::string_view::npos) break;
      pos = end_gt + 1;
      continue;
    }

    size_t name_end = open + 1;
    while (name_end < xml.size() && xml[name_end] != '>' && xml[name_end] != '/' &&
           !std::isspace(static_cast<unsigned char>(xml[name_end]))) {
      ++name_end;
    }
    const std::string_view full_name = xml.substr(open + 1, name_end - (open + 1));
    const std::string local_low = lower_ascii(local_xml_name(full_name));

    const size_t gt = xml.find('>', name_end);
    if (gt == std::string_view::npos) break;
    const bool self_closing = (gt > open && xml[gt - 1] == '/');

    if (local_low == target_local_lower) {
      if (self_closing) {
        blocks.push_back(std::string_view{});
        pos = gt + 1;
        continue;
      }
      int depth = 1;
      size_t scan = gt + 1;
      size_t close_start = std::string_view::npos;
      size_t close_end = std::string_view::npos;
      while (scan < xml.size() && depth > 0) {
        const size_t lt = xml.find('<', scan);
        if (lt == std::string_view::npos) break;
        const size_t rgt = xml.find('>', lt + 1);
        if (rgt == std::string_view::npos) break;

        if (lt + 1 < xml.size() && xml[lt + 1] == '/') {
          size_t cn_end = lt + 2;
          while (cn_end < rgt && !std::isspace(static_cast<unsigned char>(xml[cn_end]))) ++cn_end;
          const std::string c_low = lower_ascii(local_xml_name(xml.substr(lt + 2, cn_end - (lt + 2))));
          if (c_low == target_local_lower) {
            --depth;
            if (depth == 0) {
              close_start = lt;
              close_end = rgt + 1;
              break;
            }
          }
        } else if (lt + 1 < xml.size() && xml[lt + 1] != '?' && xml[lt + 1] != '!') {
          size_t on_end = lt + 1;
          while (on_end < rgt && xml[on_end] != '/' && !std::isspace(static_cast<unsigned char>(xml[on_end]))) ++on_end;
          const std::string o_low = lower_ascii(local_xml_name(xml.substr(lt + 1, on_end - (lt + 1))));
          const bool nested_self = (rgt > lt && xml[rgt - 1] == '/');
          if (o_low == target_local_lower && !nested_self) {
            ++depth;
          }
        }
        scan = rgt + 1;
      }
      if (close_start != std::string_view::npos) {
        blocks.push_back(xml.substr(gt + 1, close_start - (gt + 1)));
        pos = close_end;
        continue;
      }
    }
    pos = gt + 1;
  }
  return blocks;
}

bool contains_xml_tag(std::string_view xml, std::string_view target_local_lower) {
  size_t pos = 0;
  while (pos < xml.size()) {
    const size_t lt = xml.find('<', pos);
    if (lt == std::string_view::npos) break;
    if (lt + 1 < xml.size() && xml[lt + 1] != '/' && xml[lt + 1] != '?' && xml[lt + 1] != '!') {
      size_t end = lt + 1;
      while (end < xml.size() && xml[end] != '>' && xml[end] != '/' &&
             !std::isspace(static_cast<unsigned char>(xml[end]))) {
        ++end;
      }
      if (lower_ascii(local_xml_name(xml.substr(lt + 1, end - (lt + 1)))) == target_local_lower) {
        return true;
      }
    }
    const size_t gt = xml.find('>', lt + 1);
    if (gt == std::string_view::npos) break;
    pos = gt + 1;
  }
  return false;
}

std::string strip_http_origin_from_href(std::string_view href) {
  if (href.starts_with("http://") || href.starts_with("https://")) {
    const size_t scheme_end = href.find("://");
    const size_t path_start = href.find('/', scheme_end + 3);
    if (path_start == std::string_view::npos) return "/";
    return std::string(href.substr(path_start));
  }
  return std::string(href);
}

std::string extract_html_attr(std::string_view tag_body, std::string_view attr_lower) {
  size_t pos = 0;
  while (pos < tag_body.size()) {
    while (pos < tag_body.size() && std::isspace(static_cast<unsigned char>(tag_body[pos]))) ++pos;
    if (pos >= tag_body.size()) break;
    size_t k_start = pos;
    while (pos < tag_body.size() && tag_body[pos] != '=' &&
           !std::isspace(static_cast<unsigned char>(tag_body[pos]))) {
      ++pos;
    }
    const std::string key = lower_ascii(tag_body.substr(k_start, pos - k_start));
    while (pos < tag_body.size() && std::isspace(static_cast<unsigned char>(tag_body[pos]))) ++pos;
    if (pos >= tag_body.size() || tag_body[pos] != '=') continue;
    ++pos;
    while (pos < tag_body.size() && std::isspace(static_cast<unsigned char>(tag_body[pos]))) ++pos;
    if (pos >= tag_body.size()) break;

    std::string val;
    if (tag_body[pos] == '"' || tag_body[pos] == '\'') {
      const char q = tag_body[pos++];
      const size_t v_start = pos;
      while (pos < tag_body.size() && tag_body[pos] != q) ++pos;
      val = std::string(tag_body.substr(v_start, pos - v_start));
      if (pos < tag_body.size()) ++pos;
    } else {
      const size_t v_start = pos;
      while (pos < tag_body.size() && !std::isspace(static_cast<unsigned char>(tag_body[pos]))) ++pos;
      val = std::string(tag_body.substr(v_start, pos - v_start));
    }
    if (key == attr_lower) return val;
  }
  return {};
}

// ---------------------------------------------------------------------------
// SMB / UNC helpers
// ---------------------------------------------------------------------------

Result<std::string> normalize_smb_root(std::string_view raw_url) {
  std::string s = trim_copy(raw_url);
  if (s.empty()) return std::unexpected("SMB path is empty");
  if (s.size() >= 6 && _strnicmp(s.data(), "smb://", 6) == 0) {
    s = s.substr(6);
    if (const auto at = s.find('@'); at != std::string::npos) {
      s = s.substr(at + 1);
    }
    for (char& ch : s) {
      if (ch == '/') ch = '\\';
    }
    s = "\\\\" + s;
  } else {
    for (char& ch : s) {
      if (ch == '/') ch = '\\';
    }
  }
  while (s.size() > 2 && s.back() == '\\') s.pop_back();
  if (!s.starts_with("\\\\")) {
    return std::unexpected("SMB path must start with \\\\host\\share or smb://host/share");
  }
  return s;
}

std::string smb_share_connection_target(std::string_view unc_root) {
  // Extract \\server\share from \\server\share\optional\subdir
  if (!unc_root.starts_with("\\\\")) return std::string(unc_root);
  const size_t host_end = unc_root.find('\\', 2);
  if (host_end == std::string_view::npos) return std::string(unc_root);
  const size_t share_end = unc_root.find('\\', host_end + 1);
  if (share_end == std::string_view::npos) return std::string(unc_root);
  return std::string(unc_root.substr(0, share_end));
}

std::wstring build_unc_full_path(std::string_view unc_root, std::string_view logical_path) {
  std::string full(unc_root);
  const std::string norm = normalize_logical_path(logical_path);
  if (norm != "/") {
    std::string sub = norm;
    for (char& ch : sub) {
      if (ch == '/') ch = '\\';
    }
    full += sub;
  }
  return to_wide(full);
}

void sort_entries(std::vector<MountEntry>& entries) {
  std::sort(entries.begin(), entries.end(), [](const MountEntry& a, const MountEntry& b) {
    if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
    return natural_less(a.name, b.name);
  });
}

std::vector<MountEntry> filter_playable_entries(const std::vector<MountEntry>& all, int& out_sub_count) {
  out_sub_count = 0;
  std::vector<MountEntry> out;
  out.reserve(all.size());
  for (const auto& e : all) {
    if (e.is_dir || e.kind == "video" || e.kind == "audio") {
      out.push_back(e);
    } else if (e.kind == "subtitle") {
      ++out_sub_count;
    }
  }
  sort_entries(out);
  return out;
}

std::vector<MountEntry> pick_matching_subtitles(const std::vector<MountEntry>& dir_entries,
                                                std::string_view video_name) {
  const std::string vstem = file_stem_lower(video_name);
  int video_count = 0;
  std::vector<MountEntry> exact_or_prefix;
  std::vector<MountEntry> all_subs;
  for (const auto& e : dir_entries) {
    if (!e.is_dir && e.kind == "video") {
      ++video_count;
    } else if (!e.is_dir && e.kind == "subtitle") {
      all_subs.push_back(e);
      const std::string sstem = file_stem_lower(e.name);
      if (!vstem.empty() && (sstem == vstem || sstem.starts_with(vstem) || vstem.starts_with(sstem))) {
        exact_or_prefix.push_back(e);
      }
    }
  }
  if (!exact_or_prefix.empty()) {
    sort_entries(exact_or_prefix);
    return exact_or_prefix;
  }
  if (video_count <= 2 && all_subs.size() <= 8) {
    sort_entries(all_subs);
    return all_subs;
  }
  return {};
}

struct PendingUiEvent {
  enum class Kind {
    MountsUpdated,
    BrowseResult,
    TestResult,
    StreamReady,
    Osd,
  };
  Kind kind = Kind::Osd;
  std::vector<MountProfile> mounts;
  MountBrowseResult browse;
  MountTestResult test;
  ResolvedMountStream stream;
  std::string osd_text;
};

struct WorkerTask {
  enum class Kind {
    TestConnection,
    Browse,
    PlayEntry,
  };
  Kind kind = Kind::Browse;
  MountProfile profile;
  std::string path;
  std::string request_id;
  bool queue_folder = false;
};

}  // namespace

struct NetworkMountManager::Impl {
  HWND notify_hwnd = nullptr;
  Callbacks callbacks{};

  std::mutex mu;
  std::vector<MountProfile> mounts;
  std::unordered_map<std::string, std::string> alist_tokens;
  std::unordered_map<std::string, bool> smb_connected_shares;

  std::mutex task_mu;
  std::condition_variable task_cv;
  std::deque<WorkerTask> tasks;
  std::thread worker_thread;
  std::atomic<bool> stopping{false};

  std::mutex event_mu;
  std::deque<PendingUiEvent> events;

  void post_event(PendingUiEvent ev) {
    {
      std::lock_guard lk(event_mu);
      events.push_back(std::move(ev));
    }
    if (notify_hwnd) {
      PostMessageW(notify_hwnd, WM_APP_MOUNT_WAKEUP, 0, 0);
    }
  }

  void load_mounts_locked() {
    mounts.clear();
    const auto p = mounts_file_path();
    std::ifstream in(p);
    if (!in) return;
    try {
      nlohmann::json root;
      in >> root;
      if (!root.contains("mounts") || !root["mounts"].is_array()) return;
      for (const auto& item : root["mounts"]) {
        MountProfile m;
        m.id = item.value("id", "");
        m.name = item.value("name", "");
        m.protocol = protocol_from_string(item.value("protocol", "webdav"));
        m.url = item.value("url", "");
        m.base_path = normalize_logical_path(item.value("basePath", "/"));
        m.username = item.value("username", "");
        m.password = item.value("password", "");
        m.token = item.value("token", "");
        m.ignore_tls_errors = item.value("ignoreTls", false);
        m.user_agent = item.value("userAgent", "");
        if (!m.id.empty() && !m.url.empty()) {
          mounts.push_back(std::move(m));
        }
      }
    } catch (...) {
    }
  }

  void save_mounts_locked() {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& m : mounts) {
      arr.push_back({
          {"id", m.id},
          {"name", m.name},
          {"protocol", protocol_to_string(m.protocol)},
          {"url", m.url},
          {"basePath", m.base_path},
          {"username", m.username},
          {"password", m.password},
          {"token", m.token},
          {"ignoreTls", m.ignore_tls_errors},
          {"userAgent", m.user_agent},
      });
    }
    nlohmann::json root{{"mounts", std::move(arr)}};
    const auto path = mounts_file_path();
    const auto tmp = std::filesystem::path(path.wstring() + L".tmp");
    {
      std::ofstream out(tmp, std::ios::trunc);
      if (!out) return;
      out << root.dump(2);
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
  }

  std::optional<MountProfile> find_mount(std::string_view id) {
    std::lock_guard lk(mu);
    for (const auto& m : mounts) {
      if (m.id == id) return m;
    }
    return std::nullopt;
  }

  // -------------------------------------------------------------------------
  // Protocol Backends
  // -------------------------------------------------------------------------

  std::vector<std::string> build_basic_auth_headers(const MountProfile& m) const {
    std::vector<std::string> headers;
    if (!m.username.empty() || !m.password.empty()) {
      headers.push_back("Authorization: Basic " + base64_encode(m.username + ":" + m.password));
    }
    if (!m.user_agent.empty()) {
      headers.push_back("User-Agent: " + m.user_agent);
    }
    return headers;
  }

  Result<std::vector<MountEntry>> list_webdav(const MountProfile& m, std::string_view logical_path) {
    auto parsed = parse_http_url(m.url);
    if (!parsed) return std::unexpected(parsed.error());

    const std::string effective_rel = join_logical_path(m.base_path, logical_path);
    const std::string full_dir_path = join_logical_path(parsed->base_path, effective_rel);
    std::string req_url = parsed->origin + url_encode_path(full_dir_path);
    if (!req_url.ends_with('/')) req_url.push_back('/');

    std::vector<std::string> headers = build_basic_auth_headers(m);
    headers.emplace_back("Depth: 1");
    headers.emplace_back("Content-Type: application/xml; charset=utf-8");

    static constexpr const char* kPropfindBody =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<D:propfind xmlns:D=\"DAV:\">"
        "<D:prop><D:displayname/><D:resourcetype/><D:getcontentlength/><D:getlastmodified/></D:prop>"
        "</D:propfind>";

    auto resp = perform_http_request(
        "PROPFIND", req_url, headers, kPropfindBody, m.ignore_tls_errors, m.username, m.password);
    if (!resp) return std::unexpected(resp.error());

    if (resp->status_code == 401 || resp->status_code == 403) {
      return std::unexpected(std::format("WebDAV authentication failed (HTTP {})", resp->status_code));
    }
    if (resp->status_code == 404) {
      return std::unexpected("Remote directory not found (HTTP 404)");
    }
    if (resp->status_code != 207 && resp->status_code != 200) {
      return std::unexpected(std::format("WebDAV PROPFIND failed (HTTP {})", resp->status_code));
    }

    const std::string self_norm = normalize_logical_path(full_dir_path);
    const std::string root_prefix = normalize_logical_path(join_logical_path(parsed->base_path, m.base_path));
    const auto response_blocks = extract_xml_blocks(resp->body, "response");

    std::vector<MountEntry> entries;
    entries.reserve(response_blocks.size());

    for (const auto block : response_blocks) {
      const auto hrefs = extract_xml_blocks(block, "href");
      if (hrefs.empty()) continue;

      std::string href_str = decode_xml_entities(trim_copy(hrefs[0]));
      href_str = strip_http_origin_from_href(href_str);
      if (const auto q = href_str.find('?'); q != std::string::npos) href_str.resize(q);
      const std::string item_full_path = normalize_logical_path(url_decode(href_str));
      if (item_full_path == self_norm) continue;

      std::string rel_path = item_full_path;
      if (root_prefix != "/") {
        if (item_full_path == root_prefix) {
          rel_path = "/";
        } else if (item_full_path.starts_with(root_prefix + "/")) {
          rel_path = item_full_path.substr(root_prefix.size());
        }
      }
      if (rel_path == "/") continue;

      const auto res_blocks = extract_xml_blocks(block, "resourcetype");
      bool is_dir = false;
      for (const auto rb : res_blocks) {
        if (contains_xml_tag(rb, "collection")) {
          is_dir = true;
          break;
        }
      }
      if (!is_dir && trim_copy(hrefs[0]).ends_with('/')) {
        is_dir = true;
      }

      int64_t size_bytes = 0;
      const auto len_blocks = extract_xml_blocks(block, "getcontentlength");
      if (!len_blocks.empty()) {
        try {
          size_bytes = std::stoll(trim_copy(len_blocks[0]));
        } catch (...) {
        }
      }

      std::string modified;
      const auto mod_blocks = extract_xml_blocks(block, "getlastmodified");
      if (!mod_blocks.empty()) {
        modified = trim_copy(decode_xml_entities(mod_blocks[0]));
      }

      MountEntry entry;
      entry.name = file_name_from_path(rel_path);
      entry.path = normalize_logical_path(rel_path);
      entry.is_dir = is_dir;
      entry.size_bytes = is_dir ? 0 : std::max<int64_t>(0, size_bytes);
      entry.kind = classify_entry(is_dir, entry.name, entry.ext);
      entry.modified = std::move(modified);
      entries.push_back(std::move(entry));
    }

    return entries;
  }

  Result<std::string> ensure_alist_token(const MountProfile& m, const ParsedHttpUrl& parsed, bool force_refresh) {
    if (!m.token.empty()) return m.token;
    if (m.username.empty() && m.password.empty()) return std::string{};

    if (!force_refresh && !m.id.empty()) {
      std::lock_guard lk(mu);
      if (auto it = alist_tokens.find(m.id); it != alist_tokens.end() && !it->second.empty()) {
        return it->second;
      }
    }

    nlohmann::json body{{"username", m.username}, {"password", m.password}};
    std::vector<std::string> headers{"Content-Type: application/json"};
    if (!m.user_agent.empty()) headers.push_back("User-Agent: " + m.user_agent);

    auto resp = perform_http_request(
        "POST", parsed.origin + "/api/auth/login", headers, body.dump(), m.ignore_tls_errors);
    if (!resp) return std::unexpected(resp.error());

    try {
      const auto j = nlohmann::json::parse(resp->body);
      const int code = j.value("code", resp->status_code);
      if (code != 200) {
        return std::unexpected(j.value("message", std::format("AList login failed ({})", code)));
      }
      const std::string tok = j.contains("data") && j["data"].is_object() ? j["data"].value("token", "") : "";
      if (tok.empty()) return std::unexpected("AList login returned empty token");
      if (!m.id.empty()) {
        std::lock_guard lk(mu);
        alist_tokens[m.id] = tok;
      }
      return tok;
    } catch (...) {
      return std::unexpected(std::format("Invalid AList login response (HTTP {})", resp->status_code));
    }
  }

  Result<nlohmann::json> alist_api_post(const MountProfile& m, const ParsedHttpUrl& parsed,
                                        std::string_view endpoint, const nlohmann::json& payload) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      auto tok = ensure_alist_token(m, parsed, attempt > 0);
      if (!tok) return std::unexpected(tok.error());

      std::vector<std::string> headers{"Content-Type: application/json"};
      if (!tok->empty()) headers.push_back("Authorization: " + *tok);
      if (!m.user_agent.empty()) headers.push_back("User-Agent: " + m.user_agent);

      auto resp = perform_http_request(
          "POST", parsed.origin + std::string(endpoint), headers, payload.dump(), m.ignore_tls_errors);
      if (!resp) return std::unexpected(resp.error());

      try {
        auto j = nlohmann::json::parse(resp->body);
        const int code = j.value("code", resp->status_code);
        if ((code == 401 || resp->status_code == 401) && attempt == 0 && m.token.empty() && !m.username.empty()) {
          continue;
        }
        if (code != 200) {
          return std::unexpected(j.value("message", std::format("AList API error ({})", code)));
        }
        return j;
      } catch (...) {
        return std::unexpected(std::format("AList API returned invalid JSON (HTTP {})", resp->status_code));
      }
    }
    return std::unexpected("AList authentication failed");
  }

  Result<std::vector<MountEntry>> list_alist(const MountProfile& m, std::string_view logical_path) {
    auto parsed = parse_http_url(m.url);
    if (!parsed) return std::unexpected(parsed.error());

    const std::string effective_rel = normalize_logical_path(logical_path);
    const std::string api_path = join_logical_path(m.base_path, effective_rel);

    nlohmann::json req{
        {"path", api_path},
        {"password", ""},
        {"page", 1},
        {"per_page", 0},
        {"refresh", false},
    };
    auto res = alist_api_post(m, *parsed, "/api/fs/list", req);
    if (!res) return std::unexpected(res.error());

    std::vector<MountEntry> entries;
    if (res->contains("data") && (*res)["data"].is_object() &&
        (*res)["data"].contains("content") && (*res)["data"]["content"].is_array()) {
      for (const auto& item : (*res)["data"]["content"]) {
        const std::string name = item.value("name", "");
        if (name.empty()) continue;
        const bool is_dir = item.value("is_dir", false);
        MountEntry entry;
        entry.name = name;
        entry.path = join_logical_path(effective_rel, "/" + name);
        entry.is_dir = is_dir;
        entry.size_bytes = is_dir ? 0 : std::max<int64_t>(0, item.value("size", int64_t{0}));
        entry.kind = classify_entry(is_dir, entry.name, entry.ext);
        entry.modified = item.value("modified", "");
        entries.push_back(std::move(entry));
      }
    }
    return entries;
  }

  Result<std::string> resolve_alist_direct_url(const MountProfile& m, const ParsedHttpUrl& parsed,
                                               std::string_view logical_path,
                                               std::vector<std::string>& out_headers,
                                               std::string& out_user_agent) {
    const std::string api_path = join_logical_path(m.base_path, logical_path);
    nlohmann::json req{{"path", api_path}, {"password", ""}};
    auto res = alist_api_post(m, parsed, "/api/fs/get", req);
    if (!res) return std::unexpected(res.error());

    if (!res->contains("data") || !(*res)["data"].is_object()) {
      return std::unexpected("AList returned empty file metadata");
    }
    const auto& data = (*res)["data"];
    std::string raw_url = data.value("raw_url", "");
    const std::string sign = data.value("sign", "");
    if (raw_url.empty()) {
      raw_url = parsed.origin + "/d" + url_encode_path(api_path);
      if (!sign.empty()) {
        raw_url += "?sign=" + url_encode_component(sign);
      }
    }

    if (data.contains("header") && data["header"].is_object()) {
      for (auto it = data["header"].begin(); it != data["header"].end(); ++it) {
        const std::string key = it.key();
        std::string val;
        if (it.value().is_string()) {
          val = it.value().get<std::string>();
        } else if (it.value().is_array() && !it.value().empty() && it.value()[0].is_string()) {
          val = it.value()[0].get<std::string>();
        }
        if (val.empty()) continue;
        if (lower_ascii(key) == "user-agent") {
          out_user_agent = val;
        } else {
          out_headers.push_back(std::format("{}: {}", key, val));
        }
      }
    }
    if (out_user_agent.empty() && !m.user_agent.empty()) {
      out_user_agent = m.user_agent;
    }
    return raw_url;
  }

  Result<std::string> ensure_smb_connected(const MountProfile& m) {
    auto root = normalize_smb_root(m.url);
    if (!root) return std::unexpected(root.error());

    const std::string target = smb_share_connection_target(*root);
    bool already_checked = false;
    {
      std::lock_guard lk(mu);
      already_checked = smb_connected_shares.contains(target);
    }

    if (!already_checked && (!m.username.empty() || !m.password.empty())) {
      const std::wstring wtarget = to_wide(target);
      const std::wstring wuser = to_wide(m.username);
      const std::wstring wpass = to_wide(m.password);

      NETRESOURCEW nr{};
      nr.dwType = RESOURCETYPE_DISK;
      nr.lpRemoteName = const_cast<LPWSTR>(wtarget.c_str());

      const DWORD rc = WNetAddConnection2W(
          &nr,
          m.password.empty() ? nullptr : wpass.c_str(),
          m.username.empty() ? nullptr : wuser.c_str(),
          CONNECT_TEMPORARY);
      if (rc == NO_ERROR || rc == ERROR_ALREADY_ASSIGNED || rc == ERROR_SESSION_CREDENTIAL_CONFLICT) {
        std::lock_guard lk(mu);
        smb_connected_shares[target] = true;
      } else {
        return std::unexpected("SMB connection failed: " + format_win32_error(rc));
      }
    }
    return *root;
  }

  Result<std::vector<MountEntry>> list_smb(const MountProfile& m, std::string_view logical_path) {
    auto root = ensure_smb_connected(m);
    if (!root) return std::unexpected(root.error());

    const std::string effective_rel = normalize_logical_path(logical_path);
    std::string combined = effective_rel;
    if (m.base_path != "/") {
      combined = join_logical_path(m.base_path, effective_rel);
    }
    const std::wstring dir_w = build_unc_full_path(*root, combined);

    std::error_code ec;
    if (!std::filesystem::exists(dir_w, ec) || !std::filesystem::is_directory(dir_w, ec)) {
      if (ec) return std::unexpected("SMB directory unavailable: " + ec.message());
      return std::unexpected("SMB directory does not exist");
    }

    std::vector<MountEntry> entries;
    for (const auto& it :
         std::filesystem::directory_iterator(dir_w, std::filesystem::directory_options::skip_permission_denied, ec)) {
      std::error_code item_ec;
      const bool is_dir = it.is_directory(item_ec);
      const std::string name = to_utf8(it.path().filename().wstring());
      if (name.empty() || name == "." || name == "..") continue;

      MountEntry entry;
      entry.name = name;
      entry.path = join_logical_path(effective_rel, "/" + name);
      entry.is_dir = is_dir;
      entry.size_bytes = is_dir ? 0 : static_cast<int64_t>(it.file_size(item_ec));
      entry.kind = classify_entry(is_dir, entry.name, entry.ext);
      entries.push_back(std::move(entry));
    }
    if (ec && entries.empty()) {
      return std::unexpected("Failed to read SMB directory: " + ec.message());
    }
    return entries;
  }

  Result<std::vector<MountEntry>> list_http_index(const MountProfile& m, std::string_view logical_path) {
    auto parsed = parse_http_url(m.url);
    if (!parsed) return std::unexpected(parsed.error());

    const std::string effective_rel = normalize_logical_path(logical_path);
    const std::string full_dir_path = join_logical_path(parsed->base_path, join_logical_path(m.base_path, effective_rel));
    std::string req_url = parsed->origin + url_encode_path(full_dir_path);
    if (!req_url.ends_with('/')) req_url.push_back('/');

    auto headers = build_basic_auth_headers(m);
    auto resp = perform_http_request("GET", req_url, headers, {}, m.ignore_tls_errors, m.username, m.password);
    if (!resp) return std::unexpected(resp.error());
    if (resp->status_code < 200 || resp->status_code >= 300) {
      return std::unexpected(std::format("HTTP directory failed (HTTP {})", resp->status_code));
    }

    const std::string root_prefix = normalize_logical_path(join_logical_path(parsed->base_path, m.base_path));
    const std::string& html = resp->body;
    std::vector<MountEntry> entries;
    std::unordered_map<std::string, bool> seen;

    size_t pos = 0;
    while (pos < html.size()) {
      const size_t lt = html.find('<', pos);
      if (lt == std::string::npos) break;
      const size_t gt = html.find('>', lt + 1);
      if (gt == std::string::npos) break;

      if (lt + 2 < gt && (html[lt + 1] == 'a' || html[lt + 1] == 'A') &&
          std::isspace(static_cast<unsigned char>(html[lt + 2]))) {
        const std::string_view tag_body(html.data() + lt + 2, gt - (lt + 2));
        std::string href = decode_xml_entities(trim_copy(extract_html_attr(tag_body, "href")));
        pos = gt + 1;
        if (href.empty() || href[0] == '#' || href[0] == '?' || href == "../" || href == "./" || href == "..") {
          continue;
        }
        if (href.starts_with("javascript:") || href.starts_with("mailto:")) continue;

        bool is_dir = href.ends_with('/');
        std::string resolved_full;
        if (href.starts_with("http://") || href.starts_with("https://")) {
          if (!href.starts_with(parsed->origin)) continue;
          resolved_full = strip_http_origin_from_href(href);
        } else if (href.starts_with('/')) {
          resolved_full = href;
        } else {
          resolved_full = join_logical_path(full_dir_path, "/" + href);
        }
        if (const auto q = resolved_full.find('?'); q != std::string::npos) resolved_full.resize(q);
        const std::string norm_full = normalize_logical_path(url_decode(resolved_full));
        if (norm_full == normalize_logical_path(full_dir_path)) continue;

        std::string rel_path = norm_full;
        if (root_prefix != "/") {
          if (!norm_full.starts_with(root_prefix + "/")) continue;
          rel_path = norm_full.substr(root_prefix.size());
        }
        if (rel_path == "/" || seen.contains(rel_path)) continue;
        seen[rel_path] = true;

        MountEntry entry;
        entry.name = file_name_from_path(rel_path);
        entry.path = rel_path;
        entry.is_dir = is_dir;
        entry.kind = classify_entry(is_dir, entry.name, entry.ext);
        entries.push_back(std::move(entry));
      } else {
        pos = gt + 1;
      }
    }
    return entries;
  }

  Result<std::vector<MountEntry>> list_directory_raw(const MountProfile& m, std::string_view logical_path) {
    switch (m.protocol) {
      case MountProtocol::WebDav:
        return list_webdav(m, logical_path);
      case MountProtocol::AList:
        return list_alist(m, logical_path);
      case MountProtocol::Smb:
        return list_smb(m, logical_path);
      case MountProtocol::HttpIndex:
        return list_http_index(m, logical_path);
    }
    return std::unexpected("Unsupported mount protocol");
  }

  Result<ResolvedMountStream> resolve_stream(const MountProfile& m, std::string_view logical_path,
                                             bool queue_folder) {
    const std::string norm_path = normalize_logical_path(logical_path);
    const std::string dir_path = parent_logical_path(norm_path);
    const std::string filename = file_name_from_path(norm_path);

    ResolvedMountStream out;
    out.mount_id = m.id;
    out.mount_name = m.name;
    out.mount_meta = upper_ascii(protocol_to_string(m.protocol));
    out.remote_path = norm_path;
    out.title = filename;
    out.playlist_uri = std::format("pebble-mount://{}?path={}", m.id, url_encode_component(norm_path));
    out.ignore_tls_errors = m.ignore_tls_errors;

    auto dir_res = list_directory_raw(m, dir_path);
    std::vector<MountEntry> dir_entries = dir_res ? std::move(*dir_res) : std::vector<MountEntry>{};
    const auto matched_subs = pick_matching_subtitles(dir_entries, filename);

    if (queue_folder && !dir_entries.empty()) {
      int sub_cnt = 0;
      auto playable = filter_playable_entries(dir_entries, sub_cnt);
      for (const auto& pe : playable) {
        if (!pe.is_dir) {
          out.queue_siblings.push_back(QueuedMountSibling{
              .playlist_uri = std::format("pebble-mount://{}?path={}", m.id, url_encode_component(pe.path)),
              .title = pe.name,
              .meta = pe.ext.empty() ? out.mount_meta : std::format("{} · {}", out.mount_meta, pe.ext),
          });
        }
      }
    }

    if (m.protocol == MountProtocol::Smb) {
      auto root = ensure_smb_connected(m);
      if (!root) return std::unexpected(root.error());
      const std::string combined = (m.base_path != "/") ? join_logical_path(m.base_path, norm_path) : norm_path;
      out.stream_url = to_utf8(build_unc_full_path(*root, combined));
      for (const auto& sub : matched_subs) {
        const std::string sub_combined = (m.base_path != "/") ? join_logical_path(m.base_path, sub.path) : sub.path;
        out.subtitle_urls.push_back(to_utf8(build_unc_full_path(*root, sub_combined)));
      }
      return out;
    }

    auto parsed = parse_http_url(m.url);
    if (!parsed) return std::unexpected(parsed.error());

    if (m.protocol == MountProtocol::AList) {
      auto direct = resolve_alist_direct_url(m, *parsed, norm_path, out.http_headers, out.user_agent);
      if (!direct) return std::unexpected(direct.error());
      out.stream_url = std::move(*direct);
      for (const auto& sub : matched_subs) {
        std::vector<std::string> dummy_hdr;
        std::string dummy_ua;
        if (auto sub_url = resolve_alist_direct_url(m, *parsed, sub.path, dummy_hdr, dummy_ua)) {
          out.subtitle_urls.push_back(std::move(*sub_url));
        }
      }
      return out;
    }

    // WebDAV / HttpIndex
    out.http_headers = build_basic_auth_headers(m);
    out.user_agent = m.user_agent;
    const std::string full_file_path = join_logical_path(parsed->base_path, join_logical_path(m.base_path, norm_path));
    out.stream_url = parsed->origin + url_encode_path(full_file_path);

    for (const auto& sub : matched_subs) {
      const std::string full_sub_path = join_logical_path(parsed->base_path, join_logical_path(m.base_path, sub.path));
      out.subtitle_urls.push_back(parsed->origin + url_encode_path(full_sub_path));
    }
    return out;
  }

  void worker_loop() {
    while (true) {
      WorkerTask task;
      {
        std::unique_lock lk(task_mu);
        task_cv.wait(lk, [this]() { return stopping || !tasks.empty(); });
        if (stopping && tasks.empty()) return;
        task = std::move(tasks.front());
        tasks.pop_front();
      }
      if (stopping) return;

      if (task.kind == WorkerTask::Kind::TestConnection) {
        const auto t0 = std::chrono::steady_clock::now();
        auto res = list_directory_raw(task.profile, "/");
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

        MountTestResult tr;
        tr.request_id = task.request_id;
        tr.latency_ms = ms;
        if (res) {
          tr.ok = true;
          tr.entry_count = static_cast<int>(res->size());
        } else {
          tr.ok = false;
          tr.error = res.error();
        }
        PendingUiEvent ev;
        ev.kind = PendingUiEvent::Kind::TestResult;
        ev.test = std::move(tr);
        post_event(std::move(ev));
      } else if (task.kind == WorkerTask::Kind::Browse) {
        const std::string norm_path = normalize_logical_path(task.path);
        auto res = list_directory_raw(task.profile, norm_path);
        MountBrowseResult br;
        br.request_id = task.request_id;
        br.mount_id = task.profile.id;
        br.path = norm_path;
        if (res) {
          br.ok = true;
          br.entries = filter_playable_entries(*res, br.subtitle_count);
        } else {
          br.ok = false;
          br.error = res.error();
        }
        PendingUiEvent ev;
        ev.kind = PendingUiEvent::Kind::BrowseResult;
        ev.browse = std::move(br);
        post_event(std::move(ev));
      } else if (task.kind == WorkerTask::Kind::PlayEntry) {
        auto res = resolve_stream(task.profile, task.path, task.queue_folder);
        if (res) {
          PendingUiEvent ev;
          ev.kind = PendingUiEvent::Kind::StreamReady;
          ev.stream = std::move(*res);
          post_event(std::move(ev));
        } else {
          PendingUiEvent ev;
          ev.kind = PendingUiEvent::Kind::Osd;
          ev.osd_text = res.error();
          post_event(std::move(ev));
        }
      }
    }
  }
};

NetworkMountManager::NetworkMountManager() : impl_(std::make_unique<Impl>()) {}

NetworkMountManager::~NetworkMountManager() {
  shutdown();
}

Result<> NetworkMountManager::initialize(HWND notify_hwnd, Callbacks callbacks) {
  impl_->notify_hwnd = notify_hwnd;
  impl_->callbacks = std::move(callbacks);
  {
    std::lock_guard lk(impl_->mu);
    impl_->load_mounts_locked();
  }
  impl_->stopping = false;
  impl_->worker_thread = std::thread([this]() { impl_->worker_loop(); });
  return {};
}

void NetworkMountManager::shutdown() {
  if (!impl_) return;
  {
    std::lock_guard lk(impl_->task_mu);
    impl_->stopping = true;
    impl_->tasks.clear();
  }
  impl_->task_cv.notify_all();
  if (impl_->worker_thread.joinable()) {
    impl_->worker_thread.join();
  }
}

void NetworkMountManager::process_events() {
  std::deque<PendingUiEvent> batch;
  {
    std::lock_guard lk(impl_->event_mu);
    batch.swap(impl_->events);
  }
  for (const auto& ev : batch) {
    switch (ev.kind) {
      case PendingUiEvent::Kind::MountsUpdated:
        if (impl_->callbacks.on_mounts_updated) {
          impl_->callbacks.on_mounts_updated(ev.mounts);
        }
        break;
      case PendingUiEvent::Kind::BrowseResult:
        if (impl_->callbacks.on_browse_result) {
          impl_->callbacks.on_browse_result(ev.browse);
        }
        break;
      case PendingUiEvent::Kind::TestResult:
        if (impl_->callbacks.on_test_result) {
          impl_->callbacks.on_test_result(ev.test);
        }
        break;
      case PendingUiEvent::Kind::StreamReady:
        if (impl_->callbacks.on_stream_ready) {
          impl_->callbacks.on_stream_ready(ev.stream);
        }
        break;
      case PendingUiEvent::Kind::Osd:
        if (impl_->callbacks.on_osd) {
          impl_->callbacks.on_osd(ev.osd_text);
        }
        break;
    }
  }
}

std::vector<MountProfile> NetworkMountManager::list_mounts() const {
  std::lock_guard lk(impl_->mu);
  return impl_->mounts;
}

std::string NetworkMountManager::save_mount(MountProfile profile) {
  profile.name = trim_copy(profile.name);
  profile.url = trim_copy(profile.url);
  profile.base_path = normalize_logical_path(profile.base_path);
  if (profile.name.empty()) {
    profile.name = profile.url;
  }
  if (profile.id.empty()) {
    profile.id = random_id();
  }

  std::vector<MountProfile> snapshot;
  {
    std::lock_guard lk(impl_->mu);
    impl_->alist_tokens.erase(profile.id);
    bool updated = false;
    for (auto& existing : impl_->mounts) {
      if (existing.id == profile.id) {
        existing = profile;
        updated = true;
        break;
      }
    }
    if (!updated) {
      impl_->mounts.push_back(profile);
    }
    impl_->save_mounts_locked();
    snapshot = impl_->mounts;
  }

  PendingUiEvent ev;
  ev.kind = PendingUiEvent::Kind::MountsUpdated;
  ev.mounts = std::move(snapshot);
  impl_->post_event(std::move(ev));
  return profile.id;
}

void NetworkMountManager::delete_mount(std::string_view mount_id) {
  std::vector<MountProfile> snapshot;
  {
    std::lock_guard lk(impl_->mu);
    impl_->alist_tokens.erase(std::string(mount_id));
    std::erase_if(impl_->mounts, [mount_id](const MountProfile& m) { return m.id == mount_id; });
    impl_->save_mounts_locked();
    snapshot = impl_->mounts;
  }
  PendingUiEvent ev;
  ev.kind = PendingUiEvent::Kind::MountsUpdated;
  ev.mounts = std::move(snapshot);
  impl_->post_event(std::move(ev));
}

void NetworkMountManager::test_connection(MountProfile profile, std::string request_id) {
  profile.base_path = normalize_logical_path(profile.base_path);
  {
    std::lock_guard lk(impl_->task_mu);
    impl_->tasks.push_back(WorkerTask{
        .kind = WorkerTask::Kind::TestConnection,
        .profile = std::move(profile),
        .path = "/",
        .request_id = std::move(request_id),
    });
  }
  impl_->task_cv.notify_one();
}

void NetworkMountManager::browse(std::string_view mount_id, std::string_view path, std::string request_id) {
  auto m = impl_->find_mount(mount_id);
  if (!m) {
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::BrowseResult;
    ev.browse = MountBrowseResult{
        .request_id = std::move(request_id),
        .mount_id = std::string(mount_id),
        .path = normalize_logical_path(path),
        .ok = false,
        .error = "Mount profile not found",
    };
    impl_->post_event(std::move(ev));
    return;
  }
  {
    std::lock_guard lk(impl_->task_mu);
    impl_->tasks.push_back(WorkerTask{
        .kind = WorkerTask::Kind::Browse,
        .profile = std::move(*m),
        .path = std::string(path),
        .request_id = std::move(request_id),
    });
  }
  impl_->task_cv.notify_one();
}

void NetworkMountManager::play_entry(std::string_view mount_id, std::string_view path, bool queue_folder) {
  auto m = impl_->find_mount(mount_id);
  if (!m) {
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::Osd;
    ev.osd_text = "Mount profile not found";
    impl_->post_event(std::move(ev));
    return;
  }
  {
    std::lock_guard lk(impl_->task_mu);
    impl_->tasks.push_back(WorkerTask{
        .kind = WorkerTask::Kind::PlayEntry,
        .profile = std::move(*m),
        .path = std::string(path),
        .queue_folder = queue_folder,
    });
  }
  impl_->task_cv.notify_one();
}

void NetworkMountManager::resolve_mount_uri(std::string_view mount_uri) {
  // pebble-mount://<mount_id>?path=<encoded_path>
  if (!is_mount_uri(mount_uri)) return;
  const std::string_view rest = mount_uri.substr(15);  // after "pebble-mount://"
  const size_t q = rest.find('?');
  const std::string_view mount_id = (q == std::string_view::npos) ? rest : rest.substr(0, q);
  std::string path = "/";
  if (q != std::string_view::npos) {
    const std::string_view query = rest.substr(q + 1);
    const size_t p_pos = query.find("path=");
    if (p_pos != std::string_view::npos) {
      std::string_view val = query.substr(p_pos + 5);
      if (const auto amp = val.find('&'); amp != std::string_view::npos) {
        val = val.substr(0, amp);
      }
      path = url_decode(val);
    }
  }
  play_entry(mount_id, path, false);
}

bool NetworkMountManager::is_mount_uri(std::string_view uri) {
  return uri.size() > 15 && _strnicmp(uri.data(), "pebble-mount://", 15) == 0;
}

std::string NetworkMountManager::protocol_to_string(MountProtocol proto) {
  switch (proto) {
    case MountProtocol::WebDav:
      return "webdav";
    case MountProtocol::AList:
      return "alist";
    case MountProtocol::Smb:
      return "smb";
    case MountProtocol::HttpIndex:
      return "http";
  }
  return "webdav";
}

MountProtocol NetworkMountManager::protocol_from_string(std::string_view s) {
  const std::string low = lower_ascii(s);
  if (low == "alist" || low == "openlist") return MountProtocol::AList;
  if (low == "smb" || low == "unc") return MountProtocol::Smb;
  if (low == "http" || low == "http_index") return MountProtocol::HttpIndex;
  return MountProtocol::WebDav;
}

}  // namespace pebble
