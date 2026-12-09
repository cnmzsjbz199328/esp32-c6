// MAPK v1 package format and manifest rules (see Desk/docs/03_PACKAGE_AND_CATALOG.md).
//
//   0   "MAPK"
//   4   u16 LE format version (= 1)
//   6   u16 LE flags (= 0)
//   8   u32 LE manifest length (1..4096)
//   12  manifest JSON (UTF-8)
//   ..  file payloads, concatenated in manifest "files" order
//   end 32-byte SHA-256 of every preceding byte
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace desk {

constexpr uint32_t kPkgMax = 256 * 1024;
constexpr uint32_t kManifestMax = 4096;
constexpr int kPkgFilesMax = 16;
constexpr uint32_t kPkgFileMax = 128 * 1024;
constexpr uint32_t kPkgHeader = 12;
constexpr int kAppsMax = 24;
constexpr int kHostApi = 2;

enum : uint32_t { kCapLed = 1u << 0 };

struct PkgFile {
    char path[65];
    uint32_t size;
    uint8_t sha[32];
};

struct Manifest {
    char id[41];
    char name[17];
    char version[16];
    uint32_t vnum;  // major*1e6 + minor*1e3 + patch
    int api;
    char entry[65];
    char category[8];  // "game" | "tool"
    uint32_t caps;
    uint32_t mem_kb;
    uint32_t storage_kb;
    char icon[65];  // optional R565 32x32 file in the package
    uint16_t color;  // tile colour (RGB565)
    char desc[81];
    char author[33];  // informational only, never trusted
    int file_count;
    PkgFile files[kPkgFilesMax];
    uint32_t payload_bytes;  // sum of file sizes
};

// Parses and validates a manifest. On failure writes a short reason to err.
bool parseManifest(const char *json, size_t len, Manifest *out, char *err, size_t errlen);
bool parseVersion(const char *s, uint32_t *vnum);
// Header check for the first 12 bytes; returns manifest length or 0.
uint32_t parseHeader(const uint8_t *hdr, char *err, size_t errlen);

}  // namespace desk
