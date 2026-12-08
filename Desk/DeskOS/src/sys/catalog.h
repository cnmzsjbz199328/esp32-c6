// Online catalog service (phase G): fetch + verify the signed catalog over HTTP
// on a background "netjob" task, keep the parsed list, and download/install
// packages through the normal install pipeline with the signed SHA-256 pinned.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../core/catalog.h"

namespace sys {

struct CatalogView {
    bool configured;   // URL and key are set
    bool verified;     // a catalog is loaded and its signature verified
    bool busy;         // a refresh or download is running
    uint32_t fetched;  // unix time of the last good fetch (0 = never / clock unset)
    uint32_t seq;
    char url[128];
    char name[41];
    char message[120];
    char job_id[41];   // app being downloaded
    uint32_t job_got, job_total;
};

void catalogBegin();
bool catalogRunning();  // the netjob task exists (false in safe mode / failed reset)
CatalogView catalogView();
// Copies up to max entries of the verified catalog; returns the count.
int catalogCopyApps(desk::CatEntry *out, int max);
bool catalogRequestRefresh();               // false when a job is already queued/running
bool catalogRequestInstall(const char *id);  // id must be in the verified catalog

}  // namespace sys
