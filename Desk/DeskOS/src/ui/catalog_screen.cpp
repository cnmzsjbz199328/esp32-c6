// On-device browser for the signed online catalog (phase G). Fetching and
// downloading run on the catalog service's own task; this screen only reads
// its snapshot, so the UI never blocks on the network.
#include <stdio.h>
#include <string.h>

#include <new>

#include "../core/repo.h"
#include "../rt/runtime.h"
#include "../sys/catalog.h"
#include "../sys/storage.h"
#include "screens.h"

namespace ui {
namespace {

class CatalogBrowse : public Screen {
public:
    CatalogBrowse() : apps_(new (std::nothrow) desk::CatEntry[desk::kCatalogAppsMax]) {}
    ~CatalogBrowse() override { delete[] apps_; }
    const char *name() const override { return "catalog"; }
    uint32_t refreshMs() const override { return 500; }  // progress and messages
    void enter() override {
        const sys::CatalogView v = sys::catalogView();
        if (v.configured && !v.verified && !v.busy) sys::catalogRequestRefresh();
        rebuild();
    }
    void tick(uint32_t) override {
        const sys::CatalogView v = sys::catalogView();
        if (v.busy != busy_ || v.seq != seq_ || v.verified != verified_ || gen_ != appsGeneration() ||
            v.job_got != got_ || strcmp(v.message, msg_) != 0)
            rebuild(), dirty();
    }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (e.key == Key::A && e.ev == Ev::Click && n_ == 0) {
            if (!sys::catalogRequestRefresh()) toast("Busy or not configured");
            return;
        }
        if (!n_) return;
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + n_ - 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Click) {
            if (strcmp(right_txt_[sel_], "OK") == 0) return toast("Already up to date");
            if (strcmp(right_txt_[sel_], "API") == 0) return toast("Needs a newer device");
            if (!sys::catalogRequestInstall(apps_[sel_].id)) toast("Busy: try again shortly");
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "ONLINE");
        const sys::CatalogView v = sys::catalogView();
        if (!v.configured) {
            textWrap(g, "Set the catalog URL and key on the phone page (Settings > Catalog).", 4, 22, 20, 6, col::MUTED);
            drawFooter(g, "B HOLD: BACK");
            return;
        }
        if (v.busy && v.job_id[0]) {
            char l[32];
            snprintf(l, sizeof(l), "%u/%u KB", (unsigned)(v.job_got / 1024), (unsigned)((v.job_total + 1023) / 1024));
            text(g, l, 4, 16, col::ACCENT);
            const int w = v.job_total ? (int)(120ull * v.job_got / v.job_total) : 0;
            g->drawRect(3, 26, 122, 5, col::LINE);
            g->fillRect(4, 27, w, 3, col::OK);
        } else {
            textWrap(g, v.busy ? "Fetching catalog..." : v.message, 4, 16, 20, 2, v.verified ? col::MUTED : col::BAD);
        }
        if (!n_) {
            drawFooter(g, "A FETCH  B HOLD BACK");
            return;
        }
        drawList(g, rows_, right_, n_, sel_, 36, 4);
        drawFooter(g, "A GET   B NEXT");
    }

private:
    void rebuild() {
        const sys::CatalogView v = sys::catalogView();
        busy_ = v.busy, seq_ = v.seq, verified_ = v.verified, got_ = v.job_got, gen_ = appsGeneration();
        snprintf(msg_, sizeof(msg_), "%s", v.message);
        n_ = apps_ ? sys::catalogCopyApps(apps_, desk::kCatalogAppsMax) : 0;
        for (int i = 0; i < n_; ++i) {
            const desk::CatEntry &e = apps_[i];
            const AppEntry *inst = appFind(e.id);
            uint32_t have = 0;
            const bool installed = inst && desk::parseVersion(inst->version, &have);
            const char *state = e.api > rt::kApiVersion ? "API" : !installed ? "NEW" : (e.vnum > have ? "UPD" : "OK");
            snprintf(row_[i], sizeof(row_[i]), "%.16s", e.name);
            snprintf(right_txt_[i], sizeof(right_txt_[i]), "%s", state);
            rows_[i] = row_[i], right_[i] = right_txt_[i];
        }
        if (sel_ >= n_) sel_ = 0;
    }
    desk::CatEntry *apps_;
    char row_[desk::kCatalogAppsMax][18], right_txt_[desk::kCatalogAppsMax][4];
    const char *rows_[desk::kCatalogAppsMax], *right_[desk::kCatalogAppsMax];
    char msg_[120] = "";
    int n_ = 0, sel_ = 0;
    uint32_t seq_ = 0, got_ = 0, gen_ = 0;
    bool busy_ = false, verified_ = false;
};

}  // namespace

Screen *makeCatalogBrowse() { return new CatalogBrowse; }

}  // namespace ui
