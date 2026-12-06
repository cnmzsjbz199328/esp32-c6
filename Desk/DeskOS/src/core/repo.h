// App repository on a POSIX-like file system (LittleFS via VFS on the device,
// a temp directory in host tests).
//
//   <root>/apps/<id>/        program files + ".manifest" (raw manifest) + ".meta"
//   <root>/data/<id>/        private app data (kept across updates)
//   <root>/staging/          extraction area, "<id>.new" / "<id>.old" / "<id>.del"
//   <root>/tmp/in.mapk       package being received
//   <root>/sys/journal       "install <id>" | "uninstall <id> keep|purge" while a switch is in progress
//
// Install = receive to tmp -> verify -> extract to staging -> journal ->
// rename old aside -> rename new in -> drop old -> drop journal. LittleFS
// renames are atomic, so after a power cut recover() either finishes the
// switch or puts the old version back.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "pkg.h"
#include "sha256.h"

namespace desk {

enum class InstErr : uint8_t {
    None,
    TooLarge,   // more than kPkgMax bytes
    Header,     // bad magic / format / manifest length
    Manifest,   // manifest invalid
    Truncated,  // fewer bytes than the manifest promises (interrupted upload)
    Trailing,   // more bytes than the manifest promises
    Hash,       // package trailer SHA-256 mismatch
    FileHash,   // a file's SHA-256 mismatch
    Expected,   // package SHA-256 differs from the (signed) catalog entry
    Api,        // needs a newer host API
    Downgrade,  // older than the installed version
    TooMany,    // kAppsMax apps installed
    Space,      // not enough free space
    Busy,       // app could not be stopped / another install running
    Io,         // file system error
    Aborted,    // caller aborted (connection dropped)
};
const char *instErrName(InstErr e);

struct AppMeta {
    char source[24];   // "local" | "builtin" | "catalog"
    char sha[65];      // SHA-256 of the whole package file
    uint32_t pkg_size;
};

using FreeBytesFn = uint64_t (*)(void *ctx);
using BeforeCommitFn = bool (*)(const char *id, void *ctx);

class Installer {
public:
    explicit Installer(const char *root);
    ~Installer();
    void setFreeFn(FreeBytesFn fn, void *ctx) { free_fn_ = fn, free_ctx_ = ctx; }
    void setBeforeCommit(BeforeCommitFn fn, void *ctx) { commit_fn_ = fn, commit_ctx_ = ctx; }

    // expect_sha: SHA-256 of the whole package from a verified catalog, or null.
    bool begin(const char *source, const uint8_t *expect_sha = nullptr, bool allow_downgrade = false);
    bool write(const void *data, size_t n);
    bool finish();
    void abort(InstErr e, const char *why);

    InstErr code() const { return code_; }
    const char *error() const { return err_; }
    const Manifest &manifest() const { return m_; }
    bool replaced() const { return replaced_; }
    const char *oldVersion() const { return old_version_; }
    uint32_t received() const { return got_; }
    bool active() const { return tmp_ != nullptr; }

    // Fault injection for tests: fail after step N of the commit
    // (1 = extracted, 2 = old version moved aside, 3 = new version moved in).
    int fail_after_step = 0;

private:
    bool fail(InstErr e, const char *fmt, ...);
    bool consume(const uint8_t *p, size_t n);
    bool extract(const char *dir);
    bool commit();

    char root_[64];
    FILE *tmp_ = nullptr;
    Sha256 body_sha_, all_sha_;
    uint8_t *head_ = nullptr;  // header + manifest, kPkgHeader + kManifestMax bytes
    uint32_t head_len_ = 0, mlen_ = 0;
    uint32_t got_ = 0, total_ = 0;  // total_ = 0 until the manifest is parsed
    uint8_t trailer_[32];
    bool parsed_ = false;
    bool allow_downgrade_ = false;
    bool have_expect_ = false;
    uint8_t expect_[32];
    char source_[24];
    Manifest m_ = {};
    InstErr code_ = InstErr::None;
    char err_[160] = {};
    bool replaced_ = false;
    char old_version_[16] = {};
    FreeBytesFn free_fn_ = nullptr;
    void *free_ctx_ = nullptr;
    BeforeCommitFn commit_fn_ = nullptr;
    void *commit_ctx_ = nullptr;
};

// ---- repository helpers (all paths are relative to root) ----
bool repoInitDirs(const char *root);
// Finishes or rolls back an interrupted switch and clears staging/ and tmp/.
// Writes a one-line summary to log (may be empty).
void repoRecover(const char *root, char *log, size_t loglen);
bool repoUninstall(const char *root, const char *id, bool keep_data, BeforeCommitFn stop, void *ctx, char *err,
                   size_t errlen);
bool repoLoad(const char *root, const char *id, Manifest *m, AppMeta *meta);
// Fills ids (each 41 bytes) with installed app ids; returns count.
int repoList(const char *root, char (*ids)[41], int max);
bool repoInstalled(const char *root, const char *id);
uint64_t dirBytes(const char *path);
bool rmTree(const char *path);
// Appends an error line to <root>/sys/err_<id>.txt keeping the last 8 lines.
void repoLogError(const char *root, const char *id, const char *line);
// Reads the error log (up to cap bytes, NUL-terminated); returns length.
size_t repoReadErrors(const char *root, const char *id, char *out, size_t cap);

}  // namespace desk
