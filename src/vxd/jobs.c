/*
 * Clients, their memory and their jobs.
 *
 * Most of this runs on core 0. The four functions named velcore_worker_ run on
 * the workers, called by src\worker\worker32.asm: they may use the driver's
 * data, but nothing of Windows. `lock` guards everything both sides change.
 *
 * Clients come and go one at a time (velcore_enter). Jobs are added, ended and
 * looked at without that, also from events.
 */
#include "cores.h"
#include "velocitycore/rules.h"

#define MAX_REGIONS 32
#define MAX_ALLOCATIONS 32
#define SLOT_PAGE 4096
#define DEFAULT_LIMIT_MS 2000ul
#define LONGEST_LIMIT_MS 600000ul
#define LARGEST_ALLOCATION 0x4000000ul
#define PAGE_IS_DIRTY 0x40ul
#define LOCK_US 200000ul
#define END_US 100000ul
#define END_AGAIN_US 1000ul
#define MAX_RESTARTS 3ul
#define HELD_MS 6000ul /* the library gives up after 5 seconds */

#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_NOT_READY 21
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_BUSY 170
#define ERROR_INVALID_ADDRESS 487
#define ERROR_OLD_WIN_VERSION 1150

#define FEATURES (VC_FEATURE_MEMORY_TYPES | \
                  (velcore_cores_can_wait() ? VC_FEATURE_WAIT_FOR : 0))
#define KNOWN_SUBMIT_FLAGS VC_SUBMIT_THREAD

#define JOB_FREE 0ul
#define JOB_WAITING 1ul
#define JOB_RUNNING 2ul
#define JOB_DELIVER 3ul /* finished; its callback has not been called */

struct velcore_job {
    volatile vc_u32 state;
    vc_u32 client;
    vc_u32 slot;
    struct vc_submit what;
    volatile vc_u32 waiting; /* a core thread at its safe point */
    volatile vc_u32 worker;
    vc_u32 seen;             /* the clock has started, at... */
    vc_u32 seen_ms;
};

struct client {
    vc_u32 used;
    vc_u32 vxd;
    vc_u32 handle;
    vc_u32 process;
    vc_u32 ready; /* its space fits the present workers */
    vc_u32 stale; /* a core we no longer control may still be in its code */
    struct velcore_space space;
    struct vc_slot *slots;
    vc_u32 slots_physical;
    vc_u32 slots_handle;
    struct velcore_job job[VC_MAX_JOBS];
    struct {
        vc_u32 address;
        vc_u32 first_page;
        vc_u32 pages; /* 0: not used */
        vc_u32 locked;
    } region[MAX_REGIONS];
    struct {
        vc_u32 address;
        vc_u32 pages;
        vc_u32 handle;
    } allocation[MAX_ALLOCATIONS];
};

static struct client clients[VC_MAX_CLIENTS];
static struct vc_queues queues;
/* Too large for a ring 0 stack. Used only between velcore_enter and leave. */
static union {
    VC_INFO info;
    struct vc_status status;
} answer;
static volatile vc_u32 lock_word;
static vc_u32 core_threads;  /* waiting or running, of all clients */
static vc_u32 start_failed;  /* do not try again with each new client */
static vc_u32 suspended;
static vc_u32 suspends;
static vc_u32 types_changing; /* memory types. 1: being given out. 2: and changed again */
static vc_u32 types_held;     /* core threads are being held for that, since... */
static vc_u32 types_client;   /* ...this client last asked, at this time */
static vc_u32 types_asked_ms;
static vc_u32 restarts[VC_MAX_WORKERS];
static volatile vc_u32 tick_handle;
static vc_u32 tick_period;

extern vc_u32 exchange(volatile vc_u32 *at, vc_u32 value);
#pragma aux exchange = "xchg [ecx], eax" parm [ecx] [eax] value [eax];
extern void forget_pages(void);
#pragma aux forget_pages = ".586" "mov eax, cr3" "mov cr3, eax" modify [eax];
extern void read_clock(vc_u32 *out);
#pragma aux read_clock = ".586" "rdtsc" "mov [ecx], eax" "mov [ecx+4], edx" \
    parm [ecx] modify [eax edx];
extern void cpuid1(vc_u32 *out);
#pragma aux cpuid1 = ".586" "mov eax, 1" "cpuid" "mov [edi], eax" \
    "mov [edi+4], ebx" "mov [edi+8], ecx" "mov [edi+12], edx" \
    parm [edi] modify [eax ebx ecx edx];
extern void allow_sse(void);
#pragma aux allow_sse = ".586" "mov eax, cr4" "or eax, 600h" "mov cr4, eax" \
    modify [eax];

static void copy(void *to, const void *from, vc_u32 bytes)
{
    vc_u8 *t = (vc_u8 *)to;
    const vc_u8 *f = (const vc_u8 *)from;

    while (bytes--) {
        *t++ = *f++;
    }
}

static void clear(void *to, vc_u32 bytes)
{
    vc_u8 *t = (vc_u8 *)to;

    while (bytes--) {
        *t++ = 0;
    }
}

/*
 * Takes a structure that starts with its size from a program or VxD that may be
 * older or newer than this driver. See the rules in driver.h.
 */
static int take_in(void *to, vc_u32 bytes, vc_u32 least, const vc_u32 *from,
                   vc_u32 from_bytes)
{
    vc_u32 given = from_bytes >= 4 ? from[0] : 0;
    vc_u32 i;

    if (given < least || given > from_bytes) {
        return 0;
    }
    for (i = bytes; i < given; i++) {
        if (((const vc_u8 *)from)[i]) {
            return 0; /* it wants something this driver does not know */
        }
    }
    clear(to, bytes);
    copy(to, from, given < bytes ? given : bytes);
    *(vc_u32 *)to = bytes;
    return 1;
}

/* Gives as much of an answer as fits. 0: less than version 1 had. */
static vc_u32 give_out(vc_u32 *to, vc_u32 to_bytes, void *from, vc_u32 bytes, vc_u32 least)
{
    if (to_bytes < least) {
        return 0;
    }
    if (bytes > to_bytes) {
        bytes = to_bytes;
    }
    *(vc_u32 *)from = bytes;
    copy(to, from, bytes);
    return bytes;
}

/* Held for a few microseconds, with interrupts off. If the other side never
 * lets go, its core has gone wrong, and carrying on is better than stopping. */
static vc_u32 lock(void)
{
    vc_u32 flags = velcore_interrupts_off();
    vc_u32 from = velcore_cycles();

    while (exchange(&lock_word, 1)) {
        if (velcore_cores_passed(from, LOCK_US)) {
            break;
        }
        velcore_relax();
    }
    return flags;
}

static void unlock(vc_u32 flags)
{
    exchange(&lock_word, 0);
    velcore_interrupts_back(flags);
}

/* With the lock held, on either side. `w` is 0 if it did not run. */
static void finish_job(struct velcore_job *job, vc_u32 result,
                       const struct velcore_worker *w, vc_u32 cycles)
{
    struct vc_slot *slot = &clients[job->client].slots[job->slot];

    slot->worker = w ? w->index : 0xFFFFFFFFul;
    slot->cycles = cycles;
    if (w && (result == VC_FAULT || result == VC_TIMEOUT)) {
        slot->fault.vector = result == VC_FAULT ? w->vector : 0;
        slot->fault.error = result == VC_FAULT ? w->error : 0;
        slot->fault.eip = w->eip;
        slot->fault.address = result == VC_FAULT && w->vector == 14 ? w->cr2 : 0;
    }
    if (job->what.flags & VC_SUBMIT_THREAD) {
        core_threads--;
    }
    job->waiting = 0;
    slot->result = result;
    slot->state = VC_SLOT_FINISHED;
    /* Last, because the tick looks at it without the lock. A new job for this
     * slot needs the lock, so it cannot come in between. */
    job->state = job->what.callback ? JOB_DELIVER : JOB_FREE;
}

/* ---- on a worker ---- */

static vc_u32 worker_lock(void)
{
    vc_u32 flags = lock();

    /* A client that has gone may have had other memory at the same address. */
    forget_pages();
    return flags;
}

void __cdecl velcore_worker_begin(struct velcore_worker *w)
{
    vc_u32 r[4];
    vc_u32 features = 0;

    cpuid1(r);
    if (r[3] & 0x800000ul) {
        features |= VC_NEED_MMX;
    }
    if (r[3] & 0x1000000ul) {
        allow_sse();
        features |= (r[3] & 0x2000000ul ? VC_NEED_SSE : 0) |
                    (r[3] & 0x4000000ul ? VC_NEED_SSE2 : 0);
    }
    w->features = features;
}

/* Fills in the next job for this worker. 0: there is none. */
vc_u32 __cdecl velcore_worker_next(struct velcore_worker *w)
{
    vc_u32 flags;
    vc_u32 who;
    vc_u32 slot;
    vc_u32 found;

    if (queues.waiting == 0) {
        return 0; /* the caller looks again if a job is added after this */
    }
    flags = worker_lock();
    found = (vc_u32)vc_queue_take(&queues, w->features, &who, &slot);
    if (found) {
        struct client *client = &clients[who];
        struct velcore_job *job = &client->job[slot];

        w->slot = (vc_u32)&client->slots[slot];
        w->job_fn = (vc_u32)job->what.fn;
        w->job_arg = (vc_u32)job->what.arg;
        w->job_cr3 = client->space.physical;
        w->job_ring0 = client->vxd;
        w->job_x87 = job->what.x87_control;
        w->job_mxcsr = job->what.mxcsr;
        w->abort = 0;
        w->result = VC_LOST;
        w->vector = 0;
        w->error = 0;
        w->eip = 0;
        w->cr2 = 0;
        w->job = job;
        job->worker = w->index;
        job->state = JOB_RUNNING;
        client->slots[slot].state = VC_SLOT_RUNNING;
        read_clock(w->began);
    }
    unlock(flags);
    return found;
}

void __cdecl velcore_worker_finish(struct velcore_worker *w)
{
    vc_u32 now[2];
    vc_u32 took;
    vc_u32 flags = worker_lock();

    read_clock(now);
    took = now[0] - w->began[0];
    w->busy[0] += took;
    w->busy[1] += now[1] - w->began[1] - (now[0] < w->began[0]) + (w->busy[0] < took);
    w->jobs++;
    if (w->result == VC_FAULT) {
        w->faults++;
    }
    if (w->job) {
        /* 64 bits: at 3 GHz 32 bits last 1.4 seconds */
        finish_job(w->job, w->result, w,
                   now[1] - w->began[1] - (now[0] < w->began[0]) ? 0xFFFFFFFFul : took);
    }
    w->job = 0;
    w->abort = 0;
    unlock(flags);
}

/* A core thread comes to its safe point, or wants to leave it. 0: not yet. */
vc_u32 __cdecl velcore_worker_waiting(struct velcore_worker *w, vc_u32 waiting)
{
    vc_u32 flags = worker_lock();
    vc_u32 done = 1;

    if (!waiting && (w->abort || ((struct vc_slot *)w->slot)->pause)) {
        done = 0;
    } else if (w->job) {
        w->job->waiting = waiting;
    }
    unlock(flags);
    return done;
}

/* Memory can be taken away only while none of the client's code is running.
 * Core threads are asked to stay at their safe point. ERROR_BUSY: not yet. */
static int client_at_rest(struct client *client, int asking)
{
    vc_u32 i;
    int rest = 1;

    for (i = 0; i < VC_MAX_JOBS; i++) {
        struct velcore_job *job = &client->job[i];

        if (job->state != JOB_WAITING && job->state != JOB_RUNNING) {
            continue;
        }
        if (job->what.flags & VC_SUBMIT_THREAD) {
            client->slots[i].pause = (vc_u32)asking;
        }
        if (!job->waiting) {
            rest = 0;
        }
    }
    return rest;
}

static void let_threads_go(struct client *client)
{
    vc_u32 i;

    client_at_rest(client, 0);
    for (i = 0; i < VC_MAX_JOBS; i++) {
        if (client->job[i].state == JOB_RUNNING && client->job[i].waiting) {
            velcore_cores_nudge(client->job[i].worker);
        }
    }
}

/* Core threads of all clients, held by memory_types. */
static void release_held(void)
{
    vc_u32 i;

    if (types_held) {
        types_held = 0;
        for (i = 0; i < VC_MAX_CLIENTS; i++) {
            if (clients[i].used) {
                let_threads_go(&clients[i]);
            }
        }
    }
}

/* ---- ending jobs, on core 0 ---- */

static void end_job(struct velcore_job *job, vc_u32 reason)
{
    vc_u32 flags;
    vc_u32 from;
    vc_u32 asked;
    struct velcore_worker *w;

    if (job->state == JOB_RUNNING && velcore_jobs_taken()) {
        return;
    }
    flags = lock();
    if (job->state == JOB_WAITING) {
        vc_queue_remove(&queues, job->client, job->slot);
        finish_job(job, reason, 0, 0);
    }
    if (job->state != JOB_RUNNING) {
        unlock(flags);
        return;
    }
    w = velcore_cores_worker(job->worker);
    w->abort = reason;
    clients[job->client].slots[job->slot].sleeping = 0; /* this ends an MWAIT */
    unlock(flags);

    /* Again and again, because an NMI that comes just before the job's first
     * instruction has no effect. */
    from = velcore_cycles();
    asked = from;
    velcore_cores_nudge(w->index);
    while (job->state == JOB_RUNNING && w->job == job) {
        if (velcore_cores_passed(from, END_US)) {
            break;
        }
        if (velcore_cores_passed(asked, END_AGAIN_US)) {
            velcore_cores_nudge(w->index);
            asked = velcore_cycles();
        }
        velcore_relax();
    }
    flags = lock();
    if (job->state == JOB_RUNNING && w->job == job) {
        /* The core does not react at all. Halt it before the client's memory
         * can go away; it may only have been held up. */
        velcore_cores_halt(w->index);
        w->job = 0;
        w->state = VELCORE_WORKER_FAULTED;
        finish_job(job, reason, 0, 0);
    }
    unlock(flags);
}

/*
 * Looks for another driver that started the cores since we did. GLSMP does that
 * by broadcast, so ours are gone without a word. Sends them nothing.
 */
int velcore_jobs_taken(void)
{
    vc_u32 flags;
    vc_u32 i;
    vc_u32 n;

    if (!velcore_cores_running() || !velcore_cores_other_driver()) {
        return 0;
    }
    flags = lock();
    for (i = 0; i < velcore_cores_count(); i++) {
        velcore_cores_worker(i)->state = VELCORE_WORKER_STOPPED;
        velcore_cores_worker(i)->job = 0;
    }
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        if (!clients[i].used) {
            continue;
        }
        clients[i].ready = 0;
        for (n = 0; n < VC_MAX_JOBS; n++) {
            struct velcore_job *job = &clients[i].job[n];

            if (job->state == JOB_WAITING) {
                vc_queue_remove(&queues, i, n);
            }
            clients[i].stale |= job->state == JOB_RUNNING;
            if (job->state == JOB_WAITING || job->state == JOB_RUNNING) {
                finish_job(job, VC_LOST, 0, 0);
            }
        }
        if (!clients[i].stale) {
            velcore_cores_detach(&clients[i].space);
        }
    }
    types_changing = 0;
    start_failed = 0;
    unlock(flags);
    velcore_cores_abandon();
    return 1;
}

static void withdraw_job(struct velcore_job *job)
{
    vc_u32 flags = lock();

    if (job->state == JOB_WAITING) {
        vc_queue_remove(&queues, job->client, job->slot);
        finish_job(job, VC_CANCELLED, 0, 0);
    }
    unlock(flags);
}

/* Is there a worker that mend_workers can still do something about? */
static int can_mend(void)
{
    vc_u32 i;

    for (i = 0; i < velcore_cores_count(); i++) {
        if (velcore_cores_worker(i)->state == VELCORE_WORKER_FAULTED &&
            restarts[i] < MAX_RESTARTS) {
            return 1;
        }
    }
    return 0;
}

static vc_u32 good_workers(void)
{
    vc_u32 good = 0;
    vc_u32 i;

    for (i = 0; i < velcore_cores_count(); i++) {
        good += velcore_cores_worker(i)->state == VELCORE_WORKER_IDLE;
    }
    return good;
}

/* Starts the core of a worker that stopped itself or had to be given up. */
static void mend_workers(void)
{
    vc_u32 i;

    for (i = 0; i < velcore_cores_count(); i++) {
        struct velcore_worker *w = velcore_cores_worker(i);
        vc_u32 flags;

        if (w->state != VELCORE_WORKER_FAULTED || restarts[i] >= MAX_RESTARTS) {
            continue;
        }
        flags = lock();
        if (w->job) {
            finish_job(w->job, VC_LOST, w, 0);
            w->job = 0;
        }
        unlock(flags);
        restarts[i]++;
        velcore_cores_restart(i);
    }
}

static void arm_tick(vc_u32 ms)
{
    vc_u32 flags = velcore_interrupts_off();

    if (tick_handle && ms < tick_period) {
        velcore_tick_cancel(tick_handle);
        tick_handle = 0;
    }
    if (!tick_handle) {
        tick_period = ms;
        tick_handle = velcore_tick_after(ms);
    }
    velcore_interrupts_back(flags);
}

/* An event on core 0, while there are jobs: ends those past their limit and
 * makes the callbacks. A worker cannot interrupt core 0, because Windows often
 * leaves the local APIC there switched off. Windows looks at its timers every
 * 20 ms, however soon they are due, so a callback can be that late. */
void __cdecl velcore_jobs_tick(void)
{
    vc_u32 now = velcore_milliseconds();
    vc_u32 next = 0;
    vc_u32 i;
    vc_u32 n;
    vc_u32 hopeless;

    tick_handle = 0;
    velcore_jobs_taken();
    if (types_held) {
        if (now - types_asked_ms > HELD_MS) {
            release_held();
        } else {
            next = 500;
        }
    }
    mend_workers();
    hopeless = good_workers() == 0 && !can_mend();
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        for (n = 0; clients[i].used && n < VC_MAX_JOBS; n++) {
            struct velcore_job *job = &clients[i].job[n];
            vc_u32 wanted = 0;

            if (hopeless && job->state == JOB_WAITING) {
                end_job(job, VC_LOST);
            }
            if (job->state == JOB_RUNNING && !(job->what.flags & VC_SUBMIT_THREAD)) {
                if (!job->seen) {
                    job->seen = 1;
                    job->seen_ms = now;
                } else if (now - job->seen_ms >= job->what.limit_ms) {
                    end_job(job, VC_TIMEOUT);
                }
            }
            if (job->state == JOB_DELIVER) {
                VC_CALLBACK callback = job->what.callback;
                struct vc_slot *slot = &clients[i].slots[n];

                callback(job->what.reference, slot);
                slot->state = VC_SLOT_FREE;
                job->state = JOB_FREE;
            }
            if (job->state != JOB_FREE) {
                wanted = job->what.callback ? 1
                         : job->what.flags & VC_SUBMIT_THREAD ? 500 : 20;
            }
            if (wanted && (!next || wanted < next)) {
                next = wanted;
            }
        }
    }
    if (can_mend() && (!next || next > 20)) {
        next = 20;
    }
    if (next) {
        arm_tick(next);
    }
}

/* ---- when cores start and stop ---- */

void velcore_jobs_started(void)
{
    vc_u32 i;

    clear(restarts, sizeof restarts);
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        struct client *client = &clients[i];

        if (client->used && client->space.directory) {
            client->ready =
                velcore_space_map(&velcore_base, (vc_u32)client->slots,
                                  client->slots_physical, SPACE_WRITE) &&
                velcore_cores_attach(&client->space);
        }
    }
}

void velcore_jobs_stopping(void)
{
    vc_u32 i;
    vc_u32 n;

    start_failed = 0;
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        if (!clients[i].used) {
            continue;
        }
        clients[i].ready = 0;
        for (n = 0; n < VC_MAX_JOBS; n++) {
            end_job(&clients[i].job[n], VC_LOST);
        }
        velcore_cores_detach(&clients[i].space);
    }
}

/* ---- clients ---- */

static void close_client(vc_u32 index)
{
    struct client *client = &clients[index];
    vc_u32 i;
    vc_u32 flags;

    if (!client->used) {
        return;
    }
    flags = lock(); /* no job is added after this */
    client->ready = 0;
    unlock(flags);
    if (types_client == index) {
        release_held();
    }
    for (i = 0; i < VC_MAX_JOBS; i++) {
        client->job[i].what.callback = 0;
        end_job(&client->job[i], VC_CANCELLED);
        client->job[i].state = JOB_FREE;
    }
    client->used = 0;
    if (client->stale) { /* what that core may still write to is never used again */
        clear(client, sizeof *client);
        return;
    }
    if (client->slots) {
        velcore_space_unmap(&velcore_base, (vc_u32)client->slots);
        velcore_free(client->slots_handle);
    }
    velcore_space_destroy(&client->space);
    for (i = 0; i < MAX_REGIONS; i++) {
        if (client->region[i].pages && client->region[i].locked) {
            velcore_unlock_pages(client->region[i].first_page, client->region[i].pages);
        }
    }
    for (i = 0; i < MAX_ALLOCATIONS; i++) {
        if (client->allocation[i].pages) {
            velcore_free(client->allocation[i].handle);
        }
    }
    clear(client, sizeof *client);
}

static void start_if_needed(void)
{
    if (!velcore_cores_running() && !start_failed && !suspended && !velcore_device_stopped) {
        vc_u32 result = velcore_cores_start_default();

        /* The other driver may be gone the next time. */
        start_failed = result != VELCORE_OK && result != VELCORE_OTHER_DRIVER;
    }
}

/*
 * The machine is about to sleep, or is awake again. Asleep, the cores lose all
 * they have, so they are stopped before. Jobs and core threads of that moment
 * end with VC_LOST. Clients stay, and can use the cores again afterwards.
 */
void __cdecl velcore_jobs_power(vc_u32 wake)
{
    vc_u32 i;

    velcore_enter();
    if (!wake) {
        if (!suspended) {
            suspends++;
        }
        suspended = 1;
        velcore_cores_stop();
    } else if (suspended || velcore_cores_running()) {
        /* Cores that seem to run were not stopped before: an emergency sleep is
         * not announced. They have lost everything, and stopping finds that. */
        velcore_cores_stop();
        suspended = 0;
        for (i = 0; i < VC_MAX_CLIENTS; i++) {
            if (clients[i].used) {
                start_if_needed();
                break;
            }
        }
    }
    velcore_leave();
}

static vc_u32 open_client(vc_u32 version, vc_u32 vxd, vc_u32 handle, vc_u32 process,
                          vc_u32 *index, struct vc_open_reply *reply)
{
    struct client *client;
    vc_u32 i;

    /* Every version 1 program, also one built for a later 1.x. */
    if (version >> 16 != VC_API_VERSION >> 16) {
        return ERROR_OLD_WIN_VERSION;
    }
    for (i = 0; i < VC_MAX_CLIENTS && clients[i].used; i++) {
    }
    if (i == VC_MAX_CLIENTS) {
        return ERROR_BUSY;
    }
    client = &clients[i];
    clear(client, sizeof *client);
    client->vxd = vxd;
    client->handle = handle;
    client->process = process;
    client->slots = (struct vc_slot *)velcore_allocate(1, 0xFFFFFul, &client->slots_physical,
                                                       &client->slots_handle);
    if (client->slots && !vxd) {
        velcore_let_programs_use((vc_u32)client->slots >> 12, 1);
    }
    client->used = 1;
    velcore_watch_power();
    start_if_needed();
    /* The base space exists once cores have been started. Without any, the
     * client still gets its slots and memory, and no job is accepted. */
    if (!client->slots || !velcore_space_create(&client->space) ||
        !velcore_space_map(&client->space, (vc_u32)client->slots, client->slots_physical,
                           SPACE_WRITE | (vxd ? 0 : SPACE_USER)) ||
        (velcore_cores_running() &&
         (!velcore_space_map(&velcore_base, (vc_u32)client->slots, client->slots_physical,
                             SPACE_WRITE) ||
          !velcore_cores_attach(&client->space)))) {
        close_client(i);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    client->ready = velcore_cores_running() != 0;
    *index = i;
    clear(reply, sizeof *reply);
    reply->bytes = sizeof *reply;
    reply->api_version = VC_API_VERSION;
    reply->slots = client->slots;
    reply->slot_count = VC_MAX_JOBS;
    reply->slot_bytes = sizeof(struct vc_slot);
    reply->scratch = client->slots + VC_MAX_JOBS;
    reply->scratch_bytes = SLOT_PAGE - VC_MAX_JOBS * sizeof(struct vc_slot);
    reply->mwait = velcore_cores_mwait();
    reply->features = FEATURES;
    reply->stack_bytes = WORKER_STACK_PAGES * 4096;
    return 0;
}

/* The driver is about to be unloaded. The timer must not call it after that. */
void __cdecl velcore_jobs_unload(void)
{
    vc_u32 i;
    vc_u32 flags;

    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        close_client(i);
    }
    flags = velcore_interrupts_off();
    if (tick_handle) {
        velcore_tick_cancel(tick_handle);
        tick_handle = 0;
    }
    velcore_interrupts_back(flags);
    velcore_space_destroy(&velcore_base);
}

static struct client *client_at(vc_u32 index)
{
    return index < VC_MAX_CLIENTS && clients[index].used ? &clients[index] : 0;
}

static void get_info(VC_INFO *info)
{
    vc_u32 i;

    velcore_jobs_taken();
    clear(info, sizeof *info);
    info->bytes = sizeof *info;
    info->driver_version = velcore_version();
    info->core0_features = velcore_cores_boot_features();
    info->driver_features = FEATURES;
    info->cycles_per_us = velcore_cores_cycles_per_us();
    info->reason = velcore_cores_reason();
    for (i = 0; i < velcore_cores_count() && info->workers < VC_INFO_WORKERS; i++) {
        const struct velcore_worker *w = velcore_cores_worker(i);
        vc_u32 at = info->workers;

        if (w->state != VELCORE_WORKER_IDLE) {
            continue;
        }
        info->worker[at].kind = velcore_cores_kind(i);
        info->worker[at].features = w->features;
        info->worker[at].jobs = w->jobs;
        info->worker[at].faults = w->faults;
        info->worker[at].busy_low = w->busy[0];
        info->worker[at].busy_high = w->busy[1];
        info->workers++;
    }
}

/* ---- a client's memory ---- */

static vc_u32 allocate(struct client *client, vc_u32 bytes, vc_u32 flags,
                       void **address, vc_u32 *physical)
{
    vc_u32 pages = (bytes + 4095) >> 12;
    vc_u32 at;
    vc_u32 first = 0;
    vc_u32 i;

    if (bytes == 0 || bytes > LARGEST_ALLOCATION || (flags & ~VC_ALLOC_CONTIGUOUS)) {
        return ERROR_INVALID_PARAMETER;
    }
    for (i = 0; i < MAX_ALLOCATIONS && client->allocation[i].pages; i++) {
    }
    if (i == MAX_ALLOCATIONS) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    if (flags & VC_ALLOC_CONTIGUOUS) {
        at = velcore_allocate(pages, 0xFFFFFul, &first, &client->allocation[i].handle);
    } else {
        at = velcore_allocate_apart(pages, &client->allocation[i].handle);
    }
    if (!at) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    if (!client->vxd) {
        velcore_let_programs_use(at >> 12, pages);
    }
    if (!velcore_space_mirror(&client->space, at, pages,
                              SPACE_WRITE | (client->vxd ? 0 : SPACE_USER))) {
        velcore_free(client->allocation[i].handle);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    client->allocation[i].address = at;
    client->allocation[i].pages = pages;
    *address = (void *)at;
    *physical = first; /* 0 unless it was asked to be in one piece */
    return 0;
}

static int covered(const struct client *client, vc_u32 page, vc_u32 but_not)
{
    vc_u32 i;

    for (i = 0; i < MAX_REGIONS; i++) {
        if (i != but_not && client->region[i].pages &&
            page - client->region[i].first_page < client->region[i].pages) {
            return 1;
        }
    }
    return 0;
}

static void unmap_region(struct client *client, vc_u32 index)
{
    vc_u32 i;

    for (i = 0; i < client->region[index].pages; i++) {
        vc_u32 page = client->region[index].first_page + i;

        if (!covered(client, page, index)) {
            velcore_space_unmap(&client->space, page << 12);
        }
    }
}

/*
 * Locks pages that are in memory. 0: one is not, and nothing is locked.
 *
 * _LinPageLock must never have to fetch a page. It holds VMM's memory lock and
 * then wants the lock under which VWIN32 reads program files. A thread that
 * touches a missing page takes the two the other way round, so both can wait for
 * ever, and Windows with them. Seen in VMware soon after a start, when other
 * programs were still loading: docs/issues/2026-12-17-first-use-deadlock.md
 */
static int lock_present(vc_u32 first, vc_u32 pages, vc_u32 *locked)
{
    vc_u32 done;
    vc_u32 entry;
    int present = 1;

    *locked = 1;
    for (done = 0; done < pages; done++) {
        entry = 0;
        present = velcore_page_entries(first + done, 1, &entry) && (entry & 1);
        if (!present || !velcore_lock_pages(first + done, 1)) {
            *locked = 0;
            break;
        }
    }
    if (!*locked && done) {
        velcore_unlock_pages(first, done);
    }
    return present;
}

static vc_u32 register_region(struct client *client, vc_u32 address, vc_u32 bytes)
{
    vc_u32 first;
    vc_u32 pages;
    vc_u32 index;
    vc_u32 locked;
    vc_u32 i;
    vc_u32 place = vc_check_range(address, bytes, (int)client->vxd, &first, &pages);
    static struct vc_memory_types types; /* the caller holds the mutex */

    if (place != VC_RANGE_OK && place != VC_RANGE_DEVICE) {
        return ERROR_INVALID_PARAMETER;
    }
    for (index = 0; index < MAX_REGIONS && client->region[index].pages; index++) {
    }
    if (index == MAX_REGIONS) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    locked = 0;
    if (place == VC_RANGE_OK && !lock_present(first, pages, &locked)) {
        return ERROR_NOT_READY; /* the program touches it, and asks again */
    }
    client->region[index].address = address;
    client->region[index].first_page = first;
    client->region[index].pages = pages;
    client->region[index].locked = locked;
    if (!locked) {
        velcore_read_memory_types(&types);
    }
    for (i = 0; i < pages; i++) {
        vc_u32 entry = 0;

        /* A program may only pass on what it can reach itself. A card's memory
         * cannot always be locked, and need not be: it never moves. */
        if (!velcore_page_entries(first + i, 1, &entry) || !(entry & 1) ||
            (!client->vxd && !(entry & SPACE_USER)) ||
            (!locked && !vc_is_card_memory(entry & 0xFFFFF000ul, &types)) ||
            !velcore_space_map(&client->space, (first + i) << 12, entry,
                               entry & (SPACE_WRITE | SPACE_CACHE_BITS |
                                        (client->vxd ? 0 : SPACE_USER)))) {
            client->region[index].pages = i;
            unmap_region(client, index);
            client->region[index].pages = 0;
            if (locked) {
                velcore_unlock_pages(first, pages);
            }
            return ERROR_INVALID_ADDRESS;
        }
        /* A worker writes through its own page table, so Windows would not know
         * that the page has changed, and could drop it later without saving. */
        if (locked && (entry & (SPACE_WRITE | PAGE_IS_DIRTY)) == SPACE_WRITE) {
            velcore_mark_changed(first + i);
        }
    }
    return 0;
}

static vc_u32 unregister_region(struct client *client, vc_u32 address, int give_up)
{
    vc_u32 i;
    vc_u32 flags;
    int rest;

    if (give_up) {
        let_threads_go(client);
        return 0;
    }
    for (i = 0; i < MAX_REGIONS; i++) {
        if (client->region[i].pages && client->region[i].address == address) {
            break;
        }
    }
    if (i == MAX_REGIONS) {
        return ERROR_INVALID_PARAMETER;
    }
    /* A thread leaves its safe point only with the lock. */
    flags = lock();
    rest = client_at_rest(client, 1);
    if (rest) {
        unmap_region(client, i);
    }
    unlock(flags);
    if (!rest) {
        return ERROR_BUSY;
    }
    if (client->region[i].locked) {
        velcore_unlock_pages(client->region[i].first_page, client->region[i].pages);
    }
    client->region[i].pages = 0;
    let_threads_go(client);
    return 0;
}

static vc_u32 free_allocation(struct client *client, vc_u32 address)
{
    vc_u32 i;
    vc_u32 page;
    vc_u32 flags;
    int rest;

    for (i = 0; i < MAX_ALLOCATIONS; i++) {
        if (client->allocation[i].pages && client->allocation[i].address == address) {
            break;
        }
    }
    if (i == MAX_ALLOCATIONS) {
        return ERROR_INVALID_PARAMETER;
    }
    flags = lock();
    rest = client_at_rest(client, 1);
    for (page = 0; rest && page < client->allocation[i].pages; page++) {
        velcore_space_unmap(&client->space, address + page * 4096);
    }
    unlock(flags);
    if (!rest) {
        return ERROR_BUSY;
    }
    velcore_free(client->allocation[i].handle);
    client->allocation[i].pages = 0;
    let_threads_go(client);
    return 0;
}

/* ---- memory types ---- */

/*
 * Gives the workers core 0's MTRRs and PAT. They take them between jobs, and
 * core threads at their safe point, so this may have to be asked several times.
 */
static vc_u32 memory_types(vc_u32 index, vc_u32 begin)
{
    vc_u32 flags;
    vc_u32 i;

    velcore_jobs_taken();
    if (!velcore_cores_running()) {
        types_changing = 0;
        return 0; /* they are read when cores start */
    }
    if (begin == 2) { /* the caller gives up. The workers still take them later */
        release_held();
        return 0;
    }
    if (begin) {
        types_changing = types_changing ? 2 : 1;
        if (types_changing == 1) {
            velcore_cores_new_settings();
        }
    }
    if (types_changing && velcore_cores_have_settings()) {
        types_changing--;
        if (types_changing) { /* the list may change only when all have read it */
            velcore_cores_new_settings();
        }
    }
    if (!types_changing) {
        release_held();
        return 0;
    }
    types_held = 1;
    types_client = index;
    types_asked_ms = velcore_milliseconds();
    arm_tick(500); /* lets them go if the caller does not come back */
    flags = lock();
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        if (clients[i].used) {
            client_at_rest(&clients[i], 1);
        }
    }
    velcore_cores_wake_all();
    unlock(flags);
    for (i = 0; i < velcore_cores_count(); i++) {
        struct velcore_job *job = velcore_cores_worker(i)->job;

        if (job && job->waiting) {
            velcore_cores_nudge(i);
        }
    }
    return ERROR_BUSY;
}

/* ---- jobs ---- */

/* VC_PENDING, or VC_UNSUPPORTED if no worker can take it. With core threads on
 * every worker an ordinary job would wait until one of them ends, so it is
 * refused too, and the caller runs it. */
static vc_u32 submit(vc_u32 index, struct vc_submit *what)
{
    struct client *client = &clients[index];
    struct velcore_job *job;
    vc_u32 flags;
    vc_u32 workers = 0;
    vc_u32 able = 0;
    vc_u32 i;
    vc_u32 callback = what->callback != 0;

    velcore_jobs_taken();
    for (i = 0; i < velcore_cores_count(); i++) {
        const struct velcore_worker *w = velcore_cores_worker(i);

        if (w->state == VELCORE_WORKER_IDLE) {
            workers++;
            able |= (what->needs & ~w->features) == 0;
        }
    }
    if (!able && can_mend()) {
        arm_tick(20);
    }
    flags = lock();
    if (!client->ready) {
        unlock(flags);
        return VC_UNSUPPORTED;
    }
    if (what->slot == VC_ANY_SLOT) {
        for (i = 0; i < VC_MAX_JOBS; i++) {
            if (client->job[i].state == JOB_FREE && client->slots[i].state == VC_SLOT_FREE) {
                what->slot = i;
                break;
            }
        }
    }
    if (!able || (what->flags & ~KNOWN_SUBMIT_FLAGS) || what->slot >= VC_MAX_JOBS || client->job[what->slot].state != JOB_FREE ||
        core_threads >= (what->flags & VC_SUBMIT_THREAD ? vc_threads_allowed(workers)
                                                        : workers)) {
        unlock(flags);
        return VC_UNSUPPORTED;
    }
    job = &client->job[what->slot];
    clear(job, sizeof *job);
    /* All but the state: were that free for a moment, another thread of the
     * program could take the slot. */
    clear((vc_u8 *)&client->slots[what->slot] + 4, sizeof(struct vc_slot) - 4);
    job->client = index;
    job->slot = what->slot;
    copy(&job->what, what, sizeof *what);
    if (!job->what.limit_ms) {
        job->what.limit_ms = DEFAULT_LIMIT_MS;
    } else if (job->what.limit_ms > LONGEST_LIMIT_MS) {
        job->what.limit_ms = LONGEST_LIMIT_MS;
    }
    job->what.mxcsr &= 0xFFBFul; /* loading any other bit would fault */
    /* An x87 error also raises the old FERR# signal, which hyperthreads share.
     * Windows takes it for an error of the program on core 0 and ends that
     * (seen on an Atom N280). So a job starts with the errors masked. */
    job->what.x87_control |= 0x3Ful;
    if (what->flags & VC_SUBMIT_THREAD) {
        core_threads++;
    }
    client->slots[what->slot].state = VC_SLOT_WAITING;
    job->state = JOB_WAITING;
    vc_queue_put(&queues, index, what->slot, what->needs);
    velcore_cores_job_added();
    unlock(flags);
    arm_tick(callback ? 1 : 20);
    return VC_PENDING;
}

static vc_u32 wake(struct client *client, vc_u32 slot)
{
    if (slot >= VC_MAX_JOBS) {
        return ERROR_INVALID_PARAMETER;
    }
    if (client->job[slot].state == JOB_RUNNING) {
        velcore_cores_nudge(client->job[slot].worker);
    }
    return 0;
}

/* ---- for programs, from velcore.asm ---- */

static vc_u32 find_client(vc_u32 handle, vc_u32 process)
{
    vc_u32 i;

    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        if (clients[i].used && !clients[i].vxd && clients[i].handle == handle &&
            clients[i].process == process) {
            break;
        }
    }
    return i;
}

void __cdecl velcore_jobs_close_handle(vc_u32 handle, vc_u32 process)
{
    vc_u32 index;

    velcore_enter();
    index = find_client(handle, process);
    if (index < VC_MAX_CLIENTS) {
        close_client(index);
    }
    velcore_leave();
}

/* For the panel. Which may be the only program that uses the driver, so this
 * starts no cores and needs no client. */
static void get_status(struct vc_status *status)
{
    vc_u32 i;

    velcore_jobs_taken();
    clear(status, sizeof *status);
    status->bytes = sizeof *status;
    status->driver_version = velcore_version();
    status->core0_features = velcore_cores_boot_features();
    velcore_cores_status(status);
    status->suspends = suspends;
    if (suspended) {
        status->reason = VELCORE_SUSPENDED;
    }
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        status->clients += clients[i].used;
    }
    for (i = 0; i < velcore_cores_count(); i++) {
        const struct velcore_worker *w = velcore_cores_worker(i);
        vc_u32 now[2];
        vc_u32 busy[2];
        vc_u32 flags = lock();

        busy[0] = w->busy[0];
        busy[1] = w->busy[1];
        if (w->job) { /* a core thread may run for hours. Cores' clocks can differ
                       * a little, so a start in the future counts as now */
            read_clock(now);
            if (now[1] > w->began[1] || (now[1] == w->began[1] && now[0] > w->began[0])) {
                vc_u32 low = now[0] - w->began[0];

                busy[0] += low;
                busy[1] += now[1] - w->began[1] - (now[0] < w->began[0]) + (busy[0] < low);
            }
        }
        unlock(flags);
        status->worker[i].state = w->state == VELCORE_WORKER_IDLE && w->job
                                      ? VELCORE_WORKER_BUSY : w->state;
        status->worker[i].features = w->features;
        status->worker[i].jobs = w->jobs;
        status->worker[i].faults = w->faults;
        status->worker[i].busy_low = busy[0];
        status->worker[i].busy_high = busy[1];
    }
}

/* New settings count when cores start. If nobody uses them, that is now. */
static vc_u32 new_settings(void)
{
    vc_u32 i;

    velcore_cores_read_settings();
    start_failed = 0;
    for (i = 0; i < VC_MAX_CLIENTS; i++) {
        if (clients[i].used) {
            return ERROR_BUSY;
        }
    }
    velcore_cores_stop();
    return 0;
}

static vc_u32 slow_control(vc_u32 code, struct client *client, const vc_u32 *in,
                           vc_u32 in_bytes, vc_u32 *out, vc_u32 out_bytes,
                           vc_u32 *returned)
{
    switch (code) {
    case VC_DIOC_ALLOC:
        if (in_bytes < 8 || out_bytes < 8) {
            return ERROR_INVALID_PARAMETER;
        }
        *returned = 8;
        return allocate(client, in[0], in[1], (void **)&out[0], &out[1]);
    case VC_DIOC_FREE:
        return in_bytes < 4 ? ERROR_INVALID_PARAMETER : free_allocation(client, in[0]);
    case VC_DIOC_REGISTER:
        return in_bytes < 8 ? ERROR_INVALID_PARAMETER
                            : register_region(client, in[0], in[1]);
    case VC_DIOC_UNREGISTER: /* address 0: the program no longer wants to wait */
        return in_bytes < 4 ? ERROR_INVALID_PARAMETER
                            : unregister_region(client, in[0], in[0] == 0);
    case VC_DIOC_MEMORY_TYPES:
        return in_bytes < 4 ? ERROR_INVALID_PARAMETER
                            : memory_types((vc_u32)(client - clients), in[0]);
    }
    return 1; /* ERROR_INVALID_FUNCTION */
}

vc_u32 __cdecl velcore_jobs_control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes,
                                    vc_u32 *out, vc_u32 out_bytes, vc_u32 *returned,
                                    vc_u32 handle, vc_u32 process)
{
    vc_u32 index = find_client(handle, process);
    struct client *client = client_at(index);
    vc_u32 error;

    if (code == VC_DIOC_INFO) {
        velcore_enter();
        get_info(&answer.info);
        *returned = give_out(out, out_bytes, &answer.info, sizeof answer.info, VC_INFO_V1);
        velcore_leave();
        return *returned ? 0 : ERROR_INSUFFICIENT_BUFFER;
    }
    if (code == VC_DIOC_STATUS) {
        velcore_enter(); /* a panel or setup may be older or newer too */
        get_status(&answer.status);
        *returned = give_out(out, out_bytes, &answer.status, sizeof answer.status,
                             VC_STATUS_V1);
        velcore_leave();
        return *returned ? 0 : ERROR_INSUFFICIENT_BUFFER;
    }
    if (code == VC_DIOC_SETTINGS) {
        velcore_enter();
        error = new_settings();
        velcore_leave();
        return error;
    }
    if (code == VC_DIOC_OPEN) {
        struct vc_open_reply reply;

        if (in_bytes < 4 || out_bytes < VC_OPEN_REPLY_V1) {
            return ERROR_INVALID_PARAMETER;
        }
        velcore_enter();
        error = find_client(handle, process) < VC_MAX_CLIENTS
                    ? ERROR_INVALID_PARAMETER
                    : open_client(in[0], 0, handle, process, &index, &reply);
        velcore_leave();
        if (!error) {
            *returned = give_out(out, out_bytes, &reply, sizeof reply, VC_OPEN_REPLY_V1);
        }
        return error;
    }
    if (!client) {
        return ERROR_INVALID_PARAMETER;
    }
    if (code == VC_DIOC_SUBMIT) {
        struct vc_submit what;

        if (!take_in(&what, sizeof what, VC_SUBMIT_V1, in, in_bytes) || out_bytes < 4) {
            return ERROR_INVALID_PARAMETER;
        }
        what.callback = 0; /* code in ring 0 is for drivers only */
        if (what.slot >= VC_MAX_JOBS) {
            return ERROR_INVALID_PARAMETER;
        }
        out[0] = submit(index, &what);
        *returned = 4;
        return 0;
    }
    if (code == VC_DIOC_WAIT_FOR) { /* without the mutex: it may sleep a while */
        if (in_bytes < 12) {
            return ERROR_INVALID_PARAMETER;
        }
        return velcore_cores_wait_for(in[0], in[1], in[2]);
    }
    if (code == VC_DIOC_WAKE || code == VC_DIOC_CANCEL) {
        if (in_bytes < 4 || in[0] >= VC_MAX_JOBS) {
            return ERROR_INVALID_PARAMETER;
        }
        if (code == VC_DIOC_WAKE) {
            return wake(client, in[0]);
        }
        if (in_bytes >= 8 && in[1]) { /* only if no worker has begun it */
            withdraw_job(&client->job[in[0]]);
        } else {
            end_job(&client->job[in[0]], VC_CANCELLED);
        }
        return 0;
    }
    velcore_enter();
    /* Again: another thread may have closed it while this one waited. */
    client = client_at(find_client(handle, process));
    error = client ? slow_control(code, client, in, in_bytes, out, out_bytes, returned)
                   : ERROR_INVALID_PARAMETER;
    velcore_leave();
    return error;
}

/* ---- for other VxDs ---- */

static vc_u32 __cdecl vxd_open(vc_u32 version, vc_u32 *index, struct vc_open_reply *reply)
{
    struct vc_open_reply whole;
    vc_u32 room = reply->bytes;
    vc_u32 error;

    if (room < VC_OPEN_REPLY_V1) {
        return ERROR_INSUFFICIENT_BUFFER;
    }
    velcore_enter();
    error = open_client(version, 1, 0, 0, index, &whole);
    velcore_leave();
    if (!error) {
        give_out((vc_u32 *)reply, room, &whole, sizeof whole, VC_OPEN_REPLY_V1);
    }
    return error;
}

static vc_u32 __cdecl vxd_close(vc_u32 index)
{
    if (!client_at(index) || !clients[index].vxd) {
        return ERROR_INVALID_PARAMETER;
    }
    velcore_enter();
    close_client(index);
    velcore_leave();
    return 0;
}

static vc_u32 __cdecl vxd_info(VC_INFO *info)
{
    vc_u32 room = info->bytes;
    vc_u32 given;

    velcore_enter();
    get_info(&answer.info);
    given = give_out((vc_u32 *)info, room, &answer.info, sizeof answer.info, VC_INFO_V1);
    velcore_leave();
    return given ? 0 : ERROR_INSUFFICIENT_BUFFER;
}

static vc_u32 __cdecl vxd_alloc(vc_u32 index, vc_u32 bytes, vc_u32 flags, void **address,
                                vc_u32 *physical)
{
    vc_u32 error = ERROR_INVALID_PARAMETER;

    velcore_enter();
    if (client_at(index)) {
        error = allocate(&clients[index], bytes, flags, address, physical);
    }
    velcore_leave();
    return error;
}

static vc_u32 __cdecl vxd_free(vc_u32 index, void *address)
{
    vc_u32 error = ERROR_INVALID_PARAMETER;

    velcore_enter();
    if (client_at(index)) {
        error = free_allocation(&clients[index], (vc_u32)address);
    }
    velcore_leave();
    return error;
}

static vc_u32 __cdecl vxd_register(vc_u32 index, void *address, vc_u32 bytes)
{
    vc_u32 error = ERROR_INVALID_PARAMETER;

    velcore_enter();
    if (client_at(index)) {
        error = register_region(&clients[index], (vc_u32)address, bytes);
    }
    velcore_leave();
    return error;
}

static vc_u32 __cdecl vxd_unregister(vc_u32 index, void *address)
{
    vc_u32 error = ERROR_INVALID_PARAMETER;

    velcore_enter();
    if (client_at(index)) {
        error = unregister_region(&clients[index], (vc_u32)address, address == 0);
    }
    velcore_leave();
    return error;
}

static vc_u32 __cdecl vxd_submit(vc_u32 index, struct vc_submit *what)
{
    struct vc_submit whole;
    vc_u32 result;

    if (!client_at(index) || !clients[index].vxd ||
        !take_in(&whole, sizeof whole, VC_SUBMIT_V1, (const vc_u32 *)what, what->bytes)) {
        return VC_UNSUPPORTED;
    }
    result = submit(index, &whole);
    what->slot = whole.slot;
    return result;
}

static vc_u32 __cdecl vxd_wake(vc_u32 index, vc_u32 slot)
{
    return client_at(index) ? wake(&clients[index], slot) : ERROR_INVALID_PARAMETER;
}

static vc_u32 __cdecl vxd_cancel(vc_u32 index, vc_u32 slot)
{
    if (!client_at(index) || slot >= VC_MAX_JOBS) {
        return ERROR_INVALID_PARAMETER;
    }
    end_job(&clients[index].job[slot], VC_CANCELLED);
    return 0;
}

static vc_u32 __cdecl vxd_memory_types(vc_u32 index, vc_u32 begin)
{
    vc_u32 error = ERROR_INVALID_PARAMETER;

    velcore_enter();
    if (client_at(index)) {
        error = memory_types(index, begin);
    }
    velcore_leave();
    return error;
}

const struct vc_driver_table velcore_table = {
    sizeof(struct vc_driver_table), VC_API_VERSION, vxd_open, vxd_close, vxd_info,
    vxd_alloc, vxd_free, vxd_register, vxd_unregister, vxd_submit, vxd_wake, vxd_cancel,
    vxd_memory_types
};
