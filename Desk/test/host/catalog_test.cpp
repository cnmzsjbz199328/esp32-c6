// Host tests for the device catalog parser (core/catalog.*): the same accept /
// reject rules as Desk/tools/catalog.py check_catalog().
// SOURCES: DeskOS/src/core/catalog.cpp DeskOS/src/core/pkg.cpp DeskOS/src/core/sha256.cpp
#include <string.h>

#include <string>

#include "../../DeskOS/src/core/catalog.h"
#include "test_util.h"

static const char *kSha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

static std::string entry(const std::string &override_key = "", const std::string &override_val = "") {
    std::string kv[][2] = {{"id", "\"desk.dino\""}, {"name", "\"Dino Jump\""}, {"version", "\"1.2.3\""},
                           {"api", "1"}, {"category", "\"game\""}, {"size", "11935"},
                           {"sha256", std::string("\"") + kSha + "\""}, {"url", "\"pkgs/desk.dino-1.2.3.mapk\""},
                           {"desc", "\"Run\""}};
    std::string s = "{";
    for (auto &p : kv) {
        if (s.size() > 1) s += ",";
        s += "\"" + p[0] + "\":" + (p[0] == override_key ? override_val : p[1]);
    }
    return s + "}";
}

static std::string cat(const std::string &apps, const std::string &seq = "7") {
    return "{\"format\":1,\"name\":\"LAN\",\"seq\":" + seq + ",\"apps\":[" + apps + "]}";
}

static bool parse(const std::string &j, desk::Catalog *c, char *err = nullptr) {
    char e[96];
    return desk::catalogParse(j.data(), j.size(), c, err ? err : e, sizeof(e));
}

int main() {
    static desk::Catalog c;
    CHECK(parse(cat(entry() + "," + entry("id", "\"demo.counter\"")), &c));
    CHECK(c.seq == 7 && c.n == 2 && strcmp(c.name, "LAN") == 0);
    CHECK(strcmp(c.apps[0].id, "desk.dino") == 0 && c.apps[0].vnum == 1002003 && c.apps[0].size == 11935);
    CHECK(c.apps[0].sha[0] == 0x01 && c.apps[0].sha[31] == 0xef && c.apps[0].api == 1);
    CHECK(parse(cat(""), &c) && c.n == 0);
    CHECK(parse(cat(entry("category", "\"\"")), &c) && strcmp(c.apps[0].category, "tool") == 0);

    const char *bad_entries[][2] = {
        {"id", "\"X\""}, {"id", "7"}, {"version", "\"1.0\""}, {"size", "0"}, {"size", "300000"},
        {"sha256", "\"ABCDEF\""}, {"sha256", "\"0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef\""},
        {"url", "\"/etc/x\""}, {"url", "\"../x.mapk\""}, {"url", "\"http://evil/x.mapk\""}, {"url", "\"a b.mapk\""},
        {"url", "\"\""}, {"api", "\"1\""}, {"name", "\"\""}, {"desc", "\"caf\\u00e9\""},
        {"name", "\"Seventeen chars!!\""},
    };
    for (auto &b : bad_entries) {
        char err[96] = "";
        CHECK_MSG(!parse(cat(entry(b[0], b[1])), &c, err), b[0]);
        CHECK(c.n == 0 && err[0]);
    }
    CHECK(!parse(cat(entry() + "," + entry()), &c));                // duplicate id
    CHECK(!parse(cat(entry(), "-1"), &c));
    CHECK(!parse(cat(entry(), "1.5"), &c));
    CHECK(!parse(cat(entry(), "3000000000"), &c));
    CHECK(!parse("{\"format\":2,\"seq\":1,\"apps\":[]}", &c));
    CHECK(!parse("{\"format\":1,\"seq\":1}", &c));
    CHECK(!parse("not json", &c));
    std::string many;
    for (int i = 0; i < 33; ++i) many += (i ? "," : "") + entry("id", "\"a.app" + std::to_string(i) + "\"");
    CHECK(!parse(cat(many), &c));
    std::string big = cat(entry()) + std::string(desk::kCatalogMax, ' ');
    CHECK(!parse(big, &c));
    // Not NUL-terminated input: parser must respect len.
    std::string j = cat(entry());
    std::string padded = j + "GARBAGE";
    CHECK(desk::catalogParse(padded.data(), j.size(), &c, nullptr, 0) && c.n == 1);

    char out[160];
    CHECK(desk::catalogResolve("http://192.168.0.105:8765/catalog.json", "pkgs/a.mapk", out, sizeof(out)) &&
          strcmp(out, "http://192.168.0.105:8765/pkgs/a.mapk") == 0);
    CHECK(desk::catalogResolve("http://h/x/y/catalog.json", "p.mapk", out, sizeof(out)) &&
          strcmp(out, "http://h/x/y/p.mapk") == 0);
    CHECK(desk::catalogResolve("http://h", "p.mapk", out, sizeof(out)) && strcmp(out, "http://h/p.mapk") == 0);
    CHECK(!desk::catalogResolve("http://h/c.json", "../p.mapk", out, sizeof(out)));
    CHECK(!desk::catalogResolve("nourl", "p.mapk", out, sizeof(out)));
    CHECK(!desk::catalogResolve("http://h/c.json", "p.mapk", out, 12));
    return test_report("catalog_test");
}
