// Integrity helpers (spec Solver 49 / 50, F23): CRC32C (Castagnoli) and base64, header-only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace oc {

inline uint32_t crc32c(const uint8_t* p, size_t n, uint32_t crc = 0) {
  static uint32_t T[256]; static bool init = false;
  if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0x82F63B78u : c >> 1; T[i] = c; } init = true; }
  crc = ~crc; for (size_t i = 0; i < n; i++) crc = T[(crc ^ p[i]) & 0xFF] ^ (crc >> 8); return ~crc;
}

inline std::string base64Encode(const uint8_t* d, size_t n) {
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";   // URL-safe, no padding: fits a share link
  std::string o; o.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    o += A[v >> 18 & 63]; o += A[v >> 12 & 63]; if (i + 1 < n) o += A[v >> 6 & 63]; if (i + 2 < n) o += A[v & 63];
  }
  return o;
}
inline bool base64Decode(const std::string& s, std::vector<uint8_t>& out) {
  out.clear(); uint32_t acc = 0; int bits = 0;
  for (char c : s) {
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A'; else if (c >= 'a' && c <= 'z') v = c - 'a' + 26; else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '-' || c == '+') v = 62; else if (c == '_' || c == '/') v = 63; else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue; else return false;
    acc = acc << 6 | (uint32_t)v; bits += 6; if (bits >= 8) { bits -= 8; out.push_back((uint8_t)(acc >> bits & 0xFF)); }
  }
  return true;
}

}  // namespace oc
