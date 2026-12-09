// Host tests for the package format and the transactional installer.
// SOURCES: DeskOS/src/core/pkg.cpp DeskOS/src/core/repo.cpp DeskOS/src/core/sha256.cpp
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <utility>
#include <vector>

#include "../../DeskOS/src/core/paths.h"
#include "../../DeskOS/src/core/pkg.h"
#include "../../DeskOS/src/core/repo.h"
#include "../../DeskOS/src/core/sha256.h"
#include "test_util.h"

using namespace desk;
using Files = std::vector<std::pair<std::string, std::string>>;

static std::string g_root;

static std::string hexsha(const std::string &s) {
    Sha256 h;
    h.update(s.data(), s.size());
    uint8_t d[32];
    h.finish(d);
    char x[65];
    toHex(d, 32, x);
    return x;
}

// fields: JSON members without braces and without "files".
static std::string make_pkg(const std::string &fields, const Files &files, bool corrupt_file_sha = false) {
    std::string flist;
    for (size_t i = 0; i < files.size(); ++i) {
        std::string sha = hexsha(files[i].second);
        if (corrupt_file_sha && i == 0) sha[0] = sha[0] == 'a' ? 'b' : 'a';
        flist += (i ? "," : "") + std::string("{\"path\":\"") + files[i].first + "\",\"size\":" +
                 std::to_string(files[i].second.size()) + ",\"sha256\":\"" + sha + "\"}";
    }
    const std::string m = "{" + fields + ",\"files\":[" + flist + "]}";
    std::string body = "MAPK";
    body += std::string("\x01\x00\x00\x00", 4);
    const uint32_t ml = (uint32_t)m.size();
    body += std::string(1, (char)(ml & 255)) + std::string(1, (char)((ml >> 8) & 255)) + std::string(2, '\0');
    body += m;
    for (auto &f : files) body += f.second;
    Sha256 h;
    h.update(body.data(), body.size());
    uint8_t d[32];
    h.finish(d);
    return body + std::string((const char *)d, 32);
}

static std::string fields(const char *id, const char *ver, int api = 1, const char *extra = "") {
    return std::string("\"id\":\"") + id + "\",\"name\":\"T\",\"version\":\"" + ver + "\",\"api\":" +
           std::to_string(api) + extra;
}

static uint64_t g_free = 2u * 1024 * 1024;
static uint64_t free_fn(void *) { return g_free; }
static int g_stop_calls = 0;
static bool g_stop_ok = true;
static bool stop_fn(const char *, void *) {
    ++g_stop_calls;
    return g_stop_ok;
}

static bool install(const std::string &pkg, InstErr *err = nullptr, size_t chunk = 1000,
                    const uint8_t *expect = nullptr, int fail_step = 0, std::string *msg = nullptr) {
    Installer ins(g_root.c_str());
    ins.setFreeFn(free_fn, nullptr);
    ins.setBeforeCommit(stop_fn, nullptr);
    ins.fail_after_step = fail_step;
    bool ok = ins.begin("local", expect);
    for (size_t i = 0; ok && i < pkg.size(); i += chunk)
        ok = ins.write(pkg.data() + i, pkg.size() - i < chunk ? pkg.size() - i : chunk);
    if (ok) ok = ins.finish();
    if (err) *err = ins.code();
    if (msg) *msg = ins.error();
    return ok;
}

static std::string read_all(const std::string &p) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return "<missing>";
    std::string s;
    char b[512];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}

static bool file_exists(const std::string &p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

static std::string installed_version(const char *id) {
    Manifest m;
    AppMeta meta;
    if (!repoLoad(g_root.c_str(), id, &m, &meta)) return "<none>";
    return m.version;
}

static void test_paths() {
    CHECK(validRelPath("main.lua"));
    CHECK(validRelPath("lib/util.lua"));
    CHECK(validRelPath("a-b_c.9"));
    CHECK(!validRelPath(""));
    CHECK(!validRelPath("../x.lua"));
    CHECK(!validRelPath("a/../b"));
    CHECK(!validRelPath("/abs.lua"));
    CHECK(!validRelPath("a/b/c.lua"));
    CHECK(!validRelPath("A.lua"));
    CHECK(!validRelPath(".hidden"));
    CHECK(!validRelPath("a\\b"));
    CHECK(!validRelPath("a//b"));
    CHECK(!validRelPath("dir/"));
    CHECK(!validRelPath(std::string(33, 'a').c_str()));
    CHECK(validAppId("demo.counter"));
    CHECK(!validAppId("Demo"));
    CHECK(!validAppId("ab"));
    CHECK(!validAppId("a..b"));
    CHECK(!validAppId("a/b"));
    CHECK(!validAppId("x."));
    uint32_t v;
    CHECK(parseVersion("1.2.3", &v) && v == 1002003);
    CHECK(!parseVersion("1.2", &v));
    CHECK(!parseVersion("1.2.3.4", &v));
    CHECK(!parseVersion("1.2.x", &v));
    CHECK(!parseVersion("+1.2.3", &v));
    CHECK(!parseVersion("1000.0.0", &v));
}

static void test_manifest_rules() {
    struct Case {
        std::string fields;
        Files files;
        const char *want;
    };
    const Files one = {{"main.lua", "x=1"}};
    const Case cases[] = {
        {fields("t.a", "1.0.0", 1, ",\"caps\":[\"net\"]"), one, "unsupported capability"},
        {fields("t.a", "1.0.0", 1, ",\"category\":\"x\""), one, "category"},
        {fields("t.a", "1.0.0", 1, ",\"mem_kb\":4096"), one, "mem_kb"},
        {fields("t.a", "1.0.0", 1, ",\"entry\":\"other.lua\""), one, "not in files"},
        {fields("t.a", "1.0.0", 1, ",\"entry\":\"main.txt\""), {{"main.txt", "x"}}, ".lua"},
        {fields("t.a", "1.0", 1), one, "version"},
        {fields("BAD", "1.0.0", 1), one, "id"},
        {fields("t.a", "1.0.0", 1), {{"../evil.lua", "x"}, {"main.lua", "x"}}, "illegal path"},
        {fields("t.a", "1.0.0", 1), {{"main.lua", "x"}, {"main.lua", "y"}}, "duplicate"},
        {fields("t.a", "1.0.0", 1), {{"main.lua", "x"}, {"a", "y"}, {"a/b", "z"}}, "conflicts"},
        {fields("t.a", "1.0.0", 1, ",\"icon\":\"i.r565\""), {{"main.lua", "x"}, {"i.r565", "short"}}, "32x32"},
    };
    for (const Case &c : cases) {
        const std::string pkg = make_pkg(c.fields, c.files);
        InstErr e;
        std::string msg;
        CHECK_MSG(!install(pkg, &e, 1000, nullptr, 0, &msg), c.want);
        CHECK_MSG(e == InstErr::Manifest, (std::string(c.want) + " -> " + instErrName(e)).c_str());
        CHECK_MSG(msg.find(c.want) != std::string::npos, (std::string(c.want) + " vs " + msg).c_str());
    }
    // 17 files
    Files many;
    for (int i = 0; i < 17; ++i) many.push_back({i ? "f" + std::to_string(i) : "main.lua", "x"});
    InstErr e;
    CHECK(!install(make_pkg(fields("t.many", "1.0.0"), many), &e) && e == InstErr::Manifest);
}

static void test_install_update_uninstall() {
    const Files v1 = {{"main.lua", "return 1"}, {"lib/u.lua", "return 2"}};
    const std::string p1 = make_pkg(fields("t.app", "1.0.0"), v1);
    g_stop_calls = 0;
    CHECK(install(p1, nullptr, 7));  // odd chunk size crosses header/manifest/payload boundaries
    CHECK_EQ(g_stop_calls, 1);
    CHECK(read_all(g_root + "/apps/t.app/main.lua") == "return 1");
    CHECK(read_all(g_root + "/apps/t.app/lib/u.lua") == "return 2");
    CHECK(file_exists(g_root + "/data/t.app"));
    CHECK(!file_exists(g_root + "/tmp/in.mapk"));
    Manifest m;
    AppMeta meta;
    CHECK(repoLoad(g_root.c_str(), "t.app", &m, &meta));
    CHECK(strcmp(meta.source, "local") == 0);
    CHECK(meta.pkg_size == p1.size());
    CHECK(std::string(meta.sha) == hexsha(p1));

    // app data written by the app survives an update
    FILE *f = fopen((g_root + "/data/t.app/store.kv").c_str(), "wb");
    fputs("DSKV1\nibest=42\n", f);
    fclose(f);
    const std::string p2 = make_pkg(fields("t.app", "1.1.0"), {{"main.lua", "return 11"}});
    CHECK(install(p2));
    CHECK(installed_version("t.app") == "1.1.0");
    CHECK(read_all(g_root + "/apps/t.app/main.lua") == "return 11");
    CHECK(!file_exists(g_root + "/apps/t.app/lib/u.lua"));  // old files removed
    CHECK(read_all(g_root + "/data/t.app/store.kv") == "DSKV1\nibest=42\n");

    // downgrade refused, same version allowed (repair)
    InstErr e;
    CHECK(!install(p1, &e) && e == InstErr::Downgrade);
    CHECK(installed_version("t.app") == "1.1.0");
    CHECK(install(p2));

    // the app cannot be stopped -> update refused, old version kept
    g_stop_ok = false;
    CHECK(!install(make_pkg(fields("t.app", "1.2.0"), {{"main.lua", "x"}}), &e) && e == InstErr::Busy);
    g_stop_ok = true;
    CHECK(installed_version("t.app") == "1.1.0");

    // uninstall keeping data, reinstall, uninstall purging data
    char err[96];
    CHECK(repoUninstall(g_root.c_str(), "t.app", true, stop_fn, nullptr, err, sizeof(err)));
    CHECK(!file_exists(g_root + "/apps/t.app"));
    CHECK(file_exists(g_root + "/data/t.app/store.kv"));
    CHECK(install(p1));
    CHECK(repoUninstall(g_root.c_str(), "t.app", false, stop_fn, nullptr, err, sizeof(err)));
    CHECK(!file_exists(g_root + "/data/t.app"));
    CHECK(!repoUninstall(g_root.c_str(), "t.app", false, stop_fn, nullptr, err, sizeof(err)));
    CHECK(!repoUninstall(g_root.c_str(), "../etc", false, stop_fn, nullptr, err, sizeof(err)));
}

static void test_corruption() {
    const std::string good = make_pkg(fields("t.bad", "1.0.0"), {{"main.lua", "print(1)"}});
    InstErr e;
    // interrupted upload
    {
        Installer ins(g_root.c_str());
        CHECK(ins.begin("local"));
        CHECK(ins.write(good.data(), good.size() / 2));
        CHECK(!ins.finish());
        CHECK(ins.code() == InstErr::Truncated);
        CHECK(!file_exists(g_root + "/tmp/in.mapk"));
    }
    // connection dropped -> abort
    {
        Installer ins(g_root.c_str());
        CHECK(ins.begin("local"));
        CHECK(ins.write(good.data(), 20));
        ins.abort(InstErr::Aborted, "connection closed");
        CHECK(!file_exists(g_root + "/tmp/in.mapk"));
    }
    // trailer checksum wrong
    std::string bad = good;
    bad[bad.size() - 1] ^= 1;
    CHECK(!install(bad, &e) && e == InstErr::Hash);
    // payload byte flipped -> trailer mismatch
    bad = good;
    bad[bad.size() - 33] ^= 1;
    CHECK(!install(bad, &e) && e == InstErr::Hash);
    // per-file hash wrong but trailer consistent
    CHECK(!install(make_pkg(fields("t.bad", "1.0.0"), {{"main.lua", "print(1)"}}, true), &e) &&
          e == InstErr::FileHash);
    // trailing bytes
    CHECK(!install(good + "xx", &e) && e == InstErr::Trailing);
    // bad magic / format / manifest length
    bad = good;
    bad[0] = 'X';
    CHECK(!install(bad, &e) && e == InstErr::Header);
    bad = good;
    bad[4] = 2;
    CHECK(!install(bad, &e) && e == InstErr::Header);
    bad = good;
    bad[9] = 0x7f;  // manifest length > 4096
    CHECK(!install(bad, &e) && e == InstErr::Header);
    {  // a rejected install must not report fields from an earlier session or garbage
        Installer ins(g_root.c_str());
        CHECK(ins.begin("local"));
        ins.write(good.data(), good.size());
        CHECK(ins.finish());
        CHECK(ins.begin("local"));
        CHECK(!ins.write(bad.data(), 12));
        CHECK(ins.manifest().id[0] == 0 && ins.manifest().version[0] == 0);
    }
    // garbage that is not JSON
    CHECK(!install(std::string("MAPK\x01\x00\x00\x00\x03\x00\x00\x00{{{", 15) + std::string(32, '\0'), &e) &&
          e == InstErr::Manifest);
    // newer API
    CHECK(!install(make_pkg(fields("t.api", "1.0.0", 3), {{"main.lua", "x"}}), &e) && e == InstErr::Api);
    // too large: stream of 300 KB
    {
        Installer ins(g_root.c_str());
        CHECK(ins.begin("local"));
        std::string chunk(4096, 'z');
        bool ok = true;
        int n = 0;
        while (ok && n < 100) ok = ins.write(chunk.data(), chunk.size()), ++n;
        CHECK(!ok && ins.code() == InstErr::Header);  // rejected on the first chunk
        CHECK_EQ(n, 1);
        CHECK(!file_exists(g_root + "/tmp/in.mapk"));
    }
    // valid header, then far more data than declared: stops right after the declared size
    {
        Installer ins(g_root.c_str());
        CHECK(ins.begin("local"));
        bool ok = ins.write(good.data(), good.size());
        std::string chunk(4096, 'z');
        int n = 0;
        while (ok && n < 100) ok = ins.write(chunk.data(), chunk.size()), ++n;
        CHECK(!ok && ins.code() == InstErr::Trailing);
        CHECK_EQ(n, 1);
        CHECK(!file_exists(g_root + "/tmp/in.mapk"));
    }
    // catalog hash
    uint8_t want[32] = {1, 2, 3};
    CHECK(!install(good, &e, 1000, want) && e == InstErr::Expected);
    uint8_t right[32];
    fromHex(hexsha(good).c_str(), right, 32);
    CHECK(install(good, &e, 1000, right));
    // no space
    g_free = 10 * 1024;
    CHECK(!install(make_pkg(fields("t.space", "1.0.0"), {{"main.lua", std::string(50000, 'a')}}), &e) &&
          e == InstErr::Space);
    g_free = 2u * 1024 * 1024;
    CHECK(!repoInstalled(g_root.c_str(), "t.space"));
    char err[96];
    repoUninstall(g_root.c_str(), "t.bad", false, nullptr, nullptr, err, sizeof(err));
}

// Simulated power cut after each commit step: after recovery exactly one
// complete version is installed and app data is untouched.
static void test_power_cut_recovery() {
    for (int step = 1; step <= 3; ++step) {
        CHECK(install(make_pkg(fields("t.pc", "1.0.0"), {{"main.lua", "old"}})));
        FILE *f = fopen((g_root + "/data/t.pc/store.kv").c_str(), "wb");
        fputs("DSKV1\nikeep=1\n", f);
        fclose(f);
        InstErr e;
        CHECK(!install(make_pkg(fields("t.pc", "2.0.0"), {{"main.lua", "new"}}), &e, 1000, nullptr, step));
        char log[160];
        repoRecover(g_root.c_str(), log, sizeof(log));
        const std::string v = installed_version("t.pc");
        if (step <= 2) {
            CHECK_MSG(v == "1.0.0", (std::to_string(step) + " " + v + " " + log).c_str());
            CHECK(read_all(g_root + "/apps/t.pc/main.lua") == "old");
        } else {
            CHECK_MSG(v == "2.0.0", (std::to_string(step) + " " + v + " " + log).c_str());
            CHECK(read_all(g_root + "/apps/t.pc/main.lua") == "new");
        }
        CHECK(read_all(g_root + "/data/t.pc/store.kv") == "DSKV1\nikeep=1\n");
        CHECK(!file_exists(g_root + "/sys/journal"));
        CHECK(!file_exists(g_root + "/staging/t.pc.old"));
        CHECK(!file_exists(g_root + "/staging/t.pc.new"));
        char err[96];
        CHECK(repoUninstall(g_root.c_str(), "t.pc", false, nullptr, nullptr, err, sizeof(err)));
    }
    // interrupted uninstall (power cut after the rename): recovery completes it
    CHECK(install(make_pkg(fields("t.un", "1.0.0"), {{"main.lua", "x"}})));
    FILE *j = fopen((g_root + "/sys/journal").c_str(), "wb");
    fputs("uninstall t.un purge\n", j);
    fclose(j);
    CHECK(rename((g_root + "/apps/t.un").c_str(), (g_root + "/staging/t.un.del").c_str()) == 0);
    char log[160];
    repoRecover(g_root.c_str(), log, sizeof(log));
    CHECK(!file_exists(g_root + "/staging/t.un.del"));
    CHECK(!file_exists(g_root + "/data/t.un"));
    CHECK(std::string(log).find("completed") != std::string::npos);
    // leftover tmp is cleared
    FILE *t = fopen((g_root + "/tmp/in.mapk").c_str(), "wb");
    fputs("partial", t);
    fclose(t);
    repoRecover(g_root.c_str(), log, sizeof(log));
    CHECK(!file_exists(g_root + "/tmp/in.mapk"));
}

static void test_too_many_and_list() {
    for (int i = 0; i < kAppsMax; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "t.n%02d", i);
        CHECK(install(make_pkg(fields(id, "1.0.0"), {{"main.lua", "x"}})));
    }
    char ids[kAppsMax + 4][41];
    CHECK_EQ(repoList(g_root.c_str(), ids, kAppsMax + 4), kAppsMax);
    CHECK(strcmp(ids[0], "t.n00") == 0);
    InstErr e;
    CHECK(!install(make_pkg(fields("t.extra", "1.0.0"), {{"main.lua", "x"}}), &e) && e == InstErr::TooMany);
    CHECK(install(make_pkg(fields("t.n03", "1.0.1"), {{"main.lua", "y"}})));  // update still allowed
    char err[96];
    for (int i = 0; i < kAppsMax; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "t.n%02d", i);
        repoUninstall(g_root.c_str(), id, false, nullptr, nullptr, err, sizeof(err));
    }
    CHECK_EQ(repoList(g_root.c_str(), ids, kAppsMax), 0);
}

static void test_error_log() {
    for (int i = 0; i < 12; ++i) repoLogError(g_root.c_str(), "t.log", ("line " + std::to_string(i)).c_str());
    char buf[2048];
    repoReadErrors(g_root.c_str(), "t.log", buf, sizeof(buf));
    std::string s(buf);
    int lines = 0;
    for (char c : s) lines += c == '\n';
    CHECK_EQ(lines, 8);
    CHECK(s.find("line 11\n") != std::string::npos);
    CHECK(s.find("line 3\n") == std::string::npos);
    repoLogError(g_root.c_str(), "../x", "no");  // invalid id ignored
}

static void test_sha() {
    CHECK(hexsha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hexsha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hexsha(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

int main(int argc, char **argv) {
    char tmpl[] = "/tmp/desk_repo_XXXXXX";
    const char *d = mkdtemp(tmpl);
    if (!d) return 2;
    g_root = d;
    CHECK(repoInitDirs(g_root.c_str()));
    if (argc == 3 && strcmp(argv[1], "--install") == 0) {
        // helper mode for the Python cross-check: install one package file
        std::string pkg = read_all(argv[2]);
        InstErr e;
        std::string msg;
        const bool ok = install(pkg, &e, 1024, nullptr, 0, &msg);
        printf("%s %s %s\n", ok ? "OK" : "FAIL", instErrName(e), msg.c_str());
        system(("rm -rf '" + g_root + "'").c_str());
        return ok ? 0 : 1;
    }
    test_sha();
    test_paths();
    test_manifest_rules();
    test_install_update_uninstall();
    test_corruption();
    test_power_cut_recovery();
    test_too_many_and_list();
    test_error_log();
    if (system(("rm -rf '" + g_root + "'").c_str()) != 0) fprintf(stderr, "cleanup failed\n");
    return test_report("repo_test");
}
