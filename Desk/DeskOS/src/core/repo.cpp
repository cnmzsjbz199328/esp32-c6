#include "repo.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "paths.h"

namespace desk {

namespace {

constexpr size_t kCopyBuf = 2048;
constexpr uint32_t kBlock = 4096;

bool isDir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}
bool exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

bool mkdirs(const char *path) {
    char buf[200];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (!isDir(buf) && mkdir(buf, 0775) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    return isDir(buf) || mkdir(buf, 0775) == 0 || errno == EEXIST;
}

bool writeText(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const size_t n = strlen(text);
    const bool ok = fwrite(text, 1, n, f) == n && fflush(f) == 0;
    return (fclose(f) == 0) && ok;
}

size_t readText(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (cap) out[0] = '\0';
        return 0;
    }
    const size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    return n;
}

uint32_t roundBlock(uint32_t n) { return ((n + kBlock - 1) / kBlock) * kBlock; }

}  // namespace

const char *instErrName(InstErr e) {
    switch (e) {
        case InstErr::None: return "ok";
        case InstErr::TooLarge: return "too_large";
        case InstErr::Header: return "bad_header";
        case InstErr::Manifest: return "bad_manifest";
        case InstErr::Truncated: return "truncated";
        case InstErr::Trailing: return "trailing_data";
        case InstErr::Hash: return "checksum";
        case InstErr::FileHash: return "file_checksum";
        case InstErr::Expected: return "catalog_hash";
        case InstErr::Api: return "incompatible_api";
        case InstErr::Downgrade: return "downgrade";
        case InstErr::TooMany: return "too_many_apps";
        case InstErr::Space: return "no_space";
        case InstErr::Busy: return "busy";
        case InstErr::Io: return "io";
        case InstErr::Aborted: return "aborted";
    }
    return "?";
}

Installer::Installer(const char *root) { snprintf(root_, sizeof(root_), "%s", root); }

Installer::~Installer() {
    if (tmp_) abort(InstErr::Aborted, "installer destroyed");
    free(head_);
}

bool Installer::fail(InstErr e, const char *fmt, ...) {
    code_ = e;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err_, sizeof(err_), fmt, ap);
    va_end(ap);
    if (tmp_) {
        fclose(tmp_);
        tmp_ = nullptr;
    }
    char p[96];
    snprintf(p, sizeof(p), "%s/tmp/in.mapk", root_);
    remove(p);
    return false;
}

void Installer::abort(InstErr e, const char *why) { fail(e, "%s", why); }

bool Installer::begin(const char *source, const uint8_t *expect_sha, bool allow_downgrade) {
    if (tmp_) return fail(InstErr::Busy, "another install is in progress");
    code_ = InstErr::None;
    err_[0] = '\0';
    got_ = total_ = head_len_ = mlen_ = 0;
    parsed_ = replaced_ = false;
    old_version_[0] = '\0';
    memset(&m_, 0, sizeof(m_));  // results must never expose stale/uninitialised fields
    body_sha_.reset();
    all_sha_.reset();
    allow_downgrade_ = allow_downgrade;
    have_expect_ = expect_sha != nullptr;
    if (have_expect_) memcpy(expect_, expect_sha, 32);
    snprintf(source_, sizeof(source_), "%s", source ? source : "local");
    if (!head_) head_ = static_cast<uint8_t *>(malloc(kPkgHeader + kManifestMax));
    if (!head_) return fail(InstErr::Io, "out of memory");
    char p[96];
    snprintf(p, sizeof(p), "%s/tmp", root_);
    mkdirs(p);
    snprintf(p, sizeof(p), "%s/tmp/in.mapk", root_);
    tmp_ = fopen(p, "wb");
    if (!tmp_) return fail(InstErr::Io, "cannot create %s", p);
    return true;
}

// Hashes the body (everything before the 32-byte trailer) and keeps the trailer.
bool Installer::consume(const uint8_t *p, size_t n) {
    // got_ already counts these bytes; position of p[0] is got_ - n.
    uint32_t pos = got_ - (uint32_t)n;
    const uint32_t body_end = total_ - 32;
    for (size_t i = 0; i < n;) {
        if (pos < body_end) {
            const size_t take = (body_end - pos < n - i) ? body_end - pos : n - i;
            body_sha_.update(p + i, take);
            i += take, pos += (uint32_t)take;
        } else {
            const size_t take = n - i;
            memcpy(trailer_ + (pos - body_end), p + i, take);  // bounded by total_ check
            i += take, pos += (uint32_t)take;
        }
    }
    return true;
}

bool Installer::write(const void *data, size_t n) {
    if (!tmp_) return false;
    const uint8_t *p = static_cast<const uint8_t *>(data);
    if ((uint64_t)got_ + n > kPkgMax) return fail(InstErr::TooLarge, "package larger than %u bytes", (unsigned)kPkgMax);
    if (parsed_ && (uint64_t)got_ + n > total_) return fail(InstErr::Trailing, "more data than the manifest declares");
    if (fwrite(p, 1, n, tmp_) != n) return fail(InstErr::Space, "write failed (file system full?)");
    all_sha_.update(p, n);
    got_ += (uint32_t)n;
    if (parsed_) return consume(p, n);

    // Still collecting header + manifest.
    size_t i = 0;
    while (i < n && !parsed_) {
        const uint32_t want = (head_len_ < kPkgHeader) ? kPkgHeader : kPkgHeader + mlen_;
        const size_t take = (want - head_len_ < n - i) ? want - head_len_ : n - i;
        memcpy(head_ + head_len_, p + i, take);
        head_len_ += (uint32_t)take;
        i += take;
        if (head_len_ == kPkgHeader && mlen_ == 0) {
            char e[96];
            mlen_ = parseHeader(head_, e, sizeof(e));
            if (!mlen_) return fail(InstErr::Header, "%s", e);
        } else if (mlen_ && head_len_ == kPkgHeader + mlen_) {
            char e[120];
            if (!parseManifest(reinterpret_cast<const char *>(head_ + kPkgHeader), mlen_, &m_, e, sizeof(e)))
                return fail(InstErr::Manifest, "%s", e);
            total_ = kPkgHeader + mlen_ + m_.payload_bytes + 32;
            parsed_ = true;
            body_sha_.update(head_, head_len_);
            if (got_ > total_) return fail(InstErr::Trailing, "more data than the manifest declares");
            if (i < n) consume(p + i, n - i);  // rest of this chunk is payload
        }
    }
    return true;
}

bool Installer::extract(const char *dir) {
    char path[200];
    snprintf(path, sizeof(path), "%s/tmp/in.mapk", root_);
    FILE *in = fopen(path, "rb");
    if (!in) return fail(InstErr::Io, "cannot reopen package");
    uint8_t *buf = static_cast<uint8_t *>(malloc(kCopyBuf));
    if (!buf) {
        fclose(in);
        return fail(InstErr::Io, "out of memory");
    }
    bool ok = fseek(in, (long)(kPkgHeader + mlen_), SEEK_SET) == 0;
    for (int i = 0; ok && i < m_.file_count; ++i) {
        const PkgFile &pf = m_.files[i];
        snprintf(path, sizeof(path), "%s/%s", dir, pf.path);
        char *slash = strrchr(path, '/');
        *slash = '\0';
        if (!mkdirs(path)) {
            ok = fail(InstErr::Io, "mkdir failed for %s", pf.path);
            break;
        }
        *slash = '/';
        FILE *out = fopen(path, "wb");
        if (!out) {
            ok = fail(InstErr::Io, "cannot create %s", pf.path);
            break;
        }
        Sha256 h;
        uint32_t left = pf.size;
        while (left && ok) {
            const size_t take = left < kCopyBuf ? left : kCopyBuf;
            if (fread(buf, 1, take, in) != take) ok = fail(InstErr::Truncated, "package truncated in %s", pf.path);
            else if (fwrite(buf, 1, take, out) != take) ok = fail(InstErr::Space, "write failed for %s", pf.path);
            else h.update(buf, take);
            left -= (uint32_t)take;
        }
        if (fclose(out) != 0 && ok) ok = fail(InstErr::Space, "close failed for %s", pf.path);
        if (!ok) break;
        uint8_t got[32];
        h.finish(got);
        if (memcmp(got, pf.sha, 32) != 0) ok = fail(InstErr::FileHash, "checksum mismatch in %s", pf.path);
    }
    fclose(in);
    free(buf);
    if (!ok) return false;
    // raw manifest + meta
    snprintf(path, sizeof(path), "%s/.manifest", dir);
    FILE *mf = fopen(path, "wb");
    if (!mf || fwrite(head_ + kPkgHeader, 1, mlen_, mf) != mlen_) {
        if (mf) fclose(mf);
        return fail(InstErr::Space, "cannot write manifest");
    }
    if (fclose(mf) != 0) return fail(InstErr::Space, "cannot write manifest");
    uint8_t all[32];
    all_sha_.finish(all);
    char hex[65];
    toHex(all, 32, hex);
    char meta[160];
    snprintf(meta, sizeof(meta), "source=%s\nsha256=%s\nsize=%u\n", source_, hex, (unsigned)got_);
    snprintf(path, sizeof(path), "%s/.meta", dir);
    if (!writeText(path, meta)) return fail(InstErr::Space, "cannot write meta");
    return true;
}

bool Installer::commit() {
    char app[128], neu[128], old[128], jr[128];
    snprintf(app, sizeof(app), "%s/apps/%s", root_, m_.id);
    snprintf(neu, sizeof(neu), "%s/staging/%s.new", root_, m_.id);
    snprintf(old, sizeof(old), "%s/staging/%s.old", root_, m_.id);
    snprintf(jr, sizeof(jr), "%s/sys/journal", root_);
    char line[80];
    snprintf(line, sizeof(line), "install %s\n", m_.id);
    if (!writeText(jr, line)) return fail(InstErr::Io, "cannot write journal");
    rmTree(old);
    const bool had = isDir(app);
    if (had && rename(app, old) != 0) {
        remove(jr);
        return fail(InstErr::Io, "cannot move old version aside");
    }
    if (fail_after_step == 2) return fail(InstErr::Io, "injected failure after step 2");
    if (rename(neu, app) != 0) {
        if (had) rename(old, app);  // put the old version back
        remove(jr);
        return fail(InstErr::Io, "cannot move new version in");
    }
    if (fail_after_step == 3) return fail(InstErr::Io, "injected failure after step 3");
    rmTree(old);
    remove(jr);
    return true;
}

bool Installer::finish() {
    if (!tmp_) return false;
    const bool flush_ok = fflush(tmp_) == 0;
    fclose(tmp_);
    tmp_ = nullptr;
    if (!flush_ok) return fail(InstErr::Space, "write failed (file system full?)");
    if (!parsed_ || got_ < total_)
        return fail(InstErr::Truncated, "package truncated (%u of %u bytes)", (unsigned)got_, (unsigned)total_);
    uint8_t body[32];
    body_sha_.finish(body);
    if (memcmp(body, trailer_, 32) != 0) return fail(InstErr::Hash, "package checksum mismatch");
    if (have_expect_) {
        Sha256 copy = all_sha_;
        uint8_t all[32];
        copy.finish(all);
        if (memcmp(all, expect_, 32) != 0) return fail(InstErr::Expected, "package does not match the catalog hash");
    }
    if (m_.api > kHostApi)
        return fail(InstErr::Api, "needs API %d, this device supports API %d", m_.api, kHostApi);

    Manifest old;
    AppMeta om;
    const bool installed = repoLoad(root_, m_.id, &old, &om);
    if (installed) {
        snprintf(old_version_, sizeof(old_version_), "%s", old.version);
        if (m_.vnum < old.vnum && !allow_downgrade_)
            return fail(InstErr::Downgrade, "version %s is older than installed %s", m_.version, old.version);
    } else {
        char ids[kAppsMax][41];
        if (repoList(root_, ids, kAppsMax) >= kAppsMax)
            return fail(InstErr::TooMany, "at most %d apps can be installed", kAppsMax);
    }
    if (free_fn_) {
        uint64_t need = 3 * kBlock + 16 * 1024;  // dir + .manifest + .meta + reserve
        for (int i = 0; i < m_.file_count; ++i) need += roundBlock(m_.files[i].size) + kBlock / 4;
        const uint64_t have = free_fn_(free_ctx_);
        if (have < need)
            return fail(InstErr::Space, "not enough space: need %u KB, %u KB free", (unsigned)(need / 1024),
                        (unsigned)(have / 1024));
    }

    char neu[128];
    snprintf(neu, sizeof(neu), "%s/staging/%s.new", root_, m_.id);
    rmTree(neu);
    if (!mkdirs(neu)) return fail(InstErr::Io, "cannot create staging dir");
    if (!extract(neu)) {
        rmTree(neu);
        return false;
    }
    if (fail_after_step == 1) {
        rmTree(neu);
        return fail(InstErr::Io, "injected failure after step 1");
    }
    if (commit_fn_ && !commit_fn_(m_.id, commit_ctx_)) {
        rmTree(neu);
        return fail(InstErr::Busy, "app is running and could not be stopped");
    }
    if (!commit()) {
        rmTree(neu);
        return false;
    }
    char p[128];
    snprintf(p, sizeof(p), "%s/data/%s", root_, m_.id);
    mkdirs(p);
    snprintf(p, sizeof(p), "%s/tmp/in.mapk", root_);
    remove(p);
    replaced_ = installed;
    return true;
}

// ---------------------------------------------------------------- helpers

bool rmTree(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return remove(path) == 0;
    DIR *d = opendir(path);
    if (!d) return false;
    struct dirent *e;
    char child[256];
    bool ok = true;
    while ((e = readdir(d)) != nullptr) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(child, sizeof(child), "%.150s/%.64s", path, e->d_name);
        ok = rmTree(child) && ok;
    }
    closedir(d);
    return rmdir(path) == 0 && ok;
}

uint64_t dirBytes(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return (uint64_t)st.st_size;
    DIR *d = opendir(path);
    if (!d) return 0;
    uint64_t total = 0;
    struct dirent *e;
    char child[256];
    while ((e = readdir(d)) != nullptr) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(child, sizeof(child), "%.150s/%.64s", path, e->d_name);
        total += dirBytes(child);
    }
    closedir(d);
    return total;
}

bool repoInitDirs(const char *root) {
    static const char *const kDirs[] = {"apps", "data", "staging", "tmp", "sys"};
    char p[96];
    bool ok = true;
    for (const char *d : kDirs) {
        snprintf(p, sizeof(p), "%s/%s", root, d);
        ok = mkdirs(p) && ok;
    }
    return ok;
}

static void clearDir(const char *root, const char *sub) {
    char p[96];
    snprintf(p, sizeof(p), "%s/%s", root, sub);
    DIR *d = opendir(p);
    if (!d) return;
    struct dirent *e;
    char child[200];
    while ((e = readdir(d)) != nullptr) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(child, sizeof(child), "%.100s/%.64s", p, e->d_name);
        rmTree(child);
    }
    closedir(d);
}

void repoRecover(const char *root, char *log, size_t loglen) {
    if (loglen) log[0] = '\0';
    char jr[96], text[96];
    snprintf(jr, sizeof(jr), "%s/sys/journal", root);
    if (readText(jr, text, sizeof(text)) > 0) {
        char op[16] = {}, id[48] = {}, mode[8] = {};
        sscanf(text, "%15s %47s %7s", op, id, mode);
        char app[128], old[128], del[128], data[128];
        snprintf(app, sizeof(app), "%s/apps/%s", root, id);
        snprintf(old, sizeof(old), "%s/staging/%s.old", root, id);
        snprintf(del, sizeof(del), "%s/staging/%s.del", root, id);
        snprintf(data, sizeof(data), "%s/data/%s", root, id);
        if (validAppId(id) && strcmp(op, "install") == 0) {
            if (isDir(app)) {
                snprintf(log, loglen, "install %s: switch had completed, old copy removed", id);
            } else if (isDir(old)) {
                rename(old, app);
                snprintf(log, loglen, "install %s: interrupted, previous version restored", id);
            } else {
                snprintf(log, loglen, "install %s: interrupted before any switch", id);
            }
        } else if (validAppId(id) && strcmp(op, "uninstall") == 0) {
            if (!isDir(app)) {
                rmTree(del);
                if (strcmp(mode, "purge") == 0) rmTree(data);
                snprintf(log, loglen, "uninstall %s: completed after restart", id);
            } else {
                snprintf(log, loglen, "uninstall %s: interrupted before removal, app kept", id);
            }
        } else {
            snprintf(log, loglen, "journal ignored: '%s'", text);
        }
        remove(jr);
    }
    clearDir(root, "staging");
    clearDir(root, "tmp");
}

bool repoUninstall(const char *root, const char *id, bool keep_data, BeforeCommitFn stop, void *ctx, char *err,
                   size_t errlen) {
    if (!validAppId(id)) {
        snprintf(err, errlen, "invalid app id");
        return false;
    }
    char app[128], del[128], jr[96], data[128], line[80];
    snprintf(app, sizeof(app), "%s/apps/%s", root, id);
    snprintf(del, sizeof(del), "%s/staging/%s.del", root, id);
    snprintf(jr, sizeof(jr), "%s/sys/journal", root);
    snprintf(data, sizeof(data), "%s/data/%s", root, id);
    if (!isDir(app)) {
        snprintf(err, errlen, "app '%s' is not installed", id);
        return false;
    }
    if (stop && !stop(id, ctx)) {
        snprintf(err, errlen, "app is running and could not be stopped");
        return false;
    }
    snprintf(line, sizeof(line), "uninstall %s %s\n", id, keep_data ? "keep" : "purge");
    if (!writeText(jr, line)) {
        snprintf(err, errlen, "cannot write journal");
        return false;
    }
    rmTree(del);
    if (rename(app, del) != 0) {
        remove(jr);
        snprintf(err, errlen, "cannot remove app directory");
        return false;
    }
    rmTree(del);
    if (!keep_data) rmTree(data);
    char elog[128];
    snprintf(elog, sizeof(elog), "%s/sys/err_%s.txt", root, id);
    remove(elog);
    remove(jr);
    return true;
}

bool repoInstalled(const char *root, const char *id) {
    char p[128];
    snprintf(p, sizeof(p), "%s/apps/%s/.manifest", root, id);
    return exists(p);
}

bool repoLoad(const char *root, const char *id, Manifest *m, AppMeta *meta) {
    if (!validAppId(id)) return false;
    char p[128];
    snprintf(p, sizeof(p), "%s/apps/%s/.manifest", root, id);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    char *buf = static_cast<char *>(malloc(kManifestMax + 1));
    if (!buf) {
        fclose(f);
        return false;
    }
    const size_t n = fread(buf, 1, kManifestMax + 1, f);
    fclose(f);
    char e[96];
    const bool ok = n <= kManifestMax && parseManifest(buf, n, m, e, sizeof(e)) && strcmp(m->id, id) == 0;
    free(buf);
    if (!ok) return false;
    if (meta) {
        memset(meta, 0, sizeof(*meta));
        char text[200];
        snprintf(p, sizeof(p), "%s/apps/%s/.meta", root, id);
        readText(p, text, sizeof(text));
        const char *s = strstr(text, "source=");
        if (s) sscanf(s + 7, "%23[^\n]", meta->source);
        s = strstr(text, "sha256=");
        if (s) sscanf(s + 7, "%64[0-9a-f]", meta->sha);
        s = strstr(text, "size=");
        if (s) meta->pkg_size = (uint32_t)strtoul(s + 5, nullptr, 10);
    }
    return true;
}

int repoList(const char *root, char (*ids)[41], int max) {
    char p[96];
    snprintf(p, sizeof(p), "%s/apps", root);
    DIR *d = opendir(p);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != nullptr && n < max) {
        if (!validAppId(e->d_name)) continue;
        if (!repoInstalled(root, e->d_name)) continue;
        snprintf(ids[n++], 41, "%.40s", e->d_name);  // validAppId: <= 40
    }
    closedir(d);
    // stable order: insertion sort by id
    for (int i = 1; i < n; ++i)
        for (int k = i; k > 0 && strcmp(ids[k - 1], ids[k]) > 0; --k) {
            char t[41];
            memcpy(t, ids[k], 41), memcpy(ids[k], ids[k - 1], 41), memcpy(ids[k - 1], t, 41);
        }
    return n;
}

void repoLogError(const char *root, const char *id, const char *line) {
    if (!validAppId(id)) return;
    char p[128];
    snprintf(p, sizeof(p), "%s/sys/err_%s.txt", root, id);
    char *buf = static_cast<char *>(malloc(2048));
    if (!buf) return;
    size_t n = readText(p, buf, 2048);
    // keep the last 7 lines, then append
    int lines = 0;
    for (size_t i = 0; i < n; ++i)
        if (buf[i] == '\n') ++lines;
    char *start = buf;
    while (lines > 7 && *start) {  // drop oldest until at most 7 remain
        char *nl = strchr(start, '\n');
        if (!nl) break;
        start = nl + 1;
        --lines;
    }
    FILE *f = fopen(p, "wb");
    if (f) {
        fputs(start, f);
        char clean[200];
        size_t k = 0;
        for (const char *s = line; *s && k < sizeof(clean) - 1; ++s) clean[k++] = (*s == '\n') ? ' ' : *s;
        clean[k] = '\0';
        fprintf(f, "%s\n", clean);
        fclose(f);
    }
    free(buf);
}

size_t repoReadErrors(const char *root, const char *id, char *out, size_t cap) {
    char p[128];
    snprintf(p, sizeof(p), "%s/sys/err_%s.txt", root, id);
    return readText(p, out, cap);
}

}  // namespace desk
