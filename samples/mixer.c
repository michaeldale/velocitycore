/*
 * MIXER.EXE: a sound mixer on a core thread. It mixes ten seconds of 32 voices
 * and writes MIXER.WAV.
 *
 * There are two blocks of sound. While the program uses one, the core thread
 * mixes the next. Handing a block over is a write to memory and vcThreadSignal,
 * which does not call the driver. A game would give each block to waveOutWrite
 * where this one calls fwrite.
 *
 * mix_block makes one block. mixer_thread waits for the number of a block and
 * mixes it. main asks for the next block, uses the last one, and waits. At the
 * end it mixes everything again here, to compare. Exit code 0: the same sound.
 * Without VelocityCore vcThreadStart gives a Windows thread that does the same.
 *
 * Build: BUILDWAT.BAT with Open Watcom, BUILDGCC.BAT with MinGW, or
 *   wcl386 -bt=nt -l=nt -s -i=..\include mixer.c ..\lib\velcore.lib
 * -s matters: a stack check does not work on another core.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/velcore.h"

#define RATE 44100ul
#define FRAMES 1024 /* in a block: 23 ms */
#define BLOCKS 430  /* ten seconds */
#define VOICES 32
#define WAVE 256

struct voice {
    vc_u32 step; /* of the wave for each frame, 16.16 */
    long left;   /* volume, 0 to 256 */
    long right;
};

/* All that the mixing needs, in memory from vcAlloc. `wanted` is written only
 * by the program and `mixed` only by the thread, each on a cache line of its
 * own, so that the two cores do not wait for each other's. */
struct mixer {
    volatile vc_u32 wanted; /* the program wants all blocks before this one */
    vc_u32 pad1[15];
    volatile vc_u32 mixed; /* and has all before this one */
    vc_u32 pad2[15];
    struct voice voice[VOICES];
    short wave[WAVE];
    short block[2][FRAMES * 2]; /* block n is in block[n & 1] */
};

/* ---- this code runs on the other core ---- */

/*
 * It depends only on `number`, and changes nothing but the block. So a block
 * that a lost core left half done can simply be mixed again. No Windows calls
 * and no C library.
 */
static void mix_block(struct mixer *m, vc_u32 number, short *to)
{
    vc_u32 frame = number * FRAMES;
    vc_u32 end = frame + FRAMES;

    for (; frame < end; frame++) {
        long left = 0;
        long right = 0;
        vc_u32 v;

        for (v = 0; v < VOICES; v++) {
            const struct voice *voice = &m->voice[v];
            long sample = m->wave[(frame * voice->step >> 16) % WAVE];

            left += sample * voice->left >> 8;
            right += sample * voice->right >> 8;
        }
        left >>= 2;
        right >>= 2;
        *to++ = (short)(left > 32767 ? 32767 : left < -32768 ? -32768 : left);
        *to++ = (short)(right > 32767 ? 32767 : right < -32768 ? -32768 : right);
    }
}

static void __cdecl mixer_thread(VC_THREAD *self, void *arg)
{
    struct mixer *m = (struct mixer *)arg;

    while (vcThreadWait(self)) { /* 0: it is asked to stop */
        /* Look each time: several signals can arrive as one. */
        while (m->mixed != m->wanted) {
            mix_block(m, m->mixed, m->block[m->mixed & 1]);
            m->mixed++; /* last, after the block it stands for */
        }
    }
}

/* ---- the normal processor ---- */

static void prepare(struct mixer *m)
{
    long i;

    memset(m, 0, sizeof *m);
    for (i = 0; i < WAVE; i++) { /* two parabolas, close to a sine */
        long x = i % (WAVE / 2);
        long y = x * (WAVE / 2 - x) * 8;

        m->wave[i] = (short)(i < WAVE / 2 ? y >> 2 : -(y >> 2));
    }
    for (i = 0; i < VOICES; i++) {
        m->voice[i].step = (55 + i * 41) * WAVE * (65536ul / 64) / (RATE / 64);
        m->voice[i].left = (i * 37 & 255) + 1;
        m->voice[i].right = 256 - (i * 37 & 255);
    }
}

static int write_header(FILE *file, vc_u32 bytes)
{
    vc_u32 head[11];

    head[0] = 0x46464952ul; /* RIFF */
    head[1] = bytes + 36;
    head[2] = 0x45564157ul; /* WAVE */
    head[3] = 0x20746D66ul; /* fmt */
    head[4] = 16;
    head[5] = 0x00020001ul; /* PCM, 2 channels */
    head[6] = RATE;
    head[7] = RATE * 4;
    head[8] = 0x00100004ul; /* 4 bytes a frame, 16 bits */
    head[9] = 0x61746164ul; /* data */
    head[10] = bytes;
    return fwrite(head, sizeof head, 1, file) == 1;
}

static vc_u32 checksum(vc_u32 sum, const short *from)
{
    vc_u32 i;

    for (i = 0; i < FRAMES * 2; i++) {
        sum = ((sum << 5) | (sum >> 27)) ^ (unsigned short)from[i];
    }
    return sum;
}

int main(void)
{
    static short here[FRAMES * 2];
    VC_CLIENT *vc;
    VC_THREAD *thread;
    struct mixer *m;
    FILE *file;
    vc_u32 n;
    vc_u32 first = 0;
    vc_u32 second = 0;
    vc_u32 mixed_here = 0;
    int on_worker;

    vc = vcOpen(VC_API_VERSION); /* works without VelocityCore too */
    m = vc ? (struct mixer *)vcAlloc(vc, sizeof *m) : NULL;
    file = fopen("MIXER.WAV", "wb");
    if (!m || !file || !write_header(file, BLOCKS * FRAMES * 4ul)) {
        printf("no memory, or MIXER.WAV could not be written\n");
        return 2;
    }
    prepare(m);

    thread = vcThreadStart(vc, mixer_thread, m, 0); /* 0: every core is taken */
    on_worker = thread && vcThreadOnWorker(thread);
    if (thread) {
        /* Played, blocks are 23 ms apart. That is far too long to keep a core
         * awake for, so it sleeps at once. For pieces less than about 200 us
         * apart leave this call out. */
        vcThreadSpin(thread, 0);
        m->wanted = 1;
        vcThreadSignal(thread);
    }
    for (n = 0; n < BLOCKS; n++) {
        /* Wait for block n. It should be there: it had the time that the
         * program needed for the one before. */
        if (thread && !vcWaitFor(vc, &m->mixed, n + 1, 1000)) {
            vcThreadStop(thread, 1000); /* stuck, or its core was lost */
            thread = NULL;
        }
        if (!thread) {
            mix_block(m, n, m->block[n & 1]);
            mixed_here++;
        }
        if (thread && n + 1 < BLOCKS) { /* the next goes into the other half */
            m->wanted = n + 2;
            vcThreadSignal(thread);
        }
        if (fwrite(m->block[n & 1], sizeof m->block[0], 1, file) != 1) {
            printf("MIXER.WAV could not be written\n");
            return 2;
        }
        first = checksum(first, m->block[n & 1]);
    }
    if (thread) {
        vcThreadStop(thread, 1000);
    }
    fclose(file);

    for (n = 0; n < BLOCKS; n++) {
        mix_block(m, n, here);
        second = checksum(second, here);
    }
    printf("%d blocks, %lu mixed by the program itself, the rest on %s. %s\n", BLOCKS, mixed_here,
           on_worker ? "another core" : "a Windows thread",
           first == second ? "The same sound" : "THE SOUND DIFFERS");
    vcClose(vc);
    return first == second ? 0 : 1;
}
