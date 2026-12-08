// On-device store (phase F): installed apps with details, uninstall with or
// without data, restore of uninstalled built-in games, storage use and install
// status. Packages arrive from the phone page (and later the online catalog);
// everything goes through sys::appsvc, the same pipeline as every other source.
#include <stdio.h>
#include <string.h>

#include "../core/repo.h"
#include "../sys/appsvc.h"
#include "../sys/storage.h"
#include "screens.h"

namespace ui {
namespace {

constexpr int kRowsMax = desk::kAppsMax + 8;

void storageBar(Arduino_GFX *g, int y) {
    const uint64_t total = sys::fsTotal(), used = sys::fsUsed();
    char line[32];
    snprintf(line, sizeof(line), "%u/%u KB used", (unsigned)(used / 1024), (unsigned)(total / 1024));
    text(g, line, 4, y, col::MUTED);
    const int w = total ? (int)(120 * used / total) : 0;
    g->drawRect(3, y + 10, 122, 5, col::LINE);
    g->fillRect(4, y + 11, w, 3, used * 10 > total * 9 ? col::BAD : col::OK);
}

// ---------------------------------------------------------------- confirm
class UninstallConfirm : public Screen {
public:
    explicit UninstallConfirm(const char *id) { snprintf(id_, sizeof(id_), "%s", id); }
    const char *name() const override { return "store_confirm"; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % 3;
        if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + 2) % 3;
        if (e.key != Key::A || e.ev != Ev::Click) return;
        if (sel_ == 2) return pop();
        if (sys::installBusy()) return toast("Install in progress");
        char err[96];
        if (!sys::uninstallApp(id_, sel_ == 0, err, sizeof(err))) return toast(err[0] ? err : "Uninstall failed");
        toast(sel_ == 0 ? "Removed, data kept" : "Removed with data");
        pop();  // this screen
        pop();  // the detail page of an app that no longer exists
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "UNINSTALL");
        textWrap(g, id_, 4, 18, 20, 1, col::TEXT);
        static const char *rows[3] = {"Keep saved data", "Delete data too", "Cancel"};
        drawList(g, rows, nullptr, 3, sel_, 32, 3);
        textWrap(g, sel_ == 0 ? "Scores and saves stay for a reinstall."
                              : sel_ == 1 ? "Scores and saves are erased." : "Nothing changes.",
                 4, 94, 20, 2, col::MUTED);
        drawFooter(g, "A OK   B NEXT");
    }

private:
    char id_[41];
    int sel_ = 0;
};

// ---------------------------------------------------------------- detail
class AppDetail : public Screen {
public:
    explicit AppDetail(const char *id) {
        snprintf(id_, sizeof(id_), "%s", id);
        m_ = new desk::Manifest();
        load();
    }
    ~AppDetail() override { delete m_; }
    const char *name() const override { return "store_detail"; }
    void enter() override { load(); }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (!ok_) return;
        if (e.key == Key::A && e.ev == Ev::Click) launchApp(id_);
        else if (e.key == Key::B && e.ev == Ev::Click) push(new UninstallConfirm(id_));
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, ok_ ? m_->name : "APP");
        if (!ok_) {
            textWrap(g, "This app is no longer installed.", 4, 24, 20, 3, col::MUTED);
            drawFooter(g, "B HOLD: BACK");
            return;
        }
        char l[40];
        snprintf(l, sizeof(l), "v%s  %s", m_->version, m_->category);
        text(g, l, 4, 17, col::TEXT);
        snprintf(l, sizeof(l), "from %s", meta_.source);
        text(g, l, 4, 27, strcmp(meta_.source, "local") == 0 ? col::ACCENT : col::MUTED);
        snprintf(l, sizeof(l), "pkg %u KB  data %u KB", (unsigned)((meta_.pkg_size + 1023) / 1024),
                 (unsigned)((data_bytes_ + 1023) / 1024));
        text(g, l, 4, 37, col::MUTED);
        snprintf(l, sizeof(l), "mem %u KB  save %u KB", (unsigned)m_->mem_kb, (unsigned)m_->storage_kb);
        text(g, l, 4, 47, col::MUTED);
        textWrap(g, m_->desc, 4, 60, 20, 5, col::TEXT);
        drawFooter(g, "A OPEN   B REMOVE");
    }

private:
    void load() {
        ok_ = desk::repoLoad(sys::kFsRoot, id_, m_, &meta_);
        char p[96];
        snprintf(p, sizeof(p), "%s/data/%s", sys::kFsRoot, id_);
        data_bytes_ = ok_ ? (uint32_t)desk::dirBytes(p) : 0;
        dirty();
    }
    char id_[41];
    desk::Manifest *m_;
    desk::AppMeta meta_{};
    uint32_t data_bytes_ = 0;
    bool ok_ = false;
};

// ---------------------------------------------------------------- list
class Store : public Screen {
public:
    const char *name() const override { return "store"; }
    void enter() override { rebuild(); }
    uint32_t refreshMs() const override { return 1000; }  // install status / storage
    void tick(uint32_t) override {
        const bool busy = sys::installBusy();
        if (gen_ != appsGeneration() || busy != busy_) rebuild(), busy_ = busy, dirty();
    }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (!n_) return;
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + n_ - 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Click) open();
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "STORE");
        storageBar(g, 15);
        if (busy_) {
            g->fillRect(0, 32, 128, 11, col::CARD);
            textCenter(g, "INSTALLING...", 34, col::ACCENT);
        }
        if (!n_) {
            textWrap(g, "No apps. Upload a package on the phone page.", 4, 48, 20, 4, col::MUTED);
            drawFooter(g, "B HOLD: BACK");
            return;
        }
        drawList(g, rows_, right_, n_, sel_, busy_ ? 45 : 34, busy_ ? 3 : 4);
        drawFooter(g, sel_ == 0 ? "A OPEN   B NEXT" : restore_[sel_] ? "A RESTORE  B NEXT" : "A DETAIL  B NEXT");
    }

private:
    void rebuild() {
        gen_ = appsGeneration();
        n_ = 0;
        snprintf(row_[n_], sizeof(row_[n_]), "Online catalog");
        snprintf(rt_[n_], sizeof(rt_[n_]), ">");
        id_[n_][0] = 0;
        restore_[n_++] = false;
        for (int i = 0; i < appsCount() && n_ < kRowsMax; ++i, ++n_) {
            const AppEntry *a = appAt(i);
            snprintf(row_[n_], sizeof(row_[n_]), "%.16s", a->name);
            snprintf(rt_[n_], sizeof(rt_[n_]), "%.6s", a->version);
            snprintf(id_[n_], sizeof(id_[n_]), "%s", a->id);
            restore_[n_] = false;
        }
        for (int i = 0; i < sys::builtinCount() && n_ < kRowsMax; ++i) {
            const sys::BuiltinPkg *b = sys::builtinAt(i);
            if (!sys::builtinRemoved(i) || appFind(b->id)) continue;
            snprintf(row_[n_], sizeof(row_[n_]), "+ %.14s", b->id);
            snprintf(rt_[n_], sizeof(rt_[n_]), "GET");
            snprintf(id_[n_], sizeof(id_[n_]), "%s", b->id);
            restore_[n_++] = true;
        }
        for (int i = 0; i < n_; ++i) rows_[i] = row_[i], right_[i] = rt_[i];
        if (sel_ >= n_) sel_ = n_ ? n_ - 1 : 0;
    }
    void open() {
        if (sel_ == 0) return push(makeCatalogBrowse());
        if (!restore_[sel_]) return push(new AppDetail(id_[sel_]));
        if (sys::installBusy()) return toast("Install in progress");
        sys::InstallResult r;
        const bool ok = sys::restoreBuiltin(id_[sel_], &r);
        toast(ok ? "Restored" : (r.msg[0] ? r.msg : "Restore failed"));
        // the apps list reloads on the AppsChanged message; tick() rebuilds then
    }
    char row_[kRowsMax][18], rt_[kRowsMax][8], id_[kRowsMax][41];
    const char *rows_[kRowsMax], *right_[kRowsMax];
    bool restore_[kRowsMax] = {};
    int n_ = 0, sel_ = 0;
    uint32_t gen_ = 0;
    bool busy_ = false;
};

}  // namespace

Screen *makeStore() { return new Store; }

}  // namespace ui
