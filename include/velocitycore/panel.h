#ifndef VELOCITYCORE_PANEL_H
#define VELOCITYCORE_PANEL_H

#include "velocitycore/driver.h"
#include "velocitycore/select.h"

/* Between VCPANEL.EXE and VELCORE.VXD. Not for clients. */

#define VC_DIOC_STATUS 64   /* out: vc_status. Starts no cores */
#define VC_DIOC_SETTINGS 65 /* reads the settings again. ERROR_BUSY: cores are in
                             * use, so they count from the next start */

/* Settings, as doublewords under HKEY_LOCAL_MACHINE. Missing is 0. */
#define VC_SETTINGS_KEY "Software\\VelocityCore"
#define VC_SETTING_OFF "Off"
#define VC_SETTING_WORKERS "MaxWorkers" /* 0: no limit */
#define VC_SETTING_THREADS "Hyperthreads"
#define VC_THREADS_AUTO 0ul /* the driver decides: not used for now */
#define VC_THREADS_OFF 1ul
#define VC_THREADS_ALL 2ul

/* VCUPDATE.EXE has it while it runs, and VCSETUP waits until it is gone. */
#define VC_UPDATE_MUTEX "VelocityCoreUpdating"

struct vc_status {
    vc_u32 bytes;
    vc_u32 driver_version;
    vc_u32 running;        /* workers */
    vc_u32 reason;         /* why none run; VELCORE_NOT_STARTED: no program asked */
    vc_u32 found_by;       /* VC_SOURCE_* */
    vc_u32 available;      /* cores that could be workers with these settings */
    vc_u32 left_out;       /* hyperthreads not used */
    vc_u32 clients;        /* programs and drivers connected */
    vc_u32 cycles_per_us;
    vc_u32 core0_features;
    vc_u32 mwait;
    vc_u32 off;            /* the settings in use */
    vc_u32 max_workers;
    vc_u32 threads;
    struct {
        vc_u32 kind;       /* VC_KIND_* */
        vc_u32 state;      /* VELCORE_WORKER_*, if cores are running */
        vc_u32 features;
        vc_u32 jobs;
        vc_u32 faults;
        vc_u32 busy_low;   /* cycles, with the job that runs now */
        vc_u32 busy_high;
    } worker[VC_MAX_WORKERS];
    vc_u32 suspends;       /* times the machine slept */
};

#define VC_STATUS_V1 504 /* without suspends */

#endif
